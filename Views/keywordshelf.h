#ifndef KEYWORDSHELF_H
#define KEYWORDSHELF_H

#include <QStringList>
#include <QWidget>

class KeywordVocab;
class QListWidget;
class QPushButton;

/*
    THE SHELF -- a band in the Keywords dock's tag zone, between the selection's tags and
    Suggested, holding the keywords the user expects to need next. A shoot of herons and
    kingfishers is tagged from the same half dozen keywords for two hundred images, and
    the Keyword list is the wrong place to fetch them from every time: it is a tree, it
    scrolls, and its selection is also what Tag and Filter act on.

    FILLED BY DRAGGING keywords down from the Keyword list. Kept in alphabetical order
    (by leaf, then path), and remembered across sessions (QSettings "KeywordShelf").

    USED BY: selecting one or more (extended selection) and pressing Tag, or
    double-clicking; or dragging the selection up onto the "Selected image tags" band.
    DRAGGING IT ANYWHERE ELSE TAKES IT OFF THE SHELF -- the drag is how the shelf is
    tidied as well as how it is used. A drop back on the shelf itself changes nothing. Clear (or
    Delete) removes the selected keywords.

    The shelf's drag carries its own mime type (KeywordShelf::mimeType), NOT the Keyword
    list's: a list keyword dropped on the list RE-FILES it, and a shelf drag that strayed
    there must never move a keyword in the user's vocabulary.

    RESIZED by the grip under its buttons; the height persists ("KeywordShelfHeight").
*/
class KeywordShelf : public QWidget
{
    Q_OBJECT

public:
    explicit KeywordShelf(KeywordVocab *vocab, QWidget *parent = nullptr);

    static const char *mimeType;

    /*  How many images are selected: Tag needs some, and says so when there are none. */
    void setSelectionSize(int n);
    void addPaths(const QStringList &paths);
    void removePaths(const QStringList &paths);

signals:
    /*  Tag pressed, or a shelf keyword double-clicked: add these to the selected images.
        Only keywords still in the Keyword list are sent. */
    void tagRequested(const QStringList &paths);

private:
    void rebuild();
    void save() const;
    void updateButtons();
    void tagSelected();
    QStringList selectedPaths() const;
    /*  A keyword renamed or re-filed in the list: follow it, and its descendants. */
    void onPathChanged(const QString &oldPath, const QString &newPath);

    KeywordVocab *vocab = nullptr;
    QListWidget *list = nullptr;
    QPushButton *tagBtn = nullptr;
    QPushButton *clearBtn = nullptr;
    QStringList paths;
    int selectionSize = 0;
};

#endif // KEYWORDSHELF_H
