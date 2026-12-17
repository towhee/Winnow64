#ifndef JXL_H
#define JXL_H

#include <QByteArray>
#include <QImage>
#include <QString>
#include <functional>
#include <vector>

class QFile;
class IFD;
class Exif;
class GPS;
class ImageMetadata;
class MetadataParameters;

/*
    STANDALONE JPEG XL (.jxl) FILES -- decode, thumbnail and metadata, on libjxl.

    Qt 6.11 has no JPEG XL image plugin on Mac or Windows (Linux kimageformats has one),
    so Winnow decodes .jxl itself everywhere, with the libjxl it already links for DNG 1.7
    (ImageFormats/Dng/dngjxl.cpp; WINNOW_HAVE_JXL). Without libjxl Available() is false,
    every call fails, and Metadata::initSupportedFiles does not list .jxl at all -- a
    build never shows files it cannot open.

    ORIENTATION IS LEFT TO WINNOW. Every decode keeps the stored pixel orientation
    (JxlDecoderSetKeepOrientation) and Info::orientation reports the codestream's, so
    .jxl is in Metadata::rotateFormats and rotates exactly as a JPEG does, user rotation
    included. The codestream orientation wins over any Exif one (the spec says so).

    COLOR. The decoded pixels are described by Info::icc (the profile libjxl reports for
    JXL_COLOR_PROFILE_TARGET_DATA), which Metadata stores as m.iccBuf, so .jxl is in
    iccFormats and is color managed like a JPEG. A lossy (XYB) file whose original
    profile cannot be expressed as an enum would come out LINEAR sRGB, which bands in
    8 bits; every decode asks for the sRGB transfer curve on the same primaries instead
    (no CMS needed for an XYB image). All three decodes make the same request, so the
    thumbnail, the loupe and m.iccBuf always agree. Grayscale files decode to RGB and
    report no profile.

    Not handled: HDR (PQ/HLG) files decode but are not tone mapped; an animation shows its
    first frame; a losslessly recompressed JPEG is decoded, not reconstructed.
*/
namespace Jxl {

bool Available();

/* A linear file's primaries (D65 white), for a SCENE-LINEAR file (IsSceneLinear). */
enum class Primaries { Unknown, sRGB, P3, Rec2020 };

struct Info {
    int width = 0;              // stored (unoriented) size
    int height = 0;
    int bitsPerSample = 0;
    int orientation = 1;        // 1-8, EXIF semantics
    int colorChannels = 0;      // 1 gray, 3 color
    bool hasAlpha = false;
    bool isXyb = false;         // lossy VarDCT / XYB-encoded
    bool havePreview = false;
    int previewWidth = 0;
    int previewHeight = 0;
    bool isAnimated = false;
    QByteArray icc;             // profile of the decoded pixels; empty = gray/unknown
    /* Floating-point samples (exponent bits > 0), and the file's own encoding when it
       is linear with known primaries and a D65 white: what IsSceneLinear reads. */
    bool isFloat = false;
    bool isLinear = false;
    Primaries primaries = Primaries::Unknown;
};

/*
    SCENE-LINEAR FILES -- a floating-point, lossless (not XYB), RGB file stored LINEAR on
    sRGB, P3 or Rec.2020 primaries with a D65 white: what Winnow's HDR merge writes as
    JPEG XL (ImageMerge/hdrmergejob.h). Such a file is not a picture but scene data, its
    values above 1 real, so ImageDecoder takes it to Develop as scene-referred floats
    (DecodeLinear + InputTransform::FromLinear) rather than through the 8-bit decode,
    which would clip it. Its thumbnail is the Exif box's IFD1 JPEG, which the merge
    renders; without one DecodeThumb falls back to the 8-bit decode, linear and clipped.
*/
bool IsSceneLinear(const Info &info);

/* The whole image as interleaved float RGB, the file's own values (no color
   conversion), in stored orientation. info is filled from the header. Fails unless the
   file IsSceneLinear. */
bool DecodeLinear(const QString &fPath, std::vector<float> &rgb, Info &info,
                  QString *err = nullptr);

/*
    WRITE A SCENE-LINEAR FILE: w x h interleaved float RGB times scale, stored as 16-bit
    HALF FLOATS, LOSSLESS (every half reads back bit for bit), linear on `primaries`
    (D65). orientation (EXIF 1-8) goes in the codestream; the pixels stay as stored.
    exifTiff, when not empty, is a TIFF block written as an uncompressed Exif box ahead
    of the codestream, so its IFD1 thumbnail is usable in place (Thumb::loadFromJxl).
    effort is libjxl's 1..9 (the merge uses 2; see DngJxl::EncodeHalfLossless). The
    encode runs on the global QThreadPool. Written as "<path>.part" and renamed: a
    failure leaves no file.
*/
bool EncodeLinearHalf(const QString &path, const float *rgb, int w, int h, float scale,
                      Primaries primaries, int orientation, int effort,
                      const QByteArray &exifTiff, QString *err = nullptr);

/* The codestream header and color profile: reads only as far into the file as they
   reach. */
bool ReadInfo(QFile &file, Info &info, QString *err = nullptr);

/*
    The whole image, in stored orientation. Format_RGBX8888 / RGBA8888, or with
    keepDepth and a file of more than 8 bits, Format_RGBX64 / RGBA64. No caller asks for
    depth yet: InputTransform::FromImage reduces every non-raw image to 8 bits before
    Develop (see ImageDecoder::load). threaded spreads the decode over the global
    QThreadPool through a libjxl parallel runner.
*/
bool Decode(const QString &fPath, QImage &image, bool keepDepth = false,
            bool threaded = true, QString *err = nullptr);

/*
    A thumbnail whose long side is about longSide (never upscaled), in stored
    orientation, cheapest source first:
      1. the codestream's PREVIEW FRAME, if it has one at least longSide long;
      2. whatever tryOther supplies (the Exif IFD1 JPEG): called once, after the preview
         has been ruled out; returning true stops here with source Other;
      3. the 1:8 DC image of a lossy file (JXL_DEC_FRAME_PROGRESSION + FlushImage);
      4. a full decode.
    Steps 3 and 4 downsample into a small buffer as libjxl hands rows over, so a
    thumbnail never allocates a full-size image, and run on the pool: single-threaded, a
    24 MP lossless file took 4.5 s. The DC step is worth having -- 58 ms against 90 ms
    for a full decode of a 24 MP lossy file -- though libjxl upsamples the DC to full
    resolution on the flush (it has no reduced-size output).
*/
enum class ThumbSource { None, Preview, Other, DC, Full };
bool DecodeThumb(const QString &fPath, int longSide, QImage &image, ThumbSource &source,
                 const std::function<bool()> &tryOther = nullptr, QString *err = nullptr);
const char *ThumbSourceName(ThumbSource s);

/*
    A brob box's payload: the 4-byte inner box type, then Brotli data. Returns the inner
    type and the unpacked bytes. Fails (err says why) when libjxl was built without box
    decompression.
*/
bool DecompressBrob(const QByteArray &payload, QByteArray &type, QByteArray &out,
                    QString *err = nullptr);

/*
    EXPORT. Writes img (upright, already in `space`) to path as a JPEG XL container.
    lossless writes every pixel exactly and ignores quality; otherwise quality 1..100
    maps through libjxl's JxlEncoderDistanceFromQuality (about JPEG's scale). A Format_RGBX64 /
    RGBA64 image is written at 16 bits, anything else at 8; alpha is kept when the
    image has it. The color space is written as a JPEG XL color encoding rather than an
    ICC profile: compact, and a decoder can deliver a lossy file straight into it. The
    encode runs on the global QThreadPool. A failed write leaves no file.
*/
enum class Space { sRGB, DisplayP3, AdobeRGB };
bool Encode(const QImage &img, const QString &path, int quality, bool lossless,
            Space space, QString *err = nullptr);

/*
    Metadata::parseJXL: size, orientation, bit depth and profile from the codestream;
    Exif (camera fields, GPS, the IFD1 thumbnail's offset) and XMP from the boxes,
    Brotli-packed or not. p.file is open.
*/
bool ParseMetadata(MetadataParameters &p, ImageMetadata &m, IFD *ifd, Exif *exif,
                   GPS *gps);

} // namespace Jxl

#endif // JXL_H
