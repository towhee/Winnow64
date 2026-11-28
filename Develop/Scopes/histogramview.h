#ifndef HISTOGRAMVIEW_H
#define HISTOGRAMVIEW_H

#include <QWidget>
#include "Develop/Scopes/scopedata.h"

/*
    A live RGB + luma histogram of the image currently shown in the loupe. setData()
    copies the 256-bin counts and repaints; clear() blanks it (no image). The three
    color channels are drawn as filled polylines with an additive blend on a dark
    ground so overlaps read as the mixed color, with luma as a faint outline.

    Counts come from MW::updateDevelopScopes (a strided sample of the displayed image),
    so cost is independent of the file's resolution.
*/
class QMenu;

class HistogramView : public QWidget
{
    Q_OBJECT
public:
    explicit HistogramView(QWidget *parent = nullptr);
    void setData(const ScopeData &d);
    void clear();
    void setMarker(int r, int g, int b);   // pixel under the loupe cursor: vertical channel ticks
    void clearMarker();
    /* GREYCARD TRIAL F3: the two clipping lamps (shadows top-left, highlights top-right),
       lit in the color of the channels at 0 / 255. on = shown at all (trials on);
       overlay = the J overlay is up, drawn as a ring round each lamp. */
    void setClipLamps(bool on, bool overlay);
    QSize sizeHint() const override;

signals:
    /* A click on either clipping lamp: toggle the loupe overlay (MW::toggleClipOverlay). */
    void clipLampClicked();
    /* Right-click: `menu` holds this scope's OWN items (none yet -- see contextMenuEvent)
       and the receiver (ScopesView -> MW) appends the shared scopes-layout section and
       shows it. The menu lives on the emitter's stack, so handling must be synchronous. */
    void menuRequested(QMenu *menu, QPoint globalPos);

protected:
    void paintEvent(QPaintEvent *event) override;
    /* Builds the histogram's section of the context menu, then hands it up. */
    void contextMenuEvent(QContextMenuEvent *event) override;
    /* Consume double-clicks so they do not bubble to the dock (which would un/redock). */
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QRect lampRect(bool highlights) const;
    bool clipLamps = false;
    bool clipOverlay = false;
    quint32 hist[4][256];
    bool hasData = false;
    int marker[3] = { 0, 0, 0 };   // cursor pixel R,G,B
    bool hasMarker = false;
    /* Opacity of the neutral core -- the per-bin min of R,G,B, where all three channels overlap
       and blend to white. 1.0 = the classic full-white core, 0.0 = hidden (only the color
       excess shows), 0.5 = a dimmed grey core. The color bands above the core are unaffected. */
    double whiteOpacity = 0.5;
};

#endif // HISTOGRAMVIEW_H
