#include "ifd.h"
#include "Metadata/metareport.h"
#include "Utilities/utilities.h"
#include <QDebug>

/*
    Value	Type
    1       unsigned byte
    2       ascii strings
    3       unsigned short
    4       unsigned quint32
    5       unsigned rational
    6       signed byte
    7       undefined
    8       signed short
    9       signed quint32
    10      signed rational
    11      single float
    12      double float
    13      quint32 (used for tiff IFD offsets)
*/

IFD::IFD()
{

}

quint32 IFD::readIFD(MetadataParameters &p, bool isBigEnd)
{
/*
    Uses p.file.

    hash is the hash for the image format ie jpeg, nikon nef etc
    the hash has a description for each tagID and is used for reporting.
*/

    uint tagId, tagType = 0;
    quint32 tagCount, tagValue = 0;
    IFDData ifdData;
    ifdDataHash.clear();

    /* An IFD past the end of the file reads as 0 tags: the image then has no exif,
       offsets or dimensions from it, and nothing else would say why. */
    if (!p.file.seek(p.offset) || p.offset + 2 > quint64(p.file.size())) {
        G::issueDedup("Warning", "Metadata: an IFD offset points past the end of the file",
                      "IFD::readIFD", -1, p.fPath);
        return 0;
    }
    int tags = static_cast<int>(Utilities::get16(p.file.read(2), isBigEnd));

    // iterate through IFD0, looking for the subIFD tag
    if (p.report) {
        MetaReport::header(p.hdr, p.rpt);
        QString endian;
        isBigEnd ? endian = "Big Endian" : endian = "Little Endian";
        p.rpt << "IFDOffset  Hex: "
            << QString::number(p.offset, 16).toUpper()
            << "   Dec: " << p.offset
            << "   Tag count: " << QString::number(tags)
            << "   " << endian
            << "\n"
            << "Num    Offset       hex  tagId   hex  tagType  tagCount    tagValue   tagDescription\n";
    }
    quint32 pos;
    QString tagDescription;
    for (int i = 0; i < tags; i++){
        pos = static_cast<quint32>(p.file.pos());
        tagId = Utilities::get16(p.file.read(2), isBigEnd);
        tagType = Utilities::get16(p.file.read(2), isBigEnd);
        tagCount = Utilities::get32(p.file.read(4), isBigEnd);
        // check for orientation and save offset for subsequent writing
//        if (p.hdr == "IFD0" && tagId == 274) m.orientationOffset = static_cast<uint>(p.file.pos());
        /*  ONE SHORT (or SSHORT) IS 2 BYTES OF THE 4-BYTE FIELD, IN EITHER BYTE ORDER.
            This was big-endian only, so a little-endian file had all four bytes read
            -- right only while the 2 bytes of padding are zero, which the spec asks
            for and not every writer does. ACD Systems' leaves junk there: Orientation
            1 read as 0x49490001 (1229520897), ISO 50 as 0x495E0032, and so on for
            every SHORT in the file. The value is the first 2 bytes either way. */
        if ((tagType == 3 || tagType == 8) && tagCount == 1) {
            tagValue = Utilities::get16(p.file.read(2), isBigEnd);
            p.file.read(2);
        }
        else if (tagType == 2 && tagCount == 2 && isBigEnd) {
            tagValue = Utilities::get8(p.file.read(1));
            p.file.read(3);
        }
        else tagValue = Utilities::get32(p.file.read(4), isBigEnd);

        ifdData.tagType = tagType;
        ifdData.tagCount = tagCount;
        ifdData.tagValue = tagValue;

        ifdDataHash.insert(tagId, ifdData);
        if (tagId == 40961 && tagCount == 1) exifColorSpace = int(tagValue);  // ColorSpace
        if (tagId == 40965) interopOffset = tagValue;                         // Interop IFD
        if (tagId == 50970 && tagCount == 1) dngPreviewColorSpace = int(tagValue);  // DNG

        if (p.report) {
            (p.hash->contains(tagId)) ? tagDescription = p.hash->value(tagId)
            : tagDescription = "Undefined tag";

            // Num    Offset (dec/hex)  tagId   hex  tagType  tagCount    tagValue   tagDescription

            // Num
            p.rpt.setFieldWidth(3);
            p.rpt.setFieldAlignment(QTextStream::AlignRight);
            p.rpt << QString::number(i, 10).toUpper();
            // Offset (dec/hex)
            p.rpt.setFieldWidth(10);
            p.rpt.setFieldAlignment(QTextStream::AlignRight);
            p.rpt << QString::number(pos, 10).toUpper();
            p.rpt << QString::number(pos, 16).toUpper();
            // tagID
            p.rpt.setFieldWidth(7);
            p.rpt << tagId;
            // tagID in hex
            p.rpt.setFieldWidth(6);
            p.rpt << QString::number(tagId, 16).toUpper();
            // tagType
            p.rpt.setFieldWidth(9);
            p.rpt << tagType;
            // tagCount
            p.rpt.setFieldWidth(10);
            p.rpt << tagCount;
            // tagValue
            p.rpt.setFieldWidth(12);
            p.rpt << tagValue;
            p.rpt.setFieldWidth(3);
            p.rpt << "   ";
            // tagDescription
            p.rpt.setFieldWidth(50);
            p.rpt.setFieldAlignment(QTextStream::AlignLeft);
            p.rpt << tagDescription;
            p.rpt.reset();
            p.rpt << "\n";
        }
        // quit if more than 2000 tags - prob error
        if (i>2000) {
            G::issueDedup("Warning", "Metadata: an IFD claims more than 2000 tags, read "
                          "only the first 2000", "IFD::readIFD", -1, p.fPath);
            break;
        }
    }
    quint32 offset = p.file.pos();
    quint32 nextIFDOffset = Utilities::get32(p.file.read(4), isBigEnd);
    if (p.report) {
        p.rpt << "   ";
        p.rpt.setFieldWidth(10);
        p.rpt.setFieldAlignment(QTextStream::AlignRight);
        p.rpt << QString::number(offset, 10).toUpper();
        p.rpt << QString::number(offset, 16).toUpper();
        p.rpt.reset();
        p.rpt << "    nextIFDOffset = ";
        p.rpt << QString::number(nextIFDOffset, 10).toUpper();
        p.rpt << " / " << QString::number(nextIFDOffset, 16).toUpper();
        p.rpt << " (+ start offset if JPG)";
        p.rpt << "\n";
    }
    return(nextIFDOffset);
}

QList<quint32> IFD::getSubIfdOffsets(QFile &file, quint32 subIFDaddr, int count, bool isBigEnd)
{
    if (G::isLogger) G::log("IFD::getSubIfdOffsets");
    QList<quint32> offsets;
    /*  The count is read from the file. A misread or corrupt one (16,777,216 for a
        big-endian 1 read little-endian) had every caller walk millions of garbage IFDs,
        wedging the Reader and hanging quit. No real file has more than a handful. */
    const int kMaxSubIfds = 64;
    if (count > kMaxSubIfds) count = kMaxSubIfds;
    if (!file.seek(subIFDaddr)) return offsets;
    for (int i = 0; i < count; i++) {
        const QByteArray b = file.read(4);
        if (b.size() < 4) break;                // past EOF
        offsets.append(Utilities::get32(b, isBigEnd)); // big endian by default
    }
    return offsets;
}

quint32 IFD::readIFD_B(MetadataParameters &p, bool isBigEnd)
{
/*
    Uses p.buf

    hash is the hash for the image format ie jpeg, nikon nef etc
    the hash has a description for each tagID and is used for reporting
*/

    uint tagId, tagType = 0;
    quint32 tagCount, tagValue = 0;
    IFDData ifdData;
    ifdDataHash.clear();

    p.buf.seek(p.offset);
    int tags = static_cast<int>(Utilities::get16(p.buf.read(2), isBigEnd));

    // iterate through IFD0, looking for the subIFD tag
    if (p.report) {
        MetaReport::header(p.hdr, p.rpt);
        p.rpt << "IFDOffset  Hex: "
            << QString::number(p.offset, 16).toUpper()
            << "   Dec: " << p.offset
            << "   Tag count: " << QString::number(tags)
            << "\n"
            << "Num    Offset   /   hex  tagId   hex  tagType  tagCount    tagValue   tagDescription\n";
    }
    quint32 pos;
    QString tagDescription;
    for (int i = 0; i < tags; i++){
        pos = static_cast<quint32>(p.buf.pos());
        tagId = Utilities::get16(p.buf.read(2), isBigEnd);
        tagType = Utilities::get16(p.buf.read(2), isBigEnd);
        tagCount = Utilities::get32(p.buf.read(4), isBigEnd);
        // check for orientation and save offset for subsequent writing
//        if (p.hdr == "IFD0" && tagId == 274) m.orientationOffset = static_cast<uint>(p.buf.pos());
        /*  THE SAME VALUE DECODE AS readIFD (see the notes there): one SHORT is the
            first 2 bytes in either byte order, and a big-endian 2-byte ASCII (the GPS
            N/S/E/W references) is its first byte. This copy had neither, so Exif read
            from memory (a JPEG XL brob box, libheif's HEIC Exif) lost a big-endian
            file's GPS, and a little-endian SHORT with junk padding read as garbage. */
        if ((tagType == 3 || tagType == 8) && tagCount == 1) {
            tagValue = Utilities::get16(p.buf.read(2), isBigEnd);
            p.buf.read(2);
        }
        else if (tagType == 2 && tagCount == 2 && isBigEnd) {
            tagValue = Utilities::get8(p.buf.read(1));
            p.buf.read(3);
        }
        else tagValue = Utilities::get32(p.buf.read(4), isBigEnd);

        ifdData.tagType = tagType;
        ifdData.tagCount = tagCount;
        ifdData.tagValue = tagValue;

        ifdDataHash.insert(tagId, ifdData);
        if (tagId == 40961 && tagCount == 1) exifColorSpace = int(tagValue);  // ColorSpace
        if (tagId == 40965) interopOffset = tagValue;                         // Interop IFD
        if (tagId == 50970 && tagCount == 1) dngPreviewColorSpace = int(tagValue);  // DNG

        if (p.report) {
            (p.hash->contains(tagId)) ? tagDescription = p.hash->value(tagId)
            : tagDescription = "Undefined tag";

            // Num    Offset (dec/hex)  tagId   hex  tagType  tagCount    tagValue   tagDescription

            // Num
            p.rpt.setFieldWidth(3);
            p.rpt.setFieldAlignment(QTextStream::AlignRight);
            p.rpt << QString::number(i, 10).toUpper();
            // Offset (dec/hex)
            p.rpt.setFieldWidth(10);
            p.rpt.setFieldAlignment(QTextStream::AlignRight);
            p.rpt << QString::number(pos, 10).toUpper();
            p.rpt << QString::number(pos, 16).toUpper();
            // tagID
            p.rpt.setFieldWidth(7);
            p.rpt << tagId;
            // tagID in hex
            p.rpt.setFieldWidth(6);
            p.rpt << QString::number(tagId, 16).toUpper();
            // tagType
            p.rpt.setFieldWidth(9);
            p.rpt << tagType;
            // tagCount
            p.rpt.setFieldWidth(10);
            p.rpt << tagCount;
            // tagValue
            p.rpt.setFieldWidth(12);
            p.rpt << tagValue;
            p.rpt.setFieldWidth(3);
            p.rpt << "   ";
            // tagDescription
            p.rpt.setFieldWidth(50);
            p.rpt.setFieldAlignment(QTextStream::AlignLeft);
            p.rpt << tagDescription;
            p.rpt.reset();
            p.rpt << "\n";
        }
        // quit if more than 200 tags - prob error
        if (i>200) break;
    }
    quint32 nextIFDOffset = Utilities::get32(p.buf.read(4), isBigEnd);
    if (p.report) {
        p.rpt << "   ";
        p.rpt.setFieldWidth(10);
        p.rpt.setFieldAlignment(QTextStream::AlignRight);
        p.rpt << QString::number(p.buf.pos(), 10).toUpper();
        p.rpt << QString::number(p.buf.pos(), 16).toUpper();
        p.rpt.reset();
        p.rpt << "    nextIFDOffset = ";
        p.rpt << QString::number(nextIFDOffset, 10).toUpper();
        p.rpt << " / " << QString::number(nextIFDOffset, 16).toUpper();
        p.rpt << " (+ start offset)";
        p.rpt << "\n";
    }
    return(nextIFDOffset);
}

bool IFD::writeIFDCount(MetadataParameters &p, ImageMetadata &m, quint16 count)
{
    // p.offset has been set to the next IFD offset
    p.file.seek(p.offset);
    qint64 ret = p.file.write(Utilities::put16(count, m.isBigEnd));
    if (ret == 2) return true;
    else {
        QString msg = QString::number(ret) + "bytes written (should be 4).";
        G::issue("Warning", msg, "IFD::writeIFDCount", m.row, m.fPath);
        return false;
    }
}

bool IFD::writeIFDItem(MetadataParameters &p, ImageMetadata &m,
                       quint16 tagId, quint16 tagType, quint32 tagCount, quint32 tagValue)
{
    // p.offset has been set to the next IFD offset
//    p.file.seek(p.offset);
    qint64 ret;
    ret = p.file.write(Utilities::put16(tagId, m.isBigEnd));
    if (ret != 2) return false;
    ret = p.file.write(Utilities::put16(tagType, m.isBigEnd));
    if (ret != 2) return false;
    ret = p.file.write(Utilities::put32(tagCount, m.isBigEnd));
    if (ret != 4) return false;
    if (tagType == 3 && tagCount == 1) {
        ret = p.file.write(Utilities::put16(tagValue, m.isBigEnd));
        if (ret != 2) return false;
        ret = p.file.write(Utilities::put16(0, m.isBigEnd));
        if (ret != 2) return false;
    }
    else
        ret = p.file.write(Utilities::put32(tagValue, m.isBigEnd));
    if (ret != 4) return false;
    return true;
}

QList<quint32> IFD::getSubIfdOffsets_B(QFile &file, quint32 subIFDaddr, int count, bool isBigEnd)
{
    if (G::isLogger) G::log("IFD::getSubIfdOffsets_B");
    QList<quint32> offsets;
    /*  The count is read from the file. A misread or corrupt one (16,777,216 for a
        big-endian 1 read little-endian) had every caller walk millions of garbage IFDs,
        wedging the Reader and hanging quit. No real file has more than a handful. */
    const int kMaxSubIfds = 64;
    if (count > kMaxSubIfds) count = kMaxSubIfds;
    if (!file.seek(subIFDaddr)) return offsets;
    for (int i = 0; i < count; i++) {
        const QByteArray b = file.read(4);
        if (b.size() < 4) break;                // past EOF
        offsets.append(Utilities::get32(b, isBigEnd)); // big endian by default
    }
    return offsets;
}


QByteArray IFD::readInteropIndex(QFile &file, qint64 ifdPos, bool isBigEnd)
{
    const qint64 back = file.pos();
    QByteArray index;
    if (ifdPos > 0 && file.seek(ifdPos)) {
        const int n = Utilities::get16(file.read(2), isBigEnd);
        for (int i = 0; i < n && i < 64; ++i) {
            const QByteArray e = file.read(12);
            if (e.size() < 12) break;
            if (Utilities::get16(e.left(2), isBigEnd) != 1) continue;   // InteropIndex
            index = e.mid(8, 4);                    // ASCII, count 4: held inline
            const int nul = index.indexOf('\0');
            if (nul >= 0) index.truncate(nul);
            break;
        }
    }
    file.seek(back);
    return index;
}
