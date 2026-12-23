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
