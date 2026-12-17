/*
    Pins File/fsroots.h -- the proxy that puts the cloud drives (iCloud Drive, OneDrive,
    Dropbox) at the top of the Folders tree, beside "/", although their folders live
    under the hidden ~/Library.

    The source is a real QFileSystemModel over a temp tree shaped like the real one:

        <tmp>/.hidden/cloud/{a,b}      the "cloud root", inside a hidden folder
        <tmp>/visible

    QAbstractItemModelTester watches every signal and walks the model, so a mapping
    that disagrees with itself (a child whose parent() is not the index it came from,
    a rowCount the signals did not announce) fails the test where it happens. The
    cases: the synthetic row stands for the root; its children hang from it; the
    duplicate in the root's real place has no children; folders added and removed on
    disk arrive under the synthetic row; and a root whose folder is deleted drops out.
    Network computers (setNetwork): a server row has no source behind it, a connected
    share hangs from it as a synthetic root and its real row is the duplicate, and a
    server that goes does not re-point the persistent index of the one after it.
*/

#include <QtTest>
#include <QAbstractItemModelTester>
#include <QFileSystemModel>
#include <QTemporaryDir>
#include "File/fsroots.h"

/*  The tester walks every row the model knows and fetches each folder's children, on
    every layout change. Over an unconfined QFileSystemModel that is a crawl of the
    whole disk from "/". Fetching is confined to the temp tree; the ancestors are
    still there (QFileSystemModel::index(path) makes them), just never listed. */
class ConfinedFsModel : public QFileSystemModel
{
public:
    QString inside;
    bool canFetchMore(const QModelIndex &parent) const override
    {
        const QString p = filePath(parent);
        if (inside.isEmpty() || !(p == inside || p.startsWith(inside + "/"))) return false;
        return QFileSystemModel::canFetchMore(parent);
    }
};

class TstFsRoots : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void syntheticRowStandsForTheRoot();
    void childrenHangFromTheSyntheticRow();
    void duplicateHasNoChildren();
    void folderAddedAndRemovedOnDisk();
    void setRootsDiffs();
    void deletedRootDropsOut();
    void dataLessHelpers();
    void serverRowsHoldTheirShares();
    void serverGoingKeepsTheRowsAfterIt();

private:
    QTemporaryDir *tmp = nullptr;
    ConfinedFsModel *fsm = nullptr;
    FSRoots *roots = nullptr;
    QAbstractItemModelTester *tester = nullptr;
    QString cloud;

    QModelIndex rootRow() const;
    void waitLoaded(const QString &path);
};

void TstFsRoots::init()
{
    tmp = new QTemporaryDir;
    QVERIFY(tmp->isValid());
    QDir d(tmp->path());
    QVERIFY(d.mkpath(".hidden/cloud/a"));
    QVERIFY(d.mkpath(".hidden/cloud/b"));
    QVERIFY(d.mkpath("visible"));
    /*  The real path, with symlinks resolved: on macOS the temp folder is under
        /var, a link to /private/var, and QFileSystemModel keys its nodes by the path
        it is given. */
    cloud = QFileInfo(tmp->path() + "/.hidden/cloud").canonicalFilePath();

    fsm = new ConfinedFsModel;
    fsm->inside = QFileInfo(tmp->path()).canonicalFilePath();
    fsm->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Hidden);
    fsm->setRootPath(fsm->inside);
    roots = new FSRoots;
    roots->setSourceModel(fsm);
    tester = new QAbstractItemModelTester(
        roots, QAbstractItemModelTester::FailureReportingMode::QtTest);
    roots->setRoots({CloudRoots::Root{cloud, "Cloud", "CloudCo"}});
}

void TstFsRoots::cleanup()
{
    delete tester;  tester = nullptr;
    delete roots;   roots = nullptr;
    delete fsm;     fsm = nullptr;
    delete tmp;     tmp = nullptr;
}

QModelIndex TstFsRoots::rootRow() const
{
    return roots->index(roots->rowCount() - 1, 0);
}

void TstFsRoots::waitLoaded(const QString &path)
{
    const QModelIndex src = fsm->index(path);
    if (fsm->canFetchMore(src)) fsm->fetchMore(src);
    QTRY_VERIFY_WITH_TIMEOUT(fsm->rowCount(src) > 0, 5000);
}

void TstFsRoots::syntheticRowStandsForTheRoot()
{
    QCOMPARE(roots->rowCount(), fsm->rowCount() + 1);
    const QModelIndex r = rootRow();
    QVERIFY(r.isValid());
    QVERIFY(!r.parent().isValid());
    QCOMPARE(r.data().toString(), QString("Cloud"));
    QVERIFY(r.data(FSRoots::CloudRootRole).toBool());
    QVERIFY(!r.data(FSRoots::CloudDuplicateRole).toBool());
    QCOMPARE(r.data(QFileSystemModel::FilePathRole).toString(), cloud);
    // both directions agree, column by column
    QCOMPARE(roots->mapToSource(r), fsm->index(cloud));
    QCOMPARE(roots->mapFromSource(fsm->index(cloud)), r);
    const QModelIndex r1 = roots->index(r.row(), 1);
    QCOMPARE(roots->mapToSource(r1), fsm->index(cloud).sibling(fsm->index(cloud).row(), 1));
    QCOMPARE(roots->rootPaths(), QStringList{cloud});
}

void TstFsRoots::childrenHangFromTheSyntheticRow()
{
    waitLoaded(cloud);
    const QModelIndex r = rootRow();
    QTRY_COMPARE(roots->rowCount(r), 2);
    for (int i = 0; i < 2; ++i) {
        const QModelIndex c = roots->index(i, 0, r);
        QCOMPARE(c.parent(), r);
        QVERIFY(!c.data(FSRoots::CloudRootRole).toBool());
    }
    // a path below the root maps to a row whose parent chain reaches the root row
    const QModelIndex a = roots->mapFromSource(fsm->index(cloud + "/a"));
    QVERIFY(a.isValid());
    QCOMPARE(a.parent(), r);
    QCOMPARE(a.data(QFileSystemModel::FilePathRole).toString(), cloud + "/a");
}

void TstFsRoots::duplicateHasNoChildren()
{
    const QString hidden = QFileInfo(cloud).absolutePath();
    waitLoaded(hidden);
    waitLoaded(cloud);
    const QModelIndex hiddenRow = roots->mapFromSource(fsm->index(hidden));
    QVERIFY(hiddenRow.isValid());
    QVERIFY(!roots->isSynthetic(hiddenRow));
    const QModelIndex dup = roots->index(fsm->index(cloud).row(), 0, hiddenRow);
    QVERIFY(dup.isValid());
    QVERIFY(roots->isDuplicate(dup));
    QVERIFY(dup.data(FSRoots::CloudDuplicateRole).toBool());
    QCOMPARE(dup.parent(), hiddenRow);
    QCOMPARE(roots->rowCount(dup), 0);
    QVERIFY(!roots->hasChildren(dup));
    QCOMPARE(roots->mapToSource(dup), fsm->index(cloud));
}

void TstFsRoots::folderAddedAndRemovedOnDisk()
{
    waitLoaded(cloud);
    const QModelIndex r = rootRow();
    QTRY_COMPARE(roots->rowCount(r), 2);
    QSignalSpy inserted(roots, &QAbstractItemModel::rowsInserted);
    QVERIFY(QDir(cloud).mkdir("c"));
    QTRY_COMPARE_WITH_TIMEOUT(roots->rowCount(r), 3, 5000);
    bool underRoot = false;
    for (const QList<QVariant> &args : inserted)
        underRoot |= args.at(0).value<QModelIndex>() == r;
    QVERIFY(underRoot);
    QVERIFY(QDir(cloud).rmdir("c"));
    QTRY_COMPARE_WITH_TIMEOUT(roots->rowCount(r), 2, 5000);
}

void TstFsRoots::setRootsDiffs()
{
    const int top = fsm->rowCount();
    const QString visible = QFileInfo(tmp->path() + "/visible").canonicalFilePath();
    roots->setRoots({CloudRoots::Root{cloud, "Cloud", "CloudCo"},
                     CloudRoots::Root{visible, "Other", "OtherCo"}});
    QCOMPARE(roots->rowCount(), top + 2);
    QCOMPARE(roots->index(top + 1, 0).data().toString(), QString("Other"));
    // a rename keeps the row
    QPersistentModelIndex keep(roots->index(top, 0));
    roots->setRoots({CloudRoots::Root{cloud, "Cloud Renamed", "CloudCo"},
                     CloudRoots::Root{visible, "Other", "OtherCo"}});
    QVERIFY(keep.isValid());
    QCOMPARE(keep.data().toString(), QString("Cloud Renamed"));
    // the first root goes; the second moves up into its place
    roots->setRoots({CloudRoots::Root{visible, "Other", "OtherCo"}});
    QVERIFY(!keep.isValid());
    QCOMPARE(roots->rowCount(), top + 1);
    QCOMPARE(roots->index(top, 0).data().toString(), QString("Other"));
    // a folder that is not there is not shown
    roots->setRoots({CloudRoots::Root{visible, "Other", "OtherCo"},
                     CloudRoots::Root{cloud + "/nope", "Nope", "NopeCo"}});
    QCOMPARE(roots->rowCount(), top + 1);
    roots->setRoots({});
    QCOMPARE(roots->rowCount(), top);
}

void TstFsRoots::deletedRootDropsOut()
{
    const QString hidden = QFileInfo(cloud).absolutePath();
    waitLoaded(hidden);
    waitLoaded(cloud);
    const int top = fsm->rowCount();
    QCOMPARE(roots->rowCount(), top + 1);
    QVERIFY(QDir(cloud).removeRecursively());
    QTRY_COMPARE_WITH_TIMEOUT(roots->rowCount(), top, 5000);
    QVERIFY(roots->rootPaths().isEmpty());
}

void TstFsRoots::dataLessHelpers()
{
    // a local file is never dataless; nor is a path that does not exist
    QFile f(tmp->path() + "/visible/local.txt");
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("x");
    f.close();
    QVERIFY(!CloudRoots::isDataless(f.fileName()));
    QVERIFY(!CloudRoots::isDataless(tmp->path() + "/visible/missing.jpg"));
    QVERIFY(!CloudRoots::isDataless(QString()));
}

void TstFsRoots::serverRowsHoldTheirShares()
{
    const QString share = QFileInfo(tmp->path() + "/visible").canonicalFilePath();
    roots->setNetwork({{"Boson", "Boson._smb._tcp.local"}, {"Nas", "nas"}},
                      {{share, "Photos", "Boson"}, {share + "x", "Gone", "Nowhere"}});
    const int top = fsm->rowCount();
    QCOMPARE(roots->rowCount(), top + 1 + 2);           // source, the cloud, two servers

    const QModelIndex boson = roots->index(top + 1, 0);
    QCOMPARE(boson.data(FSRoots::NetServerRole).toString(), QString("Boson"));
    QCOMPARE(boson.data().toString(), QString("Boson"));
    QCOMPARE(roots->serverName(boson), QString("Boson"));
    QCOMPARE(roots->serverIndex("Boson"), boson);
    QVERIFY(!roots->mapToSource(boson).isValid());
    QVERIFY(roots->hasChildren(boson));
    QVERIFY(boson.flags() & Qt::ItemIsEnabled);

    // the share: a synthetic root under its server
    QCOMPARE(roots->rowCount(boson), 1);
    const QModelIndex photos = roots->index(0, 0, boson);
    QCOMPARE(photos.parent(), boson);
    QCOMPARE(photos.data().toString(), QString("Photos"));
    QVERIFY(photos.data(FSRoots::NetShareRole).toBool());
    QCOMPARE(roots->mapToSource(photos), fsm->index(share));
    QCOMPARE(roots->mapFromSource(fsm->index(share)), photos);

    // its real row is the duplicate, with no children
    const QModelIndex src = fsm->index(share);
    const QModelIndex dup = roots->index(src.row(), 0,
                                         roots->mapFromSource(src.parent()));
    QVERIFY(dup.data(FSRoots::CloudDuplicateRole).toBool());
    QCOMPARE(roots->rowCount(dup), 0);

    // a server with nothing connected still opens; a share of an unknown server is out
    const QModelIndex nas = roots->index(top + 2, 0);
    QCOMPARE(roots->serverName(nas), QString("Nas"));
    QCOMPARE(roots->rowCount(nas), 0);
    QVERIFY(roots->hasChildren(nas));
    QVERIFY(!roots->mapToSource(nas).isValid());
}

void TstFsRoots::serverGoingKeepsTheRowsAfterIt()
{
    const QString share = QFileInfo(tmp->path() + "/visible").canonicalFilePath();
    roots->setNetwork({{"Boson", "Boson"}, {"Nas", "nas"}}, {{share, "Photos", "Boson"}});
    const int top = fsm->rowCount();
    const QPersistentModelIndex nas = roots->index(top + 2, 0);
    QCOMPARE(nas.data().toString(), QString("Nas"));

    roots->setNetwork({{"Nas", "nas"}}, {});
    QCOMPARE(roots->rowCount(), top + 1 + 1);
    QVERIFY(nas.isValid());
    QCOMPARE(nas.row(), top + 1);
    QCOMPARE(nas.data().toString(), QString("Nas"));
    QCOMPARE(roots->serverName(nas), QString("Nas"));
    // the share's real row is an ordinary folder again
    const QModelIndex src = fsm->index(share);
    QVERIFY(!roots->mapFromSource(src).data(FSRoots::CloudDuplicateRole).toBool());

    // and back: a share connected later arrives under its server
    roots->setNetwork({{"Nas", "nas"}}, {{share, "Photos", "Nas"}});
    QCOMPARE(roots->rowCount(nas), 1);
    QCOMPARE(roots->index(0, 0, nas).data().toString(), QString("Photos"));
}

QTEST_MAIN(TstFsRoots)
#include "tst_fsroots.moc"
