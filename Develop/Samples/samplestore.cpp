#include "Develop/Samples/samplestore.h"
#include "Cache/devpreviewcache.h"
#include "Main/global.h"
#include "Metadata/xmp.h"
#include "Utilities/fileops.h"
#include "Utilities/utilities.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>

namespace {

QString tr(const char *text) { return QCoreApplication::translate("SampleStore", text); }

}   // namespace

QVector<ColorSample> SampleStore::Read(const QString &src)
{
    if (src.isEmpty() || FileOps::refuseVersionKey(src, "SampleStore::Read")) return {};
    const QString path = FileOps::existingSidecar(src);
    if (path.isEmpty()) return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    Xmp xmp(f, G::dmInstance);
    return ColorSampling::decode(xmp.isValid ? xmp.getItem("samples") : QString());
}

bool SampleStore::Write(const QString &src, const QVector<ColorSample> &points,
                        QString *reason)
{
    const QString fun = "SampleStore::Write";
    if (G::isLogger) G::log(fun, src);
    auto fail = [&](const QString &why) {
        if (reason) *reason = why;
        G::issue("Warning", "Sample points not saved: " + why, fun, -1, src);
        return false;
    };
    if (src.isEmpty() || FileOps::refuseVersionKey(src, fun)) return false;
    if (DevPreviewCache::instance().isCachePath(src))
        return fail(DevPreviewCache::readOnlyReason());
    QMutexLocker locker(&FileOps::sidecarLock(src));

    if (points.isEmpty() && FileOps::existingSidecar(src).isEmpty()) return true;
    if (QFileInfo(FileOps::sidecarPath(src)).isSymLink())
        return fail(tr("the photo's sidecar file is a link."));
    if (!Utilities::folderIsWritable(QFileInfo(src).absolutePath()))
        return fail(tr("the photo's folder is read-only."));

    QFile f(FileOps::prepareSidecarForWrite(src));
    if (!f.open(QIODevice::ReadWrite))
        return fail(tr("the photo's sidecar file could not be opened."));
    Xmp xmp(f, G::dmInstance);
    if (!xmp.isValid && !xmp.fix())
        return fail(tr("the photo's sidecar file is damaged."));

    const QString after = ColorSampling::encode(points);
    if (after == xmp.getItem("samples")) return true;
    xmp.setItem("samples", after.toLatin1());               // "" removes the attribute
    const QDateTime now = QDateTime::currentDateTime();
    xmp.setItem("modifydate", now.toOffsetFromUtc(now.offsetFromUtc())
                                  .toString(Qt::ISODate).toLatin1());
    const bool ok = xmp.writeSidecar(f);
    f.close();
    return ok ? true : fail(xmp.writeError);
}
