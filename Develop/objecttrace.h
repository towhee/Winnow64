#ifndef OBJECTTRACE_H
#define OBJECTTRACE_H

/*
    Object Mask perimeter trace: where the closure is decided, and at what resolution.

    The closure test (ObjectMask::fillEnclosed) used to run on a raster of the WHOLE
    frame -- the 1280 px preview buffer in ImageView, the guide in the render. A small
    object got a few dozen pixels of it: a lens of a pair of glasses traced with a 0.3%
    brush was ~25 px across, ring and hole together, and a plainly closed loop stayed
    amber. No threshold tuning fixes that; the hole is simply not resolved.

    So the closure runs on a raster LOCAL to the trace: the bounding box of the add
    strokes (dabs included), padded, rasterized at a fixed kLongEdge pixels whatever its
    size in the frame. Flooding inward from the edge of that box gives the same answer
    as flooding from the frame's edge: every pixel outside the box reaches the frame
    edge without crossing it, and the padding keeps the wall off the box's edge (where
    the box is clamped to the frame, its edge IS the frame's). A small object now gets
    ~1000 px; a whole-frame trace gets about what it had.

    The ROI and the raster depend only on the strokes and the frame's ASPECT, never on
    a raster size, so ImageView (preview + Build Mask gate) and parseObjectBrush (render,
    which resamples the result onto its own frame raster) reach the same decision.

    Header-only; needs BrushStamp (strokes are rasterized by BrushStamp::rasterize after
    being re-expressed in the ROI's coordinates, so dab spacing and shape are unchanged).
*/

#include <vector>
#include <cmath>
#include <algorithm>
#include <QRectF>
#include <QJsonArray>
#include <QJsonObject>
#include "Develop/brushstamp.h"
#include "Develop/objectmask.h"

namespace ObjectTrace {

inline constexpr int    kLongEdge = 1024;  // local raster long edge, px
inline constexpr double kPad      = 0.2;   // ROI padding, fraction of the trace extent

/* A local raster: `roi` (normalized frame coords) mapped onto w x h pixels. `longPx` is
   the frame's long edge in this raster's pixels -- what a brush size is a percentage
   of, and what closureParams scales from. */
struct Raster {
    QRectF roi;
    int    w = 0, h = 0;
    double longPx = 0.0;
};

/*
    The padded box around the ADD strokes (erase strokes only take wall away, so they
    never need to be inside it), in normalized frame coords. fw/fh are the frame's
    dimensions in any unit; only the aspect matters. No add stroke -> the whole frame.
    pad is a fraction of the trace's long extent, added on every side; ImageView passes
    a larger one while a stroke is growing so the box is regrown only now and then.
*/
inline QRectF roiFor(const QJsonArray &strokes, double fw, double fh, double pad = kPad)
{
    const QRectF whole(0.0, 0.0, 1.0, 1.0);
    if (fw <= 0.0 || fh <= 0.0) return whole;
    const double longE = std::max(fw, fh);
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (const QJsonValue &sv : strokes) {
        const QJsonObject so = sv.toObject();
        if (so.value("erase").toBool(false)) continue;
        const QJsonArray pts = so.value("pts").toArray();
        if (pts.size() < 2) continue;
        const double rN = std::clamp(so.value("size").toDouble(20), 0.0, 100.0) / 200.0;
        const double rx = rN * longE / fw, ry = rN * longE / fh;
        for (int i = 0; i * 2 + 1 < pts.size(); ++i) {
            const double px = pts.at(i * 2).toDouble(), py = pts.at(i * 2 + 1).toDouble();
            x0 = std::min(x0, px - rx); x1 = std::max(x1, px + rx);
            y0 = std::min(y0, py - ry); y1 = std::max(y1, py + ry);
        }
    }
    if (x1 < x0 || y1 < y0) return whole;
    /* Pad by a fraction of the LONG extent (in frame units), the same on both axes. */
    const double ext = std::max((x1 - x0) * fw, (y1 - y0) * fh);
    const double px = pad * ext / fw, py = pad * ext / fh;
    x0 = std::max(0.0, x0 - px); x1 = std::min(1.0, x1 + px);
    y0 = std::max(0.0, y0 - py); y1 = std::min(1.0, y1 + py);
    if (x1 <= x0 || y1 <= y0) return whole;
    return QRectF(QPointF(x0, y0), QPointF(x1, y1));
}

/* The raster for `roi`: its long edge at kLongEdge px, square pixels. */
inline Raster geometry(const QRectF &roi, double fw, double fh)
{
    Raster r;
    r.roi = roi;
    const double rw = roi.width() * fw, rh = roi.height() * fh;
    if (rw <= 0.0 || rh <= 0.0) return r;
    const double s = kLongEdge / std::max(rw, rh);
    r.w = std::max(1, int(std::lround(rw * s)));
    r.h = std::max(1, int(std::lround(rh * s)));
    r.longPx = std::max(fw, fh) * s;
    return r;
}

/* `strokes` re-expressed in the raster's own coords, so BrushStamp::rasterize (which
   maps 0..1 onto w x h and takes a radius of size/200 of max(w,h)) draws them where
   they belong at the right radius. */
inline QJsonArray toLocal(const QJsonArray &strokes, const Raster &r)
{
    QJsonArray out;
    const int longR = std::max(r.w, r.h);
    if (longR <= 0 || r.roi.width() <= 0.0 || r.roi.height() <= 0.0) return out;
    const double sizeScale = r.longPx / longR;
    for (const QJsonValue &sv : strokes) {
        QJsonObject so = sv.toObject();
        const QJsonArray pts = so.value("pts").toArray();
        QJsonArray lp;
        for (int i = 0; i * 2 + 1 < pts.size(); ++i) {
            lp.append((pts.at(i * 2).toDouble()     - r.roi.x()) / r.roi.width());
            lp.append((pts.at(i * 2 + 1).toDouble() - r.roi.y()) / r.roi.height());
        }
        so["pts"]  = lp;
        so["size"] = so.value("size").toDouble(20) * sizeScale;
        out.append(so);
    }
    return out;
}

/* Rasterize `strokes` (normalized frame coords) into `out` (r.w * r.h, replaced). */
inline void rasterize(const QJsonArray &strokes, const Raster &r, std::vector<float> &out,
                      std::vector<float> &scratch)
{
    out.assign(size_t(std::max(0, r.w)) * size_t(std::max(0, r.h)), 0.0f);
    if (r.w <= 0 || r.h <= 0) return;
    BrushStamp::rasterize(toLocal(strokes, r), out.data(), scratch, r.w, r.h, 0);
}

/* The closure on a local perimeter raster. liveSize > 0: a stroke not yet in
   `strokes` (ImageView's live one). */
inline bool closure(const QJsonArray &strokes, const Raster &r,
                    const std::vector<float> &perim, double liveSize,
                    std::vector<float> &fill, std::vector<float> *band = nullptr)
{
    int bridge; double minArea;
    ObjectMask::closureParams(strokes, r.longPx, liveSize, bridge, minArea);
    return ObjectMask::fillEnclosed(perim, r.w, r.h, bridge, fill, minArea, band);
}

/* The whole decision from the committed strokes: ROI, raster, closure. */
struct Trace {
    Raster r;
    std::vector<float> perim, fill, band;
    bool closed = false;
};

inline bool build(const QJsonArray &strokes, double fw, double fh, Trace &t,
                  bool wantBand = false)
{
    t.r = geometry(roiFor(strokes, fw, fh), fw, fh);
    std::vector<float> scratch;
    rasterize(strokes, t.r, t.perim, scratch);
    t.closed = closure(strokes, t.r, t.perim, 0.0, t.fill, wantBand ? &t.band : nullptr);
    return t.closed;
}

/* Resample a local raster onto a W x H raster of the whole frame (bilinear inside the
   ROI, 0 outside). */
inline void toFrame(const std::vector<float> &local, const Raster &r, int W, int H,
                    std::vector<float> &out)
{
    out.assign(size_t(std::max(0, W)) * size_t(std::max(0, H)), 0.0f);
    if (W <= 0 || H <= 0 || r.w <= 0 || r.h <= 0
        || local.size() != size_t(r.w) * size_t(r.h)) return;
    const int fx0 = std::max(0, int(std::floor(r.roi.left()  * W)));
    const int fx1 = std::min(W, int(std::ceil (r.roi.right() * W)));
    const int fy0 = std::max(0, int(std::floor(r.roi.top()   * H)));
    const int fy1 = std::min(H, int(std::ceil (r.roi.bottom()* H)));
    const double sx = r.w / (r.roi.width() * W), sy = r.h / (r.roi.height() * H);
    for (int y = fy0; y < fy1; ++y) {
        const double ly = ((y + 0.5) - r.roi.top() * H) * sy - 0.5;
        if (ly < -0.5 || ly > r.h - 0.5) continue;
        const int y0 = std::clamp(int(std::floor(ly)), 0, r.h - 1);
        const int y1 = std::min(y0 + 1, r.h - 1);
        const float ty = float(std::clamp(ly - y0, 0.0, 1.0));
        float *row = out.data() + size_t(y) * W;
        for (int x = fx0; x < fx1; ++x) {
            const double lx = ((x + 0.5) - r.roi.left() * W) * sx - 0.5;
            if (lx < -0.5 || lx > r.w - 0.5) continue;
            const int x0 = std::clamp(int(std::floor(lx)), 0, r.w - 1);
            const int x1 = std::min(x0 + 1, r.w - 1);
            const float tx = float(std::clamp(lx - x0, 0.0, 1.0));
            const float a = local[size_t(y0) * r.w + x0], b = local[size_t(y0) * r.w + x1];
            const float c = local[size_t(y1) * r.w + x0], d = local[size_t(y1) * r.w + x1];
            row[x] = (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
        }
    }
}

} // namespace ObjectTrace

#endif // OBJECTTRACE_H
