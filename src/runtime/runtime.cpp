#include "runtime.h"

#include "m68k/ops.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace sb2 {

Runtime::Runtime(amiga::Machine& m, const gen::BlockInfo* blocks, size_t count)
    : m_(m), table_(m68k::kRamSize / 2, nullptr) {
    for (size_t k = 0; blocks && k < count; ++k) {
        const gen::BlockInfo& b = blocks[k];
        if (b.addr < m68k::kRamSize) table_[b.addr >> 1] = &b;
    }
}

void Runtime::reset(const std::vector<uint8_t>& memory, uint16_t loader_checksum) {
    std::copy(memory.begin(), memory.end(), m_.ram.begin());
    m68k::Cpu& c = m_.cpu;
    c = m68k::Cpu{};
    c.ram = m_.ram.data();
    c.machine = &m_;
    c.sr_sys = 0x2700;
    c.a[7] = 0x7f000;       // stack set up by the decompressor
    c.d[6] = loader_checksum;
    c.pc = 0x84;
    m_.frame_start = 0;
}

bool Runtime::run_frame() {
    m68k::Cpu& c = m_.cpu;
    const uint64_t frame_end = m_.frame_start + amiga::kCyclesPerFrame;
    while (c.cycles < frame_end) {
        m_.sync();
        int lvl = m_.pending_irq();
        if (lvl && (lvl > m68k::ipl_mask(c) || lvl == 7)) {
            m68k::interrupt(c, lvl);
            ++interrupts;
            need_entry_ = true;
        }
        if (c.stopped) {
            c.cycles = std::max(c.cycles + 4, std::min(m_.next_event(), frame_end));
            continue;
        }
        const uint32_t pc = c.pc;
        if ((pc & 1) || pc >= m68k::kRamSize) {
            char b[96];
            std::snprintf(b, sizeof b, "CPU jumped to invalid address %06x", pc);
            error = b;
            return false;
        }
        if (pc == kHookLoader) { m_.hle_loader(); need_entry_ = true; continue; }
        if (pc == watch_pc[0]) watch_hits |= 1;
        else if (pc == watch_pc[1]) watch_hits |= 2;
        if (on_hook && is_hook(pc)) on_hook(pc);

        const gen::BlockInfo* b = table_[pc >> 1];
        if (b && std::memcmp(m_.ram.data() + pc, b->bytes, b->len) == 0) {
            if (profile) {
                const uint64_t t0 = c.cycles;
                b->fn(c);
                (*profile)[pc] += c.cycles - t0;
            } else {
                b->fn(c);
            }
            ++blocks_run;
            need_entry_ = true;
            continue;
        }
        if (need_entry_) interp_entries.insert(pc);
        m68k::Insn i = m68k::decode(pc, m68k::fetch_ram, &c);
        m68k::exec(c, i);
        ++interp_steps;
        need_entry_ = m68k::ends_block(i);
    }
    m_.end_frame();
    return true;
}

bool Runtime::call(uint32_t addr, uint64_t max_steps) {
    constexpr uint32_t kReturn = 0x00f00000; // never code: the call has returned when pc gets here
    m68k::Cpu& c = m_.cpu;
    c.a[7] -= 4;
    m68k::wr32(c, c.a[7], kReturn);
    c.pc = addr;
    c.stopped = false;
    for (uint64_t n = 0; n < max_steps; ++n) {
        const uint32_t pc = c.pc;
        if (pc == kReturn) return true;
        if ((pc & 1) || pc >= m68k::kRamSize || pc == kHookLoader) return false;
        if (on_hook && is_hook(pc)) on_hook(pc);
        const gen::BlockInfo* b = table_[pc >> 1];
        if (b && std::memcmp(m_.ram.data() + pc, b->bytes, b->len) == 0) {
            b->fn(c);
            continue;
        }
        m68k::Insn i = m68k::decode(pc, m68k::fetch_ram, &c);
        m68k::exec(c, i);
    }
    return false;
}

} // namespace sb2
