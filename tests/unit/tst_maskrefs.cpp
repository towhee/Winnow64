#include <QtTest>

#include "Develop/editrotate.h"
#include "Develop/maskrefs.h"

/*
    MaskRefs::drop (Develop/maskrefs.h), which a rotation and a change of lens geometry
    both go through. A raw's Subject, Sky, Depth and Range maps were once kept across a
    rotation, and its masks stayed where the photo used to be.
*/

namespace {

template <class Ref> std::shared_ptr<Ref> sized(int w, int h, int degrees)
{
    auto r = std::make_shared<Ref>();
    r->w = w;
    r->h = h;
    r->degrees = degrees;
    return r;
}

std::shared_ptr<SubjectMask::SubjectRef> subject(int w, int h, int degrees)
{
    auto r = sized<SubjectMask::SubjectRef>(w, h, degrees);
    r->cov.assign(size_t(w) * h, 0.0f);
    return r;
}

/* Every kind of map, for one photo. */
void fill(const QString &path)
{
    SubjectMask::putRef(path, subject(4, 3, 90));
    auto sky = sized<SkyMask::SkyRef>(4, 3, 90);
    sky->cov.assign(12, 0);
    SkyMask::putRef(path, sky);
    auto depth = sized<DepthMask::DepthRef>(4, 3, 90);
    depth->depth.assign(12, 0.0f);
    DepthMask::putRef(path, depth);
    auto range = sized<RangeMask::RangeRef>(4, 3, 90);
    range->rgb.assign(36, 0.0f);
    RangeMask::putRef(path, range);
    auto shapes = sized<LightMask::NormalRef>(4, 3, 90);
    shapes->n.assign(48, 0.0f);
    LightMask::putRef(path, shapes);
    for (const char *kind : {"|obj|1", "|mdl|sam3|person", "|emb|urn"})
        ObjectMask::putRef(path + kind, std::make_shared<ObjectMask::ObjectRef>());
    EdgeMatte::put(EdgeMatte::keyOf(path, 0, "sig"), EdgeMatte::Ref());
}

int kept(const QString &path)
{
    int n = 0;
    n += SubjectMask::getRef(path) != nullptr;
    n += SkyMask::getRef(path) != nullptr;
    n += DepthMask::getRef(path) != nullptr;
    n += RangeMask::getRef(path) != nullptr;
    n += LightMask::getRef(path) != nullptr;
    for (const char *kind : {"|obj|1", "|mdl|sam3|person", "|emb|urn"})
        n += ObjectMask::getRef(path + kind) != nullptr;
    n += EdgeMatte::get(EdgeMatte::keyOf(path, 0, "sig")) != nullptr;
    return n;
}

} // namespace

class TestMaskRefs : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        for (const QString &p : {QString("/a/1.arw"), QString("/a/1.arw/#v2"),
                                 QString("/a/1.arw2")})
            MaskRefs::drop(p);
    }

    void everyMapOfThePhotoGoes()
    {
        fill("/a/1.arw");
        QCOMPARE(kept("/a/1.arw"), 9);
        MaskRefs::drop("/a/1.arw");
        QCOMPARE(kept("/a/1.arw"), 0);
        MaskRefs::drop("/a/1.arw");                     // nothing there: nothing to do
    }

    /* A name that only begins the same is another photo, and so is a version. */
    void otherPhotosKeepTheirs()
    {
        fill("/a/1.arw");
        fill("/a/1.arw/#v2");
        fill("/a/1.arw2");
        MaskRefs::drop("/a/1.arw");
        QCOMPARE(kept("/a/1.arw"), 0);
        QCOMPARE(kept("/a/1.arw/#v2"), 9);
        QCOMPARE(kept("/a/1.arw2"), 9);
    }

    void aMapFromAnotherTurnDoesNotFit()
    {
        fill("/a/1.arw");
        QVERIFY(SubjectMask::getRef("/a/1.arw")->fits(90));
        QVERIFY(!SubjectMask::getRef("/a/1.arw")->fits(180));
        QVERIFY(!SkyMask::getRef("/a/1.arw")->fits(0));
        QVERIFY(!DepthMask::getRef("/a/1.arw")->fits(270));
        QVERIFY(!RangeMask::getRef("/a/1.arw")->fits(0));
        QVERIFY(!SubjectMask::SubjectRef().fits(0));    // nothing in it
    }

    /*
        The bug itself. A subject at the left of a landscape photo is at the top once the
        photo is turned right. The old map says left; one made in the new frame agrees
        with the photo.
    */
    void anOldMapPutsTheMaskInTheWrongPlace()
    {
        auto old = subject(60, 40, 0);
        for (int y = 10; y < 30; ++y)
            for (int x = 2; x < 14; ++x) old->cov[size_t(y) * 60 + x] = 1.0f;
        auto made = subject(40, 60, 90);
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 60; ++x)
                made->cov[size_t(x) * 40 + (39 - y)] = old->cov[size_t(y) * 60 + x];

        const QPointF was(8.0 / 60, 0.5), is = EditRotate::point(was.x(), was.y(), 90);
        auto at = [](const auto &r, QPointF p) {
            return SubjectMask::coverage(*r, nullptr, p.x(), p.y(), false); };
        QCOMPARE(at(old, was), 1.0f);
        QCOMPARE(at(old, is), 0.0f);
        QCOMPARE(at(made, is), 1.0f);
        QVERIFY(!old->fits(90) && made->fits(90));
    }
};

QTEST_GUILESS_MAIN(TestMaskRefs)
#include "tst_maskrefs.moc"
