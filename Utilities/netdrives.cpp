#include "Utilities/netdrives.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QSettings>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>

#if defined(Q_OS_WIN)
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

/*  See netdrives.h. */

namespace {

constexpr qint64 kChunk = 2 << 20;
constexpr int kChunks = 4;
constexpr qint64 kBudgetMs = 2000;
constexpr double kMemoryMBps = 2000;    // no network drive reads this fast

bool under(const QString &path, const QString &root)
{
    if (root.isEmpty()) return false;
    const QString withSep = root.endsWith('/') ? root : root + "/";
#if defined(Q_OS_LINUX)
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#endif
    return path.startsWith(withSep, cs) || path.compare(root, cs) == 0
        || (root.endsWith('/') && path.compare(root.chopped(1), cs) == 0);
}

/*  Read up to kChunks x 2 MB from the start of the file, not from the system's cache,
    and report each chunk. */
template <typename Report>
void timedRead(const QString &path, Report report)
{
    QElapsedTimer budget;
    budget.start();
#if defined(Q_OS_WIN)
    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    HANDLE h = CreateFileW(native.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    // NO_BUFFERING needs a sector-aligned buffer: VirtualAlloc's is page-aligned
    void *buf = VirtualAlloc(nullptr, kChunk, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    for (int i = 0; buf && i < kChunks && budget.elapsed() < kBudgetMs; ++i) {
        QElapsedTimer t;
        t.start();
        DWORD n = 0;
        if (!ReadFile(h, buf, DWORD(kChunk), &n, nullptr) || n < DWORD(kChunk)) break;
        report(qint64(n), t.nsecsElapsed() / 1e6);
    }
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    CloseHandle(h);
#else
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
#if defined(Q_OS_MAC)
    ::fcntl(fd, F_NOCACHE, 1);
#elif defined(Q_OS_LINUX)
    ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
    QByteArray buf(kChunk, Qt::Uninitialized);
    for (int i = 0; i < kChunks && budget.elapsed() < kBudgetMs; ++i) {
        QElapsedTimer t;
        t.start();
        qint64 got = 0;
        while (got < kChunk) {
            const ssize_t n = ::read(fd, buf.data() + got, size_t(kChunk - got));
            if (n <= 0) break;
            got += n;
        }
        if (got < kChunk) break;
        report(got, t.nsecsElapsed() / 1e6);
    }
    ::close(fd);
#endif
}

} // namespace

NetDrives &NetDrives::instance()
{
    static NetDrives *self = new NetDrives;
    return *self;
}

NetDrives::NetDrives(QObject *parent) : QObject(parent) {}

QString NetDrives::key(const QString &computer, const QString &share)
{
    return NetServers::matchKey(computer) + "/" + share.toLower();
}

NetDrives::Speed NetDrives::classify(double mbps, Speed before)
{
    if (mbps <= 0) return before;
    if (mbps < kSlowMBps) return Speed::Slow;
    if (mbps > kFastMBps) return Speed::Fast;
    return before == Speed::Unknown ? Speed::Slow : before;
}

QString NetDrives::speedText(double mbps, Speed speed)
{
    if (mbps <= 0 || speed == Speed::Unknown) return tr("Not measured yet");
    const QString n = QString::number(mbps, 'f', mbps < 10 ? 1 : 0);
    return speed == Speed::Fast ? tr("Fast, %1 MB/s").arg(n) : tr("Slow, %1 MB/s").arg(n);
}

bool NetDrives::parseAddress(const QString &text, QString *host, QString *share)
{
    QString t = text.trimmed();
    t.replace('\\', '/');
    static const QRegularExpression scheme("^[A-Za-z]+:/+");
    const bool isUrl = scheme.match(t).hasMatch();
    if (isUrl && !t.startsWith("smb:", Qt::CaseInsensitive)) return false;
    t.remove(scheme);
    while (t.startsWith('/')) t.remove(0, 1);
    QString h = t.section('/', 0, 0);
    h = h.mid(h.lastIndexOf('@') + 1);                  // no user name is kept
    QString s = t.section('/', 1, 1);
    if (isUrl) s = QUrl::fromPercentEncoding(s.toUtf8());
    if (h.isEmpty() || h.contains(' ')) return false;
    if (host) *host = h;
    if (share) *share = s;
    return true;
}

void NetDrives::load(QSettings *settings)
{
    QMutexLocker lock(&mutex);
    store = settings;
    list.clear();
    if (!store) return;
    const int n = store->beginReadArray("NetworkDrives");
    for (int i = 0; i < n; ++i) {
        store->setArrayIndex(i);
        Drive d;
        d.computer = store->value("computer").toString();
        d.host = store->value("host").toString();
        d.share = store->value("share").toString();
        d.mbps = store->value("mbps").toDouble();
        d.speed = classify(d.mbps, store->value("fast").toBool() ? Speed::Fast
                                                                 : Speed::Unknown);
        if (!d.computer.isEmpty() && !d.share.isEmpty()) list << d;
    }
    store->endArray();
    applyMountsLocked();
}

void NetDrives::saveLocked()
{
    if (!store) return;
    store->remove("NetworkDrives");
    store->beginWriteArray("NetworkDrives", int(list.size()));
    for (int i = 0; i < list.size(); ++i) {
        store->setArrayIndex(i);
        store->setValue("computer", list[i].computer);
        store->setValue("host", list[i].host);
        store->setValue("share", list[i].share);
        store->setValue("mbps", list[i].mbps);
        store->setValue("fast", list[i].speed == Speed::Fast);
    }
    store->endArray();
}

void NetDrives::applyMountsLocked()
{
    for (Drive &d : list) {
        d.path.clear();
        for (const NetServers::Share &m : std::as_const(mounts))
            if (key(m.server, m.name) == d.key()) { d.path = m.path; break; }
    }
}

QList<NetDrives::Drive> NetDrives::drives() const
{
    QMutexLocker lock(&mutex);
    return list;
}

bool NetDrives::contains(const QString &k) const
{
    return !drive(k).share.isEmpty();
}

NetDrives::Drive NetDrives::drive(const QString &k) const
{
    QMutexLocker lock(&mutex);
    for (const Drive &d : list) if (d.key() == k) return d;
    return Drive();
}

void NetDrives::add(const NetServers::Share &share)
{
    if (share.name.isEmpty() || share.server.isEmpty()) return;
    {
        QMutexLocker lock(&mutex);
        Drive d;
        d.computer = share.server;
        d.host = share.host.isEmpty() ? share.server : share.host;
        d.share = share.name;
        for (const Drive &have : std::as_const(list)) if (have.key() == d.key()) return;
        list << d;
        std::sort(list.begin(), list.end(), [](const Drive &a, const Drive &b) {
            const int c = QString::compare(a.title(), b.title(), Qt::CaseInsensitive);
            return c ? c < 0 : a.key() < b.key();
        });
        applyMountsLocked();
        saveLocked();
    }
    emit changed();
}

void NetDrives::remove(const QString &k)
{
    {
        QMutexLocker lock(&mutex);
        if (!list.removeIf([&k](const Drive &d) { return d.key() == k; })) return;
        samples.remove(k);
        measured.removeAll(k);
        saveLocked();
    }
    emit changed();
}

void NetDrives::setMounts(const QList<NetServers::Share> &shares)
{
    {
        QMutexLocker lock(&mutex);
        auto same = [](const NetServers::Share &a, const NetServers::Share &b) {
            return a.path == b.path && a.name == b.name && a.server == b.server;
        };
        if (std::equal(shares.begin(), shares.end(), mounts.begin(), mounts.end(), same))
            return;
        mounts = shares;
        applyMountsLocked();
    }
    emit changed();
}

QStringList NetDrives::mountPaths() const
{
    QMutexLocker lock(&mutex);
    QStringList out;
    for (const NetServers::Share &m : mounts) out << m.path;
    return out;
}

QStringList NetDrives::hiddenPaths() const
{
    QMutexLocker lock(&mutex);
    QStringList out;
    for (const NetServers::Share &m : mounts) {
        bool added = false;
        for (const Drive &d : list) added |= d.path == m.path;
        if (!added) out << m.path;
    }
    return out;
}

int NetDrives::onShareLocked(const QString &path) const
{
    for (int i = 0; i < mounts.size(); ++i) if (under(path, mounts[i].path)) return i;
    return -1;
}

int NetDrives::driveOnLocked(const QString &path) const
{
    for (int i = 0; i < list.size(); ++i) if (under(path, list[i].path)) return i;
    return -1;
}

NetServers::Share NetDrives::shareOf(const QString &path) const
{
    QMutexLocker lock(&mutex);
    const int i = onShareLocked(path);
    return i >= 0 ? mounts[i] : NetServers::Share();
}

bool NetDrives::isNetwork(const QString &path) const
{
    QMutexLocker lock(&mutex);
    return onShareLocked(path) >= 0;
}

bool NetDrives::isSlow(const QString &path) const
{
    QMutexLocker lock(&mutex);
    if (onShareLocked(path) < 0) return false;
    const int i = driveOnLocked(path);
    return i < 0 || list[i].speed != Speed::Fast;
}

void NetDrives::measure(const QString &filePath)
{
    {
        QMutexLocker lock(&mutex);
        const int i = driveOnLocked(filePath);
        if (i < 0 || measured.contains(list[i].key())) return;
        measured << list[i].key();
    }
    QThreadPool::globalInstance()->start([this, filePath] {
        timedRead(filePath, [&](qint64 bytes, double ms) { noteRead(filePath, bytes, ms); });
    });
}

void NetDrives::noteRead(const QString &filePath, qint64 bytes, double ms)
{
    if (bytes < kChunk || ms <= 0) return;
    const double rate = (double(bytes) / (1 << 20)) / (ms / 1000.0);
    if (rate > kMemoryMBps) return;                     // from the system's cache
    bool tell = false;
    {
        QMutexLocker lock(&mutex);
        const int i = driveOnLocked(filePath);
        if (i < 0) return;
        Drive &d = list[i];
        QList<double> &s = samples[d.key()];
        s << rate;
        while (s.size() > kSamples) s.removeFirst();
        QList<double> sorted = s;
        std::sort(sorted.begin(), sorted.end());
        const double mbps = sorted.at(sorted.size() / 2);
        const Speed speed = classify(mbps, d.speed);
        // told when what is shown would read differently
        tell = speedText(mbps, speed) != speedText(d.mbps, d.speed);
        const bool save = speed != d.speed || d.mbps <= 0
                          || qAbs(mbps - d.mbps) > 0.2 * d.mbps;
        d.mbps = mbps;
        d.speed = speed;
        /*  QSettings is written on the GUI thread only: this may be a reader thread. */
        if (save)
            QMetaObject::invokeMethod(this, [this] {
                QMutexLocker l(&mutex);
                saveLocked();
            }, Qt::QueuedConnection);
    }
    if (tell) emit changed();
}
