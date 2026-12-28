#ifndef FILTERS_H
#define FILTERS_H

#include <QtWidgets>
#include "Utilities/utilities.h"
#include "Cache/catalog.h"
#include "Utilities/queryexpr.h"

class Filters : public QTreeWidget
{
    Q_OBJECT
public:
    /*  THE CHECKED STATE AS SETTINGS CAN HOLD IT, and back. What save() records -- each
        checked item as {top-level category, filter value, include/exclude}, the search
        text, the keyword any/all mode -- as a QVariantMap, for MW::saveLibraryState. The
        reverse loads it as the state the NEXT restore() applies, which is how a restored
        Library state rides the same after-build path a folder change uses
        (MW::restoreFiltersAfterFolderChange). Neither touches the tree's check boxes;
        persistableState does not touch save()'s pending states either. GUI thread.
        Declared HERE, not beside save(): the section above the slots is signals:, and
        a method there gets a moc-generated body and links as a duplicate symbol. */
    QVariantMap persistableState() const;
    void setStateToRestore(const QVariantMap &m);

    Filters(QWidget *parent);
    ~Filters() override;
    QRect visualRect(const QModelIndex &index) const override;
    QModelIndex indexAt(const QPoint &point) const override;
    /*  INITIALISED, every one. The constructor's own setText calls run dataChanged before
        later items exist, and an uninitialised searchTrue (the stack slot of a previous
        Filters) can equal the freshly allocated search item, sending dataChanged down
        the search-edit path into a stale searchFalse: an intermittent crash. */
    QTreeWidgetItem *search = nullptr;
    /*  Is this folder bookmarked? Set by MW (BookMarks::bookmarkPaths), so the Library
        Folders row's "Add Bookmark" can grey itself with the reason. Unset = no. */
    std::function<bool(const QString &)> isBookmarked;
    /*  Can this drive root be ejected (UsbUtil::isEjectable)? Set by MW, as isBookmarked
        is, so Filters does not link the platform eject code (tst_filters builds it
        alone). Unset = never offered. */
    std::function<bool(const QString &)> isEjectable;
    /*  Why a Library Folders row's "Scan" cannot run on this folder now (a scan is
        already running, the folder is outside the catalog scope), or empty when it
        can. Set by MW, which holds the scanner and the scope table. Unset = always. */
    std::function<QString(const QString &)> catalogScanBlocked;
    QTreeWidgetItem *searchTrue = nullptr;
    QTreeWidgetItem *searchFalse = nullptr;
    QTreeWidgetItem *picks = nullptr;
    QTreeWidgetItem *ratings = nullptr;
    QTreeWidgetItem *labels = nullptr;
    QTreeWidgetItem *types = nullptr;
    QTreeWidgetItem *folders = nullptr;
    QTreeWidgetItem *collections = nullptr;
    QTreeWidgetItem *queries = nullptr;
    QTreeWidgetItem *models = nullptr;
    QTreeWidgetItem *titles = nullptr;
    QTreeWidgetItem *lenses = nullptr;
    QTreeWidgetItem *keywords = nullptr;
    QTreeWidgetItem *focalLengths = nullptr;
    QTreeWidgetItem *isos = nullptr;
    /*  MOST RECENT: Day, Week and Month, each a window ending on the newest capture
        date of the loaded set. See setRecentItems. */
    QTreeWidgetItem *recents = nullptr;
    QTreeWidgetItem *years = nullptr;
    QTreeWidgetItem *months = nullptr;
    QTreeWidgetItem *days = nullptr;      // day of the month
    QTreeWidgetItem *creators = nullptr;
    QTreeWidgetItem *gps = nullptr;
    QTreeWidgetItem *mapPins = nullptr;
    QTreeWidgetItem *places = nullptr;
    QTreeWidgetItem *availability = nullptr;
    // QTreeWidgetItem *missingThumbs;
    QTreeWidgetItem *compare = nullptr;
    QTreeWidgetItem *duplicateTwins = nullptr;
    /*  BURSTS (Utilities/burstgroups.h): "In a burst" / "Not in a burst", counted by
        BuildFilters from G::InBurstColumn like any row category. */
    QTreeWidgetItem *bursts = nullptr;
    QVariantMap stateBeforeTwins;       // persistableState; empty = none held

    QTreeWidgetItem *activeCategory = nullptr;   // category just filtered

    QString catSearch = "Search";
    QString catPick = "Picks";
    QString catRating = "Ratings";
    QString catLabel = "Color classes";
    QString catType = "File types";
    QString catCollection = "Collections";
    QString catQuery = "Queries";
    QString catFolder = "Folders";
    QString catRecent = "Most recent";
    QString catYear = "Years";
    QString catMonth = "Months of year";
    QString catDay = "Days of month";
    QString catModel = "Camera models";
    QString catLens = "Lenses";
    QString catFocalLength = "Focal lengths";
    QString catIso = "ISO";
    QString catTitle = "Titles";
    QString catKeyword = "Keywords";
    QString catCreator = "Creators";
    QString catGps = "GPS";
    QString catMapPin = "Map pin";
    QString catPlace = "Places";
    QString catAvailability = "Availability";
    // QString catMissingThumbs = "Missing embedded thumbs";
    QString catCompare = "Duplicates found";
    QString catDuplicateTwins = "Duplicates of";
    QString catBursts = "Bursts";
    /*  What the Search category SAYS. catSearch stays the key (filterCategoryToDmColumn,
        the "Filter on..." name check); only the row's text changed. */
    QString catSearchLabel = "Adhoc search";

    /*  GROUPS. The categories can be shown flat or under six group headers (Folders and
        files, Time, Selection, Camera, Metadata, Status) -- the toggle in the Filters
        title bar. Both arrangements use the SAME order; see categoryOrder.

        A GROUP IS ONLY AN ORGANISER. It has no column and no check state, filters
        nothing, and is skipped by SortFilter::compileFilters. It is lit in the filtering
        color while any category inside it is filtering, so a collapsed group still says
        where the filter is.

        CATEGORIES ARE NO LONGER ALWAYS TOP-LEVEL. Code that needs "is this a category
        header", "is this a filter item" or "which category is this item in" must ask
        isCategoryHeader / isFilterItem / categoryOf, never parent() == nullptr or a
        walk to the root: with groups on, the root of a keyword is "Metadata". */
    void setGrouped(bool grouped);
    bool isGrouped() const { return grouped; }
    bool isGroupHeader(const QTreeWidgetItem *item) const;
    bool isCategoryHeader(const QTreeWidgetItem *item) const;
    /*  The category an item belongs to, at any depth; the category itself for a header;
        nullptr for a group header or no item. */
    QTreeWidgetItem *categoryOf(const QTreeWidgetItem *item) const;
    /*  A row beneath a category (at any depth) -- not a category or a group header. */
    bool isFilterItem(const QTreeWidgetItem *item) const;
    /*  Every category header in display order: Search, the built-ins (categoryOrder),
        then the session categories. */
    QList<QTreeWidgetItem *> categoryHeaders() const;
    /*  Collapse every category (and anything open inside one) but leave the groups as
        they are -- what a new folder and solo mode want. collapseAll() would also close
        the groups, and with groups on that hides every category behind a click. */
    void collapseCategories();

    QMap<QString,int> filterCategoryToDmColumn;
//    QHash<QString,QString>categories;
    QLabel *filterLabel = nullptr;
    QProgressBar *bfProgressBar = nullptr;
    QFrame *msgFrame = nullptr;

    void createFilter(QTreeWidgetItem *cat, QString name);
    /*  THE VALUE A CHECKED ITEM IS COMPARED AGAINST, which is the item's own text for
        every category but one. SortFilter::compileFilters reads data(1, EditRole) and
        FilterPredicate compares it with what the model holds at Qt::EditRole -- so for
        Availability, whose column holds a CODE and whose item shows a WORD, the item
        must carry the code or nothing would ever match. See Catalog::availabilityCode. */
    QVariant filterValueFor(const QTreeWidgetItem *category, const QString &label) const;
    /*  The Bursts category's two words, for G::InBurstColumn's true and false. The
        snapshot counts by them; filterValueFor maps them back to the bool. */
    static QString burstLabel(bool inBurst);
    /*  Enable the Availability category only when a loaded row is something other than
        Present -- offline, missing or unreadable. It stays VISIBLE either way: hiding it
        answered a question the user never got to ask, and a category that comes and goes
        with the data is one nobody learns is there. Greyed, with its items showing, says
        "nothing here is unavailable" in the place the user is already looking. */
    void updateAvailabilityVisibility();
    void createPredefinedFilters();
    void createDynamicFilters();
    void removeChildrenDynamicFilters();
//    void updateCategoryItems(QStringList itemList, QTreeWidgetItem *category);
    void updateSearchCategoryCount(QMap<QString, int> itemMap, bool isFiltered);
    void updateCategoryItems(QMap<QString, int> itemMap, QTreeWidgetItem *category);
    void addCategoryItems(QMap<QString, int> itemMap, QTreeWidgetItem *category);
    /*  The Keywords category is the one NESTED category, because a keyword's identity is
        its full path. Reached through addCategoryItems rather than called directly, so
        every existing op dispatch and call site stays as it was. */
    void addKeywordItems(const QMap<QString, int> &pathCounts, QTreeWidgetItem *category);
    /*  The nested counterpart of updateCategoryItems, reached the same way: by
        delegation, so the op dispatch stays generic. */
    void updateKeywordItems(const QMap<QString, int> &pathCounts,
                            QTreeWidgetItem *category);
    /*  The Folders category is NESTED too: a folder's identity is its PATH, and a
        checked parent takes every folder beneath it (G::FolderPathsAllColumn). Built
        from PER-FOLDER counts, which it rolls up itself -- see Utilities/foldertree.h,
        the rules the Source panel's LibTree shares so the two trees agree. */
    void addFolderItems(const QMap<QString, int> &folderCounts, QTreeWidgetItem *category);
    void updateFolderItems(const QMap<QString, int> &folderCounts,
                           QTreeWidgetItem *category);
    /*  The Folders category's top-level rows. In Library scope MW passes the catalog's
        include folders, so the tree starts where the user's library does rather than at
        "/"; empty (Folders scope) means "the deepest folder they share". Takes effect at
        the next build, which a scope change always brings. */
    void setFolderAnchors(const QStringList &anchors) { folderAnchors = anchors; }
    /*  Put the anchors under a row for the DRIVE each is on ("Macintosh HD" > Photos).
        Library scope only: its anchors are the catalogued folders, which can be on any
        number of drives, and the drive is the first thing a library's location says.
        Takes effect at the next build, like setFolderAnchors. */
    void setFolderDrives(bool on) { folderDrives = on; }
    /*  A drive row in Folders. NOT A FILTER ITEM: it has no value and no checkbox, and
        itemsInCategory skips it, so no query, count or save ever sees it. A click on it
        includes (Opt: excludes) the folders beneath it -- see toggleDriveFilter. */
    bool isDriveItem(const QTreeWidgetItem *item) const
    {
        return item != nullptr && item->data(0, DriveRole).isValid();
    }
    /*  Marks each drive row in Folders (and a whole drive catalogued as one folder row)
        offline or not from the mount table, and restyles it. Called after a build and
        when a drive comes or goes (MW::onVolumesChanged). */
    void refreshOffline();
    /*  A click on a drive row: include (or with exclude, exclude) every folder beneath
        it, or clear them when they all already are. ONE filterChange. */
    void toggleDriveFilter(QTreeWidgetItem *drive, bool exclude);
    /*  File types sit under an Images and a Videos node (addTypeItems). The video
        extensions are Metadata::videoFormats, lower case; MW pushes them in once
        Metadata exists, which is after the panel is made. */
    void setVideoFormats(const QStringList &formats) { videoFormats = formats; }
    /*  An Images or Videos node in File types. Its value (data(1)) is the QStringList
        of the types beneath it, so a check on it includes or excludes all of them. */
    bool isTypeGroup(const QTreeWidgetItem *item) const
    {
        return item != nullptr && item->data(0, TypeGroupRole).isValid();
    }
    /*  "No keywords", the Keywords category's blank item: data(1) is "", and it matches
        the images that carry no keyword at all (FilterCategory::includeEmpty). It is NOT
        a keyword -- nothing that files, renames, merges or drags keywords may see it,
        which the empty path already keeps it out of almost everywhere. */
    bool isNoKeywordsItem(const QTreeWidgetItem *item) const
    {
        return item != nullptr && item->data(0, NoKeywordsRole).toBool();
    }
    /*  Keywords and Folders: categories whose items form a tree and are keyed on the
        PATH in data(1) rather than on their label. */
    bool isNestedCategory(const QTreeWidgetItem *category) const
    {
        return category != nullptr
               && (category == keywords || category == folders || category == collections
                   || category == queries || category == places);
    }
    /*  THE ONE FOLDER FILTER, as paths: what the Folders category includes (Checked) and
        excludes (PartiallyChecked). The Source panel's LibTree is a second view of it,
        and MW mirrors this into it after every filter change. */
    void folderFilterState(QStringList &includes, QStringList &excludes) const;
    /*  Set the Folders category to exactly this and apply it with ONE filterChange --
        what a LibTree click asks for. Every other category is left alone. Paths the
        category does not hold are returned in missing (nothing loaded is in them); false
        only when the category has not been built yet, which the caller must wait for. */
    bool setFolderFilter(const QStringList &includes, const QStringList &excludes,
                         QStringList *missing = nullptr);

    /*  THE LIBRARY SET CATEGORIES: Collections and Queries. Unlike every other category
        they are not built from the loaded rows by BuildFilters: their items are the
        user's collections and queries, which exist whether or not anything loaded is in
        them, so MW fills them from the store (setSetNodes) and pushes the loaded counts
        separately (setSetCounts, after every build). An item's value (data(1)) is the
        node's id, as text; nested like Folders; saved and restored by id.

        COLLECTIONS filter on G::CollectionsColumn, the ids of the collections a row is
        in, directly or through a sub-collection -- so a checked parent matches its own
        images AND every sub-collection's.
        QUERIES carry their query TEXT in QueryTextRole and are evaluated live per row
        (SortFilter::compileFilters -> FilterCategory::includeExprs); a parent Query is
        only an organiser -- it matches by its own query, which may be empty.

        Shown only in the Library (setLibrarySetsAvailable). The Collections and Queries
        panels are second views of these categories, as LibTree is of Folders. */
    struct CollectionItem
    {
        QString id;
        QString parentId;
        QString name;
        QString queryText;      // Queries only: the query, as text
    };
    void setSetNodes(QTreeWidgetItem *category, const QVector<CollectionItem> &nodes);
    void setSetCounts(QTreeWidgetItem *category, const QHash<QString, int> &countsById);
    void setFilterState(QTreeWidgetItem *category, QStringList &includes,
                        QStringList &excludes) const;
    /*  Set the category to exactly this, with ONE filterChange (none if nothing
        changed). Every other category is left alone. */
    void setSetFilter(QTreeWidgetItem *category, const QStringList &includes,
                      const QStringList &excludes);
    /*  Show both categories (Library) or hide them (Folders). Hiding unchecks them
        without a filterChange -- the caller is about to load something else -- since a
        hidden check would go on filtering where nobody could see it. */
    void setLibrarySetsAvailable(bool available);
    bool librarySetsAvailable() const { return setsShown; }
    bool isLibrarySetCategory(const QTreeWidgetItem *c) const
    {
        return c != nullptr && (c == collections || c == queries);
    }
    /*  THE SET CATEGORIES: the Library's two, and PLACES (Main/mwplaces.cpp), areas drawn
        on the map that filter on G::PlacesColumn. Places are filled, counted and checked
        through the same calls (setSetNodes, setSetCounts, setSetFilter) but are NOT the
        Library's: they are shown in Folders too, so setLibrarySetsAvailable leaves them
        alone. */
    bool isSetCategory(const QTreeWidgetItem *c) const
    {
        return isLibrarySetCategory(c) || (c != nullptr && c == places);
    }

    /*  THE MAP PIN CATEGORY: one item, "Images in the pin", checked by a click on a pin
        in the Map module (MW::applyMapPinFilter) and filtering on G::MapPinColumn,
        whose keys DataModel holds. Not built by BuildFilters: MW makes the item and
        gives it its count. ALWAYS SHOWN, greyed and empty until a pin is clicked, so
        the category says where it comes from (see updateAvailabilityVisibility for
        why nothing here comes and goes). A session choice, so never persisted, and
        dropped with a new folder or Library load (reset). The item stays when
        unchecked, so the pin can be checked again from here. */
    void setMapPinItem(int count);
    void clearMapPinItem();
    bool isMapPinFiltering() const;
    /*  THE "DUPLICATES OF" CATEGORY: one item, checked by "Show Duplicates of This
        Image" (MW::showDuplicateTwins), filtering on G::DuplicateTwinsColumn -- the map
        pin's pattern throughout: MW gives it its label and count, it is a session
        choice, and it is dropped with a new load. Greyed and empty until used. */
    void setDuplicateTwinsItem(int count, const QString &label);
    void clearDuplicateTwinsItem();
    bool isDuplicateTwinsFiltering() const;
    /*  THE FILTERS IT REPLACED COME BACK when it ends -- the item unchecked
        (itemClickedSignal), or the set rebuilt under it, a trash or a folder change
        (save). MW::showDuplicateTwins calls this BEFORE clearing them; a second Show
        while one is filtering keeps the first state. See Documentation.md 17.19.6. */
    void rememberStateBeforeTwins();
    /*  The query an item tests, as text, or empty for an ordinary value item: the Search
        row's text for searchTrue/searchFalse (unless it is the placeholder), a Query
        item's QueryTextRole. Read by SortFilter::compileFilters. */
    QString queryTextFor(const QTreeWidgetItem *item) const;
    /*  EVERY ACTIVE FILTER AS ONE QUERY: each filtering category ANDed, its includes ORed
        (ANDed for "Match all checked keywords"), its excludes as NONE -- the meaning
        SortFilter::compileFilters gives the same checks. A category with no query field
        (Map pins, Places, Availability, Compare, some "Filter on..." columns) is left
        out and named in notSaved. Empty when nothing a query can hold is filtering. */
    Query::Expr activeFiltersAsQuery(QStringList *notSaved = nullptr) const;
    /*  The saved Queries the Search row's "Load query" menu lists: name -> query text.
        MW pushes them whenever the Queries change. */
    void setSavedQueries(const QList<QPair<QString, QString>> &queries)
    {
        savedQueries = queries;
    }
    /*  The saved text queries of builds before Queries (QSettings array
        "SavedSearchQueries", name -> query), read once by MW's migration into the
        Queries panel. */
    static QList<QPair<QString, QString>> legacySavedSearchQueries();
    /*  Every filterable item beneath a category, at ANY depth. Categories other than
        Keywords are one level deep and this is just their children; writing the loops
        against it is what stops a nested category being half-handled. */
    QList<QTreeWidgetItem *> itemsInCategory(QTreeWidgetItem *category) const;
    /*  The key an itemMap from BuildFilters or the catalog is keyed on for this item: the
        LABEL everywhere except Keywords, where it is the PATH, because two keywords can
        share a leaf name and a label would collide them back together. */
    QString itemMapKey(const QTreeWidgetItem *category,
                       const QTreeWidgetItem *item) const;
    void updateFilteredCountPerItem(QMap<QString, int> itemMap, QTreeWidgetItem *category,
                                    QMap<QString, int> excludedMap = {});
    void updateUnfilteredCountPerItem(QMap<QString, int> itemMap, QTreeWidgetItem *category);
    void updateZeroCountCheckedItems(QMap<QString, int> itemMap, QTreeWidgetItem *category);
    void setCategoryBackground();      // re-reads G::headerGradientTop/Bottom
    void setCategoryBackground(QTreeWidgetItem *cat);
    void setSearchTextColor();         // prompt gray, query text color (MW shade setters)
    void setSearchNewFolder();
    void setCategoryFilterStatus(QTreeWidgetItem *item);
    bool isPredefinedNonZeroCount(QString itemName);
    void disableColorZeroCountItems();
    void disableAllItems(bool disable);
    void disableAllHeaders(bool disable);
    void disableColorAllHeaders(bool disable);
    void setProgressBarStyle();
    /*  MOST RECENT (Time group): Day, Week and Month, ROLLING WINDOWS ending on the
        newest capture date of the loaded set -- Day is that date, Week the 7 days ending
        on it, Month the days after the same date a month earlier, through it. The three
        items are permanent (created with the category); what changes with the set is
        each one's date range, carried as a query (QueryTextRole, "captured:a..b") and
        evaluated like a Query item (SortFilter::compileFilters), so the windows are exact
        across a month or year boundary, which Years / Months of year / Days of month
        cannot say. Filter > Most recent day (Shift+D) is the Day item. */
    static inline const QString recentDay = "Day";
    static inline const QString recentWeek = "Week";
    static inline const QString recentMonth = "Month";
    static QStringList recentLabels() { return {recentDay, recentWeek, recentMonth}; }
    //  The first date of a window ending on last; invalid for an unknown label.
    static QDate recentStart(const QDate &last, const QString &label);
    /*  Set the windows from the newest capture date (invalid: none, which hides the
        category and clears its checks) and the unfiltered counts. Emits filterChange when
        a CHECKED item's range moved, because the check now admits other rows. GUI
        thread; BuildFilters' FilterOp::RecentItems. */
    void setRecentItems(const QDate &last, const QMap<QString, int> &counts);
    //  Check (include) or uncheck one Most recent item. False when there is no date.
    bool setRecentChecked(const QString &label, bool checked);
    bool isRecentChecked(const QString &label) const;
    QDate recentLast;                   // the newest capture date the windows end on

    /* Set one item to include (Qt::Checked), exclude (Qt::PartiallyChecked) or off, then
       restyle it and emit filterChange. The one way an item's filter state changes. */
    void setItemFilterState(QTreeWidgetItem *item, Qt::CheckState state);
    /*  Exclude each Folders row directly beneath folder, WITHOUT a filterChange: the
        caller's setItemFilterState on folder emits the one change. Include folder plus
        this = "this folder only" (Shift+Cmd+Opt+click). */
    void excludeSubfolders(QTreeWidgetItem *folder);
    /*  True when folder is in the "this folder only" state excludeSubfolders leaves:
        included, and every folder directly in it excluded. */
    bool isThisFolderOnly(QTreeWidgetItem *folder) const;
    /*  Undo "this folder only": clear folder and the exclusions on the folders directly
        in it, in ONE filterChange. The second Shift+Cmd+Opt+click. */
    void clearThisFolderOnly(QTreeWidgetItem *folder);

    /* --- The Filter dock's shared-category interface (G::useFilterPanel) -----------
       The same tree renders both scopes: Folders from the datamodel via BuildFilters,
       and Catalog from the catalog via these. See Views/filterpanel.h. */

    /* Set the Search category's query programmatically -- a scope switch re-applying the
       text the user typed, not a user edit. Empty text restores the placeholder, which is
       what "no search" means to the predicate. The user types into the editable
       searchTrue tree item itself; see editSearchText. */
    void setSearchText(const QString &text);
    /* The live query. Named to avoid the private searchText member, which is the
       save/restore snapshot rather than the live value. */
    QString currentSearchText() const;
    /* Open the editor on the Search row: expand the category, scroll to it and edit.
       What F2 lands on, in either scope. */
    void editSearchText();

    /* Where the items in the tree came from. The datamodel-readiness guards
       (G::allMetadataAttempted, buildingFilters) apply only to FromDatamodel: a catalog
       query does not care whether the loaded folder has finished reading its metadata,
       and letting those guards swallow a click was what left the Filter dock's Load
       button disabled after checking a category item in Catalog scope. */
    enum CategorySource { FromDatamodel, FromCatalog };
    CategorySource categorySource() const { return categoriesFrom; }

    /* Replace every dynamic category's items with what the catalog holds, and hide the
       categories the index cannot answer. Returns false when there is no catalog. */
    bool loadCatalogCategories();
    /* Undo loadCatalogCategories' hiding, so the datamodel's own categories all come back
       when the scope returns to Folders. */
    void showAllCategories();

    /* The checked/excluded items as a catalog query. The caller supplies the text; this
       fills keywords, excludeKeywords and the generic include/exclude maps. */
    void fillQuery(CatalogQuery &q) const;
    /* Whether any item is checked or excluded in a category the CATALOG can answer --
       what the Catalog footer needs to know before offering to load anything. */
    bool isAnyCatalogFilter() const;
    /* Re-read which keywords the catalog has seen under more than one parent and repaint
       the Keywords category. GUI thread only -- it queries the catalog. */
    void setKeywordCategoryToolTip();

    QString diagnostics();

    bool combineRawJpg = false;
    bool buildingFilters = false;
    bool filtersBuilt = false;
    // bool abort = false;
    bool isReset = true;
    bool isSolo = true;
    QString buildingFiltersMsg = "Building filters.";

    QString searchString = "";
    QStringList ignoreSearchStrings;
    QString enterSearchString;
    bool itemCheckStateHasChanged = false;
    /*  Set while setSearchText is writing the searchTrue item, so the dataChanged
        override does not treat a programmatic write as a user edit and emit the whole
        searchStringChange/filterChange pair a second time. See setSearchText. */
    bool settingSearchText = false;

signals:
    void filterChange(QString source);
    void searchStringChange(QString searchString);
    /*  An unfiled keyword the user wants merged into the keyword list, with everything
        beneath it. The panel knows WHICH keyword and nothing else -- where it can go, how
        many photographs it touches and what the merge would add to the list are all
        questions about the vocabulary and the catalog, so MW answers them. See
        MW::mergeUnfiledKeyword. */
    void mergeUnfiledKeyword(const QString &path);
    /*  "Filter on..." was chosen. MW shows the columns and calls addSessionCategory. */
    void filterOnRequested();
    /*  The Search row's "Build query..." -- MW opens the Query Builder on
        currentSearchText() and writes the result back with setSearchText. */
    void queryBuilderRequested();
    /*  "Save search as Query..." -- MW names it and adds it to the Queries panel. */
    void saveAsQueryRequested(const QString &queryText);
    /*  "Save as a query..." -- EVERY active filter as one query (activeFiltersAsQuery).
        notSaved names the filtering categories a query has no field for. */
    void saveFiltersAsQueryRequested(const QString &queryText, const QStringList &notSaved);
    /*  Whether any category header is lit in the filtering color -- emitted only when
        that changes. MW colors the Filters title bar with it. */
    void filteringChanged(bool isFiltering);
    /*  Whether isAnyFilter -- anything at all for Clear filters to clear -- emitted only
        when that changes, from the same places as filteringChanged. MW enables
        clearAllFiltersAction with it. */
    void anyFilterChanged(bool any);
    /*  Thumbnails were dropped on a Folders row in Library scope: move these images
        (companions already filtered out) into that real folder, or copy them when the
        drop was an Opt/Alt copy (DragIntent::isMove false). rowKeys are the dragged
        rows (VersionKey::kRowKeysMime), so MW can say when a version moves its master.
        MW confirms, moves and refreshes -- see MW::moveImagesToFolder. */
    void moveImagesToFolderRequested(const QStringList &paths, const QStringList &rowKeys,
                                     const QString &folder, bool copy);
    /*  The context menu of a Folders row in Library scope (addFolderActions): rename,
        move or trash that real folder. MW asks, does it and refreshes -- see
        MW::renameLibraryFolder, MW::moveLibraryFolder, MW::trashLibraryFolder. */
    void renameFolderRequested(const QString &folder);
    // a Library Folders row's "New folder inside...": MW::newLibraryFolder
    void newFolderRequested(const QString &parent);
    // a Folders row's Reveal (either scope): MW::revealInFileBrowser
    void revealFolderRequested(const QString &folder);
    void moveFolderRequested(const QString &folder);
    void trashFolderRequested(const QString &folder);
    // a Library Folders row's Scan: MW::scanLibraryFolder, this folder and those inside
    void scanFolderRequested(const QString &folder);
    // a Library Folders row's "Add Bookmark" (addBookmarkAction): MW::addBookmark
    void addBookmarkRequested(const QString &folder);
    /*  A Folders drive row's "Eject <name>" (addFolderActions): MW::ejectUsb. */
    void ejectDriveRequested(const QString &root);
    /*  Cmd/Ctrl+Opt/Alt+click on an item: show only that item. MW clears every other
        filter -- categories, search text, pick/rating/color actions -- then includes
        it. See MW::filterOnlyItem. With Shift on a Folders row, thisFolderOnly: the
        folders inside it are excluded as well, so only its own images show. */
    void filterOnlyItemRequested(QTreeWidgetItem *item, bool thisFolderOnly = false);

public slots:

    /*  "Show current image folder": expand the Folders category down to the row for folder
        (or the deepest row above it) and scroll it to the centre. False, with reason,
        when there is no row to show. See MW::syncFiltersFolder. */
    bool syncToFolder(const QString &folder, QString &reason);
    bool isAnyFilter();
    bool isAnyFilterBut(const QTreeWidgetItem *category);
    void setEachCatTextColor();
    bool isCatFiltering(QTreeWidgetItem *item);
    void reset();
    void save();
    /*  Whether save() found anything checked -- what a caller restoring after a rebuild
        needs to know to decide whether the compiled predicate is now stale. */
    bool hasSavedStates() const { return !itemStates.isEmpty(); }
    void restore(bool keepMissing = false);
    /*  A folder Winnow itself renamed, moved (to = its new path) or trashed (to empty).
        The next restore() carries a saved Folders check at or under from to the new path,
        or drops it, instead of keeping it on an empty item. See restore. */
    void relocateFolderChecks(const QString &from, const QString &to);
    /*  A folder Winnow just made in the Library ("New folder inside..."). It holds no
        images, so no build would list it: it is put in the Folders tree now, under its
        parent, and remembered so every rebuild keeps it while it is on disk -- it is
        there to drop thumbnails on. MW stores it across sessions (EmptyFolders,
        userdata.db). forgetEmptyFolder takes it out again (undo of the new folder). */
    void addEmptyFolder(const QString &path);
    void forgetEmptyFolder(const QString &path);
    /*  The empty folders remembered from earlier sessions (EmptyFolders, userdata.db),
        set once at startup; the next build lists them. */
    void setEmptyFolders(const QStringList &paths);
    /*  A Library folder renamed or moved (to = its new path) by Winnow: the empty
        folders made this session at or under from follow it. */
    void relocateEmptyFolders(const QString &from, const QString &to);
    /*  Freeze the panel's painting across a rebuild of the SAME set, so it shows the
        old tree until the new one is complete. See holdPaint in filters.cpp. */
    void holdPaint(bool hold, const QString &src);
    void reportSaved();
    void disable();
    void enable();
    void disableEmptyCat();
    void invertFilters();
    void clearAll();
    void checkItem(QTreeWidgetItem *par, QString itemName, Qt::CheckState state);
    void uncheckAllFilters();
    void expandAllFilters();
    void collapseAllFilters();
    void expandCheckedFilters();
    void collapseAllFiltersExceptSearch();
    /*  The Keywords workflow's view of Filters: everything collapsed, the Keywords
        category (and its group heading, when grouped) expanded and scrolled to the top. */
    void focusKeywordsCategory();
    void toggleExpansion();
    void setPicksState(bool isChecked);
    void setRatingState(QString rating, bool isChecked);
    void setLabelState(QString label, bool isChecked);  // color class red, yellow...
    bool isRatingChecked(QString rating);
    bool isLabelChecked(QString label);
    bool isTitleChecked(QString title);
    bool isCreatorChecked(QString creator);
    bool isAnyCatItemChecked(QTreeWidgetItem *category);
    void updateProgress(int progress);
    void startBuildFilters(bool isReset = false);
    void finishedBuildFilters();
    void loadingDataModel(bool isLoaded);
    void loadingDataModelFailed();
    void setSoloMode(bool isSolo);
    bool otherHdrExpanded(QModelIndex thisIdx);
    void dataChanged(const QModelIndex &topLeft,
                     const QModelIndex &bottomRight,
                     const QVector<int> &roles = QVector<int>()) override;
    void itemClickedSignal(QTreeWidgetItem *item, int column);
    void howThisWorks();

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    /* Count columns pinned to the right edge -- see Utilities/pinnedcolumns.h. */
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;
    void scrollContentsBy(int dx, int dy) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void drawBranches(QPainter *painter, const QRect &rect,
                      const QModelIndex &index) const override;
    /*  DROP TO MOVE. Thumbnails dragged from the grid onto a Folders row in Library
        scope move into that folder. Every accept is a CopyAction: IconView::startDrag
        trashes the originals when the drop reports a move, and the move here is
        Winnow's own (FileOps::moveFile, sidecars and caches included). */
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

public:
    /*  THE GAP BETWEEN AN EXPAND ARROW AND THE CHECKBOX AFTER IT, in px. FiltersDelegate
        moves every check indicator (and its text) right by this, so a click aimed at the
        arrow has somewhere to land that is not the box. */
    static constexpr int checkGap = 8;
    /*  HOW FAR FiltersDelegate MOVES A CHECKABLE ITEM'S CONTENT RIGHT: checkGap past
        the expand arrow, which branchShift has moved one indentation right of the
        category header's arrow. 0 for anything not checkable. */
    int contentShift(const QModelIndex &index) const;

    /*  ITEM DATA ROLES on column 0. Both are state the item must CARRY rather than have
        recomputed, because styleFilterItem is the one place appearance is written and it
        runs on every check, rebuild and restore -- it cannot go and ask the vocabulary,
        and it must not lose a mark somebody else set. */
    enum ItemRole {
        /*  A top-level keyword whose name also appears inside the tree, drawn italic --
            see addKeywordItems. Held here because styleFilterItem builds its font from
            font() and would otherwise wipe the italic on the next click. */
        DuplicateRole = Qt::UserRole + 1,
        /*  This keyword's path is not in the AUTHORED vocabulary. Set by setVocabPaths
            and by addKeywordItems; read by styleFilterItem and by the unfiled filter. */
        UnfiledRole,
        /*  The category's name as createFilter was given it, which save() and restore()
            key on. NOT text(0): the Keywords header appends its unfiled count, and a
            key that moved with the display text would silently drop every restored
            keyword filter the first time that count changed. */
        CategoryNameRole,
        /*  On a category HEADER: its includes must ALL match, not any one. Only the
            Keywords header ever carries it -- see setKeywordsMatchAll. Read by
            SortFilter::compileFilters into FilterCategory::matchAll. */
        MatchAllRole,
        /*  On a category HEADER: a SESSION category, made by "Filter on..." from a column
            the panel has no category for. Read by SortFilter::compileFilters into
            FilterCategory::compareAsText. See addSessionCategory. */
        SessionRole,
        /*  On a Queries item: its query, as text (Utilities/queryexpr.h). See
            queryTextFor. */
        QueryTextRole,
        /*  On a GROUP header: the group's name. Its presence is what makes an item a
            group -- see isGroupHeader. NUMBERED CLEAR OF G::UserRoles: these roles
            share Qt::UserRole + n with them, and the next in sequence (+7) is
            G::ColumnRole, which every category carries -- so every category read as a
            group. */
        GroupRole = Qt::UserRole + 100,
        /*  On a BRANCH item (a keyword, folder or collection folder with items under
            it): something beneath it is checked, so it is drawn in the filtering yellow
            like a category header -- a collapsed branch still says where the filter is.
            Set by setEachCatTextColor, read by applyItemStyle. */
        DescendantFilteringRole,
        /*  On an Images or Videos node in File types: "Images" or "Videos", untranslated.
            See isTypeGroup. */
        TypeGroupRole,
        /*  On a DRIVE row in Folders: the volume's root path. See isDriveItem. */
        DriveRole,
        /*  On column 2 (Avail): true when the count shown is what an EXCLUSION removes --
            the item or one above it is excluded -- drawn in the disabled color and left
            out of any parent's sum. See updateFilteredCountPerItem. */
        AvailExcludedRole,
        /*  On an item beneath an excluded one (Folders, Keywords): it is excluded too --
            the exclusion matches every descendant -- so it is DRAWN excluded, struck
            through in red, though its own check state stays Unchecked and nothing is
            added to the filter. Set by setEachCatTextColor, read by applyItemStyle. */
        InheritedExclusionRole,
        /*  On the "No keywords" item in Keywords. See isNoKeywordsItem. */
        NoKeywordsRole,
        /*  On a drive row, or a whole-drive folder row, in Folders: its drive is not
            mounted. Drawn in G::offlineColor (applyItemStyle). See refreshOffline. */
        OfflineRole
    };

    /*  SESSION CATEGORIES ("Filter on..."). A column the panel has no category for --
        Aspect Ratio, Aperture, Make -- becomes a category at the bottom of the tree,
        built from the data by BuildFilters like any other, and lasts until Winnow quits:
        it survives folder changes, is never written to settings, and is hidden in
        Catalog scope because the index cannot answer an arbitrary column.

        The panel knows nothing about the datamodel's columns, so it only ASKS
        (filterOnRequested); MW offers the columns, adds the category and has it filled.
        See MW::filterOnColumn. */
    QTreeWidgetItem *addSessionCategory(int column, const QString &name);
    /*  Clear the category's checks and take it out of the tree. The item is RETIRED,
        not deleted: a BuildFilters run in flight may hold ops naming it, and an op on a
        detached item is harmless where one on a freed item is a crash. Emits
        filterChange when anything in it was checked. */
    void removeSessionCategory(QTreeWidgetItem *category);
    const QList<QTreeWidgetItem *> &sessionCategories() const { return sessionCats; }
    bool isSessionCategory(const QTreeWidgetItem *category) const
    {
        return category != nullptr
               && sessionCats.contains(const_cast<QTreeWidgetItem *>(category));
    }
    /*  Every column a category already reads, built-in and session -- what the "Filter
        on..." picker leaves out. */
    QList<int> categoryColumns() const;
    /*  Every category NAME in use, which the picker must not reuse: save() and restore()
        key on the name, so two categories called "Keywords" would share their checks. */
    QStringList categoryNames() const;

    /*  ANY OR ALL OF THE CHECKED KEYWORDS. Checked items in a category are OR-ed; for
        Keywords, where an image carries several, "Family AND Beach" is the question as
        often as "Family OR Beach". The mode is the any/all label on the Keywords header
        (click it) and the header's context menu. It resets to any with the categories,
        and travels through save()/restore(). Emits filterChange only when it changes
        what matches -- two or more keywords included. */
    bool keywordsMatchAll() const;
    void setKeywordsMatchAll(bool all);

    /*  THE AUTHORED VOCABULARY, PUSHED IN AS A VALUE rather than reached through a
        KeywordVocab *. The vocabulary is loaded lazily and its dock is off by default, so
        a pointer here would be null exactly when it was wanted and dangling if the dock
        were rebuilt; a set of folded paths cannot be either. MW::refreshFilterVocabMarking
        owns the pushing.

        AN EMPTY SET TURNS THE MARKING OFF, which is the important case: a fresh install
        has no authored vocabulary, and every keyword in the panel reading as an error
        would say the opposite of the truth. */
    void setVocabPaths(const QSet<QString> &pathsFold);

    /*  The keyword paths currently INCLUDED, which is what a drop onto the keyword list
        files. Excluded items (Qt::PartiallyChecked) are not sources: "not this one" does
        not name a keyword to move. */
    QStringList checkedKeywordPaths() const;
    /*  Include the keyword item at path and bring it into view. No filterChange: the
        caller (MW::filterOnKeywords) clears the other filters first and runs ONE. False
        when there is no such item -- nothing loaded carries the keyword. */
    bool checkKeywordItem(const QString &path);


    /*  What the panel is showing for one keyword: the Avail column (filtered = true) or
        the All column. -1 when the keyword has no item, which is deliberately distinct
        from 0. */
    int keywordItemCount(const QString &path, bool filtered = false) const;

    /*  How many unfiled BRANCHES there are, for the category header: an unfiled keyword
        item whose parent is filed or is the category itself. Everything beneath an
        unfiled item is unfiled too and is not counted again. */
    int unfiledKeywordCount() const;

    /*  Hide keyword items that ARE filed, keeping the ancestors of an unfiled one visible
        so its branch can still be read. Session-only, and re-applied after every
        keyword rebuild. */
    void setShowUnfiledOnly(bool showUnfiledOnly);
    bool isShowUnfiledOnly() const { return showUnfiledOnly; }

    /*  THE LARGEST COUNT A ROW CAN SHOW -- the number of images loaded. The two count
        columns were sized for "99999", so a catalog of 154,933 images drew "154,933"
        (seven characters with the separator) clipped or elided. Set once a load
        completes; the columns widen to fit it and never shrink below the old width. */
    void setCountCeiling(int maxCount);

    /*  The app stylesheet plus the panel's own smaller font (G::panelFontSize). Use this,
        not setStyleSheet(G::css), or the override is lost on the next restyle. */
    void applyCss(const QString &css);

private:
    bool setsShown = true;            // see setLibrarySetsAvailable

    /*  The Folders row under pos that a thumbnail drag may drop on, or nullptr: Library
        scope, a drag from inside Winnow, a folder item (not a header) that exists on
        disk. dropHover is the row painted as the target while a drag is over it -- an
        index, not the item, so a rebuild mid-drag cannot leave it dangling. */
    Qt::DropAction folderDropAction(const QDropEvent *event) const;
    QTreeWidgetItem *folderDropTarget(const QPoint &pos, const QDropEvent *event) const;
    void setDropHover(QTreeWidgetItem *item);
    QPersistentModelIndex dropHover;
    /*  The row syncToFolder just showed, painted like dropHover, flashing twice so
        the eye finds it. flashSeq lets a later flash outlive an earlier one's timers. */
    QPersistentModelIndex flashRow;
    int flashSeq = 0;

    struct Group {
        QTreeWidgetItem *item = nullptr;
        QList<QTreeWidgetItem *> cats;
    };
    QList<Group> groups;                // see setGrouped
    bool grouped = false;
    void createGroups();
    /*  The built-in categories below Search, in the one order both arrangements use --
        the groups' members, concatenated. */
    QList<QTreeWidgetItem *> categoryOrder() const;
    /*  Hide a group whose every category is hidden (Catalog scope hides several). */
    void updateGroupVisibility();
    /*  The closed/open arrow on every group and category header, from its expansion.
        Set after anything that expands or collapses more than the row clicked. */
    void syncHeaderIcons();
    /*  Emit filteringChanged and anyFilterChanged if either answer moved. */
    void notifyFilteringState();
    int lastFilteringState = -1;        // -1 = never emitted
    int lastAnyFilterState = -1;        // -1 = never emitted
    /*  isAnyFilterBut without taking the mutex (notifyFilteringState runs inside callers
        that may hold it). */
    bool anyFilterUnlocked(const QTreeWidgetItem *category);
    QMutex mutex;
    void resizeColumns();
    /* Horizontal scroll: column 0 widens to its widest shown row (see resizeColumns). */
    void scheduleContentWidth();
    void updateContentWidth();
    QTimer contentWidthTimer;   // debounce re-measure after expand/collapse/rebuild
    int contentWidth0 = 0;      // cached sizeHintForColumn(0)
    int countCeiling = 0;       // see setCountCeiling
    QLinearGradient categoryBackground;
    QFont categoryFont;
    QFont searchDefaultTextFont;
    QColor hdrIsFilteringColor;
    QColor hdrIsEmptyColor;
    int indentation = 0;
    bool hdrJustClicked = false;
    QModelIndex searchTrueIdx;
    bool debugFilters = false;
    /* Paint one item for its state: excluded (struck through, red) and, in the Keywords
       category, ambiguous (amber). The two compose -- an excluded ambiguous keyword must
       still read as both. */
    void styleFilterItem(QTreeWidgetItem *item);
    void applyItemStyle(QTreeWidgetItem *item);  // styleFilterItem minus the header test
    /*  Re-read UnfiledRole for every keyword item from vocabPathsFold, restyle them, and
        put the count on the category header. */
    void applyVocabMarking();
    /*  Show or hide keyword items for showUnfiledOnly. Returns true when anything at or
        beneath item is visible, which is how an unfiled node keeps its ancestors. */
    bool applyUnfiledVisibility(QTreeWidgetItem *item);
    /*  Expand every keyword item with a visible child, so with showUnfiledOnly on every
        unfiled keyword is on screen rather than inside a collapsed filed branch. */
    void expandToUnfiled();
    /*  "Keywords", or "Keywords (63 unfiled)". The stable name is in CategoryNameRole, so
        this may say whatever is most useful. */
    void updateKeywordCategoryHeader();
    /* True when this item may be included/excluded at all -- a child, enabled, and not
       one of the Search category's two fixed rows. */
    bool isFilterableItem(QTreeWidgetItem *item) const;

    /*  THE SEARCH ROW HAS ITS OWN CONTEXT MENU, because the query is a different kind of
        thing from the ticks below it: it is typed, it can outgrow the row it lives in,
        and it is worth keeping. So the row prepends its own three items -- a larger
        editor, save, and load -- to the panel's ordinary filter actions, which stay on
        the menu so that right-clicking the row is never a dead end for "clear all
        filters". Everything else in the tree keeps the include/exclude menu. */
    void showSearchQueryMenu(const QPoint &globalPos);
    /*  Append the dock's filter actions to any menu this class builds. The widget's
        context menu policy is DefaultContextMenu so that contextMenuEvent is reached at
        all, which means the actions are no longer shown by Qt -- see addFilterActions. */
    void addFilterActions(QMenu &menu);
    /*  The "Show unfiled only" toggle, appended to whichever menu a right-click in the
        Keywords category built. Returns it so the caller can recognise it. */
    QAction *addUnfiledAction(QMenu &menu);
    /*  "Match all checked keywords", appended beside the unfiled toggle. */
    QAction *addKeywordModeAction(QMenu &menu);
    /*  Reveal in Finder/Explorer/File Manager, on any Folders row in either scope; then
        Rename / Move / Move to trash, on a Folders row in Library scope only -- where the
        category is the user's real folder tree and the Source panel's FSTree, which has
        these for Folders scope, is not showing. Each is DISABLED WITH THE REASON when
        it cannot run (the Library is loading, the folder's drive is not connected, the
        row is a whole drive). An empty struct when the row is not a folder. */
    struct FolderActions {
        QString path;
        QAction *reveal = nullptr;
        QAction *newFolder = nullptr;
        QAction *rename = nullptr;
        QAction *move = nullptr;
        QAction *trash = nullptr;
        QAction *scan = nullptr;
        QAction *bookmark = nullptr;
        QAction *eject = nullptr;
        QString ejectRoot;              // the drive eject acts on
    };
    FolderActions addFolderActions(QMenu &menu, QTreeWidgetItem *item);
    /*  "Add Bookmark "name"" at the very bottom of a Library Folders row's menu, after
        addFilterActions, matching the FSTree menu in Folders scope. */
    void addBookmarkAction(QMenu &menu, FolderActions &fa);
    /*  Emit the request for chosen if it is one of fa's. Queued, so the dialogs MW
        opens run after the menu has gone and the tree may be rebuilt under them. */
    bool runFolderAction(const FolderActions &fa, QAction *chosen);
    /*  The any/all label in the Keywords header's Avail column: dimmed while fewer than
        two keywords are included, because the mode changes nothing until then. Called
        from setEachCatTextColor, which runs after every build and filter change. */
    void updateKeywordModeLabel();
    int includedKeywordCount() const;
    /*  Does the keyword list hold any branch whose leaf is this folded name? Answered
        from vocabPathsFold, which the panel already holds for the unfiled marking. */
    bool vocabHasLeaf(const QString &leafFold) const;
    QList<QPair<QString, QString>> savedQueries;    // see setSavedQueries
    /* SHIFT+CLICK RANGES, and where a range starts from. The anchor is the item last
       CHECKED, remembered as its category plus its text rather than as a pointer,
       because a category's items are destroyed and rebuilt every time the filters are
       rebuilt and a dangling pointer here would be a crash rather than a stale range. */
    QTreeWidgetItem *rangeAnchorCategory = nullptr;
    QString rangeAnchorItem;
    void noteRangeAnchor(QTreeWidgetItem *item);
    /* After an item in File types changes, clear whatever on its Images / Videos node or
       its types would contradict it or make it moot. See the definition. */
    void resolveTypeGroup(QTreeWidgetItem *item);
    /* Include every item between the anchor and this one, or clear them all when they
       are already all included. False when there is no usable anchor in this category,
       which leaves the click to be handled as an ordinary one. */
    bool applyRangeCheck(QTreeWidgetItem *item);
    /* The rows a Shift+click on item would range over, within its parent. False when
       there is no usable anchor there. Shared by applyRangeCheck and the context menu. */
    bool rangeRows(QTreeWidgetItem *item, int &first, int &last) const;
    /* Every filterable child of cat in rows first..last is included, so a range over
       them CLEARS rather than includes. */
    bool rangeAllIncluded(QTreeWidgetItem *cat, int first, int last) const;
    /* mousePressEvent settled the state itself, so the matching release must not reach
       the base class: it would emit itemClicked and toggle the item a second time. */
    bool swallowNextRelease = false;
    CategorySource categoriesFrom = FromDatamodel;
    QColor itemIsExcludedColor;
    /*  A keyword that matches no node in the authored list. A DULL red, deliberately
        unlike itemIsExcludedColor: "not in your keyword list" and "excluded from this
        filter" are different facts and must not be read as each other. */
    QColor itemIsUnfiledColor;
    /*  Folded paths of the authored vocabulary. Empty means unknown, not "nothing is
        filed" -- see setVocabPaths. */
    QSet<QString> vocabPathsFold;
    bool showUnfiledOnly = false;
    /*  Folded paths of the keyword items the user had open when showUnfiledOnly went on,
        so turning it off puts the tree back instead of leaving everything expanded. */
    QSet<QString> expandedBeforeUnfiled;
    QStringList folderAnchors;          // see setFolderAnchors
    QSet<QString> emptyFolders;         // see addEmptyFolder; normalized paths
    // the Folders node for an empty folder: found, or made under its parent's node
    QTreeWidgetItem *emptyFolderNode(const QString &path);
    // remove the Folders node for path if it is still an empty leaf
    void removeEmptyFolderNode(const QString &path);
    bool folderDrives = false;          // see setFolderDrives
    /* A drive row's label: the volume's name, or its root's last part. */
    QString driveLabel(const QString &root) const;
    /*  The drive row a folder is filed under: its cloud drive's root when it is in one
        (iCloud Drive, OneDrive ...: Utilities/cloudroots.h), else FolderTree::volumeRootOf. */
    static QString driveRootOf(const QString &path);
    QStringList videoFormats;           // see setVideoFormats
    /*  File types as a two-level tree: Images / Videos, then the types. */
    void addTypeItems(const QMap<QString, int> &itemMap, QTreeWidgetItem *category);
    void updateTypeItems(const QMap<QString, int> &itemMap, QTreeWidgetItem *category);
    void refreshTypeGroups();
    void refreshDriveCounts();
    void foldForeignLabels(QMap<QString, int> &itemMap);
    bool isEffectivelyExcluded(const QTreeWidgetItem *item,
                               const QTreeWidgetItem *category) const;
    void setAvailExcluded(QTreeWidgetItem *item, bool excluded);
    int sumChildAvail(QTreeWidgetItem *parent, bool *allExcluded) const;
    QList<QTreeWidgetItem *> sessionCats;       // see addSessionCategory
    QList<QTreeWidgetItem *> retiredSessionCats;    // see removeSessionCategory
    /*  "Filter on...", appended to every menu by addFilterActions. Owned here rather
        than in MW's filterActions because its enabled state and text follow the scope,
        which only this class knows at the moment the menu opens. */
    QAction *filterOnAction = nullptr;
    /*  "Save as a query...", appended after it -- enabled and labelled when the menu
        opens, from activeFiltersAsQuery. */
    QAction *saveFiltersAsQueryAction = nullptr;
    /*  THE EXPAND ARROW, WHERE IT IS DRAWN. branchShift is how far drawBranches moves an
        item's arrow (every depth) so the first level sits under the header's;
        headerIconRect is where the header's own arrow is painted. expanderHitRect is
        the arrow's click target (padded, and stopped short of the checkbox) for an item
        with children, or the icon of a header; null for anything else. */
    int branchShift(const QTreeWidgetItem *item) const;
    QRect headerIconRect(const QTreeWidgetItem *header) const;
    QRect expanderHitRect(QTreeWidgetItem *item) const;
    bool overExpander(const QPoint &p, QTreeWidgetItem **item = nullptr) const;
    void saveFiltersAsQuery();
    struct ItemState {
        /*  KEYED ON THE TOP-LEVEL CATEGORY AND THE ITEM'S FILTER VALUE, not on the
            item's parent and its label. Those were the same thing while every category
            was one level deep; with the Keywords category nested, an item's parent is
            another KEYWORD, so a saved state would look for "Heron" under "Bird" and a
            rebuild would silently restore nothing -- and silently, because restore()
            simply finds no match. The filter value is also unique where a label is not:
            it distinguishes the two Vancouvers, which the old key never could. */
        QString category;
        QString value;
        /* Qt::Checked (include) or Qt::PartiallyChecked (exclude). Unchecked items are
           not saved at all, so this is never Unchecked. */
        Qt::CheckState state = Qt::Checked;
    };
    QList<ItemState>itemStates;
    // {from, to} from relocateFolderChecks, applied and cleared by the next restore()
    QList<QPair<QString, QString>> folderRelocations;
    // {category, value} of every nested node open at save(); re-opened by restore()
    QSet<QPair<QString, QString>> expandedStates;
    bool paintHeld = false;
    QPointer<QLabel> heldSnapshot;  // the pre-rebuild tree, laid over it while held
    int heldScroll = 0;             // vertical scroll position at holdPaint(true)
    quint64 holdSeq = 0;            // matches a fallback release to its hold
    QTreeWidgetItem *emptyItemFor(const ItemState &state);
    /*  Every item that is not Unchecked, keyed as ItemState says. save()'s walk. */
    QList<ItemState> checkedItemStates() const;
    bool savedKeywordsMatchAll = false;     // the any/all mode, with itemStates
    QString searchText;
    /*  The Search row's own check, saved apart from itemStates: see restore(). Checked
        is the row's default, so a state saved before this existed restores as before. */
    Qt::CheckState searchCheckState = Qt::Checked;
};

#endif // FILTERS_H
