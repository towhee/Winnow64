#ifndef VOLUMEMONITOR_H
#define VOLUMEMONITOR_H

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>

/*
    WHICH VOLUMES CAME AND WENT -- the one place Winnow learns that a drive was plugged in
    or unplugged.

    WHY IT EXISTS. The Library outlives the drives it indexes: an external drive (or card,
    or share) is catalogued, then unplugged, and its rows stay in the Library as Offline
    (Catalog::Availability). Offline is computed against the mount table when asked, but
    nothing asked again after the Library loaded -- so a drive plugged back in stayed
    Offline until the next reload, and one pulled while its rows were on screen stayed
    Present. This turns "the mount table changed" into one signal.

    HOW IT NOTICES. Each platform has a cheap native hint, and every hint lands in the
    same place -- check(), which compares a fresh MountSnapshot against the last one. A
    hint therefore never has to be exact; it only has to arrive.
      macOS    a QFileSystemWatcher on /Volumes: mounting creates the mount point there
               and unmounting removes it.
      Linux    the same on /media/<user>, /run/media/<user>, /media and /mnt -- whichever
               exist.
      Windows  WM_DEVICECHANGE, which WinNativeEventFilter already receives; MW forwards
               it to check().
      All      a poll every kPollMs, but ONLY while something the Library holds is
               offline (setPolling). A network share or a mount point outside the watched
               folders sends no hint at all, and a poll of the mount table is cheap enough
               to run while there is something to wait for -- and pointless otherwise.

    SETTLED, NOT IMMEDIATE. A volume appears in the mount table before it is ready to
    read, and an unmount can arrive as several directory events. A hint starts a short
    single-shot timer, and check() runs once again a little later still, so a burst costs
    one or two comparisons and a slow mount is not missed.

    GUI THREAD. QStorageInfo::mountedVolumes is a getmntinfo / GetLogicalDrives walk --
    microseconds to a millisecond -- so it runs here rather than on a pool thread.
*/
class VolumeMonitor : public QObject
{
    Q_OBJECT
public:
    explicit VolumeMonitor(QObject *parent = nullptr);

    /*  Poll the mount table while true. MW turns it on while the Library holds rows or
        anchors whose volume is not mounted, so an absent drive is noticed coming back
        even on a platform or mount point that sends no event. */
    void setPolling(bool on);

    /*  The volume roots mounted at the last check, as MountSnapshot spells them. */
    QStringList roots() const { return last; }

    /*  A human name for a volume root: "Yukon" for /Volumes/Yukon, "E:" for E:/. */
    static QString displayName(const QString &root);

public slots:
    /*  A hint that the mount table may have changed. Coalesced; safe to call often. */
    void hint();
    /*  Compare now. Emits volumesChanged if the mounted set differs from the last one. */
    void check();

signals:
    /*  mounted / unmounted are volume roots, as MountSnapshot::rootOf records them in the
        index's vol columns, so a receiver can match them against stored rows directly. */
    void volumesChanged(const QStringList &mounted, const QStringList &unmounted);

private:
    void watchMountParents();

    QStringList last;
    QFileSystemWatcher watcher;
    QTimer settle;              // hint -> check, coalesced
    QTimer recheck;             // a second look, for a volume slow to become ready
    QTimer poll;                // only while setPolling(true)

    static constexpr int kSettleMs = 750;
    static constexpr int kRecheckMs = 3000;
    static constexpr int kPollMs = 5000;
};

#endif // VOLUMEMONITOR_H
