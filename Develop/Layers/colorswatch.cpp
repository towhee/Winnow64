#include "Develop/Layers/colorswatch.h"
#include "Develop/Layers/panelparts.h"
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

void ColorSwatch::setColor(const QColor &c, bool isMixed)
{
    if (shown == c && mixed == isMixed) return;
    shown = c;
    mixed = isMixed;
    update();
}

void ColorSwatch::edit(const QString &title)
{
    if (G::isLogger) G::log("ColorSwatch::edit", title);
    if (dialog) { dialog->raise(); dialog->activateWindow(); return; }
    const QColor was = shown;
    const bool several = mixed;
    touched = false;
    dialog = new QColorDialog(was, window());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    connect(dialog, &QColorDialog::currentColorChanged, this, [this](const QColor &c) {
        if (!c.isValid()) return;
        touched = true;
        emit edited(c);
    });
    /* OK to the color it opened with changes nothing in the dialog, but does make several
       one color. */
    connect(dialog, &QDialog::accepted, this, [this, several] {
        if (several && !touched) emit edited(dialog->currentColor());
    });
    connect(dialog, &QDialog::rejected, this, [this, was, several] {
        if (!several) emit edited(was);
        else if (touched) emit canceled();
    });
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
    p.setBrush(mixed ? QBrush(Qt::NoBrush) : QBrush(shown));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    if (!mixed) return;
    p.setPen(G::textColor);
    p.drawText(rect(), Qt::AlignCenter, PanelParts::Mixed());
}
