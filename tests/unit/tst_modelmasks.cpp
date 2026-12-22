#include <QtTest>
#include <cmath>
#include <cstring>
#include <numeric>
#include "Utilities/inference/eomtscene.h"
#include "Utilities/inference/sam3people.h"
#include "Utilities/inference/cliptokenizer.h"
#include "Develop/modelmask.h"
#include "Develop/fillspot.h"

/*
    The models ported from greycard, without their weights: the parts that are
    arithmetic. EoMT's labeling and gates on synthetic logits; SAM 3's phrase table, crop
    square and components; CLIP's tokenizer for Custom (SAM 3); the Model mask table; and
    an Inpaint area saved by the
    retired Fast/Best engines (or the trial's "remove" kind) still reads as Inpaint.
*/
class TestModelMasks : public QObject
{
    Q_OBJECT
private slots:
    void eomtLabelsASureSky();
    void eomtDoubtsAnUnsureSky();
    void sam3PhraseTableReads();
    void sam3SquareIsGreycards();
    void sam3ComponentsSplitTwoEyes();
    void clipTokenizerMatchesHuggingFace();
    void modelMaskTable();
    void customMaskLabelAndFiles();
    void retiredInpaintEnginesReadAsInpaint();
};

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
    QVERIFY(!EomtScene::groupGate(L, EomtScene::Water).ok);   // nothing called water
}

void TestModelMasks::eomtDoubtsAnUnsureSky()
{
    /* A sky query kept but under 0.98: its pixels are DOUBT.
       Logit 7 against 133 classes at 0 is p = e^7 / (e^7 + 133) = 0.89 (13 was 0.9997,
       a SURE sky: the fixture, not the rule, was wrong). */
    std::vector<float> cls, msk;
    synthetic(EomtScene::kSkyClass, 7.0f, cls, msk);
    EomtScene::Labels L;
    EomtScene::label(cls, msk, 640, 640, 64, 64, L);
    QCOMPARE(int(L.labels[5 * 64 + 10]), int(EomtScene::kDoubt));
    QVERIFY(L.sky[5 * 64 + 10] < 1e-3f);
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

void TestModelMasks::clipTokenizerMatchesHuggingFace()
{
    const QString merges = QFINDTESTDATA("../fixtures/clip/merges.txt");
    QVERIFY2(!merges.isEmpty(), "tests/fixtures/clip/merges.txt not found");
    ClipTokenizer t;
    QString why;
    QVERIFY2(t.load(merges, &why), qPrintable(why));
    /* Hugging Face's CLIP tokenizer (tokenizers 0.22, SAM 3's tokenizer.json), with the
       start and end tokens. "face" is greycard's table's first phrase. */
    const QVector<QPair<QString, std::vector<int64_t>>> want = {
        {"face", {49406, 1710, 49407}},
        {"red umbrella", {49406, 736, 17143, 49407}},
        {"Golden Retriever's  ears", {49406, 3878, 28394, 568, 9861, 49407}},
        {QString::fromUtf8("caf\xc3\xa9 sign"), {49406, 15304, 2292, 49407}},
        {"2 dogs", {49406, 273, 3255, 49407}},
        {"the sky!!", {49406, 518, 2390, 748, 49407}},
        {"yellow-tailed cockatoo", {49406, 4481, 268, 20626, 622, 916, 527, 2822, 49407}},
        {QString::fromUtf8("na\xc3\xafve \xc3\x86ON"), {49406, 1097, 35689, 563, 42495, 525, 49407}},
        {QString::fromUtf8("\xe6\x97\xa5\xe6\x9c\xac\xe3\x81\xae\xe5\xaf\xba"),
         {49406, 39121, 44353, 21575, 161, 107, 374, 49407}},
        {"person on the left", {49406, 2533, 525, 518, 1823, 49407}},
    };
    for (const auto &[text, ids] : want) {
        std::vector<int64_t> got = t.encode(text, 32);
        QCOMPARE(int(got.size()), 32);
        QVERIFY(std::all_of(got.begin() + ids.size(), got.end(), [](int64_t v) { return v == 0; }));
        got.resize(ids.size());
        QVERIFY2(got == ids, qPrintable(text));
    }
    /* Too long: cut to 30 tokens, the end token last. */
    bool truncated = false;
    const std::vector<int64_t> l = t.encode(QString("word ").repeated(40), 32, &truncated);
    QVERIFY(truncated);
    QCOMPARE(l.front(), ClipTokenizer::kStart);
    QCOMPARE(l.back(), ClipTokenizer::kEnd);
}

void TestModelMasks::customMaskLabelAndFiles()
{
    const QString j = ModelMask::paramsJson(ModelMask::kSam3Text, "red car");
    QVERIFY(ModelMask::isCustom(j));
    QVERIFY(!ModelMask::isCustom(ModelMask::paramsJson("sam3", "hair")));
    QCOMPARE(ModelMask::label(j), QString::fromUtf8("\xe2\x80\x9cred car\xe2\x80\x9d"));
    QCOMPARE(ModelMask::label(ModelMask::paramsJson(ModelMask::kSam3Text, "")),
             QString(ModelMask::kCustomLabel));
    /* The People parts' files, and the language encoder with its merge list. */
    const auto f = ModelMask::files(ModelMask::kSam3Text);
    for (const auto m : ModelMask::files("sam3")) QVERIFY(f.contains(m));
    QVERIFY(f.contains(ModelStore::Model::Sam3Language));
    QVERIFY(f.contains(ModelStore::Model::ClipMerges));
    QVERIFY(!ModelMask::files("sam3").contains(ModelStore::Model::Sam3Language));
}

void TestModelMasks::modelMaskTable()
{
    /* Every entry round-trips through its paramsJson and names its files, and nothing
       the user reads names a model. */
    static const QRegularExpression named("birefnet|eomt|\\bsam\\b|skyseg",
                                          QRegularExpression::CaseInsensitiveOption);
    QVERIFY(!QString(ModelMask::kCustomLabel).contains(named));
    for (const ModelMask::Section &s : ModelMask::sections()) {
        QVERIFY2(!QString(s.heading).contains(named), s.heading);
        for (const ModelMask::Entry &e : s.entries) {
            const QString j = ModelMask::paramsJson(e.model, e.part);
            QCOMPARE(ModelMask::label(j), QString::fromUtf8(e.label));
            QVERIFY2(!QString(e.label).contains(named) && !QString(e.tip).contains(named),
                     e.label);
            QVERIFY(!ModelMask::files(e.model).isEmpty());
        }
    }
    /* A mask from a model this build lacks is named for its part alone. */
    QCOMPARE(ModelMask::label(ModelMask::paramsJson("sam9", "hat")), QString("hat"));
    QVERIFY(ModelMask::isSam21Object(R"({"size":8,"strokes":[],"model":"sam2.1s"})"));
    QVERIFY(!ModelMask::isSam21Object(R"({"size":8,"strokes":[]})"));
    /* The SAM 3 parts' ids are the phrases the table holds. */
    QVERIFY(ModelMask::find("sam3", "iris of the eye"));
    QVERIFY(ModelMask::find("eomt", "foliage"));
}

void TestModelMasks::retiredInpaintEnginesReadAsInpaint()
{
    using namespace FillSpotGeom;
    std::vector<Stroke> st{{0.05, false, {0.5, 0.5, 0.6, 0.6}}};
    /* No "engine" is written any more. */
    QVERIFY(!toJson(0.0, Object, st).contains("engine"));
    /* An area saved by Fast or Best (2026-11-30 to 2026-12-01) is an Inpaint area. */
    for (const char *e : {"fast", "best"}) {
        const Parsed p = parse(QString(R"({"feather":0,"kind":"object","engine":"%1",)"
                                       R"("strokes":[{"size":0.05,"erase":false,)"
                                       R"("pts":[0.5,0.5,0.6,0.6]}]})").arg(e));
        QCOMPARE(p.kind, int(Object));
        QVERIFY(p.valid());
    }
    /* The greycard trial's "remove" kind (until 2026-11-30) is Inpaint. */
    const Parsed old = parse(R"({"feather":0,"kind":"remove","strokes":[{"size":0.05,)"
                             R"("erase":false,"pts":[0.5,0.5,0.6,0.6]}]})");
    QCOMPARE(old.kind, int(Object));
    QVERIFY(isPaintArea(old.kind));
}

QTEST_MAIN(TestModelMasks)
#include "tst_modelmasks.moc"
