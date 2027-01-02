#include <QtTest>
#include "Develop/Layers/layeredge.h"
#include "Develop/Layers/layerstrokes.h"
#include "Develop/Layers/layerfringe.h"
#include "Develop/lenscorrect.h"

/*
    Pins Develop/Layers/layerfringe.h: LensCorrect::defringe (tst_lenscorrect) on an image
    layer's premultiplied pixels.

      - a fringe inside the picture goes, opaque or not, and coverage never changes;
      - a cutout's outline is not taken for an edge: a purple cutout stays as it is;
      - amounts of 0 are the source itself, and a halved copy is corrected as itself;
      - but a hard edge is cleaned in the full picture, and that is halved.
*/

using PixelLayer::Bitmap;
using PixelLayer::Source;

namespace {

constexpr int kW = 240, kH = 160;

/* Sky over dark trees, blurred in linear light; blue wider when fringed. */
cv::Mat Scene(bool fringed)
{
    const cv::Vec3f sky(0.40f, 0.60f, 0.90f), tree(0.05f, 0.12f, 0.06f);
    cv::Mat ch[3], out;
    for (int c = 0; c < 3; ++c) {
        cv::Mat m(kH, kW, CV_32F);
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x)
                m.at<float>(y, x) =
                    std::pow(y < 70 + 12 * std::sin(x / 25.0) ? sky[c] : tree[c], 2.2f);
        cv::GaussianBlur(m, ch[c], cv::Size(0, 0), fringed && c == 2 ? 2.6 : 1.0);
        cv::pow(ch[c], 1.0 / 2.2, ch[c]);
    }
    cv::merge(ch, 3, out);
    return out;
}

/* alpha(x, y) 0..1; null = an opaque bitmap. */
Bitmap ToBitmap(const cv::Mat &m, const std::function<float(int, int)> &alpha = nullptr)
{
    Bitmap b;
    b.w = m.cols;
    b.h = m.rows;
    b.opaque = !alpha;
    for (int y = 0; y < b.h; ++y)
        for (int x = 0; x < b.w; ++x) {
            const float a = alpha ? alpha(x, y) : 1.0f;
            for (int c = 0; c < 3; ++c)
                b.px.push_back(quint16(m.at<cv::Vec3f>(y, x)[c] * a * 65535.0f + 0.5f));
            if (alpha) b.px.push_back(quint16(a * 65535.0f + 0.5f));
        }
    return b;
}

/* The largest difference in blue where the bitmap is at least half covered, 0..1. */
float BlueError(const Bitmap &b, const cv::Mat &ref)
{
    float worst = 0.0f;
    const int nc = b.channels();
    for (int y = 0; y < b.h; ++y)
        for (int x = 0; x < b.w; ++x) {
            const quint16 *p = b.px.data() + (size_t(y) * b.w + x) * nc;
            const float a = b.opaque ? 65535.0f : p[3];
            if (a < 32768.0f) continue;
            worst = std::max(worst, std::abs(p[2] / a - ref.at<cv::Vec3f>(y, x)[2]));
        }
    return worst;
}

float Disc(int x, int y)
{
    const float d = std::hypot(float(x - kW / 2), float(y - kH / 2));
    return std::clamp((60.0f - d) / 3.0f, 0.0f, 1.0f);          // a soft edge, 3 px
}

} // namespace

class TstLayerFringe : public QObject
{
    Q_OBJECT
private slots:
    void removesFringe();
    void keepsCoverage();
    void leavesCutoutOutline();
    void nothingShown();
    void sourceAndLevels();
    void edgeAndFringe();
    void edgeStrokesHaveTheirOwnAmount();
    void hardEdgeIsTheSameAtEverySize();
};

void TstLayerFringe::removesFringe()
{
    const cv::Mat clean = Scene(false), fringed = Scene(true);
    for (bool cut : {false, true}) {
        const Bitmap b = cut ? ToBitmap(fringed, Disc) : ToBitmap(fringed);
        const Bitmap out = LayerFringe::Defringed(b, 1.0f, 0.0f, 1.0f);
        const float before = BlueError(b, clean), after = BlueError(out, clean);
        QVERIFY2(after < 0.6f * before,
                 qPrintable(QString("cut %1: %2 -> %3").arg(cut).arg(before).arg(after)));
    }
}

void TstLayerFringe::keepsCoverage()
{
    const Bitmap b = ToBitmap(Scene(true), Disc);
    const Bitmap out = LayerFringe::Defringed(b, 1.0f, 1.0f, 1.0f);
    QCOMPARE(out.px.size(), b.px.size());
    QVERIFY(out.px != b.px);
    for (size_t i = 0; i < b.px.size(); i += 4) {
        QCOMPARE(out.px[i + 3], b.px[i + 3]);
        for (size_t c = 0; c < 3; ++c) QVERIFY(out.px[i + c] <= out.px[i + 3]);
    }
}

void TstLayerFringe::leavesCutoutOutline()
{
    /* Purple and light: read as black, what is round it would be a strong edge. */
    const cv::Mat flat(kH, kW, CV_32FC3, cv::Scalar(0.7, 0.4, 0.9));
    const Bitmap b = ToBitmap(flat, Disc);
    const Bitmap out = LayerFringe::Defringed(b, 1.0f, 1.0f, 1.0f);
    QVERIFY(out.px == b.px);
}

void TstLayerFringe::nothingShown()
{
    const Bitmap b = ToBitmap(Scene(true), [](int, int) { return 0.0f; });
    QVERIFY(LayerFringe::Defringed(b, 1.0f, 1.0f, 1.0f).px == b.px);
}

void TstLayerFringe::sourceAndLevels()
{
    const auto src = std::make_shared<const Source>(ToBitmap(Scene(true)));
    QCOMPARE(LayerFringe::Corrected(src, 0.0f, 0.0f), src);
    const auto out = LayerFringe::Corrected(src, 1.0f, 0.0f);
    QVERIFY(out != src);
    QVERIFY(out->serial() != src->serial());
    QCOMPARE(LayerFringe::Corrected(src, 1.0f, 0.0f), out);     // remembered
    QVERIFY(LayerFringe::Corrected(src, 0.5f, 0.0f) != out);
    QCOMPARE(out->width(), kW);
    QCOMPARE(out->madeBytes(), qint64(0));                      // nothing asked for yet
    const auto half = out->level(1);
    QCOMPARE(half->w, kW / 2);
    QVERIFY(half->px ==
            LayerFringe::Defringed(*src->level(1), 1.0f, 0.0f, 0.5f).px);
    QCOMPARE(out->madeBytes(), half->bytes());                  // that one alone
    QCOMPARE(out->level(1), half);
    LayerFringe::ClearCache();
    QVERIFY(LayerFringe::Corrected(src, 1.0f, 0.0f) != out);
}

void TstLayerFringe::edgeAndFringe()
{
    /* Both corrections are remembered in one place and must not be taken for each other. */
    const auto src = std::make_shared<const Source>(ToBitmap(Scene(true), Disc));
    PixelContent c;
    c.asset = "a";
    QCOMPARE(LayerFringe::EdgeCleaned(src, c), src);
    c.edgeClean = 1.0f;
    const auto edge = LayerFringe::EdgeCleaned(src, c);
    const auto fringe = LayerFringe::Corrected(src, 1.0f, 0.0f);
    QVERIFY(edge != fringe);
    QCOMPARE(LayerFringe::EdgeCleaned(src, c), edge);
    QCOMPARE(LayerFringe::Corrected(src, 1.0f, 0.0f), fringe);
    PixelContent half = c;
    half.edgeClean = 0.5f;
    QVERIFY(LayerFringe::EdgeCleaned(src, half) != edge);

    /* One on the other, at a halved copy: the edge first. */
    const auto both = LayerFringe::Corrected(LayerFringe::EdgeCleaned(src, c), 1.0f, 0.0f);
    QVERIFY(both->level(1)->px ==
            LayerFringe::Defringed(LayerEdge::Cleaned(*src->level(1), 1.0f, 0.5f),
                                   1.0f, 0.0f, 0.5f).px);
}

void TstLayerFringe::edgeStrokesHaveTheirOwnAmount()
{
    /* A stroke over the left half, with the whole edge clean and with none of it, in the
       picture and in a halved copy. */
    const auto src = std::make_shared<const Source>(ToBitmap(Scene(true), Disc));
    auto with = [](float whole, double amount) {
        PixelContent c;
        c.asset = "a";
        c.edgeClean = whole;
        if (amount >= 0.0)
            c.edgeStrokes = LayerStrokes::ToJson(QJsonArray{QJsonObject{
                {"do", "clean"}, {"pts", QJsonArray{0.0, 0.5}}, {"size", 80.0},
                {"feather", 0.0}, {"flow", amount}}});
        return c;
    };
    for (int k : {0, 1}) {
        const auto was = src->level(k);
        const auto all = LayerFringe::EdgeCleaned(src, with(1.0f, -1.0))->level(k);
        const auto off = LayerFringe::EdgeCleaned(src, with(1.0f, 0.0))->level(k);
        const auto on = LayerFringe::EdgeCleaned(src, with(0.0f, 100.0))->level(k);
        const auto half = LayerFringe::EdgeCleaned(src, with(1.0f, 50.0))->level(k);
        const int w = was->w, h = was->h;
        const double r = 0.4 * std::max(w, h);
        int changed[2] = {0, 0};
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const double d = std::hypot(x + 0.5, y + 0.5 - h / 2.0);
                if (std::abs(d - r) < 3.0) continue;        // the stroke's own rim
                const bool under = d < r;
                for (int c = 0; c < 4; ++c) {
                    const size_t i = (size_t(y) * w + x) * 4 + c;
                    const int a = was->px[i], b = all->px[i];
                    changed[under] += a != b;
                    QCOMPARE(int(off->px[i]), under ? a : b);
                    QCOMPARE(int(on->px[i]), under ? b : a);
                    QVERIFY(std::abs(half->px[i] - (under ? (a + b) / 2.0 : b)) <= 1.0);
                }
            }
        QVERIFY(changed[0] > 20 && changed[1] > 20);        // the edge is in both parts
    }
}

void TstLayerFringe::hardEdgeIsTheSameAtEverySize()
{
    /* A halved copy of a hard edge has half clear pixels, and looks like a soft one. */
    auto hard = [](int x, int y) { return Disc(x, y) > 0.0f ? 1.0f : 0.0f; };
    cv::Mat m(kH, kW, CV_32FC3);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const float a = Disc(x, y);             // a dark disc on a white sky
            const float v = PixelLayer::encode(a * 0.05f + (1.0f - a) * 0.85f);
            m.at<cv::Vec3f>(y, x) = cv::Vec3f(v, v, v);
        }
    const Bitmap b = ToBitmap(m, hard);
    const auto src = std::make_shared<const Source>(b);
    PixelContent c;
    c.asset = "hard";
    c.edgeClean = 1.0f;
    const auto out = LayerFringe::EdgeCleaned(src, c);
    const auto small = out->level(1);               // asked for first, as a proxy does
    QVERIFY(out->level(0)->px != b.px);
    QVERIFY(small->px == Source(LayerEdge::Cleaned(b, 1.0f, 1.0f)).level(1)->px);
}

QTEST_GUILESS_MAIN(TstLayerFringe)
#include "tst_layerfringe.moc"
