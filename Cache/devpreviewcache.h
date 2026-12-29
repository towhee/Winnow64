#ifndef DEVPREVIEWCACHE_H
#define DEVPREVIEWCACHE_H

#include <QString>
#include <QHash>
#include <QImage>
#include <QSet>
#include <QVector>
#include <QByteArray>
#include <QList>
#include <QAtomicInt>
#include <QMutex>
#include <QSqlDatabase>
#include <QPair>
#include <functional>
#include <atomic>

/*
    On-disk cache of full-resolution devPreviews -- the large tier of the develop-preview
    system. See notes/Documentation.txt "Original and Developed Previews".

    WHAT IT IS FOR

    An image the user has developed has two pictures: the camera's embedded JPEG (the
    origPreview) and the render of its develop recipe (the devPreview). This cache holds
    the devPreview, as a JPEG at full sensor resolution by default (G::devPreviewMaxEdge),
    so that outside Develop mode the loupe can show -- and zoom -- the developed picture
    without decoding the raw at all, and so entering Develop paints the developed look
    immediately instead of showing the UNDEVELOPED image for the ~2-3s the scene-linear
    sensor decode takes.

    FULL RESOLUTION IS WHY THE CAP IS LARGE. At sensor resolution an entry is several MB
    rather than a few hundred KB, so the LRU byte cap below is load-bearing rather than
    theoretical, and the user can trade disk for zoom quality with the "Developed preview
    size" preference.

    The small 256px thumbnail preview that feeds the icon grid is NOT here -- it lives
    inside the image's XMP sidecar (winnow:DevelopPreview -- an on-disk attribute name
    that predates the origPreview/devPreview terminology and must not be renamed), so it
    travels with the file and needs no cache, no index and no orphan handling. This holds
    only the large, cheap-to-lose tier.

    WHERE THE INDEX LIVES

    In SQLite, in the shared local index database beside the JPEGs -- table devpreview,
    see Cache/cachedb.h. It replaced a JSON array that was held entirely in memory and
    rewritten in full on every put, which does not survive being sized for 250,000 images:
    the array is tens of MB, the in-memory copy costs ~50 MB of paths, and a background
    preview build over a large library rewrote the whole thing once per image.

    Nothing else in this class holds the index. The only state kept in memory is the
    running byte total and the next id, both re-derived from the table when it is opened.

    LOOKUP IS BY A NORMALISED KEY, NOT THE RAW PATH. The same file reaches Winnow spelled
    several ways -- QFileInfo::filePath() from a folder scan, dropDir + "/" + name from a
    paste, QUrl::toLocalFile() from a Finder drag -- and a byte-exact index treats each as
    a different image, so the same picture gets cached twice and lookups silently miss.
    Every row carries both: path as the filesystem spelled it (what gets stat'd and what
    the diagnostics show) and pathkey for every WHERE clause. See Cache/pathkey.h.

    WHY THE FILES ARE NAMED BY AN OPAQUE ID

    Lookup is by absolute file path, but the cache FILE is named <id>.jpg where id is an
    opaque counter -- never a hash of the path. That is what makes file-operation sync
    cheap: a rename or a move rewrites one row's path column, with no file on disk to
    rename and nothing to re-encode. Deleting an image unlinks one file. See
    Utilities/fileops.h, which is the only thing that should be calling onMoved/onDeleted.

    STALENESS

    Every entry records two things about what it depicts, and a hit needs both.

      1. The hash of the develop recipe (EditStack base64) it was rendered from, so an
         edit made anywhere -- including by another Winnow instance or another machine --
         misses rather than showing pixels the user has moved on from.
      2. The length and last-modified time of the SOURCE IMAGE, because the recipe hash
         does not identify an image: presets, Paste Settings and multi-image edits give
         whole folders a byte-identical recipe. Without this, a path reused by a different
         image -- a rename done in Finder while Winnow was closed, a restore from backup,
         a card renumbered by the camera -- would serve the previous occupant's picture
         and every check downstream would call it correct.

    WHAT INVALIDATES A devPreview (notes/Documentation.md "devPreview Invalidation")

    A devPreview depicts three things: the source file's PIXELS, put through the RECIPE,
    by the RENDERER. It is stale when one of them changes and never for anything else.
    The recipe and renderer are folded into the hash; orientation is dropped explicitly
    by DevelopProperties::rotateImageEdits. The pixels are stood in for by the source
    stamp, which is too coarse on its own -- ANY byte written to the file moves it,
    including the rating or keyword Winnow itself embeds. So a write Winnow makes that
    leaves the pixels alone calls restamp() afterwards, and the entry survives. A write
    anyone else makes still drops it: an outside metadata write cannot be told from an
    outside pixel edit without hashing the image data, and a needless rebuild beats
    serving the wrong picture.

    ORPHANS

    Previews are generated only as a byproduct of editing, so the cache is disposable:
    every failure mode costs a re-render, never data. Four layers keep it bounded:

      1. maxBytes LRU cap. The load-bearing one -- the dominant growth case is thousands
         of images that all still exist, which no orphan sweep would ever reclaim.
      2. sweep(), run once at startup, off the GUI thread, AFTER the first folder load.
         Not at shutdown: a force-quit or crash skips that, and closeEvent is already
         doing synchronous work. An entry whose source file is gone is DEMOTED (live =
         false) rather than deleted, so it evicts first but survives a file that comes
         back from the trash -- and, once it has stayed demoted past kDemotedGraceSecs,
         is REAPED, row and payload together. Demotion without an end to it was the hole
         here: a demoted row held its multi-MB payload until the cap was breached, so on
         a cache under its cap it held it forever, and one real cache was half dead
         camera-card entries. Crucially the sweep DEMOTES nothing whose volume is not
         currently mounted -- Winnow browses memory cards and external drives constantly,
         and an unmounted drive must not look like a mass deletion. The reap is not
         gated that way: a row already demoted had that verdict reached while its volume
         WAS mounted, and waiting for a card to be reinserted would mean one that never
         is keeps its previews for good.
      3. reconcile(), immediately after sweep() in the same pass, for the orphans that
         are NOT rows: payload files the table does not name. They matter because the
         cap sums the table, so a stray is disk the cache cannot see and can never
         reclaim -- and CacheDb::moveAside, which renames an unreadable index and starts
         a fresh one, turns the entire payload folder into strays at a stroke.
      4. FileOps hooks, for the operations Winnow performs itself.

    THREADING

    put() is called from the GUI thread when develop edits are flushed; get() from the GUI
    thread and from every one of ImageCache's decoderCount threads. One mutex guards the
    byte total, the id counter and the table. Each thread gets its own database connection
    (CacheDb), and WAL means a read on a decoder thread does not block the write on the
    GUI thread.

    NO PAYLOAD I/O HAPPENS UNDER THE MUTEX. A full-resolution entry is several MB, so
    holding the lock across the read in get() would serialise every decoder thread on one
    disk read at a time -- undoing the parallel read-ahead this cache exists to enable --
    and holding it across the multi-MB QSaveFile in put() would stall all of them once per
    image for the length of a background preview build. Both take the lock, decide, drop
    it, do the I/O, and take it again to record the result. get() documents the one window
    that opens and why both of its outcomes are safe.

    The long-running passes -- sweep(), reconcile() -- do not hold it across their I/O
    either. At 250,000 entries that would be a multi-second stall on every get(), which is
    a visible freeze in the loupe. They work in pages, taking the lock per page.
    reconcile() did hold it throughout; it now nominates candidates from unlocked
    snapshots and re-checks each one under the lock before deleting anything.
*/
class DevPreviewCache
{
public:
    static DevPreviewCache &instance();

    /* Where the cache lives. Defaults to AppDataLocation/PreviewCache; the app never
       calls this, tests point it at a temp dir. Does NOT read the index -- that happens
       lazily on first use, which is the only load path there is. */
    void setCacheDir(const QString &dir);
    QString cacheDir() const;

    void setMaxBytes(qint64 bytes);
    qint64 maxBytes() const;

    /* True when path is the cache directory itself or anything inside it.

       The cache folder is browsable -- it lives under AppDataLocation and the user can
       navigate to it in the folder panel like any other folder -- but it is NOT a photo
       folder. Its files are named by an opaque id that only the index can attribute to an
       image, and reconcile() DELETES any file the index does not name. So a rename, a
       move, a trash or a sidecar written in here does not just edit a copy of a picture:
       it detaches previews from their images, and drops anything Winnow writes alongside
       them at the next launch. Every write path asks this first and refuses. See
       "The Preview Cache Folder Is Read-Only" in notes/Documentation.txt. */
    bool isCachePath(const QString &path) const;
    /* isCachePath over a list, true if ANY entry is the cache or inside it. Resolves
       the cache directory ONCE and skips QFileInfo for paths that are already
       absolute: isCachePath per entry over a catalog's 8,400 folders ran on every
       selection (menu gating) and was a fifth of an arrow keypress. */
    bool containsCachePath(const QStringList &paths) const;

    /* The one user-facing explanation of the refusal, so the popup, the menu tooltips
       and the G::issue warnings all say the same thing. */
    static QString readOnlyReason();

    /* Store the developed preview for fPath, rendered from the recipe whose base64 blob
       hashes to blobHash. Replaces any existing entry for fPath. A miss on either
       argument, or a failed disk write, is silently ignored -- this is a cache.

       REDUCED (2026-10-27): a preview deliberately written below the size preference
       (an Auto-settings batch writes ~2560 px to keep the batch fast). It is stored
       under blobHash + kReducedSuffix in the same column (no schema change), so it is
       NOT current to contains(): every path that replaces a missing preview -- the
       Develop flush / topUpDevPreviews when the image is viewed, a background build --
       replaces it with a full one. get() still SERVES it, so the loupe shows the
       developed picture meanwhile instead of decoding the raw. */
    static constexpr const char *kReducedSuffix = "~r";
    /* QImage::text key on a devPreview the image cache holds SMALLER than the picture it
       stands for (a reduced or capped entry): "WxH" of the image as displayed. The
       loupe presents the pixmap at that size, so fit and 100% are in image pixels, not
       the JPEG's (ImageDecoder::tagDevPreviewDisplaySize, ImageView::loadImage). */
    static constexpr const char *kDisplaySizeText = "winnow.displaySize";
    /* Tag `im` with kDisplaySizeText from displayDims ("WxH", G::CroppedDimensionsColumn)
       when the image is smaller than that and the aspect agrees within 1% -- a stale
       column must not stretch the picture. No-op otherwise. */
    static void tagDisplaySize(QImage &im, const QString &displayDims);
    /* thumb: the 256 px icon of the same pixels (a DEFAULT RENDER's only, see
       defaultRenderThumb). Empty = none made; the first reader that wants it makes it. */
    void put(const QString &fPath, const QByteArray &blobHash, const QByteArray &jpg,
             bool reduced = false, const QByteArray &thumb = QByteArray());

    /* THE GRID ICON OF AN UNEDITED RAW'S DEFAULT RENDER (2026-12-29, schema 41).

       The loupe serves an unedited raw's default render when there is one, so its
       thumbnail must be that picture too. An edited image keeps its thumbnail in its
       sidecar; an unedited one must not gain a sidecar, so its icon rides in the
       preview's own row (devpreview.thumb). Sharing the row is the point: the icon has
       the preview's key, source stamp, move, removal and eviction, so the grid and the
       loupe cannot disagree about which picture there is.

       keyOf gives the default-render key an image should have now (Metadata::
       defaultRenderKey). It is a function because it is only worth computing for a path
       that has a row. Default-render keys start with 'R'; any other row is a miss. */
    using KeyOf = std::function<QByteArray(const QString &path)>;

    /* The icon's JPEG, or empty when there is no current default render. A row stored
       before schema 41 has no icon yet: it is made here from the payload (a scaled JPEG
       decode) and written back, once per image, so call this off the GUI thread.
       srcSize / srcMtime: the caller's stat of the file, or -1 to stat it here. */
    QByteArray defaultRenderThumb(const QString &fPath, const KeyOf &keyOf,
                                  qint64 srcSize = -1, qint64 srcMtime = -1);

    /* Many at once: one prepared statement, no stat, nothing decoded. Hits by path.
       unmade receives the paths that have a current default render but no icon yet; the
       caller must leave those to defaultRenderThumb and NOT show the camera's. */
    struct ThumbAsk { QString fPath; qint64 srcSize = -1; qint64 srcMtime = -1; };
    QHash<QString, QByteArray> defaultRenderThumbs(const QVector<ThumbAsk> &asks,
                                                   const KeyOf &keyOf,
                                                   QSet<QString> *unmade);

    /* The cachePathKey of every image holding a default render, current or not. For
       re-reading just those thumbnails when Show Edits changes. */
    QSet<QString> defaultRenderPathKeys() const;

    /* A default render's icon as stored: 256 px (iconEdge), JPEG 85, as the sidecar's. */
    static QByteArray encodeThumb(const QImage &im, int iconEdge);

    /* The cached JPEG for fPath, or an empty QByteArray on a miss or a recipe mismatch.
       A reduced entry for the same recipe is a hit (reduced, when given, says which).
       A hit is marked most-recently-used. */
    QByteArray get(const QString &fPath, const QByteArray &blobHash,
                   bool *reduced = nullptr);

    /* A CURRENT preview: the recipe matches and it is full size. acceptReduced also
       counts a reduced one -- for "is there a developed picture to show?", not for
       "does this need building?". isReduced, when given, says which it was (the
       thumbnail badge draws a reduced one as a hollow ring). */
    bool contains(const QString &fPath, const QByteArray &blobHash,
                  bool acceptReduced = false, bool *isReduced = nullptr) const;

    /* Full path of the payload file holding fPath's preview, or "" when the index has no
       row for it. DIAGNOSTIC ONLY -- it answers "which JPEG in the cache folder is this
       image's?", which is otherwise invisible because payloads are named by index row id
       (hex) rather than by anything derived from the image. Unlike get() it does NOT take
       a recipe hash and does NOT touch used/LRU: it reports where the file for this image
       IS, not whether that file depicts the recipe in force. The row can name a file that
       has since been deleted, so the caller checks existence itself. */
    QString payloadPath(const QString &fPath) const;

    /* File-operation sync. Call via Utilities/fileops.h, not directly. */
    void onMoved(const QString &srcPath, const QString &dstPath);
    void onDeleted(const QString &fPath);   // an image: takes its versions' previews too
    void onFolderDeleted(const QString &folder);   // every image under folder, at any depth, versions included
    // the same set as onFolderDeleted, re-keyed under to
    void onFolderMoved(const QString &from, const QString &to);
    /* Exactly one entry -- fPath's own, never its versions'. For a recipe that changed
       under a key (Set Version as Master) rather than an image that went away. */
    void removeEntry(const QString &fPath);

    /* Winnow has just rewritten fPath WITHOUT changing its pixels (metadata embedded in
       the file, an embedded thumbnail replaced). Moves the source stamp of fPath's entry
       and its versions' to the file as it now is, so the write does not read as a
       different image. Only rows still carrying the pre-write stamp (oldSize, oldMtime)
       move: one that already disagreed was stale before the write and stays stale.
       Callers take the old stamp with fileStamp() immediately before writing. */
    void restamp(const QString &fPath, qint64 oldSize, qint64 oldMtime);
    /* The source stamp as the cache records it (size, mtime in secs); {0, 0} when the
       file is not there. For restamp()'s callers. */
    static QPair<qint64, qint64> fileStamp(const QString &fPath);

    /* Called with an entry's path whenever get() or sweep() drops it because its source
       stamp contradicts the file -- the image at that path is not the one the preview
       depicts any more, so it has no devPreview now. MW uses it to queue a rebuild for an
       edited image, which would otherwise show undeveloped outside Develop until
       something else asked for one. Called on whatever thread dropped the entry (a
       decoder thread for get(), a pool thread for sweep()) and never under the cache
       mutex. Set once at startup. */
    using DroppedHook = std::function<void(const QString &path)>;
    void setDroppedHook(DroppedHook hook);

    /* Called with the path whenever put(), removeEntry() or onDeleted() has changed
       whether that image has a preview -- AFTER the change is committed, never under
       the cache mutex, on whatever thread made it (put() usually runs on a writer or
       pool thread). The thumbnail cache badge (Datamodel/devpreviewready.h) only
       re-probes a row when it is painted, so without a nudge a put landing after the
       probe left the badge red until something happened to repaint that cell. MW uses
       it to repaint the row. Set once at startup. */
    using ChangedHook = std::function<void(const QString &path)>;
    void setChangedHook(ChangedHook hook);

    /* Bumped by every change to which images have a preview, or to which recipe one
       depicts: put, removal (including the stamp-check drop in get and sweep), eviction,
       move, clear. Bumped UNDER the mutex, so a contains() made after reading a value
       sees at least that state. The thumbnail cache badge memo (Datamodel/
       devpreviewready.h) re-probes an answer taken under an older value. */
    quint64 generation() const { return gen.load(std::memory_order_acquire); }

    /* Drop everything, on disk and in memory (the preferences "Clear preview cache"). */
    void clear();

    /* Demote entries whose source file is gone, skipping unmounted volumes. Safe to call
       off the GUI thread. Returns the number of entries demoted. */
    int sweep();

    /*  Delete cache files with no index entry, and drop index entries with no file.

        Run ONCE PER SESSION off the GUI thread, immediately after sweep(), from the
        latched block in MW::folderChangeCompleted. It is the only collector of strays,
        and strays are invisible to the byte cap because that sums the table -- so
        without this pass a corrupt index (CacheDb::moveAside starts a fresh one) strands
        the whole payload folder on disk permanently. Safe to call concurrently with
        put()/get(): every deletion is re-checked under the lock. */
    void reconcile();

    /*  What the last sweep() and reconcile() of this session did, for the diagnostics
        report. Zero before they have run. */
    int lastReaped() const;       // demoted rows collected after the grace period
    int lastStrays() const;       // payload files with no row
    int lastLostRows() const;     // rows with no payload

    /* Open the index (normally lazy, on first use). */
    void load();
    /* Fold the write-ahead log back into the database. Every mutation is already
       committed when it happens, so this is housekeeping, not a save -- the name is kept
       because MW::closeEvent and the sweep call it. */
    void save();

    qint64 totalBytes() const;
    int count() const;

    /* One row per folder that has cached devPreviews, for the Develop diagnostics
       report. live counts entries whose source image was present at the last sweep;
       the difference is images that are gone or on an unmounted volume. */
    struct FolderStat {
        QString folder;
        int count = 0;
        int live = 0;
        qint64 bytes = 0;
        /* Is the volume this folder is on mounted right now? A row on an ejected card is
           left untouched by the sweep, so it still reads live -- this is the only thing
           that tells the two apart. */
        bool mounted = true;
    };
    QList<FolderStat> folderStats() const;

private:
    DevPreviewCache() = default;
    Q_DISABLE_COPY(DevPreviewCache)

    /* One row of the devpreview table, as the code here wants it. */
    struct Entry {
        quint64 id = 0;         // names the file on disk: <id in hex>.jpg
        QByteArray blobHash;    // recipe this preview was rendered from
        qint64 bytes = 0;
        qint64 lastUsed = 0;    // seconds since epoch
        bool live = true;       // false => source file was missing at the last sweep
        /* Mount point, so the sweep can tell "gone" from "ejected". */
        QString volRoot;
        /* Identity of the source image when the preview was made -- see STALENESS above.
           Zero means NOT RECORDED: a row imported from the JSON index that predates it.
           Those are grandfathered rather than discarded -- re-rendering a quarter of a
           million previews to close a rare window is the worse trade -- and the first
           sweep stamps them. */
        qint64 srcSize = 0;
        qint64 srcMtime = 0;    // seconds since epoch
    };

    /* The index is opened lazily, on first use, rather than by an explicit init call from
       MW. An init call is a thing a future caller can forget, and forgetting it is silent
       and expensive: the cache reads as empty (so every prior-session preview misses) and
       nextId restarts at 1, so new entries OVERWRITE unrelated cache files. */
    void ensureLoadedLocked();
    /* The calling thread's connection, after ensureLoadedLocked. May be closed -- every
       caller checks isOpen() and degrades to "no cache". */
    QSqlDatabase dbLocked();
    /* One-time import of the JSON index this class used to keep, on the first open of a
       database that does not have one yet. */
    void migrateJsonIndexLocked(QSqlDatabase &db);

    QString dirLocked() const;
    QString filePathLocked(quint64 id) const;
    /* Takes the NORMALISED key (Cache/pathkey.h), not a path. */
    QStringList versionKeysLocked(QSqlDatabase &db, const QString &srcKey);
    void removeLocked(QSqlDatabase &db, const QString &key);
    void evictLocked(QSqlDatabase &db);
    static QString volumeRootOf(const QString &path);
    static bool volumeMounted(const QString &volRoot);

    mutable QMutex mutex;
    QString dir;
    /* Re-derived from MAX(id) when the table is opened, so it can never restart at 1 and
       clobber the file belonging to another image. */
    quint64 nextId = 1;
    /* Running SUM(bytes), kept in memory so the cap can be tested on every put without a
       query. Re-derived on open. */
    qint64 bytes = 0;
    qint64 capBytes = 20LL * 1024 * 1024 * 1024;  // 20 GB; see G::devPreviewCacheMaxBytes
    bool loaded = false;
    DroppedHook droppedHook;        // guarded by mutex; copied out before calling
    ChangedHook changedHook;        // guarded by mutex; copied out before calling
    std::atomic<quint64> gen{0};    // see generation(); bumped under mutex
    void bumpLocked() { gen.fetch_add(1, std::memory_order_acq_rel); }

    /*  What the last housekeeping pass of this session actually did, for the diagnostics
        report -- the only place a user can see that the orphan layers are working.
        Atomic rather than mutex-guarded: they are written by the sweep on a pool thread
        and read by the report on the GUI thread, and neither is worth taking the cache
        mutex for. */
    QAtomicInt lastReapedCount = 0;
    QAtomicInt lastStrayCount = 0;
    QAtomicInt lastLostRowCount = 0;
};

#endif // DEVPREVIEWCACHE_H
