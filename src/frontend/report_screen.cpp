// Match report in the game's look (see report_screen.h).
#include "frontend/report_screen.h"

#include <algorithm>
#include <cstring>

namespace sb2 {
namespace {

// The game's font block in memory and the fonts in it (5 bitplanes each; glyphs
// A-Z, 0-9, then a few extra ones).
constexpr uint32_t kBlock = 0x44364, kBlockEnd = 0x47b7c;
constexpr uint32_t kAddrOrange = 0x44364, kAddrMenu = 0x44b5c, kAddrWhite = 0x475dc, kAddrGreen = 0x4703c;
constexpr uint32_t kMenuPal = 0x16994, kMgmtPal = 0x132; // the game's palettes (kept in memory)
constexpr int kW = 320, kH = 200;

uint32_t amiga_rgb(uint16_t v) {
    return 0xff000000u | (uint32_t((v >> 8) & 15) * 17u << 16) | (uint32_t((v >> 4) & 15) * 17u << 8) |
           uint32_t(v & 15) * 17u;
}

// Stand-ins for characters the game's fonts lack, 8x8, drawn in the font's main colour.
struct Extra { char c; uint8_t rows[8]; };
constexpr Extra kExtras[] = {
    {':', {0x00, 0x30, 0x30, 0x00, 0x30, 0x30, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30, 0x00}},
    {',', {0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x10, 0x20}},
    {'-', {0x00, 0x00, 0x00, 0x78, 0x00, 0x00, 0x00, 0x00}},
    {'%', {0x00, 0xc4, 0xc8, 0x10, 0x20, 0x4c, 0x8c, 0x00}},
    {'/', {0x00, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x00}},
    {'(', {0x00, 0x10, 0x20, 0x20, 0x20, 0x20, 0x10, 0x00}},
    {')', {0x00, 0x20, 0x10, 0x10, 0x10, 0x10, 0x20, 0x00}},
    {'+', {0x00, 0x00, 0x20, 0x70, 0x20, 0x00, 0x00, 0x00}},
    {'\'', {0x00, 0x20, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'!', {0x00, 0x30, 0x30, 0x30, 0x30, 0x00, 0x30, 0x00}},
    {'?', {0x00, 0x78, 0x0c, 0x18, 0x30, 0x00, 0x30, 0x00}},
    {'&', {0x00, 0x30, 0x48, 0x30, 0x54, 0x48, 0x34, 0x00}},
};

void put(uint32_t* px, int x, int y, uint32_t c) {
    if (x >= 0 && y >= 0 && x < kW && y < kH) px[y * kW + x] = c;
}
void fill(uint32_t* px, int x, int y, int w, int h, uint32_t c) {
    for (int j = std::max(0, y); j < std::min(kH, y + h); ++j)
        for (int i = std::max(0, x); i < std::min(kW, x + w); ++i) px[j * kW + i] = c;
}
// Blend towards c by a/256.
void shade(uint32_t* px, int x, int y, int w, int h, uint32_t c, int a) {
    for (int j = std::max(0, y); j < std::min(kH, y + h); ++j)
        for (int i = std::max(0, x); i < std::min(kW, x + w); ++i) {
            uint32_t& p = px[j * kW + i];
            uint32_t o = 0xff000000u;
            for (int s = 0; s < 24; s += 8) {
                const int v = int((p >> s) & 255), t = int((c >> s) & 255);
                o |= uint32_t(v + (t - v) * a / 256) << s;
            }
            p = o;
        }
}
// A raised metal frame like the game's panels.
void panel(uint32_t* px, int x, int y, int w, int h) {
    shade(px, x, y, w, h, 0xff0c1018, 200);
    fill(px, x, y, w, 1, 0xff99a0b0);
    fill(px, x, y, 1, h, 0xff99a0b0);
    fill(px, x, y + h - 1, w, 1, 0xff22242c);
    fill(px, x + w - 1, y, 1, h, 0xff22242c);
    fill(px, x + 1, y + 1, w - 2, 1, 0xff555b6a);
    fill(px, x + 1, y + 1, 1, h - 2, 0xff555b6a);
}

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    }
    return s;
}
std::string cut(const std::string& s, size_t n) { return s.size() > n ? s.substr(0, n) : s; }

} // namespace

void GameFonts::capture(const std::vector<uint8_t>& ram) {
    if (ok() || ram.size() < kBlockEnd) return;
    // Recognised by the first bytes of each font (the ones of the original disk).
    static const uint8_t sig_o[] = {0x88, 0x7c, 0x4c, 0x4c}, sig_m[] = {0x00, 0x00, 0x28, 0x30},
                         sig_w[] = {0x00, 0x74, 0x44, 0x44}, sig_g[] = {0x00, 0xf8, 0xd8, 0x88};
    if (std::memcmp(&ram[kAddrOrange], sig_o, 4) || std::memcmp(&ram[kAddrMenu], sig_m, 4) ||
        std::memcmp(&ram[kAddrWhite], sig_w, 4) || std::memcmp(&ram[kAddrGreen], sig_g, 4))
        return;
    data_.assign(ram.begin() + kBlock, ram.begin() + kBlockEnd);
    for (int i = 0; i < 32; ++i) {
        menu_pal_[i] = amiga_rgb(uint16_t(ram[kMenuPal + 2 * i] << 8 | ram[kMenuPal + 2 * i + 1]));
        mgmt_pal_[i] = amiga_rgb(uint16_t(ram[kMgmtPal + 2 * i] << 8 | ram[kMgmtPal + 2 * i + 1]));
    }
}

int GameFonts::draw(uint32_t* px, int, int, int, int x, int y, const std::string& text, Font f) const {
    if (!ok()) return 0;
    const int gw = f == kMenu ? 16 : 8, gh = gw, bpr = gw / 8, glyph = bpr * gh * 5;
    const uint32_t base = (f == kMenu ? kAddrMenu : f == kOrange ? kAddrOrange : f == kWhite ? kAddrWhite : kAddrGreen) - kBlock;
    const uint32_t* pal = f == kMenu || f == kOrange ? menu_pal_ : mgmt_pal_;
    const int count = f == kMenu ? 38 : f == kOrange ? 51 : 36;
    // Main colour for stand-ins: the most used one of the letter 'H'.
    int hist[32] = {};
    auto pixel = [&](int g, int gx, int gy) {
        int v = 0;
        for (int p = 0; p < 5; ++p)
            if (data_[base + uint32_t(g * glyph + p * gh * bpr + gy * bpr + gx / 8)] & (0x80 >> (gx % 8))) v |= 1 << p;
        return v;
    };
    for (int gy = 0; gy < gh; ++gy)
        for (int gx = 0; gx < gw; ++gx) ++hist[pixel(7, gx, gy)];
    int main = 1;
    for (int i = 1; i < 32; ++i)
        if (hist[i] > hist[main]) main = i;

    int cx = x;
    for (char ch : upper(text)) {
        int g = -1;
        if (ch >= 'A' && ch <= 'Z') g = ch - 'A';
        else if (ch >= '0' && ch <= '9') g = 26 + ch - '0';
        else if (f == kOrange && ch == '.') g = 36;
        else if (f == kOrange && ch == '-') g = 37;
        if (g >= 0 && g < count) {
            for (int gy = 0; gy < gh; ++gy)
                for (int gx = 0; gx < gw; ++gx)
                    if (const int v = pixel(g, gx, gy))
                        // The white font is coloured by another screen's palette: drawn plain.
                        put(px, cx + gx, y + gy,
                            f == kWhite ? 0xffd8dce8u : f == kGreen ? (v == 31 ? 0xffc8ffc8u : 0xff66dd66u) : pal[v]);
        } else {
            for (const Extra& e : kExtras)
                if (e.c == ch) {
                    const int sc = gw / 8; // the menu font is twice the size
                    for (int gy = 0; gy < 8; ++gy)
                        for (int gx = 0; gx < 8; ++gx)
                            if (e.rows[gy] & (0x80 >> gx)) {
                                fill(px, cx + gx * sc + 1, y + gy * sc + 1, sc, sc, 0xff000000u);
                                fill(px, cx + gx * sc, y + gy * sc, sc, sc, f == kWhite ? 0xffd8dce8u : f == kGreen ? 0xff66dd66u : pal[main]);
                            }
                }
        }
        cx += gw;
    }
    return cx - x;
}

namespace {
constexpr int kEventsPerPage = 14;
int event_pages(const career::MatchReport::Final& r) {
    return std::max(1, int((r.events.size() + kEventsPerPage - 1) / kEventsPerPage));
}
} // namespace

int report_screen_pages(const career::MatchReport::Final& r) { return 1 + event_pages(r) + 2; }

void draw_report_screen(uint32_t* px, const GameFonts& fonts, const career::MatchReport::Final& r, int page,
                        const uint32_t* backdrop, int backdrop_pitch, bool de, const std::string& hint) {
    using F = GameFonts;
    // Backdrop: the last game picture, dimmed.
    if (backdrop) {
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                const uint32_t c = backdrop[y * backdrop_pitch + x];
                px[y * kW + x] = 0xff000000u | ((c >> 2) & 0x3f3f3f);
            }
    } else {
        fill(px, 0, 0, kW, kH, 0xff080a10);
    }
    auto text = [&](int x, int y, const std::string& s, F::Font f) { fonts.draw(px, kW, kW, kH, x, y, s, f); };
    auto center = [&](int y, const std::string& s, F::Font f) { text((kW - F::width(s, f)) / 2, y, s, f); };
    auto right = [&](int x, int y, const std::string& s, F::Font f) { text(x - F::width(s, f), y, s, f); };

    const int pages = report_screen_pages(r), ev_pages = event_pages(r);
    panel(px, 4, 4, kW - 8, kH - 8);
    // Bottom line: page and keys.
    fill(px, 8, kH - 19, kW - 16, 1, 0xff2c3240);
    text(10, kH - 15, hint, F::kOrange);
    right(kW - 10, kH - 15, std::to_string(page) + "/" + std::to_string(pages), F::kWhite);

    if (page == 1) {
        center(10, de ? "SPIELBERICHT" : "MATCH REPORT", F::kMenu);
        // Teams and points, like the game's result screen.
        text(14, 32, cut(r.team[0], 17), F::kOrange);
        right(kW - 14, 32, cut(r.team[1], 17), F::kOrange);
        text(14, 42, std::to_string(r.points[0]), F::kMenu);
        right(kW - 14, 42, std::to_string(r.points[1]), F::kMenu);
        center(46, de ? "PUNKTE" : "POINTS", F::kWhite);
        int y = 64;
        for (const auto& row : r.rows) {
            fill(px, 10, y - 3, kW - 20, 1, 0xff1c2230);
            text(18, y, upper(row.a), F::kGreen);
            right(kW - 18, y, upper(row.b), F::kGreen);
            center(y, row.label, F::kWhite);
            y += 12;
        }
        if (r.mvp_team >= 0) {
            fill(px, 10, y - 3, kW - 20, 1, 0xff1c2230);
            center(y + 3, de ? "SPIELER DES SPIELS" : "PLAYER OF THE MATCH", F::kOrange);
            center(y + 14, upper(cut(r.mvp, 16) + " - " + cut(r.team[r.mvp_team], 16)), F::kGreen);
        }
        return;
    }
    if (page <= 1 + ev_pages) {
        const int p = page - 2;
        center(10, de ? "SPIELVERLAUF" : "TIMELINE", F::kMenu);
        text(14, 32, cut(r.team[0], 17), F::kOrange);
        right(kW - 14, 32, cut(r.team[1], 17), F::kOrange);
        fill(px, kW / 2, 44, 1, kH - 66, 0xff2c3240);
        if (r.events.empty()) center(60, de ? "KEINE TORE" : "NO GOALS", F::kWhite);
        int y = 46;
        for (size_t i = size_t(p) * kEventsPerPage; i < r.events.size() && i < size_t(p + 1) * kEventsPerPage; ++i) {
            const auto& e = r.events[i];
            // Goals green, injuries orange, on the scoring team's side; the clock in the middle.
            const F::Font f = e.injury ? F::kOrange : F::kGreen;
            const std::string who = upper(cut(e.who, 10)) + (e.injury ? "+" : "");
            std::string clock = e.clock;
            const size_t sp = clock.find(' ');
            if (sp != std::string::npos) clock = clock.substr(sp + 1);
            if (e.team == 0) {
                right(kW / 2 - 6, y, who, f);
                text(12, y, clock, F::kWhite);
            } else {
                text(kW / 2 + 6, y, who, f);
                right(kW - 12, y, clock, F::kWhite);
            }
            y += 9;
        }
        center(kH - 30, de ? "GRUEN TOR   ORANGE + VERLETZT" : "GREEN GOAL   ORANGE + INJURED", F::kWhite);
        return;
    }
    const int t = page - 2 - ev_pages;
    if (t < 0 || t > 1) return;
    center(10, upper(cut(r.team[t], 19)), F::kMenu);
    int y = 34;
    text(14, y, "NAME", F::kOrange);
    right(176, y, de ? "TORE" : "GOAL", F::kOrange);
    right(216, y, de ? "TACK" : "TACK", F::kOrange);
    right(256, y, de ? "PAR" : "SAVE", F::kOrange);
    right(304, y, de ? "BALL" : "BALL", F::kOrange);
    y += 14;
    for (const auto& p : r.players[t]) {
        if (y > kH - 34) break;
        fill(px, 10, y - 3, kW - 20, 1, 0xff1c2230);
        text(14, y, upper(cut(p.name, 15)), F::kWhite);
        right(176, y, std::to_string(p.goals), F::kGreen);
        right(216, y, std::to_string(p.tackles), F::kGreen);
        right(256, y, std::to_string(p.saves), F::kGreen);
        right(304, y, p.share >= 0 ? std::to_string(p.share) + "%" : "-", F::kGreen);
        y += 11;
    }
    center(kH - 30, de ? "BALL - ANTEIL AM BALLBESITZ DES TEAMS" : "BALL - SHARE OF THE TEAM'S POSSESSION", F::kWhite);
}

} // namespace sb2
