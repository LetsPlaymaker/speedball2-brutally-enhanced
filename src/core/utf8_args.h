// Command-line arguments and the executable's own path as UTF-8 on every
// platform. On Windows, `char** argv` is in the ANSI code page, which mangles
// paths with umlauts (user names, folders); this reads the wide originals.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace sb2 {

inline std::vector<std::string> utf8_args(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    (void)argv;
    int n = 0;
    if (LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int k = 0; k < n; ++k) {
            const int len = WideCharToMultiByte(CP_UTF8, 0, w[k], -1, nullptr, 0, nullptr, nullptr);
            std::string s(len > 0 ? size_t(len - 1) : 0, '\0');
            if (len > 1) WideCharToMultiByte(CP_UTF8, 0, w[k], -1, s.data(), len, nullptr, nullptr);
            out.push_back(s);
        }
        LocalFree(w);
        if (int(out.size()) == argc) return out;
        out.clear();
    }
#endif
    for (int k = 0; k < argc; ++k) out.push_back(argv[k]);
    return out;
}

// Folder of the running executable.
inline std::filesystem::path exe_dir(const char* argv0) {
#ifdef _WIN32
    (void)argv0;
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
    if (n > 0 && n < buf.size()) return std::filesystem::path(buf.substr(0, n)).parent_path();
#endif
    return std::filesystem::absolute(std::filesystem::u8path(argv0)).parent_path();
}

} // namespace sb2
