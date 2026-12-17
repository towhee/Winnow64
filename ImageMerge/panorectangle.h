#ifndef PANORECTANGLE_H
#define PANORECTANGLE_H

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

/*
    A PANORAMA'S RECTANGLE (Tools > Merge > Panorama), Qt-free: Auto Crop's largest
    rectangle inside the picture.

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
    cv::Mat small;
    if (s < 1.0) {
        cv::resize(mask, small, cv::Size(std::max(1, int(mask.cols * s)),
                                         std::max(1, int(mask.rows * s))), 0, 0, cv::INTER_AREA);
        small = small >= 255;                           // all picture
    }
    else small = mask > 0;
    cv::Rect r = Largest(small);
    if (r.width > 2 && r.height > 2) r = cv::Rect(r.x + 1, r.y + 1, r.width - 2, r.height - 2);
    if (r.area() == 0) return cv::Rect();
    /* Back to output pixels, inward. */
    const double fx = double(outW) / small.cols, fy = double(outH) / small.rows;
    const int x0 = int(std::ceil(r.x * fx)), y0 = int(std::ceil(r.y * fy));
    const int x1 = int(std::floor(r.br().x * fx)), y1 = int(std::floor(r.br().y * fy));
    return cv::Rect(cv::Point(x0, y0), cv::Point(std::max(x0 + 1, x1), std::max(y0 + 1, y1)))
           & cv::Rect(0, 0, outW, outH);
}

} // namespace PanoRectangle

#endif // PANORECTANGLE_H
