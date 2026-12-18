#include "Utilities/startupwindow.h"
#include "Utilities/startuptrace.h"
#include "Main/winnow_version.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#ifdef Q_OS_MAC
#include <objc/objc.h>
#include <objc/runtime.h>
#include <objc/message.h>
#endif

namespace {

class StartupWidget : public QWidget
{
public:
    StartupWidget(int bgShade, int textShade)
        : QWidget(nullptr, Qt::SplashScreen | Qt::FramelessWindowHint)
        , bg(bgShade, bgShade, bgShade)
        , fg(textShade, textShade, textShade)
        , frame(qMin(bgShade + 35, 255), qMin(bgShade + 35, 255), qMin(bgShade + 35, 255))
        , icon(":/images/winnow288.png")
        , baseFont(QApplication::font())
    {
        setObjectName("StartupWindow");
        setAttribute(Qt::WA_OpaquePaintEvent);
        setFixedSize(480, 170);
    }

    void setStatus(const QString &s) { status = s; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.fillRect(rect(), bg);
        p.setPen(frame);
        p.drawRect(rect().adjusted(0, 0, -1, -1));

        const int margin = 24;
        const int iconSide = 88;
        const QRect iconRect(margin, margin, iconSide, iconSide);
        if (!icon.isNull()) p.drawPixmap(iconRect, icon);

        const int textLeft = iconRect.right() + 20;

        /* QApplication::font() as it was at construction, not font(): the application
           stylesheet set while this is up carries a font size of its own. */
        QFont title = baseFont;
        title.setPointSizeF(title.pointSizeF() * 2.0);
        title.setBold(true);
        p.setFont(title);
        p.setPen(fg);
        const QFontMetrics tfm(title);
        const int titleBase = margin + tfm.ascent() + 6;
        p.drawText(textLeft, titleBase, "Winnow");

        QFont body = baseFont;
        p.setFont(body);
        const QFontMetrics sfm(body);
        p.setPen(fg.darker(130));
        p.drawText(textLeft, titleBase + sfm.height() + 4, QString("Version %1").arg(WINNOW_VERSION));

        /* The status line runs the width of the window under the icon: a folder path is
           long, so it is elided in the middle, keeping the drive and the folder name. */
        p.setPen(fg);
        const int statusTop = iconRect.bottom() + 14;
        const QRect statusRect(margin, statusTop, width() - 2 * margin, sfm.height() + 4);
        p.drawText(statusRect, Qt::AlignLeft | Qt::AlignVCenter,
                   sfm.elidedText(status, Qt::ElideMiddle, statusRect.width()));
    }

private:
    QColor bg, fg, frame;
    QPixmap icon;
    QFont baseFont;
    QString status;
};

QPointer<StartupWidget> window;

/* Repaint and put it on screen without a run-loop turn (see Popup::paintNow). */
void paintNow()
{
    if (!window) return;
    window->repaint();
#ifdef Q_OS_MAC
    id caTransaction = (id)objc_getClass("CATransaction");
    if (caTransaction)
        ((void(*)(id, SEL))objc_msgSend)(caTransaction, sel_registerName("flush"));
#endif
}

class FirstPaintCloser : public QObject
{
public:
    explicit FirstPaintCloser(QWidget *w) : QObject(w) { w->installEventFilter(this); }
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Paint) {
            /* After this paint reaches the screen, so there is never a frame with
               neither window showing. */
            QTimer::singleShot(0, qApp, []{ StartupWindow::Close(); });
            o->removeEventFilter(this);
            deleteLater();
        }
        return QObject::eventFilter(o, e);
    }
};

} // namespace

void StartupWindow::Show(const QString &iniPath)
{
    if (window) return;
    if (QGuiApplication::platformName() == "offscreen") return;

    int bgShade = 50, textShade = 190;
    QRect target;
    if (QFileInfo::exists(iniPath)) {
        QSettings s(iniPath, QSettings::IniFormat);
        bgShade = s.value("backgroundShade", 50).toInt();
        if (bgShade < 20 || bgShade > 120) bgShade = 50;
        textShade = s.value("textShade", 190).toInt();
        if (textShade < 155 || textShade > 255) textShade = 190;
        /* Where the main window will open: its saved geometry, read the way
           MW::showEvent will restore it. */
        const QByteArray geometry = s.value("Geometry").toByteArray();
        if (!geometry.isEmpty()) {
            QWidget probe;
            if (probe.restoreGeometry(geometry)) target = probe.geometry();
        }
    }
    if (target.isEmpty() || !QGuiApplication::screenAt(target.center())) {
        if (QScreen *screen = QGuiApplication::primaryScreen())
            target = screen->availableGeometry();
    }

    window = new StartupWidget(bgShade, textShade);
    window->setStatus("Starting");
    window->move(target.center() - window->rect().center());
    window->show();

    /*  Once, before the main window exists, so nothing of Winnow's can be delivered:
        let the window system expose the new window (Windows and macOS need the event,
        Wayland a configure round trip), then paint it. Bounded, so a window system
        that never exposes it cannot hold up the launch. */
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 300 && !(window->windowHandle() && window->windowHandle()->isExposed())) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        if (!(window->windowHandle() && window->windowHandle()->isExposed()))
            QThread::msleep(5);
    }
    paintNow();
    StartupTrace::Mark("startup window on screen");
}

void StartupWindow::Step(const QString &status)
{
    if (!window) return;
    window->setStatus(status);
    paintNow();
}

void StartupWindow::CloseOnFirstPaint(QWidget *mainWindow)
{
    if (!window || !mainWindow) return;
    new FirstPaintCloser(mainWindow);
    /* A main window that never paints (started minimized) must not leave this up. */
    QTimer::singleShot(15000, qApp, []{ StartupWindow::Close(); });
}

void StartupWindow::Close()
{
    if (!window) return;
    window->close();
    window->deleteLater();
    window = nullptr;
}
