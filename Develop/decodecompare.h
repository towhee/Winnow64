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
    GREYCARD TRIAL A1 -- THE DECODE COMPARE (Preferences > Greycard trials > "Decode
    compare", G::Greycard::decodeCompare; notes/Documentation.md 11.6.11).

    While it is on, Develop decodes the current raw once per choice the Raw panel's
    greycard radios offer, in the background, one after another:

        Demosaic   AHD (shipping)   RCD   Dual (RCD + VNG4)    -> the clean base
        Denoiser   PMRID            Network (greycard A3)      -> the Denoise raw base

    Each clean base goes into WorkingImageCache under its own tag (the image is pinned
    there while it is open in Develop, so all three stay), and each denoised one is kept
    here (PmridCache holds about one 50 MP base, so it cannot). PMRID's base depends on
    the demosaic that follows it, so it is made once per demosaic; greycard's network
    demosaics itself, so it is made once. Flipping a radio then renders from a kept base
    with no decode, and MW keeps each variant's full-resolution frame once seen, so a
    second visit is instant (MW::setDecodeTrial).

    TIMINGS. Each row's time is the stage that differs, measured in that decode
    (RawFormat::TrialRun): the demosaic alone for AHD / RCD / Dual (Dual including its
    noise measurement); PMRID's model plus the demosaic after it; the network's whole
    run. The decodes run one at a time on their own thread, but share the CPU with
    whatever Develop is rendering, so a time taken during an edit reads high.

    MEMORY. About seven full decodes of the image with denoise on (three without), each
    W*H*12 bytes: ~2 GB for 24 MP, ~5 GB for 61 MP. Dropped when the image changes or the
    compare goes off.
*/
class DecodeCompare : public QObject
{
    Q_OBJECT
public:
    enum class Variant { Ahd, Rcd, Dual, Pmrid, Network };
    enum class State { Pending, Running, Done, Failed, Skipped };
    struct Row
    {
        Variant variant = Variant::Ahd;
        QString label;              // "AHD", ..., "Network (balanced)"
        State state = State::Pending;
        double ms = 0.0;            // the stage time (Done)
        int percent = 0;            // Running
        QString note;               // why Failed / Skipped
        bool current = false;       // the radio this row stands for is selected
    };

    explicit DecodeCompare(QObject *parent = nullptr);
    ~DecodeCompare() override;

    /*
        Make sure every variant of this image exists or is being made. m: fPath (a
        version key is fine: the source file is decoded), ISONum, model and rawInfo, read
        on the GUI thread. denoise: the image wants Denoise raw, so the denoisers are
        compared too. A no-op while the same image and variant set is done or running;
        a different image drops the old one's bases first.
    */
    void ensure(const ImageMetadata &m, bool denoise);
    void stop();                    // cancel the job and drop every base
    QString path() const;           // the image compared, empty when none
    bool isRunning() const;

    /* The table, in display order, for the radios as they are now (the PMRID row shows
       the time with the selected demosaic). */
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
