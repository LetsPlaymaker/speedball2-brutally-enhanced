#include "process.h"

#include <filesystem>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace sb2 {

#if defined(_WIN32)

namespace {
// Quoting rules of CommandLineToArgvW / the MSVC runtime.
void append_arg(std::wstring& cmd, const std::wstring& a) {
    if (!cmd.empty()) cmd += L' ';
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) { cmd += a; return; }
    cmd += L'"';
    size_t bs = 0;
    for (wchar_t ch : a) {
        if (ch == L'\\') { ++bs; continue; }
        if (ch == L'"') cmd.append(bs * 2 + 1, L'\\');
        else cmd.append(bs, L'\\');
        bs = 0;
        cmd += ch;
    }
    cmd.append(bs * 2, L'\\');
    cmd += L'"';
}
std::wstring widen(const std::string& s) { return std::filesystem::u8path(s).wstring(); }
} // namespace

ProcessResult run_process(const std::vector<std::string>& args, const std::string& workdir) {
    ProcessResult r;
    std::wstring cmd;
    for (auto& a : args) append_arg(cmd, widen(a));

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return r;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    std::wstring wd = widen(workdir);
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                             nullptr, wd.empty() ? nullptr : wd.c_str(), &si, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(rd);
        r.output = "cannot start " + (args.empty() ? std::string() : args[0]);
        return r;
    }
    r.started = true;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) r.output.append(buf, n);
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    r.exit_code = int(code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return r;
}

#else

ProcessResult run_process(const std::vector<std::string>& args, const std::string& workdir) {
    ProcessResult r;
    int fd[2];
    if (args.empty() || pipe(fd) != 0) return r;
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return r; }
    if (pid == 0) {
        dup2(fd[1], 1);
        dup2(fd[1], 2);
        close(fd[0]);
        close(fd[1]);
        if (!workdir.empty() && chdir(workdir.c_str()) != 0) _exit(127);
        std::vector<char*> argv;
        for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    close(fd[1]);
    r.started = true;
    char buf[4096];
    ssize_t n;
    while ((n = read(fd[0], buf, sizeof buf)) > 0) r.output.append(buf, size_t(n));
    close(fd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    r.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (r.exit_code == 127) r.started = false;
    return r;
}

#endif

} // namespace sb2
