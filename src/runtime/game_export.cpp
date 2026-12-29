// Entry point of the game module. Compiled together with the generated code
// (shipped in the SDK folder next to the executable).
#include "runtime/blocks.h"

#if defined(_WIN32)
#define SB2_EXPORT extern "C" __declspec(dllexport)
#else
#define SB2_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {
gen::HostApi g_host{};
}

namespace m68k {
uint32_t hw_read(Cpu& c, uint32_t addr, int size) { return g_host.hw_read(c, addr, size); }
void hw_write(Cpu& c, uint32_t addr, uint32_t value, int size) { g_host.hw_write(c, addr, value, size); }
} // namespace m68k

SB2_EXPORT const gen::GameModule* sb2_game_module(const gen::HostApi* host) {
    g_host = *host;
    static const gen::GameModule module = {
        gen::kGameAbiVersion, uint32_t(sizeof(m68k::Cpu)), uint32_t(sizeof(gen::BlockInfo)),
        gen::kSourceCrc,      gen::kBlockTable,            gen::kBlockCount,
    };
    return &module;
}
