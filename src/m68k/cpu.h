// 68000 CPU state and memory bus shared by the recompiled code and the
// fallback interpreter.
#pragma once

#include <cstdint>

#if defined(_MSC_VER)
#define M68K_INLINE __forceinline
#else
#define M68K_INLINE inline __attribute__((always_inline))
#endif

namespace m68k {

struct Cpu;

// Implemented by the machine (custom chips, CIAs). `size` is 1, 2 or 4.
uint32_t hw_read(Cpu& c, uint32_t addr, int size);
void hw_write(Cpu& c, uint32_t addr, uint32_t value, int size);

constexpr uint32_t kRamSize = 0x80000;   // 512 KB chip RAM
constexpr uint32_t kRamMask = kRamSize - 1;
constexpr uint32_t kChipMirrorEnd = 0x200000; // chip RAM mirrors up to 2 MB

struct Cpu {
    uint32_t d[8] = {};
    uint32_t a[8] = {};
    uint32_t pc = 0;
    // Condition codes, each 0 or 1.
    uint32_t fx = 0, fn = 0, fz = 0, fv = 0, fc = 0;
    // System byte: T (bit 15), S (bit 13), IPL mask (bits 8-10).
    uint32_t sr_sys = 0x2700;
    uint32_t other_sp = 0; // USP when in supervisor mode, SSP otherwise
    bool stopped = false;
    uint64_t cycles = 0;
    uint8_t* ram = nullptr;
    void* machine = nullptr;
};

// ---- Status register --------------------------------------------------------

M68K_INLINE uint32_t get_ccr(const Cpu& c) {
    return c.fx << 4 | c.fn << 3 | c.fz << 2 | c.fv << 1 | c.fc;
}
M68K_INLINE void set_ccr(Cpu& c, uint32_t v) {
    c.fx = (v >> 4) & 1; c.fn = (v >> 3) & 1; c.fz = (v >> 2) & 1; c.fv = (v >> 1) & 1; c.fc = v & 1;
}
M68K_INLINE uint32_t get_sr(const Cpu& c) { return (c.sr_sys & 0xa700) | get_ccr(c); }
M68K_INLINE void set_sr(Cpu& c, uint32_t v) {
    uint32_t old_s = c.sr_sys & 0x2000;
    c.sr_sys = v & 0xa700;
    set_ccr(c, v);
    if ((v & 0x2000) != old_s) { uint32_t t = c.a[7]; c.a[7] = c.other_sp; c.other_sp = t; }
}

// ---- Memory -----------------------------------------------------------------

#ifdef M68K_FLAT_MEMORY
// Test builds: flat 16 MB address space in c.ram, no hardware.
M68K_INLINE uint32_t rd8(Cpu& c, uint32_t a) { return c.ram[a & 0xffffff]; }
M68K_INLINE uint32_t rd16(Cpu& c, uint32_t a) { return uint32_t(rd8(c, a)) << 8 | rd8(c, a + 1); }
M68K_INLINE uint32_t rd32(Cpu& c, uint32_t a) { return rd16(c, a) << 16 | rd16(c, a + 2); }
M68K_INLINE void wr8(Cpu& c, uint32_t a, uint32_t v) { c.ram[a & 0xffffff] = uint8_t(v); }
M68K_INLINE void wr16(Cpu& c, uint32_t a, uint32_t v) { wr8(c, a, v >> 8); wr8(c, a + 1, v); }
M68K_INLINE void wr32(Cpu& c, uint32_t a, uint32_t v) { wr16(c, a, v >> 16); wr16(c, a + 2, v); }
#else
M68K_INLINE bool is_ram(uint32_t a) { return a < kChipMirrorEnd; }

M68K_INLINE uint32_t rd8(Cpu& c, uint32_t a) {
    a &= 0xffffff;
    if (is_ram(a)) return c.ram[a & kRamMask];
    return hw_read(c, a, 1);
}
M68K_INLINE uint32_t rd16(Cpu& c, uint32_t a) {
    a &= 0xffffff;
    if (is_ram(a)) { const uint8_t* p = c.ram + (a & kRamMask & ~1u); return uint32_t(p[0]) << 8 | p[1]; }
    return hw_read(c, a, 2);
}
M68K_INLINE uint32_t rd32(Cpu& c, uint32_t a) {
    a &= 0xffffff;
    if (is_ram(a) && (a & kRamMask) <= kRamSize - 4) {
        const uint8_t* p = c.ram + (a & kRamMask & ~1u);
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }
    return rd16(c, a) << 16 | rd16(c, a + 2);
}
M68K_INLINE void wr8(Cpu& c, uint32_t a, uint32_t v) {
    a &= 0xffffff;
    if (is_ram(a)) { c.ram[a & kRamMask] = uint8_t(v); return; }
    hw_write(c, a, v & 0xff, 1);
}
M68K_INLINE void wr16(Cpu& c, uint32_t a, uint32_t v) {
    a &= 0xffffff;
    if (is_ram(a)) { uint8_t* p = c.ram + (a & kRamMask & ~1u); p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); return; }
    hw_write(c, a, v & 0xffff, 2);
}
M68K_INLINE void wr32(Cpu& c, uint32_t a, uint32_t v) {
    a &= 0xffffff;
    if (is_ram(a) && (a & kRamMask) <= kRamSize - 4) {
        uint8_t* p = c.ram + (a & kRamMask & ~1u);
        p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
        return;
    }
    wr16(c, a, v >> 16);
    wr16(c, a + 2, v);
}
#endif

template <int SZ> M68K_INLINE uint32_t rd(Cpu& c, uint32_t a) {
    if constexpr (SZ == 1) return rd8(c, a);
    else if constexpr (SZ == 2) return rd16(c, a);
    else return rd32(c, a);
}
template <int SZ> M68K_INLINE void wr(Cpu& c, uint32_t a, uint32_t v) {
    if constexpr (SZ == 1) wr8(c, a, v);
    else if constexpr (SZ == 2) wr16(c, a, v);
    else wr32(c, a, v);
}

// ---- Exceptions -------------------------------------------------------------

// Standard group 1/2 exception frame: push PC and SR, enter supervisor mode.
inline void exception(Cpu& c, int vector, uint32_t return_pc) {
    uint32_t old_sr = get_sr(c);
    set_sr(c, (old_sr | 0x2000) & ~0x8000u);
    c.a[7] -= 4; wr32(c, c.a[7], return_pc);
    c.a[7] -= 2; wr16(c, c.a[7], old_sr);
    c.pc = rd32(c, uint32_t(vector) * 4);
}

// Autovectored interrupt at `level` (1-7). Caller checks the mask.
inline void interrupt(Cpu& c, int level) {
    c.stopped = false;
    exception(c, 24 + level, c.pc);
    c.sr_sys = (c.sr_sys & ~0x0700u) | uint32_t(level) << 8;
    c.cycles += 44;
}

inline int ipl_mask(const Cpu& c) { return (c.sr_sys >> 8) & 7; }

} // namespace m68k
