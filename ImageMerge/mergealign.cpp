#include "ImageMerge/mergealign.h"
#include "ImageMerge/hdrmerge.h"

#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace MergeAlign {

namespace {

/* The coarsest level's long edge, and the finest the fit is refined at: past ~2400 px a
   sub-pixel fit gains nothing a bracket's handheld drift needs, and each level costs
   about four times the one before. */
constexpr int kCoarse = 800;
constexpr int kFine = 2400;

/* log2 of plane (w x h), area-shrunk to long edge `side` (or kept). */
cv::Mat logLevel(const std::vector<float> &plane, int w, int h, int side, double &scale)
{
    const cv::Mat src(h, w, CV_32F, const_cast<float *>(plane.data()));
    cv::Mat out;
    scale = std::min(1.0, double(side) / std::max(w, h));
    if (scale < 1.0)
        cv::resize(src, out, cv::Size(), scale, scale, cv::INTER_AREA);
    else
        out = src.clone();
    cv::log(cv::max(out, 1e-6f), out);            // natural log: a scale is moot to ECC
    return out;
}

/* The largest distance any corner of the frame moves under warp. */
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

} // namespace

Result checkMoved(const float *reference, const float *frame, int w, int h, double e)
{
    Result r;
    const std::size_t n = std::size_t(w) * std::size_t(h);
    std::vector<float> a, b;
    HdrMerge::fitPlanes(reference, frame, n, e, a, b);

    /* Coarse to fine: each level starts from the one before, its shift rescaled. */
    cv::Mat warp = cv::Mat::eye(2, 3, CV_32F);
    double prevScale = 0.0;
    const int longEdge = std::max(w, h);
    for (int side = kCoarse; ; side *= 2) {
        const int s = std::min(side, std::min(kFine, longEdge));
        double scale = 1.0;
        const cv::Mat la = logLevel(a, w, h, s, scale);
        const cv::Mat lb = logLevel(b, w, h, s, scale);
        if (prevScale > 0.0) {
            warp.at<float>(0, 2) *= float(scale / prevScale);
            warp.at<float>(1, 2) *= float(scale / prevScale);
        }
        prevScale = scale;
        try {
            const bool coarse = side == kCoarse;
            cv::findTransformECC(la, lb, warp, cv::MOTION_EUCLIDEAN,
                                 cv::TermCriteria(cv::TermCriteria::COUNT |
                                                  cv::TermCriteria::EPS,
                                                  coarse ? 60 : 25, coarse ? 1e-4 : 1e-5),
                                 cv::noArray(), coarse ? 5 : 3);
        }
        catch (const cv::Exception &ex) {
            r.note = std::string("no fit (") + ex.what() + "); taken as unmoved";
            return r;
        }
        if (s >= std::min(kFine, longEdge)) break;
    }
    /* Back to full resolution: the turn is scale-free, the shift is not. */
    cv::Matx23d t;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 3; ++j) t(i, j) = double(warp.at<float>(i, j));
    t(0, 2) /= prevScale;
    t(1, 2) /= prevScale;
    r.fitted = true;
    r.warp = t;
    r.moved = cornerDistance(t, w, h);
    if (r.moved <= HdrMerge::kMoved) return r;

    /* Believed only on structure every way, and when moved back it fits clearly better
       than as it stands. */
    const double cond = HdrMerge::condition(a, w, h);
    std::vector<float> back(n);
    {
        const cv::Mat src(h, w, CV_32F, b.data());
        cv::Mat dst(h, w, CV_32F, back.data());
        cv::warpAffine(src, dst, cv::Mat(t), dst.size(),
                       cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_CONSTANT,
                       cv::Scalar(std::numeric_limits<float>::quiet_NaN()));
    }
    const double before = HdrMerge::residual(a, b);
    const double after = HdrMerge::residual(a, back);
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
