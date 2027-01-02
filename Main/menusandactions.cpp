#include "Main/mainwindow.h"
#include "Utilities/helpcontents.h"
#include "Cache/devpreviewcache.h"
#include "Utilities/panelbuttonbar.h"
#include "Undo/undomanager.h"

/* The menu-text hint ("\t" + key) for a Develop-local action, which has no QKeySequence
   to supply one (see loadDevelopShortcuts). NativeText, so macOS shows the glyphs
   (Shift+Cmd+C as its symbols) and Windows / Linux the words. */
static QString developKeyHint(const char *portable)
{
    return "\t" + QKeySequence(QString::fromLatin1(portable))
                       .toString(QKeySequence::NativeText);
}

void MW::createActions()
{
    if (G::isLogger) G::log("MW::createActions");

    // disable go keys when property editors have focus  rgh chk if req'd
    connect(qApp, &QApplication::focusChanged, this, &MW::focusChange);

    createFileActions();            // File menu
    createIngestActions();          // Ingest Menu
    createEditActions();            // Edit Menu
    createGoActions();              // Go Menu
    createFilterActions();          // Filter Menu
    createSortActions();            // Sort Menu
    createUtilActions();            // Tools menu
    createViewActions();            // View menu
    createSlideShowActions();       // View > Slide Show submenu
    createWindowActions();          // Window menu
    createHelpActions();            // Help Menu
    createMiscActions();            // Misc
}

void MW::createFileActions()
{
    // File menu
    int n;          // used to populate action lists

    openAction = new QAction(tr("Open Folder..."), this);
    openAction->setObjectName("openFolder");
    openAction->setShortcutVisibleInContextMenu(true);
    addAction(openAction);
    connect(openAction, &QAction::triggered, this, &MW::openFolder);

    /*  Named for what it does, not "Refresh": it sits two rows below refreshFoldersAction
        (also "Refresh") in the File menu now, and two identical labels with different keys
        is no documentation at all. */
    refreshCurrentAction = new QAction(tr("Refresh Current Folder"), this);
    refreshCurrentAction->setObjectName("refresh");
    refreshCurrentAction->setShortcutVisibleInContextMenu(true);
    addAction(refreshCurrentAction);
    connect(refreshCurrentAction, &QAction::triggered, this, &MW::refresh);

    openUsbAction = new QAction(tr("Open Memory Card..."), this);
    openUsbAction->setObjectName("openUsbFolder");
    openUsbAction->setShortcutVisibleInContextMenu(true);
    addAction(openUsbAction);
    connect(openUsbAction, &QAction::triggered, this, &MW::openUsbFolder);

    openWithMenu = new QMenu(tr("Open With..."));
    openWithMenuAction = new QAction(tr("Open With..."), this);
    openWithMenuAction->setObjectName("openWithMenu");
    openWithMenuAction->setShortcutVisibleInContextMenu(true);
    addAction(openWithMenuAction);
    openWithMenuAction->setMenu(openWithMenu);

    manageAppAction = new QAction(tr("Manage External Applications"), this);
    manageAppAction->setObjectName("chooseApp");
    manageAppAction->setShortcutVisibleInContextMenu(true);
    addAction(manageAppAction);
    connect(manageAppAction, &QAction::triggered, this, &MW::externalAppManager);

    /* read external apps from QSettings */
    if (isSettings) {
        settings->beginGroup("ExternalApps");
        QStringList names = settings->childKeys();
        n = names.size();

        for (int i = 0; i < 10; ++i) {
            if (i < n) {
                /* The preferred sort order is prepended to the app names
                in writeSettings as QSettings does not honor order.  When
                loading the settings (here) we have to strip the sort char
                which is defined in the vector xAppShortcut.
                */
                QString name = names.at(i);
                externalApp.name = name.remove(0, 1);
                externalApp.path = settings->value(names.at(i)).toString();
                externalApps.append(externalApp);
            }
            else externalApp.name = "Future app" + QString::number(i);

            appActions.append(new QAction(externalApp.name, this));
            if (i < n) {
                appActions.at(i)->setShortcut(QKeySequence("Alt+" + xAppShortcut[i]));
                appActions.at(i)->setShortcutVisibleInContextMenu(true);
                appActions.at(i)->setText(externalApp.name);
                appActions.at(i)->setVisible(true);
                addAction(appActions.at(i));
            }
            if (i >= n) appActions.at(i)->setVisible(false);
            appActions.at(i)->setShortcut(QKeySequence("Alt+" + xAppShortcut[i]));
            connect(appActions.at(i), &QAction::triggered, this, &MW::runExternalApp);
        }
        addActions(appActions);
        settings->endGroup();

        // app arguments (optional) are in a sister group
        settings->beginGroup("ExternalAppArgs");
        QStringList args = settings->childKeys();
        n = args.size();
        for (int i = 0; i < 10; ++i) {
            if (i < n) {
                QString arg = args.at(i);
                externalApps[i].args = arg.remove(0, 1);
                externalApps[i].args = settings->value(args.at(i)).toString();
            }
        }
        settings->endGroup();
    }
    else {
        for (int i = 0; i < 10; ++i) {
            externalApp.name = "Future app" + QString::number(i);
            appActions.append(new QAction(externalApp.name, this));
            appActions.at(i)->setShortcut(QKeySequence("Alt+" + xAppShortcut[i]));
            connect(appActions.at(i), &QAction::triggered, this, &MW::runExternalApp);
        }
    }

    recentFoldersMenu = new QMenu(tr("Recent folders..."));
    recentFoldersAction = new QAction(tr("Recent folders..."), this);
    recentFoldersAction->setObjectName("recentFoldersAction");
    recentFoldersAction->setShortcutVisibleInContextMenu(true);
    addAction(recentFoldersAction);
    recentFoldersAction->setMenu(recentFoldersMenu);

    // general connection to handle invoking new recent folders
    // MacOS will not allow runtime menu insertions.  Cludge workaround
    // add 20 dummy menu items and then hide until use.
    n = recentFolders->count();
    for (int i = 0; i < maxRecentFolders; i++) {
        QString name;
        QString objName = "";
        if (i < n) {
            name = recentFolders->at(i);
            objName = "recentFolder" + QString::number(i);
        }
        else name = "Future recent folder" + QString::number(i);
        recentFolderActions.append(new QAction(name, this));
        if (i < n) {
            //            recentFolderActions.at(i)->setShortcut(QKeySequence("Ctrl+" + QString::number(i)));
            recentFolderActions.at(i)->setObjectName(objName);
            recentFolderActions.at(i)->setText(name);
            recentFolderActions.at(i)->setVisible(true);
            addAction(recentFolderActions.at(i));
        }
        if (i >= n) recentFolderActions.at(i)->setVisible(false);
        // see invokeRecentFolder
        //        connect(recentFolderActions.at(i), &QAction::triggered, this, &MW::openFolderFromRecent);
    }
    addActions(recentFolderActions);

    QString revealText = "Reveal";
    #ifdef Q_OS_WIN
    revealText = "Open in Explorer";
    #endif
    #ifdef Q_OS_MAC
    revealText = "Reveal in Finder";
    #endif
    #ifdef Q_OS_LINUX
    revealText = "Show in File Manager";
    #endif

    saveAsFileAction = new QAction("Save Preview as...", this);
    saveAsFileAction->setObjectName("saveAs");
    saveAsFileAction->setShortcutVisibleInContextMenu(true);
    addAction(saveAsFileAction);
    connect(saveAsFileAction, &QAction::triggered, this, &MW::saveAsFile);

    /* Export the selected images with their develop settings applied. ONE action for the
       File menu, the Develop menu and the thumbnail context menu, enabled in every mode:
       the export renders each image's STORED recipe (stackJobFor) and does not need the
       Develop session. Cmd/Ctrl+Shift+E (Lightroom's Export) works everywhere; it was X in
       Develop until 2026-11-01, but X is Reject in Browse and Flip in a Transform session. */
    exportDevelopedAction = new QAction(tr("Export Images..."), this);
    exportDevelopedAction->setObjectName("exportDeveloped");
    exportDevelopedAction->setShortcut(QKeySequence("Ctrl+Shift+E"));
    exportDevelopedAction->setShortcutVisibleInContextMenu(true);
    addAction(exportDevelopedAction);
    connect(exportDevelopedAction, &QAction::triggered, this, &MW::developExport);

    revealFileAction = new QAction(revealText, this);
    revealFileAction->setObjectName("openInFinder");
    revealFileAction->setShortcutVisibleInContextMenu(true);
    addAction(revealFileAction);
    connect(revealFileAction, &QAction::triggered, this, &MW::revealFile);

    revealFileActionFromContext = new QAction(revealText, this);
    revealFileActionFromContext->setObjectName("openInFinderFromContext");
    revealFileActionFromContext->setShortcutVisibleInContextMenu(true);
    addAction(revealFileActionFromContext);
    connect(revealFileActionFromContext, &QAction::triggered, this, &MW::revealFileFromContext);

    createFolderFromContextAction = new QAction("Create folder", this);
    createFolderFromContextAction->setObjectName("createFolderFromContext");
    createFolderFromContextAction->setShortcutVisibleInContextMenu(true);
    addAction(createFolderFromContextAction);
    connect(createFolderFromContextAction, &QAction::triggered, this, &MW::createFolderFromContext);

    copyFolderPathFromContextAction = new QAction("Copy folder path", this);
    copyFolderPathFromContextAction->setObjectName("copyPathFromContext");
    copyFolderPathFromContextAction->setShortcutVisibleInContextMenu(true);
    addAction(copyFolderPathFromContextAction);
    connect(copyFolderPathFromContextAction, &QAction::triggered, this, &MW::copyFolderPathFromContext);
    /* PROBE copy-path (temporary): enabled state at hover time, ie the instant before the
       user clicks the item in the open context menu. */
    connect(copyFolderPathFromContextAction, &QAction::hovered, this, [this]() {
        if (!G::isCopyPathProbe) return;
        qDebug().noquote() << "COPYPATH action hovered"
                           << "enabled =" << copyFolderPathFromContextAction->isEnabled()
                           << "text =" << copyFolderPathFromContextAction->text()
                           << "mouseOverFolderPath =" << mouseOverFolderPath;
    });
    connect(copyFolderPathFromContextAction, &QAction::changed, this, [this]() {
        if (!G::isCopyPathProbe) return;
        qDebug().noquote() << "COPYPATH action changed"
                           << "enabled =" << copyFolderPathFromContextAction->isEnabled()
                           << "menuOpen ="
                           << (QApplication::activePopupWidget() != nullptr);
    });

    copyImagePathFromContextAction = new QAction("Copy path(s)", this);
    copyImagePathFromContextAction->setObjectName("copyPathFromContext");
    copyImagePathFromContextAction->setShortcutVisibleInContextMenu(true);
    addAction(copyImagePathFromContextAction);
    connect(copyImagePathFromContextAction, &QAction::triggered, this, &MW::copyImagePathFromContext);

    renameAction = new QAction(tr("Rename images"), this);
    renameAction->setObjectName("renameFiles");
    renameAction->setShortcutVisibleInContextMenu(true);
    addAction(renameAction);
    connect(renameAction, &QAction::triggered, this, &MW::renameSelectedFiles);

    refreshFoldersAction = new QAction(tr("Refresh"), this);
    refreshFoldersAction->setObjectName("refresh");
    refreshFoldersAction->setShortcutVisibleInContextMenu(true);
    addAction(refreshFoldersAction);
    connect(refreshFoldersAction, &QAction::triggered, this, &MW::refresh);

    addNetworkDriveAction = new QAction(tr("Add network drive..."), this);
    addNetworkDriveAction->setObjectName("addNetworkDrive");
    addAction(addNetworkDriveAction);
    connect(addNetworkDriveAction, &QAction::triggered, this, &MW::addNetworkDrive);

    // shown only on a network drive's own row (MW::eventFilter)
    removeNetworkDriveAction = new QAction(tr("Remove network drive"), this);
    removeNetworkDriveAction->setObjectName("removeNetworkDrive");
    removeNetworkDriveAction->setVisible(false);
    addAction(removeNetworkDriveAction);
    connect(removeNetworkDriveAction, &QAction::triggered, this, &MW::removeNetworkDrive);

    /*  THE CATALOG'S TWO FILE COMMANDS. Both used to live in the Filter dock: a
        Folders|Catalog toggle at the top and a "Manage..." button under its footer.
        Opening the catalog is choosing what to browse, which is what the File menu is
        for, and which folders are indexed is configuration -- neither is part of the
        search surface, and putting them in the panel meant they were only findable by
        someone who had already opened it. Shift+O sits beside O (open a folder). */
    /*  LIBRARY, NOT CATALOG, in what the user browses: the Library is every catalog seen
        together (one today), and a catalog is one index with its folder rules -- which is
        why "Manage Catalog..." below keeps its word. The objectName stays "openCatalog",
        because saved shortcut customisations are keyed on it. */
    openCatalogAction = new QAction(tr("Open Library"), this);
    openCatalogAction->setObjectName("openCatalog");
    openCatalogAction->setShortcutVisibleInContextMenu(true);
    addAction(openCatalogAction);
    connect(openCatalogAction, &QAction::triggered, this, &MW::showCatalogDock);

    manageCatalogAction = new QAction(tr("Manage Catalog..."), this);
    manageCatalogAction->setObjectName("manageCatalog");
    manageCatalogAction->setShortcutVisibleInContextMenu(true);
    addAction(manageCatalogAction);
    connect(manageCatalogAction, &QAction::triggered, this, &MW::manageCatalogRoots);

    collapseFoldersAction = new QAction(tr("Collapse all folders"), this);
    collapseFoldersAction->setObjectName("collapseFolders");
    collapseFoldersAction->setShortcutVisibleInContextMenu(true);
    addAction(collapseFoldersAction);
    connect(collapseFoldersAction, &QAction::triggered, this, &MW::collapseAllFolders);
    /* Set initial enabled state; thereafter driven by FSTree expanded/collapsed signals */
    updateCollapseFoldersAction();

    showImageCountAction = new QAction(tr("Show image count"), this);
    showImageCountAction->setObjectName("showImageCount");
    showImageCountAction->setShortcutVisibleInContextMenu(true);
    showImageCountAction->setCheckable(true);
    //    showImageCountAction->setChecked(setting->value("showImageCount").toBool());
    addAction(showImageCountAction);
    connect(showImageCountAction, &QAction::triggered, this, &MW::setShowImageCount);

    addBookmarkActionFromContext = new QAction(tr("Add Bookmark"), this);
    addBookmarkActionFromContext->setObjectName("addBookmark");
    addBookmarkActionFromContext->setShortcutVisibleInContextMenu(true);
    addAction(addBookmarkActionFromContext);
    connect(addBookmarkActionFromContext, &QAction::triggered, this, &MW::addNewBookmarkFromContextMenu);

    removeBookmarkAction = new QAction(tr("Remove Bookmark"), this);
    removeBookmarkAction->setObjectName("removeBookmark");
    removeBookmarkAction->setShortcutVisibleInContextMenu(true);
    addAction(removeBookmarkAction);
    connect(removeBookmarkAction, &QAction::triggered, this, &MW::removeBookmark);

    refreshBookmarkAction = new QAction(tr("Refresh Bookmarks"), this);
    refreshBookmarkAction->setObjectName("refreshBookmarks");
    refreshBookmarkAction->setShortcutVisibleInContextMenu(true);
    addAction(refreshBookmarkAction);
    connect(refreshBookmarkAction, &QAction::triggered, this, &MW::refreshBookmarks);


    combineRawJpgAction = new QAction(tr("Combine Raw+Jpg"), this);
    combineRawJpgAction->setObjectName("combineRawJpg");
    combineRawJpgAction->setShortcutVisibleInContextMenu(true);
    combineRawJpgAction->setCheckable(true);
    if (isSettings && settings->contains("combineRawJpg")) combineRawJpgAction->setChecked(settings->value("combineRawJpg").toBool());
    else combineRawJpgAction->setChecked(false);
    addAction(combineRawJpgAction);
    connect(combineRawJpgAction, &QAction::triggered, this, &MW::setCombineRawJpg);

    /*  Versions (virtual copies): a command, not a switch -- it opens every version
        group (re-opening any the user collapsed from a badge) and sets the mode to All.
        A single group opens from its thumbnail's badge. */
    showAllVersionsAction = new QAction(tr("Show All Versions"), this);
    showAllVersionsAction->setObjectName("showAllVersions");
    showAllVersionsAction->setShortcutVisibleInContextMenu(true);
    addAction(showAllVersionsAction);
    connect(showAllVersionsAction, &QAction::triggered, this, [this] {
        setShowAllVersions(true);           // lifts Masters as well
    });

    // Move to trash / recycle bin
    QString moveFilesToWhatever;
    QString moveFolderToWhatever;
#ifdef Q_OS_WIN
    moveFilesToWhatever = "Move file(s) to recycle bin";
    moveFolderToWhatever = "Move folder to recycle bin";
#endif
#ifndef Q_OS_WIN
    moveFilesToWhatever = "Move file(s) to trash";
    moveFolderToWhatever = "Move folder to trash";
#endif
    /*  Delete and Backspace both delete, and they used to be two separate QActions -- the
        Backspace twin was never in a menu, so half the binding was invisible.  One action
        with setShortcuts() carries both, and the text names them the way pickAction names
        its two keys (see loadShortcuts). */
    deleteImagesAction = new QAction(moveFilesToWhatever, this);
    deleteImagesAction->setObjectName("deleteFiles");
    deleteImagesAction->setShortcutVisibleInContextMenu(true);
    {
        QList<QKeySequence> deleteKeys;
        deleteKeys << QKeySequence("Delete") << QKeySequence("Backspace");
        deleteImagesAction->setShortcuts(deleteKeys);
        deleteImagesAction->setText(QString("%1\t%2, %3").arg(moveFilesToWhatever)
            .arg(deleteKeys.at(0).toString(QKeySequence::NativeText))
            .arg(deleteKeys.at(1).toString(QKeySequence::NativeText)));
    }
    addAction(deleteImagesAction);
    connect(deleteImagesAction, &QAction::triggered, this, &MW::deleteSelectedFiles);

    /*  Select every rejected image, then run deleteImagesAction on that selection: the
        same confirmation, version handling and trash/recycle bin path as Delete. Ctrl is
        Cmd on macOS. */
    deleteRejectedAction = new QAction("Move rejected to trash", this);
#ifdef Q_OS_WIN
    deleteRejectedAction->setText("Move rejected to recycle bin");
#endif
    deleteRejectedAction->setObjectName("deleteRejected");
    deleteRejectedAction->setShortcutVisibleInContextMenu(true);
    {
        QList<QKeySequence> keys;
        keys << QKeySequence("Ctrl+Delete") << QKeySequence("Ctrl+Backspace");
        deleteRejectedAction->setShortcuts(keys);
        deleteRejectedAction->setText(QString("%1\t%2, %3").arg(deleteRejectedAction->text())
            .arg(keys.at(0).toString(QKeySequence::NativeText))
            .arg(keys.at(1).toString(QKeySequence::NativeText)));
    }
    addAction(deleteRejectedAction);
    connect(deleteRejectedAction, &QAction::triggered, this, &MW::deleteRejectedFiles);

    deleteActiveFolderAction = new QAction(moveFolderToWhatever, this);
    deleteActiveFolderAction->setObjectName("deleteActiveFolder");
    addAction(deleteActiveFolderAction);
    connect(deleteActiveFolderAction, &QAction::triggered, this, &MW::deleteFolder);

    // not being used due to risk of folder containing many subfolders with no indication to user
    deleteBookmarkFolderAction = new QAction(moveFolderToWhatever, this);
    deleteBookmarkFolderAction->setObjectName("deleteBookmarkFolder");
    addAction(deleteBookmarkFolderAction);
    connect(deleteBookmarkFolderAction, &QAction::triggered, this, &MW::deleteFolder);

    deleteFSTreeFolderAction = new QAction(moveFolderToWhatever, this);
    deleteFSTreeFolderAction->setObjectName("deleteFSTreeFolder");
    addAction(deleteFSTreeFolderAction);
    connect(deleteFSTreeFolderAction, &QAction::triggered, this, &MW::deleteFolder);

    /*  Place keeper for now: nothing is connected to it, so there is nothing to put in a
        menu.  Its "A" shortcut is therefore NOT set -- a bare letter that silently does
        nothing is worse than no key, and while it was claimed here ImageView had to take
        "A" back from it to run Auto Mask (see ImageView::event).  Restore the setShortcut
        line when Run Droplet is implemented, and add it to the Tools menu at the same
        time; MW::shortcutCoverage will insist on the menu item. */
    runDropletAction = new QAction(tr("Run Droplet"), this);
    runDropletAction->setObjectName("runDroplet");
    runDropletAction->setShortcutVisibleInContextMenu(true);
    addAction(runDropletAction);

    reportMetadataAction = new QAction(tr("Diagnostics Metadata"), this);
    reportMetadataAction->setObjectName("reportMetadata");
    reportMetadataAction->setShortcutVisibleInContextMenu(true);
    addAction(reportMetadataAction);
    connect(reportMetadataAction, &QAction::triggered, this, &MW::reportMetadata);

    // Appears in Winnow menu in OSX
    exitAction = new QAction(tr("Exit"), this);
    exitAction->setObjectName("exit");
    exitAction->setShortcutVisibleInContextMenu(true);
    addAction(exitAction);
    connect(exitAction, &QAction::triggered, this, &MW::close);
}

void MW::createIngestActions()
{
    // Ingest Menu
    int n;          // used to populate action lists

    pickAction = new QAction(tr("Toggle Pick"), this);
    pickAction->setObjectName("togglePick");
    pickAction->setShortcutVisibleInContextMenu(true);
    addAction(pickAction);
    connect(pickAction, &QAction::triggered, this, &MW::togglePick);

    pickMouseOverAction = new QAction(tr("Toggle Pick"), this);  // IconView context menu
    pickMouseOverAction->setObjectName("toggleMouseOverPick");
    pickAction->setShortcutVisibleInContextMenu(true);
    addAction(pickMouseOverAction);
    connect(pickMouseOverAction, &QAction::triggered, this, &MW::togglePick);
    //    connect(pickMouseOverAction, &QAction::triggered, this, &MW::togglePickMouseOver);

    pickUnlessRejectedAction = new QAction(tr("Toggle Pick unless rejected"), this);
    pickUnlessRejectedAction->setObjectName("pickUnlessRejected");
    pickUnlessRejectedAction->setShortcutVisibleInContextMenu(true);
    addAction(pickUnlessRejectedAction);
    connect(pickUnlessRejectedAction, &QAction::triggered, this, &MW::togglePickUnlessRejected);

    ingestAction = new QAction(tr("Ingest picks"), this);
    ingestAction->setObjectName("ingest");
    ingestAction->setShortcutVisibleInContextMenu(true);
    addAction(ingestAction);
    connect(ingestAction, &QAction::triggered, this, &MW::ingest);

    ingestHistoryFoldersMenu = new QMenu(tr("Ingest History folders..."));
    ingestHistoryFoldersAction = new QAction(tr("Ingest History..."), this);
    ingestHistoryFoldersAction->setObjectName("ingestHistoryFoldersAction");
    ingestHistoryFoldersAction->setShortcutVisibleInContextMenu(true);
    addAction(ingestHistoryFoldersAction);
    ingestHistoryFoldersAction->setMenu(ingestHistoryFoldersMenu);

    // general connection to add ingest history list as menu items
    // MacOS will not allow runtime menu insertions.  Cludge workaround
    // add 20 dummy menu items and then hide until use.
    n = ingestHistoryFolders->count();
    for (int i = 0; i < maxIngestHistoryFolders; i++) {
        QString name;
        QString objName = "";
        if (i < n) {
            name = ingestHistoryFolders->at(i);
            objName = "ingestHistoryFolder" + QString::number(i);
        }
        else name = "Future ingest history folder" + QString::number(i);
        ingestHistoryFolderActions.append(new QAction(name, this));
        if (i < n) {
            ingestHistoryFolderActions.at(i)->setObjectName(objName);
            ingestHistoryFolderActions.at(i)->setText(name);
            ingestHistoryFolderActions.at(i)->setVisible(true);
            addAction(ingestHistoryFolderActions.at(i));
        }
        if (i >= n) ingestHistoryFolderActions.at(i)->setVisible(false);
    }
    addActions(ingestHistoryFolderActions);

    ejectActionFromContextMenu = new QAction(tr("Eject"), this);
    ejectActionFromContextMenu->setObjectName("ejectUsbDriveFromContext");
    ejectActionFromContextMenu->setShortcutVisibleInContextMenu(true);
    addAction(ejectActionFromContextMenu);
    connect(ejectActionFromContextMenu, &QAction::triggered, this, &MW::ejectUsbFromContextMenu);

    eraseUsbAction = new QAction(tr("Erase Memory Card Images..."), this);
    eraseUsbAction->setObjectName("eraseUsbFolder");
    eraseUsbAction->setShortcutVisibleInContextMenu(true);
    addAction(eraseUsbAction);
    connect(eraseUsbAction, &QAction::triggered, this, &MW::eraseMemCardImages);

    eraseUsbActionFromContextMenu = new QAction(tr("Erase Memory Card Images"), this);
    eraseUsbActionFromContextMenu->setObjectName("eraseUsbFolderFromContext");
    eraseUsbActionFromContextMenu->setShortcutVisibleInContextMenu(true);
    addAction(eraseUsbActionFromContextMenu);
    connect(eraseUsbActionFromContextMenu, &QAction::triggered, this, &MW::eraseMemCardImagesFromContextMenu);
}

void MW::createEditActions()
{
    // Edit Menu

    /* Undo / Redo: platform keys (Cmd+Z / Cmd+Shift+Z on macOS, Ctrl+Z / Ctrl+Y on
       Windows), set in loadShortcuts outside the customizable table. Text, enabled
       state and its reason come from refreshUndoActions (Main/mwundo.cpp). A text
       field with the focus keeps its own undo: QLineEdit and QTextEdit claim these
       keys through ShortcutOverride. */
    if (!undoManager) {
        undoManager = new UndoManager(this);
        UndoManager::setApp(undoManager);   // CollectionStore, KeywordVocab record here
        connect(undoManager, &UndoManager::changed, this, &MW::refreshUndoActions);
    }
    undoAction = new QAction(tr("Undo"), this);
    undoAction->setObjectName("undo");
    undoAction->setShortcutVisibleInContextMenu(true);
    addAction(undoAction);
    connect(undoAction, &QAction::triggered, this, &MW::undoEdit);

    redoAction = new QAction(tr("Redo"), this);
    redoAction->setObjectName("redo");
    redoAction->setShortcutVisibleInContextMenu(true);
    addAction(redoAction);
    connect(redoAction, &QAction::triggered, this, &MW::redoEdit);

    selectAllAction = new QAction(tr("Select All"), this);
    selectAllAction->setObjectName("selectAll");
    selectAllAction->setShortcutVisibleInContextMenu(true);
    addAction(selectAllAction);
    connect(selectAllAction, &QAction::triggered, this, &MW::selectAllThumbs);

    invertSelectionAction = new QAction(tr("Invert Selection"), this);
    invertSelectionAction->setObjectName("invertSelection");
    invertSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(invertSelectionAction);
    connect(invertSelectionAction, &QAction::triggered, sel, &Selection::invert);

    /* Thumbnail right-click only: catalog scan of the selected images' folders. Its
       enabled state and reason are set as the menu opens (syncScanSelectionAction). */
    scanSelectionAction = new QAction(tr("Scan selection"), this);
    scanSelectionAction->setObjectName("scanSelection");
    connect(scanSelectionAction, &QAction::triggered, this, &MW::scanSelection);
    //    connect(invertSelectionAction, &QAction::triggered,
    //            thumbView, &IconView::invertSelection);

    rejectAction = new QAction(tr("Toggle Reject"), this);
    rejectAction->setObjectName("Reject");
    rejectAction->setShortcutVisibleInContextMenu(true);
    addAction(rejectAction);
    connect(rejectAction, &QAction::triggered, this, &MW::toggleReject);

    filterPickAction = new QAction(tr("Filter picks only"), this);
    filterPickAction->setObjectName("toggleFilterPick");
    filterPickAction->setShortcutVisibleInContextMenu(true);
    filterPickAction->setCheckable(true);
    filterPickAction->setChecked(false);
    addAction(filterPickAction);
    // lamda example
    connect(filterPickAction, &QAction::triggered, filters,
            [this](){filters->setPicksState(filterPickAction->isChecked());});

    clearPicksAction = new QAction(tr("Clear all picks"), this);
    clearPicksAction->setObjectName("clearPicks");
    clearPicksAction->setShortcutVisibleInContextMenu(true);
    clearPicksAction->setToolTip(tr("Unpick every loaded picked image, including picks "
                                    "hidden by the filters. Picks in folders not loaded "
                                    "are kept, and so are rejects. Undo with "
                                    "Edit > Undo."));
    addAction(clearPicksAction);
    connect(clearPicksAction, &QAction::triggered, this, &MW::clearPicks);

    rejectUnpickedClearPicksAction = new QAction(tr("Reject unpicked, clear picks"), this);
    rejectUnpickedClearPicksAction->setObjectName("rejectUnpickedClearPicks");
    rejectUnpickedClearPicksAction->setShortcutVisibleInContextMenu(true);
    rejectUnpickedClearPicksAction->setToolTip(tr("Reject every unpicked image in the "
                                                  "filtered view and unpick every picked "
                                                  "one, like Lightroom's Refine Photos. "
                                                  "Undo with Edit > Undo."));
    addAction(rejectUnpickedClearPicksAction);
    connect(rejectUnpickedClearPicksAction, &QAction::triggered,
            this, &MW::rejectUnpickedClearPicks);

    // //
    // QString moveFilesToWhatever;
    // QString moveFolderToWhatever;
    // #ifdef Q_OS_WIN
    // moveFilesToWhatever = "Move file(s) to recycle bin";
    // moveFolderToWhatever = "Move folder to recycle bin";
    // #endif
    // #ifdef Q_OS_MAC
    // moveFilesToWhatever = "Move file(s) to trash";
    // moveFolderToWhatever = "Move folder to trash";
    // #endif
    // deleteImagesAction = new QAction(moveFilesToWhatever, this);
    // deleteImagesAction->setObjectName("deleteFiles");
    // deleteImagesAction->setShortcutVisibleInContextMenu(true);
    // deleteImagesAction->setShortcut(QKeySequence("Delete"));
    // addAction(deleteImagesAction);
    // connect(deleteImagesAction, &QAction::triggered, this, &MW::deleteSelectedFiles);

    // deleteAction1 = new QAction(moveFilesToWhatever, this);
    // deleteAction1->setObjectName("backspaceDeleteFiles");
    // deleteAction1->setShortcutVisibleInContextMenu(true);
    // deleteAction1->setShortcut(QKeySequence("Backspace"));
    // addAction(deleteAction1);
    // connect(deleteAction1, &QAction::triggered, this, &MW::deleteSelectedFiles);

    // deleteActiveFolderAction = new QAction(moveFolderToWhatever, this);
    // deleteActiveFolderAction->setObjectName("deleteActiveFolder");
    // addAction(deleteActiveFolderAction);
    // connect(deleteActiveFolderAction, &QAction::triggered, this, &MW::deleteFolder);

    // // not being used due to risk of folder containing many subfolders with no indication to user
    // deleteBookmarkFolderAction = new QAction(moveFolderToWhatever, this);
    // deleteBookmarkFolderAction->setObjectName("deleteBookmarkFolder");
    // addAction(deleteBookmarkFolderAction);
    // connect(deleteBookmarkFolderAction, &QAction::triggered, this, &MW::deleteFolder);

    // deleteFSTreeFolderAction = new QAction(moveFolderToWhatever, this);
    // deleteFSTreeFolderAction->setObjectName("deleteFSTreeFolder");
    // addAction(deleteFSTreeFolderAction);
    // connect(deleteFSTreeFolderAction, &QAction::triggered, this, &MW::deleteFolder);

    shareFilesAction = new QAction(tr("Share..."), this);
    shareFilesAction->setObjectName("shareFiles");
    shareFilesAction->setShortcutVisibleInContextMenu(true);
    addAction(shareFilesAction);
    connect(shareFilesAction, &QAction::triggered, this, &MW::shareFiles);

    copyFilesAction = new QAction(tr("Copy files"), this);
    copyFilesAction->setObjectName("copyFiles");
    copyFilesAction->setShortcutVisibleInContextMenu(true);
    copyFilesAction->setShortcut(QKeySequence("Ctrl+C"));
    addAction(copyFilesAction);
    connect(copyFilesAction, &QAction::triggered, this, &MW::copyFiles);

    copyImageAction = new QAction(tr("Copy images"), this);
    copyImageAction->setObjectName("copyImage");
    copyImageAction->setShortcutVisibleInContextMenu(true);
    copyImageAction->setShortcut(QKeySequence("Ctrl+Shift+C"));
    addAction(copyImageAction);
    connect(copyImageAction, &QAction::triggered, imageView, &ImageView::copyImage);

    tokenTemplateEditorAction = new QAction(tr("Token template editor..."), this);
    tokenTemplateEditorAction->setObjectName("tokenTemplateEditorA");
    tokenTemplateEditorAction->setShortcutVisibleInContextMenu(true);
    addAction(tokenTemplateEditorAction);
    connect(tokenTemplateEditorAction, &QAction::triggered, infoString, &InfoString::tokenEditor);

    QString blank = QString(20, QChar(0x00A0));
    rate0Action = new QAction("Clear rating" + blank, this);
    rate0Action->setObjectName("Rate0");
    rate0Action->setShortcutVisibleInContextMenu(true);
    addAction(rate0Action);
    connect(rate0Action, &QAction::triggered, this, &MW::setRating);

    rate1Action = new QAction(tr("Set rating to 1"), this);
    rate1Action->setObjectName("Rate1");
    rate1Action->setShortcutVisibleInContextMenu(true);
    addAction(rate1Action);
    connect(rate1Action, &QAction::triggered, this, &MW::setRating);

    rate2Action = new QAction(tr("Set rating to 2"), this);
    rate2Action->setObjectName("Rate2");
    rate2Action->setShortcutVisibleInContextMenu(true);
    addAction(rate2Action);
    connect(rate2Action, &QAction::triggered, this, &MW::setRating);

    rate3Action = new QAction(tr("Set rating to 3"), this);
    rate3Action->setObjectName("Rate3");
    rate3Action->setShortcutVisibleInContextMenu(true);
    addAction(rate3Action);
    connect(rate3Action, &QAction::triggered, this, &MW::setRating);

    rate4Action = new QAction(tr("Set rating to 4"), this);
    rate4Action->setObjectName("Rate4");
    rate4Action->setShortcutVisibleInContextMenu(true);
    addAction(rate4Action);
    connect(rate4Action, &QAction::triggered, this, &MW::setRating);

    rate5Action = new QAction(tr("Set rating to 5"), this);
    rate5Action->setObjectName("Rate5");
    rate5Action->setShortcutVisibleInContextMenu(true);
    addAction(rate5Action);
    connect(rate5Action, &QAction::triggered, this, &MW::setRating);

    label0Action = new QAction(tr("Clear color"), this);
    label0Action->setObjectName("Label0");
    label0Action->setShortcutVisibleInContextMenu(true);
    addAction(label0Action);
    connect(label0Action, &QAction::triggered, this, &MW::setColorClass);

    label1Action = new QAction(tr("Set to Red"), this);
    label1Action->setObjectName("Label1");
    label1Action->setShortcutVisibleInContextMenu(true);
    addAction(label1Action);
    connect(label1Action, &QAction::triggered, this, &MW::setColorClass);

    label2Action = new QAction(tr("Set to Yellow"), this);
    label2Action->setObjectName("Label2");
    label2Action->setShortcutVisibleInContextMenu(true);
    addAction(label2Action);
    connect(label2Action, &QAction::triggered, this, &MW::setColorClass);

    label3Action = new QAction(tr("Set to Green"), this);
    label3Action->setObjectName("Label3");
    label3Action->setShortcutVisibleInContextMenu(true);
    addAction(label3Action);
    connect(label3Action, &QAction::triggered, this, &MW::setColorClass);

    label4Action = new QAction(tr("Set to Blue"), this);
    label4Action->setObjectName("Label4");
    label4Action->setShortcutVisibleInContextMenu(true);
    addAction(label4Action); connect(label4Action, &QAction::triggered, this, &MW::setColorClass);

    label5Action = new QAction(tr("Set to Purple"), this);
    label5Action->setObjectName("Label5");
    label5Action->setShortcutVisibleInContextMenu(true);
    addAction(label5Action);
    connect(label5Action, &QAction::triggered, this, &MW::setColorClass);

    /* Lightroom's B: the selection into (or, all in it already, out of) the target
       collection. Text, tooltip and enabled state from updateTargetCollectionActions. */
    addToTargetCollectionAction = new QAction(tr("Add to Target Collection"), this);
    addToTargetCollectionAction->setObjectName("addToTargetCollection");
    addToTargetCollectionAction->setShortcutVisibleInContextMenu(true);
    addAction(addToTargetCollectionAction);
    connect(addToTargetCollectionAction, &QAction::triggered,
            this, &MW::toggleSelectionInTargetCollection);

    /* The selection out of the collection(s) the grid is filtered to. Shown only while
       a collection is checked in the Collections panel (updateTargetCollectionActions). */
    removeFromCollectionAction = new QAction(tr("Remove Selected from Collection"), this);
    removeFromCollectionAction->setObjectName("removeFromCollection");
    removeFromCollectionAction->setVisible(false);
    addAction(removeFromCollectionAction);
    connect(removeFromCollectionAction, &QAction::triggered,
            this, &MW::removeSelectionFromShownCollections);

    /* Library duplicates: "these are meant to be here". Checked, enabled and its reason
       from updateDuplicateOkAction; see Main/mwduplicates.cpp. */
    duplicateOkAction = new QAction(tr("Duplicate Okay"), this);
    duplicateOkAction->setObjectName("duplicateOk");
    duplicateOkAction->setCheckable(true);
    duplicateOkAction->setShortcutVisibleInContextMenu(true);
    addAction(duplicateOkAction);
    connect(duplicateOkAction, &QAction::triggered, this, &MW::toggleDuplicateOk);

    showDuplicateTwinsAction = new QAction(tr("Show Duplicates of This Image"), this);
    showDuplicateTwinsAction->setObjectName("showDuplicateTwins");
    showDuplicateTwinsAction->setShortcutVisibleInContextMenu(true);
    addAction(showDuplicateTwinsAction);
    connect(showDuplicateTwinsAction, &QAction::triggered, this, &MW::showDuplicateTwins);

    /* Bursts: every frame of the selected images' bursts (Main/mwbursts.cpp). Enabled
       and its reason from updateSelectBurstAction. */
    selectBurstAction = new QAction(tr("Select This Burst"), this);
    selectBurstAction->setObjectName("selectBurst");
    selectBurstAction->setShortcutVisibleInContextMenu(true);
    addAction(selectBurstAction);
    connect(selectBurstAction, &QAction::triggered, this, &MW::selectBurst);
    selectBurstContextAction = new QAction(selectBurstAction->text(), this);
    selectBurstContextAction->setVisible(false);
    connect(selectBurstContextAction, &QAction::triggered, this, &MW::selectBurst);

    /* Not addAction'd and given no shortcut: the Edit menu's actions own those. */
    duplicateOkContextAction = new QAction(duplicateOkAction->text(), this);
    duplicateOkContextAction->setCheckable(true);
    duplicateOkContextAction->setVisible(false);
    connect(duplicateOkContextAction, &QAction::triggered, this, &MW::toggleDuplicateOk);
    showDuplicateTwinsContextAction = new QAction(showDuplicateTwinsAction->text(), this);
    showDuplicateTwinsContextAction->setVisible(false);
    connect(showDuplicateTwinsContextAction, &QAction::triggered,
            this, &MW::showDuplicateTwins);

    rotateRightAction = new QAction(tr("Rotate CW"), this);
    rotateRightAction->setObjectName("rotateRight");
    rotateRightAction->setShortcutVisibleInContextMenu(true);
    addAction(rotateRightAction);
    connect(rotateRightAction, &QAction::triggered, this, &MW::rotateRight);

    rotateLeftAction = new QAction(tr("Rotate CCW"), this);
    rotateLeftAction->setObjectName("rotateLeft");
    rotateLeftAction->setShortcutVisibleInContextMenu(true);
    addAction(rotateLeftAction);
    connect(rotateLeftAction, &QAction::triggered, this, &MW::rotateLeft);

    prefAction = new QAction(tr("Preferences"), this);
    prefAction->setObjectName("settings");
    prefAction->setShortcutVisibleInContextMenu(true);
    addAction(prefAction);
    connect(prefAction, &QAction::triggered, [this]() {preferences("");} );

    prefInfoAction = new QAction(tr("Hide or show info fields"), this);
    prefInfoAction->setObjectName("infosettings");
    prefInfoAction->setShortcutVisibleInContextMenu(true);
    addAction(prefInfoAction);
    connect(prefInfoAction, &QAction::triggered, this, &MW::infoViewPreferences);
}

void MW::createGoActions()
{
    // Go menu

    // show dummy shortcut for right
    keyRightAction = new QAction("Next\tRight Arrow", this);
    keyRightAction->setObjectName("nextImage");
    keyRightAction->setShortcutVisibleInContextMenu(true);
    addAction(keyRightAction);
    connect(keyRightAction, &QAction::triggered, this, &MW::keyRight);
    // connect(keyRightAction, &QAction::triggered, this, [this](){ keyRight(Qt::NoModifier); });

    // show dummy shortcut for left
    keyLeftAction = new QAction(tr("Previous\tLeft Arrow"), this);
    keyLeftAction->setObjectName("prevImage");
    keyLeftAction->setShortcutVisibleInContextMenu(true);
    addAction(keyLeftAction);
    connect(keyLeftAction, &QAction::triggered, this, &MW::keyLeft);

    keyUpAction = new QAction(tr("Up"), this);
    keyUpAction->setObjectName("moveUp");
    keyUpAction->setShortcutVisibleInContextMenu(true);
    addAction(keyUpAction);
    connect(keyUpAction, &QAction::triggered, this, &MW::keyUp);

    keyDownAction = new QAction(tr("Down"), this);
    keyDownAction->setObjectName("moveDown");
    keyDownAction->setShortcutVisibleInContextMenu(true);
    addAction(keyDownAction);
    connect(keyDownAction, &QAction::triggered, this, &MW::keyDown);

    keyPageUpAction = new QAction(tr("Prev Page"), this);
    keyPageUpAction->setObjectName("movePageUp");
    keyPageUpAction->setShortcutVisibleInContextMenu(true);
    addAction(keyPageUpAction);
    connect(keyPageUpAction, &QAction::triggered, this, &MW::keyPageUp);

    keyPageDownAction = new QAction(tr("Next Page"), this);
    keyPageDownAction->setObjectName("movePageDown");
    keyPageDownAction->setShortcutVisibleInContextMenu(true);
    addAction(keyPageDownAction);
    connect(keyPageDownAction, &QAction::triggered, this, &MW::keyPageDown);

    keyHomeAction = new QAction(tr("First"), this);
    keyHomeAction->setObjectName("firstImage");
    keyHomeAction->setShortcutVisibleInContextMenu(true);
    addAction(keyHomeAction);
    connect(keyHomeAction, &QAction::triggered, this, &MW::keyHome);

    keyEndAction = new QAction(tr("Last"), this);
    keyEndAction->setObjectName("lastImage");
    keyEndAction->setShortcutVisibleInContextMenu(true);
    addAction(keyEndAction);
    connect(keyEndAction, &QAction::triggered, this, &MW::keyEnd);

    keyRightAddToSelectionAction = new QAction(tr("Add Next to Selection"), this);
    keyRightAddToSelectionAction->setObjectName("addNextToSelectione");
    keyRightAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    keyRightAddToSelectionAction->setEnabled(true);
    addAction(keyRightAddToSelectionAction);
    connect(keyRightAddToSelectionAction, &QAction::triggered, this, &MW::keyRight);

    keyLeftAddToSelectionAction = new QAction(tr("Add Previous to Selection"), this);
    keyLeftAddToSelectionAction->setObjectName("addPrevToSelectione");
    keyLeftAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(keyLeftAddToSelectionAction);
    connect(keyLeftAddToSelectionAction, &QAction::triggered, this, &MW::keyLeft);

    keyUpAddToSelectionAction = new QAction(tr("Add Up to Selection"), this);
    keyUpAddToSelectionAction->setObjectName("addUpToSelectione");
    keyUpAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(keyUpAddToSelectionAction);
    connect(keyUpAddToSelectionAction, &QAction::triggered, this, &MW::keyUp);

    keyDownAddToSelectionAction = new QAction(tr("Add Down to Selection"), this);
    keyDownAddToSelectionAction->setObjectName("addDownToSelectione");
    keyDownAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(keyDownAddToSelectionAction);
    connect(keyDownAddToSelectionAction, &QAction::triggered, this, &MW::keyDown);

    keyPageUpAddToSelectionAction = new QAction(tr("Add Prev Page to Selection"), this);
    keyPageUpAddToSelectionAction->setObjectName("addPageUpToSelectione");
    keyPageUpAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(keyPageUpAddToSelectionAction);
    connect(keyPageUpAddToSelectionAction, &QAction::triggered, this, &MW::keyPageUp);

    keyPageDownAddToSelectionAction = new QAction(tr("Add Next Page to Selection"), this);
    keyPageDownAddToSelectionAction->setObjectName("addPageDownToSelectione");
    keyPageDownAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(keyPageDownAddToSelectionAction);
    connect(keyPageDownAddToSelectionAction, &QAction::triggered, this, &MW::keyPageDown);

    keyHomeAddToSelectionAction = new QAction(tr("Add all to First to Selection"), this);
    keyHomeAddToSelectionAction->setObjectName("addHomeToSelectione");
    keyHomeAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(keyHomeAddToSelectionAction);
    connect(keyHomeAddToSelectionAction, &QAction::triggered, this, &MW::keyHome);

    keyEndAddToSelectionAction = new QAction(tr("Add all to Last to Selection"), this);
    keyEndAddToSelectionAction->setObjectName("addEndToSelectione");
    keyEndAddToSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(keyEndAddToSelectionAction);
    connect(keyEndAddToSelectionAction, &QAction::triggered, this, &MW::keyEnd);

    jumpAction = new QAction(tr("Jump to Row"), this);
    jumpAction->setObjectName("jump");
    jumpAction->setShortcutVisibleInContextMenu(true);
    addAction(jumpAction);
    connect(jumpAction, &QAction::triggered, this, &MW::jump);

    gotoFolderAction = new QAction(tr("Go to Folder..."), this);
    gotoFolderAction->setObjectName("gotoFolder");
    /* Set here, not in loadShortcuts' default block: that block only runs for a profile
       with no saved Shortcuts group, so an existing user would never see a new default.
       loadShortcuts still overrides this if the user has customised the key. */
    gotoFolderAction->setShortcut(QKeySequence("Ctrl+Shift+G"));
    gotoFolderAction->setShortcutVisibleInContextMenu(true);
    addAction(gotoFolderAction);
    connect(gotoFolderAction, &QAction::triggered, this, &MW::gotoFolder);

    keyScrollLeftAction = new QAction(tr("Scroll Left"), this);
    keyScrollLeftAction->setObjectName("scrollLeft");
    keyScrollLeftAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollLeftAction);
    connect(keyScrollLeftAction, &QAction::triggered, this, &MW::keyScrollUp);

    keyScrollRightAction = new QAction(tr("Scroll Right"), this);
    keyScrollRightAction->setObjectName("scrollRight");
    keyScrollRightAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollRightAction);
    connect(keyScrollRightAction, &QAction::triggered, this, &MW::keyScrollDown);

    keyScrollUpAction = new QAction(tr("Scroll Up"), this);
    keyScrollUpAction->setObjectName("scrollUp");
    keyScrollUpAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollUpAction);
    connect(keyScrollUpAction, &QAction::triggered, this, &MW::keyScrollUp);

    keyScrollDownAction = new QAction(tr("Scroll Down"), this);
    keyScrollDownAction->setObjectName("scrollDown");
    keyScrollDownAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollDownAction);
    connect(keyScrollDownAction, &QAction::triggered, this, &MW::keyScrollDown);

    keyScrollPageUpAction = new QAction(tr("Scroll Prev Page"), this);
    keyScrollPageUpAction->setObjectName("scrollPageUp");
    keyScrollPageUpAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollPageUpAction);
    connect(keyScrollPageUpAction, &QAction::triggered, this, &MW::keyScrollPageUp);

    keyScrollPageDownAction = new QAction(tr("Scroll Next Page"), this);
    keyScrollPageDownAction->setObjectName("scrollPageDown");
    keyScrollPageDownAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollPageDownAction);
    connect(keyScrollPageDownAction, &QAction::triggered, this, &MW::keyScrollPageDown);

    keyScrollHomeAction = new QAction(tr("Scroll Home"), this);
    keyScrollHomeAction->setObjectName("scrollHome");
    keyScrollHomeAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollHomeAction);
    connect(keyScrollHomeAction, &QAction::triggered, this, &MW::keyScrollHome);

    keyScrollEndAction = new QAction(tr("Scroll End"), this);
    keyScrollEndAction->setObjectName("scrollEnd");
    keyScrollEndAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollEndAction);
    connect(keyScrollEndAction, &QAction::triggered, this, &MW::keyScrollEnd);

    keyScrollCurrentAction = new QAction(tr("Scroll Current"), this);
    keyScrollCurrentAction->setObjectName("scrollCurrent");
    keyScrollCurrentAction->setShortcutVisibleInContextMenu(true);
    addAction(keyScrollCurrentAction);
    connect(keyScrollCurrentAction, &QAction::triggered, this, &MW::keyScrollCurrent);

    /*  Library only: hidden in Folders by updateLibraryOnlyActions. In the File menu and
        the Filters panel and thumbnail context menus (not the Go menu). */
    syncFiltersFolderAction = new QAction(tr("Show current image folder in Filters"), this);
    syncFiltersFolderAction->setObjectName("syncFiltersFolder");
    syncFiltersFolderAction->setShortcutVisibleInContextMenu(true);
    syncFiltersFolderAction->setToolTip(tr("Expand the Folders category to the folder "
                                           "holding the image."));
    addAction(syncFiltersFolderAction);
    connect(syncFiltersFolderAction, &QAction::triggered, this, &MW::syncFiltersFolder);

    // Not a menu item - used by slide show
    randomImageAction = new QAction(tr("Random"), this);
    randomImageAction->setObjectName("randomImage");
    randomImageAction->setShortcutVisibleInContextMenu(true);
    addAction(randomImageAction);
    connect(randomImageAction, &QAction::triggered, sel, &Selection::random);
    //    connect(randomImageAction, &QAction::triggered, thumbView, &IconView::selectRandom);

    nextPickAction = new QAction(tr("Next Pick"), this);
    nextPickAction->setObjectName("nextPick");
    nextPickAction->setShortcutVisibleInContextMenu(true);
    addAction(nextPickAction);
    connect(nextPickAction, &QAction::triggered, sel, [this](){ sel->nextPick(Qt::NoModifier); });

    prevPickAction = new QAction(tr("Previous Pick"), this);
    prevPickAction->setObjectName("prevPick");
    prevPickAction->setShortcutVisibleInContextMenu(true);
    addAction(prevPickAction);
    connect(prevPickAction, &QAction::triggered, sel, [this](){ sel->prevPick(Qt::NoModifier); });
}

void MW::createFilterActions()
{
    // Filters

    clearAllFiltersAction = new QAction(tr("Clear all filters"), this);
    clearAllFiltersAction->setEnabled(filters && filters->isAnyFilter());
    clearAllFiltersAction->setObjectName("uncheckAllFilters");
    clearAllFiltersAction->setShortcutVisibleInContextMenu(true);
    addAction(clearAllFiltersAction);
    connect(clearAllFiltersAction, &QAction::triggered, this, &MW::clearAllFilters);

    expandAllFiltersAction = new QAction(tr("Expand all filters"), this);
    expandAllFiltersAction->setObjectName("expandAll");
    expandAllFiltersAction->setShortcutVisibleInContextMenu(true);
    addAction(expandAllFiltersAction);
    connect(expandAllFiltersAction, &QAction::triggered, filters, &Filters::expandAllFilters);

    collapseAllFiltersAction = new QAction(tr("Collapse all filters"), this);
    collapseAllFiltersAction->setObjectName("collapseAll");
    collapseAllFiltersAction->setShortcutVisibleInContextMenu(true);
    addAction(collapseAllFiltersAction);
    connect(collapseAllFiltersAction, &QAction::triggered, filters, &Filters::collapseAllFilters);

    expandCheckedFiltersAction = new QAction(tr("Expand checked filters"), this);
    expandCheckedFiltersAction->setObjectName("expandChecked");
    expandCheckedFiltersAction->setShortcutVisibleInContextMenu(true);
    addAction(expandCheckedFiltersAction);
    connect(expandCheckedFiltersAction, &QAction::triggered,
            filters, &Filters::expandCheckedFilters);

    filterSearchAction = new QAction(tr("Filter by search text"), this);
    filterSearchAction->setCheckable(true);
    filterSearchAction->setShortcutVisibleInContextMenu(true);
    addAction(filterSearchAction);
    connect(filterSearchAction, &QAction::triggered, this, &MW::searchTextEdit);

    filterRating1Action = new QAction(tr("Filter by rating 1"), this);
    filterRating1Action->setCheckable(true);
    filterRating1Action->setShortcutVisibleInContextMenu(true);
    addAction(filterRating1Action);
    connect(filterRating1Action, &QAction::triggered, this, &MW::quickFilter);

    filterRating2Action = new QAction(tr("Filter by rating 2"), this);
    filterRating2Action->setCheckable(true);
    filterRating2Action->setShortcutVisibleInContextMenu(true);
    addAction(filterRating2Action);
    connect(filterRating2Action,  &QAction::triggered, this, &MW::quickFilter);

    filterRating3Action = new QAction(tr("Filter by rating 3"), this);
    filterRating3Action->setCheckable(true);
    filterRating3Action->setShortcutVisibleInContextMenu(true);
    addAction(filterRating3Action);
    connect(filterRating3Action,  &QAction::triggered, this, &MW::quickFilter);

    filterRating4Action = new QAction(tr("Filter by rating 4"), this);
    filterRating4Action->setCheckable(true);
    filterRating4Action->setShortcutVisibleInContextMenu(true);
    addAction(filterRating4Action);
    connect(filterRating4Action,  &QAction::triggered, this, &MW::quickFilter);

    filterRating5Action = new QAction(tr("Filter by rating 5"), this);
    filterRating5Action->setCheckable(true);
    filterRating5Action->setShortcutVisibleInContextMenu(true);
    addAction(filterRating5Action);
    connect(filterRating5Action,  &QAction::triggered, this, &MW::quickFilter);

    filterRedAction = new QAction(tr("Filter by Red"), this);
    filterRedAction->setShortcutVisibleInContextMenu(true);
    filterRedAction->setCheckable(true);
    addAction(filterRedAction);
    connect(filterRedAction,  &QAction::triggered, this, &MW::quickFilter);

    filterYellowAction = new QAction(tr("Filter by Yellow"), this);
    filterYellowAction->setShortcutVisibleInContextMenu(true);
    filterYellowAction->setCheckable(true);
    addAction(filterYellowAction);
    connect(filterYellowAction,  &QAction::triggered, this, &MW::quickFilter);

    filterGreenAction = new QAction(tr("Filter by Green"), this);
    filterGreenAction->setShortcutVisibleInContextMenu(true);
    filterGreenAction->setCheckable(true);
    addAction(filterGreenAction);
    connect(filterGreenAction,  &QAction::triggered, this, &MW::quickFilter);

    filterBlueAction = new QAction(tr("Filter by Blue"), this);
    filterBlueAction->setShortcutVisibleInContextMenu(true);
    filterBlueAction->setCheckable(true);
    addAction(filterBlueAction);
    connect(filterBlueAction,  &QAction::triggered, this, &MW::quickFilter);

    filterPurpleAction = new QAction(tr("Filter by Purple"), this);
    filterPurpleAction->setShortcutVisibleInContextMenu(true);
    filterPurpleAction->setCheckable(true);
    addAction(filterPurpleAction);
    connect(filterPurpleAction,  &QAction::triggered, this, &MW::quickFilter);

    filterInvertAction = new QAction(tr("Invert Filter"), this);
    filterInvertAction->setShortcutVisibleInContextMenu(true);
    filterInvertAction->setCheckable(false);
    addAction(filterInvertAction);
    connect(filterInvertAction,  &QAction::triggered, this, &MW::invertFilters);

    filterLastDayAction = new QAction(tr("Most recent day"), this);
    filterLastDayAction->setShortcutVisibleInContextMenu(true);
    filterLastDayAction->setCheckable(true);
    addAction(filterLastDayAction);
    connect(filterLastDayAction,  &QAction::triggered, this, &MW::filterLastDay);

    filterUpdateAction = new QAction(tr("Rebuild filters"), this);
    filterUpdateAction->setToolTip(tr("Rebuild every filter category from the loaded "
                                      "images, keeping what is checked."));
    filterUpdateAction->setShortcutVisibleInContextMenu(true);
    addAction(filterUpdateAction);
    connect(filterUpdateAction,  &QAction::triggered, this, &MW::updateAllFilters);

    filterSoloAction = new QAction(tr("Solo mode"), this);
    filterSoloAction->setShortcutVisibleInContextMenu(true);
    filterSoloAction->setCheckable(true);
    addAction(filterSoloAction);
    if (!settings->value("isSoloFilters").isValid() || simulateJustInstalled)
        filterSoloAction->setChecked(true);
    else
        filterSoloAction->setChecked(settings->value("isSoloFilters").toBool());
    setFilterSolo();    // set solo in filters and save to settings
    connect(filterSoloAction,  &QAction::triggered, this, &MW::setFilterSolo);

    filterGroupsAction = new QAction(tr("Group categories"), this);
    filterGroupsAction->setShortcutVisibleInContextMenu(true);
    filterGroupsAction->setCheckable(true);
    filterGroupsAction->setToolTip(tr("Show the filter categories under headings "
                                      "(Time, Camera, Metadata...) or as one flat list."));
    addAction(filterGroupsAction);
    filterGroupsAction->setChecked(settings->value("isGroupedFilters", true).toBool()
                                   || simulateJustInstalled);
    setFilterGroups();  // arrange the categories, sync the title bar button, save
    connect(filterGroupsAction, &QAction::triggered, this, &MW::setFilterGroups);

    /* Previous / Clear filters / Clear picks / Next under the Browse panels. Here, not in
       createFilterDock(), because createDocks() runs before createActions() and the
       Clear button follows clearAllFiltersAction. */
    createFilterNavBars();
}

void MW::createSortActions()
{
    // Sort Menu

    sortFileNameAction = new QAction(tr("Sort by file name"), this);
    sortFileNameAction->setShortcutVisibleInContextMenu(true);
    sortFileNameAction->setCheckable(true);
    addAction(sortFileNameAction);
    connect(sortFileNameAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortFileTypeAction = new QAction(tr("Sort by file type"), this);
    sortFileTypeAction->setShortcutVisibleInContextMenu(true);
    sortFileTypeAction->setCheckable(true);
    addAction(sortFileTypeAction);
    connect(sortFileTypeAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortFileSizeAction = new QAction(tr("Sort by file size"), this);
    sortFileSizeAction->setShortcutVisibleInContextMenu(true);
    sortFileSizeAction->setCheckable(true);
    addAction(sortFileSizeAction);
    connect(sortFileSizeAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortCreateAction = new QAction(tr("Sort by created time"), this);
    sortCreateAction->setShortcutVisibleInContextMenu(true);
    sortCreateAction->setCheckable(true);
    addAction(sortCreateAction);
    connect(sortCreateAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortModifyAction = new QAction(tr("Sort by last modified time"), this);
    sortModifyAction->setShortcutVisibleInContextMenu(true);
    sortModifyAction->setCheckable(true);
    addAction(sortModifyAction);
    connect(sortModifyAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortPickAction = new QAction(tr("Sort by picked status"), this);
    sortPickAction->setShortcutVisibleInContextMenu(true);
    sortPickAction->setCheckable(true);
    addAction(sortPickAction);
    connect(sortPickAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortRatingAction = new QAction(tr("Sort by rating"), this);
    sortRatingAction->setShortcutVisibleInContextMenu(true);
    sortRatingAction->setCheckable(true);
    addAction(sortRatingAction);
    connect(sortRatingAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortLabelAction = new QAction(tr("Sort by color label"), this);
    sortLabelAction->setShortcutVisibleInContextMenu(true);
    sortLabelAction->setCheckable(true);
    addAction(sortLabelAction);
    connect(sortLabelAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortMegaPixelsAction = new QAction(tr("Sort by megapixels"), this);
    sortMegaPixelsAction->setShortcutVisibleInContextMenu(true);
    sortMegaPixelsAction->setCheckable(true);
    addAction(sortMegaPixelsAction);
    connect(sortMegaPixelsAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortDimensionsAction = new QAction(tr("Sort by dimensions"), this);
    sortDimensionsAction->setShortcutVisibleInContextMenu(true);
    sortDimensionsAction->setCheckable(true);
    addAction(sortDimensionsAction);
    connect(sortDimensionsAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortApertureAction = new QAction(tr("Sort by aperture"), this);
    //    sortApertureAction->setObjectName("SortAperture");
    sortApertureAction->setShortcutVisibleInContextMenu(true);
    sortApertureAction->setCheckable(true);
    addAction(sortApertureAction);
    connect(sortApertureAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortShutterSpeedAction = new QAction(tr("Sort by shutter speed"), this);
    sortShutterSpeedAction->setShortcutVisibleInContextMenu(true);
    sortShutterSpeedAction->setCheckable(true);
    addAction(sortShutterSpeedAction);
    connect(sortShutterSpeedAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortISOAction = new QAction(tr("Sort by ISO"), this);
    sortISOAction->setShortcutVisibleInContextMenu(true);
    sortISOAction->setCheckable(true);
    addAction(sortISOAction);
    connect(sortISOAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortModelAction = new QAction(tr("Sort by camera model"), this);
    sortModelAction->setShortcutVisibleInContextMenu(true);
    sortModelAction->setCheckable(true);
    addAction(sortModelAction);
    connect(sortModelAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortFocalLengthAction = new QAction(tr("Sort by focal length"), this);
    sortFocalLengthAction->setShortcutVisibleInContextMenu(true);
    sortFocalLengthAction->setCheckable(true);
    addAction(sortFocalLengthAction);
    connect(sortFocalLengthAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortTitleAction = new QAction(tr("Sort by title"), this);
    sortTitleAction->setShortcutVisibleInContextMenu(true);
    sortTitleAction->setCheckable(true);
    addAction(sortTitleAction);
    connect(sortTitleAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortLensAction = new QAction(tr("Sort by lens"), this);
    sortLensAction->setShortcutVisibleInContextMenu(true);
    sortLensAction->setCheckable(true);
    addAction(sortLensAction);
    connect(sortLensAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortCreatorAction = new QAction(tr("Sort by creator"), this);
    sortCreatorAction->setShortcutVisibleInContextMenu(true);
    sortCreatorAction->setCheckable(true);
    addAction(sortCreatorAction);
    connect(sortCreatorAction, &QAction::triggered, this, &MW::sortChangeFromAction);

    sortGroupAction = new QActionGroup(this);
    sortGroupAction->setExclusive(true);

    sortGroupAction->addAction(sortFileNameAction);
    sortGroupAction->addAction(sortFileTypeAction);
    sortGroupAction->addAction(sortFileSizeAction);
    sortGroupAction->addAction(sortCreateAction);
    sortGroupAction->addAction(sortModifyAction);
    sortGroupAction->addAction(sortPickAction);
    sortGroupAction->addAction(sortLabelAction);
    sortGroupAction->addAction(sortRatingAction);
    sortGroupAction->addAction(sortMegaPixelsAction);
    sortGroupAction->addAction(sortDimensionsAction);
    sortGroupAction->addAction(sortApertureAction);
    sortGroupAction->addAction(sortShutterSpeedAction);
    sortGroupAction->addAction(sortISOAction);
    sortGroupAction->addAction(sortModelAction);
    sortGroupAction->addAction(sortLensAction);
    sortGroupAction->addAction(sortFocalLengthAction);
    sortGroupAction->addAction(sortTitleAction);
    sortGroupAction->addAction(sortCreatorAction);

    updateSortColumn(sortColumn);

    sortReverseAction = new QAction(tr("Reverse sort order"), this);
    sortReverseAction->setObjectName("reverse");
    sortReverseAction->setShortcutVisibleInContextMenu(true);
    sortReverseAction->setCheckable(true);
    sortReverseAction->setChecked(isReverseSort);   // read by loadSettings
    addAction(sortReverseAction);
    connect(sortReverseAction, &QAction::triggered, this, &MW::toggleSortDirectionClick);
}

void MW::createUtilActions()
{
    /* Enter Develop mode. D is one-way (it ENTERS Develop, it does not toggle): the way
       back to Preview is the view key for the view you want -- E (Loupe), G (Grid) or
       T (Table), each of which leaves Develop and shows that view (see asLoupeAction /
       asGridAction / asTableAction).
       The status-bar dropdown does NOT enter Develop -- it chooses which PICTURE is
       shown (Original / Developed) and is not a mode control; picking either item while
       in Develop is one more way OUT of it. */
    operationModeAction = new QAction(tr("Develop Mode"), this);
    operationModeAction->setObjectName("operationMode");
    operationModeAction->setShortcut(QKeySequence("D"));
    operationModeAction->setShortcutVisibleInContextMenu(true);
    addAction(operationModeAction);
    connect(operationModeAction, &QAction::triggered, this, [this]() {
        invokeWorkflowWorkspace(WfDevelop);        // the Develop workflow layout
        setOperationMode(G::OperationMode::Develop);
    });

    /* Which picture is shown outside Develop: TWO CONTROLS, TWO SCOPES, never mixed.

         Y    Show Edits (all images). A persistent lens over the whole collection:
              every thumbnail and the loupe show Developed, or the unedited picture.
              Rebuilds the icons and the image cache (setPreviewSource), so it is a
              deliberate switch, and the status bar says so while it is off.
         "\"  Compare the CURRENT image, on the loupe only, never persisted: its other
              picture swaps in and navigation takes it down (toggleBrowseCompare).
              Instant, no cache rebuild. In Develop the arbiter takes "\" for Before /
              After, the same comparison on the image being edited.

       Show Edits is DISABLED IN DEVELOP by syncPreviewSourceEnabled, because Develop
       always shows the developed image. A disabled QAction greys its menu item AND stops
       its shortcut firing, so that one gate covers both, and the reason reaches the user
       through the Disabled Shortcut Feedback path. Y is deliberately NOT in
       developShortcuts: it has no Develop-local meaning. */
    togglePreviewSourceAction = new QAction(tr("Show Edits (All Images)"), this);
    togglePreviewSourceAction->setObjectName("togglePreviewSource");
    togglePreviewSourceAction->setShortcut(QKeySequence("Y"));
    togglePreviewSourceAction->setShortcutVisibleInContextMenu(true);
    togglePreviewSourceAction->setCheckable(true);
    togglePreviewSourceAction->setChecked(G::previewSource == G::PreviewSource::Developed);
    addAction(togglePreviewSourceAction);
    connect(togglePreviewSourceAction, &QAction::triggered,
            this, &MW::togglePreviewSource);

    /* Set here rather than in loadShortcuts so an existing profile gets it too. Never
       disabled: in Develop the arbiter claims "\" before this action sees it, and a
       menu click there is routed to Before / After by toggleBrowseCompare. */
    browseCompareAction = new QAction(tr("Compare Edited / Unedited"), this);
    browseCompareAction->setObjectName("browseCompare");
    browseCompareAction->setShortcut(QKeySequence("\\"));
    browseCompareAction->setShortcutVisibleInContextMenu(true);
    addAction(browseCompareAction);
    connect(browseCompareAction, &QAction::triggered, this, &MW::toggleBrowseCompare);

    /* Opt+"\": the camera's picture vs the developed one, in EVERY mode -- so unlike
       Show Edits it is never disabled. Outside Develop the Original IS the camera's
       picture (Preview mode does not decode raws), so it does what "\" does; in Develop
       it puts the embedded preview over the live render. Alt+key is outside the Develop
       arbiter's table, so the QAction shortcut fires in both modes. */
    toggleCameraPreviewAction = new QAction(tr("Compare with Camera Preview"), this);
    toggleCameraPreviewAction->setObjectName("toggleCameraPreview");
    toggleCameraPreviewAction->setShortcut(QKeySequence("Alt+\\"));
    toggleCameraPreviewAction->setShortcutVisibleInContextMenu(true);
    addAction(toggleCameraPreviewAction);
    connect(toggleCameraPreviewAction, &QAction::triggered,
            this, &MW::toggleCameraPreview);

    /* ---- Develop mode local shortcuts ------------------------------------------------
       These actions are given NO key sequence.  Qt allows only one QAction per sequence
       (a second makes both ambiguous and fires neither) and S/Q are already Slideshow /
       Ingest globally, so their keys live in developShortcuts (see loadDevelopShortcuts)
       and are dispatched by developShortcutIntercept while in Develop mode.  The tab in
       each text renders the key hint the missing sequence would otherwise supply -- the
       same idiom pickAction and jumpAction use for their multi-key hints. */

    developNewScopeAction = new QAction(tr("New Mask") + developKeyHint("M"), this);
    developNewScopeAction->setObjectName("developNewScope");
    developNewScopeAction->setShortcutVisibleInContextMenu(true);
    addAction(developNewScopeAction);
    connect(developNewScopeAction, &QAction::triggered, this, &MW::developNewScope);

    /* Pixel layers (mwlayers.cpp; "Layers in Develop" in notes/Documentation.md). */
    developPasteLayerAction = new QAction(tr("Paste as Layer") + developKeyHint("Ctrl+V"),
                                          this);
    developPasteLayerAction->setObjectName("developPasteLayer");
    developPasteLayerAction->setShortcutVisibleInContextMenu(true);
    addAction(developPasteLayerAction);
    connect(developPasteLayerAction, &QAction::triggered, this, &MW::pasteInDevelop);

    developMoveLayerAction = new QAction(tr("Properties") + developKeyHint("Ctrl+T"),
                                         this);
    developMoveLayerAction->setObjectName("developMoveLayer");
    developMoveLayerAction->setShortcutVisibleInContextMenu(true);
    addAction(developMoveLayerAction);
    connect(developMoveLayerAction, &QAction::triggered, this,
            [this] { toggleLayerTool(LayerTool::Move); });

    /* Shift+E, because E leaves Develop. */
    developEraseLayerAction = new QAction(tr("Eraser") + developKeyHint("Shift+E"), this);
    developEraseLayerAction->setObjectName("developEraseLayer");
    developEraseLayerAction->setShortcutVisibleInContextMenu(true);
    addAction(developEraseLayerAction);
    connect(developEraseLayerAction, &QAction::triggered, this,
            [this] { toggleLayerTool(LayerTool::Erase); });

    developCleanEdgeAction = new QAction(tr("Clean Edge"), this);
    developCleanEdgeAction->setObjectName("developCleanEdge");
    addAction(developCleanEdgeAction);
    connect(developCleanEdgeAction, &QAction::triggered, this,
            [this] { toggleLayerTool(LayerTool::CleanEdge); });

    /* Shift+B, because B adds to the Target Collection. */
    developPaintLayerAction = new QAction(tr("Layer Paint") + developKeyHint("Shift+B"),
                                          this);
    developPaintLayerAction->setObjectName("developPaintLayer");
    developPaintLayerAction->setShortcutVisibleInContextMenu(true);
    addAction(developPaintLayerAction);
    connect(developPaintLayerAction, &QAction::triggered, this,
            [this] { toggleLayerTool(LayerTool::Paint); });

    /* Shift+T, because T is Table view. */
    developTextLayerAction = new QAction(tr("Layer Text") + developKeyHint("Shift+T"), this);
    developTextLayerAction->setObjectName("developTextLayer");
    developTextLayerAction->setShortcutVisibleInContextMenu(true);
    addAction(developTextLayerAction);
    connect(developTextLayerAction, &QAction::triggered, this,
            [this] { toggleLayerTool(LayerTool::Text); });

    /* Shift+U, as U is the shape tools' key in Photoshop. The last shape used. */
    developShapeLayerAction = new QAction(tr("Layer Shape") + developKeyHint("Shift+U"),
                                          this);
    developShapeLayerAction->setObjectName("developShapeLayer");
    developShapeLayerAction->setShortcutVisibleInContextMenu(true);
    addAction(developShapeLayerAction);
    connect(developShapeLayerAction, &QAction::triggered, this,
            [this] { toggleLayerTool(LayerTool::Shape); });

    /* Of a layer of text or shapes. They stay on when they cannot be used, unlike in the
       layer's own menu: the macOS menu bar has no tooltips to say why, so a popup does. */
    developMoveToLayerAction = new QAction(tr("Move to New Layer"), this);
    developMoveToLayerAction->setObjectName("developMoveToLayer");
    addAction(developMoveToLayerAction);
    connect(developMoveToLayerAction, &QAction::triggered, this,
            [this] { if (developProperties) developProperties->moveToNewLayer(); });

    developMergeLayerAction = new QAction(tr("Merge with Layer Below"), this);
    developMergeLayerAction->setObjectName("developMergeLayer");
    addAction(developMergeLayerAction);
    connect(developMergeLayerAction, &QAction::triggered, this,
            [this] { if (developProperties) developProperties->mergeWithLayerBelow(); });

    /* What the active mask covers. Cmd+C copies files, as everywhere, unless a Lasso or
       Marquee is open (developShortcutIntercept); syncDevelopMenuEnabled shows the key
       only then. */
    developCopyToLayerAction = new QAction(tr("Copy to New Layer")
                                           + developKeyHint("Ctrl+J"), this);
    developCopyToLayerAction->setObjectName("developCopyToLayer");
    developCopyToLayerAction->setShortcutVisibleInContextMenu(true);
    addAction(developCopyToLayerAction);
    connect(developCopyToLayerAction, &QAction::triggered, this, &MW::copyToLayer);

    developCopyPixelsAction = new QAction(tr("Copy Cutout"), this);
    developCopyPixelsAction->setObjectName("developCopyPixels");
    developCopyPixelsAction->setShortcutVisibleInContextMenu(true);
    addAction(developCopyPixelsAction);
    /* Not connected straight to copyPixels: triggered's bool would be its submask. */
    connect(developCopyPixelsAction, &QAction::triggered, this, [this] { copyPixels(); });

    /* The photo and every layer as one picture. The Layers menu has it for a layer. */
    developBakeLayersAction = new QAction(tr("Bake All Layers"), this);
    developBakeLayersAction->setObjectName("developBakeLayers");
    addAction(developBakeLayersAction);
    connect(developBakeLayersAction, &QAction::triggered, this, [this] { bakeLayers(); });

    developAddToMaskAction = new QAction(tr("New Submask") + developKeyHint("Alt+M"), this);
    developAddToMaskAction->setObjectName("developAddToMask");
    developAddToMaskAction->setShortcutVisibleInContextMenu(true);
    addAction(developAddToMaskAction);
    connect(developAddToMaskAction, &QAction::triggered, this, &MW::developAddToMask);

    /* Photoshop's Lasso key, and with Shift its neighbor (M, the Marquee's there, is New
       Mask here). */
    developLassoAction = new QAction(tr("Lasso Mask") + developKeyHint("L"), this);
    developLassoAction->setObjectName("developLasso");
    developLassoAction->setShortcutVisibleInContextMenu(true);
    addAction(developLassoAction);
    connect(developLassoAction, &QAction::triggered, this,
            [this] { toggleSelectionTool(MaskTool::Lasso); });

    developMarqueeAction = new QAction(tr("Marquee Mask") + developKeyHint("Shift+L"), this);
    developMarqueeAction->setObjectName("developMarquee");
    developMarqueeAction->setShortcutVisibleInContextMenu(true);
    addAction(developMarqueeAction);
    connect(developMarqueeAction, &QAction::triggered, this,
            [this] { toggleSelectionTool(MaskTool::Marquee); });

    /* Q is Lightroom's spot / healing key (S is its Soft Proofing, as here). */
    developSpotAction = new QAction(tr("Replace Tool\tQ"), this);
    developSpotAction->setObjectName("developSpot");
    developSpotAction->setShortcutVisibleInContextMenu(true);
    addAction(developSpotAction);
    connect(developSpotAction, &QAction::triggered, this, &MW::developReplaceShortcut);

    colorSamplerAction = new QAction(tr("Color Sampler\tC"), this);
    colorSamplerAction->setObjectName("colorSampler");
    colorSamplerAction->setShortcutVisibleInContextMenu(true);
    addAction(colorSamplerAction);
    connect(colorSamplerAction, &QAction::triggered, this, &MW::toggleColorSampler);

    developWbSamplerAction = new QAction(tr("White Balance Sampler\tW"), this);
    developWbSamplerAction->setObjectName("developWbSampler");
    developWbSamplerAction->setShortcutVisibleInContextMenu(true);
    addAction(developWbSamplerAction);
    connect(developWbSamplerAction, &QAction::triggered, this, &MW::toggleDevelopWbSampler);

    /* Checkable so the menu reports which side is on screen; kept in sync from
       DevelopProperties::beforeAfterChanged, which fires for every route that can take
       the latch down (an edit, a navigation, a tool taking the canvas). */
    developBeforeAfterAction = new QAction(tr("Before / After\t\\"), this);
    developBeforeAfterAction->setObjectName("developBeforeAfter");
    developBeforeAfterAction->setShortcutVisibleInContextMenu(true);
    developBeforeAfterAction->setCheckable(true);
    addAction(developBeforeAfterAction);
    connect(developBeforeAfterAction, &QAction::triggered,
            this, &MW::toggleDevelopBeforeAfter);

    /* Soft Proof on / off: S, Lightroom's key. Heads the Develop > Soft Proof submenu
       (buildDevelopSoftProofMenu re-adds it on every rebuild; the menu does not own it,
       so its clear() leaves it alive). Ticked there from developProof. */
    developSoftProofAction = new QAction(tr("Soft Proof") + developKeyHint("S"), this);
    developSoftProofAction->setObjectName("developSoftProof");
    developSoftProofAction->setCheckable(true);
    addAction(developSoftProofAction);
    connect(developSoftProofAction, &QAction::triggered, this, [this] { toggleSoftProof(); });

    /* Auto Tone: Cmd/Ctrl+U, Lightroom's Auto. The Basic panel's Tone > Auto button. */
    developAutoToneAction = new QAction(tr("Auto Tone") + developKeyHint("Ctrl+U"), this);
    developAutoToneAction->setObjectName("developAutoTone");
    addAction(developAutoToneAction);
    connect(developAutoToneAction, &QAction::triggered, this, &MW::developAutoTone);

    /* Hide Tool Pins: H, Lightroom's key -- the gradient handles and the Replace tool's
       pins, while such a tool is open. Ticked as the Develop menu opens. */
    developHidePinsAction = new QAction(tr("Hide Tool Pins") + developKeyHint("H"), this);
    developHidePinsAction->setObjectName("developHidePins");
    developHidePinsAction->setCheckable(true);
    addAction(developHidePinsAction);
    connect(developHidePinsAction, &QAction::triggered, this, &MW::toggleDevelopToolPins);


    /* Build developed previews for images that are not open in Develop -- edits made in an
       earlier session, and multi-image paste targets, which have a recipe but no render and
       so no preview. Unlike the Develop-mode items above these are meaningful in BOTH
       modes (in fact the builder declines to run inside Develop, see devPreviewBuildNext),
       so they are added before the mode-local separator and stay enabled. */
    buildDevPreviewsAction = new QAction(tr("Build"), this);
    buildDevPreviewsAction->setObjectName("buildDevPreviews");
    buildDevPreviewsAction->setShortcutVisibleInContextMenu(true);
    addAction(buildDevPreviewsAction);
    connect(buildDevPreviewsAction, &QAction::triggered,
            this, &MW::buildDevPreviewsForSelection);

    /* The same build limited to EDITED images, over the whole view rather than the
       thumbnails on screen. Build also renders the default look of
       every unedited raw, which across a Library is many hours of decodes and more than
       the cache can hold; this is the way to refresh only the edits. */
    buildEditedDevPreviewsAction =
        new QAction(tr("Build (Edited Only)"), this);
    buildEditedDevPreviewsAction->setObjectName("buildEditedDevPreviews");
    buildEditedDevPreviewsAction->setShortcutVisibleInContextMenu(true);
    addAction(buildEditedDevPreviewsAction);
    connect(buildEditedDevPreviewsAction, &QAction::triggered,
            this, &MW::buildEditedDevPreviews);

    /* Thumbnail context menu variant: always every edited image the filter shows, never
       the selection (the right-click itself selects an image). */
    buildFilteredEditedDevPreviewsAction =
        new QAction(tr("Build Edited Previews (Filtered)"), this);
    buildFilteredEditedDevPreviewsAction->setObjectName("buildFilteredEditedDevPreviews");
    buildFilteredEditedDevPreviewsAction->setToolTip(
        tr("Build Winnow previews for every edited image in the current filtered "
           "view, ignoring the selection"));
    addAction(buildFilteredEditedDevPreviewsAction);
    connect(buildFilteredEditedDevPreviewsAction, &QAction::triggered,
            this, &MW::buildEditedDevPreviewsFiltered);

    clearDevPreviewCacheAction = new QAction(tr("Clear Cache…"), this);
    clearDevPreviewCacheAction->setObjectName("clearDevPreviewCache");
    clearDevPreviewCacheAction->setShortcutVisibleInContextMenu(true);
    addAction(clearDevPreviewCacheAction);
    connect(clearDevPreviewCacheAction, &QAction::triggered,
            this, &MW::clearDevPreviewCache);

    /* Save Develop Preset. Unlike the bare-key Develop actions above (dispatched by
       developShortcutIntercept, which only arbitrates unmodified keys), this is a
       modified combo owned by no other action, so it carries a REAL QKeySequence. The
       portable "Ctrl+Shift+N" maps to Cmd+Shift+N on macOS. It is enabled only in Develop
       mode (setOperationMode + syncDevelopMenuEnabled), so the shortcut is inert in
       Preview. Starts disabled to match the Preview default at startup. */
    developSavePresetAction = new QAction(tr("Save Develop Preset…"), this);
    developSavePresetAction->setObjectName("developSavePreset");
    developSavePresetAction->setShortcut(QKeySequence("Ctrl+Shift+N"));
    developSavePresetAction->setShortcutVisibleInContextMenu(true);
    developSavePresetAction->setEnabled(false);
    addAction(developSavePresetAction);
    connect(developSavePresetAction, &QAction::triggered, this, &MW::developSavePreset);

    /* Copy / Paste Develop Settings (Lightroom's Copy Settings / Paste Settings) on
       Lightroom's keys, Cmd/Ctrl+Shift+C / V. Shift+Cmd+C is Copy Image globally, so
       like the bare Develop keys these have NO QKeySequence: the Develop table claims
       the combos in Develop only (loadDevelopShortcuts), and Copy Image keeps the key
       everywhere else. Enabled only in Develop mode. */
    /*  VERSIONS (virtual copies). Work in both operation modes and on the thumbnail
        context menu; Ctrl+' is Lightroom's Create Virtual Copy. See Main/mwversions.cpp. */
    newVersionAction = new QAction(tr("New Version"), this);
    newVersionAction->setObjectName("newVersion");
    newVersionAction->setShortcut(QKeySequence("Ctrl+'"));
    newVersionAction->setShortcutVisibleInContextMenu(true);
    addAction(newVersionAction);
    connect(newVersionAction, &QAction::triggered, this, &MW::newVersion);

    renameVersionAction = new QAction(tr("Rename Version…"), this);
    renameVersionAction->setObjectName("renameVersion");
    addAction(renameVersionAction);
    connect(renameVersionAction, &QAction::triggered, this, &MW::renameVersion);

    deleteVersionAction = new QAction(tr("Delete Version…"), this);
    deleteVersionAction->setObjectName("deleteVersion");
    addAction(deleteVersionAction);
    connect(deleteVersionAction, &QAction::triggered, this, &MW::deleteVersion);

    setVersionAsMasterAction = new QAction(tr("Set Version as Master"), this);
    setVersionAsMasterAction->setObjectName("setVersionAsMaster");
    addAction(setVersionAsMasterAction);
    connect(setVersionAsMasterAction, &QAction::triggered, this, &MW::setVersionAsMaster);

    expandVersionsAction = new QAction(tr("Expand Versions"), this);
    expandVersionsAction->setObjectName("expandVersions");
    addAction(expandVersionsAction);
    connect(expandVersionsAction, &QAction::triggered, this, &MW::expandVersions);

    collapseVersionsAction = new QAction(tr("Collapse Versions"), this);
    collapseVersionsAction->setObjectName("collapseVersions");
    addAction(collapseVersionsAction);
    connect(collapseVersionsAction, &QAction::triggered, this, &MW::collapseVersions);

    /*  STACKS. Edit > Stack and the thumbnail context menu; enabled, or greyed with the
        reason, by syncStackMenu as the menu opens. See Main/mwstacks.cpp.
        Keys: Cmd/Ctrl+G is Lightroom's Group into Stack. Lightroom's Unstack,
        Cmd/Ctrl+Shift+G, is Go to Folder here (Finder's key), so Unstack is
        Cmd/Ctrl+Opt/Alt+G. The keyword tree claims Cmd+G for Find Next only while it
        has the focus (KeywordTree, ShortcutOverride). Set here rather than in
        loadShortcuts' default block, for the reason given at gotoFolderAction. */
    groupIntoStackAction = new QAction(tr("Group into Stack"), this);
    groupIntoStackAction->setObjectName("groupIntoStack");
    groupIntoStackAction->setShortcut(QKeySequence("Ctrl+G"));
    groupIntoStackAction->setShortcutVisibleInContextMenu(true);
    addAction(groupIntoStackAction);
    connect(groupIntoStackAction, &QAction::triggered, this, &MW::groupIntoStack);

    removeFromStackAction = new QAction(tr("Remove from Stack"), this);
    removeFromStackAction->setObjectName("removeFromStack");
    addAction(removeFromStackAction);
    connect(removeFromStackAction, &QAction::triggered, this, &MW::removeFromStack);

    unstackAction = new QAction(tr("Unstack"), this);
    unstackAction->setObjectName("unstack");
    unstackAction->setShortcut(QKeySequence("Ctrl+Alt+G"));
    unstackAction->setShortcutVisibleInContextMenu(true);
    addAction(unstackAction);
    connect(unstackAction, &QAction::triggered, this, &MW::unstack);

    expandStackAction = new QAction(tr("Expand Stack"), this);
    expandStackAction->setObjectName("expandStack");
    addAction(expandStackAction);
    connect(expandStackAction, &QAction::triggered, this, &MW::expandStack);

    collapseStackAction = new QAction(tr("Collapse Stack"), this);
    collapseStackAction->setObjectName("collapseStack");
    addAction(collapseStackAction);
    connect(collapseStackAction, &QAction::triggered, this, &MW::collapseStack);

    developCopySettingsAction = new QAction(tr("Copy Develop Settings…")
                                            + developKeyHint("Ctrl+Shift+C"), this);
    developCopySettingsAction->setObjectName("developCopySettings");
    developCopySettingsAction->setShortcutVisibleInContextMenu(true);
    developCopySettingsAction->setEnabled(false);
    addAction(developCopySettingsAction);
    connect(developCopySettingsAction, &QAction::triggered, this, &MW::developCopySettings);

    developPasteSettingsAction = new QAction(tr("Paste Develop Settings")
                                             + developKeyHint("Ctrl+Shift+V"), this);
    developPasteSettingsAction->setObjectName("developPasteSettings");
    developPasteSettingsAction->setShortcutVisibleInContextMenu(true);
    developPasteSettingsAction->setEnabled(false);
    addAction(developPasteSettingsAction);
    connect(developPasteSettingsAction, &QAction::triggered, this, &MW::developPasteSettings);

    /* Last global / Last + masks (Lightroom's Previous): the last edited image's settings
       onto the selection in one click, without the Copy checklist. Last global has
       Lightroom's Previous key, Cmd/Ctrl+Opt+V, from the Develop table; Last + masks has
       none. Gated on Develop mode AND an earlier edited image (syncDevelopLastActions),
       so they start disabled. */
    developLastGlobalAction = new QAction(tr("Apply Last Global Settings")
                                          + developKeyHint("Ctrl+Alt+V"), this);
    developLastGlobalAction->setObjectName("developLastGlobal");
    developLastGlobalAction->setEnabled(false);
    addAction(developLastGlobalAction);
    connect(developLastGlobalAction, &QAction::triggered, this, &MW::developLastGlobal);

    developLastWholeAction = new QAction(tr("Apply Last Settings + Masks"), this);
    developLastWholeAction->setObjectName("developLastWhole");
    developLastWholeAction->setEnabled(false);
    addAction(developLastWholeAction);
    connect(developLastWholeAction, &QAction::triggered, this, &MW::developLastWhole);
    if (developProperties)
        connect(developProperties, &DevelopProperties::lastEditSourceChanged,
                this, &MW::syncDevelopLastActions);

    /* Copy / Paste as a button row pinned to the bottom of the Develop panel (the History
       + Presets dock): the two actions most used while carrying a look from one image to
       the next, put where the History and Presets lists they work with already are, and
       reachable without the menu or the modified combo. Built HERE rather than in
       createHistoryDock() because createDocks() runs before createActions() -- the panel
       exists by now, the actions do not exist any earlier. Short literal labels: the Paste
       action's own text is rewritten at runtime to "Paste Develop Settings from <image>"
       (syncDevelopMenuEnabled), which no button should grow to fit. The buttons take their
       enabled state from the actions, so they grey with the menu items outside Develop. */
    if (historyPanel) {
        PanelButtonBar::Add(historyPanel, QList<QAbstractButton*>{
                PanelButtonBar::MakeButton(developCopySettingsAction,  tr("Copy")),
                PanelButtonBar::MakeButton(developPasteSettingsAction, tr("Paste"))
            }, PanelButtonBar::Bottom);
    }

    /* The same kind of row at the bottom of the Develop editor dock, for the two Last
       actions. developDock's widget is the container (action row + scroll area, the
       scroll stretched), so the appended row lands on the bottom edge. Built here for
       the same reason as the row above: the dock exists, the actions did not. */
    if (developDock && developDock->widget()) {
        PanelButtonBar::Add(developDock->widget(), QList<QAbstractButton*>{
                PanelButtonBar::MakeButton(developLastGlobalAction, tr("Last global")),
                PanelButtonBar::MakeButton(developLastWholeAction,  tr("Last + masks"))
            }, PanelButtonBar::Bottom);
    }

    /* Scopes strip: one exclusive checkable action per state (layout x right-hand scope),
       shown in the Develop menu's Scopes submenu, the strip header's menu button and every
       scope's right-click menu (MW::showDevelopScopesMenu appends them). There is no
       shortcut: the state is picked, not cycled (G is Grid view). The strip's "Scopes"
       header stays the plain collapse / expand. Indexed by DevelopScopesItem. */
    developScopesGroup = new QActionGroup(this);
    developScopesGroup->setExclusive(true);
    struct { const char *name; QString text; int layout; int slot; } scopeItems[] = {
        { "developScopesHistogram",   tr("Histogram only"),
          ScopesView::HistogramOnly, -1 },
        { "developScopesVectorscope", tr("Vectorscope only"),
          ScopesView::RightOnly,     ScopesView::Vectorscope },
        { "developScopesWaveform",    tr("Waveform only"),
          ScopesView::RightOnly,     ScopesView::Waveform },
        { "developScopesParade",      tr("RGB Parade only"),
          ScopesView::RightOnly,     ScopesView::Parade },
        { "developScopesBoth",        tr("Histogram and Vectorscope"),
          ScopesView::Both,          ScopesView::Vectorscope },
        { "developScopesBothWave",    tr("Histogram and Waveform"),
          ScopesView::Both,          ScopesView::Waveform },
        { "developScopesBothParade",  tr("Histogram and RGB Parade"),
          ScopesView::Both,          ScopesView::Parade },
        { "developScopesHide",        tr("Hide scopes"),
          kDevelopScopesHidden,      -1 },
    };
    static_assert(sizeof(scopeItems) / sizeof(scopeItems[0]) == ScopesItemCount);
    for (int i = 0; i < ScopesItemCount; ++i) {
        const auto &item = scopeItems[i];
        QAction *a = new QAction(item.text, this);
        a->setObjectName(QString::fromLatin1(item.name));
        a->setCheckable(true);
        a->setShortcutVisibleInContextMenu(true);
        developScopesGroup->addAction(a);
        addAction(a);
        const int layout = item.layout, slot = item.slot;
        connect(a, &QAction::triggered, this, [this, layout, slot]{
            setDevelopScopesChoice(layout, slot);
        });
        developScopesActions[i] = a;
    }

    // Embellish menu
    int n;          // used to populate action lists

    embelExportAction = new QAction(tr("Export using ..."), this);
    embelExportAction->setObjectName("embelExportAct");
    embelExportAction->setShortcutVisibleInContextMenu(true);
    addAction(embelExportAction);

    embelNewTemplateAction = new QAction(tr("New template"), this);
    embelNewTemplateAction->setObjectName("newEmbelTemplateAct");
    embelNewTemplateAction->setShortcutVisibleInContextMenu(true);
    addAction(embelNewTemplateAction);
    connect(embelNewTemplateAction, &QAction::triggered, this, &MW::newEmbelTemplate);

    embelReadTemplateAction = new QAction(tr("Read template from file"), this);
    embelReadTemplateAction->setObjectName("embelExportAct");
    embelReadTemplateAction->setShortcutVisibleInContextMenu(true);
    addAction(embelReadTemplateAction);
    connect(embelReadTemplateAction, &QAction::triggered, embelProperties, &EmbelProperties::readTemplateFromFile);

    embelSaveTemplateAction = new QAction(tr("Save current template to file"), this);
    embelSaveTemplateAction->setObjectName("embelExportAct");
    embelSaveTemplateAction->setShortcutVisibleInContextMenu(true);
    addAction(embelSaveTemplateAction);
    connect(embelSaveTemplateAction, &QAction::triggered, embelProperties, &EmbelProperties::saveTemplateToFile);

    embelManageTilesAction = new QAction(tr("Manage tiles"), this);
    embelManageTilesAction->setObjectName("embelManageTilesAct");
    embelManageTilesAction->setShortcutVisibleInContextMenu(true);
    addAction(embelManageTilesAction);
    connect(embelManageTilesAction, &QAction::triggered, embelProperties, &EmbelProperties::manageTiles);

    embelManageGraphicsAction = new QAction(tr("Manage graphics"), this);
    embelManageGraphicsAction->setObjectName("embelManageGraphicsAct");
    embelManageGraphicsAction->setShortcutVisibleInContextMenu(true);
    addAction(embelManageGraphicsAction);
    connect(embelManageGraphicsAction, &QAction::triggered, embelProperties, &EmbelProperties::manageGraphics);

    QString revealText = "Reveal";
    #ifdef Q_OS_WIN
    revealText = "Show Winnets in Explorer";
    #endif
    #ifdef Q_OS_MAC
    revealText = "Show Winnets in Finder";
    #endif
    #ifdef Q_OS_LINUX
    revealText = "Show Winnets in File Manager";
    #endif

    embelRevealWinnetsAction = new QAction(revealText, this);
    embelRevealWinnetsAction->setObjectName("RevealWinnetsAct");
    embelRevealWinnetsAction->setShortcutVisibleInContextMenu(true);
    addAction(embelRevealWinnetsAction);
    connect(embelRevealWinnetsAction, &QAction::triggered, this, &MW::revealWinnets);

    /* general connection to handle invoking new embellish templates
     MacOS will not allow runtime menu insertions.  Cludge workaround
     add 30 dummy menu items and then hide until use.

     embelTemplatesActions are executed by EmbelProperties::invokeFromAction which in turn
     triggers EmbelProperties::itemChange.

     ie to execute "Do not embellish" (always the first action)
     EmbelProperties::invokeFromAction(embelTemplatesActions.at(0))
    */
    embelExportGroupAction = new QActionGroup(this);
    embelExportGroupAction->setExclusive(true);
    n = embelProperties->templateList.count() - 1;
    for (int i = 0; i < 30; i++) {
        QString name;
        QString objName = "";
        if (i < n) {
            name = embelProperties->templateList.at(i+1);
            objName = "template" + QString::number(i+1);
        }
        else name = "Future Template" + QString::number(i);

        embelTemplatesActions.append(new QAction(name, this));

        if (i < n) {
            embelTemplatesActions.at(i)->setObjectName(objName);
            //            embelTemplatesActions.at(i)->setCheckable(true);
            embelTemplatesActions.at(i)->setText(name);
        }

        if (i < n) addAction(embelTemplatesActions.at(i));

        if (i >= n) embelTemplatesActions.at(i)->setVisible(false);
        //        embelTemplatesActions.at(i)->setShortcut(QKeySequence("Ctrl+Shift+" + QString::number(i)));
        embelExportGroupAction->addAction(embelTemplatesActions.at(i));
    }
    addActions(embelTemplatesActions);
    /*
    // sync menu with QSettings last active embel template
    if (embelProperties->templateId < n)
        embelTemplatesActions.at(embelProperties->templateId)->setChecked(true);
        */

    // Focus stack actions
    focusStackAction = new QAction(tr("Run focus stack"), this);
    focusStackAction->setObjectName("runFocusStack");
    focusStackAction->setShortcutVisibleInContextMenu(true);
    addAction(focusStackAction);
    connect(focusStackAction, &QAction::triggered,
            this, &MW::focusStackFromSelection);

    copyFocusStackWinnetPathAction = new QAction(tr("Copy focus stack winnet path to clipboard"), this);
    copyFocusStackWinnetPathAction->setObjectName("copyFocusStackWinnetPath");
    copyFocusStackWinnetPathAction->setShortcutVisibleInContextMenu(true);
    addAction(copyFocusStackWinnetPathAction);
    connect(copyFocusStackWinnetPathAction, &QAction::triggered,
            this, &MW::copyFocusStackWinnetPath);

    /* Thumbnail right-click Merge > Focus Stack runs the stack in one click; not added
       to MW (no shortcut of its own: focusStackAction carries any). */
    focusStackContextAction = new QAction(tr("Focus Stack"), this);
    focusStackContextAction->setObjectName("focusStackContext");
    connect(focusStackContextAction, &QAction::triggered,
            this, &MW::focusStackFromSelection);

    /* Image Merge actions (Tools > Merge, Main/mwimagemerge.cpp). HDR Panorama is
       listed for discoverability and stays disabled, with the reason as its tooltip,
       until it is built. */
    hdrMergeAction = new QAction(tr("HDR..."), this);
    hdrMergeAction->setObjectName("hdrMerge");
    hdrMergeAction->setToolTip(tr("Merge a bracket of raw frames into one high dynamic "
                                  "range DNG"));
    addAction(hdrMergeAction);
    connect(hdrMergeAction, &QAction::triggered, this, &MW::hdrMergeFromSelection);

    panoMergeAction = new QAction(tr("Panorama..."), this);
    panoMergeAction->setObjectName("panoMerge");
    panoMergeAction->setToolTip(tr("Stitch overlapping frames (raw, or JPEG, TIFF, PNG, JPEG XL) into one panorama"));
    addAction(panoMergeAction);
    connect(panoMergeAction, &QAction::triggered, this, &MW::panoMergeFromSelection);

    const QString panoReason = tr("not built yet: the panorama merge comes first");

    hdrPanoMergeAction = new QAction(tr("HDR Panorama..."), this);
    hdrPanoMergeAction->setObjectName("hdrPanoMerge");
    hdrPanoMergeAction->setToolTip(tr("HDR panorama merge: %1").arg(panoReason));
    hdrPanoMergeAction->setProperty("disabledReason", panoReason);
    hdrPanoMergeAction->setEnabled(false);
    addAction(hdrPanoMergeAction);

    mediaReadSpeedAction = new QAction(tr("Media read speed"), this);
    mediaReadSpeedAction->setObjectName("mediaReadSpeed");
    mediaReadSpeedAction->setShortcutVisibleInContextMenu(true);
    addAction(mediaReadSpeedAction);
    connect(mediaReadSpeedAction, &QAction::triggered, this, &MW::mediaReadSpeed);

    /*  TOOLS > KEYWORDS: the list-wide commands from the Keyword list's context menu,
        which nobody finds unless they think to right-click the list. Same names as that
        menu. The vocabulary is loaded first because the Keywords dock may never have been
        opened this session, and an unloaded list would export as empty. Audit is the Edit
        menu's own action, added to this submenu too. */
    tidyKeywordsAction = new QAction(tr("Tidy keywords..."), this);
    tidyKeywordsAction->setObjectName("tidyKeywords");
    addAction(tidyKeywordsAction);
    connect(tidyKeywordsAction, &QAction::triggered, this, &MW::tidyKeywords);

    buildKeywordVocabAction = new QAction(tr("Build vocabulary from catalog"), this);
    buildKeywordVocabAction->setObjectName("buildKeywordVocab");
    addAction(buildKeywordVocabAction);
    connect(buildKeywordVocabAction, &QAction::triggered, this, [this]{
        ensureKeywordVocabLoaded();
        if (keywordTree) keywordTree->buildFromCatalog(this);
    });

    importLightroomKeywordsAction = new QAction(tr("Import Lightroom keywords..."), this);
    importLightroomKeywordsAction->setObjectName("importLightroomKeywords");
    addAction(importLightroomKeywordsAction);
    connect(importLightroomKeywordsAction, &QAction::triggered, this, [this]{
        ensureKeywordVocabLoaded();
        if (keywordTree) keywordTree->importLightroom(this);
    });

    exportKeywordsAction = new QAction(tr("Export keywords..."), this);
    exportKeywordsAction->setObjectName("exportKeywords");
    addAction(exportKeywordsAction);
    connect(exportKeywordsAction, &QAction::triggered, this, [this]{
        ensureKeywordVocabLoaded();
        if (keywordTree) keywordTree->exportLightroom(this);
    });

    helpKeywordListAction = new QAction(tr("Keyword list help..."), this);
    helpKeywordListAction->setObjectName("helpKeywordList");
    addAction(helpKeywordListAction);
    connect(helpKeywordListAction, &QAction::triggered, this, &MW::helpKeywordList);

    findDuplicatesAction = new QAction(tr("Find duplicates"), this);
    findDuplicatesAction->setObjectName("visCmpImages");
    findDuplicatesAction->setShortcutVisibleInContextMenu(true);
    addAction(findDuplicatesAction);
    connect(findDuplicatesAction, &QAction::triggered, this, &MW::findDuplicates);

    reportHueCountAction = new QAction(tr("Report hue count"), this);
    reportHueCountAction->setObjectName("reportHueCount");
    reportHueCountAction->setShortcutVisibleInContextMenu(true);
    addAction(reportHueCountAction);
    connect(reportHueCountAction, &QAction::triggered, this, &MW::reportHueCount);

    meanStackAction = new QAction(tr("Mean stack"), this);
    meanStackAction->setObjectName("meanStack");
    meanStackAction->setShortcutVisibleInContextMenu(true);
    addAction(meanStackAction);
    connect(meanStackAction, &QAction::triggered, this, &MW::generateMeanStack);

}

void MW::createViewActions()
{
    // View menu
    slideShowAction = new QAction(tr("Slide Show"), this);
    slideShowAction->setObjectName("slideShow");
    slideShowAction->setShortcutVisibleInContextMenu(true);
    addAction(slideShowAction);
    connect(slideShowAction, &QAction::triggered, this, &MW::slideShow);

    fullScreenAction = new QAction(tr("Full Screen"), this);
    fullScreenAction->setObjectName("fullScreenAct");
    fullScreenAction->setShortcutVisibleInContextMenu(true);
    fullScreenAction->setCheckable(true);
    if (isSettings && settings->contains("isFullScreen")) fullScreenAction->setChecked(settings->value("isFullScreen").toBool());
    else fullScreenAction->setChecked(false);
    addAction(fullScreenAction);
    connect(fullScreenAction, &QAction::triggered, this, &MW::toggleFullScreen);

    /*  Esc is not a QAction shortcut -- MW::keyReleaseEvent runs a cancel chain and full
        screen is the last thing it tries -- so the key goes in the text after a tab, the
        way keyRightAction advertises the Right Arrow. */
    escapeFullScreenAction = new QAction(tr("Escape Full Screen\tEsc"), this);
    escapeFullScreenAction->setObjectName("escapeFullScreenAct");
    escapeFullScreenAction->setShortcutVisibleInContextMenu(true);
    addAction(escapeFullScreenAction);
    connect(escapeFullScreenAction, &QAction::triggered, this, &MW::escapeFullScreen);

    ratingBadgeVisibleAction = new QAction(tr("Show Rating Badge"), this);
    ratingBadgeVisibleAction->setObjectName("toggleRatingBadge");
    ratingBadgeVisibleAction->setShortcutVisibleInContextMenu(true);
    ratingBadgeVisibleAction->setCheckable(true);
    ratingBadgeVisibleAction->setChecked(false);
    // isRatingBadgeVisible = false by default, loadSettings updates value before createActions
    ratingBadgeVisibleAction->setChecked(isRatingBadgeVisible);
    addAction(ratingBadgeVisibleAction);
    connect(ratingBadgeVisibleAction, &QAction::triggered, this, &MW::setRatingBadgeVisibility);

    iconNumberVisibleAction = new QAction(tr("Show Image Number"), this);
    iconNumberVisibleAction->setObjectName("toggleIconNumber");
    iconNumberVisibleAction->setShortcutVisibleInContextMenu(true);
    iconNumberVisibleAction->setCheckable(true);
    iconNumberVisibleAction->setChecked(false);
    // isIconNumberVisible = false by default, loadSettings updates value before createActions
    iconNumberVisibleAction->setChecked(isIconNumberVisible);
    addAction(iconNumberVisibleAction);
    connect(iconNumberVisibleAction, &QAction::triggered, this, &MW::setIconNumberVisibility);

    infoVisibleAction = new QAction(tr("Show Info Overlay"), this);
    infoVisibleAction->setObjectName("toggleInfo");
    infoVisibleAction->setShortcutVisibleInContextMenu(true);
    infoVisibleAction->setCheckable(true);
    addAction(infoVisibleAction);
    connect(infoVisibleAction, &QAction::triggered, this, &MW::setShootingInfoVisibility);

    infoSelectAction = new QAction(tr("Change Info Overlay   "), this);
    infoSelectAction->setShortcutVisibleInContextMenu(true);
    infoSelectAction->setObjectName("selectInfo");
    if (isSettings && settings->contains("isImageInfoVisible"))
        infoVisibleAction->setChecked(settings->value("isImageInfoVisible").toBool());
    else infoVisibleAction->setChecked(false);
    addAction(infoSelectAction);
    connect(infoSelectAction, &QAction::triggered, this, &MW::changeInfoOverlay);

    asLoupeAction = new QAction(tr("Loupe View"), this);
    asLoupeAction->setShortcutVisibleInContextMenu(true);
    asLoupeAction->setCheckable(true);
    if (isSettings && settings->contains("isLoupeDisplay"))
        asLoupeAction->setChecked(settings->value("isLoupeDisplay").toBool()
                                  || settings->value("isCompareDisplay").toBool());
    //                                  || setting->value("isEmbelDisplay").toBool()
    else asLoupeAction->setChecked(false);
    addAction(asLoupeAction);
    /* E / G / T / C are the Browse views, and the way OUT of any other workflow into
       Browse (D only enters Develop). All four go through MW::requestView, which says
       what they do and do not change. */
    connect(asLoupeAction, &QAction::triggered, this, [this]() { requestView(CvLoupe); });

    asGridAction = new QAction(tr("Grid View"), this);
    asGridAction->setShortcutVisibleInContextMenu(true);
    asGridAction->setCheckable(true);
    if (isSettings && settings->contains("isGridDisplay")) asGridAction->setChecked(settings->value("isGridDisplay").toBool());
    else asGridAction->setChecked(true);
    addAction(asGridAction);
    connect(asGridAction, &QAction::triggered, this, [this]() { requestView(CvGrid); });

    asTableAction = new QAction(tr("Table View"), this);
    asTableAction->setShortcutVisibleInContextMenu(true);
    asTableAction->setCheckable(true);
    if (isSettings && settings->contains("isTableDisplay")) asTableAction->setChecked(settings->value("isTableDisplay").toBool());
    else asTableAction->setChecked(false);
    addAction(asTableAction);
    connect(asTableAction, &QAction::triggered, this, [this]() { requestView(CvTable); });

    /* K applies the Keywords workspace, the way E / G / T / C apply the Browse one and D
       applies Develop.  Like them it leaves Develop first (setOperationMode restores the
       Preview decode and read-ahead); a no-op when already in Preview.  K is NOT in
       developShortcuts, so it has the same meaning in both modes. */
    keywordsWorkspaceAction = new QAction(tr("Keywords Mode"), this);
    keywordsWorkspaceAction->setObjectName("keywordsWorkspace");
    keywordsWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(keywordsWorkspaceAction);
    connect(keywordsWorkspaceAction, &QAction::triggered, this, [this]() {
        setOperationMode(G::OperationMode::Preview);
        invokeWorkflowWorkspace(WfKeywords);
    });

    /* The switcher's Browse button (and the View menu item): Browse in the view it was
       last shown in. No key -- E / G / T / C are the Browse keys, each naming a view. */
    browseWorkflowAction = new QAction(tr("Browse Mode"), this);
    browseWorkflowAction->setObjectName("browseWorkflow");
    browseWorkflowAction->setShortcutVisibleInContextMenu(true);
    addAction(browseWorkflowAction);
    connect(browseWorkflowAction, &QAction::triggered, this, &MW::invokeBrowseWorkflow);

    /* Embellish applies its workflow layout the way K applies Keywords. No key yet: the
       switcher button and the View menu item are the ways in. */
    embellishWorkspaceAction = new QAction(tr("Embellish Mode"), this);
    embellishWorkspaceAction->setObjectName("embellishWorkspace");
    embellishWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(embellishWorkspaceAction);
    connect(embellishWorkspaceAction, &QAction::triggered,
            this, &MW::invokeEmbellishWorkflow);

    /* Slide Show applies its workflow layout and starts the show; stopping the show
       returns to the previous workflow (MW::invokeSlideShowWorkflow). S (slideShowAction)
       starts and stops a show without changing the layout. No key yet. */
    slideShowWorkspaceAction = new QAction(tr("Slide Show Mode"), this);
    slideShowWorkspaceAction->setObjectName("slideShowWorkspace");
    slideShowWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(slideShowWorkspaceAction);
    connect(slideShowWorkspaceAction, &QAction::triggered,
            this, &MW::invokeSlideShowWorkflow);

    /* The Map module: a map with a pin for every image that has a GPS location. Its
       workflow layout plus the map as the central page. No key yet. */
    mapWorkspaceAction = new QAction(tr("Map Mode"), this);
    mapWorkspaceAction->setObjectName("mapWorkspace");
    mapWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(mapWorkspaceAction);
    connect(mapWorkspaceAction, &QAction::triggered, this, &MW::invokeMapWorkflow);

    /* The one way to recover a layout that has got away from the user (a panel left open,
       a dock stranded on a monitor that is gone). The view keys used to do this as a side
       effect of reasserting the Browse layout every time; now they only change the
       view. */
    resetLayoutAction = new QAction(tr("Reset Layout"), this);
    resetLayoutAction->setObjectName("resetLayout");
    /* No shortcut and not in the Workspace menu since 2026-12-06 (it had Ctrl+Shift+R),
       and not in loadShortcuts' actionKeys, so a key saved in a profile cannot bring it
       back.  Reset Default > <layout on screen> is the recovery now. */
    /* Names the layout once the Workspace menu is shown (syncWorkflowWorkspaceMenus). */
    resetLayoutAction->setToolTip(
        tr("Put the panels back the way the current layout has them.  "
           "Nothing is saved or deleted."));
    addAction(resetLayoutAction);
    connect(resetLayoutAction, &QAction::triggered, this, &MW::resetLayout);

    /* Same left and right panel widths and filmstrip height in Browse and Develop, so
       the loupe does not move or resize on E / D.  A preference, not part of any
       layout: default on. */
    syncBrowseDevelopAction = new QAction(tr("Sync Browse/Develop"), this);
    syncBrowseDevelopAction->setObjectName("syncBrowseDevelop");
    syncBrowseDevelopAction->setCheckable(true);
    syncBrowseDevelopAction->setChecked(
        !isSettings || settings->value("syncBrowseDevelopWidths", true).toBool());
    syncBrowseDevelopAction->setToolTip(
        tr("Give Browse and Develop the same left and right panel widths (the wider of "
           "the two layouts) and the same film strip (the taller), so the image keeps its "
           "size and place when you switch between them."));
    connect(syncBrowseDevelopAction, &QAction::toggled, this, [this](bool on) {
        settings->setValue("syncBrowseDevelopWidths", on);
        ApplyBrowseDevelopSync(ws, on);
    });

    /* THE SOURCE, from the keyboard. The same MW::chooseSource the Module dock's
       Library | Folders buttons call, so a refused change leaves everything where it
       was. Neither changes the workflow: switching source inside Develop stays in
       Develop (in Browse the layout follows the source). */
    showLibrarySourceAction = new QAction(tr("Library"), this);
    showLibrarySourceAction->setObjectName("showLibrarySource");
    /* A modifier on both source keys: plain letters are for workflows and views. Set
       here, not in loadShortcuts' default block (see gotoFolderAction). */
    showLibrarySourceAction->setShortcut(QKeySequence("Ctrl+Shift+L"));
    showLibrarySourceAction->setShortcutVisibleInContextMenu(true);
    addAction(showLibrarySourceAction);
    connect(showLibrarySourceAction, &QAction::triggered, this, [this]() {
        chooseSource(true, "showLibrarySourceAction");
    });

    showFoldersSourceAction = new QAction(tr("Folders"), this);
    showFoldersSourceAction->setObjectName("showFoldersSource");
    showFoldersSourceAction->setShortcut(QKeySequence("Ctrl+Shift+F"));
    showFoldersSourceAction->setShortcutVisibleInContextMenu(true);
    addAction(showFoldersSourceAction);
    connect(showFoldersSourceAction, &QAction::triggered, this, [this]() {
        chooseSource(false, "showFoldersSourceAction");
    });

    /* The workflow buttons -- the Module dock's and the hidden status-bar switcher's,
       both built before these actions (createDocks, createStatusBar) -- follow their
       actions' enabled state, and a greyed button says why in its tooltip: the
       "disabledReason" the action was gated with. See MW::syncWorkflowButtonEnabled. */
    for (int wf = 0; wf < WfCount; ++wf) {
        QAction *a = workflowAction(wf);
        if (!a) continue;
        connect(a, &QAction::changed, this, [this, wf]{ syncWorkflowButtonEnabled(wf); });
        syncWorkflowButtonEnabled(wf);
    }

    asCompareAction = new QAction(tr("Compare View"), this);
    asCompareAction->setShortcutVisibleInContextMenu(true);
    asCompareAction->setCheckable(true);
    asCompareAction->setChecked(false); // never start with compare set true
    addAction(asCompareAction);
    connect(asCompareAction, &QAction::triggered, this, [this]() {
        requestView(CvCompare);
    });

    centralGroupAction = new QActionGroup(this);
    centralGroupAction->setExclusive(true);
    centralGroupAction->addAction(asLoupeAction);
    centralGroupAction->addAction(asGridAction);
    centralGroupAction->addAction(asTableAction);
    centralGroupAction->addAction(asCompareAction);

    zoomToAction = new QAction(tr("Zoom"), this);
    zoomToAction->setObjectName("zoomDlg");
    zoomToAction->setShortcutVisibleInContextMenu(true);
    addAction(zoomToAction);
    connect(zoomToAction, &QAction::triggered, this, &MW::toggleZoomDlg);

    zoomOutAction = new QAction(tr("Zoom Out"), this);
    zoomOutAction->setObjectName("zoomOut");
    zoomOutAction->setShortcutVisibleInContextMenu(true);
    addAction(zoomOutAction);
    connect(zoomOutAction, &QAction::triggered, this, &MW::zoomOut);

    zoomInAction = new QAction(tr("Zoom In"), this);
    zoomInAction->setObjectName("zoomIn");
    zoomInAction->setShortcutVisibleInContextMenu(true);
    addAction(zoomInAction);
    connect(zoomInAction, &QAction::triggered, this, &MW::zoomIn);

    zoomToggleAction = new QAction(tr("Zoom fit <-> 100%"), this);
    zoomToggleAction->setObjectName("resetZoom");
    zoomToggleAction->setShortcutVisibleInContextMenu(true);
    // A held Space must toggle once, not flicker fit <-> 100% on key auto-repeat
    zoomToggleAction->setAutoRepeat(false);
    addAction(zoomToggleAction);
    connect(zoomToggleAction, &QAction::triggered, this, &MW::zoomToggle);

    /* Limit fit to 100%: when checked, fitting the image to the loupe never magnifies it
       past 100%.  Unchecked, fit fills the loupe however small the image.  Drives
       ImageView::limitFit100Pct, which is saved in settings. */
    limitFit100PctAction = new QAction(tr("Limit fit to 100%"), this);
    limitFit100PctAction->setObjectName("limitFit100Pct");
    limitFit100PctAction->setCheckable(true);
    limitFit100PctAction->setChecked(imageView->limitFit100Pct);
    limitFit100PctAction->setStatusTip(tr("Fitting the image to the loupe never "
                                          "magnifies it beyond 100%.  Untick to fill the "
                                          "loupe with small images."));
    limitFit100PctAction->setToolTip(limitFit100PctAction->statusTip());
    limitFit100PctAction->setShortcutVisibleInContextMenu(true);
    addAction(limitFit100PctAction);
    connect(limitFit100PctAction, &QAction::toggled, this, [this](bool on) {
        imageView->limitFit100Pct = on;
        settings->setValue("limitFit100Pct", on);
        if (imageView->isFit) imageView->refresh();
    });

    panFocusToggleAction = new QAction(tr("Toggle Pan to Predicted Focus"), this);
    panFocusToggleAction->setObjectName("togglePanToFocus");
    panFocusToggleAction->setCheckable(true);
    panFocusToggleAction->setShortcutVisibleInContextMenu(true);
    addAction(panFocusToggleAction);
    connect(panFocusToggleAction, &QAction::triggered, this, &MW::togglePanToFocusClick);

    thumbsEnlargeAction = new QAction(tr("Enlarge thumbs"), this);
    thumbsEnlargeAction->setObjectName("enlargeThumbs");
    thumbsEnlargeAction->setShortcutVisibleInContextMenu(true);
    addAction(thumbsEnlargeAction);
    connect(thumbsEnlargeAction, &QAction::triggered, this, &MW::thumbsEnlarge);

    thumbsShrinkAction = new QAction(tr("Shrink thumbs"), this);
    thumbsShrinkAction->setObjectName("shrinkThumbs");
    thumbsShrinkAction->setShortcutVisibleInContextMenu(true);
    addAction(thumbsShrinkAction);
    connect(thumbsShrinkAction, &QAction::triggered, this, &MW::thumbsShrink);

    regenerateThumbsAction = new QAction(tr("Regenerate thumbnails"), this);
    regenerateThumbsAction->setObjectName("regenerateThumbs");
    regenerateThumbsAction->setToolTip(tr("Read the selected images again and rebuild "
                                          "their thumbnails, ignoring the caches"));
    addAction(regenerateThumbsAction);
    connect(regenerateThumbsAction, &QAction::triggered, this, &MW::regenerateThumbnails);
}

void MW::createWindowActions()
{
    // Windows menu
    /* menu bar
    menuBarVisibleAction = new QAction(tr("Menubar"), this);
    menuBarVisibleAction->setObjectName("toggleMenuBar");
    menuBarVisibleAction->setShortcutVisibleInContextMenu(true);
    menuBarVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isMenuBarVisible")) menuBarVisibleAction->setChecked(settings->value("isMenuBarVisible").toBool());
    else menuBarVisibleAction->setChecked(true);
    addAction(menuBarVisibleAction);
    connect(menuBarVisibleAction, &QAction::triggered, this, &MW::setMenuBarVisibility);
    //*/

    /*  One step back in the window's own position and size, separate from Edit > Undo
        so a nudged window never stands between Cmd+Z and a real edit. The settle
        timer turns a drag (dozens of move / resize events) into one placement. See
        MW::noteWindowPlacement. */
    restorePreviousWindowAction = new QAction(tr("Restore Previous Size and Position"), this);
    restorePreviousWindowAction->setObjectName("restorePreviousWindow");
    restorePreviousWindowAction->setShortcutVisibleInContextMenu(true);
    addAction(restorePreviousWindowAction);
    connect(restorePreviousWindowAction, &QAction::triggered,
            this, &MW::restorePreviousWindowPlacement);
    /*  An exact window size, for screenshots and screen recordings. MW::resizeWindowToExact
        asks for it; greyed with the reason in full screen (refreshRestoreWindowAction). */
    resizeWindowExactAction = new QAction(tr("Resize to Exact Dimensions..."), this);
    resizeWindowExactAction->setObjectName("resizeWindowExact");
    addAction(resizeWindowExactAction);
    connect(resizeWindowExactAction, &QAction::triggered,
            this, &MW::resizeWindowToExact);
    windowSettleTimer = new QTimer(this);
    windowSettleTimer->setSingleShot(true);
    windowSettleTimer->setInterval(500);
    connect(windowSettleTimer, &QTimer::timeout, this, &MW::noteWindowPlacement);
    refreshRestoreWindowAction();

    statusBarVisibleAction = new QAction(tr("Status Bar"), this);
    statusBarVisibleAction->setObjectName("toggleStatusBar");
    statusBarVisibleAction->setShortcutVisibleInContextMenu(true);
    statusBarVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isStatusBarVisible")) statusBarVisibleAction->setChecked(settings->value("isStatusBarVisible").toBool());
    else statusBarVisibleAction->setChecked(true);
    addAction(statusBarVisibleAction);
    connect(statusBarVisibleAction, &QAction::triggered, this, &MW::setStatusBarVisibility);

    folderDockVisibleAction = new QAction(tr("Folders Panel"), this);
    folderDockVisibleAction->setObjectName("toggleFiless");
    folderDockVisibleAction->setShortcutVisibleInContextMenu(true);
    folderDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isFolderDockVisible")) folderDockVisibleAction->setChecked(settings->value("isFolderDockVisible").toBool());
    else folderDockVisibleAction->setChecked(true);
    addAction(folderDockVisibleAction);
    connect(folderDockVisibleAction, &QAction::triggered, this, &MW::showFolderDock);

    favDockVisibleAction = new QAction(tr("Bookmarks Panel"), this);
    favDockVisibleAction->setObjectName("toggleFavs");
    favDockVisibleAction->setShortcutVisibleInContextMenu(true);
    favDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isFavDockVisible")) favDockVisibleAction->setChecked(settings->value("isFavDockVisible").toBool());
    else favDockVisibleAction->setChecked(true);
    addAction(favDockVisibleAction);
    connect(favDockVisibleAction, &QAction::triggered, this, &MW::showFavDock);

    filterDockVisibleAction = new QAction(tr("Filters Panel"), this);
    filterDockVisibleAction->setObjectName("toggleFilters");
    filterDockVisibleAction->setShortcutVisibleInContextMenu(true);
    filterDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isFilterDockVisible")) filterDockVisibleAction->setChecked(settings->value("isFilterDockVisible").toBool());
    else filterDockVisibleAction->setChecked(true);
    addAction(filterDockVisibleAction);
    connect(filterDockVisibleAction, &QAction::triggered, this, &MW::showFilterDock);

    /* With the Filter dock this is not a second panel but its Catalog SCOPE. It is not in
       the Window menu then (File > Open Library is the same command), but it stays alive:
       its checked state mirrors the scope for workspaces and settings. It carries no
       shortcut: F2 searches whichever scope is current. */
    catalogDockVisibleAction = new QAction(
        G::useFilterPanel ? tr("Search Library") : tr("Catalog Panel"), this);
    catalogDockVisibleAction->setObjectName("toggleCatalog");
    catalogDockVisibleAction->setShortcutVisibleInContextMenu(true);
    catalogDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isCatalogDockVisible")) {
        catalogDockVisibleAction->setChecked(
            settings->value("isCatalogDockVisible").toBool());
    }
    /* Off by default: it is a new panel, and an empty catalog has nothing to say until
       the user has opened a folder or two. */
    else catalogDockVisibleAction->setChecked(false);
    addAction(catalogDockVisibleAction);
    connect(catalogDockVisibleAction, &QAction::triggered, this, &MW::showCatalogDock);

    keywordsDockVisibleAction = new QAction(tr("Keywords Panel"), this);
    keywordsDockVisibleAction->setObjectName("toggleKeywords");
    keywordsDockVisibleAction->setShortcutVisibleInContextMenu(true);
    keywordsDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isKeywordsDockVisible")) {
        keywordsDockVisibleAction->setChecked(
            settings->value("isKeywordsDockVisible").toBool());
    }
    /* Off by default, like the Catalog panel: the left group is already four tabs deep,
       and a fifth that most sessions never open costs every session the space. */
    else keywordsDockVisibleAction->setChecked(false);
    addAction(keywordsDockVisibleAction);
    connect(keywordsDockVisibleAction, &QAction::triggered, this, &MW::showKeywordsDock);

    collectionsDockVisibleAction = new QAction(tr("Collections Panel"), this);
    collectionsDockVisibleAction->setObjectName("toggleCollections");
    collectionsDockVisibleAction->setShortcutVisibleInContextMenu(true);
    collectionsDockVisibleAction->setCheckable(true);
    collectionsDockVisibleAction->setToolTip(
        tr("Collections: sets of Library images you put together. Library only."));
    /* Off by default, like Keywords: the left group is already several tabs deep. */
    collectionsDockVisibleAction->setChecked(
        isSettings && settings->value("isCollectionsDockVisible", false).toBool());
    addAction(collectionsDockVisibleAction);
    connect(collectionsDockVisibleAction, &QAction::triggered,
            this, &MW::showCollectionsDock);

    queriesDockVisibleAction = new QAction(tr("Queries Panel"), this);
    queriesDockVisibleAction->setObjectName("toggleQueries");
    queriesDockVisibleAction->setShortcutVisibleInContextMenu(true);
    queriesDockVisibleAction->setCheckable(true);
    queriesDockVisibleAction->setToolTip(
        tr("Queries: saved searches over the Library, built with the Query Builder."));
    // off by default, like Collections
    queriesDockVisibleAction->setChecked(
        isSettings && settings->value("isQueriesDockVisible", false).toBool());
    addAction(queriesDockVisibleAction);
    connect(queriesDockVisibleAction, &QAction::triggered, this, &MW::showQueriesDock);

    placesDockVisibleAction = new QAction(tr("Places Panel"), this);
    placesDockVisibleAction->setObjectName("togglePlaces");
    placesDockVisibleAction->setShortcutVisibleInContextMenu(true);
    placesDockVisibleAction->setCheckable(true);
    placesDockVisibleAction->setToolTip(
        tr("Places: areas you draw on the map. Click one to show the images taken "
           "inside it."));
    // off by default, like Collections; the Map workflow shows it
    placesDockVisibleAction->setChecked(
        isSettings && settings->value("isPlacesDockVisible", false).toBool());
    addAction(placesDockVisibleAction);
    connect(placesDockVisibleAction, &QAction::triggered, this, &MW::showPlacesDock);

    /*  The Module dock (Browse | Develop | ... | Map across the top). ON by
        default: it is where the workflow is chosen. Choosing it from the menu while the
        top show/hide bar has the area collapsed un-collapses it -- the user has asked to
        see it, and leaving the bar holding it hidden would make the menu item look
        dead. */
    moduleDockVisibleAction = new QAction(tr("Module Panel"), this);
    moduleDockVisibleAction->setObjectName("toggleModule");
    moduleDockVisibleAction->setShortcutVisibleInContextMenu(true);
    moduleDockVisibleAction->setCheckable(true);
    moduleDockVisibleAction->setChecked(
        !isSettings || settings->value("isModuleDockVisible", true).toBool());
    addAction(moduleDockVisibleAction);
    connect(moduleDockVisibleAction, &QAction::triggered, this, [this]() {
        areaCollapsed.remove(Qt::TopDockWidgetArea);
        areaCollapsedExtent.remove(Qt::TopDockWidgetArea);
        setModuleDockVisibility();
        syncShowHideBars();
    });

    metadataDockVisibleAction = new QAction(tr("Metadata Panel"), this);
    metadataDockVisibleAction->setObjectName("toggleMetadata");
    metadataDockVisibleAction->setShortcutVisibleInContextMenu(true);
    metadataDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isMetadataDockVisible")) metadataDockVisibleAction->setChecked(settings->value("isMetadataDockVisible").toBool());
    else metadataDockVisibleAction->setChecked(true);
    addAction(metadataDockVisibleAction);
    connect(metadataDockVisibleAction, &QAction::triggered, this, &MW::showMetadataDock);

    thumbDockVisibleAction = new QAction(tr("Film strip Panel"), this);
    thumbDockVisibleAction->setObjectName("toggleThumbs");
    thumbDockVisibleAction->setShortcutVisibleInContextMenu(true);
    thumbDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isThumbDockVisible")) thumbDockVisibleAction->setChecked(settings->value("isThumbDockVisible").toBool());
    else thumbDockVisibleAction->setChecked(true);
    addAction(thumbDockVisibleAction);
    connect(thumbDockVisibleAction, &QAction::triggered, this, &MW::showThumbDock);

    embelDockVisibleAction = new QAction(tr("Embellish Editor Panel"), this);
    embelDockVisibleAction->setObjectName("toggleEmbelDock");
    embelDockVisibleAction->setShortcutVisibleInContextMenu(true);
    embelDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isEmbelDockVisible")) embelDockVisibleAction->setChecked(settings->value("isEmbelDockVisible").toBool());
    else embelDockVisibleAction->setChecked(false);
    addAction(embelDockVisibleAction);
    connect(embelDockVisibleAction, &QAction::triggered, this, &MW::showEmbelDock);

    developDockVisibleAction = new QAction(tr("Develop Editor Panel"), this);
    developDockVisibleAction->setObjectName("toggleDevelopDock");
    developDockVisibleAction->setShortcutVisibleInContextMenu(true);
    developDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isDevelopDockVisible")) developDockVisibleAction->setChecked(settings->value("isDevelopDockVisible").toBool());
    else developDockVisibleAction->setChecked(false);
    addAction(developDockVisibleAction);
    connect(developDockVisibleAction, &QAction::triggered, this, &MW::showDevelopDock);

    /* Window > Recipes Panel shows / hides the Recipes panel (historyDock): the develop
       History and the saved Presets, each in its own section, and any later section.
       Like the other panel toggles it has no key (F5-F8 hide/show a whole side); H was
       its Develop-local key until 2026-11-22. The objectName, the settings key and the
       workspace field keep the "History" name: they are a saved format. */
    historyDockVisibleAction = new QAction(tr("Recipes Panel"), this);
    historyDockVisibleAction->setObjectName("toggleHistoryDock");
    historyDockVisibleAction->setShortcutVisibleInContextMenu(true);
    historyDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isHistoryDockVisible")) historyDockVisibleAction->setChecked(settings->value("isHistoryDockVisible").toBool());
    else historyDockVisibleAction->setChecked(false);
    addAction(historyDockVisibleAction);
    connect(historyDockVisibleAction, &QAction::triggered, this, &MW::showHistoryDock);

    /* Not in any menu and no key (Window > Develop Presets and P were removed
       2026-11-22). It survives because its checked state mirrors the Recipes panel's
       Presets SECTION, and is saved as the workspace field isPresetsDockVisible. */
    presetsDockVisibleAction = new QAction(tr("Develop Presets"), this);
    presetsDockVisibleAction->setObjectName("togglePresetsDock");
    presetsDockVisibleAction->setShortcutVisibleInContextMenu(true);
    presetsDockVisibleAction->setCheckable(true);
    if (isSettings && settings->contains("isPresetsDockVisible")) presetsDockVisibleAction->setChecked(settings->value("isPresetsDockVisible").toBool());
    else presetsDockVisibleAction->setChecked(false);
    addAction(presetsDockVisibleAction);
    connect(presetsDockVisibleAction, &QAction::triggered, this, &MW::showPresetsDock);

    /* F5-F8, Lightroom's keys: hide/show every panel on one side of the window. The
       same thing as clicking that side's ShowHideBar triangle (MW::toggleDockArea), so
       not checkable -- the collapsed state lives in areaCollapsed, not in an action. */
    auto sideAction = [this](QAction *&a, const QString &text, const char *name,
                             Qt::DockWidgetArea area) {
        a = new QAction(text, this);
        a->setObjectName(name);
        a->setShortcutVisibleInContextMenu(true);
        addAction(a);
        connect(a, &QAction::triggered, this, [this, area]{ toggleDockAreaFromKey(area); });
    };
    sideAction(toggleTopPanelsAction,    tr("Hide/Show Top Panel"),
               "toggleTopPanels",    Qt::TopDockWidgetArea);
    sideAction(toggleBottomPanelsAction, tr("Hide/Show Bottom Panel"),
               "toggleBottomPanels", Qt::BottomDockWidgetArea);
    sideAction(toggleLeftPanelsAction,   tr("Hide/Show Left Panels"),
               "toggleLeftPanels",   Qt::LeftDockWidgetArea);
    sideAction(toggleRightPanelsAction,  tr("Hide/Show Right Panels"),
               "toggleRightPanels",  Qt::RightDockWidgetArea);

    /* "R" toggles the Develop Transform (crop + perspective) panel. From Browse
       (Preview) it enters Develop first and opens the panel (toggleDevelopTransform).
       Like every Develop-local action it has no QKeySequence -- loadDevelopShortcuts
       owns the key in Develop and MW::eventFilter dispatches it in Preview -- and the
       tab in the text renders the hint a key-less action cannot. */
    developTransformAction = new QAction(tr("Crop / Transform Panel\tR"), this);
    developTransformAction->setObjectName("toggleDevelopTransform");
    developTransformAction->setShortcutVisibleInContextMenu(true);
    developTransformAction->setCheckable(true);
    developTransformAction->setChecked(false);   // crop starts off (panel starts hidden)
    addAction(developTransformAction);
    connect(developTransformAction, &QAction::triggered, this, &MW::toggleDevelopTransform);

    /* "O" hides/shows the current scope's mask overlay tint while a mask tool is active
       (see the real image without the red coverage tint; handles/cursor stay). No-op
       outside mask editing. */
    toggleMaskOverlayAction = new QAction(tr("Mask Overlay\tO"), this);
    toggleMaskOverlayAction->setObjectName("toggleMaskOverlay");
    toggleMaskOverlayAction->setShortcutVisibleInContextMenu(true);
    addAction(toggleMaskOverlayAction);
    connect(toggleMaskOverlayAction, &QAction::triggered, this, &MW::toggleMaskOverlay);

    // rgh delete this ?
    metadataFixedSizeAction = new QAction(tr("Metadata Panel Fix Size"), this);
    metadataFixedSizeAction->setObjectName("metadataFixedSize");
    metadataFixedSizeAction->setShortcutVisibleInContextMenu(true);
    metadataFixedSizeAction->setCheckable(true);
    addAction(metadataFixedSizeAction);
    connect(metadataFixedSizeAction, &QAction::triggered, this, &MW::setMetadataDockFixedSize);

    // Workspace submenu of Window menu
    newWorkspaceAction = new QAction(tr("New Custom Workspace ..."), this);
    newWorkspaceAction->setObjectName("newWorkspace");
    newWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(newWorkspaceAction);
    connect(newWorkspaceAction, &QAction::triggered, this, &MW::newWorkspace);

    manageWorkspaceAction = new QAction(tr("Manage Custom Workspaces ..."), this);
    manageWorkspaceAction->setObjectName("manageWorkspaces");
    manageWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(manageWorkspaceAction);
    /* A lambda: triggered(bool) would arrive as wf 0 (Browse) and filter the list. */
    connect(manageWorkspaceAction, &QAction::triggered, this, [this] { manageWorkspaces(); });

    /*  Workspace history (MW::StepWorkspaceHistory).  The text names the workspace a
        step goes to, and a greyed item says why (MW::SyncWorkspaceHistory). */
    previousWorkspaceAction = new QAction(tr("Previous Workspace"), this);
    previousWorkspaceAction->setObjectName("previousWorkspace");
    previousWorkspaceAction->setShortcut(QKeySequence("Alt+W"));
    previousWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(previousWorkspaceAction);
    connect(previousWorkspaceAction, &QAction::triggered, this,
            [this] { StepWorkspaceHistory(-1); });

    nextWorkspaceAction = new QAction(tr("Next Workspace"), this);
    nextWorkspaceAction->setObjectName("nextWorkspace");
    nextWorkspaceAction->setShortcut(QKeySequence("Shift+Alt+W"));
    nextWorkspaceAction->setShortcutVisibleInContextMenu(true);
    addAction(nextWorkspaceAction);
    connect(nextWorkspaceAction, &QAction::triggered, this,
            [this] { StepWorkspaceHistory(1); });

    // general connection to handle invoking new workspaces
    // MacOS will not allow runtime menu insertions.  Cludge workaround
    // add 10 dummy menu items and then hide until use.
    int n = workspaces->count();
    for (int i = 0; i < 10; i++) {
        QString name;
        QString objName = "";
        if (i < n) {
            name = workspaceMenuName(workspaces->at(i));
            objName = "workspace" + QString::number(i);
        }
        else name = "Future Workspace" + QString::number(i);

        workspaceActions.append(new QAction(name, this));
        if (i < n) {
            workspaceActions.at(i)->setShortcut(QKeySequence("Ctrl+" + QString::number(i)));
            workspaceActions.at(i)->setObjectName(objName);
            workspaceActions.at(i)->setShortcutVisibleInContextMenu(true);
            workspaceActions.at(i)->setText(name);
            workspaceActions.at(i)->setVisible(true);
            addAction(workspaceActions.at(i));
        }
        if (i >= n) workspaceActions.at(i)->setVisible(false);
        workspaceActions.at(i)->setShortcut(QKeySequence("Ctrl+" + QString::number(i)));
    }
    addActions(workspaceActions);

    /*  THE DEFAULT WORKSPACES (see MW::invokeWorkflowLayout and MW::workflowLayoutOrder).
        One Modify, one Reset and one Save as Winnow Default (G::isRory only) item per
        layout, indexed by WorkflowLayout, so a layout other than the one on screen can
        be saved over or reset.
        MW::syncWorkflowWorkspaceMenus sets their enabled state and tooltips when the
        Workspace menu is about to show. */
    const QStringList layNames = workflowNames();
    saveDefaultActions.resize(WsCount);
    resetDefaultActions.resize(WsCount);
    saveWinnowDefaultActions.resize(WsCount);
    for (int lay : workflowLayoutOrder()) {
        QAction *save = new QAction(layNames.at(lay), this);
        save->setObjectName("saveDefault" + workflowKeys().at(lay));
        connect(save, &QAction::triggered, this, [this, lay] { saveLayoutAsDefault(lay); });
        saveDefaultActions[lay] = save;

        QAction *reset = new QAction(layNames.at(lay), this);
        reset->setObjectName("resetDefault" + workflowKeys().at(lay));
        connect(reset, &QAction::triggered, this, [this, lay] { resetDefaultLayout(lay); });
        resetDefaultActions[lay] = reset;

        QAction *ship = new QAction(layNames.at(lay), this);
        ship->setObjectName("saveWinnowDefault" + workflowKeys().at(lay));
        connect(ship, &QAction::triggered, this,
                [this, lay] { saveLayoutAsWinnowDefault(lay); });
        saveWinnowDefaultActions[lay] = ship;
    }

    revertAllLayoutsAction = new QAction(tr("All"), this);
    revertAllLayoutsAction->setObjectName("revertAllLayouts");
    connect(revertAllLayoutsAction, &QAction::triggered, this, &MW::revertAllLayouts);

    /*  Shown only while a custom workspace is in use; its text names it. */
    updateCustomWorkspaceAction = new QAction(tr("Update Custom Workspace"), this);
    updateCustomWorkspaceAction->setObjectName("updateCustomWorkspace");
    updateCustomWorkspaceAction->setVisible(false);
    connect(updateCustomWorkspaceAction, &QAction::triggered,
            this, &MW::updateCustomWorkspace);
}

void MW::createHelpActions()
{
    //Help menu

    checkForUpdateAction = new QAction(tr("Check for updates"), this);
    checkForUpdateAction->setObjectName("CheckForUpdate");
    checkForUpdateAction->setShortcutVisibleInContextMenu(true);
    addAction(checkForUpdateAction);
    /* lambda (not &MW::checkForUpdate) so QAction::triggered(bool) is not forwarded into
       the silent parameter — a manual check is always loud. */
    connect(checkForUpdateAction, &QAction::triggered, this, [this]{ checkForUpdate(false); });

    whatsNewAction = new QAction(tr("What's new"), this);
    whatsNewAction->setObjectName("WhatsNew");
    whatsNewAction->setShortcutVisibleInContextMenu(true);
    addAction(whatsNewAction);
    connect(whatsNewAction, &QAction::triggered, this, [this]{ showWhatsNew(false); });

    /* Audit Keywords: find images whose keywords do not match how they look. In the
       Edit menu and the Keywords panel's context menu. */
    auditKeywordsAction = new QAction(tr("Audit Keywords..."), this);
    auditKeywordsAction->setObjectName("auditKeywords");
    auditKeywordsAction->setShortcutVisibleInContextMenu(true);
    addAction(auditKeywordsAction);
    connect(auditKeywordsAction, &QAction::triggered, this, &MW::auditKeywords);

    manageModelsAction = new QAction(tr("Manage AI models"), this);
    manageModelsAction->setObjectName("ManageAIModels");
    manageModelsAction->setShortcutVisibleInContextMenu(true);
    addAction(manageModelsAction);
    connect(manageModelsAction, &QAction::triggered, this, &MW::manageModels);

    aboutAction = new QAction(tr("About"), this);
    aboutAction->setObjectName("about");
    aboutAction->setShortcutVisibleInContextMenu(true);
    addAction(aboutAction);
    connect(aboutAction, &QAction::triggered, this, &MW::about);

    helpAction = new QAction(tr("Winnow Help"), this);
    helpAction->setObjectName("help");
    helpAction->setShortcutVisibleInContextMenu(true);
    addAction(helpAction);
    connect(helpAction, &QAction::triggered, this, &MW::help);

    helpShortcutsAction = new QAction(tr("Winnow Shortcuts"), this);
    helpShortcutsAction->setObjectName("helpShortcuts");
    helpShortcutsAction->setShortcutVisibleInContextMenu(true);
    addAction(helpShortcutsAction);
    connect(helpShortcutsAction, &QAction::triggered, this, &MW::helpShortcuts);

    helpWelcomeAction = new QAction(tr("Show welcome screen"), this);
    helpWelcomeAction->setObjectName("helpWelcome");
    helpWelcomeAction->setShortcutVisibleInContextMenu(true);
    addAction(helpWelcomeAction);
    connect(helpWelcomeAction, &QAction::triggered, this, &MW::helpWelcome);

    helpPerformanceTipsAction = new QAction(tr("Performance tips"), this);
    helpPerformanceTipsAction->setObjectName("helPerformanceTips");
    helpPerformanceTipsAction->setShortcutVisibleInContextMenu(true);
    addAction(helpPerformanceTipsAction);
    connect(helpPerformanceTipsAction, &QAction::triggered, this, &MW::helpPerformanceTips);

    helpFocusStackingTipsAction = new QAction(tr("Focus Stacking tips"), this);
    helpFocusStackingTipsAction->setObjectName("helpFocusStackingTips");
    helpFocusStackingTipsAction->setShortcutVisibleInContextMenu(true);
    addAction(helpFocusStackingTipsAction);
    connect(helpFocusStackingTipsAction, &QAction::triggered, this, &MW::helpFocusStackingTips);

    helpPicturesAction = new QAction(tr("About Previews, Originals and Edits..."), this);
    helpPicturesAction->setObjectName("helpPictures");
    addAction(helpPicturesAction);
    connect(helpPicturesAction, &QAction::triggered, this, &MW::helpPictures);

    helpCachingAction = new QAction(tr("About Caching..."), this);
    helpCachingAction->setObjectName("helpCaching");
    addAction(helpCachingAction);
    connect(helpCachingAction, &QAction::triggered, this, &MW::helpCaching);

    // Help menu and the bottom of the thumbnail context menu
    helpThumbnailSchematicAction = new QAction(tr("Thumbnail schematic help"), this);
    helpThumbnailSchematicAction->setObjectName("helpThumbnailSchematic");
    addAction(helpThumbnailSchematicAction);
    connect(helpThumbnailSchematicAction, &QAction::triggered,
            this, &MW::helpThumbnailSchematic);

    helpRevealLogFileAction = new QAction("Send log files to Winnow", this);
    helpRevealLogFileAction->setObjectName("RevealLogFileAct");
    helpRevealLogFileAction->setShortcutVisibleInContextMenu(true);
    addAction(helpRevealLogFileAction);
    connect(helpRevealLogFileAction, &QAction::triggered, this, &MW::revealLogFile);

    // Help Diagnostics

    diagnosticsAllAction = new QAction(tr("All Diagnostics"), this);
    diagnosticsAllAction->setObjectName("diagnosticsAll");
    diagnosticsAllAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsAllAction);
    connect(diagnosticsAllAction, &QAction::triggered, this, &MW::diagnosticsAll);

    diagnosticsCurrentAction = new QAction(tr("Current Row Diagnostics"), this);
    diagnosticsCurrentAction->setObjectName("diagnosticsCurrent");
    diagnosticsCurrentAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsCurrentAction);
    connect(diagnosticsCurrentAction, &QAction::triggered, this, &MW::diagnosticsCurrent);

    viewLogIssuesAction = new QAction(tr("View all issues"), this);
    viewLogIssuesAction->setObjectName("diagnosticsLogIssuesAction");
    viewLogIssuesAction->setShortcutVisibleInContextMenu(true);
    addAction(viewLogIssuesAction);
    connect(viewLogIssuesAction, &QAction::triggered, this, &MW::allIssuesReport);

    viewSessionIssuesAction = new QAction(tr("View session issues"), this);
    viewSessionIssuesAction->setObjectName("diagnosticsSessionIssuesAction");
    viewSessionIssuesAction->setShortcutVisibleInContextMenu(true);
    addAction(viewSessionIssuesAction);
    connect(viewSessionIssuesAction, &QAction::triggered, this, &MW::sessionIssuesReport);

    // clearIssuesAction = new QAction(tr("Clear session issues"), this);
    // clearIssuesAction->setObjectName("diagnosticsClearIssuesAction");
    // clearIssuesAction->setShortcutVisibleInContextMenu(true);
    // addAction(clearIssuesAction);
    // connect(clearIssuesAction, &QAction::triggered, this, &MW::sessionIssuesReport);

    /* For this session only: the state is never saved, so every session starts with it
       off. The issue log is separate and always on. */
    logActivityAction = new QAction(tr("Log activity"), this);
    logActivityAction->setObjectName("logActivityAction");
    logActivityAction->setCheckable(true);
    logActivityAction->setChecked(G::isLogger);
    logActivityAction->setToolTip(
        tr("Record what Winnow does in the activity log, to help find the cause of a "
           "problem. Winnow runs slower while this is on. It turns off when you quit."));
    logActivityAction->setShortcutVisibleInContextMenu(true);
    addAction(logActivityAction);
    connect(logActivityAction, &QAction::triggered, this, [](bool on) {
        if (on) G::sendLogToFile = true;
        G::isLogger = on;
        G::log("Log activity", on ? "turned on" : "turned off");
    });

    viewLogAction = new QAction(tr("View activity log"), this);
    viewLogAction->setObjectName("showLogAction");
    viewLogAction->setShortcutVisibleInContextMenu(true);
    addAction(viewLogAction);
    connect(viewLogAction, &QAction::triggered, this, &MW::logReport);

    clearLogAction = new QAction(tr("Clear activity log"), this);
    clearLogAction->setObjectName("clearLogAction");
    clearLogAction->setShortcutVisibleInContextMenu(true);
    addAction(clearLogAction);
    connect(clearLogAction, &QAction::triggered, this, &Utilities::clearLog);

    mailLogAction = new QAction(tr("Mail logs to Winnow for review"), this);
    mailLogAction->setObjectName("mailLogAction");
    mailLogAction->setShortcutVisibleInContextMenu(true);
    addAction(mailLogAction);
    connect(mailLogAction, &QAction::triggered, this, &MW::mailLogs);

    reportIssueAction = new QAction(tr("Report issues or feedback..."), this);
    reportIssueAction->setObjectName("reportIssueAction");
    reportIssueAction->setShortcutVisibleInContextMenu(true);
    addAction(reportIssueAction);
    connect(reportIssueAction, &QAction::triggered, this, &MW::reportIssue);

    diagnosticsDevelopAction = new QAction(tr("Develop diagnostics"), this);
    diagnosticsDevelopAction->setObjectName("diagnosticsDevelop");
    diagnosticsDevelopAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsDevelopAction);
    connect(diagnosticsDevelopAction, &QAction::triggered, this, &MW::diagnosticsDevelop);

    diagnosticsShortcutsAction = new QAction(tr("Shortcut coverage"), this);
    diagnosticsShortcutsAction->setObjectName("diagnosticsShortcuts");
    diagnosticsShortcutsAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsShortcutsAction);
    connect(diagnosticsShortcutsAction, &QAction::triggered, this, &MW::diagnosticsShortcuts);

    diagnosticsMainAction = new QAction(tr("Main diagnostics"), this);
    diagnosticsMainAction->setObjectName("diagnosticsMain");
    diagnosticsMainAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsMainAction);
    connect(diagnosticsMainAction, &QAction::triggered, this, &MW::diagnosticsMain);

    diagnosticsSelectionAction = new QAction(tr("Selection diagnostics"), this);
    diagnosticsSelectionAction->setObjectName("diagnosticsSelection");
    diagnosticsSelectionAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsSelectionAction);
    connect(diagnosticsSelectionAction, &QAction::triggered, this, &MW::diagnosticsSelection);

    diagnosticsWorkspacesAction = new QAction(tr("Workspaces diagnostics"), this);
    diagnosticsWorkspacesAction->setObjectName("diagnosticsWorkspaces");
    diagnosticsWorkspacesAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsWorkspacesAction);
    connect(diagnosticsWorkspacesAction, &QAction::triggered, this, &MW::diagnosticsWorkspaces);

    diagnosticsGridViewAction = new QAction(tr("GridView diagnostics"), this);
    diagnosticsGridViewAction->setObjectName("diagnosticsGridView");
    diagnosticsGridViewAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsGridViewAction);
    connect(diagnosticsGridViewAction, &QAction::triggered, this, &MW::diagnosticsGridView);

    diagnosticsFSTreeAction = new QAction(tr("FSTree diagnostics"), this);
    diagnosticsFSTreeAction->setObjectName("diagnosticsFSTree");
    diagnosticsFSTreeAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsFSTreeAction);
    connect(diagnosticsFSTreeAction, &QAction::triggered, this, &MW::diagnosticsFSTree);

    diagnosticsThumbViewAction = new QAction(tr("ThumbView diagnostics"), this);
    diagnosticsThumbViewAction->setObjectName("diagnosticsThumbView");
    diagnosticsThumbViewAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsThumbViewAction);
    connect(diagnosticsThumbViewAction, &QAction::triggered, this, &MW::diagnosticsThumbView);

    diagnosticsImageViewAction = new QAction(tr("ImageView diagnostics"), this);
    diagnosticsImageViewAction->setObjectName("diagnosticsImageView");
    diagnosticsImageViewAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsImageViewAction);
    connect(diagnosticsImageViewAction, &QAction::triggered, this, &MW::diagnosticsImageView);

    diagnosticsMetadataAction = new QAction(tr("Metadata diagnostics"), this);
    diagnosticsMetadataAction->setObjectName("diagnosticsMetadata");
    diagnosticsMetadataAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsMetadataAction);
    connect(diagnosticsMetadataAction, &QAction::triggered, this, &MW::diagnosticsMetadata);

    diagnosticsFiltersAction = new QAction(tr("Filters diagnostics"), this);
    diagnosticsFiltersAction->setObjectName("diagnosticsFilters");
    diagnosticsFiltersAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsFiltersAction);
    connect(diagnosticsFiltersAction, &QAction::triggered, this, &MW::diagnosticsFilters);

    diagnosticsKeywordsAction = new QAction(tr("Keywords diagnostics"), this);
    diagnosticsKeywordsAction->setObjectName("diagnosticsKeywords");
    diagnosticsKeywordsAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsKeywordsAction);
    connect(diagnosticsKeywordsAction, &QAction::triggered, this, &MW::diagnosticsKeywords);

    diagnosticsCatalogAction = new QAction(tr("Catalog diagnostics"), this);
    diagnosticsCatalogAction->setObjectName("diagnosticsCatalog");
    diagnosticsCatalogAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsCatalogAction);
    connect(diagnosticsCatalogAction, &QAction::triggered, this, &MW::diagnosticsCatalog);

    diagnosticsDataModelAction = new QAction(tr("DataModel diagnostics"), this);
    diagnosticsDataModelAction->setObjectName("diagnosticsDataModel");
    diagnosticsDataModelAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsDataModelAction);
    connect(diagnosticsDataModelAction, &QAction::triggered, this, &MW::diagnosticsDataModel);

    diagnosticsDataModelAllRowsAction = new QAction(tr("DataModel diagnostics all rows"), this);
    diagnosticsDataModelAllRowsAction->setObjectName("diagnosticsDataModelAllRows");
    diagnosticsDataModelAllRowsAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsDataModelAllRowsAction);
    connect(diagnosticsDataModelAllRowsAction, &QAction::triggered, this, &MW::diagnosticsDataModelAllRows);

    diagnosticsBlankRowsAction = new QAction(tr("Blank thumbnail report"), this);
    diagnosticsBlankRowsAction->setObjectName("diagnosticsBlankRows");
    diagnosticsBlankRowsAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsBlankRowsAction);
    connect(diagnosticsBlankRowsAction, &QAction::triggered, this, &MW::diagnosticsBlankRows);

    diagnosticsMetadataCacheAction = new QAction(tr("MetadataCache diagnostics"), this);
    diagnosticsMetadataCacheAction->setObjectName("diagnosticsMetadataCache");
    diagnosticsMetadataCacheAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsMetadataCacheAction);
    connect(diagnosticsMetadataCacheAction, &QAction::triggered, this, &MW::diagnosticsMetadataCache);

    diagnosticsImageCacheAction = new QAction(tr("ImageCache diagnostics"), this);
    diagnosticsImageCacheAction->setObjectName("diagnosticsImageCache");
    diagnosticsImageCacheAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsImageCacheAction);
    connect(diagnosticsImageCacheAction, &QAction::triggered, this, &MW::diagnosticsImageCache);

    diagnosticsPipelineSyncAction = new QAction(tr("Pipeline sync counters"), this);
    diagnosticsPipelineSyncAction->setObjectName("diagnosticsPipelineSync");
    diagnosticsPipelineSyncAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsPipelineSyncAction);
    connect(diagnosticsPipelineSyncAction, &QAction::triggered,
            this, &MW::diagnosticsPipelineSync);

    diagnosticsMemoryAction = new QAction(tr("Memory diagnostics"), this);
    diagnosticsMemoryAction->setObjectName("diagnosticsMemory");
    diagnosticsMemoryAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsMemoryAction);
    connect(diagnosticsMemoryAction, &QAction::triggered, this, &MW::diagnosticsMemory);

    // every G:: color drawn in itself, with its value and use (MW::diagnosticsColors)
    diagnosticsColorsAction = new QAction(tr("Colors diagnostics"), this);
    diagnosticsColorsAction->setObjectName("diagnosticsColors");
    diagnosticsColorsAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsColorsAction);
    connect(diagnosticsColorsAction, &QAction::triggered, this, &MW::diagnosticsColors);

    /*  THE INGEST PROBE IS A TOGGLE, NOT A REPORT, and it is listed first because it has
        to be armed BEFORE the session it measures. A report read from a probe that was
        never armed says so (see IngestProbe::Report), rather than presenting an empty
        run as a clean one. */
    ingestProbeArmAction = new QAction(tr("Ingest probe (record cull session)"), this);
    ingestProbeArmAction->setObjectName("ingestProbeArm");
    ingestProbeArmAction->setCheckable(true);
    /*  Winnow --ingestprobe set the flag before the window existed, so the menu has to
        agree with it -- and the probe's clock has to be started, which only Arm does. */
    ingestProbeArmAction->setChecked(G::isIngestProbe.load(std::memory_order_relaxed));
    if (ingestProbeArmAction->isChecked()) {
        IngestProbe::Instance().Arm(true);
        armGuiStallWatchdog();
    }
    ingestProbeArmAction->setToolTip(
        tr("Record every selection, loupe outcome and classification keypress. "
           "Read the result with \"Ingest probe report\"."));
    ingestProbeArmAction->setShortcutVisibleInContextMenu(true);
    addAction(ingestProbeArmAction);
    connect(ingestProbeArmAction, &QAction::triggered, this, &MW::toggleIngestProbe);

    diagnosticsIngestAction = new QAction(tr("Ingest probe report"), this);
    diagnosticsIngestAction->setObjectName("diagnosticsIngest");
    diagnosticsIngestAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsIngestAction);
    connect(diagnosticsIngestAction, &QAction::triggered, this, &MW::diagnosticsIngest);

    /*  THE PANEL PROBE IS ALSO A TOGGLE, and its tick is PERSISTED (see
        MW::togglePanelProbe): the sizing it records happens in showEvent, before this
        menu can be reached, so ticking it here is really arming the NEXT launch.
        setupPanelProbe has already armed the probe by the time the actions are built --
        this only has to agree with it. */
    panelProbeArmAction = new QAction(tr("Panel probe (record panel sizing)"), this);
    panelProbeArmAction->setObjectName("panelProbeArm");
    panelProbeArmAction->setCheckable(true);
    panelProbeArmAction->setChecked(G::isPanelProbe.load(std::memory_order_relaxed));
    panelProbeArmAction->setToolTip(
        tr("Record panel sizing, to diagnose panels that open the wrong size.\n"
           "Stays on for the next launch. Read it with \"Panel probe report\"."));
    panelProbeArmAction->setShortcutVisibleInContextMenu(true);
    addAction(panelProbeArmAction);
    connect(panelProbeArmAction, &QAction::triggered, this, &MW::togglePanelProbe);

    diagnosticsPanelAction = new QAction(tr("Panel probe report"), this);
    diagnosticsPanelAction->setObjectName("diagnosticsPanel");
    diagnosticsPanelAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsPanelAction);
    connect(diagnosticsPanelAction, &QAction::triggered, this, &MW::diagnosticsPanel);

    diagnosticsEmbellishAction = new QAction(tr("Embellish diagnostics"), this);
    diagnosticsEmbellishAction->setObjectName("diagnosticsEmbellish");
    diagnosticsEmbellishAction->setShortcutVisibleInContextMenu(true);
    addAction(diagnosticsEmbellishAction);
    connect(diagnosticsEmbellishAction, &QAction::triggered, this, &MW::diagnosticsEmbellish);

    // Tests
    traverseFolderStressTestAction = new QAction(tr("Traverse images in current folder stress test"), this);
    traverseFolderStressTestAction->setObjectName("traversFoldersStressTest");
    traverseFolderStressTestAction->setShortcutVisibleInContextMenu(true);
    addAction(traverseFolderStressTestAction);
    connect(traverseFolderStressTestAction, &QAction::triggered, this, &MW::traverseFolderStressTestFromMenu);

    // Tests
    bounceFoldersStressTestAction = new QAction(tr("Bounce bookmarks stress test"), this);
    bounceFoldersStressTestAction->setObjectName("bounceBookmarksStressTest");
    bounceFoldersStressTestAction->setShortcutVisibleInContextMenu(true);
    addAction(bounceFoldersStressTestAction);
    connect(bounceFoldersStressTestAction, &QAction::triggered, this, &MW::bounceFoldersStressTestFromMenu);
}

void MW::createMiscActions()
{
    copyInfoTextToClipboardAction = new QAction(tr("Copy info field text"), this);
    copyInfoTextToClipboardAction->setObjectName("copyInfoviewText");
    copyInfoTextToClipboardAction->setShortcutVisibleInContextMenu(true);
    addAction(copyInfoTextToClipboardAction);
    connect(copyInfoTextToClipboardAction, &QAction::triggered, infoView, &InfoView::copyEntry);

    // Rory (extra functionality)
    /*  Named, not "Test": it is one of four items in Help > Diagnostics > Tests >
        Developer now, and two of them were both called "Test". */
    roryAction = new QAction(tr("Toggle Rory Mode"), this);
    roryAction->setObjectName("rory");
    roryAction->setShortcutVisibleInContextMenu(true);
    addAction(roryAction);
    roryAction->setShortcut(QKeySequence("Shift+Ctrl+Alt+."));
    connect(roryAction, &QAction::triggered, this, &MW::toggleRory);

    // Testing

    testAction = new QAction(tr("Test"), this);
    testAction->setObjectName("test");
    testAction->setShortcutVisibleInContextMenu(true);
    addAction(testAction);
    testAction->setShortcut(QKeySequence("Shift+Ctrl+Alt+T"));
    connect(testAction, &QAction::triggered, this, &MW::test);

    testAction1 = new QAction(tr("Test1"), this);
    testAction1->setObjectName("test1");
    testAction1->setShortcutVisibleInContextMenu(true);
    addAction(testAction1);
    testAction1->setShortcut(QKeySequence("/"));
    connect(testAction1, &QAction::triggered, this, &MW::test);

    testNewFileFormatAction = new QAction(tr("Test Metadata"), this);
    testNewFileFormatAction->setObjectName("testNewFileFormat");
    testNewFileFormatAction->setShortcutVisibleInContextMenu(true);
    addAction(testNewFileFormatAction);
    testNewFileFormatAction->setShortcut(QKeySequence("Shift+Ctrl+Alt+F"));
    connect(testNewFileFormatAction, &QAction::triggered, this, &MW::testNewFileFormat);

    // Possibly needed actions

    //    enterAction = new QAction(tr("Enter"), this);
    //    enterAction->setObjectName("enterAction");
    //    enterAction->setShortcut(QKeySequence("X"));
    //    connect(enterAction, SIGNAL(triggered()), this, SLOT(enter()));

    // used in fsTree and bookmarks
    pasteFilesAction = new QAction(tr("Paste files"), this);
    pasteFilesAction->setObjectName("paste");
    pasteFilesAction->setShortcutVisibleInContextMenu(true);
    pasteFilesAction->setShortcut(QKeySequence("Ctrl+V"));
    addAction(pasteFilesAction);
    // connect(pasteFilesAction, &QAction::triggered, this, &MW::pasteFiles);
    connect(pasteFilesAction, &QAction::triggered, this,
           [this](){pasteFiles(mouseOverFolderPath);});

    // the Library-only items start in the state of the scope Winnow starts in
    updateLibraryOnlyActions();
}

void MW::createMenus()
{
    if (G::isLogger) G::log("MW::createMenus");

    createFileMenu();
    createIngestMenu();
    createEditMenu();
    updateTargetCollectionActions();    // the menu's half exists only now
    createGoMenu();
    createFilterMenu();
    createSortMenu();
    createEmbellishMenu();
    createFocusStackMenu();
    createImageMergeMenu();
    createDevelopMenu();
    createUtilMenu();
    createViewMenu();
    createWindowMenu();
    createHelpMenu();

    createMainMenu();
    createMainContextMenu();
    createFSTreeContextMenu();
    createBookmarksContextMenu();
    createFiltersContextMenu();
    createInfoViewContextMenu();
    createThumbViewContextMenu();

    QLabel *label = new QLabel;
    label->setText(" TEST ");
    label->setStyleSheet(G::cssWarning);
    QToolBar *toolBar = new QToolBar;
    toolBar->addWidget(label);

    enableSelectionDependentMenus();
}

void MW::createFileMenu()
{
    fileMenu = new QMenu(this);
    fileMenu->setToolTipsVisible(true);
    fileGroupAct = new QAction("File", this);
    fileGroupAct->setMenu(fileMenu);
    fileMenu->addAction(openAction);
    fileMenu->addAction(openUsbAction);
    openWithMenu = fileMenu->addMenu(tr("Open with..."));
    openWithMenu->addAction(manageAppAction);
    openWithMenu->addSeparator();
    // add 10 dummy menu items for external apps
    for (int i = 0; i < 10; i++) {
        openWithMenu->addAction(appActions.at(i));
    }
    recentFoldersMenu = fileMenu->addMenu(tr("Recent folders"));
    // add maxRecentFolders dummy menu items for custom workspaces
    for (int i = 0; i < maxRecentFolders; i++) {
        recentFoldersMenu->addAction(recentFolderActions.at(i));
    }
    connect(recentFoldersMenu, SIGNAL(triggered(QAction*)),
            SLOT(invokeRecentFolder(QAction*)));
    recentFoldersMenu->setToolTipsVisible(true);   // the "not in the Library" reason
    connect(recentFoldersMenu, &QMenu::aboutToShow, this, &MW::updateRecentFoldersEnabled);

    fileMenu->addAction(revealFileAction);
    /* Library only (hidden in Folders by updateLibraryOnlyActions). From this menu it
       acts on the current image, so drop any thumbnail right-clicked and dismissed. */
    fileMenu->addAction(syncFiltersFolderAction);
    connect(fileMenu, &QMenu::aboutToShow, this, [this]() { contextThumbPath.clear(); });

    fileMenu->addSeparator();
    fileMenu->addAction(openCatalogAction);
    fileMenu->addAction(manageCatalogAction);

    fileMenu->addSeparator();
    fileMenu->addAction(refreshFoldersAction);      // Folders only: updateLibraryOnlyActions
    /*  Alt+F5 and Alt+C were live shortcuts with no menu item: refreshCurrentAction was
        commented out here, and collapseFoldersAction reached the user only from the
        folder tree's context menu, where it still is. */
    fileMenu->addAction(refreshCurrentAction);
    fileMenu->addAction(collapseFoldersAction);     // Folders only: updateLibraryOnlyActions

    // fileMenu->addSeparator();
    // fileMenu->addAction(ingestAction);
    // ingestHistoryFoldersMenu = fileMenu->addMenu(tr("Ingest History"));
    // // add maxIngestHistoryFolders dummy menu items for custom workspaces
    // for (int i = 0; i < maxIngestHistoryFolders; i++) {
    //     ingestHistoryFoldersMenu->addAction(ingestHistoryFolderActions.at(i));
    // }
    // connect(ingestHistoryFoldersMenu, SIGNAL(triggered(QAction*)),
    //         SLOT(invokeIngestHistoryFolder(QAction*)));
    // fileMenu->addAction(eraseUsbAction);

    fileMenu->addSeparator();
    fileMenu->addAction(combineRawJpgAction);
    fileMenu->addAction(showAllVersionsAction);
    fileMenu->addSeparator();
    fileMenu->addAction(deleteImagesAction);
    fileMenu->addAction(deleteRejectedAction);
    fileMenu->addAction(deleteActiveFolderAction);
    fileMenu->addSeparator();
    fileMenu->addAction(renameAction);
    fileMenu->addAction(saveAsFileAction);
    fileMenu->addAction(exportDevelopedAction);
    fileMenu->addSeparator();
    fileMenu->addAction(reportMetadataAction);
    //    fileMenu->addAction(mediaReadSpeedAction);
    fileMenu->addSeparator();
    fileMenu->addAction(exitAction);    // Appears in Winnow menu in OSX
}

void MW::createIngestMenu()
{
    ingestMenu = new QMenu(this);
    ingestGroupAct = new QAction("Ingest", this);
    ingestGroupAct->setMenu(ingestMenu);
    ingestMenu->addAction(pickAction);
    ingestMenu->addAction(rejectAction);
    ingestMenu->addAction(pickUnlessRejectedAction);
    //    editMenu->addAction(filterPickAction);
    ingestMenu->addAction(clearPicksAction);
    ingestMenu->addAction(rejectUnpickedClearPicksAction);
    ingestMenu->addSeparator();
    ingestMenu->addAction(ingestAction);
    ingestHistoryFoldersMenu = ingestMenu->addMenu(tr("Ingest History"));
    // add maxIngestHistoryFolders dummy menu items for custom workspaces
    for (int i = 0; i < maxIngestHistoryFolders; i++) {
        ingestHistoryFoldersMenu->addAction(ingestHistoryFolderActions.at(i));
    }
    connect(ingestHistoryFoldersMenu, SIGNAL(triggered(QAction*)),
            SLOT(invokeIngestHistoryFolder(QAction*)));
    // ingestMenu->addAction(eraseUsbAction);
}

void MW::createEditMenu()
{
    editMenu = new QMenu(this);
    editGroupAct = new QAction("Edit", this);
    editGroupAct->setMenu(editMenu);
    editMenu->addAction(undoAction);
    editMenu->addAction(redoAction);
    /* Develop's History or a mask stroke can change without a signal MW hears (a
       stroke painted on the canvas), so the items are re-read as the menu opens. */
    connect(editMenu, &QMenu::aboutToShow, this, &MW::refreshUndoActions);
    editMenu->addSeparator();
    editMenu->addAction(selectAllAction);
    editMenu->addAction(invertSelectionAction);
    editMenu->addSeparator();
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    editMenu->addAction(shareFilesAction);
#endif
    editMenu->addAction(copyFilesAction);
    editMenu->addAction(copyImageAction);
    editMenu->addAction(copyImagePathFromContextAction);
    editMenu->addAction(pasteFilesAction);
    // editMenu->addSeparator();
    // editMenu->addAction(deleteImagesAction);
    // editMenu->addAction(deleteActiveFolderAction);
    editMenu->addSeparator();
    // editMenu->addAction(pickAction);
    // editMenu->addAction(rejectAction);
    // editMenu->addAction(pickUnlessRejectedAction);
    // //    editMenu->addAction(filterPickAction);
    // editMenu->addSeparator();
    editMenu->addAction(tokenTemplateEditorAction);
    editMenu->addAction(auditKeywordsAction);
    editMenu->addSeparator();
    ratingsMenu = editMenu->addMenu("Ratings");
    ratingsMenu->addAction(rate0Action);
    ratingsMenu->addAction(rate1Action);
    ratingsMenu->addAction(rate2Action);
    ratingsMenu->addAction(rate3Action);
    ratingsMenu->addAction(rate4Action);
    ratingsMenu->addAction(rate5Action);
    //    editMenu->addSeparator();
    labelsMenu = editMenu->addMenu("Color labels");
    labelsMenu->addAction(label0Action);
    labelsMenu->addAction(label1Action);
    labelsMenu->addAction(label2Action);
    labelsMenu->addAction(label3Action);
    labelsMenu->addAction(label4Action);
    labelsMenu->addAction(label5Action);
    editMenu->addSeparator();
    editMenu->addAction(addToTargetCollectionAction);
    /* Filled each time it opens (fillTargetCollectionMenu): the collections, the target
       checked. The other way in is the Collections panel's context menu. */
    targetCollectionMenu = editMenu->addMenu(tr("Set target collection"));
    targetCollectionMenu->setToolTipsVisible(true);
    connect(targetCollectionMenu, &QMenu::aboutToShow, this, &MW::fillTargetCollectionMenu);
    editMenu->addAction(removeFromCollectionAction);
    editMenu->addSeparator();
    editMenu->addAction(duplicateOkAction);
    editMenu->addAction(showDuplicateTwinsAction);
    editMenu->addAction(selectBurstAction);
    editMenu->addSeparator();
    /*  Versions: in Edit, its own section (was Develop > Versions until 2026-11-19).
        Shared with the thumbnail context menu (the same QMenu), enabled per the current
        image as it opens (syncVersionsMenu). */
    versionsMenu = new QMenu(tr("Versions"), this);
    versionsMenu->addAction(newVersionAction);
    versionsMenu->addAction(renameVersionAction);
    versionsMenu->addAction(deleteVersionAction);
    versionsMenu->addAction(setVersionAsMasterAction);
    versionsMenu->addSeparator();
    versionsMenu->addAction(expandVersionsAction);
    versionsMenu->addAction(collapseVersionsAction);
    versionsMenu->addAction(showAllVersionsAction);
    versionsMenu->setToolTipsVisible(true);
    connect(versionsMenu, &QMenu::aboutToShow, this, &MW::syncVersionsMenu);
    editMenu->addMenu(versionsMenu);
    /*  The versions badge's flyout (MW::showVersionBadgeMenu): open or close the
        group, then the version commands. Delete Version asks before it deletes. */
    versionBadgeMenu = new QMenu(this);
    versionBadgeMenu->setToolTipsVisible(true);
    versionBadgeMenu->addAction(expandVersionsAction);
    versionBadgeMenu->addAction(collapseVersionsAction);
    versionBadgeMenu->addSeparator();
    versionBadgeMenu->addAction(newVersionAction);
    versionBadgeMenu->addAction(renameVersionAction);
    versionBadgeMenu->addAction(setVersionAsMasterAction);
    versionBadgeMenu->addAction(deleteVersionAction);
    /*  Stacks: the same pattern as Versions -- one QMenu for Edit and the thumbnail
        context menu, synced as it opens. Tooltips on, so a greyed command says why. */
    stackMenu = new QMenu(tr("Stack"), this);
    stackMenu->setToolTipsVisible(true);
    stackMenu->addAction(groupIntoStackAction);
    stackMenu->addAction(removeFromStackAction);
    stackMenu->addAction(unstackAction);
    stackMenu->addSeparator();
    stackMenu->addAction(expandStackAction);
    stackMenu->addAction(collapseStackAction);
    connect(stackMenu, &QMenu::aboutToShow, this, &MW::syncStackMenu);
    editMenu->addMenu(stackMenu);
    /*  The stacks badge's flyout (MW::showStackBadgeMenu): the same actions, in the
        order the badge is for -- showing and hiding the stack first. */
    stackBadgeMenu = new QMenu(this);
    stackBadgeMenu->setToolTipsVisible(true);
    stackBadgeMenu->addAction(expandStackAction);
    stackBadgeMenu->addAction(collapseStackAction);
    stackBadgeMenu->addSeparator();
    stackBadgeMenu->addAction(removeFromStackAction);
    stackBadgeMenu->addAction(unstackAction);
    editMenu->addSeparator();
    editMenu->addAction(regenerateThumbsAction);
    editMenu->addSeparator();
    editMenu->addAction(rotateRightAction);
    editMenu->addAction(rotateLeftAction);
    editMenu->addSeparator();
    editMenu->addAction(prefAction);       // Appears in Winnow menu in OSX
}

void MW::createGoMenu()
{
    goMenu = new QMenu(this);
    goGroupAct = new QAction("Go", this);
    goGroupAct->setMenu(goMenu);
    goMenu->addAction(gotoFolderAction);
    goMenu->addAction(jumpAction);
    goMenu->addSeparator();
    // moved to MW::eventFilter
    goMenu->addAction(keyRightAction);
    goMenu->addAction(keyLeftAction);
    goMenu->addAction(keyUpAction);
    goMenu->addAction(keyDownAction);
    goMenu->addAction(keyPageDownAction);
    goMenu->addAction(keyPageUpAction);
    goMenu->addAction(keyHomeAction);
    goMenu->addAction(keyEndAction);
    goMenu->addSeparator();
    /*  The Shift+ and Alt+ blocks are documentation of their key more than they are
        things anyone picks with the mouse, and seventeen of them flat made the Go menu
        the longest in the bar.  Each keeps its own action (and so its own gating in
        enableSelectionDependentMenus); only the nesting changes. */
    goExtendSelectionMenu = goMenu->addMenu(tr("Extend Selection"));
    goExtendSelectionMenu->addAction(keyRightAddToSelectionAction);
    goExtendSelectionMenu->addAction(keyLeftAddToSelectionAction);
    goExtendSelectionMenu->addAction(keyUpAddToSelectionAction);
    goExtendSelectionMenu->addAction(keyDownAddToSelectionAction);
    goExtendSelectionMenu->addAction(keyPageUpAddToSelectionAction);
    goExtendSelectionMenu->addAction(keyPageDownAddToSelectionAction);
    goExtendSelectionMenu->addAction(keyHomeAddToSelectionAction);
    goExtendSelectionMenu->addAction(keyEndAddToSelectionAction);
    goScrollMenu = goMenu->addMenu(tr("Scroll"));
    goScrollMenu->addAction(keyScrollLeftAction);
    goScrollMenu->addAction(keyScrollRightAction);
    goScrollMenu->addAction(keyScrollUpAction);
    goScrollMenu->addAction(keyScrollDownAction);
    // goScrollMenu->addAction(keyScrollPageLeftAction);
    // goScrollMenu->addAction(keyScrollPageRightAction);
    goScrollMenu->addAction(keyScrollPageUpAction);
    goScrollMenu->addAction(keyScrollPageDownAction);
    goScrollMenu->addAction(keyScrollHomeAction);
    goScrollMenu->addAction(keyScrollEndAction);
    goScrollMenu->addAction(keyScrollCurrentAction);
    goMenu->addSeparator();
    goMenu->addAction(nextPickAction);
    goMenu->addAction(prevPickAction);
    goMenu->addSeparator();
    goMenu->addAction(randomImageAction);
}

void MW::createFilterMenu()
{
    filterMenu = new QMenu(this);
    filterGroupAct = new QAction("Filter", this);
    filterGroupAct->setMenu(filterMenu);
    filterMenu->addAction(filterUpdateAction);
    filterMenu->addAction(filterInvertAction);
    filterMenu->addAction(clearAllFiltersAction);
    filterMenu->addSeparator();
    filterMenu->addAction(filterPickAction);
    filterMenu->addSeparator();
    filterMenu->addAction(filterSearchAction);
    filterMenu->addSeparator();
    filterMenu->addAction(filterRating1Action);
    filterMenu->addAction(filterRating2Action);
    filterMenu->addAction(filterRating3Action);
    filterMenu->addAction(filterRating4Action);
    filterMenu->addAction(filterRating5Action);
    filterMenu->addSeparator();
    filterMenu->addAction(filterRedAction);
    filterMenu->addAction(filterYellowAction);
    filterMenu->addAction(filterGreenAction);
    filterMenu->addAction(filterBlueAction);
    filterMenu->addAction(filterPurpleAction);
    filterMenu->addSeparator();
    filterMenu->addAction(filterLastDayAction);
}

void MW::createSortMenu()
{
    sortMenu = new QMenu(this);
    sortGroupAct = new QAction("Sort", this);
    sortGroupAct->setMenu(sortMenu);
    sortMenu->addActions(sortGroupAction->actions());
    sortMenu->addSeparator();
    sortMenu->addAction(sortReverseAction);

    /* The status-bar sort chip's menu: one item per Sort menu column, labeled without
       the "Sort by" ("File name"), each triggering the Sort menu's own action so there
       is one sort path (MW::sortChangeFromAction). The ticks are re-read from the Sort
       menu each time the chip's menu opens, so a sort set elsewhere (the menu, a
       table header, a restored Library) shows here too. */
    if (sortChip && sortChip->menu()) {
        QMenu *m = sortChip->menu();
        QActionGroup *g = new QActionGroup(m);
        g->setExclusive(true);
        for (QAction *src : sortGroupAction->actions()) {
            QString label = src->text();
            if (label.startsWith("Sort by ", Qt::CaseInsensitive)) label = label.mid(8);
            if (!label.isEmpty()) label[0] = label[0].toUpper();
            QAction *a = m->addAction(label);
            a->setCheckable(true);
            a->setData(QVariant::fromValue(static_cast<void *>(src)));
            g->addAction(a);
            connect(a, &QAction::triggered, this, [src]() {
                if (!src->isChecked()) src->trigger();
            });
        }
        connect(m, &QMenu::aboutToShow, this, [m]() {
            for (QAction *a : m->actions()) {
                auto *src = static_cast<QAction *>(a->data().value<void *>());
                if (src) a->setChecked(src->isChecked());
            }
        });
    }
    // any change of the Sort menu's tick (menu, table header, restore) renames the chip
    for (QAction *src : sortGroupAction->actions())
        connect(src, &QAction::toggled, this, &MW::syncSortChip);
    syncSortChip();
}

void MW::createSlideShowActions()
{
/*
    The nine keys that work WHILE a slideshow runs.  They lived only in
    MW::keyReleaseEvent, so the H overlay was the only way to find out about them.

    None of these carries a QKeySequence, and cannot: MW::slideShow sets every QAction in
    the window to Qt::WidgetShortcut while a slideshow is running (see slideshow.cpp), so
    a real shortcut here would be dead exactly when it is needed.  The key goes in the
    text after a tab instead -- the same convention the Develop menu uses for its
    mode-local keys -- and MW::keyReleaseEvent triggers the action.
*/
    if (G::isLogger) G::log("MW::createSlideShowActions");

    slideShowNextAction = new QAction(tr("Next Slide\tX"), this);
    slideShowNextAction->setObjectName("slideShowNext");
    connect(slideShowNextAction, &QAction::triggered, this, &MW::slideShowNext);

    slideShowPrevRandomAction = new QAction(tr("Previous Random Slide\tBackspace"), this);
    slideShowPrevRandomAction->setObjectName("slideShowPrevRandom");
    connect(slideShowPrevRandomAction, &QAction::triggered, this, &MW::slideShowPrevRandom);

    slideShowPauseAction = new QAction(tr("Pause / Continue\tSpace"), this);
    slideShowPauseAction->setObjectName("slideShowPause");
    connect(slideShowPauseAction, &QAction::triggered, this, &MW::slideShowPauseOrContinue);

    slideShowWrapAction = new QAction(tr("Wrap at End of Folder\tW"), this);
    slideShowWrapAction->setObjectName("slideShowWrap");
    slideShowWrapAction->setCheckable(true);
    connect(slideShowWrapAction, &QAction::triggered, this, &MW::slideShowToggleWrap);

    slideShowRandomAction = new QAction(tr("Random Order\tR"), this);
    slideShowRandomAction->setObjectName("slideShowRandom");
    slideShowRandomAction->setCheckable(true);
    connect(slideShowRandomAction, &QAction::triggered, this, &MW::slideShowToggleRandom);

    slideShowKeysAction = new QAction(tr("Show Slideshow Keys\tH"), this);
    slideShowKeysAction->setObjectName("slideShowKeys");
    connect(slideShowKeysAction, &QAction::triggered, this, &MW::slideShowKeysHelp);

    /*  Interval: keys 1-9 index the delay table in MW::keyReleaseEvent
        {1,2,3,5,10,30,60,180,600} seconds.  The action data carries the seconds, the
        text carries the key. */
    struct Interval { int seconds; const char *text; const char *key; };
    static const Interval intervals[] = {
        {  1, QT_TR_NOOP("1 second"),   "1"}, {  2, QT_TR_NOOP("2 seconds"), "2"},
        {  3, QT_TR_NOOP("3 seconds"),  "3"}, {  5, QT_TR_NOOP("5 seconds"), "4"},
        { 10, QT_TR_NOOP("10 seconds"), "5"}, { 30, QT_TR_NOOP("30 seconds"),"6"},
        { 60, QT_TR_NOOP("1 minute"),   "7"}, {180, QT_TR_NOOP("3 minutes"), "8"},
        {600, QT_TR_NOOP("10 minutes"), "9"},
    };
    slideShowIntervalGroup = new QActionGroup(this);
    slideShowIntervalGroup->setExclusive(true);
    for (const Interval &i : intervals) {
        QAction *a = new QAction(QString("%1\t%2").arg(tr(i.text)).arg(i.key), this);
        a->setCheckable(true);
        a->setData(i.seconds);
        slideShowIntervalGroup->addAction(a);
        slideShowIntervalActions << a;
    }
    connect(slideShowIntervalGroup, &QActionGroup::triggered,
            this, &MW::slideShowSetDelayFromAction);
}

void MW::createDevelopMenu()
{
/*
    Develop was a submenu of Utilities.  It is an operation mode with its own key (D),
    its own dock, its own history and its own export, so it sits in the menu bar beside
    View rather than two levels down.

    The Develop mode tools were previously reachable only by their shortcut keys, which
    made them invisible to anyone not reading the help.  The keys shown after the tab are
    Develop mode local -- outside Develop mode they do what the global table says
    (S = Slideshow, X = Reject...), so the items are enabled only in Develop mode (see
    syncDevelopMenuEnabled).

    Regrouped 2026-12-25, from 41 items in one list.  Lasso, Marquee, Paint, Text, Shape
    and Paste as Layer have actions for their keys but no item of their own: what they
    make is in New Layer.
*/
    developMenu = new QMenu(this);
    developGroupAct = new QAction("Develop", this);
    developGroupAct->setMenu(developMenu);

    developMenu->addAction(operationModeAction);    // D: enter Develop (E / G / T leave it)
    developMenu->addSeparator();

    /* Tools that work on the photo. */
    developMenu->addAction(developAutoToneAction);
    developMenu->addAction(developTransformAction);
    developMenu->addAction(developSpotAction);
    developMenu->addAction(developWbSamplerAction);
    developMenu->addAction(colorSamplerAction);
    developMenu->addSeparator();

    /* New Layer has the submenus of the Layers bar's [+]. Mask and Layer are for the ones
       there are, but for New Mask, which shows the key that lists the mask tools. */
    developNewLayerMenu = developMenu->addMenu(tr("New Layer"));
    addNewLayerMenus(developNewLayerMenu);
    connect(developNewLayerMenu, &QMenu::triggered, this, &MW::newLayerFrom);
    developMaskMenu = developMenu->addMenu(tr("Mask"));
    developMaskMenu->addAction(developNewScopeAction);
    developMaskMenu->addAction(developAddToMaskAction);
    developMaskMenu->addSeparator();
    developMaskMenu->addAction(toggleMaskOverlayAction);
    developLayerMenu = developMenu->addMenu(tr("Layer"));
    developLayerMenu->addAction(developCopyToLayerAction);
    developLayerMenu->addAction(developCopyPixelsAction);
    developLayerMenu->addSeparator();
    developLayerMenu->addAction(developMoveLayerAction);
    developLayerMenu->addAction(developEraseLayerAction);
    developLayerMenu->addAction(developCleanEdgeAction);
    developLayerMenu->addSeparator();
    developLayerMenu->addAction(developMoveToLayerAction);
    developLayerMenu->addAction(developMergeLayerAction);
    developLayerMenu->addAction(developBakeLayersAction);
    developMenu->addSeparator();

    /* What the loupe shows; none of it changes the edits. */
    developMenu->addAction(developBeforeAfterAction);
    developMenu->addAction(toggleCameraPreviewAction);
    /* The loupe overlays. Their keys (J, Shift+J) are in the Develop table
       (loadDevelopShortcuts), since they are Develop-only keys, so the key is
       shown in the text rather than bound to the action. Ticked by the toggles. */
    developClipOverlayAction = developMenu->addAction(tr("Show Clipping")
                                                      + developKeyHint("J"));
    developClipOverlayAction->setObjectName("developClipOverlay");
    developClipOverlayAction->setCheckable(true);
    developClipOverlayAction->setToolTip(
        tr("Paint pure black blue and pure white red on the photo. The histogram's "
           "corner lamps light when a channel clips; a click on either toggles this too."));
    connect(developClipOverlayAction, &QAction::triggered, this, &MW::toggleClipOverlay);
    developPeakOverlayAction = developMenu->addAction(tr("Focus Peaking")
                                                      + developKeyHint("Shift+J"));
    developPeakOverlayAction->setObjectName("developPeakOverlay");
    developPeakOverlayAction->setCheckable(true);
    developPeakOverlayAction->setToolTip(
        tr("Paint the sharpest edges of the picture green, to check focus. Most telling "
           "at 1:1."));
    connect(developPeakOverlayAction, &QAction::triggered, this, &MW::togglePeakOverlay);
    developMenu->addAction(developHidePinsAction);
    /* Soft Proof, built as it opens. */
    developSoftProofMenu = developMenu->addMenu(tr("Soft Proof"));
    connect(developSoftProofMenu, &QMenu::aboutToShow, this, &MW::buildDevelopSoftProofMenu);
    /* Scopes submenu: the same actions the strip's header and right-click menus show.
       Ticked to match the strip as it opens (syncDevelopScopesMenu). */
    developScopesMenu = developMenu->addMenu(tr("Scopes"));
    addDevelopScopesItems(developScopesMenu);
    connect(developScopesMenu, &QMenu::aboutToShow, this, &MW::syncDevelopScopesMenu);
    developMenu->addSeparator();

    /* Settings, from photo to photo. */
    developMenu->addAction(developCopySettingsAction);
    developMenu->addAction(developPasteSettingsAction);
    developMenu->addAction(developLastGlobalAction);
    developMenu->addAction(developLastWholeAction);
    developMenu->addAction(developSavePresetAction);
    developMenu->addSeparator();

    developMenu->addAction(exportDevelopedAction);
    /* Export with Preset: the same batch as exportDevelopedAction but with no dialog, one
       item per saved export preset. Rebuilt from the store on every show, the way
       embelExportMenu is rebuilt from the embellish templates -- a preset saved in the
       export dialog appears here without any other plumbing. */
    developExportPresetMenu = developMenu->addMenu(tr("Export with Preset"));
    connect(developExportPresetMenu, &QMenu::aboutToShow,
            this, &MW::buildDevelopExportPresetMenu);
    developMenu->addSeparator();

    /* Occasional, and good outside Develop too. */
    QMenu *previewsMenu = developMenu->addMenu(tr("Winnow Previews"));
    previewsMenu->addAction(buildDevPreviewsAction);
    previewsMenu->addAction(buildEditedDevPreviewsAction);
    previewsMenu->addSeparator();
    previewsMenu->addAction(clearDevPreviewCacheAction);

    /* Grey the mode-local items outside Develop mode: their keys belong to other actions
       there, so an enabled item would advertise a shortcut that does something else. */
    connect(developMenu, &QMenu::aboutToShow, this, &MW::syncDevelopMenuEnabled);
}

void MW::createUtilMenu()
{
/*
    "Tools", formerly "Utilities".  Develop has moved out to the menu bar; what is left
    is the batch and one-off operations.  runDropletAction is deliberately NOT here: it is
    a place keeper with no slot connected (see createFileActions), so a menu item for it
    would do nothing.  It no longer carries a shortcut either, so the menu still accounts
    for every key -- see MW::shortcutCoverage.
*/
    utilMenu = new QMenu(this);

    utilGroupAct = new QAction("Tools", this);
    utilGroupAct->setMenu(utilMenu);

    utilMenu->addAction(embelGroupAct);
    utilMenu->addAction(imageMergeGroupAct);     // Merge: Focus/Mean Stack, HDR, panoramas
    utilMenu->addSeparator();
    utilMenu->addAction(findDuplicatesAction);
    utilMenu->addAction(mediaReadSpeedAction);
    // utilMenu->addAction(reportHueCountAction);
    utilMenu->addSeparator();
    utilKeywordsMenu = utilMenu->addMenu(tr("Keywords"));
    utilKeywordsMenu->addAction(tidyKeywordsAction);
    utilKeywordsMenu->addAction(auditKeywordsAction);
    utilKeywordsMenu->addAction(buildKeywordVocabAction);
    utilKeywordsMenu->addSeparator();
    utilKeywordsMenu->addAction(importLightroomKeywordsAction);
    utilKeywordsMenu->addAction(exportKeywordsAction);
    utilKeywordsMenu->addSeparator();
    utilKeywordsMenu->addAction(helpKeywordListAction);
    utilMenu->addSeparator();
    utilMenu->addAction(manageAppAction);
}

void MW::createViewMenu()
{
/*
    View is now what is shown IN the window -- view mode, slideshow, full screen, the
    overlays, zoom and thumbnail size.  Everything about the window itself (workspaces,
    docks, the status bar) has moved to createWindowMenu.  Before the split this one menu
    carried all of it, some forty five items across five unrelated jobs.
*/
    viewMenu = new QMenu(this);
    viewGroupAct = new QAction("View", this);
    viewGroupAct->setMenu(viewMenu);

    /*  THE THREE SETTINGS, one block each (see "THE UI MODEL" in mainwindow.h): the
        workflow, then the Browse views, then the source. */
    viewMenu->addAction(browseWorkflowAction);
    viewMenu->addAction(operationModeAction);       // D: also in the Develop menu
    viewMenu->addAction(keywordsWorkspaceAction);   // K: the Keywords workflow layout
    if (!hideEmbellish) viewMenu->addAction(embellishWorkspaceAction);
    viewMenu->addAction(slideShowWorkspaceAction);
    viewMenu->addAction(mapWorkspaceAction);
    viewMenu->addSeparator();
    viewMenu->addActions(centralGroupAction->actions());
    viewMenu->addSeparator();
    viewMenu->addAction(showLibrarySourceAction);
    viewMenu->addAction(showFoldersSourceAction);
    viewMenu->addSeparator();
    slideShowMenu = viewMenu->addMenu(tr("Slide Show"));
    slideShowMenu->addAction(slideShowAction);      // S: start / stop
    slideShowMenu->addSeparator();
    slideShowMenu->addAction(slideShowNextAction);
    slideShowMenu->addAction(slideShowPrevRandomAction);
    slideShowMenu->addAction(slideShowPauseAction);
    slideShowMenu->addSeparator();
    slideShowMenu->addAction(slideShowWrapAction);
    slideShowMenu->addAction(slideShowRandomAction);
    slideShowIntervalMenu = slideShowMenu->addMenu(tr("Interval"));
    for (QAction *a : slideShowIntervalActions) slideShowIntervalMenu->addAction(a);
    slideShowMenu->addSeparator();
    slideShowMenu->addAction(slideShowKeysAction);
    /*  Everything below the first separator only means anything while a slideshow is
        running, and their keys belong to other actions when one is not -- so they are
        greyed, the way the Develop menu greys its mode-local items. */
    connect(slideShowMenu, &QMenu::aboutToShow, this, &MW::syncSlideShowMenuEnabled);
    viewMenu->addSeparator();
    viewMenu->addAction(fullScreenAction);
    viewMenu->addAction(escapeFullScreenAction);
    viewMenu->addSeparator();
    viewMenu->addAction(togglePreviewSourceAction);
    viewMenu->addAction(browseCompareAction);
    viewMenu->addAction(toggleCameraPreviewAction);
    viewMenu->addAction(helpPicturesAction);

    viewMenu->addSeparator();
    viewMenu->addAction(ratingBadgeVisibleAction);
    viewMenu->addAction(iconNumberVisibleAction);
    viewMenu->addAction(infoVisibleAction);
    viewMenu->addAction(infoSelectAction);
    /* "\" toggles the image count on the folder rows.  It had a working shortcut and no
       menu item, so it belongs with the other overlay toggles. */
    viewMenu->addAction(showImageCountAction);
    viewMenu->addSeparator();
    zoomSubMenu = viewMenu->addMenu(tr("Zoom"));
    zoomSubMenu->addAction(zoomToAction);
    zoomSubMenu->addAction(zoomInAction);
    zoomSubMenu->addAction(zoomOutAction);
    zoomSubMenu->addAction(zoomToggleAction);
    zoomSubMenu->addAction(limitFit100PctAction);
    zoomSubMenu->addAction(panFocusToggleAction);
    viewThumbsMenu = viewMenu->addMenu(tr("Thumbnails"));
    viewThumbsMenu->addAction(thumbsEnlargeAction);
    viewThumbsMenu->addAction(thumbsShrinkAction);
    viewThumbsMenu->addSeparator();
    viewThumbsMenu->addAction(regenerateThumbsAction);
}

void MW::createWindowMenu()
{
/*
    The Window menu, restored.  windowGroupAct has existed all along but pointed at
    viewMenu and was commented out of the menu bar, so workspaces and the eleven dock
    toggles lived in View.  They are about the window, not the picture.
*/
    windowMenu = new QMenu(this);
    // the Library-only panels say why they are greyed in Folders
    windowMenu->setToolTipsVisible(true);
    windowGroupAct = new QAction("Window", this);
    windowGroupAct->setMenu(windowMenu);

    workspaceMenu = windowMenu->addMenu(tr("&Workspace"));
    /*  The default workspaces first, one submenu to save over each and one to reset
        each.  Reset Layout is not listed and has no shortcut (2026-12-06). */
    saveDefaultMenu = workspaceMenu->addMenu(tr("Modify Default with Current Layout"));
    resetDefaultMenu = workspaceMenu->addMenu(tr("Reset Default"));
    for (int lay : workflowLayoutOrder()) {
        saveDefaultMenu->addAction(saveDefaultActions.at(lay));
        resetDefaultMenu->addAction(resetDefaultActions.at(lay));
    }
    resetDefaultMenu->addAction(revertAllLayoutsAction);
    /*  Rory only: sets the layout every user gets (MW::saveLayoutAsWinnowDefault).
        Hidden otherwise by MW::syncWorkflowWorkspaceMenus. */
    saveWinnowDefaultMenu = workspaceMenu->addMenu(tr("Save as Winnow Default"));
    for (int lay : workflowLayoutOrder())
        saveWinnowDefaultMenu->addAction(saveWinnowDefaultActions.at(lay));
    saveWinnowDefaultMenu->menuAction()->setVisible(G::isRory);
    workspaceMenu->addAction(syncBrowseDevelopAction);
    workspaceMenu->addSeparator();
    workspaceMenu->addAction(previousWorkspaceAction);
    workspaceMenu->addAction(nextWorkspaceAction);
    workspaceMenu->addSeparator();
    workspaceMenu->addAction(newWorkspaceAction);
    workspaceMenu->addAction(manageWorkspaceAction);
    workspaceMenu->addAction(updateCustomWorkspaceAction);
    /*  A greyed item says why, so the menus show tooltips. */
    workspaceMenu->setToolTipsVisible(true);
    saveDefaultMenu->setToolTipsVisible(true);
    resetDefaultMenu->setToolTipsVisible(true);
    saveWinnowDefaultMenu->setToolTipsVisible(true);
    connect(workspaceMenu, &QMenu::aboutToShow, this, &MW::syncWorkflowWorkspaceMenus);

    /*  A title over the custom workspaces: a disabled item rather than addSection,
        whose text the native macOS menu drops.  It and its separator are hidden when
        there are no custom workspaces (MW::syncWorkflowWorkspaceMenus). */
    customWorkspacesSeparator = workspaceMenu->addSeparator();
    customWorkspacesTitleAction = workspaceMenu->addAction(tr("Custom workspaces"));
    customWorkspacesTitleAction->setEnabled(false);
    // add 10 dummy menu items for custom workspaces
    for (int i=0; i<10; i++) {
        workspaceMenu->addAction(workspaceActions.at(i));
    }
    /*  QMenu::triggered fires for every item, but MW::invokeWorkspaceFromAction matches
        on POSITION in workspaceActions, so a layout action (not in that list) is
        ignored there and only runs its own connection. */
    connect(workspaceMenu, SIGNAL(triggered(QAction*)),
            SLOT(invokeWorkspaceFromAction(QAction*)));
    syncWorkflowWorkspaceMenus();
    SyncWorkspaceHistory();

    windowMenu->addAction(restorePreviousWindowAction);
    windowMenu->addAction(resizeWindowExactAction);
    connect(windowMenu, &QMenu::aboutToShow, this, &MW::refreshRestoreWindowAction);

    windowMenu->addSeparator();
    windowMenu->addAction(moduleDockVisibleAction);
    windowMenu->addAction(folderDockVisibleAction);
    windowMenu->addAction(favDockVisibleAction);
    windowMenu->addAction(filterDockVisibleAction);
    /* With the Filter dock there is no Catalog panel to show: the action only enters
       the Library scope, which File > Open Library already does, so it stays off this
       menu. */
    if (!G::useFilterPanel) windowMenu->addAction(catalogDockVisibleAction);
    windowMenu->addAction(keywordsDockVisibleAction);
    windowMenu->addAction(collectionsDockVisibleAction);
    windowMenu->addAction(queriesDockVisibleAction);
    windowMenu->addAction(placesDockVisibleAction);
    windowMenu->addAction(metadataDockVisibleAction);
    windowMenu->addAction(thumbDockVisibleAction);
    if (!hideEmbellish) windowMenu->addAction(embelDockVisibleAction);
    windowMenu->addAction(developDockVisibleAction);
    windowMenu->addAction(historyDockVisibleAction);     // "Recipes Panel"
    windowMenu->addSeparator();
    windowMenu->addAction(toggleTopPanelsAction);
    windowMenu->addAction(toggleBottomPanelsAction);
    windowMenu->addAction(toggleLeftPanelsAction);
    windowMenu->addAction(toggleRightPanelsAction);
    windowMenu->addSeparator();
    //    windowMenu->addAction(windowTitleBarVisibleAction);
    #ifdef Q_OS_WIN
    //windowMenu->addAction(menuBarVisibleAction);
    #endif
    windowMenu->addAction(statusBarVisibleAction);  // crash
}

void MW::createHelpMenu()
{
    helpMenu = new QMenu(this);

    helpGroupAct = new QAction("Help", this);
    helpGroupAct->setMenu(helpMenu);

    helpMenu->addAction(checkForUpdateAction);
    helpMenu->addAction(whatsNewAction);
    helpMenu->addAction(manageModelsAction);
    helpMenu->addSeparator();

    helpMenu->addAction(aboutAction);
    helpMenu->addAction(helpAction);         // "?" -- had a shortcut and no menu item
    helpMenu->addAction(helpWelcomeAction);
    helpMenu->addAction(helpShortcutsAction);
    /*  Topics: every help page, one submenu per Contents group, read from the Contents
        of Docs/winnowhelp.html so a new help page appears here as soon as it is in the
        Contents (Utilities/helpcontents.h). MW::helpTopic opens it. */
    helpTopicsMenu = helpMenu->addMenu(tr("&Topics"));
    {
        const HelpContents::Contents &contents = HelpContents::contentsOf(":/Docs");
        QList<QMenu*> groupMenus;
        for (const QString &group : contents.groups) {
            groupMenus << helpTopicsMenu->addMenu(
                HelpContents::plainText(group).replace("&", "&&"));
        }
        for (const HelpContents::Topic &t : contents.topics) {
            QAction *a = groupMenus.at(t.group)->addAction(
                QString(t.label).replace("&", "&&"));
            const QString name = t.name, label = t.label;
            connect(a, &QAction::triggered, this, [this, name, label]() {
                helpTopic(name, label);
            });
        }
        if (helpTopicsMenu->isEmpty()) {
            QAction *none = helpTopicsMenu->addAction(tr("Help contents not found"));
            none->setEnabled(false);
        }
    }
    helpMenu->addSeparator();
    helpMenu->addAction(reportIssueAction);
    logMenu = helpMenu->addMenu(tr("&Logs"));
    logMenu->setToolTipsVisible(true);
    logMenu->addAction(logActivityAction);
    logMenu->addAction(viewLogAction);
    logMenu->addAction(clearLogAction);
    logMenu->addSeparator();
    logMenu->addAction(viewLogIssuesAction);
    logMenu->addAction(viewSessionIssuesAction);
    logMenu->addSeparator();
    logMenu->addAction(mailLogAction);
    //    helpMenu->addSeparator();
    //    helpMenu->addAction(helpRevealLogFileAction);
    helpMenu->addSeparator();
    helpDiagnosticsMenu = helpMenu->addMenu(tr("&Diagnostics"));
    testMenu = helpDiagnosticsMenu->addMenu(tr("&Tests"));
    testMenu->addAction(traverseFolderStressTestAction);
    testMenu->addAction(bounceFoldersStressTestAction);
    /*  The four developer keys were live shortcuts with no menu item anywhere.  They are
        listed here so the menu accounts for every key, and the submenu hides itself
        outside a Rory build the same way the Workspace > Default branch does (see
        MW::syncDeveloperTestMenu, re-run from MW::rory when the flag is toggled). */
    developerTestMenu = testMenu->addMenu(tr("Developer"));
    developerTestMenuAction = developerTestMenu->menuAction();
    developerTestMenu->addAction(testAction);
    developerTestMenu->addAction(testAction1);
    developerTestMenu->addAction(testNewFileFormatAction);
    developerTestMenu->addAction(roryAction);
    syncDeveloperTestMenu();
    helpDiagnosticsMenu->addAction(diagnosticsAllAction);
    helpDiagnosticsMenu->addAction(diagnosticsCurrentAction);
    helpDiagnosticsMenu->addAction(diagnosticsDevelopAction);
    helpDiagnosticsMenu->addAction(diagnosticsMainAction);
    helpDiagnosticsMenu->addAction(diagnosticsShortcutsAction);
    helpDiagnosticsMenu->addAction(diagnosticsSelectionAction);
    helpDiagnosticsMenu->addAction(diagnosticsWorkspacesAction);
    helpDiagnosticsMenu->addAction(diagnosticsGridViewAction);
    helpDiagnosticsMenu->addAction(diagnosticsFSTreeAction);
    helpDiagnosticsMenu->addAction(diagnosticsThumbViewAction);
    helpDiagnosticsMenu->addAction(diagnosticsImageViewAction);
    helpDiagnosticsMenu->addAction(diagnosticsMetadataAction);
    helpDiagnosticsMenu->addAction(diagnosticsDataModelAction);
    helpDiagnosticsMenu->addAction(diagnosticsDataModelAllRowsAction);
    helpDiagnosticsMenu->addAction(diagnosticsBlankRowsAction);
    helpDiagnosticsMenu->addAction(diagnosticsMetadataCacheAction);
    helpDiagnosticsMenu->addAction(diagnosticsImageCacheAction);
    helpDiagnosticsMenu->addAction(diagnosticsPipelineSyncAction);
    helpDiagnosticsMenu->addAction(diagnosticsMemoryAction);
    helpDiagnosticsMenu->addAction(diagnosticsFiltersAction);
    helpDiagnosticsMenu->addAction(diagnosticsKeywordsAction);
    helpDiagnosticsMenu->addAction(diagnosticsCatalogAction);
    helpDiagnosticsMenu->addAction(diagnosticsEmbellishAction);
    helpDiagnosticsMenu->addAction(diagnosticsColorsAction);
    helpDiagnosticsMenu->addSeparator();
    helpDiagnosticsMenu->addAction(ingestProbeArmAction);
    helpDiagnosticsMenu->addAction(diagnosticsIngestAction);
    helpDiagnosticsMenu->addSeparator();
    helpDiagnosticsMenu->addAction(panelProbeArmAction);
    helpDiagnosticsMenu->addAction(diagnosticsPanelAction);
}

void MW::createMainMenu()
{
    // MAIN MENU
    menuBar()->addAction(fileGroupAct);
    menuBar()->addAction(ingestGroupAct);
    menuBar()->addAction(editGroupAct);
    menuBar()->addAction(goGroupAct);
    menuBar()->addAction(filterGroupAct);
    menuBar()->addAction(sortGroupAct);
    menuBar()->addAction(developGroupAct);
    menuBar()->addAction(utilGroupAct);
    menuBar()->addAction(viewGroupAct);
    menuBar()->addAction(windowGroupAct);
    menuBar()->addAction(helpGroupAct);
    menuBar()->setVisible(true);
}

void MW::createMainContextMenu()
{
    // MAIN CONTEXT MENU
    mainContextActions = new QList<QAction *>;
    mainContextActions->append(fileGroupAct);
    mainContextActions->append(ingestGroupAct);
    mainContextActions->append(editGroupAct);
    mainContextActions->append(goGroupAct);
    mainContextActions->append(filterGroupAct);
    mainContextActions->append(sortGroupAct);
    mainContextActions->append(developGroupAct);
    mainContextActions->append(utilGroupAct);
    mainContextActions->append(viewGroupAct);
    mainContextActions->append(windowGroupAct);
    mainContextActions->append(helpGroupAct);
    // Central Widget mode context menu
    centralWidget->addActions(*mainContextActions);
    centralWidget->setContextMenuPolicy(Qt::ActionsContextMenu);
}

void MW::createFSTreeContextMenu()
{
    // FSTREE CONTEXT MENU
    // Separator Action
    QAction *separatorAction = new QAction(this);
    separatorAction->setSeparator(true);
    QAction *separatorAction1 = new QAction(this);
    separatorAction1->setSeparator(true);
    QAction *separatorAction2 = new QAction(this);
    separatorAction2->setSeparator(true);
    QAction *separatorAction3 = new QAction(this);
    separatorAction3->setSeparator(true);
    QAction *separatorAction4 = new QAction(this);
    separatorAction4->setSeparator(true);
    fsTreeActions = new QList<QAction *>;
    //    QList<QAction *> *fsTreeActions = new QList<QAction *>;
    fsTreeActions->append(refreshFoldersAction);
    // fsTreeActions->append(refreshCurrentAction);
    fsTreeActions->append(collapseFoldersAction);
    fsTreeActions->append(addNetworkDriveAction);
    fsTreeActions->append(removeNetworkDriveAction);
    fsTreeActions->append(separatorAction);
    fsTreeActions->append(ejectActionFromContextMenu);
    // fsTreeActions->append(eraseUsbActionFromContextMenu);
    fsTreeActions->append(separatorAction1);
    //    fsTreeActions->append(showImageCountAction);
    fsTreeActions->append(createFolderFromContextAction);
    fsTreeActions->append(revealFileActionFromContext);
    fsTreeActions->append(copyFolderPathFromContextAction);
    fsTreeActions->append(separatorAction2);
    fsTreeActions->append(deleteFSTreeFolderAction);
    fsTreeActions->append(separatorAction3);
    fsTreeActions->append(pasteFilesAction);
    fsTreeActions->append(separatorAction4);
    fsTreeActions->append(addBookmarkActionFromContext);
    // docking panels context menus
    fsTree->addActions(*fsTreeActions);
    fsTree->setContextMenuPolicy(Qt::ActionsContextMenu);
}

void MW::createBookmarksContextMenu()
{
    // Separator Action
    QAction *separatorAction = new QAction(this);
    separatorAction->setSeparator(true);
    QAction *separatorAction1 = new QAction(this);
    separatorAction1->setSeparator(true);
    QAction *separatorAction2 = new QAction(this);
    separatorAction2->setSeparator(true);
    QList<QAction *> *favActions = new QList<QAction *>;
    favActions->append(refreshBookmarkAction);
    favActions->append(revealFileActionFromContext);
    favActions->append(copyFolderPathFromContextAction);
    favActions->append(separatorAction);
    favActions->append(ejectActionFromContextMenu);
    // favActions->append(eraseUsbActionFromContextMenu);
    favActions->append(separatorAction1);
    favActions->append(pasteFilesAction);
    favActions->append(separatorAction2);
    favActions->append(removeBookmarkAction);

    // docking panels context menus
    bookmarks->addActions(*favActions);
    bookmarks->setContextMenuPolicy(Qt::ActionsContextMenu);
}

void MW::createFiltersContextMenu()
{
    // Separator Action
    QAction *separatorAction = new QAction(this);
    separatorAction->setSeparator(true);
    QAction *separatorAction1 = new QAction(this);
    separatorAction1->setSeparator(true);
    QAction *separatorAction2 = new QAction(this);
    separatorAction2->setSeparator(true);
    filterActions = new QList<QAction *>;
    //    QList<QAction *> *filterActions = new QList<QAction *>;
    // filterActions->append(filterUpdateAction);
    filterActions->append(clearAllFiltersAction);
    filterActions->append(filterInvertAction);
    filterActions->append(tokenTemplateEditorAction);
    filterActions->append(separatorAction);
    filterActions->append(expandAllFiltersAction);
    filterActions->append(collapseAllFiltersAction);
    filterActions->append(expandCheckedFiltersAction);
    filterActions->append(syncFiltersFolderAction);     // Library only
    filterActions->append(separatorAction1);
    filterActions->append(filterSoloAction);
    filterActions->append(filterGroupsAction);
    filterActions->append(separatorAction2);
    QAction *filtersHelpAction = new QAction(tr("Filters help"), this);
    connect(filtersHelpAction, &QAction::triggered, filters, &Filters::howThisWorks);
    filterActions->append(filtersHelpAction);
    // docking panels context menus
    filters->addActions(*filterActions);
    /*  DefaultContextMenu, NOT ActionsContextMenu, so that Filters::contextMenuEvent is
        reached. QWidget::event handles an ActionsContextMenu policy itself and never
        calls contextMenuEvent, which is why the Include/Exclude/Clear menu and the
        Search row's query menu could not appear however they were written. Filters
        builds these same actions into whichever menu it shows -- see
        Filters::addFilterActions. */
    filters->setContextMenuPolicy(Qt::DefaultContextMenu);
}

void MW::createInfoViewContextMenu()
{
    // Separator Action
    QAction *separatorAction = new QAction(this);
    separatorAction->setSeparator(true);
    QAction *separatorAction1 = new QAction(this);
    separatorAction1->setSeparator(true);
    QAction *separatorAction2 = new QAction(this);
    separatorAction2->setSeparator(true);
    QList<QAction *> *metadataActions = new QList<QAction *>;
    //    metadataActions->append(infoView->copyInfoAction);
    metadataActions->append(copyInfoTextToClipboardAction);
    metadataActions->append(separatorAction);
    metadataActions->append(reportMetadataAction);
    metadataActions->append(prefInfoAction);
    //    metadataActions->append(separatorAction1);
    //    metadataActions->append(metadataDockLockAction);
    //    metadataActions->append(metadataFixedSizeAction);
    // docking panels context menus
    if (G::useInfoView) {
        infoView->addActions(*metadataActions);
        infoView->setContextMenuPolicy(Qt::ActionsContextMenu);
    }
}

void MW::createThumbViewContextMenu()
{
    // Separator Action
    QAction *separatorAction = new QAction(this);
    separatorAction->setSeparator(true);
    QAction *separatorAction1 = new QAction(this);
    separatorAction1->setSeparator(true);
    QAction *separatorAction2 = new QAction(this);
    separatorAction2->setSeparator(true);
    QAction *separatorAction3 = new QAction(this);
    separatorAction3->setSeparator(true);
    QAction *separatorAction4 = new QAction(this);
    separatorAction4->setSeparator(true);
    QAction *separatorAction5 = new QAction(this);
    separatorAction5->setSeparator(true);
    QAction *separatorAction6 = new QAction(this);
    separatorAction6->setSeparator(true);
    QAction *separatorAction7 = new QAction(this);
    separatorAction7->setSeparator(true);
    QAction *separatorAction8 = new QAction(this);
    separatorAction8->setSeparator(true);
    QAction *separatorAction9 = new QAction(this);
    separatorAction9->setSeparator(true);
    QAction *separatorAction0 = new QAction(this);
    separatorAction0->setSeparator(true);
    QAction *separatorActionA = new QAction(this);
    separatorActionA->setSeparator(true);
    QAction *separatorCollections = new QAction(this);
    separatorCollections->setSeparator(true);

    QAction *openWithGroupAct = new QAction(tr("Open with..."), this);
    openWithGroupAct->setMenu(openWithMenu);
    QAction *embelExportGroupAct = new QAction(tr("Embellish export..."), this);
    embelExportGroupAct->setMenu(embelExportMenu);
    QAction *ratingGroupAct = new QAction(tr("Set Rating..."), this);
    ratingGroupAct->setMenu(ratingsMenu);
    QAction *labelGroupAct = new QAction(tr("Set Color Label..."), this);
    labelGroupAct->setMenu(labelsMenu);

    QList<QAction *> *thumbViewActions = new QList<QAction *>;
    //    thumbViewActions->append(pickMouseOverAction);
    thumbViewActions->append(pickAction);
    thumbViewActions->append(rejectAction);
    thumbViewActions->append(pickUnlessRejectedAction);
    thumbViewActions->append(rejectUnpickedClearPicksAction);

    thumbViewActions->append(separatorAction3);
    thumbViewActions->append(selectAllAction);
    thumbViewActions->append(invertSelectionAction);
    /* Shown only when a selected image is in a burst (updateSelectBurstAction). */
    thumbViewActions->append(selectBurstContextAction);
    thumbViewActions->append(scanSelectionAction);

    thumbViewActions->append(separatorAction);
    thumbViewActions->append(ratingGroupAct);
    thumbViewActions->append(labelGroupAct);
    /* Shown only when a selected image is a Library duplicate (updateDuplicateOkAction). */
    thumbViewActions->append(duplicateOkContextAction);
    thumbViewActions->append(showDuplicateTwinsContextAction);

    /* COLLECTIONS, a section of their own. Lightroom's B is disabled with the reason in
       Folders; Remove shows only while a collection is checked
       (updateTargetCollectionActions). */
    thumbViewActions->append(separatorCollections);
    thumbViewActions->append(addToTargetCollectionAction);
    thumbViewActions->append(removeFromCollectionAction);

    thumbViewActions->append(separatorAction1);
    thumbViewActions->append(revealFileAction);
    thumbViewActions->append(syncFiltersFolderAction);
    thumbViewActions->append(openWithGroupAct);
    thumbViewActions->append(imageMergeContextAct); // Merge (Focus Stack runs directly)

    thumbViewActions->append(separatorAction2);
    thumbViewActions->append(ratingBadgeVisibleAction);
    thumbViewActions->append(iconNumberVisibleAction);

    thumbViewActions->append(separatorAction4);
    thumbViewActions->append(thumbsEnlargeAction);
    thumbViewActions->append(thumbsShrinkAction);
    thumbViewActions->append(regenerateThumbsAction);
    thumbViewActions->append(buildFilteredEditedDevPreviewsAction);

    thumbViewActions->append(separatorAction5);
    thumbViewActions->append(rotateRightAction);
    thumbViewActions->append(rotateLeftAction);

    thumbViewActions->append(separatorAction6);
    thumbViewActions->append(sortReverseAction);
    if (versionsMenu) {
        versionsGroupAct = new QAction(tr("Versions"), this);
        versionsGroupAct->setMenu(versionsMenu);
        thumbViewActions->append(versionsGroupAct);
    }
    if (stackMenu) {
        stackGroupAct = new QAction(tr("Stack"), this);
        stackGroupAct->setMenu(stackMenu);
        thumbViewActions->append(stackGroupAct);
    }

    thumbViewActions->append(separatorAction7);
    #if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    thumbViewActions->append(shareFilesAction);
    #endif
    thumbViewActions->append(copyFilesAction);
    thumbViewActions->append(copyImageAction);
    thumbViewActions->append(copyImagePathFromContextAction);

    thumbViewActions->append(separatorAction9);
    thumbViewActions->append(saveAsFileAction);
    thumbViewActions->append(exportDevelopedAction);
    thumbViewActions->append(embelExportGroupAct);

    thumbViewActions->append(separatorAction8);
    thumbViewActions->append(renameAction);
    thumbViewActions->append(deleteImagesAction);

    QAction *separatorActionB = new QAction(this);
    separatorActionB->setSeparator(true);
    thumbViewActions->append(separatorActionB);
    thumbViewActions->append(helpThumbnailSchematicAction);
    // thumbViewActions->append(separatorAction7);
    // thumbViewActions->append(diagnosticsSelectionAction);
    // thumbViewActions->append(diagnosticsCurrentAction);
    // thumbViewActions->append(diagnosticsMetadataAction);
    // thumbViewActions->append(diagnosticsDataModelAction);
    // thumbViewActions->append(diagnosticsMetadataCacheAction);
    // thumbViewActions->append(diagnosticsImageCacheAction);
    // thumbViewActions->append(diagnosticsMemoryAction);
    // thumbViewActions->append(separatorAction0);
    // thumbViewActions->append(diagnosticsSessionIssuesAction);
    // thumbViewActions->append(showLogAction);

    // docking panels context menus
    thumbView->addActions(*thumbViewActions);
    thumbView->setContextMenuPolicy(Qt::ActionsContextMenu);
}

void MW::createFocusStackMenu()
{
    focusStackMenu = new QMenu(this);
    focusStackGroupAct = new QAction("Focus Stack", this);
    focusStackGroupAct->setMenu(focusStackMenu);
    focusStackMenu->addAction(focusStackAction);
    focusStackMenu->addAction(copyFocusStackWinnetPathAction);
}

void MW::createImageMergeMenu()
{
    imageMergeMenu = new QMenu(this);
    imageMergeMenu->setToolTipsVisible(true);     // the disabled items' reason
    /* "Merge": every tool that makes one image of several -- the focus stack (its own
       submenu, created first by createFocusStackMenu) and the mean stack, then HDR and
       the panoramas. Under Tools and in the thumbnail right-click menu. */
    imageMergeGroupAct = new QAction(tr("Merge"), this);
    imageMergeGroupAct->setMenu(imageMergeMenu);
    imageMergeMenu->addAction(focusStackGroupAct);
    imageMergeMenu->addAction(meanStackAction);
    imageMergeMenu->addSeparator();
    imageMergeMenu->addAction(hdrMergeAction);
    imageMergeMenu->addAction(panoMergeAction);
    imageMergeMenu->addAction(hdrPanoMergeAction);

    /* The thumbnail right-click Merge: the same tools, except Focus Stack is one item
       that runs the stack (Run and Copy winnet path stay under Tools > Merge > Focus
       Stack). The whole entry is disabled, with the reason as its tooltip, unless two or
       more images are selected (enableSelectionDependentMenus). */
    imageMergeContextMenu = new QMenu(this);
    imageMergeContextMenu->setToolTipsVisible(true);
    imageMergeContextAct = new QAction(tr("Merge"), this);
    imageMergeContextAct->setMenu(imageMergeContextMenu);
    imageMergeContextMenu->addAction(focusStackContextAction);
    imageMergeContextMenu->addAction(meanStackAction);
    imageMergeContextMenu->addSeparator();
    imageMergeContextMenu->addAction(hdrMergeAction);
    imageMergeContextMenu->addAction(panoMergeAction);
    imageMergeContextMenu->addAction(hdrPanoMergeAction);
}

void MW::createEmbellishMenu()
{
    embelMenu = new QMenu(this);
    //    /*
    embelMenu->setIcon(QIcon(":/images/icon16/lightning.png"));
    //*/
    embelGroupAct = new QAction("Embellish", this);
    // embelGroupAct->setMenu(utilMenu);
    embelGroupAct->setMenu(embelMenu);
    embelExportMenu = embelMenu->addMenu(tr("Export embellished images..."));
    embelExportMenu->addActions(embelExportGroupAction->actions());
    embelMenu->addSeparator();
    embelMenu->addAction(embelNewTemplateAction);
    embelMenu->addAction(embelReadTemplateAction);
    embelMenu->addAction(embelSaveTemplateAction);
    embelMenu->addSeparator();
    embelMenu->addAction(embelManageTilesAction);
    embelMenu->addAction(embelManageGraphicsAction);
    embelMenu->addSeparator();
    embelMenu->addAction(embelRevealWinnetsAction);
    connect(embelExportMenu, &QMenu::triggered, this, &MW::exportEmbelFromAction);
    //connect(embelMenu, &QMenu::triggered, embelProperties, &EmbelProperties::invokeFromAction);
}

void MW::addMenuSeparator(QWidget *widget)
{
    QAction *separator = new QAction(this);
    separator->setSeparator(true);
    widget->addAction(separator);
}

void MW::renameEjectUsbMenu(QString path)
{
    /* Normalize to the drive root so the eject action is enabled for any folder on
       a removable card, not only when the moused-over item is the volume root. */
    QString rootPath = QStorageInfo(path).rootPath();
    QString drive = "";
    QString text;
    bool enabled;
    if (UsbUtil::isEjectable(rootPath)) {
        enabled = true;
        drive = Utilities::getDriveName(rootPath);
        drive = Utilities::enquote(drive);
        text = "Eject " + drive;
    }
    else {
        enabled = false;
        text = "Eject";
    }
    ejectActionFromContextMenu->setEnabled(enabled);
    ejectActionFromContextMenu->setText(text);
}

void MW::renameAddBookmarkAction(QString folderName)
{
    addBookmarkActionFromContext->setText("Add Bookmark " +  Utilities::enquote(folderName));
}

void MW::renameRemoveBookmarkAction(QString folderName)
{
    removeBookmarkAction->setText("Remove Bookmark " +  Utilities::enquote(folderName));
}

void MW::renamePasteFilesAction(QString folderName)
{
    if (QGuiApplication::clipboard()->mimeData()->hasUrls()) {
        QString txt = "Paste file(s) into " + Utilities::enquote(folderName);
        pasteFilesAction->setText(txt);
    }
    else {
        pasteFilesAction->setText("Paste files");
    }
    pasteFilesAction->setEnabled(Utilities::clipboardHasUrls());
}

void MW::renameCopyFolderPathAction(QString folderName)
{
    QString txt = "Copy path for folder " + Utilities::enquote(folderName) ;
    copyFolderPathFromContextAction->setText(txt);
}

void MW::renameRevealFileAction(QString folderName)
{
    QString app;
    #ifdef Q_OS_WIN
    app = "Explorer";
    #endif
    #ifdef Q_OS_MAC
    app = "Finder";
    #endif
    #ifdef Q_OS_LINUX
    app = "File Manager";
    #endif
    QString txt = "Reveal in " + app + " folder " + Utilities::enquote(folderName) ;
    revealFileActionFromContext->setText(txt);
}

void MW::renameCreateFolderAction(QString folderName)
{
    QString txt = "Create folder in " + Utilities::enquote(folderName);
    createFolderFromContextAction->setText(txt);
}

void MW::renameDeleteFolderAction(QString folderName)
{
    QString whatever;
    #ifdef Q_OS_WIN
    whatever = "Recycle Bin";
    #endif
    #ifndef Q_OS_WIN
    whatever = "Trash";
    #endif
    QString txt = "Move to " + whatever + ": folder " + Utilities::enquote(folderName);
    deleteFSTreeFolderAction->setText(txt);
}

void MW::renameEraseMemCardFromContextMenu(QString path)
{
    QString drive = "";
    QString text = "Erase all images on Memory Card ";
    bool enabled;
    if (UsbUtil::isMemCardWithDCIM(path)) {
        //qDebug() << "MW::renameEjectUsbMenu  enable";
        enabled = true;
        drive = Utilities::getDriveName(path);
        drive = Utilities::enquote(drive);
        text += drive;
    }
    else {
        enabled = false;
    }
    //qDebug() << "MW::renameEjectUsbMenu" << path << drive;
    eraseUsbActionFromContextMenu->setEnabled(enabled);
    eraseUsbActionFromContextMenu->setText(text);
}

bool MW::isPreviewCacheFolderLoaded() const
{
/*
    Winnow's develop preview cache is a folder of JPEGs, so nothing stops the user
    browsing to it -- but its files are renders the cache owns, named by an id only its
    index can attribute to an image, and it deletes anything its index does not name.
    Every write is therefore refused (FileOps, the sidecar writers, Develop). This reports
    whether the current load is that folder, so the actions are GREYED with a reason
    rather than firing into a silent refusal.
*/
    /*  Cached per folder list: it is asked on every selection (menu gating), and even
        resolved once, cleaning 8,400 catalog folder paths was ~4 ms of each keypress. */
    if (dm->folderListGen != previewCacheLoadedGen) {
        previewCacheLoadedAnswer =
            DevPreviewCache::instance().containsCachePath(dm->folderList);
        previewCacheLoadedGen = dm->folderListGen;
    }
    return previewCacheLoadedAnswer;
}

void MW::enableSelectionDependentMenus()
{
/*
    rgh check if still working
*/
    if (G::isLogger) G::log("MW::enableSelectionDependentMenus");

    bool dmHasRows = dm->rowCount() > 0;
    const int selCount = sel->count();
    bool hasSelection = selCount > 0;

    /* PROBE copy-path (temporary): a non-null activePopupWidget means this ran while a
       context menu was open, which re-gates (and greys) the open menu's actions. */
    if (G::isCopyPathProbe) {
        qDebug().noquote()
            << "COPYPATH enableSelectionDependentMenus"
            << "rowCount =" << dm->rowCount()
            << "dmHasRows =" << dmHasRows
            << "activePopupWidget ="
            << (QApplication::activePopupWidget()
                ? QApplication::activePopupWidget()->metaObject()->className()
                : "null")
            << "copyPathEnabled =" << copyFolderPathFromContextAction->isEnabled();
    }

    bool has2Selected = selCount >= 2;
    bool isUpDown = gridView->isVisible() || tableView->isVisible();

    /* Reason phrases stored on each action as the "disabledReason" dynamic property when it
       is gated, so MW::actionDisabledReason() can report why a disabled shortcut did nothing
       without duplicating the conditions here.  See "Disabled Shortcut Feedback" in
       notes/Documentation.txt. */
    const QString needFolder    = "no folder is loaded";
    const QString needSel       = "select an image first";
    const QString need2Sel      = "select at least two images";
    const QString needGridTable = "switch to Grid or Table view";
    const QString needClipboard = "copy files to the clipboard first";
    /* The develop preview cache is browsable but read-only: everything that writes an
       image, a sidecar or the folder itself is greyed while it is loaded. */
    const bool isCacheFolder = isPreviewCacheFolderLoaded();
    bool canWrite = dmHasRows && !isCacheFolder;
    QString needWritable = isCacheFolder
        ? DevPreviewCache::readOnlyReason() : needFolder;

    /*  NOTHING SELECTED CAN BE WRITTEN when every selected image is on a drive that is
        not plugged in, or gone (Catalog::Availability). The edits are gated then, so a
        rating key or D does nothing AND says why (Disabled Shortcut Feedback). A MIXED
        selection is left enabled: each edit skips the images it cannot reach and says
        how many (MW::isFileReachable). Develop follows the CURRENT image, because it
        edits that one. Read from the model's column -- no stat -- since this runs on
        every selection change. */
    /*  IN THE CLOUD (a placeholder, Utilities/cloudroots.h) is away for EDITS -- they
        would write to a file whose bytes are not here -- but not for Develop, which
        downloads the current image on the way in (File/clouddownload.h). */
    const QString needDrive = "the image is offline or missing -- connect its drive";
    const QString needDownload = "the image is in the cloud and not downloaded -- "
                                 "open it to download it";
    /*  RATINGS AND LABELS write only the sidecar, so an In cloud row whose metadata
        was read (from the index) can take them (MW::isSidecarWritable, which also checks
        the sidecar itself at the write). Rotation and the rest still need the file. */
    bool selAllAway = hasSelection;
    bool selAllCloud = hasSelection;
    bool selNoSidecarEdit = hasSelection;
    for (const QModelIndex &i : RowSelection::Rows(dm->selectionModel)) {
        const int a = dm->sf->index(i.row(), G::AvailabilityColumn).data().toInt();
        if (a == int(Catalog::Availability::Present)) {
            selAllAway = false; selAllCloud = false; selNoSidecarEdit = false; break;
        }
        if (a != int(Catalog::Availability::InCloud)) selAllCloud = false;
        else if (dm->sf->index(i.row(), G::MetadataStatusColumn).data().toInt()
                 == G::MetaLoaded) selNoSidecarEdit = false;
    }
    const int currentAvail = (dm->currentSfRow >= 0 && dm->currentSfRow < dm->sf->rowCount())
        ? dm->sf->index(dm->currentSfRow, G::AvailabilityColumn).data().toInt()
        : int(Catalog::Availability::Present);
    const bool currentAway = currentAvail != int(Catalog::Availability::Present)
                             && currentAvail != int(Catalog::Availability::InCloud);

    /* gate() sets the enabled state and records why it would be disabled. */
    /* The reason first: setEnabled emits QAction::changed, and the workflow switcher's
       buttons read the reason from that signal (see createActions). */
    auto gate = [](QAction *a, bool enabled, const QString &reason) {
        a->setProperty("disabledReason", reason);
        a->setEnabled(enabled);
    };

    /* Disabling a QMenu greys its entry in the menu bar but does NOT disable the
       window-level keyboard shortcuts of its child actions (each child is addAction'd
       to MW, e.g. rate "1", label "6", filter "Shift+6").  So the children must be
       disabled individually, otherwise their shortcuts still fire with no folder loaded. */
    auto setMenuEnabled = [&gate](QMenu *menu, bool enabled, const QString &reason) {
        menu->setEnabled(enabled);
        for (QAction *a : menu->actions())
            if (!a->isSeparator()) gate(a, enabled, reason);
    };

    // File menu
    // refreshCurrentAction->setEnabled(dmHasRows);

    /* Open With submenu: "Manage External Applications" stays available so the user can
       configure apps at any time; the per-app actions require at least one selected image. */
    openWithMenu->setEnabled(true);
    for (QAction *a : openWithMenu->actions()) {
        if (a == manageAppAction || a->isSeparator()) continue;
        gate(a, hasSelection, needSel);
    }

    /* ingest, nextPick, prevPick: enabled only when at least one image is picked. A
       selection change cannot change picks or the filter, so the visible-pick walk is
       skipped (see updatePickDependentActions). */
    updatePickDependentActions(false);
    gate(revealFileAction, dmHasRows, needFolder);
    gate(reportMetadataAction, dmHasRows, needFolder);
    gate(copyImagePathFromContextAction, dmHasRows, needFolder);

    /* revealFileActionFromContext and copyFolderPathFromContextAction are deliberately NOT
       gated here.  They act on the right-clicked folder (MW::mouseOverFolderPath), which is
       knowable with no folder loaded, so dmHasRows is the wrong condition.  Their enabled
       state is owned solely by the QEvent::ContextMenu branch of MW::eventFilter, which
       enables them when the click hit a folder and disables them when it did not -- the same
       treatment as the other folder-context actions (delete folder, eject, add bookmark).
       Gating them here also greyed them mid-menu: QMenu::exec runs a nested event loop, so a
       folder load landing while the context menu is open re-ran this function and disabled
       the item the user was about to click. */
    gate(renameAction, canWrite, needWritable);
    gate(saveAsFileAction, dmHasRows, needFolder);

    //Edit menu
    gate(selectAllAction, dmHasRows, needFolder);
    gate(invertSelectionAction, dmHasRows, needFolder);
    gate(shareFilesAction, dmHasRows, needFolder);
    gate(copyFilesAction, dmHasRows, needFolder);
    gate(copyImageAction, dmHasRows, needFolder);
    gate(pasteFilesAction, Utilities::clipboardHasUrls() && !isCacheFolder,
         isCacheFolder ? needWritable : needClipboard);

    gate(deleteImagesAction, canWrite, needWritable);
    gate(deleteRejectedAction, canWrite, needWritable);
    gate(pickAction, dmHasRows, needFolder);
    gate(pickMouseOverAction, dmHasRows, needFolder);
    gate(rejectAction, dmHasRows, needFolder);
    gate(pickUnlessRejectedAction, dmHasRows, needFolder);
    gate(tokenTemplateEditorAction, dmHasRows, needFolder);
    /* Develop writes the recipe to the image's sidecar, so it is refused in the cache
       folder like every other write. Gating the action greys the Develop menu item AND
       makes D inert, with the reason reaching the user through the Disabled Shortcut
       Feedback path. */
    /*  An offline current image cannot be developed (no raw to decode, no sidecar to
        write), but LEAVING Develop must always work: the gate applies only on the way
        in. */
    const bool isDevelopNow = G::operationMode == G::OperationMode::Develop;
    const bool developOk = !isCacheFolder && (isDevelopNow || !currentAway);
    const QString developWhy = isCacheFolder ? needWritable : needDrive;
    if (operationModeAction) gate(operationModeAction, developOk, developWhy);

    const bool canWriteSidecar = canWrite && !selNoSidecarEdit;
    const QString needSidecar = canWrite
        ? (selAllCloud ? QString("the image is in the cloud and its metadata has not "
                                 "been read -- open it to download it")
                       : needDrive)
        : needWritable;
    if (canWrite && selAllAway) {
        canWrite = false;
        needWritable = selAllCloud ? needDownload : needDrive;
    }
    setMenuEnabled(ratingsMenu, canWriteSidecar, needSidecar);
    setMenuEnabled(labelsMenu, canWriteSidecar, needSidecar);
    gate(rotateRightAction, canWrite, needWritable);
    gate(rotateLeftAction, canWrite, needWritable);
    /* Utilities children (mediaReadSpeed, findDuplicates) operate on the loaded images;
       meanStack and focusStack need at least two selected images to stack.  Gated
       individually rather than via setMenuEnabled: the Utilities menu also carries the
       Develop and Embellish submenus, which are not folder dependent. */
    gate(mediaReadSpeedAction, dmHasRows, needFolder);
    gate(findDuplicatesAction, dmHasRows, needFolder);
    gate(meanStackAction, has2Selected, need2Sel);
    gate(focusStackAction, has2Selected, need2Sel);
    gate(focusStackContextAction, has2Selected, need2Sel);
    /* The thumbnail right-click Merge entry: the reason shows as its tooltip (IconView
       turns on tooltips for its context menu). */
    gate(imageMergeContextAct, has2Selected, need2Sel);
    imageMergeContextAct->setToolTip(has2Selected
        ? QString() : tr("Merge needs at least two selected images"));
    {
        const bool merging = mergeRunning();
        gate(hdrMergeAction, has2Selected && !merging,
             merging ? QString("a merge is running") : need2Sel);
        gate(panoMergeAction, has2Selected && !merging,
             merging ? QString("a merge is running") : need2Sel);
    }

    // Go menu
    /* The Go menu itself stays enabled: "Go to Folder..." is a way IN to a folder, so it
       must be reachable with nothing loaded.  Every other child is gated individually
       below (disabling the QMenu would grey the menu bar entry but leave the children's
       window-level shortcuts live -- see setMenuEnabled above). */
    goMenu->setEnabled(true);
    /* gotoFolderAction is deliberately never gated - it is always available. */

    /* Horizontal / home / end / page navigation works in any view */
    gate(jumpAction, dmHasRows, needFolder);
    gate(keyRightAction, dmHasRows, needFolder);
    gate(keyLeftAction, dmHasRows, needFolder);
    gate(keyHomeAction, dmHasRows, needFolder);
    gate(keyEndAction, dmHasRows, needFolder);
    gate(keyPageUpAction, dmHasRows, needFolder);
    gate(keyPageDownAction, dmHasRows, needFolder);
    gate(keyRightAddToSelectionAction, dmHasRows, needFolder);
    gate(keyLeftAddToSelectionAction, dmHasRows, needFolder);
    gate(keyHomeAddToSelectionAction, dmHasRows, needFolder);
    gate(keyEndAddToSelectionAction, dmHasRows, needFolder);
    gate(keyPageUpAddToSelectionAction, dmHasRows, needFolder);
    gate(keyPageDownAddToSelectionAction, dmHasRows, needFolder);

    /* Up/down navigation only meaningful in grid or table view */
    gate(keyUpAction, isUpDown, needGridTable);
    gate(keyDownAction, isUpDown, needGridTable);
    gate(keyUpAddToSelectionAction, isUpDown, needGridTable);
    gate(keyDownAddToSelectionAction, isUpDown, needGridTable);

    /* Scrolling the current view */
    gate(keyScrollLeftAction, dmHasRows, needFolder);
    gate(keyScrollRightAction, dmHasRows, needFolder);
    gate(keyScrollHomeAction, dmHasRows, needFolder);
    gate(keyScrollEndAction, dmHasRows, needFolder);
    gate(keyScrollPageUpAction, dmHasRows, needFolder);
    gate(keyScrollPageDownAction, dmHasRows, needFolder);
    gate(keyScrollCurrentAction, dmHasRows, needFolder);
    gate(keyScrollUpAction, isUpDown, needGridTable);
    gate(keyScrollDownAction, isUpDown, needGridTable);

    /* nextPick / prevPick handled by updatePickDependentActions() above */

    gate(randomImageAction, dmHasRows, needFolder);

    // Filter menu
    setMenuEnabled(filterMenu, dmHasRows, needFolder);

    // Sort menu
    setMenuEnabled(sortMenu, dmHasRows, needFolder);

//    // Embellish menu
    //embelExportMenu->setEnabled(enable);
    const bool embelBusy = embelExporter || embellishExporting;
    setMenuEnabled(embelExportMenu, dmHasRows && !embelBusy,
                   embelBusy ? "an Embellish export is running" : needFolder);
    gate(embelNewTemplateAction, dmHasRows, needFolder);
    gate(embelReadTemplateAction, dmHasRows, needFolder);
    gate(embelSaveTemplateAction, dmHasRows, needFolder);

    // View menu
    /* Compare needs at least two selected images.  Loupe (E), Grid (G) and Table (T)
       stay ENABLED in Develop: they are the way back out of it, switching to Preview and
       showing that view. Only Compare is disabled (which also disables its C shortcut)
       until the user returns to Preview.

       E / G / T are NOT gated on a loaded folder, unlike the rest of this function.  They
       are the Source WORKSPACE keys as well as view keys (see asLoupeAction), and D
       enters the Develop layout with no folder loaded, so gating them on dmHasRows left
       the user stuck in the Develop layout with no way back.  With nothing to show the
       view functions reinstate the central message (MW::showCentralMessageIfNoImages). */
    const bool inDevelop = G::operationMode == G::OperationMode::Develop;
    const QString needPreview = "not available in Develop mode";
    gate(asLoupeAction, true, "");
    gate(asGridAction, true, "");
    gate(asTableAction, true, "");
    gate(asCompareAction, has2Selected && !inDevelop, inDevelop ? needPreview : need2Sel);
    gate(copyInfoTextToClipboardAction, dmHasRows, needFolder);

    gate(slideShowAction, dmHasRows, needFolder);
    gate(slideShowWorkspaceAction, dmHasRows, needFolder);   // it starts the show too
    gate(zoomToAction, dmHasRows, needFolder);
    gate(zoomInAction, dmHasRows, needFolder);
    gate(zoomOutAction, dmHasRows, needFolder);
    gate(zoomToggleAction, dmHasRows, needFolder);
    gate(thumbsEnlargeAction, dmHasRows, needFolder);
    gate(thumbsShrinkAction, dmHasRows, needFolder);

    // Help menu
    // helpDiagnosticsMenu->setEnabled(dmHasRows);
    // diagnosticsAllAction->setEnabled(dmHasRows);
    // diagnosticsCurrentAction->setEnabled(dmHasRows);
    // diagnosticsMainAction->setEnabled(dmHasRows);
    // diagnosticsGridViewAction->setEnabled(dmHasRows);
    // diagnosticsThumbViewAction->setEnabled(dmHasRows);
    // diagnosticsImageViewAction->setEnabled(dmHasRows);
    // diagnosticsMetadataAction->setEnabled(dmHasRows);
    // diagnosticsDataModelAction->setEnabled(dmHasRows);
    // diagnosticsMetadataCacheAction->setEnabled(dmHasRows);
    // diagnosticsImageCacheAction->setEnabled(dmHasRows);
    diagnosticsEmbellishAction->setEnabled(dmHasRows);

    /* Depends on WHICH images are selected, not just how many (mwduplicates.cpp). */
    updateDuplicateOkAction();
    updateSelectBurstAction();          // the same (mwbursts.cpp)

    /* Mode switches and image changes land here; in Develop, Undo follows the current
       image's History. */
    refreshUndoActions();
}

void MW::loadShortcuts(bool defaultShortcuts)
{
    if (G::isLogger) G::log("MW::loadShortcuts");

    QList<QKeySequence> shortcuts;
    QString actionText;

    // Add customizable key shortcut actions
    actionKeys[fullScreenAction->objectName()] = fullScreenAction;
    actionKeys[escapeFullScreenAction->objectName()] = escapeFullScreenAction;
    actionKeys[prefAction->objectName()] = prefAction;
    actionKeys[exitAction->objectName()] = exitAction;
    actionKeys[thumbsEnlargeAction->objectName()] = thumbsEnlargeAction;
    actionKeys[thumbsShrinkAction->objectName()] = thumbsShrinkAction;
    //    actionKeys[cutAction->objectName()] = cutAction;
    //    actionKeys[copyAction->objectName()] = copyAction;
//    actionKeys[keyRightAction->objectName()] = keyRightAction;
//    actionKeys[keyLeftAction->objectName()] = keyLeftAction;
//    actionKeys[keyDownAction->objectName()] = keyDownAction;
//    actionKeys[keyUpAction->objectName()] = keyUpAction;
    //    actionKeys[keepTransformAct->objectName()] = keepTransformAct;
    //    actionKeys[keepZoomAct->objectName()] = keepZoomAct;
    //    actionKeys[copyImageAction->objectName()] = copyImageAction;
    //    actionKeys[pasteImageAction->objectName()] = pasteImageAction;
    //    actionKeys[refreshAction->objectName()] = refreshAction;
    //    actionKeys[pasteAction->objectName()] = pasteAction;
    actionKeys[pickAction->objectName()] = pickAction;
    actionKeys[filterPickAction->objectName()] = filterPickAction;
    actionKeys[ingestAction->objectName()] = ingestAction;
    actionKeys[renameAction->objectName()] = renameAction;
    actionKeys[reportMetadataAction->objectName()] = reportMetadataAction;
    actionKeys[slideShowAction->objectName()] = slideShowAction;
    actionKeys[showLibrarySourceAction->objectName()] = showLibrarySourceAction;
    actionKeys[showFoldersSourceAction->objectName()] = showFoldersSourceAction;
//    actionKeys[keyHomeAction->objectName()] = keyHomeAction;
//    actionKeys[keyEndAction->objectName()] = keyEndAction;
    actionKeys[randomImageAction->objectName()] = randomImageAction;
    actionKeys[openAction->objectName()] = openAction;
    actionKeys[zoomOutAction->objectName()] = zoomOutAction;
    actionKeys[zoomInAction->objectName()] = zoomInAction;
    actionKeys[zoomToggleAction->objectName()] = zoomToggleAction;
    actionKeys[rotateLeftAction->objectName()] = rotateLeftAction;
    actionKeys[rotateRightAction->objectName()] = rotateRightAction;
       // actionKeys[moveRightAct->objectName()] = moveRightAct;
    //    actionKeys[moveLeftAct->objectName()] = moveLeftAct;
    //    actionKeys[copyToAction->objectName()] = copyToAction;
    //    actionKeys[moveToAction->objectName()] = moveToAction;
    //    actionKeys[keepTransformAct->objectName()] = keepTransformAct;
    actionKeys[ratingBadgeVisibleAction->objectName()] = ratingBadgeVisibleAction;
    actionKeys[iconNumberVisibleAction->objectName()] = iconNumberVisibleAction;
    actionKeys[infoVisibleAction->objectName()] = infoVisibleAction;
    //    actionKeys[toggleAllDocksAct->objectName()] = toggleAllDocksAct;
    actionKeys[folderDockVisibleAction->objectName()] = folderDockVisibleAction;
    actionKeys[favDockVisibleAction->objectName()] = favDockVisibleAction;
    actionKeys[filterDockVisibleAction->objectName()] = filterDockVisibleAction;
    actionKeys[catalogDockVisibleAction->objectName()] = catalogDockVisibleAction;
    actionKeys[keywordsDockVisibleAction->objectName()] = keywordsDockVisibleAction;
    actionKeys[collectionsDockVisibleAction->objectName()] = collectionsDockVisibleAction;
    actionKeys[queriesDockVisibleAction->objectName()] = queriesDockVisibleAction;
    actionKeys[placesDockVisibleAction->objectName()] = placesDockVisibleAction;
    actionKeys[moduleDockVisibleAction->objectName()] = moduleDockVisibleAction;
    actionKeys[openCatalogAction->objectName()] = openCatalogAction;
    actionKeys[manageCatalogAction->objectName()] = manageCatalogAction;
    actionKeys[metadataDockVisibleAction->objectName()] = metadataDockVisibleAction;
    actionKeys[thumbDockVisibleAction->objectName()] = thumbDockVisibleAction;
    //    actionKeys[windowTitleBarVisibleAction->objectName()] = windowTitleBarVisibleAction;
    //actionKeys[menuBarVisibleAction->objectName()] = menuBarVisibleAction;
    actionKeys[statusBarVisibleAction->objectName()] = statusBarVisibleAction;
    actionKeys[toggleTopPanelsAction->objectName()] = toggleTopPanelsAction;
    actionKeys[toggleBottomPanelsAction->objectName()] = toggleBottomPanelsAction;
    actionKeys[toggleLeftPanelsAction->objectName()] = toggleLeftPanelsAction;
    actionKeys[toggleRightPanelsAction->objectName()] = toggleRightPanelsAction;
    //    actionKeys[toggleIconsListAction->objectName()] = toggleIconsListAction;
    //    actionKeys[allDocksLockAction->objectName()] = allDocksLockAction;

    settings->beginGroup("Shortcuts");
    QStringList groupKeys = settings->childKeys();

    if (groupKeys.size() && !defaultShortcuts)
    {
        if (groupKeys.contains(exitAction->text())) //rgh find a better way
        {
            QMapIterator<QString, QAction *> key(actionKeys);
            while (key.hasNext()) {
                key.next();
                if (groupKeys.contains(key.value()->text()))
                {
                    key.value()->setShortcut(settings->value(key.value()->text()).toString());
                    settings->remove(key.value()->text());
                    settings->setValue(key.key(), key.value()->shortcut().toString());
                }
            }
        }
        else
        {
            for (int i = 0; i < groupKeys.size(); ++i)
            {
                if (actionKeys.value(groupKeys.at(i)))
                    actionKeys.value(groupKeys.at(i))->setShortcut
                        (settings->value(groupKeys.at(i)).toString());
            }
        }
    }
    else    // default shortcuts
    {
        //    formats to set shortcut
        //    keyRightAction->setShortcut(QKeySequence("Right"));
           // keyRightAction->setShortcut(Qt::Key_Right);

        //        cutAction->setShortcut(QKeySequence("Ctrl+X"));
        //        copyAction->setShortcut(QKeySequence("Ctrl+C"));
        //        copyImageAction->setShortcut(QKeySequence("Ctrl+Shift+C"));
        //        pasteImageAction->setShortcut(QKeySequence("Ctrl+Shift+V"));
        //        refreshAction->setShortcut(QKeySequence("Ctrl+F5"));
        //        pasteAction->setShortcut(QKeySequence("Ctrl+V"));

        // File
        openAction->setShortcut(QKeySequence("O"));
        /* Shift+O = "open the catalog" beside O = "open a folder": both choose what to
           browse, so they read as a pair. */
        openCatalogAction->setShortcut(QKeySequence("Shift+O"));
        openUsbAction->setShortcut(QKeySequence("Ctrl+O"));
        ingestAction->setShortcut(QKeySequence("Q"));
        renameAction->setShortcut(QKeySequence("Ctrl+F2"));
        combineRawJpgAction->setShortcut(QKeySequence("Alt+J"));
        revealFileAction->setShortcut(QKeySequence("Ctrl+R"));
        refreshFoldersAction->setShortcut(QKeySequence("Ctrl+F5"));
        refreshCurrentAction->setShortcut(QKeySequence("Alt+F5"));
        collapseFoldersAction->setShortcut(QKeySequence("Alt+C"));
        reportMetadataAction->setShortcut(QKeySequence("Ctrl+Shift+Alt+M"));
        diagnosticsCurrentAction->setShortcut(QKeySequence("Ctrl+Shift+Alt+D"));
        exitAction->setShortcut(QKeySequence("Ctrl+Q"));

        // Edit
        selectAllAction->setShortcut(QKeySequence("Ctrl+A"));
        invertSelectionAction->setShortcut(QKeySequence("Shift+Ctrl+A"));
        rejectAction->setShortcut(QKeySequence("X"));

        // pickAction->setShortcut(QKeySequence("`"));
        shortcuts.clear();
        shortcuts << QKeySequence("`") << QKeySequence("P");
        pickAction->setShortcuts(shortcuts);
        QString pickActionText = QString("Toggle Pick\t%1, %2")
                                     .arg(shortcuts.at(0).toString(QKeySequence::NativeText))
                                     .arg(shortcuts.at(1).toString(QKeySequence::NativeText));
        pickAction->setText(pickActionText);

        pickUnlessRejectedAction->setShortcut(QKeySequence("Shift+Ctrl+`"));
        /* Lightroom's Refine Photos: Cmd+Opt+R on macOS (Qt Ctrl = Cmd), Ctrl+Alt+R
           on Windows and Linux. */
        rejectUnpickedClearPicksAction->setShortcut(QKeySequence("Alt+Ctrl+R"));

        rate1Action->setShortcut(QKeySequence("1"));
        rate2Action->setShortcut(QKeySequence("2"));
        rate3Action->setShortcut(QKeySequence("3"));
        rate4Action->setShortcut(QKeySequence("4"));
        rate5Action->setShortcut(QKeySequence("5"));

        label1Action->setShortcut(QKeySequence("6"));
        label2Action->setShortcut(QKeySequence("7"));
        label3Action->setShortcut(QKeySequence("8"));
        label4Action->setShortcut(QKeySequence("9"));
        label5Action->setShortcut(QKeySequence("0"));

        rotateLeftAction->setShortcut(QKeySequence("Ctrl+["));
        rotateRightAction->setShortcut(QKeySequence("Ctrl+]"));

        prefAction->setShortcut(QKeySequence("Ctrl+,"));

        // Go
        /* "=" only: J is left unbound so it cannot be confused with Develop's J (Show
           Clipping). */
        jumpAction->setShortcut(QKeySequence("="));

        // do not setShortcut for left/right - slower than using eventFilter
        // keyRightAction->setShortcut(QKeySequence("Right"));
        // keyLeftAction->setShortcut(QKeySequence("Left"));

        keyDownAction->setShortcut(QKeySequence("Down"));
        keyUpAction->setShortcut(QKeySequence("Up"));
        keyPageUpAction->setShortcut(QKeySequence("PgUp"));
        keyPageDownAction->setShortcut(QKeySequence("PgDown"));
        keyHomeAction->setShortcut(QKeySequence("Home"));
        keyEndAction->setShortcut(QKeySequence("End"));

        keyRightAddToSelectionAction->setShortcut(QKeySequence("Shift+Right"));
        keyLeftAddToSelectionAction->setShortcut(QKeySequence("Shift+Left"));
        keyDownAddToSelectionAction->setShortcut(QKeySequence("Shift+Down"));
        keyUpAddToSelectionAction->setShortcut(QKeySequence("Shift+Up"));
        keyPageUpAddToSelectionAction->setShortcut(QKeySequence("Shift+PgUp"));
        keyPageDownAddToSelectionAction->setShortcut(QKeySequence("Shift+PgDown"));
        keyHomeAddToSelectionAction->setShortcut(QKeySequence("Shift+Home"));
        keyEndAddToSelectionAction->setShortcut(QKeySequence("Shift+End"));

        keyScrollLeftAction->setShortcut(QKeySequence("Alt+Left"));
        keyScrollRightAction->setShortcut(QKeySequence("Alt+Right"));
        keyScrollUpAction->setShortcut(QKeySequence("Alt+Up"));
        keyScrollDownAction->setShortcut(QKeySequence("Alt+Down"));
        // keyScrollPageLeftAction->setShortcut(QKeySequence("Ctrl+Alt+Left"));
        // keyScrollPageRightAction->setShortcut(QKeySequence("Ctrl+Alt+Right"));
        keyScrollPageUpAction->setShortcut(QKeySequence("Alt+PgUp"));
        keyScrollPageDownAction->setShortcut(QKeySequence("Alt+PgDown"));
        keyScrollHomeAction->setShortcut(QKeySequence("Alt+Home"));
        keyScrollEndAction->setShortcut(QKeySequence("Alt+End"));
        keyScrollCurrentAction->setShortcut(QKeySequence("."));

        nextPickAction->setShortcut(QKeySequence("Ctrl+Shift+Alt+Right"));
        prevPickAction->setShortcut(QKeySequence("Ctrl+Shift+Alt+Left"));
        randomImageAction->setShortcut(QKeySequence("Shift+Ctrl+Right"));

        // Utilities
        focusStackAction->setShortcut(QKeySequence("Alt+F"));

        // Filters
        // filterUpdateAction->setShortcut(QKeySequence("Shift+F"));
        clearAllFiltersAction->setShortcut(QKeySequence("Shift+C"));
        // expandCheckedFiltersAction: no shortcut (Shift+E removed 2026-11-14)
        filterPickAction->setShortcut(QKeySequence("Shift+`"));

        /*  ONE SEARCH KEY. F2 focuses the search box in the scope that is current --
            Folders or Catalog -- rather than one key per scope. Shift+F2 used to be
            "search the catalog", but a shortcut that also SWITCHES scope discards the
            scope the user is in; the Library is entered from the Source panel's
            Folders | Library toggle or File > Open Library instead. */
        filterSearchAction->setShortcut(QKeySequence("F2"));

        filterRating1Action->setShortcut(QKeySequence("Shift+1"));
        filterRating2Action->setShortcut(QKeySequence("Shift+2"));
        filterRating3Action->setShortcut(QKeySequence("Shift+3"));
        filterRating4Action->setShortcut(QKeySequence("Shift+4"));
        filterRating5Action->setShortcut(QKeySequence("Shift+5"));

        filterRedAction->setShortcut(QKeySequence("Shift+6"));
        filterYellowAction->setShortcut(QKeySequence("Shift+7"));
        filterGreenAction->setShortcut(QKeySequence("Shift+8"));
        filterBlueAction->setShortcut(QKeySequence("Shift+9"));
        filterPurpleAction->setShortcut(QKeySequence("Shift+0"));

        filterLastDayAction->setShortcut(QKeySequence("Shift+D"));

        // Sort
        sortReverseAction->setShortcut(QKeySequence("alt+S"));

        // View
        asLoupeAction->setShortcut(QKeySequence("E"));
        asGridAction->setShortcut(QKeySequence("G"));
        asTableAction->setShortcut(QKeySequence("T"));
        asCompareAction->setShortcut(QKeySequence("C"));
        keywordsWorkspaceAction->setShortcut(QKeySequence("K"));

        slideShowAction->setShortcut(QKeySequence("S"));
        fullScreenAction->setShortcut(QKeySequence("F"));
        //        escapeFullScreenAction->setShortcut(QKeySequence("Esc")); // see MW::eventFilter

        ratingBadgeVisibleAction->setShortcut(QKeySequence("Ctrl+I"));
        iconNumberVisibleAction->setShortcut(QKeySequence("Ctrl+Shift+I"));
        infoVisibleAction->setShortcut(QKeySequence("I"));

        zoomToAction->setShortcut(QKeySequence("Z"));
        zoomInAction->setShortcut(QKeySequence("+"));
        zoomOutAction->setShortcut(QKeySequence("-"));
        //        zoomToggleAction->setShortcut(QKeySequence("Space"));
        zoomToggleAction->setShortcut(Qt::Key_Space);
        /* B was pan-to-focus until it became Lightroom's Add to Target Collection
           (2026-10-29); pan-to-focus moved beside Z, Zoom To. */
        panFocusToggleAction->setShortcut(QKeySequence("Shift+Z"));
        addToTargetCollectionAction->setShortcut(QKeySequence("B"));


        //        thumbsFitAction->setShortcut(QKeySequence("Alt+]"));
        thumbsEnlargeAction->setShortcut(QKeySequence("]"));
        thumbsShrinkAction->setShortcut(QKeySequence("["));


        /* Window: New / Manage Custom Workspace had W and Ctrl+W until 2026-12-06; both
           are unbound now (W is Develop's white-balance sampler). */

        /* Lightroom's panel keys. The individual panels have no F-key any more (they
           were F3-F9); they are reached from the Window menu and their tabs. */
        toggleTopPanelsAction->setShortcut(QKeySequence("F5"));
        toggleBottomPanelsAction->setShortcut(QKeySequence("F6"));
        toggleLeftPanelsAction->setShortcut(QKeySequence("F7"));
        toggleRightPanelsAction->setShortcut(QKeySequence("F8"));
        statusBarVisibleAction->setShortcut(QKeySequence("F10"));

        // Help
        helpAction->setShortcut(QKeySequence("?"));
        //        toggleIconsListAction->setShortcut(QKeySequence("Ctrl+T"));
    }

    /*  RETIRED KEYS. Shift+F2 was "search the catalog" until F2 became the one search
        key for both scopes. An existing profile has it saved in the Shortcuts group and
        would have it loaded back above, leaving a second key that also switches scope --
        so it is dropped from the action and from the settings, once. */
    if (catalogDockVisibleAction->shortcut() == QKeySequence("Shift+F2")) {
        catalogDockVisibleAction->setShortcut(QKeySequence());
        settings->remove(catalogDockVisibleAction->objectName());
    }

    /*  RETIRED KEYS. F3-F9 toggled individual panels until F5-F8 became Lightroom's
        hide/show-a-side keys. A saved profile would load them back onto the panel
        actions, where F5-F8 would then be ambiguous with the side actions, so they are
        cleared from the actions and the settings, once. */
    for (QAction *a : {folderDockVisibleAction, favDockVisibleAction,
                       filterDockVisibleAction, metadataDockVisibleAction,
                       thumbDockVisibleAction, embelDockVisibleAction,
                       developDockVisibleAction}) {
        if (!a) continue;
        static const QStringList retired = {"F3", "F4", "F5", "F6", "F7", "F8", "F9"};
        if (!retired.contains(a->shortcut().toString())) continue;
        a->setShortcut(QKeySequence());
        settings->remove(a->objectName());
    }

    settings->endGroup();

    /* Undo / Redo use the platform's standard keys and are not customizable, so they
       are set whichever branch above ran (a saved profile has no entry for them). */
    undoAction->setShortcuts(QKeySequence::Undo);
    redoAction->setShortcuts(QKeySequence::Redo);

    loadDevelopShortcuts();
    updateShowHideBarTips();
}

void MW::loadDevelopShortcuts()
{
/*
    The Develop mode local shortcut table: a key + modifiers -> the action to run INSTEAD
    of whatever the global table above binds that key to.  MW::developShortcutIntercept
    looks the key up here while G::operationMode == Develop; in Preview nothing changes,
    so S is still Slideshow, Q still Ingest and Shift+Cmd+C still
    Copy Image.  The one exception is R: in Preview MW::eventFilter sends it to
    MW::toggleDevelopTransform, which enters Develop and opens the Transform panel.

    These keys are deliberately NOT QAction shortcuts.  Qt permits one QAction per key
    sequence -- bind "S" to both Slideshow and the soft proof and QShortcutMap reports an
    ambiguous overload and fires NEITHER -- so a mode-local key cannot be expressed as a
    second QAction.  Dispatching from the table sidesteps that entirely, and leaves the
    global table (and its user customizations in the Shortcuts settings group) untouched.
    Each action shows its key in its text instead (developKeyHint).

    The keys follow Lightroom Classic's Develop module where Lightroom has one (S soft
    proof, Q spot/heal, H hide pins, J clipping, W white balance, \ before/after,
    Cmd+Shift+C/V copy/paste settings, Cmd+Opt+V previous, Cmd+U auto tone).

    Not in this table, and deliberately so: keys an armed tool already owns ([ ] brush
    size, Shift+[ ] feather, A auto-mask, Cmd+Z undo stroke, Enter/Esc).  ImageView and
    the arbiter's contextual branches claim those while their tool is live, which keeps
    tool-local keys ranked above mode-local ones without this table needing to know about
    tools.
*/
    if (G::isLogger) G::log("MW::loadDevelopShortcuts");
    developShortcuts.clear();
    auto bind = [this](QAction *a, Qt::Key key,
                       Qt::KeyboardModifiers mods = Qt::NoModifier) {
        if (a) developShortcuts[QKeyCombination(mods, key).toCombined()] = a;
    };
    const Qt::KeyboardModifiers cmd = Qt::ControlModifier;   // Cmd on macOS

    bind(developTransformAction,   Qt::Key_R);          // global: unbound
    bind(developNewScopeAction,    Qt::Key_M);          // global: unbound
    bind(developAddToMaskAction,   Qt::Key_M, Qt::AltModifier);   // global: unbound
    bind(developLassoAction,       Qt::Key_L);          // global: unbound
    bind(developMarqueeAction,     Qt::Key_L, Qt::ShiftModifier);   // global: unbound
    bind(toggleMaskOverlayAction,  Qt::Key_O);          // global: Open folder
    bind(developSpotAction,        Qt::Key_Q);          // global: Ingest
    bind(developSoftProofAction,   Qt::Key_S);          // global: Slideshow
    bind(developWbSamplerAction,   Qt::Key_W);          // global: unbound
    bind(developHidePinsAction,    Qt::Key_H);          // global: unbound
    /* C is free in Develop: Compare needs two images and is disabled there (see
       enableSelectionDependentMenus), so the arbiter claims it for the color sampler. */
    bind(colorSamplerAction,      Qt::Key_C);          // global: Compare
    /* Lightroom's Before/After key. Not a letter, which is why the arbiter's
       value-editor guard tests the table rather than the A-Z range -- focus sits on a
       Develop dock slider for most of a session and a slider has no more use for "\"
       than it has for a letter. */
    bind(developBeforeAfterAction, Qt::Key_Backslash);  // global: Compare
    bind(developClipOverlayAction, Qt::Key_J);          // global: unbound
    bind(developPeakOverlayAction, Qt::Key_J, Qt::ShiftModifier);   // global: unbound

    bind(developAutoToneAction,      Qt::Key_U, cmd);                       // unbound
    bind(developCopySettingsAction,  Qt::Key_C, cmd | Qt::ShiftModifier);   // Copy Image
    bind(developPasteSettingsAction, Qt::Key_V, cmd | Qt::ShiftModifier);   // unbound
    bind(developLastGlobalAction,    Qt::Key_V, cmd | Qt::AltModifier);     // unbound

    bind(developPasteLayerAction,    Qt::Key_V, cmd);                       // Paste files
    bind(developCopyToLayerAction,   Qt::Key_J, cmd);                       // unbound
    bind(developMoveLayerAction,     Qt::Key_T, cmd);                       // unbound
    bind(developEraseLayerAction,    Qt::Key_E, Qt::ShiftModifier);         // unbound
    bind(developPaintLayerAction,    Qt::Key_B, Qt::ShiftModifier);         // unbound
    bind(developTextLayerAction,     Qt::Key_T, Qt::ShiftModifier);         // unbound
    bind(developShapeLayerAction,    Qt::Key_U, Qt::ShiftModifier);         // unbound

    /* No Develop-local G: the scopes strip is chosen from its right-click menu and the
       Develop menu's Scopes submenu, so G keeps its global meaning -- and in Develop that
       meaning is the way out: Preview mode, Grid view (see asGridAction). */
    /* No P (2026-11-22): the Recipes panel (History + Presets) is shown and hidden with
       Window > Recipes Panel only, and P keeps its global meaning (Pick). */
}

void MW::syncDeveloperTestMenu()
{
/*
    The Developer submenu carries the four internal test keys.  G::isRory is false in a
    release build, and MW::rory re-runs this when it is toggled at runtime.
*/
    if (G::isLogger) G::log("MW::syncDeveloperTestMenu");
    if (developerTestMenuAction == nullptr) return;
    developerTestMenuAction->setVisible(G::isRory);
}

void MW::syncDevelopMenuEnabled()
{
/*
    Called as the Develop menu opens, and on a change of mode.  Most items are Develop
    mode local, so outside Develop mode their keys mean something else entirely and the
    items must not offer them.  Develop Mode (D), Compare Camera / Developed, Export
    Images and Developed Previews are meaningful in both modes and are not touched here.
*/
    if (G::isLogger) G::log("MW::syncDevelopMenuEnabled");
    const bool inDevelop = G::operationMode == G::OperationMode::Develop;
    /* developTransformAction is NOT mode local: from Preview it enters Develop and opens
       the panel, so it is gated like D (operationModeAction) instead. */
    if (developTransformAction && operationModeAction)
        developTransformAction->setEnabled(inDevelop || operationModeAction->isEnabled());
    const QList<QAction *> modeLocal {
        developNewScopeAction, developAddToMaskAction, toggleMaskOverlayAction,
        developLassoAction, developMarqueeAction,
        developSpotAction, developWbSamplerAction, colorSamplerAction,
        developBeforeAfterAction, developClipOverlayAction, developPeakOverlayAction,
        developSavePresetAction, developCopySettingsAction, developPasteSettingsAction,
        developSoftProofAction, developAutoToneAction, developHidePinsAction,
        developPasteLayerAction, developMoveLayerAction,
        developEraseLayerAction, developCleanEdgeAction, developPaintLayerAction,
        developTextLayerAction, developShapeLayerAction,
        developMoveToLayerAction, developMergeLayerAction,
        developCopyToLayerAction,
        developCopyPixelsAction, developBakeLayersAction
    };
    for (QAction *a : modeLocal) if (a) a->setEnabled(inDevelop);
    if (developCopyPixelsAction)
        developCopyPixelsAction->setText(
            tr("Copy Cutout") + (inDevelop && selectionToolOpen()
                                 ? developKeyHint("Ctrl+C") : QString()));
    syncDevelopLastActions();           // mode-local too, plus a source to take from

    /* What is in these is about the photo in Develop. */
    for (QMenu *m : {developNewLayerMenu, developMaskMenu, developLayerMenu})
        if (m) m->setEnabled(inDevelop);

    /* The Export with Preset submenu is Develop-local for the same reason, but it is a
       QMenu (no action of its own), and it is meaningless with no saved presets. */
    /* The Scopes submenu is Develop-local too (it drives the Develop dock's strip). */
    if (developScopesMenu) developScopesMenu->setEnabled(inDevelop);
    if (developSoftProofMenu) developSoftProofMenu->setEnabled(inDevelop);

    if (developExportPresetMenu) {
        if (!exportPresets) exportPresets = new ExportPresets(settings, this);
        developExportPresetMenu->setEnabled(inDevelop && !exportPresets->names().isEmpty());
    }

    /* Paste names what it would paste, so the menu answers "have I copied anything?" on
       sight. It is deliberately NOT disabled on an empty clipboard: this runs on
       aboutToShow, and the Develop table does not trigger a disabled action, so greying
       it here would leave Cmd+Shift+V dead until the menu were opened again after a
       copy. The slot says "nothing copied yet" instead. */
    if (developPasteSettingsAction && developProperties) {
        const QString from = developProperties->copiedSettingsSource();
        developPasteSettingsAction->setText(
            (from.isEmpty() ? tr("Paste Develop Settings")
                            : tr("Paste Develop Settings from %1").arg(from))
            + developKeyHint("Ctrl+Shift+V"));
    }

    // Reflect live state for the checkable toggles
    if (developTransformAction) developTransformAction->setChecked(developTransformVisible);
    if (developSoftProofAction) developSoftProofAction->setChecked(developProof.active());
    if (developHidePinsAction && imageView)
        developHidePinsAction->setChecked(imageView->toolPinsHidden());
    if (developBeforeAfterAction)
        developBeforeAfterAction->setChecked(developProperties &&
                                             developProperties->isShowingBefore());
}

