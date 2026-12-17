#ifndef CLOUDTHUMBS_H
#define CLOUDTHUMBS_H

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <functional>

/*
    THE PROVIDER'S THUMBNAIL FOR A CLOUD PLACEHOLDER, without downloading the file.

    A placeholder (Utilities/cloudroots.h) with no thumbnail in ThumbCache gets the
    "In cloud" tile from Reader::readIcon, because reading its embedded preview would
    download all of it. But the cloud provider usually has a thumbnail of its own, and
    the system will hand it over without touching the file's bytes:

      macOS    QLThumbnailGenerator, LowQualityThumbnail only
               (Utilities/cloudthumbs_mac.mm).
               Measured on Quark 2026-12-16 against iCloud Drive and OneDrive
               placeholders: JPG, NEF, DNG and HEIC all returned a real 256 px picture
               (QLThumbnailRepresentationType Thumbnail) and every file was still dataless
               afterwards. First request 0.6-4.4 s (the provider fetches it), a repeat
               7-27 ms (the system caches it). One HEIC had none: QLThumbnailError 3,
               "no cloud thumbnail" -- and it was not downloaded either.
      Windows  IShellItemImageFactory::GetImage, SIIGBF_THUMBNAILONLY: for a Files
               On-Demand placeholder the shell asks the sync provider's thumbnail
               handler, as Explorer does to draw an online-only file. UNMEASURED -- run
               it on the Windows PC with `find`-style before/after checks of the
               RECALL attributes before trusting it.
      Linux    no placeholders, nothing to do.

    ASYNCHRONOUS AND ANNOUNCED BY THE TILE. The Reader never waits: it shows the tile,
    which already says "In cloud", and asks here. Up to kInFlight requests run at once,
    oldest first (the Reader asks in icon-chunk order, so the visible rows lead). Each
    picture comes back through ready() on the GUI thread, where MW puts it in the row
    (DataModel::setDevelopIcon -- a deliberate replacement of the tile). A request for an
    older folder load (G::dmInstance moved on) is dropped before it is sent.

    NOT KEPT. The picture is not stored in ThumbCache: when the file is downloaded its
    size and date do not change, so a cached provider thumbnail would stand in for
    Winnow's own forever. The tile's key stays in DataModel's placeholder set, so the
    download drops this picture and the Reader reads the real one.
*/
class CloudThumbs : public QObject
{
    Q_OBJECT
public:
    static CloudThumbs &instance();

    /*  Ask for path's provider thumbnail, for the folder load `loadInstance`. Any
        thread. Ignored while the same key is waiting or in flight, and for a key the
        provider had no thumbnail for in this load. Asked again otherwise: a row whose
        icon was evicted (scrolled far away) shows the tile again when it comes back,
        and the system's cache answers the repeat in milliseconds. */
    void request(const QString &key, const QString &path, int loadInstance);

    static constexpr int kInFlight = 4;
    static constexpr int kSize = 256;

signals:
    /*  GUI thread. image is null when the provider had none. */
    void ready(const QString &key, const QImage &image, int loadInstance);

private:
    CloudThumbs();
    void pump();                                      // GUI thread
    void finished(const QString &key, const QImage &image, int loadInstance);

    struct Job { QString key; QString path; int loadInstance; };
    QMutex mutex;
    QList<Job> queue;
    static QString tag(const QString &key, int loadInstance);
    QSet<QString> pending;                            // tag(): waiting or in flight
    QSet<QString> noThumb;                            // the provider had none, this load
    int askedInstance = -1;
    int running = 0;
};

namespace CloudThumbsPlatform {
    /*  Start one request; done is called once, on any thread, with a null image when
        there is none. Returns false when the platform has no way to ask. */
    bool request(const QString &path, int size, std::function<void(QImage)> done);
}

#endif // CLOUDTHUMBS_H
