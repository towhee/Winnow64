#include "Develop/Samples/chipstrip.h"
#include "Main/global.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

namespace {

constexpr int kChip = 24;
constexpr int kGap = 6;
constexpr int kApart = 10;              // more, where another group starts

QString numbers(const float rgb[3])
{
    int v[6];
    ColorSampling::values(rgb, v);
    return QString("R %1  G %2  B %3    H %4  S %5  L %6")
        .arg(v[0]).arg(v[1]).arg(v[2]).arg(v[3]).arg(v[4]).arg(v[5]);
}

}   // namespace

ChipStrip::ChipStrip(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setFocusPolicy(Qt::NoFocus);                // Return and Esc stay the canvas tool's
    setMouseTracking(true);
}

QVector<ChipStrip::Chip> ChipStrip::pointChips()
{
    QVector<Chip> out;
    const ColorSamples *all = ColorSamples::instance();
    if (!all) return out;
    for (const ColorSample &s : all->points()) {
        Chip c;
        c.kind = ColorSamples::Point;
        c.id = s.number;
        c.color = ColorSamples::toColor(s.now);
        c.label = QString::number(s.number);
        c.tip = tr("Point %1").arg(s.number) + "    " + numbers(s.now);
        if (!s.inFrame)
            c.tip += "\n" + tr("It is outside the crop, so this is the last color it had.");
        c.dim = !s.inFrame;
        c.lit = all->selectedKind() == ColorSamples::Point && all->selectedId() == s.number;
        out << c;
    }
    return out;
}

QVector<ChipStrip::Chip> ChipStrip::colorChips(bool keptOnly)
{
    QVector<Chip> out;
    const ColorSamples *all = ColorSamples::instance();
    if (!all) return out;
    for (const ColorSamples::Color &k : all->colors()) {
        if (keptOnly && !k.keptId) continue;
        Chip c;
        c.kind = ColorSamples::Loose;
        c.id = k.id;
        c.color = ColorSamples::toColor(k.rgb);
        c.tip = numbers(k.rgb);
        c.loose = !k.keptId;
        if (c.loose)
            c.tip += "\n" + tr("Not kept: it is gone when Winnow quits. Right-click to "
                               "keep it.");
        c.lit = all->selectedKind() == ColorSamples::Loose && all->selectedId() == k.id;
        out << c;
    }
    return out;
}

void ChipStrip::setChips(const QVector<Chip> &chips)
{
    list = chips;
    place();
    update();
}

void ChipStrip::place()
{
    rects.clear();
    int x = 0, y = 0;
    for (const Chip &c : std::as_const(list)) {
        if (c.apart && x > 0) x += kApart;
        if (x > 0 && x + kChip > width()) { x = 0; y += kChip + kGap; }
        rects << QRect(x, y, kChip, kChip);
        x += kChip + kGap;
    }
    const int h = list.isEmpty() ? 0 : y + kChip;
    if (h != height() || minimumHeight() != h) setFixedHeight(h);
}

int ChipStrip::at(QPoint pos) const
{
    for (int k = 0; k < rects.size(); ++k) if (rects.at(k).contains(pos)) return k;
    return -1;
}

void ChipStrip::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!isEnabled()) p.setOpacity(0.35);
    QFont f = font();
    f.setBold(true);
    p.setFont(f);
    for (int k = 0; k < list.size() && k < rects.size(); ++k) {
        const Chip &c = list.at(k);
        const QRect r = rects.at(k);
        if (c.apart && r.x() > 0) {
            p.setPen(QPen(QColor(128, 128, 128, 140), 1.0));
            const double x = r.x() - (kGap + kApart) / 2.0;
            p.drawLine(QPointF(x, r.top() + 2), QPointF(x, r.bottom() - 1));
        }
        QPen edge(c.lit ? G::appleBlue : QColor(128, 128, 128), c.lit ? 2.5 : 1.0);
        if (c.loose && !c.lit) edge.setStyle(Qt::DashLine);
        p.setPen(edge);
        QColor fill = c.color;
        if (c.dim) fill.setAlpha(90);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(r).adjusted(1.5, 1.5, -1.5, -1.5), 4, 4);
        if (c.label.isEmpty()) continue;
        const bool light = qGray(c.color.rgb()) > 128 && !c.dim;
        p.setPen(light ? QColor(0, 0, 0, 220) : QColor(255, 255, 255, 235));
        p.drawText(r, Qt::AlignCenter, c.label);
    }
}

void ChipStrip::mousePressEvent(QMouseEvent *event)
{
    const int k = at(event->position().toPoint());
    if (k < 0) { event->ignore(); return; }
    if (event->button() == Qt::LeftButton)
        emit clicked(list.at(k).kind, list.at(k).id, list.at(k).color);
}

void ChipStrip::mouseMoveEvent(QMouseEvent *event)
{
    setCursor(at(event->position().toPoint()) >= 0 ? Qt::PointingHandCursor
                                                   : Qt::ArrowCursor);
}

void ChipStrip::contextMenuEvent(QContextMenuEvent *event)
{
    const int k = at(event->pos());
    if (k < 0) { event->ignore(); return; }
    event->accept();
    emit menuWanted(list.at(k).kind, list.at(k).id, event->globalPos());
}

bool ChipStrip::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const int k = at(help->pos());
        if (k >= 0) QToolTip::showText(help->globalPos(), list.at(k).tip, this, rects.at(k));
        else        QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}
