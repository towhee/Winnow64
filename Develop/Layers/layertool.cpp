#include "Develop/Layers/layertool.h"
#include "Develop/Layers/shapetool.h"
#include "Develop/Layers/texttool.h"
#include "Develop/maskfalloff.h"
#include "Main/global.h"
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPolygonF>

using namespace LayerTransform;

namespace {

/* Viewport pixels. */
constexpr double kCornerReach = 11.0;       // how near a corner grabs it
constexpr double kRotateReach = 30.0;       // ...and how far outside one still turns
constexpr double kHandleHalf  = 4.5;

constexpr double kMinBrush = 0.05, kMaxBrush = 100.0;

bool isPlain(Qt::KeyboardModifiers m)
{
    return !(m & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier));
}

} // namespace

LayerTool::LayerTool(const Canvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas), text(new TextTool(canvas, this)),
      shape(new ShapeTool(canvas, this))
{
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
    on = Mode(qBound(int(Off), mode, int(Shape)));
    content = start = c;
    drag = hover = None;
    stroking = picking = false;
    strokePts = QJsonArray();
    if (on == Text) text->begin(c);
    else text->end();
    if (on == Shape) shape->begin(c);
    else shape->end();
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
    if (on == Text) text->setContent(c);
    else if (on == Shape) shape->setContent(c);
    else if (on != Off) canvas.update();
}

void LayerTool::setBrush(double newSize, double newFeather, double newFlow)
{
    size = qBound(kMinBrush, newSize, kMaxBrush);
    feather = qBound(0.0, newFeather, 100.0);
    flow = qBound(1.0, newFlow, 100.0);
    if (isBrush()) canvas.update();
}

void LayerTool::setColor(const QColor &newColor)
{
    color = newColor;
    if (on == Paint) canvas.update();
}

void LayerTool::setBlur(double sigma)
{
    blur = qBound(0.0, sigma, 100.0);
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
    else if (isBrush()) {
        stroking = true;
        restoring = on == Erase && (mods & Qt::AltModifier);
        const QPointF p = toLayer(content, photoAt(at), canvas.frame());
        strokePts = QJsonArray{LayerStrokes::Settled(p.x()), LayerStrokes::Settled(p.y())};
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
    text->leave();
    shape->leave();
    if (drag == None) hover = None;
    canvas.update();
}

void LayerTool::doubleClick(QPointF at)
{
    if (on == Text) text->doubleClick(at);
}

void LayerTool::emitStroke(bool done)
{
    QJsonObject s{{"do", on == Paint ? "paint" : on == Blur ? "blur"
                         : restoring ? "restore" : "erase"},
                  {"pts", strokePts},
                  {"size", brushOnLayer(content, size, canvas.frame())},
                  {"feather", feather},
                  {"flow", flow}};
    if (on == Paint) s.insert("color", color.name());
    if (on == Blur) s.insert("blur", brushOnLayer(content, blur, canvas.frame()));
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
    if (!isPlain(mods)) return false;
    const bool shift = mods & Qt::ShiftModifier;
    if (!shift && (G::isEnterKey(k) || k == Qt::Key_Escape)) return true;
    if (on == Text) return false;
    if (on == Shape) return shape->wants(k);
    if (on == Move)
        return k == Qt::Key_Left || k == Qt::Key_Right || k == Qt::Key_Up ||
               k == Qt::Key_Down;
    /* With Shift a bracket arrives as the brace it types. */
    return k == Qt::Key_BracketLeft || k == Qt::Key_BracketRight ||
           (shift && (k == Qt::Key_BraceLeft || k == Qt::Key_BraceRight));
}

bool LayerTool::key(QKeyEvent *event)
{
    if (!wants(event)) return false;
    const int k = event->key();
    const bool shift = G::bareModifiers(event) & Qt::ShiftModifier;
    if (G::isEnterKey(k) || k == Qt::Key_Escape) {
        /* A held key has done its work with the first press; mid-gesture neither means
           anything yet. Both are still claimed. */
        if (event->isAutoRepeat() || isDragging()) return true;
        const PixelContent from = start;
        const bool revert = on == Move && k == Qt::Key_Escape && content != start;
        end();
        emit finished(revert, from);
        return true;
    }
    if (on == Shape) { shape->key(k, shift, event->isAutoRepeat()); return true; }
    if (on == Move) {
        if (drag != None) return true;
        const double step = shift ? 10.0 : 1.0;
        const QPointF d = k == Qt::Key_Left  ? QPointF(-step, 0)
                        : k == Qt::Key_Right ? QPointF(step, 0)
                        : k == Qt::Key_Up    ? QPointF(0, -step)
                                             : QPointF(0, step);
        const PixelContent c = moved(content, d, false, canvas.frame());
        if (c == content) return true;
        content = c;
        emit placed(content, true);
        canvas.update();
        return true;
    }
    if (stroking) return true;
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
    The eraser and Blur show the layer's outline too, faintly: outside it a stroke does
    nothing. Paint goes anywhere, so it shows none.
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
    if (on != Paint) {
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
        if (on == Blur) {
            /* A spot with no edge. Not while it blurs: it would hide what it does. */
            if (!stroking) {
                const double dot = qBound(4.0, r * 0.5, 9.0);
                QRadialGradient soft(pointer, dot);
                soft.setColorAt(0.0, QColor(255, 255, 255, 235));
                soft.setColorAt(0.35, QColor(255, 255, 255, 170));
                soft.setColorAt(0.75, QColor(60, 60, 60, 70));
                soft.setColorAt(1.0, QColor(0, 0, 0, 0));
                p->setPen(Qt::NoPen);
                p->setBrush(soft);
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
