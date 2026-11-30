#ifndef CAMERAMATCHSHEET_H
#define CAMERAMATCHSHEET_H

#include <QAtomicInt>
#include <QDialog>
#include <QList>
#include <QStringList>

#include "Develop/CameraMatch/cameramatchrunner.h"

class QLabel;
class QProgressBar;
class QPushButton;
class QTreeWidget;

/*
    THE CAMERA MATCH SHEET -- greycard trial C4 (notes/GreycardPlan.md 4.1.1, UI): opened
    from "Fit camera look..." at the foot of the Profile row's dropdown, which is offered
    only while the greycard trials are on.

    It surveys the raws in view (the filtered thumbnails of the folders or catalog query
    loaded), lists one row per body x picture style -- frames, how many were left out
    for an adaptive tone setting, what is already fitted -- with an action per row (Fit,
    Borrow from another body's fit of the style, Skip), and runs the chosen rows one
    after another on a worker thread, with progress in the sheet and a result line a
    row ("Fitted on 38 frames: dE 0.0131 held out (Winnow Standard 0.0154)").

    Modeless and kept for the session: closing it while a fit runs only hides it, and it
    comes back when the run ends. The profiles land in CameraProfileStore::
    cameraMatchRoot() and the store is rescanned, so they appear in the Profile row at
    once; the A/B is that row, by hover.

    No Q_OBJECT: lambdas carry every connection and the worker's results come back by
    QMetaObject::invokeMethod, so the class needs no moc.
*/
class CameraMatchSheet : public QDialog
{
public:
    /* Show the sheet for these raws (any other files are ignored). Re-surveys only
       when idle and the set has changed. */
    static void Open(QWidget *parent, const QStringList &paths);

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    explicit CameraMatchSheet(QWidget *parent);
    void startSurvey(const QStringList &paths);
    void showGroups(const QList<CameraMatch::Group> &groups);
    void startFit();
    void showOutcome(int row, const CameraMatch::Outcome &o);
    void runEnded(bool stopped);
    void setProgress(int done, int total, const QString &what);
    void setBusy(bool busy);

    QLabel *intro = nullptr;
    QTreeWidget *tree = nullptr;
    QProgressBar *bar = nullptr;
    QLabel *status = nullptr;
    QPushButton *fitButton = nullptr;
    QPushButton *stopButton = nullptr;
    QPushButton *closeButton = nullptr;

    QStringList surveyed;
    QList<CameraMatch::Group> groups;
    QAtomicInt abortFlag;
    bool busy = false;
    bool hiddenWhileBusy = false;
};

#endif // CAMERAMATCHSHEET_H
