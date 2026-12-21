#include "Views/keywordtree.h"
#include "Views/keywordspanelmenu.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif
#include "Utilities/msgbox.h"

#include "Datamodel/keywordvocab.h"
#include "Main/global.h"
#include "Metadata/keywordpaths.h"
#include "Utilities/inputdlg.h"
#include "Utilities/pinnedcolumns.h"
#include "Utilities/popup.h"
#include "Undo/undomanager.h"

#include <QAction>
#include <optional>
#include <QApplication>
#include <QTimer>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>

#include <functional>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTextDocument>

#include <algorithm>

/*
    See keywordtree.h for what this is and what it deliberately does not do.
*/

namespace {

/*  Draws an "on this image" keyword in dull yellow (G::appliedKeywordColor). A color
    rather than a mark before the name: a mark cost indent on every applied row and was
    easy to miss at a glance, where a colored name reads the way the red unfiled
    keywords in the tag zone and Filters do. */
class AppliedKeywordDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    /*  THE ROW A DRAG IS CURRENTLY OVER, painted in the same grey the Folders and
        Bookmarks trees use for the same thing (File/hoverdelegate.cpp -- backgroundShade
        + 20). Qt's own drop indicator is a one-pixel rule between rows, which answers the
        wrong question: dropping BETWEEN two keywords has no meaning, and what the user
        needs to know is which keyword they are about to file into. Winnow already
        answered that with a filled row everywhere else a drop lands on something, so this
        does not invent a second visual language for it.

        HERE RATHER THAN IN File/hoverdelegate.h, because this tree also colors the
        applied keywords and a view has one delegate. Sharing the color is what matters;
        sharing the class would cost the applied color. */
    void setDropRow(const QModelIndex &idx)
    {
        const QModelIndex row = idx.isValid()
            ? idx.sibling(idx.row(), KeywordVocab::NameColumn) : QModelIndex();
        dropRow = row;
    }

    /*  The Find matches, as folded paths, drawn BOLD. The search does not hide the
        rows that miss, so the hits need marking among them; bold rather than a fill,
        because the fills already mean "selected" and "drop here". */
    void setMatches(const QSet<QString> &folds) { matchFolds = folds; }

    /*  Measured bold where it is drawn bold, so the name column (KeywordTree::
        resizeColumns) is wide enough for a match and the scroll bar reaches its end. */
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override
    {
        if (!isMatch(index)) return QStyledItemDelegate::sizeHint(option, index);
        QStyleOptionViewItem opt = option;
        opt.font.setBold(true);
        return QStyledItemDelegate::sizeHint(opt, index);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);

        if (dropRow.isValid()
            && index.sibling(index.row(), KeywordVocab::NameColumn) == dropRow) {
            const int b = G::backgroundShade + 20;
            painter->fillRect(opt.rect, QColor(b, b, b));
        }

        /*  Through the OPTION's palette, which QStyledItemDelegate paints the text with.
            A palette set on the view would lose to the app stylesheet; this is per item,
            the same route Filters' setForeground takes for its unfiled red. */
        const bool applied = index.data(KeywordVocab::AppliedRole).toBool();
        if (applied && index.column() == KeywordVocab::NameColumn) {
            opt.palette.setColor(QPalette::Text, G::appliedKeywordColor);
            opt.palette.setColor(QPalette::HighlightedText, G::appliedKeywordColor);
        }
        if (isMatch(index)) opt.font.setBold(true);
        QStyledItemDelegate::paint(painter, opt, index);
    }

private:
    bool isMatch(const QModelIndex &index) const
    {
        return !matchFolds.isEmpty() && index.column() == KeywordVocab::NameColumn
            && matchFolds.contains(
                   keywordFold(index.data(KeywordVocab::PathRole).toString()));
    }

    QModelIndex dropRow;
    QSet<QString> matchFolds;
};

}   // namespace

KeywordTree::KeywordTree(KeywordVocab *vocab, QWidget *parent)
    : QTreeView(parent), vocab(vocab)
{
    setModel(vocab);
    setUniformRowHeights(true);
    /*  A double-click ASSIGNS the keyword rather than expanding the branch -- expanding
        is what the disclosure arrow is for, and the fast gesture should do the thing the
        panel is for. */
    setExpandsOnDoubleClick(false);
    /*  SEVERAL KEYWORDS AT ONCE (Shift / Cmd click). Tag, Filter, Return, double-click
        and drag act on every selected keyword; Rename, New keyword inside and Delete
        stay with the one row clicked. It was SingleSelection for a while because a Find
        step taken with Cmd held toggled rows -- revealPath now selects through the
        selection model with ClearAndSelect, so a step always replaces the selection. */
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    appliedDelegate = new AppliedKeywordDelegate(this);
    setItemDelegate(appliedDelegate);

    /*  The name column is sized by resizeColumns, never narrower than its widest shown
        row, so a long or deeply nested keyword gets a horizontal scroll bar rather than
        an elided name; the count column stays pinned at the right edge, as in Folders
        and Filters (Utilities/pinnedcolumns.h). */
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(KeywordVocab::NameColumn, QHeaderView::Fixed);
    header()->setSectionResizeMode(KeywordVocab::CountColumn,
                                   QHeaderView::ResizeToContents);
    header()->setVisible(false);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);

    /*  Qt::ActionsContextMenu would make contextMenuEvent NEVER fire -- a trap this
        codebase has been caught by before -- so the policy is left at the default and
        the override below does the work. */
    setContextMenuPolicy(Qt::DefaultContextMenu);

    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);

    connect(this, &QTreeView::doubleClicked, this, [this](const QModelIndex &idx) {
        const QStringList paths = assignPaths(idx);
        if (!paths.isEmpty()) emit assignRequested(paths);
    });

    /*  A SINGLE CLICK ONLY SELECTS. It used to filter on the keyword, which hid the
        images about to be tagged and changed the selection under a double-click; the
        Tag and Filter buttons below the list now do those jobs on the selected
        keywords, so a click is free to be what it is everywhere else. The buttons
        follow the selection through keywordSelectionChanged. */
    connect(selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &KeywordTree::keywordSelectionChanged);
    /*  "x of n matches" follows the current row, however it got there: Prev/Next, a
        click, or the arrow keys. */
    connect(selectionModel(), &QItemSelectionModel::currentChanged,
            this, &KeywordTree::reportMatches);

    connect(vocab, &KeywordVocab::pathChanged, this, &KeywordTree::pathChanged);

    /*  Re-measure the name column whenever the set of shown names may have changed. */
    contentWidthTimer.setSingleShot(true);
    connect(&contentWidthTimer, &QTimer::timeout, this, &KeywordTree::updateContentWidth);
    connect(this, &QTreeView::expanded, this, &KeywordTree::scheduleContentWidth);
    connect(this, &QTreeView::collapsed, this, &KeywordTree::scheduleContentWidth);
    connect(vocab, &QAbstractItemModel::rowsInserted, this, &KeywordTree::scheduleContentWidth);
    connect(vocab, &QAbstractItemModel::rowsRemoved, this, &KeywordTree::scheduleContentWidth);
    connect(vocab, &QAbstractItemModel::layoutChanged, this, &KeywordTree::scheduleContentWidth);
    connect(vocab, &QAbstractItemModel::modelReset, this, &KeywordTree::scheduleContentWidth);
    connect(vocab, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &tl, const QModelIndex &br) {
        if (tl.column() <= KeywordVocab::NameColumn
            && br.column() >= KeywordVocab::NameColumn) scheduleContentWidth();
    });
    // the count column follows its contents; the name column takes what is left
    connect(header(), &QHeaderView::sectionResized, this, [this](int col) {
        if (col == KeywordVocab::CountColumn) resizeColumns();
    });
    scheduleContentWidth();

    /*  THE TREE MUST NOT COLLAPSE EVERY TIME THE VOCABULARY CHANGES. See
        rememberOpenBranches. Connected to the model's own reset signals rather than
        called from each mutator, for the same reason MW::refreshFilterVocabMarking is:
        rename, re-parent, merge, insert, delete and reload all reset, three of them are
        reached from the view without telling anyone, and a seventh route would forget. */
    connect(vocab, &QAbstractItemModel::modelAboutToBeReset,
            this, &KeywordTree::rememberOpenBranches);
    connect(vocab, &QAbstractItemModel::modelReset,
            this, &KeywordTree::restoreOpenBranches);
    /*  A reset clears the selection without a selectionChanged. Connected AFTER
        restoreOpenBranches, so the buttons see the restored current node. */
    connect(vocab, &QAbstractItemModel::modelReset,
            this, &KeywordTree::keywordSelectionChanged);
}

QStringList KeywordTree::selectedPaths() const
{
    QStringList paths;
    for (const QModelIndex &idx : selectionModel()->selectedRows(
             KeywordVocab::NameColumn)) {
        const QString p = idx.data(KeywordVocab::PathRole).toString();
        if (!p.isEmpty()) paths << p;
    }
    return paths;
}

QStringList KeywordTree::assignPaths(const QModelIndex &idx) const
{
    /*  The row acted on is part of the selection: the whole selection. Otherwise (a
        double-click on an unselected row with Cmd held) just that row. */
    const QModelIndex name = idx.sibling(idx.row(), KeywordVocab::NameColumn);
    if (name.isValid() && selectionModel()->isRowSelected(name.row(), name.parent()))
        return selectedPaths();
    const QString p = name.data(KeywordVocab::PathRole).toString();
    return p.isEmpty() ? QStringList() : QStringList{p};
}

void KeywordTree::rememberOpenBranches()
{
/*
    WHICH BRANCHES WERE OPEN, AND WHERE THE USER WAS, BEFORE A MODEL RESET.

    Every vocabulary mutation resets the model -- rename, re-parent, merge, insertChild,
    remove, reload -- and QTreeView collapses the entire tree on a reset. That is not a
    detail on this panel: filing keywords means dragging photographs into a deep tree, and
    MW::applyKeywordMoves inserts a node per created target while
    KeywordVocab::removeUnusedRoots removes one per emptied root, so a single drop could
    collapse the tree several times over. The same principle is already written down at
    MW::ensureKeywordVocabLoaded, which declines to reload a populated vocabulary
    precisely so that being raised as a tab does not collapse the branch someone is
    reading.

    KEYED ON THE FOLDED PATH, not on a QModelIndex or a row -- an index does not survive
    the reset, which is the whole problem, and a row number means nothing once the tree
    re-sorts. It is the same identity, and the same technique, that
    Filters::updateKeywordItems uses to carry check and expansion state across its own
    rebuild.

    A PATH THAT NO LONGER EXISTS SIMPLY DOES NOT MATCH. A branch that was renamed, merged
    away or deleted is gone, and nothing should try to reopen it; a rename reappears under
    its new path collapsed, which is honest -- it is a different branch now.
*/
    openFold.clear();
    currentFold.clear();

    if (!vocab) return;

    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int i = 0; i < vocab->rowCount(parent); ++i) {
            const QModelIndex idx = vocab->index(i, 0, parent);
            if (!isExpanded(idx)) continue;     // a collapsed branch hides collapsed ones
            const QString p = idx.data(KeywordVocab::PathRole).toString();
            if (!p.isEmpty()) openFold.insert(keywordFold(p));
            walk(idx);
        }
    };
    walk(QModelIndex());

    const QModelIndex cur = currentIndex();
    if (cur.isValid())
        currentFold = keywordFold(cur.data(KeywordVocab::PathRole).toString());
    selectedFolds.clear();
    for (const QString &p : selectedPaths()) selectedFolds << keywordFold(p);
}

void KeywordTree::restoreOpenBranches()
{
/*
    Put them back. Parent before child, which falls out of the walk order: expanding a
    node whose parent is still collapsed is legal but the view has no rows to give it.

    THE WALK STOPS AT A CLOSED BRANCH, so the cost is the OPEN part of the tree rather
    than all of it -- a few dozen rows on a vocabulary of a few thousand.
*/
    if (!vocab) return;

    std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
        for (int i = 0; i < vocab->rowCount(parent); ++i) {
            const QModelIndex idx = vocab->index(i, 0, parent);
            const QString p = idx.data(KeywordVocab::PathRole).toString();
            if (p.isEmpty() || !openFold.contains(keywordFold(p))) continue;
            setExpanded(idx, true);
            walk(idx);
        }
    };
    if (!openFold.isEmpty()) walk(QModelIndex());

    /*  THE FIND MATCHES TOO: a rename, add or delete changes which rows match. The
        list is rebuilt without moving the selection -- the user is in the middle of
        whatever reset the model. */
    if (!searchText.isEmpty()) collectMatches();

    restoreCurrent();
}

void KeywordTree::restoreCurrent()
{
    if (currentFold.isEmpty() || !vocab) return;
    const QModelIndex idx = vocab->indexForPath(currentFold);
    if (idx.isValid()) {
        /*  Through the selection model with explicit commands, not setCurrentIndex,
            which reads the live modifiers (see revealPath). The rest of a multiple
            selection comes back with it. */
        selectionModel()->setCurrentIndex(
            idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        for (const QString &f : std::as_const(selectedFolds)) {
            if (f == currentFold) continue;
            const QModelIndex other = vocab->indexForPath(f);
            if (other.isValid())
                selectionModel()->select(
                    other, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
        scrollTo(idx, QAbstractItemView::EnsureVisible);
    }
}

QStringList KeywordTree::siblingNames(const QModelIndex &parent,
                                      const QModelIndex &except) const
{
/*
    The names already in use beside a node, handed to InputDlg as its doNotUse list so the
    dialog refuses a duplicate WHILE THE USER IS TYPING rather than after they commit. The
    model refuses it too -- the unique index on pathfold would refuse it in the end
    regardless -- but a dialog that will not accept a bad name is a better answer than a
    warning explaining why the good one was thrown away.
*/
    QStringList out;
    const int rows = model()->rowCount(parent);
    for (int r = 0; r < rows; ++r) {
        const QModelIndex sib = model()->index(r, KeywordVocab::NameColumn, parent);
        if (sib == except) continue;
        out << sib.data(Qt::DisplayRole).toString();
    }
    return out;
}

QModelIndex KeywordTree::currentNode() const
{
    const QModelIndex idx = currentIndex();
    if (!idx.isValid()) return QModelIndex();
    return idx.sibling(idx.row(), KeywordVocab::NameColumn);
}

void KeywordTree::setSearch(const QString &text, bool wholeWords)
{
/*
    A new search. The first match in list order is selected and centred, so typing in
    Find behaves the way find does everywhere: the hit is shown while the user types.
    No text clears the bold and leaves the selection where it is.
*/
    searchText = text.trimmed();
    searchWholeWords = wholeWords;
    collectMatches();
    scheduleContentWidth();             // matches are drawn (and measured) bold
    matchPos = -1;
    if (!matches.isEmpty()) {
        matchPos = 0;
        revealPath(matches.at(0));
    }
}

void KeywordTree::findNext()
{
    stepMatch(+1);
}

void KeywordTree::findPrevious()
{
    stepMatch(-1);
}

void KeywordTree::stepMatch(int dir)
{
/*
    FROM WHERE THE USER IS. When they have clicked a match since the last step, the
    next step goes on from that one rather than from wherever the search last stopped.
*/
    const int n = matches.size();
    if (n == 0) return;
    const QModelIndex cur = currentNode();
    if (cur.isValid()) {
        const int at =
            matches.indexOf(keywordFold(cur.data(KeywordVocab::PathRole).toString()));
        if (at >= 0) matchPos = at;
    }
    if (matchPos < 0) matchPos = dir > 0 ? 0 : n - 1;
    else matchPos = (matchPos + dir + n) % n;
    revealPath(matches.at(matchPos));
}

void KeywordTree::collectMatches()
{
/*
    Every node whose LEAF or a SYNONYM contains the text, case-folded, walked over the
    whole model in the order the rows are drawn so Next and Prev move down and up the
    list. Whole words: the text may not touch a letter or digit on either side, so
    "owl" finds "Barn Owl" and "owl, snowy" but not "Bowl".
*/
    matches.clear();
    if (!searchText.isEmpty() && vocab) {
        const QString needle = keywordFold(searchText);
        const QRegularExpression wordRx(
            "(?<![\\p{L}\\p{N}])" + QRegularExpression::escape(needle) +
            "(?![\\p{L}\\p{N}])");
        auto hit = [&](const QString &s) {
            const QString f = keywordFold(s);
            return searchWholeWords ? wordRx.match(f).hasMatch() : f.contains(needle);
        };
        std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            for (int r = 0; r < vocab->rowCount(parent); ++r) {
                const QModelIndex idx = vocab->index(r, KeywordVocab::NameColumn, parent);
                bool match = hit(idx.data(Qt::DisplayRole).toString());
                if (!match)
                    for (const QString &syn :
                         idx.data(KeywordVocab::SynonymsRole).toStringList())
                        if (hit(syn)) { match = true; break; }
                if (match)
                    matches << keywordFold(idx.data(KeywordVocab::PathRole).toString());
                walk(idx);
            }
        };
        walk(QModelIndex());
    }
    if (matchPos >= matches.size()) matchPos = matches.isEmpty() ? -1 : 0;
    matchSet = QSet<QString>(matches.cbegin(), matches.cend());

    if (appliedDelegate)
        static_cast<AppliedKeywordDelegate *>(appliedDelegate)->setMatches(matchSet);
    applyFilter(QModelIndex());
    viewport()->update();
    reportMatches();
}

void KeywordTree::reportMatches()
{
    int current = -1;
    const QModelIndex cur = currentNode();
    if (cur.isValid() && !matches.isEmpty())
        current = matches.indexOf(keywordFold(cur.data(KeywordVocab::PathRole).toString()));
    if (current >= 0) matchPos = current;
    emit matchesChanged(current, matches.size());
}

void KeywordTree::setFilterMatches(bool on)
{
/*
    Filter list on: the matches and their ancestors only. Off: the whole list, with the
    current match centred so it is not lost among the rows that came back.
*/
    if (filterMatches == on) return;
    filterMatches = on;
    applyFilter(QModelIndex());
    scheduleContentWidth();             // hidden rows are not measured
    const QModelIndex idx = currentNode();
    if (idx.isValid() && !isRowHidden(idx.row(), idx.parent()))
        scrollTo(idx, QAbstractItemView::PositionAtCenter);
    reportMatches();
}

bool KeywordTree::applyFilter(const QModelIndex &parent)
{
/*
    A row is shown when it matches OR when anything beneath it does: a flat filter would
    leave leaves floating with no branch above them, and in a vocabulary where the same
    leaf appears in several places the branch is what tells them apart. With the filter
    off, or no Find text, everything shows. Expansion is only ever added (so the matches
    are on screen), never taken away -- the user's own open branches are worth more than
    tidiness.
*/
    if (!vocab) return false;
    const bool filtering = filterMatches && !searchText.isEmpty();
    bool any = false;
    for (int r = 0; r < vocab->rowCount(parent); ++r) {
        const QModelIndex idx = vocab->index(r, KeywordVocab::NameColumn, parent);
        const bool childShown = applyFilter(idx);
        const bool show = !filtering || childShown
            || matchSet.contains(keywordFold(idx.data(KeywordVocab::PathRole).toString()));
        setRowHidden(r, parent, !show);
        if (filtering && childShown) setExpanded(idx, true);
        any = any || show;
    }
    return any;
}

bool KeywordTree::revealPath(const QString &path)
{
    const QModelIndex idx = vocab->indexForPath(path);
    if (!idx.isValid()) return false;
    for (QModelIndex p = idx.parent(); p.isValid(); p = p.parent()) {
        if (isRowHidden(p.row(), p.parent())) return false;
        setExpanded(p, true);
    }
    if (isRowHidden(idx.row(), idx.parent())) return false;
    /*  THROUGH THE SELECTION MODEL WITH AN EXPLICIT COMMAND. QAbstractItemView::
        setCurrentIndex derives the command from the LIVE keyboard modifiers, so a step
        taken with Cmd (Cmd+Down) or Shift (Shift+Return) held toggled or extended the
        selection instead of replacing it. */
    selectionModel()->setCurrentIndex(
        idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    /*  Scrolled now and again once the event loop turns: the branches just expanded
        (and rows the filter just showed) are laid out lazily, so the first scrollTo can
        work from stale row positions and leave the row off screen. */
    scrollTo(idx, QAbstractItemView::PositionAtCenter);
    const QPersistentModelIndex keep(idx);
    QTimer::singleShot(0, this, [this, keep] {
        if (keep.isValid() && keep == currentIndex())
            scrollTo(keep, QAbstractItemView::PositionAtCenter);
    });
    return true;
}

void KeywordTree::resizeColumns()
{
/*
    The name column fills the viewport left of the count column, and is never narrower
    than its widest shown row (contentWidth0), so a long or deeply nested keyword widens
    it past the viewport and the horizontal scroll bar appears (ScrollBarAsNeeded)
    rather than the name being elided. The count column stays at the right edge
    (drawRow, Utilities/pinnedcolumns.h).
*/
    const int countWidth = isColumnHidden(KeywordVocab::CountColumn)
        ? 0 : columnWidth(KeywordVocab::CountColumn);
    const int fitWidth = viewport()->width() - countWidth;
    const int w = qMax(fitWidth, contentWidth0);
    if (columnWidth(KeywordVocab::NameColumn) != w)
        setColumnWidth(KeywordVocab::NameColumn, w);
}

void KeywordTree::scheduleContentWidth()
{
/*
    Debounced: a reset or an expand inserts rows in bursts.
*/
    contentWidthTimer.start(50);
}

void KeywordTree::updateContentWidth()
{
/*
    sizeHintForColumn includes the indentation and the delegate's text width (bold for
    a Find match); hidden rows are skipped. It samples header()->resizeContentsPrecision()
    rows around the viewport, so the cost is bounded however large the vocabulary.
    Cached here because resizeColumns runs on every viewport resize while the dock is
    dragged.
*/
    const int w = sizeHintForColumn(KeywordVocab::NameColumn);
    if (w == contentWidth0) return;
    contentWidth0 = w;
    resizeColumns();
}

bool KeywordTree::viewportEvent(QEvent *event)
{
/*
    The viewport, not the view: it also narrows when the vertical scroll bar appears.
*/
    if (event->type() == QEvent::Resize) resizeColumns();
    return QTreeView::viewportEvent(event);
}

QRect KeywordTree::visualRect(const QModelIndex &index) const
{
/*
    A pinned column's cell is where drawRow paints it (Utilities/pinnedcolumns.h).
*/
    QRect r = QTreeView::visualRect(index);
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (r.isValid() && g.isPinned(index.column())) r.translate(g.delta, 0);
    return r;
}

QModelIndex KeywordTree::indexAt(const QPoint &point) const
{
/*
    A point in the pinned strip is in the pinned cell drawn there, not in the name
    scrolled beneath it.
*/
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (g.isActive() && point.x() >= g.left)
        return QTreeView::indexAt(QPoint(point.x() - g.delta, point.y()));
    return QTreeView::indexAt(point);
}

void KeywordTree::drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const
{
/*
    When the name column overruns the viewport, the row is painted twice: as laid out,
    clipped to the left of the pinned strip, then shifted so its count cell lands in the
    strip, clipped to the strip. See Utilities/pinnedcolumns.h.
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

void KeywordTree::scrollContentsBy(int dx, int dy)
{
/*
    Qt blits the viewport on a horizontal scroll, which would carry the pinned strip
    with the text. Repaint it whole instead.
*/
    QTreeView::scrollContentsBy(dx, dy);
    if (dx) viewport()->update();
}

void KeywordTree::paintEvent(QPaintEvent *event)
{
    /*  drawTree picks the columns to draw from the paint region (laid-out coords)
        before any drawRow, so a count column laid out past the viewport would never
        reach drawRow's shifted pass. Widen the region by the shift; the system clip
        still limits what is painted. See Utilities/pinnedcolumns.h. */
    const PinnedColumns::Geometry g = PinnedColumns::geometry(header(), viewport()->width());
    if (g.isActive()) {
        QRect r = event->region().boundingRect();
        r.setRight(r.right() - g.delta);
        QPaintEvent widened(r);
        QTreeView::paintEvent(&widened);
    }
    else QTreeView::paintEvent(event);
    if (!vocab || vocab->rowCount() > 0) return;

    /*  A NEW USER'S EMPTY LIST EXPLAINS ITSELF. A blank tree gives no hint that this is
        where the list is built, or that it is a hierarchy, so the hint says both and
        shows the smallest list that makes the point: the same name in two branches. */
    const QString dim = G::disabledColor.name();
    const QString text = palette().color(QPalette::Text).name();
    auto row = [](int depth, const QString &name) {
        return QString("<div style='margin-left:%1px'>%2</div>").arg(depth * 14).arg(name);
    };
    const QString html = QString(
        "<div style='color:%1'>"
        "<p style='color:%2'><b>Build your keyword list here.</b></p>"
        "<p>Right-click and choose <i>New keyword...</i> to start, then <i>New keyword "
        "inside...</i> to nest one keyword in another. For example:</p>"
        "<div style='color:%2'>%3%4%5%6%7%8</div>"
        "<p>Or right-click to import a Lightroom keyword list, or build one from the "
        "keywords your images already carry.</p>"
        "</div>")
        .arg(dim, text,
             row(0, tr("People")), row(1, tr("Family")), row(2, tr("Sue")),
             row(0, tr("Event")), row(1, tr("Birthday")), row(2, tr("Sue")));

    QTextDocument doc;
    doc.setDefaultFont(font());
    doc.setHtml(html);
    const int margin = 8;
    doc.setTextWidth(qMax(50, viewport()->width() - 2 * margin));
    QPainter p(viewport());
    p.translate(margin, margin);
    doc.drawContents(&p);
}

void KeywordTree::contextMenuEvent(QContextMenuEvent *event)
{
    /*  THE MENU IS ABOUT THE ROW UNDER THE MOUSE, not whatever was current before. Without
        this, right-clicking the empty space below the list still offered "New keyword
        inside" the last keyword touched, where the label (and the help) promise a
        top-level keyword. Rename, Delete and the rest read currentNode(), so the clicked
        row is made current rather than passed along. */
    const QModelIndex hit = indexAt(event->pos());
    /*  A row already in a multiple selection keeps the selection (so "Add" can mean all
        of it); any other row becomes the whole selection. */
    if (hit.isValid()) {
        const bool inSel = selectionModel()->isRowSelected(hit.row(), hit.parent());
        selectionModel()->setCurrentIndex(
            hit, inSel ? QItemSelectionModel::NoUpdate
                       : QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    else if (event->reason() == QContextMenuEvent::Mouse) {
        clearSelection();
        setCurrentIndex(QModelIndex());
    }
    showMenu(event->globalPos());
    event->accept();
}

void KeywordTree::showMenu(const QPoint &globalPos)
{
    /*  On the current keyword(s): contextMenuEvent has made the clicked row current; the
        band's [:] flyout uses the selection as it stands. */
    const QModelIndex idx = currentNode();
    const bool haveNode = idx.isValid();

    QMenu menu(this);

    const QStringList assignList = haveNode ? assignPaths(idx) : QStringList();
    QAction *assign = menu.addAction(
        assignList.size() > 1
            ? QString("Add %1 keywords to selected images").arg(assignList.size())
        : haveNode
            ? QString("Add \"%1\" to selected images").arg(idx.data().toString())
            : QString("Add to selected images"));
    assign->setEnabled(!assignList.isEmpty());
    connect(assign, &QAction::triggered, this, [this, assignList]{
        if (!assignList.isEmpty()) emit assignRequested(assignList);
    });

    menu.addSeparator();

    QAction *rename = menu.addAction("Rename...");
    rename->setEnabled(haveNode);
    connect(rename, &QAction::triggered, this, &KeywordTree::renameSelected);

    QAction *addChild = menu.addAction(haveNode ? "New keyword inside..."
                                                : "New keyword...");
    connect(addChild, &QAction::triggered, this, &KeywordTree::addChildOfSelected);

    QAction *insertParent = menu.addAction("Insert parent above...");
    insertParent->setEnabled(haveNode);
    connect(insertParent, &QAction::triggered, this,
            &KeywordTree::insertParentAboveSelected);

    QAction *del = menu.addAction("Delete keyword");
    del->setEnabled(haveNode);
    connect(del, &QAction::triggered, this, &KeywordTree::deleteSelected);

    menu.addSeparator();

    /*  Whole-list, not the row under the mouse: a vocabulary of a couple of thousand
        nodes is opened and closed a branch at a time otherwise. */
    QAction *expand = menu.addAction("Expand all keywords");
    connect(expand, &QAction::triggered, this, &QTreeView::expandAll);
    QAction *collapse = menu.addAction("Collapse all keywords");
    connect(collapse, &QAction::triggered, this, &QTreeView::collapseAll);

    /*  The dock's panel items, as in every other section's menu. */
    KeywordsPanelMenu::AddPanelItems(&menu, this);

    menu.addSeparator();

    QAction *tidy = menu.addAction("Tidy keywords...");
    tidy->setToolTip("File keywords that are not in your keyword list -- names on their "
                     "own and branches the list does not have -- into its branches, in "
                     "the images.");
    connect(tidy, &QAction::triggered, this, &KeywordTree::tidyRequested);

    QAction *audit = menu.addAction("Audit keywords...");
    audit->setToolTip("Find images whose keywords do not match how they look, compared "
                      "with your other images carrying the same keywords.");
    connect(audit, &QAction::triggered, this, &KeywordTree::auditRequested);

    QAction *build = menu.addAction("Build vocabulary from catalog");
    build->setToolTip("Add a keyword for everything the catalog has indexed. "
                      "Never removes anything.");
    connect(build, &QAction::triggered, this, [this]{ buildFromCatalog(); });

    menu.addSeparator();

    QAction *import = menu.addAction("Import Lightroom keywords...");
    import->setToolTip("Merge a Lightroom keyword export into your list. "
                       "Never removes anything.");
    connect(import, &QAction::triggered, this, [this]{ importLightroom(); });

    QAction *exportAct = menu.addAction("Export keywords...");
    connect(exportAct, &QAction::triggered, this, [this]{ exportLightroom(); });

    menu.addSeparator();

    /*  The dock's one help item, as in every other section's menu. The Keyword list's
        own page (every command here, for someone new to keywords) is still Tools >
        Keywords > Keyword list help. */
    QAction *help = menu.addAction("Keywords help");
    help->setToolTip("How the Keywords panel works: tags, Shelf, Suggested and the "
                     "Keyword list.");
    connect(help, &QAction::triggered, this, [this]{ KeywordsPanelMenu::ShowHelp(this); });

    menu.setToolTipsVisible(true);
    menu.exec(globalPos);
}

/*
    Find Next / Find Previous: Cmd+G / Cmd+Shift+G (Qt::ControlModifier is Cmd on macOS,
    Ctrl elsewhere), the keys every Mac app uses. +1 next, -1 previous, 0 not a step.
    Cmd+Shift+G is also Go > Go to Folder; claiming it here (only while the list or the
    Find field has the focus) leaves that action working everywhere else.
*/
static int findStepDir(const QKeyEvent *e)
{
    if (e->key() != Qt::Key_G) return 0;
    const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
    if (mods == Qt::ControlModifier) return +1;
    if (mods == (Qt::ControlModifier | Qt::ShiftModifier)) return -1;
    return 0;
}

void KeywordTree::watchFindField(QWidget *field)
{
    findField = field;
    /*  Application-wide, not the field's own filter: the click that should release the
        focus lands on some OTHER widget, often one that never takes the focus itself
        (a dock band, a label, an empty panel), so the field would otherwise keep it. */
    if (field && qApp) qApp->installEventFilter(this);
}

bool KeywordTree::eventFilter(QObject *obj, QEvent *event)
{
/*
    CLICK OUTSIDE FIND RELEASES IT. While the Find field has the focus it eats every
    plain key, so the single-key shortcuts (E, G, T...) stop working. A press anywhere
    else -- the list, another panel, the thumbnails -- clears its focus. A widget that
    takes click focus has already been given it by the time an application filter sees
    the press (QApplication::notify does that first), so this only acts when the click
    landed on something that does not take the focus. Popups (the field's own context
    menu, a combo's list) are left alone. Cheap test first: this is a qApp filter.
*/
    if (event->type() == QEvent::MouseButtonPress && findField && findField->hasFocus()) {
        QWidget *w = qobject_cast<QWidget *>(obj);
        if (w && w != findField && !findField->isAncestorOf(w)
            && !(w->window()->windowType() == Qt::Popup)) {
            findField->clearFocus();
        }
        return false;
    }

/*
    The Find field steps the matches too. Its ShortcutOverride is claimed so the global
    Go to Folder action does not take Cmd+Shift+G from it; the step is done on the
    KeyPress.
*/
    if (obj == findField && (event->type() == QEvent::ShortcutOverride
                             || event->type() == QEvent::KeyPress)) {
        if (const int dir = findStepDir(static_cast<QKeyEvent *>(event))) {
            if (event->type() == QEvent::KeyPress) stepMatch(dir);
            event->accept();
            return true;
        }
    }
    return QTreeView::eventFilter(obj, event);
}

bool KeywordTree::event(QEvent *event)
{
    if (event->type() == QEvent::FontChange) scheduleContentWidth();
    /*  Claimed so no global action takes the key; keyPressEvent steps. */
    if (event->type() == QEvent::ShortcutOverride
        && findStepDir(static_cast<QKeyEvent *>(event))) {
        event->accept();
        return true;
    }
    return QTreeView::event(event);
}

void KeywordTree::keyPressEvent(QKeyEvent *event)
{
    if (const int dir = findStepDir(event)) {
        stepMatch(dir);
        return;
    }
    switch (event->key()) {
    case Qt::Key_F2:
        renameSelected();
        return;
    case Qt::Key_Return:
    case Qt::Key_Enter: {
        const QStringList paths = assignPaths(currentNode());
        if (!paths.isEmpty()) { emit assignRequested(paths); return; }
        break;
    }
    default: break;
    }
    QTreeView::keyPressEvent(event);
}

void KeywordTree::renameSelected()
{
    const QModelIndex idx = currentNode();
    if (!idx.isValid()) return;

    const QString was = idx.data().toString();
    QString name = was;
    QStringList taken = siblingNames(idx.parent(), idx);

    InputDlg dlg("Rename keyword", "New name for \"" + was + "\":", name, taken, this);
    if (dlg.exec() != QDialog::Accepted) return;
    name = name.trimmed();
    if (name.isEmpty() || name == was) return;

    // the list and the retagged files: one Edit > Undo step
    UndoMacro undoStep(UndoManager::app(), tr("Rename Keyword"));
    if (!vocab->rename(idx, name)) {
        MsgBox::warning(this, "Rename keyword",
            "Could not rename to \"" + name + "\".\n\n"
            "A keyword cannot contain \"|\" -- that is the path separator.");
    }
}

void KeywordTree::addChildOfSelected()
{
    const QModelIndex idx = currentNode();
    const QString under = idx.isValid() ? idx.data().toString() : QString();

    QString name;
    const QString prompt = under.isEmpty()
        ? QString("New keyword:")
        : QString("New keyword inside \"%1\":").arg(under);
    QStringList taken = siblingNames(idx, QModelIndex());

    InputDlg dlg("New keyword", prompt, name, taken, this);
    if (dlg.exec() != QDialog::Accepted) return;
    name = name.trimmed();
    if (name.isEmpty()) return;

    const QModelIndex created = vocab->insertChild(idx, name);
    if (!created.isValid()) {
        MsgBox::warning(this, "New keyword",
            "Could not add \"" + name + "\".\n\n"
            "A keyword cannot contain \"|\", and one of that name already exists here.");
        return;
    }
    if (idx.isValid()) setExpanded(idx, true);
    setCurrentIndex(created);
    scrollTo(created);
}

void KeywordTree::insertParentAboveSelected()
{
/*
    "These places should have been under a Location branch all along." Creates a node
    beside the selected one and moves the selected one inside it -- which changes the
    PATH of the selected node and everything beneath it, so it raises the same retag
    question a rename does, through the same signal.
*/
    const QModelIndex idx = currentNode();
    if (!idx.isValid()) return;

    QString name;
    QStringList taken = siblingNames(idx.parent(), QModelIndex());

    InputDlg dlg("Insert parent",
                 "New parent above \"" + idx.data().toString() + "\":",
                 name, taken, this);
    if (dlg.exec() != QDialog::Accepted) return;
    name = name.trimmed();
    if (name.isEmpty()) return;

    UndoMacro undoStep(UndoManager::app(), tr("Insert Parent"));   // and any retag
    const QModelIndex created = vocab->insertParentAbove(idx, name);
    if (!created.isValid()) {
        MsgBox::warning(this, "Insert parent",
            "Could not insert \"" + name + "\" above that keyword.");
        return;
    }
    expandRecursively(created);
    setCurrentIndex(created);
}

void KeywordTree::deleteSelected()
{
    const QModelIndex idx = currentNode();
    if (!idx.isValid()) return;

    const QString name = idx.data().toString();
    const int children = model()->rowCount(idx);
    const int count = idx.data(KeywordVocab::CountRole).toInt();
    const QString path = idx.data(KeywordVocab::PathRole).toString();

    /*  ONE QUESTION, TWO BUTTONS. Deleting a keyword removes it from the list AND from
        every catalogued image that carries it, as a rename retags them all: the list and
        the images never disagree. The count is the node's own, which already includes
        everything filed beneath it, so it is exactly what the removal will touch. */
    QString msg = "Delete the keyword \"" + name + "\"?";
    if (count > 0)
        msg += QString("\n\n%1 image%2 will lose the tag.")
                   .arg(QLocale().toString(count), count == 1 ? "" : "s");
    else
        msg += "\n\nNo catalogued images are tagged with it.";
    /*  The children go too -- a branch cannot leave the tree while its children stay --
        and a real child is named, because "the keywords inside it" is abstract and
        "People > Harry" is not. */
    if (children > 0) {
        const QString child = model()->index(0, 0, idx).data().toString();
        msg += QString("\n\nThe %1 keyword%2 inside it (\"%3 > %4\"%5) will be "
                       "deleted too.")
                   .arg(children).arg(children == 1 ? "" : "s").arg(name, child)
                   .arg(children > 1 ? ", ..." : "");
    }
    msg += "\n\nEdit > Undo brings it back.";

    QMessageBox box(QMessageBox::Question, "Delete keyword", msg, QMessageBox::NoButton,
                    this);
    QPushButton *cancel = box.addButton(QMessageBox::Cancel);
    QPushButton *remove = box.addButton("Remove", QMessageBox::DestructiveRole);
    /*  Remove is the default (the user asked to delete; Undo is the net), Escape and
        Cancel still back out. */
    box.setDefaultButton(remove);
    box.setEscapeButton(cancel);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(box.winId(), G::backgroundColor);
#endif
    box.exec();
    if (box.clickedButton() != remove) return;

    /*  The list first, then the files: the retag ends by refreshing the vocabulary's
        counts and the filters' unfiled marking, which should see the node gone. The
        list and the files are one Edit > Undo step. */
    UndoMacro undoStep(UndoManager::app(), tr("Delete Keyword"));
    if (!vocab->remove(idx)) {
        MsgBox::warning(this, "Delete keyword",
            "Could not delete \"" + name + "\" from your keyword list.");
        return;
    }
    if (!path.isEmpty()) emit removeEverywhereRequested(path);
}

void KeywordTree::buildFromCatalog(QWidget *)
{
    const int added = vocab->buildFromCatalog();
    if (G::popup) {
        G::popup->showPopup(added > 0
            ? QString("Added %1 keyword%2 from the catalog.")
                  .arg(added).arg(added == 1 ? "" : "s")
            : QString("Your keyword list already has everything the catalog holds."),
            3000);
    }
}

/*  Shared with Views/keywordtags.cpp, which accepts a keyword dragged down from here,
    and drags its tags up here. */
extern const char *kVocabNodeMime;
extern const char *kKeywordTagMime;

void KeywordTree::startDrag(Qt::DropActions)
{
/*
    Dragging a keyword carries its PATH, not its row or its id. A row is meaningless once
    the tree re-sorts, and an id would make the tag zone -- which has no business knowing
    the vocabulary's primary keys -- look one up. The path is the identity everywhere else
    in the keyword code, so it is the identity here too.
*/
    QStringList paths;
    for (const QModelIndex &idx : selectionModel()->selectedRows(
             KeywordVocab::NameColumn)) {
        const QString p = idx.data(KeywordVocab::PathRole).toString();
        if (!p.isEmpty()) paths << p;
    }
    if (paths.isEmpty()) return;

    QMimeData *mime = new QMimeData;
    mime->setData(kVocabNodeMime, paths.join('\n').toUtf8());
    /*  Plain text too, so the path can be dropped into any text field -- a search box, a
        note -- which costs nothing and is occasionally exactly what someone wants. */
    mime->setText(paths.join('\n'));

    QDrag *drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->exec(Qt::MoveAction);
}

/*  The delegate, typed. It is created here and never replaced, so the cast is a fact
    rather than a hope; the member is held as the base type because the delegate class is
    private to this file. */
static AppliedKeywordDelegate *dropDelegateOf(QStyledItemDelegate *d)
{
    return static_cast<AppliedKeywordDelegate *>(d);
}

void KeywordTree::setDropRow(const QModelIndex &idx)
{
    if (appliedDelegate == nullptr) return;
    dropDelegateOf(appliedDelegate)->setDropRow(idx);
    viewport()->update();
}

void KeywordTree::dragLeaveEvent(QDragLeaveEvent *event)
{
    setDropRow(QModelIndex());
    QTreeView::dragLeaveEvent(event);
}

/*
    TAGGING IS NOT A FILE MOVE, AND SAYING SO IS NOT OPTIONAL.

    IconView::startDrag runs a no-modifier thumbnail drag with MoveAction as its default,
    and deletes the dragged files when the drop comes back as a MOVE -- on macOS, into the
    Trash. A target that calls acceptProposedAction() on that drag has therefore agreed to
    the originals being deleted. This one did, and six photographs went before the pattern
    was seen; cancelling the confirmation made no difference, because the delete happens in
    the drag SOURCE after exec() returns.

    THE ANSWER IS Qt::CopyAction, NOT Qt::IgnoreAction. Ignore does prevent the delete, but
    it also tells Qt the target refuses -- dropEvent is never delivered and the drag does
    nothing at all, which is what the first attempt at this fix shipped. Copy says the
    truthful thing: the drop is accepted, and nothing moved. The Keywords dock is not a
    destination for files; dropping images on a keyword TAGS them and there is nothing for
    the source to clean up.

    ON EVERY ONE OF THE THREE HANDLERS, because the action is re-proposed as the pointer
    moves and what exec() returns is whatever the last handler said. The drop sets it
    BEFORE emitting assignToPaths, so an early return, or a user who cancels the
    confirmation, still cannot leave the source believing a move happened.
*/
static void acceptWithoutMoving(QDropEvent *event)
{
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void KeywordTree::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) acceptWithoutMoving(event);
    else if (event->mimeData()->hasFormat(kVocabNodeMime)) event->acceptProposedAction();
    else if (event->mimeData()->hasFormat(kKeywordTagMime)) acceptWithoutMoving(event);
    else event->ignore();
}

void KeywordTree::dragMoveEvent(QDragMoveEvent *event)
{
/*
    REJECTING WHILE THE DRAG IS STILL MOVING, not at the drop. A drop that silently does
    nothing reads as a broken widget, and the case users actually hit -- dragging a parent
    onto its own child -- is exactly the one that has to be refused. ignore() here is what
    puts the "no" cursor under the pointer.
*/
    const QModelIndex target = indexAt(event->position().toPoint());

    /*  THE HIGHLIGHT IS CLEARED ON EVERY REFUSAL, not only set on every acceptance. A
        grey row left behind under a "no" cursor says the drop will land there, which is
        the one thing it will not do. */
    if (event->mimeData()->hasFormat(kVocabNodeMime)) {
        const QByteArray data = event->mimeData()->data(kVocabNodeMime);
        /*  Onto one of the dragged keywords or their descendants: a cycle, refused.
            Onto a keyword's own parent: a move to where it already is, skipped at the
            drop -- refused only when that is true of EVERY dragged keyword, so a mixed
            selection can still be gathered under one of their parents. */
        int moves = 0;
        /*  The name column: indexAt over the count column gives column 1, which would
            never equal a parent index. */
        const QModelIndex t0 = target.isValid() ? target.siblingAtColumn(0) : target;
        for (const QByteArray &raw : data.split('\n')) {
            const QModelIndex src = vocab->indexForPath(QString::fromUtf8(raw));
            if (!src.isValid()) continue;
            if (src == t0 || vocab->wouldCycle(src, target)) {
                setDropRow(QModelIndex());
                event->ignore();
                return;
            }
            if (src.parent() != t0) ++moves;
        }
        if (moves == 0) {
            setDropRow(QModelIndex());
            event->ignore();
            return;
        }
        setDropRow(target);
        event->acceptProposedAction();
        return;
    }

    /*  A TAG lands on a keyword (filed under it) or on blank space (filed at the root).
        Refused only when it would name itself -- already filed exactly there. */
    if (event->mimeData()->hasFormat(kKeywordTagMime)) {
        const QString tag =
            QString::fromUtf8(event->mimeData()->data(kKeywordTagMime));
        const QString leaf = keywordLeafOf(tag);
        const QString parent = target.data(KeywordVocab::PathRole).toString();
        const QString filed = parent.isEmpty() ? leaf : parent + '|' + leaf;
        if (leaf.isEmpty() || keywordFold(filed) == keywordFold(tag)) {
            setDropRow(QModelIndex());
            event->ignore();
            return;
        }
        setDropRow(target);
        acceptWithoutMoving(event);
        return;
    }

    /*  Images can only land ON a keyword, never between two of them: there is no
        meaning to "tag these with the gap above Heron". */
    if (event->mimeData()->hasUrls() && target.isValid()) {
        setDropRow(target);
        acceptWithoutMoving(event);
        return;
    }
    setDropRow(QModelIndex());
    event->ignore();
}

void KeywordTree::dropEvent(QDropEvent *event)
{
    const QModelIndex target = indexAt(event->position().toPoint());
    setDropRow(QModelIndex());

    if (event->mimeData()->hasFormat(kVocabNodeMime)) {
        /*  THE TARGET IS REMEMBERED AS A PATH, NOT AS AN INDEX, and that is the whole
            reason this is not one line.

            The loop is written for a drag carrying several keywords (the tree is
            ExtendedSelection), and every pass of the loop below calls reparent or reparentMerging -- both of
            which wrap their work in beginResetModel/endResetModel, and both of which call
            reload() when a write fails. A reset invalidates every QModelIndex taken
            before it; reload() goes further and clearTree()s, DELETING every node. The
            target index captured above therefore held a dangling internalPointer from the
            SECOND keyword onward, and nodeOf() dereferenced it -- as did the setExpanded
            at the end of this block.

            src was never exposed to this because it is re-derived from its path each
            pass. The target works the same way now, which is also why it re-checks
            validity: the node it names can legitimately have been merged away by an
            earlier pass of this very loop, and stopping is the honest answer.

            AN INVALID TARGET IS THE ROOT, not a missing one -- dropping on blank space
            below the tree is how a node gets back to the top level -- so that case is
            carried as a flag rather than as an empty path. */
        const bool toRoot = !target.isValid();
        const QString targetPath = target.data(KeywordVocab::PathRole).toString();

        const QByteArray data = event->mimeData()->data(kVocabNodeMime);
        /*  A KEYWORD DRAGGED WITH ITS OWN ANCESTOR TRAVELS WITH IT, not on its own:
            moving "Bird" and "Bird|Heron" together must not pull Heron out of Bird.
            Only the topmost of the dragged keywords are moved. */
        QStringList dragged;
        for (const QByteArray &raw : data.split('\n'))
            if (!raw.isEmpty()) dragged << QString::fromUtf8(raw);
        QStringList tops;
        for (const QString &p : std::as_const(dragged)) {
            const QString f = keywordFold(p);
            const bool under = std::any_of(dragged.cbegin(), dragged.cend(),
                [&f](const QString &q) { return f.startsWith(keywordFold(q) + "|"); });
            if (!under) tops << p;
        }
        // every keyword dragged, and the retags accepted for them: one Edit > Undo step
        UndoMacro undoStep(UndoManager::app(), tr("Move Keyword"));
        for (const QString &top : std::as_const(tops)) {
            const QByteArray raw = top.toUtf8();
            const QModelIndex src = vocab->indexForPath(top);
            if (!src.isValid()) continue;

            /*  RE-RESOLVED EVERY PASS, because the previous one reset the model. See the
                note above the loop. */
            const QModelIndex tgt = toRoot ? QModelIndex()
                                           : vocab->indexForPath(targetPath);
            if (!toRoot && !tgt.isValid()) break;       // merged away by an earlier pass
            if (src.parent() == tgt) continue;          // already there (multi-drag)

            /*  A NAME ALREADY TAKEN IN THE DESTINATION IS A MERGE, NOT A DEAD END. This
                used to warn and stop, on the reasoning that merging is a bigger operation
                than a drag -- which is true, and is why it is ASKED rather than done. It
                is also the operation a vocabulary grown from two sources most needs: the
                same place filed twice, "Canada|BC|..." beside
                "Location|Canada|BC|...", is exactly what a drag onto Location is trying
                to say. */
            if (vocab->wouldMerge(src, tgt)) {
                const QString from = src.data(KeywordVocab::PathRole).toString();
                const QString into = tgt.data(KeywordVocab::PathRole).toString();
                const QString answer = QString(
                    "\"%1\" already exists inside \"%2\".\n\n"
                    "Merge the two? Everything under \"%1\" moves across, keeping its "
                    "own branches, and \"%1\" itself is removed from the keyword "
                    "list.\n\nYour photographs are not changed yet -- you will be asked "
                    "about those next.").arg(from, into);
                if (MsgBox::question(this, "Merge keywords", answer,
                                          QMessageBox::Yes | QMessageBox::No,
                                          QMessageBox::No) != QMessageBox::Yes) continue;

                if (vocab->reparentMerging(src, tgt).isEmpty()) {
                    MsgBox::warning(this, "Merge keywords",
                        QString("Could not merge \"%1\".").arg(from));
                }
            }
            else if (!vocab->reparent(src, tgt)) {
                MsgBox::warning(this, "Move keyword",
                    QString("Could not move \"%1\" there.")
                        .arg(keywordLeafOf(QString::fromUtf8(raw))));
            }
        }
        /*  Re-resolved for the same reason: the index this function opened with has been
            through a model reset per dragged keyword by now. */
        if (!toRoot) {
            const QModelIndex tgt = vocab->indexForPath(targetPath);
            if (tgt.isValid()) setExpanded(tgt, true);
        }
        event->acceptProposedAction();
        return;
    }

    if (event->mimeData()->hasFormat(kKeywordTagMime)) {
        /*  A RED TAG FILED UNDER THE TARGET (only red tags start this drag). Keywords
            are created in the Keyword list, and this is in it: the tag's LEAF becomes a
            child of the drop target (or a root, dropped on blank space) unless one of
            that name is already there -- a red "Buoy|Thing" dropped on "Marine" files as
            "Marine|Thing", because the stray's own branches are what the user is
            correcting. Then the dock swaps the tag for the filed path on the images
            (tagFiled), which is what turns a red tag ordinary. Copy, not move: the tag
            zone has nothing to clean up. */
        acceptWithoutMoving(event);
        const QString tag =
            QString::fromUtf8(event->mimeData()->data(kKeywordTagMime));
        const QString leaf = keywordLeafOf(tag);
        const QString parent = target.data(KeywordVocab::PathRole).toString();
        const QString filed = parent.isEmpty() ? leaf : parent + '|' + leaf;
        if (leaf.isEmpty() || keywordFold(filed) == keywordFold(tag)) return;

        /*  The new node is its own Edit > Undo step; the tag swap on the images follows
            QUEUED (MW's tagFiled connection) and records its own Keywords step. */
        QModelIndex node = vocab->indexForPath(filed);
        if (!node.isValid()) {
            node = vocab->insertChild(target, leaf);
            if (!node.isValid()) {
                MsgBox::warning(this, "Add keyword",
                    QString("Could not add \"%1\" to the keyword list.").arg(filed));
                return;
            }
        }
        const QString newPath = node.data(KeywordVocab::PathRole).toString();
        /*  Re-resolved: insertChild reset the model, so any index from before it is
            stale. */
        const QModelIndex shown = vocab->indexForPath(newPath);
        if (shown.isValid()) {
            if (shown.parent().isValid()) setExpanded(shown.parent(), true);
            setCurrentIndex(shown);
            scrollTo(shown);
        }
        emit tagFiled(tag, newPath);
        return;
    }

    if (event->mimeData()->hasUrls() && target.isValid()) {
        QStringList images;
        for (const QUrl &u : event->mimeData()->urls())
            if (u.isLocalFile()) images << u.toLocalFile();
        const QString path = target.data(KeywordVocab::PathRole).toString();
        /*  IGNORE-BUT-ACCEPTED BEFORE the tagging is even asked for, so that an early
            return, an exception, or a user who cancels the confirmation still cannot
            leave the source believing the files were moved. */
        acceptWithoutMoving(event);
        if (!images.isEmpty() && !path.isEmpty()) emit assignToPaths(path, images);
        return;
    }
    event->ignore();
}

void KeywordTree::importLightroom(QWidget *dlgParent)
{
/*
    MERGE, AND SAY SO BEFORE AND AFTER. An import that might replace someone's curated
    vocabulary is a frightening thing to click, so the dialog title says "Merge" and the
    result says what was added -- including "nothing new", which is the ordinary outcome
    of a second import and should not look like a failure.
*/
    if (!dlgParent) dlgParent = this;
    const QString path = QFileDialog::getOpenFileName(
        dlgParent, "Merge Lightroom keywords", QString(),
        "Lightroom keyword export (*.csv *.txt);;All files (*)");
    if (path.isEmpty()) return;

    QStringList skipped;
    const int added = vocab->importLightroom(path, &skipped);

    QString msg;
    if (added > 0)
        msg = QString("Added %1 keyword%2.").arg(added).arg(added == 1 ? "" : "s");
    else msg = "Nothing new -- your keyword list already has everything in that file.";
    /*  A partial import is REPORTED rather than rounded up to success. The usual cause is
        a name that collides with a sibling under a different spelling, and the user can
        only act on it if they are told. */
    if (!skipped.isEmpty()) {
        msg += QString("\n\n%1 could not be added:\n    %2")
                   .arg(skipped.size())
                   .arg(skipped.mid(0, 8).join("\n    "));
        if (skipped.size() > 8) msg += "\n    ...";
    }
    MsgBox::information(dlgParent, "Merge Lightroom keywords", msg);
}

void KeywordTree::exportLightroom(QWidget *dlgParent)
{
    if (!dlgParent) dlgParent = this;
    QString path = QFileDialog::getSaveFileName(
        dlgParent, "Export keywords", "Keywords.csv",
        "Lightroom keyword export (*.csv);;All files (*)");
    if (path.isEmpty()) return;
    if (!path.contains('.')) path += ".csv";

    if (!vocab->exportLightroom(path)) {
        MsgBox::warning(dlgParent, "Export keywords",
                             "Could not write \"" + path + "\".");
    }
    else if (G::popup) {
        G::popup->showPopup("Keywords exported.", 2500);
    }
}
