#include "Main/mainwindow.h"
#include "Cache/cachedb.h"
#include "Cache/mountsnapshot.h"
#include "Utilities/volumemonitor.h"
#include "Utilities/panelprobe.h"
#include "Utilities/versionkey.h"

void MW::setCentralMessage(QString message)
{
    IngestProbe::Scope _ip("MW::setCentralMessage");
    QString fun = "MW::setCentralMessage";
    if (G::isLogger) G::log(fun, message);
    centralLayout->setCurrentIndex(MessageTab);
    msg.msgLabel->setText(message);
    if (loadCurtainUp && centralCurtain) {
        centralCurtain->setMessage(message);
        centralCurtain->repaint();
        mirrorLoadMessageToStatus(message);
        return;
    }
    centralLayout->currentWidget()->repaint();
}

void MW::mirrorLoadMessageToStatus(const QString &message)
{
/*
    While the load cover is up the status bar says what the cover says, on one line --
    not "Pos: 241 of 155098" for a set that is still being loaded, sorted and filtered.
    MW::updateStatus defers to this for as long as the cover is up; lowerLoadCurtain
    puts the ordinary status back.
*/
    if (!statusLabel) return;
    QString line = message.simplified();
    line.replace("Press \"Esc\" to stop.", "");
    statusLabel->setText("  " + line.trimmed());
    statusLabel->repaint();
}

void MW::setCentralProgressMessage(QString message)
{
/*
    Report a load stage in the central widget, but only while the message pane is what
    the user is looking at.

    THE LOAD IS NOT OVER WHEN THE IMAGES ARE COUNTED IN. After the last row is inserted
    there is still the folder collation, the proxy sort, and the filter build -- seconds
    of it on a catalog scope of tens of thousands of rows -- and until now the central
    widget sat on "n of n images loading..." for all of it, which reads as a hang. Each
    of those stages says what it is doing through here.

    IT MUST NOT STEAL THE VIEW BACK. The image cache switches the central widget to the
    loupe the moment the first image is cached (MW::refreshViewsOnCacheChange), and that
    can happen while the filters are still being built. setCentralMessage would put the
    message pane back over the picture the user is finally looking at, so a stage that
    reports itself after the switch is silently dropped instead.
*/
    if (G::isLogger) G::log("MW::setCentralProgressMessage", message);
    /*  Behind the load curtain the picture is not what the user is looking at yet, so
        the stage is reported on the curtain, which is. */
    if (loadCurtainUp && centralCurtain) {
        centralCurtain->setMessage(message);
        centralCurtain->repaint();
        mirrorLoadMessageToStatus(message);
        return;
    }
    if (centralLayout->currentIndex() != MessageTab) return;
    /*  NOTHING LOADED, NOTHING TO NARRATE. A stage that follows the load (they all open
        with loadedMsg) has no images to build filters or load for when the folder is
        empty, and the last stage to arrive stuck: "0 images loaded. Building filters:
        updating the panel ..." on a restart into an empty folder, because a recount's
        applyOps reports that stage and no finishedBuildFilters follows to replace it.
        Say what is true instead. */
    if (dm->rowCount() == 0 && message.startsWith(loadedMsg())) {
        showCentralMessageIfNoImages();
        return;
    }
    setCentralMessage(message);
}

QString MW::loadedMsg() const
{
    return QString::number(dm->rowCount()) + " images loaded.\n\n";
}

bool MW::showCentralMessageIfNoImages()
{
/*
    Reinstate the central message when there is nothing to show.

    The view keys (E / G / T) are also the Source workspace keys, so they work with no
    folder loaded -- that is the only way back out of the Develop layout when the user
    presses D before selecting a folder (see MW::enableSelectionDependentMenus).  Each
    view switch points centralLayout at its own tab though, which would replace the
    "select a folder" message with an empty view, so the message is put back here.
    Returns true when a message was shown.
*/
    if (G::isLogger) G::log("MW::showCentralMessageIfNoImages");
    if (dm->sf->rowCount() > 0) return false;
    /*  A LOAD IS UNDER WAY: its cover is the message, and the model is empty only
        because it has not been filled yet. The Browse layout switch on the way into the
        Library came here and put "Select from the Source or Bookmarks panels." in the
        middle of "Loading the library." (timeline probe). */
    if (loadCurtainUp) return true;

    /* Same wording as MW::nullFiltration, which reports the empty cases when the
       filtration changes. */
    QString text;
    if (dm->folderList.count() == 0)
        text = "Select from the Source or Bookmarks panels.";
    else if (dm->rowCount())
        text = "No images in filter result.";
    else if (dm->folderList.count() == 1)
        text = "There are no images in the folder.";
    else
        text = "There are no images in the folders.";

    setCentralMessage(text);
    return true;
}

/**********************************************************************************************
 * HIDE/SHOW UI ELEMENTS
*/

void MW::setThumbDockFloatFeatures(bool isFloat)
{
    if (G::isLogger) G::log("MW::setThumbDockFloatFeatures", "isFloat = " + QString::number(isFloat));
    qDebug() << "MW::setThumbDockFloatFeatures" << "isFloat =" << isFloat;
    if (isFloat) {
        // thumbDock->restore();
        thumbView->setMaximumHeight(100000);
        thumbDock->setFeatures(QDockWidget::DockWidgetClosable |
                               QDockWidget::DockWidgetMovable  |
                               QDockWidget::DockWidgetFloatable);
        thumbView->setWrapping(true);
        thumbView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        thumbView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        #ifdef Q_OS_WIN
        Win::setTitleBarColor(thumbDock->winId(), G::backgroundColor);
        #endif
    }
    else {
    }
}

void MW:: setThumbDockHeight()
{
/*
    Helper slot to call setThumbDockFeatures when the dockWidgetArea is not known, which is
    the case when signalling from another class like thumbView after thumbnails have been
    resized.
*/
    if (G::isLogger) G::log("MW::setThumbDockHeight");
    setThumbDockFeatures(dockWidgetArea(thumbDock));
}

void MW::setThumbDockFeatures(Qt::DockWidgetArea area)
{
/*
    When the thumbDock is moved or when the thumbnails have been resized set the
    thumbDock features accordingly, based on settings in preferences for wrapping
    and titlebar visibility.

    Note that a floating thumbDock does not trigger this slot. The float
    condition is handled by setThumbDockFloatFeatures.

    Also note that the gridView is located in the central widget so this function only
    applies to thumbView (the docked version of IconView).

*/
    if (G::isLogger) G::log("MW::setThumbDockFeatures");
    if (thumbDock->isFloating()) return;
    thumbView->setMaximumHeight(100000);

    /* Check if the thumbDock is docked top or bottom. If so, set the titlebar to vertical and
    the thumbDock to accomodate the height of the thumbs. Set horizontal scrollbar on all the
    time (to simplify resizing dock and thumbs). The vertical scrollbar depends on whether
    wrapping is checked in preferences.
    */
    if (area == Qt::BottomDockWidgetArea || area == Qt::TopDockWidgetArea) {
        thumbDock->setFeatures(QDockWidget::DockWidgetClosable |
                               QDockWidget::DockWidgetMovable  |
                               QDockWidget::DockWidgetFloatable |
                               QDockWidget::DockWidgetVerticalTitleBar);
        thumbView->setWrapping(false);

        // if thumbDock area changed then set dock height to cell size

        // get max icon height
        int max = G::maxIconSize;

        // max and min cell heights (icon plus padding + name text)
        int maxHt = thumbView->iconViewDelegate->getCellSize(QSize(max, max)).height();
        int minHt = thumbView->iconViewDelegate->getCellSize(QSize(ICON_MIN, ICON_MIN)).height();
        // plus the scroll bar + 2 to make sure no vertical scroll bar is required
        maxHt += G::scrollBarThickness /*+ 2*/;
        minHt += G::scrollBarThickness;

        if (maxHt <= minHt) maxHt = G::maxIconSize;

        // new cell height
        int cellHt = thumbView->iconViewDelegate->getCellHeightFromThumbHeight(thumbView->iconHeight);

        //  new dock height based on new cell size
        int newThumbDockHeight = cellHt + G::scrollBarThickness;
        if (newThumbDockHeight > maxHt) newThumbDockHeight = maxHt;
        // the dock's FrameLineBox (DockWidget::setWidget) insets the view top and bottom
        const QMargins frameInset = thumbDock->widget()->contentsMargins();
        newThumbDockHeight += frameInset.top() + frameInset.bottom();

        thumbView->setMaximumHeight(maxHt);
        thumbView->setMinimumHeight(minHt);

        thumbView->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        thumbView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        /*  THE ONE PLACE THAT DECIDES THE THUMB STRIP HEIGHT.  Recorded as a request
            rather than a result, because resizeDocks is a request: QDockAreaLayout may
            refuse it outright when the area has no room, and the probe's settled snapshot
            on the next turn is what says whether it took.  See Utilities/panelprobe.h. */
        if (G::isPanelProbe) {
            PanelProbe &probe = PanelProbe::Instance();
            probe.NoteConstraint("thumbView", "setMin/MaximumHeight", minHt, maxHt);
            probe.NoteThumbFit(cellHt, thumbView->viewport()->height(), thumbDock->height(),
                               minHt, maxHt, "setThumbDockFeatures before resizeDocks");
            probe.NoteRequest("ThumbDock", "resizeDocks vertical", newThumbDockHeight);
        }
        resizeDocks({thumbDock}, {newThumbDockHeight}, Qt::Vertical);
        // a request, not a result: check it held (MW::QueueFilmstripFitCheck)
        QueueFilmstripFitCheck();
        /*
        qDebug()
             << "MW::setThumbDockFeatures  dock area =" << area
             << "thumbView Ht =" << thumbView->height()
             << "maxHt ="  << maxHt << "minHt =" << minHt
             << "G::maxIconSize =" << G::maxIconSize
             << "newThumbDockHeight" << newThumbDockHeight
             << "scrollBarHeight =" << G::scrollBarThickness;
//        */
    }

    /* Must be docked left or right or is floating.  Turn horizontal scrollbars off.  Turn
       wrapping on.
    */
    else {
        thumbDock->setFeatures(QDockWidget::DockWidgetClosable |
                               QDockWidget::DockWidgetMovable  |
                               QDockWidget::DockWidgetFloatable);
        thumbView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        thumbView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        thumbView->setWrapping(true);
    }
}

void MW::setRatingBadgeVisibility() {
    if (G::isLogger) G::log("MW::setRatingBadgeVisibility");
    isRatingBadgeVisible = ratingBadgeVisibleAction->isChecked();
    thumbView->refreshIcons("MW::setRatingBadgeVisibility");
    gridView->refreshIcons("MW::setRatingBadgeVisibility");
    updateClassification();
}

void MW::setIconNumberVisibility() {
    if (G::isLogger) G::log("MW::setIconNumberVisibility");
    isIconNumberVisible = iconNumberVisibleAction->isChecked();
    thumbView->refreshIcons("MW::setIconNumberVisibility");
    gridView->refreshIcons("MW::setIconNumberVisibility");
}

void MW::revealInfoOverlayOnce()
{
/*
    ImageView creates the info overlay HIDDEN, so an OS permission prompt at startup is
    not overlaid with it; it is revealed, per View > Show Info Overlay, the first time an
    image reaches the loupe. Called after EVERY successful loupe load. It used to live
    only in refreshViewsOnCacheChange -- the cache-MISS path -- so a first image that was
    already cached never revealed it, and the overlay stayed hidden with the menu item
    checked until 'I' was pressed twice.
*/
    if (!isFirstImageSelected) return;
    isFirstImageSelected = false;
    setShootingInfoVisibility();
}

void MW::setShootingInfoVisibility() {
    if (G::isLogger) G::log("MW::setShootingInfoVisibility");
    imageView->infoOverlay->setVisible(infoVisibleAction->isChecked());
}

void MW::setFolderDockVisibility()
{
    if (G::isLogger) G::log("MW::setFolderDockVisibility");
    folderDock->setVisible(folderDockVisibleAction->isChecked());
}

void MW::setFavDockVisibility()
{
    if (G::isLogger) G::log("MW::setFavDockVisibility");
    favDock->setVisible(favDockVisibleAction->isChecked());
}

void MW::setFilterDockVisibility()
{
    if (G::isLogger) G::log("MW::setFilterDockVisibility");
    filterDock->setVisible(filterDockVisibleAction->isChecked());
}

void MW::setCatalogDockVisibility()
{
    if (G::isLogger) G::log("MW::setCatalogDockVisibility");
    /* No separate dock in Filter mode -- the Catalog is a scope of the Filter panel. */
    if (!catalogDock) return;
    catalogDock->setVisible(catalogDockVisibleAction->isChecked());
}

void MW::setKeywordsDockVisibility()
{
    if (G::isLogger) G::log("MW::setKeywordsDockVisibility");
    if (!keywordsDock) return;
    keywordsDock->setVisible(keywordsDockVisibleAction->isChecked());
    /*  THE ROUTE THAT USED TO MISS. A dock restored VISIBLE from settings never goes
        through showKeywordsDock -- the user did not choose it this session, the saved
        state did -- so nothing loaded the vocabulary and the panel came up empty. */
    if (keywordsDockVisibleAction->isChecked()) {
        ensureKeywordVocabLoaded(/*withCounts*/ false);
        scheduleKeywordCountsRefresh();     // coalesced: see the function
    }
}

void MW::setCollectionsDockVisibility()
{
    if (G::isLogger) G::log("MW::setCollectionsDockVisibility");
    if (!collectionsDock) return;
    collectionsDock->setVisible(collectionsDockVisibleAction->isChecked());
}

void MW::setModuleDockVisibility()
{
    if (G::isLogger) G::log("MW::setModuleDockVisibility");
    if (!moduleDock || !moduleDockVisibleAction) return;
    /*  A top area the show/hide bar is holding collapsed stays collapsed: the bar owns
        that, and re-showing the dock here would undo its click (isDockAreaCollapsed). */
    if (isDockAreaCollapsed(Qt::TopDockWidgetArea)) return;
    moduleDock->setVisible(moduleDockVisibleAction->isChecked());
}

void MW::setMetadataDockVisibility()
{
    if (G::isLogger) G::log("MW::setMetadataDockVisibility");
    if (G::useInfoView) metadataDock->setVisible(metadataDockVisibleAction->isChecked());
}

void MW::setEmbelDockVisibility()
{
    if (G::isLogger) G::log("MW::setEmbelDockVisibility");
    embelDock->setVisible(embelDockVisibleAction->isChecked());
}

void MW::setDevelopDockVisibility()
{
    if (G::isLogger) G::log("MW::setDevelopDockVisibility");
    const bool on = developDockVisibleAction->isChecked();
    /* History has its own Window menu item and its own workspace flag, so it is NOT
       forced to follow Develop (that coupling made the History item impossible to turn
       off). It is shown here, ahead of Develop, only so Develop rather than History ends
       up the front tab of the group; setHistoryDockVisibility applies it either way. */
    if (historyDock && historyDockVisibleAction && historyDockVisibleAction->isChecked())
        historyDock->setVisible(true);
    developDock->setVisible(on);
    if (on) developDock->raise();
}

void MW::setHistoryDockVisibility()
{
    if (G::isLogger) G::log("MW::setHistoryDockVisibility");
    if (!historyDock || !historyDockVisibleAction) return;
    historyDock->setVisible(historyDockVisibleAction->isChecked());
}


void MW::setMetadataDockFixedSize()
{
    if (!G::useInfoView) return;
    if (G::isLogger) G::log("MW::setMetadataDockFixedSize");
    if (metadataFixedSizeAction->isChecked()) {
        qDebug() << "variable size";
        metadataDock->setMinimumSize(200, 125);
        metadataDock->setMaximumSize(999999, 999999);
    }
    else {
        qDebug() << "fixed size";
        metadataDock->setFixedSize(metadataDock->size());
    }
}

void MW::setThumbDockVisibity()
{
    if (G::isLogger) G::log("MW::setThumbDockVisibity");
    /* The bottom show/hide bar outranks the action here: while it has the area
       collapsed the thumbnails stay down, or every caller of this (a workspace change,
       a view-mode change) would silently undo the bar's click. Clicking the bar again
       re-shows whatever the action then says. */
    if (!isDockAreaCollapsed(Qt::BottomDockWidgetArea))
        thumbDock->setVisible(thumbDockVisibleAction->isChecked());
    sel->setCurrentRow(dm->currentSfRow);
}

void MW::focusOnDock(DockWidget *dockWidget)
{
    if (G::isLogger) G::log("MW::focusOnDock", dockWidget->objectName());
    dockWidget->raise();
    dockWidget->setVisible(true);
}

void MW::closeThumbDock()
{
    thumbDock->setVisible(false);
    thumbDockVisibleAction->setChecked(false);
}

void MW::closeEmbelDock()
{
    embelDock->setVisible(false);
    embelDockVisibleAction->setChecked(false);
}
void MW::closeDevelopDock()
{
    developDock->setVisible(false);
    developDockVisibleAction->setChecked(false);
    closeHistoryDock();             // the two are one tool
}
void MW::closeHistoryDock()
{
    if (!historyDock || !historyDockVisibleAction) return;
    historyDock->setVisible(false);
    historyDockVisibleAction->setChecked(false);
}
void MW::updateExposureSubtitle(int row)
{
    if (!historyTitleBar) return;
    QStringList parts;
    if (row >= 0 && row < dm->sf->rowCount()) {
        /* Same text as the Metadata panel's rows, except a whole f-number drops the ".0"
           (f/8, f/5.6). Missing values are left out rather than shown blank. */
        QString f = InfoView::apertureText(dm->sf->index(row, G::ApertureColumn).data());
        if (f.endsWith(".0")) f.chop(2);
        const QString t = InfoView::shutterText(dm->sf->index(row, G::ShutterspeedColumn).data());
        const QString iso = InfoView::isoText(dm->sf->index(row, G::ISOColumn).data());
        if (!f.isEmpty()) parts << f;
        if (!t.isEmpty()) parts << t;
        if (!iso.isEmpty()) parts << "ISO " + iso;
    }
    historyTitleBar->setSubtitle(parts.join(", "));
}
void MW::closeFolderDock()
{
    folderDock->setVisible(false);
    folderDockVisibleAction->setChecked(false);
}
void MW::closeFavDock()
{
    favDock->setVisible(false);
    favDockVisibleAction->setChecked(false);
}
void MW::closeFilterDock()
{
    filterDock->setVisible(false);
    filterDockVisibleAction->setChecked(false);
}
void MW::closeCatalogDock()
{
    if (!catalogDock) return;
    catalogDock->setVisible(false);
    catalogDockVisibleAction->setChecked(false);
}
void MW::closeKeywordsDock()
{
    if (!keywordsDock) return;
    keywordsDock->setVisible(false);
    keywordsDockVisibleAction->setChecked(false);
}

void MW::closeMetadataDock()
{
    metadataDock->setVisible(false);
    metadataDockVisibleAction->setChecked(false);
}

void MW::showFolderDock()
{
    if (G::isLogger) G::log("MW::toggleFolderDockVisibility");
    qDebug() << "MW::toggleFolderDockVisibility";
    if (G::isInitializing) return;
    QDockWidget *dock = folderDock;
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        folderDock->raise();
        folderDockVisibleAction->setChecked(true);
        break;
    case SetVisible:
        folderDock->setVisible(true);
        folderDock->raise();
        folderDockVisibleAction->setChecked(true);
    }
}

void MW::showFavDock() {
    if (G::isLogger) G::log("MW::toggleFavDockVisibility");
    if (G::isInitializing) return;
    qDebug() << "MW::toggleFavDockVisibility";
    QDockWidget *dock = favDock;
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        favDock->raise();
        favDockVisibleAction->setChecked(true);
        break;
    case SetVisible:
        favDock->setVisible(true);
        favDock->raise();
        favDockVisibleAction->setChecked(true);
    }
}

/*  Push the Library into LibTree: its folders, their counts, and which are offline.

    The folders are a GROUP BY over every catalogued image, and whether an anchor's volume
    is mounted is a stat that can stall on a dead network mount -- so both are read OFF
    THE GUI THREAD. One read at a time: a burst of catalog commits during a folder load
    asks for this once per commit, and they would all return the same answer, so a
    request that arrives while one is in flight just asks for one more pass afterwards.
*/
void MW::updateLibraryTree()
{
    if (G::isLogger) G::log("MW::updateLibraryTree");
    const qint64 n = Catalog::instance().isAvailable()
                         ? static_cast<qint64>(Catalog::instance().count())
                         : -1;

    if (libTree) {
        if (n < 0) libTree->setSources({}, -1);
        else if (libraryTreePending) libraryTreeAgain = true;
        else {
            libraryTreePending = true;
            QStringList anchors;
            for (const CatalogScopeEntry &e : catalogScopeEffective(true)) anchors << e.path;
            QPointer<MW> self(this);
            QThreadPool::globalInstance()->start([self, anchors] {
                LibrarySource src;
                src.anchors = anchors;
                src.folderCounts = Catalog::instance().liveFolderCounts();
                /*  OFFLINE MEANS ITS VOLUME IS NOT MOUNTED -- the mount table's answer,
                    the same one Catalog::availabilityOf gives the rows. This was
                    QFileInfo::exists, which also called a folder deleted from the boot
                    volume "offline", and which on a dead network mount is a stat that can
                    hang. */
                const MountSnapshot mounts = MountSnapshot::take();
                for (const QString &a : anchors)
                    if (!mounts.isPathMounted(a)) src.offlineAnchors << a;
                /*  THE TOTAL IS THE SUM OF WHAT IS SHOWN, so the Library row adds up to
                    its folders. Catalog::count() includes demoted rows, which the tree
                    deliberately leaves out. */
                qint64 total = 0;
                for (int c : src.folderCounts) total += c;
                if (!self) return;
                QMetaObject::invokeMethod(self, [self, src, total] {
                    if (!self || !self->libTree) return;
                    self->libraryTreePending = false;
                    self->libTree->setSources({src}, total);
                    /*  While part of the Library is on a drive that is not plugged in,
                        poll the mount table too: a share or a mount point outside the
                        folders VolumeMonitor watches sends no event when it returns. */
                    if (self->volumeMonitor)
                        self->volumeMonitor->setPolling(!src.offlineAnchors.isEmpty());
                    // the Library-mode counts and "is it in the Library" of Bookmarks
                    if (self->bookmarks)
                        self->bookmarks->setLibraryFolders(src.anchors, src.folderCounts);
                    if (self->libraryTreeAgain) {
                        self->libraryTreeAgain = false;
                        self->updateLibraryTree();
                    }
                }, Qt::QueuedConnection);
            });
        }
    }

    /*  File > Open Library greys out when the index could not be opened, with the reason
        in its tooltip. Manage Catalog... stays enabled in the Library: choosing which
        folders are indexed and rescanning them is what the user would do about it. */
    const bool open = (n >= 0);
    if (openCatalogAction) {
        openCatalogAction->setEnabled(open);
        /*  ENABLED BUT EMPTY IS ITS OWN STATE, and the tooltip says so rather than
            promising a search of images that are not there. The command still works --
            it opens Manage Catalog, which is where an empty catalog is filled -- so
            disabling it would close the only door to the fix. */
        const bool newer = !open && CacheDb::instance().isNewerThanThisBuild();
        openCatalogAction->setToolTip(
            newer ? tr("The Library is unavailable: its database was written by a newer "
                       "version of Winnow, and this version leaves it untouched.")
            : !open ? tr("The Library is unavailable: its database could not be opened.")
            : n == 0 ? tr("Nothing is catalogued yet. Opens Manage Catalog, where you "
                          "choose which folders Winnow indexes.")
                     : tr("Browse every image in the Library."));
        /*  The same property enableSelectionDependentMenus' gate() writes, so the
            Disabled Shortcut Feedback path can say why. Set here rather than there
            because this depends on the catalog, not on the selection. */
        openCatalogAction->setProperty("disabledReason",
            newer ? QString("the local index database is from a newer version of Winnow")
                  : QString("the local index database could not be opened"));
    }
}

void MW::setScope(G::Scope s, QString src)
{
/*
    THE ONE PLACE G::scope CHANGES.

    Scope used to be private to the Filter dock, and the Folders/Bookmarks trees knew
    nothing about it -- so selecting a folder and searching the catalog behaved like two
    different applications, and the catalog was reachable only by someone who already knew
    the panel existed. It is now one fact with its views -- the Source panel's Folders |
    Library toggle and the tree beneath it, and the Filters title; every entry point
    routes here and this pushes the result back to all of them, so they cannot disagree.

    IT IS IDEMPOTENT AND RE-ENTRANT-SAFE. Pushing the state back sets widgets that emit on
    change, and those emissions come back here; the early return on "already in this
    scope" is what stops the loop, so it must stay ahead of everything else.
*/
    if (G::isLogger) G::log("MW::setScope", src);
    if (G::isInitializing) return;

    const bool changed = (G::scope != s);
    /*  Leaving the Library: remember how it was left, while it is still what is loaded. */
    if (changed && G::scope == G::Scope::Catalog) {
        ++librarySnapshotGen;               // a snapshot still being read is not wanted
        pendingWholeLibrary = false;
        saveLibraryState();
        /*  A Library filter restore still waiting for its build must not land on the
            folder being switched to. */
        if (libraryFilterRestorePending) {
            libraryFilterRestorePending = false;
            restoreFiltersPending = false;
        }
        if (pendingSelectionScope == G::Scope::Catalog) cancelSelectionRestore();
        lowerLoadCurtain("MW::setScope leaving the Library");
        /*  PARK IT, if it is whole: the folder load this is the start of reaches
            MW::reset, which moves the model aside instead of clearing it. */
        prepareLibraryPark("MW::setScope");
    }
    /*  Entering the Library: a Folders filter restore still waiting for its build must
        not land on the Library. */
    if (changed && s == G::Scope::Catalog && foldersFilterRestorePending) {
        foldersFilterRestorePending = false;
        restoreFiltersPending = false;
    }
    /*  Nor a Folders selection restore. */
    if (changed && s == G::Scope::Catalog && pendingSelectionScope == G::Scope::Folders)
        cancelSelectionRestore();
    /*  EACH SCOPE KEEPS ITS OWN BACK/FORWARD HISTORY: the Library's entries are filter
        states of the Library, the Folders' entries folders as well. The scope being left
        keeps its selection in the entry showing. */
    if (changed) {
        captureFilterHistorySelection();
        std::swap(filterHistory, otherScopeHistory);
        std::swap(filterHistoryPos, otherScopeHistoryPos);
    }
    G::scope = s;
    if (changed) syncFilterHistoryButtons();
    updateCollectionsAvailability();
    updateLibraryOnlyActions();

    if (G::isPerfProbe && changed && s == G::Scope::Catalog) {
        catalogSwitchClock.start();
        qDebug().noquote() << "[PERF] setScope(Catalog) START  rows loaded ="
                           << dm->rowCount() << " src =" << src
                           << " a11yActive =" << QAccessible::isActive();
    }

    const bool isLibrary = (s == G::Scope::Catalog);

    /*  REMEMBER WHAT THE FOLDERS VIEW HAD LOADED, so the toggle's Folders button can go
        back to it. Read from the model's own request -- the folder and whether its
        subtree came too -- before the Library replaces it. */
    if (changed && isLibrary && dm->scopeRequest().scope == G::Scope::Folders
        && !dm->scopeRequest().query.folder.isEmpty()) {
        lastFolderPath = dm->scopeRequest().query.folder;
        lastFolderRecurse = dm->scopeRequest().recurse;
    }

    /*  LIBRARY | FOLDERS (Module dock and title bar), re-asserted even when the scope did not
        change, so a click the scope refused (Library with nothing catalogued) puts the
        buttons back. Signals blocked: the buttons act on clicked, and this is not one. */
    syncSourceButtons();
    /*  BOOKMARKS FOLLOW THE SOURCE too: in the Library a bookmark filters it and counts
        what the Library holds there (see MW::bookmarkClicked). Back in Folders, the
        folder load that follows re-selects its bookmark as it always has. */
    if (bookmarks) {
        bookmarks->setLibraryMode(isLibrary);
        if (isLibrary) syncLibTreeFromFilters();
    }
    updateWindowTitle();                        // the title names the source too

    /*  WHERE THE FILTERS FOLDERS TREE STARTS: the catalog's include folders in the
        Library, so it reads like LibTree; in Folders, the folder that was loaded (the
        deepest folder the rows share). Pushed before the load its build follows. */
    if (filters) {
        QStringList anchors;
        if (isLibrary)
            for (const CatalogScopeEntry &e : catalogScopeEffective(true)) anchors << e.path;
        filters->setFolderAnchors(anchors);
        /* ...under the drive each is on: a library spans drives, a folder does not. */
        filters->setFolderDrives(isLibrary);
    }
    if (!isLibrary) pendingLibraryFolderFilter = PendingFolderFilter();
    /*  Entering the Library re-reads its folders: a file moved or a folder renamed since
        the last read is otherwise shown where it was until the next scan. */
    if (changed && isLibrary) updateLibraryTree();

    /*  THE FOLDERS TREE SHOWS NO SELECTION WHILE THE LIBRARY IS THE SCOPE. It is out of
        sight behind LibTree then, but a lit folder waiting there would read as a second
        scope the moment the toggle went back -- the confusion the single scope was
        introduced to end. Clearing here rather than in the "changed" branch below so a
        folder selected in between (Reveal in Folders) is cleared too.

        Clearing the selection does not unload the folder: FSTree::selectionChanged only
        reschedules the folder watch, and the datamodel keeps what it has (dm->folderList
        is what a return to Folders scope re-selects from). */
    if (s == G::Scope::Catalog && fsTree && fsTree->selectionModel())
        fsTree->selectionModel()->clearSelection();

    /*  ASKING TO SEE THE LIBRARY IS ASKING WHETHER IT IS STILL TRUE. Folders appear and
        images are deleted outside Winnow, and the index only learns of it when somebody
        presses Scan. Here, where the user has just said "show me all of it", is the one
        place that is worth checking without being asked -- so the scan runs itself,
        throttled. See MW::maybeAutoScanCatalog, which declines far more often than it
        acts, and which defers the work so this selection does not wait on it.

        AHEAD OF THE "not changed" RETURN BELOW, deliberately: selecting Library again
        after browsing is exactly when a user wants it rechecked, and the throttle -- not
        whether the scope moved -- is what decides. */
    /*  `changed` is what says a load is coming: an unchanged scope re-asserts the panel
        state and loads nothing, so there would be no folderChangeCompleted to wait for. */
    if (s == G::Scope::Catalog) maybeAutoScanCatalog("MW::setScope", /*loadExpected*/ changed);

    /*  WHICH SET THE PANEL IS FILTERING, said where it stays visible. The Search category
        can be collapsed and the query is typed into a tree row, so there is no
        placeholder to carry it; the dock title is the one part of the panel that is
        always on screen. Re-asserted even when the scope did not change, for the same
        reason the toggle above is. */
    if (G::useFilterPanel && filterTitleBar)
        filterTitleBar->setTitle(s == G::Scope::Catalog ? "Filters (Library)"
                                                        : "Filters (Folders)");

    if (!changed) return;

    if (s == G::Scope::Catalog) {
        /*  ENTERING THE LIBRARY STARTS A LOAD (filterPanel->setScope below runs the
            catalog query, seconds on a pool thread, then MW::loadCatalogScope), so the
            cover goes up here -- the one place every entry point passes. Without it the
            query's seconds showed an empty grid with no message (timeline probe:
            2.9 s). The Library button raises it earlier still (chooseSource); raising
            again is harmless. An empty result lifts it (loadCatalogRows). */
        if (G::useFilterPanel && filterPanel && !loadCurtainUp) {
            setCentralMessage(tr("Loading the library."));
            raiseLoadCurtain();
        }
        /*  A PARKED LIBRARY IS RESTORED, NOT LOADED (MW::restoreParkedLibrary), unless
            the index changed too much while it was parked to name what changed. */
        QSet<QString> changedWhileParked;
        parkLibraryOnReset = false;
        if (dm->hasParkedScope()) {
            bool overflow = false;
            changedWhileParked = Catalog::instance().takeChangedPaths(&overflow);
            Catalog::instance().trackChangedPaths(false);
            if (overflow || !G::useFilterPanel || !filterPanel)
                dropParkedLibrary("index changed too much while parked");
            /*  The panel switched itself (its own scope selector) and has already asked
                for a forced load, which will replace whatever is restored. */
            else if (filterPanel->scope() == FilterPanel::CatalogScope)
                dropParkedLibrary("Filters panel already loading the Library");
        }
        else if (filterPanel) filterPanel->dropParkedResults();
        const bool restoreParked = dm->hasParkedScope();
        if (G::isPerfProbe)
            qDebug().noquote() << "[PERF] entering the Library: restore parked ="
                               << restoreParked << " changed while parked ="
                               << changedWhileParked.size();

        /*  NOTHING PARKED: THE LAST SESSION'S, if it left a snapshot (see "The Parked
            Library"). Read off the GUI thread; the panel waits for it, because its search
            must compare against the snapshot's result or it would ask for a full load. */
        if (!restoreParked && G::useFilterPanel && filterPanel
            && filterPanel->scope() != FilterPanel::CatalogScope
            && QFileInfo::exists(librarySnapshotPath())) {
            filterDock->setVisible(true);
            filterDock->raise();
            filterDockVisibleAction->setChecked(true);
            startLibrarySnapshotRestore();
        }
        else enterLibraryPanel(restoreParked, changedWhileParked);
    }
    else {
        if (G::useFilterPanel && filterPanel)
            filterPanel->setScope(FilterPanel::FolderScope);
    }

    // the menu item reads as the scope, not as a panel
    if (catalogDockVisibleAction)
        catalogDockVisibleAction->setChecked(s == G::Scope::Catalog);
}

void MW::updateLibraryOnlyActions()
{
/*
    THREE MENU ITEMS BELONG TO THE LIBRARY: the Collections and Queries panels and File >
    Manage Catalog... In Folders they are disabled, and the tooltip -- shown by the menu --
    says why and how to get there, rather than leaving a greyed item to explain itself
    (feedback: disable with a reason). A panel already open stays on screen, greyed with
    its own reason (updateCollectionsAvailability). Called from createActions and from
    setScope on every scope change.

    MANAGE CATALOG IS LIBRARY ONLY AGAIN (2026-12-06, user request). It was enabled in
    both sources from 2026-10-16. A Folders user still reaches it: the first-folder prompt
    (promptForCatalogScope) has its own Manage Catalog... button, and choosing Library
    while the catalog is empty opens it (catalogEmptyOpenManage). Both call
    manageCatalogRoots directly, not through the action.

    TWO BELONG TO FOLDERS: the Folders panel and File > Move folder to trash. The Library
    spans every catalogued folder, so there is no folder tree to drive the panel and no
    one loaded folder for the File menu item to trash -- it took dm->folderList.at(0),
    an arbitrary Library folder. Both are disabled there with their reason, the mirror
    of the panels above. A Library folder is trashed from its row in the Filters panel's
    Folders category (MW::trashLibraryFolder).
*/
    if (!collectionsDockVisibleAction || !queriesDockVisibleAction || !manageCatalogAction
        || !folderDockVisibleAction || !deleteActiveFolderAction)
        return;
    const bool library = G::scope == G::Scope::Catalog;
    const QString why = tr("Library only: choose Library at the top left of the window.");

    collectionsDockVisibleAction->setEnabled(library);
    collectionsDockVisibleAction->setToolTip(library
        ? tr("Collections: sets of Library images you put together.") : why);
    queriesDockVisibleAction->setEnabled(library);
    queriesDockVisibleAction->setToolTip(library
        ? tr("Queries: saved searches over the Library, built with the Query Builder.")
        : why);
    folderDockVisibleAction->setEnabled(!library);
    folderDockVisibleAction->setToolTip(library
        ? tr("Folders only: choose Folders at the top left of the window.")
        : tr("Folders: browse and load the folders on your drives."));
    const QString trashWhy = tr("Folders only. In the Library, right-click the folder in "
                                "the Filters panel's Folders category.");
    // the reason first: setEnabled emits QAction::changed (see enableSelectionDependentMenus)
    deleteActiveFolderAction->setProperty("disabledReason",
        QString("in the Library, right-click the folder in the Filters panel instead"));
    deleteActiveFolderAction->setEnabled(!library);
    /*  "SHOW CURRENT IMAGE FOLDER" IS HIDDEN, not greyed, in Folders (user request): there the
        Folders panel already shows the folder. */
    if (syncFiltersFolderAction) syncFiltersFolderAction->setVisible(library);
    /*  "COLLAPSE ALL FOLDERS" AND "REFRESH" (refreshFoldersAction) ARE HIDDEN, not greyed,
        in the Library (2026-12-06, user request): both belong to the Folders panel's tree,
        which the Library does not have. The same actions are in that tree's context menu,
        only reachable in Folders. */
    if (collapseFoldersAction) collapseFoldersAction->setVisible(!library);
    if (refreshFoldersAction) refreshFoldersAction->setVisible(!library);
    // not G::trash: setupPlatform sets it after createActions has called this
#ifdef Q_OS_WIN
    const QString bin = tr("recycle bin");
#else
    const QString bin = tr("trash");
#endif
    deleteActiveFolderAction->setToolTip(library
        ? trashWhy : tr("Move the loaded folder and all its subfolders to the %1.")
                         .arg(bin));
    // the reason first: setEnabled emits QAction::changed (see enableSelectionDependentMenus)
    manageCatalogAction->setProperty("disabledReason", library
        ? QString() : QString("Library only: choose Library at the top left of the window"));
    manageCatalogAction->setEnabled(library);
    manageCatalogAction->setToolTip(library
        ? tr("Choose the folders that make up the Library.") : why);
    updateTargetCollectionActions();
}

void MW::setCatalogScopeWhole(QString src)
{
/*
    The WHOLE Library -- the toggle's Library button, File > Open Library, and "open the
    library at start". Nothing catalogued opens Manage Catalog instead, because an empty
    Library is a question, not a result (MW::catalogEmptyOpenManage).
*/
    if (G::isLogger) G::log("MW::setCatalogScopeWhole", src);
    if (catalogEmptyOpenManage(src)) return;

    /*  SAY SO AT ONCE. The catalog search runs on a pool thread for seconds before
        MW::loadCatalogScope tears anything down, and until then the screen kept what it
        had -- the start prompt ("Select from the Source or Bookmarks panels."), or the
        folder's image, as if nothing had been asked. Only when this starts a load:
        setScope loads nothing if the scope is already the Library, and returns at once
        while initializing.

        No picks question: picks are saved as they are made (Datamodel/savedpicks.h), so
        replacing the folder loses none. pendingWholeLibrary tells loadCatalogScope this
        message is already up. */
    if (G::scope != G::Scope::Catalog && !G::isInitializing) {
        pendingWholeLibrary = true;
        imageView->clear();
        if (scopesView) scopesView->clear();
        setCentralMessage(tr("Loading the library."));
        /*  COVERED FROM THE CLICK, not from the fill. The catalog query runs for seconds
            on a pool thread before MW::loadCatalogScope tears the folder down, and in
            that window anything that measured the grid switched the central page back
            to it: the timeline probe showed the folder's thumbnails for 3.2 s between
            "Loading the library." and the fill. The cover holds the message over
            whatever the page is until the Library is ready (see loadCurtainUp). */
        raiseLoadCurtain();
    }
    setScope(G::Scope::Catalog, src);
}

void MW::showFoldersSource()
{
/*
    The toggle's Folders button. Back to the folder the Folders view had loaded before
    the Library was chosen, through FSTree::select -- the ordinary folder load, with its
    ordinary guards: a refusal leaves the Library showing (setScope pushes the toggle
    back).

    WITH NOTHING TO GO BACK TO the Folders view comes up empty, waiting for a folder to be
    picked, rather than leaving the Library's rows on screen under a toggle that says
    Folders -- the toggle has to describe what is loaded.
*/
    if (G::isLogger) G::log("MW::showFoldersSource");
    if (G::scope == G::Scope::Folders) return;
    pendingLibraryFolderFilter = PendingFolderFilter();

    if (!lastFolderPath.isEmpty() && QFileInfo(lastFolderPath).isDir()) {
        if (!fsTree->select(lastFolderPath, lastFolderRecurse ? "Recurse" : "None",
                            "MW::showFoldersSource")) {
            setScope(G::scope, "MW::showFoldersSource refused");
        }
        return;
    }

    /*  stop() clears the model before setScope runs, so the park decision is made here. */
    prepareLibraryPark("MW::showFoldersSource");
    stop("MW::showFoldersSource");
    setScope(G::Scope::Folders, "MW::showFoldersSource");
    setCentralMessage(tr("Select a folder."));
}

bool MW::libraryParkable(QString *why) const
{
/*
    A LIBRARY WORTH PARKING is one that finished loading: every row in, every row
    attempted, nothing still writing to the model. A load abandoned part-way is thrown
    away as before -- restoring it would hand back a half-filled set as if it were whole.
    why, when given, names the first condition that failed (the [PERF] line in setScope).
*/
    QString r;
    if (G::scope != G::Scope::Catalog) r = "scope is not the Library";
    else if (!G::useFilterPanel || !filterPanel) r = "no Filters panel";
    else if (!dm || dm->rowCount() == 0) r = "no rows";
    else if (dm->scopeRequest().scope != G::Scope::Catalog) r = "model holds a folder scope";
    else if (G::isLoadRunning) r = "G::isLoadRunning";
    else if (G::isModifyingDatamodel) r = "G::isModifyingDatamodel";
    /*  NOT G::allMetadataAttempted: it flaps false whenever the scroll-in verification or
        a restore's repair re-reads a row, so leaving the Library during one refused to
        park it. The load's tail having run is the fact wanted; a row caught mid re-read
        parks as not attempted and MetaRead, which decides per row, reads it after the
        restore. */
    else if (!metadataCompleteDone) r = "the load has not finished (metadataComplete)";
    if (why) *why = r;
    return r.isEmpty();
}

void MW::prepareLibraryPark(const QString &src)
{
/*
    DECIDE, ON THE WAY OUT OF THE LIBRARY, WHETHER THE NEXT MW::reset PARKS IT -- and
    capture how it looked while it is still what is loaded. It must run BEFORE anything
    clears the model: MW::setScope calls it, and so does MW::showFoldersSource's
    nothing-to-go-back-to branch, which stops (clears) before it sets the scope. That
    branch is the one a Library opened at start-up takes on its first Folders click, and
    missing it meant the first round trips of a session always reloaded.

    Only ever SETS the flag: called a second time after the clear (setScope following
    that stop), it finds no rows and must not cancel the decision already made.
*/
    QString notParkable;
    const bool parkable = libraryParkable(&notParkable);
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] leaving the Library (" + src + "): parkable ="
                           << parkable << (parkable ? QString() : "(" + notParkable + ")");
    if (!parkable) return;
    parkedLibraryView.filters = filters ? filters->persistableState() : QVariantMap();
    parkedLibraryView.filtered = filters && filters->isAnyFilter();
    parkedLibraryView.currentKey = dm->currentKey;
    parkLibraryOnReset = true;
    filterPanel->parkResults();
}

void MW::enterLibraryPanel(bool restoreParked, const QSet<QString> &changed)
{
/*
    The second half of entering the Library (MW::setScope): bring the Filters panel up and
    switch it to the Library, which starts its search -- unforced when a parked Library is
    being restored, so the search answers "what changed" (FilterPanel::parkResults) --
    and queue the restore. MW::finishLibrarySnapshotRestore arrives here too.
*/
    if (G::useFilterPanel && filterPanel) {
        filterDock->setVisible(true);
        filterDock->raise();
        filterDockVisibleAction->setChecked(true);
        if (restoreParked) filterPanel->resumeParkedOnEntry();
        filterPanel->setScope(FilterPanel::CatalogScope);
    }
    if (restoreParked)
        QTimer::singleShot(0, this, [this, changed]{ restoreParkedLibrary(changed); });
}

QString MW::librarySnapshotPath() const
{
    // beside the index it describes, so test mode and a moved cache move it too
    return QFileInfo(CacheDb::instance().path()).absolutePath() + "/library.snapshot";
}

void MW::saveLibrarySnapshot()
{
/*
    AT QUIT (closeEvent, before any teardown): the Library as it stands -- parked, if the
    user quits from Folders, else loaded and settled -- for the next session's first
    Library. Nothing to write keeps the file that is there: it is checked when it is used,
    and a still-valid snapshot is better than none.
*/
    if (!G::useFilterPanel || !filterPanel || !dm) return;
    DataModel::LibrarySnapshotMeta meta;
    QString notParkable;
    if (dm->hasParkedScope()) {
        meta.baseSeq = filterPanel->parkedResultSeq();
        meta.resultPaths = filterPanel->parkedResultPaths();
        meta.totalMatches = filterPanel->parkedResultTotal();
        meta.currentKey = parkedLibraryView.currentKey;
    }
    else if (libraryParkable(&notParkable)) {
        meta.baseSeq = filterPanel->loadedResultSeq();
        meta.resultPaths = filterPanel->currentResultPaths();
        meta.totalMatches = filterPanel->resultTotal();
        meta.currentKey = dm->currentKey;
    }
    else {
        if (G::isPerfProbe)
            qDebug().noquote() << "[PERF] library snapshot not written:" << notParkable;
        return;
    }
    meta.catalogId = Catalog::instance().catalogId();

    QElapsedTimer t;
    t.start();
    QString why;
    const QString file = librarySnapshotPath();
    const bool ok = dm->saveLibrarySnapshot(file, meta, &why);
    // the next start then loads the Library from the index (slower), so say why
    if (!ok)
        G::issueDedup("Warning", "Library snapshot not saved: " + why,
                      "MW::saveLibrarySnapshot", -1, file);
    if (G::isPerfProbe || !ok)
        qDebug().noquote() << "[PERF] library snapshot" << (ok ? "written" : "NOT written:")
                           << why << " rows =" << (dm->hasParkedScope()
                                                       ? dm->parkedRowCount()
                                                       : dm->rowCount())
                           << " bytes =" << QFileInfo(file).size()
                           << " ms =" << t.elapsed();
}

void MW::startLibrarySnapshotRestore()
{
/*
    Read the snapshot on a pool thread, and ask the index what changed since it was
    written (Catalog::pathsChangedSince); the answer comes back to
    finishLibrarySnapshotRestore. librarySnapshotGen voids it if the Library is left, or
    entered again, before it lands.
*/
    const quint64 gen = ++librarySnapshotGen;
    const QString file = librarySnapshotPath();
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    timelineMark("library snapshot: reading");
    QThreadPool::globalInstance()->start([this, gen, file, clock]{
        auto meta = std::make_shared<DataModel::LibrarySnapshotMeta>();
        QString why;
        std::unique_ptr<DataModel::ParkedScope> p =
            DataModel::readLibrarySnapshot(file, *meta, &why);
        QStringList changed;
        if (p) {
            const qint64 now = Catalog::instance().changeSeq();
            bool overflow = false;
            if (now < meta->baseSeq) why = "the index is older than the snapshot";
            else {
                changed = Catalog::instance().pathsChangedSince(meta->baseSeq,
                                                                kMaxSnapshotChanges,
                                                                &overflow);
                if (overflow) why = "too many index changes since it was written";
            }
            if (!why.isEmpty()) p.reset();
        }
        auto holder = std::make_shared<std::unique_ptr<DataModel::ParkedScope>>(
            std::move(p));
        const qint64 readMs = clock->elapsed();
        QMetaObject::invokeMethod(this, [this, gen, holder, meta, changed, why, readMs]{
            finishLibrarySnapshotRestore(gen, holder, meta, changed, why, readMs);
        }, Qt::QueuedConnection);
    });
}

void MW::finishLibrarySnapshotRestore(
    quint64 gen, std::shared_ptr<std::unique_ptr<DataModel::ParkedScope>> holder,
    std::shared_ptr<DataModel::LibrarySnapshotMeta> meta, const QStringList &changed,
    const QString &why, qint64 readMs)
{
    if (gen != librarySnapshotGen || G::scope != G::Scope::Catalog) return;   // superseded
    const bool ok = holder && *holder && !dm->hasParkedScope();
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] library snapshot read in" << readMs << "ms:"
                           << (ok ? QString("restoring %1 rows, %2 changed since")
                                        .arg((*holder)->rows.size()).arg(changed.size())
                                  : "not used (" + why + ")");
    if (!ok) {
        enterLibraryPanel(false, {});
        return;
    }
    lastSnapshotChanged = changed.size();
    dm->adoptParkedScope(std::move(*holder));
    filterPanel->adoptParkedResults(meta->resultPaths, meta->totalMatches, meta->baseSeq);
    /*  The filters are left to the start-up restore (queueLibraryStateRestore), which
        "Reopen as it was left" has already queued; the current image is the snapshot's. */
    parkedLibraryView = ParkedLibraryView();
    parkedLibraryView.currentKey = meta->currentKey;
    enterLibraryPanel(true, QSet<QString>(changed.cbegin(), changed.cend()));
}

void MW::repairRowsWhenSettled(const QStringList &paths)
{
/*
    THE ROWS THE INDEX REWROTE WHILE THE LIBRARY WAS PARKED (or since its snapshot), handed
    to refreshStaleRows -- but only once the load has SETTLED: metadataComplete has run, no
    load is running and the cover is down. That is the state its usual caller, the
    scroll-in verification, always calls it in. (Not "MetaRead idle": MetaRead sets that
    only at the end of a whole pass, and after a restore it can stay unset indefinitely.) Called straight after the restore's folderChange instead, MetaRead
    was still in its post-load pass, the re-read it asks for (reloadIconChunk ->
    setStartRow) never happened, and G::allMetadataAttempted stayed false for good
    (ctest library_snapshot). Polled, bounded at 30 s; dropped if the model is REPLACED
    (modelResetGen) -- not on dm->instance, which every sort and filter change bumps,
    and the post-load sort always does.
*/
    auto tries = std::make_shared<int>(0);
    auto timer = new QTimer(this);
    timer->setInterval(100);
    const quint64 gen = modelResetGen;
    connect(timer, &QTimer::timeout, this, [this, timer, tries, paths, gen]{
        if (modelResetGen != gen || ++(*tries) > 300) {
            if (G::isPerfProbe)
                qDebug().noquote() << "[PERF] repairRowsWhenSettled gave up: replaced ="
                                   << (modelResetGen != gen) << " loadRunning ="
                                   << bool(G::isLoadRunning) << " modifying ="
                                   << bool(G::isModifyingDatamodel) << " curtain ="
                                   << loadCurtainUp << " metadataComplete ="
                                   << metadataCompleteDone;
            timer->deleteLater();
            return;
        }
        if (G::isLoadRunning || G::isModifyingDatamodel || loadCurtainUp
            || !metadataCompleteDone) return;
        timer->deleteLater();
        ++settledRepairs;
        refreshStaleRows(paths);
    });
    timer->start();
}

void MW::dropParkedLibrary(const QString &why)
{
    if (!dm->hasParkedScope() && !parkLibraryOnReset) return;
    if (G::isLogger || G::isFlowLogger) G::log("MW::dropParkedLibrary", why);
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] parked Library dropped:" << why
                           << " rows =" << dm->parkedRowCount();
    parkLibraryOnReset = false;
    dm->dropParkedScope();
    if (filterPanel) filterPanel->dropParkedResults();
    Catalog::instance().trackChangedPaths(false);
}

void MW::restoreParkedLibrary(const QSet<QString> &changed)
{
/*
    THE LIBRARY, BACK FROM PARKING. loadCatalogScope's replacing load with the query and
    the fill taken out: the same teardown of whatever Folders had loaded, the same cover
    and flags, and DataModel::restoreScope in place of DataModel::setScope. restoreScope
    ends in folderChange, so MW::folderChanged and metadataComplete run as after any
    Library load -- which is where the view as it was left is put back: the filters
    through the restore path the start-up uses (queueLibraryStateRestore), the current
    image through folderAndFileChangePath. The sort is the user's current one
    (applySortAfterLoad), which may have changed in Folders since.

    WHAT CHANGED WHILE PARKED is corrected after, not before, so the user is not kept
    waiting for it:
      - rows whose values the index rewrote (changed, from Catalog::trackChangedPaths)
        are re-read through refreshStaleRows, the scroll-in verification's repair;
      - rows gained or lost are found by FilterPanel's unforced re-run of the search,
        already in flight (MW::setScope), which splices them via applyCatalogDelta;
      - availability is asked again, since a drive may have come or gone.
*/
    const QString fun = "MW::restoreParkedLibrary";
    if (G::isLogger || G::isFlowLogger)
        G::log(fun, QString::number(dm->parkedRowCount()) + " rows");
    if (!dm->hasParkedScope()) return;
    /*  Left again before this ran: it stays parked for the next visit. */
    if (G::scope != G::Scope::Catalog) return;

    pendingWholeLibrary = false;

    QElapsedTimer rt;
    rt.start();
    if (G::isPerfProbe) armGuiStallWatchdog();

    dm->beginMetaLoad();            // lowers allMetadataAttempted and iconChunkLoaded
    G::isModifyingDatamodel = true;
    resetDevelopCachesForNewFolder();
    bookmarks->setEnabled(false);
    fsTree->setEnabled(false);
    setCentralMessage(tr("Loading the library."));
    stop(fun);
    raiseLoadCurtain();
    setCatalogLoading(true);
    G::isLoadRunning = true;

    /*  The view as it was left, queued for the post-load path exactly as
        queueLibraryStateRestore queues the saved one at start -- after stop(), whose
        reset clears a pending restore that is not the Library's own. */
    const ParkedLibraryView v = parkedLibraryView;
    /*  ONLY IF SOMETHING WAS FILTERING. A queued restore holds the cover until the filter
        build finishes (restoreFiltersAfterFolderChange) -- 1.8 s at 155k rows -- which
        is right when the rows on screen depend on it and pure wait when they do not:
        persistableState also lists checks that narrow nothing (the search row's
        placeholder, a collection that matches everything), and isAnyFilter is the test
        that knows the difference. */
    if (filters && v.filtered) {
        filters->setStateToRestore(v.filters);
        restoreFiltersPending = true;
        libraryFilterRestorePending = true;
    }
    /*  The current image, put back by key once the sort has landed -- see
        queueSelectionRestore. At start-up the saved LibraryState selection is already
        queued for the same image and is kept, being the whole selection rather than
        only the current image. */
    if (!v.currentKey.isEmpty())
        queueSelectionRestore({v.currentKey}, G::Scope::Catalog);

    dm->abort = false;
    /*  Queued, as loadCatalogScope queues its fill: stop() has just torn the readers
        down, and the model must not be refilled inside the call that asked for it. */
    QTimer::singleShot(0, this, [this, changed, rt]{
        if (G::scope != G::Scope::Catalog) return;
        auto conn = std::make_shared<QMetaObject::Connection>();
        *conn = connect(dm, &DataModel::folderChange, this, [this, changed, conn, rt](bool){
            disconnect(*conn);
            ++libraryRestoreCount;
            if (G::isPerfProbe)
                qDebug().noquote() << "[PERF] restoreParkedLibrary" << dm->rowCount()
                                   << "rows restored in" << rt.elapsed()
                                   << "ms  changed while parked =" << changed.size();
            if (filterPanel) queueAvailabilityPass(filterPanel->currentResultPaths());
            QStringList stale;
            for (const QString &p : changed) if (dm->rowFromKey(p) >= 0) stale << p;
            if (!stale.isEmpty()) repairRowsWhenSettled(stale);
        });
        if (!dm->restoreScope()) {
            disconnect(*conn);
            dropParkedLibrary("restore refused");
            if (filterPanel) filterPanel->reloadResults();
        }
    });
}

void MW::applyLibraryFolderFilter(const QStringList &includes, const QStringList &excludes)
{
/*
    A LibTree click. The Library is already loaded, so this FILTERS it: it sets the
    Filters panel's Folders category, which is the one folder filter, and LibTree is then
    re-synced from it like after any other filter change.

    A CLICK DURING THE LOAD WAITS. The Folders category is rebuilt from what lands, and
    BuildFilters::build runs on a THREAD, so checking items now would check ones about to
    be deleted. The request is kept and applied on BuildFilters::finishedBuildFilters --
    the same lesson the Catalog tree's year rows learned, where applying straight after
    asking for the build checked nothing at all.
*/
    if (G::isLogger) G::log("MW::applyLibraryFolderFilter");
    requestLibraryFolderFilter(includes, excludes, false);
}

void MW::requestLibraryFolderFilter(const QStringList &includes,
                                    const QStringList &excludes, bool clearOthers)
{
/*
    See applyLibraryFolderFilter. clearOthers (a Bookmarks click, like a Collections or
    Queries click -- see applySetFilter) clears every filter before the folder is set: a
    click means "show me this folder", not "narrow what I am looking at". The clear waits
    with the folder for the filters to be built, so it lands in the same filterChange.
*/
    if (G::isLogger) G::log("MW::requestLibraryFolderFilter");
    if (G::isInitializing || !filters) return;

    pendingLibraryFolderFilter = {true, includes, excludes, clearOthers};
    if (G::scope != G::Scope::Catalog) {
        setCatalogScopeWhole("LibTree");
        // nothing catalogued: Manage Catalog opened instead, and nothing is waiting
        if (G::scope != G::Scope::Catalog) pendingLibraryFolderFilter = PendingFolderFilter();
        return;
    }
    if (filters->filtersBuilt && !G::isModifyingDatamodel && !G::isLoadRunning
        && !filters->buildingFilters) {
        applyPendingLibraryFolderFilter();
        return;
    }
    // a build is coming, and finishedBuildFilters applies the click
    if (G::isModifyingDatamodel || G::isLoadRunning || filters->buildingFilters) return;

    /*  NO BUILD IS COMING when the Filters panel is hidden: the filters are built lazily,
        only while it is on screen (see buildFiltersWhenModelReady), so the click would
        wait for ever with nothing to show for it. The folder filter lives in that panel,
        so it is brought up -- unless it shares a tab with the Source panel, where raising
        it would hide the very tree that was clicked. Then the click waits for the panel,
        and says so. */
    if (!filterDock->isVisible()) {
        if (tabifiedDockWidgets(folderDock).contains(filterDock)) {
            if (G::popup)
                G::popup->showPopup(tr("Open the Filters panel to filter the Library by "
                                       "folder."), 3000);
            return;
        }
        filterDock->setVisible(true);
        filterDockVisibleAction->setChecked(true);
    }
    buildFiltersWhenModelReady(dm->instance);
}

void MW::applyPendingLibraryFolderFilter()
{
    if (!pendingLibraryFolderFilter.pending || !filters) return;
    if (G::scope != G::Scope::Catalog) {
        pendingLibraryFolderFilter = PendingFolderFilter();
        return;
    }
    if (!filters->filtersBuilt) return;         // not built yet: still pending
    const bool clearOthers = pendingLibraryFolderFilter.clearOthers;
    if (clearOthers) {
        if (!G::allMetadataAttempted) loadEntireMetadataCache("FilterChange");
        uncheckAllFilters();
        filters->searchString = "";
        dm->searchStringChange("");
    }
    QStringList missing;
    filters->setFolderFilter(pendingLibraryFolderFilter.includes,
                             pendingLibraryFolderFilter.excludes, &missing);
    /*  setFolderFilter emits the filterChange only when a check moved. After the clear
        every folder is unchecked, so it moves nothing only when none of the folders has
        a Filters item -- and the clear must still be applied. */
    if (clearOthers && pendingLibraryFolderFilter.excludes.isEmpty()
        && missing.size() == pendingLibraryFolderFilter.includes.size())
        filterChange("MW::applyPendingLibraryFolderFilter");
    pendingLibraryFolderFilter = PendingFolderFilter();
    syncLibTreeFromFilters();
    /*  A folder the Library lists and nothing loaded holds -- every image in it is a raw
        hidden behind its JPG, say -- would otherwise be a click that silently did
        nothing. */
    if (!missing.isEmpty() && G::popup)
        G::popup->showPopup(tr("No loaded images are in %1.")
                                .arg(QDir::toNativeSeparators(missing.first())));
}

void MW::restoreFiltersAfterFolderChange()
{
/*
    See MW::folderSelectionChange. A check whose value is no longer in the set (the
    removed folder, say) simply does not come back -- Filters::restore finds no item for
    it, which is the right answer. Not after applyModelChange (restoreKeepsMissing):
    there the set is the same one, and deleting every filtered image must leave the
    filter on, showing nothing.

    RE-APPLIED WHENEVER ANYTHING HAD BEEN CHECKED, not only when something still is: the
    proxy's compiled predicate holds the pre-rebuild checks until a filterChange
    recompiles it, so a check that did not come back would otherwise keep filtering.
*/
    // the build is done: the tree compiles again (held by MW::applyModelChange)
    if (dm && dm->sf) dm->sf->holdPredicate(false, "MW::restoreFiltersAfterFolderChange");
    if (!filters) return;
    if (!restoreFiltersPending) {
        filters->holdPaint(false, "MW::restoreFiltersAfterFolderChange");
        return;
    }
    const bool keepMissing = restoreKeepsMissing && !libraryFilterRestorePending
                             && !foldersFilterRestorePending;
    restoreFiltersPending = false;
    restoreKeepsMissing = false;
    libraryFilterRestorePending = false;
    foldersFilterRestorePending = false;
    const bool hadChecks = filters->hasSavedStates();
    filters->restore(keepMissing);
    /*  The checks landing belong to the history entry the folder change recorded
        (MW::recordFolderHistory): correct it, do not append another. */
    filterHistoryInPlace = true;
    if (hadChecks || filters->isAnyFilter())
        filterChange("MW::restoreFiltersAfterFolderChange");
    filterHistoryInPlace = false;
    // the rebuilt tree, checked and expanded, in one paint (held by applyModelChange)
    filters->holdPaint(false, "MW::restoreFiltersAfterFolderChange");
    // the filtered set is what is loaded now: show it
    lowerLoadCurtain("MW::restoreFiltersAfterFolderChange", true);
}

void MW::raiseLoadCurtain()
{
/*
    Cover the central views and the filmstrip until the Library is ready to show --
    loaded, sorted, and any restored filter applied; see the note on loadCurtainUp in
    mainwindow.h. It covers rather than switching centralLayout to the MessageTab: a
    hidden view has no visible cells, so the icon range and every isVisible() gate would
    answer differently for the whole wait. The views load
    underneath as they always do (the first image is cached, the icons are read); only
    the sight of the unfiltered set is withheld. The central curtain carries the load
    messages meanwhile (setCentralMessage and setCentralProgressMessage write to it), so
    the wait still says what it is doing.

    LIFTED ON EVERY PATH THAT ENDS THE WAIT, because a curtain left up is a window that
    looks hung: the restore landing (restoreFiltersAfterFolderChange), a build that will
    not come (buildFiltersWhenModelReady with the Filters panel hidden, or filters
    already built), leaving the Library (setScope), and any stop -- Esc, or another load.
*/
    if (G::isLogger) G::log("MW::raiseLoadCurtain");
    if (G::isPerfProbe) qDebug().noquote() << "[PERF] CURTAIN raise  rows =" << dm->rowCount();
    if (!centralCurtain) {
        centralCurtain = new LoadCurtain(centralWidget);
        /*  QStackedLayout::setCurrentIndex RAISES the page it switches to (Qt source:
            next->raise(); next->show()), and the cover is that page's sibling -- so every
            page switch during a load put the view IN FRONT of the cover until something
            re-raised it. The screen recording caught the whole unfiltered Library for one
            frame this way (a restored sort switching to the grid page). currentChanged is
            emitted inside setCurrentIndex, before anything can paint, so re-raising here
            leaves no frame for the view to show through. */
        connect(centralLayout, &QStackedLayout::currentChanged, centralCurtain, [this]{
            if (loadCurtainUp && centralCurtain->isVisible()) centralCurtain->raise();
        });
    }
    if (!thumbCurtain) thumbCurtain = new LoadCurtain(thumbView);
    loadCurtainUp = true;
    centralCurtain->setMessage(msg.msgLabel->text());
    mirrorLoadMessageToStatus(msg.msgLabel->text());
    centralCurtain->cover(G::css);
    thumbCurtain->cover(G::css);
}

void MW::lowerLoadCurtain(QString src, bool revealView)
{
    if (!loadCurtainUp) return;
    /*  THE PAGE FIRST, THEN THE COVER. Lifted over the message pane, the cover revealed
        a stale "Collating folders ..." for the ~140 ms until something switched to the
        grid (timeline probe). Switched underneath while still covered, the first frame
        after the lift is the view. */
    if (revealView && dm && dm->sf->rowCount() > 0 && !inMapModule()
        && centralLayout->currentIndex() == MessageTab)
        centralLayout->setCurrentIndex(prevCentralView);
    // and on the current image, so the first frame is not the top of the Library
    if (revealView) centerViewsOnCurrent("MW::lowerLoadCurtain");
    if (G::isLogger) G::log("MW::lowerLoadCurtain", src);
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] CURTAIN lower  src =" << src
                           << " rows =" << dm->rowCount() << " sfRows =" << dm->sf->rowCount()
                           << " isAnyFilter =" << (filters && filters->isAnyFilter());
    loadCurtainUp = false;
    if (centralCurtain) centralCurtain->hide();
    if (thumbCurtain) thumbCurtain->hide();
    /*  The status bar mirrored the load message; now it describes what is loaded. */
    updateStatus(true, "", "MW::lowerLoadCurtain");
}

void MW::centerViewsOnCurrent(const QString &src)
{
/*
    Center every visible view on the current image, as a load's cover is about to lift.

    The load-end sort cannot do it: scrollToCurrentRowIfNotVisible skips a hidden view,
    and the grid page is hidden behind the message page until lowerLoadCurtain switches
    to it. The grid then came up at the top of the Library, and moved to the current
    image only when MetaRead got round to selecting it.

    The page just switched to is sized first, as in MW::gridDisplay: QStackedLayout sizes
    only its current widget, by a posted event. The row comes from currentDmIdx, because
    currentSfIdx is not set until the image is selected.
*/
    if (G::isLogger) G::log("MW::centerViewsOnCurrent", src);
    if (!dm || !dm->currentDmIdx.isValid()) return;
    const int sfRow = dm->sf->mapFromSource(dm->currentDmIdx).row();
    if (sfRow < 0) return;                                  // filtered out

    if (layout()) layout()->activate();
    if (centralLayout->geometry().isValid())
        centralLayout->setGeometry(centralLayout->geometry());
    {
        G::ScrollSignalGuard scrollGuard;   // our own scrolls, not the user's
        if (thumbView->isVisible()) thumbView->centerOnRow(sfRow, src);
        if (gridView->isVisible()) gridView->centerOnRow(sfRow, src);
        if (tableView->isVisible())
            tableView->scrollTo(dm->sf->index(sfRow, 0),
                                QAbstractItemView::PositionAtCenter);
    }
    dm->scrollToIcon = sfRow;               // what a view shown next scrolls to
    scheduleIconRangeSettle(src);           // the thumbnails now on screen
}

void MW::saveLibraryState()
{
/*
    Remember how the Library was left -- its filters and selection -- for the next start
    (see restoreLibraryState; the sort is saved by writeSettings). Called on leaving the
    Library for Folders and at quit; only while the Library is what is loaded, so a quit
    from Folders keeps the state the Library was last left in. The filter state is Filters::persistableState: checked
    items by {category, value, include/exclude}, the search text, the keyword any/all.
*/
    /*  --perfprobe: what is saved, or why nothing is. This feature fails SILENTLY -- the
        Library just opens the ordinary way -- so the line is the only evidence. */
    if (G::isPerfProbe) {
        const QVariantMap fp = filters ? filters->persistableState() : QVariantMap();
        qDebug().noquote() << "[PERF] saveLibraryState  enabled =" << restoreLibraryState
                           << " scopeIsCatalog =" << (G::scope == G::Scope::Catalog)
                           << " rows =" << (dm ? dm->rowCount() : -1)
                           << " sortColumn =" << sortColumn
                           << " reverse =" << sortReverseAction->isChecked()
                           << " items =" << fp.value("items").toStringList()
                                                .replaceInStrings(QChar(0x1f), "|");
    }
    if (!restoreLibraryState || G::scope != G::Scope::Catalog || !filters) return;
    /*  NEVER AN EMPTY LIBRARY. Once closeEvent's teardown has cleared the model and
        reset the filters, a second save (a second close, or anything else that reaches
        here late) would record THAT -- nothing checked -- over the state the user left,
        which is what the first end-to-end test of this found in settings.ini. A Library with no rows is not a state to reopen. */
    if (!dm || dm->rowCount() == 0) return;
    settings->beginGroup("LibraryState");
    settings->setValue("filters", filters->persistableState());
    settings->setValue("selection", selectionKeysToSave());
    settings->endGroup();
}

void MW::saveFoldersState()
{
/*
    "Reopen as it was left", Folders half: the folders the user selected -- each root
    with its recurse flag, from folderRoots, since dm->folderList lists every subfolder
    of a recursive load -- and the Filters checks. Called from closeEvent before any
    teardown, only while Folders is the scope. Nothing loaded saves nothing, so the next
    start comes up waiting for a folder, as it was left.
*/
    if (G::isLogger) G::log("MW::saveFoldersState");
    if (!restoreLibraryState || G::scope != G::Scope::Folders) return;
    QVector<FolderRoot> roots = folderRoots;
    /*  A load that did not come through folderSelectionChange still has a folder. */
    if (roots.isEmpty() && dm && !dm->primaryFolderPath().isEmpty())
        roots.append({dm->primaryFolderPath(), false});
    QStringList saved;
    for (const FolderRoot &r : std::as_const(roots))
        saved << r.path + QChar(0x1f) + (r.recurse ? "1" : "0");
    settings->beginGroup("FoldersState");
    settings->setValue("roots", saved);
    settings->setValue("filters", filters && dm && dm->rowCount()
                                      ? filters->persistableState() : QVariantMap());
    settings->setValue("selection", selectionKeysToSave());
    settings->endGroup();
}

void MW::restoreFoldersState()
{
/*
    Start-up, Folders half of "Reopen as it was left": reselect the saved folders and
    queue their filters.

    THE FIRST FOLDER REPLACES, THE REST ADD -- the shape of a click followed by
    Cmd-clicks. FSTree::select (the Recent Folders route) gives the first one a click's
    highlight, bookmark sync and load; FSTree::addFolderToSelection adds each other one
    without a reset, which the DataModel queues behind it like a Shift-range.

    THE FILTERS ride the after-build restore a folder add uses (restoreFiltersPending ->
    restoreFiltersAfterFolderChange). foldersFilterRestorePending exempts it from the
    MW::reset the first load begins with -- the reset that otherwise discards checks
    belonging to the previous set -- and the later adds see restoreFiltersPending already
    set, so they do not overwrite it with an empty save.

    Folders that no longer exist (an unplugged drive) are skipped silently; select()'s
    "not found" popup is for a click. Before this group existed only lastDir was kept, so
    that is the fallback.
*/
    if (G::isLogger) G::log("MW::restoreFoldersState");
    QStringList saved;
    QVariantMap f;
    QStringList selection;
    if (settings->childGroups().contains("FoldersState")) {
        settings->beginGroup("FoldersState");
        saved = settings->value("roots").toStringList();
        f = settings->value("filters").toMap();
        selection = settings->value("selection").toStringList();
        settings->endGroup();
    }
    else if (!lastDir.isEmpty()) {
        saved << lastDir + QChar(0x1f) + "0";
    }

    QVector<FolderRoot> roots;
    for (const QString &line : std::as_const(saved)) {
        const QStringList parts = line.split(QChar(0x1f));
        if (parts.isEmpty() || !QDir(parts.at(0)).exists()) continue;
        roots.append({parts.at(0), parts.value(1) == "1"});
    }
    if (roots.isEmpty()) return;

    const bool haveFilters = filters && !f.value("items").toStringList().isEmpty();
    if (haveFilters) {
        filters->setStateToRestore(f);
        restoreFiltersPending = true;
        foldersFilterRestorePending = true;
    }

    const QString src = "MW::restoreFoldersState";
    const FolderRoot &first = roots.first();
    /*  Before the select: folderChanged reads folderAndFileChangePath as the load's
        start row, and the first load begins inside fsTree->select. */
    queueSelectionRestore(selection, G::Scope::Folders, roots.size());
    if (!fsTree->select(first.path, first.recurse ? "Recurse" : "None", src)) {
        foldersFilterRestorePending = false;
        restoreFiltersPending = false;
        cancelSelectionRestore();
        return;
    }
    for (int i = 1; i < roots.size(); ++i)
        fsTree->addFolderToSelection(roots.at(i).path, roots.at(i).recurse);
    fsTree->scrollToCurrentWhenLoaded(first.path);
}

void MW::queueLibraryStateRestore()
{
/*
    At start, before the Library loads: read the saved filters and selection and queue
    them. The sort is not part of this: loadSettings has already read it, and every load
    ends with it (applySortAfterLoad).

    THE FILTERS go to the after-build path a folder change uses (restoreFiltersPending ->
    MW::restoreFiltersAfterFolderChange -> Filters::restore + one filterChange). That path
    runs when the filter BUILD finishes, and the build only runs while the Filters panel
    is showing -- so a restored filter is never applied where it cannot be seen: with
    the panel hidden it lands the moment the panel is opened. (The first cut tested the
    dock's visibility HERE, in showEvent, where it is not yet settled, and so restored
    nothing.)
*/
    if (!settings->childGroups().contains("LibraryState")) return;
    settings->beginGroup("LibraryState");
    const QVariantMap f = settings->value("filters").toMap();
    const QStringList selection = settings->value("selection").toStringList();
    settings->endGroup();
    queueSelectionRestore(selection, G::Scope::Catalog);
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] queueLibraryStateRestore  items ="
                           << f.value("items").toStringList()
                                  .replaceInStrings(QChar(0x1f), "|");

    if (filters && !f.value("items").toStringList().isEmpty()) {
        filters->setStateToRestore(f);
        restoreFiltersPending = true;
        libraryFilterRestorePending = true;
    }
}

void MW::applySortAfterLoad()
{
/*
    THE SORT ONLY CHANGES WHEN THE USER CHANGES IT. Every fill leaves the proxy in source
    order (DataModel::restoreProxySortAfterLoad), and metadataComplete used to match the
    Sort menu to that by ticking File Name, so opening or adding a folder dropped the
    user's sort. Now the load ends with the chosen sort (sortColumn, isReverseSort) put
    back, including one chosen while the metadata was still being read, which sortChange
    could not run then.

    File Name ascending in Folders is the order the fill already made (by path, so each
    folder's images stay together): nothing to sort. The Library fills in its own order,
    so there it is sorted.
*/
    if (G::isLogger) G::log("MW::applySortAfterLoad");
    updateSortColumn(sortColumn);
    if (!dm->rowCount()) return;
    if (G::scope == G::Scope::Folders && sortColumn == G::NameColumn && !isReverseSort
        && dm->sf->sortColumn() < 0) return;
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] applySortAfterLoad  column =" << sortColumn
                           << " reverse =" << isReverseSort;
    sortChange("MW::applySortAfterLoad");
}

QStringList MW::selectionKeysToSave() const
{
/*
    The selection as keys, the CURRENT IMAGE FIRST -- it is what the load starts at and
    what the loupe shows. A selection larger than kMax saves the current image alone: a
    Select All of a whole library is not a choice worth a megabyte of settings.ini, and
    putting back half of one would be worse than putting back none.
*/
    constexpr int kMax = 5000;
    QStringList keys;
    if (!dm || dm->currentKey.isEmpty()) return keys;
    keys << dm->currentKey;
    if (!sel || !sel->sm) return keys;
    const QModelIndexList rows = RowSelection::Rows(sel->sm);
    if (rows.size() > kMax) return keys;
    for (const QModelIndex &idx : rows) {
        const QString key = idx.data(G::KeyRole).toString();
        if (!key.isEmpty() && key != dm->currentKey) keys << key;
    }
    return keys;
}

void MW::queueSelectionRestore(const QStringList &keys, G::Scope scope, int loads)
{
/*
    Put a saved selection back after the next load in scope. TWO HALVES, as
    restoreParkedLibrary found it needed for the current image alone:

      - folderAndFileChangePath makes the current image the load's START ROW
        (MW::folderChanged), so the loupe, the image cache and MetaRead begin there
        rather than at row 0;
      - the selection itself is applied BY KEY at metadataLoaded, which is emitted
        at the end of metadataComplete past every sort (the Library's restored one
        included). A proxy row taken earlier can name another image by then.

    A filter restore lands later still (when its build finishes), and filterChange
    saves and recovers the selection around it -- the rows were visible under the
    same filters when the selection was saved.

    LOADS: how many loads the restore may span. Folders restores several roots as a
    first load plus one add per further root, each ending in its own metadataLoaded; an
    image in a later root is not in the model at the first. Each one applies what is
    there, and the restore ends when every key is found or the loads run out.

    A SECOND QUEUE FOR THE SAME CURRENT IMAGE KEEPS THE LONGER LIST: at start-up the
    snapshot path (restoreParkedLibrary) queues its current image after the LibraryState
    selection has been queued, and must not shrink it to one image.
*/
    if (keys.isEmpty() || keys.first().isEmpty()) return;
    if (!pendingSelectionKeys.isEmpty() && pendingSelectionScope == scope
        && pendingSelectionKeys.first() == keys.first()
        && pendingSelectionKeys.size() >= keys.size()) {
        folderAndFileChangePath = keys.first();
        return;
    }
    cancelSelectionRestore();
    pendingSelectionKeys = keys;
    pendingSelectionScope = scope;
    pendingSelectionLoads = qMax(1, loads);
    folderAndFileChangePath = keys.first();
    selectionRestoreConn = connect(this, &MW::metadataLoaded,
                                   this, &MW::applySelectionRestore);
}

void MW::applySelectionRestore()
{
    const QStringList keys = pendingSelectionKeys;
    const G::Scope scope = pendingSelectionScope;
    if (keys.isEmpty() || G::scope != scope || !dm || !sel) {
        cancelSelectionRestore();
        return;
    }

    /*  A VERSION IN A CLOSED GROUP is in the model but not in the proxy, so its select
        would fail. Open its group first -- the group was open when the selection was
        saved (MW::writeSettings keeps the open groups, but a crash does not). Under
        Masters no group opens: the version's master stands in for it. */
    QStringList restore = keys;
    bool reFilter = false;
    for (QString &k : restore) {
        if (!VersionKey::isVersion(k) || dm->rowFromKey(k) < 0
            || dm->proxyRowFromKey(k) >= 0) continue;
        const QString master = VersionKey::sourceOf(k);
        if (dm->sf->mastersOnly()) { k = master; continue; }
        if (!dm->sf->versionsExpanded(master)) {
            dm->sf->setVersionsExpanded(master, true);
            reFilter = true;
        }
    }
    if (reFilter) filterChange("MW::applySelectionRestore");

    QList<int> rows;
    for (int i = 1; i < restore.size(); ++i) {
        const int r = dm->proxyRowFromKey(restore.at(i));
        if (r >= 0) rows << r;
    }
    const bool haveCurrent = dm->rowFromKey(restore.first()) >= 0;
    if (G::isPerfProbe)
        qDebug().noquote() << "[PERF] restore selection: current" << restore.first()
                           << (haveCurrent ? "found" : "GONE") << " others"
                           << rows.size() << "of" << restore.size() - 1;
    /*  The current image may be gone (deleted, filtered out of a smaller Library); the
        first surviving one then becomes current, as a click on it would. */
    if (haveCurrent) {
        /*  ASK THE SELECTION, NOT dm->currentKey. MW::folderChanged has already made the
            load's start row the datamodel's current image, so that test always passed
            in the Library and nothing was selected here: the selection waited for
            MetaRead to return the row, or for its whole pass when the index had already
            supplied the thumbnail, and then cleared the other rows restored below. */
        const QString selected = sel->sm
            ? sel->sm->currentIndex().siblingAtColumn(0).data(G::KeyRole).toString()
            : QString();
        const bool isCurrent = selected == restore.first()
                               && dm->currentKey == restore.first();
        if (!isCurrent && dm->proxyRowFromKey(restore.first()) >= 0)
            sel->select(restore.first());
        if (!rows.isEmpty()) sel->selectRows(rows, true);
    }
    else if (!rows.isEmpty()) {
        sel->selectRows(rows, false);
    }

    /*  Done when everything is found or no load is left to bring the rest in. */
    const bool allFound = haveCurrent && rows.size() == restore.size() - 1;
    if (allFound || --pendingSelectionLoads <= 0) cancelSelectionRestore();
}

void MW::cancelSelectionRestore()
{
    if (selectionRestoreConn) disconnect(selectionRestoreConn);
    selectionRestoreConn = QMetaObject::Connection();
    pendingSelectionKeys.clear();
    pendingSelectionLoads = 0;
}

void MW::syncLibTreeFromFilters()
{
    /*  The Collections panel is the other view of a Filters category, pushed from the
        same places (every filter change and every build). */
    syncCollectionTreeFromFilters();
    syncPlaceListFromFilters();         // and the Places panel, in both scopes
    if (!libTree || !filters) return;
    QStringList inc, exc;
    filters->folderFilterState(inc, exc);
    libTree->syncFromFilters(inc, exc);
    if (bookmarks) bookmarks->syncFromLibraryFilter(inc, exc);
}

void MW::showKeywordsDock()
{
/*
    Window > Keywords Panel. Shows it, raises it to the front of its tab group and loads
    the vocabulary -- reloading each time it is shown rather than on a timer, because the
    tree only changes when the user changes it or an import does, and a panel that is
    never open costs nothing to keep current.
*/
    if (G::isLogger) G::log("MW::showKeywordsDock");
    if (G::isInitializing) return;
    if (!keywordsDock) return;

    const bool wanted = keywordsDockVisibleAction->isChecked();
    keywordsDock->setVisible(wanted);
    if (!wanted) return;

    keywordsDock->raise();
    ensureKeywordVocabLoaded(/*withCounts*/ false);
    scheduleKeywordCountsRefresh();         // coalesced with visibilityChanged's
    /*  The dock was hidden, so the selection-driven refresh has been skipping it; fill
        the tags and the dots now that it is on screen. */
    refreshKeywordsDock();
}

void MW::showCatalogDock()
/*
    File > Open Library / Shift+O (and Window > Catalog Panel without the Filter dock).

    WITH THE FILTER DOCK this is not a second panel but a SCOPE: show the Filter dock,
    switch it to the Catalog scope and focus its box -- the same box the Folders scope
    types into, the same words, a different set to ask.

    Focusing the box is the point of the command: the user chose it to search, and a panel
    that appears with the cursor somewhere else just asks them to click. F2 then re-opens
    that box for as long as the Catalog stays the scope.
*/
{
    if (G::isLogger) G::log("MW::showCatalogDock");
    if (G::isInitializing) return;

    /*  Nothing catalogued: open the window that fills it rather than a search box that
        can only come back empty. See MW::catalogEmptyOpenManage. */
    if (catalogEmptyOpenManage("MW::showCatalogDock")) return;

    if (G::useFilterPanel) {
        if (!filterPanel) return;
        filterDock->setVisible(true);
        filterDock->raise();
        filterDockVisibleAction->setChecked(true);
        setScope(G::Scope::Catalog, "MW::showCatalogDock");
        filterPanel->focusSearch();
        return;
    }

    catalogDock->setVisible(true);
    catalogDock->raise();
    catalogDockVisibleAction->setChecked(true);
    catalogView->refresh();
    catalogView->focusSearch();
}

void MW::showFilterDock()
/*
    Called from folterDockVisibleAction.

    NOTE: When the filter tab is mouse clicked, MW::eventFilter calls
    MW::filterDockTabMousePress which triggers buildFilters->build().

    Do not attempt to build filters when the filter panel is not visible, as this
    can cause a crash if there are any videos in the mix.
*/
{
    if (G::isLogger) G::log("MW::toggleFilterDockVisibility");
    if (G::isInitializing) return;

    QDockWidget *dock = filterDock;
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;
    qDebug() << "MW::toggleFilterDockVisibility dockToggle =" << dockOption;

    switch (dockOption) {
    case SetFocus:
        filterDock->raise();
        filterDockVisibleAction->setChecked(true);
        if (!filters->filtersBuilt) {
            buildFiltersWhenModelReady(dm->instance);
        }
        break;
    case SetVisible:
        filterDock->setVisible(true);
        filterDock->raise();
        filterDockVisibleAction->setChecked(true);
        if (!filters->filtersBuilt) {
            buildFiltersWhenModelReady(dm->instance);
        }
    }
}

void MW::showMetadataDock() {
    if (!G::useInfoView) return;
    if (G::isLogger) G::log("MW::toggleMetadataDockVisibility");
    if (G::isInitializing) return;
    QDockWidget *dock = metadataDock;
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        metadataDock->raise();
        metadataDockVisibleAction->setChecked(true);
        break;
    case SetVisible:
        metadataDock->setVisible(true);
        metadataDock->raise();
        metadataDockVisibleAction->setChecked(true);
    }
}

void MW::showThumbDock()
{
    if (G::isLogger) G::log("MW::toggleThumbDockVisibity");

    if (G::isInitializing) {
        G::popup->showPopup("Please wait until initialization is completed.", 2000);
        return;
    }

    QDockWidget *dock = thumbDock;
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        thumbDock->raise();
        thumbDockVisibleAction->setChecked(true);
        break;

    case SetVisible:
        thumbDock->setVisible(true);
        thumbDock->raise();
        thumbView->scrollToRow(dm->scrollToIcon, "MW::toggleThumbDockVisibity");
        thumbDockVisibleAction->setChecked(true);
    }

    if (G::mode != "Grid" && !isFullScreen()) {
        wasThumbDockVisible = thumbDock->isVisible();
    }
//    /*
      qDebug() << "MW::toggleThumbDockVisibity"
             << "wasThumbDockVisible =" << wasThumbDockVisible
             << "G::mode =" << G::mode
             << "isNormalScreen =" << !isFullScreen()
             << "thumbDock->isVisible() =" << thumbDock->isVisible();
    //*/
}

void MW::showEmbelDock() {
    if (G::isLogger) G::log("MW::toggleEmbelDockVisibility");
    if (G::isInitializing) return;
    QDockWidget *dock = embelDock;
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        embelDock->raise();
        embelDockVisibleAction->setChecked(true);
        break;
    case SetVisible:
        embelDock->setVisible(true);
        embelDock->raise();
        embelDockVisibleAction->setChecked(true);
    }
}

bool MW::dockIsBehindTab(QDockWidget *dock)
{
/*
    A tabified dock that is not the front tab is still isVisible(), so its Window menu
    item reads checked. Choosing the item then should bring the panel forward, not hide
    a panel the user cannot see. See showDevelopDock / showHistoryDock.
*/
    return dock && dock->isVisible() && isDockTabified(dock) && !isSelectedDockTab(dock);
}

void MW::showDevelopDock() {
/*
    Window > Develop Editor Panel. A TOGGLE: the triggered action has already flipped its
    checked state, so unchecked hides the panel and checked shows and raises it. A panel
    hidden behind a sibling tab is raised instead of hidden (dockIsBehindTab). The
    Recipes panel is its own menu item and is no longer shown or hidden with this one.
*/
    if (G::isLogger) G::log("MW::showDevelopDock");
    if (G::isInitializing) return;
    QDockWidget *dock = developDock;
    if (!developDockVisibleAction->isChecked()) {
        if (!dockIsBehindTab(dock)) {
            developDock->setVisible(false);
            return;
        }
        developDockVisibleAction->setChecked(true);     // raise it instead
    }
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        developDock->raise();
        developDockVisibleAction->setChecked(true);
        break;
    case SetVisible:
        developDock->setVisible(true);
        developDock->raise();
        developDockVisibleAction->setChecked(true);
    }
}

void MW::showHistoryDock() {
/*
    Window > Recipes Panel. A TOGGLE, like showDevelopDock: unchecked hides the panel
    (all its sections), checked shows and raises it with the History section open.
    A panel behind a sibling tab is raised rather than hidden.
*/
    if (G::isLogger) G::log("MW::showHistoryDock");
    if (G::isInitializing) return;
    QDockWidget *dock = historyDock;
    if (!dock) return;
    if (!historyDockVisibleAction->isChecked()) {
        if (!dockIsBehindTab(dock)) {
            historyDock->setVisible(false);
            return;
        }
        historyDockVisibleAction->setChecked(true);     // raise it instead
    }
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        historyDock->raise();
        historyDockVisibleAction->setChecked(true);
        break;
    case SetVisible:
        historyDock->setVisible(true);
        historyDock->raise();
        historyDockVisibleAction->setChecked(true);
    }
    /* "H" means "show me the history", so open the section if it was folded away. */
    if (historyPanel) historyPanel->expandHistory();
}

void MW::showPresetsDock() {
/*
    The Develop action row's (hidden) color-wheel button. Presets is a SECTION of the
    Recipes panel, not a dock of its own, so this raises that panel and opens the
    section. It only ever shows.
*/
    if (G::isLogger) G::log("MW::showPresetsDock");
    if (G::isInitializing) return;
    QDockWidget *dock = historyDock;
    if (!dock) return;
    if (isDockTabified(dock) && !isSelectedDockTab(dock)) dockOption = SetFocus;
    else dockOption = SetVisible;

    switch (dockOption) {
    case SetFocus:
        historyDock->raise();
        historyDockVisibleAction->setChecked(true);
        break;
    case SetVisible:
        historyDock->setVisible(true);
        historyDock->raise();
        historyDockVisibleAction->setChecked(true);
    }
    if (historyPanel) historyPanel->expandPresets();
    /* raise() may not emit visibilityChanged (a tabified dock was already "visible"). */
    updateDevelopPresetBtn();
}

void MW::setMenuBarVisibility()
{
    if (G::isLogger) G::log("MW::setMenuBarVisibility");
    // menuBar()->setVisible(menuBarVisibleAction->isChecked());
}

void MW::setStatusBarVisibility()
{
    if (G::isLogger) G::log("MW::setStatusBarVisibility");
    statusBar()->setVisible(statusBarVisibleAction->isChecked());
}

void MW::setCacheStatusVisibility()
{
    if (G::isLogger) G::log("MW::setCacheStatusVisibility");
    /* Progress manages its own container visibility from its row content (see
       Progress::updateContainerVisibility), so nothing to toggle here. The cache
       rows are gated by the preference via setCacheProgressEnabled. */
}

void MW::setProgress(int value)
{
/*
    Used by ingest to show progress on left side of status bar.
*/
    if (G::isLogger) G::log("MW::setProgress");
    if (value < 0 || value > 100) {
        progressBar->setVisible(false);
        return;
    }
    progressBar->setValue(value);
    progressBar->setVisible(true);
    progressBar->repaint();
}

void MW::setDragStatus(const QString &msg)
{
    if (msg.isEmpty()) {
        updateStatus(true, "", "MW::setDragStatus");
        return;
    }
    statusLabel->setText("    " + msg + "    ");
    statusLabel->repaint();
}

// not used rgh ??
void MW::setStatus(QString state)
{
    if (G::isLogger) G::log("MW::setStatus");
    statusLabel->setText("    " + state + "    ");
}

void MW::setIngested()
{
/*
    Called after ingest to update the DataModel and the filter.  Picked -> "Ingested"
    is an unpick as far as the saved picks go (DataModel::setData writes it through,
    Datamodel/savedpicks.h), so an ingested cull does not come back picked.
*/
    if (G::isLogger) G::log("MW::setIngested");
    for (int sfRow = 0; sfRow < dm->sf->rowCount(); ++sfRow) {
        if (dm->sf->index(sfRow, G::PickColumn).data().toString() == "Picked") {
            emit setValSf(sfRow, G::IngestedColumn, true, dm->instance,
                          "MW::setIngested", Qt::EditRole);
            emit setValSf(sfRow, G::PickColumn, "Ingested", dm->instance,
                          "MW::setIngested", Qt::EditRole);
        }
    }

    // update filter counts
    buildFilters->updateCategory(BuildFilters::PickEdit, BuildFilters::NoAfterAction);

    // picks are now "Ingested"; disable ingest if nothing left picked
    updatePickDependentActions();
}

void MW::setCombineRawJpg()
{
    if (G::isLogger)
        G::log("MW::setCombineRawJpg");

    /* Block toggling only while a folder is loading (rows exist but metadata is
       still being read); toggling is allowed when no folder is loaded.  The trigger
       (menu action or status-bar button) has already flipped combineRawJpgAction's
       checked state, so restore it to match combineRawJpg, keeping the two in sync;
       otherwise the action desyncs from the flag and a later click is wasted
       re-aligning them instead of toggling. */
    if (dm->rowCount() && !G::allMetadataAttempted) {
        combineRawJpgAction->setChecked(combineRawJpg);
        QString msg = "Folder is still loading.  Try again when the folder has loaded.";
        G::popup->showPopup(msg, 2000);
        updateStatusBar();
        return;
    }

    // flag used in MW, dm and sf, fsTree, bookmarks
    combineRawJpg = combineRawJpgAction->isChecked();
    settings->setValue("combineRawJpg", combineRawJpg);
    G::combineRawJpg = combineRawJpg;
    dm->sf->combineRawJpg = combineRawJpg;
    fsTree->combineRawJpg = combineRawJpg;
    bookmarks->combineRawJpg = combineRawJpg;

    if (!dm->rowCount()) {
        /* No folder loaded: record the setting and refresh the folder/bookmark image
           counts so they reflect the new pairing; skip the datamodel/proxy rebuild. */
        fsTree->refreshModel();
        refreshBookmarks();
        updateStatusBar();
        return;
    }

    QString msg;
    if (combineRawJpg) msg = "Combining Raw + Jpg pairs.  This could take a moment.";
    else msg = "Separating Raw + Jpg pairs.  This could take a moment.";
    G::popup->showPopup(msg);
    if (G::useProcessEvents) qApp->processEvents();

    // prevent crash when there are videos (did not work)
    // stop();

    updateStatusBar();

    // update image counts
    fsTree->refreshModel();
    refreshBookmarks();
    // qDebug() << "MW::setCombineRawJpg combineRawJpg =" << combineRawJpg;

   // update the datamodel type column
   QString src = "setCombinedRawJpg";
   for (int dmRow = 0; dmRow < dm->rowCount(); ++dmRow) {
       QModelIndex idx = dm->index(dmRow, 0);
       if (idx.data(G::DupIsJpgRole).toBool()) {
           QString rawType = idx.data(G::DupRawTypeRole).toString();
           QModelIndex typeIdx = dm->index(dmRow, G::TypeColumn);
           if (combineRawJpg) {
               emit setValDm(dmRow, G::TypeColumn, "JPG+" + rawType,
                             dm->instance, src, Qt::EditRole);
           }
           else {
               emit setValDm(dmRow, G::TypeColumn, "JPG",
                             dm->instance, src, Qt::EditRole);
           }
       }
   }

   // update elements available to sort and filter
   dm->rebuildTypeFilter();

   // redo the filter to either combine or separate the raw and jpg files
   filterChange("MW::setCombineRawJpg");

   /* The proxy baseline changed (raw+jpg pairs collapsed or expanded) without a
      Filters-tree change, so the unfiltered counts must be recomputed as well as the
      filtered counts.  filterChange only refreshes filtered counts. */
   buildFilters->updateAllCounts();

   updateStatusBar();

   G::popup->close();
}

void MW::refreshViewsOnCacheChange(QString fPath, bool isCached, QString src)
{
/*
    When an image is added or removed from the image cache in ImageCache a signal
    triggers this slot. The thumbView and gridView thumbnail is refreshed to update the
    cache badge.

    If the image is the current one, then imageView is called.

*/
    IngestProbe::Scope _ip("MW::refreshViewsOnCacheChange");
    QString srcFun = "MW::refreshViewsOnCacheChange";

    int sfRow = dm->proxyRowFromKey(fPath, "MW::refreshViewsOnCacheChange");

    if (sfRow == -1) {
        QString msg = "No sfRow for fPath = " + fPath + " src = " + src;
        qWarning() << "WARNING:" << srcFun << msg;
        return;
    }

    /* Compare by path, not row, to decide whether the loupe must reload. MW::refresh()
       can re-sort the proxy and recompute dm->currentSfRow (via currentDmIdx), leaving
       it off by one relative to the row that was just (re)cached. currentKey tracks
       the selected image and is not disturbed by that re-sort, so a same-path content
       change (e.g. a re-embellished image already in the folder) is correctly seen as
       the current image and the loupe is refreshed. */
    bool isCurrent = (fPath == dm->currentKey);
    QModelIndex sfIdx = dm->sf->index(sfRow, 0);
    bool isVideo = dm->sf->index(sfRow, G::VideoColumn).data().toBool();

    if (G::isLogger) {
        QString msg = "Row " + QString::number(sfRow) + " " + fPath;
        G::log("MW::refreshViewsOnCacheChange", msg);
    }
    /*
    qDebug() << "MW::refreshViewsOnCacheChange"
             << "sfRow =" << sfRow
             << "isCached =" << isCached
             << "isCurrent =" << isCurrent
             << "src =" << src
                ; //*/

    if (sfRow == -1) {
        QString msg = "Image not found, maybe sudden folder change.";
        G::issue("Warning", msg, "MW::refreshViewsOnCacheChange");
        return;
    }

    if (isCached && isCurrent && !isVideo) {
        // qDebug() << "MW::refreshViewsOnCacheChange call imageView->loadImage" << fPath;
        /*  THE OTHER END OF A LOUPE MISS. fileSelectionChange left the loupe blank
            because the image was not cached; this is the moment it is filled in, and the
            gap between the two is exactly how long the user looked at nothing. */
        if (G::isIngestProbe) IngestProbe::Instance().NoteLoupeRepair(fPath);
        if (!inMapModule()) centralLayout->setCurrentIndex(prevCentralView);
        /* The Develop-entry re-decode has landed: the chip stops saying so (it is
           refreshed by applyDevelopPreviewIfEdited below). */
        if (fPath == developEntryDecodePath) developEntryDecodePath.clear();
        imageView->loadImage(fPath, true, "MW::refreshViewsOnCacheChange");
        /*  DON'T FLASH THE UNDEVELOPED IMAGE. loadImage above paints the decode -- the
            picture WITHOUT the saved recipe. In Develop that is the one thing the user
            has already decided to change, and applyDevelopPreviewIfEdited below only
            SCHEDULES the render that fixes it, so the naked decode owned the loupe for
            the seconds that render took. A cropped recipe made it obvious: the frame
            jumped back to the original aspect and then snapped to the crop again.

            The cached develop preview is that render's result from last time and is
            already on disk, so paint it over the decode as an interim and let the render
            replace it. Repainting rather than skipping loadImage keeps its bookkeeping
            (isLoaded, currentImagePath, the captured zoom/pan) intact, and both paints
            happen in this one slot call, so the decode never reaches the screen.

            Same substitution, and the same reasoning, as the Develop entry hook in
            MW::setOperationMode and the cache-miss branch in MW::fileSelectionChange. */
        if (currentDevelopEditsVisible()) {
            const QImage cachedPreview = devPreview(fPath);
            if (!cachedPreview.isNull() && imageView->loadImageInterim(fPath, cachedPreview))
                developInterimIsDevPreview = true;
        }
        applyDevelopPreviewIfEdited();   // overlay saved develop edits once the decode is cached
        updateClassification();
        revealInfoOverlayOnce();
    }

    thumbView->refreshIcon(sfIdx, srcFun);
    gridView->refreshIcon(sfIdx, srcFun);

    return;
}

void MW::updateClassification()
{
/*
    Each image in the datamodel can be assigned a variety of classifications:
        - picked
        - rating (1 - 5)
        - color class (some programs like lightroom call this "label"

    The classifications are combined in a badge (a circle pixmap).  This function updates
    the badge based on the values in the datamodel.

    The function is called when the user changes a classification and when a new folder
    is selected.  If the previous folder active image had a visible classification badge
    and then the user switches to a folder with no images or ejects the drive then make
    sure the classification label is not visible.
*/
    IngestProbe::Scope _ip("MW::updateClassification");
    if (G::isLogger) G::log("MW::updateClassification");
    // check if still in a folder with images
    if (dm->rowCount() < 1) {
        imageView->classificationLabel->setVisible(false);
    }
    int row = thumbView->currentIndex().row();
    isPick = dm->sf->index(row, G::PickColumn).data(Qt::EditRole).toString() == "Picked";
    isReject = dm->sf->index(row, G::PickColumn).data(Qt::EditRole).toString() == "Rejected";
    rating = dm->sf->index(row, G::RatingColumn).data(Qt::EditRole).toString();
    colorClass = dm->sf->index(row, G::LabelColumn).data(Qt::EditRole).toString();
    if (rating == "0") rating = "";
    imageView->classificationLabel->setPick(isPick);
    imageView->classificationLabel->setReject(isReject);
    imageView->classificationLabel->setColorClass(colorClass);
    imageView->classificationLabel->setRating(rating);
    imageView->classificationLabel->setRatingColorVisibility(isRatingBadgeVisible);
    imageView->classificationLabel->refresh();

    if (G::mode == "Compare")
        compareImages->updateClassification(isPick, rating, colorClass,
                                            isRatingBadgeVisible,
                                            thumbView->currentIndex());
}

void MW::updateSidecarStatus(QString fPath)
{
/*
    A sidecar now exists for fPath. Record it on the row.

    THE DATAMODEL ROW, NOT THE PROXY ROW. This mapped the path through the PROXY and wrote
    with setValSf, so an image the current filter excludes -- which is exactly the case
    when the user is tagging inside a filtered set -- mapped to row -1 and the write went
    nowhere. The flag then stayed false with a sidecar on disk, and
    DataModel::catalogRowFor reported sidecarMtime = 0, which is enough to make the
    catalog skip the row forever (see Metadata::writeXMP). The datamodel row exists
    whether or not the proxy is showing it.

    The icon refresh still goes through the proxy, because that is what a VIEW draws, and
    an invalid index there simply means there is nothing on screen to repaint.
*/
    IngestProbe::Scope _ip("MW::updateSidecarStatus");
    QString srcFun = "MW::updateSidecarStatus";
    if (G::isLogger) G::log(srcFun, fPath);

    const int dmRow = dm->rowFromKey(fPath);
    if (dmRow < 0) return;
    emit setValDm(dmRow, G::SidecarColumn, true, dm->instance, srcFun, Qt::EditRole);

    const QModelIndex sfIdx = dm->proxyIndexFromKey(fPath);
    if (sfIdx.isValid()) thumbView->refreshIcon(sfIdx, srcFun);
}

void MW::setIgnoreAddThumbnailsDlg(bool ignore)
{
    qDebug() << "MW::setIgnoreAddThumbnailsDlg";
    settings->setValue("ignoreAddThumbnailsDlg", ignore);
    pref->setItemValue("ignoreAddThumbnailsDlg", !ignore); // means to show in preferences
    ignoreAddThumbnailsDlg = ignore;
}

void MW::setBackupModifiedFiles(bool isBackup)
{
    qDebug() << "MW::setBackupModifiedFiles";
    G::backupBeforeModifying = isBackup;
}

void MW::showMouseCursor()
{
    setCursor(QCursor(Qt::ArrowCursor));
}

void MW::hideMouseCursor()
{
    setCursor(QCursor(Qt::BlankCursor));
}
