#include "selection.h"
#include "Main/global.h"

/*
    The DataModel selection model (dm->selectionModel) operations occur here.

    The selection model behavior is different than the default:

        • the selected rows must be greater than zero
        • the current row must be selected

        This behavior is enfored in Selection::currentIndex and Selection::toggle.
        If multiple rows are selected and the current row is deselected then the
        nearest selected row will be set as the current index.

    Current Index:

        The current index is managed in the DataModel, NOT in the selection model.

        • currentDmIdx, currentSfIdx
        • currentDmRow, currentSfRow

        IconViewDelegate::paint uses dm->currentSfIdx to identify the current index and
        paints it with a yellow border.

    Views

        There are three views of the DataModel: ThumbView, GridView and TableView.

        The views all use the same dm->selectionModel (sm) and are updated by:

            • sm->select
            • sm->setCurrentIndex
*/

Selection::Selection(QWidget *parent,
                     DataModel *dm,
                     IconView *thumbView,
                     IconView *gridView,
                     TableView *tableView) : QObject(parent)
{
    if (G::isLogger) G::log("Selection::Selection");
    this->dm = dm;
    this->thumbView = thumbView;
    this->gridView = gridView;
    this->tableView = tableView;
    sm = dm->selectionModel;
    // disable selection until a datamodel has been loaded
    ok = false;
    isDebug = false;
}

void Selection::setCurrentPath(QString &fPath)
{
    if (G::isLogger || isDebug) G::log("Selection::current QString");
    setCurrentIndex(dm->proxyIndexFromKey(fPath));
}

void Selection::setCurrentRow(int sfRow)
{
    if (G::isLogger || isDebug) G::log("Selection::current row");
    if (G::isFlowLogger) G::log("Selection::setCurrentRow", "row = " + QString::number(sfRow));
    setCurrentIndex(dm->sf->index(sfRow, 0));
}

void Selection::setCurrentIndex(QModelIndex sfIdx, bool clearSelection)
/*
    This is the start for the core program flow (see top of mainwindow.cpp)
*/
{
    if (dm->loadingModel) {
        QString msg = "Collecting image files in folder(s), please wait a sec.";
        G::popup->showPopup(msg);
        // qApp->processEvents();
        return;

    }

    if (!sfIdx.isValid()) {
        QString msg = "Invalid index.";
        G::issue("Warning", msg, "Selection::setCurrentIndex", sfIdx.row());
        return;
    }

    if (G::isLogger || G::isFlowLogger || isDebug)
    {
        G::log("");
        G::log("Selection::setCurrentIndex", "row = " + QString::number(sfIdx.row()) +
               " clearSelection = " + QVariant(clearSelection).toString());
    }
    /*
    qDebug() << "Selection::setCurrentIndex"
             << "sfRow =" << sfIdx.row()
             << "clearSelection = =" << clearSelection
                ; //*/

    /* Frozen: the current index may only move to one of the frozen images, and the
       selection is never cleared. */
    if (isFrozen()) {
        if (!isFrozenMember(sfIdx)) return;
        clearSelection = false;
        sm->setCurrentIndex(sfIdx, QItemSelectionModel::NoUpdate);
        emit frozenCurrentChange(sfIdx);
    }

    updateCurrentIndex(sfIdx);

    if (clearSelection) {
        sm->setCurrentIndex(sfIdx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }

    bool isFileSelectionChange = true;
    /*
    qDebug() << "Selection::setCurrentIndex about to emit loadConcurrent"
             << "isFileSelectionChange =" << isFileSelectionChange
             << "sfIdx.row() =" << sfIdx.row()
        ;
        //*/

    // select the new image, load in ImageCache
    emit updateChange(sfIdx.row(), isFileSelectionChange, "Selection::setCurrentIndex");
}

void Selection::updateCurrentIndex(QModelIndex sfIdx)
{
    if (G::isLogger || G::isFlowLogger || isDebug)
        G::log("Selection::updateCurrentIndex", "row = " + QString::number(sfIdx.row()));

    // update datamodel current parameters dm->setCurrentSF(sfIdx, G::dmInstance)
    emit updateCurrent(sfIdx, G::dmInstance);
    setShiftAnchor(sfIdx);
    setShiftExtend(sfIdx);
}

void Selection::setShiftAnchor(const QModelIndex &sfIdx)
{
    shiftAnchorKey = sfIdx.isValid() ? sfIdx.data(G::KeyRole).toString() : QString();
}

void Selection::setShiftExtend(const QModelIndex &sfIdx)
{
    shiftExtendKey = sfIdx.isValid() ? sfIdx.data(G::KeyRole).toString() : QString();
}

int Selection::shiftRow(const QString &key) const
{
/*
    See shiftAnchorKey in selection.h. The key is looked up in the datamodel and mapped
    through the proxy as it is now, so a filter or sort since it was stored is harmless.
*/
    if (key.isEmpty() || dm == nullptr || dm->sf == nullptr) return -1;
    const int dmRow = dm->fPathRowValue(key);
    if (dmRow < 0 || dmRow >= dm->rowCount()) return -1;
    return dm->sf->mapFromSource(dm->index(dmRow, 0)).row();     // -1 when hidden
}

int Selection::shiftAnchorRow() const
{
    const int row = shiftRow(shiftAnchorKey);
    if (row >= 0) return row;
    // the anchor was filtered out: range from the current image, which is always shown
    return dm ? dm->currentSfRow : -1;
}

int Selection::shiftExtendRow() const
{
    const int row = shiftRow(shiftExtendKey);
    return row >= 0 ? row : shiftAnchorRow();
}

QModelIndex Selection::shiftIdx(int row) const
{
/*
    The proxy index for a stored shift row, built against the proxy AS IT IS NOW.

    See the members in selection.h: holding the QModelIndex itself did not survive a
    filter change, and the failure was a dangling internalPointer rather than an index
    that reports itself invalid.
*/
    if (row < 0 || dm == nullptr || dm->sf == nullptr) return QModelIndex();
    if (row >= dm->sf->rowCount()) return QModelIndex();
    return dm->sf->index(row, 0);
}

void Selection::select(const QString &fPath, Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || G::isFlowLogger || isDebug) G::log("Selection::select(QString)", fPath);
    //qDebug() << "Selection::select QString" << fPath;
    select(dm->proxyIndexFromKey(fPath), modifiers);
}

void Selection::select(int sfRow, Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || G::isFlowLogger || isDebug)
        G::log("Selection::select(row)", "row = " + QString::number(sfRow));
    QModelIndex sfIdx = dm->sf->index(sfRow, 0);
    //qDebug() << "Selection::select_row  sfRow =" << sfRow << "sfIdx =" << sfIdx << modifiers;
    select(sfIdx, modifiers);
}

void Selection::select(QModelIndex sfIdx, Qt::KeyboardModifiers modifiers, QString src)
{
    if (G::isLogger || G::isFlowLogger || isDebug)
        G::log("Selection::select(QModelIndex)",
               "row = " + QString::number(sfIdx.row()) +
               " src = " + src);

    if (!sfIdx.isValid()) {
        qWarning() << "Selection::select(QModelIndex) sfIdx =" << sfIdx << "invalid.";
        G::popup->showPopup("Selection is invalid");
        qApp->beep();
        G::issue("Warning",
                 "Selection invalid (out of range or after model reset)",
                 "Selection::select",
                 sfIdx.isValid() ? sfIdx.row() : -1);
        return;
    }
    else {
        // G::popUp->reset();
    }

    // frozen: modifiers cannot add to or remove from the selection, only move current
    if (isFrozen()) {
        setCurrentIndex(sfIdx, false);
        return;
    }

    if (Utilities::modifiers(modifiers, Qt::ControlModifier)) {
        toggleSelect(sfIdx);
        // if is selected set as new shiftAnchorIndex
        if (sm->isSelected(sfIdx)) {
            setShiftAnchor(sfIdx);
            setShiftExtend(sfIdx);
        }
        return;
    }

    if (Utilities::modifiers(modifiers, Qt::ShiftModifier)) {
        // qDebug() << "Selection::select  ShiftModifier from" << shiftAnchorIndex.row() << "to" << sfIdx.row();
        const int anchorRow = shiftAnchorRow();
        const QModelIndex anchorIdx = shiftIdx(anchorRow);
        if (!anchorIdx.isValid()) {
            // no anchor and no current image: say so rather than ignore the click
            G::popup->showPopup("Shift+click range: no starting image. "
                                "Click an image first, then Shift+click.");
            G::issue("Warning", "Shift range has no anchor", "Selection::select",
                     sfIdx.row());
            return;
        }
        setShiftExtend(sfIdx);
        QItemSelection selection;
        selection.select(anchorIdx, sfIdx);
        sm->select(selection, QItemSelectionModel::Select | QItemSelectionModel::Rows);

        /* Follow the extending selection: scroll the visible view(s) just enough to expose
           the cell one beyond the new selection edge, in the direction of extension. This
           keeps both the last selected item and the next item (the look-ahead) visible so
           the user can see where the selection is heading. EnsureVisible is a no-op when the
           look-ahead cell is already on screen, so the view only scrolls when needed. */
        const int extendRow = sfIdx.row();
        if (extendRow != anchorRow) {
            int direction = (extendRow > anchorRow) ? 1 : -1;
            int lookAheadRow = extendRow + direction;
            int maxRow = dm->sf->rowCount() - 1;
            if (lookAheadRow >= 0 && lookAheadRow <= maxRow) {
                if (thumbView->isVisible())
                    thumbView->ensureRowVisible(lookAheadRow, "Selection::select shift");
                if (gridView->isVisible())
                    gridView->ensureRowVisible(lookAheadRow, "Selection::select shift");
                if (tableView->isVisible())
                    tableView->ensureRowVisible(lookAheadRow, "Selection::select shift");
            }
        }
        return;
    }

    sm->clear();
    setCurrentIndex(sfIdx);
}

void Selection::okToSelect(bool isOk)
/*
    It is not ok to select while the datamodel is being built.
    Signalled by MetaRead.
*/
{
    if (G::isLogger || isDebug) G::log("Selection::okToSelect");
    ok = isOk;
}

void Selection::toggleSelect(QModelIndex sfIdx)
{
    if (G::isLogger || isDebug) G::log("Selection::toggleSelect");
    if (isFrozen()) return;

    // current index is always selected
    if (sfIdx == dm->currentSfIdx) {
        QModelIndex nextIdx = nearestSelectedIndex(sfIdx.row());
        //qDebug() << "Selection::toggleSelect  nextIdx =" << nextIdx;
        if (nextIdx.isValid()) {
            updateCurrentIndex(nextIdx);
            sm->setCurrentIndex(nextIdx, QItemSelectionModel::Select | QItemSelectionModel::Rows);

            // update delegates to show current and set focus to enable shift + direction keys
            if (thumbView->isVisible()) thumbView->updateView();
            if (gridView->isVisible()) gridView->updateView();

            emit fileSelectionChange(nextIdx, QModelIndex(), false, "Selection::toggleSelect");
        }
        else return;
    }
    QItemSelection toggleSelection;
    toggleSelection.select(sfIdx, sfIdx);
    sm->select(toggleSelection, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
}

void Selection::selectRows(const QList<int> &sfRows, bool add)
{
/*
    Select a set of proxy rows at once: the pins of a map cluster (MapView::selectRows).

    ONE QItemSelection, built from runs of consecutive rows, and one select() call --
    not a select per row, which would emit selectionChanged (and repaint three views)
    once for every image in the cluster.

    Without `add` the first row becomes current through setCurrentIndex, exactly as a
    click in the grid does (it loads the image and clears the old selection); the rest
    are then added. With `add` the rows join the selection and the current image stays.
*/
    if (G::isLogger || isDebug) G::log("Selection::selectRows");
    if (isFrozen()) return;
    QList<int> rows;
    const int n = dm->sf->rowCount();
    for (int r : sfRows) if (r >= 0 && r < n) rows.append(r);
    if (rows.isEmpty()) return;
    const int first = rows.first();
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());

    if (!add) setCurrentIndex(dm->sf->index(first, 0));
    // runs of consecutive rows, full width (RowSelection::Select)
    RowSelection::Select(sm, rows, QItemSelectionModel::Select);
}

void Selection::next(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::next");

    // check if already at last item
    if (dm->currentSfRow == (dm->sf->rowCount() - 1)) return;

    G::fileSelectionChangeSource = "Key_Right";
    if (Utilities::modifiers(modifiers, Qt::ShiftModifier)) {
        qDebug() << "Only shift key pressed";
        int row = shiftExtendRow();
        while (sm->isSelected(shiftIdx(row))) {
            if (row < 0 || row >= dm->sf->rowCount() - 1) break;
            ++row;
        }
        select(shiftIdx(row), modifiers);
    }
    else {
        int row = dm->currentSfRow;
        if (row < dm->sf->rowCount() - 1) row++;
        select(row, modifiers);
    }
}

void Selection::prev(Qt::KeyboardModifiers modifiers)
{

    // check if already at last item
    if (dm->currentSfRow == 0) return;

    G::fileSelectionChangeSource = "Key_Left";
    if (Utilities::modifiers(modifiers, Qt::ShiftModifier)) {
        // find prev unselected row
        int row = shiftExtendRow();
        while (sm->isSelected(shiftIdx(row))) {
            if (row <= 0) break;
            --row;
        }
        select(shiftIdx(row), modifiers);
    }
    else {
        if (G::isLogger || isDebug) G::log("Selection::prev");
        int row = dm->currentSfRow;
        if (row > 0) row--;
        select(row, modifiers);
    }
}

void Selection::up(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::up");
    G::fileSelectionChangeSource = "Key_Up";
    if (gridView->isVisible()) {
        int row = dm->currentSfRow;
        if (Utilities::modifiers(modifiers, Qt::ShiftModifier))
            row = startSelectionBlock(shiftExtendRow());
        select(gridView->upIndex(row), modifiers);
    }
    if (tableView->isVisible()) {
        prev(modifiers);
    }
}

void Selection::down(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::down");
    G::fileSelectionChangeSource = "Key_Down";
    if (gridView->isVisible()) {
        int row = dm->currentSfRow;
        if (Utilities::modifiers(modifiers, Qt::ShiftModifier))
            row = endSelectionBlock(shiftExtendRow());
        select(gridView->downIndex(row), modifiers);
        return;
    }
    if (tableView->isVisible()) {
        next(modifiers);
        return;
    }
}

void Selection::first(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::home");
    G::fileSelectionChangeSource = "Key_Home";
    select(0, modifiers);
}

void Selection::last(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::end");
    G::fileSelectionChangeSource = "Key_End";
    select(dm->sf->rowCount() - 1, modifiers);
}

void Selection::prevPage(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::prevPage");
    // qDebug() << "Selection::prevPage";
    G::fileSelectionChangeSource = "Key_PageDown";
    int fromRow = dm->currentSfRow;
    if (Utilities::modifiers(modifiers, Qt::ShiftModifier)) fromRow = shiftExtendRow();
    if (gridView->isVisible()) {
        select(gridView->pageUpIndex(fromRow), modifiers);
        return;
    }
    if (thumbView->isVisible()) {
        select(thumbView->pageUpIndex(fromRow), modifiers);
        return;
    }
    if (tableView->isVisible()) {
        select(tableView->pageUpIndex(fromRow), modifiers);
        return;
    }
}

void Selection::nextPage(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::nextPage");
    // qDebug() << "Selection::nextPage";
    G::fileSelectionChangeSource = "Key_PageUp";
    int fromRow = dm->currentSfRow;
    if (Utilities::modifiers(modifiers, Qt::ShiftModifier)) fromRow = shiftExtendRow();
    if (gridView->isVisible()) {
        select(gridView->pageDownIndex(fromRow), modifiers);
        return;
    }
    if (thumbView->isVisible()) {
        select(thumbView->pageDownIndex(fromRow), modifiers);
        return;
    }
    if (tableView->isVisible()) {
        select(tableView->pageDownIndex(fromRow), modifiers);
        return;
    }
}

void Selection::nextPick(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::nextPick");
    select(dm->nextPick(), modifiers);
}

void Selection::prevPick(Qt::KeyboardModifiers modifiers)
{
    if (G::isLogger || isDebug) G::log("Selection::prevPick");
    select(dm->prevPick(), modifiers);
}

void Selection::all()
{
    if (G::isLogger || isDebug) G::log("Selection::all");
    if (isFrozen()) return;
    QItemSelection selection;
    QModelIndex first = dm->sf->index(0, 0);
    QModelIndex last = dm->sf->index(dm->sf->rowCount() - 1, 0);
    selection.select(first, last);
    sm->select(selection,
               QItemSelectionModel::Clear |
               QItemSelectionModel::Select |
               QItemSelectionModel::Current |
               QItemSelectionModel::Rows);
}

void Selection::random()
{
    if (G::isLogger || isDebug) G::log("Selection::random");
    setCurrentRow(QRandomGenerator::global()->generate() % static_cast<int>(dm->sf->rowCount()));
}

QModelIndex Selection::nearestSelectedIndex(int sfRow)
{
    if (G::isLogger || isDebug) G::log("Selection::nearestSelectedIndex", "row =" + QString::number(sfRow));
    int frwd = sfRow + 1;
    int back = sfRow - 1;
    int rowCount = dm->sf->rowCount();
    QModelIndex idx;
    while (back >= 0 || frwd < rowCount) {
        if (back >= 0) idx = dm->sf->index(back, 0);
        if (sm->selectedIndexes().contains(idx)) return idx;
        if (frwd < rowCount) idx = dm->sf->index(frwd, 0);
        if (sm->selectedIndexes().contains(idx)) return idx;
        --back;
        ++frwd;
    }
    // not found, return invalid index
    return QModelIndex();

}

void Selection::invert()
{
    if (G::isLogger || isDebug) G::log("Selection::invert");
    if (isFrozen()) return;

    QItemSelection all;
    QModelIndex firstIndex = dm->sf->index(0, 0);
    QModelIndex lastIndex = dm->sf->index(dm->sf->rowCount() - 1, G::TotalColumns - 1);
    all.select(firstIndex, lastIndex);
    sm->select(all, QItemSelectionModel::Toggle);
    QModelIndex idx = nearestSelectedIndex(dm->currentSfRow);
    bool clearSelection = false;
    setCurrentIndex(idx, clearSelection);
}

void Selection::freeze(const QModelIndexList &sfRows)
{
/*
    Compare view holds the selection to the images in its grid: thumbnail clicks and
    navigation keys may move the current (yellow) image among them, nothing may add,
    remove or replace one. The selection is set to exactly sfRows first, which drops any
    selected images beyond the grid limit so the thumbnails match the grid.

    Cleared by unfreeze() when the view mode changes or the folder is reset.
*/
    if (G::isLogger || isDebug) G::log("Selection::freeze");
    frozenKeys.clear();
    QItemSelection selection;
    for (const QModelIndex &idx : sfRows) {
        QModelIndex sfIdx = dm->sf->index(idx.row(), 0);
        frozenKeys.insert(sfIdx.data(G::KeyRole).toString());
        selection.select(sfIdx, sfIdx);
    }
    sm->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

void Selection::unfreeze()
{
    if (G::isLogger || isDebug) G::log("Selection::unfreeze");
    frozenKeys.clear();
}

bool Selection::isFrozenMember(const QModelIndex &sfIdx) const
{
    if (!sfIdx.isValid()) return false;
    QString key = dm->sf->index(sfIdx.row(), 0).data(G::KeyRole).toString();
    return frozenKeys.contains(key);
}

bool Selection::isSelected(int sfRow)
{
    if (G::isLogger || isDebug) G::log("Selection::isSelectedn");
    return sm->isSelected(dm->sf->index(sfRow, 0));
}

int Selection::startSelectionBlock(int rowInBlock)
{
/*
    A selection block is a contiguous selection of cells
*/
    int row = rowInBlock;
    if (row <= 0) return row;
    while (sm->isSelected(dm->sf->index(row - 1, 0))) {
        row--;
        if (row == 0) break;
    }
    qDebug() << "Selection::startSelectionBlock row =" << row;
    return row;
}

int Selection::endSelectionBlock(int rowInBlock)
{
/*
    A selection block is a contiguous selection of cells
*/
    int row = rowInBlock;
    int max = dm->sf->rowCount() - 1;
    if (row >= max) return row;
    while (sm->isSelected(dm->sf->index(row + 1, 0))) {
        row++;
        if (row == max) break;
    }
    qDebug() << "Selection::startSelectionBlock row =" << row;
    return row;
}

void Selection::chkForDeselection(int sfRow)
/*
    The selection change to sfRow has already occurred.  Check attempt to deselect
    only selected row (must always be one selected).  Also check to see if the
    current row in a selection range greater than one has been deselected.  If so,
    then select the nearest selected row.
*/
{
    if (G::isLogger || isDebug) G::log("Selection::chkForDeselection");

    QModelIndex idx = dm->sf->index(sfRow, 0);
    int count = RowSelection::Count(sm);
    bool isCurrent = idx == dm->currentSfIdx;

//    /*
    qDebug() << "DataModel::chkForDeselection"
             << "row =" << sfRow
             << "isSelected =" << isSelected(sfRow)
             << "isCurrent =" << isCurrent
             << "count =" << count
                ;
                //*/

    if (!isSelected(idx.row())) {
        // reselect if no selected rows
        if (RowSelection::Count(sm) == 0) {
            sm->select(idx, QItemSelectionModel::Select  | QItemSelectionModel::Rows);
        }
        //
        else {
            if (idx == dm->currentSfIdx) {
                // just deselected current index, move current index to nearest selected
                QModelIndex nearestIdx = nearestSelectedIndex(sfRow);
                emit fileSelectionChange(nearestIdx, QModelIndex(), false);
            }
        }
    }
}

void Selection::clear()
{
    if (isFrozen()) return;
    sm->select(dm->currentDmIdx, QItemSelectionModel::ClearAndSelect);
}

int Selection::count()
{
    QMutexLocker locker(&mutex);
    return RowSelection::Count(sm);
}

void Selection::save(QString src)
{
/*
    This function saves the current selection. This is required, even though the three views
    (thumbView, gridView and tableViews) share the same selection model, because when a view
    is hidden it loses the current index and selection, which has to be re-established each
    time it is made visible.

    It is also used prior to a filtration and/or sort.  The QItemSelectionModel uses proxy
    indexes, which get scrambled after filter/sort opeartions, so the selection is converted
    into datamodel indexes when saved.
*/
    if (G::isLogger || isDebug) G::log("Selection::save");
    /* old code
    selectedRows = RowSelection::Rows(sm);
    selectedIndexes = sm->selectedIndexes();
    //*/

    // save model indexs, not proxy
    QModelIndex dmIdx;
    dmSelectedRows.clear();
    foreach (QModelIndex sfIdx, RowSelection::Rows(sm)) {
        dmSelectedRows << dm->sf->mapToSource(sfIdx);
    }
    dmCurrentIndex = dm->sf->mapToSource(sm->currentIndex());

    /*
    qDebug() << "Selection::saved" << src << dmSelectedRows;
    // foreach (QModelIndex dmIdx, dmSelectedRows)
    //     qDebug() << "dmSelectedRow =" << dmIdx.row();
    //*/
}

void Selection::recover(QString src)
{
/*
    The selection is saved in source (datamodel) indexes.  QItemSelectionModel uses proxy
    indexes, so the saved selection and current index are translated back into proxy
    indexes before resetting the selection.

    Only the 0 column indexes are saved, as all selections in Winnow are by row.
*/
    if (G::isLogger || isDebug) G::log("Selection::recover");
    // QMutexLocker locker(&mutex);

    QList<int> sfRows;
    sfRows.reserve(dmSelectedRows.count());
    foreach (QModelIndex dmIdx, dmSelectedRows) {
        if (!dmIdx.isValid()) return;
        const int sfRow = dm->sf->mapFromSource(dmIdx).row();
        if (sfRow >= 0) sfRows.append(sfRow);     // hidden by the filter
    }
    RowSelection::Select(sm, sfRows, QItemSelectionModel::ClearAndSelect);
    dm->currentSfIdx = dm->sf->mapFromSource(dmCurrentIndex);
    sm->setCurrentIndex(dm->currentSfIdx, QItemSelectionModel::NoUpdate);

    // qDebug() << "Selection::recovered" << src << dmSelectedRows;
}

bool Selection::recoverVisible(QString src)
{
/*
    See the header. Same translation as recover(), skipping what the filter hid: an
    invalid proxy index in a QItemSelection is not a no-op to rely on, and a hidden
    current row would leave the views with no current at all.
*/
    if (G::isLogger || isDebug) G::log("Selection::recoverVisible", src);
    if (!dmCurrentIndex.isValid()) return false;
    const QModelIndex current = dm->sf->mapFromSource(dmCurrentIndex);
    if (!current.isValid()) return false;

    QList<int> sfRows;
    sfRows.reserve(dmSelectedRows.count());
    for (const QModelIndex &dmIdx : std::as_const(dmSelectedRows)) {
        if (!dmIdx.isValid()) continue;
        const QModelIndex sfIdx = dm->sf->mapFromSource(dmIdx);
        if (sfIdx.isValid()) sfRows.append(sfIdx.row());
    }
    if (sfRows.isEmpty()) sfRows.append(current.row());
    RowSelection::Select(sm, sfRows, QItemSelectionModel::ClearAndSelect);
    dm->currentSfIdx = current;
    sm->setCurrentIndex(current, QItemSelectionModel::NoUpdate);
    return true;
}

void Selection::selectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
    // update number selected on status bar
    emit updateStatus(true, "", "Selection::selectionChanged");
    emit updateMissingThumbnails();
}

QString Selection::diagnostics()
{
    if (G::isLogger) G::log("MW::diagnosticsModelSelection");
    QString reportString;
    QTextStream rpt;
    rpt.setString(&reportString);
    rpt << Utilities::centeredRptHdr('=', "Selection Diagnostics");
    rpt << "\n";

    rpt << "\n" << "dm->instance = " << G::s((int)dm->instance);
    rpt << "\n" << "G::dmInstance = " << G::s((int)G::dmInstance);
    rpt << "\n";
    rpt << "\n" << "currentDmRow = " << G::s(dm->currentDmRow);
    rpt << "\n" << "currentSfRow = " << G::s(dm->currentSfRow);
    rpt << "\n";
    rpt << "\n" << "selection count = " << G::s(count());

    rpt << "\n" << "Selected rows:";
    rpt << "\n";
    rpt.setFieldAlignment(QTextStream::AlignRight);
    rpt.setFieldWidth(9);
    rpt << "sfRow" << "dmRow";
    // rpt.setFieldAlignment(QTextStream::AlignLeft);
    // rpt.setFieldWidth(3);
    // rpt << "   ";
    // rpt.setFieldWidth(15);
    // rpt << "fPath matches";
    rpt << "\n\n";
    rpt.reset();

    foreach (QModelIndex sfIdx, RowSelection::Rows(sm)) {
        int dmRow = dm->sf->mapToSource(sfIdx).row();
        int sfRow = sfIdx.row();
        // rpt << "\n" << "  sfRow = " << G::s(sfRow).leftJustified(5) << "  dmRow = " << G::s(dmRow);
        rpt.setFieldAlignment(QTextStream::AlignRight);
        rpt.setFieldWidth(9);
        rpt << G::s(sfRow) << G::s(dmRow);
        // rpt.setFieldAlignment(QTextStream::AlignLeft);
        // rpt.setFieldWidth(3);
        // rpt << "   ";
        // rpt.setFieldWidth(15);
        // rpt << "fPath matches";
        rpt << "\n";
    }


    return reportString;
}
