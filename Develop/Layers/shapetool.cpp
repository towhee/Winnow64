#include "Develop/Layers/shapetool.h"
#include "Main/global.h"
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

using namespace LayerTransform;

namespace {

/* Viewport pixels. */
constexpr double kReach = 11.0;             // how close to a handle grabs it
constexpr double kEdgeReach = 7.0;          // ...and to an outline or a line
constexpr double kHandleHalf = 4.5;
constexpr double kClickSlop = 4.0;          // less than this is a click
constexpr double kSideRoom = 44.0;          // a side this long has a handle of its own
constexpr double kStraight = 4.0;           // a line bent less than this is straight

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

QPointF ShapeTool::photoAt(QPointF view) const
{
    const QPointF n = canvas.toNorm(view);
    const QSizeF f = canvas.frame();
    return QPointF(n.x() * f.width(), n.y() * f.height());
}

QPointF ShapeTool::viewAt(QPointF photo) const
{
    const QSizeF f = canvas.frame();
    if (f.isEmpty()) return QPointF();
    return canvas.toView(QPointF(photo.x() / f.width(), photo.y() / f.height()));
}

double ShapeTool::photoPerPixel(QPointF view) const
{
    return QLineF(photoAt(view), photoAt(view + QPointF(100, 0))).length() / 100.0;
}

/* The shape's own corners, without its outline: that is what the handles size. */
std::array<QPointF, 4> ShapeTool::viewCorners(const PixelContent &c, const Drawing &d) const
{
    const QTransform t = ShapeEdit::toPhoto(c, canvas.frame());
    const QRectF b = d.box;
    return {viewAt(t.map(b.topLeft())), viewAt(t.map(b.topRight())),
            viewAt(t.map(b.bottomRight())), viewAt(t.map(b.bottomLeft()))};
}

namespace {
/* Side handle k is between corners k and k + 1 (SelectionMask::Top, Right, Bottom,
   Left). */
QPointF MiddleOf(const std::array<QPointF, 4> &q, int k)
{
    return (q[size_t(k)] + q[size_t((k + 1) % 4)]) / 2.0;
}
bool HasRoom(const std::array<QPointF, 4> &q, int k)
{
    return QLineF(q[size_t(k)], q[size_t((k + 1) % 4)]).length() >= kSideRoom;
}
} // namespace

ShapeTool::ViewLine ShapeTool::viewLine(const PixelContent &c, const Drawing &d) const
{
    const QSizeF frame = canvas.frame();
    const auto [a, b] = ShapeEdit::endsOf(c, d, frame);
    ViewLine l{viewAt(a), viewAt(b), viewAt(ShapeEdit::middleOf(c, d, frame)), false};
    /* One that is bent has it always, or it could not be made straight again. */
    l.room = !d.bend.isNull() || QLineF(l.from, l.to).length() >= kSideRoom;
    return l;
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
    int best = ShapeEdit::None;
    double bestDist = kReach;
    auto tryOne = [&](int h, QPointF p) {
        const double far = QLineF(at, p).length();
        if (far <= bestDist) { best = h; bestDist = far; }
    };
    if (d.kind == LayerDrawing::Kind::Line) {
        const ViewLine l = viewLine(c, d);
        if (l.room) tryOne(ShapeEdit::Bend, l.middle);
        tryOne(ShapeEdit::From, l.from);
        tryOne(ShapeEdit::To, l.to);                 // of two on one spot, the head
    }
    else {
        /* Handles first: on a shape a few pixels across they cover its inside. */
        const auto q = viewCorners(c, d);
        for (int i = 0; i < 4; ++i) tryOne(SelectionMask::TopLeft + i, q[size_t(i)]);
        for (int i = 0; i < 4; ++i)
            if (HasRoom(q, i)) tryOne(SelectionMask::Top + i, MiddleOf(q, i));
        tryOne(ShapeEdit::Turn, ToolBox::turnHandle(q));
    }
    if (best != ShapeEdit::None) return best;
    return ShapeEdit::isOn(c, d, photoAt(at), kEdgeReach * photoPerPixel(at),
                           canvas.frame()) ? int(ShapeEdit::Inside) : int(ShapeEdit::None);
}

QCursor ShapeTool::cursor() const
{
    const int h = down ? handle : hover;
    if (h == ShapeEdit::None || drawing) return Qt::CrossCursor;
    if (h == ShapeEdit::Inside) return Qt::SizeAllCursor;
    if (h == ShapeEdit::Turn || h == ShapeEdit::Bend)
        return down ? Qt::ClosedHandCursor : Qt::PointingHandCursor;
    const bool other = !down && hoverOther >= 0 && otherShapes.at(hoverOther);
    if (!other && !hasShape()) return Qt::CrossCursor;
    const PixelContent &c = other ? others.at(hoverOther).content : content;
    const Drawing &d = other ? *otherShapes.at(hoverOther) : *shape;
    if (h == ShapeEdit::From || h == ShapeEdit::To) {
        const ViewLine l = viewLine(c, d);
        return ToolBox::resizeCursor(l.to - l.from);
    }
    /* Along the diagonal or across the side as drawn, whatever way it is turned. */
    const auto q = viewCorners(c, d);
    if (h <= SelectionMask::BottomLeft)
        return ToolBox::resizeCursor(q[size_t(h)] - q[size_t(h ^ 2)]);
    const int side = h - SelectionMask::Top;
    return ToolBox::resizeCursor(MiddleOf(q, side) - MiddleOf(q, (side + 2) % 4));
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
        if (QLineF(at, pressedAt).length() < kClickSlop) return;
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
    /* The screen's x axis: a box is square to the view on a straightened photo. */
    const QPointF across = photoAt(pressedAt + QPointF(100, 0)) - from;

    PixelContent c = grabbed;
    if (drawing && line) {
        const QPointF end = shift ? ShapeEdit::snapped(from, to, across) : to;
        c = ShapeEdit::lineTo(grabbed, d, opt ? from * 2.0 - end : from, end, frame);
    }
    else if (drawing)
        c = ShapeEdit::drawnBox(grabbed, d, from, to, across, shift, opt, frame);
    else if (handle == ShapeEdit::Inside)
        c = LayerTransform::moved(grabbed, to - from, shift, frame);
    else if (handle == ShapeEdit::Turn)
        c = rotated(grabbed, from, to, shift, frame);
    else if (handle == ShapeEdit::Bend)
        c = ShapeEdit::bentTo(grabbed, d, ShapeEdit::middleOf(grabbed, d, frame) + to - from,
                              shift, kStraight * photoPerPixel(at), frame);
    else if (line) {
        /* From where the handle IS, not where the press landed near it. */
        const auto [a, b] = ShapeEdit::endsOf(grabbed, d, frame);
        const bool head = handle == ShapeEdit::To;
        const QPointF still = head ? a : b;
        QPointF end = (head ? b : a) + to - from;
        if (shift) end = ShapeEdit::snapped(still, end, across);
        c = head ? ShapeEdit::lineTo(grabbed, d, still, end, frame)
                 : ShapeEdit::lineTo(grabbed, d, end, still, frame);
    }
    else {
        SelectionMask::Box b;                       // in the drawing's units
        b.c = d.box.center();
        b.hw = d.box.width() / 2.0;
        b.hh = d.box.height() / 2.0;
        const QPointF knob = ShapeEdit::toPhoto(grabbed, frame)
                                 .map(SelectionMask::handlePoint(b, handle));
        c = ShapeEdit::resized(grabbed, d, handle, knob + to - from, shift, opt, frame);
    }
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
    auto knob = [&](int h, QPointF at, bool round) {
        p->setPen(QPen(QColor(0, 0, 0, 190), 1.2));
        p->setBrush(lit == h ? G::appleBlue : QColor(255, 255, 255));
        const double r = kHandleHalf + (round ? 0.5 : 0.0);
        if (round) p->drawEllipse(at, r, r);
        else p->drawRect(QRectF(at - QPointF(r, r), QSizeF(r * 2, r * 2)));
    };
    if (d.kind == LayerDrawing::Kind::Line) {
        const ViewLine l = viewLine(c, d);
        QPainterPath way(l.from);
        way.quadTo(viewAt(ShapeEdit::toPhoto(c, canvas.frame())
                              .map(LayerDrawing::Bow(d).pull)), l.to);
        both([&] { p->drawPath(way); });
        if (!drawing) {
            if (l.room) knob(ShapeEdit::Bend, l.middle, true);
            knob(ShapeEdit::From, l.from, true);
            knob(ShapeEdit::To, l.to, true);
        }
    }
    else {
        const auto q = viewCorners(c, d);
        const QPolygonF box{QList<QPointF>{q[0], q[1], q[2], q[3]}};
        both([&] { p->drawPolygon(box); });
        if (!drawing) {
            const QPointF turn = ToolBox::turnHandle(q);
            both([&] { p->drawLine(MiddleOf(q, 0), turn); });
            knob(ShapeEdit::Turn, turn, true);
            for (int i = 0; i < 4; ++i) {
                if (HasRoom(q, i)) knob(SelectionMask::Top + i, MiddleOf(q, i), false);
                knob(SelectionMask::TopLeft + i, q[size_t(i)], false);
            }
        }
    }
    p->restore();
}
