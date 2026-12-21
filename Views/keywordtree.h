#ifndef KEYWORDTREE_H
#define KEYWORDTREE_H

#include <QPointer>
#include <QTreeView>
#include <QWidget>
#include <QSet>
#include <QTimer>

class KeywordVocab;
class QLineEdit;
class QStyledItemDelegate;

/*
    THE VOCABULARY TREE -- the top zone of the Keywords dock.

    IT HAS NO CHECKBOXES AND IT NEVER TAGS A PHOTOGRAPH. That is the whole shape of the
    panel: this tree curates the keyword LIST (rename, re-parent, insert a parent, add,
    delete, import), and the zone above it assigns keywords to the SELECTION. The two jobs
    are separated because they have different consequences -- reorganising a vocabulary is
    cheap and reversible, retagging a thousand files is neither -- and because a checkbox
    that does both puts every reorganising gesture one mis-click from a mass edit.

    A DOT marks a node the current image carries. It is the one thing here that depends on
    what is selected, and it is a hint rather than a control: the tags above are what the
    user acts on.

    RENAME AND RE-PARENT RETAG THE IMAGES TOO. The model changes the vocabulary
    immediately and emits pathChanged; the dock rewrites the old path on every catalogued
    image that carries it (MW::keywordPathChanged), without asking, so the list and the
    images never disagree. The rename and the rewrite are one Edit > Undo step.
*/
class KeywordTree : public QTreeView
{
    Q_OBJECT

public:
    explicit KeywordTree(KeywordVocab *vocab, QWidget *parent = nullptr);

    /*  The Find field above the tree. It SEARCHES, it does not filter: every row stays
        where it is, the matches (by LEAF or by synonym) are drawn bold, and the first one
        is selected and centred. findNext/findPrevious step through the rest, in the
        order they appear in the list, wrapping at the ends. wholeWords matches the text
        only where it is not part of a longer word ("owl" finds "Barn Owl", not
        "Bowl"). matchesChanged reports the count and which match is current.
        Cmd+G / Cmd+Shift+G step while the tree or the Find field has the focus. */
    void setSearch(const QString &text, bool wholeWords);
    void findNext();
    void findPrevious();
    int matchCount() const { return matches.size(); }

    /*  Filter list: with Find text, hide every row that is not a match or an ancestor of
        one (so the branch a match lives in can still be read). Off, or with no Find
        text, the whole list shows. */
    void setFilterMatches(bool on);

    /*  The Find field: Cmd+G / Cmd+Shift+G step the matches from there as well, and a
        click anywhere outside it takes the focus away from it, so single-key shortcuts
        (E, G, T...) work again without the user having to Tab out. */
    void watchFindField(QWidget *field);

    /*  Expand to, select and centre the node at path. False when it is not in the list
        or Filter list hides it -- the caller clears the Find text and tries again. */
    bool revealPath(const QString &path);

    /*  The paths of the selected keywords, in selection order. The dock's Tag and
        Filter buttons act on these. */
    QStringList selectedPaths() const;
    /*  What an assign on idx means: the whole selection when idx is part of it, else
        idx alone. */
    QStringList assignPaths(const QModelIndex &idx) const;

    /*  The list-wide commands, public because Tools > Keywords offers them as well as the
        context menu. dlgParent is the window their file dialogs and messages sit on: the
        main window when called from the menu bar, since this tree may be in a hidden
        dock then. nullptr means this tree. */
    void buildFromCatalog(QWidget *dlgParent = nullptr);
    void importLightroom(QWidget *dlgParent = nullptr);
    void exportLightroom(QWidget *dlgParent = nullptr);

    /*  The list's menu at globalPos, on the current keyword(s): the right-click menu,
        and the Keyword list band's [:] flyout. */
    void showMenu(const QPoint &globalPos);

signals:
    /*  Images were dropped on a keyword node: tag them with its path. The view does not
        touch a file -- the dock routes this to MW::applyKeywordsToSelection. */
    void assignToPaths(const QString &keywordPath, const QStringList &imagePaths);
    /*  A node was renamed or re-parented and its path changed. The dock retags the
        images that carry the old path. */
    void pathChanged(const QString &oldPath, const QString &newPath);
    /*  "Delete keyword" > Remove: the node and its subtree have already left the list;
        the dock takes the path and everything beneath it off every image. */
    void removeEverywhereRequested(const QString &path);
    /*  The user asked to put these keywords on the selected images (Enter, a
        double-click, or the context menu): every selected keyword, in one pass. */
    void assignRequested(const QStringList &paths);
    /*  "Tidy keywords...": file the legacy flat vocabulary, and unfiled branches, into
        the tree.
        Emitted rather than done here for the same reason as the rest of this class --
        it rewrites IMAGES, and this view never touches one. MW::tidyKeywords. */
    void tidyRequested();
    /*  "Audit keywords...": review images whose keywords do not match how they look.
        MW::auditKeywords. */
    void auditRequested();
    /*  The selected keywords changed (or the model reset). The dock's Tag and Filter
        buttons follow it. */
    void keywordSelectionChanged();
    /*  A red tag from the tag zone was dropped on the list and filed as newPath (created
        under the drop target if it was not there). The dock swaps tagPath for newPath on
        the selected images that carry it -- otherwise a filed red keyword stays red. */
    void tagFiled(const QString &tagPath, const QString &newPath);
    /*  The Find search found count rows (0 with no search text, too: the caller tells
        the two apart by whether there is text). current is the 0-based position of the
        current row among them, -1 when the current row is not a match. */
    void matchesChanged(int current, int count);

protected:
    /*  Claims Cmd+G / Cmd+Shift+G (ShortcutOverride) so no global action takes them
        while the tree has focus; keyPressEvent steps the Find matches with them. */
    bool event(QEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;
    /*  An empty list paints how to start one, with a tiny example, in the blank tree. */
    void paintEvent(QPaintEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    /*  Drag and drop, all at the VIEW rather than in the model. Two different things can
        be dropped here -- a keyword node (re-parent), a set of images (tag them) and a
        red tag from the tag zone (file it under the target) --
        and only one of them is the model's business, so keeping both here avoids a model
        that knows what an image is. */
    void startDrag(Qt::DropActions supportedActions) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    /*  Clears the drop highlight when the drag goes elsewhere. Without it the grey row
        outlives the drag that put it there. */
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    /*  Horizontal scroll with the count column pinned to the right edge, as in Folders
        and Filters: see resizeColumns and Utilities/pinnedcolumns.h. */
    QRect visualRect(const QModelIndex &index) const override;
    QModelIndex indexAt(const QPoint &point) const override;
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;
    void scrollContentsBy(int dx, int dy) override;
    bool viewportEvent(QEvent *event) override;

private:
    QPointer<QWidget> findField;        // see watchFindField
    /*  The name column is never narrower than its widest shown row, so a long or deeply
        nested keyword widens it past the viewport and the horizontal scroll bar appears
        rather than the name being elided. */
    void resizeColumns();
    void scheduleContentWidth();
    void updateContentWidth();
    QTimer contentWidthTimer;           // debounce re-measure after expand/model changes
    int contentWidth0 = 0;              // cached sizeHintForColumn(NameColumn)
    void renameSelected();
    void addChildOfSelected();
    void insertParentAboveSelected();
    void deleteSelected();
    QModelIndex currentNode() const;
    /*  Names already used beside a node, for InputDlg's doNotUse list. */
    QStringList siblingNames(const QModelIndex &parent, const QModelIndex &except) const;
    /*  Rebuild matches from searchText over the WHOLE vocabulary, in display order,
        and hand them to the delegate to draw bold. */
    void collectMatches();
    /*  Step matchPos by dir (+1 / -1), starting from the current row when it is a
        match, and reveal the match it lands on. */
    void stepMatch(int dir);
    /*  Hide the rows Filter list hides (or show them all), beneath parent. Returns
        whether anything at or beneath parent is shown. */
    bool applyFilter(const QModelIndex &parent);
    /*  Emit matchesChanged with the current row's place among the matches. */
    void reportMatches();

    /*  Highlight the row a drag is over, in the grey Folders and Bookmarks use. Held on
        the delegate, because that is what paints the row. */
    void setDropRow(const QModelIndex &idx);

    /*  EXPANSION AND PLACE, KEPT ACROSS A MODEL RESET. Every vocabulary mutation --
        rename, re-parent, merge, insert, delete, reload -- resets the model, and QTreeView
        collapses the whole tree on a reset. Keyed on PATH, the same way
        Filters::updateKeywordItems carries its state across the identical problem one
        panel over. See rememberOpenBranches/restoreOpenBranches. */
    void rememberOpenBranches();
    void restoreOpenBranches();
    void restoreCurrent();
    QSet<QString> openFold;             // folded paths that were expanded
    QString currentFold;                // folded path of the current node
    QStringList selectedFolds;          // folded paths of every selected node

    KeywordVocab *vocab = nullptr;
    /*  The item delegate, kept so the drop highlight can reach it. Base type: the
        delegate class is private to keywordtree.cpp. */
    QStyledItemDelegate *appliedDelegate = nullptr;
    QString searchText;                 // Find text, trimmed
    bool searchWholeWords = false;
    QStringList matches;                // folded paths, in display order
    QSet<QString> matchSet;             // the same, for lookup
    int matchPos = -1;                  // index into matches of the shown one
    bool filterMatches = false;         // Filter list
};

#endif // KEYWORDTREE_H
