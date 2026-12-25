#ifndef ANNOTATIONSTYLE_H
#define ANNOTATIONSTYLE_H

#include "Develop/Layers/shapeedit.h"
#include <QColor>
#include <QSet>
#include <QStringList>
#include <QVariantHash>
#include <QVector>
#include <algorithm>
#include <cmath>

/*
    WHAT AN ANNOTATION LOOKS LIKE, IN A DEVELOP PRESET (DevelopPreset::annotation) and
    in Copy / Paste Settings: the rows of its panel, but not the words, nor where it is or
    how large a shape is. "Annotation Settings" under "Develop Presets" in
    notes/Documentation.md. Qt only, no widgets, so tst_annotationstyle can pin it.

    A STYLE IS PARTIAL, as a preset is: a hash that holds only what was ticked. What it
    does not hold is left as it is on whatever it is applied to.

    THE KEYS ARE A PUBLISHED FORMAT, stored in every user's settings. Add freely; to
    rename or rescale one takes a step in Develop/developschema.h.

        textFont, textFontStyle     names, as the font calls them
        textSize                    of the em
        textColor                   #rrggbb, as every color here
        textAlign                   "left" | "center" | "right"
        textLines, textLetters      percent, as the panel has them
        shapeType                   "rect" | "ellipse" | "line" | "arrow"
        shapeFilled, shapeFill      bool, color
        shapeCorner                 0 to 100
        shapeHeads                  1 or 2
        paintColor, paintSize (percent of the photo's long edge), paintFeather, paintFlow
        text... and shape...:
          Outlined, Outline, Width  bool, color; Outline and Width of a line are its own
          Shadow, ShadowStrength, ShadowSoftness, ShadowDistance
        text..., shape... and paint...:
          Opacity                   0 to 100: the layer's

    LENGTHS (Size, Width, ShadowSoftness, ShadowDistance) ARE PARTS OF THE PHOTO'S LONG
    EDGE, not pixels: a caption is as large on a photo of 12 MP as on one of 50. longEdges
    is the photo's long edges in one of a drawing's units, as in ShadowEdit.
*/
namespace AnnotationStyle {

using LayerDrawing::Drawing;
using LayerDrawing::Kind;

enum class Of { Text, Shape, Paint };
constexpr Of kAll[] = {Of::Text, Of::Shape, Of::Paint};

/* One tick in the checklist, and the keys it stands for. */
struct Leaf {
    QString key, label, tip;
    QStringList fields;
};

inline const QVector<Leaf> &leavesOf(Of what)
{
    auto t = [](const char *s) { return QObject::tr(s); };
    static const QString length = t("Kept as a part of the photo's long edge, so it looks "
                                    "the same on a photo with more or fewer pixels.");
    static const QString opacity = t("The opacity of the layer, and so of everything on it.");
    static const QString shadow = t("On or off, with its strength, softness and distance.");
    static const QVector<Leaf> text = {
        {"textFont", t("Font"), {}, {"textFont"}},
        {"textFontStyle", t("Style"), t("How bold, how wide, italic. A font that has no such "
                                        "style keeps the one it has."), {"textFontStyle"}},
        {"textSize", t("Size"), length, {"textSize"}},
        {"textColor", t("Color"), {}, {"textColor"}},
        {"textOpacity", t("Opacity"), opacity, {"textOpacity"}},
        {"textAlign", t("Align"), {}, {"textAlign"}},
        {"textOutline", t("Outline"), t("On or off, with its color and width."),
         {"textOutlined", "textOutline", "textWidth"}},
        {"textLines", t("Line spacing"), {}, {"textLines"}},
        {"textLetters", t("Letter spacing"), {}, {"textLetters"}},
        {"textShadow", t("Shadow"), shadow,
         {"textShadow", "textShadowStrength", "textShadowSoftness", "textShadowDistance"}},
    };
    static const QVector<Leaf> shape = {
        {"shapeType", t("Shape"), t("Rectangle, ellipse, line or arrow. Tick it to turn the "
                                    "shapes this is applied to into the same one."),
         {"shapeType"}},
        {"shapeFill", t("Fill"), t("On or off, with its color."),
         {"shapeFilled", "shapeFill"}},
        {"shapeOutline", t("Outline"), t("On or off, with its color. Of a line or an arrow, "
                                         "its color."), {"shapeOutlined", "shapeOutline"}},
        {"shapeOpacity", t("Opacity"), opacity, {"shapeOpacity"}},
        {"shapeWidth", t("Line width"), length, {"shapeWidth"}},
        {"shapeCorner", t("Corners"), {}, {"shapeCorner"}},
        {"shapeHeads", t("Arrowheads"), t("At one end or both."), {"shapeHeads"}},
        {"shapeShadow", t("Shadow"), shadow,
         {"shapeShadow", "shapeShadowStrength", "shapeShadowSoftness",
          "shapeShadowDistance"}},
    };
    static const QVector<Leaf> paint = {
        {"paintColor", t("Color"), t("Of the last stroke on the layer. It is what the next "
                                     "one is painted with; paint that is there keeps its "
                                     "color."), {"paintColor"}},
        {"paintBrush", t("Brush"), t("Size, feather and flow of the last stroke on the "
                                     "layer, for the next one."),
         {"paintSize", "paintFeather", "paintFlow"}},
        {"paintOpacity", t("Opacity"), opacity, {"paintOpacity"}},
    };
    return what == Of::Text ? text : what == Of::Shape ? shape : paint;
}

/* What the checklist calls its group. */
inline QString titleOf(Of what)
{
    return what == Of::Text ? QObject::tr("Text")
         : what == Of::Shape ? QObject::tr("Shapes") : QObject::tr("Paint");
}

/* ---- What is in a style ---- */

inline bool has(const QVariantHash &style, const Leaf &leaf)
{
    return std::any_of(leaf.fields.begin(), leaf.fields.end(),
                       [&style](const QString &f) { return style.contains(f); });
}

inline bool has(const QVariantHash &style, Of what)
{
    const QVector<Leaf> &all = leavesOf(what);
    return std::any_of(all.begin(), all.end(),
                       [&style](const Leaf &leaf) { return has(style, leaf); });
}

/* Only the ticked ones of it, by their Leaf::key. */
inline QVariantHash ticked(const QVariantHash &style, const QSet<QString> &keys)
{
    QVariantHash r;
    for (Of what : kAll)
        for (const Leaf &leaf : leavesOf(what)) {
            if (!keys.contains(leaf.key)) continue;
            for (const QString &f : leaf.fields)
                if (const auto it = style.constFind(f); it != style.constEnd())
                    r.insert(f, *it);
        }
    return r;
}

/* `style` with the values `now` has for what it holds. What `now` has none of stays, and
   nothing is added: a preset is never made to hold more than was ticked. */
inline QVariantHash refilled(QVariantHash style, const QVariantHash &now)
{
    for (Of what : kAll)
        for (const Leaf &leaf : leavesOf(what)) {
            if (!has(style, leaf) || !has(now, leaf)) continue;
            /* All of them: an outline that is off now has no color. */
            for (const QString &f : leaf.fields) {
                style.remove(f);
                if (const auto it = now.constFind(f); it != now.constEnd())
                    style.insert(f, *it);
            }
        }
    return style;
}

/* ---- Reading one key. False, and v as it was, when it is not there or makes no sense:
   settings can be damaged, or edited by hand. ---- */

inline bool number(const QVariantHash &style, const QString &key, double lo, double hi,
                   double &v)
{
    const auto it = style.constFind(key);
    if (it == style.constEnd()) return false;
    bool ok = false;
    const double x = it->toDouble(&ok);
    if (!ok || !std::isfinite(x)) return false;
    v = std::clamp(x, lo, hi);
    return true;
}

inline bool color(const QVariantHash &style, const QString &key, QRgb &v)
{
    const auto it = style.constFind(key);
    if (it == style.constEnd()) return false;
    const QColor c = QColor::fromString(it->toString());
    if (!c.isValid()) return false;
    v = c.rgb();
    return true;
}

inline bool flag(const QVariantHash &style, const QString &key, bool &v)
{
    const auto it = style.constFind(key);
    if (it == style.constEnd()) return false;
    v = it->toBool();
    return true;
}

inline const QStringList &typeNames()                       // by ShapeEdit::Type
{
    static const QStringList names = {"rect", "ellipse", "line", "arrow"};
    return names;
}

inline const QStringList &alignNames()                      // by LayerDrawing::Align
{
    static const QStringList names = {"left", "center", "right"};
    return names;
}

/* The ShapeEdit::Type it turns a shape into; -1 = none. */
inline int typeIn(const QVariantHash &style)
{
    return int(typeNames().indexOf(style.value("shapeType").toString()));
}

/* ---- From what is on a layer ---- */

/* All that this one has: a line has no fill, and an outline that is off no color. */
inline QVariantHash styleOf(const Drawing &d, double longEdges)
{
    const bool text = d.kind == Kind::Text, line = d.kind == Kind::Line;
    if (!text && !ShapeEdit::isShape(d)) return {};
    QVariantHash s;
    const QString pre = text ? "text" : "shape";
    auto set = [&s, &pre](const char *key, const QVariant &v) {
        s.insert(pre + QLatin1String(key), v);
    };
    auto name = [](QRgb c) { return QColor(c).name(); };
    if (text) {
        set("Font", d.font);
        set("FontStyle", d.style);
        set("Size", d.size * longEdges);
        set("Color", name(d.fill));
        set("Align", alignNames().at(int(d.align)));
        set("Lines", d.leading);
        set("Letters", d.spacing);
    }
    else {
        set("Type", typeNames().at(ShapeEdit::typeOf(d)));
        if (!line) set("Filled", d.filled);
        if (!line && d.filled) set("Fill", name(d.fill));
        if (d.kind == Kind::Rect) set("Corner", d.corner);
        if (d.heads > 0) set("Heads", d.heads);
    }
    if (!line) set("Outlined", d.outlined);
    if (line || d.outlined) {
        set("Outline", name(d.outline));
        set("Width", d.width * longEdges);
    }
    set("Shadow", d.shaded);
    if (d.shaded) {
        set("ShadowStrength", d.strength);
        set("ShadowSoftness", d.softness * longEdges);
        set("ShadowDistance", d.distance * longEdges);
    }
    return s;
}

/* size: as the brush's slider has it, in percent of the photo's long edge. */
inline QVariantHash paintStyle(QRgb color, double size, double feather, double flow)
{
    return {{"paintColor", QColor(color).name()}, {"paintSize", size},
            {"paintFeather", feather}, {"paintFlow", flow}};
}

/* Of several: the first one's for each key, and the keys they differ in. */
struct Shared {
    QVariantHash  style;
    QSet<QString> mixed;

    void add(const QVariantHash &one)
    {
        for (auto it = one.constBegin(); it != one.constEnd(); ++it) {
            const auto had = style.constFind(it.key());
            if (had == style.constEnd()) { style.insert(it.key(), it.value()); continue; }
            bool same = *had == it.value();
            if (it->typeId() == QMetaType::Double) {
                /* On a layer that is scaled the same width comes out a hair different. */
                const double a = had->toDouble(), b = it->toDouble();
                same = std::abs(a - b) <= 1e-3 * std::max(std::abs(a), std::abs(b)) + 1e-9;
            }
            if (!same) mixed.insert(it.key());
        }
    }
    bool isMixed(const Leaf &leaf) const
    {
        return std::any_of(leaf.fields.begin(), leaf.fields.end(),
                           [this](const QString &f) { return mixed.contains(f); });
    }
    /*
        Is it ticked when the checklist opens? All that says what the annotation looks
        like, what is off too: a style without an outline takes one away. Not what several
        differ in, nor an opacity nobody changed. Nor the kind of shape: a color saved
        from an arrow should not make arrows of rectangles, unless that is asked for.
    */
    bool starts(const Leaf &leaf) const
    {
        if (!has(style, leaf) || isMixed(leaf) || leaf.key == "shapeType") return false;
        return !leaf.key.endsWith("Opacity") || style.value(leaf.key).toInt() != 100;
    }
};

/* ---- Onto what is on a layer ---- */

/* What could not be done; the rest was. */
enum Trouble {
    StyleFontMissing = 1,       // the style's font is not on this computer
    OwnFontMissing   = 2,       // ...or the text's own: its letters cannot be set again
    TooLarge         = 4        // it would be too much to draw
};

/* What only the font can set again. False when the style's font is not here: the text
   then keeps its own, and its own font style. */
inline bool setLetterStyle(Drawing &d, const QVariantHash &style)
{
    bool here = true;
    QString wanted = style.value("textFontStyle").toString();
    if (style.contains("textFont")) {
        Drawing other = d;
        other.font = style.value("textFont").toString();
        here = LayerDrawing::HasFont(other);
        if (here && other.font != d.font) {
            d.font = other.font;
            d.style = LayerDrawing::StyleFor(d.font, wanted.isEmpty() ? d.style : wanted);
        }
    }
    if (here && !wanted.isEmpty() && LayerDrawing::HasFont(d) &&
        LayerDrawing::StyleFor(d.font, wanted) == wanted)
        d.style = wanted;
    if (const auto a = alignNames().indexOf(style.value("textAlign").toString()); a >= 0)
        d.align = LayerDrawing::Align(a);
    number(style, "textLines", 50.0, 300.0, d.leading);
    number(style, "textLetters", -20.0, 100.0, d.spacing);
    return here;
}

/*
    All but the letters. next = the next one's style, lengths in the photo's long edges:
    what is turned on without saying how starts as that does, as in the panel. every = for
    the next one itself, so also what is off, or what its kind has none of.
*/
inline void dressPlain(Drawing &d, const QVariantHash &style, const Drawing &next,
                       double longEdges, bool every)
{
    const bool text = d.kind == Kind::Text, line = d.kind == Kind::Line;
    const QString pre = text ? "text" : "shape";
    const bool filled = d.filled, outlined = d.outlined;
    bool on = false;
    double v = 0.0;
    if (text) {
        if (number(style, "textSize", 0.001, 1.0, v)) d.size = v / longEdges;
        color(style, "textColor", d.fill);
    }
    else if (every || !line) {
        if (flag(style, "shapeFilled", on)) {
            if (on && !d.filled) d.fill = next.fill;
            d.filled = on;
        }
        if (every || d.filled) color(style, "shapeFill", d.fill);
    }
    if ((every || !line) && flag(style, pre + "Outlined", on)) {
        if (on && !d.outlined) {
            d.outline = next.outline;
            d.width = next.width / longEdges;
        }
        d.outlined = on;
    }
    /* It has to be seen by something. */
    if (!text && !line && !d.filled && !d.outlined) {
        d.filled = filled;
        d.outlined = outlined;
    }
    if (every || line || d.outlined) {
        color(style, pre + "Outline", d.outline);
        if (number(style, pre + "Width", 1e-5, 0.2, v)) d.width = v / longEdges;
    }
    if (every || d.kind == Kind::Rect) number(style, "shapeCorner", 0.0, 100.0, d.corner);
    if (d.heads > 0 && number(style, "shapeHeads", 1.0, 2.0, v)) d.heads = int(v);

    if (flag(style, pre + "Shadow", on)) {
        if (on && !d.shaded) {
            d.strength = next.strength;
            d.softness = next.softness / longEdges;
            d.distance = next.distance / longEdges;
        }
        d.shaded = on;
    }
    if (every || d.shaded) {
        constexpr double kMost = ShadowEdit::kFarthest;
        number(style, pre + "ShadowStrength", 0.0, 100.0, d.strength);
        if (number(style, pre + "ShadowSoftness", 0.0, kMost, v)) d.softness = v / longEdges;
        if (number(style, pre + "ShadowDistance", 0.0, kMost, v)) d.distance = v / longEdges;
    }
}

/* The next one's style, whose lengths are parts of the photo's long edge. Its kind is not
   touched (typeIn). Returns Trouble. */
inline int dressNext(Drawing &next, const QVariantHash &style)
{
    const Drawing was = next;
    dressPlain(next, style, was, 1.0, /*every=*/true);
    if (next.kind != Kind::Text) return 0;
    return setLetterStyle(next, style) ? 0 : StyleFontMissing;
}

/* A text that is there, letters and all: on the GUI thread. */
inline int dressText(Drawing &d, const QVariantHash &style, const Drawing &next,
                     double longEdges)
{
    const double left = d.letters.box.left() * d.size;
    dressPlain(d, style, next, longEdges, false);
    Drawing other = d;
    int trouble = setLetterStyle(other, style) ? 0 : StyleFontMissing;
    if (other.font == d.font && other.style == d.style && other.align == d.align &&
        other.leading == d.leading && other.spacing == d.spacing)
        return trouble;
    if (!LayerDrawing::HasFont(other)) return trouble | OwnFontMissing;
    if (!LayerDrawing::MakeLetters(other)) return trouble | TooLarge;
    /* Aligned the other way within the room it has, not thrown to one side of the point
       it was started from. */
    if (other.align != d.align && !d.letters.box.isEmpty())
        other.at.rx() += left - other.letters.box.left() * other.size;
    d = other;
    return trouble;
}

/*
    A text or shape as if it had the layer to itself (LayerItems::alone), in that style.
    The same one when the style has nothing for its kind. heads = what a new arrow gets
    when the style does not say. *trouble collects Trouble.
*/
inline PixelContent dressed(const PixelContent &from, const QVariantHash &style,
                            const Drawing &next, int heads, const QSizeF &frame,
                            int *trouble = nullptr)
{
    const auto was = LayerDrawing::Read(from.drawing);
    if (!was || frame.isEmpty()) return from;
    const bool text = was->kind == Kind::Text;
    if (!has(style, text ? Of::Text : Of::Shape)) return from;
    PixelContent one = from;
    Drawing d = *was;
    if (const int type = typeIn(style); !text && type >= 0 && type != ShapeEdit::typeOf(d)) {
        double n = heads;
        number(style, "shapeHeads", 1.0, 2.0, n);
        one = ShapeEdit::madeInto(one, d, type, int(n), frame);
        const auto made = LayerDrawing::Read(one.drawing);
        if (!made) return from;
        d = *made;
    }
    const double longEdges = LayerTransform::unitOf(one, frame) /
                             std::max(frame.width(), frame.height());
    if (!(longEdges > 0.0)) return from;
    if (text) {
        const int t = dressText(d, style, next, longEdges);
        if (trouble) *trouble |= t;
    }
    else dressPlain(d, style, next, longEdges, false);
    one.drawing = LayerDrawing::ToJson(d);
    return one;
}

} // namespace AnnotationStyle

#endif // ANNOTATIONSTYLE_H
