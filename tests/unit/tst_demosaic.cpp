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
      o thin dark lines on white stay grey under AHD whatever the camera's balance (on
        unbalanced values they came out teal);
      o the result does not depend on the thread count (AHD runs in independent tiles,
        PPG in independent rows) and tiles join without seams;
      o tiny mosaics and an abort behave;
      o X-Trans: Bilinear gives the 5x5 window, Ppg / Ahd give XTransDirectional, which
        is exact on a constant color at every pattern offset, keeps its samples, beats
        the window on edges, and whose interior fast path matches a plain per-pixel
        reference (reflection at every access) bit for bit;
      o A1 on X-Trans (Markesteijn, what every greycard algorithm gives there): the port
        matches RawTherapee's own code on greycard's golden scene (36 sites, seams and
        border among them, and two sums over the frame), and greycard's tests: flat at
        every phase, a smooth gradient back, a shifted pattern gives the shifted picture,
        highlights over 1 survive, tiny frames; through Demosaic::Run, the balance
        divided back out, its samples kept, sharper than XTransDirectional on edges,
        independent of the thread count;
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
#include "ImageFormats/Raw/demosaicfloat.h"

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

/* greycard's canonical X-Trans (CfaPattern::xtrans(), 0 R 1 G 2 B); kXTrans above is it
   shifted by (2, 2). */
const uint8_t kCanonical[6][6] = {
    {1, 2, 1, 1, 0, 1}, {0, 1, 0, 2, 1, 2}, {1, 2, 1, 1, 0, 1},
    {1, 0, 1, 1, 2, 1}, {2, 1, 2, 0, 1, 0}, {1, 0, 1, 1, 2, 1} };

/* An X-Trans float plane made straight from f(y, x, color), unbalanced, its pattern the
   canonical one shifted by (dx, dy) (greycard's CfaPattern::shifted): the port's input
   as greycard's tests hand it. */
DemosaicFloat::Plane XtPlane(int w, int h, int dx, int dy,
                             const std::function<float(int, int, int)> &f)
{
    DemosaicFloat::Plane p;
    p.W = w;
    p.H = h;
    p.xtrans = true;
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 6; ++x) p.xt[y][x] = kCanonical[(y + dy) % 6][(x + dx) % 6];
    p.s.resize(static_cast<size_t>(w) * h);
    float mx = 1.0f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float v = f(y, x, p.xt[y % 6][x % 6]);
            p.s[static_cast<size_t>(y) * w + x] = v;
            mx = std::max(mx, v);
        }
    p.ceiling = mx;
    return p;
}

std::vector<float> Markesteijn(const DemosaicFloat::Plane &p, int passes)
{
    std::vector<float> out;
    if (!DemosaicFloat::Markesteijn(p, passes, out, nullptr, nullptr, 0, 1000)) out.clear();
    return out;
}

/* Generated by RawTherapee's xtrans_interpolate (YPbPr, homogeneity maps zeroed per
   tile) on GoldenScene: greycard's xtrans_golden.rs at b79fa10a, as (x, y) points. */
const int kGoldenPoints[36][2] = {
    {2, 2}, {2, 63}, {8, 106}, {8, 140}, {9, 140}, {9, 104},
    {10, 10}, {10, 141}, {11, 109}, {11, 106}, {57, 147}, {104, 104},
    {104, 108}, {105, 139}, {105, 2}, {106, 8}, {106, 109}, {107, 108},
    {107, 8}, {108, 141}, {108, 111}, {109, 63}, {109, 10}, {110, 111},
    {110, 139}, {121, 2}, {121, 63}, {158, 106}, {158, 140}, {159, 140},
    {159, 104}, {160, 10}, {160, 141}, {161, 109}, {161, 106}, {167, 147},
};
const float kGoldenOne[36][3] = {
    {0.0029296875f, 0.09667969f, 0.19189453f},
    {0.6855469f, 0.7803955f, 0.8754883f},
    {0.8769531f, 0.72143555f, 0.06542969f},
    {0.43017578f, 0.5253906f, 0.6201172f},
    {0.46020508f, 0.5551758f, 0.64941406f},
    {0.720459f, 0.8154297f, 0.91015625f},
    {0.080078125f, 0.16992188f, 0.26985678f},
    {0.5804036f, 0.70410156f, 0.76920575f},
    {0.22269344f, 0.31769562f, 0.41210938f},
    {0.94628906f, 0.017578125f, 0.0f},
    {0.07389323f, 0.22753906f, 0.26302084f},
    {0.20250893f, 0.2421875f, 0.33727646f},
    {0.5838394f, 0.6778717f, 0.7734375f},
    {0.5016276f, 0.56933594f, 0.69140625f},
    {0.5800781f, 0.6750488f, 0.76953125f},
    {0.75878906f, 0.8543701f, 0.6989746f},
    {0.8925864f, 0.890625f, 0.23189005f},
    {0.73535156f, 0.82990265f, 0.39890003f},
    {0.79003906f, 0.8857422f, 0.47998047f},
    {0.523112f, 0.015625f, 0.045898438f},
    {0.22054863f, 0.21875f, 0.31392735f},
    {0.6594051f, 0.75390625f, 0.8487873f},
    {0.9326172f, 0.0068359375f, 0.12207031f},
    {0.22949219f, 0.3230667f, 0.41781807f},
    {0.7607422f, 0.8548584f, 0.45043945f},
    {0.23754883f, 0.40576172f, 0.5732422f},
    {0.48478317f, 0.57910156f, 0.6847019f},
    {0.7802229f, 0.84291077f, 0.9375f},
    {0.29833984f, 0.3935547f, 0.48828125f},
    {0.37036133f, 0.46533203f, 0.5595703f},
    {0.5761719f, 0.67077637f, 0.765625f},
    {0.2467448f, 0.31347656f, 0.43684897f},
    {0.5657552f, 0.6855469f, 0.7548828f},
    {0.30859375f, 0.40393066f, 0.4970703f},
    {0.94433594f, 0.53930664f, 0.13427734f},
    {0.5222168f, 0.36669922f, 0.2109375f},
};
const float kGoldenThree[36][3] = {
    {0.0029296875f, 0.09667969f, 0.19189453f},
    {0.6855469f, 0.7803955f, 0.8754883f},
    {1.0f, 0.9941406f, 0.06542969f},
    {0.43125212f, 0.5253906f, 0.6198378f},
    {0.4626125f, 0.5563972f, 0.64941406f},
    {0.72412777f, 0.8172989f, 0.91015625f},
    {0.07521119f, 0.16992188f, 0.2647542f},
    {0.6092387f, 0.70410156f, 0.79851454f},
    {0.22269836f, 0.31769562f, 0.41210938f},
    {0.94628906f, 0.017578125f, 0.0f},
    {0.07389323f, 0.22753906f, 0.26302084f},
    {0.20250893f, 0.2421875f, 0.33727646f},
    {0.5838394f, 0.6778717f, 0.7734375f},
    {0.47435665f, 0.56933594f, 0.664196f},
    {0.5800781f, 0.6750488f, 0.76953125f},
    {0.75878906f, 0.8537903f, 0.6987238f},
    {0.8925864f, 0.890625f, 0.23189005f},
    {0.73535156f, 0.82990265f, 0.39890003f},
    {0.7906952f, 0.8857422f, 0.48039818f},
    {0.0f, 0.015625f, 0.0f},
    {0.22054863f, 0.21875f, 0.31392735f},
    {0.6594051f, 0.75390625f, 0.8487873f},
    {0.78681326f, 0.0068359375f, 0.0f},
    {0.22949219f, 0.3230667f, 0.41781807f},
    {0.7607422f, 0.8543167f, 0.48175144f},
    {0.23754883f, 0.40576172f, 0.5732422f},
    {0.48478317f, 0.57910156f, 0.6847019f},
    {0.8547387f, 0.903389f, 0.9375f},
    {0.2987423f, 0.3935547f, 0.48809242f},
    {0.38159275f, 0.4726143f, 0.5595703f},
    {0.58622074f, 0.6771965f, 0.765625f},
    {0.21886349f, 0.31347656f, 0.4076376f},
    {0.5666441f, 0.6855469f, 0.7804696f},
    {0.308136f, 0.4038086f, 0.4970703f},
    {0.94433594f, 0.538887f, 0.068546295f},
    {0.5222168f, 0.36669922f, 0.2109375f},
};
const double kGoldenOneSums[2] = {37752.0213496, 1813313.26449};
const double kGoldenThreeSums[2] = {37781.3648043, 1814277.324};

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
    void ahdKeepsThinGreyLinesGrey();
    void amazeKeepsGreyAndHighlightsAcrossTiles();
    void resultIsIndependentOfThreadCount();
    void tinyMosaicsFallBackAndStayFinite();
    void abortStopsTheRun();
    void xtransConstantColorIsExactAtEveryOffset();
    void xtransKnownSamplesArePreserved();
    void xtransDirectionalBeatsTheWindow();
    void xtransFastPathMatchesTheReference();
    void xtransIsIndependentOfThreadCountAndTinyIsFinite();
    void markesteijnMatchesRawTherapee();
    void markesteijnFlatAndGradientAtEveryPhase();
    void markesteijnShiftedPatternGivesTheShiftedPicture();
    void markesteijnEdgesHighlightsAndTinyFrames();
    void markesteijnThroughRun();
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
    /* Dual WITH the noise model the decode measures (LearnedDenoise::Measure): the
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
    AHD, RCD, VNG4 and Dual run on the mosaic scaled by the as-shot multipliers and divide
    them back out: a constant camera-native color must come back as itself, and every
    photosite keeps its own sample, whatever the balance.
*/
    const Rgb img = Filled(40, 36, 0.21f, 0.47f, 0.33f);
    for (CfaPattern pat : kPhases) {
        RawImage raw = MosaicFromRgb(img, pat);
        raw.camMul[0] = 2.1f; raw.camMul[1] = 1.0f; raw.camMul[2] = 1.6f; raw.camMul[3] = 1.0f;
        float want[3];
        for (int c = 0; c < 3; ++c) want[c] = std::lround(img.d[c] * kWhite) / float(kWhite);
        for (auto a : { Demosaic::Ahd, Demosaic::Rcd, Demosaic::Vng4, Demosaic::Dual,
                        Demosaic::Amaze, Demosaic::DualAmaze }) {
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

void TestDemosaic::ahdKeepsThinGreyLinesGrey()
{
/*
    Thin, nearly horizontal dark lines on white: a backlit kestrel's feathers (2026-12-28).
    The subject is grey, so a camera whose grey is (1/2.33, 1, 1/1.59) must give those
    proportions back everywhere. Stating no balance is what AHD did before, and shows
    the scene does provoke the false color.
*/
    const int w = 200, h = 160;
    const float mul[3] = {2.33f, 1.0f, 1.59f};
    const Rgb img = FromFn(w, h, [&](int x, int y, float *p) {
        const float d = std::fabs(std::remainder(float(y) - 0.12f * float(x), 23.0f));
        const float grey = 0.8f - 0.72f * std::exp(-d * d / (2.0f * 0.9f * 0.9f));
        for (int c = 0; c < 3; ++c) p[c] = grey / mul[c];
    });
    for (CfaPattern pat : kPhases) {
        RawImage raw = MosaicFromRgb(img, pat);
        /* The mean color error, balanced, away from the border. */
        auto cast = [&](const Rgb &out) {
            double sum = 0.0;
            for (int y = 8; y < h - 8; ++y)
                for (int x = 8; x < w - 8; ++x) {
                    const float g = out.at(x, y, 1);
                    sum += std::fabs(out.at(x, y, 0) * mul[0] - g)
                           + std::fabs(out.at(x, y, 2) * mul[2] - g);
                }
            return sum / double((w - 16) * (h - 16));
        };
        for (float &v : raw.camMul) v = 1.0f;
        const double unbalanced = cast(Run(raw, Demosaic::Ahd));
        raw.camMul[0] = mul[0];
        raw.camMul[2] = mul[2];
        const double balanced = cast(Run(raw, Demosaic::Ahd));
        qInfo("pattern %d: cast %.4f unbalanced, %.4f balanced", int(pat), unbalanced,
              balanced);
        QVERIFY2(balanced < 0.25 * unbalanced,
                 qPrintable(QString("pattern %1: cast %2 balanced, %3 unbalanced")
                                .arg(int(pat)).arg(balanced).arg(unbalanced)));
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

void TestDemosaic::markesteijnMatchesRawTherapee()
{
/*
    greycard's golden scene: ramps folded into steps, a hard edge at column 120, every
    value an exact binary fraction; 170 x 150 is four tiles, the pattern off its origin.
    Sampled sites (the tiles' seams and the frame's border among them) to 1e-6, and two
    sums over every site but the frame's corners, where the border's fallback departs
    from RawTherapee on purpose.
*/
    const int w = 170, h = 150;
    const DemosaicFloat::Plane p = XtPlane(w, h, 2, 5, [](int y, int x, int c) {
        int n = ((x * x + 3 * y * y) / 7 + (x * y) / 5 + 97 * c) % 1024;
        if (x > 120) n = (n + 300) % 1024;
        return n / 1024.0f;
    });
    auto corner = [&](int x, int y) { return (x < 2 || x >= w - 2) && (y < 2 || y >= h - 2); };
    for (int passes : {1, 3}) {
        const float (*golden)[3] = passes == 1 ? kGoldenOne : kGoldenThree;
        const double *sums = passes == 1 ? kGoldenOneSums : kGoldenThreeSums;
        const std::vector<float> out = Markesteijn(p, passes);
        QCOMPARE(out.size(), static_cast<size_t>(w) * h * 3);
        for (int k = 0; k < 36; ++k) {
            const int x = kGoldenPoints[k][0], y = kGoldenPoints[k][1];
            for (int c = 0; c < 3; ++c) {
                const float got = out[(static_cast<size_t>(y) * w + x) * 3 + c];
                QVERIFY2(std::fabs(got - golden[k][c]) < 1e-6f,
                         qPrintable(QString("%1 pass (%2,%3) channel %4: %5 against %6")
                                        .arg(passes).arg(x).arg(y).arg(c).arg(got)
                                        .arg(golden[k][c])));
            }
        }
        double s1 = 0.0, s2 = 0.0;
        for (size_t i = 0; i < out.size() / 3; ++i) {
            if (corner(int(i % w), int(i / w))) continue;
            for (int c = 0; c < 3; ++c) {
                const double v = out[i * 3 + c];
                s1 += v;
                s2 += v * double((i * 3 + c) % 97);
            }
        }
        QVERIFY2(std::fabs(s1 - sums[0]) < 1e-6 * sums[0],
                 qPrintable(QString("%1 pass sum %2 against %3").arg(passes).arg(s1, 0, 'f', 6)
                                .arg(sums[0], 0, 'f', 6)));
        QVERIFY2(std::fabs(s2 - sums[1]) < 1e-6 * sums[1],
                 qPrintable(QString("%1 pass weighted %2 against %3").arg(passes)
                                .arg(s2, 0, 'f', 4).arg(sums[1], 0, 'f', 4)));
    }
}

void TestDemosaic::markesteijnFlatAndGradientAtEveryPhase()
{
    /* greycard: a flat field stays flat at all 36 phases, border included. */
    const float want[3] = {0.5f, 1.0f, 0.25f};
    for (int passes : {1, 3})
        for (int dy = 0; dy < 6; ++dy)
            for (int dx = 0; dx < 6; ++dx) {
                const int w = 150, h = 130;
                const std::vector<float> out =
                    Markesteijn(XtPlane(w, h, dx, dy, [&](int, int, int c) { return want[c]; }),
                                passes);
                QCOMPARE(out.size(), static_cast<size_t>(w) * h * 3);
                for (size_t i = 0; i < out.size(); ++i)
                    QVERIFY2(std::fabs(out[i] - want[i % 3]) < 1e-5f,
                             qPrintable(QString("%1 pass at %2,%3, pixel %4: %5").arg(passes)
                                            .arg(dx).arg(dy).arg(i / 3).arg(out[i])));
            }

    /* ...and a smooth gradient comes back inside the border to 2e-3, the border (a 3x3
       weighted mean) within a step of the slope. */
    const int w = 200, h = 150;
    auto scene = [&](int y, int x, int c) {
        return 0.1f + 0.6f * x / float(w) + 0.2f * y / float(h) + 0.05f * c;
    };
    for (int passes : {1, 3})
        for (auto [dx, dy] : {std::pair{0, 0}, std::pair{2, 5}, std::pair{4, 1}}) {
            const std::vector<float> out = Markesteijn(XtPlane(w, h, dx, dy, scene), passes);
            const int border = passes > 1 ? 8 : 11;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const bool inner = y >= border && y < h - border && x >= border
                                       && x < w - border;
                    const bool edgeRow = y == 0 || y == h - 1;
                    if (!inner && !edgeRow) continue;
                    for (int c = 0; c < 3; ++c) {
                        const float got = out[(static_cast<size_t>(y) * w + x) * 3 + c];
                        QVERIFY2(std::fabs(got - scene(y, x, c)) < (inner ? 2e-3f : 0.02f),
                                 qPrintable(QString("%1 pass at %2,%3: (%4,%5) channel %6 "
                                                    "%7 want %8").arg(passes).arg(dx).arg(dy)
                                                .arg(x).arg(y).arg(c).arg(got)
                                                .arg(scene(y, x, c))));
                    }
                }
        }
}

void TestDemosaic::markesteijnShiftedPatternGivesTheShiftedPicture()
{
/*
    greycard: a picture mosaicked at one phase and demosaiced is the picture moved, as
    the picture moved and mosaicked at the shifted phase -- the algorithm reads its
    pattern from the crop's origin. On one tile, away from its edges, exactly; where
    tiles meet the answer depends a little on where they fall (as RawTherapee's does),
    under 0.01 on this scene.
*/
    auto scene = [](int y, int x, int c) {
        const float base = 0.4f + 0.3f * std::sin(x * 0.21f + y * 0.13f) * std::cos(y * 0.07f);
        const float k[3] = {0.8f, 1.0f, 0.6f};
        return base * k[c] + 0.05f * c;
    };
    for (auto [w, h, tolerance] : {std::tuple{112, 106, 1e-5f}, std::tuple{170, 150, 1e-2f}})
        for (int passes : {1, 3}) {
            const std::vector<float> whole = Markesteijn(XtPlane(w, h, 0, 0, scene), passes);
            for (int dy = 0; dy < 6; ++dy)
                for (int dx = 0; dx < 6; ++dx) {
                    const int sw = w - dx, sh = h - dy;
                    const std::vector<float> out = Markesteijn(
                        XtPlane(sw, sh, dx, dy,
                                [&](int y, int x, int c) { return scene(y + dy, x + dx, c); }),
                        passes);
                    float worst = 0.0f;
                    for (int y = 20; y < sh - 20; ++y)
                        for (int x = 20; x < sw - 20; ++x)
                            for (int c = 0; c < 3; ++c)
                                worst = std::max(worst, std::fabs(
                                    out[(static_cast<size_t>(y) * sw + x) * 3 + c]
                                    - whole[(static_cast<size_t>(y + dy) * w + x + dx) * 3 + c]));
                    QVERIFY2(worst < tolerance,
                             qPrintable(QString("%1x%2 %3 pass shifted %4,%5: off by %6")
                                            .arg(w).arg(h).arg(passes).arg(dx).arg(dy)
                                            .arg(worst)));
                }
        }
}

void TestDemosaic::markesteijnEdgesHighlightsAndTinyFrames()
{
    /* A hard edge and a bright square on a dark field: finite and in 0..1.6. */
    const int w = 97, h = 61;
    const DemosaicFloat::Plane edge = XtPlane(w, h, 5, 3, [](int y, int x, int c) {
        static const float square[3] = {1.6f, 1.0f, 1.2f}, tint[3] = {1.0f, 0.8f, 0.5f};
        if (y >= 20 && y < 30 && x >= 60 && x < 70) return square[c];
        return (x > 40 ? 0.9f : 0.05f) * tint[c];
    });
    for (int passes : {1, 3})
        for (float v : Markesteijn(edge, passes))
            QVERIFY(std::isfinite(v) && v >= 0.0f && v <= 1.6f);

    /* Highlights over 1 (a rebuilt highlight) survive: the clamp is the largest sample. */
    const float hi[3] = {2.0f, 1.0f, 1.5f};
    const std::vector<float> bright =
        Markesteijn(XtPlane(64, 64, 0, 0, [&](int, int, int c) { return hi[c]; }), 3);
    const float *px = &bright[(32 * 64 + 32) * 3];
    QVERIFY(std::fabs(px[0] - 2.0f) < 1e-4f && std::fabs(px[2] - 1.5f) < 1e-4f);

    /* Tiny frames (all border under 32 a side) stay flat, at every phase. */
    const float want[3] = {0.5f, 1.0f, 0.25f};
    for (auto [tw, th] : {std::pair{1, 1}, std::pair{2, 3}, std::pair{5, 5}, std::pair{6, 6},
                          std::pair{7, 31}, std::pair{31, 40}, std::pair{32, 32},
                          std::pair{40, 33}})
        for (int dy = 0; dy < 6; ++dy)
            for (int dx = 0; dx < 6; ++dx)
                for (int passes : {1, 3}) {
                    const std::vector<float> out = Markesteijn(
                        XtPlane(tw, th, dx, dy, [&](int, int, int c) { return want[c]; }), passes);
                    QCOMPARE(out.size(), static_cast<size_t>(tw) * th * 3);
                    const bool ownOnly = tw < 3 || th < 3;
                    for (size_t i = 0; i < out.size(); ++i) {
                        QVERIFY(std::isfinite(out[i]));
                        QVERIFY2(ownOnly || std::fabs(out[i] - want[i % 3]) < 1e-5f,
                                 qPrintable(QString("%1x%2 at %3,%4 %5 pass").arg(tw).arg(th)
                                                .arg(dx).arg(dy).arg(passes)));
                    }
                }
}

void TestDemosaic::markesteijnThroughRun()
{
/*
    On X-Trans every greycard algorithm is Markesteijn (three passes): through
    Demosaic::Run the as-shot balance is applied and divided back out, so a constant
    camera-native color comes back as itself and each photosite keeps its sample; it is
    sharper than the shipping XTransDirectional on edges; and its bands of tiles give
    the same bits on one thread as on many.
*/
    const Rgb flat = Filled(150, 130, 0.21f, 0.47f, 0.33f);
    float want[3];
    for (int c = 0; c < 3; ++c) want[c] = std::lround(flat.d[c] * kWhite) / float(kWhite);
    for (int s = 0; s < 6; ++s) {
        RawImage raw = XTransFromRgb(flat, s, (s * 5) % 6);
        raw.camMul[0] = 2.1f; raw.camMul[1] = 1.0f; raw.camMul[2] = 1.6f; raw.camMul[3] = 1.0f;
        for (auto a : {Demosaic::Markesteijn1, Demosaic::Markesteijn3, Demosaic::DualAmaze}) {
            const Rgb out = Run(raw, a);
            QCOMPARE(out.d.size(), flat.d.size());
            for (size_t i = 0; i < out.d.size(); ++i)
                QVERIFY2(std::fabs(out.d[i] - want[i % 3]) < 1e-5f,
                         qPrintable(QString("shift %1 %2 pixel %3 got %4").arg(s)
                                        .arg(Demosaic::Name(a)).arg(i / 3).arg(out.d[i])));
        }
    }

    const Rgb edgy = EdgyScene(240, 210);
    RawImage raw = XTransFromRgb(edgy, 1, 4);
    raw.camMul[0] = 1.9f; raw.camMul[1] = 1.0f; raw.camMul[2] = 1.4f; raw.camMul[3] = 1.0f;
    const Rgb dir = Run(raw, Demosaic::Ahd);
    const Rgb m1 = Run(raw, Demosaic::Markesteijn1);
    const Rgb m3 = Run(raw, Demosaic::Markesteijn3);
    for (int y = 0; y < raw.height; ++y)
        for (int x = 0; x < raw.width; ++x) {
            const int c = raw.xtrans[y % 6][x % 6];
            QVERIFY(std::fabs(m3.at(x, y, c) - raw.cfa[size_t(y) * raw.width + x] / float(kWhite))
                    < 1e-5f);
        }
    const double pd = Psnr(edgy, dir, 12), p1 = Psnr(edgy, m1, 12), p3 = Psnr(edgy, m3, 12);
    qInfo("x-trans edgy: directional %.2f, Markesteijn 1-pass %.2f, 3-pass %.2f dB",
          pd, p1, p3);
    QVERIFY2(p3 > pd, "Markesteijn 3-pass should beat XTransDirectional on edges");
    QVERIFY2(p3 >= p1 - 0.1, "three passes should be no softer than one");

    const int saved = cv::getNumThreads();
    cv::setNumThreads(1);
    const Rgb one = Run(raw, Demosaic::Markesteijn3);
    cv::setNumThreads(saved);
    QVERIFY(std::memcmp(m3.d.data(), one.d.data(), one.d.size() * sizeof(float)) == 0);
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
    for (auto a : { Demosaic::Bilinear, Demosaic::Ahd, Demosaic::Markesteijn1,
                    Demosaic::Markesteijn3 }) {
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
