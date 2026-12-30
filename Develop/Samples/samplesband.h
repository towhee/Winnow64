#ifndef SAMPLESBAND_H
#define SAMPLESBAND_H

#include "Develop/Samples/colorsamples.h"
#include <QWidget>

class BarBtn;
class ChipStrip;
class QLabel;
class QPushButton;

/*
    THE SAMPLES BAND of the Develop dock, under the Scopes strip and built like it: a
    header that folds it (arrow, caption, dropper, menu), then the numbered points of this
    photo, a rule, the colors without a place, and the numbers of the one that is lit.

    It shows ColorSamples and changes nothing itself but which chip is lit. The menus need
    the rest of Develop, so MW builds them (Main/mwsamples.cpp).
*/
class SamplesBand : public QWidget
{
    Q_OBJECT
public:
    explicit SamplesBand(ColorSamples *samples, QWidget *parent = nullptr);
    void setExpanded(bool on);
    bool isExpanded() const { return expanded; }
    void setArmed(bool on);
    /* Reading other apps' windows is not allowed: say so, with the way to allow it. */
    void setScreenBlocked(bool on);

signals:
    void samplerClicked();
    void settingsWanted();
    void expandToggled(bool expanded);                  // the USER folded or opened it
    void menuRequested(QPoint globalPos);
    void sampleMenuRequested(ColorSamples::Kind kind, int id, QPoint globalPos);

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void refresh();
    void toggleExpanded();

    ColorSamples *samples;
    QWidget *headerBand = nullptr;
    BarBtn *collapseBtn = nullptr;
    BarBtn *dropBtn = nullptr;
    BarBtn *menuBtn = nullptr;
    QWidget *body = nullptr;
    ChipStrip *chips = nullptr;
    QLabel *readout = nullptr;
    QWidget *blocked = nullptr;
    bool expanded = true;
};

#endif // SAMPLESBAND_H
