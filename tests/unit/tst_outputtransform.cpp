/*
    OutputTransform::ToImage -- the float -> 8-bit pack, and the transfer LUT that
    replaced its per-pixel pow.

    WHY THIS TEST EXISTS. The sRGB path is a TABLE plus linear interpolation, not the
    exact maths: it was ~90% of an interactive Develop tick (35 ms of 38 ms on a 5.9 MP
    proxy) and the table is ~4.8x faster. That trade is deliberate but it is also silent
    -- nothing on screen would show the table drifting -- so the bound it was accepted
    under is asserted here rather than left as a comment: every output byte within 1 of
    the exact computation, and only a hair of them off at all.

    The reference below re-implements the exact chain independently of the code under
    test, so a change to either side has to be made twice to pass. The one stage it
    borrows is a scene's gamut finish, the Oklab gamut op (Develop/gamutop.h), which is
    held to its own property tests in tst_gamutop.
*/
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <vector>
#include "Develop/gamutop.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimage.h"
#include "Develop/colorspace.h"

namespace {

float Clamp01Ref(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/* Linear -> sRGB transfer (IEC 61966-2-1). */
float SrgbGammaRef(float v)
{
    v = Clamp01Ref(v);
    return v <= 0.0031308f ? 12.92f * v
                           : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
}

/* The refitted ACES (Narkowicz) rational, lift + toe (2026-10-04); scene-referred only. */
float BaselineToneRef(float v)
{
    /* kBaselineExposure, stated INDEPENDENTLY rather than included, so this reference
       checks the pipeline instead of borrowing the number it is meant to verify. It has
       to be updated by hand when the production constant moves -- which is the point: the
       byte-exactness tests below fail loudly until someone does. */
    v *= 2.869f;
    if (v < 0.0f) v = 0.0f;
    const float a = 2.51f, b = 0.2166f, c = 2.43f, d = 0.59f, e = 1.0550f;
    return Clamp01Ref((v * (a * v + b)) / (v * (c * v + d) + e));
}

int ExactByte(float v, bool sceneReferred)
{
    return int(std::lround(SrgbGammaRef(sceneReferred ? BaselineToneRef(v)
                                                      : Clamp01Ref(v)) * 255.0f));
}

/* A scene's gamut finish (OutputTransform's GamutOpFor): the Oklab gamut op from the
   working space (linear sRGB here, WorkingImage's default) into the output's linear
   primaries, m (row-major; null = the identity), scene thresholds, clamped. */
void GamutOpRef(const float *m, float v[3])
{
    GamutOp::M3 m3{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            m3.m[i][j] = m ? m[i * 3 + j] : (i == j ? 1.0f : 0.0f);
    GamutOp::Op op;
    if (!op.Init(m3, ColorSpaceMath::ColorSpace::LinearSRGB, GamutOp::Params::Scene()))
        return;
    const float c[3] = {v[0], v[1], v[2]};
    op.Apply(c, v);
}

/* One pixel of the exact sRGB chain: per channel for a display-referred picture; for a
   scene, the curve, the gamut op, the transfer. */
void ExactSrgbPixel(const float in[3], bool sceneReferred, int out[3])
{
    if (!sceneReferred) {
        for (int c = 0; c < 3; ++c) out[c] = ExactByte(in[c], false);
        return;
    }
    float v[3];
    for (int c = 0; c < 3; ++c) v[c] = BaselineToneRef(in[c]);
    GamutOpRef(nullptr, v);
    for (int c = 0; c < 3; ++c) out[c] = int(std::lround(SrgbGammaRef(v[c]) * 255.0f));
}

/* sRGB -> Display P3 primaries, in linear. Independently stated here so the reference
   does not borrow the matrix from the code under test. */
const float kSrgbToP3Ref[9] = {
    0.8224620f, 0.1775380f, 0.0000000f,
    0.0331942f, 0.9668058f, 0.0000000f,
    0.0170826f, 0.0723974f, 0.9105199f
};

void RolloffRef(float &r, float &g, float &b)
{
    const float mx = std::max(r, std::max(g, b));
    if (mx <= 1.0f) return;
    const float bleed = mx - 1.0f;
    r = std::min(1.0f, r + bleed);
    g = std::min(1.0f, g + bleed);
    b = std::min(1.0f, b + bleed);
}

/* The exact SPLIT chain: view curve, then the primaries matrix, then the rolloff, then
   the transfer. This is the path any non-sRGB output space takes -- and the path EVERY
   render will take once the working space is wider than the output space. A scene's
   matrix and rolloff are the gamut op instead. curve = false: ViewTransform::None. */
void ExactP3Pixel(const float in[3], bool sceneReferred, int out[3], bool curve = true)
{
    float v[3];
    for (int c = 0; c < 3; ++c)
        v[c] = sceneReferred && curve ? BaselineToneRef(in[c]) : in[c];
    if (sceneReferred) {
        GamutOpRef(kSrgbToP3Ref, v);
        for (int c = 0; c < 3; ++c)
            out[c] = int(std::lround(SrgbGammaRef(v[c]) * 255.0f));
        return;
    }
    const float r = v[0], g = v[1], b = v[2];
    v[0] = kSrgbToP3Ref[0]*r + kSrgbToP3Ref[1]*g + kSrgbToP3Ref[2]*b;
    v[1] = kSrgbToP3Ref[3]*r + kSrgbToP3Ref[4]*g + kSrgbToP3Ref[5]*b;
    v[2] = kSrgbToP3Ref[6]*r + kSrgbToP3Ref[7]*g + kSrgbToP3Ref[8]*b;
    RolloffRef(v[0], v[1], v[2]);
    for (int c = 0; c < 3; ++c)
        out[c] = int(std::lround(SrgbGammaRef(v[c]) * 255.0f));
}

/* A ramp across the whole domain the LUT covers, laid out so consecutive pixels differ
   (the table is indexed per channel, so the three channels sample different points). */
WorkingImage makeRamp(int w, int h, float vMax, bool sceneReferred)
{
    WorkingImage img;
    img.width = w;
    img.height = h;
    img.white = 1.0f;
    img.sceneReferred = sceneReferred;
    img.rgb.resize(size_t(w) * size_t(h) * 3);
    const size_t n = size_t(w) * size_t(h);
    for (size_t i = 0; i < n; ++i) {
        const float t = float(i) / float(n - 1);
        img.rgb[i * 3 + 0] = vMax * t;
        img.rgb[i * 3 + 1] = vMax * (1.0f - t);
        img.rgb[i * 3 + 2] = vMax * std::fabs(0.5f - t) * 2.0f;
    }
    return img;
}

} // namespace

class TestOutputTransform : public QObject
{
    Q_OBJECT

private slots:
    void sceneReferredMatchesExactWithinOne();
    void displayReferredMatchesExactWithinOne();
    void blackAndWhiteAreExact();
    void overRangeSaturatesToWhite();
    void displayReferredOutOfGamutKeepsItsColor();
    void wideGamutSplitPathMatchesExactWithinOne();
    void viewTransformNoneIsPassThrough();
    void filmicDomainCoversSaturation();
    void agxHoldsMidGrey();
    void agxKeepsNeutralsNeutral();
    void agxIsMonotonic();
    void agxDesaturatesHighlightsWithoutHueMarch();
    void filmicHueKeepsNeutralsAndHue();
    void outputBytesAreUnchanged();
    void output16WithinRounding();

private:
    /* Renders `img` and compares every byte with the reference. Returns the worst
       absolute difference; `offBy` counts the bytes that differ at all. */
    static int compare(const WorkingImage &img, qint64 &offBy, qint64 &total);
};

int TestOutputTransform::compare(const WorkingImage &img, qint64 &offBy, qint64 &total)
{
    QImage out;
    OutputTransform t;
    /* Filmic EXPLICITLY: the reference above applies BaselineToneRef to scene-referred
       input, and the parameter's default is the identity (None), not this curve. */
    if (!t.ToImage(img, out, OutputTransform::Space::sRGB,
                   OutputTransform::ViewTransform::Filmic)) return -1;

    int worst = 0;
    offBy = 0;
    total = 0;
    for (int y = 0; y < img.height; ++y) {
        const uchar *line = out.constScanLine(y);
        for (int x = 0; x < img.width; ++x) {
            const size_t o = (size_t(y) * size_t(img.width) + size_t(x)) * 3;
            const float in[3] = {img.rgb[o], img.rgb[o + 1], img.rgb[o + 2]};
            int want[3];
            ExactSrgbPixel(in, img.sceneReferred, want);
            for (int c = 0; c < 3; ++c) {
                const int got = line[x * 3 + c];
                const int d = std::abs(got - want[c]);
                if (d > worst) worst = d;
                if (d) ++offBy;
                ++total;
            }
        }
    }
    return worst;
}

/* RAW (scene-referred): the baseline tone curve runs as a table, then the gamut op on
   the curve's output (no fused table: the op's rail is cross-channel below white). The
   ramp must reach past FilmicTone's saturation (v=2.318) so the table's far end is
   exercised and not just assumed. */
void TestOutputTransform::sceneReferredMatchesExactWithinOne()
{
    const WorkingImage img = makeRamp(512, 384, 6.5f, /*sceneReferred*/true);
    qint64 offBy = 0, total = 0;
    const int worst = compare(img, offBy, total);
    QVERIFY(worst >= 0);                       // render succeeded
    QVERIFY2(worst <= 1, qPrintable(QString("worst delta %1").arg(worst)));
    /* The bound the table was accepted under; measured ~0.001%, so 0.05% is loose enough
       to absorb platform pow differences and tight enough to catch a real drift. */
    QVERIFY2(offBy * 10000 <= total * 5,
             qPrintable(QString("%1 of %2 bytes differ").arg(offBy).arg(total)));
}

/* Display-referred (JPEG/TIFF): no baseline curve, so a channel CAN exceed 1 and the
   cross-channel rolloff takes over. Values stay in range here so the table is exercised;
   the over-range fallback is covered by overRangeSaturatesToWhite. */
void TestOutputTransform::displayReferredMatchesExactWithinOne()
{
    const WorkingImage img = makeRamp(512, 384, 1.0f, /*sceneReferred*/false);
    qint64 offBy = 0, total = 0;
    const int worst = compare(img, offBy, total);
    QVERIFY(worst >= 0);
    QVERIFY2(worst <= 1, qPrintable(QString("worst delta %1").arg(worst)));
    QVERIFY2(offBy * 10000 <= total * 5,
             qPrintable(QString("%1 of %2 bytes differ").arg(offBy).arg(total)));
}

/* The two ends must be EXACT, not merely within one: a black frame that renders as 1, or
   a white one as 254, is visible. Both are the table's clamped edges. */
void TestOutputTransform::blackAndWhiteAreExact()
{
    WorkingImage img;
    img.width = 4;
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = true;
    img.rgb = { 0.0f, 0.0f, 0.0f,        // black
                -1.0f, -1.0f, -1.0f,     // negative: clamps to black
                2.35f, 2.35f, 2.35f,     // the table's last entry (kToneDomainMax)
                1e30f, 1e30f, 1e30f };   // far past it
    QImage out;
    OutputTransform t;
    QVERIFY(t.ToImage(img, out, OutputTransform::Space::sRGB,
                      OutputTransform::ViewTransform::Filmic));
    const uchar *line = out.constScanLine(0);
    QCOMPARE(int(line[0]), 0);
    QCOMPARE(int(line[3]), 0);
    QCOMPARE(int(line[6]), 255);
    QCOMPARE(int(line[9]), 255);
}

/*
    kToneDomainMax MUST REACH FilmicTone's SATURATION, and this is the guard for the trap
    that the domain and the curve's constants are coupled.

    The transfer LUT covers 0..kToneDomainMax and clamps to its last entry above that,
    which is only correct where the curve has ALREADY carried to white. Change the
    constants so the curve saturates later without raising the domain and the table ends
    early, and the symptom is specific: the last entry is no longer white, so EVERY value
    above it renders as the same almost-white byte and the image never reaches 255.

    So the assertions are a pair: a value just short of saturation must still be SHORT of
    white (2.0 renders 254 -- the curve has further to go), and a value past saturation
    must be EXACTLY white. NOT strict rise throughout: 8-bit quantisation flattens the last
    stretch (255 from v~2.1, before the true saturation at v = 6.650 / 2.869 = 2.318).
*/
void TestOutputTransform::filmicDomainCoversSaturation()
{
    const std::vector<float> vs = {0.5f, 1.0f, 1.5f, 1.8f, 2.0f, 2.1f,
                                   2.2f, 2.318f, 2.35f, 3.5f, 100.0f};
    WorkingImage img;
    img.width = int(vs.size());
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = true;
    for (float v : vs) { img.rgb.push_back(v); img.rgb.push_back(v); img.rgb.push_back(v); }

    QImage out;
    OutputTransform t;
    QVERIFY(t.ToImage(img, out, OutputTransform::Space::sRGB,
                      OutputTransform::ViewTransform::Filmic));
    const uchar *line = out.constScanLine(0);

    for (size_t i = 1; i < vs.size(); ++i) {
        const int prev = line[(i - 1) * 3], got = line[i * 3];
        QVERIFY2(got >= prev,
                 qPrintable(QString("v=%1 rendered %2, below v=%3's %4")
                                .arg(vs[i]).arg(got).arg(vs[i - 1]).arg(prev)));
    }

    /* Just short of saturation the curve must still have somewhere to go. */
    const int at20 = line[4 * 3];
    QVERIFY2(at20 == 254, qPrintable(QString("v=2.0 rendered %1, expected 254 -- the curve "
                                             "and the domain have drifted apart").arg(at20)));

    /* And past saturation it is exactly white, so the clamp above the table stays exact.
       This is the assertion a too-small domain fails: it pins below 255 forever. */
    QCOMPARE(int(line[7 * 3]), 255);                    // v = 2.318, the saturation point
    QCOMPARE(int(line[(vs.size() - 1) * 3]), 255);      // v = 100, far past the table
}

/* Display-referred over-range takes the exact branch, not the table. Luminance over 1
   can only be white (DisplayGamutClip; the bleed gave the same). */
void TestOutputTransform::overRangeSaturatesToWhite()
{
    WorkingImage img;
    img.width = 1;
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = false;
    img.rgb = { 0.5f, 2.0f, 0.25f };     // green over range, luminance 1.55
    QImage out;
    OutputTransform t;
    QVERIFY(t.ToImage(img, out));
    const uchar *line = out.constScanLine(0);
    QCOMPARE(int(line[1]), 255);
    QVERIFY(int(line[0]) == 255);
    QVERIFY(int(line[2]) == 255);
}

/*
    A display-referred color OUTSIDE the output gamut but not over-bright keeps its color
    (DisplayGamutClip, 2026-11-12). The bleed lifted it toward white: Lightroom's export
    of a pink dress pushed +1.75 EV reads G 149 where the bleed rendered 194. Luminance is
    held and the color pulled toward its grey only as far as fits, so the over-range
    channel lands at 255, the others stay well below it, and the luminance is unchanged.
*/
void TestOutputTransform::displayReferredOutOfGamutKeepsItsColor()
{
    WorkingImage img;
    img.width = 2;
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = false;
    img.space = ColorSpaceMath::ColorSpace::LinearSRGB;   // output primaries = these
    /* A hot pink (red over range, luminance 0.37) and a cyan with a negative red. */
    img.rgb = { 1.3f, 0.06f, 0.45f,   -0.08f, 0.6f, 0.55f };
    QImage out;
    OutputTransform t;
    QVERIFY(t.ToImage(img, out));
    const uchar *line = out.constScanLine(0);
    auto lin = [](int level) {
        const float d = level / 255.0f;
        return d <= 0.04045f ? d / 12.92f : std::pow((d + 0.055f) / 1.055f, 2.4f);
    };
    auto luma = [&](const uchar *p) {
        return 0.2126f * lin(p[0]) + 0.7152f * lin(p[1]) + 0.0722f * lin(p[2]);
    };
    QCOMPARE(int(line[0]), 255);
    QVERIFY2(line[1] < 140 && line[2] < 210,
             qPrintable(QString("the pink washed out toward white: %1 %2 %3")
                        .arg(line[0]).arg(line[1]).arg(line[2])));
    const float yPink = 0.2126f * 1.3f + 0.7152f * 0.06f + 0.0722f * 0.45f;
    QVERIFY2(std::abs(luma(line) - yPink) < 0.01f,
             qPrintable(QString("pink luminance %1, was %2").arg(luma(line)).arg(yPink)));
    const uchar *cyan = line + 3;
    QCOMPARE(int(cyan[0]), 0);
    QVERIFY2(cyan[1] > cyan[2] && cyan[2] > 150,
             qPrintable(QString("the cyan lost its hue: %1 %2 %3")
                        .arg(cyan[0]).arg(cyan[1]).arg(cyan[2])));
    const float yCyan = 0.2126f * -0.08f + 0.7152f * 0.6f + 0.0722f * 0.55f;
    QVERIFY2(std::abs(luma(cyan) - yCyan) < 0.01f,
             qPrintable(QString("cyan luminance %1, was %2").arg(luma(cyan)).arg(yCyan)));
}

/*
    THE SPLIT PATH: a non-identity primaries matrix sits between the view curve and the
    transfer, so the two cannot fuse into one table. This path used to run exact pow maths
    because it was export-only; it is now driven by two tables (view, then transfer) and
    must hold the same within-one bound the fused path is held to.

    It matters more than "export only" suggests: the moment the working space is wider
    than the output space, EVERY render takes this path.
*/
void TestOutputTransform::wideGamutSplitPathMatchesExactWithinOne()
{
    for (bool sceneReferred : {true, false}) {
        const WorkingImage img = makeRamp(256, 192, sceneReferred ? 6.5f : 1.0f,
                                          sceneReferred);
        QImage out;
        OutputTransform t;
        QVERIFY(t.ToImage(img, out, OutputTransform::Space::DisplayP3,
                          OutputTransform::ViewTransform::Filmic));

        int worst = 0;
        qint64 offBy = 0, total = 0;
        for (int y = 0; y < img.height; ++y) {
            const uchar *line = out.constScanLine(y);
            for (int x = 0; x < img.width; ++x) {
                const size_t o = (size_t(y) * size_t(img.width) + size_t(x)) * 3;
                const float in[3] = {img.rgb[o], img.rgb[o + 1], img.rgb[o + 2]};
                int want[3];
                ExactP3Pixel(in, sceneReferred, want);
                for (int c = 0; c < 3; ++c) {
                    const int d = std::abs(int(line[x * 3 + c]) - want[c]);
                    if (d > worst) worst = d;
                    if (d) ++offBy;
                    ++total;
                }
            }
        }
        QVERIFY2(worst <= 1, qPrintable(QString("P3 sceneReferred=%1 worst delta %2")
                                            .arg(sceneReferred).arg(worst)));
        QVERIFY2(offBy * 100 <= total * 2,
                 qPrintable(QString("P3 sceneReferred=%1: %2 of %3 bytes differ")
                                .arg(sceneReferred).arg(offBy).arg(total)));
    }
}

/*
    ViewTransform::None must be a true pass-through, NOT a tabulated identity. The
    distinction is load-bearing: its table would stop at 1.0, so tabulating it would clamp
    away exactly the over-range values HighlightRolloff exists to redistribute, and a
    brightened highlight would clip flat instead of desaturating.

    Asserted on the split path, where the pass-through and a scene's gamut finish (the
    Oklab gamut op, whose rail rolls an over-white channel toward white) both run.
*/
void TestOutputTransform::viewTransformNoneIsPassThrough()
{
    WorkingImage img;
    img.width = 2;
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = true;              // so None is honoured, not forced
    img.rgb = {0.4f, 0.4f, 0.4f,           // in range
               2.0f, 0.5f, 0.5f};          // well over white: the rolloff must engage

    QImage out;
    OutputTransform t;
    QVERIFY(t.ToImage(img, out, OutputTransform::Space::DisplayP3,
                      OutputTransform::ViewTransform::None));

    const uchar *line = out.constScanLine(0);
    int want0[3], want1[3];
    const float p0[3] = {0.4f, 0.4f, 0.4f};
    const float p1[3] = {2.0f, 0.5f, 0.5f};
    ExactP3Pixel(p0, /*sceneReferred*/true, want0, /*curve*/false);
    ExactP3Pixel(p1, /*sceneReferred*/true, want1, /*curve*/false);
    for (int c = 0; c < 3; ++c) {
        QVERIFY(std::abs(int(line[c]) - want0[c]) <= 1);
        QVERIFY(std::abs(int(line[3 + c]) - want1[c]) <= 1);
    }
    /* The over-range pixel must have bled into the other channels rather than clipping
       one at a time: with 2.0 in red, green and blue are pushed to white too. */
    QVERIFY(int(line[3 + 1]) > int(line[1]));
    QVERIFY(int(line[3 + 2]) > int(line[2]));
}

/*
    AgX INVARIANTS.

    AgX's sigmoid here is OURS, not a port (see outputtransform.cpp), so there is no
    reference render to diff against. What can be pinned is the set of properties the
    transform is chosen FOR -- and those are the things a future tweak to the sigmoid or
    the pivot could silently break.
*/

/* Render one linear RGB triple through a 1x1 image and hand back the 8-bit result. */
static void renderOne(const float in[3], OutputTransform::ViewTransform vt, int out[3])
{
    WorkingImage img;
    img.width = 1;
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = true;
    img.rgb = {in[0], in[1], in[2]};
    QImage q;
    OutputTransform t;
    QVERIFY(t.ToImage(img, q, OutputTransform::Space::sRGB, vt));
    const uchar *line = q.constScanLine(0);
    for (int c = 0; c < 3; ++c) out[c] = int(line[c]);
}

/* Same, at 16 bits. ToImage16 runs the EXACT maths rather than the 8-bit table, so this
   is the probe for anything whose error is smaller than one part in 255 -- which both of
   the properties below are. */
static void renderOne16(const float in[3], OutputTransform::ViewTransform vt, int out[3],
                        ColorSpaceMath::ColorSpace from = ColorSpaceMath::ColorSpace::LinearSRGB)
{
    WorkingImage img;
    img.width = 1;
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = true;
    img.space = from;
    img.rgb = {in[0], in[1], in[2]};
    QImage q;
    OutputTransform t;
    QVERIFY(t.ToImage16(img, q, OutputTransform::Space::sRGB, vt));
    const quint16 *line = reinterpret_cast<const quint16*>(q.constScanLine(0));
    for (int c = 0; c < 3; ++c) out[c] = int(line[c]);
}

/*
    18% scene grey must render as 18% display grey. This is the one number that anchors
    everything the user does: if the pivot drifts, every exposure value they have dialled
    changes meaning, and the transform stops being comparable with Filmic at all.
    CHECKED AT 16 BITS. At 8 bits a wrong pivot lands one level away and slips through a
    within-one tolerance -- measured: mis-deriving the pivot as 0.18^(1/2.4) put mid grey
    at 119 instead of 118 and an 8-bit assertion did not notice. At 16 bits the same error
    is ~279 levels, so the tolerance below is loose enough for LUT-free float rounding and
    still an order of magnitude tighter than any real drift.
*/
void TestOutputTransform::agxHoldsMidGrey()
{
    const float grey[3] = {0.18f, 0.18f, 0.18f};
    const int want = int(std::lround(SrgbGammaRef(0.18f) * 65535.0f));
    int got[3];
    renderOne16(grey, OutputTransform::ViewTransform::AgX, got);
    for (int c = 0; c < 3; ++c)
        QVERIFY2(std::abs(got[c] - want) <= 64,
                 qPrintable(QString("mid grey ch %1 = %2, want %3 (+/-64)")
                                .arg(c).arg(got[c]).arg(want)));

    /* Same anchor in the production configuration (working-space source -> sRGB): the
       extra primaries matrix must not move mid grey, or the pivot is only right for
       images that happen to arrive already in sRGB. */
    int prod[3];
    renderOne16(grey, OutputTransform::ViewTransform::AgX, prod, ColorSpaceMath::kWorking);
    for (int c = 0; c < 3; ++c)
        QVERIFY2(std::abs(prod[c] - want) <= 64,
                 qPrintable(QString("mid grey from kWorking ch %1 = %2, want %3")
                                .arg(c).arg(prod[c]).arg(want)));
}

/*
    A neutral in must be a neutral out, at every level. The inset/outset pair is a change
    of primaries, and a matrix whose rows do not sum to 1 tints greys -- which no white
    balance can then remove. The published inset is rounded, so the code normalises it.

    CHECKED AT 16 BITS, and this is not fussiness: the un-normalised rows are off by only
    1.4e-4, which is 0.04 of an 8-bit level -- an 8-bit assertion cannot see it at all
    (measured: skipping the normalisation passed an 8-bit version of this test). At 16
    bits the same tint is ~2 levels of channel spread, so the bound is 1.
*/
void TestOutputTransform::agxKeepsNeutralsNeutral()
{
    for (float v : {0.02f, 0.09f, 0.18f, 0.5f, 1.0f, 4.0f, 16.0f}) {
        const float grey[3] = {v, v, v};
        int got[3];
        renderOne16(grey, OutputTransform::ViewTransform::AgX, got);
        QVERIFY2(std::abs(got[0] - got[1]) <= 1 && std::abs(got[1] - got[2]) <= 1,
                 qPrintable(QString("grey %1 rendered (%2,%3,%4) at 16-bit")
                                .arg(v).arg(got[0]).arg(got[1]).arg(got[2])));

        /* And in the PRODUCTION configuration: a working-space source rendered to sRGB.
           Once the working space is wider than the output space this is the path every
           render takes, and it carries an extra primaries matrix that the sRGB-source
           case above does not. Both spaces are D65 with rows summing to 1, so a neutral
           must survive the conversion exactly. */
        int prod[3];
        renderOne16(grey, OutputTransform::ViewTransform::AgX, prod, ColorSpaceMath::kWorking);
        QVERIFY2(std::abs(prod[0] - prod[1]) <= 1 && std::abs(prod[1] - prod[2]) <= 1,
                 qPrintable(QString("grey %1 from kWorking rendered (%2,%3,%4)")
                                .arg(v).arg(prod[0]).arg(prod[1]).arg(prod[2])));
    }
}

/* A tone curve that is not monotonic has a locally INVERTED tone -- a bright band inside
   a shadow ramp. Checked across the whole 16.5-stop window the transform covers. */
void TestOutputTransform::agxIsMonotonic()
{
    int prev = -1;
    for (int i = 0; i <= 400; ++i) {
        const float v = std::pow(2.0f, -12.5f + 16.6f * float(i) / 400.0f);
        const float grey[3] = {v, v, v};
        int got[3];
        renderOne(grey, OutputTransform::ViewTransform::AgX, got);
        QVERIFY2(got[0] >= prev, qPrintable(QString("non-monotonic at v=%1: %2 after %3")
                                                .arg(v).arg(got[0]).arg(prev)));
        prev = got[0];
    }
}

/*
    THE POINT OF AgX. A saturated color driven up in exposure must desaturate toward
    WHITE, with its other two channels rising together. Per-channel filmic instead pins
    the hot channel and leaves the others behind, which is the hue march (saturated red ->
    orange) AgX exists to avoid.

    Asserted two ways: the off-channels must climb steadily with exposure, and they must
    stay level with EACH OTHER -- a spread between them IS a hue shift.
*/
/*
    STANDARD ROLL-OFF (HUE-PRESERVING) is Filmic's curve applied the DNG SDK way
    (ApplyRGBTone): the brightest and darkest channel take the curve, the middle one is
    interpolated between them. Two properties are what it is FOR, and both are pinned.

    1. NEUTRALS ARE UNTOUCHED. On a grey the three channels are equal, so RGBTone IS the
       per-channel curve: every grey must render exactly as under Standard roll-off.

    2. HUE HOLDS AS A COLOR BRIGHTENS. Measured against a Lightroom render of a snow
       scene, per-channel Filmic turned bright blues 11-19 degrees toward cyan (the
       shoulder compresses blue more than green). A sky blue pushed up three stops must
       drift less than half as far under FilmicHue as under Filmic.
*/
static float hueOf(const int c[3])
{
    const float r = c[0], g = c[1], b = c[2];
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    if (d <= 0.0f) return 0.0f;
    float h = (mx == r) ? std::fmod((g - b) / d, 6.0f)
            : (mx == g) ? (b - r) / d + 2.0f : (r - g) / d + 4.0f;
    h *= 60.0f;
    return h < 0.0f ? h + 360.0f : h;
}

void TestOutputTransform::filmicHueKeepsNeutralsAndHue()
{
    using VT = OutputTransform::ViewTransform;
    for (float g : {0.005f, 0.05f, 0.18f, 0.6f, 1.5f, 3.0f}) {
        const float in[3] = {g, g, g};
        int a[3], b[3];
        renderOne16(in, VT::Filmic, a);
        renderOne16(in, VT::FilmicHue, b);
        for (int c = 0; c < 3; ++c)
            QVERIFY2(std::abs(a[c] - b[c]) <= 64,       // 64 of 65535: table interpolation
                     qPrintable(QString("grey %1: Filmic %2, FilmicHue %3")
                                .arg(g).arg(a[c]).arg(b[c])));
    }

    const float sky[3] = {0.06f, 0.16f, 0.42f};          // linear sRGB, a clear-sky blue
    auto drift = [&](VT vt) {
        int lo[3], hi[3];
        const float dim[3]  = {sky[0] * 0.25f, sky[1] * 0.25f, sky[2] * 0.25f};
        const float hot[3]  = {sky[0] * 2.0f,  sky[1] * 2.0f,  sky[2] * 2.0f};
        renderOne16(dim, vt, lo);
        renderOne16(hot, vt, hi);
        return std::fabs(std::fmod(hueOf(hi) - hueOf(lo) + 540.0f, 360.0f) - 180.0f);
    };
    const float dFilmic = drift(VT::Filmic), dHue = drift(VT::FilmicHue);
    qInfo("sky hue drift over 3 stops: Filmic %.1f deg, FilmicHue %.1f deg", dFilmic, dHue);
    QVERIFY2(dHue < 0.5f * dFilmic,
             qPrintable(QString("FilmicHue drifted %1 deg against Filmic's %2; it must hold "
                                "hue at least twice as well").arg(dHue).arg(dFilmic)));
}

void TestOutputTransform::agxDesaturatesHighlightsWithoutHueMarch()
{
    int prevOff = -1;
    for (float ev : {0.0f, 2.0f, 4.0f, 6.0f}) {
        const float red[3] = {std::pow(2.0f, ev), 0.0f, 0.0f};
        int got[3];
        renderOne(red, OutputTransform::ViewTransform::AgX, got);
        QVERIFY2(got[1] > prevOff,
                 qPrintable(QString("off-channels not rising at %1 EV: (%2,%3,%4)")
                                .arg(ev).arg(got[0]).arg(got[1]).arg(got[2])));
        QVERIFY2(std::abs(got[1] - got[2]) <= 2,
                 qPrintable(QString("hue march at %1 EV: G=%2 B=%3")
                                .arg(ev).arg(got[1]).arg(got[2])));
        prevOff = got[1];
    }

    /* And the contrast with Filmic, which is the reason to offer AgX at all: at high
       exposure the per-channel curve leaves the off-channels far darker. */
    const float hot[3] = {64.0f, 0.0f, 0.0f};
    int agx[3], filmic[3];
    renderOne(hot, OutputTransform::ViewTransform::AgX, agx);
    renderOne(hot, OutputTransform::ViewTransform::Filmic, filmic);
    QVERIFY2(agx[1] > filmic[1] + 20,
             qPrintable(QString("AgX G=%1 vs Filmic G=%2").arg(agx[1]).arg(filmic[1])));
}

/*
    THE REGRESSION GATE for this whole stage: every output byte, hashed.

    Unlike the cases above it asserts no property -- it asserts SAMENESS. This is the
    output stage every image in the app passes through, and the failure it guards is a
    refactor that moves a byte nobody meant to move, which no accuracy bound would catch
    because each individual value is still "within one" of something plausible.

    It earned its place: a film-look LUT stage was built on top of this file and then
    removed again, and these hashes are what proved the no-look path was byte-identical
    before, during and after. Re-capture them ONLY for a deliberate pixel change, and
    follow the rule in notes/Documentation.md ("Changing an Existing Op's Math") --
    capture from the CURRENT build first, confirm they pass, then refactor.

    Covers both 8-bit paths deliberately: sRGB is the fused 1-D-table path, P3 and Adobe
    RGB take the split matrix path. The 16-bit twin cannot be hashed; see
    output16WithinRounding.
*/
static quint64 hashImage(const QImage &q, int bytesPerPixel)
{
    quint64 h = 1469598103934665603ULL;             // FNV-1a
    for (int y = 0; y < q.height(); ++y) {
        const uchar *p = q.constScanLine(y);
        const int n = q.width() * bytesPerPixel;
        for (int i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    }
    return h;
}

void TestOutputTransform::outputBytesAreUnchanged()
{
    struct Case {
        const char *name;
        OutputTransform::Space space;
        OutputTransform::ViewTransform view;
        bool scene;
        float vMax;
        quint64 want;
    };
    /*
        THE THREE scene Filmic HASHES MOVED ON 2026-11-30, deliberately: a scene's output
        finishes through the Oklab gamut op (Develop/gamutop.h) in place of
        HighlightRolloff and the per-channel clamp. "sRGB/None/display" (a display-referred
        file keeps DisplayGamutClip) and "sRGB/AgX/scene" (AgX keeps its own compression)
        did NOT move, which is what proves the op reached scenes under Filmic and nothing
        else.

        THE FOUR Filmic HASHES MOVED AGAIN ON 2026-10-04, deliberately: Standard roll-off
        was refitted (lift + toe; see Develop/outputtransform.cpp). Again "sRGB/None/
        display" and "sRGB/AgX/scene" did NOT move -- the refit reached Filmic only.

        THE FOUR Filmic HASHES MOVED ON 2026-09-17, deliberately: kBaselineExposure went
        from 1.6 to 1.191 (see Develop/outputtransform.cpp for the fit). The other two did
        NOT, and that is the useful half of this regeneration -- "sRGB/None/display" and
        "sRGB/AgX/scene" are byte-identical to before, which is what proves the lift change
        reached Filmic and nothing else. A regeneration that moved all six would have meant
        something broader had changed and nobody noticed.
    */
    const Case cases[] = {
        {"sRGB/None/display",  OutputTransform::Space::sRGB,
         OutputTransform::ViewTransform::None,   false, 1.0f,
         0xdd34c2eff5da0abfULL},
        {"sRGB/Filmic/scene",  OutputTransform::Space::sRGB,
         OutputTransform::ViewTransform::Filmic, true,  4.0f,
         0x739ac0fd5335201bULL},
        {"sRGB/AgX/scene",     OutputTransform::Space::sRGB,
         OutputTransform::ViewTransform::AgX,    true,  4.0f,
         0x1fc31ce2190d435dULL},
        {"P3/Filmic/scene",    OutputTransform::Space::DisplayP3,
         OutputTransform::ViewTransform::Filmic, true,  4.0f,
         0x56d9587bbd51d431ULL},
        {"Adobe/Filmic/scene", OutputTransform::Space::AdobeRGB,
         OutputTransform::ViewTransform::Filmic, true,  4.0f,
         0x5df4e776bc5ca4beULL},
    };
    for (const Case &c : cases) {
        const WorkingImage img = makeRamp(97, 53, c.vMax, c.scene);
        OutputTransform t;
        QImage q;
        QVERIFY2(t.ToImage(img, q, c.space, c.view), c.name);
        const quint64 got = hashImage(q, 3);
        QVERIFY2(got == c.want,
                 qPrintable(QString("%1: output moved (0x%2, expected 0x%3)")
                                .arg(c.name)
                                .arg(got, 16, 16, QLatin1Char('0'))
                                .arg(c.want, 16, 16, QLatin1Char('0'))));
    }
}

/*
    THE 16-BIT TWIN'S REGRESSION GATE: every value against a stored reference, to within
    one step in 65,535.

    It was a hash alongside the 8-bit ones until the first Windows build. ToImage16 runs
    the exact per-pixel maths (pow, exp, matrices) with no table in between, so its last
    bit belongs to the compiler: clang on arm64 fuses multiply-adds, MSVC on x64 calls a
    different libm. Measured 2026-10-25: 20 of 15,423 values one step apart, none further.
    The 8-bit paths quantise those differences away, which is why their hashes hold on
    every platform. A real change to the maths moves values by far more than one step.

    The reference is fixtures/outputtransform/srgb16_filmic_scene.png (16-bit RGB),
    captured on macOS arm64. To re-capture it after a DELIBERATE pixel change, run this
    test with WINNOW_OT_WRITE_REFERENCE=<path to the png> and commit the file; the same
    rule as the hashes applies (notes/Documentation.md, "Changing an Existing Op's Math").
    Re-captured 2026-11-30 for the scene gamut op (the hashes' note above).
*/
void TestOutputTransform::output16WithinRounding()
{
    const WorkingImage img = makeRamp(97, 53, 4.0f, /*sceneReferred*/true);
    OutputTransform t;
    QImage q;
    QVERIFY(t.ToImage16(img, q, OutputTransform::Space::sRGB,
                        OutputTransform::ViewTransform::Filmic));

    const QString capture = qEnvironmentVariable("WINNOW_OT_WRITE_REFERENCE");
    if (!capture.isEmpty()) {
        QVERIFY2(q.save(capture, "PNG"), qPrintable(capture));
        QSKIP("reference written; re-run without WINNOW_OT_WRITE_REFERENCE");
    }

    const QString refPath =
        QFINDTESTDATA("../fixtures/outputtransform/srgb16_filmic_scene.png");
    QVERIFY2(!refPath.isEmpty(), "reference image not found");
    const QImage ref = QImage(refPath).convertToFormat(QImage::Format_RGBX64);
    QCOMPARE(ref.size(), q.size());

    int worst = 0, moved = 0;
    for (int y = 0; y < q.height(); ++y) {
        const quint16 *a = reinterpret_cast<const quint16 *>(q.constScanLine(y));
        const quint16 *b = reinterpret_cast<const quint16 *>(ref.constScanLine(y));
        for (int x = 0; x < q.width(); ++x)
            for (int c = 0; c < 3; ++c) {
                const int d = std::abs(int(a[x * 4 + c]) - int(b[x * 4 + c]));
                if (d) ++moved;
                worst = std::max(worst, d);
            }
    }
    // Zero on the platform the reference came from; reported so a refactor there sees it.
    qInfo("sRGB16/Filmic/scene: %d of %d values differ from the reference, worst %d",
          moved, q.width() * q.height() * 3, worst);
    QVERIFY2(worst <= 1, qPrintable(QString("sRGB16/Filmic/scene: output moved, worst %1 "
                                            "steps").arg(worst)));
}

QTEST_MAIN(TestOutputTransform)
#include "tst_outputtransform.moc"
