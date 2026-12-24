#include "Main/mainwindow.h"
#include "Develop/Layers/shapetool.h"
#include "Develop/Layers/texttool.h"
#include "Utilities/startuptrace.h"
#include "Utilities/resizegrip.h"
#include "Utilities/startupwindow.h"
#include "Develop/bodybaselinelearner.h"
#include "Develop/Layers/layerassets.h"     // Trim, on leaving Develop
#include "Develop/decodecompare.h"
#include "Develop/CameraMatch/cameramatchsheet.h"
#include "Utilities/versionkey.h"
#include "File/clouddownload.h"
#include "Utilities/cloudroots.h"
#include "Utilities/cloudthumbs.h"
#include "Main/thumbsizecontrol.h"
#include "Main/rightedgepin.h"
#include <QDir>
#include <QStandardPaths>
#include "Datamodel/emptyfolders.h"
#ifdef Q_OS_LINUX
#include "Utilities/linux.h"
#endif
#include "Develop/lensdb.h"
#ifdef Q_OS_MAC
#include <execinfo.h>
#endif
#include "Main/catalogenumerate.h"
#include "Utilities/volumemonitor.h"
#include "Utilities/panelprobe.h"
#include "Utilities/editprogress.h"
#include "ImageFormats/Tiff/tiffthumbembedder.h"
#include "Utilities/displaycolor.h"
#include "Utilities/titlebar.h"
#include "Metadata/keywordpaths.h"
#include "Main/keywordsuggester.h"
#include "Datamodel/keywordauditstore.h"
#include "Cache/pathkey.h"
#include "Cache/pipelinecounters.h"
#include "Views/libtree.h"
#include "Develop/workingimagecache.h"
#include "ImageFormats/Raw/applerawdecode.h"
#include "ImageFormats/Raw/pmrid.h"
#include "Utilities/fileops.h"
#include "Utilities/gradientheader.h"
#include "Views/keywordspanelmenu.h"
#include "Cache/devpreviewcache.h"
#include "Datamodel/userdb.h"
#include "File/netfetch.h"
#include "Utilities/netservers.h"

void MW::initialize()
{
    if (G::isLogger || G::isFlowLogger) G::log("MW::initialize");
    // connect(this, &QWindow::windowStateChanged, this, &MW::onWindowStateChanged);

    setWindowTitle(winnowWithVersion);
    G::stop = false;
    G::removingFolderFromDM = false;
    G::isProcessingExportedImages = false;
    G::isInitializing = true;
    G::isModifyingDatamodel = false;
    G::isEmbellish = false;
    G::actDevicePixelRatio = 1;
    G::dpi = 72;
    G::ptToPx = G::dpi / 72;
    #ifdef  Q_OS_WIN
    G::ptToPx *= 1.2;
    #endif
    G::isSlideShow = false;
    stopped["MetaRead"] = true;
    stopped["ImageCache"] = true;
    stopped["BuildFilters"] = true;
    workspaces = new QList<WorkspaceData>;
    recentFolders = new QStringList;
    ingestHistoryFolders = new QStringList;
    hasGridBeenActivated = true;
    wasThumbDockVisible = true;

    // drag text not used but keep as example
    // dragLabel->setWindowFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint);
    // dragLabel->setAttribute(Qt::WA_TranslucentBackground);
    // dragLabel->setStyleSheet("background: rgba(0, 0, 0, 150); color: white; padding: 5px; border-radius: 5px;");
    // dragLabel->hide();

    // window
    isDragDrop = false;
    setAcceptDrops(true);
    setMouseTracking(true);
    QString msg;

    // status bar buttons / labels
    modifyImagesBtn = new BarBtn();
    msg = "Toggle on/off to permit modify images.";
    modifyImagesBtn->setToolTip(msg);
    connect(modifyImagesBtn, &BarBtn::clicked, this, &MW::toggleModifyImagesClick);

    panToFocusToggleBtn = new BarBtn();
    msg = "Toggle \"Pan To Predicted Focus\" on/off.  Mouse click or shortcut Shift+Z";
    panToFocusToggleBtn->setToolTip(msg);
    connect(panToFocusToggleBtn, &BarBtn::clicked, this, [this]() { panFocusToggleAction->trigger(); });

    reverseSortBtn = new BarBtn();
    reverseSortBtn ->setToolTip("Toggle sort direction: Mouse click or shortcut Opt/Alt + S");
    connect(reverseSortBtn, &BarBtn::clicked, this, &MW::toggleSortDirectionClick);

    useRawBtn = new BarBtn();
    msg = "Toggle \"Decode Raw\" on/off.";
    useRawBtn->setToolTip(msg);
    connect(useRawBtn, &BarBtn::clicked, this, &MW::toggleUseRawClick);

    filterStatusLabel = new QLabel;
    filterStatusLabel->setToolTip("The images have been filtered");

    subfolderStatusLabel = new QLabel;
    subfolderStatusLabel->setToolTip("Showing contents of all subfolders");

    rawJpgStatusBtn = new BarBtn();
    rawJpgStatusBtn->setToolTip("Toggle \"Combine Raw+Jpg\" on/off.  Shortcut: Opt/Alt + J");
    connect(rawJpgStatusBtn, &BarBtn::clicked, this, [this]() {
        combineRawJpgAction->toggle();  // flip checked state without re-emitting triggered
        setCombineRawJpg();
    });
    slideShowStatusLabel = new QLabel;
    slideShowStatusLabel->setToolTip("Slideshow is active");
    slideCount = 0;

    prevCentralView = 0;
    slideshowRandomHistoryStack = new QStack<QString>;
    scrollRow = 0;
    sortColumn = G::NameColumn;
    isReverseSort = false;

    // Initialize G::relay
    G::relay = new G::SignalRelay(this);
    // Connect the relay signal to the updateStatus slot
    connect(G::relay, &G::SignalRelay::updateStatus, this, &MW::updateStatus);
    connect(G::relay, &G::SignalRelay::showPopUp, this, &MW::showPopUp);

    // Temp until resolve tiff decoding crash issues with some compression methods
    #ifdef  Q_OS_WIN
    G::useMyTiff = true;
    #endif

    /* Qt logging categories are silenced in one place, in main(), because
       setFilterRules REPLACES the rules set by any earlier call rather than
       adding to them: a second call here would re-enable everything main()
       turned off (that is how the qtiff messages came back). */
}

void MW::setupPlatform()
{
    if (G::isLogger) G::log("MW::setupPlatform");
    #ifdef Q_OS_LINUX
        G::actDevicePixelRatio = 1;
        setWindowIcon(QIcon(":/images/winnow.png"));
        Linux::availableMemory();
        G::trash = "Trash";
    #endif
    #ifdef Q_OS_WIN
        setWindowIcon(QIcon(":/images/winnow.png"));
        Win::collectScreensInfo();
        Win::availableMemory();
        G::trash = "Recycle Bin";
    #endif
    #ifdef Q_OS_MAC
        setWindowIcon(QIcon(":/images/winnow.icns"));
        Mac::availableMemory();
        G::trash = "Trash";
    #endif

    // Scale memoryAbortMB to host RAM. Must run before MetaRead start and
    // the GUI memory watchdog so the cap is correct on first read.
    quint64 totalMB = 0;
    #ifdef Q_OS_MAC
        totalMB = static_cast<quint64>(Mac::totalMemoryMB());
    #elif defined(Q_OS_WIN)
        totalMB = Win::totalMemoryMB();
    #elif defined(Q_OS_LINUX)
        totalMB = Linux::totalMemoryMB();
    #endif
    if (totalMB > 0) G::memoryAbortMB = G::computeMemoryAbortMB(totalMB);
    /*
    qDebug().nospace() << "MW::setupPlatform Memory: total=" << totalMB
                       << " MB, available=" << G::availableMemoryMB
                       << " MB, abortMB=" << G::memoryAbortMB;
                          // */
}

void MW::checkRecoveredGeometry(const QRect &availableGeometry, QRect *restoredGeometry,
                                int frameHeight)
{
/*
    Not being used.
*/
    // compare with restored geometry's height increased by frameHeight
    const int height = restoredGeometry->height() + frameHeight;

    // Step 1: Resize if necessary:
    // make height / width 2px smaller than screen, because an exact match would be fullscreen
    if (availableGeometry.height() <= height)
        restoredGeometry->setHeight(availableGeometry.height() - 2 - frameHeight);
    if (availableGeometry.width() <= restoredGeometry->width())
        restoredGeometry->setWidth(availableGeometry.width() - 2);

    // Step 2: Move if necessary:
    // Construct a rectangle from restored Geometry adjusted by frameHeight
    const QRect restored = restoredGeometry->adjusted(0, -frameHeight, 0, 0);

    // Return if restoredGeometry (including frame) fits into screen
    if (availableGeometry.contains(restored))
        return;

    // (size is correct, but at least one edge is off screen)

    // Top out of bounds => move down
    if (restored.top() <= availableGeometry.top()) {
        restoredGeometry->moveTop(availableGeometry.top() + 1 + frameHeight);
    } else if (restored.bottom() >= availableGeometry.bottom()) {
        // Bottom out of bounds => move up
        restoredGeometry->moveBottom(availableGeometry.bottom() - 1);
    }

    // Left edge out of bounds => move right
    if (restored.left() <= availableGeometry.left()) {
        restoredGeometry->moveLeft(availableGeometry.left() + 1);
    } else if (restored.right() >= availableGeometry.right()) {
        // Right edge out of bounds => move left
        restoredGeometry->moveRight(availableGeometry.right() - 1);
    }
}

void MW::createCentralWidget()
{
    if (G::isLogger) G::log("MW::createCentralWidget");
    // centralWidget required by ImageView/CompareView constructors
    /* A FrameLineBox: the central widget is bordered by the frameLine like every panel,
       its pages inset by the line (the layout honours the box's contents margins). */
    centralWidget = new FrameLineBox(this);
    centralWidget->setObjectName("centralWidget");
    // stack layout for loupe, table, compare and grid displays
    centralLayout = new QStackedLayout;
    centralLayout->setContentsMargins(0, 0, 0, 0);
}

void MW::setupCentralWidget()
{
    if (G::isLogger) G::log("MW::setupCentralWidget");
    welcome = new QScrollArea;
    Ui::welcomeScrollArea ui;
    ui.setupUi(welcome);

    centralLayout->addWidget(imageView);        // 0
    centralLayout->addWidget(videoView);        // 1
    centralLayout->addWidget(compareImages);    // 2
    centralLayout->addWidget(tableView);        // 3
    centralLayout->addWidget(gridView);         // 4
    centralLayout->addWidget(welcome);          // 5 first time open program tips
    centralLayout->addWidget(messageView);      // 6
    centralLayout->addWidget(blankView);        // 7

    /*  WHO TOOK THE MESSAGE AWAY (G::isPerfProbe, i.e. Winnow --perfprobe). During a
        load the central widget shows the progress message; something was switching it to
        a view mid-load and the message "blanked". Headless runs could not reproduce it,
        so every page change while a load is running is printed with its call stack --
        one real session names the caller. The stack is macOS only; Windows prints the
        change without it. */
    connect(centralLayout, &QStackedLayout::currentChanged, this, [this](int page){
        if (!G::isPerfProbe || !G::isLoadRunning) return;
        QString trace;
#ifdef Q_OS_MAC
        void *frames[14];
        const int n = backtrace(frames, 14);
        if (char **names = backtrace_symbols(frames, n)) {
            for (int i = 1; i < n; ++i) trace += QString("\n      ") + names[i];
            free(names);
        }
#endif
        qDebug().noquote() << "[PERF] CENTRAL page ->" << page << " mode =" << G::mode
                           << " loadCurtainUp =" << loadCurtainUp << trace;
    });

    /* The Map module's page (MapTab). Built here, not with the other views, because it
       needs the Selection (createSelection) to hand its clicks to. */
    mapView = new MapView(centralWidget, dm);
    centralLayout->addWidget(mapView);          // 8
    connect(mapView, &MapView::selectRows, sel, &Selection::selectRows);
    connect(mapView, &MapView::filterToPin, this, &MW::applyMapPinFilter);
    connect(mapView, &MapView::geotagRequested, this, &MW::geotagRows);
    connect(mapView, &MapView::openInLoupe, this, [this]() { requestView(CvLoupe); });
    connect(mapView, &MapView::openPreferences, this, [this]() { preferences("MapHeader"); });
    connect(mapView, &MapView::styleChosen, this, [this](const QString &key) {
        mapStyle = key;
        applyMapProvider();
    });
    applyMapProvider();
    // the view the map had at the last quit (MW::writeSettings)
    if (settings->contains("mapZoom"))
        mapView->setView(settings->value("mapLat").toDouble(),
                         settings->value("mapLon").toDouble(),
                         settings->value("mapZoom").toDouble());
    wirePlacesToMap();          // the Places dock was built first (createDocks)

    centralWidget->setLayout(centralLayout);
    setCentralWidget(centralWidget);

    /* No frameLine around the loupe: the image runs to the edge of the central widget.
       Every other page keeps the border. Follows the page, so all the setCurrentIndex
       call sites are covered. */
    auto syncCentralFrame = [this](int index) {
        if (auto *box = qobject_cast<FrameLineBox*>(centralWidget))
            box->setSides(index == LoupeTab ? Qt::Edges()
                                            : Qt::TopEdge | Qt::LeftEdge |
                                              Qt::RightEdge | Qt::BottomEdge);
    };
    connect(centralLayout, &QStackedLayout::currentChanged, this, syncCentralFrame);
    syncCentralFrame(centralLayout->currentIndex());
}

void MW::createFilterView()
{
    if (G::isLogger) G::log("MW::createFilterView");
    /*
    // G::fontSize req'd for row heights in filter view
    if (G::settings->contains("fontSize"))
       G::fontSize = G::settings->value("fontSize").toString();
    else
       G::fontSize = 12;
    */
    filters = new Filters(this);
    filters->setObjectName("Filters");
    filters->applyCss(G::css);      // G::panelFontSize, same as Folders

    /* Not using SIGNAL(itemChanged(QTreeWidgetItem*,int) because it triggers
       for every item in Filters */
    connect(filters, &Filters::filterChange, this, &MW::filterChange);
    /*  After MW::filterChange, so LibTree shows the folder filter the panel now holds --
        whichever of the two views the change was made in. */
    connect(filters, &Filters::filterChange, this, [this] { syncLibTreeFromFilters(); });
}

void MW::createDataModel()
{
    if (G::isLogger) G::log("MW::createDataModel");
    icd = new ImageCacheData(this);
    metadata = new Metadata;
    filters->setVideoFormats(metadata->videoFormats);  // File types: Images / Videos
    progress = new Progress(this);

    // loadSettings not run yet
    if (isSettings && settings->contains("combineRawJpg"))
        combineRawJpg = settings->value("combineRawJpg").toBool();
    else combineRawJpg = false;
    G::combineRawJpg = combineRawJpg;

    dm = new DataModel(nullptr, metadata, filters, combineRawJpg);

    // enable global access to datamodel
    G::setDM(dm);

    // picks saved at the last close, restored as their folders load (MW::restoreSavedPicks)
    loadSavedPicks();

    if (settings->contains("showThumbNailSymbolHelp"))
        dm->showThumbNailSymbolHelp = settings->value("showThumbNailSymbolHelp").toBool();
    else dm->showThumbNailSymbolHelp = true;

    connect(dm, &DataModel::stop, this, &MW::stop, Qt::BlockingQueuedConnection);
    connect(dm, &DataModel::folderChange, this, &MW::folderChanged);
    connect(filters, &Filters::searchStringChange, dm, &DataModel::searchStringChange);
    connect(filters, &Filters::mergeUnfiledKeyword, this, &MW::mergeUnfiledKeyword);
    connect(filters, &Filters::filterOnRequested, this, &MW::filterOnColumn);
    connect(filters, &Filters::filterOnlyItemRequested, this, &MW::filterOnlyItem);
    connect(filters, &Filters::moveImagesToFolderRequested, this, &MW::moveImagesToFolder);
    // Library: a Folders row's Rename / Move / Move to trash (Filters::addFolderActions)
    connect(filters, &Filters::renameFolderRequested, this, &MW::renameLibraryFolder);
    connect(filters, &Filters::newFolderRequested, this, &MW::newLibraryFolder);
    // the empty folders made in the Library in earlier sessions (userdata.db)
    if (!QStandardPaths::isTestModeEnabled()) {
        EmptyFolders::Open();
        filters->setEmptyFolders(EmptyFolders::Paths());
    }
    connect(filters, &Filters::revealFolderRequested, this, &MW::revealInFileBrowser);
    connect(filters, &Filters::moveFolderRequested, this, &MW::moveLibraryFolder);
    connect(filters, &Filters::trashFolderRequested, this, &MW::trashLibraryFolder);
    connect(filters, &Filters::scanFolderRequested, this, &MW::scanLibraryFolder);
    filters->catalogScanBlocked = [this](const QString &path) {
        return catalogScanBlockedReason(path);
    };
    connect(filters, &Filters::addBookmarkRequested, this, &MW::addBookmark);
    // a Folders drive row's Eject (Filters::addFolderActions)
    connect(filters, &Filters::ejectDriveRequested, this, &MW::ejectUsb);
    filters->isEjectable = [](const QString &root) { return UsbUtil::isEjectable(root); };
    filters->isBookmarked = [this](const QString &path) {
        return bookmarks && bookmarks->bookmarkPaths.contains(path);
    };
    connect(dm, &DataModel::updateClassification, this, &MW::updateClassification);
    // versions (virtual copies): a master re-read after the load -- see Main/mwversions.cpp
    connect(dm, &DataModel::versionsChanged, this, &MW::scheduleVersionReconcile);
    /* The bursts were worked out again: recount Filters > Bursts (Main/mwbursts.cpp). */
    connect(dm, &DataModel::burstsChanged, this, &MW::refreshBursts);
    connect(dm, &DataModel::versionValuesEdited, this, &MW::writeVersionValues);
    connect(dm, &DataModel::centralMsg, this, &MW::setCentralMessage);
    connect(dm, &DataModel::updateStatus, this, &MW::updateStatus);
    connect(dm, &DataModel::updateProgress, filters, &Filters::updateProgress);
    connect(dm, &DataModel::refreshViewsOnCacheChange, this, &MW::refreshViewsOnCacheChange);
    connect(dm, &DataModel::iconChunkResized, this, &MW::reloadIconChunk);

    connect(metadata, &Metadata::updateSidecarStatus, this, &MW::updateSidecarStatus);

    connect(this, &MW::updateCurrent, dm, &DataModel::setCurrentSF);
    connect(this, &MW::setValDm, dm, &DataModel::setValDm);
    connect(this, &MW::setValSf, dm, &DataModel::setValSf);

    buildFilters = new BuildFilters(this, dm, metadata, filters);

    // connect(this, &MW::abortBuildFilters, buildFilters, &BuildFilters::stop);
    // connect(buildFilters, &BuildFilters::stopped, this, &MW::aborted);
    // connect(buildFilters, &BuildFilters::addToDatamodel, dm, &DataModel::addMetadataForItem,
    //         Qt::BlockingQueuedConnection);
    connect(this, &MW::abortBuildFilters, buildFilters, &BuildFilters::abortProcessing);
    connect(buildFilters, &BuildFilters::updateProgress, filters, &Filters::updateProgress);
    /*  The build is the tail of a load and the central widget is still showing the load
        message for it, so each stage is reported there. Queued when it comes from the
        worker thread, direct when it comes from applyOps on the GUI thread -- either way
        MW::setCentralProgressMessage drops it unless the message pane is what the user is
        actually looking at. */
    connect(buildFilters, &BuildFilters::buildStage, this, [this](QString stage) {
        setCentralProgressMessage(loadedMsg() + "Building filters: " + stage + " ...");
    });
    connect(buildFilters, &BuildFilters::finishedBuildFilters, filters, &Filters::finishedBuildFilters);
    /*  A folder clicked in LibTree while the Library was loading is checked HERE and not
        where the build is asked for: BuildFilters::build starts a THREAD, so the Folders
        category has no items until the build's Done op has run on the GUI thread, which
        is what emits this. See MW::applyPendingLibraryFolderFilter. Then LibTree is
        re-synced: a rebuild re-creates the Folders category, and restore() may have put
        a folder filter back. */
    /*  First: a folder added to or removed from the loaded set rebuilt the categories,
        and the user's checks go back on before anything else reads them. */
    connect(buildFilters, &BuildFilters::finishedBuildFilters,
            this, &MW::restoreFiltersAfterFolderChange);
    connect(buildFilters, &BuildFilters::finishedBuildFilters,
            this, &MW::applyPendingLibraryFolderFilter);
    connect(buildFilters, &BuildFilters::finishedBuildFilters,
            this, &MW::syncLibTreeFromFilters);
    /*  AND THE UNFILED MARKING, for the same reason: the build runs on a THREAD, so the
        Keywords category has no items to mark until its Done op has run on the GUI
        thread. This is also what marks the panel on the FIRST folder of a session, when
        the vocabulary has never been pushed in. */
    connect(buildFilters, &BuildFilters::finishedBuildFilters,
            this, &MW::refreshFilterVocabMarking);
    /*  THE BUILD'S STAGE MESSAGE ENDS WITH THE BUILD. It is written to the message pane's
        label (see buildStage above), and normally the view covers that pane before
        anyone reads it. But when the result is EMPTY the pane IS the view: nullFiltration
        writes "No images in filter result.", and the count update that its filterChange
        starts then overwrote it with "Building filters: updating the panel ...", which
        stayed up for good. Connected after restoreFiltersAfterFolderChange, so it sees
        the filtration that restore applied. Behind the load curtain the stages went to
        the curtain, not the label. */
    connect(buildFilters, &BuildFilters::finishedBuildFilters, this, [this] {
        if (loadCurtainUp || centralLayout->currentIndex() != MessageTab) return;
        const QString shown = msg.msgLabel->text();
        if (!shown.contains("Building filters")
            && !shown.contains("Counting images per filter")) return;
        if (!showCentralMessageIfNoImages()) setCentralMessage(loadedMsg().trimmed());
    });
    /*  A build that cleared the categories and was then aborted leaves the tail of them
        empty with nothing to put them back -- the update that did the aborting fills only
        its own. Re-run it. */
    connect(buildFilters, &BuildFilters::abortedAfterClearing,
            this, &MW::rebuildAbortedFilters);
    connect(buildFilters, &BuildFilters::finishedBuildFilters,
            this, &MW::filterBuildCompleted);
    connect(buildFilters, &BuildFilters::updateFilterMenu, this, &MW::updateFilterMenu);
    connect(buildFilters, &BuildFilters::quickFilter, this, &MW::quickFilterComplete);
    connect(buildFilters, &BuildFilters::filterLastDay, this, &MW::filterLastDay);
    connect(buildFilters, &BuildFilters::searchTextEdit, this, &MW::searchTextEdit);
    connect(buildFilters, &BuildFilters::filterChange, this, &MW::filterChange);
}

void MW::createSelectionModel()
{
/*
    The application only has one selection model which is shared by ThumbView, GridView and
    TableView, insuring that each view is in sync, except when a view is hidden.
*/
    if (G::isLogger) G::log("MW::createSelectionModel");
    thumbView->setSelectionModel(dm->selectionModel);
    tableView->setSelectionModel(dm->selectionModel);
    tableView->frozenView->setSelectionModel(dm->selectionModel);
    gridView->setSelectionModel(dm->selectionModel);
}

void MW::createMetaRead()
{
/*
    When a new folder is selected the metadataReadThread is started to load all the
    metadata and thumbs for each image. If the user scrolls during the cache process then
    the metadataReadThread is restarted at the first visible thumb to speed up the
    display of the thumbs for the user.
*/
    if (G::isLogger) G::log("MW::createMDCache");

    // Runs multiple reader threads to load metadata and thumbnails
    metaRead = new MetaRead(this, dm, metadata, imageCache);

    /* MetaRead reads G::showCacheProgress directly (loaded in MW::loadSettings),
       so no per-instance progress flag needs setting here. */

    // Release MetaRead's navigation gate as soon as the awaited row decodes.
    // Wired here (not in createImageCache) because metaRead is created after imageCache.
    connect(imageCache, &ImageCache::setCached,
            metaRead, &MetaRead::onRowCached, Qt::QueuedConnection);

    // set a value in dm->sf proxy
    connect(metaRead, &MetaRead::setValDm, dm, &DataModel::setValDm);

    // cleanup icons outside icon chunk range
    connect(metaRead, &MetaRead::cleanupIcons, dm, &DataModel::clearIconsOutsideChunkRange);

    // loading image metadata into datamodel, okay to select
    connect(metaRead, &MetaRead::okToSelect, sel, &Selection::okToSelect);

    // selectCurrentIndex from MetaRead
    /*  MetaRead sends the proxy ROW; the index is built HERE, on the GUI thread,
        at the moment it is used. A QModelIndex carried across a queued
        connection was built on metaReadThread and could name a different row by
        the time it arrived. */
    connect(metaRead, &MetaRead::selectRow, sel,
            [this](int sfRow, int dmRow, bool clearSelection, int instance) {
        /*  Owed by a load the model has since left (see the signal): its rows are not
            this model's rows. The current load owes its own selection. */
        if (instance != dm->instance) {
            PipelineCounters::noteClash("MW selectRow (owed by a superseded load)");
            return;
        }
        /*  The IMAGE, where it is now: the dm row through the live proxy (see the
            signal). The snapshot's sfRow only when no dm row is known or it is no longer
            in the proxy (filtered out). */
        if (dmRow >= 0 && dmRow < dm->rowCount()) {
            const QModelIndex sfIdx = dm->sf->mapFromSource(dm->index(dmRow, 0));
            if (sfIdx.isValid()) sfRow = sfIdx.row();
        }
        if (sfRow >= 0 && sfRow < dm->sf->rowCount())
            sel->setCurrentIndex(dm->sf->index(sfRow, 0), clearSelection);
    }, Qt::QueuedConnection);

    // MetaRead thread abort (when MW::stop)
    connect(this, &MW::abortMetaRead, metaRead, &MetaRead::abortProcessing);

    // message metadata thread stopped when close Winnow
    // connect(metaRead, &MetaRead::stopped, this, &MW::aborted);

    // message metadata reading completed
    connect(metaRead, &MetaRead::done, this, &MW::folderChangeCompleted);

    // a Reader found a stale embedded JPEG thumbnail (Main/mwstalethumbs.cpp)
    connect(metaRead, &MetaRead::staleEmbeddedThumb, this, &MW::noteStaleEmbeddedThumb,
            Qt::QueuedConnection);

    /*  SCROLL-IN VERIFICATION. Rows filled from the local index are never opened, so
        nothing checks them against their files; this stats the ones the user can
        actually see and says which the catalog can no longer vouch for. See
        Cache/scrollverify.h. */
    scrollVerify = new ScrollVerify(dm, metadata, this);
    connect(scrollVerify, &ScrollVerify::rowsAreStale, this, &MW::refreshStaleRows);
    connect(dm, &DataModel::folderChange, scrollVerify, [this](bool){ scrollVerify->reset(); });

    /*  Drives coming and going: the Library's offline rows follow the mount table rather
        than waiting for the next reload. Windows' device events are forwarded to it
        below, where WinNativeEventFilter is made. */
    volumeMonitor = new VolumeMonitor(this);
    connect(volumeMonitor, &VolumeMonitor::volumesChanged, this, &MW::onVolumesChanged);

    // update statusbar metadata active light
    connect(metaRead, &MetaRead::runStatus, this, &MW::updateMetadataThreadRunStatus);

    // update filters MetaRead progress
    connect(metaRead, &MetaRead::updateProgressInFilter, filters, &Filters::updateProgress);

    // update loading metadata in statusbar
    connect(metaRead, &MetaRead::updateProgressInStatusbar, this,
            [this](int item, int items, QColor color) {
                // Named for the ingest probe -- see catalogScanner::status below.
                IngestProbe::Scope _ip("metaRead::updateProgressInStatusbar");
                progress->updateProgress(progressMetaReadRow, item, items, color);
            });

    // memory overrun guardrail: surface a critical dialog and abort the
    // in-flight folder load when MetaRead's footprint probe trips.
    connect(metaRead, &MetaRead::memoryOverrun,
            this, &MW::onMemoryOverrun, Qt::QueuedConnection);

    // same path for the DataModel hot-path probe (fires from the GUI thread
    // when buried processing queued addMetadataForItem events).
    connect(dm, &DataModel::memoryOverrun,
            this, &MW::onMemoryOverrun, Qt::QueuedConnection);

    metaRead->metaReadThread.start();
}

void MW::createCatalogScanner()
{
/*
    The background scan over the user's designated roots. It owns its own low-priority
    thread (Main/catalogscanner.h), so nothing here belongs on the GUI thread but the
    signal wiring.
*/
    if (G::isLogger) G::log("MW::createCatalogScanner");

    catalogScanner = new CatalogScanner;

    /* Images Winnow creates in the catalog scope are indexed as they appear, not at the
       next scan. See MW::catalogCreatedFiles. */
    FileOps::setCreatedHook([this](const QStringList &paths) {
        catalogCreatedFiles(paths);
    });
    connect(catalogScanner, &CatalogScanner::filesIndexed, this, [this](int indexed) {
        IngestProbe::Scope _ip("catalogScanner::filesIndexed");
        if (indexed) refreshLibraryAfterCatalogChange();
    }, Qt::QueuedConnection);

    connect(catalogScanner, &CatalogScanner::progress, this,
            [this](const CatalogScanProgress &p) {
        /*  A lambda with MW as its context object is a QEvent::MetaCall ON MW, exactly
            like a slot -- so it needs its own Scope or the ingest probe's slot tally
            cannot see it, and a stall lands as an unattributed MW(MW)/MetaCall. */
        IngestProbe::Scope _ip("catalogScanner::progress");
        /*  THE ROW'S LABEL STAYS "Scanning for changes", like every other row's. The counts and
            the time left changed four times a second, and a changing label resizes
            Progress's shared text column and rebuilds EVERY row's bar -- the Image
            Cache and Metadata bars were wiped on each report -- while the container
            clipped the label before the estimate. The detail is the row's tooltip,
            and Manage Catalog shows it in full. */
        const QLocale loc;
        QString tip;
        if (p.phase == CatalogScanProgress::Checking)
            tip = QString("Scanning for changes: checking folders, %1 of %2")
                      .arg(loc.toString(p.done), loc.toString(p.total));
        else
            tip = QString("Scanning for changes: indexing %1 of %2 images")
                      .arg(loc.toString(p.done), loc.toString(p.total));
        tip += " · " + catalogFormatEta(p.etaSecs)
               + (p.etaSecs < 0 ? "" : " left");
        if (p.paused) tip = "Scanning for changes: paused while a folder loads\n" + tip;
        if (progress) {
            progress->setRowToolTip(progressCatalogRow, tip);
            if (p.total > 0)
                progress->updateProgress(progressCatalogRow, p.done, p.total,
                                         G::progressCatalogColor);
        }
        if (catalogRootsDlg) catalogRootsDlg->setScanProgress(p);
    }, Qt::QueuedConnection);

    // JPEGs a scan indexed with a stale embedded thumbnail (Main/mwstalethumbs.cpp)
    connect(catalogScanner, &CatalogScanner::staleEmbeddedThumbs,
            this, &MW::noteStaleEmbeddedThumbs, Qt::QueuedConnection);
    connect(catalogScanner, &CatalogScanner::finished, this,
            [this](int scanned, int indexed, int unreadable,
                   int newFolders, int demoted, bool aborted) {
                Q_UNUSED(scanned)
                /* The figure itself now lives in the catalog (a stub row per file); this
                   is only for the log, where a scan that indexed nothing and skipped
                   twenty files is a different event from one that found nothing to do. */
                Q_UNUSED(unreadable)
                if (progress) {
                    progress->clearProgress(progressCatalogRow);
                    progress->setRowToolTip(progressCatalogRow, QString());
                }
                /*  WHAT A NEXT LAUNCH SHOULD DO, saved now. A complete pass, or one
                    the user stopped, is not resumed; one that ended any other way (the
                    object torn down under it) is. The uncatalogable count only means
                    anything from a complete pass, which saw every folder. */
                const CatalogScanStats st = catalogScanner->lastStats();
                /* ...and only from a pass over the WHOLE scope: a scan of one appended
                   folder counts that folder's twins, not the library's. */
                if (!aborted && !catalogScanPartial)
                    catalogUncatalogable = st.zeroByte + st.collisions;
                catalogScanPartial = false;
                catalogScanIncomplete = aborted && !catalogScanUserStopped;
                catalogScanUserStopped = false;
                if (settings) {
                    settings->setValue("catalogScanIncomplete", catalogScanIncomplete);
                    settings->setValue("catalogUncatalogable", catalogUncatalogable);
                }
                if (catalogView) catalogView->setScanning(false);
                if (filterPanel) filterPanel->setScanning(false);
                if (catalogRootsDlg) {
                    catalogRootsDlg->setScanning(false);
                    /* The dialog stays open across a scan, so the counts it shows -- what
                       is indexed, and what is still left to forget -- are stale the
                       moment the scan ends unless they are refreshed here. */
                    catalogRootsDlg->setCatalogStatus(catalogStatusText());
                    updateCatalogCounts();
                }
                /*  A SCAN THE USER PRESSED A BUTTON FOR FINISHES SILENTLY -- the row
                    already said it was happening and the panel shows the result, which is
                    the same rule the devPreview build follows.

                    A SCAN NOBODY ASKED FOR HAS TO ACCOUNT FOR ITSELF. The automatic run
                    (MW::maybeAutoScanCatalog) starts a second after a click that meant
                    "show me the Library", and its result is the LIBRARY CHANGING UNDER THE
                    USER: images appearing, images vanishing. Unexplained, that reads as a
                    bug. So it reports -- but only when it actually found something, and
                    never for a run that was stopped, which has proved nothing.

                    COUNTS, NOT NAMES. The interesting fact is the shape of the change, and
                    a popup listing folders is one the user has to read rather than
                    glance at. What changed is on screen behind it.

                    ONLY THE NON-ZERO PARTS. A fixed sentence with a slot per count reads
                    "1 new folder, 0 images added, 0 no longer on disk" for the ordinary
                    case, which makes the user parse two zeros to find the one fact; and a
                    run whose only effect was the scope reconcile would be three of them,
                    announcing a change and then naming none. Each clause earns its place
                    by being non-zero, and the popup does not appear when none does. */
                QStringList changes;
                if (newFolders)
                    changes << QString("%1 new folder%2").arg(newFolders)
                                   .arg(newFolders == 1 ? "" : "s");
                if (indexed)
                    changes << QString("%1 image%2 added").arg(indexed)
                                   .arg(indexed == 1 ? "" : "s");
                if (demoted)
                    changes << QString("%1 no longer on disk").arg(demoted);
                /*  Said in the scope's words, not the disk's. These rows went because the
                    scope table no longer admits their folder -- nothing happened to the
                    files -- and filing them under "no longer on disk" would send the user
                    looking for a deletion that never happened. */
                if (catalogScanForgotten)
                    changes << QString("%1 outside the catalog scope")
                                   .arg(catalogScanForgotten);
                if (catalogScanIsAuto && !aborted && !changes.isEmpty() && G::popup) {
                    G::popup->showPopup("Catalog updated: " + changes.join(", ") + ".",
                                        5000);
                }
                catalogScanIsAuto = false;
                catalogScanForgotten = 0;

                /*  THE LIBRARY REDRAWS ITSELF FROM HERE. FilterPanel::refresh re-runs the
                    query and reloads only when the result actually moved (see
                    FilterPanel::runSearch), so a scan that found nothing costs one query
                    and no reload -- and one that did found it shows without a second
                    click, which is the whole point of scanning on selection. */
                if (catalogView && catalogDock && catalogDock->isVisible())
                    catalogView->refresh();
                if (filterPanel && filterDock->isVisible()) filterPanel->refresh();
                updateLibraryTree();
                if (G::isLogger)
                    G::log("MW::createCatalogScanner",
                           "catalog scan finished, indexed = " +
                           QString::number(indexed) +
                           ", new folders = " + QString::number(newFolders) +
                           ", demoted = " + QString::number(demoted) +
                           ", unreadable = " + QString::number(unreadable) +
                           (aborted ? " (stopped early)" : ""));

                /*  A SCOPE APPLIED WHILE THIS RAN (MW::applyCatalogScopeAndScan) is
                    walked now. Stopping is the user saying "not now", so a stopped run
                    drops it -- the catalog status line still says what is owed. */
                if (catalogScanQueuedPending) {
                    const CatalogScope queued = catalogScanQueued;
                    catalogScanQueued.clear();
                    catalogScanQueuedPending = false;
                    if (!aborted) startCatalogScan(false, queued);
                }
            }, Qt::QueuedConnection);

}

void MW::createImageCache()
{
    if (G::isLogger) G::log("MW::createImageCache");

    imageCache = new ImageCache(this, icd, dm);

    /*
    Control of the ImageCache size is either automatic or manual.

    If automatic:
        setAutoMaxMB(true, strategy)
    If manual:
        setAutoMaxMB(false, strategy = Ignore)
        setMaxMB(mb)
    */

    /* Factory settings (see MW::loadSettings): Auto Moderate.  A saved key replaces its
       factory value; a missing one keeps it. */
    bool isAuto = true;
    QString strategy = "Moderate";
    quint64 cacheMaxMB = 1024;
    factorySetting(isAuto, "autoMaxMB", true, true);
    factorySetting(strategy, "autoMaxMBStrategy", "Moderate", true);
    factorySetting(cacheMaxMB, "cacheMaxMB", 1024, true);
    if (isSettings && !simulateJustInstalled) {
        isAuto = settings->value("autoMaxMB", isAuto).toBool();
        strategy = settings->value("autoMaxMBStrategy", strategy).toString();
        cacheMaxMB = settings->value("cacheMaxMB", cacheMaxMB).toULongLong();
    }

    ImageCache::AutoStrategy as = ImageCache::AutoStrategy::Ignore;
    if (strategy == "Frugal") as = ImageCache::AutoStrategy::Frugal;
    if (strategy == "Moderate") as = ImageCache::AutoStrategy::Moderate;
    if (strategy == "Greedy") as = ImageCache::AutoStrategy::Greedy;
    /*  Queued like every other entry into ImageCache (Documentation 4.4.13): they run
        when its thread starts, before anything can be cached. */
    QMetaObject::invokeMethod(imageCache, [this, isAuto, as, cacheMaxMB] {
        imageCache->setAutoMaxMB(isAuto, as);
        if (!isAuto) imageCache->setMaxMB(cacheMaxMB);
    }, Qt::QueuedConnection);

    // Signal to abort the ImageCache
    connect(this, &MW::abortImageCache, imageCache, &ImageCache::abortProcessing);

    // message metadata thread stopped when close Winnow
    // connect(imageCache, &ImageCache::stopped, this, &MW::aborted);

    // Signal to ImageCache filterChange
    connect(this, &MW::imageCacheFilterChange,
            imageCache, &ImageCache::filterChange);

    // Signal to ImageCache color manage change
    connect(this, &MW::imageCacheColorManageChange,
            imageCache, &ImageCache::colorManageChange);
    connect(this, &MW::imageCacheReloadSeeded,
            imageCache, &ImageCache::reloadImageCacheSeeded);

    /* Signal to initialize ImageCache Changed from BlockingQueuedConnection to
    QueuedConnection: BQC froze the UI thread whenever ImageCache's event loop was
    occupied by an in-flight fillCache for the prior folder instance — the UI waited for
    the ImageCache thread to return to its event loop, which can take many seconds with
    14 parallel 8MP decoders. QueuedConnection preserves ordering against the subsequent
    (already-queued) setImageCachePosition emit in MW::folderChangeCompleted. */
    connect(this, &MW::initializeImageCache,
            imageCache, &ImageCache::initialize,
            Qt::QueuedConnection);

    // // Signal to update imageCache parameters
    // connect(this, &MW::imageCacheChangeParam,
    //         imageCache, &ImageCache::updateImageCacheParam);

    // Signal to update imageCache auto cache size
    // connect(this, &MW::setAutoMaxMB,
    //         imageCache, &ImageCache::setAutoMaxMB, Qt::BlockingQueuedConnection);

    /*  Signal to update imageCache maxMB. Queued, not BlockingQueued: the GUI must
        never wait on the cache thread (Preferences froze while it was busy). */
    connect(this, &MW::setMaxMB,
            imageCache, &ImageCache::setMaxMB, Qt::QueuedConnection);

    // Signal to ImageCache new image selection
    connect(this, &MW::setImageCachePosition,
            imageCache, &ImageCache::setCurrentPosition);

    // Signal ImageCache is processing
    connect(imageCache, &ImageCache::updateIsRunning,
            this, &MW::updateImageCachingThreadRunStatus);

    // Signal datamodel to signal back when some row is loaded
    connect(imageCache, &ImageCache::setCached,
            dm, &DataModel::setCached);

    /* RAW demosaic progress -> the "Demosaic" status-bar row (MW gates on current image +
       Winnow + Auto-run off). Clear it when the current image finishes caching. */
    connect(imageCache, &ImageCache::demosaicProgress, this, &MW::onDemosaicProgress);
    connect(imageCache, &ImageCache::setCached, this,
            [this](int, QString fPath, int cacheSource, int){
        // Named for the ingest probe -- see catalogScanner::status.
        IngestProbe::Scope _ip("imageCache::setCached -> clearProgress");
        // By path: a filter change between emit and delivery re-numbers the proxy rows.
        if (cacheSource != G::CacheNone && dm && fPath == dm->currentKey)
            progress->clearProgress(progressDemosaicRow);
    });

    /*  Rows ImageCache deferred for metadata are woken by DataModel::rowsChanged, which
        ImageCache connects itself (watchRowLoaded). */

    // Update the cache status progress bar when changed in ImageCache
    connect(imageCache, &ImageCache::showCacheStatus,
            this, &MW::updateImageCacheStatus);

    // Signal from ImageCache::run() to update cache status in datamodel
    connect(imageCache, &ImageCache::refreshViews,
            this, &MW::refreshViewsOnCacheChange);

    // set values in the datamodel
    connect(imageCache, &ImageCache::setValKey, dm, &DataModel::setValKey);

    imageCache->start();
}

void MW::createThumbView()
{
    if (G::isLogger) G::log("MW::createThumbView");
    thumbView = new IconView(this, dm, "Thumbnails");
    thumbView->setObjectName("Thumbnails");
    // thumbView->setSpacing(0);                // thumbView not visible without this
    thumbView->setAutoScroll(false);
    thumbView->firstVisibleCell = 0;
    /* Factory settings (see MW::loadSettings).  showZoomFrame and labelChoice are applied
       even with settings, which may not have them yet. */
    const bool isNew = !isSettings;
    factorySetting(thumbView->showZoomFrame, "showZoomFrame", true, true);
    factorySetting(thumbView->labelChoice, "labelChoice", "File name", true);
    factorySetting(thumbView->iconWidth, "thumbWidth", 100, isNew);
    factorySetting(thumbView->iconHeight, "thumbHeight", 100, isNew);
    factorySetting(thumbView->labelFontSize, "labelFontSize", 12, isNew);
    factorySetting(thumbView->showIconLabels, "showThumbLabels", false, isNew);

    if (isSettings) {
        // loadSettings has not run yet (dependencies, but QSettings has been opened
        if (settings->contains("thumbWidth")) thumbView->iconWidth = settings->value("thumbWidth").toInt();
        if (settings->contains("thumbHeight")) thumbView->iconHeight = settings->value("thumbHeight").toInt();
        if (settings->contains("labelFontSize")) thumbView->labelFontSize = settings->value("labelFontSize").toInt();
        if (settings->contains("showThumbLabels")) thumbView->showIconLabels = settings->value("showThumbLabels").toBool();
        if (settings->contains("labelChoice")) thumbView->labelChoice = settings->value("labelChoice").toString();
        if (settings->contains("showZoomFrame")) thumbView->showZoomFrame = settings->value("showZoomFrame").toBool();
        if (settings->contains("classificationBadgeSizeFactor")) thumbView->badgeSize = settings->value("classificationBadgeSizeFactor").toInt();
        if (settings->contains("iconNumberSize")) thumbView->iconNumberSize = settings->value("iconNumberSize").toInt();
    }
    else {
        // factory values from MW::loadSettings
        thumbView->badgeSize = classificationBadgeSizeFactor;
        thumbView->iconNumberSize = iconNumberSize;
    }

    /* assignedIconWidth is the reference width persisted by snapshotWorkspace and reapplied
       on workspace/fullscreen restore. Seed it from the loaded iconWidth; the IconView ctor
       set it from iconWidth before iconWidth was assigned here, so it is otherwise stale. */
    thumbView->assignedIconWidth = thumbView->iconWidth;

    // scrolling
    connect(thumbView->verticalScrollBar(), SIGNAL(valueChanged(int)),
            this, SLOT(thumbHasScrolled()));
    connect(thumbView->horizontalScrollBar(), SIGNAL(valueChanged(int)),
            this, SLOT(thumbHasScrolled()));

    /*  An edit to the sort column re-sorts that row by itself (dynamicSortFilter):
        follow the current image, queued and coalesced. See followCurrentAfterReorder. */
    connect(dm->sf, &QAbstractItemModel::layoutChanged, this, [this]{
        if (followCurrentQueued) return;
        followCurrentQueued = true;
        QMetaObject::invokeMethod(this, [this]{ followCurrentAfterReorder(); },
                                  Qt::QueuedConnection);
    });

    // Force thumbView to update whenever the proxy model layout changes
    // connect(dm->sf, &QAbstractItemModel::layoutChanged, thumbView, qOverload<>(&QListView::update));

    // Also repaint when rows are moved or inserted, just to be safe
    // connect(dm->sf, &QAbstractItemModel::rowsMoved, thumbView, qOverload<>(&QListView::update));
    // connect(dm->sf, &QAbstractItemModel::rowsInserted, thumbView, qOverload<>(&QListView::update));
    // connect(dm->sf, &QAbstractItemModel::modelReset, thumbView, qOverload<>(&QListView::update));

    // // Force thumbView to update whenever the proxy model layout changes
    // connect(dm->sf, &QAbstractItemModel::layoutChanged,
    //         thumbView, static_cast<void (QWidget::*)()>(&QWidget::update));

    // // Also repaint when rows are moved or inserted, just to be safe
    // connect(dm->sf, &QAbstractItemModel::rowsMoved,
    //         thumbView, static_cast<void (QWidget::*)()>(&QWidget::update));
    // connect(dm->sf, &QAbstractItemModel::rowsInserted,
    //         thumbView, static_cast<void (QWidget::*)()>(&QWidget::update));
    // connect(dm->sf, &QAbstractItemModel::modelReset,
    //         thumbView, static_cast<void (QWidget::*)()>(&QWidget::update));
}

void MW::createGridView()
{
    if (G::isLogger) G::log("MW::createGridView");
    gridView = new IconView(this, dm, "Grid");
    gridView->setObjectName("Grid");
    gridView->setSpacing(0);                // gridView not visible without this
    gridView->setWrapping(true);
    gridView->setAutoScroll(false);
    gridView->firstVisibleCell = 0;

    // factory settings (see MW::loadSettings and createThumbView)
    const bool isNew = !isSettings;
    gridView->labelChoice = thumbView->labelChoice;     // one key for both
    factorySetting(gridView->iconWidth, "thumbWidthGrid", 200, isNew);
    factorySetting(gridView->iconHeight, "thumbHeightGrid", 200, isNew);
    factorySetting(gridView->labelFontSize, "labelFontSizeGrid", 10, isNew);
    factorySetting(gridView->showIconLabels, "showThumbLabelsGrid", true, isNew);

    if (isSettings) {
        if (settings->contains("thumbWidthGrid")) gridView->iconWidth = settings->value("thumbWidthGrid").toInt();
        if (settings->contains("thumbHeightGrid")) gridView->iconHeight = settings->value("thumbHeightGrid").toInt();
        if (settings->contains("labelFontSizeGrid")) gridView->labelFontSize = settings->value("labelFontSizeGrid").toInt();
        if (settings->contains("showThumbLabelsGrid")) gridView->showIconLabels = settings->value("showThumbLabelsGrid").toBool();
        if (settings->contains("labelChoice")) gridView->labelChoice = settings->value("labelChoice").toString();
        if (settings->contains("classificationBadgeSizeFactor")) gridView->badgeSize = settings->value("classificationBadgeSizeFactor").toInt();
        if (settings->contains("iconNumberSize")) gridView->iconNumberSize = settings->value("iconNumberSize").toInt();
    }
    else {
        // factory values from MW::loadSettings
        gridView->badgeSize = classificationBadgeSizeFactor;
        gridView->iconNumberSize = iconNumberSize;
    }

    /* assignedIconWidth is the reference width rejustify() uses to find the closest
       justified size for the current window. It must track the restored/default
       iconWidth, otherwise rejustify() ignores the persisted size and the grid icon
       size is inconsistent between sessions. */
    gridView->assignedIconWidth = gridView->iconWidth;

    /*
    qDebug() << "MW::createGridView"
             << "gridView->iconWidth =" << gridView->iconWidth
             << "gridView->iconHeight =" << gridView->iconHeight;
                //*/

    // update metadata and icons if not loaded for new images when scroll
    connect(gridView->verticalScrollBar(), &QScrollBar::valueChanged,
            this, &MW::gridHasScrolled);
}

void MW::createTableView()
{
/*
    TableView includes all the metadata used for each image. It is useful for sorting on any
    column and to check for information to filter. Creation is dependent on datamodel and
    thumbView.
*/
    if (G::isLogger) G::log("MW::createTableView");
    tableView = new TableView(this, dm);
    tableView->setAutoScroll(false);

    if (isSettings) {
        /* read TableView okToShow fields */
        settings->beginGroup("TableFields");
        QStringList setFields = settings->childKeys();
        QList<QStandardItem *> itemList;
        setFields = settings->childKeys();
        for (int i = 0; i <setFields.size(); ++i) {
            QString setField = setFields.at(i);
            bool okToShow = settings->value(setField).toBool();
            /*
            qDebug() << "MW::createTableView"
                     << "Table field =" << setField
                     << "okToShow =" << okToShow
                ; //*/
            /* The color class column's header was "Colour" until 2026-11-21 (Winnow
               uses US spelling). MW::writeSettings rewrites the group, so this maps it once. */
            if (setField == "Colour") setField = "Color";
            itemList = tableView->ok->findItems(setField);
            if (itemList.length()) {
                int row = itemList[0]->row();
                QModelIndex idx = tableView->ok->index(row, 1);
                tableView->ok->setData(idx, okToShow, Qt::EditRole);
            }
        }
        settings->endGroup();
    }

    // reset frozen columns
    // tableView->resizeColumns();

    // update menu "sort by" to match tableView sort change
    connect(tableView->horizontalHeader(), &QHeaderView::sortIndicatorChanged,
            this, &MW::sortIndicatorChanged);

    // change to loupe view if double click or enter in tableview
    connect(tableView, &TableView::displayLoupe, this, &MW::loupeDisplay);

    // sync scrolling between tableview and thumbview
    connect(tableView->verticalScrollBar(), &QScrollBar::valueChanged,
            this, &MW::tableHasScrolled);
}

void MW::createSelection()
{
    if (G::isLogger) G::log("MW::createSelection");
    sel = new Selection(this, dm, thumbView, gridView, tableView);
    connect(sel, &Selection::fileSelectionChange, this, &MW::fileSelectionChange);
    connect(sel, &Selection::updateChange, this, &MW::updateChange);
    connect(sel->sm, &QItemSelectionModel::selectionChanged, sel, &Selection::selectionChanged);
    /* Re-evaluate selection-count dependent actions (focusStack, meanStack, asCompare,
       Open With apps) whenever the selection set changes, not just when the current
       index changes (fileSelectionChange). */
    connect(sel->sm, &QItemSelectionModel::selectionChanged,
            this, &MW::enableSelectionDependentMenus);
    /* The current image's Library duplicates group inverts its twins' badges. */
    connect(sel->sm, &QItemSelectionModel::currentChanged,
            this, &MW::updateDuplicateTwins);
    /* Develop edits apply to the whole selection, so the dock's red multi-image alert
       tracks the selection set (and any queued propagation lands before it changes). */
    connect(sel->sm, &QItemSelectionModel::selectionChanged,
            this, &MW::updateDevelopSelectionWarning);
    /*  The Keywords dock's tag zone describes the SELECTION and acts on the whole of it,
        so it has to follow the selection SET too. It followed only fileSelectionChange,
        which fires on the CURRENT index -- so Select All left it showing one image's
        tags, and a keyword every selected image carried had no chip to remove. The
        remove itself was never wrong (applyKeywordsToSelection reads the live
        selection); it simply could not be reached.

        COALESCED, because a rubber band emits this per row crossed and a rebuild is a
        QFrame, a layout, a label and a button per tag. KeywordTags::rebuild already caps
        the tags at 60; this caps the rebuilds. */
    connect(sel->sm, &QItemSelectionModel::selectionChanged,
            this, &MW::scheduleKeywordsDockRefresh);
    connect(sel, &Selection::updateStatus, this, &MW::updateStatus);
    connect(sel, &Selection::updateCurrent, dm, &DataModel::setCurrentSF);
}

void MW::createVideoView()
{
    if (G::isLogger) G::log("MW::createVideoView");
    if (!G::useMultimedia) return;

    videoView = new VideoView(this, thumbView, sel);

    // back and forward mouse buttons toggle pick
    connect(videoView, &VideoView::togglePick, this, &MW::togglePick);

    // mouse side key press
    connect(videoView, &VideoView::mouseSideKeyPress, this, &MW::mouseSideKeyPress);

    // drop event
    connect(videoView, &VideoView::handleDrop, this, &MW::handleDrop);

    // show mouse cursor
    connect(videoView, &VideoView::showMouseCursor, this, &MW::showMouseCursor);

    // hide mouse cursor
    connect(videoView, &VideoView::hideMouseCursor, this, &MW::hideMouseCursor);
}

void MW::createImageView()
{
/*
    ImageView displays the image in the central widget. The image is either from the image
    cache or read from the file if the cache is unavailable. Creation is dependent on
    metadata, imageCacheThread, thumbView, datamodel and settings.
*/
    if (G::isLogger) G::log("MW::createImageView");
    /* This is the info displayed on top of the image in loupe view. It is
       dependent on template data stored in QSettings */

    // start with defaults
    infoString->loupeInfoTemplate = "Default info";
    if (isSettings) {
        // load info templates
        settings->beginGroup("InfoTemplates");
        QStringList keys = settings->childKeys();
        for (int i = 0; i < keys.size(); ++i) {
            QString key = keys.at(i);
            infoString->infoTemplates[key] = settings->value(key).toString();
        }
        settings->endGroup();
        // if loupeInfoTemplate is in QSettings and info templates then assign
        if (settings->contains("loupeInfoTemplate")) {
            QString displayInfoTemplate = settings->value("loupeInfoTemplate").toString();
            if (infoString->infoTemplates.contains(displayInfoTemplate))
                infoString->loupeInfoTemplate = displayInfoTemplate;
        }
    }

    // prep pass values: first use of program vs settings have been saved
    if (isSettings) {
        if (settings->contains("isImageInfoVisible")) isImageInfoVisible = settings->value("isImageInfoVisible").toBool();
        if (settings->contains("infoOverlayFontSize")) infoOverlayFontSize = settings->value("infoOverlayFontSize").toInt();
    }
    else {
        // parameters already defined in loadSettings
    }

    imageView = new ImageView(this,
                              centralWidget,
                              metadata,
                              dm,
                              icd,
                              sel,
                              thumbView,
                              infoString,
                              settings->value("isImageInfoVisible").toBool(),
                              settings->value("isRatingBadgeVisible").toBool(),
                              settings->value("classificationBadgeInImageDiameter").toInt(),
                              settings->value("infoOverlayFontSize").toInt());

    // factory setting (see MW::loadSettings)
    factorySetting(imageView->limitFit100Pct, "limitFit100Pct", true, !isSettings);

    if (isSettings) {
        if (settings->contains("limitFit100Pct")) imageView->limitFit100Pct = settings->value("limitFit100Pct").toBool();
        if (settings->contains("infoOverlayFontSize")) imageView->infoOverlayFontSize = settings->value("infoOverlayFontSize").toInt();
        if (settings->contains("lastPrefPage")) lastPrefPage = settings->value("lastPrefPage").toInt();
        qreal tempZoom = settings->value("toggleZoomValue").toReal();
        if (tempZoom > 3) tempZoom = 1.0;
        if (tempZoom < 0.25) tempZoom = 1.0;
        imageView->toggleZoom = tempZoom;
    }
    else {
        imageView->toggleZoom = 1.0;
        imageView->infoOverlayFontSize = infoOverlayFontSize;   // defined in loadSettings
    }

    connect(imageView, &ImageView::togglePick, this, &MW::togglePick);
    /* A click on the soft proof badge turns the proof off. */
    connect(imageView, &ImageView::proofBadgeClicked, this, [this] {
        if (developProof.on) toggleSoftProof();
    });
    connect(imageView, &ImageView::updateStatus, this, &MW::updateStatus);
    /* Live "Cropped: WxH" in the status bar while a crop frame is dragged. cropChanged
       fires on every mouse move, so coalesce to one status refresh per ~30 ms. */
    connect(imageView, &ImageView::cropChanged, this, [this](double, double, double, double) {
        if (cropStatusPending) return;
        cropStatusPending = true;
        QTimer::singleShot(30, this, [this] {
            cropStatusPending = false;
            updateStatus(true, "", "ImageView::cropChanged");
        });
    });
    /* A crop gesture ended: store it on the image now, while the selection it was made
       for is still live (multi-image sync reads the selection when the edit lands). */
    connect(imageView, &ImageView::cropSettled, this, &MW::commitDevelopCrop);
    connect(imageView, &ImageView::setCentralMessage, this, &MW::setCentralMessage);
    connect(thumbView, &IconView::thumbClick, imageView, &ImageView::panTo);
    connect(imageView, &ImageView::handleDrop, this, &MW::handleDrop);
    connect(imageView, &ImageView::killSlideshow, this, &MW::slideShow);
    connect(imageView, &ImageView::keyPress, this, &MW::keyPressEvent);
    connect(imageView, &ImageView::mouseSideKeyPress,
            this, &MW::mouseSideKeyPress);
    connect(imageView, &ImageView::focusClick,
            focusPointTrainer, &FocusPointTrainer::focus);
    connect(imageView, &ImageView::loupeRect,
            thumbView, &IconView::loupeRect);
    connect(imageView, &ImageView::showLoupeRect,
            thumbView, &IconView::showLoupeRect);
}

void MW::createCompareView()
{
    if (G::isLogger) G::log("MW::createCompareView");
    compareImages = new CompareImages(this, centralWidget, metadata, dm, sel,
                                      thumbView, icd, imageView, infoView);

    if (isSettings) {
        if (settings->contains("lastPrefPage")) lastPrefPage = settings->value("lastPrefPage").toInt();
        qreal tempZoom = settings->value("toggleZoomValue").toReal();
        if (tempZoom > 3) tempZoom = 1;
        if (tempZoom < 0.25) tempZoom = 1;
        compareImages->toggleZoom = tempZoom;
    }
    else {
        imageView->toggleZoom = 1.0;
    }

    connect(compareImages, &CompareImages::updateStatus, this, &MW::updateStatus);
    connect(compareImages, &CompareImages::togglePick, this, &MW::togglePick);
    // a thumbnail click moves the current image while the selection is frozen
    connect(sel, &Selection::frozenCurrentChange, compareImages, &CompareImages::goTo);
}

void MW::createInfoString()
{
/*
    This is the info displayed on top of the image in loupe view. It is
    dependent on template data stored in QSettings
*/
    if (G::isLogger) G::log("MW::createInfoString");
    infoString = new InfoString(this, dm, settings);
}

void MW::createInfoView()
{
/*
    InfoView shows basic metadata in a dock widget.
*/
    if (!G::useInfoView) return;
    if (G::isLogger) G::log("MW::createInfoView");

    infoView = new InfoView(this, dm, metadata, thumbView, filters, buildFilters);
    infoView->enable(false);

    if (isSettings) {
        /* read InfoView okToShow fields */
        settings->beginGroup("InfoFields");
        QStringList setFields = settings->childKeys();
        QList<QStandardItem *> itemList;
        QStandardItemModel *k = infoView->ok;
        // go through every setting in QSettings
        bool isFound;
        for (int i = 0; i < setFields.size(); ++i) {
            isFound = false;
            // Get a field and boolean
            QString setField = setFields.at(i);
            bool okToShow = settings->value(setField).toBool();
            int row;
            // search for the matching item in infoView
            for (row = 0; row < k->rowCount(); row++) {
                isFound = false;
                QModelIndex idParent = k->index(row, 0);
                QString fieldName = qvariant_cast<QString>(idParent.data());
                // find the match
                if (fieldName == setField) {
                    QModelIndex idParentChk = k->index(row, 2);
                    // set the flag whether to display or not
                    k->setData(idParentChk, okToShow, Qt::EditRole);
                    isFound = true;
                    break;
                }
                for (int childRow = 0; childRow < k->rowCount(idParent); childRow++) {
                    QModelIndex idChild = k->index(childRow, 0, idParent);
                    QString fieldName = qvariant_cast<QString>(idChild.data());
                    // find the match
                    if (fieldName == setField) {
                        QModelIndex idChildChk = k->index(childRow, 2, idParent);
                        // set the flag whether to display or not
                        k->setData(idChildChk, okToShow, Qt::EditRole);
                        isFound = true;
                        break;
                    }
                    if (isFound) break;
                }
                if (isFound) break;
            }
        }
        settings->endGroup();
    }

    /* read InfoView okToShow fields */
    settings->beginGroup("InfoFields");
    QStringList setFields = settings->childKeys();
    QList<QStandardItem *> itemList;
    QStandardItemModel *k = infoView->ok;
    // go through every setting in QSettings
    bool isFound;
    for (int i = 0; i < setFields.size(); ++i) {
        isFound = false;
        // Get a field and boolean
        QString setField = setFields.at(i);
        bool okToShow = settings->value(setField).toBool();
        int row;
        // search for the matching item in infoView
        for (row = 0; row < k->rowCount(); row++) {
            isFound = false;
            QModelIndex idParent = k->index(row, 0);
            QString fieldName = qvariant_cast<QString>(idParent.data());
            // find the match
            if (fieldName == setField) {
                QModelIndex idParentChk = k->index(row, 2);
                // set the flag whether to display or not
                k->setData(idParentChk, okToShow, Qt::EditRole);
                break;
            }
            for (int childRow = 0; childRow < k->rowCount(idParent); childRow++) {
                QModelIndex idChild = k->index(childRow, 0, idParent);
                QString fieldName = qvariant_cast<QString>(idChild.data());
                // find the match
                if (fieldName == setField) {
                    QModelIndex idChildChk = k->index(childRow, 2, idParent);
                    // set the flag whether to display or not
                    k->setData(idChildChk, okToShow, Qt::EditRole);
                    isFound = true;
                    break;
                }
                if (isFound) break;
            }
            if (isFound) break;
        }
    }
    settings->endGroup();

    connect(infoView->ok, SIGNAL(itemChanged(QStandardItem*)),
            this, SLOT(infoViewChanged(QStandardItem*)));

    // update filters (lambda so the signal's 2 args map onto updateCategory's 3,
    // leaving runSync at its default of false)
    connect(infoView, &InfoView::updateFilter, buildFilters,
            [this](BuildFilters::Category category, BuildFilters::AfterAction newAction) {
                buildFilters->updateCategory(category, newAction);
            });

    connect(infoView, &InfoView::filterChange, this, &MW::filterChange);
    connect(infoView, &InfoView::createdEdited, this, &MW::recordResortHistory);

    /* A title, creator ... typed in the Metadata panel is an Edit > Undo step. */
    connect(infoView, &InfoView::fieldEdited, this,
            [this](const QString &field, const PathValues &before, const PathValues &after) {
        if (!undoManager) return;
        QString what = field;
        what.remove('*');
        undoManager->push(new PathValuesCommand(
            undoStepText(what, int(before.size())), before, after,
            [this, field](const PathValues &v) { applyInfoField(field, v); }));
    });
}

void MW::createEmbel()
{
    if (G::isLogger) G::log("MW::createEmbel");
    QString src = "Internal";
    embel = new Embel(imageView->scene, imageView->pmItem, embelProperties, dm, icd);
    connect(imageView, &ImageView::embellish, embel, &Embel::build);
    connect(embel, &Embel::done, imageView, &ImageView::resetFitZoom);
    if (G::useInfoView) {
        connect(infoView, &InfoView::dataEdited, embel, &Embel::refreshTexts);
        /* The loupe's info overlay is built from the same fields (a template with
           {Title} ...), and nothing re-parsed it after an edit in the Metadata panel.
           setShootingInfo() with no text re-parses AND re-lays out, since the new text
           can be wider than the old. */
        connect(infoView, &InfoView::dataEdited, this, [this]() {
            imageView->setShootingInfo();
        });
    }
}void MW::createFSTree()
{
    if (G::isLogger) G::log("MW::createFSTree");
    // loadSettings has not run yet (dependencies, but QSettings has been opened
    fsTree = new FSTree(this, dm, metadata, this);
    fsTree->setShowImageCount(true);
    fsTree->applyCss(G::css);       // G::panelFontSize, same as Filters
    fsTree->combineRawJpg = combineRawJpg;

    // watch folders for external deletion
    connect(&folderWatcher, &DirWatcher::folderDeleted, this, &MW::currentFolderDeletedExternally);

    /*  A cloud drive signed in or out while Winnow was in the background gains or loses
        its top-level Folders row (Utilities/cloudroots.h). A few stats per activation. */
    connect(qApp, &QGuiApplication::applicationStateChanged, fsTree,
            [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            fsTree->refreshCloudRoots();
            /*  Shares connected or disconnected elsewhere (Finder, Explorer, a file
                manager) while Winnow was in the background. */
            fsTree->refreshNetwork();
        }
    });

    /*  A cloud placeholder opened in Loupe or Develop has been downloaded
        (File/clouddownload.h). It is an ordinary file now: Present (which drops the "In
        cloud" tile), its metadata and thumbnail read again from it (refreshStaleRows),
        and the decoder's InCloud verdict -- terminal until now -- cleared so the cache
        decodes it and the loupe shows it. In Develop the render starts over. A failure
        changes only what the loupe's chip and the Develop hint say. */
    CloudDownload &cloud = CloudDownload::instance();
    connect(&cloud, &CloudDownload::stateChanged, this, [this](const QString &) {
        if (imageView) imageView->viewport()->update();
        if (G::operationMode == G::OperationMode::Develop) updateDevelopRenderingHint();
    });
    connect(&cloud, &CloudDownload::finished, this,
            [this](const QString &path, bool ok, const QString &) {
        if (!ok || !dm) return;
        if (dm->rowFromKey(path) >= 0) {
            applyAvailability({{path, Catalog::Availability::Present}});
            refreshStaleRows({path});
        }
        if (imageCache) imageCache->invalidate({path}, "CloudDownload::finished");
        if (G::operationMode == G::OperationMode::Develop
            && VersionKey::sourceOf(dm->currentKey) == path)
            QTimer::singleShot(0, this, [this] { renderDevelopPreview(false); });
    });

    /*  A placeholder's provider thumbnail (Utilities/cloudthumbs.h) replaces its "In
        cloud" tile -- only while the row is still the same load's, still In cloud (once
        downloaded the Reader reads Winnow's own), and still showing the tile. The key
        stays in the placeholder set, so a download drops this picture too. */
    connect(&CloudThumbs::instance(), &CloudThumbs::ready, this,
            [this](const QString &key, const QImage &image, int loadInstance) {
        if (image.isNull() || !dm || loadInstance != dm->instance.load()) return;
        const int row = dm->rowFromKey(key);
        if (row < 0) return;
        if (dm->index(row, G::AvailabilityColumn).data().toInt()
                != int(Catalog::Availability::InCloud)) return;
        if (!dm->hasPlaceholderIcon(key)) return;
        dm->setDevelopIcon(row, image);     // a deliberate replacement, GUI thread
    });

    /*  THE CLOUD WATCH. The provider moves files in and out without telling anyone:
        the user downloads one in Finder ("Download Now", "Always Keep on This Device"),
        or the system evicts one to free space. Every 3 s, the rows ON SCREEN that are
        inside a cloud drive are stat'd -- a few lstats on the GUI thread, and nothing at
        all when no cloud row is visible. One that has arrived is made an ordinary file
        exactly as a download does; one that has been evicted is marked In cloud, so
        nothing opens it again (its thumbnail stays). ScrollVerify cannot do this: it
        runs on Library scopes only, and only on rows whose metadata loaded. */
    QTimer *cloudWatch = new QTimer(this);
    cloudWatch->setInterval(3000);
    connect(cloudWatch, &QTimer::timeout, this, [this] {
        if (!dm || !dm->sf || G::stop || dm->abort || G::isInitializing) return;
        if (CloudRoots::roots().isEmpty()) return;
        const int n = dm->sf->rowCount();
        if (n == 0) return;         // qBound(0, x, n - 1) below asserts on an empty list
        const int first = qBound(0, dm->firstVisibleIcon, n);
        const int last = qMin(qBound(0, dm->lastVisibleIcon, n - 1), first + 500);
        QHash<QString, Catalog::Availability> changed;
        QStringList arrived;
        for (int r = first; r <= last && r < n; ++r) {
            const QModelIndex pi = dm->sf->index(r, G::PathColumn);
            const QString file = pi.data(G::SourcePathRole).toString();
            if (!CloudRoots::isInCloudRoot(file)) continue;
            const int a = dm->sf->index(r, G::AvailabilityColumn).data().toInt();
            const QString key = pi.data(G::KeyRole).toString();
            if (a == int(Catalog::Availability::InCloud) && !CloudRoots::isDataless(file)) {
                changed.insert(key, Catalog::Availability::Present);
                arrived << key;
            }
            else if (a == int(Catalog::Availability::Present) && CloudRoots::isDataless(file))
                changed.insert(key, Catalog::Availability::InCloud);
        }
        if (changed.isEmpty()) return;
        applyAvailability(changed);
        if (!arrived.isEmpty()) {
            refreshStaleRows(arrived);
            if (imageCache) imageCache->invalidate(arrived, "MW cloud watch");
        }
    });
    cloudWatch->start();

    // watch volumes for ejection / mounting
    #ifdef Q_OS_WIN
    WinNativeEventFilter *wnef = new WinNativeEventFilter(this);
    connect(wnef, &WinNativeEventFilter::refreshFileSystem, fsTree, &FSTree::refreshModel);
    if (volumeMonitor)
        connect(wnef, &WinNativeEventFilter::refreshFileSystem,
                volumeMonitor, &VolumeMonitor::hint);
    #endif

    // this works for touchpad tap (replaced with folderSelection)
    // connect(fsTree, &FSTree::pressed, this, &MW::folderSelectionChangeNoParam);

    // reselect folder after external program drop onto FSTree or a selectionChange
    // connect(fsTree, &FSTree::folderSelection, this, &MW::folderSelectionChange);

    // select a folder including modifier keys
    connect(fsTree, &FSTree::folderSelectionChange, this, &MW::folderSelectionChange);

    // enable/disable "Collapse all folders" based on tree expansion state
    connect(fsTree, &QTreeView::expanded, this, &MW::updateCollapseFoldersAction);
    connect(fsTree, &QTreeView::collapsed, this, &MW::updateCollapseFoldersAction);

    // refresh datamodel after dragdrop operation
    connect(fsTree, &FSTree::updateCounts, this, &MW::refresh);
    // connect(fsTree, &FSTree::updateCounts, this, &MW::updateImageCount);

    // if move drag and drop then delete files from source folder(s)
    connect(fsTree, &FSTree::deleteFiles, this, &MW::deleteFiles);

    // rename menu item "Eject USB drive <x>" and enable/disable
    connect(fsTree, &FSTree::renameEjectAction, this, &MW::renameEjectUsbMenu);

    // rename menu item "Erase mem card images" and enable/disable for context menu only
    connect(fsTree, &FSTree::renameEraseMemCardContextAction, this, &MW::renameEraseMemCardFromContextMenu);

    // rename menu item "Copy folder path" and enable/disable for context menu only
    connect(fsTree, &FSTree::renameCopyFolderPathAction, this, &MW::renameCopyFolderPathAction);

    // rename menu item "Reveal in finder" and enable/disable for context menu only
    connect(fsTree, &FSTree::renameRevealFileAction, this, &MW::renameRevealFileAction);

    // add menu item "Add Bookmark folder name"
    // connect(fsTree, &FSTree::addBookmarkAction, this, &MW::addBookmarkAction);

    // rename menu item "Paste files" and enable/disable for context menu only
    connect(fsTree, &FSTree::renamePasteContextAction, this, &MW::renamePasteFilesAction);

    // rename menu item "Move folder to trash/recycle bin" and enable/disable for context menu only
    connect(fsTree, &FSTree::renameDeleteFolderAction, this, &MW::renameDeleteFolderAction);

    // update status in status bar
    connect(fsTree, &FSTree::status, this, &MW::updateStatus);

    // update status in the central MessageTab
    connect(fsTree, &FSTree::centralMsg, this, &MW::setCentralMessage);


    // watch for drive removal (not working)
//    connect(fsTree->watch, &QFileSystemWatcher::directoryChanged, this, &MW::checkDirState);
    // this does not work to detect ejecting a drive
//    connect(fsTree->fsModel, SIGNAL(rowsRemoved(const QModelIndex &, int, int)),
//            this, SLOT(checkDirState(const QModelIndex &, int, int)));

//    connect(fsTree, SIGNAL(dropOp(Qt::KeyboardModifiers, bool, QString)),
//            this, SLOT(dropOp(Qt::KeyboardModifiers, bool, QString)));
}


void MW::createBookmarks()
{
    if (G::isLogger) G::log("MW::createBookmarks");
    bookmarks = new BookMarks(this, dm, metadata, true /*showImageCount*/, combineRawJpg);

    if (isSettings) {
        settings->beginGroup("Bookmarks");
        QStringList paths = settings->childKeys();
        for (int i = 0; i < paths.size(); ++i) {
            bookmarks->bookmarkPaths.insert(settings->value(paths.at(i)).toString());
        }
        bookmarks->reloadBookmarks();
        settings->endGroup();
    }
    else {
        bookmarks->bookmarkPaths.insert(QDir::homePath());
    }
    // qDebug() << "END CREATE BOOKMARKS)";


    // this works for touchpad tap
    // triggers MW::bookmarkClicked > fsTree sync > MW::folderSelectionChange
    connect(bookmarks, &BookMarks::itemPressed, this, &MW::bookmarkClicked);

    // update folder image counts
    // connect(fsTree->fsModel, &FSModel::update, bookmarks, &BookMarks::updateBookmarks);

    // connect(bookmarks, SIGNAL(dropOp(Qt::KeyboardModifiers, bool, QString)),
    //         this, SLOT(dropOp(Qt::KeyboardModifiers, bool, QString)));

    // if move drag and drop then delete files from source folder(s)
    connect(bookmarks, &BookMarks::deleteFiles, this, &MW::deleteFiles,
            Qt::BlockingQueuedConnection);

    /* Refresh after drag and drop to BookMarks. MW::refresh updates the FSTree and
       BookMarks counts AND rebuilds the datamodel, so files dropped onto a bookmark
       that is a currently selected folder appear immediately. Previously this only
       called MW::updateImageCount, leaving the dropped files missing from the views
       until the folder was reloaded. Mirrors the FSTree::updateCounts connection. */
    connect(bookmarks, &BookMarks::updateCounts, this, &MW::refresh);

    // reselect folder after external program drop onto BookMarks
    connect(bookmarks, &BookMarks::folderSelection, fsTree, &FSTree::select);

    // rename menu item "Eject USB drive <x>" and enable/disable
    connect(bookmarks, &BookMarks::renameEjectAction, this, &MW::renameEjectUsbMenu);

    // rename menu item "Erase mem card images" and enable/disable for context menu only
    connect(bookmarks, &BookMarks::renameEraseMemCardContextAction, this, &MW::renameEraseMemCardFromContextMenu);

    // rename menu item "Remove Bookmark folder name"
    connect(bookmarks, &BookMarks::renameRemoveBookmarkAction, this, &MW::renameRemoveBookmarkAction);

    // rename menu item "Copy folder path" and enable/disable for context menu only
    connect(bookmarks, &BookMarks::renameCopyFolderPathAction, this, &MW::renameCopyFolderPathAction);

    // rename menu item "Reveal in finder" and enable/disable for context menu only
    connect(bookmarks, &BookMarks::renameRevealFileAction, this, &MW::renameRevealFileAction);

    // update status in status bar
    connect(bookmarks, &BookMarks::status, this, &MW::updateStatus);

}

void MW::createAppStyle()
{
    if (G::isLogger) G::log("MW::createAppStyle");
    widgetCSS.fontSize = G::strFontSize.toInt();
    int bg = G::backgroundShade;
    widgetCSS.widgetBackgroundColor = QColor(bg,bg,bg);
    G::css = widgetCSS.css();
    /*  THE APPLICATION SHEET, BEFORE ANY WIDGET EXISTS. It is what styles the windows
        that are not children of MW (tooltips, parentless dialogs). It was set in
        MW::showEvent, after the ~1,200 widgets of the main window had been built, and
        QApplication::setStyleSheet re-polishes every existing widget: 7.2 s of a
        Windows launch (WINNOW_STARTUP_TRACE, 2026-12-18). Set here, each widget is
        polished once, as it is created.

        AND ONLY THERE. MW carried a copy of the same sheet as well, so every widget in
        the window matched every rule twice, once from each, on every polish and every
        re-parent. The appearance changes (MW::setFontSize, MW::setBackgroundShade)
        re-set the application sheet. */
    qApp->setStyleSheet(G::css);

    // fix tooltips for windows and linux (still works in MacOS)
    #ifndef Q_OS_MAC
    QPalette pal;
    int b = G::backgroundShade;
    pal.setColor(QPalette::ToolTipBase, QColor(b,b,b));
    pal.setColor(QPalette::ToolTipText, QColor(255, 255, 255));
    QToolTip::setPalette(pal);
    #endif
    // every window's title bar in the Winnow background (all platforms)
    TitleBar::setColor(G::backgroundColor);
}

void MW::createStatusBar()
{
    if (G::isLogger) G::log("MW::createStatusBar");
    statusBar()->setObjectName("WinnowStatusBar");

    // statusBar()->setFixedHeight(50);  test this works

    // cache status (Progress widget) on right side of status bar

    /* Progress width (Progress is created in MW::createDataModel, where first req'd).
       Fixed at 300 px: the width preference is set aside (hidden in Preferences::rory),
       so the old "cacheStatusWidth" setting is ignored. */
    cacheBarProgressWidth = 300;

    // progress tooltip
    QString progressToolTip = "Cache status for current folder(s):\n";
    progressToolTip += "  • DarkGray:   \tbackground for all images in folder\n";
    progressToolTip += "  • Red:        \tmetadata loaded (visible while loading)\n";
    progressToolTip += "  • Green:      \timages that are cached\n";
    progressToolTip += "  • LightGreen: \tcurrent image";
    progressToolTip += "\n\nMouse click on cache status progress to open cache preferences.";

    // Progress widget setup
    progress->setContainerWidth(cacheBarProgressWidth);
    progress->setBackgroundColor(widgetCSS.widgetBackgroundColor);
    progress->setToolTip(progressToolTip);
    progress->setToolTipDuration(100000);

    /* Add the runtime rows this window drives (ImageCache is created by Progress
       itself). MetaRead items complete out of order -> Fill::Cell; FocusStack and
       RawDenoise are sequential -> Fill::FromStart. */
    progressMetaReadRow = progress->addRow("MetaRead", 4, progress->metaReadCacheColor,
                                           Progress::Fill::Cell);
    progress->setRowText(progressMetaReadRow, "Metadata");
    progressFocusStackRow = progress->addRow("FocusStack", 2, G::progressFocusStackColor,
                                             Progress::Fill::FromStart);
    progress->setRowText(progressFocusStackRow, "Focus Stack");
    /* Visible orange (G::darkorange "#1a0d00" is a near-black slider-gradient end,
       not a display color, so it vanishes against the status-bar background). */
    progressRawDenoiseRow = progress->addRow("RawDenoise", 2, QColor(G::lightorange),
                                             Progress::Fill::FromStart);
    progress->setRowText(progressRawDenoiseRow, "Raw Denoise");
    /* Winnow raw demosaic progress on develop-open when auto-run denoise is off (the
       denoise path shows its own row). Blue to distinguish from the orange denoise. */
    progressDemosaicRow = progress->addRow("Demosaic", 2, G::progressDemosaicColor,
                                           Progress::Fill::FromStart);
    progress->setRowText(progressDemosaicRow, "Demosaicing");
    /* Building devPreviews for images edited in an earlier session (Develop > Build
       Developed Previews, or the background preference). Minutes of rendering that the
       user is not waiting on, so it belongs in the status bar next to the other caching
       work rather than under a popup parked over the image. Violet: unclaimed by the
       rows above. */
    progressDevPreviewRow = progress->addRow("DevPreview", 2, G::progressDevPreviewColor,
                                             Progress::Fill::FromStart);
    progress->setRowText(progressDevPreviewRow, "Dev Previews");
    /* Auto tone / Auto white balance being solved across the selection (the Basic Auto
       button, or a preset / paste carrying Auto settings): a decode per image, seconds
       each on raws. Amber: unclaimed above. */
    progressPresetAutoRow = progress->addRow("PresetAuto", 2, G::progressPresetAutoColor,
                                             Progress::Fill::FromStart);
    progress->setRowText(progressPresetAutoRow, "Auto Settings");
    /* The background catalog scan over the user's designated roots. Minutes to hours of
       reading the user is not waiting on, so it reports here beside the other background
       work rather than under a popup. Teal: unclaimed by the rows above. */
    progressCatalogRow = progress->addRow("Catalog", 2, G::progressCatalogColor,
                                          Progress::Fill::FromStart);
    /*  The Library's sources being checked for changes (CatalogScanner) -- run by Scan
        Now and automatically on entering the Library. */
    progress->setRowText(progressCatalogRow, "Scanning for changes");
    /*  LOADING A CATALOG RESULT. At 150k rows the streamed fill runs for seconds, and the
        central message saying "x of y images loading" is covered as soon as the grid
        paints; this row keeps the answer visible in the status bar until the last row
        is in. A label that never changes (see Progress::setRowToolTip for why); the
        counts are its tooltip. */
    progressCatalogLoadRow = progress->addRow("CatalogLoad", 2, G::progressCatalogLoadColor,
                                              Progress::Fill::FromStart);
    progress->setRowText(progressCatalogLoadRow, "Loading");
    /* An export run: the Export dialog closes as soon as Export is pressed, and the
       render / save / metadata of each image, then the catalog update, report here.
       What is happening, and "Esc to stop", is the tooltip (MW::onExportStage). Green:
       unclaimed by the rows above. */
    progressExportRow = progress->addRow("Export", 2, G::progressExportColor,
                                         Progress::Fill::FromStart);
    progress->setRowText(progressExportRow, "Exporting");
    /* An Image Merge (Tools > Merge, HdrMergeJob): each frame's decode and merge,
       then the preview and the write. The stage is the tooltip (MW::onHdrMergeStage).
       Olive, the Focus Stack row's: a merge is that tool's sibling, and the two rarely
       run together. */
    progressMergeRow = progress->addRow("Merge", 2, G::progressFocusStackColor,
                                        Progress::Fill::FromStart);
    progress->setRowText(progressMergeRow, "Merging");
    /*  The Library duplicates check (Cache/duplicates.h): the Manage Catalog button's
        whole-Library pass, and the checks of new images that run longer than a second.
        Counts in the tooltip (MW::createDuplicates). */
    progressDuplicatesRow = progress->addRow("Duplicates", 2, G::progressDuplicatesColor,
                                             Progress::Fill::FromStart);
    progress->setRowText(progressDuplicatesRow, "Duplicates");
    /*  A rating, color class, keyword or text-field edit writing the sidecars of a
        large selection (Utilities/editprogress.h). Shown only once the edit has run, or
        is projected to run, past a second; what and how many is the tooltip. */
    progressEditRow = progress->addRow("Edit", 2, G::progressEditColor,
                                       Progress::Fill::FromStart);
    progress->setRowText(progressEditRow, "Saving metadata");
    EditProgress::install(progress, progressEditRow, statusBar());

    /*  EMBEDDED TIFF THUMBNAILS (ImageFormats/Tiff/tiffthumbembedder.h, Documentation
        3.6.3.3). A .tif without a thumbnail of its own is given one, on a pool thread,
        when its icon lands with "Permit image file modification" on. The row shows while
        thumbnails are being written; the rose of "Saving metadata", the other writer
        into the user's files (one fewer G:: color, Main/global.h). */
    {
        TiffThumbEmbedder *embedder = TiffThumbEmbedder::instance();   // GUI thread
        const int row = progress->addRow("TiffThumbs", 2, G::progressEditColor,
                                         Progress::Fill::FromStart);
        progress->setRowText(row, "Adding thumbnails");
        connect(embedder, &TiffThumbEmbedder::writing, this,
                [this, row](int written, int pending) {
            if (!progress) return;
            const int total = written + pending + 1;
            progress->updateProgress(row, written, total);
            progress->setRowToolTip(row, QString("Adding thumbnails to TIFF files that "
                                                 "have none: %1 of %2. \"Permit image file "
                                                 "modification\" is on.")
                                             .arg(written + 1).arg(total));
        });
        // only the file's thumbnail changed: the catalog row is not out of date
        connect(embedder, &TiffThumbEmbedder::embedded, this,
                [this](QString fPath) { restampCatalogAfterOwnWrite(fPath); });

        /*  Failures are told, once the bursts settle: icons land a chunk at a time, so
            one burst rarely holds them all. */
        auto failed = std::make_shared<QStringList>();
        auto failTimer = new QTimer(this);
        failTimer->setSingleShot(true);
        failTimer->setInterval(1500);
        connect(failTimer, &QTimer::timeout, this, [failed] {
            if (failed->isEmpty() || !G::popup) return;
            const int n = int(failed->size());
            QStringList shown;
            for (const QString &line : failed->mid(0, 5)) shown << line.toHtmlEscaped();
            if (n > 5) shown << QString("... and %1 more (see the issue log)").arg(n - 5);
            G::popup->showPopup(QString("Could not add a thumbnail to %1 TIFF file%2:<p>%3")
                                    .arg(n).arg(n == 1 ? "" : "s").arg(shown.join("<br>")),
                                6000, true, 0.75, Qt::AlignLeft);
            failed->clear();
        });
        connect(embedder, &TiffThumbEmbedder::burstDone, this,
                [this, row, failed, failTimer](int, QStringList paths, QStringList reasons) {
            if (progress) progress->clearProgress(row);
            for (int i = 0; i < paths.size(); ++i)
                failed->append(QFileInfo(paths.at(i)).fileName() + ": "
                               + reasons.value(i));
            if (!failed->isEmpty()) failTimer->start();
        });
    }
    /*  READING LARGE FILES FROM A NETWORK SHARE (File/netfetch.h, Documentation 9.12).
        Every such read is told, and every one can be stopped with Esc:
          o the image the loupe shows: a held popup -- its name, the computer, MB of MB,
            the seconds -- from half a second in until the read ends (reset LAST);
          o the others (thumbnails, the cache's neighbors): this status-bar row, files
            done of files in the burst, with what and how much in the tooltip;
          o a failure: a popup with the reason (the image on screen at once; the others
            gathered for 1.5 s, as the TIFF thumbnail failures above).
        Polled while busy (300 ms): the reads run on worker threads and say only when
        they start and end. */
    {
        const int row = progress->addRow("Network", 2, G::progressCatalogColor,
                                         Progress::Fill::FromStart);
        progress->setRowText(row, "Reading from network");
        struct NetUi {
            bool popupShown = false;
            int burstDone = 0;
            QStringList failed;
            QString failedFrom;
        };
        auto ui = std::make_shared<NetUi>();
        auto tick = new QTimer(this);
        tick->setInterval(300);
        auto failTimer = new QTimer(this);
        failTimer->setSingleShot(true);
        failTimer->setInterval(1500);
        auto mb = [](qint64 bytes) {
            return QString::number(double(bytes) / (1 << 20), 'f', 0);
        };
        connect(tick, &QTimer::timeout, this, [this, row, ui, tick, mb] {
            const QList<NetFetch::Item> items = NetFetch::instance().items();
            if (items.isEmpty()) {
                tick->stop();
                if (progress) progress->clearProgress(row);
                ui->burstDone = 0;
                if (imageView) imageView->viewport()->update();
                if (ui->popupShown && G::popup) G::popup->reset();      // LAST
                ui->popupShown = false;
                return;
            }
            NetServers &net = NetServers::instance();
            int fgIndex = -1, reading = 0, waiting = 0;
            qint64 done = 0, total = 0;
            QString from;
            for (int i = 0; i < items.size(); ++i) {
                const NetFetch::Item &it = items.at(i);
                if (it.foreground) { fgIndex = i; continue; }
                it.reading ? ++reading : ++waiting;
                done += it.done;
                total += it.total;
                if (from.isEmpty()) from = net.serverOf(it.path);
            }

            // the image on screen
            if (fgIndex >= 0 && items.at(fgIndex).ms >= 500 && G::popup) {
                const NetFetch::Item &it = items.at(fgIndex);
                const QString name = QFileInfo(it.path).fileName();
                QString text = it.reading
                    ? tr("Reading %1 from %2\n%3 of %4 MB, %5 s")
                          .arg(name, net.serverOf(it.path), mb(it.done), mb(it.total))
                          .arg(it.ms / 1000)
                    : tr("Waiting to read %1 from %2 ...")
                          .arg(name, net.serverOf(it.path));
                text += "\n" + tr("Press Esc to stop.");
                G::popup->showPopupNow(text, 0, true, 0.75);
                ui->popupShown = true;
                if (imageView) imageView->viewport()->update();     // the chip
            }
            else if (fgIndex < 0 && ui->popupShown && G::popup) {
                G::popup->reset();
                ui->popupShown = false;
            }

            // the others
            const int others = reading + waiting;
            if (!progress) return;
            if (others == 0) { progress->clearProgress(row); return; }
            progress->updateProgress(row, ui->burstDone, ui->burstDone + others);
            progress->setRowToolTip(row, tr(
                "Reading %1 large file(s) from %2: %3 reading, %4 waiting, %5 of %6 MB. "
                "A file of 8 MB or more on a network share is read whole when its "
                "thumbnail or the full image needs it, at most two at a time and never "
                "ahead of the image in the loupe. Press Esc to stop.")
                .arg(others).arg(from).arg(reading).arg(waiting).arg(mb(done), mb(total)));
        });
        /*  Esc: the popup is the Esc handler's message now, not ours to reset. */
        connect(&NetFetch::instance(), &NetFetch::stoppedAll, this, [ui] {
            ui->popupShown = false;
        });
        connect(&NetFetch::instance(), &NetFetch::started, this, [tick] {
            if (!tick->isActive()) tick->start();
        }, Qt::QueuedConnection);
        connect(&NetFetch::instance(), &NetFetch::finished, this,
                [this, ui, failTimer](const QString &path, int result, const QString &error) {
            const bool onScreen = path == NetFetch::instance().foreground();
            if (!onScreen) ++ui->burstDone;
            if (imageView) imageView->viewport()->update();
            if (result != int(NetFetch::Result::Failed) || !G::popup) return;
            const QString from = NetServers::instance().serverOf(path);
            if (onScreen) {
                ui->popupShown = false;
                G::popup->reset();
                G::popup->showPopup(tr("Could not read %1 from %2:\n%3")
                                        .arg(QFileInfo(path).fileName(), from, error),
                                    6000, true, 0.75);
                return;
            }
            ui->failed << QFileInfo(path).fileName() + ": " + error;
            ui->failedFrom = from;
            failTimer->start();
        }, Qt::QueuedConnection);
        connect(failTimer, &QTimer::timeout, this, [ui] {
            if (ui->failed.isEmpty() || !G::popup) return;
            const int n = int(ui->failed.size());
            QStringList shown;
            for (const QString &line : ui->failed.mid(0, 5)) shown << line.toHtmlEscaped();
            if (n > 5) shown << QString("... and %1 more (see the issue log)").arg(n - 5);
            G::popup->showPopup(QString("Could not read %1 file%2 from %3:<p>%4")
                                    .arg(n).arg(n == 1 ? "" : "s")
                                    .arg(ui->failedFrom.toHtmlEscaped(), shown.join("<br>")),
                                6000, true, 0.75, Qt::AlignLeft);
            ui->failed.clear();
        });
        /*  Into or out of the loupe changes which read goes first. Queued: the switch
            is part of a mode change still being made. */
        connect(centralLayout, &QStackedLayout::currentChanged, this,
                [this] { updateNetForeground(); }, Qt::QueuedConnection);
    }

    connect(dm, &DataModel::catalogFillProgress, this, [this](int done, int total) {
        if (!progress) return;
        if (total <= 0) {
            progress->clearProgress(progressCatalogLoadRow);
            progress->setRowToolTip(progressCatalogLoadRow, QString());
            return;
        }
        const QLocale loc;
        progress->setRowToolTip(progressCatalogLoadRow,
                                QString("Loading %1 of %2 images")
                                    .arg(loc.toString(done), loc.toString(total)));
        progress->updateProgress(progressCatalogLoadRow, done, total);
    });
    connect(progress, &Progress::clicked, this, [this]() {
        preferences("CacheHeader");
    });
    connect(progress, &Progress::heightChanged, this, [this](int h) {
        /* Never shrink the status bar below the height it had before Progress
           was added (captured at the end of createStatusBar); only grow it when
           Progress needs more room.

           QStatusBar centers its widgets and reserves a small vertical margin.
           When Progress's preferred height equals the bar height it gets
           compressed by that margin, squeezing out its reserved top/bottom
           padding. Request a little extra height so Progress always receives its
           full preferred height (its sizeHint caps it, so the extra just becomes
           QStatusBar's outer margin). */
        int overhead = 4;
        if (statusBar()->layout()) {
            QMargins m = statusBar()->layout()->contentsMargins();
            overhead = qMax(overhead, m.top() + m.bottom());
        }
        statusBar()->setMinimumHeight(qMax(statusBarBaseHeight, h + overhead));
    });
    statusBar()->addPermanentWidget(progress, 1);

    // end progressbar

    statusBarSpacer = new QLabel;
    statusBarSpacer->setText(" ");
    statusBar()->addPermanentWidget(statusBarSpacer);

    // label to show metadataThreadRunning status
    // QFontMetrics fm(metadataThreadRunningLabel->font());
    // int charWidth = fm.horizontalAdvance(QStringLiteral("◉")) * 1.3;
    // qDebug() << "charWidth =" << charWidth;
    // metadataThreadRunningLabel->setFixedWidth(charWidth);
    metadataThreadRunningLabel->setObjectName("MetadataCacheStatus");
    /* The cache lights are set aside (MW::showCacheLights): built and kept updated, but
       not added to the status bar, so they reserve no room in it. */
    if (showCacheLights) statusBar()->addPermanentWidget(metadataThreadRunningLabel);
    QString tip = "Metadata and Icon caching:\n";
    tip += "\n";
    tip += "  • Green:    \tAll cached\n";
    tip += "  • Red:      \tCaching in progress\n";
    tip += "  • Orange:   \tCaching had a hickup\n";
    tip += "  • Gray:     \tEmpty folder, no images to cache\n";
    metadataThreadRunningLabel->setToolTip(tip);

    // label to show imageThreadRunning status
    imageThreadRunningLabel = new QLabel;
    if (showCacheLights) statusBar()->addPermanentWidget(imageThreadRunningLabel);
    bool isAutoSize = imageCache->getAutoMaxMB();
    quint64 maxMB = imageCache->getMaxMB();
    imageThreadRunningLabel->setObjectName("ImageCacheStatus");
    tip = getImageCacheRunningTip(isAutoSize, maxMB);
    imageThreadRunningLabel->setToolTip(tip);
    // imageThreadRunningLabel->setFixedWidth(charWidth);

    setCacheRunningLightsWidth();

    /* THE RIGHT END OF THE STATUS BAR, pinned 8 px in from the edge: the THUMBNAIL SIZER
       (a wedge slider taking the same steps as [ and ]), then the WORKSPACE HISTORY
       arrows (Previous / Next workspace, MW::StepWorkspaceHistory). Pinned rather than
       added as permanent widgets, which wandered across the bar during startup
       (RightEdgePin). The size grip (Windows, Linux) would sit beside them, not in the
       corner, so it is off; the window edges still resize. The sizer follows the grid
       and the thumbnails being shown or hidden itself (ThumbSizeControl::setViews); the
       arrows' enabled state and tooltips are MW::SyncWorkspaceHistory's. */
    statusBar()->setSizeGripEnabled(false);
    thumbSizeControl = new ThumbSizeControl;
    thumbSizeControl->setViews(gridView, thumbView);
    workspaceBackBtn = new BarBtn();
    workspaceBackBtn->setObjectName("workspaceBackBtn");
    workspaceBackBtn->setIcon(NavArrowIcon(false, 16));
    connect(workspaceBackBtn, &BarBtn::clicked, this, [this] { StepWorkspaceHistory(-1); });
    workspaceForwardBtn = new BarBtn();
    workspaceForwardBtn->setObjectName("workspaceForwardBtn");
    workspaceForwardBtn->setIcon(NavArrowIcon(true, 16));
    connect(workspaceForwardBtn, &BarBtn::clicked, this, [this] { StepWorkspaceHistory(1); });
    {
        QWidget *rightEnd = new QWidget;
        rightEnd->setObjectName("statusBarRightEnd");
        QHBoxLayout *rightLayout = new QHBoxLayout(rightEnd);
        rightLayout->setContentsMargins(0, 0, 0, 0);
        rightLayout->setSpacing(2);
        rightLayout->addWidget(thumbSizeControl);
        rightLayout->addSpacing(8);
        rightLayout->addWidget(workspaceBackBtn);
        rightLayout->addWidget(workspaceForwardBtn);
        RightEdgePin::Pin(rightEnd, statusBar(), 8);
    }
    SyncWorkspaceHistory();

    /* THE STATUS-BAR WORKFLOW SWITCHER -- HIDDEN. The Module dock across the top of the
       window (MW::createModuleDock) is now where the workflow is chosen. It is still
       BUILT, added and kept in sync, only not shown, so reinstating it is flipping the
       flag. Built by the same MW::buildWorkflowButtons as the Module dock, so the two rows
       trigger the same actions and MW::syncWorkflowSwitcher lights both. */
    const bool showStatusBarWorkflowSwitcher = false;
    {
        QWidget *switcher = new QWidget;
        switcher->setObjectName("workflowSwitcher");
        QHBoxLayout *switcherLayout = new QHBoxLayout(switcher);
        switcherLayout->setContentsMargins(4, 0, 4, 0);
        switcherLayout->setSpacing(2);
        buildWorkflowButtons(switcherLayout, workflowBtns, nullptr);
        styleWorkflowSwitcher();
        statusBar()->addWidget(switcher);
        switcher->setVisible(showStatusBarWorkflowSwitcher);
    }

    /* THE PICTURE CHIP, at the LEFT of the status bar: names the picture of the current
       image on the loupe (MW::getPictureShown: Developed / Original / Camera, or the
       picture a compare put up) AND is the control for it -- the state and its options
       in one place. Click: Show Edits (all images), the two compares, and the help page
       (populated in createMenus, after the actions exist). While edits are hidden it
       turns amber and says so, so an all-images switch can never be silently left on.
       Text and state: MW::syncPictureChip. Styled in WidgetCSS (QToolButton#pictureChip). */
    pictureChip = new QToolButton;
    pictureChip->setObjectName("pictureChip");
    pictureChip->setFocusPolicy(Qt::NoFocus);
    pictureChip->setCursor(Qt::PointingHandCursor);
    pictureChip->setPopupMode(QToolButton::InstantPopup);
    pictureChip->setToolButtonStyle(Qt::ToolButtonTextOnly);
    pictureChip->setMenu(new QMenu(pictureChip));
    pictureChip->setVisible(false);     // until there is an image to name
    statusBar()->addWidget(pictureChip);

    // add process progress bar to left side of statusBar
    progressBar = new QProgressBar;
    progressBar->setFixedSize(50, 8);
    progressBar->setTextVisible(false);
    progressBar->setVisible(false);
    statusBar()->addWidget(progressBar);

    // add status icons to left side of statusBar
    statusBarSpacer1 = new QLabel;
    statusBarSpacer1->setPixmap(QPixmap(1,5));
    statusBar()->addWidget(statusBarSpacer1);
    statusBar()->addWidget(modifyImagesBtn);
    /* useRawBtn removed from the status bar: raw-vs-preview decode is now owned by the Operation
       Mode (Preview=preview, Develop=raw; overridable in Develop via the "Edit source" selector).
       The button is still created + wired (toggleUseRawClick) in case we bring it back. */
    // statusBar()->addWidget(useRawBtn);
    statusBar()->addWidget(panToFocusToggleBtn);
    filterStatusLabel->setPixmap(QPixmap(":/images/icon16/filter.png"));
    filterStatusLabel->setAlignment(Qt::AlignVCenter);
    statusBar()->addWidget(filterStatusLabel);
    // deprecated
    // subfolderStatusLabel->setPixmap(QPixmap(":/images/icon16/subfolders.png"));
    // statusBar()->addWidget(subfolderStatusLabel);
    statusBar()->addWidget(rawJpgStatusBtn);
    /* Sort direction (A-Z / Z-A) then the sort column chip, last of the buttons. The
       chip names the sort column; click for the Sort menu's columns. Its menu is filled
       in createSortMenu (the sort actions do not exist yet), its text and tooltip in
       MW::syncSortChip. Styled in WidgetCSS (QToolButton#sortChip). */
    statusBar()->addWidget(reverseSortBtn);
    sortChip = new QToolButton;
    sortChip->setObjectName("sortChip");
    sortChip->setFocusPolicy(Qt::NoFocus);
    sortChip->setCursor(Qt::PointingHandCursor);
    sortChip->setPopupMode(QToolButton::InstantPopup);
    sortChip->setToolButtonStyle(Qt::ToolButtonTextOnly);
    sortChip->setMenu(new QMenu(sortChip));
    sortChip->setText("File name \u25BE");
    statusBar()->addWidget(sortChip);
    slideShowStatusLabel->setPixmap(QPixmap(":/images/icon16/slideshow.png"));
    statusBar()->addWidget(slideShowStatusLabel);

    setThreadRunStatusInactive();

    // general status on left side of status bar
    statusLabel = new QLabel;
    statusLabel->setObjectName("statusLabel");
    statusBar()->addWidget(statusLabel);

    /* Apply the show-caching-progress preference (G::showCacheProgress, loaded in
       MW::loadSettings). ImageCache and MetaRead read G::showCacheProgress directly.
       Gate the cache rows (ImageCache + MetaRead) on the preference so they stay
       hidden when "show caching progress" is off. Progress manages its own container
       visibility from its row content, so we don't toggle the widget here. */
    setCacheProgressEnabled(G::showCacheProgress);

    /* Capture the status bar height with all the other widgets but without
       Progress. The heightChanged handler keeps the bar at least this tall so
       the other status text is never clipped when Progress collapses. */
    bool wasVisible = progress->isVisibleTo(statusBar());
    progress->setVisible(false);
    statusBarBaseHeight = statusBar()->sizeHint().height();
    progress->setVisible(wasVisible);
    statusBar()->setMinimumHeight(qMax(statusBarBaseHeight, progress->preferredHeight()));
}

void MW::createFolderDock()
{
    if (G::isLogger) G::log("MW::createFolderDock");
    /*  "Folders" on the tab and in the title bar. The panel held Library | Folders for a
        while (the "Source" panel); the source is now chosen at the left end of the
        Module dock and this panel is the folder tree only. This string is the KEY for
        dockTextNames, the tab-graphic maps (graphicFor/dockFor), dockForTabText and
        dockTabToolTip, but every one of those reads the variable. Saved layouts key on
        the dock's objectName ("FolderDock", unchanged), not on its title. */
    folderDockTabText = "Folders";
    // folderDockTabText = "  📁  ";
    QPixmap pm(":/images/icon16/anchor.png");
    folderDockTabRichText = "test";
    // folderDockTabRichText = Utilities::pixmapToString(pm);
    dockTextNames << folderDockTabText;
    folderDock = new DockWidget(folderDockTabText, "FolderDock", this);  // Folders 📁
    // folderDock->setObjectName("FoldersDock");
    /*  LIBTREE IS BUILT BUT NOT SHOWN. The Folders panel is FSTree only; the Library is
        narrowed from the Filters panel. LibTree stays because MW::updateLibraryTree feeds
        Bookmarks' Library counts through it. Parented and hidden so it never surfaces as
        a stray child of the main window. */
    libTree = new LibTree("(99999", 10);
    libTree->setParent(this);
    libTree->hide();
    connect(libTree, &LibTree::folderFilterRequested,
            this, &MW::applyLibraryFolderFilter);
    connect(libTree, &LibTree::revealInFoldersRequested, this, [this](const QString &p) {
        /*  Folders first, so the folder is loaded the ordinary way and the toggle and the
            tree agree about what is being looked at. */
        if (fsTree->select(p, "None", "LibTree::revealInFolders"))
            setScope(G::Scope::Folders, "LibTree::revealInFolders");
    });
    connect(libTree, &LibTree::showInFileManagerRequested,
            this, &MW::revealInFileBrowser);
    connect(libTree, &LibTree::manageCatalogRequested, this, &MW::manageCatalogRoots);
    connect(libTree, &QTreeWidget::itemExpanded, this, [this] {
        settings->setValue("LibTreeExpanded", libTree->expandedPaths());
    });
    connect(libTree, &QTreeWidget::itemCollapsed, this, [this] {
        settings->setValue("LibTreeExpanded", libTree->expandedPaths());
    });
    libTree->setExpandedPaths(settings->value("LibTreeExpanded").toStringList());

    folderDock->setWidget(fsTree);
    connect(folderDock, &DockWidget::focus, this, &MW::focusOnDock);
    // customize the folderDock titlebar
    QHBoxLayout *folderTitleLayout = new QHBoxLayout();
    folderTitleLayout->setContentsMargins(0, 0, 0, 0);
    folderTitleLayout->setSpacing(0);
    folderTitleBar = new DockTitleBar("Folders", folderTitleLayout);
    folderDock->setTitleBarWidget(folderTitleBar);
    folderTitleBar->setToolTip(dockTabToolTip(folderDockTabText));

    // The folders tab starts with its text title; when G::useDockTitleGraphic
    // is on, MW::updateDockTabGraphics swaps text<->graphic per available width.

    // add widgets to the right side of the title bar layout
    // toggle expansion button
    BarBtn *folderRefreshBtn = new BarBtn();
    folderRefreshBtn->setIcon(":/images/icon16/refresh.png", G::iconOpacity);
    folderRefreshBtn->setToolTip("Refresh folders and image counts");
    //folderRefreshBtn->setStyleSheet("QToolTip { color: red;}");
    connect(folderRefreshBtn, &BarBtn::clicked, this, &MW::refresh);
    folderTitleLayout->addWidget(folderRefreshBtn);

    // Spacer
    folderTitleLayout->addSpacing(5);

    // preferences button
    BarBtn *folderGearBtn = new BarBtn();
    folderGearBtn->setIcon(":/images/icon16/gear.png", G::iconOpacity);
    folderGearBtn->setToolTip("Preferences");
    connect(folderGearBtn, &BarBtn::clicked, this, &MW::allPreferences);
    folderTitleLayout->addWidget(folderGearBtn);

    // Spacer
    folderTitleLayout->addSpacing(10);

    // question mark button
    BarBtn *folderQuestionBtn = new BarBtn();
    folderQuestionBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    folderQuestionBtn->setToolTip("How this works: the Folders panel");
    connect(folderQuestionBtn, &BarBtn::clicked, fsTree, &FSTree::howThisWorks);
    folderTitleLayout->addWidget(folderQuestionBtn);

    // Spacer
    folderTitleLayout->addSpacing(10);

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *folderCollapseBtn = new BarBtn();
        folderCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        folderCollapseBtn->setToolTip("Collapse panel.");
        connect(folderCollapseBtn, &BarBtn::clicked, folderDock, &DockWidget::toggleCollapsed);
        connect(folderDock, &DockWidget::collapsedChanged, folderCollapseBtn, [folderCollapseBtn](bool c){
            folderCollapseBtn->setIcon(QIcon(c ? ":/images/icon16/expand.png" : ":/images/icon16/collapse.png"));
            folderCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        folderTitleLayout->addWidget(folderCollapseBtn);

        // Spacer
        folderTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *folderCloseBtn = new BarBtn();
    folderCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    folderCloseBtn->setToolTip("Hide the Folders Panel");
    connect(folderCloseBtn, &BarBtn::clicked, this, &MW::closeFolderDock);
    folderTitleLayout->addWidget(folderCloseBtn);

    // Spacer
    folderTitleLayout->addSpacing(5);

    connect(folderDock, &QDockWidget::visibilityChanged, this, &MW::folderDockVisibilityChange);
}

QString MW::segmentedOptionCss(int fontPt, bool boldSelected, int vPad) const
{
/*
    One look for every "A | B | C" choice in the chrome: no button frames, the selected
    option in G::selectedOptionColor (bold when boldSelected -- Library | Folders is, the
    Module dock is not), the others in G::textColor, and the " | " separators (QLabels)
    in the same text color. The weight is set on the unchecked state too, so a
    stylesheet rule, not the inherited font, decides it.
*/
    const QString size = fontPt > 0 ? QString(" font-size:%1pt;").arg(fontPt) : QString();
    return QString(
        "QToolButton { border:none; padding:%5px 6px; background:transparent;"
        "  color:%1; font-weight:normal;%3 }"
        "QToolButton:checked { color:%2; font-weight:%6; }"
        "QToolButton:disabled { color:%4; }"
        "QLabel { color:%1; background:transparent; border:none; padding:0;%3 }")
        .arg(G::textColor.name(), G::selectedOptionColor.name(), size, G::disabledColor.name())
        .arg(vPad)
        .arg(boldSelected ? "bold" : "normal");
}

void MW::createFavDock()
{
    if (G::isLogger) G::log("MW::createFavDock");
    favDockTabText = "Bookmarks";
    // favDockTabText = "  🔖  ";
    dockTextNames << favDockTabText;
    favDock = new DockWidget(favDockTabText, "BookmarkDock", this);  // Bookmarks📗 🔖 🏷️ 🗂️
    // favDock->setObjectName("Bookmarks");
    /*  NO CATALOG TREE HERE. It was offered above both scope trees on the reasoning
        that scope is chosen in either -- but Bookmarks is a list of folders the user
        put there, and a row nobody bookmarked reads as clutter in it. One place to
        choose the catalog is enough, and the Source panel is where the tree it belongs
        beside actually lives. */
    favDock->setWidget(bookmarks);
    connect(favDock, &DockWidget::focus, this, &MW::focusOnDock);

    // customize the favDock titlebar
    QHBoxLayout *favTitleLayout = new QHBoxLayout();
    favTitleLayout->setContentsMargins(0, 0, 0, 0);
    favTitleLayout->setSpacing(0);
    favTitleBar = new DockTitleBar("Bookmarks", favTitleLayout);
    favDock->setTitleBarWidget(favTitleBar);
    favTitleBar->setToolTip(dockTabToolTip(favDockTabText));

    // add widgets to the right side of the title bar layout
    // refresh button
    BarBtn *favRefreshBtn = new BarBtn();
    favRefreshBtn->setIcon(":/images/icon16/refresh.png", G::iconOpacity);
    favRefreshBtn->setToolTip("Refresh bookmarks and image counts");
    connect(favRefreshBtn, &BarBtn::clicked, this, &MW::refresh);
    favTitleLayout->addWidget(favRefreshBtn);

    // Spacer
    favTitleLayout->addSpacing(5);

    // preferences button
    BarBtn *favGearBtn = new BarBtn();
    favGearBtn->setIcon(":/images/icon16/gear.png", G::iconOpacity);
    favGearBtn->setToolTip("Preferences");
    connect(favGearBtn, &BarBtn::clicked, this, &MW::allPreferences);
    favTitleLayout->addWidget(favGearBtn);

    // Spacer
    favTitleLayout->addSpacing(10);

    // question mark button
    BarBtn *favQuestionBtn = new BarBtn();
    favQuestionBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    favQuestionBtn->setToolTip("How this works: bookmark tips");
    connect(favQuestionBtn, &BarBtn::clicked, bookmarks, &BookMarks::howThisWorks);
    favTitleLayout->addWidget(favQuestionBtn);

    // Spacer
    favTitleLayout->addSpacing(10);

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *favCollapseBtn = new BarBtn();
        favCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        favCollapseBtn->setToolTip("Collapse panel.");
        connect(favCollapseBtn, &BarBtn::clicked, favDock, &DockWidget::toggleCollapsed);
        connect(favDock, &DockWidget::collapsedChanged, favCollapseBtn, [favCollapseBtn](bool c){
            favCollapseBtn->setIcon(QIcon(c ? ":/images/icon16/expand.png" : ":/images/icon16/collapse.png"));
            favCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        favTitleLayout->addWidget(favCollapseBtn);

        // Spacer
        favTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *favCloseBtn = new BarBtn();
    favCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    favCloseBtn->setToolTip("Hide the Bookmarks Panel");
    connect(favCloseBtn, &BarBtn::clicked, this, &MW::closeFavDock);
    favTitleLayout->addWidget(favCloseBtn);

    // Spacer
    favTitleLayout->addSpacing(5);
}

void MW::createFilterDock()
{
/*
    The Filter dock: with G::useFilterPanel it also carries the Catalog panel's function,
    folded in behind a scope switch (Here/Everywhere). See Views/filterpanel.h. The tab is
    labelled "Filters" either way -- only the panel's reach changes, not the dock.

    IT IS THE SAME DOCK OBJECT DELIBERATELY. Everything that reaches for filterDock -- the
    full-screen dock set, workspaces, solo mode, the view-mode enables, the
    collapsed-state restore, MW::showFilterDock -- keeps working untouched, and a
    WindowState saved before this change still restores, because the objectName Qt keys
    that state on has not changed.
*/
    if (G::isLogger) G::log("MW::createFilterDock");
    filterDockTabText = "Filters";
    // filterDockTabText = "  🤏  ";
    dockTextNames << filterDockTabText;
    filterDock = new DockWidget(filterDockTabText, "FilterDock", this);  // Filters 🤏♆🔻 🕎  <font color=\"red\"><b>♆</b></font> does not work

    // customize the filterDock titlebar
    QHBoxLayout *filterTitleLayout = new QHBoxLayout();
    filterTitleLayout->setContentsMargins(0, 0, 0, 0);
    filterTitleLayout->setSpacing(0);
    /*  THE TITLE CARRIES THE SCOPE -- "Filters (Folders)" or "Filters (Catalog)". The
        panel used to say which set it was searching in the search box's placeholder
        text, which vanished the moment anything was typed and was invisible while the
        Search category was collapsed. MW::setScope rewrites it; the TAB stays "Filters"
        either way, because a tab that changes width when the scope changes moves every
        other tab beside it. */
    filterTitleBar = new DockTitleBar(G::useFilterPanel ? "Filters (Folders)" : "Filters",
                                      filterTitleLayout);
    filterDock->setTitleBarWidget(filterTitleBar);
    filterTitleBar->setToolTip(dockTabToolTip(filterDockTabText));
    connect(filterDock, &DockWidget::focus, this, &MW::focusOnDock);

    // add widgets to the right side of the title bar layout
    /*  Back / Forward through the filter history are NOT here: they are the Previous /
        Next buttons of the row under the Browse panels (MW::createFilterNavBars).
        Nor is a refresh: every edit updates its own category, so a rebuild is only an
        escape hatch -- Filter > Rebuild filters (MW::updateAllFilters). */

    /*  Grouped / flat categories: two buttons that alternate, only the one showing the
        current arrangement visible. Clicking it switches to the other. The action
        (created later, in createFilterActions) owns the state and the setting;
        MW::setFilterGroups decides which button shows. */
    filterGroupsBtn = new BarBtn();
    filterGroupsBtn->setIcon(":/images/icon16/groups.png", G::iconOpacity);
    filterGroupsBtn->setToolTip(tr("Filter categories are grouped under headings. Click "
                                   "to show them as one flat list."));
    connect(filterGroupsBtn, &BarBtn::clicked, this, [this]{
        if (filterGroupsAction) filterGroupsAction->trigger();
    });
    filterTitleLayout->addWidget(filterGroupsBtn);

    filterFlatBtn = new BarBtn();
    filterFlatBtn->setIcon(":/images/icon16/flat.png", G::iconOpacity);
    filterFlatBtn->setToolTip(tr("Filter categories are one flat list. Click to group "
                                 "them under headings."));
    connect(filterFlatBtn, &BarBtn::clicked, this, [this]{
        if (filterGroupsAction) filterGroupsAction->trigger();
    });
    filterTitleLayout->addWidget(filterFlatBtn);
    filterFlatBtn->hide();

    // Spacer
    filterTitleLayout->addSpacing(5);

    /*  THE TITLE IS LIT WHILE ANYTHING FILTERS, in the color a filtering category's
        header uses -- so a panel scrolled or collapsed away from the lit category, or a
        docked-but-tabbed panel, still says the view is filtered. */
    connect(filters, &Filters::filteringChanged, this, [this](bool on){
        filterTitleBar->setTitleColor(on ? G::attentionColor : QColor());
    });
    /*  Clear filters (action, menu item, panel button) is enabled exactly while the
        panel holds a check -- see Filters::notifyFilteringState. updateStatusBar sets it
        too, but alone it missed checks restored or cleared after its last run. */
    connect(filters, &Filters::anyFilterChanged, this, [this](bool any){
        G::isFilter = any;
        if (clearAllFiltersAction) clearAllFiltersAction->setEnabled(any);
    });

    // preferences button
    BarBtn *filterGearBtn = new BarBtn();
    filterGearBtn->setIcon(":/images/icon16/gear.png", G::iconOpacity);
    filterGearBtn->setToolTip("Preferences");
    connect(filterGearBtn, &BarBtn::clicked, this, &MW::allPreferences);
    filterTitleLayout->addWidget(filterGearBtn);

    // Spacer
    filterTitleLayout->addSpacing(10);

    // question mark button
    BarBtn *filterQuestionBtn = new BarBtn();
    filterQuestionBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    /*  ONE ? FOR THE PANEL, and the query grammar is in it -- see Filters::howThisWorks.
        The search box that briefly lived above the tree had a ? of its own; two help
        buttons in one dock only ask the user which one to try. */
    filterQuestionBtn->setToolTip("How filters and queries work");
    connect(filterQuestionBtn, &BarBtn::clicked, filters, &Filters::howThisWorks);
    filterTitleLayout->addWidget(filterQuestionBtn);

    // Spacer
    filterTitleLayout->addSpacing(10);

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *filterCollapseBtn = new BarBtn();
        filterCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        filterCollapseBtn->setToolTip("Collapse panel.");
        connect(filterCollapseBtn, &BarBtn::clicked, filterDock, &DockWidget::toggleCollapsed);
        connect(filterDock, &DockWidget::collapsedChanged, filterCollapseBtn, [filterCollapseBtn](bool c){
            filterCollapseBtn->setIcon(QIcon(c ? ":/images/icon16/expand.png" : ":/images/icon16/collapse.png"));
            filterCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        filterTitleLayout->addWidget(filterCollapseBtn);

        // Spacer
        filterTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *filterCloseBtn = new BarBtn();
    filterCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    filterCloseBtn->setToolTip("Hide the Filters Panel");
    connect(filterCloseBtn, &BarBtn::clicked, this, &MW::closeFilterDock);
    filterTitleLayout->addWidget(filterCloseBtn);

    // Spacer
    filterTitleLayout->addSpacing(5);

    // Inside dock set layout for a text label, a progress bar and the filters tree
    QVBoxLayout *msgLayout = new QVBoxLayout();
    msgLayout->setContentsMargins(0, 0, 0, 0);
    msgLayout->setSpacing(0);
    msgLayout->addWidget(filters->filterLabel);
    msgLayout->addWidget(filters->bfProgressBar);
    filters->msgFrame = new QFrame;
    filters->msgFrame->setLayout(msgLayout);
    filters->msgFrame->setVisible(false);

    QVBoxLayout *filterLayout = new QVBoxLayout();
    filterLayout->setContentsMargins(0, 0, 0, 0);
    filterLayout->addWidget(filters->msgFrame);

    if (G::useFilterPanel) {
        /* FilterPanel re-parents the filters tree into its own layout, so the tree is the
           SAME widget in both scopes rather than a copy that could drift. */
        filterPanel = new FilterPanel(filters);
        filterLayout->addWidget(filterPanel);
        connect(filterPanel, &FilterPanel::loadResults, this, &MW::loadCatalogRows);
        connect(filterPanel, &FilterPanel::resultsDelta, this, &MW::applyCatalogDelta);
        filterPanel->setLoadedTest([this](const QString &p) { return dm->fPathRowContains(p); });
        /*  No load is coming, so nothing else would lift the cover MW::setScope raised
            on entering the Library. A no-op when no cover is up. */
        connect(filterPanel, &FilterPanel::searchNotLoaded, this, [this]{
            if (!loadCurtainUp) return;
            /*  Nothing loaded underneath: say so, rather than uncover a stale
                "Loading the library." */
            if (dm->rowCount() == 0) setCentralMessage(tr("No images to show."));
            lowerLoadCurtain("FilterPanel::searchNotLoaded", true);
        });
        /* Returning to Folders: the tree is holding catalog values, so rebuild it from
           the datamodel. buildFilters->reset() clears the catalog items (and the checks
           that went with them) before build() repopulates from the model. */
    /*  The panel reports its own scope flips; MW mirrors them to the Source
        panel's Folders | Library toggle. */
    connect(filterPanel, &FilterPanel::scopeChanged, this, [this](int sc){
        /*  Switching to Everywhere with nothing catalogued would leave the panel
            searching an empty index, so the window that fills it opens instead and the
            selector goes back to Here -- a scope the panel shows but cannot answer is
            the dead end MW::catalogEmptyOpenManage exists to close. Putting the
            selector back re-enters this lambda once and stops: MW::setScope
            early-returns when the scope already matches. */
        if (sc == FilterPanel::CatalogScope
            && catalogEmptyOpenManage("FilterPanel::scopeChanged")) {
            filterPanel->setScope(FilterPanel::FolderScope);
            return;
        }
        /*  Read BEFORE setScope: MW::setScope sets G::scope and only then pushes the
            scope into this panel, so a flip MW made itself arrives here with G::scope
            already Folders. Only a flip that starts in the catalog is the user's. */
        const bool leavingCatalog = (G::scope == G::Scope::Catalog);
        setScope(sc == FilterPanel::CatalogScope ? G::Scope::Catalog
                                               : G::Scope::Folders,
                 "FilterPanel::scopeChanged");
        /*  COMING BACK TO Here PUTS THE FOLDER HIGHLIGHT BACK. MW::setScope clears the
            Folders tree selection when the catalog becomes the scope, and this selector
            is the one way back to Folders that does NOT go through a folder click -- so
            without this the tree would show no selection while its folders are exactly
            what is loaded. Re-selecting from dm->folderList only here, and not in
            setScope itself, because MW::folderSelectionChange calls setScope(Folders)
            BEFORE folderList has the folder just clicked: doing it there would undo the
            click. syncSelectionToFolders does not re-emit (see its comment).

            A FOLDER CLICK ALSO ARRIVES HERE, as the echo of MW::setScope(Folders) from
            MW::folderSelectionChange -- before the catalog rows are replaced. Syncing
            then selected every parent folder of the catalog results and buried the
            folder just clicked, so the echo is skipped (leavingCatalog is false).

            And folderList is only what the tree shows when the datamodel holds a FOLDER
            load. After a catalog load it is every parent folder of the results, so the
            tree is cleared instead -- the same rule as MW::folderSelectionChange's
            refusal path. */
        if (sc == FilterPanel::FolderScope && fsTree && leavingCatalog) {
            const bool foldersLoaded = (dm->scopeRequest().scope == G::Scope::Folders);
            fsTree->syncSelectionToFolders(foldersLoaded ? dm->folderList
                                                         : QStringList());
        }
    });

        connect(filterPanel, &FilterPanel::rebuildFolderCategoriesRequested, this, [this]{
            if (G::isInitializing) return;
            /*  THE QUERY IS CARRIED ACROSS THE REBUILD. It lives in the Search row of the
                tree, and BuildFilters::reset clears that row along with every other item
                (Filters::clearAll -> setSearchNewFolder), so a query asked of the catalog
                would be silently dropped on the way back to the folder -- which is the
                hand-off the two scopes exist for. Captured before the reset and written
                back after it; setSearchText emits the filterChange itself. */
            const QString query = filters->currentSearchText();
            buildFilters->reset(false /*collapse*/);
            buildFiltersWhenModelReady(dm->instance);
            if (query.isEmpty())
                filterChange("FilterPanel::rebuildFolderCategoriesRequested");
            else
                filters->setSearchText(query);
        });
        /* Refresh when the dock is actually shown rather than on every folder load:
           re-reading the catalog categories is a query per category, and it is only worth
           doing for a panel someone is looking at. */
        connect(filterDock, &QDockWidget::visibilityChanged, this, [this](bool visible){
            if (visible && filterPanel) filterPanel->refresh();
        });
    }
    else {
        filterLayout->addWidget(filters);
    }

    QFrame *frame = new QFrame;
    frame->setLayout(filterLayout);
    filterDock->setWidget(frame);
}

void MW::createCatalogDock()
{
/*
    The Catalog dock -- search every image Winnow has catalogued, not just the folder
    that is loaded. See notes/Documentation.txt "The Catalog (Cross-folder Search)".

    Its results are LOADED rather than filtered, so it is a sibling of the Folders and
    Bookmarks docks (things that put images in the model) as much as of Filters (which
    narrows what is already there). It is tabbed with them on the left for that reason.
*/
    if (G::isLogger) G::log("MW::createCatalogDock");

    /* With the Filter dock there is no separate Catalog panel: its search box, keyword
       category and Load button are the Catalog scope of the one panel. catalogDock and
       catalogView stay NULL, and every entry point that used to show this dock
       (File > Open Catalog, Window > Search Catalog, the full-screen dock set) switches the Filter
       dock's scope instead. */
    if (G::useFilterPanel) return;

    catalogDockTabText = "Catalog";
    dockTextNames << catalogDockTabText;
    catalogDock = new DockWidget(catalogDockTabText, "CatalogDock", this);

    QHBoxLayout *catalogTitleLayout = new QHBoxLayout();
    catalogTitleLayout->setContentsMargins(0, 0, 0, 0);
    catalogTitleLayout->setSpacing(0);
    catalogTitleBar = new DockTitleBar("Catalog", catalogTitleLayout);
    catalogDock->setTitleBarWidget(catalogTitleBar);
    catalogTitleBar->setToolTip(dockTabToolTip(catalogDockTabText));
    connect(catalogDock, &DockWidget::focus, this, &MW::focusOnDock);

    // refresh button -- re-read the keyword categories and the catalog size
    BarBtn *catalogRefreshBtn = new BarBtn();
    catalogRefreshBtn->setIcon(":/images/icon16/refresh.png", G::iconOpacity);
    catalogRefreshBtn->setToolTip("Update the catalog keyword list");
    connect(catalogRefreshBtn, &BarBtn::clicked, this, [this]{ catalogView->refresh(); });
    catalogTitleLayout->addWidget(catalogRefreshBtn);

    catalogTitleLayout->addSpacing(10);

    BarBtn *catalogGearBtn = new BarBtn();
    catalogGearBtn->setIcon(":/images/icon16/gear.png", G::iconOpacity);
    catalogGearBtn->setToolTip("Preferences");
    connect(catalogGearBtn, &BarBtn::clicked, this, &MW::allPreferences);
    catalogTitleLayout->addWidget(catalogGearBtn);

    catalogTitleLayout->addSpacing(10);

    if (G::useDWCollapse) {
        BarBtn *catalogCollapseBtn = new BarBtn();
        catalogCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        catalogCollapseBtn->setToolTip("Collapse panel.");
        connect(catalogCollapseBtn, &BarBtn::clicked, catalogDock,
                &DockWidget::toggleCollapsed);
        connect(catalogDock, &DockWidget::collapsedChanged, catalogCollapseBtn,
                [catalogCollapseBtn](bool c){
                    catalogCollapseBtn->setIcon(
                        QIcon(c ? ":/images/icon16/expand.png"
                                : ":/images/icon16/collapse.png"));
                    catalogCollapseBtn->setToolTip(c ? "Expand panel."
                                                    : "Collapse panel.");
                });
        catalogTitleLayout->addWidget(catalogCollapseBtn);
        catalogTitleLayout->addSpacing(10);
    }

    BarBtn *catalogCloseBtn = new BarBtn();
    catalogCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    catalogCloseBtn->setToolTip("Hide the Catalog Panel");
    connect(catalogCloseBtn, &BarBtn::clicked, this, &MW::closeCatalogDock);
    catalogTitleLayout->addWidget(catalogCloseBtn);

    catalogTitleLayout->addSpacing(5);

    catalogView = new CatalogView;
    catalogDock->setWidget(catalogView);

    /* The view never touches the datamodel: it reports paths and whether the user asked
       to Load (replace) or Add (append), and MW decides what either means. Both end in
       DataModel::addPaths, which emits folderChange, so MetaRead and then
       folderChangeCompleted run and the filters are rebuilt over the new row count
       without this having to arrange it. */
    connect(catalogView, &CatalogView::loadResults, this, &MW::loadCatalogResults);

    /* Which folders are indexed is CONFIGURATION and lives in its own dialog now, not in
       the lower third of the search panel. MW still owns the list and its persistence. */
    connect(catalogView, &CatalogView::manageRootsRequested, this,
            &MW::manageCatalogRoots);

    /* Refresh the categories when the dock is actually shown, rather than on every folder
       load: rebuilding the keyword tree is a query plus a tree build, and it is only
       worth doing for a panel someone is looking at. */
    connect(catalogDock, &QDockWidget::visibilityChanged, this, [this](bool visible){
        if (visible) catalogView->refresh();
    });
}

void MW::createMetadataDock()
{
    if (!G::useInfoView) return;
    if (G::isLogger) G::log("MW::createMetadataDock");

    metadataDockTabText = "Metadata";
    // metadataDockTabText = "  📷  ";
    dockTextNames << metadataDockTabText;
    metadataDock = new DockWidget(metadataDockTabText, "MetadataDock", this);    // Metadata
    metadataDock->setWidget(infoView);
    connect(metadataDock, &DockWidget::focus, this, &MW::focusOnDock);

    /* Experimenting to use rich text in QTabWidget for docks
    RichTextTabBar *tabBar = new RichTextTabBar();
    RichTextTabWidget *tabWidget = new RichTextTabWidget(metadataDock);
    tabWidget->setRichTextTabBar(tabBar);
    metadataDock->setTabIcon
    //*/

    // customize the metadataDock titlebar
    QHBoxLayout *metaTitleLayout = new QHBoxLayout();
    metaTitleLayout->setContentsMargins(0, 0, 0, 0);
    metaTitleLayout->setSpacing(0);
    metaTitleBar = new DockTitleBar("Metadata", metaTitleLayout);
    metadataDock->setTitleBarWidget(metaTitleBar);
    metaTitleBar->setToolTip(dockTabToolTip(metadataDockTabText));

    // add widgets to the right side of the title bar layout
    // preferences button
    BarBtn *metaGearBtn = new BarBtn();
    metaGearBtn->setIcon(":/images/icon16/gear.png", G::iconOpacity);
    metaGearBtn->setToolTip("Edit preferences including which items to show in this panel");
    connect(metaGearBtn, &BarBtn::clicked, this, &MW::infoViewPreferences);
    metaTitleLayout->addWidget(metaGearBtn);

    // Spacer
    metaTitleLayout->addSpacing(10);

    // question mark button
    BarBtn *metaQuestionBtn = new BarBtn();
    metaQuestionBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    metaQuestionBtn->setToolTip("How this works: metadata panel guide");
    connect(metaQuestionBtn, &BarBtn::clicked, infoView, &InfoView::howThisWorks);
    metaTitleLayout->addWidget(metaQuestionBtn);

    // Spacer
    metaTitleLayout->addSpacing(10);

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *metaCollapseBtn = new BarBtn();
        metaCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        metaCollapseBtn->setToolTip("Collapse panel.");
        connect(metaCollapseBtn, &BarBtn::clicked, metadataDock, &DockWidget::toggleCollapsed);
        connect(metadataDock, &DockWidget::collapsedChanged, metaCollapseBtn, [metaCollapseBtn](bool c){
            metaCollapseBtn->setIcon(c ? ":/images/icon16/expand.png" : ":/images/icon16/collapse.png", G::iconOpacity);
            metaCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        metaTitleLayout->addWidget(metaCollapseBtn);

        // Spacer
        metaTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *metaCloseBtn = new BarBtn();
    metaCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    metaCloseBtn->setToolTip("Hide the Metadata Panel");
    connect(metaCloseBtn, &BarBtn::clicked, this, &MW::closeMetadataDock);
    metaTitleLayout->addWidget(metaCloseBtn);

    // Spacer
    metaTitleLayout->addSpacing(5);
}

void MW::createThumbDock()
{
    if (G::isLogger) G::log("MW::createThumbDock");
    thumbDockTabText = "Film strip";
    dockTextNames << thumbDockTabText;
    thumbDock = new DockWidget(thumbDockTabText, "ThumbDock", this);  // Thumbnails
    // thumbDock = new QDockWidget("Thumbs", this);  // Thumbnails
    // thumbDock->setObjectName("ThumbDock");
    thumbDock->setWidget(thumbView);

    // thumbDock->titleBarWidget()->installEventFilter(thumbDock);

    // QWidget *thumbTitleBar = new QWidget();
    // thumbDock->setTitleBarWidget(thumbTitleBar);

    // customize the embelDock titlebar
    // QHBoxLayout *thumbTitleLayout = new QHBoxLayout();
    // thumbTitleLayout->setContentsMargins(0, 0, 0, 0);
    // thumbTitleLayout->setSpacing(0);
    // DockTitleBar *thumbTitleBar = new DockTitleBar("Thumbs", thumbTitleLayout);
    // thumbDock->setTitleBarWidget(thumbTitleBar);

    connect(thumbDock, &DockWidget::focus, this, &MW::focusOnDock);
    connect(thumbDock, &DockWidget::dockLocationChanged, this, &MW::setThumbDockFeatures);
    connect(thumbDock, &DockWidget::topLevelChanged, this, &MW::setThumbDockFloatFeatures);
    /*  thumbDock is not in the scheduleDockTabUpdate loop below (it has no tab), so it
        gets its own panel-probe marks -- and it is the dock the "thumbnails cut in half"
        report is about, so it is the one that most needs them. */
    connect(thumbDock, &DockWidget::dockLocationChanged, this,
            [](Qt::DockWidgetArea area) {
                if (!G::isPanelProbe) return;
                PanelProbe::Instance().MarkSettled(
                    "ThumbDock dropped in area " + QString::number(area));
            });
    connect(thumbDock, &DockWidget::topLevelChanged, this, [](bool floating) {
        if (!G::isPanelProbe) return;
        PanelProbe::Instance().MarkSettled(
            QString("ThumbDock ") + (floating ? "floated" : "re-docked"));
    });
    connect(thumbDock, &DockWidget::closeFloatingDock, this, &MW::closeThumbDock);

    // connect(thumbDock, &QDockWidget::dockLocationChanged, this, &MW::setThumbDockFeatures);
    // connect(thumbDock, &QDockWidget::topLevelChanged, this, &MW::setThumbDockFloatFeatures);
}

void MW::createEmbelDock()
{
    if (G::isLogger) G::log("MW::createEmbelDock");
    embelProperties = new EmbelProperties(this, settings);

    connect (embelProperties, &EmbelProperties::templateChanged, this, &MW::embelTemplateChange);
    connect (embelProperties, &EmbelProperties::centralMsg, this, &MW::setCentralMessage);
    connect (embelProperties, &EmbelProperties::syncEmbellishMenu, this, &MW::syncEmbellishMenu);

    embelDockTabText = "Embellish";
    // embelDockTabText = "  🎨  ";
    dockTextNames << embelDockTabText;
    embelDock = new DockWidget(embelDockTabText, "EmbelDock", this);  // Embellish
    embelDock->setObjectName("EmbelDock");
    embelDock->setWidget(embelProperties);
    embelDock->setFloating(false);
    embelDock->setVisible(true);
    // prevent MW splitter resizing embelDock so cannot see header - and + buttons in embellish
    embelDock->setMinimumWidth(275);
    connect(embelDock, &DockWidget::focus, this, &MW::focusOnDock);

    connect(embelDock, &QDockWidget::visibilityChanged, this, &MW::embelDockVisibilityChange);

    // customize the embelDock titlebar
    QHBoxLayout *embelTitleLayout = new QHBoxLayout();
    embelTitleLayout->setContentsMargins(0, 0, 0, 0);
    embelTitleLayout->setSpacing(0);

    // add spaces to create a minimum width for the embel dock so control buttons in
    // embellish tree are always visible
    embelTitleBar = new DockTitleBar("Embellish Editor", embelTitleLayout);
//    embelTitleBar = new DockTitleBar("Embellish                             ", embelTitleLayout);
    embelDock->setTitleBarWidget(embelTitleBar);
    embelTitleBar->setToolTip(dockTabToolTip(embelDockTabText));

    // add widgets to the right side of the title bar layout

    // run template button
    embelRunBtn = new BarBtn();
    embelRunBtn->setIcon(QIcon(":/images/icon16/lightning1.png"));
    embelRunBtn->setToolTip("Export the selected images.");
    connect(embelRunBtn, &BarBtn::clicked, this, &MW::exportEmbel);
    embelTitleLayout->addWidget(embelRunBtn);

    // Spacer
    embelTitleLayout->addSpacing(10);

    // tile button
    BarBtn *embelTileBtn = new BarBtn();
    embelTileBtn->setIcon(QIcon(":/images/icon16/tile.png"));
    embelTileBtn->setToolTip("Manage tile extraction, deletion and renaming");
    connect(embelTileBtn, &BarBtn::clicked, embelProperties, &EmbelProperties::manageTiles);
    embelTitleLayout->addWidget(embelTileBtn);

    // Spacer
    embelTitleLayout->addSpacing(10);

    /*
    // anchor button
    BarBtn *embelAnchorBtn = new BarBtn();
    embelAnchorBtn->setIcon(QIcon(":/images/icon16/anchor.png"));
    embelAnchorBtn->setToolTip("Add anchors to pin text, rectangles and graphics");
    //    connect(embelAnchorBtn, &DockTitleBtn::clicked, imageView, &ImageView::activateRubberBand);
    embelTitleLayout->addWidget(embelAnchorBtn);

    // text button
    BarBtn *embelTextBtn = new BarBtn();
    embelTextBtn->setIcon(QIcon(":/images/icon16/text.png"));
    embelTextBtn->setToolTip("Add a Text Item");
    //    connect(embelTextBtn, &DockTitleBtn::clicked, this, &MW::infoViewPreferences);
    embelTitleLayout->addWidget(embelTextBtn);

    // rectangle button
    BarBtn *embelRectangleBtn = new BarBtn();
    embelRectangleBtn->setIcon(QIcon(":/images/icon16/rectangle.png"));
    embelRectangleBtn->setToolTip("Add a rectangle");
//    connect(embelRectangleBtn, &DockTitleBtn::clicked, imageView, &ImageView::activateRubberBand);
    embelTitleLayout->addWidget(embelRectangleBtn);

    // graphic button
    BarBtn *embelGraphicBtn = new BarBtn();
    embelGraphicBtn->setIcon(QIcon(":/images/icon16/graphic.png"));
    embelGraphicBtn->setToolTip("Add a graphic like a logo or signature PNG");
    //    connect(embelGraphicBtn, &DockTitleBtn::clicked, imageView, &ImageView::activateRubberBand);
    embelTitleLayout->addWidget(embelGraphicBtn);

    // Spacer
    embelTitleLayout->addSpacing(10);

    */

    // preferences button
    BarBtn *embelGearBtn = new BarBtn();
    embelGearBtn->setIcon(":/images/icon16/gear.png", G::iconOpacity);
    embelGearBtn->setToolTip("Preferences");
    connect(embelGearBtn, &BarBtn::clicked, this, &MW::allPreferences);
    embelTitleLayout->addWidget(embelGearBtn);

    // Spacer
    embelTitleLayout->addSpacing(10);

    // question mark button
    BarBtn *embelQuestionBtn = new BarBtn();
    embelQuestionBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    embelQuestionBtn->setToolTip("Embellish help.");
    connect(embelQuestionBtn, &BarBtn::clicked, embelProperties, &EmbelProperties::howThisWorks);
    embelTitleLayout->addWidget(embelQuestionBtn);

    // Spacer
    embelTitleLayout->addSpacing(5);

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *embelCollapseBtn = new BarBtn();
        embelCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        embelCollapseBtn->setToolTip("Collapse panel.");
        connect(embelCollapseBtn, &BarBtn::clicked, embelDock, &DockWidget::toggleCollapsed);
        connect(embelDock, &DockWidget::collapsedChanged, embelCollapseBtn, [embelCollapseBtn](bool c){
            embelCollapseBtn->setIcon(c ? ":/images/icon16/expand.png" : ":/images/icon16/collapse.png", G::iconOpacity);
            embelCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        embelTitleLayout->addWidget(embelCollapseBtn);

        // Spacer
        embelTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *embelCloseBtn = new BarBtn();
    embelCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    embelCloseBtn->setToolTip("Hide the Embellish Panel");
    connect(embelCloseBtn, &BarBtn::clicked, this, &MW::closeEmbelDock);
    embelTitleLayout->addWidget(embelCloseBtn);

    // Spacer
    embelTitleLayout->addSpacing(5);
}

void MW::createDevelopDock()
{
    if (G::isLogger) G::log("MW::createDevelopDock");
    developProperties = new DevelopProperties(this, settings);
    /* A camera body Adobe's baseline table does not list gets its brightness learned
       from its own JPEGs in the background (Develop/bodybaseline.h).
       Started here because the panel is what re-renders when a body is learned. */
    {
        BodyBaselineLearner *learner = BodyBaselineLearner::instance();
        connect(learner, &BodyBaselineLearner::learned, developProperties,
                &DevelopProperties::onBodyBaselineLearned);
        connect(learner, &BodyBaselineLearner::learned, this,
                [](const QString &model, float ev, int frames) {
            if (G::popup)
                G::popup->showPopup(QString("Winnow learned the brightness of the %1 from "
                                            "%2 of its own JPEGs (baseline %3%4 EV).")
                                        .arg(model).arg(frames)
                                        .arg(ev >= 0.0f ? "+" : "")
                                        .arg(double(ev), 0, 'f', 2), 4000);
        });
        learner->startLearning();
    }
    /* Edit > Undo in Develop follows the current image's History (Main/mwundo.cpp). */
    if (DevelopHistory *h = developProperties->historyModel())
        connect(h, &DevelopHistory::changed, this, &MW::refreshUndoActions);

    /* Every file operation flushes debounced Develop edits through this hook before it
       touches a file, so a pending sidecar write cannot land at the old path after a
       rename or resurrect a sidecar that was just deleted. Registered here because this
       is where developProperties comes into existence. See Utilities/fileops.h. */
    FileOps::setFlushHook([this]{
        if (!developProperties) return;
        developProperties->flushAll();
        /* The loupe tier is written off-thread; it must land before the file moves. */
        developProperties->waitForDevPreviewWrites();
    });

    /* devPreviews are a byproduct of a render that already happened, never a reason to
       decode a raw. Two frames can supply them:

         developFullFrame  the full-resolution settle render (onDevelopFullResReady). This
                           is the one that matters -- a devPreview encoded from it is the
                           real picture at sensor resolution, so the loupe can browse and
                           zoom it without decoding the raw at all.
         developFrame      the screen-resolution proxy, the fallback while the settle
                           render has not landed yet (or was superseded). Still correct,
                           just soft at 100%.

       Either way the tiers are a scale plus a JPEG encode -- a few ms. Declining when the
       requested image is not the one on screen is what makes multi-image propagation
       targets clear their stale preview instead of keeping one.
       See DevelopProperties::flushImage. */
    developProperties->setDevPreviewProvider(
        [this](const QString &fPath, QByteArray &thumbJpg, QImage &loupe) -> bool {
            if (fPath.isEmpty()) return false;

            /* The frame on screen is not always what the recipe says. With the Transform
               preview eye off it is UNCROPPED and unstraightened; with the Replace eye
               off the heals are missing; on a History hover it is a different stack
               altogether. Caching any of those against the stored recipe's hash would
               key a preview to a picture it does not depict. Decline instead, which
               clears the stale preview -- the next faithful render writes a real one. */
            /* ... and a frame only depicts the recipe it was RENDERED from. Nothing
               replaces a retained frame when an edit is made -- only a render that
               completes and is still current does -- so after an edit inside the settle
               window (leave Develop, switch image, quit) the frame on hand is the
               PREVIOUS recipe's, with the same path and the same faithful flag. Caching
               it would stamp old pixels with the new recipe's hash, and since every
               staleness check downstream is that hash, the wrong picture would then look
               correct forever. Compare the recipes and decline on a mismatch. */
            const QByteArray recipe = developRecipeKey(fPath);
            const bool haveFull = fPath == developFullFramePath
                                  && !developFullFrame.isNull() && developFullFrameFaithful
                                  && !recipe.isEmpty() && developFullFrameRecipe == recipe;
            const bool haveProxy = fPath == developFramePath
                                   && !developFrame.isNull() && developFrameFaithful
                                   && !recipe.isEmpty() && developFrameRecipe == recipe;
            /* Render one properly, off the GUI thread, through the same builder the menu
               and the folder-load sweep use (developPixelSource decodes and composites at
               full resolution). Queued, not called: this runs inside a flush, which
               happens on folder change and on quit. The builder yields while Develop is
               open, so an edit session is never interleaved. */
            auto queueBuild = [this, fPath] {
                QMetaObject::invokeMethod(this, [this, fPath]{
                    buildDevPreviews(QStringList(fPath), "flush");
                }, Qt::QueuedConnection);
            };
            /* No faithful frame of THIS recipe: flushImage drops the old preview, so one
               must be built or the image shows undeveloped outside Develop for good.
               The common case is leaving Develop with the crop tool open -- its commit
               re-renders asynchronously, and every frame on hand was rendered with the
               crop suppressed, so a version looked uncropped back in Browse. */
            if (!haveFull && !haveProxy) {
                // TEMP: which test refused the frame (thumbnail fell back to camera)
                qDebug() << "[DevPreview] declined" << fPath
                         << "full" << (fPath == developFullFramePath)
                         << !developFullFrame.isNull() << developFullFrameFaithful
                         << (developFullFrameRecipe == recipe)
                         << "proxy" << (fPath == developFramePath)
                         << !developFrame.isNull() << developFrameFaithful
                         << (developFrameRecipe == recipe);
                queueBuild();
                return false;
            }
            const QImage &src = haveFull ? developFullFrame : developFrame;

            auto encode = [](const QImage &im, int quality, QByteArray &out) {
                QBuffer buf(&out);
                if (!buf.open(QIODevice::WriteOnly)) return false;
                return im.save(&buf, "JPG", quality);
            };

            /* Thumbnail tier: G::maxIconSize is what Thumb scales embedded thumbs to, so
               matching it means the grid never up-scales a devPreview. */
            const QImage thumb = src.scaled(G::maxIconSize, G::maxIconSize,
                                            Qt::KeepAspectRatio,
                                            Qt::SmoothTransformation);
            if (!encode(thumb, 85, thumbJpg)) thumbJpg.clear();

            /* devPreview tier: the frame as rendered, capped only if the user asked for a
               cap. At the default (Full) this is a full sensor-resolution JPEG -- several
               MB rather than a few hundred KB, which is why the cache cap is measured in
               tens of GB. Quality is the "Developed preview quality" preference and
               defaults HIGH (90, not the 85 of the thumbnail tier) because these pixels
               are displayed at 100%, not just used as a placeholder during a decode.

               THE PROXY IS NOT GOOD ENOUGH FOR THIS TIER. The thumbnail above is 256 px,
               so the interactive proxy (sized to the VIEW, typically ~1600 px) serves it
               perfectly -- but this preview is what the loupe shows INSTEAD of decoding
               the raw, at 100%, and a proxy-sized one is visibly softer than the camera
               preview it replaces. It looked current forever, too: staleness is keyed on
               the recipe hash, which says nothing about resolution. And it was the common
               case rather than a corner: the retained full frame carries the recipe it
               was rendered from, so ANY edit inside the settle window (leave Develop,
               switch image, quit) failed the haveFull test and fell through to the proxy.

               So: full frame, or a proxy that already meets a finite cap. Otherwise
               decline the tier -- flushImage then drops any older entry, the loupe
               decodes the raw and shows the right pixels, and the build queued below
               writes a proper one.

               Handed back UNENCODED: the cap scale and the JPEG encode run on
               DevelopProperties' writer thread (putDevPreviewAsync). */
            const int cap = G::devPreviewMaxEdge;
            if (haveFull) loupe = developFullFrame;
            else if (cap > 0 && qMax(developFrame.width(), developFrame.height()) >= cap)
                loupe = developFrame;
            else
                queueBuild();       // the proxy is too small for the loupe tier

            return !thumbJpg.isEmpty() || !loupe.isNull();
        });

    /* A devPreview the cache just dropped because its source file changed (see
       "devPreview Invalidation" in notes/Documentation.md). For an EDITED image that is
       the developed picture gone: Browse would show the file undeveloped until something
       else asked for a build, and nothing does. So rebuild it. Edited only, and only
       when it is in the loaded folder -- an unedited raw's default render, or an image
       elsewhere in the library, is the background build's to decide, and rendering one
       unasked is what the byproduct rule forbids. Arrives on a decoder or pool thread. */
    DevPreviewCache::instance().setDroppedHook([this](const QString &path) {
        QMetaObject::invokeMethod(this, [this, path]{
            if (!dm) return;
            const int row = dm->rowFromKey(path);
            if (row < 0 || !dm->index(row, G::DevelopColumn).data().toBool()) return;
            buildDevPreviews(QStringList(path), "dropped");
        }, Qt::QueuedConnection);
    });

    /* A preview was stored or removed: repaint that thumbnail, so its cache badge
       re-probes (DevPreviewReady only asks again when the cell paints). The Develop
       flush queues its put on a writer thread and the grid repaints BEFORE it lands --
       the probe then answered "no preview" and the badge of the image being edited
       stayed red. A path not in the loaded model is a no-op. */
    DevPreviewCache::instance().setChangedHook([this](const QString &path) {
        QMetaObject::invokeMethod(this, [this, path]{
            if (!dm) return;
            const int row = dm->rowFromKey(path);
            if (row >= 0) dm->scheduleVisibleEmit(row);
        }, Qt::QueuedConnection);
    });

    /* autoDevPreviews: timers, the harvest pool and ImageDecoder's harvest hook, which
       must be in place before the first decoder runs. */
    initAutoDevPreviews();

    /* A Develop preset's Auto settings, for images whose base is not in memory: decode
       and solve off the GUI thread, one image at a time (DevelopProperties queues). */
    developProperties->setAutoSolver(
        [this](const QString &fPath, const EditParams &base, bool wb, bool tone,
               DevelopProperties::AutoSolveDone done) {
            developPresetAutoSolve(fPath, base, wb, tone, std::move(done));
        });
    connect(developProperties, &DevelopProperties::presetAutoProgress,
            this, [this](int done, int total, const QString &now) {
                if (!progress) return;
                /* While the batch runs, the devPreview builder is fed ONE thumbnail per
                   solved image, so its row counts a string of one- and two-image runs
                   (0 of 1 = full, 1 of 2 = half, cleared, again) and jumps about. This
                   row already covers that work ("each thumbnail updates as its image is
                   done"), so the builder's row is gated off until the batch ends. */
                progress->setRowEnabled(progressDevPreviewRow, total <= 0);
                /* Batch over: rebuild the previews it wrote reduced at full size. */
                presetAutoBatchActive = total > 0;
                if (total <= 0) requestReducedDevPreviewRebuild();
                if (total <= 0) { progress->clearProgress(progressPresetAutoRow); return; }
                progress->showRow(progressPresetAutoRow, true);
                progress->updateProgress(progressPresetAutoRow, done, total);
                /* The count lives in the tooltip, not the label (setRowText rebuilds every
                   row's bar -- see Progress::setRowToolTip). */
                QString tip = QString("Auto settings: %1 of %2 images solved").arg(done)
                                  .arg(total);
                if (!now.isEmpty()) tip += "\nNow solving " + now;
                progress->setRowToolTip(progressPresetAutoRow, tip);
            });

    connect(developProperties, &DevelopProperties::devPreviewUpdated,
            this, &MW::devPreviewUpdated);

    /* Camera Match: "Fit camera look..." in the Profile row. The sheet surveys the
       raws in view (the filtered thumbnails), each file once. */
    connect(developProperties, &DevelopProperties::fitCameraLookRequested, this, [this] {
        QStringList paths;
        for (int r = 0; r < dm->sf->rowCount(); ++r) {
            const QString p = VersionKey::sourceOf(
                dm->sf->index(r, G::PathColumn).data().toString());
            if (!p.isEmpty()) paths << p;
        }
        paths.removeDuplicates();
        CameraMatchSheet::Open(this, paths);
    });

    connect(developProperties, &DevelopProperties::paramsChanged, this, &MW::developParamsChange);
    /* History hover preview: PROXY render only. developParamsChange would also arm the
       full-res settle render, and a cursor passing down the History list must not queue
       one heavy render per row -- the click (applyHistoryEntry) does the full path. */
    connect(developProperties, &DevelopProperties::historyPreviewChanged, this,
            [this]{ renderDevelopPreview(false); });
    /* History revert while the crop tool is open. The overlay owns its own rectangle
       (ImageView::cropN), so without this it kept showing the reverted crop and closing
       the panel committed it straight back -- choosing Original did nothing. Restart it
       from the restored geometry, as Transform Reset does. A restored state with no crop
       also clears the aspect lock/flip, else beginCropEdit re-inscribes the full frame to
       the old ratio. In result-preview there is no overlay; the render shows the
       revert. */
    connect(developProperties, &DevelopProperties::historyApplied, this, [this]{
        syncDevelopKaleidoOverlay();         // the restored kaleidoscope's handles
        if (!developCropEditing || !imageView || !transformPanel) return;
        const Geometry g = developProperties->currentGeometry();
        transformPanel->setLevelAngle(g.straighten);
        if (developCropShowResult) return;
        if (g.cropIsIdentity()) transformPanel->resetCropState();
        beginDevelopCropOverlay(QRectF(g.cropX, g.cropY, g.cropW, g.cropH));
    });
    /* Before / After ("\"): the latch can come down without the user pressing the key
       (an edit, a navigation, a mask or spot tool taking the canvas), so the menu item
       follows the signal rather than only being synced as the menu opens. */
    connect(developProperties, &DevelopProperties::beforeAfterChanged, this,
            [this](bool showingBefore){
                if (developBeforeAfterAction)
                    developBeforeAfterAction->setChecked(showingBefore);
                updateStatus(true, "", "DevelopProperties::beforeAfterChanged");
            });
    /* The dock's "Edit: Raw / Embedded Preview" selector drives G::useRaw through the same path as
       the status-bar button (toggleUseRaw is a private slot, hence the signal hop). */
    connect(developProperties, &DevelopProperties::useRawRequested, this,
            [this](bool useRaw){ toggleUseRaw(useRaw ? Tog::on : Tog::off); });

    /* "Render using" changed on an image (the Raw panel, a preset, Paste Settings). The
       choice is in that image's recipe and the render paramsChanged starts decodes with
       it -- WorkingImageCache files each base under its renderer, so nothing is cleared
       here (Develop/rawrender.h). What is left is the engine's own housekeeping: PMRID
       runs on Winnow only, so warm it (see setOperationMode). G::decodeRawEngine and the
       Apple pin are now only the DEFAULT, set in Preferences. */
    connect(developProperties, &DevelopProperties::rawRendererChanged, this, [this]{
        if (G::operationMode == G::OperationMode::Develop && dm
            && !rawRenderFor(dm->currentKey).apple)
            PMRID::WarmUpAsync();
    });

#ifdef Q_OS_MAC
    /* A decode recorded which Apple version it used: refresh the "Render using" list if
       it was the image the dock is showing. Queued to the GUI thread by AppleRawDecode. */
    AppleRawDecode::SetDecodedCallback([this](const QString &) {
        if (developProperties) developProperties->syncAppleDecoderVersions();
    });
#endif

    /* The dock's "auto run denoise" checkbox + "Run Denoise" button. When auto is off the
       heavy PMRID denoise runs only on the button (see the gated ensureRawDenoise call
       sites); the button forces a run regardless. */
    connect(developProperties, &DevelopProperties::autoRunDenoiseToggled,
            this, &MW::onAutoRunDenoiseToggled);
    connect(developProperties, &DevelopProperties::runRawDenoiseRequested,
            this, &MW::runRawDenoiseNow);
    connect(developProperties, &DevelopProperties::clearRawDenoiseRequested,
            this, &MW::clearRawDenoiseNow);

    /* Mask editing handshake: the dock activates a spatial mask tool and ImageView draws/edits its
       overlay, sending dragged geometry back to be persisted into the MaskComponent. */
    connect(developProperties, &DevelopProperties::maskEditBegin, imageView, &ImageView::beginMaskEdit);
    connect(developProperties, &DevelopProperties::refineBrushModeChanged,
            imageView, &ImageView::setRefineBrushMode);
    connect(imageView, &ImageView::maskLegendActionClicked, developProperties,
            [this] { developProperties->setSkyPainting(true); });
    connect(developProperties, &DevelopProperties::maskEditBegin, this, &MW::onAiMaskEditBegin);
    connect(developProperties, &DevelopProperties::maskEditEnd,   imageView, &ImageView::endMaskEdit);
    /* Segmenter: the Detail level both ways -- the panel row and [ ] on the canvas -- and
       the tool closing. A search still running carries on (its result is cached for when
       the submask is opened again), but nothing is waiting for it, and the next opening
       may offer the model download again. */
    connect(developProperties, &DevelopProperties::segmenterDetailChanged,
            imageView, &ImageView::setSegmenterDetail);
    connect(imageView, &ImageView::segmenterDetailRequested,
            developProperties, &DevelopProperties::setSegmenterDetail);
    connect(developProperties, &DevelopProperties::maskEditEnd, this, [this] {
        segmenterWanted = false;
        segmenterModelDeclined = false;
    });
    /* Regenerative spot fill: arm/disarm the ImageView brush; stroke -> FillSpot. */
    /* Routed through MW so the heal model can be offered before the tool is armed
       (MW::onSpotEditBegin), then forwarded to ImageView::beginSpotEdit as before. */
    connect(developProperties, &DevelopProperties::spotEditBegin, this, &MW::onSpotEditBegin);
    connect(developProperties, &DevelopProperties::spotEditEnd,   imageView, &ImageView::endSpotEdit);
    connect(imageView, &ImageView::spotStrokeCommitted,
            developProperties, &DevelopProperties::onSpotStrokeCommitted);
    connect(developProperties, &DevelopProperties::spotPinsChanged,
            imageView, &ImageView::setSpotPins);
    connect(imageView, &ImageView::spotRemoveRequested,
            developProperties, &DevelopProperties::onSpotRemoveRequested);
    connect(imageView, &ImageView::spotSourceMoved,
            developProperties, &DevelopProperties::onSpotSourceMoved);
    /* White-balance dropper: arm/disarm the ImageView pick mode; a click comes back as a
       normalized point for the dock to solve into a Kelvin/tint. */
    connect(developProperties, &DevelopProperties::wbDropperBegin,
            imageView, &ImageView::beginWbPick);
    connect(developProperties, &DevelopProperties::wbDropperEnd,
            imageView, &ImageView::endWbPick);
    connect(imageView, &ImageView::wbSampled,
            developProperties, &DevelopProperties::onWbSampled);
    connect(imageView, &ImageView::wbPickExited,
            developProperties, &DevelopProperties::cancelWbDropper);
    /* Detail 1:1 preview: the same arrangement as the dropper above -- the dock arms the
       loupe's pick mode, and a click comes back as a normalized point.
       onDetailPointPicked disarms and re-renders; the nudge is the drag INSIDE the
       preview, which MW resolves because it owns the image's orientation. */
    connect(developProperties, &DevelopProperties::detailPickBegin,
            imageView, &ImageView::beginDetailPick);
    connect(developProperties, &DevelopProperties::detailPickEnd,
            imageView, &ImageView::endDetailPick);
    connect(imageView, &ImageView::detailPointPicked,
            this, &MW::onDetailPointPicked);
    connect(imageView, &ImageView::detailPickExited,
            developProperties, &DevelopProperties::cancelDetailPick);
    /* Lens Blur's focus picker: the same arrangement; MW turns the point into a depth.
       depthWanted is the dock's gesture that may offer the depth model's download. */
    connect(developProperties, &DevelopProperties::lensFocusPickBegin,
            imageView, &ImageView::beginLensFocusPick);
    connect(developProperties, &DevelopProperties::lensFocusPickEnd,
            imageView, &ImageView::endLensFocusPick);
    connect(imageView, &ImageView::lensFocusPicked, this, &MW::onLensFocusPicked);
    connect(imageView, &ImageView::lensFocusPickExited,
            developProperties, &DevelopProperties::cancelLensFocusPick);
    connect(developProperties, &DevelopProperties::depthWanted, this, &MW::onDepthWanted);
    connect(developProperties, &DevelopProperties::refineEdgeWanted,
            this, &MW::onRefineEdgeWanted);
    connect(developProperties, &DevelopProperties::refineBandShown,
            this, &MW::updateRefineAnts);
    /* Curves point picker: the dock arms ImageView while its sampler toggle is on, the
       Curves panel is expanded and the mode is Point; a click comes back as a normalized
       point that MW turns into a pixel and the dock adds to the curve. Unlike the two
       pickers above it does not auto-dismiss -- it stays armed for the next click. */
    connect(developProperties, &DevelopProperties::curvePickBegin,
            imageView, &ImageView::beginCurvePick);
    connect(developProperties, &DevelopProperties::curvePickEnd,
            imageView, &ImageView::endCurvePick);
    connect(imageView, &ImageView::curvePointPicked,
            this, &MW::onCurvePointPicked);
    /* Point Color eyedropper: one-shot like the WB dropper, but the click is read off
       the DISPLAYED image like the Curves picker (MW::onPointColorPicked). */
    connect(developProperties, &DevelopProperties::pointColorPickBegin,
            imageView, &ImageView::beginPointColorPick);
    connect(developProperties, &DevelopProperties::pointColorPickEnd,
            imageView, &ImageView::endPointColorPick);
    connect(imageView, &ImageView::pointColorPicked,
            this, &MW::onPointColorPicked);
    connect(imageView, &ImageView::pointColorPickExited,
            developProperties, &DevelopProperties::cancelPointColorPick);
    connect(developProperties, &DevelopProperties::detailRoiNeeded,
            this, &MW::onDetailRoiNeeded);
    /* Queued: it rebuilds the tree the button is in. */
    connect(developProperties, &DevelopProperties::blurBrushRequested,
            this, &MW::toggleBlur, Qt::QueuedConnection);
    connect(developProperties, &DevelopProperties::detailPointNudged,
            this, &MW::onDetailPointNudged);
    /* The dropper / Auto WB need the pre-develop WorkingImage before the image has been
       edited, which for a display-referred file nothing has built yet. DIRECT (same
       thread), so the dock can use the result the moment emit returns. */
    connect(developProperties, &DevelopProperties::workingImageNeeded,
            this, &MW::ensureWorkingImageNow, Qt::DirectConnection);
    connect(imageView, &ImageView::spotToolExited, developProperties,
            [this]{ developProperties->onSpotToolToggled(false); });
    /* Whole-mask coverage tint: rebuild/clear when the mask selection changes
       (begin/end). MW composites the active scope's tools. These two are one-shot,
       so they stay direct. paramsChanged does NOT connect here -- it fires on every
       drag tick and the rebuild is two full mask composites, so it rides the
       coalescing proxy render timer below instead. */
    connect(developProperties, &DevelopProperties::maskEditBegin, this, &MW::updateMaskOverlayTint);
    connect(developProperties, &DevelopProperties::maskEditEnd,   this, &MW::updateMaskOverlayTint);
    /* Veil-only rebuild: the previewed combine op or the overlay color changed, so the
       image itself is untouched (no re-render). */
    /* A submask row hover: the veil draws through a hidden toggle while it lasts.
       Emitted before maskOverlayRefreshRequested, so the rebuild below sees the peek. */
    connect(developProperties, &DevelopProperties::maskTintPeekRequested,
            imageView, &ImageView::setMaskTintPeek);
    connect(developProperties, &DevelopProperties::maskOverlayRefreshRequested,
            this, &MW::updateMaskOverlayTint);
    /* View-only change (overlay grayscale): no veil rebuild, just a repaint. */
    connect(developProperties, &DevelopProperties::maskOverlayRepaintRequested,
            this, [this]{ imageView->viewport()->update(); });
    connect(imageView, &ImageView::maskGeometryChanged, developProperties, &DevelopProperties::setActiveMaskParams);
    connect(developProperties, &DevelopProperties::maskFeatherChanged, imageView, &ImageView::setMaskFeather);
    connect(developProperties, &DevelopProperties::maskLinearAngleChanged, imageView, &ImageView::setMaskLinearAngle);
    connect(developProperties, &DevelopProperties::maskBeamShapeChanged, imageView, &ImageView::setMaskBeamShape);
    connect(imageView, &ImageView::maskAngleReported, developProperties, &DevelopProperties::syncActiveMaskAngle);
    connect(developProperties, &DevelopProperties::maskInvertChanged, imageView, &ImageView::setMaskInverted);
    connect(developProperties, &DevelopProperties::maskRangeChanged, imageView, &ImageView::setMaskRangeParams);
    connect(developProperties, &DevelopProperties::maskBrushSettingsChanged, imageView, &ImageView::setMaskBrushSettings);
    connect(imageView, &ImageView::maskBrushSizeRequested, developProperties, &DevelopProperties::setActiveBrushSize);
    connect(imageView, &ImageView::maskFeatherRequested, developProperties, &DevelopProperties::setActiveMaskFeather);
    connect(imageView, &ImageView::maskFeatherDragged, developProperties, &DevelopProperties::syncActiveMaskFeather);
    connect(imageView, &ImageView::maskBrushAutoMaskRequested, developProperties, &DevelopProperties::setActiveBrushAutoMask);
    /* Adjustment slider changed while a mask overlay is shown -> hide coverage tint. */
    connect(developProperties, &DevelopProperties::maskTintHideRequested,
            imageView, &ImageView::hideMaskTint);
    /* AUTO-SHOW DISABLED (2026-10-07, by request): selecting a scope used to un-hide the
       tint (maskTintShowRequested -> ImageView::showMaskTint) and it got in the way. The
       overlay is now shown only by an explicit toggle; the signal and showMaskTint are
       kept so the auto-show rules can be re-wired here once they are decided. */
    /* The one auto-show: a new submask chosen in the mask tools menu turns the overlay on. */
    connect(developProperties, &DevelopProperties::maskOverlayShowRequested,
            imageView, &ImageView::showMaskTint);
    /* Scope menu "Show mask overlay" <-> ImageView's tint state (also flipped by "O"). */
    connect(developProperties, &DevelopProperties::maskOverlayToggleRequested,
            this, &MW::toggleMaskOverlay);
    connect(imageView, &ImageView::maskTintVisibilityChanged,
            developProperties, &DevelopProperties::setMaskOverlayShown);
    /* Becoming visible must REBUILD. While the veil is hidden MW skips building it
       entirely, so whatever is stored is stale (or was never built for this mask) by the
       time "O" turns it back on. */
    connect(imageView, &ImageView::maskTintVisibilityChanged, this,
            [this](bool visible){ if (visible) updateMaskOverlayTint(); });
    /* A stroke starting/finishing flips what Opt means (erase vs subtract), so
       re-read the combine modifiers on each edge. The same edges gate the submask
       settle timer: it must not fire mid-stroke, however long the button is held. */
    connect(imageView, &ImageView::maskStrokeStateChanged, this,
            [this](bool painting){
                syncPendingMaskOp();
                developProperties->setMaskStrokeActive(painting);
            });
    /* Opt held during a Detail-panel Masking drag -> show the sharpening gate in grayscale
       over the photo (and drop it when the key or the handle is released). */
    connect(developProperties, &DevelopProperties::sharpenMaskPreviewChanged,
            this, [this](bool){ updateSharpenMaskPreview(); });
    /* A shaping action (stroke / handle drag) began: the modifier held at that instant
       becomes what the submask DOES, and stays put when the key is released. */
    connect(imageView, &ImageView::maskOpActionStarted,
            developProperties, &DevelopProperties::latchMaskOp);

    /* Develop preview render timers (see MW::developParamsChange). The proxy timer
       coalesces a burst of slider ticks into one screen-resolution render; the full-res
       timer fires once the drag settles for the crisp final image. */
    developProxyRenderTimer = new QTimer(this);
    developProxyRenderTimer->setSingleShot(true);
    /* One tick = one veil rebuild + one proxy render, in that order (the order the two
       direct connections used to run in), so a drag repaints the loupe ONCE per turn
       instead of twice and the veil composite is not re-run per mouse-move event. */
    connect(developProxyRenderTimer, &QTimer::timeout, this, [this]{
        updateMaskOverlayTint();
        renderDevelopPreview(false);
    });
    developFullResTimer = new QTimer(this);
    developFullResTimer->setSingleShot(true);
    connect(developFullResTimer, &QTimer::timeout, this, [this]{ renderDevelopFullResAsync(); });

    /* Dedicated single-thread pool that DRIVES the full-res settle render off the GUI thread (it
       blocks on the global pool's per-row parallelism internally, so it must not occupy a global-
       pool slot itself). One driver thread is enough: only one full-res render runs at a time. */
    developRenderPool = new QThreadPool(this);
    developRenderPool->setMaxThreadCount(1);

    /* The interactive proxy render gets its OWN single thread. Sharing developRenderPool
       would let a settled full-res render (~0.4-1.3 s) block every interactive tick
       behind it, which is the opposite of the point. Both only DRIVE the render -- the
       per-row parallelism inside runs on the global pool. */
    developProxyPool = new QThreadPool(this);
    developProxyPool->setMaxThreadCount(1);
    createLayerPool();                          // pixel layers: paste, read, bake, tidy

    developDockTabText = "Develop";
    dockTextNames << developDockTabText;
    developDock = new DockWidget(developDockTabText, "DevelopDock", this);  // Develop
    developDock->setObjectName("DevelopDock");
    developDockFeatures = developDock->features();   // remember for setDevelopPanelEnabled()

    /* Dock content = live scopes strip (histogram + vectorscope) above the property tree,
       both inside the dock's scroll area. The scopes keep a fixed height. The strip's "Scopes" header collapses / expands it; the state is persisted. */
    developScopesVisible = settings->value("Develop/scopesVisible", true).toBool();
    /* Which scopes the strip shows (picked from the strip's menus or the Develop menu's
       Scopes submenu): the layout (both / histogram / right-hand scope) and what the
       right-hand slot holds (vectorscope / waveform / RGB parade). */
    developScopesLayout = settings->value("Develop/scopesLayout", ScopesView::Both).toInt();
    if (developScopesLayout < ScopesView::Both ||
        developScopesLayout > ScopesView::RightOnly)
        developScopesLayout = ScopesView::Both;
    developScopesSlot = settings->value("Develop/scopesSlot", ScopesView::Vectorscope).toInt();
    if (developScopesSlot < ScopesView::Vectorscope || developScopesSlot > ScopesView::Parade)
        developScopesSlot = ScopesView::Vectorscope;
    G::autoRunDenoise = settings->value("Develop/autoRunDenoise", true).toBool();
    // factory settings (see MW::loadSettings); a missing key keeps the factory value
    factorySetting(G::autoRemoveCA, "Develop/autoRemoveCA", false, true);
    factorySetting(G::autoLensProfile, "Develop/autoLensProfile", false, true);
    G::autoRemoveCA = settings->value("Develop/autoRemoveCA", G::autoRemoveCA).toBool();
    G::autoLensProfile =
        settings->value("Develop/autoLensProfile", G::autoLensProfile).toBool();
    /* The Raw panel's decode row (Develop/rawrender.h RawRender::Quality; Assess). Until
       2026-11-30 these were greycard trial settings: a machine that had Better chosen
       (Greycard/demosaic 4 = Dual AMaZE with Greycard/denoiseTier 2 = balanced) or Assess
       on keeps it, once. The old keys go, with the ones C1-C6 retired the same day. */
    if (!settings->contains("Develop/rawDecodeQuality")
        && settings->contains("Greycard/demosaic")) {
        const bool better = settings->value("Greycard/demosaic").toInt() == 4
                            && settings->value("Greycard/denoiseTier").toInt() == 2;
        settings->setValue("Develop/rawDecodeQuality", better ? 1 : 0);
        settings->setValue("Develop/rawDecodeAssess",
                           settings->value("Greycard/decodeCompare", false).toBool());
    }
    /* The soft proof's remembered target, intent, warning and printer profile were
       greycard trial F1's until 2026-11-30: moved to Develop/, once. */
    static const char *const proofKeys[][2] = {
        {"Greycard/proofTarget", "Develop/softProofTarget"},
        {"Greycard/proofIntent", "Develop/softProofIntent"},
        {"Greycard/proofGamutWarning", "Develop/softProofGamutWarning"},
        {"Greycard/proofPrinterProfile", "Develop/softProofPrinterProfile"},
    };
    for (const auto &k : proofKeys) {
        if (settings->contains(k[0]) && !settings->contains(k[1]))
            settings->setValue(k[1], settings->value(k[0]));
        settings->remove(k[0]);
    }
    /* The greycard trial M5 Remove tool (Develop/Replace/mode 5) became Inpaint. */
    if (settings->value("Develop/Replace/mode").toInt() == 5)
        settings->setValue("Develop/Replace/mode", int(FillSpotGeom::Object));
    /* Inpaint's Fast and Best engines (RORem, 2026-11-30) were removed on 2026-12-01 as
       too large and slow for now: their setting goes, and so does their cache of kept
       fills (<cache>/Fills; nothing else writes there). Their downloaded models (about
       6 GB) are left for Manage AI Models to list as unused files. */
    settings->remove("Develop/Replace/inpaintEngine");
    {
        QDir fills(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                   + "/Fills");
        if (fills.exists()) fills.removeRecursively();
    }
    /* Every greycard trial is adopted or dropped (notes/GreycardPlan.md): the rest of
       its settings (Greycard/enabled, the retired trials' switches) go. */
    settings->remove("Greycard");
    RawRender::setQuality(settings->value("Develop/rawDecodeQuality", 0).toInt() == 1
                              ? RawRender::Quality::Better : RawRender::Quality::Faster);
    decodeAssess = settings->value("Develop/rawDecodeAssess", false).toBool();
    /* The soft proof: the target, intent and warning are remembered, the proof itself
       always starts off (Develop/softproof.h). */
    developProof.target = SoftProof::TargetFromInt(
        settings->value("Develop/softProofTarget", 0).toInt());
    developProof.intent = settings->value("Develop/softProofIntent", 0).toInt() == 1
                              ? SoftProof::Intent::Relative
                              : SoftProof::Intent::Perceptual;
    developProof.gamutWarning =
        settings->value("Develop/softProofGamutWarning", false).toBool();
    developProof.printerProfile =
        settings->value("Develop/softProofPrinterProfile", QString()).toString();
    if (!developProof.printerProfile.isEmpty()
        && !QFileInfo::exists(developProof.printerProfile))
        developProof.printerProfile.clear();      // moved or deleted since
    /* The remembered "Denoise raw" amounts.  Factory settings (see MW::loadSettings) for
       a NEW user, written at once: an existing user without the key keeps the legacy
       EditParams::kDefaultDenoise* amounts instead, because every image they never
       adjusted renders with them (EditParams::denoiseLuma), and those amounts are also
       the baseline the devPreview key omits (denoiseAmountsKeyPart). */
    const bool isNewDenoise = !isSettings || simulateJustInstalled;
    factorySetting(G::denoiseLumaDefault, "Develop/denoiseLumaDefault", 1.0f, isNewDenoise);
    factorySetting(G::denoiseChromaDefault, "Develop/denoiseChromaDefault", 1.0f,
                   isNewDenoise);
    if (isNewDenoise) {
        settings->setValue("Develop/denoiseLumaDefault", G::denoiseLumaDefault);
        settings->setValue("Develop/denoiseChromaDefault", G::denoiseChromaDefault);
    }
    G::denoiseLumaDefault = qBound(0.0f, settings->value("Develop/denoiseLumaDefault",
                                   EditParams::kDefaultDenoiseLuma).toFloat(), 1.0f);
    G::denoiseChromaDefault = qBound(0.0f, settings->value("Develop/denoiseChromaDefault",
                                     EditParams::kDefaultDenoiseChroma).toFloat(), 1.0f);
    LensDb::preload();       // parse the lens database off the GUI thread, ahead of need
    QWidget *developContainer = new QWidget(developDock);
    QVBoxLayout *developContainerLayout = new QVBoxLayout(developContainer);
    developContainerLayout->setContentsMargins(0, 0, 0, 0);
    developContainerLayout->setSpacing(0);
    /* Action row: the tool buttons (Crop, Spot, Preset, Export) live here, in
       their own centered row directly below the dock title bar, instead of competing
       with the title text for space in the title bar itself. Only the ? and X buttons
       remain in the title bar. The buttons are created further down (with the rest of
       the title bar) and added to developActionLayout, which is flanked by stretches so
       the group stays centered as the dock is resized. */
    developActionRow = new QWidget(developContainer);
    developActionRow->setObjectName("developActionRow");
    /* The same bottom separator every Develop panel carries (G::panelBorderHeight in
       G::panelSeparatorColor); the ID selector keeps it off the child buttons and the
       extra bottom margin reserves the rule's space. */
    developActionRow->setStyleSheet(
        QString("QWidget#developActionRow { border-bottom: %1px solid %2; }")
            .arg(G::panelBorderHeight).arg(G::panelSeparatorColor.name()));
    QHBoxLayout *developActionLayout = new QHBoxLayout(developActionRow);
    developActionLayout->setContentsMargins(0, 0, 0, 8 + G::panelBorderHeight);
    developActionLayout->setSpacing(0);
    developActionLayout->addStretch(1);
    developContainerLayout->addWidget(developActionRow);

    /* Every subpanel below the action row -- alerts, scopes strip, Transform, Raw and the
       scope block -- scrolls together in one QScrollArea, so a short dock never squeezes
       the editing controls out of reach behind fixed-height strips. Only the action row
       (and the Copy/Paste bar PanelButtonBar adds at the bottom) stays pinned. The
       panels are added to developScrollLayout as they are created, in top-to-bottom
       order. */
    developScroll = new QScrollArea(developContainer);
    developScroll->setObjectName("developScroll");
    developScroll->setFrameShape(QFrame::NoFrame);
    developScroll->setWidgetResizable(true);
    developScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    /* The app stylesheet fills a plain QWidget opaquely, which would paint over the
       dock background (the same trap ScopeHeader's rowsContainer hit). */
    developScroll->viewport()->setAutoFillBackground(false);
    QWidget *developScrollBody = new QWidget(developScroll);
    developScrollBody->setAttribute(Qt::WA_TranslucentBackground);
    QVBoxLayout *developScrollLayout = new QVBoxLayout(developScrollBody);
    developScrollLayout->setContentsMargins(0, 0, 0, 0);
    developScrollLayout->setSpacing(0);
    /*  THE HIERARCHY FIRST, THE PANELS INTO IT. Under a stylesheet every re-parent
        re-polishes the whole subtree that moves, and the Develop panels were built off
        to the side and then moved four times (into the scope header, the header into
        the scroll body, the body into the scroll area, the container into the dock):
        ~0.4 s each on Windows, 1.7 s of the launch (WINNOW_STARTUP_TRACE, 2026-12-18).
        With the frame in place, each panel is created where it will live. */
    developScroll->setWidget(developScrollBody);
    developContainerLayout->addWidget(developScroll, 1);
    developDock->setWidget(developContainer);

    /* Alert rows, directly BELOW the action row: one row per condition the user needs to
       know about before editing (multiple images selected, a video that Develop cannot
       touch, ...). Each is bright red text on the panel background rather than a filled
       banner -- the panel reads as one surface and the color alone carries the alarm.
       setDevelopAlerts fills the rows; the container hides itself when there is nothing
       to say. It is NOT greyed with the rest of the panel (setDevelopPanelEnabled greys
       the panel and the action row individually) -- an alert must stay readable
       precisely when the panel is disabled. */
    developAlertRows = new QWidget(developContainer);
    developAlertRows->setObjectName("developAlertRows");
    /* The app stylesheet fills a plain QWidget opaquely, which would paint a slab behind
       the alerts instead of letting the panel background show through (the same trap
       developScroll's viewport hits above). */
    developAlertRows->setStyleSheet("QWidget#developAlertRows { background: transparent; }");
    developAlertRowsLayout = new QVBoxLayout(developAlertRows);
    developAlertRowsLayout->setContentsMargins(6, 4, 6, 4);
    developAlertRowsLayout->setSpacing(2);
    developAlertRows->setVisible(false);
    developScrollLayout->addWidget(developAlertRows);

    scopesView = new ScopesView(developContainer);
    scopesView->setScopeSlot(static_cast<ScopesView::ScopeSlot>(developScopesSlot));
    scopesView->setScopeLayout(static_cast<ScopesView::ScopeLayout>(developScopesLayout));
    scopesView->setExpanded(developScopesVisible);
    developScrollLayout->addWidget(scopesView);
    /* Transform (crop + perspective) strip sits directly below the scopes and above the tree.
       ALWAYS starts hidden on launch (its visibility is not restored): a visible panel means the
       crop tool is active, which should never be the case before the user asks for it. */
    developTransformVisible = false;
    transformPanel = new TransformPanel(developContainer, settings);
    transformPanel->setVisible(developTransformVisible);
    developScrollLayout->addWidget(transformPanel);
    /* Drive the ImageView crop overlay from the Transform panel: aspect changes + the lock toggle
       re-fit the live crop frame. */
    connect(transformPanel, &TransformPanel::aspectChanged, this,
            [this](const QString &, double ratio, bool refit){
                if (imageView) imageView->setCropAspect(ratio, transformPanel->isAspectLocked(),
                                                        transformPanel->isAspectFlipped(), refit);
            });
    connect(transformPanel, &TransformPanel::aspectLockToggled, this,
            [this](bool locked){
                if (imageView) imageView->setCropAspect(transformPanel->aspectRatio(), locked,
                                                        transformPanel->isAspectFlipped());
            });
    connect(transformPanel, &TransformPanel::aspectFlipToggled, this,
            [this](bool flipped){
                if (imageView) imageView->setCropAspectFlip(flipped);
            });
    /* Rectify button: store the 4-point warp + suggested crop into the image geometry and show the
       corrected canvas (two-phase warp; non-destructive). */
    connect(transformPanel, &TransformPanel::rectifyRequested, this, &MW::rectifyDevelopCrop);
    /* Warp mode commit: Enter/Return or a double-click on the traced quad (ImageView overrides those
       keys/clicks while warping) rectifies it. */
    connect(imageView, &ImageView::warpCommitRequested, this, &MW::rectifyDevelopCrop);
    /* A level line drawn on the image adds to the straighten. */
    connect(imageView, &ImageView::levelAngleChanged, this, &MW::applyDevelopLevel);
    /* A free crop drag off the chosen ratio shows "Custom" in the aspect combo. */
    connect(imageView, &ImageView::cropAspectFreed, transformPanel, &TransformPanel::setCustomAspect);
    /* An angle typed into the Angle field sets the straighten directly (absolute). */
    connect(transformPanel, &TransformPanel::levelAngleEntered, this, &MW::setDevelopLevelAngle);
    /* Per-row reset: clear just the crop / straighten / warp contribution. */
    connect(transformPanel, &TransformPanel::resetPartRequested, this, &MW::resetDevelopTransformPart);
    /* Kaleidoscope (Effects, per scope): a canvas handle drag writes the ACTIVE scope's
       centre / angle (history merges the drag into one row); the sliders write theirs in
       DevelopProperties::itemChange. Both re-render through paramsChanged. */
    connect(imageView, &ImageView::kaleidoEdited, developProperties,
            [this](double x, double y, double angleDeg, bool){
        developProperties->setKaleidoHandles(x, y, angleDeg);
    });
    /* Effects > Blur's handles (centre / direction / tilt-shift band), the same way. */
    connect(imageView, &ImageView::blurHandlesEdited, developProperties,
            [this](double x, double y, double angleDeg, bool){
        developProperties->setBlurHandles(x, y, angleDeg);
    });
    /* Effects > Kaleidoscope came into or out of view (chosen in the dropdown, Effects
       expanded / collapsed, scope or image changed): the handles follow it. */
    connect(developProperties, &DevelopProperties::kaleidoToolChanged,
            this, &MW::syncDevelopKaleidoOverlay, Qt::QueuedConnection);
    /* A mask / tint / spot overlay came up or went away: the kaleidoscope comes off or
       goes back on (developKaleidoSuppressed). Queued -- it fires from inside ImageView
       state changes, which should finish before a render reads them. */
    connect(imageView, &ImageView::unfoldedFrameNeedChanged, this, [this]{
        if (!developProperties || G::operationMode != G::OperationMode::Develop) return;
        if (developProperties->stackHasKaleido()) renderDevelopPreview(false);
        syncDevelopKaleidoOverlay();     // the handles go with the fold
    }, Qt::QueuedConnection);
    /* Transform Preview eye: a LIVE result toggle while the crop tool is active. ON = commit the
       overlay's crop, drop the overlay and render the cropped/warped RESULT; OFF = back to full-frame
       editing with the overlay. (The panel is only visible while crop-editing, so that is the only
       case to handle.) */
    connect(transformPanel, &TransformPanel::previewToggled, this, [this](bool shown){
        if (!imageView || !developProperties || !developCropEditing) return;
        if (shown) {
            commitDevelopCrop();                    // before the flag: it commits only while editing
            developCropShowResult = true;
            /* Drop the overlay, restore the normal view, and crop the frame on screen to
               the result at once (no full frame until the cropped render lands). */
            const Geometry committed = developProperties->currentGeometry();
            imageView->endCropEdit(&committed);
            renderDevelopPreview(false);            // geometry applied -> cropped result
        }
        else {
            developCropShowResult = false;
            renderDevelopPreview(false);            // full frame (geometry suppressed) for the overlay
            const Geometry g = developProperties->currentGeometry();
            beginDevelopCropOverlay(QRectF(g.cropX, g.cropY, g.cropW, g.cropH));
        }
    });
    /* Transform [X]: close the panel exactly as the action-row button / "R" does --
       commit the crop session, hide the panel and update the action/button state. */
    connect(transformPanel, &TransformPanel::closeRequested, this, [this]{
        if (developTransformVisible) toggleDevelopTransform();
    });
    /* Transform Reset: clear crop/straighten/warp back to identity (destructive) and
       return to editing on the full frame. */
    connect(transformPanel, &TransformPanel::resetRequested, this, [this]{
        if (!developProperties) return;
        developProperties->setCurrentGeometry(Geometry());      // identity
        transformPanel->resetCropState();       // free aspect + no lock/flip, else the full frame re-fits to them
        transformPanel->setLevelAngle(0.0);     // clear the straighten field
        developCropShowResult = false;
        transformPanel->setPreviewShown(false);
        renderDevelopPreview(false);
        if (developCropEditing && imageView) {
            beginDevelopCropOverlay(QRectF(0, 0, 1, 1));
        }
    });
    /* Replace tools: the action-row Replace menu (MW::showDevelopReplaceMenu) chooses
       the tool; the replace panel below Transform (Replace / Fill / Inpaint) shows
       what that tool offers while it is armed. Arming pushes the current tool to the
       loupe capture. */
    developSpotMode = qBound(int(FillSpotGeom::Spot),
                             settings->value("Develop/Replace/mode",
                                             int(FillSpotGeom::Spot)).toInt(),
                             FillSpotGeom::kLastKind);
    replacePanel = new ReplacePanel(developContainer);
    replacePanel->setMode(developSpotMode);
    replacePanel->setPreviewShown(developProperties->isSpotsShown());
    replacePanel->setVisible(false);            // shown while the spot tool is armed
    developScrollLayout->addWidget(replacePanel);
    connect(replacePanel, &ReplacePanel::tipsRequested,
            developProperties, &DevelopProperties::spotHelp);
    connect(replacePanel, &ReplacePanel::previewToggled, this, [this](bool shown){
        developProperties->setSpotsShown(shown);
        developParamsChange();
    });
    connect(replacePanel, &ReplacePanel::closeRequested, this, [this]{
        if (developProperties->isSpotActive()) toggleDevelopReplace();
    });
    connect(replacePanel, &ReplacePanel::copySpotsRequested,
            developProperties, &DevelopProperties::copySpots);
    connect(replacePanel, &ReplacePanel::pasteSpotsRequested,
            developProperties, &DevelopProperties::pasteSpots);
    connect(developProperties, &DevelopProperties::spotCountsChanged,
            replacePanel, &ReplacePanel::setSpotCounts);
    /* Size: the slider drives the loupe brush, and the wheel / [ ] on the loupe move
       the slider. ImageView clamps, so the slider settles on the size actually used. */
    connect(replacePanel, &ReplacePanel::brushSizeChanged,
            imageView, &ImageView::previewSpotBrushSize);
    connect(imageView, &ImageView::spotBrushSizeChanged,
            replacePanel, &ReplacePanel::setBrushSize);
    replacePanel->setBrushSize(imageView->spotSize());
    /* Fill / Object: Replace and Cancel run what Return/Enter and Esc run. */
    connect(replacePanel, &ReplacePanel::replaceRequested,
            imageView, &ImageView::commitSpotPaint);
    connect(replacePanel, &ReplacePanel::cancelRequested,
            imageView, &ImageView::cancelSpotPaint);
    connect(imageView, &ImageView::spotPendingChanged,
            replacePanel, &ReplacePanel::setPendingPaint);
    connect(developProperties, &DevelopProperties::spotActiveChanged, this, [this](bool active){
        replacePanel->setVisible(active);
        syncDevelopPanelEnabled();      // grey (or restore) the rest of the dock
        if (!active) return;
        replacePanel->setMode(developSpotMode);
        replacePanel->setPreviewShown(developProperties->isSpotsShown());
        if (imageView) imageView->setSpotReplaceMode(developSpotMode);
        if (developDock) { developDock->setVisible(true); developDock->raise(); }
    });

    /* The scope combo + scope-action buttons live in a gradient header band ABOVE the
       property tree (replacing the old in-tree Scopes header). DevelopProperties drives
       it and handles its signals. */
    /* The raw-decode controls live in a RawPanel ABOVE the scope control (shown for raw
       files only; DevelopProperties drives its visibility + state). */
    RawPanel *rawPanel = new RawPanel(developContainer, settings);
    rawPanel->setVisible(false);                 // syncRawPanel reveals it for raw
    developScrollLayout->addWidget(rawPanel);
    developProperties->bindRawPanel(rawPanel);
    /* Faster / Better and Assess, and the decode compare behind them. */
    developRawPanel = rawPanel;
    connect(rawPanel, &RawPanel::decodeQualityChanged, this, &MW::setDecodeQuality);
    connect(rawPanel, &RawPanel::decodeAssessChanged, this, &MW::setDecodeAssess);
    decodeCompare = new DecodeCompare(this);
    connect(decodeCompare, &DecodeCompare::changed, this,
            [this]{ updateDecodeCompareTable(); }, Qt::QueuedConnection);
    syncDecodeUi();

    ScopeHeader *developScopeHeader = new ScopeHeader(developScrollBody);
    developProperties->bindScopeHeader(developScopeHeader);
    LayerNotice *layerNotice = new LayerNotice(developContainer);
    developScopeHeader->setRowDetail(layerNotice, ScopeHeader::NoticeDetail);
    developProperties->bindLayerNotice(layerNotice);
    /* The mask editor and the adjustment tree sit BELOW the scope bar as its details
       (setRowDetail): a mask's submasks and the Basic/Color/... sections belong to the
       scope the bar names. Both are created here and owned by the panel hierarchy;
       DevelopProperties shows the mask editor for mask scopes and hides it on Global
       (syncMaskPanel).

       Because the tree is a detail of the scope control it can no longer scroll itself:
       it fits its content height and scrolls with the panels above it in developScroll. */
    MaskPanel *maskPanel = new MaskPanel(developContainer, settings);
    maskPanel->setVisible(false);
    developScopeHeader->setRowDetail(maskPanel, ScopeHeader::MaskDetail);
    developProperties->bindMaskPanel(maskPanel);
    /* Object submask: the perimeter strokes wait in ImageView until Build Mask; Cancel
       drops the waiting strokes, or with none closes the submask as Esc does. */
    connect(imageView, &ImageView::objectPendingChanged,
            maskPanel, &MaskPanel::setObjectPending);
    connect(maskPanel, &MaskPanel::buildObjectRequested,
            imageView, &ImageView::buildObjectMask);
    connect(maskPanel, &MaskPanel::cancelObjectRequested, this, [this]() {
        if (imageView->objectBuildPending()) imageView->cancelObjectStrokes();
        else if (developProperties)          developProperties->escapeMaskTool();
    });

    /* Or the LayerPanel, for a pixel layer (syncLayerPanel). */
    LayerPanel *layerPanel = new LayerPanel(developContainer);
    layerPanel->setVisible(false);
    developScopeHeader->setRowDetail(layerPanel, ScopeHeader::LayerDetail);
    developProperties->layerFrame = [this] { return layerFrameSize(); };
    developProperties->bindLayerPanel(layerPanel);
    /* The panel and the recipe on one side, the tool on the photo on the other. */
    LayerTool *layerTool = imageView->layerTool();
    connect(developProperties, &DevelopProperties::layerToolChanged,
            this, &MW::onLayerToolChanged);
    connect(developProperties, &DevelopProperties::layerContentChanged,
            imageView, &ImageView::setLayerContent);
    /* With no tool: what is on the selected layer, to click, and what that selects. */
    connect(developProperties, &DevelopProperties::itemsOnPhoto, imageView,
            [this](const PixelContent &content, const QVector<int> &selected) {
        imageView->setLayerItems(content, selected, layerFrameSize());
    });
    connect(developProperties, &DevelopProperties::annotationReached,
            imageView, &ImageView::panToShow);
    connect(imageView->itemPicker(), &ItemPicker::clicked,
            developProperties, &DevelopProperties::onItemClicked);
    connect(imageView->itemPicker(), &ItemPicker::placed,
            developProperties, &DevelopProperties::onItemPlaced);
    connect(imageView->itemPicker(), &ItemPicker::moved,
            developProperties, &DevelopProperties::onItemsMoved);
    connect(imageView->itemPicker(), &ItemPicker::grabbed,
            developProperties, &DevelopProperties::onItemsGrabbed);
    connect(developProperties, &DevelopProperties::layerBrushChanged,
            layerTool, &LayerTool::setBrush);
    connect(developProperties, &DevelopProperties::layerPaintColorChanged,
            layerTool, &LayerTool::setColor);
    connect(developProperties, &DevelopProperties::layerBlurChanged,
            layerTool, &LayerTool::setBlur);
    connect(imageView, &ImageView::paintColorWanted, this, &MW::onPaintColorWanted);
    developProperties->sendLayerBrush();
    connect(layerTool, &LayerTool::brushChanged,
            developProperties, &DevelopProperties::setLayerBrush);
    /* Text: the photo says where, the panel's box has the words and the caret. */
    developProperties->photoFrame = [this](const QString &path) { return photoFrameOf(path); };
    TextTool *textTool = layerTool->textTool();
    connect(developProperties, &DevelopProperties::textCaretChanged,
            textTool, &TextTool::setCaret);
    connect(textTool, &TextTool::caretWanted, developProperties, &DevelopProperties::onTextCaret);
    connect(textTool, &TextTool::wordWanted, developProperties, &DevelopProperties::onTextWord);
    connect(textTool, &TextTool::pressedAway,
            developProperties, &DevelopProperties::onTextPressedAway);
    connect(textTool, &TextTool::placed, developProperties,
            [this](const PixelContent &content, bool done) {
        developProperties->onItemPlaced(-1, content, done);     // the one in hand
    });
    ShapeTool *shapeTool = layerTool->shapeTool();
    connect(shapeTool, &ShapeTool::shaped, developProperties, &DevelopProperties::onShaped);
    connect(shapeTool, &ShapeTool::clicked,
            developProperties, &DevelopProperties::onShapeClicked);
    connect(shapeTool, &ShapeTool::deleteWanted,
            developProperties, &DevelopProperties::onShapeDelete);
    connect(developProperties, &DevelopProperties::othersInHand,
            shapeTool, &ShapeTool::setOthers);
    connect(shapeTool, &ShapeTool::takeWanted,
            developProperties, &DevelopProperties::onShapeTaken);
    connect(shapeTool, &ShapeTool::nudged,
            developProperties, &DevelopProperties::onItemsNudged);
    connect(shapeTool, &ShapeTool::nextWanted,
            developProperties, &DevelopProperties::onNextItem);
    connect(layerTool, &LayerTool::placed,
            developProperties, &DevelopProperties::onLayerPlaced);
    connect(layerTool, &LayerTool::stroked,
            developProperties, &DevelopProperties::onLayerStroked);
    connect(layerTool, &LayerTool::finished,
            developProperties, &DevelopProperties::onLayerToolFinished);
    connect(developProperties, &DevelopProperties::layerStrokesLong,
            this, &MW::packStrokes);
    connect(developProperties, &DevelopProperties::layerPasteRequested,
            this, &MW::pasteLayer);
    connect(developProperties, &DevelopProperties::layerFromFileRequested,
            this, &MW::layerFromFile);
    connect(developProperties, &DevelopProperties::layerCopyRequested,
            this, &MW::copyToLayer);
    connect(developProperties, &DevelopProperties::pixelsCopyRequested,
            this, &MW::copyPixels);
    connect(developProperties, &DevelopProperties::layersUnwatched,
            this, &MW::tidyLayers);
    connect(developProperties, &DevelopProperties::bakeRequested, this, &MW::bakeLayers);
    connect(developProperties, &DevelopProperties::bakeHidesEdit,
            this, &MW::onBakeHidesEdit);

    developProperties->setFitToContentHeight(true);
    developScopeHeader->setRowDetail(developProperties, ScopeHeader::EditsDetail);

    developScrollLayout->addWidget(developScopeHeader);
    developScrollLayout->addStretch(1);
    /* Right-click menu for the WHOLE dock, not just the property tree: the container sees
       every context-menu click its children let through (only the tree and the scopes
       strip answer their own) and DevelopProperties builds the menu for the band the click
       landed in. Transform is passed so its reset can be offered from its own panel. */
    developProperties->bindPanelContextMenu(developContainer, transformPanel);
    /* The tone-region slider under the histogram drives the active scope's tone-split params. */
    developProperties->bindToneSlider(scopesView->toneRegionSlider());

    /* Loupe cursor readout: hovering the image marks the pixel's value on the scopes. */
    connect(imageView, &ImageView::cursorImagePos, this, &MW::onImageCursorPos);
    connect(imageView, &ImageView::cursorLeftImage, this, [this]{
        if (scopesView) scopesView->clearMarker();
        /* The Curves panel's pointer marker rides on the same hover sample. */
        if (developProperties) developProperties->clearCurveSample();
    });

    /* Vectorscope zoom + skin-tone line (right-click menu): restore saved choices and persist. */
    scopesView->setVectorscopeZoom(settings->value("Develop/vectorscopeZoom", 1.0).toDouble());
    connect(scopesView, &ScopesView::vectorscopeZoomChanged, this,
            [this](double z){ settings->setValue("Develop/vectorscopeZoom", z); });
    scopesView->setVectorscopeSkinLine(settings->value("Develop/vectorscopeSkinLine", false).toBool());
    connect(scopesView, &ScopesView::vectorscopeSkinLineChanged, this,
            [this](bool on){ settings->setValue("Develop/vectorscopeSkinLine", on); });
    /* The strip's "Scopes" header: collapse / expand the scopes (the layout is kept). */
    connect(scopesView, &ScopesView::expandToggled, this, &MW::setDevelopScopesVisible);
    /* Right-click any scope: the scope's own items (if any) plus the scopes-layout menu. */
    connect(scopesView, &ScopesView::menuRequested, this, &MW::showDevelopScopesMenu);
    connect(scopesView, &ScopesView::clipLampClicked, this, &MW::toggleClipOverlay);
    scopesView->setClipLamps(true, false);                           // clipping lamps
    developDock->setFloating(false);
    developDock->setVisible(true);
    /* Floor the dock so the MW splitter cannot squeeze the Edits bar's trailing buttons
       ([+] [-] [eye] [:]) out of sight. The panels live in a QScrollArea that scrolls
       VERTICALLY only, so a too-narrow dock CLIPS the bar rather than refusing to shrink
       -- the dock is the only place the limit can be enforced. barMinimumWidth is the
       bar's own layout minimum (arrow, "Masks", combo, gaps, three buttons), so
       it tracks the font and any control added to the bar instead of going stale like the
       hand-picked 275 it replaces; the scrollbar's width is reserved on top, because the
       bar loses that much whenever the block below it is tall enough to need one. */
    const int developDockMinW = qMax(developScopeHeader->barMinimumWidth(),
                                     layerPanel->minimumSizeHint().width())
                                + G::scrollBarThickness;
    developDock->setMinimumWidth(qMax(275, developDockMinW));
    connect(developDock, &DockWidget::focus, this, &MW::focusOnDock);
    connect(developDock, &QDockWidget::visibilityChanged, this, &MW::developDockVisibilityChange);

    // customize the developDock titlebar
    QHBoxLayout *developTitleLayout = new QHBoxLayout();
    developTitleLayout->setContentsMargins(0, 0, 0, 0);
    developTitleLayout->setSpacing(0);

    developTitleBar = new DockTitleBar("Develop Editor", developTitleLayout);
    /* No rule under the title: the action row just below it carries the panel separator,
       and two rules that close together read as a mistake. */
    developTitleBar->setBottomBorderVisible(false);
    developDock->setTitleBarWidget(developTitleBar);
    developTitleBar->setToolTip(dockTabToolTip(developDockTabText));

    /* Action-row button size: 24 (2026-10-31) uses images/icon24/ (48 px glyphs, drawn
       2x for retina). The original images/icon16/ set is kept: set 16 to revert. */
    const int devActSide = 24;
    const QString devActIcons = devActSide == 24 ? ":/images/icon24/" : ":/images/icon16/";

    // show/hide the Transform (crop + perspective) panel
    developTransformBtn = new BarBtn();
    developTransformBtn->setSide(devActSide);
    developTransformBtn->setIcon(devActIcons + "rectangle.png", G::iconOpacity);
    developTransformBtn->setToolTip("Show or hide the Transform (crop) panel  (R)");
    developTransformBtn->setActive(developTransformVisible);
    connect(developTransformBtn, &BarBtn::clicked, this, &MW::toggleDevelopTransform);
    developActionLayout->addWidget(developTransformBtn);
    developActionLayout->addSpacing(10);

    /* New mask: the Scope header's [+] (DevelopProperties::newScope: name dialog, then
       the mask-tool chooser), one click from the top of the panel. newmask_yellow.png is
       the colored alternative (Documentation.md 11.13.1). */
    BarBtn *developNewMaskBtn = new BarBtn();
    developNewMaskBtn->setSide(devActSide);
    developNewMaskBtn->setIcon(devActIcons + "newmask.png", G::iconOpacity);
    developNewMaskBtn->setToolTip(tr("New layer: a mask  (M), or pasted pixels"));
    connect(developNewMaskBtn, &BarBtn::clicked, developProperties,
            &DevelopProperties::newScope);
    developActionLayout->addWidget(developNewMaskBtn);
    developActionLayout->addSpacing(10);

    /* Replace: a click pops the replace-tool menu (Spot, Heal, Clone, Fill, Inpaint,
       Help -- MW::showDevelopReplaceMenu), as New mask pops the mask tools. Heals are
       recorded in EditStack::spots. DevelopProperties owns the armed state and drives
       the icon back via spotActiveChanged (full opacity armed, dimmed off). */
    developReplaceBtn = new BarBtn();
    developReplaceBtn->setSide(devActSide);
    developReplaceBtn->setIcon(devActIcons + "spot.png", G::iconOpacity);
    developReplaceBtn->setToolTip("Replace using Spot, Heal, Clone, Fill or Inpaint  (Q)");
    connect(developReplaceBtn, &BarBtn::clicked, this, &MW::showDevelopReplaceMenu);
    connect(developProperties, &DevelopProperties::spotActiveChanged, developReplaceBtn,
            [this, devActIcons](bool active){
        developReplaceBtn->setIcon(devActIcons + "spot.png", active ? 1.0 : G::iconOpacity);
        developReplaceBtn->setActive(active);
    });
    developActionLayout->addWidget(developReplaceBtn);
    developActionLayout->addSpacing(10);

    /* Paint, Text and Shapes, lit while in hand. Blur has no button here: it is in the
       layer's panel, the Develop menu and on Opt+B. */
    auto toolBtn = [&](BarBtn *&b, const QString &glyph, const QString &tip) {
        b = new BarBtn();
        b->setSide(devActSide);
        b->setIcon(devActIcons + glyph, G::iconOpacity);
        b->setToolTip(tip);
        developActionLayout->addWidget(b);
        developActionLayout->addSpacing(10);
    };
    auto lit = [devActIcons](BarBtn *b, const QString &glyph, bool on) {
        b->setIcon(devActIcons + glyph, on ? 1.0 : G::iconOpacity);
        b->setActive(on);
    };
    toolBtn(developPaintBtn, "brush.png",
            tr("Paint on the photo with a color. It goes on the selected pixel layer, or "
               "on a new one with Base or a mask selected. Hold Opt/Alt and click to take "
               "a color from the photo.  (%1)")
                .arg(QKeySequence("Shift+B").toString(QKeySequence::NativeText)));
    connect(developPaintBtn, &BarBtn::clicked, this,
            [this] { toggleLayerTool(LayerTool::Paint); });
    connect(developProperties, &DevelopProperties::layerToolChanged, developPaintBtn,
            [this, lit](int mode, const PixelContent &) {
        lit(developPaintBtn, "brush.png", mode == LayerTool::Paint);
    });

    /* Text takes the tool at a click, as Paint does. Shapes pops a menu of them, as
       Replace pops its tools. */
    toolBtn(developTextBtn, "layertext.png",
            tr("Text: click the photo and type, or click a text to change it. With a "
               "text layer selected, a new text goes on that layer. For a layer of its "
               "own, select Base first.  (%1)")
                .arg(QKeySequence("Shift+T").toString(QKeySequence::NativeText)));
    connect(developTextBtn, &BarBtn::clicked, this,
            [this] { toggleLayerTool(LayerTool::Text); });
    connect(developProperties, &DevelopProperties::layerToolChanged, developTextBtn,
            [this, lit](int mode, const PixelContent &) {
        lit(developTextBtn, "layertext.png", mode == LayerTool::Text);
    });
    toolBtn(developShapeBtn, "layershape.png",
            tr("Shapes: draw a rectangle, an ellipse, a line or an arrow on the photo. "
               "%1 takes the last one used.")
                .arg(QKeySequence("Shift+U").toString(QKeySequence::NativeText)));
    connect(developShapeBtn, &BarBtn::clicked, this, &MW::showDevelopShapeMenu);
    connect(developProperties, &DevelopProperties::layerToolChanged, developShapeBtn,
            [this, lit](int mode, const PixelContent &) {
        lit(developShapeBtn, "layershape.png", mode == LayerTool::Shape);
    });

    /* Screen Sampler: a 5x5 color average from ANYWHERE on screen -- another app's
       window included -- into a readout with a recent list, for comparing renders across
       apps. The WB dropper's pipette glyph, ghosted while armed like that dropper. */
    developSamplerBtn = new BarBtn();
    developSamplerBtn->setSide(devActSide);
    developSamplerBtn->setIcon(DevelopProperties::dropperIcon(false, devActSide));
    developSamplerBtn->setToolTip("Read the color of any point on screen, even in "
                                  "another app.  (C)");
    connect(developSamplerBtn, &BarBtn::clicked, this, &MW::toggleScreenSampler);
    developActionLayout->addWidget(developSamplerBtn);
    developActionLayout->addSpacing(10);

    /* Mask overlay tint on/off ("O"). The button has no glyph: it IS the swatch -- its
       icon is filled with the current overlay color (G::maskOverlayColor, picked in the
       Mask panel), so the row shows at a glance which color the veil speaks and whether
       it is on (blue active border, same as the other action buttons). Repainted by
       refreshDevelopMaskTintBtn on both the visibility and the color signals. */
    developMaskTintBtn = new BarBtn();
    developMaskTintBtn->setToolTip("Show or hide the mask overlay  (O)\n"
                                   "Right-click for color options.");
    connect(developMaskTintBtn, &BarBtn::clicked, this, &MW::toggleMaskOverlay);
    /* Right-click picks the color and flips the grayscale background -- the Mask panel's
       chips, reachable without opening (or even having) a mask. */
    developMaskTintBtn->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(developMaskTintBtn, &BarBtn::customContextMenuRequested,
            this, &MW::showDevelopMaskTintMenu);
    connect(imageView, &ImageView::maskTintVisibilityChanged, this,
            [this](bool){ refreshDevelopMaskTintBtn(); });
    /* A mask tool was expanded/collapsed or a committed-mask tint appeared/vanished: the
       swatch shows hollow + extra-dim while there is no mask to tint (Global scope). */
    connect(imageView, &ImageView::maskTintAvailabilityChanged, this,
            [this](bool){ refreshDevelopMaskTintBtn(); });
    /* A swatch in the Mask panel recolored the overlay. */
    connect(developProperties, &DevelopProperties::maskOverlayRefreshRequested, this,
            &MW::refreshDevelopMaskTintBtn);
    refreshDevelopMaskTintBtn();
    /* It does NOT go in this action row. The swatch acts on one thing -- the mask --
       and up here it sat among the Scope / Transform / Spot buttons with nothing around
       it to say so. The MaskPanel takes it onto the "Mask attributes" band instead; MW keeps the
       button and all its behaviour. */
    developProperties->placeMaskTintButton(developMaskTintBtn);

    /* Preset: show the Recipes panel's Presets section, where a click applies a saved
       preset.
       Saving one is Cmd+Shift+N, the dock context menu, or the [+] in that dock's title
       bar. The color-wheel glyph matches the Scope / Transform action-row button style,
       and like them it carries the blue active border while its panel is the front tab
       (driven from the History panel's presetsExpandedChanged). */
    developPresetBtn = new BarBtn();
    developPresetBtn->setSide(devActSide);
    developPresetBtn->setIcon(devActIcons + "colorwheel.png", G::iconOpacity);
    developPresetBtn->setToolTip("Develop presets: apply a saved preset");
    connect(developPresetBtn, &BarBtn::clicked, this, &MW::showPresetsDock);
    /* HIDDEN (2026-09-26): the Presets dock stays reachable via P and the View menu. The
       button is still built so its active-border refresh keeps working; to restore it,
       set showDevelopPresetBtn = true. */
    const bool showDevelopPresetBtn = false;
    if (showDevelopPresetBtn) {
        developActionLayout->addWidget(developPresetBtn);
        developActionLayout->addSpacing(10);
    }
    else {
        developPresetBtn->setParent(developActionRow);
        developPresetBtn->hide();
    }

    /* Export the developed image. STUB for now (MW::developExport is not built yet).
       lightning_white.png is the orange lightning.png recolored white for the row. */
    BarBtn *developExportBtn = new BarBtn();
    developExportBtn->setSide(devActSide);
    developExportBtn->setIcon(devActIcons + "lightning_white.png", G::iconOpacity);
    developExportBtn->setToolTip("Export the developed image(s)  (" +
        QKeySequence("Ctrl+Shift+E").toString(QKeySequence::NativeText) + ")");
    connect(developExportBtn, &BarBtn::clicked, this, &MW::developExport);
    developActionLayout->addWidget(developExportBtn);

    // close the centered group of action buttons
    developActionLayout->addStretch(1);

    /* Reset all edits: the red reset glyph the Transform panel's header uses, at the
       right edge directly under the title bar's X (16 px, the title-bar size, and the
       same 5 px right gap). DevelopProperties::resetAllEdits confirms first, on the
       whole selection. A matching gap at the left keeps the tool group centered. */
    BarBtn *developResetAllBtn = new BarBtn();
    developResetAllBtn->setIcon(":/images/icon16/reset.png", G::iconOpacity);
    developResetAllBtn->setToolTip("Reset all edits: remove every develop edit on the "
                                   "selected images");
    connect(developResetAllBtn, &BarBtn::clicked, developProperties,
            &DevelopProperties::resetAllEdits);
    developActionLayout->addWidget(developResetAllBtn);
    developActionLayout->addSpacing(5);

    /* Keep the tool group centered: the left side is padded to match Reset all, its gap
       from the tools and its 5 px right gap. The padding gives way in a narrow dock,
       where the tools need the room more than the middle; the edge gap and the one that
       keeps Reset all apart from the tools do not. */
    const int groupGap = 14;
    const int resetAllW = developResetAllBtn->sizeHint().width();
    developActionLayout->insertSpacing(developActionLayout->indexOf(developResetAllBtn),
                                       groupGap);
    developActionLayout->insertSpacing(0, 5);
    developActionLayout->insertItem(1, new QSpacerItem(groupGap + resetAllW, 0,
                                                       QSizePolicy::Maximum,
                                                       QSizePolicy::Minimum));

    /* Loupe view toggles, on the Scopes header ahead of its menu button: Clipping (J),
       Focus peaking (Shift+J) and Soft proof (S). Their glyphs are drawn
       (MW::developViewToggleIcon) and they carry the active border and full opacity
       while on, kept in sync by MW::syncDevelopViewToggleBtns from the toggle handlers
       (menu, shortcut, histogram lamp and these buttons all land there). */
    developClipBtn = new BarBtn();
    developClipBtn->setToolTip("Show or hide clipping: black clipping in blue, white "
                               "clipping in red  (J)");
    connect(developClipBtn, &BarBtn::clicked, this, &MW::toggleClipOverlay);
    scopesView->addHeaderButton(developClipBtn);
    developPeakBtn = new BarBtn();
    developPeakBtn->setToolTip("Show or hide focus peaking: the sharpest edges are "
                               "highlighted  (Shift+J)");
    connect(developPeakBtn, &BarBtn::clicked, this, &MW::togglePeakOverlay);
    scopesView->addHeaderButton(developPeakBtn);
    developProofBtn = new BarBtn();
    developProofBtn->setToolTip("Soft proof: preview the image as it will look in the "
                                "chosen output space or printer  (S)\n"
                                "Choose the target in Develop > Soft Proof.");
    connect(developProofBtn, &BarBtn::clicked, this, &MW::toggleSoftProof);
    scopesView->addHeaderButton(developProofBtn);
    syncDevelopViewToggleBtns();
    /* No narrower than this row either, or its last tool would go under the edge. */
    developDock->setMinimumWidth(qMax(developDock->minimumWidth(),
                                      developActionRow->minimumSizeHint().width()));

    // preferences button
    BarBtn *developGearBtn = new BarBtn();
    developGearBtn->setIcon(":/images/icon16/gear.png", G::iconOpacity);
    developGearBtn->setToolTip("Preferences");
    connect(developGearBtn, &BarBtn::clicked, this, &MW::allPreferences);
    developTitleLayout->addWidget(developGearBtn);

    // Spacer
    developTitleLayout->addSpacing(10);

    // question mark button
    BarBtn *devQuestionBtn = new BarBtn();
    devQuestionBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    devQuestionBtn->setToolTip("How this works: develop tips");
    connect(devQuestionBtn, &BarBtn::clicked, developProperties, &DevelopProperties::howThisWorks);
    developTitleLayout->addWidget(devQuestionBtn);

    // Spacer
    developTitleLayout->addSpacing(10);

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *developCollapseBtn = new BarBtn();
        developCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        developCollapseBtn->setToolTip("Collapse panel.");
        connect(developCollapseBtn, &BarBtn::clicked, developDock, &DockWidget::toggleCollapsed);
        connect(developDock, &DockWidget::collapsedChanged, developCollapseBtn, [developCollapseBtn](bool c){
            developCollapseBtn->setIcon(c ? ":/images/icon16/expand.png" : ":/images/icon16/collapse.png", G::iconOpacity);
            developCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        developTitleLayout->addWidget(developCollapseBtn);

        // Spacer
        developTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *developCloseBtn = new BarBtn();
    developCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    developCloseBtn->setToolTip("Hide the Develop Panel");
    connect(developCloseBtn, &BarBtn::clicked, this, &MW::closeDevelopDock);
    developTitleLayout->addWidget(developCloseBtn);

    // Spacer
    developTitleLayout->addSpacing(5);
}

void MW::createHistoryDock()
{
/*
    THE HISTORY PANEL: the develop edit HISTORY and the saved develop PRESETS, each under
    its own collapsible section band inside one dock.

        History                        X
        > History                     [:]
        > Presets                 [+] [:]

    History (Lightroom's History panel) is every committed develop action, newest first:
    hovering a row previews that state in the loupe, clicking it reverts the image to it.
    It is SESSION scoped -- the sidecar stores only the current EditStack, so history is
    rebuilt as the user edits and discarded on quit.

    Presets (Lightroom's Presets panel) are user-defined, named develop recipes: hovering
    previews, clicking applies to the ACTIVE scope. Unlike History they are PERSISTENT --
    they outlive the session and belong to no one image.

    Both were docks of their own until three tabs for one tool proved one tab too many;
    they are read together, so they now share one. Both timelines/stores live in
    DevelopProperties, so this dock is a pure view -- created AFTER createDevelopDock so
    developProperties exists to bind to.
*/
    if (G::isLogger) G::log("MW::createHistoryDock");

    /* "Recipes": the panel holds the develop History and the saved Presets (and any
       later section), all of them recipes. Only the user-facing name changed
       (2026-11-22); the objectName "HistoryDock", the settings keys and the code names
       stay, as saved layouts key on them. */
    historyDockTabText = "Recipes";
    dockTextNames << historyDockTabText;
    historyDock = new DockWidget(historyDockTabText, "HistoryDock", this);
    historyDock->setObjectName("HistoryDock");

    historyPanel = new HistoryPanel(historyDock, settings);
    historyView = historyPanel->historyView();
    presetsView = historyPanel->presetsView();
    historyDock->setWidget(historyPanel);
    if (developProperties) {
        developProperties->bindHistoryView(historyView);
        developProperties->bindPresetsView(presetsView);
    }
    connect(historyPanel, &HistoryPanel::newPresetRequested,
            this, &MW::developSavePreset);

    historyDock->setFloating(false);
    historyDock->setVisible(false);          // shown with the Develop dock
    connect(historyDock, &DockWidget::focus, this, &MW::focusOnDock);
    connect(historyDock, &QDockWidget::visibilityChanged,
            this, &MW::historyDockVisibilityChange);
    /* Clicking a sibling TAB does not change any dock's isVisible(), so the Develop
       action row's Preset button has to learn about tab switches from here. */
    connect(this, &QMainWindow::tabifiedDockWidgetActivated,
            this, [this](QDockWidget *){ updateDevelopPresetBtn(); });
    /* "P" / the View menu's Presets item track the SECTION, which is what they now open. */
    connect(historyPanel, &HistoryPanel::presetsExpandedChanged, this, [this](bool on){
        if (presetsDockVisibleAction) presetsDockVisibleAction->setChecked(on);
        updateDevelopPresetBtn();
    });

    // customize the historyDock titlebar
    QHBoxLayout *historyTitleLayout = new QHBoxLayout();
    historyTitleLayout->setContentsMargins(0, 0, 0, 0);
    historyTitleLayout->setSpacing(0);
    /*  "Recipes" on the title bar and the tab alike; its sections (History, Presets)
        name themselves. */
    historyTitleBar = new DockTitleBar(historyDockTabText, historyTitleLayout);
    /* Second row: the current image's exposure (MW::updateExposureSubtitle). Created
       now, empty, so the bar is its full height before the first image is selected. */
    historyTitleBar->setSubtitle("");
    historyDock->setTitleBarWidget(historyTitleBar);
    historyTitleBar->setToolTip(dockTabToolTip(historyDockTabText));

    /* NO [?] here: each section band carries its own [:] menu with the help for that
       section, so a panel-wide help button would have nothing of its own to say. */

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *historyCollapseBtn = new BarBtn();
        historyCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        historyCollapseBtn->setToolTip("Collapse panel.");
        connect(historyCollapseBtn, &BarBtn::clicked, historyDock, &DockWidget::toggleCollapsed);
        connect(historyDock, &DockWidget::collapsedChanged, historyCollapseBtn,
                [historyCollapseBtn](bool c){
            historyCollapseBtn->setIcon(c ? ":/images/icon16/expand.png"
                                          : ":/images/icon16/collapse.png", G::iconOpacity);
            historyCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        historyTitleLayout->addWidget(historyCollapseBtn);

        // Spacer
        historyTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *historyCloseBtn = new BarBtn();
    historyCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    historyCloseBtn->setToolTip("Hide the Recipes Panel");
    connect(historyCloseBtn, &BarBtn::clicked, this, &MW::closeHistoryDock);
    historyTitleLayout->addWidget(historyCloseBtn);

    // Spacer
    historyTitleLayout->addSpacing(5);
}

void MW::buildWorkflowButtons(QHBoxLayout *layout, QList<QToolButton *> &btns,
                              QList<QLabel *> *separators)
{
/*
    One button per workflow, the active one lit by MW::syncWorkflowSwitcher. Each button
    triggers its workflow's action, so a click and the key run the same code; the lit
    button is then set from currentWorkflow, so a refused switch (Develop in the cache
    folder) leaves it where it was. A custom workspace belongs to a workflow, which is
    lit while it is applied.

    Built before createActions, so a button looks its action up at click time; the
    enabled state and the reason for a greyed button are mirrored from the actions in
    createActions. QToolButton rather than QPushButton: the global QPushButton min-width
    (widgetcss.cpp) would widen whatever holds them. The Slide Show button applies the
    Slide Show layout and starts the show (MW::invokeSlideShowWorkflow).
*/
    btns.clear();
    for (int wf = 0; wf < WfCount; ++wf) btns.append(nullptr);
    const QList<QPair<int, QString>> buttons{
        {WfSource,    tr("Browse")},
        {WfDevelop,   tr("Develop")},
        {WfKeywords,  tr("Keywords")},
        {WfMap,       tr("Map")},
        {WfEmbellish, tr("Embellish")},
        {WfSlideShow, tr("Slide Show")},
    };
    bool first = true;
    for (const auto &b : buttons) {
        const int wf = b.first;
        if (wf == WfEmbellish && hideEmbellish) continue;
        if (!first && separators) {
            QLabel *sep = new QLabel("|");
            separators->append(sep);
            layout->addWidget(sep);
        }
        first = false;
        QToolButton *btn = new QToolButton;
        btn->setText(b.second);
        btn->setCheckable(true);
        btn->setAutoRaise(true);
        btn->setFocusPolicy(Qt::NoFocus);
        btns[wf] = btn;
        layout->addWidget(btn);
        connect(btn, &QToolButton::clicked, this, [this, wf]() {
            QAction *a = workflowAction(wf);
            if (a && a->isEnabled() && !isCatalogLoading) a->trigger();
            syncWorkflowSwitcher();
        });
        /* Right-click: the layouts the workflow can open with (Winnow default, the
           user's, its custom workspaces).  CustomContextMenu, not a contextMenuEvent
           override -- see MW::showWorkflowContextMenu. */
        btn->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(btn, &QToolButton::customContextMenuRequested,
                this, [this, wf, btn](const QPoint &pos) {
            showWorkflowContextMenu(wf, btn, pos);
        });
    }
}

QWidget *MW::buildSourcePair(QWidget *parent, QToolButton *&libraryBtn,
                             QToolButton *&foldersBtn, QLabel **separator)
{
/*
    LIBRARY | FOLDERS: where the images come from. An exclusive pair, so exactly one is
    lit and it always says what is loaded -- in every module, not only Browse. Built
    for the Module dock and again for the title bar (MW::createTitleModeBar).

    THE BUTTONS DO NOT HOLD THE SCOPE -- G::scope does. A click asks MW::chooseSource
    (setCatalogScopeWhole / showFoldersSource), and MW::syncSourceButtons pushes the
    answer back to every pair, so a folder or bookmark click that changes the scope
    flips them too, and a refused change leaves them where they were.
    clicked, not toggled: the sync sets them with the signals blocked.
*/
    QWidget *box = new QWidget(parent);
    QHBoxLayout *layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    libraryBtn = new QToolButton;
    foldersBtn = new QToolButton;
    libraryBtn->setText(tr("Library"));
    foldersBtn->setText(tr("Folders"));
    libraryBtn->setToolTip(tr(
        "Browse every image in the Library.  (Ctrl+Shift+L)"));
    foldersBtn->setToolTip(tr(
        "Browse any folder on disk.  (Ctrl+Shift+F)"));
    QButtonGroup *group = new QButtonGroup(box);
    group->setExclusive(true);
    for (QToolButton *b : {libraryBtn, foldersBtn}) {
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        group->addButton(b);
    }
    foldersBtn->setChecked(true);
    connect(libraryBtn, &QToolButton::clicked, this, [this] {
        chooseSource(true, "Module dock Library");
    });
    connect(foldersBtn, &QToolButton::clicked, this, [this] {
        chooseSource(false, "Module dock Folders");
    });
    QLabel *sep = new QLabel("|");
    if (separator) *separator = sep;
    layout->addWidget(libraryBtn);
    layout->addWidget(sep);
    layout->addWidget(foldersBtn);
    return box;
}

QWidget *MW::buildVersionPair(QWidget *parent, QToolButton *&mastersBtn,
                              QToolButton *&allBtn)
{
/*
    MASTERS | ALL: the outermost scope on the rows. An image with no versions is its own
    master, so Masters shows every image once -- no version row under any filter
    (SortFilter::mastersOnly) -- and All shows every row, versions included. The same pattern
    as Library | Folders: the buttons are a view of the proxy's state, pushed back to
    every pair by MW::syncVersionModeButtons, so the menu item and a badge click (which
    both lift Masters) flip them too.
*/
    QWidget *box = new QWidget(parent);
    QHBoxLayout *layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    mastersBtn = new QToolButton;
    allBtn = new QToolButton;
    mastersBtn->setText(tr("Masters"));
    allBtn->setText(tr("All"));
    mastersBtn->setToolTip(tr(
        "Show only master images, one per file.  An image with no versions is its own "
        "master."));
    allBtn->setToolTip(tr(
        "Show every image, including all versions (virtual copies)."));
    QButtonGroup *group = new QButtonGroup(box);
    group->setExclusive(true);
    for (QToolButton *b : {mastersBtn, allBtn}) {
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        group->addButton(b);
    }
    connect(mastersBtn, &QToolButton::clicked, this, [this] {
        setVersionMastersOnly(true);
    });
    connect(allBtn, &QToolButton::clicked, this, [this] {
        setShowAllVersions(true);           // lifts Masters as well
    });
    layout->addWidget(mastersBtn);
    layout->addWidget(new QLabel("|"));
    layout->addWidget(allBtn);
    return box;
}

void MW::createModuleDock()
{
/*
    THE MODULE DOCK: Library | Folders at the left and Browse | Develop | Keywords |
    Map | Embellish | Slide Show centred and Masters | All at the right, across the
    top of the window -- the source and the workflow settings of the UI model (see "THE
    UI MODEL" in workspaces.cpp). It replaces the status-bar switcher, which is still
    built but hidden.

    THE MODES STAY CENTRED ON THE WINDOW, not on the space the side buttons leave: a
    three-column grid whose outer columns stretch equally.

    A DOCK RATHER THAN A TOOLBAR so it behaves like every other panel: a workspace
    records whether it is showing (isModuleDockVisible), Full Screen has a preference for
    it, Window > Module Panel toggles it, and the top show/hide bar collapses it the way
    the other three bars collapse their sides -- all through machinery that already
    works on DockWidgets (docksInArea, dockVisibleAction, toggleDockArea).

    BUT NOT A PANEL THE USER ARRANGES: no title bar, not movable, not floatable, not
    closable and top area only, so it can never join a tab group (and so needs no tab
    glyph -- see updateDockTabGraphics) and is never anywhere but the top.
    MW::placeShowHideBars re-pins it after every layout path.

    Text at 1.5x G::fontSize, in MW::segmentedOptionCss's look but NOT bold: the yellow
    alone marks the selected source and the selected module.
    MW::styleWorkflowSwitcher restyles it and fixes its height to the text, so the top
    dock area has no splitter worth dragging.
*/
    if (G::isLogger) G::log("MW::createModuleDock");
    moduleDock = new DockWidget(tr("Module"), "ModuleDock", this);
    moduleDock->setObjectName("ModuleDock");
    moduleDock->setTitleBarWidget(new QWidget(moduleDock));      // no title bar
    moduleDock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    moduleDock->setAllowedAreas(Qt::TopDockWidgetArea);

    QWidget *body = new QWidget(moduleDock);
    body->setObjectName("ModuleDockBody");
    QGridLayout *grid = new QGridLayout(body);
    grid->setContentsMargins(8, 2, 8, 2);
    grid->setSpacing(0);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(2, 1);

    // Library | Folders: see MW::buildSourcePair
    QWidget *sourceBox = buildSourcePair(body, sourceLibraryBtn, sourceFoldersBtn,
                                         &sourceSeparator);
    grid->addWidget(sourceBox, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);

    QWidget *modeBox = new QWidget(body);
    QHBoxLayout *modeLayout = new QHBoxLayout(modeBox);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(0);
    moduleSeparators.clear();
    buildWorkflowButtons(modeLayout, moduleBtns, &moduleSeparators);
    grid->addWidget(modeBox, 0, 1, Qt::AlignCenter);

    /*  Masters | Versions: see MW::buildVersionPair. The proxy exists already
        (createDataModel), so the persisted setting goes straight onto it. */
    if (dm && dm->sf) {
        dm->sf->setMastersOnly(isSettings && settings->value("versionMastersOnly").toBool());
        dm->sf->setShowAllVersions(isSettings && settings->value("showAllVersions").toBool());
        // the version groups left open last session (MW::writeSettings)
        if (isSettings)
            for (const QString &m : settings->value("expandedVersions").toStringList())
                dm->sf->setVersionsExpanded(m, true);
        // the stacks left collapsed last session (MW::writeSettings)
        if (isSettings)
            for (const QString &id : settings->value("collapsedStacks").toStringList())
                dm->sf->setStackCollapsed(id, true);
    }
    QWidget *versionBox = buildVersionPair(body, versionMastersBtn, versionAllBtn);
    syncVersionModeButtons();
    grid->addWidget(versionBox, 0, 2, Qt::AlignRight | Qt::AlignVCenter);

    moduleDock->setWidget(body);
    /* No frameLine: the Module dock is a strip of workflow names, not a panel to outline. */
    moduleDock->setFrameLineVisible(false);
}

void MW::createTitleModeBar()
{
/*
    THE MODULE DOCK IN THE TITLE BAR: Library | Folders at the left (after the window
    buttons), Browse | Develop | ... | Slide Show centred and Masters | All at the
    right, where the file path used to be. The title text is hidden; the
    title string is still kept up to date (MW::updateWindowTitle) for the Window menu,
    Mission Control and the Dock.

    A SECOND COPY OF THE DOCK'S BUTTONS: built by the same MW::buildSourcePair,
    MW::buildWorkflowButtons and MW::buildVersionPair, lit by MW::syncSourceButtons,
    MW::syncWorkflowSwitcher and MW::syncVersionModeButtons, enabled and tipped by
    MW::syncWorkflowButtonEnabled and styled by MW::styleWorkflowSwitcher, exactly like
    the Module dock's, which stays until this one is settled.

    macOS only (TitleBarStrip::isSupported): on Windows and Linux the title bar keeps
    its text and the Module dock is where the modes are. Hidden in full screen, where
    there is no title bar; the Module dock row is still there then.
*/
    if (G::isLogger) G::log("MW::createTitleModeBar");
    if (!TitleBarStrip::isSupported()) return;
    titleModeBar = new TitleBarStrip(this);
    QWidget *modeBox = new QWidget(titleModeBar);
    QHBoxLayout *modeLayout = new QHBoxLayout(modeBox);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(0);
    QList<QLabel *> separators;     // styled by the strip's sheet, so not kept
    buildWorkflowButtons(modeLayout, titleModeBtns, &separators);
    titleModeBar->setContent(
        buildSourcePair(titleModeBar, titleSourceLibraryBtn, titleSourceFoldersBtn,
                        nullptr),
        modeBox,
        buildVersionPair(titleModeBar, titleVersionMastersBtn, titleVersionAllBtn));
    syncSourceButtons();
    syncVersionModeButtons();
    styleWorkflowSwitcher();
}

void MW::createKeywordsDock()
{
/*
    THE KEYWORDS DOCK: the vocabulary tree the user curates.

    OFF BY DEFAULT, like catalogDock. The left group is already four tabs deep and a fifth
    that most sessions never open would cost every session the space. Window > Keywords
    Panel turns it on, which is also where a user finds out it exists.

    TWO ZONES. The TAG ZONE on top carries the keywords on the CURRENT SELECTION, and the
    vocabulary TREE sits below it with its own Find field. The tags come first because
    they are what the user reads on every selection change; the tree is what they go to
    only when a keyword is not already in reach.

    THE TREE HAS NO CHECKBOXES AND NEVER TAGS A PHOTOGRAPH. See Views/keywordtree.h: the
    separation between curating the list and tagging the images is the whole point of the
    panel's shape.
*/
    if (G::isLogger) G::log("MW::createKeywordsDock");

    keywordsDockTabText = "Keywords";
    dockTextNames << keywordsDockTabText;
    keywordsDock = new DockWidget(keywordsDockTabText, "KeywordsDock", this);
    keywordsDock->setObjectName("KeywordsDock");

    keywordVocab = new KeywordVocab(this);
    keywordTree = new KeywordTree(keywordVocab, keywordsDock);

    QWidget *body = new QWidget(keywordsDock);
    body->setObjectName(KeywordsPanelMenu::kBodyName);  // found by the panel menus
    QVBoxLayout *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(4, 4, 4, 4);
    bodyLayout->setSpacing(4);

    /*  STACKED, NOT SPLIT. The sections above the Keyword list (tags, Shelf, Suggested)
        each have their own height -- a grip under the tags and the Shelf, content for
        Suggested -- and the Keyword list takes whatever the dock has left. A splitter
        here made the tag zone one pane whose height its sections SHARED, so shrinking
        the Shelf only grew the tags beside it. Each section folds (its band stays). */
    keywordTags = new KeywordTags(keywordVocab, body);
    bodyLayout->addWidget(keywordTags);

    /*  The Find field travels WITH the tree rather than sitting at the top of the dock:
        it filters the vocabulary and nothing else, and a search box floating above the
        tags would read as searching them. */
    QWidget *treePane = new QWidget(body);
    QVBoxLayout *treeOuter = new QVBoxLayout(treePane);
    treeOuter->setContentsMargins(0, 0, 0, 0);
    treeOuter->setSpacing(4);
    /*  Everything under the band, which is what folds. */
    QWidget *listBody = new QWidget(treePane);
    QVBoxLayout *treeLayout = new QVBoxLayout(listBody);
    treeLayout->setContentsMargins(0, 0, 0, 0);
    treeLayout->setSpacing(4);

    /*  Both zones carry a band, so neither reads as a stray widget stacked on the other:
        the tags name the SELECTION they came from, this one names the vocabulary. */
    /*  The band carries the Find count at its right end: "x of n matches" while there
        is Find text (x the current row's place among them; "n matches" when the current
        row is not one, and "0 matches" so a search that found nothing says so), nothing
        otherwise. */
    GradientHeader *listHeader = new GradientHeader(tr("Keyword list"), treePane);
    QLabel *matchLbl = new QLabel(listHeader);
    matchLbl->setStyleSheet(G::labelCss(G::textColor, G::strFontSize.toInt()));
    matchLbl->setVisible(false);
    listHeader->addTrailingWidget(matchLbl);
    /*  The [:] flyout and a right-click on the band are the Keyword list's own menu
        (KeywordTree::showMenu, on the current selection), the same one a right-click in
        the list gives. */
    BarBtn *listMenuBtn = new BarBtn();
    listMenuBtn->setIcon(":/images/icon16/ellipsis_vertical.png", G::iconOpacity);
    listMenuBtn->setIconSize(QSize(16, 16));
    listMenuBtn->setToolTip(tr("Keyword list actions"));
    listHeader->addTrailingSpacing(G::headerBtnGap);
    listHeader->addTrailingWidget(listMenuBtn);
    connect(listMenuBtn, &BarBtn::clicked, this, [this, listMenuBtn] {
        keywordTree->showMenu(listMenuBtn->mapToGlobal(QPoint(0, listMenuBtn->height())));
    });
    listHeader->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(listHeader, &QWidget::customContextMenuRequested, this, [this] {
        keywordTree->showMenu(QCursor::pos());
    });
    treeOuter->addWidget(listHeader);
    treeOuter->addWidget(listBody, 1);

    /*  FIND SEARCHES; FILTERING IS A CHOICE. By default the whole list stays in place
        with the matches drawn bold, the first one selected and centred; Prev and Next
        (Cmd+G / Cmd+Shift+G in the field or the list, Return / Shift+Return in the field) step through
        the rest. Filter list hides everything but the matches and their branches. */
    QLineEdit *filterEdit = new QLineEdit(treePane);
    filterEdit->setPlaceholderText("Find keyword");
    filterEdit->setClearButtonEnabled(true);

    /*  Whole words has no png: "ab" over a bracket, the usual find-bar glyph, drawn at
        2x in the toolbar glyph grey. */
    auto wholeWordIcon = [] {
        QPixmap pm(32, 32);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(G::iconOpacity);
        p.setPen(QPen(G::glyphColor, 2));
        QFont f = p.font();
        f.setPixelSize(17);
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRect(0, 0, 32, 23), Qt::AlignCenter, "ab");
        p.drawPolyline(QPolygon({QPoint(4, 23), QPoint(4, 28), QPoint(28, 28),
                                 QPoint(28, 23)}));
        p.end();
        pm.setDevicePixelRatio(2);
        return QIcon(pm);
    };
    /*  Filter list: a funnel, painted in the glyph grey (filter.png is orange). */
    auto filterIcon = [] {
        QPixmap pm(32, 32);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(G::iconOpacity);
        p.setPen(Qt::NoPen);
        p.setBrush(G::glyphColor);
        p.drawPolygon(QPolygon({QPoint(3, 5), QPoint(29, 5), QPoint(19, 17),
                                QPoint(19, 28), QPoint(13, 24), QPoint(13, 17)}));
        p.end();
        pm.setDevicePixelRatio(2);
        return QIcon(pm);
    };
    BarBtn *filterListBtn = new BarBtn();
    filterListBtn->setIcon(filterIcon());
    filterListBtn->setIconSize(QSize(16, 16));
    filterListBtn->setCheckable(true);
    BarBtn *wholeWordBtn = new BarBtn();
    wholeWordBtn->setIcon(wholeWordIcon());
    wholeWordBtn->setIconSize(QSize(16, 16));
    wholeWordBtn->setCheckable(true);
    BarBtn *prevMatchBtn = new BarBtn();
    prevMatchBtn->setIcon(":/images/icon16/up.png", G::iconOpacity);
    prevMatchBtn->setIconSize(QSize(16, 16));
    BarBtn *nextMatchBtn = new BarBtn();
    nextMatchBtn->setIcon(":/images/icon16/down.png", G::iconOpacity);
    nextMatchBtn->setIconSize(QSize(16, 16));
    for (BarBtn *b : {filterListBtn, wholeWordBtn, prevMatchBtn, nextMatchBtn})
        b->setFocusPolicy(Qt::NoFocus);

    /*  Filter list and Whole words are standing preferences, like a find bar's, so
        they persist. */
    const QString filterListKey = "KeywordFindFilterList";
    const QString wholeWordKey = "KeywordFindWholeWords";
    const bool filterOn = settings && settings->value(filterListKey, false).toBool();
    const bool wholeOn = settings && settings->value(wholeWordKey, false).toBool();
    filterListBtn->setChecked(filterOn);
    filterListBtn->setActive(filterOn);
    keywordTree->setFilterMatches(filterOn);
    wholeWordBtn->setChecked(wholeOn);
    wholeWordBtn->setActive(wholeOn);

    auto updateFindUi = [=](int current, int n) {
        const bool hasText = !filterEdit->text().trimmed().isEmpty();
        const QString count = n == 1 ? tr("1 match") : tr("%1 matches").arg(n);
        matchLbl->setText(current >= 0 ? tr("%1 of %2").arg(current + 1).arg(count)
                                       : count);
        matchLbl->setVisible(hasText);
        const bool canStep = n > 0 && filterEdit->isEnabled();
        prevMatchBtn->setEnabled(canStep);
        nextMatchBtn->setEnabled(canStep);
        const QString why = !hasText ? tr(" -- type in Find keyword first")
                          : n == 0   ? tr(" -- nothing in the list matches")
                                     : QString();
        prevMatchBtn->setToolTip(tr("Previous match  (Cmd+Shift+G, or Shift+Return in "
                                    "Find)") + why);
        nextMatchBtn->setToolTip(tr("Next match  (Cmd+G, or Return in Find)") + why);
        filterListBtn->setToolTip(filterListBtn->isChecked()
            ? tr("Filter list is on: only the Find matches and the branches they sit in "
                 "are shown. Click to show the whole list.")
            : tr("Filter list is off: the whole list is shown with the Find matches in "
                 "bold. Click to show only the matches."));
        wholeWordBtn->setToolTip(wholeWordBtn->isChecked()
            ? tr("Whole words is on: the Find text matches only whole words, so "
                 "\"owl\" finds Barn Owl but not Bowl. Click to match any part of a word.")
            : tr("Whole words is off: the Find text matches any part of a keyword. "
                 "Click to match only whole words."));
    };
    connect(keywordTree, &KeywordTree::matchesChanged, this, updateFindUi);
    connect(filterEdit, &QLineEdit::textChanged, this,
            [this, wholeWordBtn](const QString &t) {
        keywordTree->setSearch(t, wholeWordBtn->isChecked());
    });
    connect(wholeWordBtn, &BarBtn::toggled, this,
            [this, filterEdit, wholeWordBtn, wholeWordKey](bool on) {
        wholeWordBtn->setActive(on);
        if (settings) settings->setValue(wholeWordKey, on);
        keywordTree->setSearch(filterEdit->text(), on);
    });
    connect(filterListBtn, &BarBtn::toggled, this,
            [this, filterListBtn, filterListKey](bool on) {
        filterListBtn->setActive(on);
        if (settings) settings->setValue(filterListKey, on);
        keywordTree->setFilterMatches(on);      // re-emits matchesChanged: tooltip
    });
    connect(prevMatchBtn, &BarBtn::clicked, keywordTree, &KeywordTree::findPrevious);
    connect(nextMatchBtn, &BarBtn::clicked, keywordTree, &KeywordTree::findNext);
    keywordTree->watchFindField(filterEdit);
    connect(filterEdit, &QLineEdit::returnPressed, this, [this] {
        if (QApplication::keyboardModifiers() & Qt::ShiftModifier)
            keywordTree->findPrevious();
        else
            keywordTree->findNext();
    });

    QHBoxLayout *findRow = new QHBoxLayout;
    findRow->setContentsMargins(0, 0, 0, 0);
    findRow->setSpacing(4);
    findRow->addWidget(filterEdit, 1);
    findRow->addWidget(filterListBtn);
    findRow->addWidget(wholeWordBtn);
    findRow->addWidget(prevMatchBtn);
    findRow->addWidget(nextMatchBtn);

    /*  A white tag clicked: show it in the list. If Filter list is hiding it, clear
        the Find text rather than fail silently -- the user asked to SEE that keyword. */
    connect(keywordTags, &KeywordTags::showRequested, this,
            [this, filterEdit](const QString &p) {
        if (!keywordTree->revealPath(p) && !filterEdit->text().isEmpty()) {
            filterEdit->clear();
            keywordTree->revealPath(p);
        }
        /*  And filter on it, clearing every other filter. DEFERRED: this runs inside
            the clicked Tag's mouseReleaseEvent, and the filter change can change the
            selection, which rebuilds the tag zone and deletes that Tag. */
        QTimer::singleShot(0, this, [this, p] { filterOnKeyword(p); });
    });
    connect(keywordTags, &KeywordTags::redTagClicked, this, [this](const QString &p) {
        /*  Deferred for the same reason as a white tag. Filter FIRST, then open the
            replace list, so the filter's selection change lands before the replace
            starts rather than after it. */
        QTimer::singleShot(0, this, [this, p] {
            filterOnKeyword(p);
            keywordTags->startReplace(p);
        });
    });
    treeLayout->addLayout(findRow);
    keywordTree->setParent(treePane);
    treeLayout->addWidget(keywordTree, 1);

    /*  THE LIST'S TWO ACTIONS ON IMAGES, as buttons rather than click gestures. A click
        in the list only selects; Tag puts the selected keywords on the selected images
        (as a double-click or Enter does) and Filter clears every filter and shows the
        images carrying them. Each greys with its reason in the tooltip
        (updateKeywordListButtons). min-width 0: the global QPushButton floor would
        otherwise widen the whole dock. */
    QHBoxLayout *btnRow = new QHBoxLayout;
    btnRow->setContentsMargins(0, 0, 0, 0);
    btnRow->setSpacing(4);
    keywordTagBtn = new QPushButton(tr("Tag"), treePane);
    keywordFilterBtn = new QPushButton(tr("Filter"), treePane);
    for (QPushButton *b : {keywordTagBtn, keywordFilterBtn}) {
        b->setStyleSheet("QPushButton { min-width: 0; }");
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setFocusPolicy(Qt::NoFocus);
        btnRow->addWidget(b, 1);
    }
    treeLayout->addLayout(btnRow);
    /*  TAG IS THE LIST'S DEFAULT (2026-12-21, user request): drawn as the default
        button, because Return or Enter in the list does what it does (KeywordTree::
        keyPressEvent -> assignRequested). The focus stays in the list, so the arrow keys
        and Cmd+G keep working; setDefault is only the look here (outside a dialog no
        button answers Return on its own). */
    keywordTagBtn->setDefault(true);
    connect(keywordTagBtn, &QPushButton::clicked, this, [this] {
        const QStringList paths = keywordTree->selectedPaths();
        if (paths.isEmpty()) return;
        applyKeywordsToSelection(paths, {});
        refreshKeywordsDock();
    });
    connect(keywordFilterBtn, &QPushButton::clicked, this, [this] {
        filterOnKeywords(keywordTree->selectedPaths());
    });
    connect(keywordTree, &KeywordTree::keywordSelectionChanged,
            this, &MW::updateKeywordListButtons);

    /*  THE LIST IS THE USER'S OWN WORK, kept in userdata.db (Datamodel/userdb.h) with the
        collections. A file that cannot be used greys the list with the reason above it,
        as the Collections panel does, and leaves the file untouched; the tag zone still
        works, because tags are written to the images, not to that file. */
    if (!UserDb::instance().isAvailable()) {
        QLabel *reason = new QLabel(UserDb::instance().unavailableReason(), treePane);
        reason->setWordWrap(true);
        reason->setStyleSheet(QString("color: %1;").arg(G::disabledColor.name()));
        treeLayout->insertWidget(0, reason);
        filterEdit->setEnabled(false);
        wholeWordBtn->setEnabled(false);
        filterListBtn->setEnabled(false);
        keywordTree->setEnabled(false);
    }
    updateKeywordListButtons();
    updateFindUi(-1, 0);

    /*  The list takes the dock's spare height; folded, a stretch under it does, so the
        bands stay together at the top instead of the list's band floating mid-dock. */
    bodyLayout->addWidget(treePane, 1);
    bodyLayout->addStretch(0);
    listHeader->setCollapsible(listBody, "KeywordsDock/Expanded/KeywordList",
                               [bodyLayout, treePane](bool open) {
        bodyLayout->setStretchFactor(treePane, open ? 1 : 0);
        bodyLayout->setStretch(bodyLayout->count() - 1, open ? 0 : 1);
    });
    /*  The old tag-zone / list split (QSplitter state): no longer used. */
    if (settings) settings->remove("KeywordsDockSplitter");

    keywordsDock->setWidget(body);
    /*  THE GRIPPED SECTIONS (tags, Shelf) GIVE BACK HEIGHT WHEN THE DOCK IS SHORT, so
        their grip heights never become the dock's minimum. Tabbed on the right above
        the filmstrip, that minimum held the strip shorter than its thumbnails (see
        GripSqueeze in Utilities/resizegrip.h). */
    GripSqueeze::Attach(body);

    /*  THE PANEL'S OWN MENU, on any blank space: a right-click nothing under the pointer
        takes (the tags and Suggested bands, gaps, their empty parts) travels up to here.
        The Shelf and the Keyword list have their own (which include these items); see
        Views/keywordspanelmenu.h. */
    body->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(body, &QWidget::customContextMenuRequested, this, [body] {
        KeywordsPanelMenu::Show(body, QCursor::pos());
    });

    keywordsDock->setFloating(false);
    keywordsDock->setVisible(false);
    connect(keywordsDock, &DockWidget::focus, this, &MW::focusOnDock);
    /*  Covers the two routes to visibility that are neither the menu nor a settings
        restore: a workspace being applied, and the dock being raised as a tab. */
    connect(keywordsDock, &QDockWidget::visibilityChanged,
            this, &MW::keywordsDockVisibilityChange);

    connect(keywordTree, &KeywordTree::pathChanged, this, &MW::keywordPathChanged);
    connect(keywordTree, &KeywordTree::removeEverywhereRequested,
            this, &MW::removeKeywordEverywhere);

    /*  THE FILTERS PANEL'S UNFILED MARKING FOLLOWS THE VOCABULARY, and it is hooked to
        the MODEL rather than to each gesture that changes it. Add, delete, rename,
        re-parent, "build from catalog" and a Lightroom import all mutate the vocabulary,
        and three of them are done by the view without telling anyone; connecting to the
        model's own signals is the only way to catch all six without a signal per
        gesture that a seventh would then forget to emit. */
    connect(keywordVocab, &QAbstractItemModel::modelReset,
            this, &MW::refreshFilterVocabMarking);
    connect(keywordVocab, &QAbstractItemModel::rowsInserted,
            this, &MW::refreshFilterVocabMarking);
    connect(keywordVocab, &QAbstractItemModel::rowsRemoved,
            this, &MW::refreshFilterVocabMarking);
    connect(keywordVocab, &KeywordVocab::pathChanged,
            this, &MW::refreshFilterVocabMarking);
    connect(keywordTree, &KeywordTree::assignRequested, this,
            [this](const QStringList &paths) {
        /*  ONE pass for every selected keyword, like the Tag button. */
        applyKeywordsToSelection(paths, {});
        refreshKeywordsDock();
    });
    connect(keywordTree, &KeywordTree::assignToPaths, this, &MW::applyKeywordToPaths);
    connect(keywordTree, &KeywordTree::tidyRequested, this, &MW::tidyKeywords);
    connect(keywordTree, &KeywordTree::auditRequested, this, &MW::auditKeywords);
    /*  QUEUED: the drop is still inside the dragged tag's QDrag::exec(), and
        refreshKeywordsDock rebuilds the tag zone -- deleting that very tag under it. */
    connect(keywordTree, &KeywordTree::tagFiled, this,
            [this](const QString &tagPath, const QString &newPath) {
        applyKeywordsToSelection({newPath}, {tagPath}, true, /*replace*/ true);
        if (keywordVocab) keywordVocab->refreshCounts();
        refreshKeywordsDock();
    }, Qt::QueuedConnection);

    connect(keywordTags, &KeywordTags::addRequested, this, [this](const QString &p) {
        applyKeywordsToSelection({p}, {});
        refreshKeywordsDock();
    });
    connect(keywordTags, &KeywordTags::addManyRequested, this,
            [this](const QStringList &paths) {
        /*  ONE pass and ONE rebuild for a multi-keyword drop, not one per keyword. */
        applyKeywordsToSelection(paths, {});
        refreshKeywordsDock();
    });
    connect(keywordTags, &KeywordTags::removeRequested, this, [this](const QString &p) {
        applyKeywordsToSelection({}, {p});
        refreshKeywordsDock();
    });
    connect(keywordTags, &KeywordTags::replaceRequested, this,
            [this](const QString &unfiled, const QStringList &paths) {
        /*  A vocabulary keyword dropped on a red (unfiled) tag: swap, in one pass, and
            only on the selected images that carry the red one. */
        applyKeywordsToSelection(paths, {unfiled}, true, /*replace*/ true);
        /*  The keyword list's image counts too: the dropped keyword gained the images
            the red one lost. (Filters, icons and catalog: the call above.) */
        if (keywordVocab) keywordVocab->refreshCounts();
        refreshKeywordsDock();
    });

    /*  SUGGESTED KEYWORDS (Main/keywordsuggester.h). The worker answers on its own
        thread; a reply is shown only if it is still about the current image. */
    keywordSuggester = new KeywordSuggester;
    connect(keywordSuggester, &KeywordSuggester::ready, this,
            [this](int generation, const QString &path,
                   const QVector<VisualAudit::Suggestion> &suggestions,
                   const QString &status) {
        if (generation != keywordSuggestGeneration || path != keywordSuggestPath) return;
        if (keywordTags) keywordTags->setSuggestions(suggestions, status);
    });
    connect(keywordTags, &KeywordTags::suggestionAccepted, this, [this](const QString &p) {
        applyKeywordsToSelection({p}, {});
        refreshKeywordsDock();
        requestKeywordSuggestions(true);
    });
    connect(keywordTags, &KeywordTags::suggestionDismissed, this,
            [this](const QString &p) {
        if (keywordSuggestPath.isEmpty()) return;
        KeywordAuditStore::setDismissed(cachePathKey(keywordSuggestPath), "suggested", p,
                                        true);
        requestKeywordSuggestions(true);
    });
    connect(keywordTags, &KeywordTags::auditRequested, this, &MW::auditKeywords);
    // customize the keywordsDock titlebar
    QHBoxLayout *keywordsTitleLayout = new QHBoxLayout();
    keywordsTitleLayout->setContentsMargins(0, 0, 0, 0);
    keywordsTitleLayout->setSpacing(0);
    keywordsTitleBar = new DockTitleBar("Keywords", keywordsTitleLayout);
    keywordsDock->setTitleBarWidget(keywordsTitleBar);
    keywordsTitleBar->setToolTip(dockTabToolTip(keywordsDockTabText));

    // question mark button
    BarBtn *keywordsQuestionBtn = new BarBtn();
    keywordsQuestionBtn->setIcon(":/images/icon16/questionmark.png", G::iconOpacity);
    keywordsQuestionBtn->setToolTip("How this works: keywords");
    /*  A HELP WINDOW, not a popup. The panel has two halves that do different jobs and a
        handful of markings that mean specific things -- more than a popup can hold and
        more than a reader can take in before it fades. Same treatment as the Filters
        panel's ?: Docs/keywordshelp.html through HtmlWindow, so it is scrollable,
        stays open while the user tries what it describes, and scales with the app. */
    connect(keywordsQuestionBtn, &BarBtn::clicked, this, [this]{
        QRect r = QRect(keywordsDock->mapToGlobal(QPoint(0, 0)), keywordsDock->size());
        new HtmlWindow("Winnow - Keywords", ":/Docs/keywordshelp.html",
                       QSize(720, 640), r, window());
    });
    keywordsTitleLayout->addWidget(keywordsQuestionBtn);

    keywordsTitleLayout->addSpacing(10);

    // collapse/expand body button
    if (G::useDWCollapse) {
        BarBtn *keywordsCollapseBtn = new BarBtn();
        keywordsCollapseBtn->setIcon(":/images/icon16/collapse.png", G::iconOpacity);
        keywordsCollapseBtn->setToolTip("Collapse panel.");
        connect(keywordsCollapseBtn, &BarBtn::clicked, keywordsDock,
                &DockWidget::toggleCollapsed);
        connect(keywordsDock, &DockWidget::collapsedChanged, keywordsCollapseBtn,
                [keywordsCollapseBtn](bool c){
            keywordsCollapseBtn->setIcon(c ? ":/images/icon16/expand.png"
                                           : ":/images/icon16/collapse.png",
                                         G::iconOpacity);
            keywordsCollapseBtn->setToolTip(c ? "Expand panel." : "Collapse panel.");
        });
        keywordsTitleLayout->addWidget(keywordsCollapseBtn);
        keywordsTitleLayout->addSpacing(10);
    }

    // close button
    BarBtn *keywordsCloseBtn = new BarBtn();
    keywordsCloseBtn->setIcon(":/images/icon16/close.png", G::iconOpacity);
    keywordsCloseBtn->setToolTip("Hide the Keywords Panel");
    connect(keywordsCloseBtn, &BarBtn::clicked, this, &MW::closeKeywordsDock);
    keywordsTitleLayout->addWidget(keywordsCloseBtn);

    keywordsTitleLayout->addSpacing(5);
}

void MW::setDevelopPanelEnabled(bool visible, bool usable)
{
    if (G::isLogger) G::log("MW::setDevelopPanelEnabled");
    if (!developDock) return;
    /* VISIBLE governs whether the Develop tool is on screen at all; USABLE governs
       whether its controls respond. They differ for a video selection, which cannot be
       developed: the docks stay up (greyed) so the alert rows can explain why, instead of
       the whole tool silently vanishing the moment a video is selected.
       NOTE the dock itself is NOT disabled for the unusable case -- a disabled parent
       greys every child, the alerts included, and setEnabled() on a child cannot override
       a disabled ancestor. Each piece is greyed individually instead: the property panel
       (which reaches its own ScopeHeader + RawPanel), the action row, and the Transform
       and Fill Replace strips. */
    developDock->setEnabled(visible);
    /* setEnabled() greys the frame but does NOT stop a title-bar double-click from
       floating the dock (or a drag from moving it) -- that is governed by features(),
       not enabled state. So strip the features while disabled and restore the captured
       set when on. */
    developDock->setFeatures(visible ? developDockFeatures
                                     : QDockWidget::NoDockWidgetFeatures);
    const bool live = visible && usable;
    /* An open Transform session owns the loupe: the crop overlay is showing the FULL
       frame with the stored geometry suppressed, so an edit made from the Raw strip or
       the Edits tree would be applied against a preview the user is not looking at. Grey
       the property panel (RawPanel + the Edits bar and everything below it) for the
       duration -- the Transform strip itself stays live, and R / Esc / [X] re-enables
       them through syncDevelopPanelEnabled(). */
    /* An armed replace tool (Replace / Fill / Inpaint) is the same: the loupe is
       the tool's canvas, and every other panel in the dock -- the histogram (its tone
       region slider edits), Transform, Raw and the Edits tree -- is greyed until the
       tool is turned off. The replace panel and the action row (which switches or turns
       off the tool) stay live, and so do the view toggles on the Scopes header, which
       only change how the loupe shows the image. spotActiveChanged re-runs this. */
    const bool replaceArmed = developProperties && developProperties->isSpotActive();
    const bool editsLive = live && !developTransformVisible && !replaceArmed;
    if (developProperties) developProperties->setPanelEnabled(editsLive);
    if (scopesView) {
        scopesView->setEnabled(live);
        scopesView->setScopesEnabled(!replaceArmed);
    }
    if (developActionRow) developActionRow->setEnabled(live);
    /* Transform is a SIBLING of the property panel inside the dock (a pinned strip, not
       part of the tree), so setPanelEnabled does not reach it -- it has to be greyed here
       or a video selection leaves a live crop strip over a dead panel. It is usually
       hidden anyway, but a panel left open from the previous still stays on screen when
       the selection moves to a video.
       Everything in the dock is greyed this way EXCEPT developAlertRows, which must stay
       readable precisely when the rest is disabled -- it says why. */
    if (transformPanel) transformPanel->setEnabled(live && !replaceArmed);
    if (replacePanel) replacePanel->setEnabled(live);       // same reason as Transform
    /* The History panel is part of the Develop tool: it is never shown outside it. Inside
       it, each panel shows only if its Window menu item is ticked -- this runs on every
       selection change, so forcing them visible here undid the user's Window > History
       Panel / Develop Editor Panel choice on the next image. Show History FIRST: showing
       a tabified dock makes it the front tab, so Develop must be shown last (and raised)
       or the group would open on the History tab.
       Outside Develop mode the History action is unticked as the dock hides, so a
       Preview workspace snapshot or the side show/hide bar (which both read the
       actions) never brings it back in Preview. */
    if (historyDock) {
        historyDock->setEnabled(live);
        const bool historyOn = visible && historyDockVisibleAction
                               && historyDockVisibleAction->isChecked();
        historyDock->setVisible(historyOn);
        if (historyDockVisibleAction && G::operationMode != G::OperationMode::Develop)
            historyDockVisibleAction->setChecked(false);
    }
    /* raise() ONLY on an actual hidden -> visible transition. This runs on every file
       selection change in Develop mode (the usable state follows the selection), and an
       unconditional raise would yank Develop to the front tab every time the user
       navigated with History or Presets selected. */
    const bool developOn = visible && developDockVisibleAction
                           && developDockVisibleAction->isChecked();
    const bool wasVisible = developDock->isVisible();
    developDock->setVisible(developOn);
    if (developOn && !wasVisible) developDock->raise();
}

void MW::syncDevelopPanelEnabled()
{
    if (G::isLogger) G::log("MW::syncDevelopPanelEnabled");
    /* The Develop panel is usable only when the user's Develop toggle is on AND we are
       in Develop operation mode. Preview mode is fast, as-shot review, so the panel is
       always greyed there. */
    const bool visible = developAction && developAction->isChecked()
                         && G::operationMode == G::OperationMode::Develop;
    /* Develop operates on decoded still frames, so a video selection greys the controls
       (see the alert rows in updateDevelopSelectionWarning) rather than leaving live-looking
       sliders that silently do nothing -- every render entry and nearly every panel
       method already early-returns on a video / empty path. */
    setDevelopPanelEnabled(visible, !currentIsVideo());
}

void MW::setOperationMode(G::OperationMode mode)
{
/*
    Apply the top-level operation mode (Preview vs Develop) and keep the status-bar dropdown in
    sync. Preview = fast image review (embedded previews + large forward cache); Develop = best-
    quality single-image view/edit. Entering a mode re-targets the image cache: Develop trims the
    forward read-ahead to just the current image (setTargetRange), Preview restores the full
    forward cache. (The raw re-decode on a Develop cache-miss is handled in renderDevelopPreview.)
*/
    if (G::isLogger)
        G::log("MW::setOperationMode", mode == G::OperationMode::Develop ? "Develop" : "Preview");

    /* Develop persists its recipe to the image's XMP sidecar, and the develop preview
       cache folder takes no writes (see Cache/devpreviewcache.h). Refuse the mode rather
       than opening a panel whose every edit would be silently dropped. The D shortcut is
       already greyed by enableSelectionDependentMenus; this covers the other callers. */
    if (mode == G::OperationMode::Develop && isPreviewCacheFolderLoaded()) {
        if (G::popup)
            G::popup->showPopup("Develop is not available here: "
                                + DevPreviewCache::readOnlyReason() + ".", 3000);
        return;
    }

    /* A Browse loupe compare ("\") is put back before either mode change: Develop
       paints its own render, and leaving Develop reloads the cached picture. */
    endBrowseCompare();

    /* autoDevPreviews: Develop needs the builder's one render thread for the image being
       edited, so an auto render in flight gives way now; back in Browse a pass starts
       after the usual pause (the gate reads G::operationMode then, not now). */
    if (mode == G::OperationMode::Develop) interruptAutoDevPreviews("entering Develop");
    else autoDevPreviewNudge("leaving Develop");

    /* LEAVING DEVELOP CANCELS THE ACTIVE TOOL. A tool armed in Develop (spot brush, WB
       dropper, Detail picker, mask tool, Curves sampler, Transform) changes the loupe
       cursor and owns the canvas click; switching to Browse must not leave the blank
       spot cursor or the dropper behind, nor re-arm the tool on the next D. Done before
       the dock hides below: toggleDevelopTransform refuses outside Develop, and the
       Transform session closes through its R path (commit, not discard), so a crop is
       not lost to a workflow switch. */
    if (mode != G::OperationMode::Develop
        && G::operationMode == G::OperationMode::Develop) {
        if (developTransformVisible) toggleDevelopTransform();
        /* Whatever render is still in flight -- the cropped proxy the close above just
           launched, or one an edit or an R a moment ago did -- is the picture Browse
           should open on. Returns at once when nothing is rendering. */
        if (dm) waitForDevelopFrame(dm->currentKey, 1500);
        developEntryDecodePath.clear();
        LayerAssets::Trim();
        layerTriedFor.clear();                  // what that dropped may be read again
        if (developProperties) developProperties->cancelCanvasTools();
        if (imageView) imageView->endKaleido();      // the Effects > Kaleidoscope handles
        if (imageView) imageView->resetToolCursor();
        /* H (hide tool pins) is a Develop-session state: the next session opens with
           the handles showing rather than invisible for a reason long forgotten. */
        if (imageView) imageView->setToolPinsHidden(false);
    }

    /* Only show develop (and its History panel) in Develop Mode. History first, so
       Develop ends up the front tab (see setDevelopPanelEnabled). */
    const bool inDevelop = (mode == G::OperationMode::Develop);
    /* Not shown into a side the show/hide bar holds collapsed (the Develop workspace
       may have been captured that way): the bar brings the panels back with the side. */
    /* Each panel follows its Window menu item, which the Develop workflow layout has
       just set (D applies it before calling here). A route into Develop that applied no
       layout can arrive with both unticked (startup's closeDevelopDock unticks them):
       never open an empty Develop -- tick both. */
    if (inDevelop && G::operationMode != G::OperationMode::Develop
        && developDockVisibleAction && historyDockVisibleAction
        && !developDockVisibleAction->isChecked() && !historyDockVisibleAction->isChecked()) {
        developDockVisibleAction->setChecked(true);
        historyDockVisibleAction->setChecked(true);
    }
    if (!inDevelop || !isDockAreaCollapsed(dockWidgetArea(developDock))) {
        const bool historyOn = inDevelop && historyDockVisibleAction
                               && historyDockVisibleAction->isChecked();
        const bool developOn = inDevelop && developDockVisibleAction
                               && developDockVisibleAction->isChecked();
        if (historyDock) historyDock->setVisible(historyOn);
        developDock->setVisible(developOn);
        if (developOn) developDock->raise();
    }

    /* The mode changes the TAB COUNT of whatever dock area holds Develop / History /
       Presets, so the responsive tab titles must be re-evaluated: three more tabs may no
       longer fit as text (switch to graphics), and three fewer may fit again. Deferred a
       tick so the tab bar has been rebuilt and the docks have their final width. Called
       before the no-change return below so it also covers a re-apply of the current
       mode. */
    scheduleDockTabUpdate();

    /* Save Develop Preset carries a real shortcut (Cmd+Shift+N), so gate it by mode
       here (before the no-change return, so it always tracks the mode) -- a disabled
       QAction's shortcut does not fire, keeping it Develop-only. Copy / Paste Develop
       Settings are keyed from the Develop table (Cmd+Shift+C / V, see
       loadDevelopShortcuts); they are gated here too so their menu items track the
       mode. */
    for (QAction *a : {developSavePresetAction, developCopySettingsAction,
                       developPasteSettingsAction})
        if (a) a->setEnabled(inDevelop);

    /* Pay PMRID's ~1.8 s first-run cost in the background now rather than in the user's
       first "Denoise raw" (see PMRID::WarmUpAsync; once per process). Before the
       no-change return so a launch that restores Develop also warms it. */
    if (inDevelop && dm && !rawRenderFor(dm->currentKey).apple)
        PMRID::WarmUpAsync();

    if (G::operationMode == mode) {                     // no change
        return;
    }
    G::operationMode = mode;
    updateDevelopRenderingHint();     // Preview hides the chip; Develop re-evaluates
    /* Entering Develop with Effects > Kaleidoscope on show: its handles come back. */
    if (mode == G::OperationMode::Develop)
        QTimer::singleShot(0, this, [this]{ syncDevelopKaleidoOverlay(); });

    /* Refresh the status bar for the new mode: it hides the metadata / image cache
       running lights in Develop and shows them in Preview. */
    updateStatusBar();

    /* Develop always shows the developed image, so the picture choice is disabled (and
       reads Developed) while in Develop and restored to the user's Preview-mode choice on
       the way out. G::previewSource itself is untouched by the mode. */
    syncPreviewSourceEnabled();
    /* The Opt+"\" camera-preview latch is a Develop loupe state; it must not outlive the
       mode (a later Develop session would suppress its first renders). */
    clearDevelopCameraPreview();
    updateStatus(true, "", "MW::setOperationMode");     // Preview / Original / Developed

    /* ... and the thumbnails have to follow, because the mode is half of which picture
       they show: the effective source is (Develop ? Developed : G::previewSource). With
       Original chosen, entering Develop must replace the camera thumbs with developed
       ones and leaving must put them back. With Developed chosen the effective source is
       Developed in both modes, so there is nothing to redo -- and skipping it matters,
       since that is the default and this would otherwise re-read every developed
       thumbnail on each D press. */
    if (G::previewSource == G::PreviewSource::Original) refreshDevelopThumbs();

    /* Develop shows a single image, so it always runs in Loupe: force Loupe on entry, and
       refresh the View-menu gating (enableSelectionDependentMenus disables Compare -- and
       its C shortcut -- while in Develop, re-enabling on return to Preview). Loupe (E),
       Grid (G) and Table (T) stay enabled: they are the way back to Preview. */
    if (mode == G::OperationMode::Develop && G::mode != "Loupe")
        loupeDisplay("MW::setOperationMode");
    enableSelectionDependentMenus();

    /* Capture the Preview (embedded) image BEFORE the re-decode below so the Develop
       diagnostics can verify the Develop render (demosaic + edits) actually differs from
       what Preview showed. Small, downscaled copy; the display-vs-Preview check runs in
       updateDevelopScopes. Entering Develop only (leaving it, there is no Develop render
       to verify). */
    QImage prev;
    if (mode == G::OperationMode::Develop && icd && dm && !dm->currentKey.isEmpty()
        && icd->get(dm->currentKey, prev)) {     // one locked lookup
        developVerifyPreviewBaseline = prev.isNull()
            ? QImage()
            : prev.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        developVerifyPreviewBaselinePath = dm->currentKey;
        developVerifyVsPreviewMaxAbs = -1;   // reset until the display populates it
        developVerifyVsPreviewPath.clear();
    }

    /* Paint the cached develop preview NOW, before the re-decode below is even armed.

       Entering Develop re-decodes the current image (~2-3s on a raw), and until that
       lands the loupe keeps showing the PREVIEW-mode render -- the untouched camera
       picture, i.e. exactly what the user's edits changed. A cached preview is the
       developed look and is already on disk, so show it and let the real render replace
       it.

       Routed through loadImageInterim, the SAME path fileSelectionChange uses, rather
       than setDevelopPreview. setDevelopPreview exists for the drag case, where only the
       pixels change and the displayed dimensions are the current image's -- and that is
       exactly wrong here. A cropped preview has a DIFFERENT shape from the uncropped
       Preview-mode image still on screen, so presenting it at that image's display size
       stretched it to fill the frame until the render landed. loadImageInterim fits from
       the pixmap's own bounding rect, so the crop's aspect ratio survives, and it already
       captures and restores zoom/pan across the swap.

       This is a SEPARATE hook from the one in fileSelectionChange. That one fires on an
       image-cache MISS; a mode switch is a cache HIT (the Preview decode is still
       cached), so it never reaches that branch. */
    /* The re-decode below is the image cache's, which the rendering chip does not
       otherwise see: flag it so whatever stands in meanwhile is labelled as provisional
       (MW::updateDevelopRenderingHint). Raw only -- other formats re-decode quickly. */
    if (mode == G::OperationMode::Develop && dm && !currentIsVideo()
        && isFileRaw(dm->currentKey)) {
        developEntryDecodePath = dm->currentKey;
        updateDevelopRenderingHint();
    }
    if (mode == G::OperationMode::Develop && imageView && dm && !currentIsVideo()) {
        const QString fPath = dm->currentKey;
        const QImage cached = devPreview(fPath);
        if (!cached.isNull()) {
            imageView->captureDevelopView(fPath);
            if (imageView->loadImageInterim(fPath, cached)) {
                developInterimIsDevPreview = true;
                updateDevelopRenderingHint();
            }
        }
    }

    /* LEAVING DEVELOP: flush the edits FIRST. The cache reload below asks the decoder for
       the current image, and ImageDecoder::loadDevPreview can only serve it if this
       recipe's devPreview has been written -- flushing after the reload was queued raced
       it, and losing the race decoded the file. (The loupe tier itself is written
       off-thread; the seed below is what spares the current image a decode.) */
    if (developProperties && mode != G::OperationMode::Develop) {
        developProperties->flushAll();
        WorkingImageCache::instance().setPinned(QString());   // no edit session now
        /* Assess: the compare's bases and frames are for the edit session. */
        if (decodeCompare) decodeCompare->stop();
        clearCompareFrames();
        updateDecodeCompareTable();
        /* The devPreviews the session's flushes asked for (startDevPreviewBuild holds
           them while Develop is open). Re-keyed here, so a path edited again after
           its flush builds its latest recipe; one already current is filtered out. */
        if (!devPreviewBuildDeferred.isEmpty()) {
            const QStringList deferred(devPreviewBuildDeferred.cbegin(),
                                       devPreviewBuildDeferred.cend());
            devPreviewBuildDeferred.clear();
            buildDevPreviews(deferred, "flush");
        }
    }

    /* LEAVING DEVELOP: Browse must not wait for a picture it is already showing. The
       retained full-res render of the current image IS its devPreview (the provider
       encodes the same frame), so hand it to the image cache in place of a decode; the
       loupe repaints from it the moment it lands (identical pixels, so nothing visibly
       changes) and the rest of the cache refills behind it. Null when the frame is not
       exactly what Browse would show -- Original chosen, an unedited non-raw, a stale
       recipe, the settle render not landed -- and then the reload decodes as before.
       An unedited raw seeds too: its frame is the default render Browse serves. */
    const bool refreshCurrent = imageCache && dm && !dm->currentKey.isEmpty()
                                && !currentIsVideo();
    const QImage browseSeed = (mode != G::OperationMode::Develop && refreshCurrent)
                                  ? developFrameForBrowse(dm->currentKey)
                                  : QImage();
    const bool seeded = !browseSeed.isNull();

    /* The mode owns the raw/preview decode: Develop decodes RAW sensor data (best
    quality), Preview shows embedded previews (fast). toggleUseRaw() flips G::useRaw,
    syncs the Develop "Edit: Raw / Embedded Preview" selector, and rebuilds the cache --
    which, in Develop, re-targets to just the current image (setTargetRange). Within
    Develop the Edit-source selector can still OVERRIDE to Embedded Preview. If useRaw is
    already correct, just re-target for the mode's read-ahead change -- but NOT on a
    video: there is no loupe to refresh (the central widget is on VideoTab) and the
    ImageCache does not decode videos, so the forced re-decode is pure cost. The next
    still selection re-targets the cache anyway (fileSelectionChange -> setImageCachePosition).
    The useRaw flip itself is NOT skipped: it is a mode-level setting and must track the
    mode so the next still decodes correctly. */
    const bool wantUseRaw = (mode == G::OperationMode::Develop);
    if (G::useRaw != wantUseRaw)
        toggleUseRaw(wantUseRaw ? Tog::on : Tog::off, !seeded);   // flips useRaw + reloads
    else if (refreshCurrent) {
        /* useRaw already matches the target, but the MODE change alone re-selects
           the decode: ImageDecoder::load() branches on (operationMode == Develop &&
           useRaw), so Preview shows the embedded preview while Develop demosaics the
           raw. Re-target read-ahead for the mode, then FORCE the current image to
           re-decode + reload so the loupe reflects the new mode -- without this it
           keeps showing the prior mode's image until the user toggles the Edit-source
           selector (which re-decodes via toggleUseRaw). Matches the toggleUseRaw
           refresh (imageCacheColorManageChange ->
           reloadImageCache -> refreshViewsOnCacheChange -> loupe). */
        emit setImageCachePosition(dm->currentKey, "MW::setOperationMode");   // queued
        if (!seeded) emit imageCacheColorManageChange();
    }
    if (seeded) {
        const QString ext = dm->index(dm->rowFromKey(dm->currentKey), G::TypeColumn)
                                .data().toString().toLower();
        emit imageCacheReloadSeeded(dm->currentKey, browseSeed,
                                    metadata->iccFormats.contains(ext));
    }

    /* Preview greys out the Develop panel; Develop re-enables it. The panel is not kept
    in sync with the selected image while in Preview (fileSelectionChange skips it), so
    on entering Develop point it at the current image before enabling. (Leaving Develop
    flushed the image's edits above, before the cache reload.) */

    if (developProperties) {
        if (mode == G::OperationMode::Develop) {
            const bool selIsVideo = currentIsVideo();
            developProperties->setCurrentImage(selIsVideo || !dm ? QString()
                                                                 : dm->currentKey);
            /* Entering Develop re-decodes the current image (~3s). If it has a "Denoise
               raw" amount, start that decode NOW so its progress shows immediately --
               otherwise it would not fire until the clean decode + settle. Produces the
               clean + PMRID bases in one pass and publishes the clean base (which
               ImageDecoder::load then reuses). No-op without a denoise edit / on Apple. */
            if (!selIsVideo && dm && !dm->currentKey.isEmpty()) {
                /* Gated on the RECIPE (EditParams::denoiseRaw), which falls back to the
                   Auto run preference when the image says nothing. */
                const auto mj = developProperties->stackJob();
                if (mj.global.wantsDenoiseRaw(G::autoRunDenoise) &&
                    !mj.onFloor().hasFloor())           // a baked picture has it in it
                    ensureRawDenoise(dm->currentKey, mj.global,
                                     WorkingImageCache::instance().get(
                                         dm->currentKey, rawRenderFor(dm->currentKey).tag()),
                                     currentImageIso());
            }
        }
        /* Show/hide the multi-image warning for the mode we just entered (the banner is
           only reachable in Develop, but its text is stale until refreshed). */
        updateDevelopSelectionWarning();
    }
    syncDevelopPanelEnabled();

    /* Re-enable (or grey) the Develop menu's mode-local items for the mode just entered.
       It also runs on the menu's aboutToShow, but that is not enough on its own: opening
       the menu in Preview DISABLES those actions, and a disabled QAction::trigger() is a
       no-op -- so the mode-local keys the arbiter dispatches through them (R Transform, Q
       Replace, ...) would stay dead in Develop until the user happened to open the menu
       again. */
    syncDevelopMenuEnabled();

    /* The isCached red-dot indicator is suppressed in Develop Mode (drawn per-paint in
       IconViewDelegate). Repaint the icon views so dots on rows other than the current
       image are added/removed to match the new mode. */
    if (thumbView) thumbView->viewport()->update();
    if (gridView) gridView->viewport()->update();
}

void MW::updateDevelopSelectionWarning()
{
/*
    Refresh the Develop dock's alert rows from the current selection. Every develop edit
    and every Paste Settings applies to the whole selection, so the multi-image row is
    the standing WARNING that the panel is not editing one image. A video is a SHOW
    STOPPER: Develop cannot run on it at all. Conditions STACK, each in its own row.

    It also lands any propagation the sliders have queued: that batch belongs to the
    selection that was live when the edit was made, and it must be written before the
    new selection can claim it (DevelopProperties::flushPropagation).
*/
    if (G::isLogger) G::log("MW::updateDevelopSelectionWarning");
    if (developProperties) developProperties->flushPropagation();
    if (!developAlertRows) return;

    QList<QPair<DevelopAlert, QString>> alerts;

    /*  WARNING, NOT A SHOW STOPPER, for a read-only volume -- a locked SD card, a
        read-only archive mount. Develop runs and the render is real; what fails is the
        sidecar write that would make it outlast the session, and the user may well be
        looking rather than keeping. Said HERE, before they edit, because the alternative
        is Metadata::writeDevelopSidecar declining quietly image after image.

        Asked of the CURRENT IMAGE'S FOLDER, not of the folder last clicked: a Catalog
        result set spans many folders on many volumes, so a per-selection flag would
        describe the wrong one. */
    if (!currentImageFolderIsWritable())
        alerts << qMakePair(AlertWarning,
                            QString("Read-only volume - edits cannot be saved."));

    /* SHOW STOPPER: the panel is greyed for a video (syncDevelopPanelEnabled) and
       nothing can be edited -- Develop does not apply at all. */
    if (currentIsVideo()) {
        alerts << qMakePair(AlertShowStopper, QString("First image selected is a video."));
        /* MIXED selection with the video CURRENT: the stills cannot be edited either,
           because Develop edits the current image and fans the change out from it -- and
           the current image is the video. selectedEditCount is 0 here (MW empties the
           current path for a video), so the count has to come from selectedStillCount or
           the user is told nothing about the stills they have selected. */
        const int stills = developProperties ? developProperties->selectedStillCount() : 0;
        if (stills > 0)
            alerts << qMakePair(AlertWarning,
                                QString::number(stills) +
                                (stills == 1 ? " still image is" : " still images are") +
                                " also selected - make one of them current to develop"
                                " the selection");
    }
    else {
        /* WARNING: Develop works, it just works on more than the visible image. Videos in
           a multi-image selection are not counted: selectedEditCount goes through
           otherSelectedPaths, which skips them (a video has no develop recipe). */
        const int n = developProperties ? developProperties->selectedEditCount() : 0;
        if (n > 1)
            alerts << qMakePair(AlertWarning,
                                QString("Multiple images will have edits applied."));
    }

    /* INFO: the current image's recipe was written by an older Winnow and its settings
       were migrated on load (Develop/developschema.h). Not a problem -- the look is
       kept -- but the user may notice a slider sitting at a different number. */
    developAlertInfoTip.clear();
    if (developProperties && !currentIsVideo()) {
        const QString cur = developProperties->currentPath();
        if (developProperties->migrationNoteFor(cur) > 0) {
            developAlertInfoTip =
                developProperties->migrationSummariesFor(cur).join("\n");
            alerts << qMakePair(AlertInfo,
                                QString("Settings updated for this version of Winnow"
                                        " - <a href=\"changes\">What changed</a>"
                                        " &nbsp; <a href=\"dismiss\">Dismiss</a>"));
        }
    }

    setDevelopAlerts(alerts);
}

void MW::developAlertLink(const QString &link)
{
    if (G::isLogger) G::log("MW::developAlertLink", link);
    if (!developProperties) return;
    if (link == "changes") developProperties->versionsHelp();
    else if (link == "dismiss") {
        developProperties->dismissMigrationNote(developProperties->currentPath());
        updateDevelopSelectionWarning();
    }
}

void MW::setDevelopAlerts(const QList<QPair<DevelopAlert, QString>> &alerts)
{
/*
    Fill the alert rows below the Develop action row: one row per alert, colored text on
    the panel background (no fill -- the panel stays one surface). RED = show stopper
    (Develop cannot run on this selection), AMBER = warning (it runs, but on more than the
    visible image), plain text = info (news, e.g. settings migrated on load; it may carry
    links, routed to developAlertLink). Show stoppers are sorted to the top, so severity
    reads from position as well as color. An empty list hides the whole block.

    Rows are pooled: labels are reused and the surplus hidden, so a selection change does
    not churn widgets. The color therefore has to be re-applied to every reused row -- a
    row that carried a show stopper last time may carry a warning now.
*/
    if (!developAlertRows || !developAlertRowsLayout) return;
    if (alerts.isEmpty()) {
        developAlertRows->setVisible(false);
        return;
    }

    /* Most severe first (stable, so same-severity rows keep the caller's order). */
    QList<QPair<DevelopAlert, QString>> ordered = alerts;
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const QPair<DevelopAlert, QString> &a,
                        const QPair<DevelopAlert, QString> &b){ return a.first > b.first; });

    for (int i = 0; i < ordered.count(); ++i) {
        QLabel *row = nullptr;
        if (i < developAlertLabels.count()) {
            row = developAlertLabels.at(i);
        }
        else {
            row = new QLabel(developAlertRows);
            row->setTextFormat(Qt::RichText);       // an alert may show an icon inline
            row->setAlignment(Qt::AlignCenter);
            row->setWordWrap(true);
            /* Links ("What changed", "Dismiss") are handled here, never opened as URLs. */
            row->setOpenExternalLinks(false);
            connect(row, &QLabel::linkActivated, this, &MW::developAlertLink);
            developAlertRowsLayout->addWidget(row);
            developAlertLabels << row;
        }
        // red = show stopper, amber = warning, plain panel text = info
        const DevelopAlert sev = ordered.at(i).first;
        const QString rowColor = sev == AlertShowStopper ? G::alertShowStopperColor.name()
                             : sev == AlertWarning     ? G::alertWarningColor.name()
                                                       : G::textColor.name();
        row->setStyleSheet("QLabel { color: " + rowColor + "; font-weight: " +
                           (sev == AlertInfo ? "normal" : "bold") +
                           "; background: transparent; }");
        row->setToolTip(sev == AlertInfo ? developAlertInfoTip : QString());
        row->setText(ordered.at(i).second);
        row->setVisible(true);
    }
    for (int i = ordered.count(); i < developAlertLabels.count(); ++i)
        developAlertLabels.at(i)->setVisible(false);

    developAlertRows->setVisible(true);
}

void MW::developDockVisibilityChange()
{
    if (G::isLogger) G::log("MW::developDockVisibilityChange");
    /* Keep the mask overlay confined to Develop: drop it when the dock is hidden or tabbed away,
       re-assert the active tool's overlay when it returns. */
    if (!imageView || !developProperties) return;
    if (developDock->isVisible()) {
        /* A TABIFIED dock keeps isVisible() == true even when a sibling tab is selected
           (that is why isSelectedDockTab asks the layout's tab state instead). So an
           unconditional raise() here yanked Develop straight back to the front the
           instant the user clicked a sibling tab -- clicking the History tab appeared to
           do nothing. Only raise when Develop really is the front tab, where raise() is
           a no-op anyway; the paths that SHOW the dock raise it explicitly. */
        if (isSelectedDockTab(developDock)) developDock->raise();
        developDockVisibleAction->setChecked(true);
        developProperties->refreshMaskEdit();
    }
    else {
        imageView->endMaskEdit();
    }

    /* Same invariant for the crop tool: a visible Transform panel means crop is active. When the
       dock hides the panel goes with it, so commit + end the crop; when it returns with the panel
       showing, re-activate it. */
    if (transformPanel) {
        if (developDock->isVisible() && developTransformVisible) {
            if (!developCropEditing) enterDevelopCrop();
        }
        else if (developCropEditing) exitDevelopCrop();
    }
}

void MW::historyDockVisibilityChange()
{
    if (G::isLogger) G::log("MW::historyDockVisibilityChange");
    /* createDocks runs BEFORE createActions, so the action can still be null here. */
    if (!historyDock || !developProperties) return;
    if (historyDock->isVisible()) {
        if (historyDockVisibleAction) historyDockVisibleAction->setChecked(true);
    }
    else {
        /* Tabbed away or hidden mid-hover: never leave the loupe showing a previewed
           history state or preset the user can no longer see the row for. Both lists
           live in this one dock now, so both previews end here. */
        developProperties->endHistoryPreview();
        developProperties->endPresetPreview();
    }
    updateDevelopPresetBtn();
}

void MW::updateDevelopPresetBtn()
{
    if (!developPresetBtn) return;
    /* The button is "on" when a click on it would be a no-op: the panel is the front tab
       AND its Presets section is already open. */
    developPresetBtn->setActive(historyDock && historyDock->isVisible()
                                && isSelectedDockTab(historyDock)
                                && historyPanel && historyPanel->presetsExpanded());
}

void MW::createDocks()
{
    if (G::isLogger) G::log("MW::createDocks");
    createFolderDock();
    StartupTrace::Mark("  docks: createFolderDock");
    createFavDock();
    StartupTrace::Mark("  docks: createFavDock");
    createFilterDock();
    StartupTrace::Mark("  docks: createFilterDock");
    createCatalogDock();
    StartupTrace::Mark("  docks: createCatalogDock");
    createKeywordsDock();
    StartupTrace::Mark("  docks: createKeywordsDock");
    createCollectionsDock();        // after createFilterDock: it listens to filterPanel
    StartupTrace::Mark("  docks: createCollectionsDock");
    createQueriesDock();            // after createCollectionsDock: shares its store wiring
    StartupTrace::Mark("  docks: createQueriesDock");
    createPlacesDock();             // after createFilterDock: its category is Filters'
    StartupTrace::Mark("  docks: createPlacesDock");
    if (G::useInfoView) createMetadataDock();
    StartupTrace::Mark("  docks: createMetadataDock");
    createThumbDock();
    StartupTrace::Mark("  docks: createThumbDock");
    createEmbelDock();
    StartupTrace::Mark("  docks: createEmbelDock");
    StartupWindow::Step("Building the Develop panels");
    createDevelopDock();
    StartupTrace::Mark("  docks: createDevelopDock");
    createHistoryDock();   // after Develop: it binds to developProperties
    StartupTrace::Mark("  docks: createHistoryDock");
    createModuleDock();
    StartupTrace::Mark("  docks: createModuleDock");
    createTitleModeBar();
    StartupTrace::Mark("  docks: createTitleModeBar");

    // connect(this, &MW::tabifiedDockWidgetActivated, this, &MW::embelDockActivated);

    addDockWidget(Qt::LeftDockWidgetArea, folderDock);
    addDockWidget(Qt::LeftDockWidgetArea, favDock);
    addDockWidget(Qt::LeftDockWidgetArea, filterDock);
    if (catalogDock) addDockWidget(Qt::LeftDockWidgetArea, catalogDock);
    if (keywordsDock) addDockWidget(Qt::LeftDockWidgetArea, keywordsDock);
    if (collectionsDock) addDockWidget(Qt::LeftDockWidgetArea, collectionsDock);
    if (queriesDock) addDockWidget(Qt::LeftDockWidgetArea, queriesDock);
    if (placesDock) addDockWidget(Qt::LeftDockWidgetArea, placesDock);
    if (G::useInfoView) addDockWidget(Qt::LeftDockWidgetArea, metadataDock);
    addDockWidget(Qt::LeftDockWidgetArea, thumbDock);
    if (!hideEmbellish) addDockWidget(Qt::RightDockWidgetArea, embelDock);
    addDockWidget(Qt::RightDockWidgetArea, developDock);
    addDockWidget(Qt::RightDockWidgetArea, historyDock);
    addDockWidget(Qt::TopDockWidgetArea, moduleDock);

    /* The rim strips that collapse each side. After the panels, so createShowHideBars'
       addDockWidget lands them outboard; placeShowHideBars pins that down properly once
       a layout has been restored or built. */
    createShowHideBars();

    MW::setTabPosition(Qt::LeftDockWidgetArea, QTabWidget::North);
    MW::setTabPosition(Qt::RightDockWidgetArea, QTabWidget::North);
    MW::tabifyDockWidget(folderDock, favDock);
    MW::tabifyDockWidget(favDock, filterDock);
    /* Catalog sits beside Filters: both answer "which images?", one over what is
       loaded and one over everything indexed. */
    /* The Catalog tab exists only when it is a separate dock; with the Filter dock its
       place in the group is taken by the Filter panel's Catalog scope. */
    if (catalogDock) MW::tabifyDockWidget(filterDock, catalogDock);
    if (keywordsDock) MW::tabifyDockWidget(filterDock, keywordsDock);
    /*  Collections beside Bookmarks: both are places to go in the Library, and the
        Library is what they open. */
    if (collectionsDock) MW::tabifyDockWidget(favDock, collectionsDock);
    if (queriesDock) MW::tabifyDockWidget(collectionsDock, queriesDock);
    if (placesDock) MW::tabifyDockWidget(queriesDock, placesDock);
    if (G::useInfoView)
        MW::tabifyDockWidget(catalogDock ? catalogDock : filterDock, metadataDock);
    /* Do NOT tabify the LEFT-area metadataDock with the RIGHT-area embelDock: that cross-area
       tabify drags embel (and the develop dock tabbed onto it below) into the LEFT group, so
       every dock ends up crammed in one left tab group. There the raised develop tab can't get
       its content width against the squeezed central widget and the dock layout oscillates
       (tab-bar flicker). embel + develop tab together on the RIGHT via the line below. This
       default normally only shows when no saved WindowState is restored. */
    if (!hideEmbellish) MW::tabifyDockWidget(embelDock, developDock);
    /* History joins the same RIGHT group, immediately after Develop -- the two are one
       tool and are shown/hidden together (see setHistoryDockVisibility). */
    MW::tabifyDockWidget(developDock, historyDock);

    // Re-evaluate responsive dock tab titles when a dock is dragged between
    // docks/areas or floated: dragging into a tab group changes the tab count
    // without a reliable resize/show on the surviving docks.
    for (DockWidget *d : {folderDock, favDock, filterDock, catalogDock, keywordsDock,
                          collectionsDock, queriesDock, placesDock, metadataDock,
                          embelDock,
                          developDock, historyDock}) {
        if (!d) continue;       // catalogDock is null with G::useFilterPanel
        connect(d, &QDockWidget::dockLocationChanged, this, &MW::scheduleDockTabUpdate);
        connect(d, &QDockWidget::topLevelChanged, this, &MW::scheduleDockTabUpdate);
        /*  "after ... panel moving" -- the gesture the probe has to bracket.  Both are
            SETTLED marks: the drop is not the end of the layout, the redistribution over
            the next turn is (see Utilities/panelprobe.h). */
        connect(d, &QDockWidget::dockLocationChanged, this,
                [d](Qt::DockWidgetArea area) {
                    if (!G::isPanelProbe) return;
                    PanelProbe::Instance().MarkSettled(
                        d->objectName() + " dropped in area " + QString::number(area));
                });
        connect(d, &QDockWidget::topLevelChanged, this, [d](bool floating) {
            if (!G::isPanelProbe) return;
            PanelProbe::Instance().MarkSettled(
                d->objectName() + (floating ? " floated" : " re-docked"));
        });
        /* WORK IN PROGRESS - DISABLED.
           Intended: a dock dropped into an existing tab group lands last (rightmost),
           not at the drop position. Disabled because it broke dock-tab selection
           (see MW::moveDroppedDockLast). Re-enable once fixed. */
        // connect(d, &QDockWidget::dockLocationChanged, this, &MW::moveDroppedDockLast);
    }

    // Solo mode enforcement: when a dock is expanded and its area is in solo
    // mode, collapse the other docks in the same area.
    auto wireSolo = [this](DockWidget *d) {
        if (!d) return;
        connect(d, &DockWidget::collapsedChanged, this, [this, d](bool collapsed) {
            if (!collapsed) enforceDockSoloMode(d);
        });
    };
    wireSolo(folderDock);
    wireSolo(favDock);
    wireSolo(filterDock);
    wireSolo(catalogDock);
    wireSolo(keywordsDock);
    wireSolo(collectionsDock);
    wireSolo(queriesDock);
    wireSolo(placesDock);
    if (G::useInfoView) wireSolo(metadataDock);
    wireSolo(thumbDock);
    wireSolo(embelDock);
    wireSolo(developDock);
    wireSolo(historyDock);
}

void MW::createMessageView()
{
    if (G::isLogger) G::log("MW::createMessageView");
    messageView = new QWidget;
    msg.setupUi(messageView);
}

void MW::createPreferences()
{
    if (G::isLogger) G::log("MW::createPreferences");
    pref = new Preferences(this);
}

void MW::createStressTest()
{
    if (G::isLogger) G::log("MW::createPreferences");
    stressTest = new StressTest(this, dm, bookmarks, fsTree);
    connect(stressTest, &StressTest::next, sel, &Selection::next);
    connect(stressTest, &StressTest::prev, sel, &Selection::prev);
    connect(stressTest, &StressTest::selectFolder, fsTree, &FSTree::select);
    connect(stressTest, &StressTest::selectBookmark, bookmarks, &BookMarks::select);

}

