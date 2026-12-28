#ifndef DRAWINGPANEL_H
#define DRAWINGPANEL_H

#include <QColor>
#include <QSet>
#include <QString>
#include <QVariant>
#include <QWidget>

class ColorSwatch;
class PanelEditor;
namespace PanelParts { class Radios; }
class QCheckBox;
class QComboBox;
class QFontComboBox;
class QHBoxLayout;
class QLabel;
class TextBox;

/*
    WHAT A TEXT LAYER SAYS AND HOW IT LOOKS: the rows in the LayerPanel, under its tools,
    while one is selected or the Text tool is in hand.

      v Text            [ Great Blue Heron           ]   (1 to 3 lines, then it scrolls)
        Font            [ Avenir Next               v]
        Style           [ Medium                    v]
        Size            --------o--------  420
        Color           [ color ]
        Opacity         ----------------o  100              (the layer's)
        Align           (o) Left  ( ) Center  ( ) Right
        ----------------------------------
        Outline         [x] [ color ]
        Width           --------o--------  8.0
        Lines           --------o--------  120
        Letters         --------o--------    0
        why the words cannot be changed, or what was left out

    With no tool in hand the box has the first text on the layer and the other rows are
    about every one of them: a row they differ in says "Mixed" until it is changed
    (State::mixed).

    THE BOX FOLDS AWAY with a click on "Text" (showBox), and the words are then edited on
    the photo only. While they are, the box is there without any height: hidden, it would
    not get the keys. Remembered in Develop/SectionExpanded/TextBox.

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
        QString wordsLocked;                    // why the box is only to read; empty = not
        QString locked;                         // ...and the rows that set the letters
        bool    oneLine = false;                // there are no lines to align
        QString note;                           // what could not be drawn, or changed
        int     count = 1;                      // texts the rows are about
        QSet<int> mixed;                        // the Fields they differ in
    };

    explicit DrawingPanel(QWidget *parent = nullptr);

    void setState(const State &state);
    /* The layer's opacity, with no row for it while there is no layer yet. Silent. */
    void setOpacity(int percent, bool shown);
    void setLongEdge(double px);                // the photo's, for the sliders' ends
    TextBox *words() const { return box; }
    void setCaptionWidth(int w);
    /* After a pick from a list the keys go back to the words, when they were there. */
    void setTyping(bool on);                    // the Text tool is in hand
    void backToWords();
    /* Only the box is left, for a folded LayerPanel to keep out of sight while it is
       typed in: hidden, it would not get the keys. */
    void setFolded(bool on);
    void setBoxOpen(bool open);                 // the arrow at "Text"
    bool isBoxOpen() const { return boxOpen; }

signals:
    /* No value at all: the colors dialog was canceled, each has its own again. */
    void styleEdited(int field, const QVariant &value);
    void opacityEdited(int percent);

private:
    void makeFontList();
    void pickFont();
    void showBox();

    TextBox        *box        = nullptr;
    QWidget        *boxHold    = nullptr;       // round the box, to fold it
    QWidget        *wordsHead  = nullptr;       // the arrow and "Text"
    QLabel         *wordsArrow = nullptr;
    QLabel         *wordsLbl   = nullptr;
    QLabel         *hiddenLbl  = nullptr;       // where the box was
    QWidget        *look       = nullptr;       // everything under the box
    PanelEditor    *rows       = nullptr;       // Font to Align
    PanelEditor    *moreRows   = nullptr;       // Outline to Letters, under the line
    QWidget        *fontRow    = nullptr;       // the list goes in here
    QFontComboBox  *fontCombo  = nullptr;       // null until first shown
    QComboBox      *styleCombo = nullptr;
    ColorSwatch    *colorBtn   = nullptr;
    PanelParts::Radios *align  = nullptr;
    QCheckBox      *outlineOn  = nullptr;
    ColorSwatch    *outlineBtn = nullptr;
    QLabel         *lockedLbl  = nullptr;
    QLabel         *noteLbl    = nullptr;
    QString family;                             // as last set
    QString stylesOf;                           // the family styleCombo lists
    bool boxOpen = true;
    bool typing = false;
    bool populating = false;
};

#endif // DRAWINGPANEL_H
