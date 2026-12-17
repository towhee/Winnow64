#include "ImageFormats/Dng/dngwriter.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QFloat16>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

namespace DngWriter {

namespace {

/* TIFF field types. */
enum Type : quint16 {
    BYTE = 1, ASCII = 2, SHORT = 3, LONG = 4, RATIONAL = 5, UNDEFINED = 7,
    SRATIONAL = 10, DOUBLE = 12
};

int typeSize(quint16 t)
{
    switch (t) {
    case BYTE: case ASCII: case UNDEFINED: return 1;
    case SHORT: return 2;
    case LONG: return 4;
    case RATIONAL: case SRATIONAL: case DOUBLE: return 8;
    }
    return 1;
}

void put16(QByteArray &b, quint16 v) { char c[2]; qToLittleEndian(v, c); b.append(c, 2); }
void put32(QByteArray &b, quint32 v) { char c[4]; qToLittleEndian(v, c); b.append(c, 4); }

/* One IFD, little-endian, its entries in tag order (std::map). Values over four bytes
   go to the data area that follows the entries. */
struct Ifd {
    struct Entry { quint16 type; quint32 count; QByteArray bytes; };
    std::map<quint16, Entry> e;

    void raw(quint16 tag, quint16 type, quint32 count, const QByteArray &bytes)
    { e[tag] = Entry{type, count, bytes}; }
    void shorts(quint16 tag, std::initializer_list<quint16> v)
    { QByteArray b; for (quint16 x : v) put16(b, x); raw(tag, SHORT, quint32(v.size()), b); }
    void longs(quint16 tag, const std::vector<quint32> &v)
    { QByteArray b; for (quint32 x : v) put32(b, x); raw(tag, LONG, quint32(v.size()), b); }
    void longOne(quint16 tag, quint32 v) { longs(tag, {v}); }
    void bytes(quint16 tag, std::initializer_list<quint8> v)
    {
        QByteArray b;
        for (quint8 x : v) b.append(char(x));
        raw(tag, BYTE, quint32(v.size()), b);
    }
    void ascii(quint16 tag, const QString &s)
    {
        if (s.isEmpty()) return;
        QByteArray b = s.toUtf8();
        b.append('\0');
        raw(tag, ASCII, quint32(b.size()), b);
    }
    /* Unsigned rationals at a fixed precision: denominator 1,000,000 for values under
       4294, else whole. */
    void rationals(quint16 tag, const std::vector<double> &v)
    {
        QByteArray b;
        for (double x : v) {
            x = std::max(0.0, x);
            const quint32 den = x < 4294.0 ? 1000000u : 1u;
            put32(b, quint32(std::llround(x * den)));
            put32(b, den);
        }
        raw(tag, RATIONAL, quint32(v.size()), b);
    }
    void srationals(quint16 tag, const std::vector<double> &v)
    {
        QByteArray b;
        for (double x : v) {
            const qint32 den = 1000000;
            put32(b, quint32(qint32(std::llround(std::clamp(x, -2000.0, 2000.0) * den))));
            put32(b, quint32(den));
        }
        raw(tag, SRATIONAL, quint32(v.size()), b);
    }
    void doubles(quint16 tag, const std::vector<double> &v)
    {
        QByteArray b;
        for (double x : v) {
            quint64 u;
            std::memcpy(&u, &x, 8);
            char c[8];
            qToLittleEndian(u, c);
            b.append(c, 8);
        }
        raw(tag, DOUBLE, quint32(v.size()), b);
    }

    /* Bytes this IFD takes, entries plus data, each data value word-aligned. */
    quint32 size() const
    {
        quint32 n = 2 + 12 * quint32(e.size()) + 4;
        for (const auto &[tag, en] : e)
            if (en.bytes.size() > 4) n += quint32((en.bytes.size() + 1) & ~1);
        return n;
    }
    /* Serialized at file offset `at`, next IFD 0. */
    QByteArray write(quint32 at) const
    {
        QByteArray out, data;
        quint32 dataAt = at + 2 + 12 * quint32(e.size()) + 4;
        put16(out, quint16(e.size()));
        for (const auto &[tag, en] : e) {
            put16(out, tag);
            put16(out, en.type);
            put32(out, en.count);
            if (en.bytes.size() <= 4) {
                QByteArray v = en.bytes;
                v.append(QByteArray(4 - v.size(), '\0'));
                out.append(v);
            }
            else {
                put32(out, dataAt + quint32(data.size()));
                data.append(en.bytes);
                if (data.size() & 1) data.append('\0');
            }
        }
        put32(out, 0);
        out.append(data);
        return out;
    }
};

/* Tags. */
enum : quint16 {
    NewSubfileType = 254, ImageWidth = 256, ImageLength = 257, BitsPerSample = 258,
    Compression = 259, Photometric = 262, ImageDescription = 270, Make = 271, Model = 272,
    StripOffsets = 273, Orientation = 274, SamplesPerPixel = 277, RowsPerStripTag = 278,
    StripByteCounts = 279, PlanarConfig = 284, Software = 305, DateTime = 306,
    Artist = 315, SubIFDs = 330, SampleFormat = 339, Copyright = 33432,
    ExposureTime = 33434, FNumber = 33437, ExifIfd = 34665, Iso = 34855,
    ExifVersion = 36864, DateTimeOriginal = 36867, CreateDate = 36868,
    FocalLength = 37386, LensModel = 42036,
    DNGVersion = 50706, DNGBackwardVersion = 50707, UniqueCameraModel = 50708,
    WhiteLevel = 50717, ColorMatrix1 = 50721, AsShotNeutral = 50728,
    BaselineExposure = 50730, CalibrationIlluminant1 = 50778, PreviewColorSpace = 50970,
    NoiseProfile = 51041
};

QByteArray jpeg(const QImage &img, int quality)
{
    QByteArray b;
    QBuffer buf(&b);
    buf.open(QIODevice::WriteOnly);
    img.convertToFormat(QImage::Format_RGB888).save(&buf, "JPG", quality);
    return b;
}

/* A JPEG preview's IFD: YCbCr JPEG, 8 bits, one strip. */
void previewIfd(Ifd &ifd, const QImage &img, quint32 length)
{
    ifd.longOne(NewSubfileType, 1);
    ifd.longOne(ImageWidth, quint32(img.width()));
    ifd.longOne(ImageLength, quint32(img.height()));
    ifd.shorts(BitsPerSample, {8, 8, 8});
    ifd.shorts(Compression, {7});
    ifd.shorts(Photometric, {6});
    ifd.longOne(StripOffsets, 0);                   // placed below
    ifd.shorts(SamplesPerPixel, {3});
    ifd.longOne(RowsPerStripTag, quint32(img.height()));
    ifd.longOne(StripByteCounts, length);
    ifd.shorts(PlanarConfig, {1});
}

QString exifDate(const QDateTime &t)
{
    return t.isValid() ? t.toString("yyyy:MM:dd HH:mm:ss") : QString();
}

} // namespace

int RowsPerStrip(int width)
{
    const int bytesPerRow = std::max(1, width) * 3 * 2;
    return std::max(1, (1 << 20) / bytesPerRow);
}

bool WriteLinear(const QString &path, const Linear &lin, QString *err,
                 const std::function<void(double)> &progress)
{
    auto fail = [err](const QString &m) { if (err) *err = m; return false; };
    const int W = lin.width, H = lin.height;
    if (W <= 0 || H <= 0 || !lin.rgb) return fail("nothing to write");

    /* The previews. */
    QImage preview = lin.preview;
    QImage thumb = lin.thumbnail;
    if (thumb.isNull() && !preview.isNull())
        thumb = preview.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QByteArray thumbJpg = thumb.isNull() ? QByteArray() : jpeg(thumb, 85);
    const QByteArray previewJpg = preview.isNull() ? QByteArray() : jpeg(preview, 90);

    /* The raw strips' geometry. */
    const int rps = RowsPerStrip(W);
    const int strips = (H + rps - 1) / rps;
    const quint64 rowBytes = quint64(W) * 3 * 2;
    std::vector<quint32> stripLen(static_cast<std::size_t>(strips));
    for (int s = 0; s < strips; ++s)
        stripLen[std::size_t(s)] = quint32(rowBytes * quint64(std::min(rps, H - s * rps)));
    const quint64 rawBytes = rowBytes * quint64(H);
    if (rawBytes + 64 * 1024 * 1024 > 0xFFFFFFFFull)
        return fail("the image is too large for a TIFF file (over 4 GB)");

    /* IFD 0: the thumbnail and the DNG tags. */
    Ifd ifd0;
    if (!thumbJpg.isEmpty()) {
        previewIfd(ifd0, thumb, quint32(thumbJpg.size()));
    }
    else {
        ifd0.longOne(NewSubfileType, 1);
    }
    ifd0.ascii(ImageDescription, lin.description);
    ifd0.ascii(Make, lin.make);
    ifd0.ascii(Model, lin.model);
    ifd0.shorts(Orientation, {quint16(lin.orientation >= 1 && lin.orientation <= 8
                                           ? lin.orientation : 1)});
    ifd0.ascii(Software, lin.software);
    ifd0.ascii(DateTime, exifDate(QDateTime::currentDateTime()));
    ifd0.ascii(Artist, lin.artist);
    ifd0.longs(SubIFDs, {0, 0});                    // placed below
    ifd0.ascii(Copyright, lin.copyright);
    ifd0.longOne(ExifIfd, 0);                       // placed below
    ifd0.bytes(DNGVersion, {1, 4, 0, 0});
    ifd0.bytes(DNGBackwardVersion, {1, 4, 0, 0});   // floating-point samples: 1.4
    ifd0.ascii(UniqueCameraModel, lin.uniqueCameraModel.isEmpty()
                                      ? (lin.make + " " + lin.model).trimmed()
                                      : lin.uniqueCameraModel);
    {
        std::vector<double> m;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m.push_back(double(lin.xyzToCam[i][j]));
        ifd0.srationals(ColorMatrix1, m);
    }
    ifd0.rationals(AsShotNeutral, {double(lin.asShotNeutral[0]),
                                   double(lin.asShotNeutral[1]),
                                   double(lin.asShotNeutral[2])});
    ifd0.srationals(BaselineExposure, {double(lin.baselineExposure)});
    ifd0.shorts(CalibrationIlluminant1, {21});      // D65

    /* SubIFD 1: the Linear Raw image. */
    Ifd rawIfd;
    rawIfd.longOne(NewSubfileType, 0);
    rawIfd.longOne(ImageWidth, quint32(W));
    rawIfd.longOne(ImageLength, quint32(H));
    rawIfd.shorts(BitsPerSample, {16, 16, 16});
    rawIfd.shorts(Compression, {1});
    rawIfd.shorts(Photometric, {34892});
    rawIfd.longs(StripOffsets, std::vector<quint32>(std::size_t(strips), 0));
    rawIfd.shorts(SamplesPerPixel, {3});
    rawIfd.longOne(RowsPerStripTag, quint32(rps));
    rawIfd.longs(StripByteCounts, stripLen);
    rawIfd.shorts(PlanarConfig, {1});
    rawIfd.shorts(SampleFormat, {3, 3, 3});
    rawIfd.longs(WhiteLevel, {1, 1, 1});
    if (lin.hasNoiseProfile && lin.noiseProfile[0] > 0.0)
        rawIfd.doubles(NoiseProfile, {lin.noiseProfile[0], lin.noiseProfile[1]});

    /* SubIFD 2: the full-size preview. */
    Ifd prevIfd;
    if (!previewJpg.isEmpty()) {
        previewIfd(prevIfd, preview, quint32(previewJpg.size()));
        prevIfd.longOne(PreviewColorSpace, 2);      // sRGB
    }
    else {
        ifd0.longs(SubIFDs, {0});
    }

    /* Exif. */
    Ifd exif;
    if (lin.exposureTime > 0) exif.rationals(ExposureTime, {lin.exposureTime});
    if (lin.fNumber > 0) exif.rationals(FNumber, {lin.fNumber});
    if (lin.iso > 0) exif.shorts(Iso, {quint16(std::min(lin.iso, 65535))});
    exif.raw(ExifVersion, UNDEFINED, 4, QByteArray("0231"));
    exif.ascii(DateTimeOriginal, exifDate(lin.created));
    exif.ascii(CreateDate, exifDate(lin.created));
    if (lin.focalLength > 0) exif.rationals(FocalLength, {lin.focalLength});
    exif.ascii(LensModel, lin.lens);

    /* Layout: header, IFD 0, raw IFD, preview IFD, Exif IFD, thumbnail, preview, raw. */
    const bool hasPreview = !previewJpg.isEmpty();
    const quint32 at0 = 8;
    const quint32 atRaw = at0 + ifd0.size();
    const quint32 atPrev = atRaw + rawIfd.size();
    const quint32 atExif = atPrev + (hasPreview ? prevIfd.size() : 0);
    quint32 at = atExif + exif.size();
    const quint32 atThumb = at;
    at += quint32(thumbJpg.size());
    at += at & 1;
    const quint32 atPrevJpg = at;
    at += quint32(previewJpg.size());
    at += at & 1;
    const quint32 atStrips = at;

    if (!thumbJpg.isEmpty()) ifd0.longOne(StripOffsets, atThumb);
    if (hasPreview) {
        ifd0.longs(SubIFDs, {atRaw, atPrev});
        prevIfd.longOne(StripOffsets, atPrevJpg);
    }
    else ifd0.longs(SubIFDs, {atRaw});
    ifd0.longOne(ExifIfd, atExif);
    {
        std::vector<quint32> offs(static_cast<std::size_t>(strips));
        quint32 o = atStrips;
        for (int s = 0; s < strips; ++s) {
            offs[std::size_t(s)] = o;
            o += stripLen[std::size_t(s)];
        }
        rawIfd.longs(StripOffsets, offs);
    }

    QByteArray head;
    head.append("II", 2);
    put16(head, 42);
    put32(head, at0);
    head.append(ifd0.write(at0));
    head.append(rawIfd.write(atRaw));
    if (hasPreview) head.append(prevIfd.write(atPrev));
    head.append(exif.write(atExif));
    head.append(thumbJpg);
    if (head.size() & 1) head.append('\0');
    head.append(previewJpg);
    if (head.size() & 1) head.append('\0');
    if (quint32(head.size()) != atStrips) return fail("internal layout error");

    /* Written beside the final name and renamed at the end. */
    const QString part = path + ".part";
    QFile::remove(part);
    QFile f(part);
    if (!f.open(QIODevice::WriteOnly))
        return fail("cannot write " + QFileInfo(part).absolutePath() + ": " + f.errorString());
    auto abandon = [&](const QString &m) {
        f.close();
        QFile::remove(part);
        return fail(m);
    };
    if (f.write(head) != head.size()) return abandon("write failed: " + f.errorString());

    /* The strips, converted to half floats a strip at a time (qFloatToFloat16 is
       vectorized) and to little-endian; never a whole half-float copy of the image. */
    std::vector<qfloat16> half(std::size_t(rps) * W * 3);
    for (int s = 0; s < strips; ++s) {
        const int y0 = s * rps, rowsHere = std::min(rps, H - y0);
        const std::size_t count = std::size_t(rowsHere) * W * 3;
        qFloatToFloat16(half.data(), lin.rgb + std::size_t(y0) * W * 3, qsizetype(count));
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
        for (std::size_t i = 0; i < count; ++i) {
            quint16 u;
            std::memcpy(&u, &half[i], 2);
            u = qToLittleEndian(u);
            std::memcpy(&half[i], &u, 2);
        }
#endif
        const qint64 n = qint64(count * 2);
        if (f.write(reinterpret_cast<const char *>(half.data()), n) != n)
            return abandon("write failed: " + f.errorString());
        if (progress) progress(double(s + 1) / strips);
    }
    if (!f.flush()) return abandon("write failed: " + f.errorString());
    f.close();

    QFile::remove(path);
    if (!QFile::rename(part, path)) {
        QFile::remove(part);
        return fail("cannot rename the written file to " + QFileInfo(path).fileName());
    }
    return true;
}

} // namespace DngWriter
