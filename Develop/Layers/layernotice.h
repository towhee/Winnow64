#ifndef LAYERNOTICE_H
#define LAYERNOTICE_H

#include <QWidget>
#include <QString>

class QLabel;
class QPushButton;

/*
    A LINE UNDER THE LAYERS BAR, with what can be done about it:

        "Baked" is out of date: something under it has changed.
                                            [ Hide it ] [ Bake again ]

    A baked layer hides the photo and every layer under it, so an edit there changes
    nothing on screen. This says so wherever in the stack the user is, which the baked
    layer's own panel cannot. It also carries the offer to bake when renders are slow.
    What it says is DevelopProperties' (syncLayerNotice).
*/
class LayerNotice : public QWidget
{
    Q_OBJECT
public:
    explicit LayerNotice(QWidget *parent = nullptr);

    /* An empty text hides it, an empty button text that button. */
    void setNotice(const QString &text, const QString &primary, const QString &secondary);
    void setBusy(bool busy);            // the buttons wait while a bake is being made

signals:
    void chosen(bool primary);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QLabel      *label        = nullptr;
    QPushButton *primaryBtn   = nullptr;
    QPushButton *secondaryBtn = nullptr;
};

#endif // LAYERNOTICE_H
