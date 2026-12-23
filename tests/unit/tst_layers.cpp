/*
    PIXEL LAYERS (Develop/Layers, "Layers in Develop" in notes/Documentation.md).

    Four things have to hold, and each fails in a way that is easy to miss by eye:

      THE BOUNDARY  Under the first pixel layer the output step runs early. On its own
                    that must change nothing: a photo with an invisible layer has to
                    render as the photo, for every tone mapping and output space.
      PLACEMENT     A layer pasted at 1:1 must come out pixel for pixel, whichever way up
                    the photo is stored.
      THE ERASER    Baking the strokes must not move a pixel.
      THE FILE      These pixels exist nowhere else. A damaged file must be told apart
                    from a missing one, and never overwritten with less than it held.
*/

#include <QtTest>
#include <QColorSpace>
#include <QImage>
#include <QTemporaryDir>
#include <cmath>

#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/pixellayer.h"
#include "Develop/editstack.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimagecache.h"

using Space = OutputTransform::Space;
using View = OutputTransform::ViewTransform;

namespace {

/* A photo in the working space: ramps, saturated corners, and values over white. */
WorkingImage makePhoto(int w, int h, bool scene)
{
    WorkingImage img;
    img.width = w;
    img.height = h;
    img.space = ColorSpaceMath::kWorking;
    img.sceneReferred = scene;
    img.rgb.resize(size_t(w) * h * 3);
    const float top = scene ? 3.0f : 1.0f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float *p = img.rgb.data() + (size_t(y) * w + x) * 3;
            const float u = float(x) / (w - 1), v = float(y) / (h - 1);
            p[0] = top * u * u;
            p[1] = top * v * v;
            p[2] = top * (1.0f - u) * v;
        }
    return img;
}

/* A layer image: a gradient with a soft alpha edge, in sRGB. */
QImage makeLayer(int w, int h, bool opaque = false)
{
    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        uchar *p = img.scanLine(y);
        for (int x = 0; x < w; ++x, p += 4) {
            p[0] = uchar(255 * x / qMax(1, w - 1));
            p[1] = uchar(255 * y / qMax(1, h - 1));
            p[2] = uchar((x * 7 + y * 13) & 255);
            p[3] = opaque ? 255 : uchar(qMin(255, 24 * qMin(qMin(x, w - 1 - x),
                                                            qMin(y, h - 1 - y))));
        }
    }
    img.setColorSpace(QColorSpace(QColorSpace::SRgb));
    return img;
}

PixelContent contentFor(const QImage &img)
{
    PixelContent c;
    c.asset = "test";
    c.w = img.width();
    c.h = img.height();
    return c;
}

int worst8(const QImage &a, const QImage &b)
{
    if (a.size() != b.size()) return 999;
    const QImage x = a.convertToFormat(QImage::Format_RGB888);
    const QImage y = b.convertToFormat(QImage::Format_RGB888);
    int worst = 0;
    for (int r = 0; r < x.height(); ++r)
        for (int i = 0; i < x.width() * 3; ++i)
            worst = qMax(worst, std::abs(int(x.constScanLine(r)[i]) -
                                         int(y.constScanLine(r)[i])));
    return worst;
}

/* The worst difference of 65535 where either value is in [from, to). */
int worst16(const QImage &a, const QImage &b, int from = 0, int to = 65536)
{
    if (a.size() != b.size() || a.depth() != 64 || b.depth() != 64) return 99999;
    int worst = 0;
    for (int r = 0; r < a.height(); ++r) {
        const quint16 *p = reinterpret_cast<const quint16 *>(a.constScanLine(r));
        const quint16 *q = reinterpret_cast<const quint16 *>(b.constScanLine(r));
        for (int i = 0; i < a.width() * 4; ++i) {
            const int v = qMax(p[i], q[i]);
            if (v >= from && v < to) worst = qMax(worst, std::abs(int(p[i]) - int(q[i])));
        }
    }
    return worst;
}

std::shared_ptr<const PixelLayer::Raster> rasterOf(const PixelLayer::Source &src,
                                                   const PixelContent &c, int w, int h,
                                                   int degrees = 0)
{
    return std::make_shared<const PixelLayer::Raster>(
        PixelLayer::draw(src, c, nullptr, w, h, degrees));
}

QJsonObject stroke(double size, double feather, double flow, bool restore,
                   const QList<double> &pts)
{
    QJsonArray a;
    for (double v : pts) a.append(v);
    return QJsonObject{{"pts", a}, {"size", size}, {"feather", feather}, {"flow", flow},
                       {"erase", restore}, {"autoMask", false}};
}

} // namespace

class TstLayers : public QObject
{
    Q_OBJECT

private slots:
    void finishedPhotoRendersAsThePhoto_data();
    void finishedPhotoRendersAsThePhoto();
    void invisibleLayerChangesNothing();
    void opaqueLayerComesOutAsPasted_data();
    void opaqueLayerComesOutAsPasted();
    void resumedRenderMatchesACold();
    void prefixFromTheOtherSideIsRefused();
    void boundaryHookRunsOnceUnderTheFirstLayer();

    void placeAtOneToOneIsExact_data();
    void placeAtOneToOneIsExact();
    void sameLookAtHalfSize();
    void rotationTurnsClockwise();
    void windowMatchesTheWhole();
    void levelsKeepCoverage();

    void bakedEraserMatchesItsStrokes();
    void restoreBringsPixelsBack();
    void eraserMovesWithTheLayer();

    void stackRoundTrip();
    void stackRepairsLayers();
    void layerIsAnEditEvenWhenHidden();

    void assetsComeBackAsStored();
    void sameContentIsStoredOnce();
    void damagedAssetIsReportedNotDrawn();
    void truncatedFileKeepsTheWholeRecords();
    void newerFileIsReadNeverWritten();
    void pruneKeepsWhatIsAskedFor();
    void unwritableFolderIsRefused();
    void versionsShareTheirImagesFile();
};

/* ---- The boundary ---- */

void TstLayers::finishedPhotoRendersAsThePhoto_data()
{
    QTest::addColumn<int>("view");
    QTest::addColumn<int>("space");
    QTest::addColumn<bool>("scene");
    const QList<QPair<const char *, View>> views = {
        {"none", View::None}, {"filmic", View::Filmic}, {"agx", View::AgX},
        {"camera", View::CameraContrast}, {"profile", View::ProfileCurve},
        {"filmic hue", View::FilmicHue}, {"auto", View::Auto}};
    const QList<QPair<const char *, Space>> spaces = {
        {"sRGB", Space::sRGB}, {"P3", Space::DisplayP3}, {"Adobe", Space::AdobeRGB},
        {"2020", Space::Rec2020}};
    for (const auto &v : views)
        for (const auto &s : spaces)
            for (bool scene : {true, false})
                QTest::addRow("%s %s %s", v.first, s.first, scene ? "raw" : "jpeg")
                    << int(v.second) << int(s.second) << scene;
}

void TstLayers::finishedPhotoRendersAsThePhoto()
{
    QFETCH(int, view);
    QFETCH(int, space);
    QFETCH(bool, scene);
    const WorkingImage photo = makePhoto(97, 61, scene);
    WorkingImage done = photo;
    OutputTransform::Finish(done, Space(space), View(view));
    QVERIFY(done.finished);
    QVERIFY(!done.sceneReferred);

    OutputTransform out;
    QImage a, b;
    QVERIFY(out.ToImage(photo, a, Space(space), View(view)));
    QVERIFY(out.ToImage(done, b, Space(space), View(view)));
    QVERIFY2(worst8(a, b) <= 1, qPrintable(QString::number(worst8(a, b))));
    QVERIFY(out.ToImage16(photo, a, Space(space), View(view)));
    QVERIFY(out.ToImage16(done, b, Space(space), View(view)));
    /* Of 65535. Within 0.6 % of black Adobe RGB is given more: its curve is a plain power
       there, so the matrix there and back in float (2e-8 of light) reads as some 20. */
    QVERIFY2(worst16(a, b, 400) <= 2, qPrintable(QString::number(worst16(a, b, 400))));
    const int black = Space(space) == Space::AdobeRGB ? 40 : 2;
    QVERIFY2(worst16(a, b, 0, 400) <= black,
             qPrintable(QString::number(worst16(a, b, 0, 400))));
}

void TstLayers::invisibleLayerChangesNothing()
{
    const WorkingImage photo = makePhoto(120, 80, true);
    EditParams base;
    base.exposure = 0.4f;
    EditParams up;
    up.exposure = -0.5f;
    WorkingImageCache::StackScope mask;
    mask.params = up;
    mask.mask = std::make_shared<const std::vector<float>>(size_t(120 * 80), 0.5f);

    QImage plain, with;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask}, plain));

    QImage clear(30, 20, QImage::Format_RGBA8888);
    clear.fill(Qt::transparent);
    const PixelLayer::Source src(LayerAssets::ToBitmap(clear));
    WorkingImageCache::StackScope layer;
    layer.pixels = rasterOf(src, contentFor(clear), 120, 80);
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask, layer}, with));
    QVERIFY2(worst8(plain, with) <= 1, qPrintable(QString::number(worst8(plain, with))));

    /* ...and one that lies wholly outside the frame. */
    PixelContent away = contentFor(clear);
    away.cx = 3.0;
    layer.pixels = rasterOf(src, away, 120, 80);
    QVERIFY(layer.pixels->isEmpty());
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask, layer}, with));
    QVERIFY(worst8(plain, with) <= 1);
}

void TstLayers::opaqueLayerComesOutAsPasted_data()
{
    QTest::addColumn<int>("view");
    QTest::addColumn<bool>("scene");
    QTest::newRow("raw, standard roll-off") << int(View::Filmic) << true;
    QTest::newRow("raw, soft roll-off") << int(View::AgX) << true;
    QTest::newRow("raw, none") << int(View::None) << true;
    QTest::newRow("jpeg") << int(View::Auto) << false;
}

void TstLayers::opaqueLayerComesOutAsPasted()
{
    QFETCH(int, view);
    QFETCH(bool, scene);
    const WorkingImage photo = makePhoto(160, 100, scene);
    const QImage pasted = makeLayer(64, 48, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pasted));
    PixelContent c = contentFor(pasted);
    PixelLayer::place(c, QPointF(31, 22), 1.0, 160, 100);

    EditParams base;
    base.exposure = 1.0f;                       // must not reach the layer
    base.viewTransform = view;
    WorkingImageCache::StackScope layer;
    layer.pixels = rasterOf(src, c, 160, 100);
    QImage out;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {layer}, out));
    const int d = worst8(out.copy(31, 22, 64, 48), pasted);
    QVERIFY2(d <= 1, qPrintable(QString::number(d)));
}

void TstLayers::resumedRenderMatchesACold()
{
    const int W = 120, H = 80;
    const WorkingImage photo = makePhoto(W, H, true);
    const QImage pic = makeLayer(50, 40);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    EditParams base;
    base.exposure = 0.3f;
    WorkingImageCache::StackScope below, layer, above;
    below.params.exposure = -0.4f;
    below.mask = std::make_shared<const std::vector<float>>(size_t(W * H), 0.6f);
    above.params.contrast = 30.0f;
    above.mask = std::make_shared<const std::vector<float>>(size_t(W * H), 0.7f);
    auto at = [&](double cx) {
        PixelContent c = contentFor(pic);
        c.cx = cx;
        layer.pixels = rasterOf(src, c, W, H);
        layer.pixelsAt = [&src, c](int w, int h, const QRect &) {
            return rasterOf(src, c, w, h);
        };
    };

    WorkingImageCache::StackResume r;
    QImage first;
    at(0.3);
    r.capture = 1;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {below, layer, above}, first,
                                           nullptr, WorkingImageCache::OutDepth::Eight,
                                           Space::sRGB, &r));
    QVERIFY(r.outPrefix && r.outPrefix->finished);

    /* The layer dragged on: only it and what is above are drawn again. */
    at(0.55);
    r.start = 1;
    r.prefix = r.outPrefix;
    QImage resumed, cold;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {below, layer, above}, resumed,
                                           nullptr, WorkingImageCache::OutDepth::Eight,
                                           Space::sRGB, &r));
    QVERIFY(WorkingImageCache::renderStack(photo, base, {below, layer, above}, cold));
    QCOMPARE(resumed, cold);
    QVERIFY(resumed != first);
}

/* A prefix captured under a layer that has since gone (undo, a reorder) is a finished
   picture; a stack with no layer must not start from one, nor the reverse. */
void TstLayers::prefixFromTheOtherSideIsRefused()
{
    const int W = 100, H = 60;
    const WorkingImage photo = makePhoto(W, H, true);
    const QImage pic = makeLayer(40, 30);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    EditParams base;
    base.exposure = 0.3f;
    WorkingImageCache::StackScope layer, mask;
    layer.pixels = rasterOf(src, contentFor(pic), W, H);
    mask.params.exposure = 0.8f;
    mask.mask = std::make_shared<const std::vector<float>>(size_t(W * H), 0.5f);

    auto run = [&](const WorkingImageCache::StackScope &s,
                   WorkingImageCache::StackResume *r) {
        QImage out;
        WorkingImageCache::renderStack(photo, base, {s}, out, nullptr,
                                       WorkingImageCache::OutDepth::Eight, Space::sRGB, r);
        return out;
    };
    WorkingImageCache::StackResume r;
    r.capture = 0;
    run(layer, &r);
    r.prefix = r.outPrefix;
    QCOMPARE(run(mask, &r), run(mask, nullptr));
    r.prefix = r.outPrefix;                         // now one with no boundary run
    QVERIFY(!r.prefix->finished);
    QCOMPARE(run(layer, &r), run(layer, nullptr));
    QVERIFY(r.outPrefix->finished);                 // and the next tick skips it
}

void TstLayers::boundaryHookRunsOnceUnderTheFirstLayer()
{
    const WorkingImage photo = makePhoto(80, 60, true);
    const QImage pic = makeLayer(30, 30, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    WorkingImageCache::StackScope layer;
    layer.pixels = rasterOf(src, contentFor(pic), 80, 60);
    int runs = 0;
    auto hook = [&runs](WorkingImage &img) {
        ++runs;
        QVERIFY(img.finished);
        std::fill(img.rgb.begin(), img.rgb.end(), 0.0f);
    };
    QImage out;
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {layer, layer}, out, nullptr,
                                           WorkingImageCache::OutDepth::Eight, Space::sRGB,
                                           nullptr, nullptr, hook));
    QCOMPARE(runs, 1);
    QCOMPARE(out.pixelColor(2, 2), QColor(0, 0, 0));        // the photo, blacked out
    QVERIFY(out.pixelColor(50, 30) != QColor(0, 0, 0));     // the layer, untouched
    /* No layer, no boundary. */
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {}, out, nullptr,
                                           WorkingImageCache::OutDepth::Eight, Space::sRGB,
                                           nullptr, nullptr, hook));
    QCOMPARE(runs, 1);
}

/* ---- Placement ---- */

void TstLayers::placeAtOneToOneIsExact_data()
{
    QTest::addColumn<int>("degrees");
    for (int d : {0, 90, 180, 270}) QTest::addRow("%d", d) << d;
}

/* Placed at 1:1 at a corner of the photo AS SHOWN, the stored (unrotated) raster turned
   the photo's way is the layer, pixel for pixel. */
void TstLayers::placeAtOneToOneIsExact()
{
    QFETCH(int, degrees);
    const bool swap = degrees == 90 || degrees == 270;
    const int ow = 151, oh = 98;                            // as shown
    const int ww = swap ? oh : ow, wh = swap ? ow : oh;     // as stored
    const QImage pic = makeLayer(37, 23);
    const PixelLayer::Bitmap want = LayerAssets::ToBitmap(pic);
    const PixelLayer::Source src(want);
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(12.3, 40.8), 1.0, ow, oh); // rounds to 12, 41

    const PixelLayer::Raster r = PixelLayer::draw(src, c, nullptr, ww, wh, degrees);
    QImage frame(ww, wh, QImage::Format_RGBA64);
    frame.fill(Qt::transparent);
    for (int y = 0; y < r.h; ++y)
        memcpy(frame.scanLine(r.y + y) + r.x * 8, r.px.data() + size_t(y) * r.w * 4,
               size_t(r.w) * 8);
    const QImage shown = frame.transformed(QTransform().rotate(degrees));
    QCOMPARE(shown.size(), QSize(ow, oh));
    for (int y = 0; y < 23; ++y)
        QCOMPARE(memcmp(shown.constScanLine(41 + y) + 12 * 8,
                        want.px.data() + size_t(y) * 37 * 4, 37 * 8), 0);
}

/* The proxy and the full size show the same thing in the same place. */
void TstLayers::sameLookAtHalfSize()
{
    QImage pic(400, 300, QImage::Format_RGBA8888);
    for (int y = 0; y < 300; ++y)
        for (int x = 0; x < 400; ++x)
            pic.setPixelColor(x, y, QColor::fromRgbF(
                0.5 + 0.4 * std::sin(x * 0.03), 0.5 + 0.4 * std::cos(y * 0.04), 0.5,
                qBound(0.0, (140 - std::hypot(x - 200, y - 150)) / 40.0, 1.0)));
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    c.cx = 0.45; c.cy = 0.55; c.size = 0.5; c.rotation = 20.0;
    const PixelLayer::Raster full = PixelLayer::draw(src, c, nullptr, 800, 600, 0);
    const PixelLayer::Raster half = PixelLayer::draw(src, c, nullptr, 400, 300, 0);
    const auto a = PixelLayer::coverageOf(full, 800, 600, nullptr, 1.0f);
    const auto b = PixelLayer::coverageOf(half, 400, 300, nullptr, 1.0f);
    float worst = 0.0f;
    for (int y = 0; y < 300; ++y)
        for (int x = 0; x < 400; ++x) {
            const float mean = 0.25f * (a[size_t(2 * y) * 800 + 2 * x] +
                                        a[size_t(2 * y) * 800 + 2 * x + 1] +
                                        a[size_t(2 * y + 1) * 800 + 2 * x] +
                                        a[size_t(2 * y + 1) * 800 + 2 * x + 1]);
            worst = qMax(worst, std::abs(mean - b[size_t(y) * 400 + x]));
        }
    QVERIFY2(worst < 0.02f, qPrintable(QString::number(worst)));
}

void TstLayers::rotationTurnsClockwise()
{
    PixelContent c;
    c.w = 100; c.h = 50; c.cx = 0.5; c.cy = 0.5; c.size = 0.5; c.rotation = 90.0;
    const QTransform t = PixelLayer::toOriented(c, 200, 200);
    /* The top left corner of a layer turned clockwise is at its top RIGHT. */
    QCOMPARE(t.map(QPointF(0, 0)), QPointF(125, 50));
    QCOMPARE(t.map(QPointF(100, 0)), QPointF(125, 150));
}

/* The Detail patch: a window onto the frame shows what the whole frame has there. */
void TstLayers::windowMatchesTheWhole()
{
    const QImage pic = makeLayer(90, 70);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    c.cx = 0.4; c.cy = 0.5; c.size = 0.6; c.rotation = -33.0;
    const PixelLayer::Raster all = PixelLayer::draw(src, c, nullptr, 200, 150, 90);
    const QRect win(60, 40, 50, 45);
    const PixelLayer::Raster part = PixelLayer::draw(src, c, nullptr, 200, 150, 90, win);
    QVERIFY(!part.isEmpty());
    int compared = 0;
    for (int y = 0; y < part.h; ++y)
        for (int x = 0; x < part.w; ++x) {
            const int ax = part.x + x + win.x() - all.x, ay = part.y + y + win.y() - all.y;
            if (ax < 0 || ay < 0 || ax >= all.w || ay >= all.h) continue;
            for (int k = 0; k < 4; ++k) {
                const int d = int(part.px[(size_t(y) * part.w + x) * 4 + k]) -
                              int(all.px[(size_t(ay) * all.w + ax) * 4 + k]);
                QVERIFY(std::abs(d) <= 1);
            }
            ++compared;
        }
    QVERIFY(compared > 1000);
}

/* Halving an odd size: the part of a block past the edge is transparent, so total
   coverage is kept and an opaque layer's edge does not thicken. */
void TstLayers::levelsKeepCoverage()
{
    const PixelLayer::Source src(LayerAssets::ToBitmap(makeLayer(33, 21, true)));
    const auto l1 = src.level(1);
    QCOMPARE(l1->w, 17);
    QCOMPARE(l1->h, 11);
    double sum = 0.0;
    for (size_t i = 3; i < l1->px.size(); i += 4) sum += l1->px[i] / 65535.0;
    QVERIFY(std::abs(sum * 4.0 - 33.0 * 21.0) < 0.5);
}

/* ---- The eraser ---- */

void TstLayers::bakedEraserMatchesItsStrokes()
{
    const QImage pic = makeLayer(120, 90, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(10, 10), 1.0, 200, 150);
    c.eraseStrokes = PixelLayer::strokesToJson(QJsonArray{
        stroke(30, 60, 70, false, {0.1, 0.1, 0.8, 0.6}),
        stroke(20, 0, 100, false, {0.7, 0.2, 0.9, 0.3}),
        stroke(15, 40, 50, true, {0.4, 0.3, 0.5, 0.5})});
    const PixelLayer::Raster drawn = PixelLayer::draw(src, c, nullptr, 200, 150, 0);

    const PixelLayer::EraseMap map = PixelLayer::bakeErase(c, nullptr);
    PixelContent baked = c;
    baked.eraseStrokes.clear();
    baked.eraseAsset = "baked";
    const PixelLayer::Raster after = PixelLayer::draw(src, baked, &map, 200, 150, 0);
    QCOMPARE(after.px, drawn.px);

    /* And a stroke on top of the bake lands within a level of one on the strokes. */
    const QJsonObject more = stroke(25, 30, 60, false, {0.2, 0.8, 0.6, 0.8});
    QJsonArray all = PixelLayer::strokesOf(c.eraseStrokes);
    all.append(more);
    c.eraseStrokes = PixelLayer::strokesToJson(all);
    baked.eraseStrokes = PixelLayer::strokesToJson(QJsonArray{more});
    const auto a = PixelLayer::eraseCoverage(c, nullptr, 0);
    const auto b = PixelLayer::eraseCoverage(baked, &map, 0);
    QVERIFY(a && b);
    float worst = 0.0f;
    for (size_t i = 0; i < a->size(); ++i)
        worst = qMax(worst, std::abs((*a)[i] - (*b)[i]));
    QVERIFY(worst <= 1.0f / 255.0f);
}

void TstLayers::restoreBringsPixelsBack()
{
    const QImage pic = makeLayer(80, 80, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(0, 0), 1.0, 80, 80);
    const PixelLayer::Raster before = PixelLayer::draw(src, c, nullptr, 80, 80, 0);
    c.eraseStrokes = PixelLayer::strokesToJson(
        QJsonArray{stroke(40, 0, 100, false, {0.5, 0.5})});
    const PixelLayer::Raster erased = PixelLayer::draw(src, c, nullptr, 80, 80, 0);
    const size_t mid = (size_t(40) * 80 + 40) * 4;
    QCOMPARE(int(erased.px[mid + 3]), 0);
    QCOMPARE(int(erased.px[3]), 65535);                     // the corner is untouched
    c.eraseStrokes = PixelLayer::strokesToJson(
        QJsonArray{stroke(40, 0, 100, false, {0.5, 0.5}),
                   stroke(60, 0, 100, true, {0.5, 0.5})});
    QCOMPARE(PixelLayer::draw(src, c, nullptr, 80, 80, 0).px, before.px);
}

void TstLayers::eraserMovesWithTheLayer()
{
    const QImage pic = makeLayer(60, 40, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    c.eraseStrokes = PixelLayer::strokesToJson(
        QJsonArray{stroke(30, 20, 100, false, {0.3, 0.4, 0.6, 0.5})});
    PixelLayer::place(c, QPointF(5, 5), 1.0, 200, 150);
    const PixelLayer::Raster a = PixelLayer::draw(src, c, nullptr, 200, 150, 0);
    PixelLayer::place(c, QPointF(105, 85), 1.0, 200, 150);
    const PixelLayer::Raster b = PixelLayer::draw(src, c, nullptr, 200, 150, 0);
    /* Where the pixels land, not how much empty margin the raster has. */
    auto at = [](const PixelLayer::Raster &r, int x, int y, int channel) {
        x -= r.x;
        y -= r.y;
        if (x < 0 || y < 0 || x >= r.w || y >= r.h) return 0;
        return int(r.px[(size_t(y) * r.w + x) * 4 + channel]);
    };
    int worst = 0, solid = 0, erased = 0;
    for (int y = 0; y < 50; ++y)
        for (int x = 0; x < 70; ++x) {
            for (int k = 0; k < 4; ++k)
                worst = qMax(worst, std::abs(at(a, x, y, k) - at(b, x + 100, y + 80, k)));
            if (at(a, x, y, 3) == 65535) ++solid;
            const bool inside = x >= 5 && x < 65 && y >= 5 && y < 45;
            if (inside && at(a, x, y, 3) == 0) ++erased;
        }
    QCOMPARE(worst, 0);
    QVERIFY(solid > 0 && erased > 0);
}

/* ---- The recipe ---- */

namespace {
EditStack stackWithLayer()
{
    EditStack s;
    s.scopes = {EditScope(), EditScope()};
    EditScope &l = s.scopes[1];
    l.name = "Heron";
    l.kind = int(LayerKind::Pixel);
    l.pixels.asset = "0123";
    l.pixels.w = 707;
    l.pixels.h = 1096;
    l.pixels.cx = 0.31;
    l.pixels.cy = 0.62;
    l.pixels.size = 0.125;
    l.pixels.rotation = -12.5;
    l.pixels.eraseStrokes = R"({"strokes":[{"pts":[0.1,0.2],"size":4}]})";
    l.pixels.eraseAsset = "4567";
    l.pixels.source = "heron_0412.NEF";
    return s;
}
}

void TstLayers::stackRoundTrip()
{
    const EditStack s = stackWithLayer();
    QStringList issues;
    const EditStack t = EditStack::fromBase64(s.toBase64(), nullptr, &issues);
    QVERIFY2(issues.isEmpty(), qPrintable(issues.join('\n')));
    QCOMPARE(t.scopes.size(), 2);
    QVERIFY(t.scopes[1].isPixelLayer());
    QVERIFY(t.scopes[1].pixels == s.scopes[1].pixels);
    QCOMPARE(t.migratedFrom, 0);
    QCOMPARE(t.assetIds(), (QSet<QString>{"0123", "4567"}));
    /* A stack without one says nothing about kinds. */
    EditStack plain;
    plain.scopes = {EditScope(), EditScope()};
    const QByteArray json = QJsonDocument(plain.toJson()).toJson();
    QVERIFY(!json.contains("\"kind\""));
    QVERIFY(!json.contains("\"pixels\""));
}

void TstLayers::stackRepairsLayers()
{
    EditStack s = stackWithLayer();
    s.scopes[1].pixels.cx = 1e9;
    s.scopes[1].pixels.size = -3.0;
    EditScope unknown;
    unknown.name = "From the future";
    unknown.kind = 7;
    s.scopes.append(unknown);
    EditScope empty;
    empty.name = "No pixels";
    empty.kind = int(LayerKind::Pixel);
    s.scopes.append(empty);
    s.scopes[0].kind = int(LayerKind::Pixel);       // Global is always an adjustment
    QStringList issues;
    const EditStack t = EditStack::fromBase64(s.toBase64(), nullptr, &issues);
    QCOMPARE(t.scopes.size(), 2);
    QCOMPARE(t.scopes[0].kind, int(LayerKind::Adjust));
    QCOMPARE(t.scopes[1].name, QString("Heron"));
    QVERIFY(t.scopes[1].pixels.cx <= 5.0);
    QVERIFY(t.scopes[1].pixels.size > 0.0);
    QVERIFY(!issues.isEmpty());
}

void TstLayers::layerIsAnEditEvenWhenHidden()
{
    EditStack s = stackWithLayer();
    QVERIFY(!s.isIdentity());
    s.scopes[1].enabled = false;
    QVERIFY(!s.isIdentity());
}

/* ---- The file ---- */

void TstLayers::assetsComeBackAsStored()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("IMG_1.NEF");
    LayerAssets::ClearCache();
    const QImage pic = makeLayer(70, 50);
    QString err;
    const QString id = LayerAssets::AddPixels(photo, pic, &err);
    QVERIFY2(!id.isEmpty(), qPrintable(err));
    QCOMPARE(id.size(), 40);
    QVERIFY(QFile::exists(dir.filePath("IMG_1.NEF.wlayers")));
    QCOMPARE(LayerAssets::Image(photo, id).convertToFormat(pic.format()), pic);
    QVERIFY(!LayerAssets::IsLoaded(photo, id));
    const auto src = LayerAssets::Pixels(photo, id, &err);
    QVERIFY(src);
    QVERIFY(LayerAssets::IsLoaded(photo, id));
    QCOMPARE(src->level(0)->px, LayerAssets::ToBitmap(pic).px);

    /* 16 bits stay 16 bits, and a wide-gamut profile survives. */
    QImage deep = makeLayer(20, 20).convertToFormat(QImage::Format_RGBA64);
    deep.setPixelColor(5, 5, QColor::fromRgba64(12345, 23456, 34567, 65535));
    deep.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    const QString id16 = LayerAssets::AddPixels(photo, deep, &err);
    const QImage back = LayerAssets::Image(photo, id16);
    QCOMPARE(back.pixelColor(5, 5).rgba64().red(), quint16(12345));
    QCOMPARE(back.colorSpace().primaries(), QColorSpace::Primaries::DciP3D65);

    PixelLayer::EraseMap map;
    map.w = 7; map.h = 5;
    for (int i = 0; i < 35; ++i) map.a.push_back(uchar(i * 7));
    const QString eid = LayerAssets::AddErase(photo, map, &err);
    const auto e = LayerAssets::Erase(photo, eid, &err);
    QVERIFY2(e, qPrintable(err));
    QCOMPARE(e->a, map.a);
    /* Neither kind answers for the other. */
    QVERIFY(!LayerAssets::Pixels(photo, eid, &err));
    QCOMPARE(LayerAssets::Ids(photo), (QSet<QString>{id, id16, eid}));
}

void TstLayers::sameContentIsStoredOnce()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("a.jpg");
    const QString one = LayerAssets::AddPixels(photo, makeLayer(40, 40));
    const qint64 size = QFileInfo(LayerAssets::PathFor(photo)).size();
    QCOMPARE(LayerAssets::AddPixels(photo, makeLayer(40, 40)), one);
    QCOMPARE(QFileInfo(LayerAssets::PathFor(photo)).size(), size);
}

void TstLayers::damagedAssetIsReportedNotDrawn()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("a.jpg");
    QString err;
    const QString id = LayerAssets::AddPixels(photo, makeLayer(40, 40));
    LayerAssets::ClearCache();
    QFile f(LayerAssets::PathFor(photo));
    QVERIFY(f.open(QIODevice::ReadWrite));
    f.seek(f.size() / 2);
    char c = 0;
    f.peek(&c, 1);
    f.putChar(char(c ^ 0x55));
    f.close();
    QVERIFY(!LayerAssets::Pixels(photo, id, &err));
    QVERIFY(err.contains("damaged"));
    /* Pasting the same pixels again replaces the damaged copy. */
    QCOMPARE(LayerAssets::AddPixels(photo, makeLayer(40, 40), &err), id);
    QVERIFY(LayerAssets::Pixels(photo, id, &err));

    LayerAssets::ClearCache();
    QFile::remove(LayerAssets::PathFor(photo));
    QVERIFY(!LayerAssets::Pixels(photo, id, &err));
    QVERIFY(err.contains("missing"));
}

void TstLayers::truncatedFileKeepsTheWholeRecords()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("a.jpg");
    const QString one = LayerAssets::AddPixels(photo, makeLayer(40, 40));
    const QString two = LayerAssets::AddPixels(photo, makeLayer(60, 30));
    QFile f(LayerAssets::PathFor(photo));
    QVERIFY(f.resize(f.size() - 20));
    LayerAssets::ClearCache();
    int damaged = 0;
    QCOMPARE(LayerAssets::Ids(photo, &damaged), QSet<QString>{one});
    QCOMPARE(damaged, 1);
    QVERIFY(LayerAssets::Pixels(photo, one));
    QVERIFY(!LayerAssets::Pixels(photo, two));
}

void TstLayers::newerFileIsReadNeverWritten()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("a.jpg");
    const QString id = LayerAssets::AddPixels(photo, makeLayer(40, 40));
    QFile f(LayerAssets::PathFor(photo));
    QVERIFY(f.open(QIODevice::ReadWrite));
    f.seek(11);
    f.putChar(9);
    f.close();
    LayerAssets::ClearCache();
    QVERIFY(LayerAssets::Pixels(photo, id));
    QString err;
    QVERIFY(LayerAssets::AddPixels(photo, makeLayer(50, 20), &err).isEmpty());
    QVERIFY(err.contains("newer"));
    QCOMPARE(LayerAssets::Prune(photo, {}), 0);
    QCOMPARE(LayerAssets::Ids(photo), QSet<QString>{id});
}

void TstLayers::pruneKeepsWhatIsAskedFor()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("a.jpg");
    const QString a = LayerAssets::AddPixels(photo, makeLayer(40, 40));
    const QString b = LayerAssets::AddPixels(photo, makeLayer(60, 30));
    QCOMPARE(LayerAssets::Prune(photo, {a, b, "unknown"}), 0);
    QCOMPARE(LayerAssets::Prune(photo, {b}), 1);
    QCOMPARE(LayerAssets::Ids(photo), QSet<QString>{b});
    LayerAssets::ClearCache();
    QVERIFY(LayerAssets::Pixels(photo, b));
    QCOMPARE(LayerAssets::Prune(photo, {}), 1);
    QVERIFY(!QFile::exists(LayerAssets::PathFor(photo)));
}

void TstLayers::unwritableFolderIsRefused()
{
#ifdef Q_OS_WIN
    QSKIP("A folder's read-only flag does not stop writes on Windows");
#else
    QTemporaryDir dir;
    QVERIFY(QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner));
    const QFileInfo probe(dir.path());
    if (probe.isWritable()) {                       // root ignores the mode
        QFile::setPermissions(dir.path(), QFile::Permissions(0x7000));
        QSKIP("Running as root");
    }
    QString err;
    QVERIFY(LayerAssets::AddPixels(dir.filePath("a.jpg"), makeLayer(9, 9), &err).isEmpty());
    QVERIFY(!err.isEmpty());
    QFile::setPermissions(dir.path(), QFile::Permissions(0x7000));
#endif
}

void TstLayers::versionsShareTheirImagesFile()
{
    QCOMPARE(LayerAssets::PathFor("/p/IMG_1.NEF/#v2"), QString("/p/IMG_1.NEF.wlayers"));
    QCOMPARE(LayerAssets::PathFor("/p/IMG_1.NEF"), QString("/p/IMG_1.NEF.wlayers"));
}

QTEST_MAIN(TstLayers)
#include "tst_layers.moc"
