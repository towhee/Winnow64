#ifndef LAYERROWS_H
#define LAYERROWS_H

#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/shadowedit.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/Layers/shapepanel.h"
#include <QHash>
#include <QSet>

/*
    WHAT THE PANEL'S ROWS SAY of one text or shape, or of all there are on a layer: with no
    tool in hand the rows are about every one of them, and a row they differ in says
    "Mixed". "Text and Shapes" under "Layers in Develop" in notes/Documentation.md.

    Each gives only the rows it has: a line has no fill, and the color of an outline that
    is off is not in the recipe. So a filled box and one that is not differ in whether they
    are filled, and not in the color.

    The rows are the panels' own fields: DrawingPanel::Field or ShapePanel::Field, and
    ShadowEdit::Field, which are apart from both.
*/
namespace LayerRows {

using LayerDrawing::Drawing;
using LayerDrawing::Kind;

struct Values {
    QHash<int, QVariant> of;                    // the first one's, for each row
    QSet<int> mixed;                            // the rows they differ in

    void add(int row, const QVariant &v)
    {
        const auto it = of.constFind(row);
        if (it == of.constEnd()) { of.insert(row, v); return; }
        /* As near as the panel shows it: on a layer that is scaled the same width comes
           out a hair different. */
        const bool same = v.typeId() == QMetaType::Double
            ? std::abs(v.toDouble() - it->toDouble()) < 0.05 : v == *it;
        if (!same) mixed.insert(row);
    }
    bool has(int row) const { return of.contains(row); }
    /* The row's value, or `otherwise` when none has it. */
    template <class T>
    T value(int row, const T &otherwise) const
    {
        const auto it = of.constFind(row);
        return it == of.constEnd() ? otherwise : it->template value<T>();
    }
};

/* longEdges: the photo's long edges in one of the drawing's units. */
inline void addShadow(Values &v, const Drawing &d, double longEdges)
{
    v.add(ShadowEdit::On, d.shaded);
    if (!d.shaded) return;
    v.add(ShadowEdit::Strength, d.strength);
    v.add(ShadowEdit::Softness, ShadowEdit::toSlider(d.softness * longEdges));
    v.add(ShadowEdit::Distance, ShadowEdit::toSlider(d.distance * longEdges));
}

/* px: photo pixels in one of the drawing's units. */
inline void addShape(Values &v, const Drawing &d, double px)
{
    const bool line = d.kind == Kind::Line;
    v.add(ShapePanel::Type, int(ShapeEdit::typeOf(d)));
    if (!line) {
        v.add(ShapePanel::Filled, d.filled);
        v.add(ShapePanel::Outlined, d.outlined);
        if (d.filled) v.add(ShapePanel::Fill, QColor(d.fill));
    }
    if (line || d.outlined) {
        v.add(ShapePanel::Outline, QColor(d.outline));
        v.add(ShapePanel::Width, d.width * px);
    }
    if (d.kind == Kind::Rect) v.add(ShapePanel::Corner, d.corner);
    if (d.heads > 0) v.add(ShapePanel::Heads, d.heads);
}

inline void addText(Values &v, const Drawing &d, double px)
{
    v.add(DrawingPanel::Font, d.font);
    v.add(DrawingPanel::Style, d.style);
    v.add(DrawingPanel::Size, d.size * px);
    v.add(DrawingPanel::Color, QColor(d.fill));
    v.add(DrawingPanel::AlignTo, int(d.align));
    v.add(DrawingPanel::Outlined, d.outlined);
    if (d.outlined) {
        v.add(DrawingPanel::OutlineColor, QColor(d.outline));
        v.add(DrawingPanel::Width, d.width * px);
    }
    v.add(DrawingPanel::Lines, d.leading);
    v.add(DrawingPanel::Spacing, d.spacing);
}

/* What the shadow's rows show; next = what one that is off would come on with. */
inline ShadowEdit::State shadowOf(const Values &v, const Drawing &next)
{
    ShadowEdit::State st;
    st.on = v.value(ShadowEdit::On, next.shaded);
    st.strength = v.value(ShadowEdit::Strength, next.strength);
    st.softness = v.value(ShadowEdit::Softness, ShadowEdit::toSlider(next.softness));
    st.distance = v.value(ShadowEdit::Distance, ShadowEdit::toSlider(next.distance));
    st.mixed = v.mixed;
    return st;
}

} // namespace LayerRows

#endif // LAYERROWS_H
