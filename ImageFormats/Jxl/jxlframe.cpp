#include "ImageFormats/Jxl/jxlframe.h"

#ifdef WINNOW_HAVE_JXL
#include "ImageFormats/Jxl/jxlrunner.h"
#include <jxl/decode.h>
#include <jxl/encode.h>
#include <new>
#endif

namespace JxlFrame {

bool Available()
{
#ifdef WINNOW_HAVE_JXL
    return true;
#else
    return false;
#endif
}

#ifdef WINNOW_HAVE_JXL

/* Rows over the global pool, in line when it is held to one thread. */
template <class Fn>
static void EachRow(int rows, Fn fn)
{
    const int threads = qMax(1, QThreadPool::globalInstance()->maxThreadCount());
    if (threads == 1 || rows < 64) { fn(0, rows); return; }
    const int per = (rows + threads - 1) / threads;
    QList<QFuture<void>> futures;
    for (int y = 0; y < rows; y += per)
        futures.append(QtConcurrent::run(QThreadPool::globalInstance(),
                                         [&fn, y, end = qMin(rows, y + per)] {
            fn(y, end);
        }));
    for (QFuture<void> &f : futures) f.waitForFinished();
}

/* The samples in the buffer are kBits wide, not spread over 16. */
static JxlBitDepth storedDepth()
{
    JxlBitDepth d;
    d.type = JXL_BIT_DEPTH_FROM_CODESTREAM;
    d.bits_per_sample = kBits;
    d.exponent_bits_per_sample = 0;
    return d;
}

static constexpr JxlPixelFormat kFormat{3, JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};

QByteArray Encode(const QImage &image, QString *err)
{
    auto fail = [err](const char *msg) {
        if (err) *err = QString::fromLatin1(msg);
        return QByteArray();
    };
    const int w = image.width(), h = image.height();
    if (image.isNull()) return fail("no picture");
    if (image.format() != QImage::Format_RGBX64 && image.format() != QImage::Format_RGBA64)
        return fail("not a 16-bit picture");

    try {
        std::vector<quint16> rgb(size_t(w) * size_t(h) * 3);
        EachRow(h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const quint16 *s = reinterpret_cast<const quint16 *>(image.constScanLine(y));
                quint16 *d = rgb.data() + size_t(y) * w * 3;
                for (int x = 0; x < w; ++x, s += 4, d += 3)
                    for (int c = 0; c < 3; ++c)
                        d[c] = quint16((quint32(s[c]) * kTop + 32767u) / 65535u);
            }
        });

        struct Encoder {
            JxlEncoder *e = JxlEncoderCreate(nullptr);
            ~Encoder() { if (e) JxlEncoderDestroy(e); }
        } enc;
        if (!enc.e) return fail("JxlEncoderCreate failed");
        if (QThreadPool::globalInstance()->maxThreadCount() > 1)
            JxlEncoderSetParallelRunner(enc.e, JxlRunner::poolRunner, nullptr);
        JxlBasicInfo info;
        JxlEncoderInitBasicInfo(&info);
        info.xsize = uint32_t(w);
        info.ysize = uint32_t(h);
        info.num_color_channels = 3;
        info.bits_per_sample = kBits;
        info.uses_original_profile = JXL_TRUE;          // lossless: no XYB
        if (JxlEncoderSetBasicInfo(enc.e, &info) != JXL_ENC_SUCCESS)
            return fail("JxlEncoderSetBasicInfo failed");
        JxlColorEncoding ce;
        JxlColorEncodingSetToSRGB(&ce, JXL_FALSE);
        ce.primaries = JXL_PRIMARIES_2100;
        if (JxlEncoderSetColorEncoding(enc.e, &ce) != JXL_ENC_SUCCESS)
            return fail("JxlEncoderSetColorEncoding failed");
        JxlEncoderFrameSettings *fs = JxlEncoderFrameSettingsCreate(enc.e, nullptr);
        const JxlBitDepth depth = storedDepth();
        /* Effort 1: libjxl's fast lossless coder. On a 24 MP raw effort 3 took 263 ms
           for 45, to save 3 percent. */
        if (!fs || JxlEncoderSetFrameLossless(fs, JXL_TRUE) != JXL_ENC_SUCCESS ||
            JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT, 1)
                != JXL_ENC_SUCCESS ||
            JxlEncoderSetFrameBitDepth(fs, &depth) != JXL_ENC_SUCCESS)
            return fail("the lossless settings were refused");
        if (JxlEncoderAddImageFrame(fs, &kFormat, rgb.data(), rgb.size() * 2)
                != JXL_ENC_SUCCESS)
            return fail("JxlEncoderAddImageFrame failed");
        JxlEncoderCloseInput(enc.e);
        std::vector<quint16>().swap(rgb);               // copied by the call above

        QByteArray out(qMax<qsizetype>(1 << 16, qsizetype(w) * h * 3),   // about the size
                       Qt::Uninitialized);
        uint8_t *next = reinterpret_cast<uint8_t *>(out.data());
        size_t avail = size_t(out.size());
        JxlEncoderStatus st;
        while ((st = JxlEncoderProcessOutput(enc.e, &next, &avail))
               == JXL_ENC_NEED_MORE_OUTPUT) {
            const qsizetype used = out.size() - qsizetype(avail);
            out.resize(out.size() + out.size() / 2);
            next = reinterpret_cast<uint8_t *>(out.data()) + used;
            avail = size_t(out.size() - used);
        }
        if (st != JXL_ENC_SUCCESS) return fail("JPEG XL encode error");
        out.resize(out.size() - qsizetype(avail));
        return out;
    }
    catch (const std::bad_alloc &) { return fail("not enough memory"); }
}

bool Decode(const QByteArray &bytes, std::vector<quint16> &rgb, int &w, int &h, QString *err)
{
    w = h = 0;
    rgb.clear();
    auto fail = [&](const char *msg) {
        if (err) *err = QString::fromLatin1(msg);
        rgb.clear();
        w = h = 0;
        return false;
    };
    struct Decoder {
        JxlDecoder *d = JxlDecoderCreate(nullptr);
        ~Decoder() { if (d) JxlDecoderDestroy(d); }
    } dec;
    if (!dec.d) return fail("JxlDecoderCreate failed");
    if (JxlDecoderSubscribeEvents(dec.d, JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING |
                                             JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS)
        return fail("JxlDecoderSubscribeEvents failed");
    if (QThreadPool::globalInstance()->maxThreadCount() > 1)
        JxlDecoderSetParallelRunner(dec.d, JxlRunner::poolRunner, nullptr);
    if (JxlDecoderSetInput(dec.d, reinterpret_cast<const uint8_t *>(bytes.constData()),
                           size_t(bytes.size())) != JXL_DEC_SUCCESS)
        return fail("JxlDecoderSetInput failed");
    JxlDecoderCloseInput(dec.d);

    try {
        for (;;) {
            const JxlDecoderStatus st = JxlDecoderProcessInput(dec.d);
            if (st == JXL_DEC_BASIC_INFO) {
                JxlBasicInfo info;
                if (JxlDecoderGetBasicInfo(dec.d, &info) != JXL_DEC_SUCCESS)
                    return fail("JxlDecoderGetBasicInfo failed");
                if (info.num_color_channels != 3 || info.bits_per_sample != kBits ||
                    info.exponent_bits_per_sample != 0 || info.xsize == 0 || info.ysize == 0)
                    return fail("not a baked layer's picture");
                w = int(info.xsize);
                h = int(info.ysize);
            }
            else if (st == JXL_DEC_COLOR_ENCODING) {
                JxlColorEncoding ce;
                if (JxlDecoderGetColorAsEncodedProfile(
                        dec.d, JXL_COLOR_PROFILE_TARGET_ORIGINAL, &ce) != JXL_DEC_SUCCESS ||
                    ce.primaries != JXL_PRIMARIES_2100 ||
                    ce.white_point != JXL_WHITE_POINT_D65 ||
                    ce.transfer_function != JXL_TRANSFER_FUNCTION_SRGB)
                    return fail("not in a baked layer's colors");
            }
            else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
                size_t size = 0;
                if (JxlDecoderImageOutBufferSize(dec.d, &kFormat, &size) != JXL_DEC_SUCCESS ||
                    size != size_t(w) * size_t(h) * 6)
                    return fail("unexpected output buffer size");
                rgb.resize(size / 2);
                const JxlBitDepth depth = storedDepth();
                if (JxlDecoderSetImageOutBuffer(dec.d, &kFormat, rgb.data(), size)
                        != JXL_DEC_SUCCESS ||
                    JxlDecoderSetImageOutBitDepth(dec.d, &depth) != JXL_DEC_SUCCESS)
                    return fail("JxlDecoderSetImageOutBuffer failed");
            }
            else if (st == JXL_DEC_FULL_IMAGE) return !rgb.empty() || fail("no picture");
            else return fail("JPEG XL decode error");
        }
    }
    catch (const std::bad_alloc &) { return fail("not enough memory"); }
}

#else

QByteArray Encode(const QImage &, QString *err)
{
    if (err) *err = "built without JPEG XL support (libjxl)";
    return QByteArray();
}

bool Decode(const QByteArray &, std::vector<quint16> &, int &, int &, QString *err)
{
    if (err) *err = "built without JPEG XL support (libjxl)";
    return false;
}

#endif

} // namespace JxlFrame
