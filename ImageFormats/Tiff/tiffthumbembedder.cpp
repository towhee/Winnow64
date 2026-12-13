#include "ImageFormats/Tiff/tiffthumbembedder.h"
#include "ImageFormats/Tiff/tiffthumbembed.h"
#include "ImageFormats/Tiff/tiff.h"
#include "Cache/devpreviewcache.h"
#include "Main/global.h"
#include "Utilities/utilities.h"
#include "Utilities/versionkey.h"

#include <QColorSpace>
#include <QFileInfo>
#include <QImage>
#include <QMutexLocker>

namespace {

const QString kSrc = "TiffThumbEmbedder";

/*  The thumbnail Thumb::loadThumb would make from this TIFF if it had none, but smoothly
    scaled (it is kept): Tiff::readSample from the first image, scaled into the icon box,
    then converted to sRGB through the file's profile exactly as sourceColorSpace and
    loadThumb convert a sampled TIFF. Stored orientation: nothing here turns it. */
bool makeThumb(const QString &fPath, const TiffThumbEmbed::Layout &layout, int maxIcon,
               QImage &out, QString &reason)
{
    Tiff tiff(kSrc);
    QImage im;
    if (!tiff.readSample(fPath, &im, maxIcon, 0) || im.isNull()) {
        reason = Tiff::takeLibTiffError();
        return false;
    }
    im = im.scaled(maxIcon, maxIcon, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    im.convertTo(QImage::Format_RGB32);
    if (!layout.icc.isEmpty()) {
        const QColorSpace cs = QColorSpace::fromIccProfile(layout.icc);
        if (cs.isValid() && cs.colorModel() == QColorSpace::ColorModel::Rgb
            && cs != QColorSpace(QColorSpace::SRgb)) {
            im.setColorSpace(cs);
            im.convertToColorSpace(QColorSpace::SRgb);
        }
    }
    im.setColorSpace(QColorSpace());
    out = im;
    return !out.isNull();
}

}  // namespace

TiffThumbEmbedder::TiffThumbEmbedder(QObject *parent) : QObject(parent)
{
    pool.setMaxThreadCount(1);      // one file at a time, see the header
}

TiffThumbEmbedder *TiffThumbEmbedder::instance()
{
    static TiffThumbEmbedder *embedder = new TiffThumbEmbedder;
    return embedder;
}

bool TiffThumbEmbedder::wanted(const QString &fPath)
{
    /*  .tif only, as Metadata::canEmbedThumb: Thumb::loadThumb reads a TIFF's own
        thumbnail through loadFromTiff for "tif" alone, so one in a .tiff would never be
        read by Winnow. */
    return G::modifySourceFiles
           && fPath.endsWith(".tif", Qt::CaseInsensitive)
           && !VersionKey::isVersion(fPath);
}

void TiffThumbEmbedder::request(const QString &fPath)
{
    if (quitting || fPath.isEmpty()) return;
    QMutexLocker lock(&mutex);
    if (seen.contains(fPath)) return;
    seen.insert(fPath);
    queue.append(fPath);
    if (draining) return;
    draining = true;
    pool.start([this] { drain(); });
}

void TiffThumbEmbedder::shutdown()
{
    quitting = true;
    {
        QMutexLocker lock(&mutex);
        queue.clear();
    }
    pool.waitForDone();
}

void TiffThumbEmbedder::drain()
{
    for (;;) {
        QString fPath;
        int pending = 0;
        {
            QMutexLocker lock(&mutex);
            if (queue.isEmpty() || quitting) {
                draining = false;
                const int written = burstWritten;
                const QStringList paths = burstFailedPaths;
                const QStringList reasons = burstReasons;
                burstWritten = 0;
                burstFailedPaths.clear();
                burstReasons.clear();
                lock.unlock();
                if (!quitting) emit burstDone(written, paths, reasons);
                return;
            }
            fPath = queue.takeFirst();
            pending = int(queue.size());
        }
        processOne(fPath, pending);
    }
}

void TiffThumbEmbedder::fail(const QString &fPath, const QString &reason)
{
    G::issue("Warning", "No thumbnail was embedded: " + reason, kSrc, -1, fPath);
    QMutexLocker lock(&mutex);
    burstFailedPaths << fPath;
    burstReasons << reason;
}

void TiffThumbEmbedder::processOne(const QString &fPath, int pending)
{
    using TiffThumbEmbed::Result;

    /*  Permission withdrawn since the request: forget the path, so it is asked about
        again if the permission comes back. */
    if (!G::modifySourceFiles) {
        QMutexLocker lock(&mutex);
        seen.remove(fPath);
        return;
    }
    const QFileInfo fi(fPath);
    if (!fi.exists() || !fi.isFile() || fi.isSymLink()) return;

    const int maxIcon = G::maxIconSize;
    TiffThumbEmbed::Layout layout;
    QString reason;
    const Result found = TiffThumbEmbed::inspect(fPath, maxIcon, layout, reason);
    if (found == Result::HasThumb) return;
    if (found != Result::Missing) {
        G::issueDedup("Comment", "Not given an embedded thumbnail: " + reason, kSrc, -1,
                      fPath);
        return;
    }
    // an image about the size of a thumbnail is its own thumbnail
    if (qMax(layout.width, layout.height) < quint32(maxIcon * 1.5)) return;
    if (!fi.isWritable()) {
        G::issueDedup("Comment", "Not given an embedded thumbnail: the file is locked or "
                      "read-only", kSrc, -1, fPath);
        return;
    }

    int written = 0;
    {
        QMutexLocker lock(&mutex);
        written = burstWritten;
    }
    emit writing(written, pending);

    QImage thumb;
    if (!makeThumb(fPath, layout, maxIcon, thumb, reason)) {
        fail(fPath, "The image could not be read to make its thumbnail"
                    + (reason.isEmpty() ? QString() : " (" + reason + ")"));
        return;
    }
    if (quitting || !G::modifySourceFiles) return;
    if (G::backupBeforeModifying && !Utilities::backup(fPath, "backup")) {
        fail(fPath, "The backup copy could not be made, so the file was left alone");
        return;
    }

    /*  Only the embedded thumbnail changes, not the pixels a devPreview depicts: keep
        the entry across this write (DevPreviewCache::restamp). */
    const auto before = DevPreviewCache::fileStamp(fPath);
    const Result r = TiffThumbEmbed::embed(fPath, thumb, maxIcon, reason);
    if (r == Result::Embedded) {
        DevPreviewCache::instance().restamp(fPath, before.first, before.second);
        {
            QMutexLocker lock(&mutex);
            ++burstWritten;
        }
        emit embedded(fPath);
    }
    else if (r == Result::HasThumb) {
        return;
    }
    else if (r == Result::Unsupported) {
        G::issueDedup("Comment", "Not given an embedded thumbnail: " + reason, kSrc, -1,
                      fPath);
    }
    else {
        fail(fPath, reason);
    }
}
