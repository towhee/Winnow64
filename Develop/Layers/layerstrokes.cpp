#include "Develop/Layers/layerstrokes.h"
#include "Develop/Layers/layersoft.h"
#include "Develop/Layers/layerutil.h"
#include "Develop/brushstamp.h"
#include "Develop/colorspace.h"
#include <QDataStream>
#include <QIODevice>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <algorithm>
#include <cmath>

using LayerSoft::Soft;
using LayerSoft::Softened;
using LayerUtil::EachOf;
using LayerUtil::GetVar;
using LayerUtil::PutVar;

namespace {

constexpr quint8 kPackVersion = 1, kPackTurned = 2;     // 2: a Paint stroke has its turn
constexpr double kUnit = 1e6;                       // Settled's six decimals

const char kHead[] = "{\"strokes\":[";

/* One stroke's coverage (0..1), in the part of the raster it touches. */
struct Cover {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<float> a;
};

struct Box { int x0 = 0, y0 = 0, x1 = 0, y1 = 0; };

double RadiusOf(const LayerStrokes::Stroke &s, const LayerStrokes::Place &at)
{
    return s.size / 200.0 * at.longEdge;
}

/* A Blur stroke's sigma in pixels of the raster, and as far as it can carry a pixel: the
   end of OpenCV's kernel. */
double SigmaOf(const LayerStrokes::Stroke &s, const LayerStrokes::Place &at)
{
    return std::clamp(s.blur, 0.0, 100.0) / 100.0 * at.longEdge;
}

double SpreadOf(const LayerStrokes::Stroke &s, const LayerStrokes::Place &at)
{
    const double sigma = SigmaOf(s, at);
    return sigma < LayerSoft::kFaintest ? 0.0 : std::ceil(4.0 * sigma) + 1.0;
}

/* What a stroke covers, unclipped. */
QRectF BoundsOf(const LayerStrokes::Stroke &s, const LayerStrokes::Place &at)
{
    if (s.pts.empty()) return QRectF();
    QPointF p = at.toRaster.map(s.pts[0]);
    double x0 = p.x(), x1 = x0, y0 = p.y(), y1 = y0;
    for (size_t i = 1; i < s.pts.size(); ++i) {
        p = at.toRaster.map(s.pts[i]);
        x0 = std::min(x0, p.x()); x1 = std::max(x1, p.x());
        y0 = std::min(y0, p.y()); y1 = std::max(y1, p.y());
    }
    const double r = RadiusOf(s, at);
    return QRectF(QPointF(x0 - r, y0 - r), QPointF(x1 + r, y1 + r));
}

/* The pixels of the raster a stroke can touch; x1 <= x0 = none. */
Box BoxOf(const LayerStrokes::Stroke &s, const LayerStrokes::Place &at, int w, int h)
{
    Box b;
    const QRectF r = BoundsOf(s, at);
    if (r.isNull()) return b;
    /* Clamped before the cast: a stroke may lie far outside. */
    auto within = [](double v, int top) { return std::clamp(v, 0.0, double(top)); };
    b.x0 = int(std::floor(within(r.left() - 1.0, w)));
    b.y0 = int(std::floor(within(r.top() - 1.0, h)));
    b.x1 = int(std::ceil(within(r.right() + 1.0, w)));
    b.y1 = int(std::ceil(within(r.bottom() + 1.0, h)));
    return b;
}

/* The dabs of BrushStamp::rasterize, in the box alone. */
Cover CoverOf(const LayerStrokes::Stroke &s, const LayerStrokes::Place &at, const Box &b)
{
    Cover c;
    if (b.x1 <= b.x0 || b.y1 <= b.y0) return c;
    c.x = b.x0;
    c.y = b.y0;
    c.w = b.x1 - b.x0;
    c.h = b.y1 - b.y0;
    c.a.assign(size_t(c.w) * size_t(c.h), 0.0f);
    const double radius = RadiusOf(s, at);
    const double f = std::clamp(s.feather / 100.0, 0.0, 1.0);
    const QPointF corner(c.x, c.y);
    QPointF prev = at.toRaster.map(s.pts[0]) - corner;
    BrushStamp::dabMax(c.a.data(), c.w, c.h, prev.x(), prev.y(), radius, f);
    double carry = 0.0;
    for (size_t i = 1; i < s.pts.size(); ++i) {
        const QPointF cur = at.toRaster.map(s.pts[i]) - corner;
        carry = BrushStamp::segmentMax(c.a.data(), c.w, c.h, prev, cur, radius, f, nullptr,
                                       carry);
        prev = cur;
    }
    if (carry > 0.0)                            // the last point, where the pointer is
        BrushStamp::dabMax(c.a.data(), c.w, c.h, prev.x(), prev.y(), radius, f);
    return c;
}

/* Where a stroke's part of row y starts in a plane of nc channels. */
size_t RowAt(int nc, int w, int y, const Cover &c)
{
    return (size_t(y) * size_t(w) + size_t(c.x)) * size_t(nc);
}

/* Row y of a plane of nc channels under one stroke: toward `to`, the same for every
   pixel, or toward `back`, a row of such pixels that starts where the stroke does.
   Premultiplied, so all channels go alike. */
void MixRow(quint16 *plane, int nc, int w, int y, const Cover &c, float flow,
            const quint16 *to, const quint16 *back)
{
    const float *a = c.a.data() + size_t(y - c.y) * size_t(c.w);
    quint16 *p = plane + RowAt(nc, w, y, c);
    for (int x = 0; x < c.w; ++x, p += nc, back += back ? nc : 0) {
        const float k = flow * a[x];
        if (k <= 0.0f) continue;
        for (int ch = 0; ch < nc; ++ch) {
            const float was = p[ch];
            p[ch] = quint16(was + (float(back ? back[ch] : to[ch]) - was) * k + 0.5f);
        }
    }
}

/* A Blur stroke on one plane. */
void SoftenUnder(quint16 *plane, int nc, int w, int h, const Cover &c, float flow,
                 double sigma, QPoint origin)
{
    if (!plane || c.a.empty()) return;
    const Soft soft = Softened(plane, nc, w, h, QRect(c.x, c.y, c.w, c.h), sigma, origin);
    constexpr int kBand = 32;
    EachOf((c.h + kBand - 1) / kBand, [&](int band) {
        std::vector<quint16> row(size_t(c.w) * size_t(nc));
        for (int y = band * kBand; y < std::min(c.h, (band + 1) * kBand); ++y) {
            soft.row(c.x, c.y + y, c.w, row.data());
            MixRow(plane, nc, w, c.y + y, c, flow, nullptr, row.data());
        }
    });
}

/* One stroke of a list being laid, with its paint ready. */
struct Ink {
    float flow = 1.0f;
    quint16 px[4] = {0, 0, 0, 0};           // what it mixes toward; none = erases
    quint16 painted = 0;
};

Ink InkOf(const LayerStrokes::Stroke &s)
{
    Ink ink;
    ink.flow = float(std::clamp(s.flow / 100.0, 0.0, 1.0));
    if (s.what == LayerStrokes::Do::Paint) {
        LayerStrokes::InLayer(s.color, ink.px);
        ink.px[3] = ink.painted = 65535;
    }
    return ink;
}

} // namespace

namespace LayerStrokes {

/* ---- In the recipe ---- */

double Settled(double v)
{
    return std::round(v * kUnit) / kUnit;
}

QJsonArray ArrayOf(const QString &json)
{
    if (json.isEmpty()) return QJsonArray();
    return QJsonDocument::fromJson(json.toUtf8()).object().value("strokes").toArray();
}

QString ToJson(const QJsonArray &strokes)
{
    if (strokes.isEmpty()) return QString();
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"strokes", strokes}})
                                 .toJson(QJsonDocument::Compact));
}

List FromJson(const QString &json)
{
    List out;
    const QJsonArray strokes = ArrayOf(json);
    out.reserve(size_t(strokes.size()));
    for (const QJsonValue &v : strokes) {
        const QJsonObject o = v.toObject();
        Stroke s;
        const QString what = o.value("do").toString();
        if (what == QLatin1String("erase")) s.what = Do::Erase;
        else if (what == QLatin1String("restore")) s.what = Do::Restore;
        else if (what == QLatin1String("paint")) {
            s.what = Do::Paint;
            const QColor color(o.value("color").toString());
            if (color.isValid()) s.color = color.rgb();
            s.turn = o.value("turn").toDouble();
        }
        else if (what == QLatin1String("blur")) {
            s.what = Do::Blur;
            s.blur = o.value("blur").toDouble();
        }
        else continue;
        s.size    = o.value("size").toDouble(s.size);
        s.feather = o.value("feather").toDouble(s.feather);
        s.flow    = o.value("flow").toDouble(s.flow);
        const QJsonArray pts = o.value("pts").toArray();
        s.pts.reserve(size_t(pts.size() / 2));
        for (int i = 0; i + 1 < pts.size(); i += 2)
            s.pts.emplace_back(pts.at(i).toDouble(), pts.at(i + 1).toDouble());
        if (!s.pts.empty()) out.push_back(std::move(s));
    }
    return out;
}

QJsonArray ToArray(const List &strokes)
{
    QJsonArray out;
    for (const Stroke &s : strokes) {
        QJsonArray pts;
        for (const QPointF &p : s.pts) {
            pts.append(p.x());
            pts.append(p.y());
        }
        QJsonObject o{{"do", s.what == Do::Paint ? "paint" : s.what == Do::Blur ? "blur"
                             : s.what == Do::Restore ? "restore" : "erase"},
                      {"pts", pts}, {"size", s.size}, {"feather", s.feather},
                      {"flow", s.flow}};
        if (s.what == Do::Paint) o.insert("color", QColor(s.color).name());
        if (s.what == Do::Paint && s.turn != 0.0) o.insert("turn", s.turn);
        if (s.what == Do::Blur) o.insert("blur", s.blur);
        out.append(o);
    }
    return out;
}

List Kept(const List &strokes)
{
    List out;
    for (const Stroke &s : strokes)
        if (s.what != Do::Erase && s.what != Do::Restore) out.push_back(s);
    return out;
}

List PaintIn(const List &strokes)
{
    List out;
    for (const Stroke &s : strokes)
        if (s.what == Do::Paint) out.push_back(s);
    return out;
}

bool Without(const QString &json, const QString &packed, QString *rest)
{
    const QLatin1String head(kHead);
    if (!packed.startsWith(head) || !packed.endsWith(QLatin1String("]}"))) return false;
    const QStringView start = QStringView(packed).chopped(2);
    if (!json.startsWith(start)) return false;
    const QStringView left = QStringView(json).mid(start.size());
    if (left == QLatin1String("]}")) rest->clear();
    else if (left.startsWith(QLatin1Char(','))) *rest = head + left.mid(1).toString();
    else return false;
    return true;
}

/* ---- In the file ---- */

QByteArray Pack(const List &strokes)
{
    QByteArray raw;
    QDataStream out(&raw, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    /* As it was before there was a turn when none has one: the same strokes, the same id. */
    const bool turned = std::any_of(strokes.cbegin(), strokes.cend(), [](const Stroke &s) {
        return s.what == Do::Paint && s.turn != 0.0;
    });
    out << (turned ? kPackTurned : kPackVersion) << quint32(strokes.size());
    for (const Stroke &s : strokes) {
        QByteArray path;
        qint64 x = 0, y = 0;
        for (const QPointF &p : s.pts) {
            const qint64 nx = std::llround(p.x() * kUnit), ny = std::llround(p.y() * kUnit);
            PutVar(path, nx - x);
            PutVar(path, ny - y);
            x = nx;
            y = ny;
        }
        out << quint8(s.what) << s.size << s.feather << s.flow << path;
        if (s.what == Do::Paint) out << quint32(s.color);
        if (s.what == Do::Paint && turned) out << s.turn;
        if (s.what == Do::Blur) out << s.blur;
    }
    return qCompress(raw, 9);
}

bool Unpack(const QByteArray &bytes, List &strokes, QString *err)
{
    auto no = [err](const QString &why) {
        if (err) *err = why;
        return false;
    };
    strokes.clear();
    const QByteArray raw = qUncompress(bytes);
    QDataStream in(raw);
    in.setVersion(QDataStream::Qt_6_0);
    quint8 version = 0;
    quint32 count = 0;
    in >> version >> count;
    if (in.status() != QDataStream::Ok)
        return no(QObject::tr("The layer's brush strokes are damaged."));
    if (version != kPackVersion && version != kPackTurned)
        return no(QObject::tr("The layer's brush strokes were made by a newer version of "
                              "Winnow."));
    List list;
    for (quint32 i = 0; i < count; ++i) {
        quint8 what = 0;
        Stroke s;
        QByteArray path;
        in >> what >> s.size >> s.feather >> s.flow >> path;
        if (in.status() != QDataStream::Ok)
            return no(QObject::tr("The layer's brush strokes are damaged."));
        if (what > quint8(kLastDo))
            return no(QObject::tr("The layer's brush strokes were made by a newer version of "
                                  "Winnow."));
        s.what = Do(what);
        if (s.what == Do::Paint) {
            quint32 color = 0;
            in >> color;
            if (version == kPackTurned) in >> s.turn;
            if (in.status() != QDataStream::Ok)
                return no(QObject::tr("The layer's brush strokes are damaged."));
            s.color = color;
        }
        if (s.what == Do::Blur) {
            in >> s.blur;
            if (in.status() != QDataStream::Ok)
                return no(QObject::tr("The layer's brush strokes are damaged."));
        }
        qint64 x = 0, y = 0, dx = 0, dy = 0;
        for (qsizetype at = 0; at < path.size();) {
            if (!GetVar(path, at, dx) || !GetVar(path, at, dy))
                return no(QObject::tr("The layer's brush strokes are damaged."));
            x += dx;
            y += dy;
            s.pts.emplace_back(double(x) / kUnit, double(y) / kUnit);
        }
        if (!s.pts.empty()) list.push_back(std::move(s));
    }
    strokes = std::move(list);
    return true;
}

/* ---- Drawing ---- */

bool Restores(const List &strokes, size_t from, size_t to)
{
    for (size_t i = from; i < std::min(to, strokes.size()); ++i)
        if (strokes[i].what == Do::Restore) return true;
    return false;
}

bool Paints(const List &strokes, size_t from, size_t to)
{
    for (size_t i = from; i < std::min(to, strokes.size()); ++i)
        if (strokes[i].what == Do::Paint) return true;
    return false;
}

bool Changes(const List &strokes, size_t from, size_t to)
{
    for (size_t i = from; i < std::min(to, strokes.size()); ++i)
        if (strokes[i].what == Do::Paint || strokes[i].what == Do::Blur) return true;
    return false;
}

QRectF Filled(const QRectF &box, const Stroke &s, const Place &at)
{
    if (s.what == Do::Paint) return box | BoundsOf(s, at);
    const double r = s.what == Do::Blur && !box.isEmpty() ? SpreadOf(s, at) : 0.0;
    return r > 0.0 ? box | (box.adjusted(-r, -r, r, r) & BoundsOf(s, at)) : box;
}

bool Touches(const Stroke &s, const QRectF &box, const Place &at)
{
    /* Point by point: they lie 2 screen pixels apart (LayerTool). */
    const double r = RadiusOf(s, at);
    for (const QPointF &pt : s.pts) {
        const QPointF p = at.toRaster.map(pt);
        const double dx = p.x() - std::clamp(p.x(), box.left(), box.right());
        const double dy = p.y() - std::clamp(p.y(), box.top(), box.bottom());
        if (dx * dx + dy * dy < r * r) return true;
    }
    return false;
}

double BlurReach(const QRectF &window, const List &strokes, const Place &at)
{
    /* From the last to the first: what each needs to be right for the ones after it. One
       blur over another is a wider one, by the sum of their squares. */
    double sum = 0.0;
    QRectF need = window;
    for (auto s = strokes.rbegin(); s != strokes.rend(); ++s) {
        if (s->what != Do::Blur) continue;
        const double r = SpreadOf(*s, at);
        const QRectF here = BoundsOf(*s, at) & need;
        if (!(r > 0.0) || here.isEmpty() || need.contains(here.adjusted(-r, -r, r, r)))
            continue;
        sum += r * r;
        const double out = std::sqrt(sum);
        need = window.adjusted(-out, -out, out, out);
    }
    return std::sqrt(sum);
}

QRectF PaintBounds(const List &strokes, size_t from, size_t to, const Place &at)
{
    QRectF box;
    for (size_t i = from; i < std::min(to, strokes.size()); ++i)
        if (strokes[i].what == Do::Paint) box |= BoundsOf(strokes[i], at);
    return box;
}

void InLayer(QRgb color, quint16 out[3])
{
    static const auto toLayer = [] {
        struct { float m[3][3]; } t;
        ColorSpaceMath::matrixF(ColorSpaceMath::ColorSpace::LinearSRGB,
                                ColorSpaceMath::ColorSpace::LinearRec2020, t.m);
        return t;
    }();
    auto linear = [](int v) {
        const double e = v / 255.0;
        return float(e <= 0.04045 ? e / 12.92 : std::pow((e + 0.055) / 1.055, 2.4));
    };
    float r = linear(qRed(color)), g = linear(qGreen(color)), b = linear(qBlue(color));
    ColorSpaceMath::apply(toLayer.m, r, g, b);
    const float v[3] = {r, g, b};
    for (int c = 0; c < 3; ++c) {
        const float e = v[c] <= 0.0f ? 0.0f : std::pow(v[c], 1.0f / 2.2f);
        out[c] = quint16(std::min(1.0f, e) * 65535.0f + 0.5f);
    }
}

void Lay(const Planes &on, const Planes &whole, int w, int h, const List &strokes,
         size_t from, size_t to, const Place &at)
{
    if (!on.px || w <= 0 || h <= 0 || !(at.longEdge > 0.0)) return;
    to = std::min(to, strokes.size());
    /* As many at once as fit in this much coverage, and always one. */
    constexpr size_t kMostPixels = size_t(24) << 20;            // 96 MB
    std::vector<Box> boxes;
    while (from < to) {
        const Stroke &first = strokes[from];
        if (first.what == Do::Blur) {
            const double sigma = SigmaOf(first, at);
            const float flow = float(std::clamp(first.flow / 100.0, 0.0, 1.0));
            if (sigma >= LayerSoft::kFaintest && flow > 0.0f) {
                const Cover c = CoverOf(first, at, BoxOf(first, at, w, h));
                for (const Planes &p : {on, whole}) {
                    SoftenUnder(p.px, 4, w, h, c, flow, sigma, at.origin);
                    SoftenUnder(p.painted, 1, w, h, c, flow, sigma, at.origin);
                }
            }
            ++from;
            continue;
        }
        size_t end = from, pixels = 0;
        boxes.clear();
        int top = h, bottom = 0;
        for (; end < to && strokes[end].what != Do::Blur; ++end) {
            const Box b = BoxOf(strokes[end], at, w, h);
            const size_t area = b.x1 > b.x0 && b.y1 > b.y0
                                    ? size_t(b.x1 - b.x0) * size_t(b.y1 - b.y0) : 0;
            if (end > from && pixels + area > kMostPixels) break;
            pixels += area;
            boxes.push_back(b);
            if (area) { top = std::min(top, b.y0); bottom = std::max(bottom, b.y1); }
        }
        std::vector<Cover> covers(end - from);
        EachOf(int(covers.size()), [&](int k) {
            covers[size_t(k)] = CoverOf(strokes[from + size_t(k)], at, boxes[size_t(k)]);
        });
        std::vector<Ink> inks(covers.size());
        for (size_t k = 0; k < inks.size(); ++k) inks[k] = InkOf(strokes[from + k]);
        auto rows = [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (size_t k = 0; k < covers.size(); ++k) {
                    const Cover &c = covers[k];
                    if (y < c.y || y >= c.y + c.h) continue;
                    const Ink &ink = inks[k];
                    const Do what = strokes[from + k].what;
                    const bool restore = what == Do::Restore;
                    if (restore && !whole.px) continue;
                    MixRow(on.px, 4, w, y, c, ink.flow, ink.px,
                           restore ? whole.px + RowAt(4, w, y, c) : nullptr);
                    if (on.painted)
                        MixRow(on.painted, 1, w, y, c, ink.flow, &ink.painted,
                               restore && whole.painted
                                   ? whole.painted + RowAt(1, w, y, c) : nullptr);
                    if (what != Do::Paint) continue;
                    if (whole.px) MixRow(whole.px, 4, w, y, c, ink.flow, ink.px, nullptr);
                    if (whole.painted)
                        MixRow(whole.painted, 1, w, y, c, ink.flow, &ink.painted, nullptr);
                }
            }
        };
        constexpr int kBand = 32;
        const int tall = bottom - top;
        if (tall > 0) {
            if (pixels < (size_t(1) << 15)) rows(top, bottom);
            else EachOf((tall + kBand - 1) / kBand, [&](int b) {
                rows(top + b * kBand, std::min(bottom, top + (b + 1) * kBand));
            });
        }
        from = end;
    }
}

} // namespace LayerStrokes
