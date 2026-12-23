#include "Develop/Layers/colorswatch.h"
#include "Main/global.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif
#include <QColorDialog>
#include <QPainter>

ColorSwatch::ColorSwatch(QSize size, QWidget *parent) : QAbstractButton(parent)
{
    setFixedSize(size);
    setFocusPolicy(Qt::NoFocus);                // Return and Esc stay the canvas tool's
    setAttribute(Qt::WA_Hover);
}

void ColorSwatch::setColor(const QColor &c)
{
    if (shown == c) return;
    shown = c;
    update();
}

void ColorSwatch::edit(const QString &title)
{
    if (G::isLogger) G::log("ColorSwatch::edit", title);
    if (dialog) { dialog->raise(); dialog->activateWindow(); return; }
    const QColor was = shown;
    dialog = new QColorDialog(was, window());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    connect(dialog, &QColorDialog::currentColorChanged, this, [this](const QColor &c) {
        if (c.isValid()) emit edited(c);
    });
    connect(dialog, &QDialog::rejected, this, [this, was] { emit edited(was); });
#ifdef Q_OS_WIN
    Win::setTitleBarColor(dialog->winId(), G::backgroundColor);
#endif
    dialog->open();
}

void ColorSwatch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!isEnabled()) p.setOpacity(0.35);
    p.setPen(QPen(isEnabled() && underMouse() ? G::appleBlue : QColor(128, 128, 128), 1.0));
    p.setBrush(shown);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
}
