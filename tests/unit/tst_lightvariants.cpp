#include <QtTest>

#include <QSet>
#include "Develop/lightvariants.h"

/*
    The ready-made Lighting masks (Develop/lightvariants.h): each one is made of ordinary
    submasks and sliders that survive a sidecar, asks for every model it needs, and gives
    photos of any white balance the same warmth.
*/
class TestLightVariants : public QObject
{
    Q_OBJECT
private slots:
    void theTable();
    void partsAreOnesTheMenuOffers();
    void theLightComesFirst();
    void sculptedIsTheShadeSide();
    void plainSetsNothing();
    void survivesASidecar();
    void warmthLooksTheSameInAnyLight();
    void warmthStaysOnTheSlider();
    void asksForEveryModelAtOnce();
    void startsOnTheBrighterSide_data();
    void startsOnTheBrighterSide();
};

using namespace LightVariants;

void TestLightVariants::theTable()
{
    QSet<QString> ids, labels;
    for (const Variant &v : all()) {
        ids << v.id;
        labels << v.label;
        QVERIFY2(*v.tip, v.id);
        QCOMPARE(v.model == nullptr, v.part == nullptr);
        QCOMPARE(v.model == nullptr, v.nothing == nullptr);     // a part can be missing
        for (const char *name : {"birefnet", "sam", "eomt", "moge"})
            QVERIFY(!(QString(v.label) + v.tip + (v.nothing ? v.nothing : ""))
                         .contains(name, Qt::CaseInsensitive));
        QCOMPARE(find(v.id), &v);
    }
    QCOMPARE(ids.size(), all().size());
    QCOMPARE(labels.size(), all().size());
    QCOMPARE(QString(all().first().id), QString(kPlain));
    QVERIFY(!find(QString()));
}

void TestLightVariants::partsAreOnesTheMenuOffers()
{
    /* So the submask has a name in the list, and can be made by hand. */
    for (const Variant &v : all())
        if (v.model) QVERIFY2(ModelMask::find(v.model, v.part), v.id);
}

void TestLightVariants::theLightComesFirst()
{
    for (const Variant &v : all()) {
        const auto c = components(v);
        QCOMPARE(c.size(), v.model ? 2 : 1);
        QCOMPARE(c[0].tool, int(MaskTool::Lighting));
        QCOMPARE(c[0].op, int(MaskOp::Add));
        QCOMPARE(c[0].feather, 50.0f);
        QCOMPARE(c[0].paramsJson, LightMask::defaultParams());
        if (!v.model) continue;
        QCOMPARE(c[1].tool, int(MaskTool::Model));
        QCOMPARE(c[1].op, int(MaskOp::Intersect));
        QVERIFY(!c[1].inverted);
        QCOMPARE(c[1].feather, 0.0f);
    }
}

void TestLightVariants::sculptedIsTheShadeSide()
{
    const Variant *v = find("sculpted");
    QVERIFY(v && v->exposure < 0.0f);
    QVERIFY(components(*v)[0].inverted);
    for (const Variant &o : all())
        if (&o != v) QVERIFY(!components(o)[0].inverted && o.exposure >= 0.0f);
}

void TestLightVariants::plainSetsNothing()
{
    for (const char *id : {kPlain, "subject", "person"}) {
        const Variant *v = find(id);
        QVERIFY(v && !v->hasLook());
        EditParams p;
        applyLook(*v, 5500.0f, 4.0f, p);
        QVERIFY2(p == EditParams(), id);
    }
    QVERIFY(find("warm")->hasLook() && find("sculpted")->hasLook());
}

void TestLightVariants::survivesASidecar()
{
    for (const Variant &v : all()) {
        EditStack s;
        s.scopes << EditScope() << EditScope();
        s.scopes[1].name = v.label;
        s.scopes[1].components = components(v);
        applyLook(v, 5500.0f, 4.0f, s.scopes[1].params);
        const EditStack r = EditStack::fromBase64(s.toBase64());
        QCOMPARE(r.scopes.size(), 2);
        QVERIFY2(r.scopes[1].params == s.scopes[1].params, v.id);
        const auto &a = s.scopes[1].components, &b = r.scopes[1].components;
        QCOMPARE(b.size(), a.size());
        for (int i = 0; i < a.size(); ++i) {
            QCOMPARE(b[i].tool, a[i].tool);
            QCOMPARE(b[i].op, a[i].op);
            QCOMPARE(b[i].inverted, a[i].inverted);
            QCOMPARE(b[i].feather, a[i].feather);
            QCOMPARE(b[i].paramsJson, a[i].paramsJson);
        }
    }
}

void TestLightVariants::warmthLooksTheSameInAnyLight()
{
    const float want = find("warm")->warmer;
    for (float k : {2800.0f, 4000.0f, 5500.0f, 7500.0f}) {
        EditParams p;
        applyLook(*find("warm"), k, -7.0f, p);
        QVERIFY(p.temp > k);                                    // higher renders warmer
        QVERIFY(std::abs((1.0e6f / k - 1.0e6f / p.temp) - want) < 0.1f);
        QCOMPARE(p.tint, -7.0f);
        QCOMPARE(p.wbPreset, int(WhiteBalance::Preset::Custom));
    }
}

void TestLightVariants::warmthStaysOnTheSlider()
{
    for (float k : {2000.0f, 20000.0f, 28000.0f, 30000.0f, 50000.0f}) {
        const float w = warmed(k, 35.0f);
        QVERIFY(w >= k && w <= WhiteBalance::kMaxKelvin);
    }
}

void TestLightVariants::asksForEveryModelAtOnce()
{
    for (const Variant &v : all()) {
        const auto need = files(v);
        QVERIFY(need.contains(ModelStore::Model::SurfaceNormals));
        QCOMPARE(need.size(), 1 + (v.model ? ModelMask::files(v.model).size() : 0));
    }
}

/* A ball for a face, its left half lit by `left` and its right by `right`. */
void TestLightVariants::startsOnTheBrighterSide_data()
{
    QTest::addColumn<double>("left");
    QTest::addColumn<double>("right");
    QTest::addColumn<double>("face");       // how much of the frame, from the middle
    QTest::addColumn<double>("az");
    const double upperLeft = LightMask::kDefaultAz, upperRight = -45.0;
    QTest::newRow("left") << 0.5 << 0.1 << 1.0 << upperLeft;
    QTest::newRow("right") << 0.1 << 0.5 << 1.0 << upperRight;
    QTest::newRow("even") << 0.3 << 0.3 << 1.0 << upperLeft;
    QTest::newRow("hardly right") << 0.3 << 0.32 << 1.0 << upperLeft;
    QTest::newRow("no face") << 0.1 << 0.5 << 0.0 << upperLeft;
    QTest::newRow("dark left") << 0.0 << 0.5 << 1.0 << upperRight;
}

void TestLightVariants::startsOnTheBrighterSide()
{
    QFETCH(double, left);
    QFETCH(double, right);
    QFETCH(double, face);
    QFETCH(double, az);
    LightMask::NormalRef r;
    r.w = r.h = 64;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            const float nx = (x - 31.5f) / 32.0f, ny = (y - 31.5f) / 32.0f;
            const float d = nx * nx + ny * ny;
            for (float c : {nx, ny, std::sqrt(std::max(0.0f, 1.0f - d)),
                            d < 1.0f ? 1.0f : 0.0f}) r.n.push_back(c);
        }
    const double got = azFromBrighterSide(r,
        [face](double x, double) { return std::abs(x - 0.5) * 2.0 < face ? 1.0f : 0.0f; },
        [left, right](double x, double) { return x < 0.5 ? left : right; });
    QCOMPARE(got, az);
    /* And it reaches the submask, still a light from above. */
    const auto c = components(*find("sculpted"), got);
    const LightMask::Light l = LightMask::fromJson(c[0].paramsJson, 50.0);
    QVERIFY(l.y < 0.0f && (az == -45.0 ? l.x > 0.0f : l.x < 0.0f));
}

QTEST_GUILESS_MAIN(TestLightVariants)
#include "tst_lightvariants.moc"
