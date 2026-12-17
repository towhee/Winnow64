#ifndef DNGWRITER_H
#define DNGWRITER_H

#include <QDateTime>
#include <QImage>
#include <QString>

#include <functional>

/*
    A LINEAR RAW DNG WRITER -- Winnow's first DNG writer, for the Image Merge results
    (ImageMerge/hdrmergejob.cpp). Writes what DngRaw::UnpackLinear reads back:

        IFD 0      a 256 px JPEG thumbnail (NewSubfileType 1) carrying the DNG and camera
                   tags: DNGVersion 1.4, UniqueCameraModel, ColorMatrix1 (D65),
                   AsShotNeutral, BaselineExposure, Orientation, Make/Model, Exif
        SubIFD 1   the image: Linear Raw (Photometric 34892), 3 samples of 16-bit HALF
                   FLOAT (SampleFormat 3, DNG 1.4), uncompressed strips, WhiteLevel 1,
                   NoiseProfile
        SubIFD 2   a full-size JPEG preview (NewSubfileType 1), sRGB -- what Browse shows
                   (DNG::parse takes the largest JPEG as the preview, the smallest as the
                   thumbnail)
        Exif IFD   the reference frame's exposure, lens and capture time

    Half float, not 16-bit integer: a merge's range is many stops, and linear integer
    samples give about one stop a bit; a half keeps 11 bits of precision down to 2^-14 and
    fewer below (Lightroom's merges are half float too). Values are stored divided by the
    caller's headroom (white at 1) and BaselineExposure says the stops back.

    The file is written beside its final name as "<name>.part" and renamed at the end, so
    a failure (disk full, Esc) never leaves half a file under the name.
*/
namespace DngWriter {

struct Linear {
    int width = 0;
    int height = 0;
    /* Camera-native RGB, interleaved, already divided by the headroom (white = 1). */
    const float *rgb = nullptr;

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

    /* sRGB renderings, in the RAW's orientation (unrotated). preview should be the full
       size; thumbnail is made from it when null. */
    QImage preview;
    QImage thumbnail;
};

/* Write lin to path. False with *err set on any failure; nothing is left at path then.
   progress (optional) is called with the fraction of the image written, 0..1. */
bool WriteLinear(const QString &path, const Linear &lin, QString *err = nullptr,
                 const std::function<void(double)> &progress = {});

/* Rows a raw strip holds: ~1 MB strips, so a reader's parallel decode has work to
   share. */
int RowsPerStrip(int width);

} // namespace DngWriter

#endif // DNGWRITER_H
