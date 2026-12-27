#include "Develop/Properties/developproperties.h"
#include "Main/mainwindow.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/History/develophistory.h"
#include "Develop/History/historystore.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/textbox.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layerdrawing.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layerrows.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/workingimagecache.h"
#include "Develop/artblur.h"            // the scale of Blur's Amount
#include "Utilities/versionkey.h"
#include "Metadata/versions.h"
#include "Utilities/fileops.h"
#include "Utilities/popup.h"

/*
    PIXEL LAYERS IN THE DEVELOP PANEL: DevelopProperties' part of "Layers in Develop"
    (notes/Documentation.md). The recipe is here, as for every scope; the canvas tool
    (LayerTool) and the panel (LayerPanel) only report gestures, and MW (mwlayers.cpp) does
    what needs a file, a render or a thread: pasting, matching, baking, cleaning up.

    ONE GESTURE, ONE HISTORY STEP. A drag writes the recipe and re-renders on every move,
    and is recorded when the button comes up. So an undo takes back a whole move or a whole
    eraser stroke, and the sidecar is not written mid-drag.
*/

namespace {

/* Is b's mask still the one a is a copy of? */
bool sameSubmasks(const EditScope &a, const EditScope &b)
{
    if (a.components.size() != b.components.size() || a.inverted != b.inverted) return false;
    for (int i = 0; i < a.components.size(); ++i) {
        const MaskComponent &x = a.components.at(i), &y = b.components.at(i);
        if (x.tool != y.tool || x.op != y.op || x.enabled != y.enabled ||
            x.inverted != y.inverted || x.feather != y.feather || x.edge != y.edge ||
            x.paramsJson != y.paramsJson)
            return false;
    }
    return true;
}

} // namespace

QString DevelopProperties::activeLayerName() const
{
    return currentScopeNames().value(activeScopeIndex);
}

bool DevelopProperties::activeIsPixelLayer() const
{
    const auto it = stackCache.constFind(currentImagePath);
    if (currentImagePath.isEmpty() || it == stackCache.constEnd()) return false;
    return activeScopeIndex > 0 && activeScopeIndex < it->scopes.size() &&
           it->scopes.at(activeScopeIndex).isPixelLayer();
}

PixelContent DevelopProperties::activePixels() const
{
    return activeIsPixelLayer()
        ? stackCache.value(currentImagePath).scopes.at(activeScopeIndex).pixels
        : PixelContent();
}

QVector<PixelContent> DevelopProperties::pixelLayers() const
{
    QVector<PixelContent> r;
    const EditStack s = stackCache.value(currentImagePath);
    for (const EditScope &l : s.scopes) if (l.isPixelLayer()) r << l.pixels;
    return r;
}

QString DevelopProperties::pixelLayerOnlyNote() const
{
    if (!activeIsPixelLayer() || otherSelectedPaths().isEmpty()) return QString();
    return tr(" It went to the selected layer only, not to the other selected images.");
}

/* ---- What is drawn on the selected layer, and which of it is in hand ---- */

std::shared_ptr<const LayerDrawing::Items> DevelopProperties::activeItems() const
{
    const PixelContent c = activePixels();
    return c.isDrawing() ? LayerDrawing::ReadItems(c.drawing) : nullptr;
}

bool DevelopProperties::activeHasText() const
{
    return itemInHand() >= 0 && LayerDrawing::HasText(activePixels().drawing);
}

int DevelopProperties::itemInHand() const
{
    const auto items = activeItems();
    if (!items) return -1;
    const bool text = LayerDrawing::HasText(activePixels().drawing);
    const int n = int(items->size());
    auto fits = [&](int i) {
        const auto &d = items->at(size_t(i)).drawing;
        return d && (d->kind == LayerDrawing::Kind::Text) == text;
    };
    if (const QVector<int> chosen = selectedItems(); !chosen.isEmpty() && fits(chosen.last()))
        return chosen.last();
    if (inHand.at >= 0 && inHand.at < n && inHand.path == currentImagePath &&
        inHand.layer == activeLayerName() && fits(inHand.at))
        return inHand.at;
    for (int k = 0; k < n; ++k)
        if (const int i = text ? k : n - 1 - k; fits(i)) return i;
    return -1;
}

void DevelopProperties::takeItem(int i)
{
    inHand = {currentImagePath, activeLayerName(), i};
}

bool DevelopProperties::oneIsInHand() const
{
    return layerToolMode == LayerTool::Shape ? shapeInHand() && heldShapes().isEmpty()
         : layerToolMode == LayerTool::Text ? !textFresh && activeText()
         : activeItems() && selectedItems().size() == 1;
}

PixelContent DevelopProperties::oneItem(int i) const
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const PixelContent c = activePixels();
    const auto items = activeItems();
    if (const auto strokes = frame.isEmpty() ? nullptr : strokesOf(c)) {
        const std::vector<size_t> places = StrokeItems::placesIn(*strokes);
        return i < 0 || i >= int(places.size())
            ? c : StrokeItems::alone(c, (*strokes)[places[size_t(i)]], frame);
    }
    if (!items || i < 0 || i >= int(items->size()) || frame.isEmpty()) return c;
    return LayerItems::alone(c, items->at(size_t(i)), frame);
}

PixelContent DevelopProperties::placedContent() const
{
    /* The one in hand, or the only one there is: a line's rotation is the way it runs.
       Of several without their tool, the layer. A stroke only when it is selected: Scale
       is the layer's. */
    if (const QVector<int> of = selectedItems(); of.size() == 1 && activePixels().isPaint())
        return oneItem(of.first());
    const auto items = activeItems();
    return items && (oneIsInHand() || items->size() == 1) ? oneItem(itemInHand())
                                                          : activePixels();
}

bool DevelopProperties::addDrawn(const PixelContent &one, bool here, const QString &name)
{
/*
    A new text or shape, taken in hand: on top of the selected layer (here), or on a layer
    of its own above it, called `name`. True when it made a layer. One that the selected
    layer cannot take gets its own too, and the user is told why.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (EditScope *l = activeScope(); here && l) {
        const auto items = activeItems();
        const int n = items ? int(items->size()) : 0;
        if (const auto with = LayerItems::put(l->pixels, n, one, frame)) {
            l->pixels = *with;
            takeItem(n);
            return false;
        }
        if (G::popup)
            G::popup->showPopup(n >= LayerDrawing::kMostItems
                ? tr("\"%1\" is full: a layer can hold %2. This one is on a new layer.")
                      .arg(l->name).arg(LayerDrawing::kMostItems)
                : tr("\"%1\" cannot take another: it holds too much text, or was made too "
                     "small. This one is on a new layer.").arg(l->name), 5000);
    }
    EditScope l;
    l.kind = int(LayerKind::Pixel);
    l.name = uniqueScopeName(name);
    l.pixels = LayerItems::put(LayerTransform::freshPaint(frame), 0, one, frame)
                   .value_or(one);
    insertAboveActive(l);
    takeItem(0);
    return true;
}

void DevelopProperties::renameActiveLayer(const QString &name)
{
    EditScope *l = activeScope();
    if (!l) return;
    const bool held = inHand.layer == l->name, chosen = selection.layer == l->name;
    l->name.clear();                            // its own name is not in the way
    l->name = uniqueScopeName(name);
    if (held) inHand.layer = l->name;
    if (chosen) selection.layer = l->name;
}

void DevelopProperties::followItem(const EditStack &was, const PixelContent &had, int hand)
{
/*
    After a History step was applied: the one in hand is the one that step changed or
    brought back. `was` is the recipe before, and `had` its selected layer with object
    `hand` in hand (-1 = none). What is selected on the photo stays selected.
*/
    const bool shaping = layerToolMode == LayerTool::Shape;
    const bool chosen = layerToolMode == LayerTool::Off && !selection.at.isEmpty();
    const EditStack now = stackCache.value(currentImagePath);
    if (const auto went = LayerItems::regrouped(was, now); went.layer > 0) {
        /* Moved to a layer of its own, or two layers merged: with the layer it is on. */
        activeScopeIndex = went.layer;
        takeItem(went.item);
        together.clear();
        if (chosen) selectItems({went.item});
        if (shaping) shapeFresh = shapeNew = false;
        return;
    }
    if (chosen) followElsewhere(was, now);
    if (shaping && now.scopes.size() > was.scopes.size())
        for (int i = 1; i < now.scopes.size(); ++i) {
            /* A shape that comes back with its layer. */
            const EditScope &l = now.scopes.at(i);
            const bool there = std::any_of(was.scopes.cbegin(), was.scopes.cend(),
                [&l](const EditScope &w) { return w.name == l.name; });
            if (there || !l.isPixelLayer() || !l.pixels.isDrawing() ||
                LayerDrawing::HasText(l.pixels.drawing))
                continue;
            activeScopeIndex = i;
            takeItem(-1);
            shapeFresh = shapeNew = false;
            return;
        }
    if (had.isPaint() && chosen && selection.layer == activeLayerName()) {
        const auto a = strokesOf(had), b = strokesOf(activePixels());
        if (a && b) selection.at = StrokeItems::whereNow(*a, *b, selection.at);
    }
    const auto before = had.isDrawing() ? LayerDrawing::ReadItems(had.drawing) : nullptr;
    const auto items = activeItems();
    if (now.scopes.size() < was.scopes.size() || !before || !items) {
        /* The layer went, or it is another that is selected: nothing of that is held. */
        if (shaping && had.isDrawing()) shapeFresh = true;
        return;
    }
    if (chosen && selection.layer == activeLayerName())
        selection.at = LayerItems::whereNow(*before, *items, selection.at);
    together = LayerItems::whereNow(*before, *items, together);
    const int at = LayerItems::followed(*before, *items, hand);
    takeItem(at);
    if (!shaping) return;
    shapeFresh = at < 0;
    if (at >= 0) shapeNew = false;
}

void DevelopProperties::keepColors(int field, bool several)
{
    /* Several colors are about to become one, while the dialog is still open. */
    if (several)
        colorsBefore = {currentImagePath, activeLayerName(), activePixels().drawing, field};
}

bool DevelopProperties::putColorsBack(int field, bool outline)
{
    const auto had = LayerDrawing::ReadItems(colorsBefore.drawing);
    const auto items = activeItems();
    const bool same = colorsBefore.path == currentImagePath &&
                      colorsBefore.layer == activeLayerName() && colorsBefore.field == field;
    colorsBefore = {};
    if (!same || !had || !items || had->size() != items->size()) return false;
    const auto with = LayerItems::changed(activePixels(), layerFrame(),
                                          [&](PixelContent &one, int i) {
        const auto &from = had->at(size_t(i)).drawing;
        const auto it = LayerDrawing::Read(one.drawing);
        if (!from || !it) return false;
        LayerDrawing::Drawing d = *it;
        if (outline) d.outline = from->outline;
        else d.fill = from->fill;
        one.drawing = LayerDrawing::ToJson(d);
        return true;
    });
    if (!with) return false;
    activeScope()->pixels = *with;
    return true;
}

bool DevelopProperties::layerSceneColor(const WorkingImage &work, double nx, double ny,
                                        float v[3]) const
{
/*
    For the white balance dropper: 5 x 5 photo pixels of the layer, as the renderer takes
    them into the stack (WorkingImageCache::LayerTone), weighed by how much of the layer is
    there. nx, ny are in the photo as shown, which is the frame a layer is placed in.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (!activeIsPixelLayer() || frame.isEmpty()) return false;
    const PixelContent c = activePixels();
    const auto pixels = LayerAssets::Pixels(currentImagePath, c.asset);
    if (!pixels && !c.asset.isEmpty()) return false;
    const auto packed = LayerAssets::Strokes(currentImagePath, c.strokeAsset);
    const int w = qRound(frame.width()), h = qRound(frame.height());
    const PixelLayer::Raster r = PixelLayer::draw(
        pixels.get(), c, packed.get(), w, h, 0,
        QRect(int(nx * w) - 2, int(ny * h) - 2, 5, 5).intersected(QRect(0, 0, w, h)));

    const EditStack s = stackCache.value(currentImagePath);
    const OutputTransform::Inverse tone = WorkingImageCache::LayerTone(
        work, s.scopes.isEmpty() ? EditParams() : effectiveScopeParams(s.scopes.at(0)));
    double sum[3] = {0, 0, 0}, cover = 0;
    for (size_t i = 0; i + 3 < r.px.size(); i += 4) {
        const float a = r.px[i + 3] / 65535.0f;
        if (a < 0.1f) continue;
        float p[3];
        for (int k = 0; k < 3; ++k)
            p[k] = PixelLayer::decode(qMin(1.0f, r.px[i + size_t(k)] / 65535.0f / a));
        tone.ToScene(p);
        for (int k = 0; k < 3; ++k) sum[k] += double(p[k]) * a;
        cover += a;
    }
    if (cover < 0.5) return false;
    for (int k = 0; k < 3; ++k) v[k] = float(sum[k] / cover);
    return true;
}

/* ---- The panel ---- */

void DevelopProperties::bindLayerPanel(LayerPanel *panel)
{
    if (G::isLogger) G::log("DevelopProperties::bindLayerPanel");
    layerPanel = panel;
    if (!layerPanel) return;
    auto saved = [this](const QString &tool, LayerBrush &b) {
        b.size = setting->value("Develop/" + tool + "/size", b.size).toDouble();
        b.feather = setting->value("Develop/" + tool + "/feather", b.feather).toDouble();
        b.flow = setting->value("Develop/" + tool + "/flow", b.flow).toDouble();
    };
    saved("Eraser", layerEraser);
    saved("Paint", layerPaint);
    saved("Blur", layerBlur);
    blurAmount = qBound(0.1, setting->value("Develop/Blur/amount", blurAmount).toDouble(),
                        100.0);
    layerPanel->setBlur(blurAmount);
    const QColor color(setting->value("Develop/Paint/color").toString());
    if (color.isValid()) paintColor = color;
    paintRecent.clear();
    for (const QString &name : setting->value("Develop/Paint/recent").toStringList())
        if (QColor(name).isValid() && paintRecent.size() < LayerPanel::kRecentColors)
            paintRecent << QColor(name);
    layerPanel->setPaint(paintColor, paintRecent);

    /* Before, or a preset under the pointer: what is on the photo is not the recipe. */
    connect(this, &DevelopProperties::beforeAfterChanged, this,
            &DevelopProperties::syncItemPicker);
    connect(this, &DevelopProperties::historyPreviewChanged, this,
            &DevelopProperties::syncItemPicker);
    connect(layerPanel, &LayerPanel::sourceEdited, this, [this](const QString &source) {
        EditScope *l = activeScope();
        if (!l || !l->isPixelLayer() || l->pixels.source == source) return;
        l->pixels.source = source;
        noteEdit(tr("Layer source"), source);
        refreshScopeList();                 // the list shows it
    });
    connect(layerPanel, &LayerPanel::fieldEdited, this, &DevelopProperties::onLayerField);
    connect(layerPanel, &LayerPanel::opacityEdited, this, [this](int percent) {
        EditScope *l = activeScope();
        if (!l || !l->isPixelLayer()) return;
        l->opacity = qBound(0, percent, 100) / 100.0f;
        noteEdit(tr("Opacity"), QString::number(percent), "layer/opacity");
        emit paramsChanged();
    });
    connect(layerPanel, &LayerPanel::toolRequested, this, &DevelopProperties::setLayerTool);
    connect(layerPanel, &LayerPanel::newRequested, this, &DevelopProperties::onNewWanted);
    connect(layerPanel, &LayerPanel::itemsChosen, this, &DevelopProperties::onItemsChosen);
    connect(layerPanel, &LayerPanel::itemsAligned, this, &DevelopProperties::onItemsAligned);
    connect(layerPanel, &LayerPanel::brushEdited, this,
            [this](double size, double feather, double flow) {
        layerBrush() = {size, feather, flow};
        saveLayerBrush();
        emit layerBrushChanged(size, feather, flow);
    });
    connect(layerPanel, &LayerPanel::colorEdited, this, &DevelopProperties::setPaintColor);
    connect(layerPanel, &LayerPanel::strokesEdited, this, &DevelopProperties::onStrokeStyle);
    connect(layerPanel, &LayerPanel::blurEdited, this, &DevelopProperties::setBlurAmount);
    /* The page for what the panel is showing: an annotation layer, or the settings of an
       annotation tool that has yet to make its layer. */
    connect(layerPanel, &LayerPanel::helpRequested, this, [this] {
        const EditScope *l = activeIsPixelLayer() ? activeScope() : nullptr;
        const int tool = layerTool();
        const bool annotation = l ? l->pixels.isPaint() || l->pixels.isDrawing()
                                  : tool == LayerTool::Paint || tool == LayerTool::Text ||
                                    tool == LayerTool::Shape;
        if (annotation) annotationsHelp();
        else layersHelp();
    });
    connect(layerPanel, &LayerPanel::folded, this, &DevelopProperties::syncLayerPanel);

    DrawingPanel *rows = layerPanel->textRows();
    connect(rows, &DrawingPanel::styleEdited, this, &DevelopProperties::onTextStyle);
    TextBox *box = rows->words();
    connect(box, &TextBox::wordsEdited, this, &DevelopProperties::onTextEdited);
    connect(box, &TextBox::entered, this, &DevelopProperties::onTextBoxEntered);
    connect(box, &TextBox::caretMoved, this, &DevelopProperties::textCaretChanged);
    connect(box, &TextBox::finished, this, [this] { setLayerTool(LayerTool::Off); });
    connect(box, &TextBox::moveWanted, this, [this] { setLayerTool(LayerTool::Move); });
    ShapePanel *shapes = layerPanel->shapeRows();
    connect(shapes, &ShapePanel::styleEdited, this, &DevelopProperties::onShapeStyle);
    connect(layerPanel, &LayerPanel::shadowEdited, this,
            [this](int field, const QVariant &value) {
        if (layerPanel->showsText()) onTextStyle(field, value);
        else onShapeStyle(field, value);
    });
}

/* The shadow the panel shows: of the texts or shapes its rows are about, or of the next
   one. */
ShadowEdit::State DevelopProperties::shadowState(bool ofText)
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const auto d = ofText ? textInPanel() : shapeInHand();
    const auto items = activeItems();
    LayerRows::Values rows;
    if (d && items && !frame.isEmpty()) {
        const double longEdges = ShapeEdit::unitOf(activePixels(), frame) /
                                 std::max(frame.width(), frame.height());
        for (int i : rowItems())
            if (const auto &one = items->at(size_t(i)).drawing)
                LayerRows::addShadow(rows, *one, longEdges);
    }
    return LayerRows::shadowOf(rows, ofText ? nextText() : nextShape());
}

void DevelopProperties::onTextCaret(int anchor, int position)
{
    if (!layerPanel) return;                    // the canvas asks, the box decides
    TextBox *box = layerPanel->textRows()->words();
    box->setCaret(anchor, position);
    if (!box->hasFocus()) box->type();
}

void DevelopProperties::onTextWord(int position)
{
    if (layerPanel) layerPanel->textRows()->words()->selectWord(position);
}

DevelopProperties::LayerBrush &DevelopProperties::layerBrush()
{
    return layerToolMode == LayerTool::Paint ? layerPaint
         : layerToolMode == LayerTool::Blur ? layerBlur : layerEraser;
}

QString DevelopProperties::layerBrushKey() const
{
    return layerToolMode == LayerTool::Paint ? "Paint"
         : layerToolMode == LayerTool::Blur ? "Blur" : "Eraser";
}

void DevelopProperties::setLayerBrush(double size, double feather)
{
    LayerBrush &b = layerBrush();           // the wheel or [ ] on the photo
    b.size = size;
    b.feather = feather;
    saveLayerBrush();
    if (layerPanel) layerPanel->setBrush(size, feather, b.flow);
}

void DevelopProperties::sendLayerBrush()
{
    const LayerBrush b = layerBrush();
    if (layerPanel) layerPanel->setBrush(b.size, b.feather, b.flow);
    emit layerBrushChanged(b.size, b.feather, b.flow);
    emit layerPaintColorChanged(paintColor);
    emit layerBlurChanged(blurAmount * ArtBlur::kGaussianSigmaMax);
}

void DevelopProperties::saveLayerBrush()
{
    const LayerBrush b = layerBrush();
    const QString tool = layerBrushKey();
    setting->setValue("Develop/" + tool + "/size", b.size);
    setting->setValue("Develop/" + tool + "/feather", b.feather);
    setting->setValue("Develop/" + tool + "/flow", b.flow);
}

void DevelopProperties::setPaintColor(const QColor &color)
{
    if (!color.isValid() || color.rgb() == paintColor.rgb()) return;
    paintColor = QColor(color.rgb());
    setting->setValue("Develop/Paint/color", paintColor.name());
    if (layerPanel) layerPanel->setPaint(paintColor, paintRecent);
    emit layerPaintColorChanged(paintColor);
}

void DevelopProperties::setBlurAmount(double amount)
{
    /* One Amount for both ways of blurring: the brush on a pasted layer, and what a new
       Blur mask on the photo starts with (its own Effects slider sets it too). */
    amount = qBound(0.1, amount, 100.0);
    if (amount == blurAmount) return;
    blurAmount = amount;
    setting->setValue("Develop/Blur/amount", blurAmount);
    if (layerPanel) layerPanel->setBlur(blurAmount);
    emit layerBlurChanged(blurAmount * ArtBlur::kGaussianSigmaMax);
}

void DevelopProperties::notePaintUsed(const QColor &color)
{
    /* Colors painted with, not every one the dialog or the photo passed over. */
    if (!color.isValid() || (!paintRecent.isEmpty() && paintRecent.first() == color)) return;
    paintRecent.removeAll(color);
    paintRecent.prepend(color);
    if (paintRecent.size() > LayerPanel::kRecentColors)
        paintRecent.resize(LayerPanel::kRecentColors);
    QStringList names;
    for (const QColor &c : std::as_const(paintRecent)) names << c.name();
    setting->setValue("Develop/Paint/recent", names);
    if (layerPanel) layerPanel->setPaint(paintColor, paintRecent);
}

/* Does paint go on the selected layer, or on a new one above it? A baked layer is a
   picture of what is under it, made again when that changes, so never painted on. */
bool DevelopProperties::paintsOnActive() const
{
    return !paintFresh && activeIsPixelLayer() && !activePixels().isBaked();
}

/* Does Blur soften the selected layer's own pixels? A baked layer is the photo as far as
   anyone can see, and paint is put on, not pasted: over those it blurs the photo. */
bool DevelopProperties::blursOnActive() const
{
    if (!activeIsPixelLayer()) return false;
    const PixelContent c = activePixels();
    return !c.isBaked() && !c.isPaint();
}

/* Does this tool go along to the layer that was just selected? Paint and Shape only to
   one of their own kind: anywhere else they would start a new layer, and the panel would be
   about that and not about the one selected. Text never does: the next keys would be typed
   into a layer that was only looked at. */
bool DevelopProperties::toolSuitsActive(int tool)
{
    if (!activeIsPixelLayer() || !activeScope()->enabled) return false;
    switch (tool) {
    case LayerTool::Move:
    case LayerTool::Erase: return true;
    case LayerTool::Blur:  return blursOnActive();
    case LayerTool::Paint: return activePixels().isPaint();
    case LayerTool::Shape: return activeShape() != nullptr;
    default:               return false;
    }
}

/* A pasted or copied layer: pixels of its own, and neither a bake nor an annotation. */
bool DevelopProperties::activeIsPasted() const
{
    if (!activeIsPixelLayer()) return false;
    const PixelContent c = activePixels();
    return !c.asset.isEmpty() && !c.isBaked();
}

/* Why a layer cannot be drawn, or not all of it; empty = it can. */
QString DevelopProperties::layerProblem(const PixelContent &c, bool toWorkOn) const
{
    QString why;
    const bool some = c.isDrawing() && LayerDrawing::ReadItems(c.drawing, &why);
    if (!why.isEmpty() && !(toWorkOn && some)) return why;
    return layerProblems.value(c.storedAs());
}

/* What the canvas tool works on: the selected layer, or the one paint will make. */
PixelContent DevelopProperties::toolContent() const
{
    if (layerToolMode == LayerTool::Text)
        return textFresh ? freshText() : oneItem(itemInHand());
    if (layerToolMode == LayerTool::Shape)
        return shapeInHand() ? oneItem(itemInHand()) : freshShape();
    if (layerToolMode != LayerTool::Paint || paintsOnActive()) return activePixels();
    return LayerTransform::freshPaint(layerFrame ? layerFrame() : QSizeF());
}

void DevelopProperties::syncLayerPanel()
{
/*
    Show the active layer's settings, and keep the canvas tool on the layer it was picked
    up for. Called at the end of every buildTree and after every change to the layer.
*/
    const bool pixels = activeIsPixelLayer();
    const EditScope *l = pixels ? activeScope() : nullptr;
    if (layerToolMode != LayerTool::Off) {
        const bool text = layerToolMode == LayerTool::Text;
        const bool above = text ? textFresh && !addsTextToActive()
                         : layerToolMode == LayerTool::Shape ? !drawsOnActive()
                         : layerToolMode == LayerTool::Paint && !paintsOnActive();
        if ((!above && (!l || !l->enabled)) || layerToolPath != currentImagePath ||
            (layerToolMode == LayerTool::Blur && !blursOnActive()) ||
            (text && !textFresh && !typesOnActive()))
            setLayerTool(LayerTool::Off);                   // comes back here
        else emit layerContentChanged(toolContent());
    }
    syncOthersInHand();
    syncItemPicker();
    syncLayerNotice();
    if (!layerPanel) return;
    const bool texting = layerToolMode == LayerTool::Text;
    const bool shaping = layerToolMode == LayerTool::Shape;
    if (!l && layerToolMode != LayerTool::Paint && !texting && !shaping) {
        layerPanel->hide();
        return;
    }

    LayerPanel::State st;
    st.isLayer = pixels;
    st.isText = texting || (!shaping && activeHasText());
    st.isShape = shaping || (!texting && activeShape());
    st.drawsAbove = texting ? textFresh && !addsTextToActive()
                            : shaping && !drawsOnActive();
    /* Of the layer's own kind: with Paint in hand over a text, none of those is started. */
    st.starting = texting ? textFresh : shaping ? !shapeInHand()
                : layerToolMode == LayerTool::Paint && !st.isText && !st.isShape;
    st.oneInHand = oneIsInHand();
    if (const auto items = activeItems()) {
        st.count = int(items->size());
        st.selected = int(shaping ? heldShapes().size() : selectedItems().size());
    }
    else fillStrokeState(st);
    for (const LayerItems::Layer &other : selectedElsewhere())
        st.elsewhere += int(other.selected.size());
    fillItemList(st);
    if (st.isText) fillTextState(st.text);
    if (st.isShape) fillShapeState(st.shape);
    if (st.isText || st.isShape) st.shadow = shadowState(st.isText);
    st.paintsHere = paintsOnActive();
    st.pasted = activeIsPasted();
    st.name = activeScopeIndex > 0 && activeScope() ? activeScope()->name
                                                    : ScopeHeader::baseName();
    st.tool = layerToolMode;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    st.longEdge = std::max(frame.width(), frame.height());
    auto show = [this, &st] {
        layerPanel->setCaptionWidth(maskPanelCaptionWidth());
        layerPanel->setState(st);
        if (scopeHeader) scopeHeader->setLayerHeaded(layerPanel->startsWithHeader());
        layerPanel->show();
    };
    if (!l) { show(); return; }
    st.hasSource = !l->pixels.asset.isEmpty();
    st.isPaint = l->pixels.isPaint();
    st.source = l->pixels.source;
    const PixelContent c = placedContent();
    st.rotation = c.rotation;
    if (!frame.isEmpty()) {
        const QRectF b = LayerTransform::bounds(c, frame);
        st.x = b.x();
        st.y = b.y();
        st.scale = LayerTransform::scaleOf(c, frame) * 100.0;
        if (const auto d = activeShape()) {
            const QSizeF size = ShapeEdit::sizeOf(c, *d, frame);
            st.width = size.width();
            st.height = size.height();
        }
    }
    st.opacity = qRound(l->opacity * 100.0f);
    st.shown = l->enabled;
    st.problem = layerProblem(l->pixels);
    st.partly = layerProblem(l->pixels, /*toWorkOn=*/true).isEmpty();
    if (l->pixels.isBaked()) {
        const EditStack s = stackCache.value(currentImagePath);
        if (st.problem.isEmpty() &&
            !LayerAssets::IsUsable(currentImagePath, l->pixels.asset))
            st.problem = tr("Its picture is no longer stored, so the layers under it are "
                            "shown.");
        else if (st.problem.isEmpty())
            st.baked = bakeKey(currentImagePath, s, activeScopeIndex) == l->pixels.bakedFrom
                           ? tr("A picture of everything under it, up to date.")
                           : tr("A picture of everything under it, out of date.");
    }
    show();
}

/* ---- The tools ---- */

void DevelopProperties::setLayerTool(int mode)
{
    if (G::isLogger) G::log("DevelopProperties::setLayerTool", QString::number(mode));
    endItemDrag();                      // the handles work with no tool as well
    /* The words are settled first: a text left empty takes its layer with it. */
    if (mode != LayerTool::Text) endText();
    if (mode != LayerTool::Off) {
        const EditScope *l = activeIsPixelLayer() ? activeScope() : nullptr;
        const bool above = (mode == LayerTool::Paint && !paintsOnActive()) ||
                           (mode == LayerTool::Text && !addsTextToActive()) ||
                           (mode == LayerTool::Shape && !drawsOnActive());
        QString why;
        if (above) {
            if (currentImagePath.isEmpty())
                why = tr("There is no photo open in Develop to put a layer on.");
        }
        else if (!l)
            why = tr("This works on an image or annotation layer. Select one in Layers, or "
                     "paste a picture with %1 to make one.")
                      .arg(QKeySequence(QKeySequence::Paste).toString(
                          QKeySequence::NativeText));
        else if (!l->enabled)
            why = tr("%1 is hidden. Click its eye in Layers to show it first.").arg(l->name);
        else why = layerProblem(l->pixels, /*toWorkOn=*/true);
        if (why.isEmpty() && (!layerFrame || layerFrame().isEmpty()))
            why = tr("The photo is still being prepared for Develop. Try again in a moment.");
        if (!why.isEmpty()) {
            if (G::popup) G::popup->showPopup(why, 3500);
            if (layerPanel) syncLayerPanel();           // un-press the button
            return;
        }
        /* A mask being drawn is finished first, and its veil comes off the photo, or no
           color on it could be judged. */
        if (mode == LayerTool::Paint || mode == LayerTool::Text ||
            mode == LayerTool::Shape) {
            dropBlankBlur();
            flushMaskAutoCommit();
            for (int i = 0; i < 4 && escapeMaskTool(); ++i) {}
            noteNonMaskInteraction();
        }
        /* One tool has the canvas at a time. (MW closes an open Transform.) */
        if (spotMode) onSpotToolToggled(false);
        cancelWbDropper();
        cancelPointColorPick();
        endHistoryPreview();
    }
    if (mode == layerToolMode) return;
    /* A drag the tool is taken away from (another image, another tool) is kept, and
       recorded, or the sidecar would have it only if something else was changed too. */
    if (layerMoveOpen && activeIsPixelLayer()) onLayerPlaced(activePixels(), true);
    endLayerStroke();
    endShape();
    const bool typed = layerToolMode == LayerTool::Text;
    /* What is selected on the photo is what the Shape tool starts on, and the Text tool
       when it is to change a text (pickUpText). What it had is selected when it goes, if
       that is how it began. */
    if (mode == LayerTool::Text || mode == LayerTool::Shape) {
        const QVector<int> chosen = selectedItems();
        if (!chosen.isEmpty()) takeItem(chosen.last());
        selectionHeld = !chosen.isEmpty() && (mode == LayerTool::Shape || textPickUp);
        selection = {};
        together = mode == LayerTool::Shape ? chosen : QVector<int>();
    }
    else if (selectionHeld) {
        selectionHeld = false;
        if (const QVector<int> had = rowItems(); !had.isEmpty()) selectItems(had);
    }
    layerToolMode = mode;
    layerToolPath = mode == LayerTool::Off ? QString() : currentImagePath;
    if (mode != LayerTool::Paint) paintFresh = false;
    if (mode != LayerTool::Shape) shapeFresh = shapeNew = false;
    if (mode != LayerTool::Text) textFresh = textNew = false;
    if (mode == LayerTool::Text) beginText();
    if (mode == LayerTool::Shape) beginShape();
    if (typed && layerPanel) layerPanel->textRows()->words()->leave();
    syncLayerPanel();
    emit layerToolChanged(mode, toolContent());
    syncOthersInHand();                                 // it has begun with only one
    if (mode == LayerTool::Text) takeKeys();
    else if (mode != LayerTool::Off && mode != LayerTool::Shape)
        sendLayerBrush();                               // each has its own
}

void DevelopProperties::paintNewLayer()
{
    /* A layer of its own, even with a paint layer selected. */
    if (G::isLogger) G::log("DevelopProperties::paintNewLayer");
    setLayerTool(LayerTool::Off);
    paintFresh = true;
    setLayerTool(LayerTool::Paint);
    if (layerToolMode != LayerTool::Paint) paintFresh = false;
}

bool DevelopProperties::addsToActive(int tool) const
{
    return tool == LayerTool::Paint ? paintsOnActive()
         : tool == LayerTool::Text ? addsTextToActive() : drawsOnActive();
}

QVector<DevelopProperties::AnnotationLayer> DevelopProperties::annotationLayers(int tool)
{
/*
    For the Annotations button, which asks where a new one should go. What is being typed
    is settled first: that can rename its layer, or take it away.
*/
    endText();
    using LayerItems::Holds;
    QVector<AnnotationLayer> r;
    const EditStack s = stackCache.value(currentImagePath);
    for (int i : LayerItems::layersOf(s, tool == LayerTool::Paint ? Holds::Paint
                                       : tool == LayerTool::Text ? Holds::Text
                                                                 : Holds::Shapes)) {
        const EditScope &l = s.scopes.at(i);
        const auto items = LayerDrawing::ReadItems(l.pixels.drawing);
        QString why;
        if (!l.enabled) why = tr("hidden");
        else if (!layerProblem(l.pixels, /*toWorkOn=*/true).isEmpty())
            why = tr("cannot be read");
        else if (l.pixels.isDrawing() && items &&
                 int(items->size()) >= LayerDrawing::kMostItems)
            why = tr("full");
        r.append({l.name, i == activeScopeIndex, why});
    }
    return r;
}

void DevelopProperties::annotate(int tool, int shape, const QString &layer)
{
/*
    A new text or shape, or paint, where the user said: on that layer, which is selected
    for it, or on one of its own directly above the selected one. A layer of its own is
    made by the first letter, drag or stroke, so that none is ever left empty.
*/
    if (G::isLogger) G::log("DevelopProperties::annotate", layer);
    if (currentImagePath.isEmpty()) return;
    setLayerTool(LayerTool::Off);                   // or it would go along to the layer
    if (!layer.isEmpty() && layer != activeLayerName()) onScopeSelected(layer);
    const bool own = layer.isEmpty() || layer != activeLayerName();     // or it is gone
    if (tool == LayerTool::Shape) own ? newShape(shape) : drawShape(shape);
    else if (!own) setLayerTool(tool);
    else if (tool == LayerTool::Text) newText();
    else paintNewLayer();
}

void DevelopProperties::onNewWanted(int tool, int shape)
{
/*
    New in the panel: another text or shape on the layer the panel is of, or paint on it.
    Where one is being started already it stays where it was going, on that layer or a new
    one, and only the kind of shape changes. New is pressed in while a text or paint is
    started, and then puts the tool away, as Move and Eraser do.
*/
    if (G::isLogger) G::log("DevelopProperties::onNewWanted", QString::number(tool));
    const bool started = tool == LayerTool::Text ? textFresh : tool == LayerTool::Paint;
    if (layerToolMode == tool && started) { setLayerTool(LayerTool::Off); return; }
    endText();                                      // as in annotationLayers
    const bool here = layerToolMode != tool || addsToActive(tool);
    annotate(tool, shape, here ? activeLayerName() : QString());
}

static QString layerChangeName(const PixelContent &was, const PixelContent &is,
                               const QSizeF &frame, QString &value)
{
    /* A corner drag moves the center too, so scale and rotation are asked first. */
    if (was.rotation != is.rotation) {
        value = QString::number(is.rotation, 'f', 1) + QChar(0x00B0);
        return QObject::tr("Rotate layer");
    }
    if (std::abs(was.size - is.size) > 1e-9) {
        if (!frame.isEmpty())
            value = QString::number(LayerTransform::scaleOf(is, frame) * 100.0, 'f', 1)
                    + " %";
        return QObject::tr("Scale layer");
    }
    return QObject::tr("Move layer");
}

void DevelopProperties::onLayerPlaced(const PixelContent &content, bool done)
{
    EditScope *l = activeScope();
    if (!l || !l->isPixelLayer()) return;
    if (!layerMoveOpen) {
        layerMoveOpen = true;
        layerMoveFrom = l->pixels;
    }
    /* The placement only: anything else in the content belongs to the recipe. */
    l->pixels.cx = content.cx;
    l->pixels.cy = content.cy;
    l->pixels.size = content.size;
    l->pixels.rotation = content.rotation;
    if (done) {
        layerMoveOpen = false;
        QString value;
        const QString name = layerChangeName(layerMoveFrom, l->pixels,
                                             layerFrame ? layerFrame() : QSizeF(), value);
        noteEdit(name, value);
    }
    syncLayerPanel();
    emit paramsChanged();
}

void DevelopProperties::onLayerField(int field, double value)
{
/*
    A number set in the panel. With the Text or Shape tool it is the one in hand that
    changes, else the layer, with what is brushed on it; but the size of a shape, which
    Move does not change either, is always the shape's.
*/
    EditScope *l = activeScope();
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (!l || !l->isPixelLayer() || frame.isEmpty()) return;
    const PixelContent was = l->pixels, shown = placedContent();
    if (const QVector<int> of = selectedItems(); was.isPaint() && of.size() == 1) {
        /* Of one stroke there is only Rotation. */
        const auto strokes = strokesOf(was);
        const auto with = !strokes || field != LayerPanel::Rotation
            ? std::nullopt
            : StrokeItems::changed(was, *strokes, frame, [&](PixelContent &one, int i) {
                  if (i != of.first()) return false;
                  one = LayerTransform::turnedTo(one, value, frame);
                  return true;
              });
        if (!with || *with == was) { syncLayerPanel(); return; }
        l->pixels = *with;
        QString text;
        const QString name = strokeChangeName(was, *with, of.first(), text);
        noteEdit(name.isEmpty() ? tr("Rotate stroke") : name, text,
                 "layer/field" + QString::number(field) + rowsKey());
        syncLayerPanel();
        showPaintThumbs();
        emit paramsChanged();
        packIfLong();
        return;
    }
    const bool size = field == LayerPanel::Width || field == LayerPanel::Height ||
                      field == LayerPanel::Length;
    const bool one = oneIsInHand() || (size && activeShape());
    PixelContent c = one ? shown : was;
    const QRectF b = LayerTransform::bounds(shown, frame);
    switch (field) {
    case LayerPanel::X:
        c = LayerTransform::moved(c, QPointF(value - b.x(), 0), false, frame);
        break;
    case LayerPanel::Y:
        c = LayerTransform::moved(c, QPointF(0, value - b.y()), false, frame);
        break;
    case LayerPanel::Scale:
        c = LayerTransform::scaledTo(c, value / 100.0, frame);
        break;
    case LayerPanel::Rotation:
        /* By as much as the number changes: what is shown may be turned on its layer. */
        c = LayerTransform::turnedTo(c, c.rotation == shown.rotation
                                            ? value : c.rotation + value - shown.rotation,
                                     frame);
        break;
    default:
        if (const auto d = activeShape(); d && size) {
            const bool high = field == LayerPanel::Height;
            c = ShapeEdit::sizedTo(c, *d, high ? 0.0 : value, high ? value : 0.0, frame);
        }
    }
    const PixelContent now = !one ? c
        : LayerItems::put(was, itemInHand(), c, frame).value_or(was);
    if (now == was) { syncLayerPanel(); return; }       // the number as it is
    l->pixels = now;
    QString text;
    const QString name = one ? itemChangeName(shown, c, text)
                             : layerChangeName(was, c, frame, text);
    noteEdit(name, text, "layer/field" + QString::number(field) +
                             (one ? "/" + QString::number(itemInHand()) : QString()));
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
}

void DevelopProperties::onLayerStroked(const QJsonObject &stroke, bool done)
{
    const QString what = stroke.value("do").toString();
    const bool paint = what == QLatin1String("paint");
    if (!layerStrokeOpen) {
        if (paint && !paintsOnActive() && !insertPaintLayer()) return;
        const EditScope *l = activeScope();
        if (!l || !l->isPixelLayer()) return;
        layerStrokeOpen = true;
        layerStrokesBefore = LayerStrokes::ArrayOf(l->pixels.strokes);
        layerBoxBefore = l->pixels.paintBox;
        layerStrokeName = paint ? tr("Paint") : what == QLatin1String("blur") ? tr("Blur")
                        : what == QLatin1String("restore") ? tr("Restore") : tr("Erase");
    }
    EditScope *l = activeScope();
    if (!l || !l->isPixelLayer()) return;
    QJsonArray strokes = layerStrokesBefore;
    if (done && what == QLatin1String("blur") && blurMissed(*l, stroke)) {
        l->pixels.strokes = LayerStrokes::ToJson(strokes);
        layerStrokeOpen = false;
        emit paramsChanged();
        if (G::popup)
            G::popup->showPopup(tr("That stroke missed the layer. Blur softens the "
                                   "selected layer, %1. To blur the photo, select %2 under "
                                   "Layers first.").arg(l->name, ScopeHeader::baseName()),
                                4000);
        return;
    }
    strokes.append(stroke);
    l->pixels.strokes = LayerStrokes::ToJson(strokes);
    if (paint && l->pixels.isPaint())
        l->pixels.paintBox = layerBoxBefore | LayerTransform::paintedBox(
            l->pixels, LayerStrokes::FromJson(LayerStrokes::ToJson(QJsonArray{stroke})));
    if (done) {
        endLayerStroke();
        if (paint) notePaintUsed(QColor(stroke.value("color").toString()));
    }
    emit paramsChanged();
    l = activeScope();
    if (done && l && l->pixels.strokes.size() > LayerStrokes::kLongJson)
        emit layerStrokesLong();
}

bool DevelopProperties::blurMissed(const EditScope &l, const QJsonObject &stroke) const
{
    const LayerStrokes::List last =
        LayerStrokes::FromJson(LayerStrokes::ToJson(QJsonArray{stroke}));
    if (last.empty()) return true;
    LayerStrokes::List before;
    if (const auto packed = LayerAssets::Strokes(currentImagePath, l.pixels.strokeAsset))
        before = *packed;
    for (const LayerStrokes::Stroke &s :
         LayerStrokes::FromJson(LayerStrokes::ToJson(layerStrokesBefore)))
        before.push_back(s);
    return !LayerTransform::touches(l.pixels, before, last.front());
}

void DevelopProperties::endLayerStroke()
{
/*
    The stroke is over, or the tool was taken away from it: what is drawn is kept, and is
    one History step. So is a layer that was made for it, with it. Only now is that shown
    in the Layers list, which would hold up the beginning of the stroke.
*/
    if (!layerStrokeOpen) return;
    layerStrokeOpen = false;
    noteEdit(layerStrokeName);
    if (paintInserted) {
        paintInserted = false;
        refreshScopeList();
        buildTree();                                    // comes to syncLayerPanel
        return;
    }
    syncLayerPanel();
    showPaintThumbs();
}

int DevelopProperties::aboveActive(const EditStack &s) const
{
    /* Directly over the selected layer. A baked layer further up that covers the photo
       would hide what is put there, so then over that. */
    int at = qBound(1, activeScopeIndex + 1, int(s.scopes.size()));
    for (int i = at; i < s.scopes.size(); ++i) {
        const EditScope &over = s.scopes.at(i);
        if (over.enabled && over.components.isEmpty() && over.opacity >= 1.0f &&
            PixelLayer::fillsFrame(over.pixels))
            at = i + 1;
    }
    return at;
}

bool DevelopProperties::insertPaintLayer()
{
/*
    An empty layer for the stroke that is beginning (aboveActive). Taken back with the
    stroke, by one Undo.
*/
    if (G::isLogger) G::log("DevelopProperties::insertPaintLayer");
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (currentImagePath.isEmpty() || frame.isEmpty()) return false;
    flushMaskAutoCommit();
    flushPropagation();
    EditScope l;
    l.kind = int(LayerKind::Pixel);
    l.name = uniqueScopeName(tr("Paint"));
    l.pixels = LayerTransform::freshPaint(frame);
    insertAboveActive(l);
    paintFresh = false;
    paintInserted = true;
    return true;
}

void DevelopProperties::dropActiveLayer(int select)
{
    EditStack &s = stackCache[currentImagePath];
    /* As in addPixelLayer: diffLinkedScopes compares with the same change made. */
    if (propagateScopesBase.size() == s.scopes.size())
        propagateScopesBase.removeAt(activeScopeIndex);
    s.scopes.removeAt(activeScopeIndex);
    activeScopeIndex = qBound(0, select, int(s.scopes.size()) - 1);
    selectedMaskIndex = -1;
}

bool DevelopProperties::isNamedAs(const QString &name, const QString &own)
{
    if (name == own) return true;
    if (!name.startsWith(own + QLatin1Char(' '))) return false;
    bool number = false;
    const int n = QStringView(name).mid(own.size() + 1).toInt(&number);
    return number && n > 1;                         // as uniqueScopeName counts
}

void DevelopProperties::insertAboveActive(const EditScope &l)
{
    EditStack &s = stackCache[currentImagePath];
    if (s.scopes.isEmpty()) s.scopes.append(EditScope());
    s.scopes[0].name = "Global";
    insertLayer(aboveActive(s), l);
}

void DevelopProperties::insertLayer(int at, const EditScope &l)
{
    EditStack &s = stackCache[currentImagePath];
    /* As in addPixelLayer: what diffLinkedScopes compares with gets the same change. */
    if (propagateScopesBase.size() == s.scopes.size()) propagateScopesBase.insert(at, l);
    s.scopes.insert(at, l);
    activeScopeIndex = at;
    selectedMaskIndex = -1;
    maskLatched = false;
}

/* ---- Blur ---- */

int DevelopProperties::blurBrushIn(const EditScope *l) const
{
    /* The brush in a mask that blurs: the last one that adds. -1 = the mask does not. */
    if (!l || activeScopeIndex <= 0 || l->isPixelLayer()) return -1;
    if (l->params.blurType != ArtBlur::Gaussian || l->params.blurAmount <= 0.0f) return -1;
    for (int i = int(l->components.size()) - 1; i >= 0; --i) {
        const MaskComponent &m = l->components.at(i);
        if (m.tool == int(MaskTool::Brush) && m.enabled && !m.inverted &&
            (i == 0 || m.op == int(MaskOp::Add)))
            return i;
    }
    return -1;
}

bool DevelopProperties::blurInHand() const
{
    if (layerToolMode == LayerTool::Blur) return true;
    const auto it = stackCache.constFind(currentImagePath);
    if (selectedMaskIndex < 0 || it == stackCache.constEnd() ||
        activeScopeIndex >= it->scopes.size())
        return false;
    return blurBrushIn(&it->scopes.at(activeScopeIndex)) == selectedMaskIndex;
}

void DevelopProperties::toggleBlurTool()
{
/*
    Blur, in the way that fits the selected layer. On a pasted or copied layer it is a
    brush on that layer's pixels (LayerTool). Anywhere else the photo is blurred, by a
    brush mask with Effects > Blur: it follows whatever is changed under it, and how soft
    it is can be changed later. With such a mask selected, its brush is taken up again.

    The same again puts it down, and takes away a mask nothing was drawn in.
*/
    if (G::isLogger) G::log("DevelopProperties::toggleBlurTool");
    if (currentImagePath.isEmpty()) return;
    if (blurInHand()) {
        if (layerToolMode == LayerTool::Blur) setLayerTool(LayerTool::Off);
        else finishSubmaskEditing();
        return;
    }
    if (blursOnActive()) { setLayerTool(LayerTool::Blur); return; }
    const EditScope *l = activeScope();
    const int brush = blurBrushIn(l);
    if (brush < 0) { addBlurMask(); return; }
    if (!l->enabled) {
        if (G::popup)
            G::popup->showPopup(tr("%1 is hidden. Click its eye in Layers to show it first.")
                                    .arg(l->name), 3500);
        return;
    }
    reopenSubmask(brush);
    noteNonMaskInteraction();
    emit maskTintHideRequested();           // the blur is what to look at; O shows it
}

void DevelopProperties::syncBlurBrush()
{
/*
    The Brush button in Effects > Blur, for the photo: with Base, a mask or a baked layer
    selected it does what Opt+B does. A pasted layer has its own Blur, beside the Eraser,
    and an annotation has none, so there it is greyed and says where to go.

    Called by applyBlurTypeRows: whenever Blur's rows are built or chosen.
*/
    if (!blurBrushBtn) return;
    const bool pasted = activeIsPasted();
    const bool annotation = !pasted && activeIsPixelLayer() && !activePixels().isBaked();
    const bool blurs = !pasted && !annotation;
    const QString key = QKeySequence("Alt+B").toString(QKeySequence::NativeText);
    blurBrushBtn->setEnabled(blurs);
    blurBrushBtn->setChecked(blurs && blurInHand());
    blurBrushBtn->setToolTip(
        pasted ? tr("This brush blurs the photo. To soften the selected layer where you "
                    "paint, click Blur beside Eraser under Layers.")
        : annotation ? tr("This brush blurs the photo. Select Base or a mask under Layers "
                          "first.")
        : blurBrushIn(activeScope()) >= 0
        ? tr("Paint on the photo to blur more of it, in the selected mask. Hold Opt/Alt to "
             "take blur away.  (%1)").arg(key)
        : tr("Paint on the photo where it should be soft. This makes a new mask with a "
             "Gaussian blur, above the selected layer.  (%1)").arg(key));
}

void DevelopProperties::addBlurMask()
{
/*
    A new mask over the selected layer, with a brush in hand and Effects > Blur at the
    last Amount used. One History step, and the first stroke is another.

    The brush is in the mask from the start: a mask without a submask is the whole photo,
    and an Undo to such a step would blur all of it. For the same reason a mask nothing is
    drawn in does not stay (dropBlankBlur, cancelMaskTool).
*/
    if (G::isLogger) G::log("DevelopProperties::addBlurMask");
    if (currentImagePath.isEmpty()) return;
    setLayerTool(LayerTool::Off);
    dropBlankBlur();
    flushMaskAutoCommit();
    for (int i = 0; i < 4 && escapeMaskTool(); ++i) {}
    if (spotMode) onSpotToolToggled(false);
    cancelWbDropper();
    cancelPointColorPick();
    endHistoryPreview();
    flushPropagation();

    EditScope l;
    l.name = uniqueScopeName(tr("Blur"));
    l.params.blurType = ArtBlur::Gaussian;
    l.params.blurAmount = float(blurAmount / 100.0);
    const int from = activeScopeIndex;
    insertAboveActive(l);

    MaskComponent m;
    m.op = int(MaskOp::Add);
    m.tool = int(MaskTool::Brush);
    m.paramsJson = defaultMaskParams(m.tool);
    loadBrushSettings(m);
    openPendingSubmask(m, int(MaskOp::Add));
    blurFresh = true;
    blurFrom = from;
    noteScopeEdit(l.name, tr("New Blur mask"));
    showBlurEffect();                       // where its Amount is
    refreshScopeList();
    buildTree();
    openEffects();
    noteNonMaskInteraction();
    emit paramsChanged();
    emit maskTintHideRequested();           // the blur is what to look at; O shows it
    hintToolUse(tr("Paint where the photo should be soft. Effects > Blur > Amount sets how "
                   "soft."), "Develop/blurHintCount");
}

bool DevelopProperties::dropBlankBlur()
{
    /* The new Blur mask nothing was drawn in: gone, and back to the layer before it. */
    const EditScope *l = activeScope();
    if (!blurFresh || !l || pendingIdx != 0 || l->components.size() != 1 ||
        !pendingMaskCoversNothing(l->components.first()))
        return false;
    if (G::isLogger) G::log("DevelopProperties::dropBlankBlur");
    maskCommitTimer->stop();
    blurFresh = false;
    pendingIdx = selectedMaskIndex = -1;
    pendingOp = latchedMaskOp = int(MaskOp::Add);
    maskPanelOpen = maskLatched = false;
    const QString name = l->name;
    EditStack &s = stackCache[currentImagePath];
    s.scopes.removeAt(activeScopeIndex);
    activeScopeIndex = qBound(0, blurFrom, int(s.scopes.size()) - 1);
    noteScopeEdit(QString(), "Delete " + name);
    refreshScopeList();
    buildTree();
    syncMaskVeilEngagement();
    emit paramsChanged();
    return true;
}

void DevelopProperties::onLayerToolFinished(bool revert, const PixelContent &start)
{
    EditScope *l = activeScope();
    if (revert && l && l->isPixelLayer()) {
        /* Esc: back to where the tool picked the layer up, as a step of its own, so what
           was cancelled can still be had back with Undo. */
        layerMoveOpen = false;
        l->pixels.cx = start.cx;
        l->pixels.cy = start.cy;
        l->pixels.size = start.size;
        l->pixels.rotation = start.rotation;
        noteEdit(tr("Undo layer placement"));
        emit paramsChanged();
    }
    setLayerTool(LayerTool::Off);
}

void DevelopProperties::resetPixelLayer()
{
    /* The layer as it was pasted but for where it was put: full size, upright, opaque,
       nothing erased or blurred. What was painted is what there is of a paint layer, and
       stays on any; texts and shapes keep the place and the angle they have on it. Its
       adjustments are resetActiveScope's. */
    EditScope *l = activeScope();
    if (!l || !l->isPixelLayer()) return;
    layerMoveOpen = false;
    endLayerStroke();
    endShape();
    l = activeScope();
    /* Only a line that was made before there could be several on a layer has its way as
       the layer's own rotation (LayerItems::upright). */
    const auto alone = l->pixels.isDrawing() ? LayerDrawing::Read(l->pixels.drawing)
                                             : nullptr;
    const bool line = alone && alone->kind == LayerDrawing::Kind::Line;
    PixelContent &c = l->pixels;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (!frame.isEmpty()) {
        if (!line) c = LayerTransform::turnedTo(c, 0.0, frame);
        c = LayerTransform::scaledTo(c, 1.0, frame);
    }
    else if (!line) c.rotation = 0;
    const auto packed = LayerAssets::Strokes(currentImagePath, c.strokeAsset);
    /* Strokes that cannot be read may be the paint, all there is of a paint layer. */
    if (packed || c.strokeAsset.isEmpty() || !c.isPaint()) {
        LayerStrokes::List paint;
        if (packed) paint = LayerStrokes::PaintIn(*packed);
        const LayerStrokes::List more =
            LayerStrokes::PaintIn(LayerStrokes::FromJson(c.strokes));
        paint.insert(paint.end(), more.begin(), more.end());
        c.strokes = paint.empty() ? QString()
                                  : LayerStrokes::ToJson(LayerStrokes::ToArray(paint));
        c.strokeAsset.clear();
    }
    l->opacity = 1.0f;
    /* The menu's own words; an annotation layer's have its name in them, so no scope. */
    const bool annotation = c.isPaint() || c.isDrawing();
    noteScopeEdit(annotation ? QString() : historyScopeLabel(),
                  ScopeHeader::resetPlacementName(l->name, annotation));
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
    if (activePixels().strokes.size() > LayerStrokes::kLongJson) emit layerStrokesLong();
}

/* ---- What MW does for the layers ---- */

bool DevelopProperties::pixelCopyJob(PixelCopyJob &out, QString *why)
{
/*
    THE PICTURE UNDER THE COPY is the recipe cut off above the active mask, so what the
    layers over it do is done to the copy once, as it is to the photo, and not twice. No
    crop, because a layer is placed on the uncropped photo; no kaleidoscope, because it
    folds the finished frame with the copy in it.

    The mask counts whether or not it is shown or adjusts anything, but a submask whose
    eye is off does not, as in the render. A submask not folded in yet is taken as
    flushMaskAutoCommit would leave it: with the op it is being shown with, or not at all
    when nothing has been drawn.
*/
    auto no = [why](const QString &reason) {
        if (why) *why = reason;
        return false;
    };
    out = PixelCopyJob();
    EditStack s;
    if (!currentImagePath.isEmpty()) s = stackFor(currentImagePath);
    const int at = activeScopeIndex;
    if (at <= 0 || at >= s.scopes.size())
        return no(tr("There is no mask to copy from. Draw one with the Lasso (L) or the "
                     "Marquee (Shift+L), or choose one under Layers."));
    if (s.scopes.at(at).isPixelLayer())
        return no(tr("Pixels are copied from the photo where a mask covers it. Choose a "
                     "mask, or draw one with the Lasso (L)."));
    EditScope &l = s.scopes[at];
    if (pendingIdx >= 0 && pendingIdx < l.components.size()) {
        if (pendingMaskCoversNothing(l.components.at(pendingIdx)))
            l.components.removeAt(pendingIdx);
        else if (pendingIdx > 0) l.components[pendingIdx].op = pendingOp;
    }
    out.from = l;
    out.mask = stackScope(l);
    bool covers = false;
    for (const MaskComponent &m : std::as_const(out.mask.components))
        if (l.inverted || m.inverted || !pendingMaskCoversNothing(m)) covers = true;
    if (!covers)
        return no(tr("\"%1\" covers nothing yet, so there is nothing to copy.").arg(l.name));

    out.job = jobUnder(currentImagePath, s, at + 1);
    return true;
}

bool DevelopProperties::addPixelLayer(const QString &fPath, const PixelContent &content,
                                      const QString &name, const QString &action,
                                      const EditScope *copiedFrom, bool *instead)
{
/*
    A new pixel layer on the CURRENT image's stack, made the active one. A paste goes on
    top, like every new scope (see duplicateActiveScope).

    A COPY goes directly over the mask it was copied from: it holds the picture as it was
    at that point, and what is above has still to be done to it. A mask that adjusts
    nothing was drawn only to say what to copy, so the layer takes its place, in the same
    History step: one Undo brings it back. Not when it was changed while the copy was
    being made, which would throw that work away.
*/
    if (G::isLogger) G::log("DevelopProperties::addPixelLayer", fPath);
    if (currentImagePath.isEmpty() || fPath != currentImagePath) return false;
    dropBlankBlur();
    flushMaskAutoCommit();
    flushPropagation();
    EditStack &s = stackCache[currentImagePath];
    if (s.scopes.isEmpty()) s.scopes.append(EditScope());
    s.scopes[0].name = "Global";
    EditScope l;
    l.kind = int(LayerKind::Pixel);
    l.name = uniqueScopeName(isReservedScopeName(name) ? tr("Layer") : name);
    l.pixels = content;
    int at = int(s.scopes.size());
    bool replaces = false;
    for (int i = 1; copiedFrom && i < s.scopes.size(); ++i) {
        const EditScope &mask = s.scopes.at(i);
        if (mask.name != copiedFrom->name || mask.isPixelLayer()) continue;
        at = i + 1;
        replaces = mask.params.isIdentity() && sameSubmasks(mask, *copiedFrom);
        break;
    }
    /* The state diffLinkedScopes compares with gets the same change, as in moveScope: it
       matches by position. It also keeps a mask that is linked to other selected images
       on those, where nothing was copied. */
    const bool mirrored = propagateScopesBase.size() == s.scopes.size();
    if (replaces) {
        s.scopes[--at] = l;
        if (mirrored) propagateScopesBase[at] = l;
    }
    else {
        s.scopes.insert(at, l);
        if (mirrored) propagateScopesBase.insert(at, l);
    }
    if (instead) *instead = replaces;
    activeScopeIndex = at;
    selectedMaskIndex = -1;
    maskLatched = false;                    // a pixel layer has no mask to show
    noteScopeEdit(l.name, action);
    refreshScopeList();
    buildTree();
    noteNonMaskInteraction();
    emit paramsChanged();
    return true;
}

bool DevelopProperties::strokesPacked(const QString &fPath, const PixelContent &was,
                                      const QString &strokeAsset)
{
/*
    The strokes of `was` are now in strokeAsset: take them out of the recipe, here and in
    every History step that begins with them. Strokes made since stay, after those. False
    when the layer is no longer what was packed (undone, deleted, another image).

    NOT A STEP OF ITS OWN: the picture is the same, so there is nothing to undo. For the
    same reason a baked layer over it that was up to date still is, and gets the new key.
*/
    if (G::isLogger) G::log("DevelopProperties::strokesPacked", fPath);
    if (fPath != currentImagePath || strokeAsset.isEmpty()) return false;
    auto take = [&was, &strokeAsset](PixelContent &c) {
        if (c.asset != was.asset || c.strokeAsset != was.strokeAsset) return false;
        if (!LayerStrokes::Without(c.strokes, was.strokes, &c.strokes)) return false;
        c.strokeAsset = strokeAsset;
        return true;
    };
    auto repack = [this, &fPath, &take](EditStack &s) {
        EditStack t = s;
        bool any = false;
        for (EditScope &l : t.scopes)
            if (l.isPixelLayer() && take(l.pixels)) any = true;
        if (!any) return false;
        for (int i = 1; i < t.scopes.size(); ++i)
            if (t.scopes.at(i).pixels.isBaked() &&
                s.scopes.at(i).pixels.bakedFrom == bakeKey(fPath, s, i))
                t.scopes[i].pixels.bakedFrom = bakeKey(fPath, t, i);
        s = t;
        return true;
    };
    EditStack &s = stackCache[currentImagePath];
    if (!repack(s)) return false;
    /* As in addPixelLayer: what diffLinkedScopes compares with gets the same change. */
    if (propagateScopesBase.size() == s.scopes.size())
        for (int i = 1; i < s.scopes.size(); ++i)
            if (s.scopes.at(i).isPixelLayer())
                propagateScopesBase[i].pixels = s.scopes.at(i).pixels;
    if (history) history->transformAll(currentImagePath, [&](EditStack &h) { repack(h); });
    dirty.insert(currentImagePath);
    if (G::isDevelopDebounceWrite && debounceWriteTimer)
        debounceWriteTimer->start(kDebounceWriteMs);
    syncLayerPanel();
    emit paramsChanged();       // the same picture, drawn now and not at the next stroke
    return true;
}

void DevelopProperties::setLayerProblem(const QString &asset, const QString &problem)
{
    if (asset.isEmpty() || layerProblems.value(asset) == problem) return;
    if (problem.isEmpty()) layerProblems.remove(asset);
    else layerProblems.insert(asset, problem);
    if (activePixels().storedAs() == asset) syncLayerPanel();
    else syncItemPicker();
}

void DevelopProperties::showPaintThumbs()
{
    /* The picture of paint, text or a shape is made from the recipe, which changes; the
       others' never do. */
    const EditStack s = stackCache.value(currentImagePath);
    for (int i = 1; i < s.scopes.size(); ++i)
        if (scopeHeader && s.scopes.at(i).isPixelLayer() &&
            s.scopes.at(i).pixels.asset.isEmpty())
            scopeHeader->setThumb(i, layerThumb(s, i));
}

QImage DevelopProperties::paintThumb(const PixelContent &content) const
{
/*
    What has been painted or drawn, upright and as large as fits. Drawn as the photo's
    render draws it, on a frame of a size that makes that part 96 pixels long, and of that
    only this part. Nothing while its strokes are still in the file: MW reads them with
    the layers, and then asks for this again (showPaintThumbs).
*/
    constexpr double kSide = 96.0;
    const QRectF box = LayerTransform::boxOf(content);
    if (box.isEmpty()) return QImage();
    if (!content.strokeAsset.isEmpty() &&
        !LayerAssets::IsLoaded(currentImagePath, content.strokeAsset))
        return QImage();
    const auto packed = LayerAssets::Strokes(currentImagePath, content.strokeAsset);
    const double scale = kSide / std::max(box.width(), box.height());
    PixelContent c = content;
    c.cx = c.cy = 0.5;
    c.rotation = 0.0;
    c.size = double(c.w) / std::max(c.w, c.h);
    const QRect part = QRectF(box.topLeft() * scale, box.size() * scale).toAlignedRect();
    const auto r = PixelLayer::drawShared(nullptr, c, packed.get(), qRound(c.w * scale),
                                          qRound(c.h * scale), 0, part);
    PixelLayer::Bitmap b;
    b.w = r->w;
    b.h = r->h;
    b.px = r->px;
    return PixelLayer::toImage(b);
}

void DevelopProperties::setLayerThumb(const QString &asset, const QImage &thumb)
{
    if (asset.isEmpty() || thumb.isNull() || layerThumbs.value(asset) == thumb) return;
    layerThumbs.insert(asset, thumb);
    const EditStack s = stackCache.value(currentImagePath);
    for (int i = 1; i < s.scopes.size(); ++i)
        if (scopeHeader && s.scopes.at(i).pixels.asset == asset)
            scopeHeader->setThumb(i, thumb);
}

void DevelopProperties::setMaskThumbs(const QString &fPath,
                                      const QHash<QString, QImage> &thumbs)
{
    if (fPath != currentImagePath) return;
    const QStringList names = currentScopeNames();
    for (auto it = thumbs.constBegin(); it != thumbs.constEnd(); ++it) {
        const int i = int(names.indexOf(it.key()));
        if (i < 1) continue;                            // renamed or deleted since
        if (maskThumbs.value(it.key()) == it.value()) continue;
        maskThumbs.insert(it.key(), it.value());
        if (scopeHeader) scopeHeader->setThumb(i, it.value());
    }
}

QImage DevelopProperties::layerThumb(const EditStack &s, int index) const
{
    if (index == 0) {
        /* The photo as the thumbnails show it. */
        if (!mw || !mw->dm) return QImage();
        const int row = mw->dm->rowForKey(-1, currentImagePath);
        if (row < 0) return QImage();
        const QVariant icon = mw->dm->index(row, 0).data(Qt::DecorationRole);
        return icon.value<QIcon>().pixmap(96, 96).toImage();
    }
    if (index >= s.scopes.size()) return QImage();
    const EditScope &l = s.scopes.at(index);
    if (l.pixels.isPaint() || l.pixels.isDrawing()) return paintThumb(l.pixels);
    return l.isPixelLayer() ? layerThumbs.value(l.pixels.asset) : maskThumbs.value(l.name);
}

QSet<QString> DevelopProperties::layerAssetsInUse(const QString &source, bool *complete) const
{
/*
    Every layer asset anything can still ask for: the recipe and each version's, as held
    here AND as saved, and every History step's, in memory and in the index. What is not in
    the answer is deleted (LayerAssets::Prune), and those pixels exist nowhere else, so
    *complete goes false on the slightest doubt -- a sidecar that does not open, a recipe
    that was repaired or comes from a newer Winnow -- and then nothing may be.

    A HISTORY STEP DOES NOT KEEP A BAKED PICTURE: five bakes of a 50 MP photo would be
    750 MB beside it, and one can be made again. Going back to such a step shows the
    layers it was made from (buildStackJob), and the panel offers to bake them.
*/
    QSet<QString> ids;
    bool sure = true;
    auto recipe = [&](const QString &blob) {
        if (blob.isEmpty()) return;
        EditStack::Status st = EditStack::Status::Absent;
        QStringList issues;
        const EditStack s = EditStack::fromBase64(blob, &st, &issues);
        if (st != EditStack::Status::Ok || !issues.isEmpty()) sure = false;
        ids.unite(s.assetIds());
    };
    const QString sidecar = FileOps::existingSidecar(source);
    if (!sidecar.isEmpty()) {
        QFile f(sidecar);
        if (!f.open(QIODevice::ReadOnly)) sure = false;
    }
    QStringList keys{source};
    recipe(Metadata::readDevelopSidecar(source));
    VersionSet::Status vs = VersionSet::Status::Absent;
    const VersionSet set = Versions::read(source, VersionSet::Detail::Recipe, &vs);
    if (vs != VersionSet::Status::Ok && vs != VersionSet::Status::Absent) sure = false;
    for (const ImageVersion &v : set.versions) {
        recipe(v.develop);
        keys << VersionKey::make(source, v.id);
    }
    /* A version made this session and not saved yet has no record above. */
    for (auto it = stackCache.constBegin(); it != stackCache.constEnd(); ++it)
        if (VersionKey::sourceOf(it.key()) == source) {
            ids.unite(it->assetIds());
            if (!keys.contains(it.key())) keys << it.key();
        }
    if (previewActive) ids.unite(previewStack.assetIds());
    for (const QString &key : std::as_const(keys)) {
        QVector<HistoryEntry> steps;
        if (history) steps = history->entries(key);
        QVector<HistoryEntry> saved;
        int pos = -1;
        QString stamp;
        bool unreadable = false;
        if (HistoryStore::load(key, saved, pos, stamp, &unreadable)) steps += saved;
        else if (unreadable) sure = false;
        for (const HistoryEntry &e : std::as_const(steps))
            ids.unite(e.stack.assetIds(/*baked*/false));
    }
    if (complete) *complete = sure;
    return ids;
}
