#ifndef SUBJECTCROP_H
#define SUBJECTCROP_H

#include <QRect>
#include <QRectF>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

/*
    THE CLOSER LOOK for Subject (detailed) (MW::ensureModelMask, the BiRefNet branch).

    BiRefNet sees every picture as 1024 x 1024 px, so a bird a third of the frame wide gets
    about 340 of them and its feather edges are gone before the model starts. The whole
    frame finds the subject; when that leaves pixels to gain, the model runs again on a
    crop of it, which is the mask that is kept.

    Measured 2026-12-22 on 24 AIM-500 photos (hand-made mattes; mean alpha error x1000 in
    the edge band) set in a frame three times their size: whole frame 105, with the closer
    look 55, better on 22, worse on 1. In a frame half as big again (12 photos) 42 and 40,
    better on 7, worse on 2; filling the frame, no gain: hence kMaxArea.

    Pure arithmetic, no model and no image: tests/unit/tst_subjectcrop.cpp.
*/
namespace SubjectCrop {

/* Coverage that counts as subject when the box is drawn. Under 0.5, so the soft tips of
   hair and feathers push the box out rather than being cut off by it. */
inline constexpr float  kInside   = 0.25f;
/* Room around the box, as a share of its long side: strands the first look missed, and
   the background the model needs to see to tell the two apart. */
inline constexpr double kMargin   = 0.10;
/* No second look when the crop is more than this share of the frame. */
inline constexpr double kMaxArea  = 0.5;
/* The crop's long side is developed at this many pixels, within the photo's own size and
   a 4096 px frame (what the Object Mask's guide is held to, for the same cost reason). */
inline constexpr int    kCropLong = 1536;
inline constexpr int    kMaxGuide = 4096;
/* Below this agreement the crop found something else, or nothing: keep the first look. */
inline constexpr double kMinAgree = 0.6;

/* The part of the frame worth a closer look, 0..1 of a cov map w x h; empty for none
   (nothing found, or the subject already fills the frame). It holds EVERY subject pixel:
   the mask is zero outside it, so a second animal must not fall out. */
inline QRectF roi(const std::vector<float> &cov, int w, int h)
{
    if (w <= 0 || h <= 0 || cov.size() != size_t(w) * h) return {};
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y) {
        const float *row = cov.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            if (row[x] < kInside) continue;
            x0 = std::min(x0, x);  x1 = std::max(x1, x);
            y0 = std::min(y0, y);  y1 = std::max(y1, y);
        }
    }
    if (x1 < x0) return {};
    const double m = kMargin * std::max(x1 - x0 + 1, y1 - y0 + 1);
    const QRectF r = QRectF(QPointF((x0 - m) / w, (y0 - m) / h),
                            QPointF((x1 + 1 + m) / w, (y1 + 1 + m) / h))
                         .intersected(QRectF(0, 0, 1, 1));
    if (r.width() * r.height() > kMaxArea) return {};
    return r;
}

/* The long edge to develop the whole frame at so that roi's long side is kCropLong px.
   frameW x frameH: the frame's shape (any scale); nativeLong: the photo's long edge. */
inline int guideLong(const QRectF &roi, int frameW, int frameH, int nativeLong)
{
    const double frameLong = std::max(frameW, frameH);
    const double part = std::max(roi.width() * frameW, roi.height() * frameH);
    const int cap = std::max(1, std::min(kMaxGuide, nativeLong));
    if (part <= 0.0 || frameLong <= 0.0) return cap;
    return int(std::clamp(kCropLong * frameLong / part, 1.0, double(cap)));
}

/* roi in the pixels of a gw x gh frame, rounded outward. */
inline QRect pixels(const QRectF &roi, int gw, int gh)
{
    QRect r;
    r.setCoords(int(std::floor(roi.left() * gw)), int(std::floor(roi.top() * gh)),
                int(std::ceil(roi.right() * gw)) - 1, int(std::ceil(roi.bottom() * gh)) - 1);
    return r.intersected(QRect(0, 0, gw, gh));
}

/* Do the two looks mean the same subject? The part of the SMALLER of their 0.5 cutouts
   that lies in the other, on the first look's grid; 0 when either is empty. at: where the
   crop sits. Not intersection over union: a first look that also took background scored
   low on that (0.20, 0.40 and 0.50 on three of the 24 test photos), and those were the
   photos the crop improved most. */
inline double agreement(const std::vector<float> &whole, int w, int h,
                        const std::vector<float> &crop, int cw, int ch, const QRectF &at)
{
    if (whole.size() != size_t(w) * h || crop.size() != size_t(cw) * ch
        || cw <= 0 || ch <= 0 || at.isEmpty())
        return 0.0;
    size_t both = 0, first = 0, second = 0;
    for (int y = 0; y < h; ++y) {
        const double v = ((y + 0.5) / h - at.top()) / at.height();
        for (int x = 0; x < w; ++x) {
            const double u = ((x + 0.5) / w - at.left()) / at.width();
            const bool a = whole[size_t(y) * w + x] >= 0.5f;
            bool b = false;
            if (u >= 0.0 && u < 1.0 && v >= 0.0 && v < 1.0)
                b = crop[size_t(int(v * ch)) * cw + int(u * cw)] >= 0.5f;
            both += a && b;
            first += a;
            second += b;
        }
    }
    const size_t least = std::min(first, second);
    return least ? double(both) / double(least) : 0.0;
}

} // namespace SubjectCrop

#endif // SUBJECTCROP_H
