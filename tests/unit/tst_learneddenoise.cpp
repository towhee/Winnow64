/*
    LearnedDenoise -- Better's raw denoise, ported from greycard
    (ImageFormats/Raw/learneddenoise.h).

    Without a model (always run):
      o the Vst's algebraic inverse undoes its forward transform exactly;
      o the noise estimate recovers a known Poisson-Gaussian model from a mosaic, on all
        four Bayer phases, and a fully clipped mosaic reads silent;
      o the gains move the model as y = g x requires;
      o the tile loop covers every photosite once, at every phase and at sizes that are
        not whole tiles, with the network seeing each tile from an R (an identity
        "network" hands every photosite back in its own channel);
      o the tile check refuses a NaN answer and an answer far from its input, and passes
        an honest one;
      o Better's networks: one Bayer and one X-Trans, listed for everyone, and the
        quality key Faster leaves empty;
      o X-Trans: the planar weights are exact on a plane (a noiseless ramp reads
        silent), the estimate recovers a known model at four phases to greycard's
        tolerances, the canonical offset is found at all 36 phases, the X-Trans tiling
        is whole 48s (1008 + 96, 1200 a side), and the tile loop shows the network every
        sample at the canonical phase, margins (the phase-keeping mirror) included, and
        hands each photosite back in its own channel, at all 36 phases and at sizes that
        are not whole tiles; the check refuses a NaN and a far answer.

    With a model (WINNOW_LEARNED_DENOISE_MODEL names the Bayer network,
    learned_denoise.onnx, WINNOW_LEARNED_DENOISE_XTRANS_MODEL the X-Trans one; skipped
    otherwise, and in a build without ONNX Runtime): the network, run through Winnow's ORT layer on a noisy
    synthetic scene at the session's fixed side (608 packed; 1200 for X-Trans), comes
    back closer to the clean scene than the noisy input was, on the CPU and on the
    platform accelerator, and the two agree.
*/

#include <QtTest>
#include <cmath>
#include <random>

#include "ImageFormats/Raw/learneddenoise.h"
#include "Develop/rawrender.h"
#include "Utilities/modelstore.h"
#include "Utilities/inference/inferencesession.h"

using namespace LearnedDenoise;

namespace {

/* Color of (x, y) for a mosaic whose RGGB origin is (dx, dy). */
int colorAt(int x, int y, int dx, int dy)
{
    const int ry = (y + dy) & 1, rx = (x + dx) & 1;
    return ry == 0 ? (rx == 0 ? 0 : 1) : (rx == 0 ? 1 : 2);
}

/* An X-Trans map: canonical shifted by (dx, dy), as greycard's CfaPattern::shifted. */
struct XMap {
    uint8_t xt[6][6];
    XMap(int dx, int dy)
    {
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 6; ++x) xt[y][x] = kCanonicalXTrans[(y + dy) % 6][(x + dx) % 6];
    }
    int at(int x, int y) const { return xt[y % 6][x % 6]; }
};

/* A clean scene, per channel: a ramp, a few edges and a colored disk. */
float scene(int x, int y, int c, int W, int H)
{
    float v = 0.03f + 0.5f * float(x) / W + 0.15f * float(y) / H;
    if ((x / 37 + y / 53) % 3 == 0) v *= 0.6f;
    const float cx = x - 0.5f * W, cy = y - 0.5f * H;
    if (cx * cx + cy * cy < 0.04f * W * W) v *= (c == 0 ? 1.3f : c == 1 ? 0.8f : 0.5f);
    return std::min(v, 0.95f);
}

std::vector<float> noisyMosaic(int W, int H, int dx, int dy, const NoiseModel &nm,
                               std::vector<float> *clean = nullptr, unsigned seed = 7)
{
    std::mt19937 rng(seed);
    std::normal_distribution<float> n01(0.0f, 1.0f);
    std::vector<float> m(size_t(W) * H);
    if (clean) clean->assign(size_t(W) * H * 3, 0.0f);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int c = colorAt(x, y, dx, dy);
            const float v = scene(x, y, c, W, H);
            const float sd = std::sqrt(nm.a[c] * v + nm.b[c]);
            m[size_t(y) * W + x] = std::clamp(v + sd * n01(rng), 0.0f, 1.0f);
            if (clean)
                for (int k = 0; k < 3; ++k)
                    (*clean)[(size_t(y) * W + x) * 3 + k] = scene(x, y, k, W, H);
        }
    return m;
}

/* An identity network: each photosite's value, read from the plane the tile's RGGB
   packing put it in, goes into that plane's channel only (R, G, G, B), the other two
   left at 0. A tile cut at the wrong phase then hands a photosite back in another
   color's channel, and the own-channel check fails. */
Network identityNet(int *calls)
{
    return [calls](const std::vector<float> &packed, int half, std::vector<float> &rgb) {
        if (calls) ++*calls;
        const int side = half * 2;
        const size_t plane = size_t(side) * side;
        rgb.assign(3 * plane, 0.0f);
        for (int yy = 0; yy < side; ++yy)
            for (int xx = 0; xx < side; ++xx) {
                const int p = ((yy & 1) << 1) | (xx & 1);
                const float v = packed[size_t(p) * half * half + size_t(yy / 2) * half + xx / 2];
                const int c = p == 0 ? 0 : p == 3 ? 2 : 1;
                rgb[c * plane + size_t(yy) * side + xx] = v;
            }
        return true;
    };
}

/* An X-Trans "network" that checks its input and hands it back: every sample of the
   tile, margins included, must read the canonical color at its place (the sample's
   color is coded in its level, read back through the shared Vst), and goes into that
   color's channel only. *bad counts the samples at the wrong phase. */
Network xtransIdentityNet(const Vst &vst, int *calls, int *bad)
{
    return [vst, calls, bad](const std::vector<float> &mosaic, int side,
                             std::vector<float> &rgb) {
        if (calls) ++*calls;
        const size_t plane = size_t(side) * side;
        rgb.assign(3 * plane, 0.0f);
        for (int yy = 0; yy < side; ++yy)
            for (int xx = 0; xx < side; ++xx) {
                const float v = mosaic[size_t(yy) * side + xx];
                const int c = kCanonicalXTrans[yy % 6][xx % 6];
                if (bad && int(vst.inverseClean(v) / 0.2f) != c) ++*bad;
                rgb[c * plane + size_t(yy) * side + xx] = v;
            }
        return true;
    };
}

}   // namespace

class TstLearnedDenoise : public QObject
{
    Q_OBJECT

private slots:
    void vstInverseIsExact()
    {
        for (float a : {0.0f, 1e-4f, 4e-3f})
            for (float b : {1e-8f, 1e-6f, 1e-4f}) {
                const Vst v(a, b);
                for (float x : {0.0f, 1e-4f, 0.01f, 0.18f, 0.9f, 2.5f})
                    QVERIFY2(std::fabs(v.inverseClean(v.forward(x)) - x) <= 1e-5f * (1 + x),
                             qPrintable(QString("a %1 b %2 x %3").arg(a).arg(b).arg(x)));
            }
        /* Unit variance at mid grey: the stabilized step of one sigma is about 1. */
        const Vst v(4e-4f, 1e-6f);
        const float x = 0.18f, sd = std::sqrt(4e-4f * x + 1e-6f);
        QVERIFY(std::fabs((v.forward(x + sd) - v.forward(x)) - 1.0f) < 0.02f);
    }

    void noiseEstimateRecoversTheModel_data()
    {
        QTest::addColumn<int>("dx");
        QTest::addColumn<int>("dy");
        QTest::newRow("RGGB") << 0 << 0;
        QTest::newRow("GRBG") << 1 << 0;
        QTest::newRow("GBRG") << 0 << 1;
        QTest::newRow("BGGR") << 1 << 1;
    }
    void noiseEstimateRecoversTheModel()
    {
        QFETCH(int, dx);
        QFETCH(int, dy);
        const int W = 1200, H = 900;
        NoiseModel truth;
        const float a[3] = {6e-4f, 3e-4f, 9e-4f}, b[3] = {2e-6f, 1e-6f, 4e-6f};
        for (int c = 0; c < 3; ++c) { truth.a[c] = a[c]; truth.b[c] = b[c]; }
        /* A plain ramp (no edges): the estimate's quiet quarter is then all noise. */
        std::mt19937 rng(11);
        std::normal_distribution<float> n01(0.0f, 1.0f);
        std::vector<float> m(size_t(W) * H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int c = colorAt(x, y, dx, dy);
                const float v = 0.01f + 0.8f * float(x) / W;
                m[size_t(y) * W + x] = std::clamp(
                    v + std::sqrt(a[c] * v + b[c]) * n01(rng), 0.0f, 1.0f);
            }
        const NoiseEstimate e = EstimateNoise(m.data(), W, H, dx, dy);
        for (int c = 0; c < 3; ++c) {
            QVERIFY(e.blocks[c] > 1000);
            QVERIFY(e.bins[c] > 10);
            const float sdTrue = std::sqrt(a[c] * 0.18f + b[c]);
            const float sdEst = std::sqrt(e.model.a[c] * 0.18f + e.model.b[c]);
            QVERIFY2(std::fabs(sdEst / sdTrue - 1.0f) < 0.05f,
                     qPrintable(QString("c %1: sigma %2 vs %3 (a %4 b %5)").arg(c)
                                    .arg(sdEst).arg(sdTrue).arg(e.model.a[c])
                                    .arg(e.model.b[c])));
            QVERIFY2(std::fabs(e.model.a[c] / a[c] - 1.0f) < 0.15f,
                     qPrintable(QString("c %1: a %2 vs %3").arg(c).arg(e.model.a[c]).arg(a[c])));
        }
    }

    void clippedMosaicIsSilent()
    {
        const int W = 200, H = 160;
        std::vector<float> m(size_t(W) * H, 1.0f);
        const NoiseEstimate e = EstimateNoise(m.data(), W, H, 0, 0);
        for (int c = 0; c < 3; ++c) {
            QCOMPARE(e.blocks[c], 0);
            QCOMPARE(e.model.a[c], 0.0f);
            QCOMPARE(e.model.b[c], 0.0f);
        }
        /* Too small to hold a block: silent, not a crash. */
        const NoiseEstimate tiny = EstimateNoise(m.data(), 10, 10, 0, 0);
        QCOMPARE(tiny.blocks[1], 0);
    }

    void gainsMoveTheModel()
    {
        NoiseModel nm;
        nm.a[0] = 1e-3f; nm.b[0] = 1e-5f;
        nm.a[2] = 2e-3f; nm.b[2] = 3e-5f;
        const float g[3] = {2.0f, 1.0f, 1.5f};
        const NoiseModel after = nm.afterGains(g);
        QCOMPARE(after.a[0], 2e-3f);
        QCOMPARE(after.b[0], 4e-5f);
        QCOMPARE(after.a[2], 3e-3f);
        QVERIFY(std::fabs(after.b[2] - 6.75e-5f) < 1e-10f);
        /* Variance at y = g x: g^2 (a x + b). */
        const float x = 0.3f, y = g[0] * x;
        QVERIFY(std::fabs((after.a[0] * y + after.b[0]) - g[0] * g[0] * (nm.a[0] * x + nm.b[0]))
                < 1e-9f);
    }

    void tilesCoverEveryPhotositeInItsOwnChannel_data()
    {
        QTest::addColumn<int>("W");
        QTest::addColumn<int>("H");
        QTest::addColumn<int>("dx");
        QTest::addColumn<int>("dy");
        for (int dy = 0; dy < 2; ++dy)
            for (int dx = 0; dx < 2; ++dx) {
                QTest::addRow("150x97 %d%d", dx, dy) << 150 << 97 << dx << dy;
                QTest::addRow("40x40 %d%d", dx, dy) << 40 << 40 << dx << dy;
                QTest::addRow("7x5 %d%d", dx, dy) << 7 << 5 << dx << dy;
            }
    }
    void tilesCoverEveryPhotositeInItsOwnChannel()
    {
        QFETCH(int, W);
        QFETCH(int, H);
        QFETCH(int, dx);
        QFETCH(int, dy);
        std::vector<float> m(size_t(W) * H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                m[size_t(y) * W + x] = 0.001f * (1 + x + 1000 * y % 977) / 100.0f
                                       + 0.1f * colorAt(x, y, dx, dy);
        const Vst vst[3] = {Vst(1e-3f, 1e-6f), Vst(5e-4f, 1e-6f), Vst(2e-3f, 4e-6f)};
        const Tiling tiling{40, 6};
        int calls = 0;
        std::vector<float> out;
        QString why;
        QVERIFY2(RunTiles(m.data(), W, H, dx, dy, vst, tiling, identityNet(&calls), out,
                          nullptr, {}, &why), qPrintable(why));
        QCOMPARE(calls, TileCount(W, H, dx, dy, tiling));
        QCOMPARE(out.size(), size_t(W) * H * 3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int c = colorAt(x, y, dx, dy);
                const float want = m[size_t(y) * W + x];
                const float got = out[(size_t(y) * W + x) * 3 + c];
                QVERIFY2(std::fabs(got - want) <= 1e-5f * (1 + want),
                         qPrintable(QString("(%1, %2) c %3: %4 vs %5")
                                        .arg(x).arg(y).arg(c).arg(got).arg(want)));
            }
    }

    void implausibleTilesAreRefused()
    {
        const int side = 40, margin = 6, half = side / 2;
        std::vector<float> packed(size_t(4) * half * half, 2.0f);
        std::vector<float> rgb;
        identityNet(nullptr)(packed, half, rgb);
        QVERIFY(Implausible(packed, rgb.data(), side, margin).isEmpty());
        std::vector<float> far = rgb;
        for (float &v : far) v += 6.0f;
        QVERIFY(!Implausible(packed, far.data(), side, margin).isEmpty());
        std::vector<float> nan = rgb;
        nan[size_t(side) * 20 + 20] = NAN;
        QVERIFY(!Implausible(packed, nan.data(), side, margin).isEmpty());
        /* A tile failing the check fails the run and says why. */
        Network bad = [](const std::vector<float> &p, int h, std::vector<float> &out) {
            identityNet(nullptr)(p, h, out);
            for (float &v : out) v += 100.0f;
            return true;
        };
        const Vst vst[3] = {Vst(1e-3f, 1e-6f), Vst(1e-3f, 1e-6f), Vst(1e-3f, 1e-6f)};
        std::vector<float> m(100 * 80, 0.2f), out;
        QString why;
        QVERIFY(!RunTiles(m.data(), 100, 80, 0, 0, vst, Tiling{40, 6}, bad, out, nullptr,
                          {}, &why));
        QVERIFY(why.contains("stabilized units"));
    }

    void betterHasOneNetworkPerMosaic()
    {
        /* What choosing Better downloads: the Bayer network, then the X-Trans one, both
           listed for everyone (not trial rows) and pinned to a commit. */
        const QVector<ModelStore::Model> ms = Models();
        QCOMPARE(ms.size(), 2);
        QCOMPARE(int(ms[0]), int(ModelStore::Model::LearnedDenoise));
        QCOMPARE(int(ms[1]), int(ModelStore::Model::LearnedDenoiseXTrans));
        for (ModelStore::Model m : ms) {
            const ModelStore::ModelInfo &mi = ModelStore::info(m);
            QVERIFY2(!mi.trial, mi.fileName);
            QVERIFY2(mi.directUrl && QByteArray(mi.directUrl).contains("/resolve/"),
                     mi.fileName);
        }
        /* The caches file Faster's bases under no key part, so they are what they were
           before Better existed; Better's under one of their own. */
        QVERIFY(RawRender::qualityKey(RawRender::Quality::Faster).isEmpty());
        QVERIFY(!RawRender::qualityKey(RawRender::Quality::Better).isEmpty());
        RawRender::Choice winnow;
        QCOMPARE(winnow.tagWith(RawRender::qualityKey(RawRender::Quality::Faster)),
                 QString("w"));
    }

    void xtransPlanarWeightsAndSilentRamp()
    {
        /* A red site's five reds in its 5x5: weights sum to 1, both moments 0, and the
           residual's gain is greycard's 1.2. */
        const XMap m(0, 0);
        std::vector<std::pair<int, int>> reds;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
                if ((dy || dx) && m.at(4 + dx + 6, 0 + dy + 6) == 0) reds.push_back({dy, dx});
        QCOMPARE(m.at(4, 0), 0);
        QCOMPARE(int(reds.size()), 5);
        std::vector<float> w;
        QVERIFY(PlanarWeights(reds, w));
        double sum = 0, my = 0, mx = 0, sq = 0;
        for (size_t k = 0; k < w.size(); ++k) {
            sum += w[k]; my += w[k] * reds[k].first; mx += w[k] * reds[k].second;
            sq += double(w[k]) * w[k];
        }
        QVERIFY(std::fabs(sum - 1) < 1e-6 && std::fabs(my) < 1e-6 && std::fabs(mx) < 1e-6);
        QVERIFY2(std::fabs(1 + sq - 1.2) < 0.01, qPrintable(QString::number(1 + sq)));
        /* Sites in a line span no plane. */
        QVERIFY(!PlanarWeights({{0, 1}, {0, 2}, {0, -1}}, w));
        QVERIFY(!PlanarWeights({{0, 1}, {1, 0}}, w));
    }

    void xtransNoiseEstimateRecoversTheModel()
    {
        const int W = 512, H = 384;
        const float a[3] = {4e-4f, 2e-4f, 6e-4f}, b[3] = {4e-6f, 2e-6f, 8e-6f};
        std::vector<float> ramp(size_t(W) * H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) ramp[size_t(y) * W + x] = 0.02f + 0.8f * x / float(W);
        for (auto [dx, dy] : {std::pair{0, 0}, std::pair{2, 2}, std::pair{5, 1},
                              std::pair{3, 4}}) {
            const XMap m(dx, dy);
            /* A plane is exact under the weights: a noiseless ramp reads silent. */
            const NoiseEstimate clean = EstimateNoiseXTrans(ramp.data(), W, H, m.xt);
            for (int c = 0; c < 3; ++c)
                QVERIFY2(std::sqrt(clean.model.a[c] * 0.18f + clean.model.b[c]) < 1e-5f,
                         qPrintable(QString("(%1, %2) c %3").arg(dx).arg(dy).arg(c)));
            std::mt19937 rng(7 + dx);
            std::normal_distribution<float> n01(0.0f, 1.0f);
            std::vector<float> cfa(ramp.size());
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const int c = m.at(x, y);
                    const float v = ramp[size_t(y) * W + x];
                    cfa[size_t(y) * W + x] = std::max(v + n01(rng) * std::sqrt(a[c] * v + b[c]),
                                                      0.0f);
                }
            const NoiseEstimate e = EstimateNoiseXTrans(cfa.data(), W, H, m.xt);
            /* greycard's tolerances: red and blue are two sites in nine, so the
               intercept scatters more at the bottom of the ramp. */
            for (int c = 0; c < 3; ++c) {
                QVERIFY(e.bins[c] >= 8);
                for (auto [level, within] : {std::pair{0.02f, 0.25f}, std::pair{0.1f, 0.12f},
                                             std::pair{0.3f, 0.12f}, std::pair{0.7f, 0.12f}}) {
                    const float got = std::sqrt(e.model.a[c] * level + e.model.b[c]);
                    const float want = std::sqrt(a[c] * level + b[c]);
                    QVERIFY2(std::fabs(got / want - 1.0f) < within,
                             qPrintable(QString("(%1, %2) c %3 at %4: sigma %5 vs %6")
                                            .arg(dx).arg(dy).arg(c).arg(level).arg(got)
                                            .arg(want)));
                }
            }
        }
    }

    void xtransOffsetAndTiling()
    {
        for (int dy = 0; dy < 6; ++dy)
            for (int dx = 0; dx < 6; ++dx) {
                const XMap m(dx, dy);
                int ox = -1, oy = -1;
                QVERIFY(XTransOffset(m.xt, ox, oy));
                /* The shift undone, or undone and moved three across and three down,
                   where the pattern is itself again. */
                const int ux = (ox + dx) % 6, uy = (oy + dy) % 6;
                QVERIFY((ux == 0 && uy == 0) || (ux == 3 && uy == 3));
                for (int y = 0; y < 6; ++y)
                    for (int x = 0; x < 6; ++x)
                        QCOMPARE(m.xt[(y + oy) % 6][(x + ox) % 6], kCanonicalXTrans[y][x]);
            }
        uint8_t bayer[6][6];
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 6; ++x) bayer[y][x] = uint8_t(colorAt(x, y, 0, 0));
        int ox, oy;
        QVERIFY(!XTransOffset(bayer, ox, oy));

        int t, mg;
        Tiling().xtrans(t, mg);
        QCOMPARE(t, 1008);
        QCOMPARE(mg, 96);
        QCOMPARE(Tiling().xtransSide(), 1200);
        QCOMPARE((Tiling{512, 96}.xtransSide()), 720);
        Tiling{40, 6}.xtrans(t, mg);
        QCOMPARE(t, 48);
        QCOMPARE(mg, 24);
    }

    void xtransTilesCoverEveryPhotositeAtThePhase_data()
    {
        QTest::addColumn<int>("W");
        QTest::addColumn<int>("H");
        QTest::addColumn<int>("dx");
        QTest::addColumn<int>("dy");
        for (int dy = 0; dy < 6; ++dy)
            for (int dx = 0; dx < 6; ++dx) {
                QTest::addRow("150x97 %d%d", dx, dy) << 150 << 97 << dx << dy;
                QTest::addRow("13x11 %d%d", dx, dy) << 13 << 11 << dx << dy;
            }
        QTest::addRow("6x6 00") << 6 << 6 << 0 << 0;
        QTest::addRow("7x6 41") << 7 << 6 << 4 << 1;
    }
    void xtransTilesCoverEveryPhotositeAtThePhase()
    {
        QFETCH(int, W);
        QFETCH(int, H);
        QFETCH(int, dx);
        QFETCH(int, dy);
        const XMap m(dx, dy);
        /* The color in the level (0.1, 0.3, 0.5), the place in a small offset. */
        std::vector<float> s(size_t(W) * H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                s[size_t(y) * W + x] = 0.2f * m.at(x, y) + 0.1f + 1e-4f * ((x * 7 + y * 13) % 97);
        const Vst one(1e-3f, 1e-6f);
        const Vst vst[3] = {one, one, one};
        int ox, oy;
        QVERIFY(XTransOffset(m.xt, ox, oy));
        const Tiling tiling{40, 6};
        int calls = 0, bad = 0;
        std::vector<float> out;
        QString why;
        QVERIFY2(RunTilesXTrans(s.data(), W, H, ox, oy, vst, tiling,
                                xtransIdentityNet(one, &calls, &bad), out, nullptr, {}, &why),
                 qPrintable(why));
        QCOMPARE(bad, 0);
        QCOMPARE(calls, TileCountXTrans(W, H, ox, oy, tiling));
        QCOMPARE(out.size(), size_t(W) * H * 3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int c = m.at(x, y);
                const float want = s[size_t(y) * W + x];
                const float got = out[(size_t(y) * W + x) * 3 + c];
                QVERIFY2(std::fabs(got - want) <= 1e-5f * (1 + want),
                         qPrintable(QString("(%1, %2) c %3: %4 vs %5")
                                        .arg(x).arg(y).arg(c).arg(got).arg(want)));
            }
    }

    void xtransImplausibleTilesAreRefused()
    {
        const int side = 96, margin = 24;
        const Vst one(1e-3f, 1e-6f);
        std::vector<float> mosaic(size_t(side) * side, 2.0f), rgb;
        xtransIdentityNet(one, nullptr, nullptr)(mosaic, side, rgb);
        QVERIFY(ImplausibleXTrans(mosaic, rgb.data(), side, margin).isEmpty());
        std::vector<float> far = rgb;
        for (float &v : far) v += 6.0f;
        QVERIFY(!ImplausibleXTrans(mosaic, far.data(), side, margin).isEmpty());
        std::vector<float> nan = rgb;
        nan[size_t(side) * 40 + 41] = NAN;
        QVERIFY(!ImplausibleXTrans(mosaic, nan.data(), side, margin).isEmpty());
    }

    void networkDenoisesAndBackendsAgree()
    {
        const QString path = qEnvironmentVariable("WINNOW_LEARNED_DENOISE_MODEL");
        if (path.isEmpty() || !QFile::exists(path))
            QSKIP("set WINNOW_LEARNED_DENOISE_MODEL to the Bayer network (learned_denoise.onnx)");
        if (!InferenceSession::BackendCompiledIn()) QSKIP("no ONNX Runtime in this build");

        const int W = 1024, H = 1024, dx = 1, dy = 0;     // GRBG, one whole tile
        NoiseModel nm;
        for (int c = 0; c < 3; ++c) { nm.a[c] = 8e-4f; nm.b[c] = 4e-6f; }
        std::vector<float> clean;
        const std::vector<float> m = noisyMosaic(W, H, dx, dy, nm, &clean);
        Vst vst[3];
        for (int c = 0; c < 3; ++c) vst[c] = Vst(nm.a[c], nm.b[c]);
        const Tiling tiling;
        const int side = tiling.packedSide();
        QCOMPARE(TileCount(W, H, dx, dy, tiling), 2);   // dx = 1 starts a block early

        auto run = [&](InferenceDevice dev, std::vector<float> &out, QString &backend,
                       double &ms) {
            InferenceSession s(path, dev, {}, FixedDims{{"h", side}, {"w", side}});
            if (!s.IsLoaded()) return false;
            backend = s.BackendName();
            Network net = [&](const std::vector<float> &packed, int half,
                              std::vector<float> &rgb) {
                Tensor in;
                in.shape = {1, 4, half, half};
                in.data = packed;
                std::vector<Tensor> outs;
                if (!s.Run({"packed"}, {in}, {"rgb"}, outs) || outs.empty()) return false;
                rgb = std::move(outs[0].data);
                return true;
            };
            QElapsedTimer t;
            t.start();
            QString why;
            const bool ok = RunTiles(m.data(), W, H, dx, dy, vst, tiling, net, out,
                                     nullptr, {}, &why);
            ms = t.nsecsElapsed() / 1e6;
            if (!ok) qWarning() << "RunTiles:" << why;
            return ok;
        };

        /* RMS against the clean scene, inside a border, for the noisy photosites (own
           channel) and for the network's full RGB. */
        auto rmsNoisy = [&]() {
            double s = 0; size_t n = 0;
            for (int y = 16; y < H - 16; ++y)
                for (int x = 16; x < W - 16; ++x) {
                    const int c = colorAt(x, y, dx, dy);
                    const double d = m[size_t(y) * W + x] - clean[(size_t(y) * W + x) * 3 + c];
                    s += d * d; ++n;
                }
            return std::sqrt(s / n);
        };
        auto rmsOut = [&](const std::vector<float> &o) {
            double s = 0; size_t n = 0;
            for (int y = 16; y < H - 16; ++y)
                for (int x = 16; x < W - 16; ++x)
                    for (int c = 0; c < 3; ++c) {
                        const size_t i = (size_t(y) * W + x) * 3 + c;
                        const double d = o[i] - clean[i];
                        s += d * d; ++n;
                    }
            return std::sqrt(s / n);
        };

        std::vector<float> cpu, acc;
        QString cpuName, accName;
        double cpuMs = 0, accMs = 0;
        QVERIFY(run(InferenceDevice::CPU, cpu, cpuName, cpuMs));
        const double before = rmsNoisy(), after = rmsOut(cpu);
        qInfo().noquote() << QString("%1: noisy RMS %2 -> %3 (%4 ms, 2 tiles)")
                                 .arg(cpuName).arg(before, 0, 'g', 4).arg(after, 0, 'g', 4)
                                 .arg(cpuMs, 0, 'f', 0);
        QVERIFY2(after < 0.6 * before, qPrintable(QString("%1 vs %2").arg(after).arg(before)));

        QVERIFY(run(InferenceDevice::GPU, acc, accName, accMs));
        double maxd = 0, sum = 0;
        for (size_t i = 0; i < cpu.size(); ++i) {
            const double d = std::fabs(double(cpu[i]) - acc[i]);
            maxd = std::max(maxd, d);
            sum += d;
        }
        qInfo().noquote() << QString("%1 vs %2: max |d| %3, mean |d| %4 (%5 ms)")
                                 .arg(accName, cpuName).arg(maxd, 0, 'g', 3)
                                 .arg(sum / cpu.size(), 0, 'g', 3).arg(accMs, 0, 'f', 0);
        QVERIFY2(sum / cpu.size() < 1e-4 && maxd < 5e-3,
                 qPrintable(QString("max %1 mean %2").arg(maxd).arg(sum / cpu.size())));
    }

    void xtransNetworkDenoisesAndBackendsAgree()
    {
        const QString path = qEnvironmentVariable("WINNOW_LEARNED_DENOISE_XTRANS_MODEL");
        if (path.isEmpty() || !QFile::exists(path))
            QSKIP("set WINNOW_LEARNED_DENOISE_XTRANS_MODEL to the X-Trans network");
        if (!InferenceSession::BackendCompiledIn()) QSKIP("no ONNX Runtime in this build");

        const int W = 1100, H = 1000;                   // a phase off canonical, 4 tiles
        const XMap m(2, 5);
        int ox, oy;
        QVERIFY(XTransOffset(m.xt, ox, oy));
        NoiseModel nm;
        for (int c = 0; c < 3; ++c) { nm.a[c] = 8e-4f; nm.b[c] = 4e-6f; }
        std::mt19937 rng(7);
        std::normal_distribution<float> n01(0.0f, 1.0f);
        std::vector<float> noisy(size_t(W) * H), clean(size_t(W) * H * 3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int c = m.at(x, y);
                const float v = scene(x, y, c, W, H);
                noisy[size_t(y) * W + x] =
                    std::clamp(v + std::sqrt(nm.a[c] * v + nm.b[c]) * n01(rng), 0.0f, 1.0f);
                for (int k = 0; k < 3; ++k) clean[(size_t(y) * W + x) * 3 + k] = scene(x, y, k, W, H);
            }
        Vst vst[3];
        for (int c = 0; c < 3; ++c) vst[c] = Vst(nm.a[c], nm.b[c]);
        const Tiling tiling;
        const int side = tiling.xtransSide();

        auto run = [&](InferenceDevice dev, std::vector<float> &out, QString &backend,
                       double &ms) {
            InferenceSession sess(path, dev, {}, FixedDims{{"h", side}, {"w", side}});
            if (!sess.IsLoaded()) return false;
            backend = sess.BackendName();
            Network net = [&](const std::vector<float> &mosaic, int n, std::vector<float> &rgb) {
                Tensor in;
                in.shape = {1, 1, n, n};
                in.data = mosaic;
                std::vector<Tensor> outs;
                if (!sess.Run({"mosaic"}, {in}, {"rgb"}, outs) || outs.empty()) return false;
                rgb = std::move(outs[0].data);
                return true;
            };
            QElapsedTimer t;
            t.start();
            QString why;
            const bool ok = RunTilesXTrans(noisy.data(), W, H, ox, oy, vst, tiling, net, out,
                                           nullptr, {}, &why);
            ms = t.nsecsElapsed() / 1e6;
            if (!ok) qWarning() << "RunTilesXTrans:" << why;
            return ok;
        };
        double sn = 0, so = 0;
        size_t nn = 0, no = 0;
        std::vector<float> cpu, acc;
        QString cpuName, accName;
        double cpuMs = 0, accMs = 0;
        QVERIFY(run(InferenceDevice::CPU, cpu, cpuName, cpuMs));
        for (int y = 16; y < H - 16; ++y)
            for (int x = 16; x < W - 16; ++x) {
                const size_t i = size_t(y) * W + x;
                const double d = noisy[i] - clean[i * 3 + m.at(x, y)];
                sn += d * d; ++nn;
                for (int c = 0; c < 3; ++c) {
                    const double e = cpu[i * 3 + c] - clean[i * 3 + c];
                    so += e * e; ++no;
                }
            }
        const double before = std::sqrt(sn / nn), after = std::sqrt(so / no);
        qInfo().noquote() << QString("%1: noisy RMS %2 -> %3 (%4 ms, %5 tiles)")
                                 .arg(cpuName).arg(before, 0, 'g', 4).arg(after, 0, 'g', 4)
                                 .arg(cpuMs, 0, 'f', 0)
                                 .arg(TileCountXTrans(W, H, ox, oy, tiling));
        QVERIFY2(after < 0.6 * before, qPrintable(QString("%1 vs %2").arg(after).arg(before)));

        QVERIFY(run(InferenceDevice::GPU, acc, accName, accMs));
        double maxd = 0, sum = 0;
        for (size_t i = 0; i < cpu.size(); ++i) {
            const double d = std::fabs(double(cpu[i]) - acc[i]);
            maxd = std::max(maxd, d);
            sum += d;
        }
        qInfo().noquote() << QString("%1 vs %2: max |d| %3, mean |d| %4 (%5 ms)")
                                 .arg(accName, cpuName).arg(maxd, 0, 'g', 3)
                                 .arg(sum / cpu.size(), 0, 'g', 3).arg(accMs, 0, 'f', 0);
        QVERIFY2(sum / cpu.size() < 1e-4 && maxd < 5e-3,
                 qPrintable(QString("max %1 mean %2").arg(maxd).arg(sum / cpu.size())));
    }
};

QTEST_GUILESS_MAIN(TstLearnedDenoise)
#include "tst_learneddenoise.moc"
