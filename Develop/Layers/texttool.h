#ifndef TEXTTOOL_H
#define TEXTTOOL_H

#include "Develop/Layers/layerdrawing.h"
#include "Develop/Layers/itemhandles.h"
#include "Develop/toolcanvas.h"
#include <QCursor>
#include <QObject>
#include <QTimer>

class QKeyEvent;
class QPainter;

/*
    TYPING ON THE PHOTO: the Text tool's part of the canvas. LayerTool owns it and hands it
    everything while the Text tool is on. "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md.

    IT TAKES NO TYPING. The keys go to the Text box in the Layer panel (TextBox), and this
    draws that box's caret and selection where the letters are on the photo. A click or a
    drag in the text only says where the caret should go (caretWanted).

    THE HANDLES round the text (ItemHandles) size it and turn it, once there are letters:
    `placed`. In the letters' own box the press is always the caret's, or a small text
    could not be clicked at its ends.

    CLICK IN THE TEXT = the caret there, with Shift = select up to there, drag = select,
    double-click = a word. CLICK ANYWHERE ELSE = pressedAway: DevelopProperties puts the
    tool down and selects another text that is there, or starts a new one. Beside the
    picture none starts: it could not be seen, so such a click only finishes the one in
    hand. Return puts the tool down, and Esc cancels what was typed (while typing they are
    the box's: a new line, and the same; Cmd+Return is then what puts it down).

    It has the text in hand as if that had the layer to itself (LayerItems::alone). It may
    be one that is not there yet: a content whose text is empty has a caret, at the place
    it will start, and one with no drawing has none.
*/
class TextTool : public QObject
{
    Q_OBJECT
public:
    explicit TextTool(const ToolCanvas &canvas, QObject *parent = nullptr);

    void begin(const PixelContent &content);
    void end();
    void setContent(const PixelContent &content);
    /* The Text box's: positions in the text, and whether it has the keys. */
    void setCaret(int anchor, int position, bool typing);
    bool isActive() const { return on; }
    bool isDragging() const { return selecting || drag.isOn(); }

    /* Mouse, in viewport pixels. */
    void press(QPointF at, Qt::KeyboardModifiers mods);
    void move(QPointF at, Qt::KeyboardModifiers mods);
    void release();
    void leave();
    void doubleClick(QPointF at);
    QCursor cursor() const;

    bool isOver(QPointF view) const;        // the text, or close enough to mean it
    int  placeAt(QPointF view) const;       // the caret position nearest; -1 = no text
    int  handleAt(QPointF view) const;      // ShapeEdit::Handle

    void paint(QPainter *painter);          // viewport coordinates

signals:
    void caretWanted(int anchor, int position);
    void wordWanted(int position);
    void pressedAway(QPointF photo, bool onPicture);        // photo pixels
    /* Sized or turned. done = the drag is over (one undo step). */
    void placed(const PixelContent &content, bool done);

private:
    QPointF photoAt(QPointF view) const;
    QPointF viewAt(QPointF em) const;       // a point of the text, in ems, on screen
    QPointF emAt(QPointF view) const;
    ItemHandles::Quad quadOf(const QRectF &ems) const;      // on screen
    ItemHandles::Quad box() const;          // what the handles are on, a little outside
    bool hasHandles() const;
    void take(const PixelContent &content);
    void blink();

    ToolCanvas canvas;
    bool on = false;
    PixelContent content;
    QString shown;                          // the drawing the next two were made from
    std::shared_ptr<const LayerDrawing::Drawing> text;
    LayerDrawing::Carets carets;

    int  anchor = 0, position = 0;
    bool typing = false;
    bool selecting = false;
    int  grabbed = 0;                       // the position the drag began at
    ItemHandles::Drag drag;                 // of a handle
    int  hover = ShapeEdit::None;
    QPointF pointer;
    QTimer blinker;
    bool lit = true;
};

#endif // TEXTTOOL_H
