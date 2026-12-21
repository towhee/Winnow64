#include "buildfilters.h"
#include "Metadata/colorspaces.h"
#include "Utilities/versionkey.h"

/*
    Classes involved in filtering:

        DataModel                       Dataset
        SortFilter                      Proxy
        Filters                         QTreeWidget of filter items
        BuildFilters                    Update Filters
        MW - sortandfilter.cpp
        MW - pick.cpp

    DataModel and Proxies

        dm is the instance of the datamodel and includes the entire dataset.

        dm->sf is the proxy and is filtered based on which items are checked
        in the filter tree class Filters.  The actual filtering happens in
        SortFilter::filterAcceptsRow.

    Filters are based on Categories that contain items.  The categories are:

         *search
         *picks;
         *ratings;
         *labels;
         *types;
         *folders
         *years;
         *months;
         *days;
         *models;
         *lenses;
         *focalLengths;
         *isos;
         *titles;
         *keywords;
         *creators;
         *availability;
         *missingThumbs;
         *compare;

    An item is a unique value for its category in the DataModel.  For example,
    in the category "types", items could include JPG, NEF, PNG ...

    BuildFilters does the following:

        • append unique items for categories (build filter tree)
        • count occurrances of items in the datamodel dm (unfiltered)
        • count occurrances of items in the proxy sf (filtered)
        • update items if values edited in DataModel (ie ∆ rating or edit title)

    Filters visibility

        IMPORTANT - filters cannot be edited (add and remove rows) when it is
        hidden.  The isReset flag is used to rebuild the filters tree when
        MW::filterDockVisibilityChange = visible for a new folder.

        reset() is called from MW::folderSelectionChange, setting isRest = true and
        isReset is set to false in BuildFilters::done.

        Do not attempt to build filters when the filter panel is not visible, as this
        can cause a crash if there are any videos in the mix.

    Dynamic category items

        Picks, Ratings, Color classes, Titles and Creator can be edited at runtime,
        dynamically affecting sort and filter operations.

        The steps are:

            - edit the datamodel
            - update filter category items and counts: BuildFilters::updateCategory
            - if category is being filtered then MW::filterChange
            - else refresh views
            - update status bar

    Filter Change

        All filter change executions must be invoked by calling MW::filterChange to
        ensure all the followed occur:

            - the datamodel instance is incremented
            - the datamodel proxy filter is refreshed
            - the filter panel counts are updated
            - the current index is updated
            - any prior selection that is still available is set
            - the image cache is rebuilt to match the current filter
            - the thumb and grid first/last/thumbsPerPage parameters are recalculated
              and icons are loaded if necessary.
*/

BuildFilters::BuildFilters(QObject *parent,
                           DataModel *dm,
                           Metadata *metadata,
                           Filters *filters) :
                           QThread(parent)
{
/*
    Do not attempt to build filters when the filter panel is not visible, as this
    can cause a crash if there are any videos in the mix.
*/
    if (G::isLogger) G::log("BuildFilters::BuildFilters");
    this->dm = dm;
    this->metadata = metadata;

    this->filters = filters;
    afterAction = AfterAction::NoAfterAction;
    isReset = true;
    debugBuildFilters = false;
    reportTime = false;
}

void BuildFilters::stop()
{
    if (G::isLogger || G::isFlowLogger)
        G::log("BuildFilters::stop");
    /*
    if (debugBuildFilters)
        qDebug()
            << "BuildFilters::stop"
               ; //*/
    if (isRunning()) {
        qDebug() << "BuildFilters::stop  isRunning = true";
        mutex.lock();
        abort = true;
        condition.wakeOne();
        mutex.unlock();
        // wait();
        abort = false;
    }
    if (!isReset) reset();
}

void BuildFilters::abortProcessing()
{
    QString srcFun = "BuildFilters::abortProcessing";
    if (G::isLogger || G::isFlowLogger)
    {
        QString isGUI = QVariant(G::isGuiThread()).toString();
        G::log(srcFun, "starting, isGUI thread = " + isGUI);
    }

    if (isRunning()) {
        mutex.lock();
        abort = true;
        condition.wakeOne();
        mutex.unlock();
        wait();
    }
    // abort = false;

    /*  Apply anything the worker stashed before it exited, so a batch cannot
        land on a tree that the caller is about to reset. Callers are on the GUI
        thread; flushOps is a no-op anywhere else. */
    flushOps();

    if (G::isLogger || G::isFlowLogger)
        G::log(srcFun, "emit stopped");

    emit stopped(srcFun);
}

void BuildFilters::setIdle()
{
    QMutexLocker lock(&mutex);
    idle = true;
}

void BuildFilters::setBusy()
{
    QMutexLocker lock(&mutex);
    idle = false;
}

bool BuildFilters::isIdle()
{
    QMutexLocker lock(&mutex);
    if (G::isGuiThread()) return true;
    return idle;
}

bool BuildFilters::isBusy()
{
    QMutexLocker lock(&mutex);
    return !idle;
}

void BuildFilters::rebuild()
{
    if (G::isLogger || G::isFlowLogger)
        G::log("BuildFilters::rebuild");
    reset(false);
    build();
}

void BuildFilters::build(AfterAction newAction)
{
/*
    Filters is a tree where the primary branches are categories and the leafs are the
    criteria for a filtration of the DataModel. Filters just contains the category
    headers when a new folder is selected except for the Search category, which has
    two predefined items: the search item and the no match item.

    • All unique items for each category are appended to Filters.
    • The total and filtered counts are updated.
    • AfterAction is executed.

    AfterActions include:

    • Go to search
    • Quick filter (change of rating or label)
    • Filter on most recent day

    BuildFilters::build is called after a new folder is loaded if Filters is visible.
    If Filters is not visible BuildFilters::build is called by clicking on the filter
    tab or triggering a query from the filter menu.  This avoids building Filters until
    they are required.
*/
    if (G::isLogger || G::isFlowLogger)
        G::log("BuildFilters::build", "afteraction = " + QString::number(afterAction));
    if (debugBuildFilters)
    {
        qDebug()
            << "BuildFilters::build"
            << "afterAction =" << newAction
            << "filters visible =" << filters->isVisible()
            << "filters->filtersBuilt =" << filters->filtersBuilt
            << "filters->buildingFilters =" << filters->buildingFilters
            << "G::allMetadataAttempted =" << G::allMetadataAttempted
               ;
    }

    // ignore if filters are up-to-date
    if (filters->filtersBuilt) return;

    // ignore if filters are being built
    if (filters->buildingFilters) return;

    // if (!G::allMetadataAttempted) {
    //     G::popup->showPopup("Not all data required for filtering has been loaded yet.", 2000);
    //     G::issueDedup("Info",
    //                   "Filter build deferred — metadata still loading",
    //                   "BuildFilters::build");
    //     return;
    // }

    /* Update action to take after build filters. If build has been previously called
    while the DataModel metadata was being loaded then the previous afterAction will
    still be defined and should be honoured unless the new call to build has a defined
    newAction. */

    if (newAction != AfterAction::NoAfterAction) {
        afterAction = newAction;
    }

    // define action for BuildFilters::run
    action = Action::Reset;
    // the drained run's Done is replaced by this build's -- see done()
    superseding = true;
    abortProcessing();
    superseding = false;
    instance = dm->instance;
    filters->startBuildFilters(isReset);
    progress = 0;
    dmRows = dm->rowCount();
    publishSnapshot();             // GUI thread: the worker reads nothing else
    start(NormalPriority);
}

void BuildFilters::update()
{
/*
    Update the filtered item counts in a separate thread.
*/
    if (G::isLogger || G::isFlowLogger) {
    QString msg = "filters->filtersBuilt = " + QVariant(filters->filtersBuilt).toString();
        G::log("BuildFilters::update", msg);
    }
    if (debugBuildFilters)
        qDebug()
            << "BuildFilters::update"
            << "filters->filtersBuilt =" << filters->filtersBuilt
               ;
    abortProcessing();
    if (filters->filtersBuilt) {
        action = Action::UpdateCounts;
        /*  A LOAD RUNNING, not "every row read" -- see SortFilter::filterAcceptsRow.
            G::allMetadataAttempted flaps false whenever the scroll-in verifier clears a
            stale row, and this then skipped the rebuild silently. */
        if (!G::isModifyingDatamodel && !G::isLoadRunning) {
            publishSnapshot();     // GUI thread
            start(NormalPriority);
        }
    }
    else build();
}

void BuildFilters::updateAllCounts()
{
/*
    Update both the filtered and unfiltered item counts in a separate thread.  Unlike
    update() (filtered counts only), this also recomputes the unfiltered counts, which
    is required when the proxy baseline changes without a filter change - for example
    when combineRawJpg is toggled (raw+jpg pairs collapse/expand) or rows are added or
    removed.
*/
    if (G::isLogger || G::isFlowLogger) {
        QString msg = "filters->filtersBuilt = " + QVariant(filters->filtersBuilt).toString();
        G::log("BuildFilters::updateAllCounts", msg);
    }
    if (debugBuildFilters)
        qDebug()
            << "BuildFilters::updateAllCounts"
            << "filters->filtersBuilt =" << filters->filtersBuilt
               ;
    abortProcessing();
    if (filters->filtersBuilt) {
        action = Action::UpdateAllCounts;
        // Same gate, same reason as update().
        if (!G::isModifyingDatamodel && !G::isLoadRunning) {
            publishSnapshot();     // GUI thread
            start(NormalPriority);
        }
    }
    else build();
}

void BuildFilters::recount()
{
/*
    Counts the filtered and unfiltered items without rebuilding the filters.  This is used
    when images are deleted or added to the current folder (ie remote embellish).  This
    happens in whatever thread calls this function.
*/
    /*  recount() runs INLINE in its caller (all four are on the GUI thread), so
        it takes its own snapshot rather than relying on one a start() left
        behind -- rows have usually just been added or deleted. */
    /*  recount() does NOT publish: MW::buildFiltersWhenModelReady calls
        build() and then recount() on the next line, so publishing here would
        swap the snapshot the freshly started worker is about to take. It uses
        its own object and leaves pendingSnap alone. */
    auto snapshot = makeSnapshot();
    FilterOps ops;
    updateUnfilteredCounts(*snapshot, ops);
    updateFilteredCounts(*snapshot, ops);
    dispatchOps(ops);       // inline: recount()'s callers are the GUI thread
}

void BuildFilters::updateCategory(BuildFilters::Category category, AfterAction newAction,
                                  bool runSync)
{
/*
    Called when a category item has been edited.  The old name is removed from the
    category items, the new one is appended and the items are resorted.  The item
    counts for this category only are updated.

    DataModel filtering (SortFilter::filterAcceptsRow) must be suspended while
    category items are being removed or appended, becasue it iterates through all
    the category items and will crash with a bad memory access when it tries to
    access a removed item.

    When runSync is true the rebuild runs inline on the GUI thread (run() is called
    directly) instead of on the worker thread.  Callers that immediately follow this
    with MW::filterChange must use runSync, otherwise filterChange un-suspends and
    re-runs filterAcceptsRow while the worker thread is still mutating the category
    tree items - a use-after-free crash (see MW::togglePick).
*/
    if (G::isLogger || G::isFlowLogger) qDebug() << "BuildFilters::update";
    if (debugBuildFilters)
    {
        qDebug()
                << "BuildFilters::updateCategory"
                << "category =" << category
                << "afterAction =" << newAction
                << "filters->filtersBuilt =" << filters->filtersBuilt
                   ;
    }
    dm->sf->suspend(true, "BuildFilters::update");
    abortProcessing();
    afterAction = newAction;
    this->category = category;
    if (filters->filtersBuilt) {
        action = Action::UpdateCategory;
        /*  Same gate, same reason as update(). On G::allMetadataAttempted this skipped
            the rebuild AND returned with the proxy still suspended above, so a keyword
            (or rating, or label) edited in a catalog scope updated the file and the model
            but never the filter category. */
        if (!G::isModifyingDatamodel && !G::isLoadRunning) {
            publishSnapshot();     // GUI thread, before either route
            if (runSync) run();     // inline on GUI thread (no race with filterChange)
            else start(NormalPriority);
        }
        else {
            /*  NOTHING WILL LIFT IT. The suspension above is lifted by run() completing
                or by the caller's MW::filterChange; on this path neither happens, and a
                suspended proxy accepts every row. Callers do follow with filterChange,
                which lifts it on both of its paths -- but relying on that leaves the
                latch held by whoever forgets, which is how it was lost before. */
            dm->sf->suspend(false, "BuildFilters::updateCategory deferred");
        }
    }
    else build();
}

void BuildFilters::updateSessionCategory(QTreeWidgetItem *sessionCategory)
{
    if (G::isLogger) G::log("BuildFilters::updateSessionCategory");
    /*  Not built yet, or building: the build in hand (or the next one) counts every
        session category through sinks(), so there is nothing to do here -- and going
        through updateCategory would abort a build in flight. */
    if (!filters->filtersBuilt || filters->buildingFilters) return;
    sessionTarget = sessionCategory;
    updateCategory(Category::SessionEdit, AfterAction::NoFilterChange, /*runSync*/ true);
    /*  updateCategory suspended filtering and only a filterChange would lift it; a new
        category has nothing checked, so there is no filterChange to make. See the same
        lift in MW::togglePick. */
    dm->sf->suspend(false, "BuildFilters::updateSessionCategory");
}

void BuildFilters::done()
{
    if (G::isLogger || G::isFlowLogger)
        G::log("BuildFilters::done", "afteraction = " + QString::number(afterAction));
    if (debugBuildFilters)
    {
        qDebug()
            << "BuildFilters::done"
            << "afterAction =" << afterAction
               ;
    }
    /*
        A SUPERSEDED RUN DOES NOT FINISH THE BUILD. build() drains, through
        abortProcessing, a run that has already finished counting but whose ops are still
        queued -- its tree updates are applied, but this Done is replaced by the Done of
        the build starting now. Only build() sets superseding: update(), updateAllCounts()
        and updateCategory() may start nothing (their load gate), and a Reset they drain
        must still finish here or buildingFilters stays latched.
        Letting it through fired finishedBuildFilters from INSIDE build():
        restoreFiltersAfterFolderChange -> filterChange -> update() started the thread,
        and build()'s own start() then found it running and did nothing, so the Reset
        never ran. A focus stack's Green label never reached the Labels count that way
        (MW::applyModelChange: refreshViews' update, then rebuild). It also reset isReset
        and consumed the afterAction the new build had just set.
    */
    if (superseding) return;
    // dm->sf->suspend(false);
    filters->setEnabled(true);
    isReset = false;
    filters->filtersBuilt = true;
    emit updateProgress(-1);        // clear progress msg
    if (!abort) emit finishedBuildFilters();
    if (afterAction == AfterAction::QuickFilter) emit quickFilter();
    if (afterAction == AfterAction::MostRecentDay) emit filterLastDay();
    if (afterAction == AfterAction::Search) emit searchTextEdit();
//    if (afterAction != AfterAction::NoFilterChange)
//        dm->sf->filterChange("BuildFilters::done");
        // emit filterChange("BuildFilters::done");     // endless loop
    afterAction = AfterAction::NoAfterAction;

}

void BuildFilters::reset(bool collapse)
{
/*
    Called when a new folder is being loaded. The Filters tree dynamic category items are
    all removed, and relevent variables are reset.
*/
    if (G::isLogger || G::isFlowLogger) G::log("BuildFilters::reset");
    if (debugBuildFilters)
        qDebug()
            << "BuildFilters::reset"
               ;

    filters->reset();
    afterAction = AfterAction::NoAfterAction;
    if (collapse) filters->collapseCategories();     // groups stay as they are
    action = Action::Reset;
    isReset = true;
}

/*  THE ONE PLACE a filter category is declared.

    Each category is a snapshot slot plus the Filters tree item its counts go
    to. appendUniqueItems, updateUnfilteredCounts and updateFilteredCounts all
    walk this list, so a category added here reaches all three at once. It used
    to be three hand-maintained copies of the same fifteen blocks.

    Keywords are NOT here -- a row carries a list of them, so they are counted
    by countKeywords and appended by each caller after this loop. */
QVector<BuildFilters::Sink> BuildFilters::sinks(const FilterSnapshot &snap) const
{
    QVector<Sink> out {
        {FilterCat::Search,      filters->search,       "search"},
        {FilterCat::Pick,        filters->picks,        "picks"},
        {FilterCat::Rating,      filters->ratings,      "ratings"},
        {FilterCat::Label,       filters->labels,       "labels"},
        {FilterCat::Type,        filters->types,        "types"},
        {FilterCat::FolderPath,  filters->folders,      "folders"},
        {FilterCat::Year,        filters->years,        "years"},
        {FilterCat::Month,       filters->months,       "months"},
        {FilterCat::Day,         filters->days,         "days of month"},
        {FilterCat::CameraModel, filters->models,       "models"},
        {FilterCat::Lens,        filters->lenses,       "lenses"},
        {FilterCat::FocalLength, filters->focalLengths, "focal lengths"},
        {FilterCat::Iso,         filters->isos,         "ISOs"},
        {FilterCat::Title,       filters->titles,       "titles"},
        {FilterCat::Creator,     filters->creators,     "creators"},
        {FilterCat::Gps,         filters->gps,          "GPS"},
        {FilterCat::Availability, filters->availability, "availability"},
        {FilterCat::Compare,     filters->compare,      "compare"},
        {FilterCat::Burst,       filters->bursts,       "bursts"},
    };
    /*  SESSION CATEGORIES ("Filter on...") come from the SNAPSHOT, not from Filters:
        this runs on the worker, and the GUI thread adds and removes them. */
    for (int i = 0; i < snap.extraItems.size(); ++i)
        out.append({FilterCat::SlotCount + i, snap.extraItems.at(i), "filter on"});
    return out;
}

/*  A session category's value as the snapshot holds it: trimmed text, and a NUMBER
    left-padded on its integer part so the category sorts as numbers ("1.25" before
    "1.5", "9" before "10"). Padding the whole string, as ISO does, would put "1.5"
    before "1.25". The predicate compares both sides trimmed
    (FilterCategory::compareAsText), so the padding never affects a match. */
static QString sessionValueText(const QVariant &value, int column)
{
    /*  The color space column holds an ID; its category shows the NAME, and
        Filters::filterValueFor maps the checked name back to the ID the predicate
        compares (as Availability does with its codes). Metadata/colorspaces.h. */
    if (column == G::ICCSpaceColumn) return ColorSpaces::name(value.toInt());
    QString v = value.toString().trimmed();
    bool isNumber = false;
    v.toDouble(&isNumber);
    if (isNumber && !v.startsWith('-')) {
        const int dot = v.indexOf('.');
        const int intLen = dot < 0 ? v.size() : dot;
        if (intLen < 10) v.prepend(QString(10 - intLen, ' '));
    }
    return v;
}

std::shared_ptr<const FilterSnapshot> BuildFilters::makeSnapshot() const
{
/*
    Copy every column the counting passes need into plain data, ON THE GUI
    THREAD, so the worker never touches dm or dm->sf. See
    Datamodel/filtersnapshot.h for why.

    The proxy is walked ONCE to mark inProxy rather than asking
    sf->mapFromSource per row, which is both cheaper and the only way the
    filtered and unfiltered counts can describe the same instant.
*/
    static const int col[FilterCat::SlotCount] = {
        G::SearchColumn,      G::PickColumn,        G::RatingColumn,
        G::LabelColumn,       G::TypeColumn,        G::FolderPathColumn,
        G::YearColumn,        G::MonthColumn,       G::DayColumn,
        G::CameraModelColumn, G::LensColumn,        G::FocalLengthColumn,
        G::ISOColumn,         G::TitleColumn,       G::CreatorColumn,
        G::HasGPSColumn,      G::AvailabilityColumn, G::CompareColumn,
        G::InBurstColumn
    };

    auto out = std::make_shared<FilterSnapshot>();
    FilterSnapshot &snap = *out;
    if (dm == nullptr) return out;
    snap.instance = dm->instance;
    const int rows = dm->rowCount();

    /*  ONE PASS OVER THE STORE, ONE LOCK. This read every cell through
        dm->index(row, col).data(): an index, DataModel::data, and three RowStore lock
        acquisitions per cell, nineteen cells a row -- the bulk of the 173-264 ms
        "buildFilters" phase of every filter change at 148,567 rows (sampled). Every
        column read here is a RowStore column, and DataModel::data serves those
        straight from RowStore::value, so forEachRow hands back the same QVariants. */
    const bool combine = G::combineRawJpg;
    const int kKeywords = FilterCat::SlotCount;
    const int kHideRaw  = FilterCat::SlotCount + 1;
    const int kVersion  = FilterCat::SlotCount + 2;
    const bool mastersOnly = dm->sf && dm->sf->mastersOnly();
    QVector<QPair<int, int>> cells;
    cells.reserve(FilterCat::SlotCount + 3);
    for (int slot = 0; slot < FilterCat::SlotCount; ++slot)
        cells.append({col[slot], Qt::DisplayRole});
    cells.append({G::KeywordsAllColumn, Qt::DisplayRole});     // kKeywords
    cells.append({G::PathColumn, G::DupHideRawRole});          // kHideRaw
    cells.append({G::PathColumn, G::VersionIdRole});           // kVersion

    /*  SESSION CATEGORIES ("Filter on..."), after the fixed cells. Captured here, on the
        GUI thread, with the headers they belong to -- see FilterSnapshot::extraItems. A
        change to the set changes the watched cells, which RowStore reports as
        structural, so the value table is rebuilt rather than reused without them.

        A COLUMN ROWSTORE DOES NOT HOLD (the scratch columns -- cache state, decoder
        status, preview offsets) cannot be read in forEachRow, and RowStore cannot say
        when it changes. extraCell[i] is -1 for such a column: it is read through
        DataModel::data AFTER the store pass, and its presence forces a rebuild every
        time, because a reused table would silently hold stale values. */
    QVector<int> extraCell;             // index into cells, or -1: read via dm->data
    QVector<int> offStore;              // the i with extraCell[i] == -1
    for (QTreeWidgetItem *c : filters->sessionCategories()) {
        const int column = c->data(0, G::ColumnRole).toInt();
        snap.extraColumns.append(column);
        snap.extraItems.append(c);
        if (RowStore::covers(column, Qt::DisplayRole)) {
            extraCell.append(cells.size());
            cells.append({column, Qt::DisplayRole});
        }
        else {
            offStore.append(extraCell.size());
            extraCell.append(-1);
        }
    }
    const int nExtra = snap.extraColumns.size();

    /*  REUSED, PATCHED OR REBUILT. See FilterValues in filtersnapshot.h. A filter change
        moves only inProxy, so the table from the last snapshot is still exact unless
        RowStore reports watched writes since it was built: when it can name the rows
        (a rating or label edit -- one row), only those are re-read and only their chunks
        copied; when it cannot (rows inserted or removed, the watched set changed, too
        many rows written), or the row count or combineRawJpg (which hiddenRaw folds in)
        moved, the table is rebuilt in one forEachRow pass. The changes are TAKEN before
        the pass, so a write landing during it is patched next time rather than missed. */
    dm->rowStore.setWatchedCells(cells);
    const RowStore::WatchedChanges changes = dm->rowStore.takeWatchedChanges();

    auto fill = [&](FilterSnapshotRow &r, const QVariant *val) {
        for (int slot = 0; slot < FilterCat::SlotCount; ++slot) {
            r.v[slot] = val[slot].toString().trimmed();
        }
        /*  A folder path is an IDENTITY, not display text: trimming it would turn
            a folder named "Trip " into a different folder -- one the checked item's
            value (the untrimmed path, see Filters::addFolderItems) then never
            matches. */
        r.v[FilterCat::FolderPath] = val[FilterCat::FolderPath].toString();
        /* Focal length is right-justified so "50" and "400" sort as numbers
           rather than as text. All three passes did this, so bake it in once. */
        r.v[FilterCat::FocalLength] =
            r.v[FilterCat::FocalLength].rightJustified(4, ' ');
        /*  ISO for the same reason, to six: unpadded, "800" sorts between "100" and
            "8000". Six covers the largest ISO a camera reports (409600). The model
            holds an int, and a QVariant int compares equal to its padded string form,
            so a checked item still matches the row -- which is what lets the item
            carry the padded text as its value the way focal length does. */
        r.v[FilterCat::Iso] = r.v[FilterCat::Iso].rightJustified(6, ' ');
        /*  A label that is not one of Winnow's color classes ("Winner", written by
            another application) counts as no color class -- the blank item, which
            matches it too (FilterCategory::knownValues). */
        if (!G::labelColors.contains(r.v[FilterCat::Label]))
            r.v[FilterCat::Label].clear();

        /*  Availability is the one column whose value is a CODE, not a word -- see
            Catalog::Availability, and "Present is 0 and unset reads as 0", which is
            what makes a folder-scope row (nothing ever wrote this column) come out
            Present rather than blank. The category shows the word. */
        r.v[FilterCat::Availability] =
            Catalog::availabilityLabel(r.v[FilterCat::Availability].toInt());

        /*  A bool, shown as words. A row the burst pass has not reached yet is unset,
            and counts as not in a burst -- which is what it is, so far. */
        r.v[FilterCat::Burst] = Filters::burstLabel(val[FilterCat::Burst].toBool());

        const QStringList kw = val[kKeywords].toStringList();
        r.keywords.reserve(kw.size());
        for (const QString &k : kw) r.keywords << k.trimmed();

        /* When combineRawJpg is on the raw half of a pair is hidden in the
           proxy (SortFilter::filterAcceptsRow), so the unfiltered totals must
           skip it or they will not match the proxy baseline. A version row under
           Masters only is hidden the same way (SortFilter::mastersOnly). */
        r.hiddenRaw = (combine && val[kHideRaw].toBool())
                      || (mastersOnly && val[kVersion].toInt() > 0);

        /*  Session values (see sessionValueText). Off-store columns are filled after
            the store pass. */
        r.extra.resize(nExtra);
        for (int i = 0; i < nExtra; ++i)
            if (extraCell.at(i) >= 0)
                r.extra[i] = sessionValueText(val[extraCell.at(i)], snap.extraColumns.at(i));
    };

    constexpr int kChunk = FilterValues::kChunk;
    const bool reusable = cachedValues && !changes.structural
                          && rows == cachedValues->rows && combine == cachedValuesCombine
                          && mastersOnly == cachedValuesMastersOnly
                          && snap.extraColumns == cachedExtraColumns
                          && offStore.isEmpty();
    if (reusable && changes.rows.isEmpty()) {
        snap.values = cachedValues;
    }
    else if (reusable) {
        auto patched = std::make_shared<FilterValues>(*cachedValues);  // chunk pointers
        QHash<int, std::shared_ptr<QVector<FilterSnapshotRow>>> copied;
        QVector<QVariant> val(cells.size());
        for (int row : changes.rows) {
            if (row < 0 || row >= rows) continue;
            const int c = row / kChunk;
            std::shared_ptr<QVector<FilterSnapshotRow>> &chunk = copied[c];
            if (!chunk)
                chunk = std::make_shared<QVector<FilterSnapshotRow>>(*patched->chunks.at(c));
            dm->rowStore.readRow(row, cells, val.data());
            FilterSnapshotRow fresh;
            fill(fresh, val.constData());
            (*chunk)[row % kChunk] = fresh;
        }
        for (auto it = copied.cbegin(); it != copied.cend(); ++it)
            patched->chunks[it.key()] = it.value();
        cachedValues = patched;
        snap.values = patched;
    }
    else {
        auto values = std::make_shared<FilterValues>();
        values->rows = rows;
        const int nChunks = (rows + kChunk - 1) / kChunk;
        QVector<std::shared_ptr<QVector<FilterSnapshotRow>>> build(nChunks);
        for (int c = 0; c < nChunks; ++c)
            build[c] = std::make_shared<QVector<FilterSnapshotRow>>(
                qMin(kChunk, rows - c * kChunk));
        dm->rowStore.forEachRow(cells, [&](int row, const QVariant *val) {
            if (row >= rows) return;
            fill((*build[row / kChunk])[row % kChunk], val);
        });
        // outside forEachRow: its callback must not call back into the store
        for (int row = 0; row < rows && !offStore.isEmpty(); ++row) {
            FilterSnapshotRow &r = (*build[row / kChunk])[row % kChunk];
            for (int i : std::as_const(offStore))
                r.extra[i] = sessionValueText(
                    dm->index(row, snap.extraColumns.at(i)).data(Qt::DisplayRole),
                    snap.extraColumns.at(i));
        }
        values->chunks.reserve(nChunks);
        for (const auto &c : build) values->chunks.append(c);
        cachedValues = values;
        cachedValuesCombine = combine;
        cachedValuesMastersOnly = mastersOnly;
        cachedExtraColumns = snap.extraColumns;
        snap.values = values;
    }

    // mark the rows the current filter admits
    snap.inProxy.fill(0, rows);
    if (dm->sf != nullptr) {
        const int sfRows = dm->sf->rowCount();
        for (int sfRow = 0; sfRow < sfRows; ++sfRow) {
            const int dmRow = dm->sf->mapToSource(dm->sf->index(sfRow, 0)).row();
            if (dmRow >= 0 && dmRow < rows) {
                snap.inProxy[dmRow] = 1;
                ++snap.proxyRows;
            }
        }
    }
    addFacets(snap);
    return out;
}

void BuildFilters::addFacets(FilterSnapshot &snap) const
{
/*
    FACETED FILTERED COUNTS. GUI thread, from makeSnapshot.

    The Avail column counts each category over the rows every OTHER category admits:
    checks within a category are OR-ed, so checking Rating 5 must leave Rating 4 showing
    what checking it would add, while every other category narrows. A row outside the
    proxy belongs to category C's count exactly when C is the only category rejecting
    it (FilterPredicate::soleRejectorColumn), so ONE predicate evaluation per rejected
    row answers every category -- recorded as snap.rescue[row] = that category's column.

    The hidden raw half of a raw+jpg pair stays hidden whatever the checks, so it is
    never rescued. A version in a collapsed group is not rescued here either, but
    counted by addVersionFacets, which applies SortFilter's "unless its master is shown
    in its place" rule per category. It used to be skipped as an edge the count could
    afford to miss; with no filter set, every such version then made Avail fall short of
    All (a version rated 1 under an unrated master: Rating 1 read 0 / 1, though checking
    it shows that version).

    The cells are read in one RowStore pass, EditRole, which is what filterAcceptsRow
    compares (DataModel::data serves covered columns straight from the store). A
    column the store does not cover is read through the model afterwards, for the
    rejected rows only.
*/
    // the column each category header's checks compare -- the worker cannot read it
    for (const Sink &sk : sinks(snap))
        if (sk.item) snap.facetColumn.insert(sk.item, sk.item->data(0, G::ColumnRole).toInt());
    if (filters->keywords)
        snap.facetColumn.insert(filters->keywords,
                                filters->keywords->data(0, G::ColumnRole).toInt());

    if (dm == nullptr || dm->sf == nullptr) return;
    if (G::isModifyingDatamodel || G::isLoadRunning) return;   // proxy admits everything
    const int rows = snap.inProxy.size();
    if (snap.proxyRows >= rows) return;                     // nothing rejected

    dm->sf->flushPendingCompile();
    const FilterPredicatePtr pred = dm->sf->filterPredicate();
    addVersionFacets(snap, pred);       // with or without a filter
    if (!pred || pred->acceptsEverything()) return;

    // every column a filtering category reads
    QSet<int> columns;
    for (const FilterCategory &c : pred->categories) {
        if (!c.isFiltering()) continue;
        columns.insert(c.column);
        columns.unite(c.exprColumns);
    }
    QVector<QPair<int, int>> cells;
    QHash<int, int> cellOf;             // column -> index into cells / vals
    QVector<int> offStore;              // columns read through the model
    for (int column : std::as_const(columns)) {
        if (column < 0) continue;
        if (RowStore::covers(column, Qt::EditRole)) {
            cellOf.insert(column, cells.size());
            cells.append({column, Qt::EditRole});
        }
        else offStore.append(column);
    }
    const int kVersionId = cells.size();
    cells.append({G::PathColumn, G::VersionIdRole});
    const int kKey = cells.size();
    cells.append({G::PathColumn, G::KeyRole});

    const bool showAll = dm->sf->showAllVersions();
    snap.rescue.fill(-1, rows);
    snap.excluded.fill(-1, rows);
    QVector<int> pending;               // rejected rows still to judge (off-store columns)
    /*  A row its category rejects by an EXCLUSION is not rescued: no other check in that
        category can bring it back, so it is not available to any of its items. It is
        recorded apart, so the excluded item can still say how many it removes. */
    auto judge = [&](int row, const std::function<QVariant(int)> &valueFor) {
        bool byExclusion = false;
        const int c = pred->soleRejectorColumn(valueFor, &byExclusion);
        if (c >= 0) (byExclusion ? snap.excluded : snap.rescue)[row] = c;
    };
    dm->rowStore.forEachRow(cells, [&](int row, const QVariant *val) {
        if (row >= rows || snap.inProxy.at(row)) return;
        if (row < snap.rowCount() && snap.row(row).hiddenRaw) return;
        if (!showAll && val[kVersionId].toInt() > 0
            && !dm->sf->versionsExpanded(VersionKey::sourceOf(val[kKey].toString())))
            return;
        if (!offStore.isEmpty()) { pending.append(row); return; }
        judge(row, [&](int column) {
            const int i = cellOf.value(column, -1);
            return i >= 0 ? val[i] : QVariant();
        });
    });

    // outside forEachRow: its callback must not call back into the store
    if (pending.isEmpty()) return;
    QVector<QVariant> val(cells.size());
    for (int row : std::as_const(pending)) {
        dm->rowStore.readRow(row, cells, val.data());
        judge(row, [&](int column) {
            const int i = cellOf.value(column, -1);
            if (i >= 0) return val.at(i);
            return dm->index(row, column).data(Qt::EditRole);
        });
    }
}

void BuildFilters::addVersionFacets(FilterSnapshot &snap, const FilterPredicatePtr &pred) const
{
/*
    The Avail of a version hidden in a collapsed group, per category: see
    FilterPredicate::collapsedVersionCountsFor for the rule. GUI thread, from addFacets.

    Collapsed versions are few, so they are found in one RowStore pass over two cells
    and then judged through the model: two predicate evaluations per category each.
*/
    if (dm->sf->showAllVersions()) return;          // nothing is collapsed
    QSet<int> columns;
    for (int c : std::as_const(snap.facetColumn)) if (c > 0) columns.insert(c);
    if (columns.isEmpty()) return;

    const int rows = snap.inProxy.size();
    const QVector<QPair<int, int>> cells{{G::PathColumn, G::VersionIdRole},
                                         {G::PathColumn, G::KeyRole}};
    QVector<QPair<int, QString>> hidden;            // row, master key
    dm->rowStore.forEachRow(cells, [&](int row, const QVariant *val) {
        if (row >= rows || snap.inProxy.at(row)) return;
        if (val[0].toInt() <= 0) return;                            // not a version
        if (row < snap.rowCount() && snap.row(row).hiddenRaw) return; // Masters only
        const QString master = VersionKey::sourceOf(val[1].toString());
        if (dm->sf->versionsExpanded(master)) return;  // open group: hidden by a filter
        hidden.append({row, master});
    });
    if (hidden.isEmpty()) return;

    static const FilterPredicate nothingFiltered;
    const FilterPredicate &p = pred ? *pred : nothingFiltered;
    for (const auto &h : std::as_const(hidden)) {
        const int mRow = dm->rowFromKey(h.second);
        if (mRow < 0) continue;
        auto version = [&](int column) { return dm->index(h.first, column).data(Qt::EditRole); };
        auto master = [&](int column) { return dm->index(mRow, column).data(Qt::EditRole); };
        QSet<int> counts;
        for (int c : std::as_const(columns))
            if (p.collapsedVersionCountsFor(version, master, c)) counts.insert(c);
        if (!counts.isEmpty()) snap.versionFacets.insert(h.first, counts);
    }
}

/*  Build a snapshot and hand it to the next run(). GUI thread only. */
void BuildFilters::publishSnapshot()
{
    auto out = makeSnapshot();
    QMutexLocker lock(&mutex);
    pendingSnap = out;
}

QMap<QString,int> BuildFilters::countSlot(const FilterSnapshot &snap, int slot,
                                         bool filtered, int facetColumn,
                                         bool excludedOnly) const
{
/*
    Count one category over the snapshot. "filtered" counts the rows the proxy
    admits plus, with facetColumn (the category's own column), the rows only that
    category rejects -- see addFacets; unfiltered counts every row except the
    hidden raw half of a raw+jpg pair. excludedOnly counts the rows only that
    category's exclusions reject.
*/
    QMap<QString,int> map;
    const int n = snap.rowCount();
    for (int i = 0; i < n; ++i) {
        if (abort) return map;
        const FilterSnapshotRow &r = snap.row(i);
        if (excludedOnly) { if (!snap.excludedFor(i, facetColumn)) continue; }
        else if (filtered ? !snap.countsFor(i, facetColumn) : r.hiddenRaw) continue;
        // past the fixed slots: a session category's value (FilterSnapshotRow::extra)
        if (slot >= FilterCat::SlotCount) map[r.extra.value(slot - FilterCat::SlotCount)]++;
        else map[r.v[slot]]++;
    }
    return map;
}

QMap<QString,int> BuildFilters::countKeywords(const FilterSnapshot &snap,
                                             bool filtered, int facetColumn,
                                             bool excludedOnly) const
{
    QMap<QString,int> map;
    const int n = snap.rowCount();
    for (int i = 0; i < n; ++i) {
        if (abort) return map;
        const FilterSnapshotRow &r = snap.row(i);
        if (excludedOnly) { if (!snap.excludedFor(i, facetColumn)) continue; }
        else if (filtered ? !snap.countsFor(i, facetColumn) : r.hiddenRaw) continue;
        /*  A row with no keyword counts on "No keywords", whose key is "" -- see
            Filters::addKeywordItems. */
        if (r.keywords.isEmpty()) map[QString()]++;
        for (const QString &k : r.keywords) map[k]++;
    }
    return map;
}

static QDate rowCaptureDate(const FilterSnapshotRow &r)
{
    if (r.v[FilterCat::Year].isEmpty()) return QDate();
    return QDate(r.v[FilterCat::Year].toInt(), r.v[FilterCat::Month].toInt(),
                 r.v[FilterCat::Day].toInt());
}

QDate BuildFilters::newestCaptureDate(const FilterSnapshot &snap) const
{
    QDate last;
    const int n = snap.rowCount();
    for (int i = 0; i < n; ++i) {
        if (abort) return QDate();
        const QDate d = rowCaptureDate(snap.row(i));
        if (d.isValid() && (!last.isValid() || d > last)) last = d;
    }
    return last;
}

QMap<QString,int> BuildFilters::countRecents(const FilterSnapshot &snap, const QDate &last,
                                            bool filtered) const
{
    QMap<QString,int> map;
    if (!last.isValid()) return map;
    QVector<QPair<QString, QDate>> windows;
    for (const QString &label : Filters::recentLabels())
        windows.append({label, Filters::recentStart(last, label)});
    const int n = snap.rowCount();
    for (int i = 0; i < n; ++i) {
        if (abort) return map;
        const FilterSnapshotRow &r = snap.row(i);
        if (filtered ? !snap.admitted(i) : r.hiddenRaw) continue;
        const QDate d = rowCaptureDate(r);
        if (!d.isValid() || d > last) continue;
        for (const auto &w : std::as_const(windows))
            if (d >= w.second) map[w.first]++;
    }
    return map;
}

void BuildFilters::updateUnfilteredSearchCount(const FilterSnapshot &snap, FilterOps &ops)
/*
    When the search text changes then the total unfiltered that both match and do not
    match may change. BuildFilters::update is called, which in turn, calls this function
    to update the unfiltered totals. BuildFilters::updateFilteredCounts() is also called,
    where the filtered totals are updated.
*/
{
    ops.append({FilterOp::SearchCount, countSlot(snap, FilterCat::Search, false),
                nullptr, false, QString()});
}

void BuildFilters::updateUnfilteredCounts(const FilterSnapshot &snap, FilterOps &ops)
{
/*
    Update the DataModel item counts in Filters from the snapshot. Used when
    images are deleted from a filtered dataset, or when the proxy baseline
    changes without a filter change (combineRawJpg toggled, rows added).

    The hidden raw member of each raw+jpg pair is skipped so the unfiltered
    totals match the proxy baseline.
*/
    if (debugBuildFilters) qDebug() << "BuildFilters::updateUnfilteredCounts";

    for (const Sink &s : sinks(snap)) {
        if (abort) return;
        /* Search is NOT counted here. It goes through updateSearchCategoryCount
           in updateUnfilteredSearchCount(), which run() calls alongside this --
           the search category has predefined items and its own sink. The
           original code built the search map here and then threw it away. */
        if (s.slot == FilterCat::Search) continue;
        ops.append({FilterOp::UnfilteredCount, countSlot(snap, s.slot, false),
                    s.item, false, QString()});
    }
    if (abort) return;
    ops.append({FilterOp::UnfilteredCount, countKeywords(snap, false),
                filters->keywords, false, QString()});

    /*  Most recent: the windows move with the set's newest date, so they are set here,
        where every row addition and removal reaches, with their totals. */
    if (abort) return;
    const QDate last = newestCaptureDate(snap);
    if (abort) return;
    FilterOp recent{FilterOp::RecentItems, countRecents(snap, last, false),
                    filters->recents, false, QString()};
    recent.date = last;
    ops.append(recent);

    ops.append({FilterOp::Update, {}, nullptr, false, QString()});
}

void BuildFilters::updateFilteredCounts(const FilterSnapshot &snap, FilterOps &ops)
{
/*
    Update the filtered item counts in Filters from the snapshot -- the rows the
    proxy currently admits.
*/
    if (debugBuildFilters) qDebug() << "BuildFilters::updateFilteredCounts";

    ops.append({FilterOp::SearchCount,
                countSlot(snap, FilterCat::Search, true,
                          snap.facetColumn.value(filters->search, -1)),
                nullptr, true, QString()});

    for (const Sink &s : sinks(snap)) {
        if (abort) return;
        if (s.slot == FilterCat::Search) continue;   // handled above
        const int fc = snap.facetColumn.value(s.item, -1);
        ops.append({FilterOp::FilteredCount, countSlot(snap, s.slot, true, fc),
                    s.item, false, QString(),
                    countSlot(snap, s.slot, true, fc, true)});
    }
    if (abort) return;
    const int kfc = snap.facetColumn.value(filters->keywords, -1);
    ops.append({FilterOp::FilteredCount, countKeywords(snap, true, kfc),
                filters->keywords, false, QString(),
                countKeywords(snap, true, kfc, true)});

    /*  Most recent: the rows the proxy admits in each window. Its checks are queries
        with no column of their own, so there is no facet to add back (as for Queries). */
    if (abort) return;
    const QDate last = newestCaptureDate(snap);
    if (abort) return;
    ops.append({FilterOp::FilteredCount, countRecents(snap, last, true),
                filters->recents, false, QString()});

    ops.append({FilterOp::Update, {}, nullptr, false, QString()});
    ops.append({FilterOp::MenuUpdate, {}, nullptr, false,
                "BuildFilters::updateFilterCounts"});
}

void BuildFilters::updateCategoryItems(const FilterSnapshot &snap, FilterOps &ops)
{
/*
    Called when a category item has been edited.  The old name is removed from the
    category items, the new one is appended and the items are resorted.  The item
    counts for this category only are updated.

    Example:
    BuildFilters::updateCategory(category, BuildFilters::NoAfterAction)
    Run
    BuildFilters::updateCategoryItems
    BuildFilters::done

    Call with BuildFilters::NoFilterChange to prevent a SortFilter update.
*/
    if (G::isLogger || G::isFlowLogger) qDebug() << "BuildFilters::updateCategory";
    if (debugBuildFilters)
    {
        qDebug()
            << "BuildFilters::updateCategory"
            << "action =" << action
               ;
    }

    /*  Map the edited category onto its snapshot slot and its tree item. The
        counts come from the snapshot like every other pass, so an edited value
        is keyed the same way the category list keyed it -- this used to read
        the model directly and WITHOUT trimming, so a value with stray
        whitespace could appear as a second, near-identical item. */
    int slot = -1;
    QTreeWidgetItem *cat = nullptr;
    switch (category) {
    case Category::PickEdit:    slot = FilterCat::Pick;    cat = filters->picks;    break;
    case Category::RatingEdit:  slot = FilterCat::Rating;  cat = filters->ratings;  break;
    case Category::LabelEdit:   slot = FilterCat::Label;   cat = filters->labels;   break;
    case Category::TitleEdit:   slot = FilterCat::Title;   cat = filters->titles;   break;
    case Category::CreatorEdit: slot = FilterCat::Creator; cat = filters->creators; break;
    case Category::CompareEdit: slot = FilterCat::Compare; cat = filters->compare;  break;
    case Category::BurstEdit:   slot = FilterCat::Burst;   cat = filters->bursts;   break;
    case Category::AvailabilityEdit:
        slot = FilterCat::Availability; cat = filters->availability; break;
    case Category::KeywordEdit: {
        /*  No slot: keywords are the one category counted from the row's LIST rather
            than from a single column, so the ops are appended here and this returns. */
        ops.append({FilterOp::CategoryItems, countKeywords(snap, false),
                    filters->keywords, false, QString()});
        if (abort) return;
        const int kfc = snap.facetColumn.value(filters->keywords, -1);
        ops.append({FilterOp::FilteredCount, countKeywords(snap, true, kfc),
                    filters->keywords, false, QString(),
                    countKeywords(snap, true, kfc, true)});
        return;
    }
    case Category::MissingThumbEdit:
        // no snapshot slot: the MissingThumb category is not built (see sinks())
        return;
    case Category::SessionEdit: {
        // the snapshot names its session categories; the target's slot is its index
        const int i = snap.extraItems.indexOf(sessionTarget);
        if (i < 0) return;
        slot = FilterCat::SlotCount + i;
        cat = sessionTarget;
        break;
    }
    }
    if (slot < 0 || cat == nullptr) return;

    // update filter list and unfiltered counts
    ops.append({FilterOp::CategoryItems, countSlot(snap, slot, false),
                cat, false, QString()});
    if (abort) return;

    // update filtered counts for category
    const int fc = snap.facetColumn.value(cat, -1);
    ops.append({FilterOp::FilteredCount, countSlot(snap, slot, true, fc),
                cat, false, QString(), countSlot(snap, slot, true, fc, true)});

    ops.append({FilterOp::MenuUpdate, {}, nullptr, false,
                "BuildFilters::updateCategory"});
}

void BuildFilters::updateZeroCountCheckedItems(QTreeWidgetItem *cat, int dmColumn)
{
/*
    If a category item is checked, so the datamodel is being filtered on this item, and then
    all the datamodel rows with the item value are changed, then the updated proxy filter will
    be null because the filter item is still checked.

    For example:
        - make some picks
        - filter on picked (check filter pick item)
        - select all
        - unpick
    This results in the picked filter item still being checked, but no longer visible, and a
    null proxy filter.

    This function iterates through all checked items in the category, and if the datamodel
    count for the item is zero, unchecks the item.

    This function should be called before invoking MW::filterChange().
    This function executes in the gui thread.
*/
    if (debugBuildFilters)
    {
        qDebug() << "BuildFilters::zeroCountCheckedItems";
    }

    QMap<QString,int> map;
    int rows = dm->sf->rowCount();

    // get datamodel filtered counts for category (ie picks)
    for (int row = 0; row < rows; row++) {
        if (abort) return;
        map[dm->sf->index(row, G::PickColumn).data().toString().trimmed()]++;
    }

    filters->updateZeroCountCheckedItems(map, cat);
}

//void BuildFilters::updateCategoryItems(QTreeWidgetItem *category, int dmColumn)
//{
///*
//    Dynamically update the filter if items in a category have by changed in the datamodel;
//    For example, if visCmpImages updates the datamodel colum "compare" then the compare
//    filter, which may have only contained the item = false, could now also have item = true.

//    Example:
//    buildFilters->updateCategoryItems(filters->compare, G::CompareColumn);
//    filterChange();     // update filter counts
//*/
//    QMap<QString,int> map;
//    for (int row = 0; row < dm->rowCount(); row++)
//        map[dm->index(row, dmColumn).data().toString().trimmed()]++;
//    qDebug() << "BuildFilters::updateCategoryItems  map =" << map;
//    filters->addCategoryItems(map, category);
//}

void BuildFilters::appendUniqueItems(const FilterSnapshot &snap, FilterOps &ops)
{
/*
    After a new folder, when the filter panel becomes visible, the DataModel unique
    items and counts are generated here from the snapshot.
*/
    if (debugBuildFilters) qDebug() << "BuildFilters::appendUniqueItems";

    const QVector<Sink> sink = sinks(snap);
    // 100% spread over the categories plus keywords
    const double progressInc = 100.0 / (sink.size() + 1);

    // search carries predefined items that are always shown, so it has its own sink
    emit buildStage("search");
    ops.append({FilterOp::SearchCount, countSlot(snap, FilterCat::Search, false),
                nullptr, false, QString()});
    time("Initialize search count");
    emit updateProgress(progress += progressInc);

    for (const Sink &s : sink) {
        if (abort) return;
        if (s.slot == FilterCat::Search) continue;      // handled above
        emit buildStage(s.name);
        ops.append({FilterOp::AddItems, countSlot(snap, s.slot, false),
                    s.item, false, QString()});
        time(QString("Initialize %1").arg(s.name));
        emit updateProgress(progress += progressInc);
    }

    if (abort) return;
    emit buildStage("keywords");
    ops.append({FilterOp::AddItems, countKeywords(snap, false),
                filters->keywords, false, QString()});
    time("Initialize keywords");
    emit updateProgress(progress += progressInc);
}

void BuildFilters::time(QString msg)
{
    if (!reportTime) return;
    int ms = buildFiltersTimer.elapsed();
    msTot += ms;
    msg.resize(25, ' ');
    qDebug() << "BuildFilters::time"
             << msg
             << ms << "ms"
             << msTot << "total ms so far"
                ;
    buildFiltersTimer.restart();
}

/*  HAND THE RECORDED OPS TO THE GUI THREAD.

    Inline when the caller already IS the GUI thread -- updateCategory(runSync)
    calls run() directly precisely so the tree is updated BEFORE the caller goes
    on to MW::filterChange, and deferring it there would reintroduce the
    use-after-free that runSync exists to prevent.

    Otherwise the batch is stashed and a queued call posted. It is NOT a
    BlockingQueuedConnection: abortProcessing() calls wait() from the GUI
    thread, so a worker blocking on the GUI thread would deadlock against it.
*/
void BuildFilters::dispatchOps(FilterOps &ops)
{
    if (ops.isEmpty()) return;

    if (G::isGuiThread()) {
        applyOps(ops);
        return;
    }
    {
        QMutexLocker lock(&mutex);
        pendingOps += ops;
    }
    QMetaObject::invokeMethod(this, [this]() { flushOps(); }, Qt::QueuedConnection);
}

/*  Drain whatever the worker stashed. Runs on the GUI thread, either from the
    posted call above or synchronously from abortProcessing(), which drains
    before letting a new build start so a batch cannot be applied to a tree that
    has since been reset. Swapping under the mutex makes a double call harmless.
*/
void BuildFilters::flushOps()
{
    if (!G::isGuiThread()) return;
    FilterOps ops;
    {
        QMutexLocker lock(&mutex);
        ops.swap(pendingOps);
    }
    applyOps(ops);
}

void BuildFilters::applyOps(const FilterOps &ops)
{
    /*  TIMED UNDER G::isPerfProbe. Applying ops creates QTreeWidgetItems and updates
        counts on the GUI thread, once per category and once per item; at 43,000 rows that
        is the shape that already produced one 56-second stall (see "The Filter Tree
        Recompiled Once Per Item"). */
    const bool probeBig = G::isPerfProbe;
    QElapsedTimer aoTimer;
    if (probeBig) aoTimer.start();

    /*  Every branch below mutates the Filters QTreeWidget or its items. Both
        callers already check, but the guard is what keeps the invariant true
        if a third one is ever added -- this whole class exists because those
        calls used to run on the worker thread. */
    if (!G::isGuiThread()) {
        G::issue("Warning", "applyOps called off the GUI thread",
                 "BuildFilters::applyOps");
        return;
    }

    /*  The ops were recorded off the GUI thread; THIS is where they turn into tree items,
        one per unique value, and at catalog-scope row counts it is the longest single
        stretch of the build. It does not return to the event loop, so it says so first.
        A no-op unless the message pane is up -- see MW::setCentralProgressMessage. */
    emit buildStage("updating the panel");

    for (const FilterOp &op : ops) {
        switch (op.kind) {
        case FilterOp::SearchCount:
            filters->updateSearchCategoryCount(op.map, op.flag);
            break;
        case FilterOp::AddItems:
            filters->addCategoryItems(op.map, op.item);
            break;
        case FilterOp::UnfilteredCount:
            filters->updateUnfilteredCountPerItem(op.map, op.item);
            break;
        case FilterOp::FilteredCount:
            filters->updateFilteredCountPerItem(op.map, op.item, op.excluded);
            break;
        case FilterOp::CategoryItems:
            filters->updateCategoryItems(op.map, op.item);
            break;
        case FilterOp::RecentItems:
            filters->setRecentItems(op.date, op.map);
            break;
        case FilterOp::Update:
            filters->update();
            break;
        case FilterOp::TextColor:
            filters->setEachCatTextColor();
            break;
        case FilterOp::MenuUpdate:
            emit updateFilterMenu(op.src);
            break;
        case FilterOp::Done:
            done();
            break;
        }
    }
    if (probeBig)
        qDebug().noquote() << "[PERF] BuildFilters::applyOps" << aoTimer.elapsed()
                           << "ms  ops =" << ops.size();


}

void BuildFilters::run()
{
    idle = false;
    abort = false;

    /*
        THE ACTION THIS RUN WAS ASKED FOR, CAPTURED ONCE.

        `action` is a plain member set on the GUI THREAD and read here on the worker.
        BuildFilters::updateCategory sets it to UpdateCategory immediately after calling
        abortProcessing(), so a full Reset already in flight has the value describing it
        REPLACED underneath it -- and then decides what to do, and reports what it did,
        against somebody else's request. That is what made the first attempt at the
        aborted-build recovery below do nothing: by the time run() reached its check the
        member said UpdateCategory, so the Reset that had just cleared the tree and been
        cut short never reported itself.

        Reading it once is also the fix for the switch: a run should carry out the request
        it started on, not whichever request happens to have arrived by the time it
        reaches a given line.
    */
    const Action ranAction = action;
    if (G::isLogger || G::isFlowLogger)
        G::log("BuildFilters::run", "afteraction = " + QString::number(afterAction));
    if (debugBuildFilters)
    {
        /* Deliberately does NOT print filters->filtersBuilt: run() touches
           nothing on the Filters widget, and a debug line is not a reason to
           make that untrue. */
        qDebug()
            << "BuildFilters::run"
            << "action =" << action
               ;
    }

    if (reportTime) {
        msTot = 0;
        buildFiltersTimer.restart();
    }

    /*  The counting is the only part that belongs on this thread. It reads the
        snapshot and RECORDS what the Filters tree should be told; the tree
        itself is touched on the GUI thread by applyOps. */
    /*  Take our own reference to the snapshot the entry point published. Held
        for the whole run, so a snapshot taken on the GUI thread meanwhile
        builds a separate object and cannot pull this one out from under us. */
    std::shared_ptr<const FilterSnapshot> snapshot;
    {
        QMutexLocker lock(&mutex);
        snapshot = pendingSnap;
    }
    if (!snapshot) snapshot = std::make_shared<FilterSnapshot>();

    /*
        AN EMPTY SNAPSHOT MUST NOT EMPTY THE CATEGORIES, and until now it did.

        A category is rebuilt from the counts this run produces: updateCategoryItems
        removes every item the count map does not mention, and updateKeywordItems deletes
        the whole keyword subtree and remakes it from the map. So a snapshot with NO ROWS
        does not mean "nothing to update", it means "delete everything" -- the Filters
        panel comes back with Titles, Keywords and Creators empty and greyed by
        setEachCatTextColor's childCount() == 0 test, and nothing repairs it until the
        user switches scope. That was reported three times.

        A SNAPSHOT CAN BE EMPTY WHILE THE MODEL IS NOT. makeSnapshot returns an empty one
        when dm is null, and reads dm->rowCount() at the instant it runs -- and
        DataModel::addCatalogRows fills the model in BATCHES from pendingCatalogRows, so
        there is a window in every catalog load where the model has few rows or none.
        Anything that rebuilds a category inside that window used to wipe it.

        THE TEST IS THE MODEL, NOT THE SNAPSHOT. A folder that genuinely holds no images
        must still clear the tree -- that is a real empty, and a Reset on it is correct.
        What cannot be right is a snapshot claiming zero rows while the datamodel holds
        thousands, and that is the only case skipped here.

        SKIPPING LEAVES THE TREE STALE, WHICH IS THE RIGHT FAILURE: stale is recoverable
        and self-correcting -- the next rebuild replaces it -- where empty is neither.
    */
    if (snapshot->isEmpty() && dm != nullptr && dm->rowCount() > 0) {
        G::issue("Warning",
                 QString("Filter rebuild skipped: snapshot held 0 rows but the datamodel "
                         "holds %1 (action %2). The category tree was left as it was.")
                     .arg(dm->rowCount()).arg(static_cast<int>(action)),
                 "BuildFilters::run");
        /*  Finished the way an ordinary run finishes -- the Done op and the same two
            lines -- so nothing downstream is left waiting on a build that decided not to
            build. The proxy suspension taken in updateCategory is lifted by the caller's
            filterChange, exactly as on the normal path. */
        FilterOps done;
        done.append({FilterOp::Done, {}, nullptr, false, QString()});
        dispatchOps(done);
        setIdle();
        emit stopped("BuildFilters");
        return;
    }

    const FilterSnapshot &snap = *snapshot;

    FilterOps ops;

    switch (ranAction) {
    case Action::Reset:
        if (!abort) appendUniqueItems(snap, ops);
        /*  UNFILTERED COUNTS FOR THE ITEMS ADDITEMS SKIPS. Filters::addCategoryItems
            drops a value that is already an item -- the predefined Picks, Ratings and
            Labels items, and anything a non-reset build kept -- so those items never
            get a total from AddItems. MW::buildFiltersWhenModelReady used to fill them
            by calling recount() on the GUI thread straight after build(): both counting
            passes again over every row, ~250-430 ms of the post-load stall at 148,567
            rows (sampled). Done here instead, on this thread, and AFTER AddItems, so it
            reaches every item rather than only the ones that existed when recount ran. */
        if (!abort) updateUnfilteredCounts(snap, ops);
        [[fallthrough]]; // deliberate fall-through
    case Action::UpdateCounts:
        if (!abort) {
            updateFilteredCounts(snap, ops);
            updateUnfilteredSearchCount(snap, ops);
        }
        break;
    // proxy baseline changed (combineRawJpg toggle, rows added/removed)
    case Action::UpdateAllCounts:
        if (!abort) {
            updateUnfilteredCounts(snap, ops);
            updateUnfilteredSearchCount(snap, ops);
            updateFilteredCounts(snap, ops);
        }
        break;
    // category item edited
    case Action::UpdateCategory:
        // no change to SortFilter
        //afterAction = AfterAction::NoFilterChange;
        if (!abort) updateCategoryItems(snap, ops);
        break;
    }

    if (!abort) ops.append({FilterOp::TextColor, {}, nullptr, false, QString()});

    /*  done() closes the build (re-enables the panel, sets filtersBuilt, fires
        the afterAction). It runs LAST, on the GUI thread, after the tree has
        actually been updated -- it used to run here, before the GUI had seen
        anything, which is why finishedBuildFilters could reach MW while the
        panel still held the previous folder's items. */
    ops.append({FilterOp::Done, {}, nullptr, false, QString()});

    dispatchOps(ops);

    setIdle();

    /*
        AN ABORTED RESET LEAVES THE TREE CLEARED AND ONLY PARTLY REFILLED, SO IT MUST RUN
        AGAIN.

        BuildFilters::build calls Filters::startBuildFilters, which calls
        removeChildrenDynamicFilters -- every dynamic category is emptied BEFORE the
        refill starts. The refill then walks the categories in creation order and checks
        `abort` as it goes, and abortProcessing() is called at the top of every
        updateCategory. So anything that asks for a category update while a full build is
        in flight stops it partway, and the categories after that point stay empty: on the
        reported failure they were ISO, Titles, Keywords, Creators, Availability and
        Duplicates -- exactly the tail of createDynamicFilters, with everything up to
        Focal lengths intact.

        NOTHING PUT THEM BACK. The update that did the aborting fills its OWN category and
        returns, so the rest stayed empty until the user switched scope. The panel showed
        them greyed, which reads as "disabled" and was reported three times as such.

        THE ABORT ITSELF IS CORRECT -- a newer request supersedes an older one. What is
        wrong is treating a half-cleared tree as a resting place, so the abort is reported
        and the build re-run. Not from here: this runs on the worker thread, and the
        restart has to happen on the GUI thread once the churn that caused the abort has
        settled.
    */
    if (abort && ranAction == Action::Reset) emit abortedAfterClearing();

    emit stopped("BuildFilters");

    /* elapsed time
    qDebug() << "BuildFilters::run"
             << buildFiltersTimer.elapsed() << "ms"
             << "Rows:" << dmRows
             << "Src:" << dm->currentFolderPath
                ;
                  //*/
}
