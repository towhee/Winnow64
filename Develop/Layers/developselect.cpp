#include "Develop/Properties/developproperties.h"
#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/Layers/textbox.h"
#include "Utilities/popup.h"
#include <algorithm>
#include <functional>
#include <QHash>

/*
    THE ANNOTATIONS SELECTED ON THE PHOTO WITH NO TOOL IN HAND. "Annotation" is what the
    user reads for a text, a shape or a stroke of paint; in code it is an item. ItemPicker
    shows it and takes the clicks; it is kept here. "Text and Shapes" under "Layers in
    Develop" in notes/Documentation.md. What only strokes have is in developstrokes.cpp.

    IT NARROWS WHAT THE PANEL IS ABOUT (rowItems): with some selected its rows change
    those, and with one X, Y, its size and Rotation are that one's too. With none all of
    it is about the whole layer.

    WHAT IS SELECTED HAS HANDLES (ItemPicker, ItemHandles), of several each its
    own. What they do goes to onItemPlaced. A drag inside one, or an arrow key, moves all
    that are selected (onItemsMoved, onItemsNudged). One drag is one History step.

    ALIGN in the panel lines up those that are selected with each other, or spaces them
    evenly (onItemsAligned).

    TAB SELECTS THE NEXT ONE, on whatever layer it is (onNextItem), and a zoomed photo is
    panned to it.

    THOSE ON THE OTHER LAYERS THAT SHOW can be clicked too, whichever layer is selected:
    that selects the layer with it (onItemElsewhereClicked). With Cmd/Ctrl it is selected
    along with the others and the layer stays (selectedElsewhere). Delete, a drag inside one
    and the arrow keys are for all of them, on every layer. The panel, Align and the handles
    are for those on the selected layer.

    IT IS NOT THE TOOLS'. They have one in hand (inHand), and while one of them is up
    nothing is selected here. The Text tool is for a new text, unless it is to change the
    words of one (pickUpText), and the Shape tool starts on all that are selected
    (heldShapes), each with its handles and one of them in hand. When they are put away
    what they had is selected.

    THE SELECT BUTTON in the panel lists what is on the layer (fillItemList). What is
    chosen there is selected, with its handles (onItemsChosen).

    Not in the recipe and no History step, like the selected layer.
*/

QVector<int> DevelopProperties::selectedItems() const
{
    /* In the order they were clicked. */
    if (layerToolMode != LayerTool::Off || selection.at.isEmpty() ||
        selection.path != currentImagePath || selection.layer != activeLayerName())
        return {};
    return thereOn(activePixels(), selection.at);
}

QVector<LayerItems::Layer> DevelopProperties::selectedElsewhere() const
{
    /* Along with selectedItems: with none on the selected layer there are none. Those on a
       layer that was hidden do not count, since they are not seen. */
    if (selection.others.isEmpty() || selectedItems().isEmpty()) return {};
    QVector<LayerItems::Layer> r;
    for (LayerItems::Layer &l : LayerItems::shownLayersOf(
             stackCache.value(currentImagePath), activeScopeIndex,
             [this](const PixelContent &c) {
                 return layerProblem(c, /*toWorkOn=*/true).isEmpty();
             })) {
        for (const OnLayer &on : selection.others)
            if (on.layer == l.name) l.selected << thereOn(l.content, on.at);
        if (!l.selected.isEmpty()) r << l;
    }
    return r;
}

void DevelopProperties::selectItems(const QVector<int> &at)
{
    selection = {currentImagePath, activeLayerName(), at, {}};
}

EditScope *DevelopProperties::layerCalled(const QString &name)
{
    const auto it = stackCache.find(currentImagePath);
    if (it == stackCache.end()) return nullptr;
    for (int i = 1; i < it->scopes.size(); ++i)
        if (it->scopes.at(i).name == name) return &it->scopes[i];
    return nullptr;
}

void DevelopProperties::followElsewhere(const EditStack &was, const EditStack &now)
{
    /* After a History step: the same ones stay selected on the other layers. */
    auto on = [](const EditStack &s, const QString &name) {
        for (const EditScope &l : s.scopes)
            if (l.name == name && l.isPixelLayer()) return l.pixels;
        return PixelContent();
    };
    for (OnLayer &other : selection.others) {
        const PixelContent a = on(was, other.layer), b = on(now, other.layer);
        if (a.isDrawing() && b.isDrawing()) {
            const auto before = LayerDrawing::ReadItems(a.drawing);
            const auto after = LayerDrawing::ReadItems(b.drawing);
            if (before && after) other.at = LayerItems::whereNow(*before, *after, other.at);
            continue;
        }
        const auto before = strokesOf(a), after = strokesOf(b);
        if (before && after) other.at = StrokeItems::whereNow(*before, *after, other.at);
    }
}

QVector<int> DevelopProperties::rowItems() const
{
    /* The texts, shapes or strokes the panel's rows are about. */
    if (layerToolMode == LayerTool::Text || layerToolMode == LayerTool::Shape)
        return oneIsInHand() ? QVector<int>{itemInHand()} : heldShapes();
    const bool paint = activePixels().isPaint();
    if (paint && layerToolMode == LayerTool::Paint) return {};      // the next stroke
    QVector<int> r = selectedItems();
    if (!r.isEmpty()) {
        std::sort(r.begin(), r.end());
        return r;
    }
    const int n = itemsOn(activePixels());
    for (int i = 0; i < n; ++i) r << i;
    return r;
}

QString DevelopProperties::rowsKey() const
{
    /* Which those are, for History: changes to the same ones are one step. */
    if (layerToolMode != LayerTool::Text && layerToolMode != LayerTool::Shape &&
        selectedItems().isEmpty())
        return QString();
    QStringList at;
    for (int i : rowItems()) at << QString::number(i);
    return "/" + activeLayerName() + "/" + at.join(QLatin1Char(','));
}

bool DevelopProperties::selectOn(const QString &layer, const QVector<int> &at,
                                 const QVector<OnLayer> &others)
{
    if (layer != activeLayerName()) {
        onScopeSelected(layer);
        if (activeLayerName() != layer) return false;
        noteNonMaskInteraction();                   // its mask would hide what is selected
    }
    selectItems(at);
    selection.others = others;
    syncLayerPanel();
    return true;
}

void DevelopProperties::syncItemPicker()
{
    /* What can be clicked on the photo: nothing while a tool is up, while the layer is
       hidden, or while the photo shows something else than the recipe (Before, or a
       preset under the pointer). */
    if (selection.path != currentImagePath || selection.layer != activeLayerName())
        selection = {};
    const EditScope *l = activeIsPixelLayer() ? activeScope() : nullptr;
    const bool any = l && l->enabled && !previewActive &&
                     layerToolMode == LayerTool::Off &&
                     (l->pixels.isDrawing() || l->pixels.isPaint()) &&
                     layerProblem(l->pixels, /*toWorkOn=*/true).isEmpty();
    /* And what is on the other layers that show. */
    QVector<LayerItems::Layer> others;
    if (!previewActive && layerToolMode == LayerTool::Off && !currentImagePath.isEmpty())
        others = LayerItems::shownLayersOf(stackCache.value(currentImagePath),
                                           activeScopeIndex, [this](const PixelContent &c) {
            return layerProblem(c, /*toWorkOn=*/true).isEmpty();
        });
    for (const LayerItems::Layer &on : selectedElsewhere())
        for (LayerItems::Layer &l : others)
            if (l.name == on.name) l.selected = on.selected;
    for (LayerItems::Layer &l : others) l.content = wholePaint(l.content);
    emit itemsOnPhoto(any ? wholePaint(l->pixels) : PixelContent(),
                      any ? selectedItems() : QVector<int>(), others);
}

void DevelopProperties::onItemElsewhereClicked(const QString &layer, int i, bool toggle)
{
    if (G::isLogger) G::log("DevelopProperties::onItemElsewhereClicked", layer);
    if (currentImagePath.isEmpty() || layerToolMode != LayerTool::Off) return;
    if (toggle && !selectedItems().isEmpty()) {
        /* Along with what is selected, or not any more. The selected layer stays. */
        QVector<OnLayer> now;
        bool had = false;
        for (const LayerItems::Layer &l : selectedElsewhere()) {
            OnLayer on{l.name, l.selected};
            if (l.name == layer) {
                had = true;
                if (!on.at.removeOne(i)) on.at << i;
            }
            if (!on.at.isEmpty()) now << on;
        }
        if (!had) now << OnLayer{layer, {i}};
        selection.others = now;
        syncLayerPanel();
        return;
    }
    if (selectOn(layer, {i})) hintSelected();
}

void DevelopProperties::onItemClicked(int i, bool toggle)
{
    if (G::isLogger) G::log("DevelopProperties::onItemClicked", QString::number(i));
    if (currentImagePath.isEmpty() || layerToolMode != LayerTool::Off) return;
    const QVector<int> had = selectedItems();
    QVector<int> now = had;
    if (!toggle) now = {i};
    else if (!now.removeOne(i)) now << i;
    QVector<OnLayer> others;
    if (toggle)
        for (const LayerItems::Layer &l : selectedElsewhere()) others << OnLayer{l.name, l.selected};
    if (now == had && selection.others.isEmpty()) return;
    if (now.isEmpty() && !others.isEmpty()) {
        /* The last one on this layer: the layer of the others is the selected one now. */
        const OnLayer next = others.takeLast();
        selectOn(next.layer, next.at, others);
        return;
    }
    selectItems(now);
    selection.others = others;
    syncLayerPanel();
    if (!now.isEmpty()) hintSelected();
}

void DevelopProperties::hintSelected()
{
    if (activePixels().isPaint())
        hintToolUse(tr("Drag the stroke or use the arrow keys to move it. Drag a corner to "
                       "size it, or the round handle to turn it. %1 paints another, and Esc "
                       "selects none.")
                        .arg(QKeySequence("Shift+B").toString(QKeySequence::NativeText)),
                    "Develop/strokeSelectHintCount");
    else if (LayerDrawing::HasText(activePixels().drawing))
        hintToolUse(tr("Drag the text or use the arrow keys to move it. Drag a corner to "
                       "size it, or the round handle to turn it. Double-click it to edit "
                       "the words. Esc selects none."),
                    "Develop/textSelectHintCount");
    else
        hintToolUse(tr("Drag the shape or use the arrow keys to move it. Drag a handle to "
                       "change it. %1 draws another, and Esc selects none.")
                        .arg(QKeySequence("Shift+U").toString(QKeySequence::NativeText)),
                    "Develop/shapeSelectHintCount");
}

void DevelopProperties::onNextItem(bool back)
{
/*
    Tab: the one drawn after the one selected last, and after the last on a layer the first
    on the next layer up, which is then the selected layer. Shift + Tab goes the other way.
    With the Shape tool it is the next shape, taken in hand.
*/
    if (G::isLogger) G::log("DevelopProperties::onNextItem");
    const bool tool = layerToolMode == LayerTool::Shape;
    const QVector<int> had = selectedItems();       // none while a tool is up
    if (currentImagePath.isEmpty() || (tool ? !shapeInHand() : had.isEmpty())) return;
    EditStack s = stackCache.value(currentImagePath);
    for (EditScope &l : s.scopes)
        if (l.isPixelLayer()) l.pixels = wholePaint(l.pixels);
    const auto all = LayerItems::spotsOf(s, tool, [this](const PixelContent &c) {
        return layerProblem(c, /*toWorkOn=*/true).isEmpty();
    });
    const LayerItems::Spot now{activeScopeIndex, tool ? itemInHand() : had.last()};
    const LayerItems::Spot next = LayerItems::nextOf(all, now, back);
    if (next == now) {
        if (G::popup)
            G::popup->showPopup(tool ? tr("There is no other shape to select.")
                                     : tr("There is no other annotation to select."),
                                2000);
        return;
    }
    const QString layer = s.scopes.at(next.scope).name;
    if (tool) takeShape(next.scope, next.item);
    else if (!selectOn(layer, {next.item})) return;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (frame.isEmpty() || activeLayerName() != layer) return;
    QPolygonF at;
    for (const QPointF &p : LayerTransform::corners(oneItem(next.item), frame))
        at << QPointF(p.x() / frame.width(), p.y() / frame.height());
    emit annotationReached(at);
}

void DevelopProperties::selectNoItems()
{
    if (selection.at.isEmpty()) return;
    selection = {};
    syncLayerPanel();
}

void DevelopProperties::deleteSelectedItems()
{
/*
    What is selected, on every layer, and a layer when nothing else is on it. One History
    step.
*/
    if (G::isLogger) G::log("DevelopProperties::deleteSelectedItems");
    const QVector<int> of = selectedItems();
    if (of.isEmpty()) return;
    if (QVector<LayerItems::Layer> all = selectedElsewhere(); !all.isEmpty()) {
        all.append({activeLayerName(), activePixels(), of});
        deleteOnLayers(all);
        return;
    }
    const bool all = of.size() == itemsOn(activePixels());
    selection = {};
    if (all) deleteScope();
    else deleteItems(of);
}

void DevelopProperties::deleteItems(QVector<int> of)
{
    const PixelContent was = activePixels();
    const auto items = activeItems();
    flushMaskAutoCommit();
    flushPropagation();
    if (const auto strokes = strokesOf(was)) {
        activeScope()->pixels = StrokeItems::without(was, *strokes, of);
        if (of.size() > 1) noteEdit(tr("Delete strokes"), QString::number(of.size()));
        else noteEdit(tr("Delete stroke"));
        syncLayerPanel();
        showPaintThumbs();
        emit paramsChanged();
        packIfLong();
        return;
    }
    const bool text = LayerDrawing::HasText(was.drawing);
    const QString what = of.size() > 1 ? QString::number(of.size())
        : text ? wordsName(items->at(size_t(of.first())).drawing->text)
        : ShapeEdit::nameOf(ShapeEdit::typeOf(*items->at(size_t(of.first())).drawing));
    std::sort(of.begin(), of.end(), std::greater<int>());
    EditScope *l = activeScope();
    for (int i : of) l->pixels = LayerItems::without(l->pixels, i);
    takeItem(-1);
    nameDrawn(was);
    noteEdit(of.size() > 1 ? text ? tr("Delete texts") : tr("Delete shapes")
                           : text ? tr("Delete text") : tr("Delete shape"), what);
    refreshScopeList();
    syncLayerPanel();
    emit paramsChanged();
}

void DevelopProperties::deleteOnLayers(const QVector<LayerItems::Layer> &from)
{
    flushMaskAutoCommit();
    flushPropagation();
    if (maskPanelOpen) cancelMaskTool();        // as in deleteScope
    selection = {};
    takeItem(-1);
    EditStack &s = stackCache[currentImagePath];
    const bool mirrored = propagateScopesBase.size() == s.scopes.size();
    int active = activeScopeIndex, count = 0;
    for (int i = int(s.scopes.size()) - 1; i > 0; --i) {
        const auto on = std::find_if(from.cbegin(), from.cend(),
            [&](const LayerItems::Layer &l) { return l.name == s.scopes.at(i).name; });
        if (on == from.cend()) continue;
        count += int(on->selected.size());
        const PixelContent was = s.scopes.at(i).pixels;
        if (on->selected.size() == itemsOn(was)) {
            /* The layer goes with the last on it. As in dropActiveLayer, what
               diffLinkedScopes compares with gets the same change, but it has to see that
               a linked one went. */
            if (mirrored && s.scopes.at(i).link.isEmpty()) propagateScopesBase.removeAt(i);
            s.scopes.removeAt(i);
            if (i < active) --active;
            continue;
        }
        QVector<int> of = on->selected;
        if (const auto strokes = strokesOf(was)) {
            s.scopes[i].pixels = StrokeItems::without(was, *strokes, of);
            continue;
        }
        std::sort(of.begin(), of.end(), std::greater<int>());
        for (int k : of) s.scopes[i].pixels = LayerItems::without(s.scopes.at(i).pixels, k);
        activeScopeIndex = i;                   // the one nameDrawn is about
        nameDrawn(was);
    }
    activeScopeIndex = qBound(0, active, int(s.scopes.size()) - 1);
    selectedMaskIndex = -1;
    noteScopeEdit(QString(), tr("Delete annotations"), QString::number(count));
    refreshScopeList();
    buildTree();
    syncLayerPanel();
    emit paramsChanged();
}

/* ---- Dragged, by a handle or as a whole ---- */

/* What History calls it. */
static QString MoveName(const PixelContent &of, int n)
{
    const bool text = LayerDrawing::HasText(of.drawing);
    if (of.isPaint()) return n > 1 ? DevelopProperties::tr("Move strokes")
                                   : DevelopProperties::tr("Move stroke");
    if (n > 1) return text ? DevelopProperties::tr("Move texts")
                           : DevelopProperties::tr("Move shapes");
    return text ? DevelopProperties::tr("Move text") : DevelopProperties::tr("Move shape");
}

void DevelopProperties::onItemPlaced(int i, const PixelContent &content, bool done)
{
/*
    A text, a shape or a stroke as the drag of its handle has it, on a layer of its own
    (LayerItems, StrokeItems).
    i is its place on the layer, or -1 for the text the Text tool has. The Shape tool, which
    draws as well, has onShaped.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (const PixelContent c = activePixels(); c.isPaint()) {
        if (currentImagePath.isEmpty() || thereOn(c, {i}).isEmpty()) return;
        beginItemDrag({i});
        const auto had = strokesOf(itemDrag.before);
        const auto with = !had ? std::nullopt
            : StrokeItems::changed(itemDrag.before, *had, frame, [&](PixelContent &one, int k) {
                  if (k != i) return false;
                  one = content;
                  return true;
              });
        if (with) activeScope()->pixels = *with;
        if (done) endItemDrag();
        else syncLayerPanel();
        emit paramsChanged();
        if (done) packIfLong();
        return;
    }
    if (i < 0) i = itemInHand();
    auto there = [this, i]() -> std::shared_ptr<const LayerDrawing::Drawing> {
        const auto items = activeItems();
        return items && i >= 0 && i < int(items->size()) ? items->at(size_t(i)).drawing
                                                         : nullptr;
    };
    const auto now = LayerDrawing::Read(content.drawing);
    if (currentImagePath.isEmpty() || frame.isEmpty() || !now || !there()) return;
    beginItemDrag({i});
    /* Typed on while it was dragged: the words stay, and the drag goes no further. */
    EditScope *l = activeScope();
    if (const auto d = there(); l && d && d->kind == now->kind && d->text == now->text)
        if (const auto with = LayerItems::put(l->pixels, i, content, frame))
            l->pixels = *with;
    if (done) endItemDrag();
    else syncLayerPanel();                      // its numbers run along
    emit paramsChanged();
}

void DevelopProperties::beginItemDrag(const QVector<int> &of,
                                      const QVector<LayerItems::Layer> &others)
{
    if (itemDrag.of == of) return;
    endText();                                  // what was typed is a step of its own
    itemDrag = {of, activePixels(), others};
}

/* How many that is, on all layers. */
static int CountOf(const QVector<int> &of, const QVector<LayerItems::Layer> &others)
{
    int n = int(of.size());
    for (const LayerItems::Layer &l : others) n += int(l.selected.size());
    return n;
}

void DevelopProperties::endItemDrag()
{
    /* The drag is over, or something else needs the recipe settled: it stays as it is. */
    if (itemDrag.of.isEmpty()) return;
    if (G::isLogger) G::log("DevelopProperties::endItemDrag");
    const QVector<int> of = itemDrag.of;
    const PixelContent before = itemDrag.before;
    const QVector<LayerItems::Layer> others = itemDrag.others;
    itemDrag = {};
    if (!others.isEmpty()) {
        bool moved = activePixels() != before;
        for (const LayerItems::Layer &l : others)
            if (const EditScope *is = layerCalled(l.name)) moved |= is->pixels != l.content;
        if (moved)
            noteScopeEdit(QString(), tr("Move annotations"),
                          QString::number(CountOf(of, others)));
        syncLayerPanel();
        showPaintThumbs();
        return;
    }
    if (of.size() > 1) {                        // only moved: a handle is of one
        if (activePixels() != before)
            noteEdit(MoveName(before, int(of.size())), QString::number(of.size()));
        syncLayerPanel();
        showPaintThumbs();
        return;
    }
    const int i = of.first();
    if (before.isPaint()) {
        QString value;
        if (const QString name = strokeChangeName(before, activePixels(), i, value);
            !name.isEmpty())
            noteEdit(name, value);
        syncLayerPanel();
        showPaintThumbs();
        return;
    }
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const auto had = LayerDrawing::ReadItems(before.drawing);
    const auto items = activeItems();
    if (!had || !items || frame.isEmpty() || i >= int(had->size()) ||
        i >= int(items->size()))
        return;
    const PixelContent was = LayerItems::alone(before, had->at(size_t(i)), frame);
    const PixelContent is = oneItem(i);
    QString value;
    if (const QString name = itemChangeName(was, is, value); !name.isEmpty())
        noteEdit(name, value);
    /* The next text starts as large, as after the Size row. A shape's size is its own. */
    const auto a = LayerDrawing::Read(was.drawing), b = LayerDrawing::Read(is.drawing);
    if (a && b && b->kind == LayerDrawing::Kind::Text && std::abs(a->size - b->size) > 1e-9)
        rememberTextStyle(*b, LayerTransform::unitOf(is, frame) /
                                  std::max(frame.width(), frame.height()));
    if (layerToolMode == LayerTool::Text && layerPanel)
        layerPanel->textRows()->words()->passUndoOn();
    syncLayerPanel();
    showPaintThumbs();
}

bool DevelopProperties::moveItems(const PixelContent &from, const QVector<int> &of,
                                  const QVector<LayerItems::Layer> &others, QPointF by)
{
    /* One by one and not the layer, so that what was erased stays where it is, as when
       one is moved in the Shape tool. */
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (of.isEmpty() || frame.isEmpty()) return false;
    auto move = [&](EditScope *l, const PixelContent &was, const QVector<int> &at) {
        if (!l || l->pixels.isDrawing() != was.isDrawing() ||
            l->pixels.isPaint() != was.isPaint())
            return false;
        if (by.isNull()) {                      // back where it began, to the digit
            l->pixels = was;
            return true;
        }
        if (was.isPaint()) {
            const auto strokes = strokesOf(was);
            const auto with = !strokes ? std::nullopt
                : StrokeItems::changed(was, *strokes, frame, [&](PixelContent &one, int i) {
                      if (!at.contains(i)) return false;
                      one = LayerTransform::moved(one, by, false, frame);
                      return true;
                  });
            if (with) l->pixels = *with;
            return with.has_value();
        }
        const auto with = LayerItems::changed(was, frame, [&](PixelContent &one, int i) {
            if (!at.contains(i)) return false;
            one = LayerTransform::moved(one, by, false, frame);
            return true;
        });
        if (with) l->pixels = *with;
        return with.has_value();
    };
    bool any = move(activeScope(), from, of);
    for (const LayerItems::Layer &l : others)
        any |= move(layerCalled(l.name), l.content, l.selected);
    return any;
}

void DevelopProperties::onItemsGrabbed()
{
    endItemDrag();              // a drag that was cut short is no part of this one
}

void DevelopProperties::onItemsMoved(QPointF by, bool done)
{
    /* All that are selected, from where they were when the drag began. */
    const QVector<int> of = selectedItems();
    if (currentImagePath.isEmpty() || of.isEmpty()) return;
    beginItemDrag(of, selectedElsewhere());
    moveItems(itemDrag.before, of, itemDrag.others, by);
    if (done) endItemDrag();
    else syncLayerPanel();                      // X and Y run along
    emit paramsChanged();
    if (done) packIfLong();
}

QVector<int> DevelopProperties::itemsToMove() const
{
    /* Those that are selected, or the several that the Shape tool has. */
    return layerToolMode == LayerTool::Shape ? heldShapes() : selectedItems();
}

void DevelopProperties::onItemsAligned(int how)
{
/*
    The panel's Align menu. Each is moved by itself, as in moveItems, so what was erased
    stays where it is.
*/
    if (G::isLogger) G::log("DevelopProperties::onItemsAligned", QString::number(how));
    const QVector<int> of = itemsToMove();
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    EditScope *l = activeScope();
    if (currentImagePath.isEmpty() || frame.isEmpty() || !l || !activeItems() ||
        of.size() < 2)
        return;
    using LayerItems::LineUp;
    const bool spaces = LineUp(how) == LineUp::SpaceAcross || LineUp(how) == LineUp::SpaceDown;
    const auto with = LayerItems::linedUp(l->pixels, of, LineUp(how), frame);
    if (!with || *with == l->pixels) {
        if (G::popup)
            G::popup->showPopup(!with ? tr("They could not be moved.")
                                : spaces ? tr("They are already evenly spaced.")
                                         : tr("They are already lined up that way."), 2500);
        return;
    }
    l->pixels = *with;
    noteEdit(LayerDrawing::HasText(l->pixels.drawing) ? tr("Align texts")
                                                      : tr("Align shapes"),
             LayerPanel::alignName(how));
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
}

void DevelopProperties::onItemsNudged(QPointF by)
{
    /* An arrow key. Those pressed in a row are one step. */
    if (currentImagePath.isEmpty()) return;
    const QVector<int> of = itemsToMove();
    const QVector<LayerItems::Layer> others = selectedElsewhere();
    if (!moveItems(activePixels(), of, others, by)) return;
    const int n = CountOf(of, others);
    QString key = "layer/nudge" + rowsKey();
    for (const LayerItems::Layer &l : others) {
        key += "/" + l.name;
        for (int i : l.selected) key += "," + QString::number(i);
    }
    if (!others.isEmpty())
        noteScopeEdit(QString(), tr("Move annotations"), QString::number(n), key);
    else
        noteEdit(MoveName(activePixels(), n), n > 1 ? QString::number(n) : QString(), key);
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
    packIfLong();
}

/* ---- Several in the Shape tool ---- */

QVector<int> DevelopProperties::heldShapes() const
{
    /* Only on the layer they were taken on, and while one of them is in hand: a new shape,
       or a click on one, is about that one alone. */
    if (layerToolMode != LayerTool::Shape || together.size() < 2 ||
        inHand.path != currentImagePath || inHand.layer != activeLayerName() ||
        !shapeInHand() || !together.contains(itemInHand()))
        return {};
    const auto items = activeItems();
    QVector<int> r;
    for (int i : together)
        if (i >= 0 && i < int(items->size()) && items->at(size_t(i)).drawing) r << i;
    std::sort(r.begin(), r.end());
    return r.size() > 1 ? r : QVector<int>();
}

void DevelopProperties::syncOthersInHand()
{
    QVector<ShapeTool::Other> others;
    for (int i : heldShapes())
        if (i != itemInHand()) others.append({i, oneItem(i)});
    emit othersInHand(others);
}

void DevelopProperties::onShapeTaken(int i)
{
    if (!heldShapes().contains(i)) return;
    takeItem(i);
    rememberActiveShape();
    syncLayerPanel();
}

/* ---- The Select menu ---- */

void DevelopProperties::fillItemList(LayerPanel::State &st) const
{
    /* What is on the layer, in the order it was drawn. Those that would read the same are
       numbered. */
    if (!activeIsPixelLayer()) return;
    if (activePixels().isPaint()) {
        const QVector<int> now = selectedItems();
        const int n = itemsOn(activePixels());
        for (int i = 0; i < n; ++i)
            st.items.append({i, n > 1 ? tr("Stroke %1").arg(i + 1) : tr("Stroke"),
                             now.contains(i)});
        return;
    }
    const auto items = activeItems();
    if (!items) return;
    const bool tool = layerToolMode == LayerTool::Text || layerToolMode == LayerTool::Shape;
    const QVector<int> now = tool ? rowItems() : selectedItems();
    QHash<QString, int> times, nth;
    for (int i = 0; i < int(items->size()); ++i) {
        const auto &d = items->at(size_t(i)).drawing;
        if (!d) continue;                               // from a newer Winnow
        const QString name = d->kind == LayerDrawing::Kind::Text
            ? wordsName(d->text) : ShapeEdit::nameOf(ShapeEdit::typeOf(*d));
        st.items.append({i, name, now.contains(i)});
        ++times[name];
    }
    for (LayerPanel::Item &item : st.items)
        if (times.value(item.name) > 1)
            item.name += QLatin1Char(' ') + QString::number(++nth[item.name]);
}

void DevelopProperties::onItemsPointed(const QVector<int> &at)
{
    /* In the Select menu. While the photo shows something else than the recipe (Before)
       they may not be there. */
    const bool there = !at.isEmpty() && activeIsPixelLayer() && !previewActive;
    emit itemsPointed(there ? wholePaint(activePixels()) : PixelContent(),
                      there ? at : QVector<int>());
}

void DevelopProperties::onItemsChosen(const QVector<int> &chosen)
{
/*
    From the Select menu: those are selected. Shapes are in the Shape tool, all of them at
    once, where they can be moved too. Texts and strokes have their handles without a tool.
*/
    if (G::isLogger) G::log("DevelopProperties::onItemsChosen");
    const auto listed = activeItems();
    setLayerTool(LayerTool::Off);           // a text left with no words goes now
    QVector<int> at = chosen;
    if (listed) {
        const auto items = activeItems();
        if (!items) return;
        at = LayerItems::whereNow(*listed, *items, chosen);
    }
    if (at.isEmpty()) return;
    selectItems(at);
    syncLayerPanel();
    if (listed && !LayerDrawing::HasText(activePixels().drawing))
        setLayerTool(LayerTool::Shape);
}
