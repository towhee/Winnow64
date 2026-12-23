#ifndef PANELPARTS_H
#define PANELPARTS_H

#include "Main/global.h"
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QLabel>

/* What the layer panels are built from (LayerPanel, DrawingPanel, ShapePanel). */
namespace PanelParts {

inline QLabel *Caption(const QString &text, QWidget *parent)
{
    QLabel *l = new QLabel(text, parent);
    l->setStyleSheet(G::labelCss(G::textColor));
    return l;
}

/* A number to type, wide enough for `widest`. It is used once it is whole, not at every
   digit. */
inline QDoubleSpinBox *Number(QWidget *parent, double min, double max, int decimals,
                              const QString &suffix, const QString &tip,
                              const QString &widest)
{
    QDoubleSpinBox *s = new QDoubleSpinBox(parent);
    s->setRange(min, max);
    s->setDecimals(decimals);
    s->setSuffix(suffix);
    s->setToolTip(tip);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setKeyboardTracking(false);
    s->setMinimumWidth(s->fontMetrics().horizontalAdvance(widest) + 16);
    return s;
}

} // namespace PanelParts

#endif // PANELPARTS_H
