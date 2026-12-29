// Amiga 500 (OCS, PAL) hardware as seen by the game: custom chips at
// register level (Copper, Blitter, bitplanes, Paula interrupts), the two
// CIAs, and a high-level replacement for the game's disk loader.
#pragma once

#include "m68k/cpu.h"

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace amiga {

constexpr int kCyclesPerLine = 454;  // 227 colour clocks * 2
constexpr int kLinesPerFrame = 313;  // PAL short frame
constexpr int kCyclesPerFrame = kCyclesPerLine * kLinesPerFrame;
constexpr int kEClockDivider = 10;   // CIA timers run at CPU clock / 10

// Output canvas: lowres pixels, horizontal positions 0x61..0x1e0,
// lines 26..313 (everything a PAL monitor could show, plus margin).
constexpr int kFbWidth = 384;
constexpr int kFbHeight = 288;
constexpr int kFbFirstH = 0x61;
constexpr int kFbFirstLine = 26;

struct Cia {
    uint8_t pra = 0xff, prb = 0xff, ddra = 0, ddrb = 0;
    uint16_t ta = 0xffff, tb = 0xffff, ta_latch = 0xffff, tb_latch = 0xffff;
    uint8_t cra = 0, crb = 0;
    uint8_t icr = 0, icr_mask = 0;
    uint8_t sdr = 0;
    uint32_t tod = 0, tod_latch = 0, alarm = 0;
    bool tod_latched = false;
};

constexpr double kCpuHz = 7093790.0;  // PAL 68000 clock
constexpr int kAudioRate = 44100;

struct AudioChannel {
    bool active = false;
    uint32_t ptr = 0;
    uint32_t len_left = 0;
    uint16_t word = 0;
    int byte_idx = 0;
    int8_t cur = 0;
    uint64_t next_time = 0;
};

struct AudioFilter {
    AudioFilter();
    double process(double x, bool led);
    double rc_a, rc = 0;                    // fixed RC stage
    double b0, b1, b2, a1, a2, z1 = 0, z2 = 0; // LED filter (transposed direct form II)
};

// Input state set by the front end each frame.
struct Input {
    // Index 0 = player 1 (joystick port, JOY1DAT), 1 = player 2 (mouse port, JOY0DAT).
    bool up[2] = {}, down[2] = {}, left[2] = {}, right[2] = {}, fire[2] = {};
    std::deque<uint8_t> keys; // raw Amiga key codes (bit 7 = release)
};

class Machine {
public:
    Machine();

    m68k::Cpu cpu;
    std::vector<uint8_t> ram;
    Input input;

    // Disk images: the player's game disk (read only) and a save disk that
    // receives everything the game writes (league, cup, replays).
    std::vector<uint8_t> game_disk;
    std::vector<uint8_t> save_disk;
    std::vector<uint8_t> save_written; // per sector
    bool save_dirty = false;
    // Counts of the game's own league/cup saves and loads on the save disk (league at
    // sector 0, cup at sector 22), so the frontend can keep career data in step.
    uint32_t league_saves = 0, league_loads = 0, cup_saves = 0, cup_loads = 0;

    // Frame timing.
    uint64_t frame_start = 0;
    uint32_t frame = 0;

    // Video output for the last completed frame (0x00RRGGBB).
    std::array<uint32_t, kFbWidth * kFbHeight> framebuffer{};
    // Colours 0-31 of every framebuffer line as the copper left them (for the wide view).
    std::array<std::array<uint32_t, 32>, kFbHeight> line_palette{};
    // Audio produced so far, interleaved stereo at kAudioRate. The front end drains it.
    std::vector<int16_t> audio_out;

    // Called by the CPU bus.
    uint32_t read(uint32_t addr, int size);
    void write(uint32_t addr, uint32_t value, int size);

    // Highest pending interrupt level that is enabled, 0 if none.
    int pending_irq() const;
    // Advance CIA timers etc. to the CPU's current cycle count.
    void sync();
    // End-of-frame work: render the frame, raise VERTB, start the next frame.
    void end_frame();
    // Cycle count of the next event the CPU must stop for (frame end, timers).
    uint64_t next_event() const;

    // High-level replacement for the game's `loader` routine (0x15fe4).
    void hle_loader();

    // Save states (everything except the save disk). `game_id` identifies the
    // game image; loading a state made for another image fails.
    std::vector<uint8_t> save_state(uint32_t game_id);
    bool load_state(const std::vector<uint8_t>& data, uint32_t game_id);

    // Audio output filter: 0 = authentic A500 (RC + LED filter as the game sets it),
    // 1 = RC filter only, 2 = unfiltered.
    int audio_filter = 0;
    // Stereo width in percent: 100 = the Amiga's hard left/right channels, 0 = mono.
    int stereo_width = 100;

    // Blitter timing: false = every blit finishes instantly (pre-timing behaviour).
    bool blitter_timing = true;

    // Everything a call into the game's drawing code can change: CPU, chip RAM and the
    // custom chip registers it touches. Audio, CIAs and the frame are left alone.
    struct Snapshot {
        m68k::Cpu cpu;
        std::vector<uint8_t> ram;
        uint16_t regs[0x100];
        uint16_t dmacon, intena, intreq, adkcon;
        bool bzero, blit_irq_pending, blitter_timing;
        uint64_t blit_end, blits, line_blits, blit_wait_cycles;
    };
    void save_snapshot(Snapshot& s) const;
    uint32_t copper_list() const { return reg_ptr(0x080); } // COP1LC
    void restore_snapshot(const Snapshot& s);

    // Diagnostics.
    uint64_t blits = 0, line_blits = 0;
    uint64_t blit_wait_cycles = 0; // CPU cycles stalled because a blit was started while busy
    std::vector<std::string> warnings;
    void warn_once(const std::string& msg);

private:
    uint16_t regs_[0x100] = {}; // last written value of each custom register
    uint16_t dmacon_ = 0, intena_ = 0, intreq_ = 0, adkcon_ = 0;
    bool bzero_ = false;
    uint64_t blit_end_ = 0;      // CPU cycle at which the running blit finishes
    bool blit_irq_pending_ = false;
    bool blit_busy() const { return cpu.cycles < blit_end_; }
    uint64_t blit_finish_time(uint64_t start, uint64_t colour_clocks) const;
    Cia cia_a_, cia_b_;
    uint64_t cia_cycles_ = 0;
    uint8_t kbd_ack_ = 0;
    uint64_t next_key_cycle_ = 0;

    uint16_t reg(int offset) const { return regs_[(offset >> 1) & 0xff]; }
    uint32_t reg_ptr(int offset) const { return (uint32_t(reg(offset)) << 16 | reg(offset + 2)) & 0x7fffe; }
    void set_ptr(int offset, uint32_t v) { regs_[(offset >> 1) & 0xff] = uint16_t(v >> 16); regs_[((offset + 2) >> 1) & 0xff] = uint16_t(v); }

    uint16_t read_custom(uint32_t offset);
    void write_custom(uint32_t offset, uint16_t value);
    uint8_t read_cia(Cia& cia, int reg, bool is_a);
    void write_cia(Cia& cia, int reg, uint8_t value, bool is_a);
    void cia_tick(Cia& cia, uint32_t ticks, bool is_a);
    void cia_raise(Cia& cia, uint8_t bit);
    void raise(uint16_t intreq_bits) { intreq_ |= intreq_bits; }

    AudioChannel aud_[4];
    uint64_t audio_cycles_ = 0;     // CPU time up to which audio has been produced
    double audio_frac_ = 0;
    uint64_t audio_last_ = 0;       // end of the last output sample
    AudioFilter filters_[2];
    void audio_advance(uint64_t until);
    void audio_channel_step(int n, AudioChannel& ch);
    void audio_dma_changed(uint16_t old_dmacon);

    void blit();
    void blit_line();
    void render_frame();
    void feed_keyboard();

    template <typename IO> void state_fields(IO& io);

    uint32_t beam_cycles() const { return uint32_t(cpu.cycles - frame_start); }
    uint16_t chip16(uint32_t a) const { a &= 0x7fffe; return uint16_t(ram[a] << 8 | ram[a + 1]); }
    void chip16w(uint32_t a, uint16_t v) { a &= 0x7fffe; ram[a] = uint8_t(v >> 8); ram[a + 1] = uint8_t(v); }
};

} // namespace amiga
