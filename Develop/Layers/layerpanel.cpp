#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/colorswatch.h"
#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/layertool.h"           // LayerTool::Mode
#include "Develop/Layers/panelparts.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/Properties/paneleditor.h"
#include "Main/dockwidget.h"                    // BarBtn
#include "Main/global.h"
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

using PanelParts::Caption;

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
    outer->setContentsMargins(0, 6, 0, 8);
    outer->setSpacing(8);

    /* The [?] sits under the bar's [:], in whichever row is the top one. */
    auto help = [this] {
        BarBtn *b = new BarBtn();
        b->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
        b->setIconSize(QSize(16, 16));
        b->setToolTip(tr("Layers help"));
        connect(b, &BarBtn::clicked, this, &LayerPanel::helpRequested);
        return b;
    };

    /* ---- Where the pixels came from. Not of paint, nor with no layer yet. ---- */
    sourceRow = new QWidget(this);
    sourceRow->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *src = new QHBoxLayout(sourceRow);
    src->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0,
                            G::headerBtnRightInset, 0);
    src->setSpacing(10);
    sourceEdit = new QLineEdit(sourceRow);
    sourceEdit->setPlaceholderText(tr("Image the pixels came from"));
    sourceEdit->setToolTip(tr("A note of where this layer's pixels came from, such as the "
                              "name of the image. Kept with the layer and shown in the "
                              "layers list."));
    connect(sourceEdit, &QLineEdit::editingFinished, this, [this] {
        if (!populating) emit sourceEdited(sourceEdit->text().trimmed());
    });
    src->addWidget(Caption(tr("Source"), sourceRow));
    src->addWidget(sourceEdit, 1);
    src->addWidget(help());
    outer->addWidget(sourceRow);

    /* ---- Tools ---- */
    const QString btnCss = buttonCss(8);        // five of them, within the dock's width
    QHBoxLayout *tools = new QHBoxLayout;
    tools->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0,
                              G::headerBtnRightInset, 0);
    tools->setSpacing(4);
    auto button = [&](const QString &text) {
        QPushButton *b = new QPushButton(text, this);
        b->setStyleSheet(btnCss);
        b->setFocusPolicy(Qt::NoFocus);         // Return and Esc stay the tool's
        return b;
    };
    selectBtn = button(tr("Select") + " " + QChar(0x25BE));     // the menu cue
    connect(selectBtn, &QPushButton::clicked, this, &LayerPanel::showSelectMenu);
    moveBtn = button(tr("Move"));
    moveBtn->setCheckable(true);
    eraserBtn = button(tr("Eraser"));
    eraserBtn->setCheckable(true);
    /* clicked, not toggled: the checked state follows the tool through setState. */
    connect(moveBtn, &QPushButton::clicked, this, [this] {
        emit toolRequested(tool == LayerTool::Move ? LayerTool::Off : LayerTool::Move);
    });
    connect(eraserBtn, &QPushButton::clicked, this, [this] {
        emit toolRequested(tool == LayerTool::Erase ? LayerTool::Off : LayerTool::Erase);
    });
    paintBtn = button(tr("Paint"));
    paintBtn->setCheckable(true);
    connect(paintBtn, &QPushButton::clicked, this, [this] {
        emit toolRequested(tool == LayerTool::Paint ? LayerTool::Off : LayerTool::Paint);
    });
    blurBtn = button(tr("Blur"));
    blurBtn->setCheckable(true);
    connect(blurBtn, &QPushButton::clicked, this, [this] {
        emit toolRequested(tool == LayerTool::Blur ? LayerTool::Off : LayerTool::Blur);
    });
    tools->addWidget(selectBtn);
    tools->addWidget(moveBtn);
    tools->addWidget(eraserBtn);
    tools->addWidget(paintBtn);
    tools->addWidget(blurBtn);
    tools->addStretch(1);
    toolsHelp = help();                 // shown until setState: counts in the dock's width
    tools->addWidget(toolsHelp);
    outer->addLayout(tools);

    auto addRule = [this, outer] {
        QWidget *rule = new QWidget(this);
        rule->setAttribute(Qt::WA_TranslucentBackground);
        rule->setFixedHeight(G::groupSeparatorWidth);
        outer->addWidget(rule);
        return rule;
    };
    toolsRule = addRule();

    const QString noteCss = G::labelCss(G::textColor, qMax(7, G::strFontSize.toInt() - 1));
    newLayerLbl = new QLabel(this);
    newLayerLbl->setStyleSheet(noteCss);
    newLayerLbl->setWordWrap(true);
    newLayerLbl->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0, 10, 0);
    outer->addWidget(newLayerLbl);
    newLayerLbl->hide();

    auto addRows = [outer](PanelEditor *rows) {
        QVBoxLayout *l = new QVBoxLayout;
        l->setContentsMargins(0, 0, 10, 0);
        l->addWidget(rows);
        outer->addLayout(l);
    };

    /* ---- The paint ---- */
    paintRows = new QWidget(this);
    paintRows->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *pl = new QVBoxLayout(paintRows);
    pl->setContentsMargins(0, 2, 10, 0);
    pl->setSpacing(6);
    colorBtn = new ColorSwatch(QSize(52, 22), paintRows);
    colorBtn->setToolTip(tr("The color to paint with. Click to choose another, or hold "
                            "Opt/Alt and click the photo to take one from it."));
    connect(colorBtn, &QAbstractButton::clicked, this, [this] {
        colorBtn->edit(tr("Paint Color"));
    });
    connect(colorBtn, &ColorSwatch::edited, this, &LayerPanel::colorEdited);
    QWidget *recent = new QWidget(paintRows);
    recent->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *rl = new QHBoxLayout(recent);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(6);
    for (ColorSwatch *&b : recentBtns) {
        b = new ColorSwatch(QSize(18, 18), recent);
        connect(b, &QAbstractButton::clicked, this, [this, b] { emit colorEdited(b->color()); });
        rl->addWidget(b);
    }
    paintColor = makeRows();
    paintColor->addRow("paintColor", tr("Color"), QString(), {colorBtn});
    paintColor->addRow("paintRecent", tr("Recent"), QString(), {recent});
    paintColor->fitHeight(0);
    pl->addWidget(paintColor);
    for (ColorSwatch *b : recentBtns) b->hide();        // once they have made their row
    QLabel *pickLbl = new QLabel(tr("Opt/Alt-click the photo to take a color from it."),
                                 paintRows);
    pickLbl->setStyleSheet(noteCss);
    pickLbl->setWordWrap(true);
    pickLbl->setContentsMargins(PanelParts::Inset(), 0, 0, 0);
    pl->addWidget(pickLbl);
    const auto opacity = [this](const QString &, const QVariant &v) {
        emit opacityEdited(v.toInt());
    };
    paintOpacity = makeRows();
    PanelParts::AddOpacity(paintOpacity, tr("How solid the paint is. It is the layer's, so "
                                            "it is for all the paint on the layer."));
    paintOpacity->fitHeight(0);
    connect(paintOpacity, &PanelEditor::settingChanged, this, opacity);
    pl->addWidget(paintOpacity);
    outer->addWidget(paintRows);
    paintRows->hide();

    /* ---- How soft Blur makes it ---- */
    blurRows = makeRows();
    blurRows->addSlider("blurBrushAmount", tr("Amount"),
                        tr("How soft the brush makes the layer. The same scale as "
                           "Effects > Blur > Amount."), 1, 1000, 10);
    blurRows->fitHeight(0);
    connect(blurRows, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &) {
        emit blurEdited(blurRows->sliderInt("blurBrushAmount") / 10.0);
    });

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
                         tr("How much one stroke lays down, takes away or softens."),
                         1, 100);
    brushRows->fitHeight(0);
    connect(brushRows, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &) {
        emit brushEdited(brushRows->sliderInt("brushSize") / 10.0,
                         brushRows->sliderInt("brushFeather"),
                         brushRows->sliderInt("brushFlow"));
    });
    addRows(blurRows);
    addRows(brushRows);
    blurRows->hide();
    brushRows->hide();

    drawing = new DrawingPanel(this);
    outer->addWidget(drawing);
    drawing->hide();
    shape = new ShapePanel(this);
    outer->addWidget(shape);
    shape->hide();
    connect(drawing, &DrawingPanel::opacityEdited, this, &LayerPanel::opacityEdited);
    connect(shape, &ShapePanel::opacityEdited, this, &LayerPanel::opacityEdited);

    /* ---- The shadow of either ---- */
    shadowRule = addRule();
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
    addRows(shadowOn);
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
    addRows(shadowRows);
    shadowOn->hide();
    shadowRows->hide();

    /* ---- Where it sits, and how large it is: which of those showSizes says ---- */
    placeRule = addRule();
    placeRule->hide();
    corner = new QWidget(this);
    corner->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *xy = new QHBoxLayout(corner);
    xy->setContentsMargins(PanelParts::Inset(), 2, 10 + G::propertyWidgetMarginRight, 0);
    xy->setSpacing(10);
    xy->addWidget(Caption(tr("X"), corner));
    xy->addWidget(cornerX = makeCorner(X), 1);
    xy->addSpacing(6);
    xy->addWidget(Caption(tr("Y"), corner));
    xy->addWidget(cornerY = makeCorner(Y), 1);
    outer->addWidget(corner);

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
    addRows(sizeRows);

    opacityRow = makeRows();
    PanelParts::AddOpacity(opacityRow,
                           tr("How much of the picture below the layer hides."));
    opacityRow->fitHeight(0);
    connect(opacityRow, &PanelEditor::settingChanged, this, opacity);
    addRows(opacityRow);

    /* ---- A baked layer says what it is, and any layer what is wrong ---- */
    bakedLbl = new QLabel(this);
    bakedLbl->setStyleSheet(noteCss);
    bakedLbl->setWordWrap(true);
    bakedLbl->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0, 10, 0);
    outer->addWidget(bakedLbl);
    bakedLbl->hide();
    problemLbl = new QLabel(this);
    problemLbl->setStyleSheet(G::labelCss(QColor(255, 92, 92),
                                          qMax(7, G::strFontSize.toInt() - 1)));
    problemLbl->setWordWrap(true);
    problemLbl->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0, 10, 0);
    outer->addWidget(problemLbl);
    problemLbl->hide();
}

PanelEditor *LayerPanel::makeRows()
{
    PanelEditor *rows = PanelParts::Rows(this);
    everyRows << rows;
    return rows;
}

QDoubleSpinBox *LayerPanel::makeCorner(Field field)
{
    /* It is used once it is whole, not at every digit. */
    QDoubleSpinBox *s = new QDoubleSpinBox(this);
    s->setDecimals(0);
    s->setRange(-99999, 99999);
    s->setSuffix(tr(" px"));
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setKeyboardTracking(false);
    s->setMinimumWidth(s->fontMetrics().horizontalAdvance("-10000 px") + 16);
    s->setToolTip(field == X ? tr("Left edge of the layer, in photo pixels.")
                             : tr("Top edge of the layer, in photo pixels."));
    connect(s, &QDoubleSpinBox::valueChanged, this, [this, field](double v) {
        if (!populating) emit fieldEdited(field, v);
    });
    return s;
}

void LayerPanel::showSizes(const QVector<Field> &wanted)
{
    sizeRows->setRowShown("Scale", wanted.contains(Scale));
    sizeRows->setRowShown("Width", wanted.contains(Width));
    sizeRows->setRowShown("Height", wanted.contains(Height));
    sizeRows->setRowShown("Length", wanted.contains(Length));
}

void LayerPanel::setState(const State &st)
{
    populating = true;
    /* A name being typed is not overwritten by a render that lands meanwhile. */
    if (!sourceEdit->hasFocus() || !sourceEdit->isModified()) {
        sourceEdit->setText(st.source);
        sourceEdit->setCursorPosition(0);
    }
    cornerX->setValue(st.x);
    cornerY->setValue(st.y);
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
    moveBtn->setChecked(tool == LayerTool::Move);
    eraserBtn->setChecked(tool == LayerTool::Erase);
    paintBtn->setChecked(tool == LayerTool::Paint);
    blurBtn->setChecked(tool == LayerTool::Blur);
    /* With a new text or shape starting, what is selected is not what the rows are
       about. */
    const bool own = st.isLayer && !st.drawsAbove;
    const bool sourced = own && st.hasSource;
    sourceRow->setVisible(sourced);
    toolsHelp->setVisible(!sourced);
    if (st.isText) drawing->setState(st.text);
    drawing->setTyping(tool == LayerTool::Text);
    drawing->setVisible(st.isText);
    if (st.isShape) shape->setState(st.shape, tool == LayerTool::Shape);
    shape->setVisible(st.isShape);
    ofText = st.isText;
    const bool casts = st.isText || st.isShape;
    shadowOn->setCheckboxValue("shadow", st.shadow.on);
    shadowRows->setSliderReal("shadowStrength", st.shadow.strength);
    shadowRows->setSliderReal("shadowSoftness", st.shadow.softness);
    shadowRows->setSliderReal("shadowDistance", st.shadow.distance);
    const QSet<int> &mixed = st.shadow.mixed;
    shadowOn->setMixed("shadow", mixed.contains(ShadowEdit::On));
    shadowRows->setMixed("shadowStrength", mixed.contains(ShadowEdit::Strength));
    shadowRows->setMixed("shadowSoftness", mixed.contains(ShadowEdit::Softness));
    shadowRows->setMixed("shadowDistance", mixed.contains(ShadowEdit::Distance));
    shadowRule->setVisible(casts);
    shadowOn->setVisible(casts);
    shadowRows->setVisible(casts && (st.shadow.on || mixed.contains(ShadowEdit::On)));
    /* What they are of: the one in hand, selected or the only one there is, or the whole
       layer. */
    using T = ShapeEdit::Type;
    const bool drawingTool = tool == LayerTool::Text || tool == LayerTool::Shape;
    const bool one = casts && (drawingTool ? st.selected < 2 : st.selected == 1);
    const bool several = casts && !one && st.count > 1;
    showSizes(!casts || several ? QVector<Field>{Scale}
            : st.isText ? QVector<Field>{}
            : st.shape.type == T::Line || st.shape.type == T::Arrow
            ? QVector<Field>{Length} : QVector<Field>{Width, Height});
    const bool sized = own && (!drawingTool || st.oneInHand) && !(casts && st.selected > 1);
    sizeRows->setVisible(sized);
    corner->setVisible(sourced);
    const QString what = !one ? tr("the layer") : st.isText ? tr("the text")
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
    const bool painted = tool == LayerTool::Paint && st.paintsHere;
    drawing->setOpacity(st.opacity, own);
    shape->setOpacity(st.opacity, own);
    paintOpacity->setSliderReal("layerOpacity", st.opacity);
    paintOpacity->setVisible(own && painted);
    opacityRow->setSliderReal("layerOpacity", st.opacity);
    const bool last = own && !casts && !painted;
    opacityRow->setVisible(last);
    /* With no rows between them it would be a second line under the tools' own. */
    placeRule->setVisible((sized || last) && (casts || tool == LayerTool::Erase ||
                                  tool == LayerTool::Paint || tool == LayerTool::Blur));
    const bool drawn = st.isLayer && st.shown && (st.problem.isEmpty() || st.partly);
    const QString why = !st.isLayer
        ? tr("This works on a pixel layer. Select one under Layers first.")
        : !st.problem.isEmpty() && !st.partly
        ? tr("Not available: this layer's pixels cannot be read.")
        : tr("The layer is hidden. Click its eye to show it first.");
    const bool selects = drawn && !items.isEmpty();
    selectBtn->setEnabled(selects);
    selectBtn->setToolTip(selects
        ? st.isText ? tr("Choose a text on this layer to change it, or all of them. With one "
                         "selected on the photo, Tab selects the next annotation.")
        : st.isShape ? tr("Choose a shape on this layer to show its handles, or all of them. "
                          "With one selected on the photo, Tab selects the next one.")
                     : tr("Select the paint on this layer. Tab then selects the next "
                          "annotation.")
        : drawn ? tr("There are no annotations (text, shapes or paint) on this layer to "
                     "select. Use Move for the whole layer.")
                : why);
    moveBtn->setEnabled(drawn);
    eraserBtn->setEnabled(drawn);
    moveBtn->setToolTip(drawn ? tr("Drag the layer to move it, a corner to scale it, the "
                                   "round handle to turn it. Return keeps the change, Esc "
                                   "undoes it.  (%1)")
                                    .arg(QKeySequence("Ctrl+T").toString(
                                        QKeySequence::NativeText))
                              : why);
    eraserBtn->setToolTip(drawn ? tr("Paint on the photo to erase the layer. Hold Opt/Alt "
                                     "to bring it back.  (%1)")
                                      .arg(QKeySequence("Shift+E").toString(
                                          QKeySequence::NativeText))
                                : why);
    const bool paints = drawn || !st.paintsHere;
    paintBtn->setEnabled(paints);
    paintBtn->setToolTip(paints ? tr("Paint on the photo with a color. Hold Opt/Alt and "
                                     "click to take a color from the photo.  (%1)")
                                      .arg(QKeySequence("Shift+B").toString(
                                          QKeySequence::NativeText))
                                : why);
    /* On what is not a pasted layer it makes a mask that blurs, which needs no pixels. */
    const bool blurs = drawn || !st.blursHere;
    const QString blurKey = QKeySequence("Alt+B").toString(QKeySequence::NativeText);
    blurBtn->setEnabled(blurs);
    blurBtn->setToolTip(!blurs ? why
        : st.blursHere ? tr("Paint on the layer to soften its pixels and its edge. The "
                            "photo under it is not touched.  (%1)").arg(blurKey)
        : st.blursMore ? tr("Paint on the photo to blur more of it, in the mask \"%1\".  "
                            "(%2)").arg(st.name, blurKey)
                       : tr("Paint on the photo to blur it. This makes a new mask above "
                            "\"%1\".  (%2)").arg(st.name, blurKey));
    QString where;
    if (st.drawsAbove)
        where = (st.isText ? tr("What you type makes a new layer above \"%1\".")
                           : tr("What you draw makes a new layer above \"%1\"."))
                    .arg(st.name);
    else if (tool == LayerTool::Paint && !st.paintsHere)
        where = tr("The first stroke makes a new layer above \"%1\".").arg(st.name);
    else if (casts && drawingTool && st.selected > 1)
        where = tr("These settings change the %1 selected shapes. Drag a handle to change "
                   "only that one, or click one to select it alone.").arg(st.selected);
    else if (casts && drawingTool)
        where = st.isText ? tr("Click beside the text to add another to this layer.")
                          : tr("Drag beside the shapes to add another to this layer.");
    else if (casts && st.count > 1 && st.selected > 0)
        where = (st.selected == 1
            ? st.isText ? tr("These settings change the selected text.")
                        : tr("These settings change the selected shape.")
            : (st.isText ? tr("These settings change the %1 selected texts.")
                         : tr("These settings change the %1 selected shapes."))
                  .arg(st.selected)) + ' ' +
            tr("Cmd/Ctrl + click adds or removes one, and Esc selects none.");
    else if (several) {
        const QString how = tr("To change one, click it on the photo.");
        where = (st.count == 2
            ? st.isText ? tr("These settings change both texts on this layer.")
                        : tr("These settings change both shapes on this layer.")
            : (st.isText ? tr("These settings change all %1 texts on this layer.")
                         : tr("These settings change all %1 shapes on this layer."))
                  .arg(st.count)) + ' ' + how;
    }
    newLayerLbl->setText(where);
    newLayerLbl->setVisible(!where.isEmpty());
    paintRows->setVisible(tool == LayerTool::Paint);
    blurRows->setVisible(tool == LayerTool::Blur);
    brushRows->setVisible(tool == LayerTool::Erase || tool == LayerTool::Paint ||
                          tool == LayerTool::Blur);
    bakedLbl->setText(st.baked);
    bakedLbl->setVisible(!st.baked.isEmpty());
    problemLbl->setText(st.problem);
    problemLbl->setVisible(!st.problem.isEmpty());
    populating = false;
}

void LayerPanel::showSelectMenu()
{
/*
    All, and each text or shape on the layer. The check is on what is selected now.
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
    const QAction *chosen = menu.exec(selectBtn->mapToGlobal(
        QPoint(0, selectBtn->height() + 2)));
    if (!chosen) return;
    if (chosen == all) emit itemsChosen(every);
    else if (const auto i = each.indexOf(chosen); i >= 0) emit itemsChosen({listed.at(i).at});
}

void LayerPanel::setBrush(double size, double feather, double flow)
{
    brushRows->setSliderReal("brushSize", size);
    brushRows->setSliderReal("brushFeather", feather);
    brushRows->setSliderReal("brushFlow", flow);
}

void LayerPanel::setBlur(double amount)
{
    blurRows->setSliderReal("blurBrushAmount", amount);
}

void LayerPanel::setPaint(const QColor &color, const QVector<QColor> &recent)
{
    colorBtn->setColor(color);
    paintColor->setRowShown("paintRecent", !recent.isEmpty());
    for (int i = 0; i < kRecentColors; ++i) {
        ColorSwatch *b = recentBtns[i];
        b->setVisible(i < recent.size());
        if (i >= recent.size()) continue;
        b->setColor(recent.at(i));
        b->setToolTip(tr("Painted with before: %1. Click to use it again.")
                          .arg(recent.at(i).name()));
    }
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
    const int inset = G::groupSeparatorInset;
    for (const QWidget *rule : {toolsRule, shadowRule, placeRule})
        if (rule->isVisible())
            p.fillRect(rule->geometry().adjusted(inset, 0, -inset, 0),
                       G::groupSeparatorColor);
}
