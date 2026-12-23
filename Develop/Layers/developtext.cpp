#include "Develop/Properties/developproperties.h"
#include "Main/mainwindow.h"
#include "Develop/Properties/scopeheader.h"
#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layerpanel.h"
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

    THERE IS NO LAYER UNTIL THERE IS TEXT. A click on the photo only says where one would
    start (textFresh, textPlaced), the first letter makes it, and one left with no words is
    taken away again. So trying the tool leaves nothing behind.

    The next text starts out looking like the last one that was styled (textStyle), which
    is remembered from one session to the next.
*/

namespace {

/* What a text layer is called: its first words. */
QString NameFor(const QString &words)
{
    constexpr int kMost = 24;
    QString s;
    for (const QString &line : words.split(QLatin1Char('\n'))) {
        s = line.simplified();
        if (!s.isEmpty()) break;
    }
    if (s.isEmpty()) return QObject::tr("Text");
    if (s.size() <= kMost) return s;
    const qsizetype space = s.lastIndexOf(QLatin1Char(' '), kMost);
    return s.left(space > kMost / 2 ? space : kMost).trimmed() + QChar(0x2026);
}

QString MissingFont(const Drawing &d)
{
    return QObject::tr("The font \"%1\" is not on this computer. The text looks the way it "
                       "was made, but to change the words, choose another font first.")
        .arg(d.font);
}

} // namespace

/* ---- What there is ---- */

std::shared_ptr<const Drawing> DevelopProperties::activeText() const
{
    const PixelContent c = activePixels();
    if (!c.isDrawing()) return nullptr;
    const auto d = LayerDrawing::Read(c.drawing);
    return d && d->kind == LayerDrawing::Kind::Text ? d : nullptr;
}

/* The text the panel's rows are about: the selected one, unless a new one is starting. */
std::shared_ptr<const Drawing> DevelopProperties::textInPanel() const
{
    return layerToolMode == LayerTool::Text && textFresh ? nullptr : activeText();
}

bool DevelopProperties::typesOnActive() const
{
    const auto d = textNew ? nullptr : activeText();
    return d && LayerDrawing::HasFont(*d);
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
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    const auto text = textInPanel();
    const Drawing &d = text ? *text : nextText();
    const PixelContent c = activePixels();
    const double px = text ? std::max(c.w, c.h) * LayerTransform::scaleOf(c, frame)
                           : std::max(frame.width(), frame.height());
    if (text) st.text = d.text;
    st.font = d.font;
    st.style = d.style;
    st.size = d.size * px;
    st.width = d.width * px;
    st.color = QColor(d.fill);
    st.outline = QColor(d.outline);
    st.align = int(d.align);
    st.outlined = d.outlined;
    st.lines = d.leading;
    st.spacing = d.spacing;
    if (!text) return;
    /* What is turned off is not in the recipe: it shows what it would come on with. */
    if (!d.outlined) {
        st.outline = QColor(nextText().outline);
        st.width = nextText().width * std::max(frame.width(), frame.height());
    }
    if (!LayerDrawing::HasFont(d)) { st.locked = MissingFont(d); return; }
    /* The recipe does not say what was left out: the font does. */
    if (textCounted != c.drawing) {
        Drawing again = d;
        LayerDrawing::MakeLetters(again, &textLeftOut);
        textCounted = c.drawing;
    }
    if (textLeftOut == 1)
        st.note = tr("One character is not shown: it is a picture, such as an emoji, and "
                     "only letters can be drawn.");
    else if (textLeftOut > 1)
        st.note = tr("%1 characters are not shown: they are pictures, such as emoji, and "
                     "only letters can be drawn.").arg(textLeftOut);
}

/* ---- The tool ---- */

void DevelopProperties::newText()
{
    /* From New layer: one of its own, even with a text layer selected. */
    if (G::isLogger) G::log("DevelopProperties::newText");
    setLayerTool(LayerTool::Off);
    textNew = true;
    setLayerTool(LayerTool::Text);
    textNew = false;
}

void DevelopProperties::beginText()
{
    /* The Text tool was picked up: on the text that is selected, or for a new one. */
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

void DevelopProperties::onTextBoxEntered()
{
    if (layerToolMode != LayerTool::Text) setLayerTool(LayerTool::Text);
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
    A click with the Text tool, not in the text it is on: in another text layer's words,
    the top one first, or where a new text should start. Beside the picture none can: the
    tool then waits for a click on it, as when it was picked up.
*/
    if (G::isLogger) G::log("DevelopProperties::onTextPressedAway");
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (layerToolMode != LayerTool::Text || frame.isEmpty()) return;
    endText();
    const EditStack s = stackCache.value(currentImagePath);
    for (int i = int(s.scopes.size()) - 1; i > 0; --i) {
        const EditScope &l = s.scopes.at(i);
        if (!l.enabled || !l.isPixelLayer() || !l.pixels.isDrawing()) continue;
        const auto d = LayerDrawing::Read(l.pixels.drawing);
        if (!d || d->kind != LayerDrawing::Kind::Text ||
            !LayerTransform::holds(l.pixels, photo, frame))
            continue;
        if (!LayerDrawing::HasFont(*d)) {
            if (G::popup) G::popup->showPopup(MissingFont(*d), 5000);
            return;
        }
        if (i != activeScopeIndex) {
            onScopeSelected(l.name);                // puts the tool down
            setLayerTool(LayerTool::Text);
            return;
        }
        textFresh = false;
        syncLayerPanel();
        takeKeys();
        return;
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
    const auto d = activeText();
    if (textOpen || !l || !d) return;
    textOpen = true;
    textMade = false;
    textBefore = l->pixels.drawing;
    textNamesLayer = isNamedAs(l->name, NameFor(d->text));
    if (mw) mw->refreshUndoActions();           // there is something to take back
}

void DevelopProperties::endText()
{
    if (!textOpen) return;
    if (G::isLogger) G::log("DevelopProperties::endText");
    textOpen = false;
    const bool made = textMade;
    textMade = false;
    EditScope *l = activeScope();
    const auto d = activeText();
    if (!l || !d) return;
    if (d->text.trimmed().isEmpty()) {
        /* No words, no layer. One that was never recorded goes without a trace. */
        const QString gone = l->name;
        dropActiveLayer(made ? textFrom : activeScopeIndex - 1);
        textFresh = true;
        textPlaced = false;
        if (made) touchLayer();                  // the sidecar may have it already
        else noteScopeEdit(QString(), "Delete " + gone);
        refreshScopeList();
        buildTree();
        emit paramsChanged();
        return;
    }
    if (!made && l->pixels.drawing == textBefore) return;
    nameText();
    noteEdit(made ? tr("New text") : tr("Text"), NameFor(d->text));
    refreshScopeList();                         // its name, and its thumbnail
}

bool DevelopProperties::nameText()
{
    /* After its words, for as long as the user has not called it something else. */
    EditScope *l = activeScope();
    const auto d = activeText();
    if (!textNamesLayer || !l || !d || isNamedAs(l->name, NameFor(d->text)))
        return false;
    const QString name = NameFor(d->text);
    l->name.clear();                            // its own name is not in the way
    l->name = uniqueScopeName(isReservedScopeName(name) ? tr("Text") : name);
    return true;
}

void DevelopProperties::absorbText()
{
    /* Another change was recorded in the middle of a visit, with the text as it was then:
       only what is typed from here on is still to be. */
    const EditScope *l = activeScope();
    if (!textOpen || !l) return;
    textMade = false;
    textBefore = l->pixels.drawing;
    if (nameText()) QTimer::singleShot(0, this, [this] { refreshScopeList(); });
}

void DevelopProperties::onTextEdited(const QString &words)
{
/*
    The words in the panel's box changed: a key, a paste, or its own undo. The letters are
    worked out again and the photo rendered, on every one.
*/
    /* Text can be dragged into the box from another app, with the tool not in hand. */
    if (layerToolMode != LayerTool::Text) setLayerTool(LayerTool::Text);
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
        EditScope l;
        l.kind = int(LayerKind::Pixel);
        l.name = uniqueScopeName(tr("Text"));
        l.pixels = LayerTransform::freshPaint(frame);
        l.pixels.drawing = LayerDrawing::ToJson(d);
        textFrom = activeScopeIndex;
        insertAboveActive(l);
        textFresh = false;
        textOpen = textMade = textNamesLayer = true;
        textBefore.clear();
        touchLayer();
        /* The panel's sections are the new layer's from its first letter. */
        refreshScopeList();
        buildTree();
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
    openText();
    activeScope()->pixels.drawing = LayerDrawing::ToJson(d);
    touchLayer();
    syncLayerPanel();
    emit paramsChanged();
}

void DevelopProperties::onTextStyle(int field, const QVariant &value)
{
/*
    One of the panel's rows: for the selected text, and for the next one. With the Text
    tool in hand it belongs to the visit; without it, it is a History step of its own.
*/
    if (G::isLogger) G::log("DevelopProperties::onTextStyle", QString::number(field));
    const QSizeF frame = layerFrame ? layerFrame() : QSizeF();
    if (currentImagePath.isEmpty() || frame.isEmpty()) return;
    const auto was = textInPanel();
    const double longEdge = std::max(frame.width(), frame.height());
    const PixelContent c = activePixels();
    const double px = was ? std::max(c.w, c.h) * LayerTransform::scaleOf(c, frame) : longEdge;
    if (!(px > 0.0)) return;
    Drawing d = was ? *was : nextText();
    /* What is turned off leaves the recipe: kept for when it is turned on again. */
    if (was && value.typeId() == QMetaType::Bool && !value.toBool())
        rememberTextStyle(d, px / longEdge);
    const auto percent = [&value] { return QString::number(value.toDouble(), 'f', 0) + " %"; };
    QString name, text = value.toString();
    bool relay = true;                          // the letters change, or where they are
    switch (field) {
    case DrawingPanel::Font:
        d.font = value.toString();
        d.style = LayerDrawing::StyleFor(d.font, d.style);
        name = tr("Text font");
        break;
    case DrawingPanel::Style:
        d.style = value.toString();
        name = tr("Text style");
        break;
    case DrawingPanel::Size:
        d.size = qBound(1e-5, value.toDouble() / px, 16.0);
        name = tr("Text size");
        text = QString::number(value.toDouble(), 'f', 0) + " px";
        relay = false;
        break;
    case DrawingPanel::Color:
        d.fill = value.value<QColor>().rgb();
        name = tr("Text color");
        text = QColor(d.fill).name();
        relay = false;
        break;
    case DrawingPanel::AlignTo:
        d.align = LayerDrawing::Align(qBound(0, value.toInt(), 2));
        name = tr("Text alignment");
        text = d.align == LayerDrawing::Align::Center ? tr("Center")
             : d.align == LayerDrawing::Align::Right ? tr("Right") : tr("Left");
        break;
    case DrawingPanel::Outlined:
        d.outlined = value.toBool();
        if (d.outlined) {
            d.outline = nextText().outline;
            d.width = nextText().width * longEdge / px;
        }
        name = tr("Text outline");
        text = d.outlined ? tr("On") : tr("Off");
        relay = false;
        break;
    case DrawingPanel::OutlineColor:
        d.outline = value.value<QColor>().rgb();
        name = tr("Outline color");
        text = QColor(d.outline).name();
        relay = false;
        break;
    case DrawingPanel::Width:
        d.width = qBound(0.0, value.toDouble() / px, 16.0);
        name = tr("Outline width");
        text = QString::number(value.toDouble(), 'f', 1) + " px";
        relay = false;
        break;
    case DrawingPanel::Lines:
        d.leading = value.toDouble();
        name = tr("Line spacing");
        text = percent();
        break;
    case DrawingPanel::Spacing:
        d.spacing = value.toDouble();
        name = tr("Letter spacing");
        text = percent();
        break;
    default:
        if (!ShadowEdit::change(d, nextText(), field, value, px / longEdge, name, text))
            return;
        relay = false;
    }
    if (was && relay) {
        const QRectF before = d.letters.box;
        if (!LayerDrawing::MakeLetters(d)) { syncLayerPanel(); return; }
        /* Aligned the other way within the room it has, not thrown to one side of the
           point it was started from. */
        if (field == DrawingPanel::AlignTo && !before.isEmpty())
            d.at.rx() += (before.left() - d.letters.box.left()) * d.size;
    }
    rememberTextStyle(d, px / longEdge);
    if (!was) { syncLayerPanel(); return; }     // the caret takes its size from it

    EditScope *l = activeScope();
    const QString json = LayerDrawing::ToJson(d);
    if (l->pixels.drawing == json) return;
    if (layerToolMode == LayerTool::Text) {
        openText();
        l->pixels.drawing = json;
        touchLayer();
    }
    else {
        l->pixels.drawing = json;
        noteEdit(name, text, "layer/text" + QString::number(field));
    }
    syncLayerPanel();
    showPaintThumbs();
    emit paramsChanged();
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
