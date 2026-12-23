#ifndef SELECTIONMASK_H
#define SELECTIONMASK_H

#include "Develop/maskfalloff.h"
#include "Develop/maskfeather.h"
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <opencv2/imgproc.hpp>

/*
    LASSO and MARQUEE (MaskTool::Lasso, MaskTool::Marquee): areas the user draws round,
    as a selection is drawn in Photoshop. Both start hard edged, and their Feather is the
    Gaussian of Develop/maskfeather.h, so the same value is the same softness on either.

    MARQUEE, a rectangle. paramsJson, the Radial gradient's keys and rotation rule:
        cx,cy   the center, normalized
        rx,ry   HALF the width as a fraction of the frame's width, and half the height of
                its height
        angle   degrees, clockwise
    No rx or ry: nothing drawn yet, and the submask covers nothing. A Gaussian blur of a
    rectangle is the product of two differences of the Gaussian CDF, so its coverage is
    exact per pixel and no buffer is blurred. Edge moves the four sides and keeps the
    corners square.

    LASSO, closed outlines. paramsJson:
        outlines  [{"pts": [x,y,x,y,...], "cut": true}, ...], normalized, laid down in
                  order: an outline adds what it encloses, a "cut" one takes it away
    Drawn anti-aliased into the mask buffer, then feathered. An outline that crosses
    itself is filled right through (winding), so a loose end leaves no hole.

    Header-only. The render (MW buildMaskBuffer) and the canvas (SelectionTool) share it.
    "Pixels" are those of the oriented, uncropped frame at whatever size is in hand.
*/
namespace SelectionMask {

constexpr double kRadians = 0.017453292519943295;

/* The feather's sigma in pixels, by the AI masks' rule. */
inline double sigmaPx(double featherPct, QSizeF frame)
{
    if (featherPct < MaskFeather::kMinFeather) return 0.0;
    return MaskFeather::kSigmaAt100 * std::clamp(featherPct / 100.0, 0.0, 1.0)
           * std::min(frame.width(), frame.height());
}

/* ---- Marquee ---- */

struct Box {                            // pixels
    QPointF c;
    double hw = 0.0, hh = 0.0;          // half extents along its own axes
    double angle = 0.0;                 // degrees, clockwise

    bool isValid() const { return hw > 0.0 && hh > 0.0; }
    QPointF along() const { return {std::cos(angle * kRadians), std::sin(angle * kRadians)}; }
    QPointF toLocal(QPointF p) const
    {
        const QPointF u = along(), d = p - c;
        return {d.x() * u.x() + d.y() * u.y(), -d.x() * u.y() + d.y() * u.x()};
    }
    QPointF fromLocal(QPointF l) const
    {
        const QPointF u = along();
        return c + QPointF(l.x() * u.x() - l.y() * u.y(), l.x() * u.y() + l.y() * u.x());
    }
};

/* The same rectangle at another size. Normalized is the size 1 x 1: half extents as a
   fraction of the frame's width and height, the angle untouched, as in the paramsJson. */
inline Box scaled(Box b, double sx, double sy)
{
    b.c = QPointF(b.c.x() * sx, b.c.y() * sy);
    b.hw *= sx;
    b.hh *= sy;
    return b;
}

inline Box boxFromJson(const QJsonObject &o, QSizeF frame)
{
    Box b;
    if (!o.contains("cx") || !o.contains("cy") || !o.contains("rx") || !o.contains("ry"))
        return b;
    b.c = QPointF(o["cx"].toDouble(), o["cy"].toDouble());
    b.hw = o["rx"].toDouble();
    b.hh = o["ry"].toDouble();
    b.angle = o["angle"].toDouble();
    return scaled(b, frame.width(), frame.height());
}

inline QJsonObject boxToJson(const Box &b, QSizeF frame)
{
    if (!b.isValid() || frame.isEmpty()) return QJsonObject();
    return {{"cx", b.c.x() / frame.width()}, {"cy", b.c.y() / frame.height()},
            {"rx", b.hw / frame.width()},    {"ry", b.hh / frame.height()},
            {"angle", b.angle}};
}

/* Its handles: corners from the top left, clockwise, then sides from the top. */
enum Handle { None = -1, TopLeft, TopRight, BottomRight, BottomLeft,
              Top, Right, Bottom, Left, Turn, Inside };

/* Where a corner or side handle sits, in half extents. */
inline QPointF handleSign(int h)
{
    static const QPointF at[8] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1},
                                  {0, -1}, {1, 0}, {0, 1}, {-1, 0}};
    return (h >= TopLeft && h <= Left) ? at[h] : QPointF();
}

inline QPointF handlePoint(const Box &b, int h)
{
    const QPointF s = handleSign(h);
    return b.fromLocal({s.x() * b.hw, s.y() * b.hh});
}

/* A new box from the pressed point to the pointer, its sides along `across` (the screen's
   x axis on the photo, so it is square to the view when the photo is straightened). */
inline Box drawn(QPointF from, QPointF to, QPointF across, bool square)
{
    const double len = std::hypot(across.x(), across.y());
    const QPointF u = len > 1e-9 ? across / len : QPointF(1, 0);
    const QPointF v(-u.y(), u.x()), d = to - from;
    double ex = d.x() * u.x() + d.y() * u.y(), ey = d.x() * v.x() + d.y() * v.y();
    if (square) {
        const double m = std::max(std::abs(ex), std::abs(ey));
        ex = std::copysign(m, ex);
        ey = std::copysign(m, ey);
    }
    Box b;
    b.c = from + (u * ex + v * ey) / 2.0;
    b.hw = std::abs(ex) / 2.0;
    b.hh = std::abs(ey) / 2.0;
    b.angle = std::atan2(u.y(), u.x()) / kRadians;
    /* Half a turn is the same rectangle: keep the angle small (a mirrored view). */
    if (b.angle > 90.0) b.angle -= 180.0;
    else if (b.angle <= -90.0) b.angle += 180.0;
    return b;
}

/* Handle h dragged to p. The opposite corner or side stays put; keepShape scales both
   ways alike. Dragged past the far side, the box turns over rather than vanishing. */
inline Box resized(Box b, int h, QPointF p, bool keepShape)
{
    constexpr double kMinHalf = 0.5;
    const QPointF s = handleSign(h);
    if (s.isNull() || !b.isValid()) return b;
    const QPointF fixed(-s.x() * b.hw, -s.y() * b.hh), l = b.toLocal(p);
    double ex = s.x() != 0.0 ? l.x() - fixed.x() : 0.0;     // from the fixed side
    double ey = s.y() != 0.0 ? l.y() - fixed.y() : 0.0;
    double hw = s.x() != 0.0 ? std::max(kMinHalf, std::abs(ex) / 2.0) : b.hw;
    double hh = s.y() != 0.0 ? std::max(kMinHalf, std::abs(ey) / 2.0) : b.hh;
    if (keepShape) {
        const double k = s.x() == 0.0 ? hh / b.hh
                       : s.y() == 0.0 ? hw / b.hw : std::max(hw / b.hw, hh / b.hh);
        hw = b.hw * k;
        hh = b.hh * k;
    }
    const QPointF mid(s.x() != 0.0 ? fixed.x() + std::copysign(hw, ex) : 0.0,
                      s.y() != 0.0 ? fixed.y() + std::copysign(hh, ey) : 0.0);
    b.c = b.fromLocal(mid);
    b.hw = hw;
    b.hh = hh;
    return b;
}

inline Box turned(Box b, QPointF from, QPointF to, bool snap)
{
    const QPointF a = from - b.c, z = to - b.c;
    double deg = b.angle + (std::atan2(z.y(), z.x()) - std::atan2(a.y(), a.x())) / kRadians;
    if (snap) deg = std::round(deg / 15.0) * 15.0;
    b.angle = std::remainder(deg, 360.0);
    return b;
}

inline QPointF straightened(QPointF delta, bool straight)
{
    if (!straight) return delta;
    return std::abs(delta.x()) >= std::abs(delta.y()) ? QPointF(delta.x(), 0)
                                                      : QPointF(0, delta.y());
}

/* The rectangle's coverage, worked out once and read per pixel. */
struct BoxCoverage {
    Box box;
    QPointF u;                          // its x axis
    double invSigma = 0.0;              // 0 = hard

    /* One axis: how much of the interval -h..h reaches a pixel x from its middle. */
    double across(double x, double h) const
    {
        if (invSigma <= 0.0)            // the part of the pixel inside
            return std::max(0.0, std::min(x + 0.5, h) - std::max(x - 0.5, -h));
        return MaskFalloff::cdf((x + h) * invSigma) - MaskFalloff::cdf((x - h) * invSigma);
    }
    double at(double px, double py) const
    {
        const double dx = px - box.c.x(), dy = py - box.c.y();
        const double a = across(dx * u.x() + dy * u.y(), box.hw);
        return a <= 0.0 ? 0.0 : a * across(-dx * u.y() + dy * u.x(), box.hh);
    }
};

/* False when there is no box: the submask then has no effect. One that Edge has shrunk to
   nothing still counts, and covers nothing. */
inline bool coverageOf(const Box &b, double featherPct, double edgePx, QSizeF frame,
                       BoxCoverage &out)
{
    if (!b.isValid()) return false;
    out.box = b;
    out.box.hw = std::max(0.0, b.hw + edgePx);
    out.box.hh = std::max(0.0, b.hh + edgePx);
    out.u = b.along();
    const double s = sigmaPx(featherPct, frame);
    /* The pixel's own width added in: a feather of a fraction of a pixel stays smooth. */
    out.invSigma = s > 0.0 ? 1.0 / std::sqrt(s * s + 1.0 / 12.0) : 0.0;
    return true;
}

/* ---- Lasso ---- */

struct Outline {
    QPolygonF pts;                      // normalized; the first point is not repeated
    bool cut = false;
};

inline QVector<Outline> outlinesFrom(const QString &paramsJson)
{
    QVector<Outline> out;
    const QJsonArray list = QJsonDocument::fromJson(paramsJson.toUtf8())
                                .object().value("outlines").toArray();
    for (const QJsonValue &v : list) {
        const QJsonObject o = v.toObject();
        const QJsonArray p = o.value("pts").toArray();
        Outline l;
        l.cut = o.value("cut").toBool(false);
        for (int i = 0; i + 1 < p.size(); i += 2)
            l.pts << QPointF(p.at(i).toDouble(), p.at(i + 1).toDouble());
        if (l.pts.size() >= 3) out << l;
    }
    return out;
}

/* Six decimals: a hundredth of a pixel on any photo, and half the text. */
inline double rounded(double v) { return std::round(v * 1e6) / 1e6; }

inline QString paramsOf(const QVector<Outline> &outlines)
{
    QJsonArray list;
    for (const Outline &l : outlines) {
        QJsonArray p;
        for (const QPointF &q : l.pts) { p.append(rounded(q.x())); p.append(rounded(q.y())); }
        QJsonObject o{{"pts", p}};
        if (l.cut) o.insert("cut", true);
        list.append(o);
    }
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"outlines", list}})
                                 .toJson(QJsonDocument::Compact));
}

/* A freehand outline is a point every couple of screen pixels, and all of them go in the
   sidecar and every History step: keep the ones that shape it, to within tol pixels. */
inline QPolygonF simplified(const QPolygonF &norm, QSizeF frame, double tolPx)
{
    if (norm.size() < 4 || tolPx <= 0.0 || frame.isEmpty()) return norm;
    std::vector<cv::Point2f> in, out;
    in.reserve(size_t(norm.size()));
    for (const QPointF &p : norm)
        in.emplace_back(float(p.x() * frame.width()), float(p.y() * frame.height()));
    cv::approxPolyDP(in, out, tolPx, true);
    if (out.size() < 3) return norm;
    QPolygonF kept;
    for (const cv::Point2f &p : out)
        kept << QPointF(p.x / frame.width(), p.y / frame.height());
    return kept;
}

/* Output-normalized to work-normalized: the inverse of buildMaskBuffer's mapping. */
inline QPointF toWork(QPointF n, int degrees)
{
    switch (degrees) {
        case 90:  return {n.y(), 1.0 - n.x()};
        case 180: return {1.0 - n.x(), 1.0 - n.y()};
        case 270: return {1.0 - n.y(), n.x()};
        default:  return n;
    }
}

/* The outlines' coverage over the whole unrotated w x h frame, feathered. */
inline std::vector<float> rasterize(const QVector<Outline> &outlines, int w, int h,
                                    int degrees, double featherPct)
{
    std::vector<float> out(size_t(std::max(0, w)) * size_t(std::max(0, h)), 0.0f);
    if (w <= 0 || h <= 0 || outlines.isEmpty()) return out;
    QImage img(w, h, QImage::Format_Grayscale8);
    if (img.isNull()) return out;
    img.fill(0);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        for (const Outline &l : outlines) {
            QPolygonF poly;
            for (const QPointF &n : l.pts) {
                const QPointF q = toWork(n, degrees);
                poly << QPointF(q.x() * w, q.y() * h);
            }
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);
            path.addPolygon(poly);
            path.closeSubpath();
            p.fillPath(path, l.cut ? Qt::black : Qt::white);
        }
    }
    for (int y = 0; y < h; ++y) {
        const uchar *src = img.constScanLine(y);
        float *dst = out.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) dst[x] = src[x] / 255.0f;
    }
    MaskFeather::blurInPlace(out, w, h, featherPct);
    return out;
}

} // namespace SelectionMask

#endif // SELECTIONMASK_H
