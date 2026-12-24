#include "Develop/Properties/developproperties.h"
#include "Main/mainwindow.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shadowedit.h"
#include "Develop/Layers/shapeedit.h"
#include "Utilities/popup.h"

using LayerDrawing::Drawing;

/*
    SHAPES IN THE DEVELOP PANEL: DevelopProperties' part of rectangles, ellipses, lines
    and arrows, "Text and Shapes" under "Layers in Develop" (notes/Documentation.md). They
    are drawn and edited on the photo (ShapeTool), say what they are in the Layer panel
    (ShapePanel), and are kept here. One gesture is one History step, as with every tool.

    THERE IS NO LAYER UNTIL SOMETHING IS DRAWN. Without a shape selected the tool holds
    one that is only a style (freshShape), and the first move of a drag makes the layer,
    which belongs to the same step.

    THE NEXT ONE LOOKS LIKE WHAT THE PANEL SHOWS: like the selected shape, or like the
    last one that was drawn, changed or picked up (shapeStyle), which is remembered from
    one session to the next.
*/

/* ---- What there is ---- */

std::shared_ptr<const Drawing> DevelopProperties::activeShape() const
{
    const PixelContent c = activePixels();
    if (!c.isDrawing()) return nullptr;
    const auto d = LayerDrawing::Read(c.drawing);
    return d && ShapeEdit::isShape(*d) ? d : nullptr;
}

/* The shape the tool and the panel are about: the selected one, unless a new one is
   starting. */
std::shared_ptr<const Drawing> DevelopProperties::shapeInHand() const
{
    return shapeFresh ? nullptr : activeShape();
}

Drawing &DevelopProperties::nextShape()
{
    Drawing &d = shapeStyle;
    if (ShapeEdit::isShape(d)) return d;
    auto saved = [this](const char *key, const QVariant &otherwise) {
        return setting->value(QString("Develop/Shape/") + key, otherwise);
    };
    auto color = [&saved](const char *key, QRgb otherwise) {
        const QColor c(saved(key, QString()).toString());
        return c.isValid() ? c.rgb() : otherwise;
    };
    shapeHeads = qBound(1, saved("heads", 1).toInt(), 2);
    setShapeType(d, saved("type", int(ShapeEdit::Rectangle)).toInt());
    /* The first one ever is an outline: it shows what it is put round. */
    d.filled = saved("filled", false).toBool();
    d.fill = color("fill", 0xffffffff);
    d.outlined = saved("outlined", true).toBool() || !d.filled;
    d.outline = color("outline", 0xffffffff);
    d.width = qBound(1e-5, saved("width", 0.004).toDouble(), 0.2);
    d.corner = qBound(0.0, saved("corner", 0.0).toDouble(), 100.0);
    ShadowEdit::load(d, saved);
    return d;
}

void DevelopProperties::setShapeType(Drawing &d, int type) const
{
    using LayerDrawing::Kind;
    d.kind = type == ShapeEdit::Line || type == ShapeEdit::Arrow ? Kind::Line
           : type == ShapeEdit::Ellipse ? Kind::Ellipse : Kind::Rect;
    d.heads = type == ShapeEdit::Arrow ? shapeHeads : 0;
}

void DevelopProperties::rememberShape(const Drawing &d, double longEdges)
{
    /* longEdges: the photo's long edges in one of the drawing's units. Only what this
       kind of shape has: a line says nothing about how the next box is filled. */
    Drawing &next = nextShape();
    if (d.heads > 0) shapeHeads = d.heads;
    setShapeType(next, ShapeEdit::typeOf(d));
    const bool line = d.kind == LayerDrawing::Kind::Line;
    if (!line) {
        next.filled = d.filled;
        next.outlined = d.outlined;
        if (d.filled) next.fill = d.fill;
        if (d.kind == LayerDrawing::Kind::Rect) next.corner = d.corner;
    }
    if (line || d.outlined) {
        next.outline = d.outline;
        next.width = d.width * longEdges;
    }
    ShadowEdit::remember(next, d, longEdges);
    auto save = [this](const char *key, const QVariant &v) {
        setting->setValue(QString("Develop/Shape/") + key, v);
    };
    save("type", int(ShapeEdit::typeOf(next)));
    save("heads", shapeHeads);
    save("filled", next.filled);
    save("fill", QColor(next.fill).name());
    save("outlined", next.outlined);
    save("outline", QColor(next.outline).name());
    save("width", next.width);
    save("corner", next.corner);
    ShadowEdit::save(next, save);
}

void DevelopProperties::rememberActiveShape()
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (const auto d = activeShape(); d && !frame.isEmpty())
        rememberShape(*d, ShapeEdit::unitOf(activePixels(), frame) /
                              std::max(frame.width(), frame.height()));
}

int DevelopProperties::nextShapeType()
{
    return ShapeEdit::typeOf(nextShape());
}

PixelContent DevelopProperties::freshShape() const
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const PixelContent c = LayerTransform::freshPaint(frame);
    return frame.isEmpty() ? c : ShapeEdit::freshLike(c, shapeStyle, frame);
}

void DevelopProperties::fillShapeState(ShapePanel::State &st)
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const auto shape = shapeInHand();
    const Drawing &d = shape ? *shape : nextShape();
    st.type = ShapeEdit::typeOf(d);
    st.filled = d.filled;
    st.outlined = d.outlined;
    st.fill = QColor(d.fill);
    st.outline = QColor(d.outline);
    st.width = d.width * (shape ? ShapeEdit::unitOf(activePixels(), frame)
                                : std::max(frame.width(), frame.height()));
    st.corner = d.corner;
    st.heads = d.heads > 0 ? d.heads : shapeHeads;
    /* What is turned off is not in the recipe: it shows what it would come on with. */
    if (!shape || d.kind == LayerDrawing::Kind::Line) return;
    if (!d.filled) st.fill = QColor(nextShape().fill);
    if (!d.outlined) {
        st.outline = QColor(nextShape().outline);
        st.width = nextShape().width * std::max(frame.width(), frame.height());
    }
}

/* ---- The tool ---- */

void DevelopProperties::newShape(int type)
{
    /* From a menu: one of its own, even with a shape selected. */
    if (G::isLogger) G::log("DevelopProperties::newShape", QString::number(type));
    setLayerTool(LayerTool::Off);
    setShapeType(nextShape(), type);
    setting->setValue("Develop/Shape/type", type);
    shapeFresh = true;
    setLayerTool(LayerTool::Shape);
    if (layerToolMode != LayerTool::Shape) shapeFresh = false;
}

void DevelopProperties::beginShape()
{
    /* The Shape tool was picked up: on the shape that is selected, or for a new one. */
    nextShape();
    if (scopeHeader) scopeHeader->setCollapsed(false);      // its panel is in there
    if (shapeInHand()) {
        rememberActiveShape();
        if (shapeInHand()->kind == LayerDrawing::Kind::Line)
            hintToolUse(tr("Drag an end to size and turn it, or the middle to curve it. Drag "
                           "beside it to draw another."), "Develop/lineEditHintCount");
        else
            hintToolUse(tr("Drag the handles to size and turn the shape. Drag beside it to "
                           "draw another."), "Develop/shapeEditHintCount");
        return;
    }
    const int type = ShapeEdit::typeOf(shapeStyle);
    hintToolUse(type == ShapeEdit::Rectangle
                    ? tr("Drag on the photo to draw a rectangle. Shift makes it square.")
              : type == ShapeEdit::Ellipse
                    ? tr("Drag on the photo to draw an ellipse. Shift makes it a circle.")
              : type == ShapeEdit::Arrow
                    ? tr("Drag on the photo to draw an arrow. It points to where you let "
                         "go. Shift keeps it level, upright or at 45 degrees.")
                    : tr("Drag on the photo to draw a line. Shift keeps it level, upright or "
                         "at 45 degrees."),
                "Develop/shapeHintCount");
}

void DevelopProperties::onShaped(const PixelContent &content, bool fresh, bool done)
{
/*
    The shape as the drag has it. The first of a new one makes its layer. The Layers list
    and the panel's sections follow when the drag ends (endShape), as with paint: they
    would hold up its beginning.
*/
    if (currentImagePath.isEmpty() || layerToolMode != LayerTool::Shape) return;
    if (fresh && !shapeOpen) {
        flushMaskAutoCommit();
        flushPropagation();
        const auto d = LayerDrawing::Read(content.drawing);
        if (!d) return;
        EditScope l;
        l.kind = int(LayerKind::Pixel);
        l.name = uniqueScopeName(ShapeEdit::nameOf(ShapeEdit::typeOf(*d)));
        l.pixels = content;
        shapeFromIndex = activeScopeIndex;
        shapeFromFresh = shapeFresh;
        insertAboveActive(l);
        shapeFresh = false;
        shapeOpen = shapeMade = true;
    }
    EditScope *l = activeScope();
    /* An Undo in the middle of the drag may have left another layer here. */
    if (!l || !activeShape()) return;
    if (!shapeOpen) {
        shapeOpen = true;
        shapeMade = false;
        shapeBefore = l->pixels;
    }
    /* The drawing and where it is: anything else in the content belongs to the recipe. */
    l->pixels.drawing = content.drawing;
    l->pixels.cx = content.cx;
    l->pixels.cy = content.cy;
    l->pixels.size = content.size;
    l->pixels.rotation = content.rotation;
    if (done) endShape();
    else if (!shapeMade) syncLayerPanel();              // its numbers run along
    emit paramsChanged();
}

void DevelopProperties::endShape()
{
    /* The drag is over, or the tool was taken away from it: what is drawn is kept. */
    if (!shapeOpen) return;
    shapeOpen = false;
    const bool made = shapeMade;
    shapeMade = false;
    EditScope *l = activeScope();
    const auto d = activeShape();
    if (!l || !d) return;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (made && !frame.isEmpty() &&
        !LayerTransform::bounds(l->pixels, frame).intersects(QRectF({0, 0}, frame))) {
        /* Drawn wholly beside the photo, where nothing could be seen of it. */
        dropActiveLayer(shapeFromIndex);
        shapeFresh = shapeFromFresh;
        touchLayer();                            // the sidecar may have it already
        refreshScopeList();
        buildTree();
        if (G::popup)
            G::popup->showPopup(tr("That shape was beside the photo, so it was not kept."),
                                3000);
        return;
    }
    rememberActiveShape();
    if (made) {
        noteEdit(tr("New shape"), l->name);
        refreshScopeList();
        buildTree();                            // comes to syncLayerPanel
        return;
    }
    QString value;
    const QString name = shapeChangeName(shapeBefore, l->pixels, value);
    if (!name.isEmpty()) noteEdit(name, value);
    syncLayerPanel();
    showPaintThumbs();
}

QString DevelopProperties::shapeChangeName(const PixelContent &was, const PixelContent &is,
                                           QString &value) const
{
    const auto a = LayerDrawing::Read(was.drawing), b = LayerDrawing::Read(is.drawing);
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (was == is || !a || !b || frame.isEmpty()) return QString();
    if (was.drawing != is.drawing && a->bend != b->bend) {
        /* How far it turns from one end to the other. */
        const double turn = std::abs(LayerDrawing::Bow(*b).turn()) * 57.29577951308232;
        value = b->bend.isNull() ? tr("Straight")
                                 : QString::number(qRound(turn)) + QChar(0x00B0);
        return tr("Curve shape");
    }
    if (was.drawing != is.drawing) {
        const QSizeF s = ShapeEdit::sizeOf(is, *b, frame);
        value = b->kind == LayerDrawing::Kind::Line
            ? tr("%1 px").arg(qRound(s.width()))
            : tr("%1 x %2 px").arg(qRound(s.width())).arg(qRound(s.height()));
        return tr("Size shape");
    }
    if (was.rotation != is.rotation) {
        value = QString::number(is.rotation, 'f', 1) + QChar(0x00B0);
        return tr("Rotate layer");
    }
    return tr("Move layer");
}

void DevelopProperties::onShapeClicked(QPointF photo, double reach)
{
/*
    A click with the Shape tool: on another shape, the top one first, takes that one in
    hand. On nothing it lets go of the one it had, so that a new one can be drawn where
    that is.
*/
    if (G::isLogger) G::log("DevelopProperties::onShapeClicked");
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (layerToolMode != LayerTool::Shape || frame.isEmpty()) return;
    const EditStack s = stackCache.value(currentImagePath);
    for (int i = int(s.scopes.size()) - 1; i > 0; --i) {
        const EditScope &l = s.scopes.at(i);
        if (!l.enabled || !l.isPixelLayer() || !l.pixels.isDrawing()) continue;
        const auto d = LayerDrawing::Read(l.pixels.drawing);
        if (!d || !ShapeEdit::isShape(*d) ||
            !ShapeEdit::isOn(l.pixels, *d, photo, reach, frame))
            continue;
        shapeFresh = false;
        if (i != activeScopeIndex) {
            onScopeSelected(l.name);                // the tool comes along
            return;
        }
        rememberActiveShape();
        syncLayerPanel();
        return;
    }
    if (!shapeInHand()) return;
    shapeFresh = true;
    syncLayerPanel();
}

void DevelopProperties::onShapeDelete()
{
    /* The tool stays in hand: the next Delete would otherwise be the photo's. */
    const auto d = shapeInHand();
    if (layerToolMode != LayerTool::Shape) return;
    if (!d) {
        if (G::popup)
            G::popup->showPopup(tr("No shape is selected. Click one to select it, then "
                                   "press Delete. To delete the photo, press Esc first."),
                                4000);
        return;
    }
    const int type = ShapeEdit::typeOf(*d);
    deleteScope();
    newShape(type);
}

/* ---- Changes in the panel ---- */

void DevelopProperties::onShapeStyle(int field, const QVariant &value)
{
/*
    One of the panel's rows: for the shape in hand or selected, and for the next one.
*/
    if (G::isLogger) G::log("DevelopProperties::onShapeStyle", QString::number(field));
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (currentImagePath.isEmpty() || frame.isEmpty()) return;
    endShape();
    const auto was = shapeInHand();
    const double longEdge = std::max(frame.width(), frame.height());
    PixelContent c = activePixels();
    const double px = was ? ShapeEdit::unitOf(c, frame) : longEdge;
    if (!(px > 0.0)) return;
    Drawing d = was ? *was : nextShape();
    /* What is turned off leaves the recipe: kept for when it is turned on again. */
    if (was && value.typeId() == QMetaType::Bool && !value.toBool())
        rememberShape(d, px / longEdge);
    QString name, text = value.toString();
    const auto onOff = [&value] { return value.toBool() ? tr("On") : tr("Off"); };
    switch (field) {
    case ShapePanel::Type: {
        const int type = value.toInt();
        name = tr("Shape");
        text = ShapeEdit::nameOf(type);
        if (!was) { setShapeType(d, type); break; }
        c = ShapeEdit::madeInto(c, d, type, shapeHeads, frame);
        d = *LayerDrawing::Read(c.drawing);
        break;
    }
    case ShapePanel::Filled:
        d.filled = value.toBool();
        if (d.filled) d.fill = nextShape().fill;
        name = tr("Shape fill");
        text = onOff();
        break;
    case ShapePanel::Fill:
        d.fill = value.value<QColor>().rgb();
        name = tr("Fill color");
        text = QColor(d.fill).name();
        break;
    case ShapePanel::Outlined:
        d.outlined = value.toBool();
        if (d.outlined) {
            d.outline = nextShape().outline;
            d.width = nextShape().width * longEdge / px;
        }
        name = tr("Shape outline");
        text = onOff();
        break;
    case ShapePanel::Outline:
        d.outline = value.value<QColor>().rgb();
        name = tr("Line color");
        text = QColor(d.outline).name();
        break;
    case ShapePanel::Width:
        d.width = qBound(0.0, value.toDouble() / px, 16.0);
        name = tr("Line width");
        text = QString::number(value.toDouble(), 'f', 1) + " px";
        break;
    case ShapePanel::Corner:
        d.corner = qBound(0.0, value.toDouble(), 100.0);
        name = tr("Corners");
        text = QString::number(value.toDouble(), 'f', 0);
        break;
    case ShapePanel::Heads:
        shapeHeads = qBound(1, value.toInt(), 2);
        d.heads = shapeHeads;
        name = tr("Arrowheads");
        text = shapeHeads == 2 ? tr("Both ends") : tr("One end");
        break;
    default:
        if (!ShadowEdit::change(d, nextShape(), field, value, px / longEdge, name, text))
            return;
    }
    if (!was) {
        /* Its kind is set first: rememberShape keeps only what that kind has. */
        shapeStyle = d;
        rememberShape(d, 1.0);
        syncLayerPanel();
        return;
    }
    rememberShape(d, px / longEdge);
    c.drawing = LayerDrawing::ToJson(d);
    if (c == activePixels()) return;
    EditScope *l = activeScope();
    if (field == ShapePanel::Type) {
        const QString own = ShapeEdit::nameOf(ShapeEdit::typeOf(*was));
        if (isNamedAs(l->name, own)) {
            l->name.clear();                    // its own name is not in the way
            l->name = uniqueScopeName(text);
        }
    }
    l->pixels = c;
    noteEdit(name, text, "layer/shape" + QString::number(field));
    if (field == ShapePanel::Type) refreshScopeList();
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
}
