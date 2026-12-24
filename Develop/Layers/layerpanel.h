#ifndef LAYERPANEL_H
#define LAYERPANEL_H

#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/shadowedit.h"
#include "Develop/Layers/shapepanel.h"
#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

class BarBtn;
class ColorSwatch;
class PanelEditor;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

/*
    THE SELECTED PIXEL LAYER'S SETTINGS, under the layers bar, where a mask has its
    submasks:

        Source    [ heron_0412.NEF             ] [?]
           [ Select v ] [ Move ] [ Eraser ] [ Align v ]
                                         (a pasted or copied layer: Blur, and no Align)
        ----------------------------------
        The first stroke makes a new layer above "Base".     (when it will; or what
                                         the rows are about, and where the next one goes)
        Color      [ color ]             (while Paint is on)
        Recent     [][][][][][][][]
        Opacity    -----------------o  100
        Amount                           (while Blur is on)
        Size / Feather / Flow            (while the eraser, Paint or Blur is on)
        Text, Font, Style, Size ...      (of text: DrawingPanel)
        Shape, Fill, Outline ...         (of a shape: ShapePanel)
        ----------------------------------
        Shadow     [x]                   (of either)
        Strength / Softness / Distance   (while it is ticked)
        ----------------------------------
        X [ 1840 px ]    Y [ 960 px ]    (not of paint, text or a shape)
        Scale      --------o--------  100.0             (a shape: Width and Height, or
        Rotation   --------o--------  0.0                Length)
        Opacity    -----------------o  100
        a picture of everything under it (a baked layer)
        why its pixels cannot be drawn   (when they cannot)

    PAINT, TEXT AND SHAPES (annotations) have no Source, and the [?] is then beside the
    tools. They have no X and Y either: they are dragged to where they go. Text has no
    Scale: its Size says it. Where there is a color, Opacity is right below it (in their
    own panels, or the paint's rows), and not at the end.

    A PARAMETER HAS ONE ROW, and all rows start at the same two edges (panelparts.h). The
    adjustment sections below the panel are the layer's own, as they are a mask's.

    It holds no recipe: DevelopProperties pushes a State and gets every edit back as a
    signal, as MaskPanel and ReplacePanel work.

    SELECT lists the texts or shapes on the layer, or its paint, with All above them.

    ALIGN lines up those that are selected, two or more, with each other, or spaces three
    or more evenly. The Align in a text's own rows is something else: its lines, within
    the text.

    PAINT HAS NO BUTTON HERE, on any layer: it is in the menu of the Develop action row's
    Annotations button, which is always in sight, and on Shift+B. BLUR has one only where it softens the layer's own pixels. The
    brush that blurs the photo is in Effects > Blur, beside its Amount
    (DevelopProperties::syncBlurBrush).

    A LAYER OF SEVERAL TEXTS OR SHAPES: with the Text or Shape tool in hand the rows are
    about the one that is in hand, and its size and Rotation too. With neither, the rows
    are about those selected on the photo, or every one when none is, a row they differ in
    saying "Mixed". The size and Rotation are then the one's that is selected, or the
    layer's when none is; with more selected they are not shown, since they would be of
    neither. Opacity is always the layer's. A line under the tools says which it is
    (newLayerLbl).

    WITH PAINT, TEXT OR A SHAPE IN HAND it is up whatever layer is selected, because the
    first stroke or letter makes a layer where there is none for it. Of a photo or a mask
    it then has nothing to show but the tools (State::isLayer false) and what the new one
    will look like, above the mask's own panel.

    X and Y are the top left corner of the upright box around the layer, in photo pixels
    (LayerTransform::bounds).
*/
class LayerPanel : public QWidget
{
    Q_OBJECT
public:
    /* A text, a shape or the paint on the layer, for the Select menu. */
    struct Item {
        int     at;                     // its place on the layer
        QString name;
        bool    selected;               // on the photo, or in the tool's hand
    };
    enum Field { X, Y, Scale, Width, Height, Length, Rotation, FieldCount };

    struct State {
        bool    isLayer = true;         // a pixel layer is selected
        bool    hasSource = true;       // ...of pixels from somewhere: not paint or text
        bool    paintsHere = true;      // paint goes on it, not on a new one above
        bool    pasted = false;         // a pasted or copied layer: it has Blur
        bool    isText = false;         // text is selected, or being started
        bool    isShape = false;        // ...or a shape
        bool    drawsAbove = false;     // ...a new one, above what is selected
        bool    oneInHand = false;      // the Text or Shape tool has hold of one
        int     count = 0;              // texts or shapes on the layer
        int     selected = 0;           // ...and selected on the photo, or several
                                        // that the Shape tool has
        QVector<Item> items;            // for the Select menu
        DrawingPanel::State text;       // when isText
        ShapePanel::State   shape;      // when isShape
        ShadowEdit::State   shadow;     // when either
        QString name;                   // of what is selected
        QString source;
        double  longEdge = 0;           // the photo's, px; 0 = not known yet
        double  x = 0, y = 0;           // photo px
        double  scale = 100.0;          // % of the photo's pixels
        double  width = 0, height = 0;  // a shape's, photo px; a line's length
        double  rotation = 0.0;         // degrees clockwise
        int     opacity = 100;
        bool    shown = true;           // the layer's eye
        int     tool = 0;               // LayerTool::Mode
        QString problem;                // why its pixels cannot be drawn; empty = fine
        bool    partly = false;         // ...some of what is on it can
        QString baked;                  // a baked layer: whether it is up to date
    };

    explicit LayerPanel(QWidget *parent = nullptr);

    void setState(const State &state);
    /* The brush in hand; size is a percentage of the photo's long edge. Silent. */
    void setBrush(double size, double feather, double flow);
    void setBlur(double amount);        // Blur's Amount, 0 to 100. Silent.
    /* The paint, and the colors last painted with, latest first. Silent. */
    void setPaint(const QColor &color, const QVector<QColor> &recent);
    static constexpr int kRecentColors = 8;
    void setCaptionWidth(int w);        // line the sliders up with the tree below
    DrawingPanel *textRows() const { return drawing; }
    ShapePanel *shapeRows() const { return shape; }
    bool showsText() const { return ofText; }   // or a shape: whose shadow it is

    /* A text button on this dock's panels. min-width 0: the application's 100 px minimum
       would set the dock's width (widgetcss.cpp). */
    static QString buttonCss(int padding = 14);
    /* What a LayerItems::LineUp is called in the Align menu, and in History. */
    static QString alignName(int how);

signals:
    void sourceEdited(const QString &source);
    void fieldEdited(int field, double value);
    void opacityEdited(int percent);
    void shadowEdited(int field, const QVariant &value);        // ShadowEdit::Field
    void toolRequested(int mode);       // LayerTool::Mode; Off = put it down
    void itemsChosen(const QVector<int> &at);                   // from the Select menu
    void itemsAligned(int how);         // the selected ones; LayerItems::LineUp
    void brushEdited(double size, double feather, double flow);
    void colorEdited(const QColor &color);
    void blurEdited(double amount);
    void helpRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    PanelEditor *makeRows();
    QDoubleSpinBox *makeCorner(Field field);
    void showSizes(const QVector<Field> &wanted);
    void showSelectMenu();
    void showAlignMenu();

    QWidget        *sourceRow   = nullptr;
    QLineEdit      *sourceEdit  = nullptr;
    BarBtn         *toolsHelp   = nullptr;
    QWidget        *toolsPad    = nullptr;      // balances it, to center the tools
    QPushButton    *selectBtn   = nullptr;
    QPushButton    *moveBtn     = nullptr;
    QPushButton    *eraserBtn   = nullptr;
    QPushButton    *alignBtn    = nullptr;
    QPushButton    *blurBtn     = nullptr;
    /* Lines between the groups, drawn in paintEvent: under the tools, over the shadow,
       and over where the layer sits. */
    QWidget        *shadowRule  = nullptr;
    QWidget        *placeRule   = nullptr;
    QLabel         *newLayerLbl = nullptr;
    DrawingPanel   *drawing     = nullptr;
    ShapePanel     *shape       = nullptr;
    PanelEditor    *shadowOn    = nullptr;
    PanelEditor    *shadowRows  = nullptr;
    QWidget        *corner      = nullptr;      // X and Y
    QDoubleSpinBox *cornerX     = nullptr;
    QDoubleSpinBox *cornerY     = nullptr;
    PanelEditor    *sizeRows    = nullptr;      // Scale to Rotation
    QWidget        *paintRows   = nullptr;
    PanelEditor    *paintColor  = nullptr;
    PanelEditor    *paintOpacity = nullptr;
    ColorSwatch    *colorBtn    = nullptr;
    ColorSwatch    *recentBtns[kRecentColors] = {};
    PanelEditor    *opacityRow  = nullptr;
    PanelEditor    *blurRows    = nullptr;
    PanelEditor    *brushRows   = nullptr;
    QLabel         *bakedLbl    = nullptr;
    QLabel         *problemLbl  = nullptr;
    QVector<PanelEditor *> everyRows;           // for the caption's width
    QVector<Item>   items;
    int             tool        = 0;
    bool            ofText      = false;
    bool            populating  = false;
};

#endif // LAYERPANEL_H
