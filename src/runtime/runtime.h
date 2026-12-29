// Runs the recompiled game: dispatches to generated blocks, falls back to the
// interpreter for code without a valid block, services interrupts and
// high-level hooks, and steps the machine frame by frame.
#pragma once

#include "amiga.h"
#include "blocks.h"

#include <functional>
#include <map>
#include <set>
#include <vector>

namespace sb2 {

constexpr uint32_t kHookLoader = 0x015fe4;

class Runtime {
public:
    // `blocks` may be null: then everything runs in the interpreter.
    Runtime(amiga::Machine& m, const gen::BlockInfo* blocks, size_t count);

    // Loads the initial memory image and resets the CPU to the entry point.
    void reset(const std::vector<uint8_t>& memory, uint16_t loader_checksum);
    // Runs until the end of the current video frame. Returns false on a fatal error.
    bool run_frame();
    // Calls the game's subroutine at `addr` and runs it to its return, without
    // interrupts or frame timing. False if it does not return within `max_steps`.
    bool call(uint32_t addr, uint64_t max_steps = 5'000'000);

    // Bit k of `watch_hits` is set when code at `watch_pc[k]` is entered (cleared by the caller).
    uint32_t watch_pc[2] = {0xffffffff, 0xffffffff};
    uint32_t watch_hits = 0;
    // Called when code at one of `hook_pc` is entered (also inside call()), before it runs; the
    // CPU registers hold the routine's arguments. Must not change the machine.
    uint32_t hook_pc[4] = {0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff};
    std::function<void(uint32_t pc)> on_hook;
    bool is_hook(uint32_t pc) const {
        return pc == hook_pc[0] || pc == hook_pc[1] || pc == hook_pc[2] || pc == hook_pc[3];
    }

    // Statistics / diagnostics.
    uint64_t blocks_run = 0, interp_steps = 0, interrupts = 0;
    std::set<uint32_t> interp_entries; // code entered without a valid block
    // Optional: CPU cycles spent per block start address (native blocks only).
    std::map<uint32_t, uint64_t>* profile = nullptr;
    std::string error;

private:
    amiga::Machine& m_;
    std::vector<const gen::BlockInfo*> table_; // indexed by pc >> 1
    bool need_entry_ = true;
};

} // namespace sb2
