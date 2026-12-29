#include "highlights.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <memory>
#include <thread>
#include <unordered_map>

namespace sb2 {

namespace {

constexpr int kW = 320, kH = 200;

// LSB-first bit packer that writes GIF data sub-blocks (at most 255 bytes each).
struct BitWriter {
    std::vector<uint8_t>& out;
    uint32_t acc = 0;
    int bits = 0;
    std::array<uint8_t, 255> block{};
    int fill = 0;
    void byte(uint8_t b) {
        block[size_t(fill++)] = b;
        if (fill == 255) flush_block();
    }
    void flush_block() {
        if (!fill) return;
        out.push_back(uint8_t(fill));
        out.insert(out.end(), block.begin(), block.begin() + fill);
        fill = 0;
    }
    void code(uint32_t c, int size) {
        acc |= c << bits;
        bits += size;
        while (bits >= 8) {
            byte(uint8_t(acc));
            acc >>= 8;
            bits -= 8;
        }
    }
    void finish() {
        if (bits > 0) byte(uint8_t(acc));
        acc = 0;
        bits = 0;
        flush_block();
        out.push_back(0); // block terminator
    }
};

// GIF LZW with 8-bit minimum code size.
void lzw(std::vector<uint8_t>& out, const std::vector<uint8_t>& px) {
    constexpr uint32_t kClear = 256, kEnd = 257;
    out.push_back(8);
    BitWriter bw{out};
    std::unordered_map<uint32_t, uint16_t> dict;
    dict.reserve(8192);
    uint32_t next = 258;
    int size = 9;
    bw.code(kClear, size);
    if (px.empty()) { bw.code(kEnd, size); bw.finish(); return; }
    uint32_t prefix = px[0];
    for (size_t i = 1; i < px.size(); ++i) {
        const uint32_t key = prefix << 8 | px[i];
        auto it = dict.find(key);
        if (it != dict.end()) { prefix = it->second; continue; }
        bw.code(prefix, size);
        if (next < 4096) {
            dict.emplace(key, uint16_t(next));
            if (next == (1u << size) && size < 12) ++size;
            ++next;
        } else {
            bw.code(kClear, size);
            dict.clear();
            next = 258;
            size = 9;
        }
        prefix = px[i];
    }
    bw.code(prefix, size);
    // The decoder adds a code for this one as well; keep the widths in step.
    if (next < 4096 && next == (1u << size) && size < 12) ++size;
    bw.code(kEnd, size);
    bw.finish();
}

void put16(std::vector<uint8_t>& o, int v) { o.push_back(uint8_t(v)); o.push_back(uint8_t(v >> 8)); }

} // namespace

void HighlightRecorder::push(const uint32_t* rgb, int pitch) {
    odd_ = !odd_;
    if (!odd_) return; // 25 frames per second are plenty for a clip
    std::vector<uint16_t> f;
    if (frames_.size() >= max_frames_) {
        f = std::move(frames_.front());
        frames_.pop_front();
    }
    f.resize(size_t(kW) * kH);
    for (int y = 0; y < kH; ++y) {
        const uint32_t* src = rgb + size_t(y) * pitch;
        uint16_t* dst = f.data() + size_t(y) * kW;
        for (int x = 0; x < kW; ++x) {
            const uint32_t c = src[x];
            dst[x] = uint16_t((c >> 12 & 0xf00) | (c >> 8 & 0xf0) | (c >> 4 & 0xf));
        }
    }
    frames_.push_back(std::move(f));
}

std::vector<uint8_t> HighlightRecorder::encode_gif(const std::vector<std::vector<uint16_t>>& frames, int w, int h,
                                                   int delay_cs) {
    // One palette for the clip: the Amiga's 12-bit colours, the 256 most used ones;
    // any others (rare: long fades) take the nearest of those.
    std::vector<uint32_t> count(4096, 0);
    for (const auto& f : frames)
        for (uint16_t c : f) ++count[c & 0xfff];
    std::vector<int> used;
    for (int c = 0; c < 4096; ++c)
        if (count[size_t(c)]) used.push_back(c);
    std::stable_sort(used.begin(), used.end(), [&](int a, int b) { return count[size_t(a)] > count[size_t(b)]; });
    if (used.size() > 256) used.resize(256);
    if (used.empty()) used.push_back(0);
    std::vector<uint8_t> lut(4096, 0);
    for (int c = 0; c < 4096; ++c) {
        if (!count[size_t(c)]) continue;
        int best = 0, best_d = 1 << 30;
        for (size_t i = 0; i < used.size(); ++i) {
            const int u = used[i];
            const int dr = (c >> 8) - (u >> 8), dg = (c >> 4 & 15) - (u >> 4 & 15), db = (c & 15) - (u & 15);
            const int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (d < best_d) { best_d = d; best = int(i); }
            if (!d) break;
        }
        lut[size_t(c)] = uint8_t(best);
    }

    std::vector<uint8_t> o;
    const char hdr[] = "GIF89a";
    o.insert(o.end(), hdr, hdr + 6);
    put16(o, w);
    put16(o, h);
    o.push_back(0xf7); // global colour table, 8 bits, 256 entries
    o.push_back(0);
    o.push_back(0);
    for (int i = 0; i < 256; ++i) {
        const int c = i < int(used.size()) ? used[size_t(i)] : 0;
        o.push_back(uint8_t((c >> 8 & 15) * 17));
        o.push_back(uint8_t((c >> 4 & 15) * 17));
        o.push_back(uint8_t((c & 15) * 17));
    }
    // Loop forever (NETSCAPE2.0).
    const uint8_t loop[] = {0x21, 0xff, 0x0b, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 0x03, 0x01, 0, 0, 0};
    o.insert(o.end(), loop, loop + sizeof loop);
    std::vector<uint8_t> px(size_t(w) * h);
    for (const auto& f : frames) {
        const uint8_t gce[] = {0x21, 0xf9, 0x04, 0x04, uint8_t(delay_cs), uint8_t(delay_cs >> 8), 0, 0};
        o.insert(o.end(), gce, gce + sizeof gce);
        o.push_back(0x2c);
        put16(o, 0);
        put16(o, 0);
        put16(o, w);
        put16(o, h);
        o.push_back(0);
        for (size_t i = 0; i < px.size() && i < f.size(); ++i) px[i] = lut[f[i] & 0xfff];
        lzw(o, px);
    }
    o.push_back(0x3b);
    return o;
}

bool HighlightRecorder::save(const std::filesystem::path& path, int seconds) {
    if (frames_.empty()) return false;
    size_t n = frames_.size();
    if (seconds > 0) n = std::min(n, size_t(seconds) * 25);
    auto clip = std::make_shared<std::vector<std::vector<uint16_t>>>(frames_.end() - std::ptrdiff_t(n), frames_.end());
    std::thread([clip, path] {
        const auto gif = encode_gif(*clip, kW, kH, 4); // 4/100 s: 25 frames per second
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream o(path, std::ios::binary);
        o.write(reinterpret_cast<const char*>(gif.data()), std::streamsize(gif.size()));
    }).detach();
    return true;
}

} // namespace sb2
