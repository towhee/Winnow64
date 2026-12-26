/*
    PIXEL LAYERS (Develop/Layers, "Layers in Develop" in notes/Documentation.md).

    Six things have to hold, and each fails in a way that is easy to miss by eye:

      THE COLOR     Pasted pixels were made for a display and enter the stack as scene
                    light, through the photo's own output transform reversed. Unedited
                    they must come out as they went in, for every tone mapping, output
                    space and camera look; and a layer must leave the photo alone.
      PLACEMENT     A layer pasted at 1:1 must come out pixel for pixel, whichever way up
                    the photo is stored.
      THE STROKES   What is seen follows from their order alone, at any size and from any
                    cache, and packing them into the file must not move a pixel.
      THE DRAWINGS  Text and shapes are the same picture at any size, in any part of the
                    frame, on any number of threads, and without the font; and several on
                    a layer look as they do on a layer each.
      THE BAKE      A render that starts from a baked picture of the layers below must be
                    the render that starts from the photo.
      THE FILE      These pixels exist nowhere else. A damaged file must be told apart
                    from a missing one, and never overwritten with less than it held.
*/

#include <QtTest>
#include <QColorSpace>
#include <QFontDatabase>
#include <QImage>
#include <QTemporaryDir>
#include <array>
#include <cmath>
#include <opencv2/imgproc.hpp>

#include "Develop/Layers/layerassets.h"
#include "Develop/Layers/layerdrawing.h"
#include "Develop/Layers/layeritems.h"
#include "Develop/Layers/layertransform.h"
#include "Develop/Layers/pixellayer.h"
#include "Develop/brushstamp.h"
#include "Develop/editstack.h"
#include "Develop/outputlook.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimagecache.h"
#include "ImageFormats/Jxl/jxlframe.h"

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

/* A camera look that takes all color out, and an S-shaped profile curve: what pasted
   pixels must not get, and what they must come back through. */
std::shared_ptr<const OutputLook> monochromeLook()
{
    auto look = std::make_shared<OutputLook>();
    look->lookTable.hueDivs = 6;
    look->lookTable.satDivs = 2;
    look->lookTable.valDivs = 1;
    for (int i = 0; i < 12; ++i) {
        const bool gray = i % 2 == 0;               // saturation innermost
        for (float v : {0.0f, gray ? 1.0f : 0.0f, 1.0f}) look->lookTable.v.push_back(v);
    }
    look->exposureScale = 1.3f;
    std::vector<float> pairs;
    for (int i = 0; i <= 32; ++i) {
        const float x = i / 32.0f;
        pairs.push_back(x);
        pairs.push_back(x * x * (3.0f - 2.0f * x) * 0.5f + 0.5f * std::sqrt(x) * x);
    }
    CameraCurve::BuildFromPairs(pairs, 1.0f, look->profileCurve);
    return look;
}

/* Every 17th sRGB color, opaque, one pixel each. */
QImage allColors()
{
    QImage img(64, 64, QImage::Format_RGB888);
    for (int i = 0; i < 64 * 64; ++i)
        img.setPixel(i % 64, i / 64, qRgb((i & 15) * 17, ((i >> 4) & 15) * 17,
                                          ((i >> 8) & 15) * 17));
    img.setColorSpace(QColorSpace(QColorSpace::SRgb));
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

/* ...laid pixel for pixel over a photo of its own size (contentFor alone draws it at the
   default quarter of the width). */
PixelContent contentOverAll(const QImage &img)
{
    PixelContent c = contentFor(img);
    PixelLayer::place(c, QPointF(0, 0), 1.0, img.width(), img.height());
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

/* The worst difference in 8-bit levels, leaving out what is under 1/10000 of white as
   light. Adobe RGB's curve is a plain power, endlessly steep at black, so rounding there
   reads as three levels that nobody could see. */
double worstShown(const QImage &a, const QImage &b)
{
    double worst = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int i = 0; i < a.width() * 3; ++i) {
            const double p = a.constScanLine(y)[i], q = b.constScanLine(y)[i];
            if (std::abs(std::pow(p / 255, 2.2) - std::pow(q / 255, 2.2)) > 1e-4)
                worst = qMax(worst, std::abs(p - q));
        }
    return worst;
}

std::shared_ptr<const PixelLayer::Raster> rasterOf(const PixelLayer::Source &src,
                                                   const PixelContent &c, int w, int h,
                                                   int degrees = 0)
{
    return std::make_shared<const PixelLayer::Raster>(
        PixelLayer::draw(&src, c, nullptr, w, h, degrees));
}

QJsonObject stroke(double size, double feather, double flow, bool restore,
                   const QList<double> &pts)
{
    QJsonArray a;
    for (double v : pts) a.append(LayerStrokes::Settled(v));
    return QJsonObject{{"do", restore ? "restore" : "erase"}, {"pts", a}, {"size", size},
                       {"feather", feather}, {"flow", flow}};
}

QString recipe(const QList<QJsonObject> &strokes)
{
    QJsonArray a;
    for (const QJsonObject &s : strokes) a.append(s);
    return LayerStrokes::ToJson(a);
}

/* The same stroke with paint on the brush. */
QJsonObject painted(QJsonObject s, QRgb color)
{
    s.insert("do", "paint");
    s.insert("color", QColor(color).name());
    return s;
}

/* The same stroke with the Blur brush; sigma in percent of the layer's long edge. */
QJsonObject blurred(QJsonObject s, double sigma)
{
    s.insert("do", "blur");
    s.insert("blur", sigma);
    return s;
}

/* A layer that is only paint, over a photo w x h. */
PixelContent paintLayer(int w, int h)
{
    PixelContent c;
    c.w = w;
    c.h = h;
    c.size = double(w) / qMax(w, h);
    return c;
}

/* What a raster has at a pixel of its frame; nothing past its edge. */
std::array<int, 4> pixelAt(const PixelLayer::Raster &r, int x, int y)
{
    std::array<int, 4> v{};
    x -= r.x;
    y -= r.y;
    if (x < 0 || y < 0 || x >= r.w || y >= r.h) return v;
    for (size_t k = 0; k < 4; ++k) v[k] = r.px[(size_t(y) * r.w + x) * 4 + k];
    return v;
}

/* A stroke across the layer, unlike any other for each k; every fourth restores. */
QJsonObject someStroke(int k)
{
    QList<double> pts;
    for (int i = 0; i < 12; ++i)
        pts << 0.05 + 0.08 * i << 0.5 + 0.4 * std::sin(k * 1.7 + i * 0.6);
    return stroke(6 + 5 * (k % 4), 25 * (k % 5), 100 - 20 * (k % 3), k % 4 == 3, pts);
}

/* ---- Text and shapes ---- */

/* A family with letters in it that this computer has; empty = none. */
QString someFont()
{
    for (const char *f : {"Helvetica", "Arial", "DejaVu Sans", "Liberation Sans",
                          "Noto Sans"})
        if (QFontDatabase::hasFamily(QLatin1String(f))) return QLatin1String(f);
    return QFontDatabase::families(QFontDatabase::Latin).value(0);
}

LayerDrawing::Drawing textOf(const QString &text, double size = 0.12)
{
    LayerDrawing::Drawing d;
    d.kind = LayerDrawing::Kind::Text;
    d.text = text;
    d.font = someFont();
    d.size = size;
    d.at = QPointF(0.15, 0.3);
    d.fill = qRgb(240, 200, 40);
    LayerDrawing::MakeLetters(d);
    return d;
}

LayerDrawing::Drawing shapeOf(LayerDrawing::Kind kind)
{
    LayerDrawing::Drawing d;
    d.kind = kind;
    d.box = QRectF(0.2, 0.15, 0.5, 0.3);
    d.from = QPointF(0.2, 0.55);
    d.to = QPointF(0.75, 0.2);
    d.fill = qRgb(200, 40, 30);
    d.outline = qRgb(20, 60, 220);
    d.outlined = true;
    d.width = 0.02;
    return d;
}

/* One of each, by name. */
LayerDrawing::Drawing shaded(LayerDrawing::Drawing d, double softness, double distance)
{
    d.shaded = true;
    d.strength = 70.0;
    d.softness = softness;
    d.distance = distance;
    return d;
}

QList<QPair<QString, LayerDrawing::Drawing>> someDrawings()
{
    using LayerDrawing::Kind;
    LayerDrawing::Drawing text = textOf("Heron, fig\nat dawn");
    LayerDrawing::Drawing ringed = text;
    ringed.outlined = true;
    ringed.outline = qRgb(10, 10, 10);
    ringed.width = 0.008;
    LayerDrawing::Drawing round = shapeOf(Kind::Rect), arrow = shapeOf(Kind::Line);
    round.corner = 40.0;
    arrow.heads = 2;
    LayerDrawing::Drawing bent = shapeOf(Kind::Line), hook = arrow;
    bent.bend = QPointF(0.0, -0.3);
    hook.bend = QPointF(0.35, -0.3);
    /* One shadow so wide that it is worked out in blocks at every size drawn here, one a
       few pixels soft, and one with a hard edge. */
    LayerDrawing::Drawing wide = shaded(ringed, 0.05, 0.03), close = shaded(round, 0.004, 0.01);
    LayerDrawing::Drawing hard = shaded(arrow, 0.0, 0.0125);
    return {{"text", text}, {"outlined text", ringed}, {"box", shapeOf(Kind::Rect)},
            {"round box", round}, {"ellipse", shapeOf(Kind::Ellipse)},
            {"line", shapeOf(Kind::Line)}, {"arrow", arrow}, {"bent line", bent},
            {"bent arrow", hook},
            {"text with a wide shadow", wide}, {"box with a shadow", close},
            {"arrow with a hard shadow", hard}};
}

/* A layer that is only this, over a photo w x h. */
PixelContent drawingLayer(const LayerDrawing::Drawing &d, int w, int h)
{
    PixelContent c = paintLayer(w, h);
    c.drawing = LayerDrawing::ToJson(d);
    return c;
}

/* As the recipe has one of several. */
LayerDrawing::Item itemOf(const LayerDrawing::Drawing &d, double turn = 0.0)
{
    LayerDrawing::Item i;
    i.json = LayerDrawing::ToJson(d, turn);
    i.drawing = LayerDrawing::Read(i.json);
    i.turn = turn;
    return i;
}

/* Moved on its layer. */
LayerDrawing::Drawing movedBy(LayerDrawing::Drawing d, QPointF by)
{
    d.box.translate(by);
    d.from += by;
    d.to += by;
    d.at += by;
    return d;
}

/* One of each on a layer, over and beside one another, no two turned alike. */
LayerDrawing::Items someItems()
{
    LayerDrawing::Items items;
    int k = 0;
    for (const auto &[name, d] : someDrawings()) {
        if (LayerDrawing::Bounds(d).isEmpty()) continue;            // no fonts here
        items.push_back(itemOf(movedBy(d, QPointF(0.07 * (k % 4) - 0.1, 0.05 * (k % 3))),
                               k % 5 == 0 ? 0.0 : 37.0 * k - 170.0));
        ++k;
    }
    return items;
}

/* The worst difference between a raster of a part of the frame and one of it all. */
int worstInWindow(const PixelLayer::Raster &part, const PixelLayer::Raster &whole,
                  const QRect &window)
{
    int worst = 0;
    for (int y = 0; y < window.height(); ++y)
        for (int x = 0; x < window.width(); ++x) {
            const std::array<int, 4> a = pixelAt(part, x, y);
            const std::array<int, 4> b = pixelAt(whole, x + window.x(), y + window.y());
            for (size_t k = 0; k < 4; ++k) worst = qMax(worst, std::abs(a[k] - b[k]));
        }
    return worst;
}

} // namespace

class TstLayers : public QObject
{
    Q_OBJECT

private slots:
    void pastedColorsComeBack_data();
    void pastedColorsComeBack();
    void softEdgeScaleHasAnInverse_data();
    void softEdgeScaleHasAnInverse();
    void softEdgeIsMixedAsSeen();
    void invisibleLayerChangesNothing();
    void opaqueLayerComesOutAsPasted_data();
    void opaqueLayerComesOutAsPasted();
    void copiedPixelsChangeNothing_data();
    void copiedPixelsChangeNothing();
    void copyOverAPasteIsThePhotoAgain();
    void layerTakesItsOwnAdjustments();
    void adjustedLayerMeetsAnUnadjustedOne();
    void displayPlaneIsNotShared();
    void resumedRenderMatchesACold();
    void prefixFromTheOtherSideIsRefused();
    void healsRunOnceUnderTheFirstLayer();

    void placeAtOneToOneIsExact_data();
    void placeAtOneToOneIsExact();
    void sameLookAtHalfSize();
    void rotationTurnsClockwise();
    void cutOutFollowsTheMask();
    void windowMatchesTheWhole();
    void levelsKeepCoverage();

    void eraserDrawsAsMaskBrushesDo();
    void strokesFollowTheirOrder();
    void aDragDrawsWhatAColdRenderDoes();
    void strokesInAWindowMatchTheWhole();
    void packedStrokesDrawTheSame();
    void paintGoesOnInOrder();
    void paintComesOutAsPicked_data();
    void paintComesOutAsPicked();
    void paintOnACopyIsMarkedAsPaint();
    void paintGoesPastTheEdge();
    void blurIsAGaussian();
    void blurSeesPastTheFrame();
    void blurGoesOnInOrder();
    void paintLayerRoundTrip();
    void damagedStrokesAreRefused();
    void packedStrokesLeaveTheRecipe();
    void restoreBringsPixelsBack();
    void eraserMovesWithTheLayer();

    void drawingComesOutAsPicked_data();
    void drawingComesOutAsPicked();
    void drawingLooksTheSameAtAnySize();
    void drawingInAWindowMatchesTheWhole();
    void drawingIsTheSameOnAnyThreads();
    void nothingIsDrawnPastItsBounds();
    void outlineIsAsWideAsAsked();
    void aBentLineIsAsWideAsAsked();
    void aBentLineIsOnePiece();
    void aLineBendsWithoutAJump();
    void textIsSetAsAsked();
    void textNeedsNoFontToBeDrawn();
    void strokesStayWhenTheWordsChange();
    void drawingTurnsWithThePhoto();
    void drawingRoundTrip();
    void damagedDrawingsAreRefused();
    void drawingFarOffTheFrame();
    void shadowIsAsSoftAndFarAsAsked();
    void shadowFallsDownToTheRight();
    void shadowLeavesTheDrawingAlone();

    void severalLookAsOnALayerEach();
    void oneByItselfIsAListOfOne();
    void severalInAWindowMatchTheWhole();
    void changingOneDrawsWhatAColdRenderDoes();
    void anObjectGoesInAndOutOfALayer();
    void changingOneLeavesTheOthers();
    void someOfSeveralCannotBeRead();
    void aLayerHoldsOnlySoMuch();
    void anOlderLayerIsMadeUpright();
    void severalChangedAtOnce();
    void theOneInHandIsFollowed();
    void twoLayersAsOne();
    void aSplitIsFollowed();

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

    void bakedPictureComesBackAsStored();
    void damagedBakeIsNotUsable();
    void historyDoesNotKeepABake();
    void onlyAWholeBakeFillsTheFrame();
    void bakedStartIsTheWholeStack_data();
    void bakedStartIsTheWholeStack();
    void bakedStartTurnsWithThePhoto_data();
    void bakedStartTurnsWithThePhoto();
    void bakedStartResumes();
};

/* ---- The color ---- */

void TstLayers::pastedColorsComeBack_data()
{
    QTest::addColumn<int>("view");
    QTest::addColumn<int>("space");
    QTest::addColumn<bool>("look");
    const QList<QPair<const char *, View>> views = {
        {"none", View::None}, {"filmic", View::Filmic}, {"agx", View::AgX},
        {"camera", View::CameraContrast}, {"profile", View::ProfileCurve},
        {"filmic hue", View::FilmicHue}, {"auto", View::Auto}};
    const QList<QPair<const char *, Space>> spaces = {
        {"sRGB", Space::sRGB}, {"P3", Space::DisplayP3}, {"Adobe", Space::AdobeRGB},
        {"2020", Space::Rec2020}};
    for (const auto &v : views)
        for (const auto &s : spaces)
            for (bool look : {false, true})
                QTest::addRow("%s %s%s", v.first, s.first, look ? " with a look" : "")
                    << int(v.second) << int(s.second) << look;
}

void TstLayers::pastedColorsComeBack()
{
/*
    A raw photo with every color laid over it has to print what a JPEG of those colors
    prints: the inverse, and the two output steps these pixels skip, in one comparison.
*/
    QFETCH(int, view);
    QFETCH(int, space);
    QFETCH(bool, look);
    const QImage colors = allColors();
    const int W = colors.width(), H = colors.height();
    const PixelLayer::Source src(LayerAssets::ToBitmap(colors));
    const auto raster = rasterOf(src, contentOverAll(colors), W, H);
    QCOMPARE(raster->w * raster->h, W * H);

    WorkingImage jpeg = makePhoto(W, H, false), raw = makePhoto(W, H, true);
    if (look) raw.look = monochromeLook();
    PixelLayer::blendOver(jpeg.rgb.data(), W, H, *raster, nullptr, 1.0f,
                          OutputTransform::Inverse(jpeg, View(view)));
    PixelLayer::blendOver(raw.rgb.data(), W, H, *raster, nullptr, 1.0f,
                          OutputTransform::Inverse(raw, View(view)));
    PixelLayer::markDisplay(WritableDisplay(raw), W, H, *raster, nullptr, 1.0f);

    OutputTransform out;
    QImage a, b;
    QVERIFY(out.ToImage(jpeg, a, Space(space), View(view)));
    QVERIFY(out.ToImage(raw, b, Space(space), View(view)));
    QVERIFY2(worstShown(a, b) <= 1.0, qPrintable(QString::number(worstShown(a, b))));
    if (Space(space) != Space::sRGB) return;

    /* In sRGB what was pasted is known, so there it is the yardstick. */
    QVERIFY(worst8(b, colors) <= 1);
    QVERIFY(out.ToImage16(raw, b, Space(space), View(view)));
    QImage exact(W, H, QImage::Format_RGBX64);
    for (int y = 0; y < H; ++y) {
        quint16 *p = reinterpret_cast<quint16 *>(exact.scanLine(y));
        for (int x = 0; x < W; ++x, p += 4) {
            const QRgb c = colors.pixel(x, y);
            p[0] = quint16(qRed(c) * 257);
            p[1] = quint16(qGreen(c) * 257);
            p[2] = quint16(qBlue(c) * 257);
            p[3] = 65535;
        }
    }
    /* Of 65535, so 257 is one 8-bit level. A JPEG of these colors is 0.9 of a level off
       itself, on (255, 255, 17): rounded a hair out of gamut, it is clipped back in. A
       camera curve never reaches white: its top prints as 254 of 255. */
    const bool camera = View(view) == View::CameraContrast ||
                        View(view) == View::ProfileCurve;
    const int d = worst16(exact, b);
    QVERIFY2(d <= (camera ? 450 : 257), qPrintable(QString::number(d)));
}

void TstLayers::softEdgeScaleHasAnInverse_data()
{
    QTest::addColumn<int>("view");
    QTest::newRow("none") << int(View::None);
    QTest::newRow("filmic") << int(View::Filmic);
    QTest::newRow("agx") << int(View::AgX);
    QTest::newRow("camera") << int(View::CameraContrast);
}

void TstLayers::softEdgeScaleHasAnInverse()
{
    /* Past white and below black too: a photo's highlight under a faint edge must not be
       pulled down to what the display can show. */
    QFETCH(int, view);
    const WorkingImage photo = makePhoto(8, 8, true);
    const OutputTransform::Inverse tone(photo, View(view));
    float before = tone.Encode(-0.5f);
    for (float v = -0.499f; v < 60.0f; v += v < 0.2f ? 0.001f : v * 0.01f) {
        const float e = tone.Encode(v);
        QVERIFY2(e >= before, qPrintable(QString::number(v)));
        before = e;
        const float back = tone.Decode(e);
        QVERIFY2(std::abs(back - v) <= 0.002f * std::abs(v) + 1e-5f,
                 qPrintable(QString("%1 -> %2").arg(v).arg(back)));
    }
}

void TstLayers::softEdgeIsMixedAsSeen()
{
    /* White at half coverage over a black photo is a middle gray, whatever the photo's
       tone mapping: in Photoshop it is 128. */
    QImage white(20, 20, QImage::Format_RGBA8888);
    white.fill(QColor(255, 255, 255, 128));
    white.setColorSpace(QColorSpace(QColorSpace::SRgb));
    const PixelLayer::Source src(LayerAssets::ToBitmap(white));
    for (bool scene : {false, true})
        for (View v : {View::Filmic, View::AgX, View::CameraContrast}) {
            WorkingImage photo = makePhoto(20, 20, scene);
            std::fill(photo.rgb.begin(), photo.rgb.end(), 0.0f);
            EditParams base;
            base.viewTransform = int(v);
            WorkingImageCache::StackScope layer;
            layer.pixels = rasterOf(src, contentFor(white), 20, 20);
            QImage out;
            QVERIFY(WorkingImageCache::renderStack(photo, base, {layer}, out));
            const int got = out.pixelColor(10, 10).green();
            QVERIFY2(std::abs(got - 128) <= (scene ? 6 : 1),
                     qPrintable(QString("%1 %2: %3").arg(scene).arg(int(v)).arg(got)));
        }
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
    QCOMPARE(with, plain);

    /* ...and one that lies wholly outside the frame. */
    PixelContent away = contentFor(clear);
    away.cx = 3.0;
    layer.pixels = rasterOf(src, away, 120, 80);
    QVERIFY(layer.pixels->isEmpty());
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask, layer}, with));
    QCOMPARE(with, plain);

    /* With adjustments of its own as well. */
    layer.params.exposure = 1.0f;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask, layer}, with));
    QCOMPARE(with, plain);
}

void TstLayers::opaqueLayerComesOutAsPasted_data()
{
    QTest::addColumn<int>("view");
    QTest::addColumn<bool>("scene");
    QTest::newRow("raw, standard roll-off") << int(View::Filmic) << true;
    QTest::newRow("raw, soft roll-off") << int(View::AgX) << true;
    QTest::newRow("raw, none") << int(View::None) << true;
    QTest::newRow("raw, camera") << int(View::CameraContrast) << true;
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

void TstLayers::copiedPixelsChangeNothing_data()
{
    QTest::addColumn<int>("view");
    QTest::addColumn<bool>("scene");
    QTest::addColumn<int>("look");              // 1 = black and white, 2 = a mild one
    QTest::addColumn<int>("space");
    QTest::addColumn<bool>("blown");
    const QList<QPair<const char *, View>> views = {
        {"none", View::None}, {"filmic", View::Filmic}, {"agx", View::AgX},
        {"camera", View::CameraContrast}, {"profile", View::ProfileCurve},
        {"filmic hue", View::FilmicHue}, {"auto", View::Auto}};
    const QList<QPair<const char *, Space>> spaces = {
        {"sRGB", Space::sRGB}, {"P3", Space::DisplayP3}, {"2020", Space::Rec2020}};
    for (bool blown : {false, true})
        for (const auto &s : spaces) {
            const char *kind = blown ? ", blown" : "";
            for (const auto &v : views)
                for (int look : {0, 1, 2})
                    QTest::addRow("raw %s %s%s%s", v.first, s.first,
                                  look == 1 ? " in B&W" : look ? " with a look" : "", kind)
                        << int(v.second) << true << look << int(s.second) << blown;
            QTest::addRow("jpeg %s%s", s.first, kind)
                << int(View::Auto) << false << 0 << int(s.second) << blown;
        }
}

void TstLayers::copiedPixelsChangeNothing()
{
/*
    Copy to New Layer: the picture up to a mask, cut out to it and laid back over it, is
    the same picture (MW::copyToLayer, with the same steps), in every output space.

    Blown: Rec.2020's own corners at up to three times white, where a copy cannot hold what
    the photo does. Inside the mask it still has to match under every tone mapping but
    None. A soft edge is part photo and part copy, and there it may be off.
*/
    QFETCH(int, view);
    QFETCH(bool, scene);
    QFETCH(int, look);
    QFETCH(int, space);
    QFETCH(bool, blown);
    const int W = 96, H = 64;
    WorkingImage photo = makePhoto(W, H, scene);
    if (!blown) {
        /* sRGB's colors, and under white after the edits below. */
        float m[3][3];
        ColorSpaceMath::matrixF(ColorSpaceMath::ColorSpace::LinearSRGB, photo.space, m);
        for (size_t i = 0; i < photo.rgb.size(); i += 3) {
            float *p = photo.rgb.data() + i;
            for (int c = 0; c < 3; ++c) p[c] = 0.002f + p[c] * (scene ? 0.26f : 0.8f);
            ColorSpaceMath::apply(m, p[0], p[1], p[2]);
        }
    }
    if (look) photo.look = monochromeLook();
    if (look == 2) {
        /* What a camera's own rendering does: hues turned, some color added. */
        auto mild = std::make_shared<OutputLook>(*photo.look);
        for (size_t i = 0; i < mild->lookTable.v.size(); i += 3) {
            mild->lookTable.v[i] = (i / 6) % 2 ? 9.0f : -7.0f;
            mild->lookTable.v[i + 1] = 1.12f;
            mild->lookTable.v[i + 2] = 0.94f;
        }
        photo.look = mild;
    }
    EditParams base;
    base.viewTransform = view;
    base.exposure = -0.3f;

    std::vector<float> cover(size_t(W) * H);            // soft on every side
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            cover[size_t(y) * W + x] = std::clamp(
                std::min({x - 8, W - 5 - x, y - 6, H - 9 - y}) / 14.0f, 0.0f, 1.0f);
    WorkingImageCache::StackScope mask;
    mask.mask = std::make_shared<const std::vector<float>>(cover);
    mask.params.exposure = 0.4f;
    mask.params.contrast = 15.0f;

    QImage picture;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask}, picture, nullptr,
                                           WorkingImageCache::OutDepth::Sixteen,
                                           Space::Layer));
    picture.setColorSpace(OutputTransform::ColorSpaceOf(Space::Layer));
    const QImage cut = PixelLayer::cutOut(picture, cover, W, H, 0);
    QCOMPARE(cut.size(), picture.size());

    const PixelLayer::Source src(LayerAssets::ToBitmap(cut));
    WorkingImageCache::StackScope layer;
    PixelContent c = contentOverAll(cut);
    c.fromPhoto = true;
    layer.pixels = rasterOf(src, c, W, H);
    QImage with, plain;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask}, plain, nullptr,
                                           WorkingImageCache::OutDepth::Eight,
                                           Space(space)));
    QVERIFY(WorkingImageCache::renderStack(photo, base, {mask, layer}, with, nullptr,
                                           WorkingImageCache::OutDepth::Eight,
                                           Space(space)));
    /* Clipped: a color this output cannot hold, one of its channels cut off at 0. */
    int inside = 0, edge = 0, clipped = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const uchar *a = with.constScanLine(y) + x * 3;
            const uchar *b = plain.constScanLine(y) + x * 3;
            int d = 0;
            for (int c = 0; c < 3; ++c) d = qMax(d, std::abs(int(a[c]) - b[c]));
            int &worst = cover[size_t(y) * W + x] >= 1.0f ? inside
                         : std::min({b[0], b[1], b[2]}) == 0 ? clipped : edge;
            worst = qMax(worst, d);
        }
    qInfo("inside %d edge %d clipped %d", inside, edge, clipped);
    /* A LookTable has no exact way back, and how much of a pixel has had it is kept in 8
       bits. What that leaves shows where a channel is near 0 and a level is hardly any
       light, most of all in a color that is clipped there. */
    if (View(view) != View::None || !blown)
        QVERIFY2(inside <= (look ? 2 : 1), qPrintable(QString::number(inside)));
    if (blown) return;
    QVERIFY2(edge <= (look ? 4 : 1), qPrintable(QString::number(edge)));
    QVERIFY2(clipped <= (look ? 6 : 1), qPrintable(QString::number(clipped)));
}

void TstLayers::copyOverAPasteIsThePhotoAgain()
{
/*
    A pasted picture and a copy of the photo leave out different output steps, kept pixel by
    pixel. A copy laid over a paste has to hide it and what was noted for it, and a paste
    over a copy likewise.
*/
    const int W = 120, H = 80;
    WorkingImage photo = makePhoto(W, H, true);
    photo.look = monochromeLook();
    const EditParams base;
    QImage picture, plain, out;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {}, picture, nullptr,
                                           WorkingImageCache::OutDepth::Sixteen,
                                           Space::Layer));
    QVERIFY(WorkingImageCache::renderStack(photo, base, {}, plain));
    picture.setColorSpace(OutputTransform::ColorSpaceOf(Space::Layer));
    const QImage pic = makeLayer(W, H, true);
    const PixelLayer::Source copied(LayerAssets::ToBitmap(picture));
    const PixelLayer::Source given(LayerAssets::ToBitmap(pic));

    WorkingImageCache::StackScope copy, paste;
    PixelContent c = contentOverAll(picture);
    c.fromPhoto = true;
    copy.pixels = rasterOf(copied, c, W, H);
    paste.pixels = rasterOf(given, contentOverAll(pic), W, H);
    QVERIFY(WorkingImageCache::renderStack(photo, base, {paste, copy}, out));
    QVERIFY2(worst8(out, plain) <= 1, qPrintable(QString::number(worst8(out, plain))));
    QVERIFY(WorkingImageCache::renderStack(photo, base, {copy, paste}, out));
    QVERIFY2(worst8(out, pic) <= 1, qPrintable(QString::number(worst8(out, pic))));

    /* It is part of the recipe, and of what the render cache tells layers apart by. */
    PixelContent pasted = c;
    pasted.fromPhoto = false;
    QVERIFY(pasted != c);
    QVERIFY(PixelLayer::keyOf(pasted) != PixelLayer::keyOf(c));
}

void TstLayers::layerTakesItsOwnAdjustments()
{
/*
    A layer's sliders move the layer as they would a photo, and nothing around it. The
    yardstick is a mask over everything, above the untouched layer, with the same sliders.
*/
    const int W = 120, H = 80;
    const WorkingImage photo = makePhoto(W, H, true);
    const QImage pic = makeLayer(W, H, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    EditParams edits;
    edits.exposure = -0.8f;
    edits.contrast = 20.0f;

    WorkingImageCache::StackScope plain, edited, above;
    plain.pixels = edited.pixels = rasterOf(src, contentOverAll(pic), W, H);
    edited.params = above.params = edits;
    QImage a, b, untouched;
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {edited}, a));
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {plain, above}, b));
    QVERIFY2(worst8(a, b) <= 1, qPrintable(QString::number(worst8(a, b))));
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {plain}, untouched));
    QVERIFY(worst8(a, untouched) > 20);

    /* A smaller one: the photo beside it is as it was without the layer. */
    const QImage bit = makeLayer(40, 30, true);
    const PixelLayer::Source bitSource(LayerAssets::ToBitmap(bit));
    PixelContent c = contentFor(bit);
    PixelLayer::place(c, QPointF(10, 12), 1.0, W, H);
    edited.pixels = rasterOf(bitSource, c, W, H);
    QImage with, without;
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {edited}, with));
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {}, without));
    QCOMPARE(with.copy(50, 0, 70, H), without.copy(50, 0, 70, H));
    QCOMPARE(with.copy(0, 42, W, 38), without.copy(0, 42, W, 38));
}

void TstLayers::adjustedLayerMeetsAnUnadjustedOne()
{
    /* An adjusted layer is drawn another way (PixelLayer::paint, blendEdited). The two
       have to agree, soft edges too, or a slider's first tick would jump. */
    const int W = 120, H = 80;
    const QImage pic = makeLayer(70, 50);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    for (bool scene : {true, false}) {
        const WorkingImage photo = makePhoto(W, H, scene);
        WorkingImageCache::StackScope plain;
        plain.pixels = rasterOf(src, contentFor(pic), W, H);
        plain.opacity = 0.8f;
        WorkingImageCache::StackScope nudged = plain;
        nudged.params.exposure = 0.0005f;
        QVERIFY(!nudged.params.isIdentity());
        QImage a, b;
        QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {plain}, a));
        QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {nudged}, b));
        QVERIFY2(worst8(a, b) <= 2, qPrintable(QString::number(worst8(a, b))));
    }
}

void TstLayers::displayPlaneIsNotShared()
{
    /* Copies share it until one is written: a cached prefix must not see what is drawn
       over a copy of it. */
    WorkingImage a = makePhoto(4, 4, true);
    QVERIFY(!a.display);
    WritableDisplay(a)[3] = 9;
    WorkingImage b = a;
    QCOMPARE(b.display.get(), a.display.get());
    WritableDisplay(b)[3] = 200;
    QCOMPARE(int(a.display->at(3)), 9);
    QCOMPARE(int(b.display->at(3)), 200);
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
    QVERIFY(r.outPrefix && r.outPrefix->retouched);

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

    /* Adjusted, and then only its opacity dragged: the developed layer is used again. */
    layer.params.exposure = 0.7f;
    r.prefix = r.outPrefix;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {below, layer, above}, first,
                                           nullptr, WorkingImageCache::OutDepth::Eight,
                                           Space::sRGB, &r));
    QVERIFY(r.outLayer);
    layer.opacity = 0.4f;
    r.prefix = r.outPrefix;
    r.layer = r.outLayer;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {below, layer, above}, resumed,
                                           nullptr, WorkingImageCache::OutDepth::Eight,
                                           Space::sRGB, &r));
    QVERIFY(WorkingImageCache::renderStack(photo, base, {below, layer, above}, cold));
    QCOMPARE(resumed, cold);
    QVERIFY(resumed != first);
}

/* A prefix captured under a layer that has since gone (undo, a reorder) has been healed;
   a stack with no layer must not start from one, nor the reverse. */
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
    r.prefix = r.outPrefix;                         // now one with no heals run
    QVERIFY(!r.prefix->retouched);
    QCOMPARE(run(layer, &r), run(layer, nullptr));
    QVERIFY(r.outPrefix->retouched);                // and the next tick skips them
}

void TstLayers::healsRunOnceUnderTheFirstLayer()
{
    const WorkingImage photo = makePhoto(80, 60, true);
    const QImage pic = makeLayer(30, 30, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    WorkingImageCache::StackScope layer;
    layer.pixels = rasterOf(src, contentFor(pic), 80, 60);
    int runs = 0;
    auto hook = [&runs](WorkingImage &img) {
        ++runs;
        QVERIFY(!img.retouched && img.sceneReferred);
        std::fill(img.rgb.begin(), img.rgb.end(), 0.0f);
    };
    QImage out;
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {layer, layer}, out, nullptr,
                                           WorkingImageCache::OutDepth::Eight, Space::sRGB,
                                           nullptr, nullptr, hook));
    QCOMPARE(runs, 1);
    QCOMPARE(out.pixelColor(2, 2), QColor(0, 0, 0));        // the photo, blacked out
    QVERIFY(out.pixelColor(50, 30) != QColor(0, 0, 0));     // the layer, untouched
    /* No layer: they run on the finished frame, not here. */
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

    const PixelLayer::Raster r = PixelLayer::draw(&src, c, nullptr, ww, wh, degrees);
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
    const PixelLayer::Raster full = PixelLayer::draw(&src, c, nullptr, 800, 600, 0);
    const PixelLayer::Raster half = PixelLayer::draw(&src, c, nullptr, 400, 300, 0);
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
void TstLayers::cutOutFollowsTheMask()
{
/*
    The mask is in the unturned frame and the picture is not: whichever way the photo is
    turned, each pixel takes the coverage it had before.
*/
    const int W = 7, H = 5;
    QImage flat(W, H, QImage::Format_RGBX64);
    std::vector<float> mask(size_t(W) * H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            /* The pixel says which one it is. */
            flat.setPixelColor(x, y, QColor::fromRgba64(quint16(1000 * (x + 1)),
                                                        quint16(1000 * (y + 1)), 500));
            mask[size_t(y) * W + x] = float(y * W + x) / float(W * H - 1);
        }
    for (int degrees : {0, 90, 180, 270}) {
        const QImage turned = flat.transformed(QTransform().rotate(degrees));
        const QImage cut = PixelLayer::cutOut(turned, mask, W, H, degrees);
        QCOMPARE(cut.size(), turned.size());
        for (int y = 0; y < cut.height(); ++y)
            for (int x = 0; x < cut.width(); ++x) {
                const QRgba64 was = turned.pixelColor(x, y).rgba64();
                const QRgba64 now = cut.pixelColor(x, y).rgba64();
                const int sx = was.red() / 1000 - 1, sy = was.green() / 1000 - 1;
                const float v = mask[size_t(sy) * W + sx];
                if (v < 1.0f / 512.0f) { QCOMPARE(now.alpha(), quint16(0)); continue; }
                QVERIFY(std::abs(int(now.alpha()) - int(v * 65535.0f + 0.5f)) <= 1);
                QCOMPARE(now.red(), was.red());
                QCOMPARE(now.green(), was.green());
            }
    }
    /* A mask of another size is refused, not read past its end. */
    QVERIFY(PixelLayer::cutOut(flat, mask, H, W, 0).isNull());
    QVERIFY(PixelLayer::cutOut(flat, mask, W, H, 90).isNull());

    /* Too faint to show, and over full. */
    std::vector<float> odd(size_t(W) * H, 0.001f);
    odd[0] = 1.5f;
    const QImage cut = PixelLayer::cutOut(flat, odd, W, H, 0);
    QCOMPARE(cut.pixelColor(0, 0).rgba64().alpha(), quint16(65535));
    QCOMPARE(cut.pixelColor(1, 0).rgba64().alpha(), quint16(0));
}

void TstLayers::windowMatchesTheWhole()
{
    const QImage pic = makeLayer(90, 70);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    c.cx = 0.4; c.cy = 0.5; c.size = 0.6; c.rotation = -33.0;
    const PixelLayer::Raster all = PixelLayer::draw(&src, c, nullptr, 200, 150, 90);
    const QRect win(60, 40, 50, 45);
    const PixelLayer::Raster part = PixelLayer::draw(&src, c, nullptr, 200, 150, 90, win);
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

/* ---- The strokes ---- */

/* On a layer at 1:1 the eraser is the mask brush's coverage taken out of its pixels, one
   stroke over another: what it did when it was kept as a map. */
void TstLayers::eraserDrawsAsMaskBrushesDo()
{
    const QImage pic = makeLayer(120, 90, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentOverAll(pic);
    const PixelLayer::Raster bare = PixelLayer::draw(&src, c, nullptr, 120, 90, 0);
    QJsonArray mask;
    QList<QJsonObject> all;
    for (int k = 0; k < 9; ++k) {
        QJsonObject s = someStroke(k);
        all << s;
        s.insert("erase", k % 4 == 3);
        mask.append(s);
    }
    c.strokes = recipe(all);
    const PixelLayer::Raster drawn = PixelLayer::draw(&src, c, nullptr, 120, 90, 0);
    std::vector<float> erased(120 * 90, 0.0f), scratch;
    BrushStamp::rasterize(mask, erased.data(), scratch, 120, 90, 0);
    QCOMPARE(drawn.px.size(), bare.px.size());
    double worst = 0;
    int touched = 0;
    for (int y = 0; y < bare.h; ++y)
        for (int x = 0; x < bare.w; ++x) {
            const int lx = x + bare.x, ly = y + bare.y;
            const double m = erased[size_t(ly) * 120 + size_t(lx)];
            touched += m > 0.01;
            for (int k = 0; k < 4; ++k) {
                const size_t i = (size_t(y) * bare.w + x) * 4 + size_t(k);
                worst = qMax(worst, std::abs(bare.px[i] * (1.0 - m) - drawn.px[i]));
            }
        }
    QVERIFY(touched > 2000);
    /* Each stroke rounds to one of 65535; a level of an 8-bit display is 257. */
    QVERIFY2(worst <= 9.0, qPrintable(QString::number(worst)));
}

void TstLayers::strokesFollowTheirOrder()
{
    const QImage pic = makeLayer(80, 80, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentOverAll(pic);
    const QJsonObject erase = stroke(40, 0, 100, false, {0.5, 0.5});
    const QJsonObject restore = stroke(40, 0, 100, true, {0.5, 0.5});
    const size_t mid = (size_t(40) * 80 + 40) * 4 + 3;
    auto alpha = [&](const QList<QJsonObject> &strokes) {
        c.strokes = recipe(strokes);
        return int(PixelLayer::draw(&src, c, nullptr, 80, 80, 0).px[mid]);
    };
    QCOMPARE(alpha({erase}), 0);
    QCOMPARE(alpha({restore}), 65535);
    QCOMPARE(alpha({erase, restore}), 65535);
    QCOMPARE(alpha({restore, erase}), 0);
    QCOMPARE(alpha({erase, restore, erase}), 0);
    /* Half the flow takes half of what is there, each time. */
    const QJsonObject half = stroke(40, 0, 50, false, {0.5, 0.5});
    QVERIFY(std::abs(alpha({half}) - 32768) <= 1);
    QVERIFY(std::abs(alpha({half, half}) - 16384) <= 1);
}

/* The ticks of a drag start from what is remembered of the one before. */
void TstLayers::aDragDrawsWhatAColdRenderDoes()
{
    const QImage pic = makeLayer(200, 150, false);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    c.size = 0.8;
    c.rotation = 14.0;
    const LayerStrokes::List packed =
        LayerStrokes::FromJson(recipe({someStroke(20), someStroke(23)}));
    for (bool withOlder : {false, true}) {
        const LayerStrokes::List *older = withOlder ? &packed : nullptr;
        c.strokeAsset = older ? "older" : "";
        QList<QJsonObject> done;
        for (int k = 0; k < 6; ++k) {
            /* Erased, painted, blurred and brought back in turn, partly past the edge. */
            const QJsonObject whole = k % 3 == 1 ? painted(someStroke(k), 0xff3060c0u + k)
                                    : k % 3 == 2 ? blurred(someStroke(k), 0.4 * k)
                                                 : someStroke(k);
            const QJsonArray pts = whole.value("pts").toArray();
            for (int n = 2; n <= pts.size(); n += 4) {
                QJsonObject part = whole;
                QJsonArray some;
                for (int i = 0; i < n; ++i) some.append(pts.at(i));
                part.insert("pts", some);
                c.strokes = recipe(done + QList<QJsonObject>{part});
                const auto warm = PixelLayer::drawShared(&src, c, older, 300, 220, 0);
                /* The same pixels in a Source of their own: nothing is remembered. */
                const PixelLayer::Source again(LayerAssets::ToBitmap(pic));
                QCOMPARE(warm->px, PixelLayer::draw(&again, c, older, 300, 220, 0).px);
                QVERIFY(PixelLayer::drawShared(&src, c, older, 300, 220, 0) == warm);
            }
            done << whole;
        }
    }
}

/* The Detail patch draws a part of the frame at full size. */
void TstLayers::strokesInAWindowMatchTheWhole()
{
    const QImage pic = makeLayer(300, 200, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    c.size = 0.7;
    c.rotation = -21.0;
    QList<QJsonObject> all;
    for (int k = 0; k < 9; ++k)
        all << (k % 3 == 1 ? painted(someStroke(k), 0xff3060c0u + k)
                : k % 3 == 2 ? blurred(someStroke(k), 0.3 * k) : someStroke(k));
    c.strokes = recipe(all);
    for (int degrees : {0, 90, 180, 270}) {
        const PixelLayer::Raster whole =
            PixelLayer::draw(&src, c, nullptr, 400, 300, degrees);
        const QRect window(130, 90, 150, 120);
        const PixelLayer::Raster part =
            PixelLayer::draw(&src, c, nullptr, 400, 300, degrees, window);
        QVERIFY(!part.isEmpty());
        /* What a blur drew round the window is not looked at. */
        int worst = 0;
        for (int y = 0; y < window.height(); ++y)
            for (int x = 0; x < window.width(); ++x) {
                const std::array<int, 4> a = pixelAt(part, x, y);
                const std::array<int, 4> b = pixelAt(whole, x + window.x(), y + window.y());
                for (size_t k = 0; k < 4; ++k) worst = qMax(worst, std::abs(a[k] - b[k]));
            }
        QVERIFY2(worst <= 32, qPrintable(QString("%1 at %2").arg(worst).arg(degrees)));
    }
}

void TstLayers::packedStrokesDrawTheSame()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("IMG_1.NEF");
    const QImage pic = makeLayer(120, 90, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(10, 10), 1.0, 200, 150);
    QList<QJsonObject> all;
    for (int k = 0; k < 40; ++k) all << someStroke(k);
    all[5].insert("pts", QJsonArray{-0.25, 1.75, 0.1, -3.5});        // outside the layer
    for (int k : {2, 7, 11, 30}) all[k] = painted(all[k], 0xff204060u + k);
    for (int k : {9, 24, 25, 33}) all[k] = blurred(all[k], 0.1 * k);
    c.strokes = recipe(all);
    const PixelLayer::Raster drawn = PixelLayer::draw(&src, c, nullptr, 200, 150, 0);

    const LayerStrokes::List list = LayerStrokes::FromJson(c.strokes);
    QCOMPARE(int(list.size()), 40);
    QString err;
    const QString id = LayerAssets::AddStrokes(photo, list, &err);
    QVERIFY2(!id.isEmpty(), qPrintable(err));
    LayerAssets::ClearCache();
    QVERIFY(!LayerAssets::IsLoaded(photo, id));
    const auto back = LayerAssets::Strokes(photo, id, &err);
    QVERIFY2(back, qPrintable(err));
    QVERIFY(LayerAssets::IsLoaded(photo, id));
    QVERIFY(*back == list);

    /* What it is for: strokes as a hand draws them, a point every 2 pixels or so on a
       screen 1500 wide, take a fraction of the room. */
    QList<QJsonObject> drawnByHand;
    for (int k = 0; k < 20; ++k) {
        QList<double> pts;
        for (int i = 0; i < 200; ++i)
            pts << 0.1 + 0.03 * k + 0.0011 * i + 0.0002 * std::sin(i * 1.3)
                << 0.5 + 0.2 * std::sin(k + i * 0.01) + 0.0002 * std::cos(i * 2.1);
        drawnByHand << stroke(4, 40, 100, false, pts);
    }
    const QString json = recipe(drawnByHand);
    const qsizetype room = LayerStrokes::Pack(LayerStrokes::FromJson(json)).size();
    qInfo("4000 points: %lld bytes as JSON, %lld packed", qlonglong(json.size()),
          qlonglong(room));
    QVERIFY(room * 4 < json.size());

    PixelContent packed = c;
    packed.strokes.clear();
    packed.strokeAsset = id;
    QCOMPARE(PixelLayer::draw(&src, packed, back.get(), 200, 150, 0).px, drawn.px);
    /* And with only the first of them packed. */
    const LayerStrokes::List first(list.begin(), list.begin() + 25);
    packed.strokes = recipe(all.mid(25));
    packed.strokeAsset = "first";
    QCOMPARE(PixelLayer::draw(&src, packed, &first, 200, 150, 0).px, drawn.px);
}

/* Paint, erase and restore in one list: what is painted later goes on what was erased
   before, and Restore brings back everything that was ever put on, paint too. */
void TstLayers::paintGoesOnInOrder()
{
    const QRgb red = qRgb(200, 30, 40), blue = qRgb(20, 60, 220);
    quint16 r[3], b[3];
    LayerStrokes::InLayer(red, r);
    LayerStrokes::InLayer(blue, b);
    PixelContent c = paintLayer(80, 80);
    const QJsonObject erase = stroke(40, 0, 100, false, {0.5, 0.5});
    const QJsonObject restore = stroke(40, 0, 100, true, {0.5, 0.5});
    auto at = [&](const QList<QJsonObject> &strokes) {
        c.strokes = recipe(strokes);
        return pixelAt(PixelLayer::draw(nullptr, c, nullptr, 80, 80, 0), 40, 40);
    };
    const std::array<int, 4> isRed{r[0], r[1], r[2], 65535}, isBlue{b[0], b[1], b[2], 65535};
    const std::array<int, 4> none{};
    const QJsonObject onRed = painted(erase, red), onBlue = painted(erase, blue);
    QCOMPARE(at({erase}), none);
    QCOMPARE(at({onRed}), isRed);
    QCOMPARE(at({onRed, onBlue}), isBlue);
    QCOMPARE(at({onRed, erase}), none);
    QCOMPARE(at({onRed, erase, onBlue}), isBlue);
    QCOMPARE(at({onRed, erase, restore}), isRed);
    QCOMPARE(at({onRed, onBlue, erase, restore}), isBlue);
    QCOMPARE(at({onRed, erase, restore, erase, onBlue, erase, restore}), isBlue);
    /* Half the flow covers half, and half of what is left the next time. */
    QJsonObject thin = onRed;
    thin.insert("flow", 50.0);
    QVERIFY(std::abs(at({thin})[3] - 32768) <= 1);
    QVERIFY(std::abs(at({thin, thin})[3] - 49152) <= 1);
    /* Never more color than coverage, which is all premultiplied can mean. */
    c.strokes = recipe({painted(someStroke(1), qRgb(255, 255, 255)),
                        someStroke(1), painted(someStroke(2), qRgb(255, 0, 255))});
    const PixelLayer::Raster soft = PixelLayer::draw(nullptr, c, nullptr, 80, 80, 0);
    QVERIFY(!soft.isEmpty());
    for (size_t i = 0; i < soft.px.size(); i += 4)
        for (size_t k = 0; k < 3; ++k) QVERIFY(soft.px[i + k] <= soft.px[i + 3]);
}

void TstLayers::paintComesOutAsPicked_data()
{
    opaqueLayerComesOutAsPasted_data();
}

/* The color in the swatch is the color on the photo, whatever the photo's tone mapping,
   and in every space Winnow writes. It is also the color a pasted picture gets. */
void TstLayers::paintComesOutAsPicked()
{
    QFETCH(int, view);
    QFETCH(bool, scene);
    const WorkingImage photo = makePhoto(40, 40, scene);
    EditParams base;
    base.exposure = 1.0f;                       // must not reach the paint
    base.viewTransform = view;
    PixelContent c = paintLayer(40, 40);
    for (QRgb color : {qRgb(0, 0, 0), qRgb(255, 255, 255), qRgb(128, 128, 128),
                       qRgb(255, 0, 0), qRgb(0, 255, 0), qRgb(0, 0, 255),
                       qRgb(17, 34, 51), qRgb(230, 180, 150), qRgb(60, 90, 40),
                       qRgb(1, 2, 3), qRgb(250, 251, 252)}) {
        quint16 px[3];
        LayerStrokes::InLayer(color, px);
        QImage one(1, 1, QImage::Format_RGB888);
        one.setPixel(0, 0, color);
        one.setColorSpace(QColorSpace(QColorSpace::SRgb));
        const PixelLayer::Bitmap pasted = LayerAssets::ToBitmap(one);
        for (size_t k = 0; k < 3; ++k)
            QVERIFY2(std::abs(int(px[k]) - int(pasted.px[k])) <= 40,
                     qPrintable(QString("%1: %2 or %3").arg(QColor(color).name())
                                    .arg(px[k]).arg(pasted.px[k])));

        c.strokes = recipe({painted(stroke(200, 0, 100, false, {0.5, 0.5}), color)});
        WorkingImageCache::StackScope layer;
        layer.pixels = PixelLayer::drawShared(nullptr, c, nullptr, 40, 40, 0);
        for (Space space : {Space::sRGB, Space::DisplayP3, Space::AdobeRGB,
                            Space::Rec2020}) {
            QImage out;
            QVERIFY(WorkingImageCache::renderStack(photo, base, {layer}, out, nullptr,
                                                   WorkingImageCache::OutDepth::Eight,
                                                   space));
            out.setColorSpace(OutputTransform::ColorSpaceOf(space));
            QImage want(40, 40, QImage::Format_RGB888);
            want.fill(QColor(color));
            want.setColorSpace(QColorSpace(QColorSpace::SRgb));
            want = want.convertedToColorSpace(out.colorSpace(), QImage::Format_RGB888);
            const double d = worstShown(out.convertToFormat(QImage::Format_RGB888), want);
            QVERIFY2(d <= 1.0, qPrintable(QString("%1 in space %2: %3")
                                              .arg(QColor(color).name()).arg(int(space))
                                              .arg(d)));
        }
    }
}

/* A layer copied from the photo has some of the photo's output steps still to come, and
   what is painted on it none. */
void TstLayers::paintOnACopyIsMarkedAsPaint()
{
    const int W = 120, H = 80;
    WorkingImage photo = makePhoto(W, H, true);
    photo.look = monochromeLook();              // would take the color out of the paint
    const EditParams base;
    QImage picture, plain, out;
    QVERIFY(WorkingImageCache::renderStack(photo, base, {}, picture, nullptr,
                                           WorkingImageCache::OutDepth::Sixteen,
                                           Space::Layer));
    QVERIFY(WorkingImageCache::renderStack(photo, base, {}, plain));
    picture.setColorSpace(OutputTransform::ColorSpaceOf(Space::Layer));
    const PixelLayer::Source src(LayerAssets::ToBitmap(picture));
    PixelContent c = contentOverAll(picture);
    c.fromPhoto = true;
    const QColor color(210, 40, 60);
    const QJsonObject spot = stroke(40, 0, 100, false, {0.5, 0.5});
    WorkingImageCache::StackScope layer;
    auto render = [&](const QList<QJsonObject> &strokes) {
        c.strokes = recipe(strokes);
        layer.pixels = PixelLayer::drawShared(&src, c, nullptr, W, H, 0);
        return WorkingImageCache::renderStack(photo, base, {layer}, out);
    };
    auto off = [](const QColor &a, const QColor &b) {
        return qMax(qMax(std::abs(a.red() - b.red()), std::abs(a.green() - b.green())),
                    std::abs(a.blue() - b.blue()));
    };
    QVERIFY(render({painted(spot, color.rgb())}));
    QVERIFY(!layer.pixels->painted.empty());
    QVERIFY2(off(out.pixelColor(W / 2, H / 2), color) <= 1,
             qPrintable(out.pixelColor(W / 2, H / 2).name()));
    for (const QPoint &p : {QPoint(3, 3), QPoint(W - 4, 5), QPoint(4, H - 4)})
        QVERIFY(off(out.pixelColor(p), plain.pixelColor(p)) <= 1);
    /* Erased, the photo below shows; brought back, the paint is there again. */
    QVERIFY(render({painted(spot, color.rgb()), spot}));
    QVERIFY(off(out.pixelColor(W / 2, H / 2), plain.pixelColor(W / 2, H / 2)) <= 1);
    QJsonObject back = spot;
    back.insert("do", "restore");
    QVERIFY(render({painted(spot, color.rgb()), spot, back}));
    QVERIFY(off(out.pixelColor(W / 2, H / 2), color) <= 1);
    /* Without paint nothing more is kept. */
    QVERIFY(render({spot}));
    QVERIFY(layer.pixels->painted.empty());
}

/* Paint is not held to the pixels of the layer it is on, only to the photo. */
void TstLayers::paintGoesPastTheEdge()
{
    const QImage pic = makeLayer(40, 40, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(80, 55), 1.0, 200, 150);
    const PixelLayer::Raster bare = PixelLayer::draw(&src, c, nullptr, 200, 150, 0);
    c.strokes = recipe({painted(stroke(20, 0, 100, false, {-0.5, 0.5, 1.5, 0.5}),
                                qRgb(255, 255, 255))});
    const PixelLayer::Raster drawn = PixelLayer::draw(&src, c, nullptr, 200, 150, 0);
    QVERIFY(drawn.w > bare.w);
    QCOMPARE(pixelAt(drawn, 62, 75)[3], 65535);
    QCOMPARE(pixelAt(drawn, 137, 75)[3], 65535);
    QCOMPARE(pixelAt(drawn, 62, 60)[3], 0);
    QCOMPARE(pixelAt(drawn, 84, 60), pixelAt(bare, 84, 60));        // its own pixels
    /* Off the frame altogether: nothing to draw, and nothing drawn. */
    PixelContent off = paintLayer(200, 150);
    off.strokes = recipe({painted(stroke(4, 0, 100, false, {1.4, 1.4}), qRgb(9, 9, 9))});
    QVERIFY(PixelLayer::draw(nullptr, off, nullptr, 200, 150, 0).isEmpty());
    /* A stored picture that cannot be found is not a paint layer. */
    QVERIFY(PixelLayer::draw(nullptr, c, nullptr, 200, 150, 0).isEmpty());
}

/* A Blur stroke over an even layer: its edge comes out as the Gaussian of a step, its
   color stays, and it reaches past its own pixels. At every size of render alike. */
void TstLayers::blurIsAGaussian()
{
    QImage pic(200, 200, QImage::Format_RGBA64);
    pic.fill(QColor(200, 90, 30));
    pic.setColorSpace(QColorSpace(QColorSpace::SRgb));
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(100, 100), 1.0, 400, 400);
    const PixelLayer::Raster bare = PixelLayer::draw(&src, c, nullptr, 400, 400, 0);
    const std::array<int, 4> flat = pixelAt(bare, 200, 200);
    QCOMPARE(flat[3], 65535);
    for (int frame : {400, 200}) {
        const double scale = frame / 400.0;
        for (double sigma : {1.5, 4.0, 9.0, 16.0, 30.0}) {        // pixels at full size
            c.strokes = recipe({blurred(stroke(300, 0, 100, false, {0.5, 0.5}),
                                        sigma / 2.0)});
            const PixelLayer::Raster r =
                PixelLayer::draw(&src, c, nullptr, frame, frame, 0);
            double off = 0.0, tint = 0.0;
            for (int x = 0; x < frame; ++x) {
                const std::array<int, 4> v = pixelAt(r, x, frame / 2);
                /* The kernel is summed over whole pixels, each as wide as it is: that
                   much narrower than the curve itself, which shows in a small render. */
                const double wide = std::sqrt(2.0 * (sigma * sigma -
                                                     1.0 / (12.0 * scale * scale)));
                auto step = [&](double edge) {
                    return std::erf(((x + 0.5) / scale - edge) / wide);
                };
                const double want = 0.5 * (step(100) - step(300)) * std::erf(100 / wide);
                off = qMax(off, std::abs(v[3] / 65535.0 - want));
                for (size_t k = 0; k < 3; ++k)
                    tint = qMax(tint, std::abs(v[k] / 65535.0 -
                                               v[3] / 65535.0 * flat[k] / 65535.0));
            }
            QVERIFY2(off < 0.012, qPrintable(QString("sigma %1 at %2: %3")
                                                 .arg(sigma).arg(frame).arg(off)));
            QVERIFY2(tint < 0.0002, qPrintable(QString::number(tint)));
        }
    }
    /* Only where the brush went. */
    c.strokes = recipe({blurred(stroke(10, 0, 100, false, {0.0, 0.5}), 3.0)});
    const PixelLayer::Raster spot = PixelLayer::draw(&src, c, nullptr, 400, 400, 0);
    QVERIFY(pixelAt(spot, 100, 200)[3] < 40000);
    QCOMPARE(pixelAt(spot, 100, 260), pixelAt(bare, 100, 260));
    QCOMPARE(pixelAt(spot, 250, 200), flat);
    /* On nothing at all it does nothing. */
    QCOMPARE(pixelAt(spot, 60, 200)[3], 0);
}

/* The frame's edge, or the Detail patch's, is not the layer's: what goes on outside it
   counts. */
void TstLayers::blurSeesPastTheFrame()
{
    const QImage pic = makeLayer(300, 200, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(-80, -60), 1.0, 120, 90);
    /* Twice over the same place reaches further than once. */
    const QJsonObject all = blurred(stroke(300, 0, 100, false, {0.5, 0.5}), 3.0);
    c.strokes = recipe({all, all});
    const PixelLayer::Raster r = PixelLayer::draw(&src, c, nullptr, 120, 90, 0);
    for (int x : {0, 60, 119})
        for (int y : {0, 45, 89}) QVERIFY(pixelAt(r, x, y)[3] >= 65500);
    const QRect window(30, 20, 40, 40);
    const PixelLayer::Raster part = PixelLayer::draw(&src, c, nullptr, 120, 90, 0, window);
    int worst = 0;
    for (int y = 0; y < window.height(); ++y)
        for (int x = 0; x < window.width(); ++x)
            for (size_t k = 0; k < 4; ++k)
                worst = qMax(worst, std::abs(
                    pixelAt(part, x, y)[k] -
                    pixelAt(r, x + window.x(), y + window.y())[k]));
    QVERIFY2(worst < 257, qPrintable(QString::number(worst)));      // an 8-bit level
}

/* Blur takes its turn like the others, and Restore gives back the softened picture. */
void TstLayers::blurGoesOnInOrder()
{
    const QImage pic = makeLayer(120, 120, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(0, 0), 1.0, 120, 120);
    const QJsonObject hole = stroke(30, 0, 100, false, {0.5, 0.5});
    const QJsonObject soft = blurred(stroke(80, 0, 100, false, {0.5, 0.5}), 2.5);
    auto drawn = [&](const QList<QJsonObject> &strokes) {
        c.strokes = recipe(strokes);
        return PixelLayer::draw(&src, c, nullptr, 120, 120, 0);
    };
    const int rim = 60 + 18 + 1;                                // just off the hole
    QVERIFY(pixelAt(drawn({hole, soft}), rim, 60)[3] < 50000);  // softened with it
    QCOMPARE(pixelAt(drawn({soft, hole}), rim, 60)[3], 65535);  // cut out afterward
    QCOMPARE(pixelAt(drawn({soft, hole}), 60, 60)[3], 0);
    const QJsonObject back = stroke(60, 0, 100, true, {0.5, 0.5});
    const PixelLayer::Raster a = drawn({soft, hole, back}), b = drawn({soft});
    QCOMPARE(QSize(a.w, a.h), QSize(b.w, b.h));
    QCOMPARE(a.px, b.px);
    /* On a copy of the photo the share that is paint is softened with the rest. */
    c.fromPhoto = true;
    const PixelLayer::Raster mixed = drawn({painted(hole, qRgb(250, 20, 20)), soft});
    QCOMPARE(mixed.painted.size() * 4, mixed.px.size());
    const size_t at = size_t(60 - mixed.y) * mixed.w + size_t(rim - mixed.x);
    QVERIFY(mixed.painted[at] > 5000 && mixed.painted[at] < 60000);
    QVERIFY(mixed.px[at * 4 + 3] >= 65500);
}

void TstLayers::damagedStrokesAreRefused()
{
    LayerStrokes::List list = LayerStrokes::FromJson(recipe({someStroke(1), someStroke(2)}));
    const QByteArray good = LayerStrokes::Pack(list);
    LayerStrokes::List out;
    QString err;
    QVERIFY(LayerStrokes::Unpack(good, out, &err));
    QVERIFY(out == list);
    /* A painted one that was turned keeps that, in the recipe as well. The others are packed
       as they were before there was a turn, to the byte. */
    LayerStrokes::List turned =
        LayerStrokes::FromJson(recipe({painted(someStroke(1), qRgb(9, 90, 200)),
                                       someStroke(2)}));
    const QByteArray upright = LayerStrokes::Pack(turned);
    QCOMPARE(int(qUncompress(upright)[0]), 1);
    turned[0].turn = -12.25;
    QVERIFY(LayerStrokes::Unpack(LayerStrokes::Pack(turned), out, &err));
    QVERIFY(out == turned);
    QVERIFY(LayerStrokes::FromJson(LayerStrokes::ToJson(LayerStrokes::ToArray(turned))) ==
            turned);
    turned[0].turn = 0.0;
    QCOMPARE(LayerStrokes::Pack(turned), upright);
    auto refused = [&out](const QByteArray &raw) {
        QString why;
        return !LayerStrokes::Unpack(qCompress(raw), out, &why) && !why.isEmpty() &&
               out.empty();
    };
    const QByteArray raw = qUncompress(good);
    QVERIFY(refused(QByteArray()));
    QVERIFY(refused(raw.left(raw.size() - 3)));
    QByteArray newer = raw;
    newer[0] = 9;                                   // a later packing
    QVERIFY(refused(newer));
    newer = raw;
    newer[5] = 77;                                  // a tool this build does not have
    QVERIFY(refused(newer));
}

/* What packing leaves in the recipe: the strokes made since, and nothing when the recipe
   does not begin with what was packed. */
void TstLayers::packedStrokesLeaveTheRecipe()
{
    const QJsonObject a = someStroke(0), b = someStroke(1), d = someStroke(2);
    QString rest = "untouched";
    QVERIFY(!LayerStrokes::Without(recipe({a}), recipe({a, b}), &rest));
    QVERIFY(!LayerStrokes::Without(recipe({b, a}), recipe({a}), &rest));
    QVERIFY(!LayerStrokes::Without(QString(), recipe({a}), &rest));
    QVERIFY(!LayerStrokes::Without(recipe({a}), QString(), &rest));
    QCOMPARE(rest, QString("untouched"));
    QVERIFY(LayerStrokes::Without(recipe({a, b}), recipe({a, b}), &rest));
    QVERIFY(rest.isEmpty());
    QVERIFY(LayerStrokes::Without(recipe({a, b, d}), recipe({a}), &rest));
    QCOMPARE(rest, recipe({b, d}));
    /* As it is after the sidecar: text in, the same text out. */
    QCOMPARE(LayerStrokes::ToJson(LayerStrokes::ArrayOf(recipe({a, b}))), recipe({a, b}));
}

void TstLayers::restoreBringsPixelsBack()
{
    const QImage pic = makeLayer(80, 80, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    PixelLayer::place(c, QPointF(0, 0), 1.0, 80, 80);
    const PixelLayer::Raster before = PixelLayer::draw(&src, c, nullptr, 80, 80, 0);
    c.strokes = recipe({stroke(40, 0, 100, false, {0.5, 0.5})});
    const PixelLayer::Raster erased = PixelLayer::draw(&src, c, nullptr, 80, 80, 0);
    const size_t mid = (size_t(40) * 80 + 40) * 4;
    QCOMPARE(int(erased.px[mid + 3]), 0);
    QCOMPARE(int(erased.px[3]), 65535);                     // the corner is untouched
    c.strokes = recipe({stroke(40, 0, 100, false, {0.5, 0.5}),
                        stroke(60, 0, 100, true, {0.5, 0.5})});
    QCOMPARE(PixelLayer::draw(&src, c, nullptr, 80, 80, 0).px, before.px);
}

void TstLayers::eraserMovesWithTheLayer()
{
    const QImage pic = makeLayer(60, 40, true);
    const PixelLayer::Source src(LayerAssets::ToBitmap(pic));
    PixelContent c = contentFor(pic);
    c.strokes = recipe({stroke(30, 20, 100, false, {0.3, 0.4, 0.6, 0.5})});
    PixelLayer::place(c, QPointF(5, 5), 1.0, 200, 150);
    const PixelLayer::Raster a = PixelLayer::draw(&src, c, nullptr, 200, 150, 0);
    PixelLayer::place(c, QPointF(105, 85), 1.0, 200, 150);
    const PixelLayer::Raster b = PixelLayer::draw(&src, c, nullptr, 200, 150, 0);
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
    l.pixels.strokes = R"({"strokes":[{"do":"erase","pts":[0.1,0.2],"size":4}]})";
    l.pixels.strokeAsset = "4567";
    l.pixels.source = "heron_0412.NEF";
    l.pixels.fromPhoto = true;
    l.params.exposure = -0.65f;                 // a layer has adjustments of its own
    l.showCurves = false;
    return s;
}
}

void TstLayers::paintLayerRoundTrip()
{
    EditStack s = stackWithLayer();
    PixelContent &c = s.scopes[1].pixels;
    c = paintLayer(6000, 4000);
    c.strokes = recipe({painted(someStroke(1), qRgb(1, 2, 253))});
    c.paintBox = QRectF(QPointF(0.125, 0.25), QPointF(0.5, 0.875));
    QVERIFY(c.isPaint());
    QStringList issues;
    EditStack t = EditStack::fromBase64(s.toBase64(), nullptr, &issues);
    QVERIFY2(issues.isEmpty(), qPrintable(issues.join('\n')));
    QCOMPARE(t.scopes.size(), 2);
    QVERIFY(t.scopes[1].pixels == c);
    const LayerStrokes::List list = LayerStrokes::FromJson(t.scopes[1].pixels.strokes);
    QCOMPARE(int(list.size()), 1);
    QVERIFY(list[0].what == LayerStrokes::Do::Paint);
    QCOMPARE(list[0].color, qRgb(1, 2, 253));
    QCOMPARE(LayerStrokes::ToJson(LayerStrokes::ToArray(list)), c.strokes);
    /* All its strokes in the file, it is still a layer; with none at all, nothing. */
    c.strokeAsset = "4567";
    c.strokes.clear();
    QCOMPARE(EditStack::fromBase64(s.toBase64()).scopes.size(), 2);
    c.strokeAsset.clear();
    QCOMPARE(EditStack::fromBase64(s.toBase64()).scopes.size(), 1);
}

/* ---- Text and shapes ---- */

void TstLayers::drawingComesOutAsPicked_data()
{
    opaqueLayerComesOutAsPasted_data();
}

/* Like paint, the color picked is the color on the photo. */
void TstLayers::drawingComesOutAsPicked()
{
    QFETCH(int, view);
    QFETCH(bool, scene);
    using LayerDrawing::Kind;
    const WorkingImage photo = makePhoto(40, 40, scene);
    EditParams base;
    base.exposure = 1.0f;                       // must not reach it
    base.viewTransform = view;
    for (QRgb color : {qRgb(0, 0, 0), qRgb(255, 255, 255), qRgb(255, 0, 0),
                       qRgb(17, 34, 51), qRgb(230, 180, 150), qRgb(250, 251, 252)})
        for (Kind kind : {Kind::Rect, Kind::Line}) {
            LayerDrawing::Drawing d = shapeOf(kind);
            d.box = QRectF(-0.5, -0.5, 2, 2);
            d.from = QPointF(-0.5, 0.5);
            d.to = QPointF(1.5, 0.5);
            d.width = kind == Kind::Line ? 3.0 : 0.01;
            (kind == Kind::Line ? d.outline : d.fill) = color;
            WorkingImageCache::StackScope layer;
            layer.pixels = PixelLayer::drawShared(nullptr, drawingLayer(d, 40, 40),
                                                  nullptr, 40, 40, 0);
            for (Space space : {Space::sRGB, Space::DisplayP3, Space::AdobeRGB,
                                Space::Rec2020}) {
                QImage out;
                QVERIFY(WorkingImageCache::renderStack(photo, base, {layer}, out, nullptr,
                                                       WorkingImageCache::OutDepth::Eight,
                                                       space));
                QImage want(40, 40, QImage::Format_RGB888);
                want.fill(QColor(color));
                want.setColorSpace(QColorSpace(QColorSpace::SRgb));
                want = want.convertedToColorSpace(OutputTransform::ColorSpaceOf(space),
                                                  QImage::Format_RGB888);
                const double w =
                    worstShown(out.convertToFormat(QImage::Format_RGB888), want);
                QVERIFY2(w <= 1.0, qPrintable(QString("%1 in space %2: %3")
                                                  .arg(QColor(color).name())
                                                  .arg(int(space)).arg(w)));
            }
        }
}

/* The preview while editing is the export, made smaller. */
void TstLayers::drawingLooksTheSameAtAnySize()
{
    for (const auto &[name, d] : someDrawings()) {
        QVERIFY2(!LayerDrawing::Bounds(d).isEmpty(), qPrintable(name));
        PixelContent c = drawingLayer(d, 6000, 4000);
        c.rotation = 7.0;
        const PixelLayer::Raster big = PixelLayer::draw(nullptr, c, nullptr, 1200, 800, 0);
        const PixelLayer::Raster less = PixelLayer::draw(nullptr, c, nullptr, 300, 200, 0);
        int worst = 0, covered = 0;
        for (int y = 0; y < 200; ++y)
            for (int x = 0; x < 300; ++x)
                for (size_t k = 0; k < 4; ++k) {
                    qint64 sum = 0;
                    for (int j = 0; j < 16; ++j)
                        sum += pixelAt(big, x * 4 + j % 4, y * 4 + j / 4)[k];
                    const int v = pixelAt(less, x, y)[k];
                    worst = qMax(worst, std::abs(int(sum / 16) - v));
                    covered += k == 3 && v == 65535;
                }
        QVERIFY2(covered > 50, qPrintable(name));
        /* Two colors that share a pixel's edge are laid one over the other, so a fine
           outline differs most: a tenth. */
        QVERIFY2(worst < 6600, qPrintable(QString("%1: %2").arg(name).arg(worst)));
    }
}

/* The Detail patch, exactly: nothing may shift by a hair as the view is panned. */
void TstLayers::drawingInAWindowMatchesTheWhole()
{
    for (const auto &[name, d] : someDrawings()) {
        PixelContent c = drawingLayer(d, 900, 600);
        c.rotation = -21.0;
        for (int degrees : {0, 90, 180, 270}) {
            const QRect window(137, 91, 230, 301);
            c.strokes.clear();
            PixelLayer::Raster whole = PixelLayer::draw(nullptr, c, nullptr, 900, 600,
                                                        degrees);
            PixelLayer::Raster part = PixelLayer::draw(nullptr, c, nullptr, 900, 600,
                                                       degrees, window);
            QVERIFY2(!part.isEmpty(), qPrintable(name));
            const int bare = worstInWindow(part, whole, window);
            QVERIFY2(bare <= (d.shaded ? 1 : 0), qPrintable(QString("%1: %2").arg(name).arg(bare)));
            c.strokes = recipe({someStroke(0), painted(someStroke(1), qRgb(9, 90, 200)),
                                blurred(someStroke(2), 0.5), someStroke(3)});
            whole = PixelLayer::draw(nullptr, c, nullptr, 900, 600, degrees);
            part = PixelLayer::draw(nullptr, c, nullptr, 900, 600, degrees, window);
            const int brushed = worstInWindow(part, whole, window);
            QVERIFY2(brushed <= 32, qPrintable(QString("%1: %2").arg(name).arg(brushed)));
        }
    }
}

void TstLayers::drawingIsTheSameOnAnyThreads()
{
    QThreadPool *pool = QThreadPool::globalInstance();
    const int threads = pool->maxThreadCount();
    for (const auto &[name, d] : someDrawings()) {
        QTransform t = QTransform::fromScale(700, 700);
        t.rotate(11);
        const size_t n = size_t(700) * 500 * 4;
        std::vector<quint16> many(n, 0), one(n, 0);
        LayerDrawing::Draw(many.data(), 700, 500, d, t);
        pool->setMaxThreadCount(1);
        LayerDrawing::Draw(one.data(), 700, 500, d, t);
        pool->setMaxThreadCount(threads);
        QVERIFY2(many == one, qPrintable(name));
    }
}

/* The handles, and the part of the raster that is drawn at all, go by Bounds. */
void TstLayers::nothingIsDrawnPastItsBounds()
{
    for (const auto &[name, d] : someDrawings()) {
        const int w = 1000, h = 800;
        std::vector<quint16> px(size_t(w) * h * 4, 0);
        LayerDrawing::Draw(px.data(), w, h, d, QTransform::fromScale(1000, 1000));
        QRect drawn;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (px[(size_t(y) * w + x) * 4 + 3] > 0) drawn |= QRect(x, y, 1, 1);
        const QRectF b = LayerDrawing::Bounds(d);
        const QRectF box(b.topLeft() * 1000, b.size() * 1000);
        QVERIFY2(box.adjusted(-1, -1, 1, 1).contains(QRectF(drawn)), qPrintable(name));
        QVERIFY2(QRectF(drawn).adjusted(-3, -3, 3, 3).contains(box), qPrintable(name));
    }
}

/* Checked against the plain meaning of it: what lies within the width of a letter's edge,
   counted at eight times the size. Qt's own way of drawing one (QPainterPathStroker) is
   more than half a pixel's color wrong where a letter is thinner than its outline. */
void TstLayers::outlineIsAsWideAsAsked()
{
    if (someFont().isEmpty()) QSKIP("no fonts here");
    const int w = 400, h = 260, k = 8;
    LayerDrawing::Drawing d = textOf("Heron, fig\nat dawn", 0.12);
    d.outline = qRgb(0, 0, 0);
    auto coverage = [&d](int w, int h, double scale) {
        std::vector<quint16> px(size_t(w) * h * 4, 0);
        LayerDrawing::Draw(px.data(), w, h, d, QTransform::fromScale(scale, scale));
        std::vector<float> a(size_t(w) * h);
        for (size_t i = 0; i < a.size(); ++i) a[i] = px[i * 4 + 3] / 65535.0f;
        return a;
    };
    const std::vector<float> letters = coverage(w * k, h * k, 400.0 * k);
    cv::Mat outside(h * k, w * k, CV_8U), away;
    for (size_t i = 0; i < letters.size(); ++i) outside.data[i] = letters[i] > 0.5f ? 0 : 1;
    cv::distanceTransform(outside, away, cv::DIST_L2, cv::DIST_MASK_PRECISE);
    d.outlined = true;
    for (double width : {0.0005, 0.002, 0.008, 0.02, 0.06}) {
        d.width = width;
        const std::vector<float> got = coverage(w, h, 400.0);
        double worst = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                int within = 0;
                for (int j = 0; j < k * k; ++j)
                    within += away.at<float>(y * k + j / k, x * k + j % k) <=
                              width * 400 * k + 0.5;
                worst = qMax(worst, std::abs(double(within) / (k * k) -
                                             got[size_t(y) * w + x]));
            }
        /* One thinner than a pixel is a guess in the gaps between letters. */
        const double most = width * 400 < 1.0 ? 0.3 : 0.2;
        QVERIFY2(worst < most, qPrintable(QString("%1: %2").arg(width).arg(worst)));
    }
}

/* Checked against the plain meaning of it, counted at eight times the size: what lies
   within half its width of the curve, and a head as large as a straight arrow's, its
   point on the line's end and the middle of its base on the line. */
void TstLayers::aBentLineIsAsWideAsAsked()
{
    const int side = 210, k = 8;
    const double scale = 200.0;
    for (int heads : {0, 1, 2})
        for (const QPointF &bend : {QPointF(0, 0.05), QPointF(0, -0.5), QPointF(0, 1.2),
                                    QPointF(0.3, -0.3), QPointF(-0.4, 0.5)})
            for (double width : {0.01, 0.025}) {
                LayerDrawing::Drawing d;
                d.kind = LayerDrawing::Kind::Line;
                d.outlined = true;
                d.width = width;
                d.heads = heads;
                d.bend = bend;
                d.from = QPointF(0.2, 0.5 - bend.y() * 0.3);
                d.to = QPointF(0.8, 0.5 - bend.y() * 0.3);
                const LayerDrawing::Bow bow(d);
                QVERIFY(QLineF(bow.at(0.5), LayerDrawing::MiddleOf(d)).length() < 1e-9);

                cv::Mat line(side * k, side * k, CV_8U, cv::Scalar(1)), away;
                cv::Mat head(side * k, side * k, CV_8U, cv::Scalar(0));
                auto at = [&](QPointF p) {                  // in 1/256 of a small pixel
                    return cv::Point(qRound((p.x() * scale * k - 0.5) * 256),
                                     qRound((p.y() * scale * k - 0.5) * 256));
                };
                /* The line up to where its heads begin. */
                double t0 = 0.0, t1 = 1.0;
                auto cut = [&](double &t, double step) {
                    const QPointF tip = bow.at(t);
                    while (QLineF(tip, bow.at(t)).length() < 4.0 * width) t += step;
                    const QPointF u = (tip - bow.at(t)) / (4.0 * width), v(-u.y(), u.x());
                    const std::vector<cv::Point> corners{at(tip),
                        at(bow.at(t) + v * 1.9 * width), at(bow.at(t) - v * 1.9 * width)};
                    cv::fillConvexPoly(head, corners, cv::Scalar(1), cv::LINE_8, 8);
                };
                if (heads > 0) cut(t1, -1e-4);
                if (heads > 1) cut(t0, 1e-4);
                for (int i = 0; i < 2000; ++i)
                    cv::line(line, at(bow.at(t0 + (t1 - t0) * i / 2000)),
                             at(bow.at(t0 + (t1 - t0) * (i + 1) / 2000)), cv::Scalar(0), 1,
                             cv::LINE_8, 8);
                cv::distanceTransform(line, away, cv::DIST_L2, cv::DIST_MASK_PRECISE);

                std::vector<quint16> px(size_t(side) * side * 4, 0);
                LayerDrawing::Draw(px.data(), side, side, d,
                                   QTransform::fromScale(scale, scale));
                double worst = 0.0;
                QPoint where;
                for (int y = 0; y < side; ++y)
                    for (int x = 0; x < side; ++x) {
                        /* An end without a head is cut off square, not round. */
                        const QPointF m((x + 0.5) / scale, (y + 0.5) / scale);
                        const double end = width / 2.0 + 1.5 / scale;
                        if ((heads < 2 && QLineF(m, d.from).length() < end) ||
                            (heads < 1 && QLineF(m, d.to).length() < end))
                            continue;
                        int in = 0;
                        for (int j = 0; j < k * k; ++j)
                            in += head.at<uchar>(y * k + j / k, x * k + j % k) ||
                                  away.at<float>(y * k + j / k, x * k + j % k) <=
                                      width / 2.0 * scale * k;
                        const double off = std::abs(double(in) / (k * k) -
                            px[(size_t(y) * side + x) * 4 + 3] / 65535.0);
                        if (off > worst) { worst = off; where = QPoint(x, y); }
                    }
                QVERIFY2(worst < 0.2, qPrintable(
                    QString("%1 heads, bent %2,%3, %4 wide: %5 at %6,%7").arg(heads)
                        .arg(bend.x()).arg(bend.y()).arg(width).arg(worst).arg(where.x())
                        .arg(where.y())));
            }
}

/* Wherever its middle is dragged, right past an end too, where it doubles back within its
   own width: nothing is missing from it, and a head is joined to it. */
void TstLayers::aBentLineIsOnePiece()
{
    const int side = 240;
    for (int heads : {0, 1, 2})
        for (double width : {0.01, 0.04})
            for (double x = -0.9; x < 0.95; x += 0.1)
                for (double y : {-0.6, -0.2, -0.03, 0.001, 0.0, 0.01, 0.1, 0.4}) {
                    LayerDrawing::Drawing d;
                    d.kind = LayerDrawing::Kind::Line;
                    d.outlined = true;
                    d.width = width;
                    d.heads = heads;
                    d.bend = QPointF(x, y);
                    d.from = QPointF(0.35, 0.55);
                    d.to = QPointF(0.65, 0.45);
                    std::vector<quint16> px(size_t(side) * side * 4, 0);
                    LayerDrawing::Draw(px.data(), side, side, d,
                                       QTransform::fromScale(side, side));
                    cv::Mat solid(side, side, CV_8U), labels;
                    for (int i = 0; i < side * side; ++i)
                        solid.data[i] = px[size_t(i) * 4 + 3] > 20000 ? 255 : 0;
                    const QString what = QString("%1 heads, %2 wide, bent %3,%4")
                                             .arg(heads).arg(width).arg(x).arg(y);
                    QVERIFY2(cv::connectedComponents(solid, labels, 8) == 2,
                             qPrintable(what + ": in pieces"));
                    /* Every place on it is in it, but for the last pixels of an end, and
                       what is under a head: that is straight, and the line is not. */
                    const double last = heads > 0 ? 3.0 * width * side + 1.0 : 3.0;
                    const LayerDrawing::Bow bow(d);
                    for (int i = 0; i <= 400; ++i) {
                        const QPointF p = bow.at(i / 400.0);
                        if (QLineF(p, d.from).length() * side < last ||
                            QLineF(p, d.to).length() * side < last)
                            continue;
                        const QPoint at(int(p.x() * side), int(p.y() * side));
                        if (!QRect(0, 0, side, side).contains(at)) continue;
                        QVERIFY2(px[(size_t(at.y()) * side + at.x()) * 4 + 3] > 50000,
                                 qPrintable(what + QString(": a gap at %1").arg(i)));
                    }
                }
}

/* Dragging the middle of one: straight and nearly straight look alike, and so do any two
   that are bent nearly alike, also where it is no longer than its head. */
void TstLayers::aLineBendsWithoutAJump()
{
    const int w = 120, h = 100;
    auto covered = [&](const LayerDrawing::Drawing &d) {
        std::vector<quint16> px(size_t(w) * h * 4, 0);
        LayerDrawing::Draw(px.data(), w, h, d, QTransform::fromScale(300, 300));
        double sum = 0.0;
        for (size_t i = 3; i < px.size(); i += 4) sum += px[i] / 65535.0;
        return sum;
    };
    for (int heads : {0, 1, 2})
        for (double len : {0.08, 0.2}) {
            LayerDrawing::Drawing d;
            d.kind = LayerDrawing::Kind::Line;
            d.outlined = true;
            d.width = 0.02;                                 // 6 px
            d.heads = heads;
            d.from = QPointF(0.2 - len / 2.0, 0.05);
            d.to = QPointF(0.2 + len / 2.0, 0.05);
            double was = covered(d);
            QVERIFY(was > 5.0);
            for (double bend = 0.0; bend < 1.2; bend += 0.002) {
                d.bend = QPointF(bend / 5.0, bend);
                const double now = covered(d);
                QVERIFY2(std::abs(now - was) < 0.015 * was + 1.0, qPrintable(
                    QString("%1 heads, %2 long, bent %3: %4 after %5").arg(heads).arg(len)
                        .arg(bend).arg(now).arg(was)));
                was = now;
            }
        }
}

void TstLayers::textIsSetAsAsked()
{
    using LayerDrawing::Align;
    if (someFont().isEmpty()) QSKIP("no fonts here");
    LayerDrawing::Drawing d = textOf("HHHH\nH");
    int leftOut = -1;
    QVERIFY(LayerDrawing::MakeLetters(d, &leftOut));
    QCOMPARE(leftOut, 0);
    QCOMPARE(int(d.letters.shapes.size()), 1);              // kept once, placed five times
    QCOMPARE(int(d.letters.places.size()), 5);
    const auto place = [&d](int i) { return d.letters.places[size_t(i)].pos; };
    /* The first line stands on the anchor, and the next is the leading below. */
    QCOMPARE(place(0), QPointF(0, 0));
    QVERIFY(std::abs(place(4).y() - 1.2) < 1e-3);
    QVERIFY(std::abs(place(4).x()) < 1e-3);
    const double step = place(1).x(), wide = step * 4;
    QVERIFY(step > 0.3 && step < 1.5);
    d.leading = 200.0;
    d.align = Align::Right;
    QVERIFY(LayerDrawing::MakeLetters(d));
    QVERIFY(std::abs(place(4).y() - 2.0) < 1e-3);
    QVERIFY(std::abs(place(0).x() + wide) < 2e-3);
    QVERIFY(std::abs(place(4).x() + step) < 2e-3);
    d.align = Align::Center;
    d.spacing = 50.0;
    QVERIFY(LayerDrawing::MakeLetters(d));
    QVERIFY(std::abs(place(1).x() - place(0).x() - step - 0.5) < 2e-3);
    /* Centered as seen: what follows the last letter does not count. */
    QVERIFY(std::abs(place(0).x() + (wide + 1.5) / 2) < 2e-3);
    QVERIFY(std::abs(place(4).x() + step / 2) < 2e-3);
    /* Its outline is outside the letters: as much wider on every side. */
    const QRectF bare = LayerDrawing::Bounds(d);
    d.outlined = true;
    d.width = 0.01;
    QCOMPARE(LayerDrawing::Bounds(d), bare.adjusted(-0.01, -0.01, 0.01, 0.01));

    d.text = "  \n ";                                       // nothing to see, no failure
    QVERIFY(LayerDrawing::MakeLetters(d));
    QVERIFY(LayerDrawing::Bounds(d).isEmpty());
    QVERIFY(PixelLayer::draw(nullptr, drawingLayer(d, 90, 60), nullptr, 90, 60, 0)
                .isEmpty());
#ifdef Q_OS_MAC
    d.text = QString::fromUtf8("a\xF0\x9F\x90\xA6");        // a letter and a bird
    QVERIFY(LayerDrawing::MakeLetters(d, &leftOut));
    QCOMPARE(leftOut, 1);
    QCOMPARE(int(d.letters.places.size()), 1);
#endif
}

/* The letters are in the recipe: without the font it is the same picture, and the words
   cannot be set wrongly in another. */
void TstLayers::textNeedsNoFontToBeDrawn()
{
    if (someFont().isEmpty()) QSKIP("no fonts here");
    LayerDrawing::Drawing d = textOf("Heron");
    const PixelLayer::Raster was =
        PixelLayer::draw(nullptr, drawingLayer(d, 600, 400), nullptr, 600, 400, 0);
    d.font = "No Such Font 0412";
    const PixelContent c = drawingLayer(d, 600, 400);
    const PixelLayer::Raster now = PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0);
    QVERIFY(!was.isEmpty());
    QCOMPARE(now.px, was.px);
    QVERIFY(!LayerDrawing::HasFont(d));
    const size_t letters = d.letters.places.size();
    d.text = "Egret at dusk";
    QVERIFY(!LayerDrawing::MakeLetters(d));
    QCOMPARE(d.letters.places.size(), letters);
}

/* What is brushed on a text is on the layer, not on the letters. */
void TstLayers::strokesStayWhenTheWordsChange()
{
    if (someFont().isEmpty()) QSKIP("no fonts here");
    PixelContent c = drawingLayer(textOf("HHHHHH", 0.3), 600, 400);
    const QJsonObject hole = stroke(20, 0, 100, false, {0.4, 0.3});
    const QJsonObject dab = painted(stroke(10, 0, 100, false, {0.8, 0.9}), qRgb(1, 2, 3));
    c.strokes = recipe({hole, dab});
    for (const char *words : {"HHHHHH", "MMMMMM", "MM"}) {
        c.drawing = LayerDrawing::ToJson(textOf(words, 0.3));
        const PixelLayer::Raster r = PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0);
        QCOMPARE(pixelAt(r, 480, 360)[3], 65535);
        int inside = 0;
        for (int y = 80; y < 160; ++y)
            for (int x = 200; x < 280; ++x)
                inside += std::hypot(x + 0.5 - 240, y + 0.5 - 120) < 55 &&
                          pixelAt(r, x, y)[3] > 0;
        QCOMPARE(inside, 0);
        /* ...and Restore gives back the words as they are now. */
        PixelContent back = c;
        back.strokes = recipe({hole, stroke(40, 0, 100, true, {0.4, 0.3})});
        PixelContent plain = c;
        plain.strokes.clear();
        const PixelLayer::Raster a = PixelLayer::draw(nullptr, back, nullptr, 600, 400, 0);
        const PixelLayer::Raster b = PixelLayer::draw(nullptr, plain, nullptr, 600, 400, 0);
        QCOMPARE(worstInWindow(a, b, QRect(0, 0, 600, 400)), 0);
    }
}

/* A photo stored on its side: the frame the pixels are in is turned, the recipe is not. */
void TstLayers::drawingTurnsWithThePhoto()
{
    for (const auto &[name, d] : someDrawings()) {
        const PixelContent c = drawingLayer(d, 600, 400);
        const PixelLayer::Raster up = PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0);
        for (int degrees : {90, 180, 270}) {
            const bool side = degrees != 180;
            const PixelLayer::Raster turned = PixelLayer::draw(
                nullptr, c, nullptr, side ? 400 : 600, side ? 600 : 400, degrees);
            int worst = 0;
            for (int y = 0; y < 400; ++y)
                for (int x = 0; x < 600; ++x) {
                    /* Turned clockwise by that, the stored frame is upright. */
                    const QPoint p = degrees == 90 ? QPoint(y, 599 - x)
                                   : degrees == 180 ? QPoint(599 - x, 399 - y)
                                                    : QPoint(399 - y, x);
                    worst = qMax(worst, std::abs(pixelAt(up, x, y)[3] -
                                                 pixelAt(turned, p.x(), p.y())[3]));
                }
            QVERIFY2(worst <= 257 * 10, qPrintable(QString("%1 at %2: %3").arg(name)
                                                       .arg(degrees).arg(worst)));
        }
    }
}

void TstLayers::drawingRoundTrip()
{
    for (const auto &[name, d] : someDrawings()) {
        const QString json = LayerDrawing::ToJson(d);
        LayerDrawing::Drawing back;
        QString err;
        QVERIFY2(LayerDrawing::FromJson(json, back, &err), qPrintable(name + err));
        QCOMPARE(LayerDrawing::ToJson(back), json);         // no drift, save after save
        QCOMPARE(LayerDrawing::Bounds(back).toRect(), LayerDrawing::Bounds(d).toRect());

        EditStack s = stackWithLayer();
        PixelContent &c = s.scopes[1].pixels;
        c = drawingLayer(d, 6000, 4000);
        QVERIFY(c.isDrawing() && !c.isPaint());
        QCOMPARE(s.toJson().value("version").toInt(), 6);
        c.strokes = recipe({someStroke(1)});
        QVERIFY(c.isDrawing() && !c.isPaint());
        QStringList issues;
        const EditStack t = EditStack::fromBase64(s.toBase64(), nullptr, &issues);
        QVERIFY2(issues.isEmpty(), qPrintable(issues.join('\n')));
        QCOMPARE(t.scopes.size(), 2);
        QVERIFY(t.scopes[1].pixels == c);
    }
}

/* A sidecar can come from anywhere. What cannot be drawn is refused with a reason, and
   what a newer Winnow wrote stays in the recipe as it is. */
void TstLayers::damagedDrawingsAreRefused()
{
    LayerDrawing::Drawing out;
    auto refused = [&out](const QString &json) {
        QString why;
        return !LayerDrawing::FromJson(json, out, &why) && !why.isEmpty();
    };
    for (const char *bad : {"", "{", "[]", "{}", R"({"type":"rect"})",
                            R"({"type":"rect","box":[0,0,1]})",
                            R"({"type":"rect","box":[0,0,1,1e99]})",
                            R"({"type":"line","from":[0,0],"to":["a",1]})",
                            R"({"type":"line","from":[0,0],"bend":1})",
                            R"({"type":"text","text":"a"})",
                            R"({"type":"text","text":"a","at":[0,0],"letters":"?!"})"})
        QVERIFY2(refused(bad), bad);
    QVERIFY(!refused(R"({"type":"line","from":[0,0],"to":[1,0],"bend":[900,-900]})"));
    QCOMPARE(out.bend, QPointF(LayerDrawing::kMostBend, -LayerDrawing::kMostBend));
    QVERIFY(LayerDrawing::Bounds(out).width() < 20.0);
    QVERIFY(!refused(R"({"type":"line","from":[0,0],"to":[1,0],"bend":[1]})"));
    QVERIFY(out.bend.isNull());                             // straight
    auto letters = [&refused](const QByteArray &bytes) {
        return refused(QString(R"({"type":"text","text":"a","at":[0,0],"letters":"%1"})")
                           .arg(QString::fromLatin1(bytes.toBase64())));
    };
    QVERIFY(letters(QByteArray("\x09\x00\x00", 3)));                 // a later packing
    QVERIFY(letters(QByteArray("\x01\xfe\xff\xff\xff\x0f", 6)));     // two billion letters
    QVERIFY(letters(QByteArray("\x01\x02\x02\x07\x00\x00\x00", 7))); // no such step
    QVERIFY(letters(QByteArray("\x01\x00\x02\x00\x00\x00", 6)));     // a letter not there
    if (!someFont().isEmpty()) {
        const QJsonObject o = QJsonDocument::fromJson(
            LayerDrawing::ToJson(textOf("Heron")).toUtf8()).object();
        const QByteArray good =
            QByteArray::fromBase64(o.value("letters").toString().toLatin1());
        QVERIFY(!letters(good));
        for (int cut = 1; cut < good.size(); cut += 7) QVERIFY(letters(good.left(cut)));
        /* Any one byte wrong: refused or drawn, but never a crash or a hang. */
        std::vector<quint16> px(size_t(60) * 40 * 4);
        for (int i = 1; i < good.size(); ++i) {
            QByteArray other = good;
            other[i] = char(other.at(i) ^ 0x55);
            if (!letters(other))
                LayerDrawing::Draw(px.data(), 60, 40, out, QTransform::fromScale(60, 60));
        }
    }

    EditStack s = stackWithLayer();
    s.scopes[1].pixels = paintLayer(600, 400);
    s.scopes[1].pixels.drawing = R"({"type":"star","points":5})";
    const EditStack t = EditStack::fromBase64(s.toBase64());
    QCOMPARE(t.scopes.size(), 2);
    QCOMPARE(t.scopes[1].pixels.drawing, s.scopes[1].pixels.drawing);
    QString why;
    QVERIFY(!LayerDrawing::Read(t.scopes[1].pixels.drawing, &why) && !why.isEmpty());
    QVERIFY(PixelLayer::draw(nullptr, t.scopes[1].pixels, nullptr, 60, 40, 0).isEmpty());
}

/* Dragged off the photo, or scaled until it is mostly outside it. */
void TstLayers::drawingFarOffTheFrame()
{
    for (const auto &[name, d] : someDrawings()) {
        PixelContent c = drawingLayer(d, 600, 400);
        c.cx = 5.0;
        QVERIFY2(PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0).isEmpty(),
                 qPrintable(name));
        c.cx = 0.5;
        c.size = 60.0;
        const PixelLayer::Raster r = PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0);
        QVERIFY(r.w <= 600 && r.h <= 400);
    }
}

/* Against the formula: a box blurred by a Gaussian, moved, and as strong as asked. */
void TstLayers::shadowIsAsSoftAndFarAsAsked()
{
    LayerDrawing::Drawing d = shapeOf(LayerDrawing::Kind::Rect);
    d.outlined = false;
    d.fill = qRgb(255, 255, 255);
    d.box = QRectF(QPointF(0.4, 0.4), QPointF(0.6, 0.6));
    for (int frame : {1600, 400})
        for (double sigma : {0.0, 0.002, 0.01, 0.022, 0.05}) {
            d = shaded(d, sigma, 0.04);
            const PixelLayer::Raster r = PixelLayer::draw(
                nullptr, drawingLayer(d, 6000, 6000), nullptr, frame, frame, 0);
            const double way = 0.04 / std::sqrt(2.0);
            auto along = [&](double at) {           // how much of it is there, one way
                const double a = at - 0.4 - way, b = at - 0.6 - way;
                if (sigma == 0.0)
                    return std::clamp(a * frame + 0.5, 0.0, 1.0) -
                           std::clamp(b * frame + 0.5, 0.0, 1.0);
                /* A pixel is the mean over its own width. */
                const double wide = std::sqrt(2.0) * sigma;
                double sum = 0.0;
                for (int i = 0; i < 16; ++i) {
                    const double off = ((i + 0.5) / 16.0 - 0.5) / frame;
                    sum += 0.5 * (std::erf((a + off) / wide) - std::erf((b + off) / wide));
                }
                return sum / 16.0;
            };
            double worst = 0.0;
            for (int y = 0; y < frame; ++y)
                for (int x = 0; x < frame; ++x) {
                    const double u = (x + 0.5) / frame, v = (y + 0.5) / frame;
                    if (u > 0.399 && u < 0.601 && v > 0.399 && v < 0.601) continue;
                    const std::array<int, 4> p = pixelAt(r, x, y);
                    QVERIFY(p[0] == 0 && p[1] == 0 && p[2] == 0);           // black
                    worst = qMax(worst, std::abs(p[3] / 65535.0 -
                                                 0.7 * along(u) * along(v)));
                }
            /* The kernel is the curve taken once a pixel. Where it is narrower than one,
               that alone is off by this much. */
            const double most = sigma > 0.0 && sigma * frame < 1.0 ? 0.015 : 0.012;
            QVERIFY2(worst < most, qPrintable(QString("sigma %1 at %2: %3").arg(sigma)
                                                   .arg(frame).arg(worst)));
        }
}

/* ...as the photo is shown: whichever way it is stored, and however it is turned. */
void TstLayers::shadowFallsDownToTheRight()
{
    LayerDrawing::Drawing d = shapeOf(LayerDrawing::Kind::Ellipse);
    d.box = QRectF(QPointF(0.45, 0.28), QPointF(0.55, 0.38));
    d = shaded(d, 0.004, 0.06);
    for (double rotation : {0.0, 90.0, -135.0, 180.0})
        for (int degrees : {0, 90, 180, 270}) {
            PixelContent c = drawingLayer(d, 600, 400);
            c.rotation = rotation;
            const bool side = degrees == 90 || degrees == 270;
            const int w = side ? 400 : 600, h = side ? 600 : 400;
            const PixelLayer::Raster r = PixelLayer::draw(nullptr, c, nullptr, w, h, degrees);
            LayerDrawing::Drawing plain = d;
            plain.shaded = false;
            PixelContent p = c;
            p.drawing = LayerDrawing::ToJson(plain);
            const PixelLayer::Raster bare = PixelLayer::draw(nullptr, p, nullptr, w, h,
                                                             degrees);
            QPointF whole, shadow;
            double n = 0.0, m = 0.0;
            for (int y = 0; y < 400; ++y)
                for (int x = 0; x < 600; ++x) {
                    const QPoint at = degrees == 90 ? QPoint(y, 599 - x)
                                    : degrees == 180 ? QPoint(599 - x, 399 - y)
                                    : degrees == 270 ? QPoint(399 - y, x) : QPoint(x, y);
                    const int was = pixelAt(bare, at.x(), at.y())[3];
                    const int more = pixelAt(r, at.x(), at.y())[3] - was;
                    whole += QPointF(x, y) * was;
                    n += was;
                    shadow += QPointF(x, y) * more;
                    m += more;
                }
            QVERIFY(n > 0.0 && m > 0.0);
            const QPointF way = shadow / m - whole / n;
            QVERIFY2(way.x() > 20.0 && std::abs(way.x() - way.y()) < 1.0,
                     qPrintable(QString("turned %1, stored at %2: %3, %4").arg(rotation)
                                    .arg(degrees).arg(way.x()).arg(way.y())));
        }
}

/* It is under it, and only that: the colors, the handles and what is not there stay. */
void TstLayers::shadowLeavesTheDrawingAlone()
{
    for (const auto &[name, d] : someDrawings()) {
        if (d.shaded) continue;
        const PixelContent c = drawingLayer(d, 600, 400);
        const PixelLayer::Raster bare = PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0);
        PixelContent s = drawingLayer(shaded(d, 0.01, 0.02), 600, 400);
        QCOMPARE(LayerTransform::boxOf(s), LayerTransform::boxOf(c));
        const PixelLayer::Raster with = PixelLayer::draw(nullptr, s, nullptr, 600, 400, 0);
        int more = 0;
        for (int y = 0; y < 400; ++y)
            for (int x = 0; x < 600; ++x) {
                const std::array<int, 4> a = pixelAt(bare, x, y), b = pixelAt(with, x, y);
                QVERIFY(a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] <= b[3]);
                more += b[3] > a[3] + 9000;
            }
        QVERIFY2(more > 100, qPrintable(name));
        LayerDrawing::Drawing none = shaded(d, 0.01, 0.02);
        none.strength = 0.0;
        s.drawing = LayerDrawing::ToJson(none);
        QCOMPARE(PixelLayer::draw(nullptr, s, nullptr, 600, 400, 0).px, bare.px);
    }
}

/* ---- Several on a layer ---- */

/* As the user sees them, on the photo: soft edges, shadows and what lies under them. */
void TstLayers::severalLookAsOnALayerEach()
{
    const LayerDrawing::Items items = someItems();
    QVERIFY(items.size() > 5);
    const QSizeF frame(6000, 4000);
    const int w = 600, h = 400;
    const WorkingImage photo = makePhoto(w, h, true);
    for (double rotation : {0.0, -23.0}) {
        PixelContent c = paintLayer(6000, 4000);
        c.rotation = rotation;
        c.size *= 0.9;
        c.drawing = LayerDrawing::ToJson(items);
        auto layerOf = [&](const PixelContent &p) {
            WorkingImageCache::StackScope s;
            s.pixels = PixelLayer::drawShared(nullptr, p, nullptr, w, h, 0);
            return s;
        };
        std::vector<WorkingImageCache::StackScope> each;
        QRectF box;
        for (const LayerDrawing::Item &i : items) {
            const PixelContent one = LayerItems::alone(c, i, frame);
            each.push_back(layerOf(one));
            box |= LayerTransform::bounds(one, frame);
        }
        QImage together, apart;
        QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {layerOf(c)}, together));
        QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), each, apart));
        const double worst = worstShown(together.convertToFormat(QImage::Format_RGB888),
                                        apart.convertToFormat(QImage::Format_RGB888));
        QVERIFY2(worst <= 3.0, qPrintable(QString("turned %1: %2").arg(rotation).arg(worst)));
        /* The handles go round them all. */
        const QRectF b = LayerTransform::bounds(c, frame);
        QVERIFY2(b.adjusted(-1, -1, 1, 1).contains(box), qPrintable(QString::number(rotation)));
    }
}

/* What was written before there could be several. */
void TstLayers::oneByItselfIsAListOfOne()
{
    for (const auto &[name, d] : someDrawings()) {
        PixelContent c = drawingLayer(d, 600, 400);
        c.rotation = 31.0;
        PixelContent list = c;
        list.drawing = LayerDrawing::ToJson(LayerDrawing::Items{itemOf(d)});
        QVERIFY(list.drawing != c.drawing);
        const auto a = LayerDrawing::ReadItems(c.drawing);
        const auto b = LayerDrawing::ReadItems(list.drawing);
        QVERIFY2(a && b && a->size() == 1 && b->size() == 1, qPrintable(name));
        QCOMPARE((*a)[0].json, (*b)[0].json);
        QCOMPARE(LayerTransform::boxOf(c), LayerTransform::boxOf(list));
        QCOMPARE(PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0).px,
                 PixelLayer::draw(nullptr, list, nullptr, 600, 400, 0).px);
        QCOMPARE(LayerDrawing::HasText(c.drawing), d.kind == LayerDrawing::Kind::Text);
        QCOMPARE(LayerDrawing::HasText(list.drawing), d.kind == LayerDrawing::Kind::Text);
    }
}

void TstLayers::severalInAWindowMatchTheWhole()
{
    PixelContent c = paintLayer(900, 600);
    c.drawing = LayerDrawing::ToJson(someItems());
    c.rotation = -21.0;
    const QRect window(137, 91, 230, 301);
    for (int degrees : {0, 90, 180, 270})
        for (bool brushed : {false, true}) {
            c.strokes = brushed
                ? recipe({someStroke(0), painted(someStroke(1), qRgb(9, 90, 200)),
                          blurred(someStroke(2), 0.5), someStroke(3)})
                : QString();
            const auto whole = PixelLayer::draw(nullptr, c, nullptr, 900, 600, degrees);
            const auto part = PixelLayer::draw(nullptr, c, nullptr, 900, 600, degrees, window);
            QVERIFY(!part.isEmpty());
            /* One shadow over another may each be one off. */
            const int worst = worstInWindow(part, whole, window);
            QVERIFY2(worst <= (brushed ? 40 : 8), qPrintable(QString::number(worst)));
        }
}

/* The others are laid down as they were kept, which must not show. */
void TstLayers::changingOneDrawsWhatAColdRenderDoes()
{
    const LayerDrawing::Items items = someItems();
    PixelContent c = paintLayer(1200, 800);
    for (int k = 0; k < 6; ++k) {
        LayerDrawing::Items now = items;
        const size_t which = size_t(k) % now.size();
        now[which] = itemOf(movedBy(*items[which].drawing, QPointF(0.01 * k, 0.013)), 9.0 * k);
        c.drawing = LayerDrawing::ToJson(now);
        const auto warm = PixelLayer::draw(nullptr, c, nullptr, 1200, 800, 0);
        /* The same recipe by another name for its (absent) strokes: nothing is known of
           it. */
        PixelContent other = c;
        other.strokeAsset = QString("cold%1").arg(k);
        QCOMPARE(warm.px, PixelLayer::draw(nullptr, other, nullptr, 1200, 800, 0).px);
    }
}

/* Out of its layer, changed as if it had it to itself, and back: it looks the same to a
   fraction of a pixel, and is not worn down by being taken out again and again. */
void TstLayers::anObjectGoesInAndOutOfALayer()
{
    const QSizeF frame(8640, 5760);
    auto corners = [&frame](const PixelContent &one) {
        const LayerDrawing::Drawing d = *LayerDrawing::Read(one.drawing);
        const QTransform t = LayerTransform::toPhoto(one, frame);
        const QRectF b = LayerDrawing::Bounds(d);
        return QList<QPointF>{t.map(b.topLeft()), t.map(b.topRight()), t.map(b.bottomRight()),
                              t.map(b.bottomLeft())};
    };
    auto apart = [](const QList<QPointF> &a, const QList<QPointF> &b) {
        double worst = 0.0;
        for (int i = 0; i < a.size(); ++i)
            worst = qMax(worst, QLineF(a.at(i), b.at(i)).length());
        return worst;
    };
    int k = 0;
    for (const auto &[name, d] : someDrawings()) {
        if (LayerDrawing::Bounds(d).isEmpty()) continue;
        ++k;
        PixelContent layer = LayerTransform::freshPaint(frame);
        layer.rotation = 29.0 * k - 170.0;
        layer.size *= 0.4 + 0.25 * k;
        layer.cx += 0.03 * k;
        layer.cy -= 0.02 * k;
        layer.drawing = LayerDrawing::ToJson(LayerDrawing::Items{itemOf(shapeOf(
            LayerDrawing::Kind::Rect), 12.0)});
        layer.strokes = recipe({someStroke(k)});

        /* A new one, drawn as the tools draw it: on a layer as large as the photo. */
        PixelContent one = LayerTransform::freshPaint(frame);
        one.drawing = LayerDrawing::ToJson(d);
        one = LayerTransform::turnedTo(one, 163.0 - 41.0 * k, frame);
        const auto with = LayerItems::put(layer, 1, one, frame);
        QVERIFY2(with, qPrintable(name));
        QCOMPARE(with->strokes, layer.strokes);
        QCOMPARE(with->rotation, layer.rotation);
        auto items = LayerDrawing::ReadItems(with->drawing);
        QCOMPARE(int(items->size()), 2);
        const PixelContent out = LayerItems::alone(*with, (*items)[1], frame);
        QVERIFY(!out.hasStrokes());
        const double off = apart(corners(out), corners(one));
        QVERIFY2(off < 0.1, qPrintable(QString("%1: %2 px").arg(name).arg(off)));

        /* Taken hold of and let go: the recipe is the same, letter for letter. */
        QVERIFY(LayerItems::put(*with, 1, out, frame) == with);

        /* Moved there and back fifty times. */
        PixelContent on = *with;
        for (int n = 0; n < 50; ++n) {
            items = LayerDrawing::ReadItems(on.drawing);
            const QPointF by = n % 2 ? QPointF(-13.7, 8.3) : QPointF(13.7, -8.3);
            const auto next = LayerItems::put(
                on, 1, LayerTransform::moved(LayerItems::alone(on, (*items)[1], frame), by,
                                             false, frame), frame);
            QVERIFY(next && *next != on);
            on = *next;
        }
        items = LayerDrawing::ReadItems(on.drawing);
        const double worn = apart(corners(LayerItems::alone(on, (*items)[1], frame)),
                                  corners(out));
        QVERIFY2(worn < 0.1, qPrintable(QString("%1: %2 px").arg(name).arg(worn)));
        QCOMPARE((*items)[1].turn, (*LayerDrawing::ReadItems(with->drawing))[1].turn);
    }
}

void TstLayers::changingOneLeavesTheOthers()
{
    const QSizeF frame(6000, 4000);
    const LayerDrawing::Items items = someItems();
    PixelContent c = paintLayer(6000, 4000);
    c.drawing = LayerDrawing::ToJson(items);
    const int which = 3, n = int(items.size());
    const auto moved = LayerItems::put(
        c, which, LayerTransform::moved(LayerItems::alone(c, items[which], frame),
                                        QPointF(40, 9), false, frame), frame);
    QVERIFY(moved);
    auto now = LayerDrawing::ReadItems(moved->drawing);
    QCOMPARE(int(now->size()), n);
    for (int i = 0; i < n; ++i) {
        QCOMPARE((*now)[size_t(i)].json == items[size_t(i)].json, i != which);
        QCOMPARE((*now)[size_t(i)].turn, items[size_t(i)].turn);
    }
    now = LayerDrawing::ReadItems(LayerItems::without(c, which).drawing);
    QCOMPARE(int(now->size()), n - 1);
    for (int i = 0; i < n - 1; ++i)
        QCOMPARE((*now)[size_t(i)].json, items[size_t(i < which ? i : i + 1)].json);
    /* The last one leaves nothing, and what is not there is not taken away. */
    PixelContent one = drawingLayer(shapeOf(LayerDrawing::Kind::Rect), 600, 400);
    QVERIFY(LayerItems::without(one, 1) == one);
    QVERIFY(LayerItems::without(one, 0).drawing.isEmpty());
    /* A layer with nothing on it yet takes its first. */
    PixelContent none = one;
    none.drawing.clear();
    const auto first = LayerItems::put(none, 0, one, QSizeF(600, 400));
    QVERIFY(first && LayerDrawing::ReadItems(first->drawing)->size() == 1);
    QVERIFY(!LayerItems::put(none, 1, one, QSizeF(600, 400)));
}

/* From a newer Winnow, or damaged: it stays as it is, the rest are drawn and can be
   changed, and the user is told. */
void TstLayers::someOfSeveralCannotBeRead()
{
    using LayerDrawing::Kind;
    const QString star = R"({"points":5,"turn":3,"type":"star"})";
    const QString box = LayerDrawing::ToJson(shapeOf(Kind::Rect), 20.0);
    const QString arrow = LayerDrawing::ToJson(shapeOf(Kind::Line));
    auto listOf = [](const QStringList &all) {
        return QString(R"({"items":[%1]})").arg(all.join(','));
    };
    QString why;
    auto items = LayerDrawing::ReadItems(listOf({box, star, arrow}), &why);
    QVERIFY(items && items->size() == 3 && !(*items)[1].drawing);
    QVERIFY2(why.startsWith("One object"), qPrintable(why));
    QCOMPARE((*items)[1].json, star);
    QCOMPARE((*items)[0].turn, 20.0);
    QVERIFY(LayerDrawing::ReadItems(listOf({box, star, star}), &why));
    QVERIFY2(why.startsWith("2 objects"), qPrintable(why));
    QVERIFY(LayerDrawing::ReadItems(listOf({box, arrow}), &why) && why.isEmpty());

    const QSizeF frame(600, 400);
    PixelContent c = paintLayer(600, 400), good = c;
    c.drawing = listOf({box, star, arrow});
    good.drawing = listOf({box, arrow});
    QCOMPARE(PixelLayer::draw(nullptr, c, nullptr, 600, 400, 0).px,
             PixelLayer::draw(nullptr, good, nullptr, 600, 400, 0).px);
    const auto moved = LayerItems::put(
        c, 0, LayerTransform::moved(LayerItems::alone(c, (*items)[0], frame), QPointF(9, 9),
                                    false, frame), frame);
    QVERIFY(moved && moved->drawing != c.drawing);
    QCOMPARE((*LayerDrawing::ReadItems(moved->drawing))[1].json, star);

    /* Through the recipe and back. */
    EditStack s = stackWithLayer();
    s.scopes[1].pixels = c;
    QCOMPARE(s.toJson().value("version").toInt(), 6);
    QStringList issues;
    const EditStack t = EditStack::fromBase64(s.toBase64(), nullptr, &issues);
    QVERIFY2(issues.isEmpty(), qPrintable(issues.join('\n')));
    QVERIFY(t.scopes[1].pixels == c);

    /* Nothing that can be drawn: refused with a reason, and never added to, which would
       lose what is there. */
    for (const QString &bad : {listOf({star}), listOf({star, star}), listOf({}),
                               QString(R"({"items":7})"), QString(R"({"items":[7,"a",[]]})"),
                               QString("{\"items\":["), QString()}) {
        why.clear();
        QVERIFY2(!LayerDrawing::ReadItems(bad, &why) && !why.isEmpty(), qPrintable(bad));
        c.drawing = bad;
        QVERIFY(PixelLayer::draw(nullptr, c, nullptr, 60, 40, 0).isEmpty());
        if (!bad.isEmpty()) QVERIFY(!LayerItems::put(c, 0, good, frame));
    }
}

void TstLayers::aLayerHoldsOnlySoMuch()
{
    const QSizeF frame(600, 400);
    const LayerDrawing::Drawing box = shapeOf(LayerDrawing::Kind::Rect);
    LayerDrawing::Items items(size_t(LayerDrawing::kMostItems - 1), itemOf(box));
    PixelContent c = paintLayer(600, 400);
    c.drawing = LayerDrawing::ToJson(items);
    const PixelContent one = drawingLayer(box, 600, 400);
    const auto full = LayerItems::put(c, LayerDrawing::kMostItems - 1, one, frame);
    QVERIFY(full);
    QVERIFY(!LayerItems::put(*full, LayerDrawing::kMostItems, one, frame));
    items.resize(size_t(LayerDrawing::kMostItems) + 1, itemOf(box));
    QString why;
    QVERIFY(!LayerDrawing::ReadItems(LayerDrawing::ToJson(items), &why) && !why.isEmpty());

    /* On a layer scaled down to next to nothing its numbers would be past what is read
       back: it is refused, and does not come back as something else. */
    c.drawing = LayerDrawing::ToJson(LayerDrawing::Items{itemOf(box)});
    c.size = 0.0005;
    QVERIFY(!LayerItems::put(c, 1, one, frame));
    /* At a thirtieth of its size all of them are still in range, a wide shadow's too. */
    c.size = 1.0 / 30.0;
    const auto small30 = LayerItems::put(
        c, 1, drawingLayer(shaded(box, 0.05, 0.05), 600, 400), frame);
    QVERIFY(small30);
    const LayerDrawing::Drawing in = *(*LayerDrawing::ReadItems(small30->drawing))[1].drawing;
    QVERIFY(std::abs(in.softness - 1.5) < 1e-5 && std::abs(in.distance - 1.5) < 1e-5);
    /* An older layer is made as large as the photo first, so it always takes another. */
    c = drawingLayer(box, 600, 400);
    c.size = 0.0005;
    QVERIFY(LayerItems::put(c, 1, one, frame));

    if (someFont().isEmpty()) return;
    /* Each text could be drawn, but not all of them. */
    const LayerDrawing::Drawing page =
        textOf((QString(100, QChar('g')) + '\n').repeated(60), 0.001);
    QVERIFY(!page.letters.places.empty());
    qint64 points = 0;
    for (const auto &a : page.letters.places)
        points += qint64(page.letters.shapes[size_t(a.shape)].pts.size());
    const int fit = int(1'000'000 / points);
    QVERIFY(fit >= 1 && fit < LayerDrawing::kMostItems);
    items.assign(size_t(fit), itemOf(page));
    QVERIFY(LayerDrawing::ReadItems(LayerDrawing::ToJson(items)));
    items.push_back(itemOf(page));
    QVERIFY(!LayerDrawing::ReadItems(LayerDrawing::ToJson(items), &why) && !why.isEmpty());
}

/* One made before a layer could hold several has its object's angle as its own. The first
   change puts that on the object, and it looks as it did. */
void TstLayers::anOlderLayerIsMadeUpright()
{
    const QSizeF frame(6000, 4000);
    int k = 0;
    for (const auto &[name, d] : someDrawings()) {
        if (LayerDrawing::Bounds(d).isEmpty()) continue;
        ++k;
        PixelContent old = drawingLayer(d, 6000, 4000);
        old = LayerTransform::scaledTo(old, 0.5 + 0.2 * k, frame);
        old = LayerTransform::turnedTo(old, 47.0 * k - 170.0, frame);
        old = LayerTransform::moved(old, QPointF(90 * k, -55 * k), false, frame);
        const PixelContent up = LayerItems::upright(old, frame);
        QVERIFY2(up != old, qPrintable(name));
        QCOMPARE(up.rotation, 0.0);
        QCOMPARE(QSize(up.w, up.h), QSize(6000, 4000));
        const auto items = LayerDrawing::ReadItems(up.drawing);
        QVERIFY(items && items->size() == 1 && !LayerDrawing::Read(up.drawing));
        const QRectF a = LayerTransform::bounds(old, frame);
        const QRectF b = LayerTransform::bounds(LayerItems::alone(up, (*items)[0], frame),
                                                frame);
        QVERIFY2(b.adjusted(-0.1, -0.1, 0.1, 0.1).contains(a) &&
                 a.adjusted(-0.1, -0.1, 0.1, 0.1).contains(b), qPrintable(name));
        QVERIFY(LayerItems::upright(up, frame) == up);              // once is enough
        /* Only looked at, or let go where it was: as it is, to the letter. */
        const auto was = LayerDrawing::ReadItems(old.drawing);
        QVERIFY(LayerItems::put(old, 0, LayerItems::alone(old, (*was)[0], frame), frame)
                == old);
        /* What was brushed on it is the layer's, and turns with it. */
        PixelContent brushed = old;
        brushed.strokes = recipe({someStroke(1)});
        QVERIFY(LayerItems::upright(brushed, frame) == brushed);
    }
}

/* The panel's rows with no tool in hand. */
void TstLayers::severalChangedAtOnce()
{
    const QSizeF frame(6000, 4000);
    LayerDrawing::Items items = someItems();
    LayerDrawing::Item star;
    star.json = R"({"points":5,"type":"star"})";
    items.insert(items.begin() + 2, star);
    PixelContent c = paintLayer(6000, 4000);
    c.drawing = LayerDrawing::ToJson(items);
    c.rotation = 15.0;
    c.size *= 1.4;

    /* None of them wants it: the recipe is not rewritten. */
    QVERIFY(LayerItems::changed(c, frame, [](PixelContent &, int) { return false; }) == c);
    QVERIFY(LayerItems::changed(c, frame, [](PixelContent &, int) { return true; }) == c);

    QList<int> asked;
    const auto with = LayerItems::changed(c, frame, [&](PixelContent &one, int i) {
        asked << i;
        LayerDrawing::Drawing d = *LayerDrawing::Read(one.drawing);
        if (d.kind != LayerDrawing::Kind::Line) return false;
        d.outline = qRgb(1, 2, 3);
        one.drawing = LayerDrawing::ToJson(d);
        return true;
    });
    QVERIFY(with && *with != c);
    QCOMPARE(int(asked.size()), int(items.size()) - 1);
    QVERIFY(!asked.contains(2));
    const auto now = LayerDrawing::ReadItems(with->drawing);
    QCOMPARE(now->size(), items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const auto &was = items[i], &is = (*now)[i];
        const bool line = was.drawing && was.drawing->kind == LayerDrawing::Kind::Line;
        QCOMPARE(is.json == was.json, !line);
        if (!line) continue;
        QCOMPARE(is.drawing->outline, qRgb(1, 2, 3));
        /* Only that: it is where it was, at its angle and as wide. */
        QVERIFY(std::abs(LayerTransform::wrapped(is.turn - was.turn)) < 1e-5);
        QVERIFY(QLineF(is.drawing->from, was.drawing->from).length() < 2e-6);
        QVERIFY(std::abs(is.drawing->width - was.drawing->width) < 2e-6);
    }
    PixelContent bad = c;
    bad.drawing = "{\"items\":7}";
    QVERIFY(!LayerItems::changed(bad, frame, [](PixelContent &, int) { return true; }));
}

/* After an Undo: the one it changed or brought back. */
void TstLayers::theOneInHandIsFollowed()
{
    auto listOf = [](const char *letters) {
        LayerDrawing::Items items;
        for (const char *c = letters; *c; ++c) {
            LayerDrawing::Item i;
            i.json = QString(QChar(*c));
            items.push_back(i);
        }
        return items;
    };
    const struct { const char *was, *is; int hand, then; } all[] = {
        {"abc", "abc", 1, 1},                       // something else was undone
        {"abc", "abc", -1, -1},
        {"abc", "aBc", 1, 1}, {"abc", "aBc", 2, 1}, {"abc", "aBc", -1, 1},
        {"abc", "ABC", 1, 1}, {"abc", "ABC", -1, 2},        // a row for all of them
        {"ac", "abc", 0, 1}, {"ac", "abc", -1, 1}, {"ab", "abc", 0, 2},     // came back
        {"abc", "ab", 2, -1}, {"abc", "ac", 1, -1},         // the one in hand went
        {"abc", "ab", 0, 0}, {"abc", "ac", 2, 1}, {"abc", "bc", 1, 0},      // another did
        {"aaa", "aa", 0, 0}, {"a", "b", 0, 0}, {"abc", "ab", -1, -1},
    };
    for (const auto &t : all)
        QVERIFY2(LayerItems::followed(listOf(t.was), listOf(t.is), t.hand) == t.then,
                 qPrintable(QString("%1 to %2, %3: %4").arg(t.was, t.is).arg(t.hand)
                                .arg(LayerItems::followed(listOf(t.was), listOf(t.is),
                                                          t.hand))));
}

/* Merge with Layer Below: every object where it was, those of the upper layer on top. */
void TstLayers::twoLayersAsOne()
{
    const QSizeF frame(6000, 4000);
    const LayerDrawing::Items items = someItems();
    LayerDrawing::Item star;
    star.json = R"({"points":5,"type":"star"})";
    PixelContent under = paintLayer(6000, 4000), over = under;
    under.drawing = LayerDrawing::ToJson(LayerDrawing::Items(items.begin(), items.begin() + 2));
    LayerDrawing::Items upper(items.begin() + 2, items.end());
    upper.push_back(star);
    over.drawing = LayerDrawing::ToJson(upper);

    /* Lying the same way: to the letter, one that cannot be read among them. */
    auto with = LayerItems::joined(under, over, frame);
    QVERIFY(with && LayerItems::liesAs(*with, under));
    LayerDrawing::Items all = items;
    all.push_back(star);
    QCOMPARE(with->drawing, LayerDrawing::ToJson(all));

    /* Each on a layer that was moved, scaled and turned by itself. */
    over = LayerTransform::moved(LayerTransform::turnedTo(
        LayerTransform::scaledTo(over, 0.7, frame), 35.0, frame), QPointF(300, -200), false,
        frame);
    QVERIFY(!LayerItems::joined(under, over, frame));       // where is the star?
    upper.pop_back();
    over.drawing = LayerDrawing::ToJson(upper);
    under = LayerTransform::turnedTo(LayerTransform::scaledTo(under, 1.6, frame), -80.0, frame);
    with = LayerItems::joined(under, over, frame);
    QVERIFY(with && LayerItems::liesAs(*with, under));
    const auto now = LayerDrawing::ReadItems(with->drawing);
    QCOMPARE(now->size(), items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        QCOMPARE((*now)[i].json == items[i].json, i < 2);
        const PixelContent &from = i < 2 ? under : over;
        const auto a = LayerTransform::corners(LayerItems::alone(from, items[i], frame), frame);
        const auto b = LayerTransform::corners(LayerItems::alone(*with, (*now)[i], frame),
                                               frame);
        for (size_t k = 0; k < 4; ++k)
            QVERIFY2(QLineF(a[k], b[k]).length() < 0.05,
                     qPrintable(QString("%1: %2").arg(i).arg(QLineF(a[k], b[k]).length())));
    }

    /* Two made before a layer could hold several: a list on an upright layer. */
    PixelContent first = drawingLayer(*items[0].drawing, 6000, 4000);
    PixelContent second = drawingLayer(*items[1].drawing, 6000, 4000);
    first = LayerTransform::turnedTo(first, 20.0, frame);
    second = LayerTransform::turnedTo(second, -50.0, frame);
    with = LayerItems::joined(first, second, frame);
    QVERIFY(with && with->rotation == 0.0);
    const auto both = LayerDrawing::ReadItems(with->drawing);
    QVERIFY(both && both->size() == 2);
    const PixelContent olds[] = {first, second};
    for (size_t i = 0; i < 2; ++i) {
        const auto a = LayerTransform::corners(olds[i], frame);
        const auto b = LayerTransform::corners(LayerItems::alone(*with, (*both)[i], frame),
                                               frame);
        for (size_t k = 0; k < 4; ++k) QVERIFY(QLineF(a[k], b[k]).length() < 0.05);
    }

    /* As many as a layer can hold, and one more. */
    under = over = paintLayer(6000, 4000);
    LayerDrawing::Items many(size_t(LayerDrawing::kMostItems - 1), items[0]);
    under.drawing = LayerDrawing::ToJson(many);
    over.drawing = LayerDrawing::ToJson(LayerDrawing::Items{items[1]});
    QVERIFY(LayerItems::joined(under, over, frame));
    over.drawing = LayerDrawing::ToJson(LayerDrawing::Items{items[1], items[1]});
    QVERIFY(!LayerItems::joined(under, over, frame));
    over.drawing = "{\"items\":7}";
    QVERIFY(!LayerItems::joined(under, over, frame) && !LayerItems::joined(over, under, frame));
}

/* Undo and Redo of Move to New Layer and Merge with Layer Below. */
void TstLayers::aSplitIsFollowed()
{
    const LayerDrawing::Items items = someItems();
    auto layer = [&items](const QString &name, const QList<int> &which) {
        EditScope l;
        l.kind = int(LayerKind::Pixel);
        l.name = name;
        l.pixels = paintLayer(6000, 4000);
        LayerDrawing::Items on;
        for (int i : which) on.push_back(items[size_t(i)]);
        if (which.isEmpty()) l.pixels.asset = "0123";       // a picture
        else l.pixels.drawing = LayerDrawing::ToJson(on);
        return l;
    };
    auto stack = [](const QVector<EditScope> &layers) {
        EditStack s;
        s.scopes.append(EditScope());
        s.scopes += layers;
        return s;
    };
    const EditScope photo = layer("Heron", {});
    const EditStack whole = stack({photo, layer("Shapes", {0, 1, 2}), layer("Box", {3})});
    const EditStack split = stack({photo, layer("Shapes", {0, 2}), layer("Arrow", {1}),
                                   layer("Box", {3})});
    auto is = [](LayerItems::Went w, int at, int item) { return w.layer == at && w.item == item; };
    QVERIFY(is(LayerItems::regrouped(whole, split), 3, 0));
    QVERIFY(is(LayerItems::regrouped(split, whole), 2, 1));     // back between the others
    /* The same with another name for what is left, and nothing above it. */
    const EditStack top = stack({layer("Shapes", {0, 1})});
    const EditStack two = stack({layer("Box", {0}), layer("Arrow", {1})});
    QVERIFY(is(LayerItems::regrouped(top, two), 2, 0));
    QVERIFY(is(LayerItems::regrouped(two, top), 1, 1));
    /* Merged, two went over. */
    const EditStack merged = stack({photo, layer("Shapes", {0, 1, 2, 3})});
    const EditStack apart = stack({photo, layer("Shapes", {0, 1}), layer("Shapes 2", {2, 3})});
    QVERIFY(is(LayerItems::regrouped(apart, merged), 2, 3));
    QVERIFY(is(LayerItems::regrouped(merged, apart), 3, 1));
    /* Nothing of the kind: a layer that came or went, at any place, and other steps. */
    const EditStack less = stack({photo, layer("Box", {3})});
    for (const auto &[a, b] : {std::pair{whole, less}, {less, whole}, {split, less},
                               {whole, whole}, {stack({photo}), stack({})},
                               {stack({photo, photo}), stack({photo})},
                               {stack({layer("Box", {3})}), less}})
        QVERIFY(is(LayerItems::regrouped(a, b), -1, -1) &&
                is(LayerItems::regrouped(b, a), -1, -1));
}

/* ---- The recipe, continued ---- */

void TstLayers::stackRoundTrip()
{
    const EditStack s = stackWithLayer();
    QStringList issues;
    const EditStack t = EditStack::fromBase64(s.toBase64(), nullptr, &issues);
    QVERIFY2(issues.isEmpty(), qPrintable(issues.join('\n')));
    QCOMPARE(t.scopes.size(), 2);
    QVERIFY(t.scopes[1].isPixelLayer());
    QVERIFY(t.scopes[1].pixels == s.scopes[1].pixels);
    QCOMPARE(t.scopes[1].params.exposure, -0.65f);
    QVERIFY(!t.scopes[1].showCurves);
    QCOMPARE(t.migratedFrom, 0);
    QCOMPARE(t.assetIds(), (QSet<QString>{"0123", "4567"}));
    QCOMPARE(s.toJson().value("version").toInt(), 5);           // for its strokes
    EditStack bare = s;
    bare.scopes[1].pixels.strokes.clear();
    bare.scopes[1].pixels.strokeAsset.clear();
    QCOMPARE(bare.toJson().value("version").toInt(), 3);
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

    const LayerStrokes::List strokes = LayerStrokes::FromJson(recipe({someStroke(3)}));
    const QString sid = LayerAssets::AddStrokes(photo, strokes, &err);
    const auto s = LayerAssets::Strokes(photo, sid, &err);
    QVERIFY2(s, qPrintable(err));
    QVERIFY(*s == strokes);
    /* Neither kind answers for the other. */
    QVERIFY(!LayerAssets::Pixels(photo, sid, &err));
    QVERIFY(!LayerAssets::Strokes(photo, id16, &err));
    QCOMPARE(LayerAssets::Ids(photo), (QSet<QString>{id, id16, sid}));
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

/* ---- Baked layers ---- */

namespace {

/* The recipe of a bake of w x h, as DevelopProperties::addBaked leaves it. */
PixelContent bakedContent(const QString &asset, int w, int h)
{
    PixelContent c;
    c.asset = asset;
    c.w = w;
    c.h = h;
    c.cx = c.cy = 0.5;
    c.size = double(w) / qMax(w, h);
    c.fromPhoto = true;
    c.bakedFrom = "key";
    c.beforeLook = true;
    return c;
}

/* renderStack's floor, from the stored picture. */
WorkingImageCache::Floor floorFrom(const QString &photo, const PixelContent &c,
                                   int degrees = 0)
{
    const auto src = LayerAssets::Pixels(photo, c.asset);
    WorkingImageCache::Floor f;
    if (!src) return f;
    f.beforeLook = c.beforeLook;
    f.fill = [src, c, degrees](float *rgb, int w, int h, const QRect &window,
                               const OutputTransform::Inverse &tone) {
        return PixelLayer::fill(rgb, *src, c, w, h, degrees, window, tone);
    };
    return f;
}

/* A photo with sRGB's colors only, under white. */
WorkingImage tamePhoto(int w, int h, bool scene)
{
    WorkingImage photo = makePhoto(w, h, scene);
    float m[3][3];
    ColorSpaceMath::matrixF(ColorSpaceMath::ColorSpace::LinearSRGB, photo.space, m);
    for (size_t i = 0; i < photo.rgb.size(); i += 3) {
        float *p = photo.rgb.data() + i;
        for (int c = 0; c < 3; ++c) p[c] = 0.002f + p[c] * (scene ? 0.26f : 0.8f);
        ColorSpaceMath::apply(m, p[0], p[1], p[2]);
    }
    return photo;
}

WorkingImageCache::StackScope rampMask(int w, int h, float exposure, float contrast)
{
    WorkingImageCache::StackScope s;
    std::vector<float> m(size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) m[size_t(y) * w + x] = float(x) / (w - 1);
    s.mask = std::make_shared<const std::vector<float>>(std::move(m));
    s.params.exposure = exposure;
    s.params.contrast = contrast;
    return s;
}

/* The worst difference in 8-bit levels; *clipped has it for the colors the output cannot
   hold, which have a channel cut off at (or next to) 0 in b. */
int worstOf(const QImage &a, const QImage &b, int *clipped)
{
    if (a.size() != b.size()) return 999;
    int worst = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const uchar *p = a.constScanLine(y) + x * 3, *q = b.constScanLine(y) + x * 3;
            int d = 0;
            for (int c = 0; c < 3; ++c) d = qMax(d, std::abs(int(p[c]) - q[c]));
            int &w = std::min({q[0], q[1], q[2]}) < 16 ? *clipped : worst;
            w = qMax(w, d);
        }
    return worst;
}

/* What Bake Layers stores: the stack so far, 16 bits, in the layers' own space. */
QString bake(const QString &photo, const WorkingImage &work, const EditParams &base,
             const std::vector<WorkingImageCache::StackScope> &below, int degrees = 0,
             Space space = Space::LayerBeforeLook)
{
    QImage picture;
    if (!WorkingImageCache::renderStack(work, base, below, picture, nullptr,
                                        WorkingImageCache::OutDepth::Sixteen, space))
        return QString();
    if (degrees) picture = picture.transformed(QTransform().rotate(degrees));
    return LayerAssets::AddBaked(photo, picture);
}

} // namespace

void TstLayers::bakedPictureComesBackAsStored()
{
    QTemporaryDir dir;
    const QString photo = dir.filePath("a.nef");
    const int W = 61, H = 47;
    QImage img(W, H, QImage::Format_RGBX64);
    for (int y = 0; y < H; ++y) {
        quint16 *o = reinterpret_cast<quint16 *>(img.scanLine(y));
        for (int x = 0; x < W; ++x, o += 4) {
            o[0] = quint16((x * 65535) / (W - 1));
            o[1] = quint16((y * 65535) / (H - 1));
            o[2] = quint16((x * 977 + y * 3911) & 65535);
            o[3] = 65535;
        }
    }
    QString err;
    const QString id = LayerAssets::AddBaked(photo, img, &err);
    QVERIFY2(!id.isEmpty(), qPrintable(err));
    QVERIFY(LayerAssets::IsUsable(photo, id));
    QCOMPARE(LayerAssets::Ids(photo), QSet<QString>{id});
    LayerAssets::ClearCache();
    const auto src = LayerAssets::Pixels(photo, id, &err);
    QVERIFY2(src, qPrintable(err));
    const auto whole = src->level(0);
    QVERIFY(whole->opaque && whole->isValid());
    QCOMPARE(whole->channels(), 3);

    /* The same samples, to 12 bits, in the layers' own curve. */
    QImage tagged = img;
    tagged.setColorSpace(OutputTransform::ColorSpaceOf(Space::Layer));
    const PixelLayer::Bitmap want = LayerAssets::ToBitmap(tagged);
    QVERIFY(want.opaque);
    /* Near black, where gamma 2.2 is far steeper than sRGB's curve, one step of the 12
       bits is several of the 16, so there they are compared as light. */
    double worst = 0, light = 0;
    for (size_t i = 0; i < want.px.size(); ++i) {
        const double p = want.px[i] / 65535.0, q = whole->px[i] / 65535.0;
        if (p > 0.05) worst = qMax(worst, std::abs(p - q) * 255.0);
        else light = qMax(light, std::abs(std::pow(p, 2.2) - std::pow(q, 2.2)));
    }
    qInfo("worst %f of 255, near black %g of white", worst, light);
    QVERIFY2(worst < 0.1, qPrintable(QString::number(worst)));
    QVERIFY2(light < 2e-5, qPrintable(QString::number(light)));

    /* An opaque picture stays opaque when halved, to its very edge. */
    const auto half = src->level(1);
    QCOMPARE(half->w, (W + 1) / 2);
    QVERIFY(half->opaque && half->isValid());

    /* As a picture, for a thumbnail; and as another photo's. */
    const QImage back = LayerAssets::Image(photo, id, &err);
    QCOMPARE(back.size(), img.size());
    QVERIFY(back.colorSpace().isValid());
    const QString other = dir.filePath("b.nef");
    QVERIFY2(LayerAssets::CopyTo(photo, other, {id}, &err), qPrintable(err));
    QVERIFY(LayerAssets::Pixels(other, id, &err));
    if (JxlFrame::Available()) {
        QFile f(LayerAssets::PathFor(other));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("JXL "));
    }
}

void TstLayers::damagedBakeIsNotUsable()
{
/*
    What a render asks before it starts from a baked picture. It has to go false when that
    is damaged, pruned or missing, or the render has nothing to show, and true again when
    it has been baked again.
*/
    QTemporaryDir dir;
    const QString photo = dir.filePath("a.nef");
    const WorkingImage work = tamePhoto(80, 50, true);
    const QString id = bake(photo, work, EditParams(), {});
    const QString second = bake(photo, work, EditParams(), {rampMask(80, 50, 1.0f, 0.0f)});
    QVERIFY(!id.isEmpty() && !second.isEmpty() && id != second);
    LayerAssets::ClearCache();
    QVERIFY(LayerAssets::IsUsable(photo, id));
    QVERIFY(!LayerAssets::IsUsable(photo, "0123"));
    QVERIFY(!LayerAssets::IsUsable(photo, QString()));

    QCOMPARE(LayerAssets::Prune(photo, {id}), 1);
    LayerAssets::ClearCache();
    QVERIFY(LayerAssets::IsUsable(photo, id));
    QVERIFY(!LayerAssets::IsUsable(photo, second));

    QFile f(LayerAssets::PathFor(photo));
    QVERIFY(f.open(QIODevice::ReadWrite));
    f.seek(f.size() / 2);
    char c = 0;
    f.peek(&c, 1);
    f.putChar(char(c ^ 0x55));
    f.close();
    QString err;
    QVERIFY(!LayerAssets::Pixels(photo, id, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!LayerAssets::IsUsable(photo, id));
    QCOMPARE(bake(photo, work, EditParams(), {}), id);
    QVERIFY(LayerAssets::IsUsable(photo, id));
    QVERIFY(LayerAssets::Pixels(photo, id, &err));

    LayerAssets::ClearCache();
    QFile::remove(LayerAssets::PathFor(photo));
    QVERIFY(!LayerAssets::IsUsable(photo, id));
}

void TstLayers::historyDoesNotKeepABake()
{
    EditStack s = stackWithLayer();
    EditScope b;
    b.name = "Baked";
    b.kind = int(LayerKind::Pixel);
    b.pixels = bakedContent("bakedpicture", 100, 80);
    b.pixels.strokeAsset = "erasedpart";
    s.scopes.append(b);
    const QSet<QString> all = s.assetIds(), history = s.assetIds(/*baked*/false);
    QVERIFY(all.contains("bakedpicture"));
    QCOMPARE(all - history, QSet<QString>{"bakedpicture"});
    QVERIFY(history.contains("erasedpart"));        // the user's own work

    const EditStack t = EditStack::fromBase64(s.toBase64());
    QCOMPARE(t.scopes.last().pixels, b.pixels);
    QVERIFY(t.scopes.last().pixels.isBaked());
    QVERIFY(!t.scopes.at(1).pixels.isBaked());
}

void TstLayers::onlyAWholeBakeFillsTheFrame()
{
    const PixelContent c = bakedContent("a", 120, 80);
    QVERIFY(PixelLayer::fillsFrame(c));
    PixelContent t = c;
    t.rotation = 270.0;                             // turned with the photo
    QVERIFY(PixelLayer::fillsFrame(t));
    auto no = [&c](const std::function<void(PixelContent &)> &f) {
        PixelContent x = c;
        f(x);
        return !PixelLayer::fillsFrame(x);
    };
    QVERIFY(no([](PixelContent &x) { x.cx += 0.001; }));
    QVERIFY(no([](PixelContent &x) { x.size *= 0.99; }));
    QVERIFY(no([](PixelContent &x) { x.rotation = 1.0; }));
    QVERIFY(no([](PixelContent &x) { x.strokeAsset = "e"; }));
    QVERIFY(no([](PixelContent &x) { x.strokes = "[{}]"; }));
    QVERIFY(no([](PixelContent &x) { x.bakedFrom.clear(); }));     // a paste may be clear
    QVERIFY(no([](PixelContent &x) { x.asset.clear(); }));
}

void TstLayers::bakedStartIsTheWholeStack_data()
{
    QTest::addColumn<int>("view");
    QTest::addColumn<bool>("scene");
    QTest::addColumn<bool>("look");
    QTest::addColumn<int>("space");
    const QList<QPair<const char *, View>> views = {
        {"none", View::None}, {"filmic", View::Filmic}, {"agx", View::AgX},
        {"camera", View::CameraContrast}, {"profile", View::ProfileCurve},
        {"auto", View::Auto}};
    for (const auto &v : views)
        for (bool look : {false, true})
            QTest::addRow("raw %s%s", v.first, look ? " with a look" : "")
                << int(v.second) << true << look << int(Space::sRGB);
    QTest::addRow("raw, P3") << int(View::Auto) << true << false << int(Space::DisplayP3);
    QTest::addRow("jpeg") << int(View::Auto) << false << false << int(Space::sRGB);
}

void TstLayers::bakedStartIsTheWholeStack()
{
    QFETCH(int, view);
    QFETCH(bool, scene);
    QFETCH(bool, look);
    QFETCH(int, space);
    QTemporaryDir dir;
    const QString file = dir.filePath("a.nef");
    const int W = 180, H = 120;
    WorkingImage photo = tamePhoto(W, H, scene);
    if (look) {
        auto mild = std::make_shared<OutputLook>(*monochromeLook());
        for (size_t i = 0; i < mild->lookTable.v.size(); i += 3) {
            mild->lookTable.v[i] = (i / 6) % 2 ? 9.0f : -7.0f;
            mild->lookTable.v[i + 1] = 1.12f;
            mild->lookTable.v[i + 2] = 0.94f;
        }
        photo.look = mild;
    }
    EditParams base;
    base.viewTransform = view;
    base.exposure = -0.3f;
    base.saturation = 10.0f;
    const auto below = rampMask(W, H, 0.4f, 15.0f);
    const QString id = bake(file, photo, base, {below});
    QVERIFY(!id.isEmpty());
    const PixelContent c = bakedContent(id, W, H);
    const auto floor = floorFrom(file, c);
    QVERIFY(floor);

    auto render = [&](const WorkingImage &work,
                      const std::vector<WorkingImageCache::StackScope> &scopes,
                      const WorkingImageCache::Floor &from) {
        QImage out;
        WorkingImageCache::renderStack(work, base, scopes, out, nullptr,
                                       WorkingImageCache::OutDepth::Eight, Space(space),
                                       nullptr, nullptr, WorkingImageCache::UnderLayers(),
                                       from);
        return out;
    };
    int clipped = 0;
    const QImage live = render(photo, {below}, {});
    const int same = worstOf(render(photo, {}, floor), live, &clipped);

    /* With a layer over it that edits the picture, and measures it to do so. */
    WorkingImageCache::StackScope above = rampMask(W, H, -0.5f, 25.0f);
    above.params.highlights = -40.0f;
    above.params.shadows = 30.0f;
    const QImage edited = render(photo, {above}, floor);
    const int over = worstOf(edited, render(photo, {below, above}, {}), &clipped);

    /* At another size, as the screen's render is; and a patch, as the 1:1 preview is. */
    const WorkingImage half = WorkingImageCache::downscaled(photo, W / 2);
    const auto halfAbove = [&] {
        auto a = rampMask(half.width, half.height, -0.5f, 25.0f);
        a.params = above.params;
        return a;
    }();
    const auto halfBelow = rampMask(half.width, half.height, 0.4f, 15.0f);
    const int halved = worstOf(render(half, {halfAbove}, floor),
                               render(half, {halfBelow, halfAbove}, {}), &clipped);
    const QRect r(40, 30, 60, 50);
    WorkingImage patch = photo;
    patch.width = r.width();
    patch.height = r.height();
    patch.frameX = r.x();
    patch.frameY = r.y();
    patch.frameW = W;
    patch.frameH = H;
    patch.rgb.assign(size_t(r.width()) * r.height() * 3, 0.0f);    // must not be read
    WorkingImageCache::StackScope patchAbove = above;
    std::vector<float> m;
    for (int y = 0; y < r.height(); ++y)
        for (int x = 0; x < r.width(); ++x)
            m.push_back((*above.mask)[size_t(y + r.y()) * W + x + r.x()]);
    patchAbove.mask = std::make_shared<const std::vector<float>>(m);
    const int patched = worst8(render(patch, {patchAbove}, floor), edited.copy(r));

    /* The other kind, with the look in it: for a stack with a pasted layer. Alone, it is
       the same picture; what edits it meets the finished colors. And either kind drawn as
       a layer, which is what it is once it has been faded, moved or erased. */
    const QString finished = bake(file, photo, base, {below}, 0, Space::Layer);
    PixelContent d = bakedContent(finished, W, H);
    d.beforeLook = false;
    const int looked = worstOf(render(photo, {}, floorFrom(file, d)), live, &clipped);
    int drawn = 0;
    for (const PixelContent &k : {c, d}) {
        WorkingImageCache::StackScope l;
        l.pixels = rasterOf(*LayerAssets::Pixels(file, k.asset), k, W, H);
        for (float opacity : {1.0f, 0.4f}) {
            l.opacity = opacity;
            drawn = qMax(drawn, worstOf(render(photo, {below, l}, {}), live, &clipped));
        }
    }
    qInfo("same %d over %d half %d patch %d looked %d drawn %d clipped %d", same, over,
          halved, patched, looked, drawn, clipped);
    QVERIFY2(looked <= 2, qPrintable(QString::number(looked)));
    QVERIFY2(drawn <= 2, qPrintable(QString::number(drawn)));
    QVERIFY2(clipped <= (look ? 14 : 3), qPrintable(QString::number(clipped)));
    QVERIFY2(same <= 1, qPrintable(QString::number(same)));
    /* The edit and the look both enlarge the last rounding. */
    QVERIFY2(over <= (look ? 4 : 2), qPrintable(QString::number(over)));
    QVERIFY2(halved <= 3, qPrintable(QString::number(halved)));
    QVERIFY2(patched <= 1, qPrintable(QString::number(patched)));
}

void TstLayers::bakedStartTurnsWithThePhoto_data()
{
    QTest::addColumn<int>("degrees");
    for (int d : {0, 90, 180, 270}) QTest::addRow("%d", d) << d;
}

void TstLayers::bakedStartTurnsWithThePhoto()
{
/*
    A photo stored on its side is baked the way up it is shown, and rendered on its side.
    Turned after it was baked, the picture is turned with it (EditRotate).
*/
    QFETCH(int, degrees);
    QTemporaryDir dir;
    const QString file = dir.filePath("a.nef");
    const int W = 90, H = 60;
    const WorkingImage photo = tamePhoto(W, H, true);
    QImage plain, out;
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {}, plain));
    const bool side = degrees % 180 != 0;
    const QString id = bake(file, photo, EditParams(), {}, degrees);
    PixelContent c = bakedContent(id, side ? H : W, side ? W : H);
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {}, out, nullptr,
                                           WorkingImageCache::OutDepth::Eight, Space::sRGB,
                                           nullptr, nullptr, {}, floorFrom(file, c, degrees)));
    QVERIFY2(worst8(out, plain) <= 1, qPrintable(QString::number(worst8(out, plain))));

    const QString upright = bake(file, photo, EditParams(), {});
    c = bakedContent(upright, W, H);
    c.rotation = degrees;
    QVERIFY(PixelLayer::fillsFrame(c));
    QVERIFY(WorkingImageCache::renderStack(photo, EditParams(), {}, out, nullptr,
                                           WorkingImageCache::OutDepth::Eight, Space::sRGB,
                                           nullptr, nullptr, {},
                                           floorFrom(file, c, degrees)));
    QVERIFY2(worst8(out, plain) <= 1, qPrintable(QString::number(worst8(out, plain))));
}

void TstLayers::bakedStartResumes()
{
/*
    A drag over a baked start resumes from what was there the tick before, like any other;
    and never from a prefix that has the photo under it.
*/
    QTemporaryDir dir;
    const QString file = dir.filePath("a.nef");
    const int W = 100, H = 60;
    const WorkingImage photo = tamePhoto(W, H, true);
    const QString id = bake(file, photo, EditParams(), {rampMask(W, H, 1.0f, 0.0f)});
    const auto floor = floorFrom(file, bakedContent(id, W, H));
    WorkingImageCache::StackScope a = rampMask(W, H, -0.4f, 10.0f);
    WorkingImageCache::StackScope b = rampMask(W, H, 0.3f, 0.0f);
    int filled = 0;
    WorkingImageCache::Floor counted = floor;
    counted.fill = [&](float *rgb, int w, int h, const QRect &window,
                       const OutputTransform::Inverse &tone) {
        if (w == W) ++filled;
        return floor.fill(rgb, w, h, window, tone);
    };
    auto render = [&](WorkingImageCache::StackResume *r, const WorkingImageCache::Floor &f) {
        QImage out;
        WorkingImageCache::renderStack(photo, EditParams(), {a, b}, out, nullptr,
                                       WorkingImageCache::OutDepth::Eight, Space::sRGB, r,
                                       nullptr, WorkingImageCache::UnderLayers(), f);
        return out;
    };
    WorkingImageCache::StackResume r;
    r.capture = 1;
    render(&r, counted);
    const int once = filled;
    QVERIFY(r.outPrefix && r.outPrefix->retouched);
    b.params.exposure = 0.9f;
    r.start = 1;
    r.prefix = r.outPrefix;
    const QImage resumed = render(&r, counted);
    QCOMPARE(filled, once);
    QCOMPARE(resumed, render(nullptr, floor));

    /* From the photo: refused by a baked start. */
    WorkingImageCache::StackResume live;
    live.capture = 1;
    render(&live, {});
    live.start = 1;
    live.prefix = live.outPrefix;
    QCOMPARE(render(&live, floor), render(nullptr, floor));

    /* A picture that cannot be read makes no render, rather than a black one. */
    QImage out;
    WorkingImageCache::Floor broken;
    broken.fill = [](float *, int, int, const QRect &, const OutputTransform::Inverse &) {
        return false;
    };
    QVERIFY(!WorkingImageCache::renderStack(photo, EditParams(), {}, out, nullptr,
                                            WorkingImageCache::OutDepth::Eight, Space::sRGB,
                                            nullptr, nullptr, {}, broken));
}

QTEST_MAIN(TstLayers)
#include "tst_layers.moc"
