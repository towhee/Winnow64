#ifndef LAYERSOFT_H
#define LAYERSOFT_H

#include "Develop/Layers/layerutil.h"
#include <opencv2/imgproc.hpp>
#include <QPoint>
#include <QRect>
#include <algorithm>
#include <cmath>
#include <vector>

/*
    A GAUSSIAN BLUR OF PART OF A PLANE of 16-bit numbers, the same whichever part is asked
    for but for its last bit: the Detail patch must match the photo it is a part of. Used
    by the Blur brush (layerstrokes.cpp) and by the shadow of text and shapes
    (pixellayer.cpp).
*/
namespace LayerSoft {

constexpr double kFaintest = 0.3;           // pixels; a smaller sigma changes nothing

/* A plane blurred all over, for the part of it that is asked for. A wide blur is made on
   a smaller copy, block means that are scaled back up a row at a time: it is smooth, so
   nothing is lost, and it takes a fraction of the time and room. */
struct Soft {
    cv::Mat less;
    int k = 1;                              // pixels a block, each way
    int x0 = 0, y0 = 0;                     // where the first block starts in the plane
    int nc = 1;

    /* w pixels of row y from x on. */
    void row(int x, int y, int w, quint16 *out) const
    {
        if (k == 1) {
            std::copy_n(less.ptr<quint16>(y - y0) + size_t(x - x0) * size_t(nc),
                        size_t(w) * size_t(nc), out);
            return;
        }
        const float fy = (float(y - y0) + 0.5f) / float(k) - 0.5f;
        const int ya = int(std::floor(fy));
        const float ty = fy - float(ya);
        const quint16 *ra = less.ptr<quint16>(ya), *rb = less.ptr<quint16>(ya + 1);
        for (int i = 0; i < w; ++i, out += nc) {
            const float fx = (float(x + i - x0) + 0.5f) / float(k) - 0.5f;
            const int xa = int(fx);                 // never negative: see Softened
            const float tx = fx - float(xa);
            const quint16 *a = ra + size_t(xa) * size_t(nc);
            const quint16 *b = rb + size_t(xa) * size_t(nc);
            for (int ch = 0; ch < nc; ++ch) {
                const float top = a[ch] + (float(a[ch + nc]) - a[ch]) * tx;
                const float low = b[ch] + (float(b[ch + nc]) - b[ch]) * tx;
                out[ch] = quint16(top + (low - top) * ty + 0.5f);
            }
        }
    }
};

/* `part` of a plane of w x h pixels, softened; the plane is empty past its edges, and
   part may lie there. sigma is at least kFaintest. The blocks lie where the photo has
   them, by `origin`, and not where the part or the plane begins, or the picture would
   crawl as either grows. */
inline Soft Softened(const quint16 *plane, int nc, int w, int h, const QRect &part,
                     double sigma, QPoint origin)
{
    Soft s;
    s.nc = nc;
    s.k = std::max(1, int(sigma / 4.0));
    const int k = s.k, reach = int(std::ceil(4.0 * sigma)) + 2 * k + 1;
    auto down = [k](int v, int from) {      // to the start of its block
        const int m = (v + from) % k;
        return v - (m < 0 ? m + k : m);
    };
    s.x0 = down(part.x() - reach, origin.x());
    s.y0 = down(part.y() - reach, origin.y());
    const int nx = (part.x() + part.width() + reach - s.x0 + k - 1) / k;
    const int ny = (part.y() + part.height() + reach - s.y0 + k - 1) / k;
    s.less = cv::Mat(ny, nx, CV_MAKETYPE(CV_16U, nc), cv::Scalar::all(0));
    const int left = std::max(0, s.x0), right = std::min(w, s.x0 + nx * k);
    LayerUtil::EachOf(ny, [&](int by) {
        quint16 *to = s.less.ptr<quint16>(by);
        const int top = s.y0 + by * k;
        if (right <= left || top + k <= 0 || top >= h) return;
        if (k == 1) {
            std::copy_n(plane + (size_t(top) * size_t(w) + size_t(left)) * size_t(nc),
                        size_t(right - left) * size_t(nc),
                        to + size_t(left - s.x0) * size_t(nc));
            return;
        }
        std::vector<quint64> sum(size_t(nx) * size_t(nc), 0);
        for (int y = std::max(0, top); y < std::min(h, top + k); ++y) {
            const quint16 *p = plane + (size_t(y) * size_t(w) + size_t(left)) * size_t(nc);
            for (int x = left; x < right; ++x, p += nc) {
                quint64 *q = sum.data() + size_t((x - s.x0) / k) * size_t(nc);
                for (int ch = 0; ch < nc; ++ch) q[ch] += p[ch];
            }
        }
        const quint64 area = quint64(k) * quint64(k);
        for (size_t i = 0; i < sum.size(); ++i) to[i] = quint16((sum[i] + area / 2) / area);
    });
    /* The block means and the scaling up soften a little by themselves. */
    const double own = (double(k) * k - 1.0) / 4.0;
    const double rest = std::sqrt(sigma * sigma - own) / k;
    cv::GaussianBlur(s.less, s.less, cv::Size(0, 0), rest, rest, cv::BORDER_CONSTANT);
    return s;
}

} // namespace LayerSoft

#endif // LAYERSOFT_H
