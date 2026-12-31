#ifndef SAMPLEDETAILS_H
#define SAMPLEDETAILS_H

#include "Develop/Samples/colorsamples.h"
#include <QWidget>

class BarBtn;
class QLabel;
class QPushButton;
class QScrollArea;
class SampleWheel;

/*
    The rows of the Sample Details window: a chip, the name, R G B, H S L and a remark for
    every sample. A view of ColorSamples that keeps nothing. Its height follows the number
    of samples; the scroll area it is in does the rest.
*/
class SampleTable : public QWidget
{
    Q_OBJECT
public:
    explicit SampleTable(QWidget *parent = nullptr);
    void refresh();
    int  rowHeight() const;
    int  rows() const;                                  // samples, without the titles

signals:
    void clicked(ColorSamples::Kind kind, int id);
    void menuWanted(ColorSamples::Kind kind, int id, QPoint globalPos);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    int  columnWidth() const;                           // of one number
    bool sampleAt(int y, ColorSamples::Kind &kind, int &id) const;
};

/*
    THE SAMPLE DETAILS WINDOW, from the sampler button's menu: every sample with its
    numbers, all that can be done with one, and the color wheel, which folds.

    It stays on top of Winnow and of other apps, whose colors can be compared with. It is
    not a QDialog, and nothing in it takes the keyboard, so Develop's keys (C, H, Esc) go
    on working while it is the active window (MW::developShortcutIntercept).

    It shows ColorSamples and changes nothing itself: what a click, a button or a menu
    does needs the photo and the rest of Develop, so MW does it (Main/mwsamples.cpp).
*/
class SampleDetails : public QWidget
{
    Q_OBJECT
public:
    explicit SampleDetails(ColorSamples *samples, QWidget *parent);
    void setArmed(bool on);
    /* A color is waited for: say what for. Empty = none. */
    void setWaiting(const QString &name);
    void savePlace() const;

signals:
    void sampleClicked(ColorSamples::Kind kind, int id);
    void samplerClicked();
    void useMenuWanted(QPoint globalPos);               // these are for the lit sample
    void copyMenuWanted(QPoint globalPos);
    void rowMenuWanted(QPoint globalPos);
    void keepClicked();
    void deleteClicked();
    void moreMenuWanted(QPoint globalPos);
    void settingsWanted();                              // the Screen Recording permission
    void shownChanged();                                // the points follow the window
    void closed();                                      // by the user

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void refresh();
    void showWheel(bool on);
    void toggleWheel();
    /* The height is what the content needs, never more: only the width is the user's. */
    void fitHeight();

    ColorSamples *samples;
    QLabel *hint = nullptr;
    QWidget *blocked = nullptr;
    QScrollArea *scroll = nullptr;
    SampleTable *table = nullptr;
    QWidget *wheelHead = nullptr;                       // the line that folds it
    BarBtn *wheelArrow = nullptr;
    SampleWheel *wheel = nullptr;
    QPushButton *sampleBtn = nullptr;
    QPushButton *useBtn = nullptr;
    QPushButton *copyBtn = nullptr;
    QPushButton *keepBtn = nullptr;
    QPushButton *deleteBtn = nullptr;
    QString waiting;
};

#endif // SAMPLEDETAILS_H
