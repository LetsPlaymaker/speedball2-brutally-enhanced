#include "amiga.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace m68k {
uint32_t hw_read(Cpu& c, uint32_t addr, int size) { return static_cast<amiga::Machine*>(c.machine)->read(addr, size); }
void hw_write(Cpu& c, uint32_t addr, uint32_t value, int size) { static_cast<amiga::Machine*>(c.machine)->write(addr, value, size); }
} // namespace m68k

namespace amiga {

namespace {
// Interrupt request bits.
constexpr uint16_t INT_PORTS = 1 << 3, INT_VERTB = 1 << 5, INT_BLIT = 1 << 6, INT_EXTER = 1 << 13;
constexpr uint32_t kSectors = 1760;
} // namespace

Machine::Machine() : ram(m68k::kRamSize, 0) {
    cpu.ram = ram.data();
    cpu.machine = this;
    save_disk.assign(kSectors * 512, 0);
    save_written.assign(kSectors, 0);
}

void Machine::warn_once(const std::string& msg) {
    if (std::find(warnings.begin(), warnings.end(), msg) == warnings.end()) {
        warnings.push_back(msg);
        std::fprintf(stderr, "[amiga] %s\n", msg.c_str());
    }
}

// ---- Bus ------------------------------------------------------------------------

uint32_t Machine::read(uint32_t addr, int size) {
    addr &= 0xffffff;
    if ((addr & 0xfff000) == 0xdff000) {
        uint32_t off = addr & 0xffe;
        if (size == 4) return uint32_t(read_custom(off)) << 16 | read_custom(off + 2);
        uint16_t v = read_custom(off);
        if (size == 2) return v;
        return (addr & 1) ? (v & 0xff) : (v >> 8);
    }
    if ((addr & 0xff0000) == 0xbf0000) {
        auto rd_byte = [&](uint32_t a) -> uint32_t {
            int r = (a >> 8) & 15;
            if ((a & 0x1001) == 0x0001) return read_cia(cia_a_, r, true);  // 0xbfe001
            if ((a & 0x2001) == 0x0000) return read_cia(cia_b_, r, false); // 0xbfd000
            return 0xff;
        };
        if (size == 1) return rd_byte(addr);
        if (size == 2) return rd_byte(addr) << 8 | rd_byte(addr + 1);
        return rd_byte(addr) << 24 | rd_byte(addr + 1) << 16 | rd_byte(addr + 2) << 8 | rd_byte(addr + 3);
    }
    char b[64];
    std::snprintf(b, sizeof b, "read from unmapped %06x", addr);
    warn_once(b);
    return 0;
}

void Machine::write(uint32_t addr, uint32_t value, int size) {
    addr &= 0xffffff;
    if ((addr & 0xfff000) == 0xdff000) {
        uint32_t off = addr & 0xffe;
        if (size == 4) { write_custom(off, uint16_t(value >> 16)); write_custom(off + 2, uint16_t(value)); }
        else if (size == 2) write_custom(off, uint16_t(value));
        else write_custom(off, uint16_t((value & 0xff) * 0x0101)); // byte writes appear on both halves
        return;
    }
    if ((addr & 0xff0000) == 0xbf0000) {
        auto wr_byte = [&](uint32_t a, uint8_t v) {
            int r = (a >> 8) & 15;
            if ((a & 0x1001) == 0x0001) write_cia(cia_a_, r, v, true);
            else if ((a & 0x2001) == 0x0000) write_cia(cia_b_, r, v, false);
        };
        if (size == 1) wr_byte(addr, uint8_t(value));
        else if (size == 2) { wr_byte(addr, uint8_t(value >> 8)); wr_byte(addr + 1, uint8_t(value)); }
        else for (int k = 0; k < 4; ++k) wr_byte(addr + k, uint8_t(value >> (24 - 8 * k)));
        return;
    }
    char b[64];
    std::snprintf(b, sizeof b, "write to unmapped %06x", addr);
    warn_once(b);
}

// ---- Custom chips -----------------------------------------------------------------

static uint16_t joydat(const Input& in, int p) {
    uint16_t r = in.right[p], l = in.left[p], d = in.down[p], u = in.up[p];
    return uint16_t(r << 1 | (d ^ r) | l << 9 | (u ^ l) << 8);
}

uint16_t Machine::read_custom(uint32_t off) {
    switch (off) {
    case 0x002: return uint16_t(dmacon_ | (bzero_ ? 0x2000 : 0) | (blit_busy() ? 0x4000 : 0));
    case 0x004: { // VPOSR: LOF, Agnus id 0 (OCS PAL), V8
        uint32_t v = beam_cycles() / kCyclesPerLine;
        return uint16_t(0x8000 | ((v >> 8) & 1));
    }
    case 0x006: {
        uint32_t bc = beam_cycles();
        uint32_t v = bc / kCyclesPerLine, h = (bc % kCyclesPerLine) / 2;
        return uint16_t((v & 0xff) << 8 | (h & 0xff));
    }
    case 0x00a: return joydat(input, 1); // JOY0DAT: mouse port = player 2
    case 0x00c: return joydat(input, 0); // JOY1DAT: joystick port = player 1
    case 0x010: return adkcon_;
    case 0x016: return 0x5500;           // POTGOR: no second buttons pressed
    case 0x018: return 0x3000;           // SERDATR: transmit buffers empty
    case 0x01a: return 0;                // DSKBYTR
    case 0x01c: return intena_;
    case 0x01e: return intreq_;
    // COPJMP1/2: reading strobes like writing (the game starts its copper with a
    // `move.w COPJMP1,d0`). The copper runs from COP1LC at every frame start here,
    // so the strobe needs no action; the value read is undefined on the Amiga.
    case 0x088:
    case 0x08a: return 0;
    default: {
        char b[48];
        std::snprintf(b, sizeof b, "read custom reg %03x", off);
        warn_once(b);
        return reg(int(off));
    }
    }
}

static void set_clr(uint16_t& r, uint16_t v) {
    if (v & 0x8000) r |= v & 0x7fff;
    else r &= ~v;
}

void Machine::write_custom(uint32_t off, uint16_t v) {
    if (off == 0x096 || (off >= 0x0a0 && off < 0x0e0)) audio_advance(cpu.cycles);
    regs_[(off >> 1) & 0xff] = v;
    switch (off) {
    case 0x096: {
        uint16_t old = dmacon_;
        set_clr(dmacon_, v);
        dmacon_ &= 0x07ff;
        if ((dmacon_ & 0x220) == 0x220) warn_once("sprite DMA enabled (hardware sprites are not drawn yet)");
        if ((old ^ dmacon_) & 0x020f) audio_dma_changed(old);
        break;
    }
    case 0x09a: set_clr(intena_, v); break;
    case 0x09c: set_clr(intreq_, v); intreq_ &= 0x7fff; break;
    case 0x09e: set_clr(adkcon_, v); break;
    case 0x058:
        // Starting a blit while one runs: real software waits for BBUSY first; stall the CPU likewise.
        if (blit_busy()) { blit_wait_cycles += blit_end_ - cpu.cycles; cpu.cycles = blit_end_; }
        if (blit_irq_pending_) { raise(INT_BLIT); blit_irq_pending_ = false; }
        blit();
        break;
    case 0x02e: break; // COPCON
    default: break;
    }
}

int Machine::pending_irq() const {
    if (!(intena_ & 0x4000)) return 0;
    uint16_t a = intena_ & intreq_ & 0x3fff;
    if (!a) return 0;
    if (a & 0x2000) return 6;
    if (a & 0x1800) return 5;
    if (a & 0x0780) return 4;
    if (a & 0x0070) return 3;
    if (a & 0x0008) return 2;
    return 1;
}

// ---- CIAs ----------------------------------------------------------------------------

void Machine::cia_raise(Cia& cia, uint8_t bit) {
    cia.icr |= bit;
}

uint8_t Machine::read_cia(Cia& cia, int r, bool is_a) {
    switch (r) {
    case 0x0: {
        uint8_t in = 0xff;
        if (is_a) {
            in = 0x3f | (input.fire[0] ? 0 : 0x80) | (input.fire[1] ? 0 : 0x40);
            in &= ~0x02; // LED/filter bit reads back as output anyway
        }
        return uint8_t((cia.pra & cia.ddra) | (in & ~cia.ddra));
    }
    case 0x1: return uint8_t((cia.prb & cia.ddrb) | (0xff & ~cia.ddrb));
    case 0x2: return cia.ddra;
    case 0x3: return cia.ddrb;
    case 0x4: return uint8_t(cia.ta);
    case 0x5: return uint8_t(cia.ta >> 8);
    case 0x6: return uint8_t(cia.tb);
    case 0x7: return uint8_t(cia.tb >> 8);
    case 0x8: { uint32_t t = cia.tod_latched ? cia.tod_latch : cia.tod; cia.tod_latched = false; return uint8_t(t); }
    case 0x9: return uint8_t((cia.tod_latched ? cia.tod_latch : cia.tod) >> 8);
    case 0xa: cia.tod_latch = cia.tod; cia.tod_latched = true; return uint8_t(cia.tod >> 16);
    case 0xc: return cia.sdr;
    case 0xd: {
        uint8_t v = cia.icr;
        if (v & cia.icr_mask) v |= 0x80;
        cia.icr = 0;
        return v;
    }
    case 0xe: return cia.cra;
    case 0xf: return cia.crb;
    default: return 0xff;
    }
}

void Machine::write_cia(Cia& cia, int r, uint8_t v, bool is_a) {
    switch (r) {
    case 0x0: cia.pra = v; break;
    case 0x1: cia.prb = v; break;
    case 0x2: cia.ddra = v; break;
    case 0x3: cia.ddrb = v; break;
    case 0x4: cia.ta_latch = uint16_t((cia.ta_latch & 0xff00) | v); break;
    case 0x5:
        cia.ta_latch = uint16_t((cia.ta_latch & 0x00ff) | v << 8);
        if (!(cia.cra & 1)) cia.ta = cia.ta_latch;
        if (cia.cra & 8) { cia.ta = cia.ta_latch; cia.cra |= 1; }
        break;
    case 0x6: cia.tb_latch = uint16_t((cia.tb_latch & 0xff00) | v); break;
    case 0x7:
        cia.tb_latch = uint16_t((cia.tb_latch & 0x00ff) | v << 8);
        if (!(cia.crb & 1)) cia.tb = cia.tb_latch;
        if (cia.crb & 8) { cia.tb = cia.tb_latch; cia.crb |= 1; }
        break;
    case 0x8: if (cia.crb & 0x80) cia.alarm = (cia.alarm & 0xffff00) | v; else cia.tod = (cia.tod & 0xffff00) | v; break;
    case 0x9: if (cia.crb & 0x80) cia.alarm = (cia.alarm & 0xff00ff) | v << 8; else cia.tod = (cia.tod & 0xff00ff) | v << 8; break;
    case 0xa: if (cia.crb & 0x80) cia.alarm = (cia.alarm & 0x00ffff) | v << 16; else cia.tod = (cia.tod & 0x00ffff) | uint32_t(v) << 16; break;
    case 0xc: cia.sdr = v; break;
    case 0xd:
        if (v & 0x80) cia.icr_mask |= v & 0x1f;
        else cia.icr_mask &= ~v;
        break;
    case 0xe:
        if (is_a && (v & 0x40) && !(cia.cra & 0x40)) kbd_ack_ = 1; // keyboard handshake
        cia.cra = v & ~0x10;
        if (v & 0x10) cia.ta = cia.ta_latch;
        break;
    case 0xf:
        cia.crb = v & ~0x10;
        if (v & 0x10) cia.tb = cia.tb_latch;
        break;
    default: break;
    }
}

void Machine::cia_tick(Cia& cia, uint32_t ticks, bool is_a) {
    (void)is_a;
    uint32_t ta_underflows = 0;
    if (cia.cra & 1) {
        uint32_t t = ticks;
        while (t) {
            uint32_t step = std::min<uint32_t>(t, uint32_t(cia.ta) + 1);
            if (step == uint32_t(cia.ta) + 1) {
                t -= step;
                ++ta_underflows;
                cia_raise(cia, 0x01);
                cia.ta = cia.ta_latch;
                if (cia.cra & 8) { cia.cra &= ~1; break; }
            } else {
                cia.ta = uint16_t(cia.ta - step);
                t = 0;
            }
        }
    }
    if (cia.crb & 1) {
        uint32_t t = ((cia.crb >> 5) & 3) == 2 ? ta_underflows : ((cia.crb >> 5) & 3) == 0 ? ticks : 0;
        while (t) {
            uint32_t step = std::min<uint32_t>(t, uint32_t(cia.tb) + 1);
            if (step == uint32_t(cia.tb) + 1) {
                t -= step;
                cia_raise(cia, 0x02);
                cia.tb = cia.tb_latch;
                if (cia.crb & 8) { cia.crb &= ~1; break; }
            } else {
                cia.tb = uint16_t(cia.tb - step);
                t = 0;
            }
        }
    }
}

void Machine::feed_keyboard() {
    if (input.keys.empty() || cpu.cycles < next_key_cycle_) return;
    uint8_t code = input.keys.front();
    input.keys.pop_front();
    cia_a_.sdr = uint8_t(~((code << 1) | (code >> 7)));
    cia_raise(cia_a_, 0x08);
    next_key_cycle_ = cpu.cycles + 7100; // ~1 ms between key codes
}

void Machine::sync() {
    uint64_t elapsed = cpu.cycles - cia_cycles_;
    if (elapsed >= kEClockDivider) {
        uint32_t ticks = uint32_t(elapsed / kEClockDivider);
        cia_cycles_ += uint64_t(ticks) * kEClockDivider;
        cia_tick(cia_a_, ticks, true);
        cia_tick(cia_b_, ticks, false);
    }
    feed_keyboard();
    audio_advance(cpu.cycles);
    if (blit_irq_pending_ && !blit_busy()) { raise(INT_BLIT); blit_irq_pending_ = false; }
    if (cia_a_.icr & cia_a_.icr_mask) raise(INT_PORTS);
    if (cia_b_.icr & cia_b_.icr_mask) raise(INT_EXTER);
}

uint64_t Machine::next_event() const {
    uint64_t e = frame_start + kCyclesPerFrame;
    auto timer_event = [&](const Cia& c) {
        if ((c.cra & 1)) e = std::min<uint64_t>(e, cia_cycles_ + (uint64_t(c.ta) + 1) * kEClockDivider);
    };
    timer_event(cia_a_);
    timer_event(cia_b_);
    if (!input.keys.empty()) e = std::min(e, std::max(next_key_cycle_, cpu.cycles + 1));
    if (blit_irq_pending_) e = std::min(e, std::max(blit_end_, cpu.cycles + 1));
    for (const auto& ch : aud_)
        if (ch.active) e = std::min(e, std::max(ch.next_time, cpu.cycles + 1));
    return e;
}

void Machine::end_frame() {
    audio_advance(cpu.cycles);
    render_frame();
    frame_start += kCyclesPerFrame;
    ++frame;
    cia_a_.tod = (cia_a_.tod + 1) & 0xffffff;
    cia_b_.tod = (cia_b_.tod + kLinesPerFrame) & 0xffffff;
    raise(INT_VERTB);
}

// ---- Blitter -----------------------------------------------------------------------------

static inline uint16_t minterm(uint8_t mt, uint16_t a, uint16_t b, uint16_t c) {
    uint16_t r = 0;
    if (mt & 0x80) r |= a & b & c;
    if (mt & 0x40) r |= a & b & ~c;
    if (mt & 0x20) r |= a & ~b & c;
    if (mt & 0x10) r |= a & ~b & ~c;
    if (mt & 0x08) r |= ~a & b & c;
    if (mt & 0x04) r |= ~a & b & ~c;
    if (mt & 0x02) r |= ~a & ~b & c;
    if (mt & 0x01) r |= ~a & ~b & ~c;
    return r;
}

void Machine::blit() {
    ++blits;
    const uint16_t con0 = reg(0x040), con1 = reg(0x042);
    if (con1 & 1) { blit_line(); raise(INT_BLIT); return; }

    const uint16_t size = reg(0x058);
    const uint32_t h = (size >> 6) ? (size >> 6) : 1024;
    const uint32_t w = (size & 0x3f) ? (size & 0x3f) : 64;
    const int ash = con0 >> 12, bsh = con1 >> 12;
    const bool use_a = con0 & 0x800, use_b = con0 & 0x400, use_c = con0 & 0x200, use_d = con0 & 0x100;
    const uint8_t mt = uint8_t(con0);
    const bool desc = con1 & 2;
    const bool fill = (con1 & 0x18) != 0, fill_excl = con1 & 0x10;
    const uint16_t fwm = reg(0x044), lwm = reg(0x046);
    const int32_t step = desc ? -2 : 2;
    const int32_t amod = int16_t(reg(0x064) & 0xfffe), bmod = int16_t(reg(0x062) & 0xfffe);
    const int32_t cmod = int16_t(reg(0x060) & 0xfffe), dmod = int16_t(reg(0x066) & 0xfffe);
    uint32_t apt = reg_ptr(0x050), bpt = reg_ptr(0x04c), cpt = reg_ptr(0x048), dpt = reg_ptr(0x054);
    uint16_t adat = reg(0x074), bdat = reg(0x072), cdat = reg(0x070);
    uint16_t aold = 0, bold = 0;
    bool any = false;

    for (uint32_t y = 0; y < h; ++y) {
        uint32_t carry = (con1 >> 2) & 1;
        for (uint32_t x = 0; x < w; ++x) {
            if (use_a) { adat = chip16(apt); apt += step; }
            if (use_b) { bdat = chip16(bpt); bpt += step; }
            if (use_c) { cdat = chip16(cpt); cpt += step; }
            uint16_t am = adat;
            if (x == 0) am &= fwm;
            if (x == w - 1) am &= lwm;
            uint16_t as, bs;
            if (desc) {
                as = uint16_t((uint32_t(am) << 16 | aold) >> (16 - ash));
                bs = uint16_t((uint32_t(bdat) << 16 | bold) >> (16 - bsh));
            } else {
                as = uint16_t((uint32_t(aold) << 16 | am) >> ash);
                bs = uint16_t((uint32_t(bold) << 16 | bdat) >> bsh);
            }
            aold = am;
            bold = bdat;
            uint16_t d = minterm(mt, as, bs, cdat);
            if (fill) {
                uint16_t out = 0;
                for (int k = 0; k < 16; ++k) {
                    uint32_t bit = (d >> k) & 1;
                    carry ^= bit;
                    uint32_t o = fill_excl ? carry : (carry | bit);
                    out |= uint16_t(o << k);
                }
                d = out;
            }
            if (d) any = true;
            if (use_d) { chip16w(dpt, d); dpt += step; }
        }
        if (use_a) apt += desc ? -amod : amod;
        if (use_b) bpt += desc ? -bmod : bmod;
        if (use_c) cpt += desc ? -cmod : cmod;
        if (use_d) dpt += desc ? -dmod : dmod;
    }
    set_ptr(0x050, apt); set_ptr(0x04c, bpt); set_ptr(0x048, cpt); set_ptr(0x054, dpt);
    regs_[0x074 >> 1] = adat; regs_[0x072 >> 1] = bdat; regs_[0x070 >> 1] = cdat;
    bzero_ = !any;

    // The result is written at once; BBUSY and the interrupt follow the real duration.
    // DMA cycles per word by channels used (HRM / WinUAE cycle diagrams): 2, +1 with B,
    // +1 with C and D together; plus a short pipeline start-up.
    if (!blitter_timing) { raise(INT_BLIT); return; }
    const uint64_t per_word = 2 + (use_b ? 1 : 0) + (use_c && use_d ? 1 : 0);
    blit_end_ = blit_finish_time(cpu.cycles, uint64_t(w) * h * per_word + 4);
    blit_irq_pending_ = true;
}

// Walks the beam from `start`, giving the blitter the DMA slots that bitplane,
// refresh, disk, audio and sprite DMA leave free, until `colour_clocks` slots
// have been used. Returns the CPU cycle when that happens.
uint64_t Machine::blit_finish_time(uint64_t start, uint64_t colour_clocks) const {
    constexpr int kClocksPerLine = kCyclesPerLine / 2; // 227
    // Display geometry from the current register values.
    const bool bpl_dma = (dmacon_ & 0x300) == 0x300;
    const uint16_t con0 = reg(0x100);
    const int planes = bpl_dma ? std::min(6, (con0 >> 12) & 7) : 0;
    const bool hires = con0 & 0x8000;
    const int ddf_strt = reg(0x092) & 0xfc, ddf_stop = reg(0x094) & 0xfc;
    const int groups = ddf_stop > ddf_strt ? ((ddf_stop - ddf_strt) >> 3) + 1 : 0;
    const int bpl_slots = hires ? groups * 8 : groups * planes;
    const int vstart = reg(0x08e) >> 8;
    int vstop = reg(0x090) >> 8;
    if (!(vstop & 0x80)) vstop |= 0x100;
    constexpr int kFixedSlots = 4 + 3 + 4 + 16; // refresh, disk, audio, sprites
    const int free_display = std::max(16, kClocksPerLine - kFixedSlots - bpl_slots);
    const int free_blank = kClocksPerLine - kFixedSlots;

    uint64_t t = start;
    uint64_t need = colour_clocks;
    for (int guard = 0; guard < 4 * kLinesPerFrame; ++guard) {
        const uint64_t rel = (t - frame_start) % kCyclesPerFrame;
        const int line = int(rel / kCyclesPerLine);
        const int pos = int(rel % kCyclesPerLine) / 2;
        const int free = (planes && line >= vstart && line < vstop) ? free_display : free_blank;
        const int left = kClocksPerLine - pos;
        const uint64_t capacity = uint64_t(left) * free / kClocksPerLine;
        if (need <= capacity) return t + (need * kClocksPerLine / free) * 2 + 2;
        need -= capacity;
        t += uint64_t(left) * 2;
    }
    return t;
}

void Machine::blit_line() {
    ++line_blits;
    warn_once("blitter line mode used (not implemented yet)");
}

// ---- Disk (high-level) -------------------------------------------------------------------

// Replaces `loader` (0x15fe4): A0 memory, D0 drive flags (bit 2: one side),
// D1 first sector, D2 sector count, D3 mode (0 read, else write).
// Returns D0 = 0 with flags from `tst.l d0`, preserving all other registers.
void Machine::hle_loader() {
    m68k::Cpu& c = cpu;
    const uint32_t mem = c.a[0];
    const uint32_t first = c.d[1] & 0xffff, count = c.d[2] & 0xffff;
    const bool write = (c.d[3] & 0xff) != 0;
    const uint32_t sides = (c.d[0] & 4) ? 2 : 1;
    uint32_t result = 0;
    if (first + count > kSectors) result = 0x1e;
    // One drive, two disks: unwritten save disk sectors fall back to the game disk. But
    // write_data (0x15f68) first reads the overlay index (sector 622) and refuses to write
    // if it finds the game disk's "CA1990" magic. That read comes through
    // read_overlay_index (movem of 14 registers), returning to 0x15f78 in write_data:
    // there the save disk is the inserted one, so it reads as blank unless written.
    const bool save_disk_check =
        !write && first == 622 && count == 1 && (m68k::rd32(c, c.a[7] + 4 + 56) & 0xffffff) == 0x15f78;
    if (!result) { // the game's own league/cup saves and loads, told apart by their call sites
        switch (m68k::rd32(c, c.a[7]) & 0xffffff) {
        case 0x9852: ++league_saves; break; // save_league
        case 0x98a8: ++cup_saves; break;    // save_cup
        case 0x9a66: ++league_loads; break; // load_league (the magic check follows)
        case 0x9ab6: ++cup_loads; break;    // load_cup
        default: break;
        }
    }
    for (uint32_t k = 0; k < count && !result; ++k) {
        uint32_t s = first + k;
        uint32_t phys = (s / 11) * sides * 11 + s % 11;
        if (phys >= kSectors) { result = 0x1e; break; }
        uint8_t* dst = ram.data() + ((mem + k * 512) & m68k::kRamMask);
        if (write) {
            std::memcpy(&save_disk[phys * 512], dst, 512);
            save_written[phys] = 1;
            save_dirty = true;
        } else {
            const auto& src = (save_written[phys] || save_disk_check) ? save_disk : game_disk;
            std::memcpy(dst, &src[phys * 512], 512);
        }
    }
    c.d[0] = result;
    c.fn = (result >> 31) & 1; c.fz = result == 0; c.fv = 0; c.fc = 0;
    c.pc = m68k::rd32(c, c.a[7]);
    c.a[7] += 4;
    c.cycles += 200;
}

} // namespace amiga

namespace amiga {

void Machine::save_snapshot(Snapshot& s) const {
    s.cpu = cpu;
    s.ram.assign(ram.begin(), ram.end());
    std::memcpy(s.regs, regs_, sizeof regs_);
    s.dmacon = dmacon_; s.intena = intena_; s.intreq = intreq_; s.adkcon = adkcon_;
    s.bzero = bzero_; s.blit_irq_pending = blit_irq_pending_; s.blitter_timing = blitter_timing;
    s.blit_end = blit_end_; s.blits = blits; s.line_blits = line_blits; s.blit_wait_cycles = blit_wait_cycles;
}

void Machine::restore_snapshot(const Snapshot& s) {
    cpu = s.cpu;
    std::copy(s.ram.begin(), s.ram.end(), ram.begin());
    std::memcpy(regs_, s.regs, sizeof regs_);
    dmacon_ = s.dmacon; intena_ = s.intena; intreq_ = s.intreq; adkcon_ = s.adkcon;
    bzero_ = s.bzero; blit_irq_pending_ = s.blit_irq_pending; blitter_timing = s.blitter_timing;
    blit_end_ = s.blit_end; blits = s.blits; line_blits = s.line_blits; blit_wait_cycles = s.blit_wait_cycles;
}

} // namespace amiga
