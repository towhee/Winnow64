#include "Utilities/crashhandler.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cstdint>
#include <cstdlib>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#pragma comment(lib, "dbghelp.lib")
#elif defined(Q_OS_LINUX)
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

QString gDir;

void Prune(const QString &dir)
{
/*
    Keep the newest kKeep of each kind. The text and the dump are pruned separately:
    pairing them by name would lose a dump whose text could not be written.
*/
    QDir d(dir);
    for (const QString &pattern : {QStringLiteral("Winnow_*.txt"),
                                   QStringLiteral("Winnow_*.dmp")}) {
        const QFileInfoList list = d.entryInfoList({pattern}, QDir::Files, QDir::Time);
        for (int i = CrashHandler::kKeep; i < list.size(); ++i)
            QFile::remove(list.at(i).filePath());
    }
}

#if defined(Q_OS_WIN)

/* Everything the handlers use is set up front: a crashed process may not be able to
   allocate. */
wchar_t gDirW[MAX_PATH];
char gVersion[64];
DWORD gMainThreadId = 0;
volatile LONG gBusy = 0;

struct Job {
    EXCEPTION_POINTERS *ep = nullptr;   // null for abort, purecall, invalid parameter
    DWORD threadId = 0;
    const char *reason = "";
    void *frames[64] = {};              // captured in the failing thread when no ep
    USHORT frameCount = 0;
};

class Out {
public:
    explicit Out(HANDLE h) : h(h) {}
    void Printf(const char *fmt, ...)
    {
        if (h == INVALID_HANDLE_VALUE) return;
        va_list args;
        va_start(args, fmt);
        int n = vsnprintf(buf, sizeof(buf), fmt, args);
        va_end(args);
        if (n < 0) return;
        if (n >= int(sizeof(buf))) n = int(sizeof(buf)) - 1;
        DWORD written = 0;
        WriteFile(h, buf, DWORD(n), &written, nullptr);
    }
private:
    HANDLE h;
    char buf[1024];
};

const char *ExceptionName(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:        return "EXCEPTION_ACCESS_VIOLATION";
    case EXCEPTION_STACK_OVERFLOW:          return "EXCEPTION_STACK_OVERFLOW";
    case EXCEPTION_ILLEGAL_INSTRUCTION:     return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_PRIV_INSTRUCTION:        return "EXCEPTION_PRIV_INSTRUCTION";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:      return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case EXCEPTION_INT_OVERFLOW:            return "EXCEPTION_INT_OVERFLOW";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:      return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case EXCEPTION_FLT_INVALID_OPERATION:   return "EXCEPTION_FLT_INVALID_OPERATION";
    case EXCEPTION_DATATYPE_MISALIGNMENT:   return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:   return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case EXCEPTION_IN_PAGE_ERROR:           return "EXCEPTION_IN_PAGE_ERROR (file read "
                                                   "failed, e.g. a drive went away)";
    case EXCEPTION_BREAKPOINT:              return "EXCEPTION_BREAKPOINT";
    case 0xC0000374:                        return "STATUS_HEAP_CORRUPTION";
    case 0xC0000409:                        return "STATUS_STACK_BUFFER_OVERRUN";
    case 0xE06D7363:                        return "uncaught C++ exception";
    default:                                return "unknown exception";
    }
}

const char *FileNameOf(const char *path)
{
    const char *slash = strrchr(path, '\\');
    return slash ? slash + 1 : path;
}

void Where(Out &o, HANDLE proc, DWORD64 addr)
{
/*
    One frame: module + offset always (it maps to a line given the build's .pdb), then
    the symbol and source line when dbghelp can find them. Without a .pdb, a Winnow.exe
    symbol is only the nearest export and may mislead; Qt's DLLs export everything, so
    their names are right.
*/
    char modPath[MAX_PATH] = "?";
    HMODULE mod = nullptr;
    DWORD64 off = addr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(addr), &mod) && mod) {
        GetModuleFileNameA(mod, modPath, MAX_PATH);
        off = addr - reinterpret_cast<DWORD64>(mod);
    }
    o.Printf("  %s+0x%llx", FileNameOf(modPath), static_cast<unsigned long long>(off));

    alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + 256] = {};
    SYMBOL_INFO *sym = reinterpret_cast<SYMBOL_INFO *>(symBuf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    DWORD64 disp = 0;
    if (SymFromAddr(proc, addr, &disp, sym)) {
        o.Printf("  %s+0x%llx", sym->Name, static_cast<unsigned long long>(disp));
        IMAGEHLP_LINE64 line = {};
        line.SizeOfStruct = sizeof(line);
        DWORD lineDisp = 0;
        if (SymGetLineFromAddr64(proc, addr, &lineDisp, &line))
            o.Printf("  (%s:%lu)", line.FileName, line.LineNumber);
    }
    o.Printf("\n");
}

void Walk(Out &o, HANDLE proc, HANDLE thread, const CONTEXT *crashCtx)
{
    // A copy: StackWalk64 updates it. By pointer, as CONTEXT is 16-byte aligned.
    CONTEXT ctx = *crashCtx;
    STACKFRAME64 f = {};
    DWORD machine = 0;
#if defined(_M_X64)
    machine = IMAGE_FILE_MACHINE_AMD64;
    f.AddrPC.Offset = ctx.Rip;
    f.AddrFrame.Offset = ctx.Rbp;
    f.AddrStack.Offset = ctx.Rsp;
#elif defined(_M_ARM64)
    machine = IMAGE_FILE_MACHINE_ARM64;
    f.AddrPC.Offset = ctx.Pc;
    f.AddrFrame.Offset = ctx.Fp;
    f.AddrStack.Offset = ctx.Sp;
#else
    o.Printf("  (stack walk not supported on this CPU; see the minidump)\n");
    return;
#endif
    f.AddrPC.Mode = AddrModeFlat;
    f.AddrFrame.Mode = AddrModeFlat;
    f.AddrStack.Mode = AddrModeFlat;
    for (int i = 0; i < 64; ++i) {
        if (!StackWalk64(machine, proc, thread, &f, &ctx, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
            break;
        if (f.AddrPC.Offset == 0) break;
        Where(o, proc, f.AddrPC.Offset);
    }
}

DWORD WINAPI Worker(LPVOID param)
{
    Job *job = static_cast<Job *>(param);
    HANDLE proc = GetCurrentProcess();

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t base[MAX_PATH + 64];
    swprintf_s(base, L"%s\\Winnow_%04u-%02u-%02u_%02u-%02u-%02u", gDirW,
               t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    wchar_t path[MAX_PATH + 72];

    // The text first: small, and the part most likely to survive a second failure.
    swprintf_s(path, L"%s.txt", base);
    HANDLE txt = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    Out o(txt);
    o.Printf("Winnow %s crashed %04u-%02u-%02u %02u:%02u:%02u\n", gVersion,
             t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    o.Printf("Reason: %s\n", job->reason);
    o.Printf("Thread: %lu%s\n", job->threadId,
             job->threadId == gMainThreadId ? " (GUI thread)" : "");

    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    const bool sym = SymInitialize(proc, nullptr, TRUE);

    if (job->ep && job->ep->ExceptionRecord) {
        const EXCEPTION_RECORD *er = job->ep->ExceptionRecord;
        o.Printf("Exception: 0x%08lX %s\n", er->ExceptionCode,
                 ExceptionName(er->ExceptionCode));
        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
            const ULONG_PTR kind = er->ExceptionInformation[0];
            o.Printf("Access: %s address 0x%llx\n",
                     kind == 0 ? "reading" : kind == 1 ? "writing" : "executing",
                     static_cast<unsigned long long>(er->ExceptionInformation[1]));
        }
        o.Printf("At:\n");
        Where(o, proc, reinterpret_cast<DWORD64>(er->ExceptionAddress));
        o.Printf("\nStack:\n");
        HANDLE thread = OpenThread(THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                                   FALSE, job->threadId);
        if (sym && job->ep->ContextRecord)
            Walk(o, proc, thread ? thread : GetCurrentThread(), job->ep->ContextRecord);
        if (thread) CloseHandle(thread);
    }
    else {
        o.Printf("\nStack:\n");
        for (USHORT i = 0; i < job->frameCount; ++i)
            Where(o, proc, reinterpret_cast<DWORD64>(job->frames[i]));
    }
    if (sym) SymCleanup(proc);

    // The minidump: every thread's stack, for when the text is not enough.
    swprintf_s(path, L"%s.dmp", base);
    HANDLE dmp = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    BOOL dumped = FALSE;
    if (dmp != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei = {};
        mei.ThreadId = job->threadId;
        mei.ExceptionPointers = job->ep;
        mei.ClientPointers = FALSE;
        const auto type = MINIDUMP_TYPE(MiniDumpWithIndirectlyReferencedMemory |
                                        MiniDumpScanMemory | MiniDumpWithThreadInfo |
                                        MiniDumpWithUnloadedModules);
        dumped = MiniDumpWriteDump(proc, GetCurrentProcessId(), dmp, type,
                                   job->ep ? &mei : nullptr, nullptr, nullptr);
        CloseHandle(dmp);
        if (!dumped) DeleteFileW(path);
    }
    o.Printf("\nMinidump: %s\n", dumped ? "written beside this file (.dmp)"
                                        : "could not be written");
    if (txt != INVALID_HANDLE_VALUE) CloseHandle(txt);
    return 0;
}

void RunJob(Job &job)
{
/*
    On a fresh thread with its own stack, so a stack overflow can still be written. The
    first failure wins: a second one while writing (or abort() after a filtered
    exception) is not written again.
*/
    if (InterlockedExchange(&gBusy, 1)) return;
    HANDLE t = CreateThread(nullptr, 512 * 1024, Worker, &job, 0, nullptr);
    if (t) {
        WaitForSingleObject(t, 60000);
        CloseHandle(t);
    }
    else Worker(&job);
}

LONG WINAPI OnException(EXCEPTION_POINTERS *ep)
{
    Job job;
    job.ep = ep;
    job.threadId = GetCurrentThreadId();
    job.reason = "unhandled exception";
    RunJob(job);
    return EXCEPTION_CONTINUE_SEARCH;       // Windows Error Reporting still runs
}

void CaptureAndRun(const char *reason)
{
    Job job;
    job.threadId = GetCurrentThreadId();
    job.reason = reason;
    job.frameCount = RtlCaptureStackBackTrace(2, 64, job.frames, nullptr);
    RunJob(job);
}

void OnAbort(int)
{
    CaptureAndRun("abort() (a failed assertion, qFatal, std::terminate or an uncaught "
                  "C++ exception)");
    // Returning lets abort() finish as it would have.
}

void __cdecl OnPurecall()
{
    CaptureAndRun("pure virtual function call (an object used after it was deleted)");
    // The CRT calls abort() when this returns.
}

void __cdecl OnInvalidParameter(const wchar_t *, const wchar_t *, const wchar_t *,
                                unsigned int, uintptr_t)
{
    CaptureAndRun("invalid parameter passed to a C runtime function");
    std::abort();     // the default handler ends the process; so does this one
}

#elif defined(Q_OS_LINUX)

char gPath[4096];
char gHeader[512];
size_t gHeaderLen = 0;
alignas(16) char gAltStack[64 * 1024];

void Write(int fd, const char *s)
{
    ssize_t r = write(fd, s, strlen(s));
    (void)r;
}

void WriteHex(int fd, uintptr_t v)
{
    char buf[2 + 2 * sizeof(uintptr_t) + 1];
    char *p = buf + sizeof(buf) - 1;
    *p = '\0';
    do {
        *--p = "0123456789abcdef"[v & 0xf];
        v >>= 4;
    } while (v && p > buf + 2);
    *--p = 'x';
    *--p = '0';
    Write(fd, p);
}

const char *SignalName(int sig)
{
    switch (sig) {
    case SIGSEGV: return "SIGSEGV (invalid memory access)";
    case SIGBUS:  return "SIGBUS (bad memory access, e.g. a file that went away)";
    case SIGFPE:  return "SIGFPE (arithmetic error)";
    case SIGILL:  return "SIGILL (illegal instruction)";
    case SIGABRT: return "SIGABRT (abort: a failed assertion, qFatal or std::terminate)";
    default:      return "unknown signal";
    }
}

void OnSignal(int sig, siginfo_t *info, void *)
{
    // Async-signal-safe only: open/write/close, backtrace (preloaded at Install).
    int fd = open(gPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        ssize_t r = write(fd, gHeader, gHeaderLen);
        (void)r;
        Write(fd, "Signal: ");
        Write(fd, SignalName(sig));
        if (sig != SIGABRT && info) {
            Write(fd, "  address ");
            WriteHex(fd, reinterpret_cast<uintptr_t>(info->si_addr));
        }
        Write(fd, "\n\nStack:\n");
        void *frames[64];
        const int n = backtrace(frames, 64);
        backtrace_symbols_fd(frames, n, fd);
        close(fd);
    }
    raise(sig);     // SA_RESETHAND restored the default: the process ends as before
}

#endif

} // namespace

namespace CrashHandler {

void Install(const QString &crashDir, const QString &version)
{
    gDir = crashDir;
    QDir().mkpath(crashDir);
    Prune(crashDir);

#if defined(Q_OS_WIN)
    const std::wstring dirW = QDir::toNativeSeparators(crashDir).toStdWString();
    wcsncpy_s(gDirW, dirW.c_str(), _TRUNCATE);
    strncpy_s(gVersion, version.toUtf8().constData(), _TRUNCATE);
    gMainThreadId = GetCurrentThreadId();
    SetUnhandledExceptionFilter(OnException);
    signal(SIGABRT, OnAbort);
    _set_purecall_handler(OnPurecall);
    _set_invalid_parameter_handler(OnInvalidParameter);
    // Load dbghelp now, not in a crashed process.
    SymSetOptions(SymGetOptions());
#elif defined(Q_OS_LINUX)
    const QString stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd_hh-mm-ss");
    const QByteArray path = (crashDir + "/Winnow_" + stamp + "_"
                             + QString::number(getpid()) + ".txt").toLocal8Bit();
    if (size_t(path.size()) >= sizeof(gPath)) return;
    memcpy(gPath, path.constData(), size_t(path.size()) + 1);
    /* The crash time is the file's own time; this header knows only the session. */
    const QByteArray header = ("Winnow " + version + " crashed (session started "
                               + QDateTime::currentDateTime().toString(
                                     "yyyy-MM-dd hh:mm:ss")
                               + ", pid " + QString::number(getpid()) + ")\n").toUtf8();
    gHeaderLen = qMin(size_t(header.size()), sizeof(gHeader));
    memcpy(gHeader, header.constData(), gHeaderLen);

    // backtrace() loads libgcc on first use, which allocates: do it now.
    void *warm[1];
    backtrace(warm, 1);

    stack_t ss = {};
    ss.ss_sp = gAltStack;
    ss.ss_size = sizeof(gAltStack);
    sigaltstack(&ss, nullptr);      // the GUI thread's, so its stack overflow is written

    struct sigaction sa = {};
    sa.sa_sigaction = OnSignal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT})
        sigaction(sig, &sa, nullptr);
#else
    /* macOS: the system crash reporter writes a full .ips; installing handlers here
       would only get in its way. */
    Q_UNUSED(version)
#endif
}

QString Dir()
{
    return gDir;
}

void CrashForTest()
{
    volatile int *p = nullptr;
    *p = 42;
    std::abort();
}

} // namespace CrashHandler
