/*
    THE HDR MERGE (ImageMerge/hdrmerge.h, mergealign.h) AND THE LINEAR DNG WRITER
    (ImageFormats/Dng/dngwriter.h), on synthetic brackets.

    WHY THIS TEST EXISTS. A merge that is slightly wrong looks right: a few percent of
    exposure error shows only as faint banding where the weights hand over, a clip mask
    that misses a camera's real saturation shows only in blown bokeh, and a writer whose
    half floats or tags are off is only caught by a reader. So:

      - the exposure is MEASURED, not taken from EXIF: a frame whose shutter missed its
        mark by 4% merges onto the reference's scale;
      - the merge recovers the scene where any frame held it, with less noise than the
        reference alone in the shadows, and takes the darkest frame where all clipped;
      - a clip below the declared white (CameraColor::sensorClip) is masked;
      - a frame moved by a few pixels is found, believed and put back; a still one is not
        moved;
      - the DNG reads back: Linear Raw, half-float samples exact to a half, the tags the
        reader uses (BaselineExposure, ColorMatrix1, AsShotNeutral, NoiseProfile), and the
        JPEG previews where DNG::parse looks for them;
      - a Deflate strip with a floating-point predictor (greycard's HDR DNGs) or a
        horizontal one decodes to the exact samples (ImageFormats/Dng/dngdeflate.h).
*/

#include <QtTest>
#include <QFloat16>
#include <QTemporaryDir>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#include "ImageMerge/hdrmerge.h"
#include "ImageMerge/mergealign.h"
#include "ImageFormats/Dng/dngwriter.h"
#include "ImageFormats/Dng/dngfloat.h"
#include "ImageFormats/Dng/dngdeflate.h"
#include "ImageFormats/Dng/dngjxl.h"
#include "ImageFormats/Raw/tiffwalk.h"

namespace {

constexpr int W = 640, H = 480;

/* A scene with 18 stops left to right, and texture every way so a fit is well posed. */
std::vector<float> scene()
{
    std::vector<float> s(std::size_t(W) * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const double stops = -14.0 + 18.0 * x / (W - 1);
            const double tex = 1.0 + 0.25 * std::sin(x * 0.21) * std::cos(y * 0.17)
                               + 0.15 * std::sin((x + 2 * y) * 0.05);
            const double v = std::exp2(stops) * tex;
            float *p = s.data() + (std::size_t(y) * W + x) * 3;
            p[0] = float(v * 0.8);
            p[1] = float(v);
            p[2] = float(v * 0.6);
        }
    return s;
}

/* The scene as a sensor at exposure e sees it: clipped at clip, with shot and read
   noise. */
std::vector<float> shoot(const std::vector<float> &s, double e, float clip,
                         unsigned seed, float shot = 2e-5f, float read = 6e-8f)
{
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0.0f, 1.0f);
    std::vector<float> f(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        const float v = float(s[i] * e);
        const float noisy = v + g(rng) * std::sqrt(shot * std::max(v, 0.0f) + read);
        f[i] = std::min(std::max(noisy, 0.0f), clip);
    }
    return f;
}

/* Shift rgb by (dx, dy) px, bilinear, edges replicated. */
std::vector<float> shifted(const std::vector<float> &rgb, double dx, double dy)
{
    std::vector<float> out(rgb.size());
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const double sx = std::clamp(x - dx, 0.0, W - 1.001);
            const double sy = std::clamp(y - dy, 0.0, H - 1.001);
            const int x0 = int(sx), y0 = int(sy);
            const double fx = sx - x0, fy = sy - y0;
            for (int c = 0; c < 3; ++c) {
                auto at = [&](int xx, int yy) {
                    return double(rgb[(std::size_t(yy) * W + xx) * 3 + c]);
                };
                out[(std::size_t(y) * W + x) * 3 + c] = float(
                    at(x0, y0) * (1 - fx) * (1 - fy) + at(x0 + 1, y0) * fx * (1 - fy) +
                    at(x0, y0 + 1) * (1 - fx) * fy + at(x0 + 1, y0 + 1) * fx * fy);
            }
        }
    return out;
}

const float kWhite[3] = {1.0f, 1.0f, 1.0f};

} // namespace

class TestHdrMerge : public QObject
{
    Q_OBJECT
private slots:
    void exifExposureAndMiddle();
    void clipMaskGrowsAndHonorsSensorClip();
    void measuredExposureBeatsExif();
    void mergeRecoversSceneWithLessNoise();
    void allClippedTakesDarkest();
    void noiseProfileIsALine();
    void alignFindsAMove();
    void alignLeavesAStillFrame();
    void alignFollowsAKeystone();
    void dngRoundTrip();
    void dngHalfMaskAndXmp();
    void dngJxlRoundTrip();
    void exifTiffForJxl();
    void deflateFloatPredictor();
    void deflateIntPredictor();
};

void TestHdrMerge::exifExposureAndMiddle()
{
    QCOMPARE(HdrMerge::exifExposure(0.01, 100, 8.0), 0.01 * 100 / 64.0);
    QCOMPARE(HdrMerge::exifExposure(0.0, 100, 8.0), 0.0);          // no shutter: none
    QCOMPARE(HdrMerge::exifExposure(0.01, 0, 0), 0.01 * 100);      // missing: assumed
    /* Odd count: the middle; even: the darker of the middle two; none counts darkest. */
    QCOMPARE(HdrMerge::middle({4.0, 1.0, 0.25}), 1);
    QCOMPARE(HdrMerge::middle({4.0, 1.0, 0.25, 16.0}), 1);
    QCOMPARE(HdrMerge::middle({0.0, 2.0, 1.0}), 2);
}

void TestHdrMerge::clipMaskGrowsAndHonorsSensorClip()
{
    std::vector<float> rgb(std::size_t(W) * H * 3, 0.5f);
    rgb[(std::size_t(100) * W + 100) * 3 + 1] = 0.99f;              // one clipped green
    std::vector<uint8_t> m = HdrMerge::clipMask(rgb.data(), W, H, kWhite);
    QCOMPARE(int(m[std::size_t(100) * W + 100]), 1);
    QCOMPARE(int(m[std::size_t(102) * W + 98]), 1);                  // within kGrow
    QCOMPARE(int(m[std::size_t(103) * W + 100]), 0);                 // past it
    /* A camera that saturates at 0.85 of its white: 0.84 is clipped there. */
    std::vector<float> low(std::size_t(W) * H * 3, 0.3f);
    low[(std::size_t(10) * W + 10) * 3] = 0.84f;
    const float sensor[3] = {0.85f, 1.0f, 1.0f};
    QCOMPARE(int(HdrMerge::clipMask(low.data(), W, H, kWhite)[std::size_t(10) * W + 10]), 0);
    QCOMPARE(int(HdrMerge::clipMask(low.data(), W, H, sensor)[std::size_t(10) * W + 10]), 1);
    /* Not finite (outside a resampled frame) is clipped. */
    low[(std::size_t(20) * W + 20) * 3 + 2] = std::numeric_limits<float>::quiet_NaN();
    QCOMPARE(int(HdrMerge::clipMask(low.data(), W, H, kWhite)[std::size_t(20) * W + 20]), 1);
}

void TestHdrMerge::measuredExposureBeatsExif()
{
    /* EXIF says 4x; the shutter actually gave 4.16x. */
    const std::vector<float> s = scene();
    const std::vector<float> ref = shoot(s, 64.0, 1.0f, 1);
    const std::vector<float> bright = shoot(s, 64.0 * 4.16, 1.0f, 2);
    const auto rm = HdrMerge::clipMask(ref.data(), W, H, kWhite);
    const auto bm = HdrMerge::clipMask(bright.data(), W, H, kWhite);
    const HdrMerge::Measured m = HdrMerge::refineExposure(ref.data(), rm.data(),
                                                          bright.data(), bm.data(),
                                                          std::size_t(W) * H);
    QVERIFY(m.valid);
    QVERIFY2(std::abs(m.ratio / 4.16 - 1.0) < 0.005,
             qPrintable(QString("measured %1, true 4.16").arg(m.ratio)));
}

void TestHdrMerge::mergeRecoversSceneWithLessNoise()
{
    const std::vector<float> s = scene();
    const double es[3] = {64.0 / 4, 64.0, 64.0 * 4};               // -2, 0, +2 EV
    std::vector<std::vector<float>> f;
    for (int k = 0; k < 3; ++k) f.push_back(shoot(s, es[k], 1.0f, 10 + k));
    std::vector<std::vector<uint8_t>> m;
    for (int k = 0; k < 3; ++k) m.push_back(HdrMerge::clipMask(f[k].data(), W, H, kWhite));
    const std::size_t n = std::size_t(W) * H;

    HdrMerge::Accumulator acc(W, H);
    HdrMerge::PairNoise pairs;
    const int ref = 1;
    double e[3] = {0, 1, 0};
    for (int k : {2, 0}) {
        const HdrMerge::Measured mm = HdrMerge::refineExposure(
            f[ref].data(), m[ref].data(), f[k].data(), m[k].data(), n);
        QVERIFY(mm.valid);
        e[k] = mm.ratio;
        pairs.add(f[ref].data(), m[ref].data(), f[k].data(), m[k].data(), n, e[k], 1.0);
    }
    QVERIFY(std::abs(e[2] / 4.0 - 1.0) < 0.01);
    QVERIFY(std::abs(e[0] / 0.25 - 1.0) < 0.01);
    HdrMerge::Noise sensor;
    QVERIFY(pairs.fit(sensor));
    QVERIFY2(sensor.shot > 1e-5f && sensor.shot < 4e-5f,
             qPrintable(QString("shot %1, true 2e-5").arg(sensor.shot)));
    acc.add({f[2].data(), m[2].data(), e[2], sensor});
    acc.add({f[ref].data(), m[ref].data(), 1.0, sensor});
    const HdrMerge::Frame darkest{f[0].data(), m[0].data(), e[0], sensor};
    acc.add(darkest);
    acc.fillClipped(darkest);
    const std::vector<float> merged = acc.finish();

    /* Where the darkest frame holds the scene, the merge is the scene on the reference's
       scale, a few percent at most (noise); in the deep shadows, quieter than the
       reference alone. */
    double worst = 0.0;
    double mergedErr = 0.0, refErr = 0.0;
    int shadow = 0;
    for (int y = 40; y < H - 40; y += 3)
        for (int x = 0; x < W; x += 3) {
            const std::size_t i = (std::size_t(y) * W + x) * 3 + 1;
            const double truth = s[i] * 64.0;
            if (truth > 0.05 && truth * 0.25 < 0.9)
                worst = std::max(worst, std::abs(merged[i] / truth - 1.0));
            if (truth > 1e-3 && truth < 4e-3) {
                mergedErr += std::pow(merged[i] - truth, 2);
                refErr += std::pow(f[ref][i] - truth, 2);
                ++shadow;
            }
        }
    QVERIFY2(worst < 0.05, qPrintable(QString("worst relative error %1").arg(worst)));
    QVERIFY(shadow > 100);
    QVERIFY2(mergedErr < refErr / 4.0,
             qPrintable(QString("shadow MSE %1 vs reference %2").arg(mergedErr).arg(refErr)));
}

void TestHdrMerge::allClippedTakesDarkest()
{
    /* Two frames, both clipped on the right: the darkest's own value, on the
       reference's scale, stands there. */
    std::vector<float> ref(std::size_t(W) * H * 3, 0.2f), dark(ref.size(), 0.05f);
    for (int y = 0; y < H; ++y)
        for (int x = W - 50; x < W; ++x)
            for (int c = 0; c < 3; ++c) {
                ref[(std::size_t(y) * W + x) * 3 + c] = 1.0f;
                dark[(std::size_t(y) * W + x) * 3 + c] = 1.3f;   // rebuilt past white
            }
    const auto rm = HdrMerge::clipMask(ref.data(), W, H, kWhite);
    const auto dm = HdrMerge::clipMask(dark.data(), W, H, kWhite);
    HdrMerge::Accumulator acc(W, H);
    acc.add({ref.data(), rm.data(), 1.0, HdrMerge::Noise::assumed()});
    const HdrMerge::Frame d{dark.data(), dm.data(), 0.25, HdrMerge::Noise::assumed()};
    acc.add(d);
    const std::size_t set = acc.fillClipped(d);
    QVERIFY(set >= std::size_t(50) * H);
    std::vector<float> out = acc.finish();
    QCOMPARE(out[(std::size_t(10) * W + W - 1) * 3], 1.3f / 0.25f);
    QVERIFY(std::abs(out[(std::size_t(10) * W + 10) * 3] - 0.2f) < 1e-4f);
    /* The bound: nothing over the darkest's brightest over its exposure. */
    out[0] = 1e6f;
    QCOMPARE(int(HdrMerge::holdTo(out, 1.3f / 0.25f)), 1);
    const float gains[3] = {2.0f, 1.0f, 1.5f};
    QCOMPARE(HdrMerge::headroom(out, gains), 1.3f / 0.25f * 2.0f);
}

void TestHdrMerge::noiseProfileIsALine()
{
    const HdrMerge::Noise n{2e-5f, 6e-8f};
    const std::vector<std::pair<double, HdrMerge::Noise>> frames{{0.25, n}, {1.0, n},
                                                                 {4.0, n}};
    const std::array<double, 2> p = HdrMerge::noiseProfile(frames, 8.0f);
    QVERIFY(p[0] > 0.0);
    QVERIFY(p[1] >= 0.0);
    /* Within a factor of four of the true variance at mid grey (the step where a frame
       drops out keeps a line from doing better). */
    const double y = 0.18 / 8.0;
    const double truth = HdrMerge::varianceAt(frames, y * 8.0) / 64.0;
    const double line = p[0] * y + p[1];
    QVERIFY2(line / truth < 4.0 && truth / line < 4.0,
             qPrintable(QString("line %1, true %2").arg(line).arg(truth)));
}

void TestHdrMerge::alignFindsAMove()
{
    const std::vector<float> s = scene();
    const std::vector<float> ref = shoot(s, 64.0, 1.0f, 30);
    const std::vector<float> moved = shifted(shoot(s, 64.0 * 4, 1.0f, 31), 3.4, -2.1);
    const MergeAlign::Result r = MergeAlign::checkMoved(ref.data(), moved.data(), W, H, 4.0);
    QVERIFY2(r.fitted, r.note.c_str());
    QVERIFY2(r.believed, r.note.c_str());
    /* warp maps reference coordinates into the frame: a frame shifted by (+3.4, -2.1)
       holds reference pixel x at x + 3.4 -- at the centre and at every corner. */
    for (const auto &[x, y] : {std::pair{W / 2.0, H / 2.0}, std::pair{0.0, 0.0},
                               std::pair{double(W), 0.0}, std::pair{0.0, double(H)},
                               std::pair{double(W), double(H)}}) {
        const double d = r.warp(2, 0) * x + r.warp(2, 1) * y + r.warp(2, 2);
        const double fx = (r.warp(0, 0) * x + r.warp(0, 1) * y + r.warp(0, 2)) / d;
        const double fy = (r.warp(1, 0) * x + r.warp(1, 1) * y + r.warp(1, 2)) / d;
        QVERIFY2(std::abs(fx - x - 3.4) < 0.25 && std::abs(fy - y + 2.1) < 0.25,
                 qPrintable(QString("(%1, %2) found at (%3, %4)").arg(x).arg(y).arg(fx)
                                .arg(fy)));
    }
    std::vector<float> back = moved;
    std::vector<uint8_t> mask;
    MergeAlign::resample(back, mask, W, H, r.warp, kWhite);
    /* Put back, it measures and lines up with the reference again. */
    const auto rm = HdrMerge::clipMask(ref.data(), W, H, kWhite);
    const HdrMerge::Measured m = HdrMerge::refineExposure(ref.data(), rm.data(), back.data(),
                                                          mask.data(), std::size_t(W) * H);
    QVERIFY(m.valid);
    QVERIFY(std::abs(m.ratio / 4.0 - 1.0) < 0.01);
    QCOMPARE(int(mask[0]), 1);      // the uncovered corner is masked, not merged
}

void TestHdrMerge::alignLeavesAStillFrame()
{
    const std::vector<float> s = scene();
    const std::vector<float> ref = shoot(s, 64.0, 1.0f, 40);
    const std::vector<float> still = shoot(s, 16.0, 1.0f, 41);
    const MergeAlign::Result r = MergeAlign::checkMoved(ref.data(), still.data(), W, H, 0.25);
    QVERIFY(!r.believed);
}

/* A tilted camera: the frame is the reference under a homography (a shift, a turn, a
   scale that differs across the frame, its corners moving 3-5 px each in different
   directions, which no shift and turn follows). Every corner is found to under half a
   pixel, and put back the frame lines up. */
void TestHdrMerge::alignFollowsAKeystone()
{
    const cv::Matx33d truth(1.010, -0.004, 5.0,
                            0.006, 1.004, -3.0,
                            1.6e-5, 9e-6, 1.0);         // reference -> frame
    const std::vector<float> s = scene();
    const std::vector<float> ref = shoot(s, 64.0, 1.0f, 50);
    std::vector<float> shot = shoot(s, 64.0 * 4, 1.0f, 51);
    std::vector<float> moved(shot.size());
    {
        const cv::Mat src(H, W, CV_32FC3, shot.data());
        cv::Mat dst(H, W, CV_32FC3, moved.data());
        /* dst(truth * p) = src(p): the frame holds reference pixel p at truth * p */
        cv::warpPerspective(src, dst, cv::Mat(truth), dst.size(), cv::INTER_CUBIC,
                            cv::BORDER_REPLICATE);
    }
    const MergeAlign::Result r = MergeAlign::checkMoved(ref.data(), moved.data(), W, H, 4.0);
    QVERIFY2(r.fitted && r.believed, r.note.c_str());
    auto map = [](const cv::Matx33d &t, double x, double y) {
        const double d = t(2, 0) * x + t(2, 1) * y + t(2, 2);
        return std::pair{(t(0, 0) * x + t(0, 1) * y + t(0, 2)) / d,
                         (t(1, 0) * x + t(1, 1) * y + t(1, 2)) / d};
    };
    double worst = 0.0;
    for (double x : {0.0, double(W)})
        for (double y : {0.0, double(H)}) {
            const auto [ax, ay] = map(r.warp, x, y);
            const auto [tx, ty] = map(truth, x, y);
            worst = std::max(worst, std::hypot(ax - tx, ay - ty));
        }
    QVERIFY2(worst < 0.5, qPrintable(QString("corner off by %1 px (%2)").arg(worst)
                                         .arg(QString::fromStdString(r.note))));
    std::vector<float> back = moved;
    std::vector<uint8_t> mask;
    MergeAlign::resample(back, mask, W, H, r.warp, kWhite);
    const auto rm = HdrMerge::clipMask(ref.data(), W, H, kWhite);
    const HdrMerge::Measured m = HdrMerge::refineExposure(ref.data(), rm.data(), back.data(),
                                                          mask.data(), std::size_t(W) * H);
    QVERIFY(m.valid);
    QVERIFY(std::abs(m.ratio / 4.0 - 1.0) < 0.01);
}

void TestHdrMerge::dngRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("merge-HDR.dng");

    std::vector<float> rgb(std::size_t(W) * H * 3);
    for (std::size_t i = 0; i < rgb.size(); ++i)
        rgb[i] = float(std::exp2(-16.0 + 16.0 * double(i % 9973) / 9973.0));
    QImage preview(W, H, QImage::Format_RGB888);
    preview.fill(Qt::darkCyan);

    DngWriter::Linear lin;
    lin.width = W;
    lin.height = H;
    lin.rgb = rgb.data();
    lin.xyzToCam[0][0] = 0.75f;
    lin.xyzToCam[0][1] = -0.25f;
    lin.asShotNeutral[0] = 0.5f;
    lin.asShotNeutral[2] = 0.625f;
    lin.baselineExposure = 3.25f;
    lin.hasNoiseProfile = true;
    lin.noiseProfile[0] = 1.5e-5;
    lin.noiseProfile[1] = 2.5e-9;
    lin.make = "Sony";
    lin.model = "ILCE-7RM5";
    lin.orientation = 6;
    lin.exposureTime = 0.01;
    lin.iso = 400;
    lin.preview = preview;
    lin.compress = false;
    QString err;
    QVERIFY2(DngWriter::WriteLinear(path, lin, &err), qPrintable(err));
    QVERIFY(!QFileInfo::exists(path + ".part"));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    TiffWalk::Reader r;
    QVERIFY(r.init(&file));
    TiffWalk::Ifd ifd0;
    QList<quint32> subs;
    quint32 next = 0;
    QVERIFY(r.readIfd(r.firstIfd(), ifd0, subs, next));
    QCOMPARE(subs.size(), 2);
    QVERIFY(std::abs(r.reals(ifd0[50730]).value(0) - 3.25) < 1e-5);    // BaselineExposure
    QVERIFY(std::abs(r.reals(ifd0[50721]).value(1) + 0.25) < 1e-5);    // ColorMatrix1
    QVERIFY(std::abs(r.reals(ifd0[50728]).value(2) - 0.625) < 1e-5);   // AsShotNeutral
    QCOMPARE(int(r.scalar(ifd0[274])), 6);
    QCOMPARE(int(r.scalar(ifd0[254])), 1);                             // IFD 0: thumb
    file.seek(r.scalar(ifd0[273]));
    QCOMPARE(file.read(2), QByteArray("\xFF\xD8", 2));                 // a JPEG

    TiffWalk::Ifd raw, prev;
    QList<quint32> none;
    QVERIFY(r.readIfd(subs[0], raw, none, next));
    QVERIFY(r.readIfd(subs[1], prev, none, next));
    QCOMPARE(int(r.scalar(raw[262])), 34892);                          // Linear Raw
    QCOMPARE(int(r.scalar(raw[339])), 3);                              // float
    QCOMPARE(int(r.scalar(raw[258])), 16);                             // half
    QCOMPARE(int(r.scalar(raw[256])), W);
    QVERIFY(std::abs(r.reals(raw[51041]).value(0) - 1.5e-5) < 1e-12);  // NoiseProfile
    QCOMPARE(int(r.scalar(prev[256])), W);                             // full size
    file.seek(r.scalar(prev[273]));
    QCOMPARE(file.read(2), QByteArray("\xFF\xD8", 2));

    /* The samples, exact to a half. */
    const QVector<quint32> offs = r.u32s(raw[273]);
    const QVector<quint32> lens = r.u32s(raw[279]);
    const int rps = int(r.scalar(raw[278]));
    QCOMPARE(rps, DngWriter::RowsPerStrip(W));
    double worst = 0.0;
    for (int s = 0; s < offs.size(); ++s) {
        file.seek(offs[s]);
        const QByteArray b = file.read(lens[s]);
        std::vector<float> got(std::size_t(b.size()) / 2);
        DngFloat::Samples(reinterpret_cast<const uchar *>(b.constData()), got.size(), 16,
                          r.big(), got.data());
        const std::size_t base = std::size_t(s) * rps * W * 3;
        for (std::size_t i = 0; i < got.size(); ++i) {
            const float want = float(qfloat16(rgb[base + i]));
            worst = std::max(worst, double(std::abs(got[i] - want)));
        }
    }
    QCOMPARE(worst, 0.0);
}

/* A panorama's DNG (ImageMerge/panomergejob.cpp): the canvas handed over as halves
   already scaled, its transparency mask (a SubIFD of Deflate strips between the image and
   the preview) and Lightroom's crop in an XMP packet in IFD 0. */
void TestHdrMerge::dngHalfMaskAndXmp()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("pano.dng");
    const int w = 700, h = 450;
    std::vector<qfloat16> half(std::size_t(w) * h * 3);
    std::vector<uint8_t> mask(std::size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            for (int c = 0; c < 3; ++c)
                half[(std::size_t(y) * w + x) * 3 + c] = qfloat16(0.001f * float((x + y + c) % 997));
            /* An elliptic picture in its rectangle. */
            const double ex = (x - w / 2.0) / (w / 2.0), ey = (y - h / 2.0) / (h / 2.0);
            mask[std::size_t(y) * w + x] = ex * ex + ey * ey <= 1.0 ? 255 : 0;
        }
    const QByteArray xmp("<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"><crs:HasCrop>True"
                         "</crs:HasCrop></x:xmpmeta>");
    QImage preview(w, h, QImage::Format_RGB888);
    preview.fill(Qt::darkCyan);
    DngWriter::Linear lin;
    lin.width = w;
    lin.height = h;
    lin.half = reinterpret_cast<const uint16_t *>(half.data());
    lin.scale = 99.0f;                              // ignored for halves
    lin.mask = mask.data();
    lin.xmp = xmp;
    lin.preview = preview;
    lin.compress = false;
    QString err;
    QVERIFY2(DngWriter::WriteLinear(path, lin, &err), qPrintable(err));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    TiffWalk::Reader r;
    QVERIFY(r.init(&file));
    TiffWalk::Ifd ifd0, raw, msk, prev;
    QList<quint32> subs, none;
    quint32 next = 0;
    QVERIFY(r.readIfd(r.firstIfd(), ifd0, subs, next));
    QCOMPARE(subs.size(), 3);
    QCOMPARE(r.bytes(ifd0[700]), xmp);
    QVERIFY(r.readIfd(subs[0], raw, none, next));
    QVERIFY(r.readIfd(subs[1], msk, none, next));
    QVERIFY(r.readIfd(subs[2], prev, none, next));
    QCOMPARE(int(r.scalar(raw[254])), 0);
    QCOMPARE(int(r.scalar(msk[254])), 4);                              // transparency
    QCOMPARE(int(r.scalar(msk[262])), 4);
    QCOMPARE(int(r.scalar(msk[259])), 8);                              // Deflate
    QCOMPARE(int(r.scalar(prev[254])), 1);

    /* The halves as handed over. */
    {
        const QVector<quint32> offs = r.u32s(raw[273]), lens = r.u32s(raw[279]);
        QByteArray all;
        for (int s = 0; s < offs.size(); ++s) {
            file.seek(offs[s]);
            all.append(file.read(lens[s]));
        }
        QCOMPARE(all.size(), int(half.size() * 2));
        QVERIFY(std::memcmp(all.constData(), half.data(), half.size() * 2) == 0);
    }
    /* The mask, inflated strip by strip. */
    {
        const QVector<quint32> offs = r.u32s(msk[273]), lens = r.u32s(msk[279]);
        const int rps = int(r.scalar(msk[278]));
        QByteArray all;
        for (int s = 0; s < offs.size(); ++s) {
            file.seek(offs[s]);
            const int rows = std::min(rps, h - s * rps);
            QByteArray z;
            const quint32 n = quint32(rows * w);
            z.append(char(n >> 24)).append(char(n >> 16)).append(char(n >> 8)).append(char(n));
            z.append(file.read(lens[s]));
            all.append(qUncompress(z));
        }
        QCOMPARE(all.size(), int(mask.size()));
        QVERIFY(std::memcmp(all.constData(), mask.data(), mask.size()) == 0);
    }
}

/* The compressed form: lossless JPEG XL tiles (DNG 1.7), partial tiles at the right and
   bottom edges, the writer's scale applied, and the previews asked for only after the
   image is written. Every tile decodes to the very halves written. */
void TestHdrMerge::dngJxlRoundTrip()
{
    if (!DngWriter::CanCompress()) QSKIP("built without libjxl");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("merge-HDR.dng");
    const int w = DngWriter::kTile + 188, h = DngWriter::kTile + 18;    // 2 x 2 tiles
    std::vector<float> rgb(std::size_t(w) * h * 3);
    for (std::size_t i = 0; i < rgb.size(); ++i)
        rgb[i] = float(std::exp2(-16.0 + 17.0 * double(i % 9973) / 9973.0));

    DngWriter::Linear lin;
    lin.width = w;
    lin.height = h;
    lin.rgb = rgb.data();
    lin.scale = 0.5f;
    lin.compress = true;
    bool asked = false;
    lin.previews = [&asked, w, h]() {
        asked = true;
        QImage img(w, h, QImage::Format_RGB888);
        img.fill(Qt::darkCyan);
        return DngWriter::EncodePreviews(img);
    };
    QString err;
    DngWriter::WriteStats ws;
    QVERIFY2(DngWriter::WriteLinear(path, lin, &err, {}, &ws), qPrintable(err));
    QVERIFY(asked);
    QVERIFY(ws.compressed);
    QVERIFY(ws.bytes < qint64(w) * h * 6);          // smaller than the halves

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    TiffWalk::Reader r;
    QVERIFY(r.init(&file));
    TiffWalk::Ifd ifd0, raw, prev;
    QList<quint32> subs, none;
    quint32 next = 0;
    QVERIFY(r.readIfd(r.firstIfd(), ifd0, subs, next));
    QCOMPARE(subs.size(), 2);
    QCOMPARE(int(r.u32s(ifd0[50706]).value(1)), 7);                    // DNG 1.7
    file.seek(r.scalar(ifd0[273]));
    QCOMPARE(file.read(2), QByteArray("\xFF\xD8", 2));               // the thumb
    QVERIFY(r.readIfd(subs[0], raw, none, next));
    QVERIFY(r.readIfd(subs[1], prev, none, next));
    QCOMPARE(int(r.scalar(raw[259])), 52546);                          // JPEG XL
    QCOMPARE(int(r.scalar(raw[322])), DngWriter::kTile);
    QCOMPARE(int(r.scalar(prev[256])), w);
    file.seek(r.scalar(prev[273]));
    QCOMPARE(file.read(2), QByteArray("\xFF\xD8", 2));

    const QVector<quint32> offs = r.u32s(raw[324]);
    const QVector<quint32> lens = r.u32s(raw[325]);
    const int T = DngWriter::kTile, across = (w + T - 1) / T;
    QCOMPARE(offs.size(), across * ((h + T - 1) / T));
    double worst = 0.0;
    for (int t = 0; t < offs.size(); ++t) {
        file.seek(offs[t]);
        const QByteArray b = file.read(lens[t]);
        std::vector<float> got;
        int tw = 0, th = 0;
        QVERIFY2(DngJxl::Decode(reinterpret_cast<const uint8_t *>(b.constData()),
                                std::size_t(b.size()), 3, got, tw, th, &err),
                 qPrintable(err));
        QCOMPARE(tw, T);
        QCOMPARE(th, T);
        const int x0 = (t % across) * T, y0 = (t / across) * T;
        for (int y = 0; y < std::min(T, h - y0); ++y)
            for (int x = 0; x < std::min(T, w - x0); ++x)
                for (int c = 0; c < 3; ++c) {
                    const float src = rgb[(std::size_t(y0 + y) * w + x0 + x) * 3 + c];
                    const float want = float(qfloat16(src * 0.5f));
                    const float g = got[(std::size_t(y) * T + x) * 3 + c];
                    worst = std::max(worst, double(std::abs(g - want)));
                }
    }
    QCOMPARE(worst, 0.0);
}

/* The Exif block of the merge's JPEG XL (DngWriter::ExifTiff): IFD 0's camera and
   orientation, the Exif IFD's exposure, and IFD 1's JPEG thumbnail where its offset
   says, as Jxl::ParseMetadata and Thumb::loadFromJxl read them. */
void TestHdrMerge::exifTiffForJxl()
{
    DngWriter::Linear lin;
    lin.make = "Sony";
    lin.model = "ILCE-7RM5";
    lin.orientation = 8;
    lin.exposureTime = 0.01;
    lin.iso = 200;
    QImage thumb(512, 341, QImage::Format_RGB888);
    thumb.fill(Qt::darkCyan);
    const DngWriter::Previews pv = DngWriter::EncodePreviews(thumb, thumb);
    QCOMPARE(pv.thumbSize, QSize(512, 341));
    const QByteArray tiff = DngWriter::ExifTiff(lin, pv.thumbJpg, pv.thumbSize);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.filePath("exif.tif"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(tiff);
    file.close();
    QVERIFY(file.open(QIODevice::ReadOnly));
    TiffWalk::Reader r;
    QVERIFY(r.init(&file));
    TiffWalk::Ifd ifd0, exif, ifd1;
    QList<quint32> subs;
    quint32 next = 0, none = 0;
    QVERIFY(r.readIfd(r.firstIfd(), ifd0, subs, next));
    QCOMPARE(int(r.scalar(ifd0[274])), 8);
    QVERIFY(ifd0.contains(271));
    QVERIFY(r.readIfd(r.scalar(ifd0[34665]), exif, subs, none));
    QCOMPARE(int(r.scalar(exif[34855])), 200);
    QVERIFY(next != 0);
    QVERIFY(r.readIfd(next, ifd1, subs, none));
    const quint32 at = r.scalar(ifd1[513]), len = r.scalar(ifd1[514]);
    QCOMPARE(qsizetype(len), pv.thumbJpg.size());
    QCOMPARE(tiff.mid(at, len), pv.thumbJpg);

    /* no thumbnail: no IFD 1 */
    const QByteArray bare = DngWriter::ExifTiff(lin, QByteArray(), QSize());
    QVERIFY(bare.size() < tiff.size() - pv.thumbJpg.size());
}

/* A zlib stream as a DNG holds it: qCompress less its 4-byte length prefix. */
static QByteArray zlibStream(const QByteArray &raw)
{
    return qCompress(raw).mid(4);
}

void TestHdrMerge::deflateFloatPredictor()
{
    /* Half-float RGB rows, encoded as the writer does: planes most significant byte
       first, then byte differences along the row (Adobe TIFF Tech Note 3), deflated.
       Little-endian file, as greycard writes it; predictor 3 and DNG's X2. */
    const int W = 37, H = 5, spp = 3, bps = 2;
    for (int predictor : {3, 34894}) {
        const int stride = spp * DngDeflate::PredictorFactor(predictor);
        std::vector<qfloat16> want(size_t(W) * H * spp);
        for (size_t k = 0; k < want.size(); ++k)
            want[k] = qfloat16(float(std::sin(double(k) * 0.37) * 3.0 + 3.1));
        QByteArray enc;
        const size_t wc = size_t(W) * spp, rowBytes = wc * bps;
        for (int y = 0; y < H; ++y) {
            std::vector<uchar> planes(rowBytes);
            for (size_t s = 0; s < wc; ++s) {
                quint16 u;
                std::memcpy(&u, &want[y * wc + s], 2);
                planes[s] = uchar(u >> 8);           // most significant plane first
                planes[wc + s] = uchar(u & 0xff);
            }
            for (size_t i = rowBytes - 1; i >= size_t(stride); --i)
                planes[i] = uchar(planes[i] - planes[i - stride]);
            enc.append(reinterpret_cast<const char *>(planes.data()), qsizetype(rowBytes));
        }
        const QByteArray z = zlibStream(enc);
        QByteArray dec = DngDeflate::Inflate(reinterpret_cast<const uchar *>(z.constData()),
                                             size_t(z.size()), rowBytes * H);
        QCOMPARE(dec.size(), enc.size());
        DngDeflate::UndoFloatPredictor(reinterpret_cast<uchar *>(dec.data()), H, W, spp,
                                       bps, predictor);
        std::vector<float> got(want.size());
        DngFloat::Samples(reinterpret_cast<const uchar *>(dec.constData()), got.size(), 16,
                          Q_BYTE_ORDER == Q_BIG_ENDIAN, got.data());
        for (size_t k = 0; k < got.size(); ++k)
            QCOMPARE(got[k], float(want[k]));
    }
}

void TestHdrMerge::deflateIntPredictor()
{
    const int W = 29, H = 3, spp = 3;
    for (int predictor : {2, 34893}) {
        const size_t wc = size_t(W) * spp;
        const size_t stride = size_t(spp) * DngDeflate::PredictorFactor(predictor);
        std::vector<quint16> want(wc * H), diff(wc * H);
        for (size_t k = 0; k < want.size(); ++k) want[k] = quint16((k * 2654435761u) >> 7);
        for (int y = 0; y < H; ++y)
            for (size_t i = 0; i < wc; ++i)
                diff[y * wc + i] = i < stride ? want[y * wc + i]
                    : quint16(want[y * wc + i] - want[y * wc + i - stride]);
        QByteArray enc(reinterpret_cast<const char *>(diff.data()),
                       qsizetype(diff.size() * 2));
        const QByteArray z = zlibStream(enc);
        QByteArray dec = DngDeflate::Inflate(reinterpret_cast<const uchar *>(z.constData()),
                                             size_t(z.size()), size_t(enc.size()));
        QCOMPARE(dec.size(), enc.size());
        std::vector<quint16> got(want.size());
        std::memcpy(got.data(), dec.constData(), size_t(dec.size()));
        DngDeflate::UndoIntPredictor(got.data(), H, W, spp, predictor);
        QVERIFY(got == want);
    }
}

QTEST_MAIN(TestHdrMerge)
#include "tst_hdrmerge.moc"
