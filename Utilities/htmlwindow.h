#ifndef HTMLWINDOW_H
#define HTMLWINDOW_H

#include <QtWidgets>

class FindBar;

/*
    HtmlWindow -- a help window: one page of Docs/ at a time, with the path to it at the
    top and the links to the rest of the help at the bottom (Utilities/helpcontents.h).
    A link to another page opens it in the same window, with Back and Forward, so every
    "?" in Winnow leads to the whole of the help. All help, beside Find, searches every
    page and lists the topics found.
*/
class HtmlWindow : public QScrollArea
{
    Q_OBJECT
public:
    /* htmlPath can end in "#name", to open the page at that heading. */
    HtmlWindow(const QString &title,
               const QString &htmlPath,
               const QSize &size = QSize(750, 600),
               const QRect mwRect = QRect(),
               QWidget *parent = nullptr);
    ~HtmlWindow() override;

    // Re-apply the (font-scaled) style to every open help window. Call after
    // G::fontSize changes so already-open help windows track the new app font.
    static void refreshOpenWindows();
protected:
    bool event(QEvent *e) override;
private:
    // One stop on the reader's way through the help.
    struct Place {
        QString page;               // base name in docsDir; empty = the All help results
        QString anchor;             // where to go on it, and the Contents line to mark
        QString find;               // text in the Find field
        int scroll = 0;             // where the reader was when leaving it
        bool isResults() const { return page.isEmpty(); }
    };

    // Build the font-scaled stylesheet from G::fontSize and (re)render the place.
    void applyStyle();
    QString placeHtml() const;
    void linkClicked(const QUrl &url);
    void visit(const Place &place);         // a new place: remembers the current one
    void goBack();
    void goForward();
    void showPlace(const Place &place, bool returning);
    void scrollTo(int y);
    void findChanged(const QString &findText);
    void allHelpChanged(bool on);
    void setResultsStatus();
    void updateButtons();
    void widenToPage();
    static QString pageTitle(const QString &path);

    QTextBrowser *text;
    QString docsDir;                        // where the pages are (":/Docs")
    Place here;                             // what is showing, kept so we can re-render
    QList<Place> backPlaces;
    QList<Place> forwardPlaces;             // the last is the next one forward
    QToolButton *backBtn = nullptr;
    QToolButton *forwardBtn = nullptr;
    QWidget *topRow = nullptr;              // Back, Forward and the Find row
    FindBar *findBar = nullptr;             // Find row above the page (Cmd/Ctrl+F)

    static QList<HtmlWindow*> instances;    // every open help window
};

#endif // HTMLWINDOW_H
