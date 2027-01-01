/*
    THE LAYER TOOLS ON THE CANVAS (Develop/Layers/layertool.h and layertransform.h, "Layers
    in Develop" in notes/Documentation.md), driven as ImageView drives them, with no window.

    What has to hold: a gesture moves what is under the pointer and nothing else, whichever
    way the view is zoomed; a layer at 100 % stays on whole pixels; one gesture is one undo
    step; Esc gives back where the layer started; and the eraser marks the layer where the
    pointer is, however the layer is placed.
*/

#include <QtTest>
#include <QImage>
#include <QKeyEvent>
#include <QPainter>
#include <QSignalSpy>
#include <cmath>

#include "Develop/Layers/layertool.h"
#include "Develop/maskfalloff.h"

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

bool isNear(QPointF a, QPointF b, double tol = 1e-3)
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
    void shiftGoesStraightFromTheLastStroke();
    void shiftWithNoStrokeIsAPlainPress();
    void shiftFindsAPackedStroke();
    void theCursorShowsTheFeather_data();
    void theCursorShowsTheFeather();
    void paintMarksUnderThePointer();
    void altTakesAColor();
    void aPaintLayerIsHeldByItsPaint();
    void aDrawingIsHeldByItsBox();
    void cleanEdgePaintsSelectsAndDeletes();
    void keysAreClaimedOnlyWhileActive();
};

void TstLayerTool::movingFollowsThePointer()
{
    const PixelContent c = moved(makeContent(), QPointF(30, -12), false, kFrame);
    QVERIFY(isNear(bounds(c, kFrame).topLeft(), QPointF(1030, 788)));
    QCOMPARE(scaleOf(c, kFrame), 1.0);
}

void TstLayerTool::straightKeepsTheLongerPart()
{
    QVERIFY(isNear(bounds(moved(makeContent(), QPointF(30, -12), true, kFrame), kFrame)
                     .topLeft(), QPointF(1030, 800)));
    QVERIFY(isNear(bounds(moved(makeContent(), QPointF(5, -12), true, kFrame), kFrame)
                     .topLeft(), QPointF(1000, 788)));
}

void TstLayerTool::fullSizeStaysOnWholePixels()
{
    /* Between pixels it would be resampled, and lose its sharpness for nothing. */
    const QPointF at = bounds(moved(makeContent(), QPointF(0.4, 7.7), false, kFrame), kFrame)
                           .topLeft();
    QVERIFY(isNear(at, QPointF(1000, 808)));
    /* At any other size it goes where it is put. */
    const PixelContent half = scaledTo(makeContent(), 0.5, kFrame);
    const QPointF was = bounds(half, kFrame).topLeft();
    QVERIFY(isNear(bounds(moved(half, QPointF(0.4, 7.7), false, kFrame), kFrame).topLeft(),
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
    QVERIFY(isNear(after[size_t(corner ^ 2)], held));
    QVERIFY(isNear(after[size_t(corner)], to));
    QVERIFY(std::abs(scaleOf(c, kFrame) - 1.7) < 1e-6);
    QCOMPARE(c.rotation, rotation);
}

void TstLayerTool::scalingAboutTheCenterHoldsIt()
{
    const PixelContent c = makeContent();
    const QPointF mid = centerOf(c, kFrame);
    const QPointF corner = corners(c, kFrame)[BottomRight];
    const PixelContent d = scaled(c, BottomRight, mid + (corner - mid) * 0.6, true, kFrame);
    QVERIFY(isNear(centerOf(d, kFrame), mid));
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
    QVERIFY(isNear(at, QPointF(std::round(at.x()), std::round(at.y())), 1e-6));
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
    QVERIFY(isNear(bounds(lastPlaced(placed), kFrame).topLeft(), QPointF(1100, 820)));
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
    QVERIFY(isNear(bounds(lastPlaced(placed), kFrame).topLeft(), QPointF(1001, 800)));
    QVERIFY(t.key(&up));
    QVERIFY(isNear(bounds(lastPlaced(placed), kFrame).topLeft(), QPointF(1001, 790)));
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
    QVERIFY(isNear(QPointF(pts[0].toDouble(), pts[1].toDouble()), QPointF(0, 0)));
    QVERIFY(isNear(QPointF(pts[2].toDouble(), pts[3].toDouble()), QPointF(0.5, 0.5)));
    QVERIFY(std::abs(s.value("size").toDouble() - 25.0) < 1e-6);        // 200 px of 800
    QCOMPARE(s.value("flow").toDouble(), 80.0);
    QCOMPARE(s.value("do").toString(), QString("erase"));
    int steps = 0;
    for (const auto &e : stroked) steps += e.at(1).toBool();
    QCOMPARE(steps, 1);
}

void TstLayerTool::shiftGoesStraightFromTheLastStroke()
{
    PixelContent c = makeContent();
    c.strokes = LayerStrokes::ToJson(QJsonArray{
        QJsonObject{{"do", "paint"}, {"pts", QJsonArray{0.9, 0.9}}},
        QJsonObject{{"do", "erase"}, {"pts", QJsonArray{0.1, 0.1, 0.25, 0.5}}}});
    LayerTool t(makeCanvas());
    QSignalSpy stroked(&t, &LayerTool::stroked);
    t.begin(LayerTool::Erase, c);
    const QRectF box = bounds(c, kFrame);
    t.press(viewOf(box.center()), Qt::ShiftModifier);
    t.release();
    QJsonArray pts = stroked.last().at(0).toJsonObject().value("pts").toArray();
    QCOMPARE(pts.size(), 4);
    QVERIFY(isNear(QPointF(pts[0].toDouble(), pts[1].toDouble()), QPointF(0.25, 0.5)));
    QVERIFY(isNear(QPointF(pts[2].toDouble(), pts[3].toDouble()), QPointF(0.5, 0.5)));
    /* With Opt too it is a straight Restore, and a drag goes on from the click. */
    t.press(viewOf(box.center()), Qt::ShiftModifier | Qt::AltModifier);
    t.move(viewOf(box.bottomRight()), Qt::ShiftModifier | Qt::AltModifier);
    t.release();
    const QJsonObject s = stroked.last().at(0).toJsonObject();
    QCOMPARE(s.value("do").toString(), QString("restore"));
    QCOMPARE(s.value("pts").toArray().size(), 6);
    /* Without Shift it starts where it is pressed. */
    t.press(viewOf(box.center()), Qt::NoModifier);
    t.release();
    QCOMPARE(stroked.last().at(0).toJsonObject().value("pts").toArray().size(), 2);
}

void TstLayerTool::shiftWithNoStrokeIsAPlainPress()
{
    LayerTool t(makeCanvas());
    QSignalSpy stroked(&t, &LayerTool::stroked);
    t.begin(LayerTool::Paint, makeContent());
    t.press(viewOf(QPointF(1200, 900)), Qt::ShiftModifier);
    t.release();
    QCOMPARE(stroked.last().at(0).toJsonObject().value("pts").toArray().size(), 2);
}

void TstLayerTool::shiftFindsAPackedStroke()
{
    PixelContent c = makeContent();
    c.strokeAsset = "packed";
    LayerTool t(makeCanvas());
    t.packedStrokes = [](const QString &asset) {
        LayerStrokes::Stroke s;
        s.pts = {QPointF(0.1, 0.2), QPointF(0.3, 0.4)};
        return asset == "packed"
                   ? std::make_shared<const LayerStrokes::List>(LayerStrokes::List{s})
                   : std::shared_ptr<const LayerStrokes::List>();
    };
    QSignalSpy stroked(&t, &LayerTool::stroked);
    t.begin(LayerTool::Paint, c);
    t.press(viewOf(QPointF(1200, 900)), Qt::ShiftModifier);
    t.release();
    const QJsonArray pts =
        stroked.last().at(0).toJsonObject().value("pts").toArray();
    QCOMPARE(pts.size(), 4);
    QVERIFY(isNear(QPointF(pts[0].toDouble(), pts[1].toDouble()), QPointF(0.3, 0.4)));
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

/* Two rings: the brush's edge, and where its feather has fallen to half. */
void TstLayerTool::theCursorShowsTheFeather_data()
{
    QTest::addColumn<int>("mode");
    QTest::newRow("eraser") << int(LayerTool::Erase);
    QTest::newRow("paint") << int(LayerTool::Paint);
}

void TstLayerTool::theCursorShowsTheFeather()
{
    QFETCH(int, mode);
    LayerTool t(makeCanvas());
    t.begin(mode, makeContent());
    const QPointF at(700, 500);                 // clear of the layer's outline
    const double r = 100.0;                     // 20 % of 4000 px across, at a quarter size
    auto ringAt = [&](double feather, double radius) {
        t.setBrush(20.0, feather, 100.0);
        t.move(at, Qt::NoModifier);
        QImage view(1100, 800, QImage::Format_RGB32);
        view.fill(QColor(90, 90, 90));
        QPainter p(&view);
        t.paint(&p);
        p.end();
        int brightest = 0;                      // the line may fall between two pixels
        for (int dx = -1; dx <= 1; ++dx)
            brightest = qMax(brightest,
                             qGray(view.pixel((at + QPointF(radius + dx, 0)).toPoint())));
        return brightest > 180;
    };
    for (double feather : {30.0, 60.0, 100.0}) {
        QVERIFY(ringAt(feather, r));
        const double half = r * MaskFalloff::shapeFor(feather).h;
        QVERIFY2(ringAt(feather, half), qPrintable(QString::number(feather)));
        QVERIFY(!ringAt(0.0, half));            // a hard brush has the one ring
    }
    QVERIFY(ringAt(0.0, r));
}

/* On a layer that is not there yet a point of the stroke is a point of the photo, and on
   a pasted one it is measured on that, inside or out. */
void TstLayerTool::paintMarksUnderThePointer()
{
    LayerTool tool(makeCanvas());
    QSignalSpy strokes(&tool, &LayerTool::stroked);
    tool.setBrush(2.0, 30.0, 70.0);
    tool.setColor(QColor(12, 200, 33));
    for (const PixelContent &c : {freshPaint(kFrame), makeContent()}) {
        strokes.clear();
        tool.begin(LayerTool::Paint, c);
        QVERIFY(tool.isActive() && tool.isBrush());
        const QPointF from(300, 1500), to(1200, 900);
        tool.press(viewOf(from), Qt::NoModifier);
        QVERIFY(tool.isDragging());
        tool.move(viewOf(to), Qt::NoModifier);
        tool.release();
        QVERIFY(!tool.isDragging());
        QCOMPARE(strokes.count(), 3);
        QVERIFY(!strokes.at(1).at(1).toBool());
        QVERIFY(strokes.last().at(1).toBool());
        const QJsonObject s = strokes.last().at(0).toJsonObject();
        QCOMPARE(s.value("do").toString(), QString("paint"));
        QCOMPARE(s.value("color").toString(), QString("#0cc821"));
        QCOMPARE(s.value("feather").toDouble(), 30.0);
        QCOMPARE(s.value("flow").toDouble(), 70.0);
        const QJsonArray pts = s.value("pts").toArray();
        QCOMPARE(pts.size(), 4);
        for (int k = 0; k < 2; ++k) {
            const QPointF want = toLayer(c, k ? to : from, kFrame);
            QVERIFY(isNear(QPointF(pts[2 * k].toDouble(), pts[2 * k + 1].toDouble()), want,
                         1e-5));
        }
        /* The same width on the photo, whatever it is measured against. */
        const double longEdge = scaleOf(c, kFrame) * std::max(c.w, c.h);
        QVERIFY(std::abs(s.value("size").toDouble() * longEdge / 100.0 - 80.0) < 1e-6);
        tool.end();
    }
}

void TstLayerTool::altTakesAColor()
{
    LayerTool tool(makeCanvas());
    QSignalSpy strokes(&tool, &LayerTool::stroked), wanted(&tool, &LayerTool::colorWanted);
    tool.begin(LayerTool::Paint, freshPaint(kFrame));
    tool.press(viewOf(QPointF(500, 600)), Qt::AltModifier);
    QVERIFY(tool.isDragging());                         // Undo has to wait for it
    tool.move(viewOf(QPointF(700, 600)), Qt::AltModifier);
    tool.release();
    QCOMPARE(strokes.count(), 0);
    QCOMPARE(wanted.count(), 2);
    QVERIFY(isNear(wanted.last().at(0).toPointF(), viewOf(QPointF(700, 600))));
    tool.move(viewOf(QPointF(900, 600)), Qt::AltModifier);
    QCOMPARE(wanted.count(), 2);                        // the button is up
    /* Opt pressed with the stroke under way changes nothing: that is still paint. */
    tool.press(viewOf(QPointF(500, 600)), Qt::NoModifier);
    tool.move(viewOf(QPointF(700, 600)), Qt::AltModifier);
    tool.release();
    QCOMPARE(wanted.count(), 2);
    QCOMPARE(strokes.last().at(0).toJsonObject().value("do").toString(), QString("paint"));
}

/* The handles are round what was painted, not round the photo-sized layer it is on. */
void TstLayerTool::aPaintLayerIsHeldByItsPaint()
{
    PixelContent c = freshPaint(kFrame);
    const LayerStrokes::List strokes = LayerStrokes::FromJson(LayerStrokes::ToJson(
        QJsonArray{QJsonObject{{"do", "paint"}, {"color", "#ff0000"}, {"size", 5.0},
                               {"feather", 0.0}, {"flow", 100.0},
                               {"pts", QJsonArray{0.25, 0.5, 0.5, 0.5}}}}));
    c.strokes = LayerStrokes::ToJson(LayerStrokes::ToArray(strokes));
    c.paintBox = paintedBox(c, strokes);
    const QRectF box(900, 1400, 1200, 200);             // 5 % of 4000 across
    const QRectF b = bounds(c, kFrame);
    QVERIFY(isNear(b.topLeft(), box.topLeft()) && isNear(b.bottomRight(), box.bottomRight()));
    QVERIFY(isNear(centerOf(c, kFrame), box.center()));

    /* A turn keeps its middle, a scale its middle or the opposite corner. */
    const PixelContent turned = turnedTo(c, 90.0, kFrame);
    QVERIFY(isNear(centerOf(turned, kFrame), box.center()));
    QVERIFY(isNear(bounds(turned, kFrame).topLeft(), QPointF(1400, 900)));
    const PixelContent half = scaledTo(turned, 0.5, kFrame);
    QVERIFY(isNear(centerOf(half, kFrame), box.center()));
    QVERIFY(isNear(bounds(half, kFrame).topLeft(), QPointF(1450, 1200)));
    const PixelContent dragged =
        scaled(c, BottomRight, QPointF(3300, 1800), false, kFrame);
    QVERIFY(isNear(corners(dragged, kFrame)[TopLeft], box.topLeft()));
    QVERIFY(isNear(corners(dragged, kFrame)[BottomRight], QPointF(3300, 1800)));

    /* The handle is where it is drawn, and off the paint there is nothing to grab. */
    LayerTool tool(makeCanvas());
    tool.begin(LayerTool::Move, c);
    QCOMPARE(tool.handleAt(viewOf(box.topLeft())), int(TopLeft));
    QCOMPARE(tool.handleAt(viewOf(box.center())), int(Inside));
    QCOMPARE(tool.handleAt(viewOf(QPointF(3500, 600))), int(None));

    /* A stroke lands where it was before the layer was moved, moved with it. */
    const PixelContent away = moved(c, QPointF(300, -200), false, kFrame);
    QVERIFY(isNear(toLayer(away, QPointF(1300, 1300), kFrame), QPointF(0.25, 0.5), 1e-9));
}

/* ...and round a drawing, wherever on the layer it is. */
void TstLayerTool::aDrawingIsHeldByItsBox()
{
    PixelContent c = freshPaint(kFrame);
    c.drawing = R"({"type":"rect","box":[0.25,0.25,0.5,0.375],"fill":"#ff0000"})";
    const QRectF box(1000, 1000, 1000, 500);                // of a long edge of 4000
    const QRectF b = bounds(c, kFrame);
    QVERIFY(isNear(b.topLeft(), box.topLeft()) && isNear(b.bottomRight(), box.bottomRight()));
    const PixelContent turned = turnedTo(c, 90.0, kFrame);
    QVERIFY(isNear(centerOf(turned, kFrame), box.center()));
    QVERIFY(isNear(bounds(turned, kFrame).topLeft(), QPointF(1250, 750)));
    const PixelContent dragged =
        scaled(c, BottomRight, QPointF(3000, 2000), false, kFrame);
    QVERIFY(isNear(corners(dragged, kFrame)[TopLeft], box.topLeft()));
    QVERIFY(isNear(corners(dragged, kFrame)[BottomRight], QPointF(3000, 2000)));

    LayerTool tool(makeCanvas());
    tool.begin(LayerTool::Move, c);
    QCOMPARE(tool.handleAt(viewOf(box.center())), int(Inside));
    QCOMPARE(tool.handleAt(viewOf(QPointF(3500, 600))), int(None));

    /* One that cannot be read is held by the whole layer, so it can still be deleted. */
    c.drawing = R"({"type":"star"})";
    QVERIFY(isNear(bounds(c, kFrame).bottomRight(), QPointF(4000, 3000)));
}

void TstLayerTool::cleanEdgePaintsSelectsAndDeletes()
{
    auto stroke = [](double x0, double x1) {
        return QJsonObject{{"do", "clean"}, {"pts", QJsonArray{x0, 0.5, (x0 + x1) / 2, 0.5,
                                                               x1, 0.5}},
                           {"size", 10.0}, {"feather", 0.0}, {"flow", 40.0}};
    };
    PixelContent c = makeContent();
    c.edgeStrokes = LayerStrokes::ToJson({stroke(0.1, 0.3), stroke(0.6, 0.8)});
    LayerTool t(makeCanvas());
    t.setBrush(5.0, 40.0, 30.0);
    QSignalSpy stroked(&t, &LayerTool::stroked);
    QSignalSpy clicked(&t, &LayerTool::edgeStrokeClicked);
    QSignalSpy deleted(&t, &LayerTool::edgeDeleteWanted);
    t.begin(LayerTool::CleanEdge, c);
    const QRectF box = bounds(c, kFrame);
    auto on = [&](double x, double y) {
        return viewOf(box.topLeft() + QPointF(x * box.width(), y * box.height()));
    };
    /* The dot is in the middle of the stroke: a click selects it and paints nothing. */
    t.move(on(0.7, 0.5), Qt::NoModifier);
    QCOMPARE(t.cursor().shape(), Qt::PointingHandCursor);
    t.press(on(0.7, 0.5), Qt::NoModifier);
    t.release();
    QCOMPARE(clicked.size(), 1);
    QCOMPARE(clicked.last().at(0).toInt(), 1);
    QVERIFY(stroked.isEmpty());
    /* Beside it, it paints; with Opt it does on the dot as well, with none. */
    t.move(on(0.45, 0.2), Qt::NoModifier);
    QCOMPARE(t.cursor().shape(), Qt::BlankCursor);
    t.press(on(0.45, 0.2), Qt::NoModifier);
    t.release();
    QJsonObject s = stroked.last().at(0).toJsonObject();
    QCOMPARE(s.value("do").toString(), QString("clean"));
    QCOMPARE(s.value("flow").toDouble(), 30.0);
    t.press(on(0.7, 0.5), Qt::AltModifier);
    t.release();
    s = stroked.last().at(0).toJsonObject();
    QCOMPARE(s.value("do").toString(), QString("clean"));
    QCOMPARE(s.value("flow").toDouble(), 0.0);
    QCOMPARE(clicked.size(), 1);
    /* Shift goes on from the last stroke of this kind. */
    t.press(on(0.9, 0.9), Qt::ShiftModifier);
    t.release();
    const QJsonArray pts = stroked.last().at(0).toJsonObject().value("pts").toArray();
    QCOMPARE(pts.size(), 4);
    QVERIFY(isNear(QPointF(pts[0].toDouble(), pts[1].toDouble()), QPointF(0.8, 0.5)));

    QKeyEvent del(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
    QVERIFY(t.wants(&del) && t.key(&del));
    QCOMPARE(deleted.size(), 1);
    t.begin(LayerTool::Erase, c);
    QVERIFY(!t.wants(&del));

    /* Drawn: the dots only while the pointer is on the photo. */
    t.begin(LayerTool::CleanEdge, c);
    auto drawn = [&t] {
        QImage img(1600, 1200, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        t.paint(&p);
        p.end();
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if (qAlpha(img.pixel(x, y))) return true;
        return false;
    };
    t.leave();
    QVERIFY(!drawn());
    t.move(on(0.45, 0.2), Qt::NoModifier);
    QVERIFY(drawn());
    t.leave();
    t.setEdgeStroke(1, true);                       // chosen in the panel
    QVERIFY(drawn());
    t.setEdgeStroke(1, false);
    QVERIFY(!drawn());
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
