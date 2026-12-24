#include "Develop/Properties/developproperties.h"
#include "Main/mainwindow.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layerrows.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shadowedit.h"
#include "Develop/Layers/textbox.h"
#include "Utilities/popup.h"

using LayerDrawing::Drawing;

/*
    TEXT LAYERS IN THE DEVELOP PANEL: DevelopProperties' part of "Text and Shapes" under
    "Layers in Develop" (notes/Documentation.md). The words are typed in the Layer panel's
    box (TextBox), shown on the photo by the canvas tool (TextTool), and kept here.

    A VISIT is from the first change to a text until the Text tool is put down, another
    text is started or something else needs the recipe settled (endText). All that is
    typed and restyled in it is ONE History step, the making of the layer included: letters
    are not steps, and the box has an undo of its own for them. It is in the sidecar as it
    is typed (touchLayer), so little is lost if the computer stops.

    THERE IS NOTHING UNTIL THERE ARE WORDS. A click on the photo only says where a text
    would start (textFresh, textPlaced), and the first letter puts it on the selected layer,
    if that is one of text, or makes a layer. One left with no words is taken away again,
    and its layer with the last of them. So trying the tool leaves nothing behind.

    THE TOOL AND THE BOX HAVE ONE TEXT, the one in hand, as if it had the layer to itself
    (LayerItems). Without the tool the panel's rows change the texts that are selected on
    the photo (developselect.cpp), or every one on the layer when none is, and the box
    shows the first of those. A layer is called after the first text on it.

    The next text starts out looking like the last one that was styled (textStyle), which
    is remembered from one session to the next.

    ITS HANDLES (TextHandles) come here from the tool and from the selected texts alike
    (onTextPlaced). A drag is one History step of its own, as with a shape, also in the
    middle of a visit: what was typed before it is a step first.
*/

/* What a text layer is called: its first words. */
QString DevelopProperties::wordsName(const QString &words)
{
    constexpr int kMost = 24;
    QString s;
    for (const QString &line : words.split(QLatin1Char('\n'))) {
        s = line.simplified();
        if (!s.isEmpty()) break;
    }
    if (s.isEmpty()) return tr("Text");
    if (s.size() <= kMost) return s;
    const qsizetype space = s.lastIndexOf(QLatin1Char(' '), kMost);
    return s.left(space > kMost / 2 ? space : kMost).trimmed() + QChar(0x2026);
}

static QString MissingFont(const Drawing &d)
{
    return QObject::tr("The font \"%1\" is not on this computer. The text looks the way it "
                       "was made, but to change the words, choose another font first.")
        .arg(d.font);
}

/* ---- What there is ---- */

std::shared_ptr<const Drawing> DevelopProperties::activeText() const
{
    const auto items = activeItems();
    const int i = itemInHand();
    if (!items || i < 0) return nullptr;
    const auto d = items->at(size_t(i)).drawing;
    return d->kind == LayerDrawing::Kind::Text ? d : nullptr;
}

/* The text the panel's rows are about, unless a new one is starting. */
std::shared_ptr<const Drawing> DevelopProperties::textInPanel() const
{
    return layerToolMode == LayerTool::Text && textFresh ? nullptr : activeText();
}

std::shared_ptr<const Drawing> DevelopProperties::firstText() const
{
    if (const auto items = activeItems())
        for (const LayerDrawing::Item &item : *items)
            if (item.drawing && item.drawing->kind == LayerDrawing::Kind::Text)
                return item.drawing;
    return nullptr;
}

bool DevelopProperties::typesOnActive() const
{
    const auto d = textNew ? nullptr : activeText();
    return d && LayerDrawing::HasFont(*d);
}

bool DevelopProperties::addsTextToActive() const
{
    return !textNew && activeHasText();
}

Drawing &DevelopProperties::nextText()
{
    /* Asked for when it is first needed: looking a font up reads the list of them. */
    Drawing &d = textStyle;
    if (d.kind == LayerDrawing::Kind::Text) return d;
    d.kind = LayerDrawing::Kind::Text;
    auto saved = [this](const char *key, const QVariant &otherwise) {
        return setting->value(QString("Develop/Text/") + key, otherwise);
    };
    auto color = [&saved](const char *key, QRgb otherwise) {
        const QColor c(saved(key, QString()).toString());
        return c.isValid() ? c.rgb() : otherwise;
    };
    d.font = saved("font", QString()).toString();
    if (!LayerDrawing::HasFont(d)) d.font = LayerDrawing::FirstFamily();
    d.style = LayerDrawing::StyleFor(d.font, saved("style", QString()).toString());
    d.size = qBound(0.001, saved("size", d.size).toDouble(), 1.0);
    d.fill = color("color", d.fill);
    d.align = LayerDrawing::Align(qBound(0, saved("align", 0).toInt(), 2));
    d.outlined = saved("outlined", d.outlined).toBool();
    d.outline = color("outline", d.outline);
    d.width = qBound(0.0, saved("width", d.width).toDouble(), 0.1);
    d.leading = qBound(50.0, saved("lines", d.leading).toDouble(), 300.0);
    d.spacing = qBound(-20.0, saved("letters", d.spacing).toDouble(), 100.0);
    ShadowEdit::load(d, saved);
    return d;
}

void DevelopProperties::rememberTextStyle(const Drawing &d, double longEdges)
{
    /* longEdges: the photo's long edges in one of the drawing's units. */
    Drawing &next = nextText();
    next.font = d.font;
    next.style = d.style;
    next.size = d.size * longEdges;
    next.fill = d.fill;
    next.align = d.align;
    next.outlined = d.outlined;
    if (d.outlined) {
        next.outline = d.outline;
        next.width = d.width * longEdges;
    }
    next.leading = d.leading;
    next.spacing = d.spacing;
    ShadowEdit::remember(next, d, longEdges);
    auto save = [this](const char *key, const QVariant &v) {
        setting->setValue(QString("Develop/Text/") + key, v);
    };
    save("font", next.font);
    save("style", next.style);
    save("size", next.size);
    save("color", QColor(next.fill).name());
    save("align", int(next.align));
    save("outlined", next.outlined);
    save("outline", QColor(next.outline).name());
    save("width", next.width);
    save("lines", next.leading);
    save("letters", next.spacing);
    ShadowEdit::save(next, save);
}

/* A text that has not been typed yet, for the canvas to show a caret in: no drawing until
   the user has said where. */
PixelContent DevelopProperties::freshText() const
{
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    PixelContent c = LayerTransform::freshPaint(frame);
    if (!textPlaced || frame.isEmpty()) return c;
    Drawing d = textStyle;
    d.text.clear();
    d.letters = LayerDrawing::Letters();
    d.at = textAt / std::max(frame.width(), frame.height());
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

void DevelopProperties::fillTextState(DrawingPanel::State &st)
{
/*
    Of the text in hand, or without the tool of the selected ones, or of all when none is,
    with the first one's words.
    What is turned off is not in the recipe: a row that none of them has shows what it
    would come on with.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const double longEdge = std::max(frame.width(), frame.height());
    const Drawing &next = nextText();
    const auto hand = textInPanel();
    const auto items = activeItems();
    std::vector<std::shared_ptr<const Drawing>> texts;
    for (int i : hand && items ? rowItems() : QVector<int>())
        if (const auto &d = items->at(size_t(i)).drawing;
            d && d->kind == LayerDrawing::Kind::Text)
            texts.push_back(d);

    LayerRows::Values rows;
    const double px = hand ? LayerTransform::unitOf(activePixels(), frame) : longEdge;
    int locked = 0;
    for (const auto &d : texts) {
        LayerRows::addText(rows, *d, px);
        if (LayerDrawing::HasFont(*d)) continue;
        if (!locked++) st.locked = MissingFont(*d);
    }
    using P = DrawingPanel;
    st.font = rows.value(P::Font, next.font);
    st.style = rows.value(P::Style, next.style);
    st.size = rows.value(P::Size, next.size * longEdge);
    st.color = rows.value(P::Color, QColor(next.fill));
    st.align = rows.value(P::AlignTo, int(next.align));
    st.outlined = rows.value(P::Outlined, next.outlined);
    st.outline = rows.value(P::OutlineColor, QColor(next.outline));
    st.width = rows.value(P::Width, next.width * longEdge);
    st.lines = rows.value(P::Lines, next.leading);
    st.spacing = rows.value(P::Spacing, next.spacing);
    st.mixed = rows.mixed;
    if (texts.empty()) return;
    st.count = int(texts.size());
    const Drawing &first = *texts.front();
    st.text = first.text;
    if (!LayerDrawing::HasFont(first)) st.wordsLocked = MissingFont(first);
    QStringList notes;
    if (locked && locked < st.count) {
        /* The others can be changed, and the rows say so by working. */
        notes << (locked == 1
            ? tr("One text's font is not on this computer. Its words, style and spacing "
                 "stay as they are until you choose another font.")
            : tr("The fonts of %1 texts are not on this computer. Their words, style and "
                 "spacing stay as they are until you choose another font.").arg(locked));
        st.locked.clear();
    }
    /* The recipe does not say what was left out: the font does. The size and the place
       make no difference, and a handle's drag comes here at every move. */
    QString counted;
    for (const auto &d : texts)
        counted += d->font + QLatin1Char('\n') + d->style + QLatin1Char('\n') + d->text +
                   QChar(0);
    if (textCounted != counted) {
        textLeftOut = 0;
        for (const auto &d : texts) {
            if (!LayerDrawing::HasFont(*d)) continue;
            Drawing again = *d;
            int out = 0;
            LayerDrawing::MakeLetters(again, &out);
            textLeftOut += out;
        }
        textCounted = counted;
    }
    if (textLeftOut == 1)
        notes << tr("One character is not shown: it is a picture, such as an emoji, and "
                    "only letters can be drawn.");
    else if (textLeftOut > 1)
        notes << tr("%1 characters are not shown: they are pictures, such as emoji, and "
                    "only letters can be drawn.").arg(textLeftOut);
    st.note = notes.join(QLatin1Char('\n'));
}

/* ---- The tool ---- */

void DevelopProperties::newText()
{
    /* On a layer of its own, even with a text layer selected. */
    if (G::isLogger) G::log("DevelopProperties::newText");
    setLayerTool(LayerTool::Off);
    textNew = true;
    setLayerTool(LayerTool::Text);
    if (layerToolMode != LayerTool::Text) textNew = false;
}

void DevelopProperties::beginText()
{
    /* The Text tool was picked up: on the text that is in hand, or for a new one. */
    nextText();
    textFresh = !typesOnActive();
    textPlaced = false;
    if (scopeHeader) scopeHeader->setCollapsed(false);      // its panel is in there
}

void DevelopProperties::takeKeys()
{
    /* Give the words the keys, once the panel and the canvas know which text it is. */
    TextBox *box = layerPanel ? layerPanel->textRows()->words() : nullptr;
    if (!box || layerToolMode != LayerTool::Text) return;
    if (textFresh && !textPlaced) {
        box->reportCaret();
        hintToolUse(tr("Click the photo where the text should start, then type."),
                    "Develop/textHintCount");
        return;
    }
    if (box->hasFocus()) box->reportCaret();        // clicked: the caret is where it was
    else box->type();
}

void DevelopProperties::takeTextInBox()
{
    /* The Text tool, on the text whose words are in the box: the first of those the rows
       are about. */
    const QVector<int> of = rowItems();
    if (selectedItems().isEmpty()) takeItem(-1);
    else selectItems({of.first()});
    setLayerTool(LayerTool::Text);
}

void DevelopProperties::onTextBoxEntered()
{
    if (layerToolMode != LayerTool::Text) takeTextInBox();
    if (layerToolMode != LayerTool::Text || !textFresh || textPlaced) return;
    /* Typing with no place chosen: the middle of the photo. */
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    textAt = QPointF(frame.width() / 2.0, frame.height() / 2.0);
    textPlaced = true;
    syncLayerPanel();
    takeKeys();
}

void DevelopProperties::onTextPressedAway(QPointF photo, bool onPicture)
{
/*
    A click with the Text tool, not in the text it is on: in another text's words, the top
    one of the top layer first, or where a new text should start. Beside the picture none
    can: the tool then waits for a click on it, as when it was picked up.
*/
    if (G::isLogger) G::log("DevelopProperties::onTextPressedAway");
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (layerToolMode != LayerTool::Text || frame.isEmpty()) return;
    endText();
    const EditStack s = stackCache.value(currentImagePath);
    for (int i = int(s.scopes.size()) - 1; i > 0; --i) {
        const EditScope &l = s.scopes.at(i);
        if (!l.enabled || !l.isPixelLayer() || !l.pixels.isDrawing()) continue;
        const auto items = LayerDrawing::ReadItems(l.pixels.drawing);
        for (int k = items ? int(items->size()) - 1 : -1; k >= 0; --k) {
            const LayerDrawing::Item &item = items->at(size_t(k));
            if (!item.drawing || item.drawing->kind != LayerDrawing::Kind::Text ||
                !LayerTransform::holds(LayerItems::alone(l.pixels, item, frame), photo,
                                       frame))
                continue;
            if (!LayerDrawing::HasFont(*item.drawing)) {
                if (G::popup) G::popup->showPopup(MissingFont(*item.drawing), 5000);
                return;
            }
            inHand = {currentImagePath, l.name, k};
            if (i != activeScopeIndex) {
                onScopeSelected(l.name);            // puts the tool down
                setLayerTool(LayerTool::Text);
                return;
            }
            textFresh = textNew = false;
            syncLayerPanel();
            takeKeys();
            return;
        }
    }
    textFresh = true;
    textPlaced = onPicture;
    textAt = photo;
    if (!onPicture && layerPanel) layerPanel->textRows()->words()->leave();
    syncLayerPanel();
    takeKeys();
}

/* ---- Changes ---- */

void DevelopProperties::touchLayer()
{
    /* Changed, but not a History step yet: it is written to the sidecar all the same. */
    if (beforeAfterActive) endHistoryPreview();
    dirty.insert(currentImagePath);
    if (G::isDevelopDebounceWrite && debounceWriteTimer)
        debounceWriteTimer->start(kDebounceWriteMs);
}

void DevelopProperties::openText()
{
    const EditScope *l = activeScope();
    const auto first = firstText();
    if (textOpen || !l || !first) return;
    textOpen = true;
    textMade = textMadeLayer = false;
    textBefore = l->pixels;
    textNamesLayer = isNamedAs(l->name, wordsName(first->text));
    if (mw) mw->refreshUndoActions();           // there is something to take back
}

void DevelopProperties::endText()
{
    endTextDrag();
    if (!textOpen) return;
    if (G::isLogger) G::log("DevelopProperties::endText");
    textOpen = false;
    const bool made = textMade, madeLayer = textMadeLayer;
    textMade = textMadeLayer = false;
    EditScope *l = activeScope();
    const auto d = activeText();
    const auto items = activeItems();
    if (!l || !d) return;
    if (d->text.trimmed().isEmpty()) {
        /* No words, no text, and no layer without one. One that was never recorded goes
           without a trace. */
        textFresh = true;
        textPlaced = false;
        if (made) textNew = textFromNew;
        if (items->size() == 1) {
            const QString gone = l->name;
            dropActiveLayer(madeLayer ? textFrom : activeScopeIndex - 1);
            if (made) touchLayer();              // the sidecar may have it already
            else noteScopeEdit(QString(), "Delete " + gone);
            refreshScopeList();
            buildTree();
            emit paramsChanged();
            return;
        }
        l->pixels = made ? textBefore : LayerItems::without(l->pixels, itemInHand());
        takeItem(-1);
        if (made) touchLayer();
        else {
            nameText();
            noteEdit(tr("Delete text"));
        }
        refreshScopeList();
        syncLayerPanel();
        emit paramsChanged();
        return;
    }
    if (!made && l->pixels.drawing == textBefore.drawing) return;
    nameText();
    noteEdit(made ? tr("New text") : tr("Text"), wordsName(d->text));
    refreshScopeList();                         // its name, and its thumbnail
}

bool DevelopProperties::nameText()
{
    /* After its first words, for as long as the user has not called it something else. */
    EditScope *l = activeScope();
    const auto d = firstText();
    if (!textNamesLayer || !l || !d || isNamedAs(l->name, wordsName(d->text)))
        return false;
    const QString name = wordsName(d->text);
    renameActiveLayer(isReservedScopeName(name) ? tr("Text") : name);
    return true;
}

void DevelopProperties::absorbText()
{
    /* Another change was recorded in the middle of a visit, with the text as it was then:
       only what is typed from here on is still to be. */
    const EditScope *l = activeScope();
    if (!textOpen || !l) return;
    textMade = textMadeLayer = false;
    textBefore = l->pixels;
    if (nameText()) QTimer::singleShot(0, this, [this] { refreshScopeList(); });
}

void DevelopProperties::onTextEdited(const QString &words)
{
/*
    The words in the panel's box changed: a key, a paste, or its own undo. The letters are
    worked out again and the photo rendered, on every one.
*/
    /* Text can be dragged into the box from another app, with the tool not in hand. */
    if (layerToolMode != LayerTool::Text) takeTextInBox();
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (layerToolMode != LayerTool::Text || currentImagePath.isEmpty() || frame.isEmpty()) {
        syncLayerPanel();
        return;
    }
    auto tooMuch = [this] {
        if (G::popup)
            G::popup->showPopup(tr("That is more text than one layer can hold. Put the rest "
                                   "in another text layer."), 4000);
        syncLayerPanel();                       // the box back to what there is
    };
    if (textFresh) {
        if (words.isEmpty()) return;
        if (!textPlaced) textAt = QPointF(frame.width() / 2.0, frame.height() / 2.0);
        Drawing d = nextText();
        d.text = words;
        d.at = textAt / std::max(frame.width(), frame.height());
        if (!LayerDrawing::MakeLetters(d)) { tooMuch(); return; }
        flushMaskAutoCommit();
        flushPropagation();
        PixelContent one = LayerTransform::freshPaint(frame);
        one.drawing = LayerDrawing::ToJson(d);
        const auto first = firstText();
        const bool named = !first || !activeScope() ||
                           isNamedAs(activeScope()->name, wordsName(first->text));
        textFrom = activeScopeIndex;
        textFromNew = textNew;
        textBefore = activePixels();
        textMadeLayer = addDrawn(one, addsTextToActive(), tr("Text"));
        textNamesLayer = textMadeLayer || named;
        textFresh = textNew = false;
        textOpen = textMade = true;
        touchLayer();
        /* The panel's sections are the new layer's from its first letter. */
        refreshScopeList();
        if (textMadeLayer) buildTree();
        else syncLayerPanel();
        noteNonMaskInteraction();
        if (layerPanel) layerPanel->textRows()->words()->type();
        if (mw) mw->refreshUndoActions();
        emit paramsChanged();
        return;
    }
    const auto was = activeText();
    if (!was || was->text == words) return;
    Drawing d = *was;
    d.text = words;
    if (!LayerDrawing::MakeLetters(d)) { tooMuch(); return; }
    PixelContent one = oneItem(itemInHand());
    one.drawing = LayerDrawing::ToJson(d);
    const auto with = LayerItems::put(activePixels(), itemInHand(), one, frame);
    if (!with) { tooMuch(); return; }           // with the others on its layer
    openText();
    activeScope()->pixels = *with;
    touchLayer();
    syncLayerPanel();
    emit paramsChanged();
}

void DevelopProperties::onTextStyle(int field, const QVariant &value)
{
/*
    One of the panel's rows. With the Text tool, for the text in hand, as part of the
    visit, or with none in hand only for the next one. Without it, for every selected
    text, or with none selected every one on the layer, as a History step of its own. One
    whose font is not here keeps what only that font could set again.
*/
    if (G::isLogger) G::log("DevelopProperties::onTextStyle", QString::number(field));
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (currentImagePath.isEmpty() || frame.isEmpty()) return;
    const auto was = textInPanel();
    const bool all = layerToolMode != LayerTool::Text;
    const double longEdge = std::max(frame.width(), frame.height());
    const double px = was ? LayerTransform::unitOf(activePixels(), frame) : longEdge;
    if (!(px > 0.0)) return;
    if (!value.isValid() && !was) return;
    /* What is turned off leaves the recipe: kept for when it is turned on again. */
    if (was && value.typeId() == QMetaType::Bool && !value.toBool())
        rememberTextStyle(*was, px / longEdge);
    const auto percent = [&value] { return QString::number(value.toDouble(), 'f', 0) + " %"; };
    const bool on = value.toBool();
    QString name, text = value.toString();
    bool relay = false;                         // the letters change, or where they are
    /* has = d is in the recipe, and not the next one's style. False: it has no such row,
       or is so already. */
    auto change = [&](Drawing &d, bool has) {
        switch (field) {
        case DrawingPanel::Font:
            name = tr("Text font");
            relay = true;
            d.font = value.toString();
            d.style = LayerDrawing::StyleFor(d.font, d.style);
            return true;
        case DrawingPanel::Style:
            name = tr("Text style");
            relay = true;
            d.style = LayerDrawing::StyleFor(d.font, value.toString());
            return true;
        case DrawingPanel::Size:
            name = tr("Text size");
            text = QString::number(value.toDouble(), 'f', 0) + " px";
            d.size = qBound(1e-5, value.toDouble() / px, 16.0);
            return true;
        case DrawingPanel::Color:
            name = tr("Text color");
            text = value.value<QColor>().name();
            d.fill = value.value<QColor>().rgb();
            return true;
        case DrawingPanel::AlignTo:
            name = tr("Text alignment");
            relay = true;
            d.align = LayerDrawing::Align(qBound(0, value.toInt(), 2));
            text = d.align == LayerDrawing::Align::Center ? tr("Center")
                 : d.align == LayerDrawing::Align::Right ? tr("Right") : tr("Left");
            return true;
        case DrawingPanel::Outlined:
            name = tr("Text outline");
            text = on ? tr("On") : tr("Off");
            if (has && d.outlined == on) return false;
            d.outlined = on;
            if (on) {
                d.outline = nextText().outline;
                d.width = nextText().width * longEdge / px;
            }
            return true;
        case DrawingPanel::OutlineColor:
            name = tr("Outline color");
            text = value.value<QColor>().name();
            if (has && !d.outlined) return false;
            d.outline = value.value<QColor>().rgb();
            return true;
        case DrawingPanel::Width:
            name = tr("Outline width");
            text = QString::number(value.toDouble(), 'f', 1) + " px";
            if (has && !d.outlined) return false;
            d.width = qBound(0.0, value.toDouble() / px, 16.0);
            return true;
        case DrawingPanel::Lines:
            name = tr("Line spacing");
            text = percent();
            relay = true;
            d.leading = value.toDouble();
            return true;
        case DrawingPanel::Spacing:
            name = tr("Letter spacing");
            text = percent();
            relay = true;
            d.spacing = value.toDouble();
            return true;
        default:
            break;
        }
        if (has && (field == ShadowEdit::On ? d.shaded == on : !d.shaded)) {
            Drawing other = d;                          // only for the step's name
            ShadowEdit::change(other, nextText(), field, value, px / longEdge, name, text);
            return false;
        }
        return ShadowEdit::change(d, nextText(), field, value, px / longEdge, name, text);
    };
    if (!was) {
        Drawing d = nextText();
        if (!change(d, false)) return;
        rememberTextStyle(d, 1.0);
        syncLayerPanel();                       // the caret takes its size from it
        return;
    }

    const PixelContent before = activePixels();
    const QVector<int> of = rowItems();
    const bool fillColor = field == DrawingPanel::Color;
    const QString key = "layer/text" + QString::number(field) + rowsKey();
    if (!value.isValid()) {
        /* The colors dialog was canceled: what it did belongs to the same step. */
        if (!putColorsBack(field, !fillColor)) return;
        noteEdit(fillColor ? tr("Text color") : tr("Outline color"), tr("As they were"),
                 key);
        syncLayerPanel();
        showPaintThumbs();
        emit paramsChanged();
        return;
    }
    if (all && (fillColor || field == DrawingPanel::OutlineColor)) {
        DrawingPanel::State now;
        fillTextState(now);
        keepColors(field, now.mixed.contains(field));
    }
    const auto with = LayerItems::changed(before, frame, [&](PixelContent &one, int i) {
        const auto it = LayerDrawing::Read(one.drawing);
        if (!of.contains(i) || !it || it->kind != LayerDrawing::Kind::Text) return false;
        Drawing d = *it;
        if (!change(d, true)) return false;
        if (relay) {
            const QRectF was = d.letters.box;
            if (!LayerDrawing::MakeLetters(d)) return false;        // its font is not here
            /* Aligned the other way within the room it has, not thrown to one side of the
               point it was started from. */
            if (field == DrawingPanel::AlignTo && !was.isEmpty())
                d.at.rx() += (was.left() - d.letters.box.left()) * d.size;
        }
        one.drawing = LayerDrawing::ToJson(d);
        return true;
    });
    if (!with || *with == before) { syncLayerPanel(); return; }
    if (!all) openText();
    activeScope()->pixels = *with;
    /* In the units it has now: a layer of an older kind is not as large any more. */
    if (const auto d = activeText())
        rememberTextStyle(*d, LayerTransform::unitOf(*with, frame) / longEdge);
    if (!all) touchLayer();
    else noteEdit(name, text, key);
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
}

/* ---- The handles ---- */

void DevelopProperties::onTextPlaced(int i, const PixelContent &content, bool done)
{
/*
    A text as the drag of its handle has it, on a layer of its own (LayerItems). i is its
    place on the layer, or -1 for the one the Text tool has.
*/
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (i < 0) i = itemInHand();
    auto textAtPlace = [this, i]() -> std::shared_ptr<const Drawing> {
        const auto items = activeItems();
        if (!items || i < 0 || i >= int(items->size())) return nullptr;
        const auto &d = items->at(size_t(i)).drawing;
        return d && d->kind == LayerDrawing::Kind::Text ? d : nullptr;
    };
    const auto now = LayerDrawing::Read(content.drawing);
    if (currentImagePath.isEmpty() || frame.isEmpty() || !now || !textAtPlace()) return;
    if (textDrag.at != i) {
        endText();                              // what was typed is a step of its own
        textDrag = {i, activePixels()};
    }
    /* Typed on while it was dragged: the words stay, and the drag goes no further. */
    EditScope *l = activeScope();
    if (const auto d = textAtPlace(); l && d && d->text == now->text)
        if (const auto with = LayerItems::put(l->pixels, i, content, frame))
            l->pixels = *with;
    if (done) endTextDrag();
    else syncLayerPanel();                      // its numbers run along
    emit paramsChanged();
}

void DevelopProperties::endTextDrag()
{
    /* The drag is over, or something else needs the recipe settled: it stays as it is. */
    if (textDrag.at < 0) return;
    if (G::isLogger) G::log("DevelopProperties::endTextDrag");
    const int i = textDrag.at;
    const PixelContent before = textDrag.before;
    textDrag = {};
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
    /* The next one starts as large, as after the Size row. */
    const auto a = LayerDrawing::Read(was.drawing), b = LayerDrawing::Read(is.drawing);
    if (a && b && std::abs(a->size - b->size) > 1e-9)
        rememberTextStyle(*b, LayerTransform::unitOf(is, frame) /
                                  std::max(frame.width(), frame.height()));
    if (layerToolMode == LayerTool::Text && layerPanel)
        layerPanel->textRows()->words()->passUndoOn();
    syncLayerPanel();
    showPaintThumbs();
}

/* ---- On another photo ---- */

EditStack DevelopProperties::recipeFor(EditStack s, const QString &from,
                                       const EditStack &own, const QString &to,
                                       int *lost) const
{
/*
    "Last settings + masks" replaces a photo's whole recipe with another's. TEXT AND SHAPES
    GO ALONG, as masks do: all they need is in the recipe. They are placed anew, because
    the photo may be another shape (LayerTransform::onto), and strokes that were packed in
    the other photo's .wlayers file come back into the recipe. lost counts the layers whose
    strokes could not be read.

    LAYERS OF PIXELS STAY BEHIND. They were placed on one photo and their pixels are stored
    beside it, so the other's do not come and this one's stay, on top. Not a baked one: it
    is a picture of the recipe being replaced, and would hide the new one.
*/
    const QSizeF was = photoFrame ? photoFrame(from) : QSizeF();
    const QSizeF now = photoFrame ? photoFrame(to) : QSizeF();
    s.scopes.removeIf([](const EditScope &l) {
        return l.isPixelLayer() && !l.pixels.isDrawing();
    });
    for (EditScope &l : s.scopes) {
        if (!l.isPixelLayer()) continue;
        PixelContent &c = l.pixels;
        if (!c.strokeAsset.isEmpty()) {
            if (const auto packed = LayerAssets::Strokes(from, c.strokeAsset)) {
                LayerStrokes::List all = *packed;
                for (const LayerStrokes::Stroke &more : LayerStrokes::FromJson(c.strokes))
                    all.push_back(more);
                c.strokes = LayerStrokes::ToJson(LayerStrokes::ToArray(all));
            }
            else if (lost) ++*lost;
            c.strokeAsset.clear();
        }
        c = LayerTransform::onto(c, was, now);
    }
    for (const EditScope &l : own.scopes)
        if (l.isPixelLayer() && !l.pixels.isDrawing() && !l.pixels.isBaked())
            s.scopes.append(l);
    return s;
}
