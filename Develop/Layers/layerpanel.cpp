#include "Develop/Layers/layerpanel.h"
#include "Develop/Properties/finishrow.h"
#include "Develop/Layers/colorswatch.h"
#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/layeritems.h"          // LineUp
#include "Develop/Layers/layertool.h"           // LayerTool::Mode
#include "Develop/Layers/panelparts.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/Layers/textbox.h"
#include "Develop/Properties/paneleditor.h"
#include "Main/dockwidget.h"                    // BarBtn
#include "Main/global.h"
#include "Utilities/gradientheader.h"
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <utility>

namespace {

/* Tells which action of a menu the pointer is on, or null when it is on none: QMenu says
   nothing when the pointer leaves an action for a separator or for outside the menu. */
class MenuPointer : public QObject
{
public:
    MenuPointer(QMenu *menu, std::function<void(const QAction *)> on)
        : QObject(menu), menu(menu), on(std::move(on))
    {
        menu->installEventFilter(this);
        /* The arrow keys too. */
        connect(menu, &QMenu::hovered, this, [this](QAction *a) { tell(a); });
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Leave) tell(nullptr);
        else if (event->type() == QEvent::MouseMove)
            tell(menu->actionAt(static_cast<QMouseEvent *>(event)->position().toPoint()));
        return false;
    }

private:
    void tell(const QAction *a)
    {
        if (a && a->isSeparator()) a = nullptr;
        if (a == was) return;
        was = a;
        on(a);
    }

    QMenu *menu;
    std::function<void(const QAction *)> on;
    const QAction *was = nullptr;
};

} // namespace

QString LayerPanel::buttonCss(int padding)
{
    return "QPushButton { background: transparent; min-width: 0; padding: 3px " +
               QString::number(padding) + "px; }"
           "QPushButton:hover { background: " + G::groupSeparatorColor.name() + "; }"
           "QPushButton:checked { background: " + G::groupSeparatorColor.name() + ";"
               " border: 1px solid " + G::appleBlue.name() + "; }";
}

LayerPanel::LayerPanel(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("LayerPanel::LayerPanel");
    setAttribute(Qt::WA_TranslucentBackground);

    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);                       // the headers touch, as in the tree below

    auto addRule = [this](QVBoxLayout *to) {
        QWidget *rule = new PanelParts::Rule(this);
        to->addWidget(rule);
        return rule;
    };
    /* Rows given together are as close as if they were in one editor. */
    auto addRows = [](QVBoxLayout *to, std::initializer_list<PanelEditor *> group) {
        QVBoxLayout *l = new QVBoxLayout;
        l->setContentsMargins(0, 0, 10, 0);
        l->setSpacing(0);
        for (PanelEditor *rows : group) l->addWidget(rows);
        to->addLayout(l);
    };
    auto addNote = [this](QVBoxLayout *to, const QColor &color) {
        QLabel *n = new QLabel(this);
        n->setStyleSheet(G::labelCss(color, qMax(7, G::strFontSize.toInt() - 1)));
        n->setWordWrap(true);
        n->setContentsMargins(PanelParts::Inset(), 0, 10, 0);
        to->addWidget(n);
        n->hide();
        return n;
    };
    /* What a header folds away. Its layout, to fill it: setState has the margins. */
    auto addBody = [this, outer](QWidget *&body) {
        body = new QWidget(this);
        body->setAttribute(Qt::WA_TranslucentBackground);
        QVBoxLayout *l = new QVBoxLayout(body);
        l->setContentsMargins(0, 0, 0, kGap);
        l->setSpacing(kGap);
        outer->addWidget(body);
        return l;
    };

    /* The [?] sits under the bar's [:], beside the tools. */
    auto help = [this] {
        BarBtn *b = new BarBtn();
        b->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
        b->setIconSize(QSize(16, 16));
        b->setToolTip(tr("Layers help"));
        connect(b, &BarBtn::clicked, this, &LayerPanel::helpRequested);
        return b;
    };

    /* ---- Tools: under the first header there is, which setState sees to ---- */
    paintHeader = makeHeader(tr("Paint Parameters"), "PaintParameters");
    outer->addWidget(paintHeader);
    QVBoxLayout *toolRows = addBody(toolsBody);
    /* Five at a time. They must not be narrower than their words: the dock is as wide as
       this row at least (MW), and with buttonCss's min-width 0 the row would seem to need
       next to nothing, and the words be cut off in a narrow dock. */
    const QString btnCss = buttonCss(6);
    QHBoxLayout *tools = new QHBoxLayout;
    tools->setContentsMargins(G::headerBtnRightInset, 0, G::headerBtnRightInset, 0);
    tools->setSpacing(4);
    auto button = [&](const QString &text) {
        QPushButton *b = new QPushButton(text, this);
        b->setStyleSheet(btnCss);
        b->ensurePolished();                    // the font the words are measured in
        b->setStyleSheet(btnCss + "QPushButton { min-width: " +
                         QString::number(b->fontMetrics().horizontalAdvance(text) + 2) +
                         "px; }");
        b->setFocusPolicy(Qt::NoFocus);         // Return and Esc stay the tool's
        return b;
    };
    newBtn = button(tr("New") + " " + QChar(0x25BE));   // as wide as it gets: of shapes
    newBtn->setCheckable(true);
    connect(newBtn, &QPushButton::clicked, this, &LayerPanel::startNew);
    selectBtn = button(tr("Select") + " " + QChar(0x25BE));     // the menu cue
    connect(selectBtn, &QPushButton::clicked, this, &LayerPanel::showSelectMenu);
    propertiesBtn = button(tr("Properties"));
    propertiesBtn->setCheckable(true);
    eraserBtn = button(tr("Eraser"));
    eraserBtn->setCheckable(true);
    /* clicked, not toggled: the checked state follows the tool through setState. The rows
       change with the tool, so what is half typed in one is taken first. */
    auto pick = [this](QPushButton *b, int mode) {
        connect(b, &QPushButton::clicked, this, [this, mode] {
            settle();
            emit toolRequested(tool == mode ? int(LayerTool::Off) : mode);
        });
    };
    pick(propertiesBtn, LayerTool::Move);
    pick(eraserBtn, LayerTool::Erase);
    cleanBtn = button(tr("Clean edge"));
    cleanBtn->setCheckable(true);
    pick(cleanBtn, LayerTool::CleanEdge);
    alignBtn = button(tr("Align") + " " + QChar(0x25BE));
    connect(alignBtn, &QPushButton::clicked, this, &LayerPanel::showAlignMenu);
    /* In the middle of the panel: the pad is as wide as the [?] at the other end, and is
       there when it is. In a narrow dock it gives way. */
    toolsHelp = help();                 // shown until setState: counts in the dock's width
    toolsPad = new QWidget(this);
    toolsPad->setAttribute(Qt::WA_TranslucentBackground);
    toolsPad->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    QHBoxLayout *pad = new QHBoxLayout(toolsPad);
    pad->setContentsMargins(0, 0, 0, 0);
    pad->addSpacerItem(new QSpacerItem(toolsHelp->sizeHint().width(), 0,
                                       QSizePolicy::Maximum));
    tools->addWidget(toolsPad);
    tools->addStretch(1);
    tools->addWidget(newBtn);
    tools->addWidget(selectBtn);
    tools->addWidget(propertiesBtn);
    tools->addWidget(eraserBtn);
    tools->addWidget(cleanBtn);
    tools->addWidget(alignBtn);
    tools->addStretch(1);
    tools->addWidget(toolsHelp);
    toolRows->addLayout(tools);

    addRule(toolRows);

    toolLbl = addNote(toolRows, G::textColor);

    /* ---- The paint ---- */
    paintLbl = addNote(toolRows, G::textColor);
    paintRows = new QWidget(this);
    paintRows->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *pl = new QVBoxLayout(paintRows);
    pl->setContentsMargins(0, 2, 10, 0);
    pl->setSpacing(0);
    colorBtn = new ColorSwatch(QSize(52, 22), paintRows);
    colorBtn->setToolTip(tr("The color to paint with. Click to choose another, or hold "
                            "Opt/Alt and click the photo to take one from it."));
    connect(colorBtn, &QAbstractButton::clicked, this, [this] {
        colorBtn->edit(tr("Paint Color"));
    });
    connect(colorBtn, &ColorSwatch::edited, this, &LayerPanel::editColor);
    connect(colorBtn, &ColorSwatch::canceled, this, [this] {
        if (ofStrokes) emit strokesEdited(StrokeItems::Color, QVariant());
    });
    paintColor = makeRows();
    paintColor->addRow("paintColor", tr("Color"), QString(), {colorBtn});
    paintColor->fitHeight(0);
    pl->addWidget(paintColor);
    pickLbl = new QLabel(tr("Opt/Alt-click the photo to take a color from it."),
                                 paintRows);
    pickLbl->setStyleSheet(G::labelCss(G::textColor, qMax(7, G::strFontSize.toInt() - 1)));
    pickLbl->setWordWrap(true);
    pickLbl->setContentsMargins(PanelParts::Inset(), 6, 0, 6);
    pl->addWidget(pickLbl);
    const auto opacity = [this](const QString &, const QVariant &v) {
        emit opacityEdited(v.toInt());
    };
    paintOpacity = makeRows();
    PanelParts::AddOpacity(paintOpacity, tr("How solid the paint is. It is the layer's, so "
                                            "it is for all the paint on the layer."));
    paintOpacity->fitHeight(0);
    connect(paintOpacity, &PanelEditor::settingChanged, this, opacity);
    paintOpacity->hide();
    paintRows->hide();

    /* ---- The brush. Sliders are drawn by the tree's own delegate. ---- */
    brushRows = makeRows();
    brushRows->addSlider("brushSize", tr("Size"),
                         tr("Brush diameter, as a percentage of the photo's long edge. "
                            "The mouse wheel and [ ] on the photo change it too."),
                         1, 1000, 10);
    brushRows->addSlider("brushFeather", tr("Feather"),
                         tr("How soft the brush's edge is. Shift with the wheel or [ ] "
                            "on the photo changes it too."), 0, 100);
    brushRows->addSlider("brushFlow", tr("Flow"),
                         tr("How much one stroke lays down or takes away."),
                         1, 100);
    brushRows->fitHeight(0);
    connect(brushRows, &PanelEditor::settingChanged, this,
            [this](const QString &key, const QVariant &) {
        const double value = brushRows->sliderInt(key) / (key == "brushSize" ? 10.0 : 1.0);
        if (ofStrokes) {
            emit strokesEdited(key == "brushSize" ? StrokeItems::Size
                               : key == "brushFeather" ? StrokeItems::Feather
                                                       : StrokeItems::Flow, value);
            return;
        }
        (key == "brushSize" ? nextSize : key == "brushFeather" ? nextFeather : nextFlow) =
            value;
        emit brushEdited(nextSize, nextFeather, nextFlow);
    });
    /* ---- Clean edge: what the amount is of ---- */
    edgePart = new QComboBox(this);
    edgePart->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    edgePart->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    edgePart->setFocusPolicy(Qt::NoFocus);
    connect(edgePart, &QComboBox::activated, this, [this](int at) {
        if (!populating) emit edgeStrokeChosen(at - 1);
    });
    edgeDelete = button(tr("Delete"));
    connect(edgeDelete, &QPushButton::clicked, this, &LayerPanel::edgeStrokeDeleted);
    edgeRows = makeRows();
    edgeRows->addRow("edgePart", tr("Adjust"),
                     tr("What Edge opacity below changes: the whole edge, or one stroke of the "
                        "brush. You can also click a stroke's dot on the photo."),
                     {edgePart, edgeDelete});
    edgeRows->addSlider("edgeOpacity", tr("Edge opacity"), QString(), 0, 100);
    edgeRows->setDefault("edgeOpacity", 100);
    edgeRows->fitHeight(0);
    connect(edgeRows, &PanelEditor::settingChanged, this,
            [this](const QString &key, const QVariant &v) {
        if (key == QLatin1String("edgeOpacity")) emit edgeOpacityEdited(v.toInt());
    });
    edgeRows->hide();

    QVBoxLayout *brush = new QVBoxLayout;       // Color to Flow, as one list
    brush->setSpacing(0);
    brush->addWidget(paintRows);
    addRows(brush, {paintOpacity, edgeRows, brushRows});
    toolRows->addLayout(brush);
    brushRows->hide();

    /* ---- A text or a shape ---- */
    textHeader = makeHeader(tr("Text Parameters"), "TextParameters");
    outer->addWidget(textHeader);
    shapesHeader = makeHeader(tr("Shapes Parameters"), "ShapesParameters");
    outer->addWidget(shapesHeader);
    imageHeader = makeHeader(tr("Image Parameters"), "ImageParameters");
    outer->addWidget(imageHeader);
    QVBoxLayout *item = addBody(itemBody);
    itemBody->hide();
    itemLbl = addNote(item, G::textColor);
    drawing = new DrawingPanel(this);
    item->addWidget(drawing);
    drawing->hide();
    shape = new ShapePanel(this);
    item->addWidget(shape);
    shape->hide();
    connect(drawing, &DrawingPanel::opacityEdited, this, &LayerPanel::opacityEdited);
    connect(shape, &ShapePanel::opacityEdited, this, &LayerPanel::opacityEdited);

    /* ---- The shadow of either ---- */
    shadowRule = addRule(item);
    shadowRule->hide();
    shadowOn = makeRows();
    shadowOn->addCheckbox("shadow", tr("Shadow"),
                          tr("A soft black shadow, down and to the right. It keeps text and "
                             "lines readable over a busy photo."));
    shadowOn->fitHeight(0);
    connect(shadowOn, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &v) {
        emit shadowEdited(ShadowEdit::On, v.toBool());
    });
    shadowRows = makeRows();
    shadowRows->addSlider("shadowStrength", tr("Strength"),
                          tr("How dark the shadow is. At 100 it is black where it is not "
                             "softened."), 0, 100);
    shadowRows->addSlider("shadowSoftness", tr("Softness"),
                          tr("How soft its edge is. At 0 it is as sharp as what casts it."),
                          0, 100);
    shadowRows->addSlider("shadowDistance", tr("Distance"),
                          tr("How far down and to the right it falls. At 0 it is a dark "
                             "glow all round, if it is soft."), 0, 100);
    shadowRows->fitHeight(0);
    connect(shadowRows, &PanelEditor::settingChanged, this,
            [this](const QString &key, const QVariant &v) {
        emit shadowEdited(key == QLatin1String("shadowStrength") ? ShadowEdit::Strength
                          : key == QLatin1String("shadowSoftness") ? ShadowEdit::Softness
                                                                   : ShadowEdit::Distance,
                          v.toDouble());
    });
    addRows(item, {shadowOn, shadowRows});
    shadowOn->hide();
    shadowRows->hide();

    /* ---- Where it sits, and how large it is: which of those showSizes says ---- */
    QVBoxLayout *place = addBody(placeBody);
    placeRule = addRule(place);
    placeRule->hide();
    /* Where the pixels came from: of an image layer only. */
    sourceEdit = new QLineEdit;
    sourceEdit->setPlaceholderText(tr("Image the pixels came from"));
    sourceEdit->setToolTip(tr("A note of where this layer's pixels came from, such as the "
                              "name of the image. Kept with the layer."));
    connect(sourceEdit, &QLineEdit::editingFinished, this, [this] {
        if (!populating) emit sourceEdited(sourceEdit->text().trimmed());
    });
    sourceRow = makeRows();
    sourceRow->addRow("layerSource", tr("Source"), QString(), {sourceEdit});
    sourceRow->fitHeight(0);
    sourceRow->hide();
    sizeRows = makeRows();
    sizeRows->addLength("Scale", tr("Scale"), QString(), 0.1, 6400, true);
    sizeRows->setRamp("Scale", 10, 1000);               // 100 in the middle
    sizeRows->setDefault("Scale", 100);
    sizeRows->addLength("Width", tr("Width"),
                        tr("How wide the shape is with its outline, in photo pixels."),
                        1, 99999, false);
    sizeRows->addLength("Height", tr("Height"),
                        tr("How high the shape is with its outline, in photo pixels."),
                        1, 99999, false);
    sizeRows->addLength("Length", tr("Length"),
                        tr("From end to end, in photo pixels."), 1, 99999, false);
    sizeRows->addSlider("Rotation", tr("Rotation"), QString(), -1800, 1800, 10);
    sizeRows->fitHeight(0);
    connect(sizeRows, &PanelEditor::settingChanged, this,
            [this](const QString &key, const QVariant &v) {
        emit fieldEdited(key == QLatin1String("Scale") ? Scale
                         : key == QLatin1String("Width") ? Width
                         : key == QLatin1String("Height") ? Height
                         : key == QLatin1String("Length") ? Length : Rotation,
                         v.toDouble());
    });

    opacityRow = makeRows();
    PanelParts::AddOpacity(opacityRow,
                           tr("How much of the picture below the layer hides."));
    opacityRow->fitHeight(0);
    connect(opacityRow, &PanelEditor::settingChanged, this, opacity);
    addRows(place, {sourceRow, sizeRows, opacityRow});
    /* ---- How to finish with the tool in hand: with the header folded too ---- */
    auto end = [this](bool cancel) { settle(); emit finishRequested(cancel); };
    finishRow = new FinishRow(this, [end] { end(false); }, [end] { end(true); });
    finishRow->setContentsMargins(G::groupSeparatorInset, 0, G::groupSeparatorInset, kGap);
    outer->addWidget(finishRow);
    finishRow->hide();
    /* ---- What is wrong ---- */
    QVBoxLayout *notes = addBody(notesBody);
    notesBody->hide();
    foldedLbl = addNote(notes, QColor(255, 160, 70));
    problemLbl = addNote(notes, QColor(255, 92, 92));
}

GradientHeader *LayerPanel::makeHeader(const QString &title, const QString &key)
{
    /* It hides nothing itself: setState does, which knows what is under it. */
    GradientHeader *h = new GradientHeader(title, this);
    h->setSubHeader();
    h->setCollapsible(nullptr, "Develop/SectionExpanded/" + key,
                      [this](bool) { settle(); emit folded(); });
    h->hide();
    return h;
}

void LayerPanel::settle()
{
    /* A number half typed is taken while its row is still there. The words have the keys
       next, if it is words that are being typed. */
    QWidget *w = window()->focusWidget();
    if (!w || !isAncestorOf(w) || w == drawing->words()) return;
    w->clearFocus();
    drawing->backToWords();
}

void LayerPanel::setLayerName(const QString &name)
{
/*
    "Kestrel Image Parameters". A new text, shape or paint that will make a layer of its own
    is not the selected layer's, so its header has no name; nor is a name said twice ("Paint
    Paint Parameters") on a layer that is still called after its kind.
*/
    auto title = [&name](GradientHeader *h, const QString &kind, const QString &text,
                         bool named) {
        h->setNamedText(named && name.compare(kind, Qt::CaseInsensitive) != 0
                            ? name : QString(), text);
    };
    title(paintHeader, tr("Paint"), tr("Paint Parameters"), ownLayer && paintIsHere);
    title(textHeader, tr("Text"), tr("Text Parameters"), ownLayer);
    title(shapesHeader, tr("Shapes"), tr("Shapes Parameters"), ownLayer);
    title(imageHeader, tr("Image"), tr("Image Parameters"), ownLayer);
}

void LayerPanel::setAllExpanded(bool expand)
{
    for (GradientHeader *h : {paintHeader, textHeader, shapesHeader, imageHeader})
        if (h->isExpanded() != expand) h->setExpanded(expand);
}

PanelEditor *LayerPanel::makeRows()
{
    PanelEditor *rows = PanelParts::Rows(this);
    everyRows << rows;
    return rows;
}

void LayerPanel::showSizes(const QVector<Field> &wanted)
{
    sizeRows->setRowShown("Scale", wanted.contains(Scale));
    sizeRows->setRowShown("Width", wanted.contains(Width));
    sizeRows->setRowShown("Height", wanted.contains(Height));
    sizeRows->setRowShown("Length", wanted.contains(Length));
}

void LayerPanel::syncFinish()
{
    /* What Return and Esc do with the tool in hand. Properties and Text have something to
       put back: the others' work is on the layer as it is made. */
    const QString undo = QKeySequence(QKeySequence::Undo).toString(QKeySequence::NativeText);
    const QString done = FinishRow::withEither(tr("Done"));
    switch (tool) {
    case LayerTool::Move:
        finishRow->setButtons(FinishRow::withReturn(tr("Done")),
            tr("Keep the layer where it is and put the handles away."),
            FinishRow::withEsc(tr("Cancel")),
            tr("Put the layer back to the place, size and rotation it had when you clicked "
               "Properties."));
        break;
    case LayerTool::Erase:
        finishRow->setButtons(done, tr("Put the eraser away. What you erased stays erased. "
                                       "%1 takes back the last stroke.").arg(undo));
        break;
    case LayerTool::CleanEdge:
        finishRow->setButtons(done, tr("Put the brush away. The cleaning stays. %1 takes "
                                       "back the last change.").arg(undo));
        break;
    case LayerTool::Paint:
        finishRow->setButtons(done, tr("Put the brush away. The paint stays. %1 takes back "
                                       "the last stroke.").arg(undo));
        break;
    case LayerTool::Text:
        /* Return by itself is a new line while words are typed (TextBox). */
        finishRow->setButtons(FinishRow::withCtrlReturn(tr("Done")),
            tr("Keep the text and put the tool away. While you type, %1 by itself starts a "
               "new line.").arg(FinishRow::returnKey()),
            FinishRow::withEsc(tr("Cancel")),
            tr("Drop what you typed or changed and put the tool away. Redo brings it back."));
        break;
    case LayerTool::Shape:
        finishRow->setButtons(done, tr("Put the tool away. The shapes stay. %1 takes back "
                                       "the last change.").arg(undo));
        break;
    }
    finishRow->setVisible(tool != LayerTool::Off);
}

void LayerPanel::setState(const State &st)
{
    populating = true;
    /* A name being typed is not overwritten by a render that lands meanwhile. */
    if (!sourceEdit->hasFocus() || !sourceEdit->isModified()) {
        sourceEdit->setText(st.source);
        sourceEdit->setCursorPosition(0);
    }
    if (st.longEdge > 0.0) {
        drawing->setLongEdge(st.longEdge);
        shape->setLongEdge(st.longEdge);
        for (const char *key : {"Width", "Height", "Length"})
            PanelParts::SetSizeRamp(sizeRows, key, st.longEdge);
    }
    sizeRows->setSliderReal("Scale", st.scale);
    sizeRows->setSliderReal("Width", st.width);
    sizeRows->setSliderReal("Height", st.height);
    sizeRows->setSliderReal("Length", st.width);
    /* Half a turn is the same both ways: the handle stays at the end it was put. */
    const bool atStart = st.rotation >= 179.95 &&
                         sizeRows->sliderEditor("Rotation")->value() <= -179.95;
    sizeRows->setSliderReal("Rotation", atStart ? -180.0 : st.rotation);

    tool = st.tool;
    items = st.items;
    propertiesBtn->setChecked(tool == LayerTool::Move);
    eraserBtn->setChecked(tool == LayerTool::Erase);
    cleanBtn->setChecked(tool == LayerTool::CleanEdge);
    /* With a new text or shape starting, what is selected is not what the rows are
       about. */
    const bool own = st.isLayer && !st.drawsAbove;
    const bool sourced = own && st.hasSource;
    ofText = st.isText;
    const bool casts = st.isText || st.isShape;
    const bool painting = tool == LayerTool::Paint;
    const bool ofPaint = painting || (st.isPaint && !casts);
    paintHeader->setVisible(ofPaint);
    textHeader->setVisible(st.isText);
    shapesHeader->setVisible(st.isShape);
    const bool ofImage = sourced && !ofPaint;       // with Paint in hand, not about it
    imageHeader->setVisible(ofImage);
    ownLayer = own;
    paintIsHere = !painting || st.paintsHere;
    setLayerName(st.name);
    const bool imageOpen = imageHeader->isExpanded();
    sourceRow->setVisible(sourced);
    const bool paintOpen = paintHeader->isExpanded();
    const bool itemOpen = (st.isText ? textHeader : shapesHeader)->isExpanded();
    /* Folded while words are typed on the photo: the box they go to stays, without any
       height. Hidden, it would lose the keys, and the letters be Develop's shortcuts. */
    const bool keys = st.isText && !itemOpen && tool == LayerTool::Text;
    if (st.isText) drawing->setState(st.text);
    drawing->setTyping(tool == LayerTool::Text);
    drawing->setFolded(keys);
    drawing->setVisible(st.isText);
    if (st.isShape) shape->setState(st.shape);
    shape->setVisible(st.isShape);
    itemBody->setMaximumHeight(keys ? 0 : QWIDGETSIZE_MAX);
    /* A brush that works on the layer as it is has only its own rows. */
    const bool cleaning = tool == LayerTool::CleanEdge;
    const bool brushing = tool == LayerTool::Erase || cleaning;
    itemBody->setVisible(casts && !brushing && (itemOpen || keys));

    /* The tool buttons are under the first header, and go with it. */
    const bool headed = ofPaint || casts;
    QBoxLayout *all = static_cast<QBoxLayout *>(layout());
    const QWidget *over = ofPaint ? paintHeader : casts ? shapesHeader : imageHeader;
    if (all->indexOf(toolsBody) != all->indexOf(over) + 1) {
        all->removeWidget(toolsBody);
        all->insertWidget(all->indexOf(over) + 1, toolsBody);
    }
    toolsBody->setVisible(ofPaint ? paintOpen : casts ? itemOpen
                                  : !sourced || imageOpen);
    headerFirst = headed || sourced;
    all->setContentsMargins(0, headerFirst ? 4 : 0, 0, 0);     // a mask's has it too
    toolsBody->layout()->setContentsMargins(0, 6, 0, kGap);
    itemBody->layout()->setContentsMargins(0, ofPaint ? kGap : 0, 0, kGap);
    shadowOn->setCheckboxValue("shadow", st.shadow.on);
    shadowRows->setSliderReal("shadowStrength", st.shadow.strength);
    shadowRows->setSliderReal("shadowSoftness", st.shadow.softness);
    shadowRows->setSliderReal("shadowDistance", st.shadow.distance);
    const QSet<int> &mixed = st.shadow.mixed;
    shadowOn->setMixed("shadow", mixed.contains(ShadowEdit::On));
    shadowRows->setMixed("shadowStrength", mixed.contains(ShadowEdit::Strength));
    shadowRows->setMixed("shadowSoftness", mixed.contains(ShadowEdit::Softness));
    shadowRows->setMixed("shadowDistance", mixed.contains(ShadowEdit::Distance));
    shadowRule->setVisible(casts && !keys);             // Tab would go to them
    shadowOn->setVisible(casts && !keys);
    shadowRows->setVisible(casts && !keys &&
                           (st.shadow.on || mixed.contains(ShadowEdit::On)));
    /* What they are of: the one in hand, selected or the only one there is, or the whole
       layer. */
    showPaint(st);
    using T = ShapeEdit::Type;
    const bool drawingTool = tool == LayerTool::Text || tool == LayerTool::Shape;
    const bool one = casts && (drawingTool ? st.selected < 2 : st.selected == 1);
    const bool several = casts && !one && st.count > 1;
    const bool stroke = st.isPaint && !casts && st.selected == 1;
    showSizes(stroke ? QVector<Field>{}
            : !casts || several ? QVector<Field>{Scale}
            : st.isText ? QVector<Field>{}
            : st.shape.type == T::Line || st.shape.type == T::Arrow
            ? QVector<Field>{Length} : QVector<Field>{Width, Height});
    const bool sized = own && (!drawingTool || st.oneInHand) && st.selected < 2;
    sizeRows->setVisible(sized);
    const QString what = stroke ? tr("the stroke")
                       : !one ? tr("the layer") : st.isText ? tr("the text")
                                                            : tr("the shape");
    sizeRows->setRowToolTip("Rotation", tr("Degrees clockwise, about the center of %1.")
                                            .arg(what));
    sizeRows->setRowToolTip("Scale", casts
        ? tr("How large everything on the layer is, compared with how it was drawn, in "
             "percent.")
        : tr("In percent. At 100 one pixel of the layer covers one pixel of the photo and "
             "is shown exactly as it was pasted."));
    /* Below the color, where there is one; but not below the color of a stroke that makes
       a layer of its own, since it is of the one selected. */
    const bool painted = (painting && st.paintsHere) || ofStrokes;
    drawing->setOpacity(st.opacity, own);
    shape->setOpacity(st.opacity, own);
    paintOpacity->setSliderReal("layerOpacity", st.opacity);
    paintOpacity->setVisible(own && painted);
    opacityRow->setSliderReal("layerOpacity", st.opacity);
    /* A pasted layer's is here again when it would be folded away with the paint. */
    const bool last = own && !casts && (!painted || (!st.isPaint && !paintOpen));
    opacityRow->setVisible(last);
    /* An image's are there for the Properties button only, or when its pixels cannot be
       read: no button can be pressed then, and Source says what is missing. */
    const bool broken = !st.problem.isEmpty() && !st.partly;
    const bool placed = (sized || last) && !brushing &&
                        (casts ? itemOpen
                         : sourced ? ofImage && imageOpen &&
                                     (tool == LayerTool::Move || broken)
                                   : !st.isPaint || paintOpen);
    placeBody->setVisible(placed);
    /* With no rows between them it would be a second line under the tools' own, or one
       under a header. */
    const bool underHeader = casts ? !itemOpen : ofPaint && !paintOpen;
    placeRule->setVisible(!underHeader && (casts || painting || ofStrokes));
    placeBody->layout()->setContentsMargins(0, underHeader ? kGap : 0, 0, kGap);
    syncFinish();
    const bool drawn = st.isLayer && st.shown && (st.problem.isEmpty() || st.partly);
    const QString why = !st.isLayer
        ? tr("This works on an image or annotation layer. Select one under Layers first.")
        : broken
        ? tr("Not available: this layer's pixels cannot be read.")
        : tr("The layer is hidden. Click its eye to show it first.");
    const bool selects = drawn && !items.isEmpty();
    selectBtn->setEnabled(selects);
    selectBtn->setToolTip(selects
        ? st.isText ? tr("Choose a text on this layer to change it, or all of them. With one "
                         "selected on the photo, Tab selects the next annotation.")
        : st.isShape ? tr("Choose a shape on this layer to show its handles, or all of them. "
                          "With one selected on the photo, Tab selects the next one.")
                     : tr("Choose a stroke on this layer to change it, or all of them. With "
                          "one selected on the photo, Tab selects the next annotation.")
        : drawn ? tr("There are no annotations (text, shapes or paint) on this layer to "
                     "select. Use Properties for the whole layer.")
                : why);
    propertiesBtn->setEnabled(drawn);
    eraserBtn->setEnabled(drawn);
    propertiesBtn->setToolTip(drawn
        ? (sourced ? tr("Show the image's source, scale, rotation and opacity. On the photo, "
                        "drag the image to move it, a corner to resize it, or the round "
                        "handle to turn it. Return keeps the change, Esc undoes it.  (%1)")
                   : tr("Change the whole layer. On the photo, drag the layer to move it, a "
                        "corner to resize it, or the round handle to turn it. Return keeps "
                        "the change, Esc undoes it.  (%1)"))
              .arg(QKeySequence("Ctrl+T").toString(QKeySequence::NativeText))
        : why);
    eraserBtn->setToolTip(drawn ? tr("Paint on the photo to erase the layer. Hold Opt/Alt "
                                     "to bring it back.  (%1)")
                                      .arg(QKeySequence("Shift+E").toString(
                                          QKeySequence::NativeText))
                                : why);
    cleanBtn->setEnabled(drawn && st.cutOut);
    cleanBtn->setToolTip(!drawn ? why : st.cutOut
        ? tr("Remove the rim of the old background, such as the white edge around a subject "
             "cut out of a bright sky. It cleans the whole edge, and then you brush where it "
             "is too much or too little.")
        : tr("Not available: no part of this image is transparent, so it has no cut-out "
             "edge to clean."));
    const bool aligns = drawn && casts && st.selected > 1;
    alignBtn->setEnabled(aligns);
    alignBtn->setToolTip(aligns
        ? st.isText ? tr("Line up the %1 selected texts with each other, or space three or "
                         "more evenly.").arg(st.selected)
                    : tr("Line up the %1 selected shapes with each other, or space three or "
                         "more evenly.").arg(st.selected)
        : st.isLayer && !drawn ? why
        : !casts ? tr("This lines up texts or shapes with each other. There are none on "
                      "this layer.")
        : st.isText ? tr("Select two or more texts on one layer to line them up. With no "
                         "tool, Cmd/Ctrl + click each one on the photo, or choose All under "
                         "Select.")
                    : tr("Select two or more shapes on one layer to line them up. With no "
                         "tool, Cmd/Ctrl + click each one on the photo, or choose All under "
                         "Select."));
    /* A pasted or baked layer is one picture, with nothing on it to select or line up. */
    const bool pasted = own && st.pasted;
    selectBtn->setVisible(!sourced);
    alignBtn->setVisible(!sourced);
    cleanBtn->setVisible(pasted);
    /* Another on this layer. A new layer that is starting needs nothing of the one
       selected. */
    makes = st.isText ? LayerTool::Text : st.isShape ? LayerTool::Shape : LayerTool::Paint;
    starting = st.starting;
    const bool above = st.drawsAbove || (ofPaint && !casts && !st.paintsHere);
    const bool begins = above || !own || drawn;
    newBtn->setVisible(headed && !pasted);
    newBtn->setEnabled(begins);
    newBtn->setChecked(starting);
    newBtn->setText(makes == LayerTool::Shape ? tr("New") + " " + QChar(0x25BE)
                                              : tr("New"));
    const QString away = ' ' + tr("Click New again to put the tool away.");
    const QString other = ' ' + tr("For another layer, use Annotations at the top of the "
                                   "Develop panel.");
    newBtn->setToolTip(!begins ? why
        : st.isShape ? (above ? tr("Choose a shape, then drag on the photo to draw it.")
                              : tr("Choose a shape, then drag on the photo to draw it on "
                                   "this layer.") + other)
        : st.isText ? (starting ? tr("Click the photo where the text should start, then "
                                     "type.") + away
                                : tr("Start a new text on this layer.") + other)
        : starting ? tr("Drag on the photo to paint.") + away
                   : tr("Paint more on this layer.") + other);
    QString where, paintWhere;
    if (st.drawsAbove)
        where = (st.isText ? tr("What you type makes a new layer above \"%1\".")
                           : tr("What you draw makes a new layer above \"%1\"."))
                    .arg(st.name);
    else if (painting && !st.paintsHere)
        paintWhere = tr("The first stroke makes a new layer above \"%1\".").arg(st.name);
    else if (painting)
        paintWhere = tr("Drag on the photo to paint on this layer, \"%1\".").arg(st.name);
    else if (ofStrokes && st.selected > 0 && (st.count > 1 || st.elsewhere > 0))
        paintWhere = (st.selected == 1
            ? tr("These settings change the selected stroke.")
            : tr("These settings change the %1 selected strokes.").arg(st.selected)) + ' ' +
            (st.elsewhere > 0
                 ? tr("They do not change what is selected on other layers. Delete deletes "
                      "all that is selected.")
                 : tr("Cmd/Ctrl + click adds or removes one, and Esc selects none."));
    else if (ofStrokes && st.selected == 0 && st.count > 1)
        paintWhere = (st.count == 2
            ? tr("These settings change both strokes on this layer.")
            : tr("These settings change all %1 strokes on this layer.").arg(st.count)) +
            ' ' + (tool == LayerTool::Move
                 ? tr("To change one, press Esc and click it on the photo.")
                 : tr("To change one, click it on the photo."));
    else if (casts && drawingTool && st.selected > 1)
        where = tr("These settings change the %1 selected shapes. Drag a handle to change "
                   "only that one, or click one to select it alone.").arg(st.selected);
    else if (casts && drawingTool)
        where = st.isText ? st.oneInHand
                          ? tr("Click outside the text to add another to this layer.")
                          : tr("Click the photo to add a text to this layer.")
                          : !starting
                          ? tr("Drag outside the shapes to add another to this layer.")
                          : st.shape.type == T::Ellipse
                          ? tr("Drag on the photo to add an ellipse to this layer.")
                          : st.shape.type == T::Line
                          ? tr("Drag on the photo to add a line to this layer.")
                          : st.shape.type == T::Arrow
                          ? tr("Drag on the photo to add an arrow to this layer.")
                          : tr("Drag on the photo to add a rectangle to this layer.");
    else if (casts && st.selected > 0 && (st.count > 1 || st.elsewhere > 0))
        where = (st.selected == 1
            ? st.isText ? tr("These settings change the selected text.")
                        : tr("These settings change the selected shape.")
            : (st.isText ? tr("These settings change the %1 selected texts.")
                         : tr("These settings change the %1 selected shapes."))
                  .arg(st.selected)) + ' ' +
            (st.elsewhere > 0
                 ? tr("They do not change what is selected on other layers. Delete deletes "
                      "all that is selected.")
                 : tr("Cmd/Ctrl + click adds or removes one, and Esc selects none."));
    else if (several) {
        const QString how = tr("To change one, click it on the photo.");
        where = (st.count == 2
            ? st.isText ? tr("These settings change both texts on this layer.")
                        : tr("These settings change both shapes on this layer.")
            : (st.isText ? tr("These settings change all %1 texts on this layer.")
                         : tr("These settings change all %1 shapes on this layer."))
                  .arg(st.count)) + ' ' + how;
    }
    auto say = [](QLabel *label, const QString &text) {
        label->setText(text);
        label->setVisible(!text.isEmpty());
        return !text.isEmpty();
    };
    say(itemLbl, where);
    say(paintLbl, paintWhere);
    /* What the button that is pressed does, right under the buttons. */
    QString told;
    if (ofImage) {
        told = tool == LayerTool::Move
            ? tr("Drag the image to move it, a corner to resize it, or the round handle to "
                 "turn it.")
            : tool == LayerTool::Erase
            ? tr("Paint on the photo to erase the image. Hold Opt/Alt to bring it back.")
            : cleaning
            ? tr("Paint along the edge where it is cleaned too much or too little, then set "
                 "Edge opacity for that stroke. To change an earlier stroke, click its dot on "
                 "the photo.")
            : drawn ? tr("Click Properties to move, resize or turn the image, or to change "
                         "its opacity.")
            : broken ? QString()                // told below
                     : why;
        if (!st.baked.isEmpty()) told = st.baked + ' ' + told;
    }
    else if (own && tool == LayerTool::Move)
        told = tr("Drag the layer to move it, a corner to resize it, or the round handle to "
                  "turn it.");
    else if (own && tool == LayerTool::Erase)
        told = tr("Paint on the photo to erase the layer. Hold Opt/Alt to bring it back.");
    say(toolLbl, told);
    paintRows->setVisible(painting || ofStrokes);
    pickLbl->setVisible(painting);              // the click is the Paint tool's
    brushRows->setRowShown("brushFlow", !cleaning);     // it has an opacity instead
    brushRows->setVisible(brushing || painting || ofStrokes);
    edgeRows->setVisible(cleaning);
    if (cleaning) showEdge(st);
    /* What could not be drawn of a text is told with its rows folded too. */
    const bool left = say(foldedLbl, st.isText && !itemOpen ? st.text.note : QString());
    const bool wrong = say(problemLbl, st.problem);
    notesBody->layout()->setContentsMargins(0, underHeader && !placed ? kGap : 0, 0, kGap);
    notesBody->setVisible(left || wrong);
    populating = false;
}

void LayerPanel::showEdge(const State &st)
{
    const bool stroke = st.edgeStroke >= 0;
    if (edgePart->count() != st.edgeStrokes + 1) {
        edgePart->clear();
        edgePart->addItem(tr("Whole edge"));
        for (int i = 1; i <= st.edgeStrokes; ++i) edgePart->addItem(tr("Stroke %1").arg(i));
    }
    edgePart->setCurrentIndex(st.edgeStroke + 1);
    edgeDelete->setEnabled(stroke);
    edgeDelete->setToolTip(stroke
        ? tr("Delete this stroke. The Delete key does it too.")
        : tr("This deletes a stroke, and none is selected. To turn the cleaning off, set "
             "Edge opacity to 0."));
    edgeRows->setSliderReal("edgeOpacity", st.edgeOpacity);
    edgeRows->setRowToolTip("edgeOpacity", stroke
        ? tr("How much the edge under this stroke is cleaned, in place of what is set for "
             "the whole edge. At 0 it is as it was. The next stroke begins with the same.")
        : tr("How much the edge is cleaned where there is no stroke. How far in it works is "
             "found for each part: a pixel or two where it is crisp, more in hair and "
             "feathers. Set it to 0 to clean only where you brush."));
}

void LayerPanel::startNew()
{
/*
    New: another text, or paint, at once; of the shapes the one chosen from its menu.
*/
    if (G::isLogger) G::log("LayerPanel::startNew");
    newBtn->setChecked(starting);           // it follows the tool, not the click
    if (makes != LayerTool::Shape) { emit newRequested(makes, -1); return; }
    QMenu menu(this);
    for (int t = 0; t < ShapeEdit::TypeCount; ++t)
        menu.addAction(ShapeEdit::nameOf(t))->setData(t);
    if (const QAction *chosen = menu.exec(newBtn->mapToGlobal(
            QPoint(0, newBtn->height() + 2))))
        emit newRequested(LayerTool::Shape, chosen->data().toInt());
}

void LayerPanel::showSelectMenu()
{
/*
    All, and each text, shape or stroke on the layer. The check is on what is selected now.
    What the pointer is on is shown on the photo.
*/
    if (G::isLogger) G::log("LayerPanel::showSelectMenu");
    /* A copy: closing the menu can settle a text being typed, which comes to setState. */
    const QVector<Item> listed = items;
    if (listed.isEmpty()) return;
    QMenu menu(this);
    auto add = [&menu](const QString &name, bool on) {
        QAction *a = menu.addAction(QString(name).replace('&', "&&"));
        a->setCheckable(true);
        a->setChecked(on);
        return a;
    };
    QVector<int> every;
    bool allOn = true;
    for (const Item &item : listed) {
        every << item.at;
        allOn = allOn && item.selected;
    }
    const QAction *all = add(tr("All"), allOn);
    menu.addSeparator();
    QVector<const QAction *> each;
    for (const Item &item : listed) each << add(item.name, item.selected && !allOn);
    auto itemsOf = [&](const QAction *a) {
        if (a && a == all) return every;
        const auto i = a ? each.indexOf(a) : -1;
        return i >= 0 ? QVector<int>{listed.at(i).at} : QVector<int>();
    };
    new MenuPointer(&menu, [&](const QAction *a) { emit itemsPointed(itemsOf(a)); });
    const QAction *chosen = menu.exec(selectBtn->mapToGlobal(
        QPoint(0, selectBtn->height() + 2)));
    emit itemsPointed({});
    if (const QVector<int> at = itemsOf(chosen); !at.isEmpty()) emit itemsChosen(at);
}

QString LayerPanel::alignName(int how)
{
    using LayerItems::LineUp;
    switch (LineUp(how)) {
    case LineUp::Left:   return tr("Left edges");
    case LineUp::Center: return tr("Horizontal centers");
    case LineUp::Right:  return tr("Right edges");
    case LineUp::Top:    return tr("Top edges");
    case LineUp::Middle: return tr("Vertical centers");
    case LineUp::Bottom: return tr("Bottom edges");
    case LineUp::SpaceAcross: return tr("Space evenly horizontally");
    case LineUp::SpaceDown:   return tr("Space evenly vertically");
    }
    return QString();
}

void LayerPanel::showAlignMenu()
{
    if (G::isLogger) G::log("LayerPanel::showAlignMenu");
    using LayerItems::LineUp;
    QMenu menu(this);
    menu.setToolTipsVisible(true);
    auto add = [&menu](LineUp how, const QString &tip) {
        QAction *a = menu.addAction(alignName(int(how)));
        a->setToolTip(tip);
        a->setData(int(how));
        return a;
    };
    add(LineUp::Left, tr("Move them left, to the left edge of the one furthest left."));
    add(LineUp::Center, tr("Move them left or right, so that their centers are one above "
                           "the other."));
    add(LineUp::Right, tr("Move them right, to the right edge of the one furthest right."));
    menu.addSeparator();
    add(LineUp::Top, tr("Move them up, to the top edge of the highest one."));
    add(LineUp::Middle, tr("Move them up or down, so that their centers are side by side."));
    add(LineUp::Bottom, tr("Move them down, to the bottom edge of the lowest one."));
    menu.addSeparator();
    const bool gaps = std::count_if(items.cbegin(), items.cend(), [](const Item &item) {
        return item.selected;
    }) > 2;
    const QString few = tr("Select three or more to space them evenly. Between two there is "
                           "only one gap.");
    add(LineUp::SpaceAcross, gaps ? tr("Make the gaps between them the same, from left to "
                                       "right. The first and the last stay where they are.")
                                  : few)->setEnabled(gaps);
    add(LineUp::SpaceDown, gaps ? tr("Make the gaps between them the same, from top to "
                                     "bottom. The first and the last stay where they are.")
                                : few)->setEnabled(gaps);
    if (const QAction *chosen = menu.exec(alignBtn->mapToGlobal(
            QPoint(0, alignBtn->height() + 2))))
        emit itemsAligned(chosen->data().toInt());
}

void LayerPanel::setBrush(double size, double feather, double flow)
{
    nextSize = size;
    nextFeather = feather;
    nextFlow = flow;
    if (ofStrokes) return;                      // showPaint has them when it is their turn
    brushRows->setSliderReal("brushSize", size);
    brushRows->setSliderReal("brushFeather", feather);
    brushRows->setSliderReal("brushFlow", flow);
}

void LayerPanel::editColor(const QColor &color)
{
    if (ofStrokes) emit strokesEdited(StrokeItems::Color, color);
    else emit colorEdited(color);
}

void LayerPanel::showPaint(const State &st)
{
/*
    Color, Size, Feather and Flow: of the strokes the rows are about, or of the brush in
    hand.
*/
    const bool was = ofStrokes;
    ofStrokes = st.ofStrokes;
    if (!ofStrokes && !was) return;             // setPaint and setBrush keep them
    auto mixed = [&](int f) { return ofStrokes && st.strokes.mixed.contains(f); };
    colorBtn->setColor(ofStrokes ? st.strokes.color : nextColor, mixed(StrokeItems::Color));
    colorBtn->setToolTip(!ofStrokes
        ? tr("The color to paint with. Click to choose another, or hold Opt/Alt and click "
             "the photo to take one from it.")
        : mixed(StrokeItems::Color)
        ? tr("The strokes have different colors. Click to choose one for all.")
        : tr("The color of the paint. Click to choose another."));
    auto row = [&](const char *key, int field, double value, const QString &same,
                   const QString &differ) {
        brushRows->setSliderReal(key, value);
        brushRows->setMixed(key, mixed(field));
        brushRows->setRowToolTip(key, mixed(field) ? differ : same);
    };
    row("brushSize", StrokeItems::Size, ofStrokes ? st.strokes.size : nextSize,
        ofStrokes ? tr("How thick the stroke is, as a percentage of the photo's long edge.")
                  : tr("Brush diameter, as a percentage of the photo's long edge. The mouse "
                       "wheel and [ ] on the photo change it too."),
        tr("The strokes differ in this. Drag or type to make them all as thick."));
    row("brushFeather", StrokeItems::Feather, ofStrokes ? st.strokes.feather : nextFeather,
        ofStrokes ? tr("How soft the stroke's edge is.")
                  : tr("How soft the brush's edge is. Shift with the wheel or [ ] on the "
                       "photo changes it too."),
        tr("The strokes differ in this. Drag or type to make them all as soft."));
    row("brushFlow", StrokeItems::Flow, ofStrokes ? st.strokes.flow : nextFlow,
        ofStrokes ? tr("How much color the stroke lays down.")
                  : tr("How much one stroke lays down or takes away."),
        tr("The strokes differ in this. Drag or type to make them all the same."));
}

void LayerPanel::setPaint(const QColor &color)
{
    nextColor = color;
    if (!ofStrokes) colorBtn->setColor(color);
}

void LayerPanel::setCaptionWidth(int w)
{
    for (PanelEditor *rows : everyRows) rows->setCaptionWidth(w);
    drawing->setCaptionWidth(w);
    shape->setCaptionWidth(w);
}

void LayerPanel::paintEvent(QPaintEvent *)
{
    /* The background every Develop panel's contents sit on (MaskPanel's). */
    QPainter p(this);
    p.fillRect(rect(), G::panelContentBg);
}
