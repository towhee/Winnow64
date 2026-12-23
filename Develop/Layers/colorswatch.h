#ifndef COLORSWATCH_H
#define COLORSWATCH_H

#include <QAbstractButton>
#include <QColor>
#include <QPointer>

class QColorDialog;

/*
    A color to click, on the layers' panels. edit() opens the color dialog on it, and the
    color follows the dialog while it is open, so the photo shows what it will look like;
    Cancel puts the one before back.
*/
class ColorSwatch : public QAbstractButton
{
    Q_OBJECT
public:
    ColorSwatch(QSize size, QWidget *parent);
    void setColor(const QColor &c);         // silent
    QColor color() const { return shown; }
    void edit(const QString &title);

signals:
    void edited(const QColor &color);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QColor shown;
    QPointer<QColorDialog> dialog;
};

#endif // COLORSWATCH_H
