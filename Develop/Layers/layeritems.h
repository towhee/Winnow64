#ifndef LAYERITEMS_H
#define LAYERITEMS_H

#include "Develop/Layers/layertransform.h"
#include <QVector>
#include <optional>

/*
    ONE OF SEVERAL ON A LAYER: taking a text or a shape out of its layer to work on, and
    putting it back. "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    WORKED ON AS IF IT HAD THE LAYER TO ITSELF. A layer only moves, scales and turns what
    is on it, so what an object looks like on the photo can be said as well by a layer
    with nothing else on it, which has the object's angle and lies where that takes
    (alone). The tools, their handles and the panel's numbers know only that (ShapeTool,
    TextTool, ShapeEdit, LayerTransform): one object, upright, on a turned layer.

    put is the way back: what was changed there becomes a drawing on the real layer, at
    the angle that is left. What is brushed on the layer and the other objects stay as they
    are, to the letter, and so does the layer itself but for one kind (upright).
*/
namespace LayerItems {

using LayerDrawing::Drawing;
using LayerDrawing::Item;

/* The object as a layer of its own, looking the same. Without the layer's strokes. */
inline PixelContent alone(const PixelContent &layer, const Item &item,
                          const QSizeF &frame)
{
    PixelContent one = layer;
    one.strokes.clear();
    one.strokeAsset.clear();
    if (!item.drawing || frame.isEmpty()) { one.drawing.clear(); return one; }
    one.drawing = LayerDrawing::ToJson(*item.drawing);
    if (item.turn == 0.0) return one;
    const QPointF p = LayerDrawing::PivotOf(*item.drawing);
    one.rotation = LayerTransform::wrapped(layer.rotation + item.turn);
    const QPointF off = LayerTransform::toPhoto(layer, frame).map(p) -
                        LayerTransform::toPhoto(one, frame).map(p);
    one.cx += off.x() / frame.width();
    one.cy += off.y() / frame.height();
    return one;
}

/* A layer with one object on it, wherever it lies and however it is turned and scaled, as
   an object on `layer`, looking the same. Nothing (no drawing) when it cannot be. */
inline Item within(const PixelContent &layer, const PixelContent &one,
                   const QSizeF &frame)
{
    Item item;
    const auto was = LayerDrawing::Read(one.drawing);
    const double unit = LayerTransform::unitOf(layer, frame);
    bool ok = false;
    const QTransform inv = LayerTransform::toPhoto(layer, frame).inverted(&ok);
    if (!was || !ok || !(unit > 0.0)) return item;
    Drawing d = *was;
    const double k = LayerTransform::unitOf(one, frame) / unit;
    const QPointF p = LayerDrawing::PivotOf(d);
    const QPointF to = inv.map(LayerTransform::toPhoto(one, frame).map(p));
    auto put = [&](QPointF q) { return to + (q - p) * k; };
    d.box = QRectF(put(d.box.topLeft()), put(d.box.bottomRight()));
    d.from = put(d.from);
    d.to = put(d.to);
    d.at = put(d.at);
    d.size *= k;
    d.width *= k;
    d.softness *= k;
    d.distance *= k;
    const double turn = LayerTransform::wrapped(one.rotation - layer.rotation);
    item.json = LayerDrawing::ToJson(d, turn);
    /* As it will be read: on a layer scaled down to next to nothing its numbers can be
       too large to be taken back. */
    const auto back = LayerDrawing::Read(item.json);
    if (!back || LayerDrawing::ToJson(*back, turn) != item.json) return Item();
    item.drawing = back;
    item.turn = LayerStrokes::Settled(turn);
    return item;
}

inline std::optional<PixelContent> put(PixelContent layer, int i, const PixelContent &one,
                                       const QSizeF &frame);

/*
    A layer that has its one object's angle and place as its own, as text and shapes were
    first made: the same as one made now, upright and as large as the photo, with the
    object turned on it. Reset puts a layer back as it was made, and must not take the way
    a line runs for something that was done to its layer. Not one that is brushed on: the
    strokes turn and are scaled with the layer.
*/
inline PixelContent upright(const PixelContent &layer, const QSizeF &frame)
{
    if (!layer.isDrawing() || !layer.strokes.isEmpty() || !layer.strokeAsset.isEmpty() ||
        frame.isEmpty() || !LayerDrawing::Read(layer.drawing))
        return layer;
    const PixelContent made = LayerTransform::freshPaint(frame);
    PixelContent up = layer;
    up.drawing.clear();
    up.w = made.w;
    up.h = made.h;
    up.cx = made.cx;
    up.cy = made.cy;
    up.size = made.size;
    up.rotation = made.rotation;
    return put(up, 0, layer, frame).value_or(layer);
}

/*
    The layer with object i changed to what `one` shows (see alone), or, i being how many
    there are, with that added on top. Nothing when it cannot be: the layer is full
    (LayerDrawing::kMostItems, or too much to draw), or it is one that cannot be read.
*/
inline std::optional<PixelContent> put(PixelContent layer, int i, const PixelContent &one,
                                       const QSizeF &frame)
{
    LayerDrawing::Items items;
    if (!layer.drawing.isEmpty()) {
        const auto had = LayerDrawing::ReadItems(layer.drawing);
        if (!had) return std::nullopt;
        items = *had;
    }
    const int n = int(items.size());
    if (i < 0 || i > n) return std::nullopt;
    /* Nothing was changed: not a digit of it is, either. */
    if (i < n && alone(layer, items[size_t(i)], frame) == one) return layer;
    if (const PixelContent up = upright(layer, frame); up != layer) {
        layer = up;
        items = *LayerDrawing::ReadItems(layer.drawing);
    }
    const Item item = within(layer, one, frame);
    if (!item.drawing) return std::nullopt;
    if (i < n) items[size_t(i)] = item;
    else items.push_back(item);
    layer.drawing = LayerDrawing::ToJson(items);
    if (!LayerDrawing::ReadItems(layer.drawing)) return std::nullopt;
    return layer;
}

/*
    The layer with several of its objects changed at once. change(one, i) is given each in
    turn, as alone does, and says whether it changed it. Those that cannot be read are
    left as they are. Nothing when it cannot be, as with put.
*/
template <class Change>
std::optional<PixelContent> changed(const PixelContent &from, const QSizeF &frame,
                                    Change change)
{
    const auto had = LayerDrawing::ReadItems(from.drawing);
    if (!had) return std::nullopt;
    PixelContent layer = upright(from, frame);
    LayerDrawing::Items items = *had;
    bool any = false;
    for (int i = 0; i < int(items.size()); ++i) {
        Item &item = items[size_t(i)];
        if (!item.drawing) continue;
        const PixelContent was = alone(from, item, frame);
        PixelContent one = was;
        if (!change(one, i) || one == was) continue;
        item = within(layer, one, frame);
        if (!item.drawing) return std::nullopt;
        any = true;
    }
    if (!any) return from;
    layer.drawing = LayerDrawing::ToJson(items);
    if (!LayerDrawing::ReadItems(layer.drawing)) return std::nullopt;
    return layer;
}

/*
    Which object is in hand when a layer that held `was` holds `is` (after an Undo),
    `hand` having been: the one that was changed or came back, the last of several unless
    `hand` is one of them. -1, none, when the one in hand went.
*/
inline int followed(const LayerDrawing::Items &was, const LayerDrawing::Items &is, int hand)
{
    const int n = int(was.size()), m = int(is.size()), most = std::min(n, m);
    int head = 0, tail = 0;                         // as many are the same at each end
    while (head < most && was[size_t(head)].json == is[size_t(head)].json) ++head;
    while (tail < most - head &&
           was[size_t(n - 1 - tail)].json == is[size_t(m - 1 - tail)].json)
        ++tail;
    const int end = m - tail;
    if (head < end) return n == m && hand >= head && hand < end ? hand : end - 1;
    if (hand < head) return hand;
    return hand < n - tail ? -1 : hand + m - n;
}

/* Where the objects `at` of a layer that held `was` are now that it holds `is`, after an
   Undo. Those that went are left out. */
inline QVector<int> whereNow(const LayerDrawing::Items &was, const LayerDrawing::Items &is,
                             const QVector<int> &at)
{
    if (was.size() == is.size()) return at;             // changed, but the same ones
    const bool fewer = is.size() < was.size();
    const auto &all = fewer ? was : is, &some = fewer ? is : was;
    QVector<int> now(qsizetype(was.size()), -1);
    size_t k = 0;                                       // some, in all's order
    for (size_t i = 0; i < all.size() && k < some.size(); ++i) {
        if (all[i].json != some[k].json) continue;
        now[qsizetype(fewer ? i : k)] = int(fewer ? k : i);
        ++k;
    }
    QVector<int> r;
    for (int i : at)
        if (i >= 0 && i < now.size() && now.at(i) >= 0) r << now.at(i);
    return r;
}

/* Where an annotation is (a text, a shape or a layer's paint): which scope of the stack,
   and its place on that layer. */
struct Spot {
    int scope = -1, item = -1;
    bool operator==(const Spot &) const = default;
};

/* All that can be selected on the photo, in the order drawn, the lowest layer first. Those
   on hidden layers cannot, nor what shows nothing. usable(content) = can that layer be
   worked on? */
template <class Usable>
QVector<Spot> spotsOf(const EditStack &stack, bool shapesOnly, Usable usable)
{
    QVector<Spot> all;
    for (int i = 1; i < int(stack.scopes.size()); ++i) {
        const EditScope &l = stack.scopes.at(i);
        const PixelContent &c = l.pixels;
        if (!l.enabled || !l.isPixelLayer() || !(c.isPaint() || c.isDrawing()) || !usable(c))
            continue;
        if (c.isPaint()) {
            if (!shapesOnly && !c.paintBox.isEmpty()) all.append({i, 0});
            continue;
        }
        const auto items = LayerDrawing::ReadItems(c.drawing);
        for (int k = 0; items && k < int(items->size()); ++k) {
            const auto &d = items->at(size_t(k)).drawing;
            if (d && !LayerDrawing::Bounds(*d).isEmpty() &&
                !(shapesOnly && d->kind == LayerDrawing::Kind::Text))
                all.append({i, k});
        }
    }
    return all;
}

/* A layer and what it is called. */
struct Layer {
    QString name;
    PixelContent content;
    bool operator==(const Layer &) const = default;
};

/* The layers of text that show, but for scope `but`, the lowest first: their texts can be
   clicked without selecting the layer first. usable: see spotsOf. */
template <class Usable>
QVector<Layer> textLayersOf(const EditStack &stack, int but, Usable usable)
{
    QVector<Layer> r;
    for (int i = 1; i < int(stack.scopes.size()); ++i) {
        const EditScope &l = stack.scopes.at(i);
        if (i != but && l.enabled && l.isPixelLayer() && l.pixels.isDrawing() &&
            LayerDrawing::HasText(l.pixels.drawing) && usable(l.pixels))
            r.append({l.name, l.pixels});
    }
    return r;
}

/* The one after `now`, or before it, and round again at the end. The first when `now` is
   not one of them. */
inline Spot nextOf(const QVector<Spot> &all, Spot now, bool back)
{
    const qsizetype n = all.size(), at = all.indexOf(now);
    if (n == 0) return now;
    return at < 0 ? all.first() : all.at((at + (back ? n - 1 : 1)) % n);
}

/* The layer without object i. No drawing is left when that was the only one. */
inline PixelContent without(PixelContent layer, int i)
{
    const auto had = LayerDrawing::ReadItems(layer.drawing);
    if (!had || i < 0 || i >= int(had->size())) return layer;
    LayerDrawing::Items items = *had;
    items.erase(items.begin() + i);
    layer.drawing = LayerDrawing::ToJson(items);
    return layer;
}

/* Do two layers of text or shapes lie the same way, so that an object can go from one to
   the other as it is? */
inline bool liesAs(const PixelContent &a, const PixelContent &b)
{
    return a.w == b.w && a.h == b.h && a.cx == b.cx && a.cy == b.cy && a.size == b.size &&
           a.rotation == b.rotation;
}

/*
    Two layers as one: what is on `over`, on top of what is on `under`, all of it looking
    the same. The place, and what is brushed on, are `under`'s. Nothing when it cannot be,
    as with put, or when `over` has one that cannot be read and does not lie the same way:
    where that is on the photo is not known.
*/
inline std::optional<PixelContent> joined(const PixelContent &under, const PixelContent &over,
                                          const QSizeF &frame)
{
    const auto low = LayerDrawing::ReadItems(under.drawing);
    const auto high = LayerDrawing::ReadItems(over.drawing);
    if (!low || !high || frame.isEmpty()) return std::nullopt;
    PixelContent layer = liesAs(under, over) ? under : upright(under, frame);
    const bool same = liesAs(layer, over);
    LayerDrawing::Items items = *LayerDrawing::ReadItems(layer.drawing);
    for (const Item &item : *high) {
        if (!same && !item.drawing) return std::nullopt;
        items.push_back(same ? item : within(layer, alone(over, item, frame), frame));
        if (!same && !items.back().drawing) return std::nullopt;
    }
    if (int(items.size()) > LayerDrawing::kMostItems) return std::nullopt;
    layer.drawing = LayerDrawing::ToJson(items);
    if (!LayerDrawing::ReadItems(layer.drawing)) return std::nullopt;
    return layer;
}

/*
    Which object to have in hand when a History step split a layer in two or made two one
    (Move to New Layer, Merge with Layer Below, and Undo and Redo of either), and on which
    layer: the one that went from one to the other, the top one of several. No layer (-1)
    when it was some other step.
*/
struct Went { int layer = -1, item = -1; };
inline Went regrouped(const EditStack &was, const EditStack &is)
{
    const int n = int(was.scopes.size()), m = int(is.scopes.size());
    if (std::abs(n - m) != 1) return {};
    const auto &one = n < m ? was.scopes : is.scopes;       // before the split
    const auto &two = n < m ? is.scopes : was.scopes;       // and after it
    int at = 1;
    while (at < one.size() && one.at(at).name == two.at(at).name &&
           one.at(at).pixels == two.at(at).pixels)
        ++at;
    if (at >= one.size()) return {};                        // the top one came or went
    auto itemsOf = [](const EditScope &l) {
        return l.isPixelLayer() && l.pixels.isDrawing()
            ? LayerDrawing::ReadItems(l.pixels.drawing) : nullptr;
    };
    const auto all = itemsOf(one.at(at)), low = itemsOf(two.at(at)),
               high = itemsOf(two.at(at + 1));
    if (!all || !low || !high || all->size() != low->size() + high->size()) return {};
    if (n < m) return {at + 1, int(high->size()) - 1};
    /* It went back to where it had been, or on top. */
    for (int i = int(all->size()) - 1; i >= 0; --i)
        if (all->at(size_t(i)).json == high->back().json) return {at, i};
    return {at, int(all->size()) - 1};
}

} // namespace LayerItems

#endif // LAYERITEMS_H
