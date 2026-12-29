#include "wideview.h"

#include <algorithm>

namespace sb2 {

namespace {

// Game addresses (Amiga version, from the reverse-engineered disassembly).
constexpr uint32_t kScreenBack = 0x0000a4;      // long: buffer being drawn
constexpr uint32_t kXOrigin = 0x00018e;         // word: camera x, 0..320
constexpr uint32_t kYOrigin = 0x000190;         // word: camera y, 0..968
constexpr uint32_t kDirtyMap = 0x0019ea;        // byte per 16x16 block, 40 per row, bit per screen
constexpr uint32_t kScreenLineTable = 0x0055d2; // 184 words: offset of each view line in screen_back
constexpr uint32_t kRedrawPitch = 0x011b88;
constexpr uint32_t kMiscFlags = 0x000172;         // bit 7: monitor shown, bit 3: injury
constexpr uint32_t kInjuryState = 0x0052bf;
constexpr uint32_t kOverlayTextPtr = 0x002710;    // long, 0 = goal picture
constexpr uint32_t kMonitorGoal = 0x0173be, kMonitorInjury = 0x0182be, kMonitorText = 0x01a0be;
constexpr uint32_t kPlaneSize = 0x224a;         // 336 x 209 / 8
constexpr int kWorldW = 640, kWorldH = 1152;
constexpr int kViewW = 320, kViewH = 184;

uint16_t rd16(const amiga::Machine& m, uint32_t a) { return uint16_t(m.ram[a] << 8 | m.ram[a + 1]); }
uint32_t rd32(const amiga::Machine& m, uint32_t a) { return uint32_t(rd16(m, a)) << 16 | rd16(m, a + 2); }
void wr16(amiga::Machine& m, uint32_t a, uint16_t v) { m.ram[a] = uint8_t(v >> 8); m.ram[a + 1] = uint8_t(v); }

// Camera origins (x a multiple of 16) whose views together cover [from, from + len).
std::vector<int> pass_origins(int from, int len, int view, int max_origin, int align) {
    std::vector<int> o;
    int p = from / align * align;
    for (;;) {
        p = std::min(p, max_origin);
        if (!o.empty() && p <= o.back()) break;
        o.push_back(p);
        if (p + view >= from + len) break;
        p += view;
    }
    return o;
}

} // namespace

bool render_wide_view(amiga::Machine& m, Runtime& rt, int w, int h, WideView& v) {
    // The expected code at the two entry points (movem / bsr), else this is not the game we know.
    if (rd16(m, kRedrawPitch) != 0x61b0 || rd16(m, kDrawGame) != 0x48e7) return false;
    w = std::clamp(w, kViewW, kWorldW);
    h = std::clamp(h, kViewH, kWorldH);
    const int cx = rd16(m, kXOrigin) + kViewW / 2, cy = rd16(m, kYOrigin) + kViewH / 2;
    v.w = w;
    v.h = h;
    v.x = std::clamp(cx - w / 2, 0, kWorldW - w);
    v.y = std::clamp(cy - h / 2, 0, kWorldH - h);
    v.idx.assign(size_t(w) * h, 0);
    v.line.assign(size_t(h), 0);

    static amiga::Machine::Snapshot saved; // reused buffer
    m.save_snapshot(saved);
    m.blitter_timing = false; // blits complete at once, no waiting
    bool ok = true, first = true;
    for (int oy : pass_origins(v.y, h, kViewH, kWorldH - kViewH, 1)) {
        for (int ox : pass_origins(v.x, w, kViewW, kWorldW - kViewW, 16)) {
            wr16(m, kXOrigin, uint16_t(ox));
            wr16(m, kYOrigin, uint16_t(oy));
            // Redraw every block of this view on every screen buffer.
            for (int r = 0; r < 13; ++r)
                for (int c = 0; c < 21; ++c) {
                    const int bx = ox / 16 + c, by = oy / 16 + r;
                    if (bx < 40 && by < kWorldH / 16) m.ram[kDirtyMap + by * 40 + bx] = 7;
                }
            if (!rt.call(kRedrawPitch) || !rt.call(kDrawGame)) { ok = false; break; }
            // The monitor (goal, injury, texts) goes to the top left of the wide view,
            // chosen as match_tick does; texts were already built by the game this tick.
            // It is not drawn into the picture but shown on top at its own size.
            if (first) {
                v.monitor = 0;
                if (m.ram[kMiscFlags] & 0x80) {
                    uint32_t pic = kMonitorText;
                    if (m.ram[kMiscFlags] & 0x08) { if (m.ram[kInjuryState] <= 1) pic = kMonitorInjury; }
                    else if (rd32(m, kOverlayTextPtr) == 0) pic = kMonitorGoal;
                    v.monitor = pic;
                }
            }
            first = false;
            const uint32_t back = rd32(m, kScreenBack) & 0x7fffe;
            for (int line = 0; line < kViewH; ++line) {
                const int wy = oy + line - v.y;
                if (wy < 0 || wy >= h) continue;
                const uint32_t row = back + rd16(m, kScreenLineTable + 2 * line);
                v.line[size_t(wy)] = int16_t(line);
                uint8_t* dst = v.idx.data() + size_t(wy) * w;
                for (int x = 0; x < kViewW; ++x) {
                    const int wx = ox + x - v.x;
                    if (wx < 0 || wx >= w) continue;
                    const uint32_t a = row + uint32_t(x >> 3);
                    const int bit = 7 - (x & 7);
                    int idx = 0;
                    for (int p = 0; p < 5; ++p)
                        idx |= ((m.ram[(a + p * kPlaneSize) & 0x7ffff] >> bit) & 1) << p;
                    dst[wx] = uint8_t(idx);
                }
            }
        }
        if (!ok) break;
    }
    m.restore_snapshot(saved);
    return ok;
}

bool is_match_display(const amiga::Machine& m) {
    // The three copper lists with status bar (copper_N_buf_sb); menus use the ones without.
    const uint32_t c = m.copper_list();
    return c == 0x016d38 || c == 0x016fd0 || c == 0x017268;
}

void monitor_rgb(const WideView& v, const amiga::Machine& m, int pal_line0, uint32_t* out) {
    constexpr uint32_t kPlane = kMonitorW * kMonitorH / 8; // 0x300, as add_monitor_overlay blits it
    for (int y = 0; y < kMonitorH; ++y) {
        const auto& pal = m.line_palette[std::clamp(pal_line0 + kMonitorY + y, 0, amiga::kFbHeight - 1)];
        for (int x = 0; x < kMonitorW; ++x) {
            int idx = 0;
            for (int p = 0; p < 5; ++p) {
                const uint8_t b = m.ram[(v.monitor + p * kPlane + uint32_t(y * kMonitorW + x) / 8) & 0x7ffff];
                idx |= ((b >> (7 - (x & 7))) & 1) << p;
            }
            out[y * kMonitorW + x] = pal[idx];
        }
    }
}

void wide_view_rgb(const WideView& v, const amiga::Machine& m, int pal_line0, uint32_t* out, int pitch) {
    for (int y = 0; y < v.h; ++y) {
        const auto& pal = m.line_palette[std::clamp(pal_line0 + v.line[size_t(y)], 0, amiga::kFbHeight - 1)];
        const uint8_t* src = v.idx.data() + size_t(y) * v.w;
        uint32_t* dst = out + size_t(y) * pitch;
        for (int x = 0; x < v.w; ++x) dst[x] = pal[src[x] & 31];
    }
}

} // namespace sb2
