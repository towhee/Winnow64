#ifndef GREYCARD_H
#define GREYCARD_H

#include <QString>
#include <QStringList>
#include <atomic>

/*
    GREYCARD TRIALS -- the switches for every change ported or derived from greycard
    (github.com/jessolmstead/greycard, GPL-3.0-or-later), kept apart from the shipping
    pipeline until each is adopted or dropped. The plan, the measurements and the order
    are in notes/GreycardPlan.md; Documentation.md has a section per trial once built.

    PRE-RELEASE AND G::isRory ONLY. active() is false for every other user whatever the
    stored settings say, so nothing here can reach a release build's renders. The
    Preferences group that sets these (Preferences::addGreycard) is likewise built only
    for isRory. The one exception is the headless calibration tools (--dumpworking,
    developrender), which opt in per run with greycard=1 (parseToolArg below).

    A/B. Hold ` in Develop to see A (MW::setGreycardHold); the status-bar badge says
    which side is up. Headless: dump with gc.sc=off and gc.sc=dual, render both.

    GLOBAL STATE, NOT SIDECAR KEYS. A trial is a comparison, not an edit, so it must not
    be written into a recipe a later build would have to keep honoring. A trial that is
    adopted becomes an ordinary EditParams key (with its migration) at that point.

    EVERY RENDER KEY FOLDS key(): a devPreview or sidecar thumbnail built with a trial on
    must miss when it is off, and vice versa (Metadata::renderKey).

    Kept out of Main/global.h on purpose: almost every translation unit includes that, and
    each trial adds fields here. Only the code a trial touches includes this header.
*/
namespace G {

extern bool isRory;     // Main/global.h; redeclared so this header stands alone

struct Greycard {
    /* C1 + C2: how Winnow Standard (no camera profile selected) turns camera RGB into
       the working space.
         Off             the shipping path: libraw's ONE D65 matrix with the file's
                         camera WB, and slider WB as working-space gains.
         CameraWb        the same D65 matrix, but the white balance moves INSIDE the
                         input matrix and is re-derived per temperature, exactly as a
                         DNG profile with one illuminant does.
         DualIlluminant  CameraWb, plus a StdA matrix interpolated with the D65 one in
                         mired at the chosen temperature, as a two-illuminant DNG
                         profile does. A DNG uses its own ColorMatrix1/2.
       Built as an in-memory DNG profile (CameraProfileStore::winnowStandard), so it rides
       the tested DCP path rather than adding a third color path. */
    enum class StandardColor { Off = 0, CameraWb = 1, DualIlluminant = 2 };

    bool enabled = true;                                       // master switch
    StandardColor standardColor = StandardColor::DualIlluminant;

    /* C3: the output stage finishes through greycard's Oklab gamut op (Develop/gamutop.h)
       in place of HighlightRolloff / DisplayGamutClip and the per-channel clamp. An
       OUTPUT-stage trial: developrender takes it, and a .wkg dump does not fix it. */
    bool gamutOp = true;

    /* F5: lens vignetting held at the calibration's corner, min(r, 1), not extrapolated
       (Develop/lensprofile.h, Frame::vigHoldAtCorner). Develop stage. */
    bool vignetteCorner = true;

    /* C5: Auto white balance by grey-edge (WhiteBalance::greyEdgeEstimate) in place of
       the bright-pixel average. Edit-time only: it sets Temp/Tint, it is not a render
       step, so it is not in key(). */
    bool greyEdgeAwb = true;

    /* A2: clipped highlights rebuilt on the MOSAIC by darktable's "inpaint opposed"
       (ImageFormats/Raw/highlightopposed.h) in place of the post-demosaic LightCraft
       rebuild (RawColor::ReconstructHighlights). A DECODE-stage trial: it changes the
       cached base, so it is in decodeKey() as well as key(), and --dumpworking takes
       it (developrender refuses it). Bayer raws only. */
    bool hlOpposed = true;

    /* A2, second part: greycard's LEARNED highlight fill (ImageFormats/Raw/
       highlightfill.h) after the opposed rebuild, on the decode's camera picture. With
       it on, opposed's fills are capped at the brightest clip (greycard's classical
       fill, what the network was trained on), and the fade runs only where the fill
       changed nothing. Needs hlOpposed. hlFillGate picks hl-2 over hl-1: regions deeper
       than about 200 px, and their neighbors, keep the classical fill.
       hlFillFadeFirst runs the fade BEFORE the fill instead, over every pixel: opposed's
       pink two-channel whites reach the fill already neutral, so it cannot lift them
       into a pink bloom (seen on blown white bokeh), at the cost of a harder rim on a
       rebuilt sun. Decode stage, all three. */
    bool hlFill = true;
    bool hlFillGate = false;
    bool hlFillFadeFirst = true;

    /* A3: greycard's learned raw denoise (ImageFormats/Raw/greycarddenoise.h) makes the
       "Denoise raw" base in place of PMRID + AHD: one network that denoises and
       demosaics. Off keeps PMRID. The tiers are greycard's: Fast (v19, 1.2 M
       parameters), Balanced (v15, 2.3 M), Best (v20, 5.3 M), each with an X-Trans
       network of its own (Fujifilm), the pair downloaded on demand (ModelStore,
       GreycardDenoise::ModelsFor). Only the denoised base changes; the Denoise raw
       amounts blend it with the clean one as before. DECODE stage. Bayer and X-Trans
       raws (PMRID is Bayer only, so on X-Trans this is the only raw denoise). */
    enum class DenoiseTier { Off = 0, Fast = 1, Balanced = 2, Best = 3 };
    DenoiseTier denoiseTier = DenoiseTier::Balanced;

    /* The tier the Raw panel's "Network" denoiser radio picks: the last greycard tier
       chosen (Preferences or the panel), so PMRID <-> Network flips denoiseTier between
       Off and this. Never Off. */
    DenoiseTier denoiseNetTier = DenoiseTier::Balanced;

    /* A1: the demosaic of the Winnow engine's decode (ImageFormats/Raw/demosaic.h):
       AHD, the shipping one; RCD (darktable's default); AMaZE (RawTherapee's); or a
       dual demosaic, RCD or AMaZE where there is detail and VNG4 where flat
       (RawTherapee's dual; AMaZE + VNG4 is greycard's default), its threshold from the
       frame's measured noise. On X-Trans, AHD keeps the shipping XTransDirectional and
       every other choice is Markesteijn's three passes (greycard's X-Trans default). Applies to the clean base and to
       PMRID's denoised one; greycard's denoise network demosaics itself, so its base
       ignores this. DECODE stage. Set from the Raw panel's Demosaic radios or
       Preferences. The values are persisted (Greycard/demosaic) and in the decode key
       ("|dm<n>"): append only. */
    enum class DemosaicAlgo { Ahd = 0, Rcd = 1, Dual = 2, Amaze = 3, DualAmaze = 4 };
    static constexpr int kDemosaicCount = 5;
    DemosaicAlgo demosaicAlgo = DemosaicAlgo::Ahd;

    /* The Raw panel's two decode choices (greycard trials on, Winnow engine):
         Faster  AHD + PMRID: the shipping decode.
         Better  Dual AMaZE (AMaZE + VNG4) + greycard's balanced denoise network.
       Each sets demosaicAlgo and denoiseTier; Other is any mix Preferences made. */
    enum class DecodeChoice { Other, Faster, Better };
    static constexpr DemosaicAlgo kBetterDemosaic = DemosaicAlgo::DualAmaze;
    static constexpr DenoiseTier kBetterDenoise = DenoiseTier::Balanced;
    DecodeChoice decodeChoice() const {
        if (demosaicAlgo == DemosaicAlgo::Ahd && denoiseTier == DenoiseTier::Off)
            return DecodeChoice::Faster;
        if (demosaicAlgo == kBetterDemosaic && denoiseTier == kBetterDenoise)
            return DecodeChoice::Better;
        return DecodeChoice::Other;
    }

    /* "Assess", the Raw panel's checkbox: while on, Develop decodes the current raw as
       Faster and as Better in the background, keeps each (DecodeCompare, MW) and shows
       how long each stage took in a table in the loupe's bottom right corner; flipping
       the radios then shows a kept variant without decoding (and, once each has been
       seen at full resolution, without rendering). Up to four full decodes of the
       image in memory. Persisted as Greycard/decodeCompare. */
    bool decodeCompare = false;

    /* M5: the Remove (RORem) replace tool's sampler (Utilities/inference/roremfill.h):
       LCM over 4 steps (the LoRA UNet, 3 calls) when false, RORem's own Euler over 25
       (24 calls, about eight times as long) when true. Only Remove spots change. */
    bool removeEuler = false;

    /* F1: a PRINTER soft proof runs inside the output step on 16-bit rows (true), or at
       the display boundary on the 8-bit Rec.2020 frame (false, which bands saturated
       gradients a little). See Develop/softproof.h. Not a render key: a proof frame is
       never cached. Not touched by the hold. */
    bool proofRows = true;

    /* The headless tools (Winnow --dumpworking, developrender) are not the Rory build and
       read no settings; they opt in with greycard=1 on their command line, which sets
       this as well as enabled. Never set by the app. */
    bool allowHeadless = false;

    /* HOLD-TO-COMPARE: while ` is held in Develop (MW::setGreycardHold), every trial
       renders as A, the shipping behavior. Static and atomic because the renders that
       read it run on worker threads while the GUI thread flips it; a static member keeps
       the struct copyable for the tests. */
    static inline std::atomic<bool> holdA{false};

    /* Are trials switched on in the app (Preferences)? What the status-bar badge and the
       hold key test. Unaffected by the hold. */
    bool trialsOn() const { return enabled && isRory; }

    /* Is the B side rendering right now? What every trial's code tests. */
    bool active() const {
        return enabled && (isRory || allowHeadless)
               && !holdA.load(std::memory_order_relaxed);
    }

    StandardColor effectiveStandardColor() const {
        return active() ? standardColor : StandardColor::Off;
    }
    bool gamutOpActive() const { return active() && gamutOp; }
    bool vignetteCornerActive() const { return active() && vignetteCorner; }
    bool greyEdgeAwbActive() const { return active() && greyEdgeAwb; }
    bool hlOpposedActive() const { return active() && hlOpposed; }
    bool hlFillActive() const { return hlOpposedActive() && hlFill; }
    DenoiseTier effectiveDenoiseTier() const {
        return active() ? denoiseTier : DenoiseTier::Off;
    }
    DemosaicAlgo effectiveDemosaic() const {
        return active() ? demosaicAlgo : DemosaicAlgo::Ahd;
    }
    bool decodeCompareActive() const { return trialsOn() && decodeCompare; }

    /* The DECODE part: what the decoded base (WorkingImageCache, PmridCache, MW's
       denoised base) is filed under on top of its renderer, RawRender::Choice::tag().
       Empty when no decode trial is active, so shipping tags are unchanged. A decode
       reads this ONCE at its start and uses that answer throughout (RawFormat::Decode),
       so a hold that flips mid-decode cannot file pixels under the other side's tag.
         "|hl1[:f1|:f2][n]"  A2 opposed rebuild [+ learned fill]
         "|dm1".."|dm4"      A1 RCD / Dual (RCD) / AMaZE / Dual (AMaZE)
         "|dn<tier>"         A3 greycard's denoise network makes the denoised base */
    QString decodeKey() const {
        return active() ? decodeKeyWith(demosaicAlgo, denoiseTier) : QString();
    }

    /* The decode key the current A2 settings give with demosaic d and denoiser t,
       whatever the stored choices are: what Develop's decode compare makes each
       variant under. Assumes the trials are active. */
    QString decodeKeyWith(DemosaicAlgo d, DenoiseTier t) const {
        QString k;
        if (hlOpposed) {
            k = QStringLiteral("|hl1");
            if (hlFill)
                k += QStringLiteral(":f") + (hlFillGate ? "2" : "1")
                     + (hlFillFadeFirst ? "n" : "");
        }
        if (d != DemosaicAlgo::Ahd) k += QStringLiteral("|dm%1").arg(int(d));
        if (t != DenoiseTier::Off) k += QStringLiteral("|dn%1").arg(int(t));
        return k;
    }

    /* What each base actually depends on. The CLEAN base (WorkingImageCache) does not
       depend on the denoiser, so its key drops "|dn": flipping PMRID <-> Network does
       not re-decode it. The DENOISED base (PmridCache, MW's) made by greycard's network
       does not depend on the demosaic -- the network demosaics itself -- so its key
       drops "|dm" when "|dn" is there; PMRID's base is demosaiced after, so it keeps
       it. */
    static QString cleanPart(const QString &decodeKey) {
        const qsizetype at = decodeKey.indexOf(QLatin1String("|dn"));
        return at < 0 ? decodeKey : decodeKey.left(at) + decodeKey.mid(at + 4);
    }
    static QString denoisedPart(const QString &decodeKey) {
        if (!decodeKey.contains(QLatin1String("|dn"))) return decodeKey;
        const qsizetype at = decodeKey.indexOf(QLatin1String("|dm"));
        return at < 0 ? decodeKey : decodeKey.left(at) + decodeKey.mid(at + 4);
    }
    /* The demosaic a decode key asks for. */
    static DemosaicAlgo demosaicOf(const QString &decodeKey) {
        const qsizetype at = decodeKey.indexOf(QLatin1String("|dm"));
        if (at < 0) return DemosaicAlgo::Ahd;
        const int d = decodeKey.mid(at + 3, 1).toInt();
        return d > 0 && d < kDemosaicCount ? static_cast<DemosaicAlgo>(d)
                                           : DemosaicAlgo::Ahd;
    }
    static const char *demosaicName(DemosaicAlgo d) {
        switch (d) {
        case DemosaicAlgo::Rcd:       return "RCD";
        case DemosaicAlgo::Dual:      return "Dual RCD";
        case DemosaicAlgo::Amaze:     return "AMaZE";
        case DemosaicAlgo::DualAmaze: return "Dual AMaZE";
        default:                      return "AHD";
        }
    }
    /* A dual demosaic (the noise model is measured for it). */
    static bool isDual(DemosaicAlgo d) {
        return d == DemosaicAlgo::Dual || d == DemosaicAlgo::DualAmaze;
    }

    /* The render-key part: empty when nothing is active, so every existing key and cache
       entry is unchanged for a user who never turns a trial on. */
    QString key() const {
        if (!active()) return QString();
        const QString fill = !hlOpposed || !hlFill
                                 ? QString()
                                 : QString(hlFillGate ? ":hf2" : ":hf1")
                                       + (hlFillFadeFirst ? "n" : "");
        const QString dn = denoiseTier == DenoiseTier::Off
                               ? QString()
                               : QString(":dn%1").arg(int(denoiseTier));
        /* A1: absent for AHD, so every key from before the trial is unchanged. */
        const QString dm = demosaicAlgo == DemosaicAlgo::Ahd
                               ? QString()
                               : QString(":dm%1").arg(int(demosaicAlgo));
        return QString("|greycard=1:sc%1%2%3%4%5%6").arg(int(standardColor))
                                                     .arg(gamutOp ? ":gm1" : "")
                                                     .arg(vignetteCorner ? ":vc1" : "")
                                                     .arg(hlOpposed ? ":hl1" : "")
                                                     .arg(fill, dn + dm);
    }
};

extern Greycard greycard;       // defined in Main/global.cpp

/*
    The on/off trials, one row each: the headless tools' key (gc.<name>=0|1), the
    QSettings key, the field, and whether it acts at or before the input stage (then
    --dumpworking takes it and developrender refuses it; see parseToolArg). parseToolArg,
    MW::loadSettings and Preferences all read this table, so a new switch is one row
    here plus its caption in Preferences::addGreycard.
*/
struct GreycardFlag {
    const char *tool;
    const char *setting;
    bool Greycard::*field;
    bool inputStage;
};
inline constexpr GreycardFlag greycardFlags[] = {
    {"gc.gamut", "Greycard/gamutOp",        &Greycard::gamutOp,        false},
    {"gc.vig",   "Greycard/vignetteCorner", &Greycard::vignetteCorner, false},
    {"gc.greyedge", "Greycard/greyEdgeAwb", &Greycard::greyEdgeAwb,    false},
    {"gc.hl",    "Greycard/hlOpposed",      &Greycard::hlOpposed,      true},
    {"gc.hlfill", "Greycard/hlFill",        &Greycard::hlFill,         true},
    {"gc.hl2",   "Greycard/hlFillGate",     &Greycard::hlFillGate,     true},
    {"gc.hlff",  "Greycard/hlFillFadeFirst", &Greycard::hlFillFadeFirst, true},
    {"gc.proof16", "Greycard/proofRows",    &Greycard::proofRows,      false},
    {"gc.compare", "Greycard/decodeCompare", &Greycard::decodeCompare, false},
};

/*
    One command-line argument of a headless tool, shared so --dumpworking and
    developrender spell the trials the same way:

        greycard=1          opt in (sets enabled and allowHeadless); 0 opts out
        gc.sc=off|camwb|dual   C1/C2 "Winnow Standard color" (or 0|1|2)
        gc.gamut=0|1        C3 the Oklab gamut op at the output (default 1)
        gc.vig=0|1          F5 vignetting held at the calibration's corner (default 1)
        gc.greyedge=0|1     C5 grey-edge Auto white balance (default 1)
        gc.hl=0|1           A2 opposed highlight inpaint on the mosaic (default 1;
                            decode stage, so --dumpworking only)
        gc.hlfill=0|1       A2 the learned highlight fill after it (default 1; decode)
        gc.hl2=0|1          A2 the fill's hl-2 size gate (default 0; decode)
        gc.hlff=0|1         A2 the fade before the fill, not after (default 1; decode)
        gc.proof16=0|1      F1 printer soft proof on 16-bit rows (default 1; the app
                            only -- no headless tool proofs)
        gc.compare=0|1      A1 Develop's decode compare (the app only)
        gc.dm=ahd|rcd|dual|amaze|dualamaze  A1 the demosaic (or 0..4; default ahd;
                            dual = RCD + VNG4, dualamaze = AMaZE + VNG4; X-Trans: ahd
                            directional, the rest Markesteijn 3-pass; decode)
        gc.dn=off|fast|balanced|best   A3 greycard's learned raw denoise in place of
                            PMRID (or 0..3; default balanced; decode, and only where the
                            decode makes a Denoise raw base: --dumpworking denoise=1)

    Returns 1 when it was a greycard argument and was applied, 0 when the key is not a
    greycard one (the caller handles it), -1 when the value is bad (err says why).
    inputStage is set for a trial that acts on the INPUT stage or before it (the camera
    matrix and white balance, the decode): a .wkg dump is written after that stage, so such a trial has to be
    given to --dumpworking, and developrender refuses it.
*/
inline int parseToolArg(Greycard &g, const QString &key, const QString &value,
                        QString &err, bool &inputStage)
{
    inputStage = false;
    if (key == QLatin1String("greycard")) {
        if (value != QLatin1String("0") && value != QLatin1String("1")) {
            err = QString("greycard=%1: expected 0 or 1").arg(value);
            return -1;
        }
        g.enabled = g.allowHeadless = value == QLatin1String("1");
        return 1;
    }
    if (key == QLatin1String("gc.sc")) {
        inputStage = true;
        static const QStringList names = {"off", "camwb", "dual"};
        int sc = names.indexOf(value.toLower());
        if (sc < 0) {
            bool ok = false;
            sc = value.toInt(&ok);
            if (!ok || sc < 0 || sc > 2) sc = -1;
        }
        if (sc < 0) {
            err = QString("gc.sc=%1: expected off, camwb or dual").arg(value);
            return -1;
        }
        g.standardColor = static_cast<Greycard::StandardColor>(sc);
        return 1;
    }
    if (key == QLatin1String("gc.dn")) {
        inputStage = true;
        static const QStringList names = {"off", "fast", "balanced", "best"};
        int dn = names.indexOf(value.toLower());
        if (dn < 0) {
            bool ok = false;
            dn = value.toInt(&ok);
            if (!ok || dn < 0 || dn > 3) dn = -1;
        }
        if (dn < 0) {
            err = QString("gc.dn=%1: expected off, fast, balanced or best").arg(value);
            return -1;
        }
        g.denoiseTier = static_cast<Greycard::DenoiseTier>(dn);
        return 1;
    }
    if (key == QLatin1String("gc.dm")) {
        inputStage = true;
        static const QStringList names = {"ahd", "rcd", "dual", "amaze", "dualamaze"};
        int dm = names.indexOf(value.toLower());
        if (dm < 0) {
            bool ok = false;
            dm = value.toInt(&ok);
            if (!ok || dm < 0 || dm >= Greycard::kDemosaicCount) dm = -1;
        }
        if (dm < 0) {
            err = QString("gc.dm=%1: expected ahd, rcd, dual, amaze or dualamaze")
                      .arg(value);
            return -1;
        }
        g.demosaicAlgo = static_cast<Greycard::DemosaicAlgo>(dm);
        return 1;
    }
    for (const GreycardFlag &f : greycardFlags) {
        if (key != QLatin1String(f.tool)) continue;
        if (value != QLatin1String("0") && value != QLatin1String("1")) {
            err = QString("%1=%2: expected 0 or 1").arg(key, value);
            return -1;
        }
        g.*f.field = value == QLatin1String("1");
        inputStage = f.inputStage;
        return 1;
    }
    if (key.startsWith(QLatin1String("gc."))) {
        err = QString("unknown greycard trial %1").arg(key);
        return -1;
    }
    return 0;
}

} // namespace G

#endif // GREYCARD_H
