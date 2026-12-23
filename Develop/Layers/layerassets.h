#ifndef LAYERASSETS_H
#define LAYERASSETS_H

#include "Develop/Layers/pixellayer.h"
#include <QByteArray>
#include <QImage>
#include <QSet>
#include <QString>
#include <memory>

/*
    THE PIXELS OF AN IMAGE'S PIXEL LAYERS: IMG_1.NEF.wlayers, beside the photo.

    WHY A FILE OF ITS OWN. The recipe is JSON in the XMP sidecar, and every History step
    is a whole recipe, so pixels in there would be copied by each step and re-written on
    every slider move. The recipe names an asset by id instead and the pixels are written
    once. A cache or database would be the wrong home: these pixels are the user's work
    and exist nowhere else, so they live, copy, move and go to the Trash with the photo
    (FileOps::sidecarSuffixes). Named for the WHOLE file name for every format, unlike the
    .xmp, because a raw and its JPEG in one folder must not share one.

    AN ASSET IS ITS CONTENT. The id is the SHA-1 of the stored bytes, so pasting the same
    pixels twice, a duplicated layer, a version and any number of History steps hold one
    copy, and an asset can never change under a recipe that names it. The hash is checked
    on every read: a damaged asset is reported, never drawn.

    THE FILE
        "WLAYERS\n"  quint32 format version (1)
        records:     4-byte type, quint64 length, 20-byte SHA-1, the bytes
    big-endian. Types:
        "PNG "  a layer's pixels, 8 or 16 bits a channel, straight alpha, its color profile
                embedded
        "JXL "  a baked picture, opaque: lossless 12-bit JPEG XL
                (ImageFormats/Jxl/jxlframe.h has the encoding). A build without libjxl
                writes a PNG instead, and says so when it meets one of these.
        "STK "  a layer's older brush strokes (LayerStrokes::Pack)
        "ERA "  retired: the eraser of a build that was never released. Never read,
                dropped by Prune, and not to be used again.
    A record of another type is kept and carried, so a later format can be added without
    this build dropping it. A file of a later VERSION is read as far as it can be, never
    written.
    Every write goes to a new file that replaces the old one when it is complete.

    THREADS. Everything here may be called from any thread; file access and the decoded
    cache are each behind one lock. fPath may be a version's key: the versions of an image
    share its file.
*/
namespace LayerAssets {

/* The image's companion file (which may not exist). */
QString PathFor(const QString &fPath);

/* Store a layer's pixels / its brush strokes. Returns the asset id, or an empty string
   with *err saying why in words for the user. Storing what is already there writes nothing. */
QString AddPixels(const QString &fPath, const QImage &image, QString *err = nullptr);
QString AddStrokes(const QString &fPath, const LayerStrokes::List &strokes,
                   QString *err = nullptr);
/* A baked picture: 16 bits a channel, opaque, in OutputTransform::Space::Layer. */
QString AddBaked(const QString &fPath, const QImage &image, QString *err = nullptr);

/* An asset ready to draw, decoded once and kept (a byte budget, least recently used out
   first). Null with *err when it is missing or damaged. */
std::shared_ptr<const PixelLayer::Source>
Pixels(const QString &fPath, const QString &id, QString *err = nullptr);
std::shared_ptr<const LayerStrokes::List>
Strokes(const QString &fPath, const QString &id, QString *err = nullptr);

/* Is it decoded already? If not, Pixels() will read and decode a file: worth telling the
   user about first. */
bool IsLoaded(const QString &fPath, const QString &id);

/* Can it be drawn: it is decoded, or it is in the file and has not failed to decode?
   Asked on every render tick, so the file's list is remembered until the file changes. */
bool IsUsable(const QString &fPath, const QString &id);

/* The asset as an image, as stored (a thumbnail, copying a layer's pixels). */
QImage Image(const QString &fPath, const QString &id, QString *err = nullptr);

/* Every id in the file. damaged counts the records that could not be read. */
QSet<QString> Ids(const QString &fPath, int *damaged = nullptr);

/* Copy the named assets from one image's file to another's (pasting a layer onto another
   photo). False with *err when any could not be. */
bool CopyTo(const QString &fromPath, const QString &toPath, const QSet<QString> &ids,
            QString *err = nullptr);

/*
    Drop every asset not in keep; the file itself goes when nothing is left. The caller
    must have gathered keep from EVERYTHING that can still ask for one: the recipe, each
    version's, and every History step's. Returns the number dropped, -1 on failure.
*/
int Prune(const QString &fPath, const QSet<QString> &keep, QString *err = nullptr);

/* The photo with these layers is no longer open, and may have had more than a photo's
   share of memory: down to what is kept in case it is opened again. */
void Trim();
/* The decoded assets of an image / of all, let go. */
void Forget(const QString &fPath);
void ClearCache();

/* An image as a layer's pixels (PixelLayer's format), through its own color profile.
   Public for tst_layers. */
PixelLayer::Bitmap ToBitmap(const QImage &image);

} // namespace LayerAssets

#endif // LAYERASSETS_H
