#include "Utilities/clipboardimage.h"
#include <QBuffer>
#include <QClipboard>
#include <QColorSpace>
#include <QGuiApplication>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#ifdef Q_OS_MAC
#include "Utilities/mac.h"
#endif

namespace {

#ifndef Q_OS_MAC
/* The encoded formats worth reading ahead of Qt's own conversion, best first. */
QStringList EncodedFormats()
{
#ifdef Q_OS_WIN
    return {"application/x-qt-windows-mime;value=\"PNG\"", "image/png"};
#else
    return {"image/png", "image/tiff"};
#endif
}
#endif

QString testBoard;                  // UseTestBoard; empty = the user's clipboard

/* ClipboardImage::Origin's own format: a pasteboard type on the Mac, a MIME type on the
   others (which Qt registers by that name on Windows). */
#ifdef Q_OS_MAC
const QString kOriginFormat = QStringLiteral("com.winnow.cutout");
#else
const QString kOriginFormat = QStringLiteral("application/x-winnow-cutout");
#endif

QByteArray ToBytes(const ClipboardImage::Origin &origin)
{
    if (origin.isEmpty()) return QByteArray();
    return QJsonDocument(QJsonObject{{"mask", origin.mask}, {"file", origin.file}})
        .toJson(QJsonDocument::Compact);
}

ClipboardImage::Origin FromBytes(const QByteArray &bytes)
{
    const QJsonObject o = QJsonDocument::fromJson(bytes).object();
    return {o.value("mask").toString(), o.value("file").toString()};
}

QByteArray EncodedAs(const char *format, const QImage &image, int compression)
{
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    QImageWriter w(&buf, format);
    if (compression >= 0) w.setCompression(compression);
    else                  w.setQuality(85);         // PNG: zlib level 1, quick
    return w.write(image) ? bytes : QByteArray();
}

} // namespace

bool ClipboardImage::Available()
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    return mime && !mime->hasUrls() && mime->hasImage();
}

QImage ClipboardImage::Read(QString *err, Origin *origin)
{
    if (origin) *origin = Origin();
    QImage image;
#ifdef Q_OS_MAC
    image = Mac::clipboardImage(testBoard);
    if (origin) *origin = FromBytes(Mac::clipboardData(kOriginFormat, testBoard));
#else
    if (const QMimeData *mime = QGuiApplication::clipboard()->mimeData()) {
        for (const QString &format : EncodedFormats()) {
            QByteArray bytes = mime->data(format);
            if (bytes.isEmpty()) continue;
            QBuffer buf(&bytes);
            buf.open(QIODevice::ReadOnly);
            QImageReader reader(&buf);
            reader.setAllocationLimit(0);
            image = reader.read();
            if (!image.isNull()) break;
        }
        if (origin) *origin = FromBytes(mime->data(kOriginFormat));
    }
#endif
    if (image.isNull() && testBoard.isEmpty())
        image = QGuiApplication::clipboard()->image();
    if (image.isNull()) {
        if (err) *err = QObject::tr("There is no picture on the clipboard that Winnow "
                                    "can read.");
        return image;
    }
    const bool deep = image.depth() > 32 || image.format() == QImage::Format_Grayscale16;
    return image.convertToFormat(deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
}

bool ClipboardImage::HasTransparency(const QImage &image)
{
    if (!image.hasAlphaChannel()) return false;
    const QImage a = image.convertToFormat(QImage::Format_Alpha8);
    for (int y = 0; y < a.height(); ++y) {
        const uchar *p = a.constScanLine(y);
        for (int x = 0; x < a.width(); ++x)
            if (p[x] != 255) return true;
    }
    return false;
}

QImage ClipboardImage::Trimmed(const QImage &image, QPoint *offset)
{
    if (offset) *offset = QPoint();
    if (image.isNull() || !image.hasAlphaChannel()) return image;
    /* 16-bit alpha is read as 16 bits: a value under 1/255 is still something. */
    const bool deep = image.depth() > 32;
    const QImage src = image.convertToFormat(deep ? QImage::Format_RGBA64
                                                  : QImage::Format_RGBA8888);
    int x0 = src.width(), y0 = src.height(), x1 = -1, y1 = -1;
    for (int y = 0; y < src.height(); ++y) {
        const uchar *p8 = src.constScanLine(y);
        const quint16 *p16 = reinterpret_cast<const quint16 *>(p8);
        for (int x = 0; x < src.width(); ++x) {
            if (deep ? p16[x * 4 + 3] == 0 : p8[x * 4 + 3] == 0) continue;
            x0 = qMin(x0, x);
            x1 = qMax(x1, x);
            y0 = qMin(y0, y);
            y1 = y;
        }
    }
    if (x1 < 0) return QImage();
    if (offset) *offset = QPoint(x0, y0);
    return image.copy(QRect(QPoint(x0, y0), QPoint(x1, y1)));
}

ClipboardImage::Encoded ClipboardImage::Encode(const QImage &image)
{
    Encoded e;
    if (image.isNull()) return e;
    QImage img = image;
    if (!img.colorSpace().isValid()) img.setColorSpace(QColorSpace(QColorSpace::SRgb));
    e.png = EncodedAs("png", img, -1);
#ifndef Q_OS_WIN
    /* Premultiplied and uncompressed, as Photoshop's own is. */
    const bool deep = img.depth() > 32;
    e.tiff = EncodedAs("tiff", img.convertToFormat(
                           deep ? QImage::Format_RGBA64_Premultiplied
                                : QImage::Format_RGBA8888_Premultiplied), 0);
#endif
#ifndef Q_OS_MAC
    e.plain = img.convertedToColorSpace(QColorSpace(QColorSpace::SRgb))
                  .convertToFormat(QImage::Format_ARGB32);
#endif
    return e;
}

bool ClipboardImage::Write(const Encoded &e)
{
    if (!e.isValid()) return false;
#ifdef Q_OS_MAC
    return Mac::setClipboardImage(e.png, e.tiff, kOriginFormat, ToBytes(e.origin),
                                  testBoard);
#else
    QMimeData *mime = new QMimeData;
    if (!e.plain.isNull()) mime->setImageData(e.plain);
#ifdef Q_OS_WIN
    mime->setData("application/x-qt-windows-mime;value=\"PNG\"", e.png);
#else
    mime->setData("image/png", e.png);
    if (!e.tiff.isEmpty()) mime->setData("image/tiff", e.tiff);
#endif
    if (!e.origin.isEmpty()) mime->setData(kOriginFormat, ToBytes(e.origin));
    QGuiApplication::clipboard()->setMimeData(mime);        // which owns it now
    return true;
#endif
}

void ClipboardImage::UseTestBoard(const QString &name)
{
#ifdef Q_OS_MAC
    if (name.isEmpty() && !testBoard.isEmpty()) Mac::discardClipboard(testBoard);
#endif
    testBoard = name;
}
