#include <QtTest>
#include "Utilities/burstgroups.h"

/*
    tst_burstgroups pins the burst rule (Utilities/burstgroups.h) that the datamodel's
    Burst columns and the Focus Stack command's Auto Group both use.
*/
class tst_burstgroups : public QObject
{
    Q_OBJECT

private slots:
    void gapUnderTwoSecondsJoins();
    void gapOfTwoSecondsSplits();
    void identicalTimesAreOneBurst();
    void oneFrameIsNotABurst();
    void camerasNeverMix();
    void unsortedInputIsSorted();
    void burstsAreNumberedInTimeOrder();
    void parseCreated_data();
    void parseCreated();
    void parseAcrossMonthAndYearEnds();

private:
    static QVector<BurstGroups::Frame> frames(const QVector<qint64> &ms,
                                              const QString &camera = "A")
    {
        QVector<BurstGroups::Frame> f;
        for (qint64 t : ms) f.append({t, camera});
        return f;
    }
};

void tst_burstgroups::gapUnderTwoSecondsJoins()
{
    // 1.999 s apart, chained: one burst of four, spanning far more than 2 s
    const auto r = BurstGroups::group(frames({0, 1999, 3998, 5997}));
    QCOMPARE(r.bursts, 1);
    QCOMPARE(r.id, QVector<int>({1, 1, 1, 1}));
    QCOMPARE(r.size, QVector<int>({4, 4, 4, 4}));
}

void tst_burstgroups::gapOfTwoSecondsSplits()
{
    const auto r = BurstGroups::group(frames({0, 500, 2500, 3000}));
    QCOMPARE(r.bursts, 2);
    QCOMPARE(r.id, QVector<int>({1, 1, 2, 2}));
    QCOMPARE(r.size, QVector<int>({2, 2, 2, 2}));
}

void tst_burstgroups::identicalTimesAreOneBurst()
{
    const auto r = BurstGroups::group(frames({1000, 1000, 1000}));
    QCOMPARE(r.bursts, 1);
    QCOMPARE(r.size, QVector<int>({3, 3, 3}));
}

void tst_burstgroups::oneFrameIsNotABurst()
{
    // the lone frame at 10 s is in no burst; a single input is never one
    const auto r = BurstGroups::group(frames({0, 100, 10000}));
    QCOMPARE(r.id, QVector<int>({1, 1, 0}));
    QCOMPARE(r.size, QVector<int>({2, 2, 0}));
    const auto one = BurstGroups::group(frames({0}));
    QCOMPARE(one.bursts, 0);
    QCOMPARE(one.id, QVector<int>({0}));
    QCOMPARE(BurstGroups::group({}).bursts, 0);
}

void tst_burstgroups::camerasNeverMix()
{
    /*  Two bodies interleaved at one event: by time alone this is one burst of four;
        per camera it is two bursts of two. */
    QVector<BurstGroups::Frame> f{{0, "A"}, {300, "B"}, {600, "A"}, {900, "B"}};
    const auto r = BurstGroups::group(f);
    QCOMPARE(r.bursts, 2);
    QCOMPARE(r.id, QVector<int>({1, 2, 1, 2}));
    QCOMPARE(r.size, QVector<int>({2, 2, 2, 2}));

    // a lone frame from a second camera inside another's burst does not break it
    QVector<BurstGroups::Frame> g{{0, "A"}, {500, "B"}, {1000, "A"}};
    const auto s = BurstGroups::group(g);
    QCOMPARE(s.id, QVector<int>({1, 0, 1}));
}

void tst_burstgroups::unsortedInputIsSorted()
{
    const auto r = BurstGroups::group(frames({5000, 0, 5500, 400}));
    QCOMPARE(r.id, QVector<int>({2, 1, 2, 1}));
}

void tst_burstgroups::burstsAreNumberedInTimeOrder()
{
    // camera "Z" sorts after "A" but its burst comes first in time
    QVector<BurstGroups::Frame> f{{10000, "A"}, {10100, "A"}, {0, "Z"}, {100, "Z"}};
    const auto r = BurstGroups::group(f);
    QCOMPARE(r.id, QVector<int>({2, 2, 1, 1}));
}

void tst_burstgroups::parseCreated_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<bool>("ok");
    QTest::newRow("with ms")    << "2024-05-01 10:30:15.250" << true;
    QTest::newRow("no ms")      << "2024-05-01 10:30:15" << true;
    QTest::newRow("iso T")      << "2024-05-01T10:30:15" << true;
    QTest::newRow("blank")      << "" << false;
    QTest::newRow("date only")  << "2024-05-01" << false;
    QTest::newRow("bad month")  << "2024-13-01 10:30:15" << false;
    QTest::newRow("letters")    << "2024-05-0x 10:30:15" << false;
}

void tst_burstgroups::parseCreated()
{
    QFETCH(QString, text);
    QFETCH(bool, ok);
    qint64 ms = -1;
    QCOMPARE(BurstGroups::parseCreated(text, ms), ok);
    if (!ok) QCOMPARE(ms, qint64(-1));
}

void tst_burstgroups::parseAcrossMonthAndYearEnds()
{
    auto ms = [](const QString &s) {
        qint64 v = 0;
        BurstGroups::parseCreated(s, v);
        return v;
    };
    QCOMPARE(ms("2024-05-01 10:30:16.250") - ms("2024-05-01 10:30:15.000"), qint64(1250));
    QCOMPARE(ms("2024-01-01 00:00:00.500") - ms("2023-12-31 23:59:59.800"), qint64(700));
    QCOMPARE(ms("2024-03-01 00:00:00") - ms("2024-02-29 23:59:59"), qint64(1000));
    QCOMPARE(ms("2023-03-01 00:00:00") - ms("2023-02-28 23:59:59"), qint64(1000));
    QCOMPARE(ms("2024-08-01 00:00:00") - ms("2024-07-31 23:59:59"), qint64(1000));
    // and agrees with QDateTime over a long span
    const QDateTime a = QDateTime::fromString("1999-07-04 08:00:00", "yyyy-MM-dd hh:mm:ss");
    const QDateTime b = QDateTime::fromString("2026-12-08 17:45:30", "yyyy-MM-dd hh:mm:ss");
    QDateTime au = a, bu = b;          // the same wall clock as UTC: no DST hour
    au.setTimeZone(QTimeZone::UTC);
    bu.setTimeZone(QTimeZone::UTC);
    QCOMPARE(ms("2026-12-08 17:45:30") - ms("1999-07-04 08:00:00"), au.msecsTo(bu));
}

QTEST_GUILESS_MAIN(tst_burstgroups)
#include "tst_burstgroups.moc"
