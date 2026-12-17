#include "File/clouddownload.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QThread>
#include "Main/global.h"
#include "Utilities/cloudroots.h"
#include "Utilities/popup.h"
#include "Utilities/versionkey.h"

namespace {
const QString kStopped = QStringLiteral("stopped");
}

namespace {

QString providerName(const QString &path)
{
    const QString p = CloudRoots::providerOf(path);
    return p.isEmpty() ? QObject::tr("the cloud") : p;
}

QString megabytes(qint64 bytes)
{
    const double mb = double(bytes) / (1 << 20);
    return QString::number(mb, 'f', mb < 10 ? 1 : 0);
}

} // namespace

CloudDownload &CloudDownload::instance()
{
    /*  Parented to nothing and never destroyed: a download blocked in a read when the
        app quits must not be waited for, and a QThread destroyed while running aborts.
        The process exit ends the thread. */
    static CloudDownload *self = new CloudDownload;
    return *self;
}

CloudDownload::CloudDownload(QObject *parent) : QObject(parent)
{
    tick.setInterval(500);
    connect(&tick, &QTimer::timeout, this, &CloudDownload::onTick);
}

bool CloudDownload::fetchIfInCloud(const QString &key)
{
    if (key.isEmpty()) return false;
    const QString path = VersionKey::sourceOf(key);
    if (!CloudRoots::isDataless(path)) return false;
    if (path == running || queue.contains(path)) return true;

    /*  Failed a moment ago: do not try again yet. A Develop render asks on every tick,
        and offline each attempt would fail at once and show its popup again. */
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (failedAtMs.contains(path) && now - failedAtMs.value(path) < kRetryAfterMs)
        return true;
    failures.remove(path);
    failedAtMs.remove(path);

    if (G::isLogger) G::log("CloudDownload::fetchIfInCloud", path);
    queue << path;
    emit stateChanged(path);
    startNext();
    return true;
}

void CloudDownload::setWatched(const QString &key)
{
    watched = key.isEmpty() ? QString() : VersionKey::sourceOf(key);
    if (!running.isEmpty()) onTick();
}

bool CloudDownload::isPending(const QString &path) const
{
    const QString p = VersionKey::sourceOf(path);
    return p == running || queue.contains(p);
}

QString CloudDownload::failure(const QString &path) const
{
    return failures.value(VersionKey::sourceOf(path));
}

void CloudDownload::startNext()
{
    if (!running.isEmpty() || queue.isEmpty()) return;
    running = queue.takeFirst();
    bytesTotal = QFileInfo(running).size();
    bytesDone = std::make_shared<std::atomic<qint64>>(0);
    stopFlag = std::make_shared<std::atomic<bool>>(false);
    lastBytes = 0;
    lastProgressMs = 0;
    clock.start();
    tick.start();
    onTick();       // the popup goes up now, not half a second from now

    const QString path = running;
    const auto progress = bytesDone;
    const auto stop = stopFlag;
    QPointer<CloudDownload> self(this);
    QThread *thread = QThread::create([path, progress, stop, self] {
        QString error;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            error = f.errorString();
        }
        else {
            /*  Each read blocks until the provider has delivered those bytes. */
            QByteArray buf(4 << 20, Qt::Uninitialized);
            for (;;) {
                if (stop->load()) { error = kStopped; break; }
                const qint64 n = f.read(buf.data(), buf.size());
                if (n < 0) { error = f.errorString(); break; }
                if (n == 0) break;
                progress->fetch_add(n, std::memory_order_relaxed);
            }
            f.close();
        }
        bool ok = error.isEmpty();
        if (error == kStopped) {
            QMetaObject::invokeMethod(self, [self, path] {
                if (self) self->onDone(path, false, kStopped);
            }, Qt::QueuedConnection);
            return;
        }
        if (ok && CloudRoots::isDataless(path)) {
            ok = false;
            error = QObject::tr("the file is still not on this computer");
        }
        QMetaObject::invokeMethod(self, [self, path, ok, error] {
            if (self) self->onDone(path, ok, error);
        }, Qt::QueuedConnection);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start(QThread::LowPriority);
    emit stateChanged(path);
}

QString CloudDownload::popupText() const
{
    const QString name = QFileInfo(running).fileName();
    const qint64 done = bytesDone ? bytesDone->load(std::memory_order_relaxed) : 0;
    const qint64 secs = clock.elapsed() / 1000;
    QString size = done > 0 ? tr("%1 of %2 MB").arg(megabytes(done), megabytes(bytesTotal))
                            : tr("%1 MB").arg(megabytes(bytesTotal));
    QString text = tr("Downloading %1 from %2\n%3, %4 s")
                       .arg(name, providerName(running), size).arg(secs);
    if (clock.elapsed() - lastProgressMs > kStalledMs)
        text += "\n" + tr("Nothing has arrived for %1 s. Check the network connection.")
                           .arg((clock.elapsed() - lastProgressMs) / 1000);
    text += "\n" + tr("Press Esc to stop.");
    return text;
}

void CloudDownload::onTick()
{
    if (running.isEmpty()) return;
    const qint64 done = bytesDone ? bytesDone->load(std::memory_order_relaxed) : 0;
    if (done != lastBytes) { lastBytes = done; lastProgressMs = clock.elapsed(); }
    if (!G::popup) return;
    if (running == watched) {
        G::popup->showPopupNow(popupText(), 0, true, 0.75);
        popupShown = true;
    }
    else if (popupShown) {
        G::popup->reset();
        popupShown = false;
    }
}

bool CloudDownload::cancel()
{
    if (running.isEmpty() && queue.isEmpty()) return false;
    queue.clear();
    if (stopFlag) stopFlag->store(true);
    return true;
}

void CloudDownload::onDone(const QString &path, bool ok, const QString &error)
{
    if (G::isLogger)
        G::log("CloudDownload::onDone", path + (ok ? " ok" : " failed: " + error));
    tick.stop();
    const qint64 ms = clock.elapsed();
    running.clear();
    /*  Stopped by the user (cancel): not a failure, nothing to retry or to say here --
        the Esc handler says it. */
    if (error == kStopped) {
        emit stateChanged(path);
        if (popupShown && G::popup) {
            G::popup->reset();
            popupShown = false;
        }
        startNext();
        return;
    }
    if (!ok) {
        failures.insert(path, error);
        failedAtMs.insert(path, QDateTime::currentMSecsSinceEpoch());
        G::issue("Warning", "Cloud download failed after " + QString::number(ms) + " ms: "
                 + error, "CloudDownload::onDone", -1, path);
    }
    emit finished(path, ok, error);
    emit stateChanged(path);

    /*  The popup LAST: the finished handler has started the image loading, and a
        failure replaces the progress with its reason. */
    if (popupShown && G::popup) {
        G::popup->reset();
        popupShown = false;
    }
    if (!ok && path == watched && G::popup) {
        G::popup->showPopup(tr("Could not download %1 from %2:\n%3")
                                .arg(QFileInfo(path).fileName(), providerName(path), error),
                            6000, true, 0.75);
    }
    startNext();
}
