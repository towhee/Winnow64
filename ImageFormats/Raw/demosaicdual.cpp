/*
    VNG4, and the DUAL demosaic: RCD where there is detail, VNG4 where there is not.

    VNG4: from RawTherapee's rtengine/vng4_demosaic_RT.cc, Ingo Weyrich's speed-optimised
    version of the VNG interpolation in Dave Coffin's dcraw (after Chang, Cheung and Pau,
    "Color filter array recovery using a threshold-based variable number of gradients",
    1999), GPL-3.0-or-later.
    Dual: from RawTherapee's rtengine/dual_demosaic_RT.cc and the blend mask in
    rtengine/rt_algo.cc (buildBlendMask, calcBlendFactor, calcContrastThreshold),
    copyright 2018 Ingo Weyrich, GPL-3.0-or-later.
    Both ported to C++ for Winnow from greycard's Rust ports (crates/greycard-core/src/
    develop/{vng4,dual}.rs at 6986f89a, https://github.com/jessolmstead/greycard,
    GPL-3.0-or-later), whose border handling they keep. See THIRD_PARTY_NOTICES.md.

    This program is free software: you can redistribute it and/or modify it under the
    terms of the GNU General Public License as published by the Free Software
    Foundation, version 3 (Winnow is GPL-3.0-only; the sources above are "or later",
    which permits it).

    VNG4. At every pixel eight directional gradients are summed from absolute differences
    of same-color samples around it (dcraw's 64 terms, filtered per CFA phase), a
    threshold of min + max / 2 selects the directions with low gradient, and the missing
    green is the pixel's own value plus the mean color difference over those directions.
    The "4" is dcraw's four-color mode: the greens on red rows and on blue rows are
    treated as separate colors. That is what makes VNG4 immune to the maze that green
    imbalance and noise give sharper algorithms, and what makes it soft. Red and blue
    then follow as color differences against the VNG green. The outer three pixels are
    bilinear.

    DUAL. RCD resolves detail VNG4 smears, and in return turns noise in flat areas into
    mazes and speckle VNG4 does not. So: run RCD, take the L* of its result, measure
    local contrast as the root of the summed squared central differences at one and two
    pixels, and blend by a sigmoid in that contrast whose midpoint is the contrast
    threshold: above it RCD wins, below it VNG4. The mask is Gaussian-blurred (sigma 2)
    so no seam shows. The threshold is RawTherapee's AUTOMATIC one: find the flattest
    mid-tone tile, assume its contrast is noise, and pick the threshold at which one
    percent of that tile would still count as detail -- low on a clean frame (nearly all
    RCD), rising with the noise. Lightness is kept in RawTherapee's units, L* times
    327.68, so the constants read as they do in its source.
*/

#include "ImageFormats/Raw/demosaicfloat.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace DemosaicFloat {

namespace {

constexpr int kVngBorder = 3;       // pixels on each side the reference does not do

/* dcraw's gradient terms: offsets (y1, x1), (y2, x2), the weight as a power of two,
   and the directions (a bit per kChood entry) their difference contributes to. */
struct RawTerm { signed char y1, x1, y2, x2; unsigned char weight, grads; };
constexpr RawTerm kTerms[64] = {
    {-2, -2, 0, -1, 0, 0x01}, {-2, -2, 0, 0, 1, 0x01}, {-2, -1, -1, 0, 0, 0x01},
    {-2, -1, 0, -1, 0, 0x02}, {-2, -1, 0, 0, 0, 0x03}, {-2, -1, 0, 1, 1, 0x01},
    {-2, 0, 0, -1, 0, 0x06},  {-2, 0, 0, 0, 1, 0x02},  {-2, 0, 0, 1, 0, 0x03},
    {-2, 1, -1, 0, 0, 0x04},  {-2, 1, 0, -1, 1, 0x04}, {-2, 1, 0, 0, 0, 0x06},
    {-2, 1, 0, 1, 0, 0x02},   {-2, 2, 0, 0, 1, 0x04},  {-2, 2, 0, 1, 0, 0x04},
    {-1, -2, -1, 0, 0, (unsigned char)0x80}, {-1, -2, 0, -1, 0, 0x01},
    {-1, -2, 1, -1, 0, 0x01}, {-1, -2, 1, 0, 1, 0x01},
    {-1, -1, -1, 1, 0, (unsigned char)0x88}, {-1, -1, 1, -2, 0, 0x40},
    {-1, -1, 1, -1, 0, 0x22}, {-1, -1, 1, 0, 0, 0x33}, {-1, -1, 1, 1, 1, 0x11},
    {-1, 0, -1, 2, 0, 0x08},  {-1, 0, 0, -1, 0, 0x44}, {-1, 0, 0, 1, 0, 0x11},
    {-1, 0, 1, -2, 1, 0x40},  {-1, 0, 1, -1, 0, 0x66}, {-1, 0, 1, 0, 1, 0x22},
    {-1, 0, 1, 1, 0, 0x33},   {-1, 0, 1, 2, 1, 0x10},  {-1, 1, 1, -1, 1, 0x44},
    {-1, 1, 1, 0, 0, 0x66},   {-1, 1, 1, 1, 0, 0x22},  {-1, 1, 1, 2, 0, 0x10},
    {-1, 2, 0, 1, 0, 0x04},   {-1, 2, 1, 0, 1, 0x04},  {-1, 2, 1, 1, 0, 0x04},
    {0, -2, 0, 0, 1, (unsigned char)0x80}, {0, -1, 0, 1, 1, (unsigned char)0x88},
    {0, -1, 1, -2, 0, 0x40},  {0, -1, 1, 0, 0, 0x11},  {0, -1, 2, -2, 0, 0x40},
    {0, -1, 2, -1, 0, 0x20},  {0, -1, 2, 0, 0, 0x30},  {0, -1, 2, 1, 1, 0x10},
    {0, 0, 0, 2, 1, 0x08},    {0, 0, 2, -2, 1, 0x40},  {0, 0, 2, -1, 0, 0x60},
    {0, 0, 2, 0, 1, 0x20},    {0, 0, 2, 1, 0, 0x30},   {0, 0, 2, 2, 1, 0x10},
    {0, 1, 1, 0, 0, 0x44},    {0, 1, 1, 2, 0, 0x10},   {0, 1, 2, -1, 1, 0x40},
    {0, 1, 2, 0, 0, 0x60},    {0, 1, 2, 1, 0, 0x20},   {0, 1, 2, 2, 0, 0x10},
    {1, -2, 1, 0, 0, (unsigned char)0x80}, {1, -1, 1, 1, 0, (unsigned char)0x88},
    {1, 0, 1, 2, 0, 0x08},    {1, 0, 2, -1, 0, 0x40},  {1, 0, 2, 1, 0, 0x10},
};

/* The eight neighbours, in the order the gradient masks index them. */
constexpr int kChood[8][2] = {{-1, -1}, {-1, 0}, {-1, 1}, {0, 1},
                              {1, 1},   {1, 0},  {1, -1}, {0, -1}};

/* Rows of each green plane the rolling cache holds: the row being interpolated and one
   on each side. Slot = row % kCacheH. */
constexpr int kCacheH = 3;
inline size_t CacheIndex(int c, int y, int x, int W)
{
    return (static_cast<size_t>(y % kCacheH) * 2 + (c >> 1)) * W + x;
}

} // namespace

Vng4::Vng4(const Plane &plane) : p(plane)
{
    for (int y = 0; y < 2; ++y) {
        const bool hasRed = p.color[y][0] == 0 || p.color[y][1] == 0;
        for (int x = 0; x < 2; ++x) {
            const int c = p.color[y][x];
            color4[y][x] = c == 0 ? 0 : c == 2 ? 2 : (hasRed ? 1 : 3);
        }
    }
    for (int py = 0; py < 2; ++py)
        for (int px = 0; px < 2; ++px)
            for (const RawTerm &t : kTerms) {
                const int c = fc4(py + t.y1, px + t.x1);
                if (fc4(py + t.y2, px + t.x2) != c) continue;
                const int diag = (fc4(py, px + 1) == c && fc4(py + 1, px) == c) ? 2 : 1;
                if (std::abs(t.y1 - t.y2) == diag && std::abs(t.x1 - t.x2) == diag) continue;
                Term term;
                term.dy1 = t.y1; term.dx1 = t.x1; term.dy2 = t.y2; term.dx2 = t.x2;
                term.weight = static_cast<float>(1u << t.weight);
                for (int g = 0; g < 8; ++g) term.grads[g] = float((t.grads >> g) & 1);
                terms[py][px].push_back(term);
            }
    tooSmall = p.W < 2 * kVngBorder + 2 || p.H < 2 * kVngBorder + 2;
}

float Vng4::plane(int c, int y, int x) const
{
/*
    Color c (four-color) at a pixel one in from the edge: the sample itself where the
    pixel has that color, else the reference's first linear interpolation, the 3x3 mean
    with cardinal neighbours weighted 2 and diagonal ones 1.
*/
    if (fc4(y, x) == c) return p.at(y, x);
    float sum = 0.0f, weight = 0.0f;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            if ((dy == 0 && dx == 0) || fc4(y + dy, x + dx) != c) continue;
            const float w = float(1u << (unsigned(dy == 0) + unsigned(dx == 0)));
            sum += w * p.at(y + dy, x + dx);
            weight += w;
        }
    return weight > 0.0f ? sum / weight : 0.0f;
}

float Vng4::green(int y, int x, const float *cache, int W) const
{
    float gval[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (const Term &t : terms[y & 1][x & 1]) {
        const float diff = std::fabs(p.at(y + t.dy1, x + t.dx1) - p.at(y + t.dy2, x + t.dx2))
                           * t.weight;
        for (int g = 0; g < 8; ++g) gval[g] += diff * t.grads[g];
    }
    float lo = gval[0], hi = gval[0];
    for (int g = 1; g < 8; ++g) { lo = std::min(lo, gval[g]); hi = std::max(hi, gval[g]); }
    const float thold = lo + hi * 0.5f;

    const float own = p.at(y, x);
    const int c = fc4(y, x);
    const bool isGreen = (c & 1) == 1;
    float sum0 = 0.0f, sum1 = 0.0f;
    int num = 0;
    for (int g = 0; g < 8; ++g) {
        if (gval[g] > thold) continue;
        const int dy = kChood[g][0], dx = kChood[g][1];
        const int ny = y + dy, nx = x + dx;
        /* The pixel two steps on has this pixel's color: with it, the neighbour's
           own-color estimate. */
        sum0 += own + p.at(y + 2 * dy, x + 2 * dx);
        sum1 += isGreen ? cache[CacheIndex(c ^ 2, ny, nx, W)]
                        : cache[CacheIndex(1, ny, nx, W)] + cache[CacheIndex(3, ny, nx, W)];
        ++num;
    }
    if (isGreen) sum0 *= 0.5f;
    return std::max(0.0f, own + (sum1 - sum0) / float(2 * num));
}

void Vng4::greens(int g0, int g1, float *gout, float *cache) const
{
/*
    Rows g0..g1 of the green: the gradients where they fit, bilinear on the border. The
    two interpolated green planes are held for three rows (the rolling cache), filled in
    row order as the interpolation moves down.
*/
    const int W = p.W, H = p.H;
    int next = std::max(1, g0 - 1);
    for (int y = g0; y < g1; ++y) {
        const bool interior = !tooSmall && y >= 2 && y < H - 2;
        if (interior)
            for (; next <= y + 1; ++next)
                for (int c : {1, 3})
                    for (int x = 1; x < W - 1; ++x)
                        cache[CacheIndex(c, next, x, W)] = plane(c, next, x);
        float *row = gout + static_cast<size_t>(y - g0) * W;
        for (int x = 0; x < W; ++x) {
            if (interior && x >= 2 && x < W - 2) {
                row[x] = green(y, x, cache, W);
            }
            else {
                float px[3];
                BilinearPixel(p, y, x, px);
                row[x] = px[1];
            }
        }
    }
}

void Vng4::Rows(int y0, int y1, float *out) const
{
    const int W = p.W, H = p.H;
    const float ceiling = p.ceiling;
    /* The band's green and a row beyond it on each side. */
    const int g0 = std::max(0, y0 - 1), g1 = std::min(H, y1 + 1);
    std::vector<float> band(static_cast<size_t>(g1 - g0) * W + static_cast<size_t>(2 * kCacheH) * W);
    float *green = band.data();
    float *cache = band.data() + static_cast<size_t>(g1 - g0) * W;
    this->greens(g0, g1, green, cache);
    auto gr = [&](int y, int x) { return green[static_cast<size_t>(y - g0) * W + x]; };

    for (int y = y0; y < y1; ++y) {
        float *row = out + static_cast<size_t>(y - y0) * W * 3;
        const bool edgeRow = tooSmall || y < kVngBorder || y >= H - kVngBorder;
        /* Which of red and blue this row holds. */
        const int rowColor = (p.fc(y, 0) == 2 || p.fc(y, 1) == 2) ? 2 : 0;
        const int otherColor = 2 - rowColor;
        for (int x = 0; x < W; ++x) {
            float *px = row + static_cast<size_t>(x) * 3;
            if (edgeRow || x < kVngBorder || x >= W - kVngBorder) {
                BilinearPixel(p, y, x, px);
                continue;
            }
            const float g = gr(y, x);
            float own, oth;
            if ((fc4(y, x) & 1) == 0) {
                /* Red or blue site: the opposite color across the four diagonals. */
                float rb = 0.0f;
                for (int dy : {-1, 1})
                    for (int dx : {-1, 1}) rb += p.at(y + dy, x + dx) - gr(y + dy, x + dx);
                own = p.at(y, x);
                oth = std::max(0.0f, g + rb * 0.25f);
            }
            else {
                /* Green site: the row's color along the row, the other along the
                   column. */
                const float h = g + (p.at(y, x - 1) - gr(y, x - 1) + p.at(y, x + 1)
                                     - gr(y, x + 1)) * 0.5f;
                const float v = g + (p.at(y - 1, x) - gr(y - 1, x) + p.at(y + 1, x)
                                     - gr(y + 1, x)) * 0.5f;
                own = std::max(0.0f, h);
                oth = std::max(0.0f, v);
            }
            px[rowColor] = std::min(own, ceiling);
            px[1] = std::min(g, ceiling);
            px[otherColor] = std::min(oth, ceiling);
        }
    }
}

bool Vng4Run(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
             const Progress *prog, int base, int span)
{
    rgb.resize(static_cast<size_t>(p.W) * p.H * 3);
    Vng4 vng(p);
    return ParallelBlocks(p.H, Vng4::kBand, abort, prog, base, span, [&](int y0, int y1) {
        vng.Rows(y0, y1, rgb.data() + static_cast<size_t>(y0) * p.W * 3);
    });
}

/* ---- Dual ---- */

namespace {

constexpr float kLScale = 327.68f;                  // L* 0..100 times this
constexpr float kContrastScale = 0.0625f / kLScale;
constexpr float kMaskSigma = 2.0f;

inline float Sq(float v) { return v * v; }

/* The sigmoid in contrast: 0.5 at the threshold, near 0 at zero contrast, near 1 at
   twice the threshold. */
inline float BlendFactor(float contrast, float threshold)
{
    const float x = -16.0f + (16.0f / threshold) * contrast;
    return 0.5f * (1.0f + x / std::sqrt(1.0f + x * x));
}

/* Local contrast, two pixels in from the edge. */
inline float ContrastAt(const float *l, int W, int y, int x)
{
    const float *c = l + static_cast<size_t>(y) * W + x;
    return std::sqrt(Sq(c[1] - c[-1]) + Sq(c[W] - c[-W]) + Sq(c[2] - c[-2])
                     + Sq(c[2 * W] - c[-2 * W])) * kContrastScale;
}

/* CIE L* of interleaved RGB, in the reference's units. The RGB is white-balanced camera
   space taken as if it were sRGB, as the reference does: the mask only needs something
   monotone in brightness. */
std::vector<float> Lightness(const std::vector<float> &rgb, int W, int H)
{
    std::vector<float> l(static_cast<size_t>(W) * H);
    ParallelBlocks(H, 64, nullptr, nullptr, 0, 0, [&](int y0, int y1) {
        for (size_t i = static_cast<size_t>(y0) * W; i < static_cast<size_t>(y1) * W; ++i) {
            const float *px = &rgb[i * 3];
            const float y = 0.212671f * px[0] + 0.715160f * px[1] + 0.072169f * px[2];
            const float f = y > 216.0f / 24389.0f ? std::cbrt(std::max(y, 0.0f))
                                                  : (24389.0f / 27.0f * y + 16.0f) / 116.0f;
            l[i] = (116.0f * f - 16.0f) * kLScale;
        }
    });
    return l;
}

/* The smallest threshold, in steps of 0.01, at which no more than one percent of the
   tile's interior still counts as detail, plus one step. */
float TileThreshold(const std::vector<float> &l, int W, int ty, int tx, int size)
{
    std::vector<float> contrasts;
    contrasts.reserve(static_cast<size_t>(size) * size);
    for (int y = ty + 2; y < ty + size - 2; ++y)
        for (int x = tx + 2; x < tx + size - 2; ++x)
            contrasts.push_back(ContrastAt(l.data(), W, y, x));
    const float limit = contrasts.size() / 100.0f;
    int c = 1;
    for (; c < 100; ++c) {
        const float t = c / 100.0f;
        float sum = 0.0f;
        for (float v : contrasts) sum += BlendFactor(v, t);
        if (sum <= limit) break;
    }
    return (c + 1) / 100.0f;
}

/*
    The reference's automatic threshold: search for the flattest mid-tone tile, first on
    an 80-pixel grid, then with 40-pixel tiles at a finer step and a pixel-step scan
    around the best of those, and read the threshold off it. Zero when nothing flat
    enough exists (then the frame is all RCD).
*/
float AutoThreshold(const std::vector<float> &l, int W, int H)
{
    constexpr double kMinLum = 2000.0, kMaxLum = 20000.0, kMinTileVar = 0.5;
    constexpr double kInf = std::numeric_limits<double>::infinity();

    auto varianceOf = [&](int ty, int tx, int size) -> double {
        const double n = double(size) * size;
        double avg = 0.0;
        for (int y = ty; y < ty + size; ++y) {
            const float *r = l.data() + static_cast<size_t>(y) * W + tx;
            for (int x = 0; x < size; ++x) avg += r[x];
        }
        avg /= n;
        if (avg < kMinLum || avg > kMaxLum) return kInf;
        double var = 0.0;
        for (int y = ty; y < ty + size; ++y) {
            const float *r = l.data() + static_cast<size_t>(y) * W + tx;
            for (int x = 0; x < size; ++x) var += Sq(float(r[x] - avg));
        }
        var /= n * avg;
        return var < kMinTileVar ? kInf : var;
    };
    /* Flattest of the origins: deterministic, lowest variance then lowest index. */
    struct Best { double var = kInf; int y = 0, x = 0; };
    auto flattest = [&](const std::vector<std::pair<int, int>> &origins, int size) {
        std::vector<double> v(origins.size());
        cv::parallel_for_(cv::Range(0, static_cast<int>(origins.size())), [&](const cv::Range &r) {
            for (int k = r.start; k < r.end; ++k)
                v[k] = varianceOf(origins[k].first, origins[k].second, size);
        });
        Best b;
        for (size_t k = 0; k < v.size(); ++k)
            if (v[k] < b.var) { b.var = v[k]; b.y = origins[k].first; b.x = origins[k].second; }
        return b;
    };

    for (int pass = 0; pass < 2; ++pass) {
        const int size = 80 / (pass + 1);
        const int skip = pass == 0 ? size : size / 4;
        const int tilesW = std::max(0, W / skip - 3 * pass);
        const int tilesH = std::max(0, H / skip - 3 * pass);
        if (tilesW == 0 || tilesH == 0 || W < size || H < size) continue;
        std::vector<std::pair<int, int>> origins;
        origins.reserve(static_cast<size_t>(tilesW) * tilesH);
        for (int i = 0; i < tilesH; ++i)
            for (int j = 0; j < tilesW; ++j) origins.push_back({i * skip, j * skip});
        Best b = flattest(origins, size);
        if (pass == 0) {
            if (b.var <= 1.0) return TileThreshold(l, W, b.y, b.x, size);   // flat
            continue;
        }
        /* Second pass: allow a variance of 8, and scan every origin within skip of the
           best tile for a better hit. */
        const int ya = std::max(0, b.y - skip), xa = std::max(0, b.x - skip);
        const int yb = std::min(b.y + skip, H - size), xb = std::min(b.x + skip, W - size);
        if (yb < ya || xb < xa) return 0.0f;
        origins.clear();
        for (int ty = ya; ty <= yb; ++ty)
            for (int tx = xa; tx <= xb; ++tx) origins.push_back({ty, tx});
        b = flattest(origins, size);
        return b.var <= 8.0 ? TileThreshold(l, W, b.y, b.x, size) : 0.0f;
    }
    return 0.0f;
}

/* The reference's rule for a flat tile with Gaussian noise of deviation sigmaL in L*:
   the smallest hundredth at which no more than one percent of pure noise reads as
   detail, plus one hundredth. Four central differences of independent noise sum to
   2 sigma^2 times a chi-squared with four degrees of freedom, so the mean blend at a
   threshold is an integral over that density. */
float ThresholdForNoise(float sigmaL)
{
    if (sigmaL <= 0.0f) return 0.02f;
    constexpr int kSteps = 400;
    const float ds = 60.0f / kSteps;
    auto meanBlend = [&](float t) {
        float sum = 0.0f;
        for (int i = 0; i < kSteps; ++i) {
            const float sv = (i + 0.5f) * ds;
            const float pdf = sv * std::exp(-sv / 2.0f) / 4.0f;
            const float contrast = sigmaL * std::sqrt(2.0f * sv) / 16.0f;
            sum += pdf * BlendFactor(contrast, t) * ds;
        }
        return sum;
    };
    int c = 1;
    for (; c < 100; ++c)
        if (meanBlend(c / 100.0f) <= 0.01f) break;
    return (c + 1) / 100.0f;
}

/* The threshold per unit of L* (0..100) for a noise model of the white-balanced RGB the
   mask is built on: greycard's noise_thresholds. The channels at a pixel share the noise
   of the sample that was there (a color-difference interpolation carries it into the
   others), so Y's deviation is the weighted SUM of channel deviations -- the fully
   correlated case, which errs toward VNG4. */
std::vector<float> NoiseThresholds(const float a[3], const float b[3])
{
    const float w[3] = {0.212671f, 0.715160f, 0.072169f};
    std::vector<float> table(101);
    for (int li = 0; li <= 100; ++li) {
        const float l = float(li);
        float y, slope;
        if (l > 8.0f) {
            const float f = (l + 16.0f) / 116.0f;
            y = f * f * f;
            slope = 116.0f / 3.0f * std::pow(y, -2.0f / 3.0f);
        }
        else {
            y = l * 27.0f / 24389.0f;
            slope = 24389.0f / 27.0f;
        }
        float sigma = 0.0f;
        for (int c = 0; c < 3; ++c) sigma += w[c] * std::sqrt(std::max(0.0f, a[c] * y + b[c]));
        table[li] = ThresholdForNoise(slope * sigma);
    }
    return table;
}

/* Separable Gaussian blur, edges clamped, three sigmas of taps. */
void GaussianBlur(std::vector<float> &data, int W, int H, float sigma)
{
    const int radius = static_cast<int>(std::ceil(3.0f * sigma));
    std::vector<float> k(radius + 1);
    float norm = 0.0f;
    for (int i = 0; i <= radius; ++i) {
        k[i] = std::exp(-(float(i) * float(i)) / (2.0f * sigma * sigma));
        norm += i ? 2.0f * k[i] : k[i];
    }
    for (float &v : k) v /= norm;
    std::vector<float> tmp(data.size());
    ParallelBlocks(H, 64, nullptr, nullptr, 0, 0, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float *src = data.data() + static_cast<size_t>(y) * W;
            float *dst = tmp.data() + static_cast<size_t>(y) * W;
            for (int x = 0; x < W; ++x) {
                float acc = k[0] * src[x];
                for (int t = 1; t <= radius; ++t)
                    acc += k[t] * (src[std::max(0, x - t)] + src[std::min(W - 1, x + t)]);
                dst[x] = acc;
            }
        }
    });
    ParallelBlocks(H, 64, nullptr, nullptr, 0, 0, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float *dst = data.data() + static_cast<size_t>(y) * W;
            const float *c = tmp.data() + static_cast<size_t>(y) * W;
            for (int x = 0; x < W; ++x) dst[x] = k[0] * c[x];
            for (int t = 1; t <= radius; ++t) {
                const float *a = tmp.data() + static_cast<size_t>(std::max(0, y - t)) * W;
                const float *b = tmp.data() + static_cast<size_t>(std::min(H - 1, y + t)) * W;
                for (int x = 0; x < W; ++x) dst[x] += k[t] * (a[x] + b[x]);
            }
        }
    });
}

/* The blend mask: the sigmoid of local contrast, edges copied from the nearest measured
   pixel, blurred. The share of each pixel that is RCD's. threshold: 101 entries, one
   per unit of L* (a uniform threshold repeats one value). */
std::vector<float> BlendMask(const std::vector<float> &l, int W, int H,
                             const std::vector<float> &threshold)
{
    std::vector<float> blend(static_cast<size_t>(W) * H, 1.0f);
    ParallelBlocks(H - 4, 64, nullptr, nullptr, 0, 0, [&](int r0, int r1) {
        for (int y = r0 + 2; y < r1 + 2; ++y)
            for (int x = 2; x < W - 2; ++x) {
                const size_t i = static_cast<size_t>(y) * W + x;
                const int li = std::clamp(static_cast<int>(std::lround(l[i] / kLScale)), 0, 100);
                const float t = threshold[li];
                blend[i] = t > 0.0f ? BlendFactor(ContrastAt(l.data(), W, y, x), t) : 1.0f;
            }
    });
    auto at = [&](int y, int x) -> float & { return blend[static_cast<size_t>(y) * W + x]; };
    for (int x = 2; x < W - 2; ++x)
        for (int y = 0; y < 2; ++y) {
            at(y, x) = at(2, x);
            at(H - 1 - y, x) = at(H - 3, x);
        }
    for (int y = 0; y < H; ++y) {
        at(y, 0) = at(y, 1) = at(y, 2);
        at(y, W - 1) = at(y, W - 2) = at(y, W - 3);
    }
    GaussianBlur(blend, W, H, kMaskSigma);
    return blend;
}

} // namespace

bool Dual(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
          const Progress *prog, const float *noiseA, const float *noiseB, DualStats *stats,
          Detail detail)
{
    DualStats st;
    if (stats) *stats = st;
    const int W = p.W, H = p.H;
    const bool sharp = detail == Detail::Amaze ? Amaze(p, rgb, abort, prog, 0, 550)
                                               : Rcd(p, rgb, abort, prog, 0, 550);
    if (!sharp) return false;
    if (W < 5 || H < 5) return true;

    /* The model is of the mosaic before the balance; the mask reads balanced RGB. */
    bool haveNoise = false;
    float a[3] = {0, 0, 0}, b[3] = {0, 0, 0};
    if (noiseA && noiseB)
        for (int c = 0; c < 3; ++c) {
            a[c] = p.mul[c] * noiseA[c];
            b[c] = p.mul[c] * p.mul[c] * noiseB[c];
            if (a[c] > 0.0f || b[c] > 0.0f) haveNoise = true;
        }

    std::vector<float> blend;
    {
        const std::vector<float> l = Lightness(rgb, W, H);
        std::vector<float> table;
        if (haveNoise) {
            table = NoiseThresholds(a, b);
            st.fromNoise = true;
        }
        else table.assign(101, AutoThreshold(l, W, H));
        st.threshold = table[50];
        if (stats) *stats = st;
        if (std::all_of(table.begin(), table.end(), [](float t) { return t <= 0.0f; }))
            return true;                             // nothing flat: RCD alone
        if (abort && abort->loadAcquire()) return false;
        blend = BlendMask(l, W, H, table);
    }
    if (prog) prog->report(0, 1000, 650, 1000);

    /* The soft half is blended in band by band as it is made, so the frame is never
       held twice. */
    Vng4 vng(p);
    const bool ok = ParallelBlocks(H, Vng4::kBand, abort, prog, 650, 350, [&](int y0, int y1) {
        std::vector<float> flat(static_cast<size_t>(y1 - y0) * W * 3);
        vng.Rows(y0, y1, flat.data());
        float *out = rgb.data() + static_cast<size_t>(y0) * W * 3;
        const float *bl = blend.data() + static_cast<size_t>(y0) * W;
        for (size_t i = 0; i < static_cast<size_t>(y1 - y0) * W; ++i)
            for (int c = 0; c < 3; ++c) {
                float &v = out[i * 3 + c];
                v = bl[i] * (v - flat[i * 3 + c]) + flat[i * 3 + c];
            }
    });
    if (!ok) return false;
    double sum = 0.0;
    for (float v : blend) sum += v;
    st.flatShare = float(1.0 - sum / double(blend.size()));
    if (stats) *stats = st;
    return true;
}

} // namespace DemosaicFloat
