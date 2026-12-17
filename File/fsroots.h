#ifndef FSROOTS_H
#define FSROOTS_H

#include <QAbstractProxyModel>
#include <QIcon>
#include <QFileSystemModel>
#include <QPersistentModelIndex>
#include "Utilities/cloudroots.h"
#include "Utilities/netservers.h"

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

    NETWORK COMPUTERS (setNetwork, Utilities/netservers.h). After the cloud rows, one
    SERVER row per network computer: not a folder, nothing in the source behind it. Its
    children are the computer's CONNECTED SHARES, each a synthetic root exactly like a
    cloud root (a row that stands for the share's source node, /Volumes/Pictures), only
    parented by the server row instead of the top level; the share's own row under
    /Volumes is then the hidden duplicate. A server with nothing connected still shows
    an expander: FSTree connects to it when it is expanded or clicked.

        /                       source rows
        iCloud Drive            synthetic root, top level
        Boson                   server row
          Photos                synthetic root under the server (/Volumes/Photos)

    A server row's internal id is (stable id << 3) | 2 -- never a node pointer (those
    are 8-aligned) nor a tagged one (bit 0). The id is stable, not the server's
    position, so a computer that comes or goes does not re-point the persistent indexes
    of the rows after it.
*/
class FSRoots : public QAbstractProxyModel
{
    Q_OBJECT

public:
    enum {
        CloudRootRole = Qt::UserRole + 401,       // true on a synthetic top-level row
        CloudDuplicateRole = Qt::UserRole + 402,  // true on the hidden duplicate
        NetServerRole = Qt::UserRole + 403,       // the server's name, on a server row
        NetShareRole = Qt::UserRole + 404,        // true on a connected share's row
    };

    explicit FSRoots(QObject *parent = nullptr);

    void setSourceModel(QAbstractItemModel *source) override;
    /*  The roots to show, in order. Diffed against the current set. */
    void setRoots(const QList<CloudRoots::Root> &roots);
    /*  The cloud glyph's color (G::cloudColor, set by FSTree). */
    void setIconColor(const QColor &color);
    QStringList rootPaths() const;
    /*  The network computers and their connected shares. Diffed. A share whose server
        is not in servers is left out. */
    void setNetwork(const QList<NetServers::Server> &servers,
                    const QList<NetServers::Share> &shares);
    void setNetworkIcon(const QIcon &icon);
    /*  The server row's name, or empty when proxy is not a server row. */
    QString serverName(const QModelIndex &proxy) const;
    QModelIndex serverIndex(const QString &name) const;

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
        quint32 server = 0;             // the server row's id; 0 = top level (cloud)
    };
    QList<Root> roots;
    struct Server {
        QString name;
        quint32 id;                     // stable, never 0
    };
    QList<Server> servers;
    quint32 nextServerId = 1;
    QIcon networkIcon;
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
    /*  Where root k sits: its parent (invalid at the top level, else its server row)
        and its row there. */
    QModelIndex parentOfRoot(int k) const;
    int rowOfRoot(int k) const;
    int topRootCount() const;
    /*  The pos-th root under the server with this id (0 = top level), or -1. */
    int rootAt(quint32 server, int pos) const;
    int sharesOf(quint32 server) const;
    QModelIndex serverRow(int s, int column) const;
    /*  The position in `servers` of the server row proxy is, or -1. */
    int serverOf(const QModelIndex &proxy) const;
    bool isServerRow(const QModelIndex &proxy) const;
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
    QList<quint32> layoutServer;        // a server row's id, else 0
    QList<QPersistentModelIndex> layoutParents;
};

#endif // FSROOTS_H
