#ifndef NETDRIVES_H
#define NETDRIVES_H

#include <QHash>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QStringList>
#include "Utilities/netservers.h"

class QSettings;

/*
    THE NETWORK DRIVES THE USER ADDED TO FOLDERS (Folders context menu > Add network
    drive), and how fast each one is.

    ONLY THESE. A network share is slow in ways a disk is not: Qt's own listing of one
    blocked the GUI thread for 10 to 1,058 ms on MacBookProRetina's Pictures (measured
    2026-12-30), where a local folder took 4 to 13. So Winnow touches no share the user
    did not ask for: one connected by Finder or Explorer stays out of Folders until it is
    added, and an added one is listed at startup, dimmed, and connected when it is
    clicked. Nothing here touches the network; the mount table is pushed in (setMounts).

    A DRIVE is a computer and one share of its. Its key ignores the spelling of the
    computer ("macbook-pro-retina.local" = "MacBookProRetina", NetServers::matchKey). The
    list is kept in settings ("NetworkDrives"); no user name and no password is.

    HOW FAST. Known only by reading: up to four 2 MB reads of an image in the first
    folder loaded from the drive in a session (measure, on a pool thread, not from the
    system's cache), then every whole-file read of the image on screen (NetFetch ->
    noteRead). The figure is the median of the last kSamples reads. Background reads are
    not counted: they share the link, so each looks slower than the drive is.

    Slow below kSlowMBps, fast above kFastMBps, and in between whatever it was, so a
    drive near the line does not flip back and forth. Not measured yet counts as slow
    (isSlow). The last figure is kept in settings, so a known drive starts right.

    WHAT SLOW CHANGES: no image counts in Folders (FSModel::data) and no read-ahead of the
    neighbors of the current image (ImageCache::setTargetRange).

    GUI thread, except isSlow, isNetwork, measure and noteRead, which any thread may call.
*/
class NetDrives : public QObject
{
    Q_OBJECT
public:
    enum class Speed { Unknown, Slow, Fast };

    struct Drive {
        QString computer;           // "MacBookProRetina"
        QString host;               // for a URL, as NetServers::Server::host
        QString share;              // "Pictures"
        QString path;               // where it is mounted now; empty = not connected
        double mbps = 0;            // the last measured speed; 0 = never measured
        Speed speed = Speed::Unknown;

        QString key() const { return NetDrives::key(computer, share); }
        QString title() const { return share + " (" + computer + ")"; }
        bool isConnected() const { return !path.isEmpty(); }
    };

    static constexpr double kSlowMBps = 25;
    static constexpr double kFastMBps = 35;
    static constexpr int kSamples = 9;

    static NetDrives &instance();
    explicit NetDrives(QObject *parent = nullptr);

    /*  Read the list from settings, and keep saving to it. Before the first use. */
    void load(QSettings *settings);

    QList<Drive> drives() const;                // by name
    bool contains(const QString &key) const;
    Drive drive(const QString &key) const;      // empty share when not in the list
    void add(const NetServers::Share &share);
    void remove(const QString &key);

    /*  The network shares the system has mounted now (NetServers::shares). */
    void setMounts(const QList<NetServers::Share> &shares);
    /*  Every mounted share, and those among them that were not added: hidden. */
    QStringList mountPaths() const;
    QStringList hiddenPaths() const;
    /*  The mounted share path is on; its path is empty when it is on none. */
    NetServers::Share shareOf(const QString &path) const;

    /*  ANY THREAD. */
    bool isNetwork(const QString &path) const;
    bool isSlow(const QString &path) const;     // false for a path on no share
    /*  Time the drive filePath is on by reading some of it, once a session per drive.
        Returns at once; the reading is done on a pool thread. */
    void measure(const QString &filePath);
    void noteRead(const QString &filePath, qint64 bytes, double ms);

    /* Pure helpers, exposed for tests. */
    static QString key(const QString &computer, const QString &share);
    static Speed classify(double mbps, Speed before);
    /*  "Slow, 7 MB/s", "Fast, 110 MB/s", "Not measured yet". */
    static QString speedText(double mbps, Speed speed);
    /*  smb://nas/photos, \\nas\photos, //nas/photos, nas/photos or nas. The share is
        empty when none is given. False when there is no computer in it. */
    static bool parseAddress(const QString &text, QString *host, QString *share);

signals:
    /*  The list, what is connected, or a speed changed. May be emitted from a worker
        thread: receivers in the GUI thread get it queued. */
    void changed();

private:
    void saveLocked();
    void applyMountsLocked();
    int onShareLocked(const QString &path) const;       // position in mounts, or -1
    int driveOnLocked(const QString &path) const;       // position in list, or -1

    mutable QMutex mutex;
    QList<Drive> list;
    QList<NetServers::Share> mounts;
    QHash<QString, QList<double>> samples;              // by key, this session
    QStringList measured;                               // keys, this session
    QSettings *store = nullptr;
};

#endif // NETDRIVES_H
