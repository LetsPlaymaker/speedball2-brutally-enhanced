// Loads the game module built from the player's disk (see blocks.h).
#pragma once

#include "blocks.h"

#include <string>

namespace sb2 {

struct GameModuleHandle {
    void* lib = nullptr;
    const gen::GameModule* module = nullptr;
    std::string error;
    explicit operator bool() const { return module != nullptr; }
};

// File name of the module on this platform (sb2game.dll / libsb2game.so).
const char* game_module_filename();

// Loads and validates the module. On failure `error` says why.
GameModuleHandle load_game_module(const std::string& path);
void unload_game_module(GameModuleHandle& h);

} // namespace sb2
