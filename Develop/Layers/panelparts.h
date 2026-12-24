#ifndef PANELPARTS_H
#define PANELPARTS_H

#include "Main/global.h"
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QLabel>
#include <QCheckBox>
#include <cmath>

/* What the layer panels are built from (LayerPanel, DrawingPanel, ShapePanel). */
namespace PanelParts {

inline QLabel *Caption(const QString &text, QWidget *parent)
{
    QLabel *l = new QLabel(text, parent);
    l->setStyleSheet(G::labelCss(G::textColor));
    return l;
}

/* What a row says when what it stands for differs. */
inline QString Mixed()
{
    return QObject::tr("Mixed");
}

/* A number, or "Mixed" while it stands for several that differ: what is typed over that is
   for all of them. */
class NumberBox : public QDoubleSpinBox
{
public:
    NumberBox(double min, double max, int decimals, QWidget *parent)
        : QDoubleSpinBox(parent), least(min)
    {
        setDecimals(decimals);
        setRange(min, max);
    }
    /* The word is what is shown at the smallest value there is, so one is made for it. To
       be called where valueChanged is not listened to. */
    void setNumber(double v, bool mixed)
    {
        setSpecialValueText(mixed ? Mixed() : QString());
        setMinimum(mixed ? least - std::pow(10.0, -decimals()) : least);
        setValue(mixed ? minimum() : v);
    }
    bool isMixed() const { return !specialValueText().isEmpty() && value() == minimum(); }

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (isMixed() && !event->text().isEmpty() && text() == specialValueText())
            selectAll();
        QDoubleSpinBox::keyPressEvent(event);
    }
    StepEnabled stepEnabled() const override
    {
        return isMixed() ? StepEnabled(StepNone) : QDoubleSpinBox::stepEnabled();
    }

private:
    double least;
};

/* A tick, or a dash while it stands for several that differ: a click then ticks it. */
inline void SetTick(QCheckBox *box, bool on, bool mixed)
{
    box->setTristate(mixed);
    box->setCheckState(mixed ? Qt::PartiallyChecked : on ? Qt::Checked : Qt::Unchecked);
}

/* A number to type, wide enough for `widest`. It is used once it is whole, not at every
   digit. */
inline NumberBox *Number(QWidget *parent, double min, double max, int decimals,
                              const QString &suffix, const QString &tip,
                              const QString &widest)
{
    NumberBox *s = new NumberBox(min, max, decimals, parent);
    s->setSuffix(suffix);
    s->setToolTip(tip);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setKeyboardTracking(false);
    s->setMinimumWidth(s->fontMetrics().horizontalAdvance(widest) + 16);
    return s;
}

} // namespace PanelParts

#endif // PANELPARTS_H
