#include "File/fstree.h"
#include "Utilities/msgbox.h"
#include "Utilities/fileops.h"
#include "Utilities/dragintent.h"
#include "Utilities/pinnedcolumns.h"
#include "Utilities/startuptrace.h"
#include <QSet>
#include "Main/global.h"
#include "Utilities/htmlwindow.h"
#include "Main/mainwindow.h"   // or whatever your MW header is actually called
#include <QStyleFactory>
#include <QPointer>
#include <QThreadPool>
#if defined(Q_OS_WIN)
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif
#include <cstring>

extern QStringList mountedDrives;
QStringList mountedDrives;

/*  The drives FSFilter shows at the top level on Windows. Nowhere else are they used, and
    asking is not free: a drive's status is asked of the drive, and a mapped network drive
    whose computer is asleep takes many seconds to answer. So a network drive is listed
    unasked -- FSFilter hides it unless the user added it (Utilities/netdrives.h). */
static void readMountedDrives()
{
    mountedDrives.clear();
#if defined(Q_OS_WIN)
    const DWORD letters = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(letters & (1u << i))) continue;
        const QString root = QString(QChar('A' + i)) + ":/";
        const std::wstring native = (QString(QChar('A' + i)) + ":\\").toStdWString();
        if (GetDriveTypeW(native.c_str()) == DRIVE_REMOTE) {
            mountedDrives << root;
            continue;
        }
        const QStorageInfo storage(root);
        if (storage.isValid() && storage.isReady() && !storage.isReadOnly())
            mountedDrives << storage.rootPath();
    }
#endif
}

/*------------------------------------------------------------------------------
FSTree Subsystem Overview
------------------------------------------------------------------------------*
The FSTree subsystem implements the left-hand Folder Tree panel in Winnow.
It displays the filesystem hierarchy, shows image counts beside each folder,
supports recursive folder selection, and prevents deep recursion that could
freeze the UI.  The system is composed of several cooperating classes:

    FSTree (QTreeView)
        ├── FSModel  (QFileSystemModel subclass)
        │     └── ImageCounter (QThread worker for async counting)
        ├── FSRoots  (QAbstractProxyModel: cloud drives as top-level rows, fsroots.h)
        ├── FSFilter (QSortFilterProxyModel subclass)
        └── HoverDelegate (QStyledItemDelegate subclass)

    Model chain: FSModel -> FSRoots -> FSFilter -> view. Map a path to a row with
    viewIndexOf() and a row to an FSModel index with modelIndexOf(), never with one
    proxy's mapFromSource alone.

Together these classes provide a responsive, filterable, and asynchronous
filesystem view integrated with the global DataModel and Metadata subsystems.

-------------------------------------------------------------------------------
FSTree  (QTreeView subclass)
-------------------------------------------------------------------------------
- Owns FSModel (source) and FSFilter (proxy).
- Manages folder selection, recursion, and drag/drop.
- Enforces a recursion depth limit (maxExpandLimit) to prevent UI stalls.
- Marks over-limit folders (orange) using OverLimitRole = 300.
- Coordinates with the DataModel through folderSelectionChange() signals.
- Displays hover highlights via HoverDelegate.
- Handles platform drive refresh, selection modifiers, and context menus.
- Auto-refreshes when subfolders are added/removed on disk via a cross-platform
  QFileSystemWatcher (setupFolderWatcher()), scoped to the folders currently
  visible in the viewport.

Key details:
- countSubdirsFast() uses a non-recursive QStack traversal for safety.
- selectRecursively() disables image count updates during recursion.
- Over-limit folders cannot be manually expanded (blocked in onItemExpanded()).
- rapidClick timer prevents double activation while stop() is processing.
- onRowsAboutToBeRemoved() clears selection to prevent Qt auto-selecting next row.

Mouse / Keyboard modifiers:
  None      → clear + select single folder (reset DataModel)
  Ctrl/Cmd  → toggle folder on/off
  Alt/Opt   → recursively select subfolders
  Shift     → select all visible folders between last and clicked row

-------------------------------------------------------------------------------
FSModel  (QFileSystemModel subclass)
-------------------------------------------------------------------------------
- Adds an image count column (#) at index 4.
- Exposes custom role OverLimitRole (300) for orange over-limit highlight.
- Launches ImageCounter threads to compute image counts asynchronously.
- Caches results in QHash<QString, QString> count.
- Integrates Metadata for supported image formats and RAW+JPG pairing.
- Emits dataChanged() when a count completes to repaint the column.

Notes:
- data() triggers ImageCounter on demand (lazy evaluation per visible folder).
- setData() intercepts OverLimitRole writes to track maxRecursedRoots.
- roleNames() includes "overLimit" for debugging or QML inspection.

-------------------------------------------------------------------------------
ImageCounter  (QThread)
-------------------------------------------------------------------------------
- Worker thread that counts images in a folder without blocking the UI.
- Uses QDirIterator and Metadata to filter eligible formats.
- Handles RAW+JPG pairing if combineRawJpg is true.
- Emits countReady(path, count) → FSModel updates cache and notifies view.

-------------------------------------------------------------------------------
FSFilter  (QSortFilterProxyModel subclass)
-------------------------------------------------------------------------------
- Filters out unwanted or hidden folders.
- Always shows a cloud drive's top-level row; never its duplicate in its real place.
- macOS: shows only /Users and /Volumes at root, hides system/hidden dirs.
- Windows: excludes unmounted drives using global mountedDrives list.
- Linux: allows all.
- refresh() calls invalidate() so the view re-queries the live hasChildren()
  (needed for newly created subfolders under a collapsed folder).

-------------------------------------------------------------------------------
HoverDelegate  (QStyledItemDelegate subclass)
-------------------------------------------------------------------------------
- Also used by Bookmarks
- Handles hover and over-limit highlighting.
- hoverBackground = G::backgroundShade + 20.
- Over-limit text color = G::overLimitColor (orange).
- setHoveredIndex() updates current hover and emits hoverChanged().
- paint() fills hover background and recolors text when OverLimitRole == true.
- FSTree connects hoverChanged → viewport()->update() for repaint.

-------------------------------------------------------------------------------
Over-Limit Protection (maxExpandLimit)
-------------------------------------------------------------------------------
Purpose: prevent runaway recursion during deep folder selections.

Workflow:
1. FSTree::selectRecursively() calls countSubdirsFast().
2. If subfolder count >= maxExpandLimit:
       fsModel->setData(path, true, OverLimitRole);
       markFolderOverLimit(path, true);
       fsModel->isMaxRecurse = true;
3. HoverDelegate paints the folder name orange.
4. Manual expansion is immediately collapsed in onItemExpanded().

Data members:
    FSModel::OverLimitRole = 300
    FSModel::isMaxRecurse
    FSModel::maxRecursedRoots (QStringList)
    FSTree::maxExpandLimit (default 100)

-------------------------------------------------------------------------------
Image Count Column
-------------------------------------------------------------------------------
- Optional fifth column (“#”) showing the number of image files in each folder.
- Visible only when fsModel->showImageCount == true.
- Updated via updateCount() and updateAFolderCount().
- Width adjusted dynamically in resizeColumns() based on font metrics.

-------------------------------------------------------------------------------
Drag & Drop
-------------------------------------------------------------------------------
- Accepts both internal (Winnow) and external (Finder/Explorer) drops.
- Internal drags infer sidecar files; external drops copy any file.
- Uses mirrored code from Bookmarks::dropEvent for consistency.
- Displays progress popup with ESC cancellation.
- Emits updateCounts() after any drop.

-------------------------------------------------------------------------------
Diagnostics and Debugging
-------------------------------------------------------------------------------
- diagnostics() → human-readable state summary.
- diagModel(selectionOnly) → dumps selected or expanded model with roles.
- test() → qDebug() dump of entire tree.
- OverLimitRole registration can be verified via diagModel() output.

-------------------------------------------------------------------------------
Key Constants and Relationships
-------------------------------------------------------------------------------
    OverLimitRole = 300  // must match in FSModel and HoverDelegate
    imageCountColumn = 4
    maxExpandLimit   = 100
    combineRawJpg    // global flag shared with Metadata
    G::stop, G::popup, G::isLogger, etc. govern background safety.

-------------------------------------------------------------------------------
Summary
-------------------------------------------------------------------------------
FSTree is a QTreeView-based folder browser tightly integrated with
DataModel and Metadata.  It supports asynchronous image counting,
recursive selection with over-limit protection, and visual feedback for
hover and recursion states.  The design balances responsiveness,
concurrency, and user feedback for very large folder hierarchies.

*------------------------------------------------------------------------------*/

/*------------------------------------------------------------------------------
CLASS ImageCounter worker thread
------------------------------------------------------------------------------*/

ImageCounter::ImageCounter(const QString &path, Metadata &metadata,
                           bool &combineRawJpg, QStringList *fileFilters,
                           QObject *parent, bool namesOnly)
    : QThread(parent),
    dPath(path),
    metadata(metadata),
    combineRawJpg(combineRawJpg),
    fileFilters(fileFilters),
    namesOnly(namesOnly)
{}

void ImageCounter::run()
{
    int count = computeImageCount(dPath);
    // qDebug() << "ImageCounter::run count =" << count << dPath;
    emit countReady(dPath, count);
}

int ImageCounter::computeImageCount(const QString &path)
{
    if (namesOnly) {
        /*  The same rules as below, on names only (see the header). */
        QSet<QString> exts;
        for (const QString &f : std::as_const(*fileFilters))
            exts.insert(f.mid(f.lastIndexOf('.') + 1).toLower());
        int n = 0;
        QSet<QString> raws;
        QStringList jpgs;
        for (const QString &name : FSModel::entryNames(path, true)) {
            if (name.startsWith('.')) continue;
            const int dot = name.lastIndexOf('.');
            if (dot < 0) continue;
            const QString ext = name.mid(dot + 1).toLower();
            if (!exts.contains(ext)) continue;
            if (!combineRawJpg) { ++n; continue; }
            const QString base = name.left(dot).toLower();
            if (metadata.hasJpg.contains(ext)) { raws.insert(base); ++n; }
            else if (ext == "jpg" || ext == "jpeg") jpgs << base;
            else ++n;
        }
        for (const QString &b : std::as_const(jpgs)) if (!raws.contains(b)) ++n;
        return n;
    }
    QDirIterator it(path, *fileFilters, QDir::Files);
    int count = 0;
    QSet<QString> rawBaseNames;     // Stores base names of RAW files
    QStringList jpgBaseNames;       // Stores all valid file names

    if (combineRawJpg) {
        while (it.hasNext()) {
            it.next();
            if (!it.fileInfo().size()) continue;
            if (it.fileName().startsWith('.')) continue;   // see DataModel::addFolder
            QString fileName = it.fileName().toLower();
            int dotIndex = fileName.lastIndexOf('.');
            if (dotIndex == -1) {
                continue;  // No extension, skip
            }

            QString baseName = fileName.left(dotIndex);
            QString ext = fileName.mid(dotIndex + 1);

            bool isRaw = metadata.hasJpg.contains(ext);
            bool isJpg = ext == "jpeg" || ext == "jpg";

            // count raw files
            if (isRaw) {
                rawBaseNames.insert(baseName);
                count++;
            }
            // do not count jpg files yet
            else if (isJpg) jpgBaseNames.append(baseName);
            // count all other image files
            else count++;
        }

        // check for jpg/raw matching pairs
        for (const QString &baseName : jpgBaseNames) {
            // count jpg files if no matching raw file
            if (!rawBaseNames.contains(baseName)) {
                count++;
            }
        }
    }
    else {
        while (it.hasNext()) {
            it.next();
            if (!it.fileInfo().size()) continue;
            if (it.fileName().startsWith('.')) continue;   // see DataModel::addFolder
            count++;
        }
    }

    /*
    qDebug() << "ImageCounter::computeImageCount"
             << "count = " << count << path;
    */

    return count;
}

/*------------------------------------------------------------------------------
CLASS FSFilter subclassing QSortFilterProxyModel
------------------------------------------------------------------------------*/

FSFilter::FSFilter(QObject *parent) : QSortFilterProxyModel(parent)
{

}

void FSFilter::refresh()
{
    /*
        Use invalidate() rather than invalidateFilter().  invalidateFilter() only
        emits layoutChanged when the set of accepted source rows actually changes.
        When a subfolder is created on disk under a folder that is currently
        collapsed, that folder's children have never been mapped into the proxy, so
        invalidateFilter() sees no change and emits nothing.  QTreeView then keeps
        its cached per-item "hasChildren" flag and never redraws the disclosure
        decoration for the newly non-empty folder.

        invalidate() unconditionally clears the proxy mapping and emits
        layoutAboutToBeChanged/layoutChanged, forcing the view to rebuild its view
        items and re-query FSModel::hasChildren() (a live QDirIterator check), so the
        dropdown decoration appears.  Expansion and selection are preserved via
        persistent indexes.
    */
    this->invalidate();
}

void FSFilter::setHiddenMounts(const QStringList &paths)
{
    const QSet<QString> now(paths.cbegin(), paths.cend());
    if (now == hiddenMounts) return;
    hiddenMounts = now;
    invalidate();
}

bool FSFilter::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    if (!left.parent().isValid() && !right.parent().isValid())
        return left.row() < right.row();
    return QSortFilterProxyModel::lessThan(left, right);
}

bool FSFilter::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    /*  Cloud drives (File/fsroots.h): the top-level row is always shown, and the same
        folder in its real place -- inside the hidden ~/Library on macOS, in the user
        profile on Windows -- never is, so each drive appears once, at the top. */
    {
        const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
        if (idx.data(FSRoots::CloudRootRole).toBool()) return true;
        if (idx.data(FSRoots::CloudDuplicateRole).toBool()) return false;
        // a network drive not connected: not a folder, always shown
        if (idx.data(FSRoots::NetOfflineRole).toBool()) return true;
        // a mounted share Folders does not show: out before anything below stats it
        if (!hiddenMounts.isEmpty()
            && hiddenMounts.contains(idx.data(QFileSystemModel::FilePathRole).toString()))
            return false;
    }

#ifdef Q_OS_WIN
    ///*
    if (!sourceParent.isValid()) {      // if is a drive
        QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
        QString path = idx.data(QFileSystemModel::FilePathRole).toString();
        bool mounted = mountedDrives.contains(path);
        if (!mounted) return false;     // do not accept unmounted drives
    }
    //*/
    return true;
#endif

#ifdef Q_OS_MAC
    if (sourceParent.row() == -1) return true;
    if (!sourceParent.isValid()) return true;

    QString fParentPath = sourceParent.data(QFileSystemModel::FilePathRole).toString();
    QString fPath = sourceParent.model()->index(sourceRow, 0, sourceParent).data(QFileSystemModel::FilePathRole).toString();
    QFileInfo info(fPath);
    /*
    qDebug().noquote()
        << "size" << info.size()
        << "isHidden" << info.isHidden()
        << "fPath" << fPath
        << "fParentPath" << fParentPath
        << "absolutePath" << info.absolutePath()
        << "absoluteFilePath" << info.absoluteFilePath()
        ;
    //*/
    if (fParentPath == "/" && (fPath == "/Users" || fPath == "/Volumes")) return true;
    if (fParentPath == "/") return false;
    if (info.isHidden()) return false;

    return true;
#endif

#ifdef Q_OS_LINUX
    /* As on the Mac (/Users, /Volumes): at the root show only the user's homes and
       the removable/mounted volumes, and hide hidden folders everywhere. */
    if (sourceParent.row() == -1) return true;
    if (!sourceParent.isValid()) return true;

    QString fParentPath = sourceParent.data(QFileSystemModel::FilePathRole).toString();
    QString fPath = sourceParent.model()->index(sourceRow, 0, sourceParent).data(QFileSystemModel::FilePathRole).toString();
    if (fParentPath == "/")
        return fPath == "/home" || fPath == "/media" || fPath == "/mnt";
    if (QFileInfo(fPath).isHidden()) return false;

    return true;
#endif
}

/*------------------------------------------------------------------------------
CLASS FSModel subclassing QFileSystemModel
------------------------------------------------------------------------------*/

/*
    Add a column for imageCount to the model and display the image count beside each
    folder in the TreeView.

    Add the role OverLimitRole to flag folders that are recursively selected and have
    more than maxExpandLimit subfolders.
*/

FSModel::FSModel(QWidget *parent,
                 Metadata &metadata,
                 DataModel *dm,
                 bool &combineRawJpg)
                 : QFileSystemModel(parent),
                   combineRawJpg(combineRawJpg),
                   metadata(metadata)
{
    this->dm = dm;
    fileFilters = new QStringList;
    // QStringList *fileFilters = new QStringList;
    dir = new QDir();

    fileFilters->clear();
    foreach (const QString &str, metadata.supportedFormats)
            fileFilters->append("*." + str);
    dir->setNameFilters(*fileFilters);
    dir->setFilter(QDir::Files);

    count.clear();

    this->iconProvider()->setOptions(QFileIconProvider::DontUseCustomDirectoryIcons);
}

QHash<int, QByteArray> FSModel::roleNames() const
{
    // Start with base roles from QFileSystemModel
    QHash<int, QByteArray> roles = QFileSystemModel::roleNames();

    // Add your custom role(s)
    roles.insert(OverLimitRole, "overLimit");

    return roles;
}

bool FSModel::hasChildren(const QModelIndex &parent) const
{
    if (parent.column() > 0)
		return false;

	if (!parent.isValid()) // drives
		return true;

    // return false if item can't have children
	if (parent.flags() &  Qt::ItemNeverHasChildren) {
		return false;
	}

    const QString path = filePath(parent);
    /*  A cloud folder whose listing is itself still in the cloud (iCloud keeps
        directories dataless too): listing it here would fetch it from the server on
        the GUI thread. Show the expand arrow; expanding lists it asynchronously. */
    if (CloudRoots::isInCloudRoot(path) && CloudRoots::isDataless(path))
        return true;

    /*  ON A NETWORK SHARE, NEVER ON THE GUI THREAD. The view asks this for every row it
        lays out, again on every layout; one directory read per subfolder over SMB is a
        frozen window (it was: minutes, on a share of 142 folders). The arrow shows at
        once, the answer is read on the probe pool and cached, and childrenKnown makes
        the view take the arrows of the leaf folders away as the answers land. */
    if (isSlowPath(path)) {
        // the drive itself: opening it is the first time it is read
        if (slowRoots.contains(path)) return true;
        const auto it = subfolderCache.constFind(path);
        if (it != subfolderCache.constEnd()) return it.value();
        if (!subfolderPending.contains(path)) {
            subfolderPending.insert(path);
            static QThreadPool *pool = [] {
                auto *p = new QThreadPool;          // never destroyed: see CloudDownload
                p->setMaxThreadCount(4);
                return p;
            }();
            QPointer<FSModel> self(const_cast<FSModel*>(this));
            pool->start([self, path] {
                const bool has = FSModel::hasSubfolder(path);
                QMetaObject::invokeMethod(qApp, [self, path, has] {
                    if (!self) return;
                    self->subfolderPending.remove(path);
                    self->subfolderCache.insert(path, has);
                    emit self->childrenKnown();
                }, Qt::QueuedConnection);
            });
        }
        return true;
    }

	// return if at least one child exists
    return hasSubfolder(path);
}

void FSModel::fetchMore(const QModelIndex &parent)
{
    if (parent.isValid() && canFetchMore(parent)) {
        const QString path = filePath(parent);
        if (isSlowPath(path)) emit listingStarted(path);
    }
    QFileSystemModel::fetchMore(parent);
}

void FSModel::setSlowRoots(const QStringList &roots)
{
    slowRoots = roots;
}

bool FSModel::isSlowPath(const QString &path) const
{
    if (path.startsWith("//")) return true;                 // UNC (Windows)
    for (const QString &r : slowRoots)
        if (path == r || path.startsWith(r.endsWith('/') ? r : r + "/")) return true;
    return false;
}

bool FSModel::hasSubfolder(const QString &path)
{
#if defined(Q_OS_WIN)
    const std::wstring pattern =
        (QDir::toNativeSeparators(path) + (path.endsWith('/') ? "*" : "\\*")).toStdWString();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd,
                                FindExSearchLimitToDirectories, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        found = true;
    } while (!found && FindNextFileW(h, &fd));
    FindClose(h);
    return found;
#else
    const QByteArray dirPath = QFile::encodeName(path);
    DIR *d = opendir(dirPath.constData());
    if (!d) return false;
    bool found = false;
    while (!found) {
        const dirent *e = readdir(d);
        if (!e) break;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (e->d_type == DT_DIR) { found = true; break; }
        if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
            // the entry does not say: one stat (a link to a folder is a folder here)
            struct stat st;
            const QByteArray full = dirPath + '/' + e->d_name;
            if (stat(full.constData(), &st) == 0 && S_ISDIR(st.st_mode)) found = true;
        }
    }
    closedir(d);
    return found;
#endif
}

QStringList FSModel::entryNames(const QString &path, bool filesOnly)
{
    QStringList out;
#if defined(Q_OS_WIN)
    const std::wstring pattern =
        (QDir::toNativeSeparators(path) + (path.endsWith('/') ? "*" : "\\*")).toStdWString();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd,
                                FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (filesOnly && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        const QString n = QString::fromWCharArray(fd.cFileName);
        if (n != "." && n != "..") out << n;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(QFile::encodeName(path).constData());
    if (!d) return out;
    while (const dirent *e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (filesOnly && e->d_type == DT_DIR) continue;
        out << QFile::decodeName(e->d_name);
    }
    closedir(d);
#endif
    return out;
}

int FSModel::columnCount(const QModelIndex &parent) const
{
    // add a column for the image count
    return QFileSystemModel::columnCount(parent) + 1;
}

QVariant FSModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    // add header text for the additional image count column
    if (orientation == Qt::Horizontal && section == imageCountColumn)
    {
        if (role == Qt::DisplayRole) return QVariant("#");
        if (role == Qt::EditRole) return QVariant("#");
        return QVariant();
     }
     else
        return QFileSystemModel::headerData(section, orientation, role);
}

void FSModel::clearCount()
{
    count.clear();
}

void FSModel::updateCount(const QString &dPath)
{
    // remove count for folder dPath
    count.remove(dPath);

    // update data
    const QModelIndex idx = index(dPath, imageCountColumn);
    QList<int> roles;
    roles << Qt::DisplayRole;
    emit dataChanged(idx, idx, roles);
}

bool FSModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role == OverLimitRole) {
        QString path = filePath(index);
        if (value.toBool())
            maxRecursedRoots.append(path);
        else
            maxRecursedRoots.removeOne(path);
        emit dataChanged(index, index, {OverLimitRole});
        return true;
    }
    return QFileSystemModel::setData(index, value, role);
}

QVariant FSModel::data(const QModelIndex &index, int role) const
{
    if (index.column() == imageCountColumn /*&& showImageCount*/) {
        /*
        Return image count for each folder by looking it up in the QHash count which is
        built in FSTree::getImageCount and referenced here. This is much faster than
        performing the image count "on-the-fly" here, which causes scroll latency.

        If the folder has been recursed and exceeded maxExpandLimit, then the total
        images for all subfolders is showm. This is calculated by calling
        dm->recurseImageCount() and counting the images in the datamodel, which is much
        faster.
        */
        if (role == Qt::DisplayRole) {
            QString dPath = filePath(index);
            /*
            qDebug() << "FSModel::data"
                     << "isMaxRecurse =" << isMaxRecurse
                     << "maxRecursedRoots.contains(dPath) =" << maxRecursedRoots.contains(dPath)
                     << dPath; //*/

            if (isMaxRecurse && maxRecursedRoots.contains(dPath)) {
                return dm->recurseImageCount(dPath);
            }

            if (count.contains(dPath)) {
                return count.value(dPath);  // Return cached value
            }
            /*  ONE COUNT PER FOLDER. data() is asked on every repaint, and each used to
                start another ImageCounter for the same folder while the first was still
                counting -- harmless when a count takes a millisecond, dozens of threads
                all reading the same share when it takes seconds over the network. The
                ellipsis says a count is on its way. */
            if (countPending.contains(dPath)) return QString(QChar(0x2026));
            /*  NOT ON A SLOW NETWORK DRIVE: each visible folder is one more listing on a
                link the pictures need. Blank, and the tooltip says why. */
            if (NetDrives::instance().isSlow(dPath)) return QVariant();
            countPending.insert(dPath);

            // Cache folder eligible image count
            ImageCounter *worker = new ImageCounter(dPath, metadata, combineRawJpg, fileFilters,
                                                    nullptr, isSlowPath(dPath));
            connect(worker, &QThread::finished, worker, &QObject::deleteLater);

            connect(worker, &ImageCounter::countReady,
                    this, [this](const QString &path, int countValue)
            {
                // Convert 'this' from 'const FSModel*' to 'FSModel*'
                auto *nc = const_cast<FSModel*>(this);
                nc->countPending.remove(path);
                nc->count.insert(path, QString::number(countValue));

                QModelIndex srcIndex = nc->index(path, imageCountColumn);
                if (srcIndex.isValid()) {
                    emit nc->dataChanged(srcIndex, srcIndex, { Qt::DisplayRole });
                }

            });

            worker->start(QThread::LowPriority);
            return QString(QChar(0x2026));
        }

        if (role == Qt::TextAlignmentRole) {
            return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
        }

        if (role == Qt::ToolTipRole) {
            const QString dPath = filePath(index);
            if (!count.contains(dPath) && NetDrives::instance().isSlow(dPath))
                return tr("Images are not counted on a slow network drive.");
        }

        return QVariant();  // Show nothing until count is ready
    }

    // return tooltip for folder path
    if (index.column() == 0) {
        if (role == Qt::ToolTipRole) {
            return QFileSystemModel::data(index, QFileSystemModel::FilePathRole);
        }

        if (role == OverLimitRole) {
            QString path = filePath(index);
            return maxRecursedRoots.contains(path);
        }

        return QFileSystemModel::data(index, role);
    }

    return QVariant();
}

/*------------------------------------------------------------------------------
CLASS FSTree subclassing QTreeView
------------------------------------------------------------------------------*/

FSTree::FSTree(MW *mw, DataModel *dm, Metadata *metadata, QWidget *parent)
        : QTreeView(parent), delegate(new HoverDelegate(this))
{
    if (G::isLogger) G::log("FSTree::FSTree");
    this->mw = mw;
    this->dm = dm;
    this->metadata = metadata;
    fileFilters = new QStringList;
    dir = new QDir();
    viewport()->setObjectName("fsTreeViewPort");
    setObjectName("fsTree");

    // create model and filter
    createModel();

    // setup treeview
    for (int i = 1; i <= 3; ++i) {
        hideColumn(i);
    }

    setItemDelegate(delegate);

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

    setRootIsDecorated(true);
    setSortingEnabled(false);
    setHeaderHidden(true);
    sortByColumn(0, Qt::AscendingOrder);
    setIndentation(16);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);

    setMouseTracking(true);

    rapidClick.start();

    setAcceptDrops(true);
    setDragEnabled(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::InternalMove);

    QStringList *fileFilters = new QStringList;
    dir = new QDir();

    fileFilters->clear();
    foreach (const QString &str, metadata->supportedFormats)
            fileFilters->append("*." + str);
    dir->setNameFilters(*fileFilters);
    dir->setFilter(QDir::Files);

    // mouse wheel is spinning
    wheelTimer.setSingleShot(true);

    connect(&wheelTimer, &QTimer::timeout, this, &FSTree::wheelStopped);

    // prevent select next folder when a folder is moved to trash/recycle
    connect(fsModel, &QFileSystemModel::rowsAboutToBeRemoved,
            this, &FSTree::onRowsAboutToBeRemoved);

    // prevent expansion of folders where OverLimitRole is true
    connect(this, &QTreeView::expanded,
            this, &FSTree::onItemExpanded);

    // Repaint when hover changes: Lambda function to call update
    connect(delegate, &HoverDelegate::hoverChanged, this->viewport(), [this]() {
            this->viewport()->update();});

    setupFolderWatcher();

    /* Re-measure column 0 whenever the set of shown folder names may have changed, so a
       deep branch or a long name gets a horizontal scroll bar instead of eliding. */
    contentWidthTimer.setSingleShot(true);
    connect(&contentWidthTimer, &QTimer::timeout, this, &FSTree::updateContentWidth);
    connect(this, &QTreeView::expanded, this, &FSTree::scheduleContentWidth);
    connect(this, &QTreeView::collapsed, this, &FSTree::scheduleContentWidth);
    connect(fsFilter, &QAbstractItemModel::rowsInserted, this, &FSTree::scheduleContentWidth);
    connect(fsFilter, &QAbstractItemModel::rowsRemoved, this, &FSTree::scheduleContentWidth);
    connect(fsFilter, &QAbstractItemModel::layoutChanged, this, &FSTree::scheduleContentWidth);
    connect(fsFilter, &QAbstractItemModel::modelReset, this, &FSTree::scheduleContentWidth);
    connect(fsFilter, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &tl, const QModelIndex &br) {
        // the image count column updates constantly; only names matter here
        if (tl.column() <= 0 && br.column() >= 0) scheduleContentWidth();
    });
    scheduleContentWidth();

    isDebug = false;
}

FSTree::~FSTree() {}

void FSTree::createModel()
{
/*
    Create the model and filter in a separate function as it is also used to refresh
    the folders by deleting the model and re-creating it.
*/
    if (G::isLogger) G::log("FSTree::createModel");
    fsModel = new FSModel(this, *metadata, dm, combineRawJpg);
    fsModel->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Hidden);
    fsModel->setRootPath("");  //
    //fsModel->setRootPath(fsModel->myComputer().toString());

    readMountedDrives();

    /*  NETWORK SHARES ANSWER OFF THE GUI THREAD (FSModel::hasChildren): the answers
        arrive in bursts, one re-layout for each burst puts the expand arrows right. A
        share folder slow to list says so (onListingStarted). */
    childrenKnownTimer.setSingleShot(true);
    childrenKnownTimer.setInterval(150);
    connect(&childrenKnownTimer, &QTimer::timeout, this,
            [this] { scheduleDelayedItemsLayout(); });
    connect(fsModel, &FSModel::childrenKnown, this, [this] {
        if (!childrenKnownTimer.isActive()) childrenKnownTimer.start();
    });
    listingTimer.setInterval(500);
    connect(&listingTimer, &QTimer::timeout, this, &FSTree::onListingTick,
            Qt::UniqueConnection);
    connect(fsModel, &FSModel::listingStarted, this, &FSTree::onListingStarted);
    connect(fsModel, &QFileSystemModel::directoryLoaded, this, [this](const QString &p) {
        if (listingPending.remove(p) && listingPending.isEmpty()) onListingTick();
    });

    /*  The cloud drives as top-level rows beside "/" (File/fsroots.h). */
    fsRoots = new FSRoots(fsModel);
    fsRoots->setSourceModel(fsModel);
    fsRoots->setIconColor(G::cloudColor);
    fsRoots->setRoots(CloudRoots::roots());
    /*  The network drives the user added after them (Utilities/netdrives.h). Nothing on
        the network is looked for or touched here: the list is from settings, and what is
        mounted from the system's own table. */
    fsRoots->setNetworkIcon(style()->standardIcon(QStyle::SP_DriveNetIcon));
    fsRoots->setOfflineColor(G::disabledColor);

    fsFilter = new FSFilter(fsModel);
    fsFilter->setSourceModel(fsRoots);
    fsFilter->setSortRole(QFileSystemModel::FilePathRole);

    {
        NetDrives &drives = NetDrives::instance();
        drives.load(G::settings);
        refreshNetwork();
        applyNetDrives();
        connect(&drives, &NetDrives::changed, this, &FSTree::applyNetDrives,
                Qt::UniqueConnection);
        connect(&NetServers::instance(), &NetServers::connectFinished,
                this, &FSTree::onNetworkConnected, Qt::UniqueConnection);
        StartupTrace::Mark("FSTree: network drives listed");
    }

    // apply model to treeview
    setModel(fsFilter);

    QAbstractFileIconProvider *iconProvider = fsModel->iconProvider();
    QIcon icon = fsModel->iconProvider()->icon(QFileIconProvider::Folder);
    // qDebug() << icon(QFileInfo(QDir::currentPath()));
}

void FSTree::refreshModel()
{
/*
    Most common use is to refresh the folder panel after inserting a USB connected
    media card.
*/
    if (G::isLogger) G::log("FSTree::refreshModel");
    // qDebug() << "FSTree::refreshModel";
    readMountedDrives();
    refreshCloudRoots();
    refreshNetwork();
    fsModel->clearCount();
    fsFilter->refresh();
    setFocus();
    scheduleWatchResync();
    // select(currentFolderPath());
}

void FSTree::refreshCloudRoots()
{
    if (G::isLogger) G::log("FSTree::refreshCloudRoots");
    CloudRoots::refresh();
    fsRoots->setRoots(CloudRoots::roots());
}

void FSTree::refreshNetwork()
{
    QElapsedTimer t;
    t.start();
    // applyNetDrives follows when this changes anything (NetDrives::changed)
    NetDrives::instance().setMounts(NetServers::instance().shares());
    if (t.elapsed() > 50)
        G::issue("Comment", "Reading the network drives took "
                 + QString::number(t.elapsed()) + " ms", "FSTree::refreshNetwork");
}

void FSTree::applyNetDrives()
{
/*
    Show the network drives as NetDrives has them. A drive is a folder in the tree only
    once the user has opened it in this session (openedNetDrives); until then, and when it
    is not mounted, it is a dimmed row with nothing behind it. Every mounted share that is
    not shown as a folder is kept out of its place under /Volumes too.
*/
    if (!fsRoots || !fsFilter) return;
    QList<FSRoots::NetDrive> rows;
    QStringList hidden = NetDrives::instance().hiddenPaths();
    for (const NetDrives::Drive &d : NetDrives::instance().drives()) {
        if (!d.isConnected()) openedNetDrives.remove(d.key());
        const bool shown = isNetDriveShown(d);
        if (d.isConnected() && !shown) hidden << d.path;
        QString tip = tr("%1 on %2").arg(d.share, d.computer);
        if (shown) tip += "\n" + QDir::toNativeSeparators(d.path);
        tip += "\n" + NetDrives::speedText(d.mbps, d.speed);
        if (!shown) tip += "\n" + tr("Not connected. Click to connect.");
        rows << FSRoots::NetDrive{d.key(), d.title(), shown ? d.path : QString(), tip};
    }
    fsModel->setSlowRoots(NetDrives::instance().mountPaths());
    fsFilter->setHiddenMounts(hidden);
    fsRoots->setNetwork(rows);
    viewport()->update();                   // the counts follow a drive's speed
}

QString FSTree::networkPlaceOf(const QString &path) const
{
    return NetServers::instance().serverOf(path);
}

void FSTree::onListingStarted(const QString &path)
{
/*
    A FOLDER ON A NETWORK SHARE IS BEING LISTED (FSModel::fetchMore). QFileSystemModel
    lists it on its own thread, stat'ing every entry -- over SMB about 7 ms each, so a
    folder of 3,000 images takes ~20 s to show its subfolders. The window stays live,
    but an opened folder that shows nothing must say why: after half a second a popup
    names the folder and the computer, with the seconds, until directoryLoaded says it
    is done (reset LAST). A listing that never finishes is told, not left spinning.
*/
    QElapsedTimer t;
    t.start();
    listingPending.insert(path, t);
    if (!listingTimer.isActive()) listingTimer.start();
}

bool FSTree::cancelListings()
{
    if (listingPending.isEmpty()) return false;
    const QStringList paths = listingPending.keys();
    listingPending.clear();
    for (const QString &p : paths) {
        const QModelIndex v = viewIndexOf(p);
        if (v.isValid()) collapse(v);
    }
    onListingTick();                        // stops the tick and resets the popup, LAST
    return true;
}

void FSTree::onListingTick()
{
    constexpr qint64 kShowAfterMs = 500;
    constexpr qint64 kGiveUpMs = 120000;
    if (listingPending.isEmpty()) {
        listingTimer.stop();
        if (listingPopupShown && G::popup) G::popup->reset();
        listingPopupShown = false;
        return;
    }
    QString oldest;
    qint64 age = -1;
    for (auto it = listingPending.cbegin(); it != listingPending.cend(); ++it) {
        if (it.value().elapsed() > age) { age = it.value().elapsed(); oldest = it.key(); }
    }
    if (age >= kGiveUpMs) {
        listingPending.remove(oldest);
        const QString where = networkPlaceOf(oldest);
        G::issue("Warning", "Listing the folders did not finish in "
                 + QString::number(kGiveUpMs / 1000) + " s", "FSTree::onListingTick",
                 -1, oldest);
        if (G::popup) {
            G::popup->reset();
            G::popup->showPopup(tr("%1 on %2 did not answer in %3 seconds.\n"
                                   "Its folders may be incomplete.")
                                    .arg(QDir(oldest).dirName(), where)
                                    .arg(kGiveUpMs / 1000), 6000);
        }
        listingPopupShown = false;
        return;
    }
    if (age < kShowAfterMs || !G::popup) return;
    QString text = tr("Reading the folders in %1 on %2 ... %3 s")
                       .arg(QDir(oldest).dirName(), networkPlaceOf(oldest))
                       .arg(age / 1000);
    if (listingPending.size() > 1)
        text += tr("\n(%1 folders)").arg(listingPending.size());
    text += "\n" + tr("Press Esc to stop.");
    G::popup->showPopupNow(text, 0, true, 0.75);
    listingPopupShown = true;
}

QString FSTree::netDriveAt(const QModelIndex &viewIndex) const
{
    if (!viewIndex.isValid() || viewIndex.model() != fsFilter) return QString();
    return fsRoots->netDriveKey(fsFilter->mapToSource(viewIndex.sibling(viewIndex.row(), 0)));
}

void FSTree::openNetDrive(const QString &key)
{
    if (G::isLogger) G::log("FSTree::openNetDrive", key);
    refreshNetwork();                       // it may have been connected elsewhere
    const NetDrives::Drive d = NetDrives::instance().drive(key);
    if (d.share.isEmpty()) return;
    if (d.isConnected()) {
        /*  MOUNTED, BUT ITS COMPUTER MAY BE ASLEEP: the first question asked of it then
            waits for many seconds. Asked on a pool thread, under a popup, and the drive
            is opened when it answers. */
        if (netDriveOpening == key) return;             // clicked again while waiting
        netDriveOpening = key;
        if (G::popup)
            G::popup->showPopupNow(tr("Opening %1 on %2 ...").arg(d.share, d.computer),
                                   0, true, 0.75);
        QPointer<FSTree> self(this);
        QThreadPool::globalInstance()->start([self, d] {
            const bool there = QFileInfo::exists(d.path);
            QMetaObject::invokeMethod(qApp, [self, d, there] {
                if (!self) return;
                self->netDriveOpening.clear();
                if (G::popup) G::popup->reset();
                if (there) {
                    self->select(d.path, "", "FSTree::openNetDrive");
                    return;
                }
                G::issue("Warning", "The network drive did not answer",
                         "FSTree::openNetDrive", -1, d.path);
                if (G::popup)
                    G::popup->showPopup(tr("%1 on %2 did not answer.\nCheck that the "
                                           "computer is awake, then try again.")
                                            .arg(d.share, d.computer), 6000);
            }, Qt::QueuedConnection);
        });
        return;
    }
    connectToServer({d.computer, d.host}, d.share);
}

void FSTree::addNetDrive(const NetServers::Share &share)
{
    NetDrives::instance().add(share);
    openNetDrive(NetDrives::key(share.server, share.name));
}

void FSTree::connectToServer(const NetServers::Server &server, const QString &share)
{
    if (G::isLogger) G::log("FSTree::connectToServer", server.name + " " + share);
    sharesBefore = NetDrives::instance().mountPaths();
    NetServers::instance().connectTo(server, share, this);
}

void FSTree::onNetworkConnected(const QString &serverName, bool ok, const QString &path,
                                const QString &)
{
/*
    A connection ended (NetServers::done tells the user about a failure, and a drive that
    did not connect stays dimmed). What it mounted is found in the mount table: the path
    the system named, and whatever appeared on that computer since the connection began --
    macOS lets several shares be chosen at once, and Linux's gio does not say where it
    mounted. Each is added, if it was not, and the first is opened and LOADED.
*/
    refreshNetwork();
    if (!ok) return;
    const QString server = NetServers::matchKey(serverName);
    QList<NetServers::Share> connected;
    for (const NetServers::Share &s : NetServers::instance().shares()) {
        const bool isNew = !sharesBefore.contains(s.path)
                           && NetServers::matchKey(s.server) == server;
        if (s.path == path) connected.prepend(s);
        else if (isNew) connected.append(s);
    }
    if (connected.isEmpty()) {
        /*  Said to have connected, and nothing is there: never silent. */
        G::issue("Warning", "Connected, but no shared folder was found",
                 "FSTree::onNetworkConnected", -1, serverName);
        const QString msg = tr("Connected to %1, but no shared folder was found.")
                                .arg(serverName);
        // after NetServers::done has reset the popup it held
        QTimer::singleShot(0, this, [msg] { if (G::popup) G::popup->showPopup(msg, 4000); });
        return;
    }
    for (const NetServers::Share &s : std::as_const(connected)) NetDrives::instance().add(s);
    select(connected.first().path, "", "FSTree::onNetworkConnected");
}

QModelIndex FSTree::viewIndexOf(const QModelIndex &modelIndex) const
{
    return fsFilter->mapFromSource(fsRoots->mapFromSource(modelIndex));
}

QModelIndex FSTree::viewIndexOf(const QString &folderPath) const
{
    return viewIndexOf(fsModel->index(folderPath));
}

QModelIndex FSTree::modelIndexOf(const QModelIndex &viewIndex) const
{
    return fsRoots->mapToSource(fsFilter->mapToSource(viewIndex));
}

bool FSTree::createFolder(QString parentFolder)
{
/*
    Create a new subfolder in parentFolder (the folder under the right mouse click when
    the context menu "Create folder in ..." was triggered). A dialog asks for the new
    folder name. On success the tree is refreshed, parentFolder is expanded and the new
    folder is scrolled into view. The new folder is NOT selected, so the datamodel is not
    reloaded. Returns true if the folder was created.
*/
    if (G::isLogger) G::log("FSTree::createFolder", parentFolder);

    QFileInfo parentInfo(parentFolder);
    QString parentName = parentInfo.fileName();
    if (parentFolder.isEmpty() || !parentInfo.isDir()) {
        G::popup->showPopup("Cannot create folder: parent folder not found.", 2000);
        return false;
    }
    if (!parentInfo.isWritable()) {
        G::popup->showPopup("Cannot create folder: " +
                            Utilities::enquote(parentName) +
                            " is read-only.", 2500);
        return false;
    }

    QString title = "Create Folder";
    QString label = "New folder name in " + Utilities::enquote(parentName) + ":";
    QString name = "untitled folder";
    while (true) {
        bool ok = false;
        name = InputBox::getText(this, title, label, QLineEdit::Normal, name, &ok);
        if (!ok) return false;                  // cancelled
        name = name.trimmed();

        QString problem;
        static const QRegularExpression illegal(R"([/\\:*?"<>|])");
        if (name.isEmpty()) problem = "The folder name cannot be empty.";
        else if (name == "." || name == "..") problem = "That name is reserved.";
        else if (name.contains(illegal))
            problem = "The folder name cannot contain any of  / \\ : * ? \" < > |";
        else if (QFileInfo::exists(QDir(parentFolder).filePath(name)))
            problem = Utilities::enquote(name) + " already exists in " +
                      Utilities::enquote(parentName) + ".";
        if (problem.isEmpty()) break;
        // re-ask with the problem shown in the dialog
        label = problem + "\n\nNew folder name in " +
                Utilities::enquote(parentName) + ":";
    }

    QString newPath = QDir(parentFolder).filePath(name);
    if (!QDir(parentFolder).mkdir(name)) {
        G::popup->showPopup("Failed to create folder " + Utilities::enquote(newPath), 2500);
        return false;
    }

    // show the new folder
    refreshModel();
    QModelIndex parentIdx = viewIndexOf(parentFolder);
    if (parentIdx.isValid()) expand(parentIdx);
    QModelIndex newIdx = viewIndexOf(newPath);
    if (newIdx.isValid()) scrollTo(newIdx, QAbstractItemView::EnsureVisible);

    emit status(false, "Created folder " + newPath, "FSTree::createFolder");
    return true;
}

bool FSTree::isShowImageCount()
{
    if (G::isLogger) G::log("FSTree::isShowImageCount");
    return fsModel->showImageCount;
}

bool FSTree::isAnyExpanded() const
{
    /* True if any top-level folder in the tree is expanded.  Used to enable/disable
       the "Collapse all folders" action: when nothing is expanded the tree is already
       collapsed and the action is meaningless. */
    QAbstractItemModel *m = model();
    if (m == nullptr) return false;
    const QModelIndex root = rootIndex();
    const int rows = m->rowCount(root);
    for (int r = 0; r < rows; ++r) {
        if (isExpanded(m->index(r, 0, root))) return true;
    }
    return false;
}

int FSTree::imageCount(QString path)
{
    QModelIndex idx0 = viewIndexOf(path);
    int row = idx0.row();
    int col = fsModel->imageCountColumn;
    QModelIndex par = idx0.parent();
    QModelIndex idx4 = fsFilter->index(row, col, par);
    int count = idx4.data().toInt();
    // qDebug() << row << col << idx0.data() << idx4.data().toString() << idx0 << idx4;
    return count;
}

void FSTree::updateCount()
{
/*
    Updates all visible image counts.
    Forces repaint of the image count column by emitting dataChanged
    on visible rows. This ensures the count is shown without requiring
    hover or scroll.
*/
    if (G::isLogger) G::log("FSTree::updateCount");

    fsModel->clearCount();
    fsFilter->refresh();

    // Force update on visible rows
    const int countCol = fsModel->imageCountColumn;

    int y = 0;
    while (y < viewport()->height()) {
        QModelIndex visualIndex = indexAt(QPoint(0, y));
        if (!visualIndex.isValid()) break;

        QModelIndex countIndex = fsFilter->index(
            visualIndex.row(), countCol, visualIndex.parent());

        if (countIndex.isValid()) {
            QModelIndex srcIndex = modelIndexOf(countIndex);
            emit fsModel->dataChanged(srcIndex, srcIndex, { Qt::DisplayRole });
        }

        y += rowHeight(visualIndex);
    }

    viewport()->update();
    updateGeometries();
}

void FSTree::updateAFolderCount(const QString &dPath)
{
/*
    Updates image count for the dPath folder
*/
    fsModel->updateCount(dPath);
}

void FSTree::setupFolderWatcher()
{
/*
    Auto-refresh the folder tree when subfolders are added or removed on disk
    (e.g. in Finder/Explorer) without requiring a manual Refresh.

    QFileSystemWatcher is the cross-platform Qt wrapper over the native facility on
    each OS (FSEvents/kqueue on macOS, ReadDirectoryChangesW on Windows, inotify on
    Linux).  It only reports paths that are explicitly registered, so rather than
    watch the whole filesystem we watch just the directories currently visible in
    the viewport.  updateWatchedFolders() keeps that set in sync as the user scrolls,
    expands/collapses, selects or resizes.

    Two debounce timers coalesce bursts:
      - watchResyncTimer: many scroll/expand events -> one watch-set rebuild.
      - watchRefreshTimer: one user action (e.g. copying several folders) can fire
        many directoryChanged signals -> one tree refresh.
*/
    if (G::isLogger) G::log("FSTree::setupFolderWatcher");

    watchResyncTimer.setSingleShot(true);
    watchRefreshTimer.setSingleShot(true);

    connect(&folderWatcher, &QFileSystemWatcher::directoryChanged,
            this, &FSTree::onWatchedDirectoryChanged);

    connect(&watchResyncTimer, &QTimer::timeout,
            this, &FSTree::updateWatchedFolders);

    connect(&watchRefreshTimer, &QTimer::timeout, this, [this]() {
        /* A watched folder's contents changed: refresh decorations (FSFilter::refresh
           re-queries the live FSModel::hasChildren so dropdown decorations appear or
           disappear) and re-sync the watch set, since newly created subfolders may
           now be visible. */
        fsFilter->refresh();
        updateWatchedFolders();
    });

    /* Re-sync the watch set whenever the set of visible folders may have changed. */
    connect(verticalScrollBar(), &QScrollBar::valueChanged,
            this, &FSTree::scheduleWatchResync);
    connect(this, &QTreeView::expanded, this, &FSTree::scheduleWatchResync);
    connect(this, &QTreeView::collapsed, this, &FSTree::scheduleWatchResync);

    /* Build the initial watch set once the tree is first laid out. */
    scheduleWatchResync();
}

void FSTree::scheduleWatchResync()
{
/*
    Debounced request to rebuild the watch set.  Restarting a single-shot timer
    coalesces rapid scroll/expand/selection bursts into one updateWatchedFolders().
*/
    watchResyncTimer.start(150);
}

QStringList FSTree::visibleFolderPaths() const
{
/*
    Returns the folder paths for the rows currently visible in the viewport, walking
    top to bottom one row height at a time (same approach as updateCount()).
*/
    QStringList paths;
    const int h = viewport()->height();
    int y = 0;
    while (y < h) {
        QModelIndex idx = indexAt(QPoint(0, y));
        if (!idx.isValid()) break;
        const QString p = idx.data(QFileSystemModel::FilePathRole).toString();
        /*  NOT A FOLDER ON A NETWORK SHARE. Qt's FSEvents engine stats its watched
            folders again on every event under them, holding its lock throughout --
            over SMB a round trip each, so it kept the lock for seconds at a time and
            removePaths, on the GUI thread, waited on it: the beachball sampled on
            2026-12-16 (FSTree::updateWatchedFolders -> QFseventsFileSystemWatcherEngine
            ::removePaths -> lockInternal, while its queue sat in checkDir -> stat).
            FSEvents does not see changes made on the server anyway; Refresh does. */
        if (!p.isEmpty() && !paths.contains(p) && !(fsModel && fsModel->isSlowPath(p)))
            paths << p;
        const int rh = rowHeight(idx);
        if (rh <= 0) break;             // guard against a zero-height row (infinite loop)
        y += rh;
    }
    return paths;
}

void FSTree::updateWatchedFolders()
{
/*
    Diff the desired watch set (currently visible folders) against what is already
    watched and apply only the delta, so we avoid needless add/remove churn.
*/
    if (G::isLogger) G::log("FSTree::updateWatchedFolders");

    const QStringList wanted = visibleFolderPaths();
    const QStringList current = folderWatcher.directories();

    QStringList toRemove;
    for (const QString &p : current)
        if (!wanted.contains(p)) toRemove << p;
    if (!toRemove.isEmpty()) folderWatcher.removePaths(toRemove);

    QStringList toAdd;
    for (const QString &p : wanted)
        if (!current.contains(p)) toAdd << p;
    if (!toAdd.isEmpty()) {
        /* addPaths returns those it could NOT watch (a removed folder, or the per-process
           watch limit, usually on Linux): their changes are not seen until a refresh. */
        const QStringList notWatched = folderWatcher.addPaths(toAdd);
        if (!notWatched.isEmpty())
            G::issueDedup("Info", "Folders panel: some folders are not watched for changes",
                          "FSTree::updateWatchedFolders", -1, notWatched.first());
    }
}

void FSTree::onWatchedDirectoryChanged(const QString &path)
{
/*
    A watched folder's immediate contents changed (subfolder added/removed/renamed).
    Debounce the refresh so a burst of changes collapses into one update.
*/
    if (G::isLogger) G::log("FSTree::onWatchedDirectoryChanged", path);
    watchRefreshTimer.start(300);
}

void FSTree::setShowImageCount(bool showImageCount)
{
    fsModel->showImageCount = showImageCount;
}

bool FSTree::isItemVisible(const QModelIndex idx)
{
    QRect itemRect = visualRect(idx);
    QRect viewRect = viewport()->rect();

    return viewRect.intersects(itemRect) && itemRect.isValid();
}

void FSTree::scrollToCurrent()
{
/*

*/
    if (G::isLogger)
        G::log("FSTree::scrollToCurrent");

    QModelIndex idx = getCurrentIndex();

    if (!idx.isValid()) return;
    if (isItemVisible(idx)) return;

    scrollTo(idx, QAbstractItemView::PositionAtCenter);
}

bool FSTree::addFolderToSelection(const QString &folderPath, bool recurse)
{
/*
    The Cmd-click toggle-add, from code: FolderOp::Add with resetDataModel false (never
    refused -- it loses no picks), and the highlight added to the existing selection. A
    recursive root selects its subtree too, as an Opt-click does, without clearing what
    is already selected.
*/
    if (G::isLogger) G::log("FSTree::addFolderToSelection", folderPath);
    if (folderPath.isEmpty() || !QDir(folderPath).exists()) return false;
    if (!emitFolderSelectionChange(folderPath, G::FolderOp::Add, false, recurse))
        return false;
    if (recurse) selectRecursively(folderPath);
    else {
        const QModelIndex index = viewIndexOf(folderPath);
        selectionModel()->select(index, QItemSelectionModel::Select
                                            | QItemSelectionModel::Rows);
    }
    return true;
}

void FSTree::scrollToCurrentWhenLoaded(const QString &folderPath, int windowMs)
{
/*
    AT STARTUP ONE SCROLL IS NOT ENOUGH. QFileSystemModel lists directories on its own
    thread: FSTree::select makes the target's index at once, but its siblings -- and its
    ancestors' siblings -- are inserted as their listings arrive, after any scroll made
    now, and they push the selected folder back out of view. The reopened folder
    ("Reopen as it was left") loaded and was highlighted, but the tree stayed at the top.

    So re-centre each time a directory on the folder's path finishes loading
    (directoryLoaded), for a bounded window; scrollToCurrent does nothing once the item
    is visible. The window ends the connection so a later listing -- the user browsing
    elsewhere -- never drags the tree back.
*/
    if (G::isLogger) G::log("FSTree::scrollToCurrentWhenLoaded", folderPath);
    if (folderPath.isEmpty()) return;
    const QString target = QDir::cleanPath(folderPath);
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(fsModel, &QFileSystemModel::directoryLoaded, this,
                    [this, target](const QString &loaded){
        const QString dir = QDir::cleanPath(loaded);
        const bool onPath = target == dir || target.startsWith(dir + "/")
                            || dir == "/";
        if (!onPath) return;
        // after the rows the listing inserted have been laid out
        QTimer::singleShot(0, this, [this]{ scrollToCurrent(); });
    });
    QTimer::singleShot(windowMs, this, [this, conn]{
        disconnect(*conn);
        scrollToCurrent();
    });
    scrollToCurrent();
}

bool FSTree::select(QString folderPath , QString modifier, QString src)
{
    if (G::isLogger || G::isFlowLogger) {
        G::log();
        G::log("FSTree::select", folderPath);
    }
    // qDebug() << "FSTree::select" << dirPath;

    if (folderPath == "") return false;

    selectSrc = src;
    /*  A FOLDER ON A NETWORK DRIVE (a drive clicked, a bookmark): the user asked for it,
        so its drive is opened, and added when it was not -- the tree has no row for it
        otherwise. */
    const NetServers::Share share = NetDrives::instance().shareOf(folderPath);
    if (!share.path.isEmpty()) {
        const QString key = NetDrives::key(share.server, share.name);
        const bool known = NetDrives::instance().contains(key);
        const bool opened = openedNetDrives.contains(key);
        openedNetDrives.insert(key);
        if (!known) NetDrives::instance().add(share);           // -> applyNetDrives
        else if (!opened) applyNetDrives();
        if (!known && src != "FSTree::onNetworkConnected" && G::popup)
            G::popup->showPopup(tr("%1 on %2 was added to Folders.")
                                    .arg(share.name, share.server), 3000);
    }
    QDir test(folderPath);
    if (!test.exists()) {
        G::popup->showPopup("The folder path " + folderPath + " was not found.", 2000);
        return false;
    }

    bool recurse = false;
    bool resetDataModel = false;
    QPersistentModelIndex index = viewIndexOf(folderPath);

    /*  THE HIGHLIGHT IS SET AFTER THE EMIT on all three branches, so a refused change must
        return before touching it -- otherwise the tree would show the folder MW declined to
        load.  refuseFolderChange has already restored the previous selection. */
    if (modifier == "" || modifier == "None") {
        resetDataModel = true;
        recurse = false;
        if (!emitFolderSelectionChange(folderPath, G::FolderOp::Add, resetDataModel, recurse))
            return false;
        setCurrentIndex(index);
        // scrollToCurrent();
        selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        return true;
    }

    if (modifier == "Recurse") {
        resetDataModel = true;
        recurse = true;
        if (!emitFolderSelectionChange(folderPath, G::FolderOp::Add, resetDataModel, recurse))
            return false;
        setCurrentIndex(index);
        // scrollToCurrent();
        selectionModel()->clearSelection();
        selectRecursively(folderPath);
        return true;
    }

    if (modifier == "USBDrive") {
        resetDataModel = true;
        recurse = true;
        if (!emitFolderSelectionChange(folderPath, G::FolderOp::Add, resetDataModel, recurse))
            return false;
        setCurrentIndex(index);
        // scrollToCurrent();
        selectionModel()->clearSelection();
        selectRecursively(folderPath);
        setExpanded(index, false);
        return true;
    }

    return false;
}

void FSTree::clearFolderOverLimit()
{
    // qDebug() << "FSTree::clearFolderOverLimit";
    for (QString folderPath : fsModel->maxRecursedRoots) {
        const QModelIndex src = fsModel->index(folderPath);
        if (!src.isValid()) continue;
        fsModel->setData(src, false, FSModel::OverLimitRole);
    }
    fsModel->maxRecursedRoots.clear();
    fsModel->isMaxRecurse = false;
}

void FSTree::markFolderOverLimit(const QString& folderPath, bool on)
{
    if (G::stop) return;

    const QModelIndex src = fsModel->index(folderPath);
    if (!src.isValid()) return;

    fsModel->setData(src, on, FSModel::OverLimitRole);  // highlight flag
    delegate->setOverLimitTextColor(overLimitColor);
    const QModelIndex idx = viewIndexOf(src);
    if (idx.isValid()) viewport()->update(visualRect(idx));
    fsModel->isMaxRecurse = true;
    /*
    qDebug() << "FSTree::markFolderOverLimit overLimitColor ="
             << overLimitColor
             // << idx
             // << visualRect(idx)
             << folderPath; //*/

}

bool FSTree::isSubDirsOverLimit(const QString &root, int hardCap)
{
    if (G::isLogger)
        G::log("FSTree::countSubdirsFast", root);

    int count = 0;
    QStack<QString> stack;
    stack.push(root);

    while (!stack.isEmpty()) {
        if (G::stop || count > hardCap)
            break;

        const QString path = stack.pop();
        QDir dir(path);
        const QFileInfoList subdirs = dir.entryInfoList(QDir::Dirs |
                                      QDir::NoDotAndDotDot |
                                      QDir::NoSymLinks);


        for (const QFileInfo &fi : subdirs) {
            if (G::stop || ++count > hardCap)
                return true;

            stack.push(fi.absoluteFilePath());
        }
    }
    return false;
}

void FSTree::selectRecursively(QString folderPath, bool toggle)
{
    if (G::isLogger)
        G::log("FSTree::selectRecursively", folderPath);

    // disable heavy UI bits
    setShowImageCount(false);

    // Too many subfolders: just select root folder and mark orange
    if (isSubDirsOverLimit(folderPath, maxExpandLimit)) {
        fsModel->isMaxRecurse = true;
        fsModel->maxRecursedRoots.append(folderPath);
        markFolderOverLimit(folderPath, true);
        QPersistentModelIndex index = viewIndexOf(folderPath);
        selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        setShowImageCount(true);
        return;
    }

    // Proceed to expansion and selection only if below limit
    QStringList recursedFolders;
    recursedFolders.append(folderPath);

    QDirIterator it(folderPath, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();

        const QFileInfo fi = it.fileInfo();
        if (!fi.isDir()) continue;

        QString dPath = fi.absoluteFilePath();
        recursedFolders.append(dPath);
        QPersistentModelIndex index = viewIndexOf(dPath);
        selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    }

    for (const QString &path : recursedFolders) {

        QModelIndex index = viewIndexOf(path);
        if (toggle)
            selectionModel()->select(index, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
        else
            selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }

    setShowImageCount(true);
}

QStringList FSTree::selectVisibleBetween(const QModelIndex &idx1, const QModelIndex &idx2, bool recurse)
{
    QList<QPersistentModelIndex> visibleIndexes;
    QStringList visibleFolders;

    if (!idx1.isValid() || !idx2.isValid()) {
        return visibleFolders;
    }

    // Get the top and bottom visual rectangles
    QRect topRect = visualRect(idx1);
    QRect bottomRect = visualRect(idx2);

    // Ensure idx1 is above idx2
    if (topRect.top() > bottomRect.top()) {
        std::swap(topRect, bottomRect);
    }

    // Calculate row height based on the distance between the top and bottom of the topRect
    int rowHeight = topRect.height();

    // Calculate the starting and ending Y positions
    int yStart = topRect.top();
    int yEnd = bottomRect.bottom();

    // Iterate through each row within the viewport rectangle range
    for (int y = yStart; y <= yEnd; y += rowHeight) {
        QPoint pointInRow(viewport()->rect().left(), y);
        QModelIndex index = indexAt(pointInRow);

        // Check if the index is valid, then create an index in column 0
        if (index.isValid()) {
            QModelIndex idx0 = index.siblingAtColumn(0);
            visibleIndexes.append(idx0);

        }
    }

    // Select the unselected indexes
    for (const QPersistentModelIndex &index : visibleIndexes) {
        if (!index.isValid()) continue;
        if (!selectionModel()->isSelected(index)) {
            selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
            visibleFolders.append(index.data(QFileSystemModel::FilePathRole).toString());
        }
    }

    // Recurse
    if (recurse) {
        // setShowImageCount(false);   // improve performance
        for (const QPersistentModelIndex &index : visibleIndexes) {
            if (!index.isValid()) continue;
            G::log("FSTree::selectVisibleBetween  Recurse folder", index.data().toString());
            if (recurse) {
                QString folderPath = index.data(QFileSystemModel::FilePathRole).toString();
                selectRecursively(folderPath);
            }
        }
        // setShowImageCount(true);
    }

    return visibleFolders;
}

QModelIndex FSTree::getCurrentIndex()
{
/*
    Used by scrollToCurrent
*/
    if (G::isLogger) G::log("FSTree::getCurrentIndex");
    QModelIndex idx;
    if (selectedIndexes().size() > 0)
        idx = selectedIndexes().first();
    else idx = fsModel->index(-1, -1, QModelIndex());
    return idx;
}

QString FSTree::currentFolderPath()
{
/*
    Used by MW::addNewBookmarkFromMenu
*/
    if (G::isLogger) G::log("FSTree::getCurrentIndex");
    return getCurrentIndex().data(QFileSystemModel::FilePathRole).toString();
}

QStringList FSTree::selectedFolderPaths() const
{
/*
    Used by toggle folder in mousePressEvent
*/
    QStringList selectedFolderPaths;
    QItemSelectionModel *selectionModel = this->selectionModel();

    if (!selectionModel) {
        return selectedFolderPaths; // Return an empty list if there's no selection model
    }

    // Get all selected indexes from the selection model
    QModelIndexList selectedIndexes = selectionModel->selectedRows();

    // Iterate over the selected indexes and extract the folder paths
    for (const QModelIndex &index : selectedIndexes) {
        QString folderPath = index.data(QFileSystemModel::FilePathRole).toString();
        selectedFolderPaths.append(folderPath);
    }

    return selectedFolderPaths;
}

bool FSTree::emitFolderSelectionChange(const QString &dPath, G::FolderOp op,
                                       bool resetDataModel, bool recurse)
{
/*
    Emit folderSelectionChange and report whether MW ACCEPTED it.

    MW::folderSelectionChange may refuse a change by calling refuseFolderChange.  The
    connection is direct -- same thread, no queue -- so that has already happened by the
    time emit returns and the answer is simply a flag read.  (Nothing refuses today: the
    one refuser, the un-ingested picks warning, went when picks became saved as they are
    made, 2026-11-02.  The mechanism is kept for the next one.)

    EVERY EMITTER IN THIS CLASS GOES THROUGH HERE, because they move the tree highlight on
    both sides of the emit: mousePressEvent chains to QTreeView (which selects) BEFORE
    emitting, while select() sets the current index and selects AFTER.  A refusal has to
    stop both, or the tree ends up highlighting a folder the datamodel never loaded.
*/
    folderChangeRefused = false;
    emit folderSelectionChange(dPath, op, resetDataModel, recurse);
    return !folderChangeRefused;
}

void FSTree::refuseFolderChange(const QStringList &loadedFolders)
{
/*
    MW's answer when it will not load the folder just asked for.  Restores the highlight to
    what the datamodel holds and records the refusal for emitFolderSelectionChange.
*/
    if (G::isLogger) G::log("FSTree::refuseFolderChange");
    folderChangeRefused = true;
    syncSelectionToFolders(loadedFolders);
    /*  THE REFUSAL WAS DECIDED IN A MODAL DIALOG, and when that dialog opens from inside
        mousePressEvent the view may never see the matching release.  QTreeView entered
        DragSelectingState on the press, and left there it rubber-band selects on the next
        mouse move over the tree.  Put it back to NoState rather than rely on a release. */
    setState(QAbstractItemView::NoState);
}

void FSTree::syncSelectionToFolders(const QStringList &folderPaths)
{
/*
    Restore the tree highlight to the folders currently in the datamodel.  Needed because
    mousePressEvent chains to QTreeView (which moves the highlight) BEFORE it emits
    folderSelectionChange, so a folder change that MW then refuses leaves the tree
    pointing at a folder that was never loaded.

    Selecting here is safe: FSTree::selectionChanged only reschedules the folder watch, so
    nothing in this re-selects, re-loads or re-emits.
*/
    if (G::isLogger) G::log("FSTree::syncSelectionToFolders");

    QItemSelectionModel *sm = selectionModel();
    if (!sm) return;

    sm->clearSelection();
    if (folderPaths.isEmpty()) {
        sm->setCurrentIndex(QModelIndex(), QItemSelectionModel::NoUpdate);
        return;
    }

    QModelIndex first;
    for (const QString &folderPath : folderPaths) {
        const QModelIndex idx = viewIndexOf(folderPath);
        if (!idx.isValid()) continue;
        if (!first.isValid()) first = idx;
        sm->select(idx, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    /*  NoUpdate, and through the selection model rather than QAbstractItemView: the view's
        setCurrentIndex applies its own selection command, which for an extended-selection
        tree is ClearAndSelect -- it would throw away the other folders just selected. */
    if (first.isValid()) sm->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
}

void FSTree::onRowsAboutToBeRemoved(const QModelIndex &parent, int start, int end)
{
    // prevent select next folder when a folder is moved to trash/recycle

    // Q_UNUSED(parent)
    // Q_UNUSED(start)
    // Q_UNUSED(end)

    QString toBeRemoved = fsModel->index(start, 0, parent).data(QFileSystemModel::FilePathRole).toString();

    /*
    qDebug() << "FSTree::onRowsAboutToBeRemoved"
             << "Current folder =" << currentFolderPath()
             << "Current FSTree folder =" << this->currentIndex().data().toString()
             << "parent =" << parent
             << "start =" << start
             << "end =" << end
             << "To be deleted folder =" << toBeRemoved
        ; //*/

    // Clear the selection to prevent automatic selection of the next folder
    if (selectedFolderPaths().contains(toBeRemoved)) {
        // qDebug() << "FSTree::onRowsAboutToBeRemoved clear selection";
        clearSelection();
        setCurrentIndex(QModelIndex());
    }
}

void FSTree::applyCss(const QString &css)
{
    if (G::isLogger) G::log("FSTree::applyCss");
    setStyleSheet(css + G::panelFontCss("FSTree"));
    resizeColumns();
    scheduleContentWidth();     // font size may have changed
}

void FSTree::resizeColumns()
{
    if (G::isLogger) G::log("FSTree::resizeColumns");
    if (fsModel->showImageCount) {
        QFont font = this->font();
        font.setPointSize(G::panelFontSize());
        QFontMetrics fm(font);
        imageCountColumnWidth = fm.boundingRect("(99999").width();
        showColumn(4);
        setColumnWidth(4, imageCountColumnWidth);
    }
    else {
        imageCountColumnWidth = 0;
        hideColumn(4);
    }
    /* have to include the width of the decoration folder png.  Never narrower than the
       widest expanded folder (indent + icon + name), so a deep branch or long name
       widens the column past the viewport and the horizontal scroll bar appears
       (ScrollBarAsNeeded) rather than the name being elided. The count column stays
       at the right edge (drawRow, Utilities/pinnedcolumns.h). */
    int fitWidth = width() - G::scrollBarThickness - imageCountColumnWidth - 10;
    setColumnWidth(0, qMax(fitWidth, contentWidth0));
}

QRect FSTree::visualRect(const QModelIndex &index) const
{
/*
    A pinned column's cell is where drawRow paints it (Utilities/pinnedcolumns.h).
*/
    QRect r = QTreeView::visualRect(index);
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (r.isValid() && g.isPinned(index.column())) r.translate(g.delta, 0);
    return r;
}

QModelIndex FSTree::indexAt(const QPoint &point) const
{
/*
    A point in the pinned strip is in the pinned cell drawn there, not in the column 0
    text scrolled beneath it.
*/
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (g.isActive() && point.x() >= g.left)
        return QTreeView::indexAt(QPoint(point.x() - g.delta, point.y()));
    return QTreeView::indexAt(point);
}

void FSTree::drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                     const QModelIndex &index) const
{
/*
    When column 0 overruns the viewport, the row is painted twice: as laid out, clipped
    to the left of the pinned strip, then shifted so its pinned cells land in the strip,
    clipped to the strip. See Utilities/pinnedcolumns.h.
*/
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (!g.isActive()) {
        QTreeView::drawRow(painter, option, index);
        return;
    }
    const QRect r = option.rect;
    painter->save();
    painter->setClipRect(QRect(0, r.top(), g.left, r.height()), Qt::IntersectClip);
    QTreeView::drawRow(painter, option, index);
    painter->restore();

    painter->save();
    painter->setClipRect(QRect(g.left, r.top(), viewport()->width() - g.left, r.height()),
                         Qt::IntersectClip);
    painter->translate(g.delta, 0);     // after the clip, which stays in viewport coords
    QTreeView::drawRow(painter, option, index);
    painter->restore();
}

void FSTree::paintEvent(QPaintEvent *event)
{
/*
    drawTree picks the columns to draw from the paint region (laid-out coords) before
    any drawRow, so a pinned column laid out past the viewport would never reach
    drawRow's shifted pass. Widen the region by the shift; the system clip still limits
    what is painted. See Utilities/pinnedcolumns.h.
*/
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (g.isActive()) {
        QRect r = event->region().boundingRect();
        r.setRight(r.right() - g.delta);
        QPaintEvent widened(r);
        QTreeView::paintEvent(&widened);
        return;
    }
    QTreeView::paintEvent(event);
}

void FSTree::scrollContentsBy(int dx, int dy)
{
/*
    Qt blits the viewport (and the header) on a horizontal scroll, which would carry the
    pinned strip with the text. Repaint both whole instead.
*/
    QTreeView::scrollContentsBy(dx, dy);
    if (dx) {
        viewport()->update();
        header()->viewport()->update();
    }
}

void FSTree::scheduleContentWidth()
{
/*
    Debounced: expanding a folder inserts its children one burst at a time.
*/
    contentWidthTimer.start(50);
}

void FSTree::updateContentWidth()
{
/*
    sizeHintForColumn includes the indentation and the delegate's icon + text width.
    It samples header()->resizeContentsPrecision() rows (1000) around the viewport, so
    the cost is bounded however much of the tree is expanded.  Cached here because
    resizeColumns runs on every resize event while a dock is dragged.
*/
    if (G::isLogger) G::log("FSTree::updateContentWidth");
    const int w = sizeHintForColumn(0);
    if (w == contentWidth0) return;
    contentWidth0 = w;
    resizeColumns();
}

void FSTree::onItemExpanded(const QModelIndex &index)
{
    if (index.data(FSModel::OverLimitRole).toBool()) {
        /*
        qDebug() << "Blocking manual expansion of OverLimit item:"
                 << index.data(Qt::DisplayRole).toString();
                    //*/

        // Collapse immediately
        QTreeView::setExpanded(index, false);

        // Optional: provide feedback
        G::popup->showPopup("This folder contains too many subfolders to expand automatically.");
    }
}

// void FSTree::hasExpanded(const QPersistentModelIndex &index)
// {
//     if (isDebug || G::isLogger) {
//         QString msg;
//         if (justExpandedIndex == index) msg = "justExpandedIndex == index ";
//         else msg = "justExpandedIndex != index ";
//         msg += " Expanded = " + index.data().toString() +
//                       " Just Expanded = " + index.data().toString();
//         G::log("FSTree::hasExpanded", index.data().toString());
//     }
//     // qDebug() << "FSTree::hasExpanded" << t.elapsed() << index << justExpandedIndex;

//     if (justExpandedIndex == index) {
//         emit indexExpanded();
//     }
// }

void FSTree::resizeEvent(QResizeEvent *event)
{
    if (G::isLogger) G::log("FSTree::resizeEvent");
    resizeColumns();
    scheduleWatchResync();
}

qlonglong FSTree::selectionCount()
{
    return selectionModel()->selectedRows().count();
}

void FSTree::selectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
/*
    Changes in folders selected triggers signals to add or remove all the folder eligible
    files from the DataModel.  If only one folder is selected then the DataModel is cleared
    and the selected folder images are appended to the DataModel. As additional folders
    are selected their images are appended or removed from the DataModel.
*/
    if (G::isInitializing) return;
    QTreeView::selectionChanged(selected, deselected);
    scheduleWatchResync();
}

void FSTree::keyPressEvent(QKeyEvent *event){
    // prevent default key actions
}

void FSTree::enterEvent(QEnterEvent *event)
{
    wheelSpinningOnEntry = G::wheelSpinning;
    /*
    qDebug() << "ImageView::enterEvent" << objectName()
             << "G::wheelSpinning =" << G::wheelSpinning
             << "wheelSpinningOnEntry =" << wheelSpinningOnEntry
        ; //*/
}

void FSTree::wheelEvent(QWheelEvent *event)
{
/*
    Not being used.
    Mouse wheel scrolling / trackpad swiping = next/previous image.
*/
    if (wheelSpinningOnEntry && G::wheelSpinning) {
        //qDebug() << "ImageView::wheelEvent ignore because wheelSpinningOnEntry && G::wheelSpinning";
        return;
    }
    wheelSpinningOnEntry = false;
    // set spinning flag in case mouse moves to another object while still spinning
    G::wheelSpinning = true;
    // singleshot to flag when wheel has stopped spinning
    wheelTimer.start(100);

    // add code to scroll FSTree if desired
    QTreeView::wheelEvent(event);
}

void FSTree::leaveEvent(QEvent *event)
{
    delegate->setHoveredIndex(QModelIndex());  // Clear highlight when mouse leaves
    // not being used
    wheelSpinningOnEntry = false;

    QTreeView::leaveEvent(event);
    viewport()->update();
}

void FSTree::wheelStopped()
{
    G::wheelSpinning = false;
    wheelSpinningOnEntry = false;
    //qDebug() << "ImageView::wheelStopped";
}

void FSTree::mouseDoubleClickEvent(QMouseEvent *event)
{
    // do not pass on
}

void FSTree::mousePressEvent(QMouseEvent *event)
{
/*
    When a folder is mouse clicked this initiates the Winnow pipeline:
    - populate datamodel with file system info for each eligible image
    - add metadata for each row in datamodel
    - build the image cache

    Options
    - no modifier clears the selection and datamodel and starts pipeline for folder
    - ctrl/cmd modifier toggles the folder and adds or removes from datamodel
    - alt/opt modifier recursively selects all subfolders and adds to datamodel
    - shift modifier selects all unselected visible folders between the current index
      and the shift clicked index
*/
    // if (G::isLogger) G::log("FSTree::mousePressEvent");
    // qDebug() << "FSTree::mousePressEvent" << event;

    /*  Cleared for THIS press before any of the early returns below, so a stale refusal
        can never swallow a later release.  See mouseReleaseEvent. */
    pressWasRefused = false;
    pressWasExpander = false;

    // ignore rapid mouse press if still processing MW::stop
    qint64 ms = rapidClick.restart();

    QModelIndex index = indexAt(event->pos());
    if (!index.isValid()) return;

    /*  Click in the decoration/indentation area (left of the item's visual rect): never a
        folder selection. A left click on the expand arrow (the slot just left of the
        item) toggles the branch HERE, on press, on every platform. Leaving it to QTreeView does
        not work both ways: it toggles on press or on release as the style decides
        (SH_ListViewExpand_SelectMouseType) -- release on macOS, PRESS on Windows, which
        this early return used to swallow, so the arrow was dead on Windows. The release
        is swallowed (pressWasExpander) so the macOS style cannot toggle it back. */
    const QModelIndex index0 = index.sibling(index.row(), 0);
    const int itemLeft = visualRect(index0).left();
    if (event->pos().x() < itemLeft) {
        if (event->button() == Qt::LeftButton && event->pos().x() >= itemLeft - indentation()
            && model()->hasChildren(index0)) {
            setExpanded(index0, !isExpanded(index0));
            pressWasExpander = true;
        }
        return;
    }

    /*  A NETWORK DRIVE NOT CONNECTED is not a folder yet: a click connects to it. Never a
        folder selection, and the release is swallowed so QTreeView does not select it
        either. */
    if (index0.data(FSRoots::NetOfflineRole).toBool()) {
        if (event->button() == Qt::LeftButton) openNetDrive(netDriveAt(index0));
        pressWasExpander = true;
        return;
    }

    if (ms < 500) {
        // Queue this click so the last-clicked folder always loads
        QString dPath = index.sibling(index.row(), 0).data(QFileSystemModel::FilePathRole).toString();
        if (!dPath.isEmpty()) {
            pendingClickPath = dPath;
            if (pendingClickTimer) {
                pendingClickTimer->stop();
                pendingClickTimer->deleteLater();
            }
            pendingClickTimer = new QTimer(this);
            pendingClickTimer->setSingleShot(true);
            connect(pendingClickTimer, &QTimer::timeout, this, [this]() {
                if (!pendingClickPath.isEmpty() && !G::stop && !G::isModifyingDatamodel) {
                    emitFolderSelectionChange(pendingClickPath, G::FolderOp::Add, true, false);
                }
                pendingClickPath.clear();
                pendingClickTimer = nullptr;
            });
            pendingClickTimer->start(500);
        }
        event->ignore();
        return;
    }

    // Cancel any pending queued click — this real click supersedes it
    if (pendingClickTimer) {
        pendingClickTimer->stop();
        pendingClickTimer->deleteLater();
        pendingClickTimer = nullptr;
        pendingClickPath.clear();
    }

    if (G::stop || G::isModifyingDatamodel) {
        // qDebug() << "FSTree::mousePressEvent" << "Busy, try new folder in a sec."
        //             "  ms =" << ms << "G::stop =" << G::stop << "G::isModifyingDatamodel =" << G::isModifyingDatamodel;
        return;
    }

    // do not allow if there is a background ingest in progress
    if (G::isRunningBackgroundIngest) {
        QString msg =
                "There is a background ingest in progress.  When it<br>"
                "has completed the progress bar on the left side of<br>"
                "the status bar will disappear and you can select another<br>"
                "folder."
                ;
        G::popup->showPopup(msg, 5000);
        return;
    }

    // qDebug() << "FSTree::mousePressEvent" << "Processing mouse click."
    //             "  ms =" << ms << "G::stop =" << G::stop << "G::isModifyingDatamodel =" << G::isModifyingDatamodel;

    static QModelIndex prevIdx = QModelIndex();

    // context menu is handled in MW::eventFilter
    if (event->button() == Qt::RightButton) {
        return;
    }

    // index
    QModelIndex idx0 = index.sibling(index.row(), 0);
    QString dPath = idx0.data(QFileSystemModel::FilePathRole).toString();
    // bool recurse = false;
    bool resetDataModel = false;
    bool isAlt = event->modifiers() & Qt::AltModifier;
    bool isCtrl = event->modifiers() & Qt::ControlModifier;
    bool isShift = event->modifiers() & Qt::ShiftModifier;
    bool isMeta = event->modifiers() & Qt::MetaModifier;
    bool isNoModifier = event->modifiers() == Qt::NoModifier;

    if (isMeta) return;

    bool isNoSelection = selectionModel()->selectedRows().isEmpty();
    bool isClearAdd = isNoModifier;
    bool isToggle = isCtrl;
    bool isRecurse = isAlt;

    resetDataModel = (
                        (isNoSelection && (isClearAdd || isRecurse))
                        ||
                        ((isClearAdd || isRecurse) && !(isToggle || isShift))
                     );

    if (isDebug)
    {
        qDebug() << " ";
        qDebug().noquote()
            << "FSTree::mousePressEvent"
            << "isClearAdd =" << isClearAdd
            << "isRecurse =" << isRecurse
            << "isToggle =" << isToggle
            << "isShift =" << isShift
            << "resetDataModel =" << resetDataModel
            << dPath
            ;
    }


    // reset datamodel
    if (resetDataModel) {
        QString step = "Selecting folders.\n";
        QString escapeClause = "\nPress \"Esc\" to stop.";
        mw->setCentralMessage(step + escapeClause);
        // qApp->processEvents();
        // fsModel->maxRecursedRoots.clear();
        clearFolderOverLimit();
        // G::allMetadataAttempted: the load MW starts says so (DataModel::beginMetaLoad)
    }

    // Clear and select folder
    if (isClearAdd) {
        // qDebug() << "FSTree::mousePressEvent NEW SELECTION" << path;
        if (G::isLogger || G::isFlowLogger) G::log("FSTree::mousePressEvent", "No modifiers, new instance");
        /*  QTreeView has ALREADY moved the highlight by the time MW sees the change, so a
            refusal is repaired by refuseFolderChange rather than avoided.  prevIdx must not
            advance either: it anchors the next Shift range, and the folder was not loaded. */
        QTreeView::mousePressEvent(event);
        if (!emitFolderSelectionChange(dPath, G::FolderOp::Add, resetDataModel, isRecurse)) {
            pressWasRefused = true;
            return;
        }
        prevIdx = index;
    }

    // recurse load all subfolders images
    else if (isRecurse) {
        /*  selectRecursively runs BEFORE the emit on both branches, so here too a refusal is
            repaired rather than avoided. */
        if (isToggle) {
            // to do: deal with toggle
            if (G::isLogger || G::isFlowLogger) G::log("FSTree::mousePressEvent", "Modifers: Opt + Cmd, Recurse");
            selectRecursively(dPath, isToggle);
            if (!emitFolderSelectionChange(dPath, G::FolderOp::Toggle, resetDataModel, isRecurse)) {
                pressWasRefused = true;
                return;
            }
        }
        else {
            if (G::isLogger || G::isFlowLogger) G::log("FSTree::mousePressEvent", "Modifiers: Opt, New instance and Recurse");
            selectionModel()->clearSelection();
            selectRecursively(dPath);
            if (!emitFolderSelectionChange(dPath, G::FolderOp::Add, resetDataModel, isRecurse)) {
                pressWasRefused = true;
                return;
            }
        }
        prevIdx = index;
    }

    // toggle folder
    else if (isToggle) {
        /*  A toggle passes resetDataModel = false and so is never refused -- it adds to or
            removes from the loaded set rather than replacing it, and loses no picks.  Routed
            through the helper anyway so no emitter here is the odd one out. */
        int folders = selectedFolderPaths().count();
        bool folderWasSelected = selectedFolderPaths().contains(dPath);
        // qDebug() << "FSTree::mousePressEvent  isCtrl =" << isCtrl << "folderWasSelected =" << folderWasSelected;
        // ignore if click on only folder selected
        if (folderWasSelected) {
            // do not toggle if only one folder selected
            if (folders < 2) return;
            // if (G::isLogger)
                G::log("FSTree::mousePressEvent", "Cmd, Toggle Remove");
            if (!emitFolderSelectionChange(dPath, G::FolderOp::Remove, resetDataModel, isRecurse)) {
                pressWasRefused = true;
                return;
            }
        }
        else {
            // if (G::isLogger)
                G::log("FSTree::mousePressEvent", "Cmd, Toggle Add");
            if (!emitFolderSelectionChange(dPath, G::FolderOp::Add, resetDataModel, isRecurse)) {
                pressWasRefused = true;
                return;
            }
        }
        QModelIndex index = viewIndexOf(dPath);
        selectionModel()->select(index, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
        prevIdx = index;
    }

    // Select visible unselected between previous selected folder to idx0
    else if (isShift) {
        // if first mousePress includes shift (nothing has been selected yet)
        if (!prevIdx.isValid()) {
                QModelIndexList selectedIndexes = selectionModel()->selectedIndexes();
            if (!selectedIndexes.isEmpty()) {
                prevIdx = selectedIndexes.first();
            } else {
                prevIdx = indexAt(QPoint(0, 0));
            }
        }
        QStringList foldersToAdd = selectVisibleBetween(prevIdx, idx0, isRecurse);
        if (G::isLogger || G::isFlowLogger)
            G::log("FSTree::mousePressEvent", "Modifiers: Shift, Select All Between");

        foreach (QString path, foldersToAdd) {
            /*  resetDataModel is forced false -- a Shift range ADDS folders -- so these are
                never refused. */
            resetDataModel = false;
            if (!emitFolderSelectionChange(path, G::FolderOp::Add, resetDataModel, isRecurse))
                break;
            QModelIndex index = viewIndexOf(path);
            selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
        prevIdx = index;
    }
}

void FSTree::mouseReleaseEvent(QMouseEvent *event)
{
    if (G::isLogger) G::log("FSTree::mouseReleaseEvent");

    if (event->button() == Qt::RightButton) {
        return;
    }

    /*  THE PRESS WAS REFUSED, so the release must not reach QTreeView.  QAbstractItemView
        defers a selection to the release when the press landed on an already-selected item
        (so a drag can start), and applying it here would undo the restore refuseFolderChange
        just made. */
    if (pressWasRefused) {
        pressWasRefused = false;
        return;
    }
    // the press toggled an expand arrow itself (see mousePressEvent)
    if (pressWasExpander) {
        pressWasExpander = false;
        return;
    }

    if (event->modifiers() == Qt::NoModifier || event->modifiers() == Qt::ControlModifier) {
        QTreeView::mouseReleaseEvent(event);
    }
}

void FSTree::mouseMoveEvent(QMouseEvent *event)
{
    QModelIndex idx = indexAt(event->pos());
    // same row, column 0 (folder name)
    QModelIndex idx0 = idx.sibling(idx.row(), 0);
    if (idx0.isValid()) {
        hoverFolderName = idx0.data().toString();
        delegate->setHoveredIndex(idx0);
    } else {
        hoverFolderName = "";
        delegate->setHoveredIndex(QModelIndex());  // No row hovered
    }

    if (!isEnabled()) setEnabled(true);

    QTreeView::mouseMoveEvent(event);
}

void FSTree::contextMenuEvent(QContextMenuEvent *event)
{
    QModelIndex idx = indexAt(event->pos());
    QString path = "";
    QString folderName = "";
    path = idx.data(Qt::ToolTipRole).toString();
    folderName = QFileInfo(path).fileName();
    /*
    qDebug() << "FSTree::contextMenuEvent"
             << "idx =" << idx
             << "idx.isValid() =" << idx.isValid()
             << "event->pos() =" << event->pos()
             << "folderName =" << folderName
        ; //*/
}

void FSTree::dragEnterEvent(QDragEnterEvent *event)
{
    if (G::isLogger) G::log("FSTree::dragEnterEvent");
    /*  Files only. Accepting every drag claimed in-app drags that carry no files (a
        Keywords Shelf drag, which is cleared only by a drop nothing accepts) and showed
        a "Copy to folder" popup over them. */
    if (!event->mimeData()->hasUrls()) { event->ignore(); return; }

    bool isInternal;
    QString msg;
    event->source() ? isInternal = true : isInternal = false;
    msg = "Copy to folder.";
    if (isInternal) {
        if (!(event->modifiers() & Qt::AltModifier)) {
            msg = "Move to folder.";
        }
    }
    G::popup->showPopup(msg, 0);

    QModelIndexList selectedDirs = selectionModel()->selectedRows();
    if (selectedDirs.size() > 0) {
        dndOrigSelection = selectedDirs[0];
    }
    event->acceptProposedAction();
}

void FSTree::dragLeaveEvent(QDragLeaveEvent *event)
{
    delegate->setHoveredIndex(QModelIndex());  // Clear highlight when mouse leaves
    QApplication::restoreOverrideCursor(); // Restore the original cursor when drag leaves
    event->accept();
    viewport()->update();
    G::popup->reset();
}

void FSTree::dragMoveEvent(QDragMoveEvent *event)  // not showing "View" label
{
    QModelIndex idx = indexAt(event->position().toPoint());
    // same row, column 0 (folder name)
    QModelIndex idx0 = idx.sibling(idx.row(), 0);
    if (idx0.isValid()) {
        hoverFolderName = idx0.data().toString();
        delegate->setHoveredIndex(idx0);
    } else {
        hoverFolderName = "";
        delegate->setHoveredIndex(QModelIndex());  // No row hovered
    }

    // show the dragLabel to show images from the source folder
    if (event->mimeData()->hasUrls()) {
        // viewport()->update();  // Refresh view
    }
    else {
        event->ignore();
    }
}


void FSTree::dropEvent(QDropEvent *event)
{
/*
    Copy files to FSTree folder.  If Qt::MoveAction then delete the source files after
    the copy operation.  If DnD is internal then also copy/move any sidecar files.
*/
    QString src = "FSTree::dropEvent";
    if (G::isLogger) G::log(src);
    // qDebug() << "FSTree::dropEvent";

    G::popup->reset();

    /*
    if (MsgBox::question(nullptr, "Confirm", "Accept drop operation?",
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        event->ignore();
        return;
    } //*/

    const QMimeData *mimeData = event->mimeData();
    if (!mimeData->hasUrls()) {
        event->ignore();
        return;
    }

    QString dropDir = indexAt(event->position().toPoint()).data(QFileSystemModel::FilePathRole).toString();
    /*  Not a folder -- a network computer's row (File/fsroots.h) or the space below the
        last row: there is nowhere to put the files. */
    if (dropDir.isEmpty()) {
        event->ignore();
        return;
    }

    // START MIRRORED CODE SECTION
    // This code section is mirrored in BookMarks::dropEvent.::dropEvent.
    // Make sure to sync any changes.

    /* Drag and Drop files:

       There are two types of source for the drag operation: Internal (Winnow) and External
       (another program ie finder/explorer).

       1. Internal: thumbnails, plus their sidecars when the drag started with Shift.
          FileOps carries each image's sidecars either way, and a sidecar also in the
          drop is skipped (droppedCompanions). Popups work.

       2. External: Any file can be dragged: image, sidecar or other.  Popup messages do
          not work because the external program has the operating system window focus.
       */

    G::stopCopyingFiles = false;
    G::isCopyingFiles = true;
    QString srcPath;
    QStringList srcPaths;
    int sidecarCount = 0;
    QString fileCategory;
    QMap<QString, int> fileCategoryCounts {
        {"image", 0},
        {"sidecar", 0},
        {"other", 0}
    };

    // Copy or Move operation
    /* A move only for a Winnow thumbnail drag without Opt/Alt (Utilities/dragintent.h).
       Files dragged in from another application are always copied. */
    const bool isMove = DragIntent::isMove(event);
    const QString operation = isMove ? "Move" : "Copy";

    // Number of files (internal = images, external = all files selected)
    int count = event->mimeData()->urls().count();

    // popup for internal drag&drop progress reporting
    G::popup->setProgressVisible(true);
    G::popup->setProgressMax(count);
    QString msg = operation + QString::number(count) +
                  " to " + dropDir +
                  "<p>Press " + G::keyHtml("Esc") + " to abort.";
    G::popup->showPopup(msg, 0, true, 1);

    QString issue;

    /* Sidecars belonging to images in this same drop. FileOps carries a companion with
       its image, so a sidecar the user ALSO dragged explicitly must not be copied a
       second time -- that would report a spurious "already in destination folder". */
    QSet<QString> droppedCompanions;
    for (int i = 0; i < count; i++) {
        const QString p = event->mimeData()->urls().at(i).toLocalFile();
        if (!metadata->supportedFormats.contains(Utilities::getSuffix(p))) continue;
        const QStringList c = FileOps::companions(p);
        for (const QString &s : c) droppedCompanions.insert(s);
    }

    // iterate files
    for (int i = 0; i < count; i++) {
        G::popup->setProgress(i+1);
        if (G::useProcessEvents) qApp->processEvents(); // processEvents is necessary
        if (G::stopCopyingFiles) {
            break;
        }
        srcPath = event->mimeData()->urls().at(i).toLocalFile();
        if (droppedCompanions.contains(srcPath)) continue;
        QString destPath = dropDir + "/" + Utilities::getFileName(srcPath);

        /* FileOps copies the image AND its sidecars. Previously sidecars were inferred
           only for internal drags, so a file dropped from Finder/Explorer arrived
           without its develop recipe, ratings or labels. */
        bool copied = FileOps::copyFile(srcPath, destPath);

        if (copied) {
            // make list of src files to delete if Qt::MoveAction
            srcPaths << srcPath;
            sidecarCount += FileOps::companions(srcPath).count();
        }
        else if (QFile(destPath).exists()) {
            issue += "<br>" + Utilities::getFileName(srcPath) +
                     " already in destination folder";
        }
    }

    /* The source (IconView::startDrag) trashes exactly these originals, and with them
       their sidecars, once the drag returns. */
    if (isMove) DragIntent::reportMoved(srcPaths);

    // count file categories
    foreach (srcPath, srcPaths) {
        QString cat = metadata->fileCategory(srcPath, srcPaths);
        fileCategoryCounts[cat]++;
    }

    if (G::stopCopyingFiles) {
        G::popup->setProgressVisible(false);
        G::popup->reset();
        G::popup->showPopup("Terminated " + operation + "operation", 4000);
    }
    else {
        //report on copy/move operation
        QString op;
        operation == "Copy" ? op = "Copied " : op = "Moved ";
        int totFiles = srcPaths.count();

        QString msg = op;
        int imageCount = 0;
        int otherCount = 0;
        if (event->source()) imageCount = srcPaths.count();
        else {
            imageCount = fileCategoryCounts["image"];
            sidecarCount = fileCategoryCounts["sidecar"];
            otherCount = fileCategoryCounts["other"];
        }

        if (imageCount)
            msg += QString::number(imageCount) + " images";
        if (sidecarCount) {
            if (imageCount) msg += ", ";
            msg += QString::number(sidecarCount) + " sidecars";
        }
        if (otherCount) {
            if (imageCount || sidecarCount) msg += ", ";
            msg += QString::number(otherCount) + " other";
            if (otherCount == 1) msg += " file";
            else msg += " files";
        }
        if (totFiles == 0)
            msg += " 0 files.";
        else
            msg += ".";
        if (!issue.isEmpty()) msg += "<br>";
        msg += issue;
        msg += "<p>Press \"ESC\" to close this message";

        emit status(false, msg, src);
        G::popup->setProgressVisible(false);
        G::popup->reset();
        G::popup->showPopup(msg, 4000);
    }
    G::isCopyingFiles = false;
    G::stopCopyingFiles = false;

    /* Refresh folder counts for ANY drop. Gating this on CopyAction left the counts
       stale after a move drop, which also adds files to the destination. */
    emit updateCounts();

    event->acceptProposedAction();

    // END MIRRORED CODE SECTION
}

QString FSTree::diagnostics()
{
    QString reportString;
    QTextStream rpt;
    int dots = 30;
    rpt.setString(&reportString);
    rpt << Utilities::centeredRptHdr('=', "FSTree Diagnostics");
    rpt << "\n";
    rpt << "\n" << G::sj("imageCountColumn", dots) << fsModel->imageCountColumn;
    rpt << "\n" << G::sj("imageCountColumnWidth", dots) << imageCountColumnWidth;
    rpt << "\n" << G::sj("isMaxRecurse", dots) << QVariant(fsModel->isMaxRecurse).toString();
    rpt << "\n" << G::sj("maxExpandLimit", dots) << maxExpandLimit;
    rpt << "\n" << G::sj("Qt::UserRole", dots) << Qt::UserRole;
    rpt << "\n" << G::sj("OverLimitRole", dots) << FSModel::OverLimitRole;
    rpt << "\n";
    rpt << "Selected recursive folders where subfolders exceed maxExpandLimit:\n";
    for (QString s : fsModel->maxRecursedRoots) {
        rpt << "  " << s << "\n";
    }
    rpt << "\n";

    rpt << "Selection fsModel detail:\n";
    rpt << diagModel(true);

    return reportString;
}

QString FSTree::diagModel(bool isSelectionOnly)
{
    QAbstractItemModel *model = this->model();   // ✅ use the view's model (proxy or source)
    if (!model)
        return "⚠️ No model set on FSTree.\n";

    QString out;
    QTextStream stream(&out);
    // stream << "\n--- Dumping FSTree model contents ---\n";
    stream << "Selection only: " << (isSelectionOnly ? "true\n" : "false\n");

    const QHash<int, QByteArray> roleNames = model->roleNames();

    auto dumpIndex = [&](const QModelIndex &rowIdx, int depth)
    {
        if (!rowIdx.isValid()) {
            stream << QString(depth * 2, ' ') << "⚠️ Invalid index\n";
            return;
        }

        const QString indent(depth * 2, ' ');
        const int cols = model->columnCount(rowIdx.parent());
        const int children = model->rowCount(rowIdx);

        stream << indent << "Row " << rowIdx.row() << " (" << children << " children)\n";

        for (int c = 0; c < cols; ++c) {
            const QModelIndex cIdx = rowIdx.sibling(rowIdx.row(), c); // ✅ same row, different column
            if (!cIdx.isValid()) {
                stream << indent << "  Col " << c << ": (invalid)\n";
                continue;
            }

            const QString colName = model->headerData(c, Qt::Horizontal).toString();
            const QVariant dispVar = model->data(cIdx, Qt::DisplayRole);
            const QString display = dispVar.isValid() ? dispVar.toString() : QString();

            stream << indent << "  Col " << c << ": " << colName
                   << " = \"" << display << "\"\n";

            for (auto it = roleNames.constBegin(); it != roleNames.constEnd(); ++it) {
                const QVariant v = model->data(cIdx, it.key());
                if (v.isValid() && !(v.typeId() == QMetaType::QString && v.toString().isEmpty())) {
                    stream << indent << "    Role " << it.key()
                    << " (" << QString::fromUtf8(it.value()) << ") = "
                    << v.toString() << "\n";
                }
            }
        }
    };

    // Recurse only through *expanded* branches in the view
    std::function<void(const QModelIndex&, int)> dumpExpanded =
        [&](const QModelIndex &parent, int depth)
    {
        const int rows = model->rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = model->index(r, 0, parent);
            if (!idx.isValid()) continue;

            dumpIndex(idx, depth);

            if (this->isExpanded(idx))           // ✅ expansion state lives on the view
                dumpExpanded(idx, depth + 1);
        }
    };

    if (isSelectionOnly) {
        QItemSelectionModel *sel = this->selectionModel();
        if (!sel) {
            stream << "⚠️ No selection model available.\n";
        } else {
            const QModelIndexList rows = sel->selectedRows(0); // indexes in the *view’s* model
            if (rows.isEmpty()) {
                stream << "⚠️ No rows selected.\n";
            } else {
                for (const QModelIndex &idx : rows)
                    dumpIndex(idx, 0);           // ❗ no recursion when selection-only
            }
        }
    } else {
        dumpExpanded(QModelIndex(), 0);
    }

    // stream << "--- End of model dump ---\n";
    stream.flush();
    return out;
}

void FSTree::debugSelectedFolders(QString msg)
{
    qDebug() << "SELECTION" << msg;
    for (int i = 0; i < selectionModel()->selectedRows().count(); i++) {
        QModelIndex index = selectionModel()->selectedRows().at(i);
        QString path = index.data(QFileSystemModel::FilePathRole).toString();
        qDebug() << "SELECTION" << path;
    }
}

void FSTree::test()
{
    QAbstractItemModel *model = fsModel;  // or fsFilter if you want the filtered model
    if (!model) {
        qWarning() << "No model set in FSTree.";
        return;
    }

    qDebug().noquote() << "\n--- Dumping FSTree model contents ---";

    std::function<void(const QModelIndex&, int)> dumpRow =
        [&](const QModelIndex &parent, int depth)
    {
        int rows = model->rowCount(parent);
        int cols = model->columnCount(parent);

        for (int r = 0; r < rows; ++r) {
            QModelIndex idx = model->index(r, 0, parent);
            QString indent(depth * 2, ' ');
            qDebug().noquote() << QString("%1Row %2 (%3 children)")
                                      .arg(indent)
                                      .arg(r)
                                      .arg(model->rowCount(idx));

            for (int c = 0; c < cols; ++c) {
                QModelIndex cIdx = model->index(r, c, parent);
                QString colName = model->headerData(c, Qt::Horizontal).toString();
                QString display = model->data(cIdx, Qt::DisplayRole).toString();
                qDebug().noquote() << QString("%1  Col %2: %3 = \"%4\"")
                                          .arg(indent)
                                          .arg(c)
                                          .arg(colName)
                                          .arg(display);

                // Dump all roles for this cell
                QHash<int, QByteArray> roleNames = model->roleNames();
                for (auto it = roleNames.constBegin(); it != roleNames.constEnd(); ++it) {
                    QVariant val = model->data(cIdx, it.key());
                    if (val.isValid() && !val.toString().isEmpty()) {
                        qDebug().noquote() << QString("%1    Role %2 (%3) = %4")
                        .arg(indent)
                            .arg(it.key())
                            .arg(QString::fromUtf8(it.value()))
                            .arg(val.toString());
                    }
                }
            }

            // Recurse into child rows
            dumpRow(idx, depth + 1);
        }
    };

    dumpRow(QModelIndex(), 0);
    qDebug().noquote() << "--- End of model dump ---\n";
}

void FSTree::howThisWorks()
{
    if (G::isLogger) G::log("FSTree::howThisWorks");
    QRect r = QRect(mapToGlobal(QPoint(0, 0)), size());
    new HtmlWindow("Winnow - How the Folders panel works",
                   ":/Docs/sourcecatalogfoldershelp.html",
                   QSize(700, 600), r, window());
}
