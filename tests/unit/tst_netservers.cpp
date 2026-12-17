/*
    Pins the parsers of Utilities/netservers.h (netserversparse.cpp): how the mount
    table, gvfs, avahi and DNS-SD name a network computer, and that two spellings of one
    computer are matched. A share the parser attributes to the wrong server lands under
    the wrong row in Folders; one it cannot parse is not shown at all.
*/

#include <QtTest>
#include "Utilities/netservers.h"

class TstNetServers : public QObject
{
    Q_OBJECT
private slots:
    void smbMountSources();
    void otherMountSources();
    void localMountsAreNotShares();
    void gvfsNames();
    void avahiLines();
    void dnsEscapes();
    void matchKeys();
};

void TstNetServers::smbMountSources()
{
    // what macOS records for a share mounted from Finder's Network list
    auto s = NetServers::parseMountSource(
        "//com.apple.idms.appleid.prd.0008@MacBookProRetina._smb._tcp.local/Pictures",
        "smbfs");
    QCOMPARE(s.host, QString("MacBookProRetina"));
    QCOMPARE(s.share, QString("Pictures"));

    s = NetServers::parseMountSource("//me@nas.local:445/My%20Photos/sub", "smbfs");
    QCOMPARE(s.host, QString("nas"));
    QCOMPARE(s.share, QString("My Photos"));

    s = NetServers::parseMountSource("//10.0.0.5/photos", "cifs");
    QCOMPARE(s.host, QString("10.0.0.5"));
    QCOMPARE(s.share, QString("photos"));

    s = NetServers::parseMountSource("//user;DOMAIN@server/share", "smb3");
    QCOMPARE(s.host, QString("server"));
    QCOMPARE(s.share, QString("share"));
}

void TstNetServers::otherMountSources()
{
    auto s = NetServers::parseMountSource("nas.local:/volume1/photos", "nfs");
    QCOMPARE(s.host, QString("nas"));
    QCOMPARE(s.share, QString("photos"));

    s = NetServers::parseMountSource("//me@Boson._afpovertcp._tcp.local/Media", "afpfs");
    QCOMPARE(s.host, QString("Boson"));
    QCOMPARE(s.share, QString("Media"));

    s = NetServers::parseMountSource("https://dav.example.com/remote.php/files", "webdav");
    QCOMPARE(s.host, QString("dav.example.com"));
    QCOMPARE(s.share, QString("files"));
}

void TstNetServers::localMountsAreNotShares()
{
    QVERIFY(NetServers::parseMountSource("/dev/disk3s1", "apfs").host.isEmpty());
    QVERIFY(NetServers::parseMountSource("/dev/sda1", "ext4").host.isEmpty());
    QVERIFY(NetServers::parseMountSource("gvfsd-fuse", "fuse.gvfsd-fuse").host.isEmpty());
}

void TstNetServers::gvfsNames()
{
    auto s = NetServers::parseGvfsName("smb-share:server=boson.local,share=photos");
    QCOMPARE(s.host, QString("boson"));
    QCOMPARE(s.share, QString("photos"));
    s = NetServers::parseGvfsName("smb-share:domain=WG,server=nas,share=my%20pics,user=me");
    QCOMPARE(s.host, QString("nas"));
    QCOMPARE(s.share, QString("my pics"));
    s = NetServers::parseGvfsName("afp-volume:host=boson.local,volume=Media");
    QCOMPARE(s.share, QString("Media"));
    QVERIFY(NetServers::parseGvfsName("smb-server:server=boson").host.isEmpty());
    QVERIFY(NetServers::parseGvfsName("sftp:host=x").host.isEmpty());
}

void TstNetServers::avahiLines()
{
    QCOMPARE(NetServers::parseAvahiLine("+;eth0;IPv4;Boson;_smb._tcp;local"),
             QString("Boson"));
    QCOMPARE(NetServers::parseAvahiLine(
                 "=;eth0;IPv4;MacBook\\032Pro;_smb._tcp;local;MacBook-Pro.local;"
                 "10.0.0.7;445;"),
             QString("MacBook Pro"));
    QCOMPARE(NetServers::parseAvahiLine("-;eth0;IPv6;Boson;_smb._tcp;local"),
             QString("Boson"));
    QVERIFY(NetServers::parseAvahiLine("+;eth0;IPv4;Printer;_ipp._tcp;local").isEmpty());
    QVERIFY(NetServers::parseAvahiLine("garbage").isEmpty());
}

void TstNetServers::dnsEscapes()
{
    QCOMPARE(NetServers::decodeDnsEscapes("MacBook\\032Pro"), QString("MacBook Pro"));
    QCOMPARE(NetServers::decodeDnsEscapes("a\\.b"), QString("a.b"));
    QCOMPARE(NetServers::decodeDnsEscapes("plain"), QString("plain"));
    // UTF-8 bytes escaped one by one: "é" is \195\169
    QCOMPARE(NetServers::decodeDnsEscapes("Caf\\195\\169"), QString::fromUtf8("Caf\xc3\xa9"));
}

void TstNetServers::matchKeys()
{
    QCOMPARE(NetServers::matchKey("MacBook-Pro-Retina.local"),
             NetServers::matchKey("MacBookProRetina"));
    QCOMPARE(NetServers::matchKey("Boson._smb._tcp.local"), NetServers::matchKey("boson"));
    QVERIFY(NetServers::matchKey("Boson") != NetServers::matchKey("Quark"));
    QCOMPARE(NetServers::serverNameOf("My%20NAS.local."), QString("My NAS"));
}

QTEST_MAIN(TstNetServers)
#include "tst_netservers.moc"
