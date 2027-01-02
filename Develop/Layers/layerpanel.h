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
class FinishRow;
class GradientHeader;
class PanelEditor;
class QLabel;
class QLineEdit;
class QComboBox;
class QPushButton;

/*
    THE SELECTED PIXEL LAYER'S SETTINGS, under the layers bar, where a mask has its
    submasks:

        v Kestrel Image Parameters       (or Text, Shapes or Paint Parameters)
           [ New v ] [ Select v ] [ Properties ] [ Eraser ] [ Align v ]   [?]
                                         (an image layer: no New, Select or Align)
        ----------------------------------
        what the button that is pressed does
        The first stroke makes a new layer above "Base".     (when it will)
        Color      [ color ]             (of paint, but while the eraser is on)
        Opacity    -----------------o  100
        Adjust     [ Stroke 2  v] Delete (while Clean edge is on: a stroke, or the
        Edge opacity  ----o------  40      whole edge)
        Size / Feather / Flow            (of paint, or while the eraser is on; Clean edge
                                          has no Flow)
        Finished   [Done (Return or Esc)]               (while a brush is in hand)
        ----------------------------------
        what the rows are about, and where the next one goes
        Text, Font, Style, Size ...      (of text: DrawingPanel)
        Shape, Fill, Outline ...         (of a shape: ShapePanel)
        ----------------------------------
        Shadow     [x]                   (of either)
        Strength / Softness / Distance   (while it is ticked)
        ----------------------------------
        Source     [ heron_0412.NEF    ]                 (an image layer)
        Scale      --------o--------  100.0             (a shape: Width and Height, or
        Rotation   --------o--------  0.0                Length)
        Opacity    -----------------o  100
        Finished   [Done (Return)] [Cancel (Esc)]       (while Properties is on)
        ----------------------------------
        why its pixels cannot be drawn   (when they cannot)

    EVERY LAYER'S PANEL HAS ONE ORDER: the tool buttons, a line, what the rows are about,
    and the rows.

    A BUTTON THAT IS PRESSED HAS ITS OWN ROWS, AND NO OTHERS. Eraser and Clean edge have
    their brush. Properties (LayerTool::Move) has an image's Source, Scale, Rotation and
    Opacity, which are not there without it. An annotation's rows are there without it too,
    since they are also those of what is selected on the photo, or is being made.

    PAINT, TEXT AND SHAPES (annotations) have no Source. No layer has X and Y: it is
    dragged to where it goes. Text has no Scale: its Size says it. Where there is a color,
    Opacity is right below it (in their own panels, or the paint's rows), and not at the
    end.

    THE HEADERS BEGIN WITH THE LAYER'S NAME, unless what they are of has yet to make its
    layer (setLayerName).

    EACH KIND OF LAYER HAS A HEADER that folds everything else away, the tool buttons
    too, and remembers it by itself (Develop/SectionExpanded). Expand all and Collapse all
    have them too; Solo mode leaves them alone, as it does a mask's. Two are up when Paint
    is on over a layer that is not paint: the paint's and then the other, with the tool
    buttons and the [?] under the first. What is wrong always shows. The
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

    SELECT lists the texts, shapes or strokes on the layer, with All above them. The
    one the pointer is on in the list has its border on the photo (itemsPointed). An image
    layer has none, and so no button.

    ALIGN lines up those that are selected, two or more, with each other, or spaces three
    or more evenly. The Align in a text's own rows is something else: its lines, within
    the text.

    PAINT HAS NO BUTTON OF ITS OWN HERE: on a paint layer it is New, and anywhere else it
    is in the menu of the Annotations button, which is always in sight, and on Shift+B.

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
    enum Field { Scale, Width, Height, Length, Rotation, FieldCount };

    struct State {
        bool    isLayer = true;         // a pixel layer is selected
        bool    hasSource = true;       // ...of pixels from somewhere: not paint or text
        bool    isPaint = false;        // ...that is only paint
        bool    paintsHere = true;      // paint goes on it, not on a new one above
        bool    pasted = false;         // a pasted or copied layer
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
        double  scale = 100.0;          // % of the photo's pixels
        double  width = 0, height = 0;  // a shape's, photo px; a line's length
        double  rotation = 0.0;         // degrees clockwise
        int     opacity = 100;
        int     edgeStrokes = 0;        // Clean edge: how many strokes there are
        int     edgeStroke = -1;        // ...the selected one, -1 = the whole edge
        int     edgeOpacity = 0;        // ...and its amount, percent
        bool    cutOut = true;          // ...it has an outline: some of it is transparent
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
    /* The paint. The colors painted with before are in the button's popup. Silent. */
    void setPaint(const QColor &color);
    void setCaptionWidth(int w);        // line the sliders up with the tree below
    DrawingPanel *textRows() const { return drawing; }
    ShapePanel *shapeRows() const { return shape; }
    bool showsText() const { return ofText; }   // or a shape: whose shadow it is
    void setLayerName(const QString &name);     // the headers say it; setState too
    void setAllExpanded(bool expand);           // the headers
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
    void edgeStrokeChosen(int i);               // -1 = the whole edge
    void edgeOpacityEdited(int percent);        // the chosen one's
    void edgeStrokeDeleted();
    void shadowEdited(int field, const QVariant &value);        // ShadowEdit::Field
    void toolRequested(int mode);       // LayerTool::Mode; Off = put it down
    void finishRequested(bool cancel);  // as Return, or Esc, on the photo
    /* New: LayerTool::Paint, Text or Shape, and which shape (ShapeEdit::Type) or -1. */
    void newRequested(int tool, int shape);
    void itemsChosen(const QVector<int> &at);                   // from the Select menu
    void itemsPointed(const QVector<int> &at);  // ...the pointer is on them; empty = on none
    void itemsAligned(int how);         // the selected ones; LayerItems::LineUp
    void brushEdited(double size, double feather, double flow);
    void colorEdited(const QColor &color);
    /* Of strokes that are there: a StrokeItems::Field. No value = the color dialog was
       canceled over several colors. */
    void strokesEdited(int field, const QVariant &value);
    void helpRequested();
    void folded();                      // a header was: setState shows it

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    PanelEditor *makeRows();
    GradientHeader *makeHeader(const QString &title, const QString &key);
    void settle();
    void showEdge(const State &st);
    void showPaint(const State &st);
    void editColor(const QColor &color);
    void showSizes(const QVector<Field> &wanted);
    void startNew();
    void showSelectMenu();
    void showAlignMenu();

    PanelEditor    *sourceRow   = nullptr;
    QLineEdit      *sourceEdit  = nullptr;
    BarBtn         *toolsHelp   = nullptr;
    QWidget        *toolsPad    = nullptr;      // balances it, to center the tools
    QPushButton    *newBtn      = nullptr;
    QPushButton    *selectBtn   = nullptr;
    QPushButton    *propertiesBtn = nullptr;    // LayerTool::Move
    QPushButton    *eraserBtn   = nullptr;
    QPushButton    *cleanBtn    = nullptr;
    QPushButton    *alignBtn    = nullptr;
    GradientHeader *paintHeader  = nullptr;
    GradientHeader *textHeader   = nullptr;
    GradientHeader *shapesHeader = nullptr;
    GradientHeader *imageHeader  = nullptr;     // a pasted or baked layer
    /* What is under the headers: the tool buttons with the rows of the tool in hand, a
       text or a shape, and where it sits. */
    QWidget        *toolsBody   = nullptr;
    QWidget        *itemBody    = nullptr;
    QWidget        *placeBody   = nullptr;
    QWidget        *notesBody   = nullptr;      // under no header
    /* Lines between the groups: over the shadow, and over where the layer sits. */
    QWidget        *shadowRule  = nullptr;
    QWidget        *placeRule   = nullptr;
    QLabel         *paintLbl    = nullptr;
    QLabel         *pickLbl     = nullptr;
    QLabel         *itemLbl     = nullptr;
    DrawingPanel   *drawing     = nullptr;
    ShapePanel     *shape       = nullptr;
    PanelEditor    *shadowOn    = nullptr;
    PanelEditor    *shadowRows  = nullptr;
    PanelEditor    *sizeRows    = nullptr;      // Scale to Rotation
    QWidget        *paintRows   = nullptr;
    PanelEditor    *paintColor  = nullptr;
    PanelEditor    *paintOpacity = nullptr;
    ColorSwatch    *colorBtn    = nullptr;
    PanelEditor    *opacityRow  = nullptr;
    PanelEditor    *edgeRows    = nullptr;      // Clean edge's: which part, how much
    QComboBox      *edgePart    = nullptr;
    QPushButton    *edgeDelete  = nullptr;
    PanelEditor    *brushRows   = nullptr;
    QLabel         *toolLbl     = nullptr;      // what the button that is pressed does
    QLabel         *foldedLbl   = nullptr;      // a folded text's note
    QLabel         *problemLbl  = nullptr;
    FinishRow      *brushFinish = nullptr;      // a brush is in hand: [Done]
    FinishRow      *placeFinish = nullptr;      // Properties is on: [Done] [Cancel]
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
    bool            ownLayer    = false;        // the rows are of the selected layer
    bool            paintIsHere = false;        // ...and the paint's too
    bool            populating  = false;
};

#endif // LAYERPANEL_H
