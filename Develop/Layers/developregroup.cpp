#include "Develop/Properties/developproperties.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shapeedit.h"
#include "Utilities/popup.h"

/*
    FROM ONE LAYER TO ANOTHER: Move to New Layer, for the text or shape in hand, and Merge
    with Layer Below, for two layers of text or two of shapes. "Text and Shapes" under
    "Layers in Develop" in notes/Documentation.md.

    NEITHER CHANGES HOW THE PHOTO LOOKS, but for which of them is on top. So one that gets
    a layer of its own takes along what its layer does to it: the adjustments, the opacity
    and what was erased or blurred. And two layers are only merged when neither does
    anything the other does not, or the user is told why not (drawnCommands).

    The layer's menu greys a command that cannot be used, and says why. The Develop menu,
    where macOS shows no tooltips, leaves it on, and a popup says it.
*/

DrawnCommands DevelopProperties::drawnCommands() const
{
    DrawnCommands c;
    const auto items = activeItems();
    if (!items) {
        c.moveWhyNot = c.mergeWhyNot =
            tr("This works on a layer of text or shapes. Select one in Layers first.");
        return c;
    }
    const EditStack s = stackCache.value(currentImagePath);
    const EditScope &l = s.scopes.at(activeScopeIndex);
    const bool text = LayerDrawing::HasText(l.pixels.drawing);

    c.move = text ? tr("Move text to new layer") : tr("Move shape to new layer");
    c.moveTip = text
        ? tr("Put the selected text on a layer of its own, above this one. It looks the "
             "same: it takes this layer's adjustments, opacity and erasing along.")
        : tr("Put the selected shape on a layer of its own, above this one. It looks the "
             "same: it takes this layer's adjustments, opacity and erasing along.");
    if (items->size() < 2)
        c.moveWhyNot = text ? tr("This is the only text on its layer.")
                            : tr("This is the only shape on its layer.");
    else if (selectedItems().size() > 1 || !heldShapes().isEmpty() ||
             !selectedElsewhere().isEmpty())
        c.moveWhyNot = text ? tr("Several texts are selected. Click the one to move.")
                            : tr("Several shapes are selected. Click the one to move.");
    else if (!oneIsInHand()) {
        const bool other = layerToolMode != LayerTool::Off &&
                           layerToolMode != LayerTool::Text &&
                           layerToolMode != LayerTool::Shape;
        c.moveWhyNot = other
            ? text ? tr("Select the text first: press Esc to put the tool away, then click "
                        "the text.")
                   : tr("Select the shape first: press Esc to put the tool away, then click "
                        "the shape.")
            : text ? tr("Select the text first: click it on the photo.")
                   : tr("Select the shape first: click it on the photo.");
    }

    auto why = [&]() -> QString {
        if (activeScopeIndex < 2)
            return tr("There is no layer below this one, only the photo.");
        const EditScope &below = s.scopes.at(activeScopeIndex - 1);
        c.mergeTip = text
            ? tr("Put this layer's text on \"%1\", the layer below, on top of what is there.")
                  .arg(below.name)
            : tr("Put this layer's shapes on \"%1\", the layer below, on top of what is "
                 "there.").arg(below.name);
        if (!below.isPixelLayer() || !below.pixels.isDrawing() ||
            LayerDrawing::HasText(below.pixels.drawing) != text)
            return text ? tr("The layer below, \"%1\", is not one of text. Drag this layer to "
                             "just above one that is.").arg(below.name)
                        : tr("The layer below, \"%1\", is not one of shapes. Drag this layer "
                             "to just above one that is.").arg(below.name);
        for (const EditScope *one : {&l, &below}) {
            if (!one->enabled)
                return tr("\"%1\" is hidden. Click its eye in Layers to show it first.")
                    .arg(one->name);
            if (!one->params.isIdentity() || !one->components.isEmpty())
                return tr("\"%1\" has adjustments, which would change what is on the other "
                          "layer too. Reset them first.").arg(one->name);
            if (one->pixels.hasStrokes())
                return tr("\"%1\" was erased, painted or blurred on, which would reach what is "
                          "on the other layer too.").arg(one->name);
        }
        const int a = qRound(l.opacity * 100.0f), b = qRound(below.opacity * 100.0f);
        if (a != b)
            return tr("The two layers have different opacities, %1 and %2. Make them the same "
                      "first.").arg(a).arg(b);
        const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
        if (frame.isEmpty())
            return tr("The photo is still being prepared for Develop. Try again in a moment.");
        if (LayerItems::joined(below.pixels, l.pixels, frame)) return QString();
        const auto there = LayerDrawing::ReadItems(below.pixels.drawing);
        if (there && there->size() + items->size() > size_t(LayerDrawing::kMostItems))
            return tr("Together they have more than the %1 a layer can hold.")
                .arg(LayerDrawing::kMostItems);
        return tr("One layer cannot hold what is on both: it is too much text, was made too "
                  "small, or is from a newer version of Winnow.");
    };
    c.mergeWhyNot = why();
    return c;
}

bool DevelopProperties::settleDrawn()
{
    /* What is being typed or drawn is a step of its own, before the command's. A text
       with no words goes, and its layer with the last: there is then nothing to do it to,
       and the layer that is selected instead was not the one that was meant. */
    const auto had = stackCache.value(currentImagePath).scopes.size();
    endText();
    endShape();
    if (stackCache.value(currentImagePath).scopes.size() == had) return true;
    if (G::popup)
        G::popup->showPopup(tr("That text had no words, so its layer was taken away."), 3500);
    return false;
}

void DevelopProperties::resumeTool(int tool, bool held)
{
    /* The tool that was in hand goes on, on the layer that is selected now. Not Text with
       no text in hand: the next keys would start one. */
    if (tool == LayerTool::Off || (tool == LayerTool::Text && !held)) return;
    shapeFresh = tool == LayerTool::Shape && !held;
    if (tool == LayerTool::Text) pickUpText();
    else setLayerTool(tool);
}

void DevelopProperties::moveToNewLayer()
{
/*
    The one in hand, to a layer directly above its own: over a baked layer it would come
    out of what that covers (insertAboveActive), and not look the same.
*/
    if (G::isLogger) G::log("DevelopProperties::moveToNewLayer");
    if (currentImagePath.isEmpty() || !settleDrawn()) return;
    if (const QString why = drawnCommands().moveWhyNot; !why.isEmpty()) {
        if (G::popup) G::popup->showPopup(why, 4000);
        return;
    }
    const int tool = layerToolMode, i = itemInHand();
    const bool chosen = !selectedItems().isEmpty();
    setLayerTool(LayerTool::Off);
    flushMaskAutoCommit();
    flushPropagation();

    EditScope *l = activeScope();
    const PixelContent was = l->pixels;
    const LayerDrawing::Item item = LayerDrawing::ReadItems(was.drawing)->at(size_t(i));
    EditScope own = *l;
    own.link.clear();
    own.pixels.drawing = LayerDrawing::ToJson(LayerDrawing::Items{item});
    /* Paint is not the object's: it stays where it is, and all else that was brushed
       there goes along. */
    LayerStrokes::List strokes;
    const auto packed = LayerAssets::Strokes(currentImagePath, was.strokeAsset);
    if (packed) strokes = *packed;
    for (const LayerStrokes::Stroke &more : LayerStrokes::FromJson(was.strokes))
        strokes.push_back(more);
    if ((packed || was.strokeAsset.isEmpty()) &&
        LayerStrokes::Paints(strokes, 0, strokes.size())) {
        std::erase_if(strokes, [](const LayerStrokes::Stroke &one) {
            return one.what == LayerStrokes::Do::Paint;
        });
        own.pixels.strokes = strokes.empty()
            ? QString() : LayerStrokes::ToJson(LayerStrokes::ToArray(strokes));
        own.pixels.strokeAsset.clear();
        own.pixels.paintBox = QRectF();
    }

    l->pixels = LayerItems::without(was, i);
    nameDrawn(was);
    own.name = uniqueScopeName(drawnName(own.pixels));
    insertLayer(activeScopeIndex + 1, own);
    takeItem(0);
    if (chosen) selectItems({0});
    noteEdit(LayerDrawing::HasText(own.pixels.drawing) ? tr("Move text to new layer")
                                                       : tr("Move shape to new layer"));
    refreshScopeList();
    buildTree();
    resumeTool(tool, true);
    emit paramsChanged();
    if (own.pixels.strokes.size() > LayerStrokes::kLongJson) emit layerStrokesLong();
}

void DevelopProperties::mergeWithLayerBelow()
{
/*
    What is on the selected layer goes on the one under it, which is then selected, with
    the same one in hand. A name the user gave to either is kept, the lower one's first.
*/
    if (G::isLogger) G::log("DevelopProperties::mergeWithLayerBelow");
    if (currentImagePath.isEmpty() || !settleDrawn()) return;
    if (const QString why = drawnCommands().mergeWhyNot; !why.isEmpty()) {
        if (G::popup) G::popup->showPopup(why, 4000);
        return;
    }
    const int tool = layerToolMode, hand = itemInHand();
    const bool held = oneIsInHand();
    QVector<int> chosen = selectedItems();
    setLayerTool(LayerTool::Off);
    flushMaskAutoCommit();
    flushPropagation();

    const EditScope upper = *activeScope();
    dropActiveLayer(activeScopeIndex - 1);
    EditScope *l = activeScope();
    const PixelContent was = l->pixels;
    const auto with = LayerItems::joined(was, upper.pixels, layerFrame());
    if (!with) return;                          // drawnCommands has tried it
    const bool named = isNamedAs(l->name, drawnName(was)) &&
                       !isNamedAs(upper.name, drawnName(upper.pixels));
    const int under = int(LayerDrawing::ReadItems(was.drawing)->size());
    l->pixels = *with;
    if (named) renameActiveLayer(upper.name);
    else nameDrawn(was);
    takeItem(under + qMax(0, hand));
    for (int &i : chosen) i += under;
    selectItems(chosen);
    noteEdit(tr("Merge layers"), upper.name);
    refreshScopeList();
    buildTree();
    resumeTool(tool, held);
    emit paramsChanged();
}

/* ---- What a layer is called ---- */

QString DevelopProperties::drawnName(const PixelContent &c)
{
    /* After the first text's words, or what the shapes are when they are all the same. */
    QString name;
    if (const auto items = LayerDrawing::ReadItems(c.drawing))
        for (const LayerDrawing::Item &item : *items) {
            if (!item.drawing) continue;
            if (item.drawing->kind == LayerDrawing::Kind::Text) {
                const QString words = wordsName(item.drawing->text);
                return isReservedScopeName(words) ? tr("Text") : words;
            }
            const QString own = ShapeEdit::nameOf(ShapeEdit::typeOf(*item.drawing));
            if (!name.isEmpty() && name != own) return tr("Shapes");
            name = own;
        }
    return name;
}

void DevelopProperties::nameDrawn(const PixelContent &was)
{
    /* For as long as the user has not called it something else: it held `was`. */
    const EditScope *l = activeScope();
    if (!l) return;
    const QString own = drawnName(was), now = drawnName(l->pixels);
    if (own.isEmpty() || now.isEmpty() || own == now || !isNamedAs(l->name, own)) return;
    renameActiveLayer(now);
}
