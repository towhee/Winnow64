#include <QtTest>
#include <vector>
#include "Utilities/inference/subjectcrop.h"
#include "Develop/objectmask.h"

/*
    The closer look of Subject (detailed): which part of the frame gets it
    (Utilities/inference/subjectcrop.h), and that a mask stored as a crop still covers the
    whole frame, Background's included (ObjectMask::ObjectRef::complement).
*/
class TestSubjectCrop : public QObject
{
    Q_OBJECT
private slots:
    void aSmallSubjectGetsABoxWithRoom();
    void softTipsAreInsideTheBox();
    void twoSubjectsShareOneBox();
    void noSecondLook();
    void guideIsSizedForTheCrop();
    void pixelsStayInTheFrame();
    void agreementTellsAnotherSubject();
    void complementCoversTheRestOfTheFrame();
};

using Map = std::vector<float>;

static void fill(Map &m, int w, const QRect &r, float v)
{
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) m[size_t(y) * w + x] = v;
}

void TestSubjectCrop::aSmallSubjectGetsABoxWithRoom()
{
    Map m(200 * 100, 0.0f);
    fill(m, 200, QRect(80, 40, 40, 20), 1.0f);
    const QRectF r = SubjectCrop::roi(m, 200, 100);     // 10% of 40 px = 4 px all round
    QCOMPARE(r.left(), 76.0 / 200);
    QCOMPARE(r.right(), 124.0 / 200);
    QCOMPARE(r.top(), 36.0 / 100);
    QCOMPARE(r.bottom(), 64.0 / 100);
}

void TestSubjectCrop::softTipsAreInsideTheBox()
{
    Map m(200 * 100, 0.0f);
    fill(m, 200, QRect(80, 40, 40, 20), 1.0f);
    fill(m, 200, QRect(50, 50, 30, 1), 0.3f);           // a strand under half coverage
    QVERIFY(SubjectCrop::roi(m, 200, 100).left() < 50.0 / 200);
}

void TestSubjectCrop::twoSubjectsShareOneBox()
{
    /* The mask is zero outside the box, so the smaller animal must be inside it. */
    Map m(200 * 100, 0.0f);
    fill(m, 200, QRect(20, 40, 40, 20), 1.0f);
    fill(m, 200, QRect(110, 45, 4, 4), 1.0f);
    const QRectF r = SubjectCrop::roi(m, 200, 100);
    QVERIFY(r.left() < 20.0 / 200 && r.right() > 114.0 / 200);
}

void TestSubjectCrop::noSecondLook()
{
    Map none(200 * 100, 0.1f);
    QVERIFY(SubjectCrop::roi(none, 200, 100).isEmpty());        // nothing found
    Map big(200 * 100, 0.0f);
    fill(big, 200, QRect(10, 5, 170, 90), 1.0f);
    QVERIFY(SubjectCrop::roi(big, 200, 100).isEmpty());         // fills the frame
    QVERIFY(SubjectCrop::roi(big, 100, 100).isEmpty());         // a map of another size
}

void TestSubjectCrop::guideIsSizedForTheCrop()
{
    const QRectF half(0.25, 0.25, 0.5, 0.5);
    QCOMPARE(SubjectCrop::guideLong(half, 3000, 2000, 8640), 2 * SubjectCrop::kCropLong);
    const QRectF tenth(0.4, 0.4, 0.1, 0.1);
    QCOMPARE(SubjectCrop::guideLong(tenth, 3000, 2000, 8640), SubjectCrop::kMaxGuide);
    QCOMPARE(SubjectCrop::guideLong(tenth, 3000, 2000, 1600), 1600);    // never enlarged
}

void TestSubjectCrop::pixelsStayInTheFrame()
{
    QCOMPARE(SubjectCrop::pixels(QRectF(0.101, 0.2, 0.3, 0.301), 100, 100),
             QRect(QPoint(10, 20), QPoint(40, 50)));            // rounded outward
    QCOMPARE(SubjectCrop::pixels(QRectF(0, 0, 1, 1), 321, 123), QRect(0, 0, 321, 123));
}

void TestSubjectCrop::agreementTellsAnotherSubject()
{
    Map whole(200 * 100, 0.0f);
    fill(whole, 200, QRect(80, 40, 40, 20), 1.0f);
    const QRectF at(0.35, 0.3, 0.3, 0.4);               // px 70..130, 30..70
    Map same(120 * 80, 0.0f);                           // the same place, at twice the size
    fill(same, 120, QRect(20, 20, 80, 40), 1.0f);
    QVERIFY(SubjectCrop::agreement(whole, 200, 100, same, 120, 80, at) > 0.95);
    Map other(120 * 80, 0.0f);
    fill(other, 120, QRect(0, 0, 20, 80), 1.0f);
    QVERIFY(SubjectCrop::agreement(whole, 200, 100, other, 120, 80, at)
            < SubjectCrop::kMinAgree);
    const Map nothing(120 * 80, 0.0f);
    QCOMPARE(SubjectCrop::agreement(whole, 200, 100, nothing, 120, 80, at), 0.0);
    /* A first look that also took a lot of background is what the crop is there to fix,
       so it is not a disagreement. */
    fill(whole, 200, QRect(70, 30, 60, 40), 1.0f);
    QVERIFY(SubjectCrop::agreement(whole, 200, 100, same, 120, 80, at) > 0.95);
}

void TestSubjectCrop::complementCoversTheRestOfTheFrame()
{
    ObjectMask::ObjectRef r;
    r.w = r.h = 10;
    r.cov.assign(100, 1.0f);
    r.x0 = r.y0 = 0.4;
    r.x1 = r.y1 = 0.6;
    auto cov = [&r](double x, double y, bool inv) {
        return ObjectMask::coverage(r, nullptr, x, y, inv); };
    QCOMPARE(cov(0.5, 0.5, false), 1.0f);               // Subject
    QCOMPARE(cov(0.1, 0.1, false), 0.0f);
    r.complement = true;                                // Background
    QCOMPARE(cov(0.5, 0.5, false), 0.0f);
    QCOMPARE(cov(0.1, 0.1, false), 1.0f);
    QCOMPARE(cov(0.1, 0.1, true), 0.0f);                // Background, inverted
    /* Feathered: still background far from the subject, still none at its middle. */
    const auto ref = std::make_shared<const ObjectMask::ObjectRef>(r);
    const auto fm = ObjectMask::feathered(ref, 20.0f);
    QVERIFY(fm != nullptr);
    QVERIFY(ObjectMask::coverage(*ref, fm.get(), 0.05, 0.05, false) > 0.99f);
    QVERIFY(ObjectMask::coverage(*ref, fm.get(), 0.5, 0.5, false) < 0.3f);
}

QTEST_GUILESS_MAIN(TestSubjectCrop)
#include "tst_subjectcrop.moc"
