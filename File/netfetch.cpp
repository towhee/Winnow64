#include "File/netfetch.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include "Utilities/netdrives.h"
#include "Utilities/volumeinfo.h"
#include <QElapsedTimer>

namespace {
constexpr int kChunk = 2 << 20;
constexpr int kWarm = 8;            // files remembered as read lately
constexpr qint64 kWarmMs = 5 * 60 * 1000;
constexpr int kPollMs = 100;        // how soon a wait notices a stop or an abort
}

NetFetch &NetFetch::instance()
{
    static NetFetch *self = new NetFetch;   // never destroyed: workers may outlive main
    return *self;
}

NetFetch::NetFetch(QObject *parent) : QObject(parent) {}

bool NetFetch::isLargeNetworkFile(const QString &path, qint64 *size)
{
    if (path.isEmpty()) return false;
    const QFileInfo fi(path);
    const qint64 n = fi.size();
    if (size) *size = n;
    if (n < kMinBytes) return false;
    return VolumeInfo::kindOf(path) == VolumeInfo::Kind::Network;
}

QString NetFetch::warmKey(const QString &path, qint64 size) const
{
    return path + "|" + QString::number(size) + "|"
           + QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch());
}

NetFetch::Result NetFetch::fetch(const QString &path, const std::function<bool()> &aborted,
                                 QString *error)
{
    qint64 size = 0;
    if (!isLargeNetworkFile(path, &size)) return Result::Ok;
    const QString key = warmKey(path, size);

    std::shared_ptr<Job> job;
    bool owner = false;
    {
        QMutexLocker lock(&mutex);
        /*  Read lately: the system still holds it (or most of it). */
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (warm.contains(key) && now - warmAt.value(key) < kWarmMs) {
            warm.removeAll(key);
            warm.prepend(key);
            return Result::Ok;
        }
        /*  STOPPED BY THE USER: not read again until the user asks for it (selecting it,
            setForeground) or a new folder is loaded (allow / the stop list is cleared).
            After Esc nothing NEW starts in the background either -- otherwise MetaRead
            would hand the next file to the reader that just stopped, and Esc would only
            have stopped the files that happened to be in flight. */
        if (stopped.contains(path)) return Result::Cancelled;
        if (stopped.contains(QString()) && path != fg && !asked.contains(path)) {
            stopped.insert(path);           // stateOf says Stopped; selecting it reads it
            return Result::Cancelled;
        }
        const auto f = failed.constFind(path);
        if (f != failed.constEnd()) {
            if (error) *error = f.value();
            return Result::Failed;
        }
        job = jobs.value(path);
        if (!job) {
            job = std::make_shared<Job>();
            job->total = size;
            job->clock.start();
            jobs.insert(path, job);
            owner = true;
        }
    }

    /*  ANOTHER CALLER IS READING IT: wait for that read, and take its answer. */
    if (!owner) {
        QMutexLocker lock(&mutex);
        while (!job->finished) {
            if (aborted && aborted()) return Result::Aborted;
            changed.wait(&mutex, kPollMs);
        }
        if (error) *error = job->error;
        return job->result;
    }
    emit started(path);

    Result res = Result::Ok;
    QString err;
    int generation = 0;

    /*  A SLOT. The foreground image has one to itself; the rest share kBackground, and
        none of them starts while the foreground image is waiting or reading. */
    {
        QMutexLocker lock(&mutex);
        generation = cancelGeneration;
        for (;;) {
            if (aborted && aborted()) { res = Result::Aborted; break; }
            if (cancelGeneration != generation) { res = Result::Cancelled; break; }
            const bool isFg = path == fg;
            bool free;
            if (isFg) {
                free = readingForeground == 0;
            }
            else {
                const bool fgWants = !fg.isEmpty() && jobs.contains(fg);
                free = readingBackground < kBackground && !fgWants;
            }
            if (free) {
                job->reading = true;
                job->asForeground = isFg;
                if (isFg) ++readingForeground;
                else ++readingBackground;
                break;
            }
            changed.wait(&mutex, kPollMs);
        }
    }

    /*  THE READ: to the end, a chunk at a time, looking between chunks for a stop. The
        bytes are not kept -- the system keeps them for the decoder that opens the file
        next. Unbuffered: QFile's own buffer would only copy them twice. */
    if (job->reading) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Unbuffered)) {
            res = Result::Failed;
            err = f.errorString();
        }
        else {
            QByteArray buf(kChunk, Qt::Uninitialized);
            for (;;) {
                if (aborted && aborted()) { res = Result::Aborted; break; }
                bool stop = false;
                {
                    QMutexLocker lock(&mutex);
                    for (;;) {
                        if (cancelGeneration != generation) {
                            res = Result::Cancelled;
                            stop = true;
                        }
                        /*  The user moved to another image: this one is not wanted now.
                            Aborted, not Cancelled -- it is not stopped, and the image
                            cache may read it again later as a neighbor. */
                        else if (job->movedOn) {
                            res = Result::Aborted;
                            stop = true;
                        }
                        if (stop || job->asForeground || readingForeground == 0) break;
                        /*  PAUSED while the image on screen is read (see the header). */
                        if (aborted && aborted()) {
                            res = Result::Aborted;
                            stop = true;
                            break;
                        }
                        changed.wait(&mutex, kPollMs);
                    }
                }
                if (stop) break;
                QElapsedTimer t;
                t.start();
                const qint64 n = f.read(buf.data(), buf.size());
                if (n < 0) { res = Result::Failed; err = f.errorString(); break; }
                if (n == 0) break;
                job->done.fetch_add(n, std::memory_order_relaxed);
                /*  The drive's speed (Utilities/netdrives.h), from the image on screen
                    only: the background reads share the link. */
                if (job->asForeground)
                    NetDrives::instance().noteRead(path, n, t.nsecsElapsed() / 1e6);
            }
        }
    }

    {
        QMutexLocker lock(&mutex);
        if (job->reading) {
            if (job->asForeground) --readingForeground;
            else --readingBackground;
        }
        job->finished = true;
        job->result = res;
        job->error = err;
        jobs.remove(path);
        if (res == Result::Ok) {
            warm.removeAll(key);
            warm.prepend(key);
            warmAt.insert(key, QDateTime::currentMSecsSinceEpoch());
            while (warm.size() > kWarm) warmAt.remove(warm.takeLast());
        }
        else if (res == Result::Failed) {
            failed.insert(path, err);
        }
        changed.wakeAll();
    }
    if (error) *error = err;
    emit finished(path, int(res), err);
    return res;
}

void NetFetch::setForeground(const QString &path)
{
    QMutexLocker lock(&mutex);
    if (path == fg) return;
    /*  The old image's foreground read is not wanted now (see fetch). */
    if (!fg.isEmpty()) {
        const auto job = jobs.value(fg);
        if (job && job->reading && job->asForeground) job->movedOn = true;
    }
    fg = path;
    changed.wakeAll();
}

QString NetFetch::foreground() const
{
    QMutexLocker lock(&mutex);
    return fg;
}

bool NetFetch::cancelAll()
{
    QMutexLocker lock(&mutex);
    bool any = false;
    for (auto it = jobs.cbegin(); it != jobs.cend(); ++it) {
        if (it.value()->cancelled) continue;
        it.value()->cancelled = true;
        stopped.insert(it.key());
        any = true;
    }
    if (!any) return false;
    ++cancelGeneration;
    /*  The empty path stands for "everything not yet started" (see fetch). */
    stopped.insert(QString());
    changed.wakeAll();
    lock.unlock();
    emit stoppedAll();
    return true;
}

void NetFetch::allow(const QString &path)
{
    QMutexLocker lock(&mutex);
    if (path.isEmpty()) {
        /*  A new folder or set of images: the user's stops and the failures belonged to
            the last one. */
        stopped.clear();
        failed.clear();
        asked.clear();
    }
    else {
        stopped.remove(path);
        failed.remove(path);
        asked.insert(path);
    }
    changed.wakeAll();
}

QList<NetFetch::Item> NetFetch::items() const
{
    QMutexLocker lock(&mutex);
    QList<Item> out;
    for (auto it = jobs.cbegin(); it != jobs.cend(); ++it) {
        if (it.value()->cancelled) continue;
        Item i;
        i.path = it.key();
        i.done = it.value()->done.load(std::memory_order_relaxed);
        i.total = it.value()->total;
        i.ms = it.value()->clock.elapsed();
        i.reading = it.value()->reading;
        i.foreground = it.key() == fg;
        out << i;
    }
    return out;
}

bool NetFetch::isBusy() const
{
    QMutexLocker lock(&mutex);
    for (const auto &job : jobs) if (!job->cancelled) return true;
    return false;
}

NetFetch::State NetFetch::stateOf(const QString &path, qint64 *done, qint64 *total,
                                  QString *error) const
{
    QMutexLocker lock(&mutex);
    const auto job = jobs.value(path);
    if (job && !job->cancelled) {
        if (done) *done = job->done.load(std::memory_order_relaxed);
        if (total) *total = job->total;
        return job->reading ? State::Reading : State::Waiting;
    }
    if (stopped.contains(path)) return State::Stopped;
    const auto f = failed.constFind(path);
    if (f != failed.constEnd()) {
        if (error) *error = f.value();
        return State::Failed;
    }
    return State::None;
}
