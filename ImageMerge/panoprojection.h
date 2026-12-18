#ifndef PANOPROJECTION_H
#define PANOPROJECTION_H

#include <opencv2/core.hpp>

#include <algorithm>
#include <cmath>

/* MSVC defines M_PI only under _USE_MATH_DEFINES. */
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <string>
#include <vector>

/*
    PANORAMA PROJECTIONS (Tools > Merge > Panorama), Qt-free.

    World and camera frames: x right, y DOWN, z forward (the image's own axes, so a pixel
    row number grows with y). A camera's R maps a world ray into the camera; a pixel of it
    is K (R d), with K the pinhole of focal f about the frame center, then the radial term
    k1 (PanoCamera::toPixel). After wave correction (PanoGeometry::Straighten) the world y
    axis is the true vertical and z the panorama's middle heading.

    A projection maps a world ray to plane coordinates (u, v), in radians or their
    tangent, and back:

        Spherical     u = theta, v = phi            (equirectangular)
        Cylindrical   u = theta, v = tan phi        (verticals straight)
        Perspective   u = x / z, v = y / z          (all straight lines straight)

    with theta = atan2(x, z) the heading and phi = asin(y / |d|) the elevation (down
    positive). The canvas is the plane times the scale (the solved focal, so the middle
    keeps the frames' own resolution), shifted so its top-left pixel center is (0, 0).
*/
namespace Pano {

enum class Projection { Spherical = 0, Cylindrical = 1, Perspective = 2 };

inline const char *ProjectionName(Projection p)
{
    switch (p) {
    case Projection::Cylindrical: return "Cylindrical";
    case Projection::Perspective: return "Perspective";
    default: return "Spherical";
    }
}

/* One frame's camera: rotation world -> camera, focal and radial term, its display size
   (the frame turned to its orientation, full resolution). */
struct Camera {
    cv::Matx33d R = cv::Matx33d::eye();
    double f = 1.0;
    double k1 = 0.0;
    int width = 0, height = 0;

    double cx() const { return (width - 1) / 2.0; }
    double cy() const { return (height - 1) / 2.0; }

    /* World ray -> this frame's pixel; false behind the camera. */
    bool toPixel(const cv::Vec3d &d, double &px, double &py) const
    {
        const cv::Vec3d p = R * d;
        if (p[2] <= 1e-9) return false;
        double xn = p[0] / p[2], yn = p[1] / p[2];
        if (k1 != 0.0) {
            const double g = 1.0 + k1 * (xn * xn + yn * yn);
            xn *= g;
            yn *= g;
        }
        px = f * xn + cx();
        py = f * yn + cy();
        return true;
    }
    /* This frame's pixel -> world ray (unit). The radial term is undone by a few fixed
       point steps (k1 is small). */
    cv::Vec3d toRay(double px, double py) const
    {
        const double xd = (px - cx()) / f, yd = (py - cy()) / f;
        double xn = xd, yn = yd;
        if (k1 != 0.0) {
            for (int i = 0; i < 6; ++i) {
                const double g = 1.0 + k1 * (xn * xn + yn * yn);
                xn = xd / g;
                yn = yd / g;
            }
        }
        const cv::Vec3d c(xn, yn, 1.0);
        return cv::normalize(R.t() * c);
    }
};

/* Ray -> plane (u, v); false where the projection has no image of it. */
inline bool Forward(Projection p, const cv::Vec3d &d, double &u, double &v)
{
    const double x = d[0], y = d[1], z = d[2];
    switch (p) {
    case Projection::Perspective:
        if (z <= 1e-6) return false;
        u = x / z;
        v = y / z;
        return true;
    case Projection::Cylindrical: {
        const double r = std::hypot(x, z);
        if (r <= 1e-9) return false;
        u = std::atan2(x, z);
        v = y / r;
        return true;
    }
    default: {
        const double n = std::sqrt(x * x + y * y + z * z);
        if (n <= 0) return false;
        u = std::atan2(x, z);
        v = std::asin(std::clamp(y / n, -1.0, 1.0));
        return true;
    }
    }
}

/* Plane (u, v) -> ray (not normalized). */
inline cv::Vec3d Inverse(Projection p, double u, double v)
{
    switch (p) {
    case Projection::Perspective: return cv::Vec3d(u, v, 1.0);
    case Projection::Cylindrical: return cv::Vec3d(std::sin(u), v, std::cos(u));
    default: {
        const double c = std::cos(v);
        return cv::Vec3d(std::sin(u) * c, std::sin(v), std::cos(u) * c);
    }
    }
}

/*
    The field of view the frames cover, measured on every frame's border rays after wave
    correction: the heading span (hfov), the elevation span (vfov), the largest angle any
    ray makes with the middle heading (what a perspective projection stretches by), and
    whether the frames go all the way round.
*/
struct Fov {
    double h = 0.0, v = 0.0;            // degrees
    double offAxis = 0.0;               // degrees
    bool wraps = false;
};

/* The border of a frame, n samples a side, as rays. */
inline std::vector<cv::Vec3d> BorderRays(const Camera &c, int n = 24)
{
    std::vector<cv::Vec3d> rays;
    rays.reserve(std::size_t(4 * n));
    const double W = c.width - 1, H = c.height - 1;
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / n;
        rays.push_back(c.toRay(t * W, 0));
        rays.push_back(c.toRay(W, t * H));
        rays.push_back(c.toRay(W - t * W, H));
        rays.push_back(c.toRay(0, H - t * H));
    }
    return rays;
}

inline Fov MeasureFov(const std::vector<Camera> &cams)
{
    constexpr double kDeg = 180.0 / M_PI;
    Fov fov;
    /* Headings: the covered arcs of the circle, from each frame's border, merged. A
       frame spans less than half a turn, so its arc is the shorter way round. */
    std::vector<std::pair<double, double>> arcs;
    double vMin = 1e9, vMax = -1e9, off = 0.0;
    for (const Camera &c : cams) {
        const std::vector<cv::Vec3d> rays = BorderRays(c);
        const cv::Vec3d mid = c.toRay(c.cx(), c.cy());
        const double h0 = std::atan2(mid[0], mid[2]);
        double lo = 0.0, hi = 0.0;
        for (const cv::Vec3d &d : rays) {
            double u, v;
            Forward(Projection::Spherical, d, u, v);
            double du = u - h0;
            while (du > M_PI) du -= 2 * M_PI;
            while (du < -M_PI) du += 2 * M_PI;
            lo = std::min(lo, du);
            hi = std::max(hi, du);
            vMin = std::min(vMin, v);
            vMax = std::max(vMax, v);
            off = std::max(off, std::acos(std::clamp(d[2] / cv::norm(d), -1.0, 1.0)));
        }
        arcs.push_back({h0 + lo, h0 + hi});
    }
    /* The covered share of the circle: the largest gap between arcs decides it. */
    std::vector<std::pair<double, double>> a;
    for (auto [s, e] : arcs) {
        while (s < -M_PI) { s += 2 * M_PI; e += 2 * M_PI; }
        while (s >= M_PI) { s -= 2 * M_PI; e -= 2 * M_PI; }
        a.push_back({s, e});
    }
    std::sort(a.begin(), a.end());
    double gap = 0.0, reach = a.empty() ? 0.0 : a.front().second;
    for (std::size_t i = 1; i < a.size(); ++i) {
        gap = std::max(gap, a[i].first - reach);
        reach = std::max(reach, a[i].second);
    }
    if (!a.empty()) gap = std::max(gap, a.front().first + 2 * M_PI - reach);
    fov.h = std::clamp((2 * M_PI - std::max(0.0, gap)) * kDeg, 0.0, 360.0);
    fov.wraps = gap <= 0.0;
    fov.v = (vMax - vMin) * kDeg;
    fov.offAxis = off * kDeg;
    return fov;
}

/* The auto rule and the limits (degrees). Hugin's autooptimiser and LightCraft pick a
   perspective under 100-110 degrees both ways and a cylinder while the elevation span
   is modest; Lightroom's own Auto, removed in 6.5, always chose Spherical. */
constexpr double kAutoPerspectiveMax = 100.0;   // hfov and vfov under it: Perspective
constexpr double kAutoCylinderMaxV = 100.0;     // vfov under it: Cylindrical
constexpr double kPerspectiveMaxH = 150.0;      // Perspective refused at or past it
constexpr double kPerspectiveMaxOffAxis = 80.0; // ... or when a ray is this far off axis
constexpr double kCylinderMaxV = 150.0;         // Cylindrical refused at or past it

/* Whether p can show these frames; why not otherwise. */
inline bool Feasible(Projection p, const Fov &fov, std::string *why = nullptr)
{
    auto no = [why](const std::string &w) { if (why) *why = w; return false; };
    char buf[160];
    switch (p) {
    case Projection::Perspective:
        if (fov.wraps || fov.h >= kPerspectiveMaxH || fov.offAxis >= kPerspectiveMaxOffAxis) {
            std::snprintf(buf, sizeof buf, "%.0f x %.0f degrees is too wide for a "
                          "perspective projection", fov.h, fov.v);
            return no(buf);
        }
        return true;
    case Projection::Cylindrical:
        if (fov.v >= kCylinderMaxV) {
            std::snprintf(buf, sizeof buf, "%.0f degrees from top to bottom is too tall "
                          "for a cylindrical projection", fov.v);
            return no(buf);
        }
        return true;
    default:
        return true;
    }
}

/* The projection Auto picks, with the reason in a sentence. */
inline Projection AutoPick(const Fov &fov, std::string *why = nullptr)
{
    char buf[200];
    Projection p;
    if (!fov.wraps && fov.h < kAutoPerspectiveMax && fov.v < kAutoPerspectiveMax
        && Feasible(Projection::Perspective, fov)) {
        p = Projection::Perspective;
        std::snprintf(buf, sizeof buf, "%.0f x %.0f degrees: narrow enough to keep every "
                      "straight line straight", fov.h, fov.v);
    }
    else if (fov.v < kAutoCylinderMaxV && Feasible(Projection::Cylindrical, fov)) {
        p = Projection::Cylindrical;
        std::snprintf(buf, sizeof buf, "%.0f x %.0f degrees: too wide for Perspective; a "
                      "cylinder keeps verticals straight", fov.h, fov.v);
    }
    else {
        p = Projection::Spherical;
        std::snprintf(buf, sizeof buf, "%.0f x %.0f degrees: too tall for a cylinder",
                      fov.h, fov.v);
    }
    if (why) *why = buf;
    return p;
}

/*
    The canvas: plane coordinates times scale, minus the origin, are pixel coordinates.
    Its size covers every frame's border.
*/
struct Canvas {
    Projection projection = Projection::Spherical;
    double scale = 1.0;                 // canvas px per plane unit
    double u0 = 0.0, v0 = 0.0;          // plane coordinates of pixel (0, 0)
    int width = 0, height = 0;

    void toPixel(double u, double v, double &x, double &y) const
    {
        x = u * scale - u0 * scale;
        y = v * scale - v0 * scale;
    }
    cv::Vec3d toRay(double x, double y) const
    {
        return Inverse(projection, x / scale + u0, y / scale + v0);
    }
    bool rayToPixel(const cv::Vec3d &d, double &x, double &y) const
    {
        double u, v;
        if (!Forward(projection, d, u, v)) return false;
        toPixel(u, v, x, y);
        return true;
    }
    /* The same canvas at another resolution (scale times s). */
    Canvas scaled(double s) const
    {
        Canvas c = *this;
        c.scale *= s;
        c.width = std::max(1, int(std::lround(width * s)));
        c.height = std::max(1, int(std::lround(height * s)));
        return c;
    }
};

/* The canvas that holds every frame of cams at scale (canvas px per plane unit). */
inline Canvas Layout(Projection p, const std::vector<Camera> &cams, double scale,
                     bool wraps = false)
{
    Canvas c;
    c.projection = p;
    c.scale = scale;
    double uMin = 1e18, uMax = -1e18, vMin = 1e18, vMax = -1e18;
    for (const Camera &cam : cams) {
        for (const cv::Vec3d &d : BorderRays(cam, 64)) {
            double u, v;
            if (!Forward(p, d, u, v)) continue;
            uMin = std::min(uMin, u);
            uMax = std::max(uMax, u);
            vMin = std::min(vMin, v);
            vMax = std::max(vMax, v);
        }
    }
    if (p != Projection::Perspective && wraps) {
        uMin = -M_PI;
        uMax = M_PI;
    }
    if (uMax < uMin) return c;
    c.u0 = uMin;
    c.v0 = vMin;
    c.width = std::max(1, int(std::ceil((uMax - uMin) * scale)) + 1);
    c.height = std::max(1, int(std::ceil((vMax - vMin) * scale)) + 1);
    return c;
}

/* Lightroom's limits for a merged panorama, which Winnow keeps. */
constexpr int kMaxEdge = 65000;
constexpr double kMaxPixels = 512e6;

} // namespace Pano

#endif // PANOPROJECTION_H
