/*
    HighlightOpposed -- ported from greycard (its trial A2), darktable's "inpaint
    opposed" on the mosaic (ImageFormats/Raw/highlightopposed.h).

    The first four are greycard's own tests for its port (highlights.rs), on this port,
    with greycard's bounds: an unclipped mosaic is left alone, a clipped green takes the
    opposed average, a fully clipped neighborhood goes to neutral at the brightest
    channel's clip, and the chrominance offset is measured next to the clipped area.

    The rest pin what Winnow relies on:
      o a hued clip keeps its hue (a blue sky whose green clipped is rebuilt near its
        true green, not left at the clip and not turned neutral);
      o a flat blown sky fills to one value per channel, so nothing for AHD to draw
        colored lines from;
      o no photosite is ever lowered, and unclipped ones are untouched;
      o a camera that saturates below its declared white is still found (MeasureLevels);
      o the headroom rescale keeps every value under 1/white;
      o not Bayer returns -1, so the decode keeps the shipping rebuild;
      o the fade after the demosaic turns a bright white whose second channel clipped
        neutral (opposed alone leaves it pink), makes a blown area's rim the same
        neutral as its inside (no pink contour), keeps a colored pixel with one channel
        just clipped as it is, and leaves unclipped pixels exactly;
      o the result does not depend on the thread count.
*/

#include <QtTest>
#include <cmath>
#include <functional>
#include <opencv2/core.hpp>

#include "ImageFormats/Raw/highlightopposed.h"

using namespace HighlightOpposed;

namespace {

const int kRggb[4] = {0, 1, 1, 2};
inline int ColorAt(int x, int y) { return kRggb[((y & 1) << 1) | (x & 1)]; }

/* A uint16 mosaic holding white-balanced values f(x, y, c), read back through
   k = wb / white -- the convention Sites works in. */
struct Mosaic {
    int W, H;
    float white;
    float wb[3];
    std::vector<uint16_t> cfa;
    float k[3];

    Mosaic(int w, int h, const float g[3], float whiteLevel,
           const std::function<float(int, int, int)> &f)
        : W(w), H(h), white(whiteLevel), cfa(static_cast<size_t>(w) * h)
    {
        for (int c = 0; c < 3; ++c) { wb[c] = g[c]; k[c] = g[c] / white; }
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int c = ColorAt(x, y);
                const float raw = f(x, y, c) / k[c];
                cfa[static_cast<size_t>(y) * W + x] =
                    static_cast<uint16_t>(std::clamp(std::lround(raw), 0L, 65535L));
            }
    }
    float At(size_t i) const {
        const int c = ColorAt(static_cast<int>(i % W), static_cast<int>(i / W));
        return cfa[i] * k[c];
    }
    std::vector<float> Filled(const std::vector<Site> &sites) const {
        std::vector<float> out(cfa.size());
        for (size_t i = 0; i < cfa.size(); ++i) out[i] = At(i);
        for (const Site &s : sites) out[s.index] = s.value;
        return out;
    }
};

/* The same scene as a RawImage in SENSOR terms: true white-balanced color / wb, clipped
   at the sensor's saturation `sat` (share of white). */
RawImage SensorRaw(int W, int H, const float wb[3], uint16_t white, float sat,
                   const std::function<float(int, int, int)> &scene)
{
    RawImage r;
    r.width = W; r.height = H; r.pattern = CfaPattern::RGGB; r.white = white;
    r.cfa.resize(static_cast<size_t>(W) * H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int c = ColorAt(x, y);
            const float s = std::min(scene(x, y, c) / wb[c], sat);
            r.cfa[static_cast<size_t>(y) * W + x] =
                static_cast<uint16_t>(std::lround(s * white));
        }
    return r;
}

} // namespace

class TstHighlightOpposed : public QObject
{
    Q_OBJECT
private slots:
    void unclippedPassesThrough();
    void clippedGreenTakesTheOpposedAverage();
    void fullyClippedGoesNeutralAtTheCeiling();
    void chrominanceMeasuredNextToTheClip();
    void huedClipKeepsItsHue();
    void flatBlownSkyFillsFlat();
    void neverLowersAndLeavesUnclipped();
    void findsALowSaturation();
    void headroomRescaleKeepsValues();
    void notBayerDoesNotApply();
    void sameForAnyThreadCount();
    void fadeTurnsTwoClippedWhiteNeutral();
    void fadeMakesTheBlownRimNeutral();
    void fadeKeepsOneClippedColor();
    void fadeLeavesUnclippedExactly();
};

void TstHighlightOpposed::unclippedPassesThrough()
{
    const float g[3] = {2, 1, 2};
    Mosaic m(30, 30, g, 20000, [](int x, int, int c) {
        return std::array<float, 3>{0.6f, 0.9f, 0.4f}[c] * (0.5f + x / 60.0f);
    });
    const float clips[3] = {2, 1, 2};
    Stats st;
    QVERIFY(Sites(m.cfa.data(), m.W, m.H, kRggb, m.k, clips, st).empty());
    QCOMPARE(st.clipped, size_t(0));
}

void TstHighlightOpposed::clippedGreenTakesTheOpposedAverage()
{
    /* greycard: gains (2, 1, 2), red and blue at 1.2 unclipped, green at its clip of
       1.0; no unclipped green anywhere, so no offset; every green becomes 1.2. */
    const float g[3] = {2, 1, 2};
    Mosaic m(30, 30, g, 20000, [](int, int, int c) { return c == 1 ? 1.0f : 1.2f; });
    const float clips[3] = {2, 1, 2};
    Stats st;
    const auto sites = Sites(m.cfa.data(), m.W, m.H, kRggb, m.k, clips, st);
    QCOMPARE(st.clipped, size_t(450));
    for (int c = 0; c < 3; ++c) QCOMPARE(st.chrominance[c], 0.0f);
    const auto out = m.Filled(sites);
    for (size_t i = 0; i < out.size(); ++i)
        QVERIFY2(std::fabs(out[i] - 1.2f) < 2e-4f, qPrintable(QString::number(out[i])));
}

void TstHighlightOpposed::fullyClippedGoesNeutralAtTheCeiling()
{
    const float g[3] = {2, 1, 4};
    const float clips[3] = {g[0] * kClipMagic, g[1] * kClipMagic, g[2] * kClipMagic};
    for (int n : {30, 4}) {
        Mosaic m(n, n, g, 15000, [&](int, int, int c) { return g[c]; });
        Stats st;
        const auto out = m.Filled(Sites(m.cfa.data(), m.W, m.H, kRggb, m.k, clips, st));
        for (float v : out)
            QVERIFY2(std::fabs(v - 4.0f) < 1e-4f, qPrintable(QString::number(v)));
    }
}

void TstHighlightOpposed::chrominanceMeasuredNextToTheClip()
{
    /* greycard: red and blue ramp; green is red - 0.1 but clips at 1.0 on the right.
       The offset comes out near -0.1 and the rebuilt green follows the ramp. */
    const int w = 120, h = 60;
    auto ramp = [&](int x) { return 0.6f + 0.8f * x / float(w - 1); };
    const float g[3] = {2, 1, 2};
    Mosaic m(w, h, g, 20000, [&](int x, int, int c) {
        return c == 1 ? std::min(ramp(x) - 0.1f, 1.0f) : ramp(x);
    });
    const float clips[3] = {2, 1, 2};
    Stats st;
    const auto out = m.Filled(Sites(m.cfa.data(), w, h, kRggb, m.k, clips, st));
    QVERIFY2(st.votes[1] > kMinVotes, qPrintable(QString::number(st.votes[1])));
    QVERIFY2(std::fabs(st.chrominance[1] + 0.1f) < 0.02f,
             qPrintable(QString::number(st.chrominance[1])));
    for (int y = 10; y < h - 10; ++y)
        for (int x = w - 20; x < w - 5; ++x) {
            if (ColorAt(x, y) != 1) continue;
            const float want = ramp(x) - 0.1f, got = out[static_cast<size_t>(y) * w + x];
            QVERIFY2(std::fabs(got - want) < 0.03f,
                     qPrintable(QString("(%1,%2) got %3 want %4").arg(x).arg(y).arg(got)
                                    .arg(want)));
        }
}

void TstHighlightOpposed::huedClipKeepsItsHue()
{
    /* A blue sky brightening left to right, through the decode's own entry point:
       true white-balanced color t * (0.80, 1.0, 1.30), daylight-like gains, sensor
       clipped at its white. Green (gain 1) clips first; in the band where only green
       clipped, the rebuilt green must be near the truth and the sky stay blue
       (B/G and R/G near the scene's), where the clipped value would read B/G ~1.5+. */
    const int W = 240, H = 80;
    const float wb[3] = {2.2f, 1.0f, 1.7f};
    auto t = [&](int x) { return 0.5f + 1.0f * x / float(W - 1); };
    const float hue[3] = {0.80f, 1.0f, 1.30f};
    RawImage raw = SensorRaw(W, H, wb, 16000, 1.0f,
                             [&](int x, int, int c) { return t(x) * hue[c]; });
    const RawImage before = raw;
    Stats st;
    const int n = Apply(raw, wb, &st);
    QVERIFY(n > 0);
    /* Green clips at t > 0.987, blue at t > 1.29; check the green-only band, away from
       the edges of the frame and of the clip. */
    double sumErr = 0, sumBG = 0;
    int cnt = 0;
    for (int y = 10; y < H - 10; ++y)
        for (int x = 0; x < W; ++x) {
            const float tx = t(x);
            if (tx < 1.05f || tx > 1.22f || ColorAt(x, y) != 1) continue;
            const size_t i = static_cast<size_t>(y) * W + x;
            const float got = raw.cfa[i] / float(raw.white) * wb[1];
            sumErr += std::fabs(got - tx * hue[1]) / (tx * hue[1]);
            const float blue = tx * hue[2];            // its neighbors are unclipped
            sumBG += blue / got;
            ++cnt;
        }
    QVERIFY(cnt > 200);
    const double err = sumErr / cnt, bg = sumBG / cnt;
    QVERIFY2(err < 0.05, qPrintable(QString("mean green error %1").arg(err)));
    QVERIFY2(std::fabs(bg - 1.30) < 0.08, qPrintable(QString("B/G %1").arg(bg)));
    QVERIFY(before.cfa != raw.cfa);
}

void TstHighlightOpposed::flatBlownSkyFillsFlat()
{
    /* A sky blown in every channel over a dim surround: inside, every photosite of a
       color takes ONE value (neutral at the brightest clip), so there is no structure
       for a demosaic to turn into lines. */
    const int W = 120, H = 120;
    const float wb[3] = {2.4f, 1.0f, 1.5f};
    RawImage raw = SensorRaw(W, H, wb, 16000, 1.0f, [&](int x, int y, int c) {
        const bool sky = x > 20 && x < 100 && y > 20 && y < 100;
        return sky ? 10.0f : 0.3f * std::array<float, 3>{1.0f, 1.0f, 1.2f}[c];
    });
    QVERIFY(Apply(raw, wb) > 0);
    uint16_t seen[3] = {0, 0, 0};
    for (int y = 25; y < 95; ++y)
        for (int x = 25; x < 95; ++x) {
            const int c = ColorAt(x, y);
            const uint16_t v = raw.cfa[static_cast<size_t>(y) * W + x];
            if (!seen[c]) seen[c] = v;
            QCOMPARE(v, seen[c]);
        }
    /* ...and that value is neutral at max(wb): white-balanced, every channel 2.4. */
    for (int c = 0; c < 3; ++c)
        QVERIFY(std::fabs(seen[c] / float(raw.white) * wb[c] - 2.4f) < 2e-3f);
}

void TstHighlightOpposed::neverLowersAndLeavesUnclipped()
{
    const int W = 160, H = 90;
    const float wb[3] = {2.0f, 1.0f, 1.6f};
    RawImage raw = SensorRaw(W, H, wb, 16000, 1.0f, [&](int x, int y, int c) {
        const float tex = 0.08f * float((x * 7 + y * 13) % 11) / 10.0f;
        return (0.4f + 1.6f * x / float(W)) * std::array<float, 3>{1.1f, 1.0f, 0.7f}[c]
               + tex;
    });
    const RawImage before = raw;
    QVERIFY(Apply(raw, wb) > 0);
    for (size_t i = 0; i < raw.cfa.size(); ++i) {
        QVERIFY(raw.cfa[i] >= before.cfa[i]);
        const int c = ColorAt(int(i % W), int(i / W));
        const float v = before.cfa[i] / float(before.white) * wb[c];
        if (v < wb[c] * kClipMagic) QCOMPARE(raw.cfa[i], before.cfa[i]);
    }
}

void TstHighlightOpposed::findsALowSaturation()
{
    /* The sensor saturates at 90% of its declared white: without the measured level
       nothing would reach 0.987 of white and the clip would go unrepaired. */
    const int W = 120, H = 60;
    const float wb[3] = {2.0f, 1.0f, 1.6f};
    RawImage raw = SensorRaw(W, H, wb, 16000, 0.90f, [&](int x, int, int c) {
        return (0.5f + 1.2f * x / float(W)) * std::array<float, 3>{0.9f, 1.0f, 1.2f}[c];
    });
    float level[3];
    MeasureLevels(raw, level);
    QVERIFY2(std::fabs(level[1] - 0.90f) < 0.002f, qPrintable(QString::number(level[1])));
    QVERIFY(Apply(raw, wb) > 0);

    /* An unclipped frame keeps the declared white. */
    RawImage dim = SensorRaw(W, H, wb, 16000, 1.0f, [&](int x, int, int) {
        return 0.2f + 0.3f * x / float(W);
    });
    MeasureLevels(dim, level);
    for (float l : level) QCOMPARE(l, 1.0f);
}

void TstHighlightOpposed::headroomRescaleKeepsValues()
{
    /* A 16-bit white: green rebuilt to 2.5x white cannot fit in uint16, so the mosaic
       and its white are scaled together, and every value read through 1/white stays. */
    const int W = 60, H = 60;
    const float wb[3] = {2.5f, 1.0f, 1.6f};
    RawImage raw = SensorRaw(W, H, wb, 60000, 1.0f, [&](int x, int y, int c) {
        const bool sky = x > 15 && x < 45 && y > 15 && y < 45;
        return sky ? 10.0f : 0.3f * std::array<float, 3>{1.0f, 1.0f, 1.0f}[c];
    });
    const RawImage before = raw;
    Stats st;
    QVERIFY(Apply(raw, wb, &st) > 0);
    QVERIFY(st.scale < 1.0f);
    QVERIFY(raw.white < before.white);
    const size_t inG = static_cast<size_t>(30) * W + 31;       // row 30 even, x odd: G
    QCOMPARE(ColorAt(31, 30), 1);
    QVERIFY(std::fabs(raw.cfa[inG] / float(raw.white) - 2.5f) < 2e-3f);
    const size_t out = static_cast<size_t>(2) * W + 2;
    QVERIFY(std::fabs(raw.cfa[out] / float(raw.white)
                      - before.cfa[out] / float(before.white)) < 2.0f / raw.white);
}

void TstHighlightOpposed::notBayerDoesNotApply()
{
    const float wb[3] = {2, 1, 1.5f};
    RawImage raw = SensorRaw(12, 12, wb, 16000, 1.0f, [](int, int, int) { return 5.0f; });
    raw.pattern = CfaPattern::XTrans;
    QCOMPARE(Apply(raw, wb), -1);
    raw.pattern = CfaPattern::RGGB;
    const float bad[3] = {0, 1, 1};
    QCOMPARE(Apply(raw, bad), -1);
}

void TstHighlightOpposed::sameForAnyThreadCount()
{
    const int W = 301, H = 203;
    const float g[3] = {2.1f, 1.0f, 1.7f};
    Mosaic m(W, H, g, 16000, [&](int x, int y, int c) {
        const float r = std::hypot(x - 150.0f, y - 100.0f);
        return std::max(0.2f, 2.6f - r / 40.0f) * std::array<float, 3>{0.9f, 1.0f, 1.1f}[c]
               + 0.02f * float((x * 5 + y * 3) % 7);
    });
    const float clips[3] = {g[0] * kClipMagic, g[1] * kClipMagic, g[2] * kClipMagic};
    const int threads = cv::getNumThreads();
    Stats a, b;
    cv::setNumThreads(1);
    const auto one = Sites(m.cfa.data(), W, H, kRggb, m.k, clips, a);
    cv::setNumThreads(threads);
    const auto many = Sites(m.cfa.data(), W, H, kRggb, m.k, clips, b);
    QVERIFY(!one.empty());
    QCOMPARE(one.size(), many.size());
    for (int c = 0; c < 3; ++c) QCOMPARE(a.chrominance[c], b.chrominance[c]);
    for (size_t i = 0; i < one.size(); ++i) {
        QCOMPARE(one[i].index, many[i].index);
        QCOMPARE(one[i].value, many[i].value);
    }
}

namespace {
const float kFadeWb[3] = {2.2f, 1.0f, 1.7f};
const float kLevels[3] = {1.0f, 1.0f, 1.0f};
float Saturation(const float px[3])
{
    float o[3];
    for (int c = 0; c < 3; ++c) o[c] = px[c] * kFadeWb[c];
    const float hi = std::max({o[0], o[1], o[2]}), lo = std::min({o[0], o[1], o[2]});
    return 1.0f - lo / hi;
}
} // namespace

void TstHighlightOpposed::fadeTurnsTwoClippedWhiteNeutral()
{
    /* A white at 2x the clip: red (gain 2.2) still reads 0.91, green and blue clipped;
       opposed rebuilds them from red and each other's clipped value, (2.0, 1.5, 1.75)
       white-balanced -- pink. */
    float px[3] = {2.0f / kFadeWb[0], 1.5f / kFadeWb[1], 1.75f / kFadeWb[2]};
    const float before = Saturation(px);
    QVERIFY(before > 0.2f);
    QCOMPARE(Fade(px, 1, 1, kFadeWb, kLevels), 1);
    const float after = Saturation(px);
    QVERIFY2(after < 0.06f, qPrintable(QString("saturation %1 -> %2").arg(before).arg(after)));
}

void TstHighlightOpposed::fadeMakesTheBlownRimNeutral()
{
    /* On a blown area's rim every channel is over its clip but not neutral; it goes to
       the neutral opposed fills the inside with (max(wb) x level), so no contour. */
    float px[3] = {2.2f / kFadeWb[0], 1.9f / kFadeWb[1], 1.9f / kFadeWb[2]};
    QCOMPARE(Fade(px, 1, 1, kFadeWb, kLevels), 1);
    for (int c = 0; c < 3; ++c)
        QVERIFY(std::fabs(px[c] * kFadeWb[c] - 2.2f) < 1e-5f);
    /* ...and the inside, already neutral there, is left alone. */
    QCOMPARE(Fade(px, 1, 1, kFadeWb, kLevels), 0);
}

void TstHighlightOpposed::fadeKeepsOneClippedColor()
{
    /* A green leaf highlight: green just clipped, red and blue far below. Opposed's
       color is real here; the fade must not touch it. */
    float px[3] = {0.40f, 1.0f, 0.30f};
    const float want[3] = {px[0], px[1], px[2]};
    QCOMPARE(Fade(px, 1, 1, kFadeWb, kLevels), 0);
    for (int c = 0; c < 3; ++c) QCOMPARE(px[c], want[c]);
}

void TstHighlightOpposed::fadeLeavesUnclippedExactly()
{
    std::vector<float> rgb;
    for (int i = 0; i < 64; ++i)
        for (int c = 0; c < 3; ++c) rgb.push_back(0.01f + 0.95f * float((i * 7 + c * 3) % 64) / 64.0f);
    const std::vector<float> want = rgb;
    QCOMPARE(Fade(rgb.data(), 8, 8, kFadeWb, kLevels), 0);
    QVERIFY(rgb == want);
}

QTEST_GUILESS_MAIN(TstHighlightOpposed)
#include "tst_highlightopposed.moc"
