#ifndef ITEMHANDLES_H
#define ITEMHANDLES_H

#include "Develop/Layers/shapeedit.h"
#include "Develop/toolcanvas.h"
#include "Main/global.h"
#include <QPainter>

/*
    THE HANDLES OF A TEXT OR A SHAPE. The Text tool and the Shape tool show them on what
    they have in hand (TextTool, ShapeTool), and with no tool everything that is selected
    has them (ItemPicker). "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    A TEXT has its corners, which size it, and a round one that turns it. A RECTANGLE OR AN
    ELLIPSE has its sides too. A LINE has its two ends and its middle, which bends it. A
    STROKE of paint has a text's; larger, it is thicker as well (StrokeItems).

    THEY SAY THE SAME AS THE PANEL: the outline and the shadow stay as they are, where the
    Move tool scales them with the layer. A text's corner changes the Size row, a shape's
    handles do what ShapeEdit has for them, and the round one changes Rotation.

    The arithmetic is in PHOTO PIXELS and goes from what the drag STARTED from
    (LayerTransform). The item is one as if it had the layer to itself (LayerItems::alone).
    Which handle it is, is a ShapeEdit::Handle.
*/
namespace ItemHandles {

using LayerDrawing::Drawing;
using Quad = std::array<QPointF, 4>;        // on screen, clockwise from its own top left

/* Viewport pixels. */
constexpr double kOut = 5.0;                // a border is this far off what it is round
constexpr double kReach = 11.0;             // how close to a handle grabs it
constexpr double kHalf = 4.5;
constexpr double kClickSlop = 4.0;          // less than this is a click
constexpr double kSideRoom = 44.0;          // a side this long has a handle of its own
constexpr double kStraight = 4.0;           // a line bent less than this is straight

/* ---- Where they are ---- */

struct Place {
    bool line = false;
    Quad box;                               // not of a line
    bool sides = false;                     // a text has none: it is only sized evenly
    QPointF from, middle, to;               // a line's
    bool bends = false;                     // is there room for the middle one?
};

inline Place ofText(const Quad &box)                    // and of a stroke
{
    Place p;
    p.box = box;
    return p;
}

/* A rectangle or an ellipse. box is where to have them: on its edge, or on a border. */
inline Place ofBox(const Quad &box)
{
    Place p;
    p.box = box;
    p.sides = true;
    return p;
}

inline Place ofLine(const PixelContent &c, const Drawing &d, const ToolCanvas &canvas)
{
    const QSizeF frame = canvas.frame();
    const auto [a, b] = ShapeEdit::endsOf(c, d, frame);
    Place p;
    p.line = true;
    p.from = ToolBox::viewAt(canvas, a);
    p.to = ToolBox::viewAt(canvas, b);
    p.middle = ToolBox::viewAt(canvas, ShapeEdit::middleOf(c, d, frame));
    /* One that is bent has it always, or it could not be made straight again. */
    p.bends = !d.bend.isNull() || QLineF(p.from, p.to).length() >= kSideRoom;
    return p;
}

/* Side handle k is between corners k and k + 1 (SelectionMask::Top, Right, Bottom,
   Left). */
inline QPointF sideOf(const Quad &q, int k)
{
    return (q[size_t(k)] + q[size_t((k + 1) % 4)]) / 2.0;
}

inline bool hasSide(const Place &p, int k)
{
    return p.sides &&
           QLineF(p.box[size_t(k)], p.box[size_t((k + 1) % 4)]).length() >= kSideRoom;
}

/* The one that is there, the nearest; None. Inside is not theirs to say. */
inline int at(const Place &p, QPointF view)
{
    int best = ShapeEdit::None;
    double least = kReach;
    auto tryOne = [&](int h, QPointF knob) {
        const double dist = QLineF(view, knob).length();
        if (dist <= least) { best = h; least = dist; }
    };
    if (p.line) {
        if (p.bends) tryOne(ShapeEdit::Bend, p.middle);
        tryOne(ShapeEdit::From, p.from);
        tryOne(ShapeEdit::To, p.to);                // of two on one spot, the head
        return best;
    }
    for (int i = 0; i < 4; ++i) tryOne(SelectionMask::TopLeft + i, p.box[size_t(i)]);
    for (int i = 0; i < 4; ++i)
        if (hasSide(p, i)) tryOne(SelectionMask::Top + i, sideOf(p.box, i));
    tryOne(ShapeEdit::Turn, ToolBox::turnHandle(p.box));
    return best;
}

/* The arrows go along the diagonal or across the side as drawn, whatever way it is
   turned. */
inline Qt::CursorShape cursor(const Place &p, int h, bool held)
{
    if (h == ShapeEdit::Inside) return Qt::SizeAllCursor;
    if (h == ShapeEdit::Turn || h == ShapeEdit::Bend)
        return held ? Qt::ClosedHandCursor : Qt::PointingHandCursor;
    if (p.line) return ToolBox::resizeCursor(p.to - p.from);
    if (h >= SelectionMask::TopLeft && h <= SelectionMask::BottomLeft)
        return ToolBox::resizeCursor(p.box[size_t(h)] - p.box[size_t(h ^ 2)]);
    const int side = h - SelectionMask::Top;
    return side >= 0 && side < 4
        ? ToolBox::resizeCursor(sideOf(p.box, side) - sideOf(p.box, (side + 2) % 4))
        : Qt::ArrowCursor;
}

/* The handles, not what they are on. lit = the one in hand or under the pointer. */
inline void paint(QPainter *p, const Place &at, int lit)
{
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    auto knob = [&](int h, QPointF where, bool round) {
        p->setPen(QPen(QColor(0, 0, 0, 190), 1.2));
        p->setBrush(lit == h ? G::appleBlue : QColor(255, 255, 255));
        const double r = kHalf + (round ? 0.5 : 0.0);
        if (round) p->drawEllipse(where, r, r);
        else p->drawRect(QRectF(where - QPointF(r, r), QSizeF(r * 2, r * 2)));
    };
    if (at.line) {
        if (at.bends) knob(ShapeEdit::Bend, at.middle, true);
        knob(ShapeEdit::From, at.from, true);
        knob(ShapeEdit::To, at.to, true);
    }
    else {
        const QPointF turn = ToolBox::turnHandle(at.box), top = sideOf(at.box, 0);
        p->setPen(QPen(QColor(0, 0, 0, 150), 3.0));
        p->drawLine(top, turn);
        p->setPen(QPen(QColor(255, 255, 255, 235), 1.2));
        p->drawLine(top, turn);
        knob(ShapeEdit::Turn, turn, true);
        for (int i = 0; i < 4; ++i) {
            if (hasSide(at, i)) knob(SelectionMask::Top + i, sideOf(at.box, i), false);
            knob(SelectionMask::TopLeft + i, at.box[size_t(i)], false);
        }
    }
    p->restore();
}

/* ---- What a drag does ---- */

/* A corner of a box given in ems from Drawing::at. */
inline QPointF cornerOf(const QRectF &ems, int corner)
{
    switch (corner) {
    case SelectionMask::TopLeft:     return ems.topLeft();
    case SelectionMask::TopRight:    return ems.topRight();
    case SelectionMask::BottomRight: return ems.bottomRight();
    default:                         return ems.bottomLeft();
    }
}

/*
    The text with a corner of the box `ems` dragged to `to`: larger or smaller letters, the
    opposite corner staying where it is, or the middle (Opt). The pointer is projected on
    the diagonal, as LayerTransform::scaled does it.
*/
inline PixelContent sizedText(PixelContent c, Drawing d, const QRectF &ems, int corner,
                              QPointF to, bool middle, const QSizeF &frame)
{
    const double unit = LayerTransform::unitOf(c, frame);
    bool ok = false;
    const QPointF p = LayerTransform::toPhoto(c, frame).inverted(&ok).map(to);
    if (!ok || !(unit > 0.0) || !(d.size > 0.0) || ems.isEmpty()) return c;
    const QPointF still = middle ? ems.center() : cornerOf(ems, corner ^ 2);
    const QPointF hold = d.at + still * d.size;
    const QPointF arm = (cornerOf(ems, corner) - still) * d.size;
    double f = QPointF::dotProduct(p - hold, arm) / QPointF::dotProduct(arm, arm);
    /* Never through what stays and out of the other side, nor letters under 4 photo
       pixels; and no larger than can be stored. */
    const double least = std::min(1.0, 4.0 / (d.size * unit));
    f = std::clamp(f, least, std::max(1.0, 16.0 / d.size));
    d.size *= f;
    d.at = hold - still * d.size;
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

/*
    The item with handle h dragged from one point of the view to another, or moved by its
    Inside. It goes from where the handle IS, not where the press landed near it. ems: a
    text's box, which its corners are of. Shift = in proportion, 15 or 45 degrees, bent
    evenly, or moved straight; Opt = about the middle.
*/
inline PixelContent pulled(const PixelContent &was, int h, const QRectF &ems, QPointF pressed,
                           QPointF view, Qt::KeyboardModifiers mods, const ToolCanvas &canvas)
{
    const auto now = LayerDrawing::Read(was.drawing);
    const bool stroke = was.isPaint();
    const QSizeF frame = canvas.frame();
    if ((!now && !stroke) || frame.isEmpty()) return was;
    const bool shift = mods & Qt::ShiftModifier, opt = mods & Qt::AltModifier;
    const QPointF from = ToolBox::photoAt(canvas, pressed);
    const QPointF to = ToolBox::photoAt(canvas, view), by = to - from;
    if (h == ShapeEdit::Inside) return LayerTransform::moved(was, by, shift, frame);
    if (h == ShapeEdit::Turn) return LayerTransform::rotated(was, from, to, shift, frame);
    if (stroke) {
        if (h < SelectionMask::TopLeft || h > SelectionMask::BottomLeft) return was;
        const int corner = h - SelectionMask::TopLeft;
        return LayerTransform::scaled(
            was, corner, LayerTransform::corners(was, frame)[size_t(corner)] + by, opt, frame);
    }
    const Drawing &d = *now;
    if (h == ShapeEdit::Bend)
        return ShapeEdit::bentTo(was, d, ShapeEdit::middleOf(was, d, frame) + by, shift,
                                 kStraight * ToolBox::photoPerPixel(canvas, view), frame);
    if (h == ShapeEdit::From || h == ShapeEdit::To) {
        const auto [a, b] = ShapeEdit::endsOf(was, d, frame);
        const bool head = h == ShapeEdit::To;
        const QPointF still = head ? a : b;
        QPointF end = (head ? b : a) + by;
        if (shift) end = ShapeEdit::snapped(still, end, ToolBox::across(canvas, pressed));
        return head ? ShapeEdit::lineTo(was, d, still, end, frame)
                    : ShapeEdit::lineTo(was, d, end, still, frame);
    }
    const QTransform t = ShapeEdit::toPhoto(was, frame);
    if (d.kind == LayerDrawing::Kind::Text)
        return sizedText(was, d, ems, h, t.map(d.at + cornerOf(ems, h) * d.size) + by, opt,
                         frame);
    SelectionMask::Box b;                           // in the drawing's units
    b.c = d.box.center();
    b.hw = d.box.width() / 2.0;
    b.hh = d.box.height() / 2.0;
    return ShapeEdit::resized(was, d, h, t.map(SelectionMask::handlePoint(b, h)) + by, shift,
                              opt, frame);
}

/* One drag of a handle or of the item itself, from the press to the release. */
struct Drag {
    int handle = ShapeEdit::None;
    bool moved = false;                     // or it is still a click
    PixelContent from, now;                 // the item, as on a layer of its own
    QRectF ems;                             // a text's box
    QPointF pressed;                        // viewport pixels
    QPointF by;                             // how far that is, in photo pixels

    bool isOn() const { return handle != ShapeEdit::None; }

    /* The pointer is at `view`. True = that changed the item. */
    bool to(QPointF view, Qt::KeyboardModifiers mods, const ToolCanvas &canvas)
    {
        if (!isOn() || (!moved && QLineF(view, pressed).length() < kClickSlop)) return false;
        moved = true;
        by = SelectionMask::straightened(
            ToolBox::photoAt(canvas, view) - ToolBox::photoAt(canvas, pressed),
            mods & Qt::ShiftModifier);
        const PixelContent c = pulled(from, handle, ems, pressed, view, mods, canvas);
        if (c == now) return false;
        now = c;
        return true;
    }
};

inline Drag grab(int handle, const PixelContent &item, const QRectF &ems, QPointF view)
{
    Drag d;
    d.handle = handle;
    d.from = d.now = item;
    d.ems = ems;
    d.pressed = view;
    return d;
}

} // namespace ItemHandles

#endif // ITEMHANDLES_H
