#ifndef KEYWORDTAGS_H
#define KEYWORDTAGS_H

#include <QMap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>

class FlowLayout;
class GradientHeader;
class KeywordShelf;
class KeywordVocab;
class QAction;
class QMenu;
class QScrollArea;
class QCompleter;
class QLineEdit;
class QLabel;
struct VocabNode;
namespace VisualAudit { struct Suggestion; }

/*
    THE TAG ZONE -- the upper zone of the Keywords dock, and the only place a keyword is
    put on a photograph.

    ONE TAG PER KEYWORD THE SELECTION CARRIES, marked by what it is:

      plain   on every selected image
      *       on SOME of them. Right-click > "Add to all selected images" promotes it
              to all; the x removes it from all. Without this marker a tag would be a
              lie the moment more than one image is selected, which is most of the time.
      red     on the image but NOT in the vocabulary -- a keyword some other application
              wrote, or one on an image the catalog did not hold when its node was
              renamed.
              Drawn in G::unfiledKeywordColor, the red Filters uses for the same
              keywords. It is never filed into the list from here -- keywords are
              created in the Keyword list only. Right-click > Replace offers similar list
              keywords in the Add field's popup and picking one REPLACES it (startReplace);
              DROPPING a list keyword on it replaces it too (replaceRequested). Bridge
              calls these "Other Keywords" and gives them their own group; inline is
              better, because the user is looking at this image's keywords and that is
              where the odd one out belongs.

    A CLICK SELECTS (2026-12-28; it used to filter): click, Cmd+click, Shift+click and
    Select all, as in any list (pressTag). The right-click menu acts on the selected tags
    (showTagMenu), and dragging them onto the Shelf puts them there.

    THE ADD FIELD ONLY ADDS KEYWORDS ALREADY IN THE LIST -- keywords are created in the
    Keyword list, nowhere else (see commitTyped). THE ADD FIELD IS THE FAST PATH. A tree
    is the wrong instrument for the twentieth image: the completer offers matching
    keywords as DISTINCT entries showing their branch, so the two Vancouvers are two
    choices rather than one ambiguous one, and picking either is one keystroke. It
    completes on synonyms too.

    IT READS PATHS AND NEVER LEAVES. What the tags show is the keywords the user
    ASSIGNED -- not G::KeywordsAllColumn, which holds every ancestor of every path and
    would put a "Fauna" tag on an image tagged only "Fauna|Bird|Heron". Removing that
    tag would then have to mean something, and there is no good answer to what.
*/
class KeywordTags : public QWidget
{
    Q_OBJECT

public:
    explicit KeywordTags(KeywordVocab *vocab, QWidget *parent = nullptr);

    /*  Rebuild from the selection: path -> how many of the selected images carry it,
        which is what MW::keywordsInSelection returns. selectionSize decides which tags
        are partial. */
    void setSelection(const QMap<QString, int> &counts, int selectionSize);

    /*  The "Suggested" row: keywords suggested for the CURRENT image (KeywordSuggester),
        and one line of status under them -- where they came from, or why there are
        none. MW clears it (empty list) the moment the current image changes, so a
        suggestion for the previous image is never on screen to be clicked while the
        next one's is being worked out. */
    void setSuggestions(const QVector<VisualAudit::Suggestion> &suggestions,
                        const QString &status);

signals:
    void addRequested(const QString &path);
    /*  A DROP CARRIES SEVERAL KEYWORDS AND IS ONE USER ACTION. Emitting addRequested per
        path made it N of them: N rewrites of every selected image's sidecar, N bumps of
        each file's ModifyDate and N rebuilds of the whole keyword tree, for one gesture.
        MW::applyKeywordsToSelection already takes a LIST and applies it in one pass --
        the same rule MW::applyKeywordMoves obeys by hoisting its rebuild out of the
        loop. */
    void addManyRequested(const QStringList &paths);
    /*  A tag's x, or Remove on the selected tags: one pass, as addManyRequested. */
    void removeRequested(const QStringList &paths);
    /*  Reveal and select a filed tag's keyword in the Keyword list. */
    void showRequested(const QString &path);
    /*  Show only the images carrying any of these. */
    void filterRequested(const QStringList &paths);
    /*  Vocabulary keyword(s) dropped on an unfiled tag, or picked for it after
        Replace: swap unfiledPath for them on the selected images that carry it. */
    void replaceRequested(const QString &unfiledPath, const QStringList &paths);
    /* A suggestion was clicked: add it to the selected images. */
    void suggestionAccepted(const QString &path);
    /* A suggestion's x: not this keyword, for this image -- never suggested again. */
    void suggestionDismissed(const QString &path);
    /* The status line's "Audit keywords" link. */
    void auditRequested();

protected:
    /*  Accepts a keyword dragged down from the vocabulary tree. The other direction --
        dragging images onto a tree node -- is handled by the tree. */
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    void rebuild();
    /*  THE TAG SELECTION: which tags the tag menu and a drag act on. Nothing to do with
        the image selection the zone describes. */
    void pressTag(const QString &path, Qt::KeyboardModifiers mods);
    void selectOnly(const QString &path);
    void selectAllTags();
    void updateTagSelection();              // draw selectedTags on the tags
    QStringList selectedTagPaths() const;   // in the order shown
    QStringList filedOf(const QStringList &paths) const;    // those in the Keyword list
    /*  "Select all", greyed with its reason when it cannot act. */
    QAction *addSelectAll(QMenu *menu);
    /*  The section's menu: its [:], and a right-click on its band or blank space. */
    void showTagsMenu(const QPoint &globalPos);
    /*  Right-click on a tag: acts on the selected tags. */
    void showTagMenu(const QString &path, const QPoint &globalPos);
    /*  Replace on a red tag: offer the list keywords that look like it in the Add
        field's popup; picking one REPLACES the red keyword (see `replacing`). */
    void startReplace(const QString &unfiledPath);
    void setDropTarget(QWidget *tag);        // outline the unfiled tag a drop would hit
    /*  Is pos (this widget's coordinates) over the tags band -- header, Add field or the
        tags themselves? Only there does a Shelf drag tag the images; anywhere else it
        is refused, which takes the keywords off the shelf (see keywordshelf.h). */
    bool overTagBand(const QPoint &pos) const;
    /*  A Shelf drop on the tags: the keywords still in the list, onto the selection. */
    void dropShelf(const QByteArray &data);
    void commitTyped();
    void endReplace();
    /*  legendBase plus, while replacing, what the Add field is doing. */
    void updateLegend();
    /*  Vocabulary nodes whose name or a synonym resembles text: equal, or either one
        containing the other. Equal first, then shallowest. */
    QList<const VocabNode *> similarNodes(const QString &text) const;
    /*  Fill the completer's model with nodes, leaf + dimmed branch per row. */
    void fillCompletions(const QList<const VocabNode *> &nodes);
    /*  "Selected image tags" / "Selected images tags" -- the band tracks the selection
        because one image and forty are different questions. */
    QString headerText() const;

    KeywordVocab *vocab = nullptr;
    GradientHeader *header = nullptr;
    FlowLayout *flow = nullptr;
    QWidget *tagArea = nullptr;
    QLineEdit *addEdit = nullptr;
    QScrollArea *tagScroll = nullptr;
    KeywordShelf *shelf = nullptr;
    QLabel *legend = nullptr;
    GradientHeader *suggestHeader = nullptr;
    QWidget *suggestArea = nullptr;
    FlowLayout *suggestFlow = nullptr;
    QLabel *suggestStatus = nullptr;
    QCompleter *completer = nullptr;
    QString legendBase;
    /*  The red keyword Replace put the Add field into REPLACE mode for; empty = ADD
        mode. Cleared by a pick, by emptying the field, and by a selection change. */
    QString replacing;

    QMap<QString, int> counts;
    int selectionSize = 0;
    QStringList shownTags;                  // the tags on screen, in order
    QSet<QString> selectedTags;             // always a subset of shownTags
    QString anchorTag;                      // where a Shift+click range starts
    QPointer<QWidget> dropTarget;           // a Tag; QPointer because rebuild deletes it
};

#endif // KEYWORDTAGS_H
