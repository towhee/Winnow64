#ifndef CLOUDDOWNLOAD_H
#define CLOUDDOWNLOAD_H

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <atomic>
#include <memory>

/*
    DOWNLOAD A CLOUD PLACEHOLDER WHEN THE USER OPENS IT.

    A file in iCloud Drive, OneDrive or Dropbox may be a placeholder: listed, with its
    real size and dates, but its bytes still in the cloud (Utilities/cloudroots.h).
    Nothing in Winnow reads one in the background -- the readers, the metadata parser
    and the decoder all refuse it -- because opening it is what downloads it. Browsing
    a cloud folder therefore costs nothing and fetches nothing.

    Opening one image in Loupe or Develop is the user asking for its pixels, so that
    one file is downloaded at once (MW::fileSelectionChange, MW::loupeDisplay,
    MW::ensureDevelopWork call fetchIfInCloud):

      o ON A THREAD OF ITS OWN, one file at a time: the read blocks until the provider
        has delivered the bytes, which can be seconds or minutes, and must hold neither
        the GUI nor a pool thread. Later requests queue.
      o ANNOUNCED. While the downloading image is the one on screen (setWatched), a
        popup names it, its provider, its size, the bytes so far and the seconds
        elapsed, updated twice a second -- so a slow network reads as a slow network,
        not a hang. After 30 s with nothing arriving it says so. Navigating away leaves
        the download running quietly; coming back shows the popup again.
      o A FAILURE IS TOLD (offline, provider error): a popup with the reason, and the
        loupe's chip keeps it (failure()). The same image is not retried for
        kRetryAfterMs, so a Develop render loop cannot turn one failure into a storm.
      o ON SUCCESS MW makes it an ordinary file: Present, its metadata and thumbnail
        read again, the decoder's InCloud verdict invalidated (see the finished
        handler in MW::createFSTree).

    HOW THE DOWNLOAD IS ASKED FOR: by reading the file to the end. Every provider
    materializes a placeholder on read, on macOS and Windows alike, so there is no
    provider API to call; the bytes read are counted for the progress line, and the
    file's dataless flag is checked afterwards.
*/
class CloudDownload : public QObject
{
    Q_OBJECT

public:
    static CloudDownload &instance();   // GUI thread

    /*  If key's file (a version's master) is a cloud placeholder, download it and
        return true: the caller must not open it now. False for an ordinary file. */
    bool fetchIfInCloud(const QString &key);
    /*  The image on screen. The popup shows only while it is the one downloading. */
    void setWatched(const QString &key);

    bool isPending(const QString &path) const;      // queued or downloading
    /*  Esc: the download running stops at its next 4 MB, the queue is dropped. True when
        there was one. The provider may finish fetching on its own; the image stays In
        cloud until it is opened again. */
    bool cancel();
    QString failure(const QString &path) const;     // the last failure's reason, or empty

    static constexpr int kRetryAfterMs = 15000;
    static constexpr int kStalledMs = 30000;

signals:
    void finished(const QString &path, bool ok, const QString &error);
    /*  Queued, started, finished: the loupe's chip text changed. */
    void stateChanged(const QString &path);

private:
    explicit CloudDownload(QObject *parent = nullptr);
    void startNext();
    void onTick();
    void onDone(const QString &path, bool ok, const QString &error);
    QString popupText() const;

    QStringList queue;
    QString running;
    QString watched;
    QHash<QString, QString> failures;
    QHash<QString, qint64> failedAtMs;
    std::shared_ptr<std::atomic<qint64>> bytesDone;
    std::shared_ptr<std::atomic<bool>> stopFlag;
    qint64 bytesTotal = 0;
    qint64 lastBytes = 0;
    qint64 lastProgressMs = 0;
    QElapsedTimer clock;
    QTimer tick;
    bool popupShown = false;
};

#endif // CLOUDDOWNLOAD_H
