/*
    AMaZE -- Aliasing Minimization and Zipper Elimination -- on the float mosaic of
    ImageFormats/Raw/demosaicfloat.h.

    Copyright (c) 2008-2010 Emil Martinec <ejmartin@uchicago.edu>, optimized for speed
    by Ingo Weyrich, incorporating ideas of Luis Sanz Rodríguez and Paul Lee:
    RawTherapee's rtengine/amaze_demosaic_RT.cc (dev branch, last modified 2016-01-25,
    https://www.rawtherapee.com), GPL-3.0-or-later. Ported to C++ for Winnow from
    greycard's Rust port of its scalar branch (crates/greycard-core/src/develop/
    amaze.rs at 6986f89a, https://github.com/jessolmstead/greycard, GPL-3.0-or-later),
    whose tiling, buffers and border handling it keeps. The algorithm, its constants
    and its pass structure are Emil Martinec's. See THIRD_PARTY_NOTICES.md.

    This program is free software: you can redistribute it and/or modify it under the
    terms of the GNU General Public License as published by the Free Software
    Foundation, version 3 (Winnow is GPL-3.0-only; the sources above are "or later",
    which permits it).

    What it does, in the order the passes run on each tile:

      1. Gradient weights along each axis and the summed squared gradient.
      2. Green at every site along each axis, by Hamilton-Adams and by an adaptive
         color ratio (used when the ratio is near 1), giving vertical and horizontal
         color differences and an alternative pair.
      3. Per axis, whichever pair has the smaller local variance, bounded in saturated
         regions by a median.
      4. A vertical/horizontal weight from the color-difference variance and from the
         disagreement of the opposite-direction estimates.
      5. A Nyquist-texture test: where color differences fluctuate more than the
         gradient predicts, mark the site, clean the mask with a majority filter, and
         take the weight from area statistics instead.
      6. Green at red and blue sites, refined by its own curvature inside Nyquist
         regions.
      7. The other chroma at red and blue sites along the better diagonal, by ratios
         and medians as for green; where the diagonal weight is more decisive than the
         axis weight, green again from R+B.
      8. Chroma at the remaining sites from diagonal, then cardinal, weighted color
         differences.

    TILES. 160 px square including 16 px margins reflected from the image (about the
    edge photosite, so the Bayer phase holds); origins step by the 128 px interior from
    -16, so every pixel is in exactly one interior and tiles are written straight into
    the result. Every buffer is cleared before each tile: a tile cut short by the right
    or bottom edge reads a few cells past its own extent that none of its passes write,
    and what a larger tile left there would make the frame depend on the thread split
    (greycard's finding). The outer 3 px are bilinear, as greycard's port (the reference
    has its own border routine).

    The plane is white balanced with green = 1 (MakePlane), which is the space the
    reference works in: its clip point 1 / initialGain is 1 here.
*/

#include "ImageFormats/Raw/demosaicfloat.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace DemosaicFloat {

namespace {

constexpr int TS = 160;                 // tile side including margins
constexpr int MARGIN = 16;
constexpr int BORDER = 3;               // outer ring from bilinear
constexpr int kTilesPerBlock = 4;       // one scratch serves this many tiles

constexpr float EPS = 1e-5f;
constexpr float EPS_SQ = 1e-10f;
/* Adaptive ratio threshold: the ratio estimate when it is this close to 1. */
constexpr float AR_THRESH = 0.75f;
constexpr float CLIP_PT = 1.0f;
constexpr float CLIP_PT8 = 0.8f * CLIP_PT;
/* Gaussian on a 5x5 quincunx, sigma 1.2. */
constexpr float GAUSS_ODD[4] = {0.14659728f, 0.10359271f, 0.07320361f, 0.03655435f};
constexpr float NYQ_THRESH = 0.5f;
/* Gaussian on 5x5 times the Nyquist threshold. */
constexpr float GAUSS_GRAD[6] = {NYQ_THRESH * 0.07384412f, NYQ_THRESH * 0.06207512f,
                                 NYQ_THRESH * 0.05218182f, NYQ_THRESH * 0.03687419f,
                                 NYQ_THRESH * 0.03099732f, NYQ_THRESH * 0.01841319f};
/* Gaussian on the alternate 5x5 quincunx, sigma 1.5. */
constexpr float GAUSS_EVEN[2] = {0.13719494f, 0.05640253f};
/* Gaussian on the quincunx grid. */
constexpr float G_QUINC[4] = {0.169917f, 0.108947f, 0.069855f, 0.0287182f};

inline float sq(float x) { return x * x; }
inline float median3(float a, float b, float c)
{
    return std::max(std::min(std::max(a, b), c), std::min(a, b));
}

/* Reflected about the edge pixel, so the CFA phase is preserved. */
inline int Reflect(int i, int n)
{
    int r = i < 0 ? -i : i >= n ? 2 * n - 2 - i : i;
    return std::clamp(r, 0, n - 1);
}

/* One block's working buffers, every value at its own site (the reference packs some
   into half-size arrays by site pair). */
struct Scratch
{
    enum { Cfa, Green, Delhvsqsum, Dirwts0, Dirwts1, Vcd, Hcd, Vcdalt, Hcdalt, Cddiffsq,
           Hvwt, Dgrb0, Dgrb1, Dgintv, Dginth, Dgrb2h, Dgrb2v, Delp, Delm, Dgrbsq1p,
           Dgrbsq1m, Rbm, Rbp, Pmwt, Rbint, Nyqutest, kBuffers };
    std::vector<float> f;               // kBuffers planes of TS * TS
    std::vector<unsigned char> nyquist, nyquist2;

    Scratch() : f(static_cast<size_t>(kBuffers) * TS * TS, 0.0f),
                nyquist(TS * TS, 0), nyquist2(TS * TS, 0) {}
    float *buf(int k) { return f.data() + static_cast<size_t>(k) * TS * TS; }
    void reset()
    {
        std::fill(f.begin(), f.end(), 0.0f);
        std::fill(nyquist.begin(), nyquist.end(), 0);
        std::fill(nyquist2.begin(), nyquist2.end(), 0);
    }

    void Run(const Plane &p, int top, int left, std::vector<float> &rgb);
};

void Scratch::Run(const Plane &p, int top, int left, std::vector<float> &rgb)
{
    reset();
    const int ts = TS;
    const ptrdiff_t v1 = TS, v2 = 2 * TS, v3 = 3 * TS;
    /* p: towards north-east; m: towards south-east. */
    const ptrdiff_t p1 = -TS + 1, p2 = -2 * TS + 2, p3 = -3 * TS + 3;
    const ptrdiff_t m1 = TS + 1, m2 = 2 * TS + 2, m3 = 3 * TS + 3;

    const int bottom = std::min(top + TS, p.H + MARGIN);
    const int right = std::min(left + TS, p.W + MARGIN);
    const int rr1 = bottom - top;
    const int cc1 = right - left;

    /* Tile origins are even, so the CFA phase in tile coordinates is the image's. */
    auto color = [&](int rr, int cc) { return p.fc(rr, cc); };
    auto isGreen = [&](int rr, int cc) { return p.fc(rr, cc) == 1; };

    float *cfa = buf(Cfa), *green = buf(Green), *delhvsqsum = buf(Delhvsqsum);
    float *dirwts0 = buf(Dirwts0), *dirwts1 = buf(Dirwts1);
    float *vcdB = buf(Vcd), *hcdB = buf(Hcd), *vcdalt = buf(Vcdalt), *hcdalt = buf(Hcdalt);
    float *cddiffsq = buf(Cddiffsq), *hvwtB = buf(Hvwt);
    float *dgrb0 = buf(Dgrb0), *dgrb1 = buf(Dgrb1);
    float *dgintv = buf(Dgintv), *dginth = buf(Dginth);
    float *dgrb2h = buf(Dgrb2h), *dgrb2v = buf(Dgrb2v);
    float *delp = buf(Delp), *delm = buf(Delm);
    float *dgrbsq1p = buf(Dgrbsq1p), *dgrbsq1m = buf(Dgrbsq1m);
    float *rbmB = buf(Rbm), *rbpB = buf(Rbp), *pmwt = buf(Pmwt), *rbint = buf(Rbint);
    float *nyqutest = buf(Nyqutest);
    unsigned char *nyq = nyquist.data(), *nyq2 = nyquist2.data();

    /* Tile initialization from the image with reflected margins. */
    for (int rr = 0; rr < rr1; ++rr) {
        const int y = Reflect(top + rr, p.H);
        for (int cc = 0; cc < cc1; ++cc) {
            const float v = p.at(y, Reflect(left + cc, p.W));
            cfa[rr * ts + cc] = v;
            green[rr * ts + cc] = v;
        }
    }

    /* Pass 1: horizontal and vertical gradients. */
    for (int rr = 2; rr < rr1 - 2; ++rr)
        for (int cc = 2; cc < cc1 - 2; ++cc) {
            const int i = rr * ts + cc;
            const float *s = cfa + i;
            const float delh = std::fabs(s[1] - s[-1]);
            const float delv = std::fabs(s[v1] - s[-v1]);
            dirwts0[i] = EPS + std::fabs(s[v2] - s[0]) + std::fabs(s[0] - s[-v2]) + delv;
            dirwts1[i] = EPS + std::fabs(s[2] - s[0]) + std::fabs(s[0] - s[-2]) + delh;
            delhvsqsum[i] = delh * delh + delv * delv;
        }

    /* Pass 2: vertical and horizontal color differences. */
    for (int rr = 4; rr < rr1 - 4; ++rr)
        for (int cc = 4; cc < cc1 - 4; ++cc) {
            const int i = rr * ts + cc;
            const float *s = cfa + i;
            const float *d0 = dirwts0 + i, *d1 = dirwts1 + i;

            /* Color ratios in each cardinal direction. */
            const float cru = s[-v1] * (d0[-v2] + d0[0])
                              / (d0[-v2] * (EPS + s[0]) + d0[0] * (EPS + s[-v2]));
            const float crd = s[v1] * (d0[v2] + d0[0])
                              / (d0[v2] * (EPS + s[0]) + d0[0] * (EPS + s[v2]));
            const float crl = s[-1] * (d1[-2] + d1[0])
                              / (d1[-2] * (EPS + s[0]) + d1[0] * (EPS + s[-2]));
            const float crr = s[1] * (d1[2] + d1[0])
                              / (d1[2] * (EPS + s[0]) + d1[0] * (EPS + s[2]));

            /* Hamilton-Adams in each direction. */
            const float guha = s[-v1] + 0.5f * (s[0] - s[-v2]);
            const float gdha = s[v1] + 0.5f * (s[0] - s[v2]);
            const float glha = s[-1] + 0.5f * (s[0] - s[-2]);
            const float grha = s[1] + 0.5f * (s[0] - s[2]);

            /* Adaptive ratios where the ratio is near 1. */
            auto ar = [&](float cr, float ha) {
                return std::fabs(1.0f - cr) < AR_THRESH ? s[0] * cr : ha;
            };
            float guar = ar(cru, guha), gdar = ar(crd, gdha);
            float glar = ar(crl, glha), grar = ar(crr, grha);

            /* Adaptive weights for the two directions. */
            const float hwt = d1[-1] / (d1[-1] + d1[1]);
            const float vwt = d0[-v1] / (d0[v1] + d0[-v1]);

            const float gintvha = vwt * gdha + (1.0f - vwt) * guha;
            const float ginthha = hwt * grha + (1.0f - hwt) * glha;

            if (isGreen(rr, cc)) {
                vcdB[i] = s[0] - (vwt * gdar + (1.0f - vwt) * guar);
                hcdB[i] = s[0] - (hwt * grar + (1.0f - hwt) * glar);
                vcdalt[i] = s[0] - gintvha;
                hcdalt[i] = s[0] - ginthha;
            }
            else {
                vcdB[i] = (vwt * gdar + (1.0f - vwt) * guar) - s[0];
                hcdB[i] = (hwt * grar + (1.0f - hwt) * glar) - s[0];
                vcdalt[i] = gintvha - s[0];
                hcdalt[i] = ginthha - s[0];
            }

            if (s[0] > CLIP_PT8 || gintvha > CLIP_PT8 || ginthha > CLIP_PT8) {
                /* Hamilton-Adams where highlights are nearly clipped. */
                guar = guha;
                gdar = gdha;
                glar = glha;
                grar = grha;
                vcdB[i] = vcdalt[i];
                hcdB[i] = hcdalt[i];
            }

            /* Disagreement of the opposite-direction estimates. */
            dgintv[i] = std::min(sq(guha - gdha), sq(guar - gdar));
            dginth[i] = std::min(sq(glha - grha), sq(glar - grar));
        }

    /* Pass 3: the smoother pair, bounded in saturated regions. */
    auto var3 = [](float a, float b, float c) {
        return 3.0f * (sq(a) + sq(b) + sq(c)) - sq(a + b + c);
    };
    for (int rr = 4; rr < rr1 - 4; ++rr)
        for (int cc = 4; cc < cc1 - 4; ++cc) {
            const int i = rr * ts + cc;
            const float *s = cfa + i;
            const float hcdvar = var3(hcdB[i - 2], hcdB[i], hcdB[i + 2]);
            const float hcdaltvar = var3(hcdalt[i - 2], hcdalt[i], hcdalt[i + 2]);
            const float vcdvar = var3(vcdB[i - v2], vcdB[i], vcdB[i + v2]);
            const float vcdaltvar = var3(vcdalt[i - v2], vcdalt[i], vcdalt[i + v2]);
            if (hcdaltvar < hcdvar) hcdB[i] = hcdalt[i];
            if (vcdaltvar < vcdvar) vcdB[i] = vcdalt[i];

            float hcd = hcdB[i], vcd = vcdB[i];
            if (isGreen(rr, cc)) {
                /* Interpolated red or blue along each axis. */
                const float ginth = -hcd + s[0];
                const float gintv = -vcd + s[0];
                if (hcd > 0.0f) {
                    if (3.0f * hcd > ginth + s[0])
                        hcd = -median3(ginth, s[-1], s[1]) + s[0];
                    else {
                        const float hwt = 1.0f - 3.0f * hcd / (EPS + ginth + s[0]);
                        hcd = hwt * hcd + (1.0f - hwt) * (-median3(ginth, s[-1], s[1]) + s[0]);
                    }
                }
                if (vcd > 0.0f) {
                    if (3.0f * vcd > gintv + s[0])
                        vcd = -median3(gintv, s[-v1], s[v1]) + s[0];
                    else {
                        const float vwt = 1.0f - 3.0f * vcd / (EPS + gintv + s[0]);
                        vcd = vwt * vcd
                              + (1.0f - vwt) * (-median3(gintv, s[-v1], s[v1]) + s[0]);
                    }
                }
                if (ginth > CLIP_PT) hcd = -median3(ginth, s[-1], s[1]) + s[0];
                if (gintv > CLIP_PT) vcd = -median3(gintv, s[-v1], s[v1]) + s[0];
            }
            else {
                /* Interpolated green along each axis. */
                const float ginth = hcd + s[0];
                const float gintv = vcd + s[0];
                if (hcd < 0.0f) {
                    if (3.0f * hcd < -(ginth + s[0]))
                        hcd = median3(ginth, s[-1], s[1]) - s[0];
                    else {
                        const float hwt = 1.0f + 3.0f * hcd / (EPS + ginth + s[0]);
                        hcd = hwt * hcd + (1.0f - hwt) * (median3(ginth, s[-1], s[1]) - s[0]);
                    }
                }
                if (vcd < 0.0f) {
                    if (3.0f * vcd < -(gintv + s[0]))
                        vcd = median3(gintv, s[-v1], s[v1]) - s[0];
                    else {
                        const float vwt = 1.0f + 3.0f * vcd / (EPS + gintv + s[0]);
                        vcd = vwt * vcd
                              + (1.0f - vwt) * (median3(gintv, s[-v1], s[v1]) - s[0]);
                    }
                }
                if (ginth > CLIP_PT) hcd = median3(ginth, s[-1], s[1]) - s[0];
                if (gintv > CLIP_PT) vcd = median3(gintv, s[-v1], s[v1]) - s[0];
                cddiffsq[i] = sq(vcd - hcd);
            }
            hcdB[i] = hcd;
            vcdB[i] = vcd;
        }

    /* Pass 4: vertical/horizontal weight at red and blue sites. */
    for (int rr = 6; rr < rr1 - 6; ++rr)
        for (int cc = 6; cc < cc1 - 6; ++cc) {
            if (isGreen(rr, cc)) continue;
            const int i = rr * ts + cc;
            const float *vc = vcdB + i, *hc = hcdB + i;
            const float uave = vc[0] + vc[-v1] + vc[-v2] + vc[-v3];
            const float dave = vc[0] + vc[v1] + vc[v2] + vc[v3];
            const float lave = hc[0] + hc[-1] + hc[-2] + hc[-3];
            const float rave = hc[0] + hc[1] + hc[2] + hc[3];

            /* Color-difference variance in each direction. */
            const float varu = sq(vc[0] - uave) + sq(vc[-v1] - uave) + sq(vc[-v2] - uave)
                               + sq(vc[-v3] - uave);
            const float vard = sq(vc[0] - dave) + sq(vc[v1] - dave) + sq(vc[v2] - dave)
                               + sq(vc[v3] - dave);
            const float varl = sq(hc[0] - lave) + sq(hc[-1] - lave) + sq(hc[-2] - lave)
                               + sq(hc[-3] - lave);
            const float varr = sq(hc[0] - rave) + sq(hc[1] - rave) + sq(hc[2] - rave)
                               + sq(hc[3] - rave);

            const float hwt = dirwts1[i - 1] / (dirwts1[i - 1] + dirwts1[i + 1]);
            const float vwt = dirwts0[i - v1] / (dirwts0[i + v1] + dirwts0[i - v1]);

            const float vcdvar = EPS_SQ + vwt * vard + (1.0f - vwt) * varu;
            const float hcdvar = EPS_SQ + hwt * varr + (1.0f - hwt) * varl;

            const float *dv = dgintv + i, *dh = dginth + i;
            const float varu1 = dv[0] + dv[-v1] + dv[-v2];
            const float vard1 = dv[0] + dv[v1] + dv[v2];
            const float varl1 = dh[0] + dh[-1] + dh[-2];
            const float varr1 = dh[0] + dh[1] + dh[2];
            const float vcdvar1 = EPS_SQ + vwt * vard1 + (1.0f - vwt) * varu1;
            const float hcdvar1 = EPS_SQ + hwt * varr1 + (1.0f - hwt) * varl1;

            const float varwt = hcdvar / (vcdvar + hcdvar);
            const float diffwt = hcdvar1 / (vcdvar1 + hcdvar1);

            /* Both agree on the direction: the more decisive; else the fluctuation. */
            hvwtB[i] = ((0.5f - varwt) * (0.5f - diffwt) > 0.0f
                        && std::fabs(0.5f - diffwt) < std::fabs(0.5f - varwt))
                           ? varwt
                           : diffwt;
        }

    /* Pass 5: Nyquist texture test at red and blue sites. */
    int nyRow0 = 0, nyRow1 = 0, nyCol0 = ts + 1, nyCol1 = 0;
    bool anyNyquist = false;
    for (int rr = 6; rr < rr1 - 6; ++rr)
        for (int cc = 6; cc < cc1 - 6; ++cc) {
            if (isGreen(rr, cc)) continue;
            const int i = rr * ts + cc;
            const float *cd = cddiffsq + i, *dq = delhvsqsum + i;
            const float test =
                GAUSS_ODD[0] * cd[0] + GAUSS_ODD[1] * (cd[-m1] + cd[p1] + cd[-p1] + cd[m1])
                + GAUSS_ODD[2] * (cd[-v2] + cd[-2] + cd[2] + cd[v2])
                + GAUSS_ODD[3] * (cd[-m2] + cd[p2] + cd[-p2] + cd[m2])
                - (GAUSS_GRAD[0] * dq[0] + GAUSS_GRAD[1] * (dq[-v1] + dq[1] + dq[-1] + dq[v1])
                   + GAUSS_GRAD[2] * (dq[-m1] + dq[p1] + dq[-p1] + dq[m1])
                   + GAUSS_GRAD[3] * (dq[-v2] + dq[-2] + dq[2] + dq[v2])
                   + GAUSS_GRAD[4] * (dq[-v2 - 1] + dq[-v2 + 1] + dq[-v1 - 2] + dq[-v1 + 2]
                                      + dq[v1 - 2] + dq[v1 + 2] + dq[v2 - 1] + dq[v2 + 1])
                   + GAUSS_GRAD[5] * (dq[-m2] + dq[p2] + dq[-p2] + dq[m2]));
            nyqutest[i] = test;
            if (test > 0.0f) {
                nyq[i] = 1;
                if (!anyNyquist) {
                    nyRow0 = rr;
                    anyNyquist = true;
                }
                nyRow1 = rr;
                nyCol0 = std::min(nyCol0, cc);
                nyCol1 = std::max(nyCol1, cc);
            }
        }
    const bool doNyquist = anyNyquist && nyRow0 != nyRow1 && nyCol0 != nyCol1;
    int nyR0 = 0, nyR1 = 0, nyC0 = 0, nyC1 = 0;
    if (doNyquist) {
        nyR0 = std::max(nyRow0, 8);
        nyR1 = std::min(nyRow1 + 1, rr1 - 8);
        nyC0 = std::max(nyCol0 - (nyCol0 & 1), 8);
        nyC1 = std::min(nyCol1 + 1, cc1 - 8);

        /* Majority filter over the eight same-color-class neighbors. */
        for (int rr = nyR0; rr < nyR1; ++rr)
            for (int cc = nyC0; cc < nyC1; ++cc) {
                if (isGreen(rr, cc)) continue;
                const int i = rr * ts + cc;
                const unsigned char *n = nyq + i;
                const int count = n[-v2] + n[-m1] + n[p1] + n[-2] + n[2] + n[-p1] + n[m1]
                                  + n[v2];
                nyq2[i] = count > 4 ? 1 : count < 4 ? 0 : nyq[i];
            }
        /* Area interpolation in Nyquist regions. */
        for (int rr = nyR0; rr < nyR1; ++rr)
            for (int cc = nyC0; cc < nyC1; ++cc) {
                const int i = rr * ts + cc;
                if (isGreen(rr, cc) || nyq2[i] == 0) continue;
                float sumcfa = 0, sumh = 0, sumv = 0, sumsqh = 0, sumsqv = 0, areawt = 0;
                for (int di = -6; di < 7; di += 2)
                    for (int dj = -6; dj < 7; dj += 2) {
                        const int j = i + di * ts + dj;
                        if (nyq2[j] == 0) continue;
                        const float *s = cfa + j;
                        const float c = s[0];
                        sumcfa += c;
                        sumh += s[-1] + s[1];
                        sumv += s[-v1] + s[v1];
                        sumsqh += sq(c - s[-1]) + sq(c - s[1]);
                        sumsqv += sq(c - s[-v1]) + sq(c - s[v1]);
                        areawt += 1.0f;
                    }
                sumh = sumcfa - 0.5f * sumh;
                sumv = sumcfa - 0.5f * sumv;
                areawt *= 0.5f;
                const float hcdvar = EPS_SQ + std::fabs(areawt * sumsqh - sumh * sumh);
                const float vcdvar = EPS_SQ + std::fabs(areawt * sumsqv - sumv * sumv);
                hvwtB[i] = hcdvar / (vcdvar + hcdvar);
            }
    }

    /* Pass 6: green at red and blue sites. */
    for (int rr = 8; rr < rr1 - 8; ++rr)
        for (int cc = 8; cc < cc1 - 8; ++cc) {
            if (isGreen(rr, cc)) continue;
            const int i = rr * ts + cc;
            const float *hv = hvwtB + i;
            const float alt = 0.25f * (hv[-m1] + hv[p1] + hv[-p1] + hv[m1]);
            const float w = std::fabs(0.5f - hv[0]) < std::fabs(0.5f - alt) ? alt : hv[0];
            hvwtB[i] = w;
            dgrb0[i] = w * vcdB[i] + (1.0f - w) * hcdB[i];
            green[i] = cfa[i] + dgrb0[i];
        }
    /* Green curvature inside Nyquist regions, for the refinement. */
    for (int rr = 8; rr < rr1 - 8; ++rr)
        for (int cc = 8; cc < cc1 - 8; ++cc) {
            const int i = rr * ts + cc;
            if (isGreen(rr, cc) || nyq2[i] == 0) continue;
            const float *g = green + i;
            dgrb2h[i] = sq(g[0] - 0.5f * (g[-1] + g[1]));
            dgrb2v[i] = sq(g[0] - 0.5f * (g[-v1] + g[v1]));
        }
    if (doNyquist) {
        auto quinc = [&](const float *b) {
            return EPS_SQ + G_QUINC[0] * b[0] + G_QUINC[1] * (b[-m1] + b[p1] + b[-p1] + b[m1])
                   + G_QUINC[2] * (b[-v2] + b[-2] + b[2] + b[v2])
                   + G_QUINC[3] * (b[-m2] + b[p2] + b[-p2] + b[m2]);
        };
        for (int rr = nyR0; rr < nyR1; ++rr)
            for (int cc = nyC0; cc < nyC1; ++cc) {
                const int i = rr * ts + cc;
                if (isGreen(rr, cc) || nyq2[i] == 0) continue;
                const float gvarh = quinc(dgrb2h + i);
                const float gvarv = quinc(dgrb2v + i);
                dgrb0[i] = (hcdB[i] * gvarv + vcdB[i] * gvarh) / (gvarv + gvarh);
                green[i] = cfa[i] + dgrb0[i];
            }
    }

    /* Pass 7: diagonal gradients at red/blue sites, squared diagonal differences at
       green sites. */
    for (int rr = 6; rr < rr1 - 6; ++rr)
        for (int cc = 6; cc < cc1 - 6; ++cc) {
            const int i = rr * ts + cc;
            const float *s = cfa + i;
            if (isGreen(rr, cc)) {
                dgrbsq1p[i] = sq(s[0] - s[-p1]) + sq(s[0] - s[p1]);
                dgrbsq1m[i] = sq(s[0] - s[-m1]) + sq(s[0] - s[m1]);
            }
            else {
                delp[i] = std::fabs(s[p1] - s[-p1]);
                delm[i] = std::fabs(s[m1] - s[-m1]);
            }
        }

    /* Pass 8: the other chroma at red and blue sites along diagonals. */
    for (int rr = 8; rr < rr1 - 8; ++rr)
        for (int cc = 8; cc < cc1 - 8; ++cc) {
            if (isGreen(rr, cc)) continue;
            const int i = rr * ts + cc;
            const float *s = cfa + i;
            const float crse = 2.0f * s[m1] / (EPS + s[0] + s[m2]);
            const float crnw = 2.0f * s[-m1] / (EPS + s[0] + s[-m2]);
            const float crne = 2.0f * s[p1] / (EPS + s[0] + s[p2]);
            const float crsw = 2.0f * s[-p1] / (EPS + s[0] + s[-p2]);
            auto est = [&](float cr, float nearV, float farV) {
                return std::fabs(1.0f - cr) < AR_THRESH ? s[0] * cr
                                                         : nearV + 0.5f * (s[0] - farV);
            };
            const float rbse = est(crse, s[m1], s[m2]);
            const float rbnw = est(crnw, s[-m1], s[-m2]);
            const float rbne = est(crne, s[p1], s[p2]);
            const float rbsw = est(crsw, s[-p1], s[-p2]);

            const float *dm = delm + i, *dp = delp + i;
            const float wtse = EPS + dm[0] + dm[m1] + dm[m2];
            const float wtnw = EPS + dm[0] + dm[-m1] + dm[-m2];
            const float wtne = EPS + dp[0] + dp[p1] + dp[p2];
            const float wtsw = EPS + dp[0] + dp[-p1] + dp[-p2];

            float rbm = (wtse * rbnw + wtnw * rbse) / (wtse + wtnw);
            float rbp = (wtne * rbsw + wtsw * rbne) / (wtne + wtsw);

            auto even = [&](const float *b) {
                return EPS_SQ + GAUSS_EVEN[0] * (b[-v1] + b[-1] + b[1] + b[v1])
                       + GAUSS_EVEN[1] * (b[-v2 - 1] + b[-v2 + 1] + b[-2 - v1] + b[2 - v1]
                                          + b[-2 + v1] + b[2 + v1] + b[v2 - 1] + b[v2 + 1]);
            };
            const float rbvarm = even(dgrbsq1m + i);
            const float rbvarp = even(dgrbsq1p + i);
            pmwt[i] = rbvarm / (rbvarp + rbvarm);

            /* Bound in regions of high saturation. */
            if (rbp < s[0]) {
                if (2.0f * rbp < s[0])
                    rbp = median3(rbp, s[-p1], s[p1]);
                else {
                    const float pwt = 2.0f * (s[0] - rbp) / (EPS + rbp + s[0]);
                    rbp = pwt * rbp + (1.0f - pwt) * median3(rbp, s[-p1], s[p1]);
                }
            }
            if (rbm < s[0]) {
                if (2.0f * rbm < s[0])
                    rbm = median3(rbm, s[-m1], s[m1]);
                else {
                    const float mwt = 2.0f * (s[0] - rbm) / (EPS + rbm + s[0]);
                    rbm = mwt * rbm + (1.0f - mwt) * median3(rbm, s[-m1], s[m1]);
                }
            }
            if (rbp > CLIP_PT) rbp = median3(rbp, s[-p1], s[p1]);
            if (rbm > CLIP_PT) rbm = median3(rbm, s[-m1], s[m1]);
            rbpB[i] = rbp;
            rbmB[i] = rbm;
        }

    /* Pass 9: the diagonal weight refined from neighbors; the R+B estimate. */
    for (int rr = 10; rr < rr1 - 10; ++rr)
        for (int cc = 10; cc < cc1 - 10; ++cc) {
            if (isGreen(rr, cc)) continue;
            const int i = rr * ts + cc;
            const float *pm = pmwt + i;
            const float alt = 0.25f * (pm[-m1] + pm[p1] + pm[-p1] + pm[m1]);
            if (std::fabs(0.5f - pm[0]) < std::fabs(0.5f - alt)) pmwt[i] = alt;
            rbint[i] = 0.5f * (cfa[i] + rbmB[i] * (1.0f - pmwt[i]) + rbpB[i] * pmwt[i]);
        }

    /* Pass 10: where the diagonal weight is more decisive than the axis weight, green
       again from the R+B estimate. */
    for (int rr = 12; rr < rr1 - 12; ++rr)
        for (int cc = 12; cc < cc1 - 12; ++cc) {
            if (isGreen(rr, cc)) continue;
            const int i = rr * ts + cc;
            if (std::fabs(0.5f - pmwt[i]) < std::fabs(0.5f - hvwtB[i])) continue;
            const float *s = cfa + i, *rb = rbint + i;
            const float cru = s[-v1] * 2.0f / (EPS + rb[0] + rb[-v2]);
            const float crd = s[v1] * 2.0f / (EPS + rb[0] + rb[v2]);
            const float crl = s[-1] * 2.0f / (EPS + rb[0] + rb[-2]);
            const float crr = s[1] * 2.0f / (EPS + rb[0] + rb[2]);
            auto est = [&](float cr, float nearV, float farV) {
                return std::fabs(1.0f - cr) < AR_THRESH ? rb[0] * cr
                                                         : nearV + 0.5f * (rb[0] - farV);
            };
            const float gu = est(cru, s[-v1], rb[-v2]);
            const float gd = est(crd, s[v1], rb[v2]);
            const float gl = est(crl, s[-1], rb[-2]);
            const float gr = est(crr, s[1], rb[2]);

            const float *d0 = dirwts0 + i, *d1 = dirwts1 + i;
            float gintv = (d0[-v1] * gd + d0[v1] * gu) / (d0[v1] + d0[-v1]);
            float ginth = (d1[-1] * gr + d1[1] * gl) / (d1[-1] + d1[1]);

            if (gintv < rb[0]) {
                if (2.0f * gintv < rb[0])
                    gintv = median3(gintv, s[-v1], s[v1]);
                else {
                    const float vwt = 2.0f * (rb[0] - gintv) / (EPS + gintv + rb[0]);
                    gintv = vwt * gintv + (1.0f - vwt) * median3(gintv, s[-v1], s[v1]);
                }
            }
            if (ginth < rb[0]) {
                if (2.0f * ginth < rb[0])
                    ginth = median3(ginth, s[-1], s[1]);
                else {
                    const float hwt = 2.0f * (rb[0] - ginth) / (EPS + ginth + rb[0]);
                    ginth = hwt * ginth + (1.0f - hwt) * median3(ginth, s[-1], s[1]);
                }
            }
            if (ginth > CLIP_PT) ginth = median3(ginth, s[-1], s[1]);
            if (gintv > CLIP_PT) gintv = median3(gintv, s[-v1], s[v1]);
            green[i] = ginth * (1.0f - hvwtB[i]) + gintv * hvwtB[i];
            dgrb0[i] = green[i] - cfa[i];
        }

    /* Pass 11: G-B out of G-R at blue sites. */
    for (int rr = 8; rr < rr1 - 8; ++rr)
        for (int cc = 8; cc < cc1 - 8; ++cc)
            if (color(rr, cc) == 2) {
                const int i = rr * ts + cc;
                dgrb1[i] = dgrb0[i];
                dgrb0[i] = 0.0f;
            }

    /* Pass 12: the missing chroma difference at red and blue sites from the four
       diagonal neighbors of the other color. */
    for (int rr = 14; rr < rr1 - 14; ++rr)
        for (int cc = 14; cc < cc1 - 14; ++cc) {
            const int col = color(rr, cc);
            if (col == 1) continue;
            const int i = rr * ts + cc;
            float *dst = col == 2 ? dgrb0 : dgrb1;      // blue lacks G-R, red G-B
            const float *d = dst + i;
            const float wtnw = 1.0f / (EPS + std::fabs(d[-m1] - d[m1])
                                       + std::fabs(d[-m1] - d[-m3]) + std::fabs(d[m1] - d[-m3]));
            const float wtne = 1.0f / (EPS + std::fabs(d[p1] - d[-p1])
                                       + std::fabs(d[p1] - d[p3]) + std::fabs(d[-p1] - d[p3]));
            const float wtsw = 1.0f / (EPS + std::fabs(d[-p1] - d[p1])
                                       + std::fabs(d[-p1] - d[m3]) + std::fabs(d[p1] - d[-p3]));
            const float wtse = 1.0f / (EPS + std::fabs(d[m1] - d[-m1])
                                       + std::fabs(d[m1] - d[-p3]) + std::fabs(d[-m1] - d[m3]));
            const float value =
                (wtnw * (1.325f * d[-m1] - 0.175f * d[-m3] - 0.075f * d[-m1 - 2]
                         - 0.075f * d[-m1 - v2])
                 + wtne * (1.325f * d[p1] - 0.175f * d[p3] - 0.075f * d[p1 + 2]
                           - 0.075f * d[p1 + v2])
                 + wtsw * (1.325f * d[-p1] - 0.175f * d[-p3] - 0.075f * d[-p1 - 2]
                           - 0.075f * d[-p1 - v2])
                 + wtse * (1.325f * d[m1] - 0.175f * d[m3] - 0.075f * d[m1 + 2]
                           - 0.075f * d[m1 + v2]))
                / (wtnw + wtne + wtsw + wtse);
            dst[i] = value;
        }

    /* Output: the tile interior, straight into the frame (interiors do not overlap).
       Red and blue are green minus the chroma, weighted over the cardinal neighbors at
       green sites. */
    const float ceiling = p.ceiling;
    for (int rr = MARGIN; rr < rr1 - MARGIN; ++rr) {
        const int y = top + rr;
        float *out = rgb.data() + (static_cast<size_t>(y) * p.W + (left + MARGIN)) * 3;
        for (int cc = MARGIN; cc < cc1 - MARGIN; ++cc, out += 3) {
            const int i = rr * ts + cc;
            const float g = green[i];
            float r, b;
            if (isGreen(rr, cc)) {
                const float *hv = hvwtB + i;
                const float temp = 1.0f / (hv[-v1] + 2.0f - hv[1] - hv[-1] + hv[v1]);
                auto chroma = [&](const float *d) {
                    return g - (hv[-v1] * d[-v1] + (1.0f - hv[1]) * d[1]
                                + (1.0f - hv[-1]) * d[-1] + hv[v1] * d[v1])
                                   * temp;
                };
                r = chroma(dgrb0 + i);
                b = chroma(dgrb1 + i);
            }
            else {
                r = g - dgrb0[i];
                b = g - dgrb1[i];
            }
            out[0] = std::clamp(r, 0.0f, ceiling);
            out[1] = std::clamp(g, 0.0f, ceiling);
            out[2] = std::clamp(b, 0.0f, ceiling);
        }
    }
}

} // namespace

bool Amaze(const Plane &p, std::vector<float> &rgb, const QAtomicInt *abort,
           const Progress *prog, int base, int span)
{
    const int W = p.W, H = p.H;
    rgb.resize(static_cast<size_t>(W) * H * 3);
    auto bilinearRows = [&](int y0, int y1, int x0, int x1) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                BilinearPixel(p, y, x, &rgb[(static_cast<size_t>(y) * W + x) * 3]);
    };
    /* Too small for a tile interior: bilinear. */
    if (W < 2 * MARGIN + 2 || H < 2 * MARGIN + 2) {
        bilinearRows(0, H, 0, W);
        return true;
    }

    /* Tile origins step by the interior from -MARGIN; one whose origin lies within a
       margin of the far edge has no interior (the tile before covers those rows). */
    const int step = TS - 2 * MARGIN;
    std::vector<std::pair<int, int>> origins;
    for (int t = -MARGIN; t + MARGIN < H; t += step)
        for (int l = -MARGIN; l + MARGIN < W; l += step)
            origins.emplace_back(t, l);

    const int n = static_cast<int>(origins.size());
    const bool ok = ParallelBlocks(n, kTilesPerBlock, abort, prog, base, span,
                                   [&](int k0, int k1) {
        Scratch scratch;
        for (int k = k0; k < k1; ++k)
            scratch.Run(p, origins[k].first, origins[k].second, rgb);
    });
    if (!ok) return false;

    /* The outer ring saw reflected data: bilinear there. */
    bilinearRows(0, BORDER, 0, W);
    bilinearRows(H - BORDER, H, 0, W);
    for (int y = BORDER; y < H - BORDER; ++y) {
        bilinearRows(y, y + 1, 0, BORDER);
        bilinearRows(y, y + 1, W - BORDER, W);
    }
    return true;
}

} // namespace DemosaicFloat
