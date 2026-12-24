#ifndef PANELPARTS_H
#define PANELPARTS_H

#include "Develop/Properties/paneleditor.h"
#include "Main/global.h"
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QRadioButton>
#include <QVector>
#include <algorithm>
#include <functional>

/*
    WHAT THE LAYER PANELS ARE BUILT FROM (LayerPanel, DrawingPanel, ShapePanel).

    EVERY PARAMETER HAS A ROW OF ITS OWN in a PanelEditor, so that all the captions start
    at one edge and all the values at another: a number is a slider with a box to type in, a
    choice of a few is radio buttons, and one of many is a list.
*/
namespace PanelParts {

/* Where the captions start: under the tool buttons and the layers bar's title. */
inline int Inset()
{
    return G::headerLeftInset + G::subHeaderIndent;
}

inline PanelEditor *Rows(QWidget *parent)
{
    PanelEditor *rows = new PanelEditor(parent);
    rows->setIndentation(Inset());
    return rows;
}

inline QLabel *Caption(const QString &text, QWidget *parent)
{
    QLabel *l = new QLabel(text, parent);
    l->setStyleSheet(G::labelCss(G::textColor));
    return l;
}

/* The line between two groups of rows, clear of the panel's sides: the group rule of the
   other Develop panels. */
class Rule : public QWidget
{
public:
    explicit Rule(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setFixedHeight(G::groupSeparatorWidth);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const int inset = G::groupSeparatorInset;
        QPainter(this).fillRect(rect().adjusted(inset, 0, -inset, 0),
                                G::groupSeparatorColor);
    }
};

/* What a row says when what it stands for differs. */
inline QString Mixed()
{
    return QObject::tr("Mixed");
}

/* A tick, or a dash while it stands for several that differ: a click then ticks it. */
inline void SetTick(QCheckBox *box, bool on, bool mixed)
{
    box->setTristate(mixed);
    box->setCheckState(mixed ? Qt::PartiallyChecked : on ? Qt::Checked : Qt::Unchecked);
}

/* A word that is left out where there is no room for all of it. */
class SpareLabel : public QLabel
{
public:
    explicit SpareLabel(const QString &text, QWidget *parent) : QLabel(text, parent)
    {
        setStyleSheet(G::labelCss(G::textColor));
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (width() >= sizeHint().width()) QLabel::paintEvent(event);
    }
};

/* One of a few. None of them is on while it stands for several that differ, and "Mixed"
   is beside them if the panel is wide enough. */
class Radios : public QWidget
{
public:
    Radios(const QStringList &names, std::function<void(int)> picked)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QHBoxLayout *l = new QHBoxLayout(this);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(0);
        for (const QString &name : names) {
            QRadioButton *b = new QRadioButton(name, this);
            b->setStyleSheet("QRadioButton { background: transparent; }"
                             "QRadioButton:disabled { color: " + G::disabledColor.name() +
                             "; }");
            b->setFocusPolicy(Qt::NoFocus);     // Return and Esc stay the tool's
            const int at = int(buttons.size());
            /* clicked, not toggled: the panel sets it from the layer. */
            connect(b, &QRadioButton::clicked, this, [picked, at] { picked(at); });
            if (at > 0) l->addSpacing(kApart);
            l->addWidget(b);
            buttons << b;
        }
        differ = new SpareLabel(QString(), this);
        differ->setContentsMargins(kApart, 0, 0, 0);
        l->addWidget(differ, 1);
    }
    void setCurrent(int at, bool mixed)
    {
        for (QRadioButton *b : buttons) b->setAutoExclusive(false);     // or one stays on
        for (int i = 0; i < buttons.size(); ++i) buttons[i]->setChecked(!mixed && i == at);
        for (QRadioButton *b : buttons) b->setAutoExclusive(true);
        differ->setText(mixed ? Mixed() : QString());
    }
    QRadioButton *button(int at) const { return buttons.at(at); }

private:
    static constexpr int kApart = 12;
    QVector<QRadioButton *> buttons;
    QLabel *differ = nullptr;
};

/* The layer's Opacity, wherever it is in the panel. */
inline void AddOpacity(PanelEditor *rows, const QString &tip)
{
    rows->addSlider("layerOpacity", QObject::tr("Opacity"), tip, 0, 100);
    rows->setDefault("layerOpacity", 100);
}

/* The parts of the photo's long edge that the sliders of lengths run over. The size a new
   text has, and the outline of a new shape, are about in the middle. */
inline void SetLineRamp(PanelEditor *rows, const QString &key, double longEdge)
{
    rows->setRamp(key, std::max(0.1, longEdge * 0.0002), longEdge * 0.04);
}
inline void SetSizeRamp(PanelEditor *rows, const QString &key, double longEdge)
{
    rows->setRamp(key, std::max(1.0, longEdge * 0.005), longEdge);
}

} // namespace PanelParts

#endif // PANELPARTS_H
