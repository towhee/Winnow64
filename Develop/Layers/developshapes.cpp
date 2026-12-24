#include "Develop/Properties/developproperties.h"
#include "Main/mainwindow.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layerrows.h"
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

    A DRAG BESIDE THE SHAPES ADDS ONE to the selected layer, on top. With a layer of
    something else selected, or when a new layer was asked for (shapeNew), its first move
    makes one, which belongs to the same step: there is no layer until something is drawn.
    With no shape in hand (shapeFresh) the tool holds one that is only a style (freshShape).

    THE TOOL KNOWS OF ONE SHAPE, the one in hand, as if it had the layer to itself
    (LayerItems), and so does itemChangeName. Without the tool the panel's rows change
    every shape on the layer.

    THE NEXT ONE LOOKS LIKE WHAT THE PANEL SHOWS: like the selected shape, or like the
    last one that was drawn, changed or picked up (shapeStyle), which is remembered from
    one session to the next.
*/

/* ---- What there is ---- */

std::shared_ptr<const Drawing> DevelopProperties::activeShape() const
{
    const auto items = activeItems();
    const int i = itemInHand();
    if (!items || i < 0) return nullptr;
    const auto d = items->at(size_t(i)).drawing;
    return ShapeEdit::isShape(*d) ? d : nullptr;
}

/* The shape the tool and the panel are about, unless a new one is starting. */
std::shared_ptr<const Drawing> DevelopProperties::shapeInHand() const
{
    return shapeFresh || shapeNew ? nullptr : activeShape();
}

bool DevelopProperties::drawsOnActive() const
{
    return !shapeNew && activeShape();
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
/*
    Of the shape in hand, or without the tool of all there are. What is turned off is not
    in the recipe: a row that none of them has shows what it would come on with.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const Drawing &next = nextShape();
    const auto hand = shapeInHand();
    const auto items = activeItems();
    LayerRows::Values rows;
    auto add = [&](const Drawing &d) {
        LayerRows::addShape(rows, d, ShapeEdit::unitOf(activePixels(), frame));
        st.types |= 1 << ShapeEdit::typeOf(d);
        if (d.kind == LayerDrawing::Kind::Line) return;
        st.fillStays |= d.filled && !d.outlined;
        st.outlineStays |= d.outlined && !d.filled;
    };
    if (layerToolMode == LayerTool::Shape || !hand) {
        if (hand) add(*hand);
    }
    else for (const LayerDrawing::Item &item : *items)
        if (item.drawing && ShapeEdit::isShape(*item.drawing)) add(*item.drawing);
    if (!hand) {
        st.fillStays = next.filled && !next.outlined;
        st.outlineStays = next.outlined && !next.filled;
    }
    using P = ShapePanel;
    st.type = rows.value(P::Type, int(ShapeEdit::typeOf(next)));
    st.filled = rows.value(P::Filled, next.filled);
    st.outlined = rows.value(P::Outlined, next.outlined);
    st.fill = rows.value(P::Fill, QColor(next.fill));
    st.outline = rows.value(P::Outline, QColor(next.outline));
    st.width = rows.value(P::Width,
                          next.width * std::max(frame.width(), frame.height()));
    st.corner = rows.value(P::Corner, next.corner);
    st.heads = rows.value(P::Heads, shapeHeads);
    st.mixed = rows.mixed;
}

/* ---- The tool ---- */

void DevelopProperties::newShape(int type)
{
    startShape(type, true);         // New layer: one of its own, whatever is selected
}

void DevelopProperties::drawShape(int type)
{
    startShape(type, false);        // the action row
}

void DevelopProperties::startShape(int type, bool ownLayer)
{
    /* From a menu: a new shape, even with one selected. */
    if (G::isLogger) G::log("DevelopProperties::startShape", QString::number(type));
    setLayerTool(LayerTool::Off);
    setShapeType(nextShape(), type);
    setting->setValue("Develop/Shape/type", type);
    shapeFresh = true;
    shapeNew = ownLayer;
    setLayerTool(LayerTool::Shape);
    if (layerToolMode != LayerTool::Shape) shapeFresh = shapeNew = false;
}

void DevelopProperties::beginShape()
{
    /* The Shape tool was picked up: on the shape that is in hand, or for a new one. */
    nextShape();
    if (scopeHeader) scopeHeader->setCollapsed(false);      // its panel is in there
    if (shapeInHand()) {
        rememberActiveShape();
        if (shapeInHand()->kind == LayerDrawing::Kind::Line)
            hintToolUse(tr("Drag an end to size and turn it, or the middle to curve it. Drag "
                           "beside it to add another to this layer."),
                        "Develop/lineEditHintCount");
        else
            hintToolUse(tr("Drag the handles to size and turn the shape. Drag beside it to "
                           "add another to this layer."), "Develop/shapeEditHintCount");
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
    The shape as the drag has it, on a layer of its own (LayerItems). The first of a new
    one puts it on the selected layer, or makes one for it. The Layers list and the panel's
    sections follow when the drag ends (endShape), as with paint: they would hold up its
    beginning.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (currentImagePath.isEmpty() || layerToolMode != LayerTool::Shape || frame.isEmpty())
        return;
    if (fresh && !shapeOpen) {
        flushMaskAutoCommit();
        flushPropagation();
        const auto d = LayerDrawing::Read(content.drawing);
        if (!d) return;
        shapeFrom = {activeScopeIndex, itemInHand(), shapeFresh, shapeNew};
        shapeBefore = activePixels();
        shapeMadeLayer = addDrawn(content, drawsOnActive(),
                                 ShapeEdit::nameOf(ShapeEdit::typeOf(*d)));
        shapeFresh = shapeNew = false;
        shapeOpen = shapeMade = true;
    }
    EditScope *l = activeScope();
    if (!l || !shapeInHand()) return;
    if (!shapeOpen) {
        shapeOpen = true;
        shapeMade = shapeMadeLayer = false;
        shapeBefore = l->pixels;
    }
    if (const auto with = LayerItems::put(l->pixels, itemInHand(), content, frame))
        l->pixels = *with;
    if (done) endShape();
    else if (!shapeMadeLayer) syncLayerPanel();         // its numbers run along
    emit paramsChanged();
}

void DevelopProperties::endShape()
{
    /* The drag is over, or the tool was taken away from it: what is drawn is kept. */
    if (!shapeOpen) return;
    shapeOpen = false;
    const bool made = shapeMade, madeLayer = shapeMadeLayer;
    shapeMade = shapeMadeLayer = false;
    EditScope *l = activeScope();
    const auto d = activeShape();
    if (!l || !d) return;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const PixelContent one = oneItem(itemInHand());
    if (made && !frame.isEmpty() &&
        !LayerTransform::bounds(one, frame).intersects(QRectF({0, 0}, frame))) {
        /* Drawn wholly beside the photo, where nothing could be seen of it. */
        if (madeLayer) dropActiveLayer(shapeFrom.layer);
        else {
            l->pixels = shapeBefore;
            takeItem(shapeFrom.item);
        }
        shapeFresh = shapeFrom.fresh;
        shapeNew = shapeFrom.own;
        touchLayer();                            // the sidecar may have it already
        refreshScopeList();
        if (madeLayer) buildTree();
        else syncLayerPanel();
        if (G::popup)
            G::popup->showPopup(tr("That shape was beside the photo, so it was not kept."),
                                3000);
        return;
    }
    rememberActiveShape();
    if (made) {
        if (!madeLayer) nameShapes(shapeBefore);
        noteEdit(tr("New shape"), ShapeEdit::nameOf(ShapeEdit::typeOf(*d)));
        refreshScopeList();
        if (madeLayer) { buildTree(); return; }     // comes to syncLayerPanel
        syncLayerPanel();
        return;
    }
    const auto had = LayerDrawing::ReadItems(shapeBefore.drawing);
    const int i = itemInHand();
    QString value, name;
    if (had && i < int(had->size()))
        name = itemChangeName(LayerItems::alone(shapeBefore, had->at(size_t(i)), frame),
                               one, value);
    if (!name.isEmpty()) noteEdit(name, value);
    syncLayerPanel();
    showPaintThumbs();
}

/* What a layer of shapes is called: what they are, when they are all the same. */
static QString NameFor(const PixelContent &c)
{
    QString name;
    if (const auto items = LayerDrawing::ReadItems(c.drawing))
        for (const LayerDrawing::Item &item : *items) {
            if (!item.drawing) continue;
            const QString own = ShapeEdit::nameOf(ShapeEdit::typeOf(*item.drawing));
            if (!name.isEmpty() && name != own) return QObject::tr("Shapes");
            name = own;
        }
    return name;
}

void DevelopProperties::nameShapes(const PixelContent &was)
{
    /* For as long as the user has not called it something else: it held `was`. */
    const EditScope *l = activeScope();
    if (!l) return;
    const QString own = NameFor(was), now = NameFor(l->pixels);
    if (own.isEmpty() || now.isEmpty() || own == now || !isNamedAs(l->name, own)) return;
    renameActiveLayer(now);
}

QString DevelopProperties::itemChangeName(const PixelContent &was, const PixelContent &is,
                                          QString &value) const
{
    /* Of a shape, or of a text that was put somewhere else. Both are given with it as on
       a layer of its own. It goes by what is seen on the photo: where an object is on its
       layer is in its drawing, so a move changes that too, by a hair in every number. */
    const auto a = LayerDrawing::Read(was.drawing), b = LayerDrawing::Read(is.drawing);
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (was == is || !a || !b || frame.isEmpty()) return QString();
    const bool text = b->kind == LayerDrawing::Kind::Text;
    if (!text && a->bend != b->bend) {
        /* How far it turns from one end to the other. */
        const double turn = std::abs(LayerDrawing::Bow(*b).turn()) * 57.29577951308232;
        value = b->bend.isNull() ? tr("Straight")
                                 : QString::number(qRound(turn)) + QChar(0x00B0);
        return tr("Curve shape");
    }
    const QSizeF had = text ? QSizeF() : ShapeEdit::sizeOf(was, *a, frame);
    const QSizeF s = text ? QSizeF() : ShapeEdit::sizeOf(is, *b, frame);
    if (std::abs(s.width() - had.width()) > 0.05 ||
        std::abs(s.height() - had.height()) > 0.05) {
        value = b->kind == LayerDrawing::Kind::Line
            ? tr("%1 px").arg(qRound(s.width()))
            : tr("%1 x %2 px").arg(qRound(s.width())).arg(qRound(s.height()));
        return tr("Size shape");
    }
    if (std::abs(LayerTransform::wrapped(is.rotation - was.rotation)) > 0.005) {
        value = QString::number(is.rotation, 'f', 1) + QChar(0x00B0);
        return text ? tr("Rotate text") : tr("Rotate shape");
    }
    return text ? tr("Move text") : tr("Move shape");
}

void DevelopProperties::onShapeClicked(QPointF photo, double reach)
{
/*
    A click with the Shape tool: on another shape, the top one of the top layer first,
    takes that one in hand. On nothing it lets go of the one it had, so that a new one can
    be drawn where that is.
*/
    if (G::isLogger) G::log("DevelopProperties::onShapeClicked");
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (layerToolMode != LayerTool::Shape || frame.isEmpty()) return;
    const EditStack s = stackCache.value(currentImagePath);
    for (int i = int(s.scopes.size()) - 1; i > 0; --i) {
        const EditScope &l = s.scopes.at(i);
        if (!l.enabled || !l.isPixelLayer() || !l.pixels.isDrawing()) continue;
        const auto items = LayerDrawing::ReadItems(l.pixels.drawing);
        for (int k = items ? int(items->size()) - 1 : -1; k >= 0; --k) {
            const LayerDrawing::Item &item = items->at(size_t(k));
            if (!item.drawing || !ShapeEdit::isShape(*item.drawing) ||
                !ShapeEdit::isOn(LayerItems::alone(l.pixels, item, frame), *item.drawing,
                                 photo, reach, frame))
                continue;
            inHand = {currentImagePath, l.name, k};
            if (i != activeScopeIndex) {
                onScopeSelected(l.name);            // the tool comes along
                return;
            }
            shapeFresh = shapeNew = false;
            rememberActiveShape();
            syncLayerPanel();
            return;
        }
    }
    if (!shapeInHand()) return;
    shapeFresh = true;
    syncLayerPanel();
}

void DevelopProperties::onShapeDelete()
{
/*
    The shape in hand, and its layer with the last one on it. The tool stays in hand, with
    no shape: the next Delete would otherwise be the photo's.
*/
    if (layerToolMode != LayerTool::Shape) return;
    const auto d = shapeInHand();
    if (!d) {
        if (G::popup)
            G::popup->showPopup(tr("No shape is selected. Click one to select it, then "
                                   "press Delete. To delete the photo, press Esc first."),
                                4000);
        return;
    }
    if (G::isLogger) G::log("DevelopProperties::onShapeDelete");
    endShape();
    const int type = ShapeEdit::typeOf(*d);
    const auto items = activeItems();
    if (!items) return;
    if (items->size() == 1) {
        deleteScope();
        newShape(type);
        return;
    }
    EditScope *l = activeScope();
    const PixelContent was = l->pixels;
    l->pixels = LayerItems::without(was, itemInHand());
    takeItem(-1);
    shapeFresh = true;
    nameShapes(was);
    noteEdit(tr("Delete shape"), ShapeEdit::nameOf(type));
    refreshScopeList();
    syncLayerPanel();
    emit paramsChanged();
}

/* ---- Changes in the panel ---- */

void DevelopProperties::onShapeStyle(int field, const QVariant &value)
{
/*
    One of the panel's rows. With the Shape tool, for the shape in hand, or with none in
    hand only for the next one. Without it, for every shape on the layer that has such a
    row, in one step.
*/
    if (G::isLogger) G::log("DevelopProperties::onShapeStyle", QString::number(field));
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (currentImagePath.isEmpty() || frame.isEmpty()) return;
    endShape();
    const auto was = shapeInHand();
    const bool all = layerToolMode != LayerTool::Shape;
    const double longEdge = std::max(frame.width(), frame.height());
    const double px = was ? ShapeEdit::unitOf(activePixels(), frame) : longEdge;
    if (!(px > 0.0)) return;
    const bool fillColor = field == ShapePanel::Fill;
    if (!value.isValid() && !was) return;
    /* What is turned off leaves the recipe: kept for when it is turned on again. */
    if (was && value.typeId() == QMetaType::Bool && !value.toBool())
        rememberShape(*was, px / longEdge);
    if (field == ShapePanel::Heads) shapeHeads = qBound(1, value.toInt(), 2);

    QString name, text = value.toString();
    const bool on = value.toBool();
    const auto onOff = [on] { return on ? tr("On") : tr("Off"); };
    /* d is that shape, `one` it on a layer of its own, or null for the next one's style.
       False: this one has no such row, or it is so already. */
    auto change = [&](Drawing &d, PixelContent *one) {
        const bool line = d.kind == LayerDrawing::Kind::Line;
        const bool lined = line || d.outlined;
        switch (field) {
        case ShapePanel::Type: {
            const int type = value.toInt();
            name = tr("Shape");
            text = ShapeEdit::nameOf(type);
            if (!one) { setShapeType(d, type); return true; }
            if (ShapeEdit::typeOf(d) == type) return false;
            *one = ShapeEdit::madeInto(*one, d, type, shapeHeads, frame);
            d = *LayerDrawing::Read(one->drawing);
            return true;
        }
        case ShapePanel::Filled:
            name = tr("Shape fill");
            text = onOff();
            if (one && (line || d.filled == on || (!on && !d.outlined))) return false;
            d.filled = on;
            if (on) d.fill = nextShape().fill;
            return true;
        case ShapePanel::Fill:
            name = tr("Fill color");
            text = value.value<QColor>().name();
            if (one && (line || !d.filled)) return false;
            d.fill = value.value<QColor>().rgb();
            return true;
        case ShapePanel::Outlined:
            name = tr("Shape outline");
            text = onOff();
            if (one && (line || d.outlined == on || (!on && !d.filled))) return false;
            d.outlined = on;
            if (on) {
                d.outline = nextShape().outline;
                d.width = nextShape().width * longEdge / px;
            }
            return true;
        case ShapePanel::Outline:
            name = tr("Line color");
            text = value.value<QColor>().name();
            if (one && !lined) return false;
            d.outline = value.value<QColor>().rgb();
            return true;
        case ShapePanel::Width:
            name = tr("Line width");
            text = QString::number(value.toDouble(), 'f', 1) + " px";
            if (one && !lined) return false;
            d.width = qBound(0.0, value.toDouble() / px, 16.0);
            return true;
        case ShapePanel::Corner:
            name = tr("Corners");
            text = QString::number(value.toDouble(), 'f', 0);
            if (one && d.kind != LayerDrawing::Kind::Rect) return false;
            d.corner = qBound(0.0, value.toDouble(), 100.0);
            return true;
        case ShapePanel::Heads:
            name = tr("Arrowheads");
            text = shapeHeads == 2 ? tr("Both ends") : tr("One end");
            if (d.heads == 0) return false;
            d.heads = shapeHeads;
            return true;
        default:
            break;
        }
        if (one && (field == ShadowEdit::On ? d.shaded == on : !d.shaded)) {
            Drawing other = d;                          // only for the step's name
            ShadowEdit::change(other, nextShape(), field, value, px / longEdge, name, text);
            return false;
        }
        return ShadowEdit::change(d, nextShape(), field, value, px / longEdge, name, text);
    };
    if (!was) {
        Drawing d = nextShape();
        if (!change(d, nullptr)) return;
        /* Its kind is set first: rememberShape keeps only what that kind has. */
        shapeStyle = d;
        rememberShape(d, 1.0);
        syncLayerPanel();
        return;
    }

    const PixelContent before = activePixels();
    const int hand = itemInHand();
    const QString key = "layer/shape" + QString::number(field) +
                        (all ? QString() : "/" + QString::number(hand));
    if (!value.isValid()) {
        /* The colors dialog was canceled: what it did belongs to the same step. */
        if (!putColorsBack(field, !fillColor)) return;
        noteEdit(fillColor ? tr("Fill color") : tr("Line color"), tr("As they were"), key);
        syncLayerPanel();
        showPaintThumbs();
        emit paramsChanged();
        return;
    }
    if (all && (fillColor || field == ShapePanel::Outline)) {
        ShapePanel::State now;
        fillShapeState(now);
        keepColors(field, now.mixed.contains(field));
    }
    const auto with = LayerItems::changed(before, frame, [&](PixelContent &one, int i) {
        const auto it = LayerDrawing::Read(one.drawing);
        if ((!all && i != hand) || !it || !ShapeEdit::isShape(*it)) return false;
        Drawing d = *it;
        if (!change(d, &one)) return false;
        one.drawing = LayerDrawing::ToJson(d);
        return true;
    });
    if (!with || *with == before) { syncLayerPanel(); return; }
    activeScope()->pixels = *with;
    rememberActiveShape();
    if (field == ShapePanel::Type) nameShapes(before);
    noteEdit(name, text, key);
    if (field == ShapePanel::Type) refreshScopeList();
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
}
