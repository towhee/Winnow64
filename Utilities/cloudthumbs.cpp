#include "Utilities/cloudthumbs.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QThreadPool>
#include "Main/global.h"

#if defined(Q_OS_WIN)
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#endif

CloudThumbs &CloudThumbs::instance()
{
    static CloudThumbs *self = [] {
        auto *s = new CloudThumbs;
        s->moveToThread(qApp->thread());
        return s;
    }();
    return *self;
}

CloudThumbs::CloudThumbs() : QObject(nullptr) {}

QString CloudThumbs::tag(const QString &key, int loadInstance)
{
    /*  Per load: the same file asked for by a new load while the old load's request is
        still in flight is a new request -- MW drops the old one's answer by instance. */
    return QString::number(loadInstance) + '|' + key;
}

void CloudThumbs::request(const QString &key, const QString &path, int loadInstance)
{
    {
        QMutexLocker l(&mutex);
        if (loadInstance != askedInstance) {
            /*  A new folder load: what the last one asked for is no longer wanted. The
                ones in flight still come back, and MW drops them by instance. */
            for (const Job &j : std::as_const(queue)) pending.remove(tag(j.key, j.loadInstance));
            queue.clear();
            noThumb.clear();
            askedInstance = loadInstance;
        }
        if (pending.contains(tag(key, loadInstance)) || noThumb.contains(key)) return;
        pending.insert(tag(key, loadInstance));
        queue.append({key, path, loadInstance});
    }
    QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
}

void CloudThumbs::pump()
{
    for (;;) {
        Job job;
        {
            QMutexLocker l(&mutex);
            if (running >= kInFlight || queue.isEmpty()) return;
            job = queue.takeFirst();
            if (job.loadInstance != G::dmInstance.load()) {             // load moved on
                pending.remove(tag(job.key, job.loadInstance));
                continue;
            }
            ++running;
        }
        QPointer<CloudThumbs> self(this);
        const QString key = job.key;
        const int inst = job.loadInstance;
        const bool started = CloudThumbsPlatform::request(job.path, kSize,
            [self, key, inst](QImage im) {
                QMetaObject::invokeMethod(qApp, [self, key, inst, im] {
                    if (self) self->finished(key, im, inst);
                }, Qt::QueuedConnection);
            });
        if (!started) {
            QMutexLocker l(&mutex);
            --running;
            pending.clear();                // the platform cannot ask: stop asking
            queue.clear();
            return;
        }
    }
}

void CloudThumbs::finished(const QString &key, const QImage &image, int loadInstance)
{
    {
        QMutexLocker l(&mutex);
        --running;
        pending.remove(tag(key, loadInstance));
        if (image.isNull() && loadInstance == askedInstance) noThumb.insert(key);
    }
    if (image.isNull() && G::isLogger)
        G::log("CloudThumbs::finished", "no provider thumbnail: " + key);
    emit ready(key, image, loadInstance);
    pump();
}

#if defined(Q_OS_WIN)
bool CloudThumbsPlatform::request(const QString &path, int size,
                                  std::function<void(QImage)> done)
{
    /*  IShellItemImageFactory blocks while the provider answers, so it runs on a pool
        thread with COM of its own. SIIGBF_THUMBNAILONLY: a thumbnail or nothing, never
        the file type's icon. See the header: UNMEASURED on a placeholder. */
    QThreadPool::globalInstance()->start([path, size, done] {
        QImage out;
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IShellItemImageFactory *factory = nullptr;
        const std::wstring w = QDir::toNativeSeparators(path).toStdWString();
        if (SUCCEEDED(SHCreateItemFromParsingName(w.c_str(), nullptr,
                                                  IID_PPV_ARGS(&factory)))) {
            HBITMAP bmp = nullptr;
            if (SUCCEEDED(factory->GetImage(SIZE{size, size}, SIIGBF_THUMBNAILONLY, &bmp))
                && bmp) {
                out = QImage::fromHBITMAP(bmp);
                DeleteObject(bmp);
            }
            factory->Release();
        }
        if (SUCCEEDED(init)) CoUninitialize();
        done(out);
    });
    return true;
}
#elif !defined(Q_OS_MAC)
bool CloudThumbsPlatform::request(const QString &, int, std::function<void(QImage)>)
{
    return false;                   // Linux: no cloud placeholders (cloudroots.h)
}
#endif
