// The launcher's build pipeline: player's ADF -> verified memory image ->
// recompiled C++ -> game module compiled with a C++ compiler found on the
// machine (bundled zig, Visual Studio, or g++/clang++).
#pragma once

#include "core/gamedata.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace sb2 {

struct Toolchain {
    enum class Kind { Zig, Msvc, Gnu } kind = Kind::Gnu;
    std::string exe;    // compiler executable (zig, g++, clang++), or vcvars64.bat for MSVC
    std::string name;   // for display
};

// Compilers usable for the game module, best first. `exe_dir` is searched for
// a bundled toolchain (toolchain/zig*/zig).
std::vector<Toolchain> find_toolchains(const std::filesystem::path& exe_dir);

struct BuildPaths {
    std::filesystem::path exe_dir;  // where speedball2 and its sdk/ folder live
    std::filesystem::path data_dir; // per-user data: disk.adf, game module, build files
    std::filesystem::path sdk_dir() const { return exe_dir / "sdk"; }
    std::filesystem::path disk() const { return data_dir / "disk.adf"; }
    std::filesystem::path module() const;
};

struct BuildCallbacks {
    std::function<void(const std::string&)> log;  // one line of progress text
    std::function<void(float)> progress;          // 0..1
};

enum class BuildResult { Ok, BadDisk, NoCompiler, CompileFailed };

// Checks `adf`, installs it as the player's disk, recompiles and compiles the
// game module. Runs for a minute or two; call it from a worker thread.
BuildResult build_game(const std::filesystem::path& adf, const BuildPaths& paths, const BuildCallbacks& cb,
                       std::string& message);

// UI language for messages: German if set, English otherwise.
void set_german(bool on);
const char* tr(const char* en, const char* de);

// Short description of a recognised disk ("CLS-RZR, checksum fbef").
std::string describe(const GameData& gd);

} // namespace sb2
