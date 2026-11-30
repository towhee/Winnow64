#ifndef RAWFORMAT_H
#define RAWFORMAT_H

#include "Develop/rawrender.h"
#include <memory>
#include <functional>
#include <QImage>
#include <QFile>
#include <QString>
#include <QAtomicInt>
#include "Metadata/imagemetadata.h"
#include "ImageFormats/Raw/rawimage.h"
#include "Develop/editparams.h"
#include "Develop/workingimage.h"
#include "ImageFormats/Raw/pmrid.h"

/*
    Base class for full-sensor RAW decoding. The shared, camera-agnostic pipeline lives
    here in Decode(); the single piece that varies per vendor/format — turning the
    file's packed/compressed bitstream into a normalised CFA mosaic — is the pure-virtual
    UnpackCfa() hook that subclasses (CanonRaw, NikonRaw, ...) override.

    Demosaic and color conversion are deliberately NOT virtual: they operate on the
    normalised RawImage and are identical across cameras.

    Threading: construct one RawFormat per decode (see ImageDecoder). Each decoder thread
    owns its own instance and keeps all per-decode scratch in that instance — never share
    a single instance across threads. This is intentionally separate from the Metadata-
    owned parser singletons (Canon, Nikon, ...), even though a vendor's UnpackCfa() will
    live in the same .cpp as its parser.
*/
class RawFormat
{
public:
    virtual ~RawFormat() = default;

    /* Factory: build the RawFormat for a (lower-case, dot-less) file extension, or
       nullptr if the format has no sensor decoder yet. */
    static std::unique_ptr<RawFormat> Create(const QString &ext);

    /* Cheap membership test (no allocation) for "does this extension have a sensor
       decoder". Used to decide, without constructing a decoder, whether a decode will take
       the memory-heavy full-sensor path. Shares one extension->factory table with Create()
       (see rawformat.cpp), so the two can never drift out of sync. */
    static bool HasSensorDecoder(const QString &ext);

    /* A DNG whose largest embedded JPEG is only a thumbnail (longest edge under 1024 px,
       e.g. a Lightroom JPEG XL pano/HDR merge, whose real previews are JPEG XL). Such a
       file is decoded from the sensor data even in Preview mode -- the alternative is a
       256 px loupe. One definition for ImageDecoder (the decision) and ImageCache (the
       memory governor's concurrency cap). previewW/H are the WidthOrigPreview /
       HeightOrigPreview columns; 0 (unknown) is false. */
    static bool PreviewTooSmall(const QString &ext, int previewW, int previewH);

    /* Full sensor decode: file -> demosaiced, color-managed display QImage. When edit is
       non-null and non-identity, develop adjustments are applied in the linear working space
       (before the output transform). abort (when non-null) is polled between stages and inside
       the demosaic loop so a long decode can bail promptly on shutdown / navigation; an aborted
       decode returns false with lastError() == "Aborted".

       outWork (when non-null) receives the PRE-develop WorkingImage (post-RawColor, scene-
       linear) as a shared_ptr -- no pixel copy. The caller caches it (WorkingImageCache) so a
       later slider change re-renders via Develop + OutputTransform without re-decoding. The
       snapshot is always pre-develop: when edit is non-identity the develop runs on a private
       copy, leaving the shared image pristine.

       denoiseRaw applies the PMRID pre-demosaic raw denoiser (in-house/Winnow engine only) at
       full strength before demosaic, so outWork is the DENOISED pre-develop base. The default
       (false) leaves the decode clean -- the clean WorkingImage is cached, and the "Denoise raw"
       amount is produced by a separate denoiseRaw=true decode and blended (MW::ensureRawDenoise).
       No-op on the Apple engine (no CFA) and for non-Bayer patterns.

       outClean (when non-null AND denoiseRaw) additionally receives the CLEAN pre-develop base --
       the same mosaic demosaiced BEFORE PMRID -- so one decode (one UnpackCfa) yields both the
       clean and denoised bases that MW::ensureRawDenoise blends, instead of two separate decodes.
       Ignored when denoiseRaw is false (outWork is already the clean base).

       outDenoiseApplied (when non-null) reports whether PMRID ACTUALLY ran: false means the
       model did nothing (built without ONNX Runtime, pmrid.onnx missing, non-Bayer CFA), in
       which case the returned base is pixel-identical to the clean one. Without it a no-op
       denoise is indistinguishable from a successful one, and the caller reports a "Denoised"
       state it did not earn (MW::ensureRawDenoise).

       render is the RAW RENDERER for this image (Develop/rawrender.h) -- per image, so
       the caller passes the one its recipe resolves to; null = the app-wide default. It
       picks the engine and Apple version, gates PMRID (Winnow only), and tags the bases
       handed back (WorkingImage::rawRenderTag) for WorkingImageCache.

       trial (GREYCARD A1 decode compare, MW::ensureDecodeCompare; null otherwise): make
       the variant trial->decodeKey names instead of the live trial settings, run the
       denoiser even when PmridCache holds its base (the point is to time it) and
       publish nothing there, skip the identity render into out (out is left null: the
       caller wants only outWork), and hand back the stage times in trial->timing. */
    struct DenoiseTiming;
    struct TrialRun;
    bool Decode(QFile &file, const ImageMetadata &m, QImage &out,
                const EditParams *edit = nullptr,
                const QAtomicInt *abort = nullptr,
                std::shared_ptr<const WorkingImage> *outWork = nullptr,
                bool denoiseRaw = false,
                const std::function<void(int, int)> &denoiseProgress = {},
                std::shared_ptr<const WorkingImage> *outClean = nullptr,
                bool *outDenoiseApplied = nullptr,
                const RawRender::Choice *render = nullptr,
                TrialRun *trial = nullptr);

    QString lastError() const { return errMsg; }

    /* Stage timing of the most recent decode that ran PMRID -- either the interactive
       full-strength pass (denoiseRaw, MW::ensureRawDenoise) or the saved-edit pass (a
       display/export decode carrying a "Denoise raw" recipe). The probe for making
       denoised renders faster; PMRID::LastTiming() breaks pmridMs down further. Written
       on a decode thread, read anywhere (locked snapshot). All times in ms; a stage that
       did not run stays 0. */
    struct DenoiseTiming {
        bool valid = false;
        QString file;               // fileName() of the decode
        bool interactive = false;   // denoiseRaw pass vs saved-edit pass
        double unpackMs = 0.0;      // UnpackCfa
        double hotPixelMs = 0.0;    // HotPixel::Suppress
        int hotPixels = 0;          // photosites it replaced
        double blackMs = 0.0;       // SubtractBlack
        double cleanDemosaicMs = 0.0, cleanColorMs = 0.0;    // clean base for the blend
        double mosaicCopyMs = 0.0;  // saved-edit pass: RawImage copy PMRID mutates
        double pmridMs = 0.0;
        double denDemosaicMs = 0.0, denColorMs = 0.0;        // denoised base
        double blendMs = 0.0;       // saved-edit pass: Develop::BlendRawDenoise
        double pmridWaitMs = 0.0;   // PmridCache::acquire (blocked on another decode)
        /* Greycard A1: the Bayer demosaic used ("AHD", "RCD", "Dual") and, for Dual,
           the noise measurement its threshold came from (each base's own). */
        QString demosaic;
        double dualNoiseMs = 0.0;
        QString pmridReuse;         // "" = PMRID ran here, "cached" / "waited" = reused
        double totalMs = 0.0;       // Decode entry -> denoised base ready
        PMRID::Timing pmrid;        // THIS decode's PMRID breakdown
        QString Summary() const;
    };
    static DenoiseTiming LastDenoiseTiming();

    /* See Decode. */
    struct TrialRun {
        QString decodeKey;          // in: the variant (G::Greycard::decodeKeyWith)
        DenoiseTiming timing;       // out: this decode's stage times
    };

    /*
        The COLOR half of a decode on its own: the model's XYZ->camera matrix and the
        file's as-shot white-balance multipliers, with no sensor unpack and no pixels.

        Exists for the APPLE CORE IMAGE engine. That engine never calls UnpackCfa, so
        the makernote white balance -- which every vendor reads inside UnpackCfa -- never
        reached Develop, and the Temp/Tint row fell back to WhiteBalance::resolve's
        literal 6500 K / 0 on every raw file. Decode() calls this after a successful Core
        Image decode and hands the result to RawColor::Characterise.

        Each vendor's UnpackCfa calls the SAME function for its own camMul, so there is
        one definition of "where this format keeps its white balance" per format rather
        than two that can drift. It re-walks the file header, which is nothing next to a
        Core Image decode.

        Default: false, leaving info untouched -- a format with no override renders as it
        did before (matrix-derived neutral WB).
    */
    virtual bool ReadAsShotColor(QFile &file, const ImageMetadata &m, RawSensorInfo &info)
    { Q_UNUSED(file) Q_UNUSED(m) Q_UNUSED(info) return false; }

    /*
        What the FILE says about its own rendering, stamped onto a Winnow-engine decode's
        CameraColor: an embedded camera profile, a BaselineExposure, a gain table map (see
        CameraColor). Only DNG has any (DngRaw). Default: nothing, leaving cam as decoded.
        Not called for the Apple engine, which applies the file's own rendering itself.
    */
    virtual void StampRenderInfo(const QString &path, CameraColor &cam)
    { Q_UNUSED(path) Q_UNUSED(cam) }

protected:
    /* THE override point. Read the vendor bitstream described by m and produce a
       normalised CFA mosaic in raw (width/height/pattern/levels/matrix). */
    virtual bool UnpackCfa(QFile &file, const ImageMetadata &m, RawImage &raw) = 0;

    /*
        The other source shape: an image that is ALREADY DEMOSAICED but still scene-linear
        camera RGB -- a DNG "Linear Raw" (Photometric 34892), which is what Lightroom's
        pano/HDR merges and "Linear DNG" conversions write. Decode() asks this first;
        NotLinear (the default, and every CFA file) takes the UnpackCfa path. Ok fills
        raw's geometry and color (width/height/camMul/xyzToCam; cfa stays EMPTY) and rgb
        with W*H*3 floats, black-subtracted and normalised to 0..1, ready for
        RawColor::ToCameraNative -- demosaic and PMRID (a mosaic denoiser) do not apply.
        Failed sets errMsg.
    */
    enum class LinearResult { NotLinear, Ok, Failed };
    virtual LinearResult UnpackLinear(QFile &file, const ImageMetadata &m, RawImage &raw,
                                      std::vector<float> &rgb, const QAtomicInt *abort)
    { Q_UNUSED(file) Q_UNUSED(m) Q_UNUSED(raw) Q_UNUSED(rgb) Q_UNUSED(abort)
      return LinearResult::NotLinear; }

    /* Shared pre-demosaic step: per-2x2-position black subtraction + clip. */
    static void SubtractBlack(RawImage &raw);

    QString errMsg;
};

#endif // RAWFORMAT_H
