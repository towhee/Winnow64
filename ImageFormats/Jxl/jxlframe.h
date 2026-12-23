#ifndef JXLFRAME_H
#define JXLFRAME_H

#include <QByteArray>
#include <QImage>
#include <QString>
#include <vector>

/*
    A WHOLE OPAQUE PICTURE AS LOSSLESS 12-BIT JPEG XL, IN MEMORY: how a baked layer is
    stored ("JXL " in Develop/Layers/layerassets.h). Nothing here reads or writes a file.

    12 BITS, because a baked picture is adjusted further, and 8 would band under a strong
    edit. 16 would hold noise: measured 2026-12-23 on a 24 MP raw, 125 MB as the 16-bit
    PNG that pasted layers use (3.6 s to write) against 73 MB and 0.05 s this way.

    THE ENCODING is part of the format and is checked on reading: three channels, Rec.2020
    primaries, D65, the sRGB curve (OutputTransform::Space::Layer).

    Compiled whole only with WINNOW_HAVE_JXL; without it Available() is false and both
    calls fail. Threads: any; the work is spread over the global pool.
*/
namespace JxlFrame {

constexpr int kBits = 12;
constexpr int kTop = (1 << kBits) - 1;

bool Available();

/* image is 16 bits a channel (RGBX64 or RGBA64, its alpha ignored), already in the
   encoding above. An empty array with *err on failure. */
QByteArray Encode(const QImage &image, QString *err = nullptr);

/* The samples as stored, 0..kTop, interleaved RGB. */
bool Decode(const QByteArray &bytes, std::vector<quint16> &rgb, int &w, int &h,
            QString *err = nullptr);

} // namespace JxlFrame

#endif // JXLFRAME_H
