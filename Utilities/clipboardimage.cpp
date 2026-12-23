#include "Utilities/clipboardimage.h"
#include <QBuffer>
#include <QClipboard>
#include <QGuiApplication>
#include <QImageReader>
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

} // namespace

bool ClipboardImage::Available()
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    return mime && !mime->hasUrls() && mime->hasImage();
}

QImage ClipboardImage::Read(QString *err)
{
    QImage image;
#ifdef Q_OS_MAC
    image = Mac::clipboardImage();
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
    }
#endif
    if (image.isNull()) image = QGuiApplication::clipboard()->image();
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
