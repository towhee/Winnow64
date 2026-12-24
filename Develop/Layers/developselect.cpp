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
    user reads for a text, a shape or paint; in code it is an item. Some of those on the
    selected layer, or the paint of a paint layer, which is one item. ItemPicker shows it
    and takes the clicks; it is kept here. "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    IT NARROWS WHAT THE PANEL IS ABOUT (rowItems): with some selected its rows change
    those, and with one X, Y, its size and Rotation are that one's too. With none all of
    it is about the whole layer.

    A SELECTED TEXT OR SHAPE HAS HANDLES (ItemPicker, ItemHandles), of several each its
    own. What they do goes to onItemPlaced. A drag inside one, or an arrow key, moves all
    that are selected (onItemsMoved, onItemsNudged). One drag is one History step.

    ALIGN in the panel lines up those that are selected with each other, or spaces them
    evenly (onItemsAligned).

    TAB SELECTS THE NEXT ONE, on whatever layer it is (onNextItem), and a zoomed photo is
    panned to it.

    THE TEXTS OF THE OTHER LAYERS THAT SHOW can be clicked too, whichever layer is
    selected: that selects the layer with the text (onTextElsewhereClicked).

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
    const PixelContent c = activePixels();
    if (c.isPaint()) return {0};
    const auto items = activeItems();
    QVector<int> r;
    for (int i : selection.at)
        if (items && i >= 0 && i < int(items->size()) &&
            items->at(size_t(i)).drawing) r << i;
    return r;
}

void DevelopProperties::selectItems(const QVector<int> &at)
{
    selection = {currentImagePath, activeLayerName(), at};
}

QVector<int> DevelopProperties::rowItems() const
{
    /* The texts or shapes the panel's rows are about. */
    if (layerToolMode == LayerTool::Text || layerToolMode == LayerTool::Shape)
        return oneIsInHand() ? QVector<int>{itemInHand()} : heldShapes();
    QVector<int> r = selectedItems();
    if (!r.isEmpty()) {
        std::sort(r.begin(), r.end());
        return r;
    }
    if (const auto items = activeItems())
        for (int i = 0; i < int(items->size()); ++i) r << i;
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

bool DevelopProperties::selectOn(const QString &layer, int i)
{
    if (layer != activeLayerName()) {
        onScopeSelected(layer);
        if (activeLayerName() != layer) return false;
        noteNonMaskInteraction();                   // its mask would hide what is selected
    }
    selectItems({i});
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
    /* And the texts of the other layers that show. */
    QVector<LayerItems::Layer> others;
    if (!previewActive && layerToolMode == LayerTool::Off && !currentImagePath.isEmpty())
        others = LayerItems::textLayersOf(stackCache.value(currentImagePath),
                                          activeScopeIndex, [this](const PixelContent &c) {
            return layerProblem(c, /*toWorkOn=*/true).isEmpty();
        });
    emit itemsOnPhoto(any ? l->pixels : PixelContent(), any ? selectedItems()
                                                            : QVector<int>(), others);
}

void DevelopProperties::onTextElsewhereClicked(const QString &layer, int i, bool toggle)
{
    if (G::isLogger) G::log("DevelopProperties::onTextElsewhereClicked", layer);
    if (currentImagePath.isEmpty() || layerToolMode != LayerTool::Off) return;
    if (toggle && !selectedItems().isEmpty()) {
        if (G::popup)
            G::popup->showPopup(tr("That text is on another layer. Only annotations on one "
                                   "layer can be selected together."), 3500);
        return;
    }
    if (selectOn(layer, i)) hintSelected(true);
}

void DevelopProperties::onItemClicked(int i, bool toggle)
{
    if (G::isLogger) G::log("DevelopProperties::onItemClicked", QString::number(i));
    if (currentImagePath.isEmpty() || layerToolMode != LayerTool::Off) return;
    const QVector<int> had = selectedItems();
    QVector<int> now = had;
    if (!toggle) now = {i};
    else if (!now.removeOne(i)) now << i;
    if (now == had) return;
    selectItems(now);
    syncLayerPanel();
    if (!now.isEmpty() && activeItems())
        hintSelected(LayerDrawing::HasText(activePixels().drawing));
}

void DevelopProperties::hintSelected(bool text)
{
    if (text)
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
    const EditStack s = stackCache.value(currentImagePath);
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
    else if (!selectOn(layer, next.item)) return;
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (frame.isEmpty() || activeLayerName() != layer) return;
    QPolygonF at;
    for (const QPointF &p : LayerTransform::corners(oneItem(next.item), frame))
        at << QPointF(p.x() / frame.width(), p.y() / frame.height());
    emit annotationReached(at);
}

bool DevelopProperties::canMoveSelectedItems() const
{
    return activePixels().isDrawing() && !selectedItems().isEmpty();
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
    What is selected, and its layer when nothing else is on it. One History step.
*/
    if (G::isLogger) G::log("DevelopProperties::deleteSelectedItems");
    const QVector<int> of = selectedItems();
    if (of.isEmpty()) return;
    const auto items = activeItems();
    selection = {};
    if (!items || of.size() == int(items->size())) deleteScope();
    else deleteItems(of);
}

void DevelopProperties::deleteItems(QVector<int> of)
{
    const PixelContent was = activePixels();
    const auto items = activeItems();
    flushMaskAutoCommit();
    flushPropagation();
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

/* ---- Dragged, by a handle or as a whole ---- */

/* What History calls it. */
static QString MoveName(const PixelContent &of, int n)
{
    const bool text = LayerDrawing::HasText(of.drawing);
    if (n > 1) return text ? DevelopProperties::tr("Move texts")
                           : DevelopProperties::tr("Move shapes");
    return text ? DevelopProperties::tr("Move text") : DevelopProperties::tr("Move shape");
}

void DevelopProperties::onItemPlaced(int i, const PixelContent &content, bool done)
{
/*
    A text or a shape as the drag of its handle has it, on a layer of its own (LayerItems).
    i is its place on the layer, or -1 for the text the Text tool has. The Shape tool, which
    draws as well, has onShaped.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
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

void DevelopProperties::beginItemDrag(const QVector<int> &of)
{
    if (itemDrag.of == of) return;
    endText();                                  // what was typed is a step of its own
    itemDrag = {of, activePixels()};
}

void DevelopProperties::endItemDrag()
{
    /* The drag is over, or something else needs the recipe settled: it stays as it is. */
    if (itemDrag.of.isEmpty()) return;
    if (G::isLogger) G::log("DevelopProperties::endItemDrag");
    const QVector<int> of = itemDrag.of;
    const PixelContent before = itemDrag.before;
    itemDrag = {};
    if (of.size() > 1) {                        // only moved: a handle is of one
        if (activePixels() != before)
            noteEdit(MoveName(before, int(of.size())), QString::number(of.size()));
        syncLayerPanel();
        showPaintThumbs();
        return;
    }
    const int i = of.first();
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
                                  QPointF by)
{
    /* One by one and not the layer, so that what was erased stays where it is, as when
       one is moved in the Shape tool. */
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    EditScope *l = activeScope();
    if (of.isEmpty() || frame.isEmpty() || !l || !activeItems()) return false;
    if (by.isNull()) {                          // back where it began, to the digit
        l->pixels = from;
        return true;
    }
    const auto with = LayerItems::changed(from, frame, [&](PixelContent &one, int i) {
        if (!of.contains(i)) return false;
        one = LayerTransform::moved(one, by, false, frame);
        return true;
    });
    if (with) l->pixels = *with;
    return with.has_value();
}

void DevelopProperties::onItemsGrabbed()
{
    endItemDrag();              // a drag that was cut short is no part of this one
}

void DevelopProperties::onItemsMoved(QPointF by, bool done)
{
    /* All that are selected, from where they were when the drag began. */
    const QVector<int> of = selectedItems();
    if (currentImagePath.isEmpty() || of.isEmpty() || !activeItems()) return;
    beginItemDrag(of);
    moveItems(itemDrag.before, of, by);
    if (done) endItemDrag();
    else syncLayerPanel();                      // X and Y run along
    emit paramsChanged();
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
    if (!moveItems(activePixels(), of, by)) return;
    const int n = int(of.size());
    noteEdit(MoveName(activePixels(), n), n > 1 ? QString::number(n) : QString(),
             "layer/nudge" + rowsKey());
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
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
       numbered. Paint is one item, as on the photo. */
    if (!activeIsPixelLayer()) return;
    if (activePixels().isPaint()) {
        st.items.append({0, tr("Paint"), !selectedItems().isEmpty()});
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

void DevelopProperties::onItemsChosen(const QVector<int> &chosen)
{
/*
    From the Select menu: those are selected. Shapes are in the Shape tool, all of them at
    once, where they can be moved too. Texts have their handles without a tool, and paint
    shows its border.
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
