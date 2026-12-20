#include "ImageMerge/panofill.h"
#include "ImageMerge/panocompose.h"

#include "Utilities/inference/lamafill.h"

#include <QFloat16>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace PanoFill {

namespace {

/* The canvas summed over F x F blocks: per block the covered pixels' sum and count. */
void BlockSums(const uint16_t *half, const uint8_t *mask, int w, int h, int F,
               cv::Mat &sum, cv::Mat &count)
{
    const int sw = (w + F - 1) / F, sh = (h + F - 1) / F;
    sum = cv::Mat(sh, sw, CV_32FC3, cv::Scalar::all(0));
    count = cv::Mat(sh, sw, CV_32F, cv::Scalar(0));
    cv::parallel_for_(cv::Range(0, sh), [&](const cv::Range &rows) {
        std::vector<float> f(std::size_t(w) * 3);
        for (int by = rows.start; by < rows.end; ++by) {
            float *s = sum.ptr<float>(by);
            float *c = count.ptr<float>(by);
            for (int y = by * F; y < std::min(h, (by + 1) * F); ++y) {
                const uint16_t *hr = half + std::size_t(y) * w * 3;
                qFloatFromFloat16(f.data(), reinterpret_cast<const qfloat16 *>(hr),
                                  qsizetype(f.size()));
                const uint8_t *m = mask + std::size_t(y) * w;
                for (int x = 0; x < w; ++x) {
                    if (!m[x]) continue;
                    const int bx = x / F;
                    for (int k = 0; k < 3; ++k) s[bx * 3 + k] += f[std::size_t(x) * 3 + k];
                    c[bx] += 1.0f;
                }
            }
        }
    });
}

/* The block means where any pixel is covered; the coverage share per block. */
void Means(const cv::Mat &sum, const cv::Mat &count, int w, int h, int F, cv::Mat &mean,
           cv::Mat &share, cv::Mat &any)
{
    mean = cv::Mat(sum.size(), CV_32FC3, cv::Scalar::all(0));
    share = cv::Mat(sum.size(), CV_32F, cv::Scalar(0));
    any = cv::Mat(sum.size(), CV_8U, cv::Scalar(0));
    for (int by = 0; by < sum.rows; ++by)
        for (int bx = 0; bx < sum.cols; ++bx) {
            const float c = count.at<float>(by, bx);
            const int area = (std::min(w, (bx + 1) * F) - bx * F)
                             * (std::min(h, (by + 1) * F) - by * F);
            share.at<float>(by, bx) = c / float(std::max(1, area));
            if (c <= 0) continue;
            any.at<uchar>(by, bx) = 255;
            mean.at<cv::Vec3f>(by, bx) = sum.at<cv::Vec3f>(by, bx) / c;
        }
}

/* small (block grid) at full-resolution pixel (x, y), bilinear on the blocks' centers. */
inline void Sample(const cv::Mat &lowRes, int F, int x, int y, float out[3])
{
    const double c = (F - 1) / 2.0;
    const double fx = std::clamp((x - c) / F, 0.0, double(lowRes.cols - 1));
    const double fy = std::clamp((y - c) / F, 0.0, double(lowRes.rows - 1));
    const int x0 = int(fx), y0 = int(fy);
    const int x1 = std::min(x0 + 1, lowRes.cols - 1), y1 = std::min(y0 + 1, lowRes.rows - 1);
    const float ax = float(fx - x0), ay = float(fy - y0);
    const cv::Vec3f a = lowRes.at<cv::Vec3f>(y0, x0), b = lowRes.at<cv::Vec3f>(y0, x1);
    const cv::Vec3f d = lowRes.at<cv::Vec3f>(y1, x0), e = lowRes.at<cv::Vec3f>(y1, x1);
    for (int k = 0; k < 3; ++k) {
        const float t = a[k] + (b[k] - a[k]) * ax, u = d[k] + (e[k] - d[k]) * ax;
        out[k] = t + (u - t) * ay;
    }
}

/* A repeatable standard normal for pixel (x, y) (hash, then Box-Muller). */
inline float Gauss(int x, int y)
{
    auto hash = [](uint32_t v) {
        v ^= v >> 16; v *= 0x7feb352dU; v ^= v >> 15; v *= 0x846ca68bU; v ^= v >> 16;
        return v;
    };
    const uint32_t a = hash(uint32_t(x) * 0x9E3779B1U ^ hash(uint32_t(y) + 0x632BE5ABU));
    const uint32_t b = hash(a + 0x85EBCA6BU);
    const double u1 = (a + 1.0) / 4294967297.0, u2 = b / 4294967296.0;
    return float(std::sqrt(-2.0 * std::log(u1)) * std::cos(2 * M_PI * u2));
}

/* Write small's values into the uncovered pixels of the canvas, times grain. */
void Spread(uint16_t *half, const uint8_t *mask, int w, int h, const cv::Mat &lowRes, int F,
            const float sigma[3])
{
    const bool grain = sigma[0] > 0 || sigma[1] > 0 || sigma[2] > 0;
    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range &rows) {
        for (int y = rows.start; y < rows.end; ++y) {
            const uint8_t *m = mask + std::size_t(y) * w;
            uint16_t *hr = half + std::size_t(y) * w * 3;
            for (int x = 0; x < w; ++x) {
                if (m[x]) continue;
                float v[3];
                Sample(lowRes, F, x, y, v);
                if (grain) {
                    /* Grain a little correlated, as a demosaic leaves it, and mostly
                       shared by the channels. */
                    const float g = (Gauss(x, y) * 2.0f + Gauss(x - 1, y) + Gauss(x + 1, y)
                                     + Gauss(x, y - 1) + Gauss(x, y + 1)) / 2.83f;
                    for (int k = 0; k < 3; ++k) {
                        const float n = 0.9f * g + 0.44f * Gauss(x * 3 + k, y * 7 - k);
                        v[k] *= std::exp2(sigma[k] * n);
                    }
                }
                qfloat16 q[3] = {qfloat16(std::max(0.0f, v[0])), qfloat16(std::max(0.0f, v[1])),
                                 qfloat16(std::max(0.0f, v[2]))};
                std::memcpy(hr + std::size_t(x) * 3, q, 6);
            }
        }
    });
}

} // namespace

void Smooth(uint16_t *half, const uint8_t *mask, int w, int h)
{
    constexpr int F = 16;
    cv::Mat sum, count, mean, share, any;
    BlockSums(half, mask, w, h, F, sum, count);
    Means(sum, count, w, h, F, mean, share, any);
    if (cv::countNonZero(any) == 0) return;
    PanoCompose::PushPull(mean, any);
    const float none[3] = {0, 0, 0};
    Spread(half, mask, w, h, mean, F, none);
}

bool FillEdges(uint16_t *half, uint8_t *mask, int w, int h, const float wb[3],
               const std::function<bool()> &aborted,
               const std::function<void(int, int)> &progress, QString *why)
{
    /* How deep the gaps go, on 8 px blocks. */
    double depth = 0;
    {
        cv::Mat sum, count, mean, share, any;
        BlockSums(half, mask, w, h, 8, sum, count);
        Means(sum, count, w, h, 8, mean, share, any);
        const cv::Mat gap = share < 0.5f;
        if (cv::countNonZero(gap) == 0) {
            std::fill(mask, mask + std::size_t(w) * h, uint8_t(255));
            return true;
        }
        cv::Mat d;
        cv::distanceTransform(gap, d, cv::DIST_L2, 3);
        double mx = 0;
        cv::minMaxLoc(d, nullptr, &mx);
        depth = mx * 8;
    }
    const double s = std::min({1.0, kDepth / std::max(1.0, depth),
                               double(kMaxSide) / std::max(w, h)});
    const int F = std::max(1, int(std::ceil(1.0 / s)));

    cv::Mat sum, count, mean, share, any;
    BlockSums(half, mask, w, h, F, sum, count);
    Means(sum, count, w, h, F, mean, share, any);
    cv::Mat base = mean.clone();
    PanoCompose::PushPull(base, any);
    const cv::Mat known = share >= 0.999f;

    /* The model's view: white balanced, to the brightest known 0.5%, gamma 2.2. */
    float white = 1e-6f;
    {
        std::vector<float> lum;
        for (int y = 0; y < base.rows; ++y)
            for (int x = 0; x < base.cols; ++x)
                if (known.at<uchar>(y, x)) {
                    const cv::Vec3f v = base.at<cv::Vec3f>(y, x);
                    lum.push_back(std::max({v[0] * wb[0], v[1] * wb[1], v[2] * wb[2]}));
                }
        if (!lum.empty()) {
            const std::size_t k = std::min(lum.size() - 1, std::size_t(lum.size() * 0.995));
            std::nth_element(lum.begin(), lum.begin() + std::ptrdiff_t(k), lum.end());
            white = std::max(white, lum[k]);
        }
    }
    auto encode = [&](const cv::Vec3f &v, int k) {
        return std::pow(std::clamp(v[k] * wb[k] / white, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f;
    };
    auto decode = [&](float e, int k) {
        return std::pow(std::clamp(e / 255.0f, 0.0f, 1.0f), 2.2f) * white / std::max(1e-6f, wb[k]);
    };
    cv::Mat rgb8(base.size(), CV_8UC3), hole8(base.size(), CV_8U);
    for (int y = 0; y < base.rows; ++y)
        for (int x = 0; x < base.cols; ++x) {
            const cv::Vec3f v = base.at<cv::Vec3f>(y, x);
            for (int k = 0; k < 3; ++k)
                rgb8.at<cv::Vec3b>(y, x)[k] = cv::saturate_cast<uchar>(encode(v, k));
            hole8.at<uchar>(y, x) = known.at<uchar>(y, x) ? 0 : 255;
        }
    cv::Mat painted = rgb8.clone();
    if (!LamaFill::FillMask(painted, hole8, aborted, progress, why)) return false;

    /* The model's texture over the float fill. */
    cv::Mat fill = base.clone();
    const float eps = 1e-3f * white;
    for (int y = 0; y < base.rows; ++y)
        for (int x = 0; x < base.cols; ++x) {
            if (!hole8.at<uchar>(y, x)) continue;
            cv::Vec3f &o = fill.at<cv::Vec3f>(y, x);
            for (int k = 0; k < 3; ++k) {
                const float m = decode(painted.at<cv::Vec3b>(y, x)[k], k);
                const float q = decode(rgb8.at<cv::Vec3b>(y, x)[k], k);
                o[k] *= std::clamp((m + eps) / (q + eps), 1.0f / 16, 16.0f);
            }
        }

    /* The sensor's grain, measured on the picture beside the gaps: the spread of each
       pixel's log against its four neighbors'. */
    float sigma[3] = {0, 0, 0};
    {
        cv::Mat nearHole;   // not `near`: <windows.h> #defines it
        cv::dilate(hole8, nearHole, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(5, 5)));
        nearHole &= known;
        std::vector<float> d[3];
        std::vector<float> row(std::size_t(w) * 9);
        for (int y = 1; y + 1 < h && d[1].size() < 200000; y += 5) {
            const int by = std::min(nearHole.rows - 1, y / F);
            const uint8_t *m0 = mask + std::size_t(y - 1) * w;
            const uint8_t *m1 = mask + std::size_t(y) * w;
            const uint8_t *m2 = mask + std::size_t(y + 1) * w;
            qFloatFromFloat16(row.data(), reinterpret_cast<const qfloat16 *>(
                                              half + std::size_t(y - 1) * w * 3),
                              qsizetype(w) * 9);
            for (int x = 1; x + 1 < w; ++x) {
                if (!nearHole.at<uchar>(by, std::min(nearHole.cols - 1, x / F))) continue;
                if (!m0[x] || !m1[x - 1] || !m1[x] || !m1[x + 1] || !m2[x]) continue;
                for (int k = 0; k < 3; ++k) {
                    auto at = [&](int xx, int r) {
                        return std::max(1e-6f, row[(std::size_t(r) * w + xx) * 3 + k]);
                    };
                    const float c = std::log2(at(x, 1));
                    const float n = 0.25f * (std::log2(at(x - 1, 1)) + std::log2(at(x + 1, 1))
                                             + std::log2(at(x, 0)) + std::log2(at(x, 2)));
                    d[k].push_back(std::abs(c - n));
                }
            }
        }
        for (int k = 0; k < 3; ++k) {
            if (d[k].size() < 1000) continue;
            std::nth_element(d[k].begin(), d[k].begin() + std::ptrdiff_t(d[k].size() / 2),
                             d[k].end());
            /* MAD of the difference to sigma of the pixel: the neighbors' mean carries
               a quarter of the variance, so the difference's sigma is 1.12 of the
               pixel's. */
            sigma[k] = std::min(0.25f, d[k][d[k].size() / 2] * 1.4826f / 1.12f);
        }
    }

    Spread(half, mask, w, h, fill, F, sigma);
    std::fill(mask, mask + std::size_t(w) * h, uint8_t(255));
    return true;
}

} // namespace PanoFill
