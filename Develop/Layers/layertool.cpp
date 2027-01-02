#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shapetool.h"
#include "Develop/Layers/texttool.h"
#include "Develop/brushstamp.h"
#include "Develop/maskfalloff.h"
#include "Main/global.h"
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPolygonF>
#include <QTimer>

using namespace LayerTransform;

namespace {

/* Viewport pixels. */
constexpr double kCornerReach = 11.0;       // how near a corner grabs it
constexpr double kRotateReach = 30.0;       // ...and how far outside one still turns
constexpr double kHandleHalf  = 4.5;
constexpr double kDot = 4.5, kDotReach = 9.0;
constexpr int    kPointFor = 1500;           // ms

constexpr double kMinBrush = 0.05, kMaxBrush = 100.0;

bool isPlain(Qt::KeyboardModifiers m)
{
    return !(m & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier));
}

} // namespace

LayerTool::LayerTool(const Canvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas), text(new TextTool(canvas, this)),
      shape(new ShapeTool(canvas, this)), edgePointing(new QTimer(this))
{
    edgePointing->setSingleShot(true);
    connect(edgePointing, &QTimer::timeout, this, [this] { this->canvas.update(); });
}

bool LayerTool::isDragging() const
{
    return drag != None || stroking || picking || text->isDragging() ||
           shape->isDragging();
}

void LayerTool::begin(int mode, const PixelContent &c)
{
    if (G::isLogger) G::log("LayerTool::begin", QString::number(mode));
    /* Changing tools on the same layer is a new session: Esc in Move goes back to where
       the layer was when MOVE was picked up. */
    on = Mode(qBound(int(Off), mode, int(CleanEdge)));
    content = start = c;
    drag = hover = None;
    stroking = picking = false;
    strokePts = QJsonArray();
    if (on == Text) text->begin(c);
    else text->end();
    if (on == Shape) shape->begin(c);
    else shape->end();
    edgeChosen = edgeHover = -1;
    edgePointing->stop();
    readEdge();
    canvas.update();
}

void LayerTool::end()
{
    if (on == Off) return;
    if (G::isLogger) G::log("LayerTool::end");
    on = Off;
    text->end();
    shape->end();
    drag = hover = None;
    stroking = picking = false;
    strokePts = QJsonArray();
    canvas.update();
}

void LayerTool::setContent(const PixelContent &c)
{
    if (drag != None) return;               // the gesture in flight owns the placement
    content = c;
    readEdge();
    if (on == Text) text->setContent(c);
    else if (on == Shape) shape->setContent(c);
    else if (on != Off) canvas.update();
}

void LayerTool::setBrush(double newSize, double newFeather, double newFlow)
{
    size = qBound(kMinBrush, newSize, kMaxBrush);
    feather = qBound(0.0, newFeather, 100.0);
    flow = qBound(0.0, newFlow, 100.0);
    if (isBrush()) canvas.update();
}

void LayerTool::setColor(const QColor &newColor)
{
    color = newColor;
    if (on == Paint) canvas.update();
}

/* ---- The strokes of Clean edge ---- */

void LayerTool::readEdge()
{
    edgePaths.clear();
    if (on == CleanEdge)
        for (LayerStrokes::Stroke &s : LayerStrokes::FromJson(content.edgeStrokes))
            edgePaths.push_back(std::move(s.pts));
    edgeHover = -1;                             // until the pointer moves again
}

void LayerTool::setEdgeStroke(int i, bool point)
{
    edgeChosen = i;
    if (point && i >= 0) edgePointing->start(kPointFor);
    else edgePointing->stop();
    if (on == CleanEdge) canvas.update();
}

int LayerTool::edgeDotAt(QPointF at) const
{
    int best = -1;
    double bestDist = kDotReach;
    const QTransform place = fromLayer(content, canvas.frame());
    for (size_t i = 0; i < edgePaths.size(); ++i) {
        const auto &pts = edgePaths[i];
        const double d = QLineF(at, viewAt(place.map(pts[pts.size() / 2]))).length();
        if (d <= bestDist) { best = int(i); bestDist = d; }     // the later on top
    }
    return best;
}

void LayerTool::paintEdge(QPainter *p) const
{
/*
    The dots, while the pointer is on the photo and nothing is being painted; and the path
    of the stroke whose dot it is on, or that was just chosen in the panel.
*/
    const bool pointing = edgePointing->isActive();
    if (stroking || (!pointerIn && !pointing)) return;
    const QTransform place = fromLayer(content, canvas.frame());
    auto view = [&](QPointF pt) { return viewAt(place.map(pt)); };
    const int shown = pointing ? edgeChosen : edgeHover;
    if (shown >= 0 && shown < int(edgePaths.size())) {
        QPolygonF path;
        for (const QPointF &pt : edgePaths[size_t(shown)]) path << view(pt);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(QColor(0, 0, 0, 150), 3.4));
        p->drawPolyline(path);
        p->setPen(QPen(QColor(255, 255, 255, 235), 1.4));
        p->drawPolyline(path);
    }
    p->setPen(QPen(QColor(0, 0, 0, 190), 1.2));
    for (size_t i = 0; i < edgePaths.size(); ++i) {
        if (!pointerIn && int(i) != edgeChosen) continue;
        const bool lit = int(i) == edgeChosen || int(i) == edgeHover;
        const auto &pts = edgePaths[i];
        p->setBrush(lit ? G::appleBlue : QColor(255, 255, 255));
        p->drawEllipse(view(pts[pts.size() / 2]), kDot, kDot);
    }
}

/* ---- Coordinates ---- */

QPointF LayerTool::photoAt(QPointF view) const
{
    const QPointF n = canvas.toNorm(view);
    const QSizeF f = canvas.frame();
    return QPointF(n.x() * f.width(), n.y() * f.height());
}

QPointF LayerTool::viewAt(QPointF photo) const
{
    const QSizeF f = canvas.frame();
    if (f.isEmpty()) return QPointF();
    return canvas.toView(QPointF(photo.x() / f.width(), photo.y() / f.height()));
}

std::array<QPointF, 4> LayerTool::viewCorners() const
{
    std::array<QPointF, 4> q = corners(content, canvas.frame());
    for (QPointF &p : q) p = viewAt(p);
    return q;
}

int LayerTool::handleAt(QPointF at) const
{
    if (on != Move || canvas.frame().isEmpty()) return None;
    const auto q = viewCorners();
    /* Handles first: on a layer a few pixels across they cover its inside. The nearest
       corner, not the first one in reach. */
    int best = None;
    double bestDist = kCornerReach;
    for (int i = 0; i < 4; ++i) {
        const double d = QLineF(at, q[size_t(i)]).length();
        if (d <= bestDist) { best = i; bestDist = d; }
    }
    if (best != None) return best;
    if (QLineF(at, ToolBox::turnHandle(q)).length() <= kCornerReach) return Rotate;
    const QPolygonF box{QList<QPointF>{q[0], q[1], q[2], q[3]}};
    if (box.containsPoint(at, Qt::OddEvenFill)) return Inside;
    for (const QPointF &p : q)
        if (QLineF(at, p).length() <= kRotateReach) return Rotate;
    return None;
}

QCursor LayerTool::cursor() const
{
    if (on == CleanEdge && edgeHover >= 0 && !stroking) return Qt::PointingHandCursor;
    if (isBrush()) return Qt::BlankCursor;           // the brush ring is the cursor
    if (on == Text) return text->cursor();
    if (on == Shape) return shape->cursor();
    const int h = drag != None ? drag : hover;
    switch (h) {
    case Inside: return Qt::SizeAllCursor;
    case Rotate: return drag != None ? Qt::ClosedHandCursor : Qt::PointingHandCursor;
    case None:   return Qt::ArrowCursor;
    default: break;
    }
    /* A corner's arrow points along its diagonal as drawn, whatever way the layer is
       turned. */
    const auto q = viewCorners();
    return ToolBox::resizeCursor(q[size_t(h)] - q[size_t(h ^ 2)]);
}

/* ---- Mouse ---- */

void LayerTool::press(QPointF at, Qt::KeyboardModifiers mods)
{
    pointer = at;
    pointerIn = true;
    if (on == Text) { text->press(at, mods); return; }
    if (on == Shape) { shape->press(at); return; }
    if (on == Move) {
        drag = handleAt(at);
        grabbed = content;
        grabAt = photoAt(at);
        dragMoved = false;
    }
    else if (on == Paint && (mods & Qt::AltModifier)) {
        picking = true;
        emit colorWanted(at);
    }
    else if (const int dot = on == CleanEdge && isPlain(mods) &&
                             !(mods & Qt::ShiftModifier) ? edgeDotAt(at) : -1; dot >= 0)
        emit edgeStrokeClicked(dot);
    else if (isBrush()) {
        stroking = true;
        restoring = on != Paint && (mods & Qt::AltModifier);
        const QPointF p = toLayer(content, photoAt(at), canvas.frame());
        strokePts = QJsonArray();
        QPointF from;
        if ((mods & Qt::ShiftModifier) && lastStrokeEnd(from)) {
            strokePts.append(LayerStrokes::Settled(from.x()));
            strokePts.append(LayerStrokes::Settled(from.y()));
        }
        strokePts.append(LayerStrokes::Settled(p.x()));
        strokePts.append(LayerStrokes::Settled(p.y()));
        lastPt = at;
        emitStroke(false);
    }
    canvas.update();
}

void LayerTool::move(QPointF at, Qt::KeyboardModifiers mods)
{
    pointer = at;
    pointerIn = true;
    if (on == Text) { text->move(at, mods); return; }
    if (on == Shape) { shape->move(at, mods); return; }
    const QSizeF frame = canvas.frame();
    if (on == Move && drag != None) {
        const QPointF p = photoAt(at);
        PixelContent c = grabbed;
        if (drag == Inside)
            c = moved(grabbed, p - grabAt, mods & Qt::ShiftModifier, frame);
        else if (drag == Rotate)
            c = rotated(grabbed, grabAt, p, mods & Qt::ShiftModifier, frame);
        else {
            /* From where the corner IS, not where the press landed a few pixels off it,
               or the layer would jump at the first move. */
            const QPointF off = corners(grabbed, frame)[size_t(drag)] - grabAt;
            c = scaled(grabbed, drag, p + off, mods & Qt::AltModifier, frame);
        }
        if (c != content) {
            content = c;
            dragMoved = true;
            emit placed(content, false);
        }
    }
    else if (picking) emit colorWanted(at);
    else if (stroking) {
        /* A point every 2 px on screen: closer ones change nothing visible and every one
           is stored. */
        if (QLineF(at, lastPt).length() >= 2.0) {
            const QPointF p = toLayer(content, photoAt(at), frame);
            strokePts.append(LayerStrokes::Settled(p.x()));
            strokePts.append(LayerStrokes::Settled(p.y()));
            lastPt = at;
            emitStroke(false);
        }
    }
    else if (on == Move) hover = handleAt(at);
    /* With a key down it paints there all the same. */
    else if (on == CleanEdge)
        edgeHover = isPlain(mods) && !(mods & Qt::ShiftModifier) ? edgeDotAt(at) : -1;
    canvas.update();
}

void LayerTool::release()
{
    text->release();
    shape->release();
    if (drag != None) {
        const bool changed = dragMoved && content != grabbed;
        drag = None;
        hover = handleAt(pointer);
        if (changed) emit placed(content, true);
    }
    picking = false;
    if (stroking) {
        stroking = false;
        emitStroke(true);
        strokePts = QJsonArray();
        restoring = false;
    }
    canvas.update();
}

void LayerTool::leave()
{
    pointerIn = false;
    edgeHover = -1;
    text->leave();
    shape->leave();
    if (drag == None) hover = None;
    canvas.update();
}

void LayerTool::doubleClick(QPointF at)
{
    if (on == Text) text->doubleClick(at);
}

bool LayerTool::lastStrokeEnd(QPointF &end) const
{
    if (on == CleanEdge)
        return BrushStamp::lastPoint(LayerStrokes::ArrayOf(content.edgeStrokes), end);
    /* Whatever made it, Paint or Eraser. Those in the recipe come after the packed. */
    if (BrushStamp::lastPoint(LayerStrokes::ArrayOf(content.strokes), end)) return true;
    if (content.strokeAsset.isEmpty() || !packedStrokes) return false;
    const auto packed = packedStrokes(content.strokeAsset);
    if (!packed || packed->empty() || packed->back().pts.empty()) return false;
    end = packed->back().pts.back();
    return true;
}

void LayerTool::emitStroke(bool done)
{
    const bool cleaning = on == CleanEdge;
    QJsonObject s{{"do", on == Paint ? "paint" : cleaning ? "clean"
                         : restoring ? "restore" : "erase"},
                  {"pts", strokePts},
                  {"size", brushOnLayer(content, size, canvas.frame())},
                  {"feather", feather},
                  {"flow", cleaning && restoring ? 0.0 : flow}};
    if (on == Paint) s.insert("color", color.name());
    emit stroked(s, done);
}

void LayerTool::changeBrush(double newSize, double newFeather)
{
    const double s = size, f = feather;
    setBrush(newSize, newFeather, flow);
    if (size != s || feather != f) emit brushChanged(size, feather);
}

bool LayerTool::wheel(double delta, Qt::KeyboardModifiers mods)
{
    if (!isBrush()) return false;
    if (stroking) return true;                      // a stroke has one size
    if (mods & Qt::ShiftModifier) changeBrush(size, feather + delta * 0.15);
    else changeBrush(size * std::pow(1.0075, delta), feather);
    return true;
}

/* ---- Keys ---- */

bool LayerTool::wants(const QKeyEvent *event) const
{
    if (on == Off) return false;
    const Qt::KeyboardModifiers mods = G::bareModifiers(event);
    const int k = event->key();
    /* As in the box, for when the keys are not there. */
    if (on == Text && G::isEnterKey(k) && mods == Qt::ControlModifier) return true;
    if (!isPlain(mods)) return false;
    const bool shift = mods & Qt::ShiftModifier;
    if (!shift && (G::isEnterKey(k) || k == Qt::Key_Escape)) return true;
    if (on == Text) return false;
    if (on == Shape) return shape->wants(k);
    if (on == Move) return !ToolBox::nudgeOf(k, false).isNull();
    /* Always, or a second Delete would be for the photo's file. */
    if (on == CleanEdge && (k == Qt::Key_Delete || k == Qt::Key_Backspace)) return true;
    /* With Shift a bracket arrives as the brace it types. */
    return k == Qt::Key_BracketLeft || k == Qt::Key_BracketRight ||
           (shift && (k == Qt::Key_BraceLeft || k == Qt::Key_BraceRight));
}

void LayerTool::finish(bool cancel)
{
    if (on == Off || isDragging()) return;
    const PixelContent from = start;
    const bool revert = cancel && (on == Text || (on == Move && content != start));
    end();
    emit finished(revert, from);
}

bool LayerTool::key(QKeyEvent *event)
{
    if (!wants(event)) return false;
    const int k = event->key();
    const bool shift = G::bareModifiers(event) & Qt::ShiftModifier;
    if (G::isEnterKey(k) || k == Qt::Key_Escape) {
        /* A held key has done its work with the first press; mid-gesture neither means
           anything yet. Both are still claimed. */
        if (!event->isAutoRepeat()) finish(k == Qt::Key_Escape);
        return true;
    }
    if (on == Shape) { shape->key(k, shift, event->isAutoRepeat()); return true; }
    if (on == Move) {
        if (drag != None) return true;
        const PixelContent c = moved(content, ToolBox::nudgeOf(k, shift), false,
                                     canvas.frame());
        if (c == content) return true;
        content = c;
        emit placed(content, true);
        canvas.update();
        return true;
    }
    if (stroking) return true;
    if (k == Qt::Key_Delete || k == Qt::Key_Backspace) {
        if (!event->isAutoRepeat()) emit edgeDeleteWanted();
        return true;
    }
    const bool more = k == Qt::Key_BracketRight || k == Qt::Key_BraceRight;
    if (shift) changeBrush(size, feather + (more ? 5.0 : -5.0));
    else changeBrush(more ? size * 1.15 : size / 1.15, feather);
    return true;
}

/* ---- Drawing ---- */

void LayerTool::paint(QPainter *p)
{
/*
    Everything is drawn twice, a dark line under a light one, so it reads on any picture.
    The eraser shows the layer's outline too, faintly: outside it a stroke does nothing.
    Paint goes anywhere, so it shows none.
*/
    if (on == Off || canvas.frame().isEmpty()) return;
    if (on == Text) { text->paint(p); return; }
    if (on == Shape) { shape->paint(p); return; }
    const auto q = viewCorners();
    const QPolygonF box{QList<QPointF>{q[0], q[1], q[2], q[3]}};
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    const bool moving = on == Move;
    if (on == CleanEdge) {
        paintEdge(p);
        p->setBrush(Qt::NoBrush);
        if (edgeHover >= 0 && !stroking) { p->restore(); return; }  // a hand, no ring
    }
    if (on != Paint && on != CleanEdge) {
        p->setPen(QPen(QColor(0, 0, 0, moving ? 150 : 80), 3.0));
        p->drawPolygon(box);
        p->setPen(QPen(QColor(255, 255, 255, moving ? 235 : 130), 1.2));
        p->drawPolygon(box);
    }

    if (moving) {
        const QPointF knob = ToolBox::turnHandle(q), top = (q[0] + q[1]) / 2.0;
        p->setPen(QPen(QColor(0, 0, 0, 150), 3.0));
        p->drawLine(top, knob);
        p->setPen(QPen(QColor(255, 255, 255, 235), 1.2));
        p->drawLine(top, knob);
        const int lit = drag != None ? drag : hover;
        auto fill = [&](bool on) { return on ? G::appleBlue : QColor(255, 255, 255); };
        p->setPen(QPen(QColor(0, 0, 0, 190), 1.2));
        p->setBrush(fill(lit == Rotate));
        p->drawEllipse(knob, kHandleHalf + 0.5, kHandleHalf + 0.5);
        for (int i = 0; i < 4; ++i) {
            p->setBrush(fill(lit == i));
            p->drawRect(QRectF(q[size_t(i)] - QPointF(kHandleHalf, kHandleHalf),
                               QSizeF(kHandleHalf * 2, kHandleHalf * 2)));
        }
    }
    else if (pointerIn) {
        const bool alt = QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier;
        if (on == Paint && (picking || (alt && !stroking))) {
            /* Taking a color: a cross with its middle left open, to see what is there. */
            for (int pass = 0; pass < 2; ++pass) {
                p->setPen(QPen(pass ? QColor(255, 255, 255, 235) : QColor(0, 0, 0, 150),
                               pass ? 1.4 : 3.4));
                for (const QPointF &way : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1),
                                           QPointF(0, -1)})
                    p->drawLine(pointer + way * 4.0, pointer + way * 12.0);
            }
            p->restore();
            return;
        }
        /* The outer ring is the brush's edge. Feather softens inward from it: the inner
           ring is where it has fallen to half, as on the mask Brush. */
        const QSizeF f = canvas.frame();
        const QPointF a = photoAt(pointer);
        const double rPhoto = size / 200.0 * std::max(f.width(), f.height());
        const double r = QLineF(viewAt(a), viewAt(a + QPointF(rPhoto, 0))).length();
        auto ring = [&](double radius, int alpha) {
            p->setPen(QPen(QColor(0, 0, 0, qMin(150, alpha)), 3.0));
            p->drawEllipse(pointer, radius, radius);
            p->setPen(QPen(QColor(255, 255, 255, alpha), 1.4));
            p->drawEllipse(pointer, radius, radius);
        };
        p->setBrush(Qt::NoBrush);
        ring(r, 235);
        if (feather > 0.0) ring(r * MaskFalloff::shapeFor(feather).h, 235);
        if (on == Paint) {
            /* Loaded with its color. Not while it paints: the stroke shows that. */
            if (!stroking) {
                p->setPen(QPen(QColor(0, 0, 0, 150), 1.0));
                p->setBrush(color);
                const double dot = qBound(2.0, r * 0.4, 6.0);
                p->drawEllipse(pointer, dot, dot);
            }
            p->restore();
            return;
        }
        const bool back = stroking ? restoring : alt;
        /* A red minus takes away; a white plus brings back. */
        const double arm = qBound(3.0, r * 0.25, 6.0);
        const QColor ink = back ? QColor(255, 255, 255, 235) : QColor(255, 80, 80, 245);
        for (int pass = 0; pass < 2; ++pass) {
            p->setPen(QPen(pass ? ink : QColor(0, 0, 0, 150), pass ? 1.8 : 3.4));
            p->drawLine(pointer - QPointF(arm, 0), pointer + QPointF(arm, 0));
            if (back) p->drawLine(pointer - QPointF(0, arm), pointer + QPointF(0, arm));
        }
    }
    p->restore();
}
