#ifndef TEXTHANDLES_H
#define TEXTHANDLES_H

#include "Develop/Layers/layertransform.h"
#include "Develop/toolcanvas.h"
#include "Main/global.h"
#include <QPainter>
#include <QPolygonF>

/*
    THE HANDLES OF A TEXT: a corner sizes it, the round one turns it. The Text tool shows
    them on the text in hand (TextTool), and with no tool every selected text has them
    (ItemPicker). "Text and Shapes" under "Layers in Develop" in notes/Documentation.md.

    THEY SAY THE SAME AS THE PANEL: a corner changes the Size row, so the outline and the
    shadow stay as they are, as with a shape's own handles. The Move tool scales the layer,
    those with it. The round one changes Rotation, about the middle of the letters.

    As in LayerTransform the arithmetic is in PHOTO PIXELS and goes from what the drag
    STARTED from. The text is one as if it had the layer to itself (LayerItems::alone).
*/
namespace TextHandles {

using Quad = std::array<QPointF, 4>;        // on screen, clockwise from its own top left

/* Viewport pixels. */
constexpr double kOut = 5.0;                // the handles' box is this far off the text
constexpr double kReach = 11.0;             // how close to a handle grabs it
constexpr double kHalf = 4.5;
constexpr double kClickSlop = 4.0;          // less than this is a click

/* Which one is there: a corner, Rotate or None (LayerTransform::Handle). */
inline int at(const Quad &q, QPointF p)
{
    int best = LayerTransform::None;
    double least = kReach;
    auto tryOne = [&](int h, QPointF knob) {
        const double far = QLineF(p, knob).length();
        if (far <= least) { best = h; least = far; }
    };
    for (int i = 0; i < 4; ++i) tryOne(i, q[size_t(i)]);
    tryOne(LayerTransform::Rotate, ToolBox::turnHandle(q));
    return best;
}

inline Qt::CursorShape cursor(const Quad &q, int h, bool held)
{
    if (h == LayerTransform::Rotate)
        return held ? Qt::ClosedHandCursor : Qt::PointingHandCursor;
    if (h < LayerTransform::TopLeft || h > LayerTransform::BottomLeft)
        return Qt::ArrowCursor;
    return ToolBox::resizeCursor(q[size_t(h)] - q[size_t(h ^ 2)]);
}

/* A corner of a box given in ems from Drawing::at. */
inline QPointF cornerOf(const QRectF &ems, int corner)
{
    switch (corner) {
    case LayerTransform::TopLeft:     return ems.topLeft();
    case LayerTransform::TopRight:    return ems.topRight();
    case LayerTransform::BottomRight: return ems.bottomRight();
    default:                          return ems.bottomLeft();
    }
}

/*
    The text with a corner of the box `ems` dragged to `to`: larger or smaller letters, the
    opposite corner staying where it is, or the middle (Opt). The pointer is projected on
    the diagonal, as LayerTransform::scaled does it.
*/
inline PixelContent sized(PixelContent c, const QRectF &ems, int corner, QPointF to,
                          bool middle, const QSizeF &frame)
{
    const auto was = LayerDrawing::Read(c.drawing);
    const double unit = LayerTransform::unitOf(c, frame);
    bool ok = false;
    const QPointF p = LayerTransform::toPhoto(c, frame).inverted(&ok).map(to);
    if (!was || !ok || !(unit > 0.0) || !(was->size > 0.0) || ems.isEmpty()) return c;
    LayerDrawing::Drawing d = *was;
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

/* One drag of a handle, from the press to the release. */
struct Drag {
    int handle = LayerTransform::None;
    bool moved = false;                     // or it is still a click
    PixelContent from, now;                 // the text, as on a layer of its own
    QRectF ems;                             // the box the corners are of
    QPointF pressed;                        // viewport pixels
    QPointF grabbed;                        // photo pixels

    bool isOn() const { return handle != LayerTransform::None; }

    /* The pointer is at `view`, which is `photo` on the photo. True = that changed the
       text. */
    bool to(QPointF view, QPointF photo, Qt::KeyboardModifiers mods, const QSizeF &frame)
    {
        if (!isOn() || (!moved && QLineF(view, pressed).length() < kClickSlop)) return false;
        moved = true;
        PixelContent c = from;
        if (handle == LayerTransform::Rotate)
            c = LayerTransform::rotated(from, grabbed, photo, mods & Qt::ShiftModifier,
                                        frame);
        else if (const auto d = LayerDrawing::Read(from.drawing)) {
            /* From where the corner IS, not where the press landed near it. */
            const QPointF corner = LayerTransform::toPhoto(from, frame)
                                       .map(d->at + cornerOf(ems, handle) * d->size);
            c = sized(from, ems, handle, corner + photo - grabbed,
                      mods & Qt::AltModifier, frame);
        }
        if (c == now) return false;
        now = c;
        return true;
    }
};

inline Drag grab(int handle, const PixelContent &text, const QRectF &ems, QPointF view,
                 QPointF photo)
{
    Drag d;
    d.handle = handle;
    d.from = d.now = text;
    d.ems = ems;
    d.pressed = view;
    d.grabbed = photo;
    return d;
}

/* The handles on that box, not the box itself. lit = the one in hand or under the
   pointer. */
inline void paint(QPainter *p, const Quad &q, int lit)
{
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    const QPointF knob = ToolBox::turnHandle(q), top = (q[0] + q[1]) / 2.0;
    p->setPen(QPen(QColor(0, 0, 0, 150), 3.0));
    p->drawLine(top, knob);
    p->setPen(QPen(QColor(255, 255, 255, 235), 1.2));
    p->drawLine(top, knob);
    auto fill = [lit](int h) { return lit == h ? G::appleBlue : QColor(255, 255, 255); };
    p->setPen(QPen(QColor(0, 0, 0, 190), 1.2));
    p->setBrush(fill(LayerTransform::Rotate));
    p->drawEllipse(knob, kHalf + 0.5, kHalf + 0.5);
    for (int i = 0; i < 4; ++i) {
        p->setBrush(fill(i));
        p->drawRect(QRectF(q[size_t(i)] - QPointF(kHalf, kHalf), QSizeF(kHalf * 2, kHalf * 2)));
    }
    p->restore();
}

} // namespace TextHandles

#endif // TEXTHANDLES_H
