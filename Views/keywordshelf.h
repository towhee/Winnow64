#ifndef KEYWORDSHELF_H
#define KEYWORDSHELF_H

#include "Datamodel/shelfgroups.h"

#include <QStringList>
#include <QWidget>

class BarBtn;
class KeywordVocab;
class QComboBox;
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

    GROUPS. A named set of keywords (Datamodel/shelfgroups.h, in userdata.db) the shelf is
    refilled from in one pick: the combo at the top of the shelf lists them, and choosing
    one CLEARS the shelf and fills it with that group's keywords. The header's [+] adds the
    shelf's keywords as a new group, [-] removes the chosen group, and the [:] menu has
    Add / Remove / Update / Rename group, Remove all groups and Keywords help. Keywords are
    still dragged on and off freely; once the shelf no longer holds exactly the chosen
    group's keywords the combo's text turns the unfiled-keyword red, until Update group
    saves the shelf into the group or the group is chosen again (which restores it). The
    chosen group persists ("KeywordShelfGroup"). A keyword renamed or re-filed in the list
    is followed in every group, as on the shelf.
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

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;

signals:
    /*  Tag pressed, or a shelf keyword double-clicked: add these to the selected images.
        Only keywords still in the Keyword list are sent. */
    void tagRequested(const QStringList &paths);

private:
    void rebuild();
    void save() const;
    void updateButtons();
    void tagSelected();
    /*  Right-click on a shelf keyword: Tag, Remove. */
    void showItemMenu(const QPoint &globalPos);
    QStringList selectedPaths() const;
    /*  A keyword renamed or re-filed in the list: follow it, and its descendants. */
    void onPathChanged(const QString &oldPath, const QString &newPath);

    /*  Groups (see the class comment). */
    void loadGroups();
    void selectGroup(const QString &name);
    void addGroup();
    void removeGroup();
    void updateGroup();
    void renameGroup();
    void removeAllGroups();
    /*  The Shelf's menu: the [:] flyout, and a right-click anywhere in the Shelf that is
        not on a keyword. Groups, the dock's panel items, Keywords help. */
    void showGroupMenu(const QPoint &globalPos);
    void showHelp();
    /*  Refill the combo, color it by matchesGroup, and gate the header buttons. */
    void updateGroupUi();
    int groupIndex(const QString &name) const;
    /*  The shelf holds exactly the chosen group's keywords (case ignored). */
    bool matchesGroup() const;
    /*  Why a group action is unavailable, or empty when it is available. */
    QString addGroupBlocker() const;
    QString groupBlocker() const;
    QString updateBlocker() const;
    /*  A store write failed: tell the user. */
    void reportFailure(const QString &what) const;

    KeywordVocab *vocab = nullptr;
    QListWidget *list = nullptr;
    QPushButton *tagBtn = nullptr;
    QPushButton *clearBtn = nullptr;
    QComboBox *groupCombo = nullptr;
    BarBtn *addGroupBtn = nullptr;
    BarBtn *removeGroupBtn = nullptr;
    BarBtn *menuBtn = nullptr;
    QList<ShelfGroups::Group> groups;
    QString currentGroup;
    QStringList paths;
    int selectionSize = 0;
};

#endif // KEYWORDSHELF_H
