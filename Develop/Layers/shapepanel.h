#ifndef SHAPEPANEL_H
#define SHAPEPANEL_H

#include <QColor>
#include <QSet>
#include <QVariant>
#include <QWidget>

class ColorSwatch;
class PanelEditor;
namespace PanelParts { class NumberBox; }
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

/*
    WHAT A SHAPE IS AND HOW IT LOOKS: the rows in the LayerPanel, under its tools, while
    one is selected or the Shape tool is in hand.

        Shape     [ Rectangle        v] [ Edit ]
        Fill      [x] [ color ]
        Outline   [x] [ color ]   Width [ 12 px ]
        Corners   ----o------------   20        (a rectangle)

        Shape     [ Arrow            v] [ Edit ]
        Color     [ color ]       Width [ 12 px ]
        Heads     [ One end ] [ Both ends ]     (an arrow)

    With no tool in hand they are about every shape on the layer: the rows that any of them
    has are shown, and one they differ in says "Mixed" until it is changed (State::mixed).

    [Edit] is the Shape tool, for the handles on the photo. It holds no recipe:
    DevelopProperties pushes a State and gets every edit back as a signal, as the
    LayerPanel around it works. How large the shape is is among the LayerPanel's fields, and
    its shadow has rows there too, being the same for text.
*/
class ShapePanel : public QWidget
{
    Q_OBJECT
public:
    enum Field { Type, Filled, Fill, Outlined, Outline, Width, Corner, Heads };

    struct State {
        int    type = 0;                        // ShapeEdit::Type
        bool   filled = false, outlined = true;
        QColor fill = Qt::white, outline = Qt::white;
        double width = 12.0;                    // photo px
        double corner = 0.0;                    // 0 to 100
        int    heads = 1;                       // an arrow's: 1 or 2
        int    types = 0;                       // what there is: a bit for each Type
        QSet<int> mixed;                        // the Fields they differ in
        /* What one of them is only seen by: it cannot be turned off. */
        bool   fillStays = false, outlineStays = false;
    };

    explicit ShapePanel(QWidget *parent = nullptr);

    void setState(const State &state, bool editing);        // editing = tool in hand
    void setCaptionWidth(int w);

signals:
    /* No value at all: the colors dialog was canceled, each has its own again. */
    void styleEdited(int field, const QVariant &value);
    void editToggled(bool on);

private:
    QComboBox      *typeCombo  = nullptr;
    QPushButton    *editBtn    = nullptr;
    QLabel         *fillLbl    = nullptr;
    QCheckBox      *fillOn     = nullptr;
    ColorSwatch    *fillBtn    = nullptr;
    QLabel         *outlineLbl = nullptr;       // "Color" of a line
    QCheckBox      *outlineOn  = nullptr;
    ColorSwatch    *outlineBtn = nullptr;
    QLabel         *widthLbl   = nullptr;
    PanelParts::NumberBox *widthField = nullptr;
    QLabel         *headsLbl   = nullptr;
    QPushButton    *headBtns[2] = {};
    QLabel         *headsMixed = nullptr;
    PanelEditor    *cornerRow  = nullptr;
    bool populating = false;
};

#endif // SHAPEPANEL_H
