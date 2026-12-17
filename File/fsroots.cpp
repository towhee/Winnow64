#include "File/fsroots.h"

#include <QFileInfo>
#include <QSet>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

/*
    See fsroots.h for the design. Every mapping below follows three rules:

      o A proxy index carries its source node's internal pointer. The synthetic row of
        root k carries the same pointer with bit 0 set (tag()/untag()).
      o The DUPLICATE (a root's node in its real place, under ~/Library/CloudStorage)
        is an identity row with no children.
      o asParent() maps a source PARENT: a root's node becomes its synthetic row, so
        everything below a root hangs from the synthetic row.
*/

namespace {

void *tag(const void *p)
{
    Q_ASSERT((reinterpret_cast<quintptr>(p) & 1) == 0);
    return reinterpret_cast<void*>(reinterpret_cast<quintptr>(p) | 1);
}

const void *untag(const void *p)
{
    return reinterpret_cast<const void*>(reinterpret_cast<quintptr>(p) & ~quintptr(1));
}

bool isTagged(const void *p)
{
    return (reinterpret_cast<quintptr>(p) & 7) == 1;
}

/*  A server row's internal id: (id << 3) | 2, see fsroots.h. */
quintptr serverTag(quint32 id) { return (quintptr(id) << 3) | 2; }
bool isServerTag(quintptr v) { return (v & 7) == 2; }

} // namespace

FSRoots::FSRoots(QObject *parent) : QAbstractProxyModel(parent)
{
}

void FSRoots::setIconColor(const QColor &color)
{
    cloudIcon = [color] {
        QIcon ic;
        for (const int logical : {16, 32}) {
            for (const qreal dpr : {1.0, 2.0}) {
                QPixmap pm(QSize(logical, logical) * dpr);
                pm.setDevicePixelRatio(dpr);
                pm.fill(Qt::transparent);
                QPainter p(&pm);
                p.setRenderHint(QPainter::Antialiasing);
                p.scale(logical / 16.0, logical / 16.0);
                // three puffs on a flat base, in a 16 x 16 box
                QPainterPath cloud;
                cloud.setFillRule(Qt::WindingFill);
                cloud.addEllipse(QPointF(8.3, 6.6), 4.4, 4.4);
                cloud.addEllipse(QPointF(3.9, 9.6), 3.0, 3.0);
                cloud.addEllipse(QPointF(12.3, 9.2), 3.3, 3.3);
                cloud.addRoundedRect(QRectF(3.9, 8.0, 8.4, 4.6), 1.2, 1.2);
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawPath(cloud.simplified());
                p.end();
                ic.addPixmap(pm);
            }
        }
        return ic;
    }();
    for (int k = 0; k < roots.size(); ++k) {
        if (roots[k].server) continue;                  // a share keeps its own icon
        const QModelIndex i = synthetic(k, 0);
        emit dataChanged(i, i, {Qt::DecorationRole});
    }
}

void FSRoots::setNetworkIcon(const QIcon &icon)
{
    networkIcon = icon;
    for (int s = 0; s < servers.size(); ++s) {
        const QModelIndex i = serverRow(s, 0);
        emit dataChanged(i, i, {Qt::DecorationRole});
    }
}

QFileSystemModel *FSRoots::fs() const
{
    return qobject_cast<QFileSystemModel*>(sourceModel());
}

void FSRoots::setSourceModel(QAbstractItemModel *source)
{
    beginResetModel();
    if (sourceModel()) disconnect(sourceModel(), nullptr, this, nullptr);
    QAbstractProxyModel::setSourceModel(source);
    if (source) {
        connect(source, &QAbstractItemModel::dataChanged, this, &FSRoots::onDataChanged);
        connect(source, &QAbstractItemModel::headerDataChanged,
                this, &FSRoots::onHeaderDataChanged);
        connect(source, &QAbstractItemModel::rowsAboutToBeInserted,
                this, &FSRoots::onRowsAboutToBeInserted);
        connect(source, &QAbstractItemModel::rowsInserted, this, &FSRoots::onRowsInserted);
        connect(source, &QAbstractItemModel::rowsAboutToBeRemoved,
                this, &FSRoots::onRowsAboutToBeRemoved);
        connect(source, &QAbstractItemModel::rowsRemoved, this, &FSRoots::onRowsRemoved);
        connect(source, &QAbstractItemModel::rowsAboutToBeMoved,
                this, &FSRoots::onRowsAboutToBeMoved);
        connect(source, &QAbstractItemModel::rowsMoved, this, &FSRoots::onRowsMoved);
        connect(source, &QAbstractItemModel::columnsAboutToBeInserted,
                this, &FSRoots::onColumnsAboutToBeInserted);
        connect(source, &QAbstractItemModel::columnsInserted,
                this, &FSRoots::onColumnsInserted);
        connect(source, &QAbstractItemModel::columnsAboutToBeRemoved,
                this, &FSRoots::onColumnsAboutToBeRemoved);
        connect(source, &QAbstractItemModel::columnsRemoved,
                this, &FSRoots::onColumnsRemoved);
        connect(source, &QAbstractItemModel::layoutAboutToBeChanged,
                this, &FSRoots::onLayoutAboutToBeChanged);
        connect(source, &QAbstractItemModel::layoutChanged, this, &FSRoots::onLayoutChanged);
        connect(source, &QAbstractItemModel::modelAboutToBeReset,
                this, &FSRoots::onModelAboutToBeReset);
        connect(source, &QAbstractItemModel::modelReset, this, &FSRoots::onModelReset);
    }
    for (Root &r : roots)
        r.src = fs() ? QPersistentModelIndex(fs()->index(r.info.path)) : QPersistentModelIndex();
    endResetModel();
}

FSRoots::Root FSRoots::makeRoot(const CloudRoots::Root &info) const
{
    Root r;
    r.info = info;
    if (fs()) r.src = QPersistentModelIndex(fs()->index(info.path));
    return r;
}

void FSRoots::removeRoot(int k)
{
    const QModelIndex parent = parentOfRoot(k);
    const int row = rowOfRoot(k);
    beginRemoveRows(parent, row, row);
    roots.removeAt(k);
    endRemoveRows();
}

void FSRoots::setRoots(const QList<CloudRoots::Root> &wanted)
{
    // gone: remove from the end so the rows above keep their numbers
    for (int k = roots.size() - 1; k >= 0; --k) {
        if (roots[k].server) continue;                  // a network share: setNetwork's
        bool keep = false;
        for (const CloudRoots::Root &w : wanted) keep |= w.path == roots[k].info.path;
        if (keep && roots[k].src.isValid()) continue;
        removeRoot(k);
    }
    // kept: refresh the name; new: append
    for (const CloudRoots::Root &w : wanted) {
        int k = -1;
        for (int i = 0; i < roots.size(); ++i)
            if (!roots[i].server && roots[i].info.path == w.path) k = i;
        if (k >= 0) {
            if (roots[k].info.name != w.name || roots[k].info.provider != w.provider) {
                roots[k].info = w;
                const QModelIndex i = synthetic(k, 0);
                emit dataChanged(i, i);
            }
            continue;
        }
        /*  Resolve the node BEFORE announcing the row: fs()->index(path) may create
            nodes along the path, and any signal that sends is forwarded against the
            row count as it stands. */
        Root r = makeRoot(w);
        if (!r.src.isValid()) continue;     // the folder is not there
        const int row = sourceTopRows() + topRootCount();
        beginInsertRows(QModelIndex(), row, row);
        roots << r;
        endInsertRows();
    }
}

void FSRoots::setNetwork(const QList<NetServers::Server> &wantedServers,
                         const QList<NetServers::Share> &wantedShares)
{
    auto serverId = [this](const QString &name) -> quint32 {
        for (const Server &sv : std::as_const(servers)) if (sv.name == name) return sv.id;
        return 0;
    };
    auto nameOfId = [this](quint32 id) -> QString {
        for (const Server &sv : std::as_const(servers)) if (sv.id == id) return sv.name;
        return QString();
    };
    QSet<QString> wantedNames;
    for (const NetServers::Server &w : wantedServers) wantedNames.insert(w.name);

    // shares gone, moved to another server, or whose server is gone
    for (int k = roots.size() - 1; k >= 0; --k) {
        if (!roots[k].server) continue;
        const QString server = nameOfId(roots[k].server);
        bool keep = false;
        for (const NetServers::Share &w : wantedShares)
            keep |= w.path == roots[k].info.path && w.server == server;
        if (keep && wantedNames.contains(server) && roots[k].src.isValid()) continue;
        removeRoot(k);
    }
    // servers gone (their shares went above)
    const int base = sourceTopRows() + topRootCount();
    for (int s = servers.size() - 1; s >= 0; --s) {
        if (wantedNames.contains(servers[s].name)) continue;
        beginRemoveRows(QModelIndex(), base + s, base + s);
        servers.removeAt(s);
        endRemoveRows();
    }
    // servers new, in name order
    for (const NetServers::Server &w : wantedServers) {
        if (serverId(w.name)) continue;
        int pos = 0;
        while (pos < servers.size()
               && QString::compare(servers[pos].name, w.name, Qt::CaseInsensitive) < 0)
            ++pos;
        beginInsertRows(QModelIndex(), base + pos, base + pos);
        servers.insert(pos, {w.name, nextServerId++});
        endInsertRows();
    }
    // shares new; a kept one renamed
    for (const NetServers::Share &w : wantedShares) {
        const quint32 id = serverId(w.server);
        if (!id) continue;
        int k = -1;
        for (int i = 0; i < roots.size(); ++i)
            if (roots[i].server == id && roots[i].info.path == w.path) k = i;
        if (k >= 0) {
            if (roots[k].info.name != w.name) {
                roots[k].info.name = w.name;
                const QModelIndex i = synthetic(k, 0);
                emit dataChanged(i, i);
            }
            continue;
        }
        Root r = makeRoot({w.path, w.name, w.server});
        if (!r.src.isValid()) continue;
        r.server = id;
        int s = 0;
        while (servers[s].id != id) ++s;
        const int row = sharesOf(id);
        beginInsertRows(serverRow(s, 0), row, row);
        roots << r;
        endInsertRows();
    }
}

QString FSRoots::serverName(const QModelIndex &proxy) const
{
    const int s = serverOf(proxy);
    return s >= 0 ? servers[s].name : QString();
}

QModelIndex FSRoots::serverIndex(const QString &name) const
{
    for (int s = 0; s < servers.size(); ++s)
        if (servers[s].name == name) return serverRow(s, 0);
    return QModelIndex();
}

int FSRoots::topRootCount() const
{
    int n = 0;
    for (const Root &r : roots) if (!r.server) ++n;
    return n;
}

int FSRoots::sharesOf(quint32 server) const
{
    int n = 0;
    for (const Root &r : roots) if (r.server == server) ++n;
    return n;
}

int FSRoots::rootAt(quint32 server, int pos) const
{
    for (int k = 0; k < roots.size(); ++k)
        if (roots[k].server == server && pos-- == 0) return k;
    return -1;
}

int FSRoots::rowOfRoot(int k) const
{
    int pos = 0;
    for (int i = 0; i < k; ++i) if (roots[i].server == roots[k].server) ++pos;
    return roots[k].server ? pos : sourceTopRows() + pos;
}

QModelIndex FSRoots::parentOfRoot(int k) const
{
    if (k < 0 || k >= roots.size() || !roots[k].server) return QModelIndex();
    for (int s = 0; s < servers.size(); ++s)
        if (servers[s].id == roots[k].server) return serverRow(s, 0);
    return QModelIndex();
}

QModelIndex FSRoots::serverRow(int s, int column) const
{
    if (s < 0 || s >= servers.size()) return QModelIndex();
    return createIndex(sourceTopRows() + topRootCount() + s, column,
                       serverTag(servers[s].id));
}

bool FSRoots::isServerRow(const QModelIndex &proxy) const
{
    return proxy.isValid() && proxy.model() == this && isServerTag(proxy.internalId());
}

int FSRoots::serverOf(const QModelIndex &proxy) const
{
    if (!isServerRow(proxy)) return -1;
    const quint32 id = quint32(proxy.internalId() >> 3);
    for (int s = 0; s < servers.size(); ++s) if (servers[s].id == id) return s;
    return -1;
}

QStringList FSRoots::rootPaths() const
{
    QStringList paths;
    for (const Root &r : roots) paths << r.info.path;
    return paths;
}

int FSRoots::sourceTopRows() const
{
    return sourceModel() ? sourceModel()->rowCount() : 0;
}

int FSRoots::rootOfPointer(const void *ptr) const
{
    if (!ptr) return -1;
    for (int k = 0; k < roots.size(); ++k)
        if (roots[k].src.isValid() && roots[k].src.internalPointer() == ptr) return k;
    return -1;
}

int FSRoots::rootOf(const QModelIndex &src) const
{
    if (!src.isValid() || src.model() != sourceModel()) return -1;
    return rootOfPointer(src.internalPointer());
}

QModelIndex FSRoots::identity(const QModelIndex &src) const
{
    if (!src.isValid()) return QModelIndex();
    return createIndex(src.row(), src.column(), src.internalPointer());
}

QModelIndex FSRoots::synthetic(int k, int column) const
{
    if (k < 0 || k >= roots.size() || !roots[k].src.isValid()) return QModelIndex();
    return createIndex(rowOfRoot(k), column, tag(roots[k].src.internalPointer()));
}

QModelIndex FSRoots::asParent(const QModelIndex &srcParent) const
{
    if (!srcParent.isValid()) return QModelIndex();
    const int k = rootOf(srcParent);
    return k >= 0 ? synthetic(k, srcParent.column()) : identity(srcParent);
}

bool FSRoots::isSynthetic(const QModelIndex &proxy) const
{
    return proxy.isValid() && proxy.model() == this && isTagged(proxy.internalPointer());
}

bool FSRoots::isDuplicate(const QModelIndex &proxy) const
{
    return proxy.isValid() && proxy.model() == this && !isTagged(proxy.internalPointer())
        && !isServerRow(proxy) && rootOfPointer(proxy.internalPointer()) >= 0;
}

QModelIndex FSRoots::mapToSource(const QModelIndex &proxy) const
{
    if (!proxy.isValid() || !sourceModel()) return QModelIndex();
    if (isServerRow(proxy)) return QModelIndex();       // nothing behind it
    if (isSynthetic(proxy)) {
        const int k = rootOfPointer(untag(proxy.internalPointer()));
        if (k < 0) return QModelIndex();
        const QModelIndex s = roots[k].src;
        return s.sibling(s.row(), proxy.column());
    }
    return createSourceIndex(proxy.row(), proxy.column(), proxy.internalPointer());
}

QModelIndex FSRoots::mapFromSource(const QModelIndex &source) const
{
    if (!source.isValid()) return QModelIndex();
    const int k = rootOf(source);
    return k >= 0 ? synthetic(k, source.column()) : identity(source);
}

QModelIndex FSRoots::index(int row, int column, const QModelIndex &parent) const
{
    if (!sourceModel() || row < 0 || column < 0) return QModelIndex();
    if (!parent.isValid()) {
        const int top = sourceTopRows();
        if (row < top) return identity(sourceModel()->index(row, column));
        if (column >= columnCount()) return QModelIndex();
        const int nTop = topRootCount();
        if (row < top + nTop) return synthetic(rootAt(0, row - top), column);
        return serverRow(row - top - nTop, column);
    }
    if (parent.column() > 0 || isDuplicate(parent)) return QModelIndex();
    if (isServerRow(parent)) {
        if (column >= columnCount()) return QModelIndex();
        const int s = serverOf(parent);
        return s >= 0 ? synthetic(rootAt(servers[s].id, row), column) : QModelIndex();
    }
    return identity(sourceModel()->index(row, column, mapToSource(parent)));
}

QModelIndex FSRoots::parent(const QModelIndex &child) const
{
    if (!child.isValid() || isServerRow(child)) return QModelIndex();
    if (isSynthetic(child))
        return parentOfRoot(rootOfPointer(untag(child.internalPointer())));
    return asParent(mapToSource(child).parent());
}

QModelIndex FSRoots::sibling(int row, int column, const QModelIndex &idx) const
{
    if (!idx.isValid()) return QModelIndex();
    return index(row, column, parent(idx));
}

int FSRoots::rowCount(const QModelIndex &parent) const
{
    if (!sourceModel()) return 0;
    if (!parent.isValid()) return sourceTopRows() + topRootCount() + int(servers.size());
    if (parent.column() > 0 || isDuplicate(parent)) return 0;
    if (isServerRow(parent)) {
        const int s = serverOf(parent);
        return s >= 0 ? sharesOf(servers[s].id) : 0;
    }
    return sourceModel()->rowCount(mapToSource(parent));
}

int FSRoots::columnCount(const QModelIndex &parent) const
{
    if (!sourceModel()) return 0;
    if (isServerRow(parent)) return sourceModel()->columnCount();
    return sourceModel()->columnCount(mapToSource(parent));
}

bool FSRoots::hasChildren(const QModelIndex &parent) const
{
    if (!sourceModel()) return false;
    if (!parent.isValid()) return rowCount() > 0 || sourceModel()->hasChildren();
    if (isDuplicate(parent)) return false;
    /*  A server always shows an expander: expanding one with nothing connected is how
        the user connects to it (FSTree). */
    if (isServerRow(parent)) return parent.column() == 0;
    return sourceModel()->hasChildren(mapToSource(parent));
}

bool FSRoots::canFetchMore(const QModelIndex &parent) const
{
    if (!sourceModel() || isDuplicate(parent) || isServerRow(parent)) return false;
    return sourceModel()->canFetchMore(mapToSource(parent));
}

void FSRoots::fetchMore(const QModelIndex &parent)
{
    if (!sourceModel() || isDuplicate(parent) || isServerRow(parent)) return;
    sourceModel()->fetchMore(mapToSource(parent));
}

QVariant FSRoots::data(const QModelIndex &proxy, int role) const
{
    if (!proxy.isValid() || !sourceModel()) return QVariant();
    if (isServerRow(proxy)) {
        const int s = serverOf(proxy);
        if (s < 0) return QVariant();
        if (role == NetServerRole) return servers[s].name;
        if (role == CloudRootRole || role == CloudDuplicateRole || role == NetShareRole)
            return false;
        if (proxy.column() != 0) return QVariant();
        if (role == Qt::DisplayRole || role == Qt::EditRole) return servers[s].name;
        if (role == Qt::DecorationRole && !networkIcon.isNull()) return networkIcon;
        if (role == Qt::ToolTipRole)
            return tr("%1: a computer on the network.\n"
                      "Click or expand it to connect to one of its shares.")
                .arg(servers[s].name);
        return QVariant();
    }
    if (role == CloudRootRole) return isSynthetic(proxy);
    if (role == CloudDuplicateRole) return isDuplicate(proxy);
    if (role == NetServerRole) return QVariant();
    if (role == NetShareRole) {
        if (!isSynthetic(proxy)) return false;
        const int k = rootOfPointer(untag(proxy.internalPointer()));
        return k >= 0 && roots[k].server != 0;
    }
    if (proxy.column() == 0 && isSynthetic(proxy)) {
        const int k = rootOfPointer(untag(proxy.internalPointer()));
        if (k >= 0) {
            if (role == Qt::DisplayRole || role == Qt::EditRole)
                return roots[k].info.name;
            if (role == Qt::DecorationRole && !roots[k].server && !cloudIcon.isNull())
                return cloudIcon;
            if (role == Qt::ToolTipRole) {
                if (roots[k].server)
                    return tr("%1 on %2\n%3").arg(roots[k].info.name,
                                                   roots[k].info.provider,
                                                   roots[k].info.path);
                return roots[k].info.name + "\n" + roots[k].info.path;
            }
        }
    }
    return sourceModel()->data(mapToSource(proxy), role);
}

Qt::ItemFlags FSRoots::flags(const QModelIndex &proxy) const
{
    if (isServerRow(proxy)) return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    return QAbstractProxyModel::flags(proxy);
}

QVariant FSRoots::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (!sourceModel()) return QVariant();
    return sourceModel()->headerData(section, orientation, role);
}

/*------------------------------------------------------------------------------
Signal forwarding
------------------------------------------------------------------------------*/

void FSRoots::onDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight,
                            const QList<int> &roles)
{
    if (!topLeft.isValid() || !bottomRight.isValid()) return;
    emit dataChanged(identity(topLeft), identity(bottomRight), roles);
    /*  A root's node changed (its image count arrived): the row the user sees is the
        synthetic one. */
    const QModelIndex p = topLeft.parent();
    for (int k = 0; k < roots.size(); ++k) {
        const QModelIndex s = roots[k].src;
        if (!s.isValid() || s.parent() != p) continue;
        if (s.row() < topLeft.row() || s.row() > bottomRight.row()) continue;
        emit dataChanged(synthetic(k, topLeft.column()), synthetic(k, bottomRight.column()),
                         roles);
    }
}

void FSRoots::onHeaderDataChanged(Qt::Orientation orientation, int first, int last)
{
    emit headerDataChanged(orientation, first, last);
}

void FSRoots::onRowsAboutToBeInserted(const QModelIndex &parent, int first, int last)
{
    beginInsertRows(asParent(parent), first, last);
}

void FSRoots::onRowsInserted(const QModelIndex &, int, int)
{
    endInsertRows();
}

void FSRoots::dropRootsUnder(const QModelIndex &parent, int first, int last)
{
    for (int k = roots.size() - 1; k >= 0; --k) {
        for (QModelIndex a = roots[k].src; a.isValid(); a = a.parent()) {
            if (a.parent() != parent || a.row() < first || a.row() > last) continue;
            removeRoot(k);
            break;
        }
    }
}

void FSRoots::onRowsAboutToBeRemoved(const QModelIndex &parent, int first, int last)
{
    dropRootsUnder(parent, first, last);
    beginRemoveRows(asParent(parent), first, last);
}

void FSRoots::onRowsRemoved(const QModelIndex &, int, int)
{
    endRemoveRows();
}

void FSRoots::onRowsAboutToBeMoved(const QModelIndex &srcParent, int first, int last,
                                   const QModelIndex &dstParent, int dstRow)
{
    beginMoveRows(asParent(srcParent), first, last, asParent(dstParent), dstRow);
}

void FSRoots::onRowsMoved(const QModelIndex &, int, int, const QModelIndex &, int)
{
    endMoveRows();
}

void FSRoots::onColumnsAboutToBeInserted(const QModelIndex &parent, int first, int last)
{
    beginInsertColumns(asParent(parent), first, last);
}

void FSRoots::onColumnsInserted(const QModelIndex &, int, int)
{
    endInsertColumns();
}

void FSRoots::onColumnsAboutToBeRemoved(const QModelIndex &parent, int first, int last)
{
    beginRemoveColumns(asParent(parent), first, last);
}

void FSRoots::onColumnsRemoved(const QModelIndex &, int, int)
{
    endRemoveColumns();
}

void FSRoots::onLayoutAboutToBeChanged(const QList<QPersistentModelIndex> &parents,
                                       QAbstractItemModel::LayoutChangeHint hint)
{
    layoutParents.clear();
    for (const QPersistentModelIndex &p : parents)
        layoutParents << QPersistentModelIndex(asParent(p));
    emit layoutAboutToBeChanged(layoutParents, hint);

    layoutProxy.clear();
    layoutSource.clear();
    layoutSynthetic.clear();
    layoutServer.clear();
    const QModelIndexList persistent = persistentIndexList();
    for (const QModelIndex &pi : persistent) {
        layoutProxy << QPersistentModelIndex(pi);
        layoutSource << QPersistentModelIndex(mapToSource(pi));
        layoutSynthetic << isSynthetic(pi);
        layoutServer << (isServerRow(pi) ? quint32(pi.internalId() >> 3) : 0u);
    }
}

void FSRoots::onLayoutChanged(const QList<QPersistentModelIndex> &,
                              QAbstractItemModel::LayoutChangeHint hint)
{
    for (int i = 0; i < layoutProxy.size(); ++i) {
        const QModelIndex s = layoutSource.at(i);
        QModelIndex now;
        if (layoutServer.at(i)) {
            /*  A server row: nothing in the source moved it. Re-made from its id, as
                the source's top-level row count is what places it. */
            for (int sv = 0; sv < servers.size(); ++sv)
                if (servers[sv].id == layoutServer.at(i))
                    now = serverRow(sv, layoutProxy.at(i).column());
        }
        else if (s.isValid()) {
            if (layoutSynthetic.at(i)) now = synthetic(rootOf(s), s.column());
            else now = identity(s);
        }
        changePersistentIndex(layoutProxy.at(i), now);
    }
    layoutProxy.clear();
    layoutSource.clear();
    layoutSynthetic.clear();
    layoutServer.clear();
    emit layoutChanged(layoutParents, hint);
    layoutParents.clear();
}

void FSRoots::onModelAboutToBeReset()
{
    beginResetModel();
}

void FSRoots::onModelReset()
{
    for (Root &r : roots)
        r.src = fs() ? QPersistentModelIndex(fs()->index(r.info.path)) : QPersistentModelIndex();
    /*  A root whose folder is gone has no row to stand for: dropped inside the reset, so
        no row count counts it. */
    roots.removeIf([](const Root &r) { return !r.src.isValid(); });
    endResetModel();
}
