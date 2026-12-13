#ifndef TIFFTHUMBEMBED_H
#define TIFFTHUMBEMBED_H

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QtGlobal>

/*
    A THUMBNAIL FOR A TIFF THAT HAS NONE: the container half. See "Embedded TIFF
    Thumbnails" (3.6.3.3) in notes/Documentation.md.

    A TIFF with no small image makes Winnow sample the main image for its icon, which on a
    60-120 MB focus stack is the slowest thumbnail Winnow makes. With "Permit image file
    modification" on, TiffThumbEmbedder (the app half) gives such a file a 256 px
    reduced-resolution image of its own, written by embed() below, so every later load
    reads that instead.

    THE FORMAT is a chained IFD (NewSubfileType 1, uncompressed 8-bit RGB, one strip),
    appended after the last IFD in the chain -- the same shape Winnow's earlier embed
    wrote, so the 431 files it already gave one are read the same way. Its pixels are
    sRGB and in STORED orientation (Orientation 1 in the thumbnail IFD; the main image's
    Orientation applies to both, as Thumb::loadThumb applies it): Thumb::loadFromTiff
    treats a TIFF's embedded thumbnail as sRGB (embeddedThumbSrgb).

    NOTHING EXISTING IS MOVED OR OVERWRITTEN, as XmpEmbed::appendTiff does it: the IFD and
    its pixels go at the end of the file and are flushed to the device, and only then is
    the chain's terminating next-IFD offset (four bytes that were zero) pointed at them. A
    crash before that leaves the old file plus unreferenced bytes at the end. The two
    writers append to the same files, so both hold XmpEmbed::tiffWriteMutex().

    WHAT COUNTS AS "HAS A THUMBNAIL" is Tiff::parse's own rule, so a file given one is
    never given another: a Photoshop IRB (tag 34377) JPEG thumbnail (resource 1036), or a
    chained or sub-IFD with NewSubfileType 1 whose long side isThumbnailSize().

    Nothing here reads a global (maxIcon is passed in), so tst_tiffthumbembed drives it
    against files built in the test. Classic TIFF only: BigTIFF is Unsupported.
*/
namespace TiffThumbEmbed {

enum class Result {
    Embedded,       // embed(): written and verified
    HasThumb,       // a usable thumbnail is already there; nothing was written
    Missing,        // inspect(): readable, and no usable thumbnail
    Unsupported,    // BigTIFF, or the file would pass the 4 GB classic-TIFF limit
    Failed          // unreadable structure, I/O error, or a thumbnail that does not fit
};

/* Tiff::parseIFDs's size rule for a reduced-resolution IFD that is the thumbnail: a
   long side from 3/4 to under 1.5 x the icon size. Shared so the writer and the reader
   agree. */
inline bool isThumbnailSize(int w, int h, int maxIcon)
{
    const int longSide = qMax(w, h);
    return longSide >= maxIcon * 0.75 && longSide < maxIcon * 1.5;
}

/* What embed() needs from the file, and what TiffThumbEmbedder needs to make the
   pixels. */
struct Layout {
    bool big = false;           // Motorola byte order
    quint32 width = 0;          // IFD0 ImageWidth / ImageLength
    quint32 height = 0;
    QByteArray icc;             // IFD0 tag 34675, empty if none
    qint64 lastNextPos = -1;    // file position of the chain's last next-IFD offset
};

/* Read-only. Missing (with layout filled), HasThumb, Unsupported or Failed (reason
   set). */
Result inspect(const QString &fPath, int maxIcon, Layout &layout, QString &reason);

/* Append thumb (any format; converted to 8-bit RGB here, already sRGB and in stored
   orientation) as a reduced-resolution IFD. HasThumb when the file already has one, so a
   repeated call never adds a second. The thumbnail must fit isThumbnailSize and have the
   main image's shape, or nothing is written. Writes only when the file is fine to write:
   the caller has checked G::modifySourceFiles and made any backup. */
Result embed(const QString &fPath, const QImage &thumb, int maxIcon, QString &reason);

}  // namespace TiffThumbEmbed

#endif // TIFFTHUMBEMBED_H
