#ifndef COLORSAMPLE_H
#define COLORSAMPLE_H

#include "Develop/editrotate.h"
#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <algorithm>
#include <cmath>

/*
    A COLOR SAMPLE -- a numbered point on a photo and the color found there.

    Made by the color sampler (C in Develop), read by everything else: the sampler button's
    menu, the Sample Details window and the color buttons' popup. ColorSamples
    (Develop/Samples/colorsamples.h) holds the list; this header is the data and the pure
    functions on it, so tst_colorsamples can pin them.

    at    in MASK SPACE (the whole photo as it stands upright, before the crop), so a
          point stays on its subject when the photo is cropped or straightened.
    was   the color when the point was placed: where its trail on the wheel starts.
    now   the color there in the picture on screen. Not stored.

    Colors are sRGB-encoded, 0 to 1, as the rendered picture is.

    THE NUMBER is the point's name. It is never changed: a new point takes the lowest
    free one, so deleting 2 of 3 leaves 1 and 3.
*/
struct ColorSample
{
    int number = 0;
    QPointF at;
    float was[3] = {0.0f, 0.0f, 0.0f};
    float now[3] = {0.0f, 0.0f, 0.0f};
    bool inFrame = true;            // false: cropped away, so `now` is the last one seen
};

namespace ColorSampling {

constexpr int kMaxSamples = 10;         // points and colors together: ColorSamples::isFull
/* The highest number that is read. The limit was 20 points until 2026-12-31, and reading
   fewer would drop the others from the sidecar at the next save. */
constexpr int kMaxNumber = 20;

/* The lowest number not in use, or 0 when there is no room for another point. */
inline int nextNumber(const QVector<ColorSample> &points)
{
    for (int n = 1; n <= kMaxNumber; ++n) {
        const bool used = std::any_of(points.cbegin(), points.cend(),
                                      [n](const ColorSample &s) { return s.number == n; });
        if (!used) return n;
    }
    return 0;
}

/* "number,x,y,r,g,b" per point, joined by ";" -- the sidecar's winnow:Samples. Empty for
   no points, which removes the attribute. */
inline QString encode(const QVector<ColorSample> &points)
{
    QStringList out;
    for (const ColorSample &s : points) {
        QStringList f{QString::number(s.number), QString::number(s.at.x(), 'f', 5),
                      QString::number(s.at.y(), 'f', 5)};
        for (float v : s.was) f << QString::number(double(v), 'f', 4);
        out << f.join(',');
    }
    return out.join(';');
}

/* A sidecar can be damaged or edited by hand: a point that does not read whole, is off
   the photo or repeats a number is left out, and the others stand. */
inline QVector<ColorSample> decode(const QString &text)
{
    QVector<ColorSample> out;
    for (const QString &item : text.split(';', Qt::SkipEmptyParts)) {
        const QStringList f = item.split(',');
        if (f.size() != 6 || out.size() >= kMaxNumber) continue;
        ColorSample s;
        bool good = false;
        s.number = f.at(0).toInt(&good);
        if (!good || s.number < 1 || s.number > kMaxNumber) continue;
        double v[5];
        for (int k = 0; k < 5 && good; ++k) {
            v[k] = f.at(k + 1).toDouble(&good);
            good = good && v[k] >= 0.0 && v[k] <= 1.0;      // false for a NaN too
        }
        if (!good) continue;
        if (std::any_of(out.cbegin(), out.cend(), [&s](const ColorSample &o) {
                return o.number == s.number; })) continue;
        s.at = QPointF(v[0], v[1]);
        for (int k = 0; k < 3; ++k) s.was[k] = s.now[k] = float(v[k + 2]);
        out << s;
    }
    return out;
}

/* The photo was turned: 90, 180 or 270 degrees clockwise. */
inline void turn(QVector<ColorSample> &points, int degrees)
{
    for (ColorSample &s : points) s.at = EditRotate::point(s.at.x(), s.at.y(), degrees);
}

/* How far a sample reaches from its middle pixel. A fixed part of the picture, not a
   number of pixels: a slider drag shows a small render and the pause after it the full
   one, and a reading must not jump between the two. 5 x 5 on a 2500 pixel render. */
inline int reach(int w, int h)
{
    return std::max(0, int(std::lround(std::max(w, h) * 0.0008)));
}

/* The mean color at (nx, ny), 0 to 1 across the image as it is. */
inline bool meanAt(const QImage &im, double nx, double ny, double rgb[3])
{
    if (im.isNull()) return false;
    const int w = im.width(), h = im.height();
    const int cx = std::clamp(int(nx * w), 0, w - 1);
    const int cy = std::clamp(int(ny * h), 0, h - 1);
    const int d = reach(w, h);
    double sum[3] = {0.0, 0.0, 0.0};
    int n = 0;
    for (int y = std::max(0, cy - d); y <= std::min(h - 1, cy + d); ++y)
        for (int x = std::max(0, cx - d); x <= std::min(w - 1, cx + d); ++x) {
            const QRgb p = im.pixel(x, y);
            sum[0] += qRed(p);
            sum[1] += qGreen(p);
            sum[2] += qBlue(p);
            ++n;
        }
    for (int k = 0; k < 3; ++k) rgb[k] = sum[k] / n / 255.0;
    return true;
}

/* rgb 0 to 1 -> R G B in percent, H in degrees, S and L in percent (HSL). Everything
   that shows a sample's numbers starts from this, so they always agree. */
inline void exactValues(const float rgb[3], double out[6])
{
    float c[3];
    for (int k = 0; k < 3; ++k) c[k] = std::clamp(rgb[k], 0.0f, 1.0f);
    const float mx = std::max({c[0], c[1], c[2]}), mn = std::min({c[0], c[1], c[2]});
    const float d = mx - mn, l = (mx + mn) / 2.0f;
    float h = 0.0f, s = 0.0f;
    if (d > 1e-6f) {
        s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
        if (mx == c[0])      h = 60.0f * (c[1] - c[2]) / d;
        else if (mx == c[1]) h = 60.0f * ((c[2] - c[0]) / d + 2.0f);
        else                 h = 60.0f * ((c[0] - c[1]) / d + 4.0f);
        if (h < 0.0f) h += 360.0f;
    }
    for (int k = 0; k < 3; ++k) out[k] = c[k] * 100.0f;
    out[3] = h;
    out[4] = s * 100.0f;
    out[5] = l * 100.0f;
}

/* The same in whole numbers. */
inline void values(const float rgb[3], int out[6])
{
    double v[6];
    exactValues(rgb, v);
    for (int k = 0; k < 6; ++k) out[k] = int(std::lround(v[k]));
    out[3] %= 360;                                      // 359.6 is 0, not 360
}

/* As they are shown: "33.2%", and the hue "118°". Without units for a spreadsheet,
   which could not calculate with them. */
inline QStringList valueTexts(const float rgb[3], bool units = true)
{
    double v[6];
    exactValues(rgb, v);
    QStringList out;
    for (int k = 0; k < 6; ++k)
        out << (k == 3 ? QString::number(std::lround(v[k]) % 360)
                             + (units ? QString(QChar(0x00B0)) : QString())
                       : QString::number(v[k], 'f', 1) + (units ? "%" : ""));
    return out;
}

/* What other apps take: #rrggbb, and CSS with R G B from 0 to 255. */
inline QString hexText(const float rgb[3])
{
    QString out = QStringLiteral("#");
    for (int k = 0; k < 3; ++k)
        out += QString("%1").arg(int(std::lround(std::clamp(rgb[k], 0.0f, 1.0f) * 255.0f)),
                                 2, 16, QChar('0'));
    return out;
}

inline QString rgbText(const float rgb[3])
{
    int v[3];
    for (int k = 0; k < 3; ++k)
        v[k] = int(std::lround(std::clamp(rgb[k], 0.0f, 1.0f) * 255.0f));
    return QString("rgb(%1, %2, %3)").arg(v[0]).arg(v[1]).arg(v[2]);
}

inline QString hslText(const float rgb[3])
{
    int v[6];
    values(rgb, v);
    return QString("hsl(%1, %2%, %3%)").arg(v[3]).arg(v[4]).arg(v[5]);
}

/* Tab-separated, for a spreadsheet. */
inline QString headerText() { return QStringLiteral("Sample\tR\tG\tB\tH\tS\tL"); }

inline QString rowText(const QString &name, const float rgb[3])
{
    return (QStringList{name} + valueTexts(rgb, false)).join('\t');
}

}  // namespace ColorSampling

#endif // COLORSAMPLE_H
