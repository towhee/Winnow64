#include "ImageMerge/mergealign.h"
#include "ImageMerge/hdrmerge.h"

#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace MergeAlign {

namespace {

/* The coarse level's long edge, and the fine one's: past ~2400 px a sub-pixel fit gains
   nothing a bracket's handheld drift needs, and the full-resolution planes of a 50 MP
   frame are 200 MB each. Two levels, 3x apart: ECC converges from the coarse fit. */
constexpr int kCoarse = 800;
constexpr int kFine = 2400;
/* A coarse fit under this many full-resolution px that does not fit clearly better than
   none is a still frame: the fine level is not run (most of a tripod bracket's time). */
constexpr double kStillAtCoarse = 0.5;

/* plane (w x h) area-shrunk to long edge `side`, or kept. */
cv::Mat shrink(const cv::Mat &plane, int side)
{
    const double s = double(side) / std::max(plane.cols, plane.rows);
    if (s >= 1.0) return plane.clone();
    cv::Mat out;
    cv::resize(plane, out, cv::Size(), s, s, cv::INTER_AREA);
    return out;
}

cv::Mat logOf(const cv::Mat &plane)
{
    cv::Mat out;
    cv::log(cv::max(plane, 1e-6f), out);      // natural log: a scale is moot to ECC
    return out;
}

/* The RMS difference of two log planes, their mean difference out (an exposure is an
   offset in the log), over the pixels both hold (finite): HdrMerge::residual's measure
   on planes already in the log. */
double logResidual(const cv::Mat &a, const cv::Mat &b)
{
    double s = 0, sq = 0;
    std::size_t n = 0;
    for (int y = 0; y < a.rows; ++y) {
        const float *pa = a.ptr<float>(y), *pb = b.ptr<float>(y);
        for (int x = 0; x < a.cols; ++x) {
            if (!(std::isfinite(pa[x]) && std::isfinite(pb[x]))) continue;
            const double d = double(pa[x]) - double(pb[x]);
            s += d;
            sq += d * d;
            ++n;
        }
    }
    if (n == 0) return std::numeric_limits<double>::infinity();
    const double mean = s / double(n);
    return std::sqrt(std::max(0.0, sq / double(n) - mean * mean));
}

/* b moved back by warp (reference -> frame, 2 x 3 or 3 x 3), NaN outside. */
cv::Mat warpedBack(const cv::Mat &b, const cv::Mat &warp)
{
    cv::Mat out;
    const cv::Scalar nan(std::numeric_limits<float>::quiet_NaN());
    if (warp.rows == 3)
        cv::warpPerspective(b, out, warp, b.size(), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP,
                            cv::BORDER_CONSTANT, nan);
    else
        cv::warpAffine(b, out, warp, b.size(), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP,
                       cv::BORDER_CONSTANT, nan);
    return out;
}

/* Where t (a homography) takes (x, y). */
cv::Point2d mapped(const cv::Matx33d &t, double x, double y)
{
    const double d = t(2, 0) * x + t(2, 1) * y + t(2, 2);
    return {(t(0, 0) * x + t(0, 1) * y + t(0, 2)) / d,
            (t(1, 0) * x + t(1, 1) * y + t(1, 2)) / d};
}

/* The largest distance any corner of a w x h frame moves under t. */
double cornerDistance(const cv::Matx33d &t, int w, int h)
{
    const double xs[2] = {0.0, double(w)}, ys[2] = {0.0, double(h)};
    double most = 0.0;
    for (double x : xs)
        for (double y : ys) {
            const cv::Point2d p = mapped(t, x, y);
            most = std::max(most, std::hypot(p.x - x, p.y - y));
        }
    return most;
}

/* The largest distance between where a and b take a corner of a w x h frame. */
double cornerGap(const cv::Matx33d &a, const cv::Matx33d &b, int w, int h)
{
    const double xs[2] = {0.0, double(w)}, ys[2] = {0.0, double(h)};
    double most = 0.0;
    for (double x : xs)
        for (double y : ys) {
            const cv::Point2d p = mapped(a, x, y), q = mapped(b, x, y);
            most = std::max(most, std::hypot(p.x - q.x, p.y - q.y));
        }
    return most;
}

/* A level's fit (2 x 3 or 3 x 3, at scale times the full resolution) as a full-resolution
   homography: S^-1 W S with S = diag(scale, scale, 1). */
cv::Matx33d fullRes(const cv::Mat &warp, double scale)
{
    cv::Matx33d t = cv::Matx33d::eye();
    for (int i = 0; i < warp.rows; ++i)
        for (int j = 0; j < 3; ++j) t(i, j) = double(warp.at<float>(i, j));
    const cv::Matx33d S(scale, 0, 0, 0, scale, 0, 0, 0, 1);
    const cv::Matx33d Si(1.0 / scale, 0, 0, 0, 1.0 / scale, 0, 0, 0, 1);
    return Si * t * S;
}

/* The full-resolution homography t as a 3 x 3 fit at scale times the full resolution. */
cv::Mat atLevel(const cv::Matx33d &t, double scale)
{
    const cv::Matx33d S(scale, 0, 0, 0, scale, 0, 0, 0, 1);
    const cv::Matx33d Si(1.0 / scale, 0, 0, 0, 1.0 / scale, 0, 0, 0, 1);
    const cv::Matx33d l = S * t * Si;
    cv::Mat out(3, 3, CV_32F);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.at<float>(i, j) = float(l(i, j) / l(2, 2));
    return out;
}

bool ecc(const cv::Mat &a, const cv::Mat &b, cv::Mat &warp, int motion, int iterations,
         double eps, int gauss, std::string &why)
{
    try {
        cv::findTransformECC(a, b, warp, motion,
                             cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS,
                                              iterations, eps),
                             cv::noArray(), gauss);
        return true;
    }
    catch (const cv::Exception &ex) {
        why = std::string("no fit (") + ex.what() + ")";
        return false;
    }
}

} // namespace

Result checkMoved(const float *reference, const float *frame, int w, int h, double e)
{
    Result r;
    const std::size_t n = std::size_t(w) * std::size_t(h);

    /* The held planes, shrunk to the fine level at once: the full-resolution planes are
       let go before the fit. */
    cv::Mat fineA, fineB;
    double fineScale = 1.0;
    {
        std::vector<float> a, b;
        HdrMerge::fitPlanes(reference, frame, n, e, a, b);
        const int side = std::min(kFine, std::max(w, h));
        fineA = shrink(cv::Mat(h, w, CV_32F, a.data()), side);
        fineB = shrink(cv::Mat(h, w, CV_32F, b.data()), side);
        fineScale = double(fineA.cols) / w;
    }
    const bool twoLevels = std::max(fineA.cols, fineA.rows) > kCoarse;
    const cv::Mat coarseA = twoLevels ? shrink(fineA, kCoarse) : fineA;
    const cv::Mat coarseB = twoLevels ? shrink(fineB, kCoarse) : fineB;
    const double coarseScale = double(coarseA.cols) / w;
    const cv::Mat ca = logOf(coarseA), cb = logOf(coarseB);

    /* 1. RIGID at the coarse level: shift and turn, what converges from a standing start
          over a handheld bracket's hundreds of pixels. */
    cv::Mat rigid = cv::Mat::eye(2, 3, CV_32F);
    std::string why;
    if (!ecc(ca, cb, rigid, cv::MOTION_EUCLIDEAN, 60, 1e-4, 5, why)) {
        r.note = why + "; taken as unmoved";
        return r;
    }
    const cv::Matx33d rigidFull = fullRes(rigid, coarseScale);
    /* Still, by the coarse level: a small move that fits no better than none. */
    {
        const double coarseMove = cornerDistance(rigidFull, w, h);
        if (coarseMove < kStillAtCoarse) {
            const double before = logResidual(ca, cb);
            const double after = logResidual(ca, warpedBack(cb, rigid));
            if (after > HdrMerge::kBetter * before) {
                r.fitted = true;
                r.moved = coarseMove;
                r.note = "still at the coarse level (" + std::to_string(coarseMove) +
                         " px, no better fit); taken as unmoved";
                return r;
            }
        }
    }

    /* 2. A HOMOGRAPHY from there, coarse then fine: a handheld camera also TILTS, and a
          tilt is a keystone (a scale that differs across the frame) no shift and turn
          can follow -- measured on a 1/100 s ISO bracket at 32 mm, 0.5-1.5% per frame,
          which a rigid fit left 50-100 px off at the corners (ghosted edges). A pure
          rotation of the camera is exactly a homography; what it cannot follow is
          parallax, which a bracket's few millimetres of travel barely makes. */
    cv::Matx33d best = rigidFull;
    std::string level = "rigid";
    {
        cv::Mat hc = atLevel(rigidFull, coarseScale);
        if (ecc(ca, cb, hc, cv::MOTION_HOMOGRAPHY, 60, 1e-5, 5, why)) {
            best = fullRes(hc, coarseScale);
            level = "homography (coarse)";
        }
    }
    const cv::Mat la = logOf(fineA), lb = logOf(fineB);
    if (twoLevels) {
        cv::Mat hf = atLevel(best, fineScale);
        if (ecc(la, lb, hf, cv::MOTION_HOMOGRAPHY, 30, 1e-6, 3, why)) {
            best = fullRes(hf, fineScale);
            level = "homography";
        }
    }
    /* A homography that strays far from the rigid fit is the fit running away on a
       scene with too little structure to pin its perspective (a wall, a sky): the rigid
       fit stands then. A real tilt moves a corner a few percent of the frame. */
    const double kMaxStray = 0.08 * std::hypot(double(w), double(h));
    if (cornerGap(best, rigidFull, w, h) > kMaxStray) {
        best = rigidFull;
        level = "rigid (the homography strayed)";
    }
    r.fitted = true;
    r.warp = best;
    r.moved = cornerDistance(best, w, h);
    if (r.moved <= HdrMerge::kMoved) return r;

    /* Believed only on structure every way, and when moved back it fits clearly better
       than as it stands -- both read at the fine level, where the noise has averaged. */
    std::vector<float> plane(fineA.begin<float>(), fineA.end<float>());
    const double cond = HdrMerge::condition(plane, fineA.cols, fineA.rows);
    const double before = logResidual(la, lb);
    const double after = logResidual(la, warpedBack(lb, atLevel(best, fineScale)));
    if (cond < HdrMerge::kMinCondition || after > HdrMerge::kBetter * before) {
        r.note = "a move of " + std::to_string(r.moved) + " px not believed (structure " +
                 std::to_string(cond) + ", residual " + std::to_string(after) +
                 " against " + std::to_string(before) + " unmoved); taken as unmoved";
        return r;
    }
    r.believed = true;
    r.note = level + ", residual " + std::to_string(after) + " against " +
             std::to_string(before) + " unmoved";
    return r;
}

void resample(std::vector<float> &rgb, std::vector<uint8_t> &mask, int w, int h,
              const cv::Matx33d &warp, const float clip[3])
{
    /* The source's range, to hold the kernel's ring to. */
    float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
    for (float v : rgb)
        if (std::isfinite(v)) { lo = std::min(lo, v); hi = std::max(hi, v); }

    std::vector<float> out(rgb.size());
    {
        const cv::Mat src(h, w, CV_32FC3, rgb.data());
        cv::Mat dst(h, w, CV_32FC3, out.data());
        const float nan = std::numeric_limits<float>::quiet_NaN();
        cv::warpPerspective(src, dst, cv::Mat(warp), dst.size(),
                            cv::INTER_LANCZOS4 | cv::WARP_INVERSE_MAP, cv::BORDER_CONSTANT,
                            cv::Scalar(nan, nan, nan));
    }
    std::vector<float>().swap(rgb);
    if (lo <= hi)
        cv::parallel_for_(cv::Range(0, h), [&](const cv::Range &r) {
            for (std::size_t i = std::size_t(r.start) * w * 3;
                 i < std::size_t(r.end) * w * 3; ++i)
                if (std::isfinite(out[i])) out[i] = std::clamp(out[i], lo, hi);
        });
    rgb = std::move(out);
    /* Lanczos-4 reaches four pixels; bilinear's one is already in the demosaic's
       growth. */
    mask = HdrMerge::clipMask(rgb.data(), w, h, clip, 3);
}

} // namespace MergeAlign
