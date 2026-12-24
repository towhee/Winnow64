#ifndef SHAPETOOL_H
#define SHAPETOOL_H

#include "Develop/Layers/shapeedit.h"
#include "Develop/toolcanvas.h"
#include <QCursor>
#include <QObject>

class QPainter;

/*
    THE SHAPE TOOL ON THE CANVAS: rectangles, ellipses, lines and arrows. "Text and
    Shapes" under "Layers in Develop" in notes/Documentation.md. LayerTool has one, as it
    has the TextTool, and hands it the mouse and keys while it is on.

    IT HOLDS NO RECIPE. It is given the shape in hand, as if that had the layer to itself
    (LayerItems::alone), or one with nothing drawn yet that says what the next is to look
    like (ShapeEdit::freshLike), and every gesture goes out as `shaped`. fresh = it is a
    new one: at the first of them DevelopProperties adds it to the selected layer, or makes
    one for it.

    DRAG = draw a new shape, just like the one selected. Shift = a square or a circle, or
        a line in steps of 45 degrees; Opt = from the middle.
    THE SELECTED ONE has handles: drag inside = move, a corner or side = size, the round
        one = turn. A line has its two ends, and a handle in the middle that bends it.
        Shift = straight, in proportion, 15 or 45 degrees, or bent evenly; Opt while
        sizing = about the middle. One that is not filled is taken hold of by its outline,
        so that something can be drawn inside a frame.
    CLICK = `clicked`: DevelopProperties selects the shape that is there, or none.
    KEYS  Arrows nudge it one photo pixel, ten with Shift. Delete or Backspace deletes it,
        and is the tool's even with none selected: it must not delete the photo.
*/
class ShapeTool : public QObject
{
    Q_OBJECT
public:
    explicit ShapeTool(const ToolCanvas &canvas, QObject *parent = nullptr);

    void begin(const PixelContent &content);
    void end();
    void setContent(const PixelContent &content);
    bool isActive() const { return on; }
    bool isDragging() const { return down; }

    /* Mouse, in viewport pixels. */
    void press(QPointF at);
    void move(QPointF at, Qt::KeyboardModifiers mods);
    void release();
    void leave();
    QCursor cursor() const;

    bool wants(int key) const;
    void key(int key, bool shift, bool repeat);

    void paint(QPainter *painter);          // viewport coordinates
    int handleAt(QPointF view) const;       // ShapeEdit::Handle

signals:
    /* What it is now, or the new one. done = the gesture is over (one undo step). */
    void shaped(const PixelContent &content, bool fresh, bool done);
    void clicked(QPointF photo, double reach);              // photo pixels
    void deleteWanted();                                    // there may be none

private:
    bool hasShape() const { return shape && ShapeEdit::isDrawn(*shape); }
    QPointF photoAt(QPointF view) const;
    QPointF viewAt(QPointF photo) const;
    double photoPerPixel(QPointF view) const;
    std::array<QPointF, 4> viewCorners() const;
    struct ViewLine { QPointF from, to, middle; bool room; };   // room for the middle one
    ViewLine viewLine() const;
    void read();

    ToolCanvas canvas;
    bool on = false;
    PixelContent content;
    QString shown;                          // the drawing `shape` was made from
    std::shared_ptr<const LayerDrawing::Drawing> shape;

    bool down = false, moved = false, drawing = false;
    int  handle = ShapeEdit::None, hover = ShapeEdit::None;
    PixelContent grabbed;                   // as it was at the press
    std::shared_ptr<const LayerDrawing::Drawing> grabbedShape;
    QPointF pressedAt;
};

#endif // SHAPETOOL_H
