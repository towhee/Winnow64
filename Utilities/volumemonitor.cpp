#include "Utilities/volumemonitor.h"
#include "Cache/mountsnapshot.h"
#include "Main/global.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

VolumeMonitor::VolumeMonitor(QObject *parent)
    : QObject(parent)
{
    last = MountSnapshot::take().roots;

    settle.setSingleShot(true);
    settle.setInterval(kSettleMs);
    connect(&settle, &QTimer::timeout, this, [this] {
        check();
        recheck.start();
    });

    recheck.setSingleShot(true);
    recheck.setInterval(kRecheckMs);
    connect(&recheck, &QTimer::timeout, this, &VolumeMonitor::check);

    poll.setInterval(kPollMs);
    connect(&poll, &QTimer::timeout, this, &VolumeMonitor::check);

    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, &VolumeMonitor::hint);
    watchMountParents();
}

void VolumeMonitor::watchMountParents()
{
/*
    The folders a removable volume is mounted INTO. Watching the parent rather than the
    volume is what makes this work for a drive that is not there yet: the event that
    matters is a new entry appearing in the parent. Windows has no such folder; it is
    driven by WM_DEVICECHANGE through hint().
*/
    QStringList parents;
#if defined(Q_OS_MAC)
    parents << "/Volumes";
#elif defined(Q_OS_LINUX)
    const QString user = qEnvironmentVariable("USER");
    if (!user.isEmpty()) parents << "/media/" + user << "/run/media/" + user;
    parents << "/media" << "/mnt";
#endif
    for (const QString &p : std::as_const(parents)) {
        if (QFileInfo(p).isDir() && !watcher.directories().contains(p))
            watcher.addPath(p);
    }
}

void VolumeMonitor::setPolling(bool on)
{
    if (on == poll.isActive()) return;
    if (on) poll.start();
    else poll.stop();
}

void VolumeMonitor::hint()
{
    settle.start();
}

void VolumeMonitor::check()
{
    const QStringList now = MountSnapshot::take().roots;
    const QSet<QString> before(last.cbegin(), last.cend());
    const QSet<QString> after(now.cbegin(), now.cend());
    if (before == after) return;

    QStringList mounted, unmounted;
    for (const QString &r : now)  if (!before.contains(r)) mounted << r;
    for (const QString &r : last) if (!after.contains(r))  unmounted << r;
    last = now;

    /*  A Linux /media/<user> folder is created by the first mount after login, so it may
        not have existed when the watcher was set up. */
    watchMountParents();

    if (G::isLogger)
        G::log("VolumeMonitor::check", "mounted " + mounted.join(", ") +
               " unmounted " + unmounted.join(", "));
    emit volumesChanged(mounted, unmounted);
}

QString VolumeMonitor::displayName(const QString &root)
{
    QString r = QDir::fromNativeSeparators(root);
    while (r.size() > 1 && r.endsWith('/')) r.chop(1);
#ifdef Q_OS_WIN
    if (r.size() == 2 && r.at(1) == ':') return r;
#endif
    const int slash = r.lastIndexOf('/');
    const QString name = slash >= 0 ? r.mid(slash + 1) : r;
    return name.isEmpty() ? r : name;
}
