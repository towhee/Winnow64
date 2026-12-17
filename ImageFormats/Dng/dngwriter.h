#ifndef DNGWRITER_H
#define DNGWRITER_H

#include <QDateTime>
#include <QImage>
#include <QSize>
#include <QString>

#include <cstdint>
#include <functional>

/*
    A LINEAR RAW DNG WRITER -- Winnow's first DNG writer, for the Image Merge results
    (ImageMerge/hdrmergejob.cpp). Writes what DngRaw::UnpackLinear reads back:

        IFD 0      a 256 px JPEG thumbnail (NewSubfileType 1) carrying the DNG and camera
                   tags: DNGVersion, UniqueCameraModel, ColorMatrix1 (D65), AsShotNeutral,
                   BaselineExposure, Orientation, Make/Model, Exif
        SubIFD 1   the image: Linear Raw (Photometric 34892), 3 samples of 16-bit HALF
                   FLOAT (SampleFormat 3), WhiteLevel 1, NoiseProfile; either LOSSLESS
                   JPEG XL tiles (DNG 1.7, Compression 52546, 512 px, what Lightroom's
                   merges use) or, in a build without libjxl, uncompressed strips
                   (DNG 1.4)
        SubIFD 2   when Linear::mask is set, a transparency mask (NewSubfileType 4,
                   Photometric 4, 8 bits, Deflate strips): which pixels of the image are
                   picture (a panorama's canvas is a rectangle; Lightroom reads the mask
                   and shows the rest as empty)
        SubIFD 3   a full-size JPEG preview (NewSubfileType 1), sRGB -- what Browse shows
                   (DNG::parse takes the largest JPEG as the preview, the smallest as the
                   thumbnail)
        Exif IFD   the reference frame's exposure, lens and capture time
        XMP        IFD 0's XMLPacket (tag 700) when Linear::xmp is set (a panorama's
                   non-destructive crop, as Lightroom stores it)

    Half float, not 16-bit integer: a merge's range is many stops, and linear integer
    samples give about one stop a bit; a half keeps 11 bits of precision down to 2^-14 and
    fewer below. Values are stored times the caller's scale (1 / headroom: white at 1) and
    BaselineExposure says the stops back.

    LOSSLESS JPEG XL, measured 2026-12-17 on an 8672 x 5784 HDR merge: 287 MB of halves
    to 145 MB (greycard's Deflate + float predictor: 189 MB), 0.22 s to encode every tile
    in parallel and about as long to decode, every tile bit-exact.

    FILE ORDER. The header room is reserved first and written LAST: the image goes first,
    then the previews (which the caller may still be rendering on another thread while the
    image is encoded and written), then the IFDs with every offset known. The file is
    written beside its final name as "<name>.part" and renamed at the end, so a failure
    (disk full, Esc) never leaves half a file under the name.
*/
namespace DngWriter {

/* The tile side and libjxl effort of a compressed image (see the measurement above). */
constexpr int kTile = 512;
constexpr int kJxlEffort = 2;

/* The JPEG renderings: preview (full size, q90) and thumbnail (256 px, q85). */
struct Previews {
    QByteArray previewJpg, thumbJpg;
    QSize previewSize, thumbSize;
};
/* Both JPEGs from an sRGB preview; the thumbnail scaled from it when null. Thread-safe:
   the merge runs it beside the write. */
Previews EncodePreviews(const QImage &preview, const QImage &thumbnail = QImage());

/* Whether this build can write JPEG XL tiles (libjxl). */
bool CanCompress();

struct Linear;
/*
    An Exif block (a little-endian TIFF) describing lin as the DNG's IFD 0 and Exif IFD
    do -- camera, orientation, exposure, lens, dates, people -- with thumbJpg (sRGB, the
    pixels' stored orientation) as its IFD1 thumbnail when not empty. For the merge's
    JPEG XL output (Jxl::EncodeLinearHalf's Exif box), whose thumbnail Browse shows.
*/
QByteArray ExifTiff(const Linear &lin, const QByteArray &thumbJpg, QSize thumbSize);

struct Linear {
    int width = 0;
    int height = 0;
    /* Camera-native RGB, interleaved; written times scale (white = 1 in the file). */
    const float *rgb = nullptr;
    float scale = 1.0f;
    /* Or the samples already as half floats (IEEE binary16 bits, native order), scaled:
       written as they are, scale ignored. A panorama's canvas is held so (6 bytes a
       pixel instead of 12). */
    const uint16_t *half = nullptr;
    /* The transparency mask, width x height bytes (0 = not picture), or null. */
    const uint8_t *mask = nullptr;
    /* An XMP packet for IFD 0, or empty. */
    QByteArray xmp;
    /* Lossless JPEG XL tiles when the build has libjxl, else uncompressed strips. */
    bool compress = true;

    /* Color: the model's XYZ (D65) -> camera matrix and the as-shot neutral (camera RGB
       of a white, green 1). */
    float xyzToCam[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    float asShotNeutral[3] = {1, 1, 1};
    /* EV a reader brightens by: the camera's baseline plus log2(headroom). */
    float baselineExposure = 0.0f;
    /* NoiseProfile (S, O) in the stored levels; written when hasNoiseProfile. */
    bool hasNoiseProfile = false;
    double noiseProfile[2] = {0.0, 0.0};

    /* The reference frame's description. */
    QString make, model, uniqueCameraModel, lens, artist, copyright;
    QDateTime created;
    double exposureTime = 0.0;  // s
    double fNumber = 0.0;
    double focalLength = 0.0;   // mm
    int iso = 0;
    int orientation = 1;        // EXIF 1..8
    QString software;
    QString description;        // ImageDescription, e.g. "HDR merge of 3 frames"

    /* The previews, in the RAW's orientation (unrotated): previews(), when set, is asked
       once the image is written (it may wait on a render running meanwhile); else
       preview / thumbnail are encoded then. */
    std::function<Previews()> previews;
    QImage preview;
    QImage thumbnail;
};

/* What a write did, for the [MergeTime] probe. */
struct WriteStats {
    qint64 bytes = 0;
    bool compressed = false;
    double imageMs = 0.0;           // encode + write of the image
    double previewWaitMs = 0.0;     // waiting on Linear::previews
};

/* Write lin to path. False with *err set on any failure; nothing is left at path then.
   progress (optional) is called with the fraction of the image written, 0..1. */
bool WriteLinear(const QString &path, const Linear &lin, QString *err = nullptr,
                 const std::function<void(double)> &progress = {},
                 WriteStats *stats = nullptr);

/* Rows an uncompressed strip holds: ~1 MB strips, so a reader's parallel decode has work
   to share. */
int RowsPerStrip(int width);

} // namespace DngWriter

#endif // DNGWRITER_H
