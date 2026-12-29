// Paula audio: four DMA channels, cycle-timed against the CPU so that the
// per-block audio interrupts the game's sound driver relies on arrive when
// they would on the real machine.
#include "amiga.h"

#include <algorithm>
#include <cmath>

namespace amiga {

namespace {
constexpr uint32_t kAudBase = 0x0a0;
constexpr uint16_t kIntAud0 = 1 << 7;
constexpr double kCyclesPerSample = kCpuHz / kAudioRate;
} // namespace

// One output byte lasts PER colour clocks = 2 * PER CPU cycles.
void Machine::audio_channel_step(int n, AudioChannel& ch) {
    const uint32_t base = kAudBase + 0x10 * uint32_t(n);
    uint32_t per = reg(int(base + 6));
    if (per < 64) per = 64;
    if (ch.byte_idx == 0) {
        ch.byte_idx = 1;
        ch.cur = int8_t(ch.word & 0xff);
    } else {
        if (ch.len_left == 0) {
            ch.ptr = reg_ptr(int(base));
            ch.len_left = reg(int(base + 4)) ? reg(int(base + 4)) : 0x10000;
            raise(uint16_t(kIntAud0 << n));
        }
        ch.word = chip16(ch.ptr);
        ch.ptr += 2;
        --ch.len_left;
        ch.byte_idx = 0;
        ch.cur = int8_t(ch.word >> 8);
    }
    ch.next_time += uint64_t(per) * 2;
}

void Machine::audio_advance(uint64_t until) {
    if (until <= audio_cycles_) return;
    audio_cycles_ = until;
    // audio_frac_ holds the absolute CPU time at which the next output sample ends.
    // Each sample is the average of the channel outputs over its period (box filter),
    // followed by the A500's analogue filters.
    while (audio_frac_ <= double(until)) {
        const uint64_t t_end = uint64_t(audio_frac_);
        const uint64_t t_start = audio_last_;
        audio_frac_ += kCyclesPerSample;
        double mix[2] = {0, 0};
        for (int n = 0; n < 4; ++n) {
            AudioChannel& ch = aud_[n];
            double acc = 0;
            uint64_t pos = t_start;
            while (ch.active && ch.next_time <= t_end) {
                if (ch.next_time > pos) { acc += double(ch.cur) * double(ch.next_time - pos); pos = ch.next_time; }
                audio_channel_step(n, ch);
            }
            if (ch.active && t_end > pos) acc += double(ch.cur) * double(t_end - pos);
            const int vol = std::min<int>(reg(int(kAudBase + 0x10 * n + 8)) & 0x7f, 64);
            // Channels 0 and 3 are left, 1 and 2 right.
            mix[(n == 1 || n == 2) ? 1 : 0] += acc * vol;
        }
        const double span = t_end > t_start ? double(t_end - t_start) : 1.0;
        audio_last_ = t_end;
        // Power LED off (CIA-A PRA bit 1 set) bypasses the switchable filter.
        const bool led_filter = !(cia_a_.pra & cia_a_.ddra & 0x02);
        double out[2];
        for (int c = 0; c < 2; ++c) {
            double x = mix[c] / span * 2.0; // two channels of +-128*64 per side -> 16 bit with headroom
            if (audio_filter == 2) filters_[c].process(x, false);
            else x = filters_[c].process(x, led_filter && audio_filter == 0);
            out[c] = x;
        }
        // Stereo width: each side takes part of the other (headphones: no sound only in one ear).
        const double own = (100.0 + std::clamp(stereo_width, 0, 100)) / 200.0;
        for (int c = 0; c < 2; ++c) {
            const double x = own * out[c] + (1.0 - own) * out[1 - c];
            audio_out.push_back(int16_t(std::clamp(x, -32768.0, 32767.0)));
        }
    }
    for (int n = 0; n < 4; ++n)
        while (aud_[n].active && aud_[n].next_time <= until) audio_channel_step(n, aud_[n]);
}

// A500 output stage: fixed one-pole RC low-pass (~4.4 kHz) and the
// LED-switched two-pole Butterworth low-pass (~3.3 kHz).
AudioFilter::AudioFilter() {
    constexpr double kPi = 3.14159265358979323846;
    rc_a = 1.0 - std::exp(-2.0 * kPi * 4420.0 / kAudioRate);
    const double w = std::tan(kPi * 3275.0 / kAudioRate);
    const double k = 1.0 / (1.0 + std::sqrt(2.0) * w + w * w);
    b0 = w * w * k; b1 = 2 * b0; b2 = b0;
    a1 = 2.0 * (w * w - 1.0) * k;
    a2 = (1.0 - std::sqrt(2.0) * w + w * w) * k;
}

double AudioFilter::process(double x, bool led) {
    rc += rc_a * (x - rc);
    const double y = b0 * rc + z1;
    z1 = b1 * rc - a1 * y + z2;
    z2 = b2 * rc - a2 * y;
    return led ? y : rc;
}

void Machine::audio_dma_changed(uint16_t old_dmacon) {
    const bool master_old = old_dmacon & 0x200, master_new = dmacon_ & 0x200;
    for (int n = 0; n < 4; ++n) {
        const bool was = master_old && (old_dmacon & (1 << n));
        const bool now = master_new && (dmacon_ & (1 << n));
        AudioChannel& ch = aud_[n];
        if (!was && now) {
            const uint32_t base = kAudBase + 0x10 * uint32_t(n);
            ch.active = true;
            ch.ptr = reg_ptr(int(base));
            ch.len_left = reg(int(base + 4)) ? reg(int(base + 4)) : 0x10000;
            raise(uint16_t(kIntAud0 << n));
            ch.word = chip16(ch.ptr);
            ch.ptr += 2;
            --ch.len_left;
            ch.byte_idx = 0;
            ch.cur = int8_t(ch.word >> 8);
            uint32_t per = std::max<uint32_t>(reg(int(base + 6)), 64);
            ch.next_time = cpu.cycles + uint64_t(per) * 2;
        } else if (was && !now) {
            ch.active = false;
            ch.cur = 0;
        }
    }
}

} // namespace amiga
