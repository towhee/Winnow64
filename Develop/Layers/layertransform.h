#ifndef LAYERTRANSFORM_H
#define LAYERTRANSFORM_H

#include "Develop/Layers/pixellayer.h"
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <algorithm>
#include <array>
#include <cmath>

/*
    MOVING, SCALING AND TURNING A LAYER: the arithmetic behind the Move tool's handles
    (LayerTool) and the panel's X / Y / Scale / Rotation fields (LayerPanel), in one place
    so the two cannot disagree. "Layers in Develop" in notes/Documentation.md.

    Everything here is in PHOTO PIXELS: the full-size, oriented, uncropped frame. Each
    function takes the placement a gesture STARTED from and returns the new one, never the
    last step's result, so a drag cannot accumulate rounding.

    WHOLE PIXELS. A layer at 100 % and not turned is kept on whole photo pixels, where the
    render draws its own pixels untouched (PixelLayer::draw). Half a pixel off, the same
    layer would be resampled and go slightly soft for no reason anyone asked for.
*/
namespace LayerTransform {

/* The corners run clockwise from the layer's own top left; the opposite of k is k ^ 2
   (0-2, 1-3) by construction. */
enum Handle { None = -1, TopLeft = 0, TopRight, BottomRight, BottomLeft, Inside, Rotate };

constexpr double kMinSize = 0.0005, kMaxSize = 16.0;    // EditStack::sanitizePixels
constexpr double kMinCenter = -4.0, kMaxCenter = 5.0;

inline double scaleOf(const PixelContent &c, const QSizeF &frame)
{
    return PixelLayer::scaleIn(c, std::max(frame.width(), frame.height()));
}

inline QPointF centerOf(const PixelContent &c, const QSizeF &frame)
{
    return QPointF(c.cx * frame.width(), c.cy * frame.height());
}

inline std::array<QPointF, 4> corners(const PixelContent &c, const QSizeF &frame)
{
    const QTransform t = PixelLayer::toOriented(c, frame.width(), frame.height());
    return {t.map(QPointF(0, 0)), t.map(QPointF(c.w, 0)), t.map(QPointF(c.w, c.h)),
            t.map(QPointF(0, c.h))};
}

/* The upright box around the layer: what the X and Y fields give the corner of. */
inline QRectF bounds(const PixelContent &c, const QSizeF &frame)
{
    const auto q = corners(c, frame);
    double x0 = q[0].x(), x1 = x0, y0 = q[0].y(), y1 = y0;
    for (const QPointF &p : q) {
        x0 = std::min(x0, p.x()); x1 = std::max(x1, p.x());
        y0 = std::min(y0, p.y()); y1 = std::max(y1, p.y());
    }
    return QRectF(QPointF(x0, y0), QPointF(x1, y1));
}

/* Degrees into -180 .. 180. */
inline double wrapped(double degrees)
{
    double d = std::fmod(degrees, 360.0);
    if (d > 180.0) d -= 360.0;
    if (d <= -180.0) d += 360.0;
    return d;
}

/* In range, and on whole pixels when it is drawn 1:1 (see the top). */
inline PixelContent settled(PixelContent c, const QSizeF &frame)
{
    c.size = std::clamp(c.size, kMinSize, kMaxSize);
    c.rotation = wrapped(c.rotation);
    c.cx = std::clamp(c.cx, kMinCenter, kMaxCenter);
    c.cy = std::clamp(c.cy, kMinCenter, kMaxCenter);
    if (c.rotation == 0.0 && std::abs(scaleOf(c, frame) - 1.0) < 1e-6)
        PixelLayer::place(c, bounds(c, frame).topLeft(), 1.0, frame.width(),
                          frame.height());
    return c;
}

/* Moved by delta; straight = only along the longer of its two parts (Shift). */
inline PixelContent moved(PixelContent c, QPointF delta, bool straight, const QSizeF &frame)
{
    if (frame.isEmpty()) return c;
    if (straight) {
        if (std::abs(delta.x()) >= std::abs(delta.y())) delta.setY(0.0);
        else delta.setX(0.0);
    }
    c.cx += delta.x() / frame.width();
    c.cy += delta.y() / frame.height();
    return settled(c, frame);
}

/* Scaled to a factor of the photo's pixels, about the layer's center. */
inline PixelContent scaledTo(PixelContent c, double scale, const QSizeF &frame)
{
    const double longEdge = std::max(frame.width(), frame.height());
    if (longEdge <= 0.0 || c.w <= 0 || !(scale > 0.0)) return c;
    c.size = scale * c.w / longEdge;
    return settled(c, frame);
}

/*
    Corner `corner` dragged to `to`: scaled in proportion about the opposite corner, or
    about the center. The pointer is projected on the diagonal, so moving across it
    changes nothing. A scale that comes within 1 % of 100 % is taken to be 100 %, the one
    size at which the pixels stay as they are.
*/
inline PixelContent scaled(PixelContent c, int corner, QPointF to, bool aboutCenter,
                           const QSizeF &frame)
{
    if (corner < TopLeft || corner > BottomLeft || frame.isEmpty()) return c;
    const auto q = corners(c, frame);
    const QPointF center = centerOf(c, frame);
    const QPointF anchor = aboutCenter ? center : q[size_t(corner ^ 2)];
    const QPointF arm = q[size_t(corner)] - anchor;
    const double len2 = QPointF::dotProduct(arm, arm);
    if (len2 <= 0.0) return c;
    const double scale = scaleOf(c, frame);
    double f = QPointF::dotProduct(to - anchor, arm) / len2;
    /* Never through the anchor and out of the other side, nor under 4 photo pixels. */
    const double least = 4.0 / std::max(1.0, scale * std::max(c.w, c.h));
    f = std::max(f, std::min(1.0, least));
    if (std::abs(scale * f - 1.0) < 0.01) f = 1.0 / scale;
    c.size *= f;
    const QPointF at = anchor + (center - anchor) * f;
    c.cx = at.x() / frame.width();
    c.cy = at.y() / frame.height();
    return settled(c, frame);
}

/* Turned about its center by the angle from `from` to `to`; snap = to the nearest 15
   degrees (Shift). Within half a degree of upright is upright. */
inline PixelContent rotated(PixelContent c, QPointF from, QPointF to, bool snap,
                            const QSizeF &frame)
{
    const QPointF o = centerOf(c, frame);
    const QPointF a = from - o, b = to - o;
    if (a.isNull() || b.isNull()) return c;
    const double turn = (std::atan2(b.y(), b.x()) - std::atan2(a.y(), a.x()))
                        * 57.29577951308232;
    double r = wrapped(c.rotation + turn);
    if (snap) r = wrapped(std::round(r / 15.0) * 15.0);
    else if (std::abs(r) < 0.5) r = 0.0;
    c.rotation = r;
    return settled(c, frame);
}

/* A point of the photo in the layer's own normalized coordinates (the eraser's). */
inline QPointF toLayer(const PixelContent &c, QPointF photo, const QSizeF &frame)
{
    bool ok = false;
    const QTransform inv =
        PixelLayer::toOriented(c, frame.width(), frame.height()).inverted(&ok);
    if (!ok || c.w <= 0 || c.h <= 0) return QPointF();
    const QPointF p = inv.map(photo);
    return QPointF(p.x() / c.w, p.y() / c.h);
}

/* A brush `percent` of the photo's long edge across, as a percentage of the LAYER's long
   edge: what an eraser stroke stores (BrushStamp's size). */
inline double brushOnLayer(const PixelContent &c, double percent, const QSizeF &frame)
{
    const double s = scaleOf(c, frame);
    const double layerLong = std::max(c.w, c.h);
    if (s <= 0.0 || layerLong <= 0.0) return percent;
    return percent * std::max(frame.width(), frame.height()) / (s * layerLong);
}

} // namespace LayerTransform

#endif // LAYERTRANSFORM_H
