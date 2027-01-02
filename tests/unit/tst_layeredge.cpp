#include <QtTest>
#include "Develop/Layers/layeredge.h"
#include "Develop/lenscorrect.h"

/*
    Pins Develop/Layers/layeredge.h: the background a cutout was made from, taken out of its
    edge. Each scene is a subject mixed with a background in linear light, cut out with a
    known mask, and laid over another color: what it should look like there is known.

      - the rim goes, off a bright background and off a dark one, and so does the sky
        between hairs that the mask does not see;
      - the subject's own light streaks stay, and no single white pixels are left;
      - coverage never goes up, and nothing changes well inside the outline;
      - a thin part of another color keeps it, a subject like its background is left alone,
        and so is a picture with no outline;
      - the reach is found: where the outline goes from crisp to out of focus all of the
        rim goes, and the crisp part keeps the subject's own light and dark;
      - a mask with a hard edge, which shows no background on its own, is cleaned too, and
        left alone when it was cut inside the rim;
      - the lens's violet line goes too, off a hard edge and a soft one;
      - half the amount does half the work, and a halved copy looks like the full one.
*/

using PixelLayer::Bitmap;

namespace {

constexpr int kW = 260, kH = 220;
const cv::Vec3f kWhite(0.93f, 0.94f, 0.96f), kDark(0.09f, 0.10f, 0.08f);
const cv::Vec3f kSubject(0.27f, 0.26f, 0.30f), kGround(0.27f, 0.28f, 0.25f);

struct Scene {
    cv::Mat mask;           // what the cutout is given, 0..1
    cv::Mat share;          // the subject's true share of each pixel
    cv::Mat subject;        // its own color, encoded
    cv::Vec3f background;
};

cv::Mat Disc(double soft)
{
    cv::Mat m(kH, kW, CV_32F, cv::Scalar(0));
    cv::circle(m, cv::Point(kW / 2, kH / 2), 70, cv::Scalar(1), cv::FILLED);
    cv::GaussianBlur(m, m, cv::Size(0, 0), soft);
    return m;
}

Scene Plain(const cv::Vec3f &subject, const cv::Vec3f &background)
{
    Scene s;
    s.mask = Disc(2.5);
    s.share = s.mask.clone();
    s.subject = cv::Mat(kH, kW, CV_32FC3, cv::Scalar(subject[0], subject[1], subject[2]));
    s.background = background;
    return s;
}

/* The outline is crisp on the left and more out of focus to the right. */
Scene Varying()
{
    Scene s = Plain(kSubject, kWhite);
    const std::vector<double> softs = {0.6, 1.2, 2.4, 4.8, 9.0};
    std::vector<cv::Mat> m;
    for (double soft : softs) m.push_back(Disc(soft));
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const double at = std::clamp((x - 60) / 140.0, 0.0, 1.0) * (softs.size() - 1);
            const int i = std::min(int(at), int(softs.size()) - 2);
            s.mask.at<float>(y, x) = float(m[i].at<float>(y, x) * (1 - (at - i)) +
                                           m[i + 1].at<float>(y, x) * (at - i));
        }
    s.share = s.mask.clone();
    return s;
}

/* Every other pair of columns is a gap, near the outline; the mask is smooth. */
Scene Hairy()
{
    Scene s = Plain(kSubject, kWhite);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const double r = std::hypot(x - kW / 2, y - kH / 2);
            if (r > 65 && (x / 2) % 2) s.share.at<float>(y, x) *= 0.15f;
        }
    return s;
}

Bitmap Cut(const Scene &s)
{
    Bitmap b;
    b.w = s.mask.cols;
    b.h = s.mask.rows;
    for (int y = 0; y < b.h; ++y)
        for (int x = 0; x < b.w; ++x) {
            const float a = s.mask.at<float>(y, x), t = s.share.at<float>(y, x);
            for (int c = 0; c < 3; ++c) {
                const float v = PixelLayer::encode(
                    t * PixelLayer::decode(s.subject.at<cv::Vec3f>(y, x)[c]) +
                    (1 - t) * PixelLayer::decode(s.background[c]));
                b.px.push_back(quint16(v * a * 65535.0f + 0.5f));
            }
            b.px.push_back(quint16(a * 65535.0f + 0.5f));
        }
    return b;
}

/* Laid over another color, as the layers are mixed. */
cv::Vec3f Over(const Bitmap &b, int x, int y, const cv::Vec3f &ground = kGround)
{
    const quint16 *p = b.px.data() + (size_t(y) * b.w + x) * 4;
    cv::Vec3f o;
    for (int c = 0; c < 3; ++c)
        o[c] = p[c] / 65535.0f + ground[c] * (1.0f - p[3] / 65535.0f);
    return o;
}

/* How far it is from the subject alone over that color: root mean square, 0..1. */
double Error(const Bitmap &b, const Scene &s, const cv::Rect &in = cv::Rect(0, 0, kW, kH),
             const cv::Vec3f &ground = kGround)
{
    double sum = 0;
    for (int y = in.y; y < in.y + in.height; ++y)
        for (int x = in.x; x < in.x + in.width; ++x) {
            const float t = std::min(s.mask.at<float>(y, x), s.share.at<float>(y, x));
            const cv::Vec3f d = Over(b, x, y, ground) -
                                (s.subject.at<cv::Vec3f>(y, x) * t + ground * (1.0f - t));
            sum += d.dot(d) / 3.0;
        }
    return std::sqrt(sum / in.area());
}

} // namespace

class TstLayerEdge : public QObject
{
    Q_OBJECT
private slots:
    void removesTheRim_data();
    void removesTheRim();
    void opensTheGapsBetweenHairs();
    void findsTheReachAllAround();
    void keepsTheDetailOfACrispEdge();
    void keepsLightStreaksNearASoftEdge();
    void leavesNoStrayPixels();
    void neverShowsMore();
    void leavesTheInside();
    void keepsAThinPartsColor();
    void leavesWhatIsLikeTheBackground();
    void nothingToClean();
    void followsTheAmount();
    void halvedCopyLooksTheSame();
    void cleansAHardEdge();
    void leavesAHardEdgeWithoutARim();
    void takesTheLensFringeOff_data();
    void takesTheLensFringeOff();
};

void TstLayerEdge::removesTheRim_data()
{
    QTest::addColumn<bool>("bright");
    QTest::newRow("off white") << true;
    QTest::newRow("off dark") << false;
}

void TstLayerEdge::removesTheRim()
{
    QFETCH(bool, bright);
    const Scene s = bright ? Plain(kSubject, kWhite)
                           : Plain(cv::Vec3f(0.80f, 0.78f, 0.74f), kDark);
    const Bitmap b = Cut(s);
    const double before = Error(b, s), after = Error(LayerEdge::Cleaned(b, 1, 1), s);
    QVERIFY2(after < before * 0.3,
             qPrintable(QString("%1 -> %2").arg(before).arg(after)));
}

void TstLayerEdge::opensTheGapsBetweenHairs()
{
    const Scene s = Hairy();
    const Bitmap b = Cut(s), out = LayerEdge::Cleaned(b, 1, 1);
    const double before = Error(b, s), after = Error(out, s);
    QVERIFY2(after < before * 0.25,
             qPrintable(QString("%1 -> %2").arg(before).arg(after)));
}

void TstLayerEdge::findsTheReachAllAround()
{
    const Scene s = Varying();
    const Bitmap b = Cut(s), out = LayerEdge::Cleaned(b, 1, 1);
    for (const cv::Rect &part : {cv::Rect(45, 60, 40, 100), cv::Rect(100, 20, 60, 50),
                                 cv::Rect(165, 50, 60, 120)}) {
        const double before = Error(b, s, part), after = Error(out, s, part);
        QVERIFY2(after < before * 0.4, qPrintable(QString("x %1: %2 -> %3").arg(part.x)
                                                      .arg(before).arg(after)));
    }
}

void TstLayerEdge::keepsTheDetailOfACrispEdge()
{
    /* Stripes of the subject's own, light and dark, right up to a crisp outline. */
    Scene s = Plain(kSubject, kWhite);
    s.mask = Disc(0.7);
    s.share = s.mask.clone();
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
            s.subject.at<cv::Vec3f>(y, x) *= (y / 3) % 2 ? 1.25f : 0.75f;
    const Bitmap b = Cut(s), out = LayerEdge::Cleaned(b, 1, 1);
    double sum = 0;
    int n = 0;
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const double in = 70 - std::hypot(x - kW / 2, y - kH / 2);
            if (in < 4 || in > 16) continue;
            const cv::Vec3f d = Over(out, x, y) - Over(b, x, y);
            sum += d.dot(d) / 3.0;
            ++n;
        }
    const double rms = std::sqrt(sum / n);
    QVERIFY2(rms < 0.005, qPrintable(QString::number(rms)));
}

void TstLayerEdge::keepsLightStreaksNearASoftEdge()
{
    /* Feathers: streaks of the subject's own, lighter and darker, up to an edge with gaps
       that makes the reach a long one. They were smoothed to one flat color. */
    Scene s = Hairy();
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
            s.subject.at<cv::Vec3f>(y, x) =
                cv::Vec3f(0.55f, 0.55f, 0.57f) * ((y / 3) % 2 ? 1.12f : 0.88f);
    const Bitmap b = Cut(s), out = LayerEdge::Cleaned(b, 1, 1);
    QVERIFY(Error(out, s) < Error(b, s) * 0.35);
    double had = 0, has = 0;            // light streak against dark, before and after
    int n = 0;
    for (int y = 60; y < 160; y += 6)
        for (int x = kW / 2 - 63; x < kW / 2 + 63; ++x) {
            const double in = 70 - std::max(std::hypot(x - kW / 2, y + 1 - kH / 2),
                                            std::hypot(x - kW / 2, y + 4 - kH / 2));
            if (in < 6 || in > 12) continue;
            had += std::abs(Over(b, x, y + 4)[1] - Over(b, x, y + 1)[1]);
            has += std::abs(Over(out, x, y + 4)[1] - Over(out, x, y + 1)[1]);
            ++n;
        }
    QVERIFY(n > 50);
    QVERIFY2(has > had * 0.75, qPrintable(QString("%1 -> %2").arg(had / n).arg(has / n)));
}

void TstLayerEdge::leavesNoStrayPixels()
{
    /* Single pixels of the rim with a color fringe on them: they stayed, as white dots. */
    const Scene s = Plain(kSubject, kWhite);
    Bitmap b = Cut(s);
    std::vector<cv::Point> dots;
    for (int y = 50; y < 170; y += 12) {
        const int x = kW / 2 + int(std::sqrt(69.0 * 69.0 - (y - kH / 2) * (y - kH / 2)));
        quint16 *p = b.px.data() + (size_t(y) * b.w + x) * 4;
        p[0] = p[3];
        p[1] = quint16(p[3] * 0.85);
        p[2] = quint16(p[3] * 0.55);
        dots.push_back({x, y});
    }
    const Bitmap out = LayerEdge::Cleaned(b, 1, 1);
    for (const cv::Point &d : dots)
        QVERIFY2(Over(out, d.x, d.y)[1] < 0.40f,
                 qPrintable(QString::number(Over(out, d.x, d.y)[1])));
}

void TstLayerEdge::neverShowsMore()
{
    for (const Scene &s : {Plain(kSubject, kWhite), Hairy(), Varying()}) {
        const Bitmap b = Cut(s), out = LayerEdge::Cleaned(b, 1, 1);
        for (size_t i = 0; i < b.px.size(); i += 4) {
            QVERIFY(out.px[i + 3] <= b.px[i + 3]);
            for (size_t c = 0; c < 3; ++c) QVERIFY(out.px[i + c] <= out.px[i + 3]);
        }
    }
}

void TstLayerEdge::leavesTheInside()
{
    const Bitmap b = Cut(Hairy()), out = LayerEdge::Cleaned(b, 1, 1);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            if (std::hypot(x - kW / 2, y - kH / 2) > 70 - 24) continue;
            const size_t i = (size_t(y) * b.w + x) * 4;
            for (size_t c = 0; c < 4; ++c) QCOMPARE(out.px[i + c], b.px[i + c]);
        }
}

void TstLayerEdge::keepsAThinPartsColor()
{
    /* A white belly with a yellow leg six pixels wide, off a dark background. */
    const cv::Vec3f yellow(0.75f, 0.62f, 0.10f);
    Scene s = Plain(cv::Vec3f(0.84f, 0.82f, 0.80f), kDark);
    s.mask = cv::Scalar(0);
    s.mask(cv::Rect(40, 20, 180, 90)) = 1.0f;
    s.mask(cv::Rect(127, 110, 6, 90)) = 1.0f;
    s.subject(cv::Rect(0, 110, kW, kH - 110)) = cv::Scalar(yellow[0], yellow[1], yellow[2]);
    cv::GaussianBlur(s.mask, s.mask, cv::Size(0, 0), 1.2);
    s.share = s.mask.clone();
    const Bitmap b = Cut(s), out = LayerEdge::Cleaned(b, 1, 1);
    const cv::Rect leg(115, 120, 30, 70);
    QVERIFY2(Error(out, s, leg) <= Error(b, s, leg) * 1.05,
             qPrintable(QString("%1 -> %2").arg(Error(b, s, leg)).arg(Error(out, s, leg))));
    const quint16 *p = out.px.data() + (size_t(130) * out.w + 130) * 4;
    for (int c = 0; c < 3; ++c)
        QVERIFY(std::abs(p[c] / float(p[3]) - yellow[c]) < 0.05f);
}

void TstLayerEdge::leavesWhatIsLikeTheBackground()
{
    const Bitmap b = Cut(Plain(cv::Vec3f(0.92f, 0.93f, 0.94f), kWhite));
    QVERIFY(LayerEdge::Cleaned(b, 1, 1).px == b.px);
}

void TstLayerEdge::nothingToClean()
{
    const Bitmap b = Cut(Plain(kSubject, kWhite));
    QVERIFY(LayerEdge::Cleaned(b, 0, 1).px == b.px);
    /* All of it shows, held with its transparency or without; and none of it does. */
    Bitmap full = b, none = b, opaque;
    for (size_t i = 0; i < b.px.size(); i += 4) {
        full.px[i + 3] = 65535;
        for (size_t c = 0; c < 4; ++c) none.px[i + c] = 0;
    }
    opaque.w = b.w;
    opaque.h = b.h;
    opaque.opaque = true;
    opaque.px.assign(size_t(b.w) * b.h * 3, 30000);
    QVERIFY(LayerEdge::Cleaned(full, 1, 1).px == full.px);
    QVERIFY(LayerEdge::Cleaned(none, 1, 1).px == none.px);
    QVERIFY(LayerEdge::Cleaned(opaque, 1, 1).px == opaque.px);
    /* Smaller than any reach. */
    Bitmap dot;
    dot.w = dot.h = 1;
    dot.px = {20000, 20000, 20000, 40000};
    QCOMPARE(LayerEdge::Cleaned(dot, 1, 1).px.size(), size_t(4));
}

void TstLayerEdge::followsTheAmount()
{
    const Scene s = Hairy();
    const Bitmap b = Cut(s);
    const double none = Error(b, s), half = Error(LayerEdge::Cleaned(b, 0.5f, 1), s),
                 all = Error(LayerEdge::Cleaned(b, 1, 1), s);
    QVERIFY(half < none * 0.8 && half > all * 1.5);
}

void TstLayerEdge::halvedCopyLooksTheSame()
{
    /* A proxy samples a halved copy, cleaned as such: it must show what the full one
       will. */
    const Bitmap b = Cut(Plain(kSubject, kWhite));
    const PixelLayer::Source raw(b), cleaned(LayerEdge::Cleaned(b, 1, 1));
    const auto want = cleaned.level(1);
    const Bitmap got = LayerEdge::Cleaned(*raw.level(1), 1, 0.5f);
    QCOMPARE(got.px.size(), want->px.size());
    double sum = 0;
    for (int y = 0; y < got.h; ++y)
        for (int x = 0; x < got.w; ++x) {
            const cv::Vec3f d = Over(got, x, y) - Over(*want, x, y);
            sum += d.dot(d) / 3.0;
        }
    const double rms = std::sqrt(sum / (got.w * got.h));
    QVERIFY2(rms < 0.006, qPrintable(QString::number(rms)));
}

/* The photo's edge is a soft one, the mask's is not: at is where it cuts. */
static Bitmap HardCut(Scene s, float at)
{
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
            s.mask.at<float>(y, x) = s.share.at<float>(y, x) > at ? 1.0f : 0.0f;
    return Cut(s);
}

void TstLayerEdge::cleansAHardEdge()
{
    /* It did nothing at all: every pixel came out as it went in (2027-01-02). Each over a
       ground its rim shows on. Where the cut is, no pixel is pure background, so over one
       like the old background the subject comes out a little slimmer than it is. */
    const cv::Rect all(0, 0, kW, kH);
    for (bool bright : {true, false}) {
        const Scene s = bright ? Plain(kSubject, kWhite)
                               : Plain(cv::Vec3f(0.80f, 0.78f, 0.74f), kDark);
        const cv::Vec3f ground = bright ? kGround : kWhite;
        const Bitmap b = HardCut(s, 0.15f), out = LayerEdge::Cleaned(b, 1, 1);
        QVERIFY(LayerEdge::HardEdged(b));
        const double before = Error(b, s, all, ground), after = Error(out, s, all, ground);
        QVERIFY2(after < before * 0.2,
                 qPrintable(QString("%1 -> %2").arg(before).arg(after)));
        for (size_t i = 3; i < b.px.size(); i += 4) QVERIFY(out.px[i] <= b.px[i]);
    }
    QVERIFY(!LayerEdge::HardEdged(Cut(Plain(kSubject, kWhite))));
}

void TstLayerEdge::leavesAHardEdgeWithoutARim()
{
    /* Streaks of the subject's own on the outline are its lightest pixels, not a rim. */
    Scene s = Plain(kSubject, kWhite);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
            s.subject.at<cv::Vec3f>(y, x) *= (y / 3) % 2 ? 1.3f : 0.7f;
    const Bitmap b = HardCut(s, 0.9999f), out = LayerEdge::Cleaned(b, 1, 1);
    double sum = 0;
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const cv::Vec3f d = Over(out, x, y) - Over(b, x, y);
            sum += d.dot(d) / 3.0;
        }
    const double rms = std::sqrt(sum / (kW * kH));
    QVERIFY2(rms < 0.003, qPrintable(QString::number(rms)));
}

void TstLayerEdge::takesTheLensFringeOff_data()
{
    QTest::addColumn<bool>("hard");
    QTest::addColumn<bool>("bright");
    QTest::newRow("hard edge, off white") << true << true;
    QTest::newRow("soft edge, off white") << false << true;
    QTest::newRow("soft edge, off dark") << false << false;
}

void TstLayerEdge::takesTheLensFringeOff()
{
    /* Blue a little to the right of green and red, as a lens does it: violet on one side
       and yellow on the other. An edge in focus: on one far out of it the blue goes
       deeper than is looked. */
    QFETCH(bool, hard);
    QFETCH(bool, bright);
    Scene s = bright ? Plain(cv::Vec3f(0.33f, 0.28f, 0.22f), kWhite)
                     : Plain(cv::Vec3f(0.78f, 0.76f, 0.75f), kDark);
    s.share = Disc(1.5);
    s.mask = s.share.clone();
    const float own = s.subject.at<cv::Vec3f>(0, 0)[2];
    const Bitmap plain = hard ? HardCut(s, 0.15f) : Cut(s);
    Bitmap b = plain;
    for (int y = 0; y < kH; ++y)
        for (int x = 2; x < kW; ++x) {
            quint16 *p = b.px.data() + (size_t(y) * b.w + x) * 4;
            const float t = s.share.at<float>(y, x - 2);
            p[2] = quint16(p[3] * PixelLayer::encode(
                       t * PixelLayer::decode(own) +
                       (1 - t) * PixelLayer::decode(s.background[2])) + 0.5f);
        }
    /* The most that one channel is over another, for what shows. */
    auto most = [](const Bitmap &m, int a, int c) {
        float v = -1.0f;
        for (size_t i = 0; i < m.px.size(); i += 4)
            v = std::max(v, (float(m.px[i + a]) - float(m.px[i + c])) / 65535.0f);
        return v;
    };
    const Bitmap out = LayerEdge::Cleaned(b, 1, 1), clean = LayerEdge::Cleaned(plain, 1, 1);
    QVERIFY2(most(b, 2, 1) > 0.05f, qPrintable(QString::number(most(b, 2, 1))));
    QVERIFY2(most(out, 2, 1) < 0.02f, qPrintable(QString::number(most(out, 2, 1))));
    QVERIFY2(most(out, 1, 0) < most(clean, 1, 0) + 0.02f,
             qPrintable(QString::number(most(out, 1, 0))));
    if (hard) return;                   // never cleaned in a halved copy (LayerFringe)
    const Bitmap half = LayerEdge::Cleaned(*PixelLayer::Source(b).level(1), 1, 0.5f);
    QVERIFY2(most(half, 2, 1) < 0.03f, qPrintable(QString::number(most(half, 2, 1))));
}

QTEST_GUILESS_MAIN(TstLayerEdge)
#include "tst_layeredge.moc"
