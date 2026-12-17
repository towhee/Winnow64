#include "ImageFormats/Dng/dngjxl.h"

#include <algorithm>

#ifdef WINNOW_HAVE_JXL
#include <jxl/decode.h>
#include <jxl/encode.h>
#endif

namespace DngJxl {

bool Available()
{
#ifdef WINNOW_HAVE_JXL
    return true;
#else
    return false;
#endif
}

bool Decode(const uint8_t *data, size_t size, int channels,
            std::vector<float> &out, int &width, int &height, QString *err)
{
    width = height = 0;
    out.clear();
#ifdef WINNOW_HAVE_JXL
    auto fail = [err](const QString &msg) {
        if (err) *err = msg;
        return false;
    };
    if (!data || !size) return fail("empty codestream");
    if (channels != 1 && channels != 3) return fail("unsupported channel count");

    JxlDecoder *dec = JxlDecoderCreate(nullptr);
    if (!dec) return fail("JxlDecoderCreate failed");
    /* Owns dec on every return path. */
    struct Guard { JxlDecoder *d; ~Guard() { JxlDecoderDestroy(d); } } guard{dec};

    if (JxlDecoderSubscribeEvents(dec, JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE)
        != JXL_DEC_SUCCESS)
        return fail("JxlDecoderSubscribeEvents failed");
    if (JxlDecoderSetInput(dec, data, size) != JXL_DEC_SUCCESS)
        return fail("JxlDecoderSetInput failed");
    JxlDecoderCloseInput(dec);

    const JxlPixelFormat fmt { uint32_t(channels), JXL_TYPE_FLOAT, JXL_NATIVE_ENDIAN, 0 };
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec);
        if (st == JXL_DEC_BASIC_INFO) {
            JxlBasicInfo info;
            if (JxlDecoderGetBasicInfo(dec, &info) != JXL_DEC_SUCCESS)
                return fail("JxlDecoderGetBasicInfo failed");
            if (int(info.num_color_channels) != channels)
                return fail(QString("codestream has %1 color channels, expected %2")
                            .arg(info.num_color_channels).arg(channels));
            width = int(info.xsize);
            height = int(info.ysize);
        }
        else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            size_t bytes = 0;
            if (JxlDecoderImageOutBufferSize(dec, &fmt, &bytes) != JXL_DEC_SUCCESS)
                return fail("JxlDecoderImageOutBufferSize failed");
            out.resize(bytes / sizeof(float));
            if (JxlDecoderSetImageOutBuffer(dec, &fmt, out.data(), bytes) != JXL_DEC_SUCCESS)
                return fail("JxlDecoderSetImageOutBuffer failed");
        }
        else if (st == JXL_DEC_FULL_IMAGE) {
            continue;
        }
        else if (st == JXL_DEC_SUCCESS) {
            break;
        }
        else {
            return fail("JPEG XL decode error");
        }
    }
    if (width <= 0 || height <= 0
        || out.size() != size_t(width) * size_t(height) * size_t(channels))
        return fail("JPEG XL decode produced no image");
    return true;
#else
    Q_UNUSED(data) Q_UNUSED(size) Q_UNUSED(channels)
    if (err) *err = "built without JPEG XL support (libjxl)";
    return false;
#endif
}

bool EncodeHalfLossless(const uint16_t *rgb, int w, int h, int effort,
                        std::vector<uint8_t> &out, QString *err)
{
    out.clear();
#ifdef WINNOW_HAVE_JXL
    auto fail = [err](const QString &msg) {
        if (err) *err = msg;
        return false;
    };
    if (!rgb || w <= 0 || h <= 0) return fail("empty tile");
    JxlEncoder *enc = JxlEncoderCreate(nullptr);
    if (!enc) return fail("JxlEncoderCreate failed");
    struct Guard { JxlEncoder *e; ~Guard() { JxlEncoderDestroy(e); } } guard{enc};

    if (JxlEncoderUseContainer(enc, JXL_FALSE) != JXL_ENC_SUCCESS)
        return fail("JxlEncoderUseContainer failed");
    JxlBasicInfo info;
    JxlEncoderInitBasicInfo(&info);
    info.xsize = uint32_t(w);
    info.ysize = uint32_t(h);
    info.num_color_channels = 3;
    info.bits_per_sample = 16;
    info.exponent_bits_per_sample = 5;              // binary16
    info.uses_original_profile = JXL_TRUE;          // lossless: no XYB
    if (JxlEncoderSetBasicInfo(enc, &info) != JXL_ENC_SUCCESS)
        return fail("JxlEncoderSetBasicInfo failed");
    /* The samples are camera RGB, not sRGB; linear sRGB only says "linear, as stored",
       which is all a DNG reader asks of it (the color is the DNG's ColorMatrix). */
    JxlColorEncoding ce;
    JxlColorEncodingSetToLinearSRGB(&ce, JXL_FALSE);
    if (JxlEncoderSetColorEncoding(enc, &ce) != JXL_ENC_SUCCESS)
        return fail("JxlEncoderSetColorEncoding failed");
    JxlEncoderFrameSettings *fs = JxlEncoderFrameSettingsCreate(enc, nullptr);
    if (!fs || JxlEncoderSetFrameLossless(fs, JXL_TRUE) != JXL_ENC_SUCCESS)
        return fail("JxlEncoderSetFrameLossless failed");
    JxlEncoderFrameSettingsSetOption(fs, JXL_ENC_FRAME_SETTING_EFFORT,
                                     std::max(1, std::min(9, effort)));
    const JxlPixelFormat pf { 3, JXL_TYPE_FLOAT16, JXL_NATIVE_ENDIAN, 0 };
    if (JxlEncoderAddImageFrame(fs, &pf, rgb, size_t(w) * size_t(h) * 3 * 2)
        != JXL_ENC_SUCCESS)
        return fail("JxlEncoderAddImageFrame failed");
    JxlEncoderCloseInput(enc);

    out.resize(size_t(w) * size_t(h) * 3);          // about the usual result
    uint8_t *next = out.data();
    size_t avail = out.size();
    JxlEncoderStatus st;
    while ((st = JxlEncoderProcessOutput(enc, &next, &avail)) == JXL_ENC_NEED_MORE_OUTPUT) {
        const size_t used = size_t(next - out.data());
        out.resize(out.size() * 2);
        next = out.data() + used;
        avail = out.size() - used;
    }
    if (st != JXL_ENC_SUCCESS) return fail("JPEG XL encode error");
    out.resize(size_t(next - out.data()));
    return true;
#else
    Q_UNUSED(rgb) Q_UNUSED(w) Q_UNUSED(h) Q_UNUSED(effort)
    if (err) *err = "built without JPEG XL support (libjxl)";
    return false;
#endif
}

} // namespace DngJxl
