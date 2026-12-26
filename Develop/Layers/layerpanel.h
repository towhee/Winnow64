#ifndef LAYERPANEL_H
#define LAYERPANEL_H

#include "Develop/Layers/drawingpanel.h"
#include "Develop/Layers/shadowedit.h"
#include "Develop/Layers/shapepanel.h"
#include "Develop/Layers/strokeitems.h"
#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

class BarBtn;
class ColorSwatch;
class GradientHeader;
class PanelEditor;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

/*
    THE SELECTED PIXEL LAYER'S SETTINGS, under the layers bar, where a mask has its
    submasks:

        Source    [ heron_0412.NEF             ] [?]     (a pasted or baked layer)
        v Text Parameters                (or Shapes or Paint Parameters: an annotation)
           [ New v ] [ Select v ] [ Move ] [ Eraser ] [ Align v ]
                                         (a pasted or copied layer: Blur, and no New or
                                         Align)
        ----------------------------------
        The first stroke makes a new layer above "Base".     (when it will)
        Color      [ color ]             (of paint, but while the eraser is on)
        Recent     [][][][][][][][]
        Opacity    -----------------o  100
        Amount                           (while Blur is on)
        Size / Feather / Flow            (of paint, or while the eraser or Blur is on)
        ----------------------------------
        what the rows are about, and where the next one goes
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

    EACH KIND OF ANNOTATION HAS A HEADER that folds everything else away, the tool buttons
    too, and remembers it by itself (Develop/SectionExpanded). Expand all and Collapse all
    have them too; Solo mode leaves them alone, as it does a mask's. Two are up when Paint
    is on over a layer of text or shapes: the paint's and then the other, with the tool
    buttons under the first. A pasted or baked layer has none, and when Paint is on over
    one, folding that leaves the layer's own X to Opacity. What is wrong always shows. The
    words can be typed on the photo with the rows folded (setState, `keys`).

    A PARAMETER HAS ONE ROW, and all rows start at the same two edges (panelparts.h). The
    adjustment sections below the panel are the layer's own, as they are a mask's.

    It holds no recipe: DevelopProperties pushes a State and gets every edit back as a
    signal, as MaskPanel and ReplacePanel work.

    NEW starts another annotation on the layer the panel is of: a text, paint, or the shape
    chosen from its menu. It is pressed in while one is being started, and a line under the
    tools says what to do on the photo. For one on another layer there is the Annotations
    button of the Develop action row, which asks where it should go.

    PAINT'S ROWS are always there, as a text's or a shape's are: of the selected strokes, or
    of every one on the layer when none is, a row they differ in saying "Mixed" (ofStrokes,
    strokesEdited). With the Paint tool in hand they are the next stroke's (setPaint,
    setBrush, colorEdited, brushEdited). Only the eraser puts its own Size, Feather and Flow
    there instead. A selected stroke has Rotation and no Scale, as a text has: its corners
    are dragged.

    SELECT lists the texts, shapes or strokes on the layer, with All above them.

    ALIGN lines up those that are selected, two or more, with each other, or spaces three
    or more evenly. The Align in a text's own rows is something else: its lines, within
    the text.

    PAINT HAS NO BUTTON OF ITS OWN HERE: on a paint layer it is New, and anywhere else it
    is in the menu of the Annotations button, which is always in sight, and on Shift+B.
    BLUR has one only where it softens the layer's own pixels. The brush that blurs the
    photo is in Effects > Blur, beside its Amount (DevelopProperties::syncBlurBrush).

    A LAYER OF SEVERAL TEXTS OR SHAPES: with the Text or Shape tool in hand the rows are
    about the one that is in hand, and its size and Rotation too. With neither, the rows
    are about those selected on the photo, or every one when none is, a row they differ in
    saying "Mixed". The size and Rotation are then the one's that is selected, or the
    layer's when none is; with more selected they are not shown, since they would be of
    neither. Opacity is always the layer's. A line under the tools says which it is
    (itemLbl).

    IT IS ABOUT THE SELECTED LAYER, and not up at all for Base or a mask. Selecting a layer
    puts away a tool that is of another kind (DevelopProperties::toolSuitsActive).

    PICKING UP PAINT, TEXT OR A SHAPE is the exception: it is then up whatever layer is
    selected, because the first stroke or letter makes a layer where there is none for it,
    and its color and size are chosen before that. Of a photo or a mask it has nothing to
    show but the tools (State::isLayer false) and what the new one will look like, above
    the mask's own panel.

    X and Y are the top left corner of the upright box around the layer, in photo pixels
    (LayerTransform::bounds).
*/
class LayerPanel : public QWidget
{
    Q_OBJECT
public:
    /* A text, a shape or a stroke on the layer, for the Select menu. */
    struct Item {
        int     at;                     // its place on the layer
        QString name;
        bool    selected;               // on the photo, or in the tool's hand
    };
    enum Field { X, Y, Scale, Width, Height, Length, Rotation, FieldCount };

    struct State {
        bool    isLayer = true;         // a pixel layer is selected
        bool    hasSource = true;       // ...of pixels from somewhere: not paint or text
        bool    isPaint = false;        // ...that is only paint
        bool    paintsHere = true;      // paint goes on it, not on a new one above
        bool    pasted = false;         // a pasted or copied layer: it has Blur
        bool    isText = false;         // text is selected, or being started
        bool    isShape = false;        // ...or a shape
        bool    drawsAbove = false;     // ...a new one, above what is selected
        bool    starting = false;       // the tool in hand is for a new one of them, or
                                        // for paint on a layer that has none of them
        bool    oneInHand = false;      // the Text or Shape tool has hold of one
        bool    ofStrokes = false;      // the paint's rows are of strokes that are there
        struct {
            QColor    color;
            double    size = 0, feather = 0, flow = 0;  // size: % of the photo's long edge
            QSet<int> mixed;                            // StrokeItems::Field
        } strokes;                      // ...and say this
        int     count = 0;              // texts, shapes or strokes on the layer
        int     selected = 0;           // ...and selected on the photo, or several
                                        // that the Shape tool has
        int     elsewhere = 0;          // selected along with those, on other layers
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
    void setAllExpanded(bool expand);           // the annotation headers
    bool startsWithHeader() const { return headerFirst; }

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
    /* New: LayerTool::Paint, Text or Shape, and which shape (ShapeEdit::Type) or -1. */
    void newRequested(int tool, int shape);
    void itemsChosen(const QVector<int> &at);                   // from the Select menu
    void itemsAligned(int how);         // the selected ones; LayerItems::LineUp
    void brushEdited(double size, double feather, double flow);
    void colorEdited(const QColor &color);
    /* Of strokes that are there: a StrokeItems::Field. No value = the color dialog was
       canceled over several colors. */
    void strokesEdited(int field, const QVariant &value);
    void blurEdited(double amount);
    void helpRequested();
    void folded();                      // a header was: setState shows it

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    PanelEditor *makeRows();
    GradientHeader *makeHeader(const QString &title, const QString &key);
    void settle();
    void showPaint(const State &st);
    void editColor(const QColor &color);
    QDoubleSpinBox *makeCorner(Field field);
    void showSizes(const QVector<Field> &wanted);
    void startNew();
    void showSelectMenu();
    void showAlignMenu();

    QWidget        *sourceRow   = nullptr;
    QLineEdit      *sourceEdit  = nullptr;
    BarBtn         *toolsHelp   = nullptr;
    QWidget        *toolsPad    = nullptr;      // balances it, to center the tools
    QPushButton    *newBtn      = nullptr;
    QPushButton    *selectBtn   = nullptr;
    QPushButton    *moveBtn     = nullptr;
    QPushButton    *eraserBtn   = nullptr;
    QPushButton    *alignBtn    = nullptr;
    QPushButton    *blurBtn     = nullptr;
    GradientHeader *paintHeader  = nullptr;
    GradientHeader *textHeader   = nullptr;
    GradientHeader *shapesHeader = nullptr;
    /* What is under the headers: the tool buttons with the rows of the tool in hand, a
       text or a shape, and where it sits. */
    QWidget        *toolsBody   = nullptr;
    QWidget        *itemBody    = nullptr;
    QWidget        *placeBody   = nullptr;
    QWidget        *notesBody   = nullptr;      // under no header
    /* Lines between the groups: under the eraser's rows, over the shadow, and over where
       the layer sits. */
    QWidget        *brushRule   = nullptr;
    QWidget        *shadowRule  = nullptr;
    QWidget        *placeRule   = nullptr;
    QLabel         *paintLbl    = nullptr;
    QLabel         *pickLbl     = nullptr;
    QLabel         *itemLbl     = nullptr;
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
    QLabel         *foldedLbl   = nullptr;      // a folded text's note
    QLabel         *problemLbl  = nullptr;
    QVector<PanelEditor *> everyRows;           // for the caption's width
    static constexpr int kGap   = 8;            // between rows, and under a header
    QVector<Item>   items;
    int             tool        = 0;
    int             makes       = 0;            // what New starts: a LayerTool::Mode
    bool            starting    = false;
    bool            ofStrokes   = false;
    QColor          nextColor;                  // the brush in hand, while the rows are of
    double          nextSize = 0, nextFeather = 0, nextFlow = 0;            // strokes
    bool            ofText      = false;
    bool            headerFirst = false;
    bool            populating  = false;
};

#endif // LAYERPANEL_H
