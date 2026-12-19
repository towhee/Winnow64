#ifndef DATAMODEL_H
#define DATAMODEL_H

#include <QtWidgets>
#include <QMessageBox>
#include <QWaitCondition>           // req'd for removeFolder process
#include <QElapsedTimer>
#include <atomic>
#include "Metadata/metadata.h"
#include "Datamodel/rowwatch.h"
#include "Datamodel/filters.h"
#include "Datamodel/modelsync.h"
#include "Datamodel/imagerow.h"
#include "Datamodel/iconstore.h"
#include "Datamodel/rowscratch.h"
#include "Datamodel/filterpredicate.h"
#include "Datamodel/rowselection.h"
#include "Cache/framedecoder.h"
#include "Cache/catalog.h"
#include "selectionorpicksdlg.h"
#include "Log/issue.h"
#include "Utilities/versionkey.h"
#include "Metadata/stacks.h"

#include <QAbstractItemModelTester>

namespace DirListing { struct Entry; }

/*
    WHAT SET OF IMAGES THE MODEL IS SHOWING, as ONE description.

    Winnow fills the model two ways -- a folder (or a folder tree) picked in the
    Folders/Bookmarks panel, and a catalog search picked in the Filter dock -- and until
    now those were two functions with two call sites and nothing that named the thing
    they have in common. They ARE the same thing: a predicate over the catalogue of
    images, differing only in whether the filesystem is also walked to reconcile what
    the index believes against what is actually on disk.

    A folder scope is the query with a folder/subtree predicate PLUS that reconcile; a
    catalog scope is the same query without it. Holding it as one struct is what lets
    the model answer "what am I showing" -- which is what a reload, a refresh and the
    reconcile write-back all need, and none of them could ask before.

    paths IS CARRIED RATHER THAN RE-RESOLVED for catalog scope. The Filter dock has
    already run the search (it shows the count), so resolving the query a second time
    here would be a second pass over the index for an answer we were handed.
*/
class DevPreviewReady;

struct ScopeRequest
{
    G::Scope scope = G::Scope::Folders;

    /* What defines the set. For folder scope, query.folder is the folder and recurse
       says whether its subtree is included; for catalog scope it is what the user
       asked the Filter dock for. */
    CatalogQuery query;

    /* Catalog scope only: the result set the dock resolved. paths is the older shape,
       still used by the separate Catalog panel; rows is what the Filter dock supplies --
       the same images with everything a datamodel row displays already attached, so the
       fill opens no files. When rows is non-empty it is the set and paths is ignored. */
    QStringList paths;
    QVector<CatalogRow> rows;

    /* Folder scope only. subDirs is the pre-walked subtree (Utilities::subFolderTree),
       consumed rather than re-walked. */
    bool recurse = false;
    G::FolderOp op = G::FolderOp::Add;
    QStringList subDirs;

    /* Add to what is loaded rather than replacing it. */
    bool append = false;

    /* Walk the filesystem to reconcile the set. True for folder scope, where the
       directory listing IS the truth; false for a search result, which is a list of
       files from many folders with no directory to enumerate. */
    bool reconcile = true;

    /*  THE ROWS CAME FROM THE INDEX (addCatalogRows), so every row is already MetaLoaded
        and nothing needs committing. Said explicitly by a scope restored from the library
        snapshot, which has no rows vector to say it with; isHydrated() is the one test. */
    bool hydrated = false;
    bool isHydrated() const
    {
        return scope == G::Scope::Catalog && (hydrated || !rows.isEmpty());
    }
};

class SortFilter : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    SortFilter(QObject *parent, Filters *filters, bool &combineRawJpg);
    bool isFinished();
    bool isSuspended();
    bool &combineRawJpg;

    /* Single guard for every sort path (sortThumbs, QTableView::setSortingEnabled, header
       clicks, workspace restore): a persisted/stale sort column can be out of range
       (>= G::TotalColumns, the sentinel past the last real column). Sorting by a phantom
       column silently reverses the model in descending order; treat invalid as -1 (no sort,
       source order). See the column-88 trace. */
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;
    /*  True when an active filter category reads this column -- in the predicate the
        proxy was last FILTERED with (mAppliedPredicate), or in the tree as it stands now
        (a pending coalesced compile is flushed first). GUI thread. */
    bool filterReadsColumn(int column);

    /*  VERSIONS (virtual copies) COLLAPSE. A version row is hidden while its group is
        collapsed and no filter is active; with a filter set every row is judged on its
        own values. Groups start collapsed. These only record the state -- the caller
        re-filters (MW::setVersionsExpanded / MW::setShowAllVersions go through
        MW::filterChange, which also re-publishes the proxy snapshot). Keyed by the
        MASTER's key. */
    void setShowAllVersions(bool show) { mShowAllVersions = show; }
    bool showAllVersions() const { return mShowAllVersions; }
    void setVersionsExpanded(const QString &masterKey, bool expanded);
    bool versionsExpanded(const QString &masterKey) const;
    void clearVersionsExpanded() { mExpandedVersions.clear(); }
    QStringList expandedVersions() const { return mExpandedVersions.values(); }
    /*  STACKS COLLAPSE (Metadata/stacks.h). A collapsed stack shows only its TOP image
        (and the top's versions, by the versions rule); the other members are hidden,
        under a filter too while the top is shown -- the versions rule again. Stacks
        start expanded. Keyed by stack id; like the versions state this only records,
        and the caller re-filters (MW::setStacksCollapsed). */
    void setStackCollapsed(const QString &id, bool collapsed);
    bool stackCollapsed(const QString &id) const { return mCollapsedStacks.contains(id); }
    QStringList collapsedStacks() const { return mCollapsedStacks.values(); }
    /*  MASTERS ONLY hides every version row outright -- filter or not, group open or
        not -- and BuildFilters leaves them out of the unfiltered counts too. The
        Module dock's Masters | All (MW::setVersionMastersOnly). */
    void setMastersOnly(bool on) { mMastersOnly = on; }
    bool mastersOnly() const { return mMastersOnly; }

    /*  Would this source row be shown if the category on ignoreColumn were unchecked?
        What the Map module draws while its own pin is filtering: every pin the OTHER
        filters admit, so the next one can be clicked. GUI thread. */
    bool acceptsRowIgnoring(int sourceRow, int ignoreColumn) const;

    /*  The compiled filters as they stand (see the private section below). Flush a
        pending compile first when the answer must match the tree. */
    FilterPredicatePtr filterPredicate() const;

public slots:
    void filterChange(QString src = "");
    void suspend(bool suspendFiltering, QString src = "");

    /*  Recompile the Filters tree into the plain form filterAcceptsRow reads
        (Datamodel/filterpredicate.h). GUI THREAD ONLY -- it walks the widget.
        Driven by the tree's own change signals rather than by a list of call
        sites, so a path that checks an item, or that adds one as metadata
        arrives, cannot forget to do it. */
    void compileFilters();
    /*  Compile ONCE for a burst of tree mutations. BuildFilters adds items and updates
        counts thousands of times during a rebuild, and every one of those signals used to
        recompile the whole tree -- O(items) work per item, which at 43,000 rows blocked
        the GUI for a measured 56 seconds. Coalescing is what the old comment here
        wrongly believed suspension already did. */
    void scheduleCompileFilters();
    /*  Compile now if a coalesced compile is pending. Called by anything that is about to
        FILTER, so a deferred compile can never leave the predicate a turn behind the
        tree the user just clicked. */
    void flushPendingCompile();
    /*  Keep the predicate compiled now until released. For the window in which the tree
        has been cleared for a rebuild and the user's checks are saved, waiting for the
        restore (MW::applyModelChange): a re-filter there must test rows against the
        checks the user has, not against an empty tree. Release recompiles. */
    void holdPredicate(bool hold, const QString &src = "");
    bool isPredicateHeld() const { return mHoldPredicate; }

private slots:

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool acceptsRow(int sourceRow, const QModelIndex &sourceParent,
                    int ignoreColumn) const;
    /*  Qt's own comparison on keys taken in ONE pass, while a sort WE started is
        running; Qt's base lessThan otherwise. See the definition. */
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;



signals:

private:
    Filters *filters;
    mutable bool finished;
    bool mShowAllVersions = false;
    bool mMastersOnly = false;
    QSet<QString> mExpandedVersions;        // master keys whose versions are shown
    bool isCollapsedVersion(int sourceRow, const QModelIndex &sourceParent) const;
    QSet<QString> mCollapsedStacks;         // stack ids showing only their top
    /*  A row hidden by its collapsed stack: in one, and not the top's file. topRow, when
        given, receives the stack's top datamodel row. */
    bool isCollapsedStackMember(int sourceRow, const QModelIndex &sourceParent,
                                int *topRow = nullptr) const;
    bool compilePending = false;
    bool mHoldPredicate = false;
    std::atomic<bool> suspendFiltering;

    /*  The compiled filters, published as a shared_ptr<const> exactly as
        ProxySnapshot is in modelsync.h: filterAcceptsRow takes its own
        reference and evaluates that, so the GUI thread can swap in a rebuilt
        predicate without pulling items out from under a row being tested.
        filterPredicate() itself is public (BuildFilters' faceted counts). */
    mutable QMutex mPredicateMutex;
    FilterPredicatePtr mPredicate;
    /*  The predicate the last filterChange invalidated with: what the visible rows were
        actually chosen by. mPredicate can move on without a refilter (a category rebuild
        that drops a checked item recompiles it), so "does the filter read this column"
        has to ask this one too. GUI thread only. */
    FilterPredicatePtr mAppliedPredicate;

    /*  The sort column's value for every DATAMODEL row, valid only inside a
        SortKeyScope (datamodel.cpp) on the GUI thread. */
    friend struct SortKeyScope;
    void prepareSortKeys(int column);
    void clearSortKeys();
    /*  --perfprobe only: after a keyed sort, check every adjacent pair of proxy rows with
        Qt's base lessThan (through data(), the pre-key path) and print the number out of
        order. The keyed comparison is only correct if this stays 0. */
    void verifySortOrder(const QString &src);
    QVector<QVariant> mSortKeys;
    /*  STACKS SORT TOGETHER (lessThan). A stacked row is compared as its stack's TOP row
        (DataModel::stackTopRow), then by its position in the stack; any other row is its
        own group at position 0. Inside a SortKeyScope these hold every datamodel row's
        group and position (empty when nothing is stacked); outside it stackGroupOf asks
        the datamodel. */
    QVector<int> mStackGroup;
    QVector<int> mStackPos;
    bool mStackGroupsValid = false;
    void prepareStackGroups();
    bool hasStackGroups() const;
    void stackGroupOf(int row, int &group, int &pos) const;
    int mSortKeyColumn = -1;
    bool mSortKeysValid = false;
    /*  SORT RANKS (see winnowSortRanks): used in place of the keys when the key set
        allows it, and CACHED across sorts -- a filter change re-sorts the same column's
        same values, so the ranks from the last one still hold until that column is
        written (RowStore::fieldGeneration) or the sort settings change. */
    QVector<int> mRanks;
    bool mRanksActive = false;
    int mRankColumn = -1;
    int mRankRole = -1;
    Qt::CaseSensitivity mRankCs = Qt::CaseSensitive;
    bool mRankLocale = false;
    quint64 mRankGen = 0;
};

class DataModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    DataModel(QObject *parent,
              Metadata *metadata,
              Filters *filters,
              bool &combineRawJpg);

    /*  QAbstractTableModel, not QStandardItemModel. The stores hold every value
        and every role now, so the only thing the base class still provided was
        a QList<QStandardItem*> of rowCount x 93 -- 744 bytes of mostly null
        pointers per row, 186 MB at 250,000 rows, which is MORE than the whole
        packed row store. G::dataModelColumns is unchanged and so is every
        caller: they address the model through index()/data()/setData(), which
        is why this could be left until last. */
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    bool insertRows(int row, int count, const QModelIndex &parent = QModelIndex()) override;
    bool removeRows(int row, int count, const QModelIndex &parent = QModelIndex()) override;

    /*  Empty the model. QStandardItemModel::clear() also DISCARDED the header
        items, which is why every caller followed it with setModelProperties();
        this keeps that contract -- the headers are rebuilt by the same call --
        so the call sites do not change. */
    void clear();

    void setModelProperties();
    bool readMetadataForItem(int row, int instance);
    bool refreshMetadataForItem(int sfRow, int instance);
    qint64 rowBytesUsed(int dmRow);
    void sampleRowBytesUsed(int dmRow);

    /*  THREAD-SAFE VIEWS OF THE MODEL for ImageCache and MetaRead -- see
        Datamodel/modelsync.h. Both are safe to call from any thread; each hands
        back a shared_ptr the caller should hold for the duration of its work
        rather than re-fetching per row.

        rowSync() is LIVE per-row state (metadata status, cache size estimate),
        maintained in the setData override. proxySnapshot() is the proxy's order
        and identity, rebuilt on the GUI thread whenever rows are inserted or
        removed or the proxy is re-sorted or re-filtered. */
    /*  THE PACKED ROW STORE (Datamodel/imagerow.h). Reached only through
        data()/setData(): it is now the ONLY copy of the covered columns -- the
        item writes and the verifyRowStore() shadow comparison that proved them
        are both retired. See "The Row Store" in Documentation.txt. */
    RowStore rowStore;

    /*  COLLECTION MEMBERSHIP, for G::CollectionsColumn: row key (a path, or a version's
        path + "/#v" + id) -> the ids (as text) of the collections it is in, directly or through a child
        collection. Not in the row store -- see the
        column's note in global.h. Replaced whole by MW::refreshCollectionMembership
        whenever a membership changes; read by data() under the lock, so a reader on
        another thread never sees it half-swapped. */
    void setCollectionMembership(const QHash<QString, QStringList> &byPath);
    bool hasCollectionMembership() const;
    /*  The row keys in any of these collections, directly or through a child
        collection (ids as text). */
    QStringList keysInCollections(const QStringList &ids) const;
    mutable QReadWriteLock collectionLock;
    QHash<QString, QStringList> collectionIdsByPath;

    /*  THE MAP PIN, for G::MapPinColumn: the KEYS (G::KeyRole -- a version is its own
        row) of the images in the pin last clicked in the Map module. Session-only and
        replaced whole by MW::applyMapPinFilter; read by data() under the lock, as the
        collection table is. */
    void setMapPinKeys(const QSet<QString> &keys);
    QSet<QString> mapPinKeySet() const;
    mutable QReadWriteLock mapPinLock;
    QSet<QString> mapPinKeys;

    /*  Which rows have a current devPreview, for the thumbnail cache badge. A lazy memo
        of DevPreviewCache filled for the rows that are painted; GUI thread only. See
        Datamodel/devpreviewready.h. */
    DevPreviewReady *devPreviewReady = nullptr;

    /*  PLACE MEMBERSHIP, for G::PlacesColumn: source path -> the ids (as text) of the
        places the image was taken inside. Worked out from each row's GPS coordinates by
        MW::refreshPlaceMembership and replaced whole; read by data() under the lock, as
        the collection table is. */
    bool setPlaceMembership(const QHash<QString, QStringList> &byPath);   // changed?
    mutable QReadWriteLock placeLock;
    QHash<QString, QStringList> placeIdsByPath;

    /*  LIBRARY DUPLICATES, for G::DuplicateColumn (Cache/duplicates.h): file path ->
        DuplicateStatus (Duplicate, Okayed). Replaced whole by MW::refreshDuplicateStatus
        and read by data() under the lock, as the place table is. Answered by the row's
        KEY, so a version (whose key is not a file path) is never a duplicate.

        THEY ARE ALSO "Duplicates found". G::CompareColumn is the row-store value the
        Filters category of that name counts (Find Duplicates writes it too): true for a
        red one, "Okayed" for a purple one (its own item in the category), false once it
        is neither -- written only on rows whose status changed, so a Find Duplicates
        result on other rows stands. A row being filled or re-read keeps it
        (libraryCompareValue). Returns whether the table changed; GUI thread. */
    bool setDuplicateStatus(const QHash<QString, int> &byPath);
    /* Set G::CompareColumn again on every loaded Library duplicate, red or okayed
       (after Find Duplicates cleared the column). Returns rows written. */
    int reapplyDuplicateCompare();
    /* What G::CompareColumn holds for this row: true when found (by Find Duplicates)
       or a red Library duplicate, "Okayed" for an okayed one, otherwise false. */
    QVariant libraryCompareValue(int row, bool found) const;
    mutable QReadWriteLock duplicateLock;
    QHash<QString, int> duplicateByPath;

    /*  "SHOW DUPLICATES OF THIS IMAGE", for G::DuplicateTwinsColumn: the keys of the
        selected duplicates and their twins. Session-only and replaced whole by
        MW::showDuplicateTwins, read by data() under the lock -- the map pin's pattern. */
    void setDuplicateTwinKeys(const QSet<QString> &keys);
    QSet<QString> duplicateTwinKeySet() const;
    mutable QReadWriteLock duplicateTwinLock;
    QSet<QString> duplicateTwinKeys;

    /*  BURSTS, for G::BurstColumn / BurstSizeColumn / InBurstColumn: frames taken in
        quick succession by one camera (Utilities/burstgroups.h), worked out over every
        loaded row. COALESCED: any write to a column the answer depends on (Created,
        CaptureKnown, camera make and model, the key) and any insert, removal or reset
        schedules one rebuild; it waits out a load, then writes every row that changed in
        one pass and emits burstsChanged. GUI thread. */
    void scheduleBurstRebuild();
    void rebuildBursts();
    /*  Bursts found by the last rebuild, and the rows in them (Filters tooltips, the
        status of "Select This Burst"). */
    int burstCount() const { return mBurstCount; }
    int burstRowCount() const { return mBurstRows; }

    /*  STACKS (Metadata/stacks.h), for G::StackColumn / StackPosColumn. The index is
        worked out from the rows on demand and rebuilt only when a stack column was
        written or the row count changed (RowStore::fieldGeneration), so it costs a pass
        over the rows once per change, not per call. GUI thread (the sort and the
        delegates); a mutex guards it all the same.

        stackTopRow  the datamodel row of the stack's TOP -- its lowest position among
                     the loaded masters (a version is in its master's stack and never
                     the top) -- or -1 when no loaded image is in that stack.
        stackSize    how many images the stack holds, counted as the grid shows them:
                     versions and the hidden raw of a combined raw+JPG pair are not
                     counted.
        stackCount   stacks with at least one loaded image. */
    int stackTopRow(const QString &id) const;
    int stackSize(const QString &id) const;
    int stackCount() const;
    /*  Put each source file's stack (by its path; invalid = none) on its row and on
        every version row of it, under a signal blocker, then one dataChanged over the
        two stack columns. The caller has written the sidecars, and re-sorts. Returns
        the datamodel rows written. GUI thread. */
    QList<int> setStacks(const QHash<QString, StackRef> &bySource);

    /*  Column headers: the name and the geek flag, one entry per column. See
        setModelProperties. */
    std::vector<QString> mHeaderName;
    std::vector<bool> mHeaderGeek;

    /*  THE ONE ROLE NEITHER STORE HOLDS. DataModel::addIssue keeps a
        QList<QSharedPointer<Issue>> on G::ErrColumn at Qt::UserRole, read back
        by rptIssues. It is not a value and not per-column state, it is a
        diagnostic attached to the few rows whose metadata failed, so it gets a
        sparse hash of its own rather than a general "any role" escape hatch --
        a general one would silently absorb the next role somebody adds instead
        of making them decide where it lives. It is the ONLY uncovered-role
        write to this model; every other setData in the codebase targets a
        different model. */
    QHash<int, QVariant> mIssueLists;      // dm row -> the issue list

    /*  Set by removeFiles: a removal Winnow performed itself is not the anomaly
        removeRows reports as ROWLOSS. */
    bool mExpectedRemoval = false;

    /*  Set when existing rows change index (a removal, or an insert that is not an
        append); ownRowMoves turns it into one instance bump. Documentation 4.4.15. */
    bool mRowsMoved = false;
    void ownRowMoves(const QString &src);

    /*  Thumbnails, keyed by path rather than held on the row -- see
        Datamodel/iconstore.h. Reached through data()/setData() on
        Qt::DecorationRole exactly as before, so no view or delegate changed. */
    IconStore iconStore;

    /*  THE SCRATCH STORE (Datamodel/rowscratch.h) -- the ~24 columns that only
        matter while a decoder or the ImageCache is on that row. Same seam, same
        shadow verification, but keyed by row in a HASH rather than held on
        every row: a row nothing has touched has no entry at all. */
    ScratchStore scratchStore;

    RowSyncPtr rowSync() const;
    ModelView modelView() const;            // snapshot + RowSync together; any thread
    ProxySnapshotPtr proxySnapshot() const;
    void rebuildProxySnapshot();            // GUI thread
    /*  COALESCED, because the signals that ask for it arrive in BURSTS and the rebuild
        is O(rows). One filter change at 43,070 rows emits 348 rowsInserted blocks, and
        rebuilding per block was 348 walks of the whole proxy -- 12.4 ms each, 4.3 s in
        total, which was the entire cost of the invalidate. The snapshot is read only by
        the worker threads (MetaRead, ImageCache), never by GUI code mid-mutation, so it
        only has to be current by the time the event loop turns -- or sooner if a caller
        is about to hand the workers something, which is what flushProxySnapshot is for. */
    void scheduleProxySnapshotRebuild();    // GUI thread
    /*  Rebuild NOW if one is pending. Call before queueing work to a worker thread that
        will read the snapshot -- MW::filterChange does, before MetaRead::initialize. */
    void flushProxySnapshot();              // GUI thread
    void spliceRowSync(int at, int count);   // rows opened (+) or closed (-) at `at`
    void rebuildRowSync();                   // from the row store, after a reset
    void resizeRowSync(int rows);           // GUI thread

    /*  Raw+JPG pair accessors.

        Every pairing role lives on column 0 (G::PathColumn) of the DATAMODEL.
        Reading one off any other column, or off the proxy, silently yields an
        invalid QVariant -- which reads as "not a pair" rather than as an
        error, so the bug is quiet. Go through these rather than calling
        data(G::Dup...Role) directly. */
    int  dupOtherRow(int dmRow) const;      // the paired row, or -1 if none
    bool isDupJpg(int dmRow) const;         // the jpg half of a pair
    bool isDupHiddenRaw(int dmRow) const;   // the raw half, hidden if combined
    QString dupRawType(int dmRow) const;    // "NEF", "ORF" ... else empty
    void clearDataModel();

    /*  THE PARKED LIBRARY. Leaving a settled Library for Folders moves the whole model
        aside instead of discarding it, and coming back moves it in again: one model
        reset rather than the catalog query plus the streamed fill (2.9 s + 3.8 s at
        155,216 rows). See "The Parked Library" in notes/Documentation.txt.

        parkScope is called where the model would otherwise be cleared (MW::reset) and
        leaves it empty; clearDataModel then runs as usual over nothing. restoreScope
        is a fill that has already happened: it ends exactly as finishCatalogFill does,
        with folderChange, so everything MW runs after a Library load runs after it.
        GUI thread, both. */
    struct ParkedScope {
        RowStore rows;
        ScratchStore scratch;
        IconStore icons;
        QHash<int, QVariant> issueLists;
        QHash<QString, ImageMetadata> versionMasters;
        int versionRowCount = 0;
        QHash<QString, int> fPathRow;
        QHash<QString, RawSensorInfo> fPathRawInfo;
        QStringList folderList;
        QSet<QString> folderSet;
        QHash<QString, int> folderImageCount;
        QString firstFolderPathWithImages;
        QHash<QString, QStringList> keywordsAllMemo;
        ScopeRequest scope;
        QString currentKey;
        qint64 bytesUsed = 0;
        qint64 bytesUsedSampleTotal = 0;
        int bytesUsedSampleCount = 0;
        int metadataAttempted = 0, metadataLoaded = 0, iconLoaded = 0;
        int videoRows = 0, iconUnloadable = 0;
    };
    void parkScope();
    bool restoreScope();
    void dropParkedScope();
    bool hasParkedScope() const { return parked != nullptr; }
    int parkedRowCount() const { return parked ? parked->rows.size() : 0; }

    /*  THE LIBRARY SNAPSHOT (Datamodel/librarysnapshot.cpp): a parked Library on disk, so
        the first Library of a session -- the start-up one included -- is restored rather
        than queried and filled. saveLibrarySnapshot writes the parked set if there is
        one, else the loaded model (the caller has checked it is a settled Library).
        readLibrarySnapshot is thread-safe and touches no model: it returns a ParkedScope
        for adoptParkedScope, or null with why, and checks the format, the build that
        wrote it and the index identity -- the change sequence is the caller's. */
    struct LibrarySnapshotMeta {
        qint64 baseSeq = -1;            // Catalog::changeSeq the rows were read at
        QString catalogId;              // Catalog::catalogId of that index
        QStringList resultPaths;        // FilterPanel's result, for its delta re-run
        int totalMatches = 0;
        QString currentKey;
    };
    bool saveLibrarySnapshot(const QString &file, const LibrarySnapshotMeta &meta,
                             QString *why = nullptr);
    static std::unique_ptr<ParkedScope> readLibrarySnapshot(const QString &file,
                                                            LibrarySnapshotMeta &meta,
                                                            QString *why = nullptr);
    void adoptParkedScope(std::unique_ptr<ParkedScope> p) { parked = std::move(p); }
    /*  The build a snapshot must come from: this process's executable as LAUNCHED
        (pinned on first call; MW's constructor makes that call). */
    static QString librarySnapshotFingerprint();
    /*  src names the caller for the ingest probe's instance-bump tally: a bump
        invalidates every in-flight decode and reader task, so during a cull it matters
        which action is spending them. Diagnostic only. */
    void newInstance(const QString &src = QString());
    /*  A worker result addressed by row AND key: the row if it still holds the key,
        else wherever the key is now, else -1 (the row left the model). An empty key
        trusts the row. Any thread (RowStore and fPathRow are locked). 4.4.15. */
    int rowForKey(int dmRowHint, const QString &key);
    bool sourceModified(QStringList &added, QStringList &removed, QStringList&modified);
    bool isQueueEmpty();
    bool contains(QString &path);
    void find(QString text);
    ImageMetadata imMetadata(QString fPath, bool updateInMetadata = false);

    /* Every fully-read row as plain values, for Cache/catalog.h.

       Read on the GUI thread and handed to a pool thread to insert, because the model is
       not thread-safe. Rows whose metadata has not finished loading are skipped: a
       half-read row would be catalogued with empty keywords and then look FRESH to the
       next commit, so the image would stay wrong until its file changed. */
    QVector<CatalogRow> catalogRows() const;

    /*  THE PATHS THIS MODEL HOLDS, GROUPED BY THE FOLDER THEY CAME FROM -- the other
        half of the catalog write-back. catalogRows() says what is here; this says what
        is NOT, by handing Catalog::reconcileFolder a complete listing of each folder to
        compare its live rows against. GUI thread only (it walks the model); the result
        is plain values and travels to the pool. */
    QHash<QString, QSet<QString>> folderPathSets() const;
    /* One row for the catalog; false when it must not be catalogued. Shared by
       the bulk capture and the edit write-back so the two cannot drift. */
    bool catalogRowFor(int row, CatalogRow &r) const;
    bool isAnyPick();
    int pickCount();
    void clearPicks();
    void remove(QString fPath);
    void removeFiles(const QStringList &paths);
    /*  THE ON-THE-FLY INSERT. Inserts every path not already in the model at its sorted
        position (sortKey, the order a load uses), then rebuilds fPathRow ONCE and
        re-derives the load counts and the current index. Returns the source rows of the
        rows it inserted. MW::applyModelChange is the only caller that should use it from
        the GUI: it owns the ordering around it (instance bump, metadata load, proxy,
        filters). insert() is a one-path wrapper. */
    QList<int> insertFiles(const QStringList &paths);
    int insert(QString fPath);

    /*  VERSIONS (virtual copies). A version row's key is path + "/#v" + id
        (Utilities/versionkey.h); it has no file of its own, so its values come from its
        MASTER's metadata -- captured in addMetadataForItem when the master's sidecar is
        read -- with the version's own name, rating, label, pick and develop state laid
        over it. See "Versions (Virtual Copies)" in notes/Documentation.txt.

        versionRowChanges: the version rows the model must gain (a master lists a
        version the model lacks) and lose (a version row its master no longer lists).
        MW::reconcileVersionRows applies both through applyModelChange -- never
        mid-load, when row numbers are in flight.
        fillVersionRow: write a version row's values. false if its master's metadata
        has not been captured or no longer lists the version.
        versionKeysOf: the version keys a master's sidecar lists, in id order.
        versionRowKeys: the keys of the version rows the model holds, from the path hash
        rather than a walk of the rows. */
    void versionRowChanges(QStringList &add, QStringList &remove) const;
    QStringList versionRowKeys() const;
    bool fillVersionRow(int row);
    /*  A version's recipe was just saved (DevelopProperties -> MW::devPreviewUpdated):
        bring the captured summary in line so a later refill does not revert the row's
        develop badge and devPreview key. Other per-version fields change through a
        re-read of the master's sidecar. */
    void noteVersionDevelop(const QString &versionKey, bool developed,
                            const QString &devPreviewKey,
                            float cropFx = 1.0f, float cropFy = 1.0f);
    /*  WRITE THE CROPPED COLUMNS (G::CroppedDimensionsColumn, CroppedAspectRatioColumn)
        from the file's dimensions and orientation and the develop geometry's factors
        (ImageMetadata::cropFx). Both are the image AS DISPLAYED: oriented, then
        cropped/straightened/warped. known = false (a developed row whose recipe was not
        read) or no dimensions leaves both blank. Signals nothing: callers batch. */
    void setCroppedGeometry(int row, int width, int height, int orientation,
                            float cropFx, float cropFy, bool known = true);
    /*  The same for a version's rating, label and pick, once MW::writeVersionValues has
        written them to the record. */
    void noteVersionValues(const QString &versionKey, int rating, const QString &label,
                           const QString &pick);
    /*  SHARED FIELDS. Title, creator, copyright, email, url, keywords and orientation
        belong to the FILE, so every row of a group shows the master's. After a writer has changed
        them on the master's row (and written the file), this copies them onto its
        version rows and into the captured master metadata, so a later refill keeps them.
        No-op for an image without versions. */
    void syncSharedToVersions(const QString &masterKey);
    /*  The Metadata panel's Created* edit: the capture date, with Year, Month and Day,
        on this row and its versions. See the definition. */
    void setCreatedDate(int dmRow, const QDateTime &dt);
    /*  The master's FILE was renamed in place (the Rename dialog): its version rows'
        keys are the old path + "/#v" + id, so re-key them onto the new path -- row key,
        fPathRow, name, captured metadata, collapse state. Returns (old, new) key pairs
        for the caller to carry through the key-keyed caches it owns (ImageCache).
        The versions themselves need nothing: they ride in the renamed sidecar. */
    QList<QPair<QString, QString>> rekeyVersions(const QString &oldMaster,
                                                 const QString &newMaster);
    QStringList versionKeysOf(const QString &masterKey) const;
    int versionRowCount() const { return mVersionRowCount; }
    /*  Reconcile with the disk: insert files added to a loaded folder, drop rows whose
        file is gone, and reset modified rows to MetaNotAttempted. Returns the paths that
        need their metadata (re)loaded -- the added and the modified. In Catalog scope
        only modifications are taken: the set is a query result, not a folder listing,
        and its rows may be deliberately offline (see sourceModified). */
    QStringList refresh();
    /*  The key the model is ordered by: the lower-cased path, with the jpg/jpeg of a
        raw+jpg pair rewritten to sort after its raw when combineRawJpg is on. The ONE
        definition, shared by the folder load, the catalog fill and insertFiles. */
    static QString sortKey(const QString &path, bool combineRawJpg);
    /*  Structural self-check after a mutation: fPathRow has one entry per row, no empty
        key, and every row's path maps back to that row; the running load counts match a
        full recount. Reports a MODELINTEGRITY warning + G::issue on a failure and
        returns false. Cheap (one pass), so it runs after every on-the-fly mutation. */
    bool verifyIntegrity(const QString &src);
    /*  ROW KEYS, NOT FILE PATHS. A row is found by its key (G::KeyRole): the file
        path for a master, path + "/#v" + id for a version (Utilities/versionkey.h).
        Pass a key; a source path finds only the master. File I/O must use the
        source path (G::SourcePathRole, currentSourcePath()). */
    QModelIndex indexFromKey(QString key);
    QModelIndex proxyIndexFromKey(QString key);
    QModelIndex proxyIndexFromModelIndex(QModelIndex dmIdx);
    int proxyRowFromModelRow(int dmRow);
    int modelRowFromProxyRow(int sfRow);
    QModelIndex modelIndexFromProxyIndex(QModelIndex sfIdx);
    int nearestProxyRowFromDmRow(int dmRow);
    QString diagnostics();
    QString diagnosticsForCurrentRow();
    QString diagnosticsAllRows();
    QString reportHealthChecks();
    void getDiagnosticsForRow(int row, QTextStream& rpt);
    bool updateFileData(QFileInfo fileInfo);
    bool metadataLoaded(int dmRow);
    bool isDimensions(int sfRow);
    bool subFolderImagesLoaded = true;
    bool isMetadataAttempted(int sfRow);
    bool isMetadataLoaded(int sfRow);
    bool isAllMetadataLoaded();         // O(1): every row loaded successfully
    bool metaReadHadFailure();          // O(1): some row attempted but not loaded
    QList<int> failedMetadataRows();    // rows with MetaFailed status (reporting)
    int iconCount();
    void clearIconsOutsideChunkRange(int instance);
    /*  Drop the thumbnails of rows the current filter HIDES, when more are held than the
        retention bound allows. clearIconsOutsideChunkRange walks PROXY rows only, so a
        filtered-out row's icon was never considered: 18,090 held against a 10,000 bound
        after one filter at 148,567 rows. GUI thread, after the proxy snapshot is current
        (MW::filterChange). */
    void evictHiddenIcons();
    bool iconLoaded(int sfRow, int instance);
    bool isIconRangeLoaded();
    void setIconRange(int sfRow);
    void setChunkSize(int chunkSize);
    /* The user's ceiling on icons held at once; rowCount() when unlimited. */
    int maxIconChunkOrAll() const;
    void resolveIconChunkSize();        // Layer 1: brute-force small folders, JIT window for large
    double avgIconMB();                 // measured per-icon footprint, else worst-case estimate
    int    iconBudgetCount();           // icons that fit the thumbnail memory budget
    int    iconChunkFloor();            // hard minimum window (3x visible) — overrides budget
    int    memoryPressureLevel();       // 0 normal / 1 warn / 2 critical, from availableMemoryMB
    void   applyIconCachePressure();    // Layer 3: shrink-only pressure valve with hysteresis
    bool isPath(QString fPath);
    /* Is folderPath one of the folders currently loaded? The single definition of that
       test: folderSet answers the common case in O(1), and a cleaned comparison catches
       the same folder spelled differently (trailing slash, "..", double separator). */
    bool isFolderLoaded(const QString &folderPath) const;
    void rebuildRowFromPathHash();
    int nextPick();
    int prevPick();
    int nearestPick();
    bool getSelectionOrPicks(QStringList &list);
    bool isSelected(int row);
    void saveSelection();
    void restoreSelection();
    int recurseImageCount(QString &parentFolder);

    void removeFolder(const QString &folderPath);

    QMutex dmMutex;
    mutable QReadWriteLock fPathRowLock;    // mutable: const readers (versionRowKeys) lock it
    QReadWriteLock fPathRawInfoLock;

    bool isProcessingFolders = false;

    SortFilter *sf;
    QItemSelectionModel *selectionModel;
    // all folders in the datamodel.  folderSet mirrors folderList for O(1)
    // membership tests (folderList preserves insertion order).
    QStringList folderList;
    /*  Bumped at every folderList mutation, so a caller can cache an answer derived
        from the list (MW::isPreviewCacheFolderLoaded) instead of re-walking thousands of
        folders per selection. Atomic: addFolder writes the list under dmMutex, and is not
        guaranteed to be on the GUI thread that reads this. */
    std::atomic<quint64> folderListGen{0};
    QSet<QString> folderSet;
    QHash<QString, int> folderImageCount;
    QDir::SortFlags thumbsSortFlags;

    // fPathRow hash and methods for concurrent access
    QHash<QString, int> fPathRow;
    bool fPathRowContains(const QString &path);
    int  fPathRowValue(const QString &path);
    void fPathRowSet(const QString &path, const int row);
    void fPathRowRemove(const QString &path);
    void fPathRowClear();
    QStringList fPathRowKeys();         // snapshot under the read lock

    /* RAW sensor unpack info keyed by fPath, populated during metadata read for raw files.
       Lets the RAW decode path (ImageDecoder, cache mode) obtain RawSensorInfo without
       re-walking the file. Only raw files are stored, so this stays small. Concurrent: written
       from Reader/MetaRead threads via addMetadataForItem, read from decoder threads. */
    QHash<QString, RawSensorInfo> fPathRawInfo;
    bool fPathRawInfoGet(const QString &path, RawSensorInfo &info);
    void fPathRawInfoSet(const QString &path, const RawSensorInfo &info);
    void fPathRawInfoClear();

    // track large recursive subfolder trees
    quint32 subFolderTreeCount = 0;
    quint32 subFolderTreeCounter = 0;

    // current status
    // int instance = 0;                   // each new load of DataModel increments the instance
    std::atomic<int> instance;

    /* Backpressure counter for queued Reader → DataModel events.
       Reader increments before each emit of addToDatamodel/setIcon1/setIcon
       (Cache/reader.cpp). DataModel decrements at the end of the matching
       slot (addMetadataForItem, setIcon1, setIcon, setIconFromVideoFrame).
       MetaRead::dispatch reads it to gate further reader dispatches when
       the GUI thread is falling behind, avoiding unbounded queue growth
       on folders that produce events faster than they can be consumed. */
    std::atomic<int> queuedReaderEvents{0};

    /* Running counts maintained in DataModel::setData so the "is the load
       complete?" checks are O(1) instead of O(rows) per row. Previously
       addMetadataForItem rescanned every row (O(N²) over a folder load) and
       setIcon1 rescanned the whole icon chunk on every icon — the dominant
       GUI-thread cost on large folders. Reset in clearDataModel(), recomputed
       by recountLoadFlags() after structural row removals. */
    std::atomic<int> metadataAttemptedCount{0};
    std::atomic<int> metadataLoadedCount{0};
    std::atomic<int> iconLoadedCount{0};
    std::atomic<int> videoRowCount{0};
    /*  ROWS THAT CAN NEVER CARRY AN ICON, for the same reason videoRowCount exists: the
        icon chunk is "complete" when every row in it is loaded OR cannot be. A catalog
        scope can hold rows whose file is on an unplugged drive or gone (see
        Catalog::Availability), and counting those as outstanding made G::iconChunkLoaded
        permanently false -- which put MetaRead into a redo loop that re-dispatched
        readers across 43,000 rows five times per arm and blocked the GUI for a measured
        31 seconds. Maintained on AvailabilityColumn writes in setData and resynced by
        recountLoadFlags, exactly as the other four are. */
    std::atomic<int> iconUnloadableCount{0};

public:
    /*  ONE dataChanged PER VISIBLE ROW PER EVENT-LOOP TURN, instead of one per write.

        The visible-row throttle answers "does this row need repainting"; this answers
        "how often". A row being filled gets a burst of writes -- decoration, icon-loaded,
        status, reading-flag, aspect ratio -- and each one used to be its own notification.
        With 11 rows visible that was 209 notifications, and on macOS each one makes
        QAbstractItemView rebuild the whole accessibility element array: ~27 ms apiece over
        43,000 rows, which is the 5.6 s that survived every other fix.

        Collecting the rows and emitting once on the next turn of the event loop cannot
        lose an update -- the values are already in the model, and the view reads them when
        it paints. */
    void scheduleVisibleEmit(int dmRow);
private:
    void flushVisibleEmits();
    void splicePendingEmitRows(int row, int removed, int inserted);
    QSet<int> pendingEmitRows;
    bool pendingEmitScheduled = false;
    /*  The deferral for a visible-row repaint. NOT zero -- see scheduleVisibleEmit. */
    static constexpr int kVisibleEmitDeferMs = 20;
public:
    /*  "TELL ME WHEN THIS ROW'S METADATA LANDS" -- the one wake path from the model to a
        worker that is waiting on a row (Documentation 4.4.10).

        A worker that finds a row not yet loaded calls watchRowLoaded(key) from its own
        thread, then reads the row's RowSync flag once more. The GUI thread, writing the
        row's MetadataStatus, publishes the RowSync flag FIRST and then takes the key from
        the watch set. Datamodel/rowwatch.h spells out why the wake cannot be lost
        between the worker's check and its watch.

        The wake is POSTED: the keys are collected and rowsChanged() is emitted on a
        later turn of the GUI event loop, never inside the function that wrote the row.
        addMetadataForItem runs its whole body under a QSignalBlocker, which swallowed the
        direct rowLoaded() emit this replaces, so a late-arriving current image was never
        decoded. A watch is one-shot: it is removed when it fires. */
    enum RowAspect { AspectMetadata = 0x1 };
    void watchRowLoaded(const QString &key);     // any thread
private:
    void noteRowLoaded(int dmRow);               // GUI, from setData
    void flushRowsChanged();
    RowWatch rowWatch;                           // thread-safe, see rowwatch.h
    QStringList pendingChangedKeys;              // GUI only
    bool rowsChangedScheduled = false;           // GUI only
public:

    QModelIndex instanceParent;         // &index.parent() != &instanceParent means instance clash
    QString firstFolderPathWithImages;
    QString currentKey;                 // row key of the current image (not a file path)
    QString currentSourcePath() const { return VersionKey::sourceOf(currentKey); }
    int currentSfRow;                   // used in caching to check if new image selected
    int currentDmRow;                   // used in caching to check if new image selected
    QModelIndex currentSfIdx;
    QModelIndex currentDmIdx;
    /* An ESTIMATE of the bytes the model is holding, for diagnostics only --
       nothing gates on it. Maintained by sampleRowBytesUsed from a 1-in-64
       exact sample, because the exact walk is ~550 data() calls per row.
       Diagnostics::datamodel measures the whole model when an exact figure is
       wanted. */
    qint64 bytesUsed = 0;
    /*  Worker-thread views (Datamodel/modelsync.h). mSyncMutex guards only the
        two shared_ptr slots -- publishing a replacement, or taking a reference.
        The DATA behind them is either lock-free atomics (RowSyncArray) or
        immutable once published (ProxySnapshot), so no worker ever holds this
        lock while it reads. */
    mutable QMutex mSyncMutex;
    RowSyncPtr mRowSync;
    ProxySnapshotPtr mProxySnapshot;
    /*  Bumped (GUI thread) with every RowSync array that follows a structural change;
        stamped into both it and the next snapshot. See ModelView. */
    quint64 mStructureGen = 0;
    /*  The shared path table and the RowStore path generation it was built for. GUI
        thread (rebuildProxySnapshot). */
    ProxyPathsPtr mProxyPaths;
    quint64 mProxyPathsGen = 0;

    qint64 bytesUsedSampleTotal = 0;    // exact bytes of the sampled rows
    int    bytesUsedSampleCount = 0;    // how many rows were sampled
    int    bytesUsedSampleTick = 0;     // sample every 64th call

    const QStringList raw = {"arw", "cr2", "cr3", "dng","nef", "orf", "raf", "sr2", "rw2"};
    const QStringList jpg = {"jpg", "jpeg"};

    int firstVisibleIcon = 0;
    int lastVisibleIcon = 0;
    int visibleIcons = 0;
    /* Icon-chunk bounds. Written on the GUI thread (setIconRange) and read on the
       metaReadThread (MetaRead::setStartRow) — std::atomic to remove the TSan-
       confirmed data race on these scalars. The pair is a load hint, so a reader
       briefly seeing a half-updated range is benign and self-corrects next update. */
    std::atomic<int> startIconRange{0};
    std::atomic<int> endIconRange{0};
    /*  Read from metaReadThread (setStartRow) and written by the GUI thread's
        chunk-sizing logic, so it is atomic like startIconRange/endIconRange
        beside it. */
    std::atomic<int> iconChunkSize{0};   // max suggested number of icons to cache
    int scrollToIcon = 0;

    /* Layer 2 (measured refinement): running footprint of icons actually loaded this
       folder, accumulated in setIcon1. Used to replace the worst-case per-icon estimate
       with the real average and (one-shot) promote a JIT folder back to brute force when
       the true footprint turns out to fit. Reset per folder in resolveIconChunkSize. */
    std::atomic<qint64> iconBytesSum{0};
    std::atomic<int>    iconSamples{0};

    /* Layer 3 (defensive pressure valve): a GUI-thread timer polls memory pressure and,
       under warn/critical, shrinks the icon window and evicts — never grows. A cooldown
       plus an available-memory high-water mark (hysteresis) gate when the latch relaxes,
       so the cache can't thrash between shrink and re-grow. Only active when
       G::useJitIconCache. See applyIconCachePressure. */
    QTimer *iconPressureTimer = nullptr;
    QElapsedTimer iconPressureClock;
    qint64 iconPressureCooldownUntil = 0;   // ms on iconPressureClock; latch held until then
    bool iconCachePressureLatched = false;  // true while pressure-reduced (blocks growth)
    int  iconPressureLevel = 0;             // last observed level (diagnostics)
    static constexpr int kIconPressurePollMs   = 1000;   // poll cadence
    static constexpr int kIconPressureCooldownMs = 60000; // hold latch ≥60s after pressure
    static constexpr int kIconPressureClearMB  = 2048;   // high-water to relax latch

    bool hasDupRawJpg;
    bool loadingModel = false;          // do not filter while loading datamodel
    /*  HOW MANY ROWS THE SET WILL HOLD, while a streamed fill is still delivering them.
        0 when nothing is streaming. The status bar reports this rather than rowCount()
        during a load, so a catalog of 43,000 says "1 of 43,000" from the first thumbnail
        instead of counting up -- the batching is the loader's business, not something the
        user should have to watch. */
    int expectedRows = 0;
    bool basicFileInfoLoaded = false;   // not used. do not navigate until basic info loaded in datamodel
    bool folderHasMissingEmbeddedThumb;        // jpg/tiff only

    /* can be set from keyPressEvent in MW to terminate if recursive folder scan or
       building filters too long */
    bool abort;

    bool showThumbNailSymbolHelp = true;
    void setShowThumbNailSymbolHelp(bool showHelp);
    bool okManyImagesWarning();

    struct Fld {
        QString path;
        QString op;
    };

    // QQueue<QPair<QString, G::FolderOp>> folderQueue;
    // QQueue<QPair<QString, bool>> folderQueue;

    // locations of symbols on a thumbnail so can show tooltip
    QHash<QString, QRect>iconSymbolRects;

signals:
    /*  A new proxy snapshot is published (rebuildProxySnapshot). Workers waiting for
        one that matches the model resume on it instead of polling (4.4.15). */
    void proxySnapshotPublished();
    /*  A master's version list changed after the load finished (a re-read of its
        sidecar): MW::reconcileVersionRows adds and drops version rows to match.
        Coalesced by the receiver. */
    void versionsChanged();
    /*  A version row's rating, label or pick was edited (any writer, via setValDm /
        setValSf): MW::writeVersionValues persists them to the record. Coalesced. */
    void versionValuesEdited(const QStringList &versionKeys);
    /*  Emitted (queued) when a video row's in-flight frame decode has been
        resolved -- success (setIconFromVideoFrame) or failure
        (clearVideoReadingFlag). MetaRead keeps its own worker-local set of
        dispatched video rows and needs to be told when to drop one; it cannot
        read MetadataReadingColumn off its own thread. The PROXY row is sent
        because that is how MetaRead keys its set, and only the GUI thread may
        map a datamodel row to a proxy row. */
    /*  A DATAMODEL row: MetaRead keys its in-flight sets by model row, so a
        re-sort between dispatch and decode cannot strand the marker. */
    void videoReadingCleared(int dmRow, int fromInstance);
    /*  rebuildBursts wrote new burst values: MW::refreshBursts recounts the Filters
        "Bursts" category and refilters when it is filtering. */
    void burstsChanged();

    void stop(QString src);
    void folderChange(bool aborted);
    void updateClassification();        // req'd for 1st image, loaded before metadata cached
    void centralMsg(QString message);
    void updateProgress(int progress);
    /*  The streamed catalog fill, per batch: done of total rows inserted. total == 0
        means the fill has ended (finished or aborted). Drives the status-bar Loading row
        beside the central "x of y images loading" message. */
    void catalogFillProgress(int done, int total);
    /*  Posted, one-shot answer to watchRowLoaded: these keys' metadata status has just
        been written (loaded or failed). Emitted outside any QSignalBlocker. */
    void rowsChanged(QStringList keys, int aspects);
    void updateStatus(bool keepBase, QString s, QString source);
    void refreshViewsOnCacheChange(QString fPath, bool isCached, QString src);

    /* Emitted when the icon chunk is resized outside the normal scroll/selection flow
       (applyIconCachePressure, and the JIT window following the visible page). Wired to
       MW::reloadIconChunk so MetaRead re-dispatches and (re)loads the newly in-range
       icons; without it the window grows/shrinks but the new rows wait for a scroll. */
    void iconChunkResized();

    /* Emitted when any DataModel hot path observes the process footprint
       exceeding G::memoryAbortMB. Wired to MW::onMemoryOverrun in
       Main/initialize.cpp. */
    void memoryOverrun(quint64 footprintMB, quint64 capMB);

public slots:
    /*  THE ONE WAY THE MODEL IS FILLED. Both load paths -- a folder picked in the tree
        and a search resolved by the Filter dock -- come through here, so the model always
        knows what set it is showing. See ScopeRequest above and the .cpp. */
    void setScope(const ScopeRequest &req);
    const ScopeRequest &scopeRequest() const { return currentScope; }

    void enqueueFolderSelection(const QString &folderPath, G::FolderOp op, bool recurse = false,
                                const QStringList &subDirs = QStringList());
    void addAllMetadata();
    /*  G::allMetadataAttempted has ONE writer, here (Documentation 4.4.16): every row
        attempted (isMetaReadFinished), republished whenever the count or the row count
        moves. beginMetaLoad says a load is starting, so "finished" waits for rows; it
        lowers G::iconChunkLoaded too (see recountIconChunk). */
    void publishMetaAttempted();
    void beginMetaLoad();
    bool addMetadataForItem(ImageMetadata m, QString src);
    void setCreatedParts(int row, const QDateTime &createdDT);
    /*  Reader's entry point: decrements the backpressure counter Reader incremented,
        then delegates. Every other caller uses addMetadataForItem directly. */
    bool addMetadataForItemFromReader(ImageMetadata m, QString key, QString src);
    QString primaryFolderPath();
    QVariant valueSf(int row, int column, int role = Qt::DisplayRole);
    void setIcon(QModelIndex dmIdx, const QPixmap &pm, int fromInstance, QString src = "");
    bool iconRowVisible(const QModelIndex &dmIdx);  // true if row in visible range (or flag off)
    /*  ROWS SHOWING A PLACEHOLDER, not a thumbnail: their file was unreachable (an
        unplugged drive) and the index held no thumbnail (Reader::readIcon). The
        placeholder is a real icon, so nothing re-reads the row by itself; when the
        drive returns MW::applyAvailability takes the key and drops the icon, and
        MetaRead reads the real one. Keyed by path; any thread. A stale entry costs one
        harmless re-read. */
    void notePlaceholderIcon(const QString &key)
    {
        QMutexLocker l(&placeholderMutex);
        placeholderIconKeys.insert(key);
    }
    bool takePlaceholderIcon(const QString &key)
    {
        QMutexLocker l(&placeholderMutex);
        return placeholderIconKeys.remove(key);
    }
    bool hasPlaceholderIcon(const QString &key)
    {
        QMutexLocker l(&placeholderMutex);
        return placeholderIconKeys.contains(key);
    }
    void setIcon1(int dmRow, const QImage &im, int fromInstance, QString src = "",
                  QString key = QString());

    /* Replace a row's icon with a freshly rendered develop preview. Unlike setIcon1 this
       DELIBERATELY overwrites an existing icon -- see the implementation for why that is
       safe here and not there. Call after an edit is flushed, on the GUI thread. */
    void setDevelopIcon(int dmRow, const QImage &im);

    /* Forget a row's icon so the normal loader re-reads it. Used when an image's develop
       preview became invalid and no replacement could be rendered. */
    void clearDevelopIcon(int dmRow);
    void setIconFromVideoFrame(int dmRow, QImage im, int fromInstance, qint64 duration,
                               FrameDecoder *frameDecoder);
    void clearVideoReadingFlag(int dmRow, int fromInstance);
    void setValDm(int dmRow, int dmCol, QVariant value, int instance, QString src,
                  int role = Qt::EditRole);
    void setValSf(int sfRow, int sfCol, QVariant value, int instance, QString src,
                  int role = Qt::EditRole);
    /* The worker-thread write: by row KEY, never row number. See the implementation. */
    void setValKey(QString key, int col, QVariant value, int instance, QString src,
                   int role = Qt::EditRole);
    void setValuePath(QString fPath, int col, QVariant value, int instance, int role = Qt::EditRole);
    void setCurrent(QModelIndex dmIdx, int instance);
    void setCurrent(QString fPath, int instance);
    bool setCurrentSF(QModelIndex sfIdx, int instance);
    void setCached(int sfRow, QString fPath, int cacheSource, int instance);
    void issue(const QSharedPointer<Issue>& issue);
    QStringList rptIssues(int sfRow);
    void rebuildTypeFilter();
    void searchStringChange(QString searchString);
    bool isMetaReadFinished();          // O(1): every row attempted (== rowCount)
    // Intercepts MetadataStatus/IconLoaded/Video column writes to keep the
    // running counts above accurate; delegates everything to the base class.
    /*  Serves the covered columns from the packed row store -- the seam the
        whole storage change turns on. See the implementation. */
    QVariant data(const QModelIndex &idx, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value,
                 int role = Qt::EditRole) override;
    void recountLoadFlags();        // full rescan to resync counts after removals
    /*  G::iconChunkLoaded HAS ONE OWNER, this model (Documentation 4.4.16). It is
        derived: no row in the current icon range still owes an icon (iconChunkMissing
        == 0), published by publishIconChunk and nothing else. MW used to set it from
        six places on what it believed (false at each load start, after a stale
        repair, on a chunk resize; true at folderChanged), and wrote iconChunkMissing
        itself. noteIconLanded is the O(1) step as an icon arrives in the range;
        recountIconChunk is the exact O(span) walk, run when the range moves
        (setIconRange), rows are inserted or removed (recountLoadFlags), an icon is
        cleared, or a pass may have counted an icon twice (the index prefetch). */
    void noteIconLanded(int dmRow);
    void recountIconChunk();
    int  countIconChunkMissing(int first, int last);

    /*  THE SCROLL PATH, MEASURED (G::isPerfProbe / WINNOW_PERF_PROBE=1).

        Scrolling a catalog scope is not the load path, and none of the load probes say
        anything about it: the load finishes, then the beachball happens while the user
        drags the scrollbar. Three things the GUI thread does per scroll event are not
        O(1), and which of them costs what cannot be reasoned out -- static analysis has
        named the wrong culprit here twice:

          scan   recountIconChunk, called from setIconRange, which runs TWICE per
                 scroll event (MW::updateIconRange and MW::updateChange). It walks the
                 whole icon chunk -- up to G::maxIconChunk rows, 10,000 by default --
                 asking the PROXY for three columns each. (It was isAllIconChunkLoaded,
                 removed 2026-11-14; same walk, now the exact count.)
          evict  clearIconsOutsideChunkRange, queued from MetaRead::dispatchFinished onto
                 the GUI thread. It walks EVERY row outside the chunk -- 33,000 of 43,000
                 -- reading a decoration from each.
          rearm  MetaRead::setStartRow's JIT re-arm loop, O(chunk) on the metaReadThread.
                 Not a beachball itself, but it is what decides which icons get read, so
                 a thumbnail that never appears is diagnosed from its count.

        Reported as one throttled line rather than per call, because a scroll produces
        hundreds of calls a second and a line each would itself stall the GUI. */
    void reportScrollProbe(const QString &src);

/*  Plain data, so it cannot live in the public slots: block this sits in -- moc rejects a
    member declaration there ("Not a signal or slot declaration"). The slots section
    resumes below. */
public:
    /*  Baselines for the per-window cache-hit split on the scroll line. The counters in
        G:: stay cumulative, because the Phase2 icons line reports them for the whole
        load; draining them here would silently empty it. */
    qint64 probeLastCacheHits = 0;
    qint64 probeLastThumbStatNs = 0;
    qint64 probeLastThumbLockNs = 0;
    qint64 probeLastThumbSqlNs = 0;
    qint64 probeLastThumbDecodeNs = 0;
    qint64 probeLastThumbStamps = 0;
    /*  The visible-only ICON EMIT GATE, per report window. G::probeEmitVisible and
        probeEmitSuppressed are cumulative (the GUI STALL line reads them that way), so
        the scroll line reads them against these baselines instead of draining them. */
    qint64 probeLastEmitVisible = 0;
    qint64 probeLastEmitSuppressed = 0;
    /*  Probe only: proxy-snapshot rebuilds and their cost, reported by the
        MW::filterChange phase timer. Reset there. */
    int probeSnapRebuilds = 0;
    qint64 probeSnapNs = 0;

    /*  Set by scheduleProxySnapshotRebuild, cleared by the rebuild itself. GUI thread
        only, so a plain bool. */
    bool proxySnapshotPending = false;

    /*  The stack index (stackTopRow): rebuilt by ensureStackIndex when its key moves. */
    struct StackInfo { int top = -1; int topPos = 0; int size = 0; };
    void ensureStackIndex() const;
    mutable QMutex stackIndexMutex;
    mutable QHash<QString, StackInfo> mStackIndex;
    mutable quint64 mStackIndexKey = ~quint64(0);

    /*  scheduleBurstRebuild / rebuildBursts. GUI thread only. */
    bool burstPending = false;
    int mBurstCount = 0;
    int mBurstRows = 0;
    qint64 mBurstLastMs = 0;           // the last rebuild's cost; spaces the next

    qint64 probeScanNs = 0;             // recountIconChunk, cumulative
    qint64 probeScanCalls = 0;
    qint64 probeScanRows = 0;
    qint64 probeEvictNs = 0;            // clearIconsOutsideChunkRange, cumulative
    qint64 probeEvictCalls = 0;
    qint64 probeEvictCleared = 0;       // icons actually dropped
    qint64 probeEvictWalked = 0;        // rows the sweep actually looked at
    qint64 probeSetRangeCalls = 0;
    /*  Written on the metaReadThread, read here: atomic for the same reason
        startIconRange is. */
    std::atomic<qint64> probeRearmNs{0};
    std::atomic<qint64> probeRearmCalls{0};
    std::atomic<qint64> probeRearmRows{0};
    qint64 probeIconsSet = 0;           // icons actually stored
    qint64 probeIconSetNs = 0;          // GUI thread time inside setIcon1
    qint64 probeFlushCount = 0;         // visible-repaint flushes
    qint64 probeFlushMaxDelayNs = 0;    // worst wait from icon stored to repaint emitted
    qint64 probeFlushEmitNs = 0;        // time inside the dataChanged emissions themselves
    QElapsedTimer pendingEmitClock;
    qint64 probeIconsRedundant = 0;     // delivered for a row that already had one
    std::atomic<qint64> probeDispatched{0};   // rows MetaRead handed to a Reader
    std::atomic<qint64> probeRedos{0};        // MetaRead::redo passes
    QElapsedTimer probeScrollClock;
    qint64 probeLastReportMs = -1;
    /*  The range the last eviction sweep covered, so the next one can walk only what the
        chunk has slid off. -1 means "no sweep yet": do a full one. */
    int lastEvictStart = -1;
    int lastEvictEnd = -1;
    int evictsSinceFullSweep = 0;
    static constexpr int kEvictFullSweepEvery = 64;

public slots:
    int rowFromKey(QString key);
    /*  Rows' picks made to agree with the saved picks after a fill (Datamodel/
        savedpicks.h). Returns rows changed. MW::folderChanged. */
    int syncSavedPicks();
    int proxyRowFromKey(QString key, QString src = "");
    QString keyFromProxyRow(int sfRow);
    QString sourcePathFromProxyRow(int sfRow);
    /*  Is key (a path or a version key) a raw file -- a format whose picture without
        a decode is the camera's embedded preview? Suffix only, no I/O: safe in paint. */
    bool isRawKey(const QString &key) const;
    QString folderPathFromProxyRow(int sfRow);
    QString folderPathFromModelRow(int dmRow);

private slots:
    void processNextBatch(); // async pump

private:
    Metadata *metadata;
    Filters *filters;
    bool &combineRawJpg;

    /*  Rows in the CURRENT icon range that still owe an icon: exact after every
        recountIconChunk, decremented by noteIconLanded. G::iconChunkLoaded == (this ==
        0), published only by publishIconChunk. Private so nothing outside the model can
        move it (MW's index prefetch used to). */
    int iconChunkMissing = 0;
    void publishIconChunk();
    static bool lessThan(const QFileInfo &i1, const QFileInfo &i2);
    static bool lessThanCombineRawJpg(const QFileInfo &i1, const QFileInfo &i2);

    // Pair of folderPath and operation type (true=add, false=remove)
    void enqueueOp(const QString& folderPath, G::FolderOp op);
    void scheduleProcessing();

    /* Re-enable the proxy's dynamic sort/filter after a batched load (idempotent).
       During a batched load (G::useBatchedFolderInsert) dynamic sorting is turned off so
       the one wide dataChanged per folder does not re-sort the inserted block; this
       restores it (one re-sort pass) when the load finishes or aborts. */
    void restoreProxySortAfterLoad();
    bool sfSortDisabledForLoad = false;

    /* Throttle for addFolder's progress message (gated by G::throttleFolderLoadMsg). */
    QElapsedTimer centralMsgTimer;

    /* Phase 1 load perf probe (gated by G::isPerfProbe). */
    QElapsedTimer perfLoadTimer;
    qint64 perfEnumNs   = 0;            // dir.entryInfoList (I/O + name-filter matching)
    qint64 perfSortNs   = 0;            // std::sort of each folder's file list
    qint64 perfMsgNs    = 0;            // progress-string build + emit centralMsg (per folder)
    qint64 perfInsertNs = 0;            // model fill + synchronous proxy/view reaction
    int    perfFolders  = 0;

    QQueue<QPair<QString, G::FolderOp>> folderQueue;
    QSet<QString> pendingPaths;
    QMutex queueMutex;

    QString prevRawSuffix = "";
    QString prevRawStem = "";       // folder + "/" + base name of the last raw loaded
    int prevRawRow = -1;

    enum ErrorType {
        General,
        DM
    };

    struct Error {
        ErrorType type;
        QString functionName;
        QString msg;
        int sfRow;
        QString fPath;
    };

    bool mLock;

    QStringList *fileFilters;
    QSet<QString> supportedExtSet;      // lowercased supported extensions for addFolder suffix check
    QFileInfo fileInfo;
    QImage emptyImg;

    QItemSelection savedSelection;

    /*  What setScope was last asked for. The model's own answer to "what am I
        showing", which a reload, a refresh and the reconcile write-back all need. */
    ScopeRequest currentScope;

    void addFolder(const QString &folderPath);

    /* Load an arbitrary set of image paths as one virtual folder -- the catalog search
       result. Unlike every other load path this does not start from a directory, because
       the results routinely span many. Reached through setScope, like addFolder. */
    void addPaths(const QStringList &fPaths);
    /*  The same as addPaths for a set the CATALOG resolved, filled from the index rather
        than from the files. Every column a row displays is already in the CatalogRow, so
        no image is opened and no file need be stat'd -- which is what lets a whole-
        catalog scope arrive in the time the query took rather than the time a metadata
        read per image takes. See "The Rows Come Back in the Query That Found Them" in
        notes/Documentation.txt. */
    void addCatalogRows(const QVector<CatalogRow> &rows);

private:
    /*  Versions: each master's metadata as its sidecar was last read, WITH its
        version summaries -- what fillVersionRow copies into the version rows. Only
        images that have versions are held. GUI thread. */
    QHash<QString, ImageMetadata> versionMasters;
    int mVersionRowCount = 0;
    std::unique_ptr<ParkedScope> parked;    // see parkScope
    void noteVersionValueWrite(const QModelIndex &dmIdx);
    QSet<QString> pendingVersionValueKeys;
    bool versionValueWritePending = false;

    /*  ONE BATCH of the streamed catalog fill, re-posted to the event loop until the set
        is in. See addCatalogRows for why it is posted rather than looped. */
    void insertCatalogBatch();
    void finishCatalogFill();
    QVector<CatalogRow> pendingCatalogRows;
    int pendingCatalogAt = 0;           // CatalogRows consumed (images, not model rows)
    int catalogFillStartRow = 0;        // rowCount() when the fill began: 0 = replacing
    /*  Where the streamed fill's time actually goes, in nanoseconds, accumulated across
        batches and reported once in finishCatalogFill under G::isPerfProbe. The fill is
        the only part of a catalog scope that is per-row, so it is the only part that can
        turn 43,000 rows into minutes -- and which of its four steps costs that is not
        something to reason about from the source. */
    qint64 perfFillInsertNs = 0;
    qint64 perfFillFileDataNs = 0;
    qint64 perfFillIndexFillNs = 0;
    /*  MEMO FOR THE KEYWORD EXPANSION -- see DataModel::addMetadataForItem.

        keywordEffectivePaths and keywordPrefixExpand are pure functions of the two
        keyword lists, and a library's rows share those lists heavily: measured on a
        41,464-row catalog, 18,325 rows carry hierarchical paths but only 2,935 DISTINCT
        values of them, and 23,653 rows carry none at all. So the same few thousand
        answers were being recomputed forty thousand times.

        Keyed on the two lists joined with separators that cannot occur in a keyword.
        Cleared by clearDataModel, so it lives exactly as long as the set it describes
        and cannot serve one scope's answers to another. */
    QHash<QString, QStringList> keywordsAllMemo;

    qint64 perfFillAddMetaNs = 0;
    qint64 perfFillEmitNs = 0;
    qint64 perfFillPrepNs = 0;

public:
    // void removeFolder(const QString &folderPath);
    bool endLoad(bool success);
    // bool addFileData();
    /*  cat, when given, supplies the file facts INSTEAD OF THE FILESYSTEM: size, modified
        time, capture date and whether there is a sidecar all come from the index, and the
        QFileInfo is used only for the parts of a path that need no stat (name, folder,
        suffix). It is one function rather than two so that a row means the same thing
        whichever set it arrived in. */
    /*  key, when given, is the row's KEY and fileInfo its SOURCE file: a version row
        (Utilities/versionkey.h) takes its file facts from the master's file. */
    /*  facts, when given, are the file's size, dates and permissions from the folder's
        bulk listing (Utilities/dirlisting.h) and stand in for the stats -- a network
        folder (addFolder). */
    void addFileDataForRow(int row, QFileInfo fileInfo, const CatalogRow *cat = nullptr,
                           const QString &key = QString(),
                           const DirListing::Entry *facts = nullptr);
    // void rawPlusJpg();
    /*  stem = the file's folder + "/" + its base name: a raw and a jpg pair only when
        they are the same picture in the SAME folder. */
    void rawJpgPairing(int row, const QString &ext, const QString &stem);
    double aspectRatio(int w, int h, int orientation);
    void processErr(Error e);

    bool isDebug = false;

    QString errMsg;

    void setThumbnailLegend();
    QString thumbnailHelp;
    QMutex placeholderMutex;                // see notePlaceholderIcon
    QSet<QString> placeholderIconKeys;
};

#endif // DATAMODEL_H
