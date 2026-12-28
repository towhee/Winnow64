/*
    SELECTING ON THE PHOTO WITH NO TOOL IN HAND (Develop/Layers/itempicker.h, "Text and
    Shapes" under "Layers in Develop" in notes/Documentation.md), driven as ImageView
    drives it, with no window.

    What has to hold: a click on an item's border or inside it is that item's, however its
    layer and it are turned; where borders overlap the smallest one is reached; beside
    them all, and beside the picture, the press is left to the view, which zooms; and
    after an Undo what is selected is still the same shapes. What is selected has handles:
    a text's corner makes its letters larger with the far corner staying put, a shape's
    handle goes where the pointer takes it with the far side staying put, a line's middle
    bends it, and the round one turns it about its middle. None of them touches the other
    items or the outline's width. Strokes of paint are hit on the paint, have a text's
    handles, and larger are thicker too. A drag inside a selected one moves all that are selected
    and nothing else; inside one that is not, it is the view's. A double-click opens a text,
    also a small one that the first click covered with handles, and nothing else. What is on
    the other layers that show, texts, shapes and paint, is clicked and opened too, by the
    name of its layer, but has no handles, and is not dragged until it is selected, alone
    or along with others. Lined up, those that are selected and no others move, only
    sideways or only up and down, and by what is seen of them: it is measured here on the
    pixels. Evenly spaced, the outer two stay and
    the gaps are the same, or their middles are as far apart where there is no room for
    gaps, and never do two change places.
*/

#include <QtTest>
#include <QSignalSpy>

#include "Develop/Layers/itempicker.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/shapeedit.h"
#include "Main/global.h"

using namespace LayerTransform;

namespace {

const QSizeF kFrame(4000, 3000);
constexpr double kZoom = 0.25;              // the photo at a quarter size, from (50, 20)

QPointF viewOf(QPointF photo) { return QPointF(50, 20) + photo * kZoom; }

ToolCanvas makeCanvas()
{
    ToolCanvas c;
    c.toView = [](QPointF n) {
        return viewOf(QPointF(n.x() * kFrame.width(), n.y() * kFrame.height()));
    };
    c.toNorm = [](QPointF v) {
        const QPointF p = (v - QPointF(50, 20)) / kZoom;
        return QPointF(p.x() / kFrame.width(), p.y() / kFrame.height());
    };
    c.frame = [] { return kFrame; };
    c.update = [] {};
    c.onPicture = [](QPointF v) {
        return QRectF(QPointF(50, 20), kFrame * kZoom).contains(v);
    };
    return c;
}

PixelContent blank(LayerDrawing::Kind kind)
{
    LayerDrawing::Drawing d;
    d.kind = kind;
    d.filled = false;
    d.outlined = true;
    d.width = 0.005;                                    // 20 photo px
    return ShapeEdit::freshLike(freshPaint(kFrame), d, kFrame);
}

/* Not filled, so that inside it there is nothing of it. */
PixelContent boxAt(QPointF a, QPointF b, double rotation = 0.0)
{
    const PixelContent c = blank(LayerDrawing::Kind::Rect);
    return turnedTo(ShapeEdit::drawnBox(c, *LayerDrawing::Read(c.drawing), a, b,
                                        QPointF(1, 0), false, false, kFrame),
                    rotation, kFrame);
}

PixelContent lineAt(QPointF a, QPointF b)
{
    const PixelContent c = blank(LayerDrawing::Kind::Line);
    return ShapeEdit::lineTo(c, *LayerDrawing::Read(c.drawing), a, b, kFrame);
}

PixelContent layerOf(const QVector<PixelContent> &shapes, double rotation = 0.0)
{
    PixelContent c = turnedTo(freshPaint(kFrame), rotation, kFrame);
    for (int i = 0; i < shapes.size(); ++i) c = *LayerItems::put(c, i, shapes.at(i), kFrame);
    return c;
}

/* A big frame, a small one inside it, and a line beside them. */
PixelContent three(double rotation = 0.0)
{
    return layerOf({boxAt({500, 500}, {2500, 2000}), boxAt({1000, 1000}, {1400, 1200}),
                    lineAt({2800, 600}, {3600, 1400})}, rotation);
}

/* Strokes through points of the photo, with a brush `size` percent of its long edge. */
PixelContent paintAlong(const std::vector<std::vector<QPointF>> &paths, double size)
{
    LayerStrokes::List all;
    for (const auto &path : paths) {
        LayerStrokes::Stroke s;
        s.what = LayerStrokes::Do::Paint;
        s.size = size;
        for (const QPointF &p : path)
            s.pts.emplace_back(LayerStrokes::Settled(p.x() / kFrame.width()),
                               LayerStrokes::Settled(p.y() / kFrame.height()));
        all.push_back(s);
    }
    return StrokeItems::withStrokes(freshPaint(kFrame), all);
}

/* A level stroke that fills each box but for the round ends. */
PixelContent paintIn(const QVector<QRectF> &boxes)
{
    LayerStrokes::List all;
    for (const QRectF &b : boxes) {
        const double r = b.height() / 2.0, y = b.center().y();
        all.push_back(LayerStrokes::FromJson(
            paintAlong({{{b.left() + r, y}, {b.right() - r, y}}},
                       b.height() / kFrame.width() * 100.0).strokes).front());
    }
    return StrokeItems::withStrokes(freshPaint(kFrame), all);
}

struct Hand {
    ItemPicker picker{makeCanvas()};
    QSignalSpy clicked{&picker, &ItemPicker::clicked};

    explicit Hand(const PixelContent &c, const QVector<int> &selected = {})
    {
        picker.setContent(c, selected);
    }
    /* True = it was on an item, and so not the view's. */
    bool click(QPointF photo, bool toggle = false)
    {
        const bool on = picker.press(viewOf(photo));
        if (on) picker.release(viewOf(photo), toggle);
        return on;
    }
    int last() const { return clicked.isEmpty() ? -1 : clicked.last().at(0).toInt(); }
};

PixelContent wordsAt(const QString &words, QPointF at, double rotation = 0.0)
{
    LayerDrawing::Drawing d;
    d.kind = LayerDrawing::Kind::Text;
    d.font = LayerDrawing::FirstFamily();
    d.style = LayerDrawing::StyleFor(d.font, QString());
    d.text = words;
    d.at = at / kFrame.width();
    d.outlined = true;
    LayerDrawing::MakeLetters(d);
    PixelContent c = freshPaint(kFrame);
    c.drawing = LayerDrawing::ToJson(d);
    return turnedTo(c, rotation, kFrame);
}

/* The picker and a recipe, joined as DevelopProperties joins them. */
struct Joined {
    PixelContent layer, before;                         // before = when it was taken hold of
    QVector<int> selected;
    ItemPicker picker{makeCanvas()};
    QSignalSpy clicked{&picker, &ItemPicker::clicked};
    int steps = 0;                                      // drags that ended

    Joined(const PixelContent &c, const QVector<int> &of) : layer(c), selected(of)
    {
        picker.setContent(layer, selected);
        QObject::connect(&picker, &ItemPicker::placed, &picker,
                         [this](int i, const PixelContent &one, bool done) {
            layer = *LayerItems::put(layer, i, one, kFrame);
            steps += done;
            picker.setContent(layer, selected);
        });
        QObject::connect(&picker, &ItemPicker::grabbed, &picker, [this] { before = layer; });
        QObject::connect(&picker, &ItemPicker::moved, &picker, [this](QPointF by, bool done) {
            layer = *LayerItems::changed(before, kFrame, [&](PixelContent &one, int i) {
                if (!selected.contains(i)) return false;
                one = LayerTransform::moved(one, by, false, kFrame);
                return true;
            });
            steps += done;
            picker.setContent(layer, selected);
        });
    }
    PixelContent one(int i) const
    {
        return LayerItems::alone(layer, (*LayerDrawing::ReadItems(layer.drawing))[size_t(i)],
                                 kFrame);
    }
    /* On screen, where its handles are. */
    std::array<QPointF, 4> box(int i) const
    {
        auto q = corners(one(i), kFrame);
        for (QPointF &p : q) p = viewOf(p);
        return ToolBox::grown(q, ItemHandles::kOut);
    }
    double size(int i) const
    {
        return LayerDrawing::Read(one(i).drawing)->size * unitOf(one(i), kFrame);
    }
    bool pull(QPointF from, QPointF to, Qt::KeyboardModifiers mods = Qt::NoModifier)
    {
        if (!picker.grab(from)) return false;
        picker.dragTo((from + to) / 2.0, mods);
        picker.dragTo(to, mods);
        picker.drop(false);
        return true;
    }
};

LayerDrawing::Items itemsOf(const PixelContent &c)
{
    return *LayerDrawing::ReadItems(c.drawing);
}

} // namespace

class TstItemPicker : public QObject
{
    Q_OBJECT
private slots:
    void pointedAtInTheMenu();
    void onTheBorderAndInside_data();
    void onTheBorderAndInside();
    void theSmallestIsReached();
    void besideThemIsTheViews();
    void aTurnedOneIsWhereItIsSeen();
    void aLevelLineCanBeHit();
    void toggleIsPassedOn();
    void aPressThatLeavesItIsNoClick();
    void strokesAreHitOnThePaint();
    void aStrokeIsPulled_data();
    void aStrokeIsPulled();
    void strokesTakenOut();
    void nothingBesideThePicture();
    void anUnreadableOneKeepsItsPlace();
    void theHoverGoesWithTheItem();
    void whereTheyAreAfterAnUndo();
    void aTextIsSizedByItsCorners_data();
    void aTextIsSizedByItsCorners();
    void aTextIsTurnedByTheRoundOne();
    void aShapeIsSizedByItsHandles_data();
    void aShapeIsSizedByItsHandles();
    void aShapeIsTurnedByTheRoundOne();
    void aLineIsHeldByItsEndsAndMiddle();
    void onlySelectedOnesHaveHandles();
    void aDragInsideMovesIt_data();
    void aDragInsideMovesIt();
    void aDragMovesAllThatAreSelected();
    void whatIsNotMoved();
    void aHandleTakenFromIt();
    void aSecondClickOpensAText();
    void aDoubleClickOpensAText();
    void aSmallTextOpensToo();
    void textsOfOtherLayers();
    void shapesAndPaintOfOtherLayers();
    void selectedOnSeveralLayers();
    void theLayersThatShow();
    void theLayersForAnother();
    void whatIsSeenOfIt();
    void linedUp_data();
    void linedUp();
    void spacedEvenly_data();
    void spacedEvenly();
    void theNextOne();
    void aZoomedViewGoesToIt();
    void itIsDrawn();
};

void TstItemPicker::onTheBorderAndInside_data()
{
    QTest::addColumn<double>("rotation");
    QTest::newRow("as made") << 0.0;
    QTest::newRow("on a turned layer") << 34.0;
}

void TstItemPicker::onTheBorderAndInside()
{
    /* On a turned layer the shapes are put where they are on the photo all the same. */
    QFETCH(double, rotation);
    Hand h(three(rotation));
    QVERIFY(h.click({500, 1300}));                      // its outline
    QCOMPARE(h.last(), 0);
    QVERIFY(h.click({2000, 1700}));                     // inside, where there is nothing
    QCOMPARE(h.last(), 0);
    QVERIFY(h.click({3200, 1000}));
    QCOMPARE(h.last(), 2);
    QCOMPARE(h.clicked.size(), 3);
}

void TstItemPicker::theSmallestIsReached()
{
    /* Whichever is on top. */
    const PixelContent big = boxAt({500, 500}, {2500, 2000});
    const PixelContent small1 = boxAt({1000, 1000}, {1400, 1200});
    Hand above(layerOf({big, small1})), below(layerOf({small1, big}));
    QVERIFY(above.click({1200, 1100}) && below.click({1200, 1100}));
    QCOMPARE(above.last(), 1);
    QCOMPARE(below.last(), 0);
    /* Of two the same, the one that is seen. */
    Hand twins(layerOf({big, big}));
    QVERIFY(twins.click({1200, 1100}));
    QCOMPARE(twins.last(), 1);
}

void TstItemPicker::besideThemIsTheViews()
{
    Hand h(three());
    QVERIFY(!h.click({200, 200}));
    QVERIFY(!h.click({2600, 1300}));
    QVERIFY(!h.click({3500, 700}));                     // in the line's upright box
    QVERIFY(h.clicked.isEmpty());
    Hand none((PixelContent()));
    QVERIFY(!none.picker.isActive() && !none.click({1200, 1100}));
}

void TstItemPicker::aTurnedOneIsWhereItIsSeen()
{
    /* On end, about (1500, 1050). */
    Hand h(layerOf({boxAt({1000, 1000}, {2000, 1100}, 90.0)}));
    QVERIFY(h.click({1500, 650}));
    QVERIFY(!h.click({1100, 1050}));
}

void TstItemPicker::aLevelLineCanBeHit()
{
    Hand h(layerOf({lineAt({1000, 1000}, {2000, 1000})}));
    QVERIFY(h.click({1500, 1000}));
    QVERIFY(h.click({1500, 1025}));                     // six screen pixels off it
    QVERIFY(!h.click({1500, 1080}));
}

void TstItemPicker::toggleIsPassedOn()
{
    Hand h(three());
    h.click({1200, 1100}, true);
    QCOMPARE(h.clicked.last().at(1).toBool(), true);
    h.click({1200, 1100});
    QCOMPARE(h.clicked.last().at(1).toBool(), false);
}

void TstItemPicker::aPressThatLeavesItIsNoClick()
{
    Hand h(three());
    QVERIFY(h.picker.press(viewOf({1200, 1100})));
    h.picker.release(viewOf({2000, 1700}), false);      // on another one
    QVERIFY(h.picker.press(viewOf({1200, 1100})));
    h.picker.cancel();                                  // a pan
    QVERIFY(!h.picker.isPressed());
    h.picker.release(viewOf({1200, 1100}), false);
    QVERIFY(h.clicked.isEmpty());
}

void TstItemPicker::strokesAreHitOnThePaint()
{
    PixelContent c = freshPaint(kFrame);
    Hand empty(c);
    QVERIFY(!empty.picker.isActive());                  // nothing painted yet
    /* A corner painted with a brush 80 photo pixels wide, and one that crosses it. */
    c = paintAlong({{{500, 500}, {500, 2000}, {2500, 2000}}, {{300, 1000}, {1500, 1000}}}, 2.0);
    QVERIFY(c.isPaint());
    Hand h(c);
    QVERIFY(h.click({500, 1500}));
    QCOMPARE(h.last(), 0);
    QVERIFY(h.click({2000, 2030}));
    QCOMPARE(h.last(), 0);
    QVERIFY(h.click({1200, 1000}));                     // in the first one's box as well
    QCOMPARE(h.last(), 1);
    QVERIFY(h.click({500, 1000}));                      // where they cross: the upper one
    QCOMPARE(h.last(), 1);
    QVERIFY(!h.click({1500, 1500}));                    // in its box, and not on it
    /* Selected, it can be taken hold of there, but not where another one is. */
    h.picker.setContent(c, {0});
    QVERIFY(h.click({1500, 1500}));
    QCOMPARE(h.last(), 0);
    QVERIFY(h.click({1200, 1000}));
    QCOMPARE(h.last(), 1);
    /* What was erased is no item, and does not count. */
    LayerStrokes::List all = LayerStrokes::FromJson(c.strokes);
    LayerStrokes::Stroke hole;
    hole.pts = {{0.5, 0.5}};
    all.insert(all.begin() + 1, hole);
    h.picker.setContent(StrokeItems::withStrokes(c, all), {});
    QVERIFY(h.click({1200, 1000}));
    QCOMPARE(h.last(), 1);
    /* Words on a wide stroke are reached, and the stroke beside them. */
    ItemPicker p(makeCanvas());
    p.setContent(paintIn({{1000, 1000, 2400, 800}}), {},
                 {{"words", layerOf({wordsAt("Heron", {1500, 1500})})}});
    QVERIFY(p.itemAt(viewOf({1520, 1480})) >= ItemPicker::kElsewhere);
    QCOMPARE(p.itemAt(viewOf({3000, 1200})), 0);
    /* Some of them still in the file: none can be selected. A pasted picture has none. */
    PixelContent stored = c, pasted = c;
    stored.strokeAsset = "0123";
    pasted.asset = "0123";
    QVERIFY(!Hand(stored).picker.isActive());
    QVERIFY(!Hand(pasted).picker.isActive());
}

void TstItemPicker::aStrokeIsPulled_data()
{
    onTheBorderAndInside_data();
}

void TstItemPicker::aStrokeIsPulled()
{
    /* Moved, sized and turned by its handles; the others and what was erased stay, to the
       digit. */
    QFETCH(double, rotation);
    PixelContent layer = paintAlong({{{600, 600}, {900, 800}},
                                     {{1500, 1200}, {2100, 1200}, {2100, 1700}}}, 2.0);
    LayerStrokes::List made = LayerStrokes::FromJson(layer.strokes);
    LayerStrokes::Stroke hole;
    hole.pts = {{0.5, 0.5}};
    made.push_back(hole);
    layer = turnedTo(StrokeItems::withStrokes(layer, made), rotation, kFrame);
    int steps = 0;
    PixelContent before;
    ItemPicker p(makeCanvas());
    p.setContent(layer, {1});
    QObject::connect(&p, &ItemPicker::grabbed, &p, [&] { before = layer; });
    auto change = [&](auto what, bool done) {
        layer = *StrokeItems::changed(before, *StrokeItems::read(before), kFrame, what);
        steps += done;
        p.setContent(layer, {1});
    };
    QObject::connect(&p, &ItemPicker::placed, &p,
                     [&](int item, const PixelContent &now, bool done) {
        change([&, now](PixelContent &one, int i) {
            if (i != item) return false;
            one = now;
            return true;
        }, done);
    });
    QObject::connect(&p, &ItemPicker::moved, &p, [&](QPointF by, bool done) {
        change([&, by](PixelContent &one, int i) {
            if (i != 1) return false;
            one = moved(one, by, false, kFrame);
            return true;
        }, done);
    });
    auto stroke = [&](size_t k) { return LayerStrokes::FromJson(layer.strokes)[k]; };
    auto box = [&] { return corners(StrokeItems::alone(layer, stroke(1), kFrame), kFrame); };
    auto at = [&](size_t k) { return StrokeItems::pathOf(layer, stroke(1), kFrame).pts[k]; };
    auto handles = [&] {
        auto q = box();
        for (QPointF &c : q) c = viewOf(c);
        return ToolBox::grown(q, ItemHandles::kOut);
    };
    auto pull = [&](QPointF from, QPointF to) {
        if (!p.grab(from)) return false;
        p.dragTo((from + to) / 2.0, Qt::NoModifier);
        p.dragTo(to, Qt::NoModifier);
        p.drop(false);
        return true;
    };
    auto close = [](QPointF a, QPointF b) { return QLineF(a, b).length() < 1.0; };

    /* Moved, from anywhere on it. */
    const QPointF a = at(0), b = at(2), by(300, -140);
    p.hoverAt(viewOf(a));
    QCOMPARE(p.cursor().shape(), Qt::SizeAllCursor);
    QVERIFY(pull(viewOf(a), viewOf(a + by)));
    QVERIFY(close(at(0), a + by) && close(at(2), b + by));
    QCOMPARE(stroke(1).size, 2.0);
    QCOMPARE(stroke(1).turn, 0.0);

    /* A corner: half as large and half as thick, the far corner staying. */
    const auto q = box();
    const auto h = handles();
    QVERIFY(pull(h[2], h[2] + (viewOf(q[0]) - viewOf(q[2])) / 2.0));
    QVERIFY(close(box()[0], q[0]) && close(box()[2], (q[0] + q[2]) / 2.0));
    QVERIFY(std::abs(stroke(1).size - 1.0) < 0.01);

    /* The round one: a quarter turn about its middle. Its box turns with it, and it is as
       large as before. */
    const auto r = box();
    const QPointF middle = (r[0] + r[2]) / 2.0, end = at(2);
    const QPointF knob = ToolBox::turnHandle(handles()), arm = knob - viewOf(middle);
    QVERIFY(pull(knob, viewOf(middle) + QPointF(-arm.y(), arm.x())));
    QVERIFY(std::abs(wrapped(stroke(1).turn - 90.0)) < 0.01);
    const QPointF off = end - middle;
    QVERIFY(close(at(2), middle + QPointF(-off.y(), off.x())));
    QVERIFY(close(box()[0], middle + QPointF(-(r[0] - middle).y(), (r[0] - middle).x())));
    QVERIFY(std::abs(QLineF(box()[0], box()[1]).length() - QLineF(r[0], r[1]).length()) < 1.0);

    QCOMPARE(steps, 3);
    QVERIFY(stroke(0) == made[0] && stroke(2) == made[2]);
}

void TstItemPicker::strokesTakenOut()
{
    /* Some of them deleted, and where the others are after that and after its Undo. What
       was erased stays. */
    PixelContent c = paintAlong({{{100, 100}}, {{600, 600}}, {{900, 900}}}, 2.0);
    LayerStrokes::List all = LayerStrokes::FromJson(c.strokes);
    LayerStrokes::Stroke hole;
    hole.pts = {{0.5, 0.5}};
    all.insert(all.begin() + 1, hole);
    c = StrokeItems::withStrokes(c, all);
    const PixelContent less = StrokeItems::without(c, all, {1});
    const LayerStrokes::List left = LayerStrokes::FromJson(less.strokes);
    QCOMPARE(left.size(), size_t(3));
    QVERIFY(left[0] == all[0] && left[1] == hole && left[2] == all[3]);
    using V = QVector<int>;
    QCOMPARE(StrokeItems::whereNow(all, left, V({2, 1, 0})), V({1, 0}));
    QCOMPARE(StrokeItems::whereNow(left, all, V({1, 0})), V({2, 0}));
    /* Another color for one: nothing else of it changes, nor any of the others. */
    const PixelContent red = StrokeItems::restyled(c, all, {2},
        [](LayerStrokes::Stroke &s, int) { s.color = qRgb(255, 0, 0); });
    LayerStrokes::List now = LayerStrokes::FromJson(red.strokes);
    QCOMPARE(now[3].color, qRgb(255, 0, 0));
    now[3].color = all[3].color;
    QVERIFY(now == all);
    QVERIFY(StrokeItems::restyled(c, all, {2}, [](LayerStrokes::Stroke &, int) {}) == c);
}

void TstItemPicker::nothingBesideThePicture()
{
    Hand h(layerOf({boxAt({3000, 1000}, {5000, 2000})}));       // half off the photo
    QVERIFY(h.click({3500, 1500}));
    QVERIFY(!h.click({4500, 1500}));
}

void TstItemPicker::anUnreadableOneKeepsItsPlace()
{
    PixelContent c = three();
    LayerDrawing::Items items = itemsOf(c);
    LayerDrawing::Item odd;
    odd.json = R"({"kind":"from a newer Winnow"})";
    items.insert(items.begin(), odd);
    c.drawing = LayerDrawing::ToJson(items);
    QCOMPARE(itemsOf(c).size(), size_t(4));
    Hand h(c);
    QVERIFY(h.click({1200, 1100}));
    QCOMPARE(h.last(), 2);
}

void TstItemPicker::theHoverGoesWithTheItem()
{
    Hand h(three());
    h.picker.hoverAt(viewOf({1200, 1100}));
    QVERIFY(h.picker.isOver());
    /* It goes by where the pointer is, not by the item's number: on another layer with
       as many items that number is something else. */
    h.picker.setContent(three(10.0), {1});
    QVERIFY(h.picker.isOver());
    h.picker.setContent(LayerItems::without(three(), 1), {});
    QVERIFY(h.picker.isOver());                         // the big one, now
    h.picker.setContent(layerOf({boxAt({3000, 200}, {3600, 500}),
                                 lineAt({2800, 600}, {3600, 1400})}), {});
    QVERIFY(!h.picker.isOver());
    h.picker.hoverAt(viewOf({3300, 300}));
    QVERIFY(h.picker.isOver());
    h.picker.leave();
    QVERIFY(!h.picker.isOver());
    h.picker.setContent(three(), {});                   // and it does not come back
    QVERIFY(!h.picker.isOver());
}

void TstItemPicker::whereTheyAreAfterAnUndo()
{
    using V = QVector<int>;
    const PixelContent all = three();
    const LayerDrawing::Items was = itemsOf(all);
    const LayerDrawing::Items less = itemsOf(LayerItems::without(all, 1));
    /* One went, and came back. */
    QCOMPARE(LayerItems::whereNow(was, less, V({2, 0})), V({1, 0}));
    QCOMPARE(LayerItems::whereNow(was, less, V({1})), V());
    QCOMPARE(LayerItems::whereNow(less, was, V({1, 0})), V({2, 0}));
    /* Changed, but the same ones. */
    QCOMPARE(LayerItems::whereNow(was, itemsOf(three(20.0)), V({2, 1})), V({2, 1}));
    /* Two went that were not side by side. */
    const LayerDrawing::Items one = itemsOf(
        LayerItems::without(LayerItems::without(all, 2), 0));
    QCOMPARE(LayerItems::whereNow(was, one, V({0, 1, 2})), V({0}));
    QCOMPARE(LayerItems::whereNow(one, was, V({0})), V({1}));
}

void TstItemPicker::aTextIsSizedByItsCorners_data()
{
    onTheBorderAndInside_data();
}

void TstItemPicker::aTextIsSizedByItsCorners()
{
    QFETCH(double, rotation);
    PixelContent layer = turnedTo(freshPaint(kFrame), rotation, kFrame);
    layer = *LayerItems::put(layer, 0, wordsAt("Marsh", {600, 700}), kFrame);
    layer = *LayerItems::put(layer, 1, wordsAt("Great Blue\nHeron", {1500, 1500}, 20.0),
                             kFrame);
    Joined t(layer, {0, 1});
    const auto had = itemsOf(t.layer);
    for (int corner = TopLeft; corner <= BottomLeft; ++corner) {
        const auto q = t.box(1);
        const double size = t.size(1), wide = LayerDrawing::Read(t.one(1).drawing)->width;
        const QPointF still = q[size_t(corner ^ 2)], from = q[size_t(corner)];
        /* Out by a quarter of the diagonal. */
        QVERIFY(t.pull(from, from + (from - still) * 0.25));
        QCOMPARE(t.steps, corner + 1);
        const auto now = t.box(1);
        QVERIFY(QLineF(now[size_t(corner ^ 2)], still).length() < 0.1);
        /* The pointer goes along the border's diagonal and the corner along the letters',
           which the outline and the room round them make a little different. */
        const QPointF off = now[size_t(corner)] - (from + (from - still) * 0.25);
        const QPointF way = (from - still) / QLineF(from, still).length();
        QVERIFY2(std::abs(QPointF::dotProduct(off, way)) < 0.5 &&
                 std::hypot(off.x(), off.y()) < 4.0,
                 qPrintable(QString("%1, %2").arg(off.x()).arg(off.y())));
        QVERIFY(t.size(1) > size * 1.2 && t.size(1) < size * 1.35);
        QVERIFY(std::abs(LayerDrawing::Read(t.one(1).drawing)->width - wide) < 1e-6);
        /* Opt = about the middle: both corners move. */
        const QPointF middle = (now[0] + now[2]) / 2.0;
        QVERIFY(t.pull(now[size_t(corner)], (now[size_t(corner)] + middle * 0.25) / 1.25,
                       Qt::AltModifier));
        const auto less = t.box(1);
        QVERIFY(QLineF((less[0] + less[2]) / 2.0, middle).length() < 0.1);
        QVERIFY(t.size(1) < size * 1.1);
        t.layer = layer;
        t.picker.setContent(t.layer, t.selected);
        t.steps = corner + 1;
    }
    /* Pulled through the far corner it is small, and not inside out. */
    const auto q = t.box(1);
    QVERIFY(t.pull(q[2], q[0] - (q[2] - q[0])));
    QVERIFY(std::abs(t.size(1) - 4.0) < 0.1);
    QCOMPARE(itemsOf(t.layer)[0].json, had[0].json);
}

void TstItemPicker::aTextIsTurnedByTheRoundOne()
{
    Joined t(layerOf({wordsAt("Marsh", {600, 700}), wordsAt("Heron", {1500, 1500})}), {1});
    const auto q = t.box(1);
    const QPointF middle = (q[0] + q[2]) / 2.0, knob = ToolBox::turnHandle(q);
    const double size = t.size(1);
    auto round = [&](double degrees) {
        return middle + QTransform().rotate(degrees).map(knob - middle);
    };
    QVERIFY(t.pull(knob, round(40.0)));
    QVERIFY(std::abs(t.one(1).rotation - 40.0) < 0.1);
    QVERIFY(QLineF(centerOf(t.one(1), kFrame), (middle - QPointF(50, 20)) / kZoom).length()
            < 0.5);
    QVERIFY(std::abs(t.size(1) - size) < 0.01);
    /* Shift = steps of 15 degrees, from upright and not from where it was. */
    QVERIFY(t.pull(ToolBox::turnHandle(t.box(1)), round(62.0), Qt::ShiftModifier));
    QVERIFY(std::abs(t.one(1).rotation - 60.0) < 0.01);
    QCOMPARE(t.steps, 2);
}

void TstItemPicker::aShapeIsSizedByItsHandles_data()
{
    onTheBorderAndInside_data();
}

void TstItemPicker::aShapeIsSizedByItsHandles()
{
    /* A turned rectangle, of two on the layer. */
    QFETCH(double, rotation);
    const PixelContent layer = layerOf({boxAt({300, 300}, {700, 600}),
                                        boxAt({1500, 1200}, {2500, 1800}, 25.0)}, rotation);
    const QString other = itemsOf(layer)[0].json;
    /* Its own corners and sides, without the outline, on the photo. */
    auto points = [](const PixelContent &c) {
        const LayerDrawing::Drawing d = *LayerDrawing::Read(c.drawing);
        SelectionMask::Box b;
        b.c = d.box.center();
        b.hw = d.box.width() / 2.0;
        b.hh = d.box.height() / 2.0;
        std::array<QPointF, 8> at;
        for (int h = 0; h < 8; ++h)
            at[size_t(h)] = ShapeEdit::toPhoto(c, kFrame).map(SelectionMask::handlePoint(b, h));
        return at;
    };
    const QTransform own = QTransform().rotate(25.0);       // its own axes on the photo
    for (int h = SelectionMask::TopLeft; h <= SelectionMask::Left; ++h) {
        Joined t(layer, {1});
        const auto q = t.box(1);
        const bool corner = h <= SelectionMask::BottomLeft;
        const int side = h - SelectionMask::Top;
        const int farSide = corner ? h ^ 2 : SelectionMask::Top + (side ^ 2);
        const QPointF from = corner ? q[size_t(h)]
                                    : (q[size_t(side)] + q[size_t((side + 1) % 4)]) / 2.0;
        const auto had = points(t.one(1));
        const double wide = LayerDrawing::Read(t.one(1).drawing)->width;
        /* Outward, by 60 and 40 photo pixels along its own sides. */
        const QPointF s = SelectionMask::handleSign(h);
        const QPointF by = own.map(QPointF(s.x() * 60.0, s.y() * 40.0));
        QVERIFY2(t.pull(from, from + by * kZoom), qPrintable(QString::number(h)));
        QCOMPARE(t.steps, 1);
        const auto now = points(t.one(1));
        QVERIFY(QLineF(now[size_t(h)], had[size_t(h)] + by).length() < 0.5);
        QVERIFY(QLineF(now[size_t(farSide)], had[size_t(farSide)]).length() < 0.5);
        QVERIFY(std::abs(LayerDrawing::Read(t.one(1).drawing)->width - wide) < 1e-6);
        QCOMPARE(itemsOf(t.layer)[0].json, other);
        /* The border goes along, so the next drag begins where this one ended. */
        QVERIFY(t.picker.grab(from + by * kZoom));
        t.picker.drop(false);
    }
    /* Shift keeps the proportions, 10 to 6; Opt the middle. */
    Joined t(layer, {1});
    const QPointF from = t.box(1)[2], middle = centerOf(t.one(1), kFrame);
    QVERIFY(t.pull(from, from + own.map(QPointF(50, 5)),
                   Qt::ShiftModifier | Qt::AltModifier));
    const QSizeF size = LayerDrawing::Read(t.one(1).drawing)->box.size();
    QVERIFY(size.width() * ShapeEdit::unitOf(t.one(1), kFrame) > 1100.0);
    QVERIFY(std::abs(size.width() / size.height() - 10.0 / 6.0) < 1e-3);
    QVERIFY(QLineF(centerOf(t.one(1), kFrame), middle).length() < 0.5);
}

void TstItemPicker::aShapeIsTurnedByTheRoundOne()
{
    Joined t(layerOf({boxAt({300, 300}, {700, 600}), boxAt({1500, 1200}, {2500, 1800})}),
             {0, 1});
    const QString other = itemsOf(t.layer)[0].json;
    const auto q = t.box(1);
    const QPointF middle = (q[0] + q[2]) / 2.0, knob = ToolBox::turnHandle(q);
    QVERIFY(t.pull(knob, middle + QTransform().rotate(40.0).map(knob - middle)));
    QVERIFY(std::abs(t.one(1).rotation - 40.0) < 0.1);
    QVERIFY(QLineF(centerOf(t.one(1), kFrame), QPointF(2000, 1500)).length() < 0.5);
    /* Of several that are selected only the one whose handle it is. */
    QCOMPARE(itemsOf(t.layer)[0].json, other);
    QCOMPARE(t.steps, 1);
}

void TstItemPicker::aLineIsHeldByItsEndsAndMiddle()
{
    const QPointF a(1000, 1000), b(2200, 1300);
    Joined t(layerOf({boxAt({300, 300}, {700, 600}), lineAt(a, b)}), {1});
    auto line = [&t] { return *LayerDrawing::Read(t.one(1).drawing); };
    auto isNear = [](QPointF p, QPointF to) { return QLineF(p, to).length() < 0.5; };
    /* Its ends, on the line itself and not on the border round it. */
    const QPointF to(2400, 1700);
    QVERIFY(t.pull(viewOf(b), viewOf(to)));
    QVERIFY(isNear(ShapeEdit::endsOf(t.one(1), line(), kFrame).first, a));
    QVERIFY(isNear(ShapeEdit::endsOf(t.one(1), line(), kFrame).second, to));
    const QPointF from(900, 1200);
    QVERIFY(t.pull(viewOf(a), viewOf(from)));
    QVERIFY(isNear(ShapeEdit::endsOf(t.one(1), line(), kFrame).first, from));
    QVERIFY(isNear(ShapeEdit::endsOf(t.one(1), line(), kFrame).second, to));
    /* Its middle bends it, and the ends stay. */
    const QPointF middle = (from + to) / 2.0, up = middle + QPointF(60, -300);
    QVERIFY(line().bend.isNull());
    QVERIFY(t.pull(viewOf(middle), viewOf(up)));
    QVERIFY(!line().bend.isNull());
    QVERIFY(isNear(ShapeEdit::middleOf(t.one(1), line(), kFrame), up));
    QVERIFY(isNear(ShapeEdit::endsOf(t.one(1), line(), kFrame).first, from));
    QVERIFY(isNear(ShapeEdit::endsOf(t.one(1), line(), kFrame).second, to));
    QCOMPARE(t.steps, 3);
}

void TstItemPicker::onlySelectedOnesHaveHandles()
{
    Joined t(layerOf({wordsAt("Marsh", {600, 700}), wordsAt("Heron", {1500, 1500})}), {1});
    QVERIFY(!t.picker.grab(t.box(0)[2]));
    /* A press that does not move is a click on the text, and changes nothing. */
    const QString had = t.layer.drawing;
    QVERIFY(t.picker.grab(t.box(1)[2]) && t.picker.isDragging());
    t.picker.dragTo(t.box(1)[2] + QPointF(2, 0), Qt::NoModifier);
    t.picker.drop(true);
    QVERIFY(!t.picker.isDragging());
    QCOMPARE(t.clicked.count(), 1);
    QCOMPARE(t.clicked.last().at(0).toInt(), 1);
    QCOMPARE(t.layer.drawing, had);
    QCOMPARE(t.steps, 0);
    /* A stroke has them when it is selected. */
    PixelContent c = paintIn({{1000, 750, 1000, 750}});
    ItemPicker paint(makeCanvas());
    paint.setContent(c, {0});
    QVERIFY(paint.grab(viewOf({1000, 750})));
    paint.drop(false);
    QVERIFY(paint.grab(viewOf({2000, 1500})));
    paint.drop(false);
    paint.setContent(c, {});
    QVERIFY(!paint.grab(viewOf({1000, 750})) && !paint.grab(viewOf({2000, 1500})));
    /* A shape that is not selected has none, and a click on a handle is one on the
       shape. */
    Joined shape(layerOf({boxAt({300, 300}, {700, 600}), boxAt({1000, 1000}, {2000, 1500})}),
                 {1});
    QVERIFY(!shape.picker.grab(shape.box(0)[2]));
    QVERIFY(shape.picker.grab(shape.box(1)[2]));
    shape.picker.drop(false);
    QCOMPARE(shape.clicked.count(), 1);
    QCOMPARE(shape.clicked.last().at(0).toInt(), 1);
    QCOMPARE(shape.steps, 0);
}

void TstItemPicker::aDragInsideMovesIt_data()
{
    onTheBorderAndInside_data();
}

void TstItemPicker::aDragInsideMovesIt()
{
    /* The small frame in the big one, and a text, whatever way the layer is turned. */
    QFETCH(double, rotation);
    Joined t(three(rotation), {1});
    const auto had = itemsOf(t.layer);
    const QPointF in(1200, 1100), middle = centerOf(t.one(1), kFrame);
    const QSizeF size = LayerDrawing::Read(t.one(1).drawing)->box.size();
    t.picker.hoverAt(viewOf(in));
    QCOMPARE(t.picker.cursor().shape(), Qt::SizeAllCursor);
    QVERIFY(t.pull(viewOf(in), viewOf(in + QPointF(300, -140))));
    QVERIFY(QLineF(centerOf(t.one(1), kFrame), middle + QPointF(300, -140)).length() < 0.5);
    QVERIFY(std::abs(LayerDrawing::Read(t.one(1).drawing)->box.width() - size.width()) < 1e-6);
    QCOMPARE(itemsOf(t.layer)[0].json, had[0].json);
    QCOMPARE(itemsOf(t.layer)[2].json, had[2].json);
    QCOMPARE(t.steps, 1);
    /* Shift = only across, or only up and down. */
    const QPointF now = centerOf(t.one(1), kFrame);
    QVERIFY(t.pull(viewOf(now), viewOf(now + QPointF(-60, 200)), Qt::ShiftModifier));
    QVERIFY(QLineF(centerOf(t.one(1), kFrame), now + QPointF(0, 200)).length() < 0.5);
    /* A press that does not move is a click, and changes nothing. */
    const QString still = t.layer.drawing;
    const QPointF at = viewOf(centerOf(t.one(1), kFrame));
    QVERIFY(t.picker.grab(at));
    t.picker.dragTo(at + QPointF(2, 1), Qt::NoModifier);
    t.picker.drop(true);
    QCOMPARE(t.clicked.count(), 1);
    QCOMPARE(t.clicked.last().at(0).toInt(), 1);
    QCOMPARE(t.clicked.last().at(1).toBool(), true);
    QCOMPARE(t.layer.drawing, still);
    QCOMPARE(t.steps, 2);
    /* A text is moved the same way. */
    Joined text(layerOf({wordsAt("Heron", {1500, 1500}, 20.0)}, rotation), {0});
    const QPointF from = centerOf(text.one(0), kFrame);
    const double letters = text.size(0);
    QVERIFY(text.pull(viewOf(from), viewOf(from + QPointF(200, 100))));
    QVERIFY(QLineF(centerOf(text.one(0), kFrame), from + QPointF(200, 100)).length() < 0.5);
    QVERIFY(std::abs(text.size(0) - letters) < 0.01);
}

void TstItemPicker::aDragMovesAllThatAreSelected()
{
    Joined t(three(), {2, 1});
    const auto had = itemsOf(t.layer);
    const QPointF one = centerOf(t.one(1), kFrame), two = centerOf(t.one(2), kFrame);
    const QPointF by(-120, 260);
    QVERIFY(t.pull(viewOf({1200, 1100}), viewOf(QPointF(1200, 1100) + by)));
    QVERIFY(QLineF(centerOf(t.one(1), kFrame), one + by).length() < 0.5);
    QVERIFY(QLineF(centerOf(t.one(2), kFrame), two + by).length() < 0.5);
    QCOMPARE(itemsOf(t.layer)[0].json, had[0].json);
    QCOMPARE(t.steps, 1);
}

void TstItemPicker::whatIsNotMoved()
{
    /* One that is not selected, also where it lies in one that is: a click is that one's,
       and so a drag pans. */
    Joined t(three(), {0});
    t.picker.hoverAt(viewOf({1200, 1100}));
    QCOMPARE(t.picker.cursor().shape(), Qt::PointingHandCursor);
    QVERIFY(!t.picker.grab(viewOf({1200, 1100})));
    QVERIFY(!t.picker.grab(viewOf({3200, 1000})));
    QVERIFY(!t.picker.grab(viewOf({200, 200})));
    t.picker.hoverAt(viewOf({2000, 1700}));
    QCOMPARE(t.picker.cursor().shape(), Qt::SizeAllCursor);
    QVERIFY(t.picker.grab(viewOf({2000, 1700})));
    t.picker.drop(false);
    /* Paint that is not selected. */
    PixelContent c = paintIn({{1000, 750, 1000, 750}});
    ItemPicker paint(makeCanvas());
    paint.setContent(c, {});
    paint.hoverAt(viewOf({1500, 1100}));
    QCOMPARE(paint.cursor().shape(), Qt::PointingHandCursor);
    QVERIFY(!paint.grab(viewOf({1500, 1100})));
}

void TstItemPicker::aHandleTakenFromIt()
{
    /* Another photo in the middle of a drag: the rest of it is nobody's. */
    Joined t(layerOf({wordsAt("Heron", {1500, 1500})}), {0});
    const QPointF from = t.box(0)[2];
    QVERIFY(t.picker.grab(from));
    t.picker.dragTo(from + QPointF(40, 40), Qt::NoModifier);
    const QString had = t.layer.drawing;
    t.picker.setContent(three(), {});
    QVERIFY(!t.picker.isDragging());
    t.picker.dragTo(from + QPointF(90, 90), Qt::NoModifier);
    t.picker.drop(false);
    QCOMPARE(t.layer.drawing, had);
    QCOMPARE(t.steps, 0);
}

void TstItemPicker::aSecondClickOpensAText()
{
    Joined t(layerOf({wordsAt("Marsh", {600, 700}), wordsAt("Heron", {1500, 1500})}), {1});
    QSignalSpy opened(&t.picker, &ItemPicker::opened);
    const QPointF first = (t.box(0)[0] + t.box(0)[2]) / 2.0;
    const QPointF second = (t.box(1)[0] + t.box(1)[2]) / 2.0;
    /* On one that is not selected a click is no such click. */
    QVERIFY(!t.picker.grab(first));
    /* The one that is: opened, and not selected again. */
    QVERIFY(t.picker.grab(second));
    QVERIFY(t.picker.drop(false));
    QCOMPARE(opened.count(), 1);
    QCOMPARE(opened.last().at(1).toInt(), 1);
    QVERIFY(opened.last().at(0).toString().isEmpty());
    QVERIFY(t.clicked.isEmpty());
    QVERIFY(!t.picker.isDragging());
    /* Not with Cmd / Ctrl, nor by the press that selected it. */
    QVERIFY(t.picker.grab(second));
    QVERIFY(!t.picker.drop(true));
    QVERIFY(t.picker.grab(second, true));
    QVERIFY(!t.picker.drop(false));
    QCOMPARE(t.clicked.count(), 2);
    /* Nor on a handle, or after a drag. */
    QVERIFY(t.picker.grab(t.box(1)[2]));
    QVERIFY(!t.picker.drop(false));
    QVERIFY(t.pull(second, second + QPointF(40, 30)));
    QCOMPARE(t.steps, 1);
    QCOMPARE(opened.count(), 1);

    /* Of several, on this layer or on others, a click leaves the one. */
    Joined both(layerOf({wordsAt("Marsh", {600, 700}), wordsAt("Heron", {1500, 1500})}),
                {0, 1});
    QVERIFY(both.picker.grab(first));
    QVERIFY(!both.picker.drop(false));
    QCOMPARE(both.clicked.count(), 1);
    LayerItems::Layer other{"low", layerOf({wordsAt("Egret", {2700, 800})})};
    other.selected = {0};
    both.picker.setContent(both.layer, {0}, {other});
    QVERIFY(both.picker.grab(first));
    QVERIFY(!both.picker.drop(false));

    /* A shape and a stroke have no words. */
    Hand shapes(three(), {0});
    QVERIFY(shapes.picker.grab(viewOf({2000, 1700})));
    QVERIFY(!shapes.picker.drop(false));
    Hand paint(paintIn({{1000, 750, 1000, 750}}), {0});
    QVERIFY(paint.picker.grab(viewOf({1500, 1100})));
    QVERIFY(!paint.picker.drop(false));
}

void TstItemPicker::aDoubleClickOpensAText()
{
    Joined t(layerOf({wordsAt("Marsh", {600, 700}), wordsAt("Heron", {1500, 1500})}), {1});
    QSignalSpy opened(&t.picker, &ItemPicker::opened);
    const QPointF first = (t.box(0)[0] + t.box(0)[2]) / 2.0;
    const QPointF second = (t.box(1)[0] + t.box(1)[2]) / 2.0;
    /* Selected or not. */
    QVERIFY(t.picker.open(first));
    QCOMPARE(opened.last().at(1).toInt(), 0);
    QVERIFY(t.picker.open(second));
    QCOMPARE(opened.last().at(1).toInt(), 1);
    QVERIFY(opened.last().at(0).toString().isEmpty());          // on the selected layer
    QVERIFY(!t.picker.isDragging() && !t.picker.isPressed());
    /* Not beside it, nor on a handle, which is taken hold of again. */
    QVERIFY(!t.picker.open(viewOf({3500, 2500})));
    for (const QPointF &corner : t.box(1)) QVERIFY(!t.picker.open(corner));
    QCOMPARE(opened.count(), 2);
    /* Shapes and paint have no words. */
    Hand shapes(three(), {1});
    QVERIFY(!shapes.picker.open(viewOf({1200, 1100})));
    PixelContent c = paintIn({{1000, 750, 1000, 750}});
    Hand paint(c, {0});
    QVERIFY(!paint.picker.open(viewOf({1500, 1100})));
}

void TstItemPicker::aSmallTextOpensToo()
{
    /* A few screen pixels high: the first click selects it, and its own handles are then
       within reach of all of it. */
    PixelContent one = wordsAt("ab", {1500, 1500});
    LayerDrawing::Drawing d = *LayerDrawing::Read(one.drawing);
    d.size = 40.0 / kFrame.width();
    d.outlined = false;
    one.drawing = LayerDrawing::ToJson(d);
    Joined t(layerOf({one}), {0});
    QSignalSpy opened(&t.picker, &ItemPicker::opened);
    const auto box = t.box(0);
    QVERIFY(QLineF(box[0], box[3]).length() < 2.0 * ItemHandles::kOut + 12.0);
    /* Just inside the letters' own corner, where the handle has the press. */
    const QPointF at = box[0] + QPointF(1, 1) * (ItemHandles::kOut + 0.5);
    QVERIFY(ItemHandles::at(ItemHandles::ofText(box), at) != ShapeEdit::None);
    QVERIFY(t.picker.open(at));
    QCOMPARE(opened.count(), 1);
    QVERIFY(!t.picker.open(box[0]));
}

void TstItemPicker::textsOfOtherLayers()
{
    /* A frame on the selected layer, with a text of another layer inside it, and one of a
       third layer beside it. */
    const PixelContent frame = layerOf({boxAt({500, 500}, {2500, 2000})});
    const PixelContent low = layerOf({wordsAt("Marsh", {3000, 2600}),
                                      wordsAt("Heron", {1000, 1200})});
    const PixelContent high = layerOf({wordsAt("Egret", {2700, 800})});
    const QVector<LayerItems::Layer> others{{"low", low}, {"high", high}};
    const QPointF heron = QPointF(1100, 1170), egret = QPointF(2800, 770);
    ItemPicker p(makeCanvas());
    QSignalSpy clicked(&p, &ItemPicker::clicked);
    QSignalSpy away(&p, &ItemPicker::clickedElsewhere);
    QSignalSpy opened(&p, &ItemPicker::opened);
    auto click = [&p](QPointF photo, bool toggle = false) {
        const bool on = p.press(viewOf(photo));
        if (on) p.release(viewOf(photo), toggle);
        return on;
    };
    p.setContent(frame, {0}, others);
    QVERIFY(click(heron));                              // the smaller of the two there
    QCOMPARE(away.count(), 1);
    QCOMPARE(away.last().at(0).toString(), QString("low"));
    QCOMPARE(away.last().at(1).toInt(), 1);
    QVERIFY(click(egret, true));
    QCOMPARE(away.last().at(0).toString(), QString("high"));
    QCOMPARE(away.last().at(1).toInt(), 0);
    QCOMPARE(away.last().at(2).toBool(), true);
    QVERIFY(clicked.isEmpty());
    QVERIFY(click({2000, 1700}));                       // the frame is still the layer's
    QCOMPARE(clicked.count(), 1);
    QCOMPARE(away.count(), 2);

    /* It is pointed at, but a drag in it is the view's. */
    p.hoverAt(viewOf(heron));
    QVERIFY(p.isOver());
    QCOMPARE(p.cursor().shape(), Qt::PointingHandCursor);
    QVERIFY(!p.grab(viewOf(heron)) && !p.isDragging());

    /* With Base selected there is nothing but those. */
    p.setContent(PixelContent(), {}, others);
    QVERIFY(p.isActive() && click(heron) && !click({2000, 1700}));
    QVERIFY(p.open(viewOf(heron)));
    QCOMPARE(opened.last().at(0).toString(), QString("low"));
    QCOMPARE(opened.last().at(1).toInt(), 1);

    /* As DevelopProperties answers a click: its layer is the selected one, in the middle
       of the signal. The next press takes hold of it, and a double-click opens it. */
    QObject::connect(&p, &ItemPicker::clickedElsewhere, &p, [&](const QString &, int i) {
        p.setContent(low, {i}, {{"high", high}});
    });
    QVERIFY(click(heron));
    QCOMPARE(p.itemAt(viewOf(heron)), 1);
    QCOMPARE(p.cursor().shape(), Qt::SizeAllCursor);
    QVERIFY(p.open(viewOf(heron)));
    QVERIFY(opened.last().at(0).toString().isEmpty());
    QVERIFY(p.grab(viewOf(heron)) && p.isDragging());
    p.drop(false);

    p.setContent(PixelContent(), {}, {});
    QVERIFY(!p.isActive() && !click(heron));
}

void TstItemPicker::shapesAndPaintOfOtherLayers()
{
    /* With a text layer selected, or Base: three shapes on one layer and paint on another,
       inside the biggest of them. */
    PixelContent paint = paintIn({{1800, 1200, 400, 300}});
    const QVector<LayerItems::Layer> others{{"shapes", three()}, {"paint", paint}};
    const PixelContent text = layerOf({wordsAt("Egret", {2700, 2600})});
    for (const PixelContent &selected : {text, PixelContent()}) {
        ItemPicker p(makeCanvas());
        QSignalSpy clicked(&p, &ItemPicker::clicked);
        QSignalSpy away(&p, &ItemPicker::clickedElsewhere);
        p.setContent(selected, {}, others);
        QVERIFY(p.isActive());
        auto goesTo = [&](QPointF photo, const QString &layer, int item) {
            p.hoverAt(viewOf(photo));
            if (!p.isOver() || p.cursor().shape() != Qt::PointingHandCursor) return false;
            if (p.grab(viewOf(photo)) || p.open(viewOf(photo))) return false;
            const int had = away.count();
            if (!p.press(viewOf(photo))) return false;
            p.release(viewOf(photo), false);
            return away.count() == had + 1 && away.last().at(0).toString() == layer &&
                   away.last().at(1).toInt() == item;
        };
        QVERIFY(goesTo({600, 1800}, "shapes", 0));      // inside it, where nothing is drawn
        QVERIFY(goesTo({500, 1200}, "shapes", 0));      // on its line
        QVERIFY(goesTo({1200, 1100}, "shapes", 1));     // the smaller one
        QVERIFY(goesTo({3200, 1000}, "shapes", 2));
        QVERIFY(goesTo({2000, 1350}, "paint", 0));
        QVERIFY(clicked.isEmpty());
        /* Beside them all is the view's. */
        p.hoverAt(viewOf({300, 2700}));
        QVERIFY(!p.isOver() && !p.press(viewOf({300, 2700})));

        /* Clicked, its layer is the selected one: they can be moved. */
        p.setContent(three(), {1}, {{"paint", paint}});
        QVERIFY(p.grab(viewOf({1200, 1100})));
        p.drop(false);
        p.setContent(paint, {0}, {{"shapes", three()}});
        QVERIFY(p.grab(viewOf({2000, 1350})));
        p.drop(false);
    }
    /* A paint layer with nothing painted on it has none, and is not in the way. */
    paint.strokes = R"({"strokes":[{"do":"erase","pts":[0.5,0.5],"size":4}]})";
    ItemPicker none(makeCanvas());
    none.setContent(PixelContent(), {}, {{"paint", paint}});
    QVERIFY(!none.isActive());
}

void TstItemPicker::selectedOnSeveralLayers()
{
    /* A text on the selected layer, with a shape and paint of two others selected too. */
    PixelContent paint = paintIn({{1800, 1200, 400, 300}});
    const PixelContent text = layerOf({wordsAt("Egret", {2700, 2600})});
    const QVector<LayerItems::Layer> others{{"shapes", three(), {1}}, {"paint", paint, {0}}};
    ItemPicker p(makeCanvas());
    QSignalSpy clicked(&p, &ItemPicker::clicked);
    QSignalSpy away(&p, &ItemPicker::clickedElsewhere);
    QSignalSpy moved(&p, &ItemPicker::moved);
    QSignalSpy placed(&p, &ItemPicker::placed);
    p.setContent(text, {0}, others);

    /* A drag in the shape or the paint moves what is selected. In the one that is not, it
       is the view's. */
    const QPointF in(1200, 1100);
    p.hoverAt(viewOf(in));
    QCOMPARE(p.cursor().shape(), Qt::SizeAllCursor);
    QVERIFY(p.grab(viewOf(in)));
    p.dragTo(viewOf(in + QPointF(200, 80)), Qt::NoModifier);
    QVERIFY(p.isDragging());
    p.drop(false);
    QCOMPARE(moved.count(), 2);
    QCOMPARE(moved.last().at(0).toPointF(), QPointF(200, 80));
    QVERIFY(moved.last().at(1).toBool());
    QVERIFY(placed.isEmpty() && clicked.isEmpty() && away.isEmpty());
    QVERIFY(!p.grab(viewOf({3200, 1000})) && p.grab(viewOf({2000, 1350})));
    p.cancel();
    p.dragTo(viewOf({2100, 1350}), Qt::NoModifier);
    p.drop(false);
    QCOMPARE(moved.count(), 4);
    QVERIFY(placed.isEmpty() && clicked.isEmpty() && away.isEmpty());

    /* A press that does not move is a click on it, by its layer, to take it out. */
    QVERIFY(p.grab(viewOf(in)));
    p.drop(true);
    QCOMPARE(away.count(), 1);
    QCOMPARE(away.last().at(0).toString(), QString("shapes"));
    QCOMPARE(away.last().at(1).toInt(), 1);
    QVERIFY(away.last().at(2).toBool() && clicked.isEmpty());

    /* Not selected any more in the middle of a drag: that is over. */
    QVERIFY(p.grab(viewOf(in)));
    p.setContent(text, {0}, {{"shapes", three()}, {"paint", paint}});
    QVERIFY(!p.isDragging() && !p.grab(viewOf(in)));
}

void TstItemPicker::theLayersThatShow()
{
    const PixelContent words = layerOf({wordsAt("Heron", {1000, 1200})});
    PixelContent paint = freshPaint(kFrame);
    paint.strokes = "[{}]";
    PixelContent pasted = paint;                        // painted on, and still a picture
    pasted.asset = "abc";
    PixelContent unread = words;
    unread.drawing = "{";
    EditStack s;
    auto add = [&s](const QString &name, const PixelContent &c, bool shown = true) {
        EditScope l;
        l.name = name;
        l.kind = int(LayerKind::Pixel);
        l.enabled = shown;
        l.pixels = c;
        s.scopes.append(l);
    };
    s.scopes.append(EditScope());                       // Base
    add("words", words);
    add("shapes", three());
    add("hidden", words, false);
    EditScope mask;
    mask.name = "a mask";
    s.scopes.append(mask);
    add("paint", paint);
    add("pasted", pasted);
    add("unread", unread);
    add("more", words);
    auto names = [&s](int but, bool usable) {
        QStringList r;
        for (const LayerItems::Layer &l : LayerItems::shownLayersOf(
                 s, but, [usable](const PixelContent &) { return usable; }))
            r << l.name;
        return r;
    };
    QCOMPARE(names(0, true), QStringList({"words", "shapes", "paint", "more"}));
    QCOMPARE(names(1, true), QStringList({"shapes", "paint", "more"}));     // the selected
    QCOMPARE(names(2, true), QStringList({"words", "paint", "more"}));      // ...is left out
    QCOMPARE(names(0, false), QStringList());
}

void TstItemPicker::theLayersForAnother()
{
    /* Where another text, shape or paint can go: the Annotations button's menu. */
    using LayerItems::Holds;
    EditStack s;
    auto add = [&s](const PixelContent &c, bool shown = true) {
        EditScope l;
        l.kind = int(LayerKind::Pixel);
        l.enabled = shown;
        l.pixels = c;
        s.scopes.append(l);
    };
    const PixelContent words = layerOf({wordsAt("Heron", {1000, 1200})});
    PixelContent paint = LayerTransform::freshPaint(kFrame);
    paint.strokes = "[{\"do\":\"paint\"}]";
    PixelContent pasted = paint;                        // painted on, and still pasted
    pasted.asset = "abc";
    PixelContent brushed = words;                       // and this one is still text
    brushed.strokes = paint.strokes;
    PixelContent unread = words;
    unread.drawing = "{";
    s.scopes.append(EditScope());                       // Base
    QCOMPARE(LayerItems::layersOf(s, Holds::Text), QVector<int>());
    add(words);                                         // 1
    add(three());
    add(paint);                                         // 3
    s.scopes.append(EditScope());                       // a mask
    add(pasted);                                        // 5
    add(brushed, /*shown=*/false);                      // the menu says it is hidden
    add(unread);                                        // 7
    add(three());
    QCOMPARE(LayerItems::layersOf(s, Holds::Text), QVector<int>({1, 6}));
    QCOMPARE(LayerItems::layersOf(s, Holds::Shapes), QVector<int>({2, 8}));
    QCOMPARE(LayerItems::layersOf(s, Holds::Paint), QVector<int>({3}));
    QCOMPARE(LayerItems::layersOf(s, Holds::Nothing), QVector<int>());
}

/* The box round what is drawn, by the pixels: of a photo at a quarter size. */
static QRectF seen(const PixelContent &layer, int i)
{
    const LayerDrawing::Item item = LayerDrawing::ReadItems(layer.drawing)->at(size_t(i));
    const int w = int(kFrame.width() * kZoom), h = int(kFrame.height() * kZoom);
    std::vector<quint16> px(size_t(w) * size_t(h) * 4, 0);
    LayerDrawing::Draw(px.data(), w, h, *item.drawing,
                       toPhoto(LayerItems::alone(layer, item, kFrame), kFrame) *
                           QTransform::fromScale(kZoom, kZoom));
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (px[(size_t(y) * size_t(w) + size_t(x)) * 4 + 3] > 0x7fff) {
                x0 = std::min(x0, x); x1 = std::max(x1, x);
                y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
    return QRectF(QPointF(x0, y0) / kZoom, QPointF(x1 + 1, y1 + 1) / kZoom);
}

static QRectF boundsOn(const PixelContent &layer, int i)
{
    const LayerDrawing::Item item = LayerDrawing::ReadItems(layer.drawing)->at(size_t(i));
    return LayerDrawing::BoundsOn(*item.drawing,
                                  toPhoto(LayerItems::alone(layer, item, kFrame), kFrame));
}

/* A turned ellipse, a slanted bow, a turned rectangle, one with round corners, and an
   upright rectangle. */
static PixelContent slanted(double rotation = 0.0)
{
    auto as = [](PixelContent c, auto change) {
        LayerDrawing::Drawing d = *LayerDrawing::Read(c.drawing);
        change(d);
        c.drawing = LayerDrawing::ToJson(d);
        return c;
    };
    using LayerDrawing::Drawing;
    using LayerDrawing::Kind;
    return layerOf({as(boxAt({700, 900}, {1500, 1100}, 45),
                       [](Drawing &d) { d.kind = Kind::Ellipse; }),
                    as(lineAt({1800, 700}, {2500, 1500}), [](Drawing &d) {
                        d.heads = 1;
                        d.bend = {0.1, 0.3};
                    }),
                    boxAt({1200, 1700}, {1700, 1900}, 30),
                    as(boxAt({2300, 1800}, {2800, 2100}, 20),
                       [](Drawing &d) { d.corner = 60; }),
                    boxAt({2900, 1000}, {3200, 1300})}, rotation);
}

void TstItemPicker::whatIsSeenOfIt()
{
    /* Within the pixels of the quarter size, which are 4 of the photo's. */
    auto isNear = [](const QRectF &a, const QRectF &b) {
        return std::abs(a.left() - b.left()) < 6 && std::abs(a.right() - b.right()) < 6 &&
               std::abs(a.top() - b.top()) < 6 && std::abs(a.bottom() - b.bottom()) < 6;
    };
    const PixelContent texts = layerOf({wordsAt("Heron\nat dawn", {900, 900}, 35),
                                        wordsAt("Egret", {2000, 1500})});
    for (double turned : {0.0, 25.0}) {
        const PixelContent shapes = slanted(turned);
        for (int i = 0; i < 5; ++i)
            QVERIFY2(isNear(boundsOn(shapes, i), seen(shapes, i)),
                     qPrintable(QString("shape %1 at %2").arg(i).arg(turned)));
    }
    for (int i = 0; i < 2; ++i) QVERIFY(isNear(boundsOn(texts, i), seen(texts, i)));
    /* The corners of a turned ellipse's box are well outside it. */
    const QRectF loose = bounds(LayerItems::alone(slanted(),
        LayerDrawing::ReadItems(slanted().drawing)->at(0), kFrame), kFrame);
    QVERIFY(loose.left() < boundsOn(slanted(), 0).left() - 50);
    /* Upright they are the same thing. */
    const PixelContent up = layerOf({boxAt({2900, 1000}, {3200, 1300})});
    QVERIFY(isNear(boundsOn(up, 0), bounds(up, kFrame)));
}

void TstItemPicker::linedUp_data()
{
    QTest::addColumn<PixelContent>("layer");
    QTest::addColumn<QVector<int>>("of");
    QTest::newRow("shapes") << slanted() << QVector<int>{0, 1, 2, 3, 4};
    QTest::newRow("some of them") << slanted() << QVector<int>{4, 0, 2};
    QTest::newRow("on a turned layer") << slanted(25) << QVector<int>{0, 1, 4};
    QTest::newRow("texts") << layerOf({wordsAt("Heron\nat dawn", {900, 900}, 35),
                                       wordsAt("Egret", {2000, 1500}),
                                       wordsAt("Marsh", {1500, 2200})})
                           << QVector<int>{0, 1};
}

void TstItemPicker::linedUp()
{
    using LayerItems::LineUp;
    QFETCH(PixelContent, layer);
    QFETCH(QVector<int>, of);
    const auto had = LayerDrawing::ReadItems(layer.drawing);
    QRectF all;
    for (int i : of) all |= boundsOn(layer, i);
    auto where = [](const QRectF &r, LineUp at) {
        return at == LineUp::Left ? r.left() : at == LineUp::Center ? r.center().x()
             : at == LineUp::Right ? r.right() : at == LineUp::Top ? r.top()
             : at == LineUp::Middle ? r.center().y() : r.bottom();
    };
    for (LineUp at : {LineUp::Left, LineUp::Center, LineUp::Right, LineUp::Top,
                      LineUp::Middle, LineUp::Bottom}) {
        const auto now = LayerItems::linedUp(layer, of, at, kFrame);
        QVERIFY(now && *now != layer);
        const auto items = LayerDrawing::ReadItems(now->drawing);
        QCOMPARE(items->size(), had->size());
        const bool sideways = at <= LineUp::Right;
        for (int i = 0; i < int(items->size()); ++i) {
            const QRectF is = boundsOn(*now, i), was = boundsOn(layer, i);
            if (!of.contains(i)) {
                QVERIFY(QLineF(is.topLeft(), was.topLeft()).length() < 0.1);
                continue;
            }
            QVERIFY(std::abs(where(is, at) - where(all, at)) < 0.1);
            QVERIFY(std::abs(where(seen(*now, i), at) - where(all, at)) < 6);
            /* Not the other way, nor made larger or turned. */
            QVERIFY(std::abs(sideways ? is.top() - was.top() : is.left() - was.left()) < 0.1);
            QVERIFY(std::abs(is.width() - was.width()) < 0.1);
            QVERIFY(std::abs(is.height() - was.height()) < 0.1);
        }
        /* Again: they are there, and nothing is changed. */
        const auto again = LayerItems::linedUp(*now, of, at, kFrame);
        QVERIFY(again && *again == *now);
    }
    /* One is lined up with itself already. */
    QVERIFY(*LayerItems::linedUp(layer, {of.first()}, LineUp::Left, kFrame) == layer);
}

void TstItemPicker::spacedEvenly_data()
{
    QTest::addColumn<PixelContent>("layer");
    QTest::addColumn<QVector<int>>("of");
    QTest::addColumn<bool>("down");
    QTest::addColumn<bool>("room");                     // for gaps
    const PixelContent row = layerOf({boxAt({3000, 500}, {3300, 900}, 20),
                                      boxAt({300, 700}, {900, 800}),
                                      boxAt({1000, 1500}, {1100, 2500}),
                                      boxAt({1300, 200}, {1800, 300}, 45)}, 15);
    const PixelContent texts = layerOf({wordsAt("Heron", {300, 300}, 20),
                                        wordsAt("Egret", {500, 2700}),
                                        wordsAt("Marsh", {1500, 900})});
    /* A large one over small ones that are close together. */
    const PixelContent heap = layerOf({boxAt({1000, 1000}, {1100, 1100}),
                                       boxAt({1120, 1120}, {1220, 1220}),
                                       boxAt({700, 700}, {1900, 1900}),
                                       boxAt({1500, 1500}, {1600, 1600})});
    QTest::newRow("across") << row << QVector<int>{0, 1, 2, 3} << false << true;
    QTest::newRow("not all") << row << QVector<int>{3, 0, 1} << false << true;
    QTest::newRow("texts, down") << texts << QVector<int>{0, 1, 2} << true << true;
    QTest::newRow("no room") << heap << QVector<int>{0, 1, 2, 3} << false << false;
    QTest::newRow("no room, down") << heap << QVector<int>{3, 2, 1, 0} << true << false;
}

void TstItemPicker::spacedEvenly()
{
    using LayerItems::LineUp;
    QFETCH(PixelContent, layer);
    QFETCH(QVector<int>, of);
    QFETCH(bool, down);
    QFETCH(bool, room);
    const LineUp at = down ? LineUp::SpaceDown : LineUp::SpaceAcross;
    auto from = [down](const QRectF &r) { return down ? r.top() : r.left(); };
    auto to = [down](const QRectF &r) { return down ? r.bottom() : r.right(); };
    auto middle = [down](const QRectF &r) { return down ? r.center().y() : r.center().x(); };
    auto inOrder = [&](const PixelContent &c) {
        QVector<int> r = of;
        std::sort(r.begin(), r.end(), [&](int a, int b) {
            return middle(boundsOn(c, a)) < middle(boundsOn(c, b));
        });
        return r;
    };
    const auto now = LayerItems::linedUp(layer, of, at, kFrame);
    QVERIFY(now && *now != layer);
    const QVector<int> order = inOrder(layer);
    QCOMPARE(inOrder(*now), order);
    auto apart = [&](int k) {
        const QRectF a = boundsOn(*now, order.at(k)), b = boundsOn(*now, order.at(k + 1));
        return room ? from(b) - to(a) : middle(b) - middle(a);
    };
    for (int k = 0; k + 1 < order.size(); ++k) {
        QVERIFY(apart(k) > 0);
        QVERIFY(std::abs(apart(k) - apart(0)) < 0.2);
    }
    const int n = int(LayerDrawing::ReadItems(layer.drawing)->size());
    for (int i = 0; i < n; ++i) {
        const QRectF is = boundsOn(*now, i), was = boundsOn(layer, i);
        QVERIFY(std::abs(down ? is.left() - was.left() : is.top() - was.top()) < 0.1);
        QVERIFY(std::abs(is.width() - was.width()) < 0.1);
        if (!of.contains(i) || i == order.first() || i == order.last())
            QVERIFY(std::abs(from(is) - from(was)) < 0.1);
    }
    /* Again: nothing is changed. And two have only one gap. */
    QVERIFY(*LayerItems::linedUp(*now, of, at, kFrame) == *now);
    QVERIFY(*LayerItems::linedUp(layer, of.first(2), at, kFrame) == layer);
}

void TstItemPicker::theNextOne()
{
    /* Tab: along a layer in the order drawn, then on to the next layer up, and round. */
    using LayerItems::Spot;
    const PixelContent paint = paintIn({{1000, 750, 1000, 750}, {200, 200, 400, 100}});
    PixelContent nothing = freshPaint(kFrame);          // erased, and never painted on
    nothing.strokes = R"({"strokes":[{"do":"erase","pts":[0.5,0.5],"size":4}]})";
    PixelContent pasted = freshPaint(kFrame);
    pasted.asset = "0123";
    EditStack s;
    auto add = [&s](const PixelContent &c, bool shown = true) {
        EditScope l;
        l.kind = int(LayerKind::Pixel);
        l.pixels = c;
        l.enabled = shown;
        s.scopes.append(l);
    };
    s.scopes.clear();
    s.scopes.append(EditScope());                       // Base
    add(three());                                       // 1
    add(three(), /*shown=*/false);
    add(paint);                                         // 3
    s.scopes.append(EditScope());                       // a mask
    add(pasted);
    add(nothing);
    add(layerOf({wordsAt("Marsh", {600, 700}), wordsAt("Heron", {1500, 1500})}));   // 7
    auto fine = [](const PixelContent &) { return true; };
    const auto all = LayerItems::spotsOf(s, false, fine);
    QCOMPARE(all, (QVector<Spot>{{1, 0}, {1, 1}, {1, 2}, {3, 0}, {3, 1}, {7, 0}, {7, 1}}));
    /* The Shape tool's: shapes only. And none on a layer that cannot be worked on. */
    QCOMPARE(LayerItems::spotsOf(s, true, fine), (QVector<Spot>{{1, 0}, {1, 1}, {1, 2}}));
    QCOMPARE(LayerItems::spotsOf(s, false, [](const PixelContent &c) { return c.isPaint(); }),
             (QVector<Spot>{{3, 0}, {3, 1}}));
    Spot at = all.first();
    for (int i = 1; i <= all.size(); ++i) {
        at = LayerItems::nextOf(all, at, false);
        QCOMPARE(at, all.at(i % all.size()));
        QCOMPARE(LayerItems::nextOf(all, at, true), all.at(i - 1));
    }
    /* The only one there is, and one that has gone. */
    QCOMPARE(LayerItems::nextOf({{3, 0}}, {3, 0}, false), (Spot{3, 0}));
    QCOMPARE(LayerItems::nextOf(all, {2, 1}, false), all.first());
    QCOMPARE(LayerItems::nextOf({}, {2, 1}, false), (Spot{2, 1}));
}

void TstItemPicker::aZoomedViewGoesToIt()
{
    const QRectF port(0, 0, 1000, 600);
    using ToolBox::scrollToShow;
    /* In view with its handles: nothing moves. */
    QCOMPARE(scrollToShow({400, 200, 100, 80}, port), QPointF());
    /* Beside it: to the middle. In view up and down, so only across. */
    QCOMPARE(scrollToShow({1400, 200, 100, 80}, port), QPointF(950, 0));
    QCOMPARE(scrollToShow({-300, -200, 100, 80}, port), QPointF(-750, -460));
    /* Partly in view, or so near the edge that a handle is not. */
    QCOMPARE(scrollToShow({950, 200, 100, 80}, port), QPointF(500, 0));
    QCOMPARE(scrollToShow({400, 10, 100, 80}, port), QPointF(0, -250));
    /* Larger than the view, and a level line, which has no height. */
    QCOMPARE(scrollToShow({-200, 200, 3000, 80}, port), QPointF(800, 0));
    QCOMPARE(scrollToShow({400, 900, 100, 0}, port), QPointF(0, 600));
    /* Scrolled by that much it is in view, and stays. */
    const QRectF away(1400, -700, 200, 100);
    const QRectF now = away.translated(-scrollToShow(away, port));
    QVERIFY(port.contains(now));
    QCOMPARE(scrollToShow(now, port), QPointF());
}

void TstItemPicker::itIsDrawn()
{
    /* Nothing until the pointer is on one; then only that one's border, and a selected
       one's in another color. */
    auto drawn = [](const ItemPicker &p) {
        QImage im(1100, 800, QImage::Format_ARGB32_Premultiplied);
        im.fill(Qt::transparent);
        QPainter painter(&im);
        const_cast<ItemPicker &>(p).paint(&painter);
        painter.end();
        return im;
    };
    auto any = [](const QImage &im, QPointF photo) {
        const QPoint at = viewOf(photo).toPoint();
        for (int y = -9; y <= 9; ++y)
            for (int x = -9; x <= 9; ++x)
                if (qAlpha(im.pixel(at + QPoint(x, y)))) return true;
        return false;
    };
    Hand h(three());
    QImage im = drawn(h.picker);
    QVERIFY(!any(im, {500, 1300}) && !any(im, {1000, 1100}));
    h.picker.hoverAt(viewOf({1200, 1100}));
    im = drawn(h.picker);
    QVERIFY(any(im, {1000, 1100}) && !any(im, {500, 1300}));
    h.picker.setContent(three(), {0});
    const QImage both = drawn(h.picker);
    QVERIFY(any(both, {1000, 1100}) && any(both, {500, 1300}));
    QVERIFY(both != im);
}

void TstItemPicker::pointedAtInTheMenu()
{
    /* The border is blue at an item's left edge while the menu is on it, with a tool in
       hand (no content to click) as without, and what is selected has none meanwhile. */
    G::appleBlue = QColor(21, 113, 211);                        // set as the app starts
    auto bluer = [](ItemPicker &picker, QPointF photo) {
        QImage image(1100, 800, QImage::Format_RGB32);
        image.fill(Qt::gray);
        QPainter p(&image);
        picker.paint(&p);
        picker.paintPointed(&p);
        p.end();
        const QPoint at = viewOf(photo).toPoint();
        for (int x = -12; x <= 0; ++x) {
            const QColor c = image.pixelColor(at + QPoint(x, 0));
            if (c.blue() > c.red() + 60) return true;
        }
        return false;
    };
    const QPointF outer(500, 1700), inner(1000, 1100);          // on their left edges
    Hand hand(three(), {0});
    QVERIFY(bluer(hand.picker, outer) && !bluer(hand.picker, inner));
    hand.picker.point(three(), {1});
    QVERIFY(!bluer(hand.picker, outer) && bluer(hand.picker, inner));
    hand.picker.point(three(), {0, 1, 2});
    QVERIFY(bluer(hand.picker, outer) && bluer(hand.picker, inner));
    hand.picker.point({}, {});
    QVERIFY(bluer(hand.picker, outer) && !bluer(hand.picker, inner));

    hand.picker.setContent({}, {});
    QVERIFY(!hand.picker.isActive());
    hand.picker.point(three(), {1});
    QVERIFY(!bluer(hand.picker, outer) && bluer(hand.picker, inner));
    QCOMPARE(hand.picker.itemAt(viewOf(inner)), -1);            // to see, not to click

    const PixelContent paint = paintIn({{600, 600, 800, 80}, {600, 1600, 800, 80}});
    hand.picker.point(paint, {1});
    QVERIFY(!bluer(hand.picker, {600, 640}) && bluer(hand.picker, {600, 1640}));
}

QTEST_MAIN(TstItemPicker)
#include "tst_itempicker.moc"
