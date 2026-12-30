#ifndef FSROOTS_H
#define FSROOTS_H

#include <QAbstractProxyModel>
#include <QIcon>
#include <QFileSystemModel>
#include <QPersistentModelIndex>
#include "Utilities/cloudroots.h"
#include <QColor>

/*
    EXTRA TOP-LEVEL ROWS FOR THE FOLDERS TREE: THE CLOUD DRIVES.

    The tree's top level is QFileSystemModel's: "/" on macOS and Linux, the drives on
    Windows. iCloud Drive, OneDrive and Dropbox are folders deep under ~/Library
    (CloudStorage/CloudRoots, Utilities/cloudroots.h), and FSFilter hides ~/Library,
    so the user could never reach them. A QSortFilterProxyModel cannot move a row to a
    different parent, so this proxy sits between the two:

        FSModel (QFileSystemModel)  ->  FSRoots  ->  FSFilter  ->  FSTree (view)

    FSRoots is an identity proxy that appends one SYNTHETIC top-level row per cloud
    root, after the source's own top-level rows. The synthetic row stands for the
    root's source node: its children are the root's children, and parent() of each
    child is the synthetic row. So a cloud folder and everything under it lives at the
    top of the tree, beside "/".

    ONE NODE, TWO ROWS. The root's node is still a child of ~/Library/CloudStorage in
    the source, and the identity mapping still gives it a row there: the DUPLICATE.
    The duplicate has no children (a node can have only one parent in the proxy, and
    the synthetic row has them) and CloudDuplicateRole marks it, so FSFilter drops it.
    On macOS it is inside the hidden Library anyway; on Windows, OneDrive under
    C:\Users\<you> is the duplicate, and the tree shows OneDrive once, at the top.

    TELLING THE TWO APART. A proxy index carries the source node's internal pointer.
    Nodes are heap objects, so the pointer's lowest bit is always 0; the synthetic row
    carries the same pointer with that bit SET. mapToSource strips it.

    mapFromSource returns the row the user SEES: a cloud root's node maps to its
    synthetic row. That is what select(), scrolling, and every path -> tree lookup
    needs (FSTree::viewIndexOf). Signal forwarding maps the same way for a PARENT
    (rows inserted into a root arrive under its synthetic row) and identically for a
    changed row (a dataChanged range stays within one parent), then repeats a change
    that covers a root's node on its synthetic row.

    Roots are diffed by setRoots(): a provider that appears is appended with
    beginInsertRows, one that vanishes is removed with beginRemoveRows, so expansion
    and selection elsewhere in the tree survive. A root whose node the source removes
    (the folder was deleted) is dropped the same way, before the source's own removal
    is forwarded.

    NETWORK DRIVES (setNetwork). After the cloud rows, one top-level row per network
    drive the user added (Utilities/netdrives.h), in the order given:

        /                              source rows
        iCloud Drive                   synthetic root
        Photos (Boson)                 connected: a synthetic root (/Volumes/Photos)
        Pictures (MacBookProRetina)    not connected: an OFFLINE ROW

    A CONNECTED drive is a synthetic root exactly like a cloud drive; its own row under
    /Volumes is then the hidden duplicate. One that is NOT CONNECTED has nothing in the
    source behind it (mapToSource is invalid), no children and dimmed text; FSTree
    connects to it when it is clicked. Connecting replaces the row with the other kind,
    in the same place.

    An offline row's internal id is (stable id << 3) | 2 -- never a node pointer (those
    are 8-aligned) nor a tagged one (bit 0). The id is stable, not the drive's position,
    so a drive that comes or goes does not re-point the persistent indexes of the rows
    after it.
*/
class FSRoots : public QAbstractProxyModel
{
    Q_OBJECT

public:
    enum {
        CloudRootRole = Qt::UserRole + 401,       // true on a synthetic top-level row
        CloudDuplicateRole = Qt::UserRole + 402,  // true on the hidden duplicate
        NetDriveRole = Qt::UserRole + 403,        // a network drive's key, on its row
        NetOfflineRole = Qt::UserRole + 404,      // true when that drive is not connected
    };

    explicit FSRoots(QObject *parent = nullptr);

    void setSourceModel(QAbstractItemModel *source) override;
    /*  The roots to show, in order. Diffed against the current set. */
    void setRoots(const QList<CloudRoots::Root> &roots);
    /*  The cloud glyph's color (G::cloudColor, set by FSTree). */
    void setIconColor(const QColor &color);
    QStringList rootPaths() const;
    /*  A network drive to show; path is empty when it is not connected. */
    struct NetDrive {
        QString key;
        QString title;
        QString path;
        QString tip;
    };
    /*  The network drives, in order. Diffed. */
    void setNetwork(const QList<NetDrive> &drives);
    void setOfflineColor(const QColor &color);
    void setNetworkIcon(const QIcon &icon);
    /*  The key of the drive whose row proxy is, connected or not, else empty. */
    QString netDriveKey(const QModelIndex &proxy) const;
    bool isOfflineRow(const QModelIndex &proxy) const;

    QModelIndex mapToSource(const QModelIndex &proxy) const override;
    QModelIndex mapFromSource(const QModelIndex &source) const override;
    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    QModelIndex sibling(int row, int column, const QModelIndex &idx) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    bool hasChildren(const QModelIndex &parent = {}) const override;
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;
    QVariant data(const QModelIndex &proxy, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &proxy) const override;

    bool isSynthetic(const QModelIndex &proxy) const;
    bool isDuplicate(const QModelIndex &proxy) const;

private slots:
    void onDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight,
                       const QList<int> &roles);
    void onHeaderDataChanged(Qt::Orientation orientation, int first, int last);
    void onRowsAboutToBeInserted(const QModelIndex &parent, int first, int last);
    void onRowsInserted(const QModelIndex &parent, int first, int last);
    void onRowsAboutToBeRemoved(const QModelIndex &parent, int first, int last);
    void onRowsRemoved(const QModelIndex &parent, int first, int last);
    void onRowsAboutToBeMoved(const QModelIndex &srcParent, int first, int last,
                              const QModelIndex &dstParent, int dstRow);
    void onRowsMoved(const QModelIndex &srcParent, int first, int last,
                     const QModelIndex &dstParent, int dstRow);
    void onColumnsAboutToBeInserted(const QModelIndex &parent, int first, int last);
    void onColumnsInserted(const QModelIndex &parent, int first, int last);
    void onColumnsAboutToBeRemoved(const QModelIndex &parent, int first, int last);
    void onColumnsRemoved(const QModelIndex &parent, int first, int last);
    void onLayoutAboutToBeChanged(const QList<QPersistentModelIndex> &parents,
                                  QAbstractItemModel::LayoutChangeHint hint);
    void onLayoutChanged(const QList<QPersistentModelIndex> &parents,
                         QAbstractItemModel::LayoutChangeHint hint);
    void onModelAboutToBeReset();
    void onModelReset();

private:
    struct Root {
        CloudRoots::Root info;
        QPersistentModelIndex src;      // column 0 of the root's source node
        quint32 net = 0;                // the network drive's id; 0 = a cloud drive
    };
    QList<Root> roots;
    struct Net {
        NetDrive info;
        quint32 id;                     // stable, never 0
    };
    QList<Net> nets;                    // a connected one also has a Root (Root::net)
    quint32 nextNetId = 1;
    QIcon networkIcon;
    QColor offlineColor;
    /*  The macOS icon provider gives a cloud folder the plain folder icon, so the
        rows carry a cloud glyph, drawn (no icon-engine plugin needed). */
    QIcon cloudIcon;

    QFileSystemModel *fs() const;
    int sourceTopRows() const;
    /*  The root whose node src (any column) is, or -1. */
    int rootOf(const QModelIndex &src) const;
    int rootOfPointer(const void *ptr) const;
    QModelIndex identity(const QModelIndex &src) const;
    QModelIndex synthetic(int k, int column) const;
    int rowOfRoot(int k) const;
    int cloudCount() const;
    /*  The pos-th cloud root, and the root of a network drive, or -1. */
    int cloudAt(int pos) const;
    int rootOfNet(quint32 id) const;
    /*  The row of the drive at position s in nets: its root, or its offline row. */
    QModelIndex netRow(int s, int column) const;
    /*  The position in nets of the drive whose row proxy is, or -1. */
    int netOf(const QModelIndex &proxy) const;
    void removeNet(int s);
    void removeRoot(int k);
    /*  How a SOURCE PARENT appears: a root's node is its synthetic row. */
    QModelIndex asParent(const QModelIndex &srcParent) const;
    /*  Drop the synthetic rows of roots at or under source rows first..last of
        parent, ahead of the source removing them. */
    void dropRootsUnder(const QModelIndex &parent, int first, int last);
    Root makeRoot(const CloudRoots::Root &info) const;

    /* Layout change bookkeeping, as QIdentityProxyModel keeps it. */
    QList<QPersistentModelIndex> layoutProxy;
    QList<QPersistentModelIndex> layoutSource;
    QList<bool> layoutSynthetic;
    QList<quint32> layoutNet;           // an offline row's id, else 0
    QList<QPersistentModelIndex> layoutParents;
};

#endif // FSROOTS_H
