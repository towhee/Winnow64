#include "Develop/Samples/colorpopup.h"
#include "Develop/Samples/chipstrip.h"
#include "Main/global.h"

#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

ColorPopup::ColorPopup(const QString &title, QWidget *parent)
    : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint)
{
    if (G::isLogger) G::log("ColorPopup::ColorPopup", title);
    setObjectName("colorPopup");
    setAttribute(Qt::WA_DeleteOnClose);
    setStyleSheet("QFrame#colorPopup { border: 1px solid gray; }");
    QVBoxLayout *l = new QVBoxLayout(this);
    l->setContentsMargins(14, 12, 14, 14);
    l->setSpacing(8);
    const int pt = G::strFontSize.toInt();
    QLabel *head = new QLabel(title, this);
    head->setStyleSheet(G::labelCss(G::header2Color, pt));
    l->addWidget(head);

    constexpr int kWide = 10 * 30 - 6;              // ten chips
    auto section = [&](const QString &caption, const QVector<ChipStrip::Chip> &chips) {
        if (chips.isEmpty()) return;
        l->addSpacing(2);
        QLabel *c = new QLabel(caption, this);
        c->setStyleSheet(G::labelCss(G::textColor, pt));
        l->addWidget(c);
        ChipStrip *strip = new ChipStrip(this);
        strip->setFixedWidth(kWide);
        strip->setChips(chips);
        connect(strip, &ChipStrip::clicked, this,
                [this](ColorSamples::Kind, int, const QColor &color) {
            close();
            emit chosen(color);
        });
        l->addWidget(strip);
    };
    section(tr("Samples on this photo"), ChipStrip::pointChips());
    section(tr("Sampled colors"), ChipStrip::colorChips());
    QVector<ChipStrip::Chip> recent;
    if (const ColorSamples *all = ColorSamples::instance())
        for (const QColor &c : all->recent()) {
            ChipStrip::Chip chip;
            chip.color = c;
            chip.tip = tr("Used before: %1").arg(c.name());
            recent << chip;
        }
    section(tr("Recent"), recent);

    l->addSpacing(4);
    auto button = [&](const QString &text, const QString &tip, void (ColorPopup::*what)()) {
        QPushButton *b = new QPushButton(text, this);
        b->setToolTip(tip);
        b->setMinimumWidth(kWide);
        connect(b, &QPushButton::clicked, this, [this, what] { close(); emit (this->*what)(); });
        l->addWidget(b);
    };
    button(tr("Pick From Photo"), tr("Take the color of the next place you click on the "
                                     "photo, or of the next sample you click in the "
                                     "Sample Details window."), &ColorPopup::pickWanted);
    button(tr("More Colors..."), tr("Choose any color."), &ColorPopup::dialogWanted);
}

void ColorPopup::openAt(QWidget *button)
{
    adjustSize();
    QPoint at = button->mapToGlobal(QPoint(0, button->height() + 4));
    if (const QScreen *s = button->screen()) {
        const QRect g = s->availableGeometry();
        if (at.y() + height() > g.bottom())
            at.setY(button->mapToGlobal(QPoint(0, 0)).y() - 4 - height());
        at.setX(qBound(g.left() + 4, at.x(), qMax(g.left() + 4, g.right() - width() - 4)));
        at.setY(qMax(g.top() + 4, at.y()));
    }
    move(at);
    show();
}
