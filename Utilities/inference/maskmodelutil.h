#ifndef MASKMODELUTIL_H
#define MASKMODELUTIL_H

/*
    Small shared helpers for the greycard mask-model trials M1-M4 (BiRefNet, EoMT,
    SAM 2.1, SAM 3; notes/GreycardPlan.md 4.4): the image into a model's NCHW float
    planes, and a model's low-resolution mask brought to the photo's edges by the
    guided filter. Header-only, no Q_OBJECT.

    Both follow greycard (crates/greycard-ai/src/image.rs, refine.rs; GPL-3.0-or-later,
    reading and porting allowed, notes/GreycardPlan.md "Decided 2026-11-28"):

      planes()  the image stretched to a square (or given size) by bilinear sampling at
                half-pixel centers, divided by 255, then (v - mean) / std per channel,
                planar RGB. ImageNet's mean and std unless told otherwise.
      refine()  the mask resampled bilinearly to the guide's size, then He, Sun and
                Tang's guided filter (ECCV 2010) with the guide's luma, radius and eps
                as the caller gives them, clamped to 0..1. greycard's Subject and
                Object rule is radius = max(2, width / 256), eps = 1e-3
                (refineRadius()).

    The guide is the developed, output-oriented photo the masks are drawn over, so a
    refined mask is already in the output-normalized space ObjectMask::ObjectRef
    samples.
*/

#include <QImage>
#include <vector>
#include <algorithm>
#include <cmath>
#include "opencv2/core.hpp"
#include "opencv2/imgproc.hpp"
#include "Utilities/segrefine.h"

namespace MaskModelUtil {

inline constexpr float kImagenetMean[3] = {0.485f, 0.456f, 0.406f};
inline constexpr float kImagenetStd[3]  = {0.229f, 0.224f, 0.225f};

/* The photo as 8-bit RGB, rows contiguous (cv::Mat CV_8UC3, R,G,B order). */
inline cv::Mat rgb8(const QImage &image)
{
    const QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    cv::Mat m(rgb.height(), rgb.width(), CV_8UC3);
    for (int y = 0; y < rgb.height(); ++y)
        std::copy(rgb.constScanLine(y), rgb.constScanLine(y) + rgb.width() * 3, m.ptr<uchar>(y));
    return m;
}

/* rgb (CV_8UC3) resized to outW x outH (bilinear, half-pixel centers, as greycard's
   Rgb8::to_planes) and normalized into planar NCHW floats. */
inline std::vector<float> planes(const cv::Mat &rgb, int outW, int outH,
                                 const float mean[3] = kImagenetMean,
                                 const float stdv[3] = kImagenetStd)
{
    cv::Mat r;
    if (rgb.cols == outW && rgb.rows == outH) r = rgb;
    else cv::resize(rgb, r, cv::Size(outW, outH), 0, 0, cv::INTER_LINEAR);
    const size_t n = size_t(outW) * outH;
    std::vector<float> out(3 * n);
    for (int y = 0; y < outH; ++y) {
        const uchar *p = r.ptr<uchar>(y);
        for (int x = 0; x < outW; ++x) {
            const size_t i = size_t(y) * outW + x;
            for (int c = 0; c < 3; ++c)
                out[c * n + i] = (p[x * 3 + c] / 255.0f - mean[c]) / stdv[c];
        }
    }
    return out;
}

/* The photo's Rec.601 luma, 0..1, CV_32F (greycard's Rgb8::luma). */
inline cv::Mat luma(const cv::Mat &rgb)
{
    cv::Mat g(rgb.rows, rgb.cols, CV_32F);
    for (int y = 0; y < rgb.rows; ++y) {
        const uchar *p = rgb.ptr<uchar>(y);
        float *o = g.ptr<float>(y);
        for (int x = 0; x < rgb.cols; ++x)
            o[x] = (0.299f * p[x * 3] + 0.587f * p[x * 3 + 1] + 0.114f * p[x * 3 + 2]) / 255.0f;
    }
    return g;
}

inline float sigmoid(float l) { return 1.0f / (1.0f + std::exp(-l)); }

/* greycard's Subject / Object rule for the filter's window. */
inline int refineRadius(int w) { return std::max(2, w / 256); }

/* mask (CV_32F, any size, 0..1) resampled to guide's size and guided-filtered against
   it (CV_32F luma); returned clamped to 0..1. */
inline cv::Mat refine(const cv::Mat &mask, const cv::Mat &guideLuma, int radius, double eps)
{
    cv::Mat up, q;
    if (mask.size() == guideLuma.size()) up = mask;
    else cv::resize(mask, up, guideLuma.size(), 0, 0, cv::INTER_LINEAR);
    SegRefine::guidedFilterGray(guideLuma, up, q, radius, eps);
    cv::max(q, 0.0f, q);
    cv::min(q, 1.0f, q);
    return q;
}

/* A CV_32F map as the row-major vector ObjectMask::ObjectRef holds. */
inline std::vector<float> toVector(const cv::Mat &m)
{
    std::vector<float> v(size_t(m.cols) * m.rows);
    for (int y = 0; y < m.rows; ++y)
        std::copy(m.ptr<float>(y), m.ptr<float>(y) + m.cols, v.data() + size_t(y) * m.cols);
    return v;
}

} // namespace MaskModelUtil

#endif // MASKMODELUTIL_H
