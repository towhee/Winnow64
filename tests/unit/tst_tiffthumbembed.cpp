#include <QtTest>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include "ImageFormats/Tiff/tiffthumbembed.h"
#include "ImageFormats/Raw/tiffwalk.h"

/*
    Giving a TIFF without a thumbnail one of its own (ImageFormats/Tiff/tiffthumbembed.h),
    what "Permit image file modification" does to every .tif the user browses to.

    THE PROPERTY UNDER TEST IS WHAT DOES NOT CHANGE, as in tst_xmpembed: every byte that
    was in the file is still there, except the four of the chain's last next-IFD offset,
    and a file the writer declines is not touched at all. Then that the thumbnail reads
    back as Winnow reads one, that a second embed never adds a second, and that a
    thumbnail of the wrong shape (another image's, the 2026-12 bug) is refused.

    The TIFFs are built by hand in both byte orders, at the level of individual offsets.
*/

using TiffThumbEmbed::Result;

namespace {

constexpr int kMaxIcon = 256;

QByteArray p16(quint16 v, bool big)
{
    QByteArray b(2, '\0');
    b[big ? 0 : 1] = char(v >> 8);
    b[big ? 1 : 0] = char(v & 0xFF);
    return b;
}

QByteArray p32(quint32 v, bool big)
{
    QByteArray b(4, '\0');
    for (int i = 0; i < 4; ++i) b[big ? 3 - i : i] = char((v >> (8 * i)) & 0xFF);
    return b;
}

quint32 g32(const QByteArray &b, qsizetype i, bool big)
{
    quint32 v = 0;
    for (int k = 0; k < 4; ++k) {
        const quint32 byte = uchar(b[i + (big ? k : 3 - k)]);
        v = (v << 8) | byte;
    }
    return v;
}

struct Entry { quint16 tag, type; quint32 count, value; };

QByteArray ifdBytes(QList<Entry> entries, quint32 next, bool big)
{
    std::sort(entries.begin(), entries.end(),
              [](const Entry &a, const Entry &b) { return a.tag < b.tag; });
    QByteArray b = p16(quint16(entries.size()), big);
    for (const Entry &e : entries) {
        b += p16(e.tag, big) + p16(e.type, big) + p32(e.count, big);
        if (e.type == 3 && e.count == 1) b += p16(quint16(e.value), big) + QByteArray(2, 0);
        else b += p32(e.value, big);
    }
    return b + p32(next, big);
}

/*  An 8-bit RGB TIFF, w x h, one strip. Optionally a second, reduced IFD of rw x rh
    chained after IFD0, and/or a Photoshop IRB in IFD0 holding a JPEG thumbnail. */
struct Spec {
    bool big = false;
    int w = 600, h = 400;
    int rw = 0, rh = 0;         // reduced IFD, none when 0
    bool irbThumb = false;
    bool oddTail = false;       // one stray byte at the end, so the file length is odd
    bool loop = false;          // IFD0's next-IFD offset points back at IFD0
};

QByteArray makeTiff(const Spec &s)
{
    const bool big = s.big;
    QByteArray f = big ? QByteArray("MM\0*", 4) : QByteArray("II*\0", 4);
    f += p32(8, big);

    QByteArray irb;
    if (s.irbThumb) {
        QByteArray data(28, '\0');                  // the 1036 header Photoshop writes
        data += QByteArray("\xFF\xD8\xFF\xD9", 4);  // a JPEG, as far as the walk cares
        irb = QByteArray("8BIM") + p16(1036, true) + QByteArray(2, '\0')
              + p32(quint32(data.size()), true) + data;
    }

    const int n0 = 9 + (s.irbThumb ? 1 : 0);
    const quint32 ifd0 = 8;
    const quint32 bps = ifd0 + 2 + n0 * 12 + 4;
    const quint32 irbAt = bps + 6;
    const quint32 pix = irbAt + quint32(irb.size());
    const quint32 pixBytes = quint32(s.w * s.h * 3);
    quint32 ifd1 = pix + pixBytes;
    if (ifd1 & 1) ++ifd1;
    const quint32 rPix = ifd1 + 2 + 8 * 12 + 4;
    const quint32 rBytes = quint32(s.rw * s.rh * 3);

    QList<Entry> e0 = {
        {256, 4, 1, quint32(s.w)}, {257, 4, 1, quint32(s.h)}, {258, 3, 3, bps},
        {259, 3, 1, 1}, {262, 3, 1, 2}, {273, 4, 1, pix}, {277, 3, 1, 3},
        {278, 4, 1, quint32(s.h)}, {279, 4, 1, pixBytes}};
    if (s.irbThumb) e0 << Entry{34377, 7, quint32(irb.size()), irbAt};
    const quint32 next0 = s.loop ? ifd0 : (s.rw ? ifd1 : 0);
    f += ifdBytes(e0, next0, big);
    f += p16(8, big) + p16(8, big) + p16(8, big);
    f += irb;
    for (quint32 i = 0; i < pixBytes; ++i) f += char((i * 7) & 0xFF);
    if (s.rw) {
        if (f.size() & 1) f += '\0';
        QList<Entry> e1 = {
            {254, 4, 1, 1}, {256, 3, 1, quint32(s.rw)}, {257, 3, 1, quint32(s.rh)},
            {259, 3, 1, 1}, {262, 3, 1, 2}, {273, 4, 1, rPix}, {277, 3, 1, 3},
            {279, 4, 1, rBytes}};
        f += ifdBytes(e1, 0, big);
        f += QByteArray(int(rBytes), '\x55');
    }
    if (s.oddTail && !(f.size() & 1)) f += '\x7F';
    return f;
}

QImage thumbFor(int w, int h)
{
    const QSize sz = QSize(w, h).scaled(kMaxIcon, kMaxIcon, Qt::KeepAspectRatio);
    QImage im(sz, QImage::Format_RGB32);
    for (int y = 0; y < im.height(); ++y)
        for (int x = 0; x < im.width(); ++x)
            im.setPixel(x, y, qRgb(x % 256, (y * 3) % 256, (x + y) % 256));
    return im;
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QByteArray();
    return f.readAll();
}

bool writeAll(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

/* The chain's IFD offsets, in order, via TiffWalk (what the RAW decoders use). */
QList<quint32> chain(const QString &path)
{
    QList<quint32> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return out;
    TiffWalk::Reader r;
    if (!r.init(&f)) return out;
    quint32 off = r.firstIfd();
    while (off && out.size() < 16) {
        out << off;
        TiffWalk::Ifd tags;
        QList<quint32> subs;
        quint32 next = 0;
        if (!r.readIfd(off, tags, subs, next)) break;
        off = next;
    }
    return out;
}

}  // namespace

class TstTiffThumbEmbed : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir;
    QString path(const QString &name) { return dir.filePath(name); }

private slots:
    void embedsAndKeepsEveryByte_data();
    void embedsAndKeepsEveryByte();
    void secondEmbedAddsNothing();
    void oddLengthFileIsPaddedToAWord();
    void appendsAfterTheLastIfdOfAChain();
    void declines_data();
    void declines();
    void sizeRuleMatchesTheReader();
};

void TstTiffThumbEmbed::embedsAndKeepsEveryByte_data()
{
    QTest::addColumn<bool>("big");
    QTest::addColumn<int>("w");
    QTest::addColumn<int>("h");
    QTest::newRow("II landscape") << false << 600 << 400;
    QTest::newRow("MM landscape") << true << 600 << 400;
    QTest::newRow("II portrait") << false << 300 << 500;
    QTest::newRow("MM portrait") << true << 300 << 500;
}

void TstTiffThumbEmbed::embedsAndKeepsEveryByte()
{
    QFETCH(bool, big);
    QFETCH(int, w);
    QFETCH(int, h);
    Spec s;
    s.big = big;
    s.w = w;
    s.h = h;
    const QString p = path(QString("plain_%1_%2.tif").arg(big).arg(w));
    const QByteArray before = makeTiff(s);
    QVERIFY(writeAll(p, before));

    TiffThumbEmbed::Layout L;
    QString reason;
    QCOMPARE(TiffThumbEmbed::inspect(p, kMaxIcon, L, reason), Result::Missing);
    QCOMPARE(L.big, big);
    QCOMPARE(int(L.width), w);
    QCOMPARE(int(L.height), h);
    const qint64 nextPos = L.lastNextPos;

    const QImage thumb = thumbFor(w, h);
    QCOMPARE(TiffThumbEmbed::embed(p, thumb, kMaxIcon, reason), Result::Embedded);

    const QByteArray after = readAll(p);
    QVERIFY(after.size() > before.size());
    // every old byte is where it was, but the chain's last next-IFD offset
    for (qsizetype i = 0; i < before.size(); ++i) {
        if (i >= nextPos && i < nextPos + 4) continue;
        if (after[i] != before[i]) QFAIL(qPrintable(QString("byte %1 changed").arg(i)));
    }
    QCOMPARE(g32(before, nextPos, big), quint32(0));
    const quint32 ifd = g32(after, nextPos, big);
    QCOMPARE(qint64(ifd), qint64(before.size()));      // even already: no pad
    QCOMPARE(ifd % 2, quint32(0));

    // it reads back the way Winnow reads a thumbnail
    QCOMPARE(TiffThumbEmbed::inspect(p, kMaxIcon, L, reason), Result::HasThumb);
    QFile f(p);
    QVERIFY(f.open(QIODevice::ReadOnly));
    TiffWalk::Reader r;
    QVERIFY(r.init(&f));
    TiffWalk::Ifd tags;
    QList<quint32> subs;
    quint32 next = 1;
    QVERIFY(r.readIfd(ifd, tags, subs, next));
    QCOMPARE(next, quint32(0));
    QCOMPARE(tags.size(), 15);
    QCOMPARE(r.scalar(tags[254]), quint32(1));
    QCOMPARE(int(r.scalar(tags[256])), thumb.width());
    QCOMPARE(int(r.scalar(tags[257])), thumb.height());
    QCOMPARE(r.u32s(tags[258]), QVector<quint32>({8, 8, 8}));
    QCOMPARE(r.scalar(tags[259]), quint32(1));
    QCOMPARE(r.scalar(tags[262]), quint32(2));
    QCOMPARE(r.scalar(tags[274]), quint32(1));
    QCOMPARE(r.scalar(tags[277]), quint32(3));
    QCOMPARE(r.reals(tags[282]), QVector<double>({120.0}));
    const quint32 strip = r.scalar(tags[273]);
    const quint32 count = r.scalar(tags[279]);
    QCOMPARE(int(count), thumb.width() * thumb.height() * 3);
    QCOMPARE(qint64(strip) + count, qint64(after.size()));
    const QImage rgb = thumb.convertToFormat(QImage::Format_RGB888);
    for (int y = 0; y < rgb.height(); ++y) {
        const QByteArray row(reinterpret_cast<const char *>(rgb.constScanLine(y)),
                             rgb.width() * 3);
        QCOMPARE(after.mid(strip + qsizetype(y) * row.size(), row.size()), row);
    }
}

void TstTiffThumbEmbed::secondEmbedAddsNothing()
{
    const QString p = path("twice.tif");
    QVERIFY(writeAll(p, makeTiff(Spec())));
    QString reason;
    const QImage thumb = thumbFor(600, 400);
    QCOMPARE(TiffThumbEmbed::embed(p, thumb, kMaxIcon, reason), Result::Embedded);
    const QByteArray once = readAll(p);
    QCOMPARE(TiffThumbEmbed::embed(p, thumb, kMaxIcon, reason), Result::HasThumb);
    QCOMPARE(readAll(p), once);
}

void TstTiffThumbEmbed::oddLengthFileIsPaddedToAWord()
{
    Spec s;
    s.oddTail = true;
    const QString p = path("odd.tif");
    const QByteArray before = makeTiff(s);
    QVERIFY(before.size() & 1);
    QVERIFY(writeAll(p, before));
    TiffThumbEmbed::Layout L;
    QString reason;
    QCOMPARE(TiffThumbEmbed::inspect(p, kMaxIcon, L, reason), Result::Missing);
    QCOMPARE(TiffThumbEmbed::embed(p, thumbFor(600, 400), kMaxIcon, reason),
             Result::Embedded);
    const QByteArray after = readAll(p);
    const quint32 ifd = g32(after, L.lastNextPos, false);
    QCOMPARE(qint64(ifd), qint64(before.size()) + 1);
    QCOMPARE(after[before.size()], '\0');
    QCOMPARE(TiffThumbEmbed::inspect(p, kMaxIcon, L, reason), Result::HasThumb);
}

void TstTiffThumbEmbed::appendsAfterTheLastIfdOfAChain()
{
    // a reduced IFD too small to be the thumbnail: the file still needs one
    Spec s;
    s.big = true;
    s.rw = 64;
    s.rh = 43;
    const QString p = path("chain.tif");
    QVERIFY(writeAll(p, makeTiff(s)));
    const QList<quint32> was = chain(p);
    QCOMPARE(was.size(), 2);
    TiffThumbEmbed::Layout L;
    QString reason;
    QCOMPARE(TiffThumbEmbed::inspect(p, kMaxIcon, L, reason), Result::Missing);
    QCOMPARE(TiffThumbEmbed::embed(p, thumbFor(600, 400), kMaxIcon, reason),
             Result::Embedded);
    const QList<quint32> now = chain(p);
    QCOMPARE(now.size(), 3);
    QCOMPARE(now.mid(0, 2), was);
}

void TstTiffThumbEmbed::declines_data()
{
    QTest::addColumn<QByteArray>("file");
    QTest::addColumn<QImage>("thumb");
    QTest::addColumn<int>("expected");

    const QImage good = thumbFor(600, 400);
    Spec s;

    // another image's thumbnail -- the shape gives it away
    QTest::newRow("wrong shape") << makeTiff(s) << thumbFor(400, 600)
                                 << int(Result::Failed);
    QTest::newRow("square thumb") << makeTiff(s) << thumbFor(500, 500)
                                  << int(Result::Failed);
    QTest::newRow("too small") << makeTiff(s) << good.scaled(120, 80)
                               << int(Result::Failed);
    QTest::newRow("null thumb") << makeTiff(s) << QImage() << int(Result::Failed);

    Spec reduced;
    reduced.rw = 256;
    reduced.rh = 171;
    QTest::newRow("has reduced IFD") << makeTiff(reduced) << good
                                     << int(Result::HasThumb);
    Spec irb;
    irb.irbThumb = true;
    QTest::newRow("has IRB thumb") << makeTiff(irb) << good << int(Result::HasThumb);

    Spec loop;
    loop.loop = true;
    QTest::newRow("looping chain") << makeTiff(loop) << good << int(Result::Failed);

    QByteArray bigTiff("II+\0", 4);
    bigTiff += QByteArray("\x08\x00\x00\x00\x00\x00\x00\x00\x10\x00\x00\x00\x00\x00\x00\x00",
                          16);
    QTest::newRow("BigTIFF") << bigTiff << good << int(Result::Unsupported);
    QTest::newRow("not a TIFF") << QByteArray("\xFF\xD8\xFF\xE0 not a tiff at all")
                                << good << int(Result::Failed);
}

void TstTiffThumbEmbed::declines()
{
    QFETCH(QByteArray, file);
    QFETCH(QImage, thumb);
    QFETCH(int, expected);
    const QString p = path(QString("declines_%1.tif").arg(QTest::currentDataTag())
                               .replace(' ', '_'));
    QVERIFY(writeAll(p, file));
    QString reason;
    QCOMPARE(int(TiffThumbEmbed::embed(p, thumb, kMaxIcon, reason)), expected);
    if (expected != int(Result::HasThumb)) QVERIFY(!reason.isEmpty());
    QCOMPARE(readAll(p), file);
}

void TstTiffThumbEmbed::sizeRuleMatchesTheReader()
{
    // Tiff::parseIFDs: a long side from 0.75 to under 1.5 x the icon size
    QVERIFY(!TiffThumbEmbed::isThumbnailSize(191, 100, 256));
    QVERIFY(TiffThumbEmbed::isThumbnailSize(192, 100, 256));
    QVERIFY(TiffThumbEmbed::isThumbnailSize(256, 170, 256));
    QVERIFY(TiffThumbEmbed::isThumbnailSize(170, 256, 256));
    QVERIFY(TiffThumbEmbed::isThumbnailSize(383, 10, 256));
    QVERIFY(!TiffThumbEmbed::isThumbnailSize(384, 10, 256));
}

QTEST_GUILESS_MAIN(TstTiffThumbEmbed)
#include "tst_tiffthumbembed.moc"
