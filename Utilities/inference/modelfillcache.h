#ifndef MODELFILLCACHE_H
#define MODELFILLCACHE_H

#include <QHash>
#include <QString>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <list>
#include <memory>
#include <mutex>
#include <vector>

/*
    THE INPAINT (MODEL FILL) CACHE.

    WHY. The Replace heals run on the DEVELOPED frame (see lamafill.h), so every develop
    rebuild -- each proxy tick of a slider drag and every settle render -- healed every
    spot again. For an Inpaint stroke that meant a LaMa inference per render: one stroke
    on a 50 MP raw logged 4-10 s per full-size render (issue log "Inpaint timing"),
    although nothing about the stroke had changed, only the exposure under it.

    WHAT IS CACHED: the MODEL's raw output for one heal (net-res 512x512, RGB float
    0..255) together with the net-res input it was computed from and the context tile it
    covers. Everything after the model -- the Poisson level fix, the grain match, the
    feathered composite -- still runs on the CURRENT pixels each render; only the
    inference is skipped.

    RETARGETING. A cached fill was generated from the image as it was developed then.
    retarget() fits how the develop changed the tile since: a per-channel tone curve from
    the cached input to the current input over the tile's KEPT pixels (the context
    around the hole, i.e. everything the model was shown), and maps the cached fill
    through it. Exposure, white balance, tone curves, contrast, the HSL-ish per-channel
    shifts -- the bulk of develop edits -- are exactly that kind of change, and the
    Poisson step then pins the level to the current boundary anyway.

    WHEN IT REFUSES. A change a tone curve cannot express -- the content MOVED (a lens
    correction or an orientation the key does not catch), a mask scope's edge crosses the
    tile, a big local-contrast change -- leaves a residual between the mapped cached input
    and the current one. Above kMaxResidual (on a lightly blurred copy, so grain,
    sharpening and noise reduction do not count) the hit is refused, the model runs and
    its output REPLACES the entry: the next tick of the same drag is retargeted from the
    new reference. Refusing costs exactly the old speed; it never shows a wrong fill.

    IDENTITY. When the current input equals the cached one byte for byte (re-settle,
    toggling an unrelated panel, an export of what is on the loupe) the cached fill is
    used untouched, so the result equals a fresh inference.

    THE KEY (built by LamaFill::apply): the image path (with its version suffix), the
    frame size (proxy and full-res pin separately; a rotation changes it), the spot's
    geometry, the chunk for a chunked heal, and the geometry of every spot healed BEFORE
    it -- heals accumulate, so an earlier spot's change alters this one's context.
    Adding a new spot on top does not invalidate the ones below it.

    Process-lifetime, byte-budgeted LRU (kBudgetBytes), thread-safe.
*/
namespace ModelFillCache {

struct Entry {
    cv::Rect tile;          // the context tile in frame px
    cv::Mat inN;            // CV_8UC3, the net-res input the model was given
    cv::Mat model;          // CV_32FC3, the model's raw output, 0..255
    size_t bytes() const { return inN.total() * inN.elemSize()
                                  + model.total() * model.elemSize(); }
};
using EntryP = std::shared_ptr<const Entry>;

/* ~24 entries of a 512 net: a dozen Inpaint spots at both proxy and full size. */
constexpr size_t kBudgetBytes = size_t(96) << 20;

class Store
{
public:
    EntryP get(const QString &key)
    {
        std::lock_guard<std::mutex> lock(m);
        const auto it = index.constFind(key);
        if (it == index.constEnd()) return nullptr;
        lru.splice(lru.begin(), lru, *it);             // most recent first
        return lru.front().second;
    }

    void put(const QString &key, EntryP e)
    {
        if (!e) return;
        std::lock_guard<std::mutex> lock(m);
        const auto it = index.constFind(key);
        if (it != index.constEnd()) {
            bytes -= (*it)->second->bytes();
            lru.erase(*it);
            index.erase(it);
        }
        bytes += e->bytes();
        lru.emplace_front(key, std::move(e));
        index.insert(key, lru.begin());
        while (bytes > kBudgetBytes && lru.size() > 1) {
            bytes -= lru.back().second->bytes();
            index.remove(lru.back().first);
            lru.pop_back();
        }
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(m);
        lru.clear();
        index.clear();
        bytes = 0;
    }

    size_t size()
    {
        std::lock_guard<std::mutex> lock(m);
        return lru.size();
    }

private:
    using List = std::list<std::pair<QString, EntryP>>;
    std::mutex m;
    List lru;
    QHash<QString, List::iterator> index;
    size_t bytes = 0;
};

inline Store &instance()
{
    static Store s;
    return s;
}

/* Mean absolute difference (0..255 scale, worst channel) above which a retarget is
   refused, measured on a sigma kResidualBlur blur of the mapped cached input against the
   current input over the kept pixels. A tone change leaves ~0; displaced edges leave
   several levels even blurred. */
constexpr double kMaxResidual = 3.0;
constexpr double kResidualBlur = 1.5;

/*
    One channel's tone curve, ref -> cur, as a 257-entry table over 0..256 (the extra
    entry lets the lookup interpolate at 255). Knots are the (mean ref, mean cur) of each
    populated 4-level bin, made non-decreasing; outside the knots the curve continues at
    the least-squares slope (clamped), so a fill brighter or darker than any context pixel
    still moves the way the context did. False with no usable knot.
*/
inline bool fitCurve(const cv::Mat &ref, const cv::Mat &cur, const cv::Mat &keep,
                     std::vector<float> &lut)
{
    constexpr int NB = 64;
    constexpr int kMinCount = 8;
    double sx[NB] = {}, sy[NB] = {}, n[NB] = {};
    double Sx = 0, Sy = 0, Sxx = 0, Sxy = 0, N = 0;
    for (int y = 0; y < ref.rows; ++y) {
        const float *r = ref.ptr<float>(y);
        const float *c = cur.ptr<float>(y);
        const uchar *k = keep.ptr<uchar>(y);
        for (int x = 0; x < ref.cols; ++x) {
            if (!k[x]) continue;
            const int b = std::clamp(int(r[x] / 4.0f), 0, NB - 1);
            sx[b] += r[x]; sy[b] += c[x]; n[b] += 1;
            Sx += r[x]; Sy += c[x]; Sxx += double(r[x]) * r[x]; Sxy += double(r[x]) * c[x];
            N += 1;
        }
    }
    std::vector<float> kx, ky;
    for (int b = 0; b < NB; ++b) {
        if (n[b] < kMinCount) continue;
        kx.push_back(float(sx[b] / n[b]));
        ky.push_back(float(sy[b] / n[b]));
    }
    if (kx.empty()) return false;
    for (size_t i = 1; i < ky.size(); ++i) ky[i] = std::max(ky[i], ky[i - 1]);

    double slope = 1.0;
    const double varX = N > 1 ? Sxx / N - (Sx / N) * (Sx / N) : 0.0;
    if (varX > 1.0) slope = (Sxy / N - (Sx / N) * (Sy / N)) / varX;
    slope = std::clamp(slope, 0.2, 5.0);

    lut.assign(257, 0.0f);
    size_t j = 0;
    for (int v = 0; v <= 256; ++v) {
        const float fv = float(v);
        float out;
        if (fv <= kx.front()) {
            out = ky.front() + float(slope) * (fv - kx.front());
        } else if (fv >= kx.back()) {
            out = ky.back() + float(slope) * (fv - kx.back());
        } else {
            while (j + 1 < kx.size() && kx[j + 1] < fv) ++j;
            const float span = kx[j + 1] - kx[j];
            const float t = span > 1e-6f ? (fv - kx[j]) / span : 0.0f;
            out = ky[j] + t * (ky[j + 1] - ky[j]);
        }
        lut[size_t(v)] = std::clamp(out, 0.0f, 255.0f);
    }
    return true;
}

inline float lookup(const std::vector<float> &lut, float v)
{
    v = std::clamp(v, 0.0f, 255.0f);
    const int i = int(v);
    const float f = v - float(i);
    return lut[size_t(i)] * (1.0f - f) + lut[size_t(i) + 1] * f;
}

/*
    Map a cached fill to the current develop state (see the header comment). `refN` is
    the cached net-res input, `curN` the current one (both CV_8UC3), `hard` the model's
    hole (CV_32F, 1 = hole), `model` the cached output (CV_32FC3), mapped in place: hole
    pixels through the fitted curves, kept pixels set to the current input (what the
    model itself does -- the export composites its input over the kept region). Returns
    false, leaving `model` unspecified, when the change is not a tone change; `residual`
    (optional) receives the measured residual.
*/
inline bool retarget(const cv::Mat &refN, const cv::Mat &curN, const cv::Mat &hard,
                     cv::Mat &model, double *residual = nullptr)
{
    if (residual) *residual = -1.0;
    if (refN.size() != curN.size() || refN.type() != CV_8UC3 || curN.type() != CV_8UC3 ||
        model.size() != refN.size() || model.type() != CV_32FC3 ||
        hard.size() != refN.size() || hard.type() != CV_32F)
        return false;
    if (cv::norm(refN, curN, cv::NORM_INF) == 0.0) {       // unchanged: use as is
        if (residual) *residual = 0.0;
        return true;
    }

    cv::Mat keep;
    cv::compare(hard, 0.5, keep, cv::CMP_LT);              // 255 where the model kept
    if (cv::countNonZero(keep) < 64) return false;

    cv::Mat refF, curF;
    refN.convertTo(refF, CV_32FC3);
    curN.convertTo(curF, CV_32FC3);
    std::vector<cv::Mat> rc, cc, mc;
    cv::split(refF, rc);
    cv::split(curF, cc);
    cv::split(model, mc);

    double worst = 0.0;
    for (int c = 0; c < 3; ++c) {
        std::vector<float> lut;
        if (!fitCurve(rc[c], cc[c], keep, lut)) return false;

        /* The fit's residual: the cached input through the curve vs the current. */
        cv::Mat mapped(rc[c].size(), CV_32F);
        for (int y = 0; y < mapped.rows; ++y) {
            const float *r = rc[c].ptr<float>(y);
            float *o = mapped.ptr<float>(y);
            for (int x = 0; x < mapped.cols; ++x) o[x] = lookup(lut, r[x]);
        }
        cv::Mat a, b, d;
        cv::GaussianBlur(mapped, a, cv::Size(), kResidualBlur);
        cv::GaussianBlur(cc[c], b, cv::Size(), kResidualBlur);
        cv::absdiff(a, b, d);
        worst = std::max(worst, cv::mean(d, keep)[0]);
        if (worst > kMaxResidual) {
            if (residual) *residual = worst;
            return false;
        }

        for (int y = 0; y < mc[c].rows; ++y) {
            float *m = mc[c].ptr<float>(y);
            const float *cu = cc[c].ptr<float>(y);
            const uchar *k = keep.ptr<uchar>(y);
            for (int x = 0; x < mc[c].cols; ++x)
                m[x] = k[x] ? cu[x] : lookup(lut, m[x]);
        }
    }
    cv::merge(mc, model);
    if (residual) *residual = worst;
    return true;
}

} // namespace ModelFillCache

#endif // MODELFILLCACHE_H
