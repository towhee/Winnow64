#include "Develop/Properties/analyzewheel.h"
#include "Develop/Samples/colorsamples.h"
#include "Develop/rangemask.h"
#include "Main/global.h"

#include <QMouseEvent>
#include <QPainter>

namespace {

constexpr float kDark = 0.08f;          // the brightest channel below this is hollow
constexpr double kDot = 9.0;
constexpr double kSmall = 5.0;

bool isDark(const float rgb[3]) { return std::max({rgb[0], rgb[1], rgb[2]}) < kDark; }

}   // namespace

AnalyzeWheel::AnalyzeWheel(QWidget *parent) : HueSatWheel(parent)
{
    discMargin = 12.0f;                 // a dot on the rim stays whole
}

QPointF AnalyzeWheel::placeOf(const float rgb[3]) const
{
    float h, s;
    RangeMask::rgb2hs(qBound(0.0f, rgb[0], 1.0f), qBound(0.0f, rgb[1], 1.0f),
                      qBound(0.0f, rgb[2], 1.0f), h, s);
    return posFor(h, s);
}

void AnalyzeWheel::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!isEnabled()) p.setOpacity(0.35);
    paintDisc(p);
    const ColorSamples *all = ColorSamples::instance();
    if (!all) return;

    auto dot = [&](const QPointF &c, double r, const float rgb[3], bool lit) {
        p.setBrush(isDark(rgb) ? QBrush(Qt::NoBrush)
                               : QBrush(ColorSamples::toColor(rgb)));
        p.setPen(QPen(QColor(0, 0, 0, 200), lit ? 5.0 : 3.5));
        p.drawEllipse(c, r, r);
        p.setPen(QPen(lit ? G::appleBlue : QColor(Qt::white), lit ? 2.5 : 1.5));
        p.drawEllipse(c, r, r);
    };
    const auto litIs = [all](ColorSamples::Kind kind, int id) {
        return all->selectedKind() == kind && all->selectedId() == id;
    };

    for (const ColorSamples::Color &c : all->colors())
        dot(placeOf(c.rgb), kSmall, c.rgb, litIs(ColorSamples::Loose, c.id));
    /* The trails first, so no line crosses a dot. */
    for (const ColorSample &s : all->points()) {
        const QPointF from = placeOf(s.was), to = placeOf(s.now);
        if (QLineF(from, to).length() < 2.0) continue;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 130), 1.6));
        p.drawLine(from, to);
        p.drawEllipse(from, 3.0, 3.0);
    }
    QFont f = font();
    f.setBold(true);
    f.setPixelSize(11);
    p.setFont(f);
    for (const ColorSample &s : all->points()) {
        const QPointF c = placeOf(s.now);
        dot(c, kDot, s.now, litIs(ColorSamples::Point, s.number));
        const bool light = !isDark(s.now) && qGray(ColorSamples::toColor(s.now).rgb()) > 128;
        p.setPen(light || isDark(s.now) ? Qt::black : Qt::white);
        p.drawText(QRectF(c.x() - kDot, c.y() - kDot, 2 * kDot, 2 * kDot),
                   Qt::AlignCenter, QString::number(s.number));
    }
}

void AnalyzeWheel::mousePressEvent(QMouseEvent *event)
{
    ColorSamples *all = ColorSamples::instance();
    if (!all || event->button() != Qt::LeftButton) { event->ignore(); return; }
    /* The nearest dot under the pointer. */
    double best = kDot + 3.0;
    ColorSamples::Kind kind = ColorSamples::None;
    int id = 0;
    auto weigh = [&](const float rgb[3], ColorSamples::Kind k, int n) {
        const double d = QLineF(placeOf(rgb), event->position()).length();
        if (d < best) { best = d; kind = k; id = n; }
    };
    for (const ColorSamples::Color &c : all->colors()) weigh(c.rgb, ColorSamples::Loose, c.id);
    for (const ColorSample &s : all->points()) weigh(s.now, ColorSamples::Point, s.number);
    if (kind != ColorSamples::None) all->select(kind, id);
}
