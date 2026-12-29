// Semantics of every 68000 instruction, shared by recompiled code and the
// interpreter. Each op takes the CPU and a decoded instruction; recompiled
// code passes the instruction as a constexpr so the compiler folds the
// operand decoding away.
//
// Contract: ops that end a basic block (decode.h: ends_block) always set c.pc.
// Other ops never touch c.pc.
#pragma once

#include "cpu.h"
#include "decode.h"

namespace m68k {

template <int SZ> constexpr uint32_t mask() { return SZ == 1 ? 0xffu : SZ == 2 ? 0xffffu : 0xffffffffu; }
template <int SZ> constexpr uint32_t msb() { return SZ == 1 ? 0x80u : SZ == 2 ? 0x8000u : 0x80000000u; }
M68K_INLINE uint32_t sx8(uint32_t v) { return uint32_t(int32_t(int8_t(uint8_t(v)))); }
M68K_INLINE uint32_t sx16(uint32_t v) { return uint32_t(int32_t(int16_t(uint16_t(v)))); }
template <int SZ> M68K_INLINE uint32_t sext(uint32_t v) {
    if constexpr (SZ == 1) return sx8(v);
    else if constexpr (SZ == 2) return sx16(v);
    else return v;
}

// ---- Effective addresses -----------------------------------------------------

enum LocKind : uint8_t { LOC_MEM, LOC_D, LOC_A, LOC_IMM };
struct Loc { uint32_t addr; uint8_t kind; uint8_t reg; };

M68K_INLINE uint32_t index_value(const Cpu& c, const Ea& e) {
    uint32_t x = e.xreg < 8 ? c.d[e.xreg] : c.a[e.xreg - 8];
    return e.xlong ? x : sx16(x);
}

template <int SZ> M68K_INLINE Loc ea_loc(Cpu& c, const Ea& e) {
    constexpr uint32_t step_default = SZ == 0 ? 4 : SZ;
    switch (e.mode) {
    case EA_D: return {0, LOC_D, e.reg};
    case EA_A: return {0, LOC_A, e.reg};
    case EA_IND: return {c.a[e.reg], LOC_MEM, 0};
    case EA_POSTINC: {
        uint32_t a = c.a[e.reg];
        c.a[e.reg] += (SZ == 1 && e.reg == 7) ? 2 : step_default;
        return {a, LOC_MEM, 0};
    }
    case EA_PREDEC:
        c.a[e.reg] -= (SZ == 1 && e.reg == 7) ? 2 : step_default;
        return {c.a[e.reg], LOC_MEM, 0};
    case EA_DISP: return {c.a[e.reg] + uint32_t(e.disp), LOC_MEM, 0};
    case EA_INDEX: return {c.a[e.reg] + uint32_t(e.disp) + index_value(c, e), LOC_MEM, 0};
    case EA_ABS: return {e.val, LOC_MEM, 0};
    case EA_PCINDEX: return {e.val + index_value(c, e), LOC_MEM, 0};
    case EA_IMM: return {e.val, LOC_IMM, 0};
    default: return {0, LOC_IMM, 0};
    }
}

template <int SZ> M68K_INLINE uint32_t read_loc(Cpu& c, const Loc& l) {
    switch (l.kind) {
    case LOC_D: return c.d[l.reg] & mask<SZ>();
    case LOC_A: return c.a[l.reg] & mask<SZ>();
    case LOC_IMM: return l.addr & mask<SZ>();
    default: return rd<SZ>(c, l.addr);
    }
}

template <int SZ> M68K_INLINE void write_loc(Cpu& c, const Loc& l, uint32_t v) {
    switch (l.kind) {
    case LOC_D: c.d[l.reg] = (c.d[l.reg] & ~mask<SZ>()) | (v & mask<SZ>()); break;
    case LOC_A: c.a[l.reg] = v; break;
    case LOC_IMM: break;
    default: wr<SZ>(c, l.addr, v); break;
    }
}

template <int SZ> M68K_INLINE uint32_t rd_ea(Cpu& c, const Ea& e) { return read_loc<SZ>(c, ea_loc<SZ>(c, e)); }
template <int SZ> M68K_INLINE void wr_ea(Cpu& c, const Ea& e, uint32_t v) { write_loc<SZ>(c, ea_loc<SZ>(c, e), v); }

// ---- Flags -------------------------------------------------------------------

template <int SZ> M68K_INLINE void flags_logic(Cpu& c, uint32_t r) {
    c.fn = (r & msb<SZ>()) ? 1 : 0;
    c.fz = (r & mask<SZ>()) == 0;
    c.fv = 0;
    c.fc = 0;
}

template <int SZ> M68K_INLINE uint32_t do_add(Cpu& c, uint32_t s, uint32_t d, uint32_t x, bool sticky_z) {
    const uint32_t r = (d + s + x) & mask<SZ>();
    c.fn = (r & msb<SZ>()) ? 1 : 0;
    if (sticky_z) { if (r) c.fz = 0; } else c.fz = r == 0;
    c.fv = (((s ^ r) & (d ^ r)) & msb<SZ>()) ? 1 : 0;
    c.fc = c.fx = (((s & d) | (~r & (s | d))) & msb<SZ>()) ? 1 : 0;
    return r;
}

template <int SZ> M68K_INLINE uint32_t do_sub(Cpu& c, uint32_t s, uint32_t d, uint32_t x, bool sticky_z, bool set_x) {
    const uint32_t r = (d - s - x) & mask<SZ>();
    c.fn = (r & msb<SZ>()) ? 1 : 0;
    if (sticky_z) { if (r) c.fz = 0; } else c.fz = r == 0;
    c.fv = (((s ^ d) & (r ^ d)) & msb<SZ>()) ? 1 : 0;
    c.fc = (((s & ~d) | (r & ~d) | (s & r)) & msb<SZ>()) ? 1 : 0;
    if (set_x) c.fx = c.fc;
    return r;
}

M68K_INLINE bool test_cc(const Cpu& c, int cc) {
    switch (cc) {
    case 0: return true;
    case 1: return false;
    case 2: return !c.fc && !c.fz;
    case 3: return c.fc || c.fz;
    case 4: return !c.fc;
    case 5: return c.fc;
    case 6: return !c.fz;
    case 7: return c.fz;
    case 8: return !c.fv;
    case 9: return c.fv;
    case 10: return !c.fn;
    case 11: return c.fn;
    case 12: return c.fn == c.fv;
    case 13: return c.fn != c.fv;
    case 14: return !c.fz && c.fn == c.fv;
    default: return c.fz || c.fn != c.fv;
    }
}

M68K_INLINE void push32(Cpu& c, uint32_t v) { c.a[7] -= 4; wr32(c, c.a[7], v); }
M68K_INLINE uint32_t pop32(Cpu& c) { uint32_t v = rd32(c, c.a[7]); c.a[7] += 4; return v; }

// ---- ALU ---------------------------------------------------------------------

template <int SZ> M68K_INLINE void op_add(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<SZ>(c, i.s);
    Loc l = ea_loc<SZ>(c, i.d);
    write_loc<SZ>(c, l, do_add<SZ>(c, s, read_loc<SZ>(c, l), 0, false));
}
template <int SZ> M68K_INLINE void op_sub(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<SZ>(c, i.s);
    Loc l = ea_loc<SZ>(c, i.d);
    write_loc<SZ>(c, l, do_sub<SZ>(c, s, read_loc<SZ>(c, l), 0, false, true));
}
template <int SZ> M68K_INLINE void op_cmp(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<SZ>(c, i.s);
    uint32_t d = rd_ea<SZ>(c, i.d);
    do_sub<SZ>(c, s, d, 0, false, false);
}
template <int SZ> M68K_INLINE void op_addx(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<SZ>(c, i.s);
    Loc l = ea_loc<SZ>(c, i.d);
    write_loc<SZ>(c, l, do_add<SZ>(c, s, read_loc<SZ>(c, l), c.fx, true));
}
template <int SZ> M68K_INLINE void op_subx(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<SZ>(c, i.s);
    Loc l = ea_loc<SZ>(c, i.d);
    write_loc<SZ>(c, l, do_sub<SZ>(c, s, read_loc<SZ>(c, l), c.fx, true, true));
}
template <int SZ> M68K_INLINE void op_adda(Cpu& c, const Insn& i) {
    uint32_t s = sext<SZ>(rd_ea<SZ>(c, i.s));
    c.a[i.d.reg] += s;
}
template <int SZ> M68K_INLINE void op_suba(Cpu& c, const Insn& i) {
    uint32_t s = sext<SZ>(rd_ea<SZ>(c, i.s));
    c.a[i.d.reg] -= s;
}
template <int SZ> M68K_INLINE void op_cmpa(Cpu& c, const Insn& i) {
    uint32_t s = sext<SZ>(rd_ea<SZ>(c, i.s));
    do_sub<4>(c, s, c.a[i.d.reg], 0, false, false);
}

#define M68K_LOGIC_OP(name, expr)                                    \
    template <int SZ> M68K_INLINE void name(Cpu& c, const Insn& i) { \
        uint32_t s = rd_ea<SZ>(c, i.s);                              \
        Loc l = ea_loc<SZ>(c, i.d);                                  \
        uint32_t d = read_loc<SZ>(c, l);                             \
        uint32_t r = (expr) & mask<SZ>();                            \
        flags_logic<SZ>(c, r);                                       \
        write_loc<SZ>(c, l, r);                                      \
    }
M68K_LOGIC_OP(op_or, d | s)
M68K_LOGIC_OP(op_and, d & s)
M68K_LOGIC_OP(op_eor, d ^ s)
#undef M68K_LOGIC_OP

// SZ 1 = CCR, 2 = SR
template <int SZ> M68K_INLINE void op_orsr(Cpu& c, const Insn& i) {
    if constexpr (SZ == 1) set_ccr(c, get_ccr(c) | (i.s.val & 0x1f));
    else set_sr(c, get_sr(c) | i.s.val);
    c.pc = i.next;
}
template <int SZ> M68K_INLINE void op_andsr(Cpu& c, const Insn& i) {
    if constexpr (SZ == 1) set_ccr(c, get_ccr(c) & i.s.val);
    else set_sr(c, get_sr(c) & i.s.val);
    c.pc = i.next;
}
template <int SZ> M68K_INLINE void op_eorsr(Cpu& c, const Insn& i) {
    if constexpr (SZ == 1) set_ccr(c, get_ccr(c) ^ (i.s.val & 0x1f));
    else set_sr(c, get_sr(c) ^ i.s.val);
    c.pc = i.next;
}

// ---- BCD ---------------------------------------------------------------------
// Including the "undefined" N/V results, as measured on hardware
// (binary-sum-then-correct formulation, cf. flamewing's 68000 BCD notes).

M68K_INLINE uint32_t bcd_add(Cpu& c, uint32_t s, uint32_t d) {
    const uint32_t ss = s + d + c.fx;
    const uint32_t bc = ((s & d) | (~ss & (s | d))) & 0x88;
    const uint32_t dc = (((ss + 0x66) ^ ss) & 0x110) >> 1;
    const uint32_t corf = (bc | dc) - ((bc | dc) >> 2);
    const uint32_t rr = ss + corf;
    c.fc = c.fx = ((bc | (ss & ~rr)) >> 7) & 1;
    c.fv = ((~ss & rr) >> 7) & 1;
    const uint32_t r = rr & 0xff;
    c.fn = r >> 7;
    if (r) c.fz = 0;
    return r;
}
M68K_INLINE uint32_t bcd_sub(Cpu& c, uint32_t s, uint32_t d) {
    const uint32_t dd = d - s - c.fx;
    const uint32_t bc = ((~d & s) | (dd & ~(d ^ s))) & 0x88;
    const uint32_t corf = bc - (bc >> 2);
    const uint32_t rr = dd - corf;
    c.fc = c.fx = ((bc | (~dd & rr)) >> 7) & 1;
    c.fv = ((dd & ~rr) >> 7) & 1;
    const uint32_t r = rr & 0xff;
    c.fn = r >> 7;
    if (r) c.fz = 0;
    return r;
}
template <int SZ> M68K_INLINE void op_abcd(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<1>(c, i.s);
    Loc l = ea_loc<1>(c, i.d);
    write_loc<1>(c, l, bcd_add(c, s, read_loc<1>(c, l)));
}
template <int SZ> M68K_INLINE void op_sbcd(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<1>(c, i.s);
    Loc l = ea_loc<1>(c, i.d);
    write_loc<1>(c, l, bcd_sub(c, s, read_loc<1>(c, l)));
}
template <int SZ> M68K_INLINE void op_nbcd(Cpu& c, const Insn& i) {
    Loc l = ea_loc<1>(c, i.d);
    write_loc<1>(c, l, bcd_sub(c, read_loc<1>(c, l), 0));
}

// ---- Moves -------------------------------------------------------------------

template <int SZ> M68K_INLINE void op_move(Cpu& c, const Insn& i) {
    uint32_t v = rd_ea<SZ>(c, i.s);
    wr_ea<SZ>(c, i.d, v);
    flags_logic<SZ>(c, v);
}
template <int SZ> M68K_INLINE void op_movea(Cpu& c, const Insn& i) {
    c.a[i.d.reg] = sext<SZ>(rd_ea<SZ>(c, i.s));
}
template <int SZ> M68K_INLINE void op_moveq(Cpu& c, const Insn& i) {
    c.d[i.d.reg] = i.s.val;
    flags_logic<4>(c, i.s.val);
}
template <int SZ> M68K_INLINE void op_move_from_sr(Cpu& c, const Insn& i) { wr_ea<2>(c, i.d, get_sr(c)); }
template <int SZ> M68K_INLINE void op_move_to_ccr(Cpu& c, const Insn& i) { set_ccr(c, rd_ea<2>(c, i.s)); }
template <int SZ> M68K_INLINE void op_move_to_sr(Cpu& c, const Insn& i) {
    uint32_t v = rd_ea<2>(c, i.s);
    set_sr(c, v);
    c.pc = i.next;
}
template <int SZ> M68K_INLINE void op_move_usp(Cpu& c, const Insn& i) {
    if (i.r1) c.a[i.r2] = c.other_sp; // USP -> An (supervisor mode)
    else c.other_sp = c.a[i.r2];
}

M68K_INLINE uint32_t& reg_ref(Cpu& c, int n) { return n < 8 ? c.d[n] : c.a[n - 8]; }

template <int SZ> M68K_INLINE void op_movem(Cpu& c, const Insn& i) {
    const uint16_t m = i.imm;
    int n = 0;
    if (i.r1 == 0) { // registers -> memory
        if (i.d.mode == EA_PREDEC) {
            uint32_t addr = c.a[i.d.reg];
            for (int k = 0; k < 16; ++k)
                if (m & (1u << k)) { addr -= SZ; wr<SZ>(c, addr, reg_ref(c, 15 - k)); ++n; }
            c.a[i.d.reg] = addr;
        } else {
            uint32_t addr = ea_loc<SZ>(c, i.d).addr;
            for (int k = 0; k < 16; ++k)
                if (m & (1u << k)) { wr<SZ>(c, addr, reg_ref(c, k)); addr += SZ; ++n; }
        }
    } else { // memory -> registers (words are sign-extended)
        const bool post = i.s.mode == EA_POSTINC;
        uint32_t addr = post ? c.a[i.s.reg] : ea_loc<SZ>(c, i.s).addr;
        for (int k = 0; k < 16; ++k)
            if (m & (1u << k)) { reg_ref(c, k) = sext<SZ>(rd<SZ>(c, addr)); addr += SZ; ++n; }
        if (post) c.a[i.s.reg] = addr;
    }
    c.cycles += uint64_t(n) * (SZ == 4 ? 8 : 4);
}

template <int SZ> M68K_INLINE void op_movep(Cpu& c, const Insn& i) {
    uint32_t addr = c.a[i.d.reg] + uint32_t(i.d.disp);
    if (i.r1) {
        uint32_t v = c.d[i.r2];
        for (int k = SZ - 1; k >= 0; --k) { wr8(c, addr, v >> (k * 8)); addr += 2; }
    } else {
        uint32_t v = 0;
        for (int k = 0; k < SZ; ++k) { v = v << 8 | rd8(c, addr); addr += 2; }
        c.d[i.r2] = (c.d[i.r2] & ~mask<SZ>()) | v;
    }
}

// ---- Bit operations (SZ 4 = data register, 1 = memory byte) ---------------------

template <int SZ> M68K_INLINE uint32_t bit_number(Cpu& c, const Insn& i) {
    uint32_t b = i.s.mode == EA_D ? c.d[i.s.reg] : i.s.val;
    return b & (SZ == 4 ? 31 : 7);
}
template <int SZ> M68K_INLINE void op_btst(Cpu& c, const Insn& i) {
    uint32_t b = bit_number<SZ>(c, i);
    c.fz = ((rd_ea<SZ>(c, i.d) >> b) & 1) ^ 1;
}
#define M68K_BIT_OP(name, expr)                                      \
    template <int SZ> M68K_INLINE void name(Cpu& c, const Insn& i) { \
        uint32_t b = bit_number<SZ>(c, i);                           \
        Loc l = ea_loc<SZ>(c, i.d);                                  \
        uint32_t v = read_loc<SZ>(c, l);                             \
        c.fz = ((v >> b) & 1) ^ 1;                                   \
        if (SZ == 4 && i.s.mode == EA_D && b >= 16) c.cycles += 2;   \
        write_loc<SZ>(c, l, expr);                                   \
    }
M68K_BIT_OP(op_bchg, v ^ (1u << b))
M68K_BIT_OP(op_bclr, v & ~(1u << b))
M68K_BIT_OP(op_bset, v | (1u << b))
#undef M68K_BIT_OP

// ---- Single operand ------------------------------------------------------------

template <int SZ> M68K_INLINE void op_negx(Cpu& c, const Insn& i) {
    Loc l = ea_loc<SZ>(c, i.d);
    write_loc<SZ>(c, l, do_sub<SZ>(c, read_loc<SZ>(c, l), 0, c.fx, true, true));
}
template <int SZ> M68K_INLINE void op_clr(Cpu& c, const Insn& i) {
    wr_ea<SZ>(c, i.d, 0);
    c.fn = 0; c.fz = 1; c.fv = 0; c.fc = 0;
}
template <int SZ> M68K_INLINE void op_neg(Cpu& c, const Insn& i) {
    Loc l = ea_loc<SZ>(c, i.d);
    write_loc<SZ>(c, l, do_sub<SZ>(c, read_loc<SZ>(c, l), 0, 0, false, true));
}
template <int SZ> M68K_INLINE void op_not(Cpu& c, const Insn& i) {
    Loc l = ea_loc<SZ>(c, i.d);
    uint32_t r = ~read_loc<SZ>(c, l) & mask<SZ>();
    flags_logic<SZ>(c, r);
    write_loc<SZ>(c, l, r);
}
template <int SZ> M68K_INLINE void op_tst(Cpu& c, const Insn& i) { flags_logic<SZ>(c, rd_ea<SZ>(c, i.d)); }
template <int SZ> M68K_INLINE void op_tas(Cpu& c, const Insn& i) {
    Loc l = ea_loc<1>(c, i.d);
    uint32_t v = read_loc<1>(c, l);
    flags_logic<1>(c, v);
    write_loc<1>(c, l, v | 0x80);
}
template <int SZ> M68K_INLINE void op_swap(Cpu& c, const Insn& i) {
    uint32_t& r = c.d[i.d.reg];
    r = r << 16 | r >> 16;
    flags_logic<4>(c, r);
}
template <int SZ> M68K_INLINE void op_ext(Cpu& c, const Insn& i) {
    uint32_t& r = c.d[i.d.reg];
    if constexpr (SZ == 2) { r = (r & 0xffff0000u) | (sx8(r) & 0xffff); flags_logic<2>(c, r); }
    else { r = sx16(r); flags_logic<4>(c, r); }
}
template <int SZ> M68K_INLINE void op_exg(Cpu& c, const Insn& i) {
    uint32_t& x = i.s.mode == EA_D ? c.d[i.s.reg] : c.a[i.s.reg];
    uint32_t& y = i.d.mode == EA_D ? c.d[i.d.reg] : c.a[i.d.reg];
    uint32_t t = x; x = y; y = t;
}
template <int SZ> M68K_INLINE void op_lea(Cpu& c, const Insn& i) { c.a[i.d.reg] = ea_loc<4>(c, i.s).addr; }
template <int SZ> M68K_INLINE void op_pea(Cpu& c, const Insn& i) { uint32_t a = ea_loc<4>(c, i.s).addr; push32(c, a); }
template <int SZ> M68K_INLINE void op_link(Cpu& c, const Insn& i) {
    const uint32_t v = c.a[i.r2] - (i.r2 == 7 ? 4 : 0); // LINK A7 stores the pre-decremented SP
    push32(c, v);
    c.a[i.r2] = c.a[7];
    c.a[7] += i.s.val;
}
template <int SZ> M68K_INLINE void op_unlk(Cpu& c, const Insn& i) {
    c.a[7] = c.a[i.r2];
    c.a[i.r2] = pop32(c);
}

// ---- Multiply / divide ---------------------------------------------------------

template <int SZ> M68K_INLINE void op_mulu(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<2>(c, i.s);
    for (uint32_t t = s; t; t &= t - 1) c.cycles += 2; // 2 per set bit
    uint32_t r = (c.d[i.d.reg] & 0xffff) * s;
    c.d[i.d.reg] = r;
    flags_logic<4>(c, r);
}
template <int SZ> M68K_INLINE void op_muls(Cpu& c, const Insn& i) {
    int32_t s = int16_t(uint16_t(rd_ea<2>(c, i.s)));
    for (uint32_t t = ((uint32_t(s) << 1) ^ uint32_t(s)) & 0xffff; t; t &= t - 1) c.cycles += 2; // 01/10 pairs
    uint32_t r = uint32_t(int32_t(int16_t(uint16_t(c.d[i.d.reg]))) * s);
    c.d[i.d.reg] = r;
    flags_logic<4>(c, r);
}
// Exact DIVU/DIVS timings after Jorge Cwik's analysis of the 68000 microcode.
M68K_INLINE uint32_t divu_cycles(uint32_t dividend, uint32_t divisor) {
    if ((dividend >> 16) >= divisor) return 10;
    uint32_t mcycles = 38;
    const uint32_t hdivisor = divisor << 16;
    for (int k = 0; k < 15; ++k) {
        const uint32_t temp = dividend;
        dividend <<= 1;
        if (int32_t(temp) < 0) dividend -= hdivisor;
        else {
            mcycles += 2;
            if (dividend >= hdivisor) { dividend -= hdivisor; --mcycles; }
        }
    }
    return mcycles * 2;
}
M68K_INLINE uint32_t divs_cycles(int32_t dividend, int16_t divisor) {
    uint32_t mcycles = 6;
    if (dividend < 0) ++mcycles;
    const uint32_t adividend = dividend < 0 ? uint32_t(-int64_t(dividend)) : uint32_t(dividend);
    const uint32_t adivisor = divisor < 0 ? uint32_t(-int32_t(divisor)) : uint32_t(divisor);
    if ((adividend >> 16) >= adivisor) return (mcycles + 2) * 2;
    uint32_t aquot = adividend / adivisor;
    if (aquot >= 0x8000) return (mcycles + 2) * 2; // signed overflow, detected early
    mcycles += 55;
    if (divisor >= 0) { if (dividend >= 0) --mcycles; else ++mcycles; }
    for (int k = 0; k < 15; ++k) { if (int16_t(aquot) >= 0) ++mcycles; aquot <<= 1; }
    return mcycles * 2;
}

template <int SZ> M68K_INLINE void op_divu(Cpu& c, const Insn& i) {
    uint32_t s = rd_ea<2>(c, i.s);
    if (s == 0) { c.fn = c.fz = c.fv = c.fc = 0; exception(c, 5, i.next); c.cycles += 38; return; }
    uint32_t d = c.d[i.d.reg];
    c.cycles += divu_cycles(d, s);
    uint32_t q = d / s, r = d % s;
    c.fc = 0;
    if (q > 0xffff) c.fv = 1;
    else {
        c.d[i.d.reg] = r << 16 | q;
        c.fv = 0; c.fn = (q >> 15) & 1; c.fz = q == 0;
    }
    c.pc = i.next;
}
template <int SZ> M68K_INLINE void op_divs(Cpu& c, const Insn& i) {
    int32_t s = int16_t(uint16_t(rd_ea<2>(c, i.s)));
    if (s == 0) { c.fn = c.fz = c.fv = c.fc = 0; exception(c, 5, i.next); c.cycles += 38; return; }
    int64_t d = int32_t(c.d[i.d.reg]);
    c.cycles += divs_cycles(int32_t(d), int16_t(s));
    int64_t q = d / s, r = d % s;
    c.fc = 0;
    if (q > 32767 || q < -32768) c.fv = 1;
    else {
        c.d[i.d.reg] = (uint32_t(r) & 0xffff) << 16 | (uint32_t(q) & 0xffff);
        c.fv = 0; c.fn = (uint32_t(q) >> 15) & 1; c.fz = (q & 0xffff) == 0;
    }
    c.pc = i.next;
}
template <int SZ> M68K_INLINE void op_chk(Cpu& c, const Insn& i) {
    int32_t bound = int16_t(uint16_t(rd_ea<2>(c, i.s)));
    int32_t v = int16_t(uint16_t(c.d[i.d.reg]));
    c.fz = v == 0; c.fv = 0; c.fc = 0;
    if (v < 0) { c.fn = 1; exception(c, 6, i.next); c.cycles += v > bound ? 28 : 30; return; }
    if (v > bound) { c.fn = 0; exception(c, 6, i.next); c.cycles += 28; return; }
    c.pc = i.next;
}

// ---- Shifts and rotates ----------------------------------------------------------

template <int SZ> M68K_INLINE void op_shift(Cpu& c, const Insn& i) {
    const uint32_t cnt = i.s.mode == EA_D ? (c.d[i.s.reg] & 63) : i.s.val;
    Loc l = ea_loc<SZ>(c, i.d);
    uint32_t v = read_loc<SZ>(c, l);
    const bool left = i.r2;
    uint32_t cf = 0, vf = 0;
    for (uint32_t k = 0; k < cnt; ++k) {
        uint32_t out = left ? (v & msb<SZ>()) != 0 : (v & 1);
        switch (i.r1) {
        case SH_AS:
            if (left) { v = (v << 1) & mask<SZ>(); if (((v & msb<SZ>()) != 0) != (out != 0)) vf = 1; }
            else v = (v >> 1) | (v & msb<SZ>());
            c.fx = out;
            break;
        case SH_LS:
            v = left ? (v << 1) & mask<SZ>() : v >> 1;
            c.fx = out;
            break;
        case SH_ROX:
            v = left ? ((v << 1) | c.fx) & mask<SZ>() : (v >> 1) | (c.fx ? msb<SZ>() : 0);
            c.fx = out;
            break;
        default:
            v = left ? ((v << 1) | out) & mask<SZ>() : (v >> 1) | (out ? msb<SZ>() : 0);
            break;
        }
        cf = out;
    }
    if (cnt == 0) cf = i.r1 == SH_ROX ? c.fx : 0;
    if (i.r1 == SH_AS && !left && cnt > SZ * 8) { cf = 0; c.fx = 0; }
    c.fc = cf;
    c.fv = vf;
    c.fn = (v & msb<SZ>()) ? 1 : 0;
    c.fz = v == 0;
    write_loc<SZ>(c, l, v);
    if (i.d.mode == EA_D) c.cycles += 2 * cnt;
}

// ---- Control flow ----------------------------------------------------------------

template <int SZ> M68K_INLINE void op_scc(Cpu& c, const Insn& i) {
    const bool t = test_cc(c, i.cc);
    if (t && i.d.mode == EA_D) c.cycles += 2;
    wr_ea<1>(c, i.d, t ? 0xff : 0);
}
template <int SZ> M68K_INLINE void op_dbcc(Cpu& c, const Insn& i) {
    if (test_cc(c, i.cc)) { c.pc = i.next; c.cycles += 2; return; }
    uint32_t w = (c.d[i.r2] - 1) & 0xffff;
    c.d[i.r2] = (c.d[i.r2] & 0xffff0000u) | w;
    if (w != 0xffff) c.pc = i.target;
    else { c.pc = i.next; c.cycles += 4; }
}
template <int SZ> M68K_INLINE void op_bcc(Cpu& c, const Insn& i) {
    if (test_cc(c, i.cc)) { c.pc = i.target; c.cycles = c.cycles + 10 - i.cyc; }
    else c.pc = i.next;
}
template <int SZ> M68K_INLINE void op_bra(Cpu& c, const Insn& i) { c.pc = i.target; }
template <int SZ> M68K_INLINE void op_bsr(Cpu& c, const Insn& i) { push32(c, i.next); c.pc = i.target; }
template <int SZ> M68K_INLINE void op_jmp(Cpu& c, const Insn& i) { c.pc = ea_loc<4>(c, i.d).addr; }
template <int SZ> M68K_INLINE void op_jsr(Cpu& c, const Insn& i) {
    uint32_t t = ea_loc<4>(c, i.d).addr;
    push32(c, i.next);
    c.pc = t;
}
template <int SZ> M68K_INLINE void op_rts(Cpu& c, const Insn&) { c.pc = pop32(c); }
template <int SZ> M68K_INLINE void op_rte(Cpu& c, const Insn&) {
    uint32_t sr = rd16(c, c.a[7]);
    uint32_t pc = rd32(c, c.a[7] + 2);
    c.a[7] += 6;
    set_sr(c, sr);
    c.pc = pc;
}
template <int SZ> M68K_INLINE void op_rtr(Cpu& c, const Insn&) {
    set_ccr(c, rd16(c, c.a[7]));
    c.pc = rd32(c, c.a[7] + 2);
    c.a[7] += 6;
}
template <int SZ> M68K_INLINE void op_trap(Cpu& c, const Insn& i) { exception(c, 32 + i.r1, i.next); }
template <int SZ> M68K_INLINE void op_trapv(Cpu& c, const Insn& i) {
    if (c.fv) { exception(c, 7, i.next); c.cycles += 30; }
    else c.pc = i.next;
}
template <int SZ> M68K_INLINE void op_illegal(Cpu& c, const Insn& i) { exception(c, 4, i.pc); }
template <int SZ> M68K_INLINE void op_invalid(Cpu& c, const Insn& i) { exception(c, 4, i.pc); }
template <int SZ> M68K_INLINE void op_linea(Cpu& c, const Insn& i) { exception(c, 10, i.pc); }
template <int SZ> M68K_INLINE void op_linef(Cpu& c, const Insn& i) { exception(c, 11, i.pc); }
template <int SZ> M68K_INLINE void op_nop(Cpu&, const Insn&) {}
template <int SZ> M68K_INLINE void op_reset(Cpu& c, const Insn& i) { c.pc = i.next; }
template <int SZ> M68K_INLINE void op_stop(Cpu& c, const Insn& i) {
    set_sr(c, i.imm);
    c.stopped = true;
    c.pc = i.next;
}

// Interpreter entry points (interp.cpp).
void exec(Cpu& c, const Insn& i);
// Decodes and executes one instruction at c.pc.
void step(Cpu& c);
uint16_t fetch_ram(void* cpu, uint32_t addr);

} // namespace m68k
