#ifndef SHAPETOOL_H
#define SHAPETOOL_H

#include "Develop/Layers/shapeedit.h"
#include "Develop/toolcanvas.h"
#include <QCursor>
#include <QObject>
#include <QVector>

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
    SEVERAL SELECTED: each has its handles (setOthers). A press on another one's takes
        that one in hand first (takeWanted), so a drag changes the one it began on. The
        arrow keys and Delete are for them all.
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
    /* The others that are selected with the one in hand, each as on a layer of its own,
       and their places on the layer. */
    struct Other {
        int at;
        PixelContent content;
        bool operator==(const Other &o) const { return at == o.at && content == o.content; }
    };
    void setOthers(const QVector<Other> &now);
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
    int handleAt(QPointF view) const;       // ShapeEdit::Handle, of the one in hand

signals:
    /* What it is now, or the new one. done = the gesture is over (one undo step). */
    void shaped(const PixelContent &content, bool fresh, bool done);
    void clicked(QPointF photo, double reach);              // photo pixels
    void deleteWanted();                                    // there may be none
    void takeWanted(int at);                                // one of the others
    void nudged(QPointF by);                                // all of them, photo pixels

private:
    using Drawing = LayerDrawing::Drawing;
    bool hasShape() const { return shape && ShapeEdit::isDrawn(*shape); }
    QPointF photoAt(QPointF view) const;
    QPointF viewAt(QPointF photo) const;
    double photoPerPixel(QPointF view) const;
    std::array<QPointF, 4> viewCorners(const PixelContent &c, const Drawing &d) const;
    struct ViewLine { QPointF from, to, middle; bool room; };   // room for the middle one
    ViewLine viewLine(const PixelContent &c, const Drawing &d) const;
    int handleOf(const PixelContent &c, const Drawing &d, QPointF view) const;
    int otherAt(QPointF view, int *handle) const;           // -1 = none of them
    void paintOne(QPainter *p, const PixelContent &c, const Drawing &d, int lit) const;
    void read();

    ToolCanvas canvas;
    bool on = false;
    PixelContent content;
    QString shown;                          // the drawing `shape` was made from
    std::shared_ptr<const LayerDrawing::Drawing> shape;
    QVector<Other> others;
    QVector<std::shared_ptr<const LayerDrawing::Drawing>> otherShapes;

    bool down = false, moved = false, drawing = false;
    int  handle = ShapeEdit::None, hover = ShapeEdit::None;
    int  hoverOther = -1;                   // whose handle `hover` is; -1 = in hand
    PixelContent grabbed;                   // as it was at the press
    std::shared_ptr<const LayerDrawing::Drawing> grabbedShape;
    QPointF pressedAt;
};

#endif // SHAPETOOL_H
