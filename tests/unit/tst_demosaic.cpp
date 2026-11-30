/*
    Demosaic -- Bilinear, PPG and AHD, and the greycard A1 trial's RCD, VNG4 and Dual, on
    synthetic Bayer mosaics.

    The demosaicer sees only a mosaic and its CFA pattern, so each test samples a known RGB
    scene through the pattern (MosaicFromRgb), demosaics it, and compares against the
    scene. Ported alongside the algorithms from LightCraft's own suite
    (crates/raw/src/demosaic.rs tests, MIT), adapted to Winnow's uint16 RawImage.

    What is pinned, and why each matters:

      o a constant color comes back exactly, for every algorithm and all four Bayer
        phases -- a phase mix-up or a color-difference sign error shows here first;
      o every photosite keeps its own measured channel (no self-blur);
      o on a photo-like scene with sharp edges, PPG and AHD beat Bilinear by > 6 dB PSNR
        (the reason they exist), and nobody falls below a floor on a smooth scene;
      o flat noise does not turn into a maze under AHD (the outright-pick failure that
        LightCraft fixed with the blend);
      o the result does not depend on the thread count (AHD runs in independent tiles,
        PPG in independent rows) and tiles join without seams;
      o tiny mosaics and an abort behave;
      o X-Trans: Bilinear gives the 5x5 window, Ppg / Ahd give XTransDirectional, which
        is exact on a constant color at every pattern offset, keeps its samples, beats
        the window on edges, and whose interior fast path matches a plain per-pixel
        reference (reflection at every access) bit for bit;
      o A1 (RCD, VNG4, Dual): the white balance they run under is divided back out
        exactly; RCD beats bilinear on edges like PPG and AHD; on flat noise VNG4 and
        Dual are calmer than RCD (the reason Dual exists), and on a clean scene Dual is
        as sharp as RCD (its threshold falls to almost nothing).

    Set WINNOW_DEMOSAIC_BENCH=1 to also print 24 MP throughput.
*/

#include <QtTest>
#include <QElapsedTimer>
#include <cmath>
#include <functional>
#include <opencv2/core.hpp>

#include "ImageFormats/Raw/demosaic.h"

namespace {

constexpr uint16_t kWhite = 16383;   // 14-bit, a typical sensor

struct Rgb {
    int w = 0, h = 0;
    std::vector<float> d;            // interleaved RGB
    float at(int x, int y, int c) const { return d[(static_cast<size_t>(y) * w + x) * 3 + c]; }
};

Rgb FromFn(int w, int h, const std::function<void(int, int, float *)> &f)
{
    Rgb r{w, h, std::vector<float>(static_cast<size_t>(w) * h * 3)};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) f(x, y, &r.d[(static_cast<size_t>(y) * w + x) * 3]);
    return r;
}

Rgb Filled(int w, int h, float r, float g, float b)
{
    return FromFn(w, h, [=](int, int, float *p) { p[0] = r; p[1] = g; p[2] = b; });
}

Rgb SmoothScene(int w, int h)
{
    return FromFn(w, h, [=](int x, int y, float *p) {
        const float fx = float(x) / w, fy = float(y) / h;
        p[0] = 0.2f + 0.6f * fx * fy;
        p[1] = 0.3f + 0.4f * std::fabs(std::sin(fx * 3.0f)) * 0.5f + 0.2f * fy;
        p[2] = 0.1f + 0.5f * (1.0f - fx) * (0.5f + 0.5f * std::cos(fy * 5.0f));
    });
}

/* Sharp luminance structure (disc, stripes, diagonal edge, fine texture) modulating a
   smoothly varying color -- edges are mostly luminance edges, as in natural images. */
Rgb EdgyScene(int w, int h)
{
    return FromFn(w, h, [=](int x, int y, float *p) {
        const float fx = float(x), fy = float(y);
        const float d = std::sqrt((fx - w * 0.35f) * (fx - w * 0.35f) + (fy - h * 0.4f) * (fy - h * 0.4f));
        float lum;
        if (d < w * 0.18f) lum = 0.85f;
        else if (x > w * 2 / 3 && (y / 3) % 2 == 0) lum = 0.15f;
        else if (fx + fy * 0.5f > w * 1.1f) lum = 0.7f;
        else lum = 0.35f + 0.1f * (std::sin(fx * 0.7f) * std::cos(fy * 0.9f));
        p[0] = lum * (0.9f + 0.1f * (fx / w));
        p[1] = lum * 0.8f;
        p[2] = lum * (0.55f + 0.3f * (fy / h));
    });
}

RawImage MosaicFromRgb(const Rgb &img, CfaPattern pat)
{
    RawImage raw;
    raw.width = img.w;
    raw.height = img.h;
    raw.pattern = pat;
    raw.white = kWhite;
    raw.cfa.resize(static_cast<size_t>(img.w) * img.h);
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const float v = img.at(x, y, Demosaic::BayerColorAt(pat, y, x));
            raw.cfa[static_cast<size_t>(y) * img.w + x] =
                static_cast<uint16_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * kWhite));
        }
    return raw;
}

Rgb Run(const RawImage &raw, Demosaic::Algorithm a)
{
    Rgb out{raw.width, raw.height, {}};
    Demosaic dm;
    if (!dm.Run(raw, out.d, a)) out.d.clear();
    return out;
}

/* PSNR (dB, peak 1) over the interior, border pixels excluded. */
double Psnr(const Rgb &a, const Rgb &b, int border)
{
    double se = 0;
    size_t n = 0;
    for (int y = border; y < a.h - border; ++y)
        for (int x = border; x < a.w - border; ++x)
            for (int c = 0; c < 3; ++c) {
                const double e = a.at(x, y, c) - b.at(x, y, c);
                se += e * e;
                ++n;
            }
    if (n == 0 || se == 0) return INFINITY;
    return 10.0 * std::log10(1.0 / (se / n));
}

/* Mean anisotropy of fine luminance detail: how much more each pixel's 3x3 high-pass
   correlates with its horizontal neighbours than its vertical ones (or the reverse).
   Noise has none; a maze of short H/V strokes has a lot. */
double Anisotropy(const Rgb &img)
{
    const int w = img.w, h = img.h;
    std::vector<float> lum(static_cast<size_t>(w) * h), hp(lum.size(), 0.0f);
    for (int i = 0; i < w * h; ++i)
        lum[i] = 0.25f * img.d[i * 3] + 0.5f * img.d[i * 3 + 1] + 0.25f * img.d[i * 3 + 2];
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            float s = 0;
            for (int k = 0; k < 9; ++k) s += lum[(y + k / 3 - 1) * w + x + k % 3 - 1];
            hp[y * w + x] = lum[y * w + x] - s / 9.0f;
        }
    double sum = 0, n = 0;
    for (int y = 2; y < h - 2; ++y)
        for (int x = 2; x < w - 2; ++x) {
            const int i = y * w + x;
            sum += std::fabs(hp[i] * (hp[i - 1] + hp[i + 1] - hp[i - w] - hp[i + w]));
            n += 1;
        }
    return sum / n;
}

/* Fuji X-Trans 6x6 color map (0=R 1=G 2=B), and the same shifted by (sx, sy). */
const uint8_t kXTrans[6][6] = {
    {1, 1, 0, 1, 1, 2}, {1, 1, 2, 1, 1, 0}, {2, 0, 1, 0, 2, 1},
    {1, 1, 2, 1, 1, 0}, {1, 1, 0, 1, 1, 2}, {0, 2, 1, 2, 0, 1} };

RawImage XTransFromRgb(const Rgb &img, int sx = 0, int sy = 0)
{
    RawImage raw;
    raw.width = img.w;
    raw.height = img.h;
    raw.pattern = CfaPattern::XTrans;
    raw.white = kWhite;
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 6; ++x) raw.xtrans[y][x] = kXTrans[(y + sy) % 6][(x + sx) % 6];
    raw.cfa.resize(static_cast<size_t>(img.w) * img.h);
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const float v = img.at(x, y, raw.xtrans[y % 6][x % 6]);
            raw.cfa[static_cast<size_t>(y) * img.w + x] =
                static_cast<uint16_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * kWhite));
        }
    return raw;
}

/* The straightforward per-pixel formulation of XTransDirectional: mirror reflection at
   every access, no precomputed offsets. The production interior path must match it. */
int RefReflect(int i, int n)
{
    if (i >= 0 && i < n) return i;
    if (n == 1) return 0;
    const int period = 2 * (n - 1);
    i %= period;
    if (i < 0) i += period;
    return i >= n ? period - i : i;
}

std::vector<float> XTransReference(const RawImage &raw)
{
    const int W = raw.width, H = raw.height;
    const float sc = 1.0f / raw.white, eps = 1e-3f;
    auto get = [&](int x, int y) { return raw.cfa[static_cast<size_t>(RefReflect(y, H)) * W + RefReflect(x, W)] * sc; };
    auto col = [&](int x, int y) { return int(raw.xtrans[RefReflect(y, H) % 6][RefReflect(x, W) % 6]); };
    auto robust = [&](std::vector<float> v) {
        std::vector<float> s = v;
        std::sort(s.begin(), s.end());
        const float med = s[s.size() / 2];
        float a = 0, ws = 0;
        for (float x : v) { const float wt = 1.0f / (eps + std::fabs(x - med)); a += wt * x; ws += wt; }
        return a / ws;
    };
    std::vector<float> g(static_cast<size_t>(W) * H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float &o = g[static_cast<size_t>(y) * W + x];
            if (col(x, y) == 1) { o = get(x, y); continue; }
            std::vector<float> vals;
            for (int r = 1; r <= 2 && vals.empty(); ++r)
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx)
                        if ((dx || dy) && col(x + dx, y + dy) == 1) vals.push_back(get(x + dx, y + dy));
            o = vals.empty() ? get(x, y) : robust(vals);
        }
    auto gg = [&](int x, int y) { return g[static_cast<size_t>(RefReflect(y, H)) * W + RefReflect(x, W)]; };
    std::vector<float> out(static_cast<size_t>(W) * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float *px = &out[(static_cast<size_t>(y) * W + x) * 3];
            const int own = col(x, y);
            const float gp = gg(x, y);
            px[1] = gp;
            for (int c : { 0, 2 }) {
                if (c == own) { px[c] = get(x, y); continue; }
                float s = 0, ws = 0;
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (col(x + dx, y + dy) == c) {
                            const float gq = gg(x + dx, y + dy);
                            const float wt = 1.0f / (float(dx * dx + dy * dy) * (eps + std::fabs(gq - gp)));
                            s += wt * (get(x + dx, y + dy) - gq);
                            ws += wt;
                        }
                px[c] = ws > 0 ? gp + s / ws : gp;
            }
        }
    return out;
}

const CfaPattern kPhases[] = { CfaPattern::RGGB, CfaPattern::BGGR, CfaPattern::GRBG, CfaPattern::GBRG };
const Demosaic::Algorithm kAlgos[] = { Demosaic::Bilinear, Demosaic::Ppg, Demosaic::Ahd,
                                       Demosaic::Rcd, Demosaic::Vng4, Demosaic::Dual,
                                       Demosaic::Amaze, Demosaic::DualAmaze };

} // namespace

class TestDemosaic : public QObject
{
    Q_OBJECT

private slots:
    void constantColorIsExactForAllAlgorithmsAndPhases();
    void knownSamplesArePreserved();
    void psnrThresholdsAndRanking();
    void flatNoiseDoesNotTurnIntoAMaze();
    void whiteBalanceIsDividedBackOut();
    void amazeKeepsGreyAndHighlightsAcrossTiles();
    void resultIsIndependentOfThreadCount();
    void tinyMosaicsFallBackAndStayFinite();
    void abortStopsTheRun();
    void xtransConstantColorIsExactAtEveryOffset();
    void xtransKnownSamplesArePreserved();
    void xtransDirectionalBeatsTheWindow();
    void xtransFastPathMatchesTheReference();
    void xtransIsIndependentOfThreadCountAndTinyIsFinite();
    void throughput();
};

void TestDemosaic::constantColorIsExactForAllAlgorithmsAndPhases()
{
    /* 17x13 and 300x140: odd sizes, and wide enough for several AHD tiles. */
    for (auto [w, h] : { std::pair{17, 13}, std::pair{300, 140} }) {
        const Rgb img = Filled(w, h, 0.3f, 0.55f, 0.8f);
        for (CfaPattern pat : kPhases) {
            const RawImage raw = MosaicFromRgb(img, pat);
            /* expected = the quantised value the mosaic actually holds */
            float want[3];
            for (int c = 0; c < 3; ++c)
                want[c] = std::lround(img.d[c] * kWhite) / float(kWhite);
            for (auto a : kAlgos) {
                const Rgb out = Run(raw, a);
                QCOMPARE(out.d.size(), img.d.size());
                for (size_t i = 0; i < out.d.size(); ++i)
                    QVERIFY2(std::fabs(out.d[i] - want[i % 3]) < 1e-5f,
                             qPrintable(QString("pattern %1 algo %2 pixel %3 got %4")
                                        .arg(int(pat)).arg(int(a)).arg(i / 3).arg(out.d[i])));
            }
        }
    }
}

void TestDemosaic::knownSamplesArePreserved()
{
    const Rgb img = EdgyScene(40, 32);
    const RawImage raw = MosaicFromRgb(img, CfaPattern::GRBG);
    for (auto a : kAlgos) {
        const Rgb out = Run(raw, a);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 40; ++x) {
                const int c = Demosaic::BayerColorAt(CfaPattern::GRBG, y, x);
                /* VNG4 by design does not keep green: dcraw's four-color mode treats
                   the two greens as different colors and averages each with the other
                   interpolated (it is why it never mazes). Its border is bilinear. */
                if (a == Demosaic::Vng4 && c == 1 && x >= 3 && x < 37 && y >= 3 && y < 29)
                    continue;
                const float v = raw.cfa[y * 40 + x] / float(kWhite);
                QVERIFY2(std::fabs(out.at(x, y, c) - v) < 1e-6f, qPrintable(QString("algo %1").arg(int(a))));
            }
    }
}

void TestDemosaic::psnrThresholdsAndRanking()
{
    const Rgb smooth = SmoothScene(96, 80);
    const Rgb edgy = EdgyScene(96, 80);
    for (CfaPattern pat : kPhases) {
        auto p = [&](const Rgb &img, Demosaic::Algorithm a) {
            return Psnr(img, Run(MosaicFromRgb(img, pat), a), 4);
        };
        const double sb = p(smooth, Demosaic::Bilinear), sp = p(smooth, Demosaic::Ppg),
                     sa = p(smooth, Demosaic::Ahd);
        const double eb = p(edgy, Demosaic::Bilinear), ep = p(edgy, Demosaic::Ppg),
                     ea = p(edgy, Demosaic::Ahd);
        const double sr = p(smooth, Demosaic::Rcd), sv = p(smooth, Demosaic::Vng4),
                     sd = p(smooth, Demosaic::Dual);
        const double er = p(edgy, Demosaic::Rcd), ev = p(edgy, Demosaic::Vng4),
                     ed = p(edgy, Demosaic::Dual);
        const double sz = p(smooth, Demosaic::Amaze), sdz = p(smooth, Demosaic::DualAmaze);
        const double ez = p(edgy, Demosaic::Amaze), edz = p(edgy, Demosaic::DualAmaze);
        qInfo("pattern %d  smooth: bilinear %.1f ppg %.1f ahd %.1f rcd %.1f vng4 %.1f dual %.1f"
              " amaze %.1f dual-amaze %.1f", int(pat), sb, sp, sa, sr, sv, sd, sz, sdz);
        qInfo("pattern %d  edgy:   bilinear %.1f ppg %.1f ahd %.1f rcd %.1f vng4 %.1f dual %.1f"
              " amaze %.1f dual-amaze %.1f", int(pat), eb, ep, ea, er, ev, ed, ez, edz);
        QVERIFY(sb > 38.0 && sp > 38.0 && sa > 38.0);
        QVERIFY(sr > 38.0 && sv > 38.0 && sd > 38.0);
        QVERIFY(sz > 38.0 && sdz > 38.0);
        QVERIFY2(ez > eb + 6.0, "AMaZE should beat bilinear by > 6 dB on edges");
        QVERIFY2(edz > ez - 0.5, "Dual AMaZE should be as sharp as AMaZE on a clean scene");
        QVERIFY(eb > 20.0);
        QVERIFY2(ep > eb + 6.0, "PPG should beat bilinear by > 6 dB on edges");
        QVERIFY2(ea > eb + 6.0, "AHD should beat bilinear by > 6 dB on edges");
        QVERIFY2(er > eb + 6.0, "RCD should beat bilinear by > 6 dB on edges");
        QVERIFY2(ev > eb, "VNG4 should beat bilinear on edges");
        /* A clean scene has no flat noise for the threshold to find: Dual is RCD. */
        QVERIFY2(ed > er - 0.5, "Dual should be as sharp as RCD on a clean scene");
    }
}

void TestDemosaic::flatNoiseDoesNotTurnIntoAMaze()
{
    /* A flat grey patch with sensor-like noise (sum of four uniforms, sigma ~0.02). */
    const int w = 192, h = 160;
    uint64_t seed = 0x2545f4914f6cdd1dULL;
    auto uni = [&]() {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return float(seed >> 40) / float(1ULL << 24) - 0.5f;
    };
    RawImage raw;
    raw.width = w;
    raw.height = h;
    raw.pattern = CfaPattern::RGGB;
    raw.white = kWhite;
    raw.cfa.resize(static_cast<size_t>(w) * h);
    for (auto &v : raw.cfa) {
        const float s = 0.2f + (uni() + uni() + uni() + uni()) * 0.035f;
        v = static_cast<uint16_t>(std::lround(std::clamp(s, 0.0f, 1.0f) * kWhite));
    }
    const double ahd = Anisotropy(Run(raw, Demosaic::Ahd));
    const double bil = Anisotropy(Run(raw, Demosaic::Bilinear));
    const double rcd = Anisotropy(Run(raw, Demosaic::Rcd));
    const double vng = Anisotropy(Run(raw, Demosaic::Vng4));
    /* Dual WITH the noise model the decode measures (GreycardDenoise::Measure): the
       noise here is level-independent, variance = sigma^2 = 4 * (1/12) * 0.035^2. A
       frame this noisy holds no flat tile, so without the model RawTherapee's search
       gives up and Dual is RCD -- pinned too. */
    const float a0[3] = {0, 0, 0};
    const float b0 = 4.0f / 12.0f * 0.035f * 0.035f;
    const float bv[3] = {b0, b0, b0};
    Rgb dualOut{w, h, {}};
    Demosaic dm;
    dm.setNoiseModel(a0, bv);
    QVERIFY(dm.Run(raw, dualOut.d, Demosaic::Dual));
    const Demosaic::DualInfo info = dm.lastDual();
    const double dual = Anisotropy(dualOut);
    const double dualTiles = Anisotropy(Run(raw, Demosaic::Dual));
    qInfo("dual: threshold %.2f from %s, %.0f%% VNG4", info.threshold,
          info.fromNoise ? "noise" : "tiles", info.flatShare * 100.0);
    qInfo("anisotropy: ahd %.3e bilinear %.3e (ratio %.1f)", ahd, bil, ahd / bil);
    qInfo("anisotropy / bilinear: rcd %.2f vng4 %.2f dual %.2f", rcd / bil, vng / bil,
          dual / bil);
    /* LightCraft measured ~11x for the outright pick, ~7.5x with the blend. */
    QVERIFY2(ahd < 9.0 * bil, "AHD turned flat noise into a maze");
    /* Dual exists to be calmer than RCD on flat noise; VNG4 is its flat half. */
    QVERIFY2(vng < rcd, "VNG4 should be calmer than RCD on flat noise");
    QVERIFY2(dual < 0.8 * rcd, "Dual should be calmer than RCD on flat noise");
    QVERIFY2(info.fromNoise && info.flatShare > 0.5f, "Dual should take VNG4 on flat noise");
    QVERIFY2(std::fabs(dualTiles - rcd) < 1e-9 * rcd + 1e-12,
             "with no model, Dual on a frame with no flat tile should be RCD");

    /* The same with AMaZE as the detail half (greycard's default). */
    const double amaze = Anisotropy(Run(raw, Demosaic::Amaze));
    Rgb dualAmazeOut{w, h, {}};
    QVERIFY(dm.Run(raw, dualAmazeOut.d, Demosaic::DualAmaze));
    const Demosaic::DualInfo infoZ = dm.lastDual();
    const double dualAmaze = Anisotropy(dualAmazeOut);
    const double dualAmazeTiles = Anisotropy(Run(raw, Demosaic::DualAmaze));
    qInfo("anisotropy / bilinear: amaze %.2f dual-amaze %.2f (%.0f%% VNG4)", amaze / bil,
          dualAmaze / bil, infoZ.flatShare * 100.0);
    QVERIFY2(vng < amaze, "VNG4 should be calmer than AMaZE on flat noise");
    QVERIFY2(dualAmaze < 0.8 * amaze, "Dual AMaZE should be calmer than AMaZE on flat noise");
    QVERIFY2(infoZ.fromNoise && infoZ.flatShare > 0.5f,
             "Dual AMaZE should take VNG4 on flat noise");
    QVERIFY2(std::fabs(dualAmazeTiles - amaze) < 1e-9 * amaze + 1e-12,
             "with no model, Dual AMaZE on a frame with no flat tile should be AMaZE");
}

void TestDemosaic::whiteBalanceIsDividedBackOut()
{
/*
    RCD, VNG4 and Dual run on the mosaic scaled by the as-shot multipliers and divide
    them back out: a constant camera-native color must come back as itself, and every
    photosite keeps its own sample, whatever the balance.
*/
    const Rgb img = Filled(40, 36, 0.21f, 0.47f, 0.33f);
    for (CfaPattern pat : kPhases) {
        RawImage raw = MosaicFromRgb(img, pat);
        raw.camMul[0] = 2.1f; raw.camMul[1] = 1.0f; raw.camMul[2] = 1.6f; raw.camMul[3] = 1.0f;
        float want[3];
        for (int c = 0; c < 3; ++c) want[c] = std::lround(img.d[c] * kWhite) / float(kWhite);
        for (auto a : { Demosaic::Rcd, Demosaic::Vng4, Demosaic::Dual, Demosaic::Amaze,
                        Demosaic::DualAmaze }) {
            const Rgb out = Run(raw, a);
            QCOMPARE(out.d.size(), img.d.size());
            for (size_t i = 0; i < out.d.size(); ++i)
                QVERIFY2(std::fabs(out.d[i] - want[i % 3]) < 1e-5f,
                         qPrintable(QString("pattern %1 algo %2 pixel %3 got %4")
                                        .arg(int(pat)).arg(Demosaic::Name(a)).arg(i / 3)
                                        .arg(out.d[i])));
        }
    }
}

void TestDemosaic::amazeKeepsGreyAndHighlightsAcrossTiles()
{
/*
    greycard's own AMaZE tests. Its tiles are 160 px with 16 px margins, so a 300 x 270
    frame has seams at 128 and 256 and short last tiles on both axes. A horizontal grey
    ramp stays grey within 3e-3 inside the bilinear ring; a constant color above
    white (a rebuilt highlight, here 2.0 / 1.0 / 1.5) survives; and a tile seam is no
    worse than its neighborhood.
*/
    const int w = 300, h = 270;
    for (CfaPattern pat : kPhases) {
        Rgb ramp{w, h, std::vector<float>(static_cast<size_t>(w) * h * 3)};
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c) ramp.d[(static_cast<size_t>(y) * w + x) * 3 + c] =
                    float(x) / float(w - 1);
        const Rgb out = Run(MosaicFromRgb(ramp, pat), Demosaic::Amaze);
        double worst = 0.0;
        for (int y = 3; y < h - 3; ++y)
            for (int x = 3; x < w - 3; ++x)
                for (int c = 0; c < 3; ++c)
                    worst = std::max(worst, double(std::fabs(out.at(x, y, c)
                                                             - float(x) / float(w - 1))));
        QVERIFY2(worst < 3e-3, qPrintable(QString("pattern %1: ramp off by %2")
                                              .arg(int(pat)).arg(worst)));
    }

    /* Above white: the plane's ceiling is its largest sample, so nothing clips. */
    {
        RawImage raw;
        raw.width = 64;
        raw.height = 48;
        raw.pattern = CfaPattern::RGGB;
        raw.white = 1000;
        raw.cfa.resize(64 * 48);
        const float want[3] = {2.0f, 1.0f, 1.5f};
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x)
                raw.cfa[y * 64 + x] = static_cast<uint16_t>(
                    std::lround(want[Demosaic::BayerColorAt(raw.pattern, y, x)] * 1000));
        const Rgb out = Run(raw, Demosaic::Amaze);
        for (int c = 0; c < 3; ++c)
            QVERIFY2(std::fabs(out.at(30, 24, c) - want[c]) < 1e-3f,
                     qPrintable(QString("channel %1 got %2").arg(c).arg(out.at(30, 24, c))));
    }

    /* No seam at x = 128, the first interior boundary. */
    const Rgb img = SmoothScene(w, h);
    const Rgb out = Run(MosaicFromRgb(img, CfaPattern::RGGB), Demosaic::Amaze);
    double seam = 0, away = 0;
    for (int y = 4; y < h - 4; ++y)
        for (int c = 0; c < 3; ++c) {
            seam += std::fabs(out.at(127, y, c) - img.at(127, y, c))
                    + std::fabs(out.at(128, y, c) - img.at(128, y, c));
            away += std::fabs(out.at(60, y, c) - img.at(60, y, c))
                    + std::fabs(out.at(61, y, c) - img.at(61, y, c));
        }
    QVERIFY2(seam <= away * 2.0 + 1e-3,
             qPrintable(QString("seam %1 away %2").arg(seam).arg(away)));
}

void TestDemosaic::resultIsIndependentOfThreadCount()
{
    /* 300x270: AHD tiles of 128 leave partial tiles on both axes, so seams, edges and
       corners are all exercised; the single-threaded run is the reference. */
    const RawImage raw = MosaicFromRgb(EdgyScene(300, 270), CfaPattern::GBRG);
    const int saved = cv::getNumThreads();
    for (auto a : { Demosaic::Ppg, Demosaic::Ahd, Demosaic::Rcd, Demosaic::Vng4,
                    Demosaic::Dual, Demosaic::Amaze, Demosaic::DualAmaze }) {
        cv::setNumThreads(1);
        const Rgb one = Run(raw, a);
        cv::setNumThreads(saved);
        const Rgb many = Run(raw, a);
        QCOMPARE(many.d.size(), one.d.size());
        QVERIFY2(std::memcmp(many.d.data(), one.d.data(), one.d.size() * sizeof(float)) == 0,
                 qPrintable(QString("algo %1 differs across thread counts").arg(int(a))));
    }
    cv::setNumThreads(saved);

    /* No seam: a tile boundary (x = 128) is no worse than its neighbourhood. */
    const Rgb img = SmoothScene(300, 270);
    const Rgb out = Run(MosaicFromRgb(img, CfaPattern::RGGB), Demosaic::Ahd);
    double seam = 0, away = 0;
    for (int y = 4; y < 266; ++y)
        for (int c = 0; c < 3; ++c) {
            seam += std::fabs(out.at(127, y, c) - img.at(127, y, c)) + std::fabs(out.at(128, y, c) - img.at(128, y, c));
            away += std::fabs(out.at(60, y, c) - img.at(60, y, c)) + std::fabs(out.at(61, y, c) - img.at(61, y, c));
        }
    QVERIFY2(seam <= away * 2.0 + 1e-3, qPrintable(QString("seam %1 away %2").arg(seam).arg(away)));
}

void TestDemosaic::tinyMosaicsFallBackAndStayFinite()
{
    for (auto [w, h] : { std::pair{1, 1}, std::pair{2, 2}, std::pair{3, 5}, std::pair{5, 3},
                         std::pair{1, 7}, std::pair{4, 4} }) {
        const RawImage raw = MosaicFromRgb(Filled(w, h, 0.5f, 0.5f, 0.5f), CfaPattern::RGGB);
        for (auto a : kAlgos) {
            const Rgb out = Run(raw, a);
            QCOMPARE(out.d.size(), static_cast<size_t>(w) * h * 3);
            for (float v : out.d) QVERIFY(std::isfinite(v));
        }
    }
}

void TestDemosaic::abortStopsTheRun()
{
    const RawImage raw = MosaicFromRgb(SmoothScene(256, 256), CfaPattern::RGGB);
    QAtomicInt abort(1);
    for (auto a : kAlgos) {
        std::vector<float> rgb;
        Demosaic dm;
        QVERIFY(!dm.Run(raw, rgb, a, &abort));
    }
}

void TestDemosaic::xtransConstantColorIsExactAtEveryOffset()
{
    const Rgb img = Filled(31, 23, 0.3f, 0.55f, 0.8f);
    float want[3];
    for (int c = 0; c < 3; ++c) want[c] = std::lround(img.d[c] * kWhite) / float(kWhite);
    for (int s = 0; s < 6; ++s) {
        const RawImage raw = XTransFromRgb(img, s, (s * 5) % 6);
        for (auto a : kAlgos) {
            const Rgb out = Run(raw, a);
            QCOMPARE(out.d.size(), img.d.size());
            for (size_t i = 0; i < out.d.size(); ++i)
                QVERIFY2(std::fabs(out.d[i] - want[i % 3]) < 1e-5f,
                         qPrintable(QString("shift %1 algo %2 pixel %3").arg(s).arg(int(a)).arg(i / 3)));
        }
    }
}

void TestDemosaic::xtransKnownSamplesArePreserved()
{
    const RawImage raw = XTransFromRgb(EdgyScene(42, 36), 2, 3);
    for (auto a : kAlgos) {
        const Rgb out = Run(raw, a);
        for (int y = 0; y < 36; ++y)
            for (int x = 0; x < 42; ++x) {
                const int c = raw.xtrans[y % 6][x % 6];
                QVERIFY(std::fabs(out.at(x, y, c) - raw.cfa[y * 42 + x] / float(kWhite)) < 1e-6f);
            }
    }
}

void TestDemosaic::xtransDirectionalBeatsTheWindow()
{
    /* Edges are the point: directional must clearly win there. On a smooth gradient the
       5x5 average is already nearly exact (as Bilinear is on smooth Bayer), so both just
       have to stay far below visible error. */
    const Rgb edgy = EdgyScene(96, 84), smooth = SmoothScene(96, 84);
    const double ew = Psnr(edgy, Run(XTransFromRgb(edgy), Demosaic::Bilinear), 6);
    const double ed = Psnr(edgy, Run(XTransFromRgb(edgy), Demosaic::Ahd), 6);
    const double sw = Psnr(smooth, Run(XTransFromRgb(smooth), Demosaic::Bilinear), 6);
    const double sd = Psnr(smooth, Run(XTransFromRgb(smooth), Demosaic::Ahd), 6);
    qInfo("x-trans edgy: window %.1f directional %.1f dB; smooth: window %.1f directional %.1f dB",
          ew, ed, sw, sd);
    QVERIFY2(ed > ew + 6.0, "directional should beat the 5x5 window by > 6 dB on edges");
    QVERIFY2(sw > 45.0 && sd > 45.0, "smooth scene error should be invisible");
}

void TestDemosaic::xtransFastPathMatchesTheReference()
{
    /* odd sizes and a shifted pattern, so every phase meets every border */
    for (auto [w, h, sx, sy] : { std::tuple{37, 29, 1, 2}, std::tuple{40, 31, 4, 5}, std::tuple{5, 7, 3, 0} }) {
        RawImage raw = XTransFromRgb(Filled(w, h, 0, 0, 0), sx, sy);
        uint32_t seed = 12345u + w;
        for (auto &v : raw.cfa) {
            seed = seed * 1664525u + 1013904223u;
            v = static_cast<uint16_t>((seed >> 8) % (kWhite + 1));
        }
        const Rgb got = Run(raw, Demosaic::Ahd);
        const std::vector<float> want = XTransReference(raw);
        QCOMPARE(got.d.size(), want.size());
        QVERIFY2(std::memcmp(got.d.data(), want.data(), want.size() * sizeof(float)) == 0,
                 qPrintable(QString("%1x%2 shift %3,%4 differs from the reference").arg(w).arg(h).arg(sx).arg(sy)));
    }
}

void TestDemosaic::xtransIsIndependentOfThreadCountAndTinyIsFinite()
{
    const RawImage raw = XTransFromRgb(EdgyScene(300, 270), 1, 4);
    const int saved = cv::getNumThreads();
    cv::setNumThreads(1);
    const Rgb one = Run(raw, Demosaic::Ahd);
    cv::setNumThreads(saved);
    const Rgb many = Run(raw, Demosaic::Ahd);
    QVERIFY(std::memcmp(many.d.data(), one.d.data(), one.d.size() * sizeof(float)) == 0);

    for (auto [w, h] : { std::pair{1, 1}, std::pair{2, 3}, std::pair{4, 4}, std::pair{7, 5} }) {
        const Rgb out = Run(XTransFromRgb(Filled(w, h, 0.5f, 0.5f, 0.5f)), Demosaic::Ahd);
        QCOMPARE(out.d.size(), static_cast<size_t>(w) * h * 3);
        for (float v : out.d) QVERIFY(std::isfinite(v));
    }
}

void TestDemosaic::throughput()
{
    if (qEnvironmentVariableIsEmpty("WINNOW_DEMOSAIC_BENCH"))
        QSKIP("set WINNOW_DEMOSAIC_BENCH=1 to measure 24 MP throughput");
    const RawImage raw = MosaicFromRgb(SmoothScene(6000, 4000), CfaPattern::RGGB);
    for (auto a : kAlgos) {
        std::vector<float> rgb;
        Demosaic dm;
        QElapsedTimer t;
        t.start();
        QVERIFY(dm.Run(raw, rgb, a));
        const double ms = t.nsecsElapsed() / 1e6;
        qInfo("algo %d: %.0f ms for 24 MP (%.1f MP/s)", int(a), ms, 24000.0 / ms);
    }
    const RawImage xt = XTransFromRgb(SmoothScene(6000, 4000));
    for (auto a : { Demosaic::Bilinear, Demosaic::Ahd }) {
        std::vector<float> rgb;
        Demosaic dm;
        QElapsedTimer t;
        t.start();
        QVERIFY(dm.Run(xt, rgb, a));
        qInfo("x-trans %s: %.0f ms for 24 MP", a == Demosaic::Bilinear ? "window" : "directional",
              t.nsecsElapsed() / 1e6);
    }
}

QTEST_GUILESS_MAIN(TestDemosaic)
#include "tst_demosaic.moc"
