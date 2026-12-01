#ifndef WAVEFORMVIEW_H
#define WAVEFORMVIEW_H

#include <QImage>
#include <QWidget>
#include <cstring>
#include <memory>

/*
    A luma WAVEFORM and an RGB PARADE of the image shown in the loupe (from greycard's
    trial F2, adopted 2026-11-30; Documentation.md 11.20.5). Shown in the vectorscope's
    slot of the scopes strip when chosen from its right-click menu
    (ScopesView::setScopeSlot); session state, so the persisted strip layout is
    untouched.

    x is the picture's x, y the level (black at the bottom); a cell's brightness is the
    log of how many samples fall there. The parade is the same per channel, R G B side
    by side. Filled by MW::updateDevelopScopes from the same strided sample as the
    histogram, only while shown.
*/
struct WaveData
{
    static constexpr int Cols = 256;        // picture x, quantised
    static constexpr int Levels = 128;      // 0..255 halved
    quint32 w[4][Cols][Levels];             // 0 R, 1 G, 2 B, 3 luma

    void clear() { std::memset(w, 0, sizeof(w)); }
};

class QMenu;

class WaveformView : public QWidget
{
    Q_OBJECT
public:
    enum Mode { Luma = 0, Parade = 1 };
    explicit WaveformView(QWidget *parent = nullptr);
    void setMode(Mode m);
    Mode mode() const { return curMode; }
    void setData(const WaveData &d);
    void clear();
    QSize sizeHint() const override;

signals:
    /* Right-click: the receiver (ScopesView) adds the slot choices, MW the layouts. */
    void menuRequested(QMenu *menu, QPoint globalPos);

protected:
    void paintEvent(QPaintEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    void rebuild();
    QImage img;                 // Cols (x3 for the parade) x Levels, built on setData
    std::unique_ptr<WaveData> data;   // last data, kept to rebuild on a mode change
    bool hasData = false;
    Mode curMode = Luma;
};

#endif // WAVEFORMVIEW_H
