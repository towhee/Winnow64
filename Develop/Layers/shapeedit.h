#ifndef SHAPEEDIT_H
#define SHAPEEDIT_H

#include "Develop/Layers/layertransform.h"
#include "Develop/Layers/shadowedit.h"
#include "Develop/selectionmask.h"
#include <QObject>

/*
    DRAWING A SHAPE AND CHANGING ONE: the arithmetic behind the Shape tool's handles
    (ShapeTool) and the panel's rows (ShapePanel), in one place so the two cannot
    disagree. "Text and Shapes" under "Layers in Develop" in notes/Documentation.md.

    As in LayerTransform everything is in PHOTO PIXELS, and each function takes what a
    gesture STARTED from. The rectangle's own arithmetic is the Marquee's
    (SelectionMask::Box).

    WHERE THE ANGLE IS. A drawing has none: a turned shape is an upright one on a turned
    layer, so Move, the Rotation field and the handles all turn the same thing. A LINE
    LIES LEVEL on its layer for the same reason: which way it runs is the layer's
    rotation, an arrow at 0 degrees pointing right. One that is bent (LayerDrawing::Bow)
    has its ends level.

    SIZING A BOX CHANGES THE DRAWING and leaves the layer where it is, so its outline
    keeps its width and what was erased stays put. The Move tool scales the layer, all of
    it.
*/
namespace ShapeEdit {

using LayerDrawing::Drawing;
using LayerDrawing::Kind;

/* What the user calls them. An arrow is a line with heads. */
enum Type { Rectangle, Ellipse, Line, Arrow, TypeCount };

/* SelectionMask's for a box, and a line's two ends and its middle, which bends it. */
enum Handle { None = SelectionMask::None, Turn = SelectionMask::Turn,
              Inside = SelectionMask::Inside, From, To, Bend };

inline bool isShape(const Drawing &d)
{
    return d.kind == Kind::Rect || d.kind == Kind::Ellipse || d.kind == Kind::Line;
}

inline Type typeOf(const Drawing &d)
{
    if (d.kind == Kind::Line) return d.heads > 0 ? Arrow : Line;
    return d.kind == Kind::Ellipse ? Ellipse : Rectangle;
}

inline QString nameOf(int type)
{
    switch (type) {
    case Ellipse: return QObject::tr("Ellipse");
    case Line:    return QObject::tr("Line");
    case Arrow:   return QObject::tr("Arrow");
    default:      return QObject::tr("Rectangle");
    }
}

/* Has it been drawn, or is it only what the next one will look like? */
inline bool isDrawn(const Drawing &d)
{
    return d.kind == Kind::Line ? d.from != d.to : isShape(d) && !d.box.isEmpty();
}

/* Photo pixels in one of the drawing's units. */
inline double unitOf(const PixelContent &c, const QSizeF &frame)
{
    return std::max(c.w, c.h) * LayerTransform::scaleOf(c, frame);
}

inline QTransform toPhoto(const PixelContent &c, const QSizeF &frame)
{
    const double unit = std::max(c.w, c.h);
    return QTransform::fromScale(unit, unit) *
           PixelLayer::toOriented(c, frame.width(), frame.height());
}

/*
    A layer of its own that looks like c, with nothing drawn yet: what the next shape
    starts from. Its lines are as wide as c's are on the photo now, whatever Move did, and
    its shadow falls as far.
*/
inline PixelContent freshLike(const PixelContent &c, Drawing d, const QSizeF &frame)
{
    PixelContent n = LayerTransform::freshPaint(frame);
    const double unit = std::max(1, std::max(n.w, n.h));
    d.width *= unitOf(c, frame) / unit;
    ShadowEdit::rescale(d, unitOf(c, frame) / unit);
    d.box = QRectF();
    d.from = d.to = QPointF(n.w, n.h) / (2.0 * unit);
    d.bend = QPointF();                             // where it goes, not how it looks
    n.drawing = LayerDrawing::ToJson(d);
    return n;
}

/* ---- A line ---- */

inline std::pair<QPointF, QPointF> endsOf(const PixelContent &c, const Drawing &d,
                                          const QSizeF &frame)
{
    const QTransform t = toPhoto(c, frame);
    return {t.map(d.from), t.map(d.to)};
}

inline QPointF middleOf(const PixelContent &c, const Drawing &d, const QSizeF &frame)
{
    return toPhoto(c, frame).map(LayerDrawing::MiddleOf(d));
}

/* The line, on its own layer, from a to b. One that is bent keeps its form. */
inline PixelContent lineTo(PixelContent c, Drawing d, QPointF a, QPointF b,
                           const QSizeF &frame)
{
    const double unit = unitOf(c, frame);
    if (!(unit > 0.0)) return c;
    const QPointF way = b - a, mid = (d.from + d.to) / 2.0;
    const double half = std::max(1.0, std::hypot(way.x(), way.y())) / unit / 2.0;
    d.from = mid - QPointF(half, 0);
    d.to = mid + QPointF(half, 0);
    c.drawing = LayerDrawing::ToJson(d);
    c.rotation = std::atan2(way.y(), way.x()) * 57.29577951308232;
    /* By the middle between its ends, which is not the middle of a bent one's box. */
    const QPointF off = (a + b) / 2.0 - toPhoto(c, frame).map(mid);
    c.cx += off.x() / frame.width();
    c.cy += off.y() / frame.height();
    return LayerTransform::settled(c, frame);
}

/* Bent so that its middle is at `to`, its ends staying where they are; even = only
   straight away from half way between them (Shift). Less than `least` photo pixels from
   the line between its ends is straight, and then the middle is half way again. */
inline PixelContent bentTo(PixelContent c, Drawing d, QPointF to, bool even, double least,
                           const QSizeF &frame)
{
    bool ok = false;
    const QPointF p = toPhoto(c, frame).inverted(&ok).map(to) - (d.from + d.to) / 2.0;
    const QPointF way = d.to - d.from;
    const double len2 = QPointF::dotProduct(way, way);
    if (!ok || !(len2 > 0.0)) return c;
    const double x = even ? 0.0 : QPointF::dotProduct(p, way) / len2;
    const double y = QPointF::dotProduct(p, QPointF(-way.y(), way.x())) / len2;
    const double past = std::max(0.0, std::abs(x) - 0.5);           // beyond an end
    constexpr double kMost = LayerDrawing::kMostBend;
    d.bend = std::hypot(past, y) * std::sqrt(len2) * unitOf(c, frame) < least
        ? QPointF()
        : QPointF(std::clamp(x, -kMost, kMost), std::clamp(y, -kMost, kMost));
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

/* Shift: `to` moved to the nearest 45 degrees round `from`, from `across`, the screen's
   x axis on the photo. */
inline QPointF snapped(QPointF from, QPointF to, QPointF across)
{
    constexpr double kStep = 0.78539816339744831;
    const QPointF d = to - from;
    const double base = std::atan2(across.y(), across.x());
    const double a = base + std::round((std::atan2(d.y(), d.x()) - base) / kStep) * kStep;
    const QPointF u(std::cos(a), std::sin(a));
    return from + u * QPointF::dotProduct(d, u);
}

/* ---- A box ---- */

/* Drawn from one corner to the pointer, or from the middle (Opt); square = Shift. */
inline PixelContent drawnBox(PixelContent c, Drawing d, QPointF from, QPointF to,
                             QPointF across, bool square, bool middle, const QSizeF &frame)
{
    SelectionMask::Box b = SelectionMask::drawn(from, to, across, square);
    if (middle) {
        b.c = from;
        b.hw *= 2.0;
        b.hh *= 2.0;
    }
    b.hw = std::max(0.5, b.hw);
    b.hh = std::max(0.5, b.hh);
    bool ok = false;
    const QTransform inv = toPhoto(c, frame).inverted(&ok);
    const double unit = unitOf(c, frame);
    if (!ok || !(unit > 0.0)) return c;
    const QPointF half(b.hw / unit, b.hh / unit), at = inv.map(b.c);
    d.box = QRectF(at - half, at + half);
    c.drawing = LayerDrawing::ToJson(d);
    return LayerTransform::turnedTo(c, b.angle, frame);
}

/* Handle h dragged to `to`. The other side stays where it is, or the middle (Opt);
   keepShape = Shift. */
inline PixelContent resized(PixelContent c, Drawing d, int h, QPointF to, bool keepShape,
                            bool middle, const QSizeF &frame)
{
    bool ok = false;
    const QPointF p = toPhoto(c, frame).inverted(&ok).map(to);
    const double unit = unitOf(c, frame);
    if (!ok || !(unit > 0.0)) return c;
    /* In photo pixels though on the layer, for the least a side may be. */
    SelectionMask::Box b;
    b.c = d.box.center() * unit;
    b.hw = d.box.width() * unit / 2.0;
    b.hh = d.box.height() * unit / 2.0;
    const QPointF at = p * unit;
    /* About the middle is the far side going the other way by as much: a box half as
       large with its far corner in the middle, sized as usual and doubled. */
    if (middle) {
        const QPointF s = SelectionMask::handleSign(h);
        SelectionMask::Box q = b;
        q.c += QPointF(s.x() * b.hw, s.y() * b.hh) / 2.0;
        if (s.x() != 0.0) q.hw /= 2.0;
        if (s.y() != 0.0) q.hh /= 2.0;
        const double hw = q.hw, hh = q.hh;
        q = SelectionMask::resized(q, h, at, keepShape);
        b.hw *= q.hw / hw;
        b.hh *= q.hh / hh;
    }
    else b = SelectionMask::resized(b, h, at, keepShape);
    const QPointF half(b.hw / unit, b.hh / unit), mid = b.c / unit;
    d.box = QRectF(mid - half, mid + half);
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

/* ---- The panel's numbers ---- */

/* As large as Move's box shows it: with its outline. Of a line, from end to end. */
inline QSizeF sizeOf(const PixelContent &c, const Drawing &d, const QSizeF &frame)
{
    const double unit = unitOf(c, frame);
    if (d.kind == Kind::Line)
        return QSizeF(std::hypot(d.to.x() - d.from.x(), d.to.y() - d.from.y()) * unit, 0);
    return LayerDrawing::Bounds(d).size() * unit;
}

/* Made that size, its own top left corner staying put; a line from where it starts.
   0 = as it is. */
inline PixelContent sizedTo(PixelContent c, Drawing d, double w, double h,
                            const QSizeF &frame)
{
    const double unit = unitOf(c, frame);
    if (!(unit > 0.0)) return c;
    if (d.kind == Kind::Line) {
        const auto [a, b] = endsOf(c, d, frame);
        const double len = std::hypot(b.x() - a.x(), b.y() - a.y());
        if (!(w > 0.0) || !(len > 0.0)) return c;
        return lineTo(c, d, a, a + (b - a) * (w / len), frame);
    }
    const double edge = d.outlined ? d.width : 0.0;
    if (w > 0.0) d.box.setWidth(std::max(1.0 / unit, w / unit - edge));
    if (h > 0.0) d.box.setHeight(std::max(1.0 / unit, h / unit - edge));
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

/*
    Turned into another type, where it is. Between a box and a line it goes by the box's
    corners: a line runs from its top left to its bottom right, and a box is drawn from
    one end of a line to the other (a tenth as high as it is long at least, or a level
    line would make a flat box).
*/
inline PixelContent madeInto(PixelContent c, Drawing d, int type, int heads,
                             const QSizeF &frame)
{
    const bool line = type == Line || type == Arrow, wasLine = d.kind == Kind::Line;
    const QTransform t = toPhoto(c, frame);
    d.kind = line ? Kind::Line : type == Ellipse ? Kind::Ellipse : Kind::Rect;
    d.heads = type == Arrow ? std::clamp(heads, 1, 2) : 0;
    if (line == wasLine) {
        c.drawing = LayerDrawing::ToJson(d);
        return c;
    }
    if (line) {
        if (!d.outlined) d.outline = d.fill;        // it had only a fill to be seen by
        const QRectF b = d.box;
        d.from = d.to = b.center();
        return lineTo(c, d, t.map(b.topLeft()), t.map(b.bottomRight()), frame);
    }
    d.filled = false;
    d.outlined = true;
    const QPointF a = t.map(d.from), z = t.map(d.to), way = z - a;
    const double least = std::hypot(way.x(), way.y()) / 10.0;
    const QPointF grow(std::max(0.0, least - std::abs(way.x())) / 2.0,
                       std::max(0.0, least - std::abs(way.y())) / 2.0);
    const QPointF lo(std::min(a.x(), z.x()), std::min(a.y(), z.y()));
    const QPointF hi(std::max(a.x(), z.x()), std::max(a.y(), z.y()));
    c.rotation = 0.0;
    return drawnBox(c, d, lo - grow, hi + grow, QPointF(1, 0), false, false, frame);
}

/* ---- What is under the pointer ---- */

/* How far a point of the photo is outside the shape's edge, in photo pixels; less than 0
   inside it. A line has no inside: how far from its middle. */
inline double outside(const PixelContent &c, const Drawing &d, QPointF photo,
                      const QSizeF &frame)
{
    const double unit = unitOf(c, frame);
    bool ok = false;
    const QPointF at = toPhoto(c, frame).inverted(&ok).map(photo) * unit;
    if (!ok || !(unit > 0.0) || !isDrawn(d)) return 1e9;
    if (d.kind == Kind::Line && !d.bend.isNull())
        return LayerDrawing::Bow(d).away(at / unit) * unit;
    if (d.kind == Kind::Line) {
        const QPointF a = d.from * unit, way = d.to * unit - a, p = at - a;
        const double len2 = QPointF::dotProduct(way, way);
        const double k = std::clamp(QPointF::dotProduct(p, way) / len2, 0.0, 1.0);
        const QPointF off = p - way * k;
        return std::hypot(off.x(), off.y());
    }
    const QPointF p = at - d.box.center() * unit;
    const double hw = d.box.width() * unit / 2.0, hh = d.box.height() * unit / 2.0;
    if (d.kind == Kind::Ellipse) {
        /* Along the line from the middle: near enough to tell what was meant. */
        const double rho = std::hypot(p.x() / hw, p.y() / hh);
        if (rho < 1e-6) return -std::min(hw, hh);
        return std::hypot(p.x(), p.y()) * (1.0 - 1.0 / rho);
    }
    const double r = d.corner / 100.0 * std::min(hw, hh);
    const double x = std::abs(p.x()) - (hw - r), y = std::abs(p.y()) - (hh - r);
    return std::hypot(std::max(x, 0.0), std::max(y, 0.0)) +
           std::min(std::max(x, y), 0.0) - r;
}

/* Is that point on it, or within reach of it? One that is not filled is only its outline:
   what is inside a frame can be drawn on and clicked. */
inline bool isOn(const PixelContent &c, const Drawing &d, QPointF photo, double reach,
                 const QSizeF &frame)
{
    const double away = outside(c, d, photo, frame);
    const double edge = d.outlined || d.kind == Kind::Line
        ? d.width * unitOf(c, frame) / 2.0 : 0.0;
    const bool solid = d.kind != Kind::Line && d.filled;
    return (solid ? away : std::abs(away)) <= edge + reach;
}

} // namespace ShapeEdit

#endif // SHAPEEDIT_H
