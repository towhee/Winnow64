/*
    Pins Utilities/cloudroots.h -- the names the Folders tree shows for cloud drives,
    and which provider a path belongs to (the word in "Downloading from OneDrive").

    The folder names are the ones macOS writes under ~/Library/CloudStorage: one per
    signed-in File Provider account, "<Provider>-<account>".
*/

#include <QtTest>
#include "Utilities/cloudroots.h"

using CloudRoots::Root;

class TstCloudRoots : public QObject
{
    Q_OBJECT
private slots:
    void storageFolderNames_data();
    void storageFolderNames();
    void twoAccountsOfOneProviderAreToldApart();
    void providerOfNeedsTheSeparator();
    void providerOfCase();
    void rootsAreReal();
};

void TstCloudRoots::storageFolderNames_data()
{
    QTest::addColumn<QString>("folder");
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("provider");
    QTest::newRow("OneDrive personal") << "OneDrive-Personal" << "OneDrive" << "OneDrive";
    QTest::newRow("OneDrive work") << "OneDrive-Contoso" << "OneDrive - Contoso" << "OneDrive";
    QTest::newRow("Dropbox") << "Dropbox" << "Dropbox" << "Dropbox";
    QTest::newRow("Google Drive") << "GoogleDrive-me@gmail.com" << "Google Drive"
                                  << "Google Drive";
    QTest::newRow("Box") << "Box-Box" << "Box" << "Box";
    QTest::newRow("unknown") << "pCloud-me" << "pCloud" << "pCloud";
}

void TstCloudRoots::storageFolderNames()
{
    QFETCH(QString, folder);
    QFETCH(QString, name);
    QFETCH(QString, provider);
    const Root r = CloudRoots::rootForStorageFolder("/Users/u/Library/CloudStorage/" + folder + "/");
    QCOMPARE(r.name, name);
    QCOMPARE(r.provider, provider);
    QCOMPARE(r.path, "/Users/u/Library/CloudStorage/" + folder);   // no trailing slash
}

void TstCloudRoots::twoAccountsOfOneProviderAreToldApart()
{
    QList<Root> roots = {
        CloudRoots::rootForStorageFolder("/c/GoogleDrive-a@gmail.com"),
        CloudRoots::rootForStorageFolder("/c/GoogleDrive-b@gmail.com"),
        CloudRoots::rootForStorageFolder("/c/Dropbox"),
    };
    CloudRoots::disambiguate(roots);
    QCOMPARE(roots[0].name, QString("Google Drive (a@gmail.com)"));
    QCOMPARE(roots[1].name, QString("Google Drive (b@gmail.com)"));
    QCOMPARE(roots[2].name, QString("Dropbox"));
    QCOMPARE(roots[0].provider, QString("Google Drive"));
}

void TstCloudRoots::providerOfNeedsTheSeparator()
{
    const QList<Root> roots = {Root{"/u/OneDrive-Personal", "OneDrive", "OneDrive"},
                               Root{"/u/Dropbox", "Dropbox", "Dropbox"}};
    QCOMPARE(CloudRoots::providerOf("/u/OneDrive-Personal", roots), QString("OneDrive"));
    QCOMPARE(CloudRoots::providerOf("/u/OneDrive-Personal/", roots), QString("OneDrive"));
    QCOMPARE(CloudRoots::providerOf("/u/OneDrive-Personal/Pictures/a.jpg", roots),
             QString("OneDrive"));
    QCOMPARE(CloudRoots::providerOf("/u/Dropbox/x.NEF", roots), QString("Dropbox"));
    // a sibling whose name only STARTS with a root's name is not in it
    QCOMPARE(CloudRoots::providerOf("/u/Dropbox Old/x.NEF", roots), QString());
    QCOMPARE(CloudRoots::providerOf("/u/Pictures/x.NEF", roots), QString());
    QCOMPARE(CloudRoots::providerOf(QString(), roots), QString());
}

void TstCloudRoots::providerOfCase()
{
    const QList<Root> roots = {Root{"/u/Dropbox", "Dropbox", "Dropbox"}};
#ifdef Q_OS_LINUX
    QCOMPARE(CloudRoots::providerOf("/u/dropbox/x.jpg", roots), QString());
#else
    // APFS and NTFS ignore case by default
    QCOMPARE(CloudRoots::providerOf("/u/dropbox/x.jpg", roots), QString("Dropbox"));
#endif
}

void TstCloudRoots::rootsAreReal()
{
    // whatever this machine has: every root is an existing folder, named, and its
    // own provider
    for (const Root &r : CloudRoots::roots()) {
        QVERIFY2(QFileInfo(r.path).isDir(), qPrintable(r.path));
        QVERIFY(!r.name.isEmpty());
        QCOMPARE(CloudRoots::providerOf(r.path + "/x.jpg"), r.provider);
        QVERIFY(CloudRoots::isInCloudRoot(r.path));
    }
#ifdef Q_OS_LINUX
    QVERIFY(CloudRoots::roots().isEmpty());
#endif
}

QTEST_GUILESS_MAIN(TstCloudRoots)
#include "tst_cloudroots.moc"
