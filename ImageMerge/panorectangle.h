#ifndef PANORECTANGLE_H
#define PANORECTANGLE_H

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

/*
    A PANORAMA'S RECTANGLE (Tools > Merge > Panorama), Qt-free: Auto Crop's largest
    rectangle inside the picture, and Boundary Warp, which bends the picture out to its
    bounding rectangle.

    The largest axis-aligned rectangle of a mask is the classic "maximal rectangle":
    each row's column heights (how many rows of picture end there), and for each row the
    largest rectangle under that histogram, by a stack of rising heights -- O(w x h). It
    runs on the mask shrunk to about kCropSide px (a pixel counts only when it is all
    picture), and the rectangle found is pulled in by one of those pixels so no partial
    pixel at its edge reaches the outside.
*/
namespace PanoRectangle {

constexpr int kCropSide = 1500;

/* The largest rectangle of nonzero pixels in mask (CV_8U); empty when there are none. */
inline cv::Rect Largest(const cv::Mat &mask)
{
    const int W = mask.cols, H = mask.rows;
    std::vector<int> height(static_cast<std::size_t>(W) + 1, 0);
    std::vector<int> stack;
    stack.reserve(std::size_t(W) + 1);
    long long bestArea = 0;
    cv::Rect best;
    for (int y = 0; y < H; ++y) {
        const uchar *m = mask.ptr<uchar>(y);
        for (int x = 0; x < W; ++x) height[std::size_t(x)] = m[x] ? height[std::size_t(x)] + 1 : 0;
        height[std::size_t(W)] = 0;                     // flushes the stack
        stack.clear();
        for (int x = 0; x <= W; ++x) {
            while (!stack.empty() && height[std::size_t(stack.back())] >= height[std::size_t(x)]) {
                const int h = height[std::size_t(stack.back())];
                stack.pop_back();
                const int left = stack.empty() ? 0 : stack.back() + 1;
                const long long area = (long long)h * (x - left);
                if (area > bestArea) {
                    bestArea = area;
                    best = cv::Rect(left, y - h + 1, x - left, h);
                }
            }
            stack.push_back(x);
        }
    }
    return best;
}

/* Auto Crop: the largest rectangle of picture in an outW x outH output whose coverage is
   mask (CV_8U, any size proportional to the output), in output pixels. */
inline cv::Rect AutoCrop(const cv::Mat &mask, int outW, int outH)
{
    if (mask.empty() || outW < 1 || outH < 1) return cv::Rect();
    const double s = std::min(1.0, double(kCropSide) / std::max(mask.cols, mask.rows));
    cv::Mat lowRes;
    if (s < 1.0) {
        cv::resize(mask, lowRes, cv::Size(std::max(1, int(mask.cols * s)),
                                         std::max(1, int(mask.rows * s))), 0, 0, cv::INTER_AREA);
        lowRes = lowRes >= 255;                           // all picture
    }
    else lowRes = mask > 0;
    cv::Rect r = Largest(lowRes);
    if (r.width > 2 && r.height > 2) r = cv::Rect(r.x + 1, r.y + 1, r.width - 2, r.height - 2);
    if (r.area() == 0) return cv::Rect();
    /* Back to output pixels, inward. */
    const double fx = double(outW) / lowRes.cols, fy = double(outH) / lowRes.rows;
    const int x0 = int(std::ceil(r.x * fx)), y0 = int(std::ceil(r.y * fy));
    const int x1 = int(std::floor(r.br().x * fx)), y1 = int(std::floor(r.br().y * fy));
    return cv::Rect(cv::Point(x0, y0), cv::Point(std::max(x0 + 1, x1), std::max(y0 + 1, y1)))
           & cv::Rect(0, 0, outW, outH);
}


/*
    BOUNDARY WARP: the picture stretched so its ragged edge reaches the canvas's own
    rectangle, at a strength t from 0 (none) to 1 (the rectangle filled).

    Winnow's own method, chosen to stay clear of Adobe's (US 9,978,120: corner points
    found on the boundary, a thin-plate spline and a mesh optimized for shape and
    boundary energies). Here nothing is optimized and no corner is chosen:

      1. The edge: each point on the rectangle's border is matched to where the ray
         toward it leaves the picture, cast from the nearest point of the picture's
         CENTER LINE (a segment along the long axis, through the point deepest inside,
         ending half the short side from each end: a stadium, so a wide panorama's
         rays fan out at its ends as a square's do from its center). One rule all the
         way round, so the four sides meet without a corner being picked.
      2. The inside: the displacement is HARMONIC -- the solution of Laplace's equation
         with those border values (a smooth membrane, like the push-pull fill), solved
         by over-relaxation on a coarse grid from a transfinite (Coons) start.
      3. The strength scales the displacement.

    The displacement is kept per grid node as a share of the output's width and height,
    so one solve serves the preview and the full merge.
*/
struct BoundaryWarp {
    cv::Mat dx, dy;                     // CV_32F, grid nodes, shares of W and H
    bool empty() const { return dx.empty(); }

    /* Output (x, y) of a W x H output -> canvas (cx, cy), at strength t. */
    void map(double x, double y, int W, int H, double t, double &cx, double &cy) const
    {
        cx = x;
        cy = y;
        if (empty() || t <= 0) return;
        const double gx = std::clamp(x / std::max(1, W - 1) * (dx.cols - 1), 0.0,
                                     double(dx.cols - 1));
        const double gy = std::clamp(y / std::max(1, H - 1) * (dx.rows - 1), 0.0,
                                     double(dx.rows - 1));
        const int x0 = std::min(int(gx), dx.cols - 2 < 0 ? 0 : dx.cols - 2);
        const int y0 = std::min(int(gy), dx.rows - 2 < 0 ? 0 : dx.rows - 2);
        const int x1 = std::min(x0 + 1, dx.cols - 1), y1 = std::min(y0 + 1, dx.rows - 1);
        const double ax = gx - x0, ay = gy - y0;
        auto at = [&](const cv::Mat &m) {
            const double a = m.at<float>(y0, x0) + (m.at<float>(y0, x1) - m.at<float>(y0, x0)) * ax;
            const double b = m.at<float>(y1, x0) + (m.at<float>(y1, x1) - m.at<float>(y1, x0)) * ax;
            return a + (b - a) * ay;
        };
        cx = x + t * at(dx) * (W - 1);
        cy = y + t * at(dy) * (H - 1);
    }
};

/* The warp for a picture whose coverage is mask (CV_8U, the output's shape at any
   scale). Empty when there is no picture. */
inline BoundaryWarp SolveBoundaryWarp(const cv::Mat &coverage, int gridLong = 160)
{
    BoundaryWarp w;
    if (coverage.empty() || cv::countNonZero(coverage) == 0) return w;
    /* The picture, closed over pinholes, its largest piece, its holes filled: the ray
       then leaves it once. */
    cv::Mat m = coverage > 0;
    cv::morphologyEx(m, m, cv::MORPH_CLOSE,
                     cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5)));
    {
        cv::Mat labels, stats, cents;
        const int n = cv::connectedComponentsWithStats(m, labels, stats, cents, 8);
        int best = 0, area = 0;
        for (int i = 1; i < n; ++i)
            if (stats.at<int>(i, cv::CC_STAT_AREA) > area) {
                area = stats.at<int>(i, cv::CC_STAT_AREA);
                best = i;
            }
        m = labels == best;
        cv::Mat outside;
        cv::copyMakeBorder(m, outside, 1, 1, 1, 1, cv::BORDER_CONSTANT, cv::Scalar(0));
        cv::floodFill(outside, cv::Point(0, 0), cv::Scalar(128));
        m = outside(cv::Rect(1, 1, m.cols, m.rows)) != 128;
    }
    const int W = m.cols, H = m.rows;
    /* The center line: through the point deepest inside, along the long axis. */
    cv::Point2d c0, c1;
    {
        cv::Mat d;
        cv::distanceTransform(m, d, cv::DIST_L2, 3);
        cv::Point at;
        cv::minMaxLoc(d, nullptr, nullptr, nullptr, &at);
        const double half = std::min(W, H) / 2.0;
        if (W >= H) {
            c0 = {std::min(half, double(at.x)), double(at.y)};
            c1 = {std::max(W - 1 - half, double(at.x)), double(at.y)};
        }
        else {
            c0 = {double(at.x), std::min(half, double(at.y))};
            c1 = {double(at.x), std::max(H - 1 - half, double(at.y))};
        }
    }
    auto centerFor = [&c0, &c1](const cv::Point2d &p) {
        const cv::Point2d d = c1 - c0;
        const double l2 = d.dot(d);
        const double t = l2 > 0 ? std::clamp((p - c0).dot(d) / l2, 0.0, 1.0) : 0.0;
        return c0 + d * t;
    };
    auto inside = [&m, W, H](double x, double y) {
        const int ix = int(std::lround(x)), iy = int(std::lround(y));
        return ix >= 0 && iy >= 0 && ix < W && iy < H && m.at<uchar>(iy, ix);
    };
    /* Where the ray toward p leaves the picture (p itself when it is inside). */
    auto exitToward = [&](cv::Point2d p) {
        const cv::Point2d c = centerFor(p);
        const cv::Point2d d = p - c;
        const double len = std::hypot(d.x, d.y);
        if (len < 1e-9) return p;
        const int steps = int(std::ceil(len * 2));
        cv::Point2d last = c;
        for (int k = 1; k <= steps; ++k) {
            const cv::Point2d q = c + d * (double(k) / steps);
            if (!inside(q.x, q.y)) return last;
            last = q;
        }
        return p;
    };

    const double s = double(gridLong) / std::max(W, H);
    const int gw = std::max(3, int(std::lround(W * s)) + 1);
    const int gh = std::max(3, int(std::lround(H * s)) + 1);
    w.dx = cv::Mat(gh, gw, CV_32F, cv::Scalar(0));
    w.dy = cv::Mat(gh, gw, CV_32F, cv::Scalar(0));
    auto node = [&](int i, int j) {
        return cv::Point2d(double(i) / (gw - 1) * (W - 1), double(j) / (gh - 1) * (H - 1));
    };
    auto setBorder = [&](int i, int j) {
        const cv::Point2d p = node(i, j);
        const cv::Point2d e = exitToward(p);
        w.dx.at<float>(j, i) = float((e.x - p.x) / std::max(1, W - 1));
        w.dy.at<float>(j, i) = float((e.y - p.y) / std::max(1, H - 1));
    };
    for (int i = 0; i < gw; ++i) { setBorder(i, 0); setBorder(i, gh - 1); }
    for (int j = 1; j < gh - 1; ++j) { setBorder(0, j); setBorder(gw - 1, j); }

    /* The start: Coons' transfinite interpolation of the border. */
    for (cv::Mat *f : {&w.dx, &w.dy}) {
        cv::Mat &a = *f;
        for (int j = 1; j < gh - 1; ++j)
            for (int i = 1; i < gw - 1; ++i) {
                const double u = double(i) / (gw - 1), v = double(j) / (gh - 1);
                const double edges = (1 - v) * a.at<float>(0, i) + v * a.at<float>(gh - 1, i)
                                     + (1 - u) * a.at<float>(j, 0) + u * a.at<float>(j, gw - 1);
                const double corners = (1 - u) * (1 - v) * a.at<float>(0, 0)
                                       + u * (1 - v) * a.at<float>(0, gw - 1)
                                       + (1 - u) * v * a.at<float>(gh - 1, 0)
                                       + u * v * a.at<float>(gh - 1, gw - 1);
                a.at<float>(j, i) = float(edges - corners);
            }
        /* Laplace's equation by successive over-relaxation, the grid's own aspect
           weighting the neighbors (a node's spacing differs across and down). */
        const double hx = double(W - 1) / (gw - 1), hy = double(H - 1) / (gh - 1);
        const double ax = 1.0 / (hx * hx), ay = 1.0 / (hy * hy);
        const double omega = 1.9;
        for (int it = 0; it < 2000; ++it) {
            double change = 0;
            for (int j = 1; j < gh - 1; ++j) {
                float *r = a.ptr<float>(j);
                const float *up = a.ptr<float>(j - 1), *dn = a.ptr<float>(j + 1);
                for (int i = 1; i < gw - 1; ++i) {
                    const double g = (ax * (r[i - 1] + r[i + 1]) + ay * (up[i] + dn[i]))
                                     / (2 * (ax + ay));
                    const double nv = r[i] + omega * (g - r[i]);
                    change = std::max(change, std::abs(nv - r[i]));
                    r[i] = float(nv);
                }
            }
            if (change < 1e-6) break;
        }
    }
    return w;
}

} // namespace PanoRectangle

#endif // PANORECTANGLE_H
