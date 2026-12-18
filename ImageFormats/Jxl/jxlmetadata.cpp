#include "ImageFormats/Jxl/jxl.h"
#include "ImageFormats/Jxl/jxlboxes.h"

#include <QBuffer>
#include <QFile>

#include "Main/global.h"
#include "Metadata/colorspaces.h"
#include "Metadata/exif.h"
#include "Metadata/gps.h"
#include "Metadata/ifd.h"
#include "Metadata/imagemetadata.h"
#include "Metadata/xmp.h"
#include "Metadata/xmpapply.h"
#include "Utilities/utilities.h"

/*
    Metadata::parseJXL (declared in jxl.h): the codestream header through Jxl::ReadInfo,
    the boxes through JxlBoxes::walk. Kept apart from jxl.cpp so the decoder's link
    closure stays Qt + libjxl.
*/
namespace Jxl {

namespace {

/*
    The TIFF block of an Exif box, from memory (p.buf), so a plain box and a Brotli-packed
    one take the same path. The same fields PNG::parseExifChunk reads, plus the IFD1
    JPEG thumbnail, whose offset is made file-absolute when the block sits in the file
    as-is (tiffFileOffset >= 0) -- an unpacked brob's thumbnail has no file offset and
    is not used.
*/
void parseExif(MetadataParameters &p, ImageMetadata &m, IFD *ifd, Exif *exif, GPS *gps,
               QByteArray tiff, qint64 tiffFileOffset)
{
    p.buf.close();
    p.buf.setBuffer(&tiff);
    if (!p.buf.open(QIODevice::ReadOnly)) return;
    struct Close { QBuffer &b; ~Close() { b.close(); b.setBuffer(nullptr); } } close{p.buf};

    const quint16 order = Utilities::get16(p.buf.read(2));
    if (order != 0x4949 && order != 0x4D4D) {
        G::issueDedup("Warning", "The Exif box is not a TIFF structure; camera data skipped",
                      "Jxl::ParseMetadata", m.row, p.fPath);
        return;
    }
    const bool isBigEnd = order == 0x4D4D;
    if (Utilities::get16(p.buf.read(2), isBigEnd) != 42) return;
    const quint32 offsetIfd0 = Utilities::get32(p.buf.read(4), isBigEnd);
    const quint32 size = quint32(tiff.size());
    auto inside = [size](quint32 off) { return off >= 8 && off < size; };
    if (!inside(offsetIfd0)) return;

    p.hdr = "IFD0";
    p.offset = offsetIfd0;
    p.hash = &exif->hash;
    const quint32 offsetIfd1 = ifd->readIFD_B(p, isBigEnd);
    auto str = [&](quint32 tag) {
        const IFDData d = ifd->ifdDataHash.value(tag);
        return Utilities::getString(p.buf, d.tagValue, d.tagCount);
    };
    const quint32 offsetExif = ifd->ifdDataHash.value(34665).tagValue;
    const quint32 offsetGps = ifd->ifdDataHash.value(34853).tagValue;
    if (ifd->ifdDataHash.contains(274))
        m.orientation = int(ifd->ifdDataHash.value(274).tagValue);
    if (ifd->ifdDataHash.contains(271))   m.make = str(271);
    if (ifd->ifdDataHash.contains(272))   m.model = str(272);
    if (ifd->ifdDataHash.contains(315))   m.creator = str(315);
    if (ifd->ifdDataHash.contains(33432)) m.copyright = str(33432);

    if (inside(offsetExif)) {
        p.hdr = "IFD Exif";
        p.offset = offsetExif;
        ifd->readIFD_B(p, isBigEnd);
        const QHash<uint, IFDData> &h = ifd->ifdDataHash;

        QString created;
        if (h.contains(36867)) created = str(36867).left(19);
        if (created.isEmpty() && h.contains(36868)) created = str(36868).left(19);
        if (!created.isEmpty()) {
            const QDateTime dt = QDateTime::fromString(created, "yyyy:MM:dd hh:mm:ss");
            if (dt.isValid()) m.createdDate = dt;
        }
        if (h.contains(33434)) {
            const double x = Utilities::getReal(p.buf, h.value(33434).tagValue, isBigEnd);
            if (x > 0 && x < 1) {
                const double recip = 1.0 / x;
                m.exposureTime = recip >= 2 ? "1/" + QString::number(qRound(recip))
                                            : "1/" + QString::number(recip, 'g', 2);
                m.exposureTimeNum = x;
            }
            else if (x >= 1) {
                m.exposureTime = QString::number(uint(x));
                m.exposureTimeNum = uint(x);
            }
            if (!m.exposureTime.isEmpty()) m.exposureTime += " sec";
        }
        if (h.contains(33437)) {
            const double x = Utilities::getReal(p.buf, h.value(33437).tagValue, isBigEnd);
            m.aperture = "f/" + QString::number(x, 'f', 1);
            m.apertureNum = qRound(x * 10) / 10.0;
        }
        if (h.contains(34855)) {
            m.ISONum = int(h.value(34855).tagValue);
            m.ISO = QString::number(m.ISONum);
        }
        if (h.contains(37380)) {
            const double x = Utilities::getReal_s(p.buf, h.value(37380).tagValue, isBigEnd);
            m.exposureCompensation = QString::number(x, 'f', 1) + " EV";
            m.exposureCompensationNum = x;
        }
        if (h.contains(37386)) {
            const double x = Utilities::getReal(p.buf, h.value(37386).tagValue, isBigEnd);
            m.focalLengthNum = int(x);
            m.focalLength = QString::number(x, 'f', 0) + "mm";
        }
        if (h.contains(41989)) m.focalLength35 = int(h.value(41989).tagValue & 0xFFFF);
        if (h.contains(42036)) m.lens = str(42036);
    }

    if (inside(offsetGps)) {
        p.hdr = "IFD GPS";
        p.offset = offsetGps;
        p.hash = &gps->hash;
        ifd->readIFD_B(p, isBigEnd);
        if (ifd->ifdDataHash.contains(1))
            m.gpsCoord = gps->decode(p.buf, ifd->ifdDataHash, isBigEnd, 0);
    }

    /* IFD1: the JPEG thumbnail (513 offset, 514 length), only usable in place */
    if (tiffFileOffset >= 0 && inside(offsetIfd1)) {
        p.hdr = "IFD1";
        p.offset = offsetIfd1;
        p.hash = &exif->hash;
        ifd->readIFD_B(p, isBigEnd);
        const quint32 off = ifd->ifdDataHash.value(513).tagValue;
        const quint32 len = ifd->ifdDataHash.value(514).tagValue;
        if (len > 0 && off >= 8 && quint64(off) + len <= size) {
            m.offsetThumb = quint32(tiffFileOffset + off);
            m.lengthThumb = len;
        }
    }
}

} // namespace

bool ParseMetadata(MetadataParameters &p, ImageMetadata &m, IFD *ifd, Exif *exif,
                   GPS *gps)
{
    const QString src = "Jxl::ParseMetadata";
    m.parseSource = src;
    if (!p.file.isOpen()) return false;

    Info info;
    QString err;
    if (!ReadInfo(p.file, info, &err)) {
        G::issueDedup("Warning", "JPEG XL header could not be read: " + err, src, m.row,
                      p.fPath);
        return false;
    }
    m.width = info.width;
    m.height = info.height;
    m.widthOrigPreview = m.width;
    m.heightOrigPreview = m.height;
    m.samplesPerPixel = info.colorChannels + (info.hasAlpha ? 1 : 0);
    /* the file is the image: nothing at an offset to decode (like PNG) */
    m.offsetFull = 0;
    m.lengthFull = quint32(qMin<qint64>(p.file.size(), 0xFFFFFFFF));
    m.offsetThumb = 0;
    m.lengthThumb = 0;

    if (!info.icc.isEmpty()) {
        m.colorSpace = ColorSpaces::fromIcc(info.icc);
        if (m.colorSpace != ColorSpaces::sRGB) m.iccBuf = info.icc;
    }
    else if (info.colorChannels == 3) {
        m.colorSpace = ColorSpaces::sRGB;
    }

    /* the metadata boxes (a bare codestream has none) */
    bool walkOk = true;
    const QList<JxlBoxes::Box> boxes = JxlBoxes::walk(p.file, &walkOk);
    if (!walkOk)
        G::issueDedup("Warning", "JPEG XL container is damaged after its first boxes; "
                      "later metadata may be missing", src, m.row, p.fPath);
    const qint64 kMaxMeta = 16 << 20;           // Exif or XMP larger than this is junk
    QByteArray xmpBytes;
    for (const JxlBoxes::Box &box : boxes) {
        if (G::stop) return false;
        const bool isExif = box.type == "Exif";
        const bool isXml = box.type == "xml ";
        const bool isBrob = box.type == "brob";
        if (!isExif && !isXml && !isBrob) continue;
        if (box.payloadLength > kMaxMeta) {
            G::issueDedup("Warning", "JPEG XL " + QString::fromLatin1(box.type).trimmed() +
                          " box is implausibly large; skipped", src, m.row, p.fPath);
            continue;
        }
        if (isBrob) {
            /* peek at the inner type: only packed Exif and XMP are worth unpacking */
            if (!p.file.seek(box.payloadOffset)) continue;
            const QByteArray inner = p.file.read(4);
            if (inner != "Exif" && inner != "xml ") continue;
        }
        if (!p.file.seek(box.payloadOffset)) continue;
        QByteArray payload = p.file.read(box.payloadLength);
        if (payload.size() < box.payloadLength) {
            G::issueDedup("Warning", "JPEG XL metadata box is truncated; skipped", src,
                          m.row, p.fPath);
            continue;
        }
        qint64 fileBase = box.payloadOffset;
        QByteArray type = box.type;
        if (isBrob) {
            QByteArray unpacked;
            QString why;
            if (!DecompressBrob(payload, type, unpacked, &why)) {
                G::issueDedup("Warning", "Compressed JPEG XL " +
                              QString::fromLatin1(payload.left(4)).trimmed() +
                              " (brob box) could not be unpacked: " + why, src, m.row,
                              p.fPath);
                continue;
            }
            payload = unpacked;
            fileBase = -1;                      // no longer at a file offset
        }
        if (type == "Exif") {
            qint64 tiffStart = 0;
            const QByteArray tiff = JxlBoxes::exifTiff(payload, &tiffStart);
            if (tiff.isEmpty()) {
                G::issueDedup("Warning", "JPEG XL Exif box is malformed; camera data "
                              "skipped", src, m.row, p.fPath);
                continue;
            }
            parseExif(p, m, ifd, exif, gps, tiff, fileBase >= 0 ? fileBase + tiffStart : -1);
        }
        else if (type == "xml " && xmpBytes.isEmpty()) {
            xmpBytes = payload;
        }
    }

    /* the codestream's orientation is the image's, whatever Exif said */
    m.orientation = info.orientation;

    /* the xml box is a whole XMP packet; Xmp's buffer constructor takes the
       <x:xmpmeta> element alone (the file constructor finds it the same way) */
    const qsizetype xs = xmpBytes.indexOf("<x:xmpmeta");
    const qsizetype xe = xs < 0 ? -1 : xmpBytes.indexOf("</x:xmpmeta", xs);
    if (!xmpBytes.isEmpty() && (xs < 0 || xe < 0))
        G::issueDedup("Warning", "JPEG XL XMP box has no x:xmpmeta element; skipped", src,
                      m.row, p.fPath);
    if (xs >= 0 && xe >= 0 && !G::stop) {
        Xmp xmp(xmpBytes.mid(xs, xe + 12 - xs), p.instance);
        m.isXmp = true;
        applyXmp(xmp, m, p);
        if (p.report) p.xmpString = xmp.srcToString();
    }
    m._orientation = m.orientation;
    m._rotationDegrees = m.rotationDegrees;
    return true;
}

} // namespace Jxl
