#ifndef ITEMPICKER_H
#define ITEMPICKER_H

#include "Develop/Layers/texthandles.h"
#include "Develop/toolcanvas.h"
#include <QCursor>
#include <QObject>
#include <QVector>
#include <array>
#include <vector>

class QPainter;

/*
    SELECTING ON THE PHOTO WITH NO TOOL IN HAND: the texts or shapes of the selected
    layer, or the paint of a paint layer, which is one item. "Text and Shapes" under
    "Layers in Develop" in notes/Documentation.md.

    HOVER shows the border of the item under the pointer. CLICK on the border or inside it
    selects that one, with Cmd/Ctrl adds it to the selected ones or takes it out. Where
    borders overlap it is the smallest one, so that what is inside a frame can be reached.

    A SELECTED TEXT HAS HANDLES (TextHandles): a corner sizes it, the round one turns it.
    Of several each has its own, and a drag changes the one it began on. Shapes have theirs
    in the Shape tool.

    A PRESS BESIDE EVERY ITEM IS NOT ITS BUSINESS, and neither is a drag that began on
    one and not on a handle: ImageView zooms and pans as if this were not there.

    It holds no recipe and does not decide what is selected: DevelopProperties is told of
    the click (clicked) or the drag (placed) and says what there is now (setContent).
*/
class ItemPicker : public QObject
{
    Q_OBJECT
public:
    explicit ItemPicker(const ToolCanvas &canvas, QObject *parent = nullptr);

    /* The selected layer, and which of its items are selected. An empty content (w = 0)
       is a layer that has none, and puts this away. */
    void setContent(const PixelContent &content, const QVector<int> &selected);
    bool isActive() const { return !items.empty(); }

    /* Mouse, in viewport pixels. */
    void hoverAt(QPointF at);
    void leave();
    bool isOver() const                     // an item, or a handle
    {
        return hover >= 0 || knob != LayerTransform::None || drag.isOn();
    }
    QCursor cursor() const;                 // while isOver
    bool press(QPointF at);                 // true = on an item
    bool isPressed() const { return pressed >= 0; }
    void release(QPointF at, bool toggle);  // selects, when it is still on that item
    void cancel() { pressed = -1; }         // it was a drag

    /* A handle's drag, asked for before press. */
    bool grab(QPointF at);                  // true = on a handle
    bool isDragging() const { return drag.isOn(); }
    void dragTo(QPointF at, Qt::KeyboardModifiers mods);
    void drop(bool toggle);                 // one that did not move is a click

    int  itemAt(QPointF at) const;          // -1 = none
    void paint(QPainter *painter);          // viewport coordinates

signals:
    void clicked(int item, bool toggle);
    /* The text as it is now, on a layer of its own (LayerItems). done = the drag is over
       (one undo step). */
    void placed(int item, const PixelContent &one, bool done);

private:
    using Quad = std::array<QPointF, 4>;
    struct One {
        int index;
        Quad corners;                               // in photo pixels
        PixelContent alone;                         // a text or shape, on its own
        QRectF letters;                             // a text's, in ems; else empty
    };
    Quad border(const One &one) const;              // on screen, a little outside it
    void layOut();
    const One *oneAt(int index) const;
    int  handleAt(QPointF at, int *item) const;     // LayerTransform::Handle
    void lookAt(QPointF at);
    QPointF photoAt(QPointF view) const;

    ToolCanvas canvas;
    PixelContent content;
    QSizeF frame;                                   // the one items were laid out for
    std::vector<One> items;
    QVector<int> selected;
    int hover = -1, pressed = -1;
    int knob = LayerTransform::None, knobOf = -1;   // the handle under the pointer
    TextHandles::Drag drag;
    int dragged = -1;                               // whose handle that is
    QPointF pointer;                                // where it was last, for hover
};

#endif // ITEMPICKER_H
