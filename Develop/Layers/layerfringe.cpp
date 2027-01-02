#include "Develop/Layers/layerfringe.h"
#include "Develop/Layers/layeredge.h"
#include "Develop/Layers/layerstrokes.h"
#include "Develop/lenscorrect.h"
#include <QMutexLocker>
#include <QVector>
#include <algorithm>
#include <atomic>
#include <cmath>

/* See layerfringe.h. */

namespace {

/* Fainter than this a pixel's color is too coarse to judge, and too faint to see. */
constexpr quint16 kFaintest = 16 * 257;

enum class What { Fringe, Edge, EdgeMix };

struct Remembered {
    quint64 serial = 0;
    What what = What::Fringe;
    float first = 0.0f, second = 0.0f;              // its settings
    QString strokes;
    std::shared_ptr<const PixelLayer::Source> out;
};

struct Memory {
    QMutex mutex;
    QVector<Remembered> items;                      // most recent last
    static constexpr int kMaxItems = 6;
    static constexpr qint64 kMaxBytes = 512LL * 1024 * 1024;

    void trim()                                     // mutex held
    {
        qint64 total = 0;
        for (const Remembered &r : items) total += r.out->madeBytes();
        while (items.size() > 1 && (items.size() > kMaxItems || total > kMaxBytes)) {
            total -= items.first().out->madeBytes();
            items.removeFirst();
        }
    }
};

Memory &Memo()
{
    static Memory m;
    return m;
}

/* The source put through a correction, or what was made of it before. */
std::shared_ptr<const PixelLayer::Source>
Made(const std::shared_ptr<const PixelLayer::Source> &source, What what, float first,
     float second, const QString &strokes, PixelLayer::Source::LevelFilter filter)
{
    Memory &m = Memo();
    QMutexLocker lk(&m.mutex);
    for (int i = 0; i < m.items.size(); ++i) {
        const Remembered &r = m.items.at(i);
        if (r.serial != source->serial() || r.what != what || r.first != first ||
            r.second != second || r.strokes != strokes)
            continue;
        m.items.append(m.items.takeAt(i));
        m.trim();                       // its levels are made after it is put here
        return m.items.last().out;
    }
    /* Nothing is worked out yet: each level is, when a render first asks for it. */
    auto out = std::make_shared<const PixelLayer::Source>(source, std::move(filter));
    m.items.append({source->serial(), what, first, second, strokes, out});
    m.trim();
    return out;
}

/* From one picture to another of the same size, by an amount for each pixel. */
PixelLayer::Bitmap Mixed(const PixelLayer::Bitmap &from, const PixelLayer::Bitmap &to,
                         const std::vector<quint16> &amounts)
{
    PixelLayer::Bitmap out = from;
    if (to.px.size() != from.px.size()) return out;
    const int nc = from.channels();
    if (amounts.size() * size_t(nc) != from.px.size()) return out;
    LensCorrect::forRows(from.h, [&](int y) {
        for (size_t i = size_t(y) * from.w, end = i + size_t(from.w); i < end; ++i) {
            if (!amounts[i]) continue;
            const float k = amounts[i] / 65535.0f;
            quint16 *p = &out.px[i * nc];
            const quint16 *t = &to.px[i * nc];
            for (int c = 0; c < nc; ++c)
                p[c] = quint16(p[c] + (float(t[c]) - p[c]) * k + 0.5f);
        }
    });
    return out;
}

} // namespace

PixelLayer::Bitmap LayerFringe::Defringed(const PixelLayer::Bitmap &b, float purple,
                                          float green, float scale)
{
    if (!b.isValid() || (purple <= 0.0f && green <= 0.0f)) return b;
    const int w = b.w, h = b.h, nc = b.channels();
    cv::Mat rgb(h, w, CV_32FC3);
    cv::Mat hidden;                                 // 0 where the layer shows
    if (!b.opaque) hidden.create(h, w, CV_8U);
    std::atomic<bool> anyShown{b.opaque}, anyHidden{false};
    LensCorrect::forRows(h, [&](int y) {
        const quint16 *s = b.px.data() + size_t(y) * size_t(w) * size_t(nc);
        cv::Vec3f *d = rgb.ptr<cv::Vec3f>(y);
        uchar *hid = b.opaque ? nullptr : hidden.ptr<uchar>(y);
        bool shown = false, faint = false;
        for (int x = 0; x < w; ++x, s += nc) {
            const quint16 a = b.opaque ? quint16(65535) : s[3];
            const bool off = a < kFaintest;
            if (hid) hid[x] = off ? 255 : 0;
            (off ? faint : shown) = true;
            if (off) { d[x] = cv::Vec3f(0, 0, 0); continue; }
            for (int c = 0; c < 3; ++c) d[x][c] = std::min(1.0f, float(s[c]) / float(a));
        }
        if (shown) anyShown = true;
        if (faint) anyHidden = true;
    });
    if (!anyShown) return b;

    if (anyHidden) {
        /* Each hidden pixel: the color of the nearest that shows. */
        cv::Mat dist, label;
        cv::distanceTransform(hidden, dist, label, cv::DIST_L2, cv::DIST_MASK_5,
                              cv::DIST_LABEL_PIXEL);
        double top = 0;
        cv::minMaxLoc(label, nullptr, &top);
        std::vector<cv::Vec3f> color(size_t(top) + 1, cv::Vec3f(0, 0, 0));
        for (int y = 0; y < h; ++y) {
            const uchar *hid = hidden.ptr<uchar>(y);
            const int *l = label.ptr<int>(y);
            const cv::Vec3f *p = rgb.ptr<cv::Vec3f>(y);
            for (int x = 0; x < w; ++x) if (!hid[x]) color[size_t(l[x])] = p[x];
        }
        LensCorrect::forRows(h, [&](int y) {
            const uchar *hid = hidden.ptr<uchar>(y);
            const int *l = label.ptr<int>(y);
            cv::Vec3f *p = rgb.ptr<cv::Vec3f>(y);
            for (int x = 0; x < w; ++x) if (hid[x]) p[x] = color[size_t(l[x])];
        });
    }

    cv::Mat applied;
    LensCorrect::defringe(rgb, purple, green, scale, &applied);
    PixelLayer::Bitmap out = b;
    if (applied.empty()) return out;
    LensCorrect::forRows(h, [&](int y) {
        const float *k = applied.ptr<float>(y);
        const cv::Vec3f *p = rgb.ptr<cv::Vec3f>(y);
        quint16 *o = out.px.data() + size_t(y) * size_t(w) * size_t(nc);
        for (int x = 0; x < w; ++x, o += nc) {
            const quint16 a = b.opaque ? quint16(65535) : o[3];
            if (k[x] <= 0.0f || a < kFaintest) continue;    // untouched, to the bit
            for (int c = 0; c < 3; ++c)
                o[c] = quint16(std::clamp(p[x][c], 0.0f, 1.0f) * float(a) + 0.5f);
        }
    });
    return out;
}

std::shared_ptr<const PixelLayer::Source>
LayerFringe::Corrected(const std::shared_ptr<const PixelLayer::Source> &source,
                       float purple, float green)
{
    if (!source || (purple <= 0.0f && green <= 0.0f)) return source;
    return Made(source, What::Fringe, purple, green, QString(),
                [purple, green](const PixelLayer::Bitmap &b, double scale) {
                    return Defringed(b, purple, green, float(scale));
                });
}

std::shared_ptr<const PixelLayer::Source>
LayerFringe::EdgeCleaned(const std::shared_ptr<const PixelLayer::Source> &source,
                         const PixelContent &c)
{
    if (!source || !c.cleansEdge()) return source;
    /* A hard edge has to be cleaned in the full picture, whatever size is asked for:
       halving mixes the clear pixels in, and a copy no longer shows that it is hard. */
    struct Hard {
        QMutex mutex;
        bool known = false;
        std::shared_ptr<const PixelLayer::Source> cleaned;      // null = a soft edge
    };
    const auto hard = std::make_shared<Hard>();
    const std::weak_ptr<const PixelLayer::Source> from = source;
    const auto clean = Made(source, What::Edge, 1.0f, 0.0f, QString(),
                            [hard, from](const PixelLayer::Bitmap &b, double scale) {
        {
            QMutexLocker lk(&hard->mutex);
            const auto whole = hard->known ? nullptr : from.lock();
            if (whole) {
                const auto full = whole->level(0);
                if (LayerEdge::HardEdged(*full))
                    hard->cleaned = std::make_shared<const PixelLayer::Source>(
                        LayerEdge::Cleaned(*full, 1.0f, 1.0f));
                hard->known = true;
            }
            if (hard->cleaned)
                return *hard->cleaned->level(qRound(std::log2(1.0 / scale)));
        }
        return LayerEdge::Cleaned(b, 1.0f, float(scale));
    });
    if (c.edgeClean >= 1.0f && c.edgeStrokes.isEmpty()) return clean;
    const QSizeF full(source->width(), source->height());
    const float whole = c.edgeClean;
    const QString json = c.edgeStrokes;
    return Made(source, What::EdgeMix, whole, 0.0f, json,
                [clean, full, whole, json](const PixelLayer::Bitmap &b, double scale) {
                    const auto to = clean->level(qRound(std::log2(1.0 / scale)));
                    LayerStrokes::Place at;
                    at.toRaster = QTransform::fromScale(full.width() * scale,
                                                        full.height() * scale);
                    at.longEdge = std::max(full.width(), full.height()) * scale;
                    return Mixed(b, *to, LayerStrokes::AmountsOf(
                                     LayerStrokes::FromJson(json), whole, b.w, b.h, at));
                });
}

void LayerFringe::ClearCache()
{
    QMutexLocker lk(&Memo().mutex);
    Memo().items.clear();
}
