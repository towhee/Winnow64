#ifndef KEYWORDSPANELMENU_H
#define KEYWORDSPANELMENU_H

#include <QPoint>

class QMenu;
class QWidget;

/*
    THE KEYWORDS DOCK'S PANEL ITEMS, shared by every menu in the dock so they read and
    act the same everywhere:

      Expand all panels     open every section (GradientHeader band) in the dock
      Collapse all panels   fold every section to its band
      Fit all               size the tags and the Shelf to show all their keywords
                            (ResizeGrip::FitToContent); Suggested sizes to its content
                            already; the Keyword list takes the rest

    Each section's [:] flyout and its right-click menu are the SAME menu:
      Selected image tags              KeywordTags::showTagsMenu (Select all + these)
      Suggested                        Show (these items + Keywords help)
      Shelf                            KeywordShelf::showGroupMenu (groups + these)
      Keyword list                     KeywordTree::showMenu (keyword items + these)

    The dock's body is found from any widget inside it by its object name
    (kBodyName, set in MW's Keywords dock setup). Items act through QAction::triggered,
    so a menu that also compares menu.exec's result is unaffected.
*/
namespace KeywordsPanelMenu {

extern const char *kBodyName;

/*  Append the panel items (with a leading separator when the menu is not empty). */
void AddPanelItems(QMenu *menu, QWidget *from);

/*  "Keywords help", the one help item every menu in the dock ends with: the Keywords
    help page (Docs/keywordshelp.html) in an HtmlWindow. */
void ShowHelp(QWidget *from);

/*  The plain panel menu: the panel items and Keywords help. */
void Show(QWidget *from, const QPoint &globalPos);

}   // namespace KeywordsPanelMenu

#endif // KEYWORDSPANELMENU_H
