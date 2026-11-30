#ifndef DECODECOMPARE_H
#define DECODECOMPARE_H

#include <QObject>
#include <QHash>
#include <QMutex>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QAtomicInt>
#include <memory>
#include "Develop/greycard.h"
#include "Develop/workingimage.h"
#include "Metadata/imagemetadata.h"

/*
    GREYCARD TRIAL A1 -- ASSESS (the Raw panel's checkbox, G::Greycard::decodeCompare;
    notes/Documentation.md 11.6.11).

    While it is on, Develop decodes the current raw as each of the Raw panel's two
    choices, in the background, one after another:

                  clean base       Denoise raw base (only when the image is denoised)
        Faster    AHD              PMRID, then AHD
        Better    Dual AMaZE       greycard's balanced network (it demosaics itself)

    Each clean base goes into WorkingImageCache under its own tag (the image is pinned
    there while it is open in Develop, so both stay), and each denoised one is kept
    here (PmridCache holds about one 50 MP base, so it cannot). Flipping the radio then
    renders from a kept base with no decode, and MW keeps each choice's full-resolution
    frame once seen, so a second visit is instant (MW::setDecodeChoice).

    TIMINGS. Each row's time is the stage that differs, measured in that decode
    (RawFormat::TrialRun): the demosaic alone (Dual's noise measurement included);
    PMRID's model plus the demosaic after it; the network's whole run. The decodes run
    one at a time on their own thread, but share the CPU with whatever Develop is
    rendering, so a time taken during an edit reads high.

    MEMORY. Four full decodes of the image with denoise on (two without), each
    W*H*12 bytes: ~1.2 GB for 24 MP, ~3 GB for 61 MP. Dropped when the image changes,
    Develop is left or Assess goes off.
*/
class DecodeCompare : public QObject
{
    Q_OBJECT
public:
    enum class Variant { FasterDemosaic, FasterDenoise, BetterDemosaic, BetterDenoise };
    enum class State { Pending, Running, Done, Failed, Skipped };
    struct Row
    {
        Variant variant = Variant::FasterDemosaic;
        bool better = false;        // a Better row, else Faster
        bool denoise = false;       // the Denoise raw stage, else the demosaic
        QString label;              // "AHD", "PMRID", "Dual AMaZE", "Network (balanced)"
        State state = State::Pending;
        double ms = 0.0;            // the stage time (Done)
        int percent = 0;            // Running
        QString note;               // why Failed / Skipped
        bool current = false;       // the choice this row is part of is selected
    };

    explicit DecodeCompare(QObject *parent = nullptr);
    ~DecodeCompare() override;

    /*
        Make sure every variant of this image exists or is being made. m: fPath (a
        version key is fine: the source file is decoded), ISONum, model and rawInfo, read
        on the GUI thread. denoise: the image wants Denoise raw, so the denoised bases
        are made too. A no-op while the same image and variant set is done or running;
        a different image drops the old one's bases first.
    */
    void ensure(const ImageMetadata &m, bool denoise);
    void stop();                    // cancel the job and drop every base
    QString path() const;           // the image compared, empty when none
    bool isRunning() const;

    /* The table, in display order: Faster's demosaic and denoise, Better's. */
    QList<Row> rows() const;

    /* A kept DENOISED base: variant = G::Greycard::denoisedPart of the decode key.
       Null when not made (yet). Thread-safe. */
    std::shared_ptr<const WorkingImage> denoised(const QString &fPath, int iso,
                                                 const QString &variant) const;

signals:
    void changed();                 // a row moved (emitted from the worker; queue it)

private:
    struct Result
    {
        State state = State::Pending;
        double ms = 0.0;
        int percent = 0;
        QString note;
        std::shared_ptr<const WorkingImage> base;
    };
    struct Task { bool denoise; QString key; };     // key: the full decode key

    static QString resultKey(bool denoised, const QString &decodeKey);
    static QString fasterKey();     // the full decode keys of the two choices
    static QString betterKey();
    QList<Task> tasksFor(bool denoise) const;
    void run(quint64 gen, ImageMetadata m, QList<Task> tasks,
             std::shared_ptr<QAtomicInt> abort);
    void setResult(quint64 gen, const QString &key, const Result &r);
    void setProgress(quint64 gen, const QString &key, int percent);

    mutable QMutex mutex;
    QString fPath;                  // the image (row key)
    QString signature;              // fPath + task keys: ensure() no-ops on a match
    int iso = 0;
    quint64 generation = 0;
    bool running = false;
    std::shared_ptr<QAtomicInt> abortFlag;
    QHash<QString, Result> results;
    QThreadPool pool;
};

#endif // DECODECOMPARE_H
