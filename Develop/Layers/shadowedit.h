#ifndef SHADOWEDIT_H
#define SHADOWEDIT_H

#include "Develop/Layers/layerdrawing.h"
#include <QObject>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <cmath>

/*
    THE SHADOW OF TEXT AND SHAPES, AS THE PANEL HAS IT: the same four rows for both
    (LayerPanel), so what they mean is here and not in developtext.cpp and
    developshapes.cpp each. "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    THE SLIDERS RUN FROM 0 TO 100. Softness and Distance are lengths on the photo, 0 to a
    twentieth of its long edge, and go by the square: a caption wants a thousandth of it
    and a title over the whole photo thirty times that, and both have to be easy to set.

    longEdges is the photo's long edges in one of the drawing's units: 1 until Move scales
    the layer.
*/
namespace ShadowEdit {

using LayerDrawing::Drawing;

/* After the panels' own fields (DrawingPanel::Field, ShapePanel::Field), whose handlers
   take these too. */
enum Field { On = 100, Strength, Softness, Distance };

constexpr double kFarthest = 0.05;              // of the long edge, at 100

inline double toLength(double slider)
{
    const double v = std::clamp(slider, 0.0, 100.0) / 100.0;
    return v * v * kFarthest;
}

inline double toSlider(double length)
{
    return 100.0 * std::sqrt(std::clamp(length / kFarthest, 0.0, 1.0));
}

struct State {
    bool   on = false;
    double strength = 50.0, softness = 25.0, distance = 25.0;       // the sliders
};

/* What the rows show. One that is off is not in the recipe: they show what it would come
   on with. */
inline State stateOf(const Drawing &d, double longEdges, const Drawing &next)
{
    const Drawing &from = d.shaded ? d : next;
    const double k = d.shaded ? longEdges : 1.0;
    return {d.shaded, from.strength, toSlider(from.softness * k),
            toSlider(from.distance * k)};
}

/* What the next one starts with, after d. */
inline void remember(Drawing &next, const Drawing &d, double longEdges)
{
    next.shaded = d.shaded;
    if (!d.shaded) return;
    next.strength = d.strength;
    next.softness = d.softness * longEdges;
    next.distance = d.distance * longEdges;
}

/* Scaled with the drawing's unit: the same shadow on the photo. */
inline void rescale(Drawing &d, double k)
{
    d.softness *= k;
    d.distance *= k;
}

/* One of the rows changed. name and text are the History step's. False when it is not one
   of these. */
inline bool change(Drawing &d, const Drawing &next, int field, const QVariant &value,
                   double longEdges, QString &name, QString &text)
{
    const double v = std::clamp(value.toDouble(), 0.0, 100.0);
    text = QString::number(v, 'f', 0);
    switch (field) {
    case On:
        d.shaded = value.toBool();
        if (d.shaded && longEdges > 0.0) {
            d.strength = next.strength;
            d.softness = next.softness / longEdges;
            d.distance = next.distance / longEdges;
        }
        name = QObject::tr("Shadow");
        text = d.shaded ? QObject::tr("On") : QObject::tr("Off");
        return true;
    case Strength:
        d.strength = v;
        name = QObject::tr("Shadow strength");
        return true;
    case Softness:
        if (longEdges > 0.0) d.softness = toLength(v) / longEdges;
        name = QObject::tr("Shadow softness");
        return true;
    case Distance:
        if (longEdges > 0.0) d.distance = toLength(v) / longEdges;
        name = QObject::tr("Shadow distance");
        return true;
    default: return false;
    }
}

/* ---- From one session to the next: get(key, otherwise) and set(key, value) ---- */

template <class Get>
void load(Drawing &d, Get get)
{
    d.shaded = get("shadow", false).toBool();
    d.strength = std::clamp(get("strength", d.strength).toDouble(), 0.0, 100.0);
    d.softness = std::clamp(get("softness", d.softness).toDouble(), 0.0, kFarthest);
    d.distance = std::clamp(get("distance", d.distance).toDouble(), 0.0, kFarthest);
}

template <class Set>
void save(const Drawing &d, Set set)
{
    set("shadow", d.shaded);
    set("strength", d.strength);
    set("softness", d.softness);
    set("distance", d.distance);
}

} // namespace ShadowEdit

#endif // SHADOWEDIT_H
