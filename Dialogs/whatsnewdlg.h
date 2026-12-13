#ifndef WHATSNEWDLG_H
#define WHATSNEWDLG_H

#include <QDialog>

class QTextBrowser;

/*
    "What's new" -- the release notes of the running version, read from the resource
    compiled from packaging/changes/<WINNOW_VERSION_LABEL>.md (CMakeLists.txt,
    :/whatsnew).

    Shown non-modally on the first launch after an update (MW::checkVersionChange), so
    it never blocks the window the user expects to see, and from Help > What's new.
    `updated` picks the heading: "Winnow has been updated to X" or "What's new in X".
*/
class WhatsNewDlg : public QDialog
{
    Q_OBJECT

public:
    WhatsNewDlg(const QString &version, bool updated, QString &css,
                QWidget *parent = nullptr);

    /* The release notes, or an empty string when the build has none. */
    static QString notesMarkdown();

protected:
    void showEvent(QShowEvent *event) override;

private:
    QString &css;
};

#endif // WHATSNEWDLG_H
