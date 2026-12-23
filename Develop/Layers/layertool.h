#ifndef LAYERTOOL_H
#define LAYERTOOL_H

#include "Develop/Layers/layertransform.h"
#include <QCursor>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <functional>

class QKeyEvent;
class QPainter;

/*
    THE LAYER TOOLS ON THE CANVAS: Move (place, scale and turn a pixel layer by handles)
    and Eraser. "Layers in Develop" in notes/Documentation.md.

    A class of its own rather than more branches in ImageView. The view owns one, hands it
    the mouse, keys and wheel while it is on, and lets it paint last. It knows the canvas
    only through Canvas, so tst_layers drives it without a window.

    IT HOLDS NO RECIPE. DevelopProperties owns the layer: begin() copies its placement in,
    every gesture goes back out as a signal, and setContent() follows whatever the panel,
    undo or a History step does to the layer meanwhile.

    MOVE  drag inside = move, a corner = scale, the round handle (or just outside a corner)
          = turn. Shift = straight / 15 degrees, Opt while scaling = about the center.
          Arrows nudge one photo pixel, ten with Shift. Return keeps, Esc puts the layer
          back where it was when the tool was picked up.
    ERASE drag = erase, with Opt = bring back. [ ] or the wheel = size, with Shift =
          feather. Return or Esc puts the eraser down; what was erased stays (undo it).
*/
class LayerTool : public QObject
{
    Q_OBJECT
public:
    enum Mode { Off, Move, Erase };

    struct Canvas {
        /* Normalized photo coordinates (oriented, uncropped: the masks' space) to
           viewport pixels and back. */
        std::function<QPointF(QPointF)> toView;
        std::function<QPointF(QPointF)> toNorm;
        std::function<QSizeF()>         frame;      // the full-size oriented photo, px
        std::function<void()>           update;     // repaint the overlay
    };

    explicit LayerTool(const Canvas &canvas, QObject *parent = nullptr);

    void begin(int mode, const PixelContent &content);
    void end();
    /* The layer changed under the tool (a panel field, undo, another layer). A gesture in
       flight keeps going from its own start. */
    void setContent(const PixelContent &content);
    Mode mode() const { return on; }
    bool isActive() const { return on != Off; }
    bool isDragging() const { return drag != LayerTransform::None || erasing; }

    /* The eraser: diameter as a percentage of the photo's long edge, feather and flow 0
       to 100. Silent; the canvas's own changes go out as brushChanged. */
    void setBrush(double size, double feather, double flow);
    double brushSize() const { return size; }
    double brushFeather() const { return feather; }

    /* Mouse, in viewport pixels. */
    void press(QPointF at, Qt::KeyboardModifiers mods);
    void move(QPointF at, Qt::KeyboardModifiers mods);      // hover, or the drag
    void release();
    void leave();                                           // the pointer left the view
    bool wheel(double delta, Qt::KeyboardModifiers mods);   // true = used
    QCursor cursor() const;

    /* wants: would key() use this one? (MW claims it from the global shortcuts first.) */
    bool wants(const QKeyEvent *event) const;
    bool key(QKeyEvent *event);

    void paint(QPainter *painter);                          // viewport coordinates
    int handleAt(QPointF at) const;                         // LayerTransform::Handle

signals:
    /* Move: the layer's new placement. done = the gesture is over (one undo step). */
    void placed(const PixelContent &content, bool done);
    /* Erase: the stroke so far, in the format a layer stores (BrushStamp's). */
    void stroked(const QJsonObject &stroke, bool done);
    void brushChanged(double size, double feather);
    /* The tool was put down. revert = Esc in Move: back to where the layer started. */
    void finished(bool revert, const PixelContent &start);

private:
    QPointF photoAt(QPointF view) const;    // photo pixels
    QPointF viewAt(QPointF photo) const;
    std::array<QPointF, 4> viewCorners() const;
    QPointF rotateHandle(const std::array<QPointF, 4> &q) const;
    void emitStroke(bool done);
    void changeBrush(double newSize, double newFeather);

    Canvas canvas;
    Mode on = Off;
    PixelContent content;           // where the layer is now
    PixelContent start;             // where it was when the tool was picked up

    int drag = LayerTransform::None;
    PixelContent grabbed;           // where it was at the press
    QPointF grabAt;                 // photo px at the press
    bool dragMoved = false;
    int hover = LayerTransform::None;

    double size = 5.0, feather = 40.0, flow = 100.0;
    bool erasing = false, restoring = false;
    QJsonArray strokePts;
    QPointF lastPt;                 // view px of the last point kept
    QPointF pointer;
    bool pointerIn = false;
};

#endif // LAYERTOOL_H
