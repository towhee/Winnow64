#include "Develop/Layers/pixellayer.h"
#include "Develop/brushstamp.h"
#include <QElapsedTimer>
#include <atomic>
#include <QCryptographicHash>
#include <QJsonDocument>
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

/* The erase coverage cache, the most recently used last. Held by BYTES: a buffer is one
   float per layer pixel, so a full-frame layer's is 200 MB and a pasted bird's 3 MB. The
   newest two always stay -- the strokes before the last, and all of them -- which is
   what a drag of the eraser lives on. */
struct EraseCache {
    struct Entry {
        QByteArray key;
        std::shared_ptr<const std::vector<float>> buf;
    };
    QMutex mutex;
    QVector<Entry> entries;
    static constexpr qint64 kMaxBytes = 256LL * 1024 * 1024;

    std::shared_ptr<const std::vector<float>> get(const QByteArray &key)
    {
        QMutexLocker lk(&mutex);
        for (int i = 0; i < entries.size(); ++i) {
            if (entries[i].key != key) continue;
            entries.append(entries.takeAt(i));
            return entries.last().buf;
        }
        return nullptr;
    }
    void put(const QByteArray &key, std::shared_ptr<const std::vector<float>> buf)
    {
        QMutexLocker lk(&mutex);
        for (int i = 0; i < entries.size(); ++i)
            if (entries[i].key == key) { entries.removeAt(i); break; }
        entries.append({key, std::move(buf)});
        qint64 total = 0;
        for (const Entry &e : entries) total += qint64(e.buf->size()) * 4;
        while (entries.size() > 2 && total > kMaxBytes) {
            total -= qint64(entries.first().buf->size()) * 4;
            entries.removeFirst();
        }
    }
};

EraseCache &Erased()
{
    static EraseCache c;
    return c;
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

Source::Source(Bitmap full) : w(full.w), h(full.h), channels(full.channels())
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

/* ---- The eraser ---- */

QJsonArray strokesOf(const QString &strokesJson)
{
    if (strokesJson.isEmpty()) return QJsonArray();
    return QJsonDocument::fromJson(strokesJson.toUtf8()).object()
        .value("strokes").toArray();
}

QString strokesToJson(const QJsonArray &strokes)
{
    if (strokes.isEmpty()) return QString();
    return QString::fromUtf8(QJsonDocument(QJsonObject{{"strokes", strokes}})
                                 .toJson(QJsonDocument::Compact));
}

/* Only a drawing of ALL the strokes counts: a drag draws just its own over the rest. */
static std::atomic<int> &EraseMs()
{
    static std::atomic<int> ms{0};
    return ms;
}

int lastEraseMs()
{
    return EraseMs().load(std::memory_order_relaxed);
}

std::shared_ptr<const std::vector<float>>
eraseCoverage(const PixelContent &c, const EraseMap *baked, int k)
{
    const bool haveBaked = baked && baked->isValid() &&
                           baked->w == c.w && baked->h == c.h;
    const QJsonArray strokes = strokesOf(c.eraseStrokes);
    if ((!haveBaked && strokes.isEmpty()) || c.w <= 0 || c.h <= 0) return nullptr;

    const int w = LevelSize(c.w, k), h = LevelSize(c.h, k);
    const size_t n = size_t(w) * size_t(h);
    const QByteArray frame = (haveBaked ? c.eraseAsset.toLatin1() : QByteArray("-")) + '|' +
                             QByteArray::number(c.w) + 'x' + QByteArray::number(c.h) + '/' +
                             QByteArray::number(k) + '|';
    const QByteArray key = frame + HashOf(c.eraseStrokes.toUtf8());
    if (auto hit = Erased().get(key)) return hit;

    QJsonArray before = strokes;
    if (!before.isEmpty()) before.removeLast();
    const QByteArray beforeKey = frame + HashOf(strokesToJson(before).toUtf8());

    auto buf = std::make_shared<std::vector<float>>();
    std::vector<float> scratch;
    if (const auto hit = strokes.isEmpty() ? nullptr : Erased().get(beforeKey)) {
        *buf = *hit;
    }
    else {
        buf->assign(n, 0.0f);
        if (haveBaked) {
            /* The mean of each block, over the block's part inside the layer. */
            const int block = 1 << k;
            std::vector<float> &b = *buf;
            ParallelRows(h, qint64(c.w) * c.h, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    for (int x = 0; x < w; ++x) {
                        const int sx1 = qMin(c.w, (x + 1) * block);
                        const int sy1 = qMin(c.h, (y + 1) * block);
                        quint32 s = 0, cnt = 0;
                        for (int sy = y * block; sy < sy1; ++sy) {
                            const uchar *row = baked->a.data() + size_t(sy) * c.w;
                            for (int sx = x * block; sx < sx1; ++sx) { s += row[sx]; ++cnt; }
                        }
                        b[size_t(y) * w + x] = cnt ? float(s) / (255.0f * cnt) : 0.0f;
                    }
                }
            });
        }
        QElapsedTimer t;
        t.start();
        if (!before.isEmpty())
            BrushStamp::rasterize(before, buf->data(), scratch, w, h, 0);
        EraseMs().store(int(t.elapsed()), std::memory_order_relaxed);
        if (!strokes.isEmpty())
            Erased().put(beforeKey, std::make_shared<const std::vector<float>>(*buf));
    }
    if (!strokes.isEmpty()) {
        const QJsonArray last{strokes.last()};
        BrushStamp::rasterize(last, buf->data(), scratch, w, h, 0);
    }
    Erased().put(key, buf);
    return buf;
}

EraseMap bakeErase(const PixelContent &c, const EraseMap *baked)
{
    EraseMap out;
    out.w = c.w;
    out.h = c.h;
    if (c.w <= 0 || c.h <= 0) return EraseMap();
    out.a.assign(size_t(c.w) * size_t(c.h), 0);
    if (const auto cov = eraseCoverage(c, baked, 0))
        for (size_t i = 0; i < out.a.size(); ++i)
            out.a[i] = uchar(std::clamp((*cov)[i], 0.0f, 1.0f) * 255.0f + 0.5f);
    return out;
}

/* ---- Drawing ---- */

namespace {

/* A copy with an alpha to write in. */
Bitmap WithAlpha(const Bitmap &b)
{
    if (!b.opaque) return b;
    Bitmap out;
    out.w = b.w;
    out.h = b.h;
    out.px.resize(size_t(b.w) * size_t(b.h) * 4);
    ParallelRows(b.h, qint64(b.w) * b.h, [&](int r0, int r1) {
        const quint16 *s = b.px.data() + size_t(r0) * b.w * 3;
        quint16 *o = out.px.data() + size_t(r0) * b.w * 4;
        for (size_t n = size_t(r1 - r0) * b.w; n > 0; --n, s += 3, o += 4) {
            for (int c = 0; c < 3; ++c) o[c] = s[c];
            o[3] = 65535;
        }
    });
    return out;
}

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
           c.eraseAsset.isEmpty() && c.eraseStrokes.isEmpty() &&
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

Raster draw(const Source &src, const PixelContent &c, const EraseMap *baked,
            int ww, int wh, int degrees, const QRect &windowIn)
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

    /* The level with the erased part taken out. A copy, so it is only made when there is
       something erased; premultiplied, so all four channels scale together. The coverage
       is rounded to 8 bits first, as a baked one is stored: baking then moves nothing. */
    std::shared_ptr<const Bitmap> from = level;
    if (const auto cov = eraseCoverage(c, baked, k)) {
        auto erased = std::make_shared<Bitmap>(WithAlpha(*level));
        if (cov->size() * 4 == erased->px.size()) {
            Bitmap &e = *erased;
            const std::vector<float> &m = *cov;
            ParallelRows(e.h, qint64(e.w) * e.h, [&e, &m](int r0, int r1) {
                for (size_t i = size_t(r0) * e.w; i < size_t(r1) * e.w; ++i) {
                    const quint32 a = quint32(std::clamp(m[i], 0.0f, 1.0f) * 255.0f + 0.5f);
                    if (a == 0) continue;
                    for (int ch = 0; ch < 4; ++ch) {
                        quint16 &p = e.px[i * 4 + size_t(ch)];
                        p = quint16((quint32(p) * (255u - a) + 127u) / 255u);
                    }
                }
            });
            from = erased;
        }
    }

    const Bitmap &b = *from;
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
                 const float *mask, float opacity, uchar to)
{
    if (plane.size() != size_t(w) * size_t(h)) return;
    EachCovered(w, h, r, mask, opacity, [&](size_t i, const quint16 *, float a) {
        const float was = plane[i];
        plane[i] = uchar(was + (float(to) - was) * a + 0.5f);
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
    k += ':' + c.eraseAsset.toLatin1();
    if (!c.eraseStrokes.isEmpty()) k += ':' + HashOf(c.eraseStrokes.toUtf8());
    if (c.fromPhoto) k += ":p";
    if (!c.bakedFrom.isEmpty()) k += c.beforeLook ? ":r" : ":b";
    return k;
}

} // namespace PixelLayer
