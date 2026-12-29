// sb2build: runs the launcher's build pipeline from the command line.
//
//   sb2build <disk.adf> <data-dir>
//
// Same steps as the launcher inside speedball2: check the disk, install it as
// <data-dir>/disk.adf, recompile, and compile the game module with the first
// compiler found. Used for testing and for players who prefer a terminal.
#include "core/utf8_args.h"
#include "launcher/builder.h"

#include <chrono>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8); // log lines are UTF-8 (paths with umlauts)
#endif
    const auto args = sb2::utf8_args(argc, argv);
    if (args.size() < 3) {
        std::fprintf(stderr, "usage: sb2build <disk.adf> <data-dir>\n");
        return 2;
    }
    sb2::BuildPaths paths;
    paths.exe_dir = sb2::exe_dir(argv[0]);
    paths.data_dir = fs::absolute(fs::u8path(args[2]));
    for (auto& tc : sb2::find_toolchains(paths.exe_dir)) std::printf("compiler found: %s (%s)\n", tc.name.c_str(), tc.exe.c_str());
    sb2::BuildCallbacks cb;
    const auto t0 = std::chrono::steady_clock::now();
    auto stamp = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    cb.log = [&](const std::string& s) { std::printf("[%6.1fs] %s\n", stamp(), s.c_str()); std::fflush(stdout); };
    cb.progress = [](float) {};
    std::string msg;
    auto r = sb2::build_game(fs::u8path(args[1]), paths, cb, msg);
    if (r != sb2::BuildResult::Ok) {
        std::fprintf(stderr, "%s\n", msg.c_str());
        return r == sb2::BuildResult::NoCompiler ? 3 : 1;
    }
    std::printf("module: %s\n", paths.module().u8string().c_str());
    return 0;
}
