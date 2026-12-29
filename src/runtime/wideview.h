// Wide camera for matches: shows more of the pitch than the original 320x184 view.
//
// The picture is drawn by the game itself: on a saved copy of the machine state the
// camera origin is moved to a few neighbouring positions, the game's own pitch and
// sprite drawing (redraw_pitch, draw_game) runs for each, and the sections are joined
// at 1:1 world pixels. The state is restored afterwards, so the match itself is not
// touched: same rules, same timing, same random numbers.
#pragma once

#include "amiga.h"
#include "runtime.h"

#include <cstdint>
#include <vector>

namespace sb2 {

constexpr uint32_t kDrawGame = 0x011e0c;   // draw_game: entered once per drawn match frame
constexpr uint32_t kReplayFrame = 0x012302; // replay_frame: a replay is shown (drawn differently)

// True while the match screen (pitch with status bar) is displayed, also when paused.
bool is_match_display(const amiga::Machine& m);

struct WideView {
    int w = 0, h = 0;          // size of the pitch area in pixels
    int x = 0, y = 0;          // its top-left corner in the world
    std::vector<uint8_t> idx;  // w * h colour numbers 0-31
    std::vector<int16_t> line; // per row: the view line it was drawn on (for its colours)
    // The monitor (goal picture, injury, texts) is not drawn into the wide picture: it is
    // shown at its original size and place (96x64 at x 16, y 8), whatever the zoom.
    uint32_t monitor = 0;      // address of its picture (5 planes of 96x64), 0 = none
};

// Colours the view with the machine's current palette (fades keep working when the
// game does not redraw). `out` has w * h pixels, `pitch` in pixels.
void wide_view_rgb(const WideView& v, const amiga::Machine& m, int pal_line0, uint32_t* out, int pitch);

// Renders a w x h view (w <= 640, h <= 1152, w >= 320, h >= 184) centred on the
// game's camera. Only valid in a match frame that drew the
// game (see kDrawGame). Returns false if the game code is not the expected one.
bool render_wide_view(amiga::Machine& m, Runtime& rt, int w, int h, WideView& v);

constexpr int kMonitorW = 96, kMonitorH = 64, kMonitorX = 16, kMonitorY = 8;
// Colours the monitor picture (kMonitorW x kMonitorH) with the palette of its view lines.
void monitor_rgb(const WideView& v, const amiga::Machine& m, int pal_line0, uint32_t* out);

} // namespace sb2
