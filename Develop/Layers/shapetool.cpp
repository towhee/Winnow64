#include "Develop/Layers/shapetool.h"
#include "Main/global.h"
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

using namespace LayerTransform;

namespace {

/* Viewport pixels: how close to an outline or a line is on it. */
constexpr double kEdgeReach = 7.0;

} // namespace

ShapeTool::ShapeTool(const ToolCanvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas)
{
}

void ShapeTool::begin(const PixelContent &c)
{
    if (G::isLogger) G::log("ShapeTool::begin");
    on = true;
    down = moved = drawing = false;
    handle = hover = ShapeEdit::None;
    setContent(c);
}

void ShapeTool::end()
{
    if (!on) return;
    if (G::isLogger) G::log("ShapeTool::end");
    on = down = moved = drawing = false;
    setOthers({});
    canvas.update();
}

void ShapeTool::setContent(const PixelContent &c)
{
    if (down && moved) return;              // the gesture in flight owns it
    content = c;
    read();
    if (on) canvas.update();
}

void ShapeTool::setOthers(const QVector<Other> &now)
{
    if (now == others) return;
    others = now;
    otherShapes.clear();
    for (const Other &o : others) {
        auto d = LayerDrawing::Read(o.content.drawing);
        otherShapes << (d && ShapeEdit::isShape(*d) && ShapeEdit::isDrawn(*d) ? d : nullptr);
    }
    hoverOther = -1;
    if (on) canvas.update();
}

void ShapeTool::read()
{
    if (shown == content.drawing) return;
    shown = content.drawing;
    shape = shown.isEmpty() ? nullptr : LayerDrawing::Read(shown);
    if (shape && !ShapeEdit::isShape(*shape)) shape = nullptr;
}

/* ---- Coordinates ---- */

QPointF ShapeTool::photoAt(QPointF view) const { return ToolBox::photoAt(canvas, view); }

QPointF ShapeTool::viewAt(QPointF photo) const { return ToolBox::viewAt(canvas, photo); }

double ShapeTool::photoPerPixel(QPointF view) const
{
    return ToolBox::photoPerPixel(canvas, view);
}

/* On the shape's own corners, without its outline: that is what the handles size. */
ItemHandles::Place ShapeTool::placeOf(const PixelContent &c, const Drawing &d) const
{
    if (d.kind == LayerDrawing::Kind::Line) return ItemHandles::ofLine(c, d, canvas);
    const QTransform t = ShapeEdit::toPhoto(c, canvas.frame());
    return ItemHandles::ofBox({viewAt(t.map(d.box.topLeft())), viewAt(t.map(d.box.topRight())),
                               viewAt(t.map(d.box.bottomRight())),
                               viewAt(t.map(d.box.bottomLeft()))});
}

int ShapeTool::handleAt(QPointF at) const
{
    if (!on || !hasShape() || canvas.frame().isEmpty()) return ShapeEdit::None;
    return handleOf(content, *shape, at);
}

int ShapeTool::otherAt(QPointF at, int *handleThere) const
{
    /* Which of the others has the pointer: when it is on a handle of theirs, or on one of
       them and not on the one in hand. The upper ones first. */
    const int own = handleAt(at);
    if (!on || canvas.frame().isEmpty() ||
        (own != ShapeEdit::None && own != ShapeEdit::Inside))
        return -1;
    int inside = -1;
    for (int i = int(others.size()) - 1; i >= 0; --i) {
        if (!otherShapes.at(i)) continue;
        const int h = handleOf(others.at(i).content, *otherShapes.at(i), at);
        if (h == ShapeEdit::None) continue;
        if (h != ShapeEdit::Inside) {
            *handleThere = h;
            return i;
        }
        if (inside < 0) inside = i;
    }
    if (own == ShapeEdit::Inside || inside < 0) return -1;
    *handleThere = ShapeEdit::Inside;
    return inside;
}

int ShapeTool::handleOf(const PixelContent &c, const Drawing &d, QPointF at) const
{
    /* Handles first: on a shape a few pixels across they cover its inside. */
    const int best = ItemHandles::at(placeOf(c, d), at);
    if (best != ShapeEdit::None) return best;
    return ShapeEdit::isOn(c, d, photoAt(at), kEdgeReach * photoPerPixel(at),
                           canvas.frame()) ? int(ShapeEdit::Inside) : int(ShapeEdit::None);
}

QCursor ShapeTool::cursor() const
{
    const int h = down ? handle : hover;
    if (h == ShapeEdit::None || drawing) return Qt::CrossCursor;
    if (h == ShapeEdit::Inside) return Qt::SizeAllCursor;
    const bool other = !down && hoverOther >= 0 && otherShapes.at(hoverOther);
    if (!other && !hasShape()) return Qt::CrossCursor;
    return ItemHandles::cursor(other ? placeOf(others.at(hoverOther).content,
                                               *otherShapes.at(hoverOther))
                                     : placeOf(content, *shape), h, down);
}

/* ---- Mouse ---- */

void ShapeTool::press(QPointF at)
{
    if (!on || !shape || canvas.frame().isEmpty()) return;
    int there = ShapeEdit::None;
    if (const int i = otherAt(at, &there); i >= 0)
        emit takeWanted(others.at(i).at);           // setContent comes before it returns
    hoverOther = -1;
    pressedAt = at;
    down = true;
    moved = drawing = false;
    handle = handleAt(at);
    grabbed = content;
    grabbedShape = shape;
    canvas.update();
}

void ShapeTool::move(QPointF at, Qt::KeyboardModifiers mods)
{
    if (!on) return;
    if (!down) {
        int there = ShapeEdit::None;
        hoverOther = otherAt(at, &there);
        hover = hoverOther >= 0 ? there : handleAt(at);
        canvas.update();
        return;
    }
    if (!moved) {
        if (QLineF(at, pressedAt).length() < ItemHandles::kClickSlop) return;
        moved = true;
        drawing = handle == ShapeEdit::None;
        if (drawing) {
            grabbed = ShapeEdit::freshLike(grabbed, *grabbedShape, canvas.frame());
            grabbedShape = LayerDrawing::Read(grabbed.drawing);
        }
    }
    if (!grabbedShape) return;
    const QSizeF frame = canvas.frame();
    const LayerDrawing::Drawing &d = *grabbedShape;
    const bool line = d.kind == LayerDrawing::Kind::Line;
    const bool shift = mods & Qt::ShiftModifier, opt = mods & Qt::AltModifier;
    const QPointF from = photoAt(pressedAt), to = photoAt(at);
    const QPointF across = ToolBox::across(canvas, pressedAt);

    PixelContent c = grabbed;
    if (drawing && line) {
        const QPointF end = shift ? ShapeEdit::snapped(from, to, across) : to;
        c = ShapeEdit::lineTo(grabbed, d, opt ? from * 2.0 - end : from, end, frame);
    }
    else if (drawing)
        c = ShapeEdit::drawnBox(grabbed, d, from, to, across, shift, opt, frame);
    else if (handle == ShapeEdit::Inside)
        c = LayerTransform::moved(grabbed, to - from, shift, frame);
    else c = ItemHandles::pulled(grabbed, handle, QRectF(), pressedAt, at, mods, canvas);
    if (c != content) {
        content = c;
        read();
        emit shaped(content, drawing, false);
    }
    canvas.update();
}

void ShapeTool::release()
{
    if (!down) return;
    const bool wasMoved = moved, wasDrawing = drawing;
    down = moved = drawing = false;
    if (wasMoved) {
        if (wasDrawing || content != grabbed) emit shaped(content, wasDrawing, true);
    }
    else emit clicked(photoAt(pressedAt), kEdgeReach * photoPerPixel(pressedAt));
    hover = ShapeEdit::None;                        // until the pointer moves again
    hoverOther = -1;
    canvas.update();
}

void ShapeTool::leave()
{
    hover = ShapeEdit::None;
    hoverOther = -1;
}

/* ---- Keys ---- */

bool ShapeTool::wants(int k) const
{
    if (!on) return false;
    if (k == Qt::Key_Delete || k == Qt::Key_Backspace) return true;
    return hasShape() && (k == Qt::Key_Left || k == Qt::Key_Right || k == Qt::Key_Up ||
                          k == Qt::Key_Down);
}

void ShapeTool::key(int k, bool shift, bool repeat)
{
    if (!wants(k) || down) return;
    if (k == Qt::Key_Delete || k == Qt::Key_Backspace) {
        if (!repeat) emit deleteWanted();
        return;
    }
    const double step = shift ? 10.0 : 1.0;
    const QPointF d = k == Qt::Key_Left  ? QPointF(-step, 0)
                    : k == Qt::Key_Right ? QPointF(step, 0)
                    : k == Qt::Key_Up    ? QPointF(0, -step) : QPointF(0, step);
    if (!others.isEmpty()) {
        emit nudged(d);
        return;
    }
    const PixelContent c = LayerTransform::moved(content, d, false, canvas.frame());
    if (c == content) return;
    content = c;
    emit shaped(content, false, true);
    canvas.update();
}

/* ---- Drawing ---- */

void ShapeTool::paint(QPainter *p)
{
    if (!on || canvas.frame().isEmpty()) return;
    for (int i = 0; i < int(others.size()); ++i)
        if (otherShapes.at(i))
            paintOne(p, others.at(i).content, *otherShapes.at(i),
                     !down && i == hoverOther ? hover : int(ShapeEdit::None));
    if (hasShape())
        paintOne(p, content, *shape,
                 down ? handle : hoverOther < 0 ? hover : int(ShapeEdit::None));
}

void ShapeTool::paintOne(QPainter *p, const PixelContent &c, const Drawing &d, int lit) const
{
    /* Dark under light, as LayerTool draws everything. */
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    auto both = [p](auto draw) {
        p->setPen(QPen(QColor(0, 0, 0, 150), 3.0));
        draw();
        p->setPen(QPen(QColor(255, 255, 255, 235), 1.2));
        draw();
    };
    const ItemHandles::Place at = placeOf(c, d);
    if (at.line) {
        QPainterPath way(at.from);
        way.quadTo(viewAt(ShapeEdit::toPhoto(c, canvas.frame())
                              .map(LayerDrawing::Bow(d).pull)), at.to);
        both([&] { p->drawPath(way); });
    }
    else {
        const QPolygonF box{QList<QPointF>{at.box[0], at.box[1], at.box[2], at.box[3]}};
        both([&] { p->drawPolygon(box); });
    }
    if (!drawing) ItemHandles::paint(p, at, lit);
    p->restore();
}
