#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include "Cache/cachedb.h"
#include "Cache/catalog.h"
#include "Cache/devpreviewcache.h"
#include "Cache/pathkey.h"
#include "Datamodel/collectionstore.h"
#include "Datamodel/savedpicks.h"
#include "Datamodel/emptyfolders.h"
#include "Datamodel/shelfgroups.h"
#include "Datamodel/keptcolors.h"
#include "Datamodel/userdb.h"
#include "Undo/undomanager.h"

/*
    tst_collections pins the store behind the Collections panel (Datamodel/
    collectionstore.h) and the two lookups G::CollectionsColumn is built from
    (MW::refreshCollectionMembership): the store's key -> ids, and the catalog's
    key -> the path a Library row holds.

    What matters most is what cannot be put back: a collection is the user's own work,
    so a delete must take exactly its subtree, a drag must never nest a collection
    inside itself, a move Winnow makes must carry membership with the image, and a file
    from a newer build must be LEFT ALONE rather than rebuilt the way the index is.

    The file is UserDb's (Datamodel/userdb.h), userdata.db, which also holds the keyword
    vocabulary. The last cases pin its two one-time steps: an old collections.db is
    renamed rather than abandoned, and the vocabulary is copied out of index.db once --
    after which a reset of the index cannot take it.
*/
class tst_collections : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanupTestCase();

    void nodesComeParentsFirstInOrder();
    void reparentRefusesCyclesAndOtherKinds();
    void moveReordersAndRenumbersSiblings();
    void removeTakesTheSubtreeAndItsMembers();
    void membershipIsIdempotentAndCounted();
    void membershipIncludesChildrenAndIsPerKind();
    void queriesKeepTheirDefinitionAndDuplicate();
    void placesAreTheirOwnKind();
    void aMoveFollowsTheImage();
    void aDeleteLeavesEveryCollection();
    void versionsAreMembersInTheirOwnRight();
    void catalogMapsKeysToRowPaths();
    void aNewerFileIsLeftUntouched();
    void anOldCollectionsDbIsRenamedNotLost();
    void theVocabularyIsImportedFromTheIndexOnce();
    void savedPicksWriteThroughAndFollowFiles();
    void emptyFoldersPersistAndFollowFolders();
    void shelfGroupsPersist();
    void keptColorsPersist();
    void undoPutsEveryEditBack();

private:
    using Kind = CollectionStore::Kind;
    QTemporaryDir tmp;          // userdata.db
    QTemporaryDir cacheTmp;     // index.db, for the catalog case
    QTemporaryDir images;
    int fileNo = 0;
    QString dbPath() const { return QDir(tmp.path()).absoluteFilePath("userdata.db"); }
    QString oldDbPath() const
    {
        return QDir(tmp.path()).absoluteFilePath("collections.db");
    }
    QString noIndexPath() const
    {
        return QDir(tmp.path()).absoluteFilePath("no-index.db");
    }
    void removeDb(const QString &p)
    {
        for (const char *suffix : {"", "-wal", "-shm"}) QFile::remove(p + suffix);
    }
    QString img(const QString &name) const
    {
        return QDir(images.path()).absoluteFilePath(name);
    }
};

void tst_collections::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QVERIFY(tmp.isValid());
    QVERIFY(cacheTmp.isValid());
    QVERIFY(images.isValid());
    // most cases start with no index to import a vocabulary from
    UserDb::instance().setLegacyIndexPath(noIndexPath());
}

void tst_collections::init()
{
    /*  A fresh file per case: setPath closes the old connection first. */
    CollectionStore::instance().setPath(QString());
    removeDb(dbPath());
    removeDb(oldDbPath());
    UserDb::instance().setLegacyIndexPath(noIndexPath());
    CollectionStore::instance().setPath(dbPath());
    QVERIFY(CollectionStore::instance().isAvailable());
}

void tst_collections::cleanupTestCase()
{
    CollectionStore::instance().setPath(QString());
    CacheDb::instance().closeThisThread();
}

void tst_collections::nodesComeParentsFirstInOrder()
{
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "Birds");
    const qint64 b = s.create(Kind::Collection, 0, "Trips");
    const qint64 c = s.create(Kind::Collection, a, "Hawks");
    QVERIFY(a && b && c);
    // a Query of the same name lives in its own tree
    QVERIFY(s.create(Kind::Query, 0, "Birds"));

    const QVector<CollectionStore::Node> n = s.nodes(Kind::Collection);
    QCOMPARE(n.size(), 3);
    QCOMPARE(n.at(0).id, a);
    QCOMPARE(n.at(1).id, b);
    QCOMPARE(n.at(2).id, c);
    QCOMPARE(n.at(2).parent, a);
    QCOMPARE(s.nodes(Kind::Query).size(), 1);

    QVERIFY(!s.create(Kind::Collection, 0, "   "));        // no blank names
    QVERIFY(s.rename(b, "Travel"));
    QCOMPARE(s.node(b).name, QString("Travel"));
}

void tst_collections::reparentRefusesCyclesAndOtherKinds()
{
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, a, "B");
    const qint64 c = s.create(Kind::Collection, b, "C");
    const qint64 q = s.create(Kind::Query, 0, "Q");

    QVERIFY(s.wouldCycle(a, c));
    QVERIFY(!s.reparent(a, c));                 // into its own grandchild
    QVERIFY(!s.reparent(a, a));                 // onto itself
    QVERIFY(!s.reparent(c, q));                 // a collection under a query
    QCOMPARE(s.node(a).parent, qint64(0));

    QVERIFY(s.reparent(c, 0));                  // back to the top level
    QCOMPARE(s.node(c).parent, qint64(0));
    QVERIFY(s.reparent(a, c));                  // now legal: C is no longer under A
    QCOMPARE(s.node(a).parent, c);
    QCOMPARE(s.subtree(c).size(), 3);           // C, A, B
}

void tst_collections::moveReordersAndRenumbersSiblings()
{
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, 0, "B");
    const qint64 c = s.create(Kind::Collection, 0, "C");
    const qint64 d = s.create(Kind::Collection, a, "D");
    auto topOrder = [&] {
        QVector<qint64> ids;
        for (const CollectionStore::Node &n : s.nodes(Kind::Collection))
            if (n.parent == 0) ids << n.id;
        return ids;
    };

    QVERIFY(s.move(c, 0, a));                   // C before A
    QCOMPARE(topOrder(), (QVector<qint64>{c, a, b}));
    QVERIFY(s.move(c, 0, 0));                   // C last
    QCOMPARE(topOrder(), (QVector<qint64>{a, b, c}));
    QCOMPARE(s.node(a).position, 0);            // renumbered 0..n-1
    QCOMPARE(s.node(c).position, 2);

    QVERIFY(s.move(b, a, d));                   // B into A, before D
    QCOMPARE(s.node(b).parent, a);
    QVERIFY(s.node(b).position < s.node(d).position);
    QVERIFY(s.move(d, 0, c));                   // D out to the top, before C
    QCOMPARE(topOrder(), (QVector<qint64>{a, d, c}));

    QVERIFY(!s.move(a, b, 0));                  // into its own child
    QVERIFY(!s.move(a, 0, b));                  // B is not a top-level node
    QVERIFY(!s.move(a, 0, a));                  // before itself
    QCOMPARE(s.node(a).parent, qint64(0));
}

void tst_collections::removeTakesTheSubtreeAndItsMembers()
{
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, a, "B");
    const qint64 other = s.create(Kind::Collection, 0, "Other");
    QCOMPARE(s.addMembers(b, {img("1.nef")}), 1);
    QCOMPARE(s.addMembers(other, {img("1.nef")}), 1);

    QVERIFY(s.remove(a));
    QCOMPARE(s.nodes(Kind::Collection).size(), 1);
    QCOMPARE(s.node(b).id, qint64(0));
    // the image's membership elsewhere is untouched
    QCOMPARE(s.memberCounts(Kind::Collection).value(other), 1);
    QCOMPARE(s.memberCounts(Kind::Collection).value(b), 0);
}

void tst_collections::membershipIsIdempotentAndCounted()
{
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    QCOMPARE(s.addMembers(a, {img("1.nef"), img("2.nef")}), 2);
    // the same image spelled another way is the same member
    QCOMPARE(s.addMembers(a, {img("1.nef"), QDir::toNativeSeparators(img("2.NEF"))}), 0);
    QCOMPARE(s.memberCounts(Kind::Collection).value(a), 2);
    QCOMPARE(s.removeMembers(a, {img("2.nef"), img("9.nef")}), 1);
    QCOMPARE(s.memberPaths({a}), QStringList{img("1.nef")});

    // a query holds no members
    const qint64 q = s.create(Kind::Query, 0, "Q");
    QCOMPARE(s.addMembers(q, {img("1.nef")}), 0);
}

void tst_collections::membershipIncludesChildrenAndIsPerKind()
{
    /*  A parent holds its children's images: an image in B, inside A, carries both ids,
        so the Filters category's parent item matches it, and A's count includes it
        (counted once, however many sub-collections hold it). An image in two
        collections carries both ids. */
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, a, "B");
    const qint64 bb = s.create(Kind::Collection, b, "BB");
    const qint64 c = s.create(Kind::Collection, 0, "C");
    s.addMembers(a, {img("1.nef")});
    s.addMembers(b, {img("2.nef")});
    s.addMembers(bb, {img("2.nef"), img("3.nef")});
    s.addMembers(c, {img("1.nef")});

    auto sorted = [](QStringList l) { l.sort(); return l; };
    auto ids = [](std::initializer_list<qint64> l) {
        QStringList out;
        for (qint64 id : l) out << QString::number(id);
        out.sort();
        return out;
    };
    const QHash<QString, QStringList> m = s.membershipByKey(Kind::Collection);
    QCOMPARE(m.size(), 3);
    QCOMPARE(sorted(m.value(cachePathKey(img("1.nef")))), ids({a, c}));
    QCOMPARE(sorted(m.value(cachePathKey(img("2.nef")))), ids({a, b, bb}));
    QCOMPARE(sorted(m.value(cachePathKey(img("3.nef")))), ids({a, b, bb}));
    QVERIFY(s.membershipByKey(Kind::Query).isEmpty());

    const QHash<qint64, int> n = s.memberCounts(Kind::Collection);
    QCOMPARE(n.value(a), 3);
    QCOMPARE(n.value(b), 2);
    QCOMPARE(n.value(bb), 2);
    QCOMPARE(n.value(c), 1);

    // a re-parent carries the images with it
    QVERIFY(s.reparent(b, c));
    QCOMPARE(sorted(s.membershipByKey(Kind::Collection).value(cachePathKey(img("3.nef")))),
             ids({b, bb, c}));
    QCOMPARE(s.memberCounts(Kind::Collection).value(a), 1);
}

void tst_collections::placesAreTheirOwnKind()
{
    /*  A Place (Main/mwplaces.cpp) is a node of kind 2 whose definition is its shape
        (Geo::toJson). It never shows in the Collections or Queries trees, and an edit
        to its shape or name is kept. */
    CollectionStore &s = CollectionStore::instance();
    const QString def = R"({"shape":"polygon","points":[[49,-123],[49,-122],[50,-122.5]]})";
    const qint64 c = s.create(Kind::Collection, 0, "Trip");
    const qint64 p = s.create(Kind::Place, 0, "Home", def);
    QVERIFY(c);
    QVERIFY(p);
    QCOMPARE(static_cast<int>(Kind::Place), 2);     // a published integer
    QCOMPARE(s.nodes(Kind::Collection).size(), 1);
    QCOMPARE(s.nodes(Kind::Query).size(), 0);
    QCOMPARE(s.nodes(Kind::Place).size(), 1);
    QCOMPARE(s.node(p).definition, def);
    QVERIFY(s.rename(p, "Cottage"));
    const QString def2 = R"({"shape":"ellipse","lat":49,"lon":-123,"rx":1,"ry":1})";
    QVERIFY(s.setDefinition(p, def2));
    QCOMPARE(s.node(p).name, QString("Cottage"));
    QCOMPARE(s.node(p).definition, def2);
    // nesting across kinds is refused, as for collections and queries
    QVERIFY(!s.reparent(p, c));
    QVERIFY(s.remove(p));
    QCOMPARE(s.nodes(Kind::Place).size(), 0);
}

void tst_collections::queriesKeepTheirDefinitionAndDuplicate()
{
    /*  A Query's definition is its JSON (Utilities/queryexpr.h), stored in node.definition
        and kept through an edit; a duplicate copies it (a collection's copies members). */
    CollectionStore &s = CollectionStore::instance();
    const QString def = R"({"root":{"all":[{"f":"rating","op":"ge","v":["3"]}]},"version":1})";
    const qint64 q = s.create(Kind::Query, 0, "Good ones", def);
    QVERIFY(q);
    QCOMPARE(s.node(q).definition, def);
    QVERIFY(s.setDefinition(q, "{}"));
    QCOMPARE(s.node(q).definition, QString("{}"));
    const qint64 copy = s.duplicate(q);
    QVERIFY(copy && copy != q);
    QCOMPARE(s.node(copy).definition, QString("{}"));
    QCOMPARE(s.node(copy).name, QString("Good ones copy"));

    const qint64 c = s.create(Kind::Collection, 0, "C");
    s.addMembers(c, {img("1.nef"), img("2.nef")});
    const qint64 cc = s.duplicate(c);
    QCOMPARE(s.memberCounts(Kind::Collection).value(cc), 2);
}

void tst_collections::aMoveFollowsTheImage()
{
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, 0, "B");
    s.addMembers(a, {img("old.nef")});
    s.addMembers(b, {img("old.nef"), img("new.nef")});

    s.onMoved(img("old.nef"), img("new.nef"));
    QCOMPARE(s.memberPaths({a}), QStringList{img("new.nef")});
    // B already held the destination: one membership, not two, and no failure
    QCOMPARE(s.memberPaths({b}), QStringList{img("new.nef")});
}

void tst_collections::aDeleteLeavesEveryCollection()
{
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, 0, "B");
    s.addMembers(a, {img("1.nef"), img("2.nef")});
    s.addMembers(b, {img("1.nef")});
    s.onDeleted(img("1.nef"));
    QCOMPARE(s.memberPaths({a, b}), QStringList{img("2.nef")});
}

void tst_collections::versionsAreMembersInTheirOwnRight()
{
    /*  A version is a member by its key (path + "/#v" + id), never by way of its file:
        collectionsOf tells them apart, a move of the file carries the version's
        membership with its suffix, deleting the version takes only its own, and
        deleting the file takes both. */
    CollectionStore &s = CollectionStore::instance();
    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, 0, "B");
    const QString v2 = img("1.nef") + "/#v2";
    s.addMembers(a, {img("1.nef"), v2});
    s.addMembers(b, {img("1.nef")});
    QCOMPARE(s.collectionsOf(img("1.nef")), (QVector<qint64>{a, b}));
    QCOMPARE(s.collectionsOf(v2), QVector<qint64>{a});
    QVERIFY(s.collectionsOf(img("1.nef") + "/#v3").isEmpty());

    s.onMoved(img("1.nef"), img("10.nef"));
    QCOMPARE(s.collectionsOf(img("10.nef") + "/#v2"), QVector<qint64>{a});
    QVERIFY(s.collectionsOf(v2).isEmpty());
    QStringList inA = s.memberPaths({a});
    inA.sort();
    QCOMPARE(inA, (QStringList{img("10.nef"), img("10.nef") + "/#v2"}));
    // "1.nef" was not a prefix trap: "10.nef" is a different file
    s.addMembers(b, {img("1.nef") + "/#v4"});
    s.onDeleted(img("1.nef"));
    QCOMPARE(s.collectionsOf(img("10.nef") + "/#v2"), QVector<qint64>{a});

    s.onDeleted(img("10.nef") + "/#v2");            // the version record only
    QCOMPARE(s.collectionsOf(img("10.nef")), (QVector<qint64>{a, b}));
    QVERIFY(s.collectionsOf(img("10.nef") + "/#v2").isEmpty());

    s.addMembers(b, {img("10.nef") + "/#v5"});
    s.onDeleted(img("10.nef"));                     // the file, versions and all
    QCOMPARE(s.memberCounts(Kind::Collection).value(a), 0);
    QCOMPARE(s.memberCounts(Kind::Collection).value(b), 0);
}

void tst_collections::catalogMapsKeysToRowPaths()
{
    /*  The side table behind G::CollectionsColumn is keyed by the path a Library row was
        loaded with, which is image.path -- so the lookup must hand back exactly that
        spelling for a key, and nothing for a key the index does not hold. */
    DevPreviewCache::instance().setCacheDir(cacheTmp.path());
    Catalog &cat = Catalog::instance();
    cat.clear();

    QVector<CatalogRow> rows;
    for (const QString &name : {"a.nef", "B.nef"}) {
        const QString p = img(name);
        QFile f(p);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
        f.close();
        const QFileInfo fi(p);
        CatalogRow r;
        r.path = p;
        r.folder = fi.absoluteDir().path();
        r.filename = fi.fileName();
        r.ext = "nef";
        r.srcSize = fi.size();
        r.srcMtime = fi.lastModified().toSecsSinceEpoch();
        r.captured = QDateTime::fromSecsSinceEpoch(1600000000 + ++fileNo);
        rows << r;
    }
    QCOMPARE(cat.commit(rows), 2);

    const QString ka = cachePathKey(img("a.nef"));
    const QString kb = cachePathKey(img("B.nef"));
    const QHash<QString, QString> got =
        cat.pathsForKeys({ka, kb, cachePathKey(img("not-catalogued.nef"))});
    QCOMPARE(got.size(), 2);
    QCOMPARE(got.value(ka), img("a.nef"));
    QCOMPARE(got.value(kb), img("B.nef"));          // the file's own spelling, not the key
    QVERIFY(cat.pathsForKeys({}).isEmpty());
}

void tst_collections::aNewerFileIsLeftUntouched()
{
    /*  The index is moved aside and rebuilt when it cannot be migrated; collections
        cannot be rebuilt, so a file from a newer Winnow must survive an older one. */
    CollectionStore &s = CollectionStore::instance();
    QVERIFY(s.create(Kind::Collection, 0, "Keep me"));
    s.setPath(QString());                       // close it

    {
        QSqlDatabase d = QSqlDatabase::addDatabase("QSQLITE", "tst_collections_newer");
        d.setDatabaseName(dbPath());
        QVERIFY(d.open());
        QSqlQuery q(d);
        QVERIFY(q.exec("PRAGMA user_version = 99"));
        d.close();
    }
    QSqlDatabase::removeDatabase("tst_collections_newer");

    s.setPath(dbPath());
    QVERIFY(!s.isAvailable());
    QVERIFY(!s.unavailableReason().isEmpty());
    QVERIFY(QFile::exists(dbPath()));

    {
        QSqlDatabase d = QSqlDatabase::addDatabase("QSQLITE", "tst_collections_check");
        d.setDatabaseName(dbPath());
        QVERIFY(d.open());
        QSqlQuery q(d);
        QVERIFY(q.exec("SELECT name FROM node"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toString(), QString("Keep me"));
        d.close();
    }
    QSqlDatabase::removeDatabase("tst_collections_check");
}

void tst_collections::anOldCollectionsDbIsRenamedNotLost()
{
    /*  Before the keyword vocabulary joined it, the file was collections.db. Opening must
        carry it over under the new name -- same rows -- and migrate it, not start an
        empty userdata.db beside it. */
    CollectionStore &s = CollectionStore::instance();
    QVERIFY(s.create(Kind::Collection, 0, "From before"));
    s.setPath(QString());                       // close it
    QVERIFY(QFile::rename(dbPath(), oldDbPath()));
    // a schema 1 file, as collections.db was
    {
        QSqlDatabase d = QSqlDatabase::addDatabase("QSQLITE", "tst_collections_old");
        d.setDatabaseName(oldDbPath());
        QVERIFY(d.open());
        QSqlQuery q(d);
        QVERIFY(q.exec("DROP TABLE vocab"));
        QVERIFY(q.exec("PRAGMA user_version = 1"));
        d.close();
    }
    QSqlDatabase::removeDatabase("tst_collections_old");
    QVERIFY(!QFile::exists(dbPath()));

    s.setPath(dbPath());
    QVERIFY(s.isAvailable());
    QVERIFY(QFile::exists(dbPath()));
    QVERIFY(!QFile::exists(oldDbPath()));
    QCOMPARE(s.nodes(Kind::Collection).size(), 1);
    QCOMPARE(s.nodes(Kind::Collection).at(0).name, QString("From before"));

    QSqlQuery q(UserDb::instance().db());
    QVERIFY(q.exec("PRAGMA user_version") && q.next());
    QCOMPARE(q.value(0).toInt(), 8);
    /* migrated: the vocab table exists, schema 3's audit tables, schema 4's picks,
       schema 5's okayed duplicates, schema 6's empty folders and schema 8's kept
       colors */
    QVERIFY(q.exec("SELECT COUNT(*) FROM kept_color") && q.next());
    QVERIFY(q.exec("SELECT COUNT(*) FROM vocab") && q.next());
    QVERIFY(q.exec("SELECT COUNT(*) FROM audit_verdict") && q.next());
    QVERIFY(q.exec("SELECT COUNT(*) FROM audit_skip") && q.next());
    QVERIFY(q.exec("SELECT COUNT(*) FROM saved_pick") && q.next());
    QVERIFY(q.exec("SELECT COUNT(*) FROM duplicate_ok") && q.next());
    QVERIFY(q.exec("SELECT COUNT(*) FROM empty_folder") && q.next());
}

void tst_collections::theVocabularyIsImportedFromTheIndexOnce()
{
    /*  An index.db with a vocabulary in it, as every install before userdata schema 2
        has. The copy keeps ids, so parents stay parents; synonyms and the export flag
        come with it. After that the index is irrelevant: emptying the vocabulary is NOT
        undone by the next open, and deleting the index takes nothing. */
    const QString idx = QDir(tmp.path()).absoluteFilePath("legacy-index.db");
    removeDb(idx);
    {
        QSqlDatabase d = QSqlDatabase::addDatabase("QSQLITE", "tst_collections_idx");
        d.setDatabaseName(idx);
        QVERIFY(d.open());
        QSqlQuery q(d);
        QVERIFY(q.exec("CREATE TABLE vocab (id INTEGER PRIMARY KEY, name TEXT NOT NULL,"
                       " namefold TEXT NOT NULL, path TEXT NOT NULL,"
                       " pathfold TEXT NOT NULL,"
                       " parent INTEGER, synonyms TEXT NOT NULL DEFAULT '',"
                       " exportable INTEGER NOT NULL DEFAULT 1,"
                       " sort INTEGER NOT NULL DEFAULT 0)"));
        // the child is written FIRST, so the copy has to order it after its parent
        QVERIFY(q.exec("INSERT INTO vocab (id, name, namefold, path, pathfold, parent)"
                       " VALUES (7, 'BC', 'bc', 'Canada|BC', 'canada|bc', 3)"));
        QVERIFY(q.exec("INSERT INTO vocab (id, name, namefold, path, pathfold, parent,"
                       " synonyms, exportable)"
                       " VALUES (3, 'Canada', 'canada', 'Canada', 'canada', NULL,"
                       " 'CA', 0)"));
        d.close();
    }
    QSqlDatabase::removeDatabase("tst_collections_idx");

    UserDb &u = UserDb::instance();
    u.setPath(QString());
    removeDb(dbPath());
    u.setLegacyIndexPath(idx);
    u.setPath(dbPath());
    QVERIFY(u.isAvailable());
    {
        QSqlQuery q(u.db());
        QVERIFY(q.exec("SELECT id, path, IFNULL(parent, 0), synonyms, exportable"
                       " FROM vocab ORDER BY id"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toLongLong(), qint64(3));
        QCOMPARE(q.value(1).toString(), QString("Canada"));
        QCOMPARE(q.value(2).toLongLong(), qint64(0));
        QCOMPARE(q.value(3).toString(), QString("CA"));
        QCOMPARE(q.value(4).toInt(), 0);
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toLongLong(), qint64(7));
        QCOMPARE(q.value(2).toLongLong(), qint64(3));
        QVERIFY(!q.next());
        QVERIFY(q.exec("DELETE FROM vocab"));
    }

    // reopened: the emptied vocabulary stays empty -- the import ran once
    u.setPath(QString());
    u.setPath(dbPath());
    {
        QSqlQuery q(u.db());
        QVERIFY(q.exec("SELECT COUNT(*) FROM vocab") && q.next());
        QCOMPARE(q.value(0).toInt(), 0);
        QVERIFY(q.exec("INSERT INTO vocab (name, namefold, path, pathfold)"
                       " VALUES ('Mine', 'mine', 'Mine', 'mine')"));
    }

    // the index going away (as a rebuild moves it aside) takes nothing with it
    u.setPath(QString());
    removeDb(idx);
    u.setPath(dbPath());
    {
        QSqlQuery q(u.db());
        QVERIFY(q.exec("SELECT path FROM vocab") && q.next());
        QCOMPARE(q.value(0).toString(), QString("Mine"));
    }
    u.setLegacyIndexPath(noIndexPath());
}

void tst_collections::savedPicksWriteThroughAndFollowFiles()
{
    /*  Written through: a Set reaches the file on the queued Flush (or an explicit one),
        so reopening -- the next session, or the one after a crash -- sees it. An unpick
        must reach it too: that is what the index's image.pick never did. */
    SavedPicks::Open();
    QVERIFY(SavedPicks::Keys().isEmpty());
    const QString a = img("a.jpg"), b = img("b.jpg"), bv = img("b.jpg") + "/#v1";
    SavedPicks::Set(a, true);
    SavedPicks::Set(b, true);
    SavedPicks::Set(bv, true);
    QCOMPARE(SavedPicks::Count(), 3);
    QCoreApplication::processEvents();          // the queued flush
    SavedPicks::Set(a, false);
    SavedPicks::Flush();

    UserDb &u = UserDb::instance();
    auto reopen = [&] {
        SavedPicks::Close();
        u.setPath(QString());
        u.setPath(dbPath());
        SavedPicks::Open();
    };
    reopen();
    QCOMPARE(SavedPicks::Keys(), QSet<QString>({b, bv}));

    // a move Winnow makes carries the pick and the version's
    const QString c = img("c.jpg");
    SavedPicks::OnMoved(b, c);
    SavedPicks::Flush();
    reopen();
    QCOMPARE(SavedPicks::Keys(), QSet<QString>({c, c + "/#v1"}));

    // a delete takes them; a folder delete takes everything under it
    SavedPicks::OnDeleted(c);
    QVERIFY(SavedPicks::Keys().isEmpty());
    SavedPicks::Set(a, true);
    SavedPicks::OnFolderDeleted(images.path());
    QVERIFY(SavedPicks::Keys().isEmpty());

    // Clear Picks and Close
    SavedPicks::Set(a, true);
    SavedPicks::Flush();
    SavedPicks::ClearAll();
    reopen();
    QVERIFY(SavedPicks::Keys().isEmpty());
    SavedPicks::Close();
}

void tst_collections::shelfGroupsPersist()
{
    /*  The Keywords dock's Shelf groups (schema 7): saved by name, sorted case ignored,
        names unique ignoring case (a save over "herons" replaces it), renamed, removed,
        and kept across a reopen. */
    UserDb &u = UserDb::instance();
    QVERIFY(ShelfGroups::Available());
    QVERIFY(ShelfGroups::All().isEmpty());

    QVERIFY(ShelfGroups::Save("Wedding", {"Event|Wedding", "People|Bride"}));
    QVERIFY(ShelfGroups::Save("birds", {"Fauna|Bird|Heron"}));
    QList<ShelfGroups::Group> g = ShelfGroups::All();
    QCOMPARE(g.size(), 2);
    QCOMPARE(g[0].name, QString("birds"));
    QCOMPARE(g[1].paths, QStringList({"Event|Wedding", "People|Bride"}));

    QVERIFY(ShelfGroups::Save("Birds", {"Fauna|Bird|Heron", "Fauna|Bird|Kingfisher"}));
    g = ShelfGroups::All();
    QCOMPARE(g.size(), 2);
    QCOMPARE(g[0].name, QString("Birds"));
    QCOMPARE(g[0].paths.size(), 2);

    QVERIFY(ShelfGroups::Rename("Birds", "Birding"));
    u.setPath(QString());
    u.setPath(dbPath());
    g = ShelfGroups::All();
    QCOMPARE(g.size(), 2);
    QCOMPARE(g[0].name, QString("Birding"));

    /*  The Shelf's [+] saves a new group with no keywords yet. */
    QVERIFY2(ShelfGroups::Save("Empty", {}), qPrintable(ShelfGroups::LastError()));
    g = ShelfGroups::All();
    QCOMPARE(g.size(), 3);
    QCOMPARE(g[1].name, QString("Empty"));
    QVERIFY(g[1].paths.isEmpty());
    QVERIFY(ShelfGroups::Remove("Empty"));

    QVERIFY(ShelfGroups::Remove("birding"));
    QCOMPARE(ShelfGroups::All().size(), 1);
    QVERIFY(ShelfGroups::RemoveAll());
    QVERIFY(ShelfGroups::All().isEmpty());
}

void tst_collections::keptColorsPersist()
{
    /*  Colors kept from the color sampler (schema 8): in the order they were kept, and
        kept across a reopen, with the part of a wide color sRGB cannot show. */
    UserDb &u = UserDb::instance();
    QVERIFY(KeptColors::All().isEmpty());
    const float red[3] = {1.09f, 0.2f, -0.05f}, blue[3] = {0.1f, 0.2f, 0.8f};
    const qint64 a = KeptColors::Add(red), b = KeptColors::Add(blue);
    QVERIFY2(a > 0 && b > 0 && a != b, qPrintable(KeptColors::LastError()));
    u.setPath(QString());
    u.setPath(dbPath());
    QList<KeptColors::Kept> all = KeptColors::All();
    QCOMPARE(all.size(), 2);
    QCOMPARE(all[0].rgb[0], 1.09f);
    QCOMPARE(all[0].rgb[2], -0.05f);
    QVERIFY(KeptColors::Remove(a));
    all = KeptColors::All();
    QCOMPARE(all.size(), 1);
    QCOMPARE(all[0].id, b);
}

void tst_collections::emptyFoldersPersistAndFollowFolders()
{
    /*  The Library's "New folder inside..." folders: kept across a reopen, carried by
        a folder move Winnow makes (the folder itself and one inside it), dropped by a
        folder delete, and pruned at Open once gone from disk while its parent is there
        (deleted outside Winnow). */
    const QString root = QDir(images.path()).absoluteFilePath("ef");
    const QString a = root + "/a", inner = root + "/a/inner", b = root + "/b";
    QVERIFY(QDir().mkpath(inner));
    QVERIFY(QDir().mkpath(b));

    UserDb &u = UserDb::instance();
    auto reopen = [&] {
        EmptyFolders::Close();
        u.setPath(QString());
        u.setPath(dbPath());
        EmptyFolders::Open();
    };
    auto sorted = [] { QStringList l = EmptyFolders::Paths(); l.sort(); return l; };

    EmptyFolders::Open();
    QVERIFY(EmptyFolders::Paths().isEmpty());
    EmptyFolders::Add(a);
    EmptyFolders::Add(inner);
    EmptyFolders::Add(b + "/");                 // normalized
    reopen();
    QCOMPARE(sorted(), QStringList({a, inner, b}));

    // a folder move carries it and the folder inside it
    const QString moved = root + "/c";
    QVERIFY(QDir().rename(a, moved));
    EmptyFolders::OnFolderMoved(a, moved);
    reopen();
    QCOMPARE(sorted(), QStringList({b, moved, moved + "/inner"}));

    // a folder delete takes everything at or under it
    EmptyFolders::OnFolderDeleted(moved);
    reopen();
    QCOMPARE(sorted(), QStringList({b}));

    // gone from disk with its parent there: pruned at Open
    QVERIFY(QDir().rmdir(b));
    reopen();
    QVERIFY(EmptyFolders::Paths().isEmpty());

    // a parent that is missing too (unplugged drive): kept
    const QString offline = images.path() + "/not-mounted/x";
    EmptyFolders::Add(offline);
    reopen();
    QCOMPARE(EmptyFolders::Paths(), QStringList({offline}));
    EmptyFolders::Close();
    QDir(root).removeRecursively();
}

void tst_collections::undoPutsEveryEditBack()
{
/*
    Edit > Undo of the store's own mutators (they record on UndoManager::app()). The
    property that matters is the delete's: undo brings back the whole subtree and its
    members UNDER THE SAME IDS, which the filters, the panels and every later step on
    the stack name the nodes by.
*/
    UndoManager m;
    UndoManager::setApp(&m);
    CollectionStore &s = CollectionStore::instance();

    const qint64 a = s.create(Kind::Collection, 0, "A");
    const qint64 b = s.create(Kind::Collection, a, "B");
    QCOMPARE(s.addMembers(b, {img("1.nef"), img("2.nef")}), 2);
    QCOMPARE(s.addMembers(b, {img("1.nef")}), 0);          // nothing new: no step
    QCOMPARE(m.undoText(), QString("Add to Collection (2 images)"));

    // delete, undo, redo, undo
    QVERIFY(s.remove(a));
    QCOMPARE(m.undoText(), QString("Delete Collection"));
    m.undo();
    QCOMPARE(s.node(a).name, QString("A"));
    QCOMPARE(s.node(b).parent, a);
    QCOMPARE(s.memberPaths({b}).size(), 2);
    m.redo();
    QCOMPARE(s.node(a).id, qint64(0));
    m.undo();
    QCOMPARE(s.node(b).id, b);

    // rename and move
    QVERIFY(s.rename(a, "Z"));
    m.undo();
    QCOMPARE(s.node(a).name, QString("A"));
    QVERIFY(s.move(b, 0, 0));
    QCOMPARE(s.node(b).parent, qint64(0));
    m.undo();
    QCOMPARE(s.node(b).parent, a);
    m.redo();
    QCOMPARE(s.node(b).parent, qint64(0));
    m.undo();

    // remove members: back with their own paths
    QCOMPARE(s.removeMembers(b, {img("1.nef")}), 1);
    QCOMPARE(s.memberPaths({b}).size(), 1);
    m.undo();
    QCOMPARE(s.memberPaths({b}).size(), 2);

    // a new node undone and redone keeps its id and what it held
    const qint64 c = s.create(Kind::Collection, 0, "C");
    QCOMPARE(s.addMembers(c, {img("3.nef")}), 1);
    m.undo();                                   // the member
    m.undo();                                   // the node
    QCOMPARE(s.node(c).id, qint64(0));
    m.redo();
    QCOMPARE(s.node(c).id, c);
    m.redo();
    QCOMPARE(s.memberPaths({c}).size(), 1);

    // a duplicate is one step, its copied members included
    const qint64 copy = s.duplicate(b);
    QVERIFY(copy);
    QCOMPARE(m.undoText(), QString("Duplicate Collection"));
    m.undo();
    QCOMPARE(s.node(copy).id, qint64(0));
    m.redo();
    QCOMPARE(s.memberPaths({copy}).size(), 2);

    // a query's definition
    const qint64 q = s.create(Kind::Query, 0, "Q", "{\"old\":1}");
    QVERIFY(s.setDefinition(q, "{\"new\":1}"));
    QCOMPARE(m.undoText(), QString("Edit Query"));
    m.undo();
    QCOMPARE(s.node(q).definition, QString("{\"old\":1}"));

    // housekeeping does not record: a push would have dropped the redo step
    {
        UndoSuspend quiet;
        s.create(Kind::Collection, 0, "Quiet");
    }
    QVERIFY(m.canRedo());
    QCOMPARE(m.redoText(), QString("Edit Query"));

    /*  New, then the name typed into it (CollectionTree suspends that rename): one
        undo removes it, and redo brings it back under the typed name. */
    const qint64 t = s.create(Kind::Collection, 0, "New Collection");
    {
        UndoSuspend partOfNew;
        QVERIFY(s.rename(t, "Trip"));
    }
    QCOMPARE(m.undoText(), QString("New Collection"));
    m.undo();
    QCOMPARE(s.node(t).id, qint64(0));
    m.redo();
    QCOMPARE(s.node(t).name, QString("Trip"));
    UndoManager::setApp(nullptr);
}

QTEST_MAIN(tst_collections)
#include "tst_collections.moc"
