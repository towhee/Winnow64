#ifndef STARTUPTRACE_H
#define STARTUPTRACE_H

class QWidget;

/*
    WHERE A LAUNCH SPENDS ITS TIME, from the moment the OS created the process.

    WINNOW_STARTUP_TRACE=<file> turns it on: every Mark() appends one line to <file>
    with the milliseconds since the PROCESS STARTED (not since main), so DLL / dylib
    loading and static initialization, which happen before main and are a large part of
    a Windows launch, are counted too. Off, Mark() is one branch.

        WINNOW_STARTUP_TRACE=C:\t\trace.txt Winnow.exe

    WatchFirstPaint(w) marks the first Expose and the first Paint the window receives:
    "first paint" is the number that says when the user first saw Winnow.
    Tally() totals a hot function's calls between marks.
    WINNOW_STARTUP_TRACE_QUIT=<ms> quits that many ms after the first paint, so a
    harness can launch, wait for exit and read the file (tools/startuptime.ps1).
*/
namespace StartupTrace {
    bool Enabled();
    void Mark(const char *what);
    void WatchFirstPaint(QWidget *w);
    double ProcessAgeMs();      // ms since the OS created this process (-1 if unknown)
    /*  Adds ms to a named tally; the next Mark() prints each tally (count, ms) since the
        previous Mark and resets it. For a function called many times between marks. */
    void Tally(const char *name, double ms);
}

#endif // STARTUPTRACE_H
