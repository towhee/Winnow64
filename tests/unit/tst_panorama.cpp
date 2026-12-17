/*
    THE PANORAMA STITCHER (ImageMerge/panoprojection.h, panogeometry.h, panocompose.h,
    panorectangle.h), on synthetic scenes.

    WHY THIS TEST EXISTS. A stitch that is slightly wrong still looks like a panorama: a
    focal off by a few percent bends the seams a little, a heading off by a tenth of a
    degree doubles a far edge, a projection that does not round-trip shifts one frame
    against the next. So the scene here is a world painted on a sphere, photographed by
    pinhole cameras of KNOWN rotation and focal, and the solved cameras are compared with
    the truth:

      - every projection maps a ray to the plane and back;
      - Szeliski's focal comes back from a homography of a turned camera;
      - RANSAC finds the homography under 40% outliers;
      - a row of views is solved to a hundredth of a degree and a half percent of focal,
        from EXIF and without it; a view of another world is left out and named;
      - straightening levels a rolled row and turns its middle forward;
      - the field of view, its wrap, and the auto projection rule.
*/

#include <QtTest>

#include <opencv2/imgproc.hpp>

#include <cmath>
#include <random>
#include <vector>

#include "ImageMerge/panocompose.h"
#include "ImageMerge/panogeometry.h"
#include "ImageMerge/panoprojection.h"
#include "ImageMerge/panorectangle.h"

namespace {

constexpr double kDeg = M_PI / 180.0;

cv::Matx33d RotY(double a)
{
    const double c = std::cos(a), s = std::sin(a);
    return cv::Matx33d(c, 0, s, 0, 1, 0, -s, 0, c);
}
cv::Matx33d RotX(double a)
{
    const double c = std::cos(a), s = std::sin(a);
    return cv::Matx33d(1, 0, 0, 0, c, -s, 0, s, c);
}
cv::Matx33d RotZ(double a)
{
    const double c = std::cos(a), s = std::sin(a);
    return cv::Matx33d(c, -s, 0, s, c, 0, 0, 0, 1);
}

/* A camera looking at heading yaw, elevation pitch, rolled by roll (world -> camera). */
cv::Matx33d Look(double yaw, double pitch, double roll = 0)
{
    /* camera -> world = Ry(yaw) Rx(-pitch) Rz(roll); its transpose is world -> camera. */
    return (RotY(yaw) * RotX(-pitch) * RotZ(roll)).t();
}

/* The world: an equirectangular painting of rectangles, discs and grain. */
cv::Mat World(unsigned seed, int w = 8192)
{
    const int h = w / 2;
    cv::Mat img(h, w, CV_32F, cv::Scalar(0.2));
    cv::RNG rng(seed);
    for (int i = 0; i < 12000; ++i) {
        const cv::Point p(rng.uniform(0, w), rng.uniform(0, h));
        const float v = float(rng.uniform(0.02, 1.0));
        if (i % 2)
            cv::circle(img, p, rng.uniform(4, 40), cv::Scalar(v), cv::FILLED, cv::LINE_AA);
        else
            cv::rectangle(img, p, p + cv::Point(rng.uniform(6, 70), rng.uniform(6, 70)),
                          cv::Scalar(v), cv::FILLED, cv::LINE_AA);
    }
    cv::GaussianBlur(img, img, cv::Size(0, 0), 1.2);
    return img;
}

/* A pinhole view of world: w x h, focal f, rotation R; interleaved RGB (gray). */
std::vector<float> View(const cv::Mat &world, const Pano::Camera &cam)
{
    cv::Mat mx(cam.height, cam.width, CV_32F), my(cam.height, cam.width, CV_32F);
    for (int y = 0; y < cam.height; ++y)
        for (int x = 0; x < cam.width; ++x) {
            const cv::Vec3d d = cam.toRay(x, y);
            double u, v;
            Pano::Forward(Pano::Projection::Spherical, d, u, v);
            mx.at<float>(y, x) = float((u + M_PI) / (2 * M_PI) * world.cols - 0.5);
            my.at<float>(y, x) = float((v + M_PI / 2) / M_PI * world.rows - 0.5);
        }
    cv::Mat g;
    cv::remap(world, g, mx, my, cv::INTER_CUBIC, cv::BORDER_WRAP);
    std::vector<float> rgb(std::size_t(cam.width) * cam.height * 3);
    for (int y = 0; y < cam.height; ++y)
        for (int x = 0; x < cam.width; ++x)
            for (int c = 0; c < 3; ++c)
                rgb[(std::size_t(y) * cam.width + x) * 3 + c] = std::max(0.001f,
                                                                         g.at<float>(y, x));
    return rgb;
}

/* The angle of the rotation taking A to B, degrees. */
double AngleBetween(const cv::Matx33d &A, const cv::Matx33d &B)
{
    const cv::Matx33d D = A * B.t();
    const double c = std::clamp((cv::trace(D) - 1) / 2, -1.0, 1.0);
    return std::acos(c) / kDeg;
}

struct Scene {
    std::vector<Pano::Camera> truth;
    std::vector<PanoGeometry::FrameInfo> info;
    std::vector<PanoGeometry::Features> features;
};

Scene Row(const cv::Mat &world, const std::vector<double> &yaws, double f, bool exif,
          double pitch = 0, double roll = 0)
{
    Scene s;
    for (std::size_t i = 0; i < yaws.size(); ++i) {
        Pano::Camera c;
        c.width = 960;
        c.height = 640;
        c.f = f;
        c.R = Look(yaws[i] * kDeg, pitch * kDeg, roll * kDeg);
        const std::vector<float> rgb = View(world, c);
        PanoGeometry::FrameInfo fi;
        fi.width = c.width;
        fi.height = c.height;
        fi.focal = exif ? f : 0.0;
        fi.toFull = 1.0;
        s.truth.push_back(c);
        s.info.push_back(fi);
        s.features.push_back(PanoGeometry::Detect(rgb.data(), c.width, c.height, 1.0));
    }
    return s;
}

/* The solved cameras against the truth: every RELATIVE rotation (the solve's world is
   its own), degrees, the worst. */
double WorstRelative(const std::vector<Pano::Camera> &got, const std::vector<Pano::Camera> &truth,
                     const std::vector<int> &used)
{
    double worst = 0;
    for (std::size_t a = 0; a < used.size(); ++a)
        for (std::size_t b = a + 1; b < used.size(); ++b) {
            const int i = used[a], j = used[b];
            const cv::Matx33d rg = got[std::size_t(i)].R * got[std::size_t(j)].R.t();
            const cv::Matx33d rt = truth[std::size_t(i)].R * truth[std::size_t(j)].R.t();
            worst = std::max(worst, AngleBetween(rg, rt));
        }
    return worst;
}

/* How far apart neighbors land: a grid of frame a's pixels sent through the solved
   cameras into frame b, against the truth's, px (the mean, over pixels both see). */
double SeamError(const std::vector<Pano::Camera> &got, const std::vector<Pano::Camera> &truth,
                 int a, int b)
{
    double sum = 0;
    int n = 0;
    const Pano::Camera &ga = got[std::size_t(a)], &gb = got[std::size_t(b)];
    const Pano::Camera &ta = truth[std::size_t(a)], &tb = truth[std::size_t(b)];
    for (int y = 0; y < ta.height; y += 16)
        for (int x = 0; x < ta.width; x += 16) {
            double tx, ty, gx, gy;
            if (!tb.toPixel(ta.toRay(x, y), tx, ty)) continue;
            if (tx < 0 || ty < 0 || tx > tb.width - 1 || ty > tb.height - 1) continue;
            if (!gb.toPixel(ga.toRay(x, y), gx, gy)) continue;
            sum += std::hypot(gx - tx, gy - ty);
            ++n;
        }
    return n ? sum / n : 1e9;
}

/* Three views of world along a row, their cameras, and each one's pixels times gain. */
struct Shots {
    std::vector<Pano::Camera> cams;
    std::vector<std::vector<float>> rgb;
};
Shots ThreeShots(const cv::Mat &world, const std::vector<double> &gain = {1, 1, 1})
{
    Shots s;
    const double yaws[3] = {-24, 0, 24};
    for (int i = 0; i < 3; ++i) {
        Pano::Camera c;
        c.width = 640;
        c.height = 480;
        c.f = 600;
        c.R = Look(yaws[i] * kDeg, 0);
        std::vector<float> rgb = View(world, c);
        for (float &v : rgb) v *= float(gain[std::size_t(i)]);
        s.cams.push_back(c);
        s.rgb.push_back(std::move(rgb));
    }
    return s;
}

std::vector<PanoCompose::Small> SmallOf(const Shots &s)
{
    std::vector<PanoCompose::Small> out;
    for (std::size_t i = 0; i < s.cams.size(); ++i)
        out.push_back({s.rgb[i].data(), s.cams[i].width, s.cams[i].height, 1.0});
    return out;
}

std::vector<PanoCompose::Layer> LayersOf(const Shots &s, const PanoCompose::Seams &seams)
{
    std::vector<PanoCompose::Layer> out;
    for (std::size_t i = 0; i < s.cams.size(); ++i) {
        PanoCompose::Layer l;
        l.cam = s.cams[i];
        l.exposure = seams.gains[i];
        l.sourceW = s.cams[i].width;
        l.sourceH = s.cams[i].height;
        const float *p = s.rgb[i].data();
        const int w = l.sourceW, h = l.sourceH;
        l.load = [p, w, h]() {
            return std::make_shared<const cv::Mat>(
                cv::Mat(h, w, CV_32FC3, const_cast<float *>(p)).clone());
        };
        out.push_back(std::move(l));
    }
    return out;
}

/* Blend into one CV_32FC3 image and its coverage. */
void BlendAll(const Pano::Canvas &canvas, const std::vector<PanoCompose::Layer> &layers,
              const PanoCompose::Seams &seams, int tile, cv::Mat &rgb, cv::Mat &mask)
{
    rgb = cv::Mat(canvas.height, canvas.width, CV_32FC3, cv::Scalar::all(0));
    mask = cv::Mat(canvas.height, canvas.width, CV_8U, cv::Scalar(0));
    PanoCompose::Options o;
    o.tile = tile;
    o.bands = 4;
    std::string err;
    const bool ok = PanoCompose::Blend(canvas, canvas.width, canvas.height, {}, layers, seams,
                                       o, [&](const cv::Rect &r, const cv::Mat &c,
                                              const cv::Mat &m) {
                                           c.copyTo(rgb(r));
                                           m.copyTo(mask(r));
                                       }, &err);
    QVERIFY2(ok, err.c_str());
}

} // namespace

class TestPanorama : public QObject
{
    Q_OBJECT
private slots:
    void projectionsRoundTrip();
    void focalFromHomography();
    void ransacUnderOutliers();
    void solveRowFromExif();
    void solveRowWithoutExif();
    void foreignFrameDropped();
    void straightenLevelsARolledRow();
    void fovAndAutoPick();
    void pushPullFills();
    void gainsRecovered();
    void blendMatchesTheWorld();
    void tiledBlendEqualsWhole();
    void largestRectangleIsMaximal();
    void autoCropInsidePicture();
    void boundaryWarpFillsTheRectangle();
};

void TestPanorama::projectionsRoundTrip()
{
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> yaw(-170, 170), pitch(-80, 80);
    for (Pano::Projection p : {Pano::Projection::Spherical, Pano::Projection::Cylindrical,
                               Pano::Projection::Perspective}) {
        for (int i = 0; i < 500; ++i) {
            double a = yaw(rng) * kDeg, e = pitch(rng) * kDeg;
            if (p == Pano::Projection::Perspective) { a *= 0.45; e *= 0.45; }
            const cv::Vec3d d(std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e));
            double u, v;
            QVERIFY(Pano::Forward(p, d, u, v));
            const cv::Vec3d back = cv::normalize(Pano::Inverse(p, u, v));
            QVERIFY2(cv::norm(back - d) < 1e-9, Pano::ProjectionName(p));
        }
    }
    /* The canvas: a pixel's ray lands back on the pixel. */
    Pano::Camera c;
    c.width = 900;
    c.height = 600;
    c.f = 800;
    const Pano::Canvas cv = Pano::Layout(Pano::Projection::Cylindrical, {c}, 800);
    /* 2 atan(449.5 / 800) radians at 800 px a radian. */
    QVERIFY(std::abs(cv.width - 2 * std::atan(449.5 / 800) * 800) < 2.5);
    double x, y;
    QVERIFY(cv.rayToPixel(cv.toRay(123.25, 456.5), x, y));
    QVERIFY(std::abs(x - 123.25) < 1e-6 && std::abs(y - 456.5) < 1e-6);
}

void TestPanorama::focalFromHomography()
{
    for (double f : {600.0, 1500.0, 4000.0}) {
        const cv::Matx33d K(f, 0, 0, 0, f, 0, 0, 0, 1);
        const cv::Matx33d R = Look(18 * kDeg, 4 * kDeg, 1.5 * kDeg)
                              * Look(-3 * kDeg, -2 * kDeg).t();
        const cv::Matx33d H = K * R * K.inv();
        const double got = PanoGeometry::FocalFromHomography(H * 3.7);
        QVERIFY2(std::abs(got - f) < 0.01 * f, qPrintable(QString("%1 for %2").arg(got).arg(f)));
    }
}

void TestPanorama::ransacUnderOutliers()
{
    const cv::Matx33d H(1.02, 0.03, 40, -0.02, 0.99, -12, 1e-5, -2e-5, 1);
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> pos(-400, 400);
    std::normal_distribution<double> noise(0, 0.4);
    std::vector<cv::Point2f> a, b;
    for (int i = 0; i < 300; ++i) {
        const cv::Point2f p(float(pos(rng)), float(pos(rng)));
        a.push_back(p);
        if (i % 5 < 2) b.push_back(cv::Point2f(float(pos(rng)), float(pos(rng))));
        else {
            const cv::Vec3d q = H * cv::Vec3d(p.x, p.y, 1);
            b.push_back(cv::Point2f(float(q[0] / q[2] + noise(rng)),
                                    float(q[1] / q[2] + noise(rng))));
        }
    }
    cv::Matx33d got;
    std::vector<int> in;
    QVERIFY(PanoGeometry::FitHomography(a, b, 2.0, got, in));
    QVERIFY(in.size() >= 170 && in.size() <= 185);
    const cv::Vec3d q = got * cv::Vec3d(300, -250, 1), t = H * cv::Vec3d(300, -250, 1);
    QVERIFY(std::hypot(q[0] / q[2] - t[0] / t[2], q[1] / q[2] - t[1] / t[2]) < 0.5);
}

void TestPanorama::solveRowFromExif()
{
    const cv::Mat world = World(11);
    const Scene s = Row(world, {-50, -25, 0, 25, 50}, 820.0, true, 4.0, 1.0);
    const PanoGeometry::Result r = PanoGeometry::Solve(s.info, s.features);
    QVERIFY2(r.ok, r.error.c_str());
    QCOMPARE(int(r.used.size()), 5);
    QVERIFY(r.dropped.empty());
    const double worst = WorstRelative(r.cams, s.truth, r.used);
    if (qEnvironmentVariableIsSet("PANO_NOTES"))
        for (const std::string &n : r.notes) qDebug() << n.c_str();
    QVERIFY2(worst < 0.05, qPrintable(QString("worst relative %1 deg").arg(worst)));
    for (int i = 0; i + 1 < 5; ++i) {
        const double e = SeamError(r.cams, s.truth, i, i + 1);
        QVERIFY2(e < 0.25, qPrintable(QString("seam %1-%2 off %3 px").arg(i).arg(i + 1).arg(e)));
    }
    QVERIFY2(std::abs(r.cams[0].f - 820.0) < 0.005 * 820,
             qPrintable(QString("focal %1").arg(r.cams[0].f)));
    QVERIFY2(r.rmsPx < 0.6, qPrintable(QString("rms %1").arg(r.rmsPx)));
    /* 100 degrees of yaw plus a 61-degree frame. */
    QVERIFY2(std::abs(r.fov.h - 161.0) < 1.5, qPrintable(QString("hfov %1").arg(r.fov.h)));
    QVERIFY(!r.fov.wraps);
}

void TestPanorama::solveRowWithoutExif()
{
    const cv::Mat world = World(12);
    const Scene s = Row(world, {-30, -10, 10, 30}, 700.0, false);
    const PanoGeometry::Result r = PanoGeometry::Solve(s.info, s.features);
    QVERIFY2(r.ok, r.error.c_str());
    QVERIFY(!r.focalFromExif);
    QVERIFY2(std::abs(r.cams[0].f - 700.0) < 0.005 * 700,
             qPrintable(QString("focal %1").arg(r.cams[0].f)));
    const double worst = WorstRelative(r.cams, s.truth, r.used);
    QVERIFY2(worst < 0.05, qPrintable(QString("worst relative %1 deg").arg(worst)));
    for (int i = 0; i + 1 < 4; ++i)
        QVERIFY(SeamError(r.cams, s.truth, i, i + 1) < 0.25);
}

void TestPanorama::foreignFrameDropped()
{
    const cv::Mat world = World(13), other = World(99);
    Scene s = Row(world, {-20, 0, 20}, 800.0, true);
    Pano::Camera c = s.truth[1];
    const std::vector<float> rgb = View(other, c);
    s.truth.push_back(c);
    s.info.push_back(s.info[1]);
    s.features.push_back(PanoGeometry::Detect(rgb.data(), c.width, c.height, 1.0));
    const PanoGeometry::Result r = PanoGeometry::Solve(s.info, s.features);
    QVERIFY2(r.ok, r.error.c_str());
    QCOMPARE(int(r.used.size()), 3);
    QCOMPARE(int(r.dropped.size()), 1);
    QCOMPARE(r.dropped[0], 3);
}

void TestPanorama::straightenLevelsARolledRow()
{
    /* Truth: a level row; the solve's world is that row turned by an arbitrary rotation
       (as a solve from frame 0 leaves it). Straightening must level it again: every
       camera's x axis square to the world's vertical, and the middle forward. */
    const cv::Matx33d W = Look(37 * kDeg, 21 * kDeg, -14 * kDeg);
    std::vector<Pano::Camera> cams;
    for (double yaw : {-60.0, -30.0, 0.0, 30.0, 60.0}) {
        Pano::Camera c;
        c.width = 900;
        c.height = 600;
        c.f = 800;
        c.R = Look(yaw * kDeg + 0.4, 5 * kDeg) * W;
        cams.push_back(c);
    }
    PanoGeometry::Straighten(cams);
    for (const Pano::Camera &c : cams) {
        QVERIFY2(std::abs(c.R(0, 1)) < 1e-6, "an x axis tilts");
    }
    const cv::Vec3d mid = cams[2].toRay(cams[2].cx(), cams[2].cy());
    QVERIFY2(std::abs(std::atan2(mid[0], mid[2])) < 1e-3, "the middle is not forward");
    /* The pitch survives: the middle looks 5 degrees down (y down: positive). */
    QVERIFY(std::abs(std::asin(mid[1]) - 5 * kDeg) < 1e-3);
}

void TestPanorama::fovAndAutoPick()
{
    auto row = [](double step, int n, double pitch = 0) {
        std::vector<Pano::Camera> cams;
        for (int i = 0; i < n; ++i) {
            Pano::Camera c;
            c.width = 900;
            c.height = 600;
            c.f = 800;                                  // ~59 x 41 degrees
            c.R = Look((i - (n - 1) / 2.0) * step * kDeg, pitch * kDeg);
            cams.push_back(c);
        }
        return cams;
    };
    std::string why;
    Pano::Fov f = Pano::MeasureFov(row(20, 2));
    QVERIFY(std::abs(f.h - 79.4) < 1.5);
    QCOMPARE(Pano::AutoPick(f, &why), Pano::Projection::Perspective);
    f = Pano::MeasureFov(row(30, 5));
    QCOMPARE(Pano::AutoPick(f, &why), Pano::Projection::Cylindrical);
    QVERIFY(!Pano::Feasible(Pano::Projection::Perspective, f, &why));
    QVERIFY(!why.empty());
    f = Pano::MeasureFov(row(30, 12));
    QVERIFY(f.wraps);
    QCOMPARE(f.h, 360.0);
    /* Two rows, one up, one down, wide: too tall for a cylinder by the auto rule? 41 +
       2 x 35 = 111 degrees. */
    std::vector<Pano::Camera> grid = row(30, 5, 35);
    for (const Pano::Camera &c : row(30, 5, -35)) grid.push_back(c);
    f = Pano::MeasureFov(grid);
    QVERIFY(f.v > 100);
    QCOMPARE(Pano::AutoPick(f, &why), Pano::Projection::Spherical);
}

void TestPanorama::pushPullFills()
{
    cv::Mat img(64, 96, CV_32FC3, cv::Scalar::all(0)), mask(64, 96, CV_8U, cv::Scalar(0));
    img(cv::Rect(10, 10, 30, 20)).setTo(cv::Scalar(0.5, 0.25, 1.0));
    mask(cv::Rect(10, 10, 30, 20)).setTo(255);
    PanoCompose::PushPull(img, mask);
    /* Known pixels untouched; every pixel filled, here with the one color known. */
    for (int y = 0; y < img.rows; ++y)
        for (int x = 0; x < img.cols; ++x) {
            const cv::Vec3f v = img.at<cv::Vec3f>(y, x);
            QVERIFY(std::abs(v[0] - 0.5f) < 1e-4f && std::abs(v[2] - 1.0f) < 1e-4f);
        }
}

void TestPanorama::gainsRecovered()
{
    const cv::Mat world = World(21);
    const Shots s = ThreeShots(world, {1.0, 1.5, 0.7});
    const Pano::Canvas canvas = Pano::Layout(Pano::Projection::Spherical, s.cams, 600);
    const PanoCompose::Seams seams = PanoCompose::FindSeams(canvas, s.cams, SmallOf(s));
    /* gain x the frame's own scale is one for all. */
    const double a = seams.gains[0] * 1.0, b = seams.gains[1] * 1.5, c = seams.gains[2] * 0.7;
    QVERIFY2(std::abs(b / a - 1) < 0.02 && std::abs(c / a - 1) < 0.02,
             qPrintable(QString("%1 %2 %3").arg(a).arg(b).arg(c)));
    /* Every frame holds part of the canvas, and the labels lie only where it is. */
    for (int i = 1; i <= 3; ++i) QVERIFY(cv::countNonZero(seams.labels == i) > 1000);
    QCOMPARE(cv::countNonZero((seams.labels > 0) != (seams.coverage > 0)), 0);
}

void TestPanorama::blendMatchesTheWorld()
{
    const cv::Mat world = World(22);
    const Shots s = ThreeShots(world, {1.0, 1.5, 0.7});
    const Pano::Canvas canvas = Pano::Layout(Pano::Projection::Cylindrical, s.cams, 600);
    const PanoCompose::Seams seams = PanoCompose::FindSeams(canvas, s.cams, SmallOf(s));
    cv::Mat rgb, mask;
    BlendAll(canvas, LayersOf(s, seams), seams, 100000, rgb, mask);
    /* The truth: the world seen along each canvas pixel's ray, at the gains' level. */
    const double level = seams.gains[0];
    double err = 0, sum = 0;
    int n = 0;
    for (int y = 8; y < canvas.height - 8; y += 3)
        for (int x = 8; x < canvas.width - 8; x += 3) {
            if (!mask.at<uchar>(y, x)) continue;
            double u, v;
            Pano::Forward(Pano::Projection::Spherical, canvas.toRay(x, y), u, v);
            const float wx = float((u + M_PI) / (2 * M_PI) * world.cols - 0.5);
            const float wy = float((v + M_PI / 2) / M_PI * world.rows - 0.5);
            cv::Mat px;
            cv::getRectSubPix(world, cv::Size(1, 1), cv::Point2f(wx, wy), px);
            const double truth = std::max(0.001, double(px.at<float>(0, 0))) * level;
            err += std::abs(rgb.at<cv::Vec3f>(y, x)[1] - truth);
            sum += truth;
            ++n;
        }
    QVERIFY(n > 10000);
    QVERIFY2(err / sum < 0.03, qPrintable(QString("relative error %1").arg(err / sum)));
}

void TestPanorama::tiledBlendEqualsWhole()
{
    const cv::Mat world = World(23);
    const Shots s = ThreeShots(world);
    const Pano::Canvas canvas = Pano::Layout(Pano::Projection::Spherical, s.cams, 600);
    const PanoCompose::Seams seams = PanoCompose::FindSeams(canvas, s.cams, SmallOf(s));
    const std::vector<PanoCompose::Layer> layers = LayersOf(s, seams);
    cv::Mat whole, wholeMask, tiled, tiledMask;
    BlendAll(canvas, layers, seams, 100000, whole, wholeMask);
    BlendAll(canvas, layers, seams, 256, tiled, tiledMask);
    QCOMPARE(cv::countNonZero(wholeMask != tiledMask), 0);
    double worst = 0;
    for (int y = 0; y < whole.rows; ++y)
        for (int x = 0; x < whole.cols; ++x) {
            if (!wholeMask.at<uchar>(y, x)) continue;
            for (int c = 0; c < 3; ++c) {
                const double a = whole.at<cv::Vec3f>(y, x)[c], b = tiled.at<cv::Vec3f>(y, x)[c];
                const double e = std::abs(a - b) / std::max(1e-3, a);
                if (e > worst && qEnvironmentVariableIsSet("PANO_NOTES"))
                    qDebug() << "at" << x << y << c << a << b;
                worst = std::max(worst, e);
            }
        }
    if (qEnvironmentVariableIsSet("PANO_NOTES"))
        qDebug() << "canvas" << whole.cols << whole.rows;
    QVERIFY2(worst < 1e-3, qPrintable(QString("worst relative %1").arg(worst)));
}


/* The largest rectangle against brute force on random blobby masks. */
void TestPanorama::largestRectangleIsMaximal()
{
    std::mt19937 rng(7);
    for (int trial = 0; trial < 40; ++trial) {
        const int W = 8 + int(rng() % 30), H = 8 + int(rng() % 30);
        cv::Mat m(H, W, CV_8U, cv::Scalar(255));
        for (int k = 0; k < 6; ++k)
            cv::circle(m, cv::Point(int(rng() % W), int(rng() % H)), 1 + int(rng() % 6),
                       cv::Scalar(0), -1);
        long long brute = 0;
        cv::Mat ii;
        cv::integral(m / 255, ii, CV_32S);
        for (int y0 = 0; y0 < H; ++y0)
            for (int y1 = y0 + 1; y1 <= H; ++y1)
                for (int x0 = 0; x0 < W; ++x0)
                    for (int x1 = x0 + 1; x1 <= W; ++x1) {
                        const int a = (y1 - y0) * (x1 - x0);
                        if (a <= brute) continue;
                        const int s = ii.at<int>(y1, x1) - ii.at<int>(y0, x1)
                                      - ii.at<int>(y1, x0) + ii.at<int>(y0, x0);
                        if (s == a) brute = a;
                    }
        const cv::Rect r = PanoRectangle::Largest(m);
        QCOMPARE((long long)r.area(), brute);
        if (r.area()) QCOMPARE(cv::countNonZero(m(r)), r.area());
    }
}

/* Auto Crop on a large wavy-edged picture: every pixel inside is picture, and it keeps
   most of the area. */
void TestPanorama::autoCropInsidePicture()
{
    const int W = 6000, H = 2000;
    cv::Mat m(H, W, CV_8U, cv::Scalar(0));
    for (int x = 0; x < W; ++x) {
        const int top = int(120 + 80 * std::sin(x / 700.0));
        const int bot = int(H - 150 - 90 * std::cos(x / 500.0));
        m(cv::Range(top, bot), cv::Range(x, x + 1)) = 255;
    }
    m(cv::Range::all(), cv::Range(0, 40)) = 0;
    const cv::Rect r = PanoRectangle::AutoCrop(m, W, H);
    QVERIFY(r.area() > 0);
    QCOMPARE(cv::countNonZero(m(r)), r.area());
    QVERIFY2(r.height > H - 2 * 200 - 2 * 90 - 20, qPrintable(QString::number(r.height)));
    QVERIFY(r.width > W - 60);
}

/* Boundary Warp on a ragged pano-shaped mask: at full strength nearly every output pixel
   lands in the picture, no grid cell folds, and at zero it is the identity. */
void TestPanorama::boundaryWarpFillsTheRectangle()
{
    const int W = 2400, H = 800;
    cv::Mat m(H, W, CV_8U, cv::Scalar(0));
    std::vector<cv::Point> poly;
    for (int x = 0; x < W; x += 20)
        poly.push_back({x, int(60 + 50 * std::sin(x / 300.0) + 30 * std::cos(x / 90.0))});
    for (int y = 0; y < H; y += 20) poly.push_back({W - 1 - int(40 + 30 * std::sin(y / 70.0)), y});
    for (int x = W - 1; x >= 0; x -= 20)
        poly.push_back({x, H - 1 - int(70 + 60 * std::cos(x / 250.0))});
    for (int y = H - 1; y >= 0; y -= 20) poly.push_back({int(30 + 25 * std::sin(y / 60.0)), y});
    cv::fillPoly(m, std::vector<std::vector<cv::Point>>{poly}, cv::Scalar(255));
    const PanoRectangle::BoundaryWarp w = PanoRectangle::SolveBoundaryWarp(m);
    QVERIFY(!w.empty());

    auto share = [&](double t) {
        int in = 0, n = 0;
        for (int y = 0; y < H; y += 4)
            for (int x = 0; x < W; x += 4) {
                double cx, cy;
                w.map(x, y, W, H, t, cx, cy);
                const int ix = int(std::lround(cx)), iy = int(std::lround(cy));
                ++n;
                if (ix >= 0 && iy >= 0 && ix < W && iy < H && m.at<uchar>(iy, ix)) ++in;
            }
        return double(in) / n;
    };
    const double before = share(0.0), after = share(1.0);
    QVERIFY2(after > 0.995, qPrintable(QString("%1 -> %2").arg(before).arg(after)));
    QVERIFY(before < 0.95);
    double cx, cy;
    w.map(1234, 321, W, H, 0.0, cx, cy);
    QVERIFY(cx == 1234 && cy == 321);

    /* No fold: every cell's quad keeps its orientation (positive signed area), and no
       cell is squeezed to a sliver. */
    const int gw = w.dx.cols, gh = w.dx.rows;
    auto at = [&](int a, int b, cv::Point2d &p) {
        w.map(double(a) / (gw - 1) * (W - 1), double(b) / (gh - 1) * (H - 1), W, H, 1.0,
              p.x, p.y);
    };
    const double cellArea = double(W - 1) / (gw - 1) * double(H - 1) / (gh - 1);
    double worst = 1e9;
    int wi = -1, wj = -1, strong = 0, cells = 0;
    for (int j = 0; j + 1 < gh; ++j)
        for (int i = 0; i + 1 < gw; ++i) {
            cv::Point2d q[4];
            at(i, j, q[0]);
            at(i + 1, j, q[1]);
            at(i + 1, j + 1, q[2]);
            at(i, j + 1, q[3]);
            double a = 0;
            for (int k = 0; k < 4; ++k) a += q[k].x * q[(k + 1) % 4].y - q[(k + 1) % 4].x * q[k].y;
            a /= 2 * cellArea;
            ++cells;
            if (a < 1.0 / 16) ++strong;                 // magnified over 4x across
            if (a < worst) { worst = a; wi = i; wj = j; }
        }
    if (qEnvironmentVariableIsSet("PANO_NOTES"))
        qDebug() << "worst cell" << worst << wi << wj << "strong" << strong << "of" << cells;
    QVERIFY2(worst > 0, qPrintable(QString("cell %1 %2 folded").arg(wi).arg(wj)));
    QVERIFY2(strong < cells / 200, qPrintable(QString("%1 of %2 cells magnified over 4x")
                                                  .arg(strong).arg(cells)));
}

QTEST_GUILESS_MAIN(TestPanorama)
#include "tst_panorama.moc"
