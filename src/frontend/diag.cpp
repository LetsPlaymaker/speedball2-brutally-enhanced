#include "frontend/diag.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <exception>
#include <fstream>
#include <mutex>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#endif

#ifndef SB2_VERSION
#define SB2_VERSION "0.0.0"
#endif
#ifndef SB2_COMMIT
#define SB2_COMMIT "local"
#endif

namespace sb2 {

DiagState g_diag;

const char* version_string() { return SB2_VERSION " (" SB2_COMMIT ")"; }

namespace {

std::filesystem::path g_dir;
std::mutex g_mutex;
std::deque<std::string> g_recent; // last lines, copied into a crash report
bool g_quiet = false;
std::atomic<bool> g_crashed{false};

std::string stamp(const char* fmt) {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[64];
    std::strftime(buf, sizeof buf, fmt, &tm);
    return buf;
}

const char* phase_name(int p) {
    switch (p) {
    case 1: return "launcher";
    case 2: return "building the game";
    case 3: return "game";
    default: return "start";
    }
}

#if defined(_WIN32)
std::string system_line() {
    std::string s = "Windows";
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    if (HMODULE nt = GetModuleHandleW(L"ntdll.dll"))
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")))) {
            RTL_OSVERSIONINFOW v{};
            v.dwOSVersionInfoSize = sizeof v;
            if (fn(&v) == 0)
                s += " " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + " build " +
                     std::to_string(v.dwBuildNumber);
        }
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    s += ", " + std::to_string(si.dwNumberOfProcessors) + " logical CPUs";
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof ms;
    if (GlobalMemoryStatusEx(&ms)) s += ", " + std::to_string(ms.ullTotalPhys >> 20) + " MB RAM";
    return s;
}

// "module+0xoffset" for a code address.
std::string where(const void* addr) {
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCWSTR>(addr), &mod) ||
        !mod) {
        char b[32];
        std::snprintf(b, sizeof b, "0x%p", addr);
        return b;
    }
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(mod, path, MAX_PATH);
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    char n8[MAX_PATH] = {};
    WideCharToMultiByte(CP_UTF8, 0, name, -1, n8, sizeof n8, nullptr, nullptr);
    char b[MAX_PATH + 32];
    std::snprintf(b, sizeof b, "%s+0x%llx", n8,
                  static_cast<unsigned long long>(reinterpret_cast<const char*>(addr) - reinterpret_cast<const char*>(mod)));
    return b;
}

const char* exception_name(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer division by zero";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
    case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
    case 0xE06D7363: return "C++ exception";
    default: return "exception";
    }
}

void write_report(const std::string& what, EXCEPTION_POINTERS* ep) {
    if (g_crashed.exchange(true)) return;
    const std::string base = "crash-" + stamp("%Y%m%d-%H%M%S");
    const std::filesystem::path txt = g_dir / (base + ".txt");
    {
        std::ofstream o(txt);
        o << "Speedball 2 - Brutally Enhanced " << version_string() << " crashed\n";
        o << "time: " << stamp("%Y-%m-%d %H:%M:%S") << "\n";
        o << "system: " << system_line() << "\n";
        o << "what: " << what << "\n";
        if (ep && ep->ExceptionRecord) {
            const auto* r = ep->ExceptionRecord;
            char b[64];
            std::snprintf(b, sizeof b, "0x%08lx", static_cast<unsigned long>(r->ExceptionCode));
            o << "exception: " << b << " (" << exception_name(r->ExceptionCode) << ") at " << where(r->ExceptionAddress)
              << "\n";
            if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
                o << "access: " << (r->ExceptionInformation[0] == 1 ? "write" : r->ExceptionInformation[0] == 8 ? "execute" : "read")
                  << " of 0x" << std::hex << r->ExceptionInformation[1] << std::dec << "\n";
        }
        o << "phase: " << phase_name(g_diag.phase) << ", mode: "
          << (g_diag.mode == 1 ? "Enhanced" : g_diag.mode == 0 ? "Classic" : "-") << "\n";
        char b[64];
        std::snprintf(b, sizeof b, "emulated frame %u, 68000 pc 0x%06x", static_cast<unsigned>(g_diag.frame),
                      static_cast<unsigned>(g_diag.pc));
        o << b << "\n\nstack:\n";
        void* frames[48] = {};
        const USHORT n = CaptureStackBackTrace(0, 48, frames, nullptr);
        for (USHORT i = 0; i < n; ++i) o << "  " << where(frames[i]) << "\n";
        o << "\nlast log lines:\n";
        for (const auto& l : g_recent) o << "  " << l << "\n";
    }
    // Minidump (threads, stacks, modules; no game memory beyond the stacks).
    if (HMODULE dbg = LoadLibraryW(L"dbghelp.dll")) {
        using DumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                     PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
        if (auto dump = reinterpret_cast<DumpFn>(reinterpret_cast<void*>(GetProcAddress(dbg, "MiniDumpWriteDump")))) {
            const std::wstring dmp = (g_dir / (base + ".dmp")).wstring();
            HANDLE f = CreateFileW(dmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION mei{};
                mei.ThreadId = GetCurrentThreadId();
                mei.ExceptionPointers = ep;
                mei.ClientPointers = FALSE;
                dump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, ep ? &mei : nullptr, nullptr, nullptr);
                CloseHandle(f);
            }
        }
    }
    {
        std::ofstream o(g_dir / "speedball2.log", std::ios::app);
        o << "CRASH: " << what << " -> " << txt.filename().u8string() << "\n";
    }
    if (!g_quiet) {
        const std::wstring msg =
            L"Speedball 2 - Brutally Enhanced has crashed. / ist abgestürzt.\n\n"
            L"A report was saved / Ein Bericht liegt in:\n" + txt.wstring() +
            L"\n\nPlease report it with this file and speedball2.log:\n"
            L"Bitte mit dieser Datei und speedball2.log melden:\n"
            L"https://github.com/LetsPlaymaker/speedball2-brutally-enhanced/issues";
        MessageBoxW(nullptr, msg.c_str(), L"Speedball 2 - Brutally Enhanced", MB_OK | MB_ICONERROR | MB_TOPMOST);
    }
}

LONG WINAPI on_crash(EXCEPTION_POINTERS* ep) {
    write_report("unhandled exception", ep);
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
std::string system_line() { return "unknown"; }
void write_report(const std::string& what, void*) {
    if (g_crashed.exchange(true)) return;
    std::ofstream o(g_dir / ("crash-" + stamp("%Y%m%d-%H%M%S") + ".txt"));
    o << "Speedball 2 - Brutally Enhanced " << version_string() << " crashed: " << what << "\n";
}
#endif

} // namespace

void diag_log(const std::string& line) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_dir.empty()) return;
    std::ofstream o(g_dir / "speedball2.log", std::ios::app);
    o << line << "\n";
    g_recent.push_back(line);
    if (g_recent.size() > 60) g_recent.pop_front();
}

void diag_start(const std::filesystem::path& data_dir, bool quiet) {
    g_dir = data_dir;
    g_quiet = quiet;
    std::error_code ec;
    const auto log = data_dir / "speedball2.log";
    if (std::filesystem::exists(log, ec)) std::filesystem::rename(log, data_dir / "speedball2.prev.log", ec);
    diag_log("Speedball 2 - Brutally Enhanced " + std::string(version_string()) + ", session " +
             stamp("%Y-%m-%d %H:%M:%S"));
    diag_log("system: " + system_line());
#if defined(_WIN32)
    SetUnhandledExceptionFilter(on_crash);
    static ULONG stack_reserve = 64 * 1024; // room for the report after a stack overflow
    SetThreadStackGuarantee(&stack_reserve);
    std::set_terminate([] {
        write_report("std::terminate (uncaught C++ exception)", nullptr);
        std::_Exit(3);
    });
    std::signal(SIGABRT, [](int) {
        write_report("abort", nullptr);
        std::_Exit(3);
    });
#endif
}

} // namespace sb2
