#ifndef SELECTION_H
#define SELECTION_H

#include <QtWidgets>
#include "Datamodel/datamodel.h"
#include "Views/iconview.h"
#include "Views/tableview.h"

class Selection : public QObject
{
    Q_OBJECT
public:
    Selection(QWidget *parent, DataModel *dm, IconView *thumbView,
              IconView *gridView, TableView *tableView);
    void select(const QString &fPath, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void select(int sfRow, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void select(QModelIndex sfIdx,
                Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                QString src = "");
    void select(QModelIndex sfIdx, QModelIndex sfIdx2);
    void updateCurrentIndex(QModelIndex sfIdx);
    void setCurrentIndex(QModelIndex sfIdx, bool clearSelection = true);
    void setCurrentRow(int sfRow);
    void setCurrentPath(QString &fPath);
    void toggleSelect(QModelIndex sfIdx);
    void selectRows(const QList<int> &sfRows, bool add);
    void all();
    void random();
    QModelIndex nearestSelectedIndex(int sfRow);
    void invert();
    void chkForDeselection(int sfRow);
    bool isSelected(int sfRow);
    int startSelectionBlock(int rowInBlock);
    int endSelectionBlock(int rowInBlock);
    void clear();
    int count();
    void save(QString src = "");
    void recover(QString src = "");
    /*  recover() for after a FILTER: the saved rows the proxy still shows are selected
        again, the hidden ones dropped. Returns false, touching nothing, when the saved
        CURRENT row is hidden -- the caller then picks a new current itself. */
    bool recoverVisible(QString src = "");
    //void report();
    QString diagnostics();

    /*  FROZEN (Compare view). The selection is held to the compared images and only the
        current index may move, and only onto one of them. See Selection::freeze. */
    void freeze(const QModelIndexList &sfRows);
    void unfreeze();
    bool isFrozen() const { return !frozenKeys.isEmpty(); }
    bool isFrozenMember(const QModelIndex &sfIdx) const;

    QModelIndexList selectedRows;
    QModelIndexList selectedIndexes;
    QModelIndexList dmSelectedRows;
    QModelIndexList dmSelectedIndexes;
    QModelIndex dmCurrentIndex;
    QItemSelectionModel *sm;

signals:
    void fileSelectionChange(QModelIndex idx,
                        QModelIndex idx2 = QModelIndex(),
                        bool clearSelection = false,
                        QString src = "Selection::setCurrentIndex");
    void updateChange(int sfRow, bool isCurrent = true, QString src = "");
    void updateStatus(bool, QString, QString);
    void updateCurrent(QModelIndex sfIdx, int instance);
    void updateMissingThumbnails();
    // current moved while frozen (thumb click, nav key): the compare grid follows
    void frozenCurrentChange(QModelIndex sfIdx);

public slots:
    void selectionChanged(const QItemSelection &selected, const QItemSelection &deselected);
    void next(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void prev(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void up(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void down(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void first(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void last(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void nextPage(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void prevPage(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void nextPick(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void prevPick(Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void okToSelect(bool isOk);

private:
    QMutex mutex;
    DataModel *dm;
    IconView *thumbView;
    IconView *gridView;
    TableView *tableView;
    /*  ROWS, NOT QModelIndexes.

        These were QModelIndex members held across model changes, and a proxy index does
        not survive one. SortFilter::filterChange calls invalidate(), which clears the
        proxy's mapping and emits layoutChanged WITHOUT a persistent-index remapping (see
        its own comment) -- so a stored index keeps reporting isValid() true, because row,
        column and model are still set, while its internalPointer() is a freed
        QSortFilterProxyModelPrivate::Mapping. Touching it then segfaults inside
        proxy_to_source, which isValid() cannot protect against.

        Setting a color or a rating calls MW::filterChange, so the ordinary cull sequence
        -- press 1, then Shift+Left -- was a crash: Selection::prev asks
        sm->isSelected(shiftExtendIndex) and dereferences the dead mapping
        (Winnow-2026-09-10-105705.ips).

        KEYS, NOT ROWS, EITHER. A stored proxy row survived the invalidate, but it named
        whatever image the filter moved into that row, and MW::filterChange keeps the
        current image through Selection::recoverVisible, which does not pass through
        updateCurrentIndex -- so nothing re-armed the anchor. Select #4196, filter down,
        Shift+click #4144: the old anchor row was past the end of the shrunken proxy,
        shiftIdx() returned invalid, and Shift+click silently did nothing (or, when the
        row was still in range, extended from the wrong image).

        The image key (G::KeyRole) is resolved against the proxy AS IT IS NOW by
        shiftRow(). An anchor the filter hid falls back to the current image, which
        MW::filterChange always leaves visible. */
    QString shiftAnchorKey;
    QString shiftExtendKey;
    void setShiftAnchor(const QModelIndex &sfIdx);
    void setShiftExtend(const QModelIndex &sfIdx);
    // current proxy row for a key; -1 when unset, gone, or hidden by the filter
    int shiftRow(const QString &key) const;
    // anchor row now, else the current row
    int shiftAnchorRow() const;
    // extend row now, else the anchor row
    int shiftExtendRow() const;
    /*  The proxy index for a row, built against the CURRENT proxy. Invalid when the row
        is unset or no longer exists. */
    QModelIndex shiftIdx(int row) const;

    bool ok;
    // fPath keys, not rows or indexes, for the reason given above shiftAnchorKey
    QSet<QString> frozenKeys;

    bool isDebug;
};

#endif // SELECTION_H
