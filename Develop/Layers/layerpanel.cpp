#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layertool.h"           // LayerTool::Mode
#include "Develop/Properties/paneleditor.h"
#include "Main/dockwidget.h"                    // BarBtn
#include "Main/global.h"
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
QLabel *Caption(const QString &text, QWidget *parent)
{
    QLabel *l = new QLabel(text, parent);
    l->setStyleSheet(G::labelCss(G::textColor));
    return l;
}
}

QString LayerPanel::buttonCss()
{
    return "QPushButton { background: transparent; min-width: 0; padding: 3px 14px; }"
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

    /* ---- Where the pixels came from. The [?] sits under the bar's [:]. ---- */
    QHBoxLayout *src = new QHBoxLayout;
    src->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0,
                            G::headerBtnRightInset, 0);
    src->setSpacing(10);
    QLabel *sourceLbl = Caption(tr("Source"), this);
    sourceEdit = new QLineEdit(this);
    sourceEdit->setPlaceholderText(tr("Image the pixels came from"));
    sourceEdit->setToolTip(tr("A note of where this layer's pixels came from, such as the "
                              "name of the image. Kept with the layer and shown in the "
                              "layers list."));
    connect(sourceEdit, &QLineEdit::editingFinished, this, [this] {
        if (!populating) emit sourceEdited(sourceEdit->text().trimmed());
    });
    BarBtn *helpBtn = new BarBtn();
    helpBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    helpBtn->setIconSize(QSize(16, 16));
    helpBtn->setToolTip(tr("Layers help"));
    connect(helpBtn, &BarBtn::clicked, this, &LayerPanel::helpRequested);
    src->addWidget(sourceLbl);
    src->addWidget(sourceEdit, 1);
    src->addWidget(helpBtn);
    outer->addLayout(src);

    /* ---- Tools ---- */
    const QString btnCss = buttonCss();
    QHBoxLayout *tools = new QHBoxLayout;
    tools->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0, 10, 0);
    tools->setSpacing(8);
    auto button = [&](const QString &text) {
        QPushButton *b = new QPushButton(text, this);
        b->setStyleSheet(btnCss);
        b->setFocusPolicy(Qt::NoFocus);         // Return and Esc stay the tool's
        return b;
    };
    moveBtn = button(tr("Move"));
    moveBtn->setCheckable(true);
    eraserBtn = button(tr("Eraser"));
    eraserBtn->setCheckable(true);
    bakeBtn = button(tr("Bake"));
    /* clicked, not toggled: the checked state follows the tool through setState. */
    connect(moveBtn, &QPushButton::clicked, this, [this] {
        emit toolRequested(tool == LayerTool::Move ? LayerTool::Off : LayerTool::Move);
    });
    connect(eraserBtn, &QPushButton::clicked, this, [this] {
        emit toolRequested(tool == LayerTool::Erase ? LayerTool::Off : LayerTool::Erase);
    });
    connect(bakeBtn, &QPushButton::clicked, this, &LayerPanel::bakeRequested);
    tools->addWidget(moveBtn);
    tools->addWidget(eraserBtn);
    tools->addStretch(1);
    tools->addWidget(bakeBtn);
    outer->addLayout(tools);

    /* ---- Where it sits ---- */
    QGridLayout *g = new QGridLayout;
    g->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 2, 10, 0);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(8);
    g->addWidget(Caption(tr("X"), this), 0, 0);
    g->addWidget(makeField(X, -99999, 99999, 0, tr(" px"),
                           tr("Left edge of the layer, in photo pixels.")), 0, 1);
    g->addWidget(Caption(tr("Y"), this), 0, 2);
    g->addWidget(makeField(Y, -99999, 99999, 0, tr(" px"),
                           tr("Top edge of the layer, in photo pixels.")), 0, 3);
    g->addWidget(Caption(tr("Scale"), this), 1, 0);
    g->addWidget(makeField(Scale, 0.1, 6400, 1, tr(" %"),
                           tr("At 100 % one pixel of the layer covers one pixel of the "
                              "photo and is shown exactly as it was pasted.")), 1, 1);
    g->addWidget(Caption(tr("Rotation"), this), 1, 2);
    g->addWidget(makeField(Rotation, -180, 180, 1, QString(QChar(0x00B0)),
                           tr("Turned clockwise about the layer's center.")), 1, 3);
    g->setColumnStretch(1, 1);
    g->setColumnStretch(3, 1);
    outer->addLayout(g);

    /* ---- Sliders, drawn by the tree's own delegate ---- */
    opacityRow = new PanelEditor(this);
    opacityRow->addSlider("layerOpacity", tr("Opacity"),
                          tr("How much of the picture below the layer hides."), 0, 100);
    opacityRow->fitHeight(0);
    connect(opacityRow, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &v) { emit opacityEdited(v.toInt()); });

    eraserRows = new PanelEditor(this);
    eraserRows->addSlider("eraserSize", tr("Size"),
                          tr("Eraser diameter, as a percentage of the photo's long edge. "
                             "The mouse wheel and [ ] on the photo change it too."),
                          1, 1000, 10);
    eraserRows->addSlider("eraserFeather", tr("Feather"),
                          tr("How soft the eraser's edge is. Shift with the wheel or [ ] "
                             "on the photo changes it too."), 0, 100);
    eraserRows->addSlider("eraserFlow", tr("Flow"),
                          tr("How much one stroke takes away."), 1, 100);
    eraserRows->fitHeight(0);
    connect(eraserRows, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &) {
        emit brushEdited(eraserRows->sliderInt("eraserSize") / 10.0,
                         eraserRows->sliderInt("eraserFeather"),
                         eraserRows->sliderInt("eraserFlow"));
    });
    QVBoxLayout *rows = new QVBoxLayout;
    rows->setContentsMargins(0, 0, 10, 0);
    rows->setSpacing(4);
    rows->addWidget(opacityRow);
    rows->addWidget(eraserRows);
    outer->addLayout(rows);
    eraserRows->hide();

    /* ---- A baked layer says what it is, and any layer what is wrong ---- */
    bakedLbl = new QLabel(this);
    bakedLbl->setStyleSheet(G::labelCss(G::textColor, qMax(7, G::strFontSize.toInt() - 1)));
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

QDoubleSpinBox *LayerPanel::makeField(Field field, double min, double max, int decimals,
                                      const QString &suffix, const QString &tip)
{
    QDoubleSpinBox *s = new QDoubleSpinBox(this);
    s->setRange(min, max);
    s->setDecimals(decimals);
    s->setSuffix(suffix);
    s->setToolTip(tip);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setKeyboardTracking(false);          // a number is used once it is whole
    s->setMinimumWidth(s->fontMetrics().horizontalAdvance("-10000 px") + 16);
    connect(s, &QDoubleSpinBox::valueChanged, this, [this, field](double v) {
        if (!populating) emit fieldEdited(field, v);
    });
    fields[field] = s;
    return s;
}

void LayerPanel::setState(const State &st)
{
    populating = true;
    /* A name being typed is not overwritten by a render that lands meanwhile. */
    if (!sourceEdit->hasFocus() || !sourceEdit->isModified()) {
        sourceEdit->setText(st.source);
        sourceEdit->setCursorPosition(0);
    }
    fields[X]->setValue(st.x);
    fields[Y]->setValue(st.y);
    fields[Scale]->setValue(st.scale);
    fields[Rotation]->setValue(st.rotation);
    opacityRow->setSliderReal("layerOpacity", st.opacity);

    tool = st.tool;
    moveBtn->setChecked(tool == LayerTool::Move);
    eraserBtn->setChecked(tool == LayerTool::Erase);
    const bool drawn = st.shown && st.problem.isEmpty();
    const QString why = !st.problem.isEmpty()
        ? tr("Not available: this layer's pixels cannot be read.")
        : tr("The layer is hidden. Click its eye to show it first.");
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
    bakeBtn->setEnabled(st.strokes > 0 && !st.baking && st.problem.isEmpty());
    bakeBtn->setText(st.baking ? tr("Baking...") : tr("Bake"));
    bakeBtn->setToolTip(st.baking ? tr("Turning the eraser strokes into a bitmap.")
        : st.strokes > 0
            ? tr("Turn the %n eraser stroke(s) into a bitmap, which renders faster. The "
                 "picture does not change and you can still bring pixels back. Winnow does "
                 "this by itself when the strokes get slow.", nullptr, st.strokes)
            : tr("Nothing to bake: there are no new eraser strokes on this layer."));

    eraserRows->setVisible(tool == LayerTool::Erase);
    bakedLbl->setText(st.baked);
    bakedLbl->setVisible(!st.baked.isEmpty());
    problemLbl->setText(st.problem);
    problemLbl->setVisible(!st.problem.isEmpty());
    populating = false;
}

void LayerPanel::setBrush(double size, double feather, double flow)
{
    eraserRows->setSliderReal("eraserSize", size);
    eraserRows->setSliderReal("eraserFeather", feather);
    eraserRows->setSliderReal("eraserFlow", flow);
}

void LayerPanel::setCaptionWidth(int w)
{
    opacityRow->setCaptionWidth(w);
    eraserRows->setCaptionWidth(w);
}

void LayerPanel::paintEvent(QPaintEvent *)
{
    /* The background every Develop panel's contents sit on (MaskPanel's). */
    QPainter p(this);
    p.fillRect(rect(), G::panelContentBg);
}
