#include "Utilities/startuptrace.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QMap>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <cstdio>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MAC)
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#include <QByteArray>
#endif

namespace {

/* ms since the OS created the process, read from the OS; -1 if it cannot be read. */
double osProcessAgeMs()
{
#if defined(Q_OS_WIN)
    FILETIME created, exited, kernel, user, now;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        return -1;
    GetSystemTimePreciseAsFileTime(&now);
    ULARGE_INTEGER c, n;
    c.LowPart = created.dwLowDateTime;  c.HighPart = created.dwHighDateTime;
    n.LowPart = now.dwLowDateTime;      n.HighPart = now.dwHighDateTime;
    return double(n.QuadPart - c.QuadPart) / 10000.0;      // 100 ns units
#elif defined(Q_OS_MAC)
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
    struct kinfo_proc info;
    size_t size = sizeof(info);
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return -1;
    struct timeval now;
    gettimeofday(&now, nullptr);
    const struct timeval &st = info.kp_proc.p_starttime;
    return (now.tv_sec - st.tv_sec) * 1000.0 + (now.tv_usec - st.tv_usec) / 1000.0;
#elif defined(Q_OS_LINUX)
    /* Field 22 of /proc/self/stat is the start time in clock ticks since boot; the
       command name (field 2) may hold spaces, so count from its closing ')'. */
    QFile stat("/proc/self/stat"), uptime("/proc/uptime");
    if (!stat.open(QIODevice::ReadOnly) || !uptime.open(QIODevice::ReadOnly)) return -1;
    const QByteArray s = stat.readAll();
    const int close = s.lastIndexOf(')');
    if (close < 0) return -1;
    const QList<QByteArray> f = s.mid(close + 2).split(' ');   // f[0] is field 3
    if (f.size() < 20) return -1;
    const double startSec = f.at(19).toDouble() / double(sysconf(_SC_CLK_TCK));
    const double upSec = uptime.readAll().split(' ').value(0).toDouble();
    return (upSec - startSec) * 1000.0;
#else
    return -1;
#endif
}

struct State {
    bool checked = false;
    bool on = false;
    QString path;
    double ageAtStart = 0;      // process age when the clock started
    QElapsedTimer clock;
    QMap<QByteArray, QPair<int, double>> tallies;   // name -> (calls, ms) since last Mark
};

State &state()
{
    static State s;
    if (!s.checked) {
        s.checked = true;
        s.path = qEnvironmentVariable("WINNOW_STARTUP_TRACE");
        s.on = !s.path.isEmpty();
        if (s.on) {
            s.ageAtStart = osProcessAgeMs();
            s.clock.start();
            QFile f(s.path);        // a fresh file for each launch
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.close();
        }
    }
    return s;
}

class FirstPaintWatcher : public QObject
{
public:
    explicit FirstPaintWatcher(QWidget *w) : QObject(w) { w->installEventFilter(this); }
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Show && !shown) {
            shown = true;
            StartupTrace::Mark("window Show event");
            if (auto *w = qobject_cast<QWidget *>(o); w && w->windowHandle())
                w->windowHandle()->installEventFilter(this);
        }
        if (e->type() == QEvent::Expose && !exposed && o->isWindowType()) {
            exposed = true;
            StartupTrace::Mark("window Expose (on screen)");
        }
        if (e->type() == QEvent::Paint && !painted) {
            painted = true;
            StartupTrace::Mark("FIRST PAINT of main window");
            /* The paint is composed now; the next turn of the loop is after it. */
            QTimer::singleShot(0, this, []{ StartupTrace::Mark("event loop after first paint"); });
            bool ok = false;
            const int quitMs = qEnvironmentVariableIntValue("WINNOW_STARTUP_TRACE_QUIT", &ok);
            if (ok && quitMs >= 0) {
                QTimer::singleShot(quitMs, qApp, []{
                    StartupTrace::Mark("quit (WINNOW_STARTUP_TRACE_QUIT)");
                    QApplication::closeAllWindows();    // the normal quit path
                    QCoreApplication::quit();
                });
            }
        }
        return QObject::eventFilter(o, e);
    }
private:
    bool shown = false;
    bool exposed = false;
    bool painted = false;
};

} // namespace

bool StartupTrace::Enabled()
{
    return state().on;
}

double StartupTrace::ProcessAgeMs()
{
    State &s = state();
    if (s.on) return s.ageAtStart < 0 ? -1 : s.ageAtStart + s.clock.nsecsElapsed() / 1e6;
    return osProcessAgeMs();
}

void StartupTrace::Mark(const char *what)
{
    State &s = state();
    if (!s.on) return;
    const double ms = s.ageAtStart + s.clock.nsecsElapsed() / 1e6;
    QFile f(s.path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Append)) return;
    f.write(QString("%1 ms  %2\n").arg(ms, 8, 'f', 1).arg(what).toUtf8());
    for (auto it = s.tallies.cbegin(); it != s.tallies.cend(); ++it)
        f.write(QString("             [%1: %2 calls, %3 ms]\n").arg(it.key().constData())
                    .arg(it.value().first).arg(it.value().second, 0, 'f', 1).toUtf8());
    s.tallies.clear();
}

void StartupTrace::Tally(const char *name, double ms)
{
    State &s = state();
    if (!s.on) return;
    auto &t = s.tallies[QByteArray(name)];
    t.first++;
    t.second += ms;
}

void StartupTrace::WatchFirstPaint(QWidget *w)
{
    if (!Enabled() || !w) return;
    new FirstPaintWatcher(w);
}
