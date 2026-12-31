#include <QtTest>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QFile>

#include "Develop/Samples/colorsamples.h"
#include "Develop/Samples/samplestore.h"
#include "Metadata/xmp.h"
#include "Utilities/fileops.h"

/*
    COLOR SAMPLES -- the data, the list and the sidecar. See Develop/Samples.

      o A point's number is its name: deleting one never renumbers the others.
      o The attribute round-trips, and a damaged one loses only what is damaged.
      o Turning the photo turns the points, and turning it back puts them back.
      o A small and a full render of the same photo give the same reading.
      o Points are not edits: writing them leaves the recipe and the rest alone.
*/

static const char *kSidecar =
    "<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
    "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"Test\">\n"
    " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
    "  <rdf:Description rdf:about=\"\"\n"
    "    xmlns:xmp=\"http://ns.adobe.com/xap/1.0/\"\n"
    "    xmlns:winnow=\"http://winnow.ca/1.0/\"\n"
    "   xmp:Rating=\"3\"\n"
    "   winnow:Develop=\"MASTERBLOB\">\n"
    "  </rdf:Description>\n"
    " </rdf:RDF>\n"
    "</x:xmpmeta>\n"
    "<?xpacket end=\"w\"?>\n";

static const float kRed[3] = {0.8f, 0.2f, 0.1f};
static const float kBlue[3] = {0.1f, 0.2f, 0.8f};

class tst_colorsamples : public QObject
{
    Q_OBJECT

private slots:
    void numbersAreNeverReused_whileInUse();
    void encodingRoundTrips();
    void damageLosesOnlyWhatIsDamaged();
    void turningBackPutsPointsBack();
    void proxyAndFullRenderReadAlike();
    void valuesAreHsl();
    void copiesAreWhatOtherAppsTake();
    void rereadHoldsAPointOutsideTheCrop();
    void trailsStartAgain();
    void aPickIsTakenOnceAndLeavesNoPoint();
    void tenSamplesInAll();
    void numbersAreShownWithUnits();
    void dirtyFollowsEdits();
    void sidecarKeepsTheRest();
    void noPointsWritesNoSidecar();

private:
    QTemporaryDir dir;
    QString newImage(bool withSidecar);
    int n = 0;
};

void tst_colorsamples::numbersAreNeverReused_whileInUse()
{
    ColorSamples s;
    QCOMPARE(s.addPoint({0.1, 0.1}, kRed), 1);
    QCOMPARE(s.addPoint({0.2, 0.1}, kRed), 2);
    QCOMPARE(s.addPoint({0.3, 0.1}, kRed), 3);
    s.removePoint(2);
    QVERIFY(s.point(1) && !s.point(2) && s.point(3));
    QCOMPARE(s.point(3)->at, QPointF(0.3, 0.1));
    QCOMPARE(s.addPoint({0.4, 0.1}, kRed), 2);
    while (s.points().size() < ColorSampling::kMaxSamples)
        QVERIFY(s.addPoint({0.5, 0.5}, kRed) > 0);
    QCOMPARE(s.addPoint({0.5, 0.5}, kRed), 0);
}

void tst_colorsamples::encodingRoundTrips()
{
    ColorSamples s;
    s.addPoint({0.12345, 0.9}, kRed);
    s.addPoint({0.0, 1.0}, kBlue);
    const QVector<ColorSample> back = ColorSampling::decode(ColorSampling::encode(s.points()));
    QCOMPARE(back.size(), 2);
    QCOMPARE(back.at(0).number, 1);
    QCOMPARE(back.at(0).at, QPointF(0.12345, 0.9));
    QCOMPARE(back.at(1).was[2], 0.8f);
    QVERIFY(ColorSampling::encode({}).isEmpty());
    QVERIFY(ColorSampling::decode(QString()).isEmpty());
}

void tst_colorsamples::damageLosesOnlyWhatIsDamaged()
{
    const QVector<ColorSample> got = ColorSampling::decode(
        "1,0.5,0.5,0.1,0.2,0.3;"
        "2,nan,0.5,0.1,0.2,0.3;"            // not a place
        "3,1.5,0.5,0.1,0.2,0.3;"            // off the photo
        "1,0.6,0.6,0.1,0.2,0.3;"            // a second 1
        "99,0.5,0.5,0.1,0.2,0.3;"           // no such number
        "junk;;4,0.5,0.5;"
        "5,0.25,0.75,0.1,0.2,0.3");
    QCOMPARE(got.size(), 2);
    QCOMPARE(got.at(0).at, QPointF(0.5, 0.5));
    QCOMPARE(got.at(1).number, 5);
}

void tst_colorsamples::turningBackPutsPointsBack()
{
    ColorSamples s;
    s.addPoint({0.1, 0.3}, kRed);
    s.turnPoints(90);                       // top left goes to top right
    QVERIFY(s.point(1)->at.x() > 0.5 && s.point(1)->at.y() < 0.5);
    s.turnPoints(270);
    QVERIFY(qAbs(s.point(1)->at.x() - 0.1) < 1e-9);
    QVERIFY(qAbs(s.point(1)->at.y() - 0.3) < 1e-9);
}

void tst_colorsamples::proxyAndFullRenderReadAlike()
{
    /* A ramp with fine noise: five pixels of the full render would read the noise. */
    QImage full(6000, 4000, QImage::Format_RGB888);
    for (int y = 0; y < full.height(); ++y) {
        uchar *p = full.scanLine(y);
        for (int x = 0; x < full.width(); ++x) {
            const int noise = ((x * 7 + y * 13) % 31) - 15;
            p[3 * x] = uchar(40 + 150 * x / full.width() + noise);
            p[3 * x + 1] = uchar(40 + 150 * y / full.height() + noise);
            p[3 * x + 2] = uchar(100 + noise);
        }
    }
    const QImage proxy = full.scaled(1500, 1000, Qt::IgnoreAspectRatio,
                                     Qt::SmoothTransformation);
    double a[3], b[3];
    for (const QPointF &at : {QPointF(0.3, 0.6), QPointF(0.75, 0.2), QPointF(1.0, 1.0)}) {
        QVERIFY(ColorSampling::meanAt(full, at.x(), at.y(), a));
        QVERIFY(ColorSampling::meanAt(proxy, at.x(), at.y(), b));
        for (int k = 0; k < 3; ++k)
            QVERIFY2(qAbs(a[k] - b[k]) < 0.02, qPrintable(QString::number(a[k] - b[k])));
    }
    QVERIFY(!ColorSampling::meanAt(QImage(), 0.5, 0.5, a));
}

void tst_colorsamples::valuesAreHsl()
{
    int v[6];
    ColorSampling::values(kRed, v);
    QCOMPARE(v[0], 80);
    QCOMPARE(v[3], 9);
    QCOMPARE(v[4], 78);
    QCOMPARE(v[5], 45);
    const float wide[3] = {1.2f, -0.1f, 0.0f};      // off sRGB, from a wide display
    ColorSampling::values(wide, v);
    QCOMPARE(v[0], 100);
    QCOMPARE(v[1], 0);
}

void tst_colorsamples::copiesAreWhatOtherAppsTake()
{
    const float rgb[3] = {1.0f, 0.5f, 0.0f};
    QCOMPARE(ColorSampling::hexText(rgb), QString("#ff8000"));
    QCOMPARE(ColorSampling::rgbText(rgb), QString("rgb(255, 128, 0)"));
    QCOMPARE(ColorSampling::hslText(rgb), QString("hsl(30, 100%, 50%)"));
    /* A screen color can lie outside sRGB, and is kept so. */
    const float wide[3] = {1.2f, -0.1f, 0.02f};
    QCOMPARE(ColorSampling::hexText(wide), QString("#ff0005"));
    QCOMPARE(ColorSampling::rgbText(wide), QString("rgb(255, 0, 5)"));
}

void tst_colorsamples::rereadHoldsAPointOutsideTheCrop()
{
    ColorSamples s;
    s.addPoint({0.1, 0.1}, kRed);
    s.addPoint({0.9, 0.9}, kRed);
    s.setSaved();
    s.reread([](QPointF at, float rgb[3]) {
        if (at.x() > 0.5) return false;
        std::copy(kBlue, kBlue + 3, rgb);
        return true;
    });
    QCOMPARE(s.point(1)->now[2], 0.8f);
    QCOMPARE(s.point(1)->was[0], 0.8f);
    QVERIFY(!s.point(2)->inFrame);
    QCOMPARE(s.point(2)->now[0], 0.8f);
    QVERIFY(!s.isDirty());                          // looking is not changing
}

void tst_colorsamples::trailsStartAgain()
{
    ColorSamples s;
    s.addPoint({0.1, 0.1}, kRed);
    s.reread([](QPointF, float rgb[3]) { std::copy(kBlue, kBlue + 3, rgb); return true; });
    s.restartTrails();
    QCOMPARE(s.point(1)->was[2], 0.8f);
}

void tst_colorsamples::aPickIsTakenOnceAndLeavesNoPoint()
{
    ColorSamples s;
    QColor got;
    int times = 0;
    s.requestPick(&s, [&](const QColor &c) { got = c; ++times; }, "Text Color");
    QVERIFY(s.pickWaiting());
    QCOMPARE(s.pickName(), QString("Text Color"));
    s.finishPick(kRed);
    QVERIFY(!s.pickWaiting());
    s.finishPick(kBlue);
    QCOMPARE(times, 1);
    QCOMPARE(got, ColorSamples::toColor(kRed));
    QVERIFY(s.points().isEmpty());

    /* The button went away before the click. */
    QObject *owner = new QObject;
    s.requestPick(owner, [&](const QColor &) { ++times; });
    delete owner;
    s.finishPick(kRed);
    QCOMPARE(times, 1);

    QSignalSpy ended(&s, &ColorSamples::pickEnded);
    s.requestPick(&s, [&](const QColor &) { ++times; });
    s.cancelPick();
    QCOMPARE(ended.count(), 1);
    QCOMPARE(times, 1);
}

void tst_colorsamples::tenSamplesInAll()
{
    ColorSamples s;
    for (int k = 0; k < 6; ++k) QVERIFY(s.addPoint({0.1, 0.1}, kRed) > 0);
    for (int k = 0; k < 4; ++k) QVERIFY(s.addColor(kBlue, false) > 0);
    QVERIFY(s.isFull());
    QCOMPARE(s.addPoint({0.1, 0.1}, kRed), 0);
    QCOMPARE(s.addColor(kRed, false), 0);
    QCOMPARE(s.points().size() + s.colors().size(), 10);
    s.removePoint(3);
    QCOMPARE(s.addPoint({0.1, 0.1}, kRed), 3);
    /* Saved when 20 were allowed: none is lost. */
    QCOMPARE(ColorSampling::decode("1,0.5,0.5,0,0,0;18,0.5,0.5,0,0,0").size(), 2);
}

void tst_colorsamples::numbersAreShownWithUnits()
{
    const float rgb[3] = {0.332f, 0.5f, 0.332f};
    const QStringList v = ColorSampling::valueTexts(rgb);
    QCOMPARE(v.at(0), QString("33.2%"));
    QCOMPARE(v.at(1), QString("50.0%"));
    QCOMPARE(v.at(3), QString("120") + QChar(0x00B0));
    QCOMPARE(ColorSampling::rowText("1", rgb), QString("1\t33.2\t50.0\t33.2\t120\t20.2\t41.6"));
    const float nearlyRed[3] = {1.0f, 0.0f, 0.002f};        // 359.9 is 0, not 360
    QCOMPARE(ColorSampling::valueTexts(nearlyRed).at(3), QString("0") + QChar(0x00B0));
}

void tst_colorsamples::dirtyFollowsEdits()
{
    ColorSamples s;
    s.setPoints(ColorSampling::decode("1,0.5,0.5,0.1,0.2,0.3"));
    QVERIFY(!s.isDirty());
    s.select(ColorSamples::Point, 1);
    QVERIFY(!s.isDirty());
    s.addColor(kRed, false);
    QVERIFY(!s.isDirty());                          // a color is not on the photo
    s.movePoint(1, {0.6, 0.5}, kRed, true);
    QVERIFY(s.isDirty());
    s.setSaved();
    s.clearPoints();
    QVERIFY(s.isDirty());
}

QString tst_colorsamples::newImage(bool withSidecar)
{
    const QString image = dir.filePath(QString("IMG_%1.NEF").arg(++n));
    QFile img(image);
    if (img.open(QIODevice::WriteOnly)) img.write("x");
    if (withSidecar) {
        QFile f(dir.filePath(QString("IMG_%1.xmp").arg(n)));
        if (f.open(QIODevice::WriteOnly)) f.write(kSidecar);
    }
    return image;
}

void tst_colorsamples::sidecarKeepsTheRest()
{
    const QString image = newImage(true);
    QVERIFY(SampleStore::Read(image).isEmpty());
    const QVector<ColorSample> points =
        ColorSampling::decode("1,0.5,0.5,0.1,0.2,0.3;4,0.25,0.75,0.1,0.2,0.3");
    QString why;
    QVERIFY2(SampleStore::Write(image, points, &why), qPrintable(why));
    QCOMPARE(ColorSampling::encode(SampleStore::Read(image)), ColorSampling::encode(points));

    const QString path = FileOps::existingSidecar(image);
    auto text = [&path] {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    QVERIFY(text().contains("MASTERBLOB"));
    QVERIFY(text().contains("Rating = \"3\""));
    QVERIFY(text().contains("winnow:Samples"));

    QVERIFY(SampleStore::Write(image, {}, &why));
    QVERIFY(!text().contains("winnow:Samples"));
    QVERIFY(text().contains("MASTERBLOB"));
    QVERIFY(SampleStore::Read(image).isEmpty());
}

void tst_colorsamples::noPointsWritesNoSidecar()
{
    const QString image = newImage(false);
    QVERIFY(SampleStore::Write(image, {}));
    QVERIFY(FileOps::existingSidecar(image).isEmpty());
    QVERIFY(SampleStore::Write(image, ColorSampling::decode("1,0.5,0.5,0.1,0.2,0.3")));
    QCOMPARE(SampleStore::Read(image).size(), 1);
}

QTEST_MAIN(tst_colorsamples)
#include "tst_colorsamples.moc"
