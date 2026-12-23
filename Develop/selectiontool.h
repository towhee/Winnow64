#ifndef SELECTIONTOOL_H
#define SELECTIONTOOL_H

#include "Develop/selectionmask.h"
#include "Develop/toolcanvas.h"
#include <QCursor>
#include <QObject>

class QKeyEvent;
class QPainter;

/*
    THE LASSO AND THE MARQUEE ON THE CANVAS (Develop/selectionmask.h). A class of its own,
    as LayerTool is: ImageView owns one, hands it the mouse and keys while such a submask
    is open, and lets it paint. It knows the canvas only through ToolCanvas.

    IT HOLDS NO RECIPE. DevelopProperties owns the submask: begin() reads its paramsJson,
    every gesture goes back out as shaped(), and begin() is called again whenever the
    panel rebuilds, which must not disturb an outline or a drag under way (sameSubmask).

    LASSO    drag = draw freehand; letting go closes the outline. Click = go point to
             point: more clicks, or drags, carry on from there until a click on the first
             point, a double-click or Return closes it. Backspace takes back the last
             piece (with none open, the last outline), Esc drops the open one. Each
             outline adds to the submask; with Opt it is cut out of what is there. Drag
             inside an outline = move it (Shift = draw a new one there instead).
    MARQUEE  drag = draw a rectangle, with Shift a square. Drag inside = move (Shift =
             straight), a corner or side = resize (Shift = keep its shape), the round
             handle = turn (Shift = 15 degrees). A drag outside it draws a new one; a
             click there does nothing.

    Opt and Shift+Opt while a gesture starts say what the SUBMASK does to the mask, as for
    every mask tool (opStarted; DevelopProperties::latchMaskOp), except that a Lasso with
    something in it uses Opt to cut, as the Brush uses it to erase.
*/
class SelectionTool : public QObject
{
    Q_OBJECT
public:
    enum Kind { Off, Lasso, Marquee };
    using Canvas = ToolCanvas;

    explicit SelectionTool(const Canvas &canvas, QObject *parent = nullptr);

    void begin(int kind, const QString &paramsJson, bool sameSubmask);
    void end();
    bool isActive() const { return on != Off; }
    /* The mouse button went down on this tool and is still down. */
    bool isDown() const { return down; }
    bool isDragging() const { return down && drag != Nothing; }
    /* A Lasso outline is open: begun and not closed. */
    bool isDrawing() const { return !open.isEmpty(); }
    /* Would Opt cut out of the Lasso, or is an outline being cut now? Then Opt is not the
       submask's Subtract. */
    bool optCuts() const { return on == Lasso && !outlines.isEmpty(); }
    bool isCutting() const { return isDrawing() && openCut; }
    /* H: outlines and handles are not shown, and what is not shown cannot be dragged. */
    void setHidden(bool hide);

    /* Mouse, in viewport pixels. */
    void press(QPointF at, Qt::KeyboardModifiers mods);
    void move(QPointF at, Qt::KeyboardModifiers mods);      // hover, or the drag
    void release();
    void doubleClick(QPointF at, Qt::KeyboardModifiers mods);
    void leave();
    QCursor cursor() const;

    /* wants: would key() use this one? (MW claims it from the global shortcuts first.) */
    bool wants(const QKeyEvent *event) const;
    bool key(QKeyEvent *event);
    /* Edit > Undo: the last piece of an open outline, else the last thing done to the
       Lasso (an outline drawn, moved or removed); in one that was only reopened, its last
       outline, as a Brush gives up its last stroke. A Marquee's changes are History's. */
    bool canUndo() const { return hasPiece() || (on == Lasso && !before.isEmpty()); }
    bool undo();

    QString params() const;
    void paint(QPainter *painter);                          // viewport coordinates
    int handleAt(QPointF at) const;                         // SelectionMask::Handle

signals:
    /* The submask's new paramsJson. done = the gesture is over. */
    void shaped(const QString &params, bool done);
    /* A gesture that shapes the submask began: the modifiers held now say its op. */
    void opStarted();
    /* A Lasso outline was opened, or closed or dropped. */
    void drawing(bool on);

private:
    enum Drag { Nothing, Freehand, MoveOutline, Draw, Handle };

    QPointF photoAt(QPointF view) const;    // photo pixels
    QPointF viewAt(QPointF photo) const;
    QPointF viewOfNorm(QPointF norm) const { return canvas.toView(norm); }
    double photoPerView() const;            // photo pixels to a screen pixel, here
    std::array<QPointF, 4> viewCorners() const;
    int outlineAt(QPointF view) const;      // the topmost one there, -1 none
    bool nearFirst(QPointF view) const;     // on the open outline's first point
    void startOutline(QPointF at, bool cut);
    void addPoint(QPointF at);
    void closeOutline();
    void dropOutline();
    void takeBackPiece();
    void removeLastOutline();
    bool hasPiece() const { return on == Lasso && (isDrawing() || !outlines.isEmpty()); }
    void pressLasso(QPointF at, Qt::KeyboardModifiers mods);
    void pressMarquee(QPointF at);
    void paintLasso(QPainter *painter) const;
    void paintMarquee(QPainter *painter) const;

    Canvas canvas;
    Kind on = Off;
    bool hidden = false;

    bool down = false;
    Drag drag = Nothing;
    QPointF pressedAt;              // view px
    bool moved = false;             // the pointer has left the press by more than a click
    QPointF pointer;
    bool pointerIn = false;

    /* Lasso */
    QVector<SelectionMask::Outline> outlines;
    QVector<QVector<SelectionMask::Outline>> before;    // each change, while it is open
    QPolygonF open;                 // the outline being drawn, normalized
    QVector<int> pieces;            // where each click or drag began in it
    bool openCut = false;
    bool openByDrag = false;        // its first press may yet be the whole outline
    QPointF lastPt;                 // view px of the last point kept
    int grabbedOutline = -1, hoverOutline = -1;
    QPolygonF grabbedPts;
    /* A held key's repeats belong to the press that started them, and Backspace once the
       last outline has gone does nothing: both would otherwise reach the global
       shortcuts, where Backspace deletes the photo. */
    int heldKey = 0;
    bool guardDelete = false;

    /* Marquee */
    /* Kept normalized, and read in the photo's pixels as they are now: the frame's size
       changes under an open tool, from the preview's to the developed photo's. */
    SelectionMask::Box normBox, normGrabbed;
    SelectionMask::Box inPhoto(const SelectionMask::Box &norm) const;
    SelectionMask::Box box() const { return inPhoto(normBox); }
    void setBox(const SelectionMask::Box &photo);
    int handle = SelectionMask::None, hover = SelectionMask::None;
};

#endif // SELECTIONTOOL_H
