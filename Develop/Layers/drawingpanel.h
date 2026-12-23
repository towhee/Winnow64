#ifndef DRAWINGPANEL_H
#define DRAWINGPANEL_H

#include <QColor>
#include <QString>
#include <QVariant>
#include <QWidget>

class ColorSwatch;
class PanelEditor;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFontComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class TextBox;

/*
    WHAT A TEXT LAYER SAYS AND HOW IT LOOKS: the rows in the LayerPanel, under its tools,
    while one is selected or the Text tool is in hand.

        Text      [ Great Blue Heron           ]
                  [ Fraser River               ]
        Font      [ Avenir Next               v]
        Style     [ Medium                    v]
        Size      [ 420 px ]   Color [ color ]
        Align     [ Left ] [ Center ] [ Right ]
        Outline   [x] [ color ]   Width [ 8 px ]
        Lines     --------o--------  120
        Letters   --------o--------    0
        why the words cannot be changed, or what was left out

    It holds no recipe: DevelopProperties pushes a State and gets every edit back as a
    signal, as the LayerPanel around it works. Sizes are in photo pixels.

    THE LIST OF FONTS IS MADE WHEN IT IS FIRST SHOWN (a fifth of a second for 370
    families), with a busy cursor: most sessions never need it.
*/
class DrawingPanel : public QWidget
{
    Q_OBJECT
public:
    enum Field { Font, Style, Size, Color, AlignTo, Outlined, OutlineColor, Width, Lines,
                 Spacing };

    struct State {
        QString text, font, style;
        double  size = 200.0, width = 8.0;      // photo px
        QColor  color = Qt::white, outline = Qt::black;
        int     align = 0;                      // LayerDrawing::Align
        bool    outlined = false;
        double  lines = 120.0, spacing = 0.0;   // % of the size
        QString locked;                         // why they cannot be changed; empty = can
        QString note;                           // what could not be drawn
    };

    explicit DrawingPanel(QWidget *parent = nullptr);

    void setState(const State &state);
    TextBox *words() const { return box; }
    void setCaptionWidth(int w);
    /* After a pick from a list the keys go back to the words, when they were there. */
    void setTyping(bool on) { typing = on; }

signals:
    void styleEdited(int field, const QVariant &value);

private:
    void makeFontList();
    void pickFont();
    void backToWords();
    QDoubleSpinBox *makeField(Field field, double min, double max, int decimals,
                              const QString &tip);

    QGridLayout    *grid       = nullptr;
    TextBox        *box        = nullptr;
    QFontComboBox  *fontCombo  = nullptr;       // null until first shown
    QComboBox      *styleCombo = nullptr;
    QDoubleSpinBox *sizeField  = nullptr;
    ColorSwatch    *colorBtn   = nullptr;
    QPushButton    *alignBtns[3] = {};
    QCheckBox      *outlineOn  = nullptr;
    ColorSwatch    *outlineBtn = nullptr;
    QLabel         *widthLbl   = nullptr;
    QDoubleSpinBox *widthField = nullptr;
    PanelEditor    *spaceRows  = nullptr;
    QLabel         *lockedLbl  = nullptr;
    QLabel         *noteLbl    = nullptr;
    QString family;                             // as last set
    QString stylesOf;                           // the family styleCombo lists
    bool typing = false;
    bool populating = false;
};

#endif // DRAWINGPANEL_H
