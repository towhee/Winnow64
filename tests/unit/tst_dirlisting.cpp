/*
    Pins Utilities/dirlisting.h: the folder listing DataModel::addFolder loads a network
    folder from, in place of QDir::entryList plus a QFileInfo per file. It must list the
    same files QDir::Files lists (no folders, no hidden files, links followed) and give
    the same size, dates and read/write permissions QFileInfo gives -- a difference would
    show only on network folders, which is where nobody would think to look.
*/

#include <QtTest>
#include <QTemporaryDir>
#include "Utilities/dirlisting.h"

class TstDirListing : public QObject
{
    Q_OBJECT
private slots:
    void sameFilesAndFactsAsQFileInfo();
    void allNamesIncludeFoldersAndHidden();
    void missingFolderIsNotOk();
};

static void write(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
}

void TstDirListing::sameFilesAndFactsAsQFileInfo()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString d = tmp.path();
    write(d + "/a.jpg", QByteArray(1000, 'x'));
    write(d + "/b.NEF", QByteArray(5, 'y'));
    write(d + "/b.NEF.xmp", "<x/>");
    write(d + "/empty.jpg", QByteArray());
    write(d + "/.hidden.jpg", "z");
    QVERIFY(QDir(d).mkdir("sub"));
    write(d + "/sub/inner.jpg", "z");
    QVERIFY(QFile(d + "/b.NEF").setPermissions(QFileDevice::ReadOwner | QFileDevice::ReadUser));
#ifndef Q_OS_WIN
    QVERIFY(QFile::link(d + "/a.jpg", d + "/link.jpg"));
#endif

    bool ok = false;
    const QList<DirListing::Entry> list = DirListing::read(d, &ok);
    QVERIFY(ok);
    QStringList mine;
    for (const DirListing::Entry &e : list) mine << e.name;
    QStringList qdir = QDir(d).entryList(QDir::Files);
    // Windows QDir hides by attribute only; DirListing hides a dot name everywhere
    qdir.removeIf([](const QString &n) { return n.startsWith('.'); });
    mine.sort();
    qdir.sort();
    QCOMPARE(mine, qdir);

    for (const DirListing::Entry &e : list) {
        const QFileInfo fi(d + "/" + e.name);
        QCOMPARE(e.size, fi.size());
        QCOMPARE(e.modified, fi.lastModified());
        QCOMPARE(e.created, fi.birthTime());
        const uint rw = QFileDevice::ReadUser | QFileDevice::WriteUser
                      | QFileDevice::ReadOwner | QFileDevice::WriteOwner;
        QCOMPARE(e.permissions & rw, uint(fi.permissions()) & rw);
        QVERIFY(!e.dataless);
        QVERIFY(!e.hasSidecar);                 // the caller's to set
    }
    QFile(d + "/b.NEF").setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void TstDirListing::allNamesIncludeFoldersAndHidden()
{
    QTemporaryDir tmp;
    const QString d = tmp.path();
    write(d + "/a.jpg", "x");
    write(d + "/.hidden", "x");
    QVERIFY(QDir(d).mkdir("sub"));
    QStringList all;
    bool ok = false;
    const QList<DirListing::Entry> list = DirListing::read(d, &all, &ok);
    QVERIFY(ok);
    QCOMPARE(list.size(), 1);
    all.sort();
    QCOMPARE(all, (QStringList{".hidden", "a.jpg", "sub"}));
}

void TstDirListing::missingFolderIsNotOk()
{
    bool ok = true;
    QVERIFY(DirListing::read("/no/such/folder/anywhere", &ok).isEmpty());
    QVERIFY(!ok);
}

QTEST_MAIN(TstDirListing)
#include "tst_dirlisting.moc"
