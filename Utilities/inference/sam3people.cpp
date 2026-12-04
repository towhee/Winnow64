#include "Utilities/inference/sam3people.h"
#include "Utilities/inference/cliptokenizer.h"
#include "Utilities/inference/inferencesession.h"
#include "Utilities/inference/maskmodelutil.h"
#include "Main/global.h"

#include <QFile>
#include <algorithm>
#include <cmath>
#include <cstring>

/*
    People (SAM 3), ported from greycard. See the header.

    pillowBilinear() is ported (through greycard's sam3.rs) from Pillow's
    src/libImaging/Resample.c (precompute_coeffs, normalize_coeffs_8bpc,
    ImagingResampleHorizontal_8bpc, ImagingResampleVertical_8bpc, Pillow 12.3), so the
    encoder sees the bytes greycard's Python trial fed it. Pillow's notice:

        The Python Imaging Library (PIL) is
            Copyright (c) 1997-2011 by Secret Labs AB
            Copyright (c) 1995-2011 by Fredrik Lundh and contributors
        Pillow is the friendly PIL fork. It is
            Copyright (c) 2010 by Jeffrey 'Alex' Clark and contributors

        Like PIL, Pillow is licensed under the open source MIT-CMU License:

        By obtaining, using, and/or copying this software and/or its associated
        documentation, you agree that you have read, understood, and will comply with
        the following terms and conditions:

        Permission to use, copy, modify and distribute this software and its
        documentation for any purpose and without fee is hereby granted, provided that
        the above copyright notice appears in all copies, and that both that copyright
        notice and this permission notice appear in supporting documentation, and that
        the name of Secret Labs AB or the author not be used in advertising or publicity
        pertaining to distribution of the software without specific, written prior
        permission.

        SECRET LABS AB AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS
        SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO
        EVENT SHALL SECRET LABS AB OR THE AUTHOR BE LIABLE FOR ANY SPECIAL, INDIRECT OR
        CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA
        OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS
        ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS
        SOFTWARE.
*/

namespace {

/* The decoder's four maps of the encoder's six, and their shapes. */
struct MapSpec { const char *name; int64_t c, h, w; };
constexpr MapSpec kMaps[4] = {
    {"vision_pos_enc_2", 256, 72, 72},
    {"backbone_fpn_0",   256, 288, 288},
    {"backbone_fpn_1",   256, 144, 144},
    {"backbone_fpn_2",   256, 72, 72},
};

constexpr int kPrecisionBits = 32 - 8 - 2;

struct Coeffs {
    std::vector<std::pair<int, int>> bounds;       // first input pixel, count
    std::vector<int32_t> weights;
    int ksize = 0;
};

Coeffs coefficients(int input, int output)
{
    Coeffs c;
    const double scale = double(input) / output;
    const double filterscale = std::max(scale, 1.0);
    const double support = filterscale;
    c.ksize = int(std::ceil(support)) * 2 + 1;
    c.bounds.reserve(output);
    c.weights.assign(size_t(output) * c.ksize, 0);
    std::vector<double> k(c.ksize);
    for (int xx = 0; xx < output; ++xx) {
        const double center = (xx + 0.5) * scale;
        const double ss = 1.0 / filterscale;
        const int xmin = std::max(int64_t(0), int64_t(center - support + 0.5));
        const int xmax = int(std::min(int64_t(input), int64_t(center + support + 0.5))) - xmin;
        double ww = 0.0;
        for (int x = 0; x < xmax && x < c.ksize; ++x) {
            const double t = ((x + xmin) - center + 0.5) * ss;
            k[x] = std::max(0.0, 1.0 - std::abs(t));
            ww += k[x];
        }
        for (int x = 0; x < c.ksize; ++x) {
            const double w = (x < xmax && ww != 0.0) ? k[x] / ww : 0.0;
            const double fixed = w * double(1u << kPrecisionBits);
            c.weights[size_t(xx) * c.ksize + x] =
                w < 0.0 ? int32_t(fixed - 0.5) : int32_t(fixed + 0.5);
        }
        c.bounds.push_back({xmin, xmax});
    }
    return c;
}

inline uint8_t clip8(int32_t v)
{
    return uint8_t(std::clamp(v >> kPrecisionBits, 0, 255));
}

QImage toRgb888(const QImage &i) { return i.convertToFormat(QImage::Format_RGB888); }

/* An RGB888 QImage as contiguous rows. */
std::vector<uint8_t> packed(const QImage &rgb)
{
    std::vector<uint8_t> v(size_t(rgb.width()) * rgb.height() * 3);
    for (int y = 0; y < rgb.height(); ++y)
        std::memcpy(v.data() + size_t(y) * rgb.width() * 3, rgb.constScanLine(y),
                    size_t(rgb.width()) * 3);
    return v;
}

/* The instances over the cut as one 288 mask: their max at each cell. */
std::vector<float> unite(const std::vector<Sam3People::Instance> &inst, float cut)
{
    std::vector<float> out(size_t(Sam3People::kMask) * Sam3People::kMask, 0.0f);
    for (const auto &i : inst) {
        if (i.score <= cut || i.mask.size() != out.size()) continue;
        for (size_t k = 0; k < out.size(); ++k) out[k] = std::max(out[k], i.mask[k]);
    }
    return out;
}

/* Two boxes' intersection over their union (sam3.rs iou). */
float iou(const float a[4], const float b[4])
{
    const float w = std::max(0.0f, std::min(a[2], b[2]) - std::max(a[0], b[0]));
    const float h = std::max(0.0f, std::min(a[3], b[3]) - std::max(a[1], b[1]));
    const float inter = w * h;
    auto area = [](const float r[4]) {
        return std::max(0.0f, r[2] - r[0]) * std::max(0.0f, r[3] - r[1]);
    };
    const float uni = area(a) + area(b) - inter;
    return uni > 0.0f ? inter / uni : 0.0f;
}

/* A box in fractions of `r`, in the picture's pixels. */
void place(const QRect &r, const float b[4], float out[4])
{
    out[0] = r.x() + b[0] * r.width();
    out[1] = r.y() + b[1] * r.height();
    out[2] = r.x() + b[2] * r.width();
    out[3] = r.y() + b[3] * r.height();
}

} // namespace

/* ---- pure parts ---------------------------------------------------------------- */

bool Sam3People::parsePresets(const QByteArray &bytes, std::vector<Phrase> &out,
                              QString *error)
{
    out.clear();
    const uchar *b = reinterpret_cast<const uchar *>(bytes.constData());
    const qsizetype n = bytes.size();
    qsizetype at = 0;
    auto fail = [&](const QString &why) {
        if (error) *error = why;
        out.clear();
        return false;
    };
    auto u32 = [&](uint32_t &v) {
        if (at + 4 > n) return false;
        v = uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16
          | uint32_t(b[at + 3]) << 24;
        at += 4;
        return true;
    };
    uint32_t count = 0;
    if (!u32(count)) return fail("the phrase table is shorter than its count");
    for (uint32_t p = 0; p < count; ++p) {
        if (at + 2 > n) return fail("the phrase table ends mid-phrase");
        const int len = int(b[at]) | int(b[at + 1]) << 8;
        at += 2;
        if (at + len + kContext + qsizetype(kContext) * kWidth * 4 > n)
            return fail("the phrase table ends mid-phrase");
        Phrase ph;
        ph.text = QString::fromUtf8(bytes.constData() + at, len);
        at += len;
        ph.mask.resize(kContext);
        for (int k = 0; k < kContext; ++k) {
            if (b[at + k] > 1) return fail(ph.text + ": a mask byte is not 0 or 1");
            ph.mask[k] = float(b[at + k]);
        }
        at += kContext;
        ph.features.resize(size_t(kContext) * kWidth);
        for (size_t k = 0; k < ph.features.size(); ++k) {
            uint32_t bits = 0;
            u32(bits);
            float f;
            std::memcpy(&f, &bits, 4);
            if (!std::isfinite(f)) return fail(ph.text + ": a feature is not finite");
            ph.features[k] = f;
        }
        out.push_back(std::move(ph));
    }
    if (at != n) return fail(QString("%1 bytes after the last phrase").arg(n - at));
    return true;
}

std::vector<uint8_t> Sam3People::pillowBilinear(const uint8_t *rgb, int w, int h,
                                                int outW, int outH)
{
    std::vector<uint8_t> cur(rgb, rgb + size_t(w) * h * 3);
    int cw = w, chh = h;
    if (outW != cw) {
        const Coeffs c = coefficients(cw, outW);
        std::vector<uint8_t> data(size_t(outW) * chh * 3);
        for (int y = 0; y < chh; ++y) {
            const uint8_t *row = cur.data() + size_t(y) * cw * 3;
            for (int xx = 0; xx < outW; ++xx) {
                const auto [xmin, cnt] = c.bounds[xx];
                const int32_t *k = c.weights.data() + size_t(xx) * c.ksize;
                int32_t ss[3] = {1 << (kPrecisionBits - 1), 1 << (kPrecisionBits - 1),
                                 1 << (kPrecisionBits - 1)};
                for (int x = 0; x < cnt; ++x) {
                    const uint8_t *p = row + size_t(xmin + x) * 3;
                    for (int ch = 0; ch < 3; ++ch) ss[ch] += int32_t(p[ch]) * k[x];
                }
                uint8_t *o = data.data() + (size_t(y) * outW + xx) * 3;
                for (int ch = 0; ch < 3; ++ch) o[ch] = clip8(ss[ch]);
            }
        }
        cur.swap(data);
        cw = outW;
    }
    if (outH != chh) {
        const Coeffs c = coefficients(chh, outH);
        std::vector<uint8_t> data(size_t(cw) * outH * 3);
        for (int yy = 0; yy < outH; ++yy) {
            const auto [ymin, cnt] = c.bounds[yy];
            const int32_t *k = c.weights.data() + size_t(yy) * c.ksize;
            for (int x = 0; x < cw; ++x) {
                int32_t ss[3] = {1 << (kPrecisionBits - 1), 1 << (kPrecisionBits - 1),
                                 1 << (kPrecisionBits - 1)};
                for (int y = 0; y < cnt; ++y) {
                    const uint8_t *p = cur.data() + (size_t(ymin + y) * cw + x) * 3;
                    for (int ch = 0; ch < 3; ++ch) ss[ch] += int32_t(p[ch]) * k[y];
                }
                uint8_t *o = data.data() + (size_t(yy) * cw + x) * 3;
                for (int ch = 0; ch < 3; ++ch) o[ch] = clip8(ss[ch]);
            }
        }
        cur.swap(data);
    }
    return cur;
}

QRect Sam3People::square(const float box[4], double scale, int picW, int picH,
                         double minSide)
{
    const double x0 = box[0], y0 = box[1], x1 = box[2], y1 = box[3];
    const double cx = (x0 + x1) / 2.0, cy = (y0 + y1) / 2.0;
    const double side = std::min({std::max(minSide, scale * std::max(x1 - x0, y1 - y0)),
                                  double(picW), double(picH)});
    /* Python's round: half to even (std::nearbyint under the default rounding mode). */
    const int left = int(std::nearbyint(std::min(std::max(cx - side / 2.0, 0.0), picW - side)));
    const int top  = int(std::nearbyint(std::min(std::max(cy - side / 2.0, 0.0), picH - side)));
    const int s = int(side);
    return QRect(QPoint(left, top), QPoint(std::min(left + s, picW) - 1,
                                            std::min(top + s, picH) - 1));
}

std::vector<QRect> Sam3People::components(const std::vector<float> &mask, int side, float cut)
{
    const int w = side, h = side;
    std::vector<uint8_t> seen(size_t(w) * h, 0);
    std::vector<QRect> out;
    std::vector<int> stack;
    for (int start = 0; start < w * h; ++start) {
        if (mask[start] <= cut || seen[start]) continue;
        seen[start] = 1;
        stack.push_back(start);
        int bx0 = w, by0 = h, bx1 = 0, by1 = 0;
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            const int x = i % w, y = i / w;
            bx0 = std::min(bx0, x); by0 = std::min(by0, y);
            bx1 = std::max(bx1, x + 1); by1 = std::max(by1, y + 1);
            auto visit = [&](int j) {
                if (mask[j] > cut && !seen[j]) { seen[j] = 1; stack.push_back(j); }
            };
            if (x > 0) visit(i - 1);
            if (x + 1 < w) visit(i + 1);
            if (y > 0) visit(i - w);
            if (y + 1 < h) visit(i + w);
        }
        if (bx1 - bx0 >= 3) out.push_back(QRect(QPoint(bx0, by0), QPoint(bx1 - 1, by1 - 1)));
    }
    return out;
}

/* ---- the model ----------------------------------------------------------------- */

Sam3People::Sam3People(const QString &encoderPath, const QString &decoderPath,
                       const QString &presetsPath)
{
    if (G::isLogger) G::log("Sam3People::Sam3People", encoderPath);
    QFile f(presetsPath);
    QString why;
    if (!f.open(QIODevice::ReadOnly) || !parsePresets(f.readAll(), table, &why)) {
        G::issueDedup("Error", "SAM 3 phrase table did not read: "
                      + (why.isEmpty() ? f.errorString() : why), "Sam3People", -1,
                      presetsPath);
        table.clear();
        return;
    }
    encoder = std::make_unique<InferenceSession>(encoderPath, InferenceDevice::CPU);
    decoder = std::make_unique<InferenceSession>(decoderPath, InferenceDevice::CPU);
}

Sam3People::~Sam3People() = default;

bool Sam3People::isLoaded() const
{
    return !table.empty() && encoder && encoder->IsLoaded() && decoder && decoder->IsLoaded();
}

void Sam3People::setLanguage(const QString &encoderPath, const QString &mergesPath)
{
    if (encoderPath == languagePath && mergesPath == this->mergesPath) return;
    languagePath = encoderPath;
    this->mergesPath = mergesPath;
    languageTried = false;
    language.reset();
    tokenizer.reset();
    custom.clear();
}

const Sam3People::Phrase *Sam3People::phrase(const QString &text, QString *why)
{
    for (const Phrase &p : table) if (p.text == text) return &p;
    const QString key = ClipTokenizer::clean(text);
    if (key.isEmpty()) {
        if (why) *why = "no phrase to find";
        return nullptr;
    }
    for (const Phrase &p : table) if (p.text == key) return &p;
    if (const auto it = custom.find(key); it != custom.end()) return &it->second;
    if (languagePath.isEmpty()) {
        if (why) *why = QString("\"%1\" is not in the phrase table").arg(text);
        return nullptr;
    }
    Phrase p;
    if (!encodePhrase(key, p, why)) return nullptr;
    return &custom.emplace(key, std::move(p)).first->second;
}

bool Sam3People::encodePhrase(const QString &text, Phrase &out, QString *why)
{
    if (G::isLogger) G::log("Sam3People::encodePhrase", text);
    if (!languageTried) {           // once: a file that does not load stays not loaded
        languageTried = true;
        auto tok = std::make_unique<ClipTokenizer>();
        QString err;
        if (!tok->load(mergesPath, &err)) {
            G::issueDedup("Error", "CLIP merge list did not read: " + err, "Sam3People",
                          -1, mergesPath);
        }
        else tokenizer = std::move(tok);
        language = std::make_unique<InferenceSession>(languagePath, InferenceDevice::CPU);
    }
    if (!tokenizer || !language || !language->IsLoaded()) {
        if (why) *why = "the SAM 3 language encoder did not load";
        return false;
    }
    bool truncated = false;
    const std::vector<int64_t> ids = tokenizer->encode(text, kContext, &truncated);
    if (truncated)
        G::issueDedup("Warning", QString("SAM 3 phrase cut to %1 tokens: %2")
                      .arg(kContext - 2).arg(text), "Sam3People::encodePhrase");
    Tensor in;
    in.type = ElemType::I64;
    in.shape = {1, kContext};
    in.data.assign(ids.begin(), ids.end());     // ids < 2^24, exact as float
    std::vector<Tensor> o;
    if (!language->Run({"tokens"}, {in}, {"text_attention_mask", "text_memory"}, o)
        || o.size() != 2 || o[0].data.size() != size_t(kContext)
        || o[1].data.size() != size_t(kContext) * kWidth) {
        if (why) *why = "the SAM 3 language encoder failed";
        return false;
    }
    for (float v : o[1].data)
        if (!std::isfinite(v)) {
            if (why) *why = "the SAM 3 language encoder answered values that are not finite";
            return false;
        }
    out.text = text;
    out.mask = std::move(o[0].data);            // 1 = padding, as the table's
    out.features = std::move(o[1].data);
    return true;
}

bool Sam3People::encode(const QImage &image, Encoding &out)
{
    if (G::isLogger) G::log("Sam3People::encode");
    const QImage rgb = toRgb888(image);
    const std::vector<uint8_t> px = packed(rgb);
    const std::vector<uint8_t> sq = pillowBilinear(px.data(), rgb.width(), rgb.height(),
                                                   kSide, kSide);
    Tensor in;
    in.type = ElemType::U8;
    in.shape = {3, kSide, kSide};
    const size_t n = size_t(kSide) * kSide;
    in.data.resize(3 * n);
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) in.data[c * n + i] = float(sq[i * 3 + c]);

    std::vector<std::string> names;
    for (const MapSpec &m : kMaps) names.push_back(m.name);
    std::vector<Tensor> maps;
    if (!encoder->Run({"image"}, {in}, names, maps) || maps.size() != 4) return false;
    for (int k = 0; k < 4; ++k) {
        const MapSpec &m = kMaps[k];
        if (maps[k].data.size() != size_t(m.c * m.h * m.w)) {
            G::issueDedup("Warning", QString("SAM 3 encoder answered the wrong shape for %1")
                          .arg(m.name), "Sam3People::encode");
            return false;
        }
        for (float v : maps[k].data)
            if (!std::isfinite(v)) {
                G::issueDedup("Warning", "SAM 3 encoder answered values that are not finite",
                              "Sam3People::encode");
                return false;
            }
        maps[k].shape = {1, m.c, m.h, m.w};
        maps[k].type = ElemType::F32;
    }
    out.maps = std::move(maps);
    return true;
}

bool Sam3People::decode(const Encoding &enc, const Phrase &p, std::vector<Instance> &out,
                        float &presence)
{
    std::vector<std::string> names;
    std::vector<Tensor> ins;
    for (int k = 0; k < 4; ++k) { names.push_back(kMaps[k].name); ins.push_back(enc.maps[k]); }
    Tensor lm, lf, bc, bl, bm;
    lm.type = ElemType::Bool; lm.shape = {1, kContext}; lm.data = p.mask;
    lf.shape = {kContext, 1, kWidth}; lf.data = p.features;
    bc.shape = {1, 1, 4}; bc.data = {0, 0, 0, 0};
    bl.type = ElemType::I64; bl.shape = {1, 1}; bl.data = {1};
    bm.type = ElemType::Bool; bm.shape = {1, 1}; bm.data = {1};   // the box masked off
    for (auto &[nm, t] : std::vector<std::pair<const char *, Tensor *>>{
             {"language_mask", &lm}, {"language_features", &lf}, {"box_coords", &bc},
             {"box_labels", &bl}, {"box_masks", &bm}}) {
        names.push_back(nm);
        ins.push_back(*t);
    }
    std::vector<Tensor> o;
    if (!decoder->Run(names, ins, {"boxes", "scores", "presence", "masks"}, o) || o.size() != 4)
        return false;
    const size_t q = o[1].data.size(), side = size_t(kMask) * kMask;
    if (o[2].data.size() != 1 || o[0].data.size() != 4 * q || o[3].data.size() != q * side) {
        G::issueDedup("Warning", "SAM 3 decoder answered the wrong shapes", "Sam3People::decode");
        return false;
    }
    presence = o[2].data[0];
    out.clear();
    for (size_t k = 0; k < q; ++k) {
        Instance in;
        in.score = o[1].data[k];
        for (int j = 0; j < 4; ++j) in.box[j] = o[0].data[4 * k + j];
        if (!std::isfinite(in.score)) return false;
        in.mask.assign(o[3].data.begin() + k * side, o[3].data.begin() + (k + 1) * side);
        out.push_back(std::move(in));
    }
    return true;
}

const Sam3People::Encoding *Sam3People::previewEncoding(const QImage &preview,
                                                        const QString &key)
{
    if (encKey != key) { previewEnc.reset(); crops.clear(); encKey = key; }
    if (!previewEnc) {
        auto e = std::make_unique<Encoding>();
        if (!encode(preview, *e)) return nullptr;
        previewEnc = std::move(e);
    }
    return previewEnc.get();
}

const Sam3People::Encoding *Sam3People::cropEncoding(const QImage &hiRes, const QRect &rect,
                                                     const QString &key)
{
    if (encKey != key) { previewEnc.reset(); crops.clear(); encKey = key; }
    for (auto it = crops.begin(); it != crops.end(); ++it)
        if (it->first == rect) {
            auto hit = std::move(*it);
            crops.erase(it);
            crops.push_back(std::move(hit));
            return crops.back().second.get();
        }
    while (int(crops.size()) >= kCropCapacity) crops.pop_front();
    auto e = std::make_unique<Encoding>();
    if (!encode(hiRes.copy(rect), *e)) return nullptr;
    crops.push_back({rect, std::move(e)});
    return crops.back().second.get();
}

bool Sam3People::cropPiece(const QImage &hiRes, const QRect &rect, const Phrase &p,
                           const QString &key, Piece &piece, bool &found)
{
    found = false;
    const Encoding *enc = cropEncoding(hiRes, rect, key);
    if (!enc) return false;
    std::vector<Instance> inst;
    float presence = 0.0f;
    if (!decode(*enc, p, inst, presence)) return false;
    bool any = false;
    for (const Instance &i : inst) any |= i.score > kCut;
    if (!any) return true;
    const std::vector<float> u = unite(inst, kCut);
    cv::Mat m(kMask, kMask, CV_32F, const_cast<float *>(u.data()));
    const cv::Mat crop = MaskModelUtil::rgb8(hiRes.copy(rect));
    const cv::Mat g = MaskModelUtil::luma(crop);
    const int radius = std::max(2, std::max(crop.cols, crop.rows) / 128);
    const cv::Mat r = MaskModelUtil::refine(m, g, radius, 1e-3);
    piece.rect = rect;
    piece.w = r.cols;
    piece.h = r.rows;
    piece.mask = MaskModelUtil::toVector(r);
    found = true;
    return true;
}

bool Sam3People::find(const QImage &preview, const QImage &hiRes, const QString &key,
                      Route route, const QString &text,
                      std::vector<float> &cov, int &w, int &h, QString *note)
{
    if (G::isLogger) G::log("Sam3People::find", text);
    if (!isLoaded() || preview.isNull()) return false;
    QString why;
    const Phrase *p = phrase(text, &why);
    if (!p) {
        if (note) *note = why;
        return false;
    }

    if (route == Route::Whole) {
        const Encoding *enc = previewEncoding(preview, key);
        if (!enc) return false;
        std::vector<Instance> inst;
        float presence = 0.0f;
        if (!decode(*enc, *p, inst, presence)) return false;
        int over = 0;
        for (const Instance &i : inst) over += i.score > kCut;
        const std::vector<float> u = unite(inst, kCut);
        cv::Mat m(kMask, kMask, CV_32F, const_cast<float *>(u.data()));
        const cv::Mat g = MaskModelUtil::luma(MaskModelUtil::rgb8(preview));
        const cv::Mat r = MaskModelUtil::refine(m, g, MaskModelUtil::refineRadius(g.cols), 1e-3);
        cov = MaskModelUtil::toVector(r);
        w = r.cols;
        h = r.rows;
        if (note) *note = QString("%1 found (presence %2)").arg(over).arg(double(presence), 0, 'f', 2);
        return true;
    }

    /* The cascades: faces on the preview, then crops of the high-resolution guide. */
    const QImage &big = hiRes.isNull() ? preview : hiRes;
    const int W = big.width(), H = big.height();
    const QRect all(0, 0, W, H);
    const Phrase *face = phrase("face");
    const Phrase *step = phrase(route == Route::Eye ? "eyes" : "mouth");
    if (!face || !step) {
        if (note) *note = "the phrase table lacks face, eyes or mouth";
        return false;
    }
    const Encoding *enc = previewEncoding(preview, key);
    if (!enc) return false;
    std::vector<Instance> faces;
    float presence = 0.0f;
    if (!decode(*enc, *face, faces, presence)) return false;
    /* Each face once: drop any overlapping a better one kept by more than half. */
    std::sort(faces.begin(), faces.end(),
              [](const Instance &a, const Instance &b) { return a.score > b.score; });
    std::vector<Instance> kept;
    for (Instance &f : faces) {
        if (f.score <= kCut) continue;
        bool dup = false;
        for (const Instance &k : kept) dup |= iou(k.box, f.box) > 0.5f;
        if (!dup) kept.push_back(std::move(f));
    }

    std::vector<Piece> pieces;
    for (const Instance &f : kept) {
        float fb[4];
        place(all, f.box, fb);
        const QRect fcrop = square(fb, 1.3, W, H, 256.0);
        const Encoding *fe = cropEncoding(big, fcrop, key);
        if (!fe) return false;
        std::vector<Instance> found;
        float pr = 0.0f;
        if (!decode(*fe, *step, found, pr)) return false;
        std::vector<std::pair<QRect, std::pair<float, float>>> parts;   // crop, rule
        if (route == Route::Eye) {
            const std::vector<float> merged = unite(found, kCut);
            std::vector<QRect> cs = components(merged, kMask, kCut);
            std::sort(cs.begin(), cs.end(), [](const QRect &a, const QRect &b) {
                return a.width() * a.height() > b.width() * b.height(); });
            if (cs.size() > 2) cs.resize(2);
            for (const QRect &c : cs) {
                const float cells[4] = {float(c.x()) / kMask, float(c.y()) / kMask,
                                        float(c.x() + c.width()) / kMask,
                                        float(c.y() + c.height()) / kMask};
                float eb[4];
                place(fcrop, cells, eb);
                parts.push_back({square(eb, 2.5, W, H, 96.0), {2.5f, 96.0f}});
            }
        }
        else {
            const Instance *best = nullptr;
            for (const Instance &m : found)
                if (m.score > kCut && (!best || m.score > best->score)) best = &m;
            if (best) {
                float mb[4];
                place(fcrop, best->box, mb);
                parts.push_back({square(mb, 1.8, W, H, 96.0), {1.8f, 96.0f}});
            }
        }
        for (const auto &part : parts) {
            Piece piece;
            bool got = false;
            if (!cropPiece(big, part.first, *p, key, piece, got)) return false;
            if (got) pieces.push_back(std::move(piece));
        }
    }

    /* Draw the pieces into a raster the size of the high-resolution guide, the most
       where they overlap. */
    w = W;
    h = H;
    cov.assign(size_t(W) * H, 0.0f);
    for (const Piece &pc : pieces) {
        cv::Mat m(pc.h, pc.w, CV_32F, const_cast<float *>(pc.mask.data()));
        cv::Mat r;
        cv::resize(m, r, cv::Size(pc.rect.width(), pc.rect.height()), 0, 0,
                   cv::INTER_LINEAR);
        for (int y = 0; y < r.rows; ++y) {
            const int yy = pc.rect.y() + y;
            if (yy < 0 || yy >= H) continue;
            const float *s = r.ptr<float>(y);
            float *d = cov.data() + size_t(yy) * W;
            for (int x = 0; x < r.cols; ++x) {
                const int xx = pc.rect.x() + x;
                if (xx >= 0 && xx < W) d[xx] = std::max(d[xx], s[x]);
            }
        }
    }
    if (note) *note = QString("%1 face(s), %2 piece(s)").arg(kept.size()).arg(pieces.size());
    return true;
}
