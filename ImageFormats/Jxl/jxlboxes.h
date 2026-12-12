#ifndef JXLBOXES_H
#define JXLBOXES_H

#include <QByteArray>
#include <QIODevice>
#include <QList>
#include <QtEndian>
#include <cstring>

/*
    JPEG XL FILE STRUCTURE, without libjxl (ISO/IEC 18181-2).

    A .jxl file is one of two things:
      - a BARE CODESTREAM, starting FF 0A. It has no metadata boxes at all: everything
        Winnow reads (size, orientation, color) is in the codestream header, which
        libjxl parses (Jxl::ReadInfo).
      - an ISOBMFF-style CONTAINER, starting with the 12-byte signature box
        00 00 00 0C 'JXL ' 0D 0A 87 0A. Boxes follow: size (4 bytes, big-endian), type
        (4 bytes); size 1 = a 64-bit size follows the type, size 0 = the box runs to the
        end of the file. The codestream is in a jxlc box or split over jxlp boxes; the
        metadata is in Exif, "xml " (XMP) and jumb boxes, or Brotli-compressed in a brob
        box whose payload starts with the inner box type.

    HEADER-ONLY AND LIBJXL-FREE so tst_jxlboxes can pin the walk byte by byte. Only box
    HEADERS are read here -- the caller reads the payloads it wants.
*/
namespace JxlBoxes {

enum class Kind { NotJxl, Codestream, Container };

struct Box {
    QByteArray type;            // 4 characters
    qint64 payloadOffset = 0;   // file offset of the first payload byte
    qint64 payloadLength = 0;
};

inline Kind sniff(const QByteArray &head)
{
    const auto b = reinterpret_cast<const unsigned char *>(head.constData());
    if (head.size() >= 2 && b[0] == 0xFF && b[1] == 0x0A) return Kind::Codestream;
    static const unsigned char sig[12] = {0x00, 0x00, 0x00, 0x0C, 'J', 'X', 'L', ' ',
                                          0x0D, 0x0A, 0x87, 0x0A};
    if (head.size() >= 12 && memcmp(b, sig, 12) == 0) return Kind::Container;
    return Kind::NotJxl;
}

/*
    The boxes of a container, in file order. A truncated or corrupt box ends the walk
    (ok = false) with the boxes found before it, which are still usable: a damaged tail
    must not cost the metadata at the front. A bare codestream has no boxes (ok = true).
*/
inline QList<Box> walk(QIODevice &io, bool *ok = nullptr)
{
    QList<Box> boxes;
    if (ok) *ok = true;
    const qint64 fileSize = io.size();
    if (!io.seek(0)) { if (ok) *ok = false; return boxes; }
    if (sniff(io.read(12)) != Kind::Container) return boxes;

    qint64 pos = 0;
    /* a corrupt size could loop or walk millions of boxes; real files have a handful */
    for (int guard = 0; pos < fileSize && guard < 100000; ++guard) {
        if (!io.seek(pos)) break;
        const QByteArray hdr = io.read(8);
        if (hdr.size() < 8) { if (ok) *ok = false; break; }
        const auto u = reinterpret_cast<const uchar *>(hdr.constData());
        quint64 size = qFromBigEndian<quint32>(u);
        qint64 headerLen = 8;
        if (size == 1) {
            const QByteArray large = io.read(8);
            if (large.size() < 8) { if (ok) *ok = false; break; }
            size = qFromBigEndian<quint64>(reinterpret_cast<const uchar *>(large.constData()));
            headerLen = 16;
        }
        else if (size == 0) {
            size = quint64(fileSize - pos);
        }
        if (size < quint64(headerLen) || size > quint64(fileSize - pos)) {
            if (ok) *ok = false;
            break;
        }
        Box box;
        box.type = hdr.mid(4, 4);
        box.payloadOffset = pos + headerLen;
        box.payloadLength = qint64(size) - headerLen;
        boxes.append(box);
        pos += qint64(size);
    }
    return boxes;
}

/*
    An Exif box payload starts with a 4-byte big-endian offset from the END of that
    field to the TIFF header (normally 0; some writers keep the "Exif\0\0" prefix and
    write 6). Returns the TIFF block, or empty when the offset is out of range.
*/
inline QByteArray exifTiff(const QByteArray &payload, qint64 *tiffStart = nullptr)
{
    if (payload.size() < 4 + 8) return QByteArray();
    const quint32 skip =
        qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(payload.constData()));
    if (qint64(skip) > payload.size() - 4 - 8) return QByteArray();
    if (tiffStart) *tiffStart = 4 + qint64(skip);
    return payload.mid(4 + int(skip));
}

} // namespace JxlBoxes

#endif // JXLBOXES_H
