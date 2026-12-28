#include "Develop/Layers/layerfringe.h"
#include "Develop/lenscorrect.h"
#include <QMutexLocker>
#include <QVector>
#include <atomic>

/* See layerfringe.h. */

namespace {

/* Fainter than this a pixel's color is too coarse to judge, and too faint to see. */
constexpr quint16 kFaintest = 16 * 257;

struct Remembered {
    quint64 serial = 0;
    float purple = 0.0f, green = 0.0f;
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
    Memory &m = Memo();
    QMutexLocker lk(&m.mutex);
    for (int i = 0; i < m.items.size(); ++i) {
        const Remembered &r = m.items.at(i);
        if (r.serial != source->serial() || r.purple != purple || r.green != green)
            continue;
        m.items.append(m.items.takeAt(i));
        m.trim();                       // its levels are made after it is put here
        return m.items.last().out;
    }
    /* Nothing is worked out yet: each level is, when a render first asks for it. */
    auto out = std::make_shared<const PixelLayer::Source>(
        source, [purple, green](const PixelLayer::Bitmap &b, double scale) {
            return Defringed(b, purple, green, float(scale));
        });
    m.items.append({source->serial(), purple, green, out});
    m.trim();
    return out;
}

void LayerFringe::ClearCache()
{
    QMutexLocker lk(&Memo().mutex);
    Memo().items.clear();
}
