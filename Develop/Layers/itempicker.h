#ifndef ITEMPICKER_H
#define ITEMPICKER_H

#include "Develop/Layers/itemhandles.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/toolcanvas.h"
#include <QCursor>
#include <QObject>
#include <QVector>
#include <array>
#include <vector>

class QPainter;

/*
    SELECTING ANNOTATIONS ON THE PHOTO WITH NO TOOL IN HAND: the texts or shapes of the
    selected layer, or the paint of a paint layer, which is one item. "Text and Shapes" under
    "Layers in Develop" in notes/Documentation.md.

    HOVER shows the border of the item under the pointer. CLICK on the border or inside it
    selects that one, with Cmd/Ctrl adds it to the selected ones or takes it out. Where
    borders overlap it is the smallest one, so that what is inside a frame can be reached.

    A SELECTED TEXT OR SHAPE HAS HANDLES (ItemHandles), as in its tool: they size it, turn
    it, and bend a line. Of several each has its own, and a drag changes the one it began
    on. They are on the border, a line's on the line. Paint has none.

    A DRAG THAT BEGINS IN A SELECTED ONE, where a click would be its, MOVES IT, and with it
    all that are selected. Paint is not moved.

    A DOUBLE-CLICK ON A TEXT OPENS IT (open): the Text tool, with the caret there.

    THE TEXTS OF THE OTHER LAYERS THAT SHOW are here too, to be pointed at, clicked and
    double-clicked, whichever layer is selected. A click selects the layer with the text
    (clickedElsewhere), and the double-click that may follow finds it selected. Not their
    shapes and paint: a frame round the photo would take every click that should zoom.

    A PRESS BESIDE EVERY ITEM IS NOT ITS BUSINESS, and neither is a drag that began on one
    that is not selected: ImageView zooms and pans as if this were not there.

    It holds no recipe and does not decide what is selected: DevelopProperties is told of
    the click (clicked, opened) or the drag (placed, moved) and says what there is now (setContent).
*/
class ItemPicker : public QObject
{
    Q_OBJECT
public:
    explicit ItemPicker(const ToolCanvas &canvas, QObject *parent = nullptr);

    /* The selected layer, and which of its items are selected. An empty content (w = 0)
       is a layer that has none. `others` are the other layers with text. With neither
       this is put away. */
    void setContent(const PixelContent &content, const QVector<int> &selected,
                    const QVector<LayerItems::Layer> &others = {});
    bool isActive() const { return !items.empty() || !elsewhere.empty(); }

    /* Mouse, in viewport pixels. */
    void hoverAt(QPointF at);
    void leave();
    bool isOver() const                     // an item, or a handle
    {
        return hover >= 0 || knob != ShapeEdit::None || drag.isOn();
    }
    QCursor cursor() const;                 // while isOver
    bool press(QPointF at);                 // true = on an item
    bool isPressed() const { return pressed >= 0; }
    void release(QPointF at, bool toggle);  // selects, when it is still on that item
    void cancel() { pressed = -1; }         // it was a drag

    /* The drag of a handle or of what is selected, asked for before press. */
    bool grab(QPointF at);                  // true = on one of those
    bool isDragging() const { return drag.isOn(); }
    void dragTo(QPointF at, Qt::KeyboardModifiers mods);
    void drop(bool toggle);                 // one that did not move is a click

    bool open(QPointF at);                  // a double-click; true = on a text

    /* Its place on the selected layer, kElsewhere or more = a text of another one, -1 =
       none. */
    static constexpr int kElsewhere = 1 << 20;
    int  itemAt(QPointF at) const;
    int  textAt(QPointF at) const;          // a text to open there; -1 = none
    bool isOn(QPointF at) const;            // is a press there not the view's?
    void paint(QPainter *painter);          // viewport coordinates

signals:
    void clicked(int item, bool toggle);
    void clickedElsewhere(const QString &layer, int item, bool toggle);
    /* A text, to change its words. No layer = the selected one. */
    void opened(const QString &layer, int item);
    /* The item as it is now, on a layer of its own (LayerItems). done = the drag is over
       (one undo step). */
    void placed(int item, const PixelContent &one, bool done);
    /* The selected ones, this far from where they were at `grabbed`, in photo pixels. */
    void moved(QPointF by, bool done);
    void grabbed();                         // a drag may follow, or it is a click

private:
    using Quad = std::array<QPointF, 4>;
    struct One {
        int index;                                  // see itemAt
        Quad corners;                               // in photo pixels
        PixelContent alone;                         // a text or shape, on its own
        std::shared_ptr<const LayerDrawing::Drawing> drawing;       // null = paint
        QString layer;                              // empty = the selected one
        int place;                                  // on its layer
    };
    void addDrawn(std::vector<One> &to, const PixelContent &layer, const QString &name) const;
    Quad quadOf(const One &one) const;              // on screen
    Quad border(const One &one) const;              // a little outside that
    void layOut();
    void layOutOthers();
    const One *oneAt(int index) const;
    bool hasHandles(const One &one) const;
    ItemHandles::Place placeOf(const One &one) const;
    int  handleAt(QPointF at, int *item) const;     // ShapeEdit::Handle
    bool canMove(int index) const;
    void lookAt(QPointF at);

    ToolCanvas canvas;
    PixelContent content;
    QSizeF frame;                                   // the one items were laid out for
    std::vector<One> items;
    QVector<LayerItems::Layer> others;
    std::vector<One> elsewhere;                     // their texts
    QVector<int> selected;
    int hover = -1, pressed = -1;
    int knob = ShapeEdit::None, knobOf = -1;        // the handle under the pointer
    ItemHandles::Drag drag;
    int dragged = -1;                               // whose handle that is
    QPointF pointer;                                // where it was last, for hover
};

#endif // ITEMPICKER_H
