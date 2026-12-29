/*
    THE LEVEL OF AN INPAINT FILL THAT RUNS OFF THE FRAME (Utilities/inference/filllevel.h).

    A stand-in for the model returns the true picture with a wrong level. What has to hold:
    the level comes back, at the frame's edge too and with a different error on each side;
    the model's own detail stays; and a hole with nothing round it is left alone.
*/

#include <QtTest>
#include <cmath>

#include "Utilities/inference/filllevel.h"

namespace {

constexpr int kN = 512;

/* A smooth, slanting background. */
cv::Mat makePhoto()
{
    cv::Mat m(kN, kN, CV_32FC3);
    for (int y = 0; y < kN; ++y)
        for (int x = 0; x < kN; ++x)
            m.at<cv::Vec3f>(y, x) = cv::Vec3f(150 + 0.03f * x, 170 + 0.02f * y, 190);
    return m;
}

cv::Mat makeHole(const cv::Rect &r)
{
    cv::Mat m = cv::Mat::zeros(kN, kN, CV_32F);
    m(r).setTo(1.0f);
    return m;
}

double worst(const cv::Mat &a, const cv::Mat &b)
{
    return cv::norm(a, b, cv::NORM_INF);
}

} // namespace

class TstFillLevel : public QObject
{
    Q_OBJECT
private slots:
    void anOffsetIsTakenOut_data();
    void anOffsetIsTakenOut();
    void eachSideHasItsOwn();
    void theModelsDetailStays();
    void withNoRimItIsLeftAlone();
};

void TstFillLevel::anOffsetIsTakenOut_data()
{
    QTest::addColumn<QRect>("hole");
    QTest::newRow("off the bottom") << QRect(240, 200, 30, 312);
    QTest::newRow("off the top")    << QRect(240, 0, 30, 300);
    QTest::newRow("off the left")   << QRect(0, 240, 200, 30);
    QTest::newRow("right across")   << QRect(240, 0, 30, 512);
    QTest::newRow("a corner")       << QRect(432, 432, 80, 80);
}

void TstFillLevel::anOffsetIsTakenOut()
{
    QFETCH(QRect, hole);
    const cv::Mat photo = makePhoto();
    const cv::Mat hard = makeHole(cv::Rect(hole.x(), hole.y(), hole.width(), hole.height()));
    cv::Mat model = photo.clone();
    cv::add(model, cv::Scalar(-1.4, -1.0, 2.0), model, makeHole(
        cv::Rect(hole.x(), hole.y(), hole.width(), hole.height())) > 0.5f);
    const cv::Mat out = FillLevel::matchRim(model, photo, hard);
    cv::Mat inOut, inPhoto;
    out.copyTo(inOut, hard > 0.5f);
    photo.copyTo(inPhoto, hard > 0.5f);
    QVERIFY2(worst(inOut, inPhoto) < 0.1,
             qPrintable(QString::number(worst(inOut, inPhoto))));
}

void TstFillLevel::eachSideHasItsOwn()
{
    const cv::Mat photo = makePhoto();
    const cv::Rect r(240, 200, 40, 312);
    cv::Mat model = photo.clone();
    for (int y = r.y; y < r.br().y; ++y)
        for (int x = r.x; x < r.br().x; ++x)
            for (int c = 0; c < 3; ++c)
                model.at<cv::Vec3f>(y, x)[c] += float(-2.0 + 4.0 * (x - r.x) / (r.width - 1));
    const cv::Mat out = FillLevel::matchRim(model, photo, makeHole(r));
    for (int y : {300, 400, 511})
        for (int x : {r.x + 1, r.br().x - 2})
            QVERIFY(std::abs(out.at<cv::Vec3f>(y, x)[0] - photo.at<cv::Vec3f>(y, x)[0]) < 0.4);
}

void TstFillLevel::theModelsDetailStays()
{
    const cv::Mat photo = makePhoto();
    const cv::Rect r(200, 200, 80, 312);
    cv::Mat model = photo.clone();
    model(r) += cv::Scalar::all(-1.5);
    cv::circle(model, {240, 400}, 6, cv::Scalar::all(60), cv::FILLED);
    const cv::Mat out = FillLevel::matchRim(model, photo, makeHole(r));
    QVERIFY(std::abs(out.at<cv::Vec3f>(400, 240)[0] - 61.5f) < 0.1f);
}

void TstFillLevel::withNoRimItIsLeftAlone()
{
    const cv::Mat photo = makePhoto(), model = photo - cv::Scalar::all(3);
    QCOMPARE(worst(FillLevel::matchRim(model, photo, makeHole({0, 0, kN, kN})), model), 0.0);
    QCOMPARE(worst(FillLevel::matchRim(model, photo, makeHole({0, 0, 0, 0})), model), 0.0);
}

QTEST_GUILESS_MAIN(TstFillLevel)
#include "tst_filllevel.moc"
