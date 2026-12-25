#include "Develop/Properties/developproperties.h"
#include "Develop/Layers/annotationstyle.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layertool.h"
#include <algorithm>

using LayerDrawing::Drawing;

/*
    WHAT ANNOTATIONS LOOK LIKE, IN PRESETS AND COPY / PASTE SETTINGS: DevelopProperties'
    part of "Annotation Settings" under "Develop Presets" (notes/Documentation.md). The
    keys and the arithmetic are in annotationstyle.h.

    THE SAME AS CHANGING THE PANEL'S ROWS, many at once: a style goes to the texts or
    shapes those are about (rowItems: the selected ones, or all on the layer when none
    is), and the next one that is made starts with it. On another layer there is only the
    next one, and the user is told so (styleNote), since nothing on the photo changes.

    PAINT THAT IS THERE KEEPS ITS COLOR, as in the panel: the style is the brush's, for
    the next stroke. Only the layer's opacity changes what is seen.
*/

/* ---- From a layer ---- */

AnnotationStyle::Shared DevelopProperties::annotationStyle(const EditStack &s,
                                                           int scope) const
{
    AnnotationStyle::Shared r;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (scope <= 0 || scope >= s.scopes.size() || frame.isEmpty()) return r;
    const EditScope &l = s.scopes.at(scope);
    const PixelContent &c = l.pixels;
    if (!l.isPixelLayer()) return r;
    const double longEdges = LayerTransform::unitOf(c, frame) /
                             std::max(frame.width(), frame.height());
    const int opacity = qRound(l.opacity * 100.0f);

    if (c.isPaint()) {
        /* The brush may have been changed since: the last stroke says what is there. */
        LayerStrokes::List paint =
            LayerStrokes::PaintIn(LayerStrokes::FromJson(c.strokes));
        if (paint.empty() && !c.strokeAsset.isEmpty())
            if (const auto packed = LayerAssets::Strokes(currentImagePath, c.strokeAsset))
                paint = LayerStrokes::PaintIn(*packed);
        if (paint.empty())
            r.add(AnnotationStyle::paintStyle(paintColor.rgb(), layerPaint.size,
                                              layerPaint.feather, layerPaint.flow));
        else {
            const LayerStrokes::Stroke &last = paint.back();
            r.add(AnnotationStyle::paintStyle(last.color, last.size * longEdges,
                                              last.feather, last.flow));
        }
        r.style.insert("paintOpacity", opacity);
        return r;
    }

    const auto items = c.isDrawing() ? LayerDrawing::ReadItems(c.drawing) : nullptr;
    if (!items) return r;
    QVector<int> of;
    if (scope == activeScopeIndex) of = rowItems();
    if (of.isEmpty())
        for (int i = 0; i < int(items->size()); ++i) of << i;
    for (int i : std::as_const(of))
        if (i >= 0 && i < int(items->size()))
            if (const auto &d = items->at(size_t(i)).drawing)
                r.add(AnnotationStyle::styleOf(*d, longEdges));
    if (!r.style.isEmpty())
        r.style.insert(LayerDrawing::HasText(c.drawing) ? "textOpacity" : "shapeOpacity",
                       opacity);
    return r;
}

/* ---- The checklist ---- */

void DevelopProperties::addAnnotationGroups(const EditStack &s,
                                            QVector<PresetGroup> &groups) const
{
    /* Only the kinds that this photo has: on others they would be three groups nobody can
       tick. For its other layers they are greyed, with the reason
       (addAnnotationLeaves). */
    for (AnnotationStyle::Of what : AnnotationStyle::kAll) {
        bool any = false;
        for (int i = 1; i < s.scopes.size() && !any; ++i)
            any = AnnotationStyle::has(annotationStyle(s, i).style, what);
        if (!any) continue;
        PresetGroup g;
        g.title = AnnotationStyle::titleOf(what);
        for (const AnnotationStyle::Leaf &leaf : AnnotationStyle::leavesOf(what))
            g.leaves.append({leaf.key, leaf.label, false, leaf.tip});
        groups.append(g);
    }
}

void DevelopProperties::addAnnotationLeaves(const EditStack &s, int scope,
                                            PresetScope &to) const
{
    using AnnotationStyle::Of;
    const AnnotationStyle::Shared now = annotationStyle(s, scope);
    for (Of what : AnnotationStyle::kAll) {
        const bool any = AnnotationStyle::has(now.style, what);
        for (const AnnotationStyle::Leaf &leaf : AnnotationStyle::leavesOf(what)) {
            if (!any)
                to.missing.insert(leaf.key,
                    (what == Of::Text    ? tr("\"%1\" has no text. Choose a layer of text "
                                              "as the Scope.")
                     : what == Of::Shape ? tr("\"%1\" has no shapes. Choose a layer of "
                                              "shapes as the Scope.")
                                         : tr("\"%1\" is not a paint layer. Choose one as "
                                              "the Scope.")).arg(to.name));
            else if (!AnnotationStyle::has(now.style, leaf))
                to.missing.insert(leaf.key,
                                  tr("What is on \"%1\" has no such setting.").arg(to.name));
            else {
                if (now.starts(leaf)) to.changed.insert(leaf.key);
                if (now.isMixed(leaf))
                    to.tips.insert(leaf.key,
                                   tr("They differ in this. Tick it to use the first one's."));
            }
        }
    }
}

/* ---- Onto a layer ---- */

bool DevelopProperties::takesStyle(const QVariantHash &style, const PixelContent &c,
                                   const QVector<int> &of) const
{
    using AnnotationStyle::Of;
    if (c.isPaint()) return !paintFresh && style.contains("paintOpacity");
    return c.isDrawing() && !of.isEmpty() &&
           AnnotationStyle::has(style, LayerDrawing::HasText(c.drawing) ? Of::Text
                                                                        : Of::Shape);
}

int DevelopProperties::dressLayer(const QVariantHash &style, EditScope &l,
                                  const QVector<int> &of)
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (frame.isEmpty()) return 0;
    int trouble = 0;
    double opacity = 0.0;
    if (!l.pixels.isPaint()) {
        const bool text = LayerDrawing::HasText(l.pixels.drawing);
        /* As the next one will be, for what is turned on without saying how. */
        Drawing next = text ? nextText() : nextShape();
        AnnotationStyle::dressNext(next, style);
        const auto with = LayerItems::changed(l.pixels, frame,
                                              [&](PixelContent &one, int i) {
            if (!of.contains(i)) return false;
            one = AnnotationStyle::dressed(one, style, next, shapeHeads, frame, &trouble);
            return true;
        });
        if (with) l.pixels = *with;
        else trouble |= AnnotationStyle::TooLarge;
        if (AnnotationStyle::number(style, text ? "textOpacity" : "shapeOpacity",
                                    0.0, 100.0, opacity))
            l.opacity = float(opacity / 100.0);
    }
    else if (AnnotationStyle::number(style, "paintOpacity", 0.0, 100.0, opacity))
        l.opacity = float(opacity / 100.0);
    return trouble;
}

void DevelopProperties::rememberStyle(const QVariantHash &style)
{
    using AnnotationStyle::Of;
    if (AnnotationStyle::has(style, Of::Text)) {
        Drawing d = nextText();
        AnnotationStyle::dressNext(d, style);
        rememberTextStyle(d, 1.0);
    }
    if (AnnotationStyle::has(style, Of::Shape)) {
        Drawing d = nextShape();
        double heads = shapeHeads;
        AnnotationStyle::number(style, "shapeHeads", 1.0, 2.0, heads);
        shapeHeads = int(heads);
        const int type = AnnotationStyle::typeIn(style);
        setShapeType(d, type >= 0 ? type : int(ShapeEdit::typeOf(d)));
        AnnotationStyle::dressNext(d, style);
        shapeStyle = d;                 // whole: rememberShape keeps only its kind's rows
        rememberShape(d, 1.0);
    }
    if (AnnotationStyle::has(style, Of::Paint)) {
        QRgb color = paintColor.rgb();
        AnnotationStyle::color(style, "paintColor", color);
        setPaintColor(QColor(color));
        /* As far as the panel's sliders go. */
        AnnotationStyle::number(style, "paintSize", 0.1, 100.0, layerPaint.size);
        AnnotationStyle::number(style, "paintFeather", 0.0, 100.0, layerPaint.feather);
        AnnotationStyle::number(style, "paintFlow", 1.0, 100.0, layerPaint.flow);
        setting->setValue("Develop/Paint/size", layerPaint.size);
        setting->setValue("Develop/Paint/feather", layerPaint.feather);
        setting->setValue("Develop/Paint/flow", layerPaint.flow);
        if (layerToolMode == LayerTool::Paint) sendLayerBrush();
    }
}

QString DevelopProperties::styleNote(const QVariantHash &style, const PixelContent &c,
                                     bool took, int trouble)
{
/*
    What the photo does not show by itself: that the settings are for the next one, or
    that some of them could not be used. Empty = nothing to say.
*/
    using AnnotationStyle::Of;
    QStringList say;
    const bool text = AnnotationStyle::has(style, Of::Text);
    if (!took && text)
        say << tr("The next text you add will have these settings. To change a text that is "
                  "there, select it or its layer and apply them again.");
    if (!took && AnnotationStyle::has(style, Of::Shape))
        say << tr("The next shape you draw will have these settings. To change a shape that "
                  "is there, select it or its layer and apply them again.");
    if (AnnotationStyle::has(style, Of::Paint) &&
        (style.contains("paintColor") || style.contains("paintSize")))
        say << tr("The Paint brush has these settings now. Paint that is there keeps its "
                  "color.");
    else if (AnnotationStyle::has(style, Of::Paint) && !c.isPaint())
        say << tr("The opacity is for a paint layer. Select one and apply it again.");

    if (text && !(trouble & AnnotationStyle::StyleFontMissing) &&
        style.contains("textFont")) {
        Drawing d;
        d.font = style.value("textFont").toString();
        if (!LayerDrawing::HasFont(d)) trouble |= AnnotationStyle::StyleFontMissing;
    }
    if (trouble & AnnotationStyle::StyleFontMissing)
        say << tr("The font \"%1\" is not on this computer, so the font was left as it was.")
                   .arg(style.value("textFont").toString());
    if (trouble & AnnotationStyle::OwnFontMissing)
        say << tr("The font of a selected text is not on this computer. Its style, alignment "
                  "and spacing were left as they were.");
    if (trouble & AnnotationStyle::TooLarge)
        say << tr("Some of it could not be changed: it would be too large to draw.");
    return say.join(QLatin1String("\n\n"));
}
