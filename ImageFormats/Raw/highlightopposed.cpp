#include "ImageFormats/Raw/highlightopposed.h"
#include <opencv2/core.hpp>
#include <algorithm>
#include <cmath>

/*
    Inpaint opposed (ported from greycard, its trial A2). See the header for the method, its sources and its licence; the
    constants and the order of every step are greycard's highlights.rs (from darktable's
    opposed.c). What differs is the buffer: greycard copies the mosaic into floats with
    the white balance applied, this reads the uint16 mosaic through a per-channel scale
    and returns only the photosites it rebuilds, so a 60 MP frame costs no second mosaic.
*/

namespace HighlightOpposed {

namespace {

/* darktable's dilation footprint, in 3x3 blocks: the full 3x3, then a ring out to three
   blocks with the corners cut. (dx, dy), as greycard lists it. */
constexpr int kDilation[45][2] = {
    { 0, 0}, {-1,-1}, { 0,-1}, { 1,-1}, {-1, 0}, { 1, 0}, {-1, 1}, { 0, 1}, { 1, 1},
    {-2,-3}, {-1,-3}, { 0,-3}, { 1,-3}, { 2,-3},
    {-3,-2}, {-2,-2}, {-1,-2}, { 0,-2}, { 1,-2}, { 2,-2}, { 3,-2},
    {-3,-1}, {-2,-1}, { 2,-1}, { 3,-1},
    {-3, 0}, {-2, 0}, { 2, 0}, { 3, 0},
    {-3, 1}, {-2, 1}, { 2, 1}, { 3, 1},
    {-3, 2}, {-2, 2}, {-1, 2}, { 0, 2}, { 1, 2}, { 2, 2}, { 3, 2},
    {-2, 3}, {-1, 3}, { 0, 3}, { 1, 3}, { 2, 3},
};

struct View
{
    const uint16_t *cfa;
    int W, H;
    const int *colors;
    const float *k;
    const float *clips;

    int Color(int x, int y) const { return colors[((y & 1) << 1) | (x & 1)]; }
    float Get(int x, int y, int c) const {
        return static_cast<float>(cfa[static_cast<size_t>(y) * W + x]) * k[c];
    }

    /* The opposed average at (x, y) of color c: per-channel means of the 3x3
       neighborhood, cube-rooted, the mean of the two other channels, cubed back. Also
       whether every photosite of the neighborhood is clipped. */
    float RefAvg(int x, int y, int c, bool &allClipped) const {
        float sum[3] = {0, 0, 0};
        int cnt[3] = {0, 0, 0};
        allClipped = true;
        const int y0 = std::max(0, y - 1), y1 = std::min(H - 1, y + 1);
        const int x0 = std::max(0, x - 1), x1 = std::min(W - 1, x + 1);
        for (int ny = y0; ny <= y1; ++ny)
            for (int nx = x0; nx <= x1; ++nx) {
                const int kc = Color(nx, ny);
                const float v = Get(nx, ny, kc);
                allClipped = allClipped && v >= clips[kc];
                sum[kc] += std::max(v, 0.0f);
                cnt[kc] += 1;
            }
        auto mean = [&](int kc) {
            return cnt[kc] > 0 ? std::cbrt(sum[kc] / static_cast<float>(cnt[kc])) : 0.0f;
        };
        const float root = 0.5f * (mean((c + 1) % 3) + mean((c + 2) % 3));
        return root * root * root;
    }
};

} // namespace

bool BayerColors(CfaPattern pattern, int colors[4])
{
    static const int RGGB[4] = {0, 1, 1, 2};
    static const int BGGR[4] = {2, 1, 1, 0};
    static const int GRBG[4] = {1, 0, 2, 1};
    static const int GBRG[4] = {1, 2, 0, 1};
    const int *t = nullptr;
    switch (pattern) {
    case CfaPattern::RGGB: t = RGGB; break;
    case CfaPattern::BGGR: t = BGGR; break;
    case CfaPattern::GRBG: t = GRBG; break;
    case CfaPattern::GBRG: t = GBRG; break;
    default: return false;
    }
    for (int i = 0; i < 4; ++i) colors[i] = t[i];
    return true;
}

std::vector<Site> Sites(const uint16_t *cfa, int W, int H, const int colors[4],
                        const float k[3], const float clips[3], Stats &stats)
{
    stats = Stats();
    if (!cfa || W <= 0 || H <= 0) return {};
    const View v{cfa, W, H, colors, k, clips};

    /* Clipped mask per channel on a grid of 3x3 blocks, one bit per channel. A row of
       blocks per task: each writes only its own row. */
    const int mw = (W + 2) / 3, mh = (H + 2) / 3;
    std::vector<uint8_t> mask(static_cast<size_t>(mw) * mh, 0);
    std::vector<size_t> rowClipped(static_cast<size_t>(mh), 0);
    cv::parallel_for_(cv::Range(0, mh), [&](const cv::Range &r) {
        for (int by = r.start; by < r.end; ++by) {
            size_t n = 0;
            uint8_t *row = mask.data() + static_cast<size_t>(by) * mw;
            for (int y = 3 * by; y < std::min(3 * by + 3, H); ++y)
                for (int x = 0; x < W; ++x) {
                    const int c = v.Color(x, y);
                    if (v.Get(x, y, c) >= clips[c]) {
                        row[x / 3] |= static_cast<uint8_t>(1u << c);
                        ++n;
                    }
                }
            rowClipped[static_cast<size_t>(by)] = n;
        }
    });
    for (size_t n : rowClipped) stats.clipped += n;
    if (stats.clipped == 0) return {};

    /* Dilate each channel's mask by about three blocks, so the photosites just outside
       the clipped areas are found. The outer three blocks keep their own mask, as the
       reference does. */
    std::vector<uint8_t> dilated(mask.size(), 0);
    cv::parallel_for_(cv::Range(0, mh), [&](const cv::Range &r) {
        for (int by = r.start; by < r.end; ++by)
            for (int bx = 0; bx < mw; ++bx) {
                const size_t i = static_cast<size_t>(by) * mw + bx;
                const bool safe = bx >= 3 && by >= 3 && bx < mw - 3 && by < mh - 3;
                if (!safe) { dilated[i] = mask[i]; continue; }
                uint8_t o = 0;
                for (const auto &d : kDilation)
                    o |= mask[static_cast<size_t>(by + d[1]) * mw + (bx + d[0])];
                dilated[i] = o;
            }
    });

    /* Chrominance offset: unclipped photosites near clipped ones, what they read minus
       what the opposed average would have guessed. Per row, then summed in row order,
       so the offset is the same to the bit whatever the thread count. */
    const float lo[3] = {kLowClip * clips[0], kLowClip * clips[1], kLowClip * clips[2]};
    std::vector<double> rowSums(static_cast<size_t>(H) * 3, 0.0);
    std::vector<size_t> rowVotes(static_cast<size_t>(H) * 3, 0);
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y) {
            double s[3] = {0, 0, 0};
            size_t n[3] = {0, 0, 0};
            const size_t brow = static_cast<size_t>(y / 3) * mw;
            for (int x = 0; x < W; ++x) {
                const int c = v.Color(x, y);
                const float val = v.Get(x, y, c);
                if (val > lo[c] && val < clips[c] && (dilated[brow + x / 3] & (1u << c))) {
                    bool all;
                    s[c] += static_cast<double>(val - v.RefAvg(x, y, c, all));
                    ++n[c];
                }
            }
            for (int c = 0; c < 3; ++c) {
                rowSums[static_cast<size_t>(y) * 3 + c] = s[c];
                rowVotes[static_cast<size_t>(y) * 3 + c] = n[c];
            }
        }
    });
    double sums[3] = {0, 0, 0};
    for (int y = 0; y < H; ++y)
        for (int c = 0; c < 3; ++c) {
            sums[c] += rowSums[static_cast<size_t>(y) * 3 + c];
            stats.votes[c] += rowVotes[static_cast<size_t>(y) * 3 + c];
        }
    for (int c = 0; c < 3; ++c)
        stats.chrominance[c] = stats.votes[c] > kMinVotes
            ? static_cast<float>(sums[c] / static_cast<double>(stats.votes[c])) : 0.0f;
    const float white = std::max({clips[0], clips[1], clips[2]}) / kClipMagic;

    /* The fill: never below what the photosite reads; nothing unclipped around it, the
       neutral white. Only rows with a clipped block are scanned. */
    std::vector<std::vector<Site>> rows(static_cast<size_t>(H));
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y) {
            if (!rowClipped[static_cast<size_t>(y / 3)]) continue;
            auto &out = rows[static_cast<size_t>(y)];
            for (int x = 0; x < W; ++x) {
                const int c = v.Color(x, y);
                const float val = v.Get(x, y, c);
                if (val < clips[c]) continue;
                bool all;
                const float ref = v.RefAvg(x, y, c, all);
                const float f = all ? white : std::max(val, ref + stats.chrominance[c]);
                out.push_back({static_cast<size_t>(y) * W + x, f});
            }
        }
    });
    std::vector<Site> sites;
    sites.reserve(stats.clipped);
    for (auto &r : rows) sites.insert(sites.end(), r.begin(), r.end());
    return sites;
}

void MeasureLevels(const RawImage &raw, float level[3])
{
    level[0] = level[1] = level[2] = 1.0f;
    int colors[4];
    if (!raw.isValid() || raw.white == 0 || !BayerColors(raw.pattern, colors)) return;
    const int W = raw.width, H = raw.height;
    const size_t n = static_cast<size_t>(W) * H;

    std::vector<uint16_t> rowMax(static_cast<size_t>(H) * 3, 0);
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y) {
            uint16_t m[3] = {0, 0, 0};
            const uint16_t *p = raw.cfa.data() + static_cast<size_t>(y) * W;
            for (int x = 0; x < W; ++x) {
                const int c = colors[((y & 1) << 1) | (x & 1)];
                m[c] = std::max(m[c], p[x]);
            }
            for (int c = 0; c < 3; ++c) rowMax[static_cast<size_t>(y) * 3 + c] = m[c];
        }
    });
    uint16_t chMax[3] = {0, 0, 0};
    for (int y = 0; y < H; ++y)
        for (int c = 0; c < 3; ++c)
            chMax[c] = std::max(chMax[c], rowMax[static_cast<size_t>(y) * 3 + c]);

    constexpr float kPile = 0.995f;
    const float floorAt[3] = {chMax[0] * kPile, chMax[1] * kPile, chMax[2] * kPile};
    std::vector<size_t> rowCount(static_cast<size_t>(H) * 3, 0);
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y) {
            size_t k[3] = {0, 0, 0};
            const uint16_t *p = raw.cfa.data() + static_cast<size_t>(y) * W;
            for (int x = 0; x < W; ++x) {
                const int c = colors[((y & 1) << 1) | (x & 1)];
                if (p[x] >= floorAt[c]) ++k[c];
            }
            for (int c = 0; c < 3; ++c) rowCount[static_cast<size_t>(y) * 3 + c] = k[c];
        }
    });
    const size_t minPile = std::max<size_t>(64, n / 100000);
    for (int c = 0; c < 3; ++c) {
        size_t k = 0;
        for (int y = 0; y < H; ++y) k += rowCount[static_cast<size_t>(y) * 3 + c];
        const float m = static_cast<float>(chMax[c]) / static_cast<float>(raw.white);
        if (k >= minPile && m >= 0.5f) level[c] = std::min(1.0f, m);
    }
}

int Apply(RawImage &raw, const float wb[3], Stats *outStats, float ceiling)
{
    int colors[4];
    if (!raw.isValid() || raw.white == 0 || !BayerColors(raw.pattern, colors)) return -1;
    for (int c = 0; c < 3; ++c)
        if (!(wb[c] > 0.0f) || !std::isfinite(wb[c])) return -1;

    float level[3];
    MeasureLevels(raw, level);
    const float white = static_cast<float>(raw.white);
    const float clips[3] = {wb[0] * level[0] * kClipMagic, wb[1] * level[1] * kClipMagic,
                            wb[2] * level[2] * kClipMagic};
    const float k[3] = {wb[0] / white, wb[1] / white, wb[2] / white};

    Stats stats;
    std::vector<Site> sites =
        Sites(raw.cfa.data(), raw.width, raw.height, colors, k, clips, stats);
    if (ceiling > 0.0f)
        for (Site &st : sites) st.value = std::min(st.value, ceiling);
    for (int c = 0; c < 3; ++c) stats.level[c] = level[c];      // Sites resets stats
    if (sites.empty()) {
        if (outStats) *outStats = stats;
        return 0;
    }
    const int W = raw.width;
    auto colorOf = [&](size_t i) {
        const int y = static_cast<int>(i / W), x = static_cast<int>(i % W);
        return colors[((y & 1) << 1) | (x & 1)];
    };

    /* Headroom: the largest fill in raw units. Past 65535, scale the mosaic and its
       white together so the demosaic's 1/white reads the same values. */
    float maxRaw = 0.0f;
    for (const Site &s : sites) maxRaw = std::max(maxRaw, s.value / k[colorOf(s.index)]);
    float kw[3] = {k[0], k[1], k[2]};
    if (maxRaw > 65535.0f) {
        const float want = 65535.0f / maxRaw;
        const uint16_t newWhite =
            static_cast<uint16_t>(std::max(1.0f, std::floor(white * want)));
        const float s = static_cast<float>(newWhite) / white;
        uint16_t *p = raw.cfa.data();
        const size_t n = raw.cfa.size();
        cv::parallel_for_(cv::Range(0, raw.height), [&](const cv::Range &r) {
            for (size_t i = static_cast<size_t>(r.start) * W;
                 i < std::min(n, static_cast<size_t>(r.end) * W); ++i)
                p[i] = static_cast<uint16_t>(std::lround(p[i] * s));
        });
        raw.white = newWhite;
        for (int c = 0; c < 3; ++c) kw[c] = wb[c] / static_cast<float>(newWhite);
        stats.scale = s;
    }
    uint16_t *p = raw.cfa.data();
    for (const Site &s : sites) {
        const float v = s.value / kw[colorOf(s.index)];
        p[s.index] = static_cast<uint16_t>(std::clamp(std::lround(v), 0L, 65535L));
    }
    if (outStats) *outStats = stats;
    return static_cast<int>(std::min<size_t>(sites.size(), 0x7fffffff));
}

namespace {

inline float Smoothstep(float e0, float e1, float x)
{
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* HighlightRecon's: AHD wobbles around a clipped plateau by a percent or two, so a
   channel counts as clipped from 0.97 of its level (rawcolor.cpp, kClipShare). */
constexpr float kFadeClip = 0.97f;
constexpr float kFloorLo = 0.75f;           // HighlightRecon kFloorLo
constexpr float kPale0 = 0.2f, kPale1 = 0.4f;   // HighlightRecon kPale0 / kPale1

} // namespace

int Fade(float *rgb, int w, int h, const float wb[3], const float level[3],
         const uint64_t *skip, int skipStride)
{
    if (!rgb || w <= 0 || h <= 0) return 0;
    float clip[3], maxLevel = 0.0f;
    for (int c = 0; c < 3; ++c) {
        if (!(wb[c] > 0.0f) || !std::isfinite(wb[c])) return 0;
        clip[c] = kFadeClip * level[c];
        /* The brightest plausible neutral: the level opposed fills a fully clipped
           neighborhood to (Sites' white), so the fade and that fill meet without a
           step. (HighlightRecon uses wb x its 0.97 clip, its own neutral.) */
        maxLevel = std::max(maxLevel, wb[c] * level[c]);
    }
    /* Winnow's color model renders the white-balanced {1, 1, 1} neutral
       (RawColor::ReconstructHighlights passes the same white). */
    constexpr float total = 3.0f;
    std::vector<int> rowCount(static_cast<size_t>(h), 0);
    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y) {
            int changed = 0;
            const uint64_t *skipRow = skip ? skip + static_cast<size_t>(y) * skipStride
                                           : nullptr;
            for (int x = 0; x < w; ++x) {
                if (skipRow && ((skipRow[x / 64] >> (x % 64)) & 1u)) continue;
                float *px = rgb + (static_cast<size_t>(y) * w + x) * 3;
                bool cl[3];
                int n = 0;
                for (int c = 0; c < 3; ++c) { cl[c] = px[c] >= clip[c]; n += cl[c]; }
                if (n == 0) continue;
                float out[3], q[3];
                for (int c = 0; c < 3; ++c) {
                    out[c] = px[c] * wb[c];
                    q[c] = (cl[c] ? clip[c] : px[c]) * wb[c];   // what it read
                }
                /* Every channel clipped: neutral, as HighlightRecon makes it. Inside a
                   blown area opposed already filled neutral and this is the identity;
                   on its rim, photosites rebuilt from clipped neighbors come out of the
                   demosaic all over the clip but not neutral (2.2, 1.9, 1.9) -- left,
                   they draw a pink contour round every blown area. */
                if (n == 3) {
                    const float v = std::max({out[0], out[1], out[2], maxLevel});
                    bool same = true;
                    for (int c = 0; c < 3; ++c) same = same && out[c] == v;
                    if (same) continue;
                    for (int c = 0; c < 3; ++c) px[c] = v / wb[c];
                    ++changed;
                    continue;
                }
                /* How far along from the first channel clipping to the last, in stops. */
                float above = 0.0f, below = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    if (cl[c])
                        above = std::max(above,
                                         std::log2(std::max(out[c] / std::max(q[c], 1e-9f),
                                                            1.0f)));
                    else
                        below = std::max(below, std::log2(clip[c] / std::max(px[c], 1e-6f)));
                }
                const float way = above > 0.0f ? above / (above + below) : 0.0f;
                if (way <= 0.0f) continue;
                const float hi = std::max({out[0], out[1], out[2]});
                const float lo = std::min({out[0], out[1], out[2]});
                const float saturation =
                    (hi > 0.0f && std::isfinite(hi)) ? 1.0f - std::max(lo, 0.0f) / hi : 1.0f;
                float measured = 0.0f;
                if (n == 1) {
                    float second = 0.0f;
                    for (int c = 0; c < 3; ++c)
                        if (!cl[c]) second = std::max(second, px[c] / clip[c]);
                    measured = 1.0f - Smoothstep(kFloorLo, 1.0f, second);
                }
                const float start =
                    0.5f * std::max(Smoothstep(kPale0, kPale1, saturation), measured);
                const float tLevel = Smoothstep(0.5f, 1.0f, way);
                const float tColor = Smoothstep(start, start + 0.5f, way);
                if (tColor <= 0.0f) continue;
                const float lev = (out[0] + out[1] + out[2]) / total;
                const float full = std::max({q[0], q[1], q[2], maxLevel});
                const float v = lev + (full - lev) * tLevel;
                for (int c = 0; c < 3; ++c) {
                    const float o = out[c] + (v - out[c]) * tColor;
                    px[c] = o / wb[c];
                }
                ++changed;
            }
            rowCount[static_cast<size_t>(y)] = changed;
        }
    });
    int count = 0;
    for (int k : rowCount) count += k;
    return count;
}

} // namespace HighlightOpposed
