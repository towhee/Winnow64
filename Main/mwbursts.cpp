#include "Main/mainwindow.h"
#include "Datamodel/rowselection.h"

/*
    BURSTS, MainWindow's side. The rule is Utilities/burstgroups.h; the model works the
    bursts out (DataModel::rebuildBursts) into G::BurstColumn, BurstSizeColumn and
    InBurstColumn.

      o Filters > Status > Bursts: "In a burst" / "Not in a burst", recounted here
        (refreshBursts) whenever the model's answer changes.
      o The query fields burst:yes and burstsize:>=N (Utilities/queryexpr.cpp).
      o Edit > Select This Burst, and its thumbnail context-menu copy (selectBurst):
        every visible frame of each selected image's burst, ready for Focus Stack.
*/

namespace {
/*  The selection is walked to set the action's state; past this many rows it is not --
    the action is left enabled and selectBurst answers instead. */
constexpr int kMaxBurstStateRows = 5000;
}

void MW::refreshBursts()
{
/*
    DataModel::burstsChanged: the column repaints itself (dataChanged); the Bursts
    category is recounted, and the proxy refiltered only when that category is
    filtering. While a load or a filter build is running nothing is done here: the build
    counts the burst column with every other category when it lands.

    EXCEPT A BUILD ALREADY UNDER WAY: its snapshot was taken before these values were
    written, so it would land with the old counts. Asked again once it has finished.
*/
    if (G::isLogger) G::log("MW::refreshBursts");
    burstRefreshQueued = false;
    if (!dm) return;
    updateSelectBurstAction();
    if (G::isLoadRunning || G::isModifyingDatamodel || !buildFilters || !filters) return;
    if (filters->buildingFilters) {
        burstRefreshQueued = true;
        QTimer::singleShot(500, this, [this]{ if (burstRefreshQueued) refreshBursts(); });
        return;
    }
    if (!filters->filtersBuilt) return;
    /*  runSync: a filterChange may follow, and an async rebuild racing it is a
        use-after-free (BuildFilters::updateCategory). */
    buildFilters->updateCategory(BuildFilters::BurstEdit, BuildFilters::NoAfterAction,
                                 /*runSync*/ true);
    if (filters->isAnyCatItemChecked(filters->bursts))
        filterChange("MW::refreshBursts");
}

void MW::updateSelectBurstAction()
{
/*
    Enabled when a selected image is in a burst. The Edit menu's action is greyed with
    the reason otherwise (tooltip and disabled-shortcut feedback); the thumbnail context
    menu's copy is simply not there.
*/
    if (!selectBurstAction || !selectBurstContextAction || !dm) return;
    auto apply = [this](bool enabled, const QString &why) {
        const QString tip =
            tr("Select every frame of the selected image's burst: images taken by the "
               "same camera less than 2 seconds apart. Then Focus Stack can stack them.");
        selectBurstAction->setProperty("disabledReason", enabled ? QString() : why);
        selectBurstAction->setToolTip(enabled ? tip : tr("Unavailable: %1.").arg(why));
        selectBurstAction->setEnabled(enabled);
        selectBurstContextAction->setVisible(enabled);
        selectBurstContextAction->setToolTip(selectBurstAction->toolTip());
        const QString keys =
            selectBurstAction->shortcut().toString(QKeySequence::NativeText);
        selectBurstContextAction->setText(keys.isEmpty()
                                              ? selectBurstAction->text()
                                              : selectBurstAction->text() + "\t" + keys);
    };

    if (dm->burstCount() == 0) {
        apply(false, tr("no images here are in a burst (frames by one camera less than "
                        "2 seconds apart)"));
        return;
    }
    const QModelIndexList rows = RowSelection::Rows(dm->selectionModel);
    if (rows.size() > kMaxBurstStateRows) {
        apply(true, QString());
        return;
    }
    for (const QModelIndex &idx : rows) {
        if (idx.sibling(idx.row(), G::BurstColumn).data(Qt::EditRole).toInt() > 0) {
            apply(true, QString());
            return;
        }
    }
    apply(false, tr("no selected image is in a burst (Filters > Bursts shows the ones "
                    "that are)"));
}

void MW::selectBurst()
{
/*
    Select every frame of each selected image's burst that the filters show. The current
    image stays current. Frames a filter hides cannot be selected: the popup says how
    many, so a Focus Stack of the selection is not quietly short of frames.
*/
    if (G::isLogger) G::log("MW::selectBurst");
    if (!dm || !dm->sf || !sel) return;
    if (G::isLoadRunning || G::isModifyingDatamodel) {
        if (G::popup)
            G::popup->showPopup(tr("Still loading. Try again when it has finished."), 2500);
        return;
    }
    QSet<int> ids;
    for (const QModelIndex &idx : RowSelection::Rows(dm->selectionModel)) {
        const int b = idx.sibling(idx.row(), G::BurstColumn).data(Qt::EditRole).toInt();
        if (b > 0) ids.insert(b);
    }
    if (ids.isEmpty()) {
        if (G::popup)
            G::popup->showPopup(tr("None of the selected images is in a burst."), 2000);
        updateSelectBurstAction();
        return;
    }

    // the visible frames, current image first so it stays current
    QList<int> rows;
    const int sfRows = dm->sf->rowCount();
    const int cur = dm->currentSfRow;
    for (int r = 0; r < sfRows; ++r)
        if (ids.contains(dm->sf->index(r, G::BurstColumn).data(Qt::EditRole).toInt()))
            rows << r;
    if (rows.contains(cur)) {
        rows.removeOne(cur);
        rows.prepend(cur);
    }

    /*  The frames in the model, counted as BuildFilters counts rows: the raw half of a
        combined raw+JPG pair and a version collapsed under Masters are not hidden by
        a filter, they are shown as their partner. */
    const bool combine = G::combineRawJpg;
    const bool mastersOnly = dm->sf->mastersOnly();
    int total = 0;
    dm->rowStore.forEachRow({{G::BurstColumn, Qt::EditRole},
                             {G::PathColumn, G::DupHideRawRole},
                             {G::PathColumn, G::VersionIdRole}},
                            [&](int, const QVariant *v) {
        if (!ids.contains(v[0].toInt())) return;
        if (combine && v[1].toBool()) return;
        if (mastersOnly && v[2].toInt() > 0) return;
        ++total;
    });

    sel->selectRows(rows, /*add*/ false);
    const int hidden = total - int(rows.size());
    if (hidden > 0 && G::popup)
        G::popup->showPopup(tr("%n frame(s) of this burst are hidden by the filters and "
                               "were not selected.", "", hidden), 3500);
}
