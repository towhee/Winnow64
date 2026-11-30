#include "ImageFormats/Raw/rawformat.h"
#include "ImageFormats/Raw/demosaic.h"
#include "ImageFormats/Raw/hotpixel.h"
#include "ImageFormats/Raw/rawcolor.h"
#include "ImageFormats/Raw/pmrid.h"
#include "ImageFormats/Raw/pmridcache.h"
#include "ImageFormats/Raw/highlightopposed.h"
#include "ImageFormats/Raw/highlightfill.h"
#include "ImageFormats/Raw/greycarddenoise.h"
#include "Develop/greycard.h"
#include "ImageFormats/Raw/applerawdecode.h"
#include "Develop/workingimage.h"
#include "Develop/develop.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimagecache.h"
#include "Main/global.h"
#include <algorithm>
#include <QHash>
#include <QElapsedTimer>
#include <QFileInfo>
#include <mutex>
#include <optional>

/* Per-format sensor decoders register here as each UnpackCfa() lands (phase 2+). */
#include "ImageFormats/Sony/sony.h"     // class SonyRaw
#include "ImageFormats/Dng/dng.h"       // class DngRaw
#include "ImageFormats/Canon/canon.h"   // class CanonRaw
#include "ImageFormats/Nikon/nikon.h"   // class NikonRaw
#include "ImageFormats/Olympus/olympus.h" // class OlympusRaw
#include "ImageFormats/Panasonic/panasonic.h" // class PanasonicRaw
#include "ImageFormats/Fuji/fuji.h"     // class FujiRaw

namespace {
/*
    Single source of truth mapping a (lower-case, dot-less) file extension to its sensor
    decoder factory. Create() and HasSensorDecoder() both derive from this table, so adding
    a new format's sensor decoder is a one-line change here with no second list to keep in
    sync. The factory returns unique_ptr<RawFormat> (each concrete decoder up-casts). The
    table is a function-local static: initialised once, thread-safe (magic statics), and
    const reads are safe from the concurrent decoder threads that call Create().
*/
using RawFactory = std::unique_ptr<RawFormat> (*)();

const QHash<QString, RawFactory> &rawFactories()
{
    static const QHash<QString, RawFactory> table = {
        {"arw", []() -> std::unique_ptr<RawFormat> { return std::make_unique<SonyRaw>();      }},
        {"dng", []() -> std::unique_ptr<RawFormat> { return std::make_unique<DngRaw>();       }},
        {"cr2", []() -> std::unique_ptr<RawFormat> { return std::make_unique<CanonRaw>();     }},
        {"cr3", []() -> std::unique_ptr<RawFormat> { return std::make_unique<CanonCR3Raw>();  }},
        {"nef", []() -> std::unique_ptr<RawFormat> { return std::make_unique<NikonRaw>();     }},
        {"orf", []() -> std::unique_ptr<RawFormat> { return std::make_unique<OlympusRaw>();   }},
        {"rw2", []() -> std::unique_ptr<RawFormat> { return std::make_unique<PanasonicRaw>(); }},
        {"raf", []() -> std::unique_ptr<RawFormat> { return std::make_unique<FujiRaw>();      }},
    };
    return table;
}
} // namespace

std::unique_ptr<RawFormat> RawFormat::Create(const QString &ext)
{
/*
    Build the sensor decoder for a (lower-case, dot-less) file extension, or nullptr if none
    exists yet (ImageDecoder then keeps using the embedded-JPG path). A decoder that cannot
    handle a given file -- e.g. SonyRaw on a compressed ARW -- returns false from Decode(),
    and ImageDecoder falls back to the embedded JPG, so registering here is safe.
*/
    const auto it = rawFactories().constFind(ext);
    return it != rawFactories().cend() ? (*it)() : nullptr;
}

bool RawFormat::HasSensorDecoder(const QString &ext)
{
    /* Cheap membership test, no allocation. Shares rawFactories() with Create(). */
    return rawFactories().contains(ext);
}

bool RawFormat::PreviewTooSmall(const QString &ext, int previewW, int previewH)
{
    const int longEdge = qMax(previewW, previewH);
    return ext == "dng" && longEdge > 0 && longEdge < 1024;
}

/* Last denoise-decode timing snapshot (see rawformat.h). */
static std::mutex g_denoiseTimingMutex;
static RawFormat::DenoiseTiming g_lastDenoiseTiming;

RawFormat::DenoiseTiming RawFormat::LastDenoiseTiming()
{
    std::lock_guard<std::mutex> lock(g_denoiseTimingMutex);
    return g_lastDenoiseTiming;
}

QString RawFormat::DenoiseTiming::Summary() const
{
    if (!valid) return "Denoise decode: not run this session";
    auto ms = [](double v) { return QString::number(v, 'f', 1); };
    const double other = totalMs - (pmridWaitMs + unpackMs + hotPixelMs + blackMs + cleanDemosaicMs +
                                    cleanColorMs +
                                    mosaicCopyMs + pmridMs + denDemosaicMs + denColorMs +
                                    blendMs);
    const QString reuse = pmridReuse.isEmpty() ? QString("ran")
                                               : "reused, " + pmridReuse;
    return QString("Denoise decode (%1) %2: total %3 ms | cache wait %4, unpack %5, "
                   "hot pixels %16 (%17 ms), black %6, clean demosaic %7, clean color %8, mosaic copy %9, "
                   "PMRID %10 (%11), denoised demosaic %12, denoised color %13, blend %14, "
                   "other %15")
        .arg(interactive ? "interactive" : "saved edit", file, ms(totalMs), ms(pmridWaitMs),
             ms(unpackMs), ms(blackMs), ms(cleanDemosaicMs), ms(cleanColorMs),
             ms(mosaicCopyMs))
        .arg(ms(pmridMs), reuse, ms(denDemosaicMs), ms(denColorMs), ms(blendMs), ms(other))
        .arg(hotPixels).arg(ms(hotPixelMs));
}

/* Publish a denoise-decode timing for the Develop diagnostics (not printed). */
static void PublishDenoiseTiming(const RawFormat::DenoiseTiming &t)
{
    std::lock_guard<std::mutex> lock(g_denoiseTimingMutex);
    g_lastDenoiseTiming = t;
}

bool RawFormat::Decode(QFile &file, const ImageMetadata &m, QImage &out,
                       const EditParams *edit, const QAtomicInt *abort,
                       std::shared_ptr<const WorkingImage> *outWork,
                       bool denoiseRaw,
                       const std::function<void(int, int)> &denoiseProgress,
                       std::shared_ptr<const WorkingImage> *outClean,
                       bool *outDenoiseApplied,
                       const RawRender::Choice *render,
                       TrialRun *trial)
{
/*
    Shared, camera-agnostic pipeline:
        UnpackCfa()         per-format bitstream -> normalised CFA mosaic   (virtual)
        SubtractBlack()                                                      (shared)
        Demosaic::Run()     mosaic -> linear camera RGB                      (shared)
        RawColor::ToCameraNative() characterise ONLY -> CameraNative WorkingImage (shared)
        Develop::Apply()    input profile (stage 0) + adjustments, in linear  (shared)
        OutputTransform::ToImage() view transform + primaries + gamma         (shared)

    NOTE the decode deliberately stops at CAMERA-NATIVE primaries: no white balance, no
    color matrix, no clamp. Those moved into Develop so that the buffer cached by
    WorkingImageCache sits UPSTREAM of every color decision -- changing a profile or the
    white balance is then a re-render, not a re-decode. See rawcolor.h.

    abort is polled between stages (and inside the demosaic loop) so a long decode bails
    promptly when the decoder thread is asked to stop -- otherwise ImageCache::stop()'s
    BlockingQueuedConnection waits for the whole demosaic and the UI beachballs.
*/
    const auto aborted = [abort]{ return abort && abort->loadAcquire(); };

    /* Stage timing, published only when PMRID actually ran (PublishDenoiseTiming). */
    QElapsedTimer totalT, lapT;
    totalT.start();
    lapT.start();
    auto lap = [&lapT]() { const double v = lapT.nsecsElapsed() / 1e6; lapT.restart(); return v; };
    DenoiseTiming dt;
    dt.file = QFileInfo(file.fileName()).fileName();
    dt.interactive = denoiseRaw;

    /* Reported to the caller only if PMRID really ran (see the header). Default false so
       every early return -- unsupported format, abort, Apple engine -- reads as "not
       denoised" rather than leaving the caller's flag untouched. */
    if (outDenoiseApplied) *outDenoiseApplied = false;

    /* The renderer: the image's own (per image -- Develop/rawrender.h), else the default.
       Every base this decode hands back is tagged with it for WorkingImageCache, even
       when an Apple decode soft-fails over to Winnow below: the tag says what the
       recipe asked for, which is what the next lookup will ask for too. */
    const RawRender::Choice choice = render ? *render : RawRender::defaultChoice();
    /* GREYCARD DECODE TRIALS (Develop/greycard.h decodeKey; A2, the opposed highlight
       rebuild and the learned fill, and A3, the learned denoise). Read ONCE, here: the hold-to-compare key flips the trial from
       the GUI thread, and a decode must make and file its pixels under one answer --
       the cache tag, the PmridCache variant and the algorithm all follow decodeKey. */
    const QString decodeKey = choice.apple ? QString()
                              : trial      ? trial->decodeKey
                                           : G::greycard.decodeKey();
    const bool hlOpposed = decodeKey.contains(QLatin1String("|hl1"));
    const bool hlFill = hlOpposed && decodeKey.contains(QLatin1String(":f"));
    const bool hlFillGate = hlFill && decodeKey.contains(QLatin1String(":f2"));
    const bool hlFillFadeFirst = decodeKey.contains(QLatin1String(":f1n"))
                                 || decodeKey.contains(QLatin1String(":f2n"));
    /* A3: greycard's learned denoise makes the Denoise raw base ("|dn<tier>"). */
    GreycardDenoise::Tier dnTier = GreycardDenoise::Tier::Off;
    if (const qsizetype at = decodeKey.indexOf(QLatin1String("|dn")); at >= 0)
        dnTier = static_cast<GreycardDenoise::Tier>(
            qBound(0, decodeKey.mid(at + 3, 1).toInt(), 3));
    /* A1: the demosaic. On X-Trans AHD is the shipping XTransDirectional and every
       greycard algorithm is Markesteijn (Demosaic::Run); dt.demosaic says so below. */
    const G::Greycard::DemosaicAlgo dmAlgo = G::Greycard::demosaicOf(decodeKey);
    Demosaic::Algorithm demAlgo = Demosaic::Ahd;
    switch (dmAlgo) {
    case G::Greycard::DemosaicAlgo::Ahd:       demAlgo = Demosaic::Ahd;       break;
    case G::Greycard::DemosaicAlgo::Rcd:       demAlgo = Demosaic::Rcd;       break;
    case G::Greycard::DemosaicAlgo::Dual:      demAlgo = Demosaic::Dual;      break;
    case G::Greycard::DemosaicAlgo::Amaze:     demAlgo = Demosaic::Amaze;     break;
    case G::Greycard::DemosaicAlgo::DualAmaze: demAlgo = Demosaic::DualAmaze; break;
    }
    dt.demosaic = G::Greycard::demosaicName(dmAlgo);
    /* Each base filed under what it depends on (G::Greycard::cleanPart / denoisedPart):
       the clean one not under the denoiser, greycard's denoised one not under the
       demosaic. */
    const QString renderTag = choice.tagWith(G::Greycard::cleanPart(decodeKey));
    const QString pmridVariant = G::Greycard::denoisedPart(decodeKey);
    auto work = std::make_shared<WorkingImage>();
    work->rawRenderTag = renderTag;
    bool decoded = false;
    /* Separate PMRID-denoised base for the DEVELOPED display/export image, built only when a saved
       "Denoise raw" edit is present (below). *work (the cached base) always stays CLEAN; the
       develop pass renders from this when set. Null on the Apple engine (no CFA) and with no
       denoise edit. */
    std::shared_ptr<WorkingImage> denoisedBase;

#ifdef Q_OS_MAC
    /* Engine A (macOS only): Core Image decodes file -> WorkingImage directly, bypassing the
       in-house UnpackCfa/Demosaic/RawColor stages. A soft failure falls through to engine B
       below, so a format Core Image can't read still decodes. Off-mac this branch is compiled
       out and the in-house engine is always used. */
    if (choice.apple) {
        QString aerr;
        if (AppleRawDecode::Decode(file.fileName(), *work, aerr, choice.applePin)
            && work->isValid()) {
            work->rawRenderTag = renderTag;      // Decode fills the whole image
            decoded = true;

            /*
                CHARACTERISE what Core Image handed back. It applies its own profile and
                returns linear sRGB, so it leaves cam invalid -- and an invalid cam makes
                WhiteBalance::resolve return its literal 6500 K / 0 default, which is what
                the Temp/Tint row showed on EVERY raw file under this engine regardless of
                what the camera actually metered.

                ReadAsShotColor re-walks only the file HEADER for the matrix and the
                multipliers -- the same read the vendor's UnpackCfa does, shared so the
                two cannot drift. Nothing is decoded. The model is what a camera profile
                would later be looked up by.

                SAFE FOR THE RENDER: the pixels stay tagged kWorking, and Develop's
                stage-0 preMat fold is gated on CameraNative, so the input matrix is
                still not applied twice. cam is used for the WB READOUT and for
                relativeGains -- and relativeGains is exactly right here, because Core
                Image's output already carries the as-shot balance this cam describes.
            */
            RawSensorInfo ci = m.rawInfo;       // seeded: Sony fills some at parse
            if (ReadAsShotColor(file, m, ci) || ci.hasColorMatrix) {
                RawColor::Characterise(ci.xyzToCam, ci.camMul, work->cam, ci.asShotStated);
                work->cam.cameraModel = m.model;
            }
        }
        /* else: aerr is a soft failure -- fall through to the in-house engine. The
           image then looks like Winnow's engine, not the Apple one the recipe chose. */
        else G::issueDedup("Info", "Apple raw engine could not decode, using Winnow's: " +
                           (aerr.isEmpty() ? QString("no reason given") : aerr),
                           "RawFormat::Decode", -1, file.fileName());
    }
#endif

    /*
        LINEAR RAW (UnpackLinear): already-demosaiced camera RGB, e.g. a Lightroom
        pano/HDR merge DNG. It goes straight to the camera-native base -- no
        SubtractBlack, demosaic or PMRID, all of which need a mosaic. Asked BEFORE the
        PMRID claim below, so such a file never claims (or waits on) a denoised base
        nobody can make. Setting decoded hands the rest of the function the same state
        the Apple engine leaves.
    */
    if (!decoded) {
        RawImage linRaw;
        std::vector<float> linRgb;
        const LinearResult linear = UnpackLinear(file, m, linRaw, linRgb, abort);
        if (linear == LinearResult::Failed) {
            if (errMsg.isEmpty()) errMsg = "Linear Raw unpack failed.";
            return false;
        }
        if (aborted()) { errMsg = "Aborted"; return false; }
        if (linear == LinearResult::Ok) {
            dt.unpackMs = lap();
            RawColor color;
            if (!color.ToCameraNative(linRaw, std::move(linRgb), *work)) {
                errMsg = "Color conversion failed.";
                return false;
            }
            work->cam.cameraModel = m.model;
            StampRenderInfo(file.fileName(), work->cam);    // DNG: profile, gain map
            work->rawRenderTag = renderTag;
            decoded = true;
        }
    }

    /*
        SHARED PMRID BASE (PmridCache). Every decode that needs the full-strength denoised
        base -- the interactive pass (denoiseRaw) or a saved "Denoise raw" recipe -- gets it
        through the cache, so the Develop denoise and the ImageCache decode of the same
        image never both run the model. Winnow engine only, so on that engine the Apple
        branch above never ran and decoded is still false.

        CLAIM EARLY, WAIT LATE. tryAcquire up front, without blocking: Hit = reuse, Claimed
        = this decode makes it and publishes it (the Claim abandons on every early return,
        and a waiter takes over), InFlight = another decode is making it. An InFlight
        decode does NOT wait yet: it unpacks and demosaics its own CLEAN base first, in
        parallel with the producer, and blocks (awaitPmrid) only at the point it needs the
        denoised one. Waiting up front serialised that ~0.7 s behind the whole producer
        (measured 2026-10-13: the second decode finished 0.7 s after the first).

        ONE PRODUCER PATH. The denoised base is always made by makeDenoised() from a
        mosaic -- PMRID::Apply, then demosaic + RawColor -- and the clean base (*work) is
        always the main demosaic, so the interactive and saved-edit passes differ only in
        which of the two the caller gets.
    */
    const bool winnowEngine = !choice.apple;
    /* WANTED, not merely non-zero: the two amounts default NON-ZERO, so they cannot say
       whether denoise was asked for -- EditParams::denoiseRaw does (falling back to the
       Auto run preference when the recipe says nothing). Note the two spellings in this
       scope: the `denoiseRaw` PARAMETER is "this decode is the full-strength PMRID pass",
       edit->denoiseRaw is the stored intent. */
    const bool savedDenoise = !denoiseRaw && edit && winnowEngine &&
                              edit->wantsDenoiseRaw(G::autoRunDenoise) &&
                              (edit->denoiseLumaOr(G::denoiseLumaDefault) > 0.0f ||
                               edit->denoiseChromaOr(G::denoiseChromaDefault) > 0.0f);
    const bool wantPmrid = !decoded && ((denoiseRaw && winnowEngine) || savedDenoise);
    std::shared_ptr<const WorkingImage> pmridHit;
    std::optional<PmridCache::Claim> pmridClaim;
    bool pmridPending = false;          // InFlight elsewhere: awaitPmrid() before use
    /* A compare decode (trial) runs the denoiser itself, to time it, and keeps out of
       the cache: it neither reuses nor publishes. */
    if (wantPmrid && !trial) {
        lap();
        const PmridCache::Result r =
            PmridCache::instance().tryAcquire(file.fileName(), m.ISONum, pmridHit,
                                                pmridVariant);
        dt.pmridWaitMs += lap();
        if (r == PmridCache::Result::Claimed) pmridClaim.emplace(file.fileName(), m.ISONum, pmridVariant);
        else if (r == PmridCache::Result::Hit) dt.pmridReuse = "cached";
        else pmridPending = true;
    }
    /* Block for the base another decode is making. Ends Hit/Waited (reuse) or Claimed
       (its producer gave up: make it here). False = aborted while waiting. */
    auto awaitPmrid = [&]() -> bool {
        lap();
        const PmridCache::Result r =
            PmridCache::instance().acquire(file.fileName(), m.ISONum, abort, pmridHit,
                                             pmridVariant);
        dt.pmridWaitMs += lap();
        pmridPending = false;
        if (r == PmridCache::Result::Aborted) return false;
        if (r == PmridCache::Result::Claimed) pmridClaim.emplace(file.fileName(), m.ISONum, pmridVariant);
        else dt.pmridReuse = (r == PmridCache::Result::Hit) ? "cached" : "waited";
        return true;
    };

    /* An interactive pass that wants only the denoised base has nothing of its own to do
       while another decode makes it, so it waits now -- and on a reuse skips the decode. */
    if (denoiseRaw && pmridPending && !outClean && !awaitPmrid()) {
        errMsg = "Aborted";
        return false;
    }
    /* The base the caller gets (outWork) and the identity render below start from: work,
       unless this is the interactive pass and a denoised base was reused or made. */
    std::shared_ptr<const WorkingImage> resultBase;
    if (denoiseRaw && pmridHit) {
        resultBase = pmridHit;
        dt.valid = true;
        if (outDenoiseApplied) *outDenoiseApplied = true;
    }

    if (!decoded && !(denoiseRaw && pmridHit && !outClean)) {
        /* Engine B (portable): in-house sensor decode. */
        RawImage raw;
        const bool unpacked = UnpackCfa(file, m, raw);
        if (unpacked && raw.pattern == CfaPattern::XTrans)
            dt.demosaic = demAlgo == Demosaic::Ahd ? "X-Trans directional"
                                                   : Demosaic::Name(Demosaic::Markesteijn3);
        if (!unpacked) {
            if (errMsg.isEmpty()) errMsg = "UnpackCfa failed.";
            return false;
        }
        if (!raw.isValid()) {
            errMsg = "UnpackCfa produced an invalid RawImage.";
            return false;
        }
        if (aborted()) { errMsg = "Aborted"; return false; }
        dt.unpackMs = lap();

        /* Hot photosites out of the mosaic before anything is developed from it -- before
           SubtractBlack, so the noise model sees the signal near black unclipped, and
           before PMRID and the demosaic, which would smear a hot cell into a colored dot.
           See hotpixel.h. */
        dt.hotPixels = HotPixel::Suppress(raw);
        dt.hotPixelMs = lap();

        SubtractBlack(raw);
        dt.blackMs = lap();

        /* Combined status-bar progress for a "Denoise raw" decode: the clean demosaic,
           the PMRID model, and the denoised demosaic each drive a slice of one 0..1000 bar
           so the user sees continuous movement, not an empty bar through the demosaics.
           Inert when the caller passed no progress sink (a normal decode). */
        auto stage = [&denoiseProgress](int base, int span, int done, int total) {
            if (denoiseProgress && total > 0)
                denoiseProgress(base + span * done / total, 1000);
        };

        Demosaic demosaic;
        RawColor color;

        /* GREYCARD TRIAL A1: Dual's threshold follows the noise of the mosaic it is
           about to demosaic -- the sensor's for the clean base, PMRID's output for the
           denoised one -- measured before the opposed rebuild rewrites the clipped
           photosites (greycard measures there too). */
        auto prepareDemosaic = [&](const RawImage &mosaic) {
            demosaic.clearNoiseModel();
            /* No Dual on X-Trans (Markesteijn runs there): nothing to measure. */
            if (!Demosaic::IsDual(demAlgo) || mosaic.pattern == CfaPattern::XTrans) return;
            GreycardDenoise::NoiseModel nm;
            double ms = 0.0;
            if (GreycardDenoise::Measure(mosaic, nm, &ms)) demosaic.setNoiseModel(nm.a, nm.b);
            dt.dualNoiseMs += ms;
        };
        auto logDual = [&](const char *which) {
            if (!Demosaic::IsDual(demAlgo) || !G::isLogger) return;
            if (raw.pattern == CfaPattern::XTrans) return;
            const Demosaic::DualInfo d = demosaic.lastDual();
            G::log("RawFormat::Decode dual",
                   QString("%1: threshold %2 (%3), %4% VNG4").arg(which)
                       .arg(d.threshold, 0, 'f', 2).arg(d.fromNoise ? "noise" : "tiles")
                       .arg(d.flatShare * 100.0, 0, 'f', 1));
        };

        /* GREYCARD TRIAL A2: the opposed rebuild on a mosaic, with the as-shot balance
           ToCameraNative will use (Characterise is its own first half). True when it
           ran -- then the post-demosaic ReconstructHighlights is skipped, since every
           photosite filled here would count as clipped again, and opposedFade runs in
           its place. False (not Bayer, no balance): the shipping rebuild stands. */
        /* With the LEARNED fill on (greycard A2, second part; ImageFormats/Raw/
           highlightfill.h) opposedOn also reads the fill's clip codes off the mosaic
           BEFORE opposed rewrites it, and caps opposed's fills at the ceiling, the
           brightest channel's clip: greycard's classical fill, the fill's input. */
        struct FillInput {
            HighlightFill::Codes codes;     // empty: no fill
            float ceiling = 0.0f;           // white-balanced units
            float clips[3] = {0, 0, 0};     // each channel's clip over the ceiling
        };
        auto opposedOn = [&](RawImage &mosaic, HighlightOpposed::Stats &st,
                             FillInput &fill) -> bool {
            fill = FillInput();
            if (!hlOpposed) return false;
            CameraColor cc;
            RawColor::Characterise(mosaic.xyzToCam, mosaic.camMul, cc, mosaic.asShotStated);
            if (hlFill) {
                float level[3];
                HighlightOpposed::MeasureLevels(mosaic, level);
                fill.codes = HighlightFill::MosaicCodes(mosaic, level);
                for (int c = 0; c < 3; ++c)
                    fill.ceiling = std::max(fill.ceiling, cc.asShotMul[c] * level[c]);
                for (int c = 0; c < 3; ++c)
                    fill.clips[c] = cc.asShotMul[c] * level[c]
                                    * HighlightOpposed::kClipMagic / fill.ceiling;
            }
            const float cap = fill.codes.empty() ? 0.0f : fill.ceiling;
            const int n = HighlightOpposed::Apply(mosaic, cc.asShotMul, &st, cap);
            if (G::isLogger && n >= 0)
                G::log("RawFormat::Decode opposed",
                       QString("%1 rebuilt, chroma %2 %3 %4, scale %5, cap %6")
                           .arg(n).arg(st.chrominance[0]).arg(st.chrominance[1])
                           .arg(st.chrominance[2]).arg(st.scale).arg(cap));
            if (n < 0) fill = FillInput();
            return n >= 0;
        };
        /* ...and after the demosaic: the learned fill when it is on, then the fade to
           neutral where two channels clipped (HighlightOpposed::Fade: opposed alone
           turns bright whites pink there) on every pixel the fill did not change. */
        auto opposedFade = [hlFillGate, hlFillFadeFirst](WorkingImage &img, const HighlightOpposed::Stats &st,
                                        const FillInput &fill) {
            HighlightFill::Changes changes;
            /* Fade first (the default): the fill reads opposed's pink two-channel whites
               already neutral, so it cannot lift them into a pink bloom; but a fill's
               rim then meets a faded neighbor with a harder edge. Fill first: the fill
               reads greycard's classical fill exactly, as trained, and the fade covers
               only the pixels it left alone. greycard.h, hlFillFadeFirst. */
            if (hlFillFadeFirst)
                HighlightOpposed::Fade(img.rgb.data(), img.width, img.height,
                                       img.cam.asShotMul, st.level);
            const HighlightFill::Weights *weights =
                fill.codes.empty() ? nullptr : HighlightFill::BuiltIn();
            if (!fill.codes.empty() && !weights)
                G::issueDedup("Warning", "The learned highlight fill's weights are missing "
                              "from this build; the classical fill stands", "RawFormat");
            if (weights) {
                float toWorking[3][3];
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        toWorking[i][j] = img.cam.camToWorking[i][j] * img.cam.asShotMul[j];
                HighlightFill::Stats fs;
                const int n = HighlightFill::FillCamera(
                    img.rgb.data(), img.width, img.height, fill.codes, fill.clips, toWorking,
                    fill.ceiling, *weights,
                    hlFillGate ? HighlightFill::Hl2() : HighlightFill::Hl1(), 1.0, &changes,
                    &fs);
                if (n < 0) changes = HighlightFill::Changes();
                if (G::isLogger)
                    G::log("RawFormat::Decode learned fill",
                           QString("%1: %2 regions, %3 px changed, %4 tiles, %5 ms")
                               .arg(hlFillGate ? "hl-2" : "hl-1").arg(fs.regions).arg(n)
                               .arg(fs.tiles).arg(fs.ms, 0, 'f', 1));
            }
            if (!hlFillFadeFirst)
                HighlightOpposed::Fade(img.rgb.data(), img.width, img.height,
                                       img.cam.asShotMul, st.level,
                                       changes.bits.empty() ? nullptr : changes.bits.data(),
                                       changes.stride);
        };

        /* PMRID pre-demosaic denoise of mosaic (MUTATED in place -- pass a copy if the
           mosaic is still needed), then demosaic + RawColor: the full-strength base.
           nullptr when PMRID did not run (non-Bayer, no model) or a stage failed; then
           mosaic is unmodified (Apply returns true iff it changed it). */
        /* GREYCARD TRIAL A3: makeDenoised's twin, greycard's network in place of PMRID
           and AHD (ImageFormats/Raw/greycarddenoise.h). The noise is measured on the
           mosaic BEFORE the opposed rebuild and the network reads the rebuilt one, as in
           greycard. A tier whose model is not downloaded makes nothing (and says so)
           rather than PMRID's base, which would be filed under the tier's key. mosaic
           is left as it came (the rebuild is on a copy), so a run that fails leaves it
           for the clean demosaic as makeDenoised promises. */
        auto makeLearned = [&](RawImage &mosaic, bool withProgress)
            -> std::shared_ptr<WorkingImage> {
            lap();
            const bool xtrans = mosaic.pattern == CfaPattern::XTrans;
            if (!GreycardDenoise::IsSupportedBuild(dnTier, xtrans)) {
                G::issueDedup("Warning",
                              QString("Greycard denoise (%1%2) is not downloaded: Denoise raw "
                                      "did nothing. Choose the tier again in Preferences > "
                                      "Greycard trials, or Better in the Raw panel, to "
                                      "download it.")
                                  .arg(xtrans ? "X-Trans " : "",
                                       GreycardDenoise::TierName(dnTier)),
                              "RawFormat::Decode");
                return nullptr;
            }
            GreycardDenoise::NoiseModel noise;
            double noiseMs = 0.0;
            if (!GreycardDenoise::Measure(mosaic, noise, &noiseMs)) return nullptr;
            HighlightOpposed::Stats hlStats;
            FillInput hlFillIn;
            std::optional<RawImage> rebuilt;
            if (hlOpposed) {
                rebuilt.emplace(mosaic);
                if (!opposedOn(*rebuilt, hlStats, hlFillIn)) rebuilt.reset();
            }
            const bool opposed = rebuilt.has_value();
            const RawImage &in = opposed ? *rebuilt : mosaic;
            CameraColor cc;
            RawColor::Characterise(in.xyzToCam, in.camMul, cc, in.asShotStated);
            GreycardDenoise::ProgressFn prog;
            if (withProgress) prog = [&stage](int d, int t) { stage(250, 750, d, t); };
            std::vector<float> rgbDen;
            GreycardDenoise::Stats gs;
            QString why;
            const bool ran = GreycardDenoise::Apply(in, cc.asShotMul, noise, dnTier,
                                                    rgbDen, abort, prog, &gs, &why);
            dt.pmridMs = lap();
            if (!ran) {
                if (!aborted())
                    G::issueDedup("Error", "Greycard denoise did not run: " + why,
                                  "RawFormat::Decode", -1, file.fileName());
                return nullptr;
            }
            gs.noiseMs = noiseMs;
            auto den = std::make_shared<WorkingImage>();
            if (!color.ToCameraNative(in, std::move(rgbDen), *den)) return nullptr;
            rebuilt.reset();
            if (opposed) opposedFade(*den, hlStats, hlFillIn);
            else RawColor::ReconstructHighlights(*den);
            dt.denColorMs = lap();
            den->cam.cameraModel = m.model;
            StampRenderInfo(file.fileName(), den->cam);
            if (G::isLogger)
                G::log("RawFormat::Decode greycard denoise",
                       QString("%1: %2").arg(GreycardDenoise::TierName(dnTier), gs.Summary()));
            return den;
        };

        auto makeDenoised = [&](RawImage &mosaic, bool withProgress)
            -> std::shared_ptr<WorkingImage> {
            if (dnTier != GreycardDenoise::Tier::Off) return makeLearned(mosaic, withProgress);
            lap();
            PMRID::ProgressFn pmridProg;
            std::function<void(int, int)> denProg;
            if (withProgress) {
                pmridProg = [&stage](int d, int t) { stage(250, 500, d, t); };
                denProg   = [&stage](int d, int t) { stage(750, 250, d, t); };
            }
            const bool applied = PMRID::Apply(mosaic, m.ISONum, m.model, pmridProg,
                                              &dt.pmrid);
            dt.pmridMs = lap();
            if (!applied || aborted()) return nullptr;
            prepareDemosaic(mosaic);                                       // A1 Dual
            lap();
            HighlightOpposed::Stats hlStats;
            FillInput hlFillIn;
            const bool opposed = opposedOn(mosaic, hlStats, hlFillIn);    // after PMRID
            lap();          // the demosaic alone, for the A1 compare's timings
            std::vector<float> rgbDen;
            auto den = std::make_shared<WorkingImage>();
            const bool demosaiced =
                demosaic.Run(mosaic, rgbDen, demAlgo, abort, denProg);
            dt.denDemosaicMs = lap();
            logDual("denoised");
            if (!demosaiced || !color.ToCameraNative(mosaic, rgbDen, *den)) return nullptr;
            if (opposed) opposedFade(*den, hlStats, hlFillIn);
            else RawColor::ReconstructHighlights(*den);
            dt.denColorMs = lap();
            den->cam.cameraModel = m.model;
            StampRenderInfo(file.fileName(), den->cam);
            return den;
        };

        /* The CLEAN base: every decode but an interactive pass that did not ask for
           outClean (that one wants only the denoised base). */
        const bool needClean = !denoiseRaw || outClean;
        auto demosaicClean = [&]() -> bool {
            std::vector<float> rgb;
            /* The clean demosaic is the first slice of a denoise bar; a plain decode with
               a progress sink gives it the whole bar (MW::ensureDevelopWork on open). */
            std::function<void(int, int)> demProg;
            if (denoiseRaw) demProg = [&stage](int d, int t) { stage(0, 250, d, t); };
            else if (denoiseProgress) demProg = [&stage](int d, int t) { stage(0, 1000, d, t); };
            lap();
            /* A2 on a COPY: raw is still the PMRID input below, which must see the
               sensor's own clipped values. */
            prepareDemosaic(raw);                                          // A1 Dual
            lap();
            std::optional<RawImage> hl;
            HighlightOpposed::Stats hlStats;
            FillInput hlFillIn;
            if (hlOpposed) {
                hl.emplace(raw);
                if (!opposedOn(*hl, hlStats, hlFillIn)) hl.reset();
            }
            lap();          // the demosaic alone, for the A1 compare's timings
            if (!demosaic.Run(hl ? *hl : raw, rgb, demAlgo, abort, demProg)) {
                errMsg = aborted() ? "Aborted" : "Demosaic failed (unsupported CFA pattern?).";
                return false;
            }
            dt.cleanDemosaicMs = lap();
            logDual("clean");
            if (!color.ToCameraNative(raw, rgb, *work)) {
                errMsg = "Color conversion failed.";
                return false;
            }
            if (hl) opposedFade(*work, hlStats, hlFillIn);      // greycard A2
            else RawColor::ReconstructHighlights(*work);   // blown highlights rebuilt
            hl.reset();
            dt.cleanColorMs = lap();
            /* The camera profile a render may later select is found by MODEL, and nothing
               downstream of here knows the file -- WorkingImageCache hands back an image
               with no path attached. RawColor cannot fill it: it is handed the RawImage,
               not the metadata. See CameraColor::cameraModel. */
            work->cam.cameraModel = m.model;
            /* ...and what the file says about its own rendering (DNG: an embedded
               profile, BaselineExposure, a gain table map -- see CameraColor). */
            StampRenderInfo(file.fileName(), work->cam);
            work->rawRenderTag = renderTag;      // whatever ToCameraNative reset
            return true;
        };
        if (needClean && !demosaicClean()) return false;
        if (aborted()) { errMsg = "Aborted"; return false; }

        if (denoiseRaw) {
            /* Interactive full-strength pass (MW::ensureRawDenoise). */
            if (outClean) *outClean = work;
            if (pmridPending && !awaitPmrid()) { errMsg = "Aborted"; return false; }
            if (pmridHit) {
                resultBase = pmridHit;
                dt.valid = true;
                if (outDenoiseApplied) *outDenoiseApplied = true;
            }
            else if (pmridClaim || trial) {
                /* raw's last use, so denoise it in place -- no copy. A compare decode
                   (trial) holds no claim: it publishes nothing. */
                if (auto den = makeDenoised(raw, true)) {
                    if (pmridClaim) pmridClaim->publish(den);
                    resultBase = den;
                    dt.valid = true;
                    if (outDenoiseApplied) *outDenoiseApplied = true;
                }
                if (aborted()) { errMsg = "Aborted"; return false; }
            }
            /* Nothing denoised (non-Bayer, no model, not the Winnow engine): the caller
               gets the clean image, as before -- decode it if it was skipped above. raw
               is unmodified, since Apply changes it only when it applies. */
            if (!resultBase && !needClean && !demosaicClean()) return false;
        }

        /* Developed display/export base for a saved "Denoise raw" edit: blend the
           full-strength base toward the clean *work by the saved amounts -- matching the
           interactive render (MW::ensureRawDenoise) while leaving *work (the cached
           base) clean. */
        if (savedDenoise) {
            if (pmridPending && !awaitPmrid()) { errMsg = "Aborted"; return false; }
            std::shared_ptr<const WorkingImage> den = pmridHit;
            if (!den && pmridClaim) {
                lap();
                RawImage rawDen = raw;        // keep raw clean (it is *work's source)
                dt.mosaicCopyMs = lap();
                if (auto made = makeDenoised(rawDen, false)) {
                    pmridClaim->publish(made);
                    den = made;
                }
                if (aborted()) { errMsg = "Aborted"; return false; }
            }
            if (den) {
                lap();
                denoisedBase = std::make_shared<WorkingImage>();
                Develop::BlendRawDenoise(*work, *den,
                                         edit->denoiseLumaOr(G::denoiseLumaDefault),
                                         edit->denoiseChromaOr(G::denoiseChromaDefault),
                                         *denoisedBase);
                denoisedBase->rawRenderTag = renderTag;
                dt.blendMs = lap();
                dt.valid = true;
            }
            if (outDenoiseApplied) *outDenoiseApplied = (den != nullptr);
        }
    }
    if (dt.valid) {
        dt.totalMs = totalT.nsecsElapsed() / 1e6;
        if (!trial) PublishDenoiseTiming(dt);
    }
    if (aborted()) { errMsg = "Aborted"; return false; }

    /* Hand the caller the pre-develop WorkingImage for the WorkingImageCache (shared, no copy). It
       stays CLEAN -- no denoise, no develop: the interactive develop path applies "Denoise raw" on
       top of this cached image with its own async cache (see MW::ensureRawDenoise), and the
       non-identity render below runs on a private copy so the cached image is never mutated. */
    if (!resultBase) resultBase = work;
    if (outWork) *outWork = resultBase;
    /* A compare decode wants the base only: no identity render. */
    if (trial) {
        dt.totalMs = totalT.nsecsElapsed() / 1e6;
        trial->timing = dt;
        return true;
    }

    /* RAW develops in its native linear float (better than an 8-bit round trip), so the develop
       stage runs here rather than in ImageDecoder for raw files. This is the NON-interactive path
       (a decode carrying saved edits -> the display/export image). "Denoise raw" is the PMRID
       PRE-demosaic denoiser: when set it is baked into denoisedBase above (a blended copy),
       leaving *work clean, and the develop pass renders from that base so the exported/displayed
       image matches the interactive preview (MW::ensureRawDenoise). */
    OutputTransform output;
    /* The view transform is part of the recipe, so it has to travel with it here too:
       without it a Filmic (or AgX) image would render untone-mapped whenever it came
       through this decode instead of the interactive path. No recipe (edit == nullptr)
       means no tone mapping, the same as an untouched image. */
    const OutputTransform::ViewTransform view =
        edit ? OutputTransform::ViewFromInt(edit->viewTransform)
             : OutputTransform::ViewTransform::None;
    /* A gain-map file develops even under an identity recipe: its default rendering is
       its embedded profile and that profile's curve (CameraProfileStore::resolve). */
    if (edit && (!edit->isIdentity() || resultBase->cam.gainMap)) {
        WorkingImage developed = denoisedBase ? *denoisedBase : *resultBase;
        /* The recipe's camera profile, as every other render path attaches it. */
        WorkingImageCache::AttachProfile(developed, *edit);
        Develop develop;
        develop.Apply(developed, *edit);
        if (aborted()) { errMsg = "Aborted"; return false; }
        if (!output.ToImage(developed, out, OutputTransform::Space::sRGB, view)) {
            errMsg = "Output transform failed.";
            return false;
        }
        return true;
    }
    if (aborted()) { errMsg = "Aborted"; return false; }

    /* No (or identity) edits, so Develop::Apply never ran -- but its STAGE 0 is not an
       edit: the in-house engine hands over CameraNative pixels, and OutputTransform has
       no matrix for those (ColorSpaceMath::matrix returns the identity for CameraNative),
       so passing them straight through renders sensor data -- the green cast of an
       unbalanced raw. Convert a COPY: *work is the shared cache base and must stay
       camera-native for the develop path's own stage 0. */
    if (resultBase->space == ColorSpaceMath::ColorSpace::CameraNative) {
        WorkingImage converted = *resultBase;
        Develop::ToWorkingSpace(converted);
        if (!output.ToImage(converted, out, OutputTransform::Space::sRGB, view)) {
            errMsg = "Output transform failed.";
            return false;
        }
        return true;
    }

    if (!output.ToImage(*resultBase, out, OutputTransform::Space::sRGB, view)) {
        errMsg = "Output transform failed.";
        return false;
    }
    return true;
}

void RawFormat::SubtractBlack(RawImage &raw)
{
    uint16_t maxBlack = 0;
    for (int i = 0; i < 4; ++i) maxBlack = std::max(maxBlack, raw.black[i]);
    if (maxBlack == 0) return;

    const int W = raw.width;
    const int H = raw.height;
    for (int y = 0; y < H; ++y) {
        const int rowBit = (y & 1) << 1;
        for (int x = 0; x < W; ++x) {
            const uint16_t b = raw.black[rowBit | (x & 1)];
            uint16_t &v = raw.cfa[static_cast<size_t>(y) * W + x];
            v = (v > b) ? static_cast<uint16_t>(v - b) : uint16_t(0);
        }
    }
    raw.white = (raw.white > maxBlack)
                    ? static_cast<uint16_t>(raw.white - maxBlack)
                    : raw.white;
    for (int i = 0; i < 4; ++i) raw.black[i] = 0;
}
