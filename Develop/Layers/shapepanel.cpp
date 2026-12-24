#include "Develop/Layers/shapepanel.h"
#include "Develop/Layers/colorswatch.h"
#include "Develop/Layers/layerpanel.h"          // buttonCss
#include "Develop/Layers/panelparts.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/Properties/paneleditor.h"
#include "Main/global.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

using PanelParts::Caption;

ShapePanel::ShapePanel(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("ShapePanel::ShapePanel");
    setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 2, 0, 0);
    outer->setSpacing(8);
    QGridLayout *grid = new QGridLayout;
    grid->setContentsMargins(G::headerLeftInset + G::subHeaderIndent, 0, 10, 0);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(1, 1);
    outer->addLayout(grid);

    auto row = [grid](int r) {
        QHBoxLayout *l = new QHBoxLayout;
        l->setSpacing(10);
        grid->addLayout(l, r, 1);
        return l;
    };
    auto button = [this](const QString &text) {
        QPushButton *b = new QPushButton(text, this);
        b->setStyleSheet(LayerPanel::buttonCss());
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);         // Return and Esc stay the tool's
        return b;
    };
    auto tick = [this](Field field) {
        QCheckBox *b = new QCheckBox(this);
        b->setStyleSheet("QCheckBox { background: transparent; }");
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QCheckBox::clicked, this, [this, field](bool on) {
            emit styleEdited(field, on);
        });
        return b;
    };
    auto swatch = [this](Field field, const QString &title) {
        ColorSwatch *b = new ColorSwatch(QSize(52, 22), this);
        connect(b, &QAbstractButton::clicked, this, [b, title] { b->edit(title); });
        connect(b, &ColorSwatch::edited, this, [this, field](const QColor &c) {
            emit styleEdited(field, c);
        });
        return b;
    };

    /* ---- What it is ---- */
    typeCombo = new QComboBox(this);
    for (int t = 0; t < ShapeEdit::TypeCount; ++t) typeCombo->addItem(ShapeEdit::nameOf(t));
    typeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    typeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    typeCombo->setToolTip(tr("What the shape is. A selected one is turned into another."));
    connect(typeCombo, &QComboBox::activated, this, [this](int t) {
        if (!populating) emit styleEdited(Type, t);
    });
    editBtn = button(tr("Edit"));
    editBtn->setToolTip(tr("Show the shape's handles on the photo, to move, size and turn "
                           "it, and to curve a line or an arrow. Drag beside it to draw "
                           "another.  (%1)")
                            .arg(QKeySequence("Shift+U").toString(
                                QKeySequence::NativeText)));
    connect(editBtn, &QPushButton::clicked, this, &ShapePanel::editToggled);
    grid->addWidget(Caption(tr("Shape"), this), 0, 0);
    QHBoxLayout *l = row(0);
    l->addWidget(typeCombo, 1);
    l->addWidget(editBtn);

    /* ---- Its inside ---- */
    fillLbl = Caption(tr("Fill"), this);
    grid->addWidget(fillLbl, 1, 0);
    l = row(1);
    fillOn = tick(Filled);
    fillBtn = swatch(Fill, tr("Fill Color"));
    l->addWidget(fillOn);
    l->addWidget(fillBtn);
    l->addStretch(1);

    /* ---- Its outline, or the line it is ---- */
    outlineLbl = Caption(tr("Outline"), this);
    grid->addWidget(outlineLbl, 2, 0);
    l = row(2);
    outlineOn = tick(Outlined);
    outlineBtn = swatch(Outline, tr("Line Color"));
    widthLbl = Caption(tr("Width"), this);
    widthField = PanelParts::Number(this, 0.1, 9999, 1, tr(" px"), QString(), "9999.9 px");
    connect(widthField, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!populating) emit styleEdited(Width, v);
    });
    l->addWidget(outlineOn);
    l->addWidget(outlineBtn);
    l->addWidget(widthLbl);
    l->addWidget(widthField, 1);

    /* ---- An arrow's heads ---- */
    headsLbl = Caption(tr("Heads"), this);
    grid->addWidget(headsLbl, 3, 0);
    l = row(3);
    l->setSpacing(6);
    const QString ends[2] = {tr("One end"), tr("Both ends")};
    for (int i = 0; i < 2; ++i) {
        QPushButton *b = headBtns[i] = button(ends[i]);
        /* clicked, not toggled: the checked state follows the layer through setState. */
        connect(b, &QPushButton::clicked, this, [this, i] {
            for (int k = 0; k < 2; ++k) headBtns[k]->setChecked(k == i);
            emit styleEdited(Heads, i + 1);
        });
        l->addWidget(b);
    }
    headBtns[0]->setToolTip(tr("It points to where the drag ended."));
    headBtns[1]->setToolTip(tr("It points both ways."));
    l->addStretch(1);

    /* ---- How round a rectangle's corners are. Drawn by the tree's delegate. ---- */
    cornerRow = new PanelEditor(this);
    cornerRow->addSlider("shapeCorner", tr("Corners"),
                         tr("How round the corners are. 100 is as round as they can be: a "
                            "square is then a circle."), 0, 100);
    cornerRow->fitHeight(0);
    connect(cornerRow, &PanelEditor::settingChanged, this,
            [this](const QString &, const QVariant &v) {
        emit styleEdited(Corner, v.toDouble());
    });
    QVBoxLayout *corners = new QVBoxLayout;
    corners->setContentsMargins(0, 0, 10, 0);
    corners->addWidget(cornerRow);
    outer->addLayout(corners);
}

void ShapePanel::setState(const State &st, bool editing)
{
    populating = true;
    const bool line = st.type == ShapeEdit::Line || st.type == ShapeEdit::Arrow;
    const bool arrow = st.type == ShapeEdit::Arrow;
    typeCombo->setCurrentIndex(st.type);
    editBtn->setChecked(editing);

    fillLbl->setVisible(!line);
    fillOn->setVisible(!line);
    fillBtn->setVisible(!line);
    fillOn->setChecked(st.filled);
    fillBtn->setColor(st.fill);
    fillBtn->setEnabled(st.filled);
    outlineLbl->setText(line ? tr("Color") : tr("Outline"));
    outlineOn->setVisible(!line);
    outlineOn->setChecked(st.outlined);
    outlineBtn->setColor(st.outline);
    const bool outlined = line || st.outlined;
    outlineBtn->setEnabled(outlined);
    widthLbl->setEnabled(outlined);
    widthField->setEnabled(outlined);
    widthField->setValue(st.width);

    /* With neither it could not be seen, so the last one stays on. */
    const QString last = tr("A shape needs a fill or an outline. Turn the other on first.");
    fillOn->setEnabled(!st.filled || st.outlined);
    fillOn->setToolTip(fillOn->isEnabled() ? tr("Fill the shape with a color.") : last);
    outlineOn->setEnabled(!st.outlined || st.filled);
    outlineOn->setToolTip(outlineOn->isEnabled() ? tr("Draw a line round the shape.")
                                                 : last);
    fillBtn->setToolTip(st.filled ? tr("The color inside. Click to choose another.")
                                  : tr("Tick Fill first."));
    const QString off = tr("Tick Outline first.");
    outlineBtn->setToolTip(!outlined ? off
                           : line ? tr("The line's color. Click to choose another.")
                                  : tr("The color of the outline. Click to choose "
                                       "another."));
    widthField->setToolTip(!outlined ? off
                           : arrow ? tr("How wide the line is, in photo pixels. The "
                                        "arrowhead follows it.")
                           : line ? tr("How wide the line is, in photo pixels.")
                                  : tr("How wide the outline is, in photo pixels. Half of "
                                       "it is outside the shape's edge."));

    headsLbl->setVisible(arrow);
    for (int i = 0; i < 2; ++i) {
        headBtns[i]->setVisible(arrow);
        headBtns[i]->setChecked(st.heads == i + 1);
    }
    cornerRow->setVisible(st.type == ShapeEdit::Rectangle);
    cornerRow->setSliderReal("shapeCorner", st.corner);
    populating = false;
}

void ShapePanel::setCaptionWidth(int w)
{
    cornerRow->setCaptionWidth(w);
}
