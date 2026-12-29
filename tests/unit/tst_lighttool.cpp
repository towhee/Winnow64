/*
    THE LIGHTING SUBMASK'S SUN (Develop/lighttool.h), driven as ImageView drives it, with no
    window. What has to hold: the light comes from where the sun is seen to be, on a
    straightened photo too; the sun is where the panel's sliders say; a drag changes only
    the direction and the height; and the arrow keys are taken only with the pointer on it.
*/

#include <QtTest>
#include <QKeyEvent>
#include <QPainter>
#include <QSignalSpy>
#include <cmath>

#include "Develop/lighttool.h"

namespace {

const QSizeF kFrame(4000, 3000);
constexpr double kZoom = 0.25;
double viewTurn = 0.0;              // how far the photo is straightened, degrees

QPointF spun(QPointF p, double deg)
{
    const double a = deg * 0.017453292519943295;
    return {p.x() * std::cos(a) - p.y() * std::sin(a),
            p.x() * std::sin(a) + p.y() * std::cos(a)};
}

ToolCanvas makeCanvas()
{
    ToolCanvas c;
    c.toView = [](QPointF n) {
        return spun(QPointF(n.x() * kFrame.width(), n.y() * kFrame.height()) * kZoom, viewTurn)
               + QPointF(50, 20);
    };
    c.toNorm = [](QPointF v) {
        const QPointF p = spun(v - QPointF(50, 20), -viewTurn) / kZoom;
        return QPointF(p.x() / kFrame.width(), p.y() / kFrame.height());
    };
    c.frame = [] { return kFrame; };
    c.update = [] {};
    c.pictureInView = [] { return QRectF(50, 20, 1000, 750); };
    return c;
}

QString light(double az, double el)
{
    return QString(R"({"az":%1,"el":%2,"spread":40,"ambient":7})").arg(az).arg(el);
}
double value(const QString &params, const char *key)
{
    return QJsonDocument::fromJson(params.toUtf8()).object().value(key).toDouble(-999);
}
double lengthOf(QPointF v) { return std::hypot(v.x(), v.y()); }

QKeyEvent keyOf(int k, Qt::KeyboardModifiers m = Qt::NoModifier)
{
    return QKeyEvent(QEvent::KeyPress, k, m);
}

} // namespace

class TestLightTool : public QObject
{
    Q_OBJECT

private slots:
    void init() { viewTurn = 0.0; }
    void theSunIsWhereTheLightIs_data();
    void theSunIsWhereTheLightIs();
    void whereItIsDraggedIsWhatItMeans();
    void everyDegreeComesBack();
    void aStraightenedPhotoAimsAsSeen();
    void aDragKeepsTheGripAndTheOtherSettings();
    void shiftKeepsTheDirection();
    void farOutIsStraightBehind();
    void aPressBesideTheSunIsNotIts();
    void aPressThatDoesNotMoveChangesNothing();
    void doubleClickGoesBackToTheStart();
    void arrowsOnlyWithThePointerOnIt();
    void hiddenItCannotBeTaken();
    void aRebuiltPanelDoesNotStopADrag();
    void theSlidersMoveAndShowIt();
    void paints();
};

void TestLightTool::theSunIsWhereTheLightIs_data()
{
    QTest::addColumn<double>("az");
    QTest::addColumn<double>("el");
    QTest::addColumn<QPointF>("at");            // from the center, in dome radii
    QTest::newRow("camera")      << 0.0    << 90.0  << QPointF(0, 0);
    QTest::newRow("right side")  << 0.0    << 0.0   << QPointF(1, 0);
    QTest::newRow("below, half") << 90.0   << 45.0  << QPointF(0, 0.5);
    QTest::newRow("left side")   << 180.0  << 0.0   << QPointF(-1, 0);
    QTest::newRow("above, half") << -90.0  << 45.0  << QPointF(0, -0.5);
    QTest::newRow("behind")      << 0.0    << -90.0 << QPointF(1.5, 0);
    QTest::newRow("rim")         << -90.0  << -45.0 << QPointF(0, -1.25);
}

void TestLightTool::theSunIsWhereTheLightIs()
{
    QFETCH(double, az);
    QFETCH(double, el);
    QFETCH(QPointF, at);
    LightTool t(makeCanvas());
    t.begin(light(az, el));
    QCOMPARE(t.center(), QPointF(550, 395));
    QVERIFY(lengthOf(t.sunAt() - t.center() - at * t.radius()) < 1e-6);
}

void TestLightTool::whereItIsDraggedIsWhatItMeans()
{
    LightTool t(makeCanvas());
    t.begin(light(0, 0));
    QVERIFY(t.press(t.sunAt()));
    t.move(t.center() + QPointF(0, -0.5) * t.radius(), Qt::NoModifier);
    QCOMPARE(value(t.params(), "az"), -90.0);
    QCOMPARE(value(t.params(), "el"), 45.0);
    /* The mask's light then comes from above, and toward the camera. */
    const auto l = LightMask::fromJson(t.params(), 50);
    QVERIFY(std::abs(l.x) < 1e-6 && l.y < -0.7f && l.z > 0.7f);
    t.move(t.center() + QPointF(-1.25, 0) * t.radius(), Qt::NoModifier);
    QCOMPARE(value(t.params(), "az"), 180.0);
    QCOMPARE(value(t.params(), "el"), -45.0);
    t.release();
}

/* Dropping the sun exactly where it is drawn is the light it was drawn for. */
void TestLightTool::everyDegreeComesBack()
{
    LightTool t(makeCanvas());
    for (double turn : {0.0, 7.0})
        for (int az = -179; az <= 180; az += 7)
            for (int el = -90; el < 90; el += 6) {
                viewTurn = turn;
                t.begin(light(az, el));
                const QPointF at = t.sunAt();
                t.begin(light(20, 30));
                QVERIFY(t.press(t.sunAt()));
                t.move(at, Qt::NoModifier);
                t.release();
                QCOMPARE(value(t.params(), "az"), double(az));
                QCOMPARE(value(t.params(), "el"), double(el));
            }
}

void TestLightTool::aStraightenedPhotoAimsAsSeen()
{
    viewTurn = 10.0;                // the photo's own right points 10 degrees down
    LightTool t(makeCanvas());
    t.begin(light(20, 0));
    QVERIFY(t.press(t.sunAt()));
    t.move(t.center() + QPointF(t.radius(), 0), Qt::NoModifier);
    QCOMPARE(value(t.params(), "az"), -10.0);
    QVERIFY(lengthOf(t.sunAt() - t.center() - QPointF(t.radius(), 0)) < 1e-6);
}

void TestLightTool::aDragKeepsTheGripAndTheOtherSettings()
{
    LightTool t(makeCanvas());
    QSignalSpy shaped(&t, &LightTool::shaped), op(&t, &LightTool::opStarted);
    t.begin(light(-135, 45));
    const QPointF grip(6, -5);
    QVERIFY(t.press(t.sunAt() + grip));
    QCOMPARE(op.count(), 1);
    t.move(t.sunAt() + grip, Qt::NoModifier);           // no jump
    QCOMPARE(shaped.count(), 0);
    t.move(t.center() + QPointF(t.radius(), 0) + grip, Qt::NoModifier);
    QCOMPARE(shaped.count(), 1);
    QCOMPARE(shaped.last().at(1).toBool(), false);
    t.release();
    QCOMPARE(shaped.count(), 2);
    QCOMPARE(shaped.last().at(1).toBool(), true);
    const QString now = shaped.last().at(0).toString();
    QCOMPARE(value(now, "az"), 0.0);
    QCOMPARE(value(now, "el"), 0.0);
    QCOMPARE(value(now, "spread"), 40.0);
    QCOMPARE(value(now, "ambient"), 7.0);
}

void TestLightTool::shiftKeepsTheDirection()
{
    LightTool t(makeCanvas());
    t.begin(light(0, 45));
    QVERIFY(t.press(t.sunAt()));
    t.move(t.center() + QPointF(1.0, 0.4) * t.radius(), Qt::ShiftModifier);
    QCOMPARE(value(t.params(), "az"), 0.0);
    QCOMPARE(value(t.params(), "el"), 0.0);
    /* Past the center it stops there rather than come out on the other side. */
    t.move(t.center() - QPointF(0.8, 0) * t.radius(), Qt::ShiftModifier);
    QCOMPARE(value(t.params(), "az"), 0.0);
    QCOMPARE(value(t.params(), "el"), 90.0);
}

void TestLightTool::farOutIsStraightBehind()
{
    LightTool t(makeCanvas());
    t.begin(light(0, 0));
    QVERIFY(t.press(t.sunAt()));
    t.move(t.center() + QPointF(900, 0), Qt::NoModifier);
    QCOMPARE(value(t.params(), "el"), -90.0);
}

void TestLightTool::aPressBesideTheSunIsNotIts()
{
    LightTool t(makeCanvas());
    QSignalSpy op(&t, &LightTool::opStarted);
    t.begin(light(-135, 45));
    QVERIFY(!t.press(t.center()));
    QVERIFY(!t.isDown());
    QVERIFY(!t.doubleClick(t.center()));
    QCOMPARE(op.count(), 0);
}

void TestLightTool::aPressThatDoesNotMoveChangesNothing()
{
    LightTool t(makeCanvas());
    QSignalSpy shaped(&t, &LightTool::shaped);
    t.begin(light(-135, 45));
    QVERIFY(t.press(t.sunAt()));
    t.release();
    QVERIFY(!t.isDown());
    QCOMPARE(shaped.count(), 0);
}

void TestLightTool::doubleClickGoesBackToTheStart()
{
    LightTool t(makeCanvas());
    QSignalSpy shaped(&t, &LightTool::shaped);
    t.begin(light(80, -20));
    QVERIFY(t.doubleClick(t.sunAt()));
    QCOMPARE(shaped.count(), 1);
    QCOMPARE(value(t.params(), "az"), LightMask::kDefaultAz);
    QCOMPARE(value(t.params(), "el"), LightMask::kDefaultEl);
    QCOMPARE(value(t.params(), "spread"), 40.0);
}

void TestLightTool::arrowsOnlyWithThePointerOnIt()
{
    LightTool t(makeCanvas());
    QKeyEvent right = keyOf(Qt::Key_Right), far = keyOf(Qt::Key_Right, Qt::ShiftModifier);
    QKeyEvent up = keyOf(Qt::Key_Up), other = keyOf(Qt::Key_D);
    QKeyEvent withCmd = keyOf(Qt::Key_Right, Qt::ControlModifier);
    t.begin(light(0, 45));
    t.move(t.center(), Qt::NoModifier);
    QVERIFY(!t.wants(&right));                          // to the next photo, as ever
    t.move(t.sunAt(), Qt::NoModifier);
    QVERIFY(t.wants(&right) && !t.wants(&other) && !t.wants(&withCmd));
    QVERIFY(t.key(&right));
    QCOMPARE(value(t.params(), "el"), 43.0);
    /* On, though the sun has moved from under the pointer. */
    QVERIFY(t.key(&far));
    QCOMPARE(value(t.params(), "el"), 23.0);
    QVERIFY(t.key(&up));
    QVERIFY(value(t.params(), "az") < 0.0);
    t.move(t.center() + QPointF(0, 200), Qt::NoModifier);
    QVERIFY(!t.wants(&right));
    /* From the very center every way is open. */
    t.begin(light(0, 90));
    t.move(t.sunAt(), Qt::NoModifier);
    QVERIFY(t.key(&up));
    QCOMPARE(value(t.params(), "az"), -90.0);
    QCOMPARE(value(t.params(), "el"), 88.0);
}

void TestLightTool::hiddenItCannotBeTaken()
{
    LightTool t(makeCanvas());
    QKeyEvent right = keyOf(Qt::Key_Right);
    t.begin(light(0, 45));
    t.move(t.sunAt(), Qt::NoModifier);
    t.setHidden(true);
    QVERIFY(!t.wants(&right));
    QVERIFY(!t.press(t.sunAt()));
    t.setHidden(false);
    QVERIFY(t.press(t.sunAt()));
}

void TestLightTool::aRebuiltPanelDoesNotStopADrag()
{
    LightTool t(makeCanvas());
    t.begin(light(0, 45));
    QVERIFY(t.press(t.sunAt()));
    t.move(t.center() + QPointF(0, t.radius()), Qt::NoModifier);
    t.begin(light(0, 45));                              // what the panel last heard
    QVERIFY(t.isDown());
    QCOMPARE(value(t.params(), "az"), 90.0);
    t.release();
    t.end();
    QVERIFY(!t.isActive() && !t.press(QPointF(550, 395)));
}

void TestLightTool::theSlidersMoveAndShowIt()
{
    LightTool t(makeCanvas());
    QSignalSpy shaped(&t, &LightTool::shaped);
    t.begin(light(0, 45));
    QVERIFY(!t.isShowing());
    /* The panel's Direction runs from the top, clockwise. */
    QCOMPARE(LightMask::directionOf(LightMask::kDefaultAz), -45.0);
    QCOMPARE(LightMask::directionOf(90.0), 180.0);
    for (int d = -179; d <= 180; ++d)
        QCOMPARE(LightMask::directionOf(LightMask::azOf(d)), double(d));
    t.setParams(light(LightMask::azOf(0), 0));          // 0: above
    QVERIFY(t.isShowing());
    QVERIFY(lengthOf(t.sunAt() - t.center() + QPointF(0, t.radius())) < 1e-6);
    QCOMPARE(shaped.count(), 0);
}

void TestLightTool::paints()
{
    const QString dir = qEnvironmentVariable("WINNOW_TEST_LIGHTTOOL_OUT");
    LightTool t(makeCanvas());
    int n = 0;
    for (double el : {45.0, 0.0, -45.0}) {
        QImage img(1100, 790, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(90, 110, 90));
        const QImage before = img;
        t.begin(light(-135, el));
        {
            QPainter p(&img);
            t.paint(&p);
        }
        QVERIFY(img != before);
        const QColor sun = img.pixelColor(t.sunAt().toPoint());
        QVERIFY(el < 0 ? sun.lightness() < 60 : sun.red() > 200);
        if (!dir.isEmpty()) img.save(QString("%1/sun_%2.png").arg(dir).arg(n++));
        t.setHidden(true);
        QImage none = before;
        {
            QPainter p(&none);
            t.paint(&p);
        }
        QCOMPARE(none, before);
        t.setHidden(false);
    }
}

QTEST_MAIN(TestLightTool)
#include "tst_lighttool.moc"
