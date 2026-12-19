#ifndef IMAGEROW_H
#define IMAGEROW_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <QHash>
#include <QVariant>
#include <QRect>
#include <QReadWriteLock>

#include "Main/global.h"

/*
    THE PACKED ROW STORE -- the in-memory form of an image.

    WHY. A datamodel row is currently 92 QStandardItems, measured at ~19,900
    bytes (see "The Row Store" in Documentation.txt), so a 250,000-row catalog
    would want 4.6 GB and cannot be held at all -- which is the entire reason
    the catalog needs a Load button and a kResultLimit. The same row as a packed
    struct with the repeated strings interned measured 573 bytes, 137 MB at
    250k. That 34x is what makes "browse the whole catalog" possible.

    HOW IT IS BEING INTRODUCED. Not by swapping DataModel's base class in one
    step: that has no working intermediate state, so nothing could be verified
    until everything was done. Instead the store is maintained ALONGSIDE the
    QStandardItems, written by the same DataModel::setData that writes them, and
    DataModel::verifyRowStore() walks every row and every covered column and
    compares the two. When that reports clean over real folders, the reads move
    across and the items go. The store is the thing under test until then.

    INTERNING IS WHAT MAKES IT SMALL. Folder, type, make, model, lens, year,
    day, creator, copyright and every keyword are the same handful of values
    across a whole shoot, so they are held once and referenced by a qint32 id.
    Path, name and title are genuinely per-row and are stored as QStrings; path
    alone is ~190 of the 573 bytes and is kept because it is the identity key
    that icd, fPathRow and the proxy snapshot all use -- composing it per access
    would trade 45 MB for an allocation on every hot path.

    THREADING. Writes are GUI thread only; every worker-thread write arrives
    through a queued setValDm/setValSf signal. READS are the reason there is a
    lock, and the reason is worth stating because an earlier version of this
    comment said confidently that there would never be one.

    Stage 0.3 moved BuildFilters, MetaRead and the image cache's own bookkeeping
    onto the published views in Datamodel/modelsync.h, but it did NOT convert
    every off-thread read of dm->sf -- the remaining ones are the known
    QSortFilterProxyModel exposure that tests/tsan/run_tsan_proxy.sh exists to
    reproduce, and whose fix is deliberately deferred.

    While the QStandardItems held the values that was survivable by accident: a
    worker read an item pointer out of a list that only changes when a ROW is
    inserted. Now the value lives here, and the INTERNER appends on every string
    written -- so its QVector reallocates all through the metadata load while a
    decoder thread is reading from it. That is a use-after-free, not a stale
    read, and ThreadSanitizer caught it on the first run after the items went.

    So the lock is the price of the deferred proxy readers, not a design
    preference, and it comes out with them.
*/

class QDataStream;

class Interner
{
public:
    qint32 id(const QString &s)
    {
        if (s.isEmpty()) return -1;
        auto it = mIds.constFind(s);
        if (it != mIds.cend()) return *it;
        mValues.append(s);
        const qint32 n = mValues.size() - 1;
        mIds.insert(s, n);
        return n;
    }
    QString value(qint32 id) const
    {
        return (id >= 0 && id < mValues.size()) ? mValues.at(id) : QString();
    }
    void clear() { mIds.clear(); mValues.clear(); }
    int distinctCount() const { return mValues.size(); }
    // the library snapshot (RowStore::save / load): the values ARE the interner
    const QVector<QString> &values() const { return mValues; }
    void assign(const QVector<QString> &values)
    {
        mValues = values;
        mIds.clear();
        mIds.reserve(mValues.size());
        for (int i = 0; i < mValues.size(); ++i) mIds.insert(mValues.at(i), i);
    }

    /*  Approximate resident bytes. See ImageRow::approxBytes for why "approximate" is
        the honest word and what the number is for.

        The hash KEY is the same QString as the value it maps to, and QString is
        implicitly shared, so the characters are counted once (in the mValues loop) and
        the hash contributes only its nodes and buckets. */
    size_t approxBytes() const
    {
        size_t n = size_t(mValues.capacity()) * sizeof(QString);
        for (const QString &s : mValues) n += size_t(s.capacity()) * 2;
        n += size_t(mIds.capacity()) * (sizeof(void *) + sizeof(QString) + sizeof(qint32));
        return n;
    }

private:
    QHash<QString, qint32> mIds;
    QVector<QString> mValues;
};

/*  One image. Field order groups the strings together and the small scalars
    together so the padding is not paid twice. */
struct ImageRow
{
    /* G::CompareColumn's value for an okayed Library duplicate (see isCompare). */
    static QString kCompareOkayed() { return QStringLiteral("Okayed"); }

    // genuinely per-row text
    QString path;
    QString name;
    QString title;
    QString searchText;

    /*  Interned repeats. Several of these look like numbers but are stored as
        TEXT by the model and read back as text by the Filters categories
        (aperture "f/5.6", shutter "1/1250", focal length "400"), so they are
        interned as written rather than re-derived -- the store's job is to
        return exactly what the model returned, not a tidier version of it.
        Created/Modified are formatted timestamp strings for the same reason,
        and intern well because a shoot shares most of them. */
    qint32 folderId = -1, typeId = -1, makeId = -1, modelId = -1, lensId = -1;
    /*  The folder's full path, interned: a shoot shares one. Its ancestry is NOT stored
        per row -- RowStore keeps one list per distinct folder (mFolderAncestry). */
    qint32 folderPathId = -1;
    qint32 yearId = -1, monthId = -1, dayId = -1, creatorId = -1, copyrightId = -1;
    qint32 labelId = -1, pickId = -1, gpsId = -1;
    qint32 dimensionsId = -1;

    qint32 createdId = -1, modifiedId = -1;
    /*  Rating and MPix look like numbers and are NOT. The model holds
        ImageMetadata::rating, a QString that is EMPTY when unrated -- and an
        empty rating is a different thing from a rating of 0, which the Filters
        category list shows as a blank row rather than a "0" row. MPix is
        QString::number(mp, 'f', 2), so holding a float and formatting on the
        way out returns 24.15999984741211 where the model says 24.16. Both were
        stored numerically first and the shadow verification caught both, which
        is the whole reason it exists. */
    qint32 ratingId = -1, megaPixelsId = -1;

    QVector<qint32> keywordIds;        // dc:subject leaves
    QVector<qint32> keywordPathIds;    // lr:hierarchicalSubject paths
    QVector<qint32> keywordAllIds;     // the flattened vocabulary that is filtered on

    // scalars
    qint64 byteSize = 0;
    qint32 rowNumber = 0;
    qint32 width = 0, height = 0;      // int in the model; see addMetadataForItem
    /*  These four ARE numeric in the model (ImageMetadata::apertureNum,
        exposureTimeNum, focalLengthNum, ISONum), and their delegates depend on
        it: ExposureTimeItemDelegate guards with "value == 0" before computing
        1/value, and a QString there slips past the guard and reaches
        qRound(+Inf). Store the model's own type. */
    double aperture = 0.0;
    double exposureTime = 0.0;
    int    focalLength = 0;
    int    iso = 0;
    quint8 metaStatus = 0;
    bool   isVideo = false;
    bool   iconLoaded = false;
    /*  G::CompareColumn ("Duplicates found"): 0 false, 1 true -- a BOOL in the model,
        read back as text -- or 2, a Library duplicate the user okayed, which the model
        holds as the text "Okayed" (ImageRow::kCompareOkayed) so the category lists it as
        its own item. */
    quint8 isCompare = 0;

    /*  --- the second batch of columns, moved off the items after the first
        deletion pass measured 31 of the 93 still there. Same rules as above:
        store the model's own TYPE, and intern anything a shoot repeats.

        devPreviewKey is a recipe hash and err is a list of load errors on the
        few rows that had one -- neither repeats, so neither is interned; an
        absent key or error list costs one -1 and one empty QStringList. */
    QStringList err;                   // G::ErrColumn, a QStringList in the model
    qint32 emailId = -1, urlId = -1, shootingInfoId = -1;
    qint32 exposureCompId = -1, durationId = -1, aspectRatioId = -1, rotationId = -1;
    qint32 devPreviewKeyId = -1;
    // after the develop geometry (G::CroppedDimensionsColumn); interned like Dimensions
    qint32 croppedDimensionsId = -1, croppedAspectRatioId = -1;
    /*  The "original value" columns -- what the file said before the user edited
        it, so an edit can be reverted and a sidecar written only when it really
        differs. They intern as well as their live counterparts do. */
    qint32 _ratingId = -1, _labelId = -1, _creatorId = -1, _titleId = -1;
    qint32 _copyrightId = -1, _emailId = -1, _urlId = -1;
    qint32 _createdId = -1;            // G::_CreatedColumn, the capture date as the file has it

    quint32 permissions = 0;           // a uint in the model (fileInfo.permissions())
    quint32 orientationOffset = 0;
    qint32  orientation = 0;           // int; see addMetadataForItem
    qint32  rotationDegrees = 0;
    qint32  colorSpace = 0;            // ColorSpaces::Id (Metadata/colorspaces.h)
    qint32  previewTurn = 0;           // G::PreviewTurnColumn (Metadata/previewturn.h)
    float   focusX = -1.0f, focusY = -1.0f;
    double  iconAspectRatio = 0.0;     // qreal in the model; set only when an icon lands

    /*  --- the last things on the items: column 0's CUSTOM ROLES. Not values,
        which is why they outlived three passes of value-column work, but they
        are per-row facts all the same and holding them was the only reason a
        QStandardItem still existed on most rows.

        The four raw+jpg pairing roles are described in datamodel.cpp; note
        dupOtherIdx is an int ROW and its callers test isValid() to mean "not
        paired", so it needs the set mask as much as any conditional column
        does. iconRect is written per visible icon by IconView and read by the
        delegate, so it is a field rather than a hash entry. */
    QRect  iconRect;                   // G::IconRectRole
    qint32 dupRawTypeId = -1;          // G::DupRawTypeRole, interned ("ORF", "NEF")
    qint32 dupOtherIdx = -1;           // G::DupOtherIdxRole, a datamodel row
    bool   dupHideRaw = false;         // G::DupHideRawRole
    bool   dupIsJpg = false;           // G::DupIsJpgRole
    /*  Versions (virtual copies). A master holds how many versions it has -- the
        collapsed badge -- and a version holds its name. The version id is not
        stored: it is part of the key (G::VersionIdRole derives it). */
    qint32 versionCount = 0;           // G::VersionCountRole
    qint32 versionNameId = -1;         // G::VersionNameRole, interned

    /*  Catalog::Availability as an int: Present / Offline / Missing. Only a
        Catalog-scope row is ever anything but Present. */
    quint8 availability = 0;

    bool isSearch = false;             // G::SearchColumn, settled on bool
    bool isIngested = false;           // G::IngestedColumn, settled on bool
    bool metadataReading = false;
    bool isReadWrite = false;
    bool hasSidecar = false;
    bool developEdited = false;
    bool captureKnown = false;         // G::CaptureKnownColumn

    /*  G::BurstColumn and G::BurstSizeColumn (Utilities/burstgroups.h): 0 when the
        image is in no burst. Written whole by RowStore::setBursts; G::InBurstColumn is
        derived from burstSize. */
    qint32 burstId = 0;
    qint32 burstSize = 0;

    /*  G::StackColumn (interned id, "" = in no stack) and G::StackPosColumn, 0 = the
        stack's top. From the sidecar's winnow:Stack -- see Metadata/stacks.h. */
    qint32 stackIdId = -1;
    qint32 stackPos = 0;

    /*  APPROXIMATE RESIDENT BYTES for this row: the struct itself, plus the heap each of
        its owning members points at. It exists because the 573-bytes-a-row figure the
        whole packed-row design rests on came from a throwaway prototype and there was no
        way to re-measure it in place -- so a change that widened a row could only be
        argued about. tst_imagerow::prefixExpansionStaysInBudget is the caller.

        APPROXIMATE, and the ways it is wrong are worth knowing rather than fixing:
        allocator overhead per block is not counted, interned strings are not counted
        here at all (they belong to the Interner, which measures itself, and counting
        them per row would multiply one string by every row that references it), and
        QString capacity is characters so it doubles for UTF-16. It is a budget
        instrument, not an allocator audit; what matters is that it moves when a row
        genuinely grows and does not when a row merely points at more shared text. */
    size_t approxBytes() const
    {
        auto str = [](const QString &s) { return size_t(s.capacity()) * 2; };
        size_t n = sizeof(ImageRow);
        n += str(path) + str(name) + str(title) + str(searchText);
        n += size_t(err.capacity()) * sizeof(QString);
        for (const QString &e : err) n += str(e);
        n += size_t(keywordIds.capacity()) * sizeof(qint32);
        n += size_t(keywordPathIds.capacity()) * sizeof(qint32);
        n += size_t(keywordAllIds.capacity()) * sizeof(qint32);
        return n;
    }

    /*  WHICH FIELDS HAVE ACTUALLY BEEN WRITTEN. The scratch store learned this
        first (see rowscratch.h) and it matters more here, because this batch
        brought in the first genuinely CONDITIONAL resident columns: Duration is
        set only for video, IconAspectRatio only once an icon has been decoded,
        Err only on a row that failed. An unset QStandardItem returns an INVALID
        QVariant and callers branch on it, so returning the field's zero -- or an
        interned empty string -- would turn "no duration" into "a duration of
        nothing", which reads as a value to anything testing isValid().

        Two words rather than one because 63 columns is already too close to 64
        to leave the next one added to chance. */
    quint64 setLo = 0, setHi = 0;
};

class RowStore
{
public:
    void clear()
    {
        QWriteLocker l(&mLock);
        mRows.clear(); mStrings.clear(); mFolderAncestry.clear();
        mPicked = 0;
        ++mPickGen;
        ++mWatchGen;
        markWatchStructuralLocked();
        ++mSpliceGen;
    }
    /*  PARKING (DataModel::parkScope / restoreScope): exchange the whole store with
        another, under both locks, taken in address order so two swaps cannot deadlock.
        The generations are NOT exchanged -- each store's own counters only ever move
        forward -- and every one of them moves on both sides, field generations
        included: the rows a cached answer described are no longer the rows here, and
        no setData will happen to say so. */
    /*  THE LIBRARY SNAPSHOT (DataModel::saveLibrarySnapshot): the whole store to a stream
        and back. load REPLACES the contents and brings every row back as a fresh catalog
        fill would leave it as far as icons go -- not loaded, no icon geometry -- since
        the icons are not in the snapshot; it returns false, leaving the store empty, on
        a stream written by a different row layout. Defined in imagerow.cpp, beside the
        one field list both directions use. */
    void save(QDataStream &out) const;
    bool load(QDataStream &in);
    void swapContents(RowStore &o)
    {
        if (&o == this) return;
        RowStore *a = this < &o ? this : &o;
        RowStore *b = this < &o ? &o : this;
        QWriteLocker la(&a->mLock);
        QWriteLocker lb(&b->mLock);
        mRows.swap(o.mRows);
        std::swap(mStrings, o.mStrings);
        mFolderAncestry.swap(o.mFolderAncestry);
        std::swap(mPicked, o.mPicked);
        for (RowStore *s : {this, &o}) {
            ++s->mPickGen;
            ++s->mWatchGen;
            ++s->mSpliceGen;
            for (quint64 &g : s->mFieldGen) ++g;
            s->markWatchStructuralLocked();
        }
    }
    void resize(int n)
    {
        QWriteLocker l(&mLock);
        if (n < mRows.size()) uncountPicksLocked(n, mRows.size() - n);
        if (n != mRows.size()) mRows.resize(n);
        ++mPickGen;
        ++mWatchGen;
        markWatchStructuralLocked();
        ++mSpliceGen;
    }

    /*  ROW SPLICING. The store is indexed by row, so an insert or a removal in
        the MIDDLE shifts the meaning of every row after it. While the items
        were still there this was handled by rebuilding the store from them;
        with the items gone there is nothing to rebuild from, so the vector is
        spliced directly -- which is also what a plain resize() could never do
        correctly, since it truncates from the END. */
    void insertRows(int at, int count)
    {
        QWriteLocker l(&mLock);
        if (count <= 0 || at < 0 || at > mRows.size()) return;
        mRows.insert(at, count, ImageRow());
        ++mPickGen;
        ++mWatchGen;
        markWatchStructuralLocked();
        ++mSpliceGen;
    }
    void removeRows(int at, int count)
    {
        QWriteLocker l(&mLock);
        if (count <= 0 || at < 0 || at >= mRows.size()) return;
        count = qMin(count, mRows.size() - at);
        uncountPicksLocked(at, count);
        mRows.remove(at, count);
        ++mPickGen;
        ++mWatchGen;
        markWatchStructuralLocked();
        ++mSpliceGen;
    }
    /*  Many scattered removals in ONE pass. newRow[old] is the row's new index,
        or -1 when it goes; kept rows keep their order, so newRow is ascending
        over the survivors. A per-run removeRows would shift the tail once per
        run -- quadratic for a scattered selection of thousands. */
    void compact(const QVector<int> &newRow)
    {
        QWriteLocker l(&mLock);
        if (newRow.size() != mRows.size()) return;
        int kept = 0;
        for (int r = 0; r < mRows.size(); ++r) {
            if (newRow[r] < 0) { uncountPicksLocked(r, 1); continue; }
            if (kept != r) mRows[kept] = std::move(mRows[r]);
            ++kept;
        }
        mRows.resize(kept);
        ++mPickGen;
        ++mWatchGen;
        markWatchStructuralLocked();
        ++mSpliceGen;
    }
    int  size() const { QReadLocker l(&mLock); return mRows.size(); }
    bool contains(int row) const
    {
        QReadLocker l(&mLock);
        return row >= 0 && row < mRows.size();
    }
    /*  Reporting only, and NOT locked -- the caller holds a reference into the
        interner, which no lock taken here could keep valid. GUI thread. */
    const Interner &strings() const { return mStrings; }

    /*  Approximate resident bytes for the whole store: the row vector, the heap each row
        owns, and the interner once. Rows are counted through the vector's CAPACITY and
        then topped up per row, so a row's own sizeof is not paid twice. */
    size_t approxBytes() const
    {
        QReadLocker l(&mLock);
        size_t n = size_t(mRows.capacity()) * sizeof(ImageRow);
        for (const ImageRow &r : mRows) n += r.approxBytes() - sizeof(ImageRow);
        for (const QStringList &a : mFolderAncestry) {
            n += size_t(a.capacity()) * sizeof(QString);
            for (const QString &s : a) n += size_t(s.capacity()) * 2;
        }
        return n + mStrings.approxBytes();
    }

    /*  Which datamodel columns this store can answer. Deliberately explicit
        rather than "everything not listed as scratch": a column silently
        assumed to be covered would be a column verifyRowStore quietly stopped
        checking. */
    /*  Coverage is per (COLUMN, ROLE), not per column. Column 0 alone carries
        six roles -- the path, the icon rect and the four raw+jpg pairing facts
        -- and none of them is the cell's value. */
    static bool covers(int column, int role);

    QVariant value(int row, int column, int role = Qt::EditRole) const;
    void setValue(int row, int column, int role, const QVariant &v);

    /*  BURSTS, EVERY ROW AT ONCE (DataModel::rebuildBursts): id[row] and size[row] into
        G::BurstColumn and G::BurstSizeColumn, under one write lock. Only rows whose
        values differ (or were never written) are touched, and they are returned in
        `changed`, ascending -- the model emits ONE dataChanged over their span rather
        than one per row. Vectors shorter than the store leave the rest alone. */
    void setBursts(const QVector<int> &id, const QVector<int> &size, QVector<int> &changed);

    /*  HOW MANY ROWS ARE "Picked", kept exact on every write, insert and removal rather
        than counted. The count was a walk of every row through DataModel::data -- a
        QVariant and a QString per row -- and the status bar and the menu gating asked
        for it several times per SELECTION: at 148,567 rows that was ~65% of an arrow
        keypress (sampled). pickGeneration() changes whenever a pick or the row set
        does, so a caller holding a count over a SUBSET (the filtered proxy) knows when
        its own answer has gone stale. */
    /*  EVERY ROW, SEVERAL CELLS EACH, UNDER ONE READ LOCK. cells is (column, role)
        pairs; fn(row, vals) gets them in that order, each exactly what value() would
        return. For the whole-model passes that run on the GUI thread --
        BuildFilters::makeSnapshot reads nineteen cells of every row on every filter
        change, and through DataModel::data that was three lock acquisitions and an
        index per cell: ~9 million at 148,567 rows. fn MUST NOT call back into this
        store (the lock is not recursive, and a waiting writer would deadlock it). */
    template <typename Fn>
    void forEachRow(const QVector<QPair<int, int>> &cells, Fn fn) const
    {
        QReadLocker l(&mLock);
        QVector<QVariant> vals(cells.size());
        for (int row = 0; row < mRows.size(); ++row) {
            const ImageRow &r = mRows.at(row);
            for (int i = 0; i < cells.size(); ++i)
                vals[i] = valueLocked(r, cells.at(i).first, cells.at(i).second);
            fn(row, vals.constData());
        }
    }

    /*  A GENERATION FOR A CHOSEN SET OF CELLS. setWatchedCells names (column, role)
        pairs; watchedGeneration() then moves whenever one of them is written on any
        row, or rows are inserted, removed or cleared -- and on nothing else, so the
        icon, cache and bookkeeping writes that never stop while browsing leave it
        alone. BuildFilters::makeSnapshot keeps its copy of the counted columns for as
        long as this holds still. A write that stores the same value still moves it:
        a spurious rebuild is the safe failure. */
    void setWatchedCells(const QVector<QPair<int, int>> &cells);
    quint64 watchedGeneration() const { QReadLocker l(&mLock); return mWatchGen; }

    /*  WHICH ROWS, not just whether. Every watched write records its row, so a consumer
        holding a copy of the watched cells can re-read those rows instead of all of them
        -- a rating edit re-reads one row, not 148,567. `structural` means the row
        NUMBERS may have moved (an insert, removal, compact, resize or clear), the
        watched set itself changed, or more rows changed than are worth listing; the
        copy must then be rebuilt whole. Taking the changes clears them: there is one
        consumer (BuildFilters::makeSnapshot). A row may appear more than once. */
    struct WatchedChanges { bool structural = true; QVector<int> rows; };
    WatchedChanges takeWatchedChanges()
    {
        QWriteLocker l(&mLock);
        WatchedChanges c;
        c.structural = mWatchStructural;
        c.rows.swap(mWatchDirty);
        mWatchStructural = false;
        return c;
    }
    /*  One row's cells, under one read lock -- forEachRow for a single row. */
    void readRow(int row, const QVector<QPair<int, int>> &cells, QVariant *out) const
    {
        QReadLocker l(&mLock);
        if (row < 0 || row >= mRows.size()) {
            for (int i = 0; i < cells.size(); ++i) out[i] = QVariant();
            return;
        }
        const ImageRow &r = mRows.at(row);
        for (int i = 0; i < cells.size(); ++i)
            out[i] = valueLocked(r, cells.at(i).first, cells.at(i).second);
    }

    /*  A GENERATION PER FIELD, for consumers that cache something derived from ONE
        column -- the proxy snapshot's path table (G::KeyRole), SortFilter's sort ranks
        (the sort column). It moves when that field is written on any row, or when rows
        are inserted, removed or cleared, and on nothing else: the sum of two counters
        that only ever increase, so any change to either changes it. 0 for a (column,
        role) the store does not hold. */
    quint64 fieldGeneration(int column, int role) const;

    int pickedCount() const { QReadLocker l(&mLock); return mPicked; }
    quint64 pickGeneration() const { QReadLocker l(&mLock); return mPickGen; }

private:
    QVariant valueLocked(const ImageRow &r, int column, int role) const;
    bool isPickedLocked(const ImageRow &r) const
    {
        return r.pickId >= 0 && mStrings.value(r.pickId) == QLatin1String("Picked");
    }
    void uncountPicksLocked(int at, int count)
    {
        for (int r = at; r < at + count && r < mRows.size(); ++r)
            if (isPickedLocked(mRows[r])) --mPicked;
    }
    int mPicked = 0;
    quint64 mPickGen = 0;
    quint64 mFieldGen[128] = {};            // per field bit; see fieldGeneration
    quint64 mSpliceGen = 0;
    quint64 mWatchLo = 0, mWatchHi = 0;     // field bits, as ImageRow::setLo/setHi
    quint64 mWatchGen = 0;
    /*  Rows written in watched cells since the last takeWatchedChanges, and whether
        the row numbering (or the watched set) changed so the list cannot be trusted.
        Starts structural: nothing has been taken yet. */
    static constexpr int kMaxWatchDirty = 4096;
    QVector<int> mWatchDirty;
    bool mWatchStructural = true;
    void markWatchStructuralLocked() { mWatchStructural = true; mWatchDirty.clear(); }
    void noteWatchedRowLocked(int row)
    {
        if (mWatchStructural) return;
        if (mWatchDirty.size() >= kMaxWatchDirty) { markWatchStructuralLocked(); return; }
        mWatchDirty.append(row);
    }

    mutable QReadWriteLock mLock;
    QVector<ImageRow> mRows;
    Interner mStrings;
    /*  folderPathId -> that folder and every folder above it, root first. ONE LIST PER
        DISTINCT FOLDER, shared by every row in it (QStringList is implicitly shared), so
        G::FolderPathsAllColumn costs a row nothing beyond its folderPathId. Filled on
        WRITE, under the write lock, so a worker-thread read never mutates it. */
    QHash<qint32, QStringList> mFolderAncestry;
};

#endif // IMAGEROW_H
