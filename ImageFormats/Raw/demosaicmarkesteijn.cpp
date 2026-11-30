/*
    Markesteijn's demosaic for Fujifilm's 6x6 X-Trans mosaic, on the float mosaic of
    ImageFormats/Raw/demosaicfloat.h.

    The algorithm is Frank Markesteijn's, first published in Dave Coffin's dcraw
    (xtrans_interpolate, 2012), adapted to RawTherapee and optimized by Ingo Weyrich in
    2014: RawTherapee's rtengine/xtrans_demosaic.cc (dev branch, code dated 2018-04-18,
    https://www.rawtherapee.com), xtrans_interpolate and xtransborder_interpolate,
    GPL-3.0-or-later. Ported to C++ for Winnow from greycard's Rust port (crates/
    greycard-core/src/develop/xtrans.rs at b79fa10a, https://github.com/jessolmstead/
    greycard, GPL-3.0-or-later), whose buffers, guards and departures it keeps. The
    algorithm, its constants, its tiling (114 px tiles stepping by 98) and its pass
    structure are Markesteijn's and RawTherapee's. See THIRD_PARTY_NOTICES.md.

    This program is free software: you can redistribute it and/or modify it under the
    terms of the GNU General Public License as published by the Free Software
    Foundation, version 3 (Winnow is GPL-3.0-only; the sources above are "or later",
    which permits it).

    What it does on each tile:

      1. A green hexagon is mapped round every site once for the pattern: six greens
         round a red or blue site, the nearest of each color round a green one. The
         darkest and brightest of the six bound every green estimate at that site.
      2. Green at red and blue sites in four directions (horizontal, vertical and the
         two diagonals), each from the hexagon's greens along it, bounded as above.
      3. With three passes, green again from the now complete neighbors, the passes
         after the first on a second set of four directions, eight in all.
      4. Red and blue at the solitary green sites (the center of each 3x3 block) along
         each direction, then red at blue sites and blue at red, then red and blue in
         the 2x2 blocks of green, all as color differences against green.
      5. Each direction's picture in YPbPr, its second derivative along the direction,
         and from that a homogeneity map: how many of a site's 3x3 neighbors are within
         eight times the smallest derivative. The 5x5 sums pick the directions to
         average at each site.

    Greycard's departures from RawTherapee, kept here (greycard pins the rest bit-exact
    against RawTherapee; tst_demosaic pins this port against the same golden values):
      o Both pass counts judge homogeneity in YPbPr (RawTherapee uses CIELab through the
        camera matrix for three passes; darktable uses YPbPr for every count).
      o The homogeneity maps are zeroed for each tile, as dcraw has them.
      o The border's 3x3 weighted mean falls back to a 5x5 plain one for a color the
        3x3 does not hold, and to the site's own value where neither does.
      o The result is clamped to 0..max(1, largest sample), so highlights over 1 live.

    Threads: each band of tiles (a row of them) runs on its own scratch; bands write
    rows of their own.
*/

#include "ImageFormats/Raw/demosaicfloat.h"

/* No fused multiply-adds: Clang fuses a * b + c by default on arm64, which moves values
   by an ulp, and the homogeneity test then picks another direction here and there --
   1.2e-6 of the golden scene's sum. Unfused, the port is RawTherapee's to the bit
   (tst_demosaic). GCC on x86-64 and MSVC do not fuse by default. */
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>

namespace DemosaicFloat {

namespace {

constexpr int TS = 114;                     // tile side, as the reference
constexpr int TSH = TS / 2;                 // green bounds: one entry a pair of columns
constexpr int PLANE = TS * TS;              // one direction's tile
constexpr int MIN_SIZE = 32;                // under this either way: all border
constexpr int LW = TS - 8;                  // YPbPr side
constexpr int DW = TS - 10;                 // derivative side

/* The pattern as the algorithm reads it, and the hexagons round each phase. */
struct Layout
{
    int colors[6][6];                       // 0 R, 1 G, 2 B
    /* Offsets of the green hexagon round each site of the 3x3 phase: [0] in the
       mosaic's strides, [1] in a tile's. */
    ptrdiff_t allhex[2][3][3][8];
    int sgrow = 0, sgcol = 0;               // the solitary green: a 3x3 block's center
    bool rightShift[3];                     // rows of the 3x3 phase with two greens

    Layout(const uint8_t xt[6][6], int width)
    {
        for (int r = 0; r < 6; ++r)
            for (int c = 0; c < 6; ++c) colors[r][c] = xt[r][c];
        std::memset(allhex, 0, sizeof(allhex));
        static const int ORTH[12] = {1, 0, 0, 1, -1, 0, 0, -1, 1, 0, 0, 1};
        static const int PATT[2][16] = {
            {0, 1, 0, -1, 2, 0, -1, 0, 1, 1, 1, -1, 0, 0, 0, 0},
            {0, 1, 0, -2, 1, 0, -2, 0, 1, 1, -2, -2, 1, -1, -1, 1},
        };
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col) {
                const int gint = isgreen(row, col) ? 1 : 0;
                int ng = 0;
                for (int d = 0; d < 10; d += 2) {
                    const int r = row + ORTH[d] + 6;
                    const int c = col + ORTH[d + 2] + 6;
                    if (isgreen(r, c)) ng = 0;
                    else ++ng;
                    /* Four non-green sites round it: the solitary green. */
                    if (ng == 4) { sgrow = row; sgcol = col; }
                    if (ng == gint + 1)
                        for (int k = 0; k < 8; ++k) {
                            const int v = ORTH[d] * PATT[gint][k * 2]
                                          + ORTH[d + 1] * PATT[gint][k * 2 + 1];
                            const int h = ORTH[d + 2] * PATT[gint][k * 2]
                                          + ORTH[d + 3] * PATT[gint][k * 2 + 1];
                            const int at = k ^ ((gint * 2) & d);
                            allhex[0][row][col][at] = h + ptrdiff_t(v) * width;
                            allhex[1][row][col][at] = h + ptrdiff_t(v) * TS;
                        }
                }
            }
        for (int row = 0; row < 3; ++row) {
            int n = 0;
            for (int col = 0; col < 3; ++col) n += isgreen(row, col) ? 1 : 0;
            rightShift[row] = n == 2;
        }
    }

    int fcol(int row, int col) const { return colors[row % 6][col % 6]; }
    bool isgreen(int row, int col) const { return colors[row % 3][col % 3] == 1; }

    /* The first non-green column of row at or after from, short of to. */
    int firstNonGreen(int row, int from, int to) const
    {
        int col = from;
        while (col < to && isgreen(row, col)) ++col;
        return col;
    }
};

struct Bounds { float lo, hi; };

/* A tile's buffers, kept for a band. */
struct Scratch
{
    int passes, ndir;
    std::vector<float> rgb;                 // ndir directions of a tile of RGB
    std::vector<Bounds> gb;                 // the bounds on green, one a pair of columns
    std::vector<float> yuv;                 // Y, Pb, Pr of one direction
    std::vector<float> drv;                 // each direction's derivative
    std::vector<uint8_t> homo, homosum;

    explicit Scratch(int passes_)
        : passes(passes_), ndir(passes_ > 1 ? 8 : 4),
          rgb(size_t(ndir) * PLANE * 3, 0.0f), gb(size_t(TS) * TSH, {0.0f, 0.0f}),
          yuv(size_t(3) * LW * LW, 0.0f), drv(size_t(ndir) * DW * DW, 0.0f),
          homo(size_t(ndir) * PLANE, 0), homosum(size_t(ndir) * PLANE, 0) {}

    void tile(const Plane &p, const Layout &L, int top, int left, float *out);
};

inline float lim(float v, Bounds b) { return std::max(std::min(v, b.hi), b.lo); }

void Scratch::tile(const Plane &p, const Layout &L, int top, int left, float *out)
{
    const int width = p.W, height = p.H;
    const float *samples = p.s.data();
    int mrow = std::min(top + TS, height - 3);
    int mcol = std::min(left + TS, width - 3);
    auto raw = [samples](ptrdiff_t at) { return samples[at]; };

    /* The bounds on green at every non-green site: the darkest and brightest of its
       hexagon. RawTherapee's shortcut: a pair of neighboring sites shares the first
       one's. */
    auto hexBounds = [&](ptrdiff_t pix, const ptrdiff_t *hex) {
        Bounds b{3.4e38f, 0.0f};
        for (int k = 0; k < 6; ++k) {
            const float v = raw(pix + hex[k]);
            b.lo = std::min(b.lo, v);
            b.hi = std::max(b.hi, v);
        }
        return b;
    };
    for (int row = top; row < mrow; ++row) {
        const int leftstart = L.firstNonGreen(row, left, mcol);
        const int coloffset = L.rightShift[row % 3] ? 3 : 1 + (L.fcol(row, leftstart + 1) & 1);
        auto slot = [&](int col) { return size_t(row - top) * TSH + ((col - left) >> 1); };
        auto pix = [&](int col) { return ptrdiff_t(row) * width + col; };
        if (coloffset == 3) {
            const ptrdiff_t *hex = L.allhex[0][row % 3][leftstart % 3];
            for (int col = leftstart; col < mcol; col += 3) gb[slot(col)] = hexBounds(pix(col), hex);
        }
        else {
            int col = leftstart;
            if (coloffset == 2) {
                gb[slot(col)] = hexBounds(pix(col), L.allhex[0][row % 3][col % 3]);
                col += 2;
            }
            const ptrdiff_t *hex = L.allhex[0][row % 3][col % 3];
            while (col + 1 < mcol) {
                const Bounds b = hexBounds(pix(col), hex);
                gb[slot(col)] = b;
                gb[slot(col + 1)] = b;
                col += 3;
            }
            if (col < mcol) gb[slot(col)] = hexBounds(pix(col), hex);
        }
    }
    auto bounds = [&](int row, int col) {
        return gb[size_t(row - top) * TSH + ((col - left) >> 1)];
    };

    /* The mosaic into the first four directions. */
    std::fill(rgb.begin(), rgb.begin() + size_t(PLANE) * 3, 0.0f);
    for (int row = top; row < mrow; ++row)
        for (int col = left; col < mcol; ++col) {
            const size_t q = size_t(row - top) * TS + (col - left);
            rgb[q * 3 + L.fcol(row, col)] = samples[size_t(row) * width + col];
        }
    for (int d = 1; d < 4; ++d)
        std::copy(rgb.begin(), rgb.begin() + size_t(PLANE) * 3,
                  rgb.begin() + size_t(d) * PLANE * 3);

    /* Green horizontally, vertically and along both diagonals. */
    for (int row = top; row < mrow; ++row) {
        const int leftstart = L.firstNonGreen(row, left, mcol);
        int coloffset = L.rightShift[row % 3] ? 3 : 1 + (L.fcol(row, leftstart + 1) & 1);
        auto estimates = [&](int col, const ptrdiff_t *hex, float color[4]) {
            const ptrdiff_t pix = ptrdiff_t(row) * width + col;
            auto q = [&](ptrdiff_t k) { return raw(pix + k); };
            color[0] = 0.6796875f * (q(hex[1]) + q(hex[0]))
                       - 0.1796875f * (q(2 * hex[1]) + q(2 * hex[0]));
            color[1] = 0.87109375f * q(hex[3]) + q(hex[2]) * 0.12890625f
                       + 0.359375f * (q(0) - q(-hex[2]));
            for (int c = 0; c < 2; ++c)
                color[2 + c] = 0.640625f * q(hex[4 + c]) + 0.359375f * q(-2 * hex[4 + c])
                               + 0.12890625f * (2.0f * q(0) - q(3 * hex[4 + c])
                                                - q(-3 * hex[4 + c]));
        };
        float color[4];
        if (coloffset == 3) {
            const ptrdiff_t *hex = L.allhex[0][row % 3][leftstart % 3];
            for (int col = leftstart; col < mcol; col += 3) {
                estimates(col, hex, color);
                const Bounds b = bounds(row, col);
                const size_t q = size_t(row - top) * TS + (col - left);
                for (int c = 0; c < 4; ++c)
                    rgb[(size_t(c) * PLANE + q) * 3 + 1] = lim(color[c], b);
            }
        }
        else {
            const ptrdiff_t *hexmod[2] = {L.allhex[0][row % 3][leftstart % 3],
                                          L.allhex[0][row % 3][(leftstart + coloffset) % 3]};
            int col = leftstart, hexindex = 0;
            while (col < mcol) {
                estimates(col, hexmod[hexindex], color);
                const Bounds b = bounds(row, col);
                const size_t q = size_t(row - top) * TS + (col - left);
                for (int c = 0; c < 4; ++c)
                    rgb[(size_t(c ^ 1) * PLANE + q) * 3 + 1] = lim(color[c], b);
                col += coloffset;
                coloffset ^= 3;
                hexindex ^= 1;
            }
        }
    }

    /* rix is a site's index in pixels, its direction included. */
    float *R = rgb.data();
    auto at = [R](ptrdiff_t rix, int ch) -> float & { return R[rix * 3 + ch]; };
    auto tilePx = [&](int row, int col) { return ptrdiff_t(row - top) * TS + (col - left); };
    const ptrdiff_t ts = TS, plane = PLANE;
    ptrdiff_t base = 0;
    for (int pass = 0; pass < passes; ++pass) {
        if (pass == 1) {
            /* The second set of four directions starts as the first. */
            std::copy(rgb.begin(), rgb.begin() + size_t(4) * PLANE * 3,
                      rgb.begin() + size_t(4) * PLANE * 3);
            base = 4 * plane;
        }

        /* Green again, from the interpolated values of closer sites. */
        if (pass > 0) {
            for (int row = top + 2; row < mrow - 2; ++row) {
                const int leftstart = L.firstNonGreen(row, left + 2, mcol - 2);
                int coloffset = L.rightShift[row % 3] ? 3
                                                      : 1 + (L.fcol(row, leftstart + 1) & 1);
                int f = L.fcol(row, leftstart);
                auto refine = [&](ptrdiff_t rix, ptrdiff_t hex, int f, Bounds b) {
                    const float val = 0.33333333f * (at(rix - 2 * hex, 1)
                                                     + 2.0f * (at(rix + hex, 1) - at(rix + hex, f))
                                                     - at(rix - 2 * hex, f))
                                      + at(rix, f);
                    at(rix, 1) = lim(val, b);
                };
                if (coloffset == 3) {
                    const ptrdiff_t *hex = L.allhex[1][row % 3][leftstart % 3];
                    for (int col = leftstart; col < mcol - 2; col += coloffset) {
                        const Bounds b = bounds(row, col);
                        for (int d = 3; d < 6; ++d)
                            refine(base + (d - 2) * plane + tilePx(row, col), hex[d], f, b);
                        f ^= 2;
                    }
                }
                else {
                    const ptrdiff_t *hexmod[2] = {
                        L.allhex[1][row % 3][leftstart % 3],
                        L.allhex[1][row % 3][(leftstart + coloffset) % 3]};
                    int col = leftstart, hexindex = 0;
                    while (col < mcol - 2) {
                        const ptrdiff_t *hex = hexmod[hexindex];
                        const Bounds b = bounds(row, col);
                        for (int d = 3; d < 6; ++d)
                            refine(base + ptrdiff_t((d - 2) ^ 1) * plane + tilePx(row, col),
                                   hex[d], f, b);
                        col += coloffset;
                        coloffset ^= 3;
                        f ^= coloffset & 2;
                        hexindex ^= 1;
                    }
                }
            }
        }

        /* Red and blue at the solitary green sites. */
        {
            const int sgstartcol = (left - L.sgcol + 4) / 3 * 3 + L.sgcol;
            float color[3][6] = {};
            for (int row = (top - L.sgrow + 4) / 3 * 3 + L.sgrow; row < mrow - 2; row += 3) {
                int h = L.fcol(row, sgstartcol + 1);
                for (int col = sgstartcol; col < mcol - 2; col += 3) {
                    ptrdiff_t rix = base + tilePx(row, col);
                    float diff[6] = {};
                    ptrdiff_t i = 1;
                    for (int d = 0; d < 6; ++d) {
                        for (int c = 0; c < 2; ++c) {
                            const ptrdiff_t o = i << c;
                            const float g = 2.0f * at(rix, 1) - at(rix + o, 1) - at(rix - o, 1);
                            color[h][d] = g + at(rix + o, h) + at(rix - o, h);
                            if (d > 1) {
                                const float e = at(rix + o, 1) - at(rix - o, 1)
                                                - at(rix + o, h) + at(rix - o, h);
                                diff[d] += e * e + g * g;
                            }
                            h ^= 2;
                        }
                        if (d > 2 && (d & 1) && diff[d - 1] < diff[d])
                            for (int c = 0; c < 2; ++c) color[c * 2][d] = color[c * 2][d - 1];
                        if ((d & 1) || d < 2) {
                            for (int c = 0; c < 2; ++c) at(rix, c * 2) = 0.5f * color[c * 2][d];
                            rix += plane;
                        }
                        i ^= ts ^ 1;
                        h ^= 2;
                    }
                    h ^= 2;
                }
            }
        }

        /* Red at blue sites and blue at red. */
        for (int row = top + 3; row < mrow - 3; ++row) {
            const int leftstart = L.firstNonGreen(row, left + 3, mcol - 1);
            const ptrdiff_t c = (row - L.sgrow) % 3 != 0 ? ts : 1;
            const ptrdiff_t h = 3 * (c ^ ts ^ 1);
            auto fill = [&](int col, int f) {
                ptrdiff_t rix = base + tilePx(row, col);
                for (ptrdiff_t d = 0; d < 4; ++d) {
                    const float g = at(rix, 1);
                    const bool alongC =
                        d > 1 || ((d ^ c) & 1) != 0
                        || (std::fabs(g - at(rix + c, 1)) + std::fabs(g - at(rix - c, 1)))
                               < 2.0f * (std::fabs(g - at(rix + h, 1))
                                         + std::fabs(g - at(rix - h, 1)));
                    const ptrdiff_t i = alongC ? c : h;
                    at(rix, f) = g + 0.5f * (at(rix + i, f) + at(rix - i, f)
                                             - at(rix + i, 1) - at(rix - i, 1));
                    rix += plane;
                }
            };
            int f = 2 - L.fcol(row, leftstart);
            int col = leftstart;
            if (L.rightShift[row % 3]) {
                for (; col < mcol - 3; col += 3) {
                    fill(col, f);
                    f ^= 2;
                }
            }
            else {
                int coloffset = L.fcol(row, leftstart + 1) == 1 ? 2 : 1;
                while (col < mcol - 3) {
                    fill(col, f);
                    col += coloffset;
                    coloffset ^= 3;
                    f ^= coloffset & 2;
                }
            }
        }

        /* Red and blue in the 2x2 blocks of green. */
        {
            int topstart = top + 2;
            while (topstart < mrow - 2 && (topstart - L.sgrow) % 3 == 0) ++topstart;
            int leftstart = left + 2;
            while (leftstart < mcol - 2 && (leftstart - L.sgcol) % 3 == 0) ++leftstart;
            const int coloffsetstart = 2 - (L.fcol(topstart, leftstart + 1) & 1);
            for (int row = topstart; row < mrow - 2; ++row) {
                if ((row - L.sgrow) % 3 == 0) continue;
                const ptrdiff_t *hexmod[2] = {
                    L.allhex[1][row % 3][leftstart % 3],
                    L.allhex[1][row % 3][(leftstart + coloffsetstart) % 3]};
                int col = leftstart, coloffset = coloffsetstart, hexindex = 0;
                while (col < mcol - 2) {
                    ptrdiff_t rix = base + tilePx(row, col);
                    const ptrdiff_t *hex = hexmod[hexindex];
                    for (int d = 0; d < ndir; d += 2) {
                        const ptrdiff_t h0 = hex[d], h1 = hex[d + 1];
                        if (h0 + h1 != 0) {
                            const float g = 3.0f * at(rix, 1) - 2.0f * at(rix + h0, 1)
                                            - at(rix + h1, 1);
                            for (int cc : {0, 2})
                                at(rix, cc) = (g + 2.0f * at(rix + h0, cc) + at(rix + h1, cc))
                                              * 0.33333333f;
                        }
                        else {
                            const float g = 2.0f * at(rix, 1) - at(rix + h0, 1) - at(rix + h1, 1);
                            for (int cc : {0, 2})
                                at(rix, cc) = (g + at(rix + h0, cc) + at(rix + h1, cc)) * 0.5f;
                        }
                        rix += plane;
                    }
                    col += coloffset;
                    coloffset ^= 3;
                    hexindex ^= 1;
                }
            }
        }
    }

    /* Each direction in YPbPr (ITU-R BT.2020), and its second derivative along the
       direction. */
    mrow -= top;
    mcol -= left;
    static const int dir[4] = {1, TS, TS + 1, TS - 1};
    for (int d = 0; d < ndir; ++d) {
        for (int row = 4; row < mrow - 4; ++row)
            for (int col = 4; col < mcol - 4; ++col) {
                const size_t q = (size_t(d) * PLANE + size_t(row) * TS + col) * 3;
                const float r = rgb[q], g = rgb[q + 1], b = rgb[q + 2];
                const float y = 0.2627f * r + 0.6780f * g + 0.0593f * b;
                const size_t o = size_t(row - 4) * LW + (col - 4);
                yuv[o] = y;
                yuv[size_t(LW) * LW + o] = (b - y) * 0.56433f;
                yuv[size_t(2) * LW * LW + o] = (r - y) * 0.67815f;
            }
        const ptrdiff_t f = dir[d & 3] == 1 ? 1 : dir[d & 3] - 8;
        for (int row = 5; row < mrow - 5; ++row)
            for (int col = 5; col < mcol - 5; ++col) {
                const ptrdiff_t o = ptrdiff_t(row - 4) * LW + (col - 4);
                float sum = 0.0f;
                for (int k = 0; k < 3; ++k) {
                    const float *v = yuv.data() + size_t(k) * LW * LW;
                    const float s = 2.0f * v[o] - v[o + f] - v[o - f];
                    sum += s * s;
                }
                drv[size_t(d) * DW * DW + size_t(row - 5) * DW + (col - 5)] = sum;
            }
    }

    /* Homogeneity maps: how many of the 3x3 round a site are within eight times the
       least derivative of any direction there. */
    std::fill(homo.begin(), homo.end(), 0);
    auto drvAt = [&](int d, int r, int c) {
        return drv[size_t(d) * DW * DW + size_t(r - 5) * DW + (c - 5)];
    };
    for (int row = 6; row < mrow - 6; ++row)
        for (int col = 6; col < mcol - 6; ++col) {
            float tr = 3.4e38f;
            for (int d = 0; d < ndir; ++d) tr = std::min(tr, drvAt(d, row, col));
            tr *= 8.0f;
            for (int d = 0; d < ndir; ++d) {
                uint8_t count = 0;
                for (int r = row - 1; r <= row + 1; ++r)
                    for (int c = col - 1; c <= col + 1; ++c)
                        count += drvAt(d, r, c) <= tr ? 1 : 0;
                homo[size_t(d) * PLANE + size_t(row) * TS + col] = count;
            }
        }

    if (height - top < TS + 4) mrow = height - top + 2;
    if (width - left < TS + 4) mcol = width - left + 2;

    /* Their 5x5 sums, by columns of five then rows of five. */
    const int row0 = std::min(top, 8), col0 = std::min(left, 8);
    uint8_t columns[TS];
    for (int d = 0; d < ndir; ++d) {
        const uint8_t *hd = homo.data() + size_t(d) * PLANE;
        for (int row = row0; row < mrow - 8; ++row) {
            for (int col = col0 - 2; col < mcol - 6; ++col) {
                int s = 0;
                for (int r = row - 2; r <= row + 2; ++r) s += hd[size_t(r) * TS + col];
                columns[col] = uint8_t(s);
            }
            for (int col = col0; col < mcol - 8; ++col) {
                int s = 0;
                for (int k = col - 2; k <= col + 2; ++k) s += columns[k];
                homosum[size_t(d) * PLANE + size_t(row) * TS + col] = uint8_t(s);
            }
        }
    }

    /* The average of the most homogeneous directions. */
    for (int row = row0; row < mrow - 8; ++row) {
        float *line = out + size_t(row + top) * width * 3;
        for (int col = col0; col < mcol - 8; ++col) {
            uint8_t hm[8] = {};
            for (int d = 0; d < ndir; ++d) hm[d] = homosum[size_t(d) * PLANE + size_t(row) * TS + col];
            uint8_t mx = 0;
            for (int d = 0; d < ndir; ++d) mx = std::max(mx, hm[d]);
            mx = uint8_t(mx - (mx >> 3));
            for (int d = 4; d < ndir; ++d) {
                if (hm[d - 4] < hm[d]) hm[d - 4] = 0;
                else if (hm[d - 4] > hm[d]) hm[d] = 0;
            }
            float avg[3] = {0, 0, 0};
            float n = 0.0f;
            for (int d = 0; d < ndir; ++d)
                if (hm[d] >= mx) {
                    const size_t q = (size_t(d) * PLANE + size_t(row) * TS + col) * 3;
                    for (int c = 0; c < 3; ++c) avg[c] += rgb[q + c];
                    n += 1.0f;
                }
            float *px = line + size_t(col + left) * 3;
            for (int c = 0; c < 3; ++c) px[c] = std::max(avg[c] / n, 0.0f);
        }
    }
}

/* The plain mean of color c in the 5x5 round (row, col), for a border site whose 3x3
   holds none of it. */
bool widerMean(const Plane &p, const Layout &L, int row, int col, int c, float &mean)
{
    float sum = 0.0f;
    int n = 0;
    for (int y = std::max(row - 2, 0); y <= std::min(row + 2, p.H - 1); ++y)
        for (int x = std::max(col - 2, 0); x <= std::min(col + 2, p.W - 1); ++x)
            if (L.fcol(y, x) == c) {
                sum += p.at(y, x);
                ++n;
            }
    if (n == 0) return false;
    mean = sum / float(n);
    return true;
}

/* The frame's outer border sites, from a weighted mean of each color in their 3x3, as
   the reference's border routine: the tiles do not reach them. */
void borderInterpolate(const Plane &p, const Layout &L, int border, float *out)
{
    static const float WEIGHT[3][3] = {{0.25f, 0.5f, 0.25f}, {0.5f, 0.0f, 0.5f},
                                       {0.25f, 0.5f, 0.25f}};
    const int W = p.W, H = p.H;
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &rr) {
        for (int row = rr.start; row < rr.end; ++row) {
            const bool innerRow = row >= border && row + border < H;
            for (int col = 0; col < W; ++col) {
                if (innerRow && col >= border && col + border < W) continue;
                float sum[3] = {0, 0, 0}, weight[3] = {0, 0, 0};
                for (int y = std::max(row - 1, 0); y <= std::min(row + 1, H - 1); ++y)
                    for (int x = std::max(col - 1, 0); x <= std::min(col + 1, W - 1); ++x) {
                        const float w = WEIGHT[y + 1 - row][x + 1 - col];
                        const int f = L.fcol(y, x);
                        sum[f] += p.at(y, x) * w;
                        weight[f] += w;
                    }
                const int own = L.fcol(row, col);
                const float value = p.at(row, col);
                float *px = out + (size_t(row) * W + col) * 3;
                for (int c = 0; c < 3; ++c) {
                    float wide;
                    px[c] = c == own              ? value
                            : weight[c] > 0.0f    ? sum[c] / weight[c]
                            : widerMean(p, L, row, col, c, wide) ? wide
                                                                 : value;
                }
            }
        }
    });
}

}   // namespace

bool Markesteijn(const Plane &p, int passes, std::vector<float> &rgb,
                 const QAtomicInt *abort, const Progress *prog, int base, int span)
{
    if (!p.xtrans || p.W <= 0 || p.H <= 0) return false;
    passes = passes > 1 ? 3 : 1;
    const int W = p.W, H = p.H;
    const Layout L(p.xt, W);
    rgb.assign(size_t(W) * H * 3, 0.0f);
    if (W < MIN_SIZE || H < MIN_SIZE) {
        borderInterpolate(p, L, std::max(W, H), rgb.data());
    }
    else {
        /* One band of tiles a block; each band writes rows of its own. */
        std::vector<int> tops;
        for (int top = 3; top < H - 19; top += TS - 16) tops.push_back(top);
        const bool ok = ParallelBlocks(int(tops.size()), 1, abort, prog, base, span,
                                       [&](int b0, int b1) {
            Scratch scratch(passes);
            for (int b = b0; b < b1; ++b)
                for (int left = 3; left < W - 19; left += TS - 16)
                    scratch.tile(p, L, tops[size_t(b)], left, rgb.data());
        });
        if (!ok) return false;
        borderInterpolate(p, L, passes > 1 ? 8 : 11, rgb.data());
    }
    const float ceiling = p.ceiling;
    const size_t n = rgb.size();
    cv::parallel_for_(cv::Range(0, int((n + 65535) / 65536)), [&](const cv::Range &r) {
        for (int b = r.start; b < r.end; ++b) {
            const size_t a = size_t(b) * 65536, e = std::min(n, a + 65536);
            for (size_t i = a; i < e; ++i) rgb[i] = std::clamp(rgb[i], 0.0f, ceiling);
        }
    });
    return true;
}

}   // namespace DemosaicFloat
