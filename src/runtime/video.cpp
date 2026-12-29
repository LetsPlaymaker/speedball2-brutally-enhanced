// Copper and bitplane display, evaluated per scanline at the end of a frame.
#include "amiga.h"

#include <cstdio>

namespace amiga {

namespace {

inline uint32_t rgb12(uint16_t c) {
    uint32_t r = (c >> 8) & 15, g = (c >> 4) & 15, b = c & 15;
    return (r * 17) << 16 | (g * 17) << 8 | (b * 17);
}

} // namespace

void Machine::render_frame() {
    uint32_t* fb = framebuffer.data();
    const bool copper_on = (dmacon_ & 0x0280) == 0x0280;
    const bool bpl_on = (dmacon_ & 0x0300) == 0x0300;
    uint32_t cop_pc = reg_ptr(0x080);
    bool cop_waiting = false;
    uint16_t cop_ir1 = 0, cop_ir2 = 0;

    // Executes copper instructions until it waits for a position beyond (y, h).
    auto run_copper = [&](int y, int h) {
        if (!copper_on) return;
        for (int guard = 0; guard < 2000; ++guard) {
            if (!cop_waiting) {
                cop_ir1 = chip16(cop_pc);
                cop_ir2 = chip16(cop_pc + 2);
                cop_pc += 4;
            }
            if (!(cop_ir1 & 1)) { // MOVE
                cop_waiting = false;
                uint32_t r = cop_ir1 & 0x1fe;
                if (r < 0x40 || (r < 0x80 && !(reg(0x02e) & 2))) return; // illegal: copper stops
                regs_[r >> 1] = cop_ir2;
                if (r == 0x088) { cop_pc = reg_ptr(0x080); }
                else if (r == 0x08a) { cop_pc = reg_ptr(0x084); }
                else if (r == 0x09c) { warn_once("copper writes INTREQ (copper interrupts are approximated)");
                                       if (cop_ir2 & 0x8000) intreq_ |= cop_ir2 & 0x7fff; else intreq_ &= ~cop_ir2; }
                else if (r == 0x096) { if (cop_ir2 & 0x8000) dmacon_ |= cop_ir2 & 0x7ff; else dmacon_ &= ~cop_ir2; }
                continue;
            }
            const uint32_t vp = cop_ir1 >> 8, hp = cop_ir1 & 0xfe;
            const uint32_t vm = ((cop_ir2 >> 8) & 0x7f) | 0x80, hm = cop_ir2 & 0xfe;
            const uint32_t bv = uint32_t(y) & 0xff, bh = uint32_t(h);
            const bool reached = (bv & vm) > (vp & vm) || ((bv & vm) == (vp & vm) && (bh & hm) >= (hp & hm));
            if (cop_ir2 & 1) { // SKIP
                cop_waiting = false;
                if (reached) cop_pc += 4;
                continue;
            }
            if (!reached) { cop_waiting = true; return; }
            cop_waiting = false;
        }
        warn_once("copper runaway");
    };

    for (int y = 0; y < kLinesPerFrame; ++y) {
        run_copper(y, 0x10);

        const uint16_t con0 = reg(0x100);
        const int planes = (con0 >> 12) & 7;
        const bool hires = con0 & 0x8000;
        const uint16_t diwstrt = reg(0x08e), diwstop = reg(0x090);
        const int vstart = diwstrt >> 8;
        const int vstop = (diwstop >> 8) | ((~diwstop >> 7) & 0x100);
        const int hstart = diwstrt & 0xff, hstop = (diwstop & 0xff) | 0x100;
        const bool in_window_v = y >= vstart && y < vstop;

        uint16_t line[6][48] = {};
        int nwords = 0;
        if (bpl_on && in_window_v && planes > 0) {
            const int ddfstrt = reg(0x092) & 0xfc, ddfstop = reg(0x094) & 0xfc;
            nwords = hires ? ((ddfstop - ddfstrt) >> 2) + 2 : ((ddfstop - ddfstrt) >> 3) + 1;
            if (nwords < 0) nwords = 0;
            if (nwords > 48) nwords = 48;
            if (hires) warn_once("hires display not implemented");
            for (int p = 0; p < planes && p < 6; ++p) {
                uint32_t ptr = reg_ptr(0x0e0 + 4 * p);
                for (int k = 0; k < nwords; ++k) { line[p][k] = chip16(ptr); ptr += 2; }
                ptr += int16_t((p & 1) ? reg(0x10a) : reg(0x108));
                set_ptr(0x0e0 + 4 * p, ptr);
            }
        }

        const int fy = y - kFbFirstLine;
        if (fy >= 0 && fy < kFbHeight) {
            uint32_t pal[64];
            for (int k = 0; k < 32; ++k) {
                pal[k] = rgb12(reg(0x180 + 2 * k));
                line_palette[fy][k] = pal[k];
                uint16_t c = reg(0x180 + 2 * k);
                pal[k + 32] = rgb12(uint16_t((c >> 1) & 0x777)); // extra half-brite
            }
            const bool ehb = planes == 6 && !(con0 & 0x0c00);
            const int h0 = (reg(0x092) & 0xfc) * 2 + 17;
            const uint16_t con1 = reg(0x102);
            const int delay[2] = {con1 & 15, (con1 >> 4) & 15};
            uint32_t* row = fb + fy * kFbWidth;
            for (int x = 0; x < kFbWidth; ++x) {
                const int h = kFbFirstH + x;
                int idx = 0;
                if (nwords && in_window_v && h >= hstart && h < hstop) {
                    for (int p = 0; p < planes && p < 6; ++p) {
                        int k = h - h0 - delay[p & 1];
                        if (k >= 0 && k < nwords * 16 && (line[p][k >> 4] & (0x8000 >> (k & 15)))) idx |= 1 << p;
                    }
                }
                row[x] = ehb ? pal[idx & 63] : pal[idx & 31];
            }
        }

        run_copper(y, 0xe2);
    }
}

} // namespace amiga
