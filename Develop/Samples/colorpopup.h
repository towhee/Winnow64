#ifndef COLORPOPUP_H
#define COLORPOPUP_H

#include <QColor>
#include <QFrame>

/*
    WHAT A COLOR BUTTON OPENS (ColorSwatch::edit): this photo's samples, the kept colors
    and the last ones used, each a click away, then a color from the photo or the color
    dialog. It closes with any choice, and deletes itself.
*/
class ColorPopup : public QFrame
{
    Q_OBJECT
public:
    explicit ColorPopup(const QString &title, QWidget *parent);
    /* Below button, or above it where there is no room. */
    void openAt(QWidget *button);

signals:
    void chosen(const QColor &color);
    void pickWanted();
    void dialogWanted();
};

#endif // COLORPOPUP_H
