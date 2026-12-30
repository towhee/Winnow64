#ifndef COLORSWATCH_H
#define COLORSWATCH_H

#include <QAbstractButton>
#include <QColor>
#include <QPointer>

class QColorDialog;

/*
    A color to click, on the layers' panels. edit() opens a popup of the sampled, kept and
    recent colors (Develop/Samples/colorpopup.h), which also leads to a color from the
    photo and to the color dialog. The color follows the dialog while it is open, so the
    photo shows what it will look like; Cancel puts the one before back.

    It may stand for several colors that differ, and then says "Mixed". Which ones those
    were it does not know, so Cancel asks for them back (canceled).
*/
class ColorSwatch : public QAbstractButton
{
    Q_OBJECT
public:
    ColorSwatch(QSize size, QWidget *parent);
    void setColor(const QColor &c, bool mixed = false);        // silent
    QColor color() const { return shown; }
    void edit(const QString &title);

signals:
    void edited(const QColor &color);
    void canceled();                        // of several: each its own again

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void editInDialog(const QString &title);
    void take(const QColor &color);         // chosen outright: no dialog to cancel

    QColor shown;
    bool mixed = false;
    bool touched = false;                   // a color was chosen in the open dialog
    QPointer<QColorDialog> dialog;
};

#endif // COLORSWATCH_H
