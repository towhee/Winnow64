#include "Utilities/screensampler.h"
#include "Develop/Samples/colorsample.h"
#include "Utilities/displaycolor.h"

#include <QApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#include <algorithm>
#include <cmath>

#ifdef Q_OS_MAC
#include "Utilities/mac.h"
#include <CoreGraphics/CoreGraphics.h>
#include <unistd.h>
#endif

namespace {

constexpr int kGrabRadius = 8;      // logical points around the cursor, for the magnifier
constexpr int kBlock = 5;           // the sample: kBlock x kBlock physical pixels
constexpr int kLoupeCells = 11;     // physical pixels across the magnifier
constexpr int kLoupeZoom = 10;      // screen pixels per magnified pixel

} // namespace

/*
    One per screen while armed: takes the clicks that would otherwise go to whichever app
    is under the cursor. Painted at alpha 1/255 -- fully transparent pixels let clicks
    through on macOS -- which shifts what it covers by at most one level, so the final
    sample is taken with it hidden. Shown without taking the focus: the keys stay with
    the panel the user was in until the overlay is clicked.
*/
class SamplerOverlay : public QWidget
{
public:
    SamplerOverlay(ScreenSampler *sampler, QScreen *screen, const QCursor &cursor)
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                               | Qt::NoDropShadowWindowHint),
          sampler(sampler)
    {
        setObjectName("samplerOverlay");
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_MacAlwaysShowToolWindow);   // when another app is in front
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(cursor);
        setGeometry(screen->geometry());
    }

    void cut(const QRegion &holes)      // in global coordinates
    {
        const QRegion left = QRegion(rect()) - holes.translated(-geometry().topLeft());
        if (left == shape) return;
        shape = left;
        /* An empty mask means no mask at all: keep a corner nobody can point at. */
        setMask(left.isEmpty() ? QRegion(0, 0, 1, 1) : left);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setClipRegion(shape);
        p.fillRect(rect(), QColor(0, 0, 0, 1));
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
#ifdef Q_OS_MAC
        Mac::applyCursor(winId());      // Qt does so only in the key window
#endif
        sampler->aim(e->globalPosition().toPoint());
    }
    void leaveEvent(QEvent *) override { sampler->aimLeft(); }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton) sampler->readAt(e->globalPosition().toPoint());
        else emit sampler->exitWanted();
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Return
            || e->key() == Qt::Key_Enter || e->key() == Qt::Key_C)
            emit sampler->exitWanted();
        else QWidget::keyPressEvent(e);
    }

private:
    ScreenSampler *sampler;
    QRegion shape;
};

/*
    The magnifier that follows the cursor: kLoupeCells physical pixels across, the 5x5
    block that will be averaged outlined in the middle, and the live average under it.
    Transparent to the mouse and never activated, so it cannot take the click it is
    helping to aim, and it sits off the cursor so it is never inside its own grab.
*/
class SamplerLoupe : public QWidget
{
public:
    SamplerLoupe()
        : QWidget(nullptr, Qt::ToolTip | Qt::FramelessWindowHint
                               | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint)
    {
        setObjectName("samplerLoupe");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_ShowWithoutActivating);
        const int side = kLoupeCells * kLoupeZoom;
        setFixedSize(side + 2, side + 2 + fontMetrics().height() * 2 + 8);
    }

    void setPatch(const QImage &im, QPoint centre, const float rgb[3])
    {
        patch = im;
        c = centre;
        for (int k = 0; k < 3; ++k) avg[k] = rgb[k];
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(30, 30, 30));
        const int half = kLoupeCells / 2;
        for (int j = -half; j <= half; ++j)
            for (int i = -half; i <= half; ++i) {
                const int x = c.x() + i, y = c.y() + j;
                const QColor col = patch.valid(x, y) ? QColor(patch.pixel(x, y))
                                                     : QColor(30, 30, 30);
                p.fillRect(1 + (i + half) * kLoupeZoom, 1 + (j + half) * kLoupeZoom,
                           kLoupeZoom, kLoupeZoom, col);
            }
        /* The averaged block, in two contrasting strokes so it reads on any color. */
        const int b0 = 1 + (half - kBlock / 2) * kLoupeZoom;
        const QRect box(b0, b0, kBlock * kLoupeZoom, kBlock * kLoupeZoom);
        p.setPen(QPen(Qt::black, 3));
        p.drawRect(box);
        p.setPen(QPen(Qt::white, 1));
        p.drawRect(box);

        const int side = kLoupeCells * kLoupeZoom + 2;
        p.setPen(QColor(225, 225, 225));
        /* As the list will have it: sRGB, not the display's own numbers. */
        float unit[3] = {avg[0] / 255.0f, avg[1] / 255.0f, avg[2] / 255.0f};
        DisplayColor::FromDisplay(unit);
        int v[6];
        ColorSampling::values(unit, v);
        p.drawText(QRect(4, side + 2, width() - 8, height() - side - 4),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QString("R %1  G %2  B %3\nH %4  S %5  L %6")
                       .arg(v[0]).arg(v[1]).arg(v[2]).arg(v[3]).arg(v[4]).arg(v[5]));
    }

private:
    QImage patch;
    QPoint c;
    float avg[3] = {0, 0, 0};
};

ScreenSampler::ScreenSampler(QObject *parent) : QObject(parent)
{
    loupe = new SamplerLoupe;
    aimTimer = new QTimer(this);
    aimTimer->setSingleShot(true);
    aimTimer->setInterval(33);
    connect(aimTimer, &QTimer::timeout, this, &ScreenSampler::showLoupe);
    holeTimer = new QTimer(this);
    holeTimer->setInterval(200);
    connect(holeTimer, &QTimer::timeout, this, &ScreenSampler::cutHoles);
}

ScreenSampler::~ScreenSampler()
{
    for (const QPointer<QWidget> &o : overlays) if (o) o->close();
    delete loupe;
}

bool ScreenSampler::sampleAt(QPoint globalPos, float rgb[3], QImage *patch,
                             QPoint *patchCentre)
{
    QScreen *scr = QGuiApplication::screenAt(globalPos);
    if (!scr) return false;
    /* Grab a little square around the point, clipped to the screen (grabWindow is in
       the screen's own logical coordinates), and find the cursor's PHYSICAL pixel in it
       -- the grab comes back at the display's device pixel ratio. */
    const QPoint local = globalPos - scr->geometry().topLeft();
    const QRect want(local.x() - kGrabRadius, local.y() - kGrabRadius,
                     2 * kGrabRadius + 1, 2 * kGrabRadius + 1);
    const QRect r = want.intersected(QRect(QPoint(0, 0), scr->geometry().size()));
    if (r.isEmpty()) return false;
    const QPixmap pm = scr->grabWindow(0, r.x(), r.y(), r.width(), r.height());
    if (pm.isNull()) return false;
    const QImage im = pm.toImage().convertToFormat(QImage::Format_RGB32);
    if (im.isNull() || im.width() < 1) return false;
    const double dpr = double(im.width()) / r.width();
    const QPoint centre(qBound(0, int(std::floor((local.x() - r.x()) * dpr)), im.width() - 1),
                        qBound(0, int(std::floor((local.y() - r.y()) * dpr)), im.height() - 1));

    double sum[3] = {0, 0, 0};
    int n = 0;
    for (int j = -kBlock / 2; j <= kBlock / 2; ++j)
        for (int i = -kBlock / 2; i <= kBlock / 2; ++i) {
            const int x = centre.x() + i, y = centre.y() + j;
            if (!im.valid(x, y)) continue;
            const QRgb px = im.pixel(x, y);
            sum[0] += qRed(px);
            sum[1] += qGreen(px);
            sum[2] += qBlue(px);
            ++n;
        }
    if (!n) return false;
    for (int k = 0; k < 3; ++k) rgb[k] = float(sum[k] / n);
    if (patch) *patch = im;
    if (patchCentre) *patchCentre = centre;
    return true;
}

bool ScreenSampler::arm(const QCursor &cursor)
{
    if (armed) return true;
    if (!havePermission()) return false;
    armed = true;
    for (QScreen *scr : QGuiApplication::screens())
        overlays.append(new SamplerOverlay(this, scr, cursor));
    /* Before they are shown, or for a moment they would cover Winnow too. */
    cutHoles();
    for (const QPointer<QWidget> &o : overlays) if (o) o->show();
    holeTimer->start();
    aimAtPointer();
    return true;
}

void ScreenSampler::disarm()
{
    armed = false;
    aimTimer->stop();
    holeTimer->stop();
    loupe->hide();
    for (const QPointer<QWidget> &o : overlays) if (o) o->close();
    overlays.clear();
}

void ScreenSampler::cutHoles()
{
    if (!armed || reading) return;
    const QRegion holes = winnowOnTop();
    for (const QPointer<QWidget> &o : overlays)
        if (o) static_cast<SamplerOverlay *>(o.data())->cut(holes);
}

QRegion ScreenSampler::winnowOnTop()
{
    QRegion mine;
    const QWidgetList windows = QApplication::topLevelWidgets();
    for (const QWidget *w : windows)
        if (w->isVisible() && !w->isMinimized() && w->objectName() != "samplerOverlay"
            && w->objectName() != "samplerLoupe")
            mine += w->frameGeometry();
#ifdef Q_OS_MAC
    /* Front to back: what lies over Winnow's first window belongs to the other app. The
       places of windows need no permission, only their pixels do. Global coordinates are
       the same as Qt's: points, from the top left of the main screen. */
    CFArrayRef list = CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements,
        kCGNullWindowID);
    if (!list) return mine;
    const auto number = [](CFDictionaryRef d, CFStringRef key) {
        int v = 0;
        if (const auto n = static_cast<CFNumberRef>(CFDictionaryGetValue(d, key)))
            CFNumberGetValue(n, kCFNumberIntType, &v);
        return v;
    };
    for (CFIndex i = 0; i < CFArrayGetCount(list); ++i) {
        const auto d = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
        if (number(d, kCGWindowLayer) != 0) continue;           // menus, the Dock, us
        if (number(d, kCGWindowOwnerPID) == int(getpid())) break;
        CGRect r;
        const auto b = static_cast<CFDictionaryRef>(
            CFDictionaryGetValue(d, kCGWindowBounds));
        if (b && CGRectMakeWithDictionaryRepresentation(b, &r))
            mine -= QRectF(r.origin.x, r.origin.y, r.size.width, r.size.height)
                        .toAlignedRect();
    }
    CFRelease(list);
    /* The always-on-top ones are over the other app too: whole again. */
    for (const QWidget *w : windows)
        if (w->isVisible() && !w->isMinimized() && w->objectName() != "samplerOverlay"
            && w->objectName() != "samplerLoupe"
            && w->windowFlags().testFlag(Qt::WindowStaysOnTopHint))
            mine += w->frameGeometry();
#endif
    return mine;
}

void ScreenSampler::showLoupe()
{
    if (!armed || reading) return;
    float rgb[3];
    QImage im;
    QPoint centre;
    if (!sampleAt(aimPos, rgb, &im, &centre)) { loupe->hide(); return; }
    loupe->setPatch(im, centre, rgb);
    /* Below-right of the cursor, flipped to stay on its screen. */
    QPoint at = aimPos + QPoint(24, 24);
    if (QScreen *scr = QGuiApplication::screenAt(aimPos)) {
        const QRect g = scr->availableGeometry();
        if (at.x() + loupe->width() > g.right()) at.setX(aimPos.x() - 24 - loupe->width());
        if (at.y() + loupe->height() > g.bottom())
            at.setY(aimPos.y() - 24 - loupe->height());
    }
    loupe->move(at);
    if (!loupe->isVisible()) loupe->show();
    loupe->raise();
}

void ScreenSampler::aim(QPoint globalPos)
{
    aimPos = globalPos;
    if (!aimTimer->isActive()) aimTimer->start();
}

void ScreenSampler::aimAtPointer()
{
    /* Over Winnow the photo has its own grid, and the panels have none. */
    const QPoint at = QCursor::pos();
    if (!winnowOnTop().contains(at)) aim(at);
}

void ScreenSampler::aimLeft()
{
    aimTimer->stop();
    loupe->hide();
}

void ScreenSampler::readAt(QPoint globalPos)
{
    /* Hide the overlay and the magnifier BEFORE the grab -- the overlay tints what it
       covers -- and give the window server a moment to take them off screen. The
       sampler stays armed: takeSample puts them back for the next click. */
    if (reading) return;
    reading = true;
    pendingPos = globalPos;
    aimTimer->stop();
    loupe->hide();
    for (const QPointer<QWidget> &o : overlays) if (o) o->hide();
    QTimer::singleShot(80, this, &ScreenSampler::takeSample);
}

void ScreenSampler::takeSample()
{
    float rgb[3];
    const bool good = sampleAt(pendingPos, rgb);
    reading = false;
    if (armed) {
        cutHoles();
        for (const QPointer<QWidget> &o : overlays) if (o) o->show();
        aimAtPointer();
    }
    if (good) emit sampled(rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f);
    else      emit failed();
}

bool ScreenSampler::havePermission()
{
#ifdef Q_OS_MAC
    return CGPreflightScreenCaptureAccess();
#else
    return true;
#endif
}

void ScreenSampler::askPermission()
{
#ifdef Q_OS_MAC
    /* Shows the system prompt the first time; after that macOS only remembers the
       answer, and a grant takes effect at the next launch. */
    CGRequestScreenCaptureAccess();
    QDesktopServices::openUrl(QUrl("x-apple.systempreferences:com.apple.preference."
                                   "security?Privacy_ScreenCapture"));
#endif
}
