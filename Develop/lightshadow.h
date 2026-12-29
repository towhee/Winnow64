#ifndef LIGHTSHADOW_H
#define LIGHTSHADOW_H

/*
    What the Lighting mask (Develop/lightmask.h) does with DISTANCE: Shadows, where one
    thing keeps the light from another, and Reach, how deep into the photo the light goes.
    Header-only, OpenCV and Qt Core.

    THE DISTANCES come from the same model run as the normals (Utilities/normalpredictor):
    a point in space per pixel, right but for one scale, which does not matter here, and
    one shift of z, which does. prepare() solves the shift, with the camera's focal
    length, from the one thing known: each point must land on its own pixel.

    THE SHADOWS. From every surface, step toward the light and see whether anything in the
    photo is in the way. Only what the photo shows can cast one, and nothing is known of
    how deep a thing is behind its front, so:

      - THINGS ARE THIN (kThick): a ray passing well behind something is not stopped.
      - ONLY WHAT IS CLOSE BY casts one (kFadeFrom .. kFadeTo): a nose on a cheek, a head
        on a shoulder. Traced any farther, wisps of hair threw long streaks on the wall.
      - THE DEPTH IS CLEANED FIRST: at an outline the model gives a few pixels a distance
        between the two sides, belonging to neither, and each threw a streak of its own.
        snap() gives them to a side; in what casts (not in what receives) gaps between
        strands and leaves are closed.
      - A LIGHT FROM BEHIND casts none: the wall behind the subject would be in its way,
        and the edge light it is there for would go out.

    A shadow is softer the farther it falls. It is made at kLongEdge pixels whenever the
    light moves, and mapFor keeps the last few: the render and the overlay ask for the
    same one. Chosen by eye on 12 of the 19 test photos,
    2026-12-29: notes/Documentation.md, "Lighting mask".
*/

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>
#include "Develop/lightmask.h"

namespace LightShadow {

constexpr int   kLongEdge = 640;
constexpr int   kSteps    = 48;
constexpr float kNothing  = 1e6f;       // the distance where there is no surface
constexpr float kPicture  = 0.4f;       // the farthest a shadow is traced, in long edges
constexpr float kFadeFrom = 0.1f;       // ... and through the scene, in the surface's own
constexpr float kFadeTo   = 0.3f;       //     distance from the camera
constexpr float kSoft     = 0.3f;       // penumbra: how wide per unit of distance
constexpr float kThick    = 0.3f;       // of a thing's distance from the camera
constexpr float kBias     = 0.006f;     // a surface does not shade itself

/* ---- Once per photo ---- */

/* The focal length (in long edges) and the shift of z that put every point on its pixel.
   False when there is too little surface to tell. */
inline bool solveCamera(const std::vector<float> &points, const std::vector<float> &normals,
                        int w, int h, float &focal, float &shift)
{
    struct P { double x, y, z, u, v; };
    std::vector<P> p;
    const double L = std::max(w, h);
    const int step = std::max(1, int(std::sqrt(double(w) * h / 6000.0)));
    double least = 1e30;
    std::vector<double> zs;
    for (int y = step / 2; y < h; y += step)
        for (int x = step / 2; x < w; x += step) {
            const size_t k = size_t(y) * w + x;
            const double z = points[k * 3 + 2];
            if (normals[k * 4 + 3] <= 0.5f || !std::isfinite(z) || z <= 0.0) continue;
            p.push_back({points[k * 3], points[k * 3 + 1], z,
                         (x + 0.5 - w / 2.0) / L, (y + 0.5 - h / 2.0) / L});
            zs.push_back(z);
            least = std::min(least, z);
        }
    if (p.size() < 50) return false;
    std::nth_element(zs.begin(), zs.begin() + zs.size() / 2, zs.end());
    const double middle = zs[zs.size() / 2];

    /* For one shift the best focal length is a plain least squares. */
    auto error = [&p](double s, double &f) {
        double ab = 0, aa = 0, bb = 0;
        for (const P &q : p) {
            const double a = q.x / (q.z + s), b = q.y / (q.z + s);
            ab += a * q.u + b * q.v;
            aa += a * a + b * b;
            bb += q.u * q.u + q.v * q.v;
        }
        f = aa > 0 ? ab / aa : 0;
        return bb - f * ab;
    };
    const double lowest = -0.95 * least;
    constexpr int kTries = 120;
    auto tried = [&](int i) {           // evenly in the log, 0.02 to 60 middles
        return lowest + middle * 0.02 * std::pow(3000.0, double(i) / (kTries - 1));
    };
    double f = 0, best = 1e300;
    int at = 0;
    for (int i = 0; i < kTries; ++i) {
        const double e = error(tried(i), f);
        if (e < best) { best = e; at = i; }
    }
    double a = tried(std::max(0, at - 1)), b = tried(std::min(kTries - 1, at + 1));
    for (int i = 0; i < 40; ++i) {
        const double c = a + (b - a) * 0.382, d = a + (b - a) * 0.618;
        if (error(c, f) < error(d, f)) b = d;
        else a = c;
    }
    const double s = (a + b) / 2;
    error(s, f);
    if (!std::isfinite(f) || f <= 0.0) return false;
    focal = float(std::clamp(f, 0.3, 20.0));
    shift = float(s);
    return true;
}

/* A distance between a thing and what is behind it, at its outline, belongs to neither:
   give it the closer of the two. */
inline void snap(cv::Mat &z)
{
    constexpr float kJump = 0.06f;
    const cv::Mat box = cv::Mat::ones(5, 5, CV_8U);
    cv::Mat front, back;
    cv::erode(z, front, box);
    cv::dilate(z, back, box);
    for (int y = 0; y < z.rows; ++y) {
        float *p = z.ptr<float>(y);
        const float *a = front.ptr<float>(y), *b = back.ptr<float>(y);
        for (int x = 0; x < z.cols; ++x)
            if (b[x] - a[x] > kJump * a[x]) p[x] = p[x] - a[x] < b[x] - p[x] ? a[x] : b[x];
    }
}

/* Fill in the distances of a NormalRef that has its normals. `points`: x, y, z per pixel,
   as the model gives them. False = none, and Shadows and Reach then do nothing. */
inline bool prepare(LightMask::NormalRef &r, const std::vector<float> &points)
{
    r.deep.clear();
    r.surface.clear();
    r.caster.clear();
    const size_t count = size_t(std::max(0, r.w)) * size_t(std::max(0, r.h));
    float shift = 0;
    if (!r.valid() || points.size() != count * 3
        || !solveCamera(points, r.n, r.w, r.h, r.focal, shift)) return false;

    cv::Mat z(r.h, r.w, CV_32F), some;
    std::vector<float> logs;
    logs.reserve(count / 16 + 1);
    for (int y = 0; y < r.h; ++y) {
        float *p = z.ptr<float>(y);
        for (int x = 0; x < r.w; ++x) {
            const size_t k = size_t(y) * r.w + x;
            const float d = points[k * 3 + 2] + shift;
            const bool is = r.n[k * 4 + 3] > 0.5f && std::isfinite(d) && d > 0.0f;
            p[x] = is ? d : kNothing;
            if (is && (count < 4096 || k % 13 == 0)) logs.push_back(std::log(d));
        }
    }
    if (logs.empty()) return false;

    /* Reach: 0 = the closest things in this photo, 1 = the farthest, evenly in the log of
       the distance (one step across a room is a big one, and one on a mountain is not).
       The outermost 5% at each end do not set the scale. */
    auto part = [&logs](double q) {
        auto it = logs.begin() + size_t(q * double(logs.size() - 1));
        std::nth_element(logs.begin(), it, logs.end());
        return *it;
    };
    const float lo = part(0.05), range = std::max(0.05f, part(0.95) - lo);
    r.deep.resize(count);
    for (int y = 0; y < r.h; ++y) {
        const float *p = z.ptr<float>(y);
        for (int x = 0; x < r.w; ++x)
            r.deep[size_t(y) * r.w + x] =
                std::clamp((std::log(p[x]) - lo) / range, 0.0f, 1.0f);
    }

    /* Shadows. Nearest, never averaged: an average makes the in-between distances. */
    const double s = std::min(1.0, double(kLongEdge) / std::max(r.w, r.h));
    cv::resize(z, some, cv::Size(std::max(1, int(std::lround(r.w * s))),
                                 std::max(1, int(std::lround(r.h * s)))),
               0, 0, cv::INTER_NEAREST);
    snap(some);
    cv::Mat closed;
    const cv::Mat gap = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(7, 7));
    cv::morphologyEx(some, closed, cv::MORPH_CLOSE, gap);
    r.sw = some.cols;
    r.sh = some.rows;
    r.surface.assign(some.ptr<float>(), some.ptr<float>() + some.total());
    r.caster.assign(closed.ptr<float>(), closed.ptr<float>() + closed.total());
    return true;
}

/* ---- Once per direction of the light ---- */

/* How much of the light toward (lx, ly, lz) gets to each surface, 1 = all. */
inline LightMask::ShadowMap cast(const LightMask::NormalRef &r,
                                 float lx, float ly, float lz)
{
    LightMask::ShadowMap m;
    if (!r.hasDistances()) return m;
    const int w = r.sw, h = r.sh;
    const float L = float(std::max(w, h)), f = r.focal;
    const float side = std::max(std::hypot(lx, ly), 0.05f);
    const float first = 3.0f / L / f / side;                // clear of the pixel itself
    const float most = std::min(kPicture / f / side, kFadeTo);
    /* Gone 15 degrees behind the photo's own plane. */
    const float strength = std::clamp(1.0f + lz / 0.26f, 0.0f, 1.0f);

    cv::Mat dark = cv::Mat::zeros(h, w, CV_32F), dist = cv::Mat::zeros(h, w, CV_32F);
    float along[kSteps + 1];
    for (int i = 0; i <= kSteps; ++i) along[i] = std::pow(float(i) / kSteps, 1.5f);
    if (strength > 0.0f)
        cv::parallel_for_(cv::Range(0, h), [&](const cv::Range &rows) {
            for (int y = rows.start; y < rows.end; ++y) {
                float *dp = dark.ptr<float>(y), *tp = dist.ptr<float>(y);
                const float v = (y + 0.5f - h / 2.0f) / L;
                for (int x = 0; x < w; ++x) {
                    const float z = r.surface[size_t(y) * w + x];
                    if (z > kNothing / 10) continue;
                    const float u = (x + 0.5f - w / 2.0f) / L;
                    /* Each pixel starts its steps elsewhere, always the same: the steps
                       show as grain, which the median takes out, and not as bands. */
                    uint32_t n = uint32_t(y) * 73856093u ^ uint32_t(x) * 19349663u;
                    n = (n ^ (n >> 15)) * 2654435761u;
                    n ^= n >> 13;
                    const float jitter = float(n & 0xffff) / 65536.0f;
                    for (int i = 0; i < kSteps; ++i) {
                        /* In units of this surface's own distance, which divides out of
                           the projection. */
                        const float t = first + most * (along[i]
                                              + (along[i + 1] - along[i]) * jitter);
                        const float q = 1.0f - t * lz;
                        if (q < 1e-3f || t > kFadeTo) break;
                        const int px = int(std::floor((u + f * t * lx) / q * L + w / 2.0f));
                        const int py = int(std::floor((v + f * t * ly) / q * L + h / 2.0f));
                        if (px < 0 || py < 0 || px >= w || py >= h) break;
                        const float s = r.caster[size_t(py) * w + px];
                        const float gap = (q - kBias) * z - s;      // behind it by this
                        if (gap <= 0.0f) continue;
                        const float hit = std::min(1.0f, gap / (t * z * kSoft))
                            * std::clamp(1.5f - gap / (kThick * s), 0.0f, 1.0f)
                            * std::clamp((kFadeTo - t) / (kFadeTo - kFadeFrom), 0.0f, 1.0f);
                        if (hit > dp[x]) { dp[x] = hit; tp[x] = t; }
                    }
                }
            }
        });

    /* Out with the grain, and dots along a lit edge; then softer the farther it fell. */
    cv::Mat tight, wide;
    cv::medianBlur(dark, dark, 5);
    cv::morphologyEx(dark, dark, cv::MORPH_OPEN,
                     cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5)));
    cv::GaussianBlur(dark, tight, cv::Size(), 1.2);
    cv::GaussianBlur(dark, wide, cv::Size(), 5.0);
    cv::GaussianBlur(dist, dist, cv::Size(), 4.0);
    m.w = w;
    m.h = h;
    m.lit.resize(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const float *a = tight.ptr<float>(y), *b = wide.ptr<float>(y);
        const float *t = dist.ptr<float>(y);
        for (int x = 0; x < w; ++x) {
            const float softer = std::clamp(t[x] / 0.12f - 0.3f, 0.0f, 1.0f);
            m.lit[size_t(y) * w + x] = 1.0f - strength * (a[x] + (b[x] - a[x]) * softer);
        }
    }
    return m;
}

/* The shadows this light needs, or null for none. Any thread. */
inline std::shared_ptr<const LightMask::ShadowMap>
mapFor(const std::shared_ptr<const LightMask::NormalRef> &ref, const LightMask::Light &l)
{
    if (!ref || l.shadows <= 0.0f || !ref->hasDistances()) return nullptr;
    struct Kept {
        std::weak_ptr<const LightMask::NormalRef> ref;
        float x, y, z;
        std::shared_ptr<const LightMask::ShadowMap> map;
    };
    constexpr size_t kKeep = 6;
    static QMutex mutex;
    static std::vector<Kept> kept;                  // the latest last
    {
        QMutexLocker lock(&mutex);
        for (const Kept &k : kept)
            if (k.x == l.x && k.y == l.y && k.z == l.z && k.ref.lock() == ref) return k.map;
    }
    auto map = std::make_shared<const LightMask::ShadowMap>(cast(*ref, l.x, l.y, l.z));
    QMutexLocker lock(&mutex);
    if (kept.size() >= kKeep) kept.erase(kept.begin());
    kept.push_back({ref, l.x, l.y, l.z, map});
    return map;
}

} // namespace LightShadow

#endif // LIGHTSHADOW_H
