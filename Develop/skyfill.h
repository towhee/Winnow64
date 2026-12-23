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
      1. What is sky: masked pixels in one of the photo's own sky colors at their height
         (SkyRefine::skyLikeness), plus the pixels under the stroke in one. Masked alone is
         not enough: a mask takes some needles with the sky, and made theirs a sky color.
      2. What is tree: unmasked pixels unlike the sky AND well clear of any, so a mix of
         the two is not learned as a third color; as up to 6 Gaussian color clusters.
      3. Every other pixel under the stroke is u * sky + (1 - u) * tree IN LINEAR LIGHT,
         where light really adds. Three explanations are weighed by how likely each makes
         the color: all tree, a mix (every u, over the local sky color and up to 4 others,
         since blue and cloud can stand behind one tree), all sky.
      4. What is written is the share of the pixel's LIGHT that is sky, u * S / p, as
         SkyRefine::decontaminate does for the Sky mask's own edges: a needle pixel that is
         one fifth sky gets half its light from it. Doubt goes to the tree.
      5. A mix needs real sky within reach, and texture: mixed pixels sit on edges and fine
         needles. A smooth patch of grey snow can match a mix too, and is not one.

    MEASURED (2026-12-22) on photos shrunk 3x, where the full-size photo says how much of
    each mixed pixel's light is sky: sky light still missing after a stroke / tree light
    wrongly included. Lake spruces 18% / 5.7%, aspens 15% / 0.9%, bare oak 5% / 16%, mossy
    maple 3% / 8%, sunset pines 17% / 21%, willow leaves 55% / 4%. The first version took
    the first tree color within 3 sigma as proof of tree, and wrote u, not the share of the
    light: it left 44%, 48%, 12%, 19%, 35% and 64%, seen in the app as blue in the trees
    at 100%. It had been scored on certain pixels only, which hid that.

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
inline constexpr float kTree = 0.6f, kMixed = 0.35f;    // before looking; the rest is sky
inline constexpr float kSmoothMix = 0.02f;      // of kMixed left on a patch with no texture
inline constexpr float kSmooth = 0.03f, kBusy = 0.10f;  // 5x5 gray deviation: none .. full
inline constexpr int   kMixSteps = 19;          // u = 0.05 .. 0.95
inline constexpr float kNoise = 0.007f;         // of an encoded value: what may go below 0
inline constexpr float kSkySpread = 0.03f;      // how far sky strays from its color
inline constexpr float kLocalSky = 0.6f;        // the sky nearby, against the other colors
inline constexpr float kExplained = 9.0f;       // squared Mahalanobis: 3 sigma
inline constexpr float kNearerSky = 0.45f;      // of the distance to the nearest ground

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

struct Cluster { cv::Vec3f mean; cv::Matx33f inverse; float logWeight; };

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
        const double w = std::log(double(n) / double(pts.size()))
                       - 0.5 * std::log(cv::determinant(s));
        out.push_back({cv::Vec3f(m), cv::Matx33f(s.inv()), float(w)});
    }
    return out;
}

/* Linear light, and back. The way back is a table: it runs ~300 times per pixel. */
inline constexpr float kGamma = 2.2f;
inline cv::Vec3f toLinear(const cv::Vec3f &c)
{
    return {std::pow(std::max(c[0], 0.0f), kGamma), std::pow(std::max(c[1], 0.0f), kGamma),
            std::pow(std::max(c[2], 0.0f), kGamma)};
}

inline float toEncoded(float v)
{
    static const std::vector<float> table = [] {
        std::vector<float> t(4097);
        for (int i = 0; i <= 4096; ++i) t[size_t(i)] = std::pow(i / 4096.0f, 1.0f / kGamma);
        return t;
    }();
    return table[size_t(std::clamp(v, 0.0f, 1.0f) * 4096.0f + 0.5f)];
}

inline float luminance(const cv::Vec3f &linear)
{
    return 0.2126f * linear[0] + 0.7152f * linear[1] + 0.0722f * linear[2];
}

/* What stands behind and in front of the pixels of one stroke, and how much of a pixel's
   light is sky. */
struct Colors {
    std::vector<Cluster> ground;
    std::vector<cv::Vec3f> sky, skyLinear;
    std::vector<float> skyWeight;               // share of the sky, sums to 1

    /* Log likelihood of an encoded color as tree: the best cluster stands for the sum. */
    float logTree(const cv::Vec3f &c) const
    {
        float best = -1e9f;
        for (const Cluster &q : ground) {
            const cv::Vec3f v = c - q.mean;
            best = std::max(best, q.logWeight - 0.5f * v.dot(q.inverse * v));
        }
        return best;
    }

    /* No tree color explains it, and it is far nearer a sky color than any of them. */
    bool clearlySky(const cv::Vec3f &c, const cv::Vec3f &nearby) const
    {
        float sigma = 1e9f, toTree = 1e9f, toSky = float(cv::norm(c - nearby));
        for (const Cluster &q : ground) {
            const cv::Vec3f v = c - q.mean;
            sigma = std::min(sigma, v.dot(q.inverse * v));
            toTree = std::min(toTree, float(cv::norm(v)));
        }
        for (const cv::Vec3f &q : sky) toSky = std::min(toSky, float(cv::norm(c - q)));
        return sigma > kExplained && toSky < kNearerSky * toTree;
    }

    /* c, nearby (the sky color round it): encoded. texture: 0 smooth .. 1 busy. */
    float share(const cv::Vec3f &c, const cv::Vec3f &nearby, float texture) const
    {
        if (clearlySky(c, nearby)) return 1.0f;
        const cv::Vec3f p = toLinear(c), nearLinear = toLinear(nearby);
        const float light = std::max(luminance(p), 1e-4f);
        cv::Vec3f slack;                        // what noise can take below zero
        for (int q = 0; q < 3; ++q)
            slack[q] = std::min(0.006f, std::pow(c[q] + kNoise, kGamma) - p[q]);
        /* Clusters are densities of ENCODED color; left is worked out in linear light. */
        auto stretch = [](const cv::Vec3f &linear) {
            float s = 0.0f;
            for (int q = 0; q < 3; ++q) s += std::log(std::max(linear[q], 3e-4f));
            return (1.0f / kGamma - 1.0f) * s;
        };
        const float own = stretch(p);
        const float tree = std::exp(logTree(c)) + 1e-3f;
        float mixed = 0.0f, mixedShare = 0.0f, all = 0.0f;
        for (int z = -1; z < int(sky.size()); ++z) {
            const float weight = z < 0 ? kLocalSky : (1.0f - kLocalSky) * skyWeight[size_t(z)];
            const cv::Vec3f &s = z < 0 ? nearLinear : skyLinear[size_t(z)];
            const cv::Vec3f off = c - (z < 0 ? nearby : sky[size_t(z)]);
            constexpr float v = kSkySpread * kSkySpread;
            all += weight * std::exp(-0.5f * off.dot(off) / v) / (15.75f * v * kSkySpread);
            const float skyLight = luminance(s);
            for (int i = 1; i <= kMixSteps; ++i) {
                const float u = float(i) / float(kMixSteps + 1);
                cv::Vec3f left = p - u * s;
                if (left[0] < -slack[0] || left[1] < -slack[1] || left[2] < -slack[2]) break;
                left *= 1.0f / (1.0f - u);
                const cv::Vec3f e(toEncoded(left[0]), toEncoded(left[1]), toEncoded(left[2]));
                const float like = weight / float(kMixSteps)
                    * std::exp(logTree(e) + stretch(left) - own - 3.0f * std::log(1.0f - u));
                mixed += like;
                mixedShare += like * std::min(1.0f, u * skyLight / light);
            }
        }
        const float m = kMixed * (kSmoothMix + (1.0f - kSmoothMix) * texture);
        const float a = (1.0f - kTree - kMixed) * all, with = m * mixed + a, t = kTree * tree;
        if (!(with > 0.0f)) return 0.0f;
        /* Squared odds: a pixel in doubt is left to the tree or taken, not greyed. */
        const float yes = with / (with + t), no = 1.0f - yes;
        return (m * mixedShare + a) / with * yes * yes / (yes * yes + no * no);
    }
};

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
    const cv::Mat seed = (kind == 2) & under, isSky = ((a > 242) & (kind == 2)) | seed;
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
    Colors colors;
    if (groundPts.size() > 500) colors.ground = groundClusters(groundPts);
    {
        cv::Mat label;
        const cv::Mat c = centers(sample(isSky, 10000), kSkyColors, label);
        colors.skyWeight.assign(size_t(c.rows), 0.0f);
        for (int i = 0; i < label.rows; ++i)
            colors.skyWeight[size_t(label.at<int>(i))] += 1.0f / float(label.rows);
        for (int j = 0; j < c.rows; ++j) {
            colors.sky.push_back(row(c, j));
            colors.skyLinear.push_back(toLinear(row(c, j)));
        }
    }
    /* The sky color nearby, filled in from what is sky; and how far that is. */
    cv::Mat f, solid, local, away;
    rgb.convertTo(f, CV_32FC3, 1.0 / 255.0);
    isSky.convertTo(solid, CV_32F, 1.0 / 255.0);
    local = SkyRefine::pushPull(f, solid);
    cv::distanceTransform(isSky == 0, away, cv::DIST_L2, 3);
    const float reach = std::max(9.0f, L / 133.0f);
    /* Texture: the deviation of the grey value in a 5x5 window. */
    cv::Mat gray, mean, texture;
    cv::cvtColor(f, gray, cv::COLOR_RGB2GRAY);
    cv::blur(gray, mean, cv::Size(5, 5));
    cv::blur(gray.mul(gray), texture, cv::Size(5, 5));
    cv::sqrt(cv::max(texture - mean.mul(mean), 0.0), texture);

    Patch p;
    p.box = own;
    p.value = cv::Mat::zeros(own.size(), CV_8U);
    const int ox = own.x - box.x, oy = own.y - box.y;
    SkyRefine::forRows(own.height, [&](int y) {
        const float *rp = r.ptr<float>(y + oy) + ox, *ap = away.ptr<float>(y + oy) + ox;
        const uchar *sp = seed.ptr<uchar>(y + oy) + ox, *mp = a.ptr<uchar>(y + oy) + ox;
        const float *bp = texture.ptr<float>(y + oy) + ox;
        const cv::Vec3f *lp = local.ptr<cv::Vec3f>(y + oy) + ox;
        uchar *op = p.value.ptr<uchar>(y);
        for (int x = 0; x < own.width; ++x) {
            if (rp[x] <= 0.01f || mp[x] > 242) continue;
            float t = 1.0f;
            if (!sp[x]) {
                const float fade = 1.0f - SkyRefine::smoothstep(reach, 2.0f * reach, ap[x]);
                t = colors.ground.empty() || fade <= 0.0f ? 0.0f
                  : fade * colors.share(color(rgb, y + oy, x + ox), lp[x],
                                        SkyRefine::smoothstep(kSmooth, kBusy, bp[x]));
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
