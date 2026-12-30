#include "Main/mainwindow.h"
#include "Utilities/msgbox.h"
#include "Utilities/editprogress.h"
#include <optional>
#include "Utilities/versionkey.h"
#include "Utilities/fileops.h"
#include "Dialogs/keyworddropdlg.h"
#include "Dialogs/keywordmergedlg.h"
#include "Dialogs/keywordtidydlg.h"
#include "Datamodel/keywordauditstore.h"
#include "Utilities/inference/imageembedder.h"
#include "Utilities/modelstore.h"
#include "Metadata/keywordpaths.h"
#include "Main/keywordsuggester.h"
#include "Cache/pathkey.h"
#include "Undo/keywordundo.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>

#include <functional>

namespace {

/*
    THE TWO PROPERTIES A SET OF PATHS IS WRITTEN AS.

    dc:subject gets the LEAF of every path plus any depth-1 path (which is a leaf
    already); lr:hierarchicalSubject gets the paths of depth 2 or more, whole. A depth-1
    path is deliberately NOT written as a one-element hierarchical entry: it carries no
    hierarchy, it is fewer bytes, and it is what an application that has never heard of
    lr: writes.

    READING THIS BACK IS IDEMPOTENT, which is the property that matters.
    keywordEffectivePaths consumes exactly the dc:subject entries that name a node of one
    of the paths -- which is precisely the set emitted here -- leaving the depth-1 entries
    as roots. So the input list is reconstructed exactly, and a second write of an
    unchanged image is a no-op rather than a slow drift.

    dc:subject IS DE-DUPLICATED, because two keywords can share a leaf: the two Vancouvers
    would otherwise put "Vancouver" into dc:subject twice, which no other application does
    and which reads as a duplicate tag anywhere this file is opened. It costs nothing on
    read-back -- one entry is consumed by both paths, and both paths survive in
    lr:hierarchicalSubject.

    SHARED BY ALL THREE WRITERS -- the dock, a retag after a rename, and the flat-keyword
    tidy -- because an image tagged from one and rewritten by another must end up with the
    same shape, and three copies of this is three chances for one of them to drift.
*/
void composeKeywordWrite(const QStringList &paths, QStringList &subject,
                         QStringList &hierarchical)
{
    QSet<QString> subjectSeen;
    for (const QString &p : paths) {
        const QString leaf = keywordLeafOf(p);
        const QString leafFold = keywordFold(leaf);
        if (!leafFold.isEmpty() && !subjectSeen.contains(leafFold)) {
            subjectSeen.insert(leafFold);
            subject << leaf;
        }
        if (p.contains('|')) hierarchical << p;
    }
}

/*
    A STOPWATCH FOR THE KEYWORD MOVE PATH.

    A drop that files keywords is the one gesture in this app that can take minutes, and
    every attempt to reason about which part of it was slow has been wrong -- the phases
    span a sidecar write, a synchronous rebuild of the whole keyword tree, a proxy
    re-filter and four separate catalog queries, any of which is a plausible culprit and
    none of which announces itself. So it is measured instead of argued about.

    IT REPORTS WHENEVER THE MOVE WAS SLOW, not only under --perfprobe. A move that took a
    minute is a bug report the user is holding, and asking them to reproduce it a second
    time with a launch flag they were not told about is how a measurement gets lost. Under
    a second it says nothing, which is every ordinary drop.

    THE MARKS ARE PLACED WHERE THE WORK IS, including inside MW::rebuildKeywordFilters,
    which is why the timer is a file-static rather than a local: that function is a phase
    of the move and also has its own callers. mark() does nothing unless a move started
    the clock, so the other callers cost a bool test.
*/
struct MovePhases
{
    QElapsedTimer clock;
    QList<QPair<QString, qint64>> phases;
    qint64 last = 0;
    bool active = false;

    void start()
    {
        phases.clear();
        last = 0;
        active = true;
        clock.start();
    }

    void mark(const QString &name)
    {
        if (!active) return;
        const qint64 now = clock.elapsed();
        phases.append({name, now - last});
        last = now;
    }

    /* Returns the total, so the caller can decide whether it was worth saying. */
    qint64 report(const QString &what)
    {
        if (!active) return 0;
        active = false;
        const qint64 total = clock.elapsed();
        if (!G::isPerfProbe && total < 1000) return total;

        QStringList parts;
        for (const auto &p : std::as_const(phases))
            parts << QString("%1 %2 ms").arg(p.first).arg(p.second);
        qDebug().noquote() << QString("[PERF] KWMOVE %1: total %2 ms | %3")
                                  .arg(what).arg(total).arg(parts.join(" | "));
        return total;
    }
};
MovePhases movePhases;

/*
    What the per-image half of a move actually spends its time on, accumulated across
    every row of every pass so one line can carry it. Separated from the phases above
    because the loop is in MW::applyKeywordsToSelection, which a move calls once per
    checked keyword -- a phase mark per call would report the number of keywords, not the
    number of images.
*/
struct WritePhases
{
    qint64 readMeta = 0;        // dm->imMetadata: the model row into metadata->m
    qint64 writeFile = 0;       // Metadata::writeXMP: the sidecar
    qint64 writeModel = 0;      // three setValDm emissions
    qint64 writeCatalog = 0;    // updateCatalogForRow: build the row and queue the commit
    qint64 dupPair = 0;         // the hidden half of a raw+jpg pair: its sidecar and row
    int rows = 0;
    int written = 0;
    int skipped = 0;            // nothing changed for that row

    void reset() { *this = WritePhases(); }

    QString line() const
    {
        return QString("rows %1 (wrote %2, unchanged %3) | read %4 ms | sidecar %5 ms | "
                       "model %6 ms | rawjpg %7 ms | catalog %8 ms")
            .arg(rows).arg(written).arg(skipped)
            .arg(readMeta / 1000000).arg(writeFile / 1000000)
            .arg(writeModel / 1000000).arg(dupPair / 1000000)
            .arg(writeCatalog / 1000000);
    }
};
WritePhases writePhases;

}  // namespace

/*
    APPLYING KEYWORDS TO A SELECTION.

    Modelled line for line on MW::setRating (Main/sortandfilter.cpp), because a metadata
    edit has a fixed shape in this app and departing from it is how the fiddly parts get
    missed: snapshot the selection before touching the model, mirror the edit onto the
    hidden half of a raw+jpg pair, keep the catalog in step per row, and only then rebuild
    the filters and let the proxy re-run.

    ONE THING IS DELIBERATELY THE OPPOSITE WAY ROUND, and it is the trap in this file.
    setRating writes the MODEL first and the file second. Keywords write the FILE first
    and the model second. The reason is that every other edited field carries a shadow
    COLUMN in the datamodel -- G::_RatingColumn beside G::RatingColumn -- and keywords
    deliberately do not, because two more QStringList columns at 250k rows is real memory
    spent to re-derive what the model already holds. DataModel::imMetadata therefore takes
    the shadow from the model's own value, so a model updated FIRST would make the shadow
    equal to the new value and Metadata::writeXMP would conclude nothing had changed and
    write nothing at all. Silently.

    Anyone tidying this to match setRating will break keyword writing without breaking a
    build or a test that does not exist yet. That is why it is written down twice -- here
    and at the shadow assignment in DataModel::imMetadata.
*/

QMap<QString, int> MW::keywordsInSelection() const
{
/*
    Every keyword path carried by the selection, with how many of the selected images
    carry it. The tag zone shows a tag per key and marks the ones whose count is below
    the selection size as partial.

    READ FROM THE LITERAL AND HIERARCHICAL COLUMNS, not from G::KeywordsAllColumn. That
    column holds the prefix EXPANSION -- every ancestor of every path -- which is what
    gets filtered on and is emphatically not what the user assigned. Showing it would put
    a tag for "Fauna" on an image the user only ever tagged "Fauna|Bird|Heron", and
    removing that tag would then have to mean something.
*/
    QMap<QString, int> out;
    if (!dm || !sel) return out;

    /*  dm->selectionModel->selectedRows(), NOT Selection::selectedRows. That member
        exists, compiles, and is NEVER ASSIGNED -- the only code that filled it is inside
        a commented-out "old code" block in Selection::save. Reading it returns an empty
        list forever, so the tag zone reported "No images selected" with an image
        selected, and applyKeywordsToSelection quietly did nothing at all. The live
        selection is the QItemSelectionModel's, which is what MW::setRating uses. */
    const QModelIndexList selection = RowSelection::Rows(dm->selectionModel);
    for (const QModelIndex &sfIdx : selection) {
        const int dmRow = dm->modelRowFromProxyRow(sfIdx.row());
        if (dmRow < 0) continue;
        const QStringList literal =
            dm->index(dmRow, G::KeywordsColumn).data().toStringList();
        const QStringList paths =
            dm->index(dmRow, G::KeywordPathsColumn).data().toStringList();
        for (const QString &p : keywordEffectivePaths(literal, paths)) out[p]++;
    }
    return out;
}

bool MW::writeKeywordRow(int dmRow, const QString &fPath, const QStringList &subject,
                         const QStringList &hierarchical, const QString &src)
{
/*
    One image's keywords, written the one way they are written: the file, then the
    model's three columns, then the hidden half of a raw+jpg pair, then the catalog and
    the image's versions. The per-row body of applyKeywordsToSelection, shared with
    Edit > Undo (applyKeywordLists). Returns whether the file was written.
*/
    QElapsedTimer stopwatch;
    /*  THE FILE FIRST. See the note at the top of this file: with no shadow column,
        updating the model before this would hide the edit from writeXMP. */
    stopwatch.restart();
    dm->imMetadata(fPath, true);        // true = load metadata->m AND its shadows
    metadata->setKeywords(subject, hierarchical);
    writePhases.readMeta += stopwatch.nsecsElapsed();

    stopwatch.restart();
    const bool wroteFile = metadata->writeXMP(fPath, src);
    writePhases.writeFile += stopwatch.nsecsElapsed();
    if (wroteFile) ++writePhases.written;

    /*  THEN THE MODEL, all three columns. The two source columns hold what the file
        now holds; the third is the prefix expansion the filters and the catalog read,
        and it is derived here exactly as DataModel::addMetadataForItem derives it so
        an edited row and a freshly read one cannot disagree. */
    stopwatch.restart();
    const QStringList expanded =
        keywordPrefixExpand(keywordEffectivePaths(subject, hierarchical));
    emit setValDm(dmRow, G::KeywordsColumn, subject, dm->instance, src, Qt::EditRole);
    emit setValDm(dmRow, G::KeywordPathsColumn, hierarchical, dm->instance, src,
                  Qt::EditRole);
    emit setValDm(dmRow, G::KeywordsAllColumn, expanded, dm->instance, src,
                  Qt::EditRole);
    writePhases.writeModel += stopwatch.nsecsElapsed();

    /*  A raw+jpg pair is ONE picture with two files, and the hidden half has to carry
        the same keywords or a keyword filter would hide one of them. Its sidecar is
        written too -- the hidden row is a real file the user may later see on its
        own. Mirrors what MW::setRating does for the rating. */
    stopwatch.restart();
    if (combineRawJpg) {
        const int rowDup = dm->isDupJpg(dmRow) ? dm->dupOtherRow(dmRow) : -1;
        if (rowDup >= 0) {
            const QString dupPath =
                dm->index(rowDup, G::PathColumn).data(G::KeyRole).toString();
            if (!dupPath.isEmpty()) {
                dm->imMetadata(dupPath, true);
                metadata->setKeywords(subject, hierarchical);
                metadata->writeXMP(dupPath, src);
            }
            emit setValDm(rowDup, G::KeywordsColumn, subject, dm->instance, src,
                          Qt::EditRole);
            emit setValDm(rowDup, G::KeywordPathsColumn, hierarchical, dm->instance,
                          src, Qt::EditRole);
            emit setValDm(rowDup, G::KeywordsAllColumn, expanded, dm->instance, src,
                          Qt::EditRole);
            updateCatalogForRow(rowDup);
        }
    }
    writePhases.dupPair += stopwatch.nsecsElapsed();

    /*  And the index, so a keyword set in Catalog scope is searchable without
        reopening the folder. Scope-gated inside updateCatalogForRow: an EDIT must not
        be what puts an out-of-scope image into the catalog. */
    stopwatch.restart();
    updateCatalogForRow(dmRow);
    writePhases.writeCatalog += stopwatch.nsecsElapsed();
    dm->syncSharedToVersions(fPath);            // the group shows the file's keywords
    return wroteFile;
}

void MW::applyKeywordsToSelection(const QStringList &add, const QStringList &remove,
                                 bool rebuildFilters, bool replace)
{
/*
    Add and/or remove keyword paths across the selection.

    ADD AND REMOVE IN ONE PASS rather than two calls. Re-parenting a keyword is a remove
    and an add of the same image, and doing them as two passes would write every sidecar
    twice and fire two filter rebuilds for one user action.

    REMOVING A PATH REMOVES ITS SUBTREE. Taking "Fauna|Bird" off an image cannot sensibly
    leave "Fauna|Bird|Heron" on it -- the path would name a parent the image no longer
    claims. keywordIsDescendant is the same test the vocabulary tree uses to reject a drop
    onto a node's own descendant, shared so the two cannot disagree about what "beneath"
    means.
*/
    if (G::isLogger) G::log("MW::applyKeywordsToSelection");
    if (!dm || !sel || !metadata) return;
    if (add.isEmpty() && remove.isEmpty()) return;

    /*  dm->selectionModel->selectedRows(), NOT Selection::selectedRows. That member
        exists, compiles, and is NEVER ASSIGNED -- the only code that filled it is inside
        a commented-out "old code" block in Selection::save. Reading it returns an empty
        list forever, so the tag zone reported "No images selected" with an image
        selected, and applyKeywordsToSelection quietly did nothing at all. The live
        selection is the QItemSelectionModel's, which is what MW::setRating uses. */
    const QModelIndexList selection = RowSelection::Rows(dm->selectionModel);
    if (selection.isEmpty()) return;

    /*  Snapshot the rows FIRST. The proxy re-filters as the model changes, so iterating
        the selection while editing it walks off the end of a list that is moving. Same
        reason, same fix, as MW::setRating. */
    QList<int> rows;
    rows.reserve(selection.size());
    QSet<int> seenRows;
    int unreachable = 0;
    for (const QModelIndex &sfIdx : selection) {
        int dmRow = dm->modelRowFromProxyRow(sfIdx.row());
        /*  Keywords are the FILE's, shared by a master and its versions: a version row's
            edit is made on its master's row (once, however many of the group are
            selected) and copied to the group below (DataModel::syncSharedToVersions). */
        const QString k = dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString();
        if (VersionKey::isVersion(k)) dmRow = dm->rowFromKey(VersionKey::sourceOf(k));
        if (dmRow >= 0 && !seenRows.contains(dmRow)) {
            seenRows.insert(dmRow);
            /*  Its drive unplugged or the file gone: the sidecar cannot be written, and
                the model and the index must not claim keywords the file does not hold. */
            const QString rowKey =
                dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString();
            if (!isSidecarWritable(rowKey)) { ++unreachable; continue; }
            rows.append(dmRow);
        }
    }
    if (unreachable && G::popup)
        G::popup->showPopup(unreachableEditText(unreachable), 3000);
    if (rows.isEmpty()) return;

    QStringList removeFolded;
    for (const QString &r : remove) removeFolded << keywordFold(r);

    const QString src = "MW::applyKeywordsToSelection";
    int written = 0;

    /*  A STANDALONE CALL MEASURES ITSELF; A MOVE RESETS ONCE AND LETS ITS PASSES ADD UP.
        rebuildFilters is false exactly when MW::applyKeywordMoves is driving, one pass per
        checked keyword, and the interesting number there is images -- not passes. */
    if (rebuildFilters) writePhases.reset();
    writePhases.rows += rows.size();
    PathValues before, after;           // each file's keyword lists, for Edit > Undo

    /*  THE BAR NEEDS A MAXIMUM OR ITS VALUE MEANS NOTHING. The setProgress calls below
        have been here from the start and had never moved anything: no caller set a
        maximum, so the value ran against whatever a previous operation had left -- and
        no caller made the bar VISIBLE either, so the two writes were invisible as well
        as meaningless. Setting the range here rather than in each caller is what makes
        that impossible to forget again; VISIBILITY stays the caller's, because it is the
        caller that knows whether this is a long operation worth a bar or a single-image
        tag that would only flicker one. */
    G::popup->setProgressMax(rows.size());
    G::popup->setProgress(0);

    /*  A STANDALONE TAG of a large selection reports in the status bar once it runs past
        a second (EditProgress). A caller driving several passes (MW::applyKeywordMoves,
        rebuildFilters false) has its own popup up and owns the feedback. */
    std::optional<EditProgress> editProgress;
    if (rebuildFilters) editProgress.emplace("Keywords", rows.size());

    for (int i = 0; i < rows.size(); ++i) {
        const int dmRow = rows.at(i);
        const QString fPath =
            dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString();
        if (fPath.isEmpty()) continue;

        /*  What the image carries now, as PATHS: the literal dc:subject list and the
            hierarchical list resolved through leaf consumption, so the tag Lightroom
            wrote twice is one entry rather than two. */
        const QStringList literal =
            dm->index(dmRow, G::KeywordsColumn).data().toStringList();
        const QStringList paths =
            dm->index(dmRow, G::KeywordPathsColumn).data().toStringList();

        QStringList have = keywordEffectivePaths(literal, paths);

        QStringList next;
        QSet<QString> seen;
        bool removedAny = false;
        for (const QString &p : have) {
            const QString fold = keywordFold(p);
            bool drop = false;
            for (const QString &r : removeFolded)
                if (keywordIsDescendant(fold, r)) { drop = true; break; }
            if (drop) { removedAny = true; continue; }
            if (seen.contains(fold)) continue;
            seen.insert(fold);
            next << p;
        }
        for (const QString &a : (replace && !removedAny) ? QStringList() : add) {
            const QString trimmed = keywordNodes(a).join('|');
            if (trimmed.isEmpty()) continue;
            const QString fold = keywordFold(trimmed);
            if (seen.contains(fold)) continue;
            seen.insert(fold);
            next << trimmed;
        }

        /*  An added keyword that is an ancestor of one the image already carries says
            nothing new, and one that is a descendant supersedes its ancestor: pruned the
            way the read path prunes (keywordEffectivePaths), so the comparison below is
            like for like and a no-op add rewrites no file. */
        next = keywordPruneAncestors(next);
        next.sort(Qt::CaseInsensitive);

        /*  NOTHING CHANGED FOR THIS ROW, which is the ordinary case rather than an
            error: removing a keyword from a selection where only some images carry it,
            or adding one several already have. Skipping here means the file is not
            rewritten and its ModifyDate is not touched. writeXMP would decline the write
            anyway (its change detection compares the same two sets), but it would also
            log a warning per row, and a hundred warnings for a working operation is
            noise that hides the one that matters. */
        auto folded = [](QStringList v) {
            for (QString &s : v) s = keywordFold(s);
            v.sort();
            return v;
        };
        if (folded(next) == folded(have)) {
            ++writePhases.skipped;
            G::popup->setProgress(i + 1);
            G::popup->pulse();
            if (editProgress) editProgress->step(i + 1);
            continue;
        }

        /*  WHAT GOES INTO THE FILE -- see composeKeywordWrite at the top of this file
            for the shape and for why reading it back is idempotent. */
        QStringList subject, hierarchical;
        composeKeywordWrite(next, subject, hierarchical);

        if (writeKeywordRow(dmRow, fPath, subject, hierarchical, src)) ++written;
        before.append({fPath, QVariantList{literal, paths}});
        after.append({fPath, QVariantList{subject, hierarchical}});

        /*  THE BAR IS ACTUALLY DRAWN NOW. setProgress only writes the value, and nothing
            in this loop turns the event loop, so on a long rewrite it sat at zero for the
            whole operation. Popup::pulse throttles itself; see it for why that matters. */
        G::popup->setProgress(i + 1);
        G::popup->pulse();
        if (editProgress) editProgress->step(i + 1);
    }

    if (G::isLogger)
        G::log("MW::applyKeywordsToSelection", QString("wrote %1 of %2 rows")
                                                   .arg(written).arg(rows.size()));

    /*  One Edit > Undo step: each changed file's subject and hierarchical lists as they
        were and as written. A keyword move (applyKeywordMoves) runs several passes
        inside one UndoMacro, so they undo together. */
    if (undoManager && !before.isEmpty()) {
        const QString what = add.isEmpty() ? "Remove Keyword"
                           : remove.isEmpty() ? "Add Keyword" : "Keywords";
        undoManager->push(new PathValuesCommand(
            undoStepText(what, int(before.size())), before, after,
            [this](const PathValues &v) { applyKeywordLists(v); }));
    }

    /*  HOISTED OUT WHEN THE CALLER IS LOOPING. Filing several checked keywords at once
        is one user action and must cost one rebuild, not one per keyword -- this deletes
        and recreates the entire keyword tree. See MW::applyKeywordMoves. */
    if (rebuildFilters) {
        editProgress->phase("rebuilding the keyword filters");
        rebuildKeywordFilters(src);
        /*  The Keyword list's image counts. A looping caller (applyKeywordMoves)
            refreshes them once itself. */
        if (!before.isEmpty()) scheduleKeywordCountsRefresh();
    }
}

void MW::applyKeywordLists(const PathValues &lists)
{
/*
    Edit > Undo / Redo of a keyword edit: each file's subject and hierarchical lists
    (a QVariantList of the two) written back as they were. A loaded image goes through
    writeKeywordRow, exactly as the edit did; one no longer loaded takes the lists
    straight into its sidecar (writeKeywordsToSidecar, the retag's writer for unloaded
    folders), and the catalog catches up on the next visit.
*/
    if (G::isLogger) G::log("MW::applyKeywordLists");
    if (!dm || !metadata) return;
    const QString src = "MW::applyKeywordLists";
    EditProgress editProgress("Keywords", int(lists.size()));
    int unreachable = 0;
    for (int i = 0; i < lists.size(); ++i) {
        const QString fPath = lists.at(i).first;
        const QVariantList v = lists.at(i).second.toList();
        const QStringList subject = v.value(0).toStringList();
        const QStringList hierarchical = v.value(1).toStringList();
        if (!isSidecarWritable(fPath)) {        // see applyKeywordsToSelection
            ++unreachable;
            editProgress.step(i + 1);
            continue;
        }
        const int dmRow = dm->rowFromKey(fPath);
        if (dmRow >= 0) writeKeywordRow(dmRow, fPath, subject, hierarchical, src);
        else metadata->writeKeywordsToSidecar(fPath, subject, hierarchical);
        editProgress.step(i + 1);
    }
    editProgress.phase("rebuilding the keyword filters");
    rebuildKeywordFilters(src);
    refreshKeywordsDock();
    scheduleKeywordCountsRefresh();     // the Keyword list's image counts
    if (unreachable && G::popup)
        G::popup->showPopup(unreachableEditText(unreachable), 3000);
}

void MW::filterBuildCompleted()
{
/*
    A full build finished without being aborted, so the retry allowance is restored. See
    MW::rebuildAbortedFilters for why there is an allowance at all.
*/
    filterRebuildAttempts = 0;

    /*  Launched into the Keywords workflow: the build just filled the Keywords category
        the layout had already focused, so focus it again -- once, not on every load. */
    if (focusKeywordsFiltersAfterBuild) {
        focusKeywordsFiltersAfterBuild = false;
        focusKeywordsFilters();
    }

    /*  THE LAST WORD OF THE LOAD. The filter build is the end of the wait that the
        central widget has been narrating, but it is not the end of the load: the image
        cache is still decoding the first image, and it is the cache that finally puts the
        loupe up (MW::refreshViewsOnCacheChange). Without this the pane would sit on
        whichever category finished last, which reads as a stall in the filters. A no-op
        once the loupe is up. NOT WHEN THE FILTRATION IS EMPTY: there is nothing to load,
        and this overwrote MW::nullFiltration's message with a "Loading images ..." that
        never finished (a restored filter that matches nothing in the Library, or a folder
        with no images: "0 images loaded. Loading images ..."). */
    if (!loadCurtainUp && dm->sf->rowCount() == 0) {
        showCentralMessageIfNoImages();
        return;
    }
    setCentralProgressMessage(loadedMsg() + "Loading images ...");

}

void MW::rebuildAbortedFilters()
{
/*
    A full filter build cleared the category tree and was aborted before refilling it.
    Run it again.

    DELAYED AND COALESCED, because the abort means something else wanted the filters
    rebuilt and may still be arriving -- restarting instantly would be aborted by the next
    one and could ping-pong. A quarter of a second is long enough for a burst of row
    removals or a scroll-in verification to finish and far below noticing.

    ONE PENDING RESTART AT A TIME, which is what stops the ping-pong outright: a second
    abort while a restart is already queued changes nothing, and the queued build will
    pick up whatever the model looks like when it runs.

    IT IS ALLOWED TO ABORT AGAIN. If it does, this fires again -- and that is correct
    rather than a loop, because each abort means a newer request took over, and the churn
    ends when the thing causing it does. What is not allowed is stopping with the tree
    half-cleared, which is where this started.
*/
    if (G::isLogger) G::log("MW::rebuildAbortedFilters");
    if (!buildFilters || !filters) return;
    if (filterRebuildPending) return;

    /*  BOUNDED, because a re-run can be aborted too and would ask for another. Each one
        is a FULL rebuild over every row in the model -- seconds on a catalog scope -- so
        a chain of them is a minute of the application apparently doing nothing, which is
        exactly what an unbounded retry earned. Three consecutive attempts is enough to
        ride out a burst of row removals or a scroll-in verification; past that the churn
        is not a burst and retrying is not the answer. The counter is cleared by
        BuildFilters::finishedBuildFilters, which only fires when a build COMPLETES, so a
        successful rebuild restores the full allowance. */
    if (++filterRebuildAttempts > 3) {
        G::issue("Warning", "Gave up re-running an aborted filter build; the filter "
                            "categories may be incomplete",
                 "MW::rebuildAbortedFilters");
        return;
    }

    filterRebuildPending = true;
    QTimer::singleShot(250, this, [this] {
        filterRebuildPending = false;
        if (!buildFilters || !dm || dm->rowCount() == 0) return;
        /*  The model is being rebuilt; that load ends with its own full build, which is
            the re-run this wanted. Retrying into it would only be aborted again. */
        if (G::isModifyingDatamodel || G::isLoadRunning || G::stop) return;
        buildFilters->build(BuildFilters::NoAfterAction);
    });
}

void MW::rebuildKeywordFilters(const QString &src)
{
/*
    Rebuild the Keywords category after keywords were written, and repaint the icons.

    MUST EXECUTE IN THIS ORDER: suspend the proxy, rebuild the category, then let
    filterChange lift the suspension and re-run.

    runSync = TRUE, which is where this departs from MW::setRating rather than copying it.
    BuildFilters::updateCategory documents the rule: a caller that immediately follows it
    with MW::filterChange must run the rebuild inline, because otherwise filterChange
    un-suspends and re-runs filterAcceptsRow while the WORKER thread is still mutating the
    category tree items -- a use-after-free (see MW::togglePick, which passes runSync
    exactly when a filterChange follows). setRating and setColorClass do not, which looks
    like a latent instance of the same hazard; that is not this file's to fix, but it is
    not a pattern to copy either. Keywords have more reason to obey it than any other
    category: this rebuild DELETES and recreates the whole tree
    (Filters::updateKeywordItems), so there is strictly more for a live filter pass to
    walk into.
*/
    if (!dm || !buildFilters) return;

    /*  THE FILTERS PANEL KEEPS ITS PLACE. updateKeywordItems deletes and recreates every
        keyword item (keeping check and expansion state), and emptying the category
        clamps the scroll bar -- so the panel jumped back toward the top after every
        keyword edit, away from the keyword the user was working on. */
    const int filtersV = filters ? filters->verticalScrollBar()->value() : 0;
    const int filtersH = filters ? filters->horizontalScrollBar()->value() : 0;

    dm->sf->suspend(true, src);
    buildFilters->updateCategory(BuildFilters::KeywordEdit,
                                 BuildFilters::NoAfterAction, /*runSync*/ true);
    movePhases.mark("updateCategory");

    filterChange(src);
    movePhases.mark("filterChange");

    thumbView->refreshIcons(src);
    gridView->refreshIcons(src);
    movePhases.mark("refreshIcons");

    /*  The rebuild recreated every keyword item, so the unfiled marking has to be put
        back on the new ones. Cheap: a set lookup per node. */
    refreshFilterVocabMarking();
    movePhases.mark("vocabMarking");

    /*  Restore after a synchronous layout, so the range is the new tree's and not a
        stale one -- and again a tick later, because the view's own delayed layout can
        clamp it a second time once control returns to the event loop. */
    if (filters) {
        filters->doItemsLayout();
        filters->verticalScrollBar()->setValue(filtersV);
        filters->horizontalScrollBar()->setValue(filtersH);
        QPointer<Filters> f = filters;
        QTimer::singleShot(0, filters, [f, filtersV, filtersH] {
            if (!f) return;
            f->verticalScrollBar()->setValue(filtersV);
            f->horizontalScrollBar()->setValue(filtersH);
        });
    }
}

void MW::keywordPathChanged(const QString &oldPath, const QString &newPath)
{
/*
    A vocabulary node was renamed, re-parented or merged. The NAME has already changed;
    this brings every catalogued image that carries the old path, or anything beneath
    it, into line.

    ALWAYS, AND EVERYWHERE, WITHOUT ASKING. The keyword list and the images must not
    disagree: a rename that left the files alone turned the current image's tag unfiled
    under the user's eyes, which reads as the rename having failed. The rewrite is one
    Edit > Undo step together with the rename (KeywordTree opens the UndoMacro), so a
    mistaken rename is undone, files and all, with one keystroke. retagKeywordPath shows
    the progress and the count, and refreshes the dock.
*/
    if (G::isLogger) G::log("MW::keywordPathChanged");
    if (oldPath.isEmpty() || newPath.isEmpty() || oldPath == newPath) return;
    retagKeywordPath(oldPath, newPath);
}

int MW::retagKeywordPath(const QString &oldPath, const QString &newPath,
                         const QString &folder, RetagMode mode)
{
/*
    Rewrite oldPath to newPath on every image that carries it, or anything beneath it.

    THE IMAGES NEED NOT BE LOADED, and mostly are not: a rename near the root of the
    vocabulary reaches folders the datamodel has never seen. So the work is driven from
    the CATALOG rather than from the model -- Catalog::searchRows on the old path returns
    every affected image with the two verbatim keyword lists it was indexed with, which is
    everything needed to compute its new ones.

    THE QUERY NEEDS NO SUBTREE WALK. Because every image is linked to every ANCESTOR
    PREFIX of its keywords, asking for images with keyword "Location|Canada" already
    returns everything filed beneath it. The prefix range in Catalog::imagesUnderKeyword
    exists to COUNT them; finding them is plain equality.

    A DESCENDANT IS REWRITTEN AT ITS PREFIX, not replaced. Renaming "Fauna|Bird" to
    "Fauna|Birds" must turn "Fauna|Bird|Heron" into "Fauna|Birds|Heron" -- the leaf and
    everything below the renamed node are the user's and must survive. keywordIsDescendant
    decides what is affected, so this and the count the user was shown agree by
    construction.

    A LOADED ROW IS UPDATED IN THE MODEL TOO. The catalog is an index; the datamodel is
    what the user is looking at. Writing only the file would leave the panel showing the
    old keyword until the folder was reopened.
*/
    if (G::isLogger) G::log("MW::retagKeywordPath");
    if (!metadata || oldPath.isEmpty()) return 0;

    /*  THE REMOVAL IS THE SAME PASS as a rename -- Remove in the keyword list's Delete
        dialog -- with the same catalog query, subtree test, write
        and publish; only what an affected path becomes differs. See RetagMode. */
    const bool removing = mode == RetagMode::Remove;

    Catalog &cat = Catalog::instance();
    if (!cat.isAvailable()) {
        /*  The list has changed but no file can be found to follow it: say so, rather
            than leave the images silently carrying the old path. */
        G::popup->showPopup("The catalog is not available, so images tagged \"" + oldPath
                            + "\" were not updated.", 4000);
        refreshKeywordsDock();
        return 0;
    }

    CatalogQuery q;
    q.keywords = {oldPath};
    q.folder = folder;
    const QVector<CatalogRow> rows = cat.searchRows(q, 0);
    if (rows.isEmpty()) {
        refreshKeywordsDock();          // the vocabulary still changed; see below
        return 0;
    }

    /*  ANNOUNCED BEFORE THE FIRST WRITE: a rename near the root of the list reaches
        thousands of sidecars, and nothing else on screen says that is happening. */
    G::popup->showPopupNow(QString("%1 keyword \"%2\" on %3 image%4")
                               .arg(removing ? "Removing" : "Updating", oldPath,
                                    QLocale().toString(rows.size()),
                                    rows.size() == 1 ? "" : "s"),
                           0, true, 0.75);

    const QString oldFold = keywordFold(oldPath);
    int written = 0;
    beginKeywordRewrite();          // every file written below is one Edit > Undo step

    /*  setProgressMax, WHICH WAS MISSING. Without it the bar ran against whatever
        maximum the last operation left -- QProgressBar's default 100 on a fresh session,
        or the tidy's row count -- so on any run of more than that many images it pinned
        at full immediately and reported nothing for the rest of the rewrite. */
    G::popup->setProgressVisible(true);
    G::popup->setProgressMax(rows.size());
    G::popup->setProgress(0);

    for (int i = 0; i < rows.size(); ++i) {
        const CatalogRow &r = rows.at(i);
        if (r.path.isEmpty()) continue;

        const QStringList have =
            keywordEffectivePaths(r.keywordsLiteral, r.keywordPaths);

        QStringList next;
        bool changed = false;
        for (const QString &p : have) {
            if (keywordIsDescendant(keywordFold(p), oldFold)) {
                /*  Rewrite the PREFIX and keep the tail. mid() rather than replace(),
                    because a path can legitimately contain the old text further along
                    ("Fauna|Bird|Bird of prey") and only the prefix is being renamed. */
                const QString tail = p.mid(oldPath.size());     // "" or "|Harry..."
                changed = true;
                if (!removing) next << newPath + tail;
            }
            else {
                next << p;
            }
        }
        if (!changed) continue;

        /*  DE-DUPLICATED, and a MERGE is what makes this necessary rather than tidy. When
            two branches are folded together, an image filed under both -- "Canada|BC|
            Nanaimo" and "Location|Canada|BC|Nanaimo" -- has them rewritten to the SAME
            path, and without this the file would be written with that keyword twice.
            dc:subject de-duplicates on the way out; lr:hierarchicalSubject does not, so
            the double would survive into the sidecar and be read straight back. */
        QStringList unique;
        QSet<QString> seen;
        for (const QString &p : next) {
            const QString fold = keywordFold(p);
            if (seen.contains(fold)) continue;
            seen.insert(fold);
            unique << p;
        }
        next = keywordPruneAncestors(unique);     // as the read path will
        next.sort(Qt::CaseInsensitive);

        /*  Composed exactly as applyKeywordsToSelection composes it, because it is the
            same function: an image retagged here and one tagged from the dock must end
            up with the same shape. */
        QStringList subject, hierarchical;
        composeKeywordWrite(next, subject, hierarchical);

        /*  The file, then the model if the row is loaded and the index either way --
            see MW::publishKeywordWrite, which the tidy shares. Writing only the file
            would leave the panel showing the old keyword until the folder was reopened,
            and leave the catalog serving it to searches until the folder was rescanned.
            rewriteKeywords also logs the file for Edit > Undo. */
        if (rewriteKeywords(r, subject, hierarchical)) ++written;

        G::popup->setProgress(i + 1);
        G::popup->pulse();
    }

    G::popup->setProgressVisible(false);
    endKeywordRewrite(removing ? tr("Remove Keyword") : tr("Retag Keyword"));

    if (keywordVocab) keywordVocab->refreshCounts();

    /*  rebuildKeywordFilters RATHER THAN A COPY OF IT. This was the same suspend /
        updateCategory / filterChange sequence written out again, minus the two things
        that function does afterwards -- and the marking was one of them, so a retag left
        the freshly recreated keyword items unmarked until some later build happened to
        run. One caller, one definition. */
    rebuildKeywordFilters("MW::retagKeywordPath");

    /*  THE DOCK'S TAGS TOO, or the current image keeps showing the old path until the
        selection changes: publishKeywordWrite updated the model rows, but the tag zone
        and the applied (yellow) marks are only redrawn on request. */
    refreshKeywordsDock();

    QString done = QString("Updated %1 image%2.").arg(written).arg(written == 1 ? "" : "s");
    if (removing)
        done = QString("Removed \"%1\" from %2 image%3.")
                   .arg(oldPath).arg(written).arg(written == 1 ? "" : "s");
    G::popup->showPopup(done, 3000);
    return written;
}

void MW::removeKeywordEverywhere(const QString &path)
{
/*
    The images half of KeywordTree::deleteSelected: the path and everything beneath it
    come off every catalogued image. The node and its subtree have already left the list.
*/
    if (G::isLogger) G::log("MW::removeKeywordEverywhere", path);
    retagKeywordPath(path, QString(), QString(), RetagMode::Remove);
}

void MW::publishKeywordWrite(const CatalogRow &r, const QStringList &subject,
                             const QStringList &hierarchical)
{
/*
    The file has just been written. This is the other two places the same fact lives.

    A LOADED ROW IS UPDATED IN THE MODEL, because the catalog is an index and the
    datamodel is what the user is looking at: writing only the file would leave the panel
    showing the old keyword until the folder was reopened.

    A ROW THAT IS NOT LOADED IS COMMITTED TO THE INDEX from the CatalogRow it came from,
    with only its keywords replaced. commit() replaces the whole row, which is why the
    caller has to have fetched a whole one.

    ALL THREE COLUMNS EITHER WAY. The two source columns hold what the file now holds; the
    third is the prefix expansion the filters and the catalog read, derived here exactly
    as DataModel::addMetadataForItem derives it so an edited row and a freshly read one
    cannot disagree.
*/
    const QStringList expanded =
        keywordPrefixExpand(keywordEffectivePaths(subject, hierarchical));

    const int dmRow = dm ? dm->rowFromKey(r.path) : -1;
    if (dmRow >= 0) {
        const QString src = "MW::publishKeywordWrite";
        emit setValDm(dmRow, G::KeywordsColumn, subject, dm->instance, src, Qt::EditRole);
        emit setValDm(dmRow, G::KeywordPathsColumn, hierarchical, dm->instance, src,
                      Qt::EditRole);
        emit setValDm(dmRow, G::KeywordsAllColumn, expanded, dm->instance, src,
                      Qt::EditRole);
        updateCatalogForRow(dmRow);
        dm->syncSharedToVersions(r.path);       // and the image's versions, if any
        return;
    }

    CatalogRow updated = r;
    updated.keywordsLiteral = subject;
    updated.keywordPaths = hierarchical;
    updated.keywords = expanded;

    /*  RE-STAMPED, OR THE COMMIT IS SILENTLY DISCARDED. Catalog::commit skips a row whose
        (srcSize, srcMtime, sidecarMtime) still match the index -- the skip that makes
        revisiting a folder free -- and r carries the stamps it was INDEXED with. The
        write above has just moved the sidecar's mtime, so committing r unchanged offers
        the index a row that looks identical to the one it holds, and the new keywords go
        nowhere: searching in Catalog scope would keep returning the old ones until the
        folder was next opened. Two stats against a file write already paid for. */
    const QFileInfo fi(r.path);
    if (fi.exists()) {
        updated.srcSize = fi.size();
        updated.srcMtime = fi.lastModified().toSecsSinceEpoch();
    }
    const QFileInfo si(FileOps::existingSidecar(r.path));
    updated.sidecarMtime = si.exists() ? si.lastModified().toSecsSinceEpoch() : 0;

    Catalog::instance().commit({updated});
}

bool MW::rewriteKeywords(const CatalogRow &r, const QStringList &subject,
                         const QStringList &hierarchical, bool publishAlways)
{
/*
    The one write every catalog-wide keyword rewrite makes per file: the sidecar (or the
    file, as permitted), then the model and the index (publishKeywordWrite). While a
    rewrite is open the file is logged with the lists the catalog row held -- the ones
    it was found by and computed from -- so Edit > Undo can write exactly those back.
*/
    const bool ok = metadata->writeKeywordsToSidecar(r.path, subject, hierarchical);
    if (ok || publishAlways) publishKeywordWrite(r, subject, hierarchical);
    if (ok && keywordRewriteDepth > 0 && keywordRewriteLog) {
        KeywordRewrite e;
        e.row = r;
        e.oldSubject = r.keywordsLiteral;
        e.oldHierarchical = r.keywordPaths;
        e.newSubject = subject;
        e.newHierarchical = hierarchical;
        keywordRewriteLog->append(e);
    }
    return ok;
}

void MW::beginKeywordRewrite()
{
    if (keywordRewriteDepth++ > 0) return;
    // nothing is logged while Edit > Undo is itself writing the files back
    if (undoManager && !undoManager->isApplying() && !UndoManager::isSuspended())
        keywordRewriteLog = std::make_shared<QList<KeywordRewrite>>();
    else
        keywordRewriteLog.reset();
}

void MW::endKeywordRewrite(const QString &what)
{
    if (keywordRewriteDepth == 0 || --keywordRewriteDepth > 0) return;
    std::shared_ptr<QList<KeywordRewrite>> log;
    log.swap(keywordRewriteLog);
    if (!log || log->isEmpty()) return;
    undoManager->push(new ActionCommand(
        undoStepText(what, log->size()),
        [this, log] { applyKeywordRewrite(*log, /*undo*/ true); },
        [this, log] { applyKeywordRewrite(*log, /*undo*/ false); }));
}

void MW::applyKeywordRewrite(const QList<KeywordRewrite> &log, bool undo)
{
/*
    Edit > Undo (the old lists, newest first, so a file written twice ends on what it
    held before the first) or Redo (the new lists, in order) of a catalog-wide rewrite,
    through the writer the rewrite used. The file need not be loaded: the catalog row
    is enough, as it was for the rewrite. A popup with progress, as the rewrite had.
*/
    if (G::isLogger) G::log("MW::applyKeywordRewrite", undo ? "undo" : "redo");
    if (!metadata || log.isEmpty()) return;
    const QString total = QLocale().toString(log.size());
    const QString verb = undo ? "Undoing" : "Redoing";
    G::popup->showPopupNow(QString("%1 keyword changes: %2 of %2 images").arg(verb, total),
                           0, true, 0.75);
    G::popup->setProgressVisible(true);
    G::popup->setProgressMax(log.size());
    G::popup->setProgress(0);
    int failed = 0;
    for (int n = 0; n < log.size(); ++n) {
        const KeywordRewrite &e = log.at(undo ? log.size() - 1 - n : n);
        const QStringList &subject = undo ? e.oldSubject : e.newSubject;
        const QStringList &hierarchical = undo ? e.oldHierarchical : e.newHierarchical;
        if (!metadata->writeKeywordsToSidecar(e.row.path, subject, hierarchical)) {
            ++failed;
            continue;
        }
        publishKeywordWrite(e.row, subject, hierarchical);
        G::popup->setProgress(n + 1);
        G::popup->pulse(QString("%1 keyword changes: %2 of %3 images")
                            .arg(verb, QLocale().toString(n + 1), total));
    }
    G::popup->setProgressVisible(false);
    if (keywordVocab) keywordVocab->refreshCounts();
    rebuildKeywordFilters("MW::applyKeywordRewrite");
    refreshKeywordsDock();
    G::popup->reset();
    if (failed)
        G::popup->showPopup(QString("%1 image(s) could not be written. See the Issues "
                                    "log.").arg(failed), 4000);
}

void MW::tidyKeywords()
{
/*
    FILE THE FLAT KEYWORDS AND THE UNFILED BRANCHES INTO THE TREE -- the whole legacy
    vocabulary in one review. A branch is a hierarchical path images carry that the
    keyword list does not hold ("Birds|Robin" beside "Fauna|Bird|Robin"); it is matched
    and replaced the same way, as one whole path (see KeywordTidyDlg).

    WHY IT IS ONE OPERATION AND NOT A THOUSAND RENAMES. Every flat keyword could be filed
    by hand: drag the node into place in the tree and accept the retag. On a library that
    predates hierarchical keywords there are around a thousand of them, and each hand
    filing is a dialog, a catalog query and a pass over the files it touches. Doing them
    together means ONE pass over the images, so an image carrying six flat keywords is
    written once rather than six times -- which is the difference between a tidy and a
    day of watching sidecars being rewritten.

    THE VOCABULARY IS THE MATCHER. A flat keyword is filed by finding a vocabulary node
    whose LEAF is that name; the user's Lightroom import is what makes that work, and it
    is also why the ambiguity is real -- 59 names in that export appear in more than one
    branch. The dialog shows what each row matched and pre-selects the deepest.

    NOTHING IS WRITTEN UNTIL IT IS CONFIRMED TWICE: the review list, and then a count of
    the files about to change. This rewrites metadata in thousands of photographs; Edit >
    Undo writes each one's old keywords back (rewriteKeywords' log).
*/
    /*  ONE Edit > Undo step: the files (applyKeywordTidyPlan's rewrite log) and the
        keyword list's own changes (insertPaths, removeUnusedRoots). */
    UndoMacro undoStep(undoManager, tr("Tidy Keywords"));
    if (G::isLogger) G::log("MW::tidyKeywords");

    Catalog &cat = Catalog::instance();
    if (!cat.isAvailable()) {
        G::popup->showPopup("The catalog is not available.", 2000);
        return;
    }

    /*  The vocabulary has to be loaded, and not only because the dialog needs its paths:
        the dock may never have been opened this session, and an empty tree would report
        that every flat keyword matched nothing and offer to delete the lot. */
    ensureKeywordVocabLoaded();

    QStringList vocabPaths;
    if (keywordVocab) {
        /*  From the AUTHORED tree, not the observed keyword table. The observed table
            holds every path any file ever carried, including the malformed ones this is
            here to clean up, so matching against it would offer to file "Nanaimo" under
            a branch that is itself a stray. */
        std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            const int n = keywordVocab->rowCount(parent);
            for (int i = 0; i < n; ++i) {
                const QModelIndex idx = keywordVocab->index(i, 0, parent);
                vocabPaths << idx.data(KeywordVocab::PathRole).toString();
                walk(idx);
            }
        };
        walk(QModelIndex());
    }

    if (vocabPaths.isEmpty()) {
        MsgBox::information(this, "Tidy Keywords",
            "Your keyword list is empty, so there is nothing to file these keywords "
            "into.\n\nImport a keyword list, or build one from the catalog, from the "
            "Keywords panel first.");
        return;
    }

    QSet<QString> vocabFold;
    for (const QString &p : std::as_const(vocabPaths)) vocabFold.insert(keywordFold(p));

    G::popup->showPopupNow("Looking for unfiled keywords...", 0, true, 0.75);
    const QList<CatalogKeyword> unfiled = cat.tidyKeywords(vocabFold);
    G::popup->reset();

    if (unfiled.isEmpty()) {
        MsgBox::information(this, "Tidy Keywords",
            "Every keyword in the catalog is already filed in your keyword list.");
        return;
    }

    /*  The counts the review rows are decided on, from the OBSERVED table: how many
        images each vocabulary path already holds. Keyed folded, as everything that
        compares keyword paths is. */
    QHash<QString, int> pathCounts;
    for (const CatalogKeyword &k : cat.keywords())
        pathCounts.insert(keywordFold(k.path), k.count);

    KeywordTidyDlg dlg(unfiled, vocabPaths, pathCounts, this);
    if (dlg.exec() != QDialog::Accepted) return;

    const QList<KeywordTidyAction> plan = dlg.plan();
    if (plan.isEmpty()) return;

    /*  THE SECOND CONFIRMATION, and the only place a real file count appears: the dialog
        can only add up its rows, and an image carrying six flat keywords is one file. */
    const int images = cat.tidyKeywordRows(vocabFold).size();
    const QString ask =
        QString("%1 keyword%2 will be changed in up to %3 image%4.\n\n"
                "Winnow writes the change into each image's XMP sidecar or file. Edit > "
                "Undo puts every file back.\n\nGo ahead?")
            .arg(plan.size()).arg(plan.size() == 1 ? "" : "s")
            .arg(QLocale().toString(images)).arg(images == 1 ? "" : "s");
    if (MsgBox::question(this, "Tidy Keywords", ask,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) return;

    /*  ONE POPUP FROM HERE TO THE SUMMARY, reset LAST. Everything after the confirmation
        can take seconds on a large library -- the row scan, the sidecar writes, the filter
        rebuild, the prune and the vocabulary counts -- and a window that looks finished
        while that runs is indistinguishable from a hang. Each phase renames the message so
        it never describes work that has already finished. */
    G::popup->showPopupNow("Finding the images to tidy...", 0, true, 0.75);
    const int written = applyKeywordTidyPlan(plan, vocabFold);

    /*  THE VOCABULARY AND THE INDEX ARE TIDIED LAST, in that order, because both are
        answering "is anything still using this?" and the answer only becomes true once
        the images have been rewritten.

        The observed keyword rows go first-class through pruneUnusedKeywords: a flat
        keyword that has just been moved off every image it was on is a name nothing in
        the library says any more, and leaving it would keep offering a filter that
        matches nothing. The AUTHORED nodes are removed only where the user had one for a
        flat keyword and it is now empty -- see KeywordVocab::removeUnusedRoots. */
    /*  Flat names only: removeUnusedRoots deletes ROOTS, and an unfiled branch was never
        in the list to begin with. */
    QStringList tidied;
    for (const KeywordTidyAction &a : plan)
        if (!a.from.contains('|')) tidied << a.from;
    G::popup->showPopupNow("Removing unused keywords from the catalog...", 0, true, 0.75);
    cat.pruneUnusedKeywords();
    int vocabGone = 0, vocabAdded = 0;
    if (keywordVocab) {
        /*  WHERE THE KEYWORDS WENT IS IN THE LIST. An Append makes a path the list has
            never held (Location|Canada|BC|Nanaimo), and so can a Move to a hand-typed
            path; left out, the images just filed would show it as unfiled -- the state
            the tidy exists to end. insertPaths adds the missing ancestors too, in one
            reset, and costs a lookup for a path already there. */
        QStringList targets;
        for (const KeywordTidyAction &a : plan)
            if (!a.remove && !a.target.isEmpty()
                && !vocabFold.contains(keywordFold(a.target))) targets << a.target;
        if (!targets.isEmpty()) vocabAdded = keywordVocab->insertPaths(targets);

        G::popup->showPopupNow("Updating the keyword list counts...", 0, true, 0.75);
        keywordVocab->refreshCounts();
        vocabGone = keywordVocab->removeUnusedRoots(tidied);
    }
    refreshKeywordsDock();
    G::popup->reset();

    MsgBox::information(this, "Tidy Keywords",
        QString("Filed %1 keyword%2 and updated %3 image%4.%5%6")
            .arg(plan.size()).arg(plan.size() == 1 ? "" : "s")
            .arg(QLocale().toString(written)).arg(written == 1 ? "" : "s")
            .arg(vocabAdded > 0
                     ? QString("\n\n%1 keyword%2 added to your keyword list.")
                           .arg(vocabAdded).arg(vocabAdded == 1 ? " was" : "s were")
                     : QString())
            .arg(vocabGone > 0
                     ? QString("\n\n%1 empty keyword%2 removed from your keyword list.")
                           .arg(vocabGone).arg(vocabGone == 1 ? " was" : "s were")
                     : QString()));
}

int MW::applyKeywordTidyPlan(const QList<KeywordTidyAction> &plan,
                             const QSet<QString> &vocabFold)
{
/*
    ONE PASS OVER THE IMAGES, WITH THE WHOLE PLAN IN HAND. That is the reason this is not
    a loop of retagKeywordPath calls: images overlap heavily between keywords -- the same
    photograph carries "Nanaimo" and "Heron" and "16x9" -- so a call per keyword would
    open, rewrite and re-index the same sidecar once per keyword it happens to carry, and
    would touch every file's ModifyDate that many times.

    THE SET IT WALKS IS Catalog::tidyKeywordRows, the same scan and the same test that
    produced the counts the user was shown, so a row cannot be affected here that the
    dialog did not know about.

    REDUNDANT ANCESTORS ARE PRUNED, and this is the operation that creates them: moving a
    flat "Canada" onto an image that already carries Location|Canada|BC would otherwise
    leave both, and the second says nothing the first does not (see
    keywordPruneAncestors). It is scoped to the rows this rewrites -- nothing goes looking
    for redundancy in images the tidy is not already touching.

    A REMOVAL IS NOT A DELETION OF THE KEYWORD, it is the removal of a bare name from the
    images carrying it. "Location" on its own, beside Location|Canada|BC, is the same fact
    without its parents; prefix expansion still answers a search for Location.
*/
    if (G::isLogger) G::log("MW::applyKeywordTidyPlan");
    if (!metadata || plan.isEmpty()) return 0;

    Catalog &cat = Catalog::instance();
    if (!cat.isAvailable()) return 0;

    QHash<QString, QString> moveTo;     // folded keyword path -> the path it becomes
    QSet<QString> removeFold;
    for (const KeywordTidyAction &a : plan) {
        const QString fold = keywordFold(a.from);
        if (fold.isEmpty()) continue;
        if (a.remove) removeFold.insert(fold);
        else if (!a.target.isEmpty()) moveTo.insert(fold, a.target);
    }
    if (moveTo.isEmpty() && removeFold.isEmpty()) return 0;

    const QVector<CatalogRow> rows = cat.tidyKeywordRows(vocabFold);
    if (rows.isEmpty()) return 0;

    int written = 0;
    beginKeywordRewrite();          // every file written below is one Edit > Undo step
    G::popup->setProgressVisible(true);
    G::popup->setProgressMax(rows.size());
    G::popup->setProgress(0);
    /*  showPopupNow, WHICH IS WHAT THE PUMP THAT USED TO FOLLOW WAS FOR. showPopup is
        shown by a queued single-shot, so it does not appear until the event loop runs --
        and this function then holds the GUI thread for minutes. Without the pump the
        popup was still QUEUED when the loop finished, reset() hid a window that had never
        been shown, and the queued show finally fired inside the completion QMessageBox's
        own event loop: a "Tidying keywords" popup appeared AFTER the work was over, with
        msDuration 0 (no hide timer) and nothing left to hide it. It sat on screen until
        the app was restarted, reporting work that had finished hours before. Reported
        from use.

        Showing it synchronously answers that without an application pump, which on this
        path was never a fair price: every one of those repainted the whole main window,
        measured at 112-577 ms apiece on a keyword move. */
    /*  Sized on the WIDEST text the loop will show, so the auto-sized popup does not
        clip the running count as it grows. */
    const QString total = QLocale().toString(rows.size());
    G::popup->showPopupNow(QString("Tidying keywords: %1 of %1 images").arg(total),
                           0, true, 0.75);

    for (int i = 0; i < rows.size(); ++i) {
        const CatalogRow &r = rows.at(i);
        if (r.path.isEmpty()) continue;

        const QStringList have =
            keywordEffectivePaths(r.keywordsLiteral, r.keywordPaths);

        QStringList next;
        QSet<QString> seen;
        bool changed = false;
        for (const QString &p : have) {
            QString use = p;
            /*  EXACT PATHS ONLY. A row is one whole path -- a flat name, or an unfiled
                branch like "Birds|Robin" -- and nothing is matched by PREFIX: when a
                flat "Canada" is filed, "Canada|BC|Nanaimo" is not touched. That is a
                hierarchy the user has, moving it is a re-parent, and doing it here would
                rewrite thousands of paths the dialog never named. If it is unfiled it is
                a row of its own. */
            {
                const QString fold = keywordFold(use);
                if (removeFold.contains(fold)) { changed = true; continue; }
                const auto it = moveTo.constFind(fold);
                if (it != moveTo.constEnd()) { use = it.value(); changed = true; }
            }
            const QString useFold = keywordFold(use);
            /*  A move can land on a path the image ALREADY carries -- the ordinary case
                for a Lightroom library where some files were tagged the new way and some
                the old. That is a merge, not a duplicate. */
            if (seen.contains(useFold)) { changed = true; continue; }
            seen.insert(useFold);
            next << use;
        }
        if (!changed) continue;

        const QStringList pruned = keywordPruneAncestors(next);
        if (pruned.size() != next.size()) next = pruned;
        next.sort(Qt::CaseInsensitive);

        QStringList subject, hierarchical;
        composeKeywordWrite(next, subject, hierarchical);

        if (rewriteKeywords(r, subject, hierarchical)) ++written;

        /*  AND THE BAR HAS TO BE ALLOWED TO PAINT. This loop owns the GUI thread for the
            whole run -- thousands of sidecar writes -- so without this the progress bar is
            a still picture and the only honest answer to "how far has it got?" is to watch
            the file system.

            Popup::pulse, NOT AN APPLICATION PUMP. This was processEvents every 25 rows, on
            the reasoning that one row in 25 is negligible against a file write. The pump
            is not what is negligible: it repaints the entire main window, 112-577 ms a
            time as measured on a keyword move, so a tidy over ten thousand images spent
            longer painting than writing. pulse repaints the popup alone and throttles
            itself on TIME rather than on row count, which is the honest unit -- ten a
            second whether the rows take a microsecond or a second each.

            IT ALSO CLOSES A RE-ENTRANCY HOLE rather than managing one. The old pump had to
            exclude user input, because the model, the filters and the catalog are all
            mid-rewrite and a click that started a folder change here would reenter
            everything this walks. Nothing is delivered now, so there is nothing to
            exclude. */
        G::popup->setProgress(i + 1);
        G::popup->pulse(QString("Tidying keywords: %1 of %2 images")
                            .arg(QLocale().toString(i + 1), total));
    }

    /*  NOT reset here: tidyKeywords still has the index and the vocabulary to tidy,
        and resets the popup after the last of them. */
    G::popup->setProgressVisible(false);
    endKeywordRewrite(tr("Tidy Keywords"));

    if (G::isLogger)
        G::log("MW::applyKeywordTidyPlan", QString("wrote %1 of %2 rows")
                                               .arg(written).arg(rows.size()));

    /*  Same order and same reason as MW::applyKeywordsToSelection: suspend the proxy,
        rebuild the keyword category INLINE, then let filterChange lift the suspension and
        re-run. runSync is not optional when a filterChange follows -- the rebuild deletes
        and recreates the whole keyword tree. */
    if (buildFilters && filters && filters->filtersBuilt) {
        G::popup->showPopupNow("Rebuilding the keyword filters...", 0, true, 0.75);
        dm->sf->suspend(true, "MW::applyKeywordTidyPlan");
        buildFilters->updateCategory(BuildFilters::KeywordEdit,
                                     BuildFilters::NoAfterAction, /*runSync*/ true);
        filterChange("MW::applyKeywordTidyPlan");
    }

    thumbView->refreshIcons("MW::applyKeywordTidyPlan");
    gridView->refreshIcons("MW::applyKeywordTidyPlan");
    return written;
}


void MW::ensureKeywordVocabLoaded(bool withCounts)
{
/*
    Load the vocabulary if it is not loaded yet.

    THERE ARE FOUR WAYS THE DOCK CAN BECOME VISIBLE and only one of them used to load
    anything: Window > Keywords Panel (showKeywordsDock), a layout RESTORED from settings
    with the dock already on, a workspace being applied, and the dock being raised as a
    tab. The vocabulary was loaded only on the first, so a restart with the panel left
    open showed an empty tree -- which looks exactly like "the keywords are gone".

    IT RETRIES RATHER THAN LATCHING. Emptiness is the test, so a call that arrives before
    CacheDb has a path (which can happen during startup) simply does nothing and the next
    route to visibility tries again. A flag saying "we have loaded" would remember the
    failure instead of recovering from it.

    NOT RELOADED WHEN ALREADY POPULATED, because reload() resets the model and the user's
    expansion state goes with it -- and being raised as a tab is not a reason to collapse
    the branch someone was reading. Counts are refreshed instead, which is what actually
    goes stale.

    withCounts = false FOR A CALLER THAT IS ABOUT TO CHANGE THE COUNTS ITSELF. Refreshing
    them is a whole-vocabulary catalog query -- 106 ms of the 1.7 seconds a keyword move
    spent, measured, and thrown away moments later by the move's own refresh at the end.
    The two jobs were welded together because the routes to visibility wanted both; a
    caller that only needs the tree POPULATED should not pay for a number it is about to
    invalidate.
*/
    if (!keywordVocab || !keywordsDock) return;

    if (keywordVocab->rowCount(QModelIndex()) > 0) {
        if (withCounts) keywordVocab->refreshCounts();
        return;
    }
    /*  No database yet: not an error and not an empty vocabulary, just too early. */
    if (!Catalog::instance().isAvailable()) return;
    keywordVocab->reload();
}

void MW::keywordsDockVisibilityChange(bool visible)
{
    if (!visible) return;
    ensureKeywordVocabLoaded(/*withCounts*/ false);
    scheduleKeywordCountsRefresh();
    refreshKeywordsDock();
}

void MW::scheduleKeywordCountsRefresh()
{
/*
    Refresh the Keywords dock's image counts ONCE, shortly after the dock comes on screen.

    WHY NOT INLINE. KeywordVocab::refreshCounts is a whole-vocabulary catalog query --
    ~240 ms at 155k images -- and the dock becoming visible is not one event. Leaving
    Develop for the Library ran it FOUR times inside a single switch (probe trace,
    2026-10-01): visibilityChanged fired twice during setVisible and once more during
    restoreState, and setKeywordsDockVisibility asked again on its own.  That was ~950 ms
    of a 1.25 s switch, behind a window that could not repaint until it finished.

    The counts still have to be refreshed on show: they go stale while the dock is hidden
    (a catalog scan, keywords applied from another panel). So the visibility routes load
    the tree without counts and come here, and the bursts collapse to one query.

    50 ms, NOT A ZERO TIMER, like scheduleKeywordsDockRefresh: the switch posts its own
    repaint (invokeWorkspace's PaintHold), and the new layout should be on screen before
    this blocks the GUI thread.  A caller whose counts are an INPUT (the merge dialog)
    keeps calling ensureKeywordVocabLoaded() with counts, synchronously.
*/
    if (keywordCountsRefreshPending) return;
    keywordCountsRefreshPending = true;
    QTimer::singleShot(50, this, [this] {
        keywordCountsRefreshPending = false;
        if (!keywordVocab || !keywordsDock || !keywordsDock->isVisible()) return;
        keywordVocab->refreshCounts();
    });
}

void MW::scheduleKeywordsDockRefresh()
{
/*
    Refresh the Keywords dock once for a burst of selection changes.

    WHY NOT CONNECT refreshKeywordsDock DIRECTLY. Dragging a rubber band over a grid emits
    selectionChanged for every row it crosses, and each refresh walks the whole selection
    and rebuilds up to 60 tags, every one of them a QFrame with a layout, a label and a
    button. At library scale that is felt as lag while selecting -- which is how the tag
    zone came to follow only the current index in the first place, trading a real bug for
    a performance one.

    50 ms RATHER THAN A ZERO TIMER. A zero timer coalesces only within one turn of the
    event loop, and a drag spreads its signals across many; the delay is well under the
    threshold where a panel feels stale and comfortably above the interval those signals
    arrive at.
*/
    if (!keywordsDock || !keywordsDock->isVisible()) return;
    if (keywordsDockRefreshPending) return;

    keywordsDockRefreshPending = true;
    QTimer::singleShot(50, this, [this] {
        keywordsDockRefreshPending = false;
        refreshKeywordsDock();
    });
}

void MW::refreshKeywordsDock()
{
/*
    Repaint the dock from the current selection: the tags above and the applied
    (dull-yellow) keywords in the tree.

    GUARDED ON VISIBILITY. The dock ships off, and walking a vocabulary on every arrow key
    for a panel nobody has open is work for nothing.

    THE TAGS AND THE YELLOW ANSWER DIFFERENT QUESTIONS and are fed differently. The tags
    describe the SELECTION (with a count per keyword, so "on some" can be marked); the
    yellow describes the CURRENT image alone, because it is a yes/no mark and there is
    no honest way to draw "sort of".
*/
    if (!keywordsDock || !keywordsDock->isVisible()) return;
    if (!keywordVocab || !keywordTags || !dm || !sel) return;

    keywordTags->setSelection(keywordsInSelection(),
                               RowSelection::Count(dm->selectionModel));
    updateKeywordListButtons();

    const int dmRow = dm->currentSfRow >= 0
        ? dm->modelRowFromProxyRow(dm->currentSfRow) : -1;
    if (dmRow >= 0) {
        keywordVocab->setAppliedPaths(keywordEffectivePaths(
            dm->index(dmRow, G::KeywordsColumn).data().toStringList(),
            dm->index(dmRow, G::KeywordPathsColumn).data().toStringList()));
    }
    requestKeywordSuggestions();
}

void MW::updateKeywordListButtons()
{
/*
    Tag needs keywords selected in the list AND images to put them on; Filter needs
    only the keywords. A greyed button says why in its tooltip, so the state can be read
    from the panel rather than learned from a click that does nothing.
*/
    if (!keywordTree || !keywordTagBtn || !keywordFilterBtn) return;
    const int nKeys = keywordTree->isEnabled() ? keywordTree->selectedPaths().size() : 0;
    const int nImages = (dm && dm->selectionModel)
        ? RowSelection::Count(dm->selectionModel) : 0;
    const QString kw = nKeys == 1 ? "keyword" : "keywords";

    if (!keywordTree->isEnabled()) {
        const QString why = "The keyword list is unavailable (see the reason above it).";
        keywordTagBtn->setEnabled(false);
        keywordTagBtn->setToolTip(why);
        keywordFilterBtn->setEnabled(false);
        keywordFilterBtn->setToolTip(why);
        return;
    }

    keywordTagBtn->setEnabled(nKeys > 0 && nImages > 0);
    keywordTagBtn->setToolTip(
        nKeys == 0 ? "Select a keyword in the list to tag the selected images with it."
        : nImages == 0 ? "Select the images to tag first."
        : QString("Add the selected %1 to the %2 selected image%3.")
              .arg(kw).arg(nImages).arg(nImages == 1 ? "" : "s"));

    keywordFilterBtn->setEnabled(nKeys > 0);
    keywordFilterBtn->setToolTip(
        nKeys == 0 ? "Select a keyword in the list to filter on it."
        : QString("Clear every filter and show only the images carrying the "
                  "selected %1.").arg(kw));
}

void MW::refreshFilterVocabMarking()
{
/*
    Push the authored vocabulary into the Filters panel, so the keywords that match no
    node in it can be drawn as unfiled.

    A VALUE, NOT A POINTER, and the reason is in Filters::setVocabPaths: the vocabulary is
    loaded lazily and rebuilt wholesale by an import, so a Filters that held a
    KeywordVocab * would be reaching into something that may be empty or may have just
    been replaced. Here MW -- which owns both -- says what the vocabulary currently is.

    THE VOCABULARY IS LOADED EVEN WITH THE DOCK SHUT. The Filters panel is the place this
    marking appears and it has nothing to do with whether the Keywords dock is open;
    ensureKeywordVocabLoaded is a few thousand rows out of SQLite, not a reason to make
    the marking depend on a panel being visible.
*/
    if (G::isLogger) G::log("MW::refreshFilterVocabMarking");
    if (!filters || !keywordVocab) return;

    /*  RE-ENTRANT, because this is connected to the model's own signals and loading the
        vocabulary below emits modelReset straight back into here. The nested call would
        find it populated and do the real work twice rather than loop forever, but there
        is no reason to walk a few thousand nodes twice for one load. */
    static bool inProgress = false;
    if (inProgress) return;
    inProgress = true;
    struct Done { bool &f; ~Done() { f = false; } } done{inProgress};

    /*  LOADED ONLY IF EMPTY, not through ensureKeywordVocabLoaded, which also refreshes
        the COUNTS -- a catalog query per node. This runs after every filter build, which
        means after every folder load, and the counts are the dock's business rather than
        the marking's. */
    if (keywordVocab->rowCount(QModelIndex()) == 0) {
        if (!Catalog::instance().isAvailable()) return;
        keywordVocab->reload();
    }

    /*  The same recursive walk MW::tidyKeywords uses. There is no allPaths() on the
        model, and adding one would be a second way to enumerate the vocabulary. */
    QHash<QString, QString> vocabByFold;     // the same walk, for the suggester
    QSet<QString> pathsFold;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int i = 0; i < keywordVocab->rowCount(parent); ++i) {
            const QModelIndex idx = keywordVocab->index(i, 0, parent);
            const QString p = idx.data(KeywordVocab::PathRole).toString();
            if (!p.isEmpty()) {
                pathsFold.insert(keywordFold(p));
                vocabByFold.insert(keywordFold(p), p);
            }
            walk(idx);
        }
    };
    walk(QModelIndex());

    filters->setVocabPaths(pathsFold);

    /*  The session suggestions are drawn from the keyword list too, and this is the one
        place every vocabulary change already reaches. */
    if (keywordSuggester) {
        QMetaObject::invokeMethod(keywordSuggester, [s = keywordSuggester, vocabByFold] {
            s->setVocab(vocabByFold);
        }, Qt::QueuedConnection);
        requestKeywordSuggestions(true);
    }
}

void MW::requestKeywordSuggestions(bool force)
{
/*
    Suggestions for the CURRENT image -- the one the dull-yellow marks in the Keyword
    list describe -- and added, on a click, to the whole selection like every other add
    in the panel.

    ONLY WHEN THE CURRENT IMAGE CHANGED, unless forced: refreshKeywordsDock runs on every
    selection signal, and arrowing within a selection must not re-ask for an image whose
    suggestions are already on screen. Cleared at once on a change, so the previous
    image's chips are never there to be clicked.
*/
    if (!keywordSuggester || !keywordTags || !dm) return;
    if (!keywordsDock || !keywordsDock->isVisible()) return;
    const int dmRow = dm->currentSfRow >= 0
        ? dm->modelRowFromProxyRow(dm->currentSfRow) : -1;
    QString path = dmRow >= 0
        ? dm->index(dmRow, G::PathColumn).data(G::KeyRole).toString() : QString();
    /*  A version shares its master's FILE, and with it the keywords and the picture. */
    if (VersionKey::isVersion(path)) path = VersionKey::sourceOf(path);
    const QStringList carried = dmRow >= 0 ? keywordEffectivePaths(
        dm->index(dmRow, G::KeywordsColumn).data().toStringList(),
        dm->index(dmRow, G::KeywordPathsColumn).data().toStringList()) : QStringList();
    /*  ...or its keywords changed: a keyword just added from the tag zone must not stay
        suggested. */
    if (!force && path == keywordSuggestPath && carried == keywordSuggestCarried) return;
    keywordSuggestPath = path;
    keywordSuggestCarried = carried;
    keywordTags->setSuggestions({}, path.isEmpty() ? QString() : tr("Looking..."));
    if (path.isEmpty()) return;

    const QSet<QString> dismissedFold =
        KeywordAuditStore::dismissedFor(cachePathKey(path), "suggested");
    keywordSuggestGeneration = keywordSuggester->nextGeneration();
    const int gen = keywordSuggestGeneration;
    QMetaObject::invokeMethod(keywordSuggester,
                              [s = keywordSuggester, gen, path, carried, dismissedFold] {
        s->request(gen, path, carried, dismissedFold);
    }, Qt::QueuedConnection);
}

void MW::verifyKeywordMoveCounts(const QList<KeywordMove> &moves)
{
/*
    AFTER A MOVE, DO THE PANEL AND THE DOCK AGREE ABOUT EACH KEYWORD?

    They are counted from different stores and that is the whole point of asking. The
    Filters item's "All" column is the DATAMODEL's count, computed by BuildFilters from
    G::KeywordsAllColumn; the Keywords dock's count comes from the CATALOG's
    image_keyword links. A drop that succeeded everywhere except one of them is the
    failure this exists to catch, and it was reported exactly that way -- the dock said
    one image and the panel said four.

    TWO CHEAP LOOKUPS, NOT A WALK OF THE MODEL. The first version of this counted the
    datamodel itself, row by row, converting a QStringList per row -- 41,000 of them, per
    moved keyword, on the GUI thread, and the user felt it as several seconds of a panel
    that had apparently finished. It was also asking a tautology: the Filters item IS the
    datamodel's count, so comparing the two could only ever agree. The number worth
    comparing it against is the catalog's, which is one indexed query.

    CATALOG SCOPE ONLY. In Folders scope the two SHOULD differ -- the catalog counts the
    whole library while the datamodel holds one folder -- so asserting there would report
    a disagreement on every move and teach the user to ignore it.
*/
    if (!dm || !filters) return;
    if (G::scope != G::Scope::Catalog) return;

    Catalog &cat = Catalog::instance();
    if (!cat.isAvailable()) return;

    for (const KeywordMove &m : moves) {
        const int inFilters = filters->keywordItemCount(m.to, /*filtered*/ false);
        if (inFilters < 0) continue;            // no item: nothing was claimed
        const int inCatalog = cat.imagesUnderKeyword(m.to);
        if (inFilters == inCatalog) continue;

        /* The keyword names go to the console only: the issue log reaches a report
           that can be public (see REPORT PRIVACY in Log/issue.cpp). */
        qWarning().noquote()
            << QString("Keyword count mismatch for \"%1\": Filters (datamodel) %2, "
                       "catalog %3 (%4 images filed from \"%5\")")
                   .arg(m.to).arg(inFilters).arg(inCatalog).arg(m.images).arg(m.from);
        G::issue("Warning",
                 QString("Keyword count mismatch after a move: Filters (datamodel) %1, "
                         "catalog %2 (%3 images filed)")
                     .arg(inFilters).arg(inCatalog).arg(m.images),
                 "MW::verifyKeywordMoveCounts");
    }
}

int MW::applyKeywordMoves(const QString &targetNodePath, const QStringList &imagePaths)
{
/*
    File the CHECKED keywords into the vocabulary node the images were dropped on.

    ONE PASS PER CHECKED KEYWORD, WHICH IS THE WHOLE SHAPE OF THIS FUNCTION. Several
    checked keywords are OR-ed by the filter, so the images that were dragged are a mixed
    bag: one carries only "Bunny", the next only "Vole". applyKeywordsToSelection applies
    one add list and one remove list to every row it is given, so a single call would tag
    every dropped image with every target -- giving the Bunny picture an "Animal|Vole" it
    was never near. So each keyword gets its own pass over its own subset.

    THE REBUILD IS HOISTED OUT OF THAT LOOP. It deletes and recreates the entire keyword
    tree, and filing five keywords is one user action, not five.

    NOTHING IS CREATED BEFORE THE USER AGREES. The targets are resolved first -- which
    only computes paths -- then shown, and the vocabulary nodes are inserted afterwards.
    Cancelling leaves the keyword list exactly as it was, not merely the files. Winnow
    does not change the keyword list on its own; a drop onto a branch is the user asking
    for a child, and this is where they are asked to mean it.
*/
    if (G::isLogger) G::log("MW::applyKeywordMoves");
    if (!dm || !sel || !filters) return 0;

    /*  The counts are refreshed at the END of this function, after the move has changed
        them. Asking for them here as well was a second whole-vocabulary query per drop. */
    ensureKeywordVocabLoaded(/*withCounts*/ false);
    if (!keywordVocab) return 0;

    const QModelIndex targetIdx = keywordVocab->indexForPath(targetNodePath);
    if (!targetIdx.isValid()) return 0;

    /*  The target's existing children, so keywordDropTarget can merge into one rather
        than making a second node with the same name. Read once for all the keywords. */
    QStringList childLeaves;
    for (int i = 0; i < keywordVocab->rowCount(targetIdx); ++i) {
        const QString p = keywordVocab->index(i, 0, targetIdx)
                              .data(KeywordVocab::PathRole).toString();
        if (!p.isEmpty()) childLeaves << keywordLeafOf(p);
    }

    /*  THE DROPPED IMAGES AS ROWS, WITH WHAT EACH ONE CARRIES, resolved once. A path with
        no row is an image the datamodel has not loaded -- in Folders scope that is every
        other folder in the library -- and it is silently unreachable, which is what the
        dialog's scope paragraph exists to say out loud. */
    QList<int> rows;
    QList<QStringList> haveByRow;
    for (const QString &p : imagePaths) {
        const int dmRow = dm->rowFromKey(p);
        if (dmRow < 0) continue;
        rows << dmRow;
        haveByRow << keywordEffectivePaths(
            dm->index(dmRow, G::KeywordsColumn).data().toStringList(),
            dm->index(dmRow, G::KeywordPathsColumn).data().toStringList());
    }
    if (rows.isEmpty()) {
        G::popup->showPopup("None of those images are loaded, so there is nothing to "
                            "file. Open the folder they are in, or click Library at "
                            "the top left of the window.", 3000);
        return 0;
    }

    QList<KeywordMove> moves;
    QStringList skipped;
    QSet<QString> targetsSeen;

    for (const QString &checked : filters->checkedKeywordPaths()) {
        const QString to = keywordDropTarget(checked, targetNodePath, childLeaves);
        if (to.isEmpty()) {
            skipped << QString("%1 (already filed there)").arg(checked);
            continue;
        }

        /*  How many of the DROPPED images carry it. Descendants count: filing "Trip"
            takes "Trip|Kenya" with it, exactly as a remove does. */
        const QString checkedFold = keywordFold(checked);
        int n = 0;
        for (const QStringList &have : haveByRow) {
            for (const QString &p : have) {
                if (!keywordIsDescendant(keywordFold(p), checkedFold)) continue;
                ++n;
                break;
            }
        }
        if (n == 0) {
            skipped << QString("%1 (none of these images carry it)").arg(checked);
            continue;
        }

        KeywordMove m;
        m.from = checked;
        m.to = to;
        m.images = n;
        /*  targetsSeen, not just the model, because two checked keywords can resolve to
            the SAME new path -- "BC" from two branches both filed under Location -- and
            only the first of them creates it. Saying "(new)" twice would promise the user
            two nodes and deliver one. */
        m.createsNode = !keywordVocab->indexForPath(to).isValid()
                        && !targetsSeen.contains(keywordFold(to));
        targetsSeen.insert(keywordFold(to));
        moves << m;
    }

    if (moves.isEmpty()) {
        G::popup->showPopup(skipped.isEmpty()
            ? QString("There is nothing to file.")
            : QString("Nothing to file: %1.").arg(skipped.join("; ")), 4000);
        return 0;
    }

    const bool folderScope = G::scope != G::Scope::Catalog;
    const QString folderName = dm->rowCount() > 0
        ? dm->index(0, G::FolderNameColumn).data().toString() : QString();

    KeywordDropDlg dlg(targetNodePath, moves, skipped, folderScope, folderName, this);
    if (dlg.exec() != QDialog::Accepted) return 0;

    /*  THE CLOCK STARTS WHERE THE USER'S WAIT STARTS -- at Apply, not at the drop, since
        everything above is resolving paths and asking. See MovePhases. */
    movePhases.start();

    /*  NOW the vocabulary changes. insertChild writes the row and the tree together, and
        the parent always exists: a resolved target is either the drop node itself, one of
        its children, or a new child of it. */
    for (const KeywordMove &m : moves) {
        if (keywordVocab->indexForPath(m.to).isValid()) continue;
        const QModelIndex parent = keywordVocab->indexForPath(keywordParentPath(m.to));
        if (!parent.isValid()) continue;
        keywordVocab->insertChild(parent, keywordLeafOf(m.to));
    }
    movePhases.mark("vocab inserts");

    /*  Where the user was, restored at the end: a drop must not silently move them. Same
        contract as applyKeywordToPaths, which is why it is spelled the same way. */
    const QModelIndexList wasSelected = RowSelection::Rows(dm->selectionModel);
    const QModelIndex wasCurrent = dm->sf->index(dm->currentSfRow, 0);

    const QString src = "MW::applyKeywordMoves";
    int filed = 0;

    /*  THE PROXY IS SUSPENDED FOR THE WHOLE LOOP, and this is not the usual "suspend
        around a rebuild". A keyword filter is ACTIVE by definition here -- the checked
        keywords are what made this a move -- so removing one from an image is removing
        the very thing keeping its row in the filtered set. Left live, a row would drop
        out of the proxy the instant its first keyword was filed, and the next keyword's
        pass would find mapFromSource invalid and silently skip an image the confirmation
        dialog had already counted. filterChange, at the end of rebuildKeywordFilters,
        lifts it. */
    dm->sf->suspend(true, src);

    /*  A BUSY POPUP FOR THE WHOLE OPERATION, PAINTED WITHOUT PUMPING THE APPLICATION.
        This is a synchronous rewrite of every affected sidecar followed by a synchronous
        rebuild of the entire keyword tree; on a real library that is minutes of a frozen
        window, which is indistinguishable from a hang and was reported as one for the
        tidy dialog. msDuration 0 means it stays until reset.

        showPopupNow RATHER THAN showPopup + processEvents, which is what this was and
        what made the feedback cost more than the work. The pump was needed because
        showPopup defers through a zero timer, and it repainted the WHOLE main window to
        deliver it: 923 ms across the three pumps in this function, against 4 ms of actual
        sidecar writing, measured. See Popup::showPopupNow.

        DROPPING THE PUMP ALSO REMOVES A RE-ENTRANCY HAZARD the old comment here was
        managing rather than avoiding: it excluded user input because the model, the
        filters and the catalog are all mid-rewrite and a click that started a folder
        change would reenter everything this walks. Nothing is delivered now, so there is
        nothing to exclude. */
    G::popup->setProgressVisible(true);
    G::popup->showPopupNow("Busy updating the image file keywords and refreshing this "
                           "filter", 0);
    movePhases.mark("popup");

    /*  One Edit > Undo step for the whole drop, however many passes it takes. The new
        vocabulary nodes are not part of it: undo restores the images' keywords. */
    std::optional<UndoMacro> undoStep;
    undoStep.emplace(undoManager, undoStepText("File Keywords", int(rows.size())));
    for (const KeywordMove &m : moves) {
        const QString fromFold = keywordFold(m.from);

        QList<int> toSelect;
        for (int i = 0; i < rows.size(); ++i) {
            bool carries = false;
            for (const QString &p : haveByRow.at(i)) {
                if (!keywordIsDescendant(keywordFold(p), fromFold)) continue;
                carries = true;
                break;
            }
            if (!carries) continue;
            const QModelIndex sfIdx = dm->sf->mapFromSource(dm->index(rows.at(i), 0));
            if (sfIdx.isValid()) toSelect.append(sfIdx.row());
        }
        if (toSelect.isEmpty()) continue;

        RowSelection::Select(dm->selectionModel, toSelect,
                             QItemSelectionModel::ClearAndSelect);
        applyKeywordsToSelection({m.to}, {m.from}, /*rebuildFilters*/ false);
        filed += m.images;
    }
    undoStep.reset();                   // closes the Edit > Undo step
    movePhases.mark("write loop");

    /*  THE BAR GOES BEFORE THE PHASE MESSAGES. What follows is a rebuild and four
        queries, none of which counts images, and a bar still sitting at 100% under a
        message about something else is a worse answer than no bar. */
    G::popup->setProgressVisible(false);

    QList<int> restore;
    for (const QModelIndex &idx : wasSelected) restore.append(idx.row());
    if (!restore.isEmpty()) {
        RowSelection::Select(dm->selectionModel, restore,
                             QItemSelectionModel::ClearAndSelect);
        if (wasCurrent.isValid())
            dm->selectionModel->setCurrentIndex(wasCurrent,
                                                QItemSelectionModel::NoUpdate);
    }
    movePhases.mark("restore selection");

    /*  THE PHASES AFTER THE WRITING ARE NOT FREE AND THE POPUP SAYS WHICH ONE IS RUNNING.
        Rebuilding the keyword tree and re-counting the vocabulary are seconds on a real
        library, and a popup still reading "updating the image file keywords" while they
        run describes work that finished a while ago. showPopupNow is what puts each one
        on the screen -- a message set and not painted is a message nobody sees. */
    auto phase = [](const QString &text) {
        G::popup->showPopupNow(text, 0);
    };

    phase("Rebuilding the keyword filters");
    movePhases.mark("pump");

    /*  ONE rebuild for the whole drop, then the counts and the marking. removeUnusedRoots
        must come AFTER refreshCounts, which is the condition it tests: a root is only
        deleted when it is depth 1, childless, and now carries nothing. A keyword only
        partly filed -- because the other images live in a folder this scope cannot reach
        -- still has a count, and correctly survives. */
    rebuildKeywordFilters(src);

    phase("Updating the keyword list counts");
    movePhases.mark("pump");

    Catalog &cat = Catalog::instance();

    /*  THE QUEUE IS DRAINED UNDER ITS OWN NAME. MW::updateCatalogForRow posts ONE
        pooled commit per written image, and pruneUnusedKeywords below must see them all.
        Without this the wait would be charged to whichever query happened to be first,
        and would read as "pruneUnusedKeywords took four minutes". waitQueuedCommits, not
        a cheap query under the catalog mutex: a commit the pool has not started yet is
        not waiting on that mutex, so the query could run ahead of it. */
    if (cat.isAvailable()) cat.waitQueuedCommits();
    movePhases.mark("catalog queue drain");

    if (cat.isAvailable()) cat.pruneUnusedKeywords();
    movePhases.mark("pruneUnusedKeywords");

    keywordVocab->refreshCounts();
    movePhases.mark("refreshCounts");

    QStringList movedFrom;
    for (const KeywordMove &m : moves) movedFrom << m.from;
    keywordVocab->removeUnusedRoots(movedFrom);
    movePhases.mark("removeUnusedRoots");

    /*  THE FILTERS ARE REFRESHED, NOT REPOINTED, AND NOT CLEARED. Winnow does not touch
        the checks at all here, and that is the whole of it: rebuildKeywordFilters has
        already remade the keyword tree, and Filters::updateKeywordItems carries check
        state across that rebuild keyed on the PATH. So a keyword moved in full loses its
        item and its tick with it, and a keyword moved in part keeps both and goes on
        showing what is left to file -- which is exactly what a user in the middle of
        tidying wants to see next.

        AN EARLIER VERSION TICKED THE TARGET, on the reasoning that the same photographs
        should stay in front of the user. That only holds when the target had no images of
        its own; when it had, the panel answered a question nobody asked -- one image was
        moved into Location|New Zealand|Castlepoint and the view came back showing FOUR,
        the three that had been filed there all along included.

        CLEARING THE FILTERS WOULD BE WRONG TOO, and for a better reason: the keyword is
        rarely the only thing checked. A rating, a year, another keyword are all still
        valid and still the user's, and one item disappearing is no reason to discard the
        rest. Only the item that moved should go, and the rebuild is what removes it.
*/

    refreshFilterVocabMarking();
    movePhases.mark("vocabMarking");

    refreshKeywordsDock();
    movePhases.mark("keywordsDock");

    /*  DIAGNOSTIC SESSIONS ONLY -- one indexed catalog query per moved keyword, 111 ms
        on the author's library, on every drop. It was written to catch the Filters-vs-dock
        disagreement, and that is now prevented at the writer rather than detected here:
        Catalog::writeKeywordsLocked derives the links from the text the same commit
        stores, pinned by tst_catalog::linksFollowTheTextEvenWhenTheExpansionDisagrees. So
        this is a second opinion worth having when a count looks wrong and worth nothing
        the rest of the time. Either switch turns it on -- --perfprobe, or verbose issues
        from the Help menu -- so it is reachable without a rebuild. */
    if (G::isPerfProbe || G::isVerboseIssues) verifyKeywordMoveCounts(moves);
    movePhases.mark("verifyCounts");

    /*  RESET LAST, AFTER EVERY PHASE. The popup used to close here and leave the counts,
        the marking and the verification running behind a window that looked finished --
        which is exactly the interval the user reported as "the count took several
        seconds". Feedback has to outlast the work, not the writing. */
    G::popup->reset();
    movePhases.mark("popup reset");

    const qint64 moveMs =
        movePhases.report(QString("%1 image%2 into %3")
                              .arg(filed).arg(filed == 1 ? "" : "s").arg(targetNodePath));
    if (G::isPerfProbe || moveMs >= 1000)
        qDebug().noquote() << "[PERF] KWMOVE writes:" << writePhases.line();

    if (G::isLogger)
        G::log("MW::applyKeywordMoves", QString("filed %1 images into %2")
                                            .arg(filed).arg(targetNodePath));
    return filed;
}

void MW::mergeUnfiledKeyword(const QString &unfiledPath)
{
/*
    MERGE AN UNFILED KEYWORD BRANCH INTO THE KEYWORD LIST, from the Filters panel.

    THE GAP THIS FILLS. A keyword the catalog holds and the vocabulary does not is drawn
    unfiled in Filters, and until now neither route to fixing it could move a BRANCH.
    Dragging its photographs onto a node (applyKeywordMoves) carries only the dropped
    keyword's LEAF, so "New Zealand|North Island|Wellington" arrives as "Wellington" and
    two levels of the user's own structure are gone -- keywordDropTarget says as much.
    KeywordVocab::reparentMerging keeps tails at any depth, and needs a vocabulary node on
    BOTH sides, which is precisely what an unfiled branch does not have. So the operation
    the user actually wants had no gesture at all.

    IT IS A RETAG, NOT A VOCABULARY MOVE, and that is what makes the tails survive.
    Nothing is dragged: the whole thing is MW::retagKeywordPath rewriting a PREFIX --
    newPath + p.mid(oldPath.size()) -- over every image the catalog says carries the old
    path or anything beneath it. Depth is irrelevant to a prefix rewrite, and the images
    need not be loaded, which is the other thing the drag could not do.

    THE KEYWORD LIST GAINS THE TAILS, OR THE PROBLEM HAS ONLY MOVED. After the rewrite
    those photographs carry Location|New Zealand|Castlepoint; if the list has no
    Castlepoint under Location|New Zealand, Filters marks the result unfiled again and the
    user has swapped one red branch for another. So every observed tail is rebuilt under
    the chosen parent -- and only the ones that are missing, since insertPaths skips what
    is already there.

    NOTHING IS CREATED BEFORE THE USER AGREES, the same contract applyKeywordMoves keeps:
    the targets and the nodes each would add are COMPUTED, shown, and only then inserted.
    Cancelling leaves the keyword list exactly as it was, not merely the photographs.
*/
    /*  ONE Edit > Undo step: the nodes insertPaths adds and the retag's files. */
    UndoMacro undoStep(undoManager, tr("Merge Keyword"));
    if (G::isLogger) G::log("MW::mergeUnfiledKeyword", unfiledPath);
    if (unfiledPath.isEmpty() || !filters) return;

    /*  WITH THE COUNTS, unlike applyKeywordMoves. There the counts are recomputed at the
        end and refreshing them on entry was waste; here they are an INPUT -- when two
        branches share a name, how many photographs each already holds is usually the
        whole basis for choosing between them, and a stale number would decide it wrong. */
    ensureKeywordVocabLoaded();
    if (!keywordVocab) return;

    Catalog &cat = Catalog::instance();
    if (!cat.isAvailable()) {
        G::popup->showPopup("The catalog is not available.", 2000);
        return;
    }

    const QString oldFold = keywordFold(unfiledPath);
    const QString leafFold = keywordFold(keywordLeafOf(unfiledPath));

    /*  EVERY VOCABULARY BRANCH OF THAT NAME. The leaf is what identifies a candidate --
        the same rule keywordDropTarget applies when a drop target's own leaf IS the
        keyword -- because the parents are exactly what the user is choosing between. */
    QList<KeywordMergeTarget> targets;
    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int i = 0; i < keywordVocab->rowCount(parent); ++i) {
            const QModelIndex idx = keywordVocab->index(i, 0, parent);
            const QString p = idx.data(KeywordVocab::PathRole).toString();
            if (!p.isEmpty() && keywordFold(keywordLeafOf(p)) == leafFold
                && keywordFold(p) != oldFold) {
                KeywordMergeTarget t;
                t.path = p;
                t.images = idx.data(KeywordVocab::CountRole).toInt();
                targets << t;
            }
            walk(idx);
        }
    };
    walk(QModelIndex());

    if (targets.isEmpty()) {
        /*  The panel disables the action in this case, so arriving here means the
            vocabulary changed between the menu opening and the click. Say the same thing
            the disabled item says rather than nothing. */
        G::popup->showPopup(QString("Your keyword list has no branch called \"%1\". Add "
                                    "one in the Keywords dock first.")
                                .arg(keywordLeafOf(unfiledPath)), 4000);
        return;
    }

    /*  WHAT IS MOVING, from the CATALOG rather than from the Filters tree. The panel
        shows what the current scope holds; the rewrite reaches the whole library, and the
        node list offered has to describe the same set the operation will touch. Every
        indexed path at or beneath the unfiled one, ancestors included -- they are
        ordinary rows in the keyword table (see keywordPrefixExpand). */
    QStringList observed;
    for (const CatalogKeyword &k : cat.keywords()) {
        if (k.path.isEmpty()) continue;
        /*  CARRIED BY SOMETHING, or it is not a branch of this library. keyword rows
            outlive the images that made them until a prune runs, and building the keyword
            list from stale ones would file names nothing carries -- the opposite of what
            this operation is for. */
        if (k.count <= 0) continue;
        if (keywordIsDescendant(keywordFold(k.path), oldFold)) observed << k.path;
    }
    if (observed.isEmpty()) observed << unfiledPath;

    /*  WHAT EACH CHOICE WOULD ADD TO THE LIST. Computed per target, because the answer
        differs per target: a destination that already has Castlepoint under it adds one
        node fewer than one that does not. */
    for (KeywordMergeTarget &t : targets) {
        QStringList moved;
        for (const QString &p : std::as_const(observed))
            moved << t.path + p.mid(unfiledPath.size());
        for (const QString &p : keywordPrefixExpand(moved))
            if (!keywordVocab->indexForPath(p).isValid()) t.createsNodes << p;
        /*  THE REST OF THE BRANCH, so the dialog's numbers add up to the one in its
            heading. createsNodes is a subset of moved -- the expansion only adds
            ancestors of the target, which exist by definition -- so the difference is
            exactly what this destination already holds. */
        t.alreadyThere = observed.size() - t.createsNodes.size();
    }

    const QString folder = dm && dm->rowCount() > 0
        ? dm->index(0, G::FolderNameColumn).data().toString() : QString();
    const int catalogCount = cat.imagesUnderKeyword(unfiledPath);
    const int folderCount = folder.isEmpty() ? 0
                                             : cat.imagesUnderKeyword(unfiledPath, folder);
    if (catalogCount == 0) {
        G::popup->showPopup("No images carry that keyword any more.", 3000);
        return;
    }

    KeywordMergeDlg dlg(unfiledPath, observed.size(), targets, folderCount, catalogCount,
                        G::scope != G::Scope::Catalog, folder, this);
    if (dlg.exec() != QDialog::Accepted) return;

    const QString chosen = dlg.target();
    if (chosen.isEmpty()) return;

    /*  NOW the keyword list changes -- one reset and one transaction for the whole
        branch, which is what insertPaths exists for: a node at a time would reset the
        model dozens of times and rebuild the Filters marking after each. */
    for (const KeywordMergeTarget &t : std::as_const(targets)) {
        if (t.path != chosen) continue;
        if (!t.createsNodes.isEmpty()) keywordVocab->insertPaths(t.createsNodes);
        break;
    }

    /*  And the photographs. retagKeywordPath owns the popup, the progress and the
        rebuild; it is the same call a rename or a re-parent makes, which is the point --
        one definition of "rewrite this prefix everywhere". */
    retagKeywordPath(unfiledPath, chosen,
                     dlg.choice() == KeywordMergeDlg::ThisFolder ? folder : QString());

    refreshKeywordsDock();
}

void MW::applyKeywordToPaths(const QString &keywordPath, const QStringList &imagePaths)
{
/*
    Images were dropped onto a keyword in the tree. Tag exactly those, which are NOT
    necessarily the selection -- dragging a thumbnail that is not selected must tag the
    one that was dragged, not whatever happened to be highlighted.

    IMPLEMENTED BY SELECTING THEM, which looks indirect and is deliberate. The whole
    edit path -- sidecar write, raw+jpg mirroring, model update, catalog update, filter
    rebuild -- lives in applyKeywordsToSelection, and a second implementation of it that
    took a path list would be a second place for the raw+jpg pairing and the ordering rule
    to be got wrong. The selection is restored afterwards so the drop does not silently
    move the user somewhere else.
*/
    if (G::isLogger) G::log("MW::applyKeywordToPaths");
    if (keywordPath.isEmpty() || imagePaths.isEmpty()) return;
    if (!dm || !sel) return;

    /*  THE CHECKED KEYWORDS TURN THIS DROP INTO A MOVE. With nothing checked in
        Filters|Keywords this stays what it has always been -- drag pictures onto a
        keyword to tag them. With one or more checked, the drop is the user saying "these
        keywords belong there", and the checked keyword is what makes that sayable: it
        names the keyword to REMOVE, which the images alone never could. An image can
        carry several strays, and nothing in a bag of thumbnails says which of them the
        drop was about. */
    if (filters != nullptr && !filters->checkedKeywordPaths().isEmpty()) {
        applyKeywordMoves(keywordPath, imagePaths);
        return;
    }

    const QModelIndexList wasSelected = RowSelection::Rows(dm->selectionModel);
    const QModelIndex wasCurrent = dm->sf->index(dm->currentSfRow, 0);

    QList<int> toSelect;
    for (const QString &p : imagePaths) {
        const int dmRow = dm->rowFromKey(p);
        if (dmRow < 0) continue;                    // dropped from outside this folder
        const QModelIndex sfIdx = dm->sf->mapFromSource(dm->index(dmRow, 0));
        if (sfIdx.isValid()) toSelect.append(sfIdx.row());
    }
    if (toSelect.isEmpty()) return;

    RowSelection::Select(dm->selectionModel, toSelect,
                         QItemSelectionModel::ClearAndSelect);
    applyKeywordsToSelection({keywordPath}, {});

    // put the user back where they were
    QList<int> restore;
    for (const QModelIndex &idx : wasSelected) restore.append(idx.row());
    if (!restore.isEmpty()) {
        RowSelection::Select(dm->selectionModel, restore,
                             QItemSelectionModel::ClearAndSelect);
        if (wasCurrent.isValid())
            dm->selectionModel->setCurrentIndex(wasCurrent,
                                                QItemSelectionModel::NoUpdate);
    }
    refreshKeywordsDock();
}

void MW::auditKeywords()
{
/*
    AUDIT KEYWORDS. Opens (or raises) the review; the audit itself runs only when the
    user presses Run, on KeywordAuditJob's thread. See Dialogs/keywordauditdlg.h.

    THE DIALOG IS KEPT, not recreated, so closing it to look at an image and opening it
    again from the menu returns to the same findings and decisions.

    WHY IT CANNOT RUN is said in the dialog, greyed, rather than in a popup after the
    click: no inference runtime in this build, or no catalog. A missing MODEL is not a
    reason -- Run offers to download it (ModelStore::ensure), as Select Subject does.
*/
    if (G::isLogger) G::log("MW::auditKeywords");

    if (!keywordAuditDlg) {
        keywordAuditDlg = new KeywordAuditDlg(this);

        connect(keywordAuditDlg, &KeywordAuditDlg::runRequested, this, [this] {
            if (keywordAuditJob && keywordAuditJob->isRunning()) return;
            if (!ModelStore::ensure({ModelStore::Model::SigLipImage}, keywordAuditDlg))
                return;
            const QHash<QString, QString> vocab = KeywordAuditStore::vocabulary();
            if (vocab.isEmpty()) {
                keywordAuditDlg->setProgress(tr("Your keyword list is empty. Audit "
                                                "Keywords learns each keyword in the "
                                                "Keywords panel from the images that "
                                                "carry it."), 0, 0);
                return;
            }
            const QSet<QString> dismissed = KeywordAuditStore::dismissed();
            const QList<QString> skipKeys = KeywordAuditStore::skipped().keys();
            const QSet<QString> skipped(skipKeys.begin(), skipKeys.end());

            /*  THE CURRENT FILTER, captured now: what is reported on is what was showing
                when Run was pressed, not whatever the filter becomes during a run. A
                version is its master's file. */
            QStringList scope;
            if (keywordAuditDlg->scopeToFilter() && dm) {
                QSet<QString> seen;
                for (int r = 0; r < dm->sf->rowCount(); ++r) {
                    QString p = dm->sf->index(r, 0).data(G::KeyRole).toString();
                    if (VersionKey::isVersion(p)) p = VersionKey::sourceOf(p);
                    if (!p.isEmpty() && !seen.contains(p)) { seen.insert(p); scope << p; }
                }
                if (scope.isEmpty()) {
                    keywordAuditDlg->setProgress(tr("The current filter shows no "
                                                    "images."), 0, 0);
                    return;
                }
            }

            if (!keywordAuditJob) {
                keywordAuditJob = new KeywordAuditJob;
                connect(keywordAuditJob, &KeywordAuditJob::progress, this,
                        [this](const QString &stage, int done, int total) {
                    if (keywordAuditDlg) keywordAuditDlg->setProgress(stage, done, total);
                });
                connect(keywordAuditJob, &KeywordAuditJob::finished, this,
                        [this](const KeywordAuditOutcome &o) {
                    if (!keywordAuditDlg) return;
                    keywordAuditDlg->setRunning(false);
                    keywordAuditDlg->setOutcome(o);
                });
                /*  The panel's suggestions are learned by this audit: reload the model,
                    then ask again for the image on screen (queued in that order on the
                    suggester's thread). */
                connect(keywordAuditJob, &KeywordAuditJob::modelSaved, this, [this] {
                    if (!keywordSuggester) return;
                    QMetaObject::invokeMethod(keywordSuggester, [s = keywordSuggester] {
                        s->reloadModel();
                    }, Qt::QueuedConnection);
                    requestKeywordSuggestions(true);
                });
            }
            keywordAuditDlg->setRunning(true);
            KeywordAuditJob *job = keywordAuditJob;
            QMetaObject::invokeMethod(job, [job, vocab, dismissed, skipped, scope] {
                job->run(vocab, dismissed, skipped, scope);
            }, Qt::QueuedConnection);
        });

        connect(keywordAuditDlg, &KeywordAuditDlg::stopRequested, this, [this] {
            if (keywordAuditJob) keywordAuditJob->stop();
        });

        connect(keywordAuditDlg, &KeywordAuditDlg::applyRequested, this,
                [this](const QVector<KeywordAuditDlg::Fix> &fixes) {
            int failed = 0;
            const int written = applyKeywordAuditFixes(fixes, failed);
            if (keywordAuditDlg) keywordAuditDlg->applied(written, failed);
        });

        /*  The image in its folder, selected: in place when that folder is what is
            loaded, otherwise by loading it. */
        connect(keywordAuditDlg, &KeywordAuditDlg::showImageRequested, this,
                [this](const QString &imagePath) {
            QString path = imagePath;                   // setCurrentPath takes a ref
            if (dm && dm->proxyIndexFromKey(path).isValid()) sel->setCurrentPath(path);
            else folderAndFileSelectionChange(path, "MW::auditKeywords");
        });
    }

    QString reason;
    if (!ImageEmbedder::IsSupportedBuild())
        reason = tr("Audit Keywords needs the AI model runtime (ONNX Runtime), which this "
                    "build of Winnow does not include.");
    else if (!Catalog::instance().isAvailable())
        reason = tr("Audit Keywords works on the catalog, which is not available.");
    keywordAuditDlg->setUnavailableReason(reason);
    if (dm) keywordAuditDlg->setFilterCount(dm->sf->rowCount(),
                                            dm->sf->rowCount() < dm->rowCount());

    keywordAuditDlg->show();
    keywordAuditDlg->raise();
    keywordAuditDlg->activateWindow();
}

int MW::applyKeywordAuditFixes(const QVector<KeywordAuditDlg::Fix> &fixes, int &failed)
{
/*
    Carry out what the user approved in the audit: per image, keywords to remove and
    keywords to add. The retag's shape exactly (MW::retagKeywordPath) -- driven from the
    CATALOG rows, because most audited images are not loaded; composed by
    composeKeywordWrite, written by writeKeywordsToSidecar (which respects
    G::modifySourceFiles), published by publishKeywordWrite -- so an image fixed here
    and one tagged from the dock end up with the same shape.

    GROUPED BY IMAGE, so an image with two decisions (a Replace and an Add) is written
    once. A REMOVE takes the exact path off and nothing else: the ancestors stay if the
    file lists them, and an image that loses its last Bird keeps "Fauna|Bird" only if
    something else implies it.

    PATHS COME FROM THE AUDIT'S OWN CATALOG ROWS, never from a view's row numbers, so
    there is no proxy mapping here to get wrong.
*/
    if (G::isLogger) G::log("MW::applyKeywordAuditFixes");
    failed = 0;
    if (!metadata || fixes.isEmpty()) return 0;
    Catalog &cat = Catalog::instance();
    if (!cat.isAvailable()) { failed = fixes.size(); return 0; }

    QStringList order;
    QHash<QString, QPair<QStringList, QStringList>> byPath;   // path -> (remove, add)
    for (const KeywordAuditDlg::Fix &f : fixes) {
        if (!byPath.contains(f.path)) order << f.path;
        auto &e = byPath[f.path];
        if (!f.remove.isEmpty()) e.first << f.remove;
        if (!f.add.isEmpty()) e.second << f.add;
    }
    const QHash<QString, CatalogRow> rows = cat.rowsForPaths(order);

    G::popup->setProgressVisible(true);
    G::popup->setProgressMax(order.size());
    G::popup->setProgress(0);

    int written = 0;
    beginKeywordRewrite();          // every file written below is one Edit > Undo step
    for (int i = 0; i < order.size(); ++i) {
        const QString &path = order.at(i);
        const auto it = rows.constFind(path);
        if (it == rows.cend()) { ++failed; continue; }
        const CatalogRow &r = it.value();

        QSet<QString> removeFold;
        for (const QString &k : byPath[path].first) removeFold.insert(keywordFold(k));
        QStringList next;
        QSet<QString> seen;
        for (const QString &p : keywordEffectivePaths(r.keywordsLiteral, r.keywordPaths)) {
            const QString fold = keywordFold(p);
            if (removeFold.contains(fold) || seen.contains(fold)) continue;
            seen.insert(fold);
            next << p;
        }
        for (const QString &k : byPath[path].second) {
            const QString fold = keywordFold(k);
            if (seen.contains(fold)) continue;
            seen.insert(fold);
            next << k;
        }
        next.sort(Qt::CaseInsensitive);

        QStringList subject, hierarchical;
        composeKeywordWrite(next, subject, hierarchical);
        if (rewriteKeywords(r, subject, hierarchical, /*publishAlways*/ false))
            ++written;
        else
            ++failed;

        G::popup->setProgress(i + 1);
        G::popup->pulse();
    }
    G::popup->setProgressVisible(false);
    endKeywordRewrite(tr("Fix Keywords"));

    if (keywordVocab) keywordVocab->refreshCounts();
    rebuildKeywordFilters("MW::applyKeywordAuditFixes");
    G::popup->showPopup(QString("Updated %1 image%2.")
                            .arg(written).arg(written == 1 ? "" : "s"), 3000);
    return written;
}
