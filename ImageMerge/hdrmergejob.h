#ifndef HDRMERGEJOB_H
#define HDRMERGEJOB_H

#include <QAtomicInt>
#include <QObject>
#include <QStringList>

#include <functional>

class QThread;

/*
    TOOLS > IMAGE MERGE > HDR...: one bracket merged off the GUI thread into a Linear Raw
    DNG beside its first frame. The order is greycard's (greycard-engine/src/merge/mod.rs
    hdr_of), with Winnow's raw decoder in place of greycard's stage walk:

      1. Every frame's metadata: its EXIF exposure (shutter x ISO / f^2). The reference
         is the middle exposure unless the dialog names one; the darkest goes last.
      2. The reference is decoded (RawFormat::Decode's camera-native base, at the Raw
         panel's Faster/Better quality) and held, with its clip mask.
      3. Each other frame, one at a time: decoded, its exposure MEASURED against the
         reference (HdrMerge::refineExposure), checked for movement and resampled onto
         the reference when it moved (MergeAlign, with Align on), its noise paired with
         the reference's (PairNoise), added to the sums, and let go. Before the darkest
         goes in, the reference is added; the darkest then fills what every frame
         clipped.
      4. The merge is held to the darkest frame's clip, rendered once at full size for
         the preview (Winnow's default rendering: Develop stage 0 + the default view
         transform), and written by DngWriter with its headroom, BaselineExposure (the
         body's baseline + the headroom's stops) and NoiseProfile.

    What is held at once: the reference and its mask, one frame and its mask, and the
    sums (4 floats a pixel) -- about 40 bytes a pixel, 1 GB for a 24 MP bracket of any
    length, plus a decode's own working set.

    Progress is in cells: 1 for the reference's decode, 2 for each other frame (decode,
    merge), 1 for the preview, 1 for the write. MW shows them in the status bar's Merge
    row (MW::onHdrMergeStage); Esc stops between stages and inside a decode.
*/
class HdrMergeJob : public QObject
{
    Q_OBJECT
public:
    struct Options {
        QStringList paths;
        int reference = -1;         // index into paths; -1 = the middle exposure
        bool align = true;          // check for movement and resample a moved frame
        QString out;                // the DNG to write (absolute)
    };
    struct Result {
        bool ok = false;
        bool aborted = false;
        QString out;
        QString error;              // the reason, when !ok && !aborted
        QStringList warnings;       // told to the user with the outcome
        QStringList timings;        // "[MergeTime] ..." lines
        int width = 0, height = 0;
        int frames = 0;
        int aligned = 0;            // frames resampled onto the reference
        double headroomStops = 0.0;
        double seconds = 0.0;
    };

    explicit HdrMergeJob(QObject *parent = nullptr);
    ~HdrMergeJob() override;

    bool isRunning() const { return thread != nullptr; }
    /* Starts the merge on its own thread; false (nothing started) while one runs. */
    bool start(const Options &options);
    /* Stop at the next stage, or inside the current decode. finished() still comes,
       with aborted set. */
    void abort() { abortFlag.storeRelease(1); }

    static int Cells(int frames) { return 2 * frames + 1; }
    /* "<first frame's name>-HDR.dng" beside it, or -HDR-2, -HDR-3... when taken. */
    static QString DefaultOutput(const QStringList &paths);
    /* Print the [MergeTime] lines (qDebug) after each merge. */
    static bool reportTime;

signals:
    /* cell of cells done; what = the stage now running, for the row's tooltip. */
    void stage(int cell, int cells, const QString &what);
    void finished(const HdrMergeJob::Result &result);

private:
    static Result Run(const Options &o, const QAtomicInt *abort,
                      const std::function<void(int, const QString &)> &step);
    QThread *thread = nullptr;
    QAtomicInt abortFlag;
    Result last;                // written by the thread, read once it has finished
};

Q_DECLARE_METATYPE(HdrMergeJob::Result)

#endif // HDRMERGEJOB_H
