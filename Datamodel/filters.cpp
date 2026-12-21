#include "Datamodel/filters.h"
#include "Metadata/colorspaces.h"
#include <QLocale>
#include "Utilities/foldertree.h"
#include "Utilities/pinnedcolumns.h"
#include "Cache/catalog.h"
#include "Metadata/keywordpaths.h"
#include "Main/global.h"
#include "Utilities/htmlwindow.h"
#include "Utilities/fileops.h"
#include "Utilities/versionkey.h"
#include "Utilities/dragintent.h"
#include "Cache/mountsnapshot.h"
#include "Utilities/cloudroots.h"
#include <QStorageInfo>
#include <QStyleFactory>
#include <functional>

/*  THE FOLDERS CLICKS, named once for the Folders header's tooltip table and the folder
    row's context menu, so the two cannot disagree. Key names per platform. */
#ifdef Q_OS_MAC
static const QString kOpt = "Opt", kCmd = "Cmd";
#else
static const QString kOpt = "Alt", kCmd = "Ctrl";
#endif
namespace {
struct FolderClick { QString keys; QString what; };
QList<FolderClick> folderClicks()
{
    const QString solo = kCmd + "+" + kOpt + "+click";
    return {
        {"Click", "Include the folder and every folder in it"},
        {kOpt + "+click", "Exclude the folder and every folder in it"},
        {"Shift+click", "Include every folder from the last one checked to this one"},
        {solo, "Only this folder and its subfolders; every other filter is cleared"},
        {"Shift+" + solo, "Only this folder, not its subfolders; every other filter is "
                          "cleared. Again, or a click, to turn it off"},
    };
}

QString folderClicksTable()
{
/*
    THE CLICKS, AS A TABLE, on the Folders header and every folder row: five gestures do
    not fit a sentence. Rich text: Qt renders a ruled <table> (border-collapse) in a
    tooltip. The rules are secondaryTextColor, a grey that reads on the light and dark
    tooltip backgrounds alike.
*/
    const QColor rule = G::secondaryTextColor.isValid() ? G::secondaryTextColor
                                                        : QColor(128, 128, 128);
    const QString cell = "style=\"border:1px solid " + rule.name()
                         + "; padding:3px 8px; white-space:nowrap\"";
    QString tip = "<table cellspacing=\"0\" style=\"border-collapse:collapse; "
                  "border:1px solid " + rule.name() + "\">"
                  "<tr><th " + cell + ">Click</th><th " + cell + ">What it does</th></tr>";
    for (const FolderClick &c : folderClicks())
        tip += "<tr><td " + cell + ">" + c.keys + "</td><td " + cell + ">" + c.what
               + "</td></tr>";
    return tip + "</table>";
}

class FolderItem : public QTreeWidgetItem
{
/*
    A FOLDERS ROW, whose tooltip -- path, the drag hint in Library scope, then the click
    table -- is made when asked for, not stored: a ~2 KB rich-text copy on each of a
    Library's thousands of folder rows would be waste. It is answered through
    ToolTipRole, not a viewportEvent override, because MW::eventFilter (a qApp filter)
    takes every item-view ToolTip first, reads ToolTipRole and SWALLOWS the event when
    it is empty -- an override never sees it.
*/
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    QVariant data(int column, int role) const override
    {
        if (role != Qt::ToolTipRole) return QTreeWidgetItem::data(column, role);
        const QString path = QTreeWidgetItem::data(1, Qt::EditRole).toString();
        QString tip = "<p style=\"white-space:nowrap\">"
                      + QDir::toNativeSeparators(path).toHtmlEscaped() + "</p>";
        /*  On an unplugged drive: say so, and what still works. The mark is on the
            drive's row (see Filters::refreshOffline), which may be this row or one
            above it. */
        for (const QTreeWidgetItem *up = this; up; up = up->parent())
            if (up->data(0, Filters::OfflineRole).toBool()) {
                tip += "<p>Offline: its drive is not connected. Its images can still be "
                       "browsed from their thumbnails and searched; connect the drive "
                       "to open or edit them.</p>";
                break;
            }
        if (G::scope == G::Scope::Catalog)
            tip += "<p>Drag thumbnails here to move them into this folder.</p>";
        return tip + folderClicksTable() + "<p>Right-click for these as a menu.</p>";
    }
};
}

/*
    OVERVIEW

    The Filters QTreeWidget is part of the filterDock - a window that includes:

    • filterTitleBar with several buttons
    • msgFrame with filterLabel and bfProgressBar
    • filters (the tree showing all the filter criterea)

    The filterDock is created in MW::createFilterDock in initialize.cpp

    When a very large folder is loaded and filters is selected, if not all metadata
    has been loaded, then the loading progress is signalled from MetaRead or DataModel
    to Filters::updateProgress.
*/

class FiltersDelegate : public QStyledItemDelegate
{
public:
    explicit FiltersDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) { }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        /* The width is the content's -- checkbox, icon, text, plus the contentShift the
           item is painted at -- so Filters::sizeHintForColumn(0) measures what a row
           needs and the column can widen past the viewport (horizontal scroll). */
        int height = qRound(G::strFontSize.toInt() * 1.7 * G::ptToPx);
        int width = QStyledItemDelegate::sizeHint(option, index).width();
        if (const Filters *f = qobject_cast<const Filters *>(option.widget))
            width += f->contentShift(index);
        return QSize(width + 6, height);
    }

    /*  A CHECKABLE ITEM STARTS Filters::contentShift TO THE RIGHT, so its box is clear
        of the expand arrow before it. Painting, the click test on the box (editorEvent)
        and the Search row's editor all take the SAME shifted rect, or the box drawn and
        the box clicked would part company. */
    static QStyleOptionViewItem shifted(const QStyleOptionViewItem &option,
                                        const QModelIndex &index)
    {
        QStyleOptionViewItem o(option);
        if (const Filters *f = qobject_cast<const Filters *>(option.widget))
            o.rect.setLeft(o.rect.left() + f->contentShift(index));
        return o;
    }
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(painter, shifted(option, index), index);
    }
    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option, const QModelIndex &index) override
    {
        return QStyledItemDelegate::editorEvent(event, model, shifted(option, index), index);
    }
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override
    {
        QStyledItemDelegate::updateEditorGeometry(editor, shifted(option, index), index);
    }

    /*  THE SEARCH PROMPT IS NOT TEXT TO EDIT. Clicking "Enter search query" opens an
        empty editor, and committing it still empty leaves the prompt as it was rather
        than writing "" (which dataChanged would turn back into the prompt anyway, after
        a needless searchStringChange and filterChange). */
    static bool isPrompt(const QModelIndex &index, const QObject *delegateParent)
    {
        const Filters *f = qobject_cast<const Filters *>(delegateParent);
        return f && index.column() == 0
               && index.data(Qt::EditRole).toString() == f->enterSearchString;
    }
    void setEditorData(QWidget *editor, const QModelIndex &index) const override
    {
        if (auto *le = qobject_cast<QLineEdit *>(editor); le && isPrompt(index, parent())) {
            le->clear();
            return;
        }
        QStyledItemDelegate::setEditorData(editor, index);
    }
    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override
    {
        if (auto *le = qobject_cast<QLineEdit *>(editor);
            le && le->text().trimmed().isEmpty() && isPrompt(index, parent()))
            return;
        QStyledItemDelegate::setModelData(editor, model, index);
    }

    /*  WHERE paint() PUTS THE ITEM'S ICON. The option is completed by initStyleOption,
        as paint() completes it -- the icon's actual size, the text, the font -- so the
        rect is the one drawn. A bare QTreeView::initViewItemOption put a header's arrow
        icon ~6 px left of where it is painted. */
    QRect decorationRect(const QStyleOptionViewItem &option,
                         const QModelIndex &index) const
    {
        QStyleOptionViewItem o(shifted(option, index));
        initStyleOption(&o, index);
        const QWidget *w = o.widget;
        QStyle *style = w ? w->style() : QApplication::style();
        return style->subElementRect(QStyle::SE_ItemViewItemDecoration, &o, w);
    }
};

Filters::Filters(QWidget *parent) : QTreeWidget(parent)
{
/*
    Used to define criteria for filtering the datamodel, based on which items are checked
    in the tree.

    The tree contains top level items (Categories ie Ratings, Color Classes, File types
    ...). For each top level item the children are the filter choices to filter
    DataModel->Proxy (dm->sf). The categories are divided into predefined (Search)
    and dynamic categories based on existing metadata (Ratings, Labels, File types,
    Camera Models, Focal Lengths, Titles etc).

    The tree columns are:
        0   CheckBox filter item (includes name)
        1   The value to filter (hidden)
        2   The number of proxy rows containing the value
        3   The number of datamodel rows containing the value

    The dynamic filter options are populated by DataModel on demand when the user filters
    or the filters dock has focus.

    The actual filtering is executed in SortFilter subclass of QSortFilterProxy (sf) in
    DataModel.

    The QTreeWidget does not support solo mode, so the decoration tree expansion is
    dissabled, and expansion/collapse is executed in the mousePressEvent.  The
    header row labels are modified with an icon to replicate the decoration arrow
    heads.

    When a criteria item checkbox is clicked:

        • Signals MW::filterChange.
        • Load all metadata if not already done.
        • SortFilter::filterChange() triggers SortFilter::filterAcceptsRow for all rows
          in the DataModel.
        • Each DataModel row is compared to all the checked filter items from QTreeWidget,
          updating the proxy model dm->sf.
        • BuildFilters updates the filtered item counts in QTreeWidget.
        • The proxy dm->sf is resorted.
        • The status bar is updated.
        • If dm->sf contains dm->currentDmIdx then scroll to it, else set to zero.
        • Rebuild the image cache.
        • Scroll to current.

    Category and item behavior


*/
    if (G::isLogger) G::log("Filters::Filters");
    // keeps the Avail/All labels above the pinned count columns (pinnedcolumns.h)
    setHeader(new PinnedColumns::Header(this));
    viewport()->setObjectName("FiltersViewport");
    // hover feedback over the expand arrows -- see mouseMoveEvent
    viewport()->setMouseTracking(true);
    setRootIsDecorated(false);
    setSelectionMode(QAbstractItemView::NoSelection);
    // thumbnails dropped on a Folders row move there (Library scope) -- see dropEvent
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDragEnabled(false);
    setDropIndicatorShown(false);
    setColumnCount(4);
//    setHeaderHidden(true);
    setColumnWidth(0, 250); // chkBox + description
    setColumnWidth(1, 50);  // value to filter (hidden)
    setColumnWidth(2, 50);  // number of proxy rows containing the value (filtered)
    setColumnWidth(3, 50);  // number of datamodel rows containing the value

    // Headerlabel set in search header: {"", "Value", "Avail", "Raw+Jpg", "All"}
    header()->setDefaultAlignment(Qt::AlignCenter);
    QStringList hdrLabels = {"", "Value", "Avail", "All"};
    this->setHeaderLabels(hdrLabels);
    /*  "Avail", not "Filter": the count is FACETED -- taken over the rows every OTHER
        category admits (BuildFilters::addFacets) -- so it is what checking the item
        would make available, not what is showing. */
    headerItem()->setToolTip(2, "Images available for this item, based on the current "
                                "filtration.\nOn an excluded item, greyed: the images the "
                                "exclusion removes.");
    /* how to add pixmap to a header
    model()->setHeaderData(0, Qt::Horizontal, QVariant::fromValue(QIcon(":/images/branch-closed-winnow.png")), Qt::DecorationRole);
    */

    // Cannot hide columns until tree fully initialized - see resizeColumns

    indentation = 14;
    setIndentation(indentation);

    hdrIsFilteringColor = G::attentionColor;
    hdrIsEmptyColor = G::disabledColor;
    /* Red reads as "taken out", and does not collide with the yellow a filtering
       category header uses, which sits on a different row. (An amber "ambiguous keyword"
       color lived here too, until path identity made ambiguity impossible.) */
    itemIsExcludedColor = G::excludedColor;
    itemIsUnfiledColor = G::unfiledKeywordColor;


    categoryBackground.setStart(0, 0);
    categoryBackground.setFinalStop(0, 18);
    categoryBackground.setColorAt(0, G::headerGradientTop);
    categoryBackground.setColorAt(1, G::headerGradientBottom);
    categoryFont = this->font();

    /*  The prompt in the Search category row when there is no query. It is also what
        "no search" IS: ignoreSearchStrings is what DataModel::searchStringChange tests,
        so the placeholder text must stay in that list. */
    enterSearchString = "Enter search query";
    ignoreSearchStrings << "" << enterSearchString << enterSearchString.toLower();
    searchDefaultTextFont = font();
    searchDefaultTextFont.setItalic(true);

    filterCategoryToDmColumn[catSearch] = G::SearchColumn;

    filterCategoryToDmColumn[catPick] = G::PickColumn;
    filterCategoryToDmColumn[catRating] = G::RatingColumn;
    filterCategoryToDmColumn[catLabel] = G::LabelColumn;
    filterCategoryToDmColumn[catType] = G::TypeColumn;
    /* The folder AND every folder above it (FolderTree::ancestry), so a checked parent
       folder matches the images of every folder beneath it -- the same move the Keywords
       category makes. The item's value is the folder's PATH, never its name: 22 of one
       library's 1,599 folder names were used more than once. */
    filterCategoryToDmColumn[catFolder] = G::FolderPathsAllColumn;
    /* The ids of the collections an image is directly in -- see setSetNodes. */
    filterCategoryToDmColumn[catCollection] = G::CollectionsColumn;
    /* Queries read no one column: each item carries an expression (QueryTextRole). -1
       is no column; compileFilters never fetches it for an expression-only category. */
    filterCategoryToDmColumn[catQuery] = -1;
    /* Most recent reads no one column either: its items are date-range queries. */
    filterCategoryToDmColumn[catRecent] = -1;
    filterCategoryToDmColumn[catYear] = G::YearColumn;
    filterCategoryToDmColumn[catMonth] = G::MonthColumn;
    filterCategoryToDmColumn[catDay] = G::DayColumn;
    filterCategoryToDmColumn[catModel] = G::CameraModelColumn;
    filterCategoryToDmColumn[catLens] = G::LensColumn;
    filterCategoryToDmColumn[catFocalLength] = G::FocalLengthColumn;
    filterCategoryToDmColumn[catIso] = G::ISOColumn;
    filterCategoryToDmColumn[catTitle] = G::TitleColumn;
    /* The FLAT vocabulary (leaves + every hierarchy node), not the literal dc:subject, so
       a Lightroom tag written both ways is one filter item and an ancestor is filterable
       in its own right. See Metadata/keywordpaths.h. */
    filterCategoryToDmColumn[catKeyword] = G::KeywordsAllColumn;
    filterCategoryToDmColumn[catCreator] = G::CreatorColumn;
    /* "True"/"False": whether the image has coordinates, derived from G::GPSCoordColumn. */
    filterCategoryToDmColumn[catGps] = G::HasGPSColumn;
    /* true for the images in the map pin last clicked -- see setMapPinItem. */
    filterCategoryToDmColumn[catMapPin] = G::MapPinColumn;
    /* The ids of the places an image was taken in -- see MW::refreshPlaceMembership. */
    filterCategoryToDmColumn[catPlace] = G::PlacesColumn;
    filterCategoryToDmColumn[catAvailability] = G::AvailabilityColumn;
    // filterCategoryToDmColumn[catMissingThumbs] = G::MissingThumbColumn;
    filterCategoryToDmColumn[catCompare] = G::CompareColumn;
    /* true for the duplicates "Show Duplicates of This Image" chose. */
    filterCategoryToDmColumn[catDuplicateTwins] = G::DuplicateTwinsColumn;
    /* true for an image in a burst -- see DataModel::rebuildBursts. */
    filterCategoryToDmColumn[catBursts] = G::InBurstColumn;

    createPredefinedFilters();
    createDynamicFilters();
    createGroups();
    updateKeywordModeLabel();       // the any/all control is there from the start
    setCategoryBackground();

    setItemDelegate(new FiltersDelegate(this));

    /* Re-measure column 0 whenever the shown rows may have changed, so a deep keyword
       branch or a long item gets a horizontal scroll bar instead of eliding. */
    contentWidthTimer.setSingleShot(true);
    connect(&contentWidthTimer, &QTimer::timeout, this, &Filters::updateContentWidth);
    connect(this, &QTreeView::expanded, this, &Filters::scheduleContentWidth);
    connect(this, &QTreeView::collapsed, this, &Filters::scheduleContentWidth);
    connect(model(), &QAbstractItemModel::rowsInserted, this, &Filters::scheduleContentWidth);
    connect(model(), &QAbstractItemModel::rowsRemoved, this, &Filters::scheduleContentWidth);
    connect(model(), &QAbstractItemModel::layoutChanged, this, &Filters::scheduleContentWidth);
    connect(model(), &QAbstractItemModel::modelReset, this, &Filters::scheduleContentWidth);
    connect(model(), &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &tl, const QModelIndex &br) {
        // counts and check states change constantly; only column 0 text matters here
        if (tl.column() <= 0 && br.column() >= 0) scheduleContentWidth();
    });

#ifdef Q_OS_WIN
    // The native Windows widget style draws a 1px vertical separator at the
    // column boundary in tree bodies; the macOS style does not. Fusion matches
    // the Mac behaviour (no separator). The app-wide stylesheet still applies on
    // top, so the rest of the appearance is unchanged.
    if (QStyle *fusion = QStyleFactory::create("Fusion")) {
        fusion->setParent(this);
        setStyle(fusion);
    }
#endif

    setFocusPolicy(Qt::NoFocus);

    /* Sits above the filters QTreeWidget and is used to message that the filters are
       being rebuilt.  Set invisible at start and rendered visible when building filters */
    filterLabel = new QLabel;
    filterLabel->setWordWrap(true);
    filterLabel->setText(buildingFiltersMsg);
    filterLabel->setAlignment(Qt::AlignCenter);
    filterLabel->setStyleSheet("QLabel {color:cadetblue;}");
    filterLabel->setVisible(false);

    bfProgressBar = new QProgressBar;
    bfProgressBar->setFixedHeight(6);
    bfProgressBar->setTextVisible(false);
    setProgressBarStyle();
    bfProgressBar->setValue(0);

    disableAllHeaders(true);

    debugFilters = false;

    connect(this, &Filters::itemClicked, this, &Filters::itemClickedSignal);
    /*  The header arrows follow the expansion however it changed -- a click, the branch
        control of a nested header, or a programmatic expand. */
    auto syncIcon = [this](QTreeWidgetItem *item) {
        if (!isGroupHeader(item) && !isCategoryHeader(item)) return;
        item->setIcon(0, QIcon(item->isExpanded() ? ":/images/branch-open-winnow.png"
                                                  : ":/images/branch-closed-winnow.png"));
    };
    connect(this, &QTreeWidget::itemExpanded, this, syncIcon);
    connect(this, &QTreeWidget::itemCollapsed, this, syncIcon);

    filterOnAction = new QAction("Add filter category...", this);
    filterOnAction->setToolTip("Add a filter category for any column that does not have "
                               "one, such as Aspect Ratio.\nIt lasts until Winnow quits.");
    connect(filterOnAction, &QAction::triggered, this, &Filters::filterOnRequested);

    saveFiltersAsQueryAction = new QAction("Save as a query...", this);
    connect(saveFiltersAsQueryAction, &QAction::triggered,
            this, &Filters::saveFiltersAsQuery);
}

void Filters::createPredefinedFilters()
{
/*
    Predefined filters are edited by the user: Search only.
*/
    if (G::isLogger) G::log("Filters::createPredefinedFilters");
    if (debugFilters)
        qDebug() << "Filters::createPredefinedFilters"
                    ;
    search = new QTreeWidgetItem(this);
    search->setText(0, catSearchLabel);
    search->setFont(0, categoryFont);
    search->setIcon(0, QIcon(":/images/branch-closed-winnow.png"));
    search->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
    search->setData(0, G::ColumnRole, G::SearchColumn);

    searchTrue = new QTreeWidgetItem(search);
    searchTrue->setText(0, enterSearchString);
    searchTrue->setCheckState(0, Qt::Checked);
    /*  bool, matching what the SearchColumn now holds -- searchFalse below was
        already a bool, so the two halves of one category disagreed. QVariant
        comparison converts between the two, so this was never a live matching
        bug (measured, see "Settling Search and Ingested" in Documentation.txt);
        it is settled so that nothing has to keep relying on that. */
    searchTrue->setData(1, Qt::EditRole, true);
    searchTrue->setFlags(searchTrue->flags() | Qt::ItemIsEditable);
    searchTrue->setFont(0, searchDefaultTextFont);
    setSearchTextColor();
    searchTrue->setToolTip(0,
        "Click to type a search, then press Return.\n"
        "Use OR, \"quotes\" and -word to refine it. Click ? in the title bar for more.\n"
        "Right-click to save or load queries.");
    searchTrueIdx = indexFromItem(searchTrue, 0);

    searchFalse = new QTreeWidgetItem(search);
    searchFalse->setText(0, "No match");
    searchFalse->setCheckState(0, Qt::Unchecked);
    searchFalse->setData(1, Qt::EditRole, false);
}

void Filters::createFilter(QTreeWidgetItem *cat, QString name)
{
    if (G::isLogger) G::log("Filters::createFilter", name);
    if (debugFilters)
        qDebug() << "Filters::createFilter"
                 << "name =" << name
                 << "cat =" << cat->text(0)
                    ;
    cat->setText(0, name);
    /*  THE STABLE NAME, which save() and restore() key on. text(0) is the DISPLAY and the
        Keywords header appends its unfiled count to it; keying the saved filters on
        something that moves with a count would drop every restored keyword filter the
        first time a keyword was filed. */
    cat->setData(0, CategoryNameRole, name);
    cat->setData(0, G::ColumnRole, filterCategoryToDmColumn[name]);
    cat->setIcon(0, QIcon(":/images/branch-closed-winnow.png"));
}

void Filters::createDynamicFilters()
{
/*
    Dynamic filters change with the model data and apply to file metadata such as file
    type, camera model etc. When a new folder is selected each dynamic filter column is
    scanned for unique elements which are added to the dynamic filter by
    addCategoryFromData.
*/
    if (G::isLogger) G::log("Filters::createDynamicFilters");
    if (debugFilters)
        qDebug() << "Filters::createDynamicFilters"
                    ;

    /*  Created DETACHED: createGroups decides where they go (setGrouped places them in
        categoryOrder, flat or under their group). */
    folders = new QTreeWidgetItem();
    collections = new QTreeWidgetItem();
    queries = new QTreeWidgetItem();
    picks = new QTreeWidgetItem();
    ratings = new QTreeWidgetItem();
    labels = new QTreeWidgetItem();
    types = new QTreeWidgetItem();
    recents = new QTreeWidgetItem();
    years = new QTreeWidgetItem();
    months = new QTreeWidgetItem();
    days = new QTreeWidgetItem();
    models = new QTreeWidgetItem();
    lenses = new QTreeWidgetItem();
    focalLengths = new QTreeWidgetItem();
    isos = new QTreeWidgetItem();
    titles = new QTreeWidgetItem();
    keywords = new QTreeWidgetItem();
    creators = new QTreeWidgetItem();
    gps = new QTreeWidgetItem();
    mapPins = new QTreeWidgetItem();
    places = new QTreeWidgetItem();
    availability = new QTreeWidgetItem();
    // missingThumbs = new QTreeWidgetItem();
    compare = new QTreeWidgetItem();
    duplicateTwins = new QTreeWidgetItem();
    bursts = new QTreeWidgetItem();

    createFilter(picks, catPick);
    createFilter(ratings, catRating);
    createFilter(labels, catLabel);
    createFilter(types, catType);
    createFilter(folders, catFolder);
    folders->setToolTip(0, folderClicksTable());
    createFilter(collections, catCollection);
    createFilter(queries, catQuery);
    queries->setToolTip(0, tr("Your saved queries, from the Queries panel.\n"
                              "Check one to show only the images it matches; it combines "
                              "with every other filter.\nLibrary only."));
    collections->setToolTip(0, tr("Your collections, from the Collections panel.\n"
                                  "Check one to show only its images; it combines with "
                                  "every other filter.\nLibrary only."));
    createFilter(recents, catRecent);
    recents->setToolTip(0, tr("The images taken most recently, counted back from the "
                              "newest capture date in the set.\nDay is that date, Week "
                              "the 7 days ending on it and Month the month ending on it."
                              "\nFilter > Most recent day (Shift+D) checks Day."));
    /*  PERMANENT ITEMS, like the predefined Picks: a set changes their date ranges and
        counts (setRecentItems), never which items there are. Hidden until a build finds
        a capture date: see createGroups, since setHidden is ignored before the item is
        in the tree. */
    for (const QString &label : recentLabels()) {
        QTreeWidgetItem *item = new QTreeWidgetItem(recents);
        item->setText(0, label);
        item->setCheckState(0, Qt::Unchecked);
        item->setData(1, Qt::EditRole, label);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
    }
    createFilter(years, catYear);
    createFilter(months, catMonth);
    createFilter(days, catDay);
    createFilter(models, catModel);
    createFilter(lenses, catLens);
    createFilter(focalLengths, catFocalLength);
    createFilter(isos, catIso);
    createFilter(titles, catTitle);
    createFilter(keywords, catKeyword);
    createFilter(creators, catCreator);
    createFilter(gps, catGps);
    createFilter(places, catPlace);
    places->setToolTip(0, tr("Areas you drew on the map. Shows the images taken inside "
                             "them."));
    createFilter(mapPins, catMapPin);
    mapPins->setToolTip(0, tr("The images in the map pin you clicked. Uncheck to show "
                              "all images again."));
    createFilter(availability, catAvailability);
    // createFilter(missingThumbs, catMissingThumbs);
    createFilter(compare, catCompare);
    createFilter(duplicateTwins, catDuplicateTwins);
    duplicateTwins->setToolTip(0, tr("A duplicate and its twins, from right-click > "
                                     "Show Duplicates of This Image.\nUncheck to show "
                                     "all images again."));
    createFilter(bursts, catBursts);
    bursts->setToolTip(0, tr("Images taken in quick succession by one camera: a focus "
                             "stack, a bracket or an action burst. A new burst starts "
                             "when the next frame comes 2 seconds or more later. Only "
                             "images with a capture date count, and a raw+JPG pair or "
                             "a version is one frame.\nRight-click a thumbnail > Select "
                             "This Burst selects the rest of its burst."));
}

Filters::~Filters()
{
    /* Members die before ~QTreeWidget clears the model, and clearing it emits
       rowsRemoved: connected, scheduleContentWidth would start the destroyed
       contentWidthTimer (heap corruption, caught by glibc on Linux). */
    disconnect(model(), nullptr, this, nullptr);
    // flat: the group headers are detached and childless, so not the tree's to delete
    for (const Group &g : std::as_const(groups))
        if (!g.item->treeWidget()) delete g.item;
}

void Filters::createGroups()
{
/*
    The six group headers and their members, then the categories placed flat. The
    member lists ARE the category order -- see categoryOrder -- so the flat and grouped
    arrangements cannot disagree about it.
*/
    if (G::isLogger) G::log("Filters::createGroups");
    auto add = [this](const QString &name, const QList<QTreeWidgetItem *> &cats) {
        Group g;
        g.item = new QTreeWidgetItem();             // detached until grouped
        g.item->setText(0, name);
        g.item->setData(0, GroupRole, name);
        QFont f = categoryFont;
        f.setBold(true);
        g.item->setFont(0, f);
        g.item->setIcon(0, QIcon(":/images/branch-open-winnow.png"));
        g.cats = cats;
        groups << g;
    };
    add(tr("Folders and files"), {folders, collections, queries, types});
    add(tr("Time"),              {recents, years, months, days});
    add(tr("Selection"),         {picks, ratings, labels});
    add(tr("Camera"),            {models, lenses, focalLengths, isos});
    add(tr("Metadata"),          {titles, creators, gps, places, mapPins, keywords});
    add(tr("Status"),            {availability, compare, duplicateTwins, bursts});

    for (QTreeWidgetItem *cat : categoryOrder()) addTopLevelItem(cat);
    /* Only now: QTreeWidgetItem::setHidden does nothing on an item not yet in a tree.
       Most recent has nothing to offer until a build finds a capture date. */
    recents->setHidden(!recentLast.isValid());
}

QList<QTreeWidgetItem *> Filters::categoryOrder() const
{
    QList<QTreeWidgetItem *> out;
    for (const Group &g : groups) out << g.cats;
    return out;
}

QList<QTreeWidgetItem *> Filters::categoryHeaders() const
{
    QList<QTreeWidgetItem *> out;
    out << search << categoryOrder() << sessionCats;
    return out;
}

bool Filters::isGroupHeader(const QTreeWidgetItem *item) const
{
    return item != nullptr && item->data(0, GroupRole).isValid();
}

bool Filters::isCategoryHeader(const QTreeWidgetItem *item) const
{
/*
    Structural rather than a list lookup: a category is whatever sits at the top of the
    tree, or directly under a group. That keeps it right for session categories and for
    a detached item, and it is O(1) in the tree walks that call it per item.
*/
    if (item == nullptr || isGroupHeader(item)) return false;
    const QTreeWidgetItem *p = item->parent();
    if (p == nullptr) return item->treeWidget() == this;
    return isGroupHeader(p);
}

QTreeWidgetItem *Filters::categoryOf(const QTreeWidgetItem *item) const
{
    QTreeWidgetItem *c = const_cast<QTreeWidgetItem *>(item);
    while (c != nullptr && !isCategoryHeader(c)) c = c->parent();
    return c;
}

bool Filters::isFilterItem(const QTreeWidgetItem *item) const
{
    if (item == nullptr || isGroupHeader(item) || isCategoryHeader(item)) return false;
    if (isDriveItem(item)) return false;            // see toggleDriveFilter
    return categoryOf(item) != nullptr;
}

void Filters::setGrouped(bool on)
{
/*
    Put the categories under their groups, or back at the top level, in the same order.

    THE ITEMS ARE MOVED, NOT REBUILT, so every check, count, value and data role goes
    with them and nothing is refiltered: the compiled predicate never depended on where
    a category sits. What does NOT survive a take and re-insert is the VIEW's state --
    expansion and hidden rows (including the keywords "Show unfiled only" hides) -- so
    that is recorded first and put back after.

    Search stays at the top level and is never moved, so an open editor on it survives.
*/
    if (G::isLogger) G::log("Filters::setGrouped", on ? "true" : "false");
    if (on == grouped) return;
    const bool wasGrouped = grouped;

    QSet<QTreeWidgetItem *> expanded;
    QSet<QTreeWidgetItem *> hidden;
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
        if ((*it)->isExpanded()) expanded.insert(*it);
        if ((*it)->isHidden()) hidden.insert(*it);
    }

    {
        QMutexLocker locker(&mutex);
        for (int i = topLevelItemCount() - 1; i >= 0; --i)
            if (topLevelItem(i) != search) takeTopLevelItem(i);
        for (const Group &g : std::as_const(groups)) g.item->takeChildren();

        grouped = on;
        for (const Group &g : std::as_const(groups)) {
            if (grouped) {
                addTopLevelItem(g.item);
                g.item->addChildren(g.cats);
            }
            else addTopLevelItems(g.cats);
        }
        for (QTreeWidgetItem *cat : std::as_const(sessionCats)) addTopLevelItem(cat);
    }

    for (QTreeWidgetItem *item : std::as_const(hidden))
        if (item->treeWidget() == this) item->setHidden(true);
    for (QTreeWidgetItem *item : std::as_const(expanded))
        if (item->treeWidget() == this) item->setExpanded(true);
    /*  Grouping folds away what the user had closed: a group opens only if one of its
        shown categories was expanded, so the open categories stay in view and every
        other category collapses into its heading. */
    if (grouped && !wasGrouped)
        for (const Group &g : std::as_const(groups)) {
            bool anyOpen = false;
            for (QTreeWidgetItem *cat : g.cats)
                if (expanded.contains(cat) && !hidden.contains(cat)) {
                    anyOpen = true;
                    break;
                }
            g.item->setExpanded(anyOpen);
        }

    updateGroupVisibility();
    syncHeaderIcons();
    setEachCatTextColor();
}

void Filters::updateGroupVisibility()
{
    if (!grouped) return;
    for (const Group &g : std::as_const(groups)) {
        bool anyShown = false;
        for (QTreeWidgetItem *cat : g.cats)
            if (!cat->isHidden()) { anyShown = true; break; }
        if (g.item->isHidden() == anyShown) g.item->setHidden(!anyShown);
    }
}

void Filters::syncHeaderIcons()
{
    auto sync = [](QTreeWidgetItem *item) {
        item->setIcon(0, QIcon(item->isExpanded() ? ":/images/branch-open-winnow.png"
                                                  : ":/images/branch-closed-winnow.png"));
    };
    for (QTreeWidgetItem *cat : categoryHeaders()) sync(cat);
    if (grouped) for (const Group &g : std::as_const(groups)) sync(g.item);
}

void Filters::notifyFilteringState()
{
    bool any = false;
    for (QTreeWidgetItem *cat : categoryHeaders())
        if (!cat->isHidden() && isCatFiltering(cat)) { any = true; break; }
    if (int(any) != lastFilteringState) {
        lastFilteringState = int(any);
        emit filteringChanged(any);
    }
    /*  CLEAR FILTERS FOLLOWS THE PANEL, not the status bar. It was set only in
        MW::updateStatusBar, and a restore or clearAll at startup (Library state, folder
        change) could land after the last status update: Winnow opened filtered with
        Clear filters disabled, or unfiltered with it enabled. Every path that changes
        the checks ends here. isAnyFilter, not the lit headers above: a check in a
        hidden or single-item category is still something to clear. */
    const bool anyCheck = anyFilterUnlocked(nullptr);
    if (int(anyCheck) != lastAnyFilterState) {
        lastAnyFilterState = int(anyCheck);
        emit anyFilterChanged(anyCheck);
    }
}

void Filters::collapseCategories()
{
    if (G::isLogger) G::log("Filters::collapseCategories");
    QList<QTreeWidgetItem *> openGroups;
    if (grouped)
        for (const Group &g : std::as_const(groups))
            if (g.item->isExpanded()) openGroups << g.item;
    collapseAll();
    for (QTreeWidgetItem *g : std::as_const(openGroups)) g->setExpanded(true);
    syncHeaderIcons();
}

QTreeWidgetItem *Filters::addSessionCategory(int column, const QString &name)
{
/*
    Append a session category -- see the declaration. Set up as createFilter sets up a
    built-in one, so save()/restore(), compileFilters and the per-item styling treat it
    no differently; SessionRole is the one extra fact, and all it changes is that the
    predicate compares the column as text (FilterCategory::compareAsText).

    The caller fills it: BuildFilters counts it from the snapshot like any category.
*/
    if (G::isLogger) G::log("Filters::addSessionCategory", name);
    QTreeWidgetItem *cat = new QTreeWidgetItem(this);   // appended: bottom of the tree
    cat->setText(0, name);
    cat->setData(0, CategoryNameRole, name);
    cat->setData(0, G::ColumnRole, column);
    cat->setData(0, SessionRole, true);
    cat->setIcon(0, QIcon(":/images/branch-closed-winnow.png"));
    cat->setToolTip(0, "Added with Add filter category... -- lasts until Winnow quits.\n"
                       "Right-click to remove it.");
    setCategoryBackground(cat);
    sessionCats << cat;
    return cat;
}

void Filters::removeSessionCategory(QTreeWidgetItem *category)
{
/*
    Take a session category out of the panel. See the declaration for why the item is
    retired rather than deleted.
*/
    if (!isSessionCategory(category)) return;
    if (G::isLogger) G::log("Filters::removeSessionCategory", category->text(0));

    /*  Any item not Unchecked, excludes included -- isCatFiltering discounts a
        category of one item, but a checked lone item still filters. */
    bool wasFiltering = false;
    for (QTreeWidgetItem *item : itemsInCategory(category))
        if (item->checkState(0) != Qt::Unchecked) { wasFiltering = true; break; }
    if (rangeAnchorCategory == category) {
        rangeAnchorCategory = nullptr;
        rangeAnchorItem.clear();
    }
    if (activeCategory == category) activeCategory = nullptr;

    sessionCats.removeAll(category);
    // top-level in both arrangements (setGrouped appends them), but ask rather than assume
    if (QTreeWidgetItem *p = category->parent()) p->removeChild(category);
    else takeTopLevelItem(indexOfTopLevelItem(category));
    category->takeChildren();
    retiredSessionCats << category;

    if (wasFiltering) emit filterChange("Filters::removeSessionCategory");
    else setEachCatTextColor();
}

QList<int> Filters::categoryColumns() const
{
    QList<int> cols = filterCategoryToDmColumn.values();
    for (const QTreeWidgetItem *c : sessionCats)
        cols << c->data(0, G::ColumnRole).toInt();
    return cols;
}

QStringList Filters::categoryNames() const
{
    QStringList names = filterCategoryToDmColumn.keys();
    for (const QTreeWidgetItem *c : sessionCats)
        names << c->data(0, CategoryNameRole).toString();
    return names;
}

void Filters::setCategoryBackground(QTreeWidgetItem *cat)
{
    if (G::isLogger) G::log("Filters::setCategoryBackground(QTreeWidgetItem *cat)");
    if (debugFilters)
        qDebug() << "Filters::setCategoryBackground"
                 << "cat =" << cat->text(0)
                    ;

    cat->setBackground(0, categoryBackground);
    cat->setBackground(2, categoryBackground);
    cat->setBackground(3, categoryBackground);
}

void Filters::setSearchTextColor()
{
/*
    The "Enter search query" prompt is drawn in G::disabledColor, like any other inactive
    filter row; a query the user typed is drawn in G::textColor. Called from dataChanged
    whenever the searchTrue text changes, and from MW::setBackgroundShade/setTextShade
    because both colors follow the shade preferences.
*/
    if (!searchTrue) return;
    const QColor want = searchTrue->text(0) == enterSearchString ? G::disabledColor
                                                                 : G::textColor;
    // guarded: setForeground re-enters dataChanged (ForegroundRole only)
    if (searchTrue->foreground(0).color() != want) searchTrue->setForeground(0, want);
}

void Filters::setCategoryBackground()
{
/*
    Sets the background gradient for the category items. This function is also called when the
    user changes the background shade in preferences.
*/
    if (G::isLogger) G::log("Filters::setCategoryBackground");
    if (debugFilters)
        qDebug() << "Filters::setCategoryBackground()"
                    ;
    categoryBackground.setColorAt(0, G::headerGradientTop);
    categoryBackground.setColorAt(1, G::headerGradientBottom);

    setCategoryBackground(search);
    setCategoryBackground(picks);
    setCategoryBackground(ratings);
    setCategoryBackground(labels);
    setCategoryBackground(types);
    setCategoryBackground(folders);
    setCategoryBackground(collections);
    setCategoryBackground(queries);
    setCategoryBackground(recents);
    setCategoryBackground(years);
    setCategoryBackground(months);
    setCategoryBackground(days);
    setCategoryBackground(models);
    setCategoryBackground(lenses);
    setCategoryBackground(focalLengths);
    setCategoryBackground(isos);
    setCategoryBackground(titles);
    setCategoryBackground(keywords);
    setCategoryBackground(creators);
    setCategoryBackground(gps);
    setCategoryBackground(mapPins);
    setCategoryBackground(places);
    setCategoryBackground(availability);
    // setCategoryBackground(missingThumbs);
    setCategoryBackground(compare);
    setCategoryBackground(duplicateTwins);
    setCategoryBackground(bursts);
    for (QTreeWidgetItem *cat : std::as_const(sessionCats)) setCategoryBackground(cat);
    for (const Group &g : std::as_const(groups)) setCategoryBackground(g.item);
}

void Filters::removeChildrenDynamicFilters()
{
/*
    The dynamic filters (see createDynamicFilters) are rebuilt when a new
    folder is selected.  This function removes any pre-existing children to
    prevent duplication and orphans.
*/
    if (G::isLogger || G::isFlowLogger) G::log("Filters::removeChildrenDynamicFilters");
    if (debugFilters)
        qDebug() << "Filters::removeChildrenDynamicFilters"
                    ;
    picks->takeChildren();
    ratings->takeChildren();
    labels->takeChildren();
    types->takeChildren();
    folders->takeChildren();
    years->takeChildren();
    months->takeChildren();
    days->takeChildren();
    models->takeChildren();
    lenses->takeChildren();
    focalLengths->takeChildren();
    isos->takeChildren();
    titles->takeChildren();
    keywords->takeChildren();
    creators->takeChildren();
    gps->takeChildren();
    availability->takeChildren();
    // missingThumbs->takeChildren();
    compare->takeChildren();
    bursts->takeChildren();
    /*  Session categories KEEP THEIR HEADERS across a folder change -- they last the
        session -- and are refilled by the build like the rest. */
    for (QTreeWidgetItem *cat : std::as_const(sessionCats)) cat->takeChildren();
}

void Filters::setPicksState(bool isChecked)
{
/*
    Quick Menu Filter toggles 'Picked' and 'Unpicked'.
    isChecked is the menu item status.
*/
    if (G::isLogger) G::log("Filters::checkPicks");
    if (debugFilters)
        qDebug() << "Filters::setPicksState" << isChecked
                    ;

    if (isChecked) {
        checkItem(picks, "Picked", Qt::Checked);
        checkItem(picks, "Unpicked", Qt::Unchecked);
        checkItem(picks, "Rejected", Qt::Unchecked);
    }
    else {
        checkItem(picks, "Picked", Qt::Unchecked);
        checkItem(picks, "Unpicked", Qt::Unchecked);
        checkItem(picks, "Rejected", Qt::Unchecked);
    }
    emit filterChange("Filters::checkPicks");
}

void Filters::setRatingState(QString rating, bool isChecked)
{
/*
    Quick Menu Filter rating by setting the rating true.
*/
    if (G::isLogger) G::log("Filters::checkRating");
    if (debugFilters)
        qDebug() << "Filters::checkRating"
                 << "rating =" << rating
                 << "isChecked =" << isChecked
                    ;
    Qt::CheckState state;
    isChecked ? state = Qt::Checked : state = Qt::Unchecked;
    for (int i = 0; i < ratings->childCount(); i++) {
        if (ratings->child(i)->text(0) == rating) {
            ratings->child(i)->setCheckState(0, state);
            styleFilterItem(ratings->child(i));
        }
    }
}

void Filters::setLabelState(QString label, bool isChecked)
{
/*
    Quick Menu Filter label by setting the rating true.
*/
    if (G::isLogger) G::log("Filters::checkRating");
    if (debugFilters)
        qDebug() << "Filters::checkLabel"
                 << "rating =" << label
                 << "isChecked =" << isChecked
                    ;
    Qt::CheckState state;
    isChecked ? state = Qt::Checked : state = Qt::Unchecked;
    for (int i = 0; i < labels->childCount(); i++) {
        if (labels->child(i)->text(0) == label) {
            labels->child(i)->setCheckState(0, state);
            styleFilterItem(labels->child(i));
        }
    }
}

bool Filters::isRatingChecked(QString rating)
{
    if (G::isLogger) G::log("Filters::checkRating");
    if (debugFilters)
        qDebug() << "Filters::isRatingChecked"
                 << "rating =" << rating
                    ;
    for (int i = 0; i < ratings->childCount(); i++) {
        if (ratings->child(i)->text(0) == rating) {
            if (ratings->child(i)->checkState(0) == Qt::Checked) return true;
            else return false;
        }
    }

    return false;
}

bool Filters::isLabelChecked(QString label)
{
    if (G::isLogger) G::log("Filters::checkRating");
    if (debugFilters)
        qDebug() << "Filters::isLabelChecked"
                 << "label =" << label
                    ;
    for (int i = 0; i < labels->childCount(); i++) {
        if (labels->child(i)->text(0) == label) {
            if (labels->child(i)->checkState(0) == Qt::Checked) return true;
            else return false;
        }
    }
    // not found
    return false;
}

bool Filters::isTitleChecked(QString title)
{
    if (G::isLogger) G::log("Filters::isTitleChecked");
    if (debugFilters)
        qDebug() << "Filters::isTitleChecked"
                 << "title =" << title
            ;
    for (int i = 0; i < titles->childCount(); i++) {
        if (titles->child(i)->text(0) == title) {
            if (titles->child(i)->checkState(0) == Qt::Checked) return true;
            else return false;
        }
    }
    // not found
    return false;
}

bool Filters::isCreatorChecked(QString creator)
{
    if (G::isLogger) G::log("Filters::isCreatorChecked");
    if (debugFilters)
        qDebug() << "Filters::isCreatorChecked"
                 << "creator =" << creator
            ;
    for (int i = 0; i < creators->childCount(); i++) {
        if (creators->child(i)->text(0) == creator) {
            if (creators->child(i)->checkState(0) == Qt::Checked) return true;
            else return false;
        }
    }
    // not found
    return false;
}

bool Filters::isAnyCatItemChecked(QTreeWidgetItem *category)
{
    if (G::isLogger) G::log("Filters::isAnyLabelChecked");
    for (int i = 0; i < category->childCount(); ++i) {
        if (debugFilters)
        qDebug() << "Filters::isAnyCatItemChecked"
                 << "label =" << category->child(i)->text(0)
                 << "checkState =" << category->child(i)->checkState(0)
            ;
        if (category->child(i)->checkState(0) == Qt::Checked) return true;
    }
    // nothing checked
    return false;
}

bool Filters::isAnyFilter()
{
    return isAnyFilterBut(nullptr);
}

bool Filters::isAnyFilterBut(const QTreeWidgetItem *category)
{
/*
    This is used to determine the filter status in MW::updateFilterStatus. With a
    category, its own checks are not counted (MW::applyMapPinFilter asks whether
    anything but the Map pin is filtering).
*/
    if (G::isLogger) G::log("Filters::isAnyFilter");
    if (debugFilters)
        qDebug() << "Filters::isAnyFilter"
            ;
    QMutexLocker locker(&mutex);
    return anyFilterUnlocked(category);
}

bool Filters::anyFilterUnlocked(const QTreeWidgetItem *category)
{
    QTreeWidgetItemIterator it(this);
    if (searchTrue->checkState(0) == Qt::Checked && searchTrue->text(0) != enterSearchString)
        return true;
    while (*it) {
        if (isFilterItem(*it) && (*it) != searchTrue
            && (category == nullptr || categoryOf(*it) != category)) {
            /* Either state filters. An exclusion narrows the set just as an inclusion
               does, so a panel holding only exclusions must still report "filtered" --
               or the status bar says nothing is filtered while rows are missing. */
            if ((*it)->checkState(0) != Qt::Unchecked) return true;
        }
        ++it;
    }
    return false;
}

QDate Filters::recentStart(const QDate &last, const QString &label)
{
    if (!last.isValid()) return QDate();
    if (label == recentDay)   return last;
    if (label == recentWeek)  return last.addDays(-6);
    if (label == recentMonth) return last.addMonths(-1).addDays(1);
    return QDate();
}

void Filters::setRecentItems(const QDate &last, const QMap<QString, int> &counts)
{
/*
    See the declaration. The query is the published "captured" field, so a check saved
    as a query (activeFiltersAsQuery) says the same dates in the Query Builder.
*/
    if (G::isLogger) G::log("Filters::setRecentItems", last.toString(Qt::ISODate));
    bool checkedChanged = false;
    {
        QMutexLocker locker(&mutex);
        recentLast = last;
        for (int i = 0; i < recents->childCount(); ++i) {
            QTreeWidgetItem *item = recents->child(i);
            const QString label = item->text(0);
            const QDate from = recentStart(last, label);
            QString query;
            if (from.isValid()) {
                const QString a = from.toString("yyyy-MM-dd");
                const QString b = last.toString("yyyy-MM-dd");
                query = from == last ? "captured:" + b : "captured:" + a + ".." + b;
                const QString range = from == last
                    ? QLocale().toString(last, QLocale::LongFormat)
                    : tr("%1 to %2").arg(QLocale().toString(from, QLocale::ShortFormat),
                                         QLocale().toString(last, QLocale::ShortFormat));
                item->setToolTip(0, tr("%1, the newest capture date in the set.\n"
                                       "Click to show only these images. Opt+click to "
                                       "exclude them.").arg(range));
            }
            else {
                item->setToolTip(0, QString());
                // nothing to admit: a check would match nothing at all
                if (item->checkState(0) != Qt::Unchecked) {
                    item->setCheckState(0, Qt::Unchecked);
                    applyItemStyle(item);
                    checkedChanged = true;
                }
            }
            if (item->checkState(0) != Qt::Unchecked
                && item->data(0, QueryTextRole).toString() != query)
                checkedChanged = true;
            item->setData(0, QueryTextRole, query);
            item->setData(3, Qt::EditRole, counts.value(label, 0));
        }
    }
    const bool hide = !last.isValid();
    if (recents->isHidden() != hide) {
        recents->setHidden(hide);
        updateGroupVisibility();
    }
    // a programmatic change, not a click still to be interpreted (see dataChanged)
    itemCheckStateHasChanged = false;
    if (checkedChanged) emit filterChange("Filters::setRecentItems");
}

bool Filters::setRecentChecked(const QString &label, bool checked)
{
    if (G::isLogger) G::log("Filters::setRecentChecked", label);
    if (checked && !recentLast.isValid()) return false;
    for (int i = 0; i < recents->childCount(); ++i) {
        QTreeWidgetItem *item = recents->child(i);
        if (item->text(0) != label) continue;
        item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
        applyItemStyle(item);
        itemCheckStateHasChanged = false;
        setEachCatTextColor();
        return true;
    }
    return false;
}

bool Filters::isRecentChecked(const QString &label) const
{
    for (int i = 0; i < recents->childCount(); ++i)
        if (recents->child(i)->text(0) == label)
            return recents->child(i)->checkState(0) == Qt::Checked;
    return false;
}

void Filters::setSearchNewFolder()
{
    if (G::isLogger) G::log("Filters::setSearchNewFolder");
    if (debugFilters)
        qDebug() << "Filters::setSearchNewFolder"
                    ;
    searchTrue->setText(0, enterSearchString);
    searchTrue->setCheckState(0, Qt::Checked);
}

void Filters::setCategoryFilterStatus(QTreeWidgetItem *item)
{
    // used?
    if (G::isLogger) G::log("Filters::setCategoryFilterStatus");
    if (debugFilters)
        qDebug() << "Filters::setCategoryFilterStatus"
                    ;

    if (!isFilterItem(item)) return;

    // is this category filtering after itemCheckStateHasChanged
    if (isCatFiltering(item->parent())) {
        item->parent()->setForeground(0, QBrush(hdrIsFilteringColor));
    }
    else {
        item->parent()->setForeground(0, QBrush(G::textColor));
    }
}

bool Filters::isPredefinedNonZeroCount(QString itemName)
{
    if (G::isLogger) G::log("Filters::isPredefinedZeroCount");

    bool isNonZero = false;
    QList<QTreeWidgetItem*> items {picks, ratings, labels};
    for (QTreeWidgetItem *item : items) {
        for (int i = 0; i < item->childCount(); i++) {
            if (item->child(i)->text(0) == itemName) {
                if (item->child(i)->text(2) != "0") {
                    isNonZero = true;
                    break;
                }
            }
        }
    }
    return isNonZero;
}

void Filters::disableColorZeroCountItems()
{
    // not being used
    if (G::isLogger) G::log("Filters::disableColorZeroCountItems");
    if (debugFilters)
        qDebug() << "Filters::disableColorZeroCountItems"
                    ;

    QMutexLocker locker(&mutex);

    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (isFilterItem(*it) && (*it)->parent() != search) {
           if ((*it)->text(2) == "0") (*it)->setForeground(0, QBrush(G::disabledColor));
            else (*it)->setForeground(0, QBrush(G::textColor));
        }
        ++it;
    }
}

void Filters::disableAllItems(bool disable)
{
    // used by enable() and disable(), on every Compare/Loupe/Grid/Table switch
    if (G::isLogger) G::log("Filters::disableAllItems");
    if (debugFilters)
    qDebug() << "Filters::disableAllItems" << disable;
    // QMutexLocker locker(&mutex);
    mutex.lock();

    /*  RE-ENABLING RESTYLES A FILTER ITEM FROM ITS STATE, never paints it textColor.
        enable() runs on every switch to Loupe, Grid or Table, and a flat textColor wiped
        the unfiled red, the exclusion color and a branch's filtering color -- none of
        which came back, because applyVocabMarking and setEachCatTextColor restyle only
        an item whose role CHANGED. The Search row keeps the plain color: applyItemStyle
        would also drop its placeholder italic. */
    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (disable) (*it)->setForeground(0, QBrush(G::disabledColor));
        else if (isFilterItem(*it) && (*it)->parent() != search) applyItemStyle(*it);
        else (*it)->setForeground(0, QBrush(G::textColor));
         ++it;
    }
    mutex.unlock();
    if (!disable) setEachCatTextColor();
}

void Filters::disableAllHeaders(bool disable)
{
    if (G::isLogger) G::log("Filters::disableAllHeaders");
    if (debugFilters)
        qDebug() << "Filters::disableAllHeaders"
                    ;
    QMutexLocker locker(&mutex);

    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (isGroupHeader(*it)) {
            (*it)->setForeground(0, QBrush(disable ? G::disabledColor : G::textColor));
        }
        else if (isCategoryHeader(*it)) {
            if (disable) (*it)->setForeground(0, QBrush(G::disabledColor));
            else {
                if (isCatFiltering(*it))
                    (*it)->setForeground(0, QBrush(G::disabledColor));
                else
                    (*it)->setForeground(0, QBrush(G::textColor));
            }
        }
        ++it;
    }
}

void Filters::disableColorAllHeaders(bool disable)
{
    // not used
    if (G::isLogger) G::log("Filters::disableColorAllHeaders");
    if (debugFilters)
        qDebug() << "Filters::disableColorAllHeaders"
            ;
    QMutexLocker locker(&mutex);

    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (isCategoryHeader(*it) && (*it) != search) {
            if (disable) (*it)->setForeground(0, QBrush(G::disabledColor));
            else (*it)->setForeground(0, QBrush(G::textColor));
        }
        ++it;
    }
}

void Filters::updateProgress(int progress)
{
    // if (G::isLogger) G::log("Filters::updateProgress");
    if (debugFilters)
    {
        qDebug() << "Filters::updateProgress" << progress;
    }
    bfProgressBar->setValue(progress);
}

void Filters::setProgressBarStyle()
{
//    bfProgressBar->setStyleSheet("QProgressBar::chunk{background-color:cadetblue;}");
}

void Filters::setEachCatTextColor()
{
/*
    Update all categories 'is filtering' status
*/
    if (G::isLogger) G::log("Filters::setEachCatTextColor");
    if (debugFilters)
        qDebug() << "Filters::setEachCatTextColor"
                    ;

    QMutexLocker locker(&mutex);
    QSet<QTreeWidgetItem *> filtering;      // categories lit, for their groups

    /*  ITEMS AT EVERY DEPTH, not the category's children. Keywords and Folders are
        trees: a library under one catalogued root is ONE top-level folder with hundreds
        beneath it, and counting children greyed the whole category as "nothing to
        choose between". The same count missed a checked item below the top level, so a
        filtering nested category never lit its header. */
    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (isCategoryHeader(*it) && (*it) != search) {
            const QList<QTreeWidgetItem *> items = itemsInCategory(*it);
            // the Images and Videos nodes are not choices of their own
            qsizetype choices = items.size();
            if (*it == types)
                choices = std::count_if(items.cbegin(), items.cend(),
                                        [this](QTreeWidgetItem *i) { return !isTypeGroup(i); });
            if (items.isEmpty())
                (*it)->setForeground(0, QBrush(hdrIsEmptyColor));
            /* category only has one item and item not "true". NOT for Collections or
               Queries: one is still a subset of what is loaded, so checking it filters. */
            else if (choices == 1 && items.first()->text(0) != "true"
                     && !isSetCategory(*it) && *it != mapPins && *it != duplicateTwins)
                (*it)->setForeground(0, QBrush(hdrIsEmptyColor));
            else {
                bool isChecked = false;
                for (QTreeWidgetItem *item : items) {
                    /* Includes and excludes alike: the header says whether the category
                       is doing anything, and an exclusion is doing something. */
                    if (item->checkState(0) != Qt::Unchecked) {
                        isChecked = true;
                        break;
                    }
                }
                QColor colorToUse;
                isChecked ? colorToUse = hdrIsFilteringColor : colorToUse = G::textColor;
                (*it)->setForeground(0, QBrush(colorToUse));
                if (isChecked) filtering.insert(*it);
             }
        }
        ++it;
    }

    /*  BRANCH ITEMS lit like headers: a collection folder, folder or keyword with a
        checked item anywhere beneath it. Restyled only when the mark changes, so the
        colors other passes set (zero counts) are not churned on every check. */
    std::function<bool(QTreeWidgetItem *)> anyBelow = [&](QTreeWidgetItem *parent) {
        bool any = false;
        for (int i = 0; i < parent->childCount(); ++i) {
            QTreeWidgetItem *child = parent->child(i);
            if (isCategoryHeader(child)) continue;
            const bool below = anyBelow(child);
            if (child->childCount()) {
                if (child->data(0, DescendantFilteringRole).toBool() != below) {
                    child->setData(0, DescendantFilteringRole, below ? QVariant(true)
                                                                     : QVariant());
                    applyItemStyle(child);
                }
            }
            if (below || child->checkState(0) != Qt::Unchecked) any = true;
        }
        return any;
    };
    /*  BENEATH AN EXCLUSION, drawn excluded: Shift+Opt+Cmd+click excludes a folder's
        subfolders to show only the folder, and the folders under those are excluded
        too -- the exclusion matches every descendant -- so they must not look
        available. Only the look: their check state is untouched, so the filter, the
        save and the query hold just the items the user excluded. Restyled only when
        the mark changes, as above. */
    std::function<void(QTreeWidgetItem *, bool)> markInherited =
        [&](QTreeWidgetItem *parent, bool under) {
        for (int i = 0; i < parent->childCount(); ++i) {
            QTreeWidgetItem *child = parent->child(i);
            if (isCategoryHeader(child)) continue;
            if (child->data(0, InheritedExclusionRole).toBool() != under) {
                child->setData(0, InheritedExclusionRole, under ? QVariant(true)
                                                                : QVariant());
                applyItemStyle(child);
            }
            markInherited(child, under || (!isDriveItem(child)
                                           && child->checkState(0) == Qt::PartiallyChecked));
        }
    };
    QTreeWidgetItemIterator cats(this);
    while (*cats) {
        if (isCategoryHeader(*cats) && (*cats) != search) {
            anyBelow(*cats);
            markInherited(*cats, false);
        }
        ++cats;
    }

    updateKeywordModeLabel();

    search->setForeground(0, G::textColor);
    if (searchTrue->text(0) != enterSearchString) {
        if (searchTrue->checkState(0) == Qt::Checked)
            search->setForeground(0, QBrush(hdrIsFilteringColor));
        if (searchFalse->checkState(0) == Qt::Checked)
            search->setForeground(0, QBrush(hdrIsFilteringColor));
    }

    /*  A group is lit while anything in it filters, so a collapsed group still says
        where the filter is. */
    for (const Group &g : std::as_const(groups)) {
        bool any = false;
        for (QTreeWidgetItem *cat : g.cats)
            if (filtering.contains(cat)) { any = true; break; }
        g.item->setForeground(0, QBrush(any ? hdrIsFilteringColor : G::textColor));
    }

    notifyFilteringState();
}

bool Filters::isCatFiltering(QTreeWidgetItem *item)
{
/*
    This is used to determine if the category (item) has any children with a checkbox
    set true.  It is used to change the category header so the user can tell which
    categories have filters engaged.

    If there is only one child item then it does not matter whether it is set, as
    there will be no filtering because the one item represents the entire population.
*/
    if (G::isLogger) G::log("Filters::isCatFiltering");
    /*
    if (debugFilters)
        qDebug() << "Filters::isCatFiltering"
                 << "Category =" << item->text(0)
                    ;  //*/
    if (item == search) {
        if (searchTrue->text(0) != enterSearchString) {
          if (searchTrue->checkState(0) == Qt::Checked) return true;
          if (searchFalse->checkState(0) == Qt::Checked) return true;
        }
        else return false;
    }
    // at every depth: see setEachCatTextColor
    const QList<QTreeWidgetItem *> items = itemsInCategory(item);
    if (items.size() > 1 || (isSetCategory(item) && !items.isEmpty())) {
        for (QTreeWidgetItem *child : items)
            if (child->checkState(0) != Qt::Unchecked) return true;
    }
    return false;
}

void Filters::disableEmptyCat()
{
/*

*/
    // used?
    if (G::isLogger) G::log("Filters::isCatEmpty");
    if (debugFilters)
        qDebug() << "Filters::disableEmptyCat"
                    ;
    QTreeWidgetItemIterator it(this);
    while (*it) {
        // categories
        if (isCategoryHeader(*it) && (*it) != search) {
            // at every depth: see setEachCatTextColor
            if (itemsInCategory(*it).size() < 2)
                (*it)->setForeground(0, QBrush(hdrIsEmptyColor));
            else {
                (*it)->setForeground(0, G::textColor);
            }
        }
        ++it;
    }
}

void Filters::enable() {
    if (G::isLogger) G::log("Filters::enable");
    setEnabled(true);
    disableAllItems(false);
    setEachCatTextColor();
}

void Filters::disable() {
    if (G::isLogger) G::log("Filters::disable");
    setEnabled(false);
    disableAllItems(true);
}

void Filters::invertFilters()
{
    if (G::isLogger) G::log("Filters::invertFilters");
    if (debugFilters)
        qDebug() << "Filters::invertFilters"
                    ;
    QList<QString> catWithCheckedItems;
    QString cat = "";

    QMutexLocker locker(&mutex);

    QTreeWidgetItemIterator it(this);

    // enable all items
    // disableColorZeroCountItems();

    // populate catWithCheckedItems list with only categories that have one or more checked items
    while (*it) {
        if (isCategoryHeader(*it)) {
            cat = (*it)->text(0);
//            qDebug() << (*it)->text(0);
        }
        // traverse the children of the category
        if (isFilterItem(*it)) {
            bool isChecked = (*it)->checkState(0) == Qt::Checked;
            if (isChecked && cat != "") {
                catWithCheckedItems.append((*it)->parent()->text(0));
                // prevent adding same category twice
                cat = "";
            }
        }
        ++it;
    }

   // invert categories with checked items
    QTreeWidgetItemIterator it2(this);
    while (*it2) {
        // traverse the children of the category and invert checkstate
        if (isFilterItem(*it2)) {
            // only want categories with checked items
            QString s = (*it2)->parent()->text(0);
            if (catWithCheckedItems.contains(s)) {
                // ignore items that do not exist in datamodel (column 3 has unfiltered count)
                if ((*it2)->text(3) != "0") {
                    /* Invert the INCLUSIONS only. An exclusion is left exactly as it is:
                       "show me everything except this" has no meaningful inverse, and
                       turning it into an inclusion would silently reverse what the user
                       asked for -- the one filter state where guessing is worse than
                       doing nothing. */
                    Qt::CheckState st = (*it2)->checkState(0);
                    if (st == Qt::PartiallyChecked) { ++it2; continue; }
                    (*it2)->setCheckState(0, st == Qt::Checked ? Qt::Unchecked
                                                               : Qt::Checked);
                }
            }
        }
        ++it2;
    }

    // disable items with no filter count
    // disableColorZeroCountItems();

    // emit filterChange();  // this is done in MW::invertFilters - which calls this function
}

void Filters::loadingDataModel(bool isLoaded)
{
    if (G::isLogger) G::log("Filters::loadingDataModel", "isLoaded = " + QVariant(isLoaded).toString());
    if (debugFilters)
        qDebug() << "Filters::loadingDataModel  isLoaded =" << isLoaded
                    ;
    if (isLoaded) {
        bfProgressBar->setValue(0);
        bfProgressBar->setVisible(false);
        msgFrame->setVisible(false);
        filterLabel->setText("");
        filterLabel->setVisible(false);
        setEnabled(true);
        // disableColorZeroCountItems();
    }
    else {
        msgFrame->setVisible(true);
        filterLabel->setText("Filters disabled while loading all metadata...");
        filterLabel->setVisible(true);
        bfProgressBar->setVisible(true);
        // Allow search to remain visible in case search selected in menu or F2 pressed
        // before or while filters are being built.
        collapseAllFiltersExceptSearch();
        setEnabled(false);
    }
}

void Filters::loadingDataModelFailed()
{
    msgFrame->setVisible(false);
    filterLabel->setText("");
    filterLabel->setVisible(false);
    setEnabled(false);
}

void Filters::startBuildFilters(bool isReset)
{
    if (G::isLogger || G::isFlowLogger) G::log("Filters::startBuildFilters");
    if (debugFilters)
        qDebug() << "Filters::startBuildFilters"
                 << "G::allMetadataAttempted =" << G::allMetadataAttempted
                    ;
    if (isReset) removeChildrenDynamicFilters();
    filtersBuilt = false;
    buildingFilters = true;
    if (!G::allMetadataAttempted) {
        msgFrame->setVisible(true);
        filterLabel->setText(buildingFiltersMsg);
        filterLabel->setVisible(true);
        //setProgressBarStyle();
        bfProgressBar->setVisible(true);
    }
    //if (isReset) collapseAll();
    disableAllHeaders(true);
    setEnabled(false);
    finishedBuildFilters();
}

void Filters::finishedBuildFilters()
{
    if (G::isLogger) G::log("Filters::finishedBuildFilters");
    if (debugFilters)
    {
        qDebug() << "Filters::finishedBuildFilters";
        qDebug() << "\n";
    }

    filtersBuilt = true;
    buildingFilters = false;
    filterLabel->setVisible(false);
    bfProgressBar->setValue(0);
    bfProgressBar->setVisible(false);
    msgFrame->setVisible(false);
    // disableColorZeroCountItems();
    setEnabled(true);
    setKeywordCategoryToolTip();
    //if (isSolo) collapseAll();
    //else expandAll();
}

void Filters::clearAll()
{
/*
    Uncheck all the filter items but do not signal filter change.  This is called when a new
    folder is selected to reset the filter criteria.
*/
    if (G::isLogger || G::isFlowLogger) G::log("Filters::clearAll");
    if (debugFilters)
        qDebug() << "Filters::clearAll"
                    ;
    QMutexLocker locker(&mutex);

    /* Nothing is checked any more, so there is nothing to range from. */
    rangeAnchorCategory = nullptr;
    rangeAnchorItem.clear();

    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (isFilterItem(*it)) {
            (*it)->setCheckState(0, Qt::Unchecked);
            (*it)->setData(0, InheritedExclusionRole, QVariant());
            styleFilterItem(*it);       // drop an exclusion's strikethrough too
            (*it)->setData(2, Qt::EditRole, "");
            setAvailExcluded(*it, false);
            (*it)->setData(3, Qt::EditRole, "");
            (*it)->setData(4, Qt::EditRole, "");
            (*it)->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
            (*it)->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        }
        else {
            (*it)->setForeground(0, QBrush(G::disabledColor));
            //(*it)->setForeground(0, QBrush(G::textColor));
        }
        ++it;
    }
    setSearchNewFolder();
    locker.unlock();
    notifyFilteringState();
}

bool Filters::otherHdrExpanded(QModelIndex thisIdx)
{
/*
    Determines if there is another category expanded in the tree.  This is used to
    control solo mode in mousePressEvent.
*/
    if (G::isLogger || G::isFlowLogger) G::log("Filters::otherHdrExpanded");
    if (debugFilters || G::isLogger || G::isFlowLogger)
        qDebug() << "Filters::otherHdrExpanded"
                    ;
    // categories, wherever they sit; a group being open is not "another header"
    for (QTreeWidgetItem *cat : categoryHeaders()) {
        QModelIndex idx = indexFromItem(cat);
        if (idx == thisIdx) continue;
        if (isExpanded(idx)) return true;
    }
    return false;
}

void Filters::reset()
{
/*
    Reset filters before loading a new datamodel.
*/
    if (G::isLogger || G::isFlowLogger) G::log("Filters::reset");

    // reset flags
    filtersBuilt = false;
    buildingFilters = false;
    isReset = true;  // req'd?
    // clear all items based on data content ie file types, camera model
    removeChildrenDynamicFilters();

    // a map pin names rows of the model being replaced
    clearMapPinItem();
    clearDuplicateTwinsItem();      // the same: keys of the model being replaced
    // reset all items to unchecked
    clearAll();
    /*  And the Keywords any/all mode with them: a lasting "all" would quietly empty the
        next set the first time two keywords were checked. save()/restore() carry it
        across the rebuilds that are not a new set. */
    if (keywords) keywords->setData(0, MatchAllRole, false);
    updateKeywordModeLabel();

    // reset message frame
    // loadingDataModel(true);

    setEnabled(true);
    filterLabel->setVisible(false);
    activeCategory = nullptr;

}

bool Filters::isFilterableItem(QTreeWidgetItem *item) const
{
    if (!isFilterItem(item) || item->isDisabled()) return false;
    /* The Search category's two rows are a text box and its negation, not values to be
       included or excluded -- "not matching the search text" is what searchFalse already
       is, so an exclusion there would be a second way to say the same thing. */
    if (item == searchTrue || item == searchFalse) return false;
    return true;
}

void Filters::styleFilterItem(QTreeWidgetItem *item)
{
/*
    One item's appearance, from its state.

    TWO SIGNALS THAT MUST COMPOSE rather than compete: exclusion is a FONT (struck
    through) and ambiguity is a COLOR, so an excluded ambiguous keyword still reads as
    both. Had both been colors, one would have had to win and the user would lose the
    other fact exactly when they need it -- while resolving the ambiguity.
*/
    if (!isFilterItem(item)) return;
    applyItemStyle(item);
}

void Filters::applyItemStyle(QTreeWidgetItem *item)
{
/*
    styleFilterItem's work without its "not a category header" test, for a caller that
    styles an item BEFORE attaching it: addFolderItems builds its nodes detached so that
    setting them up emits nothing, and a detached top-level node has no parent yet.
*/
    const bool excluded = item->checkState(0) == Qt::PartiallyChecked
                          || item->data(0, InheritedExclusionRole).toBool();
    const bool duplicate = item->data(0, DuplicateRole).toBool();
    const bool unfiled = item->data(0, UnfiledRole).toBool();
    //  italic like the other non-keyword rows a reader must not mistake for a keyword
    const bool noKeywords = item->data(0, NoKeywordsRole).toBool();

    /*  BOTH FONT MARKS ARE REBUILT FROM font(), never from the item's current font, so
        the style cannot accumulate across calls. That is also why the duplicate italic is
        carried in a data role: it is somebody else's mark (addKeywordItems), and reading
        it back off the font is exactly how it used to be lost on the next click. */
    QFont f = font();
    f.setStrikeOut(excluded);
    f.setItalic(duplicate || noKeywords);
    item->setFont(0, f);

    /*  UNFILED WINS THE COLOR when both apply, because exclusion still has the strikeout
        to say it with and "this keyword is not in your list" has nothing else. */
    if (unfiled)        item->setForeground(0, QBrush(itemIsUnfiledColor));
    else if (excluded)  item->setForeground(0, QBrush(itemIsExcludedColor));
    else if (item->data(0, DescendantFilteringRole).toBool())
                        item->setForeground(0, QBrush(hdrIsFilteringColor));
    //  an unplugged drive: the offline badge's color, as LibTree draws it
    else if (item->data(0, OfflineRole).toBool())
                        item->setForeground(0, QBrush(G::offlineColor));
    else                item->setForeground(0, QBrush(G::textColor));
}

void Filters::setVocabPaths(const QSet<QString> &pathsFold)
{
/*
    The authored keyword vocabulary, as a set of folded paths.

    PUSHED IN AS A VALUE, not reached through a KeywordVocab *. The vocabulary is loaded
    lazily and its dock is off by default, so a pointer here would be null exactly when it
    was wanted; and it is rebuilt wholesale by an import or a "build from catalog", so a
    pointer could also be stale. A value cannot be either, and it makes the marking a pure
    function of what MW last said -- see MW::refreshFilterVocabMarking.

    AN EMPTY SET MEANS UNKNOWN AND TURNS THE MARKING OFF. A fresh install has no authored
    vocabulary at all, and a panel in which every keyword read as an error would be saying
    the opposite of the truth: nothing is misfiled, there is simply nothing to file
    against yet.
*/
    if (G::isLogger) G::log("Filters::setVocabPaths");
    if (pathsFold == vocabPathsFold) return;

    QMutexLocker locker(&mutex);
    vocabPathsFold = pathsFold;
    applyVocabMarking();
}

void Filters::applyVocabMarking()
{
/*
    Re-read UnfiledRole for every keyword item and restyle it.

    NO LOCK OF ITS OWN, deliberately: both callers already hold the mutex (setVocabPaths
    takes it, addKeywordItems holds it for its whole body) and QMutex is not recursive, so
    taking it here would deadlock the rebuild rather than protect anything.
*/
    /*  ONLY WHAT CHANGED. This used to rewrite the role, the font and the brush on every
        keyword item unconditionally -- 1,762 of them on a real vocabulary -- and it runs
        several times per keyword move, because it is connected to the vocabulary's
        rowsInserted, rowsRemoved, modelReset and pathChanged as well as to
        finishedBuildFilters. Every one of those writes is an itemChanged from a
        QTreeWidget, and on macOS a run of them is an accessibility rebuild apiece; the
        user reported a keyword move that took over a minute with the panel apparently
        idle. A move changes the filed-ness of ONE keyword, so this should be a handful of
        writes, not five thousand. */
    for (QTreeWidgetItem *item : itemsInCategory(keywords)) {
        const QString path = item->data(1, Qt::EditRole).toString();
        if (path.isEmpty()) continue;
        const bool unfiled = !vocabPathsFold.isEmpty()
                             && !vocabPathsFold.contains(keywordFold(path));
        if (item->data(0, UnfiledRole).toBool() == unfiled) continue;
        item->setData(0, UnfiledRole, unfiled);
        styleFilterItem(item);
    }
    updateKeywordCategoryHeader();
    applyUnfiledVisibility(keywords);
}

int Filters::unfiledKeywordCount() const
{
/*
    TOP-MOST ONLY. Counting every unfiled item made one stray "Recipe" branch with five
    keywords inside it read as six, and the unfiled items inside FILED branches -- out of
    sight under a collapsed Fauna -- made the header disagree with the red rows the user
    could see. What the number is for is "how many things are there to file", and a
    branch is filed (or tidied) as one: so an unfiled item counts only when its parent is
    filed or is the category. This is also exactly the set of red rows "Show unfiled only"
    leads to, rather than every row beneath them.
*/
    int n = 0;
    for (QTreeWidgetItem *item : itemsInCategory(keywords)) {
        if (!item->data(0, UnfiledRole).toBool()) continue;
        QTreeWidgetItem *parent = item->parent();
        if (parent == keywords || !parent || !parent->data(0, UnfiledRole).toBool()) ++n;
    }
    return n;
}

void Filters::updateKeywordCategoryHeader()
{
/*
    "Keywords", or "Keywords (63 unfiled)".

    THE COUNT IS ON THE HEADER BECAUSE THE STRAYS ARE NOT VISIBLE FROM IT. A dull red row
    says everything once you have found it, and in a vocabulary a thousand nodes deep that
    is the hard part; the number on the collapsed category is what says there is anything
    to look for, and it is what makes "Show unfiled only" in the context menu something a
    user has a reason to go looking for.

    SAFE ONLY BECAUSE THE SAVED FILTERS NO LONGER KEY ON text(0) -- see createFilter and
    CategoryNameRole. They did, and a header that changed with the count would have
    dropped every restored keyword filter.
*/
    QString name = keywords->data(0, CategoryNameRole).toString();
    if (name.isEmpty()) name = catKeyword;      // before createFilter has run
    const int n = unfiledKeywordCount();
    keywords->setText(0, n > 0 ? QString("%1 (%2 unfiled)").arg(name).arg(n) : name);
}

bool Filters::applyUnfiledVisibility(QTreeWidgetItem *item)
{
/*
    Hide the keyword items that are filed. Returns whether anything at or beneath item is
    still visible, which is what keeps an unfiled node's ANCESTORS on screen: a stray
    shown with no branch above it cannot be read, and reading the branch is the whole
    decision the user is making.
*/
    if (!item) return false;
    if (item == keywords) {
        bool any = false;
        for (int i = 0; i < item->childCount(); ++i)
            if (applyUnfiledVisibility(item->child(i))) any = true;
        /*  Also after a REBUILD (a keyword edit remakes the tree), so a keyword that
            became unfiled while the mode is on is opened to like the rest. */
        if (showUnfiledOnly) expandToUnfiled();
        return any;
    }

    bool visible = !showUnfiledOnly || item->data(0, UnfiledRole).toBool();
    for (int i = 0; i < item->childCount(); ++i)
        if (applyUnfiledVisibility(item->child(i))) visible = true;

    /*  Guarded for the same reason as the marking above: this walks every keyword item
        every time, and setHidden on an unchanged value is still a view update. */
    if (item->isHidden() == visible) item->setHidden(!visible);
    return visible;
}

void Filters::setShowUnfiledOnly(bool showUnfiled)
{
/*
    SESSION-ONLY, AND NOT SAVED. A filter that hides most of a category and came back
    after a restart would look like a panel that had lost its keywords, with the control
    that did it three levels into a context menu. It is re-applied after every keyword
    rebuild within the session, which is what it needs to survive an edit.

    IT DOES NOT CHANGE WHAT IS FILTERED. Hidden items keep their check state, so turning
    this on while a keyword is checked does not silently widen the user's search.
*/
    if (G::isLogger) G::log("Filters::setShowUnfiledOnly");
    if (showUnfiledOnly == showUnfiled) return;

    QMutexLocker locker(&mutex);

    /*  THE USER'S OWN EXPANSION IS KEPT ACROSS THE MODE. Turning it on opens every branch
        down to every stray (below); turning it off closes what was opened for that and
        nothing the user had open before. Keyed on the path, because a keyword edit while
        the mode is on rebuilds every item. */
    if (showUnfiled) {
        expandedBeforeUnfiled.clear();
        for (QTreeWidgetItem *item : itemsInCategory(keywords))
            if (item->isExpanded())
                expandedBeforeUnfiled.insert(keywordFold(item->data(1, Qt::EditRole)
                                                             .toString()));
    }

    showUnfiledOnly = showUnfiled;
    applyUnfiledVisibility(keywords);       // expands to the strays when turning on

    if (showUnfiledOnly) {
        for (QTreeWidgetItem *up = keywords; up; up = up->parent()) up->setExpanded(true);
    }
    else {
        for (QTreeWidgetItem *item : itemsInCategory(keywords)) {
            const bool was = expandedBeforeUnfiled.contains(
                keywordFold(item->data(1, Qt::EditRole).toString()));
            if (item->isExpanded() != was) item->setExpanded(was);
        }
        expandedBeforeUnfiled.clear();
    }
}

void Filters::expandToUnfiled()
{
/*
    EVERY BRANCH DOWN TO EVERY STRAY. It expanded only the Keywords category itself, so
    the unfiled keywords inside filed branches -- most of them, on a real library -- sat
    hidden in collapsed rows while the header counted them, and the one branch that showed
    open was whichever the user had happened to open before. An item is opened when
    anything beneath it is visible, which with the mode on means it leads to an unfiled
    keyword (or is one, with keywords inside). No lock: called with the mutex held.
*/
    for (QTreeWidgetItem *item : itemsInCategory(keywords)) {
        if (item->isHidden() || item->isExpanded()) continue;
        for (int i = 0; i < item->childCount(); ++i) {
            if (item->child(i)->isHidden()) continue;
            item->setExpanded(true);
            break;
        }
    }
}

int Filters::keywordItemCount(const QString &path, bool filtered) const
{
/*
    What the panel is SHOWING for one keyword: the filtered count (the "Avail" column) or
    the unfiltered one (the "All" column). -1 when there is no such item at all, which is
    a different answer from 0 and the distinction the drop's self-check needs -- "the
    keyword is not in the tree" and "the keyword is in the tree claiming no images" have
    different causes.
*/
    if (path.trimmed().isEmpty()) return -1;    // not "No keywords": that is no keyword
    const QString fold = keywordFold(path);
    for (QTreeWidgetItem *item : itemsInCategory(keywords)) {
        if (keywordFold(item->data(1, Qt::EditRole).toString()) != fold) continue;
        return item->data(filtered ? 2 : 3, Qt::EditRole).toInt();
    }
    return -1;
}

bool Filters::checkKeywordItem(const QString &path)
{
    if (G::isLogger) G::log("Filters::checkKeywordItem", path);
    if (path.trimmed().isEmpty()) return false; // a keyword, never "No keywords"
    const QString fold = keywordFold(path);
    for (QTreeWidgetItem *item : itemsInCategory(keywords)) {
        if (keywordFold(item->data(1, Qt::EditRole).toString()) != fold) continue;
        item->setCheckState(0, Qt::Checked);
        styleFilterItem(item);
        noteRangeAnchor(item);
        activeCategory = keywords;
        for (QTreeWidgetItem *p = item->parent(); p; p = p->parent()) p->setExpanded(true);
        scrollToItem(item);
        return true;
    }
    return false;
}

QStringList Filters::checkedKeywordPaths() const
{
/*
    The keyword paths currently INCLUDED. What a drop onto the keyword list files.

    EXCLUDED ITEMS ARE NOT SOURCES. "Show me everything but this" does not name a keyword
    the user wants moved, and treating it as one would file the very keyword they had just
    said to leave out.
*/
    QStringList paths;
    for (QTreeWidgetItem *item : itemsInCategory(keywords)) {
        if (item->checkState(0) != Qt::Checked) continue;
        const QString path = item->data(1, Qt::EditRole).toString();
        if (!path.isEmpty()) paths << path;
    }
    return paths;
}

void Filters::setItemFilterState(QTreeWidgetItem *item, Qt::CheckState state)
{
/*
    The one way an item's filter state changes, whatever gesture asked for it -- clicking
    the box, clicking the text, Opt+clicking, or the context menu.
*/
    if (!isFilterableItem(item)) return;
    if (G::isLogger) G::log("Filters::setItemFilterState", item->text(0));

    itemCheckStateHasChanged = false;
    item->setCheckState(0, state);
    styleFilterItem(item);
    resolveTypeGroup(item);
    if (state == Qt::Checked) noteRangeAnchor(item);
    activeCategory = item->parent();
    emit filterChange("Filters::setItemFilterState");
}

void Filters::excludeSubfolders(QTreeWidgetItem *folder)
{
/*
    "THIS FOLDER ONLY" IS NOT A NEW KIND OF FILTER. A Folders row matches its whole
    subtree (G::FolderPathsAllColumn), so its own images alone are the row included and
    each folder DIRECTLY in it excluded -- an exclusion covers everything beneath that
    child. The panel then shows the filter truthfully, LibTree mirrors it, and it saves
    and restores like any other check. No filterChange here: the caller's
    setItemFilterState on folder emits the one change.
*/
    if (!folder || categoryOf(folder) != folders || isDriveItem(folder)) return;
    if (G::isLogger) G::log("Filters::excludeSubfolders", folder->text(0));
    for (int i = 0; i < folder->childCount(); ++i) {
        QTreeWidgetItem *child = folder->child(i);
        if (!isFilterableItem(child)) continue;
        child->setCheckState(0, Qt::PartiallyChecked);
        styleFilterItem(child);
    }
}

bool Filters::isThisFolderOnly(QTreeWidgetItem *folder) const
{
/*
    The state a Shift+Cmd+Opt+click leaves, so the same click can TOGGLE it off. Read
    from the checks, not remembered: a restored filter, or one the user built by hand
    (include the folder, Opt+click each child), is the same filter and toggles the same.
    A folder with no subfolders only has to be included.
*/
    if (!folder || categoryOf(folder) != folders || isDriveItem(folder)) return false;
    if (folder->checkState(0) != Qt::Checked) return false;
    for (int i = 0; i < folder->childCount(); ++i) {
        QTreeWidgetItem *child = folder->child(i);
        if (isFilterableItem(child) && child->checkState(0) != Qt::PartiallyChecked)
            return false;
    }
    return true;
}

void Filters::clearThisFolderOnly(QTreeWidgetItem *folder)
{
/*
    The children are cleared silently; setItemFilterState on the folder emits the one
    filterChange. Every other filter is left alone -- the first click already cleared
    them, and anything added since is the user's.
*/
    if (!isThisFolderOnly(folder)) return;
    if (G::isLogger) G::log("Filters::clearThisFolderOnly", folder->text(0));
    for (int i = 0; i < folder->childCount(); ++i) {
        QTreeWidgetItem *child = folder->child(i);
        if (!isFilterableItem(child)) continue;
        child->setCheckState(0, Qt::Unchecked);
        styleFilterItem(child);
    }
    setItemFilterState(folder, Qt::Unchecked);
}

void Filters::resolveTypeGroup(QTreeWidgetItem *item)
{
/*
    AN Images / Videos NODE AND ITS TYPES MUST NOT DISAGREE. Items in a category are
    OR'd, and a checked node includes every type beneath it, so checking Videos and then
    MTS showed every video: MTS was silently swallowed by the node above it, though both
    boxes said it was filtering. The item just changed is the user's latest intent, and
    whatever it makes moot or contradicts is cleared so the checks say what is shown:

        type included          -> its node cleared (the type narrows it)
        type excluded          -> its node cleared if excluded too (redundant)
        node included          -> its included types cleared (redundant)
        node excluded          -> all its types cleared (moot or contradictory)

    A node included with a type beneath it excluded is kept: "every video but MTS".
*/
    if (item == nullptr || item->checkState(0) == Qt::Unchecked) return;
    if (categoryOf(item) != types) return;

    const Qt::CheckState st = item->checkState(0);
    if (isTypeGroup(item)) {
        for (int i = 0; i < item->childCount(); i++) {
            QTreeWidgetItem *child = item->child(i);
            const Qt::CheckState cst = child->checkState(0);
            if (cst == Qt::Unchecked) continue;
            if (st == Qt::PartiallyChecked || cst == Qt::Checked) {
                child->setCheckState(0, Qt::Unchecked);
                styleFilterItem(child);
            }
        }
        return;
    }

    QTreeWidgetItem *group = item->parent();
    if (!isTypeGroup(group) || group->checkState(0) == Qt::Unchecked) return;
    if (st == Qt::Checked || group->checkState(0) == Qt::PartiallyChecked) {
        group->setCheckState(0, Qt::Unchecked);
        styleFilterItem(group);
    }
}

void Filters::noteRangeAnchor(QTreeWidgetItem *item)
{
/*
    Remember the item just checked. It is where the next Shift+click ranges FROM.
*/
    if (!isFilterItem(item)) return;
    rangeAnchorCategory = item->parent();
    rangeAnchorItem = item->text(0);
}

bool Filters::applyRangeCheck(QTreeWidgetItem *item)
{
/*
    SHIFT+CLICK CHECKS A RANGE, the gesture every list in the OS uses for "and everything
    between". The range runs from the item last checked to the one clicked, and only
    within the SAME category: a range spanning Ratings into Color classes would cross an
    AND boundary and mean nothing the user asked for.

    The whole range is INCLUDED unless it is already all included, in which case the same
    gesture clears it -- so the gesture undoes itself and there is no separate way out. An
    EXCLUDED item counts as not included, so a range containing one is completed rather
    than emptied, and the exclusion is replaced by an inclusion like any other item in it.

    One filterChange is emitted for the whole range, not one per item: each emission
    re-runs the filter over the datamodel, and a fifty-item range would re-run it fifty
    times to arrive at the same place.
*/
    int first, last;
    if (!rangeRows(item, first, last)) return false;
    QTreeWidgetItem *cat = item->parent();
    const Qt::CheckState state = rangeAllIncluded(cat, first, last) ? Qt::Unchecked
                                                                     : Qt::Checked;

    for (int i = first; i <= last; i++) {
        QTreeWidgetItem *child = cat->child(i);
        if (!isFilterableItem(child)) continue;
        if (child->checkState(0) == state) continue;
        child->setCheckState(0, state);
        styleFilterItem(child);
    }

    noteRangeAnchor(item);
    activeCategory = cat;
    emit filterChange("Filters::applyRangeCheck");
    return true;
}

void Filters::setKeywordCategoryToolTip()
{
/*
    The Keywords category's tooltip. A separate function only because two places need it
    -- the end of a build and the end of a rebuild -- and it used to be carried along by
    the ambiguity refresh that lived here.

    THERE IS NO AMBIGUITY MARKING ANY MORE, and there is nothing left to mark: a keyword's
    identity is its full path (catalog schema 10), so "Vancouver" under Canada and
    "Vancouver" under USA are two separate items with two separate counts rather than one
    amber item meaning both. What used to need a color, a role, a shared QSet and a
    catalog lookup is now simply two rows.
*/
    if (G::isLogger) G::log("Filters::setKeywordCategoryToolTip");

    keywords->setToolTip(0,
        "Including a keyword also finds the keywords filed under it.\n"
        "The same name under two parents counts as two keywords.");

    /*  The per-item tooltips are set by addKeywordItems as each node is built, because a
        nested item's tooltip carries its full PATH -- which is how two keywords sharing a
        leaf are told apart in a tree that shows only leaves. */
}

bool Filters::rangeRows(QTreeWidgetItem *item, int &first, int &last) const
{
    if (!isFilterableItem(item)) return false;
    QTreeWidgetItem *cat = item->parent();
    if (cat == nullptr || cat != rangeAnchorCategory) return false;

    int anchorRow = -1;
    for (int i = 0; i < cat->childCount(); i++) {
        if (cat->child(i)->text(0) == rangeAnchorItem) {
            anchorRow = i;
            break;
        }
    }
    /* The anchor item is gone -- the category was rebuilt since it was checked. Nothing
       to range from, so the caller treats this as an ordinary click. */
    if (anchorRow == -1) return false;

    const int clickedRow = cat->indexOfChild(item);
    first = qMin(anchorRow, clickedRow);
    last = qMax(anchorRow, clickedRow);
    return true;
}

bool Filters::rangeAllIncluded(QTreeWidgetItem *cat, int first, int last) const
{
    for (int i = first; i <= last; i++) {
        QTreeWidgetItem *child = cat->child(i);
        if (isFilterableItem(child) && child->checkState(0) != Qt::Checked) return false;
    }
    return true;
}

void Filters::contextMenuEvent(QContextMenuEvent *event)
{
/*
    The discoverable route to the three filter states. Opt+click is the fast one and
    matches the modifier idiom used elsewhere, but a modifier nobody is told about is not
    a feature, so the same three choices are here by name.
*/
    QTreeWidgetItem *item = itemAt(event->pos());

    /*  The Search row is not a value to include or exclude, so it gets the query menu
        instead -- see showSearchQueryMenu. It is offered whether or not the filters have
        finished building: nothing on it reads the categories. */
    if (item != nullptr && item == searchTrue) {
        showSearchQueryMenu(event->globalPos());
        return;
    }

    /*  IN THE KEYWORDS CATEGORY, INCLUDING ON ITS HEADER. The unfiled toggle has to be
        reachable from the header row, because that is where the count that advertises it
        is -- and the header is not a filterable item, so it takes the early return
        below. */
    QTreeWidgetItem *root = categoryOf(item);    // nullptr on a group header
    const bool inKeywords = root == keywords;
    /*  A session category is removed from ITSELF -- header or item -- which is where the
        user is looking when they are done with it. */
    QTreeWidgetItem *sessionCat = isSessionCategory(root) ? root : nullptr;
    auto addRemoveSession = [&](QMenu &menu) -> QAction * {
        if (sessionCat == nullptr) return nullptr;
        QAction *a = menu.addAction("Remove \"" + sessionCat->text(0) + "\" category");
        a->setToolTip("Take this added category out of the panel, clearing any "
                      "filter it applies.");
        if (buildingFilters) {
            a->setEnabled(false);
            a->setText(a->text() + " - filters are building");
        }
        return a;
    };

    const bool ready = categoriesFrom == FromCatalog
                       || (!G::isModifyingDatamodel && !G::isLoadRunning && !buildingFilters);
    if (!isFilterableItem(item) || !ready) {
        /*  The dock's own actions, which the widget can no longer show for itself -- see
            addFilterActions. This is what a right-click anywhere else in the tree gives,
            and it must stay exactly that. */
        QMenu menu(this);
        QAction *unfiled = inKeywords ? addUnfiledAction(menu) : nullptr;
        QAction *mode = inKeywords ? addKeywordModeAction(menu) : nullptr;
        QAction *removeSession = addRemoveSession(menu);
        // a folder row while the Library loads: shown, greyed with the reason
        FolderActions folderActs = addFolderActions(menu, item);
        addFilterActions(menu);
        addBookmarkAction(menu, folderActs);
        QAction *chosen = menu.exec(event->globalPos());
        if (runFolderAction(folderActs, chosen)) return;
        if (unfiled != nullptr && chosen == unfiled)
            setShowUnfiledOnly(!showUnfiledOnly);
        else if (mode != nullptr && chosen == mode)
            setKeywordsMatchAll(!keywordsMatchAll());
        else if (removeSession != nullptr && chosen == removeSession)
            removeSessionCategory(sessionCat);
        return;
    }

    const Qt::CheckState now = item->checkState(0);
    QMenu menu(this);

    /*  MERGING AN UNFILED KEYWORD INTO THE LIST, offered where the user is already
        looking at the problem. An unfiled keyword is drawn in itemIsUnfiledColor here and
        nowhere else, so this is the one panel that can say "that one" -- and the
        alternative routes both need something the user does not have: dragging the
        photographs onto a node carries only the LEAF and flattens the branch, and
        KeywordVocab's own merge needs a vocabulary node on both sides, which is exactly
        what being unfiled means there isn't. */
    QAction *merge = nullptr;
    if (inKeywords && item->data(0, UnfiledRole).toBool()) {
        const QString path = item->data(1, Qt::EditRole).toString();
        merge = menu.addAction("Merge into keyword list...");
        /*  DISABLED WITH THE REASON IN THE ITEM when the keyword list holds nothing of
            that name -- there is no branch to merge INTO, and a menu entry that opens a
            dialog saying so would have wasted the click. The remaining route is named,
            because "you cannot do this here" is only half an answer. */
        if (!vocabHasLeaf(keywordFold(keywordLeafOf(path)))) {
            merge->setEnabled(false);
            merge->setText("Merge into keyword list - no branch of that name");
            merge->setToolTip("Your keyword list has no branch called \""
                              + keywordLeafOf(path) + "\". Add one in the Keywords dock, "
                              "or drag these images onto the branch it belongs under.");
        }
        else {
            merge->setToolTip("Move this keyword and everything under it into your "
                              "keyword list, keeping its own branches, and rewrite the "
                              "images that carry it.");
        }
        menu.addSeparator();
    }

    /*  A FOLDERS ROW GETS EVERY FOLDER CLICK BY NAME, each with its gesture in the
        shortcut column (text after a tab: a label, not a key binding), so the menu
        teaches the clicks the header's tooltip table lists (folderClicks). The range
        and "this folder only" are folder-only here: elsewhere the range is still a
        Shift+click, and Shift adds nothing to the solo. */
    const bool isFolder = root == folders && !isDriveItem(item);
    const QList<FolderClick> clicks = folderClicks();
    auto label = [&](const QString &text, int click) {
        return isFolder ? text + "\t" + clicks.at(click).keys : text;
    };
    QAction *inc = menu.addAction(label("Include", 0));
    QAction *exc = menu.addAction(label("Exclude", 1));
    QAction *range = nullptr;
    QAction *only = menu.addAction(label(isFolder ? "Only this folder and its subfolders"
                                                  : "Filter only this", 3));
    QAction *folderOnly = nullptr;
    int rangeFirst = -1, rangeLast = -1;
    if (isFolder) {
        range = new QAction(&menu);
        menu.insertAction(only, range);
        // the anchor IS this folder: a range of one is no range
        if (rangeRows(item, rangeFirst, rangeLast) && rangeFirst != rangeLast) {
            const bool clears = rangeAllIncluded(item->parent(), rangeFirst, rangeLast);
            range->setText(label(clears ? "Clear from last checked to here"
                                        : "Include from last checked to here", 2));
        }
        else {
            range->setText(label("Include from last checked to here", 2));
            range->setEnabled(false);
            range->setToolTip("A range runs from the folder last checked to this one, "
                              "among the folders at this level. Check one of them first.");
        }
        folderOnly = menu.addAction(label("Only this folder, not its subfolders", 4));
        folderOnly->setCheckable(true);
        folderOnly->setChecked(isThisFolderOnly(item));
        folderOnly->setToolTip(folderOnly->isChecked()
            ? "Showing only the images in this folder. Choose again to turn it off."
            : "Show only the images directly in this folder, not those in the folders "
              "inside it. Every other filter is cleared.");
        menu.setToolTipsVisible(true);
    }
    QAction *clr = menu.addAction("Clear");
    inc->setCheckable(true);
    exc->setCheckable(true);
    inc->setChecked(now == Qt::Checked);
    exc->setChecked(now == Qt::PartiallyChecked);
    clr->setEnabled(now != Qt::Unchecked);
    QAction *unfiled = inKeywords ? addUnfiledAction(menu) : nullptr;
    QAction *mode = inKeywords ? addKeywordModeAction(menu) : nullptr;
    if (sessionCat != nullptr) menu.addSeparator();
    QAction *removeSession = addRemoveSession(menu);
    FolderActions folderActs = addFolderActions(menu, item);
    addFilterActions(menu);
    addBookmarkAction(menu, folderActs);

    QAction *chosen = menu.exec(event->globalPos());
    if (runFolderAction(folderActs, chosen)) return;
    if (chosen == inc)      setItemFilterState(item, Qt::Checked);
    else if (chosen == exc) setItemFilterState(item, Qt::PartiallyChecked);
    else if (chosen == only) emit filterOnlyItemRequested(item);
    else if (range != nullptr && chosen == range) applyRangeCheck(item);
    else if (folderOnly != nullptr && chosen == folderOnly) {
        if (isThisFolderOnly(item)) clearThisFolderOnly(item);
        else emit filterOnlyItemRequested(item, true);
    }
    // Clear undoes "this folder only" whole, as a plain click does
    else if (chosen == clr) {
        if (categoryOf(item) == folders && isThisFolderOnly(item)) clearThisFolderOnly(item);
        else setItemFilterState(item, Qt::Unchecked);
    }
    else if (merge != nullptr && chosen == merge)
        emit mergeUnfiledKeyword(item->data(1, Qt::EditRole).toString());
    else if (unfiled != nullptr && chosen == unfiled)
        setShowUnfiledOnly(!showUnfiledOnly);
    else if (mode != nullptr && chosen == mode)
        setKeywordsMatchAll(!keywordsMatchAll());
    else if (removeSession != nullptr && chosen == removeSession)
        removeSessionCategory(sessionCat);
}

bool Filters::vocabHasLeaf(const QString &leafFold) const
{
/*
    Does the keyword list hold ANY branch whose leaf is this name?

    THE PANEL ALREADY HOLDS WHAT IT NEEDS. vocabPathsFold is the authored vocabulary as a
    set of folded PATHS -- pushed in by MW::refreshFilterVocabMarking for the unfiled
    marking -- and a leaf is the tail of a path, so the question is answerable here
    without reaching for a KeywordVocab the panel deliberately does not hold (see
    Filters::setVocabPaths for why it holds a value rather than a pointer).

    A LINEAR SCAN, and it stays one. It runs once when a context menu opens, over a few
    thousand entries; an index keyed on leaves would be a second copy of the vocabulary to
    keep in step with the first for no measurable gain.
*/
    if (leafFold.isEmpty()) return false;
    for (const QString &p : vocabPathsFold) {
        const int i = p.lastIndexOf('|');
        if ((i < 0 ? p : p.mid(i + 1)) == leafFold) return true;
    }
    return false;
}

QAction *Filters::addKeywordModeAction(QMenu &menu)
{
    QAction *a = menu.addAction("Match all checked keywords");
    a->setCheckable(true);
    a->setChecked(keywordsMatchAll());
    a->setToolTip("On: an image must carry EVERY checked keyword (Family and Beach).\n"
                  "Off: any one of them is enough (Family or Beach).");
    return a;
}

bool Filters::keywordsMatchAll() const
{
    return keywords && keywords->data(0, MatchAllRole).toBool();
}

int Filters::includedKeywordCount() const
{
    int n = 0;
    for (QTreeWidgetItem *item : itemsInCategory(keywords))
        if (item->checkState(0) == Qt::Checked) ++n;
    return n;
}

void Filters::setKeywordsMatchAll(bool all)
{
    if (!keywords) return;
    const bool changed = keywordsMatchAll() != all;
    keywords->setData(0, MatchAllRole, all);
    updateKeywordModeLabel();
    /*  The mode is compiled with the checks, so it only changes the result when there
        are two or more to combine; with fewer the refilter would be wasted work. */
    if (changed && includedKeywordCount() >= 2)
        emit filterChange("Filters::setKeywordsMatchAll");
}

void Filters::updateKeywordModeLabel()
{
/*
    "any" or "all" in the Avail column of the Keywords header -- where the header row
    has room, and above the column that counts what passes. Always SHOWN, so the choice
    can be found; DIMMED while it changes nothing (fewer than two keywords included), and
    lit in the filtering color when "all" is actually narrowing.
*/
    if (!keywords) return;
    const bool all = keywordsMatchAll();
    const bool matters = includedKeywordCount() >= 2;
    keywords->setText(2, all ? "all" : "any");
    keywords->setTextAlignment(2, Qt::AlignCenter);
    keywords->setForeground(2, QBrush(!matters ? hdrIsEmptyColor
                                      : all    ? hdrIsFilteringColor
                                               : G::textColor));
    keywords->setToolTip(2, all
        ? "Images with ALL the checked keywords. Click for any of them."
        : "Images with ANY of the checked keywords. Click to require all of them.");
}

QAction *Filters::addUnfiledAction(QMenu &menu)
{
/*
    "Show unfiled only", on the Keywords category and everything in it.

    DISABLED WITH THE REASON IN THE ITEM rather than hidden, when there is no authored
    vocabulary to compare against. A control that is simply absent teaches nothing; one
    that is greyed and says why sends the user to the Keywords dock, which is where the
    vocabulary is built.
*/
    menu.addSeparator();
    QAction *a = menu.addAction("Show unfiled only");
    a->setCheckable(true);
    a->setChecked(showUnfiledOnly);
    if (vocabPathsFold.isEmpty()) {
        a->setEnabled(false);
        a->setText("Show unfiled only - no keyword list yet");
        a->setToolTip("Build or import a keyword list in the Keywords dock first. "
                      "Until there is one, no keyword can be said to be unfiled.");
    }
    else {
        a->setToolTip("Show only the keywords that are not in your keyword list, "
                      "with the branches above them.");
    }
    return a;
}

bool Filters::syncToFolder(const QString &folder, QString &reason)
{
/*
    Show the image's folder in the Folders category: expand every row above it and
    scroll it to the centre. The tree is NoSelection, so the row is not selected -- it
    is put in view, and its checkbox is left alone (this is navigation, not filtering).

    THE DEEPEST ROW AT OR ABOVE THE FOLDER, not only an exact match. Rows are built
    from folders that hold images, so the image's own folder is normally there; a
    deeper match is preferred over its ancestors, and an ancestor is the fallback while
    the category is mid-rebuild.
*/
    if (G::isLogger) G::log("Filters::syncToFolder", folder);
    reason.clear();
    if (!folders || folder.isEmpty()) {
        reason = "no folder";
        return false;
    }
    if (buildingFilters) {
        reason = "the filters are still being built";
        return false;
    }
    const QString target = FolderTree::normalize(folder);
    QTreeWidgetItem *best = nullptr;
    int bestLen = -1;
    for (QTreeWidgetItem *item : itemsInCategory(folders)) {
        const QString p = item->data(1, Qt::EditRole).toString();
        if (p.isEmpty()) continue;
        const QString n = FolderTree::normalize(p);
        if (n.length() <= bestLen || !FolderTree::isAtOrUnder(target, n)) continue;
        best = item;
        bestLen = n.length();
        if (n == target) break;
    }
    if (!best) {
        reason = "the folder is not in the Folders filter";
        return false;
    }
    if (best->isHidden()) {
        reason = "the folder is hidden by the Filters search";
        return false;
    }
    for (QTreeWidgetItem *p = best->parent(); p; p = p->parent()) p->setExpanded(true);
    scrollToItem(best, QAbstractItemView::PositionAtCenter);

    /* Flash the row twice: on 300 ms, off 200 ms, on 300 ms (painted in paintEvent,
       like dropHover). */
    const QPersistentModelIndex row(indexFromItem(best, 0));
    const int seq = ++flashSeq;
    auto set = [this, seq, row](bool on) {
        if (seq != flashSeq) return;
        flashRow = on ? row : QPersistentModelIndex();
        viewport()->update();
    };
    set(true);
    QTimer::singleShot(300, this, [set] { set(false); });
    QTimer::singleShot(500, this, [set] { set(true); });
    QTimer::singleShot(800, this, [set] { set(false); });
    return true;
}

Filters::FolderActions Filters::addFolderActions(QMenu &menu, QTreeWidgetItem *item)
{
/*
    REVEAL IN BOTH SCOPES; RENAME / MOVE / TRASH ONLY IN LIBRARY SCOPE. There the Folders
    category is the user's real folder tree and
    the Source panel shows LibTree, not the FSTree whose context menu has these for
    Folders scope -- so without them a folder in the Library could not be renamed,
    moved or deleted from anywhere in Winnow. In Folders scope the category lists only
    the loaded folders, and the FSTree beside it is the place for folder operations.

    A folder row, not a drive row: drive rows have no path (isDriveItem), and a row that
    IS a drive's root -- a whole drive catalogued -- is offered greyed, because a volume
    is renamed or ejected by the system, not by moving a directory.
*/
    FolderActions fa;
    if (!folders || !item) return fa;

    /*  EJECT, ON A DRIVE'S OWN ROW: a DriveRole row, or a whole drive catalogued (its
        folder row is the drive's, see addFolderItems). Offered only for a drive that
        can be ejected -- never the boot drive -- and greyed with the reason while it
        is already unplugged. Either scope. */
    {
        QString root;
        if (isDriveItem(item) && item->parent() == folders)
            root = item->data(0, DriveRole).toString();
        else if (isFilterItem(item) && categoryOf(item) == folders) {
            const QString p = item->data(1, Qt::EditRole).toString();
            if (!p.isEmpty() && FolderTree::volumeRootOf(p) == p) root = p;
        }
        if (!CloudRoots::rootOf(root).path.isEmpty()) root.clear();     // nothing to eject
        const bool offline = item->data(0, OfflineRole).toBool();
        if (!root.isEmpty() && (offline || (isEjectable && isEjectable(root)))) {
            menu.addSeparator();
            fa.ejectRoot = root;
            QString label = driveLabel(root);
            fa.eject = menu.addAction("Eject " + Utilities::enquote(label));
            if (offline) {
                fa.eject->setEnabled(false);
                fa.eject->setText(fa.eject->text() + " - not connected");
                fa.eject->setToolTip("This drive is already unplugged.");
            }
            else {
                fa.eject->setToolTip("Eject the drive so it can be unplugged safely. "
                                     "Its images stay in the Library, browsable from "
                                     "their thumbnails.");
            }
            menu.setToolTipsVisible(true);
        }
    }

    if (isDriveItem(item) || !isFilterItem(item) || categoryOf(item) != folders) return fa;
    const QString path = item->data(1, Qt::EditRole).toString();
    if (path.isEmpty()) return fa;
    fa.path = path;
    const QFileInfo info(path);
    const QString name = info.fileName();

    /*  REVEAL, IN EITHER SCOPE. It changes nothing on disk, so neither a load in
        progress nor a whole-drive row stops it -- only a folder that is not there. */
    menu.addSeparator();
    #if defined(Q_OS_WIN)
    fa.reveal = menu.addAction("Show folder in Explorer");
    #elif defined(Q_OS_MAC)
    fa.reveal = menu.addAction("Reveal folder in Finder");
    #else
    fa.reveal = menu.addAction("Show folder in File Manager");
    #endif
    if (!info.isDir()) {
        fa.reveal->setEnabled(false);
        fa.reveal->setText(fa.reveal->text() + " - folder not available");
        fa.reveal->setToolTip(QDir::toNativeSeparators(path) + " is not on disk. If it "
                              "is on a drive that is not connected, connect the drive "
                              "first.");
    }
    else {
        fa.reveal->setToolTip("Open \"" + name + "\" in the system file browser.");
    }
    menu.setToolTipsVisible(true);
    if (G::scope != G::Scope::Catalog) return fa;

    QString reason, tip;
    /*  Its own busy test, not contextMenuEvent's `ready`: that one is always true for
        categories built from the catalog, which the Library's are, and a folder must
        not move while the model is being filled from it. */
    if (G::isModifyingDatamodel || G::isLoadRunning || buildingFilters) {
        reason = "Library is loading";
        tip = "Wait until the Library has finished loading and its filters are built.";
    }
    else if (!info.isDir()) {
        reason = "folder not available";
        tip = QDir::toNativeSeparators(path) + " is not on disk. If it is on a drive that "
              "is not connected, connect the drive first.";
    }
    else {
        const QStorageInfo si(path);
        if (si.isValid()
            && FolderTree::normalize(si.rootPath()) == FolderTree::normalize(path)) {
            reason = "this is a whole drive";
            tip = "A drive is renamed or ejected by the system, not from here.";
        }
    }

    /*  NEW FOLDER INSIDE: a whole drive is fine here (only its own rename/move/trash
        is the system's), so only loading or a missing folder greys it. */
    fa.newFolder = menu.addAction("New folder inside...");
    if (G::isModifyingDatamodel || G::isLoadRunning || buildingFilters) {
        fa.newFolder->setEnabled(false);
        fa.newFolder->setText(fa.newFolder->text() + " - Library is loading");
        fa.newFolder->setToolTip("Wait until the Library has finished loading and its "
                                 "filters are built.");
    }
    else if (!info.isDir()) {
        fa.newFolder->setEnabled(false);
        fa.newFolder->setText(fa.newFolder->text() + " - folder not available");
        fa.newFolder->setToolTip(QDir::toNativeSeparators(path) + " is not on disk. If "
                                 "it is on a drive that is not connected, connect the "
                                 "drive first.");
    }
    else {
        fa.newFolder->setToolTip("Make a new, empty folder inside \"" + name + "\". It "
                                 "appears here, under \"" + name + "\", ready for "
                                 "thumbnails to be dragged onto it.");
    }

    fa.rename = menu.addAction("Rename folder...");
    fa.move = menu.addAction("Move folder...");
    fa.trash = menu.addAction("Move folder to " + G::trash);
    if (!reason.isEmpty()) {
        for (QAction *a : {fa.rename, fa.move, fa.trash}) {
            a->setEnabled(false);
            a->setText(a->text() + " - " + reason);
            a->setToolTip(tip);
        }
    }
    else {
        fa.rename->setToolTip("Give \"" + name + "\" a new name. Its images keep their "
                              "ratings, edits, collections and history.");
        fa.move->setToolTip("Move \"" + name + "\" and everything in it into another "
                            "folder on the same drive.");
        fa.trash->setToolTip("Send \"" + name + "\" and everything in it to the " +
                             G::trash + ", and remove its images from the Library.");
    }

    /*  SCAN, Manage Catalog's Scan narrowed to this folder and the folders inside it:
        new, changed and gone files are brought into the catalog, and nothing outside
        this branch is walked. A whole drive is fine here -- nothing on disk changes --
        so only loading, a missing folder, or MW's own reason (a scan already running,
        a folder outside the scope) greys it. The reason is the tooltip. */
    menu.addSeparator();
    fa.scan = menu.addAction("Scan");
    QString scanTip;
    if (G::isModifyingDatamodel || G::isLoadRunning || buildingFilters)
        scanTip = "Wait until the Library has finished loading and its filters are built.";
    else if (!info.isDir())
        scanTip = QDir::toNativeSeparators(path) + " is not on disk. If it is on a drive "
                  "that is not connected, connect the drive first.";
    else if (catalogScanBlocked)
        scanTip = catalogScanBlocked(path);
    if (!scanTip.isEmpty()) {
        fa.scan->setEnabled(false);
        fa.scan->setToolTip(scanTip);
    }
    else {
        fa.scan->setToolTip("Scan \"" + name + "\" and the folders inside it for new, "
                            "changed and removed images, as Manage Catalog's Scan does "
                            "for the whole catalog.");
    }
    menu.setToolTipsVisible(true);
    return fa;
}

bool Filters::runFolderAction(const FolderActions &fa, QAction *chosen)
{
    if (chosen && chosen == fa.eject && !fa.ejectRoot.isEmpty()) {
        const QString root = fa.ejectRoot;
        QMetaObject::invokeMethod(this, [this, root] { emit ejectDriveRequested(root); },
                                  Qt::QueuedConnection);
        return true;
    }
    if (!chosen || fa.path.isEmpty()) return false;
    void (Filters::*request)(const QString &) = nullptr;
    if (chosen == fa.reveal)      request = &Filters::revealFolderRequested;
    else if (chosen == fa.newFolder) request = &Filters::newFolderRequested;
    else if (chosen == fa.rename) request = &Filters::renameFolderRequested;
    else if (chosen == fa.move)   request = &Filters::moveFolderRequested;
    else if (chosen == fa.trash)  request = &Filters::trashFolderRequested;
    else if (chosen == fa.scan)   request = &Filters::scanFolderRequested;
    else if (chosen == fa.bookmark) request = &Filters::addBookmarkRequested;
    if (!request) return false;
    const QString path = fa.path;
    QMetaObject::invokeMethod(this, [this, request, path] { emit (this->*request)(path); },
                              Qt::QueuedConnection);
    return true;
}

void Filters::addBookmarkAction(QMenu &menu, FolderActions &fa)
{
/*
    LIBRARY SCOPE ONLY: in Folders scope the FSTree beside the panel has this. Last in
    the menu, as it is in the FSTree's. Greyed with the reason when the folder is
    already bookmarked or is not on disk.
*/
    if (fa.path.isEmpty() || G::scope != G::Scope::Catalog) return;
    const QFileInfo info(fa.path);
    QString name = info.fileName().isEmpty() ? fa.path : info.fileName();
    menu.addSeparator();
    fa.bookmark = menu.addAction("Add Bookmark " + Utilities::enquote(name));
    if (isBookmarked && isBookmarked(fa.path)) {
        fa.bookmark->setEnabled(false);
        fa.bookmark->setToolTip("\"" + name + "\" is already in the Bookmarks panel.");
    }
    else if (!info.isDir()) {
        fa.bookmark->setEnabled(false);
        fa.bookmark->setText(fa.bookmark->text() + " - folder not available");
        fa.bookmark->setToolTip(QDir::toNativeSeparators(fa.path) + " is not on disk. If "
                                "it is on a drive that is not connected, connect the "
                                "drive first.");
    }
    else {
        fa.bookmark->setToolTip("Add \"" + name + "\" to the Bookmarks panel.");
    }
    menu.setToolTipsVisible(true);
}

void Filters::addFilterActions(QMenu &menu)
{
/*
    Append the dock's own filter actions -- Clear all filters, Invert, the token editor,
    Expand/Collapse all, Solo -- under a separator.

    THE WIDGET CANNOT SHOW THEM FOR ITSELF ANY MORE, and that is the point. They used to
    be shown by Qt::ActionsContextMenu, which QWidget::event handles directly: with that
    policy contextMenuEvent is NEVER CALLED, so the Include/Exclude/Clear menu below and
    the Search row's query menu were unreachable however they were written -- every
    right-click in the tree produced the same action list. The policy is
    Qt::DefaultContextMenu now (MW::createFilterViewContextMenu) and every menu this
    class builds ends with these, so nothing was taken away.

    The actions run themselves: a QAction shown in a QMenu is triggered by the menu, so
    no caller has to dispatch what it returns. They belong to the widget, not to the
    temporary menu, so they survive it.
*/
    if (!menu.isEmpty()) menu.addSeparator();
    /*  "Add filter category..." first. Disabled WITH THE REASON (the tooltip) in Catalog
        scope, where a category is filled from the index, and the index holds only the
        columns it was built for. */
    if (filterOnAction) {
        const bool folders = categoriesFrom == FromDatamodel;
        filterOnAction->setEnabled(folders);
        filterOnAction->setToolTip(folders
            ? "Add a filter category for any column that does not have one, such as "
              "Aspect Ratio.\nIt lasts until Winnow quits."
            : "Only in Folders scope: in the Library a category is filled from the "
              "catalog, which holds only the columns it was built for.");
        menu.addAction(filterOnAction);
    }
    /*  "Save as a query..." -- greyed WITH THE REASON when nothing a query can hold is
        filtering, and the categories it would leave out named in the tooltip. */
    if (saveFiltersAsQueryAction) {
        QStringList notSaved;
        const bool any = !activeFiltersAsQuery(&notSaved).isEmpty();
        saveFiltersAsQueryAction->setEnabled(any);
        QString tip = any ? "Save every active filter as one query in the Queries panel."
                    : notSaved.isEmpty() ? "No filters are set, so there is nothing to save."
                                         : "No filter a query can hold is set.";
        if (!notSaved.isEmpty())
            tip += "\nLeft out (a query has no field for them): " + notSaved.join(", ");
        saveFiltersAsQueryAction->setToolTip(tip);
        menu.addAction(saveFiltersAsQueryAction);
        menu.setToolTipsVisible(true);
    }
    if (actions().isEmpty()) return;
    menu.addSeparator();
    menu.addActions(actions());
}

void Filters::showSearchQueryMenu(const QPoint &globalPos)
{
/*
    The context menu for the "Enter search query" row: the three things that are about
    the QUERY, then the panel's ordinary filter actions.

    THE FILTER ACTIONS STAY ON IT. Right-clicking anywhere in the tree has always offered
    "Clear all filters", "Expand all" and the rest, and the search row is in the tree.
    Taking them away on the one row a user is most likely to right-click -- because it is
    the only row that is TYPED into -- would make the menu unpredictable. They are
    appended, not replaced, and they run themselves: a QAction shown in a QMenu is
    triggered by the menu, so nothing here has to dispatch them.

    SAVE IS GREYED WITH ITS REASON IN THE ITEM rather than opening a dialog that then
    says there is nothing to save.

    THE QUERY BUILDER AND THE QUERIES PANEL ARE WHERE THESE GO. "Build query..." opens
    the Query Builder on the row's text (MW does it: the builder is a dialog this widget
    does not own); "Save search as Query..." adds the row's query to the Queries panel
    ("Save as a query...", from addFilterActions, saves EVERY filter); "Load
    query" lists the saved Queries. The row, the builder and a Query are one grammar
    (Utilities/queryexpr.h), so each is a view of the others.
*/
    if (G::isLogger) G::log("Filters::showSearchQueryMenu");

    const QString query = currentSearchText();

    QMenu menu(this);

    QAction *build = menu.addAction(tr("Build query..."));

    QAction *save = menu.addAction(query.isEmpty()
                                   ? tr("Save search as Query... (no query to save)")
                                   : tr("Save search as Query..."));
    save->setEnabled(!query.isEmpty());

    QMenu *loadMenu = menu.addMenu(tr("Load query"));
    if (savedQueries.isEmpty()) {
        QAction *none = loadMenu->addAction(tr("No saved queries -- see the Queries panel"));
        none->setEnabled(false);
    }
    else {
        for (const QPair<QString, QString> &q : std::as_const(savedQueries)) {
            QAction *a = loadMenu->addAction(q.first);
            a->setToolTip(q.second);
            a->setData(q.second);
        }
        loadMenu->setToolTipsVisible(true);
    }

    addFilterActions(menu);

    QAction *chosen = menu.exec(globalPos);
    if (chosen == nullptr) return;

    if (chosen == build) {
        emit queryBuilderRequested();
        return;
    }
    if (chosen == save) {
        emit saveAsQueryRequested(query);
        return;
    }
    if (chosen->parent() == loadMenu && chosen->data().isValid()) {
        setSearchText(chosen->data().toString());
        return;
    }
    /* Anything else is one of the filter actions, which the menu has already run. */
}

QList<QPair<QString, QString>> Filters::legacySavedSearchQueries()
{
    QList<QPair<QString, QString>> queries;
    if (G::settings == nullptr) return queries;

    const int count = G::settings->beginReadArray("SavedSearchQueries");
    for (int i = 0; i < count; ++i) {
        G::settings->setArrayIndex(i);
        const QString name = G::settings->value("name").toString();
        const QString query = G::settings->value("query").toString();
        if (!name.isEmpty() && !query.isEmpty()) queries << qMakePair(name, query);
    }
    G::settings->endArray();
    return queries;
}

/* ---------------------------------------------------------------------------------
   The Filter dock's shared-category interface (G::useFilterPanel)
   --------------------------------------------------------------------------------- */

QString Filters::currentSearchText() const
{
    const QString t = searchTrue->text(0);
    return t == enterSearchString ? QString() : t;
}

void Filters::setSearchText(const QString &text)
{
/*
    Drive the Search category from the panel's search box.

    ONE BOX FOR BOTH SCOPES is the point: "here" (Folders) and "everywhere" (Catalog) are
    meant to be the same question asked of different sets, and two separate text fields
    would be two places to type it. The editable searchTrue tree item stays as the
    STORAGE -- the predicate reads its text, and the placeholder is still what "no search"
    means -- but the panel's box is what the user touches.

    The trimmed empty string restores the placeholder rather than storing "", because
    ignoreSearchStrings is what DataModel::searchStringChange tests to decide there is no
    search at all.
*/
    if (G::isLogger) G::log("Filters::setSearchText", text);

/*
    THE WRITE IS GUARDED BECAUSE dataChanged CANNOT TELL IT FROM A USER EDIT.

    setText on the searchTrue item reaches Filters::dataChanged with Qt::EditRole among
    its roles, which is the inline-edit path -- and that path emits searchStringChange,
    and filterChange too when the item is checked. So this function was running the whole
    thing TWICE: two passes of DataModel::searchStringChange over every row (43,070 of
    them in a catalog), and up to two dm->newInstance() bumps, one of which lands on work
    the first had already dispatched. That instance churn is what fills the issue log with
    "Instance clash" and is how a decode in flight ends up discarded.
*/
    const QString t = text.trimmed();
    settingSearchText = true;
    searchTrue->setText(0, t.isEmpty() ? enterSearchString : t);
    settingSearchText = false;
    searchString = t;
    emit searchStringChange(searchString);
    setEachCatTextColor();
    emit filterChange("Filters::setSearchText");
}

bool Filters::loadCatalogCategories()
{
/*
    Fill every dynamic category from the CATALOG rather than the datamodel -- the
    Catalog half of the scope switch.

    THE SAME TREE, THE SAME ITEMS, THE SAME GESTURES. Nothing about how a category item is
    checked, excluded, colored or counted changes with the scope; only where the values
    came from. That is the whole reason the two docks were merged, and it is why this
    fills the existing categories through addCategoryItems rather than building a parallel
    widget that would drift.

    CATEGORIES THE INDEX CANNOT ANSWER ARE HIDDEN, not shown empty. Duplicates is a
    comparison of what is loaded and has no meaning across a library; the Search category
    is the panel's own box. An empty category reads as "you have no camera models", which
    would be a lie.

    A CATEGORY OF NOTHING BUT BLANK IS ALSO HIDDEN. Catalog::categoryItems now returns the
    blank value as a row -- that is what makes a category add up to the catalog -- so "no
    titles at all" arrives as one item counting every image rather than as an empty map.
    Offering "" as the sole thing to check would filter to everything, so the emptiness
    test asks whether any REAL value came back, not whether the map has entries.

    COUNTS ARE THE CATALOG'S TOTALS and go in BOTH count columns. Per-item counts under
    the live query would be a GROUP BY per category per keystroke over a quarter of a
    million rows; the panel says the counts are library totals rather than showing a
    filtered number that is quietly wrong.
*/
    if (G::isLogger) G::log("Filters::loadCatalogCategories");

    if (!Catalog::instance().isAvailable()) return false;

    categoriesFrom = FromCatalog;

    /* Building the list sets a check state on every row, and each one would otherwise
       emit itemChanged. */
    const QSignalBlocker block(this);

    QMutexLocker locker(&mutex);
    removeChildrenDynamicFilters();
    locker.unlock();

    Catalog &cat = Catalog::instance();
    struct Cat { QTreeWidgetItem *item; int dmColumn; };
    const QVector<Cat> cats {
        {picks,        G::PickColumn},
        {ratings,      G::RatingColumn},
        {labels,       G::LabelColumn},
        {types,        G::TypeColumn},
        {folders,      G::FolderPathsAllColumn},
        {years,        G::YearColumn},
        {months,       G::MonthColumn},
        {days,         G::DayColumn},
        {models,       G::CameraModelColumn},
        {lenses,       G::LensColumn},
        {focalLengths, G::FocalLengthColumn},
        {isos,         G::ISOColumn},
        {titles,       G::TitleColumn},
        {keywords,     G::KeywordsAllColumn},
        {creators,     G::CreatorColumn},
    };

    for (const Cat &c : cats) {
        const QMap<QString, int> map = cat.categoryItems(c.dmColumn);
        addCategoryItems(map, c.item);
        /*  Folders arrive PER FOLDER and each node shows the total beneath it, which is
            the rolled-up map, not the one the items were built from. */
        const QMap<QString, int> counts =
            c.item == folders ? FolderTree::expandCounts(map) : map;
        /* Both columns get the library total: column 2 is normally the filtered count,
           and leaving it blank would make every row look half-loaded. */
        for (QTreeWidgetItem *child : itemsInCategory(c.item)) {
            const int n = counts.value(itemMapKey(c.item, child), 0);
            child->setData(2, Qt::EditRole, n);
            child->setData(3, Qt::EditRole, n);
            setAvailExcluded(child, false);
        }
        if (c.item == types) refreshTypeGroups();
        if (c.item == folders) refreshDriveCounts();
        bool anyRealValue = false;
        for (auto it = map.constBegin(); it != map.constEnd(); ++it)
            if (!it.key().isEmpty()) { anyRealValue = true; break; }
        c.item->setHidden(!anyRealValue);
    }

    /* Duplicates compares what is loaded; Search is the panel's own box. Availability
       is a fact about the rows in the model and about the mount table right now, not
       something the index holds -- BuildFilters counts it from the datamodel like any
       other category, and it shows itself when a row is not Present. */
    compare->setHidden(true);
    /*  Bursts are worked out over what is loaded, as Duplicates are. */
    bursts->setHidden(true);
    search->setHidden(true);
    /*  Session categories read an arbitrary datamodel column, which the index cannot
        answer. showAllCategories brings them back with the Folders scope. */
    for (QTreeWidgetItem *c : std::as_const(sessionCats)) c->setHidden(true);
    updateAvailabilityVisibility();
    updateGroupVisibility();

    filtersBuilt = true;
    setKeywordCategoryToolTip();
    setEachCatTextColor();
    return true;
}

void Filters::showAllCategories()
{
    if (G::isLogger) G::log("Filters::showAllCategories");
    categoriesFrom = FromDatamodel;
    /*  The headers only -- not every row, which would undo "Show unfiled only". Groups
        too; updateGroupVisibility below settles them. */
    for (QTreeWidgetItem *c : categoryHeaders()) c->setHidden(false);
    for (const Group &g : std::as_const(groups)) g.item->setHidden(false);
    // Most recent has nothing to offer until a build finds a capture date
    recents->setHidden(!recentLast.isValid());
    /*  SEARCH IS A CATEGORY AGAIN, in both scopes. It was hidden for a while because the
        Filter panel carried a QLineEdit above the tree, which made the query a thing
        beside the filters rather than one of them -- and left the two rows the category
        has always had (matches, and "No match") with nowhere to live. The editable
        searchTrue item is both the storage and the box now, as it was before the catalog
        arrived. See "Searching Folders and Catalog" in Documentation.txt. */
    /* Availability is conditional on what is loaded, so "show all" does not mean it. */
    updateAvailabilityVisibility();
    // nor Collections and Queries, which are the Library's (setLibrarySetsAvailable)
    for (QTreeWidgetItem *c : {collections, queries})
        if (c) c->setHidden(!setsShown);
    updateGroupVisibility();
}

void Filters::setSetNodes(QTreeWidgetItem *category, const QVector<CollectionItem> &nodes)
{
/*
    Rebuild a set category (Collections, Queries or Places) from the store, keeping each
    item's check state, expansion and count by ID -- a rename, a re-parent or an edited
    query is the same node. Parents arrive before children (CollectionStore::nodes).
    Emits a filterChange when a checked node was deleted or a checked Query's text
    changed, because either changes what the check admits.
*/
    if (G::isLogger) G::log("Filters::setSetNodes", category ? category->text(0) : "");
    if (!isSetCategory(category)) return;
    const bool isQuery = category == queries;
    QHash<QString, Qt::CheckState> state;
    QHash<QString, QVariant> count;
    QHash<QString, QString> oldText;
    QSet<QString> expanded;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const QString id = item->data(1, Qt::EditRole).toString();
        if (item->checkState(0) != Qt::Unchecked) state.insert(id, item->checkState(0));
        if (item->isExpanded()) expanded.insert(id);
        count.insert(id, item->data(3, Qt::EditRole));
        oldText.insert(id, item->data(0, QueryTextRole).toString());
    }
    {
        QMutexLocker locker(&mutex);
        qDeleteAll(category->takeChildren());
    }

    QHash<QString, QTreeWidgetItem *> byId;
    bool checkedChanged = false;
    for (const CollectionItem &n : nodes) {
        QTreeWidgetItem *parent = byId.value(n.parentId, category);
        QTreeWidgetItem *item = new QTreeWidgetItem(parent);
        item->setText(0, n.name);
        item->setData(1, Qt::EditRole, n.id);
        item->setCheckState(0, state.value(n.id, Qt::Unchecked));
        item->setData(2, Qt::EditRole, count.value(n.id));
        item->setData(3, Qt::EditRole, count.value(n.id));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        if (isQuery) {
            item->setData(0, QueryTextRole, n.queryText);
            item->setToolTip(0, tr("%1\n\nClick to show only the images this query "
                                   "matches. Opt+click to exclude them.")
                                    .arg(n.queryText.isEmpty() ? tr("(an empty query)")
                                                               : n.queryText));
            if (state.contains(n.id) && oldText.value(n.id) != n.queryText)
                checkedChanged = true;
        }
        else if (category == places) {
            item->setToolTip(0, tr("Click to show only the images taken in \"%1\". "
                                   "Opt+click to exclude them.").arg(n.name));
        }
        else {
            item->setToolTip(0, tr("Click to show only the images in \"%1\". "
                                   "Opt+click to exclude them.").arg(n.name));
        }
        applyItemStyle(item);
        byId.insert(n.id, item);
    }
    for (auto it = byId.constBegin(); it != byId.constEnd(); ++it)
        if (expanded.contains(it.key())) it.value()->setExpanded(true);

    for (auto it = state.constBegin(); it != state.constEnd(); ++it)
        if (!byId.contains(it.key())) { checkedChanged = true; break; }
    // a programmatic change, not a click still to be interpreted (see dataChanged)
    itemCheckStateHasChanged = false;
    if (checkedChanged) emit filterChange("Filters::setSetNodes");
    else setEachCatTextColor();
}

void Filters::setSetCounts(QTreeWidgetItem *category, const QHash<QString, int> &countsById)
{
    if (!isSetCategory(category)) return;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const int n = countsById.value(item->data(1, Qt::EditRole).toString(), 0);
        item->setData(2, Qt::EditRole, n);
        item->setData(3, Qt::EditRole, n);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
    }
    itemCheckStateHasChanged = false;
}

void Filters::setFilterState(QTreeWidgetItem *category, QStringList &includes,
                             QStringList &excludes) const
{
    includes.clear();
    excludes.clear();
    if (!isSetCategory(category)) return;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const Qt::CheckState st = item->checkState(0);
        if (st == Qt::Unchecked) continue;
        (st == Qt::Checked ? includes : excludes) << item->data(1, Qt::EditRole).toString();
    }
}

void Filters::setSetFilter(QTreeWidgetItem *category, const QStringList &includes,
                           const QStringList &excludes)
{
/*
    What a Collections or Queries panel click becomes -- setFolderFilter's twin, with ONE
    filterChange for the same reason. A checked node is made visible (its ancestors
    expanded).
*/
    if (G::isLogger) G::log("Filters::setSetFilter");
    if (!isSetCategory(category)) return;
    const QSet<QString> inc(includes.begin(), includes.end());
    const QSet<QString> exc(excludes.begin(), excludes.end());
    bool changed = false;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const QString id = item->data(1, Qt::EditRole).toString();
        const Qt::CheckState want = inc.contains(id) ? Qt::Checked
                                    : exc.contains(id) ? Qt::PartiallyChecked
                                                       : Qt::Unchecked;
        if (item->checkState(0) == want) continue;
        item->setCheckState(0, want);
        styleFilterItem(item);
        changed = true;
        if (want == Qt::Checked)
            for (QTreeWidgetItem *up = item->parent(); up; up = up->parent())
                if (!up->isExpanded()) up->setExpanded(true);
    }
    itemCheckStateHasChanged = false;
    if (changed) {
        activeCategory = category;
        emit filterChange("Filters::setSetFilter");
    }
}

void Filters::setMapPinItem(int count)
{
/*
    The one item, created on first use, CHECKED, with the pin's image count in both count
    columns. No filterChange: MW::applyMapPinFilter clears the other filters first and
    runs the one filterChange itself.
*/
    if (G::isLogger) G::log("Filters::setMapPinItem", QString::number(count));
    QTreeWidgetItem *item = mapPins->childCount() ? mapPins->child(0) : nullptr;
    if (!item) {
        item = new QTreeWidgetItem();           // detached: configured, then added
        item->setText(0, tr("Images in the pin"));
        item->setData(1, Qt::EditRole, true);       // compared with G::MapPinColumn
        item->setToolTip(0, tr("The images in the pin you last clicked in the Map "
                               "module. Opt+click to exclude them instead."));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        item->setCheckState(0, Qt::Checked);
        mapPins->addChild(item);
    }
    item->setCheckState(0, Qt::Checked);
    styleFilterItem(item);
    item->setData(2, Qt::EditRole, count);
    item->setData(3, Qt::EditRole, count);
    if (!mapPins->isExpanded()) mapPins->setExpanded(true);
    for (QTreeWidgetItem *up = mapPins->parent(); up; up = up->parent())
        if (!up->isExpanded()) up->setExpanded(true);
    // a programmatic change, not a click still to be interpreted (see dataChanged)
    itemCheckStateHasChanged = false;
    activeCategory = mapPins;
}

void Filters::clearMapPinItem()
{
    if (!mapPins || !mapPins->childCount()) return;
    QMutexLocker locker(&mutex);
    qDeleteAll(mapPins->takeChildren());
}

bool Filters::isMapPinFiltering() const
{
    return mapPins && mapPins->childCount()
           && mapPins->child(0)->checkState(0) != Qt::Unchecked;
}

void Filters::setDuplicateTwinsItem(int count, const QString &label)
{
/*
    setMapPinItem's twin: the one item, CHECKED, labelled with what was chosen. No
    filterChange: MW::showDuplicateTwins runs the one filterChange itself.
*/
    if (G::isLogger) G::log("Filters::setDuplicateTwinsItem", QString::number(count));
    QTreeWidgetItem *item = duplicateTwins->childCount() ? duplicateTwins->child(0)
                                                         : nullptr;
    if (!item) {
        item = new QTreeWidgetItem();           // detached: configured, then added
        item->setData(1, Qt::EditRole, true);   // compared with G::DuplicateTwinsColumn
        item->setToolTip(0, tr("The duplicates you chose and their twins. Opt+click to "
                               "exclude them instead."));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        item->setCheckState(0, Qt::Checked);
        duplicateTwins->addChild(item);
    }
    item->setText(0, label);
    item->setCheckState(0, Qt::Checked);
    styleFilterItem(item);
    item->setData(2, Qt::EditRole, count);
    item->setData(3, Qt::EditRole, count);
    if (!duplicateTwins->isExpanded()) duplicateTwins->setExpanded(true);
    for (QTreeWidgetItem *up = duplicateTwins->parent(); up; up = up->parent())
        if (!up->isExpanded()) up->setExpanded(true);
    // a programmatic change, not a click still to be interpreted (see dataChanged)
    itemCheckStateHasChanged = false;
    activeCategory = duplicateTwins;
}

void Filters::rememberStateBeforeTwins()
{
    if (isDuplicateTwinsFiltering() && !stateBeforeTwins.isEmpty()) return;
    stateBeforeTwins = persistableState();
}

void Filters::clearDuplicateTwinsItem()
{
    if (!duplicateTwins || !duplicateTwins->childCount()) return;
    QMutexLocker locker(&mutex);
    qDeleteAll(duplicateTwins->takeChildren());
}

bool Filters::isDuplicateTwinsFiltering() const
{
    return duplicateTwins && duplicateTwins->childCount()
           && duplicateTwins->child(0)->checkState(0) != Qt::Unchecked;
}

void Filters::setLibrarySetsAvailable(bool available)
{
    setsShown = available;
    for (QTreeWidgetItem *category : {collections, queries}) {
        if (!category) continue;
        if (!available) {
            for (QTreeWidgetItem *item : itemsInCategory(category)) {
                if (item->checkState(0) == Qt::Unchecked) continue;
                item->setCheckState(0, Qt::Unchecked);
                styleFilterItem(item);
            }
        }
        category->setHidden(!available);
    }
    updateGroupVisibility();
    itemCheckStateHasChanged = false;
}

Query::Expr Filters::activeFiltersAsQuery(QStringList *notSaved) const
{
/*
    See the declaration. Walks the same checks SortFilter::compileFilters walks and gives
    them the same meaning, but as query RULES, so the result can be saved, edited in the
    Query Builder and still mean the same thing when the folder changes.

    THE VALUE IS THE ITEM'S FILTER VALUE (data(1)), trimmed -- ISO and focal length carry
    padding for sorting. Collections are the exception: the column holds ids, and a query
    names a collection (collection:"Trip 2024"; MW's resolver maps it back).
*/
    Query::Expr e;
    auto fieldFor = [](int column) -> const Query::Field * {
        for (const Query::Field &f : Query::fields())
            if (f.column == column) return &f;
        return nullptr;
    };

    for (QTreeWidgetItem *cat : categoryHeaders()) {
        if (cat == nullptr) continue;
        // Most recent items are date-range queries too (setRecentItems)
        const bool isQueryCat = cat == search || cat == queries || cat == recents;
        QStringList inc, exc;
        QList<Query::Node> incExprs, excExprs;
        bool incAll = false;                    // a checked Query with no rules
        for (QTreeWidgetItem *item : itemsInCategory(cat)) {
            const Qt::CheckState state = item->checkState(0);
            if (state == Qt::Unchecked) continue;
            const bool exclude = state == Qt::PartiallyChecked;
            if (isQueryCat) {
                const QString text = queryTextFor(item);
                if (text.isEmpty()) {
                    // the Search row's placeholder filters nothing; an empty Query matches all
                    if (cat == queries && !exclude) incAll = true;
                    continue;
                }
                Query::Node n = Query::Expr::parse(text).root;
                if (item == searchFalse) {
                    Query::Node none = Query::Node::group(Query::Node::None);
                    none.kids << n;
                    n = none;
                }
                (exclude ? excExprs : incExprs) << n;
                continue;
            }
            if (isTypeGroup(item)) {        // every type beneath it
                (exclude ? exc : inc) << item->data(1, Qt::EditRole).toStringList();
                continue;
            }
            const QString v = cat == collections ? item->text(0)
                                                 : item->data(1, Qt::EditRole).toString();
            (exclude ? exc : inc) << v;
        }
        if (inc.isEmpty() && exc.isEmpty() && incExprs.isEmpty() && excExprs.isEmpty())
            continue;

        const Query::Field *f =
            isQueryCat ? nullptr : fieldFor(cat->data(0, G::ColumnRole).toInt());
        if (!isQueryCat && f == nullptr) {
            if (notSaved) *notSaved << cat->text(0);
            continue;
        }

        // the includes: ANY of the values and the included queries
        Query::Node any = Query::Node::group(Query::Node::Any);
        if (!inc.isEmpty()) {
            if (cat->data(0, MatchAllRole).toBool() && inc.size() > 1) {
                Query::Node all = Query::Node::group(Query::Node::All);
                for (const QString &v : std::as_const(inc))
                    all.kids << Query::matchValues(*f, {v}, false);
                any.kids << all;
            }
            else any.kids << Query::matchValues(*f, inc, false);
        }
        any.kids << incExprs;
        if (!incAll && !any.kids.isEmpty())
            e.root.kids << (any.kids.size() == 1 ? any.kids.first() : any);

        // the excludes: each rejects on its own
        if (!exc.isEmpty()) e.root.kids << Query::matchValues(*f, exc, true);
        for (const Query::Node &n : std::as_const(excExprs)) {
            Query::Node none = Query::Node::group(Query::Node::None);
            none.kids << n;
            e.root.kids << none;
        }
    }
    return e;
}

void Filters::saveFiltersAsQuery()
{
    if (G::isLogger) G::log("Filters::saveFiltersAsQuery");
    QStringList notSaved;
    const Query::Expr e = activeFiltersAsQuery(&notSaved);
    if (e.isEmpty()) return;
    emit saveFiltersAsQueryRequested(e.toText(), notSaved);
}

QString Filters::queryTextFor(const QTreeWidgetItem *item) const
{
    if (!item) return QString();
    if (item == searchTrue || item == searchFalse) {
        const QString t = searchTrue->text(0);
        if (t == enterSearchString || ignoreSearchStrings.contains(t)) return QString();
        return t;
    }
    // a Most recent item: its date range (setRecentItems)
    if (item->parent() == recents) return item->data(0, QueryTextRole).toString();
    // a Query item at any depth
    if (categoryOf(item) != queries || item == queries) return QString();
    return item->data(0, QueryTextRole).toString();
}

void Filters::fillQuery(CatalogQuery &q) const
{
/*
    The checked and excluded items as a catalog query.

    KEYWORDS TAKE THEIR OWN FIELDS because they need a join rather than a column compare;
    everything else goes into the generic maps keyed by datamodel column, so a category
    added to the panel reaches the query without this function growing a case for it.
*/
    struct Cat { QTreeWidgetItem *item; int dmColumn; };
    const QVector<Cat> cats {
        {picks,        G::PickColumn},
        {ratings,      G::RatingColumn},
        {labels,       G::LabelColumn},
        {types,        G::TypeColumn},
        {folders,      G::FolderPathsAllColumn},
        {years,        G::YearColumn},
        {months,       G::MonthColumn},
        {days,         G::DayColumn},
        {models,       G::CameraModelColumn},
        {lenses,       G::LensColumn},
        {focalLengths, G::FocalLengthColumn},
        {isos,         G::ISOColumn},
        {titles,       G::TitleColumn},
        {keywords,     G::KeywordsAllColumn},
        {creators,     G::CreatorColumn},
    };

    for (const Cat &c : cats) {
        QStringList inc, exc;
        /*  itemsInCategory rather than childCount, and the item's VALUE rather than its
            label: the Keywords category is nested and its labels are leaves, so a
            childCount loop would see only the roots and a label would bind the wrong
            one of two same-named keywords. */
        for (QTreeWidgetItem *child : itemsInCategory(c.item)) {
            const Qt::CheckState st = child->checkState(0);
            // an Images or Videos node stands for every type beneath it
            const QStringList values = isTypeGroup(child)
                                           ? child->data(1, Qt::EditRole).toStringList()
                                           : QStringList{itemMapKey(c.item, child)};
            if (st == Qt::Checked) inc << values;
            else if (st == Qt::PartiallyChecked) exc << values;
        }
        if (c.dmColumn == G::KeywordsAllColumn) {
            q.keywords = inc;
            q.excludeKeywords = exc;
            q.keywordsMatchAll = keywordsMatchAll();
        }
        else {
            if (!inc.isEmpty()) q.include.insert(c.dmColumn, inc);
            if (!exc.isEmpty()) q.exclude.insert(c.dmColumn, exc);
        }
    }
}

bool Filters::isAnyCatalogFilter() const
{
    CatalogQuery q;
    fillQuery(q);
    return !q.keywords.isEmpty() || !q.excludeKeywords.isEmpty()
           || !q.include.isEmpty() || !q.exclude.isEmpty();
}

void Filters::save()
/*
    The filters tree (this) is iterated, and every item that is not Unchecked is added to
    the list as an ItemState, which includes the TOP-LEVEL CATEGORY, the item's FILTER
    VALUE and its STATE. Also, the search text is saved in searchTextState.

    KEYED ON THE ROOT ANCESTOR, NOT THE PARENT. Those were the same thing while every
    category was one level deep. The Keywords category is a tree now, so an item's parent
    is another keyword -- saving "Heron" under "Bird" and then looking for it under
    "Keywords" would restore nothing at all, and restore() has no way to notice it found
    no match. See ItemState.

    KEYED ON THE VALUE, NOT THE LABEL, for the same reason fillQuery is: a keyword's
    label is only its leaf, and two keywords can share one.

    The state travels with the item because there are three of them: an exclusion restored
    as an inclusion would invert what the user asked for, silently, on every rebuild.
*/
{
    if (G::isLogger || G::isFlowLogger) G::log("Filters::save");
    // qDebug() << "Filters::save";

    QMutexLocker locker(&mutex);

    itemStates = checkedItemStates();
    /*  THE EXPANSION TRAVELS WITH THE CHECKS. A rebuild (a delete, a folder added)
        deletes every Folders and Keywords node and builds them again, collapsed, so the
        tree the user had opened came back shut. Only the nested nodes: the category
        headers are never deleted and keep their own state. Same key as ItemState. */
    expandedStates.clear();
    QTreeWidgetItemIterator it(this);
    while (*it) {
        QTreeWidgetItem *item = *it;
        ++it;
        if (!item->isExpanded() || !isFilterItem(item)) continue;
        QTreeWidgetItem *root = categoryOf(item);
        expandedStates.insert({root->data(0, CategoryNameRole).toString(),
                               itemMapKey(root, item)});
    }
    savedKeywordsMatchAll = keywordsMatchAll();
    searchText = searchTrue->text(0);
    if (searchText == enterSearchString) searchText = "";
    searchCheckState = searchTrue->checkState(0);

    /*  "DUPLICATES OF" DOES NOT SURVIVE A REBUILD -- reset() drops its session item --
        so restoring its check put back nothing, and trashing a duplicate from it left
        every filter cleared. The rebuild restores what it replaced instead. */
    if (isDuplicateTwinsFiltering() && !stateBeforeTwins.isEmpty()) {
        const QSet<QPair<QString, QString>> expanded = expandedStates;
        locker.unlock();
        setStateToRestore(std::exchange(stateBeforeTwins, {}));
        locker.relock();
        expandedStates = expanded;
    }
}

QList<Filters::ItemState> Filters::checkedItemStates() const
{
    QList<ItemState> out;
    QTreeWidgetItemIterator it(const_cast<Filters *>(this));
    while (*it) {
        QTreeWidgetItem *item = *it;
        ++it;
        if (!isFilterItem(item)) continue;
        if (item->checkState(0) == Qt::Unchecked) continue;

        // the CATEGORY, not the root: with groups on, the root is the group
        QTreeWidgetItem *root = categoryOf(item);

        ItemState state;
        state.category = root->data(0, CategoryNameRole).toString();
        state.value = itemMapKey(root, item);
        state.state = item->checkState(0);
        out << state;
    }
    return out;
}

/*  One ItemState per string: category, value and state, separated by the ASCII unit
    separator -- a character no category name, folder path or keyword can contain. */
static const QChar kStateSep(0x1f);

QVariantMap Filters::persistableState() const
{
    /*  A session category ends with the session, so its checks are not persisted: the
        next launch has no category to restore them into. */
    QSet<QString> sessionNames;
    for (const QTreeWidgetItem *c : sessionCats)
        sessionNames.insert(c->data(0, CategoryNameRole).toString());
    sessionNames.insert(catMapPin);     // the pin's keys are this session's too
    sessionNames.insert(catDuplicateTwins);
    QStringList items;
    for (const ItemState &st : checkedItemStates())
        if (!sessionNames.contains(st.category))
            items << st.category + kStateSep + st.value + kStateSep
                     + QString::number(int(st.state));
    QString text = searchTrue->text(0);
    if (text == enterSearchString) text.clear();
    QVariantMap m;
    m["items"] = items;
    m["searchText"] = text;
    m["searchChecked"] = searchTrue->checkState(0) != Qt::Unchecked;
    m["keywordsMatchAll"] = keywordsMatchAll();
    return m;
}

void Filters::setStateToRestore(const QVariantMap &m)
{
    QMutexLocker locker(&mutex);
    itemStates.clear();
    expandedStates.clear();     // a history step keeps the tree as it is
    for (const QString &line : m.value("items").toStringList()) {
        const QStringList parts = line.split(kStateSep);
        if (parts.size() != 3) continue;
        ItemState st;
        st.category = parts.at(0);
        st.value = parts.at(1);
        st.state = Qt::CheckState(parts.at(2).toInt());
        if (st.state == Qt::Unchecked) continue;        // never saved; never restored
        /*  Renamed 2026-11-03; the saved state is keyed on the category NAME. */
        if (st.category == "Months") st.category = catMonth;
        if (st.category == "Days") st.category = catDay;
        itemStates << st;
    }
    searchText = m.value("searchText").toString();
    // absent from a state saved before it was carried: the row's default
    searchCheckState = m.value("searchChecked", true).toBool() ? Qt::Checked : Qt::Unchecked;
    savedKeywordsMatchAll = m.value("keywordsMatchAll").toBool();
}

void Filters::restore(bool keepMissing)
/*
    First, uncheck all items to start with a clean state.  Then iterate through all
    the ItemState and checking the matching item in the QWidgetTree (this).

    KEEP MISSING is for a rebuild of the SAME set after rows left it (a delete): a check
    whose value no row carries any more is put back on an empty item, so the filter
    stays and shows nothing, rather than silently lifting and showing everything. A
    folder change leaves it false -- there a value not in the new set should go.

    EXCEPT A FOLDER THAT IS GONE (relocateFolderChecks). A Folders check on a folder
    Winnow renamed or moved follows it to the new path; one on a folder it trashed is
    dropped. Kept on an empty item, the trashed folder stayed in the Folders category,
    checked, with nothing in it. The state stays in itemStates when dropped, so the
    caller still sees there were checks and re-filters (restoreFiltersAfterFolderChange).
*/
{
    if (G::isLogger || G::isFlowLogger) G::log("Filters::restore");
    uncheckAllFilters();

    QSet<int> droppedStates;
    for (int i = 0; i < itemStates.size(); ++i) {
        ItemState &st = itemStates[i];
        if (st.category != catFolder) continue;
        const QString value = FolderTree::normalize(st.value);
        for (const auto &r : std::as_const(folderRelocations)) {
            if (!FolderTree::isAtOrUnder(value, r.first)) continue;
            if (r.second.isEmpty()) droppedStates.insert(i);
            else st.value = r.second + value.mid(r.first.size());
            break;
        }
    }
    folderRelocations.clear();

    /*  Keyed the same way save() keys, which is the whole point: {top-level category,
        filter value}. Built once rather than searched per state. */
    QHash<QString, QHash<QString, QTreeWidgetItem *>> byCategoryAndValue;
    QTreeWidgetItemIterator it(this);
    while (*it) {
        QTreeWidgetItem *item = *it;
        ++it;
        if (!isFilterItem(item)) continue;
        QTreeWidgetItem *root = categoryOf(item);
        byCategoryAndValue[root->data(0, CategoryNameRole).toString()]
            .insert(itemMapKey(root, item), item);
    }

    // restore checked items
    for (int i = 0; i < itemStates.size(); ++i) {
        if (droppedStates.contains(i)) continue;
        const ItemState &state = itemStates.at(i);
        QTreeWidgetItem *item =
            byCategoryAndValue.value(state.category).value(state.value, nullptr);
        /*  A state with no matching item is normal rather than an error: the value is
            simply not in this folder, or the keyword was re-parented and its path
            changed, in which case dropping the filter is correct. */
        if (!item && keepMissing) item = emptyItemFor(state);
        if (!item) continue;
        item->setCheckState(0, state.state);
        styleFilterItem(item);
    }
    // the nodes save() found open, where they still exist (see save)
    for (const auto &key : std::as_const(expandedStates)) {
        QTreeWidgetItem *item = byCategoryAndValue.value(key.first).value(key.second);
        if (item && !item->isExpanded()) item->setExpanded(true);
    }
    expandedStates.clear();
    /*  ONLY IF IT DIFFERS, AND THE PLACEHOLDER WHEN NOTHING WAS SEARCHED. save() stores
        an unsearched row as "", and writing that back replaced the "Enter search query"
        placeholder with an empty row -- an EDIT of the search text, which ran a search
        and two whole-proxy filterChanges (~600 ms at 148,567 rows) on every restore, a
        folder add/remove's as well as the Library's at start. */
    /*  THE SEARCH ROW'S CHECK GOES BACK EXPLICITLY, and BEFORE its text. The item loop
        above cannot restore it: the row is keyed on its text, which uncheckAllFilters has
        just reset to the placeholder, so a saved "insect" never matches -- and
        setSearchNewFolder left the row Checked. A search the user had unchecked came back
        checked on every rebuild (a version deleted, a file inserted), and the grid
        emptied to whatever the old search matched. Set first, so the setText below runs
        a search but no filterChange when the row is unchecked. */
    if (searchTrue->checkState(0) != searchCheckState)
        searchTrue->setCheckState(0, searchCheckState);
    const QString wantSearch = searchText.isEmpty() ? enterSearchString : searchText;
    if (searchTrue->text(0) != wantSearch) searchTrue->setText(0, wantSearch);
    // the mode goes back with the checks it combines; the caller re-applies both
    if (keywords) keywords->setData(0, MatchAllRole, savedKeywordsMatchAll);
    updateKeywordModeLabel();
    /*  The title bar's "filtering" color follows the checks just restored -- a filter
        history step (MW::stepFilterHistory) can land on an unfiltered state. */
    notifyFilteringState();
    // emit filterChange("Filters::restore");
}

void Filters::relocateFolderChecks(const QString &from, const QString &to)
{
/*
    Queued for the next restore() rather than applied to itemStates now: the caller's
    applyModelChange saves the checks (save() replaces itemStates) after this call.
*/
    const QString f = FolderTree::normalize(from);
    if (f.isEmpty()) return;
    folderRelocations.append({f, to.isEmpty() ? QString() : FolderTree::normalize(to)});
}

void Filters::holdPaint(bool hold, const QString &src)
{
/*
    A REBUILD OF THE SAME SET BLANKED THE PANEL. BuildFilters::rebuild -> Filters::reset
    removes every value row and greys the headers (clearAll), and the tree stays that way
    until the worker's build lands and MW::restoreFiltersAfterFolderChange puts the checks
    and the expansion back -- a visible flash on every delete. MW::applyModelChange and
    MW::updateAllFilters hold from before the rebuild until that restore, so the old tree
    stays on screen and is replaced by the finished one at once.

    A SNAPSHOT LAID OVER THE TREE, NOT setUpdatesEnabled(false). The first cut froze
    painting, and the panel still went blank for about half a second: a widget with
    updates off is skipped when the window repaints around it (the grid after a delete,
    the progress dialog closing), so its parent's background showed through. The
    snapshot is an ordinary widget that paints like any other. It is a sibling in
    FilterPanel, outside its layout, and it takes no clicks (a QLabel ignores them, and
    the tree is disabled while it builds anyway).

    THE SCROLL POSITION GOES BACK TOO: emptying the tree clamps the scroll bar to the
    top, which would make the panel jump on release.

    A FALLBACK RELEASE, because the restore is not guaranteed: a build that is aborted
    emits no finishedBuildFilters, and a snapshot left up would look like a hang.
*/
    if (G::isLogger) G::log("Filters::holdPaint", (hold ? "hold " : "release ") + src);
    if (hold == paintHeld) return;
    paintHeld = hold;
    if (hold) {
        heldScroll = verticalScrollBar()->value();
        if (isVisible() && parentWidget()) {
            heldSnapshot = new QLabel(parentWidget());
            heldSnapshot->setPixmap(grab());
            heldSnapshot->setGeometry(geometry());
            heldSnapshot->show();
            heldSnapshot->raise();
        }
        const quint64 seq = ++holdSeq;
        QTimer::singleShot(3000, this, [this, seq] {
            if (paintHeld && holdSeq == seq) holdPaint(false, "Filters::holdPaint timeout");
        });
        return;
    }
    executeDelayedItemsLayout();        // the scroll range must cover the rebuilt rows
    verticalScrollBar()->setValue(heldScroll);
    if (heldSnapshot) heldSnapshot->deleteLater();
    heldSnapshot.clear();
}

QTreeWidgetItem *Filters::emptyItemFor(const ItemState &state)
{
/*
    See restore(keepMissing). Adds a zero-count item for a saved check to its category,
    through the same builder the rows' values go through, and returns it. Only the
    categories the build fills from the rows: the others (Search, Collections, Queries,
    Places) do not lose items when rows go.
*/
    QTreeWidgetItem *category = nullptr;
    for (QTreeWidgetItem *cat : categoryHeaders()) {
        if (cat->data(0, CategoryNameRole).toString() == state.category) {
            category = cat;
            break;
        }
    }
    if (!category || state.value.isEmpty()) return nullptr;
    const QList<QTreeWidgetItem *> rowCats {
        picks, ratings, labels, types, folders, years, months, days, models, lenses,
        focalLengths, isos, titles, keywords, creators, gps, availability, compare,
        bursts
    };
    if (!rowCats.contains(category) && !sessionCats.contains(category)) return nullptr;

    addCategoryItems({{state.value, 0}}, category);
    for (QTreeWidgetItem *item : itemsInCategory(category))
        if (itemMapKey(category, item) == state.value) return item;
    return nullptr;
}

void Filters::reportSaved()
{
    for (const auto& state : itemStates) {
        qDebug().noquote() << state.category.leftJustified(15)
                           << state.value;
    }

}

void Filters::checkItem(QTreeWidgetItem *par, QString itemName, Qt::CheckState state)
{
/*
    Iterates the category to find the item and sets the item checkbox to state (true or false)
*/
    if (G::isLogger) G::log("Filters::checkItem");
    if (debugFilters)
        qDebug() << "Filters::checkItem"
                 << "parent =" << par->text(0)
                 << "itemName =" << itemName
                 << "state =" << state
                    ;
    for (int i = 0; i < par->childCount(); i++) {
        QTreeWidgetItem *item = par->child(i);
        if (item->data(0, Qt::DisplayRole).toString() == itemName) {
            item->setCheckState(0, state);
            styleFilterItem(item);
            emit filterChange("Filters::checkItem");
        }
    }
}

void Filters::uncheckAllFilters()
{
/*
    Uncheck all the filter items
*/
    if (G::isLogger) G::log("Filters::uncheckAllFilters");
    if (debugFilters)
        qDebug() << "Filters::uncheckAllFilters"
                    ;
    QMutexLocker locker(&mutex);

    /* Nothing is checked any more, so there is nothing to range from. */
    rangeAnchorCategory = nullptr;
    rangeAnchorItem.clear();

    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (isFilterItem(*it)) {
            (*it)->setCheckState(0, Qt::Unchecked);
            (*it)->setData(0, InheritedExclusionRole, QVariant());
            /* Clears the strikethrough an exclusion left behind: unchecking the box is
               not enough, because exclusion is drawn on the FONT as well. */
            styleFilterItem(*it);
            (*it)->setData(2, Qt::EditRole, "");
            setAvailExcluded(*it, false);
            (*it)->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
            (*it)->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        }
        else {
            (*it)->setForeground(0, QBrush(G::textColor));
        }
        ++it;
    }
    setSearchNewFolder();
    locker.unlock();
    notifyFilteringState();
}

//void Filters::uncheckTypesFilters()  // not used
//{
///*
//    Uncheck types.  This is required when raw + jpg are either combined or not combined.
//*/
//    if (G::isLogger) G::log("Filters::uncheckTypesFilters");
//    if (debugFilters)
//        qDebug() << "Filters::uncheckTypesFilters"
//                    ;
//    QTreeWidgetItemIterator it(this);
//    while (*it) {
//        if ((*it)->parent() == types) {
//            (*it)->setCheckState(0, Qt::Unchecked);
//            (*it)->setData(2, Qt::EditRole, "");
//            (*it)->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
//            (*it)->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
//        }
//        ++it;
//    }
//}

void Filters::expandAllFilters()
{
    if (G::isLogger) G::log("Filters::expandAllFilters");
    if (debugFilters)
        qDebug() << "Filters::expandAllFilters"
                    ;
    expandAll();
    syncHeaderIcons();
}

void Filters::collapseAllFilters()
{
    if (G::isLogger) G::log("Filters::collapseAllFilters");
    if (debugFilters)
        qDebug() << "Filters::collapseAllFilters"
                    ;
    collapseAll();
    syncHeaderIcons();
}

void Filters::expandCheckedFilters()
{
/*
    Collapse every category, then open only the ones holding a check, so the panel shows
    what is filtering and nothing else. Either check state counts: an exclusion
    (PartiallyChecked) filters just as an inclusion does (see isAnyFilterBut). Every
    ancestor of a checked item is opened -- its group header and, for a nested keyword,
    each branch above it -- so the check itself is on screen. The search row counts only
    when it holds text, as in isAnyFilterBut.
*/
    if (G::isLogger) G::log("Filters::expandCheckedFilters");
    collapseAll();
    QTreeWidgetItemIterator it(this);
    while (*it) {
        QTreeWidgetItem *item = *it;
        bool on = isFilterItem(item) && item->checkState(0) != Qt::Unchecked;
        if (item == searchTrue && item->text(0) == enterSearchString) on = false;
        if (on)
            for (QTreeWidgetItem *p = item->parent(); p; p = p->parent()) p->setExpanded(true);
        ++it;
    }
    syncHeaderIcons();
}

void Filters::focusKeywordsCategory()
{
    if (G::isLogger) G::log("Filters::focusKeywordsCategory");
    if (!keywords) return;
    collapseAll();
    for (QTreeWidgetItem *p = keywords; p; p = p->parent()) p->setExpanded(true);
    syncHeaderIcons();
    scrollToItem(keywords, QAbstractItemView::PositionAtTop);
}

void Filters::collapseAllFiltersExceptSearch()
{
    if (G::isLogger) G::log("Filters::collapseAllFiltersExceptSearch");
    collapse(indexFromItem(picks));
    collapse(indexFromItem(ratings));
    collapse(indexFromItem(labels));
    collapse(indexFromItem(types));
    collapse(indexFromItem(folders));
    collapse(indexFromItem(recents));
    collapse(indexFromItem(years));
    collapse(indexFromItem(months));
    collapse(indexFromItem(days));
    collapse(indexFromItem(models));
    collapse(indexFromItem(lenses));
    collapse(indexFromItem(focalLengths));
    collapse(indexFromItem(isos));
    collapse(indexFromItem(titles));
    collapse(indexFromItem(keywords));
    collapse(indexFromItem(creators));
    collapse(indexFromItem(gps));
    collapse(indexFromItem(availability));
    // collapse(indexFromItem(missingThumbs));
    collapse(indexFromItem(compare));
    collapse(indexFromItem(bursts));
    for (QTreeWidgetItem *cat : std::as_const(sessionCats)) collapse(indexFromItem(cat));
    syncHeaderIcons();
}

void Filters::toggleExpansion()
{
    if (G::isLogger) G::log("Filters::toggleExpansion");
    if (debugFilters)
        qDebug() << "Filters::toggleExpansion"
                    ;
    bool isExpanded = false;

    QMutexLocker locker(&mutex);

    // any header open -- a group or a category
    QList<QTreeWidgetItem *> headers = categoryHeaders();
    if (grouped) for (const Group &g : std::as_const(groups)) headers << g.item;
    for (QTreeWidgetItem *h : std::as_const(headers)) {
        if (h->isExpanded()) {
            isExpanded = true;
            break;
        }
    }
    if (isExpanded) collapseAll();
    else expandAll();
    syncHeaderIcons();
//    qDebug() << "Filters::toggleExpansion" << "isExpanded =" << isExpanded;
}

//void Filters::updateCategoryItems(QStringList itemList, QTreeWidgetItem *category)
//{
///*
//    All the unique values for a category are collected into a QList object in
//    BuildFilters. The list is passed here, where unique values are extracted and added to
//    the category. For example, there could be multiple file types in the folder like JPG
//    and NEF. A QMap object is used so the items can be sorted by key in the same order as
//    the tableView. This function should only be used for dynamic categories - see
//    createDynamicFilters;

//    If a category item was just checked (cjf) then it is ignored, as the user may want
//    to check another item in the same category.
//*/
//    if (G::isLogger || G::isFlowLogger) G::log("Filters::updateCategoryItems", category->text(0));
//    if (debugFilters)
//        qDebug() << "Filters::updateCategoryItems"
//                 << "category =" << category->text(0)
//                    ;
//    if (catItemJustClicked == category) return;
//    if (itemList.size() < 2) return;
////    itemList.sort();

//    // iterate existing category items in filters
//    if (category->childCount()) {
//        for (int i = category->childCount() - 1; i >= 0 ; i--) {
//            QString s = category->child(i)->text(0);
//            // remove from unique itemList
//            if (itemList.contains(s)) {
//                itemList.remove(itemList.indexOf(s));
//            }
//            // remove from filter tree unless checked item
//            else {
//                if (category->child(i)->checkState(0) == Qt::Unchecked) {
//                    category->removeChild(category->child(i));
//                }
//            }
//        }
//    }

//    // add all remaining items in unique itemList to filter tree
//    QTreeWidgetItem *item;
//    for (int i = 0; i < itemList.count(); i++) {
//        QString s = itemList.at(i);
//        item = new QTreeWidgetItem(category);
//        item->setText(0, s);
//        item->setCheckState(0, Qt::Unchecked);
//        item->setData(1, Qt::EditRole, s);
//    }

//    // sort the result
//    category->sortChildren(0, Qt::AscendingOrder);
//}

void Filters::updateSearchCategoryCount(QMap<QString, int> itemMap, bool isFiltered)
{
/*
    Updates search category unfiltered counts.  The search items, "Search text" and
    "No match" are predefined and not dynamically added by BuildFilters::appendUniqueItems.
*/
    int col;
    if (isFiltered) col = 2;
    else col = 3;

    if (G::isLogger) G::log("Filters::updateSearchCategoryCount");

    if (itemMap.contains("true"))
        searchTrue->setData(col, Qt::EditRole, itemMap["true"]);
    else
        searchTrue->setData(col, Qt::EditRole, 0);

    if (itemMap.contains("false"))
        searchFalse->setData(col, Qt::EditRole, itemMap["false"]);
    else
        searchFalse->setData(col, Qt::EditRole, 0);
}

void Filters::updateKeywordItems(const QMap<QString, int> &pathCounts,
                                 QTreeWidgetItem *category)
{
/*
    Refresh the Keywords tree after a keyword edit: rebuild it and put the user's state
    back.

    REBUILT RATHER THAN PATCHED IN PLACE, which is the opposite of what
    updateCategoryItems does for the flat categories. Patching a tree means removing a
    node whose children may still be wanted, re-parenting what is left, and pruning
    branches that have become empty -- three chances to leave the tree malformed, on a
    path that runs after every keyword edit. The vocabulary is a few thousand nodes, not a
    few hundred thousand rows, so rebuilding it is cheap and cannot go half-done.

    WHAT MUST SURVIVE THE REBUILD is what the user set: the check state, and the EXPANSION
    state. Losing the second would collapse the whole tree every time a keyword was added
    to an image, which is the kind of thing that makes a panel feel broken even though
    nothing is wrong. Both are keyed on the PATH, so a node that still exists gets its
    state back and a node that has genuinely gone does not.
*/
    if (G::isLogger) G::log("Filters::updateKeywordItems");

    /*  NOTHING IS DEMOLISHED DURING A TEARDOWN. The children are deleted below and
        remade by addKeywordItems, which ABORTS on G::stop -- so a latch landing between
        the two leaves the category permanently EMPTY: no keywords, the header greyed by
        setEachCatTextColor's childCount() == 0 test, and nothing to repair it until some
        later rebuild happens to run. That is exactly the window MW::filterChange warns
        about ("a transient teardown latch that MW::stop sets and clears around EVERY
        folder change ... a big catalog scope widens it further"), and a keyword edit is
        one of the things most likely to be in it, because the edit path pumps the event
        loop to keep its progress popup alive.

        LEAVING THE OLD TREE IS THE RIGHT FAILURE. It is momentarily stale, which is
        recoverable and self-correcting -- the next rebuild replaces it -- where an empty
        category is neither. */
    if (G::stop) return;

    QHash<QString, Qt::CheckState> stateByPath;
    QHash<QString, bool> expandedByPath;
    /*  "No keywords" has no path to key on, so its check travels on its own -- losing
        it would drop the filter the moment a keyword was added to a shown image. */
    Qt::CheckState noKeywordsState = Qt::Unchecked;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        if (isNoKeywordsItem(item)) { noKeywordsState = item->checkState(0); continue; }
        const QString path = item->data(1, Qt::EditRole).toString();
        if (path.isEmpty()) continue;
        if (item->checkState(0) != Qt::Unchecked)
            stateByPath.insert(keywordFold(path), item->checkState(0));
        if (item->isExpanded()) expandedByPath.insert(keywordFold(path), true);
    }

    {
        QMutexLocker locker(&mutex);
        qDeleteAll(category->takeChildren());
    }

    addKeywordItems(pathCounts, category);

    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        if (isNoKeywordsItem(item)) {
            if (noKeywordsState != Qt::Unchecked) {
                item->setCheckState(0, noKeywordsState);
                styleFilterItem(item);
            }
            continue;
        }
        const QString fold = keywordFold(item->data(1, Qt::EditRole).toString());
        const auto it = stateByPath.constFind(fold);
        if (it != stateByPath.constEnd()) {
            item->setCheckState(0, it.value());
            styleFilterItem(item);
        }
        if (expandedByPath.value(fold, false)) item->setExpanded(true);
    }
}

void Filters::addFolderItems(const QMap<QString, int> &folderCounts,
                             QTreeWidgetItem *category)
{
/*
    Build the Folders category as a TREE from per-folder counts.

    THE LABEL IS THE NAME AND THE VALUE IS THE PATH, as for keywords: the predicate
    compares data(1) against G::FolderPathsAllColumn, which holds each row's folder and
    every folder above it, so checking "2020-2029" matches every image beneath it.

    THE SHAPE COMES FROM FolderTree::hierarchy, the rules LibTree also uses: top-level
    rows are the anchors (setFolderAnchors), folders between an anchor and the folders
    that hold images are synthesised, and siblings sort naturally. A node's count is the
    total BENEATH it -- exact, because an image is in exactly one folder.

    COMPOSES WITH A SECOND CALL rather than building the tree twice: nodes already here
    are found by path and kept, which is what addCategoryItems' duplicate pass does for
    the flat categories.
*/
    QMutexLocker locker(&mutex);

    QHash<QString, QTreeWidgetItem *> byPath;
    for (QTreeWidgetItem *existing : itemsInCategory(category)) {
        const QString path = existing->data(1, Qt::EditRole).toString();
        if (!path.isEmpty()) byPath.insert(path, existing);
    }

    /*  THE EMPTY FOLDERS MADE IN THE LIBRARY (addEmptyFolder, remembered across
        sessions by EmptyFolders) hold no images, so no count names them: they are added
        at zero while they are on disk. One on an unplugged drive is skipped, not
        forgotten, so it is back when the drive is. */
    QMap<QString, int> withEmpty;
    const QMap<QString, int> *counts = &folderCounts;
    if (!emptyFolders.isEmpty() && G::scope == G::Scope::Catalog) {
        withEmpty = folderCounts;
        for (const QString &e : std::as_const(emptyFolders))
            if (!withEmpty.contains(e) && QFileInfo(e).isDir()) withEmpty.insert(e, 0);
        counts = &withEmpty;
    }

    const QMap<QString, int> totals = FolderTree::expandCounts(*counts);
    const QVector<FolderTree::Node> nodes =
        FolderTree::hierarchy(counts->keys(), folderAnchors);

    /*  DRIVES ABOVE THE ANCHORS (setFolderDrives). Each top-level node is filed under
        the drive its path names, except one that IS a drive's root -- a whole drive
        catalogued -- which is the drive's row already and gets no second level. Drive
        rows are found again by root on a second call, as the folders are by path. */
    QHash<QString, QTreeWidgetItem *> driveByRoot;
    QHash<QString, QString> driveOf;                        // anchor path -> root
    QSet<QTreeWidgetItem *> created;
    QList<QTreeWidgetItem *> attachOrder;               // attached parents, first seen
    QHash<QTreeWidgetItem *, QList<QTreeWidgetItem *>> pending;
    if (folderDrives) {
        for (int i = 0; i < category->childCount(); ++i) {
            QTreeWidgetItem *d = category->child(i);
            if (isDriveItem(d)) driveByRoot.insert(d->data(0, DriveRole).toString(), d);
        }
        QSet<QString> rootSet;
        for (const FolderTree::Node &n : nodes) {
            if (!n.parent.isEmpty()) continue;
            const QString root = driveRootOf(n.path);
            if (root.isEmpty() || root == n.path) continue;
            driveOf.insert(n.path, root);
            rootSet.insert(root);
        }
        /* The boot drive first, then the others by name. */
        QStringList roots(rootSet.begin(), rootSet.end());
        QHash<QString, QString> labels;
        for (const QString &r : roots) labels.insert(r, driveLabel(r));
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::sort(roots.begin(), roots.end(), [&](const QString &a, const QString &b) {
            if ((a == "/") != (b == "/")) return a == "/";
            return collator.compare(labels.value(a), labels.value(b)) < 0;
        });
        for (const QString &root : roots) {
            QTreeWidgetItem *d = driveByRoot.value(root);
            if (!d) {
                d = new QTreeWidgetItem();
                if (!pending.contains(category)) attachOrder << category;
                pending[category] << d;
                created.insert(d);
                driveByRoot.insert(root, d);
                d->setText(0, labels.value(root));
                d->setData(0, DriveRole, root);
                d->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
                d->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
                applyItemStyle(d);
            }
            // the tooltip is refreshOffline's: it says whether the drive is there
        }
    }

    /*  BUILT DETACHED, ATTACHED ONCE PER PARENT. Created attached, every node cost an
        insertChild (begin/endInsertRows) and each of its setters a dataChanged through
        the tree model -- ~50,000 signals for the 8,400 folders of a 148,567-image
        Library, most of the 542 ms applyOps in the second post-load stall (sampled). An
        item not yet in a tree emits nothing. So a node whose parent is ALSO new is built
        under it, and the nodes whose parent is already attached (the category, or a
        kept node) are collected and handed to that parent in one addChildren. Order is
        unchanged: nodes arrive parent first with siblings in order, and addChildren
        appends in list order. */
    for (const FolderTree::Node &n : nodes) {
        if (G::stop) break;                                 // attach what was built
        if (byPath.contains(n.path)) continue;
        QTreeWidgetItem *parent = n.parent.isEmpty()
                                      ? driveByRoot.value(driveOf.value(n.path), category)
                                      : byPath.value(n.parent, category);
        const bool parentIsNew = created.contains(parent);
        QTreeWidgetItem *node = parentIsNew ? new FolderItem(parent)
                                            : new FolderItem();
        if (!parentIsNew) {
            if (!pending.contains(parent)) attachOrder << parent;
            pending[parent] << node;
        }
        created.insert(node);
        /* A whole drive catalogued is the drive's row: named as the drive is. */
        const bool isDrive = folderDrives && n.parent.isEmpty()
                             && driveRootOf(n.path) == n.path;
        node->setText(0, isDrive ? driveLabel(n.path) : n.label);
        node->setData(1, Qt::EditRole, n.path);
        node->setCheckState(0, Qt::Unchecked);
        const int count = totals.value(n.path, 0);
        node->setData(2, Qt::EditRole, count);
        node->setData(3, Qt::EditRole, count);
        node->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        node->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        // no stored tooltip: FolderItem::data makes it (path + click table) on hover
        applyItemStyle(node);       // never a header, and may not have a parent yet
        byPath.insert(n.path, node);
    }
    for (QTreeWidgetItem *parent : attachOrder) parent->addChildren(pending.value(parent));
    /*  A drive counts what its folders do -- summed once they are all attached, so a
        second call does not add its folders on top of the first's. Open, so the folders
        (the rows that filter) are what the category shows. */
    refreshDriveCounts();
    refreshOffline();
    for (QTreeWidgetItem *d : std::as_const(driveByRoot)) d->setExpanded(true);
}

void Filters::addEmptyFolder(const QString &path)
{
/*
    See the header. The node goes in where a rebuild would put it -- under its parent,
    in the natural order FolderTree::hierarchy sorts siblings in -- so the tree does not
    reshuffle at the next build. The parent is opened and the new row scrolled to, so
    the user sees where to drop.
*/
    if (G::isLogger) G::log("Filters::addEmptyFolder", path);
    const QString p = FolderTree::normalize(path);
    if (p.isEmpty() || !folders) return;
    emptyFolders.insert(p);
    QTreeWidgetItem *node = emptyFolderNode(p);
    if (!node) return;
    for (QTreeWidgetItem *up = node->parent(); up && up != folders; up = up->parent())
        up->setExpanded(true);
    if (!folders->isExpanded()) folders->setExpanded(true);
    scrollToItem(node);
}

void Filters::setEmptyFolders(const QStringList &paths)
{
    for (const QString &p : paths) {
        const QString n = FolderTree::normalize(p);
        if (!n.isEmpty()) emptyFolders.insert(n);
    }
}

void Filters::forgetEmptyFolder(const QString &path)
{
    if (G::isLogger) G::log("Filters::forgetEmptyFolder", path);
    const QString p = FolderTree::normalize(path);
    if (p.isEmpty()) return;
    emptyFolders.remove(p);
    removeEmptyFolderNode(p);
}

void Filters::relocateEmptyFolders(const QString &from, const QString &to)
{
/*
    Each one at or under from is re-pathed in the set, its old node removed when it is
    still an empty leaf, and a node made at the new path. A rebuild that follows the
    move builds the same thing from the set.
*/
    const QString f = FolderTree::normalize(from);
    const QString t = FolderTree::normalize(to);
    if (f.isEmpty() || t.isEmpty() || emptyFolders.isEmpty()) return;
    QStringList moved;
    for (const QString &e : std::as_const(emptyFolders))
        if (FolderTree::isAtOrUnder(e, f)) moved << e;
    for (const QString &e : std::as_const(moved)) {
        emptyFolders.remove(e);
        removeEmptyFolderNode(e);
        const QString n = t + e.mid(f.size());
        emptyFolders.insert(n);
        if (folders) emptyFolderNode(n);
    }
}

QTreeWidgetItem *Filters::emptyFolderNode(const QString &p)
{
    QTreeWidgetItem *parent = nullptr;
    const QString up = FolderTree::parentOf(p);
    for (QTreeWidgetItem *item : itemsInCategory(folders)) {
        const QString ip = item->data(1, Qt::EditRole).toString();
        if (ip == p) return item;
        if (ip == up) parent = item;
    }

    if (!parent) {
        /*  No parent row (a folder between an anchor and this one that is not in the
            tree): addFolderItems composes with the tree and makes the missing ones. */
        addFolderItems(QMap<QString, int>{{p, 0}}, folders);
        for (QTreeWidgetItem *item : itemsInCategory(folders))
            if (item->data(1, Qt::EditRole).toString() == p) return item;
        return nullptr;
    }

    QMutexLocker locker(&mutex);
    QTreeWidgetItem *node = new FolderItem();
    node->setText(0, FolderTree::leafOf(p));
    node->setData(1, Qt::EditRole, p);
    node->setCheckState(0, Qt::Unchecked);
    node->setData(2, Qt::EditRole, 0);
    node->setData(3, Qt::EditRole, 0);
    node->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    node->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
    applyItemStyle(node);

    // the order FolderTree::hierarchy gives siblings
    QCollator collator;
    if (collator.locale().language() == QLocale::C) collator.setLocale(QLocale::English);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    int at = 0;
    while (at < parent->childCount()
           && collator.compare(parent->child(at)->text(0), node->text(0)) <= 0)
        ++at;
    parent->insertChild(at, node);
    return node;
}

void Filters::removeEmptyFolderNode(const QString &p)
{
    if (!folders) return;
    for (QTreeWidgetItem *item : itemsInCategory(folders)) {
        if (item->data(1, Qt::EditRole).toString() != p) continue;
        if (item->childCount() || item->data(3, Qt::EditRole).toInt() > 0) return;
        QMutexLocker locker(&mutex);
        if (QTreeWidgetItem *parent = item->parent()) parent->removeChild(item);
        delete item;
        return;
    }
}

void Filters::refreshOffline()
{
/*
    The drive rows of Folders, marked offline when their drive is not mounted, so an
    unplugged drive is told apart at a glance -- the blue LibTree uses, not disabled
    grey: the row still filters, and its images are still browsable from the index.

    A drive row is either a DriveRole row (folders beneath it) or, when a whole drive is
    catalogued, the drive's own folder row (addFolderItems: "named as the drive is").
    Both are top-level children of Folders. One mount snapshot for all of them.
*/
    if (!folders) return;
    const MountSnapshot mounts = MountSnapshot::take();
    for (int i = 0; i < folders->childCount(); ++i) {
        QTreeWidgetItem *d = folders->child(i);
        const QString root = isDriveItem(d) ? d->data(0, DriveRole).toString()
                                            : d->data(1, Qt::EditRole).toString();
        if (root.isEmpty()) continue;
        /*  A CLOUD DRIVE is a folder on the boot drive: never offline, nothing to mount. */
        const CloudRoots::Root cloud = CloudRoots::rootOf(root);
        if (cloud.path == root) {
            if (isDriveItem(d))
                d->setToolTip(0, QString("%1\n\nA cloud drive (%2). Click to include "
                                         "every folder in it. Opt+click to exclude them.")
                                     .arg(QDir::toNativeSeparators(root), cloud.provider));
            continue;
        }
        if (FolderTree::volumeRootOf(root) != root) continue;
        /*  NOT QStorageInfo(root): for an unplugged /Volumes/Yukon that answers for "/"
            and reads as mounted. See MountSnapshot::rootOf. */
        const bool offline = !mounts.isPathMounted(root);
        /*  An unplugged drive stays selectable: its images are browsable from the index
            (thumbnails, metadata, search). The tooltip says so rather than greying a row
            the user can still use. A whole-drive folder row's tooltip is FolderItem's,
            which reads OfflineRole. */
        if (isDriveItem(d))
            d->setToolTip(0, QString("%1%2\n\nClick to include every folder on this "
                                     "drive. Opt+click to exclude them.")
                                 .arg(QDir::toNativeSeparators(root),
                                      offline ? QString("  (offline: not connected -- "
                                                        "browse its thumbnails; connect "
                                                        "it to open or edit them)")
                                              : QString()));
        if (d->data(0, OfflineRole).toBool() == offline) continue;
        d->setData(0, OfflineRole, offline ? QVariant(true) : QVariant());
        //  said in words too, not only in color: "Yukon (offline)"
        d->setText(0, offline ? driveLabel(root) + tr(" (offline)") : driveLabel(root));
        applyItemStyle(d);
    }
}

void Filters::refreshDriveCounts()
{
/*
    Each drive row's counts: the sums of its folders'. A drive row is not a filter item
    (itemsInCategory walks through it), so no count update ever reaches it -- this is
    called after each one that touches Folders, as refreshTypeGroups is for File types.
    Exact, because an image is in exactly one folder. Takes no lock.
*/
    if (!folders) return;
    for (int i = 0; i < folders->childCount(); ++i) {
        QTreeWidgetItem *d = folders->child(i);
        if (!isDriveItem(d)) continue;
        bool allExcluded = false;
        const int avail = sumChildAvail(d, &allExcluded);
        int all = 0;
        for (int j = 0; j < d->childCount(); ++j)
            all += d->child(j)->data(3, Qt::EditRole).toInt();
        d->setData(2, Qt::EditRole, avail);
        d->setData(3, Qt::EditRole, all);
        setAvailExcluded(d, allExcluded);
    }
}

bool Filters::isEffectivelyExcluded(const QTreeWidgetItem *item,
                                    const QTreeWidgetItem *category) const
{
/*
    Excluded itself, or beneath an excluded item: an exclusion matches its descendants
    too (G::FolderPathsAllColumn and G::KeywordsAllColumn hold every ancestor), so
    nothing below one is available either.
*/
    for (const QTreeWidgetItem *up = item; up && up != category; up = up->parent())
        if (!isDriveItem(up) && up->checkState(0) == Qt::PartiallyChecked) return true;
    return false;
}

void Filters::setAvailExcluded(QTreeWidgetItem *item, bool excluded)
{
    /*  Cleared rather than set to the text color, so a row that stops being excluded
        goes back to whatever the palette draws. */
    item->setData(2, AvailExcludedRole, excluded ? QVariant(true) : QVariant());
    item->setData(2, Qt::ForegroundRole,
                  excluded ? QVariant(QBrush(G::disabledColor)) : QVariant());
}

int Filters::sumChildAvail(QTreeWidgetItem *parent, bool *allExcluded) const
{
/*
    A parent row's Avail from its children's. Children showing an excluded count are left
    out -- they are not available -- unless the parent is itself excluded or EVERY child
    is, in which case the parent shows what the exclusions remove (greyed, *allExcluded).
*/
    int avail = 0, removed = 0, nExcluded = 0;
    const int n = parent->childCount();
    for (int i = 0; i < n; ++i) {
        const QTreeWidgetItem *c = parent->child(i);
        const int v = c->data(2, Qt::EditRole).toInt();
        if (c->data(2, AvailExcludedRole).toBool()) { removed += v; ++nExcluded; }
        else avail += v;
    }
    const bool excluded = parent->checkState(0) == Qt::PartiallyChecked
                          || (n > 0 && nExcluded == n);
    if (allExcluded) *allExcluded = excluded;
    return excluded ? removed : avail;
}

QString Filters::driveRootOf(const QString &path)
{
    const CloudRoots::Root cloud = CloudRoots::rootOf(path);
    return cloud.path.isEmpty() ? FolderTree::volumeRootOf(path) : cloud.path;
}

QString Filters::driveLabel(const QString &root) const
{
    /*  A cloud drive is named as the Folders panel names it ("iCloud Drive"). */
    const CloudRoots::Root cloud = CloudRoots::rootOf(root);
    if (!cloud.path.isEmpty() && cloud.path == root) return cloud.name;

/*
    What the drive calls itself ("Macintosh HD", "Yukon"), when it is mounted and says;
    otherwise the last part of its root, which for an ejected /Volumes/Yukon is the same
    name. Windows adds the letter, as Explorer does: "Photos (D:)".
*/
    const QStorageInfo si(root);
    QString name;
    if (si.isValid() && si.isReady()) name = si.displayName();
#if defined(Q_OS_WIN)
    if (root.size() == 3 && root.at(1) == ':') {
        const QString letter = root.left(2);
        return name.isEmpty() || name == letter || name == root
                   ? letter : QString("%1 (%2)").arg(name, letter);
    }
#endif
    if (name.isEmpty() || name == root) name = FolderTree::leafOf(root);
    if (name == "/") name = "System drive";        // a root with no volume name (Linux)
    return name;
}

void Filters::folderFilterState(QStringList &includes, QStringList &excludes) const
{
    includes.clear();
    excludes.clear();
    for (QTreeWidgetItem *item : itemsInCategory(folders)) {
        const Qt::CheckState st = item->checkState(0);
        if (st == Qt::Unchecked) continue;
        const QString path = item->data(1, Qt::EditRole).toString();
        (st == Qt::Checked ? includes : excludes) << path;
    }
}

bool Filters::setFolderFilter(const QStringList &includes, const QStringList &excludes,
                              QStringList *missing)
{
/*
    What a LibTree click becomes. ONE filterChange for the whole state, not one per item:
    each emission refilters the proxy and recounts every category, and a click that
    includes one folder and excludes six would otherwise do that seven times.

    A CHECKED FOLDER IS MADE VISIBLE -- the category and the folder's ancestors are
    expanded -- because a filter applied where the user cannot see it is indistinguishable
    from a panel that did nothing. Only the Folders category is expanded; the others stay
    as the user left them.
*/
    if (G::isLogger) G::log("Filters::setFolderFilter");
    if (!filtersBuilt) return false;

    const QSet<QString> inc(includes.begin(), includes.end());
    const QSet<QString> exc(excludes.begin(), excludes.end());
    QSet<QString> found;
    bool changed = false;
    for (QTreeWidgetItem *item : itemsInCategory(folders)) {
        const QString path = item->data(1, Qt::EditRole).toString();
        const Qt::CheckState want = inc.contains(path) ? Qt::Checked
                                    : exc.contains(path) ? Qt::PartiallyChecked
                                                         : Qt::Unchecked;
        if (want != Qt::Unchecked) found.insert(path);
        if (item->checkState(0) == want) continue;
        item->setCheckState(0, want);
        styleFilterItem(item);
        changed = true;
        if (want == Qt::Checked) {
            for (QTreeWidgetItem *up = item->parent(); up; up = up->parent())
                if (!up->isExpanded()) up->setExpanded(true);
        }
    }
    if (missing) {
        missing->clear();
        for (const QString &p : includes) if (!found.contains(p)) *missing << p;
    }
    /*  A programmatic change, not a click still to be interpreted: see dataChanged,
        which sets this whenever a check state moves. */
    itemCheckStateHasChanged = false;
    if (changed) {
        activeCategory = folders;
        emit filterChange("Filters::setFolderFilter");
    }
    return true;
}

void Filters::toggleDriveFilter(QTreeWidgetItem *drive, bool exclude)
{
/*
    NOT A FILTER ON THE DRIVE'S ROOT. The boot drive's root is "/", which is in the
    ancestry of EVERY path -- "/Volumes/Yukon/..." included -- so including "/" would
    include every drive. The drive's folders are what is on it, and the catalog holds
    nothing on a drive outside them, so they are the exact filter.

    A TOGGLE: when every folder on the drive is already in that state the click clears
    them, the way a click on a checked folder clears it.
*/
    if (G::isLogger) G::log("Filters::toggleDriveFilter");
    if (!isDriveItem(drive)) return;
    QStringList inc, exc;
    folderFilterState(inc, exc);
    QStringList mine;
    for (int i = 0; i < drive->childCount(); ++i) {
        const QString p = drive->child(i)->data(1, Qt::EditRole).toString();
        if (!p.isEmpty()) mine << p;
    }
    if (mine.isEmpty()) return;
    QStringList &target = exclude ? exc : inc;
    bool all = true;
    for (const QString &p : mine) if (!target.contains(p)) { all = false; break; }
    /* Anything beneath the drive is cleared first, not just its folders, so the drive
       ends in the one state the click asked for rather than a mix. */
    auto onDrive = [&mine](const QString &p) {
        for (const QString &m : mine) if (FolderTree::isAtOrUnder(p, m)) return true;
        return false;
    };
    inc.erase(std::remove_if(inc.begin(), inc.end(), onDrive), inc.end());
    exc.erase(std::remove_if(exc.begin(), exc.end(), onDrive), exc.end());
    if (!all) target << mine;
    setFolderFilter(inc, exc);
}

void Filters::updateFolderItems(const QMap<QString, int> &folderCounts,
                                QTreeWidgetItem *category)
{
/*
    REBUILT, keeping what the user set -- the check state and the expansion, both keyed
    on the PATH -- for the reasons updateKeywordItems gives. A folder that has genuinely
    gone takes its state with it.
*/
    if (G::isLogger) G::log("Filters::updateFolderItems");
    if (G::stop) return;        // leave the old tree, as updateKeywordItems does

    QHash<QString, Qt::CheckState> stateByPath;
    QSet<QString> expanded;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const QString path = item->data(1, Qt::EditRole).toString();
        if (path.isEmpty()) continue;
        if (item->checkState(0) != Qt::Unchecked) stateByPath.insert(path, item->checkState(0));
        if (item->isExpanded()) expanded.insert(path);
    }

    {
        QMutexLocker locker(&mutex);
        qDeleteAll(category->takeChildren());
    }

    addFolderItems(folderCounts, category);

    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const QString path = item->data(1, Qt::EditRole).toString();
        const auto it = stateByPath.constFind(path);
        if (it != stateByPath.constEnd()) {
            item->setCheckState(0, it.value());
            styleFilterItem(item);
        }
        if (expanded.contains(path)) item->setExpanded(true);
    }
}

void Filters::addTypeItems(const QMap<QString, int> &itemMap, QTreeWidgetItem *category)
{
/*
    Build File types as Images and Videos nodes with the types beneath them.

    A TYPE IS A VIDEO when its extension is in videoFormats; everything else, including
    a combined raw+jpg ("JPG+ARW"), is an image. A node appears only when it has a type
    under it.

    THE NODE IS A FILTER ITEM like any other: its value is the list of its types (see
    refreshTypeGroups), and SortFilter::compileFilters, fillQuery and
    activeFiltersAsQuery expand it, so checking Images includes every image type and
    Opt+clicking Videos excludes every video. A node and its types never disagree:
    resolveTypeGroup clears whichever the latest click makes moot or contradicts, so
    checking MTS under a checked Videos narrows to MTS.

    Composes with a second call: types already here are kept, as addCategoryItems does.
*/
    QMutexLocker locker(&mutex);

    QHash<QString, QTreeWidgetItem *> groupById;
    QSet<QString> have;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        if (isTypeGroup(item)) groupById.insert(item->data(0, TypeGroupRole).toString(), item);
        else have.insert(item->text(0));
    }

    QHash<QString, QList<QTreeWidgetItem *>> newTypes;     // group id -> new type items
    for (auto it = itemMap.constBegin(); it != itemMap.constEnd(); ++it) {
        if (G::stop) return;
        const QString &key = it.key();
        if (have.contains(key) || key.startsWith(':')) continue;   // ':' = a node's key
        const QString ext = key.section('+', 0, 0).toLower();
        const QString id = videoFormats.contains(ext) ? "Videos" : "Images";
        QTreeWidgetItem *item = new QTreeWidgetItem();
        item->setText(0, key);
        item->setCheckState(0, Qt::Unchecked);
        item->setData(1, Qt::EditRole, filterValueFor(category, key));
        item->setData(2, Qt::EditRole, it.value());
        item->setData(3, Qt::EditRole, it.value());
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        applyItemStyle(item);
        newTypes[id] << item;
    }

    const QList<QPair<QString, QString>> groupDefs {
        {"Images", tr("Images")}, {"Videos", tr("Videos")}
    };
    for (const auto &def : groupDefs) {
        const QList<QTreeWidgetItem *> items = newTypes.value(def.first);
        if (items.isEmpty()) continue;
        QTreeWidgetItem *group = groupById.value(def.first, nullptr);
        if (!group) {
            group = new QTreeWidgetItem();
            group->setText(0, def.second);
            group->setData(0, TypeGroupRole, def.first);
            group->setCheckState(0, Qt::Unchecked);
            group->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
            group->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
            group->setToolTip(0, tr("Every %1 type below.\n\n"
                                    "Click to include. Opt+click to exclude.")
                                     .arg(def.second.toLower()));
            applyItemStyle(group);
            // Images first, Videos after it
            category->insertChild(def.first == "Images" ? 0 : category->childCount(),
                                  group);
            group->setExpanded(true);       // the types show, as they did before the nodes
        }
        group->addChildren(items);
        group->sortChildren(0, Qt::AscendingOrder);
    }
    refreshTypeGroups();
}

void Filters::updateTypeItems(const QMap<QString, int> &itemMap, QTreeWidgetItem *category)
{
/*
    REBUILT, keeping the check states (by itemMapKey) and which nodes are collapsed, as
    updateFolderItems does.
*/
    if (G::isLogger) G::log("Filters::updateTypeItems");
    if (G::stop) return;

    QHash<QString, Qt::CheckState> stateByKey;
    QSet<QString> collapsed;
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const QString key = itemMapKey(category, item);
        if (item->checkState(0) != Qt::Unchecked) stateByKey.insert(key, item->checkState(0));
        if (isTypeGroup(item) && !item->isExpanded()) collapsed.insert(key);
    }

    {
        QMutexLocker locker(&mutex);
        qDeleteAll(category->takeChildren());
    }

    addTypeItems(itemMap, category);

    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const QString key = itemMapKey(category, item);
        const auto it = stateByKey.constFind(key);
        if (it != stateByKey.constEnd()) {
            item->setCheckState(0, it.value());
            styleFilterItem(item);
        }
        if (collapsed.contains(key)) item->setExpanded(false);
    }
}

void Filters::refreshTypeGroups()
{
/*
    Each Images / Videos node's value (the types beneath it) and its counts (their sum:
    a row has exactly one type). Called after anything that changes the types or their
    counts. Takes no lock -- its callers may hold the mutex.
*/
    if (!types) return;
    for (int i = 0; i < types->childCount(); ++i) {
        QTreeWidgetItem *group = types->child(i);
        if (!isTypeGroup(group)) continue;
        QStringList values;
        int all = 0;
        for (int j = 0; j < group->childCount(); ++j) {
            QTreeWidgetItem *t = group->child(j);
            values << t->data(1, Qt::EditRole).toString();
            all += t->data(3, Qt::EditRole).toInt();
        }
        bool excluded = false;
        const int filtered = sumChildAvail(group, &excluded);
        group->setData(1, Qt::EditRole, values);
        group->setData(2, Qt::EditRole, filtered);
        group->setData(3, Qt::EditRole, all);
        setAvailExcluded(group, excluded);
    }
}

void Filters::updateCategoryItems(QMap<QString, int> itemMap, QTreeWidgetItem *category)
{
/*
    If an item is edited in the DataModel then the list of unique category items may need
    to be updated.  For example, the existing dataset may not have any items with a rating
    of 4.  If the user sets a rating to 4 then this will have to be added to the filter
    list.  On the other hand, if the user changes the only item with a rating of 4 to
    another rating, then the filter list should remove rating 4.

    itemMap includes the count of all unique unfiltered items in the DataModel.  The
    existing filter items are compared to the itemMap.  If a filter item is in the itemMap
    then its count is updated and the item is removed from the itemMap.  If the filter
    item is not in the itemMap then it is removed.  After all filter items have been
    iterated, any remaining items in itemMap are added to the filter items.
*/
    /*  Keywords are a TREE, and this function's remove-then-append pass is one level
        deep in both halves. Delegated for the same reason addCategoryItems is. */
    if (category == keywords) {
        updateKeywordItems(itemMap, category);
        return;
    }
    if (category == folders) {
        updateFolderItems(itemMap, category);
        return;
    }
    if (category == types) {
        updateTypeItems(itemMap, category);
        return;
    }
    if (category == labels) foldForeignLabels(itemMap);

    if (G::isLogger) G::log("Filters::updateCategoryItems", category->text(0));
    if (debugFilters)
        qDebug() << "Filters::updateCategoryItems"
                 << "category =" << category->text(0)
                    ;

    /* The state of an item that is disappearing (a title or creator that was edited), so
       a rename carries its filter across rather than silently cancelling it. The STATE,
       not just "was it checked": restoring an exclusion as an inclusion would reverse
       what the user asked for. */
    Qt::CheckState oldItemState = Qt::Unchecked;

    // remove existing category items in filters if no longer in itemMap
    if (category->childCount()) {
        for (int i = category->childCount() - 1; i >= 0 ; i--) {
            if (G::stop) return;
            QString s = category->child(i)->text(0);
            // count and remove from itemMap
            if (itemMap.contains(s)) {
                // update unfiltered item count
                category->child(i)->setData(3, Qt::EditRole, itemMap[s]);
                itemMap.remove(s);
            }
            // remove from filter tree unless checked item
            else {
                if (category->child(i)->checkState(0) != Qt::Unchecked)
                    oldItemState = category->child(i)->checkState(0);
                category->removeChild(category->child(i));
//                break;
            }
        }
    }

    // add all remaining items in unique itemList to filter tree
    QTreeWidgetItem *item;
    QMapIterator<QString, int> i(itemMap);
    while (i.hasNext()) {
        if (G::stop) return;
        i.next();
        item = new QTreeWidgetItem(category);
        item->setText(0, i.key());
        item->setCheckState(0, oldItemState);
        styleFilterItem(item);
        item->setData(1, Qt::EditRole, filterValueFor(category, i.key()));
        item->setData(3, Qt::EditRole, i.value());
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
    }

    // sort the result
    category->sortChildren(0, Qt::AscendingOrder);

    /*  This pass REMOVES items as well as adding them, so a scope that has just lost its
        last offline row hides the category again. */
    if (category == availability) updateAvailabilityVisibility();
}

QList<QTreeWidgetItem *> Filters::itemsInCategory(QTreeWidgetItem *category) const
{
/*
    Every filterable item beneath a category, at any depth, in tree order.

    ONE LEVEL WAS AN ASSUMPTION, NOT A FACT, and it was written into a dozen loops as
    "for i < category->childCount()". The Keywords category is nested now, so each of
    those loops would have seen only the roots -- counts on branches, nothing on leaves,
    and no error anywhere. This is the one place that knows how deep a category goes.

    A DRIVE ROW IS WALKED THROUGH, NOT RETURNED: it has no value, so every loop here
    (queries, counts, save, restore) would otherwise have to learn to skip it.
*/
    QList<QTreeWidgetItem *> out;
    if (!category) return out;

    std::function<void(QTreeWidgetItem *)> walk = [&](QTreeWidgetItem *parent) {
        for (int i = 0; i < parent->childCount(); ++i) {
            QTreeWidgetItem *child = parent->child(i);
            if (!isDriveItem(child)) out << child;
            if (child->childCount()) walk(child);
        }
    };
    walk(category);
    return out;
}

QString Filters::itemMapKey(const QTreeWidgetItem *category,
                            const QTreeWidgetItem *item) const
{
    if (!item) return QString();
    /*  Keywords are keyed on the PATH the item carries, because the label is only the
        leaf and two keywords can share one -- keying on the label would put both
        Vancouvers' counts on whichever item was visited first. */
    if (isNestedCategory(category)) return item->data(1, Qt::EditRole).toString();
    // ':' cannot start a file type, so this never meets a count or a real type
    if (isTypeGroup(item)) return ":" + item->data(0, TypeGroupRole).toString();
    return item->text(0);
}

void Filters::addKeywordItems(const QMap<QString, int> &pathCounts,
                              QTreeWidgetItem *category)
{
/*
    Build the Keywords category as a TREE, from a map keyed on full paths.

    NO SUMMING, AND THAT IS THE POINT. Every image is linked to every ANCESTOR PREFIX of
    every keyword path it carries (see G::KeywordsAllColumn), so countKeywords has
    already produced a count for "Fauna" as well as for "Fauna|Bird|Heron". Each node
    therefore reads its own count straight out of the map: no second pass, no rolling up
    children, and BuildFilters did not have to change at all. It is the nicest consequence
    of expanding at write time rather than at query time.

    THE MAP'S ORDER PUTS PARENTS FIRST for free: a QMap is sorted by key, and a path is a
    prefix of its children, so "Fauna" is visited before "Fauna|Bird". ensureNode does not
    rely on that -- it creates a missing ancestor on demand -- but it means the common
    case creates nothing on demand at all.

    A SYNTHESISED ANCESTOR gets a zero count rather than being skipped. It should never
    happen (an ancestor with no count would mean an image linked to a leaf but not to its
    prefix, which the expansion makes impossible), but a tree with a hole in it would be
    worse than a branch reading zero.
*/
    QMutexLocker locker(&mutex);

    /*  Seed from whatever is already there, so this composes with a second call the way
        addCategoryItems' duplicate-elimination pass does rather than building the tree
        twice. */
    QHash<QString, QTreeWidgetItem *> byPath;
    for (QTreeWidgetItem *existing : itemsInCategory(category)) {
        const QString path = existing->data(1, Qt::EditRole).toString();
        if (!path.isEmpty()) byPath.insert(keywordFold(path), existing);
    }

    /*  Not in the AUTHORED vocabulary. Unknown rather than false when the vocabulary has
        not been pushed in yet -- see setVocabPaths. */
    auto isUnfiled = [this](const QString &path) {
        return !vocabPathsFold.isEmpty() && !vocabPathsFold.contains(keywordFold(path));
    };

    /*  New nodes are BUILT DETACHED and attached once per already-attached parent, as in
        addFolderItems and for the same reason: set up while attached, every node emits
        an insert and a dataChanged per setter. attachPending must run before anything
        that reads the tree (the duplicate pass below walks category->child). */
    QSet<QTreeWidgetItem *> created;
    QList<QTreeWidgetItem *> attachOrder;
    QHash<QTreeWidgetItem *, QList<QTreeWidgetItem *>> pending;
    auto attachPending = [&] {
        for (QTreeWidgetItem *p : attachOrder) p->addChildren(pending.value(p));
        attachOrder.clear();
        pending.clear();
    };

    std::function<QTreeWidgetItem *(const QString &)> ensureNode =
        [&](const QString &path) -> QTreeWidgetItem * {
        const QString fold = keywordFold(path);
        if (QTreeWidgetItem *have = byPath.value(fold, nullptr)) return have;

        const QString parentPath = keywordParentPath(path);
        QTreeWidgetItem *parent =
            parentPath.isEmpty() ? category : ensureNode(parentPath);

        const bool parentIsNew = created.contains(parent);
        QTreeWidgetItem *node = parentIsNew ? new QTreeWidgetItem(parent)
                                            : new QTreeWidgetItem();
        if (!parentIsNew) {
            if (!pending.contains(parent)) attachOrder << parent;
            pending[parent] << node;
        }
        created.insert(node);
        /*  THE LABEL IS THE LEAF AND THE VALUE IS THE PATH. A tree that repeated the
            whole path on every row would be unreadable at depth, and a filter that bound
            the leaf would match the wrong Vancouver. */
        node->setText(0, keywordLeafOf(path));
        node->setData(1, Qt::EditRole, path);
        node->setCheckState(0, Qt::Unchecked);
        node->setData(2, Qt::EditRole, 0);
        node->setData(3, Qt::EditRole, 0);
        node->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        node->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        node->setToolTip(0, path == node->text(0)
            ? QString("Click to include. Opt+click to exclude. Right-click for both.")
            : QString("%1\n\nClick to include. Opt+click to exclude.").arg(path));
        /*  STYLED AT CREATION. Every other category's items are styled by
            addCategoryItems as it makes them; a keyword node made here was not styled at
            all until something happened to it, so an unfiled keyword drew in the ordinary
            color until the first time it was clicked. */
        node->setData(0, UnfiledRole, isUnfiled(path));
        applyItemStyle(node);       // never a header, and may not have a parent yet
        byPath.insert(fold, node);
        return node;
    };

    /*
        "NO KEYWORDS", THE CATEGORY'S BLANK ITEM, FIRST. Its count is pathCounts[""] --
        countKeywords and Catalog::categoryItems count a row with no keyword there -- and
        its value is "", which SortFilter::compileFilters turns into
        FilterCategory::includeEmpty / excludeEmpty rather than a value to look for.

        SHOWN WHENEVER THE CATEGORY HAS ANYTHING, even at zero: it is how a user finds
        out the filter exists, and a folder where every image is keyworded is a fact
        worth reading as "No keywords 0". Never marked unfiled -- it is not a keyword.
    */
    if (!pathCounts.isEmpty()) {
        QTreeWidgetItem *none = nullptr;
        for (int i = 0; i < category->childCount() && !none; ++i)
            if (isNoKeywordsItem(category->child(i))) none = category->child(i);
        if (!none) {
            none = new QTreeWidgetItem();
            none->setText(0, tr("No keywords"));
            none->setData(0, NoKeywordsRole, true);
            none->setData(1, Qt::EditRole, QString(""));
            none->setCheckState(0, Qt::Unchecked);
            none->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
            none->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
            none->setToolTip(0, tr("Images without any keywords.\n\n"
                                   "Click to include. Opt+click to exclude."));
            applyItemStyle(none);
            category->insertChild(0, none);
        }
        const int n = pathCounts.value(QString(), 0);
        none->setData(2, Qt::EditRole, n);
        none->setData(3, Qt::EditRole, n);
    }

    for (auto it = pathCounts.constBegin(); it != pathCounts.constEnd(); ++it) {
        /*  ABORTED HALF-BUILT, which is allowed -- but the header must not go on
            describing a tree that is no longer there. updateKeywordCategoryHeader counts
            what is actually in the category, so calling it on the way out is what stops
            "Keywords (282 unfiled)" sitting above nothing at all. */
        if (G::stop) { attachPending(); updateKeywordCategoryHeader(); return; }
        if (it.key().isEmpty()) continue;       // "No keywords", made above
        QTreeWidgetItem *node = ensureNode(it.key());
        node->setData(2, Qt::EditRole, it.value());
        node->setData(3, Qt::EditRole, it.value());
    }
    attachPending();

    /*
        MARK A TOP-LEVEL KEYWORD THAT SHARES ITS NAME WITH ONE INSIDE THE TREE.

        The tree can hold "Squirrel" at the top AND "Fauna|Animal|Squirrel" beneath, and
        both draw as the single word "Squirrel". They are DIFFERENT keywords -- the whole
        path is the identity -- so checking one and expecting the other's images is a
        filter that appears to do nothing, with nothing on screen to explain it. That is
        what it did.

        Most of these were manufactured by keywordEffectivePaths keeping an ancestor name
        out of dc:subject, which it no longer does. The rest are real: a library where
        some images were tagged flat and others hierarchically genuinely has both, and no
        rule can merge them without deciding for the user that they mean the same thing.
        So the DUPLICATE IS SHOWN AS ONE, in italic and with a tooltip that names the
        other, rather than being hidden or silently folded in.

        ONLY THE TOP-LEVEL COPY IS MARKED. The one inside the tree is not ambiguous: its
        parents are on screen above it, and its tooltip already carries the full path.
    */
    QHash<QString, QStringList> deeperByName;   // folded leaf -> paths of depth > 1
    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        const QString path = item->data(1, Qt::EditRole).toString();
        if (!path.contains('|')) continue;
        deeperByName[keywordFold(keywordLeafOf(path))] << path;
    }
    for (int i = 0; i < category->childCount(); ++i) {
        QTreeWidgetItem *item = category->child(i);
        const QString path = item->data(1, Qt::EditRole).toString();
        if (path.isEmpty() || path.contains('|')) continue;
        const QStringList also = deeperByName.value(keywordFold(path));
        if (also.isEmpty()) continue;
        /*  THE MARK IS A ROLE, NOT A FONT WRITE. styleFilterItem rebuilds the font from
            font() on every check, rebuild and restore, so an italic set only on the item
            was lost the first time the user clicked the row it was explaining. */
        item->setData(0, DuplicateRole, true);
        styleFilterItem(item);
        item->setToolTip(0, QString(
            "%1 (not filed under anything)\n"
            "Also filed as: %2 -- those are separate keywords.\n"
            "Click to include. Opt+click to exclude.")
            .arg(path, also.join(", ")));
    }

    updateKeywordCategoryHeader();
    applyUnfiledVisibility(category);
}

void Filters::foldForeignLabels(QMap<QString, int> &itemMap)
{
/*
    Color classes are Winnow's five (G::labelColors) and "" (none). Another application
    can write its own word into xmp:Label ("Winner", "Approved"), which would otherwise
    become an item here. Winnow cannot set or show such a label, so it is no color class:
    its count goes to the blank item, which also matches it (FilterCategory::knownValues).
    Both count sources already fold it (BuildFilters::makeSnapshot, Catalog's
    categorySql); this keeps the panel right if one ever stops.
*/
    int foreign = 0;
    for (auto it = itemMap.begin(); it != itemMap.end(); ) {
        if (it.key().isEmpty() || G::labelColors.contains(it.key())) ++it;
        else { foreign += it.value(); it = itemMap.erase(it); }
    }
    if (foreign) itemMap[QString()] += foreign;
}

void Filters::addCategoryItems(QMap<QString, int> itemMap, QTreeWidgetItem *category)
{
/*
    All the unique values for a category are collected into a QMap object in
    BuildFilters. The list is passed here, where unique values are extracted and added to
    the category. For example, there could be multiple file types in the folder like JPG
    and NEF. A QMap object is used so the items can be sorted by key in the same order as
    the tableView. This function should only be used for dynamic categories - see
    createDynamicFilters.

    The itemMap contains the total unfiltered count for the item.  This is set for both
    unfiltered and filtered totals since the DataModel has not been filtered at this time.
*/
//    if (G::isLogger || G::isFlowLogger)
//        G::log("Filters::addCategoryItems", category->text(0));
    if (debugFilters)
        qDebug() << "Filters::addCategoryItems"
                 << "category =" << category->text(0)
                    ;

    /*  Keywords are a TREE and have their own builder. Delegating here rather than at
        every call site keeps the BuildFilters op dispatch and the catalog-scope loop
        generic, which is what stops one of them being forgotten. */
    if (category == keywords) {
        addKeywordItems(itemMap, category);
        return;
    }
    if (category == folders) {
        addFolderItems(itemMap, category);
        return;
    }
    if (category == types) {
        addTypeItems(itemMap, category);
        return;
    }
    if (category == labels) foldForeignLabels(itemMap);

    QMutexLocker locker(&mutex);

    // eliminate any items in itemMap that are already items in the category to avoid
    // duplicates
    for (int i = 0; i < category->childCount(); ++i) {
        if (G::stop) return;
        QTreeWidgetItem* child = category->child(i);
        QString text = child->text(0);
        if (itemMap.contains(text)) {
            itemMap.remove(text);
        }
    }

    /*  ITEM ORDER IS THE MAP'S KEY ORDER, which is alphabetical -- right for a name and
        right for the values deliberately padded so that they sort as numbers (see the
        focal length and ISO justification in BuildFilters::makeSnapshot), but wrong for
        a SEQUENCE. Months are "1".."12" unpadded, and sorted as text read 1, 10, 11,
        12, 2 ...; they are inserted in calendar order instead, and only the months
        present are offered. */
    QStringList keys = itemMap.keys();
    if (category == months) {
        QStringList inCalendarOrder;
        for (const QString &name : Catalog::monthLabels())
            if (itemMap.contains(name)) inCalendarOrder << name;
        /*  A row with no capture date counts as the blank item, exactly as it does
            under Years and Days of month, and it is not a month so it goes last. */
        if (itemMap.contains("")) inCalendarOrder << "";
        keys = inCalendarOrder;
    }
    /*  Days of month are "1".."31", unpadded: as text 10 would come before
        2, so they go in numeric order, blank (no capture date) last as for months. */
    if (category == days) {
        const bool hasBlank = keys.removeAll("") > 0;
        std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) {
            return a.toInt() < b.toInt();
        });
        if (hasBlank) keys << "";
    }

    /*  Add all remaining items -- built detached and attached in ONE addChildren, for the
        reason given in addFolderItems: an attached item emits an insert, and a
        dataChanged per setter, while it is being set up. */
    QList<QTreeWidgetItem *> newItems;
    newItems.reserve(keys.size());
    QTreeWidgetItem *item;
    for (const QString &key : keys) {
        const int count = itemMap.value(key);
        item = new QTreeWidgetItem();
        newItems << item;
        item->setText(0, key);
        item->setCheckState(0, Qt::Unchecked);
        item->setData(1, Qt::EditRole, filterValueFor(category, key));
        item->setData(2, Qt::EditRole, count);
        item->setData(3, Qt::EditRole, count);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
    }
    category->addChildren(newItems);

    // sort the result
//    category->sortChildren(0, Qt::AscendingOrder);

    /*  Unlocked first: this touches the tree's row visibility, not the item lists the
        mutex guards, and updateAvailabilityVisibility does not take it. */
    locker.unlock();
    if (category == availability) updateAvailabilityVisibility();
}

QVariant Filters::filterValueFor(const QTreeWidgetItem *category, const QString &label) const
{
/*
    See the declaration. One category, one exception, stated here rather than at the
    two sites that build items.
*/
    if (category == availability) return Catalog::availabilityCode(label);
    if (category == bursts) return label == burstLabel(true);
    /*  A "Filter on..." category over the color space shows names and the column holds
        IDs (Metadata/colorspaces.h); blank is 0. Text, because a session category
        compares as text (FilterCategory::compareAsText). */
    if (category && category->data(0, SessionRole).toBool()
        && category->data(0, G::ColumnRole).toInt() == G::ICCSpaceColumn)
        return QString::number(label.isEmpty() ? 0
                                               : int(ColorSpaces::names().indexOf(label)) + 1);
    return label;
}

QString Filters::burstLabel(bool inBurst)
{
    return inBurst ? tr("In a burst") : tr("Not in a burst");
}

void Filters::updateAvailabilityVisibility()
{
/*
    SHOWN ALWAYS, DISABLED WHEN THERE IS NOTHING TO CHOOSE. It used to be hidden while
    every loaded row was Present, and hiding it answered a question the user never got to
    ask: "can Winnow tell me which of these files it cannot open?" A category that appears
    and disappears with the data is also a category nobody learns is there. Greyed out
    with its items still visible says the same thing -- nothing here is offline, missing
    or unreadable -- and says it where the user is looking.

    "Any value that is not Present" rather than "more than one item", because a catalog
    scope in which EVERY row is offline is exactly the case worth enabling it for.
*/
    bool anyNotPresent = false;
    const QString present = Catalog::availabilityLabel(int(Catalog::Availability::Present));
    for (int i = 0; i < availability->childCount(); ++i) {
        if (availability->child(i)->text(0) != present) { anyNotPresent = true; break; }
    }
    availability->setHidden(false);
    availability->setDisabled(!anyNotPresent);
    updateGroupVisibility();
}

void Filters::updateUnfilteredCountPerItem(QMap<QString, int> itemMap, QTreeWidgetItem *category)
{
    /*
    All the unique values for a category are collected into a QMap object in
    BuildFilters. The list is passed here, where unique values are extracted and
    added to the category. For example, there could be multiple file types in the
    folder like JPG and NEF. A QMap object is used so the items can be sorted by key
    in the same order as the tableView. This function should only be used for
    dynamic categories - see createDynamicFilters;

    If a category item was just checked (activeCategory) then it is ignored, as the
    user may want to check another item in the same category.
*/

    /*  Folder counts arrive PER FOLDER; a node shows everything beneath it. */
    if (category == folders) itemMap = FolderTree::expandCounts(itemMap);
    //    if (G::isLogger || G::isFlowLogger) G::log("Filters::addFilteredCountPerItem", category->text(0));
    if (debugFilters)
        qDebug() << "Filters::updateUnfilteredCountPerItem"
                 << "category =" << category->text(0)
                 << "itemMap =" << itemMap
            ;

    QMutexLocker locker(&mutex);

    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        item->setData(3, Qt::EditRole, 0);
        const QString key = itemMapKey(category, item);
        if (itemMap.contains(key))
            item->setData(3, Qt::EditRole, itemMap.value(key));
    }
    if (category == types) refreshTypeGroups();
    if (category == folders) refreshDriveCounts();

    // sort the result
    //category->sortChildren(0, Qt::AscendingOrder);
}

void Filters::updateFilteredCountPerItem(QMap<QString, int> itemMap, QTreeWidgetItem *category,
                                         QMap<QString, int> excludedMap)
{
/*
    All the unique values for a category are collected into a QMap object in
    BuildFilters. The list is passed here, where unique values are extracted and
    added to the category. For example, there could be multiple file types in the
    folder like JPG and NEF. A QMap object is used so the items can be sorted by key
    in the same order as the tableView. This function should only be used for
    dynamic categories - see createDynamicFilters;

    If a category item was just checked (activeCategory) then it is ignored, as the
    user may want to check another item in the same category.
*/

    /*  EXCLUDED ITEMS SHOW WHAT THEY REMOVE, greyed. excludedMap counts the rows an
        exclusion alone keeps out (BuildFilters::addFacets); those rows are NOT in itemMap,
        so no other item -- a parent folder, a sibling keyword, the drive -- counts them
        as available. An item beneath an excluded one is excluded too, and shows the
        same way. */

    /*  Folder counts arrive PER FOLDER; a node shows everything beneath it. */
    if (category == folders) {
        itemMap = FolderTree::expandCounts(itemMap);
        excludedMap = FolderTree::expandCounts(excludedMap);
    }
    // if (G::isLogger || G::isFlowLogger) G::log("Filters::addFilteredCountPerItem", category->text(0));
    if (debugFilters)
        qDebug() << "Filters::updateFilteredCountPerItem"
                 << "category =" << category->text(0)
                    ;

    QMutexLocker locker(&mutex);

    for (QTreeWidgetItem *item : itemsInCategory(category)) {
        if (G::stop) return;
        const QString key = itemMapKey(category, item);
        const bool excluded = isEffectivelyExcluded(item, category);
        const QMap<QString, int> &m = excluded ? excludedMap : itemMap;
        item->setData(2, Qt::EditRole, m.value(key, 0));
        setAvailExcluded(item, excluded);
    }
    if (category == types) refreshTypeGroups();
    if (category == folders) refreshDriveCounts();

    // sort the result
    //category->sortChildren(0, Qt::AscendingOrder);
}

void Filters::updateZeroCountCheckedItems(QMap<QString, int> itemMap, QTreeWidgetItem *category)
{
    /*
    All the unique values for a category are collected into a QMap object in
    BuildFilters. The list is passed here, where category child items that are
    checked and have a zero unfiltered count are unchecked.

    For example, if the Pick category picked items is checked, and all the datamodel
    picked rows have been unpicked, then the filter picked item will be checked but
    have a zero filtered count. The filter picked item must be unchecked to avoid a
    proxy filter null result.
*/

    /*  Folder counts arrive PER FOLDER; a node shows everything beneath it. */
    if (category == folders) itemMap = FolderTree::expandCounts(itemMap);
    //if (debugFilters || G::isLogger || G::isFlowLogger)
        qDebug() << "Filters::updateZeroCountCheckedItems"
                 << "category =" << category->text(0)
            ;

    QMutexLocker locker(&mutex);

    for (QTreeWidgetItem *child : itemsInCategory(category)) {
        // is the item checked
        qDebug() << "Filters::updateZeroCountCheckedItems prior"
                 << "item =" << child->text(0)
                 << "checkState =" << child->checkState(0);
        /* Qt::Checked only. An EXCLUSION of something with a zero count excludes
           nothing, so it cannot produce the null result this guards against -- and
           clearing it would silently discard the user's intent the moment the value
           came back into the folder. */
        if (child->checkState(0) == Qt::Checked) {
            const QString key = itemMapKey(category, child);
            // if the unfiltered item count zero then uncheck item
            if (itemMap.contains(key) && itemMap.value(key) == 0) {
                child->setCheckState(0, Qt::Unchecked);
                qDebug() << "Filters::updateZeroCountCheckedItems after"
                         << "item =" << child->text(0)
                         << "checkState =" << child->checkState(0);
            }
        }
    }

    // sort the result
    //category->sortChildren(0, Qt::AscendingOrder);
}

void Filters::dataChanged(const QModelIndex &topLeft,
                          const QModelIndex &bottomRight,
                          const QVector<int> &roles)
{
/*
    If the user clicks on the checkbox indicator of any child item then the checkbox state
    toggles and dataChanged is triggered. The dataChanged function sets the
    itemCheckStateHasChanged flag to true. Next the itemClickedSignal is fired. Since the
    itemCheckStateHasChanged flag is true the function itemClickedSignal only emits a
    filterChange.

    If the user clicks on the text portion of the checkbox (ie "Purple" in the color class
    filters) then the checkbox is not toggled and the dataChanged is not triggered. The
    itemClickedSignal is fired and since the itemCheckStateHasChanged flag is false the
    checkbox checkstate is manually toggled and a filterChange is emitted.

    If the user clicks on the text portion of the search checkbox then the itemClickedSignal
    is fired and the itemClickedSignal function detects that the item is searchText and
    itemCheckStateHasChanged is false and sets the searchText cell to edit mode. The user
    makes an edit. This fires the itemChangedSignal. The dataChanged function knows the sender
    is the item searchText and the role is Qt::EditMode. The searchString is updated to the
    new value and searchStringChange is emitted. DataModel::searchStringChange receives the
    signal and updates the datamodel searchColumn match to true or false for each row. The
    filteredItemCount is updated.
*/
    //if (G::isLogger) G::log("Filters::dataChanged");
    //qDebug() << "Filters::dataChanged" << topLeft << bottomRight;

    // the prompt is gray, a typed query is text color, however the text got there
    if (topLeft.column() == 0 && !roles.contains(Qt::ForegroundRole)
        && itemFromIndex(topLeft) == searchTrue)
        setSearchTextColor();

    // checkstate has changed
    if (roles.contains(Qt::CheckStateRole)) {
        itemCheckStateHasChanged = true;
        QTreeWidget::dataChanged(topLeft, bottomRight, roles);
        return;
    }

    itemCheckStateHasChanged = false;

    /*  A programmatic write from setSearchText, which emits both signals itself. Without
        this the panel's search box ran the whole pass twice -- see setSearchText. */
    if (settingSearchText) {
        QTreeWidget::dataChanged(topLeft, bottomRight, roles);
        return;
    }

    // searchText has changed
    if (roles.contains(Qt::EditRole)) {
        if (topLeft.column() != 0) return;
        QTreeWidgetItem *item = itemFromIndex(topLeft);
        if (item == searchTrue) {
            // qDebug() << "Search string change";
            // no search string
            if (searchTrue->text(0) == "") {
                searchString = "";
                searchTrue->setText(0, enterSearchString);
                emit searchStringChange(searchString);
                if (item->checkState(0) == Qt::Unchecked) return;
                emit filterChange("Filters::itemChangedSignal search text change");
                return;
            }
            /*  NOT LOWER-CASED. It used to be, from when a search was a substring test
                and case did not matter. It matters now: the grammar reads OR, AND and
                NOT as operators only in capitals (SearchTerms::parse), so lowering the
                text turned "heron OR eagle" into a search for the word "or". Term
                matching is case-insensitive inside the parser. */
            searchString = searchTrue->text(0).trimmed();
            emit searchStringChange(searchString);
            if (isCatFiltering(search)) search->setForeground(0, QBrush(hdrIsFilteringColor));
            else search->setForeground(0, QBrush(G::textColor));
            notifyFilteringState();
            if (item->checkState(0) == Qt::Unchecked) return;
            emit filterChange("Filters::itemChangedSignal search text change");
            return;
        }
    }

    QTreeWidget::dataChanged(topLeft, bottomRight, roles);

}

void Filters::itemClickedSignal(QTreeWidgetItem *item, int column)
{
/*
    If the user clicks on the checkbox indicator of any child item then the checkbox state
    toggles and dataChanged is triggered. The dataChanged function sets the
    itemCheckStateHasChanged flag to true. Next the itemClickedSignal is fired. Since the
    itemCheckStateHasChanged flag is true the function itemClickedSignal only emits a
    filterChange.

    If the user clicks on the text portion of the checkbox (ie "Purple" in the color class
    filters) then the checkbox is not toggled and the dataChanged is not triggered. The
    itemClickedSignal is fired and since the itemCheckStateHasChanged flag is false the
    checkbox checkstate is manually toggled and a filterChange is emitted.

    If the user clicks on the text portion of the search checkbox then the itemClickedSignal
    is fired and the itemClickedSignal function detects that the item is searchText and
    itemCheckStateHasChanged is false and sets the searchText cell to edit mode. The user
    makes an edit. This fires the itemChangedSignal. The dataChanged function knows the sender
    is the item searchText and the role is Qt::EditMode. The searchString is updated to the
    new value and searchStringChange is emitted. DataModel::searchStringChange receives the
    signal and updates the datamodel searchColumn match to true or false for each row. The
    filteredItemCount is updated.
*/
    if (G::isLogger) G::log("Filters::itemClickedSignal");
    if (debugFilters)
        qDebug() << "Filters::itemClickedSignal"
                 << "column =" << column
                 << "item =" << item->text(0)
                 << "parent =" << item->parent()->text(0)
                 << "itemCheckStateHasChanged" << itemCheckStateHasChanged
                 << "G::allMetadataAttempted =" << G::allMetadataAttempted
                    ;
    /* The datamodel-readiness guards apply only when the items DESCRIBE the datamodel. A
       catalog category item is answerable whether or not the loaded folder has finished
       reading its metadata -- indeed whether or not a folder is loaded at all -- and
       applying them there swallowed the click silently: the checkbox toggled (QTreeWidget
       does that itself, before this runs) but filterChange was never emitted, so the Find
       dock never re-ran its query and Load stayed disabled. */
    const bool needsModel = categoriesFrom == FromDatamodel;

    // Only interested in clicks on column 0 (checkbox + text)
    if (item->isDisabled() ||
        column > 0 ||
        !isFilterItem(item) ||
        /*  A LOAD RUNNING, not "every row read" -- see the note in MW::filterChange.
            G::allMetadataAttempted goes false whenever the scroll-in verifier clears a
            stale row, which silently disabled every filter click. */
        (needsModel && (G::isModifyingDatamodel || G::isLoadRunning)) ||
        (needsModel && buildingFilters))
    {
        /*
        qDebug() << "Filters::itemClickedSignal failed"
                 << "G::allMetadataAttempted =" << G::allMetadataAttempted
                 << "G::iconChunkLoaded =" << G::iconChunkLoaded
                 << "buildingFilters =" << buildingFilters
            ; //*/
        return;
    }

    if (!itemCheckStateHasChanged) {
        /*
        qDebug() << "Filters::itemClickedSignal"
                 << "item->parent() =" << item->parent()->text(0)
                 << "item =" << item->text(0)
                 << "itemCheckStateHasChanged =" << itemCheckStateHasChanged;
        //          */
        // clicked on the search text then edit it - this triggers Filters::dataChanged
        if (item == searchTrue) {
            editItem(searchTrue, 0);
            return;
        }
        // clicked on checkbox text (not the indicator) so toggle the check state
        else {
            /* Two states here, not three: an excluded item is intercepted in
               mousePressEvent and never reaches this. Off becomes included, anything
               else becomes off. */
            itemCheckStateHasChanged = false;
            if (item->checkState(0) == Qt::Unchecked) item->setCheckState(0, Qt::Checked);
            else item->setCheckState(0, Qt::Unchecked);
            styleFilterItem(item);
        }
    }

    resolveTypeGroup(item);

    /* Whether the click landed on the indicator (Qt toggled it) or on the text (we did),
       an item that ends up checked is where the next Shift+click ranges from. */
    if (item->checkState(0) == Qt::Checked) noteRangeAnchor(item);

    activeCategory = item->parent();

    /*  "Duplicates of" unchecked: back to the filters Show Duplicates replaced
        (rememberStateBeforeTwins), in this one filterChange. */
    if (item->parent() == duplicateTwins && item->checkState(0) == Qt::Unchecked
        && !stateBeforeTwins.isEmpty()) {
        setStateToRestore(std::exchange(stateBeforeTwins, {}));
        restore();
        setEachCatTextColor();
    }
    emit filterChange("Filters::itemClickedSignal");
}

void Filters::setSoloMode(bool isSolo)
{
    if (G::isLogger) G::log("Filters::setSoloMode");
    this->isSolo = isSolo;
}

void Filters::applyCss(const QString &css)
{
/*
    The Filters tree reads smaller than the rest of the app (85%), the same size as
    the Folders tree (G::panelFontSize).
*/
    if (G::isLogger) G::log("Filters::applyCss");
    setStyleSheet(css + G::panelFontCss("Filters"));
    categoryFont = font();
    searchDefaultTextFont = font();
    searchDefaultTextFont.setItalic(true);
    search->setFont(0, categoryFont);
    searchTrue->setFont(0, searchDefaultTextFont);
    resizeColumns();
    scheduleContentWidth();     // font size may have changed
}

void Filters::resizeColumns()
{
    if (G::isLogger) G::log("Filters::resizeColumns");
    hideColumn(1);
    QFont font = this->font();
//    font.setPointSize(G::fontSize.toInt());
    QFontMetrics fm(font);
//    int decorationWidth = 25;       // the expand/collapse arrows
    /* Wide enough for the ceiling as the delegate draws it (QLocale groups the
       digits), and never narrower than the old five-digit sizing. */
    const QString widest = "-" + QLocale().toString(qMax(99999, countCeiling)) + "-";
    int countColumnWidth = qMax(fm.boundingRect("-99999-").width(),
                                fm.horizontalAdvance(widest));
    int countFilteredColumnWidth = countColumnWidth;
    int col0Width = viewport()->width() - countColumnWidth -
                    countFilteredColumnWidth - 5 /*- decorationWidth*/;
    /* Never narrower than the widest shown row, so a long or deeply nested item widens
       the column past the viewport and the horizontal scroll bar appears
       (ScrollBarAsNeeded) rather than the text being elided. The count columns stay
       at the right edge (drawRow, Utilities/pinnedcolumns.h). */
    col0Width = qMax(col0Width, contentWidth0);
    setColumnWidth(3, countColumnWidth);
    setColumnWidth(2, countFilteredColumnWidth);
    setColumnWidth(0, col0Width);
}

QRect Filters::visualRect(const QModelIndex &index) const
{
/*
    A pinned column's cell is where drawRow paints it (Utilities/pinnedcolumns.h).
*/
    QRect r = QTreeWidget::visualRect(index);
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (r.isValid() && g.isPinned(index.column())) r.translate(g.delta, 0);
    return r;
}

QModelIndex Filters::indexAt(const QPoint &point) const
{
/*
    A point in the pinned strip is in the pinned cell drawn there, not in the column 0
    text scrolled beneath it.
*/
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (g.isActive() && point.x() >= g.left)
        return QTreeWidget::indexAt(QPoint(point.x() - g.delta, point.y()));
    return QTreeWidget::indexAt(point);
}

void Filters::drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                     const QModelIndex &index) const
{
/*
    When column 0 overruns the viewport, the row is painted twice: as laid out, clipped
    to the left of the pinned strip, then shifted so its pinned cells land in the strip,
    clipped to the strip. See Utilities/pinnedcolumns.h.
*/
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (!g.isActive()) {
        QTreeWidget::drawRow(painter, option, index);
        return;
    }
    const QRect r = option.rect;
    painter->save();
    painter->setClipRect(QRect(0, r.top(), g.left, r.height()), Qt::IntersectClip);
    QTreeWidget::drawRow(painter, option, index);
    painter->restore();

    painter->save();
    painter->setClipRect(QRect(g.left, r.top(), viewport()->width() - g.left, r.height()),
                         Qt::IntersectClip);
    painter->translate(g.delta, 0);     // after the clip, which stays in viewport coords
    QTreeWidget::drawRow(painter, option, index);
    painter->restore();
}

void Filters::scrollContentsBy(int dx, int dy)
{
/*
    Qt blits the viewport (and the header) on a horizontal scroll, which would carry the
    pinned strip with the text. Repaint both whole instead.
*/
    QTreeWidget::scrollContentsBy(dx, dy);
    if (dx) {
        viewport()->update();
        header()->viewport()->update();
    }
}

void Filters::scheduleContentWidth()
{
/*
    Debounced: a filter rebuild inserts every item, one rowsInserted at a time.
*/
    contentWidthTimer.start(50);
}

void Filters::updateContentWidth()
{
/*
    sizeHintForColumn includes the indentation and FiltersDelegate::sizeHint (box, icon,
    text, contentShift); hidden rows are skipped. Cached here because resizeColumns runs
    on every resize event while the dock is dragged.
*/
    if (G::isLogger) G::log("Filters::updateContentWidth");
    const int w = sizeHintForColumn(0);
    if (w == contentWidth0) return;
    contentWidth0 = w;
    resizeColumns();
}

void Filters::setCountCeiling(int maxCount)
{
    if (maxCount == countCeiling) return;
    countCeiling = maxCount;
    resizeColumns();
}

void Filters::resizeEvent(QResizeEvent *event)
{
    if (G::isLogger) G::log("Filters::resizeEvent");
    resizeColumns();
    QTreeWidget::resizeEvent(event);
}

void Filters::paintEvent(QPaintEvent *event)
{
    // if (G::isLogger) G::log("Filters::paintEvent");
    /* drawTree picks the columns to draw from the paint region (laid-out coords) before
       any drawRow, so a pinned column laid out past the viewport would never reach
       drawRow's shifted pass. Widen the region by the shift; the system clip still
       limits what is painted. See Utilities/pinnedcolumns.h. */
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (g.isActive()) {
        QRect r = event->region().boundingRect();
        r.setRight(r.right() - g.delta);
        QPaintEvent widened(r);
        QTreeWidget::paintEvent(&widened);
    }
    else QTreeWidget::paintEvent(event);

    /* The Folders row a thumbnail drag would move into (see dropEvent), and the row
       syncToFolder is flashing. */
    for (const QPersistentModelIndex &idx : {dropHover, flashRow}) {
        if (!idx.isValid()) continue;
        QRect r = visualRect(idx);
        if (r.isEmpty()) continue;      // collapsed away
        r.setLeft(0);
        r.setRight(viewport()->width() - 1);
        QPainter p(viewport());
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(G::appleBlue, 2));
        p.setBrush(G::withAlpha(G::appleBlue, 60));
        p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 3, 3);
    }
}

QTreeWidgetItem *Filters::folderDropTarget(const QPoint &pos,
                                           const QDropEvent *event) const
{
/*
    Only in Library scope, where the Folders category is the user's real folder tree,
    and only for a drag that started inside Winnow (a Finder drop would be a copy-in,
    a different feature). The item must be a folder row, not the category header, and
    must exist on disk: a folder on an unmounted drive is still in the catalog.
*/
    if (G::scope != G::Scope::Catalog) return nullptr;
    if (!event->source() || !event->mimeData()->hasUrls()) return nullptr;
    if (buildingFilters || !folders) return nullptr;
    QTreeWidgetItem *item = itemAt(pos);
    if (!item || !isFilterItem(item) || categoryOf(item) != folders) return nullptr;
    const QString folder = item->data(1, Qt::EditRole).toString();
    if (folder.isEmpty() || !QFileInfo(folder).isDir()) return nullptr;
    return item;
}

void Filters::setDropHover(QTreeWidgetItem *item)
{
    const QPersistentModelIndex idx(item ? indexFromItem(item, 0) : QModelIndex());
    if (idx == dropHover) return;
    dropHover = idx;
    viewport()->update();
}

Qt::DropAction Filters::folderDropAction(const QDropEvent *event) const
{
/*
    MOVE OR COPY, as the drag says, so the cursor tells the truth: no modifier moves
    (macOS shows the count badge alone) and Opt/Alt copies (count plus the green "+").
    Answering Move is safe since IconView::startDrag trashes only what a target reports
    to DragIntent, and this one reports nothing: MW::moveImagesToFolder does the move.
    Off macOS the drag offers Copy alone (Utilities/dragintent.h), so Copy is the only
    answer Qt accepts there; IconView's cursor art and the status bar show the move.
*/
    if (DragIntent::nativeMove && DragIntent::isWinnowThumbDrag(event->mimeData()))
        return event->proposedAction() == Qt::MoveAction ? Qt::MoveAction
                                                         : Qt::CopyAction;
    return Qt::CopyAction;
}

void Filters::dragEnterEvent(QDragEnterEvent *event)
{
    /* Accepted here for any in-app URL drag in Library scope; dragMoveEvent decides row
       by row. The action is the drag's own (folderDropAction). */
    if (G::scope == G::Scope::Catalog && event->source() && event->mimeData()->hasUrls()) {
        event->setDropAction(folderDropAction(event));
        event->accept();
        return;
    }
    event->ignore();
}

void Filters::dragMoveEvent(QDragMoveEvent *event)
{
    /* REFUSED ANYWHERE BUT A FOLDER ROW, so the cursor says "no" before the drop. */
    QTreeWidgetItem *target = folderDropTarget(event->position().toPoint(), event);
    setDropHover(target);
    if (!target) {
        event->ignore();
        return;
    }
    event->setDropAction(folderDropAction(event));
    event->accept();
}

void Filters::dragLeaveEvent(QDragLeaveEvent *event)
{
    setDropHover(nullptr);
    QTreeWidget::dragLeaveEvent(event);
}

void Filters::dropEvent(QDropEvent *event)
{
    setDropHover(nullptr);
    QTreeWidgetItem *target = folderDropTarget(event->position().toPoint(), event);
    if (!target) {
        event->ignore();
        return;
    }
    /* Decided BEFORE the action is set: on macOS isMove reads the drop action. Nothing
       is reported to DragIntent, so the source deletes nothing; the move is MW's. */
    const bool copy = !DragIntent::isMove(event);
    event->setDropAction(folderDropAction(event));
    event->accept();

    /* A Shift drag carries the sidecars too (IconView::startDrag); moveFile and
       copyFile take them along with their image, so only the images are asked for. */
    const QStringList &sidecar = FileOps::sidecarSuffixes();
    QStringList paths;
    for (const QUrl &u : event->mimeData()->urls()) {
        if (!u.isLocalFile()) continue;
        const QString p = u.toLocalFile();
        if (sidecar.contains(QFileInfo(p).suffix(), Qt::CaseInsensitive)) continue;
        paths << p;
    }
    if (paths.isEmpty()) return;
    const QString folder = target->data(1, Qt::EditRole).toString();
    const QStringList rowKeys =
        QString::fromUtf8(event->mimeData()->data(VersionKey::kRowKeysMime))
            .split('\n', Qt::SkipEmptyParts);
    /* Queued: MW shows a modal confirmation, which must not run inside the drag's own
       event loop (on macOS the source's exec() is still waiting). */
    QMetaObject::invokeMethod(this, [this, paths, rowKeys, folder, copy] {
        emit moveImagesToFolderRequested(paths, rowKeys, folder, copy);
    }, Qt::QueuedConnection);
}

void Filters::mousePressEvent(QMouseEvent *event)
{
/*
    Single mouse click on item triggers expand/collapse.  The decoraton
    (arrow head) is shown but its behavior is disabled as it does not
    support solo mode.
*/
    if (G::isLogger) G::log("Filters::mousePressEvent");
    if (G::mode == "Compare") {
        G::popup->showPopup("Filters are unavailable while in Compare View", 3000);
    }
    if (buildingFilters) return;
    QPoint p = event->pos();
    QModelIndex idx = indexAt(p);
    // ignore if click below filter items
    if (!idx.isValid()) {
        QTreeWidget::mousePressEvent(event);
        return;
    }

    /*  AN ITEM'S EXPAND ARROW EXPANDS, AND NOTHING ELSE. The arrow is drawn where
        drawBranches puts it, which for a category's items is shifted right into
        the cell -- so Qt's own branch test (the unshifted slot) missed the arrow's
        right half, the click fell through to the cell and toggled the checkbox. The
        drawn arrow's padded rect is tested here instead, and the release swallowed so
        itemClickedSignal cannot toggle the box either. No solo mode below category
        level, as before. */
    QTreeWidgetItem *arrowItem = nullptr;
    if (event->button() == Qt::LeftButton && overExpander(p, &arrowItem)
        && !isGroupHeader(arrowItem) && !isCategoryHeader(arrowItem)) {
        arrowItem->setExpanded(!arrowItem->isExpanded());
        swallowNextRelease = true;
        return;
    }

    // ignore mouse clicks on decoration to the header
    if (p.x() < indentation) p.setX(indentation);
    QTreeWidgetItem *item = itemFromIndex(idx);
    bool isLeftBtn = event->button() == Qt::LeftButton;
    /*  A header is a category or a group, at whatever depth -- with groups on, the
        categories are not top-level. */
    const bool isGroup = isGroupHeader(item);
    bool isHdr = isGroup || isCategoryHeader(item);
    bool isEmptyHdr = isHdr && item->childCount() == 0;
    if (isEmptyHdr) return;
    bool isValid = idx.isValid();
    /*
    qDebug() << "Filters::mousePressEvent" << p
             << "isLeftBtn =" << isLeftBtn
             << "isHdr =" << isHdr
             << "notIndentation =" << notIndentation
             << "isValid =" << isValid
                ; //*/
    bool isCtrlModifier = event->modifiers() & Qt::ControlModifier;

    /*  A DRIVE ROW filters through its folders: it has no checkbox and no value. */
    if (isLeftBtn && isDriveItem(item)
        && (categoriesFrom == FromCatalog || (G::allMetadataAttempted && !buildingFilters))) {
        toggleDriveFilter(item, event->modifiers() & Qt::AltModifier);
        swallowNextRelease = true;
        return;
    }

    /* Opt+click EXCLUDES, and a plain click on something already excluded clears it.
       Both are handled here, BEFORE the base class runs, because the base class would
       toggle the checkbox as well and we would be fighting it for the same state.
       Opt is the modifier the mask combine tools already use for "subtract", so the
       gesture is one the user has met. */
    if (isLeftBtn && !isHdr && isValid && isFilterableItem(item)
        && (categoriesFrom == FromCatalog || (G::allMetadataAttempted && !buildingFilters))) {
        const bool isAltModifier = event->modifiers() & Qt::AltModifier;
        const bool isShiftModifier = event->modifiers() & Qt::ShiftModifier;
        const Qt::CheckState now = item->checkState(0);
        /* Handled here, before the base class, for the same reason as Opt+click: the base
           class would toggle the clicked checkbox as well and we would be fighting it for
           the state we just set. */
        /*  SWALLOW THE RELEASE TOO on every path that has already settled the state
            here. QAbstractItemView emits itemClicked from the RELEASE, against the index
            it still has pressed, and itemClickedSignal then treats it as a click on the
            item's text and toggles the box a second time. On a Shift+range that put the
            clicked item back on after the range had just cleared it -- the reported
            "item1 remained checked" -- and on every one of these paths it ran MW::filterChange
            a SECOND time over the whole model, which is filtration the user waits for
            twice to arrive where they already were. */
        /* Cmd/Ctrl+Opt/Alt+click SOLOS the item: it alone is included and every other
           filter is cleared. Checked before plain Opt+click, which excludes. With Shift
           on a Folders row it is THIS FOLDER ONLY: the folders inside it are excluded
           too (Filters::excludeSubfolders), and the same click again TOGGLES it off
           (clearThisFolderOnly). Elsewhere Shift adds nothing. */
        if (isAltModifier && isCtrlModifier) {
            const bool folderOnly = isShiftModifier && categoryOf(item) == folders;
            if (folderOnly && isThisFolderOnly(item)) clearThisFolderOnly(item);
            else emit filterOnlyItemRequested(item, folderOnly);
            swallowNextRelease = true;
            return;
        }
        if (isShiftModifier && !isAltModifier && applyRangeCheck(item)) {
            swallowNextRelease = true;
            return;
        }
        if (isAltModifier) {
            setItemFilterState(item, now == Qt::PartiallyChecked ? Qt::Unchecked
                                                                 : Qt::PartiallyChecked);
            swallowNextRelease = true;
            return;
        }
        /*  A PLAIN CLICK ALSO UNDOES "THIS FOLDER ONLY". Otherwise it would uncheck the
            folder and leave each folder in it excluded -- a filter nobody asked for, and
            the user would have to find and clear every one. Read from the checks, as
            the Shift+Cmd+Opt toggle is, so a hand-built one clears the same way. */
        if (!isShiftModifier && !isCtrlModifier && now == Qt::Checked
            && categoryOf(item) == folders && isThisFolderOnly(item)) {
            clearThisFolderOnly(item);
            swallowNextRelease = true;
            return;
        }
        if (now == Qt::PartiallyChecked) {
            /* Without this, Qt's own two-state toggle turns an exclusion into an
               inclusion -- the opposite of what the user asked for -- and there would be
               no way to simply clear one. */
            setItemFilterState(item, Qt::Unchecked);
            swallowNextRelease = true;
            return;
        }
    }

    /*  THE any/all LABEL on the Keywords header is a control, not part of the header's
        expand/collapse target. */
    if (isLeftBtn && isHdr && item == keywords && idx.column() == 2) {
        setKeywordsMatchAll(!keywordsMatchAll());
        swallowNextRelease = true;
        return;
    }

    if (isLeftBtn && isHdr && isValid /*&& notIndentation*/) {
        hdrJustClicked = true;
        /*  SOLO APPLIES AT BOTH LEVELS. Opening a group closes the other groups;
            opening a category closes the other categories (collapseCategories leaves
            the groups as they are). Closing a group only closes that one. Cmd/Ctrl
            opts out, as it does for categories. */
        if (isGroup) {
            if (isExpanded(idx)) collapse(idx);
            else {
                if (isSolo && !isCtrlModifier)
                    for (const Group &g : std::as_const(groups))
                        if (g.item != item && g.item->isExpanded())
                            g.item->setExpanded(false);
                expand(idx);
            }
        }
        else if (isSolo && !isCtrlModifier) {
            if (isExpanded(idx)) {
                bool otherHdrWasExpanded = otherHdrExpanded(idx);
                collapseCategories();
                if (otherHdrWasExpanded) expand(idx);
            }
            else {
                collapseCategories();
                expand(idx);
            }
        }
        else {
            isExpanded(idx) ? collapse(idx) : expand(idx);
        }
        // set decoration
        syncHeaderIcons();
        /*  NOT PASSED ON. Under a group a category is nested, and the base class
            treats a press in its branch area as a click on the expand control and
            toggles it a second time -- undoing the toggle just made. */
        return;
    }
    else {
        hdrJustClicked = false;
    }

    QTreeWidget::mousePressEvent(event);
}

void Filters::drawBranches(QPainter *painter, const QRect &rect,
                           const QModelIndex &index) const
{
/*
    NO BRANCH ARROW ON A HEADER. A group or category header draws its own arrow as its
    icon; under a group a category is nested, and the stylesheet's branch arrow would
    draw a second one beside it. Not QTreeWidgetItem::DontShowIndicator: that makes
    the model report the header as CHILDLESS, and the view then refuses to expand it.
*/
    const QTreeWidgetItem *item = itemFromIndex(index);
    if (isGroupHeader(item) || isCategoryHeader(item)) return;

    const int dx = branchShift(item);
    if (dx != 0) {
        painter->save();
        painter->translate(dx, 0);
        QTreeWidget::drawBranches(painter, rect, index);
        painter->restore();
        return;
    }
    QTreeWidget::drawBranches(painter, rect, index);
}

int Filters::branchShift(const QTreeWidgetItem *item) const
{
/*
    A CATEGORY'S FIRST-LEVEL ITEMS PUT THEIR ARROW UNDER THE HEADER'S. The header's
    arrow is its ICON, drawn inside its cell; an item's arrow is the stylesheet's branch
    glyph, centred in the last indentation slot of the branch area -- several pixels to
    the left, so a nested category (Folders, Collections, Queries, Keywords) showed a
    column of arrows that did not line up with the header above them. The glyph is
    shifted so its centre is the header icon's centre.

    EVERY DEPTH TAKES THE SAME SHIFT, so each level's arrows sit exactly one indentation
    right of their parent's. Shifting the first level alone left a child's arrow 8 px
    from its parent's instead of 14. contentShift moves each row's checkbox right by
    the same amount, so no arrow reaches the checkbox of its own row.

    A first-level item's last slot ends where its cell begins: the header's cell left
    plus one indentation. Shared with expanderHitRect, so the arrow clicked is the arrow
    drawn.
*/
    if (item == nullptr || isGroupHeader(item) || isCategoryHeader(item)) return 0;
    QTreeWidgetItem *cat = categoryOf(item);
    if (cat == nullptr) return 0;
    const QRect hdrCell = visualRect(indexFromItem(cat, 0));
    const int slotCentre = hdrCell.left() + indentation - indentation / 2;
    // one indentation right of the header's arrow, as a category's is of its group's
    return headerIconRect(cat).center().x() + indentation - slotCentre;
}

int Filters::contentShift(const QModelIndex &index) const
{
/*
    See the declaration. checkGap past the arrow wherever branchShift puts it -- the
    gap the unshifted layout had -- and the same for every row of a category, arrow or
    not, so the boxes form one column.
*/
    if (index.column() != 0 || !(index.flags() & Qt::ItemIsUserCheckable)) return 0;
    return qMax(0, branchShift(itemFromIndex(index))) + checkGap;
}

QRect Filters::headerIconRect(const QTreeWidgetItem *header) const
{
/*
    The header's arrow (its icon) as the delegate paints it -- see
    FiltersDelegate::decorationRect.
*/
    const QModelIndex idx = indexFromItem(header, 0);
    QStyleOptionViewItem opt;
    initViewItemOption(&opt);
    opt.rect = visualRect(idx);
    return static_cast<FiltersDelegate *>(itemDelegate())->decorationRect(opt, idx);
}

QRect Filters::expanderHitRect(QTreeWidgetItem *item) const
{
/*
    See the declaration. The target is the arrow's indentation-wide slot, padded a few
    pixels on the left and top-to-bottom of the row -- a forgiving target -- but CUT OFF
    before the checkbox (cell start + contentShift), so the two can never overlap
    however the arrow is shifted.
*/
    if (item == nullptr) return QRect();
    const QRect cell = visualRect(indexFromItem(item, 0));
    if (!cell.isValid()) return QRect();

    if (isGroupHeader(item) || isCategoryHeader(item)) {
        const QRect deco = headerIconRect(item);
        return QRect(deco.left() - 3, cell.top(), deco.width() + 6, cell.height());
    }
    if (item->childCount() == 0) return QRect();

    const QRect branch(cell.left() - indentation, cell.top(), indentation, cell.height());
    const int centre = branch.right() + 1 - indentation / 2 + branchShift(item);
    const int left = centre - indentation / 2 - 3;
    const int boxLeft = cell.left() + contentShift(indexFromItem(item, 0));
    const int right = qMin(centre + indentation / 2 + 2, boxLeft - 1);
    return QRect(QPoint(left, cell.top()), QPoint(right, cell.bottom()));
}

bool Filters::overExpander(const QPoint &p, QTreeWidgetItem **item) const
{
    QTreeWidgetItem *it = itemAt(p);
    const bool hit = it != nullptr && expanderHitRect(it).contains(p);
    if (item) *item = hit ? it : nullptr;
    return hit;
}

void Filters::mouseMoveEvent(QMouseEvent *event)
{
/*
    A POINTING HAND OVER AN EXPAND ARROW, so the arrow reads as its own control and not
    as part of the checkbox row it sits on. Set on the viewport, which is what the
    cursor is over.
*/
    if (overExpander(event->pos())) viewport()->setCursor(Qt::PointingHandCursor);
    else viewport()->unsetCursor();
    QTreeWidget::mouseMoveEvent(event);
}

void Filters::mouseDoubleClickEvent(QMouseEvent *event)
{
/*
    A QUICK SECOND CLICK ON AN ARROW IS ANOTHER ARROW CLICK. Qt delivers it as a
    double-click, not a press, so mousePressEvent never sees it -- and the base class
    would hand it to the checkbox (or expand/collapse a second time via
    expandsOnDoubleClick). Toggle once more, as the click the user made.

    A double-click in the BLANK area below the rows does what the context menu's
    "Expand checked filters" does: show only what is filtering.
*/
    if (event->button() == Qt::LeftButton && !indexAt(event->pos()).isValid()) {
        if (!buildingFilters) expandCheckedFilters();
        return;
    }
    QTreeWidgetItem *arrowItem = nullptr;
    if (event->button() == Qt::LeftButton && overExpander(event->pos(), &arrowItem)
        && !isGroupHeader(arrowItem) && !isCategoryHeader(arrowItem)) {
        arrowItem->setExpanded(!arrowItem->isExpanded());
        swallowNextRelease = true;
        return;
    }
    QTreeWidget::mouseDoubleClickEvent(event);
}

void Filters::mouseReleaseEvent(QMouseEvent * event)
{
/*
    Ignore header clicks if solo mode, which can change the row under
    the cursor point between press and release.
*/
    if (G::isLogger) G::log("Filters::mouseReleaseEvent");
    if (swallowNextRelease) {
        swallowNextRelease = false;
        return;
    }
    if (!hdrJustClicked) QTreeWidget::mouseReleaseEvent(event);
}

void Filters::howThisWorks()
{
/*
    ONE HELP WINDOW FOR THE WHOLE PANEL. The query grammar lives here too -- brackets,
    precedence and two spellings of NOT are more than the Search row's tooltip holds, and
    a second ? beside the row would ask the user to guess which one answers their
    question. The ? in the Filters title bar is where someone looking at the panel looks.
*/
    if (G::isLogger) G::log("Filters::howThisWorks");
    QRect r = QRect(mapToGlobal(QPoint(0, 0)), size());
    new HtmlWindow("Winnow - How filters work",
                   ":/Docs/filtershelp.html",
                   QSize(720, 640), r, window());
}

void Filters::editSearchText()
{
/*
    Open the editor on the Search row -- what F2 lands on, in either scope.

    The category is expanded and scrolled to first: the row is an ordinary tree item, so
    an editor opened on a collapsed or scrolled-away category is an editor the user
    cannot see, which is exactly what the shortcut felt like while the category was
    hidden behind the panel's own search box.
*/
    if (G::isLogger) G::log("Filters::editSearchText");
    search->setHidden(false);
    expandItem(search);
    scrollToItem(search);
    editItem(searchTrue, 0);
}

QString Filters::diagnostics()
{
    if (G::isLogger) G::log("Filters::diagnostics");

    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << Utilities::centeredRptHdr('=', "Filters Diagnostics");

    rpt << "\n\n";
    rpt << "Filters:\n";
    int catWidth = 30;
    int itemWidth = 40;
    int chkWidth = 9;
    int countWidth = 17;
    // column headers
    rpt.setFieldAlignment(QTextStream::AlignLeft);
    rpt.setFieldWidth(catWidth);
    rpt << "Category";
    rpt.setFieldWidth(itemWidth);
    rpt << "Item";
    rpt.setFieldWidth(chkWidth);
    rpt << "Checked";
    rpt.setFieldWidth(countWidth);
    rpt.setFieldAlignment(QTextStream::AlignRight);
    rpt << "Filtered Count" << "Unfiltered Count";
    rpt << "\n";
    rpt.reset();
    // data
    QTreeWidgetItemIterator it(this);
    while (*it) {
        if (isFilterItem(*it) /*&& (*it) != searchTrue*/) {
            rpt.setFieldAlignment(QTextStream::AlignLeft);
            rpt.setFieldWidth(catWidth);
            rpt << (*it)->parent()->text(0);
            rpt.setFieldWidth(itemWidth);
            rpt << (*it)->text(0);
            rpt.setFieldWidth(chkWidth);
            rpt << QVariant((*it)->checkState(0) == Qt::Checked).toString();
            rpt.setFieldAlignment(QTextStream::AlignRight);
            rpt.setFieldWidth(countWidth);
            rpt << (*it)->data(2, Qt::EditRole).toString();
            rpt << (*it)->data(3, Qt::EditRole).toString();
            rpt << "\n";
        }
        ++it;
    }




    return reportString;
}
