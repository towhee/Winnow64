#include <QtTest>
#include <cmath>
#include <cstring>
#include <numeric>
#include "Utilities/inference/roremfill.h"
#include "Utilities/inference/eomtscene.h"
#include "Utilities/inference/sam3people.h"
#include "Develop/modelmask.h"
#include "Develop/fillspot.h"

/*
    The models ported from greycard, without their weights: the parts that are
    arithmetic. Inpaint Fast/Best's (RORem) two samplers' schedules are diffusers' (the
    values greycard's remove.rs tests pin), its noise is the seed's, its hole reaches the
    latents, its window and depth are fill.rs's; EoMT's labeling and gates on synthetic
    logits; SAM 3's phrase table, crop square and components; the Model mask table and
    Inpaint's engine on a spot.
*/
class TestModelMasks : public QObject
{
    Q_OBJECT
private slots:
    void lcmTimestepsAreDiffusers();
    void cancelMakesEarlierJobsStale();
    void eulerScheduleIsDiffusers();
    void noiseIsTheSeedsAndStandard();
    void aThinStrokeReachesTheLatents();
    void windowIsTheHoleWithContext();
    void depthIsTheDistanceToTheKnown();
    void prefillHasNothingOfTheHole();
    void levelMatchesAnOffset();
    void anUnrelatedAnswerIsRefused();
    void eomtLabelsASureSky();
    void eomtDoubtsAnUnsureSky();
    void sam3PhraseTableReads();
    void sam3SquareIsGreycards();
    void sam3ComponentsSplitTwoEyes();
    void modelMaskTable();
    void inpaintEngineRoundTrips();
};

void TestModelMasks::lcmTimestepsAreDiffusers()
{
    /* remove.rs: "At 4 and 0.99 that is 999, 759, 499, and 259, the first skipped." */
    QCOMPARE(RoremFill::lcmTimesteps(4, 0.99), (std::vector<int>{759, 499, 259}));
}

void TestModelMasks::cancelMakesEarlierJobsStale()
{
    /* Esc (RoremFill::cancel) stops every job built before it, none after, and never
       an unstamped one (0: export and devPreview builds always fill). */
    QVERIFY(RoremFill::isStale(1, 2));
    QVERIFY(!RoremFill::isStale(2, 2));
    QVERIFY(!RoremFill::isStale(0, 5));
    const quint64 before = RoremFill::epoch();
    QVERIFY(before != 0);
    RoremFill::cancel();
    QVERIFY(RoremFill::isStale(before, RoremFill::epoch()));
    QVERIFY(!RoremFill::isStale(RoremFill::epoch(), RoremFill::epoch()));
    QVERIFY(!RoremFill::running());
    QVERIFY(!RoremFill::takeCancelled());
}

void TestModelMasks::eulerScheduleIsDiffusers()
{
    std::vector<float> ts, sig;
    RoremFill::schedule(25, 0.99, ts, sig);
    QCOMPARE(int(ts.size()), 24);                 // 25 at 0.99: the first skipped
    QCOMPARE(ts.front(), 921.0f);                 // leading spacing, offset 1
    QCOMPARE(ts.back(), 1.0f);
    QCOMPARE(int(sig.size()), 25);
    QCOMPARE(sig.back(), 0.0f);
    for (size_t i = 1; i < sig.size(); ++i) QVERIFY(sig[i] < sig[i - 1]);
    /* sigma = sqrt((1 - acp) / acp) at t = 921 of the scaled-linear schedule. */
    QVERIFY(std::abs(sig.front() - 9.3381f) < 1e-3f);
}

void TestModelMasks::noiseIsTheSeedsAndStandard()
{
    const auto a = RoremFill::normals(100000, 42), b = RoremFill::normals(100000, 42);
    QCOMPARE(a, b);
    QVERIFY(RoremFill::normals(8, 43) != RoremFill::normals(8, 42));
    const double mean = std::accumulate(a.begin(), a.end(), 0.0) / a.size();
    double var = 0;
    for (float v : a) var += (v - mean) * (v - mean);
    var /= a.size();
    QVERIFY(std::abs(mean) < 0.02);
    QVERIFY(std::abs(var - 1.0) < 0.03);
}

void TestModelMasks::aThinStrokeReachesTheLatents()
{
    /* One pixel off the cell's top left still puts the cell in the hole (Pool::Any). */
    std::vector<uint8_t> hole(16 * 16, 0);
    hole[9 * 16 + 9] = 1;
    const auto m = RoremFill::latentMask(hole, 16);
    QCOMPARE(m, (std::vector<float>{0, 0, 0, 1}));
}

void TestModelMasks::windowIsTheHoleWithContext()
{
    /* 10 px hole, depth 5: the margin is the 32 px floor; 74 grows to 80, far side. */
    QCOMPARE(RoremFill::window(QRect(100, 100, 10, 10), 5.0f, 1000, 1000),
             QRect(68, 68, 80, 80));
    /* At the frame's edge the growth goes to the near side. */
    const QRect r = RoremFill::window(QRect(990, 0, 10, 10), 5.0f, 1000, 1000);
    QCOMPARE(r.right(), 999);
    QCOMPARE(r.width() % 8, 0);
    QCOMPARE(r.top(), 0);
}

void TestModelMasks::depthIsTheDistanceToTheKnown()
{
    /* A 7 x 7 hole in a 9 x 9 box: the middle is four steps from the known ring. */
    std::vector<uint8_t> hole(81, 0);
    for (int y = 1; y < 8; ++y)
        for (int x = 1; x < 8; ++x) hole[y * 9 + x] = 1;
    QCOMPARE(RoremFill::depth(hole, 9, 9), 4.0f);
}

void TestModelMasks::prefillHasNothingOfTheHole()
{
    const int w = 32, h = 24;
    std::vector<float> rgb(size_t(w) * h * 3, 0.25f);
    std::vector<uint8_t> hole(size_t(w) * h, 0);
    for (int y = 8; y < 16; ++y)
        for (int x = 10; x < 20; ++x) {
            hole[y * w + x] = 1;
            for (int c = 0; c < 3; ++c) rgb[(y * w + x) * 3 + c] = 1.0f;   // the object
        }
    const auto out = RoremFill::prefilled(rgb, hole, w, h);
    for (size_t i = 0; i < out.size(); ++i) QVERIFY(std::abs(out[i] - 0.25f) < 1e-4f);
}

void TestModelMasks::levelMatchesAnOffset()
{
    const int w = 96, h = 96;
    std::vector<float> img(size_t(w) * h * 3), dec(img.size());
    std::vector<uint8_t> hole(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            hole[y * w + x] = (x >= 40 && x < 56 && y >= 40 && y < 56);
            for (int c = 0; c < 3; ++c) {
                const float v = 0.4f + 0.002f * x;
                img[(y * w + x) * 3 + c] = v;
                dec[(y * w + x) * 3 + c] = v - 0.05f;          // the fp16 VAE runs dark
            }
        }
    const RoremFill::Level lv = RoremFill::level(img, hole, dec, w, h, 24, 8);
    for (int c = 0; c < 3; ++c) {
        QCOMPARE(lv.gain[c], 1.0f);                // a narrow ring: an offset alone
        QVERIFY(std::abs(lv.offset[c] - 0.05f) < 1e-3f);
    }
}

void TestModelMasks::anUnrelatedAnswerIsRefused()
{
    const int w = 64, h = 64;
    std::vector<float> img(size_t(w) * h * 3), other(img.size());
    std::vector<uint8_t> hole(size_t(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                img[(y * w + x) * 3 + c] = (x / 8 + y / 8) % 2 ? 0.8f : 0.2f;
                other[(y * w + x) * 3 + c] = (x / 8 + y / 8) % 2 ? 0.2f : 0.8f;
            }
    QString why;
    QVERIFY(RoremFill::plausible(img, hole, img, w, h, &why));
    QVERIFY(!RoremFill::plausible(img, hole, other, w, h, &why));
    QVERIFY(!why.isEmpty());
}

/* 200 queries, all "no object" but query 0, whose class is `cls` at probability set by
   `logit`, and whose mask is the top half of the square. */
static void synthetic(int cls, float logit, std::vector<float> &classes,
                      std::vector<float> &masks)
{
    using E = EomtScene;
    classes.assign(size_t(E::kQueries) * E::kClasses, 0.0f);
    masks.assign(size_t(E::kQueries) * E::kMaskSide * E::kMaskSide, -10.0f);
    for (int q = 0; q < E::kQueries; ++q) classes[size_t(q) * E::kClasses + 133] = 12.0f;
    classes[133] = 0.0f;
    classes[cls] = logit;
    for (int y = 0; y < E::kMaskSide / 2; ++y)
        for (int x = 0; x < E::kMaskSide; ++x) masks[size_t(y) * E::kMaskSide + x] = 10.0f;
}

void TestModelMasks::eomtLabelsASureSky()
{
    std::vector<float> cls, msk;
    synthetic(EomtScene::kSkyClass, 20.0f, cls, msk);
    EomtScene::Labels L;
    EomtScene::label(cls, msk, 640, 640, 64, 64, L);
    QVERIFY(L.valid());
    QCOMPARE(int(L.labels[5 * 64 + 10]), int(EomtScene::kSkyClass));
    QCOMPARE(int(L.labels[50 * 64 + 10]), int(EomtScene::kUnlabeled));
    QVERIFY(L.sky[5 * 64 + 10] > 0.99f);
    const EomtScene::Gate g = EomtScene::skyGate(L);
    QVERIFY2(g.ok, qPrintable(g.why));
    QVERIFY(std::abs(g.area - 0.5f) < 0.05f);
    QVERIFY(!EomtScene::groupGate(L, EomtScene::Water).ok);   // nothing called water
}

void TestModelMasks::eomtDoubtsAnUnsureSky()
{
    /* A sky query kept but under 0.98: its pixels are DOUBT, and the gate refuses.
       Logit 7 against 133 classes at 0 is p = e^7 / (e^7 + 133) = 0.89 (13 was 0.9997,
       a SURE sky: the fixture, not the rule, was wrong). */
    std::vector<float> cls, msk;
    synthetic(EomtScene::kSkyClass, 7.0f, cls, msk);
    EomtScene::Labels L;
    EomtScene::label(cls, msk, 640, 640, 64, 64, L);
    QCOMPARE(int(L.labels[5 * 64 + 10]), int(EomtScene::kDoubt));
    QVERIFY(L.sky[5 * 64 + 10] < 1e-3f);
    QVERIFY(!EomtScene::skyGate(L).ok);
}

void TestModelMasks::sam3PhraseTableReads()
{
    QByteArray b;
    auto u32 = [&b](uint32_t v) { for (int i = 0; i < 4; ++i) b.append(char(v >> (8 * i))); };
    u32(1);
    const QByteArray text("face");
    b.append(char(text.size())); b.append(char(0));
    b.append(text);
    for (int k = 0; k < 32; ++k) b.append(char(k < 3 ? 0 : 1));
    for (int k = 0; k < 32 * 256; ++k) {
        const float f = 0.5f;
        uint32_t bits;
        std::memcpy(&bits, &f, 4);
        u32(bits);
    }
    std::vector<Sam3People::Phrase> out;
    QString why;
    QVERIFY2(Sam3People::parsePresets(b, out, &why), qPrintable(why));
    QCOMPARE(int(out.size()), 1);
    QCOMPARE(out[0].text, QString("face"));
    QCOMPARE(out[0].mask[0], 0.0f);
    QCOMPARE(out[0].mask[5], 1.0f);
    QCOMPARE(out[0].features.back(), 0.5f);
    QVERIFY(!Sam3People::parsePresets(b.left(b.size() - 1), out, &why));   // truncated
    QVERIFY(!Sam3People::parsePresets(b + "x", out, &why));               // trailing
}

void TestModelMasks::sam3SquareIsGreycards()
{
    const float box[4] = {100, 100, 140, 160};
    /* 1.3 x 60 is under the 256 floor; centered at (120,130), moved inside the frame. */
    QCOMPARE(Sam3People::square(box, 1.3, 1000, 1000, 256.0), QRect(0, 2, 256, 256));
    const float big[4] = {400, 400, 600, 500};
    QCOMPARE(Sam3People::square(big, 1.3, 1000, 1000, 256.0), QRect(370, 320, 260, 260));
}

void TestModelMasks::sam3ComponentsSplitTwoEyes()
{
    const int s = 32;
    std::vector<float> m(size_t(s) * s, 0.0f);
    for (int y = 10; y < 14; ++y) {
        for (int x = 4; x < 10; ++x) m[y * s + x] = 0.9f;
        for (int x = 20; x < 28; ++x) m[y * s + x] = 0.9f;
    }
    m[30 * s + 30] = 0.9f;                         // a speck under three cells: dropped
    const auto cs = Sam3People::components(m, s, 0.5f);
    QCOMPARE(int(cs.size()), 2);
    QCOMPARE(cs[0], QRect(4, 10, 6, 4));
    QCOMPARE(cs[1], QRect(20, 10, 8, 4));
}

void TestModelMasks::modelMaskTable()
{
    /* Every entry round-trips through its paramsJson and names its files. */
    for (const ModelMask::Section &s : ModelMask::sections())
        for (const ModelMask::Entry &e : s.entries) {
            const QString j = ModelMask::paramsJson(e.model, e.part);
            QCOMPARE(ModelMask::label(j), QString::fromUtf8(e.label));
            QVERIFY(!ModelMask::files(e.model).isEmpty());
        }
    QVERIFY(ModelMask::isSam21Object(R"({"size":8,"strokes":[],"model":"sam2.1s"})"));
    QVERIFY(!ModelMask::isSam21Object(R"({"size":8,"strokes":[]})"));
    /* The SAM 3 parts' ids are the phrases the table holds. */
    QVERIFY(ModelMask::find("sam3", "iris of the eye"));
    QVERIFY(ModelMask::find("eomt", "foliage"));
}

void TestModelMasks::inpaintEngineRoundTrips()
{
    using namespace FillSpotGeom;
    std::vector<Stroke> st{{0.05, false, {0.5, 0.5, 0.6, 0.6}}};
    /* Patch writes no "engine": an Inpaint area saved before Fast/Best reads the same. */
    QVERIFY(!toJson(0.0, Object, st).contains("engine"));
    QCOMPARE(parse(toJson(0.0, Object, st)).engine, int(Patch));
    for (int e : {int(Fast), int(Best)}) {
        const Parsed p = parse(toJson(0.0, Object, st, e));
        QCOMPARE(p.kind, int(Object));
        QCOMPARE(p.engine, e);
    }
    /* Only Inpaint has an engine; Fill ignores one. */
    QVERIFY(!toJson(0.0, Fill, st, Best).contains("engine"));
    QCOMPARE(parse(toJson(0.0, Fill, st, Best)).engine, int(Patch));
    /* The greycard trial's "remove" kind (until 2026-11-30) is Inpaint, Fast. */
    const Parsed old = parse(R"({"feather":0,"kind":"remove","strokes":[{"size":0.05,)"
                             R"("erase":false,"pts":[0.5,0.5,0.6,0.6]}]})");
    QCOMPARE(old.kind, int(Object));
    QCOMPARE(old.engine, int(Fast));
    QVERIFY(isPaintArea(old.kind));
    QCOMPARE(int(RoremFill::steps(Fast)), int(RoremFill::Steps::Lcm4));
    QCOMPARE(int(RoremFill::steps(Best)), int(RoremFill::Steps::Euler25));
}

QTEST_MAIN(TestModelMasks)
#include "tst_modelmasks.moc"
