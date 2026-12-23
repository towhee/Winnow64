/*
    THE LAYER TOOLS ON THE CANVAS (Develop/Layers/layertool.h and layertransform.h, "Layers
    in Develop" in notes/Documentation.md), driven as ImageView drives them, with no window.

    What has to hold: a gesture moves what is under the pointer and nothing else, whichever
    way the view is zoomed; a layer at 100 % stays on whole pixels; one gesture is one undo
    step; Esc gives back where the layer started; and the eraser marks the layer where the
    pointer is, however the layer is placed.
*/

#include <QtTest>
#include <QKeyEvent>
#include <QSignalSpy>
#include <cmath>

#include "Develop/Layers/layertool.h"

using namespace LayerTransform;

namespace {

const QSizeF kFrame(4000, 3000);

/* 400 x 200, its top left on photo pixel (1000, 800), at 1:1. */
PixelContent makeContent()
{
    PixelContent c;
    c.asset = "a";
    c.w = 400;
    c.h = 200;
    PixelLayer::place(c, QPointF(1000, 800), 1.0, kFrame.width(), kFrame.height());
    return c;
}

/* The view shows the photo at a quarter size, 50 px in from the left and 20 from the top. */
constexpr double kZoom = 0.25;
QPointF viewOf(QPointF photo) { return photo * kZoom + QPointF(50, 20); }

LayerTool::Canvas makeCanvas()
{
    LayerTool::Canvas c;
    c.toView = [](QPointF n) {
        return viewOf(QPointF(n.x() * kFrame.width(), n.y() * kFrame.height()));
    };
    c.toNorm = [](QPointF v) {
        const QPointF p = (v - QPointF(50, 20)) / kZoom;
        return QPointF(p.x() / kFrame.width(), p.y() / kFrame.height());
    };
    c.frame = [] { return kFrame; };
    c.update = [] {};
    return c;
}

bool near(QPointF a, QPointF b, double tol = 1e-3)
{
    return std::abs(a.x() - b.x()) <= tol && std::abs(a.y() - b.y()) <= tol;
}

PixelContent lastPlaced(const QSignalSpy &spy)
{
    return spy.last().at(0).value<PixelContent>();
}

} // namespace

class TstLayerTool : public QObject
{
    Q_OBJECT
private slots:
    void movingFollowsThePointer();
    void straightKeepsTheLongerPart();
    void fullSizeStaysOnWholePixels();
    void scalingHoldsTheOppositeCorner_data();
    void scalingHoldsTheOppositeCorner();
    void scalingAboutTheCenterHoldsIt();
    void scalingSnapsToFullSize();
    void scalingNeverTurnsInsideOut();
    void turningFollowsThePointer();
    void brushIsTheSameSizeOnThePhoto();
    void handlesAreFoundWhereTheyAreDrawn();
    void oneDragIsOneStep();
    void aClickIsNoStep();
    void escapeGoesBackToTheStart();
    void returnKeepsTheLayer();
    void arrowsNudge();
    void eraserMarksTheLayerUnderThePointer();
    void altRestores();
    void keysAreClaimedOnlyWhileActive();
};

void TstLayerTool::movingFollowsThePointer()
{
    const PixelContent c = moved(makeContent(), QPointF(30, -12), false, kFrame);
    QVERIFY(near(bounds(c, kFrame).topLeft(), QPointF(1030, 788)));
    QCOMPARE(scaleOf(c, kFrame), 1.0);
}

void TstLayerTool::straightKeepsTheLongerPart()
{
    QVERIFY(near(bounds(moved(makeContent(), QPointF(30, -12), true, kFrame), kFrame)
                     .topLeft(), QPointF(1030, 800)));
    QVERIFY(near(bounds(moved(makeContent(), QPointF(5, -12), true, kFrame), kFrame)
                     .topLeft(), QPointF(1000, 788)));
}

void TstLayerTool::fullSizeStaysOnWholePixels()
{
    /* Between pixels it would be resampled, and lose its sharpness for nothing. */
    const QPointF at = bounds(moved(makeContent(), QPointF(0.4, 7.7), false, kFrame), kFrame)
                           .topLeft();
    QVERIFY(near(at, QPointF(1000, 808)));
    /* At any other size it goes where it is put. */
    const PixelContent half = scaledTo(makeContent(), 0.5, kFrame);
    const QPointF was = bounds(half, kFrame).topLeft();
    QVERIFY(near(bounds(moved(half, QPointF(0.4, 7.7), false, kFrame), kFrame).topLeft(),
                 was + QPointF(0.4, 7.7)));
}

void TstLayerTool::scalingHoldsTheOppositeCorner_data()
{
    QTest::addColumn<int>("corner");
    QTest::addColumn<double>("rotation");
    for (const double r : {0.0, 30.0, -120.0})
        for (int k = 0; k < 4; ++k)
            QTest::addRow("corner %d at %g degrees", k, r) << k << r;
}

void TstLayerTool::scalingHoldsTheOppositeCorner()
{
    QFETCH(int, corner);
    QFETCH(double, rotation);
    PixelContent c = makeContent();
    c.rotation = rotation;
    const auto before = corners(c, kFrame);
    const QPointF held = before[size_t(corner ^ 2)];
    const QPointF to = held + (before[size_t(corner)] - held) * 1.7;
    c = scaled(c, corner, to, false, kFrame);
    const auto after = corners(c, kFrame);
    QVERIFY(near(after[size_t(corner ^ 2)], held));
    QVERIFY(near(after[size_t(corner)], to));
    QVERIFY(std::abs(scaleOf(c, kFrame) - 1.7) < 1e-6);
    QCOMPARE(c.rotation, rotation);
}

void TstLayerTool::scalingAboutTheCenterHoldsIt()
{
    const PixelContent c = makeContent();
    const QPointF mid = centerOf(c, kFrame);
    const QPointF corner = corners(c, kFrame)[BottomRight];
    const PixelContent d = scaled(c, BottomRight, mid + (corner - mid) * 0.6, true, kFrame);
    QVERIFY(near(centerOf(d, kFrame), mid));
    QVERIFY(std::abs(scaleOf(d, kFrame) - 0.6) < 1e-6);
}

void TstLayerTool::scalingSnapsToFullSize()
{
    PixelContent c = scaledTo(makeContent(), 0.5, kFrame);
    const auto q = corners(c, kFrame);
    c = scaled(c, BottomRight, q[TopLeft] + (q[BottomRight] - q[TopLeft]) * 2.012, false,
               kFrame);
    QCOMPARE(scaleOf(c, kFrame), 1.0);
    const QPointF at = bounds(c, kFrame).topLeft();
    QVERIFY(near(at, QPointF(std::round(at.x()), std::round(at.y())), 1e-6));
}

void TstLayerTool::scalingNeverTurnsInsideOut()
{
    const PixelContent c = makeContent();
    const auto q = corners(c, kFrame);
    const PixelContent d = scaled(c, BottomRight, q[TopLeft] - QPointF(500, 500), false,
                                  kFrame);
    QVERIFY(d.size > 0.0);
    QVERIFY(scaleOf(d, kFrame) * d.w >= 3.9);
}

void TstLayerTool::turningFollowsThePointer()
{
    const PixelContent c = makeContent();
    const QPointF o = centerOf(c, kFrame);
    const QPointF up = o - QPointF(0, 300);
    /* From above to the right is a quarter turn clockwise. */
    QVERIFY(std::abs(rotated(c, up, o + QPointF(300, 0), false, kFrame).rotation - 90.0)
            < 1e-6);
    /* Shift: to the nearest 15 degrees. */
    const double a = 38.0 / 57.29577951308232;
    const QPointF at = o + QPointF(std::sin(a), -std::cos(a)) * 300.0;
    QVERIFY(std::abs(rotated(c, up, at, false, kFrame).rotation - 38.0) < 1e-6);
    QCOMPARE(rotated(c, up, at, true, kFrame).rotation, 45.0);
    /* Nearly upright is upright, so the pixels are copied again. */
    QCOMPARE(rotated(c, up, up + QPointF(1, 0), false, kFrame).rotation, 0.0);
}

void TstLayerTool::brushIsTheSameSizeOnThePhoto()
{
    /* 5 % of 4000 px is 200 px: half of the layer's 400 at 1:1, all of it at half size. */
    QVERIFY(std::abs(brushOnLayer(makeContent(), 5.0, kFrame) - 50.0) < 1e-6);
    QVERIFY(std::abs(brushOnLayer(scaledTo(makeContent(), 0.5, kFrame), 5.0, kFrame) - 100.0)
            < 1e-6);
}

void TstLayerTool::handlesAreFoundWhereTheyAreDrawn()
{
    LayerTool t(makeCanvas());
    QCOMPARE(t.handleAt(viewOf(QPointF(1200, 900))), int(None));        // off
    t.begin(LayerTool::Move, makeContent());
    QCOMPARE(t.handleAt(viewOf(QPointF(1200, 900))), int(Inside));
    QCOMPARE(t.handleAt(viewOf(QPointF(1000, 800))), int(TopLeft));
    QCOMPARE(t.handleAt(viewOf(QPointF(1400, 800))), int(TopRight));
    QCOMPARE(t.handleAt(viewOf(QPointF(1400, 1000))), int(BottomRight));
    QCOMPARE(t.handleAt(viewOf(QPointF(1000, 1000))), int(BottomLeft));
    QCOMPARE(t.handleAt(viewOf(QPointF(1200, 800)) - QPointF(0, 26)), int(Rotate));
    QCOMPARE(t.handleAt(viewOf(QPointF(3000, 2500))), int(None));
}

void TstLayerTool::oneDragIsOneStep()
{
    LayerTool t(makeCanvas());
    QSignalSpy placed(&t, &LayerTool::placed);
    t.begin(LayerTool::Move, makeContent());
    const QPointF from = viewOf(QPointF(1200, 900));
    t.press(from, Qt::NoModifier);
    QVERIFY(t.isDragging());
    t.move(from + QPointF(10, 0), Qt::NoModifier);
    t.move(from + QPointF(25, 5), Qt::NoModifier);
    t.release();
    QVERIFY(!t.isDragging());
    int steps = 0;
    for (const auto &s : placed) steps += s.at(1).toBool();
    QCOMPARE(steps, 1);
    QVERIFY(placed.last().at(1).toBool());
    QVERIFY(near(bounds(lastPlaced(placed), kFrame).topLeft(), QPointF(1100, 820)));
}

void TstLayerTool::aClickIsNoStep()
{
    LayerTool t(makeCanvas());
    QSignalSpy placed(&t, &LayerTool::placed);
    t.begin(LayerTool::Move, makeContent());
    t.press(viewOf(QPointF(1002, 801)), Qt::NoModifier);        // a little off the corner
    t.move(viewOf(QPointF(1002, 801)), Qt::NoModifier);
    t.release();
    QCOMPARE(placed.size(), 0);
}

void TstLayerTool::escapeGoesBackToTheStart()
{
    LayerTool t(makeCanvas());
    QSignalSpy finished(&t, &LayerTool::finished);
    const PixelContent start = makeContent();
    t.begin(LayerTool::Move, start);
    t.press(viewOf(QPointF(1200, 900)), Qt::NoModifier);
    t.move(viewOf(QPointF(1500, 900)), Qt::NoModifier);
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QVERIFY(t.key(&esc));                                       // claimed, does nothing yet
    QCOMPARE(finished.size(), 0);
    t.release();
    QVERIFY(t.key(&esc));
    QCOMPARE(finished.size(), 1);
    QCOMPARE(finished.last().at(0).toBool(), true);
    QVERIFY(finished.last().at(1).value<PixelContent>() == start);
    QVERIFY(!t.isActive());
}

void TstLayerTool::returnKeepsTheLayer()
{
    LayerTool t(makeCanvas());
    QSignalSpy finished(&t, &LayerTool::finished);
    t.begin(LayerTool::Move, makeContent());
    t.press(viewOf(QPointF(1200, 900)), Qt::NoModifier);
    t.move(viewOf(QPointF(1500, 900)), Qt::NoModifier);
    t.release();
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Enter, Qt::KeypadModifier);
    QVERIFY(t.wants(&enter));
    QVERIFY(t.key(&enter));
    QCOMPARE(finished.size(), 1);
    QCOMPARE(finished.last().at(0).toBool(), false);
    QVERIFY(!t.isActive());
}

void TstLayerTool::arrowsNudge()
{
    LayerTool t(makeCanvas());
    QSignalSpy placed(&t, &LayerTool::placed);
    t.begin(LayerTool::Move, makeContent());
    /* An arrow on the Mac carries KeypadModifier. */
    QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::KeypadModifier);
    QKeyEvent up(QEvent::KeyPress, Qt::Key_Up, Qt::KeypadModifier | Qt::ShiftModifier);
    QVERIFY(t.key(&right));
    QVERIFY(near(bounds(lastPlaced(placed), kFrame).topLeft(), QPointF(1001, 800)));
    QVERIFY(t.key(&up));
    QVERIFY(near(bounds(lastPlaced(placed), kFrame).topLeft(), QPointF(1001, 790)));
    QCOMPARE(placed.size(), 2);
}

void TstLayerTool::eraserMarksTheLayerUnderThePointer()
{
    PixelContent c = scaledTo(makeContent(), 2.0, kFrame);
    c.rotation = 90.0;
    LayerTool t(makeCanvas());
    t.setBrush(5.0, 40.0, 80.0);
    QSignalSpy stroked(&t, &LayerTool::stroked);
    t.begin(LayerTool::Erase, c);
    /* Turned a quarter clockwise, the layer's own top left is at the box's top right. */
    const QRectF box = bounds(c, kFrame);
    t.press(viewOf(box.topRight()), Qt::NoModifier);
    t.move(viewOf(box.center()), Qt::NoModifier);
    t.release();
    QVERIFY(stroked.last().at(1).toBool());
    const QJsonObject s = stroked.last().at(0).toJsonObject();
    const QJsonArray pts = s.value("pts").toArray();
    QCOMPARE(pts.size(), 4);
    QVERIFY(near(QPointF(pts[0].toDouble(), pts[1].toDouble()), QPointF(0, 0)));
    QVERIFY(near(QPointF(pts[2].toDouble(), pts[3].toDouble()), QPointF(0.5, 0.5)));
    QVERIFY(std::abs(s.value("size").toDouble() - 25.0) < 1e-6);        // 200 px of 800
    QCOMPARE(s.value("flow").toDouble(), 80.0);
    QCOMPARE(s.value("do").toString(), QString("erase"));
    int steps = 0;
    for (const auto &e : stroked) steps += e.at(1).toBool();
    QCOMPARE(steps, 1);
}

void TstLayerTool::altRestores()
{
    LayerTool t(makeCanvas());
    QSignalSpy stroked(&t, &LayerTool::stroked);
    t.begin(LayerTool::Erase, makeContent());
    t.press(viewOf(QPointF(1200, 900)), Qt::AltModifier);
    t.move(viewOf(QPointF(1300, 900)), Qt::NoModifier);         // decided at the press
    t.release();
    auto what = [&stroked] {
        return stroked.last().at(0).toJsonObject().value("do").toString();
    };
    QCOMPARE(what(), QString("restore"));
    t.press(viewOf(QPointF(1200, 900)), Qt::NoModifier);
    t.release();
    QCOMPARE(what(), QString("erase"));
}

void TstLayerTool::keysAreClaimedOnlyWhileActive()
{
    LayerTool t(makeCanvas());
    QKeyEvent left(QEvent::KeyPress, Qt::Key_Left, Qt::KeypadModifier);
    QKeyEvent bracket(QEvent::KeyPress, Qt::Key_BracketRight, Qt::NoModifier);
    QKeyEvent paste(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
    QVERIFY(!t.wants(&left));
    t.begin(LayerTool::Move, makeContent());
    QVERIFY(t.wants(&left));
    QVERIFY(!t.wants(&bracket));
    QVERIFY(!t.wants(&paste));
    t.begin(LayerTool::Erase, makeContent());
    QVERIFY(!t.wants(&left));                                   // next image, as ever
    QVERIFY(t.wants(&bracket));
    const double was = t.brushSize();
    QVERIFY(t.key(&bracket));
    QVERIFY(t.brushSize() > was);
    t.end();
    QVERIFY(!t.wants(&bracket));
}

QTEST_MAIN(TstLayerTool)
#include "tst_layertool.moc"
