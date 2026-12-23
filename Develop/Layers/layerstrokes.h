#ifndef LAYERSTROKES_H
#define LAYERSTROKES_H

#include <QByteArray>
#include <QJsonArray>
#include <QPointF>
#include <QString>
#include <QTransform>
#include <vector>

/*
    THE BRUSH STROKES ON A PIXEL LAYER. "Strokes" under "Layers in Develop" in
    notes/Documentation.md. Qt only, no pixels of its own, so tst_layers can pin it.

    ONE LIST, IN THE ORDER THEY WERE MADE, whatever the tool. Order is the point: an
    eraser over paint takes the paint away, and paint over an erased spot shows. Kept as
    one map of what is erased, laid on last, the second could not be said.

    STROKES STAY STROKES. They are drawn afresh for each render, at that render's own
    size, and never turned into a bitmap: a bitmap of paint is large, every History step
    would have to keep its own, and it would go soft when the layer is scaled up.

    WHERE THEY ARE. In the recipe as JSON, {"strokes":[...]}, each

        {"do": "erase" | "restore", "pts": [x0,y0,x1,y1,...], "size", "feather", "flow"}

    pts are fractions of the layer's own width and height, so the strokes move, scale and
    turn with it, and may lie outside 0..1. size is the brush's diameter as a percentage
    of the layer's long edge; feather and flow are 0 to 100, as every brush in Winnow has
    them.

    Every History step holds the recipe, so when the JSON gets long the finished strokes
    go to the .wlayers file, packed (LayerAssets::AddStrokes; PixelContent::strokeAsset):
    about 3 bytes a point instead of 18. PACKING CHANGES NOTHING: positions are kept to
    six decimals in both.
*/
namespace LayerStrokes {

/* APPEND ONLY (packed as a byte). */
enum class Do : quint8 { Erase = 0, Restore = 1 };
constexpr Do kLastDo = Do::Restore;                 // MOVE when one is added

struct Stroke {
    Do     what = Do::Erase;
    double size = 20.0, feather = 0.0, flow = 100.0;
    std::vector<QPointF> pts;
    bool operator==(const Stroke &o) const
    {
        return what == o.what && size == o.size && feather == o.feather &&
               flow == o.flow && pts == o.pts;
    }
};
using List = std::vector<Stroke>;

/* ---- In the recipe ---- */

QJsonArray ArrayOf(const QString &json);
QString ToJson(const QJsonArray &strokes);
/* The strokes this build can draw; one it does not know is left out. */
List FromJson(const QString &json);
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
};

/*
    Lay strokes from `from` up to `to` on a raster, w x h, premultiplied RGBA of 16 bits.
    whole is the same raster with nothing erased, and may be null when no stroke restores:
    a Restore mixes back to it, so it returns exactly what was taken away.

    Coverage is worked out for many strokes at once, each in the box it touches, and then
    laid on row by row in order. Alone on a thread when the global pool is held to one.
*/
void Lay(quint16 *px, const quint16 *whole, int w, int h, const List &strokes,
         size_t from, size_t to, const Place &at);

/* Does any of them bring pixels back (Lay then needs `whole`)? */
bool Restores(const List &strokes, size_t from, size_t to);

} // namespace LayerStrokes

#endif // LAYERSTROKES_H
