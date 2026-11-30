/*
    Greycard trial C4 -- Camera Match (Develop/CameraMatch/cameramatch.h): the fit of a
    camera's picture style, written as a DCP.

    WHY THIS TEST EXISTS. The fit is only worth anything if (a) the profile it writes
    renders what the fit thinks it renders -- the ForwardMatrix composition, the
    LookTable's indexing, the curve's knee -- and (b) it generalizes rather than
    memorizes. So the frames here are SYNTHETIC with a known answer: a "camera" whose
    style is itself a Camera Match profile (a matrix, a hue-twisting table, an S-curve
    and an exposure offset), its JPEG made by rendering the blocks through that profile
    with the real render. The fit must find a look that renders those frames, HELD OUT,
    far closer than Winnow Standard does. Also pinned: neutrals stay neutral through the
    composed ForwardMatrix, the .dcp round trip, the monochrome detection, and that Auto
    tone mapping takes a Camera Match profile's own curve only while the trials are on.
*/

#include <QtTest>
#include <cmath>
#include <random>

#include "Develop/CameraMatch/cameramatch.h"
#include "Develop/cameraprofile.h"
#include "Develop/cameraprofilestore.h"
#include "Develop/colorspace.h"
#include "Develop/develop.h"
#include "Develop/editparams.h"
#include "Develop/greycard.h"
#include "Develop/huesatmap.h"
#include "Develop/outputtransform.h"
#include "Develop/whitebalance.h"
#include "Develop/workingimage.h"
#include "ImageFormats/Dcp/dcpwriter.h"
#include "ImageFormats/Raw/cameramatrix.h"

using namespace CameraMatch;

class TstCameraMatch : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void forwardMatrixHoldsNeutral();
    void identityLookKeepsTheInputMatrix();
    void dcpRoundTrip();
    void fitRecoversASyntheticStyle();
    void monochromeIsDetected();
    void autoTakesTheProfileCurve();

private:
    bool savedRory = false;
    G::Greycard savedGreycard;

    static CameraColor sonyCam(float kelvin = 5200.0f);
    static Look truthLook();
    static std::vector<Frame> frames(const std::shared_ptr<const Dcp::Profile> &truth,
                                     int n, int blocks, unsigned seed, bool grey = false);
};

void TstCameraMatch::initTestCase()
{
    savedRory = G::isRory;
    savedGreycard = G::greycard;
    G::isRory = true;
    G::greycard.enabled = true;
    /* The output finish the fit is scored through: keep it the shipping one so the
       numbers here do not move with the C3 trial. */
    G::greycard.gamutOp = false;
}

void TstCameraMatch::cleanupTestCase()
{
    G::isRory = savedRory;
    G::greycard = savedGreycard;
    G::Greycard::holdA.store(false);
}

CameraColor TstCameraMatch::sonyCam(float kelvin)
{
    CameraColor cam;
    cam.valid = true;
    cam.cameraModel = QStringLiteral("Sony ILCE-1");
    if (!xyzToCamForModel(cam.cameraModel, cam.xyzToCam)) return cam;
    double xyz[3], n[3];
    WhiteBalance::illuminantXYZ(kelvin, 0.0f, xyz);
    for (int i = 0; i < 3; ++i)
        n[i] = cam.xyzToCam[i][0] * xyz[0] + cam.xyzToCam[i][1] * xyz[1] +
               cam.xyzToCam[i][2] * xyz[2];
    for (int i = 0; i < 3; ++i) cam.asShotMul[i] = float(n[1] / n[i]);
    return cam;
}

/* A plausible style: more saturation, warm hues pushed toward orange, blues toward
   cyan, saturated colors a little darker, an S-curve, 0.3 EV darker. */
Look TstCameraMatch::truthLook()
{
    Look l;
    const double k = 0.10;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) l.m[i][j] = (i == j ? 1.0 + k : 0.0) - k / 3.0;
    Dcp::Table3D &t = l.table;
    t.hueDivs = kHueDivs;
    t.satDivs = kSatDivs;
    t.valDivs = kValDivs;
    t.encoding = HueSatMap::kEncodingSrgb;
    t.v.resize(size_t(t.entries()) * 3);
    for (int v = 0; v < kValDivs; ++v)
        for (int h = 0; h < kHueDivs; ++h)
            for (int s = 0; s < kSatDivs; ++s) {
                const double hue = 360.0 * h / kHueDivs, sat = double(s) / (kSatDivs - 1);
                float *e = &t.v[size_t((v * kHueDivs + h) * kSatDivs + s) * 3];
                e[0] = float(s == 0 ? 0.0 : 6.0 * std::sin(hue * M_PI / 180.0) * sat);
                e[1] = float(s == 0 ? 1.0 : 1.0 + 0.08 * sat);
                e[2] = float(s == 0 ? 1.0 : 1.0 - 0.06 * sat);
            }
    /* An S-curve on encoded values, as pairs. */
    for (int j = 0; j <= 32; ++j) {
        const double a = j / 32.0;
        const double g = a + 0.08 * std::sin(2.0 * M_PI * a) * (1.0 - a);
        auto dec = [](double v) {
            return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        };
        l.curve.push_back(float(dec(a)));
        l.curve.push_back(float(dec(std::clamp(g, 0.0, 1.0))));
    }
    l.exposureOffset = -0.3f;
    return l;
}

std::vector<Frame> TstCameraMatch::frames(const std::shared_ptr<const Dcp::Profile> &truth,
                                          int n, int blocks, unsigned seed, bool grey)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    float s2w[3][3];
    ColorSpaceMath::matrixF(ColorSpaceMath::ColorSpace::LinearSRGB, ColorSpaceMath::kWorking,
                            s2w);
    std::vector<Frame> out;
    for (int f = 0; f < n; ++f) {
        Frame fr;
        fr.path = QString("synthetic%1").arg(f);
        fr.cam = sonyCam(float(4500.0 + 2500.0 * u(rng)));
        fr.base = CameraProfileStore::synthesizeStandard(fr.cam, true);
        if (fr.base) CameraProfile::resolveAsShot(*fr.base, fr.cam);
        const double frameGain = std::exp2(0.6 * (u(rng) - 0.5));  // scene brightness
        for (int b = 0; b < blocks; ++b) {
            /* A third near grey (the curve's samples), the rest any color. */
            const bool nearGrey = u(rng) < 0.33;
            const double L = 0.08 + 0.62 * u(rng);
            double e[3];
            for (double &c : e) c = nearGrey ? L + 0.03 * (u(rng) - 0.5)
                                             : std::clamp(L + 0.5 * (u(rng) - 0.5), 0.03, 0.9);
            double lin[3];
            for (int c = 0; c < 3; ++c)
                lin[c] = (e[c] <= 0.04045 ? e[c] / 12.92
                                          : std::pow((e[c] + 0.055) / 1.055, 2.4)) * frameGain;
            Block bk{};
            for (int i = 0; i < 3; ++i)
                bk.x[i] = float(s2w[i][0] * lin[0] + s2w[i][1] * lin[1] + s2w[i][2] * lin[2]);
            bk.rad = float(0.7 * u(rng));
            fr.blocks.push_back(bk);
        }
        /* The camera: the truth profile through the real render, exposure 0. */
        std::vector<float> y;
        RenderBlocks(fr, truth, 0.0f, y);
        for (size_t b = 0; b < fr.blocks.size(); ++b) {
            float *yy = fr.blocks[b].y;
            for (int c = 0; c < 3; ++c) yy[c] = y[b * 3 + c];
            if (grey) {
                const float g = 0.2126f * yy[0] + 0.7152f * yy[1] + 0.0722f * yy[2];
                yy[0] = yy[1] = yy[2] = g;
            }
        }
        out.push_back(std::move(fr));
    }
    return out;
}

void TstCameraMatch::forwardMatrixHoldsNeutral()
{
    const CameraColor cam = sonyCam();
    const auto base = CameraProfileStore::synthesizeStandard(cam, true);
    QVERIFY(base);
    QVERIFY(base->dual());
    const auto p = MakeProfile(*base, truthLook(), "Standard");
    for (int c = 0; c < 2; ++c) {
        QVERIFY(p->cal[c].haveForward);
        for (int i = 0; i < 3; ++i) {
            const double row = double(p->cal[c].forward.m[i][0]) + p->cal[c].forward.m[i][1] +
                               p->cal[c].forward.m[i][2];
            QVERIFY2(std::fabs(row - ColorSpaceMath::kWhiteD50[i]) < 1e-5,
                     qPrintable(QString("cal %1 row %2 sums to %3").arg(c).arg(i).arg(row)));
        }
    }
    QCOMPARE(p->calibrationSignature, QString(kSignature));
    QCOMPARE(p->name, QString("Camera Match: Standard"));
    /* The color matrices, and so the white balance, are the base's. */
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                QCOMPARE(p->cal[c].color.m[i][j], base->cal[c].color.m[i][j]);
}

void TstCameraMatch::identityLookKeepsTheInputMatrix()
{
    /* M = identity: the composed ForwardMatrix is the base's own derived one, so at
       either illuminant the profile's input matrix IS the base's. */
    const CameraColor cam = sonyCam();
    const auto base = CameraProfileStore::synthesizeStandard(cam, true);
    QVERIFY(base);
    const auto p = MakeProfile(*base, Look(), "Identity");
    for (int c = 0; c < 2; ++c) {
        const float k = Dcp::illuminantKelvin(base->cal[c].illuminant);
        float a[3][3], b[3][3];
        QVERIFY(CameraProfile::camToWorking(*base, k, 0.0f, a));
        QVERIFY(CameraProfile::camToWorking(*p, k, 0.0f, b));
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                QVERIFY2(std::fabs(a[i][j] - b[i][j]) < 1e-4,
                         qPrintable(QString("illuminant %1 [%2][%3]: %4 vs %5")
                                        .arg(k).arg(i).arg(j).arg(a[i][j]).arg(b[i][j])));
    }
}

void TstCameraMatch::dcpRoundTrip()
{
    const auto base = CameraProfileStore::synthesizeStandard(sonyCam(), true);
    QVERIFY(base);
    const auto p = MakeProfile(*base, truthLook(), "Standard");
    QTemporaryDir dir;
    const QString path = dir.filePath("Sony ILCE-1 Standard.dcp");
    QString err;
    QVERIFY2(Dcp::writeFile(*p, path, &err), qPrintable(err));
    Dcp::Profile r;
    QVERIFY2(Dcp::parseFile(path, r, &err), qPrintable(err));
    QCOMPARE(r.name, p->name);
    QCOMPARE(r.calibrationSignature, QString(kSignature));
    QCOMPARE(r.uniqueCameraModel, p->uniqueCameraModel);
    QCOMPARE(r.lookTable.v.size(), p->lookTable.v.size());
    QCOMPARE(r.lookTable.encoding, HueSatMap::kEncodingSrgb);
    QCOMPARE(r.toneCurve.size(), p->toneCurve.size());
    QVERIFY(std::fabs(r.baselineExposureOffset - p->baselineExposureOffset) < 1e-4f);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                QVERIFY(std::fabs(r.cal[c].forward.m[i][j] - p->cal[c].forward.m[i][j]) < 1e-4f);
    const double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    QVERIFY(!LookFromProfile(r, m).mono);
}

void TstCameraMatch::fitRecoversASyntheticStyle()
{
    const auto base = CameraProfileStore::synthesizeStandard(sonyCam(), true);
    QVERIFY(base);
    const std::shared_ptr<const Dcp::Profile> truth = MakeProfile(*base, truthLook(), "Truth");
    const std::vector<Frame> fr = frames(truth, 10, 400, 7);
    QVERIFY(!DetectMono(fr));

    const GroupResult r = FitGroup(fr, "Standard");
    QVERIFY2(r.ok, qPrintable(r.message));
    QCOMPARE(r.folds, 5);
    qInfo("dE Winnow %.4f  fit %.4f  held out %.4f | chroma %.4f / %.4f / %.4f | offset "
          "%+.2f EV", r.dEWinnow, r.dEFit, r.dEHeld, r.dCWinnow, r.dCFit, r.dCHeld,
          double(r.look.exposureOffset));
    /* The style is a real difference from Winnow Standard... */
    QVERIFY(r.dEWinnow > 0.015);
    /* ...and the fit, scored through the real render on frames it never saw, takes
       most of it away. */
    QVERIFY(r.dEHeld < 0.4 * r.dEWinnow);
    QVERIFY(r.dEHeld < 0.012);
    QVERIFY(r.dEFit <= r.dEHeld + 0.002);
    QVERIFY(r.dCHeld < 0.5 * r.dCWinnow);
    /* The scores re-solve exposure per frame, so they do not show the slider at 0. The
       offset does: every synthetic JPEG was made at exposure 0, so under the fitted
       profile (offset baked in) each frame should want ~0 EV. Exposure and the curve
       trade off, so the OFFSET need not be the truth's -0.3 EV; this is what matters. */
    std::vector<float> evs;
    for (const FrameScore &s : r.perFrame) evs.push_back(s.ev);
    std::nth_element(evs.begin(), evs.begin() + evs.size() / 2, evs.end());
    const float medEv = evs[evs.size() / 2];
    qInfo("median per-frame EV under the fit %+.3f", double(medEv));
    QVERIFY2(std::fabs(medEv) < 0.1f, qPrintable(QString("median EV %1").arg(medEv)));
    /* Rows of M sum to one (white held). */
    for (int i = 0; i < 3; ++i)
        QVERIFY(std::fabs(r.look.m[i][0] + r.look.m[i][1] + r.look.m[i][2] - 1.0) < 1e-9);
}

void TstCameraMatch::monochromeIsDetected()
{
    const auto base = CameraProfileStore::synthesizeStandard(sonyCam(), true);
    QVERIFY(base);
    const std::shared_ptr<const Dcp::Profile> truth = MakeProfile(*base, truthLook(), "Truth");
    const std::vector<Frame> fr = frames(truth, 3, 300, 11, /*grey*/true);
    QVERIFY(DetectMono(fr));
    std::vector<float> ev(fr.size(), 0.0f);
    const Look l = FitLook(fr, ev, true);
    QVERIFY(l.mono);
    for (size_t i = 1; i < l.table.v.size(); i += 3) QCOMPARE(l.table.v[i], 0.0f);
    /* Rendered, the fit's output is grey. */
    const auto p = MakeProfile(*base, l, "Monochrome");
    std::vector<float> out;
    QVERIFY(RenderBlocks(fr.front(), p, 0.0f, out));
    double worst = 0.0;
    for (size_t b = 0; b < out.size() / 3; ++b)
        worst = std::max({worst, double(std::fabs(out[b * 3] - out[b * 3 + 1])),
                          double(std::fabs(out[b * 3 + 2] - out[b * 3 + 1]))});
    QVERIFY2(worst < 2e-3, qPrintable(QString("channel spread %1").arg(worst)));
}

void TstCameraMatch::autoTakesTheProfileCurve()
{
    const CameraColor cam0 = sonyCam();
    const auto base = CameraProfileStore::synthesizeStandard(cam0, true);
    QVERIFY(base);
    const std::shared_ptr<const Dcp::Profile> p = MakeProfile(*base, truthLook(), "Std");

    auto render = [&](OutputTransform::ViewTransform vt) {
        WorkingImage img;
        img.width = 64;
        img.height = 1;
        img.rgb.resize(64 * 3);
        for (int i = 0; i < 64; ++i) {
            img.rgb[i * 3 + 0] = 0.01f * i;
            img.rgb[i * 3 + 1] = 0.008f * i;
            img.rgb[i * 3 + 2] = 0.005f * i;
        }
        img.space = ColorSpaceMath::kWorking;
        img.sceneReferred = true;
        img.cam = cam0;
        img.cam.profile = p;
        Develop::ApplyProfileTables(img, EditParams());
        QImage q;
        OutputTransform().ToImage16(img, q, OutputTransform::Space::sRGB, vt);
        return q;
    };
    using VT = OutputTransform::ViewTransform;
    G::Greycard::holdA.store(false);
    QCOMPARE(render(VT::Auto), render(VT::ProfileCurve));
    QVERIFY(render(VT::Auto) != render(VT::Filmic));
    /* Trials held off (A): Auto is Standard roll-off, as for any other profile. */
    G::Greycard::holdA.store(true);
    QCOMPARE(render(VT::Auto), render(VT::Filmic));
    G::Greycard::holdA.store(false);
}

QTEST_MAIN(TstCameraMatch)
#include "tst_cameramatch.moc"
