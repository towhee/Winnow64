#ifndef FINDBAR_H
#define FINDBAR_H

#include <QtWidgets>

/*
    FindBar -- the "Find" row at the top of the help windows (HtmlWindow), the
    diagnostics reports (ReportDialog) and the Winnow Shortcuts window
    (MW::helpShortcuts). Two modes:

    DOCUMENT (built with a target QTextEdit/QTextBrowser): the bar searches the
    target itself. Every hit is highlighted (G::findMatchColor), the current one
    brighter (G::findCurrentColor) and scrolled into view; the status reads
    "3 of 12" or "No matches". Enter / Shift+Enter and the up/down buttons step and
    wrap. The window binds Cmd/Ctrl+F to focusFind(), FindNext / FindPrevious to
    step(+1 / -1), and calls refresh() after replacing the target's content (a new
    document drops the highlights).

    FILTER (no target): the bar only emits findChanged(text) on every edit; the
    window filters (filterTree) and reports back with setStatus. No step buttons.

    Esc in the field clears it.
*/

class FindBar : public QWidget
{
    Q_OBJECT
public:
    explicit FindBar(QTextEdit *target = nullptr, QWidget *parent = nullptr);
    QString text() const;
    void setStatus(const QString &status);
    void setFieldToolTip(const QString &tip);
    void focusFind();
    void step(int direction);       // document mode: +1 next, -1 previous, wraps
    void refresh();                 // document mode: search the target again

    /*  Hides every row of tree that does not match text and returns the number of
        leaf rows left showing. Each whitespace-separated word must appear somewhere
        in the row or in its parent rows (any column, any case), so "develop mask"
        finds the mask rows of the Develop section. Empty text shows everything. */
    static int filterTree(QTreeWidget *tree, const QString &text);

signals:
    void findChanged(const QString &text);
    void findNext();
    void findPrevious();

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    void find(const QString &text);
    void showMatches();

    QLineEdit *edit;
    QLabel *statusLabel;
    QTextEdit *target;
    QList<QTextCursor> matches;     // hits in document order
    int currentMatch = -1;          // index into matches, -1 = none
};

#endif // FINDBAR_H
