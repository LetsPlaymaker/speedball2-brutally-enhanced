// Match report in the game's own look: 320x200 like the game screens, drawn with the
// game's fonts and palettes, taken from the game's memory while a menu shows them
// (nothing of the game is stored with the program).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "career/match_report.h"

namespace sb2 {

class GameFonts {
public:
    // Copies the fonts when they are in memory (menus; a match reuses that memory).
    // Cheap enough for every frame; does nothing once it has them.
    void capture(const std::vector<uint8_t>& ram);
    bool ok() const { return !data_.empty(); }

    enum Font { kMenu, kOrange, kWhite, kGreen };
    // Draws text (upper case; missing characters get a simple stand-in) at x, y.
    // Returns the width in pixels.
    int draw(uint32_t* px, int pitch, int w, int h, int x, int y, const std::string& text, Font f) const;
    static int width(const std::string& text, Font f) { return int(text.size()) * (f == kMenu ? 16 : 8); }

private:
    std::vector<uint8_t> data_;  // the game's font block
    uint32_t menu_pal_[32] = {}, mgmt_pal_[32] = {};
};

// Pages of the report screen: overview, timeline (may need several), one per team.
int report_screen_pages(const career::MatchReport::Final& r);

// Draws page `page` (1-based) into px (320x200, ARGB). `backdrop` is the last game
// picture (pitch kFbWidth), shown dimmed behind; may be null. `hint` goes at the bottom.
void draw_report_screen(uint32_t* px, const GameFonts& fonts, const career::MatchReport::Final& r, int page,
                        const uint32_t* backdrop, int backdrop_pitch, bool german, const std::string& hint);

} // namespace sb2
