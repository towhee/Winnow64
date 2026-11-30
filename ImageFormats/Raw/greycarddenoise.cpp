#include "ImageFormats/Raw/greycarddenoise.h"
#include "Utilities/inference/inferencesession.h"
#include "Utilities/modelstore.h"
#include "Main/global.h"

#include <QDir>
#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <opencv2/core.hpp>
#include <algorithm>
#include <cmath>
#include <memory>

/*
    See greycarddenoise.h. Names follow greycard's where a reader may want to set the two
    side by side: block_rows -> EstimateWith, fit_bins -> (its tail), line_by -> LineBy,
    mosaic_line -> MosaicLine, run_bayer -> RunTiles, run_xtrans -> RunTilesXTrans,
    implausible_by -> ImplausibleBy, of_color -> OfColor, planar_weights ->
    PlanarWeights, XMirror -> XMirror.
*/

namespace GreycardDenoise {

namespace {

/* ---- the noise estimate (noise.rs) ---------------------------------------------- */

constexpr int    kBlock = 16;
constexpr int    kBins = 32;
constexpr size_t kMinBlocksPerBin = 8;      // a bin's quietest quarter needs this many
constexpr int    kMinSamples = 32;          // same-color photosites a block needs
constexpr float  kClip = 0.98f;             // a block with a photosite here is left out
constexpr float  kResidualGain = 1.25f;     // the four-neighbor residual's 1 + 4/16
constexpr double kTextureBin = 3.0;         // a bin past this times the line is texture
constexpr double kStartFloor = 16.0;
constexpr double kQuietFloor = 16.0;
constexpr double kTiny = 1e-30;

struct BlockStat { float mean, var; int n; };
using Bins = std::vector<BlockStat>[3][kBins];

struct Point { double x, y, w; };           // (level, variance, weight)
bool samePoints(const std::vector<Point> &p, const std::vector<Point> &q)
{
    if (p.size() != q.size()) return false;
    for (size_t i = 0; i < p.size(); ++i)
        if (p[i].x != q[i].x || p[i].y != q[i].y || p[i].w != q[i].w) return false;
    return true;
}

/* Least squares of variance on level, held to a slope and a foot of 0 or more. */
void WeightedLine(const std::vector<Point> &pts, double &a, double &b)
{
    double sw = 0, swx = 0, swy = 0, swxx = 0, swxy = 0;
    for (const Point &p : pts) {
        sw += p.w;
        swx += p.w * p.x;
        swy += p.w * p.y;
        swxx += p.w * p.x * p.x;
        swxy += p.w * p.x * p.y;
    }
    if (sw <= 0.0) { a = 0.0; b = 0.0; return; }
    const double det = sw * swxx - swx * swx;
    if (pts.size() >= 2 && std::fabs(det) > 1e-18) {
        a = (sw * swxy - swx * swy) / det;
        b = (swxx * swy - swx * swxy) / det;
    }
    else { a = 0.0; b = swy / sw; }
    if (a < 0.0) { a = 0.0; b = swy / sw; }
    if (b < 0.0) { b = 0.0; a = swxx > 0.0 ? swxy / swxx : 0.0; }
}

/* Weights scaled to a mean of 1, which moves no line. */
std::vector<Point> Weigh(std::vector<Point> p)
{
    double mean = 0.0;
    for (const Point &q : p) mean += q.w;
    mean /= double(std::max<size_t>(p.size(), 1));
    if (mean > 0.0)
        for (Point &q : p) q.w /= mean;
    return p;
}

/* greycard's line_by: weighted by blocks over the variance to power, refitted without
   the bins of texture (past kTextureBin times the line) and of crushed shadows. */
void LineBy(const std::vector<Point> &pts, int power, double &a, double &b)
{
    std::vector<double> ys;
    for (const Point &p : pts) ys.push_back(p.y);
    std::sort(ys.begin(), ys.end());
    const double low = std::max(ys[ys.size() / 2] / kStartFloor, kTiny);
    std::vector<Point> first;
    for (const Point &p : pts)
        first.push_back({p.x, p.y, p.w / std::pow(std::max(p.y, low), power)});
    WeightedLine(Weigh(first), a, b);
    std::vector<bool> was;
    for (int round = 0; round < 4; ++round) {
        auto at = [&](double x) { return std::max(a * x + b, kTiny); };
        std::vector<bool> keep;
        bool any = false;
        for (const Point &p : pts) {
            const bool k = p.y <= kTextureBin * at(p.x) && p.y * kQuietFloor >= at(p.x);
            keep.push_back(k);
            any = any || k;
        }
        if (keep == was || !any) break;
        std::vector<Point> kept;
        for (size_t i = 0; i < pts.size(); ++i)
            if (keep[i])
                kept.push_back({pts[i].x, pts[i].y, pts[i].w / std::pow(at(pts[i].x), power)});
        WeightedLine(Weigh(kept), a, b);
        was = keep;
    }
}

/* greycard's mosaic_line: line_by at the first power, then again without the bins
   whose level is under the line's own sigma (clamped at black, they read quiet). */
void MosaicLine(const std::vector<Point> &pts, double &a, double &b)
{
    LineBy(pts, 1, a, b);
    std::vector<Point> kept = pts;
    for (int round = 0; round < 3; ++round) {
        std::vector<Point> clear;
        for (const Point &p : pts)
            if (p.x * p.x >= a * p.x + b) clear.push_back(p);
        if (clear.size() < 2 || samePoints(clear, kept)) break;
        LineBy(clear, 1, a, b);
        kept = clear;
    }
}

inline int bayerColor(int y, int x, int dx, int dy)
{
    const int ry = (y + dy) & 1, rx = (x + dx) & 1;     // same parity as y - dy, x - dx
    return ry == 0 ? (rx == 0 ? 0 : 1) : (rx == 0 ? 1 : 2);
}

/* greycard's of_color: the offsets (dy, dx) of color's sites within radius of the
   period's site (y, x), row-major, the site itself left out. */
std::vector<std::pair<int, int>> OfColor(const uint8_t xt[6][6], int y, int x, int color,
                                         int radius)
{
    std::vector<std::pair<int, int>> out;
    const int Y = y % 6 + 6 * (radius + 1), X = x % 6 + 6 * (radius + 1);
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dy == 0 && dx == 0) continue;
            if (xt[(Y + dy) % 6][(X + dx) % 6] == color) out.push_back({dy, dx});
        }
    return out;
}

/* ---- the tiles (denoise.rs) ----------------------------------------------------- */

constexpr float kPlausible = 3.0f;
constexpr float kPlausibleRange = 0.05f;
constexpr float kSilentB = 1e-8f;           // a silent channel's read noise

/* Reflection about the edge photosites, which keeps the Bayer phase: -1 reads 1. */
inline int fold(long i, int n)
{
    if (n <= 1) return 0;
    const long period = 2L * (n - 1);
    long j = i % period;
    if (j < 0) j += period;
    if (j >= n) j = period - j;
    return int(j);
}

/* Reflection that keeps the X-Trans phase along one axis of n samples whose canonical
   origin is at offset: about the samples nearest each edge whose canonical coordinate
   is 1 mod 3, the axes the pattern is symmetric about, so a sample mirrored in reads
   the color the pattern has where it was asked for. Folds back and forth between the
   two axes when the frame is narrower than the margin. Needs n of 6 at least. */
struct XMirror
{
    long n, lo, hi;
    XMirror(int n_, int offset) : n(n_), lo((offset + 1) % 3)
    {
        const long r = (n - 1 - lo) % 3;
        hi = n - 1 - (r < 0 ? r + 3 : r);
    }
    int at(long i) const
    {
        if (i >= 0 && i < n) return int(i);
        const long span = hi - lo;
        long j = (i - lo) % (2 * span);
        if (j < 0) j += 2 * span;
        if (j > span) j = 2 * span - j;
        return int(lo + j);
    }
};

/* greycard's implausible_by: inputAt(xx, yy, c) is the tile's stabilized input at a
   core sample, c the channel of rgb it is checked against. */
template <class InputAt>
QString ImplausibleBy(const float *rgb, int side, int margin, InputAt inputAt)
{
    const size_t plane = size_t(side) * side;
    double sum = 0.0;
    size_t n = 0;
    float lo = INFINITY, hi = -INFINITY;
    for (int yy = margin; yy < side - margin; ++yy)
        for (int xx = margin; xx < side - margin; ++xx) {
            int c;
            const float in = inputAt(xx, yy, c);
            const float o = rgb[c * plane + size_t(yy) * side + xx];
            if (!std::isfinite(o))
                return QString("a value of %1 at (%2, %3)").arg(o).arg(xx).arg(yy);
            sum += std::fabs(o - in);
            ++n;
            lo = std::min(lo, in);
            hi = std::max(hi, in);
        }
    const double mean = sum / double(std::max<size_t>(n, 1));
    const double bound = kPlausible + kPlausibleRange * std::max(hi - lo, 0.0f);
    if (mean > bound)
        return QString("a tile whose answer sits %1 stabilized units from its input on "
                       "average").arg(mean, 0, 'f', 1);
    return QString();
}

/* (c, plane) of a photosite at (yy, xx) of a tile that starts at an R. */
inline void planeOf(int yy, int xx, int &c, int &plane)
{
    if ((yy & 1) == 0) { if ((xx & 1) == 0) { c = 0; plane = 0; } else { c = 1; plane = 1; } }
    else               { if ((xx & 1) == 0) { c = 1; plane = 2; } else { c = 2; plane = 3; } }
}

bool rggbOrigin(CfaPattern p, int &dx, int &dy)
{
    switch (p) {
    case CfaPattern::RGGB: dy = 0; dx = 0; return true;
    case CfaPattern::GRBG: dy = 0; dx = 1; return true;
    case CfaPattern::GBRG: dy = 1; dx = 0; return true;
    case CfaPattern::BGGR: dy = 1; dx = 1; return true;
    default:               return false;
    }
}

/* ---- the sessions ----------------------------------------------------------------- */

ModelStore::Model modelOf(Tier t, bool xtrans)
{
    using M = ModelStore::Model;
    switch (t) {
    case Tier::Balanced: return xtrans ? M::GreycardDenoiseXTransBalanced : M::GreycardDenoiseBalanced;
    case Tier::Best:     return xtrans ? M::GreycardDenoiseXTransBest : M::GreycardDenoiseBest;
    default:             return xtrans ? M::GreycardDenoiseXTransFast : M::GreycardDenoiseFast;
    }
}

/* CoreML's compiled graph, per tier, mosaic and model version (see OrtBackend). */
QString compileCacheDir(Tier t, bool xtrans)
{
#ifdef Q_OS_MAC
    const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                         + "/CoreML";
    const QString stem = QString("greycard-denoise-%1%2-v")
                             .arg(xtrans ? "xtrans-" : "", TierName(t));
    const QString mine = stem + QString::number(ModelStore::info(modelOf(t, xtrans)).version);
    const QDir dir(root);
    for (const QString &old : dir.entryList({stem + "*"}, QDir::Dirs))
        if (old != mine) QDir(dir.filePath(old)).removeRecursively();
    return dir.filePath(mine);
#else
    Q_UNUSED(t)
    Q_UNUSED(xtrans)
    return {};
#endif
}

/*
    One session per tier, loaded on first use. The model files are downloaded on demand,
    so a miss is not latched (the user may download it next); a file that is there but
    fails to load is, until the file changes (InferenceSession::FileStamp), as LamaFill.
    ORT's Run is thread-safe, so two decodes may share a session.
*/
InferenceSession *sessionFor(Tier t, bool xtrans, double *loadMs)
{
    static QMutex mutex;
    static std::unique_ptr<InferenceSession> sessions[2][4];
    static QString failedStamp[2][4];
    const int i = int(t), k = xtrans ? 1 : 0;
    if (i < 1 || i > 3) return nullptr;
    QMutexLocker lock(&mutex);
    std::unique_ptr<InferenceSession> &session = sessions[k][i];
    if (session && session->IsLoaded()) return session.get();
    const QString path = ModelStore::path(modelOf(t, xtrans));
    if (path.isEmpty()) return nullptr;
    const QString stamp = InferenceSession::FileStamp(path);
    if (stamp == failedStamp[k][i]) return nullptr;
    QElapsedTimer timer;
    timer.start();
    /* The one shape every tile has: packed for Bayer, in samples for X-Trans. */
    const int side = xtrans ? Tiling().xtransSide() : Tiling().packedSide();
    session = std::make_unique<InferenceSession>(
        path, InferenceDevice::GPU, compileCacheDir(t, xtrans),
        FixedDims{{"h", side}, {"w", side}});
    if (loadMs) *loadMs = timer.nsecsElapsed() / 1e6;
    const QString name = QString(xtrans ? "X-Trans %1" : "%1").arg(TierName(t));
    if (!session->IsLoaded()) {
        G::issueDedup("Error", QString("Greycard denoise (%1) unavailable: its model did "
                                       "not load").arg(name),
                      "GreycardDenoise", -1, path);
        failedStamp[k][i] = stamp;
        session.reset();
        return nullptr;
    }
    if (G::isLogger)
        G::log("GreycardDenoise session", QString("%1 on %2")
                                              .arg(name, session->BackendName()));
    return session.get();
}

}   // namespace

QVector<ModelStore::Model> ModelsFor(Tier t)
{
    if (t == Tier::Off) return {};
    return {modelOf(t, false), modelOf(t, true)};
}

const char *TierName(Tier t)
{
    switch (t) {
    case Tier::Fast:     return "fast";
    case Tier::Balanced: return "balanced";
    case Tier::Best:     return "best";
    default:             return "off";
    }
}

NoiseModel NoiseModel::afterGains(const float gains[3]) const
{
    NoiseModel out = *this;
    for (int c = 0; c < 3; ++c) {
        out.a[c] = gains[c] * a[c];
        out.b[c] = gains[c] * gains[c] * b[c];
    }
    return out;
}

namespace {

/* greycard's block_rows and fit_bins (Line::Mosaic): colorAt(y, x) is a photosite's
   channel, residual(i, y, x, v) its squared residual on the four-neighbor scale. */
template <class ColorAt, class Residual>
NoiseEstimate EstimateWith(const float *s, int width, int height, ColorAt colorAt,
                           Residual residual)
{
    NoiseEstimate est;

    /* Block rows in parallel, each into its own bins (greycard's block_rows). */
    std::vector<int> rows;
    for (int by = 2; by < height - 2 - kBlock + 1; by += kBlock) rows.push_back(by);
    struct Row { Bins bins; int blocks[3] = {0, 0, 0}; };
    std::vector<Row> out(rows.size());
    cv::parallel_for_(cv::Range(0, int(rows.size())), [&](const cv::Range &r) {
        for (int ri = r.start; ri < r.end; ++ri) {
            const int by = rows[ri];
            Row &row = out[ri];
            for (int bx = 2; bx < width - 2 - kBlock + 1; bx += kBlock) {
                double sum[3] = {0, 0, 0}, sq[3] = {0, 0, 0};
                int n[3] = {0, 0, 0};
                bool clipped = false;
                for (int y = by; y < by + kBlock && !clipped; ++y) {
                    for (int x = bx; x < bx + kBlock; ++x) {
                        const size_t i = size_t(y) * width + x;
                        const float v = s[i];
                        if (v >= kClip) { clipped = true; break; }
                        const int c = colorAt(y, x);
                        sum[c] += v;
                        sq[c] += double(residual(i, y, x, v));
                        n[c] += 1;
                    }
                }
                if (clipped) continue;
                for (int c = 0; c < 3; ++c) {
                    if (n[c] < kMinSamples) continue;
                    const float mean = float(sum[c] / n[c]);
                    const float var = float(sq[c] / n[c]) / kResidualGain;
                    const int bin = std::min(int(std::sqrt(std::max(mean, 0.0f)) * kBins),
                                             kBins - 1);
                    row.bins[c][bin].push_back({mean, var, n[c]});
                    row.blocks[c] += 1;
                }
            }
        }
    });

    /* greycard's fit_bins, Line::Mosaic. */
    Bins bins;
    for (const Row &row : out)
        for (int c = 0; c < 3; ++c) {
            est.blocks[c] += row.blocks[c];
            for (int k = 0; k < kBins; ++k)
                bins[c][k].insert(bins[c][k].end(), row.bins[c][k].begin(),
                                  row.bins[c][k].end());
        }
    for (int c = 0; c < 3; ++c) {
        std::vector<Point> points;
        for (int k = 0; k < kBins; ++k) {
            std::vector<BlockStat> &bin = bins[c][k];
            if (bin.size() < kMinBlocksPerBin) continue;
            std::stable_sort(bin.begin(), bin.end(),
                             [](const BlockStat &p, const BlockStat &q) { return p.var < q.var; });
            const size_t quiet = std::max<size_t>(bin.size() / 4, 2);
            double mean = 0, var = 0, nn = 0;
            for (size_t q = 0; q < quiet; ++q) {
                mean += bin[q].mean;
                var += bin[q].var;
                nn += bin[q].n;
            }
            mean /= double(quiet);
            var /= double(quiet);
            nn /= double(quiet);
            /* The quietest quarter of unbiased variance estimates with relative spread
               sqrt(2/n) averages 1 - 1.271 sqrt(2/n) of the truth. */
            const double bias = 1.0 - 1.271 * std::sqrt(2.0 / nn);
            points.push_back({mean, var / std::max(bias, 0.5), double(bin.size())});
        }
        est.bins[c] = int(points.size());
        if (points.empty()) continue;
        double a = 0, b = 0;
        MosaicLine(points, a, b);
        est.model.a[c] = float(a);
        est.model.b[c] = float(b);
    }
    return est;
}

}   // namespace

NoiseEstimate EstimateNoise(const float *s, int width, int height, int dx, int dy)
{
    if (!s || width < kBlock + 4 || height < kBlock + 4) return NoiseEstimate();
    const size_t w = size_t(width);
    return EstimateWith(
        s, width, height, [dx, dy](int y, int x) { return bayerColor(y, x, dx, dy); },
        [s, w](size_t i, int, int, float v) {
            const float nb = (s[i - 2] + s[i + 2] + s[i - 2 * w] + s[i + 2 * w]) * 0.25f;
            const float res = v - nb;
            return res * res;
        });
}

NoiseEstimate EstimateNoiseXTrans(const float *s, int width, int height,
                                  const uint8_t xt[6][6])
{
/*
    greycard's X-Trans residual: each photosite against every site of its color in its
    5x5, weighted to be exact on a plane (PlanarWeights), its square divided by its own
    1 + sum w^2 (1.2 at a red or blue site, five neighbors; 1.06 to 1.08 at a green,
    twelve to sixteen) and put on the four-neighbor residual's scale, which the blocks
    divide by.
*/
    if (!s || width < kBlock + 4 || height < kBlock + 4) return NoiseEstimate();
    struct Taps { std::vector<std::pair<ptrdiff_t, float>> taps; float scale = 0.0f; };
    Taps table[6][6];
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 6; ++x) {
            const auto offsets = OfColor(xt, y, x, xt[y][x], 2);
            std::vector<float> w;
            if (!PlanarWeights(offsets, w)) return NoiseEstimate();
            float gain = 1.0f;
            for (float k : w) gain += k * k;
            for (size_t k = 0; k < offsets.size(); ++k)
                table[y][x].taps.push_back(
                    {ptrdiff_t(offsets[k].first) * width + offsets[k].second, w[k]});
            table[y][x].scale = kResidualGain / gain;
        }
    return EstimateWith(
        s, width, height, [xt](int y, int x) { return int(xt[y % 6][x % 6]); },
        [s, &table](size_t i, int y, int x, float v) {
            const Taps &t = table[y % 6][x % 6];
            float nb = 0.0f;
            for (const auto &tap : t.taps) nb += tap.second * s[ptrdiff_t(i) + tap.first];
            const float r = v - nb;
            return r * r * t.scale;
        });
}

const uint8_t kCanonicalXTrans[6][6] = {
    {1, 2, 1, 1, 0, 1}, {0, 1, 0, 2, 1, 2}, {1, 2, 1, 1, 0, 1},
    {1, 0, 1, 1, 2, 1}, {2, 1, 2, 0, 1, 0}, {1, 0, 1, 1, 2, 1}};

bool XTransOffset(const uint8_t xt[6][6], int &dx, int &dy)
{
    for (int oy = 0; oy < 6; ++oy)
        for (int ox = 0; ox < 6; ++ox) {
            bool same = true;
            for (int y = 0; y < 6 && same; ++y)
                for (int x = 0; x < 6 && same; ++x)
                    same = xt[(y + oy) % 6][(x + ox) % 6] == kCanonicalXTrans[y][x];
            if (same) { dx = ox; dy = oy; return true; }
        }
    return false;
}

bool PlanarWeights(const std::vector<std::pair<int, int>> &offsets, std::vector<float> &w)
{
/*
    With A the three rows of ones, row offsets and column offsets over the sites, the
    weights are A^T (A A^T)^-1 e1: the minimum-norm solution of A w = e1, in double
    precision, the 3x3 by Cramer's rule (greycard's solve3: singular when the
    determinant is under 1e-9 of its scale cubed).
*/
    double m[3][3] = {};
    for (const auto &o : offsets) {
        const double r[3] = {1.0, double(o.first), double(o.second)};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m[i][j] += r[i] * r[j];
    }
    auto det = [](const double a[3][3]) {
        return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1])
               - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
               + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    };
    const double d = det(m);
    double scale = 0.0;
    for (const auto &row : m)
        for (double v : row) scale = std::max(scale, std::fabs(v));
    if (scale == 0.0 || std::fabs(d) <= 1e-9 * scale * scale * scale) return false;
    const double b[3] = {1.0, 0.0, 0.0};
    double lambda[3];
    for (int k = 0; k < 3; ++k) {
        double mk[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) mk[i][j] = j == k ? b[i] : m[i][j];
        lambda[k] = det(mk) / d;
    }
    w.clear();
    for (const auto &o : offsets)
        w.push_back(float(lambda[0] + o.first * lambda[1] + o.second * lambda[2]));
    return true;
}

void Tiling::xtrans(int &tileOut, int &marginOut) const
{
    const int half = kXTransStep / 2;
    tileOut = std::max((tile + half) / kXTransStep, 1) * kXTransStep;
    marginOut = (std::max(margin, 1) + half - 1) / half * half;
}

int Tiling::xtransSide() const
{
    int t, m;
    xtrans(t, m);
    return t + 2 * m;
}

Vst::Vst(float a_, float b) : a(a_), s0(std::sqrt(3.0f / 8.0f * a_ * a_ + b)) {}

float Vst::forward(float x) const
{
    return 2.0f * x / (std::sqrt(std::max(a * x + s0 * s0, 0.0f)) + s0);
}

float Vst::inverseClean(float d) const
{
    return a * d * d / 4.0f + d * s0;
}

QString Implausible(const std::vector<float> &packed, const float *rgb, int side, int margin)
{
    const int half = side / 2;
    return ImplausibleBy(rgb, side, margin, [&](int xx, int yy, int &c) {
        int p;
        planeOf(yy, xx, c, p);
        return packed[size_t(p) * half * half + size_t(yy / 2) * half + xx / 2];
    });
}

QString ImplausibleXTrans(const std::vector<float> &mosaic, const float *rgb, int side,
                          int margin)
{
    return ImplausibleBy(rgb, side, margin, [&](int xx, int yy, int &c) {
        c = kCanonicalXTrans[yy % 6][xx % 6];
        return mosaic[size_t(yy) * side + xx];
    });
}

int TileCount(int width, int height, int dx, int dy, const Tiling &tiling)
{
    int nx = 0, ny = 0;
    for (long t = -2L * dx; t < width; t += tiling.tile) ++nx;
    for (long t = -2L * dy; t < height; t += tiling.tile) ++ny;
    return nx * ny;
}

bool RunTiles(const float *samples, int width, int height, int dx, int dy,
              const Vst vst[3], const Tiling &tiling, const Network &net,
              std::vector<float> &out, const QAtomicInt *abort,
              const ProgressFn &progress, QString *why)
{
    auto fail = [why](const QString &w) { if (why) *why = w; return false; };
    if (width < 4 || height < 4) return fail(QString("%1x%2 is too small").arg(width).arg(height));
    const int tile = std::max(tiling.tile, 32) & ~1;
    const int margin = std::max(tiling.margin, 2) & ~1;
    const int side = tile + 2 * margin;
    const int half = side / 2;
    const size_t plane = size_t(side) * side;
    const Tiling even{tile, margin};
    const int total = TileCount(width, height, dx, dy, even);
    int done = 0;
    if (progress) progress(0, total);

    out.assign(size_t(width) * height * 3, 0.0f);
    std::vector<float> packed(size_t(4) * half * half);
    std::vector<float> rgb;
    /* Tile origins in the RGGB frame, so every tile starts at an R; the first starts a
       block before the origin to cover the photosites on its near side. */
    for (long ty = -2L * dy; ty < height; ty += tile) {
        for (long tx = -2L * dx; tx < width; tx += tile) {
            if (abort && abort->loadAcquire()) return fail("Aborted");
            const long yIn = ty + dy - margin;
            const long xIn = tx + dx - margin;
            cv::parallel_for_(cv::Range(0, side), [&](const cv::Range &r) {
                for (int yy = r.start; yy < r.end; ++yy) {
                    const int sy = fold(yIn + yy, height);
                    const float *row = samples + size_t(sy) * width;
                    for (int xx = 0; xx < side; ++xx) {
                        const int sx = fold(xIn + xx, width);
                        /* Nothing below black: greycard's training data has none. */
                        const float v = std::max(row[sx], 0.0f);
                        int c, p;
                        planeOf(yy, xx, c, p);
                        packed[size_t(p) * half * half + size_t(yy / 2) * half + xx / 2] =
                            vst[c].forward(v);
                    }
                }
            });
            if (!net(packed, half, rgb)) return fail("the network did not run");
            if (rgb.size() != 3 * plane)
                return fail(QString("the network answered %1 values for a %2 tile")
                                .arg(rgb.size()).arg(side));
            const QString odd = Implausible(packed, rgb.data(), side, margin);
            if (!odd.isEmpty()) return fail(odd);
            /* The tile's core: the photosites its margin does not cover. */
            cv::parallel_for_(cv::Range(margin, side - margin), [&](const cv::Range &r) {
                for (int yy = r.start; yy < r.end; ++yy) {
                    const long sy = yIn + yy;
                    if (sy < 0 || sy >= height) continue;
                    for (int xx = margin; xx < side - margin; ++xx) {
                        const long sx = xIn + xx;
                        if (sx < 0 || sx >= width) continue;
                        const size_t o = (size_t(sy) * width + size_t(sx)) * 3;
                        for (int c = 0; c < 3; ++c)
                            out[o + c] = vst[c].inverseClean(
                                rgb[c * plane + size_t(yy) * side + xx]);
                    }
                }
            });
            if (progress) progress(++done, total);
        }
    }
    return true;
}

int TileCountXTrans(int width, int height, int dx, int dy, const Tiling &tiling)
{
    int tile, margin;
    tiling.xtrans(tile, margin);
    int nx = 0, ny = 0;
    for (long t = dx == 0 ? 0 : dx - 6; t < width; t += tile) ++nx;
    for (long t = dy == 0 ? 0 : dy - 6; t < height; t += tile) ++ny;
    return nx * ny;
}

bool RunTilesXTrans(const float *samples, int width, int height, int dx, int dy,
                    const Vst vst[3], const Tiling &tiling, const Network &net,
                    std::vector<float> &out, const QAtomicInt *abort,
                    const ProgressFn &progress, QString *why)
{
    auto fail = [why](const QString &w) { if (why) *why = w; return false; };
    if (width < 6 || height < 6)
        return fail(QString("%1x%2 is too small").arg(width).arg(height));
    int tile, margin;
    tiling.xtrans(tile, margin);
    const int side = tile + 2 * margin;
    const size_t plane = size_t(side) * side;
    const int total = TileCountXTrans(width, height, dx, dy, tiling);
    int done = 0;
    if (progress) progress(0, total);
    const XMirror mirrorX(width, dx), mirrorY(height, dy);

    out.assign(size_t(width) * height * 3, 0.0f);
    std::vector<float> mosaic(plane);
    std::vector<float> rgb;
    /* Tile origins at the canonical phase, (dx, dy) and whole tiles from it (a tile and
       the margin are whole periods), the first at or before the frame's first sample. */
    for (long oy = dy == 0 ? 0 : dy - 6; oy < height; oy += tile) {
        for (long ox = dx == 0 ? 0 : dx - 6; ox < width; ox += tile) {
            if (abort && abort->loadAcquire()) return fail("Aborted");
            const long yIn = oy - margin;
            const long xIn = ox - margin;
            cv::parallel_for_(cv::Range(0, side), [&](const cv::Range &r) {
                for (int yy = r.start; yy < r.end; ++yy) {
                    const int sy = mirrorY.at(yIn + yy);
                    const float *row = samples + size_t(sy) * width;
                    const uint8_t *colors = kCanonicalXTrans[yy % 6];
                    float *dst = mosaic.data() + size_t(yy) * side;
                    for (int xx = 0; xx < side; ++xx) {
                        /* Nothing below black, as the Bayer side. */
                        const float v = std::max(row[mirrorX.at(xIn + xx)], 0.0f);
                        dst[xx] = vst[colors[xx % 6]].forward(v);
                    }
                }
            });
            if (!net(mosaic, side, rgb)) return fail("the network did not run");
            if (rgb.size() != 3 * plane)
                return fail(QString("the network answered %1 values for a %2 tile")
                                .arg(rgb.size()).arg(side));
            const QString odd = ImplausibleXTrans(mosaic, rgb.data(), side, margin);
            if (!odd.isEmpty()) return fail(odd);
            cv::parallel_for_(cv::Range(margin, side - margin), [&](const cv::Range &r) {
                for (int yy = r.start; yy < r.end; ++yy) {
                    const long sy = yIn + yy;
                    if (sy < 0 || sy >= height) continue;
                    for (int xx = margin; xx < side - margin; ++xx) {
                        const long sx = xIn + xx;
                        if (sx < 0 || sx >= width) continue;
                        const size_t o = (size_t(sy) * width + size_t(sx)) * 3;
                        for (int c = 0; c < 3; ++c)
                            out[o + c] = vst[c].inverseClean(
                                rgb[c * plane + size_t(yy) * side + xx]);
                    }
                }
            });
            if (progress) progress(++done, total);
        }
    }
    return true;
}

QString Stats::Summary() const
{
    return QString("%1, %2 tiles, noise %3 ms, session %4 ms, network %5 ms, total %6 ms, "
                   "G sigma at 0.18 %7")
        .arg(backend.isEmpty() ? QString("no backend") : backend).arg(tiles)
        .arg(noiseMs, 0, 'f', 0).arg(sessionMs, 0, 'f', 0).arg(runMs, 0, 'f', 0)
        .arg(totalMs, 0, 'f', 0)
        .arg(std::sqrt(std::max(model.a[1] * 0.18f + model.b[1], 0.0f)), 0, 'g', 3);
}

bool IsSupportedBuild(Tier t, bool xtrans)
{
    if (t == Tier::Off || !InferenceSession::BackendCompiledIn()) return false;
    return ModelStore::isAvailable(modelOf(t, xtrans));
}

bool Measure(const RawImage &raw, NoiseModel &model, double *ms)
{
    QElapsedTimer timer;
    timer.start();
    int dx = 0, dy = 0;
    const bool xtrans = raw.pattern == CfaPattern::XTrans;
    if (!raw.isValid() || (!xtrans && !rggbOrigin(raw.pattern, dx, dy))) return false;
    const float inv = raw.white > 0 ? 1.0f / float(raw.white) : 1.0f;
    const size_t n = raw.cfa.size();
    /* Levels at white = 1, cut at 1 as greycard normalizes them. */
    std::vector<float> s(n);
    cv::parallel_for_(cv::Range(0, raw.height), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y)
            for (int x = 0; x < raw.width; ++x) {
                const size_t i = size_t(y) * raw.width + x;
                s[i] = std::min(float(raw.cfa[i]) * inv, 1.0f);
            }
    });
    model = xtrans ? EstimateNoiseXTrans(s.data(), raw.width, raw.height, raw.xtrans).model
                   : EstimateNoise(s.data(), raw.width, raw.height, dx, dy).model;
    if (ms) *ms = timer.nsecsElapsed() / 1e6;
    return true;
}

bool Apply(const RawImage &raw, const float asShotMul[3], const NoiseModel &model, Tier t,
           std::vector<float> &rgbOut, const QAtomicInt *abort, const ProgressFn &progress,
           Stats *stats, QString *why)
{
    QElapsedTimer total;
    total.start();
    auto fail = [why](const QString &w) { if (why) *why = w; return false; };
    int dx = 0, dy = 0;
    if (t == Tier::Off) return fail("no tier");
    const bool xtrans = raw.pattern == CfaPattern::XTrans;
    if (!raw.isValid()) return fail("no mosaic");
    if (xtrans ? !XTransOffset(raw.xtrans, dx, dy) : !rggbOrigin(raw.pattern, dx, dy))
        return fail("neither a Bayer nor an X-Trans mosaic");
    double loadMs = 0.0;
    InferenceSession *s = sessionFor(t, xtrans, &loadMs);
    if (!s) return fail(QString("the %1%2 model is not downloaded, or did not load")
                            .arg(xtrans ? "X-Trans " : "", TierName(t)));
    Stats st;
    st.backend = s->BackendName();
    st.model = model;
    st.sessionMs = loadMs;

    /* Gains normalized to green = 1, as greycard's white balance coefficients are. */
    float gains[3];
    const float g = asShotMul[1] > 0.0f ? asShotMul[1] : 1.0f;
    for (int c = 0; c < 3; ++c) gains[c] = asShotMul[c] > 0.0f ? asShotMul[c] / g : 1.0f;

    /* The balanced samples: white = 1, NOT cut at 1 (a rebuilt highlight reads over it,
       as greycard's headroom does), times the channel's gain. */
    const int W = raw.width, H = raw.height;
    const float inv = raw.white > 0 ? 1.0f / float(raw.white) : 1.0f;
    std::vector<float> balanced(size_t(W) * H);
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y)
            for (int x = 0; x < W; ++x) {
                const size_t i = size_t(y) * W + x;
                const int c = xtrans ? raw.xtrans[y % 6][x % 6] : bayerColor(y, x, dx, dy);
                balanced[i] = float(raw.cfa[i]) * inv * gains[c];
            }
    });

    const NoiseModel after = model.afterGains(gains);
    Vst vst[3];
    for (int c = 0; c < 3; ++c)
        vst[c] = (after.a[c] <= 0.0f && after.b[c] <= 0.0f) ? Vst(0.0f, kSilentB)
                                                            : Vst(after.a[c], after.b[c]);

    QElapsedTimer runT;
    double runMs = 0.0;
    const std::string inName = xtrans ? "mosaic" : "packed", outName = "rgb";
    /* Bayer: packed, 4 x half x half. X-Trans: the mosaic, 1 x side x side. */
    Network net = [&](const std::vector<float> &input, int n, std::vector<float> &rgb) {
        Tensor in;
        in.shape = {1, xtrans ? 1 : 4, n, n};
        in.data = input;
        std::vector<Tensor> outs;
        runT.start();
        const bool ok = s->Run({inName}, {in}, {outName}, outs);
        runMs += runT.nsecsElapsed() / 1e6;
        if (!ok || outs.empty()) return false;
        rgb = std::move(outs[0].data);
        return true;
    };
    std::vector<float> out;
    const Tiling tiling;
    st.tiles = xtrans ? TileCountXTrans(W, H, dx, dy, tiling) : TileCount(W, H, dx, dy, tiling);
    const bool ran = xtrans ? RunTilesXTrans(balanced.data(), W, H, dx, dy, vst, tiling, net,
                                             out, abort, progress, why)
                            : RunTiles(balanced.data(), W, H, dx, dy, vst, tiling, net, out,
                                       abort, progress, why);
    if (!ran) return false;
    balanced = std::vector<float>();

    /* Gains divided back out, and nothing under black: Demosaic::Run's units. */
    const float invGain[3] = {1.0f / gains[0], 1.0f / gains[1], 1.0f / gains[2]};
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range &r) {
        for (int y = r.start; y < r.end; ++y) {
            float *p = out.data() + size_t(y) * W * 3;
            for (int x = 0; x < W; ++x, p += 3)
                for (int c = 0; c < 3; ++c) p[c] = std::max(p[c] * invGain[c], 0.0f);
        }
    });
    rgbOut = std::move(out);
    st.runMs = runMs;
    st.totalMs = total.nsecsElapsed() / 1e6;
    if (stats) *stats = st;
    return true;
}

} // namespace GreycardDenoise
