#ifndef EDGEMATTE_H
#define EDGEMATTE_H

/*
    REFINE EDGE's matte (EditScope::maskRefine / maskRefineStrokes): the band around the
    folded mask's boundary, re-solved by a matting model (Utilities/inference/vitmatte.h)
    so the mask follows hair, fur and feathers. Everything but the model is here: where to
    look, the trimap, blending the answer back, and the store the renders read. Pure
    functions, header-only, no Q_OBJECT.

    BUILT ONCE, SAMPLED EVERYWHERE. The model costs seconds, so it cannot run inside
    buildMaskBuffer. MW makes one Ref per (image, orientation, submasks, radius, strokes)
    on a worker and stores it; the overlay, the proxy, the full-resolution render and an
    export then sample that same Ref at their own size (apply), so they agree.

    WHERE IT LOOKS: MaskRefine::refineRegion -- the radius band, less Opt strokes, plus
    painted strokes. The part of the frame that holds it is worked on at up to kRoiLong
    pixels, so a small subject is seen from close up, as Subject (detailed) sees it.

    THE TRIMAP comes from the mask itself: inside the region is unknown, outside it the
    mask's own answer is sure. So a band too narrow to reach a missed strand cannot bring
    it back (raise the radius, or paint over it), and one wider than it needs to be hands
    the model real subject to lose: on a dark wing against dark bokeh, 50 full-resolution
    pixels were clean and 170 were not. A part thinner than the band keeps a sure core
    (thinCore).

    KEEPING HALF OF A MATTE. A hard-edged mask is replaced outright inside the region. One
    that is already a matte, Subject (detailed), is averaged with the answer instead: on
    24 photos with hand-made mattes neither was reliably better alone, and their mean was
    better more often than worse. A pixel the user painted is replaced either way, since
    they said the mask is wrong there. Numbers: notes/Documentation.md, "Refine Edge".

    WHAT THE USER TOOK OUT STAYS OUT. The model knows nothing of the submasks: asked about
    a branch brushed out of a Subject mask, it answers "subject", and the branch came
    back.
      - A removal drawn BY HAND (removesByHand) is final. The mask is refined without it
        (baseOf) and what it leaves (keepOf) multiplies the answer. That also keeps the
        fade of a gradient, which the model would answer as solid subject. A BRUSH says
        more: the mask is wrong here. Where one took half or more the answer is not used
        at all, or it put a thin rim back round the branch, where the stroke's feather
        only half covers.
      - A removal FOUND IN THE PICTURE has an edge as likely to be wrong as any other, so
        it stays in the mask that is refined and the radius band works on it (the hair in
        Sky less Subject). Only the painted strokes are kept off a found Subtract, because
        they reach any distance from the edge.
*/

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include "opencv2/core.hpp"
#include "opencv2/imgproc.hpp"
#include "Develop/editstack.h"
#include "Develop/maskrefine.h"

namespace EdgeMatte {

inline constexpr int    kCoarse   = 1024;   // the first fold, only to find the region
inline constexpr int    kRoiLong  = 1900;   // two 1024 tiles less their 128 overlap,
                                            // and some for rounding up to whole pixels
inline constexpr int    kMaxGuide = 4096;   // the largest whole-frame guide made for it
inline constexpr int    kMinSide  = 1024;   // context a small region is given, if there is any
inline constexpr float  kCore     = 0.6f;   // thinCore: how deep into a thin part is sure
inline constexpr float  kKeep     = 0.5f;   // how much of an existing matte is kept
inline constexpr float  kGone     = 0.02f;  // left by a removal by hand: as good as none

struct Ref {
    std::vector<uint16_t> alpha;            // w*h, the re-solved mask, 0..65535
    std::vector<uint8_t>  weight;           // w*h, how much of it to use, 0..255
    int w = 0, h = 0;
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;  // its part of the frame, output-normalized
    QByteArray recipe;                      // the settings it was made for (recipeOf)
    quint64 serial = 0;                     // unique per stored Ref; keys render caches
    /* A region with nothing in it (no boundary, no strokes) stores an EMPTY ref: made,
       and changes nothing. */
    bool empty() const { return w <= 0 || h <= 0; }
};

/* ---- What the submasks took away ---- */

/* A Subtract or Intersect whose shape the user drew, rather than one found in the
   picture. */
inline bool removesByHand(const MaskComponent &m)
{
    if (m.op == int(MaskOp::Add)) return false;
    switch (MaskTool(m.tool)) {
        case MaskTool::Brush:
        case MaskTool::LinearGradient:
        case MaskTool::RadialGradient:
        case MaskTool::Beam:
        case MaskTool::Lasso:
        case MaskTool::Marquee: return true;
        default:             return false;
    }
}

/* The submasks whose fold is refined: all but the removals made by hand. */
inline QVector<MaskComponent> baseOf(const QVector<MaskComponent> &components)
{
    QVector<MaskComponent> base;
    for (const MaskComponent &m : components)
        if (!removesByHand(m)) base.append(m);
    return base;
}

/* One submask's own coverage, 0..1, at the size being worked on. */
using Coverage = std::function<std::vector<float>(const MaskComponent &)>;

enum class Removal { ByHand, Brushed, Found };      // Brushed: the brushes of ByHand

/* How much of each pixel the removals of one kind leave, 0..1. An Add after a removal
   gives back what it covers, as it does in the fold. Empty when nothing is taken away.
   Found means Subtract only: Intersect with Subject is how a gradient is kept to the
   subject, and hair outside that Subject is just what the user paints to bring in. */
inline std::vector<float> keepOf(const QVector<MaskComponent> &components, Removal kind,
                                 const Coverage &coverage)
{
    std::vector<float> keep;
    for (const MaskComponent &m : components) {
        const bool adds = m.op == int(MaskOp::Add);
        const bool takes = kind == Removal::ByHand ? removesByHand(m)
            : kind == Removal::Brushed ? removesByHand(m) && m.tool == int(MaskTool::Brush)
            : m.op == int(MaskOp::Subtract) && !removesByHand(m)
              && m.tool != int(MaskTool::RefineBrush);      // its strokes are not a shape
        if (!takes && !(adds && !keep.empty())) continue;
        const std::vector<float> c = coverage(m);
        if (keep.empty()) keep.assign(c.size(), 1.0f);
        if (c.size() != keep.size()) continue;
        for (size_t k = 0; k < c.size(); ++k) {
            const float v = std::clamp(c[k], 0.0f, 1.0f);
            if (adds)                                 keep[k] += (1.0f - keep[k]) * v;
            else if (m.op == int(MaskOp::Subtract))   keep[k] *= 1.0f - v;
            else                                      keep[k] *= v;
        }
    }
    return keep;
}

/* a *= b, for a region or a stroke raster; nothing when b is empty. */
inline void limit(std::vector<float> &a, const std::vector<float> &b)
{
    if (a.size() != b.size()) return;
    for (size_t k = 0; k < a.size(); ++k) a[k] *= b[k];
}

/* What the removals made by hand leave, 0..1 a pixel; empty = everything. */
struct Kept {
    std::vector<float> all;                 // keepOf ByHand
    std::vector<float> brushed;             // keepOf Brushed
};

/* How much an answer counts where a brush left `k` of the mask: not at all at half or
   less, easing in from there. */
inline float brushEase(float k) { return std::clamp(2.0f * k - 1.0f, 0.0f, 1.0f); }

/* Leave out of a region what was removed by hand, so the answer is not used there (nor
   outlined): what is gone whole, as nothing there can change, and what a brush took half
   of or more, easing back in from there. For where the answer is USED, never for the
   trimap: left with slivers of the band beside a brushed-out twig, the model called the
   sky in them subject. */
inline void dropRemoved(std::vector<float> &region, const Kept &kept)
{
    if (region.size() == kept.all.size())
        for (size_t k = 0; k < region.size(); ++k)
            if (kept.all[k] < kGone) region[k] = 0.0f;
    if (region.size() == kept.brushed.size())
        for (size_t k = 0; k < region.size(); ++k)
            region[k] *= brushEase(kept.brushed[k]);
}

/* The mask whose edges are still there to refine: less what was brushed out. A twig that
   is gone has no edge, and a band round where it was only brings back the sky between its
   buds. Eased, so the crumbs a soft stroke leaves along the twig do not count as edges.
   */
inline std::vector<float> lessBrushed(std::vector<float> mask, const Kept &kept)
{
    if (mask.size() == kept.brushed.size())
        for (size_t k = 0; k < mask.size(); ++k) mask[k] *= brushEase(kept.brushed[k]);
    return mask;
}

/* Where the answer is used: the region of the edges still there, less what is gone. */
inline std::vector<float> usedRegion(const std::vector<float> &mask, int w, int h,
                                     double radiusPx, const std::vector<float> *paint,
                                     const std::vector<float> *erase, const Kept &kept)
{
    std::vector<float> used = MaskRefine::refineRegion(lessBrushed(mask, kept), w, h,
                                                       radiusPx, paint, erase);
    dropRemoved(used, kept);
    return used;
}

/* ---- Building ---- */

/* The part of the frame that holds the region, 0..1, with a little room. Null if there is
   no region. */
inline QRectF roi(const std::vector<float> &region, int w, int h)
{
    if (region.size() != size_t(w) * size_t(h)) return QRectF();
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y) {
        const float *r = region.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x)
            if (r[x] > 0.0f) { x0 = std::min(x0, x); x1 = std::max(x1, x);
                               y0 = std::min(y0, y); y1 = std::max(y1, y); }
    }
    if (x1 < 0) return QRectF();
    const int m = std::max(4, std::max(x1 - x0, y1 - y0) / 25);
    x0 = std::max(0, x0 - m);      y0 = std::max(0, y0 - m);
    x1 = std::min(w, x1 + 1 + m);  y1 = std::min(h, y1 + 1 + m);
    return QRectF(double(x0) / w, double(y0) / h, double(x1 - x0) / w, double(y1 - y0) / h);
}

/* The long edge of the whole-frame guide at which `at` is about kRoiLong pixels: never
   past the photo's own pixels (fullLong) or kMaxGuide. frameW/H: any size of the frame. */
inline int guideLong(const QRectF &at, int frameW, int frameH, int fullLong)
{
    const double L = std::max(frameW, frameH);
    const double part = std::max(at.width() * frameW, at.height() * frameH) / std::max(1.0, L);
    const int want = part > 0.0 ? int(kRoiLong / part) : kMaxGuide;
    return std::max(1, std::min({want, kMaxGuide, fullLong}));
}

/* `at` in a guide's pixels, widened to kMinSide a side where the frame has room, so the
   model sees what surrounds a small stroke. */
inline cv::Rect pixels(const QRectF &at, int w, int h)
{
    auto side = [](double a, double b, int n, int &p, int &len) {
        int lo = std::clamp(int(std::floor(a * n)), 0, n), hi = std::clamp(int(std::ceil(b * n)), 0, n);
        const int grow = std::min(kMinSide, n) - (hi - lo);
        if (grow > 0) {
            lo = std::clamp(lo - grow / 2, 0, n - std::min(kMinSide, n));
            hi = lo + std::min(kMinSide, n);
        }
        p = lo;
        len = hi - lo;
    };
    cv::Rect r;
    side(at.left(), at.right(), w, r.x, r.width);
    side(at.top(), at.bottom(), h, r.y, r.height);
    return r;
}

/* A sure CORE for the parts of a mask thinner than the band (a tail, an ear, a feather tip),
   0 / 255. Without one the band covers such a part from both sides, the trimap has no sure
   subject anywhere in it, and the model fades the whole part out. A pixel is core when it
   is deeper than kCore of the deepest point within 2 radii of it: nowhere in the band of a
   thick part, the middle of a thin one. m: CV_32F. */
inline cv::Mat thinCore(const cv::Mat &m, double radiusPx, float share = kCore)
{
    const cv::Mat in = m >= 0.5f;
    if (radiusPx <= 0.0 || cv::countNonZero(in) == 0) return cv::Mat::zeros(m.size(), CV_8U);
    cv::Mat d, lowD, deep;
    cv::distanceTransform(in, d, cv::DIST_L2, cv::DIST_MASK_PRECISE);
    /* The deepest point nearby, found at a reduced size: it need not be exact. */
    const double f = std::max(1.0, radiusPx / 8.0);
    const cv::Size s(std::max(1, int(m.cols / f)), std::max(1, int(m.rows / f)));
    cv::resize(d, lowD, s, 0, 0, cv::INTER_AREA);
    const int k = 2 * int(std::ceil(2.0 * radiusPx / f)) + 1;
    cv::dilate(lowD, deep, cv::getStructuringElement(cv::MORPH_ELLIPSE, {k, k}));
    cv::resize(deep, deep, m.size(), 0, 0, cv::INTER_LINEAR);
    return in & (d > deep * double(share));
}

/* What build() works from, all at the guide's size and in the OUTPUT orientation. */
struct Input {
    cv::Mat rgb;                                    // CV_8UC3, the developed photo
    std::vector<float> mask;                        // the folded mask, 0..1 (baseOf)
    std::vector<float> matte;                       // its matting-model submasks alone;
                                                    // empty when it has none
    std::shared_ptr<const std::vector<float>> paint, erase;     // the strokes, or null
    Kept kept;                                      // what the removals by hand leave
    double radiusPx = 0;                            // in the guide's pixels
    float core = kCore;                             // thinCore's share; 1 = no core
    cv::Rect at;                                    // the part to work on (pixels())
};

/* rgb, trimap -> alpha (ViTMatte::solve). False = failed or cancelled. */
using Solver = std::function<bool(const cv::Mat &, const cv::Mat &, cv::Mat &)>;

/* The Ref for one mask. False when the solver failed; an empty Ref when there is nothing
   to refine. Worker thread. */
inline bool build(const Input &in, const Solver &solve, Ref &out)
{
    out = Ref();
    const int W = in.rgb.cols, H = in.rgb.rows;
    if (in.mask.size() != size_t(W) * size_t(H) || in.at.area() <= 0) return true;
    const std::vector<float> region = MaskRefine::refineRegion(
        in.mask, W, H, in.radiusPx, in.paint.get(), in.erase.get());
    if (region.empty()) return true;
    std::vector<float> used = usedRegion(in.mask, W, H, in.radiusPx, in.paint.get(),
                                         in.erase.get(), in.kept);
    if (used.empty()) return true;
    for (size_t k = 0; k < used.size(); ++k) used[k] = std::min(used[k], region[k]);

    auto crop = [&](const std::vector<float> &v) {
        return cv::Mat(H, W, CV_32F, const_cast<float *>(v.data()))(in.at);
    };
    const cv::Mat r = crop(region), u = crop(used), m = crop(in.mask);
    if (cv::countNonZero(u > 0.0f) == 0) return true;

    const bool painted = in.paint && in.paint->size() == in.mask.size();
    const cv::Mat p = painted ? crop(*in.paint) : cv::Mat();
    const cv::Mat left = in.kept.all.size() == in.mask.size() ? crop(in.kept.all) : cv::Mat();
    const cv::Mat core = thinCore(m, in.radiusPx, in.core);
    cv::Mat tri(r.size(), CV_32F);
    for (int y = 0; y < r.rows; ++y) {
        const float *rp = r.ptr<float>(y), *mp = m.ptr<float>(y);
        const float *pp = painted ? p.ptr<float>(y) : nullptr;
        const uchar *cp = core.ptr<uchar>(y);
        float *t = tri.ptr<float>(y);
        for (int x = 0; x < r.cols; ++x) {
            const bool sure = cp[x] && !(pp && pp[x] > 0.0f);   // a painted pixel never is
            t[x] = rp[x] > 0.0f && !sure ? 0.5f : mp[x] >= 0.5f ? 1.0f : 0.0f;
        }
    }
    cv::Mat a;
    if (!solve(in.rgb(in.at).clone(), tri, a) || a.size() != r.size()) return false;

    /* Where the mask IS its matting submasks' answer, keep half of it. Smoothed over the
       band, so a brush stroke added to a matte does not leave a seam. */
    cv::Mat keep;
    if (in.matte.size() == in.mask.size()) {
        const cv::Mat same = cv::abs(m - crop(in.matte)) < 0.1f;
        same.convertTo(keep, CV_32F, kKeep / 255.0);
        cv::GaussianBlur(keep, keep, cv::Size(), std::max(1.0, in.radiusPx / 4.0));
    }
    out.w = r.cols;
    out.h = r.rows;
    out.x0 = double(in.at.x) / W;                out.y0 = double(in.at.y) / H;
    out.x1 = double(in.at.x + in.at.width) / W;  out.y1 = double(in.at.y + in.at.height) / H;
    out.alpha.resize(size_t(out.w) * out.h);
    out.weight.resize(out.alpha.size());
    for (int y = 0; y < out.h; ++y) {
        const float *ap = a.ptr<float>(y), *mp = m.ptr<float>(y), *up = u.ptr<float>(y);
        const float *kp = keep.empty() ? nullptr : keep.ptr<float>(y);
        const float *pp = painted ? p.ptr<float>(y) : nullptr;
        const float *lp = left.empty() ? nullptr : left.ptr<float>(y);
        for (int x = 0; x < out.w; ++x) {
            float v = ap[x];
            if (kp) v += (mp[x] - v) * kp[x] * (pp ? 1.0f - std::clamp(pp[x], 0.0f, 1.0f) : 1.0f);
            if (lp) v *= lp[x];                     // last: a removal by hand is final
            const size_t k = size_t(y) * out.w + x;
            out.alpha[k] = uint16_t(std::clamp(v, 0.0f, 1.0f) * 65535.0f + 0.5f);
            out.weight[k] = uint8_t(std::clamp(up[x], 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
    return true;
}

/* ---- Using ---- */

/* Blend the Ref into m, a w x h mask in the SOURCE orientation (degrees turns it to the
   output's, as in buildMaskBuffer). par(count, fn(i0, i1)) runs the rows. */
template <class Par>
inline void apply(std::vector<float> &m, int w, int h, int degrees, const Ref &ref, Par &&par)
{
    if (ref.empty() || m.size() != size_t(w) * size_t(h)) return;
    const double sx = ref.w / (ref.x1 - ref.x0), sy = ref.h / (ref.y1 - ref.y0);
    par(h, [&](int r0, int r1) {
        for (int y = r0; y < r1; ++y) {
            const double ny = (y + 0.5) / h;
            float *row = m.data() + size_t(y) * w;
            for (int x = 0; x < w; ++x) {
                const double nx = (x + 0.5) / w;
                double ox, oy;
                switch (degrees) {
                    case 90:  ox = 1.0 - ny; oy = nx;       break;
                    case 180: ox = 1.0 - nx; oy = 1.0 - ny; break;
                    case 270: ox = ny;       oy = 1.0 - nx; break;
                    default:  ox = nx;       oy = ny;       break;
                }
                if (ox < ref.x0 || ox > ref.x1 || oy < ref.y0 || oy > ref.y1) continue;
                const double fx = std::clamp((ox - ref.x0) * sx - 0.5, 0.0, double(ref.w - 1));
                const double fy = std::clamp((oy - ref.y0) * sy - 0.5, 0.0, double(ref.h - 1));
                const int ix = int(fx), iy = int(fy);
                const size_t k00 = size_t(iy) * ref.w + ix;
                const size_t dx = ix + 1 < ref.w ? 1 : 0, dy = iy + 1 < ref.h ? size_t(ref.w) : 0;
                const float tx = float(fx - ix), ty = float(fy - iy);
                auto at = [&](const auto &v) {
                    const float t = v[k00] + (float(v[k00 + dx]) - v[k00]) * tx;
                    const float b = v[k00 + dy] + (float(v[k00 + dy + dx]) - v[k00 + dy]) * tx;
                    return t + (b - t) * ty;
                };
                const float g = at(ref.weight) / 255.0f;
                if (g <= 0.0f) continue;
                row[x] += (at(ref.alpha) / 65535.0f - row[x]) * g;
            }
        }
    });
}

/* ---- The store ----
   Keyed by image + orientation + submasks (maskComponentsSignature). While the radius or
   the strokes move, the previous Ref keeps showing until its replacement lands; editing a
   submask changes the key, so an old answer never covers a new shape. */

inline QString keyOf(const QString &path, int degrees, const QByteArray &components)
{
    return path + '|' + QString::number(degrees) + '|' + QString::fromLatin1(components);
}

/* base: the Global recipe's signature for a mask that depends on it (a range mask), else
   empty. */
inline QByteArray recipeOf(float radius, const QString &strokes, const QByteArray &base = {})
{
    return QByteArray::number(double(radius), 'g', 6) + ':'
         + QByteArray::number(qulonglong(qHash(strokes))) + ':'
         + (base.isEmpty() ? QByteArray() : QByteArray::number(qulonglong(qHash(base))));
}

namespace detail {
struct Store {
    QMutex mutex;
    QHash<QString, std::shared_ptr<const Ref>> refs;
    QList<QString> order;                   // least recently used first
    quint64 serial = 0;
};
inline Store &store() { static Store s; return s; }
}

inline constexpr int kMaxRefs = 12;         // about 11 MB each at most

inline std::shared_ptr<const Ref> get(const QString &key)
{
    detail::Store &s = detail::store();
    QMutexLocker lk(&s.mutex);
    const auto r = s.refs.value(key);
    if (r) { s.order.removeOne(key); s.order.append(key); }
    return r;
}

inline void put(const QString &key, Ref ref)
{
    detail::Store &s = detail::store();
    QMutexLocker lk(&s.mutex);
    ref.serial = ++s.serial;
    s.refs.insert(key, std::make_shared<const Ref>(std::move(ref)));
    s.order.removeOne(key);
    s.order.append(key);
    while (s.order.size() > kMaxRefs) s.refs.remove(s.order.takeFirst());
}

inline void clear()
{
    detail::Store &s = detail::store();
    QMutexLocker lk(&s.mutex);
    s.refs.clear();
    s.order.clear();
}

/* Every matte whose key starts so: "path|" is one photo's. */
inline void drop(const QString &prefix)
{
    detail::Store &s = detail::store();
    QMutexLocker lk(&s.mutex);
    s.refs.removeIf([&prefix](const auto &it) { return it.key().startsWith(prefix); });
    s.order.removeIf([&prefix](const QString &key) { return key.startsWith(prefix); });
}

}   // namespace EdgeMatte

#endif // EDGEMATTE_H
