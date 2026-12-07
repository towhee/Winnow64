#include "ImageFormats/Raw/highlightfill.h"
#include "ImageFormats/Raw/highlightopposed.h"
#include "ImageFormats/Raw/rawimage.h"
#include <opencv2/core.hpp>
#include <QElapsedTimer>
#include <QFile>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>

/*
    The learned highlight fill (ported from greycard, its trial A2). See the header for the method, its sources and
    its license. Each function below is the greycard function of the same purpose
    (highlight_fill/<file>.rs, named at each), in its arithmetic order: f32 throughout
    unless a sum is stated f64, Rust's f32::max/min as fmaxf/fminf (which ignore a NaN
    the same way). Rows run in parallel only where each output is computed alone, so
    the result does not depend on the thread count.
*/

namespace HighlightFill {

namespace {

/* constants.rs */
constexpr float kFloor = 1.0f / 4096.0f;    // the log2 floor on luminance
constexpr float kAbMax = 0.5f;              // unit-luminance ab clamp at half size
constexpr uint16_t kReachHalf = 256;        // distance cap, half-size cells
constexpr int kRing = 12;                   // ring cells each region owns
constexpr uint16_t kCoreReach = 8;          // thin-core distance cap, half-size cells
constexpr float kThin = 4.0f;               // thin within this many full px of the band
constexpr float kOff = 4.0f;                // the rim's offset, full px
constexpr int kHarmIters = 300;             // Jacobi rounds at a quarter of half size
constexpr double kSigmaDepth = 3.0;         // the depth fields' normalized blur
constexpr double kSigmaMix = 2.0;           // the band-to-core hand-over

constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

/* net.rs ENCODER: (stride, dilation) of each 3x3 convolution. */
constexpr int kEncoder[5][2] = {{1, 1}, {2, 1}, {1, 2}, {2, 1}, {1, 2}};

constexpr size_t kTensorSize[16] = {
    16 * 5 * 9, 16, 32 * 16 * 9, 32, 32 * 32 * 9, 32, 32 * 32 * 9, 32, 32 * 32 * 9, 32,
    size_t(kHidden) * (kFeatures + kContext), kHidden, size_t(kHidden) * kHidden, kHidden,
    size_t(kOutputs) * kHidden, kOutputs};
const std::vector<uint32_t> kTensorShape[16] = {
    {16, 5, 3, 3}, {16}, {32, 16, 3, 3}, {32}, {32, 32, 3, 3}, {32}, {32, 32, 3, 3}, {32},
    {32, 32, 3, 3}, {32}, {kHidden, kFeatures + kContext}, {kHidden}, {kHidden, kHidden},
    {kHidden}, {kOutputs, kHidden}, {kOutputs}};

template <typename F>
void ParallelRows(int n, F &&f)
{
    if (n <= 0) return;
    cv::parallel_for_(cv::Range(0, n), [&](const cv::Range &r) {
        for (int i = r.start; i < r.end; ++i) f(i);
    });
}

/* ---- oklab.rs: Rec.2020 <-> Oklab, the oracle's float32 matrices by their bits. ---- */

inline float Bits(uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }

struct OklabTables {
    float luma[3], toLms[3][3], lmsToLab[3][3], fromLms[3][3], fromLab[3][3];
    OklabTables() {
        const uint32_t l[3] = {0x3e86809d, 0x3f2d9168, 0x3d72e48f};
        const uint32_t a[9] = {0x3f1de2ac, 0x3eb86c84, 0x3cbce218, 0x3e87be60, 0x3f22c654,
                               0x3dcad3dc, 0x3dccff1b, 0x3e50c87c, 0x3f322dfe};
        const uint32_t b[9] = {0x3e578152, 0x3f4b2a89, 0xbb856ece, 0x3ffd2f0e, 0xc01b6e0e,
                               0x3ee6b438, 0x3cd434b4, 0x3f4863bb, 0xbf4f0560};
        const uint32_t c[9] = {0x4008f533, 0xbf9f8b0c, 0x3dda0a80, 0xbf627da6, 0x400a725e,
                               0xbe8e97a1, 0xbd46ff19, 0xbee8ac92, 0x3fc0631d};
        const uint32_t d[9] = {0x3f7fffff, 0x3ecaecc9, 0x3e5cfbaa, 0x3f800000, 0xbdd8308b,
                               0xbd82c5fa, 0x3f800001, 0xbdb7437c, 0xbfa54f66};
        for (int i = 0; i < 3; ++i) {
            luma[i] = Bits(l[i]);
            for (int j = 0; j < 3; ++j) {
                toLms[i][j] = Bits(a[i * 3 + j]);
                lmsToLab[i][j] = Bits(b[i * 3 + j]);
                fromLms[i][j] = Bits(c[i * 3 + j]);
                fromLab[i][j] = Bits(d[i * 3 + j]);
            }
        }
    }
};
const OklabTables &Ok() { static const OklabTables t; return t; }

inline float Row(const float m[3], const float v[3]) { return (v[0] * m[0] + v[1] * m[1]) + v[2] * m[2]; }

inline float Luma(const float rgb[3]) { return Row(Ok().luma, rgb); }

inline float Root(float l)
{
    const float p = static_cast<float>(
        std::pow(static_cast<double>(std::fabs(l) + 1e-9f), static_cast<double>(1.0f / 3.0f)));
    return l > 0.0f ? p : (l < 0.0f ? -p : 0.0f);
}

inline void ToOklab(const float rgb[3], float out[3])
{
    const OklabTables &t = Ok();
    float lms[3];
    for (int i = 0; i < 3; ++i) lms[i] = Root(Row(t.toLms[i], rgb));
    for (int i = 0; i < 3; ++i) out[i] = Row(t.lmsToLab[i], lms);
}

inline void FromOklab(const float lab[3], float out[3])
{
    const OklabTables &t = Ok();
    float lms[3];
    for (int i = 0; i < 3; ++i) { const float l = Row(t.fromLab[i], lab); lms[i] = (l * l) * l; }
    for (int i = 0; i < 3; ++i) out[i] = Row(t.fromLms[i], lms);
}

/* ---- half.rs ---- */

inline float Finite(float v) { return std::isfinite(v) ? v : 0.0f; }

inline Cell MakeCell(int any, int core, int kh)
{
    const bool fa = any > 2;
    const bool fc = core > 2 && fa;
    Cell c;
    c.v = static_cast<uint8_t>(std::min(kh, 3) | (fa ? 4 : 0) | (fc ? 8 : 0));
    return c;
}

/* One half-size cell: the mean of its 2x2 (the last column/row repeated at an odd
   edge), with its counts. */
inline void HalfCell(const Source &x, const Codes &codes, int cx, int cy, float xh[3],
                     Cell &cell)
{
    const int xs[2] = {2 * cx, std::min(2 * cx + 1, x.width - 1)};
    const int ys[2] = {2 * cy, std::min(2 * cy + 1, x.height - 1)};
    float sum[3] = {0, 0, 0};
    int any = 0, core = 0, kh = 0;
    const int at[4][2] = {{ys[0], xs[0]}, {ys[0], xs[1]}, {ys[1], xs[0]}, {ys[1], xs[1]}};
    for (int n = 0; n < 4; ++n) {
        const std::array<float, 3> rgb = x.at(at[n][1], at[n][0]);
        for (int c = 0; c < 3; ++c) {
            const float v = Finite(rgb[c]);
            sum[c] = n == 0 ? v : sum[c] + v;
        }
        const int k = codes.at(at[n][1], at[n][0]);
        any += k > 0;
        core += k == 3;
        kh = std::max(kh, k);
    }
    for (int c = 0; c < 3; ++c) xh[c] = sum[c] / 4.0f;
    cell = MakeCell(any, core, kh);
}

inline void UnitAb(const float xh[3], std::array<float, 2> &ab, float &yh)
{
    yh = Luma(xh);
    const float y = std::fmax(yh, 1e-6f);
    const float u[3] = {xh[0] / y, xh[1] / y, xh[2] / y};
    float lab[3];
    ToOklab(u, lab);
    ab[0] = std::clamp(lab[1], -kAbMax, kAbMax);
    ab[1] = std::clamp(lab[2], -kAbMax, kAbMax);
}

inline float Ly(float yh) { return std::log2(std::fmax(yh, kFloor)); }

/* ---- regions.rs ---- */

uint32_t Find(std::vector<uint32_t> &p, uint32_t i)
{
    while (p[i] != i) {
        const uint32_t g = p[p[i]];
        p[i] = g;
        i = g;
    }
    return i;
}

/* 8-connected components; a region's id is its largest flat index plus one. */
void Labels(const std::vector<uint8_t> &mask, int w, int h, std::vector<uint32_t> &inv,
            std::vector<uint32_t> &ids)
{
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<uint32_t> &p = inv;
    p.assign(n, kNone);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (!mask[i]) continue;
            p[i] = static_cast<uint32_t>(i);
            auto join = [&](size_t j) {
                if (p[j] != kNone) {
                    const uint32_t r = Find(p, static_cast<uint32_t>(j));
                    if (r != i) p[r] = static_cast<uint32_t>(i);
                }
            };
            if (x > 0) join(i - 1);
            if (y > 0) {
                const size_t up = i - w;
                if (x > 0) join(up - 1);
                join(up);
                if (x + 1 < w) join(up + 1);
            }
        }
    ids.clear();
    bool outside = false;
    for (size_t i = 0; i < n && !outside; ++i) outside = !mask[i];
    if (outside) ids.push_back(0);
    for (size_t i = 0; i < n; ++i)
        if (p[i] == i) ids.push_back(static_cast<uint32_t>(i) + 1);
    uint32_t next = static_cast<uint32_t>(ids.size());
    for (size_t k = n; k-- > 0;) {
        const uint32_t q = p[k];
        if (q == kNone) p[k] = 0;
        else if (q == k) p[k] = --next;
        else p[k] = p[q];
    }
}

/* Chessboard distance to the nearest target cell, saturating at cap. */
std::vector<uint16_t> Chessboard(const std::vector<uint8_t> &target, int w, int h,
                                 uint16_t cap)
{
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<uint16_t> d(n);
    for (size_t i = 0; i < n; ++i) d[i] = target[i] ? 0 : cap;
    auto step = [cap](uint16_t v) {
        return static_cast<uint16_t>(std::min<int>(v + 1, cap));
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (d[i] == 0) continue;
            uint16_t m = d[i];
            if (x > 0) m = std::min(m, step(d[i - 1]));
            if (y > 0) {
                const size_t u = i - w;
                m = std::min(m, step(d[u]));
                if (x > 0) m = std::min(m, step(d[u - 1]));
                if (x + 1 < w) m = std::min(m, step(d[u + 1]));
            }
            d[i] = m;
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (d[i] == 0) continue;
            uint16_t m = d[i];
            if (x + 1 < w) m = std::min(m, step(d[i + 1]));
            if (y + 1 < h) {
                const size_t b = i + w;
                m = std::min(m, step(d[b]));
                if (x > 0) m = std::min(m, step(d[b - 1]));
                if (x + 1 < w) m = std::min(m, step(d[b + 1]));
            }
            d[i] = m;
        }
    return d;
}

/* The oracle's distance(mask, reach, step 2) * 2, in full-size px. */
std::vector<uint16_t> Distance(const std::vector<uint8_t> &inside, int w, int h,
                               uint16_t reach)
{
    std::vector<uint8_t> outside(inside.size());
    for (size_t i = 0; i < inside.size(); ++i) outside[i] = !inside[i];
    std::vector<uint16_t> d = Chessboard(outside, w, h, reach);
    for (uint16_t &v : d) {
        const int c = (v + 1) / 2 * 2;
        v = static_cast<uint16_t>(std::min<int>(c, reach) * 2);
    }
    return d;
}

/* Each region's ring: kRing steps grown out through the cells outside every region; a
   cell reached by two regions in one step takes the larger row. */
std::vector<uint32_t> Ring(const std::vector<uint8_t> &fa, const std::vector<uint32_t> &inv,
                           int w, int h, int steps)
{
    const size_t n = static_cast<size_t>(w) * h;
    std::vector<uint32_t> owner(n, 0);
    std::vector<uint8_t> when(n, 0xFF);
    auto neighbors = [&](size_t i, auto &&f) {
        const int x = static_cast<int>(i % w), y = static_cast<int>(i / w);
        for (int ny = std::max(y - 1, 0); ny < std::min(y + 2, h); ++ny)
            for (int nx = std::max(x - 1, 0); nx < std::min(x + 2, w); ++nx) {
                const size_t j = static_cast<size_t>(ny) * w + nx;
                if (j != i) f(j);
            }
    };
    std::vector<size_t> front, next;
    for (size_t i = 0; i < n; ++i) {
        if (!fa[i]) continue;
        bool edge = false;
        neighbors(i, [&](size_t j) { edge = edge || !fa[j]; });
        if (edge) front.push_back(i);
    }
    for (int t = 1; t <= steps; ++t) {
        if (front.empty()) break;
        const uint8_t stamp = static_cast<uint8_t>(t);
        for (size_t i : front) {
            const uint32_t own = fa[i] ? inv[i] : owner[i];
            neighbors(i, [&](size_t j) {
                if (fa[j]) return;
                if (when[j] == 0xFF) {
                    when[j] = stamp;
                    owner[j] = own;
                    next.push_back(j);
                } else if (when[j] == stamp && own > owner[j]) {
                    owner[j] = own;
                }
            });
        }
        std::swap(front, next);
        next.clear();
    }
    return owner;
}

/* ---- harmonic.rs ---- */

/* torch's bilinear resize source pair, align_corners false. */
struct Pair {
    int i0, i1;
    float w0, w1;
};
inline Pair SourcePair(int dst, int nIn, float scale)
{
    const float src = std::fmax((static_cast<float>(dst) + 0.5f) * scale - 0.5f, 0.0f);
    const int i0 = std::min(static_cast<int>(std::floor(src)), nIn - 1);
    const float l1 = std::clamp(src - static_cast<float>(i0), 0.0f, 1.0f);
    const int i1 = i0 < nIn - 1 ? i0 + 1 : i0;
    return {i0, i1, 1.0f - l1, l1};
}

Harmonic HarmonicStart(const std::vector<std::array<float, 2>> &abh,
                       const std::vector<uint8_t> &fixed, int wh, int hh)
{
    Harmonic h;
    h.width = wh / 4;
    h.height = hh / 4;
    const size_t n = static_cast<size_t>(h.width) * h.height;
    h.known.assign(n, 0);
    h.val.assign(n, {0.0f, 0.0f});
    double sum[2] = {0, 0};
    uint64_t count = 0;
    for (int qy = 0; qy < h.height; ++qy)
        for (int qx = 0; qx < h.width; ++qx) {
            float q[2] = {0, 0};
            uint32_t k = 0;
            for (int y = 4 * qy; y < 4 * qy + 4; ++y)
                for (int x = 4 * qx; x < 4 * qx + 4; ++x) {
                    const size_t i = static_cast<size_t>(y) * wh + x;
                    const float f = fixed[i] ? 1.0f : 0.0f;
                    q[0] += abh[i][0] * f;
                    q[1] += abh[i][1] * f;
                    k += fixed[i] ? 1 : 0;
                }
            const float fq = static_cast<float>(k) / 16.0f;
            const size_t j = static_cast<size_t>(qy) * h.width + qx;
            h.known[j] = fq > 0.25f;
            for (int c = 0; c < 2; ++c) h.val[j][c] = (q[c] / 16.0f) / std::fmax(fq, 1e-6f);
            if (h.known[j]) {
                sum[0] += h.val[j][0];
                sum[1] += h.val[j][1];
                ++count;
            }
        }
    const float denom = static_cast<float>(std::max<uint64_t>(count, 1));
    const std::array<float, 2> mean = {static_cast<float>(sum[0]) / denom,
                                       static_cast<float>(sum[1]) / denom};
    h.cur.resize(n);
    for (size_t j = 0; j < n; ++j) h.cur[j] = h.known[j] ? h.val[j] : mean;
    return h;
}

void HarmonicIterate(Harmonic &h, int iters)
{
    const int w = h.width, ht = h.height;
    if (w == 0 || ht == 0) return;
    std::vector<std::array<float, 2>> next = h.cur;
    for (int it = 0; it < iters; ++it) {
        const std::vector<std::array<float, 2>> &cur = h.cur;
        ParallelRows(ht, [&](int y) {
            const int ys[3] = {std::max(y - 1, 0), y, std::min(y + 1, ht - 1)};
            for (int x = 0; x < w; ++x) {
                const size_t i = static_cast<size_t>(y) * w + x;
                if (h.known[i]) { next[i] = h.val[i]; continue; }
                const int xs[3] = {std::max(x - 1, 0), x, std::min(x + 1, w - 1)};
                float s[2] = {0, 0};
                for (int yy : ys)
                    for (int xx : xs) {
                        const std::array<float, 2> &v = cur[static_cast<size_t>(yy) * w + xx];
                        s[0] += v[0];
                        s[1] += v[1];
                    }
                next[i] = {s[0] / 9.0f, s[1] / 9.0f};
            }
        });
        std::swap(h.cur, next);
    }
}

/* ---- net.rs ---- */

inline float Gelu(float x)
{
    return x * 0.5f * (1.0f + std::erf(x * 0.70710678118654752440f));
}

void Linear(const Weights::Layer &layer, const float *input, int nIn, float *out, int nOut)
{
    for (int o = 0; o < nOut; ++o) {
        const float *row = layer.weight.data() + static_cast<size_t>(o) * nIn;
        float acc = 0.0f;
        for (int k = 0; k < nIn; ++k) acc += row[k] * input[k];
        out[o] = acc + layer.bias[o];
    }
}

/* The outputs o in [0, nOut) whose input o*stride + off lies in [0, nIn). */
inline void Valid(int nOut, int nIn, int stride, int off, int &lo, int &hi)
{
    const int l = off >= 0 ? 0 : (-off + stride - 1) / stride;
    const int room = nIn - off;
    const int u = room <= 0 ? 0 : (room + stride - 1) / stride;
    lo = std::min(l, nOut);
    hi = std::min(u, nOut);
}

/* A 3x3 convolution padded by its dilation with zeros, then GELU; channels first. */
std::vector<float> Conv3(const Weights::Layer &layer, const std::vector<float> &x, int h,
                         int w, int stride, int dilation, int &oh, int &ow)
{
    const int cin = static_cast<int>(x.size() / (static_cast<size_t>(h) * w));
    const int pad = dilation;
    oh = (h + 2 * pad - 2 * dilation - 1) / stride + 1;
    ow = (w + 2 * pad - 2 * dilation - 1) / stride + 1;
    const int cout = static_cast<int>(layer.bias.size());
    const size_t plane = static_cast<size_t>(oh) * ow;
    std::vector<float> out(cout * plane, 0.0f);
    const int OH = oh, OW = ow;
    ParallelRows(cout, [&](int oc) {
        float *dst = out.data() + oc * plane;
        const float *kernel = layer.weight.data() + static_cast<size_t>(oc) * cin * 9;
        for (int ic = 0; ic < cin; ++ic) {
            const float *src = x.data() + static_cast<size_t>(ic) * h * w;
            for (int ky = 0; ky < 3; ++ky) {
                const int offy = ky * dilation - pad;
                for (int kx = 0; kx < 3; ++kx) {
                    const int offx = kx * dilation - pad;
                    const float k = kernel[ic * 9 + ky * 3 + kx];
                    int x0, x1, y0, y1;
                    Valid(OW, w, stride, offx, x0, x1);
                    Valid(OH, h, stride, offy, y0, y1);
                    for (int oy = y0; oy < y1; ++oy) {
                        const int iy = oy * stride + offy;
                        const float *row = src + static_cast<size_t>(iy) * w;
                        float *orow = dst + static_cast<size_t>(oy) * OW;
                        for (int ox = x0; ox < x1; ++ox)
                            orow[ox] += k * row[ox * stride + offx];
                    }
                }
            }
        }
        const float b = layer.bias[oc];
        for (size_t i = 0; i < plane; ++i) dst[i] = Gelu(dst[i] + b);
    });
    return out;
}

/* ---- blur.rs ---- */

std::vector<float> Kernel(double sigma)
{
    const long r = static_cast<long>(3.0 * sigma);
    const float s = static_cast<float>(sigma);
    std::vector<float> k;
    for (long t = -r; t <= r; ++t) {
        const float u = static_cast<float>(t) / s;
        k.push_back(std::exp(-0.5f * (u * u)));
    }
    float total = 0.0f;
    for (float v : k) total += v;
    for (float &v : k) v /= total;
    return k;
}

inline double Sg(double sigma) { return std::max(0.5, sigma); }

std::vector<float> Blur(const std::vector<float> &v, int w, int h, double sigma)
{
    const std::vector<float> k = Kernel(Sg(sigma));
    const int r = static_cast<int>(k.size() / 2);
    std::vector<float> across(v.size(), 0.0f);
    if (w == 0 || h == 0) return across;
    auto clampi = [](int i, int n) { return std::clamp(i, 0, n - 1); };
    ParallelRows(h, [&](int y) {
        const float *row = v.data() + static_cast<size_t>(y) * w;
        float *out = across.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            float s = 0.0f;
            for (size_t j = 0; j < k.size(); ++j)
                s += row[clampi(x + static_cast<int>(j) - r, w)] * k[j];
            out[x] = s;
        }
    });
    std::vector<float> out(v.size(), 0.0f);
    ParallelRows(h, [&](int y) {
        float *o = out.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            float s = 0.0f;
            for (size_t j = 0; j < k.size(); ++j)
                s += across[static_cast<size_t>(clampi(y + static_cast<int>(j) - r, h)) * w + x]
                     * k[j];
            o[x] = s;
        }
    });
    return out;
}

/* blurN(v, m) = blur(v.m, 3) / max(blur(m, 3), 1e-3) . m */
std::vector<float> BlurNormalized(const std::vector<float> &v, const std::vector<uint8_t> &m,
                                  int w, int h)
{
    std::vector<float> vm(v.size()), mf(v.size());
    for (size_t i = 0; i < v.size(); ++i) {
        mf[i] = m[i] ? 1.0f : 0.0f;
        vm[i] = v[i] * mf[i];
    }
    std::vector<float> top = Blur(vm, w, h, kSigmaDepth);
    const std::vector<float> bottom = Blur(mf, w, h, kSigmaDepth);
    for (size_t i = 0; i < top.size(); ++i) top[i] = top[i] / std::fmax(bottom[i], 1e-3f) * mf[i];
    return top;
}

/* ---- synthesis.rs ---- */

inline float Sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

inline float Smoothstep01(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* The look at scale f, rounded as SPEC's "Precision with an arbitrary f". */
struct Scaled {
    bool wide = false;          // the gain's own hand-over blur runs (sigma != 2)
    double gainSigma = 0;
    float tieLo = 0, tieDen = 0, boost = 0, whiten = 0;
    bool hasReach = false;
    float gateLo = 0, gateHi = 0;
    int nearCells = 0;          // cells
    Scaled(const Look &look, double f) {
        const double sigma = std::max(look.gainSigma / f, 1.0);
        wide = sigma != kSigmaMix;
        gainSigma = sigma;
        const double lo = look.depthTie[0] / f, hi = look.depthTie[1] / f;
        tieLo = static_cast<float>(lo);
        tieDen = static_cast<float>(hi - lo);
        boost = static_cast<float>(look.coreBoost - 1.0);
        whiten = static_cast<float>(look.coreWhiten);
        hasReach = look.hasReach;
        if (hasReach) {
            gateLo = static_cast<float>(look.reach.gate[0] / f);
            gateHi = static_cast<float>(look.reach.gate[1] / f);
            nearCells = look.reach.nearPx > 0
                       ? static_cast<int>(std::round(look.reach.nearPx / f / 2.0)) : 0;
        }
    }
    float Gate(float depth0) const {
        if (depth0 >= gateHi) return 0.0f;
        if (depth0 <= gateLo) return 1.0f;
        return 1.0f - Smoothstep01((depth0 - gateLo) / (gateHi - gateLo));
    }
};

int Radius(double sigma) { return static_cast<int>(3.0 * Sg(sigma)); }

struct Window {
    int x0, y0, width, height;
    size_t Grid(size_t j, int wh) const {
        return static_cast<size_t>(y0 + static_cast<int>(j / width)) * wh + x0
               + static_cast<int>(j % width);
    }
};

struct Bounds {
    int x0, y0, x1, y1;
    Bounds Union(const Bounds &o) const {
        return {std::min(x0, o.x0), std::min(y0, o.y0), std::max(x1, o.x1), std::max(y1, o.y1)};
    }
};

size_t RootOf(std::vector<size_t> &parent, size_t i)
{
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

/* The windows the synthesis runs on: regions clustered while their boxes come within
   reach cells, each cluster's box widened by one cell. greycard's windows() says why
   that is the whole grid's result to the bit. */
std::vector<Window> Windows(const Analysis &a, int reach)
{
    const int wh = a.halfWidth, hh = a.halfHeight;
    std::vector<std::optional<Bounds>> boxSlots(a.regions.size());
    for (size_t i = 0; i < a.cells.size(); ++i) {
        if (!a.cells[i].fa()) continue;
        const int x = static_cast<int>(i % wh), y = static_cast<int>(i / wh);
        const Bounds b{x, y, x, y};
        std::optional<Bounds> &s = boxSlots[a.inv[i]];
        s = s ? s->Union(b) : b;
    }
    std::vector<Bounds> boxes;
    for (const auto &s : boxSlots) if (s) boxes.push_back(*s);
    auto order = [](const Bounds &l, const Bounds &r) {
        return l.y0 != r.y0 ? l.y0 < r.y0 : l.x0 < r.x0;
    };
    for (;;) {
        std::stable_sort(boxes.begin(), boxes.end(), order);
        std::vector<size_t> parent(boxes.size());
        for (size_t i = 0; i < parent.size(); ++i) parent[i] = i;
        std::vector<size_t> active;
        for (size_t i = 0; i < boxes.size(); ++i) {
            const Bounds &b = boxes[i];
            active.erase(std::remove_if(active.begin(), active.end(), [&](size_t k) {
                             return boxes[k].y1 + reach < b.y0;
                         }), active.end());
            for (size_t k : active) {
                const Bounds &o = boxes[k];
                if (o.x0 <= b.x1 + reach && b.x0 <= o.x1 + reach) {
                    const size_t ri = RootOf(parent, i), rk = RootOf(parent, k);
                    parent[std::max(ri, rk)] = std::min(ri, rk);
                }
            }
            active.push_back(i);
        }
        std::vector<std::optional<Bounds>> merged(boxes.size());
        for (size_t i = 0; i < boxes.size(); ++i) {
            const size_t r = RootOf(parent, i);
            merged[r] = merged[r] ? merged[r]->Union(boxes[i]) : boxes[i];
        }
        std::vector<Bounds> next;
        for (const auto &m : merged) if (m) next.push_back(*m);
        const bool done = next.size() == boxes.size();
        boxes = std::move(next);
        if (done) break;
    }
    std::stable_sort(boxes.begin(), boxes.end(), order);
    std::vector<Window> out;
    for (const Bounds &b : boxes) {
        const int x0 = std::max(b.x0 - 1, 0), y0 = std::max(b.y0 - 1, 0);
        const int x1 = std::min(b.x1 + 1, wh - 1), y1 = std::min(b.y1 + 1, hh - 1);
        out.push_back({x0, y0, x1 + 1 - x0, y1 + 1 - y0});
    }
    return out;
}

/* One window's blurred planes. */
struct Planes {
    Window w;
    std::vector<float> dd, dc, mixBlur, mixgBlur;
};

Planes MakePlanes(const Analysis &a, const Scaled &look, const std::vector<float> &off,
                  const Window &w)
{
    const size_t n = static_cast<size_t>(w.width) * w.height;
    std::vector<uint8_t> fa(n), fc(n);
    std::vector<float> vd(n), vc(n), fcf(n);
    for (size_t j = 0; j < n; ++j) {
        const size_t i = w.Grid(j, a.halfWidth);
        fa[j] = a.cells[i].fa();
        fc[j] = a.cells[i].fc();
        const float o = off[a.inv[i]];
        vd[j] = std::fmax(static_cast<float>(a.d0[i]) - o, 0.0f);
        vc[j] = std::fmax(static_cast<float>(a.dc0[i]) - o, 0.0f);
        fcf[j] = fc[j] ? 1.0f : 0.0f;
    }
    Planes p;
    p.w = w;
    p.dd = BlurNormalized(vd, fa, w.width, w.height);
    p.dc = BlurNormalized(vc, fc, w.width, w.height);
    p.mixBlur = Blur(fcf, w.width, w.height, kSigmaMix);
    if (look.wide) p.mixgBlur = Blur(fcf, w.width, w.height, look.gainSigma);
    return p;
}

/* The smallest value within r of each cell along each line, past the ends reading 1
   (van Herk / Gil-Werman). */
std::vector<float> MinLines(const std::vector<float> &v, int width, int height, int r)
{
    std::vector<float> out(v.size(), 0.0f);
    const int k = 2 * r + 1;
    ParallelRows(height, [&](int y) {
        const float *line = v.data() + static_cast<size_t>(y) * width;
        const int n = width + 2 * r;
        auto at = [&](int i) { return (i < r || i >= r + width) ? 1.0f : line[i - r]; };
        std::vector<float> g(n), hh(n);
        for (int i = 0; i < n; ++i) g[i] = i % k == 0 ? at(i) : std::fmin(g[i - 1], at(i));
        for (int i = n - 1; i >= 0; --i)
            hh[i] = (i % k == k - 1 || i == n - 1) ? at(i) : std::fmin(hh[i + 1], at(i));
        float *o = out.data() + static_cast<size_t>(y) * width;
        for (int x = 0; x < width; ++x) o[x] = std::fmin(hh[x], g[x + 2 * r]);
    });
    return out;
}

std::vector<float> Transpose(const std::vector<float> &v, int width, int height)
{
    std::vector<float> out(v.size());
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            out[static_cast<size_t>(x) * height + y] = v[static_cast<size_t>(y) * width + x];
    return out;
}

/* hl-2's shared gates: each row takes the smallest gate of any region with an fa cell
   within near cells (chessboard) of one of its own. */
std::vector<float> SharedGates(const Analysis &a, const std::vector<float> &gate, int nearCells)
{
    const int wh = a.halfWidth, hh = a.halfHeight;
    bool allOne = true;
    for (float g : gate) allOne = allOne && g >= 1.0f;
    if (nearCells == 0 || allOne) return gate;
    std::vector<float> field(a.cells.size());
    for (size_t i = 0; i < field.size(); ++i)
        field[i] = a.cells[i].fa() ? gate[a.inv[i]] : 1.0f;
    const std::vector<float> rows = MinLines(field, wh, hh, nearCells);
    const std::vector<float> t = Transpose(rows, wh, hh);
    const std::vector<float> spread = Transpose(MinLines(t, hh, wh, nearCells), hh, wh);
    std::vector<float> shared = gate;
    for (size_t i = 0; i < spread.size(); ++i)
        if (a.cells[i].fa()) shared[a.inv[i]] = std::fmin(shared[a.inv[i]], spread[i]);
    return shared;
}

struct Tables {
    std::vector<float> off, depth, cdepth, tie, gate;
    std::vector<Params> params;
    Tables(const Analysis &a, const Scaled &look) {
        const size_t n = a.regions.size();
        gate.resize(n);
        for (size_t r = 0; r < n; ++r)
            gate[r] = look.hasReach ? look.Gate(a.regions[r].depth0) : 1.0f;
        if (look.hasReach && look.nearCells > 0) gate = SharedGates(a, gate, look.nearCells);
        off.resize(n);
        for (size_t r = 0; r < n; ++r) off[r] = std::fmin(kOff, 0.5f * a.regions[r].depth0);
        depth.assign(n, 0.0f);
        cdepth.assign(n, 0.0f);
        params.assign(n, Params());
        tie.assign(n, 0.0f);
    }
    void Settle(size_t r, const std::vector<std::array<float, kOutputs>> &outputs,
                const Scaled &look) {
        const float d = std::fmax(depth[r], 1.0f), c = std::fmax(cdepth[r], 1.0f);
        params[r] = Params::Make(outputs[r], d, c);
        tie[r] = std::clamp((c - look.tieLo) / look.tieDen, 0.0f, 1.0f);
    }
    bool AnyOpen(const Analysis &a, const Window &w) const {
        for (int y = 0; y < w.height; ++y)
            for (int x = 0; x < w.width; ++x) {
                const size_t i = static_cast<size_t>(w.y0 + y) * a.halfWidth + w.x0 + x;
                if (a.cells[i].fa() && gate[a.inv[i]] > 0.0f) return true;
            }
        return false;
    }
    void Absorb(const Analysis &a, const Planes &p,
                const std::vector<std::array<float, kOutputs>> &outputs, const Scaled &look) {
        std::vector<size_t> rows;
        for (size_t j = 0; j < p.dd.size(); ++j) {
            const size_t i = p.w.Grid(j, a.halfWidth);
            if (!a.cells[i].fa()) continue;
            const size_t r = a.inv[i];
            depth[r] = std::fmax(depth[r], p.dd[j]);
            cdepth[r] = std::fmax(cdepth[r], p.dc[j]);
            rows.push_back(r);
        }
        std::sort(rows.begin(), rows.end());
        rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
        for (size_t r : rows) Settle(r, outputs, look);
    }
};

inline float HandOver(float blurred, float fa, bool fc)
{
    const float m = std::clamp(blurred * fa, 0.0f, 1.0f);
    return fc ? std::fmax(m, 0.5f) : m;
}

/* Grid cell i's gain and ab offset (an fa cell of window p, index j). */
std::array<float, 3> CellValue(const Analysis &a, const Scaled &look, const Tables &t,
                               const Planes &pl, size_t j, size_t i, float &weight)
{
    const Cell cell = a.cells[i];
    const float fb = cell.fa() ? 1.0f : 0.0f;
    const bool fc = cell.fc();
    const size_t r = a.inv[i];
    const Params &p = t.params[r];
    const float dd = pl.dd[j], dc = pl.dc[j], mixBlur = pl.mixBlur[j];
    weight = look.hasReach ? t.gate[r] : 1.0f;
    const float s = (1.0f - std::exp(-dd / p.l)) * fb;
    const float mix = HandOver(mixBlur, fb, fc);
    const float mixg = look.wide ? HandOver(pl.mixgBlur[j], fb, fc) : mix;
    const float gainBand = p.h * s * (mixg + (1.0f - mixg) * p.betaB);
    const float cdepth = std::fmax(t.cdepth[r], 1.0f);
    const float s2 = std::log1p(dc / p.l2) / std::log1p(cdepth / p.l2);
    const float tie = t.tie[r];
    const float gain = gainBand + mix * p.h2 * s2 * (1.0f + look.boost * tie);
    const Region &region = a.regions[r];
    const std::array<float, 2> &bigA = a.abh[i];
    const int wh = a.halfWidth;
    const std::array<float, 2> harm =
        a.harmonic.At(static_cast<int>(i % wh), static_cast<int>(i / wh), wh, a.halfHeight);
    const float hasBand = region.cbn > 0 ? 1.0f : 0.0f;
    const float hasRim = region.cbr > 0 ? 1.0f : 0.0f;
    const float bandAb[2] = {region.an * p.kappa, region.bn * p.kappa};
    const float rimAb[2] = {region.ar * p.kappaR, region.br * p.kappaR};
    const float cmix = fc ? 1.0f : mix;
    const float keep = 1.0f - look.whiten * mix * s2 * tie;
    std::array<float, 3> out;
    out[0] = gain * weight;
    for (int c = 0; c < 2; ++c) {
        const float core = p.beta * (harm[c] - bigA[c])
                           + hasBand * p.gamma * (bandAb[c] - bigA[c]) + p.c[c] * s;
        const float band = hasRim * p.gammaR * (rimAb[c] - bigA[c]) * s;
        const float mixed = (core * cmix + band * (1.0f - cmix)) * fb;
        out[1 + c] = ((bigA[c] + mixed) * keep - bigA[c]) * fb * weight;
    }
    return out;
}

void WriteWindow(const Analysis &a, const Scaled &look, const Tables &t, const Planes &p,
                 Fields &fields)
{
    const Window &w = p.w;
    const int wh = a.halfWidth;
    const int tx0 = w.x0 / kTile, tx1 = (w.x0 + w.width - 1) / kTile;
    const int ty0 = w.y0 / kTile, ty1 = (w.y0 + w.height - 1) / kTile;
    const int rowsN = ty1 - ty0 + 1;
    std::vector<std::vector<std::pair<int, std::vector<std::array<float, 3>>>>> tiles(rowsN);
    ParallelRows(rowsN, [&](int k) {
        const int ty = ty0 + k;
        for (int tx = tx0; tx <= tx1; ++tx) {
            std::vector<std::array<float, 3>> tile(kTile * kTile, {0.0f, 0.0f, 0.0f});
            bool any = false;
            const int ya = std::max(ty * kTile, w.y0), yb = std::min((ty + 1) * kTile, w.y0 + w.height);
            const int xa = std::max(tx * kTile, w.x0), xb = std::min((tx + 1) * kTile, w.x0 + w.width);
            for (int y = ya; y < yb; ++y)
                for (int x = xa; x < xb; ++x) {
                    const size_t i = static_cast<size_t>(y) * wh + x;
                    if (!a.cells[i].fa()) continue;
                    const size_t j = static_cast<size_t>(y - w.y0) * w.width + (x - w.x0);
                    float weight = 1.0f;
                    const std::array<float, 3> v = CellValue(a, look, t, p, j, i, weight);
                    if (weight == 0.0f) continue;
                    any = any || v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f;
                    tile[(y - ty * kTile) * kTile + (x - tx * kTile)] = v;
                }
            if (any) tiles[k].emplace_back(tx, std::move(tile));
        }
    });
    for (int k = 0; k < rowsN; ++k)
        for (const auto &tt : tiles[k]) fields.Merge(tt.first, ty0 + k, tt.second);
}

/* Matrix helpers for the camera path. */
bool Invert(const float m[3][3], float out[3][3])
{
    double a[3][3];
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) a[r][c] = m[r][c];
    auto cof = [&](int r, int c) {
        const int r0 = (r + 1) % 3, r1 = (r + 2) % 3, c0 = (c + 1) % 3, c1 = (c + 2) % 3;
        return a[r0][c0] * a[r1][c1] - a[r0][c1] * a[r1][c0];
    };
    const double det = a[0][0] * cof(0, 0) + a[0][1] * cof(0, 1) + a[0][2] * cof(0, 2);
    if (det == 0.0 || !std::isfinite(det)) return false;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            out[r][c] = static_cast<float>(cof(c, r) / det);
            if (!std::isfinite(out[r][c])) return false;
        }
    return true;
}

} // namespace

/* ---- public ---- */

const char *const kTensorNames[16] = {
    "ctx.net.0.weight", "ctx.net.0.bias", "ctx.net.2.weight", "ctx.net.2.bias",
    "ctx.net.4.weight", "ctx.net.4.bias", "ctx.net.6.weight", "ctx.net.6.bias",
    "ctx.net.8.weight", "ctx.net.8.bias", "mlp.0.weight",     "mlp.0.bias",
    "mlp.2.weight",     "mlp.2.bias",     "mlp.4.weight",     "mlp.4.bias"};

Look Hl1() { return Look(); }

Look Hl2()
{
    Look l;
    l.hasReach = true;
    return l;
}

bool Weights::FromTensors(std::vector<std::vector<float>> t, Weights &out, std::string *err)
{
    if (t.size() != 16) {
        if (err) *err = "expected 16 tensors";
        return false;
    }
    for (size_t i = 0; i < 16; ++i) {
        if (t[i].size() != kTensorSize[i]) {
            if (err) *err = std::string("tensor ") + kTensorNames[i] + " has the wrong length";
            return false;
        }
        for (float v : t[i])
            if (!std::isfinite(v)) {
                if (err) *err = std::string("tensor ") + kTensorNames[i] + " is not finite";
                return false;
            }
    }
    for (int l = 0; l < 8; ++l) {
        Layer &layer = l < 5 ? out.encoder[l] : out.mlp[l - 5];
        layer.weight = std::move(t[2 * l]);
        layer.bias = std::move(t[2 * l + 1]);
    }
    return true;
}

bool Weights::FromBlob(const unsigned char *b, size_t n, Weights &out, std::string *err)
{
    size_t at = 0;
    auto fail = [err](const char *why) { if (err) *err = why; return false; };
    auto take = [&](size_t k) -> const unsigned char * {
        if (k > n - at) return nullptr;
        const unsigned char *p = b + at;
        at += k;
        return p;
    };
    auto u32 = [](const unsigned char *p) {
        return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    };
    const unsigned char *magic = take(8);
    if (!magic || std::memcmp(magic, "GCHLFILL", 8) != 0) return fail("not highlight fill weights");
    const unsigned char *v = take(4);
    if (!v || u32(v) != 1) return fail("unknown highlight fill weights format");
    const unsigned char *c = take(4);
    if (!c || u32(c) != 16) return fail("the highlight fill weights claim another tensor count");
    std::vector<std::vector<float>> tensors(16);
    for (int i = 0; i < 16; ++i) {
        const unsigned char *l = take(2);
        if (!l) return fail("the highlight fill weights end early");
        const size_t len = size_t(l[0]) | size_t(l[1]) << 8;
        const unsigned char *name = take(len);
        if (!name || len != std::strlen(kTensorNames[i])
            || std::memcmp(name, kTensorNames[i], len) != 0)
            return fail("a highlight fill tensor is missing or out of order");
        const unsigned char *nd = take(1);
        if (!nd || nd[0] != kTensorShape[i].size()) return fail("a tensor's shape is wrong");
        for (uint32_t d : kTensorShape[i]) {
            const unsigned char *p = take(4);
            if (!p || u32(p) != d) return fail("a tensor's shape is wrong");
        }
        const unsigned char *data = take(4 * kTensorSize[i]);
        if (!data) return fail("the highlight fill weights end early");
        tensors[i].resize(kTensorSize[i]);
        for (size_t k = 0; k < kTensorSize[i]; ++k) {
            const uint32_t bits = u32(data + 4 * k);
            std::memcpy(&tensors[i][k], &bits, 4);
        }
    }
    if (at != n) return fail("bytes after the highlight fill weights' last tensor");
    return FromTensors(std::move(tensors), out, err);
}

size_t Weights::Parameters() const
{
    size_t n = 0;
    for (const Layer &l : encoder) n += l.weight.size() + l.bias.size();
    for (const Layer &l : mlp) n += l.weight.size() + l.bias.size();
    return n;
}

const Weights *BuiltIn()
{
    static Weights w;
    static bool ok = false;
    static std::once_flag once;
    std::call_once(once, [] {
        QFile f(":/highlightfill/hl-1.bin");
        if (!f.open(QIODevice::ReadOnly)) return;
        const QByteArray bytes = f.readAll();
        ok = Weights::FromBlob(reinterpret_cast<const unsigned char *>(bytes.constData()),
                               static_cast<size_t>(bytes.size()), w);
    });
    return ok ? &w : nullptr;
}

Codes MosaicCodes(const RawImage &raw, const float level[3], bool *anyClipped)
{
    Codes out;
    if (anyClipped) *anyClipped = false;
    int colors[4];
    if (!raw.isValid() || raw.white == 0 || !HighlightOpposed::BayerColors(raw.pattern, colors))
        return out;
    const int W = raw.width, H = raw.height;
    const int cw = (W + 1) / 2, ch = (H + 1) / 2;
    /* Opposed's test, cfa * wb / white >= wb * level * kClipMagic, with wb taken out. */
    float lim[3];
    for (int c = 0; c < 3; ++c)
        lim[c] = level[c] * HighlightOpposed::kClipMagic * static_cast<float>(raw.white);
    out.width = W;
    out.height = H;
    out.cell = 2;
    out.cellsWide = cw;
    out.data.assign(static_cast<size_t>(cw) * ch, 0);
    std::vector<uint8_t> rowAny(ch, 0);
    ParallelRows(ch, [&](int cy) {
        uint8_t *row = out.data.data() + static_cast<size_t>(cy) * cw;
        for (int y = 2 * cy; y < std::min(2 * cy + 2, H); ++y) {
            const uint16_t *line = raw.cfa.data() + static_cast<size_t>(y) * W;
            for (int x = 0; x < W; ++x) {
                const int c = colors[((y & 1) << 1) | (x & 1)];
                if (static_cast<float>(line[x]) >= lim[c]) row[x / 2] |= uint8_t(1u << c);
            }
        }
        bool any = false;
        for (int x = 0; x < cw; ++x) {
            const uint8_t bits = row[x];
            row[x] = static_cast<uint8_t>((bits & 1) + ((bits >> 1) & 1) + ((bits >> 2) & 1));
            any = any || row[x];
        }
        rowAny[cy] = any;
    });
    bool any = false;
    for (uint8_t a : rowAny) any = any || a;
    if (anyClipped) *anyClipped = any;
    if (!any) out = Codes();
    return out;
}

std::array<float, kFeatures> Region::Features(const float clips[3]) const
{
    const float tot = static_cast<float>(std::max<uint64_t>(cbr + cb1 + cb2 + ccore, 1));
    const float top = cb2 > 0 ? yb2 : (cb1 > 0 ? yb1 : ybr);
    const float rise = (cbr > 0 && cb1 + cb2 > 0) ? top - ybr : 0.0f;
    return {std::log2(std::fmax(static_cast<float>(area), 1.0f)) / 16.0f,
            std::log2(std::fmax(depth0, 1.0f)) / 8.0f,
            ybr / 4.0f, yb1 / 4.0f, yb2 / 4.0f, rise,
            static_cast<float>(cbr) / tot, static_cast<float>(cb1) / tot,
            static_cast<float>(cb2) / tot, static_cast<float>(ccore) / tot,
            ar * 10.0f, br * 10.0f, an * 10.0f, bn * 10.0f,
            std::sqrt(an * an + bn * bn) * 10.0f, std::sqrt(ar * ar + br * br) * 10.0f,
            thin, clips[0], clips[1], clips[2]};
}

std::array<float, 2> Harmonic::At(int x, int y, int wh, int hh) const
{
    if (width == 0 || height == 0) return {0.0f, 0.0f};
    const Pair py = SourcePair(y, height, static_cast<float>(height) / static_cast<float>(hh));
    const Pair px = SourcePair(x, width, static_cast<float>(width) / static_cast<float>(wh));
    auto v = [&](int yy, int xx) { return cur[static_cast<size_t>(yy) * width + xx]; };
    std::array<float, 2> out;
    for (int c = 0; c < 2; ++c) {
        const float top = v(py.i0, px.i0)[c] * px.w0 + v(py.i0, px.i1)[c] * px.w1;
        const float bottom = v(py.i1, px.i0)[c] * px.w0 + v(py.i1, px.i1)[c] * px.w1;
        out[c] = top * py.w0 + bottom * py.w1;
    }
    return out;
}

std::optional<Analysis> Analyze(const Source &x, const Codes &codes, const float clips[3],
                                float harmonicBright, float gateHi, bool keepTrace)
{
    const int width = x.width, height = x.height;
    if (width <= 0 || height <= 0) return std::nullopt;
    const int wh = (width + 1) / 2, hh = (height + 1) / 2;
    const size_t n = static_cast<size_t>(wh) * hh;
    Analysis a;
    a.width = width;
    a.height = height;
    a.halfWidth = wh;
    a.halfHeight = hh;
    a.cells.resize(n);
    a.abh.resize(n);
    std::vector<float> yh(n);
    ParallelRows(hh, [&](int cy) {
        for (int cx = 0; cx < wh; ++cx) {
            const size_t i = static_cast<size_t>(cy) * wh + cx;
            float xh[3];
            HalfCell(x, codes, cx, cy, xh, a.cells[i]);
            UnitAb(xh, a.abh[i], yh[i]);
        }
    });
    std::vector<uint8_t> fa(n), fc(n);
    bool anyFa = false;
    for (size_t i = 0; i < n; ++i) {
        fa[i] = a.cells[i].fa();
        fc[i] = a.cells[i].fc();
        anyFa = anyFa || fa[i];
    }
    if (!anyFa) return std::nullopt;

    Labels(fa, wh, hh, a.inv, a.ids);
    a.d0 = Distance(fa, wh, hh, kReachHalf);
    a.dc0 = Distance(fc, wh, hh, kReachHalf);
    if (gateHi > 0.0f) {
        std::vector<uint16_t> depth0(a.ids.size(), 0);
        for (size_t i = 0; i < n; ++i)
            if (fa[i]) depth0[a.inv[i]] = std::max(depth0[a.inv[i]], a.d0[i]);
        bool shallow = false;
        for (size_t i = 0; i < n && !shallow; ++i)
            shallow = fa[i] && static_cast<float>(depth0[a.inv[i]]) < gateHi;
        if (!shallow) return std::nullopt;
    }
    std::vector<uint32_t> ring = Ring(fa, a.inv, wh, hh, kRing);
    {
        std::vector<uint8_t> fixed(n);
        for (size_t i = 0; i < n; ++i) fixed[i] = !fa[i] && yh[i] > harmonicBright;
        a.harmonic = HarmonicStart(a.abh, fixed, wh, hh);
    }
    HarmonicIterate(a.harmonic, kHarmIters);

    /* The region table: one pass in raster order, integer counts, f64 sums. */
    struct Sums {
        uint64_t area = 0, cbr = 0, cb1 = 0, cb2 = 0, ccore = 0, cbn = 0, thin = 0;
        float depth0 = 0;
        double ybr = 0, yb1 = 0, yb2 = 0, ar = 0, br = 0, an = 0, bn = 0, cx = 0, cy = 0;
    };
    std::vector<Sums> s(a.ids.size());
    std::vector<float> xx(wh);
    for (int px = 0; px < wh; ++px) xx[px] = (static_cast<float>(px) + 0.5f) / static_cast<float>(wh);
    for (int y = 0; y < hh; ++y) {
        const float yy = (static_cast<float>(y) + 0.5f) / static_cast<float>(hh);
        for (int px = 0; px < wh; ++px) {
            const size_t i = static_cast<size_t>(y) * wh + px;
            const Cell c = a.cells[i];
            if (c.fa()) {
                Sums &r = s[a.inv[i]];
                ++r.area;
                r.depth0 = std::fmax(r.depth0, static_cast<float>(a.d0[i]));
                const double ly = Ly(yh[i]);
                if (c.kh() == 1) { r.yb1 += ly; ++r.cb1; }
                else if (c.kh() == 2) { r.yb2 += ly; ++r.cb2; }
                if (c.fc()) {
                    ++r.ccore;
                    const uint16_t dcore = std::min<uint16_t>(a.dc0[i], 2 * kCoreReach);
                    r.thin += static_cast<float>(dcore) <= kThin;
                } else {
                    r.an += a.abh[i][0];
                    r.bn += a.abh[i][1];
                    ++r.cbn;
                }
                r.cx += xx[px];
                r.cy += yy;
            } else if (ring[i] > 0 && c.kh() == 0) {
                const float ly = Ly(yh[i]);
                if (std::exp2(ly) > 0.25f) {
                    Sums &r = s[ring[i]];
                    r.ybr += ly;
                    ++r.cbr;
                    r.ar += a.abh[i][0];
                    r.br += a.abh[i][1];
                }
            }
        }
    }
    auto mean = [](double v, uint64_t c) {
        return static_cast<float>(v / static_cast<double>(std::max<uint64_t>(c, 1)));
    };
    const float where[4] = {0.0f, 0.0f,
                            static_cast<float>(2.0 * wh / static_cast<double>(width)),
                            static_cast<float>(2.0 * hh / static_cast<double>(height))};
    a.regions.resize(s.size());
    a.features.resize(s.size());
    a.grid.resize(s.size());
    for (size_t r = 0; r < s.size(); ++r) {
        Region &g = a.regions[r];
        const Sums &q = s[r];
        g.id = a.ids[r];
        g.area = q.area;
        g.depth0 = q.depth0;
        g.ybr = mean(q.ybr, q.cbr); g.cbr = q.cbr;
        g.yb1 = mean(q.yb1, q.cb1); g.cb1 = q.cb1;
        g.yb2 = mean(q.yb2, q.cb2); g.cb2 = q.cb2;
        g.ccore = q.ccore;
        g.ar = mean(q.ar, q.cbr);
        g.br = mean(q.br, q.cbr);
        g.an = mean(q.an, q.cbn);
        g.bn = mean(q.bn, q.cbn);
        g.cbn = q.cbn;
        g.thin = mean(static_cast<double>(q.thin), q.ccore);
        g.centroid[0] = mean(q.cx, q.area);
        g.centroid[1] = mean(q.cy, q.area);
        a.features[r] = g.Features(clips);
        a.grid[r] = {(where[0] + where[2] * g.centroid[0]) * 2.0f - 1.0f,
                     (where[1] + where[3] * g.centroid[1]) * 2.0f - 1.0f};
    }
    if (keepTrace) {
        a.ring = std::move(ring);
        a.yh = std::move(yh);
    }
    return a;
}

Thumbnail MakeThumbnail(const Source &x, const Codes &codes, int longEdge)
{
    Thumbnail t;
    const int width = x.width, height = x.height;
    const int f = std::max((std::max(width, height) + longEdge - 1) / longEdge, 1);
    t.width = (width + f - 1) / f;
    t.height = (height + f - 1) / f;
    t.data.assign(static_cast<size_t>(t.width) * t.height * kThumbChannels, 0.0f);
    ParallelRows(t.height, [&](int ty) {
        for (int tx = 0; tx < t.width; ++tx) {
            double acc[3] = {0, 0, 0};
            uint64_t any = 0, core = 0;
            const int y0 = ty * f, y1 = std::min((ty + 1) * f, height);
            const int x0 = tx * f, x1 = std::min((tx + 1) * f, width);
            const double cnt = static_cast<double>(y1 - y0) * (x1 - x0);
            for (int y = y0; y < y1; ++y)
                for (int px = x0; px < x1; ++px) {
                    const std::array<float, 3> rgb = x.at(px, y);
                    for (int c = 0; c < 3; ++c)
                        acc[c] += std::isfinite(rgb[c]) ? std::max(static_cast<double>(rgb[c]), 0.0)
                                                        : 0.0;
                    const int k = codes.at(px, y);
                    any += k > 0;
                    core += k == 3;
                }
            float *out = t.data.data() + (static_cast<size_t>(ty) * t.width + tx) * kThumbChannels;
            for (int c = 0; c < 3; ++c)
                out[c] = std::log2(std::fmax(static_cast<float>(acc[c] / cnt), 1.0f / 4096.0f));
            out[3] = static_cast<float>(static_cast<double>(any) / cnt);
            out[4] = static_cast<float>(static_cast<double>(core) / cnt);
        }
    });
    return t;
}

ContextMap Encode(const Weights &w, const float *thumb, int height, int width)
{
    ContextMap map;
    if (height <= 0 || width <= 0) return map;
    const size_t plane = static_cast<size_t>(height) * width;
    std::vector<float> x(kThumbChannels * plane);
    for (size_t p = 0; p < plane; ++p)
        for (int c = 0; c < kThumbChannels; ++c) {
            const float v = thumb[p * kThumbChannels + c];
            x[c * plane + p] = c < 3 ? v / 4.0f : v;
        }
    int h = height, wd = width;
    for (int l = 0; l < 5; ++l) {
        int oh, ow;
        x = Conv3(w.encoder[l], x, h, wd, kEncoder[l][0], kEncoder[l][1], oh, ow);
        h = oh;
        wd = ow;
    }
    map.height = h;
    map.width = wd;
    map.data = std::move(x);
    return map;
}

std::array<float, kContext> ContextMap::Sample(float gx, float gy) const
{
    auto at = [](float g, int n) {
        const float v = (g + 1.0f) * (static_cast<float>(n) / 2.0f) - 0.5f;
        return std::fmin(std::fmax(v, 0.0f), static_cast<float>(n - 1));
    };
    const float ix = at(gx, width), iy = at(gy, height);
    const float x0f = std::floor(ix), y0f = std::floor(iy);
    const float wx = ix - x0f, ny = iy - y0f;
    const float e = 1.0f - wx, s = 1.0f - ny;
    const float nw = s * e, ne = s * wx, sw = ny * e, se = ny * wx;
    const int x0 = static_cast<int>(x0f), y0 = static_cast<int>(y0f), x1 = x0 + 1, y1 = y0 + 1;
    const size_t plane = static_cast<size_t>(height) * width;
    std::array<float, kContext> out;
    for (int c = 0; c < kContext; ++c) {
        const float *p = data.data() + c * plane;
        auto v = [&](int yy, int xx) {
            return (yy < height && xx < width) ? p[static_cast<size_t>(yy) * width + xx] : 0.0f;
        };
        out[c] = v(y0, x0) * nw + v(y0, x1) * ne + v(y1, x0) * sw + v(y1, x1) * se;
    }
    return out;
}

std::array<float, kOutputs> Outputs(const Weights &w, const float *features,
                                    const float *context)
{
    float input[kFeatures + kContext];
    std::memcpy(input, features, sizeof(float) * kFeatures);
    std::memcpy(input + kFeatures, context, sizeof(float) * kContext);
    float a[kHidden], b[kHidden];
    Linear(w.mlp[0], input, kFeatures + kContext, a, kHidden);
    for (float &v : a) v = Gelu(v);
    Linear(w.mlp[1], a, kHidden, b, kHidden);
    for (float &v : b) v = Gelu(v);
    std::array<float, kOutputs> out;
    Linear(w.mlp[2], b, kHidden, out.data(), kOutputs);
    return out;
}

std::vector<std::array<float, kOutputs>> RegionOutputs(const Analysis &a,
                                                       const ContextMap &map,
                                                       const Weights &w)
{
    std::vector<std::array<float, kOutputs>> out(a.regions.size());
    ParallelRows(static_cast<int>(a.regions.size()), [&](int r) {
        if (a.regions[r].id == 0) { out[r].fill(0.0f); return; }
        const std::array<float, kContext> ctx = map.Sample(a.grid[r][0], a.grid[r][1]);
        out[r] = Outputs(w, a.features[r].data(), ctx.data());
    });
    return out;
}

Params Params::Make(const std::array<float, kOutputs> &r, float depth, float cdepth)
{
    auto falloff = [](float d, float v) {
        return std::clamp(d * std::exp(std::clamp(v, -20.0f, 20.0f)), 1.0f, 4096.0f);
    };
    auto scale = [](float v) { return std::exp(0.7f * std::tanh(v)); };
    Params p;
    p.h = 5.0f * std::tanh(r[0] / 5.0f);
    p.l = falloff(depth, r[1]);
    p.beta = Sigmoid(r[2]);
    p.gamma = Sigmoid(r[3]);
    p.kappa = scale(r[4]);
    p.c[0] = 0.03f * std::tanh(r[5]);
    p.c[1] = 0.03f * std::tanh(r[6]);
    p.betaB = 1.5f * Sigmoid(r[7]);
    p.gammaR = Sigmoid(r[8]);
    p.kappaR = scale(r[9]);
    p.h2 = 5.0f * std::tanh(r[10] / 5.0f);
    p.l2 = falloff(cdepth, r[11]);
    return p;
}

Fields::Fields(int w, int h, int hw, int hh)
    : width(w), height(h), halfWidth(hw), halfHeight(hh), tilesWide((hw + kTile - 1) / kTile)
{
    index.assign(static_cast<size_t>(tilesWide) * ((hh + kTile - 1) / kTile), kNone);
}

std::array<float, 3> Fields::Value(int cx, int cy) const
{
    const uint32_t slot = index[static_cast<size_t>(cy / kTile) * tilesWide + cx / kTile];
    if (slot == kNone) return {0.0f, 0.0f, 0.0f};
    return data[static_cast<size_t>(slot) * kTile * kTile + (cy % kTile) * kTile + cx % kTile];
}

void Fields::Merge(int tx, int ty, const std::vector<std::array<float, 3>> &tile)
{
    const size_t at = static_cast<size_t>(ty) * tilesWide + tx;
    if (index[at] == kNone) {
        index[at] = static_cast<uint32_t>(data.size() / (kTile * kTile));
        data.insert(data.end(), tile.begin(), tile.end());
        return;
    }
    std::array<float, 3> *kept = data.data() + static_cast<size_t>(index[at]) * kTile * kTile;
    for (int k = 0; k < kTile * kTile; ++k)
        if (tile[k][0] != 0.0f || tile[k][1] != 0.0f || tile[k][2] != 0.0f) kept[k] = tile[k];
}

std::array<float, 3> Fields::Upsampled(int x, int y) const
{
    const Pair px = SourcePair(x, halfWidth, 0.5f);
    const Pair py = SourcePair(y, halfHeight, 0.5f);
    const std::array<float, 3> v00 = Value(px.i0, py.i0), v01 = Value(px.i1, py.i0);
    const std::array<float, 3> v10 = Value(px.i0, py.i1), v11 = Value(px.i1, py.i1);
    std::array<float, 3> o;
    for (int c = 0; c < 3; ++c)
        o[c] = (v00[c] * px.w0 + v01[c] * px.w1) * py.w0 + (v10[c] * px.w0 + v11[c] * px.w1) * py.w1;
    return o;
}

Fields Synthesize(const Analysis &a, const std::vector<std::array<float, kOutputs>> &outputs,
                  const Look &lookIn, double f, SynthesisTrace *trace)
{
    const Scaled look(lookIn, f);
    Tables t(a, look);
    Fields out(a.width, a.height, a.halfWidth, a.halfHeight);
    int reach = std::max(Radius(kSigmaDepth), Radius(kSigmaMix));
    if (look.wide) reach = std::max(reach, Radius(look.gainSigma));
    for (const Window &w : Windows(a, reach)) {
        if (look.hasReach && !t.AnyOpen(a, w)) continue;
        const Planes p = MakePlanes(a, look, t.off, w);
        t.Absorb(a, p, outputs, look);
        WriteWindow(a, look, t, p, out);
    }
    if (trace) {
        trace->depth = t.depth;
        trace->cdepth = t.cdepth;
        trace->params = t.params;
    }
    return out;
}

bool FillPixel(const float x[3], float gain, const float dab[2], float out[3])
{
    const float y = Luma(x);
    if (!(y > 1e-6f && y < std::numeric_limits<float>::infinity())) return false;
    if (gain == 0.0f && dab[0] == 0.0f && dab[1] == 0.0f) return false;
    const float u0[3] = {x[0] / y, x[1] / y, x[2] / y};
    float u[3];
    ToOklab(u0, u);
    u[1] += dab[0];
    u[2] += dab[1];
    float rgb[3];
    FromOklab(u, rgb);
    const float yn = std::fmax(Luma(rgb), 1e-6f);
    const float lift = std::exp2(gain);
    for (int c = 0; c < 3; ++c) out[c] = rgb[c] / yn * y * lift;
    return true;
}

std::optional<Fields> MakeFields(const Source &x, const Codes &codes, const float clips[3],
                                 const Weights &w, const Look &look, double f)
{
    if (x.width <= 0 || x.height <= 0 || codes.width != x.width || codes.height != x.height)
        return std::nullopt;
    const Scaled scaled(look, f);
    std::optional<Analysis> a = Analyze(x, codes, clips, static_cast<float>(look.harmonicBright),
                                        scaled.hasReach ? scaled.gateHi : -1.0f);
    if (!a || a->regions.empty()) return std::nullopt;
    const Thumbnail t = MakeThumbnail(x, codes, kThumbLong);
    const ContextMap map = Encode(w, t.data.data(), t.height, t.width);
    const std::vector<std::array<float, kOutputs>> outputs = RegionOutputs(*a, map, w);
    return Synthesize(*a, outputs, look, f);
}

int FillPlain(float *x, int width, int height, const Codes &codes, const float clips[3],
              const Weights &w, const Look &look, double f)
{
    Source src;
    src.rgb = x;
    src.width = width;
    src.height = height;
    const std::optional<Fields> fields = MakeFields(src, codes, clips, w, look, f);
    if (!fields || fields->Empty()) return 0;
    std::vector<int> rowCount(height, 0);
    ParallelRows(height, [&](int y) {
        for (int px = 0; px < width; ++px) {
            if (codes.at(px, y) == 0) continue;
            const std::array<float, 3> g = fields->Upsampled(px, y);
            float *p = x + (static_cast<size_t>(y) * width + px) * 3;
            float out[3];
            const float dab[2] = {g[1], g[2]};
            if (FillPixel(p, g[0], dab, out)) {
                std::memcpy(p, out, sizeof(out));
                ++rowCount[y];
            }
        }
    });
    int n = 0;
    for (int c : rowCount) n += c;
    return n;
}

int FillCamera(float *rgb, int width, int height, const Codes &codes, const float clips[3],
               const float toWorking[3][3], float ceiling, const Weights &w, const Look &look,
               double f, Changes *changes, Stats *stats)
{
    QElapsedTimer timer;
    timer.start();
    if (!rgb || width <= 0 || height <= 0 || codes.width != width || codes.height != height)
        return -1;
    if (!(ceiling > 0.0f) || !std::isfinite(ceiling)) return -1;
    float inv[3][3];
    if (!Invert(toWorking, inv)) return -1;
    Source src;
    src.rgb = rgb;
    src.width = width;
    src.height = height;
    src.through = true;
    std::memcpy(src.m, toWorking, sizeof(src.m));
    src.scale = ceiling;
    if (changes) {
        changes->width = width;
        changes->height = height;
        changes->stride = (width + 63) / 64;
        changes->bits.assign(static_cast<size_t>(changes->stride) * height, 0);
    }
    const Scaled scaled(look, f);
    std::optional<Analysis> a = Analyze(src, codes, clips, static_cast<float>(look.harmonicBright),
                                        scaled.hasReach ? scaled.gateHi : -1.0f);
    if (stats) stats->regions = 0;
    if (!a || a->regions.empty()) {
        if (stats) stats->ms = static_cast<double>(timer.nsecsElapsed()) / 1e6;
        return 0;
    }
    if (stats) {
        int n = 0;
        for (const Region &r : a->regions) n += r.id != 0;
        stats->regions = n;
    }
    const Thumbnail t = MakeThumbnail(src, codes, kThumbLong);
    const ContextMap map = Encode(w, t.data.data(), t.height, t.width);
    const std::vector<std::array<float, kOutputs>> outputs = RegionOutputs(*a, map, w);
    const Fields fields = Synthesize(*a, outputs, look, f);
    a.reset();
    std::vector<int> rowCount(height, 0);
    if (!fields.Empty()) {
        ParallelRows(height, [&](int y) {
            for (int px = 0; px < width; ++px) {
                if (codes.at(px, y) == 0) continue;
                const std::array<float, 3> g = fields.Upsampled(px, y);
                if (g[0] == 0.0f && g[1] == 0.0f && g[2] == 0.0f) continue;
                float *p = rgb + (static_cast<size_t>(y) * width + px) * 3;
                const std::array<float, 3> x = src.at(px, y);
                const float dab[2] = {g[1], g[2]};
                float filled[3];
                if (!FillPixel(x.data(), g[0], dab, filled)) continue;
                if (filled[0] == x[0] && filled[1] == x[1] && filled[2] == x[2]) continue;
                float back[3];
                for (int c = 0; c < 3; ++c) {
                    back[c] = 0.0f;
                    for (int k = 0; k < 3; ++k) back[c] += inv[c][k] * (filled[k] * ceiling);
                }
                if (back[0] == p[0] && back[1] == p[1] && back[2] == p[2]) continue;
                std::memcpy(p, back, sizeof(back));
                ++rowCount[y];
                if (changes)
                    changes->bits[static_cast<size_t>(y) * changes->stride + px / 64] |=
                        uint64_t(1) << (px % 64);
            }
        });
    }
    int n = 0;
    for (int c : rowCount) n += c;
    if (stats) {
        stats->changed = n;
        stats->tiles = fields.Tiles();
        stats->ms = static_cast<double>(timer.nsecsElapsed()) / 1e6;
    }
    return n;
}

} // namespace HighlightFill
