#include "Develop/Layers/itempicker.h"
#include "Develop/Layers/layeritems.h"
#include "Main/global.h"
#include <QPainter>
#include <QPolygonF>
#include <cmath>

namespace {

/* Viewport pixels. */
constexpr double kOut = 5.0;        // the border is this far outside the item
constexpr double kReach = 4.0;      // ...and a click this far outside the border is on it

double Dot(QPointF a, QPointF b) { return QPointF::dotProduct(a, b); }

/* The four corners moved outward by `by`, along the sides they are between. */
std::array<QPointF, 4> Grown(const std::array<QPointF, 4> &q, double by)
{
    auto along = [](QPointF d) {
        const double len = std::hypot(d.x(), d.y());
        return len > 1e-9 ? d / len : QPointF();
    };
    QPointF x = along(q[1] - q[0]), y = along(q[3] - q[0]);
    /* A level line has no height, and a point neither. */
    if (x.isNull()) x = y.isNull() ? QPointF(1, 0) : QPointF(y.y(), -y.x());
    if (y.isNull()) y = QPointF(-x.y(), x.x());
    x *= by;
    y *= by;
    return {q[0] - x - y, q[1] + x - y, q[2] + x + y, q[3] - x + y};
}

/* Is p in the box with these corners? They are a rectangle's, turned any way. */
bool Holds(const std::array<QPointF, 4> &q, QPointF p)
{
    const QPointF x = q[1] - q[0], y = q[3] - q[0], d = p - q[0];
    const double u = Dot(d, x), v = Dot(d, y);
    return u >= 0.0 && u <= Dot(x, x) && v >= 0.0 && v <= Dot(y, y);
}

double AreaOf(const std::array<QPointF, 4> &q)
{
    return QLineF(q[0], q[1]).length() * QLineF(q[0], q[3]).length();
}

} // namespace

ItemPicker::ItemPicker(const ToolCanvas &canvas, QObject *parent)
    : QObject(parent), canvas(canvas)
{
}

void ItemPicker::setContent(const PixelContent &c, const QVector<int> &now)
{
    const QSizeF f = canvas.frame();
    if (c == content && f == frame && now == selected) return;
    const bool same = c == content && f == frame;
    content = c;
    frame = f;
    selected = now;
    if (!same) layOut();
    canvas.update();
}

void ItemPicker::layOut()
{
    const auto had = items.size();
    items.clear();
    if (content.w > 0 && !frame.isEmpty()) {
        if (content.isDrawing()) {
            if (const auto all = LayerDrawing::ReadItems(content.drawing))
                for (int i = 0; i < int(all->size()); ++i) {
                    const LayerDrawing::Item &item = all->at(size_t(i));
                    if (!item.drawing || LayerDrawing::Bounds(*item.drawing).isEmpty())
                        continue;                   // one that cannot be read
                    items.push_back({i, LayerTransform::corners(
                        LayerItems::alone(content, item, frame), frame)});
                }
        }
        else if (content.isPaint() && !content.paintBox.isEmpty())
            items.push_back({0, LayerTransform::corners(content, frame)});
    }
    /* The pointer may be on another one now, or on none: they changed, or it is another
       layer. */
    if (hover >= 0) hover = itemAt(pointer);
    if (items.size() != had) pressed = -1;
}

ItemPicker::Quad ItemPicker::border(const One &one) const
{
    Quad q;
    for (size_t k = 0; k < 4; ++k)
        q[k] = canvas.toView(QPointF(one.corners[k].x() / frame.width(),
                                     one.corners[k].y() / frame.height()));
    return Grown(q, kOut);
}

int ItemPicker::itemAt(QPointF at) const
{
    /* Beside the picture, or in what the crop takes off, there is nothing to see. */
    if (canvas.onPicture && !canvas.onPicture(at)) return -1;
    int best = -1;
    double least = 0.0;
    for (const One &one : items) {
        const Quad q = border(one);
        if (!Holds(Grown(q, kReach), at)) continue;
        const double area = AreaOf(q);
        if (best >= 0 && area > least) continue;    // of two as large, the upper one
        best = one.index;
        least = area;
    }
    return best;
}

/* ---- Mouse ---- */

void ItemPicker::hoverAt(QPointF at)
{
    pointer = at;
    const int now = itemAt(at);
    if (now == hover) return;
    hover = now;
    canvas.update();
}

void ItemPicker::leave()
{
    if (hover < 0) return;
    hover = -1;
    canvas.update();
}

bool ItemPicker::press(QPointF at)
{
    pressed = itemAt(at);
    return pressed >= 0;
}

void ItemPicker::release(QPointF at, bool toggle)
{
    const int was = pressed;
    pressed = -1;
    if (was >= 0 && itemAt(at) == was) emit clicked(was, toggle);
}

/* ---- Drawing ---- */

void ItemPicker::paint(QPainter *p)
{
    if (items.empty()) return;
    p->save();
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setBrush(Qt::NoBrush);
    /* Dark under light, as the tools draw theirs. A selected one is blue, as the handle
       in hand is, so that it differs from one the pointer is only on. */
    for (const One &one : items) {
        const bool on = selected.contains(one.index);
        if (!on && one.index != hover) continue;
        const Quad q = border(one);
        const QPolygonF box(QList<QPointF>{q[0], q[1], q[2], q[3]});
        p->setPen(QPen(QColor(0, 0, 0, on ? 170 : 110), on ? 4.0 : 3.0));
        p->drawPolygon(box);
        p->setPen(QPen(on ? G::appleBlue : QColor(255, 255, 255, 220), on ? 2.0 : 1.2));
        p->drawPolygon(box);
    }
    p->restore();
}
