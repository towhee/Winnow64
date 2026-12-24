/*
    SELECTING ON THE PHOTO WITH NO TOOL IN HAND (Develop/Layers/itempicker.h, "Text and
    Shapes" under "Layers in Develop" in notes/Documentation.md), driven as ImageView
    drives it, with no window.

    What has to hold: a click on an item's border or inside it is that item's, however its
    layer and it are turned; where borders overlap the smallest one is reached; beside
    them all, and beside the picture, the press is left to the view, which zooms; and
    after an Undo what is selected is still the same shapes.
*/

#include <QtTest>
#include <QSignalSpy>

#include "Develop/Layers/itempicker.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/shapeedit.h"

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

LayerDrawing::Items itemsOf(const PixelContent &c)
{
    return *LayerDrawing::ReadItems(c.drawing);
}

} // namespace

class TstItemPicker : public QObject
{
    Q_OBJECT
private slots:
    void onTheBorderAndInside_data();
    void onTheBorderAndInside();
    void theSmallestIsReached();
    void besideThemIsTheViews();
    void aTurnedOneIsWhereItIsSeen();
    void aLevelLineCanBeHit();
    void toggleIsPassedOn();
    void aPressThatLeavesItIsNoClick();
    void paintIsOneItem();
    void nothingBesideThePicture();
    void anUnreadableOneKeepsItsPlace();
    void theHoverGoesWithTheItem();
    void whereTheyAreAfterAnUndo();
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

void TstItemPicker::paintIsOneItem()
{
    PixelContent c = freshPaint(kFrame);
    Hand empty(c);
    QVERIFY(!empty.picker.isActive());                  // nothing painted yet
    c.strokes = "[{}]";
    c.paintBox = QRectF(0.25, 0.25, 0.25, 0.25);        // (1000, 750) to (2000, 1500)
    QVERIFY(c.isPaint());
    Hand h(c);
    QVERIFY(h.click({1500, 1100}));
    QCOMPARE(h.last(), 0);
    QVERIFY(!h.click({2500, 1100}));
    /* A pasted picture has none to select. */
    c.asset = "0123";
    Hand pasted(c);
    QVERIFY(!pasted.picker.isActive());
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

QTEST_MAIN(TstItemPicker)
#include "tst_itempicker.moc"
