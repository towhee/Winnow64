/*
    Writes the JPEG XL fixtures tst_jxl reads (this folder). Not part of the build: the
    test reads the committed files, so it never needs libjxl's encoder (the static macOS
    release libjxl links no Brotli encoder). Rebuild by hand, on a Mac with Homebrew
    jpeg-xl and Qt 6:

      clang++ -std=c++20 makefixtures.cpp -o /tmp/makefixtures \
          -I/opt/homebrew/opt/jpeg-xl/include -L/opt/homebrew/opt/jpeg-xl/lib -ljxl
      /tmp/makefixtures <this folder>

    Every image is the same deterministic pattern -- red rises left to right, green top
    to bottom, blue a constant half (alpha 50000/65535 where present) -- so a decode can
    be checked at known pixels. libjxl's encoder cannot write a preview frame, so there is
    no fixture for that path.
*/
#include <jxl/encode.h>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

struct Opts {
    const char *name;
    int w = 64, h = 48;
    bool lossless = false, sixteen = false, gray = false, alpha = false;
    int orientation = 1;
    bool boxes = false, compressBoxes = false;
    float distance = 1.0f;
};

static const unsigned char kTiff[] = {   // big-endian TIFF, IFD0 with Orientation = 6
    'M', 'M', 0x00, 0x2A, 0x00, 0x00, 0x00, 0x08, 0x00, 0x01,
    0x01, 0x12, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00};
static const char kXmp[] =
    "<?xpacket begin='' id='W5M0MpCehiHzreSzNTczkc9d'?>"
    "<x:xmpmeta xmlns:x='adobe:ns:meta/'><rdf:RDF "
    "xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'><rdf:Description "
    "rdf:about='' xmlns:xmp='http://ns.adobe.com/xap/1.0/' xmp:Rating='4'/>"
    "</rdf:RDF></x:xmpmeta><?xpacket end='w'?>";

static bool write(const Opts &o, const std::string &dir)
{
    JxlEncoder *enc = JxlEncoderCreate(nullptr);
    if (o.boxes) { JxlEncoderUseContainer(enc, JXL_TRUE); JxlEncoderUseBoxes(enc); }
    JxlBasicInfo bi;
    JxlEncoderInitBasicInfo(&bi);
    bi.xsize = o.w; bi.ysize = o.h;
    bi.bits_per_sample = o.sixteen ? 16 : 8;
    bi.num_color_channels = o.gray ? 1 : 3;
    bi.orientation = JxlOrientation(o.orientation);
    bi.uses_original_profile = o.lossless ? JXL_TRUE : JXL_FALSE;
    if (o.alpha) { bi.alpha_bits = bi.bits_per_sample; bi.num_extra_channels = 1; }
    if (JxlEncoderSetBasicInfo(enc, &bi) != JXL_ENC_SUCCESS) return false;
    JxlColorEncoding ce;
    JxlColorEncodingSetToSRGB(&ce, o.gray ? JXL_TRUE : JXL_FALSE);
    JxlEncoderSetColorEncoding(enc, &ce);
    if (o.boxes) {
        std::vector<uint8_t> exif(4, 0);
        exif.insert(exif.end(), kTiff, kTiff + sizeof kTiff);
        JxlEncoderAddBox(enc, "Exif", exif.data(), exif.size(), o.compressBoxes);
        JxlEncoderAddBox(enc, "xml ", reinterpret_cast<const uint8_t *>(kXmp),
                         sizeof kXmp - 1, o.compressBoxes);
        JxlEncoderCloseBoxes(enc);
    }
    JxlEncoderFrameSettings *fs = JxlEncoderFrameSettingsCreate(enc, nullptr);
    if (o.lossless) JxlEncoderSetFrameLossless(fs, JXL_TRUE);
    else JxlEncoderSetFrameDistance(fs, o.distance);

    const int ch = (o.gray ? 1 : 3) + (o.alpha ? 1 : 0);
    std::vector<uint16_t> px(size_t(o.w) * o.h * ch);
    for (int y = 0; y < o.h; ++y)
        for (int x = 0; x < o.w; ++x)
            for (int c = 0; c < ch; ++c) {
                int v = 50000;                                      // alpha
                if (c == 0) v = x * 65535 / (o.w - 1);
                else if (c == 1) v = y * 65535 / (o.h - 1);
                else if (c == 2 && !o.gray) v = 32768;
                px[(size_t(y) * o.w + x) * ch + c] = uint16_t(v);
            }
    JxlPixelFormat pf {uint32_t(ch), JXL_TYPE_UINT16, JXL_NATIVE_ENDIAN, 0};
    std::vector<uint8_t> px8;
    const void *data = px.data();
    size_t bytes = px.size() * 2;
    if (!o.sixteen) {
        px8.resize(px.size());
        for (size_t i = 0; i < px.size(); ++i) px8[i] = uint8_t(px[i] >> 8);
        pf.data_type = JXL_TYPE_UINT8; data = px8.data(); bytes = px8.size();
    }
    if (JxlEncoderAddImageFrame(fs, &pf, data, bytes) != JXL_ENC_SUCCESS) return false;
    JxlEncoderCloseInput(enc);

    std::vector<uint8_t> out(1 << 16);
    size_t used = 0;
    for (;;) {
        uint8_t *next = out.data() + used;
        size_t avail = out.size() - used;
        const JxlEncoderStatus st = JxlEncoderProcessOutput(enc, &next, &avail);
        used = size_t(next - out.data());
        if (st == JXL_ENC_NEED_MORE_OUTPUT) { out.resize(out.size() * 2); continue; }
        if (st != JXL_ENC_SUCCESS) return false;
        break;
    }
    JxlEncoderDestroy(enc);
    FILE *f = fopen((dir + "/" + o.name).c_str(), "wb");
    if (!f) return false;
    fwrite(out.data(), 1, used, f);
    fclose(f);
    printf("%s %zu bytes\n", o.name, used);
    return true;
}

int main(int argc, char **argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    std::vector<Opts> all;
    Opts o;
    o = Opts{"lossy.jxl"};                                   all.push_back(o);
    o = Opts{"lossless16.jxl"}; o.lossless = o.sixteen = true; all.push_back(o);
    o = Opts{"gray.jxl"}; o.gray = true;                     all.push_back(o);
    o = Opts{"alpha.jxl"}; o.alpha = o.lossless = true;      all.push_back(o);
    o = Opts{"rot6.jxl"}; o.orientation = 6;                 all.push_back(o);
    o = Opts{"boxes.jxl"}; o.boxes = true;                   all.push_back(o);
    o = Opts{"brob.jxl"}; o.boxes = o.compressBoxes = true;  all.push_back(o);
    /* big enough that an eighth of the long side covers a 256 px thumbnail */
    o = Opts{"dc.jxl"}; o.w = 2400; o.h = 1600; o.distance = 3.0f; all.push_back(o);
    o = Opts{"lossless512.jxl"}; o.w = 512; o.h = 384; o.lossless = true; all.push_back(o);
    for (const Opts &x : all)
        if (!write(x, dir)) { printf("FAILED %s\n", x.name); return 1; }
    return 0;
}
