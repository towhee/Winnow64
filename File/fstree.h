#include <QtWidgets>
#include <QHash>
#include "Datamodel/datamodel.h"
#include "Metadata/metadata.h"
#include "Utilities/utilities.h"
#include "hoverdelegate.h"
#include "File/fsroots.h"
#include "Utilities/netdrives.h"

#ifndef FSTREE_H
#define FSTREE_H

class ImageCounter : public QThread {
    Q_OBJECT

public:
    ImageCounter(const QString &path, Metadata &metadata,
                 bool &combineRawJpg, QStringList *fileFilters,
                 QObject *parent = nullptr, bool namesOnly = false);

signals:
    void countReady(const QString &path, int count);

protected:
    void run() override;

private:
    QString dPath;
    Metadata &metadata;
    bool combineRawJpg;
    QStringList *fileFilters;
    /*  On a network share: counted from the directory's names alone (FSModel::
        entryNames), no stat per file -- over SMB a stat each made a 3,000-image folder
        a 25 s count. A zero-byte file is then counted, which the local count skips. */
    bool namesOnly = false;

    int computeImageCount(const QString &path);
};

class FSFilter : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    FSFilter(QObject *parent);
    void refresh();
    /*  Network shares the system has mounted that Folders does not show as such
        (Utilities/netdrives.h): their rows, under /Volumes or as a drive letter, are
        left out. Paths only; nothing is asked of the share. */
    void setHiddenMounts(const QStringList &paths);

protected:
    bool filterAcceptsRow(int source_row,
                          const QModelIndex &source_parent) const; // override;
    /*  Top-level rows keep FSRoots' order ("/" or the drives, then the cloud roots in
        the order CloudRoots lists them); below that, by path as before. */
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    QSet<QString> hiddenMounts;
};

class FSModel : public QFileSystemModel
{
    Q_OBJECT

public:
    FSModel(QWidget *parent, Metadata &metadata, DataModel *dm, bool &combineRawJpg);
    bool hasChildren(const QModelIndex &parent) const override;
    /*  Says when a folder on a network share starts being listed (listingStarted), so
        FSTree can announce a listing that takes a while. */
    void fetchMore(const QModelIndex &parent) override;
    /*  The folders whose answers come off the GUI thread: the connected network shares
        (FSTree::refreshNetwork). See hasChildren. */
    void setSlowRoots(const QStringList &roots);
    bool isSlowPath(const QString &path) const;
    /*  FAST DIRECTORY QUESTIONS, from the directory's own entries (readdir's d_type,
        FindFirstFileEx's attributes) with no stat per entry. QDirIterator stats every
        entry on macOS (the hidden flag), which over SMB cost 25 s for one 3,034-file
        folder and 151 s for the 142 folders of a share (measured 2026-12-16; the raw
        read of the same folder: 0.35 s). */
    static bool hasSubfolder(const QString &path);
    static QStringList entryNames(const QString &path, bool filesOnly);
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    void clearCount();
    void updateCount(const QString &dPath);
    enum { OverLimitRole = 300 };
    bool showImageCount;
    bool &combineRawJpg;
    Metadata &metadata;
    DataModel *dm;
    int imageCountColumn = 4;
    QStringList *fileFilters;
    QStringList maxRecursedRoots;
    bool isMaxRecurse = false;

protected:
    QHash<int, QByteArray> roleNames() const override;

signals:
    /*  Answers to hasChildren arrived from the probe pool: the view re-lays out so the
        expand arrows follow (FSTree). */
    void childrenKnown();
    void listingStarted(const QString &path);

private:
    QDir *dir;
    mutable QHash <QString, QString> count;
    mutable QSet<QString> countPending;             // an ImageCounter is out for it
    QStringList slowRoots;
    mutable QHash<QString, bool> subfolderCache;    // slow paths only
    mutable QSet<QString> subfolderPending;
};

class MW;  // forward declaration
class FSTree : public QTreeView
{
	Q_OBJECT

public:
    FSTree(MW *mw, DataModel *dm, Metadata *metadata, QWidget *parent = nullptr);
    ~FSTree() override;
    QRect visualRect(const QModelIndex &index) const override;
    QModelIndex indexAt(const QPoint &point) const override;
    void createModel();
    void setShowImageCount(bool showImageCount);
    void updateAFolderCount(const QString &dPath);
    int imageCount(QString path);
    bool isShowImageCount();
    bool isAnyExpanded() const;
    qlonglong selectionCount();

    void clearFolderOverLimit();
    void markFolderOverLimit(const QString& folderPath, bool on);
    bool isSelectingFolders = false;

    FSModel *fsModel;
    FSRoots *fsRoots;       // adds the cloud drives as top-level rows (fsroots.h)
    FSFilter *fsFilter;

    /*  The tree row for a folder, and the FSModel index for a tree row. Every path ->
        row lookup goes through these: the chain is FSModel -> FSRoots -> FSFilter, and
        a folder inside a cloud drive is reachable only through FSRoots' top-level row
        for that drive. */
    QModelIndex viewIndexOf(const QString &folderPath) const;
    QModelIndex viewIndexOf(const QModelIndex &modelIndex) const;
    QModelIndex modelIndexOf(const QModelIndex &viewIndex) const;
    /*  Discover the cloud drives again (Utilities/cloudroots.h) and add or drop their
        top-level rows. Cheap: a few stats. */
    void refreshCloudRoots();
    /*  Read the mount table again and show the network drives the user added
        (Utilities/netdrives.h) as it says. Never waits for a server. */
    void refreshNetwork();
    /*  The key of the network drive a tree row is, or empty when it is none. */
    QString netDriveAt(const QModelIndex &viewIndex) const;
    /*  Open an added drive: connect to it if the system has not, then select and load
        it. */
    void openNetDrive(const QString &key);
    /*  Add a share the system has already connected, then open it. */
    void addNetDrive(const NetServers::Share &share);
    /*  Connect to a computer: the system's sign-in, and its share list when share is
        empty, under a held popup. On success what was connected is added to the network
        drives and opened (onNetworkConnected). */
    void connectToServer(const NetServers::Server &server, const QString &share);

	QModelIndex getCurrentIndex();
    void scrollToCurrent();
    QString selectSrc = "";
    QString currentFolderPath();
    QStringList selectedFolderPaths() const;
    /*  MW::folderSelectionChange may REFUSE a change, calling this from inside the
        (directly connected) signal.  It puts the highlight back on LOADEDFOLDERS -- what
        the datamodel actually holds -- and records the refusal, so the emitter that is
        still on the stack leaves the tree alone instead of moving it to a folder that was
        never loaded.  No caller today (see emitFolderSelectionChange). */
    void refuseFolderChange(const QStringList &loadedFolders);
    /*  Put the tree highlight on the folders the datamodel holds, without emitting
        anything.  Public because MW clears the selection when the catalog becomes the
        scope (MW::setScope) and has to put it back when the Filters panel's scope
        selector returns to Folders. */
    void syncSelectionToFolders(const QStringList &folderPaths);
    /*  Whether the last folderSelectionChange emitted from here was refused.  Valid until
        the next emit, so a caller of select() can tell "the user said no" from "the folder
        could not be selected". */
    bool lastFolderChangeRefused() const { return folderChangeRefused; }

    bool combineRawJpg;
    QString hoverFolderName;

    QFileSystemWatcher volumesWatcher;

    /* Auto-refresh: watch the folders currently visible in the viewport so that
       subfolders added/removed on disk (e.g. in Finder/Explorer) update the tree
       without a manual Refresh. See setupFolderWatcher(). */
    QFileSystemWatcher folderWatcher;

    QString diagnostics();
    /*  Keep the current folder centred while the directories on its path finish their
        asynchronous listing (startup). See the definition. */
    void scrollToCurrentWhenLoaded(const QString &folderPath, int windowMs = 5000);
    /*  Add a folder to the loaded set without resetting it -- a Cmd-click, from code
        (MW::restoreFoldersState). */
    bool addFolderToSelection(const QString &folderPath, bool recurse);

    void test();
    void debugSelectedFolders(QString msg = "");

public slots:
    bool select(QString folderPath, QString modifier = "None", QString src = "");
    void resizeColumns();
    void refreshModel();
    /*  The app stylesheet plus the Folders tree's smaller font (G::panelFontSize), the
        same size as Filters. Use this, not setStyleSheet(G::css). */
    void applyCss(const QString &css);
    bool createFolder(QString parentFolder);
    void updateCount();
    void onRowsAboutToBeRemoved(const QModelIndex &parent, int start, int end);
    void howThisWorks();

private slots:
    void wheelStopped();
    // void hasExpanded(const QPersistentModelIndex &index);
    void onItemExpanded(const QModelIndex &index);
    void onWatchedDirectoryChanged(const QString &path);
    void applyNetDrives();
    void onNetworkConnected(const QString &serverName, bool ok, const QString &path,
                            const QString &error);
    void onListingStarted(const QString &path);
    void onListingTick();

public:
    /*  Esc while a share folder is being listed: the folders close and the popup goes.
        Qt's listing thread cannot be stopped; it finishes unseen. True when there was
        one. */
    bool cancelListings();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;       // debugging
    void mousePressEvent(QMouseEvent *event) override;       // debugging
    void mouseReleaseEvent(QMouseEvent *event) override;     // debugging
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    /* Count column pinned to the right edge -- see Utilities/pinnedcolumns.h. */
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;
    void scrollContentsBy(int dx, int dy) override;
    void paintEvent(QPaintEvent *event) override;
    void selectionChanged(const QItemSelection &selected, const QItemSelection &deselected) override;

signals:
	void dropOp(Qt::KeyboardModifiers keyMods, bool dirOp, QString cpMvDirPath);
    void selectionChange();
    void folderSelectionChange(QString dPath, G::FolderOp op, bool resetDataModel, bool recurse = false);
    void datamodelQueue(QString dPath, bool isAdding);
    void addToDataModel(QString dPath);
    void removeFromDataModel(QString dPath);
    void abortLoadDataModel();
    void updateCounts();
    void deleteFiles(QStringList srcPaths);
    void renameEjectAction(QString path);
    void renameEraseMemCardContextAction(QString path);
    void renamePasteContextAction(QString folderName);
    void renameDeleteFolderAction(QString folderName);
    void renameCopyFolderPathAction(QString folderName);
    void renameRevealFileAction(QString folderName);
    void addBookmarkAction(QString folderName);
    void status(bool keepBase, QString msg, QString src);
    void centralMsg(QString message);

private:
    MW *mw = nullptr;
    bool isItemVisible(const QModelIndex idx);
    int  countSubdirsFast(const QString& root, int hardCap) const;
    void selectRecursively(QString folderPath, bool toggle = false);
    /*  Emit folderSelectionChange and report whether MW ACCEPTED it.  Delivery is direct,
        so refuseFolderChange has already run by the time emit returns.  EVERY emitter goes
        through this -- one that moved the selection before emitting, or moves it after,
        would otherwise leave the tree disagreeing with the datamodel. */
    bool emitFolderSelectionChange(const QString &dPath, G::FolderOp op,
                                   bool resetDataModel, bool recurse);
    bool folderChangeRefused = false;
    /*  A refused mouse press must not have its selection completed on release. */
    bool pressWasRefused = false;
    /*  The press toggled an expand arrow itself; its release must not reach QTreeView,
        which would toggle the branch back on a style that expands on release (macOS). */
    bool pressWasExpander = false;
    int maxExpandLimit = 100;
    QColor overLimitColor = G::overLimitColor;   // orange

    bool isSubDirsOverLimit(const QString &root, int hardCap);

    struct ViewState {
        QPointF scrollPosition;
        QList<QModelIndex> selectedIndexes;
    };
    QStringList selectVisibleBetween(const QModelIndex &idx1, const QModelIndex &idx2, bool recurse);
    QElapsedTimer rapidClick;
    QTimer *pendingClickTimer = nullptr;
    QString pendingClickPath;

    QModelIndex dndOrigSelection;
    QModelIndex prevCurrentIndex;
    QFileSystemModel fileSystemModel;
    Metadata *metadata;
    DataModel *dm;
    HoverDelegate *delegate;
    QDir *dir;
    QStringList *fileFilters;
    QModelIndex rightClickIndex;
    int imageCountColumnWidth;

    QString diagModel(bool isSelectionOnly);

    QTimer wheelTimer;
    bool wheelSpinningOnEntry;
    bool isDebug = false;

    /* Folder auto-refresh watcher helpers (see fstree.cpp). */
    void setupFolderWatcher();
    void scheduleWatchResync();
    void updateWatchedFolders();
    QStringList visibleFolderPaths() const;
    QTimer watchResyncTimer;   // debounce re-sync of the watch set
    QTimer watchRefreshTimer;  // debounce refresh after a directoryChanged burst

    /* Horizontal scroll: column 0 widens to its widest expanded row (see resizeColumns). */
    void scheduleContentWidth();
    void updateContentWidth();
    QTimer contentWidthTimer;  // debounce re-measure after expand/collapse/model changes
    int contentWidth0 = 0;     // cached sizeHintForColumn(0)

    /*  NETWORK SHARES (see FSModel::hasChildren and onListingStarted). */
    QTimer childrenKnownTimer;  // coalesces the probe answers into one re-layout
    QTimer listingTimer;        // ticks while a share folder is being listed
    QHash<QString, QElapsedTimer> listingPending;
    bool listingPopupShown = false;
    QString networkPlaceOf(const QString &path) const;
    /*  The added drives the user has opened this session. One the system has mounted
        but nobody has opened is shown as not connected and never touched: its computer
        may be asleep, and then one stat of it waits for many seconds. */
    QSet<QString> openedNetDrives;
    QString netDriveOpening;    // the drive openNetDrive is waiting for
    QStringList sharesBefore;   // mounted when a connection began (onNetworkConnected)
    bool isNetDriveShown(const NetDrives::Drive &d) const
    { return d.isConnected() && openedNetDrives.contains(d.key()); }
};

#endif // FSTREE_H

