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

/* b moved back by warp (reference -> frame), NaN outside. */
cv::Mat warpedBack(const cv::Mat &b, const cv::Mat &warp)
{
    cv::Mat out;
    cv::warpAffine(b, out, warp, b.size(), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP,
                   cv::BORDER_CONSTANT,
                   cv::Scalar(std::numeric_limits<float>::quiet_NaN()));
    return out;
}

/* The largest distance any corner of a w x h frame moves under warp. */
double cornerDistance(const cv::Matx23d &t, int w, int h)
{
    const double xs[2] = {0.0, double(w)}, ys[2] = {0.0, double(h)};
    double most = 0.0;
    for (double x : xs)
        for (double y : ys) {
            const double dx = t(0, 0) * x + t(0, 1) * y + t(0, 2) - x;
            const double dy = t(1, 0) * x + t(1, 1) * y + t(1, 2) - y;
            most = std::max(most, std::hypot(dx, dy));
        }
    return most;
}

/* warp (at a level scale times the full resolution) as a full-resolution transform: the
   turn is scale-free, the shift is not. */
cv::Matx23d fullRes(const cv::Mat &warp, double scale)
{
    cv::Matx23d t;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 3; ++j) t(i, j) = double(warp.at<float>(i, j));
    t(0, 2) /= scale;
    t(1, 2) /= scale;
    return t;
}

bool ecc(const cv::Mat &a, const cv::Mat &b, cv::Mat &warp, bool coarse, std::string &why)
{
    try {
        cv::findTransformECC(a, b, warp, cv::MOTION_EUCLIDEAN,
                             cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS,
                                              coarse ? 60 : 25, coarse ? 1e-4 : 1e-5),
                             cv::noArray(), coarse ? 5 : 3);
        return true;
    }
    catch (const cv::Exception &ex) {
        why = std::string("no fit (") + ex.what() + "); taken as unmoved";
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

    cv::Mat warp = cv::Mat::eye(2, 3, CV_32F);
    if (twoLevels) {
        const cv::Mat coarseA = shrink(fineA, kCoarse), coarseB = shrink(fineB, kCoarse);
        const double coarseScale = double(coarseA.cols) / w;
        const cv::Mat la = logOf(coarseA), lb = logOf(coarseB);
        if (!ecc(la, lb, warp, true, r.note)) return r;
        /* Still, by the coarse level: a small move that fits no better than none. */
        const double coarseMove = cornerDistance(fullRes(warp, coarseScale), w, h);
        if (coarseMove < kStillAtCoarse) {
            const double before = logResidual(la, lb);
            const double after = logResidual(la, warpedBack(lb, warp));
            if (after > HdrMerge::kBetter * before) {
                r.fitted = true;
                r.moved = coarseMove;
                r.note = "still at the coarse level (" + std::to_string(coarseMove) +
                         " px, no better fit); taken as unmoved";
                return r;
            }
        }
        warp.at<float>(0, 2) *= float(fineScale / coarseScale);
        warp.at<float>(1, 2) *= float(fineScale / coarseScale);
    }
    const cv::Mat la = logOf(fineA), lb = logOf(fineB);
    if (!ecc(la, lb, warp, !twoLevels, r.note)) return r;
    const cv::Matx23d t = fullRes(warp, fineScale);
    r.fitted = true;
    r.warp = t;
    r.moved = cornerDistance(t, w, h);
    if (r.moved <= HdrMerge::kMoved) return r;

    /* Believed only on structure every way, and when moved back it fits clearly better
       than as it stands -- both read at the fine level, where the noise has averaged. */
    std::vector<float> plane(fineA.begin<float>(), fineA.end<float>());
    const double cond = HdrMerge::condition(plane, fineA.cols, fineA.rows);
    const double before = logResidual(la, lb);
    const double after = logResidual(la, warpedBack(lb, warp));
    if (cond < HdrMerge::kMinCondition || after > HdrMerge::kBetter * before) {
        r.note = "a move of " + std::to_string(r.moved) + " px not believed (structure " +
                 std::to_string(cond) + ", residual " + std::to_string(after) +
                 " against " + std::to_string(before) + " unmoved); taken as unmoved";
        return r;
    }
    r.believed = true;
    return r;
}

void resample(std::vector<float> &rgb, std::vector<uint8_t> &mask, int w, int h,
              const cv::Matx23d &warp, const float clip[3])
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
        cv::warpAffine(src, dst, cv::Mat(warp), dst.size(),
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
