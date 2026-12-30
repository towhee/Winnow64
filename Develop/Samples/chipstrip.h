#ifndef CHIPSTRIP_H
#define CHIPSTRIP_H

#include "Develop/Samples/colorsamples.h"
#include <QWidget>

/*
    A row of color chips to click, wrapping to as many lines as it needs. The Samples band
    and the color buttons' popup are made of these. It holds no colors of its own: the
    owner sets the chips again whenever the list changes.
*/
class ChipStrip : public QWidget
{
    Q_OBJECT
public:
    struct Chip
    {
        ColorSamples::Kind kind = ColorSamples::None;
        int id = 0;
        QColor color;
        QString label;                  // a point's number
        QString tip;
        bool lit = false;
        bool dim = false;               // a point that is cropped away
        bool loose = false;             // not kept: a dashed edge
        bool apart = false;             // a rule before it: another group
    };
    explicit ChipStrip(QWidget *parent = nullptr);
    void setChips(const QVector<Chip> &chips);

    /* The chips every strip makes the same way. */
    static QVector<Chip> pointChips();
    static QVector<Chip> colorChips(bool keptOnly);

signals:
    void clicked(ColorSamples::Kind kind, int id, QColor color);
    void menuWanted(ColorSamples::Kind kind, int id, QPoint globalPos);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void resizeEvent(QResizeEvent *) override { place(); }
    bool event(QEvent *event) override;

private:
    void place();
    int  at(QPoint pos) const;

    QVector<Chip> list;
    QVector<QRect> rects;
};

#endif // CHIPSTRIP_H
