#ifndef RESIZEGRIP_H
#define RESIZEGRIP_H

#include <QEvent>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QSettings>
#include <QWidget>

#include <algorithm>
#include <functional>

#include "Main/global.h"

class GripSqueeze;

/*
    A HEIGHT GRIP: a thin bar under a widget that the user drags to make that widget
    taller or shorter. It sets the target's FIXED height, so the space a drag gives or
    takes comes from the stretchy widget lower in the same layout (the Keywords dock's
    Keyword list), never from a neighbour above it -- which is what a QSplitter handle
    would do, and what made the Shelf seem to share its space with the tags.

    The height the user chose is the WANTED height. It persists under settingsKey and is
    restored by the constructor. On its own the grip applies it as is; under a
    GripSqueeze (below) the applied height can be less, when the panel is short.

    No _Q_OBJECT: no signals or slots, so no moc; header-only.
*/
class ResizeGrip : public QWidget
{
public:
    ResizeGrip(QWidget *target, const QString &settingsKey, int defaultHeight,
               int minHeight, int maxHeight, QWidget *parent)
        : QWidget(parent), target(target), key(settingsKey),
          minH(minHeight), maxH(maxHeight)
    {
        setFixedHeight(8);
        setCursor(Qt::SizeVerCursor);
        setToolTip("Drag to resize");
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setAttribute(Qt::WA_TranslucentBackground);
        int h = defaultHeight;
        if (G::settings && G::settings->contains(key))
            h = G::settings->value(key).toInt();
        want = std::clamp(h, minH, maxH);
        target->setFixedHeight(want);
    }

    QWidget *Target() const { return target; }
    int MinHeight() const { return minH; }
    int WantedHeight() const { return want; }
    void SetSqueeze(GripSqueeze *s) { squeeze = s; }

    /*  FIT TO CONTENT (the Keywords dock's "Fit all"): the owner says how tall its
        target must be to show everything it holds, and FitToContent makes that the
        wanted height (clamped, saved), exactly as if the user had dragged the grip. */
    void SetFitHeight(std::function<int()> f) { fitHeight = std::move(f); }
    bool CanFit() const { return bool(fitHeight); }
    inline void FitToContent();

    // The height actually given to the target: want, or less under a squeeze.
    void ApplyHeight(int h)
    {
        h = std::clamp(h, minH, want);
        if (target->height() != h || target->minimumHeight() != h)
            target->setFixedHeight(h);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setPen(QPen(G::disabledColor, 1));
        const int cx = width() / 2, cy = height() / 2;
        p.drawLine(cx - 14, cy - 1, cx + 14, cy - 1);
        p.drawLine(cx - 14, cy + 2, cx + 14, cy + 2);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return;
        pressY = event->globalPosition().toPoint().y();
        startH = target->height();
        pressing = true;
    }

    inline void mouseMoveEvent(QMouseEvent *event) override;

    void mouseReleaseEvent(QMouseEvent *) override
    {
        if (!pressing) return;
        pressing = false;
        /*  What the drag left on screen is what the user chose, even when a squeeze
            stopped it short of the mouse: saving the mouse's height instead would make
            the section jump past it the next time the panel has room. */
        want = std::clamp(target->height(), minH, maxH);
        if (G::settings) G::settings->setValue(key, want);
    }

private:
    QWidget *target;
    QString key;
    int minH, maxH;
    int want = 0;
    int pressY = 0;
    int startH = 0;
    bool pressing = false;
    GripSqueeze *squeeze = nullptr;
    std::function<int()> fitHeight;
};

/*
    SECTIONS GIVE BACK THEIR HEIGHT WHEN THE PANEL IS SHORT.

    A grip's fixed height is a floor its layout cannot go under, so a stack of gripped
    sections (the Keywords dock: tags, Shelf) made their sum, plus everything else in the
    panel, the dock's MINIMUM height. Tabbed in a side area above a top or bottom
    filmstrip, that minimum took the strip's height: the strip could not be resized to
    hold its thumbnails (panel probe, 2026-12-20: KeywordsDock minimum 1272 px, Shelf
    grip 713 px, filmstrip stuck at 184 px for a 208 px cell).

    GripSqueeze watches the panel's top widget (`body`, the dock's widget):
      - The body's minimum height is set EXPLICITLY to what the panel needs with every
        gripped section at its grip's minimum, so the dock area may make the dock that
        short (QDockAreaLayout uses the explicit minimum over the layout's).
      - When the body is shorter than the panel needs with every section at its wanted
        height, the overflow is taken from the sections in proportion to the room each
        has above its minimum. When the body grows, they go back toward what was wanted.
    The wanted heights are never changed by a squeeze: only a grip drag changes them.

    A folded section (its target hidden) takes no part. No _Q_OBJECT: eventFilter is a
    plain virtual, so no moc.
*/
class GripSqueeze : public QObject
{
public:
    // Watch `body` and every ResizeGrip under it.  Call after the panel is built.
    static GripSqueeze *Attach(QWidget *body)
    {
        auto *s = new GripSqueeze(body);
        // dynamic_cast: findChildren<ResizeGrip *> needs _Q_OBJECT, which this has not
        for (QWidget *w : body->findChildren<QWidget *>()) {
            auto *g = dynamic_cast<ResizeGrip *>(w);
            if (!g) continue;
            g->SetSqueeze(s);
            s->grips << g;
        }
        body->installEventFilter(s);
        s->Fit();
        return s;
    }

    void Fit()
    {
        if (!body || !body->layout() || fitting) return;
        fitting = true;

        QList<ResizeGrip *> live;
        int applied = 0, wanted = 0, floors = 0;
        for (ResizeGrip *g : std::as_const(grips)) {
            if (!g || !g->Target()->isVisibleTo(body)) continue;
            live << g;
            applied += g->Target()->height();
            wanted += g->WantedHeight();
            floors += g->MinHeight();
        }

        /*  The layout's own minimum counts every gripped target at its CURRENT fixed
            height; swap that for the wanted and the floor sums. */
        const int layoutMin = body->layout()->minimumSize().height();
        const int needAtWant = layoutMin - applied + wanted;
        const int needAtFloor = layoutMin - applied + floors;

        if (body->minimumHeight() != needAtFloor) body->setMinimumHeight(needAtFloor);

        const int overflow = needAtWant - body->height();
        const int room = wanted - floors;
        if (overflow <= 0 || room <= 0) {
            for (ResizeGrip *g : std::as_const(live)) g->ApplyHeight(g->WantedHeight());
        }
        else {
            const int cut = std::min(overflow, room);
            int given = 0;
            ResizeGrip *largest = nullptr;
            for (ResizeGrip *g : std::as_const(live)) {
                const int r = g->WantedHeight() - g->MinHeight();
                const int take = static_cast<int>(static_cast<qint64>(r) * cut / room);
                given += take;
                if (!largest || r > largest->WantedHeight() - largest->MinHeight())
                    largest = g;
                g->ApplyHeight(g->WantedHeight() - take);
            }
            // rounding: the remainder comes off the section with the most room
            if (largest && given < cut)
                largest->ApplyHeight(largest->Target()->height() - (cut - given));
        }
        fitting = false;
    }

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        /*  The body's layout has already handled the event (QApplication delivers to
            the layout before the filters), so layout()->minimumSize() is current. A
            fixed height changed here posts one more LayoutRequest, which finds nothing
            left to change. */
        if (o == body && (e->type() == QEvent::Resize ||
                          e->type() == QEvent::LayoutRequest ||
                          e->type() == QEvent::Show))
            Fit();
        return false;
    }

private:
    explicit GripSqueeze(QWidget *body) : QObject(body), body(body) {}
    QPointer<QWidget> body;
    QList<QPointer<ResizeGrip>> grips;
    bool fitting = false;
};

/*  A drag sets the target's fixed height directly, so the space it takes comes from the
    stretchy widget below. Under a squeeze the drag is then refitted, which stops it at
    the panel's edge rather than pushing the panel's minimum (and the dock) taller. */
void ResizeGrip::mouseMoveEvent(QMouseEvent *event)
{
    if (!pressing) return;
    const int dy = event->globalPosition().toPoint().y() - pressY;
    want = std::clamp(startH + dy, minH, maxH);
    target->setFixedHeight(want);
    if (squeeze) squeeze->Fit();
}

void ResizeGrip::FitToContent()
{
    if (!fitHeight) return;
    want = std::clamp(fitHeight(), minH, maxH);
    if (G::settings) G::settings->setValue(key, want);
    target->setFixedHeight(want);
    if (squeeze) squeeze->Fit();
}

#endif // RESIZEGRIP_H
