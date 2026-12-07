#ifndef RIGHTEDGEPIN_H
#define RIGHTEDGEPIN_H

#include <QEvent>
#include <QMargins>
#include <QObject>
#include <QWidget>

/*
    PINS A WIDGET TO THE RIGHT EDGE OF A BAR, outside the bar's layout (the status bar's
    right end: the thumbnail sizer and the workspace history arrows).

    As a QStatusBar permanent widget the thumbnail sizer wandered across the bar while
    Winnow opened: the bar re-lays out its widgets whenever one changes width (the
    progress bar is resized to the space left, labels fill in), and while their minimum
    widths overflow the bar the permanent group is pushed around with them.

    So the widget is a plain child of the bar, placed by hand offset px in from the right
    edge and centered vertically, on every resize of the bar. The bar's right contents
    margin reserves its width (sizeHint at pin time), so the bar's own layout never puts
    anything under it. The pin is owned by the widget.
*/
class RightEdgePin : public QObject
{
public:
    static void Pin(QWidget *widget, QWidget *bar, int offset)
    {
        new RightEdgePin(widget, bar, offset);
    }

protected:
    bool eventFilter(QObject *obj, QEvent *event) override
    {
        const QEvent::Type t = event->type();
        if (obj == bar && (t == QEvent::Resize || t == QEvent::Show)) Place();
        return QObject::eventFilter(obj, event);
    }

private:
    RightEdgePin(QWidget *widget, QWidget *bar, int offset)
        : QObject(widget), widget(widget), bar(bar), offset(offset)
    {
        widget->setParent(bar);
        QMargins m = bar->contentsMargins();
        m.setRight(m.right() + widget->sizeHint().width() + 2 * offset);
        bar->setContentsMargins(m);
        bar->installEventFilter(this);
        widget->show();
        Place();
    }

    void Place()
    {
        const QSize s = widget->sizeHint();
        widget->setGeometry(bar->width() - offset - s.width(),
                            (bar->height() - s.height()) / 2,
                            s.width(), s.height());
        widget->raise();
    }

    QWidget *widget;
    QWidget *bar;
    int offset;
};

#endif // RIGHTEDGEPIN_H
