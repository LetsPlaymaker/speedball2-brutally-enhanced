// Armour colours (see armor.h).
#include "frontend/armor.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sb2 {
namespace {

constexpr uint32_t kSpriteObj0 = 0x631e;  // first player sprite object; +0 its picture pointer
constexpr int kFrames = 130, kSize = 32;  // 32x32, 4 bitplanes of 128 bytes each
constexpr float kHelmetRadius = 6.5f;     // the round helmet around the stripe's centre

uint32_t rd32(const std::vector<uint8_t>& r, uint32_t a) {
    return uint32_t(r[a]) << 24 | uint32_t(r[a + 1]) << 16 | uint32_t(r[a + 2]) << 8 | r[a + 3];
}

} // namespace

bool ArmorPainter::prepare(const std::vector<uint8_t>& ram) {
    const uint32_t img = rd32(ram, kSpriteObj0) & 0xffffff;
    if (img == img_ && !idx_.empty()) return true;
    if (img == 0 || img + kFrames * 512 > ram.size()) return false;
    img_ = img;
    idx_.assign(size_t(kFrames) * kSize * kSize, 0);
    part_.assign(idx_.size(), 0);
    for (int f = 0; f < kFrames; ++f) {
        uint8_t* ix = &idx_[size_t(f) * kSize * kSize];
        float sx = 0, sy = 0;
        int n = 0;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x) {
                int v = 0;
                for (int p = 0; p < 4; ++p)
                    if (ram[img + uint32_t(f) * 512 + uint32_t(p) * 128 + uint32_t(y) * 4 + uint32_t(x) / 8] &
                        (0x80 >> (x & 7)))
                        v |= 1 << p;
                ix[y * kSize + x] = uint8_t(v);
                if (v == 15) { sx += float(x); sy += float(y); ++n; } // helmet stripe
            }
        // Parts by colour: shiny plates 2 3 8 10, dark suit 9 11 12 14, gloves 6 7;
        // 1 and 4 are outline and ground shadow, 13/15 the stripe (team colour already).
        // Whatever lies on the round helmet around the stripe is the helmet.
        const float cx = n ? sx / float(n) : -100, cy = n ? sy / float(n) : -100;
        for (int y = 0; y < kSize; ++y)
            for (int x = 0; x < kSize; ++x) {
                const int v = ix[y * kSize + x];
                uint8_t part = 0;
                if (v == 2 || v == 3 || v == 8 || v == 10) part = kArmorPlates;
                else if (v == 9 || v == 11 || v == 12 || v == 14) part = kArmorSuit;
                else if (v == 6 || v == 7) part = kArmorGloves;
                if (part && part != kArmorGloves && std::hypot(float(x) - cx, float(y) - cy) <= kHelmetRadius)
                    part = kArmorHelmet;
                part_[size_t(f) * kSize * kSize + size_t(y) * kSize + size_t(x)] = part;
            }
    }
    return true;
}

uint32_t ArmorPainter::colorize(uint32_t orig, uint32_t team) {
    const uint64_t key = uint64_t(orig & 0xffffff) << 24 | (team & 0xffffff);
    for (const auto& c : cache_)
        if (c.first == key) return c.second;
    // Keep the brightness of the metal (shading, highlights), take hue and saturation
    // of the team colour; dark team colours darken it, light ones lighten it.
    auto ch = [](uint32_t c, int s) { return float((c >> s) & 255) / 255.0f; };
    const float r0 = ch(orig, 16), g0 = ch(orig, 8), b0 = ch(orig, 0);
    const float tr = ch(team, 16), tg = ch(team, 8), tb = ch(team, 0);
    const float L0 = 0.299f * r0 + 0.587f * g0 + 0.114f * b0;
    const float tmax = std::max({tr, tg, tb}), tmin = std::min({tr, tg, tb});
    const float tl = (tmax + tmin) / 2, tL = 0.299f * tr + 0.587f * tg + 0.114f * tb;
    float h = 0, s = 0;
    if (tmax > tmin) {
        const float d = tmax - tmin;
        s = tl > 0.5f ? d / (2 - tmax - tmin) : d / (tmax + tmin);
        if (tmax == tr) h = (tg - tb) / d + (tg < tb ? 6 : 0);
        else if (tmax == tg) h = (tb - tr) / d + 2;
        else h = (tr - tg) / d + 4;
        h /= 6;
    }
    const float L = std::clamp(L0 * (0.6f + 0.8f * tL), 0.0f, 1.0f);
    s *= 0.85f * (1.0f - std::abs(2 * L - 1) * 0.6f); // highlights and deep shadow stay greyer
    auto hue = [](float p, float q, float t) {
        if (t < 0) t += 1;
        if (t > 1) t -= 1;
        if (t < 1.0f / 6) return p + (q - p) * 6 * t;
        if (t < 0.5f) return q;
        if (t < 2.0f / 3) return p + (q - p) * (2.0f / 3 - t) * 6;
        return p;
    };
    float r = L, g = L, b = L;
    if (s > 0) {
        const float q = L < 0.5f ? L * (1 + s) : L + s - L * s, p = 2 * L - q;
        r = hue(p, q, h + 1.0f / 3);
        g = hue(p, q, h);
        b = hue(p, q, h - 1.0f / 3);
    }
    auto u8 = [](float v) { return uint32_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    const uint32_t out = (orig & 0xff000000u) | u8(r) << 16 | u8(g) << 8 | u8(b);
    if (cache_.size() > 512) cache_.clear();
    cache_.push_back({key, out});
    return out;
}

bool ArmorPainter::preview(int frame, int parts, uint32_t team, const uint16_t* pal12, uint32_t* out) {
    if (idx_.empty() || frame < 0 || frame >= kFrames) return false;
    const uint8_t* ix = &idx_[size_t(frame) * kSize * kSize];
    const uint8_t* pt = &part_[size_t(frame) * kSize * kSize];
    for (int i = 0; i < kSize * kSize; ++i) {
        const int v = ix[i];
        if (!v) { out[i] = 0; continue; }
        const uint16_t c = pal12[v == 15 ? 13 : v]; // the stripe as player 1's team has it
        uint32_t rgb = uint32_t((c >> 8) & 15) * 17 << 16 | uint32_t((c >> 4) & 15) * 17 << 8 | uint32_t(c & 15) * 17;
        if (team && (v == 13 || v == 15)) rgb = team;
        else if (team && (pt[i] & parts)) rgb = colorize(rgb, team);
        out[i] = 0xff000000u | rgb;
    }
    return true;
}

int ArmorPainter::match(const uint32_t* rgb, int pitch, int w, int h, int ox, int oy,
                        const std::function<const uint32_t*(int)>& pal, const std::vector<ArmorDraw>& draws) const {
    if (idx_.empty()) return 0;
    int n = 0;
    for (const auto& d : draws) {
        if (d.frame < 0 || d.frame >= kFrames) continue;
        const uint8_t* ix = &idx_[size_t(d.frame) * kSize * kSize];
        for (int y = 0; y < kSize; y += 2) {
            const int py = d.wy - oy + y;
            if (py < 0 || py >= h) continue;
            const uint32_t* row_pal = pal(py);
            for (int x = 0; x < kSize; x += 2) {
                const int v = ix[y * kSize + x], px = d.wx - ox + x;
                if (v && px >= 0 && px < w && (rgb[size_t(py) * pitch + px] & 0xffffff) == (row_pal[v] & 0xffffff)) ++n;
            }
        }
    }
    return n;
}

void ArmorPainter::paint(uint32_t* rgb, int pitch, int w, int h, int ox, int oy,
                         const std::function<const uint32_t*(int)>& pal, const std::vector<ArmorDraw>& draws, int parts,
                         uint32_t c1, uint32_t c2) {
    if (!parts || idx_.empty() || draws.empty()) return;
    claim_.assign(size_t(w) * h, 0);
    // Front to back: the sprite drawn last is in front; a pixel belongs to the first
    // sprite (from the front) whose own colour it still shows.
    for (auto d = draws.rbegin(); d != draws.rend(); ++d) {
        if (d->frame < 0 || d->frame >= kFrames) continue;
        const uint8_t* ix = &idx_[size_t(d->frame) * kSize * kSize];
        const uint8_t* pt = &part_[size_t(d->frame) * kSize * kSize];
        const uint32_t team = d->p1 ? c1 : c2;
        for (int y = 0; y < kSize; ++y) {
            const int py = d->wy - oy + y;
            if (py < 0 || py >= h) continue;
            const uint32_t* row_pal = pal(py);
            if (!row_pal) continue;
            for (int x = 0; x < kSize; ++x) {
                const int v = ix[y * kSize + x];
                if (!v) continue;
                const int px = d->wx - ox + x;
                if (px < 0 || px >= w) continue;
                uint8_t& cl = claim_[size_t(py) * w + px];
                if (cl) continue;
                uint32_t& c = rgb[size_t(py) * pitch + px];
                if ((c & 0xffffff) != (row_pal[v] & 0xffffff)) continue; // something else in front
                cl = 1;
                if (pt[y * kSize + x] & parts) c = colorize(c, team);
            }
        }
    }
}

} // namespace sb2
