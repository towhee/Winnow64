#include <QtTest>

#include "Develop/editrotate.h"
#include "Develop/lightmask.h"
#include "Develop/lightshadow.h"
#include "Utilities/normalpredictor.h"
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/*
    The Lighting submask (Develop/lightmask.h), mostly on a synthetic SPHERE: every
    direction a surface can face, in one picture, with the answer known. Then what the
    settings promise, the stored form, a photo turned with its light, Shadows and Reach on
    a ball in front of a wall (Develop/lightshadow.h), and NormalPredictor's
    clean-up of the model's answer.
*/

namespace {

constexpr int kSize = 201;

/* A sphere filling most of the frame, on "sky" (no surface). A frame
   wider than high changes shape in a quarter turn. */
LightMask::NormalRef sphere(int w = kSize, int h = kSize)
{
    LightMask::NormalRef r;
    r.w = w;
    r.h = h;
    r.n.assign(size_t(w) * h * 4, 0.0f);
    const double R = std::min(w, h) * 0.45;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float *p = &r.n[(size_t(y) * w + x) * 4];
            const double nx = (x - (w - 1) / 2.0) / R, ny = (y - (h - 1) / 2.0) / R;
            const double d = nx * nx + ny * ny;
            if (d < 1.0) {
                p[0] = float(nx);
                p[1] = float(ny);
                p[2] = float(std::sqrt(1.0 - d));
                p[3] = 1.0f;
            }
            else p[2] = 1.0f;
        }
    return r;
}

LightMask::NormalRef wall(float x, float y, float z)
{
    const float len = std::sqrt(x * x + y * y + z * z);
    LightMask::NormalRef r;
    r.w = r.h = 16;
    for (int k = 0; k < 256; ++k)
        for (float v : {x / len, y / len, z / len, 1.0f}) r.n.push_back(v);
    return r;
}

float at(const LightMask::NormalRef &r, const LightMask::Light &l, double x, double y,
         bool inverted = false)
{
    return LightMask::coverage(r, l, x, y, inverted);
}

/* The light with the starting settings, from one side. */
LightMask::Light from(double az, double el)
{
    return LightMask::make(az, el, 50, 0, 50);
}

/* The photo turned clockwise by `degrees`, as a rotated photo's shapes are built anew. */
LightMask::NormalRef turned(const LightMask::NormalRef &r, int degrees)
{
    LightMask::NormalRef o;
    const bool swap = degrees != 180;
    o.w = swap ? r.h : r.w;
    o.h = swap ? r.w : r.h;
    o.degrees = degrees;
    o.n.resize(r.n.size());
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            const float *p = &r.n[(size_t(y) * r.w + x) * 4];
            int X = x, Y = y;
            float nx = p[0], ny = p[1];
            if (degrees == 90)       { X = r.h - 1 - y; Y = x;           nx = -p[1]; ny = p[0]; }
            else if (degrees == 180) { X = r.w - 1 - x; Y = r.h - 1 - y; nx = -p[0]; ny = -p[1]; }
            else if (degrees == 270) { X = y;           Y = r.w - 1 - x; nx = p[1];  ny = -p[0]; }
            float *q = &o.n[(size_t(Y) * o.w + X) * 4];
            q[0] = nx; q[1] = ny; q[2] = p[2]; q[3] = p[3];
        }
    return o;
}

/* A ball 0.4 across at distance 1.5 in front of a wall at 1.75, seen by a camera of focal
   length kFocal long edges. The points lack kShift of their z, as the model's do. */
constexpr double kFocal = 1.2, kShift = 0.35;

LightMask::NormalRef scene(std::vector<float> &points, int w = 320, int h = 240)
{
    LightMask::NormalRef r;
    r.w = w;
    r.h = h;
    points.clear();
    const double L = std::max(w, h), R = 0.2, C = 1.5;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double u = (x + 0.5 - w / 2.0) / L / kFocal;
            const double v = (y + 0.5 - h / 2.0) / L / kFocal;
            /* The ray (u, v, 1) t against the ball, else the wall. */
            const double a = u * u + v * v + 1, d = C * C - a * (C * C - R * R);
            const double t = d > 0 ? (C - std::sqrt(d)) / a : 1.75;
            const double X = u * t, Y = v * t;
            if (d > 0) for (double n : {X / R, Y / R, (C - t) / R, 1.0})
                r.n.push_back(float(n));
            else for (float n : {0.0f, 0.0f, 1.0f, 1.0f}) r.n.push_back(n);
            for (double p : {X, Y, t - kShift}) points.push_back(float(p));
        }
    return r;
}

std::shared_ptr<const LightMask::NormalRef> preparedScene()
{
    std::vector<float> points;
    auto r = std::make_shared<LightMask::NormalRef>(scene(points));
    LightShadow::prepare(*r, points);
    return r;
}

/* The mask on the wall, `along` long edges right of the ball's middle. */
double onWall(const std::shared_ptr<const LightMask::NormalRef> &r,
              const LightMask::Light &l, double along)
{
    const auto shadows = LightShadow::mapFor(r, l);
    return LightMask::coverage(*r, l, 0.5 + along, 0.5, false, shadows.get());
}

} // namespace

class TestLightMask : public QObject
{
    Q_OBJECT

private slots:
    void lightsTheSideItComesFrom_data();
    void lightsTheSideItComesFrom();
    void fromTheCameraAndFromBehind();
    void startingLightFadesToNothingPastSideOn();
    void aFlatWallIsEven();
    void spreadAndAmbientOnlyAdd();
    void featherZeroIsAHardEdge();
    void facingTheLightIsAlwaysFull();
    void skyIsNeverLit();
    void aPhotoOfOnlySkyHasNoSurface();
    void aFullStoreKeepsThePhotoOnScreen();
    void theCameraIsFoundFromThePoints();
    void aShadowFallsAwayFromTheLight();
    void noShadowWithoutASide();
    void nothingShadesItself();
    void shadowsAreLeftAloneAtZero();
    void theRenderAndTheOverlayShareShadows();
    void reachLightsWhatIsClose();
    void withoutDistancesNothingChanges();
    void invertIsTheComplement();
    void missingKeysAreTheDefaults();
    void anOutlineDoesNotTakeTheSkysNormal();
    void turnsWithThePhoto_data();
    void turnsWithThePhoto();
    void aMapFromBeforeARotationDoesNotFit();
    void finishRemovesTheGridAndKeepsAFold();
    void finishTurnsConfidenceIntoValidity();
    void theModelRuns();
};

void TestLightMask::lightsTheSideItComesFrom_data()
{
    QTest::addColumn<double>("az");
    QTest::addColumn<QPointF>("lit");           // a point on the side toward the light
    QTest::newRow("right") << 0.0    << QPointF(0.85, 0.5);
    QTest::newRow("below") << 90.0   << QPointF(0.5, 0.85);
    QTest::newRow("left")  << 180.0  << QPointF(0.15, 0.5);
    QTest::newRow("above") << -90.0  << QPointF(0.5, 0.15);
}

void TestLightMask::lightsTheSideItComesFrom()
{
    QFETCH(double, az);
    QFETCH(QPointF, lit);
    const auto s = sphere();
    const auto l = from(az, 20);
    const float toward = at(s, l, lit.x(), lit.y());
    const float away = at(s, l, 1.0 - lit.x(), 1.0 - lit.y());
    QVERIFY2(toward > 0.85f, qPrintable(QString::number(toward)));
    QVERIFY2(away < 0.02f, qPrintable(QString::number(away)));
}

void TestLightMask::fromTheCameraAndFromBehind()
{
    const auto s = sphere();
    const auto front = from(0, 90);
    QVERIFY(at(s, front, 0.5, 0.5) > 0.99f);
    QVERIFY(at(s, front, 0.5, 0.5) > at(s, front, 0.85, 0.5));
    QVERIFY(std::abs(at(s, front, 0.85, 0.5) - at(s, front, 0.15, 0.5)) < 1e-3f);
    /* Behind and to the right: a rim on that side, and nothing on the face of it. */
    const auto rim = from(0, -30);
    QCOMPARE(at(s, rim, 0.5, 0.5), 0.0f);
    QVERIFY(at(s, rim, 0.93, 0.5) > 0.5f);
    QCOMPARE(at(s, rim, 0.07, 0.5), 0.0f);
}

void TestLightMask::startingLightFadesToNothingPastSideOn()
{
    const auto l = LightMask::fromJson(LightMask::defaultParams(), 50);
    /* Upper left, toward the camera. */
    QVERIFY(l.x < 0 && l.y < 0 && l.z > 0);
    /* Walls turned away from the light step by step: full, falling all the way, gone. */
    float last = 1.1f;
    for (int deg = 0; deg <= 180; deg += 15) {
        const double a = deg * M_PI / 180.0;
        const auto side = LightMask::make(0, 0, 50, 0, 50);
        const float c = side.direct(float(std::cos(a)), float(std::sin(a)), 0);
        QVERIFY(c <= last);
        if (deg == 0)   QVERIFY(c > 0.999f);
        if (deg == 60)  QVERIFY2(c > 0.4f && c < 0.7f, qPrintable(QString::number(c)));
        if (deg == 90)  QVERIFY2(c > 0.0f && c < 0.05f, qPrintable(QString::number(c)));
        if (deg >= 105) QCOMPARE(c, 0.0f);
        last = c;
    }
}

void TestLightMask::aFlatWallIsEven()
{
    const auto w = wall(0.3f, -0.2f, 1.0f);
    const auto l = from(-135, 45);
    const float c = at(w, l, 0.5, 0.5);
    QVERIFY(c > 0.0f && c < 1.0f);
    for (double x = 0; x <= 1.0; x += 0.13)
        for (double y = 0; y <= 1.0; y += 0.17)
            QVERIFY(std::abs(at(w, l, x, y) - c) < 1e-5f);
}

void TestLightMask::spreadAndAmbientOnlyAdd()
{
    for (int feather : {0, 10, 50, 100})
        for (int step = 0; step < 100; step += 5)
            for (int deg = 0; deg <= 180; deg += 3) {
                const double a = deg * M_PI / 180.0;
                const float nx = float(std::cos(a)), ny = float(std::sin(a));
                const auto l0 = LightMask::make(0, 0, step, 0, feather);
                const auto l1 = LightMask::make(0, 0, step + 5, 0, feather);
                QVERIFY(l1.direct(nx, ny, 0) >= l0.direct(nx, ny, 0) - 1e-6f);
                const auto w = wall(nx, ny, 0);
                const auto a0 = LightMask::make(0, 0, 50, step, feather);
                const auto a1 = LightMask::make(0, 0, 50, step + 5, feather);
                QVERIFY(at(w, a1, 0.5, 0.5) >= at(w, a0, 0.5, 0.5) - 1e-6f);
            }
    /* Ambient 100 lights everything there is. */
    QVERIFY(at(wall(-1, 0, 0), LightMask::make(0, 0, 50, 100, 50), 0.5, 0.5) > 0.999f);
}

void TestLightMask::featherZeroIsAHardEdge()
{
    const auto l = LightMask::make(0, 0, 50, 0, 0);
    bool sawFull = false, sawNone = false;
    for (int deg = 0; deg <= 180; ++deg) {
        const double a = deg * M_PI / 180.0;
        const float c = l.direct(float(std::cos(a)), float(std::sin(a)), 0);
        QVERIFY(c == 0.0f || c == 1.0f);
        (c == 1.0f ? sawFull : sawNone) = true;
        if (c == 1.0f) QVERIFY(deg <= 63);
        else           QVERIFY(deg >= 63);
    }
    QVERIFY(sawFull && sawNone);
}

void TestLightMask::facingTheLightIsAlwaysFull()
{
    for (int spread = 0; spread <= 100; spread += 10)
        for (int feather = 0; feather <= 100; feather += 10) {
            const auto l = LightMask::make(30, 20, spread, 0, feather);
            QVERIFY(l.direct(l.x, l.y, l.z) > 0.999f);
        }
}

void TestLightMask::aFullStoreKeepsThePhotoOnScreen()
{
    const auto r = std::make_shared<const LightMask::NormalRef>(wall(0, 0, 1));
    LightMask::putRef("here", r);
    for (int i = 0; i < 40; ++i) {
        const QString other = QString("other %1").arg(i);
        LightMask::putRef(other, r, "here");
        QVERIFY(LightMask::getRef(other));
        QVERIFY2(LightMask::getRef("here"), qPrintable(other));
        QVERIFY(LightMask::refStore().size() <= 10);
    }
    LightMask::refStore().clear();
}

void TestLightMask::aPhotoOfOnlySkyHasNoSurface()
{
    LightMask::NormalRef r = sphere();
    QVERIFY(std::abs(r.surfaceShare() - M_PI * 0.45 * 0.45) < 0.01);
    QVERIFY(r.hasSurface());
    for (size_t k = 3; k < r.n.size(); k += 4) r.n[k] = 0.0f;
    QCOMPARE(r.surfaceShare(), 0.0);
    QVERIFY(!r.hasSurface());
    QVERIFY(!LightMask::NormalRef().hasSurface());
}

void TestLightMask::skyIsNeverLit()
{
    const auto s = sphere();
    QCOMPARE(at(s, from(-135, 45), 0.01, 0.01), 0.0f);
    QCOMPARE(at(s, LightMask::make(0, 90, 100, 100, 100), 0.01, 0.01), 0.0f);
}

void TestLightMask::invertIsTheComplement()
{
    const auto s = sphere();
    const auto l = LightMask::make(200, 30, 40, 10, 50);
    for (double x = 0; x <= 1.0; x += 0.09)
        for (double y = 0; y <= 1.0; y += 0.11)
            QVERIFY(std::abs(at(s, l, x, y) + at(s, l, x, y, true) - 1.0f) < 1e-5f);
}

void TestLightMask::missingKeysAreTheDefaults()
{
    const auto d = LightMask::fromJson(LightMask::defaultParams(), 50);
    for (const QString &json : {QString(), QString("{}"), QString("not json")}) {
        const auto l = LightMask::fromJson(json, 50);
        QCOMPARE(l.x, d.x);
        QCOMPARE(l.y, d.y);
        QCOMPARE(l.z, d.z);
        QCOMPARE(l.dark, d.dark);
        QCOMPARE(l.full, d.full);
        QCOMPARE(l.ambient, 0.0f);
        QCOMPARE(l.shadows, 0.0f);
        QCOMPARE(l.reach, 1.0f);
        QCOMPARE(d.shadows, 0.0f);
        QCOMPARE(d.reach, 1.0f);
    }
    QVERIFY(LightMask::fromJson(R"({"az":0,"el":0})", 50).x > 0.999f);
    /* Out of range is held, not wild. */
    QVERIFY(LightMask::fromJson(R"({"el":500})", 50).z > 0.999f);
}

void TestLightMask::theCameraIsFoundFromThePoints()
{
    std::vector<float> points;
    const auto r = scene(points);
    float focal = 0, shift = 0;
    QVERIFY(LightShadow::solveCamera(points, r.n, r.w, r.h, focal, shift));
    QVERIFY2(std::abs(focal - kFocal) < 0.01, qPrintable(QString::number(focal)));
    QVERIFY2(std::abs(shift - kShift) < 0.01, qPrintable(QString::number(shift)));
}

/* The ball's edge is 0.16 from its middle: the wall just past it is shaded on the side
   away from the light, and lit on the other. */
void TestLightMask::aShadowFallsAwayFromTheLight()
{
    const auto r = preparedScene();
    QVERIFY(r->hasDistances());
    for (int side : {1, -1}) {                          // from the right, then the left
        const double az = side > 0 ? 0 : 180;
        const auto none = LightMask::make(az, 60, 50, 0, 50);
        const auto full = LightMask::make(az, 60, 50, 0, 50, 100);
        const auto part = LightMask::make(az, 60, 50, 0, 50, 50);
        const double lit = onWall(r, none, -0.2 * side);
        QVERIFY(lit > 0.3);
        const double shaded = onWall(r, full, -0.2 * side);
        QVERIFY2(shaded < 0.6 * lit, qPrintable(QString("%1 of %2").arg(shaded).arg(lit)));
        const double middle = onWall(r, part, -0.2 * side);
        QVERIFY(std::abs(middle - (lit + shaded) / 2) < 1e-4);
        QVERIFY(std::abs(onWall(r, full, 0.2 * side) - lit) < 0.02);
        QVERIFY(std::abs(onWall(r, full, -0.45 * side) - lit) < 0.02);
    }
}

/* From the camera everything it sees is lit; from behind there are none by design. */
void TestLightMask::noShadowWithoutASide()
{
    const auto r = preparedScene();
    for (double el : {90.0, -20.0, -60.0}) {
        const auto l = LightMask::make(0, el, 50, 0, 50);
        const auto m = LightShadow::cast(*r, l.x, l.y, l.z);
        QCOMPARE(m.lit.size(), size_t(m.w) * m.h);
        for (float v : m.lit) QVERIFY(v > 0.99f);
    }
}

/* The lit half of the ball stays lit, right to its outline. */
void TestLightMask::nothingShadesItself()
{
    const auto r = preparedScene();
    const auto l = LightMask::make(0, 30, 50, 0, 50, 100);
    const auto m = LightShadow::cast(*r, l.x, l.y, l.z);
    for (double x = 0.0; x < 0.16; x += 0.01)
        QVERIFY2(LightMask::sampleMap(m.lit, m.w, m.h, 0.5 + x, 0.5) > 0.98f,
                 qPrintable(QString::number(x)));
}

void TestLightMask::shadowsAreLeftAloneAtZero()
{
    const auto r = preparedScene();
    QVERIFY(!LightShadow::mapFor(r, LightMask::make(0, 30, 50, 0, 50)));
    /* Ambient light is not from a side: a shadow leaves it. */
    const auto l = LightMask::make(0, 30, 50, 40, 50, 100);
    QVERIFY(onWall(r, l, -0.2) >= 0.4 - 1e-4);
}

void TestLightMask::theRenderAndTheOverlayShareShadows()
{
    const auto r = preparedScene();
    const auto l = LightMask::make(0, 30, 50, 0, 50, 100);
    const auto first = LightShadow::mapFor(r, l);
    QVERIFY(first);
    QCOMPARE(LightShadow::mapFor(r, LightMask::make(0, 30, 80, 20, 10, 40)), first);
    QVERIFY(LightShadow::mapFor(r, LightMask::make(5, 30, 50, 0, 50, 100)) != first);
    QVERIFY(LightShadow::mapFor(preparedScene(), l) != first);      // another photo
}

void TestLightMask::reachLightsWhatIsClose()
{
    const auto r = preparedScene();
    auto ball = [&](double reach) {
        return at(*r, LightMask::make(0, 90, 50, 0, 50, 0, reach), 0.5, 0.5); };
    auto back = [&](double reach) {
        return at(*r, LightMask::make(0, 90, 50, 30, 50, 0, reach), 0.95, 0.5); };
    QVERIFY(ball(100) > 0.99f && back(100) > 0.99f);
    QVERIFY(ball(40) > 0.99f);
    QVERIFY(ball(0) > 0.99f);                           // the closest is always reached
    QCOMPARE(back(0), 0.0f);                            // not even by Ambient
    QCOMPARE(back(40), 0.0f);
    float last = -1;
    for (int reach = 0; reach <= 100; reach += 5) {
        const float c = back(reach);
        QVERIFY(c >= last);
        last = c;
    }
}

/* A map with normals only, or points that say nothing, still lights as it always did. */
void TestLightMask::withoutDistancesNothingChanges()
{
    std::vector<float> points;
    auto r = std::make_shared<LightMask::NormalRef>(scene(points));
    QVERIFY(!LightShadow::prepare(*r, {}));
    QVERIFY(!LightShadow::prepare(*r, std::vector<float>(points.size(), 0.0f)));
    QVERIFY(!r->hasDistances());
    const auto plain = LightMask::make(0, 40, 50, 0, 50);
    const auto all = LightMask::make(0, 40, 50, 0, 50, 100, 0);
    QVERIFY(!LightShadow::mapFor(r, all));
    QCOMPARE(onWall(r, all, -0.2), onWall(r, plain, -0.2));
}

/* Half way between a surface and the sky, the normal is still the surface's. */
void TestLightMask::anOutlineDoesNotTakeTheSkysNormal()
{
    LightMask::NormalRef r;
    r.w = 2;
    r.h = 1;
    r.n = {1, 0, 0, 1,   -1, 0, 0, 0};
    const auto s = LightMask::sample(r, 0.5, 0);
    QVERIFY(s.x > 0.99f);
    QVERIFY(std::abs(s.valid - 0.5f) < 1e-5f);
}

void TestLightMask::turnsWithThePhoto_data()
{
    QTest::addColumn<int>("degrees");
    QTest::newRow("90")  << 90;
    QTest::newRow("180") << 180;
    QTest::newRow("270") << 270;
}

/* Turning the photo and its light together gives the turned mask. */
void TestLightMask::turnsWithThePhoto()
{
    QFETCH(int, degrees);
    const auto before = sphere(241, 161);
    const auto after = turned(before, degrees);
    const QString json = R"({"az":-150,"el":25,"spread":40,"ambient":5})";
    const QString moved = EditRotate::maskParams(int(MaskTool::Lighting), json, degrees);
    const auto l0 = LightMask::fromJson(json, 60), l1 = LightMask::fromJson(moved, 60);
    for (double x = 0.0; x <= 1.0; x += 0.05)
        for (double y = 0.0; y <= 1.0; y += 0.05) {
            const QPointF p = EditRotate::point(x, y, degrees);
            QVERIFY(std::abs(at(before, l0, x, y) - at(after, l1, p.x(), p.y())) < 2e-3f);
        }
}

void TestLightMask::aMapFromBeforeARotationDoesNotFit()
{
    auto r = sphere();
    QVERIFY(r.fits(0));
    QVERIFY(!r.fits(90));
    r.n.pop_back();
    QVERIFY(!r.fits(0));
}

/* A wall with the model's ripple beside a fold: the ripple goes, the fold stays. */
void TestLightMask::finishRemovesTheGridAndKeepsAFold()
{
    const int w = 240, h = 120;
    std::vector<float> n, surface(size_t(w) * h, 1.0f), out;
    auto ripple = [](int x) { return 0.02f * std::sin(x * 2.0f * float(M_PI) / 20.0f); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float nx = (x < 170 ? 0.0f : 0.7f) + ripple(x);
            n.insert(n.end(), {nx, 0.0f, std::sqrt(1.0f - nx * nx)});
        }
    NormalPredictor::finish(n, surface, w, h, out);
    QCOMPARE(out.size(), size_t(w) * h * 4);
    float most = 0.0f;
    for (int x = 30; x < 130; ++x) most = std::max(most, std::abs(out[(60 * w + x) * 4]));
    QVERIFY2(most < 0.008f, qPrintable(QString("ripple left: %1").arg(most)));
    QVERIFY(out[(60 * w + 167) * 4] < 0.1f);            // the fold is as sharp as it was
    QVERIFY(out[(60 * w + 172) * 4] > 0.6f);
    for (size_t k = 0; k < out.size(); k += 4)
        QVERIFY(std::abs(std::hypot(out[k], out[k + 1], out[k + 2]) - 1.0f) < 1e-3f);
}

void TestLightMask::finishTurnsConfidenceIntoValidity()
{
    const std::vector<float> n{0, 0, 1, 0, 0, 1, 0, 0, 1};
    std::vector<float> out;
    NormalPredictor::finish(n, {0.33f, 0.5f, 0.9f}, 3, 1, out);
    QCOMPARE(out[3], 0.0f);                             // an empty backdrop
    QVERIFY(std::abs(out[7] - 0.5f) < 1e-3f);
    QCOMPARE(out[11], 1.0f);
    NormalPredictor::finish(n, {0.5f}, 3, 1, out);      // sizes that do not agree
    QVERIFY(out.empty());
}

/*
    The real model, when WINNOW_TEST_NORMALS_MODEL names it: a shaded ball on a plain
    ground must come back round, whichever way the frame is shaped.
*/
void TestLightMask::theModelRuns()
{
    const QString path = qEnvironmentVariable("WINNOW_TEST_NORMALS_MODEL");
    if (path.isEmpty()) QSKIP("WINNOW_TEST_NORMALS_MODEL is not set");
    NormalPredictor model(path);
    if (!model.isLoaded()) QSKIP("no ONNX Runtime in this build, or the model did not load");
    for (const QSize size : {QSize(900, 600), QSize(600, 900)}) {
        QImage img(size, QImage::Format_RGB888);
        const double cx = size.width() / 2.0, cy = size.height() / 2.0, R = 210;
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x) {
                const double nx = (x - cx) / R, ny = (y - cy) / R, d = nx * nx + ny * ny;
                int v = 70 + 50 * y / size.height();
                if (d < 1.0) v = int(40 + 200 * std::max(0.0, -0.4 * nx - 0.5 * ny
                                                              + 0.77 * std::sqrt(1 - d)));
                img.setPixel(x, y, qRgb(v, v, qMin(255, v + 8)));
            }
        LightMask::NormalRef r;
        std::vector<float> points;
        QVERIFY(model.predict(img, r.n, points, r.w, r.h));
        QVERIFY(LightShadow::prepare(r, points));
        QVERIFY(r.focal > 0.4f && r.focal < 10.0f);
        /* The ball is closer than the top of the ground behind it. */
        QVERIFY(LightMask::sampleMap(r.deep, r.w, r.h, 0.5, 0.5)
                < LightMask::sampleMap(r.deep, r.w, r.h, 0.5, 0.03));
        QVERIFY(r.valid());
        QCOMPARE(QSize(r.w, r.h), size);
        auto normal = [&](double nx, double ny) {
            return LightMask::sample(r, (cx + nx * R) / size.width(),
                                     (cy + ny * R) / size.height());
        };
        QVERIFY(normal(0.75, 0).x > 0.35f);
        QVERIFY(normal(-0.75, 0).x < -0.35f);
        QVERIFY(normal(0, 0.75).y > 0.35f);
        QVERIFY(normal(0, -0.75).y < -0.35f);
        QVERIFY(normal(0, 0).z > 0.8f);                 // toward the camera, not away
        QVERIFY(normal(0, 0).valid > 0.9f);
    }
}

QTEST_GUILESS_MAIN(TestLightMask)
#include "tst_lightmask.moc"
