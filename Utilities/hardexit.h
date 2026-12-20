#ifndef HARDEXIT_H
#define HARDEXIT_H

/*
    HardExit -- end the process now: no static destructors, no atexit, no Qt teardown.
    What std::_Exit promises, on every platform.

    WHY NOT std::_Exit ON WINDOWS. There it ends in ExitProcess, which first kills every
    other thread and then runs each DLL's own teardown (DLL_PROCESS_DETACH, which runs
    that DLL's static destructors). Qt6Sql's destructor takes a Qt6Core lock; when a
    killed thread held that lock at the moment of the exit, the teardown waits for it
    forever. Seen 2026-12-19: metadata_read printed its result and then hung until ctest
    killed it at 60 s, about one run in four (a minidump of the hung process showed one
    thread left, waiting under Qt6Sql's detach). TerminateProcess runs no DLL teardown.

    stdout and stderr are flushed first, so a harness's last line is never lost.
*/
[[noreturn]] void HardExit(int code);

#endif // HARDEXIT_H
