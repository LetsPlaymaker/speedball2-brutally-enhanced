#include "decode.h"

#include <cstdio>

namespace m68k {

namespace {

struct Reader {
    FetchFn fetch;
    void* ctx;
    uint32_t cur;
    uint16_t w() { uint16_t v = fetch(ctx, cur); cur += 2; return v; }
    uint32_t l() { uint32_t hi = w(); return hi << 16 | w(); }
};

inline int32_t sx8(uint32_t v) { return int32_t(int8_t(uint8_t(v))); }
inline int32_t sx16(uint32_t v) { return int32_t(int16_t(uint16_t(v))); }

// Decodes the effective address field (mode, reg). Returns false for
// encodings that do not exist.
bool read_ea(Reader& r, int mode, int reg, int sz, Ea& ea) {
    ea = Ea{};
    ea.reg = uint8_t(reg);
    switch (mode) {
    case 0: ea.mode = EA_D; return true;
    case 1: ea.mode = EA_A; return true;
    case 2: ea.mode = EA_IND; return true;
    case 3: ea.mode = EA_POSTINC; return true;
    case 4: ea.mode = EA_PREDEC; return true;
    case 5: ea.mode = EA_DISP; ea.disp = sx16(r.w()); return true;
    case 6: {
        ea.mode = EA_INDEX;
        uint16_t ext = r.w();
        ea.xreg = uint8_t((ext >> 12) & 15);
        ea.xlong = (ext >> 11) & 1;
        ea.disp = sx8(ext);
        return true;
    }
    case 7:
        switch (reg) {
        case 0: ea.mode = EA_ABS; ea.val = uint32_t(sx16(r.w())); return true;
        case 1: ea.mode = EA_ABS; ea.val = r.l(); ea.xlong = 1; return true;
        case 2: { uint32_t base = r.cur; ea.mode = EA_ABS; ea.val = base + uint32_t(sx16(r.w())); return true; }
        case 3: {
            uint32_t base = r.cur;
            uint16_t ext = r.w();
            ea.mode = EA_PCINDEX;
            ea.xreg = uint8_t((ext >> 12) & 15);
            ea.xlong = (ext >> 11) & 1;
            ea.val = base + uint32_t(sx8(ext));
            return true;
        }
        case 4:
            ea.mode = EA_IMM;
            if (sz == 1) ea.val = r.w() & 0xff;
            else if (sz == 2) ea.val = r.w();
            else ea.val = r.l();
            return true;
        }
        return false;
    }
    return false;
}

Ea ea_d(int reg) { Ea e; e.mode = EA_D; e.reg = uint8_t(reg); return e; }
Ea ea_a(int reg) { Ea e; e.mode = EA_A; e.reg = uint8_t(reg); return e; }
Ea ea_imm(uint32_t v) { Ea e; e.mode = EA_IMM; e.val = v; return e; }
Ea ea_mode(uint8_t mode, int reg) { Ea e; e.mode = mode; e.reg = uint8_t(reg); return e; }

// Effective address calculation time (MC68000 UM table 8-1), read access.
int ea_time(const Ea& e, int sz) {
    const int l = sz == 4 ? 4 : 0;
    switch (e.mode) {
    case EA_IND: case EA_POSTINC: return 4 + l;
    case EA_PREDEC: return 6 + l;
    case EA_DISP: return 8 + l;
    case EA_INDEX: case EA_PCINDEX: return 10 + l;
    case EA_ABS: return (e.xlong ? 12 : 8) + l;
    case EA_IMM: return 4 + l;
    default: return 0;
    }
}

// MOVE destination write time: -(An) costs the same as (An).
int ea_write_time(const Ea& e, int sz) {
    if (e.mode == EA_PREDEC) return sz == 4 ? 8 : 4;
    return ea_time(e, sz);
}

bool is_reg_or_imm(const Ea& e) { return e.mode == EA_D || e.mode == EA_A || e.mode == EA_IMM; }

// Control-addressing-mode tables: (An), d16(An), d8(An,Xn), abs.w, abs.l, d16(PC), d8(PC,Xn).
int ctl_time(const Ea& e, int ind, int disp, int index, int absw, int absl) {
    switch (e.mode) {
    case EA_IND: return ind;
    case EA_DISP: return disp;
    case EA_INDEX: case EA_PCINDEX: return index;
    case EA_ABS: return e.xlong ? absl : absw;
    default: return ind;
    }
}

int size_from(int bits) { return bits == 0 ? 1 : bits == 1 ? 2 : bits == 2 ? 4 : 0; }

// Static part of the instruction time (MC68000 UM section 8). Data-dependent
// parts (shift counts, MUL/DIV, MOVEM register count, taken branches, traps)
// are added by the semantic functions.
void set_cycles(Insn& i) {
    const bool L = i.sz == 4;
    const int top = i.opcode >> 12;
    const bool dreg = i.d.mode == EA_D;
    int c = 4;
    switch (i.op) {
    case OP_MOVE: c = 4 + ea_time(i.s, i.sz) + ea_write_time(i.d, i.sz); break;
    case OP_MOVEA: c = 4 + ea_time(i.s, i.sz); break;
    case OP_MOVEQ: case OP_NOP: case OP_SWAP: case OP_EXT: case OP_MOVE_USP: case OP_STOP: c = 4; break;
    case OP_ADD: case OP_SUB: case OP_AND: case OP_OR: case OP_EOR:
        if (top == 5) c = dreg ? (L ? 8 : 4) : (L ? 12 : 8) + ea_time(i.d, i.sz);            // quick
        else if (top == 0) c = dreg ? (L ? 16 : 8) : (L ? 20 : 12) + ea_time(i.d, i.sz);     // immediate
        else if (i.op == OP_EOR) c = dreg ? (L ? 8 : 4) : (L ? 12 : 8) + ea_time(i.d, i.sz);
        else if (dreg) c = L ? 6 + ea_time(i.s, 4) + (is_reg_or_imm(i.s) ? 2 : 0) : 4 + ea_time(i.s, i.sz);
        else c = (L ? 12 : 8) + ea_time(i.d, i.sz);
        break;
    case OP_CMP:
        if (top == 0) c = dreg ? (L ? 14 : 8) : (L ? 12 : 8) + ea_time(i.d, i.sz);
        else if (i.s.mode == EA_POSTINC && i.d.mode == EA_POSTINC && (i.opcode & 0x0138) == 0x0108) c = L ? 20 : 12;
        else c = (L ? 6 : 4) + ea_time(i.s, i.sz);
        break;
    case OP_ADDA: case OP_SUBA:
        if (top == 5) c = ((i.opcode >> 6) & 3) == 2 ? 6 : 8; // ADDQ/SUBQ to An: .l 6, .w 8 (measured)
        else c = i.sz == 2 ? 8 + ea_time(i.s, 2) : 6 + ea_time(i.s, 4) + (is_reg_or_imm(i.s) ? 2 : 0);
        break;
    case OP_CMPA: c = 6 + ea_time(i.s, i.sz); break;
    case OP_ADDX: case OP_SUBX: c = dreg ? (L ? 8 : 4) : (L ? 30 : 18); break;
    case OP_ABCD: case OP_SBCD: c = dreg ? 6 : 18; break;
    case OP_NBCD: c = dreg ? 6 : 8 + ea_time(i.d, 1); break;
    case OP_ORSR: case OP_ANDSR: case OP_EORSR: c = 20; break;
    case OP_CLR: case OP_NEG: case OP_NEGX: case OP_NOT: c = dreg ? (L ? 6 : 4) : (L ? 12 : 8) + ea_time(i.d, i.sz); break;
    case OP_TST: c = 4 + ea_time(i.d, i.sz); break;
    case OP_TAS: c = dreg ? 4 : 10 + ea_time(i.d, 1); break;
    case OP_SCC: c = dreg ? 4 : 8 + ea_time(i.d, 1); break;
    case OP_BTST:
        if (i.s.mode == EA_IMM) c = dreg ? 10 : 8 + ea_time(i.d, 1);
        else c = dreg ? 6 : i.d.mode == EA_IMM ? 10 : 4 + ea_time(i.d, 1);
        break;
    case OP_BCHG: case OP_BSET: case OP_BCLR: {
        const int clr = i.op == OP_BCLR ? 2 : 0;
        if (i.s.mode == EA_IMM) c = dreg ? 10 + clr + ((i.s.val & 31) >= 16 ? 2 : 0) : 12 + ea_time(i.d, 1);
        else c = dreg ? 6 + clr : 8 + ea_time(i.d, 1); // +2 for bit >= 16 added at run time
        break;
    }
    case OP_SHIFT: c = dreg ? (L ? 8 : 6) : 8 + ea_time(i.d, 2); break;
    case OP_MULU: case OP_MULS: c = 38 + ea_time(i.s, 2); break;
    case OP_DIVU: case OP_DIVS: c = ea_time(i.s, 2); break;
    case OP_CHK: c = 10 + ea_time(i.s, 2); break;
    case OP_EXG: c = 6; break;
    case OP_LEA: c = ctl_time(i.s, 4, 8, 12, 8, 12); break;
    case OP_PEA: c = ctl_time(i.s, 12, 16, 20, 16, 20); break;
    case OP_JMP: c = ctl_time(i.d, 8, 10, 14, 10, 12); break;
    case OP_JSR: c = ctl_time(i.d, 16, 18, 22, 18, 20); break;
    case OP_BRA: c = 10; break;
    case OP_BSR: c = 18; break;
    case OP_BCC: c = (i.opcode & 0xff) ? 8 : 12; break; // not taken; taken = 10
    case OP_DBCC: c = 10; break;
    case OP_RTS: c = 16; break;
    case OP_RTE: case OP_RTR: c = 20; break;
    case OP_LINK: c = 16; break;
    case OP_UNLK: c = 12; break;
    case OP_MOVEM: {
        const bool to_regs = i.r1;
        const Ea& e = to_regs ? i.s : i.d;
        if (e.mode == EA_POSTINC || e.mode == EA_PREDEC) c = to_regs ? 12 : 8;
        else c = to_regs ? ctl_time(e, 12, 16, 18, 16, 20) : ctl_time(e, 8, 12, 14, 12, 16);
        break;
    }
    case OP_MOVEP: c = L ? 24 : 16; break;
    case OP_MOVE_TO_SR: case OP_MOVE_TO_CCR: c = 12 + ea_time(i.s, 2); break;
    case OP_MOVE_FROM_SR: c = dreg ? 6 : 8 + ea_time(i.d, 2); break;
    case OP_TRAP: case OP_ILLEGAL: case OP_LINEA: case OP_LINEF: c = 34; break;
    case OP_TRAPV: c = 4; break;
    case OP_RESET: c = 132; break;
    default: c = 4; break;
    }
    i.cyc = uint16_t(c);
}

void decode_line0(Reader& r, uint16_t op, Insn& i) {
    const int mode = (op >> 3) & 7, reg = op & 7;
    if ((op & 0xf100) == 0x0100 || (op & 0xff00) == 0x0800) {
        if ((op & 0xf100) == 0x0100 && mode == 1) {
            const int opmode = (op >> 6) & 7;
            i.op = OP_MOVEP;
            i.sz = (opmode & 1) ? 4 : 2;
            i.r1 = (opmode & 2) ? 1 : 0; // 1 = register to memory
            i.r2 = uint8_t((op >> 9) & 7);
            i.d = ea_mode(EA_DISP, reg);
            i.d.disp = sx16(r.w());
            return;
        }
        static const uint16_t kBitOps[4] = {OP_BTST, OP_BCHG, OP_BCLR, OP_BSET};
        i.op = kBitOps[(op >> 6) & 3];
        if (op & 0x0100) i.s = ea_d((op >> 9) & 7);
        else i.s = ea_imm(r.w() & 0xff);
        if (!read_ea(r, mode, reg, 1, i.d) || i.d.mode == EA_A) { i.op = OP_ILLEGAL; return; }
        i.sz = i.d.mode == EA_D ? 4 : 1;
        return;
    }
    const int kind = (op >> 9) & 7;
    const int szbits = (op >> 6) & 3;
    static const uint16_t kImmOps[8] = {OP_OR, OP_AND, OP_SUB, OP_ADD, OP_INVALID, OP_EOR, OP_CMP, OP_INVALID};
    if ((op & 0x3f) == 0x3c && (kind == 0 || kind == 1 || kind == 5) && szbits < 2) {
        i.op = kind == 0 ? OP_ORSR : kind == 1 ? OP_ANDSR : OP_EORSR;
        i.sz = szbits == 0 ? 1 : 2;
        i.s = ea_imm(szbits == 0 ? (r.w() & 0xff) : r.w());
        return;
    }
    if (kImmOps[kind] == OP_INVALID || szbits == 3) { i.op = OP_ILLEGAL; return; }
    i.op = kImmOps[kind];
    i.sz = uint8_t(size_from(szbits));
    i.s = ea_imm(i.sz == 4 ? r.l() : i.sz == 2 ? r.w() : (r.w() & 0xff));
    if (!read_ea(r, mode, reg, i.sz, i.d) || i.d.mode == EA_A || i.d.mode == EA_IMM) { i.op = OP_ILLEGAL; return; }
}

void decode_move(Reader& r, uint16_t op, Insn& i) {
    static const uint8_t kSz[4] = {0, 1, 4, 2};
    i.sz = kSz[(op >> 12) & 3];
    if (!read_ea(r, (op >> 3) & 7, op & 7, i.sz, i.s)) { i.op = OP_ILLEGAL; return; }
    const int dmode = (op >> 6) & 7, dreg = (op >> 9) & 7;
    if (dmode == 1) {
        if (i.sz == 1) { i.op = OP_ILLEGAL; return; }
        i.op = OP_MOVEA;
        i.d = ea_a(dreg);
        return;
    }
    i.op = OP_MOVE;
    if (!read_ea(r, dmode, dreg, i.sz, i.d) || i.d.mode == EA_IMM || i.d.mode == EA_PCINDEX ||
        (dmode == 7 && dreg >= 2)) {
        i.op = OP_ILLEGAL;
    }
}

void decode_line4(Reader& r, uint16_t op, Insn& i) {
    const int mode = (op >> 3) & 7, reg = op & 7;
    auto ea = [&](Ea& e, int sz) { if (!read_ea(r, mode, reg, sz, e)) i.op = OP_ILLEGAL; };
    if (op == 0x4afc) { i.op = OP_ILLEGAL; return; }
    switch (op & 0xffc0) {
    case 0x40c0: i.op = OP_MOVE_FROM_SR; i.sz = 2; ea(i.d, 2); return;
    case 0x44c0: i.op = OP_MOVE_TO_CCR; i.sz = 2; ea(i.s, 2); return;
    case 0x46c0: i.op = OP_MOVE_TO_SR; i.sz = 2; ea(i.s, 2); return;
    case 0x4800: i.op = OP_NBCD; i.sz = 1; ea(i.d, 1); return;
    case 0x4ac0: i.op = OP_TAS; i.sz = 1; ea(i.d, 1); return;
    case 0x4e80: i.op = OP_JSR; ea(i.d, 4); if (i.d.mode == EA_ABS) i.target = i.d.val; return;
    case 0x4ec0: i.op = OP_JMP; ea(i.d, 4); if (i.d.mode == EA_ABS) i.target = i.d.val; return;
    }
    if ((op & 0xf900) == 0x4000 && (op & 0x00c0) != 0x00c0) {
        static const uint16_t kOps[4] = {OP_NEGX, OP_CLR, OP_NEG, OP_NOT};
        i.op = kOps[(op >> 9) & 3];
        i.sz = uint8_t(size_from((op >> 6) & 3));
        ea(i.d, i.sz);
        return;
    }
    if ((op & 0xff00) == 0x4a00) { i.op = OP_TST; i.sz = uint8_t(size_from((op >> 6) & 3)); ea(i.d, i.sz); return; }
    if ((op & 0xfff8) == 0x4840) { i.op = OP_SWAP; i.sz = 4; i.d = ea_d(reg); return; }
    if ((op & 0xffc0) == 0x4840) { i.op = OP_PEA; i.sz = 4; ea(i.s, 4); return; }
    if ((op & 0xfff8) == 0x4880) { i.op = OP_EXT; i.sz = 2; i.d = ea_d(reg); return; }
    if ((op & 0xfff8) == 0x48c0) { i.op = OP_EXT; i.sz = 4; i.d = ea_d(reg); return; }
    if ((op & 0xfb80) == 0x4880) {
        i.op = OP_MOVEM;
        i.sz = (op & 0x40) ? 4 : 2;
        i.r1 = (op >> 10) & 1; // 1 = memory to registers
        i.imm = r.w();
        if (i.r1) ea(i.s, i.sz); else ea(i.d, i.sz);
        return;
    }
    if ((op & 0xfff0) == 0x4e40) { i.op = OP_TRAP; i.r1 = op & 15; return; }
    if ((op & 0xfff8) == 0x4e50) { i.op = OP_LINK; i.r2 = uint8_t(reg); i.s = ea_imm(uint32_t(sx16(r.w()))); return; }
    if ((op & 0xfff8) == 0x4e58) { i.op = OP_UNLK; i.r2 = uint8_t(reg); return; }
    if ((op & 0xfff0) == 0x4e60) { i.op = OP_MOVE_USP; i.r1 = (op >> 3) & 1; i.r2 = uint8_t(reg); return; }
    switch (op) {
    case 0x4e70: i.op = OP_RESET; return;
    case 0x4e71: i.op = OP_NOP; return;
    case 0x4e72: i.op = OP_STOP; i.imm = r.w(); return;
    case 0x4e73: i.op = OP_RTE; return;
    case 0x4e75: i.op = OP_RTS; return;
    case 0x4e76: i.op = OP_TRAPV; return;
    case 0x4e77: i.op = OP_RTR; return;
    }
    if ((op & 0xf1c0) == 0x41c0) { i.op = OP_LEA; i.sz = 4; i.d = ea_a((op >> 9) & 7); ea(i.s, 4); return; }
    if ((op & 0xf1c0) == 0x4180) { i.op = OP_CHK; i.sz = 2; i.d = ea_d((op >> 9) & 7); ea(i.s, 2); return; }
    i.op = OP_ILLEGAL;
}

void decode_line5(Reader& r, uint16_t op, Insn& i) {
    const int mode = (op >> 3) & 7, reg = op & 7;
    if (((op >> 6) & 3) == 3) {
        i.cc = (op >> 8) & 15;
        if (mode == 1) {
            i.op = OP_DBCC;
            i.r2 = uint8_t(reg);
            uint32_t base = r.cur;
            i.target = base + uint32_t(sx16(r.w()));
            return;
        }
        i.op = OP_SCC;
        i.sz = 1;
        if (!read_ea(r, mode, reg, 1, i.d)) i.op = OP_ILLEGAL;
        return;
    }
    uint32_t data = (op >> 9) & 7;
    if (data == 0) data = 8;
    i.sz = uint8_t(size_from((op >> 6) & 3));
    i.s = ea_imm(data);
    if (!read_ea(r, mode, reg, i.sz, i.d)) { i.op = OP_ILLEGAL; return; }
    const bool sub = op & 0x0100;
    if (i.d.mode == EA_A) { i.op = sub ? OP_SUBA : OP_ADDA; i.sz = 4; }
    else i.op = sub ? OP_SUB : OP_ADD;
}

void decode_branch(Reader& r, uint16_t op, Insn& i) {
    i.cc = (op >> 8) & 15;
    uint32_t base = r.cur;
    int32_t disp = sx8(op);
    if (disp == 0) disp = sx16(r.w());
    i.target = base + uint32_t(disp);
    i.op = i.cc == 0 ? OP_BRA : i.cc == 1 ? OP_BSR : OP_BCC;
}

// OR / AND / ADD / SUB style "Dn op <ea>" encodings.
void decode_alu(Reader& r, uint16_t op, Insn& i, uint16_t kind) {
    const int opmode = (op >> 6) & 7;
    i.op = kind;
    i.sz = uint8_t(size_from(opmode & 3));
    Ea e;
    if (!read_ea(r, (op >> 3) & 7, op & 7, i.sz, e)) { i.op = OP_ILLEGAL; return; }
    if (opmode & 4) { i.s = ea_d((op >> 9) & 7); i.d = e; }
    else { i.s = e; i.d = ea_d((op >> 9) & 7); }
}

void decode_x(uint16_t op, Insn& i, uint16_t kind) {
    i.op = kind;
    const int rx = (op >> 9) & 7, ry = op & 7;
    if (op & 8) { i.s = ea_mode(EA_PREDEC, ry); i.d = ea_mode(EA_PREDEC, rx); }
    else { i.s = ea_d(ry); i.d = ea_d(rx); }
}

} // namespace

Insn decode(uint32_t pc, FetchFn fetch, void* ctx) {
    Reader r{fetch, ctx, pc};
    Insn i;
    i.pc = pc;
    const uint16_t op = r.w();
    i.opcode = op;
    const int mode = (op >> 3) & 7, reg = op & 7;

    switch (op >> 12) {
    case 0x0: decode_line0(r, op, i); break;
    case 0x1: case 0x2: case 0x3: decode_move(r, op, i); break;
    case 0x4: decode_line4(r, op, i); break;
    case 0x5: decode_line5(r, op, i); break;
    case 0x6: decode_branch(r, op, i); break;
    case 0x7:
        if (op & 0x0100) { i.op = OP_ILLEGAL; break; }
        i.op = OP_MOVEQ; i.sz = 4; i.d = ea_d((op >> 9) & 7); i.s = ea_imm(uint32_t(sx8(op)));
        break;
    case 0x8:
        if ((op & 0x01c0) == 0x00c0 || (op & 0x01c0) == 0x01c0) {
            i.op = (op & 0x0100) ? OP_DIVS : OP_DIVU; i.sz = 2; i.d = ea_d((op >> 9) & 7);
            if (!read_ea(r, mode, reg, 2, i.s) || i.s.mode == EA_A) i.op = OP_ILLEGAL;
        } else if ((op & 0x01f0) == 0x0100) { i.sz = 1; decode_x(op, i, OP_SBCD); }
        else decode_alu(r, op, i, OP_OR);
        break;
    case 0x9: case 0xd: {
        const bool add = (op >> 12) == 0xd;
        const int opmode = (op >> 6) & 7;
        if (opmode == 3 || opmode == 7) {
            i.op = add ? OP_ADDA : OP_SUBA; i.sz = opmode == 7 ? 4 : 2; i.d = ea_a((op >> 9) & 7);
            if (!read_ea(r, mode, reg, i.sz, i.s)) i.op = OP_ILLEGAL;
        } else if ((op & 0x0130) == 0x0100) {
            i.sz = uint8_t(size_from(opmode & 3)); decode_x(op, i, add ? OP_ADDX : OP_SUBX);
        } else decode_alu(r, op, i, add ? OP_ADD : OP_SUB);
        break;
    }
    case 0xb: {
        const int opmode = (op >> 6) & 7;
        if (opmode == 3 || opmode == 7) {
            i.op = OP_CMPA; i.sz = opmode == 7 ? 4 : 2; i.d = ea_a((op >> 9) & 7);
            if (!read_ea(r, mode, reg, i.sz, i.s)) i.op = OP_ILLEGAL;
        } else if (opmode < 3) {
            i.op = OP_CMP; i.sz = uint8_t(size_from(opmode)); i.d = ea_d((op >> 9) & 7);
            if (!read_ea(r, mode, reg, i.sz, i.s)) i.op = OP_ILLEGAL;
        } else if (mode == 1) {
            i.op = OP_CMP; i.sz = uint8_t(size_from(opmode & 3));
            i.s = ea_mode(EA_POSTINC, reg); i.d = ea_mode(EA_POSTINC, (op >> 9) & 7);
        } else {
            i.op = OP_EOR; i.sz = uint8_t(size_from(opmode & 3)); i.s = ea_d((op >> 9) & 7);
            if (!read_ea(r, mode, reg, i.sz, i.d)) i.op = OP_ILLEGAL;
        }
        break;
    }
    case 0xc:
        if ((op & 0x01c0) == 0x00c0 || (op & 0x01c0) == 0x01c0) {
            i.op = (op & 0x0100) ? OP_MULS : OP_MULU; i.sz = 2; i.d = ea_d((op >> 9) & 7);
            if (!read_ea(r, mode, reg, 2, i.s) || i.s.mode == EA_A) i.op = OP_ILLEGAL;
        } else if ((op & 0x01f0) == 0x0100) { i.sz = 1; decode_x(op, i, OP_ABCD); }
        else if ((op & 0x01f8) == 0x0140) { i.op = OP_EXG; i.r1 = 0; i.s = ea_d((op >> 9) & 7); i.d = ea_d(reg); }
        else if ((op & 0x01f8) == 0x0148) { i.op = OP_EXG; i.r1 = 1; i.s = ea_a((op >> 9) & 7); i.d = ea_a(reg); }
        else if ((op & 0x01f8) == 0x0188) { i.op = OP_EXG; i.r1 = 2; i.s = ea_d((op >> 9) & 7); i.d = ea_a(reg); }
        else decode_alu(r, op, i, OP_AND);
        break;
    case 0xe:
        i.op = OP_SHIFT;
        if ((op & 0x00c0) == 0x00c0) {
            if (op & 0x0800) { i.op = OP_ILLEGAL; break; }
            i.r1 = (op >> 9) & 3; i.r2 = (op >> 8) & 1; i.sz = 2; i.s = ea_imm(1);
            if (!read_ea(r, mode, reg, 2, i.d) || i.d.mode <= EA_A) i.op = OP_ILLEGAL;
        } else {
            const int cnt = (op >> 9) & 7;
            i.r1 = (op >> 3) & 3; i.r2 = (op >> 8) & 1; i.sz = uint8_t(size_from((op >> 6) & 3));
            i.s = (op & 0x20) ? ea_d(cnt) : ea_imm(cnt ? cnt : 8);
            i.d = ea_d(reg);
        }
        break;
    case 0xa: i.op = OP_LINEA; break;
    case 0xf: i.op = OP_LINEF; break;
    }
    if (i.op == OP_INVALID) i.op = OP_ILLEGAL;
    // MOVEA/ADDA/... reject An for byte size was handled where it matters.
    i.next = r.cur;
    set_cycles(i);
    return i;
}

bool ends_block(const Insn& i) {
    switch (i.op) {
    case OP_BCC: case OP_BRA: case OP_BSR: case OP_DBCC: case OP_JMP: case OP_JSR:
    case OP_RTS: case OP_RTE: case OP_RTR: case OP_TRAP: case OP_TRAPV: case OP_ILLEGAL:
    case OP_LINEA: case OP_LINEF: case OP_STOP: case OP_RESET:
    case OP_MOVE_TO_SR: case OP_ORSR: case OP_ANDSR: case OP_EORSR:
    case OP_CHK: case OP_DIVU: case OP_DIVS: // may raise an exception
        return true;
    default:
        return false;
    }
}

bool falls_through(const Insn& i) {
    switch (i.op) {
    case OP_BRA: case OP_JMP: case OP_RTS: case OP_RTE: case OP_RTR:
    case OP_ILLEGAL: case OP_LINEA: case OP_LINEF:
        return false;
    default:
        return true; // BSR/JSR/TRAP return to i.next
    }
}

bool has_static_target(const Insn& i) {
    switch (i.op) {
    case OP_BCC: case OP_BRA: case OP_BSR: case OP_DBCC: return true;
    case OP_JMP: case OP_JSR: return i.d.mode == EA_ABS;
    default: return false;
    }
}

const char* op_name(uint16_t op) {
    static const char* const kNames[OP_COUNT] = {
        "op_invalid",
        "op_or", "op_and", "op_eor", "op_add", "op_sub", "op_cmp",
        "op_adda", "op_suba", "op_cmpa",
        "op_addx", "op_subx", "op_abcd", "op_sbcd", "op_nbcd",
        "op_orsr", "op_andsr", "op_eorsr",
        "op_move", "op_movea", "op_moveq",
        "op_move_from_sr", "op_move_to_ccr", "op_move_to_sr", "op_move_usp",
        "op_movem", "op_movep",
        "op_btst", "op_bchg", "op_bclr", "op_bset",
        "op_negx", "op_clr", "op_neg", "op_not", "op_tst", "op_tas",
        "op_swap", "op_ext", "op_exg",
        "op_lea", "op_pea", "op_link", "op_unlk",
        "op_mulu", "op_muls", "op_divu", "op_divs", "op_chk",
        "op_shift",
        "op_scc", "op_dbcc", "op_bcc", "op_bra", "op_bsr", "op_jmp", "op_jsr",
        "op_rts", "op_rte", "op_rtr",
        "op_trap", "op_trapv", "op_illegal", "op_linea", "op_linef",
        "op_nop", "op_reset", "op_stop",
    };
    return op < OP_COUNT ? kNames[op] : "op_invalid";
}

static std::string fmt_ea(const Ea& e) {
    char b[64];
    const char* x = e.xreg < 8 ? "d" : "a";
    switch (e.mode) {
    case EA_D: std::snprintf(b, sizeof b, "d%d", e.reg); break;
    case EA_A: std::snprintf(b, sizeof b, "a%d", e.reg); break;
    case EA_IND: std::snprintf(b, sizeof b, "(a%d)", e.reg); break;
    case EA_POSTINC: std::snprintf(b, sizeof b, "(a%d)+", e.reg); break;
    case EA_PREDEC: std::snprintf(b, sizeof b, "-(a%d)", e.reg); break;
    case EA_DISP: std::snprintf(b, sizeof b, "%d(a%d)", e.disp, e.reg); break;
    case EA_INDEX: std::snprintf(b, sizeof b, "%d(a%d,%s%d.%c)", e.disp, e.reg, x, e.xreg & 7, e.xlong ? 'l' : 'w'); break;
    case EA_ABS: std::snprintf(b, sizeof b, "$%x", e.val); break;
    case EA_PCINDEX: std::snprintf(b, sizeof b, "$%x(pc,%s%d.%c)", e.val, x, e.xreg & 7, e.xlong ? 'l' : 'w'); break;
    case EA_IMM: std::snprintf(b, sizeof b, "#$%x", e.val); break;
    default: return "";
    }
    return b;
}

std::string disasm(const Insn& i) {
    std::string s = op_name(i.op) + 3;
    if (i.sz) s += i.sz == 1 ? ".b" : i.sz == 2 ? ".w" : ".l";
    std::string a = fmt_ea(i.s), b = fmt_ea(i.d);
    if (!a.empty()) s += " " + a;
    if (!b.empty()) s += (a.empty() ? " " : ",") + b;
    if (has_static_target(i) && i.d.mode == EA_NONE) {
        char t[16];
        std::snprintf(t, sizeof t, " $%x", i.target);
        s += t;
    }
    return s;
}

} // namespace m68k
