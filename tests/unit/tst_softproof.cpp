/*
    Greycard F1, soft proofing (Develop/softproof.h).

    Two mechanisms are pinned here, one per kind of target:

    - A MATRIX target (sRGB, Display P3, Adobe RGB, Rec.2020): the loupe renders into the
      space and OutputTransform::ToImage paints the warning grey where the color, in the
      space's linear primaries, is outside it. A Rec.2020 grid is rendered to each space:
      every point well outside is grey, every point well inside is byte-identical to the
      render without the warning (the warning must not move anything else).

    - A PRINTER profile: lcms's proofing transform with GAMUTCHECK. The same grid, encoded
      in Rec.2020, proofed against an sRGB profile written to a file (so the printer path
      runs on a profile whose gamut is known exactly): well outside sRGB marked, well
      inside not, and the proof of an in-gamut color is that color.

    The references restate the matrices from published primaries rather than borrowing
    them from the code under test.
*/
#include <QtTest>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include "Develop/softproof.h"
#include "Develop/outputtransform.h"
#include "Develop/workingimage.h"
#include "Develop/colorspace.h"
#include "Develop/greycard.h"
#include "Lcms2/lcms2.h"

namespace {

constexpr int kSteps = 13;                       // grid points per axis
constexpr int kN = kSteps * kSteps * kSteps;

/* A grid of display-referred linear Rec.2020 colors, one per pixel. */
WorkingImage rec2020Grid()
{
    WorkingImage img;
    img.width = kN;
    img.height = 1;
    img.white = 1.0f;
    img.sceneReferred = false;                   // no view transform: the grid as is
    img.space = ColorSpaceMath::ColorSpace::LinearRec2020;
    img.rgb.reserve(size_t(kN) * 3);
    for (int r = 0; r < kSteps; ++r)
        for (int g = 0; g < kSteps; ++g)
            for (int b = 0; b < kSteps; ++b) {
                img.rgb.push_back(float(r) / (kSteps - 1));
                img.rgb.push_back(float(g) / (kSteps - 1));
                img.rgb.push_back(float(b) / (kSteps - 1));
            }
    return img;
}

/* Rec.2020 -> target linear, from the published matrices (D65 throughout). */
struct M { double m[9]; };
const M kRec2020ToSrgb = {{ 1.6604910, -0.5876411, -0.0728499,
                           -0.1245505,  1.1328999, -0.0083494,
                           -0.0181508, -0.1005789,  1.1187297}};
const M kRec2020ToP3 = {{ 1.3435783, -0.2821797, -0.0613986,
                         -0.0652975,  1.0757879, -0.0104904,
                          0.0028218, -0.0195985,  1.0167767}};
const M kRec2020ToAdobe = {{ 1.1519784, -0.0975031, -0.0544753,
                            -0.1245505,  1.1328999, -0.0083494,
                            -0.0225304, -0.0498065,  1.0723369}};

void apply(const M &m, const float *v, double q[3])
{
    for (int i = 0; i < 3; ++i)
        q[i] = m.m[i * 3] * v[0] + m.m[i * 3 + 1] * v[1] + m.m[i * 3 + 2] * v[2];
}

/* Clearly outside / clearly inside, with a margin either side of the tolerances. */
bool wellOutside(const double q[3])
{
    const double mn = std::min(q[0], std::min(q[1], q[2]));
    return mn < -0.03;      // every grid color is <= 1 in Rec.2020, so the low side
}
bool wellInside(const double q[3])
{
    const double mn = std::min(q[0], std::min(q[1], q[2]));
    const double mx = std::max(q[0], std::max(q[1], q[2]));
    return mn > 0.0 && mx < 0.99;
}

double srgbToLinear(uchar v)
{
    const double e = v / 255.0;
    return e <= 0.04045 ? e / 12.92 : std::pow((e + 0.055) / 1.055, 2.4);
}

bool isAlarm(const uchar *p)
{
    const uchar a = OutputTransform::kGamutAlarmLevel;
    return p[0] == a && p[1] == a && p[2] == a;
}

} // namespace

class TestSoftProof : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { G::greycard.enabled = false; }   // shipping output step
    void matrixWarning_data();
    void matrixWarning();
    void rec2020TargetMarksNothing();
    void printerGamutCheck();
    void printerRowsPrecise();
    void printerNeedsAProfile();
    void usableProfile();
};

void TestSoftProof::matrixWarning_data()
{
    QTest::addColumn<int>("space");
    QTest::newRow("sRGB")  << int(OutputTransform::Space::sRGB);
    QTest::newRow("P3")    << int(OutputTransform::Space::DisplayP3);
    QTest::newRow("Adobe") << int(OutputTransform::Space::AdobeRGB);
}

void TestSoftProof::matrixWarning()
{
    QFETCH(int, space);
    const auto sp = OutputTransform::Space(space);
    const M &m = sp == OutputTransform::Space::sRGB      ? kRec2020ToSrgb
                 : sp == OutputTransform::Space::DisplayP3 ? kRec2020ToP3
                                                           : kRec2020ToAdobe;
    const WorkingImage img = rec2020Grid();
    OutputTransform t;
    QImage plain, warned;
    OutputTransform::Proof alarm;
    alarm.gamutAlarm = true;
    QVERIFY(t.ToImage(img, plain, sp, OutputTransform::ViewTransform::None));
    QVERIFY(t.ToImage(img, warned, sp, OutputTransform::ViewTransform::None, &alarm));

    int outside = 0, inside = 0;
    const uchar *pp = plain.constScanLine(0);
    const uchar *pw = warned.constScanLine(0);
    for (int i = 0; i < kN; ++i) {
        double q[3];
        apply(m, &img.rgb[size_t(i) * 3], q);
        if (wellOutside(q)) {
            ++outside;
            QVERIFY2(isAlarm(pw + i * 3), qPrintable(QString("unmarked out-of-gamut %1 %2 %3")
                                                          .arg(q[0]).arg(q[1]).arg(q[2])));
        }
        else if (wellInside(q)) {
            ++inside;
            QVERIFY2(pw[i * 3] == pp[i * 3] && pw[i * 3 + 1] == pp[i * 3 + 1]
                         && pw[i * 3 + 2] == pp[i * 3 + 2],
                     qPrintable(QString("in-gamut color moved %1 %2 %3")
                                    .arg(q[0]).arg(q[1]).arg(q[2])));
        }
    }
    /* The grid has to exercise both sides, or the test proves nothing. */
    QVERIFY(outside > 50);
    QVERIFY(inside > 50);
}

/* The working space itself: nothing in a 0..1 Rec.2020 grid is outside it. */
void TestSoftProof::rec2020TargetMarksNothing()
{
    const WorkingImage img = rec2020Grid();
    OutputTransform t;
    QImage plain, warned;
    OutputTransform::Proof alarm;
    alarm.gamutAlarm = true;
    QVERIFY(t.ToImage(img, plain, OutputTransform::Space::Rec2020,
                      OutputTransform::ViewTransform::None));
    QVERIFY(t.ToImage(img, warned, OutputTransform::Space::Rec2020,
                      OutputTransform::ViewTransform::None, &alarm));
    QCOMPARE(warned, plain);
    /* And the container is identity-encoded: a primary stays a primary. */
    const int redIdx = (kSteps - 1) * kSteps * kSteps;
    const uchar *p = plain.constScanLine(0) + redIdx * 3;
    QCOMPARE(int(p[0]), 255);
    QCOMPARE(int(p[1]), 0);
    QCOMPARE(int(p[2]), 0);
}

void TestSoftProof::printerGamutCheck()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString icc = dir.filePath("printer-srgb.icc");
    {
        cmsHPROFILE h = cmsCreate_sRGBProfile();
        QVERIFY(h);
        QVERIFY(cmsSaveProfileToFile(h, QFile::encodeName(icc).constData()));
        cmsCloseProfile(h);
    }

    /* The grid encoded in the printer path's container (Rec.2020, sRGB curve), which is
       what the loupe renders while proofing against a printer. */
    const WorkingImage img = rec2020Grid();
    OutputTransform t;
    QImage frame;
    QVERIFY(t.ToImage(img, frame, OutputTransform::Space::Rec2020,
                      OutputTransform::ViewTransform::None));

    SoftProof::Spec spec;
    spec.on = true;
    spec.target = SoftProof::Target::Printer;
    spec.printerProfile = icc;
    spec.intent = SoftProof::Intent::Relative;
    spec.preciseRows = false;                    // the display-boundary path
    QCOMPARE(spec.renderSpace(), OutputTransform::Space::Rec2020);
    QVERIFY(!SoftProof::OutputStepToSrgbForTest(spec).rows);
    QVERIFY(!spec.renderAlarm());                // lcms paints it, not the output stage

    spec.gamutWarning = true;
    const QImage warned = SoftProof::ToSrgbForTest(frame, spec);
    spec.gamutWarning = false;
    const QImage plain = SoftProof::ToSrgbForTest(frame, spec);
    QCOMPARE(warned.size(), frame.size());

    /* The same grid rendered straight to sRGB: what an in-gamut proof must match. */
    QImage direct;
    QVERIFY(t.ToImage(img, direct, OutputTransform::Space::sRGB,
                      OutputTransform::ViewTransform::None));

    int outside = 0, inside = 0;
    const uchar *pw = warned.constScanLine(0);
    const uchar *pp = plain.constScanLine(0);
    const uchar *pd = direct.constScanLine(0);
    for (int i = 0; i < kN; ++i) {
        double q[3];
        apply(kRec2020ToSrgb, &img.rgb[size_t(i) * 3], q);
        /* lcms checks with its own tolerance and on 8-bit input: a wider margin. */
        const double mn = std::min(q[0], std::min(q[1], q[2]));
        if (mn < -0.08) {
            ++outside;
            QVERIFY2(isAlarm(pw + i * 3), qPrintable(QString("unmarked %1 %2 %3")
                                                          .arg(q[0]).arg(q[1]).arg(q[2])));
        }
        else if (mn > 0.02 && std::max(q[0], std::max(q[1], q[2])) < 0.97) {
            ++inside;
            QVERIFY2(!isAlarm(pw + i * 3) || isAlarm(pp + i * 3),
                     qPrintable(QString("marked in-gamut %1 %2 %3")
                                    .arg(q[0]).arg(q[1]).arg(q[2])));
            /* Compared in LINEAR light: the container is 8-bit Rec.2020, and one of its
               levels moves the small channel of a saturated color near the edge by
               ~0.002 linear, which the steep foot of the sRGB curve turns into up to 9
               output levels (measured 2026-11-30: 30 vs 39 at linear 0.013 vs 0.020).
               That is the container's precision, not lcms's, and it is stated in
               Documentation.md 11.6.11. */
            for (int c = 0; c < 3; ++c) {
                const double a = srgbToLinear(pp[i * 3 + c]);
                const double b = srgbToLinear(pd[i * 3 + c]);
                QVERIFY2(std::fabs(a - b) < 0.01,
                         qPrintable(QString("proof moved an in-gamut color: ch %1 %2 vs %3")
                                        .arg(c).arg(pp[i * 3 + c]).arg(pd[i * 3 + c])));
            }
        }
    }
    QVERIFY(outside > 50);
    QVERIFY(inside > 50);
}

/*
    The 16-bit row path (Spec::preciseRows, OutputTransform::Proof::rows): the proof runs
    inside the output step on 16-bit rows, so an in-gamut color comes out as the direct
    sRGB render does to within one level (the 8-bit display-boundary path is up to ~9
    off, printerGamutCheck), and the warning marks the same out-of-gamut colors.
*/
void TestSoftProof::printerRowsPrecise()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString icc = dir.filePath("printer-srgb.icc");
    {
        cmsHPROFILE h = cmsCreate_sRGBProfile();
        QVERIFY(cmsSaveProfileToFile(h, QFile::encodeName(icc).constData()));
        cmsCloseProfile(h);
    }
    SoftProof::Spec spec;
    spec.on = true;
    spec.target = SoftProof::Target::Printer;
    spec.printerProfile = icc;
    spec.intent = SoftProof::Intent::Relative;
    spec.preciseRows = true;

    const WorkingImage img = rec2020Grid();
    OutputTransform t;
    QImage direct;
    QVERIFY(t.ToImage(img, direct, OutputTransform::Space::sRGB,
                      OutputTransform::ViewTransform::None));

    const OutputTransform::Proof plainStep = SoftProof::OutputStepToSrgbForTest(spec);
    QVERIFY(plainStep.rows);
    QVERIFY(!plainStep.gamutAlarm);
    QImage plain;
    QVERIFY(t.ToImage(img, plain, spec.renderSpace(), OutputTransform::ViewTransform::None,
                      &plainStep));
    QCOMPARE(plain.format(), QImage::Format_RGB888);
    /* Already for the display: ToDisplay hands it back untouched. */
    QCOMPARE(SoftProof::ToDisplay(plain, spec, plainStep).constBits(), plain.constBits());

    spec.gamutWarning = true;
    const OutputTransform::Proof warnStep = SoftProof::OutputStepToSrgbForTest(spec);
    QImage warned;
    QVERIFY(t.ToImage(img, warned, spec.renderSpace(), OutputTransform::ViewTransform::None,
                      &warnStep));

    int outside = 0, inside = 0, maxDiff = 0;
    const uchar *pp = plain.constScanLine(0);
    const uchar *pw = warned.constScanLine(0);
    const uchar *pd = direct.constScanLine(0);
    for (int i = 0; i < kN; ++i) {
        double q[3];
        apply(kRec2020ToSrgb, &img.rgb[size_t(i) * 3], q);
        const double mn = std::min(q[0], std::min(q[1], q[2]));
        if (mn < -0.08) {
            ++outside;
            QVERIFY2(isAlarm(pw + i * 3), qPrintable(QString("unmarked %1 %2 %3")
                                                          .arg(q[0]).arg(q[1]).arg(q[2])));
        }
        else if (mn > 0.02 && std::max(q[0], std::max(q[1], q[2])) < 0.97) {
            ++inside;
            QVERIFY(!isAlarm(pw + i * 3) || isAlarm(pd + i * 3));
            for (int c = 0; c < 3; ++c)
                maxDiff = std::max(maxDiff, qAbs(int(pp[i * 3 + c]) - int(pd[i * 3 + c])));
        }
    }
    QVERIFY(outside > 50);
    QVERIFY(inside > 50);
    /* 1 level with the 65-point grid (TransformFor); lcms's default grid gave 6. */
    QVERIFY2(maxDiff <= 1, qPrintable(QString("max in-gamut difference %1 levels")
                                          .arg(maxDiff)));
}

void TestSoftProof::printerNeedsAProfile()
{
    SoftProof::Spec spec;
    spec.on = true;
    spec.target = SoftProof::Target::Printer;
    QVERIFY(!spec.active());
    QCOMPARE(spec.renderSpace(), OutputTransform::Space::sRGB);
    spec.target = SoftProof::Target::DisplayP3;
    QVERIFY(spec.active());
    QCOMPARE(spec.renderSpace(), OutputTransform::Space::DisplayP3);
    spec.gamutWarning = true;
    QVERIFY(spec.renderAlarm());
    QCOMPARE(spec.badge(), QString::fromUtf8("Proof: Display P3 · gamut"));
    spec.on = false;
    QVERIFY(!spec.renderAlarm());
    QCOMPARE(spec.renderSpace(), OutputTransform::Space::sRGB);
}

void TestSoftProof::usableProfile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString junk = dir.filePath("junk.icc");
    {
        QFile f(junk);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not a profile");
    }
    QString why;
    QVERIFY(!SoftProof::UsableProfile(junk, &why));
    QVERIFY(!why.isEmpty());

    const QString good = dir.filePath("srgb.icc");
    cmsHPROFILE h = cmsCreate_sRGBProfile();
    QVERIFY(cmsSaveProfileToFile(h, QFile::encodeName(good).constData()));
    cmsCloseProfile(h);
    QVERIFY(SoftProof::UsableProfile(good));
}

QTEST_GUILESS_MAIN(TestSoftProof)
#include "tst_softproof.moc"
