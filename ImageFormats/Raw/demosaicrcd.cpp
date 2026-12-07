/*
    RCD -- Ratio Corrected Demosaicing -- and the helpers the float-mosaic demosaics share
    (ImageFormats/Raw/demosaicfloat.h).

    Copyright (C) Luis Sanz Rodríguez (RCD, release 2.3 of 2017-11-25,
    rcd_demosaicing.c, https://github.com/LuisSR/RCD-Demosaicing), GPL-3.0-or-later.
    Ported to C++ for Winnow from greycard's Rust port (crates/greycard-core/src/
    develop/rcd.rs at 6986f89a, https://github.com/jessolmstead/greycard,
    GPL-3.0-or-later), whose border handling it keeps. The algorithm, its statistics and
    its constants are Luis Sanz Rodríguez's. See THIRD_PARTY_NOTICES.md.

    This program is free software: you can redistribute it and/or modify it under the
    terms of the GNU General Public License as published by the Free Software
    Foundation, version 3 (Winnow is GPL-3.0-only; the sources above are "or later",
    which permits it).

    Four passes over a 2x2 Bayer mosaic:

      1. A directional statistic at every pixel from nine samples along the vertical and
         the horizontal, combined into one number in 0..1 that says how much the
         horizontal estimate should count.
      2. A 3x3 binomial low-pass filter at the red and blue sites.
      3. Green at red and blue sites. Each cardinal neighbour's green is scaled by the
         ratio of the low-pass values two pixels apart (the "ratio correction" that
         replaces Hamilton-Adams' difference), the four estimates are weighted by
         inverse gradients, and the vertical and horizontal results are blended by the
         statistic from pass 1.
      4. The missing chroma at red and blue sites along the better diagonal, then red and
         blue at green sites along the better axis, both as color differences against
         the now complete green.

    Where the reference leaves a four-pixel border to a separate routine and reads
    uninitialised neighbours just inside it, every buffer is seeded with the bilinear
    result, so the border is bilinear and the ring inside it degrades gracefully.
*/

#include "ImageFormats/Raw/demosaicfloat.h"
#include "ImageFormats/Raw/demosaic.h"
#include <cmath>

namespace DemosaicFloat {

bool MakePlane(const RawImage &raw, Plane &p, bool allowXTrans)
{
    if (!raw.isValid()) return false;
    if (raw.pattern == CfaPattern::Unknown) return false;
    p.xtrans = raw.pattern == CfaPattern::XTrans;
    if (p.xtrans && !allowXTrans) return false;
    p.W = raw.width;
    p.H = raw.height;
    if (p.xtrans)
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 6; ++x) p.xt[y][x] = raw.xtrans[y][x];
    else
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
                p.color[y][x] = Demosaic::BayerColorAt(raw.pattern, y, x);
    /* As-shot multipliers, green = 1. A file that states none (or nonsense) is left
       unbalanced: the algorithms still run, only less well on strong casts. */
    const float g = raw.camMul[1] > 0.0f ? raw.camMul[1] : 1.0f;
    for (int c = 0; c < 3; ++c) {
        const float m = raw.camMul[c] / g;
        p.mul[c] = (std::isfinite(m) && m > 0.05f && m < 20.0f) ? m : 1.0f;
    }
    if (raw.camMul[0] <= 0.0f || raw.camMul[2] <= 0.0f) p.mul[0] = p.mul[1] = p.mul[2] = 1.0f;
    const float scale = raw.white > 0 ? 1.0f / static_cast<float>(raw.white) : 1.0f;
    const size_t n = static_cast<size_t>(p.W) * p.H;
    p.s.resize(n);
    float mx = 1.0f;
    for (int y = 0; y < p.H; ++y) {
        const uint16_t *in = raw.cfa.data() + static_cast<size_t>(y) * p.W;
        float *out = p.s.data() + static_cast<size_t>(y) * p.W;
        if (p.xtrans) {
            float m[6];
            for (int k = 0; k < 6; ++k) m[k] = p.mul[p.xt[y % 6][k]] * scale;
            for (int x = 0; x < p.W; ++x) {
                const float v = static_cast<float>(in[x]) * m[x % 6];
                out[x] = v;
                if (v > mx) mx = v;
            }
            continue;
        }
        const float m0 = p.mul[p.color[y & 1][0]] * scale;
        const float m1 = p.mul[p.color[y & 1][1]] * scale;
        for (int x = 0; x < p.W; ++x) {
            const float v = static_cast<float>(in[x]) * ((x & 1) ? m1 : m0);
            out[x] = v;
            if (v > mx) mx = v;
        }
    }
    p.ceiling = mx;
    return true;
}

void Unscale(std::vector<float> &rgb, const float mul[3])
{
    if (mul[0] == 1.0f && mul[1] == 1.0f && mul[2] == 1.0f) return;
    const float inv[3] = {1.0f / mul[0], 1.0f / mul[1], 1.0f / mul[2]};
    const size_t px = rgb.size() / 3;
    cv::parallel_for_(cv::Range(0, static_cast<int>((px + 65535) / 65536)), [&](const cv::Range &r) {
        for (int b = r.start; b < r.end; ++b) {
            const size_t a = static_cast<size_t>(b) * 65536, e = std::min(px, a + 65536);
            for (size_t i = a; i < e; ++i) {
                float *q = &rgb[i * 3];
                q[0] *= inv[0];
                q[1] *= inv[1];
                q[2] *= inv[2];
            }
        }
    });
}

void BilinearPixel(const Plane &p, int y, int x, float out[3])
{
    const int own = p.fc(y, x);
    float sum[3] = {0, 0, 0};
    int cnt[3] = {0, 0, 0};
    const int y0 = std::max(0, y - 1), y1 = std::min(p.H - 1, y + 1);
    const int x0 = std::max(0, x - 1), x1 = std::min(p.W - 1, x + 1);
    for (int ny = y0; ny <= y1; ++ny)
        for (int nx = x0; nx <= x1; ++nx) {
            if (ny == y && nx == x) continue;
            const int c = p.fc(ny, nx);
            sum[c] += p.at(ny, nx);
            ++cnt[c];
        }
    for (int c = 0; c < 3; ++c) {
        if (c == own) { out[c] = p.at(y, x); continue; }
        if (cnt[c]) { out[c] = sum[c] / cnt[c]; continue; }
        /* A one-row or one-column mosaic: the 5x5, else nothing. */
        float s = 0;
        int k = 0;
        for (int ny = std::max(0, y - 2); ny <= std::min(p.H - 1, y + 2); ++ny)
            for (int nx = std::max(0, x - 2); nx <= std::min(p.W - 1, x + 2); ++nx)
                if (p.fc(ny, nx) == c) { s += p.at(ny, nx); ++k; }
        out[c] = k ? s / k : 0.0f;
    }
}

namespace {

constexpr int kBorder = 4;          // pixels on each side the reference does not do
constexpr float kEps = 1e-5f;
constexpr float kEpsSq = 1e-10f;
constexpr int kGrain = 32;          // rows per parallel block

/* The reference's directional statistic: a quadratic form over nine samples along one
   line, larger where the line is busier. Symmetric under reversal, zero on a constant
   line, floored at kEpsSq. */
inline float DirectionStat(const float *s, ptrdiff_t step)
{
    const float m4 = s[-4 * step], m3 = s[-3 * step], m2 = s[-2 * step], m1 = s[-step];
    const float c = s[0];
    const float p1 = s[step], p2 = s[2 * step], p3 = s[3 * step], p4 = s[4 * step];
    const float v = -18.0f * c * m1 - 18.0f * c * p1 - 36.0f * c * m2 - 36.0f * c * p2
        + 18.0f * c * m3 + 18.0f * c * p3 - 2.0f * c * m4 - 2.0f * c * p4 + 38.0f * c * c
        - 70.0f * m1 * p1 - 12.0f * m1 * m2 + 24.0f * m1 * p2 - 38.0f * m1 * m3
        + 16.0f * m1 * p3 + 12.0f * m1 * m4 - 6.0f * m1 * p4 + 46.0f * m1 * m1
        + 24.0f * p1 * m2 - 12.0f * p1 * p2 + 16.0f * p1 * m3 - 38.0f * p1 * p3
        - 6.0f * p1 * m4 + 12.0f * p1 * p4 + 46.0f * p1 * p1
        + 14.0f * m2 * p2 - 12.0f * m2 * p3 - 2.0f * m2 * m4 + 2.0f * m2 * p4
        + 11.0f * m2 * m2
        - 12.0f * p2 * m3 + 2.0f * p2 * m4 - 2.0f * p2 * p4 + 11.0f * p2 * p2
        + 2.0f * m3 * p3 - 6.0f * m3 * m4 + 10.0f * m3 * m3
        - 6.0f * p3 * p4 + 10.0f * p3 * p3
        + m4 * m4 + p4 * p4;
    return std::max(v, kEpsSq);
}

/* The reference's refinement of a discrimination value: the mean of the four diagonal
   neighbours instead when it is more decisive. */
inline float Refined(const float *d, ptrdiff_t w)
{
    const float central = d[0];
    const float hood = 0.25f * (d[-w - 1] + d[-w + 1] + d[w - 1] + d[w + 1]);
    return std::fabs(0.5f - central) < std::fabs(0.5f - hood) ? hood : central;
}

inline float Clamp(float v, float hi) { return v < 0.0f ? 0.0f : (v > hi ? hi : v); }

} // namespace

bool Rcd(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
         const Progress *prog, int base, int span)
{
    const int W = p.W, H = p.H;
    const size_t n = static_cast<size_t>(W) * H;
    rgb.resize(n * 3);
    const int step = span / 7;

    /* Pass 0: the bilinear seed (and the whole answer for a mosaic too small). */
    if (!ParallelBlocks(H, kGrain, abort, prog, base, step, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y)
                for (int x = 0; x < W; ++x)
                    BilinearPixel(p, y, x, &rgb[(static_cast<size_t>(y) * W + x) * 3]);
        }))
        return false;
    if (W < 2 * kBorder + 1 || H < 2 * kBorder + 1) return true;

    const float *s = p.s.data();
    const ptrdiff_t w = W;
    const float ceiling = p.ceiling;
    auto isGreen = [&](int y, int x) { return p.fc(y, x) == 1; };

    /* Pass 1: vertical/horizontal discrimination at every interior pixel. */
    std::vector<float> vh(n, 0.5f);
    if (!ParallelBlocks(H - 2 * kBorder, kGrain, abort, prog, base + step, step,
                        [&](int r0, int r1) {
            for (int y = r0 + kBorder; y < r1 + kBorder; ++y)
                for (int x = kBorder; x < W - kBorder; ++x) {
                    const size_t i = static_cast<size_t>(y) * W + x;
                    const float v = DirectionStat(s + i, w);
                    const float h = DirectionStat(s + i, 1);
                    vh[i] = v / (v + h);
                }
        }))
        return false;

    /* Pass 2: low-pass filter at red and blue sites, two pixels in. */
    std::vector<float> lpf(n, 0.0f);
    if (!ParallelBlocks(H - 4, kGrain, abort, prog, base + 2 * step, step / 2,
                        [&](int r0, int r1) {
            for (int y = r0 + 2; y < r1 + 2; ++y)
                for (int x = 2; x < W - 2; ++x) {
                    if (isGreen(y, x)) continue;
                    const float *q = s + static_cast<size_t>(y) * W + x;
                    lpf[static_cast<size_t>(y) * W + x] =
                        0.25f * q[0] + 0.125f * (q[-w] + q[w] + q[-1] + q[1])
                        + 0.0625f * (q[-w - 1] + q[-w + 1] + q[w - 1] + q[w + 1]);
                }
        }))
        return false;

    /* Pass 3: green at red and blue sites. */
    std::vector<float> green(n);
    for (size_t i = 0; i < n; ++i) green[i] = rgb[i * 3 + 1];
    if (!ParallelBlocks(H - 2 * kBorder, kGrain, abort, prog, base + 2 * step + step / 2,
                        step + step / 2, [&](int r0, int r1) {
            for (int y = r0 + kBorder; y < r1 + kBorder; ++y)
                for (int x = kBorder; x < W - kBorder; ++x) {
                    if (isGreen(y, x)) continue;
                    const size_t i = static_cast<size_t>(y) * W + x;
                    const float *q = s + i;
                    const float *l = lpf.data() + i;
                    const float disc = Refined(vh.data() + i, w);

                    const float nGrad = kEps + std::fabs(q[-w] - q[w]) + std::fabs(q[0] - q[-2 * w])
                                        + std::fabs(q[-w] - q[-3 * w]) + std::fabs(q[-2 * w] - q[-4 * w]);
                    const float sGrad = kEps + std::fabs(q[w] - q[-w]) + std::fabs(q[0] - q[2 * w])
                                        + std::fabs(q[w] - q[3 * w]) + std::fabs(q[2 * w] - q[4 * w]);
                    const float wGrad = kEps + std::fabs(q[-1] - q[1]) + std::fabs(q[0] - q[-2])
                                        + std::fabs(q[-1] - q[-3]) + std::fabs(q[-2] - q[-4]);
                    const float eGrad = kEps + std::fabs(q[1] - q[-1]) + std::fabs(q[0] - q[2])
                                        + std::fabs(q[1] - q[3]) + std::fabs(q[2] - q[4]);

                    /* Ratio-corrected estimates: the neighbour's green scaled by how the
                       low-pass image changes across it. */
                    auto est = [&](float g, float farV) {
                        return g * (1.0f + (l[0] - farV) / (kEps + l[0] + farV));
                    };
                    const float nEst = est(q[-w], l[-2 * w]);
                    const float sEst = est(q[w], l[2 * w]);
                    const float wEst = est(q[-1], l[-2]);
                    const float eEst = est(q[1], l[2]);

                    const float vEst = (sGrad * nEst + nGrad * sEst) / (nGrad + sGrad);
                    const float hEst = (wGrad * eEst + eGrad * wEst) / (eGrad + wGrad);
                    green[i] = Clamp(disc * hEst + (1.0f - disc) * vEst, ceiling);
                }
        }))
        return false;
    std::vector<float>().swap(lpf);

    /* Pass 4a: diagonal discrimination at red and blue sites. */
    std::vector<float> pq(n, 0.5f);
    if (!ParallelBlocks(H - 2 * kBorder, kGrain, abort, prog, base + 4 * step, step,
                        [&](int r0, int r1) {
            for (int y = r0 + kBorder; y < r1 + kBorder; ++y)
                for (int x = kBorder; x < W - kBorder; ++x) {
                    if (isGreen(y, x)) continue;
                    const size_t i = static_cast<size_t>(y) * W + x;
                    const float pp = DirectionStat(s + i, w + 1);
                    const float qq = DirectionStat(s + i, w - 1);
                    pq[i] = pp / (pp + qq);
                }
        }))
        return false;

    /* Pass 4b: the missing chroma at red and blue sites (blue at red, red at blue). The
       diagonal neighbours carry that color in the mosaic. */
    std::vector<float> other(n, 0.0f);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            if (isGreen(y, x)) continue;
            const size_t i = static_cast<size_t>(y) * W + x;
            other[i] = rgb[i * 3 + 2 - p.fc(y, x)];
        }
    if (!ParallelBlocks(H - 2 * kBorder, kGrain, abort, prog, base + 5 * step, step,
                        [&](int r0, int r1) {
            for (int y = r0 + kBorder; y < r1 + kBorder; ++y)
                for (int x = kBorder; x < W - kBorder; ++x) {
                    if (isGreen(y, x)) continue;
                    const size_t i = static_cast<size_t>(y) * W + x;
                    const float *q = s + i;
                    const float *g = green.data() + i;
                    const float disc = Refined(pq.data() + i, w);

                    const float nwGrad = kEps + std::fabs(q[-w - 1] - q[w + 1])
                                         + std::fabs(q[-w - 1] - q[-3 * w - 3])
                                         + std::fabs(g[0] - g[-2 * w - 2]);
                    const float neGrad = kEps + std::fabs(q[-w + 1] - q[w - 1])
                                         + std::fabs(q[-w + 1] - q[-3 * w + 3])
                                         + std::fabs(g[0] - g[-2 * w + 2]);
                    const float swGrad = kEps + std::fabs(q[w - 1] - q[-w + 1])
                                         + std::fabs(q[w - 1] - q[3 * w - 3])
                                         + std::fabs(g[0] - g[2 * w - 2]);
                    const float seGrad = kEps + std::fabs(q[w + 1] - q[-w - 1])
                                         + std::fabs(q[w + 1] - q[3 * w + 3])
                                         + std::fabs(g[0] - g[2 * w + 2]);

                    const float nwEst = q[-w - 1] - g[-w - 1];
                    const float neEst = q[-w + 1] - g[-w + 1];
                    const float swEst = q[w - 1] - g[w - 1];
                    const float seEst = q[w + 1] - g[w + 1];

                    const float pEst = (nwGrad * seEst + seGrad * nwEst) / (nwGrad + seGrad);
                    const float qEst = (neGrad * swEst + swGrad * neEst) / (neGrad + swGrad);
                    other[i] = Clamp(g[0] + (1.0f - disc) * pEst + disc * qEst, ceiling);
                }
        }))
        return false;
    std::vector<float>().swap(pq);

    /* Pass 4c: red and blue at green sites, and assembly. */
    return ParallelBlocks(H - 2 * kBorder, kGrain, abort, prog, base + 6 * step,
                          span - 6 * step, [&](int r0, int r1) {
        for (int y = r0 + kBorder; y < r1 + kBorder; ++y)
            for (int x = kBorder; x < W - kBorder; ++x) {
                const size_t i = static_cast<size_t>(y) * W + x;
                float *px = &rgb[i * 3];
                if (!isGreen(y, x)) {
                    const int own = p.fc(y, x);
                    px[own] = s[i];
                    px[1] = green[i];
                    px[2 - own] = other[i];
                    continue;
                }
                px[1] = s[i];
                const float *g = green.data() + i;
                const float disc = Refined(vh.data() + i, w);
                for (int c : {0, 2}) {
                    /* A red-or-blue neighbour's value of color c: its own sample if that
                       is its color, else the pass 4b result. */
                    auto value = [&](ptrdiff_t off) {
                        const size_t j = static_cast<size_t>(static_cast<ptrdiff_t>(i) + off);
                        const int jy = static_cast<int>(j / W), jx = static_cast<int>(j % W);
                        return p.fc(jy, jx) == c ? s[j] : other[j];
                    };
                    const float nGrad = kEps + std::fabs(g[0] - g[-2 * w])
                                        + std::fabs(value(-w) - value(w))
                                        + std::fabs(value(-w) - value(-3 * w));
                    const float sGrad = kEps + std::fabs(g[0] - g[2 * w])
                                        + std::fabs(value(w) - value(-w))
                                        + std::fabs(value(w) - value(3 * w));
                    const float wGrad = kEps + std::fabs(g[0] - g[-2])
                                        + std::fabs(value(-1) - value(1))
                                        + std::fabs(value(-1) - value(-3));
                    const float eGrad = kEps + std::fabs(g[0] - g[2])
                                        + std::fabs(value(1) - value(-1))
                                        + std::fabs(value(1) - value(3));

                    const float nEst = value(-w) - g[-w];
                    const float sEst = value(w) - g[w];
                    const float wEst = value(-1) - g[-1];
                    const float eEst = value(1) - g[1];

                    const float vEst = (nGrad * sEst + sGrad * nEst) / (nGrad + sGrad);
                    const float hEst = (eGrad * wEst + wGrad * eEst) / (eGrad + wGrad);
                    px[c] = Clamp(g[0] + (1.0f - disc) * vEst + disc * hEst, ceiling);
                }
            }
    });
}

} // namespace DemosaicFloat
