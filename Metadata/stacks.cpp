#include "Metadata/stacks.h"
#include "Metadata/xmp.h"
#include "Cache/devpreviewcache.h"
#include "Utilities/fileops.h"
#include "Utilities/utilities.h"
#include "Main/global.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRandomGenerator>

QString StackRef::toString() const
{
    if (id.isEmpty()) return QString();
    return id + ':' + QString::number(pos);
}

StackRef StackRef::fromString(const QString &s)
{
    StackRef r;
    const int colon = s.lastIndexOf(':');
    if (colon <= 0) return r;
    bool ok = false;
    const int pos = s.mid(colon + 1).toInt(&ok);
    if (!ok || pos < 0) return r;
    const QString id = s.left(colon).trimmed();
    // a token, not text: letters and digits only
    for (const QChar c : id)
        if (!c.isLetterOrNumber()) return r;
    r.id = id;
    r.pos = pos;
    return r;
}

QString StackRef::newId()
{
    const quint64 v = QRandomGenerator::global()->generate64();
    return QString::number(v, 16).rightJustified(16, '0');
}

StackRef Stacks::read(const QString &src)
{
    if (src.isEmpty() || FileOps::refuseVersionKey(src, "Stacks::read"))
        return StackRef();
    const QString sidecarPath = FileOps::existingSidecar(src);
    if (sidecarPath.isEmpty()) return StackRef();
    QFile f(sidecarPath);
    if (!f.open(QIODevice::ReadOnly)) return StackRef();
    Xmp xmp(f, G::dmInstance);
    const QString s = xmp.isValid ? xmp.getItem("stack") : QString();
    f.close();
    return StackRef::fromString(s);
}

bool Stacks::write(const QString &src, const StackRef &ref)
{
    const QString fun = "Stacks::write";
    if (G::isLogger) G::log(fun, src + " " + ref.toString());
    if (src.isEmpty() || FileOps::refuseVersionKey(src, fun)) return false;
    if (DevPreviewCache::instance().isCachePath(src)) {
        G::issue("Warning", "Refusing to write sidecar: "
                 + DevPreviewCache::readOnlyReason() + ".", fun, -1, src);
        return false;
    }
    QMutexLocker sidecarLocker(&FileOps::sidecarLock(src));

    /*  Leaving a stack needs no sidecar where there is none. */
    if (!ref.isValid() && FileOps::existingSidecar(src).isEmpty()) return true;

    const QString sidecarPath = FileOps::sidecarPath(src);
    if (QFileInfo(sidecarPath).isSymLink()) {
        G::issue("Warning", "Refusing to write sidecar: path is a symlink.",
                 fun, -1, sidecarPath);
        return false;
    }
    if (!Utilities::folderIsWritable(QFileInfo(src).absolutePath())) {
        G::issue("Warning", "Cannot save the stack: the folder is read-only.",
                 fun, -1, src);
        return false;
    }

    const QString writePath = FileOps::prepareSidecarForWrite(src);
    QFile f(writePath);
    if (!f.open(QIODevice::ReadWrite)) {
        G::issue("Warning", "Failed to open sidecar to write the stack.", fun, -1,
                 writePath);
        return false;
    }
    Xmp xmp(f, G::dmInstance);
    if (!xmp.isValid && !xmp.fix()) return false;

    const QString before = xmp.isValid ? xmp.getItem("stack") : QString();
    const QString after = ref.toString();
    if (after == before) return true;                   // nothing changed
    xmp.setItem("stack", after.toLatin1());             // "" removes the attribute

    const QString modifyDate = QDateTime::currentDateTime().toOffsetFromUtc
        (QDateTime::currentDateTime().offsetFromUtc()).toString(Qt::ISODate);
    xmp.setItem("modifydate", modifyDate.toLatin1());
    const bool ok = xmp.writeSidecar(f);
    f.close();
    if (!ok)
        G::issue("Warning", "Failed to write the stack to the sidecar: " + xmp.writeError,
                 fun, -1, writePath);
    return ok;
}
