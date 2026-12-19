#include "Main/mainwindow.h"
#include "Utilities/msgbox.h"
#include "Utilities/editprogress.h"
#include "Utilities/waitcursor.h"
#include "Metadata/keywordpaths.h"
#include "Utilities/versionkey.h"
#include "Utilities/panelbuttonbar.h"

/*  *******************************************************************************************

    FILTERS & SORTING

    Filters have two types:

        1. Metadata known by the operating system (name, suffix, size, modified date)
        2. Metadata read from the file by Winnow (ie cameera model, aperture, ...)

    When a folder is first selected only type 1 information is known for all the files in the
    folder unless the folder is small enough so all the files were read in one pass. Filtering
    and sorting can only occur when the filter item is known for all the files. This is
    tracked by G::allMetadataAttempted.

    Type 2 Filtration steps:

        * Make sure all metadata has been loaded for all files
        * Build the filters
        * Filter based on criteria selected
*/

void MW::filterDockTabMousePress()
{
    if (G::isLogger) G::log("MW::filterDockVisibilityChange");
    /*
    qDebug() << "MW::filterDockTabMousePress"
             << "filterDock->isVisible() =" << filterDock->isVisible()
             << "filters->filtersBuilt =" << filters->filtersBuilt
        ; //*/

    /*  QUEUED, BECAUSE THE PRESS ARRIVES BEFORE THE TAB SWITCH. MW::eventFilter sees
        the MouseButtonPress before QTabBar handles it, so filterDock is still hidden
        here, and buildFiltersWhenModelReady's lazy-build gate (!filterDock->isVisible())
        returned without building. A folder loaded with another tab showing (Folders)
        then left every dynamic category empty and greyed for good: only Places, which is
        not built from the model, had items. Run after the switch instead. A load still running
        builds them itself at MW::folderChangeCompleted, now that the panel is visible. */
    if (filters->filtersBuilt || filters->buildingFilters) return;
    QTimer::singleShot(0, this, [this, inst = dm->instance.load()]{
        if (G::isLoadRunning || filters->filtersBuilt || filters->buildingFilters) return;
        buildFiltersWhenModelReady(inst);
    });
//    if (filterDock->isVisible() && !filters->filtersBuilt) {
//        buildFilters->build();
//    }
}

void MW::filterOnColumn()
{
/*
    "Filter on..." -- offer every datamodel column whose value is text or a number and
    that is not already a category, and add the chosen one to the bottom of the Filters
    panel for the rest of the session. See Filters::addSessionCategory.

    EVERY COLUMN, INCLUDING THE DIAGNOSTIC ONES. Ordinary columns are listed first, then
    the geek columns (the ones the table hides unless asked), marked "(diagnostic)". A
    column RowStore does not hold is read through DataModel::data by the snapshot (see
    BuildFilters::makeSnapshot), so it is offered too.

    WHAT IS LEFT OUT, and only this: column 0 (the icon), LIST columns (keywords, folder
    paths -- a row carries several values, which a one-value-per-row category cannot
    count; the Keywords and Folders categories are built for them), the ICC profile
    bytes, and columns that already have a category. A header name that collides with a
    category's (the search text column is also called "Search") gets " column"
    appended, because save()/restore() key on the name.

    A COLUMN WITH A VALUE PER IMAGE (file name, size, created) is allowed, but it asks
    first: its category would hold one item per image, and building thousands of tree
    items takes a while and filters little.
*/
    if (G::isLogger) G::log("MW::filterOnColumn");

    static const QSet<int> kNotOffered {
        G::PathColumn, G::KeywordsColumn, G::KeywordPathsColumn, G::KeywordsAllColumn,
        G::FolderPathsAllColumn, G::ICCBufColumn
    };

    const QList<int> taken = filters->categoryColumns();
    const QStringList takenNames = filters->categoryNames();
    QMap<QString, int> ordinary, diagnostic;    // label -> column; QMap sorts the labels
    for (int c = 0; c < G::TotalColumns; ++c) {
        if (kNotOffered.contains(c) || taken.contains(c)) continue;
        QString name = dm->headerData(c, Qt::Horizontal, Qt::DisplayRole)
                           .toString().trimmed();
        if (name.isEmpty()) continue;
        if (takenNames.contains(name, Qt::CaseInsensitive)) name += " column";
        if (dm->headerData(c, Qt::Horizontal, G::GeekRole).toBool())
            diagnostic.insert(name + " (diagnostic)", c);
        else
            ordinary.insert(name, c);
    }
    const QStringList labels = ordinary.keys() + diagnostic.keys();
    if (labels.isEmpty()) {
        G::popup->showPopup("Every column that can be filtered on already has a category.");
        return;
    }

    bool ok = false;
    const QString label = InputBox::getItem(
        this, "Filter on",
        "Add a filter category for this column.\n"
        "It stays in the Filters panel until Winnow quits.",
        labels, 0, false, &ok);
    if (!ok || label.isEmpty()) return;
    const int column = ordinary.contains(label) ? ordinary.value(label)
                                                : diagnostic.value(label);
    QString name = label;
    name.remove(" (diagnostic)");

    // how many items the category would hold
    const int rows = dm->rowCount();
    QSet<QString> distinct;
    for (int row = 0; row < rows; ++row)
        distinct.insert(dm->index(row, column).data().toString().trimmed());
    if (distinct.size() > 1000) {
        const QString msg = QString("%1 has %2 different values among %3 images, so its "
                                    "category would list about one item per image and "
                                    "may take a while to build.\n\nAdd it anyway?")
                                .arg(name, QLocale().toString(distinct.size()),
                                     QLocale().toString(rows));
        if (MsgBox::question(this, "Filter on", msg) != QMessageBox::Yes) return;
    }

    QTreeWidgetItem *cat = filters->addSessionCategory(column, name);
    // fill it now if the panel is built; otherwise the next build fills it with the rest
    buildFilters->updateSessionCategory(cat);
    cat->setExpanded(true);
    filters->scrollToItem(cat, QAbstractItemView::PositionAtTop);
}

void MW::updateAllFilters()
{
/*
    Filter > Rebuild filters: the escape hatch for a Filters tree that has drifted from
    the loaded images. Every edit already updates its own category (updateCategory,
    recount), so this should never be needed; it is here for when it is.

    A REAL REBUILD, NOT build(). build() returns at once when the filters are built,
    which is always by the time a user can click, so the old "Force update" did nothing.
    rebuild() drops every dynamic item and builds them again on the worker.

    THE CHECKS SURVIVE, through the path applyModelChange uses: save them, rebuild, and
    restoreFiltersAfterFolderChange puts them back on finishedBuildFilters and re-runs
    filterChange. restoreKeepsMissing because the set is the same one: a checked value
    that has no images left stays checked, showing nothing, rather than silently
    widening the view.
*/
    if (G::isLogger) G::log("MW::updateAllFilters");
    if (!filters || !buildFilters) return;
    if (G::isModifyingDatamodel || G::isLoadRunning || G::stop) {
        if (G::popup)
            G::popup->showPopup(tr("Filters cannot be rebuilt while images load."));
        return;
    }
    if (filters->buildingFilters) {
        if (G::popup) G::popup->showPopup(tr("The filters are already being built."));
        return;
    }
    if (!restoreFiltersPending) {
        filters->save();
        restoreFiltersPending = true;
        restoreKeepsMissing = true;
    }
    if (G::popup) G::popup->showPopup(tr("Rebuilding filters..."));
    filters->holdPaint(true, "MW::updateAllFilters");      // see applyModelChange
    buildFilters->rebuild();
}

void MW::updateFilterMenu(QString source)
{
/*
    Signalled from BuildFilters::updateCategoryItems and
    BuildFilters::updateFilteredCounts.

    After a filters recount enable/disable filter menu items based on whether they
    are still in the proxy datamodel (dm->sf):

    Disable filter menu items that are not in the filter menu and have a sf count = 0
    Enable filter menu items that are in the filter menu and have a sf count > 0
*/
    if (G::isLogger) G::log("MW::updateFilterMenu");
    // qDebug() << "MW::updateFilterMenu source =" << source;

    auto f = [this](const QString &name) {
        return filters->isPredefinedNonZeroCount(name);
    };

    // picks
    filterPickAction->setEnabled(f("Picked"));

    // ratings
    filterRating1Action->setEnabled(f("1"));
    filterRating2Action->setEnabled(f("2"));
    filterRating3Action->setEnabled(f("3"));
    filterRating4Action->setEnabled(f("4"));
    filterRating5Action->setEnabled(f("5"));

    // color labels
    filterRedAction->setEnabled(f("Red"));
    filterYellowAction->setEnabled(f("Yellow"));
    filterGreenAction->setEnabled(f("Green"));
    filterBlueAction->setEnabled(f("Blue"));
    filterPurpleAction->setEnabled(f("Purple"));
}

void MW::filterChange(QString source)
{
/*
    All filter changes should be routed to here as a central clearing house.

    - the datamodel instance is incremented
    - the datamodel proxy filter is refreshed
    - the filter panel counts are updated
    - pick, rating and label 0 count disabled, rest enabled
    - the current index is updated
    - any prior selection that is still available is set
    - the image cache is rebuilt to match the current filter
    - the thumb and grid first/last/thumbsPerPage parameters are recalculated
      and icons are loaded if necessary.

    Save and recover selection is not required for filter operations.  It is
    required for sorting operations.
*/

    IngestProbe::Scope _ip("MW::filterChange");
    QString srcFun = "MW::filterChange";
    if (G::isLogger || G::isFlowLogger) G::log("MW::filterChange  Src: ", source);
    // qDebug() << "MW::filterChange" << "called from:" << source;

    /*
        A LATCH MUST BE RELEASED ON EVERY PATH OUT, and these two returns did not release
        it. Callers suspend proxy filtering before rebuilding a filter category and rely
        on this function to lift it again -- MW::setRating, setColorClass, togglePick,
        applyKeywordsToSelection and BuildFilters::updateCategory itself all do it. The
        lift is at the bottom of this function, below both of these returns, so either
        one left suspendFiltering TRUE for the rest of the session and every later filter
        change was accepted, compiled, and then silently ignored by filterAcceptsRow.

        The symptom is filtering that works once and then stops: unchecking an item does
        nothing, checking a different category does nothing, and the status bar keeps
        reporting the old count. Nothing reports an error because nothing failed -- the
        proxy was told not to filter and did as it was told.

        G::stop makes the window wide. It is a transient teardown latch that MW::stop
        sets and clears around EVERY folder change, so any category rebuild that lands in
        that window used to disable filtering permanently. A big catalog scope widens it
        further, because everything takes longer.

        Lifting here is safe: filterAcceptsRow evaluates a COMPILED FilterPredicate
        (Datamodel/filterpredicate.h) and no longer walks the tree items the suspension
        was originally protecting it from.
    */
    /*
        THE GATE IS "IS A LOAD RUNNING", NOT "HAS EVERY ROW BEEN READ".

        It was G::allMetadataAttempted, and that flag does not mean what this needs.
        DataModel::addMetadataForItem republishes it on EVERY metadata read as
        isMetaReadFinished() -- metadataAttemptedCount >= rowCount() -- and
        MW::refreshStaleRows (the scroll-in verification) clears stale rows back to
        MetaNotAttempted, which DECREMENTS that counter. So one stale row found while
        scrolling flipped the flag false and silently disabled the whole filter panel:
        the checkbox toggled, because QTreeWidget does that itself, and nothing else
        happened. In a catalog scope it did not recover on its own, because every filter
        change moves the visible window and the verifier then finds more stale rows.

        G::isLoadRunning is set by the two paths that actually BUILD the model
        (MW::folderSelectionChange, MW::loadCatalogScope) and cleared when the load
        completes; refreshStaleRows does not touch it. (G::isModifyingDatamodel alone was
        not enough: a replacing load's stop() clears it at once -- see G::isLoadRunning.) That is the distinction that
        matters -- the model is fully populated while a handful of its rows are re-read,
        and filtering it is perfectly well defined. A row whose metadata has not landed
        does not match an active filter, and BuildFilters re-runs when it does.
    */
    if (G::isModifyingDatamodel || G::isLoadRunning || G::stop) {
        dm->sf->suspend(false, "MW::filterChange early return");
        return;
    }

    // the state this change settles on, for the panels' Previous / Next
    recordFilterHistory();

    // before the invalidate below, so the opened groups are in this filter pass
    expandVersionsForCollectionFilter();

    /*  BOTH SCOPES FILTER THE PROXY NOW, and this gate is gone.

        It existed because the Catalog tree used to hold the CATALOG's values, queried
        from the index rather than read from the loaded rows, and its checkboxes described
        a search that RELOADED the model rather than a filter over it. Running the proxy
        over values the datamodel had never heard of would have narrowed the loaded set to
        nothing.

        That is no longer what a catalog scope is: the whole catalog is loaded, so the
        datamodel's own categories ARE the library's, and checking one means exactly what
        it means in a folder. The visible failure of the old arrangement was that
        filtering on a day rebuilt the tree from that day alone -- every other value
        vanished instead of the category head turning yellow. */

    /*  TIMED, because this now runs in catalog scope too and a catalog scope is 43,000
        rows: an invalidate walks every one of them through filterAcceptsRow, and anything
        that calls this repeatedly during a rebuild would be a stall the early return used
        to hide. */
    QElapsedTimer fcTimer;
    /*  PHASE TIMER, because "MW::filterChange took 4 seconds" does not say which of the
        six things it does was the four seconds. Each phase reports the time SINCE the
        previous one, so the numbers add up to the total below. */
    QElapsedTimer phTimer;
    QStringList phases;
    auto phase = [&](const QString &name) {
        if (!G::isPerfProbe) return;
        phases << QString("%1=%2").arg(name).arg(phTimer.restart());
    };
    if (G::isPerfProbe) {
        fcTimer.start();
        phTimer.start();
        dm->probeSnapRebuilds = 0;
        dm->probeSnapNs = 0;
    }

    /*  ONE ACCESSIBILITY REBUILD FOR THE WHOLE FILTER CHANGE, not one per row-insertion
        block and one per deferred view layout. See G::A11ySuspend for the measurement and
        for why the guard has to cover scrollToCurrentRowIfNotVisible as well: the views'
        deferred layout -- with the accessibility notification it carries -- is executed
        from inside that function, by the visualRect and indexAt calls that measure cell
        visibility. */
    G::A11ySuspend a11ySuspend;

    // increment the dm->instance.  This is necessary to ignore any updates to ImageCache
    // and MetaRead for the prior datamodel filter.
    dm->newInstance("filterChange: " + source);

    // if filter change source is the filter panel then sync menu actions isChecked property
    if (source == "Filters::itemClickedSignal") syncActionsWithFilters();

    QApplication::setOverrideCursor(WaitCursor::Get());

    // prevent unwanted fileSelectionChange()
    isFilterChange = true;

    // save existing selection
    sel->save("MW::filterChange");

    // what each icon view shows at its top-left, to hold the view there afterwards
    const IconView::TopAnchor thumbAnchor = thumbView ? thumbView->topAnchor(groupToggleKey)
                                                      : IconView::TopAnchor();
    const IconView::TopAnchor gridAnchor = gridView ? gridView->topAnchor(groupToggleKey)
                                                    : IconView::TopAnchor();

    /*  The rows shown before the change, to tell a real filtration change from a refilter
        that showed the same rows (tagging a selection). Flushed so it is the proxy as it
        stands, not one a coalesced rebuild has yet to catch up with. */
    dm->flushProxySnapshot();
    const ProxySnapshotPtr rowsBefore = dm->proxySnapshot();

    /* refresh the proxy sort/filter, which updates the selectionIndex, which
    triggers a scroll event and MetaRead updates the icons and thumbnails */

    dm->sf->suspend(false, "MW::filterChange");
    dm->sf->filterChange("MW::filterChange"); // crash (removed wait in SortFilter::filterChange)
    phase("sfFilter");

    // update filter panel image count by filter item
    buildFilters->update();
    phase("buildFilters");

    /*  RECOVER THE SORT ONLY IF IT NEEDS RECOVERING. This called sortChange
        unconditionally, and sortChange re-sorts through QSortFilterProxyModel::sort,
        which does NOT early-out on a column and order it is already sorted by -- it
        re-sorts all 43,000 rows and emits layoutChanged to three views, then saves and
        recovers the selection and refreshes the icons on top. Measured at 0.6 to 3.9
        seconds per filter change, for an order that had not changed.

        NOTHING WAS RECOVERING. Filtering does not disturb the sort: the proxy runs with
        dynamicSortFilter TRUE in steady state (it is turned off only for the duration of
        a batched folder load and put back by restoreProxySortAfterLoad), so the rows
        invalidateRowsFilter brings back are inserted in sorted position as they arrive.
        The one thing sortChange did that the phases after here rely on is currentSfRow,
        which is cheap to keep on its own. A sort the proxy is genuinely NOT holding --
        after a load, a workspace, or a menu sort -- still goes through sortChange as
        before, because the guard tests what the proxy actually has. */
    const Qt::SortOrder wantOrder = isReverseSort ? Qt::DescendingOrder : Qt::AscendingOrder;
    if (dm->sf->sortColumn() == sortColumn && dm->sf->sortOrder() == wantOrder) {
        dm->currentSfRow = dm->sf->mapFromSource(dm->currentDmIdx).row();
    }
    else {
        sortChange("filterChange");
    }
    phase("sort");

    // allow fileSelectionChange()
    isFilterChange = false;

    // update the status panel filtration status
    updateStatusBar();
    updateStatus(true, "", "MW::filterChange");
    phase("status");

    // Reject unpicked, clear picks needs a pick in the filtered view
    updatePickDependentActions();

    // if filter has eliminated all rows so nothing to show
    if (!dm->sf->rowCount()) {
        nullFiltration();
        QApplication::restoreOverrideCursor();
         if (G::isLogger || G::isFlowLogger)
            G::log("MW::filterChange", "Null result");
        return;
    }

    /*  NO UNCONDITIONAL SCROLL. This centred both icon views on the current image after
        every filter change, and tagging a selection refilters -- so a keyword, rating or
        color applied to a range threw the grid to the current image, which after a
        Shift+click range is the far end of the selection. Each view is held on the
        image it showed at its top-left (IconView::holdTopAnchor), and scrolled to the
        current image below only if it is then off screen -- see the "scroll" phase. */
    if (thumbView && thumbView->isVisible()) thumbView->refreshIcons(srcFun);
    if (gridView && gridView->isVisible()) gridView->refreshIcons(srcFun);
    phase("refreshIcons");
    /*  THE WORKERS ARE ABOUT TO BE TOLD, so the snapshot they read has to be current
        before it is queued rather than on the next turn of the event loop. The rebuild is
        coalesced now (see DataModel::scheduleProxySnapshotRebuild), which is what took
        this phase from 348 walks of the whole proxy to one. */
    dm->flushProxySnapshot();
    phase("snapshot");
    /*  The filter may have hidden rows whose thumbnails nothing else will ever evict --
        see DataModel::evictHiddenIcons. Needs the snapshot just flushed. */
    dm->evictHiddenIcons();
    phase("evictHidden");

    /*  Sync the datamodel instance -- QUEUED, like every other caller of initialize.
        It was a DIRECT call, which meant the GUI thread cleared rowsReading,
        videoRowsReading and readSuccessThisCycle while metaReadThread was inside
        MetaRead::needToRead reading those very sets: a QSet cleared under a concurrent
        contains() is a freed hash pointer, and the crash landed in needToRead with a null
        dereference. Nothing here depends on it having run before this function returns --
        the setStartRow that acts on it is itself queued, behind this. */
    QMetaObject::invokeMethod(metaRead, "initialize", Qt::QueuedConnection,
                              Q_ARG(QString, srcFun), Q_ARG(bool, false));

    /*  IS THE CURRENT IMAGE STILL IN THE FILTER? If not, fall back to a row that
        EXISTS -- and the clamp is the whole point, because every candidate here can be -1.

        THIS WAS THE "FILTER THE CATALOG AND NO THUMBNAILS PAINT" DEFECT. mapFromSource is
        invalid whenever the filter removed the current image, which is the ordinary case.
        The fallback then read dm->currentSfIdx, a PERSISTENT index into the proxy -- and
        SortFilter::filterChange invalidates rather than re-mapping (see the note on
        invalidate() above), so after the filter it reads back as row -1. Since -1 is less
        than sfRows, the old test took the first branch and built sf->index(-1, 0): an
        INVALID index. Selection::select rejects one -- it warns, beeps and returns without
        selecting -- so nothing emitted fileSelectionChange, nothing dispatched MetaRead
        for the new visible window, and the thumbnails never loaded. A click in thumbView
        or a switch to gridView and back made them appear because both dispatch a read.
        The probe line said it out loud every time: "Selection::select(QModelIndex)
        sfIdx = QModelIndex(-1,-1) invalid."

        dm->currentSfRow is the maintained plain int and is tried first; row 0 is the last
        resort. A filtration with no rows at all has already returned via nullFiltration. */
    QModelIndex newSfIdx = dm->sf->mapFromSource(dm->currentDmIdx);
    /*  A Back/Forward step brings back the selection saved with the entry it lands on
        (MW::captureFilterHistorySelection), current image first. */
    const QList<int> historySfRows = filterHistoryStepping ? filterHistorySelectionRows()
                                                           : QList<int>();
    if (!historySfRows.isEmpty()) newSfIdx = dm->sf->index(historySfRows.first(), 0);
    const int sfRows = dm->sf->rowCount();
    if (!newSfIdx.isValid() && sfRows > 0) {
        int row = dm->currentSfRow;
        if (row < 0) row = dm->currentSfIdx.row();
        if (row < 0) row = 0;
        if (row >= sfRows) row = sfRows - 1;
        newSfIdx = dm->sf->index(row, 0);
    }

    // rebuild imageCacheList and update priorities in image cache
    QString fPath = newSfIdx.data(G::KeyRole).toString();
    if (!G::removingRowsFromDM)
        emit imageCacheFilterChange(fPath, "MW::filterChange");
    phase("imageCache");

    // // // clear selection and update datamodel current index
    // sel->select(newSfIdx, Qt::NoModifier, "MW::filterChange");

    /*  THE SELECTION SURVIVES A FILTER THAT KEEPS ITS CURRENT IMAGE. This recovered only
        when the filter eliminated NO rows and otherwise collapsed to the current image --
        so with any filter active, every filterChange threw a multi-image selection away.
        The commonest victim was not a filter edit at all: tagging a selection (a keyword
        dropped on the Keywords panel) rebuilds the keyword category and comes through
        here, and in the Keywords workflow a filter is nearly always on, so the next
        keyword dropped would have gone onto ONE image. Now the selected rows the filter still shows are
        re-selected; only when the current image itself was filtered out does this fall
        back to selecting a single new current, as before. */
    if (!historySfRows.isEmpty()) {
        // first row becomes current (loads it, clears the old selection), rest added
        sel->selectRows(historySfRows, false);
    }
    else if (!sel->recoverVisible("MW::filterChange")) {
        sel->select(newSfIdx, Qt::NoModifier, "MW::filterChange");
    }
    phase("select");

    /*  Hold each view on its anchor first, so nothing moves that does not have to. Then:

        - THE ROWS CHANGED (a filter checked or unchecked, or a tag that moved images in
          or out of an active filter): the current image must be on screen in every view.
          Holding the anchor alone left it off screen whenever rows came in above it, or
          the filter hid the old current and selection recovery picked another.
        - THE SAME ROWS (tagging with no filter on the tagged property): leave a held
          view where the user put it, even if they scrolled away from the current image
          -- centring on it is the jump to the end of a Shift+click range (4.1.8).

        After the selection recovery, so a layout it causes is settled. */
    const bool holdThumb = thumbView && thumbView->holdTopAnchor(thumbAnchor);
    const bool holdGrid = gridView && gridView->holdTopAnchor(gridAnchor);
    const ProxySnapshotPtr rowsAfter = dm->proxySnapshot();  // flushed above
    const bool sameRows = rowsBefore && rowsAfter && rowsBefore->dmRowOf == rowsAfter->dmRowOf;
    /*  A GROUP OPENED OR CLOSED (groupToggleKey): the user is looking at the group, so
        neither icon view scrolls -- the anchors held them to the pixel, and the current
        image is not chased off screen. The call still updates the current row and the
        icon range the loader reads. */
    if (!groupToggleKey.isEmpty())
        scrollToCurrentRowIfNotVisible(true, true);     // icon range only, no scroll
    else if (sameRows) scrollToCurrentRowIfNotVisible(holdThumb, holdGrid);
    else scrollToCurrentRowIfNotVisible();
    phase("scroll");

    /*  TELL THE LOADER, UNCONDITIONALLY. After a filter change the rows under the visible
        window are DIFFERENT IMAGES, and most of them have no icon yet -- only MetaRead can
        fix that, and until now nothing here asked it to. The dispatch was a side effect of
        the selection, and BOTH branches above can be silent:

            - Selection::recover uses QItemSelectionModel::NoUpdate deliberately (see its
              comment, and "Selection recovery and the central view"), so it emits no
              fileSelectionChange at all. That is the branch taken when the filter removed
              nothing -- UNCHECKING a filter, where every row on screen changes.
            - Selection::select is a no-op when the row it is given is already current.

        Symptom when it is silent: uncheck a filter and the thumb strip paints only the
        images that happened to have icons already -- three of them, around the current
        row -- while the rest stay empty until a click or a view switch dispatches a read.
        Placed AFTER scrollToCurrentRowIfNotVisible because that is where the icon range
        this dispatch reads is established (MW::updateIconRange -> setIconRange), and the
        snapshot is flushed first because the worker reads it on the other thread and this
        function does not return to the event loop before the invoke. One queued call per
        user action; rows that already have what they need are skipped by needToRead. */
    if (!G::isInitializing && G::useReadMeta) {
        const int startRow = qBound(0, dm->currentSfRow, dm->sf->rowCount() - 1);
        dm->flushProxySnapshot();
        QMetaObject::invokeMethod(metaRead, "setStartRow", Qt::QueuedConnection,
                                  Q_ARG(int, startRow),
                                  Q_ARG(int, MetaRead::Scroll),
                                  Q_ARG(QString, QString("MW::filterChange")));
    }
    phase("dispatch");

    /*  DIAGNOSTIC: the intermittent blank thumbnail -- see MW::checkBlankRows. The
        2026-10-12 recurrence was in a filtered (collection) view, and no load-time check
        covers a blank that appears after a filter change. Only the last of a burst of
        changes schedules the check. */
    {
        static quint64 filterCheckGen = 0;
        const quint64 fGen = ++filterCheckGen;
        const quint64 gen = modelResetGen;
        QTimer::singleShot(15000, this, [this, fGen, gen]{
            if (fGen == filterCheckGen && modelResetGen == gen)
                checkBlankRows("15 s after filterChange");
        });
    }

    QApplication::restoreOverrideCursor();

    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] MW::filterChange" << fcTimer.elapsed() << "ms  src ="
                           << source << " dmRows =" << dm->rowCount()
                           << " sfRows =" << dm->sf->rowCount()
                           << " a11ySuspended =" << a11ySuspend.suspended()
                           << " snapshots =" << dm->probeSnapRebuilds
                           << "(" << QString::number(dm->probeSnapNs / 1.0e6, 'f', 1) << "ms)"
                           << " phases(ms):" << phases.join(" ");
}

void MW::recordFilterHistory()
{
/*
    Append the filter state MW::filterChange is applying to the history, unless it is the
    state already showing -- a refilter after a rating edit, or a Back/Forward step, changes
    nothing a user would step back to. A new state after a Back drops the forward
    entries, as a browser does.

    THE STATE IS Filters::persistableState: checked items keyed on {category, value,
    include/exclude}, the search text and its row's check, and the keyword any/all
    mode. Session categories (Filter on..., map pins) are not in it, so a change to one
    alone records nothing.

    THE FIRST ENTRY IS "NOTHING FILTERED". By the time filterChange runs the tree already
    holds the new checks, so the state before the first change is gone; after MW::reset it
    can only have been unfiltered, which is what Back from the first filter should show.
*/
    if (!filters || filterHistoryStepping) return;
    const QVariantMap state = filters->persistableState();
    const bool isFolders = G::scope == G::Scope::Folders;
    const QVector<FolderRoot> roots = isFolders ? folderRoots : QVector<FolderRoot>();
    /*  IN PLACE: the filters a folder change carried over (or a Back/Forward queued)
        landing after the rebuild. They belong to the entry the folder change recorded --
        a check whose value the new set lacks has simply gone -- so that entry is
        corrected rather than followed by a second one. */
    if (filterHistoryInPlace && isFolders && filterHistoryPos >= 0
        && filterHistoryPos < filterHistory.size()) {
        filterHistory[filterHistoryPos].state = state;
        filterHistory[filterHistoryPos].roots = roots;
        syncFilterHistoryButtons();
        return;
    }
    if (filterHistory.isEmpty()) {
        QVariantMap none;
        none["items"] = QStringList();
        none["searchText"] = QString();
        none["searchChecked"] = true;       // the row's default; see persistableState
        none["keywordsMatchAll"] = state.value("keywordsMatchAll");
        filterHistory << FilterHistoryEntry{none, {}, roots};
        filterHistoryPos = 0;
    }
    /*  The proxy has not been refiltered yet, so the selection model still shows the
        selection made under the entry being left: that entry keeps it. */
    captureFilterHistorySelection();
    if (filterHistory.at(filterHistoryPos).state == state
        && sameFolderRoots(filterHistory.at(filterHistoryPos).roots, roots)) {
        syncFilterHistoryButtons();
        return;
    }
    while (filterHistory.size() > filterHistoryPos + 1) filterHistory.removeLast();
    filterHistory << FilterHistoryEntry{state, {}, roots};
    // bounded: a long session of clicks should not grow without limit
    const int maxEntries = 100;
    while (filterHistory.size() > maxEntries) filterHistory.removeFirst();
    filterHistoryPos = filterHistory.size() - 1;
    syncFilterHistoryButtons();
}

void MW::recordResortHistory(const QString &oldSpotKey)
{
/*
    A Created* edit (InfoView::editCreated) with the grid sorted by capture date: the
    edited images have moved to their new dates and the view went with them. Make that a
    step, so Previous returns to where the user was working and Next goes back to the
    edited image.

    The filters did not change, so the two entries hold the SAME state and differ only
    in their selection: the entry showing keeps the image that was beside the edited one
    (oldSpotKey), and the new entry the edited selection, current image first. A step
    between them is a refilter to the same state that re-selects the entry's images
    (MW::stepFilterHistory, MW::filterHistorySelectionRows).

    Not recorded for any other sort, where the edit moves nothing, nor while a step or a
    load is running.
*/
    if (G::isLogger) G::log("MW::recordResortHistory", oldSpotKey);
    if (!filters || filterHistoryStepping || oldSpotKey.isEmpty()) return;
    if (sortColumn != G::CreatedColumn && sortColumn != G::DateColumn) return;
    if (G::isModifyingDatamodel || G::isLoadRunning) return;
    const QVariantMap state = filters->persistableState();
    const QVector<FolderRoot> roots = G::scope == G::Scope::Folders ? folderRoots
                                                                     : QVector<FolderRoot>();
    if (filterHistoryPos < 0 || filterHistoryPos >= filterHistory.size()) {
        filterHistory.clear();
        filterHistory << FilterHistoryEntry{state, {}, roots};
        filterHistoryPos = 0;
    }
    filterHistory[filterHistoryPos].selKeys = {oldSpotKey};
    while (filterHistory.size() > filterHistoryPos + 1) filterHistory.removeLast();
    filterHistory << FilterHistoryEntry{state, {}, roots};
    const int maxEntries = 100;             // as recordFilterHistory
    while (filterHistory.size() > maxEntries) filterHistory.removeFirst();
    filterHistoryPos = filterHistory.size() - 1;
    captureFilterHistorySelection();        // the edited images, at their new dates
    syncFilterHistoryButtons();
}

void MW::clearFilterHistory()
{
    filterHistory.clear();
    filterHistoryPos = -1;
    syncFilterHistoryButtons();
}

bool MW::sameFolderRoots(const QVector<FolderRoot> &a, const QVector<FolderRoot> &b)
{
    // the same roots, in any order: a Shift-range and a reopen add them differently
    if (a.size() != b.size()) return false;
    for (const FolderRoot &r : a) {
        bool found = false;
        for (const FolderRoot &o : b)
            if (o.path == r.path && o.recurse == r.recurse) { found = true; break; }
        if (!found) return false;
    }
    return true;
}

void MW::recordFolderHistory(const QVector<FolderRoot> &prevRoots, bool resetDataModel)
{
/*
    Called by MW::folderSelectionChange once folderRoots holds the new selection, before
    the load starts: in Folders the history is folders, filters and selection, so a
    folder change is a step Back can return from.

    THE ENTRY BEING LEFT keeps its selection -- the selection model still shows it. A
    history that is empty but had folders loaded (the first change after entering
    Folders) first records what was showing, so Back returns to it.

    THE NEW ENTRY'S FILTERS: none after a replacing change (MW::reset clears them); the
    current checks after an add or remove, which carries them over. Either way the
    rebuild's restoreFiltersAfterFolderChange corrects the entry in place.

    A BURST -- a Shift-range, or the adds of a reopen -- arrives as one call per folder
    in the same event-loop turn. It is ONE step, so the calls after the first update the
    entry the first made.

    A Back/Forward selecting folders (filterHistoryFolderStep) records nothing: its
    entry already exists.
*/
    if (G::isLogger) G::log("MW::recordFolderHistory");
    if (filterHistoryFolderStep) return;

    if (filterHistoryFolderBurst && filterHistoryPos >= 0
        && filterHistoryPos < filterHistory.size()) {
        filterHistory[filterHistoryPos].roots = folderRoots;
        syncFilterHistoryButtons();
        return;
    }
    filterHistoryFolderBurst = true;
    QTimer::singleShot(0, this, [this]{ filterHistoryFolderBurst = false; });

    QVariantMap none;
    none["items"] = QStringList();
    none["searchText"] = QString();
    none["searchChecked"] = true;           // the row's default; see persistableState
    none["keywordsMatchAll"] = filters
        ? filters->persistableState().value("keywordsMatchAll") : QVariant(false);

    const bool loaded = dm && dm->rowCount() > 0;
    if (filterHistory.isEmpty() && !prevRoots.isEmpty() && loaded) {
        filterHistory << FilterHistoryEntry{filters ? filters->persistableState() : none,
                                            {}, prevRoots};
        filterHistoryPos = 0;
    }
    if (loaded) captureFilterHistorySelection();

    QVariantMap state = none;
    if (!resetDataModel && filters && loaded) state = filters->persistableState();
    // a change to what is already showing (a re-click) is not a step
    if (filterHistoryPos >= 0 && filterHistoryPos < filterHistory.size()
        && sameFolderRoots(filterHistory.at(filterHistoryPos).roots, folderRoots)
        && filterHistory.at(filterHistoryPos).state == state) {
        syncFilterHistoryButtons();
        return;
    }
    while (filterHistory.size() > filterHistoryPos + 1) filterHistory.removeLast();
    filterHistory << FilterHistoryEntry{state, {}, folderRoots};
    const int maxEntries = 100;
    while (filterHistory.size() > maxEntries) filterHistory.removeFirst();
    filterHistoryPos = filterHistory.size() - 1;
    syncFilterHistoryButtons();
}

void MW::filterHistoryBack()
{
    stepFilterHistory(-1);
}

void MW::filterHistoryForward()
{
    stepFilterHistory(1);
}

void MW::stepFilterHistory(int delta)
{
/*
    Re-apply the history entry delta steps from the one showing, through the path a
    folder change's restore takes: Filters::setStateToRestore + Filters::restore, then
    one filterChange. A check whose value is no longer in the set simply does not come
    back (restore with keepMissing false).

    REFUSED WHILE A RESTORE IS PENDING, because setStateToRestore would overwrite the
    states that restore is waiting to apply, and while a load runs, because filterChange
    would return without applying anything.
*/
    if (G::isLogger) G::log("MW::stepFilterHistory", QString::number(delta));
    if (!filters || filterHistoryStepping) return;
    const int to = filterHistoryPos + delta;
    if (to < 0 || to >= filterHistory.size()) return;
    if (restoreFiltersPending || G::isModifyingDatamodel || G::isLoadRunning || G::stop) {
        if (G::popup)
            G::popup->showPopup(tr("Filter history is unavailable while images load."));
        return;
    }
    // the entry being left keeps the selection made under it
    captureFilterHistorySelection();
    /*  In Folders an entry on other roots is a folder load, not a refilter. */
    if (G::scope == G::Scope::Folders
        && (!sameFolderRoots(filterHistory.at(to).roots, folderRoots)
            || dm->rowCount() == 0)) {          // or nothing loaded (an Esc)
        stepFilterHistoryFolders(to);
        return;
    }
    filterHistoryPos = to;
    filterHistoryStepping = true;
    filters->setStateToRestore(filterHistory.at(to).state);
    filters->restore(false /*keepMissing*/);
    filterChange("MW::stepFilterHistory");
    filterHistoryStepping = false;
    syncFilterHistoryButtons();
}

bool MW::stepFilterHistoryFolders(int to)
{
/*
    Back/Forward onto an entry made under other folders: select its roots, with its
    filters and selection queued for the load, through the path "Reopen as it was left"
    takes at start-up (MW::restoreFoldersState) -- the first root replaces, the rest add,
    the filters ride restoreFiltersAfterFolderChange and the selection
    queueSelectionRestore.

    filterHistoryFolderStep keeps folderSelectionChange from recording the change: the
    entry exists. The filters landing then correct it in place (filterHistoryInPlace).

    A ROOT THAT IS GONE (a folder deleted or a drive unplugged) is skipped; if none is
    left the step is refused and said so, and the history stays where it was.
*/
    if (G::isLogger) G::log("MW::stepFilterHistoryFolders", QString::number(to));
    const FilterHistoryEntry entry = filterHistory.at(to);
    QVector<FolderRoot> roots;
    for (const FolderRoot &r : entry.roots)
        if (QDir(r.path).exists()) roots.append(r);
    if (roots.isEmpty()) {
        if (G::popup) {
            const QString path = entry.roots.isEmpty() ? QString()
                : QDir::toNativeSeparators(entry.roots.first().path);
            G::popup->showPopup(tr("The folder of that history step is no longer "
                                   "available.<p>%1").arg(path), 3000);
        }
        return false;
    }

    const int from = filterHistoryPos;
    filterHistoryPos = to;
    const bool haveFilters = filters
        && (!entry.state.value("items").toStringList().isEmpty()
            || !entry.state.value("searchText").toString().isEmpty());
    if (haveFilters) {
        filters->setStateToRestore(entry.state);
        restoreFiltersPending = true;
        foldersFilterRestorePending = true;     // exempt from the load's MW::reset
    }
    const QString src = "MW::stepFilterHistoryFolders";
    queueSelectionRestore(entry.selKeys, G::Scope::Folders, roots.size());

    filterHistoryFolderStep = true;
    const FolderRoot &first = roots.first();
    const bool ok = fsTree->select(first.path, first.recurse ? "Recurse" : "None", src);
    if (ok)
        for (int i = 1; i < roots.size(); ++i)
            fsTree->addFolderToSelection(roots.at(i).path, roots.at(i).recurse);
    filterHistoryFolderStep = false;

    if (!ok) {
        filterHistoryPos = from;
        foldersFilterRestorePending = false;
        restoreFiltersPending = false;
        cancelSelectionRestore();
        syncFilterHistoryButtons();
        return false;
    }
    fsTree->scrollToCurrentWhenLoaded(first.path);
    syncFilterHistoryButtons();
    return true;
}

void MW::captureFilterHistorySelection()
{
/*
    Store the current selection in the history entry showing, as image keys with the
    current image first. Keys, not rows: the entry is re-applied after other filters
    have renumbered the proxy, and rows may have been inserted or removed meanwhile.
*/
    if (filterHistoryPos < 0 || filterHistoryPos >= filterHistory.size()) return;
    if (!dm || !dm->sf || !dm->selectionModel) return;
    QStringList keys;
    const QModelIndex cur = dm->selectionModel->currentIndex();
    const QString curKey = cur.isValid()
        ? dm->sf->index(cur.row(), 0).data(G::KeyRole).toString() : QString();
    if (!curKey.isEmpty()) keys << curKey;
    for (const QModelIndex &sfIdx : RowSelection::Rows(dm->selectionModel)) {
        const QString key = dm->sf->index(sfIdx.row(), 0).data(G::KeyRole).toString();
        if (!key.isEmpty() && key != curKey) keys << key;
    }
    filterHistory[filterHistoryPos].selKeys = keys;
}

QList<int> MW::filterHistorySelectionRows()
{
/*
    The proxy rows of the selection saved with the history entry showing, current first,
    for MW::filterChange to re-apply after a Back/Forward. Empty -- and filterChange then
    keeps its usual recovery -- when nothing was saved, when the Compare view has frozen
    the selection, or when the saved current image is not in the filtered set: the rest
    of the selection is then relative to a current that cannot be shown.
*/
    if (filterHistoryPos < 0 || filterHistoryPos >= filterHistory.size()) return {};
    if (sel->isFrozen()) return {};
    const QStringList &keys = filterHistory.at(filterHistoryPos).selKeys;
    QList<int> rows;
    for (const QString &key : keys) {
        const int dmRow = dm->fPathRowValue(key);
        if (dmRow < 0 || dmRow >= dm->rowCount()) {
            if (rows.isEmpty()) return {};      // the current image is gone
            continue;
        }
        const int sfRow = dm->sf->mapFromSource(dm->index(dmRow, 0)).row();
        if (sfRow < 0) {
            if (rows.isEmpty()) return {};      // the current image is filtered out
            continue;
        }
        rows << sfRow;
    }
    return rows;
}

void MW::syncFilterHistoryButtons()
{
    const bool back = filterHistoryPos > 0;
    const bool forward = filterHistoryPos >= 0
                         && filterHistoryPos < filterHistory.size() - 1;
    // in Folders a step can change the folders too (recordFolderHistory)
    const bool isFolders = G::scope == G::Scope::Folders;
    const QString what = isFolders ? tr("folders, filters and selection")
                                   : tr("filter state");
    const QString backTip = back
        ? tr("Previous %1 (%2 earlier)").arg(what).arg(filterHistoryPos)
        : (isFolders ? tr("Previous %1: none earlier").arg(what)
                     : tr("Previous %1: none earlier since this set loaded").arg(what));
    const QString forwardTip = forward
        ? tr("Next %1 (%2 later)").arg(what)
              .arg(filterHistory.size() - 1 - filterHistoryPos)
        : tr("Next %1: none later").arg(what);
    // one Previous / Next pair per copy of the row (addFilterNavBar)
    for (QPushButton *b : std::as_const(filterNavBackBtns)) {
        b->setEnabled(back);
        b->setToolTip(backTip);
    }
    for (QPushButton *b : std::as_const(filterNavForwardBtns)) {
        b->setEnabled(forward);
        b->setToolTip(forwardTip);
    }
}

/*  The prev/next arrow the Filters title bar used to carry (images/icon16/prev.png: a
    3-row shaft and a 10-row head on a 16 grid, grey 176) redrawn as a vector at size, so
    the larger panel-bottom buttons show it crisp rather than as an upscaled 16px bitmap.
    Drawn at the screen's device pixel ratio; Qt derives the disabled look.  Also the
    status bar's workspace history arrows. */
QIcon MW::NavArrowIcon(bool forward, int size)
{
    const qreal dpr = qApp->devicePixelRatio();
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    // the bitmap's outline in its 16-unit grid, pointing left
    QPolygonF arrow({{3, 7.5}, {8, 2.5}, {8, 5.75}, {14, 5.75},
                     {14, 9.25}, {8, 9.25}, {8, 12.5}});
    const qreal k = size / 16.0;
    QTransform t;
    if (forward) t.translate(size, 0).scale(-k, k);
    else         t.scale(k, k);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(G::iconOpacity);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(176, 176, 176));
    p.drawPolygon(t.map(arrow));
    p.end();
    return QIcon(pm);
}

void MW::createFilterNavBars()
{
/*
    The Previous / Clear filters / Clear picks / Next row: ONE per dock area holding a
    Browse panel (Filters, Bookmarks, Collections, Queries), pinned to the VERY BOTTOM of
    that area whichever dock happens to be lowest there -- a Browse panel or not.

    Qt offers nowhere to put a widget under a dock area, so the row is a PanelButtonBar
    inside a dock: the lowest one. Copies are built LAZILY by placeFilterNavBars (via
    addFilterNavBar) the first time a dock needs one, and only the copy in the lowest
    dock is shown. The FILTER NAV BAR branch of MW::eventFilter re-places it whenever a
    dock moves, resizes, shows or hides.

    Previous / Next are Back / Forward through the filter history -- the only control
    for it since the Filters title bar's own arrows were removed. syncFilterHistoryButtons
    sets their enabled state and tooltips. Clear filters follows clearAllFiltersAction;
    Clear picks follows clearPicksAction (enabled only while something is picked).

    Called from the end of createFilterActions, after createDocks, because the Clear
    buttons follow actions.
*/
    if (G::isLogger) G::log("MW::createFilterNavBars");
    filterNavReady = true;
    scheduleFilterNavBarPlacement();
}

QWidget *MW::addFilterNavBar(DockWidget *dock)
{
/*
    Build one copy of the row at the bottom of dock's FrameLineBox (DockWidget::widget()),
    under the content. Returns the bar, or nullptr if the dock cannot take one.
*/
    if (G::isLogger) G::log("MW::addFilterNavBar");
    if (!dock || !dock->widget()) return nullptr;
    const int arrowSize = 22;

    QPushButton *backBtn = new QPushButton;
    backBtn->setIcon(NavArrowIcon(false, arrowSize));
    backBtn->setIconSize(QSize(arrowSize, arrowSize));
    connect(backBtn, &QPushButton::clicked, this, &MW::filterHistoryBack);

    QPushButton *clearBtn =
        PanelButtonBar::MakeButton(clearAllFiltersAction, tr("Clear filters"));

    QPushButton *clearPicksBtn =
        PanelButtonBar::MakeButton(clearPicksAction, tr("Clear picks"));

    QPushButton *forwardBtn = new QPushButton;
    forwardBtn->setIcon(NavArrowIcon(true, arrowSize));
    forwardBtn->setIconSize(QSize(arrowSize, arrowSize));
    connect(forwardBtn, &QPushButton::clicked, this, &MW::filterHistoryForward);

    QWidget *bar = PanelButtonBar::Add(dock->widget(),
                                       QList<QAbstractButton*>{backBtn, clearBtn,
                                                               clearPicksBtn, forwardBtn},
                                       PanelButtonBar::Bottom);
    if (!bar) {
        delete backBtn;
        delete clearBtn;
        delete clearPicksBtn;
        delete forwardBtn;
        return nullptr;
    }
    filterNavBackBtns << backBtn;
    filterNavForwardBtns << forwardBtn;
    filterNavClearBtns << clearBtn << clearPicksBtn;
    filterNavBars.insert(dock, bar);
    sizeFilterNavButtons();
    syncFilterHistoryButtons();
    return bar;
}

void MW::scheduleFilterNavBarPlacement()
{
/*
    Coalesces the Move / Resize / Show / Hide bursts a dock drag or tab switch produces
    into one placeFilterNavBars, run after Qt has settled the dock layout.
*/
    if (!filterNavReady || filterNavPlacementPending) return;
    filterNavPlacementPending = true;
    QTimer::singleShot(0, this, [this]() {
        filterNavPlacementPending = false;
        placeFilterNavBars();
    });
}

void MW::placeFilterNavBars()
{
/*
    Show the row in exactly one dock per dock area that holds a visible Browse panel:
    the visible, docked, uncollapsed dock lowest on screen in that area (largest
    geometry().bottom()), whatever it is. A collapsed dock is passed over -- its body,
    which holds the row, is folded away. A floating Browse panel is alone and keeps its
    own row. Every other copy is hidden.

    The Module dock (the workflow switcher strip) and the Preferences dock never take
    the row.
*/
    if (G::isLogger) G::log("MW::placeFilterNavBars");
    const QList<DockWidget*> browse{filterDock, favDock, collectionsDock, queriesDock};

    QSet<int> areas;                            // areas holding a visible Browse panel
    QList<DockWidget*> floating;
    for (DockWidget *d : browse) {
        if (!d || !d->isVisible()) continue;
        if (d->isFloating()) floating << d;
        else areas.insert(dockWidgetArea(d));
    }

    QHash<int, DockWidget*> lowest;             // area -> lowest dock in it
    const QList<DockWidget*> docks = findChildren<DockWidget*>(Qt::FindDirectChildrenOnly);
    for (DockWidget *d : docks) {
        if (d == moduleDock || d == propertiesDock) continue;
        if (!d->isVisible() || d->isFloating() || d->isCollapsed()) continue;
        const int area = dockWidgetArea(d);
        if (!areas.contains(area)) continue;
        DockWidget *cur = lowest.value(area, nullptr);
        if (!cur || d->geometry().bottom() > cur->geometry().bottom()) lowest[area] = d;
    }

    QSet<DockWidget*> keep(floating.begin(), floating.end());
    for (DockWidget *d : std::as_const(lowest)) keep.insert(d);
    for (DockWidget *d : std::as_const(keep)) {
        if (!filterNavBars.contains(d)) addFilterNavBar(d);
    }

    for (auto it = filterNavBars.cbegin(); it != filterNavBars.cend(); ++it) {
        if (!it.value()) continue;
        const bool show = keep.contains(it.key());
        if (it.value()->isVisible() != show) it.value()->setVisible(show);
    }
}

void MW::sizeFilterNavButtons()
{
/*
    Narrowing the dock shares the row equally among the four buttons until the Clear
    buttons are down to their text, then only the arrows give up width, down to their
    icon. The row's minimum is then the dock's minimum width.

    The floors MUST go in each button's own stylesheet. PanelButtonBar::Add gives every
    button "min-width: 0" (to defeat the app's 100px), and QStyleSheetStyle turns that
    into an explicit minimumWidth on polish -- 12px, the padding and border -- which
    overrides both a size policy and a setMinimumWidth made earlier. Measured in a
    standalone test: with that sheet the layout split a 235px row 51/52/51/51 and clipped
    the Clear text. CSS min-width is the CONTENT width (padding and border are added).

    The Clear floor is the text width in the current font, so MW::setFontSize calls this
    again.

    MEASURE AFTER POLISH. addFilterNavBar calls this the moment a copy is built, before
    the button has ever been polished, and until then its font is the application
    default -- not the app sheet's "QWidget { font-size: <G::fontSize>pt }". At any font
    size above the default the floor came out short, the dock could be dragged narrower
    than the text, and "Clear filters" / "Clear picks" were clipped. ensurePolished
    applies the sheet (font included) whether or not the button is visible yet.
*/
    if (G::isLogger) G::log("MW::sizeFilterNavButtons");
    const int arrowSize = 22;
    const QString arrowSheet = QString("QPushButton { min-width: %1px; }").arg(arrowSize + 4);
    for (QPushButton *btn : filterNavBackBtns + filterNavForwardBtns)
        if (btn) btn->setStyleSheet(arrowSheet);
    for (QPushButton *btn : std::as_const(filterNavClearBtns)) {
        if (!btn) continue;
        btn->ensurePolished();
        const int textW = btn->fontMetrics().horizontalAdvance(btn->text()) + 4;
        btn->setStyleSheet(QString("QPushButton { min-width: %1px; }").arg(textW));
    }
}

void MW::quickFilter()
{
    if (G::isLogger) G::log("MW::quickFilter");

    // make sure the filters have been built
    //qDebug() << "MW::quickFilter  filters->filtersBuilt =" << filters->filtersBuilt;
    if (filters->filtersBuilt) {
        quickFilterComplete();
    }
    else {
        filterDock->setVisible(true);       // triggers launchBuildFilters()
        filterDock->raise();
        qDebug() << "MW::quickFilter buildFilters->build(BuildFilters::Reset, 'QuickFilter')";
        filterDockVisibleAction->setChecked(true);
        buildFilters->build(BuildFilters::QuickFilter);
    }
}

void MW::quickFilterComplete()
{
    if (G::isLogger) G::log("MW::quickFilter");
    filters->setRatingState("1", filterRating1Action->isChecked());
    filters->setRatingState("2", filterRating2Action->isChecked());
    filters->setRatingState("3", filterRating3Action->isChecked());
    filters->setRatingState("4", filterRating4Action->isChecked());
    filters->setRatingState("5", filterRating5Action->isChecked());
    filters->setLabelState("Red", filterRedAction->isChecked());
    filters->setLabelState("Yellow", filterYellowAction->isChecked());
    filters->setLabelState("Green", filterGreenAction->isChecked());
    filters->setLabelState("Blue", filterBlueAction->isChecked());
    filters->setLabelState("Purple", filterPurpleAction->isChecked());

    filters->setEachCatTextColor();
    filterChange("MW::quickFilter");
}

void MW::syncActionsWithFilters()
{
    if (G::isLogger) G::log("MW::filterSyncActionsWithFilters");
    filterRating1Action->setChecked(filters->isRatingChecked("1"));
    filterRating2Action->setChecked(filters->isRatingChecked("2"));
    filterRating3Action->setChecked(filters->isRatingChecked("3"));
    filterRating4Action->setChecked(filters->isRatingChecked("4"));
    filterRating5Action->setChecked(filters->isRatingChecked("5"));
    filterRedAction->setChecked(filters->isLabelChecked("Red"));
    filterYellowAction->setChecked(filters->isLabelChecked("Yellow"));
    filterGreenAction->setChecked(filters->isLabelChecked("Green"));
    filterBlueAction->setChecked(filters->isLabelChecked("Blue"));
    filterPurpleAction->setChecked(filters->isLabelChecked("Purple"));
    filterLastDayAction->setChecked(filters->isOnlyMostRecentDayChecked());
}

bool MW::isSortFilter()
{
    if (G::isLogger) G::log("MW::isSortFilter");
    bool ret = false;
    if (dm->rowCount() > dm->sf->rowCount()) ret = true;
    if (sortColumn > G::NameColumn) ret = true;
    return ret;
}

void MW::invertFilters()
{
/*

*/
    if (G::isLogger) G::log("MW::invertFilters");
    if (!G::allMetadataAttempted) loadEntireMetadataCache("FilterChange");

    if (dm->rowCount() == 0) {
        G::popup->showPopup("No images available to invert filtration", 2000);
        filterLastDayAction->setChecked(false);
        return;
    }
    if (dm->rowCount() == dm->sf->rowCount()) {
        G::popup->showPopup("No filters assigned - null inversion would result", 2000);
        filterLastDayAction->setChecked(false);
        return;
    }
    filters->invertFilters();

    filterChange("MW::invertFilters");
}

void MW::uncheckAllFilters()
{
    if (G::isLogger) G::log("MW::uncheckAllFilters");
    filters->uncheckAllFilters();
    filterPickAction->setChecked(false);
    filterLastDayAction->setChecked(false);

    filterRating1Action->setChecked(false);
    filterRating2Action->setChecked(false);
    filterRating3Action->setChecked(false);
    filterRating4Action->setChecked(false);
    filterRating5Action->setChecked(false);
    filterRedAction->setChecked(false);
    filterYellowAction->setChecked(false);
    filterGreenAction->setChecked(false);
    filterBlueAction->setChecked(false);
    filterPurpleAction->setChecked(false);
}

void MW::clearAllFilters()
{
    if (G::isLogger) G::log("MW::clearAllFilters");
    if (!G::allMetadataAttempted) loadEntireMetadataCache("FilterChange");   // rgh is this reqd
    uncheckAllFilters();
    filters->searchString = "";
    dm->searchStringChange("");
    filterChange("MW::clearAllFilters");
}

void MW::filterOnKeyword(const QString &path)
{
    if (G::isLogger) G::log("MW::filterOnKeyword", path);
    filterOnKeywords({path});
}

void MW::filterOnKeywords(const QStringList &paths)
{
/*
    Show only the images carrying any of these keywords: every other filter --
    categories, the search text, the pick/rating/color actions -- is cleared, then the
    keywords are included (an OR, as checking several Keywords items in Filters is),
    then ONE filterChange runs.

    NO ITEM, NO CHANGE. A keyword in the list that nothing loaded carries has no Filters
    item. Such keywords are skipped; when NONE of them has an item, clearing the user's
    filters and then failing to set a new one would lose their state for nothing, so
    this says so and leaves everything as it was.
*/
    if (G::isLogger) G::log("MW::filterOnKeywords", paths.join(", "));
    if (!filters || !dm || paths.isEmpty()) return;
    QStringList carried;
    for (const QString &p : paths)
        if (!p.isEmpty() && filters->keywordItemCount(p) >= 0) carried << p;
    if (carried.isEmpty()) {
        const QString what = paths.size() == 1
            ? QString("\"%1\"").arg(keywordLeafOf(paths.first()))
            : QString("any of the %1 selected keywords").arg(paths.size());
        G::popup->showPopup(QString("No images here carry %1.").arg(what), 2000);
        return;
    }
    if (!G::allMetadataAttempted) loadEntireMetadataCache("FilterChange");
    uncheckAllFilters();
    filters->searchString = "";
    dm->searchStringChange("");
    for (const QString &p : carried) filters->checkKeywordItem(p);
    filterChange("MW::filterOnKeywords");
}

void MW::filterOnlyItem(QTreeWidgetItem *item, bool thisFolderOnly)
{
/*
    Show only the images matching this Filters item: every other filter -- categories,
    the search text, the pick/rating/color actions -- is cleared, then the item is
    included. setItemFilterState emits the ONE filterChange.

    thisFolderOnly (Shift+Cmd+Opt+click on a Folders row): the folders directly inside
    it are excluded first, silently, so the one filterChange shows only the images in
    the folder itself -- the include-plus-exclude-children LibTree's Opt+click uses.
*/
    if (G::isLogger) G::log("MW::filterOnlyItem");
    if (!filters || !dm || !item) return;
    if (!G::allMetadataAttempted) loadEntireMetadataCache("FilterChange");
    uncheckAllFilters();
    filters->searchString = "";
    dm->searchStringChange("");
    if (thisFolderOnly) filters->excludeSubfolders(item);
    filters->setItemFilterState(item, Qt::Checked);
}

void MW::applyMapPinFilter(const QList<int> &dmRows, bool add)
{
/*
    Show only the images in a Map module pin. A plain click REPLACES every filter --
    categories, the search text, the pick / rating / color actions -- with the Filters
    "Map pin" category, in ONE filterChange, as a Collection, Query or Bookmark click
    does: it means "show me these", not "narrow what I am looking at".

    ADD (Cmd/Shift+click) while a pin is filtering toggles this pin in it and leaves the
    other filters alone: the pin's images are taken out when all of them are already
    in, otherwise added. Taking out the last one unchecks the category. With no pin
    filtering it is a plain click.

    The pin is held as row KEYS (DataModel::setMapPinKeys), not rows, so an insert or a
    sort cannot move it onto other images. The same pin clicked again changes nothing,
    which is also what the second release of a double-click is.

    NOT WHILE A LOAD IS RUNNING: the load's filter build resets the checks when it
    lands, as MW::applySetFilter explains.
*/
    if (G::isLogger) G::log("MW::applyMapPinFilter", QString::number(dmRows.size()));
    if (!filters || !dm || dmRows.isEmpty()) return;
    if (G::isLoadRunning || G::isModifyingDatamodel || filters->buildingFilters) {
        if (G::popup)
            G::popup->showPopup(tr("Still loading. Click the pin again when it has "
                                   "finished."), 2500);
        return;
    }

    QSet<QString> pin;
    for (int r : dmRows) {
        const QString key = dm->index(r, G::PathColumn).data(G::KeyRole).toString();
        if (!key.isEmpty()) pin.insert(key);
    }
    if (pin.isEmpty()) return;

    const bool pinFiltering = filters->isMapPinFiltering();
    QSet<QString> keys = pin;
    if (add && pinFiltering) {
        keys = dm->mapPinKeySet();
        if (keys.contains(pin)) keys.subtract(pin);
        else keys.unite(pin);
        if (keys.isEmpty()) {
            filters->clearMapPinItem();
            dm->setMapPinKeys({});
            filterChange("MW::applyMapPinFilter");
            return;
        }
    }
    else if (pinFiltering && keys == dm->mapPinKeySet() && !filters->isAnyFilterBut(
                 filters->mapPins)) {
        return;                                 // this pin, and only this pin, already
    }

    if (!G::allMetadataAttempted) loadEntireMetadataCache("FilterChange");
    if (!add || !pinFiltering) {
        uncheckAllFilters();
        filters->searchString = "";
        dm->searchStringChange("");
    }
    dm->setMapPinKeys(keys);
    filters->setMapPinItem(keys.size());
    filterChange("MW::applyMapPinFilter");
}

void MW::setFilterSolo()
{
    if (G::isLogger) G::log("MW::setFilterSolo");
    filters->setSoloMode(filterSoloAction->isChecked());
    settings->setValue("isSoloFilters", filterSoloAction->isChecked());
}

void MW::setFilterGroups()
{
    if (G::isLogger) G::log("MW::setFilterGroups");
    const bool on = filterGroupsAction->isChecked();
    filters->setGrouped(on);
    if (filterGroupsBtn) filterGroupsBtn->setVisible(on);
    if (filterFlatBtn) filterFlatBtn->setVisible(!on);
    settings->setValue("isGroupedFilters", on);
}

void MW::filterLastDay()
{
/*
.
*/
    if (G::isLogger) G::log("MW::filterLastDay");
    if (dm->sf->rowCount() == 0 && filterLastDayAction->isChecked()) {
        G::popup->showPopup("No images available to filter", 2000);
        filterLastDayAction->setChecked(false);
        return;
    }

    // if the additional filters have not been built then do an update
    if (!filters->filtersBuilt) {
//        qDebug() << "MW::filterLastDay" << "build filters";
//        launchBuildFilters();
//        G::popUp->showPopup("Building filters.", 0);
//        buildFilters->wait();
//        G::popUp->end();
        filterDock->setVisible(true);       // triggers launchBuildFilters()
        filterDock->raise();
        filterDockVisibleAction->setChecked(true);
        qDebug() << "MW::filterLasstDay buildFilters->build(BuildFilters::Reset, 'FilterLastDay')";
        buildFilters->build(BuildFilters::MostRecentDay);
        return;
//    if (!filters->days->childCount()) launchBuildFilters();
    }

    /*  The most recent capture date. Days of month is the day of the month, not the
        date, so the date is found here and checked as its Year, Month and Day items
        together. Catalog scope asks the index, which is where its items came from;
        folder scope reads the date the row store derives from those three columns. */
    QDate last;
    if (filters->categorySource() == Filters::FromCatalog) {
        last = Catalog::instance().mostRecentCaptureDate();
    }
    else {
        for (int row = 0; row < dm->rowCount(); ++row) {
            const QDate date = QDate::fromString(
                dm->index(row, G::DateColumn).data().toString(), "yyyy-MM-dd");
            if (date.isValid() && (!last.isValid() || date > last)) last = date;
        }
    }

    // if there still are no days then tell user and return
    if (!filters->setMostRecentDay(last, filterLastDayAction->isChecked())) {
        G::popup->showPopup("No days are available to filter", 2000);
        filterLastDayAction->setChecked(false);
        return;
    }

    filterChange("MW::filterLastDay");
}

void MW::sortChangeFromAction()
{
/*
    When a sort change menu item is picked this function is called, and then redirects to
    sortChange.
*/
    if (G::isLogger) G::log("MW::sortChangeFromAction");

    if (sortFileNameAction->isChecked()) sortColumn = G::NameColumn;        // core
    if (sortFileTypeAction->isChecked()) sortColumn = G::TypeColumn;        // core
    if (sortFileSizeAction->isChecked()) sortColumn = G::ByteSizeColumn;        // core
    if (sortCreateAction->isChecked()) sortColumn = G::CreatedColumn;       // core
    if (sortModifyAction->isChecked()) sortColumn = G::ModifiedColumn;      // core
    if (sortPickAction->isChecked()) sortColumn = G::PickColumn;            // core
    if (sortLabelAction->isChecked()) sortColumn = G::LabelColumn;          // core
    if (sortRatingAction->isChecked()) sortColumn = G::RatingColumn;        // core
    if (sortMegaPixelsAction->isChecked()) sortColumn = G::MegaPixelsColumn;
    if (sortDimensionsAction->isChecked()) sortColumn = G::DimensionsColumn;
    if (sortApertureAction->isChecked()) sortColumn = G::ApertureColumn;
    if (sortShutterSpeedAction->isChecked()) sortColumn = G::ShutterspeedColumn;
    if (sortISOAction->isChecked()) sortColumn = G::ISOColumn;
    if (sortModelAction->isChecked()) sortColumn = G::CameraModelColumn;
    if (sortLensAction->isChecked()) sortColumn = G::LensColumn;
    if (sortFocalLengthAction->isChecked()) sortColumn = G::FocalLengthColumn;
    if (sortTitleAction->isChecked()) sortColumn = G::TitleColumn;
    if (sortCreatorAction->isChecked()) sortColumn = G::CreatorColumn;

    qDebug() << "MW::sortChangeFromAction sortColumn =" << sortColumn;

    sortChange("Action");
}

void MW::sortChange(QString source)
{
/*
    Triggered by a menu sort item, a new folder or a new workspace.

    The initial sort is always by file name.

    The sort order (ascending or descending) can be set by the menu, the button icon
    on the statusbar or a workspace change.
*/
    if (G::isLogger || G::isFlowLogger)
        G::log("MW::sortChange",  "Src = " + source);
    // qDebug() << "MW::sortChange  Src:" << source;

    if (G::isInitializing || sortMenuUpdateToMatchTable) return;
    /*  NOT SILENTLY. A sort asked for while a load's metadata is still arriving cannot
        run yet (the proxy would sort half-read rows), and this used to just return: the
        user's choice was dropped, and metadataComplete then reset the menu to File Name.
        That is also how the first cut of the Library-state restore failed without a
        trace. A sort the USER asked for -- the menu, the direction button, a table
        header, a workspace -- is now remembered and run when the metadata completes
        (MW::applyDeferredSort), and says so in the issue log. Internal callers keep the
        silent skip: they re-sort at load completion anyway. */
    if (!G::allMetadataAttempted) {
        static const QStringList userSources{
            "Action", "MW::toggleSortDirectionClick", "MW::sortIndicatorChanged",
            "MW::invokeWorkspace"};
        if (userSources.contains(source)) {
            sortDeferredForMetadata = true;
            deferredSortColumn = sortColumn;
            deferredReverseSort = isReverseSort;
            G::issue("Comment",
                     QString("Sort (column %1, %2) deferred until the images' metadata has "
                             "loaded; it runs when loading completes.")
                         .arg(sortColumn).arg(isReverseSort ? "descending" : "ascending"),
                     "MW::sortChange");
        }
        return;
    }

    /*  Not over a load's cover: the message there is the load's, uninterrupted until it
        is ready. The Browse layout switch re-sorts the folder being left, and this put
        "Sorting images" in the middle of "Loading the library." (timeline probe). */
    if (!loadCurtainUp) setCentralMessage("Sorting images");

    // save selection prior to sorting
    sel->save("MW::sortChange");

    // do the sort
    // qDebug() << "MW::sortChange  sortColumn =" << sortColumn << isReverseSort;
    thumbView->sortThumbs(sortColumn, isReverseSort);

    // recover selection
    sel->recover("MW::sortChange");

    // get the current selected item
    dm->currentSfRow = dm->sf->mapFromSource(dm->currentDmIdx).row();

    // refresh icons in view
    if (thumbView->isVisible()) thumbView->refreshIcons("MW::sortChange");
    if (gridView->isVisible()) gridView->refreshIcons("MW::sortChange");

    // update view delegates
    thumbView->iconViewDelegate->currentRow = dm->currentSfRow;
    gridView->iconViewDelegate->currentRow = dm->currentSfRow;

    // the file path is used as an index in ImageView
    QString fPath = dm->sf->index(dm->currentSfRow, 0).data(G::KeyRole).toString();

    if (!inMapModule()) centralLayout->setCurrentIndex(prevCentralView);
    updateStatus(true, "", "MW::sortChange");
    updateStatusBar();      // the sort button's tooltip names the new sort column

    /* sync image cache with datamodel filtered proxy unless sort has been triggered by a
       filter change, which will do its own rebuildImageCacheParameters */
    if (source != "filterChange")
        emit imageCacheFilterChange(fPath, "SortChange");

    scrollToCurrentRowIfNotVisible();
    /*  Every position now holds a different image: restart the icon loader for the
        ones on screen. Nothing else does after a sort. */
    resyncIconLoaderAfterReorder("MW::sortChange " + source);
    G::popup->reset();
}

void MW::sortReverse()
/*
    Experiment to reverse sort on the file name while a new folder is loading.
*/
{
    thumbView->sortThumbs(G::NameColumn, isReverseSort);

    // get the current selected item
    if (G::allMetadataAttempted) dm->currentSfRow = dm->sf->mapFromSource(dm->currentDmIdx).row();
    else dm->currentSfRow = 0;

    thumbView->iconViewDelegate->currentRow = dm->currentSfRow;
    gridView->iconViewDelegate->currentRow = dm->currentSfRow;
    QModelIndex idx = dm->sf->index(dm->currentSfRow, 0);
    dm->selectionModel->setCurrentIndex(idx, QItemSelectionModel::Current);
    // the file path is used as an index in ImageView
    QString fPath = dm->sf->index(dm->currentSfRow, 0).data(G::KeyRole).toString();
    // also update datamodel, used in MdCache and EmbelProperties
    dm->currentKey = fPath;
    sel->select(idx, Qt::NoModifier,"MW::sortReverse");

    scrollToCurrentRowIfNotVisible();
}

void MW::updateSortColumn(int sortColumn)
{
/*
    Put the Sort menu in step with sortColumn (a restored or deferred sort). A column the
    menu has no item for -- one sorted from a table header, such as Orientation --
    UNCHECKS the menu: this used to leave the previous item (File Name, set at load)
    ticked while the images were ordered by something else, so an edit to that column
    (a rotation changes Orientation) re-placed the image for no reason the user could
    see. The status bar sort button's tooltip names the column either way.
*/
    if (G::isLogger) G::log("MW::updateSortColumn");

    if (sortColumn == 0) sortColumn = G::NameColumn;

    if (QAction *a = sortActionForColumn(sortColumn)) a->setChecked(true);
    else if (QAction *a = sortGroupAction->checkedAction()) a->setChecked(false);
}

QAction *MW::sortActionForColumn(int column) const
{
    switch (column) {
    case G::NameColumn:         return sortFileNameAction;
    case G::TypeColumn:         return sortFileTypeAction;
    case G::ByteSizeColumn:     return sortFileSizeAction;
    case G::CreatedColumn:      return sortCreateAction;
    case G::ModifiedColumn:     return sortModifyAction;
    case G::PickColumn:         return sortPickAction;
    case G::LabelColumn:        return sortLabelAction;
    case G::RatingColumn:       return sortRatingAction;
    case G::MegaPixelsColumn:   return sortMegaPixelsAction;
    case G::DimensionsColumn:   return sortDimensionsAction;
    case G::ApertureColumn:     return sortApertureAction;
    case G::ShutterspeedColumn: return sortShutterSpeedAction;
    case G::ISOColumn:          return sortISOAction;
    case G::CameraModelColumn:  return sortModelAction;
    case G::LensColumn:         return sortLensAction;
    case G::FocalLengthColumn:  return sortFocalLengthAction;
    case G::TitleColumn:        return sortTitleAction;
    case G::CreatorColumn:      return sortCreatorAction;
    default:                    return nullptr;
    }
}

void MW::followCurrentAfterReorder()
{
/*
    THE PROXY RE-SORTS AN EDITED ROW BY ITSELF (dynamicSortFilter): an edit to the sort
    column of a row -- a rotation under an Orientation sort, a rating under a Rating sort
    -- takes that row out and puts it back where the sort says, and emits layoutChanged.
    The selection model follows (persistent indexes), but dm->currentSfRow, the
    delegates' current row, the status bar "Pos" and the scroll did not: the yellow
    current frame stayed on the old position, now a different image, and the image just
    edited slid out of view.

    Queued from sf layoutChanged, so a sort or filter change -- which run synchronously
    and set currentSfRow themselves -- has finished first; it finds the row unchanged
    and does nothing. Not while the model is being built or torn down.
*/
    followCurrentQueued = false;
    if (G::isModifyingDatamodel || G::isLoadRunning || !dm || !dm->currentDmIdx.isValid())
        return;
    const int row = dm->sf->mapFromSource(dm->currentDmIdx).row();
    if (row < 0 || row == dm->currentSfRow) return;
    if (G::isLogger) G::log("MW::followCurrentAfterReorder",
                            QString::number(dm->currentSfRow) + " -> " + QString::number(row));
    dm->currentSfRow = row;
    thumbView->iconViewDelegate->currentRow = row;
    gridView->iconViewDelegate->currentRow = row;
    updateStatus(true, "", "MW::followCurrentAfterReorder");
    // the image cache walks proxy order, which just changed
    emit imageCacheFilterChange(dm->currentKey, "SortChange");
    scrollToCurrentRowIfNotVisible();
    resyncIconLoaderAfterReorder("MW::followCurrentAfterReorder");
}

// void MW::toggleSortDirectionClick()
// {
// /*
//     This is called by connect signals from the menu action and the reverse sort button.  The
//     call is redirected to toggleSortDirection, which has a parameter which is not supported
//     by the action and button signals.
// */
//     if (G::isLogger) G::log("MW::toggleSortDirectionClick");
//     toggleSortDirection(Tog::toggle);
//     sortChange("MW::toggleSortDirectionClick");
//     // Experiment to reverse sort on the file name while a new folder is loading.
//     // sortReverse();
// }

// void MW::toggleSortDirection(Tog n)
// {
//     if (G::isLogger) G::log("MW::toggleSortDirection");
//     if (prevIsReverseSort == isReverseSort)
//     prevIsReverseSort = isReverseSort;
//     if (n == Tog::toggle) isReverseSort = !isReverseSort;
//     if (n == Tog::off) isReverseSort = false;
//     if (n == Tog::on) isReverseSort = true;
//     if (isReverseSort) {
//         sortReverseAction->setChecked(true);
//         reverseSortBtn->setIcon(QIcon(":/images/icon16/Z-A.png"));
//     }
//     else {
//         sortReverseAction->setChecked(false);
//         reverseSortBtn->setIcon(QIcon(":/images/icon16/A-Z.png"));
//     }
// }

bool MW::editNeedsRefilter(int column)
{
/*
    DOES AN EDIT TO THIS COLUMN CHANGE WHICH ROWS ARE SHOWN, OR THEIR ORDER?

    A rating or label edit used to end in a full MW::filterChange: a new datamodel
    instance, an invalidate() that re-sorts every admitted row, a filter recount, the
    proxy snapshot, a thumbnail refresh -- ~150 ms at 148,567 rows (sampled), for one
    cell that, in the ordinary culling case, no filter and no sort even looks at. The
    edited cell repaints on its own (setValDm notifies visible rows), and the edited
    category's counts are rebuilt by the updateCategory that precedes this.

    So refilter only when it can matter: the proxy is SORTED by this column (the
    written values reach the proxy under a QSignalBlocker, so it would not re-sort on
    its own), or an ACTIVE filter category reads it. Anything else leaves the proxy
    exactly as it was, and filterChange would only have rebuilt the same answer.
*/
    return dm->sf->sortColumn() == column || dm->sf->filterReadsColumn(column);
}

void MW::repaintIconViews()
{
/*
    What a classification edit needs from the thumbnail views: repaint what is on
    screen, where the badge is drawn from the model on every paint. refreshIcons does a
    rejustify (a relayout and a delegate cache flush) and a dataChanged over every row,
    which is what a change of thumbnail SIZE needs, not a change of badge.
*/
    thumbView->viewport()->update();
    gridView->viewport()->update();
}

void MW::setRating()
{
/*
    Resolve the source menu action that called (could be any rating) and then set the
    rating for all the selected thumbs.
*/
    if (G::isLogger) G::log("MW::setRating");
    // qDebug() << "MW::setRating";
    // do not set rating if slideshow is on
    if (G::isSlideShow) return;
    QElapsedTimer editTimer;            // the whole keypress, G::isPerfProbe
    editTimer.start();

    // make sure classification badges are visible
    if (!isRatingBadgeVisible) {
        ratingBadgeVisibleAction->setChecked(true);
        isRatingBadgeVisible = true;
        thumbView->refreshIcons("MW::setRating");
        gridView->refreshIcons("MW::setRating");
    }

    QObject* obj = sender();
    QString s = obj->objectName();
    if (s == "Rate0") rating = "";
    if (s == "Rate1") rating = "1";
    if (s == "Rate2") rating = "2";
    if (s == "Rate3") rating = "3";
    if (s == "Rate4") rating = "4";
    if (s == "Rate5") rating = "5";

    QModelIndexList selection = RowSelection::Rows(dm->selectionModel);
    if (G::isIngestProbe)
        IngestProbe::Instance().BeginEdit("rating", selection.count());
    // check if selection is entirely rating already - if so set no rating
    bool isAlreadyRating = true;
    for (int i = 0; i < selection.count(); ++i) {
        QModelIndex idx = dm->sf->index(selection.at(i).row(), G::RatingColumn);
        bool isDifferent = idx.data(Qt::EditRole).toString() != rating;
        /*
        qDebug() << "MW::setRating isAlreadyRating"
                 << "selection iter =" << i
                 << "row = " << selection.at(i).row()
                 << "value =" << idx.data(Qt::EditRole)
                 << "isDiffernt =" << isDifferent
                    ; //*/
        if (idx.data(Qt::EditRole).toString() != rating) {
            isAlreadyRating = false;
            break;
        }
    }
    if (isAlreadyRating) rating = "";     // invert the rating(s)

    int n = selection.count();

    /*  copy selection to (key, rating) pairs first: the proxy filter changes during
        iteration when the datamodel changes. Keys, not rows, so the same list is the
        Edit > Undo step. */
    PathValues before, after;
    for (int i = 0; i < n; ++i) {
        const int dmRow = dm->modelRowFromProxyRow(selection.at(i).row());
        if (dmRow < 0) continue;
        const QString fPath = dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString();
        before.append({fPath, dm->index(dmRow, G::RatingColumn).data(Qt::EditRole)
                                  .toString()});
        after.append({fPath, rating});
    }

    const bool refilter = applyClassification(G::RatingColumn, after, "MW::setRating");
    if (G::isIngestProbe) IngestProbe::Instance().EndEdit();
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] MW::setRating" << editTimer.elapsed() << "ms  images ="
                           << n << " refilter =" << (refilter ? "yes" : "no");

    pruneUnchanged(before, after);
    if (undoManager && !before.isEmpty()) {
        undoManager->push(new PathValuesCommand(
            undoStepText("Rating", int(before.size())), before, after,
            [this](const PathValues &v) {
                applyClassification(G::RatingColumn, v, "MW::undoRating");
            }));
    }

    // auto advance
    if (G::autoAdvance) sel->next();
}

bool MW::applyClassification(int column, const PathValues &values, const QString &src)
{
/*
    Write a rating (column = G::RatingColumn) or a color label (G::LabelColumn) per
    image, then bring the thumbnails, the filters and the proxy up to date. The body of
    MW::setRating / MW::setColorClass, shared with Edit > Undo / Redo, which passes each
    image's earlier value. Returns whether the proxy was refiltered.

    PER ROW, as the edit always has: the crash-recovery log, the model, the hidden raw of
    a combined raw+jpg pair, the sidecar (or the file, when permitted), the shadow column
    writeXMP compares against, and the catalog.

    A VERSION row's rating and label are its own and live in its record in the master's
    sidecar; DataModel::noteVersionValueWrite queues that write from the model change.
    Never the file's xmp:Rating -- that is the master's.

    AN IMAGE THAT IS NOT LOADED (an undo after a folder change) has no row: its sidecar
    takes the value directly (Metadata::writeItemsToSidecar), and the catalog catches up
    on the next visit to its folder, as for any sidecar edited outside the model. A
    version that is not loaded is skipped: its value lives in a record of the master's
    sidecar that only the model knows how to rewrite.
*/
    if (G::isLogger) G::log("MW::applyClassification", src);
    const bool isRating = column == G::RatingColumn;
    const int shadowColumn = isRating ? G::_RatingColumn : G::_LabelColumn;
    const QByteArray xmpItem = isRating ? "rating" : "label";
    auto log = [this, isRating](const QString &path, const QString &v) {
        if (isRating) updateRatingLog(path, v);
        else updateColorClassLog(path, v);
    };

    /*  A large selection is seconds of sidecar writes: the status bar says so once the
        edit runs past a second (EditProgress), and stays up through the filter update. */
    const int n = int(values.size());
    EditProgress editProgress(isRating ? "Rating" : "Color class", n);

    int notLoaded = 0;
    int unreachable = 0;
    for (int i = 0; i < n; ++i) {
        const QString fPath = values.at(i).first;
        const QString value = values.at(i).second.toString();
        /*  NOT WRITTEN ANYWHERE if the file cannot be reached -- its drive unplugged, or
            gone. The sidecar write would fail, and setting the model and the catalog
            anyway would leave the index claiming a rating the file does not carry,
            which nothing would ever correct (the sidecar's stamp never moves). */
        if (!isSidecarWritable(fPath)) {
            ++unreachable;
            editProgress.step(i + 1);
            continue;
        }
        const int dmRow = dm->rowFromKey(fPath);
        if (dmRow < 0) {
            if (VersionKey::isVersion(fPath)) { ++notLoaded; continue; }
            log(fPath, value);
            if (!metadata->writeItemsToSidecar(fPath, {{xmpItem, value.toUtf8()}},
                                               /*allowEmbed*/ true, src))
                ++notLoaded;
            editProgress.step(i + 1);
            continue;
        }
        // update crash log
        log(fPath, value);
        // update datamodel
        emit setValDm(dmRow, column, value, dm->instance, src, Qt::EditRole);
        if (VersionKey::isVersion(fPath)) {
            emit setValDm(dmRow, shadowColumn, value, dm->instance, src, Qt::EditRole);
            editProgress.step(i + 1);
            continue;
        }
        // check if combined raw+jpg and also set the value for the hidden raw file
        if (combineRawJpg) {
            /* rowDup is a DATAMODEL row -- and when combineRawJpg is on the hidden raw
               row is filtered out of the proxy, so reading it through dm->sf named a
               different image (or none). */
            const int rowDup = dm->isDupJpg(dmRow) ? dm->dupOtherRow(dmRow) : -1;
            if (rowDup >= 0) {
                const QString dupPath =
                    dm->index(rowDup, G::PathColumn).data(G::KeyRole).toString();
                log(dupPath, value);
                emit setValDm(rowDup, column, value, dm->instance, src, Qt::EditRole);
            }
        }
        // write to sidecar
        dm->imMetadata(fPath, true);    // true = update metadata->m struct for image
        metadata->writeXMP(fPath, src);
        /*  update the shadow AFTER the write: writeXMP decides what changed by comparing
            the value with it, so setting it first would skip the write. */
        emit setValDm(dmRow, shadowColumn, value, dm->instance, src, Qt::EditRole);
        /*  And the catalog, so a value set in Catalog scope is searchable without
            having to re-open the folder -- see MW::updateCatalogForRow. */
        updateCatalogForRow(dmRow);
        editProgress.step(i + 1);
    }
    if (G::isIngestProbe) IngestProbe::Instance().MarkEdit("model+sidecar");

    // update thumbnail appearance to show classification
    repaintIconViews();
    if (G::isIngestProbe) IngestProbe::Instance().MarkEdit("refreshIcons");

    /* must execute in order:
       - suspend proxy updates
       - update filter category
       - if cat checked clear selection
       - update proxy (filterChange) */
    editProgress.phase("updating the filters");
    dm->sf->suspend(true, src);
    /*  runSync = TRUE because filterChange follows immediately. Without it the category
        tree is rebuilt on the BuildFilters worker thread while filterChange un-suspends
        the proxy and re-runs filterAcceptsRow over it -- the use-after-free MW::togglePick
        was fixed for, and which crashed a 2.05 cull at
        SortFilter::filterAcceptsRow via MW::setColorClass on 2026-09-09. See the
        contract in BuildFilters::updateCategory. */
    buildFilters->updateCategory(isRating ? BuildFilters::RatingEdit
                                          : BuildFilters::LabelEdit,
                                 BuildFilters::NoAfterAction, /*runSync*/ true);
    if (G::isIngestProbe) IngestProbe::Instance().MarkEdit("buildFilters");
    const bool refilter = editNeedsRefilter(column);
    if (refilter) filterChange(src);
    else dm->sf->suspend(false, src + ": nothing active reads this column");
    if (G::isIngestProbe) IngestProbe::Instance().MarkEdit("filterChange");

    // update ImageView classification badge
    updateClassification();

    if (notLoaded && G::popup)
        G::popup->showPopup(tr("%n image(s) could not be changed: not loaded, and not "
                               "writable here.", "", notLoaded), 2500);
    if (unreachable && G::popup)
        G::popup->showPopup(unreachableEditText(unreachable), 3000);
    return refilter;
}

int MW::ratingLogCount()
{
    if (G::isLogger) G::log("MW::ratingLogCount");
    settings->beginGroup("RatingLog");
    int count = settings->allKeys().size();
    settings->endGroup();
    return count;
}

void MW::recoverRatingLog()
{
    if (G::isLogger) G::log("MW::recoverRatingLog");
    settings->beginGroup("RatingLog");
    QStringList keys = settings->allKeys();
    QString src = "MW::recoverRatingLog";
    for (int i = 0; i < keys.length(); ++i) {
        QString fPath = keys.at(i);
        fPath.replace("🔸", "/");
                            QString pickStatus = settings->value(keys.at(i)).toString();
        QModelIndex idx = dm->proxyIndexFromKey(fPath);
        if (idx.isValid()) {
            int sfRow = idx.row();
            emit setValSf(sfRow, G::RatingColumn, pickStatus, dm->instance,
                          src, Qt::EditRole);
        }
        else {
            // qDebug() << "MW::recoverRatingLog" << fPath << "not found";
        }
    }
    settings->endGroup();
    thumbView->refreshIcons("MW::recoverRatingLog");
    gridView->refreshIcons("MW::recoverRatingLog");
}

void MW::clearRatingLog()
{
    if (G::isLogger) G::log("MW::clearRatingLog");
    settings->beginGroup("RatingLog");
    QStringList keys = settings->allKeys();
    for (int i = 0; i < keys.length(); ++i) {
        settings->remove(keys.at(i));
    }
    settings->endGroup();
}

void MW::updateRatingLog(QString fPath, QString rating)
{
    if (G::isLogger) G::log("MW::updateRatingLog");
    settings->beginGroup("RatingLog");
    QString sKey = fPath;
    sKey.replace("/", "🔸");
    if (rating == "") {
        /*
        qDebug() << "MW::updateRatingLog" << "removing" << sKey;
        //*/
        settings->remove(sKey);
    }
    else {
        /*
        qDebug() << "MW::updateRatingLog" << "adding" << sKey;
        //*/
        settings->setValue(sKey, rating);
    }
    settings->endGroup();
}

void MW::setColorClassForRow(int sfRow, QString colorClass) {
    QString srcFun = "MW::setColorClassForRow";
    qDebug() << srcFun << sfRow << colorClass;
    /*  WHICH IMAGE, decided NOW. This used to ask keyFromProxyRow(sfRow) after the
        filterChange below, which re-filters and re-sorts the proxy -- so with a label
        filter active sfRow could name a different image by then, and the label was
        written into THAT file. Every later use goes through this key or its dm row. */
    const QString fPath = dm->keyFromProxyRow(sfRow);
    const int dmRow = dm->modelRowFromProxyRow(sfRow);
    emit setValSf(sfRow, G::LabelColumn, colorClass,
                  dm->instance, "MW::setColorClassForRow",
                  Qt::EditRole);
    QString color = dm->sf->index(sfRow, G::LabelColumn).data().toString();
    qDebug() << srcFun << "color =" << color;
    thumbView->refreshIcons("MW::setColorClassForRow");
    gridView->refreshIcons("MW::setColorClassForRow");
    dm->sf->suspend(true, "MW::setColorClass");
    // runSync: filterChange follows -- see MW::setColorClass.
    buildFilters->updateCategory(BuildFilters::LabelEdit, BuildFilters::NoAfterAction,
                                 /*runSync*/ true);
    filterChange("MW::setColorClass"); // sets dm->sf->suspend = false
    // update ImageView classification badge
    updateClassification();
    // a VERSION's label is its record's (DataModel::noteVersionValueWrite), not the file's
    if (!VersionKey::isVersion(fPath)) {
        // write to sidecar
        dm->imMetadata(fPath, true);    // true = update metadata->m struct for image
        metadata->writeXMP(fPath, "MW::setColorClass");
    }
    /*  update _Label AFTER the write: writeXMP decides what changed by comparing the
        label with this shadow, so setting it first would skip the write. */
    emit setValDm(dmRow, G::_LabelColumn, colorClass, dm->instance, srcFun,
                  Qt::EditRole);
    if (!VersionKey::isVersion(fPath)) updateCatalogForRow(dmRow);
}

void MW::setColorClass()
{
/*
    Resolve the source menu action that called (could be any color class) and then set the
    color class for all the selected thumbs.
*/
    if (G::isLogger) G::log("MW::setColorClass");
    //qDebug() << "MW::setColorClass";
    // do not set color class if slideshow is on
    if (G::isSlideShow) return;
    QElapsedTimer editTimer;            // the whole keypress, G::isPerfProbe
    editTimer.start();

    // make sure classification badges are visible
    if (!isRatingBadgeVisible) {
        ratingBadgeVisibleAction->setChecked(true);
        isRatingBadgeVisible = true;
        thumbView->refreshIcons("MW::setColorClass");
        gridView->refreshIcons("MW::setColorClass");
    }

    QObject* obj = sender();
    QString s = obj->objectName();
    if (s == "Label0") colorClass = "";
    if (s == "Label1") colorClass = "Red";
    if (s == "Label2") colorClass = "Yellow";
    if (s == "Label3") colorClass = "Green";
    if (s == "Label4") colorClass = "Blue";
    if (s == "Label5") colorClass = "Purple";

    QModelIndexList selection = RowSelection::Rows(dm->selectionModel);
    if (G::isIngestProbe)
        IngestProbe::Instance().BeginEdit("color", selection.count());
    // check if selection is entirely label color already - if so set no label
    bool isAlreadyLabel = true;
    for (int i = 0; i < selection.count(); ++i) {
        QModelIndex idx = dm->sf->index(selection.at(i).row(), G::LabelColumn);
        if (idx.data(Qt::EditRole).toString() != colorClass) {
            isAlreadyLabel = false;
            break;
        }
    }
    if (isAlreadyLabel) colorClass = "";     // invert the label

    const int n = selection.count();

    // (key, label) pairs first, as MW::setRating does: they are also the undo step
    PathValues before, after;
    for (int i = 0; i < n; ++i) {
        const int dmRow = dm->modelRowFromProxyRow(selection.at(i).row());
        if (dmRow < 0) continue;
        const QString fPath = dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString();
        before.append({fPath, dm->index(dmRow, G::LabelColumn).data(Qt::EditRole)
                                  .toString()});
        after.append({fPath, colorClass});
    }

    const bool refilter = applyClassification(G::LabelColumn, after, "MW::setColorClass");
    if (G::isIngestProbe) IngestProbe::Instance().EndEdit();
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] MW::setColorClass" << editTimer.elapsed()
                           << "ms  refilter =" << (refilter ? "yes" : "no");

    pruneUnchanged(before, after);
    if (undoManager && !before.isEmpty()) {
        undoManager->push(new PathValuesCommand(
            undoStepText("Color Label", int(before.size())), before, after,
            [this](const PathValues &v) {
                applyClassification(G::LabelColumn, v, "MW::undoColorClass");
            }));
    }

    // auto advance
    if (G::autoAdvance) sel->next();
}

int MW::colorClassLogCount()
{
    if (G::isLogger) G::log("MW::colorClassLogCount");
    settings->beginGroup("ColorClassLog");
    int count = settings->allKeys().size();
    settings->endGroup();
    return count;
}

void MW::recoverColorClassLog()
{
    if (G::isLogger) G::log("MW::recoverColorClassLog");
    settings->beginGroup("ColorClassLog");
    QStringList keys = settings->allKeys();
    for (int i = 0; i < keys.length(); ++i) {
        QString fPath = keys.at(i);
        fPath.replace("🔸", "/");
                            QString colorClassStatus = settings->value(keys.at(i)).toString();
        QModelIndex idx = dm->proxyIndexFromKey(fPath);
        int sfRow = idx.row();
        QString src = "MW::recoverColorClassLog";
        if (idx.isValid()) {
            emit setValSf(sfRow, G::LabelColumn, colorClassStatus, dm->instance,
                          src, Qt::EditRole);
        }
        else {
            // qDebug() << "MW::recoverColorClassLog" << fPath << "not found";
        }
    }
    settings->endGroup();
    thumbView->refreshIcons("MW::recoverColorClassLog");
    gridView->refreshIcons("MW::recoverColorClassLog");
}

void MW::clearColorClassLog()
{
    if (G::isLogger) G::log("MW::clearColorClassLog");
    settings->beginGroup("ColorClassLog");
    QStringList keys = settings->allKeys();
    for (int i = 0; i < keys.length(); ++i) {
        settings->remove(keys.at(i));
    }
    settings->endGroup();
}

void MW::updateColorClassLog(QString fPath, QString label)
{
    if (G::isLogger) G::log("MW::updateColorClassLog");
    settings->beginGroup("ColorClassLog");
    QString sKey = fPath;
    sKey.replace("/", "🔸");
    if (label == "") {
//        qDebug() << "MW::updateColorClassLog" << "removing" << sKey;
        settings->remove(sKey);
    }
    else {
//        qDebug() << "MW::updateColorClassLog" << "adding" << sKey;
        settings->setValue(sKey, label);
    }
    settings->endGroup();
}

void MW::searchTextEdit()
/*
    F2 -- SEARCH, in whichever scope is current.

    There used to be two keys: F2 searched the folders and Shift+F2 searched the catalog,
    each one FORCING its scope on the way in. That made the shortcut a scope switch as
    much as a search, so pressing the one you had learnt threw away the scope you were
    already working in. Scope is now chosen where scope is chosen (the Source panel's
    Folders | Library toggle, File > Open Library); F2 just puts the cursor in the search
    box of whatever is active and leaves the scope alone.
*/
{
    if (G::isLogger) G::log("MW::searchTextEdit");

    if (!filters->filtersBuilt) {
        filterDock->setVisible(true);       // triggers launchBuildFilters()
        filterDock->raise();
        filterDockVisibleAction->setChecked(true);
        buildFilters->build(BuildFilters::Search);
    }

    // set visibility
    if (!filterDock->isVisible()) {
        filterDock->setVisible(true);
    }
    // set focus
    if (filterDock->visibleRegion().isEmpty()) {
        filterDock->raise();
    }
    // set menu status for filterDock in window menu
    filterDockVisibleAction->setChecked(true);

    /*  WITH THE FILTER DOCK there is one Search category row and both scopes type into
        it, so there is nothing to switch: focus the row the current scope is already
        showing. In the Catalog scope with nothing indexed, offer the window that fills
        the catalog rather than a box that can only come back empty (the same bail
        MW::showCatalogDock makes). */
    if (G::useFilterPanel) {
        if (!filterPanel) return;
        if (G::scope == G::Scope::Catalog
            && catalogEmptyOpenManage("MW::searchTextEdit")) return;
        filterPanel->focusSearch();
        return;
    }

    // edit search text after this function returns
    QTimer::singleShot(100, this, SLOT(searchTextEdit2()));
    return;
}

void MW::searchTextEdit2()
{
    if (G::isLogger) G::log("MW::searchTextEdit2");
    // Goto item and edit
    filters->scrollToItem(filters->search);
    filters->expandItem(filters->search);
    filters->editItem(filters->searchTrue, 0);
    //buildFilters->update();
    return;
}

