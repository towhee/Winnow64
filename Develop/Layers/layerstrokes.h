#ifndef LAYERSTROKES_H
#define LAYERSTROKES_H

#include <QByteArray>
#include <QColor>
#include <QJsonArray>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTransform>
#include <vector>

/*
    THE BRUSH STROKES ON A PIXEL LAYER. "Strokes" under "Layers in Develop" in
    notes/Documentation.md. Qt and OpenCV, no pixels of its own, so tst_layers can pin it.

    ONE LIST, IN THE ORDER THEY WERE MADE, whatever the tool. Order is the point: an
    eraser over paint takes the paint away, and paint over an erased spot shows. Kept as
    one map of what is erased, laid on last, the second could not be said.

    STROKES STAY STROKES. They are drawn afresh for each render, at that render's own
    size, and never turned into a bitmap: a bitmap of paint is large, every History step
    would have to keep its own, and it would go soft when the layer is scaled up.

    WHERE THEY ARE. In the recipe as JSON, {"strokes":[...]}, each

        {"do": "erase" | "restore" | "paint" | "blur", "pts": [x0,y0,x1,y1,...], "size",
         "feather", "flow", "color": "#rrggbb" (paint), "blur": (blur), "turn": (paint)}

    pts are fractions of the layer's own width and height, so the strokes move, scale and
    turn with it, and may lie outside 0..1. size is the brush's diameter as a percentage
    of the layer's long edge; feather and flow are 0 to 100, as every brush in Winnow has
    them. color is sRGB: what a color dialog gives, and what is read off the photo as it
    is shown. It goes on the layer as a pasted picture of that color would. blur is how
    far it softens: the sigma of a Gaussian, a percentage of the layer's long edge as size
    is, so a layer made larger is as soft as it was for its size. turn, left out when 0, is
    how many degrees the stroke has been turned on its layer: pts are where that put them,
    so it changes nothing in the picture. It is the angle of the box and the handles the
    stroke has when it is selected (strokeitems.h).

    Every History step holds the recipe, so when the JSON gets long the finished strokes
    go to the .wlayers file, packed (LayerAssets::AddStrokes; PixelContent::strokeAsset):
    about 3 bytes a point instead of 18. PACKING CHANGES NOTHING: positions are kept to
    six decimals in both.
*/
namespace LayerStrokes {

/* APPEND ONLY (packed as a byte). */
enum class Do : quint8 { Erase = 0, Restore = 1, Paint = 2, Blur = 3 };
constexpr Do kLastDo = Do::Blur;                    // MOVE when one is added

struct Stroke {
    Do     what = Do::Erase;
    double size = 20.0, feather = 0.0, flow = 100.0;
    QRgb   color = 0xff000000;                      // Paint's
    double blur = 0.0;                              // Blur's
    double turn = 0.0;                              // Paint's, degrees; pts have it already
    std::vector<QPointF> pts;
    bool operator==(const Stroke &o) const
    {
        return what == o.what && size == o.size && feather == o.feather &&
               flow == o.flow && color == o.color && blur == o.blur && turn == o.turn &&
               pts == o.pts;
    }
};
using List = std::vector<Stroke>;

/* ---- In the recipe ---- */

QJsonArray ArrayOf(const QString &json);
QString ToJson(const QJsonArray &strokes);
/* The strokes this build can draw; one it does not know is left out. */
List FromJson(const QString &json);
QJsonArray ToArray(const List &strokes);
/* What was done to the layer but for its erasing and restoring: what a Restore brings
   back. And the paint alone. */
List Kept(const List &strokes);
List PaintIn(const List &strokes);
/* A coordinate as it is stored: six decimals, a hundredth of a pixel on any photo. */
double Settled(double v);

/* `json` without the strokes of `packed` at its start: what is left once those are in the
   file. False, and *rest untouched, when it does not begin with them. Compared as text:
   both were written by ToJson, and every History step is asked. */
bool Without(const QString &json, const QString &packed, QString *rest);

/* ---- In the file ---- */

/* The recipe's JSON is packed once it is longer than this. */
constexpr int kLongJson = 48 * 1024;

QByteArray Pack(const List &strokes);
/* False with *err when the bytes are not a list this build can draw. */
bool Unpack(const QByteArray &bytes, List &strokes, QString *err = nullptr);

/* ---- Drawing ---- */

/* Where a layer's strokes land in a raster of it. */
struct Place {
    QTransform toRaster;        // the layer's own 0..1 coordinates -> raster pixels
    double longEdge = 0.0;      // the layer's long edge there, in pixels
    QPoint origin;              // where the raster starts on the photo at that size, so
                                // that a wide blur is worked out alike in any part of it
};

/* A raster to lay them on: premultiplied RGBA of 16 bits, and beside it, where someone
   asks (null = no one does), the part of each pixel's coverage that is paint. */
struct Planes {
    quint16 *px = nullptr;
    quint16 *painted = nullptr;
};

/*
    Lay strokes from `from` up to `to` on a raster, w x h.

    whole is the same raster with nothing erased, and may be null when no stroke restores:
    a Restore mixes back to it, so it returns exactly what was taken away, paint too, and
    as soft as it had been made. Hence Paint and Blur go on both. Without either in the
    range (Changes), whole is only read.

    Coverage is worked out for many strokes at once, each in the box it touches, and then
    laid on row by row in order. Alone on a thread when the global pool is held to one.

    A BLUR has to see everything under it finished, so it takes its turn alone. It softens
    the premultiplied color and the coverage together: the layer's edge goes soft with its
    pixels, nothing but the layer is looked at, and off the raster there is nothing.
*/
void Lay(const Planes &on, const Planes &whole, int w, int h, const List &strokes,
         size_t from, size_t to, const Place &at);

/* Does any of them bring pixels back (Lay then needs `whole`)? Put paint on? Change what
   a Restore brings back (Paint and Blur do)? */
bool Restores(const List &strokes, size_t from, size_t to);
bool Paints(const List &strokes, size_t from, size_t to);
bool Changes(const List &strokes, size_t from, size_t to);

/* Everything the Paint strokes among them can touch; null = there are none. Not clipped:
   a stroke may run off the raster. */
QRectF PaintBounds(const List &strokes, size_t from, size_t to, const Place &at);

/* What a layer that fills `box` fills with this stroke on it: Paint adds what it touches,
   and Blur spreads what is there. Not clipped. */
QRectF Filled(const QRectF &box, const Stroke &stroke, const Place &at);

/* Does the brush come over the box anywhere along the stroke? */
bool Touches(const Stroke &stroke, const QRectF &box, const Place &at);

/* How far outside a part of the raster the pixels can lie that the blurs bring into it.
   0 = nothing comes from outside. */
double BlurReach(const QRectF &window, const List &strokes, const Place &at);

/* A color as the layers hold pixels (PixelLayer): Rec.2020 primaries, gamma 2.2. */
void InLayer(QRgb color, quint16 out[3]);

} // namespace LayerStrokes

#endif // LAYERSTROKES_H
