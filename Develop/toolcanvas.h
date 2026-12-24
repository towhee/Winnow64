#ifndef TOOLCANVAS_H
#define TOOLCANVAS_H

#include <QLineF>
#include <QPointF>
#include <QSizeF>
#include <Qt>
#include <array>
#include <cmath>
#include <functional>

/*
    WHAT A CANVAS TOOL KNOWS OF THE LOUPE. LayerTool (Develop/Layers/layertool.h) and
    SelectionTool (Develop/selectiontool.h) reach the photo only through this, so their
    tests drive them without a window.
*/
struct ToolCanvas {
    /* Normalized photo coordinates (oriented, uncropped: the masks' space) to viewport
       pixels and back. */
    std::function<QPointF(QPointF)> toView;
    std::function<QPointF(QPointF)> toNorm;
    std::function<QSizeF()>         frame;      // the oriented, uncropped photo, px
    std::function<void()>           update;     // repaint the overlay
    /* Is that viewport pixel on the picture, inside its crop? Not set = always. */
    std::function<bool(QPointF)>    onPicture;
};

namespace ToolBox {

/* The round handle that turns a box: out from the middle of its top edge, away from the
   bottom one. q is the box in viewport pixels, from its top left, clockwise. */
inline constexpr double kStalk = 26.0;

inline QPointF turnHandle(const std::array<QPointF, 4> &q)
{
    const QPointF top = (q[0] + q[1]) / 2.0, bottom = (q[2] + q[3]) / 2.0;
    const double len = QLineF(bottom, top).length();
    if (len < 1e-6) return top - QPointF(0, kStalk);
    return top + (top - bottom) * (kStalk / len);
}

/* The four corners moved outward by `by`, along the sides they are between. */
inline std::array<QPointF, 4> grown(const std::array<QPointF, 4> &q, double by)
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

/* The resize arrow pointing nearest to a direction on screen, of the four Qt has: the
   handles of a turned box keep arrows that say which way they pull. */
inline Qt::CursorShape resizeCursor(QPointF along)
{
    double a = std::atan2(along.y(), along.x()) * 57.29577951308232;
    if (a < 0.0) a += 180.0;
    if (a < 22.5 || a >= 157.5) return Qt::SizeHorCursor;
    if (a < 67.5)  return Qt::SizeFDiagCursor;
    if (a < 112.5) return Qt::SizeVerCursor;
    return Qt::SizeBDiagCursor;
}

} // namespace ToolBox

#endif // TOOLCANVAS_H
