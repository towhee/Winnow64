#ifndef STARTUPWINDOW_H
#define STARTUPWINDOW_H

#include <QString>

class QWidget;

/*
    WINNOW IS ON SCREEN FROM THE FIRST MOMENT, AND SAYS WHAT IT IS DOING.

    A small window (icon, name, version, one status line) shown by main() as soon as the
    application object exists, before the main window is built, and closed when the main
    window first paints. Building the main window takes seconds on a slow Windows
    machine; before this, nothing at all appeared for that time.

    Step() changes the status line and puts it on screen at once, WITHOUT a turn of the
    event loop: it is called from inside MW::MW, where delivering events (timers queued
    by half-built objects) would be unsafe. The window uses the background shade saved in
    settings.ini, so it is the color Winnow is about to be, and sits centered where the
    main window will open.

    Not shown for automated runs, the offscreen platform, or when it was never Show()n;
    Step() and Close() are then no-ops.
*/
namespace StartupWindow {
    void Show(const QString &iniPath);
    void Step(const QString &status);
    void CloseOnFirstPaint(QWidget *mainWindow);
    void Close();
}

#endif // STARTUPWINDOW_H
