/*
    LASSO AND MARQUEE: the shapes (Develop/selectionmask.h) and the canvas tool that draws
    them (Develop/selectiontool.h), driven as ImageView drives it, with no window.

    What has to hold: the mask is the area drawn, at any render size and turn; one Feather
    value is the same softness on either tool; a gesture shapes what is under the pointer;
    rebuilding the panel does not drop an outline being drawn; and Backspace never gets
    past the Lasso to the global shortcut that deletes the photo.
*/

#include <QtTest>
#include <QKeyEvent>
#include <QSignalSpy>
#include <cmath>

#include "Develop/editrotate.h"
#include "Develop/selectiontool.h"

using namespace SelectionMask;

namespace {

const QSizeF kFrame(4000, 3000);
QSizeF frameNow = kFrame;           // what the canvas says; the points here stay kFrame's

/* The view shows the photo at a quarter size, 50 px in from the left and 20 from the top;
   a straightened photo is also turned about its top left corner. */
constexpr double kZoom = 0.25;
double viewTurn = 0.0;

QPointF spun(QPointF p, double deg)
{
    const double a = deg * kRadians;
    return {p.x() * std::cos(a) - p.y() * std::sin(a),
            p.x() * std::sin(a) + p.y() * std::cos(a)};
}
QPointF viewOf(QPointF photo) { return spun(photo * kZoom, viewTurn) + QPointF(50, 20); }

ToolCanvas makeCanvas()
{
    ToolCanvas c;
    c.toView = [](QPointF n) {
        return viewOf({n.x() * kFrame.width(), n.y() * kFrame.height()});
    };
    c.toNorm = [](QPointF v) {
        const QPointF p = spun(v - QPointF(50, 20), -viewTurn) / kZoom;
        return QPointF(p.x() / kFrame.width(), p.y() / kFrame.height());
    };
    c.frame = [] { return frameNow; };
    c.update = [] {};
    return c;
}

bool isNear(double a, double b, double tol = 1e-3) { return std::abs(a - b) <= tol; }
bool isNear(QPointF a, QPointF b, double tol = 1e-3)
{
    return isNear(a.x(), b.x(), tol) && isNear(a.y(), b.y(), tol);
}

Box boxOf(const QString &params)
{
    return boxFromJson(QJsonDocument::fromJson(params.toUtf8()).object(), kFrame);
}

QString marquee(double cx, double cy, double w, double h, double angle = 0.0)
{
    Box b;
    b.c = {cx, cy};
    b.hw = w / 2.0;
    b.hh = h / 2.0;
    b.angle = angle;
    return QString::fromUtf8(QJsonDocument(boxToJson(b, kFrame)).toJson());
}

const Qt::KeyboardModifiers kNone = Qt::NoModifier;

/* Photo points throughout: what the user aims at. */
void drag(SelectionTool &t, QPointF a, QPointF b, Qt::KeyboardModifiers m = kNone)
{
    t.press(viewOf(a), m);
    for (int i = 1; i <= 10; ++i) t.move(viewOf(a + (b - a) * i / 10.0), m);
    t.release();
}
void path(SelectionTool &t, const QVector<QPointF> &p, Qt::KeyboardModifiers m = kNone)
{
    t.press(viewOf(p.first()), m);
    for (int k = 1; k < p.size(); ++k)
        for (int i = 1; i <= 25; ++i)
            t.move(viewOf(p.at(k - 1) + (p.at(k) - p.at(k - 1)) * i / 25.0), m);
    t.release();
}
void click(SelectionTool &t, QPointF a, Qt::KeyboardModifiers m = kNone)
{
    t.move(viewOf(a), m);
    t.press(viewOf(a), m);
    t.release();
}
bool key(SelectionTool &t, int k, bool repeat = false, Qt::KeyboardModifiers m = kNone)
{
    QKeyEvent e(QEvent::KeyPress, k, m, QString(), repeat);
    const bool wanted = t.wants(&e);
    if (wanted != t.key(&e)) qFatal("wants and key disagree");
    return wanted;
}

const QVector<QPointF> kSquare{{1000, 1000}, {2000, 1000}, {2000, 2000}, {1000, 2000},
                               {1000, 1010}};

float atPhoto(const std::vector<float> &m, int w, int h, QPointF p)
{
    const int x = int(p.x() / kFrame.width() * w), y = int(p.y() / kFrame.height() * h);
    return m[size_t(y) * w + x];
}

} // namespace

class TstSelection : public QObject
{
    Q_OBJECT
private slots:
    void init() { viewTurn = 0.0; frameNow = kFrame; }

    /* ---- shapes ---- */

    void marqueeCoversItsRectangle()
    {
        BoxCoverage c;
        const Box b = boxOf(marquee(2000, 1500, 1000, 600));
        QVERIFY(coverageOf(b, 0.0, 0.0, kFrame, c));
        QVERIFY(isNear(c.at(2000, 1500), 1.0));
        QVERIFY(isNear(c.at(1501, 1201), 1.0));
        QVERIFY(isNear(c.at(1499, 1500), 0.0));
        QVERIFY(isNear(c.at(2000, 1801), 0.0));
        QVERIFY(isNear(c.at(1500, 1500), 0.5));           // the edge through a pixel
        /* Turned a quarter, it is as wide as it was high. */
        QVERIFY(coverageOf(boxOf(marquee(2000, 1500, 1000, 600, 90)), 0, 0, kFrame, c));
        QVERIFY(isNear(c.at(2000, 1950), 1.0));
        QVERIFY(isNear(c.at(2400, 1500), 0.0));
        /* Edge moves the sides. Shrunk past nothing it is empty, which is not the same
           as no rectangle: Intersect with it must clear the mask. */
        QVERIFY(coverageOf(b, 0.0, 50.0, kFrame, c));
        QVERIFY(isNear(c.at(1451, 1500), 1.0));
        QVERIFY(coverageOf(b, 0.0, -400.0, kFrame, c));
        QVERIFY(isNear(c.at(2000, 1500), 0.0));
        QVERIFY(!coverageOf(Box(), 0.0, 0.0, kFrame, c));
    }

    /* The closed form is the blur the AI masks and the Lasso get. */
    void featherIsTheSameOnBothTools_data()
    {
        QTest::addColumn<double>("feather");
        for (double f : {5.0, 25.0, 60.0, 100.0})
            QTest::addRow("%g", f) << f;
    }
    void featherIsTheSameOnBothTools()
    {
        QFETCH(double, feather);
        /* Big enough that the lowest feather's sigma is a couple of pixels: below one,
           the buffer's kernel, sampled at whole pixels, is not a Gaussian. */
        const int w = 1600, h = 1200;
        const QSizeF frame(w, h);
        Outline l;
        l.pts = QPolygonF{QList<QPointF>{{0.25, 0.3}, {0.75, 0.3}, {0.75, 0.7}, {0.25, 0.7}}};
        const std::vector<float> blurred = rasterize({l}, w, h, 0, feather);
        BoxCoverage c;
        QVERIFY(coverageOf(boxFromJson({{"cx", 0.5}, {"cy", 0.5}, {"rx", 0.25},
                                        {"ry", 0.2}, {"angle", 0.0}}, frame),
                           feather, 0.0, frame, c));
        double worst = 0.0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                worst = std::max(worst, std::abs(c.at(x + 0.5, y + 0.5)
                                                 - blurred[size_t(y) * w + x]));
        QVERIFY2(worst < 0.02, qPrintable(QString::number(worst)));
        /* Softening keeps the drawn line at half. */
        QVERIFY(isNear(c.at(400, 600), 0.5, 0.01));
    }

    void outlinesAddAndCutInOrder()
    {
        auto square = [](double a, double b, bool cut) {
            Outline l;
            l.pts = QPolygonF{QList<QPointF>{{a, a}, {b, a}, {b, b}, {a, b}}};
            l.cut = cut;
            return l;
        };
        const int n = 200;
        auto at = [&](const std::vector<float> &m, double x) {
            return m[size_t(x * n) * n + size_t(x * n)];
        };
        const QVector<Outline> holed{square(0.1, 0.9, false), square(0.3, 0.7, true)};
        const std::vector<float> m = rasterize(holed, n, n, 0, 0.0);
        QCOMPARE(at(m, 0.2), 1.0f);
        QCOMPARE(at(m, 0.5), 0.0f);
        QCOMPARE(at(m, 0.05), 0.0f);
        /* The other way round the hole is filled in again. */
        QCOMPARE(at(rasterize({holed[1], holed[0]}, n, n, 0, 0.0), 0.5), 1.0f);
        /* An outline that goes round twice has no hole. */
        Outline twice = square(0.2, 0.8, false);
        twice.pts << QPointF(0.2, 0.2) << QPointF(0.8, 0.2) << QPointF(0.8, 0.8)
                  << QPointF(0.2, 0.8);
        QCOMPARE(at(rasterize({twice}, n, n, 0, 0.0), 0.5), 1.0f);
        QVERIFY(rasterize({}, n, n, 0, 50.0) == std::vector<float>(size_t(n) * n, 0.0f));
    }

    /* A photo turned with Cmd+] keeps its masks on what they were drawn on. The render
       draws into the unrotated sensor frame, so both turns must cancel. */
    void turnsWithThePhoto_data()
    {
        QTest::addColumn<int>("degrees");
        for (int d : {90, 180, 270}) QTest::addRow("%d", d) << d;
    }
    void turnsWithThePhoto()
    {
        QFETCH(int, degrees);
        Outline l;                                      // lopsided every way
        l.pts = QPolygonF{QList<QPointF>{{0.1, 0.2}, {0.6, 0.15}, {0.5, 0.5}, {0.2, 0.8}}};
        const int w = 240, h = 180;
        const std::vector<float> before = rasterize({l}, w, h, 0, 10.0);
        const QString turnedLasso =
            EditRotate::maskParams(int(MaskTool::Lasso), paramsOf({l}), degrees);
        const std::vector<float> after =
            rasterize(outlinesFrom(turnedLasso), w, h, degrees, 10.0);
        double worst = 0.0;
        for (size_t i = 0; i < before.size(); ++i)
            worst = std::max(worst, double(std::abs(before[i] - after[i])));
        QVERIFY2(worst < 0.03, qPrintable(QString::number(worst)));

        /* The Marquee is evaluated in the turned frame. */
        const QSizeF was(w, h), is = degrees == 180 ? was : was.transposed();
        const QString p = QString::fromUtf8(QJsonDocument(QJsonObject{
            {"cx", 0.3}, {"cy", 0.6}, {"rx", 0.2}, {"ry", 0.1}, {"angle", 25.0}}).toJson());
        auto cover = [](const QString &params, QSizeF frame) {
            BoxCoverage c;
            coverageOf(boxFromJson(QJsonDocument::fromJson(params.toUtf8()).object(), frame),
                       20.0, 0.0, frame, c);
            return c;
        };
        const BoxCoverage a = cover(p, was);
        const BoxCoverage b = cover(EditRotate::maskParams(int(MaskTool::Marquee), p, degrees),
                                    is);
        for (int y = 5; y < h; y += 10)
            for (int x = 5; x < w; x += 10) {
                const QPointF t = EditRotate::point(double(x) / w, double(y) / h, degrees);
                QVERIFY(isNear(a.at(x, y), b.at(t.x() * is.width(), t.y() * is.height()), 1e-6));
            }
    }

    void outlinesSurviveTheRoundTrip()
    {
        Outline a, b;
        a.pts = QPolygonF{QList<QPointF>{{0.1234567891, 0.2}, {0.9, 0.3}, {-0.1, 1.2}}};
        b.pts = QPolygonF{QList<QPointF>{{0.4, 0.4}, {0.6, 0.4}, {0.5, 0.6}}};
        b.cut = true;
        const QString json = paramsOf({a, b});
        const QVector<Outline> back = outlinesFrom(json);
        QCOMPARE(back.size(), 2);
        QVERIFY(!back[0].cut && back[1].cut);
        QVERIFY(isNear(back[0].pts[0], a.pts[0], 1e-6));
        QVERIFY(isNear(back[0].pts[2], a.pts[2], 1e-6));
        QCOMPARE(paramsOf(back), json);                 // written again, not a new edit
        QVERIFY(outlinesFrom(QString()).isEmpty());
        QVERIFY(outlinesFrom("{\"outlines\":[{\"pts\":[0.1,0.1]}]}").isEmpty());
    }

    /* ---- the Marquee's gestures ---- */

    void drawsMovesAndSizesTheMarquee()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Marquee, "{}", false);
        QSignalSpy shaped(&t, &SelectionTool::shaped), op(&t, &SelectionTool::opStarted);
        /* A click draws nothing, and says nothing about the submask. */
        click(t, {500, 500});
        QCOMPARE(shaped.size(), 0);
        QCOMPARE(op.size(), 0);

        drag(t, {1000, 800}, {2000, 1400});
        QCOMPARE(op.size(), 1);
        QVERIFY(shaped.last().at(1).toBool());
        Box b = boxOf(shaped.last().at(0).toString());
        QVERIFY(isNear(b.c, {1500, 1100}));
        QVERIFY(isNear(b.hw, 500) && isNear(b.hh, 300) && isNear(b.angle, 0));

        drag(t, {1500, 1000}, {1600, 1200});            // inside
        b = boxOf(t.params());
        QVERIFY(isNear(b.c, {1600, 1300}));
        drag(t, {1600, 1300}, {1900, 1340}, Qt::ShiftModifier);
        b = boxOf(t.params());
        QVERIFY(isNear(b.c, {1900, 1300}));               // straight

        drag(t, {2400, 1600}, {2600, 1700});            // the bottom right corner
        b = boxOf(t.params());
        QVERIFY(isNear(handlePoint(b, TopLeft), {1400, 1000}));
        QVERIFY(isNear(handlePoint(b, BottomRight), {2600, 1700}));
        drag(t, {1400, 1350}, {1200, 1500});            // the left side
        b = boxOf(t.params());
        QVERIFY(isNear(handlePoint(b, TopLeft), {1200, 1000}));
        QVERIFY(isNear(handlePoint(b, BottomRight), {2600, 1700}));
        /* Past the far side it turns over. */
        drag(t, {1200, 1000}, {3000, 2000});
        b = boxOf(t.params());
        QVERIFY(isNear(b.c, {2800, 1850}) && isNear(b.hw, 200) && isNear(b.hh, 150));

        /* A click outside keeps it, a drag there draws a new one, Shift a square one. */
        click(t, {500, 500});
        QVERIFY(isNear(boxOf(t.params()).c, {2800, 1850}));
        drag(t, {500, 500}, {900, 600}, Qt::ShiftModifier);
        b = boxOf(t.params());
        QVERIFY(isNear(b.c, {700, 700}) && isNear(b.hw, 200) && isNear(b.hh, 200));
        QVERIFY(!t.canUndo());                          // History's
    }

    void marqueeKeepsItsShapeAndTurns()
    {
        Box b;
        b.c = {0, 0};
        b.hw = 200;
        b.hh = 100;
        b.angle = 30;
        const Box r = resized(b, BottomRight, b.fromLocal({400, 130}), true);
        QVERIFY(isNear(r.hw / r.hh, 2.0));
        QVERIFY(isNear(handlePoint(r, TopLeft), handlePoint(b, TopLeft)));
        const Box side = resized(b, Right, b.fromLocal({400, 77}), false);
        QVERIFY(isNear(side.hw, 300) && isNear(side.hh, 100));
        QVERIFY(isNear(handlePoint(side, Left), handlePoint(b, Left)));
        QVERIFY(isNear(turned(b, {100, 0}, {0, 100}, false).angle, 120));
        QVERIFY(isNear(turned(b, {100, 0}, spun({100, 0}, 20), true).angle, 45));
        QVERIFY(isNear(turned(b, {100, 0}, spun({100, 0}, 170), false).angle, -160));
    }

    /* On a straightened photo the rectangle is square to the screen, as it is drawn. */
    void marqueeIsSquareToTheView()
    {
        viewTurn = -7.0;
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Marquee, "{}", false);
        t.press({300, 200}, kNone);
        t.move({350, 220}, kNone);
        t.move({500, 300}, kNone);
        t.release();
        const Box b = boxOf(t.params());
        QVERIFY(isNear(b.angle, 7.0));
        QVERIFY(isNear(b.hw, 400) && isNear(b.hh, 200));    // 200 x 100 on screen, at a quarter
        QVERIFY(isNear(viewOf(handlePoint(b, TopLeft)), {300, 200}));
        QVERIFY(isNear(viewOf(handlePoint(b, BottomRight)), {500, 300}));
    }

    /* The photo's preview is replaced by the developed photo, at another size, while the
       tool is open, and even while the button is down. */
    void marqueeStaysPutWhenTheFrameChanges()
    {
        SelectionTool t(makeCanvas());
        frameNow = QSizeF(1600, 1200);
        t.begin(SelectionTool::Marquee, marquee(2000, 1500, 1000, 600, 20), false);
        frameNow = kFrame;
        Box b = boxOf(t.params());
        QVERIFY(isNear(b.c, {2000, 1500}));
        QVERIFY(isNear(b.hw, 500) && isNear(b.hh, 300) && isNear(b.angle, 20));
        QCOMPARE(t.handleAt(viewOf(handlePoint(b, BottomRight))), int(BottomRight));

        t.press(viewOf({2000, 1500}), kNone);
        t.move(viewOf({2100, 1500}), kNone);
        frameNow = QSizeF(1600, 1200);
        t.move(viewOf({2200, 1600}), kNone);
        t.release();
        b = boxOf(t.params());
        QVERIFY(isNear(b.c, {2200, 1600}));
        QVERIFY(isNear(b.hw, 500) && isNear(b.hh, 300) && isNear(b.angle, 20));
    }

    void hiddenHandlesCannotBeDragged()
    {
        SelectionTool t(makeCanvas());
        const QString p = marquee(2000, 1500, 1000, 600);
        t.begin(SelectionTool::Marquee, p, false);
        QCOMPARE(t.handleAt(viewOf({2000, 1500})), int(Inside));
        t.setHidden(true);
        QSignalSpy shaped(&t, &SelectionTool::shaped);
        drag(t, {2000, 1500}, {2300, 1500});
        drag(t, {200, 200}, {900, 900});
        QCOMPARE(shaped.size(), 0);
        t.setHidden(false);
        drag(t, {2000, 1500}, {2300, 1500});
        QVERIFY(isNear(boxOf(t.params()).c, {2300, 1500}));
    }

    /* ---- the Lasso's gestures ---- */

    void oneDragIsAnOutline()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        QSignalSpy shaped(&t, &SelectionTool::shaped), drawing(&t, &SelectionTool::drawing);
        path(t, kSquare);
        QCOMPARE(shaped.size(), 1);                     // when it closes, not on the way
        QCOMPARE(drawing.size(), 2);
        QVERIFY(!drawing.last().at(0).toBool());
        const QVector<Outline> o = outlinesFrom(shaped.last().at(0).toString());
        QCOMPARE(o.size(), 1);
        /* A hundred points along straight sides are stored as a handful. */
        QVERIFY2(o[0].pts.size() <= 8, qPrintable(QString::number(o[0].pts.size())));
        const std::vector<float> m = rasterize(o, 400, 300, 0, 0.0);
        QCOMPARE(atPhoto(m, 400, 300, {1500, 1500}), 1.0f);
        QCOMPARE(atPhoto(m, 400, 300, {1030, 1970}), 1.0f);
        QCOMPARE(atPhoto(m, 400, 300, {970, 1500}), 0.0f);
        QCOMPARE(atPhoto(m, 400, 300, {2030, 1500}), 0.0f);
        /* There and back encloses nothing, and leaves nothing. */
        path(t, {{3000, 500}, {3500, 500}, {3000, 500}});
        QCOMPARE(shaped.size(), 1);
        QVERIFY(!t.isDrawing());
    }

    void clicksGoPointToPoint_data()
    {
        QTest::addColumn<int>("how");
        QTest::newRow("on the first point") << 0;
        QTest::newRow("Return") << 1;
        QTest::newRow("double-click") << 2;
    }
    void clicksGoPointToPoint()
    {
        QFETCH(int, how);
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        QSignalSpy shaped(&t, &SelectionTool::shaped);
        click(t, {1000, 1000});
        click(t, {2000, 1000});
        path(t, {{2000, 2000}, {1500, 2300}, {1000, 2000}});    // a drag among clicks
        QVERIFY(t.isDrawing());
        QCOMPARE(shaped.size(), 0);
        if (how == 0) click(t, {1010, 1010});
        else if (how == 1) QVERIFY(key(t, Qt::Key_Return));
        else {
            t.doubleClick(viewOf({1000, 2000}), kNone);
            t.release();
        }
        QVERIFY(!t.isDrawing());
        QCOMPARE(shaped.size(), 1);
        const std::vector<float> m =
            rasterize(outlinesFrom(t.params()), 400, 300, 0, 0.0);
        QCOMPARE(atPhoto(m, 400, 300, {1500, 1500}), 1.0f);
        QCOMPARE(atPhoto(m, 400, 300, {1500, 2250}), 1.0f);
        QCOMPARE(atPhoto(m, 400, 300, {1050, 2250}), 0.0f);
    }

    void optCutsOnceThereIsSomethingToCut()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        QSignalSpy op(&t, &SelectionTool::opStarted);
        /* The first outline with Opt held is what the SUBMASK takes away. */
        QVERIFY(!t.optCuts());
        path(t, kSquare, Qt::AltModifier);
        QCOMPARE(op.size(), 1);
        QVERIFY(!outlinesFrom(t.params()).at(0).cut);
        QVERIFY(t.optCuts());
        path(t, {{1300, 1300}, {1700, 1300}, {1700, 1700}, {1300, 1700}, {1300, 1310}},
             Qt::AltModifier);
        QCOMPARE(op.size(), 1);                         // the submask's op is untouched
        const QVector<Outline> o = outlinesFrom(t.params());
        QCOMPARE(o.size(), 2);
        QVERIFY(o[1].cut);
        QCOMPARE(atPhoto(rasterize(o, 400, 300, 0, 0.0), 400, 300, {1500, 1500}), 0.0f);
    }

    void dragInsideMovesAndShiftDrawsThere()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        path(t, kSquare);
        drag(t, {1500, 1500}, {1900, 1500});
        QVector<Outline> o = outlinesFrom(t.params());
        QCOMPARE(o.size(), 1);
        QVERIFY(isNear(o[0].pts.boundingRect().left() * kFrame.width(), 1400, 6));
        path(t, {{1500, 1500}, {3000, 1500}, {3000, 2500}, {1500, 1510}}, Qt::ShiftModifier);
        o = outlinesFrom(t.params());
        QCOMPARE(o.size(), 2);
        QVERIFY(!o[1].cut);
    }

    /* The panel is rebuilt, and begin() called, whenever a slider moves or the submask
       lands in the mask. */
    void aRebuildKeepsTheOutlineBeingDrawn()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        path(t, kSquare);
        const QString stored = t.params();
        click(t, {3000, 1000});
        click(t, {3500, 1000});
        t.begin(SelectionTool::Lasso, stored, true);
        QVERIFY(t.isDrawing());
        click(t, {3500, 1500});
        QVERIFY(key(t, Qt::Key_Return));
        QCOMPARE(outlinesFrom(t.params()).size(), 2);

        /* Another submask, or a History step on this one, starts clean. */
        click(t, {3000, 2500});
        QSignalSpy drawing(&t, &SelectionTool::drawing);
        t.begin(SelectionTool::Lasso, stored, true);
        QVERIFY(!t.isDrawing());
        QCOMPARE(drawing.size(), 1);
        QCOMPARE(t.params(), stored);
        click(t, {3000, 2500});
        t.end();
        QCOMPARE(drawing.size(), 3);                    // told, or the submask never lands
        QVERIFY(!t.isActive());

        /* A Marquee drag is ahead of what the panel was last told. */
        t.begin(SelectionTool::Marquee, "{}", false);
        t.press(viewOf({1000, 1000}), kNone);
        t.move(viewOf({1500, 1500}), kNone);
        t.begin(SelectionTool::Marquee, "{}", true);
        t.move(viewOf({2000, 2000}), kNone);
        t.release();
        QVERIFY(isNear(boxOf(t.params()).c, {1500, 1500}));
    }

    void backspaceNeverReachesThePhoto()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        QVERIFY(!key(t, Qt::Key_Backspace));            // nothing drawn: not the Lasso's
        path(t, kSquare);
        click(t, {3000, 1000});
        click(t, {3500, 1000});
        QVERIFY(key(t, Qt::Key_Backspace));             // the second point
        QVERIFY(t.isDrawing());
        /* A held key takes back one piece, not everything. */
        for (int i = 0; i < 20; ++i) QVERIFY(key(t, Qt::Key_Backspace, true));
        QVERIFY(t.isDrawing());
        QVERIFY(key(t, Qt::Key_Backspace));             // the first point
        QVERIFY(!t.isDrawing());
        QCOMPARE(outlinesFrom(t.params()).size(), 1);
        QVERIFY(key(t, Qt::Key_Delete));                // the closed outline
        QCOMPARE(outlinesFrom(t.params()).size(), 0);
        for (int i = 0; i < 5; ++i) {                   // pressed a few times too many
            QVERIFY(key(t, Qt::Key_Backspace));
            QVERIFY(key(t, Qt::Key_Backspace, true));
        }
        /* With a modifier it is some other shortcut. */
        QVERIFY(!key(t, Qt::Key_Backspace, false, Qt::ControlModifier));
    }

    void escAndUndoTakeBackTheOutline()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        QVERIFY(!key(t, Qt::Key_Escape));               // closes the submask, as ever
        QVERIFY(!key(t, Qt::Key_Return));
        path(t, kSquare);
        click(t, {3000, 1000});
        click(t, {3500, 1000});
        QVERIFY(key(t, Qt::Key_Escape));
        QVERIFY(key(t, Qt::Key_Escape, true));          // still that press
        QVERIFY(!t.isDrawing());
        QVERIFY(!key(t, Qt::Key_Escape));
        QCOMPARE(outlinesFrom(t.params()).size(), 1);
        QSignalSpy shaped(&t, &SelectionTool::shaped);
        QVERIFY(t.undo());
        QCOMPARE(outlinesFrom(shaped.last().at(0).toString()).size(), 0);
        QVERIFY(!t.undo());
    }

    /* Each step back is the last thing done, not always the last outline gone. */
    void undoStepsThroughWhatWasDone()
    {
        SelectionTool t(makeCanvas());
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        path(t, kSquare);
        const QString drawn = t.params();
        drag(t, {1500, 1500}, {1900, 1500});
        const QString moved = t.params();
        QVERIFY(moved != drawn);
        QVERIFY(key(t, Qt::Key_Backspace));
        QCOMPARE(outlinesFrom(t.params()).size(), 0);
        t.begin(SelectionTool::Lasso, t.params(), true);    // the panel rebuilt: no matter
        QVERIFY(t.undo());
        QCOMPARE(t.params(), moved);
        QVERIFY(t.undo());
        QCOMPARE(t.params(), drawn);
        QVERIFY(t.undo());
        QCOMPARE(outlinesFrom(t.params()).size(), 0);
        QVERIFY(!t.canUndo());                          // History's from here

        /* A submask opened again gives up its last outline; and once History has changed
           it, what was done before that is no longer this tool's to undo. */
        t.begin(SelectionTool::Lasso, moved, false);
        drag(t, {1900, 1500}, {1900, 1700});
        t.begin(SelectionTool::Lasso, drawn, true);
        QVERIFY(t.undo());
        QCOMPARE(outlinesFrom(t.params()).size(), 0);
        QVERIFY(!t.canUndo());
    }

    /* Everything it draws, in every state: no window, but no crash and something seen. */
    void paints()
    {
        QImage img(1100, 800, QImage::Format_ARGB32_Premultiplied);
        auto seen = [&](SelectionTool &t) {
            img.fill(Qt::transparent);
            QPainter p(&img);
            t.paint(&p);
            p.end();
            const QImage blank = [&] { QImage b(img.size(), img.format());
                                       b.fill(Qt::transparent); return b; }();
            return img != blank;
        };
        SelectionTool t(makeCanvas());
        QVERIFY(!seen(t));
        t.begin(SelectionTool::Lasso, R"({"outlines":[]})", false);
        QVERIFY(!seen(t));
        path(t, kSquare);
        QVERIFY(seen(t));
        t.setHidden(true);
        QVERIFY(!seen(t));
        click(t, {3000, 1000});
        QVERIFY(seen(t));                               // what is being drawn always is
        t.setHidden(false);
        t.begin(SelectionTool::Marquee, marquee(2000, 1500, 1000, 600), false);
        QVERIFY(seen(t));
        t.end();
        QVERIFY(!seen(t));
    }
};

QTEST_MAIN(TstSelection)
#include "tst_selection.moc"
