#include "Develop/selectiontool.h"
#include "Main/global.h"
#include <QKeyEvent>
#include <QPainter>

using namespace SelectionMask;

namespace {

/* Viewport pixels. */
constexpr double kReach = 11.0;             // how near a handle or the first point is
constexpr double kHandleHalf = 4.5;
constexpr double kClickSlop = 4.0;          // a press that moves less is a click
constexpr double kPointStep = 2.0;          // freehand: closer points change nothing seen
constexpr double kSimplify = 0.4;           // ...and what is stored may stray by this
constexpr double kRoomForSides = 34.0;      // a side shorter than this has no handle

bool isDeleteKey(int k) { return k == Qt::Key_Backspace || k == Qt::Key_Delete; }

} // namespace

SelectionTool::SelectionTool(const Canvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas)
{
}

void SelectionTool::begin(int kind, const QString &paramsJson, bool sameSubmask)
{
    const Kind next = Kind(qBound(int(Off), kind, int(Marquee)));
    if (next == Off) { end(); return; }
    if (G::isLogger) G::log("SelectionTool::begin", QString::number(kind));
    const bool same = sameSubmask && on == next;
    /* The gesture in flight is ahead of what the panel was last told. */
    if (same && isDragging() && drag != Freehand) return;

    if (next == Lasso) {
        const QVector<Outline> now = outlinesFrom(paramsJson);
        /* The same submask with the same outlines: the panel was only rebuilt, and the
           outline being drawn goes on. */
        if (same && paramsOf(now) == params()) return;      // as stored, to six decimals
        on = next;
        dropOutline();
        outlines = now;
        before.clear();
        guardDelete = false;
    }
    else {
        on = next;
        dropOutline();
        outlines.clear();
        before.clear();
        normBox = boxFromJson(QJsonDocument::fromJson(paramsJson.toUtf8()).object(),
                              QSizeF(1, 1));
    }
    down = false;
    drag = Nothing;
    handle = hover = None;
    grabbedOutline = hoverOutline = -1;
    canvas.update();
}

void SelectionTool::end()
{
    if (on == Off) return;
    if (G::isLogger) G::log("SelectionTool::end");
    dropOutline();
    on = Off;
    down = false;
    drag = Nothing;
    outlines.clear();
    before.clear();
    normBox = Box();
    handle = hover = None;
    grabbedOutline = hoverOutline = -1;
    guardDelete = false;
    canvas.update();
}

void SelectionTool::setHidden(bool hide)
{
    if (hidden == hide) return;
    hidden = hide;
    hover = None;
    hoverOutline = -1;
    if (on != Off) canvas.update();
}

QString SelectionTool::params() const
{
    if (on == Lasso) return paramsOf(outlines);
    return QString::fromUtf8(QJsonDocument(boxToJson(normBox, QSizeF(1, 1)))
                                 .toJson(QJsonDocument::Compact));
}

/* ---- Coordinates ---- */

QPointF SelectionTool::photoAt(QPointF view) const
{
    const QPointF n = canvas.toNorm(view);
    const QSizeF f = canvas.frame();
    return {n.x() * f.width(), n.y() * f.height()};
}

QPointF SelectionTool::viewAt(QPointF photo) const
{
    const QSizeF f = canvas.frame();
    if (f.isEmpty()) return QPointF();
    return canvas.toView({photo.x() / f.width(), photo.y() / f.height()});
}

Box SelectionTool::inPhoto(const Box &norm) const
{
    const QSizeF f = canvas.frame();
    return scaled(norm, f.width(), f.height());
}

void SelectionTool::setBox(const Box &photo)
{
    const QSizeF f = canvas.frame();
    if (!f.isEmpty()) normBox = scaled(photo, 1.0 / f.width(), 1.0 / f.height());
}

double SelectionTool::photoPerView() const
{
    return QLineF(photoAt(pointer), photoAt(pointer + QPointF(100, 0))).length() / 100.0;
}

std::array<QPointF, 4> SelectionTool::viewCorners() const
{
    const Box b = box();
    return {viewAt(handlePoint(b, TopLeft)), viewAt(handlePoint(b, TopRight)),
            viewAt(handlePoint(b, BottomRight)), viewAt(handlePoint(b, BottomLeft))};
}

int SelectionTool::outlineAt(QPointF view) const
{
    const QPointF n = canvas.toNorm(view);
    for (int i = outlines.size() - 1; i >= 0; --i)
        if (outlines.at(i).pts.containsPoint(n, Qt::WindingFill)) return i;
    return -1;
}

bool SelectionTool::nearFirst(QPointF view) const
{
    return open.size() >= 3 && QLineF(view, viewOfNorm(open.first())).length() <= kReach;
}

int SelectionTool::handleAt(QPointF at) const
{
    if (on != Marquee || hidden || !box().isValid()) return None;
    const auto q = viewCorners();
    /* Handles first, the nearest one: on a small rectangle they cover its inside. */
    int best = None;
    double bestDist = kReach;
    auto consider = [&](int h, QPointF p) {
        const double d = QLineF(at, p).length();
        if (d <= bestDist) { best = h; bestDist = d; }
    };
    for (int i = 0; i < 4; ++i) consider(i, q[size_t(i)]);
    for (int i = 0; i < 4; ++i) {
        const QPointF a = q[size_t(i)], b = q[size_t((i + 1) % 4)];
        if (QLineF(a, b).length() >= kRoomForSides) consider(Top + i, (a + b) / 2.0);
    }
    consider(Turn, ToolBox::turnHandle(q));
    if (best != None) return best;
    const QPolygonF shape{QList<QPointF>{q[0], q[1], q[2], q[3]}};
    return shape.containsPoint(at, Qt::OddEvenFill) ? Inside : None;
}

QCursor SelectionTool::cursor() const
{
    if (on == Lasso) {
        if (drag == MoveOutline) return Qt::SizeAllCursor;
        if (isDrawing())
            return !down && nearFirst(pointer) ? Qt::PointingHandCursor : Qt::CrossCursor;
        return hoverOutline >= 0 ? Qt::SizeAllCursor : Qt::CrossCursor;
    }
    const int h = drag == Handle ? handle : drag == Nothing ? hover : int(None);
    if (h == None) return Qt::CrossCursor;
    if (h == Inside) return Qt::SizeAllCursor;
    if (h == Turn) return drag == Handle ? Qt::ClosedHandCursor : Qt::PointingHandCursor;
    const Box b = box();
    return ToolBox::resizeCursor(viewAt(handlePoint(b, h)) - viewAt(b.c));
}

/* ---- The Lasso's open outline ---- */

void SelectionTool::startOutline(QPointF at, bool cut)
{
    open = QPolygonF{QList<QPointF>{canvas.toNorm(at)}};
    pieces = {0};
    openCut = cut;
    openByDrag = true;
    lastPt = at;
    emit drawing(true);
}

void SelectionTool::addPoint(QPointF at)
{
    open << canvas.toNorm(at);
    lastPt = at;
}

void SelectionTool::closeOutline()
{
/*
    What encloses nothing -- a click, a line there and back -- is dropped, not kept as an
    outline no one can see.
*/
    const QSizeF frame = canvas.frame();
    const double px = photoPerView();
    const QPolygonF pts = simplified(open, frame, kSimplify * px);
    double area = 0.0;                                  // photo px, twice over
    for (int i = 0; i < pts.size(); ++i) {
        const QPointF a = pts.at(i), b = pts.at((i + 1) % pts.size());
        area += (a.x() * b.y() - b.x() * a.y()) * frame.width() * frame.height();
    }
    const bool cut = openCut;
    dropOutline();
    if (pts.size() < 3 || std::abs(area) / 2.0 < 4.0 * px * px) return;
    before << outlines;
    outlines.append({pts, cut});
    emit shaped(params(), true);
}

void SelectionTool::dropOutline()
{
    if (open.isEmpty()) return;
    open.clear();
    pieces.clear();
    openCut = openByDrag = false;
    if (drag == Freehand) drag = Nothing;
    emit drawing(false);
}

void SelectionTool::takeBackPiece()
{
    if (open.isEmpty()) return;
    const int from = pieces.isEmpty() ? 0 : pieces.takeLast();
    if (from <= 0) { dropOutline(); return; }
    open.resize(from);
    lastPt = viewOfNorm(open.last());
}

bool SelectionTool::undo()
{
    if (!canUndo() || down) return false;
    if (isDrawing()) takeBackPiece();
    else {
        if (before.isEmpty()) outlines.removeLast();
        else outlines = before.takeLast();
        hoverOutline = -1;
        emit shaped(params(), true);
    }
    canvas.update();
    return true;
}

void SelectionTool::removeLastOutline()
{
    before << outlines;
    outlines.removeLast();
    hoverOutline = -1;
    emit shaped(params(), true);
}

/* ---- Mouse ---- */

void SelectionTool::press(QPointF at, Qt::KeyboardModifiers mods)
{
    if (on == Off || canvas.frame().isEmpty()) return;
    pointer = pressedAt = at;
    pointerIn = true;
    down = true;
    moved = false;
    drag = Nothing;
    guardDelete = false;
    if (on == Lasso) pressLasso(at, mods);
    else pressMarquee(at);
    canvas.update();
}

void SelectionTool::pressLasso(QPointF at, Qt::KeyboardModifiers mods)
{
    if (isDrawing()) {
        if (nearFirst(at)) { closeOutline(); return; }
        pieces << int(open.size());
        openByDrag = false;
        addPoint(at);
        drag = Freehand;
        return;
    }
    const bool cut = (mods & Qt::AltModifier) && !outlines.isEmpty();
    const int hit = (hidden || (mods & (Qt::AltModifier | Qt::ShiftModifier)))
                        ? -1 : outlineAt(at);
    if (hit >= 0) {
        drag = MoveOutline;
        grabbedOutline = hit;
        grabbedPts = outlines.at(hit).pts;
        return;
    }
    /* Cutting leaves the submask's op alone: the modifier belongs to the outline. */
    if (!cut) emit opStarted();
    startOutline(at, cut);
    drag = Freehand;
}

void SelectionTool::pressMarquee(QPointF at)
{
    /* A rectangle that is hidden is not replaced by one drawn over it unseen. */
    if (hidden && normBox.isValid()) return;
    normGrabbed = normBox;
    handle = handleAt(at);
    drag = handle == None ? Draw : Handle;
}

void SelectionTool::move(QPointF at, Qt::KeyboardModifiers mods)
{
    if (on == Off) return;
    pointer = at;
    pointerIn = true;
    if (!isDragging()) {
        if (!down) {
            hover = handleAt(at);
            hoverOutline = (on == Lasso && !hidden && !isDrawing()
                            && !(mods & (Qt::AltModifier | Qt::ShiftModifier)))
                               ? outlineAt(at) : -1;
        }
        canvas.update();
        return;
    }
    if (!moved) {
        if (QLineF(at, pressedAt).length() < kClickSlop) return;
        moved = true;
        /* Not at the press: a click that shapes nothing says nothing about the op. (A
           Lasso outline said it when it was begun.) */
        if (drag != Freehand) emit opStarted();
    }
    const QPointF from = photoAt(pressedAt), to = photoAt(at);
    /* With Opt too, Shift is half of Intersect and not a constraint. */
    const bool shift = (mods & Qt::ShiftModifier) && !(mods & Qt::AltModifier);

    if (drag == Freehand) {
        if (QLineF(at, lastPt).length() >= kPointStep) addPoint(at);
    }
    else if (drag == MoveOutline) {
        const QSizeF f = canvas.frame();
        const QPointF d = straightened(to - from, shift);
        outlines[grabbedOutline].pts =
            grabbedPts.translated(d.x() / f.width(), d.y() / f.height());
        emit shaped(params(), false);
    }
    else {
        const Box grabbed = inPhoto(normGrabbed);
        Box b = grabbed;
        if (drag == Draw)
            b = drawn(from, to, photoAt(pressedAt + QPointF(100, 0)) - from, shift);
        else if (handle == Inside)
            b.c += straightened(to - from, shift);
        else if (handle == Turn)
            b = turned(grabbed, from, to, shift);
        else    /* From where the handle IS, not where the press landed near it. */
            b = resized(grabbed, handle, handlePoint(grabbed, handle) + to - from, shift);
        if (b.isValid()) {
            setBox(b);
            emit shaped(params(), false);
        }
    }
    canvas.update();
}

void SelectionTool::release()
{
    if (!down) return;
    const Drag was = drag;
    down = false;
    drag = Nothing;
    if (was == Freehand) {
        /* One drag from start to finish is the outline. A click is its first point, and a
           drag among clicks is one more piece of it. */
        if (openByDrag && moved) closeOutline();
        openByDrag = false;
    }
    else if (was != Nothing && moved) {
        if (was == MoveOutline) {
            before << outlines;
            before.last()[grabbedOutline].pts = grabbedPts;
        }
        emit shaped(params(), true);
    }
    handle = None;
    grabbedOutline = -1;
    hover = handleAt(pointer);
    hoverOutline = on == Lasso && !hidden && !isDrawing() ? outlineAt(pointer) : -1;
    canvas.update();
}

void SelectionTool::doubleClick(QPointF at, Qt::KeyboardModifiers mods)
{
    /* Its first half has already placed the point. With no outline open it is only a
       quick second press. */
    if (!isDrawing()) { press(at, mods); return; }
    pointer = pressedAt = at;
    down = true;
    drag = Nothing;
    closeOutline();
    canvas.update();
}

void SelectionTool::leave()
{
    pointerIn = false;
    if (!down) { hover = None; hoverOutline = -1; }
    canvas.update();
}

/* ---- Keys ---- */

bool SelectionTool::wants(const QKeyEvent *event) const
{
    if (on != Lasso) return false;
    const int k = event->key();
    if (event->isAutoRepeat() && k == heldKey) return true;
    if (G::bareModifiers(event) != Qt::NoModifier) return false;
    if (isDeleteKey(k)) return hasPiece() || guardDelete;
    return isDrawing() && (G::isEnterKey(k) || k == Qt::Key_Escape);
}

bool SelectionTool::key(QKeyEvent *event)
{
    if (!wants(event)) return false;
    const int k = event->key();
    if (event->isAutoRepeat() || down) return true;     // claimed, and nothing to do
    heldKey = k;
    if (isDeleteKey(k)) {
        if (isDrawing()) takeBackPiece();
        else if (hasPiece()) removeLastOutline();
        guardDelete = !hasPiece();
    }
    else if (k == Qt::Key_Escape) dropOutline();
    else closeOutline();
    canvas.update();
    return true;
}

/* ---- Drawing ---- */

void SelectionTool::paint(QPainter *p)
{
/*
    Everything is drawn twice, a dark line under a light one, so it reads on any picture.
    An outline cut out of the Lasso is pink, the eraser's color.
*/
    if (on == Off || canvas.frame().isEmpty()) return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    if (on == Lasso) paintLasso(p);
    else if (!hidden && normBox.isValid()) paintMarquee(p);
    p->restore();
}

void SelectionTool::paintLasso(QPainter *p) const
{
    auto ink = [](bool cut) { return cut ? QColor(255, 170, 170, 240)
                                         : QColor(255, 255, 255, 235); };
    auto toViewport = [&](const QPolygonF &norm) {
        QPolygonF v;
        v.reserve(norm.size());
        for (const QPointF &n : norm) v << viewOfNorm(n);
        return v;
    };
    if (!hidden) {
        const int lit = drag == MoveOutline ? grabbedOutline : hoverOutline;
        for (int i = 0; i < outlines.size(); ++i) {
            const QPolygonF v = toViewport(outlines.at(i).pts);
            p->setPen(QPen(QColor(0, 0, 0, 150), 3.0));
            p->drawPolygon(v);
            QPen line(ink(outlines.at(i).cut), 1.2);
            if (i != lit) line.setDashPattern({5.0, 4.0});
            p->setPen(line);
            p->drawPolygon(v);
        }
    }
    if (!isDrawing()) return;
    QPolygonF v = toViewport(open);
    const QPointF first = v.first();
    /* A line follows the pointer to the next point; where a click would close it, it runs
       to the first. */
    const bool closing = !down && pointerIn && nearFirst(pointer);
    if (pointerIn && !down) v << (closing ? first : pointer);
    for (int pass = 0; pass < 2; ++pass) {
        p->setPen(pass ? QPen(ink(openCut), 1.4) : QPen(QColor(0, 0, 0, 160), 3.0));
        p->drawPolyline(v);
    }
    if (openByDrag && down) return;                     // freehand has no points to click
    p->setPen(QPen(QColor(0, 0, 0, 190), 1.2));
    for (int i = 0; i < pieces.size(); ++i) {
        const bool big = i == 0;
        p->setBrush(big && closing ? QColor(G::appleBlue) : ink(openCut));
        const double r = big ? kHandleHalf : 2.5;
        p->drawRect(QRectF(viewOfNorm(open.at(pieces.at(i))) - QPointF(r, r),
                           QSizeF(2 * r, 2 * r)));
    }
}

void SelectionTool::paintMarquee(QPainter *p) const
{
    const auto q = viewCorners();
    const QPolygonF shape{QList<QPointF>{q[0], q[1], q[2], q[3]}};
    p->setPen(QPen(QColor(0, 0, 0, 150), 3.0));
    p->drawPolygon(shape);
    p->setPen(QPen(QColor(255, 255, 255, 235), 1.2));
    p->drawPolygon(shape);
    if (drag == Draw) return;

    const QPointF knob = ToolBox::turnHandle(q), top = (q[0] + q[1]) / 2.0;
    p->setPen(QPen(QColor(0, 0, 0, 150), 3.0));
    p->drawLine(top, knob);
    p->setPen(QPen(QColor(255, 255, 255, 235), 1.2));
    p->drawLine(top, knob);
    const int lit = drag == Handle ? handle : hover;
    auto fill = [&](int h) { return h == lit ? QColor(G::appleBlue) : QColor(Qt::white); };
    p->setPen(QPen(QColor(0, 0, 0, 190), 1.2));
    p->setBrush(fill(Turn));
    p->drawEllipse(knob, kHandleHalf + 0.5, kHandleHalf + 0.5);
    auto square = [&](int h, QPointF at) {
        p->setBrush(fill(h));
        p->drawRect(QRectF(at - QPointF(kHandleHalf, kHandleHalf),
                           QSizeF(kHandleHalf * 2, kHandleHalf * 2)));
    };
    for (int i = 0; i < 4; ++i) {
        const QPointF a = q[size_t(i)], b = q[size_t((i + 1) % 4)];
        if (QLineF(a, b).length() >= kRoomForSides) square(Top + i, (a + b) / 2.0);
    }
    for (int i = 0; i < 4; ++i) square(i, q[size_t(i)]);
}
