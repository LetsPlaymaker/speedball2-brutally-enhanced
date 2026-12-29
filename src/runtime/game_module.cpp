#include "game_module.h"

#include <filesystem>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace sb2 {

const char* game_module_filename() {
#if defined(_WIN32)
    return "sb2game.dll";
#elif defined(__APPLE__)
    return "libsb2game.dylib";
#else
    return "libsb2game.so";
#endif
}

GameModuleHandle load_game_module(const std::string& path) {
    GameModuleHandle h;
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::u8path(path), ec)) {
        h.error = "not built yet";
        return h;
    }
#if defined(_WIN32)
    std::wstring w = std::filesystem::u8path(path).wstring();
    HMODULE lib = LoadLibraryW(w.c_str());
    if (!lib) { h.error = "cannot load " + path; return h; }
    auto entry = reinterpret_cast<gen::GameEntryFn>(reinterpret_cast<void*>(GetProcAddress(lib, SB2_GAME_ENTRY)));
#else
    void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) { h.error = dlerror(); return h; }
    auto entry = reinterpret_cast<gen::GameEntryFn>(dlsym(lib, SB2_GAME_ENTRY));
#endif
    h.lib = lib;
    static const gen::HostApi host = {&m68k::hw_read, &m68k::hw_write};
    const gen::GameModule* m = entry ? entry(&host) : nullptr;
    if (!m) h.error = "not a Speedball 2 game module";
    else if (m->abi_version != gen::kGameAbiVersion || m->cpu_size != sizeof(m68k::Cpu) ||
             m->blockinfo_size != sizeof(gen::BlockInfo))
        h.error = "game module was built for another version";
    else {
        h.module = m;
        return h;
    }
    unload_game_module(h);
    return h;
}

void unload_game_module(GameModuleHandle& h) {
    if (h.lib) {
#if defined(_WIN32)
        FreeLibrary(static_cast<HMODULE>(h.lib));
#else
        dlclose(h.lib);
#endif
    }
    h.lib = nullptr;
    h.module = nullptr;
}

} // namespace sb2
