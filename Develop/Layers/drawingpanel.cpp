#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/colorswatch.h"
#include "Develop/Layers/layerpanel.h"          // buttonCss
#include "Develop/Layers/panelparts.h"
#include "Develop/Layers/textbox.h"
#include "Develop/Properties/paneleditor.h"
#include "Main/global.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QVBoxLayout>

using PanelParts::Caption;

namespace {

/* The dock keeps its width whatever a font is called; the list opens wide enough. */
void FitCombo(QComboBox *combo)
{
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(12);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

} // namespace

DrawingPanel::DrawingPanel(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("DrawingPanel::DrawingPanel");
    setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 2, 0, 0);
    outer->setSpacing(8);
    const int inset = G::headerLeftInset + G::subHeaderIndent;

    grid = new QGridLayout;
    grid->setContentsMargins(inset, 0, 10, 0);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(1, 1);
    outer->addLayout(grid);

    /* ---- The words ---- */
    box = new TextBox(this);
    box->setStyleSheet("QPlainTextEdit { border: 1px solid gray; border-radius: 3px;"
                       " padding: 3px; }"
                       "QPlainTextEdit:focus { border-color: " + G::appleBlue.name() + "; }"
                       "QPlainTextEdit:read-only { color: " + G::disabledColor.name() + "; }");
    box->setFixedHeight(box->fontMetrics().lineSpacing() * 4 + 18);
    box->setMinimumWidth(80);
    box->setPlaceholderText(tr("Click the photo, then type"));
    QLabel *words = Caption(tr("Text"), this);
    words->setContentsMargins(0, 5, 0, 0);
    grid->addWidget(words, 0, 0, Qt::AlignTop);
    grid->addWidget(box, 0, 1);

    /* ---- The font (its list: makeFontList) ---- */
    grid->addWidget(Caption(tr("Font"), this), 1, 0);
    styleCombo = new QComboBox(this);
    FitCombo(styleCombo);
    styleCombo->setPlaceholderText(PanelParts::Mixed());
    connect(styleCombo, &QComboBox::textActivated, this, [this](const QString &style) {
        if (!populating) emit styleEdited(Style, style);
        backToWords();
    });
    grid->addWidget(Caption(tr("Style"), this), 2, 0);
    grid->addWidget(styleCombo, 2, 1);

    auto row = [this](int r) {
        QHBoxLayout *l = new QHBoxLayout;
        l->setSpacing(10);
        grid->addLayout(l, r, 1);
        return l;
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

    /* ---- Size and color ---- */
    grid->addWidget(Caption(tr("Size"), this), 3, 0);
    QHBoxLayout *l = row(3);
    sizeField = makeField(Size, 1, 99999, 0);
    colorBtn = swatch(Color, tr("Text Color"));
    l->addWidget(sizeField, 1);
    l->addWidget(Caption(tr("Color"), this));
    l->addWidget(colorBtn);

    /* ---- Which side the lines are even on ---- */
    grid->addWidget(Caption(tr("Align"), this), 4, 0);
    l = row(4);
    l->setSpacing(6);
    const QString names[3] = {tr("Left"), tr("Center"), tr("Right")};
    for (int i = 0; i < 3; ++i) {
        QPushButton *b = alignBtns[i] = new QPushButton(names[i], this);
        b->setStyleSheet(LayerPanel::buttonCss());
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        /* clicked, not toggled: the checked state follows the layer through setState. */
        connect(b, &QPushButton::clicked, this, [this, i] {
            for (int k = 0; k < 3; ++k) alignBtns[k]->setChecked(k == i);
            emit styleEdited(AlignTo, i);
        });
        l->addWidget(b);
    }
    alignMixed = Caption(PanelParts::Mixed(), this);
    l->addWidget(alignMixed);
    l->addStretch(1);

    /* ---- The outline ---- */
    grid->addWidget(Caption(tr("Outline"), this), 5, 0);
    l = row(5);
    outlineOn = new QCheckBox(this);
    outlineOn->setStyleSheet("QCheckBox { background: transparent; }");
    outlineOn->setFocusPolicy(Qt::NoFocus);
    connect(outlineOn, &QCheckBox::clicked, this, [this](bool on) {
        emit styleEdited(Outlined, on);
    });
    outlineBtn = swatch(OutlineColor, tr("Outline Color"));
    widthLbl = Caption(tr("Width"), this);
    widthField = makeField(Width, 0.1, 9999, 1);
    l->addWidget(outlineOn);
    l->addWidget(outlineBtn);
    l->addWidget(widthLbl);
    l->addWidget(widthField, 1);

    /* ---- Room between lines and letters. Sliders are drawn by the tree's delegate. ---- */
    spaceRows = new PanelEditor(this);
    spaceRows->addSlider("textLines", tr("Lines"),
                         tr("From one line of text to the next, as a percentage of the "
                            "size."), 50, 300);
    spaceRows->addSlider("textLetters", tr("Letters"),
                         tr("Room added between the letters, as a percentage of the size."),
                         -20, 100);
    spaceRows->fitHeight(0);
    connect(spaceRows, &PanelEditor::settingChanged, this,
            [this](const QString &key, const QVariant &v) {
        emit styleEdited(key == QLatin1String("textLines") ? Lines : Spacing, v.toDouble());
    });
    QVBoxLayout *space = new QVBoxLayout;
    space->setContentsMargins(0, 0, 10, 0);
    space->addWidget(spaceRows);
    outer->addLayout(space);

    auto note = [&](const QColor &color) {
        QLabel *n = new QLabel(this);
        n->setStyleSheet(G::labelCss(color, qMax(7, G::strFontSize.toInt() - 1)));
        n->setWordWrap(true);
        n->setContentsMargins(inset, 0, 10, 0);
        outer->addWidget(n);
        n->hide();
        return n;
    };
    lockedLbl = note(G::textColor);
    noteLbl = note(QColor(255, 160, 70));
}

PanelParts::NumberBox *DrawingPanel::makeField(Field field, double min, double max,
                                               int decimals)
{
    PanelParts::NumberBox *s = PanelParts::Number(this, min, max, decimals, tr(" px"),
                                                  QString(), "9999.9 px");
    connect(s, &QDoubleSpinBox::valueChanged, this, [this, s, field](double v) {
        if (!populating && !s->isMixed()) emit styleEdited(field, v);
    });
    return s;
}

void DrawingPanel::makeFontList()
{
    if (fontCombo) return;
    if (G::isLogger) G::log("DrawingPanel::makeFontList");
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    fontCombo = new QFontComboBox(this);
    fontCombo->setFontFilters(QFontComboBox::ScalableFonts);    // the others have no outlines
    FitCombo(fontCombo);
    /* Typing narrows the list, wherever in the name it is: "gothic" finds Yu Gothic. */
    if (QCompleter *c = fontCombo->completer()) {
        c->setCompletionMode(QCompleter::PopupCompletion);
        c->setFilterMode(Qt::MatchContains);
    }
    fontCombo->setInsertPolicy(QComboBox::NoInsert);
    fontCombo->lineEdit()->setPlaceholderText(PanelParts::Mixed());
    /* activated and editingFinished, not currentFontChanged: that one also reports every
       half-typed name. */
    connect(fontCombo, &QComboBox::activated, this, [this] { pickFont(); backToWords(); });
    connect(fontCombo->lineEdit(), &QLineEdit::editingFinished, this,
            &DrawingPanel::pickFont);
    grid->addWidget(fontCombo, 1, 1);
    setTabOrder(box, fontCombo);
    setTabOrder(fontCombo, styleCombo);
    QGuiApplication::restoreOverrideCursor();
}

void DrawingPanel::pickFont()
{
    if (populating || !fontCombo) return;
    const int at = fontCombo->findText(fontCombo->currentText(), Qt::MatchFixedString);
    populating = true;
    if (at < 0) fontCombo->setEditText(family);     // no font: the one in use again
    else fontCombo->setCurrentIndex(at);            // its name as the font has it
    populating = false;
    if (at < 0 || fontCombo->itemText(at) == family) return;
    family = fontCombo->itemText(at);
    emit styleEdited(Font, family);
}

void DrawingPanel::backToWords()
{
    if (typing && !box->isReadOnly()) box->type();
}

void DrawingPanel::setState(const State &st)
{
    populating = true;
    makeFontList();
    const bool locked = !st.locked.isEmpty(), boxLocked = !st.wordsLocked.isEmpty();
    auto mixed = [&st](Field f) { return st.mixed.contains(f); };
    box->setReadOnly(boxLocked);
    box->setToolTip(boxLocked ? st.wordsLocked
        : st.count > 1 ? tr("The first of the %1 texts on this layer. Click here to change "
                            "it, or click another on the photo with the Text tool.")
                             .arg(st.count)
                       : tr("The words. Click the photo and type, or type here. Return "
                            "starts a new line, Esc finishes."));
    box->setWords(st.text);
    /* No font at all while they have different ones: the list then says "Mixed". */
    const QString font = mixed(Font) ? QString() : st.font;
    family = font;
    if (fontCombo->currentText() != font && !fontCombo->lineEdit()->isModified()) {
        const int at = font.isEmpty() ? -1 : fontCombo->findText(font, Qt::MatchFixedString);
        fontCombo->setCurrentIndex(at);
        if (at < 0) fontCombo->setEditText(font);           // not on this computer
    }
    fontCombo->setToolTip(mixed(Font)
        ? tr("The texts have different fonts. Type or choose one for all.")
        : tr("The font. Type part of its name to find it."));
    const QString style = mixed(Style) || mixed(Font) ? QString() : st.style;
    if (stylesOf != font || (!style.isEmpty() && styleCombo->findText(style) < 0)) {
        stylesOf = font;
        styleCombo->clear();
        if (!font.isEmpty()) styleCombo->addItems(QFontDatabase::styles(font));
        if (!style.isEmpty() && styleCombo->findText(style) < 0) styleCombo->addItem(style);
        styleCombo->view()->setMinimumWidth(styleCombo->view()->sizeHintForColumn(0) +
            styleCombo->view()->verticalScrollBar()->sizeHint().width() + 8);
    }
    styleCombo->setCurrentIndex(style.isEmpty() ? -1 : styleCombo->findText(style));
    sizeField->setNumber(st.size, mixed(Size));
    colorBtn->setColor(st.color, mixed(Color));
    for (int i = 0; i < 3; ++i)
        alignBtns[i]->setChecked(!mixed(AlignTo) && i == st.align);
    alignMixed->setVisible(mixed(AlignTo));
    PanelParts::SetTick(outlineOn, st.outlined, mixed(Outlined));
    outlineBtn->setColor(st.outline, mixed(OutlineColor));
    widthField->setNumber(st.width, mixed(Width));
    spaceRows->setSliderReal("textLines", st.lines);
    spaceRows->setMixed("textLines", mixed(Lines));
    spaceRows->setSliderReal("textLetters", st.spacing);
    spaceRows->setMixed("textLetters", mixed(Spacing));

    /* Without the font the letters can be colored and moved, not set again. */
    auto lock = [&](QWidget *w, const QString &tip) {
        w->setEnabled(!locked);
        w->setToolTip(locked ? st.locked : tip);
    };
    lock(styleCombo, mixed(Style) ? tr("The texts have different styles. Choose one for all.")
                                  : tr("The font's own styles: how bold, how wide, italic."));
    if (mixed(Font)) {
        styleCombo->setEnabled(false);
        styleCombo->setToolTip(tr("The texts have different fonts, and each font has styles "
                                  "of its own. Choose one font for all first."));
    }
    const QString sides[3] = {tr("The lines start under each other."),
                              tr("Each line is centered over the next."),
                              tr("The lines end under each other.")};
    for (int i = 0; i < 3; ++i) lock(alignBtns[i], sides[i]);
    for (const char *key : {"textLines", "textLetters"})
        spaceRows->setRowEnabled(key, !locked);
    const QString several = tr("They have different colors. Click to choose one for all.");
    const QString widths = tr("They have different sizes. Type one for all, in photo "
                              "pixels.");
    sizeField->setToolTip(mixed(Size) ? widths
                                      : tr("Height of the letters, in photo pixels."));
    colorBtn->setToolTip(mixed(Color) ? several
                                      : tr("The color of the letters. Click to choose "
                                           "another."));
    const bool outlined = st.outlined || mixed(Outlined);
    const QString off = tr("Tick Outline first.");
    outlineOn->setToolTip(mixed(Outlined)
        ? tr("Some of the texts have an outline. Click to give them all one.")
        : tr("A line round every letter, outside it. It keeps text readable over a busy "
             "photo."));
    outlineBtn->setEnabled(outlined);
    outlineBtn->setToolTip(!outlined ? off : mixed(OutlineColor) ? several
                                     : tr("The color of the outline. Click to choose "
                                          "another."));
    widthLbl->setEnabled(outlined);
    widthField->setEnabled(outlined);
    widthField->setToolTip(!outlined ? off : mixed(Width) ? widths
                                     : tr("How wide the outline is, in photo pixels."));
    lockedLbl->setText(st.locked);
    lockedLbl->setVisible(locked);
    noteLbl->setText(st.note);
    noteLbl->setVisible(!st.note.isEmpty());
    populating = false;
}

void DrawingPanel::setCaptionWidth(int w)
{
    spaceRows->setCaptionWidth(w);
}
