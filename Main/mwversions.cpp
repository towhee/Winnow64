#include "Main/mainwindow.h"
#include "Utilities/msgbox.h"
#include "Utilities/versionkey.h"
#include "Utilities/fileops.h"
#include "Metadata/versions.h"
#include "Cache/devpreviewcache.h"
#include "Cache/catalog.h"
#include "Datamodel/collectionstore.h"
#include "Dialogs/versioncollectionsdlg.h"
#include "Develop/History/historystore.h"
#include "Undo/undocommands.h"
#include <memory>

/*  A version as Edit > Undo keeps it once it is gone (MW::snapshotVersions): everything
    deleteVersionRecords takes away, so restoreVersions can put it back as it was. */
struct VersionSnapshot
{
    QString key;                    // master path + "/#v" + id
    ImageVersion record;            // with its preview (Versions::readVersion)
    bool hasHistory = false;        // its saved History (HistoryStore), when it had one
    QVector<HistoryEntry> history;
    int historyPos = -1;
    QString historyStamp;
    QByteArray loupeHash;           // its full-size loupe preview (DevPreviewCache)
    QByteArray loupeJpg;
    bool loupeReduced = false;
    QVector<qint64> collections;    // the collections it was directly in
};

/*
    VERSIONS (VIRTUAL COPIES) IN THE GRID.

    A version is its own row, keyed path + "/#v" + id (Utilities/versionkey.h), grouped
    right after its master and collapsed behind it by default. Its values come from the
    master's metadata with its own name, rating, label, pick and develop state laid over
    it (DataModel::fillVersionRow); the versions themselves live in the master's sidecar
    (Metadata/versions.h). See "Versions (Virtual Copies)" in notes/Documentation.txt.

    WHEN ROWS ARE ADDED. Only through applyModelChange, and never while a load is still
    reading metadata: MetaRead and ImageCache address the model by row number, and an
    insert mid-load would move rows under reads in flight. So the whole set is reconciled
    once when the load completes (metadataComplete), and again -- coalesced -- whenever a
    master's sidecar is re-read after that (DataModel::versionsChanged).
*/

void MW::scheduleVersionReconcile()
{
    if (versionReconcilePending) return;
    versionReconcilePending = true;
    QTimer::singleShot(0, this, [this] {
        versionReconcilePending = false;
        reconcileVersionRows("DataModel::versionsChanged");
    });
}

void MW::reconcileVersionRows(const QString &src, bool atLoadEnd)
{
    if (G::isLogger) G::log("MW::reconcileVersionRows", src);
    /*  NOT UNTIL THE LOAD HAS FINISHED -- G::isLoadRunning. This once tested
        G::isModifyingDatamodel alone, which a replacing load's stop() clears at once, so
        a master read mid-fill ran applyModelChange mid-fill: new instance, readers
        restarted while loadingModel still refused their icons, and those thumbnails never
        painted. MW::metadataComplete clears isLoadRunning and then calls this itself,
        with atLoadEnd because an Add load's isModifyingDatamodel is still set there. */
    if (!dm || G::stop || dm->loadingModel || G::isLoadRunning) return;
    if (!atLoadEnd && G::isModifyingDatamodel) return;

    QStringList add, remove;
    dm->versionRowChanges(add, remove);
    if (!add.isEmpty() || !remove.isEmpty()) {
        /*  If the current image is a version that is going, land on its master rather
            than wherever the proxy's current index falls. */
        if (remove.contains(dm->currentKey))
            dm->currentKey = VersionKey::sourceOf(dm->currentKey);
        applyModelChange(add, remove, "versions: " + src);
    }

    /*  Refill the version rows that stayed: a master re-read (a rating written by
        another application, a version renamed in another window) changes what they
        show. Rows applyModelChange just inserted were filled there. */
    for (const QString &k : dm->versionRowKeys())
        if (!add.contains(k)) dm->fillVersionRow(dm->rowFromKey(k));
}

void MW::setVersionsExpanded(const QString &masterKey, bool expanded)
{
    if (G::isLogger) G::log("MW::setVersionsExpanded", masterKey);
    if (!dm || masterKey.isEmpty()) return;
    if (dm->sf->versionsExpanded(masterKey) == expanded
        && !dm->sf->showAllVersions()) return;

    /*  A group toggle, from here on: filterChange holds the views on the master and
        neither it nor the selection below scrolls (MW::groupToggleKey). Kept if the
        caller (toggleVersionsExpanded) already set it. */
    const bool ownKey = groupToggleKey.isEmpty();
    if (ownKey) groupToggleKey = masterKey;
    const auto clearKey = qScopeGuard([this, ownKey] {
        if (ownKey) groupToggleKey.clear();
    });

    /*  Collapsing hides the group's versions; if the current image is one of them, move
        to the master FIRST, so the selection lands on the image the user was looking
        at rather than on whatever row the proxy leaves current. */
    if (!expanded && VersionKey::sourceOf(dm->currentKey) == masterKey
        && VersionKey::isVersion(dm->currentKey)) {
        const QModelIndex m = dm->proxyIndexFromKey(masterKey);
        if (m.isValid()) sel->select(m, Qt::NoModifier, "MW::setVersionsExpanded");
    }
    dm->sf->setVersionsExpanded(masterKey, expanded);
    filterChange("MW::setVersionsExpanded");
}

void MW::toggleVersionsExpanded(const QString &key)
{
    const QString master = VersionKey::sourceOf(key);
    if (!dm) return;
    /*  A group toggle however it goes below: filterChange holds the views on the
        master and does not scroll (MW::groupToggleKey). */
    groupToggleKey = master;
    const auto clearKey = qScopeGuard([this] { groupToggleKey.clear(); });
    /*  Under Masters the badge is the one way to see a group without leaving the
        scope wholesale: lift Masters and open just this group. */
    if (dm->sf->mastersOnly()) {
        dm->sf->clearVersionsExpanded();
        dm->sf->setShowAllVersions(false);
        if (isSettings) settings->setValue("showAllVersions", false);
        dm->sf->setVersionsExpanded(master, true);
        setVersionMastersOnly(false);       // re-filters and recounts
        return;
    }
    /*  With Show All Versions on every group is open; a click on one badge turns the
        global switch off and leaves only that group open, which is what the click
        visibly asks for. */
    if (dm->sf->showAllVersions()) {
        dm->sf->clearVersionsExpanded();
        dm->sf->setShowAllVersions(false);
        if (isSettings) settings->setValue("showAllVersions", false);
        dm->sf->setVersionsExpanded(master, true);
        filterChange("MW::toggleVersionsExpanded");
        return;
    }
    setVersionsExpanded(master, !dm->sf->versionsExpanded(master));
}

bool MW::versionGroupOpen(const QString &masterKey) const
{
    // what the grid shows: Masters hides every version, Show All opens every group
    if (!dm || !dm->sf || dm->sf->mastersOnly()) return false;
    return dm->sf->showAllVersions() || dm->sf->versionsExpanded(masterKey);
}

void MW::showVersionBadgeMenu(const QModelIndex &sfIdx, const QPoint &globalPos)
{
/*
    A click on a versions badge (a master's count or a version's name). Expand,
    Collapse, Rename and Set as Master act on the CURRENT image, so the clicked image is
    made current (selected alone) unless it already is -- the badge clicked is the image
    acted on. IconView set the click source, so the select does not scroll.
*/
    if (G::isLogger) G::log("MW::showVersionBadgeMenu");
    if (!dm || !versionBadgeMenu || !sfIdx.isValid()) return;
    if (sfIdx.data(G::KeyRole).toString() != dm->currentKey)
        sel->select(sfIdx, Qt::NoModifier, "MW::showVersionBadgeMenu");
    syncVersionsMenu();
    versionBadgeMenu->exec(globalPos);
}

void MW::expandVersions()
{
    syncVersionsMenu();
    if (!expandVersionsAction->isEnabled()) {
        G::popup->showPopup(expandVersionsAction->toolTip(), 2500);
        return;
    }
    /*  toggleVersionsExpanded opens a closed group, lifting Masters first when it is
        on (then just this group opens). Not open here, so Show All is off or Masters
        is on. */
    toggleVersionsExpanded(VersionKey::sourceOf(dm->currentKey));
}

void MW::collapseVersions()
{
    syncVersionsMenu();
    if (!collapseVersionsAction->isEnabled()) {
        G::popup->showPopup(collapseVersionsAction->toolTip(), 2500);
        return;
    }
    const QString master = VersionKey::sourceOf(dm->currentKey);
    groupToggleKey = master;                        // no scroll (see setVersionsExpanded)
    const auto clearKey = qScopeGuard([this] { groupToggleKey.clear(); });
    /*  Under Show All every group is open. Closing ONE: open every other group
        explicitly, then turn Show All off, so only this group closes -- what the
        command says. */
    if (dm->sf->showAllVersions()) {
        for (int r = 0; r < dm->rowCount(); ++r)
            if (dm->index(r, G::PathColumn).data(G::VersionCountRole).toInt() > 0)
                dm->sf->setVersionsExpanded(dm->index(r, 0).data(G::KeyRole).toString(),
                                            true);
        dm->sf->setShowAllVersions(false);
        if (isSettings) settings->setValue("showAllVersions", false);
    }
    setVersionsExpanded(master, false);
}

void MW::setShowAllVersions(bool show)
{
    if (G::isLogger) G::log("MW::setShowAllVersions", show ? "on" : "off");
    if (isSettings) settings->setValue("showAllVersions", show);
    if (!dm) return;
    /*  Show All Versions is a view of the versions, so it cannot live under Masters:
        turning it on lifts Masters (one re-filter, below, covers both). */
    if (show && dm->sf->mastersOnly()) {
        dm->sf->setMastersOnly(false);
        if (isSettings) settings->setValue("versionMastersOnly", false);
        syncVersionModeButtons();
        dm->sf->setShowAllVersions(true);
        filterChange("MW::setShowAllVersions");
        if (buildFilters && filters && !filters->buildingFilters) buildFilters->recount();
        return;
    }
    /*  Turning it off hides every version whose own group is closed. If the current
        image is one, move to its master first (as setVersionsExpanded does). */
    if (!show && VersionKey::isVersion(dm->currentKey)) {
        const QString master = VersionKey::sourceOf(dm->currentKey);
        dm->sf->setShowAllVersions(false);
        const bool staysVisible = dm->sf->versionsExpanded(master);
        dm->sf->setShowAllVersions(true);       // still shown until filterChange
        if (!staysVisible) {
            const QModelIndex m = dm->proxyIndexFromKey(master);
            if (m.isValid()) sel->select(m, Qt::NoModifier, "MW::setShowAllVersions");
        }
    }
    dm->sf->setShowAllVersions(show);
    filterChange("MW::setShowAllVersions");
}

void MW::setVersionMastersOnly(bool on)
{
/*
    The Module dock's Masters (on) -- the outermost scope: SortFilter::mastersOnly
    hides every version row, whatever the filters or the groups' expand state say, and
    BuildFilters leaves them out of the unfiltered counts. Off is never a scope of its
    own: what shows then is Show All Versions plus the groups a badge opened.
*/
    if (G::isLogger) G::log("MW::setVersionMastersOnly", on ? "on" : "off");
    if (isSettings) settings->setValue("versionMastersOnly", on);
    if (!dm || !dm->sf) { syncVersionModeButtons(); return; }
    if (dm->sf->mastersOnly() == on) { syncVersionModeButtons(); return; }

    /*  Turning it on: a current version is about to vanish, so land on its master
        first, as a collapse does. */
    if (on && VersionKey::isVersion(dm->currentKey)) {
        const QModelIndex m = dm->proxyIndexFromKey(VersionKey::sourceOf(dm->currentKey));
        if (m.isValid()) sel->select(m, Qt::NoModifier, "MW::setVersionMastersOnly");
    }
    dm->sf->setMastersOnly(on);
    syncVersionModeButtons();
    filterChange("MW::setVersionMastersOnly");
    /*  The unfiltered totals change too (versions leave or rejoin them); filterChange
        refreshes only the filtered side. */
    if (buildFilters && filters && !filters->buildingFilters) buildFilters->recount();
}

void MW::syncVersionModeButtons()
{
/*
    Masters | All, in the Module dock and the title bar, say what
    SortFilter::mastersOnly holds. Signals blocked: the
    buttons act on clicked, and this is not one.
*/
    const bool masters = dm && dm->sf && dm->sf->mastersOnly();
    const QList<QPair<QToolButton *, QToolButton *>> pairs{
        {versionMastersBtn, versionAllBtn},                 // Module dock
        {titleVersionMastersBtn, titleVersionAllBtn},       // title bar (macOS)
    };
    for (const auto &p : pairs) {
        if (!p.first || !p.second) continue;
        QSignalBlocker a(p.first), b(p.second);
        p.first->setChecked(masters);
        p.second->setChecked(!masters);
    }
}

/* ---------------------------------------------------------------------------------
   Version operations (Edit > Versions, thumbnail context menu)

   Every one of them writes the MASTER's sidecar and never the image file. The flush
   comes first: a debounced Develop edit landing after the sidecar was rewritten would
   put a stale recipe back.
   --------------------------------------------------------------------------------- */

namespace {

// the row's rating / label / pick as a version record holds them
void versionValuesFromRow(DataModel *dm, int dmRow, ImageVersion &v)
{
    v.rating = dm->index(dmRow, G::RatingColumn).data().toString().toInt();
    v.label = dm->index(dmRow, G::LabelColumn).data().toString();
    /*  The pick is never saved in the record -- the saved picks hold it (Datamodel/
        savedpicks.h): written empty, which also clears one an older build left. */
    v.pick.clear();
}

QImage jpgImage(const QByteArray &jpg)
{
    QImage im;
    if (!jpg.isEmpty()) im.loadFromData(jpg, "JPG");
    return im;
}

} // namespace

void MW::rereadVersionMasters(const QStringList &masters, const QString &src)
{
/*
    Bring the grid in line with masters' rewritten sidecars: re-read each master
    (applyModelChange, which captures its version list again), then reconcile at once
    rather than on the coalesced signal, so the caller can select a new row straight
    after.
*/
    if (masters.isEmpty()) return;
    applyModelChange(masters, QStringList(), src);
    reconcileVersionRows(src);
    // and the index, which serves these rows without reading the sidecar (schema 17)
    for (const QString &m : masters) updateCatalogForRow(dm->rowFromKey(m));
}

void MW::syncVersionsMenu()
{
    const QString key = dm ? dm->currentKey : QString();
    const bool haveImage = !key.isEmpty() && dm->rowFromKey(key) >= 0
        && !dm->index(dm->rowFromKey(key), G::VideoColumn).data().toBool();
    const bool isVersion = VersionKey::isVersion(key);
    newVersionAction->setEnabled(haveImage);
    renameVersionAction->setEnabled(haveImage && isVersion);
    deleteVersionAction->setEnabled(haveImage && isVersion);
    setVersionAsMasterAction->setEnabled(haveImage && isVersion);

    /*  Expand / Collapse: the current image's group (it may be the master or one of
        its versions). Greyed with the reason in the tooltip. */
    const QString master = VersionKey::sourceOf(key);
    const int mRow = haveImage ? dm->rowFromKey(master) : -1;
    const bool hasGroup = mRow >= 0
        && dm->index(mRow, G::PathColumn).data(G::VersionCountRole).toInt() > 0;
    const bool open = hasGroup && versionGroupOpen(master);
    auto apply = [](QAction *a, const QString &tip, const QString &reason) {
        if (!a) return;
        a->setEnabled(reason.isEmpty());
        a->setToolTip(reason.isEmpty() ? tip : tip + "\n" + QObject::tr("Unavailable: ")
                                                + reason);
    };
    const QString noGroup = !haveImage ? tr("no image is selected")
                                       : tr("the current image has no versions");
    apply(expandVersionsAction, tr("Show the current image's versions."),
          !hasGroup ? noGroup : open ? tr("its versions are already showing")
                                     : QString());
    apply(collapseVersionsAction, tr("Hide the current image's versions; the original "
                                     "stays."),
          !hasGroup ? noGroup : !open ? tr("its versions are already hidden")
                                      : QString());
}

void MW::newVersion()
{
/*
    A new version of every selected image (Lightroom's Create Virtual Copy), starting
    from that image's current recipe, preview, rating, label and pick -- a copy, so
    nothing on screen changes until it is edited. The new row is shown and, for the
    current image, selected, which is where the user goes next: to edit it.
*/
    if (G::isLogger) G::log("MW::newVersion");
    if (!dm) return;
    /*  The version row is inserted through applyModelChange, which a load in progress
        would have moving rows under it (see reconcileVersionRows). */
    if (G::isModifyingDatamodel || G::isLoadRunning) {
        G::popup->showPopup("Please wait until the images have finished loading.", 2000);
        return;
    }

    QStringList keys;
    for (const QModelIndex &idx : RowSelection::Rows(dm->selectionModel))
        keys << idx.data(G::KeyRole).toString();
    if (keys.isEmpty() && !dm->currentKey.isEmpty()) keys << dm->currentKey;

    /*  COLLECTIONS. A version is a collection member in its own right, so it is in none
        until added. When an image getting a version is in any, ask which the version
        should join too (all ticked); Cancel makes no versions. */
    QHash<QString, QVector<qint64>> inCollections;     // origin key -> collection ids
    QVector<qint64> joinIds;
    CollectionStore &store = CollectionStore::instance();
    if (store.isAvailable()) {
        QHash<qint64, int> imagesIn;
        int images = 0;
        for (const QString &key : std::as_const(keys)) {
            const int dmRow = dm->rowFromKey(key);
            if (dmRow < 0 || dm->index(dmRow, G::VideoColumn).data().toBool()) continue;
            ++images;
            const QVector<qint64> ids = store.collectionsOf(key);
            if (ids.isEmpty()) continue;
            inCollections.insert(key, ids);
            for (qint64 id : ids) ++imagesIn[id];
        }
        if (!imagesIn.isEmpty()) {
            QVector<qint64> offered;                   // tree order, as the panel shows
            const auto nodes = store.nodes(CollectionStore::Kind::Collection);
            for (const CollectionStore::Node &n : nodes)
                if (imagesIn.contains(n.id)) offered << n.id;
            VersionCollectionsDlg dlg(offered, imagesIn, images, this);
            const bool ok = dlg.exec() == QDialog::Accepted;
            resetFocus();
            if (!ok) return;
            joinIds = dlg.checkedIds();
        }
    }

    FileOps::flushPendingEdits();

    QStringList masters;
    QStringList newKeys;
    QString selectKey;
    QHash<qint64, QStringList> joining;                 // collection id -> new keys
    for (const QString &key : std::as_const(keys)) {
        const int dmRow = dm->rowFromKey(key);
        if (dmRow < 0 || dm->index(dmRow, G::VideoColumn).data().toBool()) continue;
        const QString master = VersionKey::sourceOf(key);

        ImageVersion v;
        v.develop = Metadata::readDevelopSidecar(key);
        const QByteArray thumb = Metadata::readDevThumb(key);    // key-checked
        if (!v.develop.isEmpty() && !thumb.isEmpty()) {
            v.preview = thumb.toBase64();
            v.previewKey = Metadata::devPreviewKey(v.develop, key);
        }
        versionValuesFromRow(dm, dmRow, v);

        int id = 0;
        if (!Versions::update(master, [&](VersionSet &set) { id = set.add(v).id; })
            || id <= 0)
            continue;                               // refused; the reason is issued
        const QString newKey = VersionKey::make(master, id);
        newKeys << newKey;

        /* The loupe preview too, so the new version opens looking like its origin
           instead of decoding. Same recipe, same hash. */
        if (!v.develop.isEmpty()) {
            const QByteArray hash = Metadata::devPreviewKey(v.develop, key).toLatin1();
            bool reduced = false;
            const QByteArray jpg = DevPreviewCache::instance().get(key, hash, &reduced);
            if (!jpg.isEmpty()) DevPreviewCache::instance().put(newKey, hash, jpg, reduced);
        }

        for (qint64 cid : inCollections.value(key))
            if (joinIds.contains(cid)) joining[cid] << newKey;

        if (!masters.contains(master)) masters << master;
        dm->sf->setVersionsExpanded(master, true);
        if (key == dm->currentKey || selectKey.isEmpty()) selectKey = newKey;
    }
    if (masters.isEmpty()) {
        G::popup->showPopup("No version was created.", 1500);
        return;
    }

    /*  UNDER MASTERS the new rows could never show, so lift it, leaving open only the
        groups that just got a version, as a badge click would. No re-filter here:
        rereadVersionMasters' applyModelChange re-filters and rebuilds the counts. */
    if (dm->sf->mastersOnly()) {
        dm->sf->clearVersionsExpanded();
        for (const QString &m : std::as_const(masters)) dm->sf->setVersionsExpanded(m, true);
        dm->sf->setMastersOnly(false);
        if (isSettings) settings->setValue("versionMastersOnly", false);
        syncVersionModeButtons();
    }

    /*  Memberships BEFORE the rows go in: with the grid filtered to a collection, the
        new rows must already be members when applyModelChange's re-filter sees them.
        (membersChanged -> refreshCollectionMembership: the column, counts, refilter.) */
    {
        // part of the version: its snapshot carries them (see the step below)
        UndoSuspend notOwnStep;
        for (auto it = joining.cbegin(); it != joining.cend(); ++it)
            store.addMembers(it.key(), it.value());
    }

    /*  EDIT > UNDO takes the new versions away, keeping each whole at that moment (it
        may have been edited, renamed or rated since), so Redo brings back the same
        versions, same ids, rather than fresh copies. */
    auto taken = std::make_shared<QList<VersionSnapshot>>();
    undoManager->push(new ActionCommand(
        undoStepText(tr("New Version"), newKeys.size()),
        [this, newKeys, taken] {
            *taken = snapshotVersions(newKeys);
            removeVersions(newKeys, "MW::newVersion undo");
        },
        [this, taken] { restoreVersions(*taken); }));

    /*  The expand state was set above, so the re-filter inside applyModelChange shows
        the new rows. Select the new version AFTER it: filterChange recovers the
        previous selection as it finishes, which would land back on the master. */
    rereadVersionMasters(masters, "MW::newVersion");
    QTimer::singleShot(0, this, [this, selectKey] {
        const QModelIndex idx = dm->proxyIndexFromKey(selectKey);
        if (idx.isValid()) sel->select(idx, Qt::NoModifier, "MW::newVersion");
    });
}

void MW::storeVersionNumbers()
{
/*
    VERSIONS FROM BEFORE DISPLAY NUMBERS (2026-11-20) get theirs STORED. Reading
    already numbers them (Versions::numberUnnumbered, in id order: ids 2 and 5 read as
    v1 and v2), so nothing on screen changes; this makes the sidecar and the catalog
    say so, rather than leaving it to the next edit.

    A no-op Versions::update does it: the record read back from the sidecar is
    numbered, so what it writes differs from what it read, and update writes only
    then. An image whose file is not there (an unmounted volume) or whose folder is
    read-only is skipped quietly; its catalog rows keep number 0, so it is tried again
    next session and the pass ends by itself once there is nothing left. Off the GUI
    thread: a path may be on a slow or sleeping volume.
*/
    if (G::isLogger) G::log("MW::storeVersionNumbers");
    if (versionNumbersStored || !Catalog::instance().isAvailable()) return;
    versionNumbersStored = true;
    (void)QtConcurrent::run([] {
        const QHash<qint64, QString> images = Catalog::instance().unnumberedVersionImages();
        for (auto it = images.cbegin(); it != images.cend(); ++it) {
            const QString &src = it.value();
            if (!QFileInfo::exists(src)
                || !Utilities::folderIsWritable(QFileInfo(src).absolutePath()))
                continue;
            if (!Versions::update(src, [](VersionSet &) {})) continue;
            VersionSet::Status status;
            const VersionSet set = Versions::read(src, VersionSet::Detail::Recipe, &status);
            if (status != VersionSet::Status::Ok) continue;
            Catalog::instance().setVersionNumbers(it.key(),
                                                  Versions::summaries(set, nullptr));
        }
    });
}

void MW::renameVersion()
{
    if (G::isLogger) G::log("MW::renameVersion");
    const QString key = dm ? dm->currentKey : QString();
    if (!VersionKey::isVersion(key)) return;
    const QString master = VersionKey::sourceOf(key);
    const int id = VersionKey::idOf(key);
    const int dmRow = dm->rowFromKey(key);
    const QString old = dm->index(dmRow, G::PathColumn).data(G::VersionNameRole).toString();

    bool ok = false;
    const QString name = InputBox::getText(
        this, tr("Rename Version"),
        tr("Name for this version of %1:").arg(QFileInfo(master).fileName()),
        QLineEdit::Normal, old, &ok).trimmed();
    if (!ok || name == old) return;

    const QString oldName = Versions::readVersion(master, id).name;     // "" = unnamed
    /* "v<number>" is what an unnamed version shows, so typing it back (or clearing the
       field) means "no name" (setVersionName). */
    if (!setVersionName(key, name)) return;
    const QString newName = Versions::readVersion(master, id).name;
    undoManager->push(new ActionCommand(
        tr("Rename Version"),
        [this, key, oldName] { setVersionName(key, oldName); },
        [this, key, newName] { setVersionName(key, newName); }));
    QTimer::singleShot(0, this, [this, key] {
        const QModelIndex idx = dm->proxyIndexFromKey(key);
        if (idx.isValid()) sel->select(idx, Qt::NoModifier, "MW::renameVersion");
    });
}

bool MW::setVersionName(const QString &key, const QString &name)
{
/*
    The name of one version, in its master's sidecar; "" or "v<number>" clears it. The
    rename's work and its undo's.
*/
    if (G::isLogger) G::log("MW::setVersionName", key);
    const QString master = VersionKey::sourceOf(key);
    const int id = VersionKey::idOf(key);
    bool found = false;
    Versions::update(master, [&](VersionSet &set) {
        if (ImageVersion *v = set.find(id)) {
            v->name = (name.isEmpty() || name == v->defaultName()) ? QString() : name;
            found = true;
        }
    });
    if (!found) return false;
    rereadLoadedMasters({master}, "MW::setVersionName");
    return true;
}

void MW::deleteVersion()
{
    if (dm && VersionKey::isVersion(dm->currentKey)) deleteVersionRecords({dm->currentKey});
}

void MW::deleteVersionRecords(const QStringList &keys, bool confirm)
{
/*
    Removes each version's RECORD from its master's sidecar, with its loupe preview and
    History. The image files, the masters and the other versions are untouched -- which
    the confirmation says, because "delete" next to a photograph otherwise reads as the
    trash. Reached from Edit > Versions > Delete Version (the current image) and from
    Delete with versions selected (MW::deleteSelectedFiles, which has already asked).
*/
    if (G::isLogger) G::log("MW::deleteVersionRecords", keys.join(", "));
    if (!dm) return;
    QStringList versions;
    for (const QString &k : keys) if (VersionKey::isVersion(k)) versions << k;
    versions.removeDuplicates();
    if (versions.isEmpty()) return;

    if (confirm) {
        QString what;
        if (versions.size() == 1) {
            const QString k = versions.first();
            const QString name = dm->index(dm->rowFromKey(k), G::PathColumn)
                                     .data(G::VersionNameRole).toString();
            what = tr("Delete version \"%1\" of %2?")
                       .arg(name, QFileInfo(VersionKey::sourceOf(k)).fileName());
        }
        else {
            what = tr("Delete %1 versions?").arg(versions.size());
        }
        QMessageBox box(this);
        box.setWindowTitle(tr("Delete Version"));
        box.setIcon(QMessageBox::Question);
        box.setText(what);
        box.setInformativeText(tr("Only the versions' develop settings are removed. The "
                                  "image files and their other versions are not affected."));
        QPushButton *del = box.addButton(versions.size() == 1 ? tr("Delete Version")
                                                              : tr("Delete Versions"),
                                         QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
#ifdef Q_OS_WIN
        Win::setTitleBarColor(box.winId(), G::backgroundColor);
#endif
        box.exec();
        resetFocus();
        if (box.clickedButton() != del) return;
    }

    FileOps::flushPendingEdits();
    const QList<VersionSnapshot> snaps = snapshotVersions(versions);
    if (!removeVersions(versions, "MW::deleteVersionRecords")) return;
    undoManager->push(new ActionCommand(
        undoStepText(tr("Delete Version"), versions.size()),
        [this, snaps] { restoreVersions(snaps); },
        [this, versions] { removeVersions(versions, "MW::deleteVersionRecords redo"); }));
}

QList<VersionSnapshot> MW::snapshotVersions(const QStringList &keys)
{
    if (G::isLogger) G::log("MW::snapshotVersions", keys.join(", "));
    QList<VersionSnapshot> out;
    FileOps::flushPendingEdits();       // the recipe and History as last edited
    CollectionStore &store = CollectionStore::instance();
    const bool collections = store.isAvailable();
    for (const QString &key : keys) {
        if (!VersionKey::isVersion(key)) continue;
        VersionSnapshot v;
        v.key = key;
        v.record = Versions::readVersion(VersionKey::sourceOf(key), VersionKey::idOf(key));
        if (v.record.id <= 0) continue;                 // already gone
        layersHeld.insert(VersionKey::sourceOf(key));   // its layers' pixels stay (tidyLayers)
        v.hasHistory = HistoryStore::load(key, v.history, v.historyPos, v.historyStamp);
        if (!v.record.develop.isEmpty()) {
            v.loupeHash = Metadata::devPreviewKey(v.record.develop, key).toLatin1();
            v.loupeJpg = DevPreviewCache::instance().get(key, v.loupeHash,
                                                         &v.loupeReduced);
        }
        if (collections) v.collections = store.collectionsOf(key);
        out << v;
    }
    return out;
}

void MW::rereadLoadedMasters(const QStringList &masters, const QString &src)
{
/*
    rereadVersionMasters for the masters the grid holds. An undo may come after a folder
    change: a master not loaded has only its sidecar to change, and one loaded mid-load
    is reconciled when the load ends (MW::metadataComplete).
*/
    if (!dm) return;
    QStringList loaded;
    for (const QString &m : masters) if (dm->rowFromKey(m) >= 0) loaded << m;
    if (loaded.isEmpty() || dm->loadingModel || G::isLoadRunning
        || G::isModifyingDatamodel)
        return;
    rereadVersionMasters(loaded, src);
}

bool MW::removeVersions(const QStringList &versions, const QString &src)
{
/*
    Delete Version's work, without the question: the records leave their masters'
    sidecars, with each one's loupe preview, History and collections. Also Edit > Undo
    of New Version. False when nothing was removed.
*/
    if (G::isLogger) G::log("MW::removeVersions", versions.join(", "));
    if (!dm) return false;
    FileOps::flushPendingEdits();
    // land on the master first, as a collapse does
    if (versions.contains(dm->currentKey)) {
        const QModelIndex m = dm->proxyIndexFromKey(VersionKey::sourceOf(dm->currentKey));
        if (m.isValid()) sel->select(m, Qt::NoModifier, src);
    }

    // one sidecar write per master, however many of its versions go
    QHash<QString, QList<int>> byMaster;
    for (const QString &k : std::as_const(versions))
        byMaster[VersionKey::sourceOf(k)] << VersionKey::idOf(k);
    QStringList masters;
    QStringList deadKeys;
    for (auto it = byMaster.cbegin(); it != byMaster.cend(); ++it) {
        const QList<int> ids = it.value();
        int removed = 0;
        if (!Versions::update(it.key(), [&](VersionSet &set) {
                for (int id : ids) if (set.remove(id)) ++removed;
            }) || !removed)
            continue;
        masters << it.key();
        for (int id : ids) {
            const QString k = VersionKey::make(it.key(), id);
            if (developProperties) developProperties->forgetImage(k);
            DevPreviewCache::instance().removeEntry(k);
            deadKeys << k;
            CollectionStore::instance().onDeleted(k);  // its own memberships only
        }
    }
    if (imageCache) imageCache->invalidate(deadKeys, src);
    rereadLoadedMasters(masters, src);
    return !masters.isEmpty();
}

void MW::restoreVersions(const QList<VersionSnapshot> &snaps)
{
/*
    Edit > Undo of Delete Version (and Redo of New Version): each record goes back into
    its master's sidecar under its own id -- ids are never reused (Metadata/versions.h),
    so nothing can have taken it -- then its History, loupe preview and collections.
    History goes back to the store only: forgetImage dropped it from memory, and the
    History dock seeds from the store when the version is next shown.
*/
    if (G::isLogger) G::log("MW::restoreVersions", QString::number(snaps.size()));
    if (snaps.isEmpty()) return;
    FileOps::flushPendingEdits();
    QHash<QString, QList<const VersionSnapshot *>> byMaster;
    for (const VersionSnapshot &v : snaps) byMaster[VersionKey::sourceOf(v.key)] << &v;

    QStringList masters;
    CollectionStore &store = CollectionStore::instance();
    for (auto it = byMaster.cbegin(); it != byMaster.cend(); ++it) {
        const QList<const VersionSnapshot *> list = it.value();
        int back = 0;
        const bool ok = Versions::update(it.key(), [&](VersionSet &set) {
            for (const VersionSnapshot *v : list) {
                if (set.find(v->record.id)) continue;   // there already
                set.versions.append(v->record);
                if (set.nextId <= v->record.id) set.nextId = v->record.id + 1;
                ++back;
            }
            std::sort(set.versions.begin(), set.versions.end(),
                      [](const ImageVersion &a, const ImageVersion &b) {
                          return a.id < b.id; });
        });
        if (!ok || !back) continue;
        masters << it.key();
        if (dm) dm->sf->setVersionsExpanded(it.key(), true);
        for (const VersionSnapshot *v : list) {
            if (v->hasHistory)
                HistoryStore::save(v->key, v->history, v->historyPos, v->historyStamp);
            if (!v->loupeJpg.isEmpty())
                DevPreviewCache::instance().put(v->key, v->loupeHash, v->loupeJpg,
                                                v->loupeReduced);
            for (qint64 cid : v->collections) store.addMembers(cid, {v->key});
        }
    }
    if (masters.isEmpty()) {
        G::popup->showPopup(tr("The version could not be restored."), 2000);
        return;
    }
    rereadLoadedMasters(masters, "MW::restoreVersions");
}

void MW::setVersionAsMaster()
{
/*
    Swap the RECIPES (and their previews) of the current version and its master, so the
    edit the user settled on becomes the one every other application sees in
    winnow:Develop, and the old master's edit lives on as this version. Name, rating,
    label and pick stay with their rows. The selection moves to the master, with the
    edit it now holds.
*/
    if (G::isLogger) G::log("MW::setVersionAsMaster");
    const QString key = dm ? dm->currentKey : QString();
    if (!VersionKey::isVersion(key)) return;
    const QString master = VersionKey::sourceOf(key);
    if (!swapVersionWithMaster(key)) return;
    // the swap is its own inverse: undo and redo swap again
    undoManager->push(new ActionCommand(
        tr("Set Version as Master"),
        [this, key] { swapVersionWithMaster(key); },
        [this, key] { swapVersionWithMaster(key); }));

    /*  THE SELECTION FOLLOWS THE EDIT. The recipe the user was looking at now lives in
        the master's row; staying on the version row would silently put them on the
        OLD master's settings, so the next adjustment edits the wrong one. Selecting
        the master also reloads the Develop panel from the swapped recipe. */
    if (dm->currentKey == key) {
        const QModelIndex m = dm->proxyIndexFromKey(master);
        if (m.isValid()) sel->select(m, Qt::NoModifier, "MW::setVersionAsMaster");
    }
}

bool MW::swapVersionWithMaster(const QString &key)
{
/*
    Swap the recipes (and their previews) of a version and its master -- Set Version as
    Master, and its undo and redo. False when there is nothing to swap.
*/
    if (G::isLogger) G::log("MW::swapVersionWithMaster", key);
    if (!VersionKey::isVersion(key)) return false;
    const QString master = VersionKey::sourceOf(key);

    FileOps::flushPendingEdits();

    const QString masterRecipe = Metadata::readDevelopSidecar(master);
    const QByteArray masterThumb = Metadata::readDevThumb(master);
    const QString versionRecipe = Metadata::readDevelopSidecar(key);
    const QByteArray versionThumb = Metadata::readDevThumb(key);
    if (masterRecipe == versionRecipe) {
        G::popup->showPopup("This version already has the master's settings.", 1500);
        return false;
    }

    // loupe previews, swapped with their recipes (each keeps its own hash)
    DevPreviewCache &dpc = DevPreviewCache::instance();
    const QByteArray mHash = Metadata::devPreviewKey(masterRecipe, master).toLatin1();
    const QByteArray vHash = Metadata::devPreviewKey(versionRecipe, key).toLatin1();
    const QByteArray mLoupe = masterRecipe.isEmpty() ? QByteArray() : dpc.get(master, mHash);
    const QByteArray vLoupe = versionRecipe.isEmpty() ? QByteArray() : dpc.get(key, vHash);

    Metadata::writeDevelopSidecar(master, versionRecipe,
                                  QString::fromLatin1(versionThumb.toBase64()));
    Metadata::writeDevelopSidecar(key, masterRecipe,
                                  QString::fromLatin1(masterThumb.toBase64()));

    dpc.removeEntry(master);
    dpc.removeEntry(key);
    if (!vLoupe.isEmpty()) dpc.put(master, vHash, vLoupe);
    if (!mLoupe.isEmpty()) dpc.put(key, mHash, mLoupe);

    if (developProperties) {
        developProperties->forgetImage(master);
        developProperties->forgetImage(key);
    }
    // badge, devPreview key, icon and cached full-size image, for both rows
    devPreviewUpdated(master, jpgImage(versionThumb));
    devPreviewUpdated(key, jpgImage(masterThumb));
    return true;
}

void MW::writeVersionValues(const QStringList &versionKeys)
{
/*
    A version row's rating or label changed in the model (DataModel::
    noteVersionValueWrite catches every writer). Persist the row's current values to the
    version's record in the master's sidecar -- never to the image file, whatever
    "Permit image file modification" says: they are Winnow's, like the recipe.
*/
    if (G::isLogger) G::log("MW::writeVersionValues", versionKeys.join(", "));
    if (!dm) return;
    for (const QString &key : versionKeys) {
        const int dmRow = dm->rowFromKey(key);
        if (dmRow < 0) continue;                    // gone since the edit
        ImageVersion now;
        versionValuesFromRow(dm, dmRow, now);
        const QString master = VersionKey::sourceOf(key);
        const int id = VersionKey::idOf(key);
        bool found = false;
        Versions::update(master, [&](VersionSet &set) {
            if (ImageVersion *v = set.find(id)) {
                v->rating = now.rating;
                v->label = now.label;
                v->pick = now.pick;
                found = true;
            }
        });
        if (!found) {
            G::issue("Warning", "Could not save this version's rating, label or pick.",
                     "MW::writeVersionValues", dmRow, key);
            continue;
        }
        dm->noteVersionValues(key, now.rating, now.label, now.pick);
        updateCatalogForRow(dm->rowFromKey(master));    // the index holds them too
    }
}
