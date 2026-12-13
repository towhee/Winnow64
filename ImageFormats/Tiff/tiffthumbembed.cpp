#include "ImageFormats/Tiff/tiffthumbembed.h"
#include "ImageFormats/Raw/tiffwalk.h"
#include "Metadata/xmpembed.h"

#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>

#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

namespace TiffThumbEmbed {

namespace {

constexpr int kMaxIfds = 64;                // chain + sub-IFDs walked, at most
constexpr int kEntries = 15;                // in the thumbnail IFD
constexpr quint32 kMaxIccBytes = 16 << 20;  // a larger "profile" is a corrupt count
constexpr quint32 kMaxIrbBytes = 64 << 20;

quint16 get16(const QByteArray &b, qsizetype i, bool big)
{
    const uchar *p = reinterpret_cast<const uchar *>(b.constData()) + i;
    return big ? quint16((p[0] << 8) | p[1]) : quint16((p[1] << 8) | p[0]);
}

quint32 be32(const QByteArray &b, qsizetype i)
{
    const uchar *p = reinterpret_cast<const uchar *>(b.constData()) + i;
    return quint32(p[0]) << 24 | quint32(p[1]) << 16 | quint32(p[2]) << 8 | p[3];
}

QByteArray put16(quint16 v, bool big)
{
    QByteArray b(2, '\0');
    b[big ? 0 : 1] = char(v >> 8);
    b[big ? 1 : 0] = char(v & 0xFF);
    return b;
}

QByteArray put32(quint32 v, bool big)
{
    QByteArray b(4, '\0');
    for (int i = 0; i < 4; ++i) b[big ? 3 - i : i] = char((v >> (8 * i)) & 0xFF);
    return b;
}

/* Flushed to the DEVICE before the pointer that makes it reachable is written, so the
   old file stays whole whatever point a crash interrupts (as XmpEmbed does it). */
bool syncFile(QFile &f)
{
    if (!f.flush()) return false;
#ifdef Q_OS_WIN
    return _commit(f.handle()) == 0;
#else
    return ::fsync(f.handle()) == 0;
#endif
}

/* A Photoshop image resource block holding resource 1036 (the JPEG thumbnail) with a JPEG
   SOI in its first 1000 bytes, which is what IRB::readThumb accepts. Resources are
   big-endian whatever the TIFF's byte order; the name is a Pascal string padded to an
   even length, and the data is padded to an even length. */
bool irbHasJpegThumb(const QByteArray &irb)
{
    qsizetype p = 0;
    for (int i = 0; i < 1024; ++i) {
        if (p + 7 > irb.size() || irb.mid(p, 4) != "8BIM") return false;
        const quint16 id = quint16((uchar(irb[p + 4]) << 8) | uchar(irb[p + 5]));
        qsizetype q = p + 6;
        const int nameLen = uchar(irb[q]);
        q += 1 + nameLen;
        if ((1 + nameLen) & 1) ++q;
        if (q + 4 > irb.size()) return false;
        qint64 len = be32(irb, q);
        q += 4;
        if (id == 1036) {
            const qsizetype end = qMin<qsizetype>(irb.size(), q + qMin<qint64>(len, 1002));
            for (qsizetype k = q; k + 1 < end; k += 2)
                if (uchar(irb[k]) == 0xFF && uchar(irb[k + 1]) == 0xD8) return true;
            return false;
        }
        if (len & 1) ++len;
        p = q + len;
    }
    return false;
}

Result inspectOpen(QFile &f, int maxIcon, Layout &L, QString &reason)
{
    L = Layout();
    const qint64 size = f.size();
    if (!f.seek(0)) {
        reason = "The file could not be read: " + f.errorString();
        return Result::Failed;
    }
    const QByteArray h = f.read(8);
    if (h.size() < 8) {
        reason = "The file is too short to be a TIFF";
        return Result::Failed;
    }
    if (h.startsWith("MM")) L.big = true;
    else if (!h.startsWith("II")) {
        reason = "The file is not a TIFF";
        return Result::Failed;
    }
    const quint16 magic = get16(h, 2, L.big);
    if (magic == 43) {
        reason = "BigTIFF files are not supported";
        return Result::Unsupported;
    }
    if (magic != 42) {
        reason = "The file is not a TIFF";
        return Result::Failed;
    }

    TiffWalk::Reader r;
    if (!r.init(&f)) {
        reason = "The TIFF header could not be read";
        return Result::Failed;
    }

    auto isThumbIfd = [&](TiffWalk::Ifd &t) {
        if (!t.contains(254) || r.scalar(t[254]) != 1) return false;
        if (!t.contains(256) || !t.contains(257)) return false;
        return isThumbnailSize(int(r.scalar(t[256])), int(r.scalar(t[257])), maxIcon);
    };

    bool hasThumb = false;
    QSet<quint32> seen;
    QList<quint32> subIfds;
    quint32 off = r.firstIfd();
    for (int index = 0; off; ++index) {
        /*  A structure this cannot follow is never written to: the next-IFD offset that
            would be repointed is only known from a chain that ends cleanly. */
        if (seen.size() >= kMaxIfds || seen.contains(off)) {
            reason = "The TIFF's chain of images loops or is too long";
            return Result::Failed;
        }
        seen.insert(off);
        if (!f.seek(off)) {
            reason = "An image directory points outside the file";
            return Result::Failed;
        }
        const QByteArray c = f.read(2);
        const quint16 n = c.size() == 2 ? get16(c, 0, L.big) : 0;
        if (n == 0 || qint64(off) + 2 + qint64(n) * 12 + 4 > size) {
            reason = "An image directory runs past the end of the file";
            return Result::Failed;
        }
        TiffWalk::Ifd tags;
        quint32 next = 0;
        if (!r.readIfd(off, tags, subIfds, next)) {
            reason = "An image directory could not be read";
            return Result::Failed;
        }
        if (index == 0) {
            if (!tags.contains(256) || !tags.contains(257)) {
                reason = "The TIFF does not say how large its image is";
                return Result::Failed;
            }
            L.width = r.scalar(tags[256]);
            L.height = r.scalar(tags[257]);
            if (tags.contains(34675) && tags[34675].count <= kMaxIccBytes)
                L.icc = r.bytes(tags[34675]);
            if (tags.contains(34377) && tags[34377].count <= kMaxIrbBytes
                && irbHasJpegThumb(r.bytes(tags[34377])))
                hasThumb = true;
        }
        else if (isThumbIfd(tags)) {
            hasThumb = true;
        }
        L.lastNextPos = qint64(off) + 2 + qint64(n) * 12;
        off = next;
    }
    if (L.width == 0 || L.height == 0) {
        reason = "The TIFF does not say how large its image is";
        return Result::Failed;
    }

    /*  Sub-IFDs (tag 330; Photoshop's "save pyramid"), and their chains. Tiff::parse
        looks there too. Read for a thumbnail only: one that cannot be followed is just
        not one. */
    for (int i = 0; i < subIfds.size() && !hasThumb; ++i) {
        quint32 s = subIfds.at(i);
        while (s && !hasThumb && seen.size() < kMaxIfds && !seen.contains(s)
               && qint64(s) + 2 <= size) {
            seen.insert(s);
            TiffWalk::Ifd tags;
            QList<quint32> nested;
            quint32 next = 0;
            if (!r.readIfd(s, tags, nested, next)) break;
            if (isThumbIfd(tags)) hasThumb = true;
            s = next;
        }
    }

    if (hasThumb) return Result::HasThumb;
    if (L.lastNextPos < 8) {
        reason = "The TIFF has no image directory";
        return Result::Failed;
    }
    return Result::Missing;
}

}  // namespace

Result inspect(const QString &fPath, int maxIcon, Layout &layout, QString &reason)
{
    QFile f(fPath);
    if (!f.open(QIODevice::ReadOnly)) {
        reason = "The file could not be opened: " + f.errorString();
        return Result::Failed;
    }
    return inspectOpen(f, maxIcon, layout, reason);
}

Result embed(const QString &fPath, const QImage &thumbIn, int maxIcon, QString &reason)
{
    if (thumbIn.isNull()) {
        reason = "There was no thumbnail to write";
        return Result::Failed;
    }

    QMutexLocker lock(&XmpEmbed::tiffWriteMutex());
    QFile f(fPath);
    if (!f.open(QIODevice::ReadWrite)) {
        reason = "The file could not be opened for writing: " + f.errorString();
        return Result::Failed;
    }
    Layout L;
    const Result found = inspectOpen(f, maxIcon, L, reason);
    if (found != Result::Missing) return found;

    /*  THE PICTURE MUST FIT THE FILE. Winnow's earlier embed wrote thumbnails of the
        wrong image into 17 files, and garbled ones into 3, and nothing checked. A
        thumbnail of this image, in stored orientation, has the main image's shape to
        within the rounding of a sample and a scale (a couple of pixels at 256). */
    const QImage thumb = thumbIn.convertToFormat(QImage::Format_RGB888);
    const int w = thumb.width();
    const int h = thumb.height();
    if (!isThumbnailSize(w, h, maxIcon)) {
        reason = QString("A %1 x %2 thumbnail is not a size Winnow reads").arg(w).arg(h);
        return Result::Failed;
    }
    const qint64 cross = qAbs(qint64(w) * L.height - qint64(h) * L.width);
    if (cross > 2 * qint64(qMax(L.width, L.height))) {
        reason = QString("The %1 x %2 thumbnail does not have the %3 x %4 image's shape")
                     .arg(w).arg(h).arg(L.width).arg(L.height);
        return Result::Failed;
    }

    /*  The new IFD, its values and its one strip, in that order, at a word boundary at
        the end of the file. Every offset in it is absolute. */
    const bool big = L.big;
    const qint64 oldSize = f.size();
    const int pad = int(oldSize & 1);
    const qint64 ifdAt = oldSize + pad;
    const qint64 bpsAt = ifdAt + 2 + kEntries * 12 + 4;    // BitsPerSample: 3 SHORTs
    const qint64 xresAt = bpsAt + 6;                        // XResolution: RATIONAL
    const qint64 yresAt = xresAt + 8;                       // YResolution: RATIONAL
    const qint64 pixAt = yresAt + 8;
    const qint64 pixBytes = qint64(w) * h * 3;
    if (pixAt + pixBytes > 0xFFFFFFFFLL) {
        reason = "The file is at the 4 GB limit of a TIFF";
        return Result::Unsupported;
    }

    auto entry = [big](quint16 tag, quint16 type, quint32 count, quint32 value) {
        QByteArray e = put16(tag, big) + put16(type, big) + put32(count, big);
        // a single SHORT sits in the first two bytes of the value field, in either order
        if (type == 3 && count == 1) e += put16(quint16(value), big) + QByteArray(2, '\0');
        else e += put32(value, big);
        return e;
    };
    constexpr quint16 SHORT = 3, LONG = 4, RATIONAL = 5;

    QByteArray block(pad, '\0');
    block.reserve(int(pixAt - oldSize + pixBytes));
    block += put16(kEntries, big);
    block += entry(254, LONG, 1, 1);                    // NewSubfileType: reduced image
    block += entry(256, SHORT, 1, quint32(w));          // ImageWidth
    block += entry(257, SHORT, 1, quint32(h));          // ImageLength
    block += entry(258, SHORT, 3, quint32(bpsAt));      // BitsPerSample 8,8,8
    block += entry(259, SHORT, 1, 1);                   // Compression: none
    block += entry(262, SHORT, 1, 2);                   // PhotometricInterpretation: RGB
    block += entry(273, LONG, 1, quint32(pixAt));       // StripOffsets
    block += entry(274, SHORT, 1, 1);                   // Orientation: stored, see header
    block += entry(277, SHORT, 1, 3);                   // SamplesPerPixel
    block += entry(278, LONG, 1, quint32(h));           // RowsPerStrip: one strip
    block += entry(279, LONG, 1, quint32(pixBytes));    // StripByteCounts
    block += entry(282, RATIONAL, 1, quint32(xresAt));  // XResolution
    block += entry(283, RATIONAL, 1, quint32(yresAt));  // YResolution
    block += entry(284, SHORT, 1, 1);                   // PlanarConfiguration: chunky
    block += entry(296, SHORT, 1, 2);                   // ResolutionUnit: inch
    block += put32(0, big);                             // the new end of the chain
    for (int i = 0; i < 3; ++i) block += put16(8, big);
    /*  120 dpi, written as 1200000/10000 as Winnow always has: with the 15 entries it
        marks a thumbnail Winnow wrote, should those ever need finding again. */
    for (int i = 0; i < 2; ++i) block += put32(1200000, big) + put32(10000, big);
    for (int y = 0; y < h; ++y)
        block.append(reinterpret_cast<const char *>(thumb.constScanLine(y)), w * 3);

    // 1. the thumbnail, unreferenced until step 2
    if (!f.seek(oldSize) || f.write(block) != block.size() || !syncFile(f)) {
        reason = "Writing the thumbnail failed: " + f.errorString();
        f.resize(oldSize);
        return Result::Failed;
    }

    /*  2. the chain's last next-IFD offset, last. It was zero when the chain was read; if
           it is not now, something outside Winnow wrote to the file meanwhile. */
    auto unlink = [&] {
        if (f.seek(L.lastNextPos)) f.write(put32(0, big));
        syncFile(f);
        f.resize(oldSize);
    };
    if (!f.seek(L.lastNextPos) || f.read(4) != QByteArray(4, '\0')) {
        reason = "The file changed while its thumbnail was being written";
        f.resize(oldSize);
        return Result::Failed;
    }
    const QByteArray ptr = put32(quint32(ifdAt), big);
    if (!f.seek(L.lastNextPos) || f.write(ptr) != ptr.size() || !syncFile(f)) {
        reason = "Linking the thumbnail failed: " + f.errorString();
        unlink();
        return Result::Failed;
    }

    // 3. read back the way Winnow will read it
    Layout after;
    QString why;
    if (inspectOpen(f, maxIcon, after, why) != Result::HasThumb) {
        reason = "The written thumbnail could not be read back"
                 + (why.isEmpty() ? QString() : ": " + why);
        unlink();
        return Result::Failed;
    }
    return Result::Embedded;
}

}  // namespace TiffThumbEmbed
