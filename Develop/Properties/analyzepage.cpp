#include "Develop/Properties/analyzepage.h"
#include "Develop/Properties/analyzewheel.h"
#include "Develop/Samples/colorsamples.h"
#include "Main/global.h"

#include <QApplication>
#include <QClipboard>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>

namespace {

constexpr int kWheel = 320;             // as wide as this, where the panel is
constexpr int kPad = 10;
constexpr int kNameWidth = 76;          // the number or "Color", and its chip

}   // namespace

AnalyzePage::AnalyzePage(QWidget *parent) : QWidget(parent)
{
    if (G::isLogger) G::log("AnalyzePage::AnalyzePage");
    setAttribute(Qt::WA_TranslucentBackground);
    wheel = new AnalyzeWheel(this);
    auto button = [this](const QString &text, const QString &tip) {
        QPushButton *b = new QPushButton(text, this);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    sampleBtn = button(tr("Sample"), tr("Click the photo to leave numbered points.  (C)"));
    copyBtn = button(tr("Copy"), tr("Copy the table, to paste into a spreadsheet."));
    clearBtn = button(tr("Clear Points"), tr("Remove every point from this photo."));
    connect(sampleBtn, &QPushButton::clicked, this, &AnalyzePage::samplerClicked);
    connect(copyBtn, &QPushButton::clicked, this, [] {
        if (const ColorSamples *all = ColorSamples::instance())
            QApplication::clipboard()->setText(all->tableText());
    });
    connect(clearBtn, &QPushButton::clicked, this, [] {
        if (ColorSamples *all = ColorSamples::instance()) all->clearPoints();
    });
    if (ColorSamples *all = ColorSamples::instance())
        connect(all, &ColorSamples::changed, this, &AnalyzePage::refresh);
    asked = heightFor();
    refresh();
}

int AnalyzePage::rowHeight() const { return fontMetrics().height() + 8; }

int AnalyzePage::rowCount() const
{
    const ColorSamples *all = ColorSamples::instance();
    return all ? int(all->points().size() + all->colors().size()) : 0;
}

int AnalyzePage::tableTop() const { return kPad + wheel->height() + kPad; }

int AnalyzePage::heightFor() const
{
    const int side = width() > 100 ? qMin(kWheel, width() - 2 * kPad) : kWheel;
    /* The column titles, or one line that says how to begin. */
    return kPad + side + kPad + rowHeight() * (1 + rowCount()) + kPad
           + sampleBtn->sizeHint().height() + kPad;
}

void AnalyzePage::setArmed(bool on)
{
    sampleBtn->setText(on ? tr("Stop") : tr("Sample"));
}

void AnalyzePage::place()
{
    const int side = qMax(100, qMin(kWheel, width() - 2 * kPad));
    wheel->setGeometry((width() - side) / 2, kPad, side, side);
    const int y = tableTop() + rowHeight() * (1 + rowCount()) + kPad;
    int wide = 2 * kPad;
    for (const QPushButton *b : {sampleBtn, copyBtn, clearBtn}) wide += b->sizeHint().width();
    int x = qMax(0, (width() - wide) / 2);
    for (QPushButton *b : {sampleBtn, copyBtn, clearBtn}) {
        b->setGeometry(QRect(QPoint(x, y), b->sizeHint()));
        x += b->width() + kPad;
    }
    const int want = heightFor();
    if (want == asked) return;
    asked = want;
    emit heightWanted(want);
}

void AnalyzePage::refresh()
{
    const ColorSamples *all = ColorSamples::instance();
    copyBtn->setEnabled(rowCount() > 0);
    clearBtn->setEnabled(all && !all->points().isEmpty());
    place();
    wheel->update();
    update();
}

void AnalyzePage::paintEvent(QPaintEvent *)
{
    const ColorSamples *all = ColorSamples::instance();
    if (!all) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor text = isEnabled() ? G::textColor : G::disabledColor;
    const int rh = rowHeight();
    int y = tableTop();
    if (rowCount() == 0) {
        p.setPen(text);
        p.drawText(QRect(kPad, y, width() - 2 * kPad, rh), Qt::AlignCenter,
                   tr("Press C, then click colors on the photo."));
        return;
    }
    const int left = kPad;
    const int col = (width() - 2 * kPad - kNameWidth) / 6;
    auto cell = [&](int k, const QString &s) {
        p.drawText(QRect(left + kNameWidth + k * col, y, col - 6, rh),
                   Qt::AlignRight | Qt::AlignVCenter, s);
    };
    static const char *const kTitle[6] = {"R", "G", "B", "H", "S", "L"};
    p.setPen(text);
    QFont plain = font(), bold = font();
    bold.setBold(true);
    p.setFont(bold);
    for (int k = 0; k < 6; ++k) cell(k, kTitle[k]);
    p.setFont(plain);
    y += rh;
    auto row = [&](const QString &name, const float rgb[3], bool lit) {
        if (lit) {
            p.setPen(Qt::NoPen);
            p.setBrush(G::withAlpha(G::appleBlue, 110));
            p.drawRoundedRect(QRect(left - 4, y, width() - 2 * left + 8, rh), 3, 3);
        }
        p.setPen(QPen(QColor(128, 128, 128), 1.0));
        p.setBrush(ColorSamples::toColor(rgb));
        p.drawRoundedRect(QRectF(left + 0.5, y + 4.5, rh - 9, rh - 9), 3, 3);
        p.setPen(text);
        p.drawText(QRect(left + rh, y, kNameWidth - rh, rh),
                   Qt::AlignLeft | Qt::AlignVCenter, name);
        int v[6];
        ColorSampling::values(rgb, v);
        for (int k = 0; k < 6; ++k) cell(k, QString::number(v[k]));
        y += rh;
    };
    for (const ColorSample &s : all->points())
        row(QString::number(s.number), s.now,
            all->selectedKind() == ColorSamples::Point && all->selectedId() == s.number);
    for (const ColorSamples::Color &c : all->colors())
        row(tr("Color"), c.rgb,
            all->selectedKind() == ColorSamples::Loose && all->selectedId() == c.id);
}

void AnalyzePage::mousePressEvent(QMouseEvent *event)
{
    ColorSamples *all = ColorSamples::instance();
    const int y = int(event->position().y()) - tableTop() - rowHeight();
    const int k = y < 0 ? -1 : y / rowHeight();
    if (!all || event->button() != Qt::LeftButton || k < 0 || k >= rowCount()) {
        event->ignore();
        return;
    }
    const int points = int(all->points().size());
    if (k < points) all->select(ColorSamples::Point, all->points().at(k).number);
    else all->select(ColorSamples::Loose, all->colors().at(k - points).id);
}
