// Armour colours (both modes, only the picture): the players' armour in the team colour,
// by body part. The game draws its players with one set of grey armour for both teams;
// only the helmet stripe differs. Each player sprite the game draws is recorded (frame,
// position, team) and its visible pixels in the finished picture are recoloured - the
// game and its memory stay untouched.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace sb2 {

// Body parts, found from the sprite pictures themselves.
enum ArmorPart : int {
    kArmorHelmet = 1, // the helmet around the stripe
    kArmorPlates = 2, // the shiny plates: shoulders, elbows, knees
    kArmorSuit = 4,   // the dark armour suit
    kArmorGloves = 8, // gloves (brown)
};

// One player sprite as the game drew it: world position of its top-left corner.
struct ArmorDraw {
    int wx, wy, frame;
    bool p1; // on player 1's team
};

class ArmorPainter {
public:
    // Reads the player sprite pictures (once; again if they move). False if not found.
    bool prepare(const std::vector<uint8_t>& ram);
    // Recolours the sprites in an RGB picture whose pixel (x, y) shows world point
    // (ox + x, oy + y); `pal(y)` gives the 32 colours of row y. Only pixels that still
    // show the sprite's own colour are changed (others are in front of it).
    void paint(uint32_t* rgb, int pitch, int w, int h, int ox, int oy, const std::function<const uint32_t*(int)>& pal,
               const std::vector<ArmorDraw>& draws, int parts, uint32_t c1, uint32_t c2);

    // A player picture for previews: frame `frame` (32x32) as ARGB, transparent where
    // empty; player 1's look with `team` on the stripe and on `parts` (team 0: original).
    // `pal12` = the game's 16 match colours ($RGB). Needs prepare().
    bool preview(int frame, int parts, uint32_t team, const uint16_t* pal12, uint32_t* out);
    // How many sprite pixels of `draws` the picture shows unchanged (to find the pass
    // that is on screen).
    int match(const uint32_t* rgb, int pitch, int w, int h, int ox, int oy,
              const std::function<const uint32_t*(int)>& pal, const std::vector<ArmorDraw>& draws) const;

private:
    uint32_t img_ = 0;
    std::vector<uint8_t> idx_;  // colour number per sprite pixel (130 frames of 32x32)
    std::vector<uint8_t> part_; // ArmorPart bits per sprite pixel
    std::vector<uint8_t> claim_;
    std::vector<std::pair<uint64_t, uint32_t>> cache_; // (colour, team) -> result
    uint32_t colorize(uint32_t orig, uint32_t team);
};

} // namespace sb2
