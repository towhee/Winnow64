#include "ImageMerge/panocompose.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace PanoCompose {

namespace {

constexpr int kStep = 8;                    // the resample map's grid, px
constexpr float kLogFloor = 1e-5f;          // the log's floor: -16.6 stops
constexpr float kAside = 1e-4f;             // a frame's weight off its own seam

/* log2 luminance of a camera RGB pixel (no white balance: a frame's own measure). */
inline float LogLum(const float *p)
{
    const float Y = 0.3f * p[0] + 0.5f * p[1] + 0.2f * p[2];
    return std::log2(std::max(Y, kLogFloor));
}

/* The plane-unit ratio between two canvases of one panorama. */
inline double Ratio(const Pano::Canvas &to, const Pano::Canvas &from)
{
    return to.scale / from.scale;
}

/* Dynamic-programming seam through cost (CV_32F, +inf where the seam may not go), top
   to bottom; returns per row the seam's column, -1 where the row has none. */
std::vector<int> SeamDown(const cv::Mat &cost)
{
    const int W = cost.cols, H = cost.rows;
    const float inf = std::numeric_limits<float>::infinity();
    cv::Mat E(H, W, CV_32F, cv::Scalar(inf));
    cv::Mat from(H, W, CV_8S, cv::Scalar(-2));          // -2 start, -1/0/1 parent offset
    for (int y = 0; y < H; ++y) {
        const float *c = cost.ptr<float>(y);
        float *e = E.ptr<float>(y);
        schar *f = from.ptr<schar>(y);
        const float *up = y > 0 ? E.ptr<float>(y - 1) : nullptr;
        for (int x = 0; x < W; ++x) {
            if (!std::isfinite(c[x])) continue;
            float best = inf;
            int off = -2;
            if (up)
                for (int d = -1; d <= 1; ++d) {
                    const int xx = x + d;
                    if (xx >= 0 && xx < W && up[xx] < best) { best = up[xx]; off = d; }
                }
            e[x] = c[x] + (std::isfinite(best) ? best : 0.0f);
            f[x] = schar(std::isfinite(best) ? off : -2);
        }
    }
    std::vector<int> seam(std::size_t(H), -1);
    int y = H - 1, x = -1;
    while (y >= 0) {
        if (x < 0) {
            /* A new run: the cheapest end in this row. */
            const float *e = E.ptr<float>(y);
            float best = inf;
            for (int xx = 0; xx < W; ++xx)
                if (e[xx] < best) { best = e[xx]; x = xx; }
            if (x < 0) { --y; continue; }
        }
        seam[std::size_t(y)] = x;
        const schar f = from.at<schar>(y, x);
        x = f == -2 ? -1 : x + f;
        --y;
    }
    return seam;
}

/* Sum of each 2 x 2 block (the last odd row or column alone): exact halving, so every
   level's cells sit on the same pixels whatever the image's size. */
cv::Mat Halve(const cv::Mat &a)
{
    const int ch = a.channels();
    cv::Mat b(cv::Size((a.cols + 1) / 2, (a.rows + 1) / 2), a.type(), cv::Scalar::all(0));
    for (int y = 0; y < a.rows; ++y) {
        const float *s = a.ptr<float>(y);
        float *d = b.ptr<float>(y / 2);
        for (int x = 0; x < a.cols; ++x)
            for (int c = 0; c < ch; ++c) d[(x / 2) * ch + c] += s[x * ch + c];
    }
    return b;
}

/* a doubled to size sz, bilinear on the cells' centers (cell X's center is fine pixel
   2X + 0.5). */
cv::Mat Double(const cv::Mat &a, cv::Size sz)
{
    const int ch = a.channels();
    cv::Mat b(sz, a.type());
    for (int y = 0; y < sz.height; ++y) {
        const double fy = std::clamp((y - 0.5) / 2.0, 0.0, double(a.rows - 1));
        const int y0 = int(fy), y1 = std::min(y0 + 1, a.rows - 1);
        const float ay = float(fy - y0);
        const float *r0 = a.ptr<float>(y0), *r1 = a.ptr<float>(y1);
        float *d = b.ptr<float>(y);
        for (int x = 0; x < sz.width; ++x) {
            const double fx = std::clamp((x - 0.5) / 2.0, 0.0, double(a.cols - 1));
            const int x0 = int(fx), x1 = std::min(x0 + 1, a.cols - 1);
            const float ax = float(fx - x0);
            for (int c = 0; c < ch; ++c) {
                const float t = r0[x0 * ch + c] + (r0[x1 * ch + c] - r0[x0 * ch + c]) * ax;
                const float u = r1[x0 * ch + c] + (r1[x1 * ch + c] - r1[x0 * ch + c]) * ax;
                d[x * ch + c] = t + (u - t) * ay;
            }
        }
    }
    return b;
}

/* Laplacian pyramid helpers. */
void Down(const cv::Mat &a, cv::Mat &b) { cv::pyrDown(a, b); }
void Up(const cv::Mat &a, cv::Mat &b, cv::Size sz) { cv::pyrUp(a, b, sz); }

} // namespace

int AutoBands(int shortSide)
{
    /* The coarsest band about 1% of the short side: wide enough to carry what the gain
       compensation leaves of a tone step, narrow enough not to wash a sky into a hill. */
    const double b = std::log2(std::max(2.0, 0.01 * shortSide));
    return std::clamp(int(std::lround(b)), 1, 8);
}

void PushPull(cv::Mat &img, const cv::Mat &mask, int levels)
{
    if (img.empty()) return;
    const int ch = img.channels();
    cv::Mat w;
    mask.convertTo(w, CV_32F, 1.0 / 255.0);
    cv::threshold(w, w, 0.5, 1.0, cv::THRESH_BINARY);
    std::vector<cv::Mat> val{img.clone()}, wt{w};
    {
        std::vector<cv::Mat> planes;
        cv::split(val[0], planes);
        for (cv::Mat &p : planes) p = p.mul(w);
        cv::merge(planes, val[0]);
    }
    while ((val.back().cols > 1 || val.back().rows > 1)
           && (levels <= 0 || int(val.size()) <= levels)) {
        /* Sums, not means: a cell's value over its weight is its masked mean. */
        val.push_back(Halve(val.back()));
        wt.push_back(Halve(wt.back()));
    }
    /* Pull: from the top, each level's averages where it has any weight, the coarser
       filled level elsewhere, blended by the weight. */
    cv::Mat filled;
    if (levels > 0) {
        /* The top level's gaps: the nearest cell that holds anything, so the fill stays
           local (a tile's mean would differ from its neighbor's). */
        const cv::Mat &v = val.back(), &ww = wt.back();
        filled = cv::Mat(v.size(), v.type(), cv::Scalar::all(0));
        cv::Mat empty = ww <= 1e-6f, dist, label;
        if (cv::countNonZero(empty) < int(empty.total())) {
            cv::distanceTransform(empty, dist, label, cv::DIST_L2, 3, cv::DIST_LABEL_PIXEL);
            std::vector<cv::Point> at(std::size_t(empty.total()) + 1);
            for (int y = 0; y < v.rows; ++y)
                for (int x = 0; x < v.cols; ++x)
                    if (!empty.at<uchar>(y, x)) at[std::size_t(label.at<int>(y, x))] = {x, y};
            for (int y = 0; y < v.rows; ++y)
                for (int x = 0; x < v.cols; ++x) {
                    const cv::Point p = empty.at<uchar>(y, x)
                                            ? at[std::size_t(label.at<int>(y, x))]
                                            : cv::Point(x, y);
                    const float w0 = ww.at<float>(p.y, p.x);
                    for (int c = 0; c < ch; ++c)
                        filled.ptr<float>(y)[x * ch + c] = v.ptr<float>(p.y)[p.x * ch + c] / w0;
                }
        }
    }
    for (int k = int(val.size()) - 1; k >= 0; --k) {
        cv::Mat avg(val[std::size_t(k)].size(), val[std::size_t(k)].type());
        cv::Mat up;
        if (!filled.empty()) up = Double(filled, val[std::size_t(k)].size());
        for (int y = 0; y < avg.rows; ++y) {
            const float *v = val[std::size_t(k)].ptr<float>(y);
            const float *ww = wt[std::size_t(k)].ptr<float>(y);
            const float *u = up.empty() ? nullptr : up.ptr<float>(y);
            float *o = avg.ptr<float>(y);
            for (int x = 0; x < avg.cols; ++x) {
                const float a = ww[x] > 1e-6f ? 1.0f : 0.0f;    // any cover: its own
                for (int c = 0; c < ch; ++c) {
                    const float own = ww[x] > 1e-6f ? v[x * ch + c] / ww[x] : 0.0f;
                    const float coarse = u ? u[x * ch + c] : own;
                    o[x * ch + c] = own * a + coarse * (1 - a);
                }
            }
        }
        filled = avg;
    }
    filled.copyTo(img, mask == 0);
}

Seams FindSeams(const Pano::Canvas &canvas, const std::vector<Pano::Camera> &cams,
                const std::vector<Small> &lowRes, double pixels, bool gainCompensate)
{
    Seams s;
    const int N = int(cams.size());
    const double k = std::min(1.0, std::sqrt(pixels / std::max(1.0, double(canvas.width)
                                                                    * canvas.height)));
    s.canvas = canvas.scaled(k);
    const int W = s.canvas.width, H = s.canvas.height;
    s.labels = cv::Mat(H, W, CV_8U, cv::Scalar(0));
    s.coverage = cv::Mat(H, W, CV_8U, cv::Scalar(0));
    s.gains.assign(std::size_t(N), 1.0);
    if (N == 0 || W < 2 || H < 2) return s;

    /* Each frame's log luminance on the seam canvas, and where it is. */
    std::vector<cv::Mat> L(static_cast<std::size_t>(N)), V(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i) {
        const Small &sm = lowRes[std::size_t(i)];
        const Pano::Camera &cam = cams[std::size_t(i)];
        cv::Mat lum(sm.h, sm.w, CV_32F);
        for (int y = 0; y < sm.h; ++y) {
            float *o = lum.ptr<float>(y);
            const float *p = sm.rgb + std::size_t(y) * sm.w * 3;
            for (int x = 0; x < sm.w; ++x) o[x] = LogLum(p + x * 3);
        }
        cv::Mat mx(H, W, CV_32F), my(H, W, CV_32F);
        cv::Mat &v = V[std::size_t(i)];
        v = cv::Mat(H, W, CV_8U, cv::Scalar(0));
        cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &rows) {
            for (int y = rows.start; y < rows.end; ++y) {
                float *ox = mx.ptr<float>(y), *oy = my.ptr<float>(y);
                uchar *ov = v.ptr<uchar>(y);
                for (int x = 0; x < W; ++x) {
                    double px, py;
                    ox[x] = oy[x] = -10;
                    if (!cam.toPixel(s.canvas.toRay(x, y), px, py)) continue;
                    const double sx = (px + 0.5) / sm.toFull - 0.5;
                    const double sy = (py + 0.5) / sm.toFull - 0.5;
                    if (sx < 0 || sy < 0 || sx > sm.w - 1 || sy > sm.h - 1) continue;
                    ox[x] = float(sx);
                    oy[x] = float(sy);
                    ov[x] = 255;
                }
            }
        });
        cv::remap(lum, L[std::size_t(i)], mx, my, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
        s.coverage |= v;
    }

    /* Gains: the median log ratio of every overlap, least squares with a weak pull to
       1. */
    std::vector<double> x(std::size_t(N), 0.0);
    if (gainCompensate && N > 1) {
        const float lo = std::log2(0.002f), hi = std::log2(0.9f);
        cv::Mat A(N, N, CV_64F, cv::Scalar(0)), b(N, 1, CV_64F, cv::Scalar(0));
        double nSum = 0;
        int pairs = 0;
        for (int i = 0; i < N; ++i)
            for (int j = i + 1; j < N; ++j) {
                std::vector<float> d;
                for (int y = 0; y < H; ++y) {
                    const uchar *vi = V[std::size_t(i)].ptr<uchar>(y);
                    const uchar *vj = V[std::size_t(j)].ptr<uchar>(y);
                    const float *li = L[std::size_t(i)].ptr<float>(y);
                    const float *lj = L[std::size_t(j)].ptr<float>(y);
                    for (int xx = 0; xx < W; ++xx)
                        if (vi[xx] && vj[xx] && li[xx] > lo && li[xx] < hi && lj[xx] > lo
                            && lj[xx] < hi) d.push_back(li[xx] - lj[xx]);
                }
                if (d.size() < 100) continue;
                std::nth_element(d.begin(), d.begin() + std::ptrdiff_t(d.size() / 2), d.end());
                const double dij = d[d.size() / 2], n = double(d.size());
                /* x_i - x_j = -d_ij, weighted by the overlap. */
                A.at<double>(i, i) += n;
                A.at<double>(j, j) += n;
                A.at<double>(i, j) -= n;
                A.at<double>(j, i) -= n;
                b.at<double>(i) -= n * dij;
                b.at<double>(j) += n * dij;
                nSum += n;
                ++pairs;
            }
        if (pairs > 0) {
            const double lambda = 0.01 * nSum / pairs;
            for (int i = 0; i < N; ++i) A.at<double>(i, i) += lambda;
            cv::Mat sol;
            if (cv::solve(A, b, sol, cv::DECOMP_CHOLESKY) || cv::solve(A, b, sol, cv::DECOMP_SVD))
                for (int i = 0; i < N; ++i) x[std::size_t(i)] = sol.at<double>(i);
        }
        char buf[64];
        std::string g = "gains (stops):";
        for (int i = 0; i < N; ++i) {
            s.gains[std::size_t(i)] = std::exp2(x[std::size_t(i)]);
            std::snprintf(buf, sizeof buf, " %+.2f", x[std::size_t(i)]);
            g += buf;
        }
        s.notes.push_back(g);
    }

    /* Seams: deepest-inside first. */
    std::vector<cv::Mat> D(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i) {
        cv::Mat pad;
        cv::copyMakeBorder(V[std::size_t(i)], pad, 1, 1, 1, 1, cv::BORDER_CONSTANT, 0);
        cv::Mat d;
        cv::distanceTransform(pad, d, cv::DIST_L2, 3);
        D[std::size_t(i)] = d(cv::Rect(1, 1, W, H)).clone();
    }
    for (int y = 0; y < H; ++y) {
        uchar *lab = s.labels.ptr<uchar>(y);
        for (int xx = 0; xx < W; ++xx) {
            float best = 0;
            for (int i = 0; i < N; ++i) {
                const float d = D[std::size_t(i)].at<float>(y, xx);
                if (V[std::size_t(i)].at<uchar>(y, xx) && d > best) {
                    best = d;
                    lab[xx] = uchar(i + 1);
                }
            }
        }
    }
    /* ... then each overlap's border along its cheapest path. */
    const float inf = std::numeric_limits<float>::infinity();
    for (int i = 0; i < N; ++i)
        for (int j = i + 1; j < N; ++j) {
            cv::Mat R = (V[std::size_t(i)] & V[std::size_t(j)])
                        & ((s.labels == i + 1) | (s.labels == j + 1));
            if (cv::countNonZero(R) < 50) continue;
            const cv::Moments mi = cv::moments(V[std::size_t(i)], true);
            const cv::Moments mj = cv::moments(V[std::size_t(j)], true);
            if (mi.m00 <= 0 || mj.m00 <= 0) continue;
            const double dx = mj.m10 / mj.m00 - mi.m10 / mi.m00;
            const double dy = mj.m01 / mj.m00 - mi.m01 / mi.m00;
            const bool across = std::abs(dx) >= std::abs(dy);   // a seam running down
            const cv::Rect box = cv::boundingRect(R);
            cv::Mat cost(box.size(), CV_32F, cv::Scalar(inf));
            const float gi = float(x[std::size_t(i)]), gj = float(x[std::size_t(j)]);
            for (int y = 0; y < box.height; ++y)
                for (int xx = 0; xx < box.width; ++xx) {
                    const int X = box.x + xx, Y = box.y + y;
                    if (!R.at<uchar>(Y, X)) continue;
                    const float diff = std::min(2.0f, std::abs(L[std::size_t(i)].at<float>(Y, X) + gi
                                                               - L[std::size_t(j)].at<float>(Y, X) - gj));
                    const float di = D[std::size_t(i)].at<float>(Y, X);
                    const float dj = D[std::size_t(j)].at<float>(Y, X);
                    /* A little pull to the middle of the overlap, so a flat sky does not
                       put the seam against a frame's edge. */
                    cost.at<float>(y, xx) = diff + 0.02f + 0.05f * std::abs(di - dj)
                                                             / std::max(1.0f, di + dj);
                }
            const bool iFirst = across ? dx > 0 : dy > 0;       // i left of / above j
            const uchar first = uchar((iFirst ? i : j) + 1), second = uchar((iFirst ? j : i) + 1);
            if (across) {
                const std::vector<int> seam = SeamDown(cost);
                for (int y = 0; y < box.height; ++y) {
                    if (seam[std::size_t(y)] < 0) continue;
                    for (int xx = 0; xx < box.width; ++xx)
                        if (R.at<uchar>(box.y + y, box.x + xx))
                            s.labels.at<uchar>(box.y + y, box.x + xx) =
                                xx < seam[std::size_t(y)] ? first : second;
                }
            }
            else {
                const std::vector<int> seam = SeamDown(cost.t());
                for (int xx = 0; xx < box.width; ++xx) {
                    if (seam[std::size_t(xx)] < 0) continue;
                    for (int y = 0; y < box.height; ++y)
                        if (R.at<uchar>(box.y + y, box.x + xx))
                            s.labels.at<uchar>(box.y + y, box.x + xx) =
                                y < seam[std::size_t(xx)] ? first : second;
                }
            }
        }
    return s;
}

bool Blend(const Pano::Canvas &canvas, int outW, int outH, const Warp &warp,
           const std::vector<Layer> &layers, const Seams &seams, const Options &o,
           const Put &put, std::string *err)
{
    const int N = int(layers.size());
    if (outW < 1 || outH < 1 || N == 0) return true;
    auto stop = [&o]() { return o.aborted && o.aborted(); };
    const int bands = o.bands > 0 ? o.bands : AutoBands(std::min(outW, outH));
    const int margin = 4 << bands;
    const int core = std::max(256, o.tile);
    const double toSeam = Ratio(seams.canvas, canvas);
    auto canvasAt = [&warp](double x, double y, double &cx, double &cy) {
        if (warp) warp(x, y, cx, cy);
        else { cx = x; cy = y; }
    };

    /* Each frame's footprint on the output, from a coarse grid. */
    std::vector<cv::Rect> foot(static_cast<std::size_t>(N));
    {
        constexpr int g = 64;
        for (int i = 0; i < N; ++i) {
            const Pano::Camera &cam = layers[std::size_t(i)].cam;
            int x0 = outW, y0 = outH, x1 = -1, y1 = -1;
            for (int y = 0; y <= outH + g - 1; y += g)
                for (int x = 0; x <= outW + g - 1; x += g) {
                    const int X = std::min(x, outW - 1), Y = std::min(y, outH - 1);
                    double cx, cy, px, py;
                    canvasAt(X, Y, cx, cy);
                    if (!cam.toPixel(canvas.toRay(cx, cy), px, py)) continue;
                    if (px < -2 * g || py < -2 * g || px > cam.width + 2 * g
                        || py > cam.height + 2 * g) continue;
                    x0 = std::min(x0, X);
                    y0 = std::min(y0, Y);
                    x1 = std::max(x1, X);
                    y1 = std::max(y1, Y);
                }
            if (x1 >= 0)
                foot[std::size_t(i)] = cv::Rect(cv::Point(x0 - g, y0 - g),
                                                cv::Point(x1 + g + 1, y1 + g + 1))
                                       & cv::Rect(0, 0, outW, outH);
        }
    }

    /* Tiles, down each column for a wide output (each frame loaded once), else across
       each row. */
    std::vector<cv::Rect> tiles;
    const bool wide = outW >= outH;
    const int nx = (outW + core - 1) / core, ny = (outH + core - 1) / core;
    for (int a = 0; a < (wide ? nx : ny); ++a)
        for (int b = 0; b < (wide ? ny : nx); ++b) {
            const int tx = wide ? a : b, ty = wide ? b : a;
            tiles.push_back(cv::Rect(tx * core, ty * core, std::min(core, outW - tx * core),
                                     std::min(core, outH - ty * core)));
        }
    std::vector<int> uses(static_cast<std::size_t>(N), 0);
    std::vector<std::vector<int>> tileLayers(tiles.size());
    for (std::size_t t = 0; t < tiles.size(); ++t) {
        const cv::Rect ext = cv::Rect(tiles[t].x - margin, tiles[t].y - margin,
                                      tiles[t].width + 2 * margin, tiles[t].height + 2 * margin)
                             & cv::Rect(0, 0, outW, outH);
        for (int i = 0; i < N; ++i)
            if ((foot[std::size_t(i)] & ext).area() > 0) {
                tileLayers[t].push_back(i);
                ++uses[std::size_t(i)];
            }
    }

    struct Resident {
        std::shared_ptr<const cv::Mat> rgb;
        std::vector<cv::Mat> planes;            // split, when the channels sample apart
    };
    std::map<int, Resident> resident;

    for (std::size_t t = 0; t < tiles.size(); ++t) {
        if (stop()) return false;
        const cv::Rect coreR = tiles[t];
        const cv::Rect T = cv::Rect(coreR.x - margin, coreR.y - margin,
                                    coreR.width + 2 * margin, coreR.height + 2 * margin)
                           & cv::Rect(0, 0, outW, outH);
        /* The pyramid's sums. */
        std::vector<cv::Size> sizes{T.size()};
        for (int k = 0; k < bands; ++k)
            sizes.push_back(cv::Size((sizes.back().width + 1) / 2,
                                     (sizes.back().height + 1) / 2));
        std::vector<cv::Mat> acc, wsum;
        for (const cv::Size &sz : sizes) {
            acc.push_back(cv::Mat(sz, CV_32FC3, cv::Scalar::all(0)));
            wsum.push_back(cv::Mat(sz, CV_32F, cv::Scalar(0)));
        }
        cv::Mat covered(T.size(), CV_8U, cv::Scalar(0));

        for (int i : tileLayers[t]) {
            if (stop()) return false;
            const Layer &ly = layers[std::size_t(i)];
            if (!resident.count(i)) {
                Resident r;
                r.rgb = ly.load ? ly.load() : nullptr;
                if (!r.rgb || r.rgb->empty() || r.rgb->type() != CV_32FC3) {
                    if (err) *err = "frame " + std::to_string(i + 1) + " could not be read";
                    return false;
                }
                if (ly.tca) cv::split(*r.rgb, r.planes);
                resident[i] = std::move(r);
            }
            const Resident &res = resident[i];
            const int SW = res.rgb->cols, SH = res.rgb->rows;

            /* The map's grid over the tile: source coords per channel, gain, canvas. */
            const int gw = (T.width + kStep - 1) / kStep + 1;
            const int gh = (T.height + kStep - 1) / kStep + 1;
            constexpr int kF = 9;                   // sx[3], sy[3], gain, cx, cy
            std::vector<float> grid(std::size_t(gw) * gh * kF,
                                    std::numeric_limits<float>::quiet_NaN());
            cv::parallel_for_(cv::Range(0, gh), [&](const cv::Range &rows) {
                for (int gy = rows.start; gy < rows.end; ++gy)
                    for (int gx = 0; gx < gw; ++gx) {
                        float *g = grid.data() + (std::size_t(gy) * gw + gx) * kF;
                        double cx, cy, px, py;
                        canvasAt(T.x + gx * kStep, T.y + gy * kStep, cx, cy);
                        if (!ly.cam.toPixel(canvas.toRay(cx, cy), px, py)) continue;
                        Sample sm;
                        if (ly.map) ly.map(px, py, sm);
                        else for (int c = 0; c < 3; ++c) { sm.sx[c] = float(px); sm.sy[c] = float(py); }
                        for (int c = 0; c < 3; ++c) { g[c] = sm.sx[c]; g[3 + c] = sm.sy[c]; }
                        g[6] = sm.gain;
                        g[7] = float(cx);
                        g[8] = float(cy);
                    }
            });
            /* Resample, a band of rows at a time (the full-size maps stay small). */
            cv::Mat logImg(T.size(), CV_32FC3, cv::Scalar::all(0));
            cv::Mat valid(T.size(), CV_8U, cv::Scalar(0));
            cv::Mat weight(T.size(), CV_32F, cv::Scalar(0));
            const float gainAll = float(ly.exposure);
            constexpr int kBand = 128;
            for (int b0 = 0; b0 < T.height; b0 += kBand) {
                const int bh = std::min(kBand, T.height - b0);
                std::vector<cv::Mat> maps(ly.tca ? 3 : 1);
                for (cv::Mat &m : maps) m.create(bh, T.width, CV_32FC2);
                cv::Mat gain(bh, T.width, CV_32F), cxy(bh, T.width, CV_32FC2);
                cv::Mat ok(bh, T.width, CV_8U);
                cv::parallel_for_(cv::Range(0, bh), [&](const cv::Range &rows) {
                    for (int yy = rows.start; yy < rows.end; ++yy) {
                        const int y = b0 + yy;
                        const int gy = y / kStep;
                        const float fy = float(y - gy * kStep) / kStep;
                        for (int x = 0; x < T.width; ++x) {
                            const int gx = x / kStep;
                            const float fx = float(x - gx * kStep) / kStep;
                            const float *g00 = grid.data() + (std::size_t(gy) * gw + gx) * kF;
                            const float *g01 = g00 + kF;
                            const float *g10 = g00 + std::size_t(gw) * kF;
                            const float *g11 = g10 + kF;
                            if (std::isnan(g00[0]) || std::isnan(g01[0]) || std::isnan(g10[0])
                                || std::isnan(g11[0])) {
                                ok.at<uchar>(yy, x) = 0;
                                for (cv::Mat &m : maps) m.at<cv::Vec2f>(yy, x) = cv::Vec2f(-10, -10);
                                continue;
                            }
                            float v[kF];
                            for (int f = 0; f < kF; ++f) {
                                const float top = g00[f] + (g01[f] - g00[f]) * fx;
                                const float bot = g10[f] + (g11[f] - g10[f]) * fx;
                                v[f] = top + (bot - top) * fy;
                            }
                            if (ly.tca)
                                for (int c = 0; c < 3; ++c)
                                    maps[std::size_t(c)].at<cv::Vec2f>(yy, x) = cv::Vec2f(v[c], v[3 + c]);
                            else maps[0].at<cv::Vec2f>(yy, x) = cv::Vec2f(v[1], v[4]);
                            gain.at<float>(yy, x) = v[6] * gainAll;
                            cxy.at<cv::Vec2f>(yy, x) = cv::Vec2f(v[7], v[8]);
                            ok.at<uchar>(yy, x) = (v[1] >= -0.5f && v[4] >= -0.5f
                                                   && v[1] <= SW - 0.5f && v[4] <= SH - 0.5f)
                                                      ? 255 : 0;
                        }
                    }
                });
                cv::Mat out;
                if (ly.tca) {
                    std::vector<cv::Mat> ch(3);
                    for (int c = 0; c < 3; ++c)
                        cv::remap(res.planes[std::size_t(c)], ch[std::size_t(c)],
                                  maps[std::size_t(c)], cv::noArray(), cv::INTER_LANCZOS4,
                                  cv::BORDER_REPLICATE);
                    cv::merge(ch, out);
                }
                else cv::remap(*res.rgb, out, maps[0], cv::noArray(), cv::INTER_LANCZOS4,
                               cv::BORDER_REPLICATE);
                for (int yy = 0; yy < bh; ++yy) {
                    const int y = b0 + yy;
                    const float *s = out.ptr<float>(yy);
                    const float *gn = gain.ptr<float>(yy);
                    const uchar *k = ok.ptr<uchar>(yy);
                    float *d = logImg.ptr<float>(y);
                    uchar *vd = valid.ptr<uchar>(y);
                    float *wd = weight.ptr<float>(y);
                    for (int x = 0; x < T.width; ++x) {
                        if (!k[x]) continue;
                        vd[x] = 255;
                        for (int c = 0; c < 3; ++c)
                            d[x * 3 + c] = std::log2(std::max(s[x * 3 + c] * gn[x], kLogFloor));
                        const cv::Vec2f cc = cxy.at<cv::Vec2f>(yy, x);
                        const int lx = int(std::lround(cc[0] * toSeam));
                        const int ly2 = int(std::lround(cc[1] * toSeam));
                        const bool mine = lx >= 0 && ly2 >= 0 && lx < seams.labels.cols
                                          && ly2 < seams.labels.rows
                                          && seams.labels.at<uchar>(ly2, lx) == i + 1;
                        wd[x] = mine ? 1.0f : kAside;
                    }
                }
            }
            /* Let the frame go after its last tile. */
            const bool last = --uses[std::size_t(i)] == 0;
            if (cv::countNonZero(valid) == 0) {
                if (last) resident.erase(i);
                continue;
            }
            covered |= valid;
            /* Extend the frame past its edge so its bands do not see a cliff there. */
            PushPull(logImg, valid, bands + 2);
            /* Its bands, weighted by its seam mask's blur at each scale. */
            cv::Mat g = logImg, w = weight;
            for (int k = 0; k <= bands; ++k) {
                cv::Mat lap, gNext, wNext;
                if (k < bands) {
                    Down(g, gNext);
                    cv::Mat up;
                    Up(gNext, up, g.size());
                    lap = g - up;
                    Down(w, wNext);
                }
                else lap = g;
                cv::Mat w3;
                cv::merge(std::vector<cv::Mat>{w, w, w}, w3);
                acc[std::size_t(k)] += lap.mul(w3);
                wsum[std::size_t(k)] += w;
                g = gNext;
                w = wNext;
            }
            if (last) resident.erase(i);
        }

        /* Collapse. */
        cv::Mat img;
        for (int k = bands; k >= 0; --k) {
            cv::Mat ws3, lvl;
            cv::Mat ws = cv::max(wsum[std::size_t(k)], 1e-12);
            cv::merge(std::vector<cv::Mat>{ws, ws, ws}, ws3);
            cv::divide(acc[std::size_t(k)], ws3, lvl);
            if (img.empty()) img = lvl;
            else {
                cv::Mat up;
                Up(img, up, lvl.size());
                img = up + lvl;
            }
        }
        /* Back from the log, the core of the tile. */
        const cv::Rect in(coreR.x - T.x, coreR.y - T.y, coreR.width, coreR.height);
        cv::Mat outRgb(coreR.size(), CV_32FC3);
        cv::Mat outMask = covered(in).clone();
        for (int y = 0; y < coreR.height; ++y) {
            const float *s = img.ptr<float>(in.y + y) + in.x * 3;
            float *d = outRgb.ptr<float>(y);
            const uchar *m = outMask.ptr<uchar>(y);
            for (int x = 0; x < coreR.width; ++x)
                for (int c = 0; c < 3; ++c)
                    d[x * 3 + c] = m[x] ? std::exp2(s[x * 3 + c]) : 0.0f;
        }
        put(coreR, outRgb, outMask);
        if (o.progress) o.progress(int(t) + 1, int(tiles.size()));
    }
    return true;
}

} // namespace PanoCompose
