#ifndef CLIPBOARDIMAGE_H
#define CLIPBOARDIMAGE_H

#include <QImage>
#include <QPoint>
#include <QString>

/*
    PICTURES ON THE CLIPBOARD, whole: transparency, depth and color profile.

    QClipboard::image() is not enough for a pixel layer. On the Mac it goes through a
    conversion that drops the profile, and what arrives decides whether a pasted
    selection keeps its soft edge. Per platform:

      macOS    the pasteboard's PNG or TIFF, through ImageIO (Mac::clipboardImage).
               Photoshop puts a premultiplied TIFF there, 8 bits a channel, tagged,
               its feathered edge intact (measured 2026-12-23).
      Windows  the registered "PNG" format, then whatever Qt reads (CF_DIBV5, CF_DIB).
               CF_DIB has no transparency, and applications differ in what they offer.
      Linux    image/png, then image/tiff, then whatever Qt reads.

    The result is straight (not premultiplied) RGBA, 8 or 16 bits, with its color space.
*/
namespace ClipboardImage {

/* Is there a picture to paste? Looks at the formats only. False for copied FILES, which
   offer a picture of their icon and are pasted as files. */
bool Available();

/* The picture, or a null image with *err for the user. GUI thread. */
QImage Read(QString *err = nullptr);

/* Any pixel not fully opaque? */
bool HasTransparency(const QImage &image);

/* Without its fully transparent margins; offset gets the corner that was cut to. Null
   when nothing is visible at all. */
QImage Trimmed(const QImage &image, QPoint *offset = nullptr);

} // namespace ClipboardImage

#endif // CLIPBOARDIMAGE_H
