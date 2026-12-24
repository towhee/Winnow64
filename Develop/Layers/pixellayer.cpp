#include "Develop/Layers/pixellayer.h"
#include "Develop/Layers/layerdrawing.h"
#include "Develop/Layers/layersoft.h"
#include <QColorSpace>
#include <QCryptographicHash>
#include <QFuture>
#include <QHash>
#include <QMutexLocker>
#include <QThreadPool>
#include <QtConcurrent>
#include <atomic>
#include <algorithm>
#include <cmath>

namespace {

/* Rows in parallel over the global pool, in line when there is little to do. */
template <class Fn>
void ParallelRows(int rows, qint64 pixels, Fn fn)
{
    const int maxThreads = qMax(1, QThreadPool::globalInstance()->maxThreadCount());
    const int chunks = int(qMin<qint64>(qMin(maxThreads, rows), pixels >> 15));
    if (chunks < 2) { fn(0, rows); return; }
    const int per = (rows + chunks - 1) / chunks;
    QVector<QFuture<void>> futures;
    futures.reserve(chunks);
    for (int y0 = 0; y0 < rows; y0 += per) {
        const int y1 = qMin(rows, y0 + per);
        futures.append(QtConcurrent::run(QThreadPool::globalInstance(),
                                         [&fn, y0, y1] { fn(y0, y1); }));
    }
    for (QFuture<void> &f : futures) f.waitForFinished();
}

constexpr float kTop = 65535.0f;
constexpr double kPi = 3.14159265358979323846;     // MSVC has no M_PI

/* encoded 16-bit -> linear, for the opaque pixels (nearly all of most layers). */
const std::vector<float> &DecodeTable()
{
    static const std::vector<float> t = [] {
        std::vector<float> v(65536);
        for (int i = 0; i < 65536; ++i) v[size_t(i)] = PixelLayer::decode(i / kTop);
        return v;
    }();
    return t;
}

int LevelSize(int full, int k)
{
    const int block = 1 << k;
    return qMax(1, (full + block - 1) / block);
}

/* Drawn layers with strokes on them, and text and shapes (see drawShared), the most
   recently used last, within a byte budget. A full-frame layer at full size is left out:
   it would push out the small ones a drag lives on, and is drawn once, when the drag is
   over. So is a scrap, such as the 5 x 5 pixels the white balance dropper asks for at
   every move. */
struct DrawnCache {
    struct Entry {
        QByteArray key;
        std::shared_ptr<const PixelLayer::Raster> raster;
    };
    QMutex mutex;
    QVector<Entry> entries;
    static constexpr qint64 kMaxBytes = 256LL * 1024 * 1024;
    static constexpr qint64 kMaxOne = kMaxBytes / 4;
    static constexpr qint64 kMinOne = 32 * 1024;
    static constexpr int kMaxEntries = 256;         // a layer can have 200 shapes on it

    static qint64 BytesOf(const PixelLayer::Raster &r)
    {
        return qint64(r.px.size() + r.painted.size()) * 2;
    }
    static bool Keeps(const PixelLayer::Raster &r)
    {
        return BytesOf(r) >= kMinOne && BytesOf(r) <= kMaxOne;
    }

    std::shared_ptr<const PixelLayer::Raster> get(const QByteArray &key)
    {
        QMutexLocker lk(&mutex);
        for (int i = 0; i < entries.size(); ++i) {
            if (entries[i].key != key) continue;
            entries.append(entries.takeAt(i));
            return entries.last().raster;
        }
        return nullptr;
    }
    void put(const QByteArray &key, std::shared_ptr<const PixelLayer::Raster> raster)
    {
        if (!Keeps(*raster)) return;
        QMutexLocker lk(&mutex);
        for (int i = 0; i < entries.size(); ++i)
            if (entries[i].key == key) { entries.removeAt(i); break; }
        entries.append({key, std::move(raster)});
        qint64 total = 0;
        for (const Entry &e : entries) total += BytesOf(*e.raster);
        while (entries.size() > 1 && (total > kMaxBytes || entries.size() > kMaxEntries)) {
            total -= BytesOf(*entries.first().raster);
            entries.removeFirst();
        }
    }
};

DrawnCache &Drawn()
{
    static DrawnCache c;
    return c;
}

quint64 NextSerial()
{
    static std::atomic<quint64> n{0};
    return ++n;
}

QByteArray HashOf(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
}

/* Catmull-Rom weights for the four samples round a point t (0..1) past the second. */
inline void CubicWeights(float t, float w[4])
{
    const float t2 = t * t, t3 = t2 * t;
    w[0] = 0.5f * (-t3 + 2.0f * t2 - t);
    w[1] = 0.5f * (3.0f * t3 - 5.0f * t2 + 2.0f);
    w[2] = 0.5f * (-3.0f * t3 + 4.0f * t2 + t);
    w[3] = 0.5f * (t3 - t2);
}

} // namespace

namespace PixelLayer {

float encode(float linear)
{
    return linear <= 0.0f ? 0.0f : std::pow(linear, 1.0f / 2.2f);
}

float decode(float encoded)
{
    return encoded <= 0.0f ? 0.0f : std::pow(encoded, 2.2f);
}

/* ---- Source ---- */

Source::Source(Bitmap full)
    : number(NextSerial()), w(full.w), h(full.h), channels(full.channels())
{
    levels.push_back(std::make_shared<const Bitmap>(std::move(full)));
}

qint64 Source::bytes() const
{
    /* The levels add a third at most; counted up front so a cache's total does not
       creep up behind its back as they are made. */
    return qint64(w) * h * channels * 2 * 4 / 3;
}

std::shared_ptr<const Bitmap> Source::level(int k) const
{
    QMutexLocker lk(&mutex);
    k = qBound(0, k, 16);
    while (int(levels.size()) <= k) {
        const std::shared_ptr<const Bitmap> from = levels.back();
        if (from->w <= 1 && from->h <= 1) return from;
        auto to = std::make_shared<Bitmap>();
        to->w = (from->w + 1) / 2;
        to->h = (from->h + 1) / 2;
        to->opaque = from->opaque;
        const int nc = to->channels();
        to->px.resize(size_t(to->w) * size_t(to->h) * size_t(nc));
        const Bitmap &a = *from;
        Bitmap &b = *to;
        ParallelRows(b.h, qint64(b.w) * b.h, [&a, &b, nc](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const quint16 *r0 = a.px.data() + size_t(y) * 2 * a.w * nc;
                const quint16 *r1 = 2 * y + 1 < a.h ? r0 + size_t(a.w) * nc : nullptr;
                quint16 *o = b.px.data() + size_t(y) * b.w * nc;
                for (int x = 0; x < b.w; ++x, o += nc) {
                    const size_t i = size_t(x) * 2 * nc;
                    const bool right = 2 * x + 1 < a.w;
                    const quint32 n = !b.opaque ? 4u : (right ? 2u : 1u) * (r1 ? 2u : 1u);
                    for (int c = 0; c < nc; ++c) {
                        quint32 s = r0[i + c];
                        if (right) s += r0[i + nc + c];
                        if (r1) s += r1[i + c] + (right ? r1[i + nc + c] : 0u);
                        o[c] = quint16((s + n / 2) / n);
                    }
                }
            }
        });
        levels.push_back(to);
    }
    return levels[size_t(k)];
}

/* ---- Placement ---- */

double scaleIn(const PixelContent &c, double longEdge)
{
    return c.w > 0 ? c.size * longEdge / c.w : 0.0;
}

QTransform toOriented(const PixelContent &c, double ow, double oh)
{
    const double s = scaleIn(c, std::max(ow, oh));
    /* cos and sin of a quarter turn are exact, or a pasted layer turned with its photo
       would be resampled by an offset of 1e-13 of a pixel. */
    double cs, sn;
    if      (c.rotation == 0.0)                        { cs = 1.0;  sn = 0.0; }
    else if (c.rotation == 90.0)                       { cs = 0.0;  sn = 1.0; }
    else if (c.rotation == -90.0)                      { cs = 0.0;  sn = -1.0; }
    else if (std::abs(c.rotation) == 180.0)            { cs = -1.0; sn = 0.0; }
    else {
        const double a = c.rotation * kPi / 180.0;
        cs = std::cos(a);
        sn = std::sin(a);
    }
    /* Row vectors (QTransform): x' = m11 u + m21 v + dx, y' = m12 u + m22 v + dy. */
    const double hu = c.w * 0.5, hv = c.h * 0.5;
    return QTransform(s * cs, s * sn, -s * sn, s * cs,
                      c.cx * ow - s * (cs * hu - sn * hv),
                      c.cy * oh - s * (sn * hu + cs * hv));
}

QTransform toWork(const PixelContent &c, int ww, int wh, int degrees)
{
    const bool swap = degrees == 90 || degrees == 270;
    const QTransform t = toOriented(c, swap ? wh : ww, swap ? ww : wh);
    /* The oriented frame back to the source, as BrushStamp::point maps a stroke. */
    switch (degrees) {
    case 90:  return t * QTransform(0, -1, 1, 0, 0, wh);        // X = y,      Y = wh - x
    case 180: return t * QTransform(-1, 0, 0, -1, ww, wh);      // X = ww - x, Y = wh - y
    case 270: return t * QTransform(0, 1, -1, 0, ww, 0);        // X = ww - y, Y = x
    default:  return t;
    }
}

void place(PixelContent &c, QPointF topLeft, double scale, double ow, double oh)
{
    if (c.w <= 0 || c.h <= 0 || ow <= 0.0 || oh <= 0.0) return;
    double x = topLeft.x(), y = topLeft.y();
    if (scale == 1.0) { x = std::round(x); y = std::round(y); }
    c.rotation = 0.0;
    c.size = scale * c.w / std::max(ow, oh);
    c.cx = (x + scale * c.w * 0.5) / ow;
    c.cy = (y + scale * c.h * 0.5) / oh;
}

QImage cutOut(const QImage &picture, const std::vector<float> &mask, int w, int h,
              int degrees)
{
    const bool swap = degrees == 90 || degrees == 270;
    if (w <= 0 || h <= 0 || mask.size() != size_t(w) * size_t(h) ||
        picture.size() != QSize(swap ? h : w, swap ? w : h))
        return QImage();
    constexpr float kFaintest = 1.0f / 512.0f;
    QImage out = picture.convertToFormat(QImage::Format_RGBA64);
    if (out.isNull()) return out;
    const float *cover = mask.data();
    uchar *bits = out.bits();                   // detached here, not in the threads
    const qsizetype stride = out.bytesPerLine();
    const int ow = out.width(), oh = out.height();
    ParallelRows(oh, qint64(ow) * oh, [=](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            quint16 *p = reinterpret_cast<quint16 *>(bits + y * stride);
            for (int x = 0; x < ow; ++x, p += 4) {
                int sx = x, sy = y;             // the same pixel on the unturned frame
                switch (degrees) {
                case 90:  sx = y;         sy = h - 1 - x; break;
                case 180: sx = w - 1 - x; sy = h - 1 - y; break;
                case 270: sx = w - 1 - y; sy = x;         break;
                default: break;
                }
                const float v = cover[size_t(sy) * size_t(w) + size_t(sx)];
                if (v >= kFaintest) p[3] = quint16(std::min(v, 1.0f) * kTop + 0.5f);
                else p[0] = p[1] = p[2] = p[3] = 0;
            }
        }
    });
    return out;
}

int levelFor(double scale)
{
    if (!(scale > 0.0) || scale >= 1.0) return 0;
    return qBound(0, int(std::lround(-std::log2(scale))), 16);
}

/* ---- Drawing ---- */

namespace {

/*
    One sample of a level at u, v (its own pixels, whole at a pixel's center),
    premultiplied RGBA at 16-bit scale. Clamp says what is past the edge: the edge pixel
    again, or nothing. False when the sample touches none of the level.
*/
template <bool Clamp>
inline bool SampleAt(const Bitmap &b, double u, double v, float out[4])
{
    /* Snap what is a pixel center but for rounding in the mapping. */
    const double ru = std::round(u), rv = std::round(v);
    double su = std::abs(u - ru) < 1e-6 ? ru : u;
    double sv = std::abs(v - rv) < 1e-6 ? rv : v;
    if constexpr (Clamp) {
        su = std::clamp(su, -1.0, double(b.w));
        sv = std::clamp(sv, -1.0, double(b.h));
    }
    else if (su < -2.0 || sv < -2.0 || su > b.w + 1.0 || sv > b.h + 1.0) return false;
    const int nc = b.channels();
    const int iu0 = int(std::floor(su)), iv0 = int(std::floor(sv));
    if (su == iu0 && sv == iv0) {
        int x = iu0, y = iv0;
        if constexpr (Clamp) {
            x = std::clamp(x, 0, b.w - 1);
            y = std::clamp(y, 0, b.h - 1);
        }
        else if (x < 0 || y < 0 || x >= b.w || y >= b.h) return false;
        const quint16 *s = b.px.data() + (size_t(y) * b.w + x) * nc;
        for (int ch = 0; ch < 3; ++ch) out[ch] = s[ch];
        out[3] = b.opaque ? kTop : s[3];
        return true;
    }
    float wu[4], wv[4], acc[4] = {0, 0, 0, 0};
    CubicWeights(float(su - iu0), wu);
    CubicWeights(float(sv - iv0), wv);
    for (int j = 0; j < 4; ++j) {
        int sy = iv0 - 1 + j;
        if constexpr (Clamp) sy = std::clamp(sy, 0, b.h - 1);
        if (sy < 0 || sy >= b.h || wv[j] == 0.0f) continue;
        const quint16 *row = b.px.data() + size_t(sy) * b.w * nc;
        for (int i = 0; i < 4; ++i) {
            int sx = iu0 - 1 + i;
            if constexpr (Clamp) sx = std::clamp(sx, 0, b.w - 1);
            if (sx < 0 || sx >= b.w) continue;
            const float wt = wu[i] * wv[j];
            const quint16 *s = row + size_t(sx) * nc;
            for (int ch = 0; ch < 3; ++ch) acc[ch] += wt * s[ch];
            acc[3] += wt * (b.opaque ? kTop : float(s[3]));
        }
    }
    /* The kernel overshoots at a hard edge. Coverage is held to 0..1 and a color to its
       own coverage, which is all premultiplied can mean. */
    out[3] = std::clamp(acc[3], 0.0f, kTop);
    for (int ch = 0; ch < 3; ++ch) out[ch] = std::clamp(acc[ch], 0.0f, out[3]);
    return true;
}

} // namespace

bool fillsFrame(const PixelContent &c)
{
    constexpr double kSame = 1e-6;
    return !c.asset.isEmpty() && !c.bakedFrom.isEmpty() && c.w > 0 && c.h > 0 &&
           !c.hasStrokes() &&
           std::abs(c.cx - 0.5) < kSame && std::abs(c.cy - 0.5) < kSame &&
           std::abs(c.size - double(c.w) / std::max(c.w, c.h)) < kSame &&
           std::abs(std::remainder(c.rotation, 90.0)) < kSame;
}

bool fill(float *rgb, const Source &src, const PixelContent &c, int ww, int wh, int degrees,
          const QRect &windowIn, const OutputTransform::Inverse &tone)
{
    if (ww <= 0 || wh <= 0 || c.w != src.width() || c.h != src.height()) return false;
    const QRect window = windowIn.isNull() ? QRect(0, 0, ww, wh) : windowIn;
    const double scale = scaleIn(c, std::max(ww, wh));
    if (!(scale > 0.0)) return false;
    const int k = levelFor(scale);
    const std::shared_ptr<const Bitmap> level = src.level(k);
    const double block = double(1 << k);
    QTransform t = QTransform::fromScale(block, block) * toWork(c, ww, wh, degrees);
    t *= QTransform::fromTranslate(-window.x(), -window.y());
    bool ok = false;
    const QTransform inv = t.inverted(&ok);
    if (!ok) return false;
    const Bitmap &b = *level;
    const std::vector<float> &dec = DecodeTable();
    const int w = window.width(), h = window.height();
    const double iu = inv.m11(), iv = inv.m12();        // one window pixel right
    ParallelRows(h, qint64(w) * h, [&](int r0, int r1) {
        for (int y = r0; y < r1; ++y) {
            float *o = rgb + size_t(y) * w * 3;
            const QPointF p = inv.map(QPointF(0.5, y + 0.5));
            for (int x = 0; x < w; ++x, o += 3) {
                float s[4];
                SampleAt<true>(b, p.x() + iu * x - 0.5, p.y() + iv * x - 0.5, s);
                for (int ch = 0; ch < 3; ++ch) o[ch] = dec[size_t(s[ch] + 0.5f)];
                tone.ToScene(o);
            }
        }
    });
    return true;
}

/* A layer's own 0..1 coordinates to the pixels of the window, and the length of its long
   edge there. */
static QTransform StrokesTo(const PixelContent &c, int ww, int wh, int degrees,
                            const QRect &window, double *longEdge)
{
    *longEdge = scaleIn(c, std::max(ww, wh)) * std::max(c.w, c.h);
    return QTransform::fromScale(c.w, c.h) * toWork(c, ww, wh, degrees) *
           QTransform::fromTranslate(-window.x(), -window.y());
}

/* The raster in a box that holds it, empty round it; with room for the painted share, if
   it is wanted. Made from `from`, which is given up, or a copy of it. */
static Raster Grown(Raster from, const QRect &box, bool painted)
{
    const bool same = box == QRect(from.x, from.y, from.w, from.h);
    if (same && (!painted || !from.painted.empty())) return from;
    const size_t n = size_t(box.width()) * size_t(box.height());
    if (same) {
        from.painted.assign(n, 0);
        return from;
    }
    Raster out;
    out.x = box.x();
    out.y = box.y();
    out.w = box.width();
    out.h = box.height();
    out.fromPhoto = from.fromPhoto;
    out.beforeLook = from.beforeLook;
    out.px.assign(n * 4, 0);
    if (painted) out.painted.assign(n, 0);
    auto copy = [&](const std::vector<quint16> &a, std::vector<quint16> &b, size_t nc) {
        if (a.empty() || b.empty()) return;
        ParallelRows(from.h, qint64(from.w) * from.h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y)
                std::copy_n(a.data() + size_t(y) * from.w * nc, size_t(from.w) * nc,
                            b.data() + (size_t(from.y - out.y + y) * out.w +
                                        size_t(from.x - out.x)) * nc);
        });
    };
    copy(from.px, out.px, 4);
    copy(from.painted, out.painted, 1);
    return out;
}

/* The layer's own pixels as they land, before any stroke. */
static Raster DrawPlain(const Source &src, const PixelContent &c, int ww, int wh,
                        int degrees, const QRect &windowIn)
{
    Raster out;
    out.fromPhoto = c.fromPhoto;
    out.beforeLook = c.beforeLook;
    if (ww <= 0 || wh <= 0 || c.w != src.width() || c.h != src.height()) return out;
    const QRect window = windowIn.isNull() ? QRect(0, 0, ww, wh) : windowIn;
    const double scale = scaleIn(c, std::max(ww, wh));
    if (!(scale > 0.0)) return out;

    const int k = levelFor(scale);
    const std::shared_ptr<const Bitmap> level = src.level(k);
    const double block = double(1 << k);
    /* Level pixels -> window pixels, and back. */
    QTransform t = QTransform::fromScale(block, block) * toWork(c, ww, wh, degrees);
    t *= QTransform::fromTranslate(-window.x(), -window.y());
    bool ok = false;
    const QTransform inv = t.inverted(&ok);
    if (!ok) return out;

    /* The kernel reaches two level pixels past the layer's edge. */
    const QRectF box = t.mapRect(QRectF(-2.0, -2.0, level->w + 4.0, level->h + 4.0));
    const int x0 = qMax(0, int(std::floor(qMax(box.left(), -1.0))));
    const int y0 = qMax(0, int(std::floor(qMax(box.top(), -1.0))));
    const int x1 = int(std::ceil(qMin(box.right(), double(window.width()))));
    const int y1 = int(std::ceil(qMin(box.bottom(), double(window.height()))));
    if (x1 <= x0 || y1 <= y0) return out;
    out.x = x0;
    out.y = y0;
    out.w = x1 - x0;
    out.h = y1 - y0;
    out.px.assign(size_t(out.w) * size_t(out.h) * 4, 0);

    const Bitmap &b = *level;
    const double iu = inv.m11(), iv = inv.m12();        // one window pixel right
    ParallelRows(out.h, qint64(out.w) * out.h, [&](int r0, int r1) {
        for (int y = r0; y < r1; ++y) {
            quint16 *o = out.px.data() + size_t(y) * out.w * 4;
            const QPointF p = inv.map(QPointF(x0 + 0.5, y0 + y + 0.5));
            for (int x = 0; x < out.w; ++x, o += 4) {
                float v[4];
                if (!SampleAt<false>(b, p.x() + iu * x - 0.5, p.y() + iv * x - 0.5, v))
                    continue;
                for (int ch = 0; ch < 4; ++ch) o[ch] = quint16(v[ch] + 0.5f);
            }
        }
    });
    return out;
}

/* The shadow of a drawing, in the pixels of the render. */
struct Shadow {
    double strength = 0.0;                      // 0..1
    double sigma = 0.0;
    QPointF way;                                // from the drawing to its shadow
    double reach() const { return sigma < LayerSoft::kFaintest ? 0.0 : 5.0 * sigma + 1.0; }
};

static Shadow ShadowOf(const LayerDrawing::Drawing &d, const PixelContent &c, int ww,
                       int wh, int degrees)
{
    Shadow s;
    const double unit = std::max(c.w, c.h) * scaleIn(c, std::max(ww, wh));
    if (!d.shaded || !(d.strength > 0.0) || !(unit > 0.0) || !std::isfinite(unit)) return s;
    s.strength = d.strength / 100.0;
    s.sigma = d.softness * unit;
    /* Down and to the right on the upright photo, and from there to how it is stored, as
       toWork goes. */
    const double k = d.distance * unit * 0.70710678118654752;
    s.way = degrees == 90 ? QPointF(k, -k) : degrees == 180 ? QPointF(-k, -k)
          : degrees == 270 ? QPointF(-k, k) : QPointF(k, k);
    return s;
}

/*
    Put its shadow under a drawing. It is black, so nothing of it shows but where the
    drawing lets the photo through: only the coverage changes, by what is left of it.

    THE SHADOW IS DRAWN, as the drawing is, where it falls: moving the picture of the
    drawing would round the way to whole pixels, and the preview would not be the export
    made smaller. A soft one is drawn smaller, in blocks of a sixteenth of its sigma, so
    that a wide blur of something scaled far past the photo is no more work than another.

    toFrame takes the drawing to the whole frame, and corner is where the raster lies in
    it: the blocks lie where the photo has them, whichever part of it is drawn.
*/
static void Shade(Raster &out, const Shadow &s, const LayerDrawing::Drawing &d,
                  const QTransform &toFrame, const QPoint &corner)
{
    const bool soft = s.sigma >= LayerSoft::kFaintest;
    const int block = soft ? std::max(1, int(s.sigma / 16.0)) : 1;
    const double reach = s.reach() + 2.0 * block + 1.0;
    const QTransform at = toFrame * QTransform::fromTranslate(s.way.x(), s.way.y());
    const QRectF need = at.mapRect(LayerDrawing::Bounds(d)).adjusted(-1, -1, 1, 1) &
                        QRectF(corner, QSizeF(out.w, out.h))
                            .adjusted(-reach, -reach, reach, reach);
    if (need.isEmpty()) return;
    const QPoint first(int(std::floor(need.left() / block)),
                       int(std::floor(need.top() / block)));
    const int w = int(std::ceil(need.right() / block)) - first.x();
    const int h = int(std::ceil(need.bottom() / block)) - first.y();
    std::vector<quint16> plane(size_t(w) * size_t(h), 0);
    LayerDrawing::Cover(plane.data(), w, h, d,
                        at * QTransform::fromScale(1.0 / block, 1.0 / block)
                           * QTransform::fromTranslate(-first.x(), -first.y()));
    LayerSoft::Soft softened;
    if (soft) {
        auto down = [block](int v) { return int(std::floor(double(v) / block)); };
        const QPoint from(down(corner.x()), down(corner.y()));
        const QPoint to(down(corner.x() + out.w - 1), down(corner.y() + out.h - 1));
        /* Drawing it in blocks softens it a little by itself (Softened has the rest). */
        const double own = (double(block) * block - 1.0) / 4.0;
        softened = LayerSoft::Softened(plane.data(), 1, w, h,
                                       QRect(from - first, to - first),
                                       std::sqrt(s.sigma * s.sigma - own) / block, first);
        /* Its rows are asked for in the raster's own pixels from here. */
        softened.x0 = (softened.x0 + first.x()) * block - corner.x();
        softened.y0 = (softened.y0 + first.y()) * block - corner.y();
        softened.k *= block;
    }
    const quint32 strength = quint32(std::lround(std::min(1.0, s.strength) * 65535.0));
    ParallelRows(out.h, qint64(out.w) * out.h, [&](int y0, int y1) {
        std::vector<quint16> row(size_t(out.w), 0);
        for (int y = y0; y < y1; ++y) {
            int x0 = 0, x1 = out.w;
            if (soft) softened.row(0, y, out.w, row.data());
            else {
                const int sy = y + corner.y() - first.y(), off = corner.x() - first.x();
                if (sy < 0 || sy >= h) continue;
                x0 = std::max(0, -off);
                x1 = std::min(out.w, w - off);
                if (x1 <= x0) continue;
                std::copy_n(plane.data() + size_t(sy) * size_t(w) + size_t(x0 + off),
                            size_t(x1 - x0), row.data() + x0);
            }
            quint16 *a = out.px.data() + (size_t(y) * size_t(out.w) + size_t(x0)) * 4 + 3;
            for (int x = x0; x < x1; ++x, a += 4) {
                const quint32 v = (row[size_t(x)] * strength + 32767u) / 65535u;
                *a = quint16(*a + ((65535u - *a) * v + 32767u) / 65535u);
            }
        }
    });
}

/* A text or a shape on its way to the frame. */
struct Landing {
    const LayerDrawing::Drawing *drawing = nullptr;
    QTransform toFrame;                         // from the drawing's own coordinates
    Shadow shadow;
    QRect  box;                                 // what it covers of the window, if any
};

static Landing LandingOf(const LayerDrawing::Item &item, const PixelContent &c, int ww,
                         int wh, int degrees, const QRect &window)
{
    Landing l;
    const double unit = std::max(c.w, c.h);
    l.drawing = item.drawing.get();
    if (!l.drawing) return l;
    l.toFrame = LayerDrawing::PlaceOf(item) * QTransform::fromScale(unit, unit) *
                toWork(c, ww, wh, degrees);
    /* In doubles until it is cut to the window: it may be placed far off the photo, or
       scaled past what an int can hold. */
    const QRectF bounds = LayerDrawing::Bounds(*l.drawing);
    if (bounds.isEmpty()) return l;
    const QRectF body = l.toFrame.mapRect(bounds).adjusted(-1, -1, 1, 1), part(window);
    QRectF box = body & part;
    l.shadow = ShadowOf(*l.drawing, c, ww, wh, degrees);
    if (l.shadow.strength > 0.0) {
        const double r = l.shadow.reach();
        box |= body.translated(l.shadow.way).adjusted(-r, -r, r, r) & part;
    }
    if (!box.isEmpty()) l.box = box.toAlignedRect();
    return l;
}

/* Clear, over that part of the frame; x and y are in the window. */
static Raster ClearRaster(const QRect &box, const QRect &window)
{
    Raster out;
    out.x = box.x() - window.x();
    out.y = box.y() - window.y();
    out.w = box.width();
    out.h = box.height();
    out.px.assign(size_t(out.w) * size_t(out.h) * 4, 0);
    return out;
}

static Raster DrawLanding(const Landing &l, const QRect &window)
{
    if (l.box.isEmpty()) return Raster();
    Raster out = ClearRaster(l.box, window);
    LayerDrawing::Draw(out.px.data(), out.w, out.h, *l.drawing,
                       l.toFrame * QTransform::fromTranslate(-l.box.x(), -l.box.y()));
    if (l.shadow.strength > 0.0)
        Shade(out, l.shadow, *l.drawing, l.toFrame, l.box.topLeft());
    return out;
}

/* One raster over another that is large enough for it. */
static void LayOver(Raster &on, const Raster &r)
{
    ParallelRows(r.h, qint64(r.w) * r.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const quint16 *s = r.px.data() + size_t(y) * size_t(r.w) * 4;
            quint16 *o = on.px.data() + (size_t(y + r.y - on.y) * size_t(on.w) +
                                         size_t(r.x - on.x)) * 4;
            for (int x = 0; x < r.w; ++x, s += 4, o += 4) {
                const quint32 under = 65535u - s[3];
                if (under == 65535u) continue;
                for (int k = 0; k < 4; ++k)
                    o[k] = quint16(s[k] + (o[k] * under + 32767u) / 65535u);
            }
        }
    });
}

/*
    The texts or shapes of a layer as they land, before any stroke: each with its shadow
    over those before it, as if they had a layer each.

    where says how the layer lands and in which window, whatever is on it. By that and its
    own text each of several is remembered: a drag changes one, and the others are only
    laid down again.
*/
static Raster DrawItems(const LayerDrawing::Items &items, const PixelContent &c, int ww,
                        int wh, int degrees, const QRect &window, const QByteArray &where)
{
    if (items.size() == 1)
        return DrawLanding(LandingOf(items[0], c, ww, wh, degrees, window), window);
    std::vector<Landing> landings;
    QRect all;
    for (const LayerDrawing::Item &i : items) {
        landings.push_back(LandingOf(i, c, ww, wh, degrees, window));
        all |= landings.back().box;
    }
    if (all.isEmpty()) return Raster();
    Raster out = ClearRaster(all, window);
    for (size_t i = 0; i < items.size(); ++i) {
        if (landings[i].box.isEmpty()) continue;
        const QByteArray key = where + "one" + HashOf(items[i].json.toUtf8());
        std::shared_ptr<const Raster> r = Drawn().get(key);
        if (!r) {
            r = std::make_shared<Raster>(DrawLanding(landings[i], window));
            Drawn().put(key, r);
        }
        LayOver(out, *r);
    }
    return out;
}

std::shared_ptr<const Raster>
drawShared(const Source *src, const PixelContent &c, const LayerStrokes::List *packed,
           int ww, int wh, int degrees, const QRect &windowIn)
{
    auto none = [&c] {
        auto r = std::make_shared<Raster>();
        r->fromPhoto = c.fromPhoto;
        r->beforeLook = c.beforeLook;
        return r;
    };
    if (ww <= 0 || wh <= 0 || c.w <= 0 || c.h <= 0) return none();
    if (src ? c.w != src->width() || c.h != src->height() : !c.asset.isEmpty())
        return none();                          // not its pixels, or they are missing
    const QRect window = windowIn.isNull() ? QRect(0, 0, ww, wh) : windowIn;
    std::shared_ptr<const LayerDrawing::Items> drawing;
    if (c.isDrawing()) drawing = LayerDrawing::ReadItems(c.drawing);
    LayerStrokes::List strokes;
    if (packed) strokes = *packed;
    const LayerStrokes::List last = LayerStrokes::FromJson(c.strokes);
    strokes.insert(strokes.end(), last.begin(), last.end());
    const size_t n = strokes.size();
    if (n == 0 && !drawing)
        return std::make_shared<Raster>(src ? DrawPlain(*src, c, ww, wh, degrees, window)
                                            : Raster(*none()));

    /* What the picture depends on but the strokes in the recipe. */
    QByteArray where = QByteArray::number(src ? src->serial() : 0) + '|' +
                       c.strokeAsset.toLatin1();
    for (double v : {c.cx, c.cy, c.size, c.rotation})
        where += '|' + QByteArray::number(v, 'g', 17);
    for (int v : {c.w, c.h, ww, wh, degrees, window.x(), window.y(), window.width(),
                  window.height()})
        where += '|' + QByteArray::number(v);
    where += packed ? "|k" : "|-";              // its strokes could be read
    where += c.fromPhoto ? 'p' : '-';
    where += c.beforeLook ? "b|" : "-|";
    const QByteArray place = where;
    if (drawing) where += HashOf(c.drawing.toUtf8()) + '|';
    if (n == 0) {
        /* Drawing it costs more than laying it down, and it is laid down at every tick
           of whatever is being dragged under or over it. */
        if (auto hit = Drawn().get(where + "bare")) return hit;
        auto out = std::make_shared<Raster>(
            DrawItems(*drawing, c, ww, wh, degrees, window, place));
        Drawn().put(where + "bare", out);
        return out;
    }

    LayerStrokes::Place onWindow;
    onWindow.toRaster = StrokesTo(c, ww, wh, degrees, window, &onWindow.longEdge);
    /* A blur brings in what lies outside the window, as far as this: the layer is drawn
       with that much round it. In powers of two, so a further stroke does not always make
       a new size of it, for which nothing drawn before could be used. */
    int margin = 0;
    if (const double reach = LayerStrokes::BlurReach(
            QRectF(QPointF(0, 0), window.size()), strokes, onWindow); reach > 0.0) {
        margin = 16;
        while (margin < reach && margin < std::max(ww, wh)) margin *= 2;
        where += "|r" + QByteArray::number(margin);
    }
    const QByteArray key = where + HashOf(c.strokes.toUtf8());
    if (auto hit = Drawn().get(key)) return hit;
    const QRect about = QRect(QPoint(0, 0), window.size())
                            .adjusted(-margin, -margin, margin, margin);
    auto plain = [&] {
        if (!src && !drawing) return Raster(*none());
        const QRect part = about.translated(window.topLeft());
        Raster r = src ? DrawPlain(*src, c, ww, wh, degrees, part)
                       : DrawItems(*drawing, c, ww, wh, degrees, part,
                                   margin ? place + "|r" + QByteArray::number(margin)
                                          : place);
        if (!r.isEmpty()) { r.x -= margin; r.y -= margin; }
        return r;
    };
    /* What a box of the layer comes to with strokes from `from` up to `to` on it, in whole
       pixels of the window. One at a time, so it is the same however many were drawn
       before. */
    auto filled = [&](QRect box, size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
            const QRectF f = LayerStrokes::Filled(QRectF(box), strokes[i], onWindow)
                             & QRectF(about);
            box = f.isEmpty() ? QRect() : f.toAlignedRect();
        }
        return box;
    };
    auto boxOf = [](const Raster &r) { return QRect(r.x, r.y, r.w, r.h); };
    auto planes = [](Raster &r) {
        return LayerStrokes::Planes{r.px.data(),
                                    r.painted.empty() ? nullptr : r.painted.data()};
    };
    /* `whole` is written only when a stroke laid changes it (LayerStrokes::Changes). */
    auto lay = [&](Raster &on, const Raster *whole, size_t from, size_t to) {
        LayerStrokes::Place at = onWindow;
        at.toRaster *= QTransform::fromTranslate(-on.x, -on.y);
        at.origin = window.topLeft() + QPoint(on.x, on.y);
        LayerStrokes::Lay(planes(on),
                          whole ? planes(const_cast<Raster &>(*whole))
                                : LayerStrokes::Planes(),
                          on.w, on.h, strokes, from, to, at);
    };
    auto share = [&](size_t to) {               // is the painted part worth keeping?
        return c.fromPhoto && LayerStrokes::Paints(strokes, 0, to);
    };

    /* The layer's own pixels, and with all but the last stroke on them. The strokes in the
       recipe are what a drag changes, so the packed ones alone have no "last". */
    std::shared_ptr<const Raster> bare, below;
    QByteArray belowKey;
    if (!last.empty() && n > 1) {
        QJsonArray but = LayerStrokes::ArrayOf(c.strokes);
        but.removeLast();
        belowKey = where + HashOf(LayerStrokes::ToJson(but).toUtf8());
        below = Drawn().get(belowKey);
    }
    /* What a Restore brings back: the layer with everything painted and blurred on it and
       nothing taken away. It is the same all through the drag. */
    const bool restores = !belowKey.isEmpty() && LayerStrokes::Restores(strokes, n - 1, n);
    std::shared_ptr<const Raster> whole;
    QByteArray wholeKey;
    if (restores) {
        const LayerStrokes::List kept =
            LayerStrokes::Kept(LayerStrokes::List(strokes.begin(), strokes.end() - 1));
        wholeKey = where + "bare";
        if (!kept.empty())
            wholeKey += HashOf(LayerStrokes::ToJson(LayerStrokes::ToArray(kept)).toUtf8());
        whole = Drawn().get(wholeKey);
    }

    if (!below || (restores && !whole)) {
        bare = Drawn().get(where + "bare");
        if (!bare) {
            bare = std::make_shared<Raster>(plain());
            if (src || drawing) Drawn().put(where + "bare", bare);
        }
        const QRect box = filled(boxOf(*bare), 0, n);
        if (box.isEmpty()) return bare;
        const qint64 bytes = qint64(box.width()) * box.height() * (share(n) ? 10 : 8);
        if (belowKey.isEmpty() || bytes < DrawnCache::kMinOne ||
            bytes > DrawnCache::kMaxOne) {
            /* In one go. When it is too large to keep, nothing is copied but what a
               Restore must have: at 50 MP each copy is 400 MB. */
            Raster start;
            if (bare.use_count() == 1) start = std::move(const_cast<Raster &>(*bare));
            else start = *bare;
            auto out = std::make_shared<Raster>(Grown(std::move(start), box, share(n)));
            Raster all;
            const bool back = LayerStrokes::Restores(strokes, 0, n);
            if (back) all = *out;
            lay(*out, back ? &all : nullptr, 0, n);
            Drawn().put(key, out);
            return out;
        }
        auto before = std::make_shared<Raster>(
            Grown(*bare, filled(boxOf(*bare), 0, n - 1), share(n - 1)));
        /* Paint and Blur go on both, so with one of them it is a picture of its own. */
        const bool back = LayerStrokes::Restores(strokes, 0, n);
        whole = bare;
        if (back && LayerStrokes::Changes(strokes, 0, n - 1))
            whole = std::make_shared<Raster>(*before);
        lay(*before, back ? whole.get() : nullptr, 0, n - 1);
        below = before;
        Drawn().put(belowKey, below);
        if (restores) Drawn().put(wholeKey, whole);
    }
    const QRect box = filled(boxOf(*below), n - 1, n);
    if (box.isEmpty()) return below;
    auto out = std::make_shared<Raster>(Grown(*below, box, share(n)));
    lay(*out, restores ? whole.get() : nullptr, n - 1, n);
    Drawn().put(key, out);
    return out;
}

Raster draw(const Source *src, const PixelContent &c, const LayerStrokes::List *packed,
            int ww, int wh, int degrees, const QRect &window)
{
    return *drawShared(src, c, packed, ww, wh, degrees, window);
}

namespace {

/* fn(pixel index, raster pixel, coverage 0..1] for every pixel of the frame that the
   raster covers at all, rows in parallel. */
template <class Fn>
void EachCovered(int w, int h, const Raster &r, const float *mask, float opacity, Fn fn)
{
    if (r.isEmpty() || opacity <= 0.0f) return;
    const int x0 = qMax(0, r.x), x1 = qMin(w, r.x + r.w);
    const int y0 = qMax(0, r.y), y1 = qMin(h, r.y + r.h);
    if (x1 <= x0 || y1 <= y0) return;
    ParallelRows(y1 - y0, qint64(x1 - x0) * (y1 - y0), [&](int r0, int r1) {
        for (int y = y0 + r0; y < y0 + r1; ++y) {
            const quint16 *s = r.px.data() +
                               (size_t(y - r.y) * r.w + size_t(x0 - r.x)) * 4;
            size_t i = size_t(y) * w + x0;
            for (int x = x0; x < x1; ++x, ++i, s += 4) {
                if (s[3] == 0) continue;
                const float a = opacity * (mask ? mask[i] : 1.0f) * s[3] / kTop;
                if (a > 0.0f) fn(i, s, qMin(a, 1.0f));
            }
        }
    });
}

/* A raster pixel's own color, its coverage taken out, as scene light. */
inline void SceneColor(const std::vector<float> &dec, const quint16 *s,
                       const OutputTransform::Inverse &tone, float v[3])
{
    if (s[3] == 65535) for (int c = 0; c < 3; ++c) v[c] = dec[s[c]];
    else for (int c = 0; c < 3; ++c) v[c] = decode(qMin(1.0f, float(s[c]) / s[3]));
    tone.ToScene(v);
}

} // namespace

/* `over` laid on `under` at coverage a (0..1, both ends out), as scene light, in place.
   exempt = the share of `under` that takes no LookTable, or below 0 to leave the table
   out of it. */
static void MixEdge(float under[3], const float over[3], float a, float exempt,
                    const OutputTransform::Inverse &tone)
{
    auto mix = [&](const float from[3], float to[3]) {
        for (int c = 0; c < 3; ++c)
            to[c] = tone.Decode(tone.Encode(from[c]) * (1.0f - a) + tone.Encode(over[c]) * a);
    };
    if (exempt < 0.0f || exempt >= 1.0f) { mix(under, under); return; }

    /* What it has to look like, and the color that does so through what is left of the
       table: found by correcting a first guess by what it is off. Continuous in a, where
       solving it exactly would put a line at the layer's faintest edge. */
    float want[3] = {under[0], under[1], under[2]};
    tone.Look(want, exempt);
    mix(want, want);
    mix(under, under);
    const float left = exempt + (1.0f - exempt) * a;
    for (int pass = 0; pass < 12; ++pass) {
        float seen[3] = {under[0], under[1], under[2]};
        tone.Look(seen, left);
        float off = 0.0f, size = 1e-4f;
        for (int c = 0; c < 3; ++c) {
            off = qMax(off, std::abs(want[c] - seen[c]));
            size = qMax(size, std::abs(want[c]));
            under[c] += want[c] - seen[c];
        }
        if (off < 0.002f * size) return;
    }
}

/* ...the exempt share of pixel i for it. */
static float ExemptAt(const LookShares *look, const OutputTransform::Inverse &tone, size_t i)
{
    if (!look || !tone.hasLook()) return -1.0f;
    const int share = (look->display ? look->display[i] : 0) +
                      (look->looked ? look->looked[i] : 0);
    return qMin(share, 255) / 255.0f;
}

void blendOver(float *rgb, int w, int h, const Raster &r, const float *mask,
               float opacity, const OutputTransform::Inverse &tone, const LookShares *look)
{
    const std::vector<float> &dec = DecodeTable();
    EachCovered(w, h, r, mask, opacity, [&](size_t i, const quint16 *s, float a) {
        float v[3];
        float *d = rgb + i * 3;
        SceneColor(dec, s, tone, v);
        if (a < 1.0f) MixEdge(d, v, a, ExemptAt(look, tone, i), tone);
        else for (int c = 0; c < 3; ++c) d[c] = v[c];
    });
}

void paint(float *rgb, int w, int h, const Raster &r, const OutputTransform::Inverse &tone)
{
    constexpr float kFaint = 8.0f / 255.0f;
    const std::vector<float> &dec = DecodeTable();
    EachCovered(w, h, r, nullptr, 1.0f, [&](size_t i, const quint16 *s, float a) {
        float v[3];
        float *d = rgb + i * 3;
        SceneColor(dec, s, tone, v);
        const float k = a / kFaint;
        for (int c = 0; c < 3; ++c)
            d[c] = k >= 1.0f ? v[c]
                             : tone.Decode(tone.Encode(d[c]) * (1.0f - k) +
                                           tone.Encode(v[c]) * k);
    });
}

void blendEdited(float *rgb, const float *edited, int w, int h, const Raster &r,
                 const float *mask, float opacity, const OutputTransform::Inverse &tone,
                 const LookShares *look)
{
    EachCovered(w, h, r, mask, opacity, [&](size_t i, const quint16 *, float a) {
        float *d = rgb + i * 3;
        const float *e = edited + i * 3;
        if (a < 1.0f) MixEdge(d, e, a, ExemptAt(look, tone, i), tone);
        else for (int c = 0; c < 3; ++c) d[c] = e[c];
    });
}

void markDisplay(std::vector<uchar> &plane, int w, int h, const Raster &r,
                 const float *mask, float opacity, uchar to, uchar toPaint)
{
    if (plane.size() != size_t(w) * size_t(h)) return;
    const quint16 *painted = r.painted.empty() ? nullptr : r.painted.data();
    EachCovered(w, h, r, mask, opacity, [&](size_t i, const quint16 *s, float a) {
        const float was = plane[i];
        float toward = to;
        if (painted) {
            const float share = float(painted[(s - r.px.data()) / 4]) / s[3];
            toward += (float(toPaint) - toward) * qMin(share, 1.0f);
        }
        plane[i] = uchar(was + (toward - was) * a + 0.5f);
    });
}

std::vector<float> coverageOf(const Raster &r, int w, int h, const float *mask,
                              float opacity)
{
    std::vector<float> out(size_t(w) * size_t(h), 0.0f);
    for (int y = qMax(0, r.y); y < qMin(h, r.y + r.h); ++y) {
        for (int x = qMax(0, r.x); x < qMin(w, r.x + r.w); ++x) {
            const quint16 a = r.px[(size_t(y - r.y) * r.w + size_t(x - r.x)) * 4 + 3];
            const size_t i = size_t(y) * w + x;
            out[i] = opacity * (mask ? mask[i] : 1.0f) * a / kTop;
        }
    }
    return out;
}

QByteArray keyOf(const PixelContent &c)
{
    QByteArray k = "px:" + c.asset.toLatin1();
    for (double v : {c.cx, c.cy, c.size, c.rotation})
        k += ':' + QByteArray::number(v, 'g', 12);
    k += ':' + c.strokeAsset.toLatin1();
    if (!c.strokes.isEmpty()) k += ':' + HashOf(c.strokes.toUtf8());
    if (c.asset.isEmpty())
        k += ':' + QByteArray::number(c.w) + 'x' + QByteArray::number(c.h);
    if (!c.drawing.isEmpty()) k += ":d" + HashOf(c.drawing.toUtf8());
    if (c.fromPhoto) k += ":p";
    if (!c.bakedFrom.isEmpty()) k += c.beforeLook ? ":r" : ":b";
    return k;
}

QImage toImage(const Bitmap &b)
{
    if (!b.isValid()) return QImage();
    QImage t(b.w, b.h, QImage::Format_RGBA64_Premultiplied);
    if (t.isNull()) return QImage();
    const int nc = b.channels();
    for (int y = 0; y < b.h; ++y) {
        const quint16 *s = b.px.data() + size_t(y) * b.w * nc;
        quint16 *o = reinterpret_cast<quint16 *>(t.scanLine(y));
        for (int x = 0; x < b.w; ++x, s += nc, o += 4) {
            for (int c = 0; c < 3; ++c) o[c] = s[c];
            o[3] = nc == 4 ? s[3] : quint16(65535);
        }
    }
    t = t.convertToFormat(QImage::Format_RGBA64);
    t.setColorSpace(QColorSpace(QColorSpace::Primaries::Bt2020,
                                QColorSpace::TransferFunction::Gamma, 2.2f));
    t.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return t.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

} // namespace PixelLayer
