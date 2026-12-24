#include "Develop/Layers/itempicker.h"
#include "Develop/Layers/layeritems.h"
#include "Main/global.h"
#include <QPainter>
#include <QPolygonF>
#include <cmath>
#include <utility>

namespace {

/* Viewport pixels. */
constexpr double kOut = ItemHandles::kOut;  // the border is this far outside the item
constexpr double kReach = 4.0;              // ...and a click this far off it is on it

double Dot(QPointF a, QPointF b) { return QPointF::dotProduct(a, b); }

/* Is p in the box with these corners? They are a rectangle's, turned any way. */
bool Holds(const std::array<QPointF, 4> &q, QPointF p)
{
    const QPointF x = q[1] - q[0], y = q[3] - q[0], d = p - q[0];
    const double u = Dot(d, x), v = Dot(d, y);
    return u >= 0.0 && u <= Dot(x, x) && v >= 0.0 && v <= Dot(y, y);
}

double AreaOf(const std::array<QPointF, 4> &q)
{
    return QLineF(q[0], q[1]).length() * QLineF(q[0], q[3]).length();
}

} // namespace

ItemPicker::ItemPicker(const ToolCanvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas)
{
}

void ItemPicker::setContent(const PixelContent &c, const QVector<int> &now)
{
    const QSizeF f = canvas.frame();
    if (c == content && f == frame && now == selected) return;
    const bool same = c == content && f == frame;
    content = c;
    frame = f;
    selected = now;
    const bool over = hover >= 0 || knob != ShapeEdit::None;
    if (!same) layOut();
    /* What was being dragged is not selected any more: another photo, or another layer. */
    if (drag.isOn() && !selected.contains(dragged)) drag = {};
    /* The pointer may be on another one now, or on none: they changed, or it is another
       layer. */
    if (over && !drag.isOn()) lookAt(pointer);
    canvas.update();
}

void ItemPicker::layOut()
{
    const auto had = items.size();
    items.clear();
    if (content.w > 0 && !frame.isEmpty()) {
        if (content.isDrawing()) {
            if (const auto all = LayerDrawing::ReadItems(content.drawing))
                for (int i = 0; i < int(all->size()); ++i) {
                    const LayerDrawing::Item &item = all->at(size_t(i));
                    if (!item.drawing || LayerDrawing::Bounds(*item.drawing).isEmpty())
                        continue;                   // one that cannot be read
                    const PixelContent alone = LayerItems::alone(content, item, frame);
                    items.push_back({i, LayerTransform::corners(alone, frame), alone,
                                     item.drawing});
                }
        }
        else if (content.isPaint() && !content.paintBox.isEmpty())
            items.push_back({0, LayerTransform::corners(content, frame), {}, {}});
    }
    if (items.size() == had) return;
    pressed = -1;
    drag = {};
}

ItemPicker::Quad ItemPicker::border(const One &one) const
{
    Quad q;
    for (size_t k = 0; k < 4; ++k)
        q[k] = canvas.toView(QPointF(one.corners[k].x() / frame.width(),
                                     one.corners[k].y() / frame.height()));
    return ToolBox::grown(q, kOut);
}

int ItemPicker::itemAt(QPointF at) const
{
    /* Beside the picture, or in what the crop takes off, there is nothing to see. */
    if (canvas.onPicture && !canvas.onPicture(at)) return -1;
    int best = -1;
    double least = 0.0;
    for (const One &one : items) {
        const Quad q = border(one);
        if (!Holds(ToolBox::grown(q, kReach), at)) continue;
        const double area = AreaOf(q);
        if (best >= 0 && area > least) continue;    // of two as large, the upper one
        best = one.index;
        least = area;
    }
    return best;
}

const ItemPicker::One *ItemPicker::oneAt(int index) const
{
    for (const One &one : items)
        if (one.index == index) return &one;
    return nullptr;
}

bool ItemPicker::isOn(QPointF at) const
{
    int item = -1;
    return itemAt(at) >= 0 || handleAt(at, &item) != ShapeEdit::None;
}

/* ---- The handles ---- */

bool ItemPicker::hasHandles(const One &one) const
{
    return one.drawing && selected.contains(one.index) &&
           (one.drawing->kind != LayerDrawing::Kind::Text ||
            !one.drawing->letters.box.isEmpty());
}

ItemHandles::Place ItemPicker::placeOf(const One &one) const
{
    switch (one.drawing->kind) {
    case LayerDrawing::Kind::Text: return ItemHandles::ofText(border(one));
    case LayerDrawing::Kind::Line: return ItemHandles::ofLine(one.alone, *one.drawing, canvas);
    default:                       return ItemHandles::ofBox(border(one));
    }
}

int ItemPicker::handleAt(QPointF at, int *item) const
{
    /* The upper ones first. Beside the picture too: an item at its edge has some there. */
    for (auto one = items.rbegin(); one != items.rend(); ++one) {
        if (!hasHandles(*one)) continue;
        const int h = ItemHandles::at(placeOf(*one), at);
        if (h == ShapeEdit::None) continue;
        *item = one->index;
        return h;
    }
    return ShapeEdit::None;
}

bool ItemPicker::canMove(int index) const
{
    const One *one = oneAt(index);
    return one && one->drawing && selected.contains(index);
}

QCursor ItemPicker::cursor() const
{
    int h = knob, of = knobOf;
    if (drag.isOn()) { h = drag.handle; of = dragged; }
    else if (h == ShapeEdit::None && canMove(hover)) { h = ShapeEdit::Inside; of = hover; }
    const One *one = h == ShapeEdit::None ? nullptr : oneAt(of);
    return one && one->drawing ? ItemHandles::cursor(placeOf(*one), h, drag.isOn())
                               : Qt::PointingHandCursor;
}

/* ---- Mouse ---- */

void ItemPicker::lookAt(QPointF at)
{
    knob = handleAt(at, &knobOf);
    hover = knob == ShapeEdit::None ? itemAt(at) : -1;
}

void ItemPicker::hoverAt(QPointF at)
{
    pointer = at;
    const int had = hover, hadKnob = knob, hadOf = knobOf;
    lookAt(at);
    if (hover != had || knob != hadKnob || knobOf != hadOf) canvas.update();
}

void ItemPicker::leave()
{
    if (hover < 0 && knob == ShapeEdit::None) return;
    hover = -1;
    knob = ShapeEdit::None;
    canvas.update();
}

bool ItemPicker::grab(QPointF at)
{
    pointer = at;
    int item = -1;
    int h = handleAt(at, &item);
    if (h == ShapeEdit::None && canMove(itemAt(at))) {
        h = ShapeEdit::Inside;
        item = itemAt(at);
    }
    const One *one = h == ShapeEdit::None ? nullptr : oneAt(item);
    if (!one) return false;
    dragged = item;
    drag = ItemHandles::grab(h, one->alone, one->drawing->letters.box, at);
    pressed = hover = -1;
    knob = ShapeEdit::None;
    emit grabbed();
    canvas.update();
    return true;
}

void ItemPicker::dragTo(QPointF at, Qt::KeyboardModifiers mods)
{
    pointer = at;
    /* What comes back through setContent moves the border and its handles. */
    if (!drag.to(at, mods, canvas)) return;
    if (drag.handle == ShapeEdit::Inside) { emit moved(QPointF(drag.by), false); return; }
    const PixelContent now = drag.now;              // setContent may end the drag
    emit placed(dragged, now, false);
}

void ItemPicker::drop(bool toggle)
{
    const ItemHandles::Drag was = std::exchange(drag, {});
    if (!was.isOn()) return;
    if (was.moved && was.handle == ShapeEdit::Inside) emit moved(was.by, true);
    else if (was.moved) emit placed(dragged, was.now, true);
    else if (itemAt(was.pressed) == dragged) emit clicked(dragged, toggle);
    lookAt(pointer);
    canvas.update();
}

bool ItemPicker::press(QPointF at)
{
    pressed = itemAt(at);
    return pressed >= 0;
}

void ItemPicker::release(QPointF at, bool toggle)
{
    const int was = pressed;
    pressed = -1;
    if (was >= 0 && itemAt(at) == was) emit clicked(was, toggle);
}

/* ---- Drawing ---- */

void ItemPicker::paint(QPainter *p)
{
    if (items.empty()) return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    /* Dark under light, as the tools draw theirs. A selected one is blue, as the handle
       in hand is, so that it differs from one the pointer is only on. */
    for (const One &one : items) {
        const bool on = selected.contains(one.index);
        if (!on && one.index != hover) continue;
        const Quad q = border(one);
        const QPolygonF box(QList<QPointF>{q[0], q[1], q[2], q[3]});
        p->setPen(QPen(QColor(0, 0, 0, on ? 170 : 110), on ? 4.0 : 3.0));
        p->drawPolygon(box);
        p->setPen(QPen(on ? G::appleBlue : QColor(255, 255, 255, 220), on ? 2.0 : 1.2));
        p->drawPolygon(box);
        if (!hasHandles(one)) continue;
        ItemHandles::paint(p, placeOf(one), drag.isOn() ? dragged == one.index ? drag.handle
                                                                    : ShapeEdit::None
                               : knobOf == one.index ? knob : ShapeEdit::None);
    }
    p->restore();
}
