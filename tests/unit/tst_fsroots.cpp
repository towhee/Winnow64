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
    Network drives (setNetwork): a connected one is a synthetic root, one that is not has
    nothing behind it, and connecting, disconnecting, adding or removing one does not
    re-point the persistent indexes of the others.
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
    void networkDrivesAreTopLevelRows();
    void connectingKeepsTheOtherRows();
    void unmountedDriveComesBackOffline();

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

void TstFsRoots::networkDrivesAreTopLevelRows()
{
    const QString share = QFileInfo(tmp->path() + "/visible").canonicalFilePath();
    roots->setNetwork({{"boson/photos", "Photos (Boson)", share, "tip"},
                       {"nas/pictures", "Pictures (Nas)", "", "Not connected"}});
    const int top = fsm->rowCount();
    QCOMPARE(roots->rowCount(), top + 1 + 2);           // source, the cloud, two drives

    // connected: a synthetic root, in place of its real row
    const QModelIndex photos = roots->index(top + 1, 0);
    QVERIFY(!photos.parent().isValid());
    QCOMPARE(photos.data().toString(), QString("Photos (Boson)"));
    QCOMPARE(photos.data(Qt::ToolTipRole).toString(), QString("tip"));
    QCOMPARE(photos.data(FSRoots::NetDriveRole).toString(), QString("boson/photos"));
    QVERIFY(!photos.data(FSRoots::NetOfflineRole).toBool());
    QCOMPARE(roots->mapToSource(photos), fsm->index(share));
    QCOMPARE(roots->mapFromSource(fsm->index(share)), photos);
    const QModelIndex src = fsm->index(share);
    const QModelIndex dup = roots->index(src.row(), 0,
                                         roots->mapFromSource(src.parent()));
    QVERIFY(dup.data(FSRoots::CloudDuplicateRole).toBool());
    QCOMPARE(roots->rowCount(dup), 0);

    // not connected: a row with nothing behind it
    const QModelIndex nas = roots->index(top + 2, 0);
    QCOMPARE(nas.data().toString(), QString("Pictures (Nas)"));
    QCOMPARE(roots->netDriveKey(nas), QString("nas/pictures"));
    QVERIFY(nas.data(FSRoots::NetOfflineRole).toBool());
    QVERIFY(nas.data(QFileSystemModel::FilePathRole).toString().isEmpty());
    QVERIFY(!roots->mapToSource(nas).isValid());
    QVERIFY(!roots->hasChildren(nas));
    QVERIFY(nas.flags() & Qt::ItemIsEnabled);
    // the cloud drive is not a network drive
    QVERIFY(roots->index(top, 0).data(FSRoots::NetDriveRole).toString().isEmpty());
}

void TstFsRoots::connectingKeepsTheOtherRows()
{
    using D = FSRoots::NetDrive;
    const QString share = QFileInfo(tmp->path() + "/visible").canonicalFilePath();
    const D a{"a/a", "A", "", ""}, aOn{"a/a", "A", share, ""}, b{"b/b", "B", "", ""},
            c{"c/c", "C", "", ""};
    const int first = fsm->rowCount() + 1;
    roots->setNetwork({a, c});
    const QPersistentModelIndex keep = roots->index(first + 1, 0);
    QCOMPARE(keep.data().toString(), QString("C"));

    roots->setNetwork({aOn, c});                        // connects, in its place
    QCOMPARE(roots->index(first, 0).data().toString(), QString("A"));
    QCOMPARE(roots->mapToSource(roots->index(first, 0)), fsm->index(share));
    QCOMPARE(keep.row(), first + 1);

    roots->setNetwork({aOn, b, c});                     // one added between
    QCOMPARE(keep.row(), first + 2);
    QCOMPARE(keep.data().toString(), QString("C"));
    QCOMPARE(roots->index(first + 1, 0).data().toString(), QString("B"));

    QSignalSpy inserted(roots, &QAbstractItemModel::rowsInserted);
    QSignalSpy removed(roots, &QAbstractItemModel::rowsRemoved);
    roots->setNetwork({aOn, b, c});                     // the same: nothing happens
    QCOMPARE(inserted.size() + removed.size(), 0);

    roots->setNetwork({a, b, c});                       // disconnects
    QVERIFY(!roots->mapToSource(roots->index(first, 0)).isValid());
    // its real row is an ordinary folder again
    QVERIFY(!roots->mapFromSource(fsm->index(share)).data(FSRoots::CloudDuplicateRole)
                 .toBool());
    QCOMPARE(keep.row(), first + 2);
    roots->setNetwork({c});
    QCOMPARE(keep.row(), first);
    // the cloud drives come and go above them
    roots->setRoots({});
    QCOMPARE(keep.row(), first - 1);
    QCOMPARE(keep.data().toString(), QString("C"));
}

void TstFsRoots::unmountedDriveComesBackOffline()
{
    const QString share = QFileInfo(tmp->path() + "/visible").canonicalFilePath();
    waitLoaded(QFileInfo(share).absolutePath());
    const int first = fsm->rowCount() + 1;
    roots->setNetwork({{"a/a", "A", share, ""}});
    QVERIFY(QDir(share).removeRecursively());           // its mount point goes
    QTRY_COMPARE_WITH_TIMEOUT(roots->rowCount(), first, 5000);
    roots->setNetwork({{"a/a", "A", "", ""}});
    QCOMPARE(roots->rowCount(), first + 1);
    QVERIFY(roots->index(first, 0).data(FSRoots::NetOfflineRole).toBool());
}

QTEST_MAIN(TstFsRoots)
#include "tst_fsroots.moc"
