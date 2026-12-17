#include "ImageFormats/Dng/dngwriter.h"
#include "ImageFormats/Dng/dngjxl.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFloat16>
#include <QtEndian>

#include <opencv2/core.hpp>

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
    /* Serialized at file offset `at`, pointing on to the IFD at `next` (0: none). */
    QByteArray write(quint32 at, quint32 next = 0) const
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
        put32(out, next);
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
    FocalLength = 37386, LensModel = 42036, JpegOffset = 513, JpegLength = 514,
    DNGVersion = 50706, DNGBackwardVersion = 50707, UniqueCameraModel = 50708,
    WhiteLevel = 50717, ColorMatrix1 = 50721, AsShotNeutral = 50728,
    BaselineExposure = 50730, CalibrationIlluminant1 = 50778, PreviewColorSpace = 50970,
    NoiseProfile = 51041, TileWidth = 322, TileLength = 323, TileOffsets = 324,
    TileByteCounts = 325, XMLPacket = 700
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
void previewIfd(Ifd &ifd, QSize size, quint32 offset, quint32 length)
{
    ifd.longOne(NewSubfileType, 1);
    ifd.longOne(ImageWidth, quint32(size.width()));
    ifd.longOne(ImageLength, quint32(size.height()));
    ifd.shorts(BitsPerSample, {8, 8, 8});
    ifd.shorts(Compression, {7});
    ifd.shorts(Photometric, {6});
    ifd.longOne(StripOffsets, offset);
    ifd.shorts(SamplesPerPixel, {3});
    ifd.longOne(RowsPerStripTag, quint32(size.height()));
    ifd.longOne(StripByteCounts, length);
    ifd.shorts(PlanarConfig, {1});
}

QString exifDate(const QDateTime &t)
{
    return t.isValid() ? t.toString("yyyy:MM:dd HH:mm:ss") : QString();
}

/* The Exif IFD: the reference frame's exposure, lens and capture time. */
Ifd exifIfd(const Linear &lin)
{
    Ifd exif;
    if (lin.exposureTime > 0) exif.rationals(ExposureTime, {lin.exposureTime});
    if (lin.fNumber > 0) exif.rationals(FNumber, {lin.fNumber});
    if (lin.iso > 0) exif.shorts(Iso, {quint16(std::min(lin.iso, 65535))});
    exif.raw(ExifVersion, UNDEFINED, 4, QByteArray("0231"));
    exif.ascii(DateTimeOriginal, exifDate(lin.created));
    exif.ascii(CreateDate, exifDate(lin.created));
    if (lin.focalLength > 0) exif.rationals(FocalLength, {lin.focalLength});
    exif.ascii(LensModel, lin.lens);
    return exif;
}

/* IFD 0's description of the file: camera, orientation, software, people. */
void describe(Ifd &ifd, const Linear &lin)
{
    ifd.ascii(ImageDescription, lin.description);
    ifd.ascii(Make, lin.make);
    ifd.ascii(Model, lin.model);
    ifd.shorts(Orientation, {quint16(lin.orientation >= 1 && lin.orientation <= 8
                                          ? lin.orientation : 1)});
    ifd.ascii(Software, lin.software);
    ifd.ascii(DateTime, exifDate(QDateTime::currentDateTime()));
    ifd.ascii(Artist, lin.artist);
    ifd.ascii(Copyright, lin.copyright);
}

/* Where everything landed: what the header's offsets say. */
struct Layout {
    bool tiled = false;
    int segW = 0, segH = 0;                 // tile size, or width x rows per strip
    std::vector<quint32> offs, lens;        // the image's tiles or strips
    quint32 thumbAt = 0, thumbLen = 0;
    quint32 previewAt = 0, previewLen = 0;
    QSize thumb, preview;
    int maskRows = 0;                       // rows per mask strip; 0 = no mask
    std::vector<quint32> maskOffs, maskLens;
};

/* The TIFF header and every IFD for lin laid out as l says. Its size depends only on
   which IFDs and tags there are, never on the offsets' values. */
QByteArray header(const Linear &lin, const Layout &l)
{
    const int W = lin.width, H = lin.height;
    const bool hasThumb = l.thumbLen > 0, hasPreview = l.previewLen > 0;
    const bool hasMask = l.maskRows > 0;

    /* IFD 0: the thumbnail and the DNG tags. */
    Ifd ifd0;
    if (hasThumb) previewIfd(ifd0, l.thumb, l.thumbAt, l.thumbLen);
    else ifd0.longOne(NewSubfileType, 1);
    describe(ifd0, lin);
    /* JPEG XL tiles are DNG 1.7; uncompressed float samples 1.4. */
    if (l.tiled) {
        ifd0.bytes(DNGVersion, {1, 7, 0, 0});
        ifd0.bytes(DNGBackwardVersion, {1, 7, 0, 0});
    }
    else {
        ifd0.bytes(DNGVersion, {1, 4, 0, 0});
        ifd0.bytes(DNGBackwardVersion, {1, 4, 0, 0});
    }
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
    if (!lin.xmp.isEmpty()) ifd0.raw(XMLPacket, BYTE, quint32(lin.xmp.size()), lin.xmp);

    /* SubIFD 1: the Linear Raw image. */
    Ifd rawIfd;
    rawIfd.longOne(NewSubfileType, 0);
    rawIfd.longOne(ImageWidth, quint32(W));
    rawIfd.longOne(ImageLength, quint32(H));
    rawIfd.shorts(BitsPerSample, {16, 16, 16});
    rawIfd.shorts(Compression, {quint16(l.tiled ? 52546 : 1)});
    rawIfd.shorts(Photometric, {34892});
    rawIfd.shorts(SamplesPerPixel, {3});
    rawIfd.shorts(PlanarConfig, {1});
    if (l.tiled) {
        rawIfd.longOne(TileWidth, quint32(l.segW));
        rawIfd.longOne(TileLength, quint32(l.segH));
        rawIfd.longs(TileOffsets, l.offs);
        rawIfd.longs(TileByteCounts, l.lens);
    }
    else {
        rawIfd.longs(StripOffsets, l.offs);
        rawIfd.longOne(RowsPerStripTag, quint32(l.segH));
        rawIfd.longs(StripByteCounts, l.lens);
    }
    rawIfd.shorts(SampleFormat, {3, 3, 3});
    rawIfd.longs(WhiteLevel, {1, 1, 1});
    if (lin.hasNoiseProfile && lin.noiseProfile[0] > 0.0)
        rawIfd.doubles(NoiseProfile, {lin.noiseProfile[0], lin.noiseProfile[1]});

    /* SubIFD 2: the transparency mask (DNG 1.4), Deflate strips. */
    Ifd maskIfd;
    if (hasMask) {
        maskIfd.longOne(NewSubfileType, 4);
        maskIfd.longOne(ImageWidth, quint32(W));
        maskIfd.longOne(ImageLength, quint32(H));
        maskIfd.shorts(BitsPerSample, {8});
        maskIfd.shorts(Compression, {8});
        maskIfd.shorts(Photometric, {4});
        maskIfd.shorts(SamplesPerPixel, {1});
        maskIfd.shorts(PlanarConfig, {1});
        maskIfd.longs(StripOffsets, l.maskOffs);
        maskIfd.longOne(RowsPerStripTag, quint32(l.maskRows));
        maskIfd.longs(StripByteCounts, l.maskLens);
    }

    /* SubIFD 3: the full-size preview. */
    Ifd prevIfd;
    if (hasPreview) {
        previewIfd(prevIfd, l.preview, l.previewAt, l.previewLen);
        prevIfd.longOne(PreviewColorSpace, 2);      // sRGB
    }

    Ifd exif = exifIfd(lin);

    /* The pointers' COUNTS are fixed before their values are, so the sizes below are
       final whatever the values. */
    const int subs = 1 + (hasMask ? 1 : 0) + (hasPreview ? 1 : 0);
    ifd0.longs(SubIFDs, std::vector<quint32>(std::size_t(subs), 0));
    ifd0.longOne(ExifIfd, 0);
    const quint32 at0 = 8;
    const quint32 atRaw = at0 + ifd0.size();
    const quint32 atMask = atRaw + rawIfd.size();
    const quint32 atPrev = atMask + (hasMask ? maskIfd.size() : 0);
    const quint32 atExif = atPrev + (hasPreview ? prevIfd.size() : 0);
    std::vector<quint32> sub{atRaw};
    if (hasMask) sub.push_back(atMask);
    if (hasPreview) sub.push_back(atPrev);
    ifd0.longs(SubIFDs, sub);
    ifd0.longOne(ExifIfd, atExif);

    QByteArray out;
    out.append("II", 2);
    put16(out, 42);
    put32(out, at0);
    out.append(ifd0.write(at0));
    out.append(rawIfd.write(atRaw));
    if (hasMask) out.append(maskIfd.write(atMask));
    if (hasPreview) out.append(prevIfd.write(atPrev));
    out.append(exif.write(atExif));
    return out;
}

/* lin's rows [y0, y0 + rows) x columns [x0, x0 + cols) times lin.scale as halves, into
   a tw x th tile (edges replicated past the image) or, tw = cols, a strip. */
void halves(const Linear &lin, int x0, int y0, int cols, int rows, int tw, int th,
            std::vector<float> &f, std::vector<qfloat16> &h)
{
    h.resize(std::size_t(tw) * th * 3);
    const int W = lin.width;
    if (lin.half) {
        for (int y = 0; y < th; ++y) {
            const uint16_t *src = lin.half + (std::size_t(y0 + std::min(y, rows - 1)) * W
                                              + x0) * 3;
            qfloat16 *dst = h.data() + std::size_t(y) * tw * 3;
            if (tw == cols) std::memcpy(dst, src, std::size_t(cols) * 6);
            else
                for (int x = 0; x < tw; ++x)
                    std::memcpy(dst + x * 3, src + std::size_t(std::min(x, cols - 1)) * 3, 6);
        }
        return;
    }
    f.resize(h.size());
    for (int y = 0; y < th; ++y) {
        const float *src = lin.rgb + (std::size_t(y0 + std::min(y, rows - 1)) * W + x0) * 3;
        float *dst = f.data() + std::size_t(y) * tw * 3;
        for (int x = 0; x < tw; ++x) {
            const float *p = src + std::size_t(std::min(x, cols - 1)) * 3;
            dst[x * 3 + 0] = p[0] * lin.scale;
            dst[x * 3 + 1] = p[1] * lin.scale;
            dst[x * 3 + 2] = p[2] * lin.scale;
        }
    }
    /* Native order: JPEG XL takes it so, and the strips are byte-swapped by the caller
       on a big-endian machine. */
    qFloatToFloat16(h.data(), f.data(), qsizetype(f.size()));   // vectorized
}

} // namespace

int RowsPerStrip(int width)
{
    const int bytesPerRow = std::max(1, width) * 3 * 2;
    return std::max(1, (1 << 20) / bytesPerRow);
}

Previews EncodePreviews(const QImage &preview, const QImage &thumbnail)
{
    Previews p;
    if (preview.isNull()) return p;
    const QImage thumb = thumbnail.isNull()
        ? preview.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : thumbnail;
    p.previewJpg = jpeg(preview, 90);
    p.previewSize = preview.size();
    p.thumbJpg = jpeg(thumb, 85);
    p.thumbSize = thumb.size();
    return p;
}

bool CanCompress() { return DngJxl::Available(); }

QByteArray ExifTiff(const Linear &lin, const QByteArray &thumbJpg, QSize thumbSize)
{
    /* IFD 0 (the description) -> Exif IFD; IFD 0's next -> IFD 1, the thumbnail. */
    Ifd ifd0;
    describe(ifd0, lin);
    ifd0.longOne(ExifIfd, 0);
    const Ifd exif = exifIfd(lin);
    Ifd ifd1;
    const bool thumb = !thumbJpg.isEmpty();
    if (thumb) {
        ifd1.longOne(ImageWidth, quint32(thumbSize.width()));
        ifd1.longOne(ImageLength, quint32(thumbSize.height()));
        ifd1.shorts(Compression, {6});              // old-style JPEG: an Exif thumbnail
        ifd1.longOne(JpegOffset, 0);
        ifd1.longOne(JpegLength, quint32(thumbJpg.size()));
    }
    const quint32 at0 = 8;
    const quint32 atExif = at0 + ifd0.size();
    const quint32 at1 = atExif + exif.size();
    const quint32 atJpg = at1 + (thumb ? ifd1.size() : 0);
    ifd0.longOne(ExifIfd, atExif);
    if (thumb) ifd1.longOne(JpegOffset, atJpg);

    QByteArray out;
    out.append("II", 2);
    put16(out, 42);
    put32(out, at0);
    out.append(ifd0.write(at0, thumb ? at1 : 0));
    out.append(exif.write(atExif));
    if (thumb) {
        out.append(ifd1.write(at1));
        out.append(thumbJpg);
    }
    return out;
}

bool WriteLinear(const QString &path, const Linear &lin, QString *err,
                 const std::function<void(double)> &progress, WriteStats *stats)
{
    auto fail = [err](const QString &m) { if (err) *err = m; return false; };
    const int W = lin.width, H = lin.height;
    if (W <= 0 || H <= 0 || (!lin.rgb && !lin.half)) return fail("nothing to write");
    QElapsedTimer t;
    t.start();

    Layout l;
    l.tiled = lin.compress && CanCompress();
    if (l.tiled) {
        l.segW = l.segH = kTile;
        const std::size_t n = std::size_t((W + kTile - 1) / kTile) * ((H + kTile - 1) / kTile);
        l.offs.assign(n, 0);
        l.lens.assign(n, 0);
    }
    else {
        l.segW = W;
        l.segH = RowsPerStrip(W);
        const std::size_t n = std::size_t((H + l.segH - 1) / l.segH);
        l.offs.assign(n, 0);
        l.lens.assign(n, 0);
    }
    if (lin.mask) {
        l.maskRows = std::max(1, (1 << 20) / W);
        const std::size_t n = std::size_t((H + l.maskRows - 1) / l.maskRows);
        l.maskOffs.assign(n, 0);
        l.maskLens.assign(n, 0);
    }
    if (quint64(W) * H * 6 + 256ull * 1024 * 1024 > 0xFFFFFFFFull)
        return fail("the image is too large for a TIFF file (over 4 GB)");

    /* The header's room: its size with both previews, which is the most it can be. The
       header itself is written last, once every offset is known. */
    qint64 reserve = 0;
    {
        Layout most = l;
        most.thumbLen = most.previewLen = 1;
        most.thumb = most.preview = QSize(1, 1);
        reserve = (qint64(header(lin, most).size()) + 15) & ~qint64(15);
    }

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
    if (f.write(QByteArray(int(reserve), '\0')) != reserve)
        return abandon("write failed: " + f.errorString());
    auto put = [&](const char *data, qint64 n, std::size_t seg) -> bool {
        if (f.pos() > qint64(0xFFFFFFFFll)) return false;
        l.offs[seg] = quint32(f.pos());
        l.lens[seg] = quint32(n);
        if (f.write(data, n) != n) return false;
        if (n & 1) f.write("\0", 1);                 // word-aligned
        return true;
    };

    if (l.tiled) {
        /* JPEG XL tiles, lossless, a band of tile rows encoded in parallel and written in
           order: never the whole compressed image in memory at once. */
        const int across = (W + kTile - 1) / kTile, down = (H + kTile - 1) / kTile;
        constexpr int kBand = 4;                     // tile rows a batch
        for (int r0 = 0; r0 < down; r0 += kBand) {
            const int r1 = std::min(down, r0 + kBand);
            const int count = (r1 - r0) * across;
            std::vector<std::vector<uint8_t>> enc(static_cast<std::size_t>(count));
            std::vector<QString> errs(static_cast<std::size_t>(count));
            cv::parallel_for_(cv::Range(0, count), [&](const cv::Range &rg) {
                std::vector<float> fbuf;
                std::vector<qfloat16> hbuf;
                for (int i = rg.start; i < rg.end; ++i) {
                    const int tx = i % across, ty = r0 + i / across;
                    const int x0 = tx * kTile, y0 = ty * kTile;
                    halves(lin, x0, y0, std::min(kTile, W - x0), std::min(kTile, H - y0),
                           kTile, kTile, fbuf, hbuf);
                    DngJxl::EncodeHalfLossless(reinterpret_cast<const uint16_t *>(hbuf.data()),
                                               kTile, kTile, kJxlEffort,
                                               enc[std::size_t(i)], &errs[std::size_t(i)]);
                }
            });
            for (int i = 0; i < count; ++i) {
                if (enc[std::size_t(i)].empty())
                    return abandon("JPEG XL encode failed: " + errs[std::size_t(i)]);
                const std::size_t seg = std::size_t(r0) * across + std::size_t(i);
                if (!put(reinterpret_cast<const char *>(enc[std::size_t(i)].data()),
                         qint64(enc[std::size_t(i)].size()), seg))
                    return abandon("write failed: " + f.errorString());
            }
            if (progress) progress(double(r1) / down);
        }
    }
    else {
        /* Uncompressed strips, converted a strip at a time. */
        const int rps = l.segH, strips = int(l.offs.size());
        std::vector<float> fbuf;
        std::vector<qfloat16> hbuf;
        for (int s = 0; s < strips; ++s) {
            const int y0 = s * rps, rows = std::min(rps, H - y0);
            halves(lin, 0, y0, W, rows, W, rows, fbuf, hbuf);
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
            for (qfloat16 &v : hbuf) {
                quint16 u;
                std::memcpy(&u, &v, 2);
                u = qToLittleEndian(u);
                std::memcpy(&v, &u, 2);
            }
#endif
            if (!put(reinterpret_cast<const char *>(hbuf.data()), qint64(hbuf.size()) * 2,
                     std::size_t(s)))
                return abandon("write failed: " + f.errorString());
            if (progress) progress(double(s + 1) / strips);
        }
    }
    const double imageMs = t.nsecsElapsed() / 1e6;

    /* The transparency mask: Deflate strips of ~1 MB of bytes, mostly runs. */
    if (lin.mask) {
        const int strips = int(l.maskOffs.size());
        std::vector<QByteArray> enc(static_cast<std::size_t>(strips));
        cv::parallel_for_(cv::Range(0, strips), [&](const cv::Range &rg) {
            for (int s = rg.start; s < rg.end; ++s) {
                const int y0 = s * l.maskRows, rows = std::min(l.maskRows, H - y0);
                /* qCompress is a 4-byte length, then a zlib stream: TIFF's Deflate. */
                const QByteArray z = qCompress(
                    reinterpret_cast<const uchar *>(lin.mask + std::size_t(y0) * W),
                    qsizetype(rows) * W, 6);
                if (z.size() > 4) enc[std::size_t(s)] = z.mid(4);
            }
        });
        for (int s = 0; s < strips; ++s) {
            const QByteArray &b = enc[std::size_t(s)];
            if (b.isEmpty()) return abandon("the transparency mask could not be compressed");
            if (f.pos() > qint64(0xFFFFFFFFll)) return abandon("the file passed 4 GB");
            l.maskOffs[std::size_t(s)] = quint32(f.pos());
            l.maskLens[std::size_t(s)] = quint32(b.size());
            if (f.write(b) != b.size()) return abandon("write failed: " + f.errorString());
            if (f.pos() & 1) f.write("\0", 1);
        }
    }

    /* The previews, which the caller may still be rendering on another thread. */
    QElapsedTimer wait;
    wait.start();
    const Previews pv = lin.previews ? lin.previews()
                                     : EncodePreviews(lin.preview, lin.thumbnail);
    const double waitMs = wait.nsecsElapsed() / 1e6;
    if (!pv.thumbJpg.isEmpty()) {
        l.thumbAt = quint32(f.pos());
        l.thumbLen = quint32(pv.thumbJpg.size());
        l.thumb = pv.thumbSize;
        if (f.write(pv.thumbJpg) != pv.thumbJpg.size())
            return abandon("write failed: " + f.errorString());
        if (f.pos() & 1) f.write("\0", 1);
    }
    if (!pv.previewJpg.isEmpty()) {
        l.previewAt = quint32(f.pos());
        l.previewLen = quint32(pv.previewJpg.size());
        l.preview = pv.previewSize;
        if (f.write(pv.previewJpg) != pv.previewJpg.size())
            return abandon("write failed: " + f.errorString());
    }
    if (f.pos() > qint64(0xFFFFFFFFll)) return abandon("the file passed 4 GB");

    const QByteArray head = header(lin, l);
    if (head.size() > reserve) return abandon("internal layout error");
    if (!f.seek(0) || f.write(head) != head.size())
        return abandon("write failed: " + f.errorString());
    const qint64 bytes = f.size();
    if (!f.flush()) return abandon("write failed: " + f.errorString());
    f.close();

    QFile::remove(path);
    if (!QFile::rename(part, path)) {
        QFile::remove(part);
        return fail("cannot rename the written file to " + QFileInfo(path).fileName());
    }
    if (stats) {
        stats->bytes = bytes;
        stats->compressed = l.tiled;
        stats->imageMs = imageMs;
        stats->previewWaitMs = waitMs;
    }
    return true;
}

} // namespace DngWriter
