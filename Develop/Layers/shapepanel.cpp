#include "Develop/Layers/shapepanel.h"
#include "Develop/Layers/colorswatch.h"
#include "Develop/Layers/layerpanel.h"          // buttonCss
#include "Develop/Layers/panelparts.h"
#include "Develop/Layers/shapeedit.h"
#include "Develop/Properties/paneleditor.h"
#include "Main/global.h"
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QVBoxLayout>

ShapePanel::ShapePanel(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("ShapePanel::ShapePanel");
    setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 2, 10, 0);
    outer->setSpacing(0);

    auto tick = [this](Field field) {
        QCheckBox *b = new QCheckBox(this);
        b->setStyleSheet("QCheckBox { background: transparent; }");
        b->setFocusPolicy(Qt::NoFocus);         // Return and Esc stay the tool's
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
        connect(b, &ColorSwatch::canceled, this, [this, field] {
            emit styleEdited(field, QVariant());
        });
        return b;
    };

    rows = PanelParts::Rows(this);

    /* ---- What it is ---- */
    typeCombo = new QComboBox(this);
    for (int t = 0; t < ShapeEdit::TypeCount; ++t) typeCombo->addItem(ShapeEdit::nameOf(t));
    typeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    typeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    typeCombo->setPlaceholderText(PanelParts::Mixed());
    connect(typeCombo, &QComboBox::activated, this, [this](int t) {
        if (!populating) emit styleEdited(Type, t);
    });
    editBtn = new QPushButton(tr("Edit"), this);
    editBtn->setStyleSheet(LayerPanel::buttonCss());
    editBtn->setCheckable(true);
    editBtn->setFocusPolicy(Qt::NoFocus);
    editBtn->setToolTip(tr("Show the shape's handles on the photo, to move, size and turn "
                           "it, and to curve a line or an arrow. Drag beside it to draw "
                           "another.  (%1)")
                            .arg(QKeySequence("Shift+U").toString(
                                QKeySequence::NativeText)));
    connect(editBtn, &QPushButton::clicked, this, &ShapePanel::editToggled);
    rows->addRow("shapeType", tr("Shape"), QString(), {typeCombo, editBtn});

    /* ---- Its colors, and how much of them covers the photo ---- */
    fillOn = tick(Filled);
    fillBtn = swatch(Fill, tr("Fill Color"));
    rows->addRow("shapeFill", tr("Fill"), QString(), {fillOn, fillBtn});
    outlineOn = tick(Outlined);
    outlineBtn = swatch(Outline, tr("Line Color"));
    rows->addRow("shapeOutline", tr("Outline"), QString(), {outlineOn, outlineBtn});
    PanelParts::AddOpacity(rows, tr("How solid the shape and its shadow are. It is the "
                                    "layer's, so it is for every shape on the layer."));
    rows->addLength("shapeWidth", tr("Line width"), QString(), 0.1, 9999, true);

    /* ---- An arrow's heads ---- */
    heads = new PanelParts::Radios({tr("One end"), tr("Both ends")}, [this](int i) {
        emit styleEdited(Heads, i + 1);
    });
    rows->addRow("shapeHeads", tr("Heads"), QString(), {heads});

    /* ---- How round a rectangle's corners are ---- */
    rows->addSlider("shapeCorner", tr("Corners"),
                    tr("How round the corners are. 100 is as round as they can be: a "
                       "square is then a circle."), 0, 100);
    rows->fitHeight(0);
    connect(rows, &PanelEditor::settingChanged, this,
            [this](const QString &key, const QVariant &v) {
        if (key == QLatin1String("layerOpacity")) emit opacityEdited(v.toInt());
        else emit styleEdited(key == QLatin1String("shapeWidth") ? Width : Corner,
                              v.toDouble());
    });
    outer->addWidget(rows);
}

void ShapePanel::setState(const State &st, bool editing)
{
    populating = true;
    const int types = st.types ? st.types : 1 << st.type;
    const bool rects = types & 1 << ShapeEdit::Rectangle;
    const bool boxes = rects || types & 1 << ShapeEdit::Ellipse;
    const bool arrows = types & 1 << ShapeEdit::Arrow;
    const bool lines = arrows || types & 1 << ShapeEdit::Line;
    auto mixed = [&st](Field f) { return st.mixed.contains(f); };
    typeCombo->setCurrentIndex(mixed(Type) ? -1 : st.type);
    typeCombo->setToolTip(mixed(Type)
        ? tr("There are several kinds of shape on this layer. Choose one to turn them all "
             "into that.")
        : tr("What the shape is. A selected one is turned into another."));
    editBtn->setChecked(editing);

    rows->setRowShown("shapeFill", boxes);
    const bool filled = st.filled || mixed(Filled);
    PanelParts::SetTick(fillOn, st.filled, mixed(Filled));
    fillBtn->setColor(st.fill, mixed(Fill));
    fillBtn->setEnabled(filled);
    rows->setCaption("shapeOutline", boxes ? tr("Outline") : tr("Color"));
    outlineOn->setVisible(boxes);
    PanelParts::SetTick(outlineOn, st.outlined, mixed(Outlined));
    outlineBtn->setColor(st.outline, mixed(Outline));
    const bool outlined = lines || st.outlined || mixed(Outlined);
    outlineBtn->setEnabled(outlined);
    rows->setRowEnabled("shapeWidth", outlined);
    rows->setSliderReal("shapeWidth", st.width);
    rows->setMixed("shapeWidth", mixed(Width));

    /* With neither it could not be seen, so the last one stays on. A dash is turned on
       first, which is always possible. */
    const QString last = tr("A shape needs a fill or an outline. Turn the other on first.");
    fillOn->setEnabled(!st.fillStays || !st.filled || mixed(Filled));
    fillOn->setToolTip(!fillOn->isEnabled() ? last
                       : mixed(Filled) ? tr("Some of the shapes are filled. Click to fill "
                                            "them all.")
                                       : tr("Fill the shape with a color."));
    outlineOn->setEnabled(!st.outlineStays || !st.outlined || mixed(Outlined));
    outlineOn->setToolTip(!outlineOn->isEnabled() ? last
                          : mixed(Outlined) ? tr("Some of the shapes have an outline. "
                                                 "Click to give them all one.")
                                            : tr("Draw a line round the shape."));
    const QString several = tr("They have different colors. Click to choose one for all.");
    fillBtn->setToolTip(!filled ? tr("Tick Fill first.") : mixed(Fill) ? several
                                : tr("The color inside. Click to choose another."));
    const QString off = tr("Tick Outline first.");
    outlineBtn->setToolTip(!outlined ? off : mixed(Outline) ? several
                           : !boxes ? tr("The line's color. Click to choose another.")
                                    : tr("The color of the outline. Click to choose "
                                         "another."));
    rows->setRowToolTip("shapeWidth", !outlined ? off
        : mixed(Width) ? tr("The lines have different widths. Type or drag to one for all, "
                            "in photo pixels.")
        : boxes ? tr("How wide the outline is, in photo pixels. Half of it is outside the "
                     "shape's edge.")
        : arrows ? tr("How wide the line is, in photo pixels. The arrowhead follows it.")
                 : tr("How wide the line is, in photo pixels."));

    rows->setRowShown("shapeHeads", arrows);
    heads->setCurrent(st.heads - 1, mixed(Heads));
    const QString ends = tr("Some of the arrows have one head and some have two. Click to "
                            "make them all like this.");
    heads->button(0)->setToolTip(mixed(Heads) ? ends
                                 : tr("It points to where the drag ended."));
    heads->button(1)->setToolTip(mixed(Heads) ? ends : tr("It points both ways."));
    rows->setRowShown("shapeCorner", rects);
    rows->setSliderReal("shapeCorner", st.corner);
    rows->setMixed("shapeCorner", mixed(Corner));
    populating = false;
}

void ShapePanel::setOpacity(int percent, bool shown)
{
    rows->setSliderReal("layerOpacity", percent);
    rows->setRowShown("layerOpacity", shown);
}

void ShapePanel::setLongEdge(double px)
{
    if (px > 0.0) PanelParts::SetLineRamp(rows, "shapeWidth", px);
}

void ShapePanel::setCaptionWidth(int w)
{
    rows->setCaptionWidth(w);
}
