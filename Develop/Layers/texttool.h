#ifndef TEXTTOOL_H
#define TEXTTOOL_H

#include "Develop/Layers/layerdrawing.h"
#include "Develop/Layers/layertransform.h"
#include "Develop/toolcanvas.h"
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
    drag here only says where the caret should go (caretWanted).

    CLICK IN THE TEXT = the caret there, with Shift = select up to there, drag = select,
    double-click = a word. CLICK ANYWHERE ELSE = pressedAway: DevelopProperties picks up
    another text that is there, or starts a new one, and if that put a text under the
    pointer the press goes on in it. Beside the picture none starts: it could not be seen,
    so such a click only finishes the one in hand. Return or Esc puts the tool down (while
    typing they are the box's: a new line, and the same).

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
    bool isDragging() const { return selecting; }

    /* Mouse, in viewport pixels. */
    void press(QPointF at, Qt::KeyboardModifiers mods);
    void move(QPointF at);
    void release();
    void doubleClick(QPointF at);

    bool isOver(QPointF view) const;        // the text, or close enough to mean it
    int  placeAt(QPointF view) const;       // the caret position nearest; -1 = no text

    void paint(QPainter *painter);          // viewport coordinates

signals:
    void caretWanted(int anchor, int position);
    void wordWanted(int position);
    void pressedAway(QPointF photo, bool onPicture);        // photo pixels

private:
    QPointF photoAt(QPointF view) const;
    QPointF viewAt(QPointF em) const;       // a point of the text, in ems, on screen
    QPointF emAt(QPointF view) const;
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
    QTimer blinker;
    bool lit = true;
};

#endif // TEXTTOOL_H
