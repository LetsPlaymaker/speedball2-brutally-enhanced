// Diagnostics for bug reports: one log per session (the previous one is kept) and a
// crash report (text + minidump) in the data folder when the program crashes.
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace sb2 {

// Program version, e.g. "1.0.0 (a1b2c3d)".
const char* version_string();

// Starts the session log in `data_dir`: speedball2.log becomes speedball2.prev.log, the
// new log begins with version, date and system. Installs the crash handler. `quiet`
// (automated tests) suppresses the message box after a crash.
void diag_start(const std::filesystem::path& data_dir, bool quiet);

// Appends one line to the session log.
void diag_log(const std::string& line);

// What the program is doing, written into a crash report (set from the main loop).
struct DiagState {
    std::atomic<uint32_t> frame{0};   // emulated frame
    std::atomic<uint32_t> pc{0};      // 68000 program counter at the frame's start
    std::atomic<int> phase{0};        // 0 start, 1 launcher, 2 build, 3 game
    std::atomic<int> mode{-1};        // 0 Classic, 1 Enhanced
};
extern DiagState g_diag;

} // namespace sb2
