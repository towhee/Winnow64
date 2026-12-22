#include <QtTest>
#include "Develop/skypaint.h"

/*
    Pins PAINT MISSED SKY: the engine (Develop/skyfill.h) and the strokes, store and
    builder around it (Develop/skypaint.h).

    The scene is drawn: blue sky over dark trees, one tree laced with gaps 1-4 px wide,
    softened so that most gap pixels are part sky and part tree -- what the automatic gap
    finder leaves and this brush is for. Beside it stand the things a stroke will also
    pass over and must refuse: solid tree, snow in shade, a pale trunk, and a bluish stone
    whose color IS a mix of sky and tree, but with no sky anywhere near it. The drawing
    keeps each pixel's true share of sky, so the result is scored against that.
*/

namespace {

constexpr int W = 1200, H = 900;
const cv::Rect kLace(380, 340, 260, 240), kSolid(100, 420, 200, 200),
               kSnow(760, 420, 160, 120), kTrunk(500, 340, 26, 240),
               kPebble(690, 450, 14, 14);

struct Scene {
    cv::Mat rgb;                                        // CV_8UC3
    cv::Mat truth = cv::Mat::zeros(H, W, CV_32F);       // share of sky, 0..1
    std::shared_ptr<SkyMask::SkyRef> mask = std::make_shared<SkyMask::SkyRef>();

    Scene()
    {
        cv::RNG rng(7);
        const int horizon = 300;
        truth.rowRange(0, horizon) = 1.0f;
        for (int i = 0; i < 420; ++i) {                 // the gaps
            const cv::Point c(kLace.x + rng.uniform(4, kLace.width - 4),
                              kLace.y + rng.uniform(4, kLace.height - 4));
            cv::ellipse(truth, c, cv::Size(rng.uniform(1, 3), rng.uniform(1, 5)),
                        rng.uniform(0, 180), 0, 360, 1.0, -1);
        }
        cv::Mat soft;
        cv::GaussianBlur(truth, soft, cv::Size(0, 0), 0.8);
        soft(kLace).copyTo(truth(kLace));
        truth(kTrunk) = 0.0f;

        cv::Mat ground(H, W, CV_32FC3, cv::Scalar(0.09, 0.13, 0.08));
        ground(kSnow) = cv::Scalar(0.58, 0.60, 0.63);
        ground(kTrunk) = cv::Scalar(0.46, 0.42, 0.37);
        ground(kPebble) = cv::Scalar(0.28, 0.40, 0.52);     // exactly half sky, half tree
        cv::Mat grain(H, W, CV_32FC3);
        rng.fill(grain, cv::RNG::NORMAL, 0.0, 0.025);
        ground += grain;
        cv::Mat all(H, W, CV_32FC3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float t = truth.at<float>(y, x), k = float(y) / H;
                const cv::Vec3f s(0.36f + 0.25f * k, 0.56f + 0.2f * k, 0.86f + 0.05f * k);
                all.at<cv::Vec3f>(y, x) = t * s + (1.0f - t) * ground.at<cv::Vec3f>(y, x);
            }
        rng.fill(grain, cv::RNG::NORMAL, 0.0, 0.004);
        all += grain;
        all.convertTo(rgb, CV_8UC3, 255.0);

        mask->w = W; mask->h = H;                       // the open sky only
        mask->cov.assign(size_t(W) * H, 0);
        std::fill(mask->cov.begin(), mask->cov.begin() + size_t(W) * horizon, 255);
    }

    cv::Mat sky() const { return cv::Mat(H, W, CV_8U, mask->cov.data()); }

    SkyPaint::Session session() const
    {
        SkyPaint::Session s;
        s.base = mask;
        s.guide = SkyFill::prepare(rgb, sky());
        return s;
    }
};

const Scene &scene() { static const Scene s; return s; }

/* A sweep across the middle of r, wide enough to cover it. */
QJsonObject sweep(const cv::Rect &r, bool erase = false)
{
    const double y = (r.y + r.height / 2.0) / H;
    return {{"size", 200.0 * (r.height / 2.0) / W}, {"flow", 100}, {"feather", 0},
            {"erase", erase},
            {"pts", QJsonArray{double(r.x) / W, y, double(r.x + r.width) / W, y}}};
}

cv::Mat matOf(const SkyPaint::Ref &r)
{
    return cv::Mat(r->h, r->w, CV_8U, const_cast<uint8_t *>(r->cov.data()));
}

double meanCover(const cv::Mat &cov, const cv::Mat &where)
{
    return cv::mean(cov, where)[0] / 255.0;
}

}   // namespace

class TstSkyFill : public QObject
{
    Q_OBJECT
private slots:
    void lacyGapsJoinTheMask();
    void groundUnderTheStrokeStaysOut();
    void aStrokeWithNoSkyAddsNothing();
    void nothingOutsideTheStroke();
    void tooLittleSkyChangesNothing();
    void eraseTakesBackOnlyPaintedSky();
    void orderAndHistoryDoNotMatter();
    void unpaintedSubmaskIsStoredAsBefore();
    void componentUsesItsOwnMap();
};

void TstSkyFill::lacyGapsJoinTheMask()
{
    SkyPaint::Session s = scene().session();
    QVERIFY(s.guide.valid());
    SkyPaint::Report r;
    const cv::Mat out = matOf(SkyPaint::build(s, {sweep(kLace)}, &r));
    const cv::Rect in(kLace.x + 10, kLace.y + 10, kLace.width - 20, kLace.height - 20);
    const cv::Mat t = scene().truth(in), a = out(in);
    const double gaps = meanCover(a, t > 0.6f), mixed = meanCover(a, (t > 0.3f) & (t < 0.6f)),
                 tree = meanCover(a, t < 0.02f);
    qInfo() << "covered: gaps" << gaps << "mixed" << mixed << "tree" << tree;
    QVERIFY2(gaps > 0.85, qPrintable(QString::number(gaps)));
    QVERIFY2(mixed > 0.25 && mixed < 0.75, qPrintable(QString::number(mixed)));
    QVERIFY2(tree < 0.03, qPrintable(QString::number(tree)));
    QVERIFY(r.lastComputed && r.computed == 1);
    QVERIFY(r.lastGain > 1e-3);
}

void TstSkyFill::groundUnderTheStrokeStaysOut()
{
    SkyPaint::Session s = scene().session();
    const cv::Rect wide(kLace.x, kLace.y + 60, kSnow.x + kSnow.width - kLace.x, 160);
    const cv::Mat out = matOf(SkyPaint::build(s, {sweep(wide)}));
    const cv::Rect snow(kSnow.x + 6, kSnow.y + 6, kSnow.width - 40, kSnow.height - 40);
    const cv::Rect trunk(kTrunk.x + 5, wide.y + 10, kTrunk.width - 10, wide.height - 20);
    const double onSnow = cv::mean(out(snow))[0] / 255.0,
                 onTrunk = cv::mean(out(trunk))[0] / 255.0;
    const double onPebble = cv::mean(out(kPebble))[0] / 255.0;
    qInfo() << "covered: snow" << onSnow << "trunk" << onTrunk << "pebble" << onPebble;
    QVERIFY(onSnow < 0.03);
    QVERIFY(onTrunk < 0.03);
    QVERIFY(onPebble < 0.03);
}

void TstSkyFill::aStrokeWithNoSkyAddsNothing()
{
    /* What the "No missed sky found" message rests on. */
    SkyPaint::Session s = scene().session();
    SkyPaint::Report r;
    const SkyPaint::Ref out = SkyPaint::build(s, {sweep(kSolid)}, &r);
    QVERIFY(r.lastComputed);
    QVERIFY2(r.lastGain < 2e-6, qPrintable(QString::number(r.lastGain)));
    QVERIFY(out->cov == scene().mask->cov);
}

void TstSkyFill::nothingOutsideTheStroke()
{
    SkyPaint::Session s = scene().session();
    const cv::Rect half(kLace.x, kLace.y, kLace.width / 2, 100);
    const cv::Mat out = matOf(SkyPaint::build(s, {sweep(half)}));
    cv::Mat more;
    cv::subtract(out, scene().sky(), more);
    QVERIFY(cv::countNonZero(more) > 100);
    const int M = 56;       // the brush's own radius past its end points, plus the raster
    more(cv::Rect(half.x - M, half.y - 4, half.width + 2 * M, half.height + 8)) = 0;
    QCOMPARE(cv::countNonZero(more), 0);
}

void TstSkyFill::tooLittleSkyChangesNothing()
{
    SkyPaint::Session s;
    auto empty = std::make_shared<SkyMask::SkyRef>(*scene().mask);
    std::fill(empty->cov.begin(), empty->cov.end(), 0);
    s.base = empty;
    s.guide = SkyFill::prepare(scene().rgb, cv::Mat(H, W, CV_8U, empty->cov.data()));
    QVERIFY(!s.guide.valid());
    QCOMPARE(SkyPaint::build(s, {sweep(kLace)}), SkyPaint::Ref(empty));
}

void TstSkyFill::eraseTakesBackOnlyPaintedSky()
{
    SkyPaint::Session s = scene().session();
    const cv::Mat painted = matOf(SkyPaint::build(s, {sweep(kLace)})).clone();
    /* Over the painted gaps AND the open sky above them. */
    const cv::Rect across(kLace.x - 40, 200, kLace.width + 80, kLace.y + 120 - 200);
    const cv::Mat out = matOf(SkyPaint::build(s, {sweep(kLace), sweep(across, true)}));
    QCOMPARE(cv::countNonZero(out.rowRange(0, 300) != 255), 0);     // the mask's own sky
    const cv::Rect top(kLace.x + 10, kLace.y + 10, kLace.width - 20, 90);
    QVERIFY(cv::countNonZero(painted(top)) > 500);
    QCOMPARE(cv::countNonZero(out(top)), 0);
    const cv::Rect below(kLace.x, kLace.y + 130, kLace.width, 100);     // out of its reach
    QVERIFY(cv::countNonZero(painted(below)) > 500);
    QCOMPARE(cv::countNonZero(out(below) != painted(below)), 0);
    /* Painting again after the erase brings it back. */
    const cv::Mat again = matOf(SkyPaint::build(
        s, {sweep(kLace), sweep(across, true), sweep(kLace)}));
    QCOMPARE(cv::countNonZero(again != painted), 0);
}

void TstSkyFill::orderAndHistoryDoNotMatter()
{
    /* Strokes do not feed each other, and a result does not depend on what the session
       worked out before: a reopened photo must render as it did. */
    const cv::Rect left(kLace.x, kLace.y, 140, 140), right(kLace.x + 90, kLace.y + 70, 160, 150);
    SkyPaint::Session one = scene().session(), two = scene().session();
    SkyPaint::build(one, {sweep(left)});
    SkyPaint::Report r;
    const auto a = SkyPaint::build(one, {sweep(left), sweep(right)}, &r);
    QCOMPARE(r.computed, 1);                                 // the first was kept
    QCOMPARE(SkyPaint::pending(one, {sweep(right), sweep(left)}), 0);
    const auto b = SkyPaint::build(two, {sweep(right), sweep(left)}, &r);
    QCOMPARE(r.computed, 2);
    QVERIFY(a->cov == b->cov);
    /* The clustering draws random numbers: from its own seed, handing OpenCV's shared
       generator back as it was. */
    cv::theRNG().state = 12345;
    SkyPaint::Session three = scene().session();
    const auto c = SkyPaint::build(three, {sweep(left), sweep(right)});
    QCOMPARE(cv::theRNG().state, uint64(12345));
    QVERIFY(a->cov == c->cov);
}

void TstSkyFill::unpaintedSubmaskIsStoredAsBefore()
{
    const QJsonArray strokes{sweep(kLace)};
    const QString painted = SkyPaint::withStrokes(QString(), strokes);
    QVERIFY(SkyPaint::hasStrokes(painted));
    QCOMPARE(SkyPaint::strokesOf(painted), strokes);
    QCOMPARE(SkyPaint::withStrokes(painted, {}), QString());
    QCOMPARE(SkyPaint::withStrokes(R"({"x":1})", {}), QString(R"({"x":1})"));
    QVERIFY(!SkyPaint::hasStrokes(QString()));
}

void TstSkyFill::componentUsesItsOwnMap()
{
    const QString path = "/test/sky.jpg", json = SkyPaint::withStrokes({}, {sweep(kLace)});
    SkyMask::putRef(path, scene().mask);
    const SkyPaint::Ref base = SkyMask::getRef(path);
    bool ready = true;
    QCOMPARE(SkyPaint::componentRef(path, QString(), &ready), base);
    QVERIFY(ready);
    /* Not built yet: the plain mask stands in, and the render knows not to keep it. */
    QCOMPARE(SkyPaint::componentRef(path, json, &ready), base);
    QVERIFY(!ready);

    SkyPaint::Session s = scene().session();
    const SkyPaint::Ref mine = SkyPaint::build(s, SkyPaint::strokesOf(json));
    SkyPaint::put(SkyPaint::keyOf(path, SkyPaint::strokesOf(json)), base, mine);
    ready = true;
    QCOMPARE(SkyPaint::componentRef(path, json, &ready), mine);
    QCOMPARE(SkyPaint::componentRef(path, QString(), &ready), base);
    QVERIFY(ready);

    /* The Sky mask is found again: what was painted into the old one no longer counts. */
    const SkyPaint::Ref fresh = std::make_shared<SkyMask::SkyRef>(*scene().mask);
    SkyMask::putRef(path, fresh);
    QCOMPARE(SkyPaint::componentRef(path, json, &ready), fresh);
    QVERIFY(!ready);
    SkyMask::putRef(path, nullptr);
    ready = true;
    QVERIFY(!SkyPaint::componentRef(path, json, &ready));
    QVERIFY(!ready);
}

QTEST_GUILESS_MAIN(TstSkyFill)
#include "tst_skyfill.moc"
