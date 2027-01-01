#include "Main/mainwindow.h"
#include "Datamodel/rowselection.h"
#include "Metadata/stacks.h"
#include "Undo/undomanager.h"
#include "Undo/undocommands.h"

/*
    STACKS -- THE COMMANDS. Edit > Stack, shared with the thumbnail context menu.

      Group into Stack     the selected images become one stack. The CURRENT image is
                           the top (position 0); the rest follow in grid order. A
                           selected image already in a stack brings that whole stack
                           along, so grouping across stacks merges them (their members
                           follow, in their old order).
      Remove from Stack    the selected images leave their stacks. A stack left with
                           fewer than two images is dissolved.
      Unstack              every stack a selected image is in is dissolved.
      Expand / Collapse    a collapsed stack shows only its top (SortFilter::
                           isCollapsedStackMember); the state is per stack id, starts
                           expanded and is kept between sessions (settings
                           "collapsedStacks").

    The stacks badge on each member is a button: a click selects that image (unless it
    is already selected) and opens the badge flyout -- Expand, Collapse, Remove from
    Stack, Unstack -- which acts on the selection like Edit > Stack.

    Storage is each member's sidecar (Metadata/stacks.h); the model and the catalog
    follow it (applyStackRefs), and the grid is re-sorted so the stack is one run
    (SortFilter::lessThan) joined by the stack rail (IconViewDelegate). Every command is
    one Edit > Undo step, which puts back each touched file's stack as it was.

    A FRAME is what the grid shows as one image: a version is its master's file, and a
    combined raw+JPG pair is two files sharing one position.
*/

namespace {
/*  A stack is made of two or more images. */
constexpr int kMinStackFrames = 2;
// Past this many sidecars the write gets a popup; below it a busy cursor.
constexpr int kAnnounceSidecars = 25;
/*  Past this many selected images the menu is not worked out row by row as it opens
    (select all in a large Library): every command is offered, and one that finds
    nothing to do changes nothing. */
constexpr int kMaxStackStateRows = 5000;
}

QStringList MW::selectedStackFrames(QHash<QString, QString> *partnerOf) const
{
    QStringList frames;
    if (!dm || !dm->sf || !dm->selectionModel) return frames;
    QList<int> sfRows;
    for (const QModelIndex &idx : RowSelection::Rows(dm->selectionModel))
        sfRows << idx.row();
    std::sort(sfRows.begin(), sfRows.end());
    const int cur = dm->currentSfRow;
    if (sfRows.isEmpty() && cur >= 0 && cur < dm->sf->rowCount()) sfRows << cur;
    if (sfRows.contains(cur)) {
        sfRows.removeOne(cur);
        sfRows.prepend(cur);
    }

    QSet<QString> seen;
    for (const int r : std::as_const(sfRows)) {
        const QString key = dm->sf->index(r, 0).data(G::KeyRole).toString();
        const QString src = VersionKey::sourceOf(key);
        if (src.isEmpty() || seen.contains(src)) continue;
        seen.insert(src);
        frames << src;
        if (!partnerOf || !G::combineRawJpg) continue;
        /*  The combined pair's hidden raw: in the stack with its JPG. */
        const int dmRow = dm->rowFromKey(src);
        if (dmRow < 0) continue;
        const QVariant other = dm->index(dmRow, G::PathColumn).data(G::DupOtherIdxRole);
        if (!other.isValid()) continue;
        const QString otherPath =
            dm->index(other.toInt(), G::PathColumn).data(G::KeyRole).toString();
        if (!otherPath.isEmpty() && otherPath != src) partnerOf->insert(src, otherPath);
    }
    return frames;
}

QStringList MW::stackMemberPaths(const QString &id) const
{
    QStringList paths;
    if (!dm || id.isEmpty()) return paths;
    struct M { int pos; int row; QString path; };
    QList<M> members;
    dm->rowStore.forEachRow({{G::StackColumn, Qt::EditRole},
                             {G::StackPosColumn, Qt::EditRole},
                             {G::PathColumn, G::KeyRole}},
                            [&](int row, const QVariant *v) {
        if (v[0].toString() != id) return;
        const QString key = v[2].toString();
        if (VersionKey::isVersion(key)) return;     // in the stack through its master
        members.append({v[1].toInt(), row, key});
    });
    std::sort(members.begin(), members.end(), [](const M &a, const M &b) {
        return a.pos != b.pos ? a.pos < b.pos : a.row < b.row;
    });
    for (const M &m : std::as_const(members)) paths << m.path;
    return paths;
}

QHash<QString, StackRef> MW::currentStackRefs(const QStringList &paths) const
{
    QHash<QString, StackRef> refs;
    for (const QString &p : paths) {
        StackRef r;
        const int row = dm ? dm->rowFromKey(p) : -1;
        if (row >= 0) {
            r.id = dm->index(row, G::StackColumn).data().toString();
            r.pos = r.id.isEmpty() ? 0 : dm->index(row, G::StackPosColumn).data().toInt();
        }
        refs.insert(p, r);
    }
    return refs;
}

QSet<QString> MW::selectedStackIds() const
{
    QSet<QString> ids;
    if (!dm) return ids;
    for (const QString &p : selectedStackFrames()) {
        const int row = dm->rowFromKey(p);
        const QString id = row >= 0 ? dm->index(row, G::StackColumn).data().toString()
                                    : QString();
        if (!id.isEmpty()) ids.insert(id);
    }
    return ids;
}

void MW::syncStackMenu()
{
/*
    Each command enabled, or greyed with the reason in its tooltip (the menu shows
    tooltips), for the selection as it is when the menu opens.
*/
    if (!groupIntoStackAction || !removeFromStackAction || !unstackAction) return;
    auto apply = [](QAction *a, const QString &tip, const QString &why) {
        a->setProperty("disabledReason", why);
        a->setToolTip(why.isEmpty() ? tip : QObject::tr("Unavailable: %1.").arg(why));
        a->setEnabled(why.isEmpty());
    };
    const QString groupTip = tr("Make the selected images one stack, joined by a rail "
                                "under their thumbnails and kept together in any sort. "
                                "The current image is the top.");
    const QString removeTip = tr("Take the selected images out of their stacks.");
    const QString unstackTip = tr("Dissolve every stack a selected image is in.");
    const QString expandTip = tr("Show every image of the selected images' stacks.");
    const QString collapseTip = tr("Show only the top image of the selected images' "
                                   "stacks.");

    QString busy;
    if (!dm) busy = tr("no images are loaded");
    else if (G::isLoadRunning || G::isModifyingDatamodel)
        busy = tr("wait until the images have finished loading");
    if (!busy.isEmpty()) {
        apply(groupIntoStackAction, groupTip, busy);
        apply(removeFromStackAction, removeTip, busy);
        apply(unstackAction, unstackTip, busy);
        apply(expandStackAction, expandTip, busy);
        apply(collapseStackAction, collapseTip, busy);
        return;
    }

    if (RowSelection::Count(dm->selectionModel) > kMaxStackStateRows) {
        apply(groupIntoStackAction, groupTip, QString());
        apply(removeFromStackAction, removeTip, QString());
        apply(unstackAction, unstackTip, QString());
        apply(expandStackAction, expandTip, QString());
        apply(collapseStackAction, collapseTip, QString());
        return;
    }

    const QStringList frames = selectedStackFrames();
    QSet<QString> ids;
    int stackedFrames = 0;
    for (const QString &p : frames) {
        const int row = dm->rowFromKey(p);
        const QString id = row >= 0 ? dm->index(row, G::StackColumn).data().toString()
                                    : QString();
        if (id.isEmpty()) continue;
        ids.insert(id);
        ++stackedFrames;
    }

    // Group: two or more frames, counting the stacks a selected image brings along
    QString groupWhy;
    if (frames.size() < kMinStackFrames) {
        int total = frames.size();
        for (const QString &id : std::as_const(ids))
            total += dm->stackSize(id) - 1;
        if (total < kMinStackFrames)
            groupWhy = tr("select two or more images to stack");
    }
    else if (ids.size() == 1 && stackedFrames == frames.size()
             && dm->stackSize(*ids.cbegin()) == int(frames.size())) {
        groupWhy = tr("the selected images are already one stack");
    }
    apply(groupIntoStackAction, groupTip, groupWhy);

    const QString notStacked = tr("no selected image is in a stack");
    apply(removeFromStackAction, removeTip, ids.isEmpty() ? notStacked : QString());
    apply(unstackAction, unstackTip, ids.isEmpty() ? notStacked : QString());

    int collapsed = 0;
    for (const QString &id : std::as_const(ids))
        if (dm->sf->stackCollapsed(id)) ++collapsed;
    apply(expandStackAction, expandTip,
          ids.isEmpty() ? notStacked
          : collapsed == 0 ? tr("the selected images' stacks are already expanded")
                           : QString());
    apply(collapseStackAction, collapseTip,
          ids.isEmpty() ? notStacked
          : collapsed == int(ids.size())
              ? tr("the selected images' stacks are already collapsed")
              : QString());
}

void MW::showStackBadgeMenu(const QModelIndex &sfIdx, const QPoint &globalPos)
{
/*
    A click on a stacks badge. The commands act on the selection, so the clicked image
    is selected first unless it is already part of it (then a multiple selection is
    kept, as a right-click keeps it).
*/
    if (G::isLogger) G::log("MW::showStackBadgeMenu");
    if (!dm || !stackBadgeMenu || !sfIdx.isValid()) return;
    if (!dm->selectionModel->isRowSelected(sfIdx.row()))
        sel->select(sfIdx, Qt::NoModifier, "MW::showStackBadgeMenu");
    syncStackMenu();
    stackBadgeMenu->exec(globalPos);
}

void MW::setStacksCollapsed(const QSet<QString> &ids, bool collapsed)
{
    if (G::isLogger) G::log("MW::setStacksCollapsed", collapsed ? "collapse" : "expand");
    if (!dm || ids.isEmpty()) return;

    /*  A group toggle: filterChange holds each view to the pixel on a stack's top --
        the current image's stack if it is one of these, it stays visible either way --
        and neither it nor the selection below scrolls (MW::groupToggleKey). Set FIRST,
        before the selection moves. */
    const int cur = dm->rowFromKey(VersionKey::sourceOf(dm->currentKey));
    const QString curId = cur >= 0 ? dm->index(cur, G::StackColumn).data().toString()
                                   : QString();
    const QString anchorId = ids.contains(curId) ? curId : *ids.cbegin();
    const int anchorTop = dm->stackTopRow(anchorId);
    groupToggleKey = anchorTop >= 0 ? dm->index(anchorTop, 0).data(G::KeyRole).toString()
                                    : QString();
    const auto clearKey = qScopeGuard([this] { groupToggleKey.clear(); });

    /*  The current image about to be hidden: move to its stack's top FIRST, so the
        selection lands on the image standing for the stack rather than wherever the
        proxy leaves current (MW::setVersionsExpanded does the same). */
    if (collapsed && ids.contains(curId)) {
        const int top = dm->stackTopRow(curId);
        if (top >= 0 && top != cur) {
            const QModelIndex t = dm->proxyIndexFromKey(
                dm->index(top, 0).data(G::KeyRole).toString());
            if (t.isValid()) sel->select(t, Qt::NoModifier, "MW::setStacksCollapsed");
        }
    }
    for (const QString &id : ids) dm->sf->setStackCollapsed(id, collapsed);
    filterChange("MW::setStacksCollapsed");
    /*  The badge color shows the state, even when a filter already hid the other members
        and no row came or went. */
    if (thumbView) thumbView->viewport()->update();
    if (gridView) gridView->viewport()->update();
}

void MW::expandStack()
{
    syncStackMenu();
    if (!expandStackAction->isEnabled()) {
        G::popup->showPopup(expandStackAction->toolTip(), 2500);
        return;
    }
    setStacksCollapsed(selectedStackIds(), false);
}

void MW::collapseStack()
{
    syncStackMenu();
    if (!collapseStackAction->isEnabled()) {
        G::popup->showPopup(collapseStackAction->toolTip(), 2500);
        return;
    }
    setStacksCollapsed(selectedStackIds(), true);
}

QStringList MW::applyStackRefs(const QHash<QString, StackRef> &refs, const QString &what)
{
/*
    The one path every stack change takes, Edit > Undo included: sidecar, then model,
    then catalog, then the sort. A file whose sidecar cannot be written keeps its old
    stack everywhere, so the grid never shows what the sidecar does not say, and the
    user is told which.
*/
    if (G::isLogger) G::log("MW::applyStackRefs", what);
    QStringList failed;
    if (!dm || refs.isEmpty()) return failed;

    const bool announce = refs.size() > kAnnounceSidecars;
    if (announce)
        G::popup->showPopupNow(tr("%1: saving %2 sidecars...").arg(what).arg(refs.size()),
                               0, true, 0.75);
    else
        QApplication::setOverrideCursor(Qt::WaitCursor);

    // the stacks this change touches, as they were (see the collapse prune below)
    QSet<QString> touchedIds;
    for (const StackRef &r : currentStackRefs(refs.keys()))
        if (r.isValid()) touchedIds.insert(r.id);

    QHash<QString, StackRef> written;
    for (auto it = refs.cbegin(); it != refs.cend(); ++it) {
        if (Stacks::write(it.key(), it.value())) written.insert(it.key(), it.value());
        else failed << it.key();
    }
    dm->setStacks(written);
    for (auto it = written.cbegin(); it != written.cend(); ++it)
        restampCatalogAfterOwnWrite(it.key());

    /*  A stack this change dissolved is no longer collapsed (an id is never reused).
        Only the touched ones: a collapsed stack that is simply not loaded keeps its
        state. With any stack collapsed, membership decides what is hidden, so the
        proxy is re-FILTERED (which re-sorts too); otherwise a re-sort puts the stack in
        one run where its top sorts. */
    const bool anyCollapsed = !dm->sf->collapsedStacks().isEmpty();
    for (const QString &id : std::as_const(touchedIds))
        if (dm->stackSize(id) == 0) dm->sf->setStackCollapsed(id, false);
    if (anyCollapsed) filterChange("MW::applyStackRefs");
    else sortChange("MW::applyStackRefs");
    if (thumbView) thumbView->viewport()->update();
    if (gridView) gridView->viewport()->update();
    if (tableView) tableView->viewport()->update();

    if (announce) G::popup->reset();
    else QApplication::restoreOverrideCursor();

    if (!failed.isEmpty()) {
        QStringList names;
        for (int i = 0; i < failed.size() && i < 3; ++i)
            names << QFileInfo(failed.at(i)).fileName();
        if (failed.size() > 3) names << tr("and %1 more").arg(failed.size() - 3);
        G::popup->showPopup(tr("%1: could not save the stack in the sidecar of %2 "
                               "(read-only folder?). Those images are unchanged.")
                                .arg(what, names.join(", ")), 5000);
    }
    return failed;
}

void MW::pushStackUndo(const QString &what, int images,
                       const QHash<QString, StackRef> &before,
                       const QHash<QString, StackRef> &after)
{
    if (!undoManager || before == after) return;
    undoManager->push(new ActionCommand(
        undoStepText(what, images),
        [this, before, what] { applyStackRefs(before, tr("Undo %1").arg(what)); },
        [this, after, what] { applyStackRefs(after, what); }));
}

void MW::groupIntoStack()
{
    if (G::isLogger) G::log("MW::groupIntoStack");
    syncStackMenu();
    if (!groupIntoStackAction->isEnabled()) {
        G::popup->showPopup(groupIntoStackAction->toolTip(), 2500);
        return;
    }
    const QString what = tr("Group into Stack");

    QHash<QString, QString> partnerOf;
    QStringList frames = selectedStackFrames(&partnerOf);

    /*  A selected image already in a stack brings its whole stack: the stacks merge.
        Their other members follow the selection, in their old order. */
    QStringList oldIds;
    for (const QString &p : std::as_const(frames)) {
        const int row = dm->rowFromKey(p);
        const QString id = row >= 0 ? dm->index(row, G::StackColumn).data().toString()
                                    : QString();
        if (!id.isEmpty() && !oldIds.contains(id)) oldIds << id;
    }
    QSet<QString> inFrames(frames.cbegin(), frames.cend());
    QSet<QString> partners;
    for (const QString &p : std::as_const(partnerOf)) partners.insert(p);
    for (const QString &id : std::as_const(oldIds)) {
        for (const QString &p : stackMemberPaths(id)) {
            if (inFrames.contains(p) || partners.contains(p)) continue;
            frames << p;
            inFrames.insert(p);
        }
    }

    const QString id = StackRef::newId();
    QHash<QString, StackRef> after;
    int pos = 0;
    for (const QString &p : std::as_const(frames)) {
        if (after.contains(p)) continue;            // a partner listed in its own right
        after.insert(p, StackRef{id, pos});
        const QString partner = partnerOf.value(p);
        if (!partner.isEmpty() && !after.contains(partner))
            after.insert(partner, StackRef{id, pos});
        ++pos;
    }
    const QHash<QString, StackRef> before = currentStackRefs(after.keys());
    const QStringList failed = applyStackRefs(after, what);
    QHash<QString, StackRef> done = after;
    for (const QString &p : failed) done.insert(p, before.value(p));
    pushStackUndo(what, pos, before, done);
}

void MW::removeFromStack()
{
    if (G::isLogger) G::log("MW::removeFromStack");
    syncStackMenu();
    if (!removeFromStackAction->isEnabled()) {
        G::popup->showPopup(removeFromStackAction->toolTip(), 2500);
        return;
    }
    const QString what = tr("Remove from Stack");

    QHash<QString, QString> partnerOf;
    const QStringList frames = selectedStackFrames(&partnerOf);
    QHash<QString, StackRef> after;
    QSet<QString> touchedIds;
    int images = 0;
    for (const QString &p : frames) {
        const int row = dm->rowFromKey(p);
        const QString id = row >= 0 ? dm->index(row, G::StackColumn).data().toString()
                                    : QString();
        if (id.isEmpty()) continue;
        touchedIds.insert(id);
        after.insert(p, StackRef());
        const QString partner = partnerOf.value(p);
        if (!partner.isEmpty()) after.insert(partner, StackRef());
        ++images;
    }

    /*  A stack left with fewer than two images is no stack: dissolve what remains.
        Counted in frames, as the grid shows them (a hidden raw is not one). */
    for (const QString &id : std::as_const(touchedIds)) {
        QStringList remaining;
        for (const QString &p : stackMemberPaths(id)) {
            if (after.contains(p)) continue;
            const int row = dm->rowFromKey(p);
            const bool hiddenRaw = G::combineRawJpg && row >= 0
                && dm->index(row, G::PathColumn).data(G::DupHideRawRole).toBool();
            if (!hiddenRaw) remaining << p;
        }
        if (remaining.size() >= kMinStackFrames) continue;
        for (const QString &p : stackMemberPaths(id))
            if (!after.contains(p)) after.insert(p, StackRef());
    }

    const QHash<QString, StackRef> before = currentStackRefs(after.keys());
    const QStringList failed = applyStackRefs(after, what);
    QHash<QString, StackRef> done = after;
    for (const QString &p : failed) done.insert(p, before.value(p));
    pushStackUndo(what, images, before, done);
}

void MW::unstack()
{
    if (G::isLogger) G::log("MW::unstack");
    syncStackMenu();
    if (!unstackAction->isEnabled()) {
        G::popup->showPopup(unstackAction->toolTip(), 2500);
        return;
    }
    const QString what = tr("Unstack");

    QSet<QString> ids;
    for (const QString &p : selectedStackFrames()) {
        const int row = dm->rowFromKey(p);
        const QString id = row >= 0 ? dm->index(row, G::StackColumn).data().toString()
                                    : QString();
        if (!id.isEmpty()) ids.insert(id);
    }
    QHash<QString, StackRef> after;
    for (const QString &id : std::as_const(ids))
        for (const QString &p : stackMemberPaths(id)) after.insert(p, StackRef());

    const QHash<QString, StackRef> before = currentStackRefs(after.keys());
    const QStringList failed = applyStackRefs(after, what);
    QHash<QString, StackRef> done = after;
    for (const QString &p : failed) done.insert(p, before.value(p));
    pushStackUndo(what, int(after.size()), before, done);
}
