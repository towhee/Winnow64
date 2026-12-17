#include "ImageMerge/panogeometry.h"

#include <opencv2/features2d.hpp>
#include <opencv2/flann.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <queue>
#include <random>

namespace PanoGeometry {

namespace {

/* exp of the rotation vector w (Rodrigues' formula). */
cv::Matx33d Exp(const cv::Vec3d &w)
{
    const double t = cv::norm(w);
    if (t < 1e-12) return cv::Matx33d::eye();
    const cv::Vec3d k = w / t;
    const cv::Matx33d K(0, -k[2], k[1], k[2], 0, -k[0], -k[1], k[0], 0);
    return cv::Matx33d::eye() + std::sin(t) * K + (1 - std::cos(t)) * (K * K);
}

/* The nearest rotation to M (its scale and sign thrown away). */
cv::Matx33d Orthonormal(const cv::Matx33d &M)
{
    cv::Matx33d A = M;
    if (cv::determinant(A) < 0) A = -A;
    cv::SVD svd(cv::Mat(A), cv::SVD::FULL_UV);
    cv::Mat R = svd.u * svd.vt;
    if (cv::determinant(R) < 0) {
        cv::Mat u = svd.u.clone();
        u.col(2) *= -1;
        R = u * svd.vt;
    }
    cv::Matx33d out;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out(i, j) = R.at<double>(i, j);
    return out;
}

/* Hartley's normalization of a point set: centroid to 0, mean distance sqrt 2. */
cv::Matx33d Normalizer(const std::vector<cv::Point2f> &p, const std::vector<int> &idx)
{
    double mx = 0, my = 0;
    for (int i : idx) { mx += p[std::size_t(i)].x; my += p[std::size_t(i)].y; }
    mx /= idx.size();
    my /= idx.size();
    double d = 0;
    for (int i : idx) d += std::hypot(p[std::size_t(i)].x - mx, p[std::size_t(i)].y - my);
    d /= idx.size();
    const double s = d > 1e-12 ? std::sqrt(2.0) / d : 1.0;
    return cv::Matx33d(s, 0, -s * mx, 0, s, -s * my, 0, 0, 1);
}

/* The homography b ~ H a through the points idx (4 or more), by the DLT. */
bool Dlt(const std::vector<cv::Point2f> &a, const std::vector<cv::Point2f> &b,
         const std::vector<int> &idx, cv::Matx33d &H)
{
    const cv::Matx33d Ta = Normalizer(a, idx), Tb = Normalizer(b, idx);
    cv::Mat A(int(idx.size()) * 2, 9, CV_64F, cv::Scalar(0));
    int r = 0;
    for (int i : idx) {
        const cv::Vec3d pa = Ta * cv::Vec3d(a[std::size_t(i)].x, a[std::size_t(i)].y, 1);
        const cv::Vec3d pb = Tb * cv::Vec3d(b[std::size_t(i)].x, b[std::size_t(i)].y, 1);
        const double x = pa[0], y = pa[1], u = pb[0], v = pb[1];
        double *r0 = A.ptr<double>(r++), *r1 = A.ptr<double>(r++);
        r0[3] = -x; r0[4] = -y; r0[5] = -1; r0[6] = v * x; r0[7] = v * y; r0[8] = v;
        r1[0] = x; r1[1] = y; r1[2] = 1; r1[6] = -u * x; r1[7] = -u * y; r1[8] = -u;
    }
    cv::Mat w, u, vt;
    cv::SVD::compute(A, w, u, vt, cv::SVD::FULL_UV);
    const double *h = vt.ptr<double>(8);
    const cv::Matx33d Hn(h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], h[8]);
    H = Tb.inv() * Hn * Ta;
    if (std::abs(H(2, 2)) < 1e-12) return false;
    H *= 1.0 / H(2, 2);
    return std::isfinite(H(0, 0)) && std::abs(cv::determinant(H)) > 1e-12;
}

double Transfer(const cv::Matx33d &H, const cv::Point2f &a, const cv::Point2f &b)
{
    const cv::Vec3d p = H * cv::Vec3d(a.x, a.y, 1);
    if (std::abs(p[2]) < 1e-12) return 1e9;
    return std::hypot(p[0] / p[2] - b.x, p[1] / p[2] - b.y);
}

/* The 8-bit image SIFT reads: log luminance, stretched between its 0.5 and 99.7th
   percentiles, so frames at different exposures look alike. */
cv::Mat AnalysisGray(const float *rgb, int w, int h)
{
    cv::Mat L(h, w, CV_32F);
    for (int y = 0; y < h; ++y) {
        const float *s = rgb + std::size_t(y) * w * 3;
        float *o = L.ptr<float>(y);
        for (int x = 0; x < w; ++x) {
            const float Y = 0.3f * s[x * 3] + 0.5f * s[x * 3 + 1] + 0.2f * s[x * 3 + 2];
            o[x] = std::log2(std::max(Y, 1e-6f));
        }
    }
    std::vector<float> v;
    v.reserve(std::size_t(w) * h / 7 + 1);
    for (int y = 0; y < h; y += 3)
        for (int x = y % 7; x < w; x += 7) v.push_back(L.at<float>(y, x));
    float lo = 0, hi = 1;
    if (!v.empty()) {
        std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() * 0.005), v.end());
        lo = v[std::size_t(v.size() * 0.005)];
        std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() * 0.997), v.end());
        hi = v[std::size_t(v.size() * 0.997)];
    }
    if (hi - lo < 1e-3f) hi = lo + 1e-3f;
    cv::Mat g;
    L.convertTo(g, CV_8U, 255.0 / (hi - lo), -255.0 * lo / (hi - lo));
    return g;
}

/* The best-responding n features of f (all when it has fewer). */
Features Strongest(const Features &f, int n)
{
    if (int(f.pts.size()) <= n) return f;
    std::vector<int> idx(f.pts.size());
    std::iota(idx.begin(), idx.end(), 0);
    std::partial_sort(idx.begin(), idx.begin() + n, idx.end(), [&f](int a, int b) {
        return f.response[std::size_t(a)] > f.response[std::size_t(b)];
    });
    Features s;
    s.desc.create(n, f.desc.cols, f.desc.type());
    for (int i = 0; i < n; ++i) {
        const int k = idx[std::size_t(i)];
        s.pts.push_back(f.pts[std::size_t(k)]);
        s.response.push_back(f.response[std::size_t(k)]);
        f.desc.row(k).copyTo(s.desc.row(i));
    }
    return s;
}

/* Ratio-tested nearest neighbors of q's rows in index (k = 2). */
std::vector<int> RatioMatches(cv::DescriptorMatcher &m, const cv::Mat &q, double ratio)
{
    std::vector<std::vector<cv::DMatch>> knn;
    m.knnMatch(q, knn, 2);
    std::vector<int> best(std::size_t(q.rows), -1);
    for (const auto &k : knn) {
        if (k.size() < 2) continue;
        if (k[0].distance < ratio * k[1].distance) best[std::size_t(k[0].queryIdx)] = k[0].trainIdx;
    }
    return best;
}

std::vector<std::pair<int, int>> Mutual(cv::DescriptorMatcher &ma, cv::DescriptorMatcher &mb,
                                        const cv::Mat &da, const cv::Mat &db, double ratio)
{
    /* ma is trained on A, mb on B. */
    const std::vector<int> ab = RatioMatches(mb, da, ratio);
    const std::vector<int> ba = RatioMatches(ma, db, ratio);
    std::vector<std::pair<int, int>> out;
    for (std::size_t i = 0; i < ab.size(); ++i) {
        const int j = ab[i];
        if (j >= 0 && ba[std::size_t(j)] == int(i)) out.push_back({int(i), j});
    }
    return out;
}

} // namespace

Features Detect(const float *rgb, int aw, int ah, double toFull, int maxFeatures)
{
    Features f;
    if (!rgb || aw < 16 || ah < 16) return f;
    const cv::Mat g = AnalysisGray(rgb, aw, ah);
    /* Precise upscale: the default doubles the image with a resize that puts every
       keypoint a quarter pixel down and right of where it is -- the same in every frame,
       so it reads as an off-center lens and tilts every turn between frames (measured
       on the synthetic row in tst_panorama: 0.065 degrees over 60). */
    cv::Ptr<cv::SIFT> sift = cv::SIFT::create(maxFeatures, 3, 0.02, 10.0, 1.6, true);
    std::vector<cv::KeyPoint> kp;
    sift->detectAndCompute(g, cv::noArray(), kp, f.desc);
    f.pts.reserve(kp.size());
    f.response.reserve(kp.size());
    for (const cv::KeyPoint &k : kp) {
        f.pts.push_back(cv::Point2f(float((k.pt.x + 0.5) * toFull - 0.5),
                                    float((k.pt.y + 0.5) * toFull - 0.5)));
        f.response.push_back(k.response);
    }
    if (f.desc.type() != CV_32F) f.desc.convertTo(f.desc, CV_32F);
    return f;
}

std::vector<std::pair<int, int>> Match(const Features &A, const Features &B, double ratio)
{
    if (A.desc.rows < 2 || B.desc.rows < 2) return {};
    cv::BFMatcher ma(cv::NORM_L2), mb(cv::NORM_L2);
    ma.add(A.desc);
    mb.add(B.desc);
    return Mutual(ma, mb, A.desc, B.desc, ratio);
}

bool FitHomography(const std::vector<cv::Point2f> &a, const std::vector<cv::Point2f> &b,
                   double threshold, cv::Matx33d &H, std::vector<int> &inliers,
                   unsigned seed)
{
    inliers.clear();
    const int n = int(a.size());
    if (n < 8 || b.size() != a.size()) return false;
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> pick(0, n - 1);
    std::vector<int> best;
    int iterations = 2000;
    for (int it = 0; it < iterations; ++it) {
        std::vector<int> s;
        while (int(s.size()) < 4) {
            const int k = pick(rng);
            if (std::find(s.begin(), s.end(), k) == s.end()) s.push_back(k);
        }
        cv::Matx33d h;
        if (!Dlt(a, b, s, h)) continue;
        std::vector<int> in;
        for (int i = 0; i < n; ++i)
            if (Transfer(h, a[std::size_t(i)], b[std::size_t(i)]) < threshold) in.push_back(i);
        if (in.size() > best.size()) {
            best = std::move(in);
            const double w = double(best.size()) / n;
            const double p4 = std::max(1e-9, std::pow(w, 4.0));
            const double need = std::log(1 - 0.995) / std::log(std::max(1e-12, 1 - p4));
            iterations = std::min(iterations, std::max(50, int(std::ceil(need))));
        }
    }
    if (best.size() < 8) return false;
    /* Refit on the inliers, then take the inliers of the refit, twice. */
    for (int round = 0; round < 2; ++round) {
        cv::Matx33d h;
        if (!Dlt(a, b, best, h)) break;
        std::vector<int> in;
        for (int i = 0; i < n; ++i)
            if (Transfer(h, a[std::size_t(i)], b[std::size_t(i)]) < threshold) in.push_back(i);
        if (in.size() < best.size()) break;
        H = h;
        best = std::move(in);
    }
    if (best.size() < 8) return false;
    if (!Dlt(a, b, best, H)) return false;
    inliers = std::move(best);
    return true;
}

double FocalFromHomography(const cv::Matx33d &Hin)
{
    /* For a turned camera H = K1 R K0^-1 with K = diag(f, f, 1). The columns of
       K1^-1 H K0 are square and of one length, which gives f1; its rows give f0. Of each
       pair of estimates the one with the larger denominator is the better conditioned. */
    const cv::Matx33d H = Hin * (1.0 / std::cbrt(cv::determinant(Hin)));
    const double h00 = H(0, 0), h01 = H(0, 1), h02 = H(0, 2);
    const double h10 = H(1, 0), h11 = H(1, 1), h12 = H(1, 2);
    const double h20 = H(2, 0), h21 = H(2, 1);
    auto pick = [](double n1, double d1, double n2, double d2) {
        const double a = std::abs(d1) > 1e-15 ? n1 / d1 : -1;
        const double b = std::abs(d2) > 1e-15 ? n2 / d2 : -1;
        if (a > 0 && b > 0) return std::abs(d1) > std::abs(d2) ? a : b;
        return a > 0 ? a : b > 0 ? b : -1.0;
    };
    const double f1sq = pick(-(h00 * h01 + h10 * h11), h20 * h21,
                             h00 * h00 + h10 * h10 - h01 * h01 - h11 * h11,
                             h21 * h21 - h20 * h20);
    const double f0sq = pick(-(h02 * h12), h00 * h10 + h01 * h11,
                             h12 * h12 - h02 * h02,
                             h00 * h00 + h01 * h01 - h10 * h10 - h11 * h11);
    if (f0sq > 0 && f1sq > 0) return std::sqrt(std::sqrt(f0sq * f1sq));
    if (f0sq > 0) return std::sqrt(f0sq);
    if (f1sq > 0) return std::sqrt(f1sq);
    return 0.0;
}

double BundleAdjust(std::vector<Pano::Camera> &cams, const std::vector<Pair> &pairs,
                    int fixed, bool fitK1, bool sharedFocal,
                    const std::function<bool()> &aborted)
{
    const int N = int(cams.size());
    if (N < 2 || pairs.empty()) return 0.0;
    /* Parameters: a rotation (3) per frame but the fixed one, the focal (one, or one a
       frame), k1 (one). */
    std::vector<int> rotAt(static_cast<std::size_t>(N), -1);
    int P = 0;
    for (int i = 0; i < N; ++i) if (i != fixed) { rotAt[std::size_t(i)] = P; P += 3; }
    std::vector<int> focalAt(static_cast<std::size_t>(N));
    if (sharedFocal) { for (int i = 0; i < N; ++i) focalAt[std::size_t(i)] = P; ++P; }
    else for (int i = 0; i < N; ++i) focalAt[std::size_t(i)] = P++;
    const int k1At = fitK1 ? P++ : -1;

    double fRef = 0;
    for (const Pano::Camera &c : cams) fRef += c.f;
    fRef /= N;
    /* Huber's knee: two pixels at the focal. */
    const double delta = 2.0;

    struct Block { int pair, i; };
    std::vector<Block> blocks;
    for (int p = 0; p < int(pairs.size()); ++p)
        for (int i = 0; i < int(pairs[std::size_t(p)].pa.size()); ++i) blocks.push_back({p, i});
    const int M = int(blocks.size());

    auto residual = [&pairs, fRef](const std::vector<Pano::Camera> &c, const Block &bk) {
        const Pair &pr = pairs[std::size_t(bk.pair)];
        const Pano::Camera &A = c[std::size_t(pr.a)], &B = c[std::size_t(pr.b)];
        const cv::Point2f &pa = pr.pa[std::size_t(bk.i)], &pb = pr.pb[std::size_t(bk.i)];
        const cv::Vec3d ra = A.toRay(pa.x + A.cx(), pa.y + A.cy());
        const cv::Vec3d rb = B.toRay(pb.x + B.cx(), pb.y + B.cy());
        return cv::Vec3d((ra - rb) * fRef);
    };
    auto cost = [&](const std::vector<Pano::Camera> &c) {
        double s = 0;
        for (const Block &bk : blocks) {
            const double e = cv::norm(residual(c, bk));
            s += e <= delta ? e * e : 2 * delta * e - delta * delta;
        }
        return s;
    };
    /* params -> cameras, from the cameras at the start of the iteration. */
    auto applied = [&](const std::vector<Pano::Camera> &c0, const cv::Mat &x) {
        std::vector<Pano::Camera> c = c0;
        const double *v = x.ptr<double>();
        for (int i = 0; i < N; ++i) {
            const int r = rotAt[std::size_t(i)];
            if (r >= 0) c[std::size_t(i)].R = Exp(cv::Vec3d(v[r], v[r + 1], v[r + 2]))
                                              * c[std::size_t(i)].R;
            c[std::size_t(i)].f += v[focalAt[std::size_t(i)]];
            if (k1At >= 0) c[std::size_t(i)].k1 += v[k1At];
        }
        return c;
    };

    double lambda = 1e-3;
    double current = cost(cams);
    for (int iter = 0; iter < 60; ++iter) {
        if (aborted && aborted()) break;
        cv::Mat JtJ(P, P, CV_64F, cv::Scalar(0)), Jtr(P, 1, CV_64F, cv::Scalar(0));
        /* Each block touches two frames' rotations, their focal(s) and k1: its Jacobian
           by central differences on those few parameters. */
        for (int m = 0; m < M; ++m) {
            const Block &bk = blocks[std::size_t(m)];
            const Pair &pr = pairs[std::size_t(bk.pair)];
            std::vector<int> idx;
            for (int f : {pr.a, pr.b}) {
                const int r = rotAt[std::size_t(f)];
                if (r >= 0) for (int k = 0; k < 3; ++k) idx.push_back(r + k);
            }
            idx.push_back(focalAt[std::size_t(pr.a)]);
            if (focalAt[std::size_t(pr.b)] != focalAt[std::size_t(pr.a)])
                idx.push_back(focalAt[std::size_t(pr.b)]);
            if (k1At >= 0) idx.push_back(k1At);
            const cv::Vec3d r0 = residual(cams, bk);
            const double e = cv::norm(r0);
            const double w = e <= delta ? 1.0 : delta / e;      // IRLS weight
            std::vector<cv::Vec3d> J(idx.size());
            for (std::size_t q = 0; q < idx.size(); ++q) {
                const int p = idx[q];
                const bool isF = p == focalAt[std::size_t(pr.a)]
                                 || p == focalAt[std::size_t(pr.b)];
                const double h = isF ? 1e-4 * fRef : 1e-6;
                std::vector<Pano::Camera> cp = {cams[std::size_t(pr.a)], cams[std::size_t(pr.b)]};
                std::vector<Pano::Camera> cm = cp;
                auto nudge = [&](std::vector<Pano::Camera> &c, double s) {
                    for (int side = 0; side < 2; ++side) {
                        const int f = side == 0 ? pr.a : pr.b;
                        const int r = rotAt[std::size_t(f)];
                        if (r >= 0 && p >= r && p < r + 3) {
                            cv::Vec3d wv(0, 0, 0);
                            wv[p - r] = s;
                            c[std::size_t(side)].R = Exp(wv) * c[std::size_t(side)].R;
                        }
                        if (p == focalAt[std::size_t(f)]) c[std::size_t(side)].f += s;
                        if (p == k1At) c[std::size_t(side)].k1 += s;
                    }
                };
                nudge(cp, h);
                nudge(cm, -h);
                const Pair local{0, 1, {pr.pa[std::size_t(bk.i)]}, {pr.pb[std::size_t(bk.i)]}};
                auto res2 = [&](const std::vector<Pano::Camera> &c) {
                    const cv::Vec3d ra = c[0].toRay(local.pa[0].x + c[0].cx(),
                                                    local.pa[0].y + c[0].cy());
                    const cv::Vec3d rb = c[1].toRay(local.pb[0].x + c[1].cx(),
                                                    local.pb[0].y + c[1].cy());
                    return cv::Vec3d((ra - rb) * fRef);
                };
                J[q] = (res2(cp) - res2(cm)) * (1.0 / (2 * h));
            }
            for (std::size_t q = 0; q < idx.size(); ++q) {
                Jtr.at<double>(idx[q]) += w * J[q].dot(r0);
                for (std::size_t s = 0; s < idx.size(); ++s)
                    JtJ.at<double>(idx[q], idx[s]) += w * J[q].dot(J[s]);
            }
        }
        bool improved = false;
        for (int tries = 0; tries < 8 && !improved; ++tries) {
            cv::Mat A = JtJ.clone();
            for (int i = 0; i < P; ++i)
                A.at<double>(i, i) += lambda * std::max(JtJ.at<double>(i, i), 1e-9);
            cv::Mat dx;
            if (!cv::solve(A, -Jtr, dx, cv::DECOMP_CHOLESKY)
                && !cv::solve(A, -Jtr, dx, cv::DECOMP_SVD)) { lambda *= 10; continue; }
            std::vector<Pano::Camera> trial = applied(cams, dx);
            const double c = cost(trial);
            if (c < current) {
                const double gain = (current - c) / std::max(current, 1e-30);
                cams = std::move(trial);
                current = c;
                lambda = std::max(1e-9, lambda / 10);
                improved = true;
                if (gain < 1e-7) iter = 1000;           // converged
            }
            else lambda *= 10;
        }
        if (!improved) break;
    }
    /* The RMS error in pixels. */
    double s = 0;
    for (const Block &bk : blocks) s += cv::norm(residual(cams, bk), cv::NORM_L2SQR);
    return M > 0 ? std::sqrt(s / M) : 0.0;
}

void Straighten(std::vector<Pano::Camera> &cams)
{
    if (cams.empty()) return;
    /* The camera axes in world coordinates are the rows of R. */
    cv::Matx33d C = cv::Matx33d::zeros();
    cv::Vec3d ySum(0, 0, 0), zSum(0, 0, 0), xSum(0, 0, 0);
    for (const Pano::Camera &c : cams) {
        const cv::Vec3d x(c.R(0, 0), c.R(0, 1), c.R(0, 2));
        const cv::Vec3d y(c.R(1, 0), c.R(1, 1), c.R(1, 2));
        const cv::Vec3d z(c.R(2, 0), c.R(2, 1), c.R(2, 2));
        C += x * x.t();
        xSum += x;
        ySum += y;
        zSum += z;
    }
    cv::Mat evals, evecs;
    cv::eigen(cv::Mat(C), evals, evecs);               // descending
    cv::Vec3d down;
    const double l0 = evals.at<double>(0), l1 = evals.at<double>(1);
    if (cams.size() >= 2 && l1 > 0.02 * l0) {
        /* The x axes span a plane: the vertical is square to it. */
        down = cv::Vec3d(evecs.at<double>(2, 0), evecs.at<double>(2, 1),
                         evecs.at<double>(2, 2));
    }
    else {
        /* Every x axis alike (one frame, a narrow or a vertical row): the frames' own
           down, square to their x. */
        const cv::Vec3d xm = cv::normalize(xSum);
        down = ySum - ySum.dot(xm) * xm;
    }
    if (cv::norm(down) < 1e-9) return;
    down = cv::normalize(down);
    if (down.dot(ySum) < 0) down = -down;
    cv::Vec3d fwd = zSum - zSum.dot(down) * down;
    if (cv::norm(fwd) < 1e-6 * cams.size()) {
        const cv::Vec3d z0(cams[0].R(2, 0), cams[0].R(2, 1), cams[0].R(2, 2));
        fwd = z0 - z0.dot(down) * down;
    }
    if (cv::norm(fwd) < 1e-9) return;
    fwd = cv::normalize(fwd);
    const cv::Vec3d right = down.cross(fwd);
    const cv::Matx33d W(right[0], right[1], right[2], down[0], down[1], down[2],
                        fwd[0], fwd[1], fwd[2]);
    for (Pano::Camera &c : cams) c.R = c.R * W.t();

    /* The heading: the middle of the covered arc forward, its widest gap behind. */
    std::vector<std::pair<double, double>> arcs;
    for (const Pano::Camera &c : cams) {
        const cv::Vec3d mid = c.toRay(c.cx(), c.cy());
        const double h0 = std::atan2(mid[0], mid[2]);
        double lo = 0, hi = 0;
        for (const cv::Vec3d &d : Pano::BorderRays(c, 16)) {
            double du = std::atan2(d[0], d[2]) - h0;
            while (du > M_PI) du -= 2 * M_PI;
            while (du < -M_PI) du += 2 * M_PI;
            lo = std::min(lo, du);
            hi = std::max(hi, du);
        }
        double s = h0 + lo, e = h0 + hi;
        while (s < -M_PI) { s += 2 * M_PI; e += 2 * M_PI; }
        while (s >= M_PI) { s -= 2 * M_PI; e -= 2 * M_PI; }
        arcs.push_back({s, e});
    }
    std::sort(arcs.begin(), arcs.end());
    double gap = -1, gapMid = 0, reach = arcs.front().second;
    for (std::size_t i = 1; i < arcs.size(); ++i) {
        if (arcs[i].first - reach > gap) {
            gap = arcs[i].first - reach;
            gapMid = (arcs[i].first + reach) / 2;
        }
        reach = std::max(reach, arcs[i].second);
    }
    const double wrapGap = arcs.front().first + 2 * M_PI - reach;
    if (wrapGap > gap) { gap = wrapGap; gapMid = (arcs.front().first + 2 * M_PI + reach) / 2; }
    if (gap <= 0) return;                               // all the way round: leave it
    const double hc = gapMid + M_PI;                    // the covered middle
    const double ch = std::cos(hc), sh = std::sin(hc);
    const cv::Matx33d Ry(ch, 0, sh, 0, 1, 0, -sh, 0, ch);  // heading hc -> forward
    for (Pano::Camera &c : cams) c.R = c.R * Ry;
}

Result Solve(const std::vector<FrameInfo> &frames, const std::vector<Features> &features,
             const std::function<bool()> &aborted,
             const std::function<void(int, int, const std::string &)> &progress)
{
    Result r;
    const int N = int(frames.size());
    auto stop = [&aborted]() { return aborted && aborted(); };
    if (N < 2 || int(features.size()) != N) {
        r.error = "a panorama needs two frames or more";
        return r;
    }
    char buf[256];

    /* Features about each frame's center. */
    std::vector<Features> F(features);
    for (int i = 0; i < N; ++i) {
        const double cx = (frames[std::size_t(i)].width - 1) / 2.0;
        const double cy = (frames[std::size_t(i)].height - 1) / 2.0;
        for (cv::Point2f &p : F[std::size_t(i)].pts) {
            p.x = float(p.x - cx);
            p.y = float(p.y - cy);
        }
    }

    /* 2. Candidates from the strongest features of every pair. */
    std::vector<Features> strong(static_cast<std::size_t>(N));
    std::vector<std::unique_ptr<cv::BFMatcher>> strongIndex(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i) {
        strong[std::size_t(i)] = Strongest(F[std::size_t(i)], kPreFeatures);
        strongIndex[std::size_t(i)] = std::make_unique<cv::BFMatcher>(cv::NORM_L2);
        if (strong[std::size_t(i)].desc.rows >= 2)
            strongIndex[std::size_t(i)]->add(strong[std::size_t(i)].desc);
    }
    std::vector<std::vector<int>> score(static_cast<std::size_t>(N), std::vector<int>(std::size_t(N), 0));
    for (int i = 0; i < N; ++i)
        for (int j = i + 1; j < N; ++j) {
            if (stop()) { r.error = "stopped"; return r; }
            if (strong[std::size_t(i)].desc.rows < 2 || strong[std::size_t(j)].desc.rows < 2)
                continue;
            const int n = int(Mutual(*strongIndex[std::size_t(i)], *strongIndex[std::size_t(j)],
                                     strong[std::size_t(i)].desc, strong[std::size_t(j)].desc,
                                     kRatio).size());
            score[std::size_t(i)][std::size_t(j)] = score[std::size_t(j)][std::size_t(i)] = n;
        }
    std::vector<std::pair<int, int>> candidates;
    for (int i = 0; i < N; ++i) {
        std::vector<int> o;
        for (int j = 0; j < N; ++j)
            if (j != i && score[std::size_t(i)][std::size_t(j)] >= 6) o.push_back(j);
        std::sort(o.begin(), o.end(), [&](int a, int b) {
            return score[std::size_t(i)][std::size_t(a)] > score[std::size_t(i)][std::size_t(b)];
        });
        for (int k = 0; k < std::min<int>(kCandidates, int(o.size())); ++k) {
            const int j = o[std::size_t(k)];
            const std::pair<int, int> pr(std::min(i, j), std::max(i, j));
            if (std::find(candidates.begin(), candidates.end(), pr) == candidates.end())
                candidates.push_back(pr);
        }
    }

    /* 3. The candidates in full: FLANN, ratio both ways, RANSAC homography. */
    std::vector<std::unique_ptr<cv::FlannBasedMatcher>> index(static_cast<std::size_t>(N));
    auto indexOf = [&](int i) -> cv::FlannBasedMatcher & {
        auto &m = index[std::size_t(i)];
        if (!m) {
            m = std::make_unique<cv::FlannBasedMatcher>(
                cv::makePtr<cv::flann::KDTreeIndexParams>(4),
                cv::makePtr<cv::flann::SearchParams>(48));
            m->add(F[std::size_t(i)].desc);
            m->train();
        }
        return *m;
    };
    std::vector<Pair> pairs;
    int done = 0;
    for (const auto &[i, j] : candidates) {
        if (stop()) { r.error = "stopped"; return r; }
        if (progress) progress(done, int(candidates.size()), "Matching");
        ++done;
        const Features &A = F[std::size_t(i)], &B = F[std::size_t(j)];
        if (A.desc.rows < 8 || B.desc.rows < 8) continue;
        const std::vector<std::pair<int, int>> m =
            Mutual(indexOf(i), indexOf(j), A.desc, B.desc, kRatio);
        if (m.size() < 12) continue;
        std::vector<cv::Point2f> pa, pb;
        for (const auto &[a, b] : m) {
            pa.push_back(A.pts[std::size_t(a)]);
            pb.push_back(B.pts[std::size_t(b)]);
        }
        const double tol = 3.0 * std::max(frames[std::size_t(i)].toFull,
                                          frames[std::size_t(j)].toFull);
        cv::Matx33d H;
        std::vector<int> in;
        if (!FitHomography(pa, pb, tol, H, in, unsigned(i * 131 + j))) continue;
        const bool accepted = double(in.size()) > 8.0 + 0.3 * double(m.size())
                              && in.size() >= 16;
        std::snprintf(buf, sizeof buf, "pair %d-%d: %zu matches, %zu inliers%s", i, j,
                      m.size(), in.size(), accepted ? "" : " (refused)");
        r.notes.push_back(buf);
        if (!accepted) continue;
        Pair p;
        p.a = i;
        p.b = j;
        p.H = H;
        p.matches = int(m.size());
        for (int k : in) {
            p.pa.push_back(pa[std::size_t(k)]);
            p.pb.push_back(pb[std::size_t(k)]);
        }
        pairs.push_back(std::move(p));
    }

    /* The largest connected set of frames. */
    std::vector<int> comp(static_cast<std::size_t>(N), -1);
    int comps = 0;
    for (int s = 0; s < N; ++s) {
        if (comp[std::size_t(s)] >= 0) continue;
        std::queue<int> q;
        q.push(s);
        comp[std::size_t(s)] = comps;
        while (!q.empty()) {
            const int u = q.front();
            q.pop();
            for (const Pair &p : pairs) {
                const int v = p.a == u ? p.b : p.b == u ? p.a : -1;
                if (v >= 0 && comp[std::size_t(v)] < 0) {
                    comp[std::size_t(v)] = comps;
                    q.push(v);
                }
            }
        }
        ++comps;
    }
    std::vector<int> size(static_cast<std::size_t>(comps), 0);
    for (int c : comp) ++size[std::size_t(c)];
    const int big = int(std::max_element(size.begin(), size.end()) - size.begin());
    for (int i = 0; i < N; ++i)
        (comp[std::size_t(i)] == big ? r.used : r.dropped).push_back(i);
    if (r.used.size() < 2) {
        r.error = "the frames have too little in common to be joined: no two of them "
                  "overlap enough";
        return r;
    }
    /* The model's own numbering: used frames only. */
    std::vector<int> local(static_cast<std::size_t>(N), -1);
    for (int k = 0; k < int(r.used.size()); ++k) local[std::size_t(r.used[std::size_t(k)])] = k;
    std::vector<Pair> P;
    for (const Pair &p : pairs)
        if (local[std::size_t(p.a)] >= 0 && local[std::size_t(p.b)] >= 0) {
            Pair q = p;
            q.a = local[std::size_t(p.a)];
            q.b = local[std::size_t(p.b)];
            P.push_back(std::move(q));
        }
    r.pairs = int(P.size());
    const int U = int(r.used.size());

    /* 4. Focal. */
    bool exif = true;
    bool sameFocal = true;
    for (int k = 0; k < U; ++k) {
        const FrameInfo &fi = frames[std::size_t(r.used[std::size_t(k)])];
        if (fi.focal <= 0) exif = false;
        else if (std::abs(fi.focal - frames[std::size_t(r.used[0])].focal)
                 > 0.01 * fi.focal) sameFocal = false;
    }
    std::vector<double> focal(static_cast<std::size_t>(U), 0.0);
    if (exif) {
        for (int k = 0; k < U; ++k)
            focal[std::size_t(k)] = frames[std::size_t(r.used[std::size_t(k)])].focal;
        r.focalFromExif = true;
    }
    else {
        sameFocal = true;
        std::vector<double> est;
        for (const Pair &p : P) {
            const double f = FocalFromHomography(p.H);
            if (f > 0 && std::isfinite(f)) est.push_back(f);
        }
        double f = 0;
        if (!est.empty()) {
            std::nth_element(est.begin(), est.begin() + std::ptrdiff_t(est.size() / 2), est.end());
            f = est[est.size() / 2];
        }
        const FrameInfo &f0 = frames[std::size_t(r.used[0])];
        const double longEdge = std::max(f0.width, f0.height);
        if (!(f > 0.2 * longEdge && f < 20 * longEdge)) {
            f = 1.2 * longEdge;
            r.notes.push_back("no focal length in the EXIF or the homographies: a normal "
                              "lens assumed");
        }
        else {
            std::snprintf(buf, sizeof buf, "focal %.0f px from %zu homographies", f, est.size());
            r.notes.push_back(buf);
        }
        std::fill(focal.begin(), focal.end(), f);
    }

    /* 5. Rotations along the maximum spanning tree, from the best-joined frame. */
    std::vector<int> weight(static_cast<std::size_t>(U), 0);
    for (const Pair &p : P) {
        weight[std::size_t(p.a)] += int(p.pa.size());
        weight[std::size_t(p.b)] += int(p.pa.size());
    }
    const int root = int(std::max_element(weight.begin(), weight.end()) - weight.begin());
    std::vector<Pano::Camera> cams(static_cast<std::size_t>(U));
    for (int k = 0; k < U; ++k) {
        const FrameInfo &fi = frames[std::size_t(r.used[std::size_t(k)])];
        cams[std::size_t(k)].width = fi.width;
        cams[std::size_t(k)].height = fi.height;
        cams[std::size_t(k)].f = focal[std::size_t(k)];
    }
    std::vector<bool> placed(static_cast<std::size_t>(U), false);
    placed[std::size_t(root)] = true;
    for (int added = 1; added < U; ++added) {
        /* Prim: the heaviest pair joining a placed frame to an unplaced one. */
        const Pair *best = nullptr;
        for (const Pair &p : P)
            if (placed[std::size_t(p.a)] != placed[std::size_t(p.b)]
                && (!best || p.pa.size() > best->pa.size())) best = &p;
        if (!best) break;
        const bool fromA = placed[std::size_t(best->a)];
        const int from = fromA ? best->a : best->b, to = fromA ? best->b : best->a;
        const cv::Matx33d H = fromA ? best->H : best->H.inv();     // to ~ H from
        const double ff = cams[std::size_t(from)].f, ft = cams[std::size_t(to)].f;
        const cv::Matx33d Kf(ff, 0, 0, 0, ff, 0, 0, 0, 1);
        const cv::Matx33d KtInv(1 / ft, 0, 0, 0, 1 / ft, 0, 0, 0, 1);
        const cv::Matx33d Rrel = Orthonormal(KtInv * H * Kf);     // R_to R_from^T
        cams[std::size_t(to)].R = Rrel * cams[std::size_t(from)].R;
        placed[std::size_t(to)] = true;
    }

    /* 6. Bundle adjustment, rotations first with the focal held when it came from
       EXIF, then everything. Points subsampled to at most 300 a pair. */
    std::vector<Pair> sub = P;
    for (Pair &p : sub) {
        if (p.pa.size() <= 300) continue;
        std::vector<cv::Point2f> a, b;
        const double step = double(p.pa.size()) / 300;
        for (int k = 0; k < 300; ++k) {
            const std::size_t i = std::size_t(k * step);
            a.push_back(p.pa[i]);
            b.push_back(p.pb[i]);
        }
        p.pa.swap(a);
        p.pb.swap(b);
    }
    if (progress) progress(0, 1, "Aligning");
    bool fitK1 = false;
    for (int k = 0; k < U; ++k)
        if (frames[std::size_t(r.used[std::size_t(k)])].fitK1) fitK1 = true;
    r.rmsPx = BundleAdjust(cams, sub, root, false, sameFocal, aborted);
    r.rmsPx = BundleAdjust(cams, sub, root, fitK1, sameFocal, aborted);
    if (stop()) { r.error = "stopped"; return r; }
    std::snprintf(buf, sizeof buf, "bundle adjustment: %d frames, %d pairs, focal %.0f px, "
                  "k1 %.4f, rms %.2f px", U, r.pairs, cams[0].f, cams[0].k1, r.rmsPx);
    r.notes.push_back(buf);
    for (const Pano::Camera &c : cams)
        if (!(c.f > 0) || !std::isfinite(c.f)) {
            r.error = "the frames could not be aligned (the fit did not converge)";
            return r;
        }

    /* 7. Straighten. */
    Straighten(cams);
    r.fov = Pano::MeasureFov(cams);
    r.cams.assign(std::size_t(N), Pano::Camera());
    for (int k = 0; k < U; ++k) r.cams[std::size_t(r.used[std::size_t(k)])] = cams[std::size_t(k)];
    for (int i : r.dropped) {
        r.cams[std::size_t(i)].width = frames[std::size_t(i)].width;
        r.cams[std::size_t(i)].height = frames[std::size_t(i)].height;
    }
    r.ok = true;
    return r;
}

} // namespace PanoGeometry
