// 68000 instruction decoder. Produces a fully resolved, constexpr-friendly
// description of one instruction. The recompiler emits these descriptions as
// constants next to calls into the shared semantics (ops.h); the interpreter
// decodes at run time and calls the very same functions.
#pragma once

#include <cstdint>
#include <string>

namespace m68k {

enum EaMode : uint8_t {
    EA_NONE,
    EA_D,       // Dn
    EA_A,       // An
    EA_IND,     // (An)
    EA_POSTINC, // (An)+
    EA_PREDEC,  // -(An)
    EA_DISP,    // d16(An)
    EA_INDEX,   // d8(An,Xn)
    EA_ABS,     // absolute address (abs.w, abs.l and d16(PC) resolved)
    EA_PCINDEX, // d8(PC,Xn): val = PC base + d8
    EA_IMM,     // #val
};

struct Ea {
    uint8_t mode = EA_NONE;
    uint8_t reg = 0;
    uint8_t xreg = 0;  // index register: 0-7 Dn, 8-15 An
    uint8_t xlong = 0; // index is .l (else sign-extended .w)
    int32_t disp = 0;
    uint32_t val = 0;
};

enum Op : uint16_t {
    OP_INVALID,
    // ALU, s op d -> d
    OP_OR, OP_AND, OP_EOR, OP_ADD, OP_SUB, OP_CMP,
    OP_ADDA, OP_SUBA, OP_CMPA,
    OP_ADDX, OP_SUBX, OP_ABCD, OP_SBCD, OP_NBCD,
    OP_ORSR, OP_ANDSR, OP_EORSR, // sz 1 = CCR, 2 = SR
    OP_MOVE, OP_MOVEA, OP_MOVEQ,
    OP_MOVE_FROM_SR, OP_MOVE_TO_CCR, OP_MOVE_TO_SR, OP_MOVE_USP,
    OP_MOVEM, OP_MOVEP,
    OP_BTST, OP_BCHG, OP_BCLR, OP_BSET,
    OP_NEGX, OP_CLR, OP_NEG, OP_NOT, OP_TST, OP_TAS,
    OP_SWAP, OP_EXT, OP_EXG,
    OP_LEA, OP_PEA, OP_LINK, OP_UNLK,
    OP_MULU, OP_MULS, OP_DIVU, OP_DIVS, OP_CHK,
    OP_SHIFT,
    OP_SCC, OP_DBCC, OP_BCC, OP_BRA, OP_BSR, OP_JMP, OP_JSR,
    OP_RTS, OP_RTE, OP_RTR,
    OP_TRAP, OP_TRAPV, OP_ILLEGAL, OP_LINEA, OP_LINEF,
    OP_NOP, OP_RESET, OP_STOP,
    OP_COUNT
};

struct Insn {
    uint16_t op = OP_INVALID;
    uint8_t sz = 0;    // operand size: 1, 2, 4
    uint8_t cc = 0;    // condition code (Bcc/DBcc/Scc)
    uint8_t r1 = 0;    // op-specific: shift type, MOVEM/MOVEP/USP direction, EXG mode, trap vector
    uint8_t r2 = 0;    // op-specific: shift direction (1 = left), register
    uint16_t imm = 0;  // op-specific: MOVEM mask, STOP immediate
    uint16_t cyc = 0;  // base cycle estimate
    uint16_t opcode = 0;
    Ea s, d;
    uint32_t pc = 0, next = 0, target = 0;
};

// Shift types for OP_SHIFT (r1).
enum { SH_AS = 0, SH_LS = 1, SH_ROX = 2, SH_RO = 3 };

using FetchFn = uint16_t (*)(void* ctx, uint32_t addr);

// Decodes the instruction at `pc`. Never fails: unknown encodings yield
// OP_ILLEGAL / OP_LINEA / OP_LINEF as the CPU would treat them.
Insn decode(uint32_t pc, FetchFn fetch, void* ctx);

// Control-flow classification used by the recompiler.
bool ends_block(const Insn& i);       // instruction terminates a basic block
bool falls_through(const Insn& i);    // execution may continue at i.next
bool has_static_target(const Insn& i);// i.target is a code address

const char* op_name(uint16_t op);     // name of the semantic function
std::string disasm(const Insn& i);    // short human-readable form

} // namespace m68k
