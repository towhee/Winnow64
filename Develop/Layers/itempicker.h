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
    SELECTING ANNOTATIONS ON THE PHOTO WITH NO TOOL IN HAND: the texts, the shapes and the
    strokes of paint on every layer that shows. "Text and Shapes" under "Layers in Develop"
    in notes/Documentation.md.

    HOVER shows the border of the item under the pointer. CLICK on the border or inside it
    selects that one, with Cmd/Ctrl adds it to the selected ones or takes it out. Where
    borders overlap it is the smallest one, so that what is inside a frame can be reached.

    A STROKE IS HIT ON THE PAINT, not in all of its border: a long one goes round a lot of
    photo that is not its, other strokes among it. Where strokes cross it is the upper one.
    One that is selected can be taken hold of anywhere in its border where nothing else is.

    WHAT IS SELECTED HAS HANDLES (ItemHandles), a text or a shape as in its tool: they size
    it, turn it, and bend a line. Of several each has its own, and a drag changes the one it
    began on. They are on the border, a line's on the line.

    A DRAG THAT BEGINS IN A SELECTED ONE, where a click would be its, MOVES IT, and with it
    all that are selected.

    A CLICK ON A TEXT THAT IS SELECTED, IT ALONE, OPENS IT (drop), and so does a
    double-click on any (open): the Text tool, with the caret there. Not the click that
    selected it.

    WHICHEVER LAYER IS SELECTED, those of the others can be pointed at, clicked and
    double-clicked too. A click selects the layer with the item (clickedElsewhere), and the
    double-click that may follow finds it selected. Until then they have no handles. With
    Cmd/Ctrl the layer stays selected and the item is selected along with what is
    (LayerItems::Layer::selected): it shows its border, without handles, and is moved along.

    A PRESS BESIDE EVERY ITEM IS NOT ITS BUSINESS, and neither is a drag that began on one
    that is not selected: ImageView zooms and pans as if this were not there.

    POINTED AT IN THE SELECT MENU (point), items have the border of selected ones, and no
    others have one: it shows what choosing would select. That is with any tool in hand
    too, when there is nothing here to click, so it goes by a content of its own.

    It holds no recipe and does not decide what is selected: DevelopProperties is told of
    the click (clicked, opened) or the drag (placed, moved) and says what there is now (setContent).
*/
class ItemPicker : public QObject
{
    Q_OBJECT
public:
    explicit ItemPicker(const ToolCanvas &canvas, QObject *parent = nullptr);

    /* The selected layer, and which of its items are selected. An empty content (w = 0)
       is a layer that has none. `others` are the other layers with items. With neither
       this is put away. Paint has to have all its strokes in the recipe (StrokeItems::read):
       those still in the file cannot be selected. */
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
    /* true = on one of those. fresh = this same press has selected it. */
    bool grab(QPointF at, bool fresh = false);
    bool isDragging() const { return drag.isOn(); }
    void dragTo(QPointF at, Qt::KeyboardModifiers mods);
    /* One that did not move is a click. true = it opened a text. */
    bool drop(bool toggle);

    bool open(QPointF at);                  // a double-click; true = on a text

    /* Its place on the selected layer, kElsewhere or more = one of another layer, -1 =
       none. */
    static constexpr int kElsewhere = 1 << 20;
    int  itemAt(QPointF at) const;
    int  textAt(QPointF at) const;          // a text to open there; -1 = none
    bool isOn(QPointF at) const;            // is a press there not the view's?
    void paint(QPainter *painter);          // viewport coordinates

    /* The items at these places on this layer; no places = the menu is on none. The photo's
       size is setContent's. */
    void point(const PixelContent &layer, const QVector<int> &places);
    bool isPointing() const { return !pointed.empty(); }
    void paintPointed(QPainter *painter) const;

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
        PixelContent alone;                         // as if it had the layer to itself
        std::shared_ptr<const LayerDrawing::Drawing> drawing;       // null = a stroke
        QString layer;                              // empty = the selected one
        int place;                                  // on its layer
        StrokeItems::Path path;                     // a stroke's
        bool chosen = false;                        // selected, on another layer
    };
    /* What is on a layer. No name = the selected one. */
    void addItems(std::vector<One> &to, const PixelContent &layer, const QString &name) const;
    Quad quadOf(const One &one) const;              // on screen
    Quad border(const One &one) const;              // a little outside that
    void layOut();
    void layOutOthers();
    bool isSelected(const One &one) const;
    bool isSelected(int index) const;
    const One *oneAt(int index) const;
    bool hasHandles(const One &one) const;
    ItemHandles::Place placeOf(const One &one) const;
    int  handleAt(QPointF at, int *item) const;     // ShapeEdit::Handle
    bool canMove(int index) const;
    bool isOnlyOne(const One &one) const;           // that is selected
    void lookAt(QPointF at);

    ToolCanvas canvas;
    PixelContent content;
    QSizeF frame;                                   // the one items were laid out for
    std::vector<One> items;
    QVector<LayerItems::Layer> others;
    std::vector<One> elsewhere;                     // what is on them
    std::vector<One> pointed;                       // from the Select menu
    QVector<int> selected;
    int hover = -1, pressed = -1;
    int knob = ShapeEdit::None, knobOf = -1;        // the handle under the pointer
    ItemHandles::Drag drag;
    int dragged = -1;                               // whose handle that is
    bool justSelected = false;                      // ...by the press that has hold of it
    QPointF pointer;                                // where it was last, for hover
};

#endif // ITEMPICKER_H
