#ifndef RESIZEGRIP_H
#define RESIZEGRIP_H

#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QWidget>

#include <algorithm>

#include "Main/global.h"

/*
    A HEIGHT GRIP: a thin bar under a widget that the user drags to make that widget
    taller or shorter. It sets the target's FIXED height, so the space a drag gives or
    takes comes from the stretchy widget lower in the same layout (the Keywords dock's
    Keyword list), never from a neighbour above it -- which is what a QSplitter handle
    would do, and what made the Shelf seem to share its space with the tags.

    The height persists under settingsKey and is restored by the constructor.

    No _Q_OBJECT: no signals or slots, so no moc; header-only.
*/
class ResizeGrip : public QWidget
{
public:
    ResizeGrip(QWidget *target, const QString &settingsKey, int defaultHeight,
               int minHeight, int maxHeight, QWidget *parent)
        : QWidget(parent), target(target), key(settingsKey),
          minH(minHeight), maxH(maxHeight)
    {
        setFixedHeight(8);
        setCursor(Qt::SizeVerCursor);
        setToolTip("Drag to resize");
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setAttribute(Qt::WA_TranslucentBackground);
        int h = defaultHeight;
        if (G::settings && G::settings->contains(key))
            h = G::settings->value(key).toInt();
        target->setFixedHeight(std::clamp(h, minH, maxH));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setPen(QPen(G::disabledColor, 1));
        const int cx = width() / 2, cy = height() / 2;
        p.drawLine(cx - 14, cy - 1, cx + 14, cy - 1);
        p.drawLine(cx - 14, cy + 2, cx + 14, cy + 2);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return;
        pressY = event->globalPosition().toPoint().y();
        startH = target->height();
        pressing = true;
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!pressing) return;
        const int dy = event->globalPosition().toPoint().y() - pressY;
        target->setFixedHeight(std::clamp(startH + dy, minH, maxH));
    }

    void mouseReleaseEvent(QMouseEvent *) override
    {
        if (!pressing) return;
        pressing = false;
        if (G::settings) G::settings->setValue(key, target->height());
    }

private:
    QWidget *target;
    QString key;
    int minH, maxH;
    int pressY = 0;
    int startH = 0;
    bool pressing = false;
};

#endif // RESIZEGRIP_H
