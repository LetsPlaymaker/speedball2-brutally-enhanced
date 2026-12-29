// Fallback interpreter: decodes at run time and calls the same semantics the
// recompiled code uses.
#include "ops.h"

namespace m68k {

uint16_t fetch_ram(void* cpu, uint32_t addr) { return uint16_t(rd16(*static_cast<Cpu*>(cpu), addr)); }

#define M68K_SZ_DISPATCH(fn)                       \
    switch (i.sz) {                                \
    case 1: fn<1>(c, i); break;                    \
    case 2: fn<2>(c, i); break;                    \
    case 4: fn<4>(c, i); break;                    \
    default: fn<0>(c, i); break;                   \
    }                                              \
    break;

void exec(Cpu& c, const Insn& i) {
    c.cycles += i.cyc;
    switch (i.op) {
    case OP_OR: M68K_SZ_DISPATCH(op_or)
    case OP_AND: M68K_SZ_DISPATCH(op_and)
    case OP_EOR: M68K_SZ_DISPATCH(op_eor)
    case OP_ADD: M68K_SZ_DISPATCH(op_add)
    case OP_SUB: M68K_SZ_DISPATCH(op_sub)
    case OP_CMP: M68K_SZ_DISPATCH(op_cmp)
    case OP_ADDA: M68K_SZ_DISPATCH(op_adda)
    case OP_SUBA: M68K_SZ_DISPATCH(op_suba)
    case OP_CMPA: M68K_SZ_DISPATCH(op_cmpa)
    case OP_ADDX: M68K_SZ_DISPATCH(op_addx)
    case OP_SUBX: M68K_SZ_DISPATCH(op_subx)
    case OP_ABCD: M68K_SZ_DISPATCH(op_abcd)
    case OP_SBCD: M68K_SZ_DISPATCH(op_sbcd)
    case OP_NBCD: M68K_SZ_DISPATCH(op_nbcd)
    case OP_ORSR: M68K_SZ_DISPATCH(op_orsr)
    case OP_ANDSR: M68K_SZ_DISPATCH(op_andsr)
    case OP_EORSR: M68K_SZ_DISPATCH(op_eorsr)
    case OP_MOVE: M68K_SZ_DISPATCH(op_move)
    case OP_MOVEA: M68K_SZ_DISPATCH(op_movea)
    case OP_MOVEQ: M68K_SZ_DISPATCH(op_moveq)
    case OP_MOVE_FROM_SR: M68K_SZ_DISPATCH(op_move_from_sr)
    case OP_MOVE_TO_CCR: M68K_SZ_DISPATCH(op_move_to_ccr)
    case OP_MOVE_TO_SR: M68K_SZ_DISPATCH(op_move_to_sr)
    case OP_MOVE_USP: M68K_SZ_DISPATCH(op_move_usp)
    case OP_MOVEM: M68K_SZ_DISPATCH(op_movem)
    case OP_MOVEP: M68K_SZ_DISPATCH(op_movep)
    case OP_BTST: M68K_SZ_DISPATCH(op_btst)
    case OP_BCHG: M68K_SZ_DISPATCH(op_bchg)
    case OP_BCLR: M68K_SZ_DISPATCH(op_bclr)
    case OP_BSET: M68K_SZ_DISPATCH(op_bset)
    case OP_NEGX: M68K_SZ_DISPATCH(op_negx)
    case OP_CLR: M68K_SZ_DISPATCH(op_clr)
    case OP_NEG: M68K_SZ_DISPATCH(op_neg)
    case OP_NOT: M68K_SZ_DISPATCH(op_not)
    case OP_TST: M68K_SZ_DISPATCH(op_tst)
    case OP_TAS: M68K_SZ_DISPATCH(op_tas)
    case OP_SWAP: M68K_SZ_DISPATCH(op_swap)
    case OP_EXT: M68K_SZ_DISPATCH(op_ext)
    case OP_EXG: M68K_SZ_DISPATCH(op_exg)
    case OP_LEA: M68K_SZ_DISPATCH(op_lea)
    case OP_PEA: M68K_SZ_DISPATCH(op_pea)
    case OP_LINK: M68K_SZ_DISPATCH(op_link)
    case OP_UNLK: M68K_SZ_DISPATCH(op_unlk)
    case OP_MULU: M68K_SZ_DISPATCH(op_mulu)
    case OP_MULS: M68K_SZ_DISPATCH(op_muls)
    case OP_DIVU: M68K_SZ_DISPATCH(op_divu)
    case OP_DIVS: M68K_SZ_DISPATCH(op_divs)
    case OP_CHK: M68K_SZ_DISPATCH(op_chk)
    case OP_SHIFT: M68K_SZ_DISPATCH(op_shift)
    case OP_SCC: M68K_SZ_DISPATCH(op_scc)
    case OP_DBCC: M68K_SZ_DISPATCH(op_dbcc)
    case OP_BCC: M68K_SZ_DISPATCH(op_bcc)
    case OP_BRA: M68K_SZ_DISPATCH(op_bra)
    case OP_BSR: M68K_SZ_DISPATCH(op_bsr)
    case OP_JMP: M68K_SZ_DISPATCH(op_jmp)
    case OP_JSR: M68K_SZ_DISPATCH(op_jsr)
    case OP_RTS: M68K_SZ_DISPATCH(op_rts)
    case OP_RTE: M68K_SZ_DISPATCH(op_rte)
    case OP_RTR: M68K_SZ_DISPATCH(op_rtr)
    case OP_TRAP: M68K_SZ_DISPATCH(op_trap)
    case OP_TRAPV: M68K_SZ_DISPATCH(op_trapv)
    case OP_LINEA: M68K_SZ_DISPATCH(op_linea)
    case OP_LINEF: M68K_SZ_DISPATCH(op_linef)
    case OP_NOP: M68K_SZ_DISPATCH(op_nop)
    case OP_RESET: M68K_SZ_DISPATCH(op_reset)
    case OP_STOP: M68K_SZ_DISPATCH(op_stop)
    default: M68K_SZ_DISPATCH(op_illegal)
    }
    if (!ends_block(i)) c.pc = i.next;
}

void step(Cpu& c) {
    Insn i = decode(c.pc, fetch_ram, &c);
    exec(c, i);
}

} // namespace m68k
