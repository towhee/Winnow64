#ifndef LAYERTRANSFORM_H
#define LAYERTRANSFORM_H

#include "Develop/Layers/layerdrawing.h"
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

    A LAYER OF PAINT, TEXT OR SHAPES is as large as the photo and mostly empty, so what
    has handles, a size and a position is the box round its paint (PixelContent::paintBox)
    or round all that is drawn on it (LayerDrawing::Bounds), and it is scaled and turned
    about the middle of that. It has no pixels of its own to keep whole.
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

/* Photo pixels in one of the units text and shapes are in: the layer's long edge. */
inline double unitOf(const PixelContent &c, const QSizeF &frame)
{
    return std::max(c.w, c.h) * scaleOf(c, frame);
}

/* From those units on the layer to the photo. */
inline QTransform toPhoto(const PixelContent &c, const QSizeF &frame)
{
    const double unit = std::max(c.w, c.h);
    return QTransform::fromScale(unit, unit) *
           PixelLayer::toOriented(c, frame.width(), frame.height());
}

/* The part of the layer that is taken hold of, in its own pixels: all of it, or of one
   without pixels what is on it. As on a pasted layer, paint past a drawing's edge does
   not count. */
inline QRectF boxOf(const PixelContent &c)
{
    const QRectF all(0, 0, c.w, c.h);
    if (c.isDrawing()) {
        const auto items = LayerDrawing::ReadItems(c.drawing);
        const QRectF b = items ? LayerDrawing::Bounds(*items) : QRectF();
        const double unit = std::max(c.w, c.h);
        return b.isEmpty() ? all : QRectF(b.topLeft() * unit, b.size() * unit);
    }
    if (!c.asset.isEmpty() || c.paintBox.isEmpty()) return all;
    return QRectF(c.paintBox.x() * c.w, c.paintBox.y() * c.h, c.paintBox.width() * c.w,
                  c.paintBox.height() * c.h);
}

/* Is the middle of that the middle of the layer? It is, of one with pixels. */
inline bool isAllOfIt(const PixelContent &c)
{
    return !c.asset.isEmpty() || (c.drawing.isEmpty() && c.paintBox.isEmpty());
}

/* The middle of that, on the photo. */
inline QPointF centerOf(const PixelContent &c, const QSizeF &frame)
{
    if (isAllOfIt(c)) return QPointF(c.cx * frame.width(), c.cy * frame.height());
    return PixelLayer::toOriented(c, frame.width(), frame.height()).map(boxOf(c).center());
}

/* The layer with that middle put at `to`. */
inline void centerAt(PixelContent &c, QPointF to, const QSizeF &frame)
{
    const QPointF off = isAllOfIt(c)
        ? QPointF()
        : centerOf(c, frame) - QPointF(c.cx * frame.width(), c.cy * frame.height());
    c.cx = (to.x() - off.x()) / frame.width();
    c.cy = (to.y() - off.y()) / frame.height();
}

inline std::array<QPointF, 4> corners(const PixelContent &c, const QSizeF &frame)
{
    const QTransform t = PixelLayer::toOriented(c, frame.width(), frame.height());
    const QRectF b = boxOf(c);
    return {t.map(b.topLeft()), t.map(b.topRight()), t.map(b.bottomRight()),
            t.map(b.bottomLeft())};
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
    if (!c.asset.isEmpty() && c.rotation == 0.0 &&
        std::abs(scaleOf(c, frame) - 1.0) < 1e-6)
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
    const QPointF center = centerOf(c, frame);
    c.size = scale * c.w / longEdge;
    centerAt(c, center, frame);
    return settled(c, frame);
}

/* Turned to an angle, about the layer's center. */
inline PixelContent turnedTo(PixelContent c, double degrees, const QSizeF &frame)
{
    if (frame.isEmpty()) return c;
    const QPointF center = centerOf(c, frame);
    c.rotation = wrapped(degrees);
    centerAt(c, center, frame);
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
    const QRectF box = boxOf(c);
    const double least = 4.0 / std::max(1.0, scale * std::max(box.width(), box.height()));
    f = std::max(f, std::min(1.0, least));
    if (std::abs(scale * f - 1.0) < 0.01) f = 1.0 / scale;
    c.size *= f;
    centerAt(c, anchor + (center - anchor) * f, frame);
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
    return turnedTo(c, r, frame);
}

/* Is a point of the photo on the layer's box, or within a hundredth of the photo's long
   edge of it? A small text is hard to hit. */
inline bool holds(const PixelContent &c, QPointF photo, const QSizeF &frame)
{
    const double s = scaleOf(c, frame);
    bool ok = false;
    const QTransform inv =
        PixelLayer::toOriented(c, frame.width(), frame.height()).inverted(&ok);
    if (!ok || !(s > 0.0)) return false;
    const double r = 0.01 * std::max(frame.width(), frame.height()) / s;
    return boxOf(c).adjusted(-r, -r, r, r).contains(inv.map(photo));
}

/*
    The layer on another photo, `now`, where it was on `was`: as large, measured on the
    long edge, and with the same share of the room left over on each side of it. So a
    caption in a corner is in that corner of a photo of any shape, and one in the middle
    stays there.
    One that would not fit is made smaller; one that hung over an edge is put on it.
*/
inline PixelContent onto(PixelContent c, const QSizeF &was, const QSizeF &now)
{
    if (was.isEmpty() || now.isEmpty()) return c;
    if (std::abs(was.width() * now.height() - was.height() * now.width()) <
        0.002 * was.width() * now.height())
        return c;                                       // the same shape: the same place
    const double from = std::max(was.width(), was.height());
    const double to = std::max(now.width(), now.height());
    const QRectF b = bounds(c, was);
    if (b.isEmpty()) return c;
    const QSizeF box(b.width() / from * to, b.height() / from * to);
    /* It may fill as much of a side as it did, and nine tenths in any case. */
    auto fits = [](double size, double side, double wasSize, double wasSide) {
        return side * std::clamp(wasSize / wasSide, 0.9, 1.0) / size;
    };
    const double f = std::min({1.0, fits(box.width(), now.width(), b.width(), was.width()),
                               fits(box.height(), now.height(), b.height(), was.height())});
    auto start = [](double before, double after, double side, double size) {
        const double room = before + after;
        const double share = room > 1e-9 ? std::clamp(before / room, 0.0, 1.0) : 0.5;
        return share * std::max(0.0, side - size);
    };
    const QRectF put(start(b.left(), was.width() - b.right(), now.width(), box.width() * f),
                     start(b.top(), was.height() - b.bottom(), now.height(),
                           box.height() * f),
                     box.width() * f, box.height() * f);
    c.size *= f;
    c.size = std::clamp(c.size, kMinSize, kMaxSize);
    const QRectF there = bounds(c, now);
    c.cx += (put.center().x() - there.center().x()) / now.width();
    c.cy += (put.center().y() - there.center().y()) / now.height();
    return settled(c, now);
}

/* A point of the photo in the layer's own normalized coordinates (the brushes'). */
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
   edge: what a stroke stores (BrushStamp's size). */
inline double brushOnLayer(const PixelContent &c, double percent, const QSizeF &frame)
{
    const double s = scaleOf(c, frame);
    const double layerLong = std::max(c.w, c.h);
    if (s <= 0.0 || layerLong <= 0.0) return percent;
    return percent * std::max(frame.width(), frame.height()) / (s * layerLong);
}

/* An empty paint layer over the whole photo: where the first stroke goes. */
inline PixelContent freshPaint(const QSizeF &frame)
{
    PixelContent c;
    c.w = qRound(frame.width());
    c.h = qRound(frame.height());
    PixelLayer::place(c, QPointF(0, 0), 1.0, frame.width(), frame.height());
    return c;
}

/* Strokes in the layer's own pixels. */
inline LayerStrokes::Place onItself(const PixelContent &c)
{
    LayerStrokes::Place at;
    at.toRaster = QTransform::fromScale(c.w, c.h);
    at.longEdge = std::max(c.w, c.h);
    return at;
}

/* Does the stroke go over anything there is of the layer, its paint and what was blurred
   past its edge among it? What was erased still counts. */
inline bool touches(const PixelContent &c, const LayerStrokes::List &before,
                    const LayerStrokes::Stroke &stroke)
{
    if (c.w <= 0 || c.h <= 0) return false;
    const LayerStrokes::Place at = onItself(c);
    QRectF box = c.asset.isEmpty() && c.drawing.isEmpty() ? QRectF() : boxOf(c);
    for (const LayerStrokes::Stroke &s : before) box = LayerStrokes::Filled(box, s, at);
    return !box.isEmpty() && LayerStrokes::Touches(stroke, box, at);
}

/* What the paint among the strokes can touch, in the layer's own normalized coordinates:
   PixelContent::paintBox. */
inline QRectF paintedBox(const PixelContent &c, const LayerStrokes::List &strokes)
{
    if (c.w <= 0 || c.h <= 0) return QRectF();
    const LayerStrokes::Place at = onItself(c);
    const QRectF b = LayerStrokes::PaintBounds(strokes, 0, strokes.size(), at);
    return QRectF(b.x() / c.w, b.y() / c.h, b.width() / c.w, b.height() / c.h);
}

} // namespace LayerTransform

#endif // LAYERTRANSFORM_H
