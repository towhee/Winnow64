#include "Cache/cachedb.h"
#include "Cache/pathkey.h"
#include "Main/global.h"
/*  Schema 10 rebuilds the keyword vocabulary from the paths already stored on each image,
    and it must split and fold those paths EXACTLY as Catalog and DataModel do -- see
    rebuildPathKeyedKeywords below for why that is done here in C++ rather than in SQL. */
#include "Metadata/keywordpaths.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QThreadStorage>

namespace {

constexpr int kSchemaVersion = 41;

/*
    One connection per thread, closed when the thread ends.

    QSqlDatabase connections are owned by the thread that opened them, and the decoder
    threads that read previews come and go with the thread pool. QThreadStorage deletes
    this on thread exit, which is the only place a connection can be removed without Qt
    complaining that it is still in use.

    generation is the copy of CacheDb::gen this connection was opened against. setPath
    bumps that counter rather than reaching into other threads' connections, so a thread
    whose connection points at a database that is no longer current discovers it on its
    next db() call and reopens.
*/
/*
    SET BY AN atexit HANDLER, AND WHY THE APPLICATION TEST BELOW IS NOT ENOUGH.

    Quitting from the Dock, at logout or at shutdown goes through -[NSApplication
    terminate:], which calls exit() directly: main() never returns, so the QApplication
    on its stack still exists while static destructors run. QtSql's connection registry
    (a Q_GLOBAL_STATIC) is destroyed among them, and the main thread's QThreadStorage is
    cleaned up AFTER it -- so Conn::release saw a live QCoreApplication, called
    QSqlDatabase::database, and read the destroyed registry: SIGSEGV in
    QtSqlGlobals::connection on every such quit (crash reports 2026-09-24).

    atexit handlers and static destructors run in reverse order of registration. The
    handler is registered just after the first addDatabase -- after the registry exists
    -- so it runs before the registry is destroyed, and release() sees the flag.
    Trivially destructible, so it is itself still readable at that point.
*/
std::atomic<bool> gProcessExiting{false};

void markProcessExiting() { gProcessExiting.store(true, std::memory_order_relaxed); }

struct Conn
{
    QString name;
    int generation = -1;

    void release()
    {
        if (name.isEmpty()) return;
        /*
            NOTHING TO DO ONCE THE APPLICATION IS GONE. QThreadStorage deletes this when
            the thread ends, and for thread-pool threads -- which is most of them, since
            the decoders come from a pool -- that happens DURING QCoreApplication
            teardown. Qt's SQL registry is being destroyed at that point, so every call
            below warns "QSqlDatabase requires a QCoreApplication" (once per thread, on
            every quit) and does nothing useful. The connection dies with the process
            either way; there is nothing to leak.

            A pool thread reaped while the app is still running takes the real path below,
            which is the case this cleanup exists for.
        */
        if (!QCoreApplication::instance()
            || gProcessExiting.load(std::memory_order_relaxed)) {
            name.clear();
            generation = -1;
            return;
        }
        {
            /* The QSqlDatabase copy must go out of scope before removeDatabase, or Qt
               warns that the connection is still in use and leaks it. */
            QSqlDatabase d = QSqlDatabase::database(name, /*open*/ false);
            if (d.isValid() && d.isOpen()) d.close();
        }
        QSqlDatabase::removeDatabase(name);
        name.clear();
        generation = -1;
    }

    ~Conn() { release(); }
};

QThreadStorage<Conn *> tlsConn;

Conn *threadConn()
{
    if (!tlsConn.hasLocalData()) tlsConn.setLocalData(new Conn);
    return tlsConn.localData();
}

/*  WHY THE LAST MIGRATION FAILED. migrate's queries are its own, so the connection's
    lastError(), which the caller used to report, was empty: the issue said the index
    was rebuilt but not why. Each failure point records its query's error here. Per
    thread, as connections are. */
static thread_local QString gMigrateError;

/* Move a database that cannot be opened or migrated out of the way, with its WAL
   sidecars, so the next open creates a healthy one. Best effort: if the rename fails
   there is nothing further to try, and the caller degrades to "no cache". */
void moveAside(const QString &dbPath)
{
    const QString stamp = QString::number(QDateTime::currentSecsSinceEpoch());
    for (const QString &suffix : {QString(), QString("-wal"), QString("-shm")}) {
        const QString from = dbPath + suffix;
        if (!QFileInfo::exists(from)) continue;
        QFile f(from);
        if (!f.rename(dbPath + suffix + ".corrupt." + stamp))
            G::issue("Error", "Local index database could not be moved aside: " +
                     f.errorString(), "CacheDb::moveAside", -1, from);
    }
    QString msg = "Local index database was unreadable; a new one was created.";
    G::issue("Warning", msg, "CacheDb::moveAside", -1, dbPath);
}

/*  A LOCKED INDEX IS NOT RETRIED ON EVERY CALL. Each try waits out busy_timeout twice
    (the open and the probe), and callers ask for a connection constantly, so after a
    lock db() answers "no index" at once until this passes. Guarded by CacheDb::mutex. */
qint64 gLockedUntilMs = 0;

/*  The index file found to be from a NEWER Winnow (FileState::Newer), so every later
    db() call answers "no index" at once instead of re-probing. Keyed by path, so a
    setPath to another file is tried normally. Guarded by CacheDb::mutex. */
QString gNewerIndexPath;
constexpr qint64 kLockedBackoffMs = 30000;

/*  What a failed open says about the FILE, as opposed to about this moment. */
enum class FileState {
    Busy,       // another connection or process holds a lock: the file is fine
    Readable,   // opens and reads, at a schema this build can migrate
    Newer,      // a healthy index from a NEWER Winnow: never moved aside (see db())
    Unusable    // cannot be read or is not a database
};

bool isBusyError(const QSqlError &e)
{
    /*  SQLITE_BUSY (5) and SQLITE_LOCKED (6), and their extended codes (517
        BUSY_SNAPSHOT, 261 BUSY_RECOVERY, 262 LOCKED_SHAREDCACHE, ...), whose low byte is
        the primary code. */
    bool ok = false;
    const int code = e.nativeErrorCode().toInt(&ok);
    if (!ok) return false;
    const int primary = code & 0xff;
    return primary == 5 || primary == 6;
}

FileState probeFile(const QString &dbPath)
{
/*
    ASK THE FILE, ON A FRESH CONNECTION, BEFORE THROWING IT AWAY. A failed open or
    migrate used to move the index aside whatever the cause -- and "database is locked"
    is a cause that says nothing about the file. Several Winnow processes starting on one
    profile (the parallel smoke tests do exactly that) could each discard a healthy index
    because another held a lock for a moment, and a user would pay a full rescan for it.

    Reads the schema and user_version with the same busy_timeout as a real connection.
    Only a lock is spared; anything else keeps the old policy (move aside and rebuild).
*/
    const QString name = QString("winnow_cache_probe_%1")
                             .arg(quintptr(QThread::currentThreadId()), 0, 16);
    FileState state = FileState::Unusable;
    {
        QSqlDatabase d = QSqlDatabase::addDatabase("QSQLITE", name);
        d.setDatabaseName(dbPath);
        if (d.open()) {
            QSqlQuery q(d);
            if (!q.exec("PRAGMA busy_timeout = 5000")) {
                state = isBusyError(q.lastError()) ? FileState::Busy : FileState::Unusable;
            }
            else if (!q.exec("SELECT COUNT(*) FROM sqlite_master") || !q.next()) {
                state = isBusyError(q.lastError()) ? FileState::Busy : FileState::Unusable;
            }
            else if (!q.exec("PRAGMA user_version") || !q.next()) {
                state = isBusyError(q.lastError()) ? FileState::Busy : FileState::Unusable;
            }
            else {
                state = q.value(0).toInt() <= kSchemaVersion ? FileState::Readable
                                                             : FileState::Newer;
            }
            q.finish();
            d.close();
        }
        else if (isBusyError(d.lastError())) {
            state = FileState::Busy;
        }
    }
    QSqlDatabase::removeDatabase(name);
    return state;
}

}  // namespace

CacheDb &CacheDb::instance()
{
    static CacheDb db;
    return db;
}

int CacheDb::schemaVersion()
{
    return kSchemaVersion;
}

bool CacheDb::isNewerThanThisBuild() const
{
    QMutexLocker lk(&mutex);
    return !gNewerIndexPath.isEmpty() && gNewerIndexPath == dbPath;
}

void CacheDb::setPath(const QString &p)
{
    {
        QMutexLocker lk(&mutex);
        if (dbPath == p) return;
        dbPath = p;
        gLockedUntilMs = 0;         // a different file: its lock state is unknown
        /* Every thread's connection is now stale. They cannot be closed from here -- a
           connection belongs to its own thread -- so bump the generation and let each
           thread reopen on its next call. */
        ++gen;
    }
    closeThisThread();
}

QString CacheDb::path() const
{
    QMutexLocker lk(&mutex);
    return dbPath;
}

CacheDb::StorageUsage CacheDb::storageUsage()
{
    StorageUsage u;
    QSqlDatabase d = db();
    if (!d.isOpen()) return u;
    const QString file = path();
    u.valid = true;
    u.dir = QFileInfo(file).absolutePath();
    for (const char *suffix : {"", "-wal", "-shm"}) {
        const QFileInfo fi(file + suffix);
        if (fi.exists()) u.fileBytes += fi.size();
    }

    QSqlQuery q(d);
    if (q.exec("SELECT COUNT(*), COALESCE(SUM(bytes), 0) FROM thumb") && q.next()) {
        u.thumbCount = q.value(0).toInt();
        u.thumbBytes = q.value(1).toLongLong();
    }
    if (q.exec("SELECT COUNT(*), COALESCE(SUM(bytes), 0) FROM devpreview WHERE live = 1")
        && q.next()) {
        u.devPreviewCount = q.value(0).toInt();
        u.devPreviewBytes = q.value(1).toLongLong();
    }

    /*  Pages per table, when the driver was built with dbstat. Names are grouped by
        prefix: the catalog is image* (with its full-text shadow tables), keyword*,
        vocab*; thumb* is the thumbnail tenant. Everything else -- the preview index,
        the schema -- is left out of both. */
    if (q.exec("SELECT name, pgsize FROM dbstat WHERE aggregate = TRUE")) {
        qint64 catalog = 0, thumbs = 0;
        while (q.next()) {
            const QString name = q.value(0).toString();
            const qint64 bytes = q.value(1).toLongLong();
            if (name.startsWith("thumb") || name == "sqlite_autoindex_thumb_1")
                thumbs += bytes;
            else if (name.startsWith("image") || name.startsWith("keyword")
                     || name.startsWith("vocab"))
                catalog += bytes;
        }
        u.exact = true;
        u.catalogBytes = catalog;
        u.thumbBytes = thumbs;
    }
    else {
        u.catalogBytes = qMax<qint64>(0, u.fileBytes - u.thumbBytes);
    }
    return u;
}

void CacheDb::closeThisThread()
{
    if (!tlsConn.hasLocalData()) return;
    tlsConn.localData()->release();
}

QSqlDatabase CacheDb::db()
{
/*
    The calling thread's connection, opened on first use.

    Returns a closed QSqlDatabase when SQLite is unavailable or the file cannot be brought
    up to the current schema. That is a supported state, not an error: the preview cache
    simply misses on everything and the app runs without one.
*/
    QString p;
    int wantGen;
    {
        QMutexLocker lk(&mutex);
        p = dbPath;
        wantGen = gen;
    }
    if (p.isEmpty()) return QSqlDatabase();

    Conn *c = threadConn();
    if (c->generation == wantGen && !c->name.isEmpty()) {
        QSqlDatabase open = QSqlDatabase::database(c->name, /*open*/ true);
        if (open.isOpen()) return open;
        c->release();               // went away underneath us; fall through and reopen
    }
    c->release();

    if (!QSqlDatabase::isDriverAvailable("QSQLITE")) {
        QString msg = "SQLite driver unavailable; running without a local index.";
        G::issue("Warning", msg, "CacheDb::db", -1, p);
        return QSqlDatabase();
    }

    /* addDatabase and removeDatabase share a process-wide registry, and the open/repair
       path below must not race another thread renaming the same file. One lock covers
       both. */
    QMutexLocker lk(&mutex);
    if (p != dbPath) p = dbPath;    // setPath landed while we were unlocked
    if (QDateTime::currentMSecsSinceEpoch() < gLockedUntilMs) return QSqlDatabase();
    if (!gNewerIndexPath.isEmpty() && p == gNewerIndexPath) return QSqlDatabase();

    const QString name = QString("winnow_cache_%1_%2")
                             .arg(wantGen)
                             .arg(quintptr(QThread::currentThreadId()), 0, 16);

    /*  Up to three tries: a READABLE file that failed is retried once in place (a lock
        released in between); a file that still fails, or is unusable, is moved aside and
        the last try gets a fresh one; a LOCKED file is never moved aside. */
    bool retriedInPlace = false;
    bool movedAside = false;
    QString err;
    for (int attempt = 0; attempt < 3; ++attempt) {
        QSqlDatabase d = QSqlDatabase::addDatabase("QSQLITE", name);
        /*  Once, now that QtSql's registry certainly exists -- see gProcessExiting. */
        static const bool exitHookRegistered = (std::atexit(markProcessExiting), true);
        Q_UNUSED(exitHookRegistered);
        d.setDatabaseName(p);
        if (d.open() && applyPragmas(d) && migrate(d)) {
            c->name = name;
            c->generation = wantGen;
            return d;
        }

        err = d.lastError().text();
        if (err.trimmed().isEmpty() && !gMigrateError.isEmpty())
            err = "schema migration failed: " + gMigrateError;
        {
            QSqlDatabase dead = d;
            dead.close();
        }
        d = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);

        if (movedAside) break;      // a fresh file failed too: nothing left to try

        if (QFileInfo::exists(p)) {
            const FileState state = probeFile(p);
            if (state == FileState::Busy) {
                /*  LOCKED, NOT BROKEN: leave it. This thread runs without an index for
                    now; its next db() call tries again. */
                G::issue("Warning", "The local index database is locked by another "
                         "process; it was left in place. " + err, "CacheDb::db", -1, p);
                gLockedUntilMs = QDateTime::currentMSecsSinceEpoch() + kLockedBackoffMs;
                return QSqlDatabase();
            }
            if (state == FileState::Newer) {
                /*  A NEWER INDEX IS LEFT ALONE, exactly as UserDb leaves a newer
                    userdata.db. It used to count as Unusable and be moved aside, so
                    opening an older Winnow after a newer one (v3_beta3, schema 23, after
                    a schema 28 build) discarded a healthy index: a full catalog rescan,
                    every thumbnail, the History snapshots and the keyword-audit vectors
                    -- and the devPreview orphan sweep then deleted every payload the
                    fresh index did not claim. This build runs without an index instead;
                    the newer Winnow finds it intact. */
                G::issue("Warning", "The local index database was written by a newer "
                         "version of Winnow, so this version leaves it untouched and "
                         "runs without the Library, thumbnail cache and develop "
                         "previews.", "CacheDb::db", -1, p);
                gNewerIndexPath = p;
                return QSqlDatabase();
            }
            if (state == FileState::Readable && !retriedInPlace) {
                retriedInPlace = true;
                continue;
            }
        }
        moveAside(p);               // and try once more against a fresh file
        movedAside = true;
    }
    QString msg = "Could not open the local index database: " + err;
    G::issue("Warning", msg, "CacheDb::db", -1, p);
    return QSqlDatabase();
}

bool CacheDb::applyPragmas(QSqlDatabase &db)
{
/*
    WAL so a preview read on a decoder thread never blocks the write on the GUI thread,
    and synchronous=NORMAL because everything in this file is rebuildable -- paying for a
    full fsync per commit would buy durability we do not need at a cost we would feel on
    every develop flush. busy_timeout covers the brief writer overlap WAL still has.
*/
    QSqlQuery q(db);
    /*  busy_timeout FIRST. It was last, so "journal_mode = WAL" -- which takes a lock --
        ran with no timeout at all: another process holding the file for a moment made it
        fail at once, and the failure used to send a healthy index to moveAside. */
    return q.exec("PRAGMA busy_timeout = 5000")
           && q.exec("PRAGMA journal_mode = WAL")
           && q.exec("PRAGMA synchronous = NORMAL")
           && q.exec("PRAGMA foreign_keys = ON");
}

namespace {

/*
    SCHEMA 10's REBUILD: repopulate keyword / image_keyword with PATH-keyed rows, and seed
    the authored vocabulary from them. Called with the migration transaction already open,
    the old rows already deleted and the carry-forward temp table already built.

    WHY THIS IS C++ AND NOT SQL. The obvious version is a recursive CTE splitting on '|'.
    It would have to reimplement keywordFold, and SQLite's lower() is not
    QString::toCaseFolded() -- they disagree on the Turkish dotted I, on the German sharp
    s, on anything outside ASCII. A migration whose pathfold disagreed with the writer's
    would produce DUPLICATE keyword rows that ON CONFLICT cannot see, and therefore split
    image counts, for every non-ASCII keyword in the library. That is the precise defect
    schema 4 existed to end, so reintroducing it by a different route is not a trade worth
    making for tidier SQL.

    WHERE THE DATA COMES FROM. Nothing is re-read from disk. image.keywordpaths (schema 7)
    holds the verbatim "A|B|C" strings and image.keywords_literal the verbatim dc:subject
    list, and neither was touched by the schema 4 flattening -- so the hierarchy schema 4
    discarded as STRUCTURE is still recoverable as TEXT. This is schema 4's own trick run
    backwards.

    CARRY-FORWARD, which is not optional. Both of those columns arrive at schema 7 with
    DEFAULT '', so a row indexed before then has neither and would rebuild to no keywords
    at all -- silently losing them. For those rows only, the previous keyword NAMES are
    promoted to depth-1 paths. They are flat rather than hierarchical, which is honest:
    that is all the row ever recorded. The stamp reset at the end of the block is what
    eventually upgrades them.
*/
/*
    Rebuild keyword and image_keyword from the two verbatim columns every image already
    holds. NO FILE IS READ and no freshness stamp is touched, which is what lets a
    derivation change be repaired by a migration rather than by re-indexing a library.

    seedVocab SEEDS THE AUTHORED VOCABULARY from what was observed, and a repair must pass
    FALSE. The seeding exists so a first-ever index opens the Keywords dock on the user's
    own hierarchy instead of an empty tree, and it is additive -- which is right once and
    wrong every time after. On a later repair it would re-inject every path the library
    happens to contain, including the mis-parented ones the user has since spent an
    afternoon filing away ("Buoy|Thing", "Category|Moire|Category"), silently undoing that
    work. The links are DERIVED and may be rebuilt at will; the vocabulary is AUTHORED and
    may not.
*/
bool rebuildPathKeyedKeywords(QSqlDatabase &db, bool seedVocab)
{
    /*  The pre-schema-7 rows' old keyword names, by image. Restricted in SQL to exactly
        those rows, so this is a handful of entries on a modern index rather than a copy
        of every link in the library. */
    QHash<qint64, QStringList> carry;
    {
        QSqlQuery c(db);
        if (!c.exec("SELECT image_id, name FROM kw_carry")) return false;
        while (c.next()) carry[c.value(0).toLongLong()] << c.value(1).toString();
    }

    QSqlQuery insKw(db);
    insKw.prepare("INSERT INTO keyword (name, namefold, path, pathfold, parent)"
                  " VALUES (?, ?, ?, ?, NULL)"
                  " ON CONFLICT(pathfold) DO NOTHING");
    QSqlQuery selKw(db);
    selKw.prepare("SELECT id FROM keyword WHERE pathfold = ?");
    QSqlQuery insLink(db);
    insLink.prepare("INSERT OR IGNORE INTO image_keyword (image_id, keyword_id)"
                    " VALUES (?, ?)");

    QHash<QString, qint64> ids;     // pathfold -> keyword.id
    QStringList paths;              // every distinct path, in first-seen order

    QSqlQuery img(db);
    if (!img.exec("SELECT id, keywordpaths, keywords_literal FROM image")) return false;

    while (img.next()) {
        const qint64 imageId = img.value(0).toLongLong();
        const QString kp = img.value(1).toString();
        const QString kl = img.value(2).toString();

        QStringList effective;
        if (kp.isEmpty() && kl.isEmpty()) {
            effective = carry.value(imageId);
        }
        else {
            effective = keywordEffectivePaths(kl.split('\n', Qt::SkipEmptyParts),
                                              kp.split('\n', Qt::SkipEmptyParts));
        }
        if (effective.isEmpty()) continue;

        for (const QString &p : keywordPrefixExpand(effective)) {
            const QString pathFold = keywordFold(p);
            qint64 id = ids.value(pathFold, 0);
            if (!id) {
                const QString leaf = keywordLeafOf(p);
                insKw.addBindValue(leaf);
                insKw.addBindValue(keywordFold(leaf));
                insKw.addBindValue(p);
                insKw.addBindValue(pathFold);
                if (!insKw.exec()) return false;
                /* Not lastInsertId alone: after DO NOTHING it reports the previous
                   insert's rowid. See Catalog::keywordIdLocked. */
                id = insKw.numRowsAffected() > 0 ? insKw.lastInsertId().toLongLong() : 0;
                if (!id) {
                    /* DO NOTHING fired -- the row exists from an earlier image. */
                    selKw.addBindValue(pathFold);
                    if (selKw.exec() && selKw.next()) id = selKw.value(0).toLongLong();
                    selKw.finish();
                }
                if (!id) continue;
                ids.insert(pathFold, id);
                paths << p;
            }
            insLink.addBindValue(imageId);
            insLink.addBindValue(id);
            if (!insLink.exec()) return false;
        }
    }
    img.finish();

    if (!seedVocab) return true;

    /*  SEED THE AUTHORED VOCABULARY from what was just observed, so the Keywords dock
        opens on the user's own hierarchy rather than on an empty tree they would have to
        find a button to fill. The same code later backs "Build vocabulary from catalog".

        SHALLOWEST FIRST, so a parent's row always exists before a child needs its id.
        Prefix expansion guarantees every intermediate path is in the list, so no parent
        can be missing -- only out of order, which the sort fixes. */
    std::stable_sort(paths.begin(), paths.end(),
                     [](const QString &a, const QString &b) {
                         return a.count('|') < b.count('|');
                     });

    QSqlQuery insVocab(db);
    insVocab.prepare("INSERT INTO vocab (name, namefold, path, pathfold, parent)"
                     " VALUES (?, ?, ?, ?, ?)"
                     " ON CONFLICT(pathfold) DO NOTHING");
    QHash<QString, qint64> vocabIds;    // pathfold -> vocab.id

    for (const QString &p : paths) {
        const QString pathFold = keywordFold(p);
        const QString parent = keywordParentPath(p);
        const QString leaf = keywordLeafOf(p);

        QVariant parentId;              // stays NULL for a root
        if (!parent.isEmpty()) {
            const qint64 pid = vocabIds.value(keywordFold(parent), 0);
            if (pid) parentId = pid;
        }

        insVocab.addBindValue(leaf);
        insVocab.addBindValue(keywordFold(leaf));
        insVocab.addBindValue(p);
        insVocab.addBindValue(pathFold);
        insVocab.addBindValue(parentId);
        if (!insVocab.exec()) return false;

        /*  A path the vocabulary already holds is refused by DO NOTHING, and lastInsertId
            would then hand back the PREVIOUS row's id -- parenting this path's children
            under the wrong node. Look the existing row up instead. */
        qint64 id = insVocab.numRowsAffected() > 0
                        ? insVocab.lastInsertId().toLongLong() : 0;
        if (!id) {
            QSqlQuery sel(db);
            sel.prepare("SELECT id FROM vocab WHERE pathfold = ?");
            sel.addBindValue(pathFold);
            if (sel.exec() && sel.next()) id = sel.value(0).toLongLong();
        }
        if (id) vocabIds.insert(pathFold, id);
    }

    return true;
}

}   // namespace

bool CacheDb::migrate(QSqlDatabase &db)
{
/*
    Bring the schema to kSchemaVersion, using PRAGMA user_version as the marker.

    ADDITIVE ONLY, and the version is a floor rather than an exact match: a file written
    by a NEWER Winnow is refused (returning false, so it is moved aside and rebuilt)
    rather than downgraded, because a rebuild costs re-rendering while a downgrade would
    silently discard whatever the newer build was keeping. New tables get a new version
    number and a new block below (version 3 added the catalog); existing tables are
    extended with ALTER TABLE ADD COLUMN, never redefined in place.
*/
    QSqlQuery q(db);

    int version = 0;
    if (q.exec("PRAGMA user_version") && q.next()) version = q.value(0).toInt();
    if (version > kSchemaVersion) {
        gMigrateError = QString("the index is schema %1, newer than this Winnow's %2")
                            .arg(version).arg(kSchemaVersion);
        return false;
    }
    if (version == kSchemaVersion) return true;

    gMigrateError.clear();
    if (!db.transaction()) {
        gMigrateError = db.lastError().text();
        return false;
    }

    if (version < 1) {
        /* devpreview: the develop-preview index. One row per image that has a cached
           full-resolution preview; id names the file on disk as <id in hex>.jpg.

           folder is stored rather than derived so the diagnostics report can GROUP BY it
           instead of splitting a quarter of a million paths in memory.

           The evict index is (live, used) because that is exactly the eviction order --
           demoted entries first, then least recently used -- so choosing what to drop is
           an index scan of only the rows actually being dropped. */
        const char *ddl[] = {
            "CREATE TABLE IF NOT EXISTS devpreview ("
            "  id       INTEGER PRIMARY KEY,"
            "  path     TEXT    NOT NULL,"
            "  folder   TEXT    NOT NULL,"
            "  hash     TEXT    NOT NULL,"
            "  bytes    INTEGER NOT NULL,"
            "  used     INTEGER NOT NULL,"
            "  live     INTEGER NOT NULL DEFAULT 1,"
            "  vol      TEXT    NOT NULL DEFAULT '',"
            "  srcsize  INTEGER NOT NULL DEFAULT 0,"
            "  srcmtime INTEGER NOT NULL DEFAULT 0)",
            "CREATE UNIQUE INDEX IF NOT EXISTS devpreview_path ON devpreview(path)",
            "CREATE INDEX IF NOT EXISTS devpreview_evict ON devpreview(live, used)",
            "CREATE INDEX IF NOT EXISTS devpreview_folder ON devpreview(folder)",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 2) {
        /* pathkey: the NORMALISED lookup key (Cache/pathkey.h). path keeps whatever
           spelling the filesystem gave us -- it is what gets stat'd and what the
           diagnostics report shows -- while every WHERE clause matches on pathkey.

           The backfill has to happen in C++ because the normalisation is not expressible
           in SQL (SQLite's LOWER is ASCII-only, and neither cleanPath nor NFC has an
           equivalent at all), which is why this block computes and writes the column
           row by row before the unique index goes on. */
        const char *addCol =
            "ALTER TABLE devpreview ADD COLUMN pathkey TEXT NOT NULL DEFAULT ''";
        if (!q.exec(QString::fromLatin1(addCol))) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }

        QList<QPair<qint64, QString>> rows;
        {
            QSqlQuery sel(db);
            if (!sel.exec("SELECT id, path FROM devpreview")) {
                gMigrateError = sel.lastError().text();
                db.rollback();
                return false;
            }
            while (sel.next())
                rows.append({sel.value(0).toLongLong(), sel.value(1).toString()});
        }
        {
            QSqlQuery upd(db);
            upd.prepare("UPDATE devpreview SET pathkey = ? WHERE id = ?");
            for (const auto &r : rows) {
                upd.addBindValue(cachePathKey(r.second));
                upd.addBindValue(r.first);
                if (!upd.exec()) {
                    gMigrateError = upd.lastError().text();
                    db.rollback();
                    return false;
                }
            }
        }

        /* Two rows that were distinct byte-exactly can fold to ONE key -- the same image
           reached by two spellings is exactly the waste this column exists to stop. The
           unique index below would FAIL on them, and a failed migration costs the user
           their whole cache, so collapse them first. Highest id wins: ids are monotonic,
           so that is the most recently created row. The payloads of the dropped rows
           become strays and reconcile() collects them. */
        const char *dedupe =
            "DELETE FROM devpreview WHERE id NOT IN"
            " (SELECT MAX(id) FROM devpreview GROUP BY pathkey)";
        if (!q.exec(QString::fromLatin1(dedupe))) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }

        if (!q.exec("DROP INDEX IF EXISTS devpreview_path")
            || !q.exec("CREATE UNIQUE INDEX IF NOT EXISTS devpreview_pathkey"
                       " ON devpreview(pathkey)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 3) {
        /* THE CATALOG. Everything Winnow has learned about images it has seen, so a
           keyword or title search can answer across folders instead of only inside the
           one currently loaded. See notes/Documentation.txt "Keywords and Cataloguing".

           STILL DERIVED, STILL REBUILDABLE. Every column here is re-readable from the
           image and its sidecar, which is what keeps the failure policy of this whole
           file ("move it aside and rebuild") honest. The ONE thing that would not be
           rebuildable -- the list of folders the user nominated for background scanning
           -- deliberately lives in QSettings instead, because moveAside() discards this
           file without asking and user intent is not derived data.

           image.folder is denormalised, like devpreview.folder, so a folder category or a
           prune-by-folder is an index seek rather than a quarter of a million paths
           taken apart in memory. */
        const char *ddl[] = {
            "CREATE TABLE IF NOT EXISTS image ("
            "  id           INTEGER PRIMARY KEY,"
            "  pathkey      TEXT    NOT NULL,"
            "  path         TEXT    NOT NULL,"
            "  folder       TEXT    NOT NULL,"
            "  vol          TEXT    NOT NULL DEFAULT '',"
            "  filename     TEXT    NOT NULL DEFAULT '',"
            "  ext          TEXT    NOT NULL DEFAULT '',"
            /* Freshness. sidecarmtime is what makes an edit made in Lightroom -- which
               rewrites the .xmp and never touches the raw -- reindex on next sight. */
            "  srcsize      INTEGER NOT NULL DEFAULT 0,"
            "  srcmtime     INTEGER NOT NULL DEFAULT 0,"
            "  sidecarmtime INTEGER NOT NULL DEFAULT 0,"
            "  indexed      INTEGER NOT NULL DEFAULT 0,"
            "  live         INTEGER NOT NULL DEFAULT 1,"
            /* Category values and range filters. */
            "  captured     INTEGER,"
            "  rating       INTEGER NOT NULL DEFAULT 0,"
            "  label        TEXT    NOT NULL DEFAULT '',"
            "  pick         INTEGER NOT NULL DEFAULT 0,"
            "  title        TEXT    NOT NULL DEFAULT '',"
            "  creator      TEXT    NOT NULL DEFAULT '',"
            "  copyright    TEXT    NOT NULL DEFAULT '',"
            "  make         TEXT    NOT NULL DEFAULT '',"
            "  model        TEXT    NOT NULL DEFAULT '',"
            "  lens         TEXT    NOT NULL DEFAULT '',"
            "  iso          INTEGER NOT NULL DEFAULT 0,"
            "  aperture     REAL    NOT NULL DEFAULT 0,"
            "  shutter      REAL    NOT NULL DEFAULT 0,"
            "  focallength  REAL    NOT NULL DEFAULT 0,"
            "  width        INTEGER NOT NULL DEFAULT 0,"
            "  height       INTEGER NOT NULL DEFAULT 0,"
            "  gpscoord     TEXT    NOT NULL DEFAULT '')",
            "CREATE UNIQUE INDEX IF NOT EXISTS image_pathkey ON image(pathkey)",
            "CREATE INDEX IF NOT EXISTS image_folder   ON image(folder)",
            "CREATE INDEX IF NOT EXISTS image_captured ON image(captured)",
            "CREATE INDEX IF NOT EXISTS image_model    ON image(model)",
            "CREATE INDEX IF NOT EXISTS image_lens     ON image(lens)",
            "CREATE INDEX IF NOT EXISTS image_live     ON image(live, id)",

            /* Keywords, normalised. A flat dc:subject keyword has path = ''. A
               hierarchical one carries its full Lightroom path, and one row is inserted
               per ANCESTOR as well, wired by parent -- which is what lets a search for
               "Wildlife" reach an image whose only keyword is "Heron".

               SUPERSEDED AT VERSION 4, which re-keys this table on the name alone and
               blanks path/pathfold/parent. This block stays as written because it
               describes what a version 3 FILE contains, which is what the migration below
               has to read; it is not what a current database looks like. */
            "CREATE TABLE IF NOT EXISTS keyword ("
            "  id       INTEGER PRIMARY KEY,"
            "  name     TEXT NOT NULL,"
            "  namefold TEXT NOT NULL,"
            "  path     TEXT NOT NULL DEFAULT '',"
            "  pathfold TEXT NOT NULL DEFAULT '',"
            "  parent   INTEGER REFERENCES keyword(id) ON DELETE SET NULL)",
            "CREATE UNIQUE INDEX IF NOT EXISTS keyword_key"
            " ON keyword(pathfold, namefold)",
            "CREATE INDEX        IF NOT EXISTS keyword_name ON keyword(namefold)",

            /* PRAGMA foreign_keys is ON (applyPragmas), so these cascades really fire:
               deleting an image row takes its keyword links with it. */
            "CREATE TABLE IF NOT EXISTS image_keyword ("
            "  image_id   INTEGER NOT NULL REFERENCES image(id)   ON DELETE CASCADE,"
            "  keyword_id INTEGER NOT NULL REFERENCES keyword(id) ON DELETE CASCADE,"
            "  PRIMARY KEY (image_id, keyword_id)) WITHOUT ROWID",
            "CREATE INDEX IF NOT EXISTS image_keyword_kw"
            " ON image_keyword(keyword_id, image_id)",

            /* Free text. rowid == image.id, so a hit joins straight back with no mapping
               table. A PLAIN fts5 table, not contentless and not external-content:
               contentless needs the original text handed back on every delete (so a
               second copy is kept anyway) and external-content cannot span the
               image_keyword join. The duplicate text costs ~200 bytes an image and buys
               prefix, AND/OR/NOT, phrase and BM25 ranking with no query code of ours. */
            "CREATE VIRTUAL TABLE IF NOT EXISTS image_fts USING fts5("
            "  keywords, title, creator, copyright, gear, filename,"
            "  tokenize = 'unicode61 remove_diacritics 2')",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 4) {
        /* FLAT KEYWORDS. A keyword's identity becomes its NAME, where schema 3 keyed it
           on (path, name) and so stored a hierarchical tag TWICE -- once as the flat
           dc:subject leaf and once as the hierarchy node -- which put the same keyword in
           the category list twice with the image counts split between the entries. See
           Metadata/keywordpaths.h for why flat, and notes/Documentation.txt.

           THIS MIGRATES IN PLACE AND RE-READS NOTHING. Everything needed is already here:
           schema 3's writer linked the image to every ANCESTOR as well as the leaf, so
           the flat link set is already correct and only the rows need merging. Rebuilding
           instead would mean re-parsing an entire library to recover facts the database
           already holds.

           ORDER MATTERS. Contexts are derived BEFORE the surplus rows are deleted,
           because they are derived from those rows' parent pointers. */
        const char *ddl[] = {
            /* Which parents a keyword name has been seen under. This is all that remains
               of the hierarchy, and it exists for one purpose: a name recorded under more
               than one parent is AMBIGUOUS ("Vancouver" under both Canada and USA), which
               the docks color and the user resolves with an exclude filter. */
            "CREATE TABLE IF NOT EXISTS keyword_context ("
            "  keyword_id INTEGER NOT NULL REFERENCES keyword(id) ON DELETE CASCADE,"
            "  parent_id  INTEGER NOT NULL REFERENCES keyword(id) ON DELETE CASCADE,"
            "  PRIMARY KEY (keyword_id, parent_id)) WITHOUT ROWID",
            "CREATE INDEX IF NOT EXISTS keyword_context_kw"
            " ON keyword_context(keyword_id)",

            /* old id -> the id that survives for that name. MIN(id) is arbitrary but
               stable; whichever row wins, its name column already holds the leaf name,
               because schema 3 stored a hierarchy node's name as its leaf. */
            "CREATE TEMP TABLE kw_canon ("
            "  old_id INTEGER PRIMARY KEY,"
            "  new_id INTEGER NOT NULL)",
            "INSERT INTO kw_canon (old_id, new_id)"
            " SELECT k.id,"
            "        (SELECT MIN(k2.id) FROM keyword k2 WHERE k2.namefold = k.namefold)"
            " FROM keyword k",

            /* Contexts, from the old parent pointers, mapped through the canonical ids.
               The new_id <> parent guard drops a node that would end up its own parent
               (a path like "A|A"), which is not a meaningful ambiguity. */
            "INSERT OR IGNORE INTO keyword_context (keyword_id, parent_id)"
            " SELECT c.new_id, p.new_id"
            " FROM keyword k"
            " JOIN kw_canon c ON c.old_id = k.id"
            " JOIN kw_canon p ON p.old_id = k.parent"
            " WHERE k.parent IS NOT NULL AND c.new_id <> p.new_id",

            /* Re-point the image links, then drop the ones that pointed at a row about to
               go. INSERT OR IGNORE because two rows for the same name on the same image
               -- exactly the Lightroom double this migration exists to remove -- collapse
               onto the (image_id, keyword_id) primary key. */
            "INSERT OR IGNORE INTO image_keyword (image_id, keyword_id)"
            " SELECT ik.image_id, c.new_id"
            " FROM image_keyword ik"
            " JOIN kw_canon c ON c.old_id = ik.keyword_id"
            " WHERE c.new_id <> ik.keyword_id",
            "DELETE FROM image_keyword WHERE keyword_id IN"
            " (SELECT old_id FROM kw_canon WHERE new_id <> old_id)",

            "DELETE FROM keyword WHERE id IN"
            " (SELECT old_id FROM kw_canon WHERE new_id <> old_id)",

            /* One row per name now, so the name alone can carry the unique index. */
            "DROP INDEX IF EXISTS keyword_key",
            "CREATE UNIQUE INDEX IF NOT EXISTS keyword_namekey ON keyword(namefold)",

            /* path/pathfold/parent are DEAD from here on -- kept as columns because this
               file's rule is additive-only (a dropped column cannot be walked back if an
               older build opens the file), but blanked so nothing can read them and
               believe the hierarchy is still maintained. keyword_context is the only
               record of it now. */
            "UPDATE keyword SET path = '', pathfold = '', parent = NULL",

            "DROP TABLE kw_canon",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 5) {
        /* thumb: the browsing thumbnail, so scrolling an unvisited region of a
           250,000-image catalog does not have to open a file per row. Keyed on
           pathkey (Cache/pathkey.h), the same key the image table uses.

           THE PAYLOAD IS A BLOB, WHICH IS THE OPPOSITE OF WHAT devpreview DOES,
           and the difference is the payload size rather than a change of mind. A
           devPreview is a full-resolution JPEG at one to three megabytes, where a
           file is the right container and the database would be doing nothing but
           adding a copy. A thumbnail is ten to thirty kilobytes; at a quarter of a
           million of them that is 250,000 files and inodes to hold a few
           gigabytes, and the per-file open dominates the read. SQLite is faster
           than the filesystem for blobs of roughly this size and its page cache
           serves a scroll from memory, which is exactly the access pattern here.

           The columns otherwise mirror devpreview on purpose, so the two share one
           eviction and sweep POLICY even though they do not share a container:
           (live, used) is the eviction order -- demoted entries first, then least
           recently used -- srcsize/srcmtime are the staleness stamp that catches an
           image edited outside Winnow, and vol lets the sweep tell "deleted" from
           "that disk is not plugged in". folder is stored rather than derived so a
           diagnostics report can GROUP BY it. */
        const char *ddl[] = {
            "CREATE TABLE IF NOT EXISTS thumb ("
            "  pathkey  TEXT    PRIMARY KEY,"
            "  path     TEXT    NOT NULL,"
            "  folder   TEXT    NOT NULL,"
            "  jpg      BLOB    NOT NULL,"
            "  w        INTEGER NOT NULL DEFAULT 0,"
            "  h        INTEGER NOT NULL DEFAULT 0,"
            "  bytes    INTEGER NOT NULL DEFAULT 0,"
            "  used     INTEGER NOT NULL DEFAULT 0,"
            "  live     INTEGER NOT NULL DEFAULT 1,"
            "  vol      TEXT    NOT NULL DEFAULT '',"
            "  srcsize  INTEGER NOT NULL DEFAULT 0,"
            "  srcmtime INTEGER NOT NULL DEFAULT 0)",
            "CREATE INDEX IF NOT EXISTS thumb_evict ON thumb(live, used)",
            "CREATE INDEX IF NOT EXISTS thumb_folder ON thumb(folder)",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 6) {
        /* THE CATALOG BECOMES THE PERSISTENT FORM OF A ROW, not just a search
           index. Serving a datamodel row's metadata from the catalog was
           fingerprinted against reading it from the file, and these columns are
           exactly what diverged: fields a row DISPLAYS that a search never
           needed. orientation is the one that mattered -- it drives rotation.

           ALTER TABLE ADD COLUMN, one statement each, which is what makes this
           migration cheap: SQLite rewrites no rows, and every existing row gets
           the declared default. The rows are then STALE rather than wrong -- the
           freshness stamp still matches, so nothing re-reads them and the new
           columns stay at their defaults until the image is next indexed. That
           is why the version bump alone is not enough and the note below
           matters. */
        const char *ddl[] = {
            "ALTER TABLE image ADD COLUMN orientation INTEGER NOT NULL DEFAULT 0",
            "ALTER TABLE image ADD COLUMN exposurecomp TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN focusx REAL NOT NULL DEFAULT -1",
            "ALTER TABLE image ADD COLUMN focusy REAL NOT NULL DEFAULT -1",
            "ALTER TABLE image ADD COLUMN email TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN url TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN orig_rating TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN orig_label TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN orig_creator TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN orig_title TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN orig_copyright TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN orig_email TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN orig_url TEXT NOT NULL DEFAULT ''",
            "ALTER TABLE image ADD COLUMN developed INTEGER NOT NULL DEFAULT 0",
            "ALTER TABLE image ADD COLUMN devpreviewkey TEXT NOT NULL DEFAULT ''",
            /* EVERY EXISTING ROW IS NOW INCOMPLETE, and its freshness stamp says
               otherwise. Clearing the stamp is what makes the next visit to a
               folder re-read and re-index those images instead of trusting
               columns that were never filled. It costs a re-index of what has
               been catalogued so far; leaving it would mean serving zeros for
               orientation forever, which is a wrong picture rather than a slow
               one. */
            "UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 7) {
        /* THE HIERARCHICAL KEYWORD PATHS, AS THE FILE SPELLED THEM. Schema 3
           stored the hierarchy as structure and schema 4 flattened it to node
           names, deliberately -- the flat vocabulary is what is searched and
           filtered, and keeping two representations of the same fact is what
           made them disagree. But the ORIGINAL "A|B|C" strings are a fact of
           their own: they are what lr:hierarchicalSubject said, they are what a
           row's searchable text is built from, and once discarded they cannot be
           rebuilt from the flattened form.

           So they are stored verbatim, as one newline-separated blob, and NOT
           indexed. The searchable text a datamodel row carries includes them, so
           a row served from the catalog without them searched differently from
           the same row read from its file -- which is the whole reason this
           column exists.

           Stamps cleared for the same reason as schema 6: an existing row is now
           incomplete while claiming to be current. */
        const char *ddl[] = {
            "ALTER TABLE image ADD COLUMN keywordpaths TEXT NOT NULL DEFAULT ''",
            /* shootingInfo is a DERIVED string -- model, focal length, shutter,
               aperture, ISO composed into one line -- so storing it looks
               redundant. It is not. Metadata::loadImageMetadata composes it only
               when the read SUCCEEDED, and Thumb::setImageDimensions marks a row
               MetaLoaded from the thumbnail path whether the read succeeded or
               not. So a row can be MetaLoaded, and therefore catalogued, with the
               string legitimately empty -- and nothing in the row records which
               happened, so it cannot be recomposed. Recomposing it unconditionally
               was tried and simply moved the mismatch to a different file.

               The real defect is upstream (MetaLoaded meaning two things), and it
               is not this schema's to fix; storing the string is the honest way to
               reproduce a row without pretending to know how it was made. */
            "ALTER TABLE image ADD COLUMN shootinginfo TEXT NOT NULL DEFAULT ''",
            /* THE LITERAL dc:subject LIST, which is a THIRD keyword fact and not
               a duplicate of the other two. keyword/image_keyword hold the FLAT
               vocabulary (leaves plus every ancestor) because that is what is
               searched and filtered; keywordpaths holds the hierarchical strings;
               this holds what dc:subject actually said.

               The datamodel keeps all three apart deliberately -- only the
               literal list may ever be written back to a file, because emitting
               the flattened one as dc:subject would put every ancestor into the
               user's own metadata. A row served from the catalog with the flat
               list in the literal column would do exactly that on the next
               sidecar write. */
            "ALTER TABLE image ADD COLUMN keywords_literal TEXT NOT NULL DEFAULT ''",
            "UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 8) {
/*
    A DATA REPAIR, not a schema change, and the only one here -- user_version is used as
    the one-shot marker because there is no other durable "this has been done" in the
    file.

    WHAT WENT WRONG. The catalog scanner walked roots that were spelled with a trailing
    separator (the folder tree spells them that way, and the old catalogRoots setting
    stored what it was given), and Utilities::subFolderTree builds a subfolder path by
    concatenation -- so every row a scan wrote below such a root carries a DOUBLED
    SEPARATOR in its path: /Users/x/Pictures//1980/03/img.jpg. The scope table now
    normalises the path at every door, so no new row can look like this; these are the
    rows already written.

    IT NEVER SHOWED THE WRONG PICTURE, and that is why it went unnoticed for a whole
    library. pathkey runs through QDir::cleanPath (Cache/pathkey.h), which collapses the
    separator, so every LOOKUP matched and no duplicate row was ever inserted. Only the
    stored `path` -- which is what searches hand back to the datamodel, to availability
    checks and to the file operations -- carries the doubled form.

    COLLIDING ROWS GO, THE REST ARE REWRITTEN. A doubled row whose cleaned path already
    exists as another row is a duplicate of it; the FTS row goes first, since image_fts
    has no foreign key onto image. devpreview is repaired more cautiously: its path index
    is UNIQUE and each row names a JPEG on disk, so a colliding row is LEFT ALONE rather
    than deleted -- deleting it would orphan a file that nothing would ever collect. Those
    few are evicted by the cache in the normal way.

    THE LOOP is for the pathological case only. replace() collapses each pair once, so a
    tripled separator would need a second pass; the bound is there because a fixed number
    of passes is easier to be sure of than an argument about how many are enough.
*/
        const char *repair[] = {
            "DELETE FROM image_fts WHERE rowid IN"
            " (SELECT a.id FROM image a WHERE a.path LIKE '%//%'"
            "   AND EXISTS (SELECT 1 FROM image b WHERE b.path ="
            "               replace(a.path, '//', '/') AND b.id <> a.id))",
            "DELETE FROM image WHERE path LIKE '%//%'"
            " AND EXISTS (SELECT 1 FROM image b WHERE b.path ="
            "             replace(image.path, '//', '/') AND b.id <> image.id)",
            "UPDATE image SET path = replace(path, '//', '/') WHERE path LIKE '%//%'",
            "UPDATE image SET folder = replace(folder, '//', '/')"
            " WHERE folder LIKE '%//%'",
            "UPDATE devpreview SET path = replace(path, '//', '/')"
            " WHERE path LIKE '%//%'"
            " AND NOT EXISTS (SELECT 1 FROM devpreview b WHERE b.path ="
            "                 replace(devpreview.path, '//', '/')"
            "                 AND b.id <> devpreview.id)",
            "UPDATE devpreview SET folder = replace(folder, '//', '/')"
            " WHERE folder LIKE '%//%'",
        };
        for (int pass = 0; pass < 4; ++pass) {
            for (const char *sql : repair) {
                if (!q.exec(QString::fromLatin1(sql))) {
                    gMigrateError = q.lastError().text();
                    db.rollback();
                    return false;
                }
            }
            QSqlQuery left(db);
            if (!left.exec("SELECT (SELECT COUNT(*) FROM image WHERE path LIKE '%//%')"
                           " + (SELECT COUNT(*) FROM image WHERE folder LIKE '%//%')")
                || !left.next() || left.value(0).toInt() == 0) {
                break;
            }
        }
    }

    if (version < 9) {
/*
    A FILE WINNOW CANNOT PARSE STILL HAS TO BE ACCOUNTABLE FOR. The scanner drops what it
    cannot read, so such a file was on disk, absent from the index, and invisible: the
    only evidence was a difference between two counts that no amount of scanning closed.
    The flag lets the scan record a stub row for it, and Catalog::Availability report it,
    so the user can see the list rather than a number.

    NO STAMP RESET here, unlike schemas 6 and 7. Those widened what a row MEANS, so
    existing rows became incomplete while claiming to be current; this column describes
    rows that were never written at all, and defaulting every existing row to 0 -- "reads
    fine" -- is exactly true of every row that exists.
*/
        if (!q.exec("ALTER TABLE image ADD COLUMN unreadable INTEGER NOT NULL DEFAULT 0")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 10) {
/*
    KEYWORD IDENTITY GOES BACK TO THE PATH, reversing schema 4.

    WHY, GIVEN SCHEMA 4's REASONS WERE GOOD ONES. Two of the three still hold and are
    answered differently rather than denied. The Lightroom double -- the same tag listed
    once as a dc:subject leaf and once as a hierarchical path -- is now resolved by LEAF
    CONSUMPTION in keywordEffectivePaths, so it never becomes two rows. A file with no
    hierarchy is not a degraded case, because a flat list is a tree of depth one. What
    schema 4 bought and this gives up is nothing; what it COST was that a name used in two
    places became one keyword, and that cost turned out to be large: a real user
    vocabulary of 3,975 keywords had 59 names appearing under more than one parent, with
    their image counts merged and no way to tell them apart.

    ANCESTOR SEARCH STAYS FREE. Every image is linked to every ANCESTOR PREFIX of every
    path it carries, not just the leaf -- so a filter on "Fauna" reaches an image tagged
    only "Fauna|Bird|Heron" by plain equality on pathfold. No subtree walk in the
    predicate, no LIKE, no recursive CTE; the cost is paid once, at write time. That is
    what lets Datamodel/filterpredicate.h and BuildFilters::countKeywords stay untouched.

    keyword_context IS RETIRED. It existed only to mark a name as ambiguous, and under
    path identity there is no ambiguity to mark: the two Vancouvers are two rows. The
    table is emptied and kept, because this file's rule is additive-only.

    path / pathfold / parent NEED NO ALTER -- schema 3 created them and schema 4 blanked
    them rather than dropping them, for exactly this kind of reason. parent stays NULL and
    unused: it is a second representation of what pathfold already carries, and
    maintaining two of those is what schema 3 -> 4 was undone for.

    THE STAMP RESET IS NARROW, and schemas 6 and 7 are the wrong precedent for it. Those
    widened what EVERY row means, so every row had to be re-read. This does not: a row
    that had keywordpaths and keywords_literal was rebuilt from them exactly, and is as
    correct after the migration as a re-read would make it. Only a CARRIED-FORWARD row --
    indexed before schema 7, so it had neither column and kept its old keyword names as
    depth-1 paths -- is missing hierarchy a re-read would recover.

    RESETTING EVERY ROW WAS ACTIVELY HARMFUL, which is how this was found. A stamp of -1
    never matches the file, so MW::refreshStaleRows (the scroll-in verification) treats
    the row as out of date, CLEARS ITS ICON and queues a re-read. Doing that to a whole
    43,000-image library meant thumbnails blanking as they scrolled into view, continuous
    re-reading, and -- because clearing a row decrements metadataAttemptedCount --
    G::allMetadataAttempted flapping false, which silently disabled the filter panel. One
    over-broad UPDATE, three symptoms that looked unrelated to it and to each other.
*/
        const char *ddl[] = {
            /* THE AUTHORED VOCABULARY, and it is a SEPARATE table from keyword on
               purpose. keyword is OBSERVED: its rows are created as a side effect of
               indexing and cascade away with their images, and its identity is pathfold,
               which changes wholesale when a node is renamed. vocab is AUTHORED: its rows
               are user intent, only an explicit delete removes one, it holds branches no
               image uses yet, and its identity is an id that SURVIVES a rename -- as it
               must, because the synonyms and the export flag attach to the node rather
               than to its current spelling. One table cannot be keyed both ways.

               They join on pathfold. A vocab row with no keyword match is a branch with
               no images; a keyword row with no vocab match is a tag found in a file
               that the user has not filed yet.

               Created here rather than in a schema of its own so the dock that uses it
               needs no migration when it lands.

               RETIRED: the live vocabulary is in userdata.db (Datamodel/userdb.h, its
               schema 2), because it is the user's work and this file may be moved aside
               and rebuilt. UserDb copies this table once and nothing reads it after
               that. The DDL and the seeding below stay, as migration history -- an old
               index still seeds here first and the copy picks it up -- and the table is
               not dropped, because this schema is additive only. */
            "CREATE TABLE IF NOT EXISTS vocab ("
            "  id         INTEGER PRIMARY KEY,"
            "  name       TEXT    NOT NULL,"
            "  namefold   TEXT    NOT NULL,"
            "  path       TEXT    NOT NULL,"
            "  pathfold   TEXT    NOT NULL,"
            "  parent     INTEGER REFERENCES vocab(id) ON DELETE CASCADE,"
            "  synonyms   TEXT    NOT NULL DEFAULT '',"
            "  exportable INTEGER NOT NULL DEFAULT 1,"
            "  sort       INTEGER NOT NULL DEFAULT 0)",
            "CREATE UNIQUE INDEX IF NOT EXISTS vocab_pathkey ON vocab(pathfold)",
            /* By LEAF name, which is what the type-ahead completer searches: typing
               "vancouv" must offer both Vancouvers as distinct entries. */
            "CREATE INDEX IF NOT EXISTS vocab_namefold ON vocab(namefold)",
            "CREATE INDEX IF NOT EXISTS vocab_parent   ON vocab(parent)",

            /* CARRY-FORWARD SNAPSHOT, taken BEFORE the deletes below and restricted to
               the only rows that need it: those indexed before schema 7, which have
               neither keywordpaths nor keywords_literal to rebuild from. On a modern
               index this selects nothing. */
            "CREATE TEMP TABLE kw_carry AS"
            " SELECT ik.image_id AS image_id, k.name AS name"
            " FROM image_keyword ik"
            " JOIN keyword k ON k.id = ik.keyword_id"
            " JOIN image i   ON i.id = ik.image_id"
            " WHERE i.keywordpaths = '' AND i.keywords_literal = ''",

            "DELETE FROM keyword_context",
            "DELETE FROM image_keyword",
            "DELETE FROM keyword",

            /* The rows are gone, so the unique key can move without a conflict. */
            "DROP INDEX IF EXISTS keyword_namekey",
            "CREATE UNIQUE INDEX IF NOT EXISTS keyword_pathkey ON keyword(pathfold)",
            /* keyword_name (namefold, from schema 3) is KEPT and now indexes the LEAF
               name, which is what a completer and a "where else is this name used?"
               lookup want. */
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }

        if (!rebuildPathKeyedKeywords(db, /*seedVocab*/ true)) {
            gMigrateError = "the keyword table rebuild failed";
            db.rollback();
            return false;
        }

        const char *after[] = {
            /*  Carried-forward rows only. kw_carry holds exactly the images that had
                keyword links but neither verbatim column, which is the whole of the set
                that would gain anything from being read again. */
            "UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1"
            " WHERE id IN (SELECT image_id FROM kw_carry)",
            "DROP TABLE IF EXISTS kw_carry",
        };
        for (const char *sql : after) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 11) {
    /*
        NO DDL AT ALL -- the DERIVATION changed, not the shape.

        keywordEffectivePaths used to consume only a path's LEAF from dc:subject, so every
        ANCESTOR name Lightroom writes with "export containing keywords" survived as a
        phantom depth-1 keyword: a top-level "Squirrel" beside the real
        "Fauna|Animal|Squirrel", each with its own count and nothing in the Filters panel
        to tell them apart. It now consumes every node of every path.

        The links already in the index were derived under the old rule and no file has
        changed, so nothing would re-read them -- the freshness stamp is still correct,
        which is exactly why this has to be a migration rather than something that heals
        on its own. The keyword tables are rebuilt from image.keywordpaths and
        image.keywords_literal, which the rows already hold verbatim, so NO IMAGE IS READ
        and no stamp is touched.

        THE SCHEMA 10 CARRY-FORWARD IS NOT REPEATED. It existed for rows indexed before
        schema 7, which have neither verbatim column; schema 10 already reset those rows'
        stamps so they are re-read from their files. A row that still has neither column
        here has nothing to rebuild FROM, and its links are left exactly as they are
        rather than being deleted -- which is what the empty kw_carry table gives us for
        free, since rebuildPathKeyedKeywords reads it and finds nothing to carry.
    */
        const char *ddl[] = {
            "CREATE TEMP TABLE kw_carry AS"
            " SELECT ik.image_id AS image_id, k.name AS name"
            " FROM image_keyword ik"
            " JOIN keyword k ON k.id = ik.keyword_id"
            " JOIN image i   ON i.id = ik.image_id"
            " WHERE i.keywordpaths = \'\' AND i.keywords_literal = \'\'",
            "DELETE FROM keyword_context",
            "DELETE FROM image_keyword",
            "DELETE FROM keyword",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
        if (!rebuildPathKeyedKeywords(db, /*seedVocab*/ true)) {
            gMigrateError = "the keyword table rebuild failed";
            db.rollback();
            return false;
        }
        if (!q.exec("DROP TABLE IF EXISTS kw_carry")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 12) {
    /*
        NO DDL EITHER -- the third data repair, and the same two tables as version 11.

        THE LINKS HAD DRIFTED FROM THE TEXT THEY ARE DERIVED FROM. On the author's
        43,000-image library a 300-image sample found 179 rows whose image_keyword links
        did not match the prefix expansion of their own keywordpaths and keywords_literal:
        1,285 links missing and 689 present that the image does not carry. One image's
        text read "Buoy|Thing", "Location|Canada|BC|Southern BC|Kettle River Recreation
        Area" and "Thing|Rain" while its links read "People" and "Thing|Rain" -- not
        expanded, most of them absent, and one belonging to some other picture entirely.

        WHAT THAT COSTS is two counts of the same keyword that disagree. The Filters panel
        counts the datamodel, which is built from the text; the Keywords dock and every
        catalog keyword search count the links. So a keyword read 574 images in one panel
        and 1 in the other, which is how this was found.

        NOTHING HEALS IT ON ITS OWN, which is why it is a migration. The text columns are
        correct and the files are unchanged, so every freshness stamp still matches and
        Catalog::commit skips the row -- a rescan is precisely the thing that cannot fix
        it, and the user reported exactly that.

        THE ROOT CAUSE WAS NOT ESTABLISHED HERE, and the links did drift again. It was
        found at schema 15: Catalog::keywordIdLocked trusted lastInsertId() after an
        ON CONFLICT DO NOTHING. See the version < 15 block.

        seedVocab IS FALSE. See rebuildPathKeyedKeywords: seeding is additive and would
        push every observed path back into the vocabulary the user curates, including the
        mis-parented ones they have since filed away.
    */
        const char *ddl[] = {
            "CREATE TEMP TABLE kw_carry AS"
            " SELECT ik.image_id AS image_id, k.name AS name"
            " FROM image_keyword ik"
            " JOIN keyword k ON k.id = ik.keyword_id"
            " JOIN image i   ON i.id = ik.image_id"
            " WHERE i.keywordpaths = \'\' AND i.keywords_literal = \'\'",
            "DELETE FROM keyword_context",
            "DELETE FROM image_keyword",
            "DELETE FROM keyword",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
        if (!rebuildPathKeyedKeywords(db, /*seedVocab*/ false)) {
            gMigrateError = "the keyword table rebuild failed";
            db.rollback();
            return false;
        }
        if (!q.exec("DROP TABLE IF EXISTS kw_carry")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 13) {
        /* demoted: WHEN a devpreview row was demoted (epoch seconds), 0 for a live row
           and for any row demoted before this column existed.

           Demotion says the source image was missing the last time its volume was
           mounted; it is not deletion, deliberately, so a file restored from the trash
           finds its preview again (DevPreviewCache::sweep revives it). What was missing
           is an end to that patience: a demoted row kept its multi-MB payload until the
           LRU cap was breached, which on a cache well under its cap is forever. The
           timestamp is what lets sweep() reap a row that has stayed demoted past the
           grace period. A row demoted before the upgrade reads 0 -- "we do not know
           when" -- and sweep() stamps it with now rather than reaping it blind, exactly
           as it backfills srcsize/srcmtime. */
        /*  ONLY IF THIS FILE HAS THAT TENANT. The devpreview table is created by the
            version < 1 block, so a database that has been through every step from
            scratch always has it -- but a step must not DEPEND on that. This is a
            shared file with more than one tenant (Cache/cachedb.h), a failed migration
            returns false and gets the whole database moved aside and rebuilt, and
            "ALTER TABLE on a table that is not there" is the cheapest possible way to
            throw away a user's catalog over a column their preview cache wanted. Ask
            first; the migration is a no-op for a file without the table. */
        QSqlQuery t(db);
        bool hasDevPreview = false;
        if (t.exec("SELECT 1 FROM sqlite_master WHERE type = 'table'"
                   " AND name = 'devpreview'") && t.next()) {
            hasDevPreview = true;
        }
        if (hasDevPreview) {
            if (!q.exec("ALTER TABLE devpreview"
                        " ADD COLUMN demoted INTEGER NOT NULL DEFAULT 0")) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 14) {
        /*  SCHEMA 6 ADDED THE COLUMNS AND ONLY ONE OF THE TWO WRITERS FILLED THEM.
            DataModel::catalogRows copies the schema 6/7 block across;
            CatalogScanner::parseInto did not, and the scanner is what indexes a library
            in bulk. So schema 6's stamp clear worked exactly as intended, the scanner
            re-read every row it had cleared, and wrote the defaults straight back --
            41,000 rows claiming orientation 0 with a freshness stamp that says current.

            orientation 0 is not a legal Exif orientation. Thumb::checkOrientation
            switches on it, matches no case, and leaves the icon unrotated, so every
            catalogued portrait image showed its thumbnail on its side. parseInto now
            copies the block; this clears the stamps so the rows it already wrote are
            re-read rather than trusted.

            THE THUMBNAIL INDEX GOES WITH THEM. A row re-read from its file gets the
            right orientation, but ThumbCache::getImage validates against the FILE's
            size and mtime -- neither of which changed -- so it would keep serving the
            unrotated icon it cached under the old row and the re-index would be
            invisible. The thumbnail index is a pure cache and rebuilds on demand, so it
            is dropped rather than picked through: the rows that need dropping are the
            ones whose orientation was unknown, which is nearly all of them. Guarded on
            the table existing for the same reason as schema 13 -- this is a shared file
            and a failed migration costs the user their catalog. */
        const char *ddl[] = {
            "UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
        QSqlQuery t(db);
        bool hasThumb = false;
        if (t.exec("SELECT 1 FROM sqlite_master WHERE type = 'table'"
                   " AND name = 'thumb'") && t.next()) {
            hasThumb = true;
        }
        if (hasThumb) {
            if (!q.exec("DELETE FROM thumb")) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
    }

    if (version < 15) {
    /*
        THE FIFTH DATA REPAIR, and schema 12's again -- this time with the cause found.

        Catalog::keywordIdLocked inserted a keyword with ON CONFLICT DO NOTHING and read
        the new id from lastInsertId(). When the keyword already existed that is a
        successful exec() that inserted nothing, and sqlite3_last_insert_rowid() still
        held the connection's previous insert: the previous image's FTS row, whose rowid
        is that image's id. So every existing keyword's first use in a session linked the
        image to whatever keyword shared the previous image's id, and the memo kept the
        wrong id for the session. Schema 14 cleared every stamp, the scanner re-committed
        the whole library through that path, and on the author's 155k-image index 99% of
        the images with keywords carried links that disagreed with their own text (about
        457,000 missing, 47,000 belonging to other keywords). The Keywords dock and every
        keyword search through the index read those links.

        The writer is fixed, so this rebuild stays repaired. Same statements and the same
        seedVocab = false as 12, for the same reasons.
    */
        const char *ddl[] = {
            "CREATE TEMP TABLE kw_carry AS"
            " SELECT ik.image_id AS image_id, k.name AS name"
            " FROM image_keyword ik"
            " JOIN keyword k ON k.id = ik.keyword_id"
            " JOIN image i   ON i.id = ik.image_id"
            " WHERE i.keywordpaths = \'\' AND i.keywords_literal = \'\'",
            "DELETE FROM keyword_context",
            "DELETE FROM image_keyword",
            "DELETE FROM keyword",
        };
        for (const char *sql : ddl) {
            if (!q.exec(QString::fromLatin1(sql))) {
                gMigrateError = q.lastError().text();
                db.rollback();
                return false;
            }
        }
        if (!rebuildPathKeyedKeywords(db, /*seedVocab*/ false)) {
            gMigrateError = "the keyword table rebuild failed";
            db.rollback();
            return false;
        }
        if (!q.exec("DROP TABLE IF EXISTS kw_carry")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 16) {
    /*
        A DATA CONVERSION: image.captured becomes the camera's WALL CLOCK encoded as UTC
        (Catalog::wallClockSecs) instead of a true instant.

        It was the instant Qt made from the EXIF fields in the indexing Mac's timezone,
        and the category SQL read it back in UTC, so the Library filed an evening photo
        under the next day while the same folder browsed from disk filed it under the day
        the camera recorded. 'localtime' in the SQL would only have moved the problem:
        it converts with the timezone of the Mac at QUERY time, so travel or a second
        Mac would split the scopes again.

        strftime('%s', captured, 'unixepoch', 'localtime') is the local wall clock read
        as UTC -- exactly wallClockSecs of the instant -- using this machine's zone and
        the DST rules for each row's own date, the same conversion Qt made when the row
        was indexed. Correct wherever the catalog was built in the zone it is opened in.
    */
        if (!q.exec("UPDATE image SET captured ="
                    " CAST(strftime('%s', captured, 'unixepoch', 'localtime') AS INTEGER)"
                    " WHERE captured IS NOT NULL")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 17) {
    /*
        VERSIONS (virtual copies): one row per version an image's sidecar lists
        (winnow:Versions, Metadata/versions.h). ADDITIVE: a new table, nothing existing
        changes.

        WHY THE INDEX HOLDS THEM. A row served from the index -- a catalog scope, and a
        folder load's fresh rows (Catalog::fetchFresh) -- never parses its sidecar, so
        without this its versions would silently not appear. The index holds exactly what
        a row needs (DataModel::fillVersionRow): id, name, rating, label, pick, developed
        and the recipe's devPreview key -- never the recipe or the preview bytes, which
        stay in the sidecar.

        Keyed by the image's id and CASCADED, like image_keyword: deleting or reaping an
        image takes its versions with it. Rewritten whole with the image row in
        Catalog::commit, which already re-commits an image whose sidecar changed.

        No backfill. A row indexed before this with versions already in its sidecar would
        show none until the sidecar next changes -- which, since versions only exist from
        this schema onward, is a row written by a development build.
    */
        if (!q.exec("CREATE TABLE IF NOT EXISTS image_version ("
                    "  image_id      INTEGER NOT NULL REFERENCES image(id) ON DELETE CASCADE,"
                    "  vid           INTEGER NOT NULL,"
                    "  name          TEXT NOT NULL DEFAULT '',"
                    "  rating        INTEGER NOT NULL DEFAULT 0,"
                    "  label         TEXT NOT NULL DEFAULT '',"
                    "  pick          TEXT NOT NULL DEFAULT '',"
                    "  developed     INTEGER NOT NULL DEFAULT 0,"
                    "  devpreviewkey TEXT NOT NULL DEFAULT '',"
                    "  PRIMARY KEY (image_id, vid)) WITHOUT ROWID")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 18) {
    /*
        DEVELOP HISTORY (Develop/History/historystore.h): one row per image holding its
        History dock steps as compressed JSON, so undo survives a restart. ADDITIVE: a
        new table, nothing existing changes. Not referenced by the catalog -- an image
        need not be indexed to have history -- so keyed on the normalised path like the
        devpreview table. Losing it costs undo steps, never edits: the recipe itself
        stays in the sidecar.
    */
        if (!q.exec("CREATE TABLE IF NOT EXISTS develop_history ("
                    "  pathkey TEXT PRIMARY KEY,"
                    "  path    TEXT NOT NULL,"
                    "  pos     INTEGER NOT NULL,"
                    "  recipe  TEXT NOT NULL,"
                    "  entries BLOB NOT NULL,"
                    "  saved   INTEGER NOT NULL)")
            || !q.exec("CREATE INDEX IF NOT EXISTS develop_history_saved"
                       " ON develop_history(saved)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 19) {
    /*
        A DATA REPAIR: JPEG and PNG GPS coordinates read from the wrong bytes.

        Jpeg::parse (and Jpeg2, Png) handed GPS::decode a fixed base of 12 -- where the
        TIFF header sits only when Exif is the FIRST segment after SOI -- instead of the
        startOffset every other Exif value in those parsers uses. A JPEG with a JFIF APP0
        before its Exif (an exported or converted iPhone image, say) decoded its latitude
        and longitude rationals from the wrong place: 48 28' N 123 22' W indexed as
        0 5' N 47 0' W.

        The file has not changed, so its size/mtime stamp says the row is fresh and no
        scan would ever re-read it. Zeroing srcmtime makes Catalog::staleOf call the row
        stale, so the next scan or folder load re-reads it with the fixed parser. Only
        rows that HAVE a coordinate: a row without one was not affected.
    */
        if (!q.exec("UPDATE image SET srcmtime = 0 WHERE gpscoord <> ''"
                    " AND lower(ext) IN ('jpg', 'jpeg', 'jpe', 'png')")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 20) {
    /*
        THE CHANGE SEQUENCE, for the library snapshot (DataModel::saveLibrarySnapshot).
        ADDITIVE: a column and a key/value table.

        image.change_seq is stamped by Catalog::commit and commitUnreadable -- the only
        writers of a row's VALUES -- with a counter kept in catalog_meta and advanced once
        per transaction that writes anything. A snapshot records the counter its rows were
        read at; at the next start, "WHERE change_seq > that" is exactly the rows whose
        values the snapshot no longer matches. Existing rows start at 0, older than any
        snapshot can be. catalog_meta also holds catalog_id, a random identity written on
        first use and replaced by Catalog::clear, so a snapshot cannot be applied to a
        different or emptied index whose counter happens to be larger.
    */
        /*  RE-RUNNABLE, like every block from 16 on: the migration tests rewind
            user_version on a current file and migrate again, and SQLite has no
            ADD COLUMN IF NOT EXISTS. */
        bool hasSeq = false;
        if (q.exec("PRAGMA table_info(image)"))
            while (q.next()) if (q.value(1).toString() == "change_seq") hasSeq = true;
        if ((!hasSeq && !q.exec("ALTER TABLE image ADD COLUMN change_seq INTEGER"
                                " NOT NULL DEFAULT 0"))
            || !q.exec("CREATE INDEX IF NOT EXISTS image_change_seq ON image(change_seq)")
            || !q.exec("CREATE TABLE IF NOT EXISTS catalog_meta ("
                       "  key   TEXT PRIMARY KEY,"
                       "  value TEXT NOT NULL)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 21) {
    /*
        A DATA REPAIR: picks are session-only, so image.pick is cleared.

        DataModel::catalogRowFor copied the row's pick into every commit, and a catalog
        fill put it back on the row -- but an unpick writes no sidecar, so the stamp
        check in Catalog::commit skipped the row and the index went on saying Picked.
        The stale pick came back every launch with the "picks not ingested" warning at
        quit. Neither side reads or writes the column now; this clears what is left.
        Re-runnable.
    */
        if (!q.exec("UPDATE image SET pick = 0 WHERE pick <> 0")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 22) {
    /*
        IMAGE EMBEDDINGS, for Audit Keywords (Utilities/keywordaudit.h). ADDITIVE: one
        new table.

        One SigLIP image vector per image, keyed on pathkey like thumb and devpreview,
        stored as little-endian float16 (768 x 2 = 1.5 KB an image, ~240 MB at 160k).
        model names the network that produced the vector, so a different model is a
        miss rather than a silent mix of incomparable vectors; srcsize/srcmtime are the
        same freshness stamp the thumb table carries. Derived and rebuildable like
        everything else in this file -- the user's verdicts on audit findings are user
        data and live in userdata.db. Re-runnable.
    */
        if (!q.exec("CREATE TABLE IF NOT EXISTS image_embedding ("
                    "  pathkey  TEXT    PRIMARY KEY,"
                    "  model    TEXT    NOT NULL,"
                    "  srcsize  INTEGER NOT NULL DEFAULT 0,"
                    "  srcmtime INTEGER NOT NULL DEFAULT 0,"
                    "  vec      BLOB    NOT NULL)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 23) {
    /*
        A DATA REPAIR, like schema 8: user_version is the one-shot marker. Drops the
        thumb rows of every image ever edited in Develop.

        Reader::readIcon could store an image's DEVELOPED thumbnail (from its sidecar)
        in this path-keyed table of CAMERA thumbnails whenever the developEdited flag it
        consulted was wrong for the row. Once the recipe was reset the poisoned row was
        served as the camera thumb indefinitely: size and mtime stamp the FILE, which a
        recipe change never touches. readIcon now gates on where the pixels came from
        (Thumb::lastWasDevThumb), so no new row can be poisoned; this clears the old.

        develop_history (schema 18) has a row for every image the Develop dock has
        recorded history for, so it covers exactly the population that could have had
        a developed thumbnail. A camera thumb dropped by mistake is simply re-read from
        the file on its next load. Re-runnable.
    */
        if (!q.exec("DELETE FROM thumb WHERE pathkey IN"
                    " (SELECT pathkey FROM develop_history)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 24) {
    /*
        A DATA REPAIR: JPEG dimensions came from the Exif tags, not the pixels.

        Jpeg::parse took width and height from PixelXDimension/PixelYDimension and read
        the frame header only when they were missing. Older lossless-rotate tools turned
        a JPEG's pixels to portrait without updating those tags (or the IFD1 thumbnail),
        so the index holds 3008x2000 for an image that is 2000x3008 -- and with it the
        stale thumbnail could not be recognised (Image/stalethumb.h compares the
        thumbnail's shape with these dimensions). The parser now reads the SOF first.

        Which rows are wrong cannot be told from the index: the stored size is the
        wrong one. So every JPEG row's freshness stamp is cleared and the next scan or
        folder load re-reads it with the fixed parser -- a header walk per file, no
        decode. Thumb rows are kept: once the dimensions are right, Reader::readIcon
        recognises a stale cached thumb by its shape and replaces it. Re-runnable.
    */
        if (!q.exec("UPDATE image SET srcmtime = 0"
                    " WHERE lower(ext) IN ('jpg', 'jpeg', 'jpe')")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 25) {
    /*
        stale_thumb: JPEGs whose EMBEDDED thumbnail no longer matches the image
        (Image/stalethumb.h), remembered until repaired. ADDITIVE.

        Detection happens only when the embedded thumb is decoded, and the icon then
        made from the image is what ThumbCache stores -- so from the next session on
        every such file is a cache hit and is never looked at again. Without this
        table a "Not Now" was forgotten at quit. The stamp (srcsize, srcmtime) is the
        file's when it was found: a file that has changed since is dropped, because
        the change makes its thumb a cache miss and it is judged afresh. Re-runnable.
    */
        if (!q.exec("CREATE TABLE IF NOT EXISTS stale_thumb ("
                    "  pathkey  TEXT    PRIMARY KEY,"
                    "  path     TEXT    NOT NULL,"
                    "  srcsize  INTEGER NOT NULL,"
                    "  srcmtime INTEGER NOT NULL)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 26) {
    /*
        A DATA REPAIR: single SHORT values read with their padding (IFD::readIFD).

        A little-endian TIFF/EXIF SHORT was read as all four bytes of its value field,
        so a writer that leaves junk in the two padding bytes (ACD Systems) produced
        Orientation 1229520897 and ISO 1230897202 -- the real values, 1 and 50, in the
        low 16 bits. The reader now takes the first two bytes in either byte order.

        The damaged rows are the ones showing it: an orientation outside 0..8, or a
        JPEG/TIFF ISO over 65535 (a SHORT cannot hold more; a raw's makernote ISO
        can, so raws are left alone). Their freshness stamp is cleared so the next
        scan or load re-reads them, and their thumb rows are dropped with it, as
        schema 14 did: an icon cached under a junk orientation was never turned, and
        its stamp -- the file, which has not changed -- would keep it. Re-runnable.
    */
        const char *damaged =
            "(orientation NOT BETWEEN 0 AND 8"
            " OR (iso > 65535 AND lower(ext) IN ('jpg', 'jpeg', 'jpe', 'tif', 'tiff')))";
        if (!q.exec(QString("DELETE FROM thumb WHERE pathkey IN"
                            " (SELECT pathkey FROM image WHERE %1)").arg(damaged))
            || !q.exec(QString("UPDATE image SET srcmtime = 0 WHERE %1").arg(damaged))) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 27) {
    /*
        THE COLOR SPACE, as an ID into the lookup table in Metadata/colorspaces.h
        (0 = nothing known, 1 = sRGB, 2 = Adobe RGB, ...; the ids are published).

        Stored because it is a fact about the image a person filters on ("everything not
        sRGB"), and a Library row hydrated from this index never reads the file: the
        datamodel's old ICCSpace column was decode scratch, left unset for exactly
        those rows, so it was blank across a whole library.

        Every existing row is now incomplete while claiming to be current, so the stamps
        are cleared as schemas 6 and 7 did: the next scan or folder visit re-reads each
        image once and fills the column.
    */
        /*  RE-RUNNABLE, like every block from 16 on (the migration tests rewind
            user_version on a current file; SQLite has no ADD COLUMN IF NOT EXISTS). */
        bool has = false;
        if (q.exec("PRAGMA table_info(image)"))
            while (q.next()) if (q.value(1).toString() == "colorspace") has = true;
        if ((!has && !q.exec("ALTER TABLE image ADD COLUMN colorspace INTEGER"
                             " NOT NULL DEFAULT 0"))
            || !q.exec("UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 28) {
    /*
        A DATA REPAIR: "Uncalibrated" resolved (Metadata/colorspaces.h). EXIF's 0xFFFF only
        says "not sRGB"; a camera writes it in Adobe RGB mode and states the space
        elsewhere, now read: InteropIndex R03, the Canon MakerNote (0x00B4), and a raw
        that says nothing more is Adobe RGB; a DNG's PreviewColorSpace decides before
        EXIF. Only rows that can change are re-read -- blank (0), Uncalibrated (9) and
        every DNG; a measured library had about 31,600 of 156,382. Their stamps are
        cleared so the next scan or folder visit re-reads them. Re-runnable.
    */
        if (!q.exec("UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1"
                    " WHERE colorspace IN (0, 9) OR lower(ext) = 'dng'")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 29) {
    /*
        A CACHE REPAIR: thumbnails are now converted to sRGB from the file's embedded
        profile (Thumb::sourceColorSpace), the same conversion the loupe makes. Every
        thumbnail cached before this holds a wide-gamut file's pixels unconverted -- an
        Adobe RGB export showed about a quarter less saturated in the grid. Those rows
        are dropped so the next view rebuilds them; a thumbnail is a cache, so nothing
        is lost.

        Only what the catalog knows to be NEITHER sRGB NOR profile-less: 0 (unknown) and
        9 (Uncalibrated, no profile) convert the same as before. Thumbnails of images
        outside the catalog are not reached; they correct when the file changes or the
        thumbnail cache is cleared. Re-runnable.
    */
        if (!q.exec("DELETE FROM thumb WHERE pathkey IN"
                    " (SELECT pathkey FROM image WHERE colorspace NOT IN (0, 1, 9))")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 30) {
    /*
        THE DEVELOP CROP, so a developed row served from the index has a cropped size.
        The catalog held whether an image was developed but not what its recipe does to
        the size, so in the Library every image edited in an earlier session showed a
        blank "Cropped dim" and no "Cropped:" in the status bar (an image edited this
        session was right: MW::devPreviewUpdated fills it from the recipe).

        Stored as factors (ImageMetadata::cropFx), not pixels, like the row. -1 = NOT
        KNOWN, the default every existing row takes, which keeps the cropped columns blank
        rather than claiming the file's size. ADDITIVE, plus a repair: the stamps of
        developed images, and of images with versions, are cleared so the next scan or
        folder visit re-reads their sidecars and fills the factors. Re-runnable.
    */
        /*  RE-RUNNABLE, like every block from 16 on (the migration tests rewind
            user_version on a current file; SQLite has no ADD COLUMN IF NOT EXISTS). */
        auto hasColumn = [&q](const QString &table, const QString &column) {
            bool has = false;
            if (q.exec("PRAGMA table_info(" + table + ")"))
                while (q.next()) if (q.value(1).toString() == column) has = true;
            return has;
        };
        for (const char *table : {"image", "image_version"}) {
            for (const char *column : {"cropfx", "cropfy"}) {
                if (hasColumn(table, column)) continue;
                if (!q.exec(QString("ALTER TABLE %1 ADD COLUMN %2 REAL NOT NULL DEFAULT -1")
                                .arg(table, column))) {
                    gMigrateError = q.lastError().text();
                    db.rollback();
                    return false;
                }
            }
        }
        if (!q.exec("UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1"
                    " WHERE developed = 1 OR id IN (SELECT image_id FROM image_version)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 31) {
    /*
        A FILE'S OWN BYTES STORED AS ITS METADATA. Before 3fdfeb30 (2026-11-09) a DNG's
        IFD0 was read little-endian whatever its byte order, so a big-endian iPhone ProRAW
        DNG came back with scrambled tags: no make, a width and height of +-1e9, and in
        some files a tag read as ImageDescription with a count in the millions. The title
        read then used ARTIST's offset, 0 when the file has none (Tiff::parse had the same
        bug until this schema), so the "title" was megabytes of the file from byte 0. The
        Filters Titles sort on it never finished (Metadata/metatext.h). The TIFFs the
        Tiff::parse bug hit carry a short one starting with their own II* / MM\0* header.

        The damaged rows are the ones showing it: a DNG with an impossible size, a title
        holding U+FFFD or longer than any real one, or a title that is a TIFF header. Their
        junk title is blanked here (in image_fts too, which keeps its own copy), and their
        stamp and thumb row are cleared so the next scan or visit re-reads them with the
        fixed readers -- the pre-fix DNG thumbnail could be a semantic-mask matte.
        Re-runnable.
    */
        const char *damaged =
            "((lower(ext) = 'dng' AND (width < 0 OR height < 0"
            "   OR width > 200000 OR height > 200000))"
            " OR instr(title, char(65533)) > 0"
            " OR length(CAST(title AS BLOB)) > 4096"
            " OR title GLOB 'II[*]*'"
            " OR hex(substr(CAST(title AS BLOB), 1, 4)) = '4D4D002A')";
        const char *junkTitle =
            "(instr(title, char(65533)) > 0"
            " OR length(CAST(title AS BLOB)) > 4096"
            " OR title GLOB 'II[*]*'"
            " OR hex(substr(CAST(title AS BLOB), 1, 4)) = '4D4D002A')";
        // in this order: the title is blanked LAST because damaged reads it
        if (!q.exec(QString("DELETE FROM thumb WHERE pathkey IN"
                            " (SELECT pathkey FROM image WHERE %1)").arg(damaged))
            || !q.exec(QString("UPDATE image SET srcsize = -1, srcmtime = -1,"
                               " sidecarmtime = -1 WHERE %1").arg(damaged))
            || !q.exec(QString("UPDATE image_fts SET title = '' WHERE rowid IN"
                               " (SELECT id FROM image WHERE %1)").arg(junkTitle))
            || !q.exec(QString("UPDATE image SET title = '' WHERE %1").arg(junkTitle))) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 32) {
    /*
        LIBRARY DUPLICATES (Cache/duplicates.h). Two images are duplicates when they share
        a capture time, a file type and their pixels (a video: its duration). The capture
        time and type are already columns; what is added is the confirming fingerprint,
        filled LAZILY by DuplicateChecker for the rows that share a candidate key, and
        cleared by Catalog::commit whenever the file's content stamps change.

          pixelhash    SHA-1 of the decoded pixels (an image), NULL = not computed.
          duration_ms  a video's mvhd duration, NULL = not read, -1 = no duration.

        image_dupkey is the candidate key, so "which rows share this one's key" is an
        index probe rather than a scan of the whole table. image_fingerprinted is PARTIAL:
        it holds only the rows with a fingerprint -- the few that ever shared a key -- so
        deriving the status (Catalog::duplicateFingerprinted) reads those and not 250k.
        ADDITIVE; existing rows need no re-read, because nothing in them is wrong.
        Re-runnable.
    */
        auto hasColumn = [&q](const QString &table, const QString &column) {
            bool has = false;
            if (q.exec("PRAGMA table_info(" + table + ")"))
                while (q.next()) if (q.value(1).toString() == column) has = true;
            return has;
        };
        if ((!hasColumn("image", "pixelhash")
             && !q.exec("ALTER TABLE image ADD COLUMN pixelhash BLOB"))
            || (!hasColumn("image", "duration_ms")
                && !q.exec("ALTER TABLE image ADD COLUMN duration_ms INTEGER"))
            || !q.exec("CREATE INDEX IF NOT EXISTS image_dupkey"
                       " ON image(captured, ext, width, height)")
            || !q.exec("CREATE INDEX IF NOT EXISTS image_fingerprinted ON image(captured)"
                       " WHERE pixelhash IS NOT NULL OR duration_ms IS NOT NULL")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 33) {
    /*
        VERSION DISPLAY NUMBERS (Metadata/versions.h, ImageVersion::number): what a
        version shows as "v<number>", no longer its id. 0 = not stored yet: the row is
        numbered on read as its sidecar is (Versions::numberUnnumbered), and
        MW::storeVersionNumbers writes the number back. ADDITIVE. Re-runnable.
    */
        bool has = false;
        if (q.exec("PRAGMA table_info(image_version)"))
            while (q.next()) if (q.value(1).toString() == "number") has = true;
        if (!has && !q.exec("ALTER TABLE image_version"
                            " ADD COLUMN number INTEGER NOT NULL DEFAULT 0")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 34) {
    /*
        A CACHE REPAIR: a TIFF's embedded thumbnail (Lightroom's SubIFD, Photoshop's IRB
        JPEG) is sRGB, but since version 29 it was converted from the file's profile as if
        it were the main image (Thumb::sourceColorSpace, embeddedThumbSrgb). A ProPhoto
        TIFF's icon showed oversaturated, blue water turning cyan. Every TIFF thumbnail
        is dropped so the next view rebuilds it; matched on the thumb row's own path, so
        TIFFs outside the catalog are repaired too. LIKE is case-insensitive for ASCII.
        Re-runnable.
    */
        if (!q.exec("DELETE FROM thumb WHERE path LIKE '%.tif' OR path LIKE '%.tiff'")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 35) {
    /*
        THE TURN A THUMBNAIL WAS MADE WITH (ThumbCache::iconTurn): 0, 90, 180 or 270, the
        rotation Thumb::checkOrientation gave the icon before it was stored. A thumbnail's
        freshness is keyed on the source file's size and mtime, and a rotation written to
        the sidecar changes neither, so a thumbnail cached before Rotate Left/Right kept
        being served on its side (20040801_0017.NEF, 2026-12-02). With the turn recorded,
        a read for another turn rotates the stored icon instead.

        -1 = NOT RECORDED, the default every existing row takes. It is trusted for a row
        that wants no turn and is a miss for one that does, so rotated and portrait images
        rebuild their thumbnails once, lazily, as they are next shown. ADDITIVE.
        Re-runnable.
    */
        bool has = false;
        if (q.exec("PRAGMA table_info(thumb)"))
            while (q.next()) if (q.value(1).toString() == "turn") has = true;
        if (!has && !q.exec("ALTER TABLE thumb ADD COLUMN turn INTEGER NOT NULL DEFAULT -1")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 36) {
    /*
        NIKON CAPTURE'S ROTATION (Metadata/previewturn.h). Nikon Capture turns a NEF by
        re-rendering its embedded previews and records the turn in MakerNote 0x0e01,
        leaving EXIF Orientation at 1. Winnow now reads that turn into the orientation and
        keeps it as image.previewturn, the turn the previews already have, so a preview is
        not turned twice. 0 = none, the default every existing row takes. ADDITIVE.

        A REPAIR, kept narrow: the NEFs that show it. Their cached thumbnail's shape
        (portrait or landscape) disagrees with the sensor's shape turned by the stored
        orientation -- 1,149 of 41,504 NEFs in a 2026-12-02 catalog, nearly all 2002-2006
        Nikon Capture edits. Their thumb rows are dropped and their stamps cleared so the
        next scan or visit re-reads them. A NEF with NO cached thumbnail cannot be judged
        (4,746 in that catalog), so its stamp is cleared too: a row served from the index
        would otherwise keep its old orientation until the file changed. Re-runnable.
    */
        bool has = false;
        if (q.exec("PRAGMA table_info(image)"))
            while (q.next()) if (q.value(1).toString() == "previewturn") has = true;
        if (!has && !q.exec("ALTER TABLE image"
                            " ADD COLUMN previewturn INTEGER NOT NULL DEFAULT 0")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
        const char *misshapen =
            "SELECT i.pathkey FROM image i JOIN thumb t ON t.pathkey = i.pathkey"
            " WHERE lower(i.ext) IN ('nef', 'nrw') AND t.w <> t.h AND i.width > 0"
            "   AND i.height > 0 AND i.width <> i.height"
            "   AND ((t.w < t.h) <> (CASE WHEN i.orientation IN (5, 6, 7, 8)"
            "        THEN i.height < i.width ELSE i.width < i.height END))";
        const char *unthumbed =
            "SELECT i.pathkey FROM image i WHERE lower(i.ext) IN ('nef', 'nrw')"
            " AND NOT EXISTS (SELECT 1 FROM thumb t WHERE t.pathkey = i.pathkey)";
        if (!q.exec(QString("CREATE TEMP TABLE previewturn_repair AS %1 UNION %2")
                        .arg(misshapen, unthumbed))
            || !q.exec("UPDATE image SET srcsize = -1, srcmtime = -1, sidecarmtime = -1"
                       " WHERE pathkey IN (SELECT pathkey FROM previewturn_repair)")
            || !q.exec("DELETE FROM thumb"
                       " WHERE pathkey IN (SELECT pathkey FROM previewturn_repair)")
            || !q.exec("DROP TABLE previewturn_repair")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 37) {
    /*
        A CACHE REPAIR for schema 36's first run. Reader::readIcon stored a thumbnail
        under the turn the MODEL asked for, not the turn the icon was built with. Right
        after the 36 repair those differed: the model held the catalog's old previewturn
        0 while the file read said 270. The upright icon was stored as turn 270, and the
        next read turned it onto its side and stored it as 0 (20040801_0017.NEF,
        2026-12-02). Fixed in readIcon. The damaged rows are again the NEFs whose
        thumbnail's shape disagrees with the sensor turned by the stored orientation,
        which by now is the re-read one; they are dropped and rebuild on the next view.
        Re-runnable.
    */
        if (!q.exec("DELETE FROM thumb WHERE pathkey IN ("
                    " SELECT i.pathkey FROM image i JOIN thumb t ON t.pathkey = i.pathkey"
                    " WHERE lower(i.ext) IN ('nef', 'nrw') AND t.w <> t.h AND i.width > 0"
                    "   AND i.height > 0 AND i.width <> i.height"
                    "   AND ((t.w < t.h) <> (CASE WHEN i.orientation IN (5, 6, 7, 8)"
                    "        THEN i.height < i.width ELSE i.width < i.height END)))")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 38) {
    /*
        CAMERA TEXT TRIMMED. Cameras pad make, model and lens: a NIKON D100 writes
        "NIKON D100 ", Olympus bodies "E-M1           ", Sony's make "SONY          ".
        The Filters panel counts the trimmed value but matched the stored one, so
        checking "NIKON D100" (Avail 2518) showed no images. DataModel and
        Catalog::commit trim from now on; this trims the rows already stored. No column
        added, no row dropped, and nothing is re-read. image_fts has no triggers on
        image and tokenizes, so it needs no update. Re-runnable.
    */
        if (!q.exec("UPDATE image SET make = trim(make), model = trim(model),"
                    " lens = trim(lens)"
                    " WHERE make <> trim(make) OR model <> trim(model)"
                    "    OR lens <> trim(lens)")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 39) {
    /*
        THE CAPTURE DATE AS THE IMAGE RECORDS IT, beside captured, which is now the date
        Winnow shows -- an edit made in the Metadata panel (Created*) or in Lightroom, kept
        as XMP exif:DateTimeOriginal (Metadata/createddate.h). The two differing is what
        marks the date edited, and a row served from the index needs both. NULL = not
        known, the default every existing row takes: it reads as unedited, which it was
        for any row indexed before the date could be edited here. ADDITIVE, nothing is
        re-read. Re-runnable.
    */
        bool has = false;
        if (q.exec("PRAGMA table_info(image)"))
            while (q.next()) if (q.value(1).toString() == "orig_captured") has = true;
        if (!has && !q.exec("ALTER TABLE image ADD COLUMN orig_captured INTEGER")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 40) {
    /*
        STACKS (Metadata/stacks.h): the image's winnow:Stack, so a Library row served
        from the index sorts and draws with its stack without re-reading the sidecar.
        stack is the shared id, NULL = in no stack, which every existing row takes --
        correctly, as no stack could be made before this. stack_pos is the position,
        0 = the stack's top. ADDITIVE, nothing is re-read. Re-runnable.
    */
        bool hasStack = false, hasPos = false;
        if (q.exec("PRAGMA table_info(image)"))
            while (q.next()) {
                const QString c = q.value(1).toString();
                if (c == "stack") hasStack = true;
                if (c == "stack_pos") hasPos = true;
            }
        if ((!hasStack && !q.exec("ALTER TABLE image ADD COLUMN stack TEXT"))
            || (!hasPos && !q.exec("ALTER TABLE image ADD COLUMN stack_pos INTEGER"
                                   " NOT NULL DEFAULT 0"))) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (version < 41) {
    /*
        THE GRID ICON OF AN UNEDITED RAW'S DEFAULT RENDER, beside the preview it depicts
        (DevPreviewCache::defaultRenderThumb), so the thumbnail and the loupe show the
        same picture. NULL = not made yet, which every existing row takes: the first
        read of the icon makes it from the stored preview, nothing is rendered again.
        LAST column on purpose, so queries on the others do not read past it. ADDITIVE.
        Only if this file has the table (see version < 13). Re-runnable.
    */
        bool hasTable = false, has = false;
        if (q.exec("PRAGMA table_info(devpreview)"))
            while (q.next()) {
                hasTable = true;
                if (q.value(1).toString() == "thumb") has = true;
            }
        if (hasTable && !has && !q.exec("ALTER TABLE devpreview ADD COLUMN thumb BLOB")) {
            gMigrateError = q.lastError().text();
            db.rollback();
            return false;
        }
    }

    if (!q.exec(QString("PRAGMA user_version = %1").arg(kSchemaVersion))) {
        gMigrateError = q.lastError().text();
        db.rollback();
        return false;
    }
    return db.commit();
}
