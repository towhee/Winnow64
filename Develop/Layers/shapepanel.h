#ifndef SHAPEPANEL_H
#define SHAPEPANEL_H

#include <QColor>
#include <QSet>
#include <QVariant>
#include <QWidget>

class ColorSwatch;
class PanelEditor;
namespace PanelParts { class Radios; }
class QCheckBox;
class QComboBox;
class QPushButton;

/*
    WHAT A SHAPE IS AND HOW IT LOOKS: the rows in the LayerPanel, under its tools, while
    one is selected or the Shape tool is in hand.

        Shape           [ Rectangle        v] [ Edit ]
        Fill            [x] [ color ]
        Outline         [x] [ color ]
        Opacity         ----------------o  100      (the layer's)
        Line width      --------o--------  12.0
        Corners         ----o------------   20      (a rectangle)

        Shape           [ Arrow            v] [ Edit ]
        Color           [ color ]
        Opacity         ----------------o  100
        Line width      --------o--------  12.0
        Heads           (o) One end  ( ) Both ends  (an arrow)

    With no tool in hand they are about every shape on the layer: the rows that any of them
    has are shown, and one they differ in says "Mixed" until it is changed (State::mixed).

    [Edit] is the Shape tool, for the handles on the photo. It holds no recipe:
    DevelopProperties pushes a State and gets every edit back as a signal, as the
    LayerPanel around it works. How large the shape is is among the LayerPanel's rows, and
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
    /* The layer's opacity, with no row for it while there is no layer yet. Silent. */
    void setOpacity(int percent, bool shown);
    void setLongEdge(double px);                // the photo's, for the sliders' ends
    void setCaptionWidth(int w);

signals:
    /* No value at all: the colors dialog was canceled, each has its own again. */
    void styleEdited(int field, const QVariant &value);
    void opacityEdited(int percent);
    void editToggled(bool on);

private:
    PanelEditor    *rows       = nullptr;
    QComboBox      *typeCombo  = nullptr;
    QPushButton    *editBtn    = nullptr;
    QCheckBox      *fillOn     = nullptr;
    ColorSwatch    *fillBtn    = nullptr;
    QCheckBox      *outlineOn  = nullptr;       // not of a line, which is nothing else
    ColorSwatch    *outlineBtn = nullptr;
    PanelParts::Radios *heads  = nullptr;
    bool populating = false;
};

#endif // SHAPEPANEL_H
