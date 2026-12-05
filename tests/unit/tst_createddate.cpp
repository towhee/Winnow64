#include <QtTest>

#include "Metadata/createddate.h"

/*
    The capture date as the Metadata panel edits it (Metadata/createddate.h).

    Pins the user's rule for a partial date -- the missing part is the START of the period
    named, so "1997-10" is 1997-10-01 00:00:00 -- and the XMP reading that keeps the wall
    clock's digits rather than converting an offset.
*/
class tst_createddate : public QObject
{
    Q_OBJECT

private slots:
    void fullTextIsTaken();
    void partialTextStartsThePeriod();
    void badTextIsRefused();
    void xmpKeepsTheWallClock();
    void xmpRoundTrips();
    void differsToTheSecond();
};

static QDateTime dt(int y, int mo, int d, int h = 0, int mi = 0, int s = 0)
{
    return QDateTime(QDate(y, mo, d), QTime(h, mi, s));
}

void tst_createddate::fullTextIsTaken()
{
    QCOMPARE(CreatedDate::fromUserText("2019-09-09 09:08:07"), dt(2019, 9, 9, 9, 8, 7));
    QCOMPARE(CreatedDate::fromUserText("  2019-09-09T09:08:07 "), dt(2019, 9, 9, 9, 8, 7));
    QCOMPARE(CreatedDate::fromUserText("2019:09:09 09:08:07"), dt(2019, 9, 9, 9, 8, 7));
    QCOMPARE(CreatedDate::fromUserText("2019/9/9 9:8:7"), dt(2019, 9, 9, 9, 8, 7));
}

void tst_createddate::partialTextStartsThePeriod()
{
    QCOMPARE(CreatedDate::fromUserText("1997"), dt(1997, 1, 1));
    QCOMPARE(CreatedDate::fromUserText("1997-10"), dt(1997, 10, 1));
    QCOMPARE(CreatedDate::fromUserText("1997-10-05"), dt(1997, 10, 5));
    QCOMPARE(CreatedDate::fromUserText("1997-10-05 14"), dt(1997, 10, 5, 14));
    QCOMPARE(CreatedDate::fromUserText("1997-10-05 14:30"), dt(1997, 10, 5, 14, 30));
}

void tst_createddate::badTextIsRefused()
{
    QVERIFY(!CreatedDate::fromUserText("").isValid());
    QVERIFY(!CreatedDate::fromUserText("97-10").isValid());
    QVERIFY(!CreatedDate::fromUserText("1997-13").isValid());
    QVERIFY(!CreatedDate::fromUserText("2019-02-30").isValid());
    QVERIFY(!CreatedDate::fromUserText("2019-02-03 25").isValid());
    QVERIFY(!CreatedDate::fromUserText("October 1997").isValid());
    QVERIFY(!CreatedDate::fromUserText("2019-02-03 10:00:00:00").isValid());
}

void tst_createddate::xmpKeepsTheWallClock()
{
    QCOMPARE(CreatedDate::fromXmp("2005-10-11T15:24:19.73-07:00"),
             QDateTime(QDate(2005, 10, 11), QTime(15, 24, 19, 730)));
    QCOMPARE(CreatedDate::fromXmp("2005-10-11T15:24:19Z"), dt(2005, 10, 11, 15, 24, 19));
    QCOMPARE(CreatedDate::fromXmp("2005-10-11T15:24:19+0200"), dt(2005, 10, 11, 15, 24, 19));
    QCOMPARE(CreatedDate::fromXmp("2005-10-11"), dt(2005, 10, 11));
    QCOMPARE(CreatedDate::fromXmp("2005-10"), dt(2005, 10, 1));
    QVERIFY(!CreatedDate::fromXmp("").isValid());
    QVERIFY(!CreatedDate::fromXmp("yesterday").isValid());
}

void tst_createddate::xmpRoundTrips()
{
    const QDateTime d = dt(1997, 10, 1, 8, 5, 3);
    QCOMPARE(CreatedDate::toXmp(d), QString("1997-10-01T08:05:03"));
    QCOMPARE(CreatedDate::fromXmp(CreatedDate::toXmp(d)), d);
    QCOMPARE(CreatedDate::toText(d), QString("1997-10-01 08:05:03"));
}

void tst_createddate::differsToTheSecond()
{
    const QDateTime a = dt(2020, 1, 2, 3, 4, 5);
    QVERIFY(!CreatedDate::differs(a, a.addMSecs(120)));
    QVERIFY(CreatedDate::differs(a, a.addSecs(1)));
    QVERIFY(CreatedDate::differs(a, QDateTime()));
    QVERIFY(!CreatedDate::differs(QDateTime(), QDateTime()));
}

QTEST_GUILESS_MAIN(tst_createddate)
#include "tst_createddate.moc"
