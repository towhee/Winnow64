/*
    THE SHAPE TOOL (Develop/Layers/shapetool.h and shapeedit.h, "Text and Shapes" under
    "Layers in Develop" in notes/Documentation.md), driven through LayerTool as ImageView
    drives it, with no window.

    What has to hold: a shape is where it was drawn; a handle is under the pointer that
    drags it and the other side stays, however the shape is turned and whatever Move did
    to it; an outline keeps its width when the shape is sized; what was erased stays where
    it was; one drag is one undo step; and Delete never gets past the tool to the photo.
*/

#include <QtTest>
#include <QKeyEvent>
#include <QSignalSpy>
#include <cmath>

#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layerrows.h"
#include "Develop/Layers/layertool.h"
#include "Develop/Layers/panelparts.h"
#include "Develop/Layers/shapepanel.h"             // its fields
#include "Develop/Layers/shapetool.h"

using namespace LayerTransform;
using LayerDrawing::Drawing;
using LayerDrawing::Kind;

namespace {

const QSizeF kFrame(4000, 3000);

/* The view shows the photo at a quarter size, 50 px in from the left and 20 from the top,
   and turned when the photo is straightened. */
constexpr double kZoom = 0.25;
double viewTurn = 0.0;
QTransform viewMap()
{
    QTransform t;
    t.translate(50, 20);
    t.rotate(viewTurn);
    t.scale(kZoom, kZoom);
    return t;
}
QPointF viewOf(QPointF photo) { return viewMap().map(photo); }

ToolCanvas makeCanvas()
{
    ToolCanvas c;
    c.toView = [](QPointF n) {
        return viewOf(QPointF(n.x() * kFrame.width(), n.y() * kFrame.height()));
    };
    c.toNorm = [](QPointF v) {
        const QPointF p = viewMap().inverted().map(v);
        return QPointF(p.x() / kFrame.width(), p.y() / kFrame.height());
    };
    c.frame = [] { return kFrame; };
    c.update = [] {};
    return c;
}

bool close(QPointF a, QPointF b, double tol = 0.05)
{
    const bool ok = std::abs(a.x() - b.x()) <= tol && std::abs(a.y() - b.y()) <= tol;
    if (!ok) qWarning() << a << "is not" << b;
    return ok;
}

Drawing look(int type)
{
    Drawing d;
    d.kind = type == ShapeEdit::Rectangle ? Kind::Rect
           : type == ShapeEdit::Ellipse ? Kind::Ellipse : Kind::Line;
    d.heads = type == ShapeEdit::Arrow ? 1 : 0;
    d.filled = false;
    d.outlined = true;
    d.width = 0.005;                                    // 20 photo px
    return d;
}

/* Nothing drawn yet. */
PixelContent blank(int type)
{
    return ShapeEdit::freshLike(freshPaint(kFrame), look(type), kFrame);
}

Drawing drawingOf(const PixelContent &c) { return *LayerDrawing::Read(c.drawing); }

/* 400 x 200 with its top left on photo pixel (1000, 800), then turned about its middle
   and scaled by Move. */
PixelContent boxAt(double rotation, double scale = 1.0, int type = ShapeEdit::Rectangle)
{
    PixelContent c = blank(type);
    c = ShapeEdit::drawnBox(c, drawingOf(c), QPointF(1000, 800), QPointF(1400, 1000),
                            QPointF(1, 0), false, false, kFrame);
    return turnedTo(scaledTo(c, scale, kFrame), rotation, kFrame);
}

PixelContent lineAt(QPointF a, QPointF b, int type = ShapeEdit::Line)
{
    const PixelContent c = blank(type);
    return ShapeEdit::lineTo(c, drawingOf(c), a, b, kFrame);
}

SelectionMask::Box boxOfShape(const PixelContent &c)
{
    const Drawing d = drawingOf(c);
    SelectionMask::Box b;
    b.c = d.box.center();
    b.hw = d.box.width() / 2.0;
    b.hh = d.box.height() / 2.0;
    return b;
}

/* Handle h on the photo. */
QPointF handleOf(const PixelContent &c, int h)
{
    return ShapeEdit::toPhoto(c, kFrame).map(SelectionMask::handlePoint(boxOfShape(c), h));
}

double outlinePx(const PixelContent &c)
{
    return drawingOf(c).width * ShapeEdit::unitOf(c, kFrame);
}

/* The tool in hand on c, and what it reports. */
struct Hand {
    LayerTool tool{makeCanvas()};
    ShapeTool *shape = tool.shapeTool();
    QSignalSpy shaped{shape, &ShapeTool::shaped};
    QSignalSpy clicked{shape, &ShapeTool::clicked};
    QSignalSpy deleted{shape, &ShapeTool::deleteWanted};
    QSignalSpy finished{&tool, &LayerTool::finished};

    explicit Hand(const PixelContent &c) { tool.begin(LayerTool::Shape, c); }

    /* Photo points, by way of the middle. */
    void drag(QPointF from, QPointF to, Qt::KeyboardModifiers mods = Qt::NoModifier)
    {
        tool.press(viewOf(from), mods);
        tool.move(viewOf((from + to) / 2.0), mods);
        tool.move(viewOf(to), mods);
        tool.release();
    }
    bool key(int k, Qt::KeyboardModifiers mods = Qt::NoModifier, bool repeat = false)
    {
        QKeyEvent e(QEvent::KeyPress, k, mods, QString(), repeat);
        return tool.key(&e);
    }
    PixelContent last() const { return shaped.last().at(0).value<PixelContent>(); }
    bool fresh() const { return shaped.last().at(1).toBool(); }
    int steps() const
    {
        int n = 0;
        for (const auto &s : shaped) n += s.at(2).toBool();
        return n;
    }
};

/* Several on a layer that Move put somewhere else, scaled and turned: a box, the one
   given, and a line on top. */
PixelContent among(const PixelContent &one, double rotation, double scale)
{
    PixelContent c = freshPaint(kFrame);
    c = moved(turnedTo(scaledTo(c, scale, kFrame), rotation, kFrame), QPointF(310, -120),
              false, kFrame);
    c = *LayerItems::put(c, 0, boxAt(12.0), kFrame);
    c = *LayerItems::put(c, 1, one, kFrame);
    return *LayerItems::put(c, 2, lineAt(QPointF(300, 2500), QPointF(900, 2200)), kFrame);
}

LayerDrawing::Items itemsOf(const PixelContent &c)
{
    return *LayerDrawing::ReadItems(c.drawing);
}

} // namespace

class TstShapeTool : public QObject
{
    Q_OBJECT
private slots:
    void init() { viewTurn = 0.0; }
    void aBoxIsWhereItIsDrawn_data();
    void aBoxIsWhereItIsDrawn();
    void shiftDrawsASquare();
    void altDrawsFromTheMiddle();
    void aBoxIsSquareToAStraightenedView();
    void aLineRunsFromPressToRelease_data();
    void aLineRunsFromPressToRelease();
    void shiftKeepsALineAtSteps();
    void aHandleFollowsThePointer_data();
    void aHandleFollowsThePointer();
    void altSizesAboutTheMiddle_data();
    void altSizesAboutTheMiddle();
    void shiftKeepsTheShape();
    void sizingLeavesTheLayerWhereItIs();
    void turningIsAboutTheMiddle();
    void aLineIsHeldByItsEnds();
    void itsMiddleBendsALine_data();
    void itsMiddleBendsALine();
    void aBentLineGoesStraightAgain();
    void aBentLineKeepsItsForm();
    void aBentLineIsHeldWhereItIs();
    void aShortLineHasNoMiddle();
    void theNextLineIsStraight();
    void whatIsTakenHoldOf();
    void anOutlineCanBeDrawnIn();
    void theNextOneLooksTheSameOnThePhoto();
    void shadowSliders();
    void aShadowTurnedOffAndOn();
    void oneDragIsOneStep();
    void aClickIsNoStep();
    void aContentPushedMidDragIsNotTaken();
    void keys();
    void deleteNeverGetsPast();
    void textLeavesDeleteToTheBox();
    void numbersAreWithTheOutline();
    void aLineKeepsItsWayWhenItsLengthIsTyped();
    void oneTypeBecomesAnother();
    void aFilledBoxBecomesALineThatShows();
    void aLevelLineBecomesABoxThatIsNotFlat();
    void theEdgeOfEachShape();
    void oneOfSeveral_data();
    void oneOfSeveral();
    void rowsOfSeveral();
    void aMixedNumber();
};

void TstShapeTool::aBoxIsWhereItIsDrawn_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<QPointF>("to");
    for (int t : {int(ShapeEdit::Rectangle), int(ShapeEdit::Ellipse)})
        for (const QPointF to : {QPointF(1900, 1500), QPointF(300, 1500), QPointF(300, 200),
                                 QPointF(1900, 200)})
            QTest::addRow("%d to %g,%g", t, to.x(), to.y()) << t << to;
}

void TstShapeTool::aBoxIsWhereItIsDrawn()
{
    QFETCH(int, type);
    QFETCH(QPointF, to);
    const QPointF from(1000, 800);
    Hand h(blank(type));
    QVERIFY(!ShapeEdit::isDrawn(drawingOf(blank(type))));
    h.drag(from, to);
    const PixelContent c = h.last();
    QVERIFY(h.fresh());
    QCOMPARE(h.steps(), 1);
    QCOMPARE(int(ShapeEdit::typeOf(drawingOf(c))), type);
    const QRectF want = QRectF(from, to).normalized();
    QVERIFY(close(handleOf(c, SelectionMask::TopLeft), want.topLeft()));
    QVERIFY(close(handleOf(c, SelectionMask::BottomRight), want.bottomRight()));
    QCOMPARE(c.rotation, 0.0);
    QVERIFY(std::abs(outlinePx(c) - 20.0) < 0.01);
}

void TstShapeTool::shiftDrawsASquare()
{
    Hand h(blank(ShapeEdit::Rectangle));
    h.drag(QPointF(1000, 800), QPointF(700, 1200), Qt::ShiftModifier);
    QVERIFY(close(handleOf(h.last(), SelectionMask::TopLeft), QPointF(600, 800)));
    QVERIFY(close(handleOf(h.last(), SelectionMask::BottomRight), QPointF(1000, 1200)));
}

void TstShapeTool::altDrawsFromTheMiddle()
{
    Hand h(blank(ShapeEdit::Ellipse));
    h.drag(QPointF(1000, 800), QPointF(1300, 1000), Qt::AltModifier);
    QVERIFY(close(handleOf(h.last(), SelectionMask::TopLeft), QPointF(700, 600)));
    QVERIFY(close(handleOf(h.last(), SelectionMask::BottomRight), QPointF(1300, 1000)));

    Hand l(blank(ShapeEdit::Line));
    l.drag(QPointF(1000, 800), QPointF(1300, 1000), Qt::AltModifier);
    const auto [a, b] = ShapeEdit::endsOf(l.last(), drawingOf(l.last()), kFrame);
    QVERIFY(close(a, QPointF(700, 600)));
    QVERIFY(close(b, QPointF(1300, 1000)));
}

void TstShapeTool::aBoxIsSquareToAStraightenedView()
{
    viewTurn = 7.0;
    Hand h(blank(ShapeEdit::Rectangle));
    const QPointF from(1500, 1200), to(2200, 1500);
    h.drag(from, to);
    const PixelContent c = h.last();
    QVERIFY(std::abs(c.rotation + 7.0) < 1e-6);
    QVERIFY(close(handleOf(c, SelectionMask::TopLeft), from));
    QVERIFY(close(handleOf(c, SelectionMask::BottomRight), to));
    const QPointF side = viewOf(handleOf(c, SelectionMask::TopRight)) - viewOf(from);
    QVERIFY(std::abs(side.y()) < 0.05);
}

void TstShapeTool::aLineRunsFromPressToRelease_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<QPointF>("to");
    for (int t : {int(ShapeEdit::Line), int(ShapeEdit::Arrow)})
        for (int deg = 0; deg < 360; deg += 40) {
            const double a = deg / 57.29577951308232;
            QTest::addRow("%d at %d degrees", t, deg)
                << t << QPointF(2000 + 700 * std::cos(a), 1500 + 700 * std::sin(a));
        }
}

void TstShapeTool::aLineRunsFromPressToRelease()
{
    QFETCH(int, type);
    QFETCH(QPointF, to);
    const QPointF from(2000, 1500);
    Hand h(blank(type));
    h.drag(from, to);
    const PixelContent c = h.last();
    const Drawing d = drawingOf(c);
    const auto [a, b] = ShapeEdit::endsOf(c, d, kFrame);
    QVERIFY(close(a, from));
    QVERIFY(close(b, to));
    QCOMPARE(int(ShapeEdit::typeOf(d)), type);
    /* It lies level on its layer, which has the angle. */
    QVERIFY(std::abs(d.from.y() - d.to.y()) < 1e-6 && d.from.x() < d.to.x());
    QVERIFY(std::abs(ShapeEdit::sizeOf(c, d, kFrame).width() - 700.0) < 0.05);
}

void TstShapeTool::shiftKeepsALineAtSteps()
{
    Hand h(blank(ShapeEdit::Arrow));
    h.drag(QPointF(1000, 800), QPointF(1500, 850), Qt::ShiftModifier);
    QVERIFY(std::abs(h.last().rotation) < 1e-6);
    h.tool.begin(LayerTool::Shape, blank(ShapeEdit::Arrow));
    h.drag(QPointF(1000, 800), QPointF(1500, 1250), Qt::ShiftModifier);
    QVERIFY(std::abs(h.last().rotation - 45.0) < 1e-6);
    /* As the photo is seen, not as it was before it was straightened. */
    viewTurn = 7.0;
    h.tool.begin(LayerTool::Shape, blank(ShapeEdit::Arrow));
    h.drag(QPointF(1000, 800), QPointF(1500, 760), Qt::ShiftModifier);
    QVERIFY(std::abs(h.last().rotation + 7.0) < 1e-6);
}

void TstShapeTool::aHandleFollowsThePointer_data()
{
    QTest::addColumn<int>("handle");
    QTest::addColumn<double>("rotation");
    QTest::addColumn<double>("scale");
    for (const double s : {1.0, 2.0})
        for (const double r : {0.0, 30.0, -120.0})
            for (int k = SelectionMask::TopLeft; k <= SelectionMask::Left; ++k)
                QTest::addRow("handle %d at %g degrees, scaled %g", k, r, s) << k << r << s;
}

void TstShapeTool::aHandleFollowsThePointer()
{
    QFETCH(int, handle);
    QFETCH(double, rotation);
    QFETCH(double, scale);
    const PixelContent was = boxAt(rotation, scale);
    const int other = handle < SelectionMask::Top ? (handle ^ 2)
                                                  : SelectionMask::Top + ((handle - 4) ^ 2);
    const QPointF at = handleOf(was, handle), stays = handleOf(was, other);
    /* Outward and a little across, which a side ignores. */
    const QPointF out = (at - stays) * 0.5, off(-out.y() * 0.1, out.x() * 0.1);
    /* Not pressed right on it: it does not jump to the pointer. */
    const QPointF press = at + QPointF(12, -8);
    Hand h(was);
    QCOMPARE(h.shape->handleAt(viewOf(at)), handle);
    h.drag(press, press + out + off);
    const PixelContent c = h.last();
    QVERIFY(!h.fresh());
    const bool corner = handle < SelectionMask::Top;
    QVERIFY(close(handleOf(c, handle), at + out + (corner ? off : QPointF())));
    QVERIFY(close(handleOf(c, other), stays));
    QVERIFY(std::abs(outlinePx(c) - 20.0 * scale) < 0.01);
}

void TstShapeTool::altSizesAboutTheMiddle_data()
{
    aHandleFollowsThePointer_data();
}

void TstShapeTool::altSizesAboutTheMiddle()
{
    QFETCH(int, handle);
    QFETCH(double, rotation);
    QFETCH(double, scale);
    const PixelContent was = boxAt(rotation, scale);
    const QPointF mid = centerOf(was, kFrame), at = handleOf(was, handle);
    Hand h(was);
    h.drag(at, at + (at - mid) * 0.5, Qt::AltModifier);
    const PixelContent c = h.last();
    QVERIFY(close(handleOf(c, handle), at + (at - mid) * 0.5));
    QVERIFY(close(centerOf(c, kFrame), mid));
}

void TstShapeTool::shiftKeepsTheShape()
{
    for (const Qt::KeyboardModifiers mods : {Qt::KeyboardModifiers(Qt::ShiftModifier),
                                             Qt::ShiftModifier | Qt::AltModifier}) {
        const PixelContent was = boxAt(20.0);
        const QPointF at = handleOf(was, SelectionMask::BottomRight);
        Hand h(was);
        h.drag(at, at + QPointF(300, 20), mods);
        const QRectF b = drawingOf(h.last()).box;
        QVERIFY(b.width() > drawingOf(was).box.width() * 1.2);
        QVERIFY(std::abs(b.width() / b.height() - 2.0) < 1e-3);
    }
}

void TstShapeTool::sizingLeavesTheLayerWhereItIs()
{
    /* What was erased is in the layer's coordinates, so it does not move on the photo. */
    PixelContent was = boxAt(30.0, 1.5);
    was.strokes = "[]";
    const QPointF spot(1200, 900), on = toLayer(was, spot, kFrame);
    Hand h(was);
    const QPointF at = handleOf(was, SelectionMask::Left);
    h.drag(at, at - QPointF(200, 60));
    QVERIFY(close(toLayer(h.last(), spot, kFrame), on, 1e-9));
    QCOMPARE(h.last().strokes, was.strokes);
}

void TstShapeTool::turningIsAboutTheMiddle()
{
    const PixelContent was = boxAt(0.0);
    const QPointF mid = centerOf(was, kFrame);
    Hand h(was);
    std::array<QPointF, 4> q;
    for (int i = 0; i < 4; ++i) q[size_t(i)] = viewOf(handleOf(was, i));
    const QPointF knob = ToolBox::turnHandle(q);
    QCOMPARE(h.shape->handleAt(knob), int(ShapeEdit::Turn));
    const QPointF from = viewMap().inverted().map(knob);
    h.drag(from, mid + QPointF(500, 0));
    QVERIFY(std::abs(h.last().rotation - 90.0) < 0.01);
    QVERIFY(close(centerOf(h.last(), kFrame), mid));
    /* Shift: 15 degree steps. */
    h.tool.begin(LayerTool::Shape, was);
    h.drag(from, mid + QPointF(500, -480), Qt::ShiftModifier);
    QVERIFY(std::abs(h.last().rotation - 45.0) < 1e-6);
}

void TstShapeTool::aLineIsHeldByItsEnds()
{
    const QPointF a(1000, 800), b(1800, 1400);
    const PixelContent was = lineAt(a, b, ShapeEdit::Arrow);
    Hand h(was);
    QCOMPARE(h.shape->handleAt(viewOf(a)), int(ShapeEdit::From));
    QCOMPARE(h.shape->handleAt(viewOf(b)), int(ShapeEdit::To));
    h.drag(b + QPointF(10, 10), QPointF(1010, 2010));
    auto ends = ShapeEdit::endsOf(h.last(), drawingOf(h.last()), kFrame);
    QVERIFY(close(ends.first, a));
    QVERIFY(close(ends.second, QPointF(1000, 2000)));
    QVERIFY(std::abs(outlinePx(h.last()) - 20.0) < 0.01);

    h.tool.begin(LayerTool::Shape, was);
    h.drag(a, QPointF(1300, 500));
    ends = ShapeEdit::endsOf(h.last(), drawingOf(h.last()), kFrame);
    QVERIFY(close(ends.first, QPointF(1300, 500)));
    QVERIFY(close(ends.second, b));

    /* Between the handles it moves whole. */
    h.tool.begin(LayerTool::Shape, was);
    h.drag(a + (b - a) / 4.0, a + (b - a) / 4.0 + QPointF(100, -40));
    ends = ShapeEdit::endsOf(h.last(), drawingOf(h.last()), kFrame);
    QVERIFY(close(ends.first, a + QPointF(100, -40)));
    QVERIFY(close(ends.second, b + QPointF(100, -40)));
    QVERIFY(!h.fresh());

    /* One end put on the other leaves something to take hold of. */
    h.tool.begin(LayerTool::Shape, was);
    h.drag(b, a);
    QVERIFY(ShapeEdit::isDrawn(drawingOf(h.last())));
}

void TstShapeTool::itsMiddleBendsALine_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<QPointF>("to");
    QTest::addColumn<QPointF>("off");
    for (int t : {int(ShapeEdit::Line), int(ShapeEdit::Arrow)})
        for (const QPointF &to : {QPointF(1800, 1400), QPointF(200, 1000), QPointF(1100, 200)})
            for (const QPointF &off : {QPointF(0, -900), QPointF(250, 200), QPointF(-200, 60),
                                       QPointF(900, 30), QPointF(-700, -1500)})
                QTest::addRow("%d to %g,%g by %g,%g", t, to.x(), to.y(), off.x(), off.y())
                    << t << to << off;
}

void TstShapeTool::itsMiddleBendsALine()
{
    QFETCH(int, type);
    QFETCH(QPointF, to);
    QFETCH(QPointF, off);
    const QPointF from(1000, 800), mid = (from + to) / 2.0, way = to - from;
    const QPointF u = way / std::hypot(way.x(), way.y()), v(-u.y(), u.x());
    const PixelContent was = lineAt(from, to, type);
    Hand h(was);
    QCOMPARE(h.shape->handleAt(viewOf(mid)), int(ShapeEdit::Bend));
    /* Along the line as well as away from it: the handle is where it is dragged. */
    const QPointF press = mid + QPointF(8, -6), by = u * off.x() + v * off.y();
    h.drag(press, press + by);
    const PixelContent c = h.last();
    const Drawing d = drawingOf(c);
    QVERIFY(!h.fresh());
    QCOMPARE(h.steps(), 1);
    QVERIFY(close(ShapeEdit::middleOf(c, d, kFrame), mid + by));
    QCOMPARE(h.shape->handleAt(viewOf(mid + by)), int(ShapeEdit::Bend));
    const auto [a, b] = ShapeEdit::endsOf(c, d, kFrame);
    QVERIFY(close(a, from));
    QVERIFY(close(b, to));
    QCOMPARE(int(ShapeEdit::typeOf(d)), type);
    QCOMPARE(c.rotation, was.rotation);
    QCOMPARE(c.cx, was.cx);                         // what was erased stays where it was
    QCOMPARE(c.cy, was.cy);
    QVERIFY(std::abs(outlinePx(c) - 20.0) < 0.01);

    /* Shift: evenly, straight away from the line. */
    h.tool.begin(LayerTool::Shape, was);
    h.drag(press, press + by, Qt::ShiftModifier);
    if (std::abs(off.y()) > 50.0)
        QVERIFY(close(ShapeEdit::middleOf(h.last(), drawingOf(h.last()), kFrame),
                      mid + v * off.y()));
}

void TstShapeTool::aBentLineGoesStraightAgain()
{
    const QPointF a(1000, 800), b(1800, 1400), mid = (a + b) / 2.0;
    const PixelContent was = lineAt(a, b, ShapeEdit::Arrow);
    Hand h(was);
    h.drag(mid, mid + QPointF(-180, 240));
    const PixelContent bent = h.last();
    QVERIFY(!drawingOf(bent).bend.isNull());
    QVERIFY(bent.drawing.contains("bend"));
    /* Within a few pixels of the straight line, anywhere on it, it is as it was. */
    for (const QPointF &to : {mid + QPointF(-6, 8), a + (b - a) * 0.8 + QPointF(6, -8)}) {
        h.tool.begin(LayerTool::Shape, bent);
        h.drag(ShapeEdit::middleOf(bent, drawingOf(bent), kFrame), to);
        QCOMPARE(h.last().drawing, was.drawing);
    }
}

void TstShapeTool::aBentLineKeepsItsForm()
{
    /* A quarter as far off as it is long, and a tenth nearer to its end, whichever way it
       is made longer. */
    const QPointF a(1000, 800), b(1800, 1400), mid = (a + b) / 2.0;
    Hand h(lineAt(a, b, ShapeEdit::Arrow));
    h.drag(mid, mid + QPointF(-150, 200) + (b - a) / 10.0);
    const PixelContent bent = h.last();
    auto formed = [](const PixelContent &c, QPointF from, QPointF to) {
        const Drawing d = drawingOf(c);
        const QPointF way = to - from;
        const auto ends = ShapeEdit::endsOf(c, d, kFrame);
        return close(ends.first, from) && close(ends.second, to) &&
               close(ShapeEdit::middleOf(c, d, kFrame),
                     (from + to) / 2.0 + way / 10.0 + QPointF(-way.y(), way.x()) / 4.0);
    };
    QVERIFY(formed(bent, a, b));
    h.tool.begin(LayerTool::Shape, bent);
    h.drag(b, QPointF(900, 2000));
    QVERIFY(formed(h.last(), a, QPointF(900, 2000)));
    h.tool.begin(LayerTool::Shape, bent);
    h.drag(a, QPointF(2400, 1500));
    QVERIFY(formed(h.last(), QPointF(2400, 1500), b));
    QVERIFY(std::abs(ShapeEdit::sizeOf(bent, drawingOf(bent), kFrame).width() - 1000) < 0.05);
    QVERIFY(formed(ShapeEdit::sizedTo(bent, drawingOf(bent), 500, 0, kFrame), a, mid));
    /* A line of it is bent alike; a box is not, and nor is the line made of that. */
    PixelContent c = ShapeEdit::madeInto(bent, drawingOf(bent), ShapeEdit::Line, 1, kFrame);
    QVERIFY(formed(c, a, b));
    c = ShapeEdit::madeInto(bent, drawingOf(bent), ShapeEdit::Rectangle, 1, kFrame);
    QVERIFY(!c.drawing.contains("bend"));
    c = ShapeEdit::madeInto(c, drawingOf(c), ShapeEdit::Arrow, 1, kFrame);
    QVERIFY(drawingOf(c).bend.isNull());
}

void TstShapeTool::aBentLineIsHeldWhereItIs()
{
    /* From (1000, 1000) to (2000, 1000) by way of (1500, 500): evenly, so a parabola. */
    PixelContent c = lineAt(QPointF(1000, 1000), QPointF(2000, 1000), ShapeEdit::Arrow);
    c = ShapeEdit::bentTo(c, drawingOf(c), QPointF(1500, 500), false, 1.0, kFrame);
    auto away = [&c](QPointF p) { return ShapeEdit::outside(c, drawingOf(c), p, kFrame); };
    const QPointF on(1250, 625);
    QVERIFY(std::abs(away(QPointF(1500, 500))) < 0.05);
    QVERIFY(std::abs(away(on)) < 0.05);
    QVERIFY(std::abs(away(QPointF(1500, 440)) - 60.0) < 0.05);
    QVERIFY(std::abs(away(QPointF(1500, 1000)) - 433.01) < 0.05);   // the straight way
    QVERIFY(std::abs(away(QPointF(2030, 1040)) - 50.0) < 0.05);     // past its point
    Hand h(c);
    QCOMPARE(h.shape->handleAt(viewOf(on)), int(ShapeEdit::Inside));
    QCOMPARE(h.shape->handleAt(viewOf(QPointF(1500, 1000))), int(ShapeEdit::None));
    h.drag(on, on + QPointF(40, 80));
    QVERIFY(close(ShapeEdit::middleOf(h.last(), drawingOf(h.last()), kFrame),
                  QPointF(1540, 580)));
    /* Move's box is round all of it: its start is cut off square, 20 px wide. */
    const QRectF b = bounds(c, kFrame);
    QVERIFY(std::abs(b.top() - 490.0) < 0.1);
    QVERIFY(std::abs(b.left() - (1000.0 - 10.0 * 2.0 / std::sqrt(5.0))) < 0.1);
    QVERIFY(std::abs(b.bottom() - (1000.0 + 10.0 / std::sqrt(5.0))) < 0.1);
}

void TstShapeTool::aShortLineHasNoMiddle()
{
    /* 40 px of the view: its ends could not be told from its middle. */
    const QPointF a(1000, 800), b(1160, 800);
    PixelContent c = lineAt(a, b);
    Hand h(c);
    QVERIFY(h.shape->handleAt(viewOf((a + b) / 2.0)) != int(ShapeEdit::Bend));
    /* Bent far enough it is clear of them. */
    c = ShapeEdit::bentTo(c, drawingOf(c), QPointF(1080, 1100), false, 1.0, kFrame);
    h.tool.setContent(c);
    QCOMPARE(h.shape->handleAt(viewOf(QPointF(1080, 1100))), int(ShapeEdit::Bend));
}

void TstShapeTool::theNextLineIsStraight()
{
    PixelContent c = lineAt(QPointF(1000, 1000), QPointF(2000, 1000), ShapeEdit::Arrow);
    c = ShapeEdit::bentTo(c, drawingOf(c), QPointF(1500, 700), false, 1.0, kFrame);
    Hand h(c);
    h.drag(QPointF(2500, 2000), QPointF(3000, 2500));
    QVERIFY(h.fresh());
    QVERIFY(drawingOf(h.last()).bend.isNull());
}

void TstShapeTool::whatIsTakenHoldOf()
{
    PixelContent c = boxAt(0.0);
    /* The middle of the inside, well away from every handle, on a larger one. */
    c = ShapeEdit::sizedTo(c, drawingOf(c), 1600, 1200, kFrame);
    const QPointF in = centerOf(c, kFrame);
    Hand h(c);
    QCOMPARE(h.shape->handleAt(viewOf(in)), int(ShapeEdit::None));      // not filled
    const QPointF edge = handleOf(c, SelectionMask::Top) + QPointF(300, 0);
    QCOMPARE(h.shape->handleAt(viewOf(edge)), int(ShapeEdit::Inside));
    Drawing d = drawingOf(c);
    d.filled = true;
    c.drawing = LayerDrawing::ToJson(d);
    h.tool.setContent(c);
    QCOMPARE(h.shape->handleAt(viewOf(in)), int(ShapeEdit::Inside));
    h.drag(in, in + QPointF(80, 40));
    QVERIFY(close(centerOf(h.last(), kFrame), in + QPointF(80, 40)));
    QVERIFY(!h.fresh());
}

void TstShapeTool::anOutlineCanBeDrawnIn()
{
    PixelContent c = boxAt(0.0);
    c = ShapeEdit::sizedTo(c, drawingOf(c), 1600, 1200, kFrame);
    const QPointF in = centerOf(c, kFrame);
    Hand h(c);
    h.drag(in, in + QPointF(200, 100));
    QVERIFY(h.fresh());
    QVERIFY(close(handleOf(h.last(), SelectionMask::TopLeft), in));
}

void TstShapeTool::theNextOneLooksTheSameOnThePhoto()
{
    /* Move made the selected one twice as large, its outline with it: 40 photo px. */
    PixelContent c = boxAt(25.0, 2.0);
    c.strokes = "[]";
    Hand h(c);
    h.drag(QPointF(2500, 2000), QPointF(3000, 2500));
    QVERIFY(h.fresh());
    QVERIFY(std::abs(outlinePx(h.last()) - 40.0) < 0.01);
    QCOMPARE(h.last().rotation, 0.0);
    QVERIFY(h.last().strokes.isEmpty());
}

void TstShapeTool::shadowSliders()
{
    using namespace ShadowEdit;
    QCOMPARE(toLength(0), 0.0);
    QCOMPARE(toLength(100), kFarthest);
    for (int v = 0; v <= 100; ++v) QVERIFY(std::abs(toSlider(toLength(v)) - v) < 1e-9);

    /* Of a layer Move made twice as large: what the slider says is what the photo has. */
    Drawing d = look(ShapeEdit::Rectangle), next = d;
    QString name, text;
    QVERIFY(!change(d, next, ShapePanel::Width, 5.0, 2.0, name, text));     // not one
    QVERIFY(name.isEmpty());
    QVERIFY(change(d, next, On, true, 2.0, name, text));
    for (int field : {Strength, Softness, Distance}) {          // 41, 42 and 43
        name.clear();
        QVERIFY(change(d, next, field, double(field - 60), 2.0, name, text));
        QVERIFY(!name.isEmpty());
        QCOMPARE(text, QString::number(field - 60));
    }
    /* ...also after it went through the recipe, which keeps six decimals. */
    QVERIFY(LayerDrawing::FromJson(LayerDrawing::ToJson(d), d));
    LayerRows::Values rows;
    LayerRows::addShadow(rows, d, 2.0);
    const State s = LayerRows::shadowOf(rows, next);
    QVERIFY(s.on);
    QCOMPARE(s.strength, double(Strength - 60));
    QVERIFY(std::abs(s.softness - (Softness - 60)) < 0.1);
    QVERIFY(std::abs(s.distance - (Distance - 60)) < 0.1);

    /* The next one's falls as far on the photo. */
    PixelContent c = boxAt(25.0, 2.0);
    const double unit = ShapeEdit::unitOf(c, kFrame);
    const PixelContent fresh = ShapeEdit::freshLike(c, d, kFrame);
    const auto f = LayerDrawing::Read(fresh.drawing);
    QVERIFY(f && f->shaded);
    QVERIFY(std::abs(f->distance * ShapeEdit::unitOf(fresh, kFrame) - d.distance * unit) < 0.01);
    QVERIFY(std::abs(f->softness * ShapeEdit::unitOf(fresh, kFrame) - d.softness * unit) < 0.01);
}

void TstShapeTool::aShadowTurnedOffAndOn()
{
    /* Off, it is not in the recipe. It comes back as it was, and the rows show it so. */
    using namespace ShadowEdit;
    Drawing d = look(ShapeEdit::Arrow), next = d;
    QVERIFY(!LayerDrawing::ToJson(d).contains("shadow"));
    QString name, text;
    change(d, next, On, true, 1.6, name, text);
    change(d, next, Strength, 80.0, 1.6, name, text);
    change(d, next, Distance, 44.0, 1.6, name, text);
    remember(next, d, 1.6);
    const double distance = d.distance;
    change(d, next, On, false, 1.6, name, text);
    remember(next, d, 1.6);
    QVERIFY(!next.shaded);
    QVERIFY(LayerDrawing::FromJson(LayerDrawing::ToJson(d), d));
    QVERIFY(!LayerDrawing::ToJson(d).contains("softness"));
    LayerRows::Values rows;
    LayerRows::addShadow(rows, d, 1.6);
    const State s = LayerRows::shadowOf(rows, next);
    QVERIFY(!s.on);
    QCOMPARE(s.strength, 80.0);
    QVERIFY(std::abs(s.distance - 44.0) < 1e-6);
    change(d, next, On, true, 1.6, name, text);
    QCOMPARE(d.strength, 80.0);
    QVERIFY(std::abs(d.distance - distance) < 1e-9);

    /* ...and in the next session. */
    QHash<QString, QVariant> kept;
    save(next, [&kept](const char *key, const QVariant &v) { kept.insert(key, v); });
    Drawing later;
    load(later, [&kept](const char *key, const QVariant &otherwise) {
        return kept.value(key, otherwise);
    });
    QCOMPARE(later.shaded, next.shaded);
    QCOMPARE(later.strength, next.strength);
    QCOMPARE(later.softness, next.softness);
    QCOMPARE(later.distance, next.distance);
    kept.insert("softness", 1e9);                   // a settings file can be edited
    load(later, [&kept](const char *key, const QVariant &otherwise) {
        return kept.value(key, otherwise);
    });
    QCOMPARE(later.softness, kFarthest);
}

void TstShapeTool::oneDragIsOneStep()
{
    Hand h(boxAt(0.0));
    const QPointF at = handleOf(boxAt(0.0), SelectionMask::Right);
    h.drag(at, at + QPointF(100, 0));
    QCOMPARE(h.steps(), 1);
    QVERIFY(h.shaped.last().at(2).toBool());
    QVERIFY(h.shaped.size() > 1);
    /* Back where it was is no step. */
    h.tool.begin(LayerTool::Shape, boxAt(0.0));
    h.shaped.clear();
    h.tool.press(viewOf(at), Qt::NoModifier);
    h.tool.move(viewOf(at + QPointF(100, 0)), Qt::NoModifier);
    h.tool.move(viewOf(at), Qt::NoModifier);
    h.tool.release();
    QCOMPARE(h.steps(), 0);
}

void TstShapeTool::aClickIsNoStep()
{
    Hand h(blank(ShapeEdit::Rectangle));
    h.tool.press(viewOf(QPointF(700, 600)), Qt::NoModifier);
    h.tool.move(viewOf(QPointF(704, 604)), Qt::NoModifier);
    h.tool.release();
    QCOMPARE(h.shaped.size(), 0);
    QCOMPARE(h.clicked.size(), 1);
    QVERIFY(close(h.clicked.at(0).at(0).toPointF(), QPointF(700, 600)));
    /* So near in viewport pixels, whatever the zoom. */
    QVERIFY(std::abs(h.clicked.at(0).at(1).toDouble() - 7.0 / kZoom) < 1e-6);
}

void TstShapeTool::aContentPushedMidDragIsNotTaken()
{
    const PixelContent was = boxAt(0.0);
    const QPointF at = handleOf(was, SelectionMask::Right);
    Hand h(was);
    h.tool.press(viewOf(at), Qt::NoModifier);
    h.tool.move(viewOf(at + QPointF(100, 0)), Qt::NoModifier);
    h.tool.setContent(was);
    h.tool.release();
    QVERIFY(close(handleOf(h.last(), SelectionMask::Right), at + QPointF(100, 0)));
}

void TstShapeTool::keys()
{
    const PixelContent was = boxAt(0.0);
    Hand h(was);
    QVERIFY(h.key(Qt::Key_Right));
    QVERIFY(h.key(Qt::Key_Down, Qt::ShiftModifier));
    QCOMPARE(h.steps(), 2);
    QVERIFY(close(centerOf(h.last(), kFrame), centerOf(was, kFrame) + QPointF(1, 10)));
    QVERIFY(!h.key(Qt::Key_BracketLeft));
    QVERIFY(!h.key(Qt::Key_A));
    /* Tab asks for the next one, and Shift + Tab for the one before. */
    QSignalSpy next(h.shape, &ShapeTool::nextWanted);
    QVERIFY(h.key(Qt::Key_Tab));
    QVERIFY(h.key(Qt::Key_Backtab, Qt::ShiftModifier));
    QCOMPARE(next.size(), 2);
    QCOMPARE(next.at(0).at(0).toBool(), false);
    QCOMPARE(next.at(1).at(0).toBool(), true);
    QVERIFY(!h.key(Qt::Key_Tab, Qt::ControlModifier));
    QCOMPARE(h.steps(), 2);
    /* With none to nudge the arrows go on to the next photo, and Tab is not the tool's. */
    Hand none(blank(ShapeEdit::Rectangle));
    QVERIFY(!none.key(Qt::Key_Right));
    QVERIFY(!none.key(Qt::Key_Tab));
    for (int k : {int(Qt::Key_Escape), int(Qt::Key_Return)}) {
        h.finished.clear();
        h.tool.begin(LayerTool::Shape, was);
        QVERIFY(h.key(k));
        QCOMPARE(h.finished.size(), 1);
        QVERIFY(!h.finished.at(0).at(0).toBool());      // what was drawn is kept
        QVERIFY(!h.tool.isActive());
        QVERIFY(!h.key(k));
    }
}

void TstShapeTool::deleteNeverGetsPast()
{
    for (int k : {int(Qt::Key_Delete), int(Qt::Key_Backspace)}) {
        Hand h(boxAt(0.0));
        QVERIFY(h.key(k));
        QCOMPARE(h.deleted.size(), 1);
        /* Held down it does not go on to the next one, nor to the photo. */
        QVERIFY(h.key(k, Qt::NoModifier, /*repeat=*/true));
        QCOMPARE(h.deleted.size(), 1);
        Hand none(blank(ShapeEdit::Rectangle));
        QVERIFY(none.key(k));
        /* Nor in the middle of a drag, which it does not end. */
        Hand mid(boxAt(0.0));
        const QPointF at = handleOf(boxAt(0.0), SelectionMask::Right);
        mid.tool.press(viewOf(at), Qt::NoModifier);
        mid.tool.move(viewOf(at + QPointF(100, 0)), Qt::NoModifier);
        QVERIFY(mid.key(k));
        QCOMPARE(mid.deleted.size(), 0);
        QVERIFY(mid.tool.isDragging());
    }
}

void TstShapeTool::textLeavesDeleteToTheBox()
{
    LayerTool tool(makeCanvas());
    tool.begin(LayerTool::Text, blank(ShapeEdit::Rectangle));
    QKeyEvent e(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QVERIFY(!tool.wants(&e));
}

void TstShapeTool::numbersAreWithTheOutline()
{
    for (const double scale : {1.0, 2.0}) {
        PixelContent c = boxAt(0.0, scale);
        const QRectF b = bounds(c, kFrame);
        QSizeF s = ShapeEdit::sizeOf(c, drawingOf(c), kFrame);
        QVERIFY(std::abs(s.width() - 420.0 * scale) < 0.05);
        QVERIFY(std::abs(s.width() - b.width()) < 0.05);
        QVERIFY(std::abs(s.height() - b.height()) < 0.05);
        c = ShapeEdit::sizedTo(c, drawingOf(c), 1000, 0, kFrame);
        c = ShapeEdit::sizedTo(c, drawingOf(c), 0, 700, kFrame);
        s = ShapeEdit::sizeOf(c, drawingOf(c), kFrame);
        QVERIFY(std::abs(s.width() - 1000) < 0.05 && std::abs(s.height() - 700) < 0.05);
        QVERIFY(close(bounds(c, kFrame).topLeft(), b.topLeft()));
        /* Less than its outline is as small as it gets. */
        c = ShapeEdit::sizedTo(c, drawingOf(c), 1, 1, kFrame);
        QVERIFY(ShapeEdit::isDrawn(drawingOf(c)));
    }
}

void TstShapeTool::aLineKeepsItsWayWhenItsLengthIsTyped()
{
    const QPointF a(1000, 800), b(1600, 1600);              // 1000 px long
    PixelContent c = lineAt(a, b);
    c = ShapeEdit::sizedTo(c, drawingOf(c), 500, 0, kFrame);
    const auto ends = ShapeEdit::endsOf(c, drawingOf(c), kFrame);
    QVERIFY(close(ends.first, a));
    QVERIFY(close(ends.second, (a + b) / 2.0));
}

void TstShapeTool::oneTypeBecomesAnother()
{
    const PixelContent was = boxAt(30.0, 2.0);
    /* Of a rectangle and an ellipse only the kind changes. */
    PixelContent c = ShapeEdit::madeInto(was, drawingOf(was), ShapeEdit::Ellipse, 1, kFrame);
    QCOMPARE(int(ShapeEdit::typeOf(drawingOf(c))), int(ShapeEdit::Ellipse));
    QCOMPARE(drawingOf(c).box, drawingOf(was).box);
    QCOMPARE(c.rotation, was.rotation);
    /* A line runs across it. */
    c = ShapeEdit::madeInto(was, drawingOf(was), ShapeEdit::Arrow, 2, kFrame);
    QCOMPARE(drawingOf(c).heads, 2);
    const auto ends = ShapeEdit::endsOf(c, drawingOf(c), kFrame);
    QVERIFY(close(ends.first, handleOf(was, SelectionMask::TopLeft)));
    QVERIFY(close(ends.second, handleOf(was, SelectionMask::BottomRight)));
    QVERIFY(std::abs(outlinePx(c) - 40.0) < 0.01);
    /* A line and an arrow are in the same place. */
    const PixelContent l = ShapeEdit::madeInto(c, drawingOf(c), ShapeEdit::Line, 1, kFrame);
    QCOMPARE(drawingOf(l).heads, 0);
    QVERIFY(close(ShapeEdit::endsOf(l, drawingOf(l), kFrame).second, ends.second));
    /* And a box is drawn from end to end. */
    const PixelContent d = lineAt(QPointF(1800, 700), QPointF(900, 1500));
    c = ShapeEdit::madeInto(d, drawingOf(d), ShapeEdit::Rectangle, 1, kFrame);
    QCOMPARE(int(ShapeEdit::typeOf(drawingOf(c))), int(ShapeEdit::Rectangle));
    QCOMPARE(c.rotation, 0.0);
    QVERIFY(close(handleOf(c, SelectionMask::TopLeft), QPointF(900, 700)));
    QVERIFY(close(handleOf(c, SelectionMask::BottomRight), QPointF(1800, 1500)));
}

void TstShapeTool::aFilledBoxBecomesALineThatShows()
{
    PixelContent c = boxAt(0.0);
    Drawing d = drawingOf(c);
    d.filled = true;
    d.fill = 0xff30a0f0;
    d.outlined = false;
    c.drawing = LayerDrawing::ToJson(d);
    c = ShapeEdit::madeInto(c, drawingOf(c), ShapeEdit::Line, 1, kFrame);
    QCOMPARE(QColor(drawingOf(c).outline).name(), QColor(d.fill).name());
    QVERIFY(outlinePx(c) > 0.1);
}

void TstShapeTool::aLevelLineBecomesABoxThatIsNotFlat()
{
    const PixelContent l = lineAt(QPointF(1000, 800), QPointF(2000, 800));
    const PixelContent c = ShapeEdit::madeInto(l, drawingOf(l), ShapeEdit::Ellipse, 1, kFrame);
    const QRectF b = drawingOf(c).box;
    QVERIFY(std::abs(b.width() / b.height() - 10.0) < 0.01);
    QVERIFY(close(centerOf(c, kFrame), QPointF(1500, 800)));
}

void TstShapeTool::theEdgeOfEachShape()
{
    /* 400 x 200 about (1200, 900), its outline 20 wide. */
    PixelContent c = boxAt(0.0);
    auto away = [&c](QPointF p) { return ShapeEdit::outside(c, drawingOf(c), p, kFrame); };
    QVERIFY(std::abs(away(QPointF(1450, 900)) - 50.0) < 0.05);
    QVERIFY(std::abs(away(QPointF(1200, 900)) + 100.0) < 0.05);
    QVERIFY(std::abs(away(QPointF(1430, 1040)) - 50.0) < 0.05);     // off a corner
    QVERIFY(ShapeEdit::isOn(c, drawingOf(c), QPointF(1412, 900), 4, kFrame));
    QVERIFY(!ShapeEdit::isOn(c, drawingOf(c), QPointF(1416, 900), 4, kFrame));
    QVERIFY(!ShapeEdit::isOn(c, drawingOf(c), QPointF(1200, 900), 4, kFrame));
    /* Round corners: the corner itself is no longer on it. */
    Drawing d = drawingOf(c);
    d.corner = 100.0;
    c.drawing = LayerDrawing::ToJson(d);
    QVERIFY(std::abs(away(QPointF(1400, 1000)) - (std::sqrt(2.0) - 1.0) * 100.0) < 0.05);

    c = boxAt(0.0, 1.0, ShapeEdit::Ellipse);
    QVERIFY(std::abs(away(QPointF(1450, 900)) - 50.0) < 0.05);
    QVERIFY(std::abs(away(QPointF(1200, 1050)) - 50.0) < 0.05);
    QVERIFY(away(QPointF(1390, 990)) > 10.0);
    QVERIFY(away(QPointF(1200, 900)) < 0.0);

    c = lineAt(QPointF(1000, 1000), QPointF(1300, 1400));
    QVERIFY(std::abs(away(QPointF(1150, 1200))) < 0.05);
    QVERIFY(std::abs(away(QPointF(1150 + 40, 1200 - 30)) - 50.0) < 0.05);
    QVERIFY(std::abs(away(QPointF(1300 + 30, 1400 + 40)) - 50.0) < 0.05);
}

/* ---- Several on a layer ---- */

void TstShapeTool::oneOfSeveral_data()
{
    QTest::addColumn<double>("rotation");
    QTest::addColumn<double>("scale");
    QTest::newRow("as made") << 0.0 << 1.0;
    QTest::newRow("scaled") << 0.0 << 1.7;
    QTest::newRow("turned") << -118.0 << 1.0;
    QTest::newRow("both") << 33.0 << 0.45;
}

void TstShapeTool::oneOfSeveral()
{
    /* The same handles, on the one that is in hand, and the others are not touched. */
    QFETCH(double, rotation);
    QFETCH(double, scale);
    const PixelContent layer = among(boxAt(25.0), rotation, scale);
    const LayerDrawing::Items had = itemsOf(layer);
    const PixelContent was = LayerItems::alone(layer, had[1], kFrame);
    QVERIFY(std::abs(outlinePx(was) - 20.0) < 0.01);
    QVERIFY(close(handleOf(was, SelectionMask::TopLeft),
                  handleOf(boxAt(25.0), SelectionMask::TopLeft)));

    Hand h(was);
    PixelContent now = layer;
    auto put = [&] {
        const auto with = LayerItems::put(now, 1, h.last(), kFrame);
        QVERIFY(with);
        now = *with;
        const LayerDrawing::Items is = itemsOf(now);
        QCOMPARE(is.size(), had.size());
        QCOMPARE(is[0].json, had[0].json);
        QCOMPARE(is[2].json, had[2].json);
        QCOMPARE(now.rotation, layer.rotation);
        QCOMPARE(now.size, layer.size);
        QCOMPARE(QPointF(now.cx, now.cy), QPointF(layer.cx, layer.cy));
        h.tool.begin(LayerTool::Shape, LayerItems::alone(now, is[1], kFrame));
    };
    auto shown = [&] { return LayerItems::alone(now, itemsOf(now)[1], kFrame); };

    /* Sized by a corner. */
    const QPointF at = handleOf(was, SelectionMask::BottomRight);
    const QPointF stays = handleOf(was, SelectionMask::TopLeft);
    h.drag(at, at + QPointF(180, 140));
    put();
    QVERIFY(close(handleOf(shown(), SelectionMask::BottomRight), at + QPointF(180, 140)));
    QVERIFY(close(handleOf(shown(), SelectionMask::TopLeft), stays));
    QVERIFY(std::abs(outlinePx(shown()) - 20.0) < 0.05);

    /* Turned about its own middle. */
    const QPointF mid = centerOf(shown(), kFrame);
    std::array<QPointF, 4> q;
    for (int i = 0; i < 4; ++i) q[size_t(i)] = viewOf(handleOf(shown(), i));
    h.drag(viewMap().inverted().map(ToolBox::turnHandle(q)), mid + QPointF(500, 0));
    put();
    QVERIFY(std::abs(shown().rotation - 90.0) < 0.01);
    QVERIFY(close(centerOf(shown(), kFrame), mid));

    /* Moved by its outline, and with the keys: photo pixels, whatever its layer's are. */
    const QPointF edge = handleOf(shown(), SelectionMask::Top) + QPointF(0, 60);
    h.drag(edge, edge + QPointF(-240, 90));
    put();
    QVERIFY(close(centerOf(shown(), kFrame), mid + QPointF(-240, 90)));
    QVERIFY(h.key(Qt::Key_Right, Qt::ShiftModifier));
    put();
    QVERIFY(close(centerOf(shown(), kFrame), mid + QPointF(-230, 90)));

    /* The line on top is held by its end. */
    const auto line = [&] { return LayerItems::alone(now, itemsOf(now)[2], kFrame); };
    const auto [a, b] = ShapeEdit::endsOf(line(), drawingOf(line()), kFrame);
    QVERIFY(close(a, QPointF(300, 2500)) && close(b, QPointF(900, 2200)));
    h.tool.begin(LayerTool::Shape, line());
    h.drag(b, QPointF(1200, 2700));
    now = *LayerItems::put(now, 2, h.last(), kFrame);
    const auto [c, d] = ShapeEdit::endsOf(line(), drawingOf(line()), kFrame);
    QVERIFY(close(c, a) && close(d, QPointF(1200, 2700)));
}

void TstShapeTool::rowsOfSeveral()
{
    using P = ShapePanel;
    const double px = 4000.0;
    Drawing box = look(ShapeEdit::Rectangle), line = look(ShapeEdit::Line);
    LayerRows::Values v;
    LayerRows::addShape(v, box, px);
    LayerRows::addShape(v, line, px);
    /* As wide and in the same color, though one is a line; a line has no fill. */
    QCOMPARE(v.mixed, QSet<int>{P::Type});
    QCOMPARE(v.value(P::Width, 0.0), 20.0);
    QVERIFY(v.has(P::Filled) && !v.has(P::Fill) && !v.has(P::Heads));
    QCOMPARE(v.value(P::Heads, 2), 2);                  // what an arrow would come with

    /* A box that is filled beside one that is not: its color is not mixed with none. */
    Drawing filled = box;
    filled.filled = true;
    filled.fill = qRgb(200, 10, 10);
    filled.width = 0.0050001;                           // to a hair the same: 20 px
    LayerRows::addShape(v, filled, px);
    QCOMPARE(v.mixed, (QSet<int>{P::Type, P::Filled}));
    QCOMPARE(v.value(P::Fill, QColor()), QColor(200, 10, 10));
    filled.fill = qRgb(10, 200, 10);
    filled.width = 0.01;
    filled.corner = 30.0;
    LayerRows::addShape(v, filled, px);
    QCOMPARE(v.mixed, (QSet<int>{P::Type, P::Filled, P::Fill, P::Width, P::Corner}));

    /* The shadow: one that is off has no strength to differ in. */
    LayerRows::Values s;
    Drawing shaded = box, next = box;
    shaded.shaded = true;
    shaded.strength = 70.0;
    LayerRows::addShadow(s, box, 1.0);
    LayerRows::addShadow(s, shaded, 1.0);
    ShadowEdit::State st = LayerRows::shadowOf(s, next);
    QCOMPARE(st.mixed, QSet<int>{ShadowEdit::On});
    QCOMPARE(st.strength, 70.0);
    shaded.strength = 20.0;
    LayerRows::addShadow(s, shaded, 1.0);
    QCOMPARE(LayerRows::shadowOf(s, next).mixed,
             (QSet<int>{ShadowEdit::On, ShadowEdit::Strength}));
}

void TstShapeTool::aMixedNumber()
{
    /* It says so, and is silent until something else is typed, which is for all. */
    QWidget window;
    PanelParts::NumberBox *n = PanelParts::Number(&window, 0.1, 9999, 1, " px", {},
                                                  "9999.9 px");
    n->setNumber(12.0, false);
    QCOMPARE(n->text(), QString("12.0 px"));
    QSignalSpy changed(n, &QDoubleSpinBox::valueChanged);
    n->setNumber(12.0, true);
    QCOMPARE(n->text(), PanelParts::Mixed());
    QVERIFY(n->isMixed());
    changed.clear();                                // the panel does not listen meanwhile
    QTest::keyClick(n, Qt::Key_Return);
    QTest::keyClick(n, Qt::Key_Up);
    QVERIFY(n->isMixed() && changed.isEmpty());
    QTest::keyClicks(n, "7.5");
    QVERIFY(changed.isEmpty());                     // not at every digit
    QTest::keyClick(n, Qt::Key_Return);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.first().at(0).toDouble(), 7.5);
    QVERIFY(!n->isMixed());
    /* Deleted and nothing typed: still mixed. */
    n->setNumber(12.0, true);
    changed.clear();
    QTest::keyClick(n, Qt::Key_Backspace);
    QTest::keyClick(n, Qt::Key_Return);
    QVERIFY(n->isMixed());
    QCOMPARE(n->text(), PanelParts::Mixed());
    /* Back to one number, the smallest among them. */
    n->setNumber(0.1, false);
    QCOMPARE(n->text(), QString("0.1 px"));
    QVERIFY(!n->isMixed());
    QTest::keyClick(n, Qt::Key_Down);
    QCOMPARE(n->value(), 0.1);
}

QTEST_MAIN(TstShapeTool)
#include "tst_shapetool.moc"
