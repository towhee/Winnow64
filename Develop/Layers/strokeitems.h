#ifndef STROKEITEMS_H
#define STROKEITEMS_H

#include "Develop/Layers/layertransform.h"
#include <QVector>
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

/*
    ONE OF THE STROKES ON A PAINT LAYER: taking it out to work on, and putting it back, as
    LayerItems does with a text or a shape. "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    ONLY WHAT WAS PAINTED IS AN ITEM. A stroke is known by its place among the Paint
    strokes. What was erased and restored is in the same list and belongs to the layer: it
    keeps its place in the list and on the photo when a stroke is moved.

    WORKED ON AS IF IT HAD THE LAYER TO ITSELF (alone): a layer with that stroke on it and
    nothing else, turned as the stroke is, so LayerTransform moves, scales and turns it.
    What that did is then worked into the stroke's points and size (changed).

    Everything here takes the strokes of the whole layer, those in the .wlayers file too
    (DevelopProperties::strokesOf). What is changed is all in the recipe afterwards, and is
    packed again when it is long.
*/
namespace StrokeItems {

using LayerStrokes::Do;
using LayerStrokes::List;
using LayerStrokes::Stroke;

/* The panel's rows of a stroke. */
enum Field { Color, Size, Feather, Flow };

/* The strokes of a paint layer that has them all in the recipe. Null when it has not, or
   when one of them is not known to this build: it would be lost with the first change. */
inline std::shared_ptr<const List> read(const PixelContent &c)
{
    if (!c.isPaint() || !c.strokeAsset.isEmpty()) return nullptr;
    auto list = std::make_shared<const List>(LayerStrokes::FromJson(c.strokes));
    return qsizetype(list->size()) == LayerStrokes::ArrayOf(c.strokes).size() ? list
                                                                              : nullptr;
}

/* Where in the list the painted ones are. */
inline std::vector<size_t> placesIn(const List &strokes)
{
    std::vector<size_t> at;
    for (size_t k = 0; k < strokes.size(); ++k)
        if (strokes[k].what == Do::Paint) at.push_back(k);
    return at;
}

inline int countIn(const List &strokes)
{
    return int(placesIn(strokes).size());
}

/* The layer with these strokes in place of its own. */
inline PixelContent withStrokes(PixelContent layer, const List &strokes)
{
    layer.strokeAsset.clear();
    layer.strokes = strokes.empty() ? QString()
                                    : LayerStrokes::ToJson(LayerStrokes::ToArray(strokes));
    layer.paintBox = LayerTransform::paintedBox(layer, strokes);
    return layer;
}

/* From the strokes' own coordinates to the photo. */
inline QTransform toPhoto(const PixelContent &c, const QSizeF &frame)
{
    return QTransform::fromScale(c.w, c.h) *
           PixelLayer::toOriented(c, frame.width(), frame.height());
}

inline PixelContent alone(const PixelContent &layer, const Stroke &stroke,
                          const QSizeF &frame)
{
    PixelContent one = layer;
    Stroke s = stroke;
    if (stroke.turn != 0.0) {
        one.rotation = LayerTransform::wrapped(layer.rotation + stroke.turn);
        const QTransform t = toPhoto(layer, frame) * toPhoto(one, frame).inverted();
        for (QPointF &p : s.pts) p = t.map(p);
        s.turn = 0.0;
    }
    return withStrokes(one, {s});
}

/* The way back: the stroke on `layer` that looks as `one` does. */
inline std::optional<Stroke> within(const PixelContent &layer, const PixelContent &one,
                                    const QSizeF &frame)
{
    const List only = LayerStrokes::FromJson(one.strokes);
    const double unit = LayerTransform::unitOf(layer, frame);
    bool ok = false;
    const QTransform inv = toPhoto(layer, frame).inverted(&ok);
    if (only.size() != 1 || !ok || !(unit > 0.0)) return std::nullopt;
    Stroke s = only.front();
    const QTransform t = toPhoto(one, frame) * inv;
    for (QPointF &p : s.pts) {
        const QPointF q = t.map(p);
        p = QPointF(LayerStrokes::Settled(q.x()), LayerStrokes::Settled(q.y()));
    }
    s.size *= LayerTransform::unitOf(one, frame) / unit;
    s.turn = LayerStrokes::Settled(LayerTransform::wrapped(one.rotation - layer.rotation));
    return s;
}

/*
    The layer with its painted strokes changed. change(one, i) is given each in turn, as
    alone does, and says whether it changed it. The others stay as they are to the digit,
    and so does the layer when none was changed. Nothing when it cannot be.
*/
template <class Change>
std::optional<PixelContent> changed(const PixelContent &from, const List &strokes,
                                    const QSizeF &frame, Change change)
{
    if (frame.isEmpty()) return std::nullopt;
    List now = strokes;
    bool any = false;
    int i = 0;
    for (size_t k : placesIn(strokes)) {
        const PixelContent was = alone(from, strokes[k], frame);
        PixelContent one = was;
        if (!change(one, i++) || one == was) continue;
        const auto s = within(from, one, frame);
        if (!s) return std::nullopt;
        now[k] = *s;
        any = true;
    }
    return any ? withStrokes(from, now) : from;
}

/* The layer with the color or the brush of strokes `of` changed: change(stroke, i). */
template <class Change>
PixelContent restyled(const PixelContent &from, const List &strokes, const QVector<int> &of,
                      Change change)
{
    List now = strokes;
    int i = 0;
    for (size_t k : placesIn(strokes)) {
        if (of.contains(i)) change(now[k], i);
        ++i;
    }
    return now == strokes ? from : withStrokes(from, now);
}

/* The layer without strokes `of`. */
inline PixelContent without(const PixelContent &from, const List &strokes,
                            const QVector<int> &of)
{
    const std::vector<size_t> places = placesIn(strokes);
    List left;
    size_t next = 0;
    for (size_t k = 0; k < strokes.size(); ++k) {
        const bool painted = next < places.size() && places[next] == k;
        if (painted && of.contains(int(next++))) continue;
        left.push_back(strokes[k]);
    }
    return withStrokes(from, left);
}

/* Where strokes `at` of a layer that held `was` are now that it holds `is`, after an
   Undo. Those that went are left out. */
inline QVector<int> whereNow(const List &was, const List &is, const QVector<int> &at)
{
    const std::vector<size_t> a = placesIn(was), b = placesIn(is);
    if (a.size() == b.size()) return at;                // changed, but the same ones
    const bool fewer = b.size() < a.size();
    const size_t n = fewer ? a.size() : b.size(), m = fewer ? b.size() : a.size();
    QVector<int> now(qsizetype(a.size()), -1);
    size_t k = 0;                                       // in the shorter one
    for (size_t i = 0; i < n && k < m; ++i) {
        const size_t from = fewer ? i : k, to = fewer ? k : i;
        if (!(was[a[from]] == is[b[to]])) continue;
        now[qsizetype(from)] = int(to);
        ++k;
    }
    QVector<int> r;
    for (int i : at)
        if (i >= 0 && i < now.size() && now.at(i) >= 0) r << now.at(i);
    return r;
}

/* ---- Where it is on the photo ---- */

/* The way the brush went, and half its width, in photo pixels. */
struct Path {
    std::vector<QPointF> pts;
    double radius = 0.0;
};

inline Path pathOf(const PixelContent &layer, const Stroke &stroke, const QSizeF &frame)
{
    Path path;
    const QTransform t = toPhoto(layer, frame);
    path.pts.reserve(stroke.pts.size());
    for (const QPointF &p : stroke.pts) path.pts.push_back(t.map(p));
    path.radius = stroke.size / 200.0 * LayerTransform::unitOf(layer, frame);
    return path;
}

/* Is p on the paint, or no further than `reach` from it? A bend that is painted round is
   not all paint, so its box does not say. */
inline bool isOn(const Path &path, QPointF p, double reach)
{
    if (path.pts.empty()) return false;
    const double r = path.radius + reach, r2 = r * r;
    auto touches = [&](QPointF q) { return QPointF::dotProduct(p - q, p - q) <= r2; };
    if (touches(path.pts.front())) return true;
    for (size_t i = 1; i < path.pts.size(); ++i) {
        const QPointF a = path.pts[i - 1], along = path.pts[i] - a;
        const double len2 = QPointF::dotProduct(along, along);
        const double t = len2 > 0.0
            ? std::clamp(QPointF::dotProduct(p - a, along) / len2, 0.0, 1.0) : 0.0;
        if (touches(a + along * t)) return true;
    }
    return false;
}

} // namespace StrokeItems

#endif // STROKEITEMS_H
