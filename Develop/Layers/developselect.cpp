#include "Develop/Properties/developproperties.h"
#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/Layers/textbox.h"
#include <algorithm>
#include <functional>
#include <QHash>

/*
    WHAT IS SELECTED ON THE PHOTO WITH NO TOOL IN HAND: some of the texts or shapes on the
    selected layer, or the paint of a paint layer, which is one item. ItemPicker shows it
    and takes the clicks; it is kept here. "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    IT NARROWS WHAT THE PANEL IS ABOUT (rowItems): with some selected its rows change
    those, and with one X, Y, its size and Rotation are that one's too. With none all of
    it is about the whole layer.

    A SELECTED TEXT OR SHAPE HAS HANDLES (ItemPicker, ItemHandles), of several each its
    own. What they do goes to onItemPlaced, one drag being one History step.

    IT IS NOT THE TOOLS'. They have one in hand (inHand), and while one of them is up
    nothing is selected here. The Text tool starts on the one selected last, and the Shape
    tool on all of them (heldShapes), each with its handles and one of them in hand. When
    they are put away what they had is selected.

    THE SELECT BUTTON in the panel lists what is on the layer (fillItemList). What is
    chosen there is selected and opened for editing (onItemsChosen).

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
    return "/" + at.join(QLatin1Char(','));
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
    emit itemsOnPhoto(any ? l->pixels : PixelContent(), any ? selectedItems()
                                                            : QVector<int>());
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
    if (now.isEmpty() || !activeItems()) return;
    const bool text = LayerDrawing::HasText(activePixels().drawing);
    const QString key = QKeySequence(text ? "Shift+T" : "Shift+U")
                            .toString(QKeySequence::NativeText);
    if (text)
        hintToolUse(tr("Drag a corner to size the text, or the round handle to turn it. "
                       "Cmd/Ctrl + click selects more, and %1 edits the words.").arg(key),
                    "Develop/textSelectHintCount");
    else
        hintToolUse(tr("Drag a handle to change the shape. Cmd/Ctrl + click selects more, "
                       "and %1 moves it or draws another.").arg(key),
                    "Develop/shapeSelectHintCount");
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

/* ---- The handles ---- */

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
    if (itemDrag.at != i) {
        endText();                              // what was typed is a step of its own
        itemDrag = {i, activePixels()};
    }
    /* Typed on while it was dragged: the words stay, and the drag goes no further. */
    EditScope *l = activeScope();
    if (const auto d = there(); l && d && d->kind == now->kind && d->text == now->text)
        if (const auto with = LayerItems::put(l->pixels, i, content, frame))
            l->pixels = *with;
    if (done) endItemDrag();
    else syncLayerPanel();                      // its numbers run along
    emit paramsChanged();
}

void DevelopProperties::endItemDrag()
{
    /* The drag is over, or something else needs the recipe settled: it stays as it is. */
    if (itemDrag.at < 0) return;
    if (G::isLogger) G::log("DevelopProperties::endItemDrag");
    const int i = itemDrag.at;
    const PixelContent before = itemDrag.before;
    itemDrag = {};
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

void DevelopProperties::onShapesNudged(QPointF by)
{
    /* One by one and not the layer, so that what was erased stays where it is, as when
       one is moved. */
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const QVector<int> of = heldShapes();
    if (of.isEmpty() || frame.isEmpty()) return;
    const auto with = LayerItems::changed(activePixels(), frame,
                                          [&](PixelContent &one, int i) {
        if (!of.contains(i)) return false;
        one = LayerTransform::moved(one, by, false, frame);
        return true;
    });
    if (!with) return;
    activeScope()->pixels = *with;
    noteEdit(tr("Move shapes"), QString::number(of.size()), "layer/nudge" + rowsKey());
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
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
    From the Select menu: those are selected, and open for editing. Shapes are in the Shape
    tool, all of them at once, where they can be moved too, and one text has its caret.
    Several texts have their handles without the tool, and paint shows its border.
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
    if (!listed) return;
    if (!LayerDrawing::HasText(activePixels().drawing)) setLayerTool(LayerTool::Shape);
    else if (at.size() == 1) setLayerTool(LayerTool::Text);
}
