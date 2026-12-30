/*
    Pins Utilities/netdrives.h: the network drives added to Folders. The list survives a
    restart, a mounted share finds its drive whatever its computer is called, a share
    that was not added is hidden, an address is understood in every form people type, and
    the slow / fast verdict does not flip on small changes.
*/

#include <QtTest>
#include <QSettings>
#include <QTemporaryDir>
#include "Utilities/netdrives.h"

using Speed = NetDrives::Speed;

class TstNetDrives : public QObject
{
    Q_OBJECT
private slots:
    void listSurvivesARestart();
    void mountsFindTheirDrive();
    void unaddedSharesAreHidden();
    void slowAndFast();
    void readsDecideTheSpeed();
    void addresses();
};

void TstNetDrives::listSurvivesARestart()
{
    QTemporaryDir tmp;
    QSettings s(tmp.filePath("s.ini"), QSettings::IniFormat);
    {
        NetDrives n;
        n.load(&s);
        QCOMPARE(n.drives().size(), 0);
        n.add({"/Volumes/Photos", "Photos", "Nas", "nas.local"});
        n.add({"/Volumes/Pictures", "Pictures", "Boson", "Boson._smb._tcp.local"});
        n.add({"/Volumes/Pictures", "pictures", "boson.local", "boson.local"});   // same
        QCOMPARE(n.drives().size(), 2);
    }
    NetDrives n;
    n.load(&s);
    QCOMPARE(n.drives().size(), 2);
    QCOMPARE(n.drives().at(0).title(), QString("Photos (Nas)"));
    QCOMPARE(n.drives().at(1).host, QString("Boson._smb._tcp.local"));
    QVERIFY(!n.drives().at(0).isConnected());
    n.remove(NetDrives::key("nas", "Photos"));
    NetDrives again;
    again.load(&s);
    QCOMPARE(again.drives().size(), 1);
    QCOMPARE(again.drives().at(0).share, QString("Pictures"));
}

void TstNetDrives::mountsFindTheirDrive()
{
    NetDrives n;
    n.add({"", "Pictures", "MacBookProRetina", ""});
    QSignalSpy spy(&n, &NetDrives::changed);
    const QList<NetServers::Share> m{{"/Volumes/Pictures", "Pictures",
                                      "macbook-pro-retina.local", ""}};
    n.setMounts(m);
    QCOMPARE(spy.size(), 1);
    QCOMPARE(n.drives().at(0).path, QString("/Volumes/Pictures"));
    n.setMounts(m);                                     // nothing new, nothing said
    QCOMPARE(spy.size(), 1);
    n.setMounts({});
    QCOMPARE(spy.size(), 2);
    QVERIFY(!n.drives().at(0).isConnected());
}

void TstNetDrives::unaddedSharesAreHidden()
{
    NetDrives n;
    n.setMounts({{"/Volumes/A", "A", "Nas", ""}, {"/Volumes/B", "B", "Nas", ""}});
    n.add({"/Volumes/A", "A", "Nas", ""});
    QCOMPARE(n.hiddenPaths(), QStringList{"/Volumes/B"});
    QCOMPARE(n.mountPaths().size(), 2);
    QCOMPARE(n.shareOf("/Volumes/B/x/y.jpg").name, QString("B"));
    QVERIFY(n.shareOf("/Volumes/Bigger/y.jpg").path.isEmpty());
    // on a share and not known to be fast = slow; a local path never is
    QVERIFY(n.isSlow("/Volumes/A/x.jpg"));
    QVERIFY(n.isSlow("/Volumes/B/x.jpg"));
    QVERIFY(!n.isSlow("/Users/me/x.jpg"));
    QVERIFY(!n.isNetwork("/Volumes/Another"));
}

void TstNetDrives::slowAndFast()
{
    QCOMPARE(NetDrives::classify(7, Speed::Unknown), Speed::Slow);
    QCOMPARE(NetDrives::classify(110, Speed::Unknown), Speed::Fast);
    // between the lines the verdict stands
    QCOMPARE(NetDrives::classify(30, Speed::Fast), Speed::Fast);
    QCOMPARE(NetDrives::classify(30, Speed::Slow), Speed::Slow);
    QCOMPARE(NetDrives::classify(30, Speed::Unknown), Speed::Slow);
    QCOMPARE(NetDrives::classify(0, Speed::Fast), Speed::Fast);
    QCOMPARE(NetDrives::speedText(7.04, Speed::Slow), QString("Slow, 7.0 MB/s"));
    QCOMPARE(NetDrives::speedText(110.4, Speed::Fast), QString("Fast, 110 MB/s"));
    QCOMPARE(NetDrives::speedText(0, Speed::Unknown), QString("Not measured yet"));
}

void TstNetDrives::readsDecideTheSpeed()
{
    NetDrives n;
    n.setMounts({{"/Volumes/A", "A", "Nas", ""}});
    n.add({"/Volumes/A", "A", "Nas", ""});
    const QString f = "/Volumes/A/x.tif";
    for (int i = 0; i < 5; ++i) n.noteRead(f, 2 << 20, 20);         // 100 MB/s
    QVERIFY(!n.isSlow(f));
    n.noteRead(f, 2 << 20, 2000);                                   // one stall
    QVERIFY(!n.isSlow(f));
    for (int i = 0; i < 9; ++i) n.noteRead(f, 2 << 20, 300);        // 6.7 MB/s
    QVERIFY(n.isSlow(f));
    n.noteRead("/Users/me/x.tif", 2 << 20, 1);                      // not on a drive
    QVERIFY(n.isSlow(f));
}

void TstNetDrives::addresses()
{
    QString h, s;
    QVERIFY(NetDrives::parseAddress("smb://nas/My%20Photos/sub", &h, &s));
    QCOMPARE(h, QString("nas"));
    QCOMPARE(s, QString("My Photos"));
    QVERIFY(NetDrives::parseAddress("\\\\nas\\photos", &h, &s));
    QCOMPARE(h, QString("nas"));
    QCOMPARE(s, QString("photos"));
    QVERIFY(NetDrives::parseAddress(" smb://me@10.0.0.5/photos ", &h, &s));
    QCOMPARE(h, QString("10.0.0.5"));
    QVERIFY(NetDrives::parseAddress("nas.local", &h, &s));
    QCOMPARE(h, QString("nas.local"));
    QVERIFY(s.isEmpty());
    QVERIFY(!NetDrives::parseAddress("", &h, &s));
    QVERIFY(!NetDrives::parseAddress("smb://", &h, &s));
    QVERIFY(!NetDrives::parseAddress("https://nas/photos", &h, &s));
}

QTEST_MAIN(TstNetDrives)
#include "tst_netdrives.moc"
