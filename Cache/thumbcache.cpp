#include "Cache/thumbcache.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QTimer>
#include <QDateTime>
#include <QFileInfo>
#include <QSqlQuery>
#include <QVariant>

#include "Cache/cachedb.h"
#include "Main/global.h"
#include <QSqlError>
#include "Cache/mountsnapshot.h"
#include "Cache/pathkey.h"
#include "Image/stalethumb.h"
#include "Metadata/previewturn.h"
#include <QTransform>

namespace {
/*  Sweep page size. The sweep stats one file per row, so it works in pages and
    releases the lock between them -- at 250,000 rows on a network volume,
    holding it throughout would block every get() for the duration, which is a
    frozen scroll. DevPreviewCache's sweep is paged for the same reason. */
constexpr int kPageRows = 2000;

/*  How stale the LRU `used` stamp may get before a read refreshes it. See get():
    refreshing it on EVERY read makes a cache hit cost a WAL commit, and used only
    orders eviction -- a day's granularity is all that ordering needs. */
constexpr qint64 kUsedStampMaxAgeSecs = 24 * 60 * 60;

qint64 nowSecs() { return QDateTime::currentSecsSinceEpoch(); }
}


ThumbCache &ThumbCache::instance()
{
    static ThumbCache c;
    return c;
}

int ThumbCache::iconTurn(bool rotates, int orientation, int rotationDegrees,
                         int previewTurn)
{
    /* the turn Thumb::checkOrientation gives, mirrored by StaleThumb exactly, less any
       turn the embedded preview already has (Metadata/previewturn.h) */
    if (!rotates) return 0;
    return StaleThumb::iconTurnDegrees(PreviewTurn::forPreview(orientation, previewTurn),
                                       rotationDegrees);
}

namespace {
/*  The degrees that take a row stored at `stored` to `want`, or -1 when the stored row
    cannot serve: unrecorded (-1) and the row wants a turn. 0 = serve as stored. */
int turnNeeded(int stored, int want)
{
    if (want < 0 || stored == want) return 0;
    if (stored < 0) return want == 0 ? 0 : -1;
    return ((want - stored) % 360 + 360) % 360;
}
}

void ThumbCache::setMaxBytes(qint64 bytes)
{
    QMutexLocker lk(&mMutex);
    mMaxBytes = bytes > 0 ? bytes : 0;
}

qint64 ThumbCache::maxBytes() const
{
    QMutexLocker lk(&mMutex);
    return mMaxBytes;
}

QSqlDatabase ThumbCache::dbLocked() const
{
    return CacheDb::instance().db();
}

void ThumbCache::put(const QString &fPath, const QByteArray &jpg, int w, int h,
                     qint64 srcSize, qint64 srcMtime, int turn)
{
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;              // no index: degrade to "no cache"
    putLocked(db, fPath, jpg, w, h, srcSize, srcMtime, turn);
    evictLocked(db);
}

void ThumbCache::putLocked(QSqlDatabase &db, const QString &fPath, const QByteArray &jpg,
                           int w, int h, qint64 srcSize, qint64 srcMtime, int turn)
{
    if (fPath.isEmpty() || jpg.isEmpty()) return;
    const QString key = cachePathKey(fPath);
    if (key.isEmpty()) return;

    const QFileInfo fi(fPath);
    QSqlQuery q(db);
    /*  One statement rather than a delete plus an insert: a row replaced while a
        reader is mid-SELECT would otherwise be briefly absent, and a scroll
        would show a gap where a thumbnail had always been. */
    q.prepare("INSERT INTO thumb (pathkey, path, folder, jpg, w, h, bytes, used,"
              " live, vol, srcsize, srcmtime, turn)"
              " VALUES (?,?,?,?,?,?,?,?,1,?,?,?,?)"
              " ON CONFLICT(pathkey) DO UPDATE SET"
              " path=excluded.path, folder=excluded.folder, jpg=excluded.jpg,"
              " w=excluded.w, h=excluded.h, bytes=excluded.bytes,"
              " used=excluded.used, live=1, vol=excluded.vol,"
              " srcsize=excluded.srcsize, srcmtime=excluded.srcmtime,"
              " turn=excluded.turn");
    q.addBindValue(key);
    q.addBindValue(fPath);
    q.addBindValue(fi.absolutePath());
    q.addBindValue(jpg);
    q.addBindValue(w);
    q.addBindValue(h);
    q.addBindValue(qint64(jpg.size()));
    q.addBindValue(nowSecs());
    q.addBindValue(MountSnapshot::take().rootOf(fPath));
    q.addBindValue(srcSize);
    q.addBindValue(srcMtime);
    q.addBindValue(turn);
    /* HOT PATH: the failure branch alone costs anything (issueDedup, once per reason).
       A thumbnail not stored is decoded again on the next visit. */
    if (!q.exec())
        G::issueDedup("Warning", "Thumbnail not cached: " + q.lastError().text(),
                      "ThumbCache::putLocked");
}


/*  THE WRITER. One thread, batched transactions -- see putImage in the header
    for the measurement that made this necessary rather than optional, and for
    why the handoff is a queued signal rather than a queue of our own.
*/
namespace {
constexpr int kInFlightMax = 256;
constexpr int kBatch = 64;

/*  STAMPS COALESCE ON TIME, NOT ON ARRIVAL. A zero-timer batches a burst only while the
    writer thread is busy; a steady trickle of hits found it idle every time, so each
    stamp flushed on its own and the "batch" was one row -- one WAL commit per cache hit,
    which is precisely what batching them was for. An LRU stamp is housekeeping that
    orders eviction at a day's granularity: nothing waits on it, and losing a batch at
    exit costs an eviction ordering nobody can perceive. So it waits. */
constexpr int kStampBatch = 1024;
constexpr int kStampDelayMs = 2000;
}

void ThumbWriter::take(const QString &fPath, const QImage &im, bool replace, int turn)
{
    /*  Worker thread. mPending exists only here, so there is nothing to lock. */
    mPending.append({fPath, im, turn});
    if (replace) mPendingReplace.insert(fPath);
    if (mPending.size() >= kBatch) { flushPending(); return; }
    if (!mScheduled) {
        mScheduled = true;
        /*  A zero-timer, so a burst of arrivals collects into one transaction
            and a trickle still lands as soon as the thread is idle. */
        QTimer::singleShot(0, this, &ThumbWriter::flushPending);
    }
}

void ThumbWriter::takeStamp(const QString &key)
{
    /*  Worker thread, like take(). Duplicates within a batch are harmless -- the same
        UPDATE twice in one transaction is one write -- so they are not filtered here.
        Scheduled on its OWN timer, and a slow one: see kStampDelayMs. */
    mPendingStamps.append(key);
    if (mPendingStamps.size() >= kStampBatch) { flushStamps(); return; }
    if (!mStampScheduled) {
        mStampScheduled = true;
        QTimer::singleShot(kStampDelayMs, this, &ThumbWriter::flushStamps);
    }
}

void ThumbWriter::flushStamps()
{
    mStampScheduled = false;
    if (mPendingStamps.isEmpty()) return;
    const QStringList stamps = mPendingStamps;
    mPendingStamps.clear();
    mOwner->writeStampBatch(stamps);
}

void ThumbWriter::flushPending()
{
    mScheduled = false;
    flushStamps();
    if (mPending.isEmpty()) return;
    const QList<ThumbJob> batch = mPending;
    const QSet<QString> replace = mPendingReplace;
    mPending.clear();
    mPendingReplace.clear();
    mOwner->writeBatch(batch, replace);
    mOwner->mInFlight.fetchAndAddRelaxed(-batch.size());
}

void ThumbCache::writeBatch(const QList<ThumbJob> &batch, const QSet<QString> &replace)
{
/*
    ONE TRANSACTION FOR THE WHOLE BATCH. Committing per row is what made the
    inline version cost 14 ms an icon: in WAL every statement outside an explicit
    transaction is its own commit, and several reader threads were queueing for
    one writer. Sixty-four rows in one commit is the same work in one commit.

    AND THE ENCODE HAPPENS OUTSIDE THE LOCK. Sixty-four JPEG encodes at a few
    milliseconds each is a tenth of a second of pure CPU that has nothing to do with the
    database, and it was being done with mMutex held -- so it was charged to every other
    thread as well. The stat and the skip-if-present SELECT come out with it: reads need
    no lock here (per-thread connection, WAL), and doing the check first is what keeps a
    revisit from re-encoding a folder it already stored.
*/
    QElapsedTimer prepTimer;
    if (G::isPerfProbe) prepTimer.start();

    struct Ready { QString path; QByteArray jpg; int w; int h; qint64 size; qint64 mtime;
                   int turn; };
    QList<Ready> ready;
    ready.reserve(batch.size());
    {
        QSqlDatabase db = dbLocked();
        if (!db.isOpen()) return;
        for (const ThumbJob &job : batch) {
            const QFileInfo fi(job.fPath);
            if (!fi.exists()) continue;
            const qint64 srcSize = fi.size();
            const qint64 srcMtime = fi.lastModified().toSecsSinceEpoch();

            /*  SKIP IF THE INDEX ALREADY HAS THIS ONE, checked here rather than at
                the producer so a revisit costs the loader nothing at all. Without
                it every revisit re-encodes and rewrites the whole folder, which is
                the opposite of what the cache is for. */
            /*  A row with another turn is not "already there": it is the picture before
                a rotation, and this one replaces it. */
            if (!replace.contains(job.fPath)
                && containsLocked(db, job.fPath, srcSize, srcMtime, job.turn)) continue;

            /*  Quality 85 at thumbnail size is visually indistinguishable from 100
                and roughly half the bytes; the icon is a browsing aid, never a
                source for anything. */
            QByteArray jpg;
            QBuffer buf(&jpg);
            if (!buf.open(QIODevice::WriteOnly)) continue;
            if (!job.image.save(&buf, "JPG", 85)) continue;
            buf.close();
            if (jpg.isEmpty()) continue;

            ready.append({job.fPath, jpg, job.image.width(), job.image.height(),
                          srcSize, srcMtime, job.turn});
        }
    }
    if (G::isPerfProbe)
        G::probeThumbWriterPrepNs.fetch_add(prepTimer.nsecsElapsed(),
                                            std::memory_order_relaxed);
    if (ready.isEmpty()) return;

    QElapsedTimer holdTimer;
    if (G::isPerfProbe) holdTimer.start();
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;

    const bool inTxn = db.transaction();
    for (const Ready &r : ready) {
        putLocked(db, r.path, r.jpg, r.w, r.h, r.size, r.mtime, r.turn);
        mWritten.fetchAndAddRelaxed(1);
    }
    if (inTxn && !db.commit())
        G::issueDedup("Warning", "Thumbnail cache: commit failed: " +
                      db.lastError().text(), "ThumbCache::writeBatch");
    if (G::isPerfProbe) {
        G::probeThumbWriterHoldNs.fetch_add(holdTimer.nsecsElapsed(),
                                            std::memory_order_relaxed);
        holdTimer.restart();
    }

    evictLocked(db);
    if (G::isPerfProbe) {
        G::probeThumbEvictNs.fetch_add(holdTimer.nsecsElapsed(),
                                       std::memory_order_relaxed);
        G::probeThumbEvicts.fetch_add(1, std::memory_order_relaxed);
    }
}

ThumbWriter *ThumbCache::writerOrStart()
{
/*
    THE FAST PATH IS AN ATOMIC LOAD. Every hit and every put needs this pointer and
    nothing else from the cache's shared state, so taking mMutex for it put them back in
    the queue the read path had just been taken out of -- behind whatever transaction the
    writer was committing. Double-checked: the mutex is reached once per session.
*/
    if (ThumbWriter *w = mWriter.load(std::memory_order_acquire)) return w;
    QMutexLocker lk(&mMutex);
    startWriterLocked();
    return mWriter.load(std::memory_order_acquire);
}

void ThumbCache::startWriterLocked()
{
    if (mWriter.load(std::memory_order_relaxed)) return;
    mThread = new QThread;
    mThread->setObjectName("ThumbWriter");
    ThumbWriter *w = new ThumbWriter(this);
    w->moveToThread(mThread);
    /*  The connection belongs to the thread that opened it, so it is closed on
        the way out rather than left for whoever tears the thread down. */
    QObject::connect(mThread, &QThread::finished, w, [] {
        CacheDb::instance().closeThisThread();
    });
    QObject::connect(mThread, &QThread::finished, w, &QObject::deleteLater);
    /*  PUBLISHED LAST: no other thread may see the pointer until the object is wired up
        and its thread is running. */
    mWriter.store(w, std::memory_order_release);
    mThread->start(QThread::LowPriority);
}

void ThumbCache::putImage(const QString &fPath, const QImage &im, bool hasDevelopRecipe,
                          bool replace, int turn)
{
    /*  wantsOriginalThumb: for an edited image in a developed-showing mode the
        picture in hand is the DEVELOPED thumbnail, and storing that would serve
        an edit in Original mode later. See the declaration. */
    if (!G::cacheThumbnails || !wantsOriginalThumb(hasDevelopRecipe)) return;
    if (fPath.isEmpty() || im.isNull()) return;

    ThumbWriter *w = writerOrStart();
    if (!w) return;
    /*  Bounded: drop rather than grow. See mInFlight in the header. */
    if (mInFlight.loadRelaxed() >= kInFlightMax) return;
    mInFlight.fetchAndAddRelaxed(1);
    QMetaObject::invokeMethod(w, "take", Qt::QueuedConnection,
                              Q_ARG(QString, fPath), Q_ARG(QImage, im),
                              Q_ARG(bool, replace), Q_ARG(int, turn));
}

void ThumbCache::flush()
{
    ThumbWriter *w = mWriter.load(std::memory_order_acquire);
    if (!w) return;
    /*  A BLOCKING invoke, which is the whole trick: it cannot run until every
        queued take() ahead of it has, so when it returns the backlog is
        written. No condition variable, no busy-wait, and nothing shared. */
    QMetaObject::invokeMethod(w, "flushPending", Qt::BlockingQueuedConnection);
}

ThumbCache::~ThumbCache()
{
    QThread *t = nullptr;
    {
        QMutexLocker lk(&mMutex);
        t = mThread;
        mThread = nullptr;
        mWriter.store(nullptr, std::memory_order_release);
    }
    if (t) { t->quit(); t->wait(); delete t; }
}

QByteArray ThumbCache::get(const QString &fPath, qint64 srcSize, qint64 srcMtime, int *turn)
{
    if (turn) *turn = -1;
    const QString key = cachePathKey(fPath);
    if (key.isEmpty()) return QByteArray();

    /*  NO LOCK ROUND THE SELECT, AND THAT IS THE POINT.

        This used to take mMutex for the whole read, which put every Reader thread in one
        queue -- behind each other, and behind whatever the writer thread was committing.
        MEASURED opening the 43,070-row catalog with the cache warm: 9,767 hits costing
        304 s of pool-thread time, of which 299.8 s was the WAIT for this mutex and
        0.35 s the SELECT it was protecting. Phase 2 took 17.3 s of wall clock for a
        folder whose thumbnails were all already stored.

        Nothing here needs the lock. CacheDb hands out ONE CONNECTION PER THREAD, so no
        two threads share a QSqlDatabase, and the database is in WAL, where a reader
        never blocks a writer nor a writer a reader -- the two properties this class was
        serialising by hand. The mutex still guards what is genuinely shared: the writer
        thread's lifetime (below) and the in-memory byte cap.

        Probe only: the wait is still measured, because the tail of this function does
        take the lock and a hit that looks expensive may only be a hit that queued. */
    QElapsedTimer gTimer;
    if (G::isPerfProbe) gTimer.start();

    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return QByteArray();

    QSqlQuery q(db);
    q.prepare("SELECT jpg, srcsize, srcmtime, used, turn FROM thumb WHERE pathkey = ?");
    q.addBindValue(key);
    const bool got = q.exec() && q.next();
    if (G::isPerfProbe) {
        G::probeThumbSqlNs.fetch_add(gTimer.nsecsElapsed(), std::memory_order_relaxed);
        gTimer.restart();
    }
    if (!got) return QByteArray();

    /*  STALENESS. The thumbnail is only valid for the bytes it was made from.
        A source whose size or mtime has moved is a MISS, not a stale picture --
        an image edited by another program keeps its path, and showing
        yesterday's picture for today's file is the one failure a cache must not
        have. A row stamped with zeros predates the stamp and is grandfathered,
        the way DevPreviewCache grandfathers its imported rows. */
    const qint64 rowSize = q.value(1).toLongLong();
    const qint64 rowMtime = q.value(2).toLongLong();
    if ((rowSize || rowMtime) && (rowSize != srcSize || rowMtime != srcMtime))
        return QByteArray();

    const QByteArray jpg = q.value(0).toByteArray();
    if (jpg.isEmpty()) return QByteArray();
    if (turn) *turn = q.value(4).toInt();

    /*  THE LRU STAMP IS NOT REFRESHED ON EVERY READ, and that is the difference
        between a cache hit costing a SELECT and costing a COMMIT.

        This UPDATE is a WRITE on the READ path, and in WAL every statement outside
        an explicit transaction is its own commit -- the exact cost writeBatch()
        exists to avoid, reintroduced where nobody was looking for it. It is also
        under mMutex, so every Reader thread serialises behind it. MEASURED on 1,048
        raws with the cache warm: 1,034 hits accumulating 283 s of thread time across
        the reader pool, ~274 ms of lock wait per hit, and phase 2 at 25 s wall for a
        folder whose thumbnails were all already stored. It was ~95% of the load.

        used ORDERS EVICTION; IT IS NOT CORRECTNESS. A day's granularity keeps the
        ordering it is actually used for (evictLocked drops the least recently used
        when the cache exceeds its byte budget, and nothing distinguishes two
        thumbnails read minutes apart) while making the overwhelmingly common case --
        a thumbnail read again in the same session, or the same day -- a pure read.
        live = 1 rides along with it: a row that is being served is by definition
        present, and if it were marked dead the sweep that did so would have found
        the file gone. */
    /*  AND IT IS NOT WRITTEN HERE AT ALL ANY MORE. A day's granularity made the
        refresh rare per ROW, but a folder load reads hundreds of rows whose stamp is a
        day old, and each of those was an UPDATE under this mutex -- in WAL, its own
        commit -- while every other Reader thread queued behind it. MEASURED on an idle
        machine, scrolling a warm cache: 10.2 ms of lock wait per hit against 0.21 ms of
        SELECT under the lock. Handed to the writer thread instead, which batches them
        into one transaction the way it already does for the thumbnails themselves. */
    const qint64 rowUsed = q.value(3).toLongLong();
    if (nowSecs() - rowUsed >= kUsedStampMaxAgeSecs) {
        /*  No lock at all on a warm hit: the writer already exists, so this is an
            atomic load. Only the very first hit of a session can reach the mutex. */
        ThumbWriter *w = writerOrStart();
        if (G::isPerfProbe)
            G::probeThumbLockNs.fetch_add(gTimer.nsecsElapsed(),
                                          std::memory_order_relaxed);
        if (w) {
            if (G::isPerfProbe)
                G::probeThumbStamps.fetch_add(1, std::memory_order_relaxed);
            QMetaObject::invokeMethod(w, "takeStamp", Qt::QueuedConnection,
                                      Q_ARG(QString, key));
        }
    }
    return jpg;
}

void ThumbCache::writeStampBatch(const QStringList &keys)
{
/*
    ONE TRANSACTION FOR THE WHOLE BATCH, the same shape as writeBatch and for the same
    reason: in WAL every statement outside an explicit transaction is its own commit.

    live = 1 rides along as it did on the read path: a row that was served is by
    definition present, and if it were marked dead the sweep that did so would have found
    the file gone.
*/
    if (keys.isEmpty()) return;
    QElapsedTimer holdTimer;
    if (G::isPerfProbe) {
        holdTimer.start();
        G::probeThumbStampBatches.fetch_add(1, std::memory_order_relaxed);
    }
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;

    const qint64 now = nowSecs();
    const bool inTxn = db.transaction();
    for (const QString &k : keys) {
        QSqlQuery u(db);
        u.prepare("UPDATE thumb SET used = ?, live = 1 WHERE pathkey = ?");
        u.addBindValue(now);
        u.addBindValue(k);
        u.exec();
    }
    if (inTxn && !db.commit())
        G::issueDedup("Warning", "Thumbnail cache: commit failed: " +
                      db.lastError().text(), "ThumbCache::writeStampBatch");
    if (G::isPerfProbe)
        G::probeThumbWriterHoldNs.fetch_add(holdTimer.nsecsElapsed(),
                                            std::memory_order_relaxed);
}

QHash<QString, QByteArray> ThumbCache::getBatch(const QVector<ThumbRequest> &reqs,
                                                QHash<QString, int> *rotate)
{
    QHash<QString, QByteArray> hits;
    if (reqs.isEmpty()) return hits;
    if (!G::cacheThumbnails) return hits;

    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return hits;

    QElapsedTimer gTimer;
    if (G::isPerfProbe) gTimer.start();

    /*  PREPARED ONCE FOR THE WHOLE BATCH. This is the difference that matters at ten
        thousand rows: preparing per row is a parse and a plan per row, and it is what
        made the equivalent loop in Catalog::fetchFresh worth writing this way. */
    QSqlQuery q(db);
    if (!q.prepare("SELECT jpg, srcsize, srcmtime, used, turn FROM thumb WHERE pathkey = ?"))
        return hits;

    hits.reserve(reqs.size());
    /*  Stamps to refresh, collected and handed over ONCE at the end rather than per row.
        get() posts one takeStamp per hit; ten thousand queued invocations to say "these
        are still in use" is a cost this exists to avoid. */
    QStringList stamps;
    const qint64 now = nowSecs();

    for (const ThumbRequest &r : reqs) {
        /*  The same two gates get()/getImage apply, per row: an edited image in a
            developed-showing mode must not be served the camera's picture. */
        if (!wantsOriginalThumb(r.hasDevelopRecipe)) continue;
        const QString key = cachePathKey(r.fPath);
        if (key.isEmpty()) continue;

        q.addBindValue(key);
        if (!q.exec() || !q.next()) { q.finish(); continue; }

        /*  STALENESS, the same rule and the same grandfathering as get(): a row stamped
            with zeros predates the stamp and is trusted; anything else must match the
            stamps the caller brought or it is a miss. */
        const qint64 rowSize  = q.value(1).toLongLong();
        const qint64 rowMtime = q.value(2).toLongLong();
        if ((rowSize || rowMtime)
            && (rowSize != r.srcSize || rowMtime != r.srcMtime)) { q.finish(); continue; }

        const QByteArray jpg = q.value(0).toByteArray();
        const qint64 rowUsed = q.value(3).toLongLong();
        const int need = turnNeeded(q.value(4).toInt(), r.turn);
        q.finish();
        if (jpg.isEmpty()) continue;
        // unrecorded and the row must turn: a miss, the Reader rebuilds it
        if (need < 0) continue;
        if (need > 0) {
            if (!rotate) continue;          // the caller cannot turn it: a miss
            rotate->insert(r.fPath, need);
        }

        hits.insert(r.fPath, jpg);
        if (now - rowUsed >= kUsedStampMaxAgeSecs) stamps << key;
    }

    if (!stamps.isEmpty()) {
        if (ThumbWriter *w = writerOrStart()) {
            for (const QString &key : stamps)
                QMetaObject::invokeMethod(w, "takeStamp", Qt::QueuedConnection,
                                          Q_ARG(QString, key));
        }
    }

    if (G::isPerfProbe) {
        G::probeThumbSqlNs.fetch_add(gTimer.nsecsElapsed(), std::memory_order_relaxed);
        qDebug().noquote() << "[PERF] ThumbCache::getBatch  asked" << reqs.size()
                           << " hit" << hits.size()
                           << " in" << gTimer.elapsed() << "ms";
    }
    return hits;
}

bool ThumbCache::wantsOriginalThumb(bool hasDevelopRecipe)
{
    /*  No recipe, no developed thumbnail to prefer -- Thumb::devThumb finds
        nothing in the sidecar and falls through to the camera's picture, which
        is what this cache holds. This is the common case at every setting. */
    if (!hasDevelopRecipe) return true;

    /*  It has one, so the mode decides. The same condition Thumb::devThumb uses
        to claim the answer, read the other way round: Develop mode always shows
        developed -- you cannot edit what you cannot see -- regardless of the
        setting. */
    return G::operationMode != G::OperationMode::Develop
           && G::previewSource != G::PreviewSource::Developed;
}

QImage ThumbCache::getImage(const QString &fPath, bool hasDevelopRecipe,
                            qint64 srcSize, qint64 srcMtime, int wantTurn)
{
    if (!G::cacheThumbnails || !wantsOriginalThumb(hasDevelopRecipe)) return QImage();
    if (fPath.isEmpty()) return QImage();

    /*  THE CALLER'S STAT, WHEN IT HAS ONE. A metadata+icon read has just stat'd this
        file -- Metadata::loadImageMetadata takes m.size from its QFileInfo, and the
        index path stats for IndexMetadata::candidate -- and a QFileInfo caches, so
        those two values cost the Reader nothing and are microseconds old. Doing it
        again here was a second syscall per row of a folder load: 73 us an icon on a
        quiet local scroll, and a far worse number on a network volume, for an answer
        already in hand. An icon-only read (scrolling into a chunk whose metadata is
        already loaded) has no such stat and passes -1, so it stats here as before.
        Probe only: the timer measures whichever of the two happened. */
    QElapsedTimer tcTimer;
    if (G::isPerfProbe) tcTimer.start();
    if (srcSize < 0 || srcMtime < 0) {
        const QFileInfo fi(fPath);
        if (!fi.exists()) {
            if (G::isPerfProbe)
                G::probeThumbStatNs.fetch_add(tcTimer.nsecsElapsed(),
                                              std::memory_order_relaxed);
            return QImage();
        }
        srcSize = fi.size();
        srcMtime = fi.lastModified().toSecsSinceEpoch();
    }
    if (G::isPerfProbe) {
        G::probeThumbStatNs.fetch_add(tcTimer.nsecsElapsed(), std::memory_order_relaxed);
        tcTimer.restart();
    }

    int storedTurn = -1;
    const QByteArray jpg = get(fPath, srcSize, srcMtime, &storedTurn);
    if (jpg.isEmpty()) return QImage();
    // see iconTurn: an unrecorded row that must turn is rebuilt
    const int need = turnNeeded(storedTurn, wantTurn);
    if (need < 0) return QImage();

    if (G::isPerfProbe) tcTimer.restart();
    QImage im;
    if (!im.loadFromData(jpg, "JPG") || im.isNull()) {
        /* A damaged cached thumbnail. The caller decodes the image again; whether the
           bad row is then replaced is not known, so it is counted here. */
        G::issueDedup("Warning", "Cached thumbnail did not decode", "ThumbCache::getImage",
                      -1, fPath);
        return QImage();
    }

    /*  Stored at G::maxIconSize, but a row written by an older build or under a
        larger icon setting must not paint over its cell -- the same guard
        Thumb::devThumb applies to a sidecar preview, for the same reason. */
    if (im.width() > G::maxIconSize || im.height() > G::maxIconSize)
        im = im.scaled(G::maxIconSize, G::maxIconSize,
                       Qt::KeepAspectRatio, Qt::FastTransformation);
    im.convertTo(QImage::Format_RGB32);
    /*  Stored before a rotation: turn it the rest of the way, and store it so turned --
        replace, because the stamps still match. See iconTurn. */
    if (need > 0) {
        im = im.transformed(QTransform().rotate(need));
        putImage(fPath, im, hasDevelopRecipe, /*replace*/true, wantTurn);
    }
    if (G::isPerfProbe)
        G::probeThumbDecodeNs.fetch_add(tcTimer.nsecsElapsed(), std::memory_order_relaxed);
    return im;
}

bool ThumbCache::contains(const QString &fPath, qint64 srcSize, qint64 srcMtime) const
{
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return false;
    return containsLocked(db, fPath, srcSize, srcMtime);
}

bool ThumbCache::containsLocked(QSqlDatabase &db, const QString &fPath,
                                qint64 srcSize, qint64 srcMtime, int turn) const
{
    const QString key = cachePathKey(fPath);
    if (key.isEmpty()) return false;
    QSqlQuery q(db);
    q.prepare("SELECT srcsize, srcmtime, turn FROM thumb WHERE pathkey = ?");
    q.addBindValue(key);
    if (!q.exec() || !q.next()) return false;
    const qint64 rowSize = q.value(0).toLongLong();
    const qint64 rowMtime = q.value(1).toLongLong();
    if ((rowSize || rowMtime) && (rowSize != srcSize || rowMtime != srcMtime))
        return false;
    if (turn >= 0 && q.value(2).toInt() != turn) return false;
    return true;
}

void ThumbCache::onMoved(const QString &srcPath, const QString &dstPath)
{
    const QString from = cachePathKey(srcPath);
    const QString to = cachePathKey(dstPath);
    if (from.isEmpty() || to.isEmpty()) return;

    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;
    /*  The destination may already have a row -- moving over an existing image.
        Drop that one first so the unique key is free; the thumbnail that
        travels with the file is the correct one. */
    QSqlQuery d(db);
    d.prepare("DELETE FROM thumb WHERE pathkey = ?");
    d.addBindValue(to);
    d.exec();

    QSqlQuery q(db);
    q.prepare("UPDATE thumb SET pathkey = ?, path = ?, folder = ?, vol = ?"
              " WHERE pathkey = ?");
    q.addBindValue(to);
    q.addBindValue(dstPath);
    q.addBindValue(QFileInfo(dstPath).absolutePath());
    q.addBindValue(MountSnapshot::take().rootOf(dstPath));
    q.addBindValue(from);
    q.exec();
}

void ThumbCache::onDeleted(const QString &fPath)
{
    const QString key = cachePathKey(fPath);
    if (key.isEmpty()) return;
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;
    QSqlQuery q(db);
    q.prepare("DELETE FROM thumb WHERE pathkey = ?");
    q.addBindValue(key);
    q.exec();
    q.prepare("DELETE FROM stale_thumb WHERE pathkey = ?");
    q.addBindValue(key);
    q.exec();
}

void ThumbCache::markStale(const QStringList &paths)
{
    struct Row { QString key; QString path; qint64 size; qint64 mtime; };
    QList<Row> rows;
    for (const QString &p : paths) {                // stats outside the lock
        const QString key = cachePathKey(p);
        const QFileInfo fi(p);
        if (key.isEmpty() || !fi.exists()) continue;
        rows.append({key, p, fi.size(), fi.lastModified().toSecsSinceEpoch()});
    }
    if (rows.isEmpty()) return;
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;
    const bool inTxn = db.transaction();
    QSqlQuery q(db);
    q.prepare("INSERT INTO stale_thumb (pathkey, path, srcsize, srcmtime)"
              " VALUES (?,?,?,?) ON CONFLICT(pathkey) DO UPDATE SET path=excluded.path,"
              " srcsize=excluded.srcsize, srcmtime=excluded.srcmtime");
    for (const Row &r : std::as_const(rows)) {
        q.addBindValue(r.key);
        q.addBindValue(r.path);
        q.addBindValue(r.size);
        q.addBindValue(r.mtime);
        q.exec();
    }
    if (inTxn && !db.commit())
        G::issueDedup("Warning", "Thumbnail cache: commit failed: " +
                      db.lastError().text(), "ThumbCache::markStale");
}

void ThumbCache::clearStale(const QStringList &paths)
{
    if (paths.isEmpty()) return;
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;
    const bool inTxn = db.transaction();
    QSqlQuery q(db);
    q.prepare("DELETE FROM stale_thumb WHERE pathkey = ?");
    for (const QString &p : paths) {
        q.addBindValue(cachePathKey(p));
        q.exec();
    }
    if (inTxn && !db.commit())
        G::issueDedup("Warning", "Thumbnail cache: commit failed: " +
                      db.lastError().text(), "ThumbCache::clearStale");
}

QStringList ThumbCache::staleFiles()
{
    struct Row { QString path; qint64 size; qint64 mtime; };
    QList<Row> rows;
    {
        QMutexLocker lk(&mMutex);
        QSqlDatabase db = dbLocked();
        if (!db.isOpen()) return {};
        QSqlQuery q(db);
        if (!q.exec("SELECT path, srcsize, srcmtime FROM stale_thumb")) return {};
        while (q.next())
            rows.append({q.value(0).toString(), q.value(1).toLongLong(),
                         q.value(2).toLongLong()});
    }
    /*  The stats happen outside the lock. A MISSING file is kept, not dropped -- it may
        be on a drive that is not plugged in (the same rule as sweep()); it is just not
        offered. A file that is there with a different stamp has changed, and its next
        decode judges it afresh, so its row goes. A file deleted through Winnow loses
        its row in onDeleted; one deleted elsewhere lingers, never offered. */
    QStringList still, changed;
    for (const Row &r : std::as_const(rows)) {
        const QFileInfo fi(r.path);
        if (!fi.exists()) continue;
        if (fi.size() == r.size && fi.lastModified().toSecsSinceEpoch() == r.mtime)
            still << r.path;
        else
            changed << r.path;
    }
    clearStale(changed);
    return still;
}

void ThumbCache::onFolderDeleted(const QString &folder)
{
    const QString prefix = cachePathKey(folder) + "/";
    if (prefix.size() < 2) return;
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;
    QSqlQuery q(db);
    q.prepare("DELETE FROM thumb WHERE substr(pathkey, 1, ?) = ?");
    q.addBindValue(prefix.size());
    q.addBindValue(prefix);
    q.exec();
}

void ThumbCache::onFolderMoved(const QString &from, const QString &to)
{
/*
    A folder Winnow renamed or moved: every row under it re-keyed under the new path,
    versions and subfolders included, in one statement per table. A folder holds
    thousands of images, and onMoved per image would be a transaction each. substr
    carries the rest of each key (subfolders, file name, "/#v<id>"), and length() is
    bound rather than computed here so SQLite counts the characters it compares.

    Rows already filed under the destination describe files that are not there -- the
    move was refused if the folder existed -- so they go first, freeing the unique key.
    A case-only rename keeps every key and only respells the paths.
*/
    const QString fromKey = cachePathKey(from);
    const QString toKey = cachePathKey(to);
    if (fromKey.isEmpty() || toKey.isEmpty()) return;
    const QString fromPath = QDir::cleanPath(QDir::fromNativeSeparators(from));
    const QString toPath = QDir::cleanPath(QDir::fromNativeSeparators(to));
    const QString fromPrefix = fromKey + "/";
    const QString toPrefix = toKey + "/";

    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;
    const bool inTxn = db.transaction();
    QSqlQuery q(db);
    if (fromKey != toKey) {
        for (const char *table : {"thumb", "stale_thumb"}) {
            q.prepare(QString("DELETE FROM %1 WHERE substr(pathkey, 1, length(?)) = ?")
                          .arg(table));
            q.addBindValue(toPrefix);
            q.addBindValue(toPrefix);
            q.exec();
        }
    }
    q.prepare("UPDATE thumb SET pathkey = ? || substr(pathkey, length(?) + 1),"
              " path = ? || substr(path, length(?) + 1),"
              " folder = ? || substr(folder, length(?) + 1)"
              " WHERE substr(pathkey, 1, length(?)) = ?");
    q.addBindValue(toKey);
    q.addBindValue(fromKey);
    q.addBindValue(toPath);
    q.addBindValue(fromPath);
    q.addBindValue(toPath);
    q.addBindValue(fromPath);
    q.addBindValue(fromPrefix);
    q.addBindValue(fromPrefix);
    q.exec();
    q.prepare("UPDATE stale_thumb SET pathkey = ? || substr(pathkey, length(?) + 1),"
              " path = ? || substr(path, length(?) + 1)"
              " WHERE substr(pathkey, 1, length(?)) = ?");
    q.addBindValue(toKey);
    q.addBindValue(fromKey);
    q.addBindValue(toPath);
    q.addBindValue(fromPath);
    q.addBindValue(fromPrefix);
    q.addBindValue(fromPrefix);
    q.exec();
    if (inTxn && !db.commit())
        G::issueDedup("Warning", "Thumbnail cache: commit failed: " +
                      db.lastError().text(), "ThumbCache::onFolderMoved");
}

int ThumbCache::sweep()
{
/*
    DEMOTE, NEVER DELETE, AND SKIP WHAT IS NOT MOUNTED. A missing source file
    means the row is not worth keeping; it does NOT mean the image is gone. An
    ejected card, an unplugged drive or a network share that is not up would
    otherwise look identical to a deletion, and throwing away the thumbnails for
    a whole volume because it was not plugged in is exactly the behaviour that
    makes a cache feel unreliable. So a row whose volume is absent is skipped,
    and a row whose file is genuinely missing is marked live = 0, which puts it
    first in line for eviction without destroying it -- a file restored from the
    trash finds its thumbnail again.

    PAGED, with the lock released between pages: this stats one file per row,
    and holding the lock across 250,000 of those would block every get() for the
    duration. DevPreviewCache's sweep is paged for the same reason.
*/
    const MountSnapshot mounts = MountSnapshot::take();

    /*  PAGED BY rowid, NOT BY pathkey. The first attempt used the key as the
        cursor and swept nothing at all: a default-constructed QString is NULL to
        SQLite, and `pathkey > NULL` is NULL rather than true, so the very first
        page came back empty and the pass reported a clean sweep. The unit test
        caught it. rowid is an integer, starts usefully at 0, is the physical
        order so the scan is sequential, and is what DevPreviewCache's sweep
        already pages on. */
    struct Row { qint64 id; QString key; QString path; QString vol; bool live; };
    int demoted = 0;
    qint64 cursor = 0;

    forever {
        QList<Row> page;
        {
            QMutexLocker lk(&mMutex);
            QSqlDatabase db = dbLocked();
            if (!db.isOpen()) return demoted;
            QSqlQuery q(db);
            q.prepare("SELECT rowid, pathkey, path, vol, live FROM thumb"
                      " WHERE rowid > ? ORDER BY rowid LIMIT ?");
            q.addBindValue(cursor);
            q.addBindValue(kPageRows);
            if (!q.exec()) return demoted;
            while (q.next())
                page.append({q.value(0).toLongLong(), q.value(1).toString(),
                             q.value(2).toString(), q.value(3).toString(),
                             q.value(4).toBool()});
        }
        if (page.isEmpty()) break;
        cursor = page.last().id;

        /*  Stat unlocked -- this is the slow part. */
        QStringList toDemote, toRevive;
        for (const Row &r : page) {
            if (!mounts.isMounted(r.vol)) continue;      // ejected, not gone
            const bool exists = QFileInfo::exists(r.path);
            if (!exists && r.live) toDemote << r.key;
            else if (exists && !r.live) toRevive << r.key;
        }
        if (toDemote.isEmpty() && toRevive.isEmpty()) continue;

        QMutexLocker lk(&mMutex);
        QSqlDatabase db = dbLocked();
        if (!db.isOpen()) return demoted;
        for (const QString &k : toDemote) {
            QSqlQuery q(db);
            q.prepare("UPDATE thumb SET live = 0 WHERE pathkey = ?");
            q.addBindValue(k);
            if (q.exec()) ++demoted;
        }
        for (const QString &k : toRevive) {
            QSqlQuery q(db);
            q.prepare("UPDATE thumb SET live = 1 WHERE pathkey = ?");
            q.addBindValue(k);
            q.exec();
        }
    }
    return demoted;
}

void ThumbCache::evictLocked(QSqlDatabase &db)
{
/*
    Drop rows until the total is within the cap, DEMOTED FIRST and then least
    recently used -- which is what the (live, used) index is ordered on, so
    choosing what to drop is an index scan of only the rows actually being
    dropped rather than a sort of the whole table.
*/
    QSqlQuery t(db);
    if (!t.exec("SELECT COALESCE(SUM(bytes), 0) FROM thumb") || !t.next()) return;
    qint64 total = t.value(0).toLongLong();
    if (total <= mMaxBytes) return;

    forever {
        QSqlQuery q(db);
        q.prepare("SELECT pathkey, bytes FROM thumb ORDER BY live, used LIMIT ?");
        q.addBindValue(kPageRows);
        if (!q.exec()) return;
        QStringList keys;
        QList<qint64> sizes;
        while (q.next()) { keys << q.value(0).toString(); sizes << q.value(1).toLongLong(); }
        if (keys.isEmpty()) return;

        for (int i = 0; i < keys.size() && total > mMaxBytes; ++i) {
            QSqlQuery d(db);
            d.prepare("DELETE FROM thumb WHERE pathkey = ?");
            d.addBindValue(keys.at(i));
            if (d.exec()) total -= sizes.at(i);
        }
        if (total <= mMaxBytes) return;
        if (keys.size() < kPageRows) return;        // nothing left to drop
    }
}

void ThumbCache::clear()
{
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return;
    QSqlQuery q(db);
    q.exec("DELETE FROM thumb");
}

int ThumbCache::count() const
{
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return 0;
    QSqlQuery q(db);
    if (!q.exec("SELECT COUNT(*) FROM thumb") || !q.next()) return 0;
    return q.value(0).toInt();
}

qint64 ThumbCache::totalBytes() const
{
    QMutexLocker lk(&mMutex);
    QSqlDatabase db = dbLocked();
    if (!db.isOpen()) return 0;
    QSqlQuery q(db);
    if (!q.exec("SELECT COALESCE(SUM(bytes), 0) FROM thumb") || !q.next()) return 0;
    return q.value(0).toLongLong();
}
