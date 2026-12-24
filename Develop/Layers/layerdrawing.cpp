#include "Develop/Layers/layerdrawing.h"
#include "Develop/Layers/layerstrokes.h"
#include "Develop/Layers/layerutil.h"
#include <QColor>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QHash>
#include <QImage>
#include <QLineF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRawFont>
#include <QStringList>
#include <QTextLayout>
#include <QTextOption>
#include <algorithm>
#include <cmath>

using LayerDrawing::Align;
using LayerDrawing::Carets;
using LayerDrawing::Drawing;
using LayerDrawing::Kind;
using LayerDrawing::kMostText;
using LayerDrawing::Letters;
using LayerDrawing::Outline;

namespace {

/* Letters are kept to 1/8000 of their size: a quarter of a pixel on one 2000 px tall.
   Most fonts are drawn on a grid of 1000 or 2000, which this holds exactly. */
constexpr double kEm = 8000.0;
constexpr quint8 kLettersVersion = 1;
constexpr int    kFontPx = 1000;                    // the size they are taken from it at

/* A sidecar can come from anywhere, so it does not get to ask for any amount of work.
   Far past anything typed: a page of text is 3,000 letters of some 40 points each. */
constexpr qsizetype kMostJson = 8 * 1024 * 1024;
constexpr qint64    kMostPoints = 1'000'000;        // as drawn, every letter counted
constexpr double    kFar = 1000.0;                  // ems, or long edges

/* ---- Outlines ---- */

Outline OutlineOf(const QPainterPath &path)
{
    Outline o;
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        if (e.type == QPainterPath::CurveToElement && i + 2 < path.elementCount()) {
            o.ops.push_back(Outline::Curve);
            o.pts.push_back(e);
            o.pts.push_back(path.elementAt(++i));
            o.pts.push_back(path.elementAt(++i));
        }
        else {
            o.ops.push_back(e.type == QPainterPath::MoveToElement ? Outline::Move
                                                                  : Outline::Line);
            o.pts.push_back(e);
        }
    }
    o.box = path.boundingRect();
    return o;
}

/* Closed throughout: a letter has no ends. */
QPainterPath PathOf(const Outline &o)
{
    QPainterPath path;
    const QPointF *p = o.pts.data();
    bool open = false;
    for (quint8 op : o.ops) {
        if (op == Outline::Move) {
            if (open) path.closeSubpath();
            path.moveTo(*p);
            open = true;
        }
        else if (op == Outline::Line) path.lineTo(*p);
        else path.cubicTo(p[0], p[1], p[2]);
        p += op == Outline::Curve ? 3 : 1;
    }
    if (open) path.closeSubpath();
    return path;
}

Outline Mapped(const Outline &o, const QTransform &t)
{
    Outline m;
    m.ops = o.ops;
    m.pts.reserve(o.pts.size());
    for (const QPointF &p : o.pts) m.pts.push_back(t.map(p));
    m.box = t.mapRect(o.box);
    return m;
}

/* ---- Letters in the recipe ---- */

QByteArray PackLetters(const Letters &l)
{
/*
    Whole numbers of 1/8000 em, each a step from the one before it. Not compressed: that
    saved a tenth, and what cannot be inflated cannot be a bomb.
*/
    using LayerUtil::PutVar;
    QByteArray out;
    out.append(char(kLettersVersion));
    PutVar(out, qint64(l.shapes.size()));
    for (const Outline &o : l.shapes) {
        PutVar(out, qint64(o.ops.size()));
        const QPointF *p = o.pts.data();
        qint64 x = 0, y = 0;
        for (quint8 op : o.ops) {
            out.append(char(op));
            for (int n = op == Outline::Curve ? 3 : 1; n > 0; --n, ++p) {
                const qint64 nx = std::llround(p->x() * kEm), ny = std::llround(p->y() * kEm);
                PutVar(out, nx - x);
                PutVar(out, ny - y);
                x = nx;
                y = ny;
            }
        }
    }
    PutVar(out, qint64(l.places.size()));
    qint64 x = 0, y = 0;
    for (const Letters::At &a : l.places) {
        const qint64 nx = std::llround(a.pos.x() * kEm), ny = std::llround(a.pos.y() * kEm);
        PutVar(out, a.shape);
        PutVar(out, nx - x);
        PutVar(out, ny - y);
        x = nx;
        y = ny;
    }
    return out;
}

/* False when the bytes are not whole, or ask for more than kMostPoints. */
bool UnpackLetters(const QByteArray &in, Letters &l, bool *newer)
{
    using LayerUtil::GetVar;
    l = Letters();
    *newer = false;
    if (in.isEmpty()) return true;                  // a text of spaces
    if (quint8(in.at(0)) != kLettersVersion) { *newer = true; return false; }
    qsizetype at = 1;
    auto point = [&](qint64 &x, qint64 &y, QPointF &p) {
        qint64 dx = 0, dy = 0;
        constexpr qint64 kMost = qint64(kFar * kEm);
        if (!GetVar(in, at, dx) || !GetVar(in, at, dy)) return false;
        /* The step first: it may be anything, and the sum must not overflow. */
        if (std::abs(double(dx)) > 2.0 * kMost || std::abs(double(dy)) > 2.0 * kMost)
            return false;
        x += dx;
        y += dy;
        if (std::abs(x) > kMost || std::abs(y) > kMost) return false;
        p = QPointF(double(x) / kEm, double(y) / kEm);
        return true;
    };
    qint64 count = 0;
    /* Nothing is made room for by a count alone: each has at least a byte of its own. */
    if (!GetVar(in, at, count) || count < 0 || count > in.size()) return false;
    for (qint64 i = 0; i < count; ++i) {
        qint64 ops = 0, x = 0, y = 0;
        if (!GetVar(in, at, ops) || ops < 0 || ops > in.size()) return false;
        Outline o;
        for (qint64 k = 0; k < ops; ++k) {
            if (at >= in.size()) return false;
            const quint8 op = quint8(in.at(at++));
            if (op > Outline::Curve || (k == 0 && op != Outline::Move)) return false;
            o.ops.push_back(op);
            for (int n = op == Outline::Curve ? 3 : 1; n > 0; --n) {
                QPointF p;
                if (!point(x, y, p)) return false;
                o.pts.push_back(p);
            }
        }
        o.box = PathOf(o).boundingRect();
        l.shapes.push_back(std::move(o));
    }
    if (!GetVar(in, at, count) || count < 0 || count > in.size()) return false;
    qint64 x = 0, y = 0, points = 0;
    for (qint64 i = 0; i < count; ++i) {
        qint64 shape = 0;
        Letters::At a;
        if (!GetVar(in, at, shape) || shape < 0 || shape >= qint64(l.shapes.size()) ||
            !point(x, y, a.pos))
            return false;
        const Outline &o = l.shapes[size_t(shape)];
        points += qint64(o.pts.size());
        if (points > kMostPoints) return false;
        a.shape = int(shape);
        l.places.push_back(a);
        l.box |= o.box.translated(a.pos);
    }
    return at == in.size();
}

/* ---- Numbers and colors in the recipe ---- */

double Num(const QJsonObject &o, const char *key, double otherwise, double lo, double hi)
{
    const double v = o.value(QLatin1String(key)).toDouble(otherwise);
    return std::isfinite(v) ? std::clamp(v, lo, hi) : otherwise;
}

/* n numbers, all there and none absurd. */
bool Nums(const QJsonObject &o, const char *key, int n, double *out)
{
    const QJsonArray a = o.value(QLatin1String(key)).toArray();
    if (a.size() != n) return false;
    for (int i = 0; i < n; ++i) {
        out[i] = a.at(i).toDouble(std::nan(""));
        if (!std::isfinite(out[i]) || std::abs(out[i]) > kFar) return false;
    }
    return true;
}

bool ColorIn(const QJsonObject &o, const char *key, QRgb &color)
{
    const QColor c(o.value(QLatin1String(key)).toString());
    if (c.isValid()) color = c.rgb();
    return c.isValid();
}

const char *AlignName(Align a)
{
    return a == Align::Center ? "center" : a == Align::Right ? "right" : "left";
}

/* How many points of outline it takes to draw: a shape has next to none. */
qint64 PointsOf(const Drawing &d)
{
    qint64 n = 0;
    for (const Letters::At &a : d.letters.places)
        n += qint64(d.letters.shapes[size_t(a.shape)].pts.size());
    return n;
}

/*
    WHAT WAS READ LAST, by its text: a render, the handles and the panel all ask for the
    same, over and over. Up to a budget of that text, since each letter typed makes a new
    one; one larger than the budget is kept by itself. Any thread.
*/
template <class T>
class Kept
{
public:
    /* make(QString *err) works it out when it is not here; null is an answer too. */
    template <class Make>
    std::shared_ptr<const T> get(const QString &text, QString *err, Make make)
    {
        {
            QMutexLocker lk(&mutex);
            if (auto it = entries.find(text); it != entries.end()) {
                it->used = ++clock;
                if (err) *err = it->err;
                return it->value;
            }
        }
        Entry e;
        e.value = make(&e.err);
        if (err) *err = e.err;
        const std::shared_ptr<const T> out = e.value;
        QMutexLocker lk(&mutex);
        if (entries.contains(text)) return out;         // another thread was as quick
        e.used = ++clock;
        entries.insert(text, std::move(e));
        size += text.size();
        while (entries.size() > 1 && (size > kBudget || entries.size() > kMostKept)) {
            auto oldest = entries.begin();
            for (auto it = entries.begin(); it != entries.end(); ++it)
                if (it->used < oldest->used) oldest = it;
            size -= oldest.key().size();
            entries.erase(oldest);
        }
        return out;
    }

private:
    struct Entry {
        std::shared_ptr<const T> value;
        QString err;
        quint64 used = 0;
    };
    static constexpr qsizetype kBudget = 4 * 1024 * 1024, kMostKept = 1024;
    QMutex mutex;
    QHash<QString, Entry> entries;
    qsizetype size = 0;
    quint64 clock = 0;
};

/* ---- What there is to fill ---- */

constexpr double kHeadLong = 4.0, kHeadWide = 1.9;          // widths; the second a half

/*
    One edge of a bent line, `off` to the side of it, from t0 to t1: on from where the
    path is, or as a start.

    In steps of 5 degrees of turn, wherever on the line those are: where it doubles back
    it turns half way round in next to no length, and the outer edge goes round that end.
*/
void AlongBow(QPainterPath &path, const LayerDrawing::Bow &bow, double t0, double t1,
              double off, bool start)
{
    auto cross = [](QPointF a, QPointF b) { return a.x() * b.y() - a.y() * b.x(); };
    auto angleOf = [](QPointF p) { return std::atan2(p.y(), p.x()); };
    auto unit = [](double a) { return QPointF(std::cos(a), std::sin(a)); };
    const QPointF first = bow.way(0.0), last = bow.way(1.0);
    const double turn = bow.turn();
    /* The way at t, as how far it has turned since the start of the line. */
    auto turned = [&](double t) {
        if (turn == 0.0 || t <= 0.0) return 0.0;
        if (t >= 1.0) return turn;
        const QPointF w = bow.way(t);
        const double a = std::atan2(cross(first, w), QPointF::dotProduct(first, w));
        /* Half way round may come out as the other way round, and none as a hair less. */
        constexpr double kRight = 1.5707963267948966;
        return turn > 0.0 ? std::clamp(a < -kRight ? turn : a, 0.0, turn)
                          : std::clamp(a > kRight ? turn : a, turn, 0.0);
    };
    /* With `pull` on an end there is no way to go by at that end. */
    const double base = angleOf(first.isNull() ? last : first);
    const double a0 = turned(t0), a1 = turned(t1);
    const int n = std::max(1, int(std::ceil(std::abs(a1 - a0) / 0.0873)));
    const double step = (a1 - a0) / n, k = 4.0 / 3.0 * std::tan(step / 4.0) * off;
    auto when = [&](int i) {
        if (i == 0) return t0;
        if (i == n) return t1;
        const QPointF u = unit(base + a0 + step * i);
        const double x = cross(first, u), y = cross(last, u);
        const double t = x == y ? t0 : x / (x - y);
        return t0 < t1 ? std::clamp(t, t0, t1) : std::clamp(t, t1, t0);
    };
    auto edge = [&](double t, double a) {
        const QPointF u = unit(base + a);
        return bow.at(t) + QPointF(-u.y(), u.x()) * off;
    };
    double t = t0;
    if (start) path.moveTo(edge(t0, a0));
    else path.lineTo(edge(t0, a0));
    for (int i = 0; i < n; ++i) {
        const double next = when(i + 1), a = a0 + step * i, b = a + step;
        const double third = (next - t) / 3.0;
        path.cubicTo(edge(t, a) + bow.way(t) * third - unit(base + a) * k,
                     edge(next, b) - bow.way(next) * third + unit(base + b) * k,
                     edge(next, b));
        t = next;
    }
}

/*
    A line that is bent, and its heads. Each is a piece of its own, all going round the
    same way, and they lie over one another: the line ends inside its head.

    A HEAD IS NOT BENT, and is as large as on a straight line. It points the way the line
    goes to its end from as far off as the head is long, or from where the line has
    turned 60 degrees if that is nearer: a head on a tight bend would otherwise point
    across it. Nor from any farther back than where the line begins to come nearer to its
    end again.
*/
QPainterPath BentPath(const Drawing &d)
{
    const LayerDrawing::Bow bow(d);
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    const double half = d.width / 2.0;
    const double head = d.heads > 0
        ? std::min(kHeadLong * d.width, bow.length() / std::min(d.heads, 2)) : 0.0;
    const double wide = std::max(half, kHeadWide * head / kHeadLong);
    double ends[2] = {0.0, 1.0};                    // of the line itself
    struct Head { QPointF tip, base, side; };
    std::vector<Head> heads;
    for (int i = 0; i < std::min(d.heads, 2) && head > 0.0; ++i) {
        const double tipAt = i == 0 ? 1.0 : 0.0, farthest = d.heads > 1 ? 0.5 : 1.0;
        auto at = [&](double s) { return i == 0 ? 1.0 - s : s; };      // s = back from it
        const QPointF tip = bow.at(tipAt), way = bow.way(tipAt);
        auto off = [&](double s) { return QLineF(tip, bow.at(at(s))).length(); };
        auto turned = [&](double s) {
            const QPointF w = bow.way(at(s));
            return std::abs(std::atan2(way.x() * w.y() - way.y() * w.x(),
                                       QPointF::dotProduct(way, w)));
        };
        /* The first s from the tip where that holds, or as far as there is. */
        auto back = [&](auto holds) {
            constexpr int kSteps = 256;
            for (int k = 1; k <= kSteps; ++k) {
                double hi = farthest * k / kSteps, lo = farthest * (k - 1) / kSteps;
                if (!holds(hi)) continue;
                for (int j = 0; j < 24; ++j) (holds((lo + hi) / 2) ? hi : lo) = (lo + hi) / 2;
                return hi;
            }
            return farthest;
        };
        /* A turn within the last width and a half is under the head. */
        const double from = back([&](double s) {
            const double r = off(s);
            return r >= head ||
                   (r >= 1.5 * d.width &&
                    (turned(s) >= 1.0472 || (s < farthest && off(s + 1e-4) < r)));
        });
        QPointF u = tip - bow.at(at(from));
        if (u.isNull()) u = i == 0 ? d.to - d.from : d.from - d.to;
        u /= std::hypot(u.x(), u.y());
        heads.push_back({tip, tip - u * head, QPointF(-u.y(), u.x()) * wide});
        /* Far enough into the head to be under all of its base, and not so far that it
           is wider than the head is there. */
        const double in = head * std::clamp(1.2 * half / wide, 0.75, 1.0);
        const double most = std::min(off(from), in);
        ends[1 - i] = at(std::min(from, back([&](double s) { return off(s) >= most; })));
    }
    AlongBow(path, bow, ends[0], ends[1], -half, true);
    AlongBow(path, bow, ends[1], ends[0], half, false);
    path.closeSubpath();
    /* Where it turns more sharply than it is wide its inner edge goes round backward, and
       takes away what lies under that. The rest of the line makes up for it, except right
       at an end, where there is no more of it: there the turn is filled in. */
    const double turn = bow.turn();
    const QPointF first = bow.at(ends[0]), last = bow.at(ends[1]), a = bow.way(0.0);
    const int steps = int(std::abs(turn) / 0.0873);
    for (int i = 1; i <= steps; ++i) {
        const double angle = std::atan2(a.y(), a.x()) + turn * i / (steps + 1);
        const QPointF u(std::cos(angle), std::sin(angle)), z = bow.way(1.0);
        const double x = a.x() * u.y() - a.y() * u.x(), y = z.x() * u.y() - z.y() * u.x();
        const double t = x == y ? 0.5 : x / (x - y);
        if (t < ends[0] || t > ends[1]) continue;
        const QPointF p = bow.at(t), w = bow.way(t), more = z - a;
        const double speed = std::hypot(w.x(), w.y());
        const double bends = std::abs(w.x() * more.y() - w.y() * more.x());
        if (speed * speed * speed > bends * half ||
            std::min(QLineF(p, first).length(), QLineF(p, last).length()) > d.width)
            continue;
        constexpr double kRound = 0.5522847498;         // a quarter circle as a cubic
        path.moveTo(p + QPointF(half, 0));
        QPointF e(half, 0);
        for (int q = 0; q < 4; ++q) {
            const QPointF n(-e.y(), e.x());
            path.cubicTo(p + e + n * kRound, p + n + e * kRound, p + n);
            e = n;
        }
        path.closeSubpath();
    }
    for (const Head &h : heads) {
        path.moveTo(h.base - h.side);
        path.lineTo(h.tip);
        path.lineTo(h.base + h.side);
        path.closeSubpath();
    }
    return path;
}

/* A line and its heads in one piece, so nothing shows where they meet. */
QPainterPath LinePath(const Drawing &d)
{
    QPainterPath path;
    const QPointF way = d.to - d.from;
    const double len = std::hypot(way.x(), way.y());
    if (!(len > 0.0) || !(d.width > 0.0)) return path;
    if (!d.bend.isNull()) return BentPath(d);
    const QPointF u = way / len, v(-u.y(), u.x());
    auto at = [&](double along, double across) { return d.from + u * along + v * across; };
    /* Heads as long as the line leaves room for, narrower in step, but never narrower
       than the line. */
    const double half = d.width / 2.0;
    const double head = d.heads > 0
        ? std::min(kHeadLong * d.width, len / std::min(d.heads, 2)) : 0.0;
    const double wide = std::max(half, kHeadWide * head / kHeadLong);
    const double start = d.heads > 1 ? head : 0.0, end = len - head;
    if (d.heads > 1) {
        path.moveTo(at(0, 0));
        path.lineTo(at(start, -wide));
        path.lineTo(at(start, -half));
    }
    else path.moveTo(at(0, -half));
    if (d.heads > 0) {
        path.lineTo(at(end, -half));
        path.lineTo(at(end, -wide));
        path.lineTo(at(len, 0));
        path.lineTo(at(end, wide));
        path.lineTo(at(end, half));
    }
    else {
        path.lineTo(at(len, -half));
        path.lineTo(at(len, half));
    }
    if (d.heads > 1) {
        path.lineTo(at(start, half));
        path.lineTo(at(start, wide));
    }
    else path.lineTo(at(0, half));
    path.closeSubpath();
    return path;
}

QPainterPath ShapePath(const Drawing &d)
{
    QPainterPath path;
    if (d.kind == Kind::Line) return LinePath(d);
    if (d.box.isEmpty()) return path;
    const double r = d.corner / 200.0 * std::min(d.box.width(), d.box.height());
    if (d.kind == Kind::Ellipse) path.addEllipse(d.box);
    else if (d.kind == Kind::Rect && r > 0.0) path.addRoundedRect(d.box, r, r);
    else if (d.kind == Kind::Rect) path.addRect(d.box);
    return path;
}

/* ---- On the raster ---- */

/* Qt's painter rounds to this grid. Rounding to it first, a point lands alike whichever
   band, or part of the photo, is being drawn: those are whole pixels apart. */
double Snapped(double v)
{
    return std::floor(v * 64.0 + 0.5) / 64.0;
}

/* A straight line: where it starts, its way to the end, and 1 / length^2. */
struct Edge {
    float x, y, dx, dy, inv;
    /* The square of how far a point is from it. */
    float apart(float px, float py) const
    {
        px -= x;
        py -= y;
        float k = (px * dx + py * dy) * inv;
        k = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
        const float ex = px - k * dx, ey = py - k * dy;
        return ex * ex + ey * ey;
    }
};

/*
    An outline at the raster's size, in straight lines, each loop closed.

    THE CURVES ARE SPLIT HERE, to 1/32 pixel. Qt's painter lets one stray by a sixth,
    which showed in small letters: the preview was not the export made smaller.
*/
struct Lines {
    std::vector<QPolygonF> loops;
    std::vector<Edge> edges;                    // the same, for Near
    QRectF box;

    Lines() = default;
    /* most = the most lines a curve may become. */
    Lines(const Outline &o, const QTransform &t, int most)
    {
        const QPointF *p = o.pts.data();
        QPointF at;
        auto to = [this](const QPointF &q) {
            const QPointF s(Snapped(q.x()), Snapped(q.y()));
            if (loops.back().isEmpty() || loops.back().last() != s) loops.back() << s;
        };
        for (quint8 op : o.ops) {
            if (op == Outline::Move) loops.emplace_back();
            if (op == Outline::Curve) {
                const QPointF a = t.map(p[0]), b = t.map(p[1]), c = t.map(p[2]);
                const QPointF u = at - 2 * a + b, v = a - 2 * b + c;
                const double bend = std::max(std::hypot(u.x(), u.y()),
                                             std::hypot(v.x(), v.y()));
                /* Wang's bound on how far a cubic is from n even steps along it. */
                const int n = int(std::ceil(
                    std::min(double(most), std::sqrt(0.75 * bend * 32.0))));
                for (int i = 1; i < n; ++i) {
                    const double k = double(i) / n, m = 1.0 - k;
                    to(m * m * m * at + 3 * m * m * k * a + 3 * m * k * k * b
                       + k * k * k * c);
                }
                at = c;
                p += 3;
            }
            else at = t.map(*p++);
            to(at);
        }
        for (QPolygonF &loop : loops) {
            if (loop.last() != loop.first()) loop << loop.first();
            const QRectF r = loop.boundingRect();
            /* Not |=, which forgets a box with no height, as a flat letter has. */
            box = &loop == &loops.front()
                ? r : QRectF(QPointF(std::min(box.left(), r.left()),
                                     std::min(box.top(), r.top())),
                             QPointF(std::max(box.right(), r.right()),
                                     std::max(box.bottom(), r.bottom())));
        }
    }

    void measure()
    {
        for (const QPolygonF &loop : loops)
            for (qsizetype i = 0; i < std::max<qsizetype>(1, loop.size() - 1); ++i) {
                const QPointF a = loop.at(i);
                const QPointF w = loop.at(std::min(i + 1, loop.size() - 1)) - a;
                const double sq = w.x() * w.x() + w.y() * w.y();
                edges.push_back({float(a.x()), float(a.y()), float(w.x()), float(w.y()),
                                 sq > 0.0 ? float(1.0 / sq) : 0.0f});
            }
    }
};

/* One outline of what is drawn, and where it goes. */
struct Piece {
    const Lines *lines;
    QPointF at;
    QRectF  box;
};

/*
    THE OUTLINE GOES BY DISTANCE: what is less than `reach` from an edge. Put in `ring`,
    the coverage of a band, where it is more than what is there. part(pixel, distance,
    grain) is how much of a square of `grain` pixels is covered, going by how far its
    middle is from the nearest edge.

    Not a second outline drawn round the first (QPainterPathStroker): where a letter is
    thinner than its outline is wide, that crosses itself, and the painter then got single
    pixels wrong by more than half.

    In tiles of 16 x 16. Only the edges that can be the nearest to some point of a tile
    are looked at for each, and those are few. They are of all the letters at once: two
    that nearly touch share the pixels between them. A pixel the outline ends in is looked
    at in 4 x 4 places where fine(pixel): its middle says nothing of a gap narrower than
    itself.
*/
template <class Fine, class Part>
void Near(const std::vector<Piece> &pieces, int w, int top, int rows, float reach,
          std::vector<uchar> &ring, Fine fine, Part part)
{
    constexpr int kTile = 16, kFine = 4;
    constexpr float kHalf = 0.75f;                  // of a pixel, corner to corner
    const double out = reach + 1.0;
    struct Close { Edge edge; float sq; };
    std::vector<const Piece *> here;
    std::vector<Close> edges;
    std::vector<Edge> tile;
    QRectF about;
    for (const Piece &p : pieces) {
        const QRectF r = p.box.adjusted(-out, -out, out, out) & QRectF(0, top, w, rows);
        if (r.isEmpty()) continue;
        here.push_back(&p);
        about |= r;
    }
    if (here.empty()) return;
    const QRect box = about.toAlignedRect();
    float best[kTile * kTile];
    for (int ty = box.top(); ty <= box.bottom(); ty += kTile)
        for (int tx = box.left(); tx <= box.right(); tx += kTile) {
            const int tw = std::min(kTile, box.right() + 1 - tx);
            const int th = std::min(kTile, box.bottom() + 1 - ty);
            const float cx = tw * 0.5f, cy = th * 0.5f, half = std::hypot(cx, cy);
            /* From the tile's corner, so the numbers are small ones. */
            const float past = reach + kHalf + half;
            float nearest = past * past;
            edges.clear();
            for (const Piece *p : here) {
                if (!p->box.adjusted(-out, -out, out, out).intersects(
                        QRectF(tx, ty, tw, th)))
                    continue;
                const float x = float(p->at.x() - tx), y = float(p->at.y() - ty);
                for (Edge e : p->lines->edges) {
                    e.x += x;
                    e.y += y;
                    const float sq = e.apart(cx, cy);
                    if (sq >= past * past) continue;
                    nearest = std::min(nearest, sq);
                    edges.push_back({e, sq});
                }
            }
            if (edges.empty()) continue;
            nearest = std::sqrt(nearest);
            uchar *o = ring.data() + size_t(ty - top) * size_t(w) + size_t(tx);
            if (nearest + half <= reach - kHalf) {
                for (int j = 0; j < th; ++j) std::fill_n(o + size_t(j) * size_t(w), tw, 255);
                continue;
            }
            const float most = (nearest + 2 * half) * (nearest + 2 * half) * 1.0001f;
            tile.clear();
            for (const Close &c : edges) if (c.sq <= most) tile.push_back(c.edge);
            std::fill_n(best, kTile * kTile, 1e30f);
            for (const Edge &e : tile)
                for (int j = 0; j < th; ++j) {
                    float *b = best + j * kTile;
                    for (int i = 0; i < tw; ++i) {
                        const float d = e.apart(i + 0.5f, j + 0.5f);
                        b[i] = d < b[i] ? d : b[i];
                    }
                }
            for (int j = 0; j < th; ++j)
                for (int i = 0; i < tw; ++i) {
                    uchar &c = o[size_t(j) * size_t(w) + size_t(i)];
                    const float d = std::sqrt(best[j * kTile + i]);
                    if (c == 255 || d >= reach + kHalf) continue;
                    const size_t pixel = size_t(&c - ring.data());
                    float v = 0.0f;
                    if (std::abs(d - reach) < kHalf && fine(pixel)) {
                        float sq[kFine * kFine];
                        std::fill_n(sq, kFine * kFine, 1e30f);
                        for (const Edge &e : tile)
                            for (int q = 0; q < kFine * kFine; ++q) {
                                const float f = e.apart(
                                    i + (float(q % kFine) + 0.5f) / kFine,
                                    j + (float(q / kFine) + 0.5f) / kFine);
                                sq[q] = f < sq[q] ? f : sq[q];
                            }
                        for (float f : sq) v += part(pixel, std::sqrt(f), 1.0f / kFine);
                        v /= kFine * kFine;
                    }
                    else v = part(pixel, d, 1.0f);
                    c = std::max(c, uchar(v * 255.0f + 0.5f));
                }
        }
}

/* Lay a color on a band through its coverage. Its last channel is how much is covered,
   and a plane of one has only that. */
template <int kChannels>
void Lay(quint16 *o, const std::vector<uchar> &cover, const quint16 color[3])
{
    constexpr int kAlpha = kChannels - 1;
    for (const uchar v : cover) {
        if (v == 255) {
            std::copy_n(color, kAlpha, o);
            o[kAlpha] = 65535;
        }
        else if (v > 0) {
            const quint32 a = v, b = 255u - v;
            for (int k = 0; k < kAlpha; ++k)
                o[k] = quint16((color[k] * a + o[k] * b + 127u) / 255u);
            o[kAlpha] = quint16((65535u * a + o[kAlpha] * b + 127u) / 255u);
        }
        o += kChannels;
    }
}

} // namespace

namespace LayerDrawing {

/* ---- A bent line ---- */

Bow::Bow(const Drawing &d)
    : from(d.from), pull(2.0 * MiddleOf(d) - (d.from + d.to) / 2.0), to(d.to)
{
}

QPointF Bow::at(double t) const
{
    const double m = 1.0 - t;
    return from * (m * m) + pull * (2.0 * m * t) + to * (t * t);
}

QPointF Bow::way(double t) const
{
    return ((pull - from) * (1.0 - t) + (to - pull) * t) * 2.0;
}

double Bow::away(QPointF p) const
{
    constexpr int kSteps = 64;
    auto off = [&](double t) { return QLineF(p, at(t)).length(); };
    int best = 0;
    double least = off(0.0);
    for (int i = 1; i <= kSteps; ++i)
        if (const double r = off(double(i) / kSteps); r < least) { best = i; least = r; }
    double lo = std::max(0, best - 1) / double(kSteps);
    double hi = std::min(kSteps, best + 1) / double(kSteps);
    for (int i = 0; i < 40; ++i) {
        const double a = lo + (hi - lo) / 3.0, b = hi - (hi - lo) / 3.0;
        (off(a) < off(b) ? hi : lo) = off(a) < off(b) ? b : a;
    }
    return std::min(least, off((lo + hi) / 2.0));
}

double Bow::length() const
{
    constexpr int kSteps = 256;
    double sum = 0.0;
    for (int i = 0; i < kSteps; ++i)
        sum += QLineF(at(double(i) / kSteps), at(double(i + 1) / kSteps)).length();
    return sum;
}

double Bow::turn() const
{
    const QPointF a = pull - from, b = to - pull;
    /* None where one of them has no length: that is a straight line. */
    const double least = 1e-9 * std::hypot(a.x() + b.x(), a.y() + b.y());
    if (std::hypot(a.x(), a.y()) <= least || std::hypot(b.x(), b.y()) <= least) return 0.0;
    return std::atan2(a.x() * b.y() - a.y() * b.x(), QPointF::dotProduct(a, b));
}

QPointF MiddleOf(const Drawing &d)
{
    const QPointF way = d.to - d.from;
    return (d.from + d.to) / 2.0 + way * d.bend.x() + QPointF(-way.y(), way.x()) * d.bend.y();
}

/* ---- In the recipe ---- */

QString ToJson(const Drawing &d, double turn)
{
    auto n = [](double v) { return LayerStrokes::Settled(v); };
    QJsonObject o;
    switch (d.kind) {
    case Kind::Text:
        o["type"] = "text";
        o["text"] = d.text;
        o["font"] = d.font;
        o["style"] = d.style;
        o["size"] = n(d.size);
        o["at"] = QJsonArray{n(d.at.x()), n(d.at.y())};
        o["align"] = AlignName(d.align);
        o["leading"] = n(d.leading);
        o["spacing"] = n(d.spacing);
        o["letters"] = QString::fromLatin1(PackLetters(d.letters).toBase64());
        break;
    case Kind::Rect:
    case Kind::Ellipse:
        o["type"] = d.kind == Kind::Rect ? "rect" : "ellipse";
        o["box"] = QJsonArray{n(d.box.left()), n(d.box.top()), n(d.box.right()),
                              n(d.box.bottom())};
        if (d.kind == Kind::Rect) o["corner"] = n(d.corner);
        break;
    case Kind::Line:
        o["type"] = "line";
        o["from"] = QJsonArray{n(d.from.x()), n(d.from.y())};
        o["to"] = QJsonArray{n(d.to.x()), n(d.to.y())};
        o["heads"] = d.heads;
        if (const QPointF b(n(d.bend.x()), n(d.bend.y())); !b.isNull())
            o["bend"] = QJsonArray{b.x(), b.y()};
        break;
    case Kind::None:
        return QString();
    }
    if (d.kind == Kind::Text || (d.kind != Kind::Line && d.filled))
        o["fill"] = QColor(d.fill).name();
    if (d.kind == Kind::Line || d.outlined) {
        o["outline"] = QColor(d.outline).name();
        o["width"] = n(d.width);
    }
    if (d.shaded) {
        o["shadow"] = n(d.strength);
        o["softness"] = n(d.softness);
        o["distance"] = n(d.distance);
    }
    if (n(turn) != 0.0) o["turn"] = n(turn);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

bool FromJson(const QString &json, Drawing &d, QString *err)
{
    auto no = [err](const QString &why) {
        if (err) *err = why;
        return false;
    };
    const QString damaged = QObject::tr("What is stored of this layer is damaged.");
    d = Drawing();
    if (json.size() > kMostJson) return no(damaged);
    const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
    const QString type = o.value("type").toString();
    if (type.isEmpty()) return no(damaged);
    double v[4];
    if (type == QLatin1String("text")) {
        d.kind = Kind::Text;
        d.text = o.value("text").toString();
        d.text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
        d.font = o.value("font").toString();
        d.style = o.value("style").toString();
        d.size = Num(o, "size", d.size, 1e-5, 16.0);
        if (d.text.size() > kMostText || !Nums(o, "at", 2, v)) return no(damaged);
        d.at = QPointF(v[0], v[1]);
        const QString align = o.value("align").toString();
        d.align = align == QLatin1String("center") ? Align::Center
                : align == QLatin1String("right") ? Align::Right : Align::Left;
        d.leading = Num(o, "leading", d.leading, 0.0, 1000.0);
        d.spacing = Num(o, "spacing", d.spacing, -100.0, 1000.0);
        const auto bytes = QByteArray::fromBase64Encoding(
            o.value("letters").toString().toLatin1(),
            QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
        bool newer = false;
        if (!bytes || !UnpackLetters(*bytes, d.letters, &newer))
            return no(newer ? QObject::tr("This text was made by a newer version of Winnow.")
                            : damaged);
    }
    else if (type == QLatin1String("rect") || type == QLatin1String("ellipse")) {
        d.kind = type == QLatin1String("rect") ? Kind::Rect : Kind::Ellipse;
        if (!Nums(o, "box", 4, v)) return no(damaged);
        d.box = QRectF(QPointF(v[0], v[1]), QPointF(v[2], v[3])).normalized();
        d.corner = Num(o, "corner", 0.0, 0.0, 100.0);
    }
    else if (type == QLatin1String("line")) {
        d.kind = Kind::Line;
        if (!Nums(o, "from", 2, v)) return no(damaged);
        d.from = QPointF(v[0], v[1]);
        if (!Nums(o, "to", 2, v)) return no(damaged);
        d.to = QPointF(v[0], v[1]);
        d.heads = int(Num(o, "heads", 0, 0, 2));
        if (Nums(o, "bend", 2, v))
            d.bend = QPointF(std::clamp(v[0], -kMostBend, kMostBend),
                             std::clamp(v[1], -kMostBend, kMostBend));
    }
    else return no(QObject::tr("This layer was made by a newer version of Winnow."));
    d.filled = ColorIn(o, "fill", d.fill) || d.kind == Kind::Text;
    d.outlined = ColorIn(o, "outline", d.outline) || d.kind == Kind::Line;
    d.width = Num(o, "width", d.width, 0.0, 16.0);
    d.shaded = o.value("shadow").isDouble();
    d.strength = Num(o, "shadow", d.strength, 0.0, 100.0);
    d.softness = Num(o, "softness", d.softness, 0.0, 16.0);
    d.distance = Num(o, "distance", d.distance, 0.0, 16.0);
    return true;
}

std::shared_ptr<const Drawing> Read(const QString &json, QString *err)
{
    static Kept<Drawing> kept;
    return kept.get(json, err, [&json](QString *why) -> std::shared_ptr<const Drawing> {
        Drawing d;
        if (!FromJson(json, d, why)) return nullptr;
        return std::make_shared<const Drawing>(std::move(d));
    });
}

/* ---- Several on a layer ---- */

std::shared_ptr<const Items> ReadItems(const QString &json, QString *err)
{
    static Kept<Items> kept;
    return kept.get(json, err, [&json](QString *why) -> std::shared_ptr<const Items> {
        const QString tooMuch =
            QObject::tr("There is more on this layer than Winnow can draw.");
        if (json.size() > kMostJson) { *why = tooMuch; return nullptr; }
        const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
        const QJsonValue list = o.value("items");
        auto items = std::make_shared<Items>();
        int bad = 0;
        qint64 points = 0;
        auto add = [&](const QString &text, const QJsonObject &from) {
            QString reason;
            Item i;
            i.json = text;
            i.drawing = Read(text, &reason);
            i.turn = Num(from, "turn", 0.0, -360.0, 360.0);
            if (i.drawing) points += PointsOf(*i.drawing);
            else if (++bad == 1) *why = reason;
            items->push_back(std::move(i));
        };
        if (!list.isArray()) add(json, o);              // one by itself
        else {
            const QJsonArray all = list.toArray();
            if (all.size() > kMostItems) { *why = tooMuch; return nullptr; }
            for (const QJsonValue &v : all) {
                const QJsonObject one = v.toObject();
                add(QString::fromUtf8(QJsonDocument(one).toJson(QJsonDocument::Compact)),
                    one);
            }
            if (all.isEmpty()) *why = QObject::tr("There is nothing on this layer.");
        }
        if (points > kMostPoints) { *why = tooMuch; return nullptr; }
        if (bad == int(items->size())) return nullptr;
        if (bad == 1)
            *why = QObject::tr("One object on this layer is not drawn. %1").arg(*why);
        else if (bad > 1)
            *why = QObject::tr("%1 objects on this layer are not drawn. %2").arg(bad)
                       .arg(*why);
        return items;
    });
}

bool HasText(const QString &json)
{
    if (const auto items = ReadItems(json))
        for (const Item &i : *items)
            if (i.drawing) return i.drawing->kind == Kind::Text;
    return false;
}

QString ToJson(const Items &items)
{
    if (items.empty()) return QString();
    QStringList all;
    for (const Item &i : items) all << i.json;
    return QLatin1String("{\"items\":[") + all.join(QLatin1Char(',')) +
           QLatin1String("]}");
}

QPointF PivotOf(const Drawing &d)
{
    switch (d.kind) {
    case Kind::Text: return d.at;
    case Kind::Line: return (d.from + d.to) / 2.0;
    default:         return d.box.center();
    }
}

QTransform PlaceOf(const Item &item)
{
    if (!item.drawing || item.turn == 0.0) return QTransform();
    const QPointF p = PivotOf(*item.drawing);
    QTransform t;
    t.translate(p.x(), p.y());
    t.rotate(item.turn);
    t.translate(-p.x(), -p.y());
    return t;
}

/* ---- The letters ---- */

bool HasFont(const Drawing &d)
{
    return !d.font.isEmpty() && QFontDatabase::hasFamily(d.font);
}

bool HasLines(const Drawing &d)
{
    int n = 0;
    for (const QString &line : d.text.split(QLatin1Char('\n')))
        if (!line.trimmed().isEmpty()) ++n;
    return n > 1;
}

/* Qt lays each line out as it would on screen -- kerning, ligatures, scripts that join or
   run right to left, letters another font has to supply -- at 1000 px, unhinted. */
struct Laid {
    const QTextLayout &layout;
    const QTextLine   &row;
    int    first;
    double shift;               // px
    double base;                // the baseline in the line's px
    double y;                   // ...and in ems from Drawing::at
};

static QFont FontOf(const Drawing &d)
{
    QFont font = d.style.isEmpty() ? QFont(d.font)
                                   : QFontDatabase::font(d.font, d.style, 12);
    font.setPixelSize(kFontPx);
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setStyleStrategy(QFont::PreferOutline);
    if (d.spacing != 0.0)
        font.setLetterSpacing(QFont::AbsoluteSpacing, d.spacing / 100.0 * kFontPx);
    return font;
}

template <typename Take>
static void LayOut(const Drawing &d, const QFont &font, Take take)
{
    /* Absolute, or a line running right to left would start at the far end of the room
       it is given. */
    QTextOption option(Qt::AlignLeft | Qt::AlignAbsolute);
    option.setWrapMode(QTextOption::NoWrap);
    option.setUseDesignMetrics(true);
    constexpr double kRoom = 8.0e6;                 // the widest Qt can count in
    const double spacing = d.spacing / 100.0 * kFontPx;

    /* A tab as wide as the letters are high. One character still, so that the caret's
       positions are the text's. */
    QString text = d.text;
    text.replace(QLatin1Char('\t'), QChar(0x2003));
    double y = 0.0;
    int first = 0;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        QTextLayout layout(line, font);
        layout.setTextOption(option);
        layout.beginLayout();
        QTextLine row = layout.createLine();
        if (row.isValid()) row.setLineWidth(kRoom);
        layout.endLayout();
        if (row.isValid()) {
            /* The last letter has its spacing after it too, where nothing follows. */
            const QRectF used = row.naturalTextRect();
            const double wide = line.isEmpty() ? 0.0 : used.width() - spacing;
            const double x = (d.align == Align::Center ? -wide / 2.0
                              : d.align == Align::Right ? -wide : 0.0) - used.left();
            take(Laid{layout, row, first, x, row.y() + row.ascent(), y});
        }
        first += int(line.size()) + 1;
        y += d.leading / 100.0;
    }
}

bool MakeLetters(Drawing &d, int *leftOut)
{
    if (leftOut) *leftOut = 0;
    if (d.kind != Kind::Text || d.text.size() > kMostText || !HasFont(d)) return false;
    Letters l;
    QVector<QRawFont> fonts;                        // the ones met, and their glyphs
    QVector<QHash<quint32, int>> known;
    LayOut(d, FontOf(d), [&](const Laid &at) {
        for (const QGlyphRun &run : at.layout.glyphRuns()) {
            const QRawFont raw = run.rawFont();
            int f = int(fonts.indexOf(raw));
            if (f < 0) {
                f = int(fonts.size());
                fonts << raw;
                known << QHash<quint32, int>();
            }
            const QList<quint32> glyphs = run.glyphIndexes();
            const QList<QPointF> pos = run.positions();
            for (int i = 0; i < glyphs.size() && i < pos.size(); ++i) {
                int shape = known[f].value(glyphs.at(i), -2);
                if (shape == -2) {
                    const QPainterPath path = raw.pathForGlyph(glyphs.at(i));
                    shape = -1;
                    if (!path.isEmpty()) {
                        shape = int(l.shapes.size());
                        l.shapes.push_back(Mapped(OutlineOf(path),
                            QTransform::fromScale(1.0 / kFontPx, 1.0 / kFontPx)));
                    }
                    /* A space has nothing to draw; this has, and no outline. */
                    else if (!raw.boundingRect(glyphs.at(i)).isEmpty()) shape = -3;
                    known[f].insert(glyphs.at(i), shape);
                }
                if (shape == -3 && leftOut) ++*leftOut;
                if (shape < 0) continue;
                l.places.push_back({shape, QPointF((pos.at(i).x() + at.shift) / kFontPx,
                                                   (pos.at(i).y() - at.base) / kFontPx
                                                       + at.y)});
            }
        }
    });
    /* What is kept is what is drawn, now as after the recipe is read again. */
    bool newer = false;
    Letters kept;
    if (!UnpackLetters(PackLetters(l), kept, &newer)) return false;
    d.letters = std::move(kept);
    return true;
}

QString StyleFor(const QString &family, const QString &wanted)
{
    const QStringList all = QFontDatabase::styles(family);
    if (all.contains(wanted)) return wanted;
    for (const char *plain : {"Regular", "Normal", "Book", "Roman", "Medium"})
        if (all.contains(QLatin1String(plain))) return QLatin1String(plain);
    return all.value(0);
}

QString FirstFamily()
{
    for (const char *name : {"Helvetica Neue", "Segoe UI", "Noto Sans", "Ubuntu Sans",
                             "Ubuntu", "DejaVu Sans", "Liberation Sans", "Arial"})
        if (QFontDatabase::hasFamily(QLatin1String(name))) return QLatin1String(name);
    for (const QString &name : QFontDatabase::families())
        if (!QFontDatabase::isPrivateFamily(name) && QFontDatabase::isSmoothlyScalable(name))
            return name;
    return QString();
}

/* ---- The caret ---- */

Carets CaretsOf(const Drawing &d)
{
    Carets c;
    if (d.kind != Kind::Text || d.text.size() > kMostText || !HasFont(d)) return c;
    const QFont font = FontOf(d);
    const QFontMetricsF fm(font);
    c.up = fm.ascent() / kFontPx;
    c.down = fm.descent() / kFontPx;
    LayOut(d, font, [&c](const Laid &at) {
        auto ems = [&at](double x) { return (x + at.shift) / kFontPx; };
        Carets::Row r;
        r.first = at.first;
        r.y = at.y;
        const int n = at.row.textLength();
        for (int i = 0; i <= n; ++i) {
            r.x.push_back(ems(at.row.cursorToX(i)));
            r.stop.push_back(i == 0 || i == n || at.layout.isValidCursorPosition(i));
        }
        for (int i = 0; i < n; ++i) {
            const double a = ems(at.row.cursorToX(i, QTextLine::Leading));
            const double b = ems(at.row.cursorToX(i, QTextLine::Trailing));
            r.cell.push_back({std::min(a, b), std::max(a, b)});
        }
        c.rows.push_back(std::move(r));
    });
    return c;
}

double Carets::Row::left() const
{
    double x0 = x.empty() ? 0.0 : x.front();
    for (const auto &c : cell) x0 = std::min(x0, c.first);
    return x0;
}

double Carets::Row::right() const
{
    double x1 = x.empty() ? 0.0 : x.front();
    for (const auto &c : cell) x1 = std::max(x1, c.second);
    return x1;
}

const Carets::Row *Carets::rowOf(int position) const
{
    for (const Row &r : rows) if (position <= r.last()) return &r;
    return rows.empty() ? nullptr : &rows.back();
}

double Carets::xOf(int position) const
{
    const Row *r = rowOf(position);
    if (!r || r->x.empty()) return 0.0;
    return r->x[size_t(std::clamp(position - r->first, 0, int(r->x.size()) - 1))];
}

int Carets::nearest(QPointF at) const
{
    /* The row whose middle is nearest, then the place on it. */
    const Row *best = nullptr;
    double least = 0.0;
    for (const Row &r : rows) {
        const double off = std::abs(at.y() - (r.y + (down - up) / 2.0));
        if (!best || off < least) { best = &r; least = off; }
    }
    if (!best) return -1;
    int place = 0;
    least = -1.0;
    for (size_t i = 0; i < best->x.size(); ++i) {
        const double off = std::abs(at.x() - best->x[i]);
        if (!best->stop[i] || (least >= 0.0 && off >= least)) continue;
        place = int(i);
        least = off;
    }
    return best->first + place;
}

QRectF Carets::box() const
{
    if (rows.empty()) return QRectF();
    double x0 = rows.front().left(), x1 = rows.front().right();
    double y0 = rows.front().y, y1 = y0;
    for (const Row &r : rows) {
        x0 = std::min(x0, r.left());
        x1 = std::max(x1, r.right());
        y0 = std::min(y0, r.y);
        y1 = std::max(y1, r.y);
    }
    return QRectF(QPointF(x0, y0 - up), QPointF(x1, y1 + down));
}

/* ---- Drawing ---- */

QRectF Bounds(const Drawing &d)
{
    if (d.kind == Kind::Text) {
        const QRectF b = d.letters.box;
        if (b.isEmpty()) return QRectF();
        const double r = d.outlined ? d.width : 0.0;
        return QRectF(b.topLeft() * d.size + d.at, b.size() * d.size).adjusted(-r, -r, r, r);
    }
    const QRectF b = ShapePath(d).boundingRect();
    if (b.isEmpty() || d.kind == Kind::Line || !d.outlined) return b;
    const double r = d.width / 2.0;
    return b.adjusted(-r, -r, r, r);
}

QRectF Bounds(const Items &items)
{
    QRectF all;
    for (const Item &i : items)
        if (i.drawing) all |= PlaceOf(i).mapRect(Bounds(*i.drawing));
    return all;
}

QRectF BoundsOn(const Drawing &d, const QTransform &to)
{
    const bool text = d.kind == Kind::Text, ringed = d.outlined && d.kind != Kind::Line;
    /* The outline goes as far out all the way round... */
    double r = ringed ? d.width * std::sqrt(std::abs(to.determinant())) : 0.0;
    QRectF all;
    if (text) {
        /* Each different letter is turned once, and then only put in its places. */
        const QTransform place = QTransform(d.size, 0, 0, d.size, d.at.x(), d.at.y()) * to;
        const QTransform turn(place.m11(), place.m12(), place.m21(), place.m22(), 0, 0);
        std::vector<QRectF> boxes;
        boxes.reserve(d.letters.shapes.size());
        for (const Outline &o : d.letters.shapes)
            boxes.push_back(turn.map(PathOf(o)).boundingRect());
        for (const Letters::At &a : d.letters.places)
            all |= boxes[size_t(a.shape)].translated(place.map(a.pos));
    }
    else if (d.kind == Kind::Rect && !(d.corner > 0.0)) {
        /* ...but for a square corner, which stays one (DrawOn). */
        if (!d.box.isEmpty()) all = to.mapRect(Bounds(d));
        r = 0.0;
    }
    else {
        all = to.map(ShapePath(d)).boundingRect();
        r /= 2.0;
    }
    return all.isEmpty() ? QRectF() : all.adjusted(-r, -r, r, r);
}

template <int kChannels>
static void DrawOn(quint16 *px, int w, int h, const Drawing &d, const QTransform &toRaster)
{
/*
    Everything is worked out at the raster's own size first, each different letter once,
    then filled band by band, many at once. A band has only what touches it.
*/
    if (!px || w <= 0 || h <= 0 || d.kind == Kind::None) return;
    const double scale = std::sqrt(std::abs(toRaster.determinant()));
    if (!(scale > 0.0) || !std::isfinite(scale)) return;

    const bool text = d.kind == Kind::Text;
    const bool ringed = d.outlined && d.kind != Kind::Line && d.width > 0.0;
    /* A square corner stays one, so this outline is a shape: one box less another. */
    const bool square = ringed && d.kind == Kind::Rect && !(d.corner > 0.0);
    std::vector<Lines> shapes;
    std::vector<Letters::At> places;
    Lines frame;
    /* In two steps: turned and sized here, moved to where each goes below. */
    const QTransform turn(toRaster.m11(), toRaster.m12(), toRaster.m21(), toRaster.m22(),
                          0, 0);
    auto placed = [&places](int shape, const QPointF &p) {
        places.push_back({shape, QPointF(Snapped(p.x()), Snapped(p.y()))});
    };
    if (text) {
        const QTransform em = QTransform::fromScale(d.size, d.size) * turn;
        const QTransform place =
            QTransform(d.size, 0, 0, d.size, d.at.x(), d.at.y()) * toRaster;
        size_t points = 1;
        for (const Outline &o : d.letters.shapes) points += o.pts.size();
        /* Enough for a letter as tall as a photo, and no room for a file to ask for more
           than there is memory. */
        const int most = int(std::clamp<size_t>(4'000'000 / points, 4, 512));
        shapes.resize(d.letters.shapes.size());
        LayerUtil::EachOf(int(shapes.size()), [&](int k) {
            shapes[size_t(k)] = Lines(d.letters.shapes[size_t(k)], em, most);
            if (ringed) shapes[size_t(k)].measure();
        });
        for (const Letters::At &a : d.letters.places) placed(a.shape, place.map(a.pos));
    }
    else {
        shapes.push_back(Lines(OutlineOf(ShapePath(d)), turn, 2048));
        if (ringed && !square) shapes.back().measure();
        placed(0, QPointF(toRaster.dx(), toRaster.dy()));
        if (square) {
            const double r = d.width / 2.0;
            const QRectF hole = d.box.adjusted(r, r, -r, -r);
            QPainterPath path;
            path.addRect(d.box.adjusted(-r, -r, r, r));
            if (hole.width() > 0.0 && hole.height() > 0.0) {
                path.moveTo(hole.topLeft());            // the other way round: cut out
                path.lineTo(hole.bottomLeft());
                path.lineTo(hole.bottomRight());
                path.lineTo(hole.topRight());
                path.closeSubpath();
            }
            frame = Lines(OutlineOf(path), turn, 1);
        }
    }
    /* How far from an edge the outline goes: all of it outside a letter, half on each
       side of a shape's edge. */
    const float reach = ringed ? float(d.width * scale * (text ? 1.0 : 0.5)) : 0.0f;

    std::vector<Piece> pieces;
    for (const Letters::At &a : places) {
        const Lines &l = shapes[size_t(a.shape)];
        if (!l.loops.empty()) pieces.push_back({&l, a.pos, l.box.translated(a.pos)});
    }
    std::vector<Piece> framed;
    if (!frame.loops.empty())
        framed.push_back({&frame, places[0].pos, frame.box.translated(places[0].pos)});
    quint16 fill[3], outline[3];
    LayerStrokes::InLayer(d.kind == Kind::Line ? d.outline : d.fill, fill);
    LayerStrokes::InLayer(d.outline, outline);

    /* Of one height, whatever the computer: what is drawn must not depend on how many
       threads there are. */
    constexpr int kBand = 128;
    LayerUtil::EachOf((h + kBand - 1) / kBand, [&](int band) {
        const int top = band * kBand, rows = std::min(kBand, h - top);
        const QRectF here(0, top, w, rows);
        const size_t n = size_t(w) * size_t(rows);
        quint16 *out = px + size_t(top) * size_t(w) * kChannels;
        /* False when nothing of it is in this band. */
        auto filled = [&](const std::vector<Piece> &of, std::vector<uchar> &cover) {
            QPainterPath path;
            path.setFillRule(Qt::WindingFill);          // letters overlap in some fonts
            for (const Piece &p : of)
                if (p.box.adjusted(-1, -1, 1, 1).intersects(here))
                    for (const QPolygonF &loop : p.lines->loops)
                        path.addPolygon(loop.translated(p.at.x(), p.at.y() - top));
            if (path.isEmpty()) return false;
            cover.assign(n, 0);
            QImage image(cover.data(), w, rows, w, QImage::Format_Alpha8);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.fillPath(path, Qt::black);
            return true;
        };
        auto touched = [&] {
            const double r = reach + 1.0;
            return std::any_of(pieces.begin(), pieces.end(), [&](const Piece &p) {
                return p.box.adjusted(-r, -r, r, r).intersects(here);
            });
        };
        std::vector<uchar> body, ring;
        const bool solid = (d.filled || text || d.kind == Kind::Line) &&
                           filled(pieces, body);
        const bool ringHere = square ? filled(framed, ring) : ringed && touched();
        if (ringHere && !square) {
            ring.assign(n, 0);
            /* Under a letter all through, or the photo would show between the two. */
            if (text && solid) ring = body;
            /* Taking the edge to be straight in each square. On text there is no far side
               to it: that is the letter. One less than a pixel wide goes by which side of
               the edge a pixel is on, so where a letter is in it its middle has to do. */
            if (text) {
                const bool thin = reach < 1.0f && solid;
                Near(pieces, w, top, rows, reach, ring,
                     [&](size_t i) { return !thin || body[i] == 0; },
                     [&](size_t i, float a, float grain) {
                         const bool in = thin && body[i] > 127;
                         return std::clamp((reach + (in ? a : -a)) / grain + 0.5f,
                                           0.0f, 1.0f);
                     });
            }
            else
                Near(pieces, w, top, rows, reach, ring, [](size_t) { return true; },
                     [&](size_t, float a, float grain) {
                         const float g = grain / 2;
                         return std::clamp((std::min(a + g, reach) -
                                            std::max(a - g, -reach)) / grain, 0.0f, 1.0f);
                     });
        }
        if (text && ringHere) Lay<kChannels>(out, ring, outline);
        if (solid) Lay<kChannels>(out, body, fill);
        if (!text && ringHere) Lay<kChannels>(out, ring, outline);
    });
}

void Draw(quint16 *px, int w, int h, const Drawing &d, const QTransform &toRaster)
{
    DrawOn<4>(px, w, h, d, toRaster);
}

void Cover(quint16 *plane, int w, int h, const Drawing &d, const QTransform &toRaster)
{
    DrawOn<1>(plane, w, h, d, toRaster);
}

} // namespace LayerDrawing
