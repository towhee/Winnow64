#include "Develop/Layers/layerpanel.h"
#include "Develop/Layers/layertool.h"           // LayerTool::Mode
#include "Develop/Properties/paneleditor.h"
#include "Main/dockwidget.h"                    // BarBtn
#include "Main/global.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif
#include <QAbstractButton>
#include <QColorDialog>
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

/* A color to click. */
class ColorSwatch : public QAbstractButton
{
public:
    ColorSwatch(QSize size, QWidget *parent) : QAbstractButton(parent)
    {
        setFixedSize(size);
        setFocusPolicy(Qt::NoFocus);            // Return and Esc stay the tool's
        setAttribute(Qt::WA_Hover);
    }
    void setColor(const QColor &c) { color = c; update(); }
    QColor color;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(underMouse() ? G::appleBlue : QColor(128, 128, 128), 1.0));
        p.setBrush(color);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    }
};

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
    const QString btnCss = buttonCss();
    QHBoxLayout *tools = new QHBoxLayout;
    tools->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0,
                              G::headerBtnRightInset, 0);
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
    tools->addWidget(moveBtn);
    tools->addWidget(eraserBtn);
    tools->addWidget(paintBtn);
    tools->addWidget(blurBtn);
    tools->addStretch(1);
    toolsHelp = help();                 // shown until setState: counts in the dock's width
    tools->addWidget(toolsHelp);
    outer->addLayout(tools);

    const QString noteCss = G::labelCss(G::textColor, qMax(7, G::strFontSize.toInt() - 1));
    newLayerLbl = new QLabel(this);
    newLayerLbl->setStyleSheet(noteCss);
    newLayerLbl->setWordWrap(true);
    newLayerLbl->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0, 10, 0);
    outer->addWidget(newLayerLbl);
    newLayerLbl->hide();

    /* ---- The paint ---- */
    paintRows = new QWidget(this);
    paintRows->setAttribute(Qt::WA_TranslucentBackground);
    QGridLayout *pg = new QGridLayout(paintRows);
    pg->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 2, 10, 0);
    pg->setHorizontalSpacing(10);
    pg->setVerticalSpacing(8);
    colorBtn = new ColorSwatch(QSize(52, 22), paintRows);
    colorBtn->setToolTip(tr("The color to paint with. Click to choose another, or hold "
                            "Opt/Alt and click the photo to take one from it."));
    connect(colorBtn, &QAbstractButton::clicked, this, &LayerPanel::chooseColor);
    pg->addWidget(Caption(tr("Color"), paintRows), 0, 0);
    pg->addWidget(colorBtn, 0, 1, Qt::AlignLeft);
    recentLbl = Caption(tr("Recent"), paintRows);
    pg->addWidget(recentLbl, 1, 0);
    QHBoxLayout *recent = new QHBoxLayout;
    recent->setSpacing(6);
    for (ColorSwatch *&b : recentBtns) {
        b = new ColorSwatch(QSize(18, 18), paintRows);
        connect(b, &QAbstractButton::clicked, this, [this, b] { emit colorEdited(b->color); });
        recent->addWidget(b);
        b->hide();
    }
    recent->addStretch(1);
    pg->addLayout(recent, 1, 1);
    QLabel *pickLbl = new QLabel(tr("Opt/Alt-click the photo to take a color from it."),
                                 paintRows);
    pickLbl->setStyleSheet(noteCss);
    pickLbl->setWordWrap(true);
    pg->addWidget(pickLbl, 2, 0, 1, 2);
    pg->setColumnStretch(1, 1);
    outer->addWidget(paintRows);
    paintRows->hide();

    /* ---- How soft Blur makes it ---- */
    blurRows = new PanelEditor(this);
    blurRows->addSlider("blurBrushAmount", tr("Amount"),
                        tr("How soft the brush makes the layer. The same scale as "
                           "Effects > Blur > Amount."), 1, 1000, 10);
    blurRows->fitHeight(0);
    connect(blurRows, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &) {
        emit blurEdited(blurRows->sliderInt("blurBrushAmount") / 10.0);
    });

    /* ---- The brush. Sliders are drawn by the tree's own delegate. ---- */
    brushRows = new PanelEditor(this);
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
    auto addRows = [outer](PanelEditor *rows) {
        QVBoxLayout *l = new QVBoxLayout;
        l->setContentsMargins(0, 0, 10, 0);
        l->addWidget(rows);
        outer->addLayout(l);
    };
    addRows(blurRows);
    addRows(brushRows);
    blurRows->hide();
    brushRows->hide();

    /* ---- Where it sits ---- */
    place = new QWidget(this);
    place->setAttribute(Qt::WA_TranslucentBackground);
    QGridLayout *g = new QGridLayout(place);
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
    outer->addWidget(place);

    opacityRow = new PanelEditor(this);
    opacityRow->addSlider("layerOpacity", tr("Opacity"),
                          tr("How much of the picture below the layer hides."), 0, 100);
    opacityRow->fitHeight(0);
    connect(opacityRow, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &v) { emit opacityEdited(v.toInt()); });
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
    paintBtn->setChecked(tool == LayerTool::Paint);
    blurBtn->setChecked(tool == LayerTool::Blur);
    sourceRow->setVisible(st.isLayer && !st.isPaint);
    toolsHelp->setVisible(!st.isLayer || st.isPaint);
    place->setVisible(st.isLayer);
    opacityRow->setVisible(st.isLayer);
    const bool drawn = st.isLayer && st.shown && st.problem.isEmpty();
    const QString why = !st.isLayer
        ? tr("This works on a pixel layer. Select one under Layers first.")
        : !st.problem.isEmpty()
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
    newLayerLbl->setText(tr("The first stroke makes a new layer above \"%1\".").arg(st.name));
    newLayerLbl->setVisible(tool == LayerTool::Paint && !st.paintsHere);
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
    recentLbl->setVisible(!recent.isEmpty());
    for (int i = 0; i < kRecentColors; ++i) {
        ColorSwatch *b = recentBtns[i];
        b->setVisible(i < recent.size());
        if (i >= recent.size()) continue;
        b->setColor(recent.at(i));
        b->setToolTip(tr("Painted with before: %1. Click to use it again.")
                          .arg(recent.at(i).name()));
    }
}

void LayerPanel::chooseColor()
{
/*
    The color follows the dialog while it is open, so the brush on the photo shows it;
    Cancel puts the one before back.
*/
    if (G::isLogger) G::log("LayerPanel::chooseColor");
    if (colorDlg) { colorDlg->raise(); colorDlg->activateWindow(); return; }
    const QColor was = colorBtn->color;
    colorDlg = new QColorDialog(was, window());
    colorDlg->setAttribute(Qt::WA_DeleteOnClose);
    colorDlg->setWindowTitle(tr("Paint Color"));
    connect(colorDlg, &QColorDialog::currentColorChanged, this, [this](const QColor &c) {
        if (c.isValid()) emit colorEdited(c);
    });
    connect(colorDlg, &QDialog::rejected, this, [this, was] { emit colorEdited(was); });
#ifdef Q_OS_WIN
    Win::setTitleBarColor(colorDlg->winId(), G::backgroundColor);
#endif
    colorDlg->open();
}

void LayerPanel::setCaptionWidth(int w)
{
    opacityRow->setCaptionWidth(w);
    brushRows->setCaptionWidth(w);
    blurRows->setCaptionWidth(w);
}

void LayerPanel::paintEvent(QPaintEvent *)
{
    /* The background every Develop panel's contents sit on (MaskPanel's). */
    QPainter p(this);
    p.fillRect(rect(), G::panelContentBg);
}
