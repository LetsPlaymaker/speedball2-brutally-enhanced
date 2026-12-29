#include "builder.h"

#include "core/adf.h"
#include "launcher/process.h"
#include "recomp/recomp.h"
#include "runtime/game_module.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;

namespace sb2 {
namespace {

#if defined(_WIN32)
constexpr char kPathSep = ';';
const char* const kExeSuffix = ".exe";
#else
constexpr char kPathSep = ':';
const char* const kExeSuffix = "";
#endif

std::string find_in_path(const std::string& name) {
    const char* p = std::getenv("PATH");
    if (!p) return {};
    std::string path = p;
    size_t s = 0;
    while (s <= path.size()) {
        size_t e = path.find(kPathSep, s);
        if (e == std::string::npos) e = path.size();
        if (e > s) {
            fs::path cand = fs::u8path(path.substr(s, e - s)) / (name + kExeSuffix);
            std::error_code ec;
            if (fs::is_regular_file(cand, ec)) return cand.u8string();
        }
        s = e + 1;
    }
    return {};
}

[[maybe_unused]] std::string first_line(const std::string& s) {
    auto e = s.find_first_of("\r\n");
    return e == std::string::npos ? s : s.substr(0, e);
}

// Last few lines of compiler output, for the error message.
std::string tail(const std::string& s, size_t lines) {
    std::vector<std::string> v;
    std::istringstream in(s);
    std::string l;
    while (std::getline(in, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) v.push_back(l);
    }
    std::string out;
    for (size_t k = v.size() > lines ? v.size() - lines : 0; k < v.size(); ++k) out += v[k] + "\n";
    return out;
}

bool compile_msvc(const Toolchain& tc, const fs::path& sdk, const std::vector<fs::path>& srcs, const fs::path& work,
                  const fs::path& dll, const BuildCallbacks& cb, std::string& msg) {
    fs::create_directories(work / "obj");
    std::ofstream b(work / "build_game.cmd");
    std::string mp = "/MP";
    if (const char* j = std::getenv("SB2_BUILD_JOBS")) mp += std::to_string(std::max(1, std::atoi(j)));
    // UTF-8 code page first: paths with umlauts (user names) must survive cmd.exe.
    b << "@echo off\r\n"
      << "chcp 65001 >nul\r\n"
      << "set \"VSCMD_START_DIR=" << work.u8string() << "\"\r\n"
      << "call \"" << tc.exe << "\" >nul || exit /b 1\r\n"
      << "cd /d \"" << work.u8string() << "\"\r\n"
      << "cl /nologo /c /O2 /MT /GS- /bigobj /std:c++17 /EHsc /W0 " << mp << " /I\"" << sdk.u8string() << "\"";
    for (auto& s : srcs) b << " \"" << s.u8string() << "\"";
    b << " /Fo\"obj\\\\\" || exit /b 1\r\n"
      << "link /nologo /DLL /OUT:\"" << dll.u8string() << "\" obj\\*.obj || exit /b 1\r\n";
    b.close();
    cb.log(tr("Compiling with ", "Kompiliere mit ") + tc.name + " ...");
    // Absolute script path: vcvars may change the current directory while cmd still reads the script.
    auto r = run_process({"cmd.exe", "/d", "/c", (work / "build_game.cmd").u8string()}, work.u8string());
    if (!r.started || r.exit_code != 0) {
        msg = tr("The compiler reported an error:\n", "Der Compiler meldet einen Fehler:\n") + tail(r.output, 8);
        return false;
    }
    return true;
}

bool compile_gnu(const Toolchain& tc, const fs::path& sdk, const std::vector<fs::path>& srcs, const fs::path& work,
                 const fs::path& dll, const BuildCallbacks& cb, std::string& msg) {
    fs::create_directories(work / "obj");
    std::vector<std::string> base;
    if (tc.kind == Toolchain::Kind::Zig) base = {tc.exe, "c++", "-fno-sanitize=all"};
    else base = {tc.exe};
    for (const char* f : {"-O2", "-std=c++17", "-w", "-fPIC", "-fvisibility=hidden"}) base.push_back(f);
    base.push_back("-I" + sdk.u8string());

    std::vector<std::string> objs(srcs.size());
    std::vector<std::string> errors;
    std::mutex mu;
    size_t next = 0, done = 0;
    auto worker = [&] {
        for (;;) {
            size_t k;
            {
                std::lock_guard<std::mutex> l(mu);
                if (next >= srcs.size() || !errors.empty()) return;
                k = next++;
            }
            objs[k] = (work / "obj" / (srcs[k].stem().u8string() + ".o")).u8string();
            auto args = base;
            args.insert(args.end(), {"-c", srcs[k].u8string(), "-o", objs[k]});
            auto r = run_process(args, work.u8string());
            std::lock_guard<std::mutex> l(mu);
            if (!r.started || r.exit_code != 0) errors.push_back(srcs[k].filename().u8string() + ":\n" + tail(r.output, 8));
            else {
                ++done;
                cb.log(tr("  compiled ", "  fertig: ") + srcs[k].filename().u8string());
                cb.progress(0.15f + 0.35f * float(done) / float(srcs.size()));
            }
        }
    };
    cb.log(tr("Compiling with ", "Kompiliere mit ") + tc.name + " ...");
    unsigned n = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), unsigned(srcs.size())));
    if (const char* j = std::getenv("SB2_BUILD_JOBS")) // limit parallel compiles (tests, weak machines)
        n = std::max(1u, std::min(n, unsigned(std::atoi(j))));
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < n; ++t) pool.emplace_back(worker);
    for (auto& t : pool) t.join();
    if (!errors.empty()) { msg = tr("The compiler reported an error:\n", "Der Compiler meldet einen Fehler:\n") + errors.front(); return false; }

    auto args = base;
    args.push_back("-shared");
    args.insert(args.end(), objs.begin(), objs.end());
    args.insert(args.end(), {"-o", dll.u8string()});
#if !defined(_WIN32)
    args.push_back("-s");
#endif
    cb.log(tr("Linking (the longest step, about a minute) ...", "Binde (der längste Schritt, etwa eine Minute) ..."));
    // The linker says nothing while it works (the first time zig also builds its C++
    // runtime): the bar moves on by the time, towards 98 %.
    std::atomic<bool> linked{false};
    std::thread ticker([&] {
        const auto t0 = std::chrono::steady_clock::now();
        while (!linked) {
            const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();
            cb.progress(0.5f + 0.48f * (1.0f - std::exp(-t / 30.0f)));
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    });
    auto r = run_process(args, work.u8string());
    linked = true;
    ticker.join();
    if (!r.started || r.exit_code != 0) { msg = tr("Linking failed:\n", "Binden fehlgeschlagen:\n") + tail(r.output, 8); return false; }
    return true;
}

} // namespace

namespace {
bool g_german = false;
}
void set_german(bool on) { g_german = on; }
const char* tr(const char* en, const char* de) { return g_german ? de : en; }

fs::path BuildPaths::module() const { return data_dir / game_module_filename(); }

std::vector<Toolchain> find_toolchains(const fs::path& exe_dir) {
    std::vector<Toolchain> out;
    std::error_code ec;
    // 1. Bundled zig (toolchain/zig*/zig).
    if (fs::is_directory(exe_dir / "toolchain", ec)) {
        for (auto& e : fs::directory_iterator(exe_dir / "toolchain", ec)) {
            fs::path z = e.path() / (std::string("zig") + kExeSuffix);
            if (e.is_directory() && fs::is_regular_file(z, ec)) out.push_back({Toolchain::Kind::Zig, z.u8string(), tr("bundled zig", "mitgeliefertem zig")});
        }
    }
#if defined(_WIN32)
    // 2. Visual Studio / Build Tools with the C++ workload.
    // Only when asked for (SB2_ALLOW_MSVC=1): Visual Studio's tools write into the user profile.
    const char* pf = std::getenv("SB2_ALLOW_MSVC") ? std::getenv("ProgramFiles(x86)") : nullptr;
    if (pf) {
        fs::path vswhere = fs::u8path(pf) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
        if (fs::is_regular_file(vswhere, ec)) {
            auto r = run_process({vswhere.u8string(), "-latest", "-products", "*", "-requires",
                                  "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"},
                                 "");
            std::string inst = first_line(r.output);
            fs::path vcvars = fs::u8path(inst) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
            if (!inst.empty() && fs::is_regular_file(vcvars, ec)) out.push_back({Toolchain::Kind::Msvc, vcvars.u8string(), "Visual C++"});
        }
    }
#endif
    // 3. Compilers on PATH.
    if (auto z = find_in_path("zig"); !z.empty()) out.push_back({Toolchain::Kind::Zig, z, "zig"});
#if !defined(_WIN32)
    if (auto g = find_in_path("g++"); !g.empty()) out.push_back({Toolchain::Kind::Gnu, g, "g++"});
    if (auto c = find_in_path("clang++"); !c.empty()) out.push_back({Toolchain::Kind::Gnu, c, "clang++"});
#endif
    return out;
}

std::string describe(const GameData& gd) {
    char b[160];
    std::snprintf(b, sizeof b, "%s packed, loader checksum %04x, disk CRC %08x", packer_name(gd.packer),
                  gd.original_checksum ? gd.original_checksum : gd.checksum, gd.adf_crc32);
    std::string out = b;
    if (gd.original_checksum) out += tr(" (re-release, adjusted to the original game)", " (Neuauflage, an das Originalspiel angeglichen)");
    return out;
}

BuildResult build_game(const fs::path& adf_path, const BuildPaths& in_paths, const BuildCallbacks& cb, std::string& msg) {
    std::error_code ec;
    // Compilers run in the work directory: everything must be absolute.
    BuildPaths paths = in_paths;
    paths.exe_dir = fs::absolute(paths.exe_dir, ec);
    paths.data_dir = fs::absolute(paths.data_dir, ec);
    cb.progress(0.0f);
    cb.log(tr("Reading ", "Lese ") + adf_path.filename().u8string());
    GameData gd;
    try {
        Adf adf = Adf::load(adf_path.u8string());
        gd = build_game_data(adf);
    } catch (const std::exception& e) {
        msg = std::string(tr("This is not a usable Speedball 2 (Amiga) disk image.\n", "Das ist kein verwendbares Speedball-2-Diskettenabbild (Amiga).\n")) + e.what();
        return BuildResult::BadDisk;
    }
    cb.log(tr("Disk recognised: ", "Diskette erkannt: ") + describe(gd));

    fs::create_directories(paths.data_dir, ec);
    if (!fs::equivalent(adf_path, paths.disk(), ec)) {
        fs::copy_file(adf_path, paths.disk(), fs::copy_options::overwrite_existing, ec);
        if (ec) { msg = tr("Cannot copy the disk image: ", "Diskettenabbild kann nicht kopiert werden: ") + ec.message(); return BuildResult::BadDisk; }
    }
    cb.progress(0.05f);

    cb.log(tr("Translating 68000 code to C++ ...", "Übersetze 68000-Code nach C++ ..."));
    const fs::path work = paths.data_dir / "build";
    fs::remove_all(work, ec);
    {
        // zig keeps a cache in the user profile by default, compilers write temporary files
        // to %TEMP%: both go into the data folder (nothing of the game is kept outside its
        // own folder). Inherited by every tool the build starts.
        const std::string cache = (work / "zig-cache").u8string();
        const std::string tmp = (work / "tmp").u8string();
        fs::create_directories(work / "tmp", ec);
#if defined(_WIN32)
        _putenv_s("ZIG_GLOBAL_CACHE_DIR", cache.c_str());
        _putenv_s("ZIG_LOCAL_CACHE_DIR", cache.c_str());
        _putenv_s("TEMP", tmp.c_str());
        _putenv_s("TMP", tmp.c_str());
#else
        setenv("ZIG_GLOBAL_CACHE_DIR", cache.c_str(), 1);
        setenv("ZIG_LOCAL_CACHE_DIR", cache.c_str(), 1);
#endif
    }
    RecompStats st;
    try {
        st = recompile(gd.memory, read_roots(paths.sdk_dir() / "seed_functions.txt"), work / "gen",
                       crc32(gd.memory.data(), gd.memory.size()));
    } catch (const std::exception& e) {
        msg = std::string(tr("Translation failed: ", "Übersetzung fehlgeschlagen: ")) + e.what();
        return BuildResult::CompileFailed;
    }
    cb.log("  " + std::to_string(st.blocks) + tr(" code blocks, ", " Codeblöcke, ") + std::to_string(st.insns) + tr(" instructions", " Befehle"));
    cb.progress(0.15f);

    auto tcs = find_toolchains(paths.exe_dir);
    if (tcs.empty()) {
        msg = tr("No C++ compiler found, so the game runs in compatibility mode (interpreter).\n"
                 "The compiler belongs in the folder toolchain next to speedball2 - unpack the package again "
                 "completely and build again.",
                 "Kein C++-Compiler gefunden, das Spiel läuft daher im Kompatibilitätsmodus (Interpreter).\n"
                 "Der Compiler gehört in den Ordner toolchain neben speedball2 - das Paket noch einmal "
                 "vollständig entpacken und neu bauen.");
        return BuildResult::NoCompiler;
    }
    std::vector<fs::path> srcs = st.sources;
    srcs.push_back(paths.sdk_dir() / "runtime" / "game_export.cpp");
    const fs::path out = work / game_module_filename();
    const Toolchain& tc = tcs.front();
    bool ok = tc.kind == Toolchain::Kind::Msvc ? compile_msvc(tc, paths.sdk_dir(), srcs, work, out, cb, msg)
                                               : compile_gnu(tc, paths.sdk_dir(), srcs, work, out, cb, msg);
    if (!ok) return BuildResult::CompileFailed;

    fs::remove(paths.module(), ec);
    fs::copy_file(out, paths.module(), fs::copy_options::overwrite_existing, ec);
    if (ec) { msg = tr("Cannot install the game module: ", "Spielmodul kann nicht installiert werden: ") + ec.message(); return BuildResult::CompileFailed; }
    auto check = load_game_module(paths.module().u8string());
    if (!check) { msg = tr("The built game module does not load: ", "Das gebaute Spielmodul lädt nicht: ") + check.error; return BuildResult::CompileFailed; }
    unload_game_module(check);
    cb.progress(1.0f);
    cb.log(tr("Native build ready.", "Native Fassung fertig."));
    return BuildResult::Ok;
}

} // namespace sb2
