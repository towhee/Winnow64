#ifndef TIFFTHUMBEMBEDDER_H
#define TIFFTHUMBEMBEDDER_H

#include <QMutex>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <atomic>

/*
    GIVE A TIF WITHOUT A THUMBNAIL ONE OF ITS OWN, while "Permit image file modification"
    is on. The app half of "Embedded TIFF Thumbnails" (3.6.3.3 in notes/Documentation.md);
    the file format is TiffThumbEmbed's (ImageFormats/Tiff/tiffthumbembed.h).

    WHEN: DataModel::setIcon1 asks for every .tif whose icon lands while the preference is
    on -- from the Reader, the thumbnail cache or the index prefetch alike. So a TIFF gets
    its thumbnail when the user browses to it, in Folders or the Library, and only then,
    and a TIFF whose icon came out of the thumbnail cache is not passed over. Each path is
    asked about once a session.

    THE PATH IS ALL THAT CROSSES. The pixels are made HERE, from the file at that path:
    sampled from the main image as Thumb::loadFromTiff samples it (Tiff::readSample),
    converted to sRGB through the file's own profile, in stored orientation. No icon and
    no model row is ever the source. Winnow's earlier embed took the icon from a model row
    and wrote 17 files' thumbnails from another picture; here a wrong path can only give
    some TIFF a correct thumbnail of itself.

    ONE FILE AT A TIME, on one pool thread, off the read path. A file that already has a
    thumbnail costs a header walk and is left alone. The permission is checked again
    before every write, G::backupBeforeModifying is honored, and the devPreview and the
    catalog row are re-stamped (DevPreviewCache::restamp here, MW's
    restampCatalogAfterOwnWrite on `embedded`): only the file's thumbnail changed, not
    what it depicts.

    TOLD: `writing` drives a status-bar row while thumbnails are being written, and
    `burstDone` carries the files that could not be written, which MW shows in a popup.
    A file it declines -- locked or read-only, BigTIFF, a structure it cannot follow, an
    image already about thumbnail size -- is not a failure: it gets a Comment in the
    issue log and is browsed exactly as before.
*/
class TiffThumbEmbedder : public QObject
{
    Q_OBJECT
public:
    /* Created on first use; make that the GUI thread (MW connects it at startup). */
    static TiffThumbEmbedder *instance();

    /* Cheap enough for every icon: the preference, the extension, not a version key. */
    static bool wanted(const QString &fPath);

    /* Any thread. Queues fPath once a session; the worker decides if it needs one. */
    void request(const QString &fPath);

    /* At quit: take nothing more, drop the queue, wait for the file being written. */
    void shutdown();

signals:
    void writing(int written, int pending);     // a thumbnail is about to be written
    void embedded(QString fPath);               // ... and was; re-stamp the catalog row
    /* The queue ran dry. failedPaths and reasons are parallel. Emitted after every
       run, so a progress row shown by `writing` is always cleared. */
    void burstDone(int written, QStringList failedPaths, QStringList reasons);

private:
    explicit TiffThumbEmbedder(QObject *parent = nullptr);
    void drain();
    void processOne(const QString &fPath, int pending);
    void fail(const QString &fPath, const QString &reason);

    QMutex mutex;                   // guards everything below but `quitting`
    QSet<QString> seen;
    QStringList queue;
    bool draining = false;
    int burstWritten = 0;
    QStringList burstFailedPaths;
    QStringList burstReasons;
    std::atomic<bool> quitting{false};
    QThreadPool pool;
};

#endif // TIFFTHUMBEMBEDDER_H
