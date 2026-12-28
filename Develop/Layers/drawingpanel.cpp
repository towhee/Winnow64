#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/colorswatch.h"
#include "Develop/Layers/panelparts.h"
#include "Develop/Layers/textbox.h"
#include "Develop/Properties/paneleditor.h"
#include "Main/global.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QIcon>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSettings>
#include <QVBoxLayout>
#include <functional>

using PanelParts::Caption;

namespace {

/* The dock keeps its width whatever a font is called; the list opens wide enough. */
void FitCombo(QComboBox *combo)
{
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(12);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

const QString kBoxOpenKey = QStringLiteral("Develop/SectionExpanded/TextBox");
constexpr int kArrow = 9;

/* A caption that is clicked. */
class ClickRow : public QWidget
{
public:
    ClickRow(QWidget *parent, std::function<void()> clicked)
        : QWidget(parent), clicked(std::move(clicked))
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override { event->accept(); }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton &&
            rect().contains(event->position().toPoint()))
            clicked();
    }

private:
    std::function<void()> clicked;
};

} // namespace

DrawingPanel::DrawingPanel(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("DrawingPanel::DrawingPanel");
    setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 2, 0, 0);
    outer->setSpacing(8);

    /* ---- The words. The box ends where the rows' values do. ---- */
    boxHold = new QWidget(this);
    boxHold->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *hold = new QVBoxLayout(boxHold);
    hold->setContentsMargins(0, 0, 0, 0);
    box = new TextBox(boxHold);
    hold->addWidget(box);
    box->setStyleSheet("QPlainTextEdit { border: 1px solid gray; border-radius: 3px;"
                       " padding: 1px 3px; }"
                       "QPlainTextEdit:focus { border-color: " + G::appleBlue.name() + "; }"
                       "QPlainTextEdit:read-only { color: " + G::disabledColor.name() + "; }");
    box->setMinimumWidth(80);
    box->setPlaceholderText(tr("Click the photo, then type"));
    /* Its arrow is left of where the captions start, so that they stay in line. */
    wordsHead = new ClickRow(this, [this] { setBoxOpen(!boxOpen); });
    wordsHead->setToolTip(tr("The words of the text. Click here to hide or show the box. "
                             "You can also edit on the photo, with the box hidden: click "
                             "a text to select it, then click it again to edit its words. "
                             "Drag it to move it. Esc finishes."));
    wordsArrow = new QLabel(wordsHead);
    wordsArrow->setStyleSheet("QLabel { background: transparent; }");
    wordsArrow->setFixedWidth(kArrow);
    wordsLbl = Caption(tr("Text"), wordsHead);
    QHBoxLayout *head = new QHBoxLayout(wordsHead);
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(G::decorationTitleGap);
    head->addWidget(wordsArrow);
    head->addWidget(wordsLbl);
    QHBoxLayout *l = new QHBoxLayout;
    const int gutter = PanelParts::Inset() - kArrow - G::decorationTitleGap;
    l->setContentsMargins(qMax(0, gutter), 0, 10 + G::propertyWidgetMarginRight, 0);
    l->setSpacing(0);
    l->addWidget(wordsHead, 0, Qt::AlignTop | Qt::AlignLeft);
    /* In the box's place, starting where its words do. */
    hiddenLbl = Caption(tr("Edit on the image"), this);
    hiddenLbl->setStyleSheet(G::labelCss(G::disabledColor));
    hiddenLbl->setIndent(6);
    hiddenLbl->setToolTip(wordsHead->toolTip());
    QVBoxLayout *value = new QVBoxLayout;
    value->setContentsMargins(0, 0, 0, 0);
    value->setSpacing(0);
    value->addWidget(boxHold);
    value->addWidget(hiddenLbl);
    l->addLayout(value, 1);
    outer->addLayout(l);
    boxOpen = !G::settings || G::settings->value(kBoxOpenKey, true).toBool();
    showBox();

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

    look = new QWidget(this);
    look->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *under = new QVBoxLayout(look);
    under->setContentsMargins(0, 0, 0, 0);
    under->setSpacing(8);
    outer->addWidget(look);
    rows = PanelParts::Rows(look);

    /* ---- The font (its list: makeFontList) ---- */
    styleCombo = new QComboBox(this);
    FitCombo(styleCombo);
    styleCombo->setPlaceholderText(PanelParts::Mixed());
    connect(styleCombo, &QComboBox::textActivated, this, [this](const QString &style) {
        if (!populating) emit styleEdited(Style, style);
        backToWords();
    });
    fontRow = new QWidget(this);
    fontRow->setAttribute(Qt::WA_TranslucentBackground);
    fontRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    styleCombo->ensurePolished();                   // the list of fonts is as high
    fontRow->setFixedHeight(styleCombo->sizeHint().height());
    QHBoxLayout *f = new QHBoxLayout(fontRow);
    f->setContentsMargins(0, 0, 0, 0);
    rows->addRow("textFont", tr("Font"), QString(), {fontRow});
    rows->addRow("textStyle", tr("Style"), QString(), {styleCombo});
    rows->addLength("textSize", tr("Size"), QString(), 1, 99999, false);

    /* ---- Its color, and how much of that covers the photo ---- */
    colorBtn = swatch(Color, tr("Text Color"));
    rows->addRow("textColor", tr("Color"), QString(), {colorBtn});
    PanelParts::AddOpacity(rows, tr("How solid the text and its shadow are. It is the "
                                    "layer's, so it is for every text on the layer."));

    /* ---- Which side the lines are even on ---- */
    align = new PanelParts::Radios({tr("Left"), tr("Center"), tr("Right")}, [this](int i) {
        emit styleEdited(AlignTo, i);
    });
    rows->addRow("textAlign", tr("Align"), QString(), {align});
    rows->fitHeight(0);

    /* ---- The outline ---- */
    moreRows = PanelParts::Rows(look);
    outlineOn = new QCheckBox(this);
    outlineOn->setStyleSheet("QCheckBox { background: transparent; }");
    outlineOn->setFocusPolicy(Qt::NoFocus);
    connect(outlineOn, &QCheckBox::clicked, this, [this](bool on) {
        emit styleEdited(Outlined, on);
    });
    outlineBtn = swatch(OutlineColor, tr("Outline Color"));
    moreRows->addRow("textOutline", tr("Outline"), QString(), {outlineOn, outlineBtn});
    moreRows->addLength("textWidth", tr("Width"), QString(), 0.1, 9999, true);

    /* ---- Room between lines and letters ---- */
    moreRows->addSlider("textLines", tr("Lines"),
                        tr("From one line of text to the next, as a percentage of the "
                           "size."), 50, 300);
    moreRows->setDefault("textLines", 120);
    moreRows->addSlider("textLetters", tr("Letters"),
                        tr("Room added between the letters, as a percentage of the size."),
                        -20, 100);
    moreRows->fitHeight(0);

    auto addRows = [this, under](PanelEditor *of) {
        connect(of, &PanelEditor::settingChanged, this,
                [this](const QString &key, const QVariant &v) {
            if (key == QLatin1String("layerOpacity")) emit opacityEdited(v.toInt());
            else emit styleEdited(key == QLatin1String("textSize") ? Size
                                  : key == QLatin1String("textWidth") ? Width
                                  : key == QLatin1String("textLines") ? Lines : Spacing,
                                  v.toDouble());
        });
        QVBoxLayout *r = new QVBoxLayout;
        r->setContentsMargins(0, 0, 10, 0);
        r->addWidget(of);
        under->addLayout(r);
    };
    addRows(rows);
    under->addWidget(new PanelParts::Rule(look));
    addRows(moreRows);

    auto note = [&](const QColor &color) {
        QLabel *n = new QLabel(look);
        n->setStyleSheet(G::labelCss(color, qMax(7, G::strFontSize.toInt() - 1)));
        n->setWordWrap(true);
        n->setContentsMargins(PanelParts::Inset(), 0, 10, 0);
        under->addWidget(n);
        n->hide();
        return n;
    };
    lockedLbl = note(G::textColor);
    noteLbl = note(QColor(255, 160, 70));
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
    fontRow->layout()->addWidget(fontCombo);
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
                            "it, or click another on the photo twice.")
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
    auto number = [&](PanelEditor *of, const char *key, double v, Field f) {
        of->setSliderReal(key, v);
        of->setMixed(key, mixed(f));
    };
    number(rows, "textSize", st.size, Size);
    colorBtn->setColor(st.color, mixed(Color));
    align->setCurrent(st.align, mixed(AlignTo));
    PanelParts::SetTick(outlineOn, st.outlined, mixed(Outlined));
    outlineBtn->setColor(st.outline, mixed(OutlineColor));
    number(moreRows, "textWidth", st.width, Width);
    number(moreRows, "textLines", st.lines, Lines);
    number(moreRows, "textLetters", st.spacing, Spacing);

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
    const QString lines = tr("The texts are aligned differently. Click to align them all "
                             "this way.");
    const QString oneLine = tr("Align needs two or more lines. Press Return while you "
                               "edit the words to add one.");
    const bool aligns = !locked && !st.oneLine;
    for (int i = 0; i < 3; ++i) {
        lock(align->button(i), st.oneLine ? oneLine : mixed(AlignTo) ? lines : sides[i]);
        align->button(i)->setEnabled(aligns);
    }
    rows->setRowEnabled("textAlign", aligns);
    rows->setRowToolTip("textAlign", aligns ? QString() : locked ? st.locked : oneLine);
    rows->setRowEnabled("textStyle", !locked);
    for (const char *key : {"textLines", "textLetters"})
        moreRows->setRowEnabled(key, !locked);
    const QString several = tr("They have different colors. Click to choose one for all.");
    const QString widths = tr("They have different sizes. Type or drag to one for all, in "
                              "photo pixels.");
    rows->setRowToolTip("textSize", mixed(Size)
        ? widths : tr("Height of the letters, in photo pixels."));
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
    moreRows->setRowEnabled("textWidth", outlined);
    moreRows->setRowToolTip("textWidth", !outlined ? off : mixed(Width) ? widths
                                         : tr("How wide the outline is, in photo pixels."));
    lockedLbl->setText(st.locked);
    lockedLbl->setVisible(locked);
    noteLbl->setText(st.note);
    noteLbl->setVisible(!st.note.isEmpty());
    populating = false;
}

void DrawingPanel::setTyping(bool on)
{
    typing = on;
    showBox();
}

void DrawingPanel::setBoxOpen(bool open)
{
    if (G::isLogger) G::log("DrawingPanel::setBoxOpen", open ? "open" : "folded");
    boxOpen = open;
    if (G::settings) G::settings->setValue(kBoxOpenKey, open);
    showBox();
}

void DrawingPanel::showBox()
{
    /* Folded it still has the keys while words are typed on the photo, without any
       height. At other times it is out of the way of Tab too. */
    const bool there = boxOpen || typing;
    if (!there) box->leave();
    boxHold->setMaximumHeight(boxOpen ? QWIDGETSIZE_MAX : 0);
    boxHold->setVisible(there);
    hiddenLbl->setVisible(!boxOpen);
    const QString path = boxOpen ? ":/images/branch-open-winnow.png"
                                 : ":/images/branch-closed-winnow.png";
    wordsArrow->setPixmap(QIcon(path).pixmap(QSize(kArrow, kArrow), devicePixelRatioF()));
}

void DrawingPanel::setFolded(bool on)
{
    look->setHidden(on);
}

void DrawingPanel::setOpacity(int percent, bool shown)
{
    rows->setSliderReal("layerOpacity", percent);
    rows->setRowShown("layerOpacity", shown);
}

void DrawingPanel::setLongEdge(double px)
{
    if (!(px > 0.0)) return;
    PanelParts::SetSizeRamp(rows, "textSize", px / 2.0);
    PanelParts::SetLineRamp(moreRows, "textWidth", px);
}

void DrawingPanel::setCaptionWidth(int w)
{
    rows->setCaptionWidth(w);
    moreRows->setCaptionWidth(w);
    /* The box starts where the rows' values do, its caption level with its first line. */
    wordsLbl->setFixedWidth(qMax(0, w + G::propertyWidgetMarginLeft - PanelParts::Inset()));
    wordsHead->setFixedHeight(box->heightOf(1));
    hiddenLbl->setFixedHeight(box->heightOf(1));
}
