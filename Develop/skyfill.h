#ifndef SKYFILL_H
#define SKYFILL_H

/*
    PAINT MISSED SKY: the brush inside a Sky submask. The user sweeps roughly over trees
    whose gaps the Sky mask left out, and what is sky under the stroke joins the mask.

    WHY A BRUSH. The automatic gap finder (SkyRefine::findGaps) takes pixels that are
    wholly sky-colored. What it leaves is lace: gaps of 1-5 px between needles, where
    every pixel is part sky and part tree. This engine takes those too -- and run over a
    whole photo with no stroke it also took distant mountains, an island and snowbanks
    (6 of 28 test photos), because color cannot tell them from sky. The stroke is what
    says where sky is plausible.

    HOW, per stroke:
      1. What is sky: the mask, plus the pixels under the stroke in one of the photo's own
         sky colors at their height (SkyRefine::skyLikeness).
      2. What is ground: unmasked pixels unlike the sky AND well clear of any, so a mix of
         the two is not learned as a third color; as up to 6 Gaussian color clusters.
      3. Every other pixel under the stroke is c = t * sky + (1 - t) * ground. A color the
         ground clusters explain by themselves is ground (t = 0): that is what keeps dark
         branches and shaded snow out. Otherwise the t whose leftover is the likeliest
         ground wins, trying the local sky color and up to 4 others, since blue and cloud
         can stand behind one tree. A color no mix explains but far nearer sky than ground
         is sky.
      4. A mix needs real sky within reach: grey bark in the middle of a trunk is not one.

    MEASURED (2026-12-22, simulated strokes, 4096 px; missed sky covered / not-sky under
    the stroke wrongly tinted, by color rules checked by eye): lake spruces 98% / 1%,
    snowy twigs 96% / 4%, aspens 100% / 0.5%, snow-laden firs 58% / 0.2%. The Refine
    Brush's Add on the same strokes tinted 1%, 15%, 32% and 12%; painting them as Refine
    Edge area covered 17-37% and tinted 16-34%.

    Each stroke is worked out alone, from the mask the model made -- never from what other
    strokes added -- so painting more cannot change what is already there, and a stroke's
    result can be kept and reused. Pure functions (k-means from a fixed seed): the render
    caches rely on it. Header-only, OpenCV core + imgproc, no Qt.
    Pinned by tests/unit/tst_skyfill.cpp.
*/

#include "Utilities/skyrefine.h"
#include "opencv2/core.hpp"
#include "opencv2/imgproc.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace SkyFill {

inline constexpr int   kGroundColors = 6, kSkyColors = 4;
inline constexpr float kExplained = 9.0f;       // squared Mahalanobis: 3 sigma
inline constexpr float kNearerSky = 0.45f;      // of the distance to the nearest ground
inline constexpr float kMixCost = 2.0f;         // a mix has to earn its t
inline constexpr float kOtherSkyCost = 1.0f;    // ... and another sky color its place

/* The photo as the strokes need it, made once: rgb CV_8UC3 (R,G,B), and per pixel
   whether its color is the sky's (2), leans that way (1) or not (0). Empty when the mask
   holds too little sky to learn colors from. */
struct Guide {
    cv::Mat rgb, kind;
    bool valid() const { return !rgb.empty() && !kind.empty(); }
};

/* What one stroke adds: coverage 0..255 over box. */
struct Patch {
    cv::Rect box;
    cv::Mat value;                              // CV_8U
    bool empty() const { return value.empty(); }
};

/* rgb CV_8UC3 in R,G,B order; sky CV_8U, the Sky mask's matte, same size. */
inline Guide prepare(const cv::Mat &rgb, const cv::Mat &sky)
{
    Guide g;
    if (rgb.empty() || rgb.type() != CV_8UC3 || sky.type() != CV_8U
        || sky.size() != rgb.size()) return g;
    cv::Mat sure;
    cv::erode(sky > 249, sure, cv::Mat::ones(5, 5, CV_8U));
    if (cv::countNonZero(sure) < SkyRefine::kGapSure * rgb.cols * rgb.rows) return g;
    cv::Mat f, like;
    rgb.convertTo(f, CV_32FC3, 1.0 / 255.0);
    if (!SkyRefine::skyLikeness(sure, f, like)) return g;
    g.kind.create(rgb.size(), CV_8U);
    SkyRefine::forRows(rgb.rows, [&](int y) {
        const float *lp = like.ptr<float>(y);
        uchar *kp = g.kind.ptr<uchar>(y);
        for (int x = 0; x < rgb.cols; ++x)
            kp[x] = lp[x] > SkyRefine::kGapLike ? 2
                  : lp[x] > 0.25f * SkyRefine::kGapLike ? 1 : 0;
    });
    g.rgb = rgb;
    return g;
}

namespace detail {

struct Cluster { cv::Vec3f mean; cv::Matx33f inverse; };

inline cv::Vec3f color(const cv::Mat &rgb, int y, int x)
{
    const cv::Vec3b &c = rgb.at<cv::Vec3b>(y, x);
    return cv::Vec3f(c[0], c[1], c[2]) * (1.0f / 255.0f);
}

/* k-means centers of pts, and each point's cluster. Seeded: see the header. */
inline cv::Mat centers(const std::vector<cv::Vec3f> &pts, int k, cv::Mat &label)
{
    cv::RNG &rng = cv::theRNG();
    const uint64 saved = rng.state;
    rng.state = 0x2545F4914F6CDD1DULL;
    cv::Mat c;
    cv::kmeans(cv::Mat(pts).reshape(1), k, label,
               cv::TermCriteria(cv::TermCriteria::EPS | cv::TermCriteria::COUNT, 15, 1e-3),
               2, cv::KMEANS_PP_CENTERS, c);
    rng.state = saved;
    return c;
}

inline cv::Vec3f row(const cv::Mat &c, int j)
{
    return {c.at<float>(j, 0), c.at<float>(j, 1), c.at<float>(j, 2)};
}

inline std::vector<Cluster> groundClusters(const std::vector<cv::Vec3f> &pts)
{
    std::vector<Cluster> out;
    cv::Mat label;
    const cv::Mat c = centers(pts, kGroundColors, label);
    for (int j = 0; j < c.rows; ++j) {
        const cv::Vec3d m(row(c, j));
        cv::Matx33d s = cv::Matx33d::zeros();
        int n = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            if (label.at<int>(int(i)) != j) continue;
            const cv::Vec3d v = cv::Vec3d(pts[i]) - m;
            s += v * v.t();
            ++n;
        }
        if (n < 50) continue;
        s *= 1.0 / n;
        for (int q = 0; q < 3; ++q) s(q, q) += 2e-4;    // noise floor: about 3.6/255
        out.push_back({cv::Vec3f(m), cv::Matx33f(s.inv())});
    }
    return out;
}

/* A coarse full-frame coverage (CV_32F) sampled over box of a w x h frame. */
inline cv::Mat upscaled(const cv::Mat &coarse, const cv::Rect &box, int w, int h)
{
    const double fx = double(coarse.cols) / w, fy = double(coarse.rows) / h;
    const cv::Matx23d at(fx, 0, (box.x + 0.5) * fx - 0.5, 0, fy, (box.y + 0.5) * fy - 0.5);
    cv::Mat out;
    cv::warpAffine(coarse, out, at, box.size(), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP,
                   cv::BORDER_REPLICATE);
    return out;
}

/* The stroke's box in a w x h frame, or an empty one. */
inline cv::Rect boxOf(const cv::Mat &coarse, int w, int h)
{
    const cv::Rect c = cv::boundingRect(cv::Mat(coarse > 0.01f));
    if (c.empty()) return {};
    const int x0 = (c.x - 1) * w / coarse.cols, x1 = (c.x + c.width + 1) * w / coarse.cols;
    const int y0 = (c.y - 1) * h / coarse.rows, y1 = (c.y + c.height + 1) * h / coarse.rows;
    return cv::Rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1) & cv::Rect(0, 0, w, h);
}

}   // namespace detail

/*
    What one paint stroke adds. sky = the Sky mask's matte (CV_8U, the guide's size);
    stroke = its coverage over the whole frame, CV_32F 0..1 at any smaller size: where it
    reaches matters, not its exact edge. An empty patch = nothing there is sky.
*/
inline Patch paint(const Guide &g, const cv::Mat &sky, const cv::Mat &stroke)
{
    using namespace detail;
    Patch none;
    if (!g.valid() || sky.size() != g.rgb.size() || stroke.empty()) return none;
    const int w = sky.cols, h = sky.rows, L = std::max(w, h);
    const cv::Rect own = boxOf(stroke, w, h);
    if (own.empty()) return none;

    /* Colors are learned from the stroke and a margin round it. */
    const int M = std::max(16, L / 30);
    const cv::Rect box = cv::Rect(own.x - M, own.y - M, own.width + 2 * M, own.height + 2 * M)
                       & cv::Rect(0, 0, w, h);
    const cv::Mat a = sky(box), rgb = g.rgb(box), kind = g.kind(box);
    const cv::Mat r = upscaled(stroke, box, w, h), under = r > 0.01f;
    const cv::Mat seed = (kind == 2) & under, isSky = (a > 242) | seed;
    const int nSky = cv::countNonZero(isSky);
    if (nSky < 200) return none;

    /* Ground, well clear of sky: the farther half of what is clear at all. */
    cv::Mat d;
    cv::distanceTransform((a <= 5) & (kind == 0), d, cv::DIST_L2, 3);
    float clear = std::max(1.5f, L / 2000.0f);
    std::vector<float> far0;
    for (int y = 0; y < d.rows; y += 2) {
        const float *dp = d.ptr<float>(y);
        for (int x = 0; x < d.cols; x += 2) if (dp[x] > clear) far0.push_back(dp[x]);
    }
    if (far0.size() > 2000) {
        const auto mid = far0.begin() + long(far0.size() / 2);
        std::nth_element(far0.begin(), mid, far0.end());
        clear = std::max(clear, std::min(*mid, L / 100.0f));
    }
    auto sample = [&rgb](const cv::Mat &where, int most) {
        std::vector<cv::Vec3f> out;
        const int n = cv::countNonZero(where), step = std::max(1, n / most);
        out.reserve(size_t(n / step + 1));
        int k = 0;
        for (int y = 0; y < where.rows; ++y) {
            const uchar *wp = where.ptr<uchar>(y);
            for (int x = 0; x < where.cols; ++x)
                if (wp[x] && k++ % step == 0) out.push_back(color(rgb, y, x));
        }
        return out;
    };
    const std::vector<cv::Vec3f> groundPts = sample(d > clear, 20000);
    std::vector<Cluster> ground;
    if (groundPts.size() > 500) ground = groundClusters(groundPts);

    std::vector<cv::Vec3f> skies;
    {
        cv::Mat label;
        const cv::Mat c = centers(sample(isSky, 10000), kSkyColors, label);
        for (int j = 0; j < c.rows; ++j) skies.push_back(row(c, j));
    }
    /* The sky color nearby, filled in from what is sky; and how far that is. */
    cv::Mat f, solid, local, away;
    rgb.convertTo(f, CV_32FC3, 1.0 / 255.0);
    isSky.convertTo(solid, CV_32F, 1.0 / 255.0);
    local = SkyRefine::pushPull(f, solid);
    cv::distanceTransform(isSky == 0, away, cv::DIST_L2, 3);
    const float reach = std::max(3.0f, L / 400.0f);

    auto toGround = [&ground](const cv::Vec3f &c) {
        float m = 1e9f;
        for (const Cluster &q : ground) {
            const cv::Vec3f v = c - q.mean;
            m = std::min(m, v.dot(q.inverse * v));
        }
        return m;
    };
    auto skyShare = [&](const cv::Vec3f &c, const cv::Vec3f &near0) {
        if (toGround(c) <= kExplained) return 0.0f;
        float t = 0.0f, best = 1e9f, nearest = 1e9f;
        for (int z = -1; z < int(skies.size()); ++z) {
            const cv::Vec3f &s = z < 0 ? near0 : skies[size_t(z)];
            const float cost = z < 0 ? 0.0f : kOtherSkyCost;
            for (int i = 0; i < 20; ++i) {
                const float u = i * 0.05f;
                const cv::Vec3f left = (c - u * s) * (1.0f / (1.0f - u));
                if (left[0] < -0.03f || left[1] < -0.03f || left[2] < -0.03f) break;
                const float q = toGround(left) + kMixCost * u + cost;
                if (q < best) { best = q; t = u; }
            }
            const float ds = float(cv::norm(c - s));
            nearest = std::min(nearest, ds);
            const float q = ds * ds / (0.02f * 0.02f) + kMixCost + cost;
            if (ds < 0.06f && q < best) { best = q; t = 1.0f; }
        }
        float toMean = 1e9f;
        for (const Cluster &q : ground) toMean = std::min(toMean, float(cv::norm(c - q.mean)));
        if (nearest < kNearerSky * toMean) return 1.0f;
        return best > 2.0f * kExplained ? 0.0f : t;
    };

    Patch p;
    p.box = own;
    p.value = cv::Mat::zeros(own.size(), CV_8U);
    const int ox = own.x - box.x, oy = own.y - box.y;
    SkyRefine::forRows(own.height, [&](int y) {
        const float *rp = r.ptr<float>(y + oy) + ox, *ap = away.ptr<float>(y + oy) + ox;
        const uchar *sp = seed.ptr<uchar>(y + oy) + ox, *mp = a.ptr<uchar>(y + oy) + ox;
        const cv::Vec3f *lp = local.ptr<cv::Vec3f>(y + oy) + ox;
        uchar *op = p.value.ptr<uchar>(y);
        for (int x = 0; x < own.width; ++x) {
            if (rp[x] <= 0.01f || mp[x] > 242) continue;
            float t = 1.0f;
            if (!sp[x]) {
                const float fade = 1.0f - SkyRefine::smoothstep(reach, 2.0f * reach, ap[x]);
                t = ground.empty() || fade <= 0.0f
                      ? 0.0f : fade * skyShare(color(rgb, y + oy, x + ox), lp[x]);
            }
            /* The stroke is a region: only its outer rim fades. */
            op[x] = cv::saturate_cast<uchar>(255.0f * t * std::min(1.0f, 2.0f * rp[x]));
        }
    });
    return p;
}

/* Fold a stroke into added (CV_8U, the frame's size): paint joins what is there, an
   erase stroke takes painted sky away again. Neither touches the Sky mask itself. */
inline void join(cv::Mat &added, const Patch &p)
{
    if (p.empty()) return;
    cv::Mat part = added(p.box);
    cv::max(part, p.value, part);
}

inline void erase(cv::Mat &added, const cv::Mat &stroke)
{
    const cv::Rect box = detail::boxOf(stroke, added.cols, added.rows);
    if (box.empty()) return;
    const cv::Mat r = detail::upscaled(stroke, box, added.cols, added.rows);
    cv::Mat part = added(box);
    SkyRefine::forRows(box.height, [&](int y) {
        const float *rp = r.ptr<float>(y);
        uchar *ap = part.ptr<uchar>(y);
        for (int x = 0; x < box.width; ++x)
            ap[x] = cv::saturate_cast<uchar>(ap[x] * (1.0f - std::min(1.0f, 2.0f * rp[x])));
    });
}

/* How much a stroke really adds to the mask, as a share of the frame: a stroke over
   trees with no gaps adds nothing, and the user is told so. */
inline double gain(const Patch &p, const cv::Mat &sky)
{
    if (p.empty()) return 0.0;
    cv::Mat more;
    cv::subtract(p.value, sky(p.box), more);        // saturates at 0
    return cv::sum(more)[0] / (255.0 * double(sky.total()));
}

}   // namespace SkyFill

#endif // SKYFILL_H
