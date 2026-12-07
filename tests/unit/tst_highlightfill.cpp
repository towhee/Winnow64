/*
    HighlightFill -- the learned highlight fill ported from greycard (its trial A2)
    (ImageFormats/Raw/highlightfill.h).

    The fixtures (tests/fixtures/highlightfill, see its README.md) are greycard's oracle
    run: its Python reference of the fill, stage by stage. Each scene is checked at
    every stage it stores, within SPEC.md's tolerances:
      o exact: the region ids, the region and ring maps, d0, dcore and dc0;
      o 2e-6: the harmonic continuation;
      o 2e-5: the region features and the sampled context;
      o 5e-6: the MLP outputs and the parameters (L and L2 relative to max(|v|, 1));
      o 1e-6 relative to max(|v|, 1): each region's depth and core depth;
      o 1e-5 gain_h, 5e-6 dab_h, and the filled pixels to 5e-6 relative to max(|v|, 1);
        every pixel the oracle leaves alone keeps its bits.
    The scenes use greycard's random-seeded test weights (weights/). hl-1/ holds the
    oracle's fields and pixels with the TRAINED weights for two scenes, checked against
    the built-in resource.

    Then what Winnow adds around it:
      o the built-in blob is the one greycard ships (sha256), and a damaged blob is
        refused;
      o the codes read off a Bayer mosaic count each cell's clipped colors at opposed's
        threshold;
      o the camera path (FillCamera, the decode's) is the plain fill seen through the
        matrix and the ceiling: identity gives the same bits, and a real matrix the
        same picture to float rounding, with the changed pixels recorded;
      o hl-2's gate leaves a region past it alone;
      o the result does not depend on the thread count.
*/

#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <cmath>
#include <map>
#include <opencv2/core.hpp>

#include "ImageFormats/Raw/highlightfill.h"
#include "ImageFormats/Raw/highlightopposed.h"
#include "ImageFormats/Raw/rawimage.h"

using namespace HighlightFill;

namespace {

/* One fixture folder: its arrays by name (manifest.txt + name.bin). */
struct Fixture {
    QString dir;
    std::map<QString, std::vector<int>> shapes;
    std::map<QString, QString> types;

    bool Load(const QString &d) {
        dir = d;
        QFile m(dir + "/manifest.txt");
        if (!m.open(QIODevice::ReadOnly)) return false;
        for (const QString &line : QString::fromUtf8(m.readAll()).split('\n')) {
            const QStringList p = line.split(' ', Qt::SkipEmptyParts);
            if (p.size() < 2) continue;
            std::vector<int> dims;
            for (int i = 2; i < p.size(); ++i) dims.push_back(p[i].toInt());
            shapes[p[0]] = dims;
            types[p[0]] = p[1];
        }
        return true;
    }
    bool Has(const QString &n) const { return shapes.count(n) > 0; }
    QByteArray Bytes(const QString &n) const {
        QFile f(dir + "/" + n + ".bin");
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    /* Any dtype, as floats. */
    std::vector<float> F32(const QString &n) const {
        const QByteArray b = Bytes(n);
        std::vector<float> out;
        const QString t = types.at(n);
        if (t == "f32") {
            out.resize(b.size() / 4);
            std::memcpy(out.data(), b.constData(), out.size() * 4);
        } else if (t == "i32") {
            std::vector<int32_t> v(b.size() / 4);
            std::memcpy(v.data(), b.constData(), v.size() * 4);
            for (int32_t x : v) out.push_back(static_cast<float>(x));
        } else {
            for (char c : b) out.push_back(static_cast<float>(static_cast<uint8_t>(c)));
        }
        return out;
    }
    std::vector<uint8_t> U8(const QString &n) const {
        const QByteArray b = Bytes(n);
        return std::vector<uint8_t>(b.begin(), b.end());
    }
};

QString FixtureRoot()
{
    return QFINDTESTDATA("../fixtures/highlightfill");
}

/* The scene's inputs. */
struct Inputs {
    std::vector<float> x;
    Codes codes;
    float clips[3] = {0, 0, 0};
    double f = 1.0;
    int width = 0, height = 0;
};

Inputs Read(const Fixture &fx)
{
    Inputs in;
    const std::vector<int> s = fx.shapes.at("x");
    in.height = s[0];
    in.width = s[1];
    in.x = fx.F32("x");
    in.codes.width = in.width;
    in.codes.height = in.height;
    in.codes.cell = 1;
    in.codes.cellsWide = in.width;
    in.codes.data = fx.U8("codes");
    const std::vector<float> c = fx.F32("clips");
    for (int i = 0; i < 3; ++i) in.clips[i] = c[i];
    in.f = fx.F32("f")[0];
    return in;
}

Source PlainSource(const Inputs &in)
{
    Source s;
    s.rgb = in.x.data();
    s.width = in.width;
    s.height = in.height;
    return s;
}

/* The largest |got - want| (or relative to max(|want|, 1)), with its index. */
float MaxErr(const std::vector<float> &got, const std::vector<float> &want, bool rel,
             size_t *at = nullptr)
{
    float worst = 0.0f;
    for (size_t i = 0; i < got.size(); ++i) {
        float e = std::fabs(got[i] - want[i]);
        if (rel) e /= std::max(std::fabs(want[i]), 1.0f);
        if (!(e <= worst)) {
            worst = e;
            if (at) *at = i;
        }
    }
    return worst;
}

#define CLOSE(scene, what, got, want, tol, rel)                                          \
    do {                                                                                 \
        const std::vector<float> g_ = (got), w_ = (want);                                \
        QVERIFY2(g_.size() == w_.size(),                                                 \
                 qPrintable(QString("%1/%2: %3 values, want %4").arg(scene, what)        \
                                .arg(g_.size()).arg(w_.size())));                        \
        size_t at_ = 0;                                                                  \
        const float e_ = MaxErr(g_, w_, rel, &at_);                                      \
        QVERIFY2(e_ <= (tol), qPrintable(QString("%1/%2: %3 at %4 (%5 against %6)")       \
                                             .arg(scene, what).arg(e_).arg(at_)          \
                                             .arg(g_.empty() ? 0 : g_[at_])              \
                                             .arg(w_.empty() ? 0 : w_[at_])));           \
    } while (0)

/* The trained weights' fields and pixels for a scene, against hl-1/<scene>. */
void CheckFill(const QString &scene, const Inputs &in, const Weights &w, const Fixture &want)
{
    const Source src = PlainSource(in);
    const std::optional<Fields> fields = MakeFields(src, in.codes, in.clips, w, Hl1(), in.f);
    QVERIFY2(fields.has_value(), qPrintable(scene));
    const int wh = (in.width + 1) / 2, hh = (in.height + 1) / 2;
    std::vector<float> gain, dab(2 * static_cast<size_t>(wh) * hh);
    for (int y = 0; y < hh; ++y)
        for (int x = 0; x < wh; ++x) {
            const std::array<float, 3> v = fields->Value(x, y);
            gain.push_back(v[0]);
            dab[static_cast<size_t>(y) * wh + x] = v[1];
            dab[static_cast<size_t>(wh) * hh + static_cast<size_t>(y) * wh + x] = v[2];
        }
    CLOSE(scene, "gain_h", gain, want.F32("gain_h"), 1e-5f, false);
    CLOSE(scene, "dab_h", dab, want.F32("dab_h"), 5e-6f, false);

    std::vector<float> out = in.x;
    FillPlain(out.data(), in.width, in.height, in.codes, in.clips, w, Hl1(), in.f);
    const std::vector<float> clipped = want.F32("out_clipped");
    size_t k = 0;
    float worst = 0.0f;
    for (int p = 0; p < in.width * in.height; ++p) {
        const float *o = &out[3 * p], *xp = &in.x[3 * p];
        if ((in.codes.data[p] & 0x7F) == 0) {
            QVERIFY2(std::memcmp(o, xp, 12) == 0, qPrintable(scene + ": unclipped moved"));
            continue;
        }
        QVERIFY(3 * k + 2 < clipped.size());
        const float *wp = &clipped[3 * k++];
        if (std::memcmp(wp, xp, 12) == 0) {
            QVERIFY2(std::memcmp(o, xp, 12) == 0,
                     qPrintable(QString("%1: pixel %2 should be left alone").arg(scene).arg(p)));
            continue;
        }
        for (int c = 0; c < 3; ++c)
            worst = std::max(worst, std::fabs(o[c] - wp[c]) / std::max(std::fabs(wp[c]), 1.0f));
    }
    QCOMPARE(3 * k, clipped.size());
    QVERIFY2(worst <= 5e-6f, qPrintable(QString("%1: picture %2").arg(scene).arg(worst)));
}

/* A small synthetic scene: a bright warm disk clipped in the middle on a dim
   background, in the fill's units, with per-pixel codes. */
Inputs Disk(int w, int h, float radius)
{
    Inputs in;
    in.width = w;
    in.height = h;
    in.x.resize(static_cast<size_t>(w) * h * 3);
    in.codes.width = w;
    in.codes.height = h;
    in.codes.cell = 1;
    in.codes.cellsWide = w;
    in.codes.data.assign(static_cast<size_t>(w) * h, 0);
    for (int c = 0; c < 3; ++c) in.clips[c] = 0.987f * (c == 0 ? 1.0f : 0.8f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float d = std::hypot(x - w / 2.0f, y - h / 2.0f);
            const float v = std::exp(-d / radius) * 2.0f;
            float *p = &in.x[(static_cast<size_t>(y) * w + x) * 3];
            p[0] = v;
            p[1] = 0.8f * v;
            p[2] = 0.5f * v;
            int k = 0;
            for (int c = 0; c < 3; ++c)
                if (p[c] >= in.clips[c]) {
                    p[c] = in.clips[c] / 0.987f;
                    ++k;
                }
            in.codes.data[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(k);
        }
    return in;
}

/* Weights from the fixture's per-tensor files. */
bool FixtureWeights(Weights &w)
{
    Fixture fx;
    if (!fx.Load(FixtureRoot() + "/weights")) return false;
    std::vector<std::vector<float>> t;
    for (const char *name : kTensorNames) t.push_back(fx.F32(name));
    return Weights::FromTensors(std::move(t), w);
}

} // namespace

class TestHighlightFill : public QObject
{
    Q_OBJECT
private:
    Weights random;

private slots:
    void initTestCase();
    void builtInIsGreycards();
    void refusesDamagedBlobs();
    void scenes_data();
    void scenes();
    void trainedWeightsMatchTheOracle();
    void mosaicCodesCountClippedColors();
    void cameraPathIsThePlainFillThroughTheMatrix();
    void hl2GateLeavesDeepRegions();
    void sameForAnyThreadCount();
};

void TestHighlightFill::initTestCase()
{
    QVERIFY2(!FixtureRoot().isEmpty(), "tests/fixtures/highlightfill not found");
    QVERIFY(FixtureWeights(random));
    QCOMPARE(random.Parameters(), size_t(kParameters));
}

void TestHighlightFill::builtInIsGreycards()
{
    QFile f(":/highlightfill/hl-1.bin");
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    QCOMPARE(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex(),
             QByteArray("4ed0d07ae594d0dd88f82cef5f87ca1a597303e86b0e8e1ac6abeca07f105091"));
    const Weights *w = BuiltIn();
    QVERIFY(w);
    QCOMPARE(w->Parameters(), size_t(kParameters));
}

void TestHighlightFill::refusesDamagedBlobs()
{
    QFile f(":/highlightfill/hl-1.bin");
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray good = f.readAll();
    auto parses = [](const QByteArray &b) {
        Weights w;
        return Weights::FromBlob(reinterpret_cast<const unsigned char *>(b.constData()),
                                 static_cast<size_t>(b.size()), w);
    };
    QVERIFY(parses(good));
    QVERIFY(!parses(good.left(good.size() - 1)));          // truncated
    QVERIFY(!parses(good + QByteArray(1, '\0')));           // trailing byte
    QByteArray magic = good;
    magic[0] = 'X';
    QVERIFY(!parses(magic));
    QByteArray name = good;
    name[16 + 2] = 'X';                                     // first tensor's name
    QVERIFY(!parses(name));
    QByteArray nan = good;
    const int last = nan.size() - 4;                        // mlp.4.bias's last value
    const uint32_t bits = 0x7fc00000u;
    std::memcpy(nan.data() + last, &bits, 4);
    QVERIFY(!parses(nan));
}

void TestHighlightFill::scenes_data()
{
    QTest::addColumn<QString>("scene");
    for (const char *s : {"lamp", "line", "diagonal", "edge_cut", "mixed", "all_clipped",
                          "no_clip", "nonfinite", "tiny", "tiles", "depth_tie_f2_5"})
        QTest::newRow(s) << QString(s);
}

void TestHighlightFill::scenes()
{
    QFETCH(QString, scene);
    Fixture fx;
    QVERIFY(fx.Load(FixtureRoot() + "/" + scene));
    const Inputs in = Read(fx);
    const Source src = PlainSource(in);
    const std::optional<Analysis> a =
        Analyze(src, in.codes, in.clips, 0.25f, -1.0f, /*keepTrace*/ true);

    if (!fx.Has("ids")) {
        QVERIFY2(!a.has_value(), "a scene with no region found one");
        std::vector<float> out = in.x;
        QCOMPARE(FillPlain(out.data(), in.width, in.height, in.codes, in.clips, random, Hl1(),
                           in.f), 0);
        QVERIFY(std::memcmp(out.data(), in.x.data(), out.size() * 4) == 0);
        return;
    }
    QVERIFY(a.has_value());
    const size_t n = static_cast<size_t>(a->halfWidth) * a->halfHeight;
    auto plane = [&](auto &&f) {
        std::vector<float> v(n);
        for (size_t i = 0; i < n; ++i) v[i] = static_cast<float>(f(i));
        return v;
    };
    std::vector<float> ids;
    for (uint32_t id : a->ids) ids.push_back(static_cast<float>(id));
    CLOSE(scene, "ids", ids, fx.F32("ids"), 0.0f, false);
    std::vector<float> feats;
    for (const auto &f : a->features) feats.insert(feats.end(), f.begin(), f.end());
    CLOSE(scene, "feats", feats, fx.F32("feats"), 2e-5f, false);
    if (fx.Has("regions"))
        CLOSE(scene, "regions", plane([&](size_t i) { return a->ids[a->inv[i]]; }),
              fx.F32("regions"), 0.0f, false);
    if (fx.Has("ring"))
        CLOSE(scene, "ring",
              plane([&](size_t i) { return a->ring[i] ? a->ids[a->ring[i]] : 0u; }),
              fx.F32("ring"), 0.0f, false);
    if (fx.Has("d0"))
        CLOSE(scene, "d0", plane([&](size_t i) { return a->d0[i]; }), fx.F32("d0"), 0.0f,
              false);
    if (fx.Has("dcore"))
        CLOSE(scene, "dcore", plane([&](size_t i) { return std::min<uint16_t>(a->dc0[i], 16); }),
              fx.F32("dcore"), 0.0f, false);
    if (fx.Has("dc0"))
        CLOSE(scene, "dc0", plane([&](size_t i) { return a->dc0[i]; }), fx.F32("dc0"), 0.0f,
              false);
    if (fx.Has("harm")) {
        std::vector<float> harm(2 * n);
        for (size_t i = 0; i < n; ++i) {
            const std::array<float, 2> v =
                a->harmonic.At(static_cast<int>(i % a->halfWidth),
                               static_cast<int>(i / a->halfWidth), a->halfWidth, a->halfHeight);
            harm[i] = v[0];
            harm[n + i] = v[1];
        }
        CLOSE(scene, "harm", harm, fx.F32("harm"), 2e-6f, false);
    }

    /* The network on the oracle's own thumbnail size and points. */
    const Thumbnail t = MakeThumbnail(src, in.codes);
    const ContextMap map = Encode(random, t.data.data(), t.height, t.width);
    std::vector<float> ctx;
    for (size_t r = 0; r < a->regions.size(); ++r) {       // the outside row too
        const std::array<float, kContext> c = map.Sample(a->grid[r][0], a->grid[r][1]);
        ctx.insert(ctx.end(), c.begin(), c.end());
    }
    CLOSE(scene, "ctx", ctx, fx.F32("ctx"), 2e-5f, false);
    /* The fixture keeps the outside row's raw outputs; RegionOutputs zeroes them for
       the synthesis (SPEC stage 9). */
    const std::vector<std::array<float, kOutputs>> outputs = RegionOutputs(*a, map, random);
    std::vector<float> outs;
    for (size_t r = 0; r < a->regions.size(); ++r) {
        const std::array<float, kOutputs> o =
            Outputs(random, a->features[r].data(), &ctx[r * kContext]);
        outs.insert(outs.end(), o.begin(), o.end());
        if (a->regions[r].id != 0)
            QVERIFY(std::memcmp(o.data(), outputs[r].data(), sizeof(o)) == 0);
    }
    CLOSE(scene, "outputs", outs, fx.F32("outputs"), 5e-6f, false);

    SynthesisTrace trace;
    const Fields fields = Synthesize(*a, outputs, Hl1(), in.f, &trace);
    std::vector<float> depth, cdepth;
    for (size_t r = 0; r < trace.depth.size(); ++r) {
        depth.push_back(std::fmax(trace.depth[r], 1.0f));
        cdepth.push_back(std::fmax(trace.cdepth[r], 1.0f));
    }
    CLOSE(scene, "depth", depth, fx.F32("depth"), 1e-6f, true);
    CLOSE(scene, "cdepth", cdepth, fx.F32("cdepth"), 1e-6f, true);
    const std::vector<float> wantParams = fx.F32("params");
    std::vector<float> lengths, wantLengths, rest, wantRest;
    for (size_t r = 0; r < outputs.size(); ++r) {
        const Params p = Params::Make(outputs[r], depth[r], cdepth[r]);
        const float v[12] = {p.h, p.l, p.beta, p.gamma, p.kappa, p.c[0], p.c[1],
                             p.betaB, p.gammaR, p.kappaR, p.h2, p.l2};
        for (int k = 0; k < 12; ++k) {
            const bool length = k == 1 || k == 11;
            (length ? lengths : rest).push_back(v[k]);
            (length ? wantLengths : wantRest).push_back(wantParams[r * 12 + k]);
        }
    }
    CLOSE(scene, "params L", lengths, wantLengths, 5e-6f, true);
    CLOSE(scene, "params", rest, wantRest, 5e-6f, false);

    if (fx.Has("gain_h")) {
        const int wh = a->halfWidth, hh = a->halfHeight;
        std::vector<float> gain, dab(2 * n);
        for (int y = 0; y < hh; ++y)
            for (int x = 0; x < wh; ++x) {
                const std::array<float, 3> v = fields.Value(x, y);
                gain.push_back(v[0]);
                dab[static_cast<size_t>(y) * wh + x] = v[1];
                dab[n + static_cast<size_t>(y) * wh + x] = v[2];
            }
        CLOSE(scene, "gain_h", gain, fx.F32("gain_h"), 1e-5f, false);
        CLOSE(scene, "dab_h", dab, fx.F32("dab_h"), 5e-6f, false);
    }

    /* The picture: out_clipped holds every k > 0 pixel in raster order. */
    std::vector<float> out = in.x;
    FillPlain(out.data(), in.width, in.height, in.codes, in.clips, random, Hl1(), in.f);
    const std::vector<float> clipped = fx.F32("out_clipped");
    size_t k = 0;
    float worst = 0.0f;
    for (int p = 0; p < in.width * in.height; ++p) {
        const float *o = &out[3 * p], *xp = &in.x[3 * p];
        if ((in.codes.data[p] & 0x7F) == 0) {
            QVERIFY2(std::memcmp(o, xp, 12) == 0, "an unclipped pixel moved");
            continue;
        }
        const float *wp = &clipped[3 * k++];
        bool same = true;
        for (int c = 0; c < 3; ++c)
            same = same && (std::memcmp(&wp[c], &xp[c], 4) == 0);
        if (same) {
            QVERIFY2(std::memcmp(o, xp, 12) == 0,
                     qPrintable(QString("pixel %1 should be left alone").arg(p)));
            continue;
        }
        for (int c = 0; c < 3; ++c)
            worst = std::max(worst, std::fabs(o[c] - wp[c]) / std::max(std::fabs(wp[c]), 1.0f));
    }
    QCOMPARE(3 * k, clipped.size());
    QVERIFY2(worst <= 5e-6f, qPrintable(QString("picture: %1").arg(worst)));
}

void TestHighlightFill::trainedWeightsMatchTheOracle()
{
    const Weights *w = BuiltIn();
    QVERIFY(w);
    for (const QString scene : {QString("lamp"), QString("depth_tie_f2_5")}) {
        Fixture fx, want;
        QVERIFY(fx.Load(FixtureRoot() + "/" + scene));
        QVERIFY(want.Load(FixtureRoot() + "/hl-1/" + scene));
        CheckFill(scene, Read(fx), *w, want);
        if (QTest::currentTestFailed()) return;
    }
}

void TestHighlightFill::mosaicCodesCountClippedColors()
{
    RawImage raw;
    raw.width = 8;
    raw.height = 6;
    raw.pattern = CfaPattern::RGGB;
    raw.white = 1000;
    raw.cfa.assign(48, 300);
    auto set = [&](int x, int y, uint16_t v) { raw.cfa[static_cast<size_t>(y) * 8 + x] = v; };
    const float level[3] = {1.0f, 1.0f, 0.9f};
    bool any = true;
    Codes none = MosaicCodes(raw, level, &any);
    QVERIFY(none.empty());
    QVERIFY(!any);

    set(0, 0, 990);                 // cell (0,0): red at 0.99 -> clipped (>= 0.987)
    set(2, 0, 980);                 // cell (1,0): red at 0.98 -> not
    set(5, 0, 1000);                // cell (2,0): green (row 0, odd x) -> 1
    set(4, 1, 1000);                // ...and its other green: still one color
    set(1, 3, 890);                 // cell (0,1): blue at 0.89 >= 0.9 * 0.987 -> 1
    for (int y = 2; y < 4; ++y)     // cell (3,1): all four -> 3 colors
        for (int x = 6; x < 8; ++x) set(x, y, 1000);
    const Codes c = MosaicCodes(raw, level, &any);
    QVERIFY(any);
    QCOMPARE(c.cell, 2);
    QCOMPARE(c.cellsWide, 4);
    QCOMPARE(int(c.at(0, 0)), 1);
    QCOMPARE(int(c.at(1, 1)), 1);   // same cell, any pixel of it
    QCOMPARE(int(c.at(2, 0)), 0);
    QCOMPARE(int(c.at(5, 1)), 1);
    QCOMPARE(int(c.at(0, 3)), 1);
    QCOMPARE(int(c.at(7, 3)), 3);
    QCOMPARE(int(c.at(7, 5)), 0);

    RawImage xtrans = raw;
    xtrans.pattern = CfaPattern::XTrans;
    QVERIFY(MosaicCodes(xtrans, level).empty());
}

void TestHighlightFill::cameraPathIsThePlainFillThroughTheMatrix()
{
    const Weights *w = BuiltIn();
    QVERIFY(w);
    const Inputs in = Disk(96, 80, 14.0f);
    std::vector<float> plain = in.x;
    const int nPlain =
        FillPlain(plain.data(), in.width, in.height, in.codes, in.clips, *w, Hl1(), 1.0);
    QVERIFY2(nPlain > 100, qPrintable(QString("only %1 filled").arg(nPlain)));

    /* Identity matrix, ceiling 1: the same bits. */
    const float id[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    std::vector<float> cam = in.x;
    Changes changes;
    const int nCam = FillCamera(cam.data(), in.width, in.height, in.codes, in.clips, id, 1.0f,
                                *w, Hl1(), 1.0, &changes);
    QCOMPARE(nCam, nPlain);
    QVERIFY(std::memcmp(cam.data(), plain.data(), cam.size() * 4) == 0);
    int marked = 0;
    for (int y = 0; y < in.height; ++y)
        for (int x = 0; x < in.width; ++x) {
            const size_t p = (static_cast<size_t>(y) * in.width + x) * 3;
            const bool moved = std::memcmp(&cam[p], &in.x[p], 12) != 0;
            QCOMPARE(changes.Has(x, y), moved);
            marked += changes.Has(x, y);
        }
    QCOMPARE(marked, nCam);

    /* A camera matrix and a ceiling of 2.2: the camera picture is M^-1 . (x . 2.2), and
       filling it gives M^-1 . (fill(x) . 2.2). */
    const float m[3][3] = {{1.6f, -0.45f, -0.15f}, {-0.2f, 1.45f, -0.25f}, {0.02f, -0.5f, 1.48f}};
    const float ceiling = 2.2f;
    cv::Matx33f M(m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]);
    const cv::Matx33f Mi = M.inv();
    auto toCamera = [&](const std::vector<float> &v) {
        std::vector<float> out(v.size());
        for (size_t p = 0; p < v.size(); p += 3) {
            const cv::Vec3f c = Mi * cv::Vec3f(v[p] * ceiling, v[p + 1] * ceiling, v[p + 2] * ceiling);
            out[p] = c[0]; out[p + 1] = c[1]; out[p + 2] = c[2];
        }
        return out;
    };
    std::vector<float> rgb = toCamera(in.x);
    const std::vector<float> want = toCamera(plain);
    const std::vector<float> before = rgb;
    const int n = FillCamera(rgb.data(), in.width, in.height, in.codes, in.clips, m, ceiling,
                             *w, Hl1(), 1.0);
    QVERIFY(std::abs(n - nPlain) <= nPlain / 100 + 1);
    float worst = 0.0f;
    for (size_t p = 0; p < rgb.size(); ++p) {
        if (in.codes.data[p / 3] == 0) {
            QVERIFY2(std::memcmp(&rgb[p], &before[p], 4) == 0, "an unclipped pixel moved");
            continue;
        }
        worst = std::max(worst, std::fabs(rgb[p] - want[p]) / std::max(std::fabs(want[p]), 1.0f));
    }
    QVERIFY2(worst < 1e-4f, qPrintable(QString("camera path off by %1").arg(worst)));
}

void TestHighlightFill::hl2GateLeavesDeepRegions()
{
    const Weights *w = BuiltIn();
    QVERIFY(w);
    /* A small lamp is under hl-2's gate: hl-1 and hl-2 fill it alike. */
    const Inputs smallDisk = Disk(96, 80, 14.0f);
    std::vector<float> a = smallDisk.x, b = smallDisk.x;
    const int n1 = FillPlain(a.data(), 96, 80, smallDisk.codes, smallDisk.clips, *w, Hl1(), 1.0);
    const int n2 = FillPlain(b.data(), 96, 80, smallDisk.codes, smallDisk.clips, *w, Hl2(), 1.0);
    QVERIFY(n1 > 0);
    QCOMPARE(n2, n1);
    QVERIFY(std::memcmp(a.data(), b.data(), a.size() * 4) == 0);

    /* A region over 224 px deep is past it: hl-2 leaves the whole frame alone. */
    const Inputs big = Disk(1000, 800, 500.0f);
    std::vector<float> c = big.x;
    QCOMPARE(FillPlain(c.data(), 1000, 800, big.codes, big.clips, *w, Hl2(), 1.0), 0);
    QVERIFY(std::memcmp(c.data(), big.x.data(), c.size() * 4) == 0);
}

void TestHighlightFill::sameForAnyThreadCount()
{
    const Weights *w = BuiltIn();
    QVERIFY(w);
    const Inputs in = Disk(200, 150, 25.0f);
    std::vector<float> many = in.x, one = in.x;
    FillPlain(many.data(), in.width, in.height, in.codes, in.clips, *w, Hl1(), 1.0);
    const int threads = cv::getNumThreads();
    cv::setNumThreads(1);
    FillPlain(one.data(), in.width, in.height, in.codes, in.clips, *w, Hl1(), 1.0);
    cv::setNumThreads(threads);
    QVERIFY(std::memcmp(many.data(), one.data(), many.size() * 4) == 0);
}

QTEST_GUILESS_MAIN(TestHighlightFill)
#include "tst_highlightfill.moc"
