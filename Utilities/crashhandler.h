#ifndef CRASHHANDLER_H
#define CRASHHANDLER_H

#include <QString>

/*
    WINNOW'S OWN CRASH RECORD

    Winnow writes its own record of a crash to <AppData>/Log/Crash, so a crash report does
    not depend on what the operating system chooses to keep.

    - Windows: an unhandled exception, abort(), a pure virtual call or an invalid CRT
      parameter writes Winnow_<date>_<time>.txt (exception, faulting module + offset,
      the crashing thread's stack) and a minidump Winnow_<date>_<time>.dmp beside it. The
      work runs on a fresh thread, so a stack overflow can still be written. Windows
      Error Reporting still runs afterwards, as before: the filter returns
      EXCEPTION_CONTINUE_SEARCH. Windows Error Reporting alone proved unreliable: a
      report may be filed under ProgramData rather than the user's AppData, a hang is
      filed as AppHang rather than AppCrash, and reports are often not kept at all
      (privacy settings, policy, Disk Cleanup).
    - Linux: SIGSEGV, SIGBUS, SIGFPE, SIGILL and SIGABRT write
      Winnow_<date>_<time>_<pid>.txt (the signal and a backtrace) on an alternate stack,
      then re-raise, so a core dump is still made where the system makes one.
    - macOS: nothing is installed. The system crash reporter already writes a full .ips
      to ~/Library/Logs/DiagnosticReports, which the report reads.

    Only the newest kKeep crashes are kept. MW::prepareReport reads the newest .txt (see
    reportCrash in Main/diagnostics.cpp); the .dmp is asked for separately when the text
    is not enough.

    Winnow --crashtest starts normally and crashes deliberately 5 s later, to check the
    record is written on a given machine.
*/

namespace CrashHandler {
    constexpr int kKeep = 5;
    // Call once, early in main(), after the test-mode settings isolation is decided.
    void Install(const QString &crashDir, const QString &version);
    QString Dir();      // the folder Install was given, empty before
    [[noreturn]] void CrashForTest();
}

#endif // CRASHHANDLER_H
