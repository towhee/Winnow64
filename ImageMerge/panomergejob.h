#ifndef PANOMERGEJOB_H
#define PANOMERGEJOB_H

#include <QAtomicInt>
#include <QObject>
#include <QRectF>
#include <QStringList>

#include <functional>
#include <memory>

class QThread;

/*
    The panorama merge's job and choices, apart from ImageMerge/panomerge.h so MW includes
    no OpenCV. See panomerge.h for the merge itself.
*/
namespace PanoMerge {

struct Model;                           // panomerge.h
using ModelPtr = std::shared_ptr<const Model>;

/* The dialog's choices. */
struct Settings {
    int projection = -1;                // -1 Auto, else int(Pano::Projection)
    int boundaryWarp = 0;               // 0..100 (PanoRectangle::BoundaryWarp)
    bool autoCrop = true;
    bool fillEdges = false;
    bool autoSettings = false;
    /* The file: "dng" (Linear Raw, develops as a raw), "jxl" (scene-linear half floats,
       white balance applied) -- both keep the crop and Auto Settings as a recipe -- or
       a RENDERED "tif" / "png" (16-bit, transparent outside the picture) / "jpg", the
       crop and Auto Settings baked in, Winnow's rendering in sRGB. */
    QString format = "dng";
    bool rendered() const { return format == "tif" || format == "png" || format == "jpg"; }
};

/* A file the panorama reads besides raws: JPEG, TIFF, PNG, JPEG XL (ext lower case, no
   dot; MergeFrame::IsRendered, here for callers that include no OpenCV). */
bool ReadsRendered(const QString &ext);

} // namespace PanoMerge

/*
    The merge, off the GUI thread: from a Model (the dialog's) or from paths alone
    (analyzed first). Progress is in permille cells: analysis (when run here) 0-300, the
    blend to 850, edges to 900, the write to 1000. MW shows them in the status bar's
    Merge row; Esc stops between tiles and inside a decode.
*/
class PanoMergeJob : public QObject
{
    Q_OBJECT
public:
    struct Options {
        QStringList paths;
        PanoMerge::ModelPtr model;      // null: analyze first
        PanoMerge::Settings settings;
        QString out;                    // the DNG (absolute)
    };
    struct Result {
        bool ok = false;
        bool aborted = false;
        QString out;
        QString error;
        QStringList warnings;
        QStringList timings;            // "[PanoTime] ..."
        int width = 0, height = 0;      // the DNG
        int frames = 0, used = 0;
        QString projection;
        QRectF crop;                    // normalized; (0,0,1,1) without Auto Crop
        QString recipe;                 // the Develop sidecar blob (EditStack base64)
        double seconds = 0.0;
    };

    explicit PanoMergeJob(QObject *parent = nullptr);
    ~PanoMergeJob() override;

    bool isRunning() const { return thread != nullptr; }
    bool start(const Options &options);
    void abort() { abortFlag.storeRelease(1); }

    static constexpr int kCells = 1000;
    /* "<first frame's name>-Pano.<ext>" beside it, or -Pano-2... when taken. */
    static QString DefaultOutput(const QStringList &paths, const QString &ext = "dng");
    static bool reportTime;

signals:
    void stage(int cell, int cells, const QString &what);
    void finished(const PanoMergeJob::Result &result);

private:
    static Result Run(const Options &o, const QAtomicInt *abort,
                      const std::function<void(int, const QString &)> &step);
    QThread *thread = nullptr;
    QAtomicInt abortFlag;
    Result last;
};

Q_DECLARE_METATYPE(PanoMergeJob::Result)

#endif // PANOMERGEJOB_H
