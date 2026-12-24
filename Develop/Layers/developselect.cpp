#include "Develop/Properties/developproperties.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shapeedit.h"
#include <algorithm>
#include <functional>

/*
    WHAT IS SELECTED ON THE PHOTO WITH NO TOOL IN HAND: some of the texts or shapes on the
    selected layer, or the paint of a paint layer, which is one item. ItemPicker shows it
    and takes the clicks; it is kept here. "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    IT NARROWS WHAT THE PANEL IS ABOUT (rowItems): with some selected its rows change
    those, and with one X, Y, its size and Rotation are that one's too. With none all of
    it is about the whole layer.

    IT IS NOT THE TOOLS'. They have one in hand (inHand), and while one of them is up
    nothing is selected here. The Text and Shape tools start on the one selected last, and
    when they are put away the one they had is selected.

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
        return oneIsInHand() ? QVector<int>{itemInHand()} : QVector<int>();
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
    hintToolUse(text ? tr("The panel changes the selected text. Cmd/Ctrl + click selects "
                          "more, and %1 edits the words.").arg(key)
                     : tr("The panel changes the selected shape. Cmd/Ctrl + click selects "
                          "more, and %1 shows the handles to move and size it.").arg(key),
                "Develop/itemSelectHintCount");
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
    QVector<int> of = selectedItems();
    if (of.isEmpty()) return;
    const PixelContent was = activePixels();
    const auto items = activeItems();
    selection = {};
    if (!items || of.size() == int(items->size())) {
        deleteScope();
        return;
    }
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
