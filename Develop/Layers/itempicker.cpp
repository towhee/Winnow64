#include "Develop/Layers/itempicker.h"
#include "Main/global.h"
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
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

/* Dark under light, as the tools draw theirs. A selected one is blue, as the handle in hand
   is, so that it differs from one the pointer is only on. */
void PaintBorder(QPainter *p, const std::array<QPointF, 4> &q, bool on)
{
    const QPolygonF box(QList<QPointF>{q[0], q[1], q[2], q[3]});
    p->setPen(QPen(QColor(0, 0, 0, on ? 170 : 110), on ? 4.0 : 3.0));
    p->drawPolygon(box);
    p->setPen(QPen(on ? G::appleBlue : QColor(255, 255, 255, 220), on ? 2.0 : 1.2));
    p->drawPolygon(box);
}

} // namespace

ItemPicker::ItemPicker(const ToolCanvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas)
{
}

void ItemPicker::setContent(const PixelContent &c, const QVector<int> &now,
                            const QVector<LayerItems::Layer> &rest)
{
    const QSizeF f = canvas.frame();
    const bool same = c == content && f == frame;
    const bool sameOthers = rest == others && f == frame;
    if (same && sameOthers && now == selected) return;
    content = c;
    if (f != frame) pointed.clear();                // of another photo
    frame = f;
    selected = now;
    const bool over = hover >= 0 || knob != ShapeEdit::None;
    if (!same) layOut();
    if (!sameOthers) {
        others = rest;
        layOutOthers();
    }
    /* What was being dragged is not selected any more: another photo, or another layer. */
    if (drag.isOn() && !isSelected(dragged)) drag = {};
    /* The pointer may be on another one now, or on none: they changed, or it is another
       layer. */
    if (over && !drag.isOn()) lookAt(pointer);
    canvas.update();
}

void ItemPicker::addItems(std::vector<One> &to, const PixelContent &layer,
                          const QString &name) const
{
    auto indexOf = [&](int place) {
        return name.isEmpty() ? place : kElsewhere + int(to.size());
    };
    if (const auto strokes = StrokeItems::read(layer)) {
        int i = 0;
        for (size_t k : StrokeItems::placesIn(*strokes)) {
            const LayerStrokes::Stroke &stroke = (*strokes)[k];
            const PixelContent alone = StrokeItems::alone(layer, stroke, frame);
            to.push_back({indexOf(i), LayerTransform::corners(alone, frame), alone, nullptr,
                          name, i, StrokeItems::pathOf(layer, stroke, frame)});
            ++i;
        }
        return;
    }
    if (!layer.isDrawing()) return;
    const auto all = LayerDrawing::ReadItems(layer.drawing);
    for (int i = 0; all && i < int(all->size()); ++i) {
        const LayerDrawing::Item &item = all->at(size_t(i));
        if (!item.drawing || LayerDrawing::Bounds(*item.drawing).isEmpty())
            continue;                               // one that cannot be read
        const PixelContent alone = LayerItems::alone(layer, item, frame);
        to.push_back({indexOf(i), LayerTransform::corners(alone, frame), alone, item.drawing,
                      name, i, {}});
    }
}

void ItemPicker::layOutOthers()
{
    elsewhere.clear();
    if (pressed >= kElsewhere) pressed = -1;
    if (frame.isEmpty()) return;
    for (const LayerItems::Layer &l : others) {
        const size_t from = elsewhere.size();
        addItems(elsewhere, l.content, l.name);
        for (size_t i = from; i < elsewhere.size(); ++i)
            elsewhere[i].chosen = l.selected.contains(elsewhere[i].place);
    }
}

bool ItemPicker::isSelected(const One &one) const
{
    return one.layer.isEmpty() ? selected.contains(one.place) : one.chosen;
}

bool ItemPicker::isSelected(int index) const
{
    const One *one = oneAt(index);
    return one && isSelected(*one);
}

void ItemPicker::layOut()
{
    const auto had = items.size();
    items.clear();
    if (content.w > 0 && !frame.isEmpty()) addItems(items, content, QString());
    if (items.size() == had) return;
    pressed = -1;
    drag = {};
}

ItemPicker::Quad ItemPicker::quadOf(const One &one) const
{
    Quad q;
    for (size_t k = 0; k < 4; ++k)
        q[k] = canvas.toView(QPointF(one.corners[k].x() / frame.width(),
                                     one.corners[k].y() / frame.height()));
    return q;
}

ItemPicker::Quad ItemPicker::border(const One &one) const
{
    return ToolBox::grown(quadOf(one), kOut);
}

int ItemPicker::itemAt(QPointF at) const
{
    /* Beside the picture, or in what the crop takes off, there is nothing to see. */
    if (canvas.onPicture && !canvas.onPicture(at)) return -1;
    const One *box = nullptr, *stroke = nullptr;
    double least = 0.0, across = 0.0;
    int within = -1;                                    // in a selected stroke's border
    const QPointF photo = ToolBox::photoAt(canvas, at);
    const double reach = kReach * ToolBox::photoPerPixel(canvas, at);
    for (const auto *some : {&elsewhere, &items})
        for (const One &one : *some) {
            const Quad q = border(one);
            if (!Holds(ToolBox::grown(q, kReach), at)) continue;
            const double area = AreaOf(q);
            if (!one.drawing) {
                if (StrokeItems::isOn(one.path, photo, reach)) {
                    stroke = &one;                      // the upper one
                    across = area;
                }
                else if (isSelected(one)) within = one.index;
                continue;
            }
            if (box && area > least) continue;          // of two as large, the upper one
            box = &one;                                 // ...and the selected layer's
            least = area;
        }
    /* Words on a wide stroke are inside it, and a stroke in a frame inside that. */
    if (stroke && (!box || across <= least)) return stroke->index;
    return box ? box->index : within;
}

int ItemPicker::textAt(QPointF at) const
{
/*
    Taking hold of a handle twice in a row is no double-click. In the text's own box it is
    one even on a handle of its own, as in the Text tool (TextTool::handleAt), or a small
    text, which the first click gave its handles, could not be opened at its ends.
*/
    const int i = itemAt(at);
    const One *one = i < 0 ? nullptr : oneAt(i);
    if (!one || !one->drawing || one->drawing->kind != LayerDrawing::Kind::Text) return -1;
    int of = -1;
    if (handleAt(at, &of) == ShapeEdit::None) return i;
    return of == i && Holds(quadOf(*one), at) ? i : -1;
}

const ItemPicker::One *ItemPicker::oneAt(int index) const
{
    for (const auto *some : {&items, &elsewhere})
        for (const One &one : *some)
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
    /* Those of the selected layer only: a handle changes one there (placed). */
    return one.layer.isEmpty() && isSelected(one) &&
           (!one.drawing || one.drawing->kind != LayerDrawing::Kind::Text ||
            !one.drawing->letters.box.isEmpty());
}

ItemHandles::Place ItemPicker::placeOf(const One &one) const
{
    if (!one.drawing) return ItemHandles::ofText(border(one));      // a stroke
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
    return one && isSelected(*one);
}

bool ItemPicker::isOnlyOne(const One &one) const
{
    return one.layer.isEmpty() && selected.size() == 1 && isSelected(one) &&
           std::none_of(elsewhere.begin(), elsewhere.end(),
                        [](const One &other) { return other.chosen; });
}

QCursor ItemPicker::cursor() const
{
    int h = knob, of = knobOf;
    if (drag.isOn()) { h = drag.handle; of = dragged; }
    else if (h == ShapeEdit::None && canMove(hover)) { h = ShapeEdit::Inside; of = hover; }
    const One *one = h == ShapeEdit::None ? nullptr : oneAt(of);
    return one ? ItemHandles::cursor(placeOf(*one), h, drag.isOn())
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

bool ItemPicker::grab(QPointF at, bool fresh)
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
    justSelected = fresh;
    drag = ItemHandles::grab(h, one->alone,
                             one->drawing ? one->drawing->letters.box : QRectF(), at);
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

bool ItemPicker::drop(bool toggle)
{
    const ItemHandles::Drag was = std::exchange(drag, {});
    if (!was.isOn()) return false;
    bool opens = false;
    if (was.moved && was.handle == ShapeEdit::Inside) emit moved(was.by, true);
    else if (was.moved) emit placed(dragged, was.now, true);
    else if (const One *one = itemAt(was.pressed) == dragged ? oneAt(dragged) : nullptr) {
        const QString layer = one->layer;           // setContent may take it away
        opens = !toggle && !justSelected && isOnlyOne(*one) &&
                textAt(was.pressed) == dragged;
        if (opens) emit opened(layer, one->place);
        else if (layer.isEmpty()) emit clicked(dragged, toggle);
        else emit clickedElsewhere(layer, one->place, toggle);
    }
    lookAt(pointer);
    canvas.update();
    return opens;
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
    const One *one = was >= 0 && itemAt(at) == was ? oneAt(was) : nullptr;
    if (!one) return;
    const QString layer = one->layer;               // setContent may take it away
    if (layer.isEmpty()) emit clicked(was, toggle);
    else emit clickedElsewhere(layer, one->place, toggle);
}

bool ItemPicker::open(QPointF at)
{
    const One *one = oneAt(textAt(at));
    if (!one) return false;
    pressed = -1;
    const QString layer = one->layer;
    emit opened(layer, one->place);         // the tool is up now, and this has nothing
    return true;
}

/* ---- Drawing ---- */

void ItemPicker::paint(QPainter *p)
{
    if (!isActive() || isPointing()) return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    auto draw = [&](const One &one) {
        const bool on = isSelected(one);
        if (!on && one.index != hover) return;
        PaintBorder(p, border(one), on);
        if (!hasHandles(one)) return;
        ItemHandles::paint(p, placeOf(one), drag.isOn() ? dragged == one.index ? drag.handle
                                                                    : ShapeEdit::None
                               : knobOf == one.index ? knob : ShapeEdit::None);
    };
    for (const One &one : elsewhere) draw(one);
    for (const One &one : items) draw(one);
    p->restore();
}

/* ---- The Select menu ---- */

void ItemPicker::point(const PixelContent &layer, const QVector<int> &places)
{
    if (places.isEmpty() && pointed.empty()) return;
    pointed.clear();
    if (!places.isEmpty() && layer.w > 0 && !frame.isEmpty()) {
        addItems(pointed, layer, QString());
        std::erase_if(pointed, [&](const One &one) { return !places.contains(one.place); });
    }
    canvas.update();
}

void ItemPicker::paintPointed(QPainter *p) const
{
    if (!isPointing()) return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    for (const One &one : pointed) PaintBorder(p, border(one), true);
    p->restore();
}
