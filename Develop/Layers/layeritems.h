#ifndef LAYERITEMS_H
#define LAYERITEMS_H

#include "Develop/Layers/layertransform.h"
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
    the angle that is left. The layer itself, what is brushed on it and the other objects
    stay as they are, to the letter.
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
    const Item item = within(layer, one, frame);
    if (!item.drawing) return std::nullopt;
    if (i < n) items[size_t(i)] = item;
    else items.push_back(item);
    layer.drawing = LayerDrawing::ToJson(items);
    if (!LayerDrawing::ReadItems(layer.drawing)) return std::nullopt;
    return layer;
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

} // namespace LayerItems

#endif // LAYERITEMS_H
