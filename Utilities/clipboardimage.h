#ifndef CLIPBOARDIMAGE_H
#define CLIPBOARDIMAGE_H

#include <QByteArray>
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

    WRITING puts the same formats there: a PNG and, but on Windows, a TIFF, both with the
    depth, transparency and profile of the picture. Windows and Linux also get it as 8-bit
    sRGB through Qt (CF_DIBV5 and CF_DIB on Windows), for the applications that read
    nothing else. Which of them Photoshop takes on each platform is not measured yet.

    A CUTOUT ALSO SAYS WHERE IT IS FROM (Origin), in a format of Winnow's own beside the
    picture. It is on the clipboard and not remembered here, so it cannot outlive the
    picture: whatever is copied next, in any application, replaces both. The file's name
    only, never its folder.
*/
namespace ClipboardImage {

/* Is there a picture to paste? Looks at the formats only. False for copied FILES, which
   offer a picture of their icon and are pasted as files. */
bool Available();

/* What a cutout was copied from. Empty for a picture from another application. */
struct Origin {
    QString mask;               // what kind of mask: "Subject", "Brush"
    QString file;               // the photo's file name
    bool isEmpty() const { return mask.isEmpty() && file.isEmpty(); }
};

/* The picture, or a null image with *err for the user. GUI thread. */
QImage Read(QString *err = nullptr, Origin *origin = nullptr);

/* Any pixel not fully opaque? */
bool HasTransparency(const QImage &image);

/* Without its fully transparent margins; offset gets the corner that was cut to. Null
   when nothing is visible at all. */
QImage Trimmed(const QImage &image, QPoint *offset = nullptr);

/* A picture encoded for the clipboard. Any thread: it takes seconds for a large one. */
struct Encoded {
    QByteArray png, tiff;
    QImage plain;               // 8-bit sRGB; not made on the Mac
    Origin origin;              // the caller's to fill in
    bool isValid() const { return !png.isEmpty(); }
};
Encoded Encode(const QImage &image);

/* Replace what is on the clipboard. GUI thread. */
bool Write(const Encoded &e);

/* For a scripted check, on the Mac: Read and Write use a pasteboard of this name and
   leave the user's alone. An empty name goes back to it and discards the other. */
void UseTestBoard(const QString &name);

} // namespace ClipboardImage

#endif // CLIPBOARDIMAGE_H
