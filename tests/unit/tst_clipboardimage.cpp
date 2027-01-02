/*
    ClipboardImage: what Copy Cutout puts on the clipboard has to come off it as the same
    picture -- 16 bits, soft edge, color profile -- in each format it is offered in.

    THE USER'S CLIPBOARD IS NEVER TOUCHED. The tests run on Qt's offscreen platform, whose
    clipboard is the process's own; on the Mac, where ClipboardImage goes to the pasteboard
    itself, the four functions it calls for that are replaced by the ones below.
*/
#include <QtTest>
#include <QBuffer>
#include <QClipboard>
#include <QColorSpace>
#include <QGuiApplication>
#include <QImageReader>
#include <QMimeData>
#include "Utilities/clipboardimage.h"

namespace {
QImage Decoded(const QByteArray &bytes, const char *format)
{
    QBuffer buf;
    buf.setData(bytes);
    buf.open(QIODevice::ReadOnly);
    return QImageReader(&buf, format).read();
}
} // namespace

#ifdef Q_OS_MAC
#include "Utilities/mac.h"
static QByteArray boardPng, boardTiff, boardNote;
QImage Mac::clipboardImage(const QString &) { return Decoded(boardPng, "png"); }
QByteArray Mac::clipboardData(const QString &, const QString &) { return boardNote; }
bool Mac::setClipboardImage(const QByteArray &png, const QByteArray &tiff, const QString &,
                            const QByteArray &note, const QString &)
{
    boardNote = note;
    boardPng = png;
    boardTiff = tiff;
    return true;
}
void Mac::discardClipboard(const QString &) {}
#endif

class TstClipboardImage : public QObject
{
    Q_OBJECT

    /* A saturated ramp in Rec.2020 with a soft edge, under a clear margin. */
    static QImage picture()
    {
        QImage img(90, 60, QImage::Format_RGBA64);
        img.fill(Qt::transparent);
        for (int y = 9; y < 50; ++y) {
            quint16 *p = reinterpret_cast<quint16 *>(img.scanLine(y)) + 7 * 4;
            for (int x = 7; x < 80; ++x, p += 4) {
                p[0] = quint16(700 * x + 13);
                p[1] = quint16(1200 * y + 7);
                p[2] = quint16(65535 - 750 * x);
                p[3] = quint16(qMin(65535, 9000 * qMin(x - 6, y - 8)));
            }
        }
        img.setColorSpace(QColorSpace(QColorSpace::Primaries::Bt2020,
                                      QColorSpace::TransferFunction::SRgb));
        return img;
    }

    /* The worst difference of 65535, color weighed by its coverage: a premultiplied
       format has fewer bits for the color of a faint pixel, and it shows as little. */
    static int worst(const QImage &a, const QImage &b)
    {
        if (a.size() != b.size()) return 99999;
        const QImage x = a.convertToFormat(QImage::Format_RGBA64_Premultiplied);
        const QImage y = b.convertToFormat(QImage::Format_RGBA64_Premultiplied);
        int w = 0;
        for (int r = 0; r < x.height(); ++r) {
            const quint16 *p = reinterpret_cast<const quint16 *>(x.constScanLine(r));
            const quint16 *q = reinterpret_cast<const quint16 *>(y.constScanLine(r));
            for (int i = 0; i < x.width() * 4; ++i) w = qMax(w, std::abs(int(p[i]) - q[i]));
        }
        return w;
    }

private slots:
    void everyFormatKeepsThePicture();
    void whatIsWrittenIsRead();
    void aCutoutSaysWhereItIsFrom();
    void trimmingSaysWhereItCut();
    void nothingIsNotWritten();
};

void TstClipboardImage::everyFormatKeepsThePicture()
{
    const QImage img = picture();
    const ClipboardImage::Encoded e = ClipboardImage::Encode(img);
    QVERIFY(e.isValid());

    const QImage png = Decoded(e.png, "png");
    QCOMPARE(png.depth(), 64);
    QVERIFY(png.hasAlphaChannel());
    QCOMPARE(worst(png, img), 0);
    QCOMPARE(png.colorSpace().primaries(), QColorSpace::Primaries::Bt2020);
#ifndef Q_OS_WIN
    const QImage tiff = Decoded(e.tiff, "tiff");
    QCOMPARE(tiff.depth(), 64);
    QVERIFY(tiff.hasAlphaChannel());
    QVERIFY2(worst(tiff, img) <= 2, qPrintable(QString::number(worst(tiff, img))));
    QCOMPARE(tiff.colorSpace().primaries(), QColorSpace::Primaries::Bt2020);
#endif
#ifndef Q_OS_MAC
    QCOMPARE(e.plain.size(), img.size());
    QCOMPARE(e.plain.depth(), 32);
    QVERIFY(e.plain.hasAlphaChannel());
#endif
}

void TstClipboardImage::whatIsWrittenIsRead()
{
    const QImage img = picture();
    QVERIFY(ClipboardImage::Write(ClipboardImage::Encode(img)));
    QString err;
    const QImage back = ClipboardImage::Read(&err);
    QVERIFY2(err.isEmpty(), qPrintable(err));
    QCOMPARE(back.format(), QImage::Format_RGBA64);
    QCOMPARE(worst(back, img), 0);
    QCOMPARE(back.colorSpace().primaries(), QColorSpace::Primaries::Bt2020);
    QVERIFY(ClipboardImage::HasTransparency(back));
#ifdef Q_OS_MAC
    QVERIFY(!boardTiff.isEmpty());          // Photoshop's own format there
#else
    QVERIFY(ClipboardImage::Available());   // to be pasted back into Winnow
    QVERIFY(QGuiApplication::clipboard()->mimeData()->hasImage());
#endif
}

void TstClipboardImage::aCutoutSaysWhereItIsFrom()
{
    ClipboardImage::Encoded e = ClipboardImage::Encode(picture());
    e.origin = {QString::fromUtf8("Größe \"1\""), "0037.arw"};
    QVERIFY(ClipboardImage::Write(e));
    ClipboardImage::Origin from;
    QVERIFY(!ClipboardImage::Read(nullptr, &from).isNull());
    QCOMPARE(from.mask, e.origin.mask);
    QCOMPARE(from.file, e.origin.file);

    /* The next picture has none, and does not keep that one's. */
    QVERIFY(ClipboardImage::Write(ClipboardImage::Encode(picture())));
    QVERIFY(!ClipboardImage::Read(nullptr, &from).isNull());
    QVERIFY(from.isEmpty());
}

void TstClipboardImage::trimmingSaysWhereItCut()
{
    const QImage img = picture();
    QPoint at;
    const QImage cut = ClipboardImage::Trimmed(img, &at);
    QCOMPARE(at, QPoint(7, 9));
    QCOMPARE(cut.size(), QSize(73, 41));
    QCOMPARE(cut.pixelColor(0, 0), img.pixelColor(at));
    QImage clear(20, 10, QImage::Format_RGBA64);
    clear.fill(Qt::transparent);
    QVERIFY(ClipboardImage::Trimmed(clear, &at).isNull());
}

void TstClipboardImage::nothingIsNotWritten()
{
    const ClipboardImage::Encoded e = ClipboardImage::Encode(QImage());
    QVERIFY(!e.isValid());
    QVERIFY(!ClipboardImage::Write(e));
}

QTEST_MAIN(TstClipboardImage)
#include "tst_clipboardimage.moc"
