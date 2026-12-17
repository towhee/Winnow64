#include "ImageFormats/Jxl/jxl.h"

#include <QFile>
#include <QFileInfo>
#include <QFloat16>
#include <QFuture>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <QtEndian>
#include <cstring>
#include <atomic>
#include <vector>

#ifdef WINNOW_HAVE_JXL
#include <jxl/decode.h>
#include <jxl/encode.h>
#endif

namespace Jxl {

bool Available()
{
#ifdef WINNOW_HAVE_JXL
    return true;
#else
    return false;
#endif
}

const char *ThumbSourceName(ThumbSource s)
{
    switch (s) {
    case ThumbSource::Preview: return "preview frame";
    case ThumbSource::Other:   return "Exif thumbnail";
    case ThumbSource::DC:      return "1:8 DC image";
    case ThumbSource::Full:    return "full decode";
    default:                   return "none";
    }
}

static bool fail(QString *err, const QString &msg)
{
    if (err) *err = msg;
    return false;
}

#ifdef WINNOW_HAVE_JXL

namespace {

/* Owns the decoder on every return path. */
struct Decoder {
    JxlDecoder *d = JxlDecoderCreate(nullptr);
    ~Decoder() { if (d) JxlDecoderDestroy(d); }
};

/*
    FEEDS THE FILE TO libjxl A PIECE AT A TIME, so a header read or a preview-frame
    thumbnail reads only the front of the file. On JXL_DEC_NEED_MORE_INPUT the decoder
    hands back the bytes it has not consumed; they are kept, the next chunk (doubling, up
    to 4 MB) is appended, and the input is closed at the end of the file.
*/
class Feeder {
public:
    Feeder(JxlDecoder *dec, QFile &file) : dec(dec), file(file) {}
    bool start()
    {
        if (!file.seek(0)) return false;
        return more();
    }
    /* false: the file is exhausted (or unreadable) and the decoder still wants input */
    bool more()
    {
        size_t keep = 0;
        if (inputSet) keep = JxlDecoderReleaseInput(dec);
        inputSet = false;
        if (closed) return false;
        if (keep > size_t(buf.size())) keep = size_t(buf.size());
        buf = buf.right(qsizetype(keep));
        const QByteArray chunk = file.read(chunkSize);
        if (chunkSize < (4 << 20)) chunkSize *= 2;
        if (chunk.isEmpty() && keep == 0) return false;
        buf.append(chunk);
        if (JxlDecoderSetInput(dec, reinterpret_cast<const uint8_t *>(buf.constData()),
                               size_t(buf.size())) != JXL_DEC_SUCCESS)
            return false;
        inputSet = true;
        if (file.atEnd()) {
            JxlDecoderCloseInput(dec);
            closed = true;
        }
        return true;
    }
    ~Feeder() { if (inputSet) JxlDecoderReleaseInput(dec); }

private:
    JxlDecoder *dec;
    QFile &file;
    QByteArray buf;
    qint64 chunkSize = 64 * 1024;
    bool inputSet = false;
    bool closed = false;
};

void fillInfo(const JxlBasicInfo &b, Info &info)
{
    info.width = int(b.xsize);
    info.height = int(b.ysize);
    info.bitsPerSample = int(b.bits_per_sample);
    info.orientation = (b.orientation >= 1 && b.orientation <= 8) ? int(b.orientation) : 1;
    info.colorChannels = int(b.num_color_channels);
    info.hasAlpha = b.alpha_bits > 0;
    info.isXyb = !b.uses_original_profile;
    info.havePreview = b.have_preview;
    info.previewWidth = b.have_preview ? int(b.preview.xsize) : 0;
    info.previewHeight = b.have_preview ? int(b.preview.ysize) : 0;
    info.isAnimated = b.have_animation;
    info.isFloat = b.exponent_bits_per_sample > 0;
}

/* The file's own encoding: linear, and on which primaries (D65 white only). */
void readLinearity(JxlDecoder *dec, Info &info)
{
    info.isLinear = false;
    info.primaries = Primaries::Unknown;
    if (info.colorChannels != 3 || info.isXyb) return;
    JxlColorEncoding ce;
    if (JxlDecoderGetColorAsEncodedProfile(dec, JXL_COLOR_PROFILE_TARGET_ORIGINAL, &ce)
        != JXL_DEC_SUCCESS)
        return;                                 // an ICC profile, not an enum encoding
    if (ce.color_space != JXL_COLOR_SPACE_RGB || ce.white_point != JXL_WHITE_POINT_D65)
        return;
    info.isLinear = ce.transfer_function == JXL_TRANSFER_FUNCTION_LINEAR;
    switch (ce.primaries) {
    case JXL_PRIMARIES_SRGB: info.primaries = Primaries::sRGB; break;
    case JXL_PRIMARIES_P3:   info.primaries = Primaries::P3; break;
    case JXL_PRIMARIES_2100: info.primaries = Primaries::Rec2020; break;
    default: break;
    }
}

/*
    The one color request every decode makes, at JXL_DEC_COLOR_ENCODING (see jxl.h,
    COLOR): an XYB image that would come out linear gets the sRGB curve instead, on the
    same primaries. Then the profile of the pixels as they will be delivered.
*/
void setupColor(JxlDecoder *dec, Info &info)
{
    info.icc.clear();
    if (info.colorChannels != 3) return;        // gray: decoded to RGB, no profile
    if (info.isXyb) {
        JxlColorEncoding ce;
        if (JxlDecoderGetColorAsEncodedProfile(dec, JXL_COLOR_PROFILE_TARGET_DATA, &ce)
                == JXL_DEC_SUCCESS
            && ce.transfer_function == JXL_TRANSFER_FUNCTION_LINEAR) {
            ce.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
            JxlDecoderSetPreferredColorProfile(dec, &ce);   // best effort
        }
    }
    size_t size = 0;
    if (JxlDecoderGetICCProfileSize(dec, JXL_COLOR_PROFILE_TARGET_DATA, &size)
            != JXL_DEC_SUCCESS || size == 0)
        return;
    QByteArray icc(qsizetype(size), 0);
    if (JxlDecoderGetColorAsICCProfile(dec, JXL_COLOR_PROFILE_TARGET_DATA,
                                       reinterpret_cast<uint8_t *>(icc.data()), size)
            == JXL_DEC_SUCCESS)
        info.icc = icc;
}

/*
    libjxl's parallel runner on Winnow's global QThreadPool, instead of shipping
    jxl_threads on every platform: one task per pool thread, each pulling indices off a
    shared counter. libjxl may keep per-thread state, so thread_id is the task number,
    never reused while the call runs. waitForFinished runs a task that has not started
    yet inline, so a call from a pool thread cannot starve.
*/
JxlParallelRetCode poolRunner(void * /*runnerOpaque*/, void *jxlOpaque,
                              JxlParallelRunInit init, JxlParallelRunFunction func,
                              uint32_t start, uint32_t end)
{
    const uint32_t n = end > start ? end - start : 0;
    int threads = qMax(1, QThreadPool::globalInstance()->maxThreadCount());
    if (uint32_t(threads) > n) threads = qMax<int>(1, int(n));
    const JxlParallelRetCode r = init(jxlOpaque, size_t(threads));
    if (r != JXL_PARALLEL_RET_SUCCESS) return r;
    if (threads == 1) {
        for (uint32_t v = start; v < end; ++v) func(jxlOpaque, v, 0);
        return JXL_PARALLEL_RET_SUCCESS;
    }
    std::atomic<uint32_t> next{start};
    QList<QFuture<void>> futures;
    futures.reserve(threads);
    for (int t = 0; t < threads; ++t) {
        futures.append(QtConcurrent::run(QThreadPool::globalInstance(),
                                         [&next, end, func, jxlOpaque, t]() {
            for (uint32_t v = next.fetch_add(1); v < end; v = next.fetch_add(1))
                func(jxlOpaque, v, size_t(t));
        }));
    }
    for (QFuture<void> &f : futures) f.waitForFinished();
    return JXL_PARALLEL_RET_SUCCESS;
}

/*
    A box-filter downsample fed row by row from libjxl's multithreaded image-out
    callback, so a thumbnail of a 60 MP file costs a 256 px buffer rather than a 240 MB
    one. Each decode thread accumulates into its own slice (allocated on that thread's
    first row, so idle threads cost nothing); image() merges them. Every render a
    thumbnail keeps (the DC flush, or the full image) covers each pixel once, and the
    decode stops after it.
*/
struct Downsampler {
    int srcW = 0, srcH = 0, outW = 0, outH = 0;
    std::vector<int> colMap;
    struct Slice {
        std::vector<uint32_t> sum;      // outW * outH * 4
        std::vector<uint32_t> count;    // outW * outH
    };
    std::vector<Slice> slices;
    std::atomic<bool> touched{false};

    void init(int w, int h, int longSide)
    {
        srcW = w; srcH = h;
        const double s = qMin(1.0, double(longSide) / double(qMax(w, h)));
        outW = qMax(1, int(w * s + 0.5));
        outH = qMax(1, int(h * s + 0.5));
        colMap.resize(size_t(w));
        for (int x = 0; x < w; ++x)
            colMap[size_t(x)] = qMin(outW - 1, int(qint64(x) * outW / w));
        slices.clear();
        touched = false;
    }
    static void *initCallback(void *opaque, size_t threads, size_t /*pixelsPerThread*/)
    {
        /* GROWS, NEVER CLEARS: libjxl calls init for each batch of work within one
           render, not once per render, and clearing here blacked out every row
           delivered before the last batch. No run callback is active during init. */
        auto *self = static_cast<Downsampler *>(opaque);
        if (self->slices.size() < threads) self->slices.resize(threads);
        return self;
    }
    /* libjxl 0.12 rejects a null destroy callback, whatever its header says */
    static void destroyCallback(void *) {}
    static void runCallback(void *opaque, size_t tid, size_t x, size_t y, size_t num,
                            const void *pixels)
    {
        auto *self = static_cast<Downsampler *>(opaque);
        if (int(y) >= self->srcH || tid >= self->slices.size()) return;
        Slice &sl = self->slices[tid];
        if (sl.count.empty()) {
            sl.sum.assign(size_t(self->outW) * size_t(self->outH) * 4, 0);
            sl.count.assign(size_t(self->outW) * size_t(self->outH), 0);
        }
        self->touched.store(true, std::memory_order_relaxed);
        const int oy = qMin(self->outH - 1, int(qint64(y) * self->outH / self->srcH));
        const auto *p = static_cast<const uint8_t *>(pixels);
        uint32_t *rowSum = sl.sum.data() + size_t(oy) * size_t(self->outW) * 4;
        uint32_t *rowCnt = sl.count.data() + size_t(oy) * size_t(self->outW);
        const size_t lastX = qMin(x + num, size_t(self->srcW));
        for (size_t sx = x; sx < lastX; ++sx, p += 4) {
            const int ox = self->colMap[sx];
            uint32_t *s = rowSum + size_t(ox) * 4;
            s[0] += p[0]; s[1] += p[1]; s[2] += p[2]; s[3] += p[3];
            ++rowCnt[ox];
        }
    }
    QImage image(bool alpha) const
    {
        QImage img(outW, outH, alpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
        if (img.isNull()) return img;
        const size_t n = size_t(outW) * size_t(outH);
        std::vector<uint32_t> sum(n * 4, 0), count(n, 0);
        for (const Slice &sl : slices) {
            if (sl.count.empty()) continue;
            for (size_t i = 0; i < n * 4; ++i) sum[i] += sl.sum[i];
            for (size_t i = 0; i < n; ++i) count[i] += sl.count[i];
        }
        for (int y = 0; y < outH; ++y) {
            uchar *d = img.scanLine(y);
            for (int x = 0; x < outW; ++x, d += 4) {
                const size_t i = size_t(y) * size_t(outW) + size_t(x);
                const uint32_t c = qMax<uint32_t>(1, count[i]);
                const uint32_t *s = sum.data() + i * 4;
                d[0] = uchar(s[0] / c); d[1] = uchar(s[1] / c);
                d[2] = uchar(s[2] / c); d[3] = alpha ? uchar(s[3] / c) : 255;
            }
        }
        return img;
    }
};

} // namespace

bool ReadInfo(QFile &file, Info &info, QString *err)
{
    info = Info();
    Decoder dec;
    if (!dec.d) return fail(err, "JxlDecoderCreate failed");
    if (JxlDecoderSubscribeEvents(dec.d, JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING)
            != JXL_DEC_SUCCESS)
        return fail(err, "JxlDecoderSubscribeEvents failed");
    JxlDecoderSetKeepOrientation(dec.d, JXL_TRUE);
    Feeder feed(dec.d, file);
    if (!feed.start()) return fail(err, "could not read the file");
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.d);
        if (st == JXL_DEC_BASIC_INFO) {
            JxlBasicInfo b;
            if (JxlDecoderGetBasicInfo(dec.d, &b) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderGetBasicInfo failed");
            fillInfo(b, info);
        }
        else if (st == JXL_DEC_COLOR_ENCODING) {
            readLinearity(dec.d, info);
            setupColor(dec.d, info);
            return info.width > 0 && info.height > 0
                       ? true : fail(err, "the codestream has no size");
        }
        else if (st == JXL_DEC_NEED_MORE_INPUT) {
            if (!feed.more()) return fail(err, "the file ends inside the codestream header");
        }
        else if (st == JXL_DEC_SUCCESS) {
            return fail(err, "no codestream header");
        }
        else {
            return fail(err, "not a readable JPEG XL codestream");
        }
    }
}

bool Decode(const QString &fPath, QImage &image, bool keepDepth, bool threaded,
            QString *err)
{
    image = QImage();
    QFile file(fPath);
    if (!file.open(QIODevice::ReadOnly)) return fail(err, "could not open the file");
    Decoder dec;
    if (!dec.d) return fail(err, "JxlDecoderCreate failed");
    if (JxlDecoderSubscribeEvents(dec.d, JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING
                                         | JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS)
        return fail(err, "JxlDecoderSubscribeEvents failed");
    JxlDecoderSetKeepOrientation(dec.d, JXL_TRUE);
    JxlDecoderSetUnpremultiplyAlpha(dec.d, JXL_TRUE);
    if (threaded && QThreadPool::globalInstance()->maxThreadCount() > 1)
        JxlDecoderSetParallelRunner(dec.d, poolRunner, nullptr);

    Info info;
    JxlPixelFormat fmt { 4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
    Feeder feed(dec.d, file);
    if (!feed.start()) return fail(err, "could not read the file");
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.d);
        if (st == JXL_DEC_BASIC_INFO) {
            JxlBasicInfo b;
            if (JxlDecoderGetBasicInfo(dec.d, &b) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderGetBasicInfo failed");
            fillInfo(b, info);
            if (info.width <= 0 || info.height <= 0)
                return fail(err, "the codestream has no size");
            const bool deep = keepDepth && info.bitsPerSample > 8;
            fmt.data_type = deep ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8;
            const QImage::Format qf =
                deep ? (info.hasAlpha ? QImage::Format_RGBA64 : QImage::Format_RGBX64)
                     : (info.hasAlpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
            image = QImage(info.width, info.height, qf);
            if (image.isNull())
                return fail(err, QString("not enough memory for a %1 x %2 image")
                                     .arg(info.width).arg(info.height));
        }
        else if (st == JXL_DEC_COLOR_ENCODING) {
            setupColor(dec.d, info);
        }
        else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            size_t bytes = 0;
            if (JxlDecoderImageOutBufferSize(dec.d, &fmt, &bytes) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderImageOutBufferSize failed");
            /* rows are exactly width * 4 samples, which is QImage's own stride for
               these formats; anything else would mean the two disagree */
            if (bytes != size_t(image.sizeInBytes()))
                return fail(err, "unexpected output buffer size");
            if (JxlDecoderSetImageOutBuffer(dec.d, &fmt, image.bits(), bytes)
                    != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderSetImageOutBuffer failed");
        }
        else if (st == JXL_DEC_FULL_IMAGE) {
            return true;                        // an animation: its first frame
        }
        else if (st == JXL_DEC_NEED_MORE_INPUT) {
            if (!feed.more()) {
                image = QImage();
                return fail(err, "the file is truncated");
            }
        }
        else if (st == JXL_DEC_SUCCESS) {
            if (image.isNull()) return fail(err, "no image in the codestream");
            return true;
        }
        else {
            image = QImage();
            return fail(err, "JPEG XL decode error");
        }
    }
}

bool IsSceneLinear(const Info &info)
{
    return info.isFloat && !info.isXyb && info.isLinear && info.colorChannels == 3
           && info.primaries != Primaries::Unknown && !info.isAnimated;
}

bool DecodeLinear(const QString &fPath, std::vector<float> &rgb, Info &info, QString *err)
{
    rgb.clear();
    info = Info();
    QFile file(fPath);
    if (!file.open(QIODevice::ReadOnly)) return fail(err, "could not open the file");
    Decoder dec;
    if (!dec.d) return fail(err, "JxlDecoderCreate failed");
    if (JxlDecoderSubscribeEvents(dec.d, JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING
                                         | JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS)
        return fail(err, "JxlDecoderSubscribeEvents failed");
    JxlDecoderSetKeepOrientation(dec.d, JXL_TRUE);
    if (QThreadPool::globalInstance()->maxThreadCount() > 1)
        JxlDecoderSetParallelRunner(dec.d, poolRunner, nullptr);

    /* No preferred profile: a lossless file decodes to its own samples, linear here. */
    const JxlPixelFormat fmt { 3, JXL_TYPE_FLOAT, JXL_NATIVE_ENDIAN, 0 };
    Feeder feed(dec.d, file);
    if (!feed.start()) return fail(err, "could not read the file");
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.d);
        if (st == JXL_DEC_BASIC_INFO) {
            JxlBasicInfo b;
            if (JxlDecoderGetBasicInfo(dec.d, &b) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderGetBasicInfo failed");
            fillInfo(b, info);
            if (info.width <= 0 || info.height <= 0)
                return fail(err, "the codestream has no size");
        }
        else if (st == JXL_DEC_COLOR_ENCODING) {
            readLinearity(dec.d, info);
            if (!IsSceneLinear(info))
                return fail(err, "not a scene-linear (linear floating-point RGB) file");
        }
        else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            size_t bytes = 0;
            if (JxlDecoderImageOutBufferSize(dec.d, &fmt, &bytes) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderImageOutBufferSize failed");
            if (bytes != size_t(info.width) * size_t(info.height) * 3 * sizeof(float))
                return fail(err, "unexpected output buffer size");
            try { rgb.resize(bytes / sizeof(float)); }
            catch (const std::bad_alloc &) {
                return fail(err, QString("not enough memory for a %1 x %2 image")
                                     .arg(info.width).arg(info.height));
            }
            if (JxlDecoderSetImageOutBuffer(dec.d, &fmt, rgb.data(), bytes)
                    != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderSetImageOutBuffer failed");
        }
        else if (st == JXL_DEC_FULL_IMAGE || st == JXL_DEC_SUCCESS) {
            if (rgb.empty()) return fail(err, "no image in the codestream");
            return true;
        }
        else if (st == JXL_DEC_NEED_MORE_INPUT) {
            if (!feed.more()) {
                rgb.clear();
                return fail(err, "the file is truncated");
            }
        }
        else {
            rgb.clear();
            return fail(err, "JPEG XL decode error");
        }
    }
}

bool EncodeLinearHalf(const QString &path, const float *rgb, int w, int h, float scale,
                      Primaries primaries, int orientation, int effort,
                      const QByteArray &exifTiff, QString *err)
{
    if (!rgb || w <= 0 || h <= 0) return fail(err, "no image");
    if (primaries == Primaries::Unknown) return fail(err, "no primaries");

    /* The halves, converted on the pool a band of rows at a time. */
    const size_t n = size_t(w) * size_t(h) * 3;
    std::vector<qfloat16> half;
    try { half.resize(n); }
    catch (const std::bad_alloc &) { return fail(err, "not enough memory"); }
    {
        const int bands = qMax(1, QThreadPool::globalInstance()->maxThreadCount() * 4);
        const size_t per = (size_t(h) + size_t(bands) - 1) / size_t(bands);
        QList<QFuture<void>> futures;
        for (size_t y0 = 0; y0 < size_t(h); y0 += per) {
            const size_t y1 = qMin(size_t(h), y0 + per);
            futures.append(QtConcurrent::run(QThreadPool::globalInstance(),
                                             [&, y0, y1]() {
                std::vector<float> row(size_t(w) * 3);
                for (size_t y = y0; y < y1; ++y) {
                    const float *src = rgb + y * size_t(w) * 3;
                    for (size_t i = 0; i < row.size(); ++i) row[i] = src[i] * scale;
                    qFloatToFloat16(half.data() + y * size_t(w) * 3, row.data(),
                                    qsizetype(row.size()));
                }
            }));
        }
        for (QFuture<void> &f : futures) f.waitForFinished();
    }

    struct Encoder {
        JxlEncoder *e = JxlEncoderCreate(nullptr);
        ~Encoder() { if (e) JxlEncoderDestroy(e); }
    } enc;
    if (!enc.e) return fail(err, "JxlEncoderCreate failed");
    if (QThreadPool::globalInstance()->maxThreadCount() > 1)
        JxlEncoderSetParallelRunner(enc.e, poolRunner, nullptr);
    JxlEncoderUseContainer(enc.e, JXL_TRUE);        // for the Exif box

    JxlBasicInfo bi;
    JxlEncoderInitBasicInfo(&bi);
    bi.xsize = uint32_t(w);
    bi.ysize = uint32_t(h);
    bi.bits_per_sample = 16;
    bi.exponent_bits_per_sample = 5;                // binary16
    bi.num_color_channels = 3;
    bi.uses_original_profile = JXL_TRUE;            // lossless: no XYB
    bi.orientation = JxlOrientation(orientation >= 1 && orientation <= 8 ? orientation : 1);
    if (JxlEncoderSetBasicInfo(enc.e, &bi) != JXL_ENC_SUCCESS)
        return fail(err, "JxlEncoderSetBasicInfo failed");
    JxlColorEncoding ce;
    JxlColorEncodingSetToLinearSRGB(&ce, JXL_FALSE);
    ce.primaries = primaries == Primaries::P3      ? JXL_PRIMARIES_P3
                 : primaries == Primaries::Rec2020 ? JXL_PRIMARIES_2100
                                                   : JXL_PRIMARIES_SRGB;
    if (JxlEncoderSetColorEncoding(enc.e, &ce) != JXL_ENC_SUCCESS)
        return fail(err, "JxlEncoderSetColorEncoding failed");

    if (!exifTiff.isEmpty()) {
        /* The Exif box: a 4-byte offset to the TIFF header (0), then the TIFF. */
        QByteArray box(4, '\0');
        box.append(exifTiff);
        if (JxlEncoderUseBoxes(enc.e) != JXL_ENC_SUCCESS
            || JxlEncoderAddBox(enc.e, "Exif", reinterpret_cast<const uint8_t *>(
                                    box.constData()), size_t(box.size()), JXL_FALSE)
                   != JXL_ENC_SUCCESS)
            return fail(err, "JxlEncoderAddBox (Exif) failed");
        JxlEncoderCloseBoxes(enc.e);
    }

    JxlEncoderFrameSettings *fs = JxlEncoderFrameSettingsCreate(enc.e, nullptr);
    if (!fs || JxlEncoderSetFrameLossless(fs, JXL_TRUE) != JXL_ENC_SUCCESS)
        return fail(err, "JxlEncoderSetFrameLossless failed");
    JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT, qBound(1, effort, 9));
    const JxlPixelFormat pf { 3, JXL_TYPE_FLOAT16, JXL_NATIVE_ENDIAN, 0 };
    if (JxlEncoderAddImageFrame(fs, &pf, half.data(), n * sizeof(qfloat16))
        != JXL_ENC_SUCCESS)
        return fail(err, QString("JxlEncoderAddImageFrame failed (error %1)")
                             .arg(int(JxlEncoderGetError(enc.e))));
    JxlEncoderCloseInput(enc.e);

    const QString part = path + ".part";
    QFile::remove(part);
    QFile file(part);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return fail(err, "could not create " + QFileInfo(part).fileName() + ": " +
                             file.errorString());
    auto abandon = [&](const QString &m) {
        file.close();
        QFile::remove(part);
        return fail(err, m);
    };
    std::vector<uint8_t> chunk(4 << 20);
    for (;;) {
        uint8_t *next = chunk.data();
        size_t avail = chunk.size();
        const JxlEncoderStatus st = JxlEncoderProcessOutput(enc.e, &next, &avail);
        const qint64 got = qint64(next - chunk.data());
        if (got > 0 && file.write(reinterpret_cast<const char *>(chunk.data()), got) != got)
            return abandon("could not write the file: " + file.errorString());
        if (st == JXL_ENC_NEED_MORE_OUTPUT) continue;
        if (st == JXL_ENC_SUCCESS) break;
        return abandon(QString("JPEG XL encode error %1").arg(int(JxlEncoderGetError(enc.e))));
    }
    if (!file.flush()) return abandon("could not write the file: " + file.errorString());
    file.close();
    QFile::remove(path);
    if (!QFile::rename(part, path)) {
        QFile::remove(part);
        return fail(err, "cannot rename the written file to " + QFileInfo(path).fileName());
    }
    return true;
}

bool DecodeThumb(const QString &fPath, int longSide, QImage &image, ThumbSource &source,
                 const std::function<bool()> &tryOther, QString *err)
{
    source = ThumbSource::None;
    if (longSide <= 0) return fail(err, "no thumbnail size");
    QFile file(fPath);
    if (!file.open(QIODevice::ReadOnly)) return fail(err, "could not open the file");
    Decoder dec;
    if (!dec.d) return fail(err, "JxlDecoderCreate failed");
    if (JxlDecoderSubscribeEvents(dec.d, JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING
                                         | JXL_DEC_PREVIEW_IMAGE
                                         | JXL_DEC_FRAME_PROGRESSION
                                         | JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS)
        return fail(err, "JxlDecoderSubscribeEvents failed");
    JxlDecoderSetKeepOrientation(dec.d, JXL_TRUE);
    JxlDecoderSetUnpremultiplyAlpha(dec.d, JXL_TRUE);
    JxlDecoderSetProgressiveDetail(dec.d, kDC);
    if (QThreadPool::globalInstance()->maxThreadCount() > 1)
        JxlDecoderSetParallelRunner(dec.d, poolRunner, nullptr);

    Info info;
    const JxlPixelFormat fmt { 4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
    QImage preview;
    bool otherTried = false;
    Downsampler ds;

    /* the preview was not good enough: the caller's own source, once, before decoding
       any of the main image */
    auto tryOtherOnce = [&]() {
        if (otherTried) return false;
        otherTried = true;
        return tryOther && tryOther();
    };

    Feeder feed(dec.d, file);
    if (!feed.start()) return fail(err, "could not read the file");
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.d);
        if (st == JXL_DEC_BASIC_INFO) {
            JxlBasicInfo b;
            if (JxlDecoderGetBasicInfo(dec.d, &b) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderGetBasicInfo failed");
            fillInfo(b, info);
            if (info.width <= 0 || info.height <= 0)
                return fail(err, "the codestream has no size");
        }
        else if (st == JXL_DEC_COLOR_ENCODING) {
            setupColor(dec.d, info);
        }
        else if (st == JXL_DEC_NEED_PREVIEW_OUT_BUFFER) {
            size_t bytes = 0;
            if (JxlDecoderPreviewOutBufferSize(dec.d, &fmt, &bytes) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderPreviewOutBufferSize failed");
            preview = QImage(info.previewWidth, info.previewHeight,
                             info.hasAlpha ? QImage::Format_RGBA8888
                                           : QImage::Format_RGBX8888);
            if (preview.isNull() || bytes != size_t(preview.sizeInBytes()))
                return fail(err, "unexpected preview buffer size");
            if (JxlDecoderSetPreviewOutBuffer(dec.d, &fmt, preview.bits(), bytes)
                    != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderSetPreviewOutBuffer failed");
        }
        else if (st == JXL_DEC_PREVIEW_IMAGE) {
            /* big enough: as long as the request, or as the image itself */
            const int need = qMin(longSide, qMax(info.width, info.height));
            if (qMax(preview.width(), preview.height()) >= need) {
                image = preview;
                source = ThumbSource::Preview;
                return true;
            }
            preview = QImage();
        }
        else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            if (tryOtherOnce()) {
                source = ThumbSource::Other;
                return true;
            }
            ds.init(info.width, info.height, longSide);
            if (JxlDecoderSetMultithreadedImageOutCallback(
                    dec.d, &fmt, &Downsampler::initCallback, &Downsampler::runCallback,
                    &Downsampler::destroyCallback, &ds) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderSetMultithreadedImageOutCallback failed");
        }
        else if (st == JXL_DEC_FRAME_PROGRESSION) {
            /* 1:8 is enough when an eighth of the long side still covers the thumbnail */
            const size_t ratio = JxlDecoderGetIntendedDownsamplingRatio(dec.d);
            if (ratio > 1 && qMax(info.width, info.height) / int(ratio) >= longSide
                && JxlDecoderFlushImage(dec.d) == JXL_DEC_SUCCESS && ds.touched) {
                image = ds.image(info.hasAlpha);
                source = ThumbSource::DC;
                return !image.isNull() ? true : fail(err, "thumbnail allocation failed");
            }
        }
        else if (st == JXL_DEC_FULL_IMAGE) {
            image = ds.image(info.hasAlpha);
            source = ThumbSource::Full;
            return !image.isNull() ? true : fail(err, "thumbnail allocation failed");
        }
        else if (st == JXL_DEC_NEED_MORE_INPUT) {
            if (!feed.more()) return fail(err, "the file is truncated");
        }
        else if (st == JXL_DEC_SUCCESS) {
            return fail(err, "no image in the codestream");
        }
        else {
            return fail(err, "JPEG XL decode error");
        }
    }
}

bool DecompressBrob(const QByteArray &payload, QByteArray &type, QByteArray &out,
                    QString *err)
{
    type.clear();
    out.clear();
    if (payload.size() < 4) return fail(err, "brob box too short");

    /* libjxl unpacks boxes only as part of a container, so it is handed the smallest
       one: the signature, ftyp, and this brob box. It then waits for a codestream that
       never comes (NEED_MORE_INPUT), by which point the box is fully unpacked. */
    auto be32 = [](quint32 v) {
        QByteArray a(4, 0);
        qToBigEndian(v, reinterpret_cast<uchar *>(a.data()));
        return a;
    };
    QByteArray stream = QByteArray::fromHex("0000000C4A584C200D0A870A");
    stream += be32(20) + "ftyp" + "jxl " + be32(0) + "jxl ";
    stream += be32(quint32(8 + payload.size())) + "brob" + payload;

    Decoder dec;
    if (!dec.d) return fail(err, "JxlDecoderCreate failed");
    if (JxlDecoderSetDecompressBoxes(dec.d, JXL_TRUE) != JXL_DEC_SUCCESS)
        return fail(err, "this libjxl was built without Brotli box decompression");
    if (JxlDecoderSubscribeEvents(dec.d, JXL_DEC_BOX) != JXL_DEC_SUCCESS)
        return fail(err, "JxlDecoderSubscribeEvents failed");
    if (JxlDecoderSetInput(dec.d, reinterpret_cast<const uint8_t *>(stream.constData()),
                           size_t(stream.size())) != JXL_DEC_SUCCESS)
        return fail(err, "JxlDecoderSetInput failed");

    bool inBox = false;
    size_t used = 0;
    /* a payload expanding past 64 MB is not Exif or XMP */
    const size_t cap = 64u << 20;
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.d);
        if (st == JXL_DEC_BOX) {
            if (inBox) break;                   // a second box: the first is complete
            JxlBoxType t;
            if (JxlDecoderGetBoxType(dec.d, t, JXL_TRUE) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderGetBoxType failed");
            /* the signature and ftyp boxes come first */
            if (memcmp(t, "JXL ", 4) == 0 || memcmp(t, "ftyp", 4) == 0) continue;
            type = QByteArray(t, 4);
            out.resize(qMax<qsizetype>(4096, payload.size() * 4));
            if (JxlDecoderSetBoxBuffer(dec.d, reinterpret_cast<uint8_t *>(out.data()),
                                       size_t(out.size())) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderSetBoxBuffer failed");
            inBox = true;
        }
        else if (st == JXL_DEC_BOX_NEED_MORE_OUTPUT) {
            const size_t remaining = JxlDecoderReleaseBoxBuffer(dec.d);
            used = size_t(out.size()) - remaining;
            if (size_t(out.size()) * 2 > cap) return fail(err, "brob box unpacks too large");
            out.resize(out.size() * 2);
            if (JxlDecoderSetBoxBuffer(dec.d, reinterpret_cast<uint8_t *>(out.data()) + used,
                                       size_t(out.size()) - used) != JXL_DEC_SUCCESS)
                return fail(err, "JxlDecoderSetBoxBuffer failed");
        }
        else if (st == JXL_DEC_NEED_MORE_INPUT || st == JXL_DEC_SUCCESS) {
            break;
        }
        else {
            /* a corrupt Brotli stream lands here */
            out.clear();
            return fail(err, "the Brotli data could not be unpacked");
        }
    }
    if (!inBox) return fail(err, "no box found");
    const size_t remaining = JxlDecoderReleaseBoxBuffer(dec.d);
    out.resize(qsizetype(size_t(out.size()) - remaining));
    return true;
}

bool Encode(const QImage &img, const QString &path, int quality, bool lossless,
            Space space, QString *err)
{
    if (img.isNull()) return fail(err, "no image");
    const QImage::Format f = img.format();
    const bool deep = f == QImage::Format_RGBX64 || f == QImage::Format_RGBA64
                      || f == QImage::Format_RGBA64_Premultiplied;
    const bool alpha = img.hasAlphaChannel();
    const int w = img.width(), h = img.height();

    /* The pixels as libjxl takes them: interleaved R G B (A), unpremultiplied. Qt has
       no 3-channel 16-bit format, so 16-bit RGB is repacked. */
    QImage src;
    std::vector<uint16_t> rgb16;
    JxlPixelFormat pf { alpha ? 4u : 3u, deep ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8,
                        JXL_NATIVE_ENDIAN, 0 };
    const void *data = nullptr;
    size_t bytes = 0;
    if (!deep) {
        src = img.convertToFormat(alpha ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
        pf.align = size_t(src.bytesPerLine());
        data = src.constBits();
        bytes = size_t(src.sizeInBytes());
    }
    else if (alpha) {
        src = img.convertToFormat(QImage::Format_RGBA64);
        pf.align = size_t(src.bytesPerLine());
        data = src.constBits();
        bytes = size_t(src.sizeInBytes());
    }
    else {
        src = img.convertToFormat(QImage::Format_RGBX64);
        rgb16.resize(size_t(w) * size_t(h) * 3);
        uint16_t *d = rgb16.data();
        for (int y = 0; y < h; ++y) {
            const auto *s = reinterpret_cast<const uint16_t *>(src.constScanLine(y));
            for (int x = 0; x < w; ++x, s += 4, d += 3) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
        }
        src = QImage();
        data = rgb16.data();
        bytes = rgb16.size() * sizeof(uint16_t);
    }
    if (!data) return fail(err, "could not convert the image");

    struct Encoder {
        JxlEncoder *e = JxlEncoderCreate(nullptr);
        ~Encoder() { if (e) JxlEncoderDestroy(e); }
    } enc;
    if (!enc.e) return fail(err, "JxlEncoderCreate failed");
    if (QThreadPool::globalInstance()->maxThreadCount() > 1)
        JxlEncoderSetParallelRunner(enc.e, poolRunner, nullptr);
    /* a container, not a bare codestream: ExifTool adds the Exif/XMP boxes after */
    JxlEncoderUseContainer(enc.e, JXL_TRUE);

    JxlBasicInfo bi;
    JxlEncoderInitBasicInfo(&bi);
    bi.xsize = uint32_t(w);
    bi.ysize = uint32_t(h);
    bi.bits_per_sample = deep ? 16 : 8;
    bi.num_color_channels = 3;
    bi.uses_original_profile = lossless ? JXL_TRUE : JXL_FALSE;
    if (alpha) {
        bi.alpha_bits = bi.bits_per_sample;
        bi.num_extra_channels = 1;
    }
    if (JxlEncoderSetBasicInfo(enc.e, &bi) != JXL_ENC_SUCCESS)
        return fail(err, "JxlEncoderSetBasicInfo failed");

    JxlColorEncoding ce;
    JxlColorEncodingSetToSRGB(&ce, JXL_FALSE);
    if (space == Space::DisplayP3) {
        ce.primaries = JXL_PRIMARIES_P3;                    // D65, sRGB curve
    }
    else if (space == Space::AdobeRGB) {
        ce.primaries = JXL_PRIMARIES_CUSTOM;
        ce.primaries_red_xy[0] = 0.64;   ce.primaries_red_xy[1] = 0.33;
        ce.primaries_green_xy[0] = 0.21; ce.primaries_green_xy[1] = 0.71;
        ce.primaries_blue_xy[0] = 0.15;  ce.primaries_blue_xy[1] = 0.06;
        ce.transfer_function = JXL_TRANSFER_FUNCTION_GAMMA;
        ce.gamma = 256.0 / 563.0;                           // encoding exponent, 1/2.2
    }
    if (JxlEncoderSetColorEncoding(enc.e, &ce) != JXL_ENC_SUCCESS)
        return fail(err, "JxlEncoderSetColorEncoding failed");

    JxlEncoderFrameSettings *fs = JxlEncoderFrameSettingsCreate(enc.e, nullptr);
    if (!fs) return fail(err, "JxlEncoderFrameSettingsCreate failed");
    if (lossless) JxlEncoderSetFrameLossless(fs, JXL_TRUE);
    else JxlEncoderSetFrameDistance(fs, JxlEncoderDistanceFromQuality(float(qBound(1, quality, 100))));
    if (JxlEncoderAddImageFrame(fs, &pf, data, bytes) != JXL_ENC_SUCCESS)
        return fail(err, QString("JxlEncoderAddImageFrame failed (error %1)")
                             .arg(int(JxlEncoderGetError(enc.e))));
    JxlEncoderCloseInput(enc.e);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return fail(err, "could not create the file: " + file.errorString());
    std::vector<uint8_t> chunk(1 << 20);
    for (;;) {
        uint8_t *next = chunk.data();
        size_t avail = chunk.size();
        const JxlEncoderStatus st = JxlEncoderProcessOutput(enc.e, &next, &avail);
        const qint64 n = qint64(next - chunk.data());
        if (n > 0 && file.write(reinterpret_cast<const char *>(chunk.data()), n) != n) {
            file.remove();
            return fail(err, "could not write the file: " + file.errorString());
        }
        if (st == JXL_ENC_NEED_MORE_OUTPUT) continue;
        if (st == JXL_ENC_SUCCESS) break;
        file.remove();
        return fail(err, QString("JPEG XL encode error %1").arg(int(JxlEncoderGetError(enc.e))));
    }
    file.close();
    return true;
}

#else // !WINNOW_HAVE_JXL

static const char *kNoJxl = "built without JPEG XL support (libjxl)";

bool ReadInfo(QFile &, Info &info, QString *err)
{
    info = Info();
    return fail(err, kNoJxl);
}

bool Decode(const QString &, QImage &image, bool, bool, QString *err)
{
    image = QImage();
    return fail(err, kNoJxl);
}

bool DecodeThumb(const QString &, int, QImage &, ThumbSource &source,
                 const std::function<bool()> &, QString *err)
{
    source = ThumbSource::None;
    return fail(err, kNoJxl);
}

bool DecompressBrob(const QByteArray &, QByteArray &type, QByteArray &out, QString *err)
{
    type.clear();
    out.clear();
    return fail(err, kNoJxl);
}

bool IsSceneLinear(const Info &) { return false; }

bool DecodeLinear(const QString &, std::vector<float> &rgb, Info &info, QString *err)
{
    rgb.clear();
    info = Info();
    return fail(err, kNoJxl);
}

bool EncodeLinearHalf(const QString &, const float *, int, int, float, Primaries, int, int,
                      const QByteArray &, QString *err)
{
    return fail(err, kNoJxl);
}

bool Encode(const QImage &, const QString &, int, bool, Space, QString *err)
{
    return fail(err, kNoJxl);
}

#endif // WINNOW_HAVE_JXL

} // namespace Jxl
