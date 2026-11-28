#include "Develop/Scopes/waveformview.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QPainter>
#include <cmath>

WaveformView::WaveformView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(60, 60);
}

void WaveformView::setMode(Mode m)
{
    if (curMode == m) return;
    curMode = m;
    rebuild();
}

void WaveformView::setData(const WaveData &d)
{
    if (!data) data = std::make_unique<WaveData>();
    std::memcpy(data->w, d.w, sizeof(d.w));
    hasData = true;
    rebuild();
}

void WaveformView::clear()
{
    hasData = false;
    img = QImage();
    update();
}

void WaveformView::rebuild()
{
/*
    One image cell per (column, level). Brightness is log(1 + n) over log(1 + the
    busiest cell's n), so a few samples still show and a flat sky does not saturate the
    whole trace. Luma in white; the parade's panels in their channel's color.
*/
    if (!hasData || !data) { img = QImage(); update(); return; }
    const int C = WaveData::Cols, L = WaveData::Levels;
    const bool parade = curMode == Parade;
    const int panels = parade ? 3 : 1;
    img = QImage(C * panels, L, QImage::Format_RGB32);
    img.fill(QColor(20, 20, 20));
    const QRgb tint[4] = {qRgb(255, 70, 70), qRgb(80, 255, 80), qRgb(100, 140, 255),
                          qRgb(235, 235, 235)};
    for (int p = 0; p < panels; ++p) {
        const int ch = parade ? p : 3;
        quint32 peak = 1;
        for (int x = 0; x < C; ++x)
            for (int v = 0; v < L; ++v) peak = qMax(peak, data->w[ch][x][v]);
        const double norm = 1.0 / std::log1p(double(peak));
        for (int x = 0; x < C; ++x)
            for (int v = 0; v < L; ++v) {
                const quint32 n = data->w[ch][x][v];
                if (!n) continue;
                const double a = 0.25 + 0.75 * std::log1p(double(n)) * norm;
                const QRgb t = tint[ch];
                img.setPixel(p * C + x, L - 1 - v,
                             qRgb(int(qRed(t) * a), int(qGreen(t) * a), int(qBlue(t) * a)));
            }
    }
    update();
}

void WaveformView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QRect r = rect();
    p.fillRect(r, QColor(20, 20, 20));
    if (img.isNull()) return;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(r, img);
    /* Graticule: 0, 25, 50, 75 and 100% of the level. */
    p.setPen(QPen(QColor(255, 255, 255, 40), 1));
    for (int q = 0; q <= 4; ++q) {
        const int y = r.top() + qRound((r.height() - 1) * (1.0 - q / 4.0));
        p.drawLine(r.left(), y, r.right(), y);
    }
    if (curMode == Parade) {
        p.setPen(QPen(QColor(255, 255, 255, 70), 1));
        for (int k = 1; k < 3; ++k) {
            const int x = r.left() + r.width() * k / 3;
            p.drawLine(x, r.top(), x, r.bottom());
        }
    }
}

void WaveformView::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    event->accept();
    emit menuRequested(&menu, event->globalPos());
}

void WaveformView::mouseDoubleClickEvent(QMouseEvent *event)
{
    event->accept();        // do not un/redock the dock
}

QSize WaveformView::sizeHint() const
{
    return QSize(200, 160);
}
