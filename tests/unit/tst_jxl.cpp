#include <QtTest>
#include <QBuffer>
#include <QColorSpace>
#include <QTemporaryDir>
#include <QFloat16>
#include <cmath>
#include <vector>

#include "ImageFormats/Jxl/jxl.h"
#include "ImageFormats/Jxl/jxlboxes.h"
#include "Metadata/exif.h"
#include "Metadata/gps.h"
#include "Metadata/ifd.h"
#include "Metadata/imagemetadata.h"

/*
    STANDALONE JPEG XL (ImageFormats/Jxl).

    THE BOX WALK AND THE EXIF BLOCK need no libjxl and are pinned byte by byte: the
    container's size 1 (64-bit largesize) and size 0 (to end of file) boxes, a truncated
    box that must not cost the boxes before it, and the Exif box's 4-byte offset field.

    THE DECODES read tiny files written by libjxl's encoder (tests/fixtures/jxl, see
    makefixtures.cpp there): every one is the same pattern -- red rises left to right,
    green top to bottom, blue a constant half -- so a decode is checked at known pixels.
    Without libjxl (no WINNOW_HAVE_JXL) they are skipped, and the one thing checked is
    that the stubs fail rather than pretend.

    THE THUMBNAIL is compared against a scaled full decode over the whole image: the
    first threaded version reset its accumulator when libjxl started a new batch of
    rows, and every row before the last batch came out black.

    PARSEMETADATA reads a container built here around a fixture's codestream, with a
    big-endian Exif box (camera fields, GPS, an IFD1 JPEG thumbnail) and an XMP box,
    and the encoder's Brotli-packed (brob) version of the same boxes.
*/
class tst_jxl : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    // libjxl-free
    void sniffKinds();
    void walkContainer();
    void walkTruncatedKeepsEarlierBoxes();
    void walkBareCodestreamHasNoBoxes();
    void exifTiffOffsetField();

    // libjxl
    void stubsFailWithoutLibjxl();
    void readInfo();
    void decodePixels();
    void decodeKeepsDepth();
    void decodeKeepsStoredOrientation();
    void thumbDcMatchesFullDecode();
    void thumbFullDecodeHasNoBlackRows();
    void thumbNeverUpscales();
    void thumbTryOtherStopsBeforeTheImage();
    void brobUnpacksToThePlainBoxes();
    void brobCorruptFails();
    void parseMetadataPlainBoxes();
    void parseMetadataBrobBoxes();
    void encodeLossyRoundTrip();
    void encodeLosslessIsExact();
    void encodeQuality100IsStillLossy();
    void encodeKeepsAlpha();
    void encodeTagsTheSpace();
    void encodeBadPathLeavesNoFile();
    void linearHalfRoundTrip();

private:
    static QByteArray be16(quint16 v);
    static QByteArray be32(quint32 v);
    static QByteArray box(const QByteArray &type, const QByteArray &payload);
    static QByteArray signature();
    static QByteArray ftyp();
    QString fixture(const QString &name) const;
    QByteArray readFile(const QString &path) const;
    QString write(const QString &name, const QByteArray &bytes);
    static int meanAbsDiff(const QImage &a, const QImage &b);
    static QByteArray boxPayload(const QString &path, const QByteArray &type);
    QByteArray bigEndianExifTiff(const QByteArray &jpeg, quint32 *jpegOffset) const;

    QString fixtureDir;
    QTemporaryDir tmp;
};

/* ------------------------------------------------------------------ helpers */

QByteArray tst_jxl::be16(quint16 v)
{
    QByteArray a(2, 0);
    qToBigEndian(v, reinterpret_cast<uchar *>(a.data()));
    return a;
}

QByteArray tst_jxl::be32(quint32 v)
{
    QByteArray a(4, 0);
    qToBigEndian(v, reinterpret_cast<uchar *>(a.data()));
    return a;
}

QByteArray tst_jxl::box(const QByteArray &type, const QByteArray &payload)
{
    return be32(quint32(8 + payload.size())) + type + payload;
}

QByteArray tst_jxl::signature()
{
    return QByteArray::fromHex("0000000C4A584C200D0A870A");
}

QByteArray tst_jxl::ftyp()
{
    return box("ftyp", QByteArray("jxl ") + be32(0) + QByteArray("jxl "));
}

QString tst_jxl::fixture(const QString &name) const
{
    return fixtureDir + "/" + name;
}

QByteArray tst_jxl::readFile(const QString &path) const
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QByteArray();
    return f.readAll();
}

QString tst_jxl::write(const QString &name, const QByteArray &bytes)
{
    const QString path = tmp.filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return QString();
    f.write(bytes);
    return path;
}

int tst_jxl::meanAbsDiff(const QImage &a0, const QImage &b0)
{
    const QImage a = a0.convertToFormat(QImage::Format_RGB32);
    const QImage b = b0.convertToFormat(QImage::Format_RGB32);
    if (a.size() != b.size()) return 9999;
    qint64 sum = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
            sum += qAbs(qRed(p) - qRed(q)) + qAbs(qGreen(p) - qGreen(q))
                   + qAbs(qBlue(p) - qBlue(q));
        }
    return int(sum / (qint64(a.width()) * a.height() * 3));
}

QByteArray tst_jxl::boxPayload(const QString &path, const QByteArray &type)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QByteArray();
    for (const JxlBoxes::Box &b : JxlBoxes::walk(f)) {
        if (b.type != type) continue;
        f.seek(b.payloadOffset);
        return f.read(b.payloadLength);
    }
    return QByteArray();
}

/*
    A big-endian TIFF block as a camera writes one: IFD0 (Make, Model, Orientation 6,
    the Exif and GPS pointers, then IFD1), the Exif IFD (DateTimeOriginal, ISO), the GPS
    IFD (N 49 deg 30', W 123 deg 15') and IFD1 (a JPEG thumbnail). Offsets are from the
    TIFF header; *jpegOffset is where the JPEG starts.
*/
QByteArray tst_jxl::bigEndianExifTiff(const QByteArray &jpeg, quint32 *jpegOffset) const
{
    auto entry = [](quint16 tag, quint16 type, quint32 count, const QByteArray &value4) {
        return be16(tag) + be16(type) + be32(count) + value4;
    };
    auto shortValue = [](quint16 v) { return be16(v) + be16(0); };
    auto ascii2 = [](char c) { return QByteArray(1, c) + QByteArray(3, 0); };

    const quint32 ifd0 = 8, exifIfd = ifd0 + 2 + 5 * 12 + 4;      // 74
    const quint32 gpsIfd = exifIfd + 2 + 2 * 12 + 4;               // 104
    const quint32 ifd1 = gpsIfd + 2 + 4 * 12 + 4;                  // 158
    const quint32 make = ifd1 + 2 + 2 * 12 + 4;                    // 188
    const QByteArray makeStr("Canon", 6), modelStr("EOS R5", 7);
    const QByteArray dateStr("2024:05:06 07:08:09", 20);
    const quint32 model = make + quint32(makeStr.size());
    const quint32 date = model + quint32(modelStr.size()) + 1;    // even
    const quint32 lat = date + quint32(dateStr.size());
    const quint32 lon = lat + 24;
    const quint32 thumb = lon + 24;
    *jpegOffset = thumb;

    QByteArray t = QByteArray("MM") + be16(42) + be32(ifd0);
    t += be16(5);
    t += entry(271, 2, quint32(makeStr.size()), be32(make));
    t += entry(272, 2, quint32(modelStr.size()), be32(model));
    t += entry(274, 3, 1, shortValue(6));
    t += entry(34665, 4, 1, be32(exifIfd));
    t += entry(34853, 4, 1, be32(gpsIfd));
    t += be32(ifd1);
    t += be16(2);
    t += entry(36867, 2, quint32(dateStr.size()), be32(date));
    t += entry(34855, 3, 1, shortValue(400));
    t += be32(0);
    t += be16(4);
    t += entry(1, 2, 2, ascii2('N'));
    t += entry(2, 5, 3, be32(lat));
    t += entry(3, 2, 2, ascii2('W'));
    t += entry(4, 5, 3, be32(lon));
    t += be32(0);
    t += be16(2);
    t += entry(513, 4, 1, be32(thumb));
    t += entry(514, 4, 1, be32(quint32(jpeg.size())));
    t += be32(0);
    Q_ASSERT(quint32(t.size()) == make);
    t += makeStr + modelStr + QByteArray(1, 0) + dateStr;
    t += be32(49) + be32(1) + be32(30) + be32(1) + be32(0) + be32(1);
    t += be32(123) + be32(1) + be32(15) + be32(1) + be32(0) + be32(1);
    Q_ASSERT(quint32(t.size()) == thumb);
    t += jpeg;
    return t;
}

void tst_jxl::initTestCase()
{
    fixtureDir = QFINDTESTDATA("../fixtures/jxl");
    QVERIFY2(!fixtureDir.isEmpty(), "tests/fixtures/jxl not found");
    QVERIFY(tmp.isValid());
}

/* ------------------------------------------------------------- libjxl-free */

void tst_jxl::sniffKinds()
{
    QCOMPARE(JxlBoxes::sniff(QByteArray::fromHex("FF0A")), JxlBoxes::Kind::Codestream);
    QCOMPARE(JxlBoxes::sniff(signature()), JxlBoxes::Kind::Container);
    QCOMPARE(JxlBoxes::sniff(QByteArray::fromHex("FFD8FFE0")), JxlBoxes::Kind::NotJxl);
    QCOMPARE(JxlBoxes::sniff(signature().left(11)), JxlBoxes::Kind::NotJxl);
}

void tst_jxl::walkContainer()
{
    /* a largesize box (size 1, 64-bit size after the type) and a last box of size 0,
       which runs to the end of the file */
    const QByteArray exifPayload(30, 'e');
    const QByteArray large = be32(1) + QByteArray("Exif") + be32(0)
                             + be32(16 + exifPayload.size()) + exifPayload;
    const QByteArray tail = be32(0) + QByteArray("jxlc") + QByteArray(50, 'c');
    QByteArray bytes = signature() + ftyp() + large + tail;
    QBuffer buf(&bytes);
    QVERIFY(buf.open(QIODevice::ReadOnly));
    bool ok = false;
    const QList<JxlBoxes::Box> boxes = JxlBoxes::walk(buf, &ok);
    QVERIFY(ok);
    QCOMPARE(boxes.size(), 4);
    QCOMPARE(boxes[1].type, QByteArray("ftyp"));
    QCOMPARE(boxes[2].type, QByteArray("Exif"));
    QCOMPARE(boxes[2].payloadOffset, qint64(signature().size() + ftyp().size() + 16));
    QCOMPARE(boxes[2].payloadLength, qint64(exifPayload.size()));
    QCOMPARE(boxes[3].type, QByteArray("jxlc"));
    QCOMPARE(boxes[3].payloadLength, qint64(50));
}

void tst_jxl::walkTruncatedKeepsEarlierBoxes()
{
    QByteArray bytes = signature() + ftyp() + box("xml ", "<x/>")
                       + be32(1000) + QByteArray("Exif") + QByteArray(10, 0);
    QBuffer buf(&bytes);
    QVERIFY(buf.open(QIODevice::ReadOnly));
    bool ok = true;
    const QList<JxlBoxes::Box> boxes = JxlBoxes::walk(buf, &ok);
    QVERIFY(!ok);
    QCOMPARE(boxes.size(), 3);
    QCOMPARE(boxes.last().type, QByteArray("xml "));
}

void tst_jxl::walkBareCodestreamHasNoBoxes()
{
    QByteArray bytes = QByteArray::fromHex("FF0A") + QByteArray(40, 0);
    QBuffer buf(&bytes);
    QVERIFY(buf.open(QIODevice::ReadOnly));
    bool ok = false;
    QVERIFY(JxlBoxes::walk(buf, &ok).isEmpty());
    QVERIFY(ok);
}

void tst_jxl::exifTiffOffsetField()
{
    const QByteArray tiff = QByteArray("MM") + be16(42) + be32(8) + QByteArray(6, 0);
    qint64 start = -1;
    QCOMPARE(JxlBoxes::exifTiff(be32(0) + tiff, &start), tiff);
    QCOMPARE(start, qint64(4));
    /* a writer that kept the JPEG APP1 "Exif\0\0" prefix says so with offset 6 */
    QCOMPARE(JxlBoxes::exifTiff(be32(6) + QByteArray("Exif\0\0", 6) + tiff, &start), tiff);
    QCOMPARE(start, qint64(10));
    QVERIFY(JxlBoxes::exifTiff(be32(500) + tiff).isEmpty());
    QVERIFY(JxlBoxes::exifTiff(be32(0)).isEmpty());
}

/* ------------------------------------------------------------------ libjxl */

#define REQUIRE_JXL() \
    if (!Jxl::Available()) QSKIP("built without libjxl (WINNOW_HAVE_JXL)")

void tst_jxl::stubsFailWithoutLibjxl()
{
    if (Jxl::Available()) QSKIP("libjxl present");
    QImage im;
    QString err;
    QVERIFY(!Jxl::Decode(fixture("lossy.jxl"), im, false, true, &err));
    QVERIFY(im.isNull());
    QVERIFY(!err.isEmpty());
}

void tst_jxl::readInfo()
{
    REQUIRE_JXL();
    struct Row { const char *file; int bits, orientation, channels; bool alpha, icc; };
    const Row rows[] = {
        {"lossy.jxl",      8, 1, 3, false, true},
        {"lossless16.jxl", 16, 1, 3, false, true},
        {"gray.jxl",       8, 1, 1, false, false},  // decoded to RGB, no profile
        {"alpha.jxl",      8, 1, 3, true,  true},
        {"rot6.jxl",       8, 6, 3, false, true},
    };
    for (const Row &r : rows) {
        QFile f(fixture(r.file));
        QVERIFY(f.open(QIODevice::ReadOnly));
        Jxl::Info info;
        QString err;
        QVERIFY2(Jxl::ReadInfo(f, info, &err), qPrintable(QString(r.file) + ": " + err));
        QCOMPARE(info.width, 64);
        QCOMPARE(info.height, 48);
        QCOMPARE(info.bitsPerSample, r.bits);
        QCOMPARE(info.orientation, r.orientation);
        QCOMPARE(info.colorChannels, r.channels);
        QCOMPARE(info.hasAlpha, r.alpha);
        QCOMPARE(!info.icc.isEmpty(), r.icc);
    }
}

void tst_jxl::decodePixels()
{
    REQUIRE_JXL();
    QImage im;
    QString err;
    QVERIFY2(Jxl::Decode(fixture("lossy.jxl"), im, false, true, &err), qPrintable(err));
    QCOMPARE(im.size(), QSize(64, 48));
    QCOMPARE(im.format(), QImage::Format_RGBX8888);
    /* right edge, middle row: red full, green about half, blue half */
    QColor c = im.pixelColor(63, 24);
    QVERIFY2(c.red() > 245 && qAbs(c.green() - 130) < 8 && qAbs(c.blue() - 128) < 8,
             qPrintable(c.name()));
    c = im.pixelColor(0, 0);
    QVERIFY2(c.red() < 10 && c.green() < 10, qPrintable(c.name()));

    QVERIFY(Jxl::Decode(fixture("gray.jxl"), im, false, true, &err));
    c = im.pixelColor(63, 24);
    QCOMPARE(c.red(), c.green());
    QCOMPARE(c.green(), c.blue());

    QVERIFY(Jxl::Decode(fixture("alpha.jxl"), im, false, true, &err));
    QCOMPARE(im.format(), QImage::Format_RGBA8888);
    QVERIFY2(qAbs(im.pixelColor(10, 10).alpha() - 195) <= 1,
             qPrintable(QString::number(im.pixelColor(10, 10).alpha())));
}

void tst_jxl::decodeKeepsDepth()
{
    REQUIRE_JXL();
    QImage im;
    QVERIFY(Jxl::Decode(fixture("lossless16.jxl"), im, true, true));
    QCOMPARE(im.format(), QImage::Format_RGBX64);
    /* lossless: the right edge is exactly 65535, the middle row's green exact */
    const QRgba64 *row = reinterpret_cast<const QRgba64 *>(im.constScanLine(24));
    QCOMPARE(int(row[63].red()), 65535);
    QCOMPARE(int(row[63].green()), 24 * 65535 / 47);
    QVERIFY(Jxl::Decode(fixture("lossless16.jxl"), im, false, true));
    QCOMPARE(im.format(), QImage::Format_RGBX8888);
}

void tst_jxl::decodeKeepsStoredOrientation()
{
    REQUIRE_JXL();
    QImage im;
    QVERIFY(Jxl::Decode(fixture("rot6.jxl"), im, false, true));
    QCOMPARE(im.size(), QSize(64, 48));        // not turned: Winnow rotates
    QVERIFY(im.pixelColor(63, 24).red() > 245);
}

void tst_jxl::thumbDcMatchesFullDecode()
{
    REQUIRE_JXL();
    QImage thumb, full;
    Jxl::ThumbSource src;
    QString err;
    QVERIFY2(Jxl::DecodeThumb(fixture("dc.jxl"), 256, thumb, src, nullptr, &err),
             qPrintable(err));
    QCOMPARE(src, Jxl::ThumbSource::DC);
    QCOMPARE(thumb.size(), QSize(256, 171));
    QVERIFY(Jxl::Decode(fixture("dc.jxl"), full, false, true));
    const QImage ref = full.scaled(thumb.size(), Qt::IgnoreAspectRatio,
                                   Qt::SmoothTransformation);
    const int diff = meanAbsDiff(thumb, ref);
    QVERIFY2(diff <= 4, qPrintable(QString("mean |diff| %1").arg(diff)));
}

void tst_jxl::thumbFullDecodeHasNoBlackRows()
{
    REQUIRE_JXL();
    QImage thumb, full;
    Jxl::ThumbSource src;
    QVERIFY(Jxl::DecodeThumb(fixture("lossless512.jxl"), 256, thumb, src));
    QCOMPARE(src, Jxl::ThumbSource::Full);         // lossless: no DC step
    QCOMPARE(thumb.size(), QSize(256, 192));
    QVERIFY(Jxl::Decode(fixture("lossless512.jxl"), full, false, true));
    const QImage ref = full.scaled(thumb.size(), Qt::IgnoreAspectRatio,
                                   Qt::SmoothTransformation);
    const int diff = meanAbsDiff(thumb, ref);
    QVERIFY2(diff <= 3, qPrintable(QString("mean |diff| %1").arg(diff)));
    /* every row has its green: none was left unwritten */
    for (int y = 8; y < thumb.height(); y += 8)
        QVERIFY2(thumb.pixelColor(128, y).green() > 0, qPrintable(QString::number(y)));
}

void tst_jxl::thumbNeverUpscales()
{
    REQUIRE_JXL();
    QImage thumb;
    Jxl::ThumbSource src;
    QVERIFY(Jxl::DecodeThumb(fixture("lossy.jxl"), 256, thumb, src));
    QCOMPARE(thumb.size(), QSize(64, 48));
}

void tst_jxl::thumbTryOtherStopsBeforeTheImage()
{
    REQUIRE_JXL();
    QImage thumb;
    Jxl::ThumbSource src;
    int calls = 0;
    QVERIFY(Jxl::DecodeThumb(fixture("dc.jxl"), 256, thumb, src,
                             [&]() { ++calls; return true; }));
    QCOMPARE(calls, 1);
    QCOMPARE(src, Jxl::ThumbSource::Other);
    QVERIFY(thumb.isNull());                   // the caller's source fills it

    calls = 0;
    QVERIFY(Jxl::DecodeThumb(fixture("dc.jxl"), 256, thumb, src,
                             [&]() { ++calls; return false; }));
    QCOMPARE(calls, 1);
    QCOMPARE(src, Jxl::ThumbSource::DC);
}

void tst_jxl::brobUnpacksToThePlainBoxes()
{
    REQUIRE_JXL();
    const QByteArray plainExif = boxPayload(fixture("boxes.jxl"), "Exif");
    const QByteArray plainXmp = boxPayload(fixture("boxes.jxl"), "xml ");
    QVERIFY(!plainExif.isEmpty() && !plainXmp.isEmpty());

    QFile f(fixture("brob.jxl"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    int seen = 0;
    for (const JxlBoxes::Box &b : JxlBoxes::walk(f)) {
        if (b.type != "brob") continue;
        f.seek(b.payloadOffset);
        const QByteArray payload = f.read(b.payloadLength);
        QByteArray type, out;
        QString err;
        QVERIFY2(Jxl::DecompressBrob(payload, type, out, &err), qPrintable(err));
        if (type == "Exif") QCOMPARE(out, plainExif);
        else if (type == "xml ") QCOMPARE(out, plainXmp);
        else QFAIL(type.constData());
        ++seen;
    }
    QCOMPARE(seen, 2);
}

void tst_jxl::brobCorruptFails()
{
    REQUIRE_JXL();
    QByteArray type, out;
    QString err;
    QVERIFY(!Jxl::DecompressBrob(QByteArray("Exif") + QByteArray(40, char(0xA5)), type,
                                 out, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!Jxl::DecompressBrob(QByteArray("Ex"), type, out, &err));
}

void tst_jxl::parseMetadataPlainBoxes()
{
    REQUIRE_JXL();
    /* the lossy fixture's bare codestream, in a container with Exif and XMP boxes */
    const QByteArray codestream = readFile(fixture("lossy.jxl"));
    QVERIFY(codestream.startsWith("\xFF\x0A"));
    QByteArray jpeg;
    {
        QImage thumbImage(160, 120, QImage::Format_RGB32);
        thumbImage.fill(Qt::darkCyan);
        QBuffer b(&jpeg);
        QVERIFY(b.open(QIODevice::WriteOnly));
        QVERIFY(thumbImage.save(&b, "JPG"));
    }
    quint32 jpegInTiff = 0;
    const QByteArray tiff = bigEndianExifTiff(jpeg, &jpegInTiff);
    const QByteArray xmp =
        "<?xpacket begin='' id='W5M0MpCehiHzreSzNTczkc9d'?><x:xmpmeta "
        "xmlns:x='adobe:ns:meta/'><rdf:RDF "
        "xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'><rdf:Description "
        "rdf:about='' xmlns:xmp='http://ns.adobe.com/xap/1.0/' xmp:Rating='3' "
        "xmlns:xmpMM='http://ns.adobe.com/xap/1.0/mm/'/></rdf:RDF></x:xmpmeta>"
        "<?xpacket end='w'?>";
    const QByteArray head = signature() + ftyp();
    const QByteArray exifBox = box("Exif", be32(0) + tiff);
    const QByteArray bytes = head + exifBox + box("xml ", xmp) + box("jxlc", codestream);
    const QString path = write("plain.jxl", bytes);
    QVERIFY(!path.isEmpty());

    MetadataParameters p;
    ImageMetadata m;
    IFD ifd;
    Exif exif;
    GPS gps;
    p.fPath = path;
    p.instance = 0;
    p.report = false;
    p.file.setFileName(path);
    QVERIFY(p.file.open(QIODevice::ReadOnly));
    QVERIFY(Jxl::ParseMetadata(p, m, &ifd, &exif, &gps));
    p.file.close();

    QCOMPARE(m.width, 64);
    QCOMPARE(m.height, 48);
    QCOMPARE(m.make, QString("Canon"));
    QCOMPARE(m.model, QString("EOS R5"));
    QCOMPARE(m.ISONum, 400);
    QCOMPARE(m.createdDate, QDateTime(QDate(2024, 5, 6), QTime(7, 8, 9)));
    QVERIFY2(m.gpsCoord.contains("N") && m.gpsCoord.contains("W")
             && m.gpsCoord.startsWith("49"), qPrintable(m.gpsCoord));
    QCOMPARE(m.rating, QString("3"));
    /* the codestream's orientation (1), not Exif's 6 */
    QCOMPARE(m.orientation, 1);
    /* the IFD1 JPEG, file-absolute */
    const quint32 expect = quint32(head.size() + 8 + 4) + jpegInTiff;
    QCOMPARE(m.offsetThumb, expect);
    QCOMPARE(m.lengthThumb, quint32(jpeg.size()));
    QCOMPARE(bytes.mid(int(m.offsetThumb), int(m.lengthThumb)), jpeg);
}

void tst_jxl::parseMetadataBrobBoxes()
{
    REQUIRE_JXL();
    const QString path = fixture("brob.jxl");
    MetadataParameters p;
    ImageMetadata m;
    IFD ifd;
    Exif exif;
    GPS gps;
    p.fPath = path;
    p.instance = 0;
    p.report = false;
    p.file.setFileName(path);
    QVERIFY(p.file.open(QIODevice::ReadOnly));
    QVERIFY(Jxl::ParseMetadata(p, m, &ifd, &exif, &gps));
    p.file.close();
    QCOMPARE(m.rating, QString("4"));           // from the packed XMP
    QCOMPARE(m.orientation, 1);                 // codestream, over the packed Exif's 6
    QCOMPARE(m.offsetThumb, quint32(0));        // an unpacked block has no file offset
}


/* ---- Encode (export) ---- */

static QImage gradient(QImage::Format f, int w = 96, int h = 64)
{
    QImage im(w, h, f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            im.setPixelColor(x, y, QColor::fromRgbF(float(x) / (w - 1), float(y) / (h - 1),
                                                    0.5f, 1.0f));
    return im;
}

static double meanAbsDiff8(const QImage &a, const QImage &b)
{
    const QImage x = a.convertToFormat(QImage::Format_RGB888);
    const QImage y = b.convertToFormat(QImage::Format_RGB888);
    double sum = 0;
    for (int r = 0; r < x.height(); ++r) {
        const uchar *p = x.constScanLine(r), *q = y.constScanLine(r);
        for (int i = 0; i < x.width() * 3; ++i) sum += std::abs(int(p[i]) - int(q[i]));
    }
    return sum / (double(x.width()) * x.height() * 3);
}

void tst_jxl::encodeLossyRoundTrip()
{
    REQUIRE_JXL();
    QTemporaryDir dir;
    const QString path = dir.filePath("lossy.jxl");
    const QImage src = gradient(QImage::Format_RGB32);
    QString err;
    QVERIFY2(Jxl::Encode(src, path, 90, false, Jxl::Space::sRGB, &err), qPrintable(err));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(JxlBoxes::sniff(f.peek(16)), JxlBoxes::Kind::Container);  // boxes for ExifTool
    Jxl::Info info;
    QVERIFY(Jxl::ReadInfo(f, info, &err));
    QCOMPARE(info.width, 96);
    QCOMPARE(info.bitsPerSample, 8);
    QVERIFY(info.isXyb);                                                // lossy
    QImage back;
    QVERIFY(Jxl::Decode(path, back, false, true, &err));
    QCOMPARE(back.size(), src.size());
    QVERIFY2(meanAbsDiff8(src, back) < 2.0, qPrintable(QString::number(meanAbsDiff8(src, back))));
}

void tst_jxl::encodeLosslessIsExact()
{
    REQUIRE_JXL();
    QTemporaryDir dir;
    const QString path = dir.filePath("lossless16.jxl");
    const QImage src = gradient(QImage::Format_RGBX64);
    QString err;
    QVERIFY2(Jxl::Encode(src, path, 50, true, Jxl::Space::sRGB, &err), qPrintable(err));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    Jxl::Info info;
    QVERIFY(Jxl::ReadInfo(f, info, &err));
    QCOMPARE(info.bitsPerSample, 16);
    QVERIFY(!info.isXyb);
    QImage back;
    QVERIFY(Jxl::Decode(path, back, true, true, &err));
    QCOMPARE(back.format(), QImage::Format_RGBX64);
    for (int y = 0; y < src.height(); ++y) {
        const auto *a = reinterpret_cast<const quint16 *>(src.constScanLine(y));
        const auto *b = reinterpret_cast<const quint16 *>(back.constScanLine(y));
        for (int x = 0; x < src.width() * 4; ++x)
            if (x % 4 != 3 && a[x] != b[x])
                QFAIL(qPrintable(QString("pixel %1,%2: %3 vs %4").arg(x / 4).arg(y)
                                     .arg(a[x]).arg(b[x])));
    }
}

void tst_jxl::encodeKeepsAlpha()
{
    REQUIRE_JXL();
    QTemporaryDir dir;
    const QString path = dir.filePath("alpha.jxl");
    QImage src = gradient(QImage::Format_ARGB32);
    src.setPixelColor(10, 10, QColor(200, 100, 50, 64));
    QString err;
    QVERIFY2(Jxl::Encode(src, path, 50, true, Jxl::Space::sRGB, &err), qPrintable(err));
    QImage back;
    QVERIFY(Jxl::Decode(path, back, false, true, &err));
    QVERIFY(back.hasAlphaChannel());
    QCOMPARE(back.pixelColor(10, 10), QColor(200, 100, 50, 64));
    QCOMPARE(back.pixelColor(50, 30).alpha(), 255);
}

void tst_jxl::encodeTagsTheSpace()
{
    REQUIRE_JXL();
    QTemporaryDir dir;
    const QImage src = gradient(QImage::Format_RGB32);
    struct Row { Jxl::Space space; QColorSpace::Primaries prim; bool lossless; };
    const Row rows[] = {
        {Jxl::Space::DisplayP3, QColorSpace::Primaries::DciP3D65, false},
        {Jxl::Space::DisplayP3, QColorSpace::Primaries::DciP3D65, true},
        {Jxl::Space::AdobeRGB,  QColorSpace::Primaries::AdobeRgb, false},
        {Jxl::Space::AdobeRGB,  QColorSpace::Primaries::AdobeRgb, true},
    };
    for (const Row &r : rows) {
        const QString path = dir.filePath(QString("space%1_%2.jxl").arg(int(r.space)).arg(r.lossless));
        QString err;
        QVERIFY2(Jxl::Encode(src, path, 90, r.lossless, r.space, &err), qPrintable(err));
        /* Decode leaves the image untagged (the app color-manages from the metadata's
           profile), so the space is read where the app reads it: Info::icc */
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        Jxl::Info info;
        QVERIFY(Jxl::ReadInfo(f, info, &err));
        const QColorSpace cs = QColorSpace::fromIccProfile(info.icc);
        QVERIFY(cs.isValid());
        QCOMPARE(cs.primaries(), r.prim);
        QImage back;
        QVERIFY(Jxl::Decode(path, back, false, true, &err));
        /* the pixels are the space's values, not converted to sRGB */
        QVERIFY2(meanAbsDiff8(src, back) < 2.0,
                 qPrintable(QString::number(meanAbsDiff8(src, back))));
    }
}

void tst_jxl::encodeBadPathLeavesNoFile()
{
    REQUIRE_JXL();
    QString err;
    QVERIFY(!Jxl::Encode(gradient(QImage::Format_RGB32), "/nonexistent-dir/x.jxl", 90, false,
                         Jxl::Space::sRGB, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!Jxl::Encode(QImage(), QDir::temp().filePath("never.jxl"), 90, false,
                         Jxl::Space::sRGB, &err));
}

void tst_jxl::encodeQuality100IsStillLossy()
{
    /* Lossless is its own switch: quality 100 without it is the best LOSSY file
       (distance 0 from JxlEncoderDistanceFromQuality must not be refused) */
    REQUIRE_JXL();
    QTemporaryDir dir;
    const QString path = dir.filePath("q100.jxl");
    const QImage src = gradient(QImage::Format_RGB32);
    QString err;
    QVERIFY2(Jxl::Encode(src, path, 100, false, Jxl::Space::sRGB, &err), qPrintable(err));
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    Jxl::Info info;
    QVERIFY(Jxl::ReadInfo(f, info, &err));
    QVERIFY(info.isXyb);
    QImage back;
    QVERIFY(Jxl::Decode(path, back, false, true, &err));
    QVERIFY(meanAbsDiff8(src, back) < 1.0);
}

/* The HDR merge's JPEG XL (Jxl::EncodeLinearHalf): scene-linear half floats, values
   above 1 and below 0 kept bit for bit, the codestream orientation, linear Rec.2020
   read back as scene-linear, the Exif box ahead of the image data (libjxl puts the
   codestream's header in a jxlp before it) and untouched; an ordinary lossless 8-bit
   file is not scene-linear. */
void tst_jxl::linearHalfRoundTrip()
{
    REQUIRE_JXL();
    QTemporaryDir dir;
    const QString path = dir.filePath("merge-HDR.jxl");
    const int w = 301, h = 197;
    std::vector<float> rgb(size_t(w) * h * 3);
    for (size_t i = 0; i < rgb.size(); ++i)
        rgb[i] = float(std::exp2(-14.0 + 19.0 * double(i % 7919) / 7919.0))
                 * (i % 101 == 0 ? -0.01f : 1.0f);
    QByteArray tiff("II*\0\x08\0\0\0\0\0\0\0\0\0", 14);   // an empty IFD 0
    QString err;
    QVERIFY2(Jxl::EncodeLinearHalf(path, rgb.data(), w, h, 2.0f, Jxl::Primaries::Rec2020,
                                   6, 2, tiff, &err), qPrintable(err));
    QVERIFY(!QFileInfo::exists(path + ".part"));

    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    Jxl::Info info;
    QVERIFY2(Jxl::ReadInfo(f, info, &err), qPrintable(err));
    QVERIFY(info.isFloat);
    QVERIFY(info.isLinear);
    QCOMPARE(int(info.primaries), int(Jxl::Primaries::Rec2020));
    QCOMPARE(info.orientation, 6);
    QVERIFY(Jxl::IsSceneLinear(info));
    bool ok = false;
    const QList<JxlBoxes::Box> boxes = JxlBoxes::walk(f, &ok);
    QVERIFY(ok);
    int exifAt = -1, codeAt = -1;
    for (int i = 0; i < boxes.size(); ++i) {
        if (boxes[i].type == "Exif") exifAt = i;
        if (boxes[i].type == "jxlc" || boxes[i].type == "jxlp") codeAt = i;   // the last
    }
    QString order;
    for (const JxlBoxes::Box &b : boxes) order += QString::fromLatin1(b.type) + " ";
    QVERIFY2(exifAt >= 0, qPrintable(order));
    QVERIFY2(codeAt > exifAt, qPrintable(order));
    f.seek(boxes[exifAt].payloadOffset);
    QCOMPARE(f.read(boxes[exifAt].payloadLength), QByteArray(4, '\0') + tiff);
    f.close();

    std::vector<float> back;
    Jxl::Info di;
    QVERIFY2(Jxl::DecodeLinear(path, back, di, &err), qPrintable(err));
    QCOMPARE(di.width, w);                      // stored orientation
    QCOMPARE(back.size(), rgb.size());
    double worst = 0.0;
    for (size_t i = 0; i < rgb.size(); ++i)
        worst = std::max(worst, double(std::abs(back[i] - float(qfloat16(rgb[i] * 2.0f)))));
    QCOMPARE(worst, 0.0);

    /* an 8-bit lossless file is a picture, not scene data */
    const QString plain = dir.filePath("plain.jxl");
    QVERIFY(Jxl::Encode(gradient(QImage::Format_RGB32), plain, 90, true, Jxl::Space::sRGB,
                        &err));
    QFile pf(plain);
    QVERIFY(pf.open(QIODevice::ReadOnly));
    Jxl::Info pi;
    QVERIFY(Jxl::ReadInfo(pf, pi, &err));
    QVERIFY(!Jxl::IsSceneLinear(pi));
    QVERIFY(!Jxl::DecodeLinear(plain, back, pi, &err));
}

QTEST_MAIN(tst_jxl)
#include "tst_jxl.moc"
