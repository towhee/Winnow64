/*
    The HDR merge arithmetic. Ported from greycard's greycard-core/src/merge/mod.rs
    (jessolmstead/greycard, GPL-3.0-or-later); see hdrmerge.h and THIRD_PARTY_NOTICES.md.
*/
#include "ImageMerge/hdrmerge.h"

#include <opencv2/core.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <mutex>
#include <numeric>

namespace HdrMerge {

namespace {

/* Every this many pixels is read for the exposure's median: a 45 MP frame gives
   millions either way. */
constexpr std::size_t kStride = 7;
/* The reduction the structure is read at, so the noise averages out. */
constexpr int kStructureStep = 8;
/* Pair noise: every this many pixels, half-stop bins from 2^-14 to 1 of the reference's
   clip, fewer differences than kPairMin in a bin say nothing. */
constexpr std::size_t kPairStride = 3;
constexpr int kPairBins = 28;
constexpr std::size_t kPairMin = 200;
/* The median of a chi-square of one degree: a Gaussian's squared median over its
   variance. */
constexpr double kChi2Median = 0.454936;

/* Rows of h in parallel, each call a [start, end) band. */
template <typename F>
void rows(int h, F &&f)
{
    cv::parallel_for_(cv::Range(0, h), [&](const cv::Range &r) { f(r.start, r.end); });
}

} // namespace

double exifExposure(double exposureTime, double iso, double fNumber)
{
    if (!(std::isfinite(exposureTime) && exposureTime > 0.0)) return 0.0;
    const double i = (std::isfinite(iso) && iso > 0.0) ? std::max(1.0, iso) : 100.0;
    const double n = (std::isfinite(fNumber) && fNumber > 0.0) ? fNumber : 1.0;
    return exposureTime * i / (n * n);
}

int middle(const std::vector<double> &exposures)
{
    if (exposures.empty()) return 0;
    std::vector<int> order(exposures.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const double ea = exposures[a] > 0 ? exposures[a] : 0.0;
        const double eb = exposures[b] > 0 ? exposures[b] : 0.0;
        if (ea != eb) return ea < eb;
        return a < b;
    });
    return order[(order.size() - 1) / 2];
}

std::vector<uint8_t> grow(const std::vector<uint8_t> &mask, int w, int h, int r)
{
    if (r <= 0 || w <= 0 || h <= 0) return mask;
    std::vector<uint8_t> across(mask.size(), 0);
    /* The nearest set pixel to the left, then to the right. */
    rows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const uint8_t *src = mask.data() + std::size_t(y) * w;
            uint8_t *out = across.data() + std::size_t(y) * w;
            int last = -1;
            for (int x = 0; x < w; ++x) {
                if (src[x]) last = x;
                out[x] = (last >= 0 && x - last <= r) ? 1 : 0;
            }
            int next = -1;
            for (int x = w - 1; x >= 0; --x) {
                if (src[x]) next = x;
                if (next >= 0 && next - x <= r) out[x] = 1;
            }
        }
    });
    std::vector<uint8_t> out(mask.size(), 0);
    rows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            uint8_t *o = out.data() + std::size_t(y) * w;
            const int a = std::max(0, y - r), b = std::min(h - 1, y + r);
            for (int yy = a; yy <= b; ++yy) {
                const uint8_t *s = across.data() + std::size_t(yy) * w;
                for (int x = 0; x < w; ++x) o[x] |= s[x];
            }
        }
    });
    return out;
}

std::vector<uint8_t> clipMask(const float *rgb, int w, int h, const float clip[3],
                              int extraGrow)
{
    const std::size_t n = std::size_t(w) * std::size_t(h);
    std::vector<uint8_t> hit(n, 0);
    float at[3];
    for (int c = 0; c < 3; ++c) at[c] = kClip * (clip[c] > 0.0f ? clip[c] : 1.0f);
    rows(h, [&](int y0, int y1) {
        for (std::size_t i = std::size_t(y0) * w; i < std::size_t(y1) * w; ++i) {
            const float *p = rgb + i * 3;
            bool clipped = false;
            for (int c = 0; c < 3; ++c)
                if (!std::isfinite(p[c]) || p[c] >= at[c]) clipped = true;
            hit[i] = clipped ? 1 : 0;
        }
    });
    return grow(hit, w, h, kGrow + std::max(0, extraGrow));
}

Measured refineExposure(const float *reference, const uint8_t *referenceMask,
                        const float *frame, const uint8_t *frameMask, std::size_t n)
{
    std::vector<float> ratios;
    ratios.reserve(n / kStride + 1);
    for (std::size_t i = 0; i < n; i += kStride) {
        if (referenceMask[i] || frameMask[i]) continue;
        const float a = luma(reference + i * 3);
        const float b = luma(frame + i * 3);
        if (a > kLow && b > kLow && a < kKnee && b < kKnee) ratios.push_back(b / a);
    }
    Measured m;
    if (ratios.size() < kMinSamples) return m;
    const std::size_t mid = ratios.size() / 2;
    std::nth_element(ratios.begin(), ratios.begin() + std::ptrdiff_t(mid), ratios.end());
    m.valid = true;
    m.ratio = double(ratios[mid]);
    m.samples = ratios.size();
    return m;
}

void fitPlanes(const float *reference, const float *frame, std::size_t n, double e,
               std::vector<float> &a, std::vector<float> &b)
{
    const float ef = float(e);
    const float lo = kLow * std::max(1.0f / ef, 1.0f);
    const float hi = kKnee * std::min(1.0f / ef, 1.0f);
    auto held = [lo, hi](float v) { return std::isfinite(v) ? std::clamp(v, lo, hi) : hi; };
    a.resize(n);
    b.resize(n);
    cv::parallel_for_(cv::Range(0, int((n + 65535) / 65536)), [&](const cv::Range &r) {
        const std::size_t i0 = std::size_t(r.start) * 65536;
        const std::size_t i1 = std::min(n, std::size_t(r.end) * 65536);
        for (std::size_t i = i0; i < i1; ++i) {
            a[i] = held(luma(reference + i * 3));
            b[i] = held(luma(frame + i * 3) / ef);
        }
    });
}

double condition(const std::vector<float> &plane, int width, int height)
{
    const int s = kStructureStep;
    const int w = width / s, h = height / s;
    if (w < 3 || h < 3) return 0.0;
    std::vector<double> lowRes(std::size_t(w) * h);
    rows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < w; ++x) {
                double sum = 0.0;
                for (int yy = y * s; yy < (y + 1) * s; ++yy) {
                    const float *row = plane.data() + std::size_t(yy) * width + x * s;
                    for (int k = 0; k < s; ++k) sum += row[k];
                }
                lowRes[std::size_t(y) * w + x] = std::log2(std::max(sum / (s * s), 1e-6));
            }
    });
    double xx = 0, yy = 0, xy = 0;
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            const double gx = (lowRes[std::size_t(y) * w + x + 1] -
                               lowRes[std::size_t(y) * w + x - 1]) / 2.0;
            const double gy = (lowRes[std::size_t(y + 1) * w + x] -
                               lowRes[std::size_t(y - 1) * w + x]) / 2.0;
            xx += gx * gx;
            yy += gy * gy;
            xy += gx * gy;
        }
    const double t = xx + yy, d = xx * yy - xy * xy;
    if (t <= 0.0) return 0.0;
    const double root = std::sqrt(std::max(0.0, t * t / 4.0 - d));
    const double big = t / 2.0 + root, sm = t / 2.0 - root;
    return std::max(0.0, sm / big);
}

double residual(const std::vector<float> &a, const std::vector<float> &b)
{
    const std::size_t n = std::min(a.size(), b.size());
    constexpr std::size_t kChunk = 65536;
    const int chunks = int((n + kChunk - 1) / kChunk);
    std::vector<double> sums(std::size_t(chunks) * 2, 0.0);
    std::vector<std::size_t> counts(std::size_t(chunks), 0);
    cv::parallel_for_(cv::Range(0, chunks), [&](const cv::Range &r) {
        for (int c = r.start; c < r.end; ++c) {
            double s = 0, sq = 0;
            std::size_t k = 0;
            const std::size_t i1 = std::min(n, std::size_t(c + 1) * kChunk);
            for (std::size_t i = std::size_t(c) * kChunk; i < i1; ++i) {
                const float x = a[i], y = b[i];
                if (!(std::isfinite(x) && std::isfinite(y) && x > 0.0f && y > 0.0f)) continue;
                const double d = double(std::log2(x) - std::log2(y));
                s += d;
                sq += d * d;
                ++k;
            }
            sums[std::size_t(c) * 2] = s;
            sums[std::size_t(c) * 2 + 1] = sq;
            counts[std::size_t(c)] = k;
        }
    });
    double s = 0, sq = 0;
    std::size_t k = 0;
    for (int c = 0; c < chunks; ++c) {
        s += sums[std::size_t(c) * 2];
        sq += sums[std::size_t(c) * 2 + 1];
        k += counts[std::size_t(c)];
    }
    if (k == 0) return std::numeric_limits<double>::infinity();
    const double mean = s / double(k);
    return std::sqrt(std::max(0.0, sq / double(k) - mean * mean));
}

float Noise::variance(float level) const
{
    const float r = std::isnan(read) ? kReadFloor : std::max(read, kReadFloor);
    return std::max(shot * std::max(level, 0.0f) + r, kReadFloor);
}

void PairNoise::add(const float *reference, const uint8_t *referenceMask,
                    const float *frame, const uint8_t *frameMask, std::size_t n,
                    double e, double r)
{
    std::vector<std::vector<float>> bins(kPairBins);
    const float e32 = float(e);
    for (std::size_t i = 0; i < n; i += kPairStride) {
        if (referenceMask[i] || frameMask[i]) continue;
        const float g = reference[i * 3 + 1];
        const float k = frame[i * 3 + 1] / e32;
        if (!(std::isfinite(g) && std::isfinite(k))) continue;
        const float level = e > 1.0 ? k : g;
        if (level <= 0.0f) continue;
        const float at = std::floor((std::log2(level) + 14.0f) * 2.0f);
        if (!(at >= 0.0f && at < float(kPairBins))) continue;
        const float d = k - g;
        bins[std::size_t(at)].push_back(d * d);
    }
    for (int bi = 0; bi < kPairBins; ++bi) {
        std::vector<float> &d2 = bins[std::size_t(bi)];
        if (d2.size() < kPairMin) continue;
        const std::size_t mid = d2.size() / 2;
        std::nth_element(d2.begin(), d2.begin() + std::ptrdiff_t(mid), d2.end());
        const double var = double(d2[mid]) / kChi2Median;
        const double level = std::exp2((bi + 0.5) / 2.0 - 14.0);
        if (var > 0.0)
            points.push_back({level * (r / e + 1.0), r * r / (e * e) + 1.0, var});
    }
}

bool PairNoise::fit(Noise &out) const
{
    if (points.size() < 3) return false;
    double a11 = 0, a12 = 0, a22 = 0, b1 = 0, b2 = 0;
    for (const Point &p : points) {
        const double r1 = p.u / p.var, r2 = p.v / p.var;
        a11 += r1 * r1;
        a12 += r1 * r2;
        a22 += r2 * r2;
        b1 += r1;
        b2 += r2;
    }
    const double det = a11 * a22 - a12 * a12;
    double shot, read;
    if (std::abs(det) > std::numeric_limits<double>::min()) {
        shot = (b1 * a22 - b2 * a12) / det;
        read = (a11 * b2 - a12 * b1) / det;
    }
    else {
        shot = b1 / a11;
        read = 0.0;
    }
    if (read < 0.0) {
        /* No read noise to see: the line through the origin. */
        read = 0.0;
        shot = b1 / a11;
    }
    if (!(std::isfinite(shot) && shot > 0.0)) return false;
    out.shot = float(shot);
    out.read = std::max(float(read), Noise::kReadFloor);
    return true;
}

Accumulator::Accumulator(int w_, int h_)
    : w(w_), h(h_),
      sum(std::size_t(w_) * std::size_t(h_) * 3, 0.0f),
      weight(std::size_t(w_) * std::size_t(h_), 0.0f)
{
}

void Accumulator::add(const Frame &frame)
{
    const double e = frame.exposure;
    const Noise noise = frame.noise;
    const float inv = float(1.0 / e);
    const double e2 = e * e;
    rows(h, [&](int y0, int y1) {
        for (std::size_t i = std::size_t(y0) * w; i < std::size_t(y1) * w; ++i) {
            if (frame.mask[i] || weight[i] < 0.0f) continue;
            const float *p = frame.rgb + i * 3;
            if (!(std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])))
                continue;
            const float wt = float(e2 / double(noise.variance(luma(p))));
            float *s = sum.data() + i * 3;
            for (int c = 0; c < 3; ++c) s[c] += wt * (p[c] * inv);
            weight[i] += wt;
        }
    });
    added.push_back({e, noise});
}

std::size_t Accumulator::fillClipped(const Frame &darkest)
{
    const float inv = float(1.0 / darkest.exposure);
    std::vector<std::size_t> setBy(std::size_t(h), 0);
    rows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::size_t set = 0;
            for (std::size_t i = std::size_t(y) * w; i < std::size_t(y + 1) * w; ++i) {
                if (weight[i] != 0.0f) continue;
                for (int c = 0; c < 3; ++c) {
                    const float v = darkest.rgb[i * 3 + c];
                    sum[i * 3 + c] = std::isfinite(v) ? std::max(v, 0.0f) * inv : 0.0f;
                }
                weight[i] = -1.0f;
                ++set;
            }
            setBy[std::size_t(y)] = set;
        }
    });
    return std::accumulate(setBy.begin(), setBy.end(), std::size_t(0));
}

std::vector<float> Accumulator::finish()
{
    rows(h, [&](int y0, int y1) {
        for (std::size_t i = std::size_t(y0) * w; i < std::size_t(y1) * w; ++i) {
            const float wt = weight[i];
            float *p = sum.data() + i * 3;
            if (wt > 0.0f) for (int c = 0; c < 3; ++c) p[c] /= wt;
            else if (wt == 0.0f) p[0] = p[1] = p[2] = 0.0f;
        }
    });
    std::vector<float>().swap(weight);
    return std::move(sum);
}

float brightest(const std::vector<float> &rgb)
{
    std::mutex m;
    float top = 1.0f;
    const int chunks = int((rgb.size() + 65535) / 65536);
    cv::parallel_for_(cv::Range(0, chunks), [&](const cv::Range &r) {
        float t = 1.0f;
        const std::size_t i1 = std::min(rgb.size(), std::size_t(r.end) * 65536);
        for (std::size_t i = std::size_t(r.start) * 65536; i < i1; ++i)
            if (std::isfinite(rgb[i])) t = std::max(t, rgb[i]);
        std::lock_guard<std::mutex> lock(m);
        top = std::max(top, t);
    });
    return top;
}

std::size_t holdTo(std::vector<float> &rgb, float bound)
{
    std::atomic<std::size_t> held{0};
    const int chunks = int((rgb.size() + 65535) / 65536);
    cv::parallel_for_(cv::Range(0, chunks), [&](const cv::Range &r) {
        std::size_t k = 0;
        const std::size_t i1 = std::min(rgb.size(), std::size_t(r.end) * 65536);
        for (std::size_t i = std::size_t(r.start) * 65536; i < i1; ++i)
            if (rgb[i] > bound) { rgb[i] = bound; ++k; }
        held += k;
    });
    return held.load();
}

float headroom(const std::vector<float> &rgb, const float gains[3])
{
    std::mutex m;
    float top = 1.0f;
    const std::size_t n = rgb.size() / 3;
    const int chunks = int((n + 65535) / 65536);
    cv::parallel_for_(cv::Range(0, chunks), [&](const cv::Range &r) {
        float t = 1.0f;
        const std::size_t i1 = std::min(n, std::size_t(r.end) * 65536);
        for (std::size_t i = std::size_t(r.start) * 65536; i < i1; ++i)
            for (int c = 0; c < 3; ++c) {
                const float v = rgb[i * 3 + c];
                if (std::isfinite(v)) t = std::max(t, v * gains[c]);
            }
        std::lock_guard<std::mutex> lock(m);
        top = std::max(top, t);
    });
    return std::max(top, 1.0f);
}

double varianceAt(const std::vector<std::pair<double, Noise>> &frames, double level)
{
    level = std::max(level, 0.0);
    double inverse = 0.0;
    for (const auto &[e, n] : frames)
        if (level * e < double(kClip))
            inverse += e * e / double(n.variance(float(level * e)));
    if (inverse > 0.0) return 1.0 / inverse;
    const auto darkest = std::min_element(frames.begin(), frames.end(),
                                          [](const auto &a, const auto &b) {
                                              return a.first < b.first;
                                          });
    if (darkest == frames.end()) return 0.0;
    const double e = darkest->first;
    return double(darkest->second.variance(float(level * e))) / (e * e);
}

std::array<double, 2> noiseProfile(const std::vector<std::pair<double, Noise>> &frames,
                                   float headroomIn)
{
    const double hr = double(std::max(headroomIn, 1.0f));
    const double top = std::log2(std::min(double(kClip) / hr, 1.0));
    std::vector<std::pair<double, double>> points;
    for (int i = 0;; ++i) {
        const double stops = -14.0 + i / 4.0;
        if (stops > top) break;
        const double y = std::exp2(stops);
        const double v = varianceAt(frames, y * hr) / (hr * hr);
        if (std::isfinite(v) && v > 0.0) points.push_back({y, v});
    }
    if (points.empty()) return {0.0, 0.0};
    const double v0 = points.front().second;

    /* The worst ratio of a line to the curve, in stops of variance. */
    auto worst = [&points](double s, double o) {
        double wv = 0.0;
        for (const auto &[y, v] : points) wv = std::max(wv, std::abs(std::log2((s * y + o) / v)));
        return wv;
    };
    /* A search on a log grid: the slope between the least and the most the curve's
       levels ask, the offset from none to the darkest level's whole variance. */
    double lo = std::numeric_limits<double>::max(), hi = 0.0;
    for (const auto &[y, v] : points) {
        lo = std::min(lo, v / y);
        hi = std::max(hi, v / y);
    }
    auto grid = [](double from, double to, int n) {
        std::vector<double> g;
        for (int i = 0; i <= n; ++i) g.push_back(from * std::pow(to / from, double(i) / n));
        return g;
    };
    std::vector<double> offsets = grid(v0 * 1e-3, v0 * 2.0, 160);
    offsets.push_back(0.0);
    const std::vector<double> slopes =
        grid(std::max(lo, std::numeric_limits<double>::min()), std::max(hi, lo * 1.0001), 160);
    double best = std::numeric_limits<double>::max();
    std::array<double, 2> out{0.0, 0.0};
    for (double s : slopes)
        for (double o : offsets) {
            const double wv = worst(s, o);
            if (wv < best) { best = wv; out = {s, o}; }
        }
    return out;
}

} // namespace HdrMerge
