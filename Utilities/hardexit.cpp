#include "Utilities/hardexit.h"
#include <QtGlobal>
#include <cstdio>
#include <cstdlib>
#if defined(Q_OS_WIN)
#include <windows.h>
#endif

void HardExit(int code)
{
    std::fflush(stdout);
    std::fflush(stderr);
#if defined(Q_OS_WIN)
    TerminateProcess(GetCurrentProcess(), UINT(code));
#endif
    std::_Exit(code);   // macOS and Linux; on Windows only if TerminateProcess failed
}
