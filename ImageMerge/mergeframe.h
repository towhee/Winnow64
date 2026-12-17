#ifndef MERGEFRAME_H
#define MERGEFRAME_H

#include "Develop/lensprofile.h"
#include "Develop/workingimage.h"

#include <QAtomicInt>
#include <QString>

#include <functional>
#include <memory>
#include <vector>

class ImageMetadata;
class QThread;

/*
    ONE FRAME OF A MERGE (Tools > Merge: HDR and Panorama): its decode, the thread it
    decodes ahead on, and -- for the panorama -- how a pixel of the frame AS THE USER SEES
    IT (turned to its orientation, its lens corrected) is found in the decoded pixels.

    The decode is Develop's camera-native base (RawFormat::Decode, the Winnow engine at
    the Raw panel's Faster/Better quality), with no recipe: no raw denoise, no develop.

    The pixels are never turned or lens-corrected themselves. A View maps a display pixel
    to where it lies in the decode, so a stage that resamples a frame anyway (the
    panorama's projection) folds the turn and the lens into its one resample, and only
    the small analysis copy is ever corrected on its own.
*/
namespace MergeFrame {

/* One decoded frame: its camera-native pixels and color, in the sensor's orientation. */
struct Decoded {
    std::vector<float> rgb;
    CameraColor cam;
    int width = 0, height = 0;
};

/* path's camera-native base, from WorkingImageCache when Develop already holds it
   (cached = true; copied, not moved), else decoded. why is set on failure. */
bool Decode(const QString &path, const ImageMetadata &m, Decoded &out, QString &why,
            const QAtomicInt *abort, bool &cached);

QString ShortName(const QString &path);

/* fn on its own thread, with the stack a raw decoder wants (a pool thread's 512 KB is
   not enough). wait() joins it; the destructor does too, so an early return never leaves
   a thread writing into freed memory. */
class Background
{
public:
    explicit Background(std::function<void()> fn);
    ~Background();
    Background(const Background &) = delete;
    Background &operator=(const Background &) = delete;
    void wait();
private:
    QThread *thread = nullptr;
};

/* One frame decoded ahead, on its own thread, while the one before it is used. */
struct Prefetch {
    Decoded frame;
    QString why;
    bool ok = false;
    bool cached = false;
    double ms = 0.0;
    std::unique_ptr<Background> run;
};

/* Starts p's decode of path. p and m must stay put until p.run is joined. */
void StartDecode(Prefetch &p, const QString &path, const ImageMetadata &m,
                 const QAtomicInt *abort);

/*
    A frame as the user sees it: turned by its EXIF orientation, its lens profile's
    distortion, TCA and vignetting corrected (LensProfile, output scale 1, so nothing of
    the field is cropped away). Coordinates are pixels, centers on integers.
*/
struct View {
    int sensorW = 0, sensorH = 0;   // the decode
    int orientation = 1;            // EXIF 1..8
    bool lens = false;              // the profile resolved and corrects something
    LensProfile::Coeffs k;
    LensProfile::Amounts a;
    LensProfile::Frame f;
    QString lensNote;               // the lens used, or why none, for the issue log

    bool turned() const { return orientation >= 5 && orientation <= 8; }
    int width() const { return turned() ? sensorH : sensorW; }
    int height() const { return turned() ? sensorW : sensorH; }

    /* Display (x, y) -> the corrected sensor frame (before the lens). */
    void toSensor(double x, double y, double &sx, double &sy) const;
    /* Display (x, y) -> where each channel samples the decode, and the vignetting gain
       there (1 without a profile). */
    LensProfile::Lookup source(double x, double y, float *gain = nullptr) const;
};

/* m's orientation and, when lens is true and LensDb resolves the shot, its profile. */
View MakeView(const ImageMetadata &m, int sensorW, int sensorH, bool lens);

/* The frame as the user sees it, shrunk so its long edge is longEdge (area average,
   then the view's map at that scale): interleaved camera RGB, w x h. */
std::vector<float> Shrunk(const Decoded &d, const View &v, int longEdge, int &w, int &h);

} // namespace MergeFrame

#endif // MERGEFRAME_H
