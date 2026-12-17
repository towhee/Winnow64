#ifndef NETFETCH_H
#define NETFETCH_H

#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QWaitCondition>
#include <atomic>
#include <functional>
#include <memory>

/*
    READ A LARGE FILE ON A NETWORK SHARE ONCE, IN ORDER, WITH PROGRESS, AND STOPPABLE.

    WHY. A decoder that needs the whole file (a TIFF with no thumbnail of its own, the
    loupe's full image) reads it at the speed of the link. Measured 2026-12-16 on
    MacBookProRetina's Pictures share from Quark: 3 to 11 MB/s, so one 272 MB TIFF of
    "2017-10-14_Focus stack" took 24-34 s. MetaRead ran all 11 of the folder's TIFFs at
    once (one reader each), sharing the link at under 1 MB/s apiece: none finished for
    minutes, the grid stayed blank with no word why, some reads failed, and a libtiff
    decode of a mapped page that could not be read killed Winnow (SIGBUS).

    HOW. The caller -- a Reader making a thumbnail (Image/thumb.cpp), an ImageDecoder
    (Cache/imagedecoder.cpp) -- asks fetch() before it opens the file. fetch() reads the
    file to the end in 2 MB chunks and throws the bytes away: the system keeps them, so
    the decoder that opens the file next reads from memory (272 MB in 0.03 s on the
    second read, measured the same day). No decoder changes; any decoder benefits.

      o SLOTS. One FOREGROUND read -- the image on screen (setForeground) -- and at most
        kBackground others (thumbnails, the image cache's neighbors). No background read
        STARTS while the foreground image is waiting or reading, and one already reading
        PAUSES between chunks until it is done: the image on screen has the link to
        itself. Parallel reads add no speed on one link, they only make every result
        late.
      o READ LATELY. A file read in the last kWarmMs is taken as still in memory. Not
        longer: a file read 40 minutes earlier took its full 27 s again (measured).
      o ONE READ PER FILE. A second caller for a file being read waits for that read.
      o STOPPABLE AT ANY TIME, between 2 MB chunks (a quarter second at 9 MB/s):
          - Esc (MW::keyReleaseEvent -> cancelAll): every read and every wait ends,
            and the files are STOPPED: nothing new starts in the background, and a
            stopped file is not read again until the user asks for it -- selecting it
            (MW::updateNetForeground -> allow) -- or loads another folder (allow("")).
            What the user sees stops at once, even when a read() is stuck in a network
            stall and returns seconds later.
          - the caller's own abort (a folder change, an instance change, quitting),
            through the aborted() callback the caller passes.
          - moving to another image: the foreground read of the old one ends (not
            stopped -- coming back reads it again, faster for what was read).
      o TOLD. MW shows the foreground read in a held popup (name, computer, MB of MB,
        seconds, "Esc to stop"), the background ones in a status-bar row, and every
        failure (MW::createNetFetchUi). The loupe's chip says what happened to the image
        on screen (stateOf).

    WHICH FILES: on a network volume (VolumeInfo::kindOf), at least kMinBytes. A smaller
    file reads in about a second even on this link, as before. Reads that use only part
    of a file (a raw's embedded preview) do not ask.

    Thread-safe. The signals are emitted from worker threads; connect them queued.
*/

class NetFetch : public QObject
{
    Q_OBJECT
public:
    enum class Result { Ok, Cancelled, Aborted, Failed };
    enum class State { None, Waiting, Reading, Stopped, Failed };

    static NetFetch &instance();
    static constexpr qint64 kMinBytes = 8 << 20;
    static constexpr int kBackground = 2;

    /*  WORKER THREADS. Blocks until the file is read (Ok), the read is stopped
        (Cancelled), aborted() turns true (Aborted) or the read fails (Failed, *error).
        Returns Ok at once for a file that need not be read this way. */
    Result fetch(const QString &path, const std::function<bool()> &aborted,
                 QString *error = nullptr);
    static bool isLargeNetworkFile(const QString &path, qint64 *size = nullptr);

    /*  GUI THREAD. */
    void setForeground(const QString &path);    // "" when the loupe is not showing one
    QString foreground() const;
    bool cancelAll();                           // true when anything was waiting/reading
    /*  The user asked for path (selected it): its stop or failure is forgotten, and it
        may be read although the rest stay stopped. "" = a new load: forget them all. */
    void allow(const QString &path);

    struct Item {
        QString path;
        qint64 done = 0;
        qint64 total = 0;
        qint64 ms = 0;
        bool reading = false;                   // false: waiting for a slot
        bool foreground = false;
    };
    QList<Item> items() const;
    bool isBusy() const;
    State stateOf(const QString &path, qint64 *done = nullptr, qint64 *total = nullptr,
                  QString *error = nullptr) const;

signals:
    void started(const QString &path);
    /*  cancelAll stopped something (GUI thread, at once): the popup the progress UI
        held is the Esc handler's now. */
    void stoppedAll();
    void finished(const QString &path, int result, const QString &error);

private:
    explicit NetFetch(QObject *parent = nullptr);
    struct Job {
        std::atomic<qint64> done{0};
        qint64 total = 0;
        QElapsedTimer clock;
        bool reading = false;
        bool asForeground = false;
        bool finished = false;
        bool movedOn = false;
        /*  Stopped by cancelAll. Out of items() at once: a read() blocked in a network
            stall cannot be interrupted (one took 5 s to return, measured), and the
            user must see the stop now, not when the call comes back. */
        bool cancelled = false;
        Result result = Result::Ok;
        QString error;
    };
    QString warmKey(const QString &path, qint64 size) const;

    mutable QMutex mutex;
    QWaitCondition changed;
    QHash<QString, std::shared_ptr<Job>> jobs;  // waiting or reading
    QSet<QString> stopped;                      // "" = everything not yet started
    QSet<QString> asked;                        // allowed since the stop (allow)
    QHash<QString, QString> failed;
    QStringList warm;                           // read lately: path|size|mtime, LRU
    QHash<QString, qint64> warmAt;              // when, ms since epoch: kWarmMs
    QString fg;
    int cancelGeneration = 0;
    int readingBackground = 0;
    int readingForeground = 0;
};

#endif // NETFETCH_H
