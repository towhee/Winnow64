#include <QtTest>
#include "Develop/edgematte.h"
#include "Develop/refineants.h"
#include "Utilities/inference/vitmatte.h"

/*
    Refine Edge around its matting model (Develop/edgematte.h). The model itself is scored
    offline against hand-made mattes (notes/Documentation.md, "Refine Edge"); here a
    stand-in solver takes its place, so what is tested is what Winnow does with it:

      - only the region is unknown to the model, and outside it the mask never changes;
      - the radius, an Opt stroke and a painted stroke each shape the region;
      - the marching ants outline exactly that region, and not the photo's border;
      - a part thinner than the band keeps a sure middle, unless painted over;
      - a mask that is already a matte keeps half of itself, except where painted;
      - what a hand-made removal took stays out, whatever the model answers, and a gradient
        keeps its fade; a Subtract found in the picture is refined by the band, but painted
        strokes do not undo it;
      - the answer lands in the right place at any buffer size and in all four orientations;
      - a small region is given room around it, and the guide is no bigger than it needs;
      - the store: the last radius's matte stays until its replacement, the oldest goes;
      - tiles cover every pixel, overlap, and stay within the size memory allows.
*/

namespace {

constexpr int W = 240, H = 160;

/* Subject = left of x = 120. */
std::vector<float> step(int w = W, int h = H)
{
    std::vector<float> m(size_t(w) * h, 0.0f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w / 2; ++x) m[size_t(y) * w + x] = 1.0f;
    return m;
}

std::shared_ptr<const std::vector<float>> box(const cv::Rect &r)
{
    auto v = std::make_shared<std::vector<float>>(size_t(W) * H, 0.0f);
    for (int y = r.y; y < r.y + r.height; ++y)
        for (int x = r.x; x < r.x + r.width; ++x) (*v)[size_t(y) * W + x] = 1.0f;
    return v;
}

EdgeMatte::Input input(double radius)
{
    EdgeMatte::Input in;
    in.rgb = cv::Mat(H, W, CV_8UC3, cv::Scalar(90, 90, 90));
    in.mask = step();
    in.radiusPx = radius;
    in.at = cv::Rect(0, 0, W, H);
    return in;
}

/* Answers `v` wherever the trimap is unknown. */
EdgeMatte::Solver says(float v, cv::Mat *seen = nullptr)
{
    return [v, seen](const cv::Mat &, const cv::Mat &tri, cv::Mat &a) {
        if (seen) *seen = tri.clone();
        a = tri.clone();
        a.setTo(v, (tri > 0.0f) & (tri < 1.0f));
        return true;
    };
}

void serial(int n, const std::function<void(int, int)> &f) { f(0, n); }

std::vector<float> refined(const EdgeMatte::Input &in, float answer)
{
    EdgeMatte::Ref ref;
    EdgeMatte::build(in, says(answer), ref);
    std::vector<float> m = in.mask;
    EdgeMatte::apply(m, W, H, 0, ref, serial);
    return m;
}

float at(const std::vector<float> &m, int x, int y) { return m[size_t(y) * W + x]; }

MaskComponent sub(MaskTool tool, MaskOp op)
{
    MaskComponent c;
    c.tool = int(tool);
    c.op = int(op);
    return c;
}

/* A mask refined as MW::makeEdgeMatte does it: the submasks' shapes are given, the fold
   and the two kinds of removal come from them. */
struct Mask {
    QVector<MaskComponent> parts;
    std::vector<std::vector<float>> shapes;
    std::shared_ptr<const std::vector<float>> paint;

    void add(MaskTool tool, MaskOp op, const std::vector<float> &shape)
    {
        parts.append(sub(tool, op));
        parts.last().paramsJson = QString::number(shapes.size());     // which shape is its
        shapes.push_back(shape);
    }
    std::vector<float> shape(const MaskComponent &c) const
    {
        return shapes[size_t(c.paramsJson.toInt())];
    }
    std::vector<float> fold(const QVector<MaskComponent> &c) const
    {
        std::vector<float> m(size_t(W) * H, 0.0f);
        for (const MaskComponent &e : c) {
            const std::vector<float> v = shape(e);
            for (size_t k = 0; k < m.size(); ++k)
                m[k] = e.op == int(MaskOp::Subtract)  ? m[k] * (1.0f - v[k])
                     : e.op == int(MaskOp::Intersect) ? m[k] * v[k] : std::max(m[k], v[k]);
        }
        return m;
    }
    std::vector<float> refined(double radius, float answer) const
    {
        const auto cover = [this](const MaskComponent &c) { return shape(c); };
        EdgeMatte::Input in = input(radius);
        in.mask = fold(EdgeMatte::baseOf(parts));
        in.kept.all = EdgeMatte::keepOf(parts, EdgeMatte::Removal::ByHand, cover);
        in.kept.brushed = EdgeMatte::keepOf(parts, EdgeMatte::Removal::Brushed, cover);
        if (paint) {
            auto p = std::make_shared<std::vector<float>>(*paint);
            EdgeMatte::limit(*p, EdgeMatte::keepOf(parts, EdgeMatte::Removal::Found, cover));
            in.paint = p;
        }
        EdgeMatte::Ref ref;
        EdgeMatte::build(in, says(answer), ref);
        std::vector<float> m = fold(parts);
        EdgeMatte::apply(m, W, H, 0, ref, serial);
        return m;
    }
};

}   // namespace

class TstEdgeMatte : public QObject
{
    Q_OBJECT
private slots:
    void onlyTheBandIsUnknown()
    {
        cv::Mat tri;
        EdgeMatte::Ref ref;
        const EdgeMatte::Input in = input(12);
        QVERIFY(EdgeMatte::build(in, says(0.3f, &tri), ref));
        QCOMPARE(tri.at<float>(80, 50), 1.0f);              // well inside
        QCOMPARE(tri.at<float>(80, 119), 0.5f);             // at the boundary
        QCOMPARE(tri.at<float>(80, 125), 0.5f);
        QCOMPARE(tri.at<float>(80, 180), 0.0f);             // well outside
        std::vector<float> m = in.mask;
        EdgeMatte::apply(m, W, H, 0, ref, serial);
        QVERIFY(std::fabs(at(m, 119, 80) - 0.3f) < 0.01f);
        QVERIFY(std::fabs(at(m, 122, 80) - 0.3f) < 0.01f);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if (x < 107 || x > 132) QCOMPARE(at(m, x, y), at(in.mask, x, y));
    }

    /* No radius and no strokes, or nothing to put a band around: made, and changes nothing. */
    void nothingToRefine()
    {
        EdgeMatte::Ref ref;
        QVERIFY(EdgeMatte::build(input(0), says(0.3f), ref));
        QVERIFY(ref.empty());
        EdgeMatte::Input full = input(12);
        std::fill(full.mask.begin(), full.mask.end(), 1.0f);
        QVERIFY(EdgeMatte::build(full, says(0.3f), ref));
        QVERIFY(ref.empty());
        QCOMPARE(refined(full, 0.3f), full.mask);
    }

    void strokesShapeTheRegion()
    {
        EdgeMatte::Input in = input(12);
        in.erase = box({100, 0, 40, 40});                   // band taken away at the top
        in.paint = box({180, 100, 20, 20});                 // and added far from the edge
        const std::vector<float> m = refined(in, 0.3f);
        QCOMPARE(at(m, 119, 20), 1.0f);
        QVERIFY(std::fabs(at(m, 119, 80) - 0.3f) < 0.01f);
        QVERIFY(std::fabs(at(m, 190, 110) - 0.3f) < 0.01f);
        /* A stroke alone works with the radius at 0. */
        in.radiusPx = 0;
        in.erase.reset();
        const std::vector<float> p = refined(in, 0.3f);
        QCOMPARE(at(p, 119, 80), 1.0f);
        QVERIFY(std::fabs(at(p, 190, 110) - 0.3f) < 0.01f);
    }

    void theAntsOutlineTheRegion()
    {
        /* The band round x = 120 is 20 wide: one line each side of it, top to bottom, and
           none along the frame's top or bottom where the band runs off it. */
        const cv::Mat d = MaskRefine::edgeDistance(step(), W, H);
        const auto stroke = box({180, 60, 30, 40});
        for (const double r : {10.0, 30.0}) {
            const std::vector<float> region =
                MaskRefine::regionFrom(d, W, H, r, stroke.get(), nullptr);
            QCOMPARE(region, MaskRefine::refineRegion(step(), W, H, r, stroke.get(), nullptr));
            const QList<QPolygonF> lines = RefineAnts::outline(region, W, H).toSubpathPolygons();
            QCOMPARE(lines.size(), 3);
            int sides = 0, loops = 0;
            for (const QPolygonF &p : lines) {
                const QRectF b = p.boundingRect();
                const double x = b.center().x() * W;
                if (p.isClosed()) {
                    ++loops;
                    QVERIFY(std::fabs(x - 195) < 1.0 && std::fabs(b.height() * H - 39) < 1.0);
                }
                else {
                    ++sides;
                    QVERIFY(b.width() * W < 1.0);               // straight down
                    QVERIFY(b.height() * H > H - 5);
                    QVERIFY(std::fabs(std::fabs(x - 120) - r) < 1.5);
                }
            }
            QCOMPARE(sides, 2);
            QCOMPARE(loops, 1);
        }
        /* Radius 0 and no strokes, or no boundary at all: nothing to outline. */
        QVERIFY(RefineAnts::outline(MaskRefine::regionFrom(d, W, H, 0, nullptr, nullptr),
                                    W, H).isEmpty());
        const std::vector<float> full(size_t(W) * H, 1.0f);
        QVERIFY(RefineAnts::outline(MaskRefine::refineRegion(full, W, H, 10, nullptr, nullptr),
                                    W, H).isEmpty());
    }

    void aMatteKeepsHalfOfItself()
    {
        EdgeMatte::Input in = input(12);
        in.matte = in.mask;
        QVERIFY(std::fabs(at(refined(in, 0.2f), 117, 80) - 0.6f) < 0.02f);      // (1 + .2) / 2
        /* Painted there: the answer is taken whole. */
        in.paint = box({110, 60, 20, 40});
        const std::vector<float> m = refined(in, 0.2f);
        QVERIFY(std::fabs(at(m, 117, 80) - 0.2f) < 0.02f);
        QVERIFY(std::fabs(at(m, 117, 20) - 0.6f) < 0.02f);
        /* A brushed-on part of the mask is not the matte's, so it is replaced (away from
           where the two meet, which is smoothed). */
        in.paint.reset();
        in.radiusPx = 24;
        std::fill(in.matte.begin(), in.matte.end(), 0.0f);
        QVERIFY(std::fabs(at(refined(in, 0.2f), 104, 80) - 0.2f) < 0.02f);
    }

    /* A tail narrower than the band keeps a sure middle; a thick body's band is whole; and
       a painted pixel is always asked about. */
    void aThinPartKeepsACore()
    {
        EdgeMatte::Input in = input(12);
        std::fill(in.mask.begin(), in.mask.end(), 0.0f);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if (x < 100 || (y >= 75 && y < 85 && x < 200)) in.mask[size_t(y) * W + x] = 1.0f;
        cv::Mat tri;
        EdgeMatte::Ref ref;
        QVERIFY(EdgeMatte::build(in, says(0.0f, &tri), ref));
        QCOMPARE(tri.at<float>(80, 160), 1.0f);             // the tail's middle
        QCOMPARE(tri.at<float>(76, 160), 0.5f);             // its edge
        QCOMPARE(tri.at<float>(30, 95), 0.5f);              // the body's band, all of it
        QCOMPARE(tri.at<float>(30, 90), 0.5f);
        QCOMPARE(at(refined(in, 0.0f), 160, 80), 1.0f);
        in.paint = box({150, 70, 20, 20});
        QVERIFY(EdgeMatte::build(in, says(0.0f, &tri), ref));
        QCOMPARE(tri.at<float>(80, 160), 0.5f);
    }

    /* A branch in the subject, brushed out, under refine strokes painted earlier: the
       model says "subject" there and must not be heard (2026-12-22, a shrike's twig). */
    void aBrushedRemovalStaysOut()
    {
        const cv::Rect branch(60, 40, 20, 60);
        Mask k;
        k.add(MaskTool::Subject, MaskOp::Add, step());
        k.add(MaskTool::Brush, MaskOp::Subtract, *box(branch));
        k.paint = box({50, 30, 40, 80});
        for (const double radius : {0.0, 12.0}) {
            const std::vector<float> m = k.refined(radius, 1.0f);
            for (int y = branch.y; y < branch.br().y; ++y)
                for (int x = branch.x; x < branch.br().x; ++x) QCOMPARE(at(m, x, y), 0.0f);
            QCOMPARE(at(m, 55, 60), 1.0f);                  // beside it, still subject
        }
        /* A part brushed out whole leaves no band where its edge was. */
        Mask twig;
        std::vector<float> shape = step();
        for (int y = 60; y < 90; ++y)
            for (int x = 170; x < 190; ++x) shape[size_t(y) * W + x] = 1.0f;
        twig.add(MaskTool::Subject, MaskOp::Add, shape);
        twig.add(MaskTool::Brush, MaskOp::Subtract, *box({168, 58, 24, 34}));
        const std::vector<float> gone = twig.refined(12, 1.0f);
        for (int y = 40; y < 110; ++y)
            for (int x = 150; x < 210; ++x) QCOMPARE(at(gone, x, y), 0.0f);
        QVERIFY(at(gone, 124, 30) > 0.99f);                 // the subject's own band is kept
        /* The rest of the edge is refined as if there were no removal. */
        QVERIFY(std::fabs(at(k.refined(12, 0.3f), 119, 120) - 0.3f) < 0.01f);
        /* All of the painted area brushed out: nothing to ask the model. */
        Mask all = k;
        all.paint = box(branch);
        EdgeMatte::Input in = input(0);
        in.paint = all.paint;
        in.kept.all = EdgeMatte::keepOf(all.parts, EdgeMatte::Removal::ByHand,
                                        [&](const MaskComponent &c) { return all.shape(c); });
        EdgeMatte::Ref ref;
        bool asked = false;
        QVERIFY(EdgeMatte::build(in, [&](const cv::Mat &, const cv::Mat &t, cv::Mat &a) {
            asked = true; a = t.clone(); return true; }, ref));
        QVERIFY(!asked && ref.empty());
        /* An Add after it gives the area back, and the model is heard there again. */
        k.add(MaskTool::Brush, MaskOp::Add, *box({60, 40, 20, 30}));
        const std::vector<float> back = k.refined(0, 0.3f);
        QVERIFY(std::fabs(at(back, 70, 50) - 0.3f) < 0.01f);
        QCOMPARE(at(back, 70, 90), 0.0f);
    }

    /* Under a soft stroke the answer may not add: where it took half or more the mask is
       left as the submasks made it, and the answer eases in as the stroke fades out. */
    void aSoftBrushedEdgeGrowsNoRim()
    {
        std::vector<float> soft(size_t(W) * H, 0.0f);               // 1 at x = 140, 0 at 180
        for (int y = 0; y < H; ++y)
            for (int x = 140; x < 180; ++x)
                soft[size_t(y) * W + x] = 1.0f - (x - 140) / 40.0f;
        Mask k;
        k.add(MaskTool::Subject, MaskOp::Add, step());
        k.add(MaskTool::Brush, MaskOp::Subtract, soft);
        k.paint = box({130, 40, 70, 60});
        const std::vector<float> m = k.refined(0, 1.0f);            // "all of it is subject"
        for (int x = 140; x <= 160; ++x) QVERIFY(at(m, x, 70) < 0.01f);
        for (int x = 161; x < 180; ++x) QVERIFY(at(m, x, 70) >= at(m, x - 1, 70));
        QVERIFY(at(m, 170, 70) < 0.5f);
        QVERIFY(at(m, 185, 70) > 0.99f);
        /* The model is still asked about all of it: cut out of the trimap, the brushed
           part left it slivers with no context, and it called them subject. */
        EdgeMatte::Input in = input(0);
        in.paint = k.paint;
        in.kept.brushed = EdgeMatte::keepOf(k.parts, EdgeMatte::Removal::Brushed,
                                            [&](const MaskComponent &c) { return k.shape(c); });
        cv::Mat tri;
        EdgeMatte::Ref ref;
        QVERIFY(EdgeMatte::build(in, says(1.0f, &tri), ref));
        QCOMPARE(tri.at<float>(70, 145), 0.5f);
        QCOMPARE(int(ref.weight[size_t(70) * W + 145]), 0);
    }

    /* Subject kept to a gradient: the edge follows the photo and still fades with it. */
    void aGradientKeepsItsFade()
    {
        std::vector<float> fade(size_t(W) * H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) fade[size_t(y) * W + x] = 1.0f - float(y) / (H - 1);
        for (const MaskOp op : {MaskOp::Intersect, MaskOp::Subtract}) {
            Mask k;
            k.add(MaskTool::Subject, MaskOp::Add, step());
            k.add(MaskTool::LinearGradient, op, fade);
            const std::vector<float> m = k.refined(12, 0.8f);
            for (const int y : {20, 80, 140}) {
                const float left = op == MaskOp::Intersect ? at(fade, 0, y) : 1 - at(fade, 0, y);
                QVERIFY(std::fabs(at(m, 119, y) - 0.8f * left) < 0.01f);    // in the band
                QVERIFY(std::fabs(at(m, 50, y) - left) < 0.01f);            // and inside
            }
        }
    }

    /* A Subtract found in the picture: the band works on its edge, painting does not
       reach into it. Intersect is not held against the paint. */
    void aFoundSubtractIsRefinedNotUndone()
    {
        const std::vector<float> all(size_t(W) * H, 1.0f);
        Mask k;
        k.add(MaskTool::Sky, MaskOp::Add, all);
        k.add(MaskTool::Subject, MaskOp::Subtract, step());         // sky = right of x = 120
        QVERIFY(std::fabs(at(k.refined(12, 0.3f), 118, 80) - 0.3f) < 0.01f);
        QCOMPARE(at(k.refined(12, 0.3f), 60, 80), 0.0f);
        k.paint = box({50, 60, 100, 40});
        const std::vector<float> m = k.refined(0, 0.7f);
        QCOMPARE(at(m, 60, 80), 0.0f);                              // deep in the subject
        QVERIFY(std::fabs(at(m, 140, 80) - 0.7f) < 0.01f);          // stray hair in the sky
        Mask in;
        in.add(MaskTool::LinearGradient, MaskOp::Add, all);
        in.add(MaskTool::Subject, MaskOp::Intersect, step());
        in.paint = k.paint;
        QVERIFY(std::fabs(at(in.refined(0, 0.7f), 140, 80) - 0.7f) < 0.01f);
    }

    void tellsTheRemovalsApart()
    {
        for (const MaskTool t : {MaskTool::Brush, MaskTool::LinearGradient,
                                 MaskTool::RadialGradient, MaskTool::Beam,
                                 MaskTool::Lasso, MaskTool::Marquee}) {
            QVERIFY(!EdgeMatte::removesByHand(sub(t, MaskOp::Add)));
            QVERIFY(EdgeMatte::removesByHand(sub(t, MaskOp::Subtract)));
            QVERIFY(EdgeMatte::removesByHand(sub(t, MaskOp::Intersect)));
        }
        for (const MaskTool t : {MaskTool::Subject, MaskTool::Object, MaskTool::Model,
                                 MaskTool::ColorRange, MaskTool::RefineBrush})
            QVERIFY(!EdgeMatte::removesByHand(sub(t, MaskOp::Subtract)));
        /* Nothing taken away: no work, and nothing held back. */
        const auto never = [](const MaskComponent &) {
            qFatal("no coverage is needed"); return std::vector<float>(); };
        const QVector<MaskComponent> adds{sub(MaskTool::Subject, MaskOp::Add),
                                          sub(MaskTool::Brush, MaskOp::Add)};
        QVERIFY(EdgeMatte::keepOf(adds, EdgeMatte::Removal::ByHand, never).empty());
        QVERIFY(EdgeMatte::keepOf(adds, EdgeMatte::Removal::Found, never).empty());
        QCOMPARE(EdgeMatte::baseOf(adds).size(), 2);
    }

    /* The matte is made in the output's orientation and used in the source's. */
    void landsInEveryOrientation()
    {
        EdgeMatte::Input in = input(0);
        in.paint = box({180, 20, 40, 30});                  // output: right of center, top
        EdgeMatte::Ref ref;
        QVERIFY(EdgeMatte::build(in, says(1.0f), ref));
        for (int deg : {0, 90, 180, 270}) {
            const bool turned = deg == 90 || deg == 270;
            const int w = turned ? H * 2 : W * 2, h = turned ? W * 2 : H * 2;   // twice the size
            std::vector<float> m(size_t(w) * h, 0.0f);
            EdgeMatte::apply(m, w, h, deg, ref, serial);
            double sx = 0, sy = 0, n = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const double nx = (x + 0.5) / w, ny = (y + 0.5) / h, v = m[size_t(y) * w + x];
                    sx += v * (deg == 90 ? 1 - ny : deg == 180 ? 1 - nx : deg == 270 ? ny : nx);
                    sy += v * (deg == 90 ? nx : deg == 180 ? 1 - ny : deg == 270 ? 1 - nx : ny);
                    n += v;
                }
            QVERIFY2(std::fabs(sx / n - 200.0 / W) < 0.003, qPrintable(QString::number(deg)));
            QVERIFY2(std::fabs(sy / n - 35.0 / H) < 0.003, qPrintable(QString::number(deg)));
            QVERIFY(std::fabs(n / (4 * 40 * 30) - 1.0) < 0.05);
        }
    }

    void aFailedSolveIsReported()
    {
        EdgeMatte::Ref ref;
        QVERIFY(!EdgeMatte::build(input(12), [](const cv::Mat &, const cv::Mat &, cv::Mat &) {
            return false; }, ref));
        QVERIFY(ref.empty());
    }

    void picksThePartAndTheSize()
    {
        std::vector<float> r(size_t(1000) * 500, 0.0f);
        QVERIFY(EdgeMatte::roi(r, 1000, 500).isNull());
        for (int y = 200; y < 300; ++y)
            for (int x = 400; x < 600; ++x) r[size_t(y) * 1000 + x] = 1.0f;
        const QRectF roi = EdgeMatte::roi(r, 1000, 500);
        QVERIFY(roi.contains(QRectF(0.4, 0.4, 0.2, 0.2)));
        QVERIFY(roi.width() < 0.25);
        /* A fifth of the frame wants a big guide, held to the cap and to the photo. */
        QCOMPARE(EdgeMatte::guideLong(roi, 1000, 500, 8000), EdgeMatte::kMaxGuide);
        QCOMPARE(EdgeMatte::guideLong(roi, 1000, 500, 3000), 3000);
        QCOMPARE(EdgeMatte::guideLong(QRectF(0, 0, 1, 1), 1000, 500, 8000), EdgeMatte::kRoiLong);
        /* Its pixels: widened to give the model context, always inside the frame. */
        const cv::Rect px = EdgeMatte::pixels(roi, 4096, 2048);
        QCOMPARE(px.width, EdgeMatte::kMinSide);
        QCOMPARE(px.height, EdgeMatte::kMinSide);
        const cv::Rect corner = EdgeMatte::pixels(QRectF(0.95, 0.95, 0.05, 0.05), 4096, 2048);
        QCOMPARE(corner.x + corner.width, 4096);
        QCOMPARE(corner.y + corner.height, 2048);
        QCOMPARE(EdgeMatte::pixels(roi, 600, 400), cv::Rect(0, 0, 600, 400));
    }

    void theStore()
    {
        EdgeMatte::clear();
        const QString k = EdgeMatte::keyOf("a.arw", 90, "sig");
        EdgeMatte::Ref a;
        a.recipe = EdgeMatte::recipeOf(10, "");
        EdgeMatte::put(k, a);
        const auto first = EdgeMatte::get(k);
        QVERIFY(first && first->recipe == a.recipe);
        QVERIFY(first->recipe != EdgeMatte::recipeOf(11, ""));
        QVERIFY(first->recipe != EdgeMatte::recipeOf(10, "{stroke}"));
        QVERIFY(first->recipe != EdgeMatte::recipeOf(10, "", "global"));
        QVERIFY(!EdgeMatte::get(EdgeMatte::keyOf("a.arw", 0, "sig")));
        EdgeMatte::put(k, a);
        QVERIFY(EdgeMatte::get(k)->serial > first->serial);         // render caches see it
        for (int i = 1; i < EdgeMatte::kMaxRefs; ++i) EdgeMatte::put(QString::number(i), a);
        QVERIFY(EdgeMatte::get(k));                                 // now the most recent
        EdgeMatte::put("one more", a);
        QVERIFY(EdgeMatte::get(k));
        QVERIFY(!EdgeMatte::get("1"));                              // the oldest went
        EdgeMatte::clear();
        QVERIFY(!EdgeMatte::get(k));
    }

    void tilesCoverAndOverlap()
    {
        for (const cv::Size s : {cv::Size(300, 200), {1024, 1024}, {1025, 900}, {1920, 1280},
                                 {1921, 1920}, {3000, 700}}) {
            const std::vector<cv::Rect> t = ViTMatte::tiles(s.width, s.height);
            cv::Mat n = cv::Mat::zeros(s, CV_8U);
            for (const cv::Rect &r : t) {
                QVERIFY(r.width <= ViTMatte::kTile && r.height <= ViTMatte::kTile);
                QVERIFY((r & cv::Rect(cv::Point(), s)) == r);
                n(r) += 1;
            }
            QCOMPARE(cv::countNonZero(n), s.area());
            for (size_t i = 1; i < t.size(); ++i)   // side by side: a shared strip
                if (t[i].y == t[i - 1].y)
                    QVERIFY(t[i - 1].x + t[i - 1].width - t[i].x >= ViTMatte::kOverlap);
        }
        /* The largest part Refine Edge works on, with its rounding: four, about 4 s. */
        QCOMPARE(ViTMatte::tiles(EdgeMatte::kRoiLong + 2, EdgeMatte::kRoiLong + 2).size(),
                 size_t(4));
    }
};

QTEST_MAIN(TstEdgeMatte)
#include "tst_edgematte.moc"
