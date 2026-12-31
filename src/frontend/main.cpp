// Speedball 2 (Amiga) recomp: SDL3 front end with built-in launcher.
//
//   speedball2 [--classic | --enhanced] [--setup] [--window] [--mute] [--data <dir>] [disk.adf]
//
// Classic = the unchanged Amiga game, Enhanced = Phase A2 career features. Without
// --classic/--enhanced the launcher asks (last choice preselected). Enhanced keeps
// its save disk, save states and career files in <data>/enhanced.
//
// On first start the launcher asks for the player's disk image and builds the
// native game module from it (sb2game.dll in the data directory). Later starts
// go straight into the game; --setup opens the launcher again. Game saves
// (league, cup, replays) go to a separate save disk in the data directory;
// the player's disk image is never modified.
#include "core/adf.h"
#include "career/career.h"
#include "career/career_flow.h"
#include "career/match_report.h"
#include "core/gamedata.h"
#include "core/utf8_args.h"
#include "frontend/highlights.h"
#include "frontend/report_screen.h"
#include "frontend/armor.h"
#include "frontend/diag.h"
#include "frontend/launcher_ui.h"
#include "runtime/game_module.h"
#include "runtime/runtime.h"
#include "runtime/wideview.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <cctype>
#include <cmath>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>

namespace {

// The game's display window (DIW 0x2c81-0x2cc1 + 200 lines) inside the machine's canvas.
constexpr int kViewX = 32, kViewY = 18, kViewW = 320, kViewH = 200;

// F10 cycles: fit (keep aspect, fill as much as possible), integer scaling, stretch.
const SDL_RendererLogicalPresentation kScaleModes[3] = {
    SDL_LOGICAL_PRESENTATION_LETTERBOX, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE, SDL_LOGICAL_PRESENTATION_STRETCH};

int amiga_keycode(SDL_Scancode sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) {
        static const uint8_t letters[26] = {0x20, 0x35, 0x33, 0x22, 0x12, 0x23, 0x24, 0x25, 0x17, 0x26, 0x27, 0x28, 0x37,
                                            0x36, 0x18, 0x19, 0x10, 0x13, 0x21, 0x14, 0x16, 0x34, 0x11, 0x32, 0x15, 0x31};
        return letters[sc - SDL_SCANCODE_A];
    }
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return 0x01 + (sc - SDL_SCANCODE_1);
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F10) return 0x50 + (sc - SDL_SCANCODE_F1);
    switch (sc) {
    case SDL_SCANCODE_0: return 0x0a;
    case SDL_SCANCODE_GRAVE: return 0x00;
    case SDL_SCANCODE_MINUS: return 0x0b;
    case SDL_SCANCODE_EQUALS: return 0x0c;
    case SDL_SCANCODE_BACKSLASH: return 0x0d;
    case SDL_SCANCODE_LEFTBRACKET: return 0x1a;
    case SDL_SCANCODE_RIGHTBRACKET: return 0x1b;
    case SDL_SCANCODE_SEMICOLON: return 0x29;
    case SDL_SCANCODE_APOSTROPHE: return 0x2a;
    case SDL_SCANCODE_COMMA: return 0x38;
    case SDL_SCANCODE_PERIOD: return 0x39;
    case SDL_SCANCODE_SLASH: return 0x3a;
    case SDL_SCANCODE_SPACE: return 0x40;
    case SDL_SCANCODE_BACKSPACE: return 0x41;
    case SDL_SCANCODE_TAB: return 0x42;
    case SDL_SCANCODE_KP_ENTER: return 0x43;
    case SDL_SCANCODE_RETURN: return 0x44;
    case SDL_SCANCODE_ESCAPE: return 0x45;
    case SDL_SCANCODE_DELETE: return 0x46;
    case SDL_SCANCODE_UP: return 0x4c;
    case SDL_SCANCODE_DOWN: return 0x4d;
    case SDL_SCANCODE_RIGHT: return 0x4e;
    case SDL_SCANCODE_LEFT: return 0x4f;
    case SDL_SCANCODE_LSHIFT: return 0x60;
    case SDL_SCANCODE_RSHIFT: return 0x61;
    case SDL_SCANCODE_CAPSLOCK: return 0x62;
    case SDL_SCANCODE_LCTRL: return 0x63;
    case SDL_SCANCODE_LALT: return 0x64;
    case SDL_SCANCODE_RALT: return 0x65;
    case SDL_SCANCODE_LGUI: return 0x66;
    case SDL_SCANCODE_RGUI: return 0x67;
    case SDL_SCANCODE_KP_0: return 0x0f;
    case SDL_SCANCODE_KP_1: return 0x1d;
    case SDL_SCANCODE_KP_2: return 0x1e;
    case SDL_SCANCODE_KP_3: return 0x1f;
    case SDL_SCANCODE_KP_4: return 0x2d;
    case SDL_SCANCODE_KP_5: return 0x2e;
    case SDL_SCANCODE_KP_6: return 0x2f;
    case SDL_SCANCODE_KP_7: return 0x3d;
    case SDL_SCANCODE_KP_8: return 0x3e;
    case SDL_SCANCODE_KP_9: return 0x3f;
    case SDL_SCANCODE_KP_PERIOD: return 0x3c;
    case SDL_SCANCODE_KP_MINUS: return 0x4a;
    case SDL_SCANCODE_KP_PLUS: return 0x5e;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x5d;
    case SDL_SCANCODE_KP_DIVIDE: return 0x5c;
    default: return -1;
    }
}

std::filesystem::path g_data_dir;

std::filesystem::path g_mode_dir; // <data> (Classic) or <data>/enhanced (Enhanced)
bool g_enhanced = false;
#if !defined(SB2_WITH_ENHANCED)
#define SB2_WITH_ENHANCED 0
#endif
// The career features of Enhanced (endless league, budget, contracts, tactics, ...) are
// set aside in v1.0; the Enhanced mode itself (own saves, gameplay options such as the
// difficulty) is always there.
constexpr bool kCareerAvailable = SB2_WITH_ENHANCED != 0;
bool g_career = false; // Enhanced with the career features

std::filesystem::path save_path(const std::string& file) { return g_mode_dir / file; } // wide on Windows: umlaut user folders

void load_save_disk(amiga::Machine& m) {
    std::ifstream d(save_path("savedisk.adf"), std::ios::binary), w(save_path("savedisk.map"), std::ios::binary);
    if (!d || !w) return;
    std::vector<uint8_t> disk((std::istreambuf_iterator<char>(d)), std::istreambuf_iterator<char>());
    std::vector<uint8_t> map((std::istreambuf_iterator<char>(w)), std::istreambuf_iterator<char>());
    if (disk.size() == m.save_disk.size() && map.size() == m.save_written.size()) {
        m.save_disk = std::move(disk);
        m.save_written = std::move(map);
    }
}

void store_save_disk(amiga::Machine& m) {
    if (!m.save_dirty) return;
    std::ofstream d(save_path("savedisk.adf"), std::ios::binary), w(save_path("savedisk.map"), std::ios::binary);
    d.write(reinterpret_cast<const char*>(m.save_disk.data()), std::streamsize(m.save_disk.size()));
    w.write(reinterpret_cast<const char*>(m.save_written.data()), std::streamsize(m.save_written.size()));
    m.save_dirty = false;
}

struct Pad { SDL_Gamepad* pad = nullptr; SDL_JoystickID id = 0; };
Pad pads[2];

void fatal(const std::string& msg) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Speedball 2", msg.c_str(), nullptr);
    std::fprintf(stderr, "%s\n", msg.c_str());
}

constexpr int kActions = 5;
const char* const kActionNames[kActions] = {"up", "down", "left", "right", "fire"};

// Player settings, kept in <data>/settings.ini as key=value lines.
struct Settings {
    int fullscreen = 1;
    int scale = 0;  // index into kScaleModes
    int filter = 0; // amiga::Machine::audio_filter
    int mode = 0;           // last launcher choice: 0 = Classic, 1 = Enhanced
    int vsync = 1;          // present in step with the display (no tearing)
    int fullscreen_50hz = 1; // fullscreen: use a 50 Hz display mode if the monitor offers one
    int crt = 0;            // scanlines: 0 off, 1 light, 2 strong (F7)
    int state_slot = 1;     // save state slot 1..4 (F6), used by F5/F8
    int tactic = 0;         // Enhanced team tactic (F2): 0 balanced = original, 1 attacking, 2 defensive
    int skip_intro = 0;     // both modes: start at the main menu (launcher option)
    int menu_tips = 1;      // both modes: help line for the key under the cursor in the manager screens (F3)
    int smooth = 0;         // both modes: 0 original pixels, 1 smoothed (Scale2x twice + soft scaling), 2 sharp
                            // (even pixel sizes, soft only at the pixel borders); launcher option / F4
    int language = 0;       // 0 system, 1 German, 2 English (launcher)
    int camera = 0;         // match camera: 0 original, 1 further out (1.5x), 2 far out (2x), 3-5 the same
                            // in 16:9 (wider, no side bars on widescreen monitors); launcher / F12
    int speed = 100;        // game speed in percent, 80-120 (whole machine, sound pitch follows); launcher / F2
    int match_report = 1;   // both modes: match report opens by itself after the final whistle (Tab shows it again)
    int team_colors = 0;    // both modes: own team colours on (launcher F, Shift+F4), 0 = original
    int team_own = 2;       // colour of player 1's team (sb2::kTeamColors)
    int team_opp = -1;      // computer opponents: -1 a colour of their own per team, else this colour
    int team_p2 = 1;        // a human player 2
    int armor_parts = 3;    // parts in the team colour: 1 helmet, 2 plates, 4 suit, 8 gloves (launcher R, Ctrl+F4)
    int difficulty = 0;     // Enhanced: computer opponents' values in steps of 10 % (-2..2), 0 = original
    int stereo = 50;        // stereo width in % (100 = the Amiga's hard left/right, 0 = mono)
    int settings_rev = 0;   // file layout: older files get new defaults where meanings changed
    int replay = 2;         // both modes: TV replay after a goal (1.5x, then slow motion): 0 off, 1 own goals, 2 all
    int auto_clips = 0;     // both modes: save every replayed goal as GIF by itself (else Shift+F12 / pad_clip)
    int rewind = 20;        // both modes: seconds kept for rewinding (hold Backspace), 0 = off
    // Enhanced only (Classic never changes the game):
    int endless_league = 1;   // league goes on season after season
    int season_evolution = 1; // computer teams get a little stronger every season
    int player_development = 1; // own squad ages: youth grows, veterans decline and retire
    int budget = 1;             // wages after every league match, prize money at season end
    int career_cup = 1;         // the 16 league teams play the cup after every season
    int contracts = 1;          // contracts expire; renewing costs a signing fee (needs budget)
    int market_renewal = 1;     // bought market players are replaced at season end
    int season_summary = 1;     // season review page opens by itself at season end
    // Keyboard joystick per player and action (up, down, left, right, fire); SDL key names in the file.
    std::vector<SDL_Scancode> keys[2][kActions] = {
        {{SDL_SCANCODE_UP}, {SDL_SCANCODE_DOWN}, {SDL_SCANCODE_LEFT}, {SDL_SCANCODE_RIGHT},
         {SDL_SCANCODE_RCTRL, SDL_SCANCODE_SPACE}},
        {{SDL_SCANCODE_W}, {SDL_SCANCODE_S}, {SDL_SCANCODE_A}, {SDL_SCANCODE_D}, {SDL_SCANCODE_LSHIFT}}};
    // Gamepad buttons (both pads; SDL names such as a, b, x, y, back, start, leftshoulder).
    std::vector<SDL_GamepadButton> pad_fire = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST};
    std::vector<SDL_GamepadButton> pad_pause = {SDL_GAMEPAD_BUTTON_START};  // Amiga key P: pauses a match
    std::vector<SDL_GamepadButton> pad_escape = {SDL_GAMEPAD_BUTTON_BACK};  // Amiga Esc (quit when paused)
    std::vector<SDL_GamepadButton> pad_info = {SDL_GAMEPAD_BUTTON_NORTH};   // Enhanced: career info (like Tab)
    std::vector<SDL_GamepadButton> pad_tactic = {SDL_GAMEPAD_BUTTON_WEST};  // Enhanced: team tactic (like F2)
    std::vector<SDL_GamepadButton> pad_rewind = {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}; // hold: rewind (like Backspace)
    std::vector<SDL_GamepadButton> pad_clip = {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER};  // save the last 8 s as GIF (Shift+F12)
};

// "a|b" -> buttons; unknown names are skipped.
std::vector<SDL_GamepadButton> parse_pad_buttons(const std::string& val) {
    std::vector<SDL_GamepadButton> list;
    size_t pos = 0;
    while (pos <= val.size()) {
        size_t bar = val.find('|', pos);
        if (bar == std::string::npos) bar = val.size();
        const SDL_GamepadButton b = SDL_GetGamepadButtonFromString(val.substr(pos, bar - pos).c_str());
        if (b != SDL_GAMEPAD_BUTTON_INVALID) list.push_back(b);
        pos = bar + 1;
    }
    return list;
}

std::string pad_buttons_text(const std::vector<SDL_GamepadButton>& list) {
    std::string out;
    for (auto b : list) {
        if (!out.empty()) out += "|";
        if (const char* n = SDL_GetGamepadStringForButton(b)) out += n;
    }
    return out;
}

bool has_button(const std::vector<SDL_GamepadButton>& list, uint8_t b) {
    return std::find(list.begin(), list.end(), SDL_GamepadButton(b)) != list.end();
}

std::string key_setting_name(int player, int action) {
    return "p" + std::to_string(player + 1) + "_" + kActionNames[action];
}

Settings load_settings() {
    Settings s;
    std::ifstream in(g_data_dir / "settings.ini");
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), val = line.substr(eq + 1);
        const int v = std::atoi(val.c_str());
        if (k == "fullscreen") s.fullscreen = v ? 1 : 0;
        else if (k == "scale" && v >= 0 && v < 3) s.scale = v;
        else if (k == "audio_filter" && v >= 0 && v < 3) s.filter = v;
        else if (k == "stereo" && v >= 0 && v <= 100) s.stereo = v;
        else if (k == "difficulty" && v >= -2 && v <= 2) s.difficulty = v;
        else if (k == "mode") s.mode = v ? 1 : 0;
        else if (k == "vsync") s.vsync = v ? 1 : 0;
        else if (k == "fullscreen_50hz") s.fullscreen_50hz = v ? 1 : 0;
        else if (k == "crt" && v >= 0 && v < 3) s.crt = v;
        else if (k == "state_slot" && v >= 1 && v <= 4) s.state_slot = v;
        else if (k == "tactic" && v >= 0 && v < sb2::career::kTactics) s.tactic = v;
        else if (k == "skip_intro") s.skip_intro = v != 0;
        else if (k == "menu_tips") s.menu_tips = v != 0;
        else if (k == "smooth" && v >= 0 && v <= 2) s.smooth = v;
        else if (k == "language" && v >= 0 && v <= 2) s.language = v;
        else if (k == "camera" && v >= 0 && v <= 5) s.camera = v;
        else if (k == "speed" && v >= 80 && v <= 120) s.speed = v / 10 * 10;
        else if (k == "pad_fire" && !parse_pad_buttons(val).empty()) s.pad_fire = parse_pad_buttons(val);
        else if (k == "pad_pause") s.pad_pause = parse_pad_buttons(val);
        else if (k == "pad_escape") s.pad_escape = parse_pad_buttons(val);
        else if (k == "pad_info") s.pad_info = parse_pad_buttons(val);
        else if (k == "pad_tactic") s.pad_tactic = parse_pad_buttons(val);
        else if (k == "pad_rewind") s.pad_rewind = parse_pad_buttons(val);
        else if (k == "rewind" && v >= 0 && v <= 60) s.rewind = v;
        else if (k == "match_report") s.match_report = v ? 1 : 0;
        else if (k == "replay" && v >= 0 && v <= 2) s.replay = v;
        else if (k == "settings_rev") s.settings_rev = v;
        else if (k == "team_colors") s.team_colors = v ? 1 : 0;
        else if (k == "team_own" && v >= 0 && v < sb2::kTeamColorCount) s.team_own = v;
        else if (k == "team_opp" && v >= -1 && v < sb2::kTeamColorCount) s.team_opp = v;
        else if (k == "team_p2" && v >= 0 && v < sb2::kTeamColorCount) s.team_p2 = v;
        else if (k == "armor_parts" && v >= 0 && v <= 15) s.armor_parts = v;
        else if (k == "auto_clips") s.auto_clips = v ? 1 : 0;
        else if (k == "pad_clip") s.pad_clip = parse_pad_buttons(val);
        else if (k == "endless_league") s.endless_league = v ? 1 : 0;
        else if (k == "season_evolution") s.season_evolution = v ? 1 : 0;
        else if (k == "player_development") s.player_development = v ? 1 : 0;
        else if (k == "budget") s.budget = v ? 1 : 0;
        else if (k == "career_cup") s.career_cup = v ? 1 : 0;
        else if (k == "contracts") s.contracts = v ? 1 : 0;
        else if (k == "market_renewal") s.market_renewal = v ? 1 : 0;
        else if (k == "season_summary") s.season_summary = v ? 1 : 0;
        for (int p = 0; p < 2; ++p)
            for (int a = 0; a < kActions; ++a) {
                if (k != key_setting_name(p, a)) continue;
                // "Right Ctrl|Space": several keys separated by '|'.
                std::vector<SDL_Scancode> list;
                size_t pos = 0;
                while (pos <= val.size()) {
                    size_t bar = val.find('|', pos);
                    if (bar == std::string::npos) bar = val.size();
                    SDL_Scancode sc = SDL_GetScancodeFromName(val.substr(pos, bar - pos).c_str());
                    if (sc != SDL_SCANCODE_UNKNOWN) list.push_back(sc);
                    pos = bar + 1;
                }
                if (!list.empty()) s.keys[p][a] = list;
            }
    }
    if (s.settings_rev < 2) { // rev 2: replays after every goal by default (was: own goals)
        if (s.replay == 1) s.replay = 2;
        s.settings_rev = 2;
    }
    return s;
}

void save_settings(const Settings& s) {
    std::ofstream o(g_data_dir / "settings.ini");
    o << "settings_rev=" << s.settings_rev << "\n";
    o << "fullscreen=" << s.fullscreen << "\nscale=" << s.scale << "\naudio_filter=" << s.filter << "\n";
    o << "# stereo width in percent: 100 = the Amiga's hard left/right channels, 0 = mono (headphones: 50)\n";
    o << "stereo=" << s.stereo << "\n";
    o << "# Enhanced only: computer opponents' values -2 (-20 %) .. 2 (+20 %), 0 = original\n";
    o << "difficulty=" << s.difficulty << "\n";
    o << "# display: vsync (no tearing), 50 Hz fullscreen mode when available (smoothest)\n";
    o << "vsync=" << s.vsync << "\nfullscreen_50hz=" << s.fullscreen_50hz << "\n";
    o << "# scanlines like a CRT monitor: 0 off, 1 light, 2 strong (F7)\n";
    o << "crt=" << s.crt << "\n";
    o << "# save state slot 1..4 (F6 switches, F5 saves, F8 loads)\n";
    o << "state_slot=" << s.state_slot << "\n";
    o << "# Enhanced team tactic (F2): 0 balanced (original), 1 attacking, 2 defensive\n";
    o << "tactic=" << s.tactic << "\n";
    o << "# Both modes: skip the intro (logos, story) and start at the main menu\n";
    o << "skip_intro=" << s.skip_intro << "\n";
    o << "# Both modes: help line for the key under the cursor in manager, transfer and gym (F3)\n";
    o << "menu_tips=" << s.menu_tips << "\n";
    o << "# Both modes: picture (F4): 0 original pixels, 1 smoothed (rounded pixel edges), 2 sharp (even pixels)\n";
    o << "smooth=" << s.smooth << "\n";
    o << "# Language: 0 as the system, 1 German, 2 English\n";
    o << "language=" << s.language << "\n";
    o << "# Match camera: 0 original view, 1 further out (1.5x), 2 far out (2x), 3/4/5 = 0/1/2 in 16:9 - F12\n";
    o << "camera=" << s.camera << "\n";
    o << "# Game speed in percent, 80-120 (100 = Amiga PAL, 49.92 frames/s) - F2\n";
    o << "speed=" << s.speed << "\n";
    o << "# Rewind: seconds kept (0-60, 0 = off); hold Backspace or pad_rewind to go back\n";
    o << "rewind=" << s.rewind << "\n";
    o << "# Both modes: match report after the final whistle (1 = opens by itself, 0 = only with Tab)\n";
    o << "match_report=" << s.match_report << "\n";
    o << "# Both modes: replay after a goal (normal speed 1.5x camera, then slow motion): 0 off, 1 own goals, 2 all goals\n";
    o << "replay=" << s.replay << "\n";
    o << "# Both modes: team colours, only the picture (helmets, markers, energy bars): 0 original, 1 on\n"
         "# colours: 0 blue, 1 red, 2 green, 3 yellow, 4 orange, 5 purple, 6 turquoise, 7 pink, 8 white,\n"
         "# 9 black, 10 gold, 11 silver, 12 navy, 13 sky blue, 14 bordeaux, 15 dark green, 16 lime, 17 mint,\n"
         "# 18 brown, 19 beige, 20 lilac, 21 magenta, 22 olive, 23 petrol. team_own = player 1's team; team_opp = computer opponents (-1: each\n"
         "# team its own, never the own or a similar one); team_p2 = a human player 2\n";
    o << "team_colors=" << s.team_colors << "\nteam_own=" << s.team_own << "\nteam_opp=" << s.team_opp
      << "\nteam_p2=" << s.team_p2 << "\n";
    o << "# parts of the armour in the team colour (add up): 1 helmet, 2 shiny plates (shoulders, elbows,\n"
         "# knees), 4 dark armour suit, 8 gloves; 0 = only the helmet stripe as in the original\n";
    o << "armor_parts=" << s.armor_parts << "\n";
    o << "# Both modes: 1 = every replayed goal is also saved as GIF in the highlights folder (else Shift+F12 / pad_clip)\n";
    o << "auto_clips=" << s.auto_clips << "\n";
    o << "# Gamepad buttons (SDL names: a b x y back start leftshoulder rightshoulder ...), several with |\n";
    o << "pad_fire=" << pad_buttons_text(s.pad_fire) << "\npad_pause=" << pad_buttons_text(s.pad_pause)
      << "\npad_escape=" << pad_buttons_text(s.pad_escape) << "\npad_info=" << pad_buttons_text(s.pad_info)
      << "\npad_tactic=" << pad_buttons_text(s.pad_tactic) << "\npad_rewind=" << pad_buttons_text(s.pad_rewind)
      << "\npad_clip=" << pad_buttons_text(s.pad_clip) << "\n";
    o << "# last mode: 0 = Classic (original game), 1 = Enhanced\n";
    o << "mode=" << s.mode << "\n";
    o << "# Enhanced mode only:\n";
    o << "# 1 = league continues season after season with promotion and relegation (0 = original)\n";
    o << "endless_league=" << s.endless_league << "\n";
    o << "# 1 = computer teams get a little stronger every new season (with endless_league)\n";
    o << "season_evolution=" << s.season_evolution << "\n";
    o << "player_development=" << s.player_development << "\n";
    o << "budget=" << s.budget << "\n";
    o << "career_cup=" << s.career_cup << "\n";
    o << "contracts=" << s.contracts << "\n";
    o << "market_renewal=" << s.market_renewal << "\n";
    o << "season_summary=" << s.season_summary << "\n";
    o << "# Keyboard joystick: SDL key names, several keys separated by |\n";
    for (int p = 0; p < 2; ++p)
        for (int a = 0; a < kActions; ++a) {
            o << key_setting_name(p, a) << "=";
            for (size_t n = 0; n < s.keys[p][a].size(); ++n) o << (n ? "|" : "") << SDL_GetScancodeName(s.keys[p][a][n]);
            o << "\n";
        }
}

void log_line(const std::string& s);
// 1..4 if hz is (close to) that multiple of 50 Hz, else 0.
int pal_multiple(float hz) {
    for (int k = 1; k <= 4; ++k)
        if (hz > 50.0f * k - 0.6f * k && hz < 50.0f * k + 0.6f * k) return k;
    return 0;
}

// Fullscreen in a 50 Hz mode at desktop resolution if the display offers one (one
// Amiga frame per refresh = perfectly smooth), else borderless desktop fullscreen.
void apply_fullscreen(SDL_Window* win, bool on, bool want_50hz) {
    const SDL_DisplayMode* chosen = nullptr;
    if (want_50hz) { // also when windowed: logs the modes, used on the next fullscreen switch
        const SDL_DisplayID d = SDL_GetDisplayForWindow(win);
        const SDL_DisplayMode* desk = SDL_GetDesktopDisplayMode(d);
        int n = 0;
        SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(d, &n);
        std::string list;
        for (int k = 0; modes && k < n && desk; ++k) {
            if (modes[k]->w != desk->w || modes[k]->h != desk->h) continue;
            list += " " + std::to_string(modes[k]->refresh_rate).substr(0, 6);
            if (pal_multiple(modes[k]->refresh_rate) &&
                (!chosen || modes[k]->refresh_rate > chosen->refresh_rate)) // highest = lowest latency
                chosen = modes[k];
        }
        log_line("fullscreen modes at desktop size (Hz):" + list + (chosen ? "  -> " + std::to_string(chosen->refresh_rate) : "  -> desktop"));
        SDL_SetWindowFullscreenMode(win, chosen); // nullptr = borderless desktop
        SDL_free(modes);
    }
    SDL_SetWindowFullscreen(win, on);
    SDL_SyncWindow(win);
}

// Refresh rate the window is shown at (0 if unknown).
float window_refresh(SDL_Window* win) {
    if (const SDL_DisplayMode* fm = SDL_GetWindowFullscreenMode(win))
        if ((SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) && fm->refresh_rate > 0) return fm->refresh_rate;
    const SDL_DisplayMode* cur = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
    return cur ? cur->refresh_rate : 0.0f;
}

// Career player statistics (Brutal Deluxe, summed over all counted league games).
std::vector<sb2::career::PlayerTally> load_tallies() {
    std::ifstream in(g_mode_dir / "career_players.txt");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return sb2::career::parse_tallies(text);
}

// Enhanced: a save state (F5) also keeps the career files, so loading it (F8)
// brings league archive, ages, contracts and statistics back to the same moment.
const char* const kCareerFiles[] = {"career_players.txt", "career_seasons.txt", "career_squad.txt",
                                    "career_history.txt", "career_development.txt", "career_finance.txt"};

void snapshot_career(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    for (const char* f : kCareerFiles)
        if (std::filesystem::exists(g_mode_dir / f, ec)) std::filesystem::copy_file(g_mode_dir / f, dir / f, std::filesystem::copy_options::overwrite_existing, ec);
}

void restore_career(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return; // state from before this feature: leave the files alone
    for (const char* f : kCareerFiles) {
        if (std::filesystem::exists(dir / f, ec)) std::filesystem::copy_file(dir / f, g_mode_dir / f, std::filesystem::copy_options::overwrite_existing, ec);
        else std::filesystem::remove(g_mode_dir / f, ec);
    }
}

// Player history per season (Enhanced).
std::vector<sb2::career::SeasonRow> load_season_rows() {
    std::ifstream in(g_mode_dir / "career_seasons.txt");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return sb2::career::parse_season_rows(text);
}

// Squad ages (Enhanced player development).
std::vector<sb2::career::SquadMember> load_roster() {
    std::ifstream in(g_mode_dir / "career_squad.txt");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return sb2::career::parse_roster(text);
}

// Career report split into pages (one per blank-line separated section).
// --- Smoother picture (both modes, option) ---------------------------------------
// Scale2x (AdvMAME2x): every pixel becomes 2x2; a quarter takes the colour of two
// matching neighbours, so diagonal steps get rounded while flat areas and hard
// edges stay sharp. Used twice (320x200 -> 1280x800), then scaled softly.
void scale2x(const uint32_t* src, int w, int h, int src_pitch, uint32_t* dst, int dst_pitch) {
    for (int y = 0; y < h; ++y) {
        const uint32_t* row = src + y * src_pitch;
        const uint32_t* up = y > 0 ? row - src_pitch : row;
        const uint32_t* dn = y < h - 1 ? row + src_pitch : row;
        uint32_t* d0 = dst + (2 * y) * dst_pitch;
        uint32_t* d1 = d0 + dst_pitch;
        for (int x = 0; x < w; ++x) {
            const uint32_t e = row[x], b = up[x], hh = dn[x];
            const uint32_t d = x > 0 ? row[x - 1] : e, f = x < w - 1 ? row[x + 1] : e;
            if (b != hh && d != f) {
                d0[2 * x] = d == b ? d : e;
                d0[2 * x + 1] = b == f ? f : e;
                d1[2 * x] = d == hh ? d : e;
                d1[2 * x + 1] = hh == f ? f : e;
            } else {
                d0[2 * x] = d0[2 * x + 1] = d1[2 * x] = d1[2 * x + 1] = e;
            }
        }
    }
}

// The game's main menu (game select) waits for the joystick in main_menu's loop
// 0x8938..0x8995 (calling rand, draw_menu_arrows, the fade): the pc is there, or the
// loop is the return address on top of the stack, or behind an interrupt's SR.
bool is_main_menu(const amiga::Machine& m) {
    auto in_loop = [](uint32_t a) { a &= 0xffffff; return a >= 0x8938 && a < 0x8996; };
    auto rd32 = [&](uint32_t a) {
        a &= 0x7ffff;
        return uint32_t(m.ram[a]) << 24 | uint32_t(m.ram[a + 1]) << 16 | uint32_t(m.ram[a + 2]) << 8 | m.ram[a + 3];
    };
    return !sb2::is_match_display(m) &&
           (in_loop(m.cpu.pc) || in_loop(rd32(m.cpu.a[7])) || in_loop(rd32(m.cpu.a[7] + 2)));
}

// --- Menu help (both modes) ----------------------------------------------------
// The original manager, transfer and gym screens wait for the joystick in one
// routine (pc 0xaa00..0xab1f); the key under the cursor is current_keypad (0x3c80),
// one of the 12-byte key records of the three key tables (manager 0x3dac..,
// transfer 0x3e54.., gym 0x3efc..). The line-up (moving the frame over the heads)
// runs at 0xa600..0xa6ff, the gym's round value buttons at 0xa980..0xa9cf. The
// help is only read from there; nothing in the game is changed.
const char* menu_tip(const amiga::Machine& m) {
    auto rd32 = [&](uint32_t a) {
        a &= 0x7ffff;
        return uint32_t(m.ram[a]) << 24 | uint32_t(m.ram[a + 1]) << 16 | uint32_t(m.ram[a + 2]) << 8 | m.ram[a + 3];
    };
    const uint32_t pc = m.cpu.pc & 0xffffff;
    const bool de = std::string(sb2::tr("en", "de")) == "de";
    auto t = [de](const char* en, const char* g) { return de ? g : en; };
    if (pc >= 0xa600 && pc < 0xa700 && (rd32(m.cpu.a[7]) & 0xffffff) == 0xa584)
        return t("LINE-UP: joystick picks the place, fire confirms. Then choose a player with the arrows, "
                 "SUB swaps.",
                 "AUFSTELLUNG: Joystick waehlt den Platz, Feuer bestaetigt. Dann Spieler mit den Pfeilen "
                 "waehlen, SUB tauscht.");
    if (pc >= 0xa980 && pc < 0xa9d0)
        return t("VALUE BUTTONS: choose which value to train (name and price at the top). Fire again buys it.",
                 "WERTE-KNOEPFE: waehlen, welcher Wert trainiert wird (Name und Preis oben). Nochmal Feuer "
                 "kauft ihn.");
    if (pc < 0xaa00 || pc >= 0xab20) return nullptr;
    switch (rd32(0x3c80) & 0xffffff) {
    // Manager
    case 0x3dac: return t("TRA: transfer market - buy star players. Only works while players are offered "
                          "(offers come during the season).",
                          "TRA: Transfermarkt - Stars kaufen. Geht nur, wenn Spieler angeboten werden "
                          "(Angebote kommen im Lauf der Saison).");
    case 0x3db8: return t("SAV: save league or cup on the save disk. Possible only on some match days.",
                          "SAV: Liga bzw. Pokal auf der Speicherdiskette sichern. Geht nur an manchen Spieltagen.");
    case 0x3dc4: return t("ESC: leave the manager - on to the next match.",
                          "ESC: Manager verlassen - weiter zum naechsten Spiel.");
    case 0x3dd0:
    case 0x3e00: return t("ARROWS: browse all 12 players (values top left). Right of the arrows: into the line-up.",
                          "PFEILE: durch alle 12 Spieler blaettern (Werte oben links). Rechts daneben: in die "
                          "Aufstellung.");
    case 0x3ddc: return t("TAB: league table.", "TAB: Ligatabelle anzeigen.");
    case 0x3de8: return t("GYM: training room - raise values with credits from the bank.",
                          "GYM: Trainingsraum - Werte mit Geld von der Bank verbessern.");
    case 0x3df4: return t("FIX: next fixture, both teams compared.", "FIX: naechste Begegnung, beide Teams im Vergleich.");
    case 0x3e0c: return t("STA: statistics of the last match (only after a match).",
                          "STA: Statistik des letzten Spiels (erst nach einem Spiel).");
    case 0x3e18: return t("SUB: swaps the player shown top left with the framed place of the line-up.",
                          "SUB: tauscht den oben links gezeigten Spieler mit dem eingerahmten Platz der Aufstellung.");
    // Transfer market
    case 0x3e6c:
    case 0x3f14: return t("ESC: leave - on to the next match.", "ESC: verlassen - weiter zum naechsten Spiel.");
    case 0x3e78:
    case 0x3ea8: return t("ARROWS: browse the players on offer.", "PFEILE: durch die angebotenen Spieler blaettern.");
    case 0x3e9c:
    case 0x3f44: return t("FIX: next fixture.", "FIX: naechste Begegnung anzeigen.");
    case 0x3ec0: return t("BUY: buy the player shown; the price comes off the bank.",
                          "BUY: angezeigten Spieler kaufen, der Preis geht von der Bank ab.");
    // Gym
    case 0x3efc: return t("I: train one player. Pressed again (or the arrows): next player. Then a value button "
                          "on the right, then BUY.",
                          "I: einen Spieler trainieren. Nochmal I (oder Pfeile): naechster Spieler. Dann rechts "
                          "einen Werte-Knopf, dann BUY.");
    case 0x3f2c: return t("G: train one line (defence, midfield, attack). Pressed again (or the arrows): next line. "
                          "Then a value button on the right, then BUY.",
                          "G: eine Reihe trainieren (Abwehr, Mitte, Sturm). Nochmal G (oder Pfeile): naechste "
                          "Reihe. Dann rechts einen Werte-Knopf, dann BUY.");
    case 0x3f5c: return t("T: train the whole team - already chosen when the gym opens. Then a value button on the "
                          "right, then BUY.",
                          "T: die ganze Mannschaft trainieren - beim Betreten schon gewaehlt. Dann rechts einen "
                          "Werte-Knopf, dann BUY.");
    case 0x3f38: return t("ALL: buys at once one step on ALL values of the choice - expensive!",
                          "ALL: kauft sofort eine Stufe fuer ALLE Werte der Auswahl - teuer!");
    case 0x3f68: return t("BUY: buys the training shown at the top (value and price).",
                          "BUY: kauft das oben angezeigte Training (Wert und Preis).");
    case 0x3f20:
    case 0x3f50: return t("ARROWS: choose the player or line. Right of the keys: the value buttons.",
                          "PFEILE: Spieler bzw. Reihe waehlen. Rechts der Tasten: die Werte-Knoepfe.");
    default: return nullptr;
    }
}

// Team colours: in the match picture, the game's two team colours (palette entries
// $27C and $C53, the same in the status bar) are replaced - picture only, after each
// frame; the game and its memory stay untouched.
void apply_team_colors(amiga::Machine& m, uint32_t c1, uint32_t c2) {
    constexpr uint32_t kBlue = 0x2277cc, kRed = 0xcc5533;
    if (c1 == kBlue && c2 == kRed) return;
    for (int y = 0; y < amiga::kFbHeight; ++y) {
        auto& pal = m.line_palette[size_t(y)];
        bool any = false;
        for (auto& c : pal) {
            if (c == kBlue) { c = c1; any = true; }
            else if (c == kRed) { c = c2; any = true; }
        }
        if (!any) continue;
        uint32_t* row = m.framebuffer.data() + size_t(y) * amiga::kFbWidth;
        for (int x = 0; x < amiga::kFbWidth; ++x) {
            if (row[x] == kBlue) row[x] = c1;
            else if (row[x] == kRed) row[x] = c2;
        }
    }
}

// Fix for a display bug of the Amiga original (both modes): in the gym, pressing T
// while team training is already selected (the gym opens with it) skips the screen
// swap that I and G do (keypad_fn_gym_team, beq at 0xaecc). From then on everything
// is drawn into the hidden screen: the cursor vanishes and the picture freezes until
// another key swaps. Without the branch T redraws and swaps like I and G; nothing
// else changes. Kept applied every frame, since a loaded state carries the old code.
void fix_gym_team_key(std::vector<uint8_t>& ram) {
    constexpr uint32_t kAt = 0xaecc;
    if (ram[kAt] == 0x67 && ram[kAt + 1] == 0x00 && ram[kAt + 2] == 0x00 && ram[kAt + 3] == 0x3c) {
        ram[kAt] = 0x4e; ram[kAt + 1] = 0x71; ram[kAt + 2] = 0x4e; ram[kAt + 3] = 0x71; // nop, nop
    }
}

std::vector<std::vector<std::string>> career_sections(const std::vector<uint8_t>& ram, int tactic) {
    std::vector<std::vector<std::string>> out(1);
    const std::string r = sb2::career::report(ram, std::string(sb2::tr("en", "de")) == "de");
    size_t p = 0;
    while (p < r.size()) {
        size_t e = r.find('\n', p);
        if (e == std::string::npos) e = r.size();
        const std::string line = r.substr(p, e - p);
        if (line.empty()) { if (!out.back().empty()) out.emplace_back(); }
        else out.back().push_back(line);
        p = e + 1;
    }
    if (out.back().empty()) out.pop_back();
    {
        auto roster = load_roster();
        sb2::career::sync_roster(ram, roster);
        const bool de = std::string(sb2::tr("en", "de")) == "de";
        auto page = sb2::career::squad_page(ram, roster, de);
        page.push_back(std::string(sb2::tr("  Team tactic (F2): ", "  Taktik (F2): ")) +
                       sb2::career::tactic_name(sb2::career::Tactic(tactic), de));
        out.push_back(page);
    }
    out.push_back(sb2::career::tally_page(load_tallies(), std::string(sb2::tr("en", "de")) == "de"));
    out.push_back(sb2::career::history_page(ram, load_season_rows(), std::string(sb2::tr("en", "de")) == "de"));
    {
        // Finances: current wage bill and the latest bookings.
        std::vector<std::string> page{sb2::tr("Finances", "Finanzen")};
        page.push_back(std::string(sb2::tr("  Cash ", "  Kasse ")) + std::to_string(sb2::career::cash(ram, 0)) +
                       sb2::tr("   wages per league match ", "   Gehaelter pro Ligaspiel ") +
                       std::to_string(sb2::career::squad_wages(ram)) +
                       sb2::tr("  (1/25 of the squad value)", "  (1/25 des Kaderwerts)"));
        page.push_back(sb2::tr("  Prize money: division 1 1200 (1st) .. 360 (8th), division 2 600 .. 180",
                               "  Praemie: Division 1 1200 (Platz 1) .. 360 (Platz 8), Div. 2 600 .. 180"));
        std::vector<std::string> fin;
        std::ifstream in(g_mode_dir / "career_finance.txt");
        for (std::string l; std::getline(in, l);)
            if (!l.empty()) fin.push_back("  " + l);
        for (size_t i = fin.size() > 24 ? fin.size() - 24 : 0; i < fin.size(); ++i) page.push_back(fin[i]);
        out.push_back(page);
    }
    // Season archive (written by the season watcher).
    std::vector<std::string> hist;
    std::ifstream in(g_mode_dir / "career_history.txt");
    for (std::string l; std::getline(in, l);)
        if (!l.empty()) hist.push_back(l);
    std::vector<std::string> page{sb2::tr("Season archive", "Saisonarchiv")};
    if (hist.empty())
        page.push_back(sb2::tr("No completed season yet.", "Noch keine abgeschlossene Saison."));
    for (size_t i = hist.size() > 15 ? hist.size() - 15 : 0; i < hist.size(); ++i) {
        // Own result, then the champions on their own line (too long for one).
        const std::string& h = hist[i];
        size_t cut = h.find("champions:");
        if (cut == std::string::npos) cut = h.find("Meister:");
        if (cut == std::string::npos || h.size() <= 78) { page.push_back(h); continue; }
        std::string own = h.substr(0, cut);
        while (!own.empty() && own.back() == ' ') own.pop_back();
        page.push_back(own);
        page.push_back("            " + h.substr(cut));
    }
    out.push_back(page);
    return out;
}

// Career screen data (Enhanced) from the career files of `dir`.
sb2::CareerHub career_hub(const std::filesystem::path& dir) {
    sb2::CareerHub hub;
    const bool de = std::string(sb2::tr("en", "de")) == "de";
    auto lines = [&](const char* name) {
        std::vector<std::string> out;
        std::ifstream in(dir / name);
        for (std::string l; std::getline(in, l);)
            if (!l.empty()) out.push_back(l);
        return out;
    };
    const auto hist = lines("career_history.txt");
    const auto fin = lines("career_finance.txt");
    const auto squad = lines("career_squad.txt");
    const auto players = lines("career_players.txt");
    hub.fresh = hist.empty() && fin.empty() && squad.empty();
    if (hub.fresh) {
        hub.status.push_back(sb2::tr("No career yet - it starts with a new league in the game.",
                                     "Noch keine Karriere - sie beginnt mit einer neuen Liga im Spiel."));
        return hub;
    }
    hub.status.push_back(std::string(sb2::tr("Completed seasons: ", "Abgeschlossene Saisons: ")) +
                         std::to_string(hist.size()));
    for (size_t i = hist.size() > 3 ? hist.size() - 3 : 0; i < hist.size(); ++i) {
        std::string h = hist[i];
        size_t cut = h.find("Meister:");
        if (cut == std::string::npos) cut = h.find("champions:");
        if (cut != std::string::npos) {
            std::string own = h.substr(0, cut);
            while (!own.empty() && own.back() == ' ') own.pop_back();
            h = own;
        }
        hub.status.push_back("  " + h);
    }
    for (auto it = fin.rbegin(); it != fin.rend(); ++it) {
        size_t c = it->find("Kasse ");
        size_t skip = 6;
        if (c == std::string::npos) { c = it->find("cash "); skip = 5; }
        if (c != std::string::npos) {
            hub.status.push_back(std::string(sb2::tr("Cash after the last booking: ", "Kasse nach der letzten Buchung: ")) +
                                 it->substr(c + skip));
            break;
        }
    }
    // Squad: name;age;generation;contract  and career tallies name;games;goals;...
    std::map<std::string, std::pair<int, int>> tally;
    for (const auto& p : players) {
        std::stringstream ss(p);
        std::string name, games, goals;
        std::getline(ss, name, ';');
        std::getline(ss, games, ';');
        std::getline(ss, goals, ';');
        tally[name] = {std::atoi(games.c_str()), std::atoi(goals.c_str())};
    }
    for (const auto& q : squad) {
        std::stringstream ss(q);
        std::string name, age, gen, contract;
        std::getline(ss, name, ';');
        std::getline(ss, age, ';');
        std::getline(ss, gen, ';');
        std::getline(ss, contract, ';');
        char line[96];
        const auto t = tally.count(name) ? tally[name] : std::pair<int, int>{0, 0};
        std::snprintf(line, sizeof line, de ? "%-9.9s %2s J  Vertr %s %4d Sp %2d T" : "%-9.9s age %2s ctr %s %4d m %2d g",
                      name.c_str(), age.c_str(), contract.c_str(), t.first, t.second);
        hub.squad.push_back(line);
    }
    return hub;
}

// Log for diagnostics (the executable has no console): one per session, see diag.h.
void log_line(const std::string& s) { sb2::diag_log(s); }

} // namespace

namespace sb2 {
void frontend_pad_event(const SDL_Event& ev) {
    if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
        for (auto& p : pads)
            if (p.pad && p.id == ev.gdevice.which) return;
        for (auto& p : pads)
            if (!p.pad) { p.pad = SDL_OpenGamepad(ev.gdevice.which); p.id = ev.gdevice.which; break; }
    } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
        for (auto& p : pads)
            if (p.pad && p.id == ev.gdevice.which) { SDL_CloseGamepad(p.pad); p.pad = nullptr; }
    }
}
// The device the player used last: texts show gamepad buttons or keys to match.
static bool g_pad_active = false;
void frontend_note_input(const SDL_Event& ev) {
    switch (ev.type) {
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: g_pad_active = true; break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (ev.gaxis.value > 20000 || ev.gaxis.value < -20000) g_pad_active = true;
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_DOWN: g_pad_active = false; break;
    default: break;
    }
}
bool frontend_pad_active() {
    static const bool test_pad = SDL_getenv("SB2_TEST_PAD") != nullptr; // tests: gamepad texts without a pad
    return g_pad_active || test_pad;
}
std::string frontend_pad_label(SDL_GamepadButton b) {
    SDL_GamepadType type = SDL_GAMEPAD_TYPE_STANDARD;
    for (auto& p : pads)
        if (p.pad) { type = SDL_GetGamepadType(p.pad); break; }
    const bool ps = type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
    switch (b) {
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return ps ? "L1" : "LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return ps ? "R1" : "RB";
    case SDL_GAMEPAD_BUTTON_START: return ps ? "Options" : "Start";
    case SDL_GAMEPAD_BUTTON_BACK: return ps ? "Share" : "Back";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return sb2::tr("D-pad up", "Steuerkreuz hoch");
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return sb2::tr("D-pad down", "Steuerkreuz runter");
    default: break;
    }
    switch (SDL_GetGamepadButtonLabelForType(type, b)) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return sb2::tr("Cross", "Kreuz");
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return sb2::tr("Circle", "Kreis");
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return sb2::tr("Square", "Quadrat");
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return sb2::tr("Triangle", "Dreieck");
    default: break;
    }
    const char* n = SDL_GetGamepadStringForButton(b);
    return n ? n : "?";
}
std::string frontend_pad_label(const std::vector<SDL_GamepadButton>& list) {
    std::string out;
    for (SDL_GamepadButton b : list) out += (out.empty() ? "" : "/") + frontend_pad_label(b);
    return out.empty() ? "-" : out;
}

bool frontend_pad_confirm(const SDL_Event& ev) {
    return ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
           (ev.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH || ev.gbutton.button == SDL_GAMEPAD_BUTTON_START);
}
} // namespace sb2

int main(int argc, char** argv) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    namespace fs = std::filesystem;
    std::string disk_arg;
    bool windowed = false, hidden = false, mute = false, setup = false;
    int forced_mode = -1; // --classic / --enhanced
    sb2::BuildPaths paths;
    paths.exe_dir = fs::u8path(SDL_GetBasePath());
    // Everything stays in the game's own folder: the data folder next to speedball2.exe.
    paths.data_dir = paths.exe_dir / "data";

    const auto args = sb2::utf8_args(argc, argv); // UTF-8 also for umlaut paths (dropped ADFs)
    for (size_t k = 1; k < args.size(); ++k) {
        const std::string& a = args[k];
        if (a == "--window") windowed = true;
        else if (a == "--hidden") hidden = windowed = true; // for automated tests
        else if (a == "--mute") mute = true;
        else if (a == "--setup") setup = true;
        else if (a == "--classic") forced_mode = 0;
        else if (a == "--enhanced") forced_mode = 1;
        else if (a == "--data" && k + 1 < args.size()) { paths.data_dir = fs::u8path(args[++k]); }
        else disk_arg = a;
    }
    if (const char* dump = SDL_getenv("SB2_ARGS_DUMP")) { // diagnostics: arguments as received
        std::ofstream o(fs::u8path(dump), std::ios::binary);
        o << "argc=" << argc << " utf8=" << args.size() << "\n";
        for (int k = 0; k < argc; ++k) o << "argv[" << k << "]=" << argv[k] << "\n";
        for (size_t k = 0; k < args.size(); ++k) o << "args[" << k << "]=" << args[k] << "\n";
        o << "data_dir=" << paths.data_dir.u8string() << "\n";
    }
    std::error_code ec;
    fs::create_directories(paths.data_dir, ec);
    paths.data_dir = fs::absolute(paths.data_dir, ec);
    g_data_dir = paths.data_dir;
    sb2::diag_start(g_data_dir, hidden);
    uint32_t crash_test = 0; // SB2_TEST_CRASH=<frame>: crash on purpose (tests the crash report)
    if (const char* c = SDL_getenv("SB2_TEST_CRASH")) crash_test = uint32_t(std::strtoul(c, nullptr, 10));
    sb2::g_diag.phase = 1;
    auto apply_language = [](int language) {
        if (language == 1 || language == 2) { sb2::set_german(language == 1); return; }
        int n = 0;
        SDL_Locale** loc = SDL_GetPreferredLocales(&n);
        sb2::set_german(loc && n > 0 && loc[0]->language && SDL_strcmp(loc[0]->language, "de") == 0);
        SDL_free(loc);
    };
    apply_language(load_settings().language);

    // Window: the largest whole multiple of 320x200 that fits the usable desktop
    // (taskbar excluded), so small laptop screens get a fully visible window.
    int win_scale = 4;
    {
        SDL_Rect usable{};
        if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable) && usable.w > 0 && usable.h > 0) {
            const int fit = std::min((usable.w - 16) / kViewW, (usable.h - 48) / kViewH); // room for the title bar
            win_scale = std::clamp(fit, 1, 4);
        }
    }
    SDL_Window* win = SDL_CreateWindow("Speedball 2 - Brutally Enhanced", kViewW * win_scale, kViewH * win_scale,
                                       SDL_WINDOW_RESIZABLE | (hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_MAXIMIZED));
    if (const char* ts = SDL_getenv("SB2_TEST_WINDOW")) { // tests: window size "<w>x<h>"
        int tw = 0, th = 0;
        if (std::sscanf(ts, "%dx%d", &tw, &th) == 2 && tw > 0 && th > 0) SDL_SetWindowSize(win, tw, th);
    }
    SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr);
    {
        int ww = 0, wh = 0, pw = 0, ph = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        SDL_GetWindowSizeInPixels(win, &pw, &ph);
        log_line("window " + std::to_string(ww) + "x" + std::to_string(wh) + ", pixels " + std::to_string(pw) + "x" +
                 std::to_string(ph) + ", display scale " + std::to_string(SDL_GetWindowDisplayScale(win)) +
                 ", scale x" + std::to_string(win_scale));
    }

    // Disk + game module. A module is used only if it was built from this disk.
    static amiga::Machine m;
    sb2::GameData gd;
    sb2::GameModuleHandle mod;
    std::string note;
    for (;;) {
        const std::string disk_path = disk_arg.empty() ? paths.disk().u8string() : disk_arg;
        bool disk_ok = false;
        try {
            auto adf = sb2::Adf::load(disk_path);
            gd = sb2::build_game_data(adf);
            m.game_disk = adf.bytes();
            disk_ok = true;
        } catch (const std::exception& e) {
            if (!disk_arg.empty() || fs::exists(fs::u8path(disk_path), ec)) note = std::string("Cannot use ") + disk_path + ": " + e.what();
        }
        unload_game_module(mod);
        if (disk_ok) {
            const uint32_t crc = sb2::crc32(gd.memory.data(), gd.memory.size());
            for (const fs::path& cand : {paths.module(), paths.exe_dir / sb2::game_module_filename()}) {
                mod = sb2::load_game_module(cand.u8string());
                if (mod && mod.module->source_crc == crc) {
                    log_line("game module: " + cand.u8string());
                    break;
                }
                if (mod) log_line("game module " + cand.u8string() + " belongs to another disk");
                unload_game_module(mod);
            }
        }
        if (disk_ok && mod && !setup && forced_mode >= 0) break;
        const sb2::LauncherStart start = !disk_ok ? sb2::LauncherStart::NeedDisk
                                         : (!mod && !setup) ? sb2::LauncherStart::Build
                                                            : sb2::LauncherStart::Menu;
        Settings ls = load_settings();
        sb2::GameMode choice = ls.mode ? sb2::GameMode::Enhanced : sb2::GameMode::Classic;
        // Enhanced options (index 0 = endless league, which the career features build on).
        std::vector<sb2::LauncherOption> opts = {
            {"Endless league", "Endlos-Liga",
             "The league goes on season after season with promotion and relegation (off: the original league).",
             "Die Liga läuft Saison für Saison weiter, mit Auf- und Abstieg (aus: die Original-Liga).",
             ls.endless_league},
            {"Cup every season", "Pokal jede Saison",
             "After every season the 16 league teams play the knockout cup.",
             "Nach jeder Saison spielen die 16 Ligateams den K.-o.-Pokal.", ls.career_cup, 0},
            {"Growing league", "Mitwachsende Liga",
             "The computer teams get a little stronger every new season.",
             "Die Computerteams werden jede neue Saison etwas stärker.", ls.season_evolution, 0},
            {"Player development", "Spielerentwicklung",
             "Your players age: youngsters improve, veterans decline and retire; youth players take over.",
             "Deine Spieler altern: Junge werden besser, Routiniers schwächer und hören auf; Nachwuchs rückt nach.",
             ls.player_development, 0},
            {"Budget", "Budget",
             "Wages after every league match, prize money by final placing at season end.",
             "Gehälter nach jedem Ligaspiel, Prämie nach Endplatz am Saisonende.", ls.budget},
            {"Contracts", "Verträge",
             "Contracts run out; renewing costs a signing fee, otherwise the player leaves.",
             "Verträge laufen aus; Verlängern kostet Handgeld, sonst geht der Spieler.", ls.contracts, 4, 0},
            {"Market renewal", "Markt-Erneuerung",
             "Bought players leave the market for good in the original. Here the player you let go returns "
             "to the market at season end, so it never runs dry.",
             "Gekaufte Spieler verlassen im Original den Markt für immer. Hier kehrt der abgegebene Spieler "
             "am Saisonende auf den Markt zurück, so wird er nie leer.",
             ls.market_renewal, 0},
        };
        int skip_intro = ls.skip_intro, smooth = ls.smooth, camera = ls.camera, speed = ls.speed,
            team_colors = ls.team_colors ? ls.team_own + 1 : 0, armor_parts = ls.armor_parts, stereo = ls.stereo, difficulty = ls.difficulty,
            language = ls.language;
        std::vector<sb2::LauncherOption> no_opts; // v1.0: no Enhanced options shown
        sb2::g_diag.phase = 1;
        const auto launcher_result =
            sb2::run_launcher(win, ren, paths, start, fs::u8path(disk_path), note, choice,
                              kCareerAvailable ? opts : no_opts, skip_intro, smooth, camera, speed, team_colors, armor_parts, stereo, difficulty, language,
                              true);
        apply_language(language);
        {
            Settings ns = load_settings();
            ns.language = language;
            ns.skip_intro = skip_intro;
            ns.smooth = smooth;
            ns.camera = camera;
            ns.speed = speed;
            ns.team_colors = team_colors ? 1 : 0;
            if (team_colors) ns.team_own = team_colors - 1;
            ns.armor_parts = armor_parts;
            ns.stereo = stereo;
            ns.difficulty = difficulty;
            ns.endless_league = opts[0].value;
            ns.career_cup = opts[1].value;
            ns.season_evolution = opts[2].value;
            ns.player_development = opts[3].value;
            ns.budget = opts[4].value;
            ns.contracts = opts[5].value;
            ns.market_renewal = opts[6].value;
            save_settings(ns);
        }
        if (launcher_result == sb2::LauncherOutcome::Quit) {
            SDL_DestroyRenderer(ren);
            SDL_DestroyWindow(win);
            SDL_Quit();
            return 0;
        }
        if (choice == sb2::GameMode::Enhanced && kCareerAvailable) {
            // Career screen between the launcher and the game.
            Settings hs = load_settings();
            const auto hub_result = sb2::run_career_hub(win, ren, career_hub(paths.data_dir / "enhanced"), hs.tactic);
            Settings ns = load_settings();
            ns.tactic = hs.tactic;
            ns.mode = 1;
            save_settings(ns);
            if (hub_result == sb2::LauncherOutcome::Quit) {
                SDL_DestroyRenderer(ren);
                SDL_DestroyWindow(win);
                SDL_Quit();
                return 0;
            }
            if (hub_result == sb2::LauncherOutcome::Back) {
                setup = true;
                continue;
            }
        }
        setup = false;
        forced_mode = choice == sb2::GameMode::Enhanced ? 1 : 0;
        disk_arg.clear();
        note.clear();
        // Played without a native build (no compiler): run in the interpreter.
        const std::string disk2 = paths.disk().u8string();
        try {
            auto adf = sb2::Adf::load(disk2);
            gd = sb2::build_game_data(adf);
            m.game_disk = adf.bytes();
        } catch (const std::exception&) {
            continue;
        }
        const uint32_t crc = sb2::crc32(gd.memory.data(), gd.memory.size());
        mod = sb2::load_game_module(paths.module().u8string());
        if (mod && mod.module->source_crc != crc) unload_game_module(mod);
        break;
    }
    log_line(mod ? "running native code" : "running in compatibility mode (interpreter)");
    g_enhanced = forced_mode == 1;
    g_career = g_enhanced && kCareerAvailable;
    sb2::g_diag.mode = g_enhanced ? 1 : 0;
    sb2::g_diag.phase = 3;
    g_mode_dir = g_enhanced ? g_data_dir / "enhanced" : g_data_dir;
    fs::create_directories(g_mode_dir, ec);
    {
        Settings s = load_settings();
        s.mode = g_enhanced ? 1 : 0;
        save_settings(s);
    }
    log_line(g_enhanced ? "mode: Enhanced" : "mode: Classic");
    SDL_SetWindowTitle(win, g_enhanced ? "Speedball 2 - Brutally Enhanced (Enhanced)" : "Speedball 2 - Brutally Enhanced (Classic)");
    load_save_disk(m); // per mode: Classic and Enhanced never share league saves
    sb2::Runtime rt(m, mod ? mod.module->blocks : nullptr, mod ? mod.module->block_count : 0);
    const uint32_t game_id = sb2::crc32(gd.memory.data(), gd.memory.size()); // ties save states to the game
    const bool endless_league = g_career && load_settings().endless_league != 0;
    const bool season_evolution = endless_league && load_settings().season_evolution != 0;
    const bool player_development = endless_league && load_settings().player_development != 0;
    const bool budget = g_career && load_settings().budget != 0;
    const bool contracts = budget && endless_league && load_settings().contracts != 0;
    sb2::career::CareerOptions career_opt;
    career_opt.development = player_development;
    career_opt.budget = budget;
    career_opt.contracts = contracts;
    career_opt.evolution = season_evolution;
    career_opt.market = endless_league && load_settings().market_renewal != 0;
    career_opt.german = std::string(sb2::tr("en", "de")) == "de";
    if (endless_league) {
        // Phase A2: the patched routine runs in the interpreter (its native block no longer matches).
        const bool endless_ok = sb2::career::apply_endless_league(gd.memory);
        log_line(endless_ok ? "endless league: on" : "endless league: unexpected code, left off");
        if (endless_ok && load_settings().career_cup)
            log_line(sb2::career::apply_career_cup(gd.memory) ? "career cup: on" : "career cup: unexpected memory, left off");
    }
    rt.reset(gd.memory, gd.checksum);
    sb2::career::SeasonWatcher season_watcher;
    sb2::career::MatchWatcher match_watcher;

    // Career info overlay state: 0 = closed, else page number.
    int info_page = 0;
    // Save disk (league/cup): Enhanced keeps a career snapshot per save and restores it on load.
    uint32_t seen_saves[2] = {m.league_saves, m.cup_saves}, seen_loads[2] = {m.league_loads, m.cup_loads};
    bool swallow_fire = false; // fire closed the info page: ignore it until released
    bool help_open = false;    // the info overlay shows the key overview (F1)
    bool report_open = false;  // the info overlay shows the match report (both modes)
    sb2::career::MatchReport match_report;
    // The report screen in the game's look needs the game's fonts (taken from a menu);
    // without them the text overlay is shown.
    sb2::GameFonts game_fonts;
    bool native_report = false;
    SDL_Texture* report_tex = nullptr;
    std::vector<uint32_t> report_px(size_t(kViewW) * kViewH);
    auto report_sections = [&]() -> std::vector<std::vector<std::string>> {
        native_report = game_fonts.ok() && !match_report.final_report().team[0].empty();
        if (!native_report) log_line(std::string("report screen: text overlay (") + (game_fonts.ok() ? "no data" : "no fonts") + ")");
        if (!native_report) return match_report.pages();
        return std::vector<std::vector<std::string>>(size_t(sb2::report_screen_pages(match_report.final_report())));
    };
    // Goal clips: the last 8 s of picture; saved 2 s after a goal (or Shift+F12).
    sb2::HighlightRecorder highlights(8);
    int goals_known[2] = {0, 0};
    uint32_t clip_at = 0; // frame at which the pending goal clip is written, 0 = none
    // Goal replay (both modes): the game is deterministic, so the scene is played again
    // from a saved state with the recorded inputs - first at normal speed with the 1.5x
    // camera, then in slow motion with the original camera - and afterwards the exact
    // state from before the replay is loaded: the match goes on untouched.
    struct InputRec { uint32_t frame; bool b[2][5]; std::deque<uint8_t> keys; uint32_t hash = 0; };
    // Checksum of the game's variables (first 64 KB) after a frame: the replay must match it.
    auto ram_hash = [&] {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < 0x10000; i += 4) {
            uint32_t v;
            std::memcpy(&v, m.ram.data() + i, 4);
            h = (h ^ v) * 16777619u;
        }
        return h;
    };
    uint32_t game_replay_last = 0; // last frame the game showed its own action replay
    // The original shows its own action replay after a goal (run_replay). Then ours is
    // pass one only (1.5x, normal speed), inserted where the game's replay begins, and the
    // game's replay itself follows in slow motion. Without it ours does both passes.
    uint32_t replay_floor = 0, replay_to_live = 0;
    int last_ball_y = 0x100;
    bool replay_single = false, replay_user_skip = false;
    bool slow_game_replay = false, slow_fire_free = false;
    // The goal sounds (air horn, speech) start with the game's replay. Its slow motion runs
    // only half the frames, so its sound is worked out beforehand at normal speed and played
    // over the slow motion in real time; then the live sound goes on where it ends.
    std::vector<int16_t> goal_frame_audio; // the sound of the frame where the game's replay began
    std::deque<int16_t> slow_audio;
    double slow_audio_per_frame = 0, slow_audio_due = 0;
    int slow_feed_frames = 0;
    int slow_acc = 0;
    uint32_t slow_frames = 0;
    uint32_t replay_diverged = 0; // first frame where the replay left the original, 0 = in step
    struct ReplayPoint { uint32_t frame; std::vector<uint8_t> state; };
    std::deque<InputRec> input_log;
    std::deque<ReplayPoint> replay_points;
    int replay_phase = 0;          // 0 none, 1 normal speed, 2 slow motion
    uint32_t replay_at = 0, replay_goal = 0, replay_to = 0;
    size_t replay_point = 0;
    std::vector<uint8_t> replay_resume;
    std::deque<uint8_t> replay_keys;
    int replay_slow = 0;
    bool replay_fire_free = false, replay_skip = false;
    std::string replay_team;
    std::string clip_team;
    auto save_clip = [&](const std::string& what) -> std::string {
        char stamp[32] = "clip";
        const std::time_t now = std::time(nullptr);
        if (const std::tm* lt = std::localtime(&now)) std::strftime(stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S", lt);
        std::string name = std::string(stamp) + "_";
        for (char ch : what) name += (std::isalnum(static_cast<unsigned char>(ch)) ? ch : '_');
        const fs::path path = g_data_dir / "highlights" / (name + ".gif");
        if (!highlights.save(path)) return std::string();
        log_line("highlight: " + path.filename().u8string());
        return "highlights/" + path.filename().u8string();
    };
    match_report.german = std::string(sb2::tr("en", "de")) == "de";
    bool minimized = false;
    bool pace_restart = false; // measurement window starts afresh
    std::vector<std::vector<std::string>> info_sections;

    // Short on-screen messages (F5/F8/F9/F10).
    std::string osd_text;
    Uint64 osd_until = 0;
    const char* tip = nullptr; // menu help line (both modes)
    int tip_miss = 0;          // frames without a recognised menu (short gaps keep the line)
    auto show_osd = [&](const std::string& s) { osd_text = s; osd_until = SDL_GetTicks() + 1800; };

    SDL_SetRenderVSync(ren, 0);
    SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, kViewW, kViewH);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    // Smoother picture: 4x picture after two Scale2x passes, scaled softly.
    SDL_Texture* tex4 = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, kViewW * 4, kViewH * 4);
    if (tex4) SDL_SetTextureScaleMode(tex4, SDL_SCALEMODE_LINEAR);
    std::vector<uint32_t> view2(size_t(kViewW * 2 * kViewH * 2));
    // Wide match camera: the game draws a larger part of the pitch (see wideview.h).
    sb2::WideView wide;
    bool wide_valid = false;
    bool wide_replay = false; // a replay is running: original view
    std::vector<uint32_t> wide_rgb, wide2;
    SDL_Texture* wide_tex = nullptr;  // composed picture, original pixels
    SDL_Texture* wide_tex2 = nullptr; // same after Scale2x (smoother picture)
    int wide_tex_w = 0, wide_tex_h = 0;
    rt.watch_pc[0] = sb2::kDrawGame;
    rt.watch_pc[1] = sb2::kReplayFrame;
    // Player sprites as the game draws them (sprite_fn_32x32_masked: D0 frame, D1/D2
    // screen position, A0 destination buffer, A5 sprite object) - for the armour colours.
    // The players of the last drawing passes, each with its camera origin; the wide view
    // (the game drawing on a saved copy) records apart.
    struct BufferDraws { uint32_t buf = 0; int xo = 0, yo = 0; std::vector<sb2::ArmorDraw> d; };
    std::vector<BufferDraws> buffer_draws;
    std::vector<sb2::ArmorDraw> wide_draws;
    bool recording_wide = false;
    uint32_t last_draw_buf = 0, pass_seen = 0, last_draw_frame = 0; // players already in the current pass
    bool last_draw_replay = false;
    sb2::ArmorPainter armor;
    rt.hook_pc[0] = 0x012662; // sprite_fn_32x32_masked: armour colours
    // Enhanced difficulty: right after populate_opposition_player_stats has filled the
    // computer team's 12 stat records from the team data (league/cup match 0x9302,
    // knockout 0xa178), their 8 attributes (record +3..+10, values about 100-255) are
    // scaled. The team data itself, and with it every save, stays untouched.
    rt.hook_pc[1] = 0x009302;
    rt.hook_pc[2] = 0x00a178;
    int difficulty = 0; // set from the settings below (Enhanced only)
    auto scale_opponents = [&] {
        if (!g_enhanced || difficulty == 0) return;
        const double f = 1.0 + 0.1 * difficulty;
        for (int i = 0; i < 12; ++i) {
            const uint32_t t = 0x597e + 4 * uint32_t(i); // player_2_player_stats_table
            const uint32_t rec = (uint32_t(m.ram[t]) << 24 | uint32_t(m.ram[t + 1]) << 16 | uint32_t(m.ram[t + 2]) << 8 |
                                  m.ram[t + 3]) & 0x7ffff;
            for (uint32_t k = 3; k <= 10; ++k) {
                const int v = m.ram[(rec + k) & 0x7ffff];
                const int nv = int(std::lround(v * f));
                m.ram[(rec + k) & 0x7ffff] = uint8_t(std::clamp(nv, std::min(v, 100), 255));
            }
        }
        log_line("difficulty: opponents " + std::string(difficulty > 0 ? "+" : "") + std::to_string(10 * difficulty) +
                 " %");
    };
    rt.on_hook = [&](uint32_t pc) {
        if (pc == 0x009302 || pc == 0x00a178) { scale_opponents(); return; }
        const uint32_t obj = m.cpu.a[5];
        if (obj < 0x631e || obj >= 0x631e + 18 * 0x72 || (obj - 0x631e) % 0x72) return; // the 18 players
        auto w16 = [&](uint32_t a) { return int(m.ram[a] << 8 | m.ram[a + 1]); };
        const int xo = w16(0x18e), yo = w16(0x190);
        // D1 counts from the 16-pixel aligned origin, D2 from the origin.
        const sb2::ArmorDraw d{(xo & ~15) + int(int16_t(m.cpu.d[1])), yo + int(int16_t(m.cpu.d[2])),
                               int(m.cpu.d[0] & 0xffff), (m.ram[obj + 0x22] & 8) != 0};
        if (recording_wide) {
            if (wide_draws.size() < 512) wide_draws.push_back(d);
            return;
        }
        const uint32_t buf = m.cpu.a[0];
        // Each player is drawn once per pass: one drawn again starts the next pass. The
        // game's action replay (the call from replay_frame, returning to 0x123c8) draws all
        // players through the first object of each team: there a pass is one frame. Its
        // other call (returning to 0x123b6) borrows that object for the 5-bit launcher,
        // bumper and zapper sprites - not players.
        const uint32_t ret = uint32_t(m.ram[m.cpu.a[7] & 0x7ffff]) << 24 | uint32_t(m.ram[(m.cpu.a[7] + 1) & 0x7ffff]) << 16 |
                             uint32_t(m.ram[(m.cpu.a[7] + 2) & 0x7ffff]) << 8 | m.ram[(m.cpu.a[7] + 3) & 0x7ffff];
        if ((ret & 0xffffff) == 0x123b6) return;
        const bool replay_draw = (ret & 0xffffff) == 0x123c8;
        const uint32_t bit = 1u << ((obj - 0x631e) / 0x72);
        const bool new_pass = replay_draw ? (!last_draw_replay || m.frame != last_draw_frame)
                                          : (last_draw_replay || (pass_seen & bit));
        last_draw_replay = replay_draw;
        last_draw_frame = m.frame;
        if (buffer_draws.empty() || buf != last_draw_buf || new_pass) {
            if (buffer_draws.size() >= 6) buffer_draws.erase(buffer_draws.begin());
            buffer_draws.push_back({buf, xo, yo, {}});
            last_draw_buf = buf;
            pass_seen = 0;
        }
        pass_seen |= bit;
        if (buffer_draws.back().d.size() < 64) buffer_draws.back().d.push_back(d);
    };
    SDL_SetRenderLogicalPresentation(ren, kViewW, kViewH, SDL_LOGICAL_PRESENTATION_LETTERBOX);

    SDL_AudioSpec spec{SDL_AUDIO_S16, 2, amiga::kAudioRate};
    SDL_AudioStream* audio = mute ? nullptr : SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (audio) SDL_ResumeAudioStreamDevice(audio);

    bool kb_up[2] = {}, kb_down[2] = {}, kb_left[2] = {}, kb_right[2] = {}, kb_fire[2] = {};
    std::vector<bool> key_sent(SDL_SCANCODE_COUNT, false); // press forwarded to the Amiga keyboard
    // Rewind (both modes, like an emulator's rewind - the game itself is not changed):
    // every kRewindEvery frames the whole machine goes into a ring buffer; holding
    // Backspace / pad_rewind walks back through it, releasing plays on from there.
    constexpr uint32_t kRewindEvery = 10; // 5 points per second
    std::deque<std::vector<uint8_t>> rewind_ring;
    bool rewind_key = false, rewind_pad = false, rewinding = false;
    int rewind_tick = 0;
    size_t rewind_pos = 0;    // index in rewind_ring of the point shown
    uint32_t rewind_from = 0; // frame when rewinding started (for the message)

    const double frame_seconds = double(amiga::kCyclesPerFrame) / amiga::kCpuHz; // ~1/49.92 s
    const double freq = double(SDL_GetPerformanceFrequency());
    double next = double(SDL_GetPerformanceCounter()) / freq;
    Settings settings = load_settings();
    difficulty = g_enhanced ? settings.difficulty : 0;
    // Colours of player 1's and player 2's team.
    auto team_rgb = [&]() -> std::pair<uint32_t, uint32_t> {
        const int own = settings.team_own;
        const uint32_t opp_key = uint32_t(m.ram[0x1c6]) << 24 | uint32_t(m.ram[0x1c7]) << 16 |
                                 uint32_t(m.ram[0x1c8]) << 8 | m.ram[0x1c9]; // team 2
        int opp;
        if (!(m.ram[0x172] & 2)) // misc_flags bit 1 clear: player 2 is a human
            opp = sb2::team_colors_similar(settings.team_p2, own) ? sb2::team_color_for_opponent(own, 0)
                                                                   : settings.team_p2;
        else if (settings.team_opp >= 0 && !sb2::team_colors_similar(settings.team_opp, own))
            opp = settings.team_opp;
        else
            opp = sb2::team_color_for_opponent(own, opp_key);
        return {sb2::kTeamColors[own].rgb, sb2::kTeamColors[opp].rgb};
    };
    auto paint_teams = [&] {
        if (!settings.team_colors || !sb2::is_match_display(m)) return;
        const auto tc = team_rgb();
        apply_team_colors(m, tc.first, tc.second);
        if (!settings.armor_parts || !armor.prepare(m.ram)) return;
        // The picture shows one of the last drawing passes (which one depends on the
        // buffer swap): take the pass whose players the picture shows best.
        const auto pal = [&](int y) { return m.line_palette[size_t(y)].data(); };
        const BufferDraws* best = nullptr;
        int best_n = 0;
        for (const auto& b : buffer_draws) {
            const int n = armor.match(m.framebuffer.data(), amiga::kFbWidth, amiga::kFbWidth, kViewY + 184,
                                      b.xo - kViewX, b.yo - kViewY, pal, b.d);
            if (n > best_n) { best_n = n; best = &b; }
        }
        // Also the other passes into the same buffer at the same origin (the action replay
        // spreads one picture over several frames); only untouched sprite pixels change.
        if (best)
            for (const auto& b : buffer_draws)
                if (&b == best || (b.buf == best->buf && b.xo == best->xo && b.yo == best->yo))
                    armor.paint(m.framebuffer.data(), amiga::kFbWidth, amiga::kFbWidth, kViewY + 184, b.xo - kViewX,
                                b.yo - kViewY, pal, b.d, settings.armor_parts, tc.first, tc.second);
    };
    // F2 / gamepad X (Enhanced): next team tactic.
    auto next_tactic = [&]() {
        settings.tactic = (settings.tactic + 1) % sb2::career::kTactics;
        save_settings(settings);
        show_osd(std::string(sb2::tr("Tactic: ", "Taktik: ")) +
                 sb2::career::tactic_name(sb2::career::Tactic(settings.tactic), std::string(sb2::tr("en", "de")) == "de"));
    };
    // F1: key overview, built from the current settings (both modes).
    auto help_lines = [&]() {
        auto keys = [&](int p, int a) {
            std::string r;
            for (SDL_Scancode k : settings.keys[p][a]) r += (r.empty() ? "" : "/") + std::string(SDL_GetScancodeName(k));
            return r.empty() ? std::string("-") : r;
        };
        auto player = [&](int p) {
            return std::string(sb2::tr("Player ", "Spieler ")) + std::to_string(p + 1) + ":  " + keys(p, 0) + " " +
                   keys(p, 1) + " " + keys(p, 2) + " " + keys(p, 3) + "   " + sb2::tr("fire: ", "Feuer: ") + keys(p, 4);
        };
        auto pad = [](const std::vector<SDL_GamepadButton>& b) { // "a|b" -> "A/B"
            std::string t = pad_buttons_text(b);
            bool start = true;
            for (char& ch : t) {
                if (ch == '|') { ch = '/'; start = true; continue; }
                if (start && ch >= 'a' && ch <= 'z') ch = char(ch - 32);
                start = false;
            }
            return t;
        };
        std::vector<std::string> l;
        l.push_back(sb2::tr("Keys", "Tastenbelegung"));
        l.push_back(player(0));
        l.push_back(player(1));
        l.push_back(std::string(sb2::tr("Gamepad:   stick/d-pad, fire ", "Gamepad:   Stick/Steuerkreuz, Feuer ")) +
                    pad(settings.pad_fire) + ", " + sb2::tr("pause ", "Pause ") +
                    pad(settings.pad_pause) + ", Esc " + pad(settings.pad_escape) +
                    (g_career ? std::string(", Info ") + pad(settings.pad_info) + sb2::tr(", tactic ", ", Taktik ") +
                                      pad(settings.pad_tactic)
                                : std::string()));
        l.push_back("");
        l.push_back(sb2::tr("In a match: P pauses, then Esc ends the match.",
                            "Im Match: P pausiert, danach beendet Esc das Match."));
        l.push_back("");
        l.push_back(sb2::tr("F1          this overview", "F1          diese Uebersicht"));
        l.push_back(std::string(sb2::tr("F2          game speed 80-120 % (now ", "F2          Spieltempo 80-120 % (jetzt ")) +
                    std::to_string(settings.speed) + " %)");
        l.push_back(std::string(sb2::tr("F3          menu help in manager, transfer and gym (now ",
                                        "F3          Menue-Hilfe in Manager, Transfer und Gym (jetzt ")) +
                    (settings.menu_tips ? sb2::tr("on)", "an)") : sb2::tr("off)", "aus)")));
        l.push_back(sb2::tr("Shift+F4    team colours (only the picture; launcher key F)",
                            "Umschalt+F4 Teamfarben (nur das Bild; Launcher-Taste F)"));
        l.push_back(sb2::tr("Ctrl+F4     armour parts in the team colour (launcher key R)",
                            "Strg+F4     Ruestungsteile in Teamfarbe (Launcher-Taste R)"));
        l.push_back(std::string(sb2::tr("F4          picture: original / sharp / smoothed (now ",
                                        "F4          Bild: Original / scharf / geglaettet (jetzt ")) +
                    (settings.smooth == 1   ? sb2::tr("smoothed)", "geglaettet)")
                     : settings.smooth == 2 ? sb2::tr("sharp)", "scharf)")
                                            : sb2::tr("original)", "Original)")));
        l.push_back(std::string(sb2::tr("F5 / F8     save / load state   F6  save slot (now ",
                                        "F5 / F8     Spielstand sichern / laden   F6  Speicherplatz (jetzt ")) +
                    std::to_string(settings.state_slot) + ")");
        l.push_back(sb2::tr("F7          scanlines   F9  sound filter   F10  picture scaling",
                            "F7          Scanlines   F9  Klangfilter   F10  Bildskalierung"));
        l.push_back(sb2::tr("F11, Alt+Enter   full screen", "F11, Alt+Enter   Vollbild"));
        l.push_back(sb2::tr("Esc in the main menu, Ctrl+Q (twice), Alt+F4   quit to Windows",
                            "Esc im Hauptmenue, Strg+Q (zweimal), Alt+F4   Spiel beenden"));
        l.push_back(sb2::tr("Shift+F12   save the last 8 s as GIF in the highlights folder",
                            "Shift+F12   letzte 8 s als GIF im Ordner highlights sichern"));
        l.push_back(sb2::tr("Replay      after a goal: 1.5x, then slow motion - fire skips (replay= in settings.ini)",
                            "Replay      nach einem Tor: 1,5x, dann Zeitlupe - Feuer ueberspringt (replay=)"));
        l.push_back(sb2::tr("Tab         last match report (opens by itself after the final whistle)",
                            "Tab         letzter Spielbericht (oeffnet sich nach dem Abpfiff selbst)"));
        if (settings.rewind > 0)
            l.push_back(std::string(sb2::tr("Backspace   hold to rewind (up to ", "Ruecktaste gedrueckt halten: zurueckspulen (bis ")) +
                        std::to_string(settings.rewind) + " s, Pad " + pad(settings.pad_rewind) + ")");
        {
            static const char* const kCam[6][2] = {{"original", "Original"}, {"further out 1.5x", "weiter raus 1,5x"},
                                                   {"far out 2x", "ganz weit raus 2x"}, {"16:9", "16:9"},
                                                   {"16:9 further out 1.5x", "16:9 weiter raus 1,5x"},
                                                   {"16:9 far out 2x", "16:9 ganz weit raus 2x"}};
            l.push_back(std::string(sb2::tr("F12         match camera (now ", "F12         Match-Kamera (jetzt ")) +
                        sb2::tr(kCam[settings.camera][0], kCam[settings.camera][1]) + ")");
        }
        if (g_career) {
            l.push_back(sb2::tr("Tab         career info (tables, squad, market, archive)",
                                "Tab         Karriere-Info (Tabellen, Kader, Markt, Archiv)"));
            l.push_back(std::string(sb2::tr("Shift+F2    team tactic (now: ", "Shift+F2    Taktik (jetzt: ")) +
                        sb2::career::tactic_name(sb2::career::Tactic(settings.tactic), (std::string(sb2::tr("en", "de")) == "de")) + ")");
        }
        l.push_back("");
        l.push_back(sb2::tr("Change keys in settings.ini in the data folder:",
                            "Tasten aendern: settings.ini im Datenordner:"));
        std::string dir = paths.data_dir.u8string();
        if (dir.size() > 74) dir = "..." + dir.substr(dir.size() - 71);
        l.push_back(dir);
        return l;
    };
    if (!fs::exists(g_data_dir / "settings.ini", ec)) save_settings(settings); // so players can find and edit it
    bool running = true, fullscreen = !windowed && settings.fullscreen;
    int scale_mode = settings.scale;
    int logical_w = kViewW; // 356 while a 16:9 match picture is shown
    m.audio_filter = settings.filter;
    m.stereo_width = settings.stereo;
    SDL_SetRenderLogicalPresentation(ren, kViewW, kViewH, kScaleModes[scale_mode]);
    apply_fullscreen(win, fullscreen, settings.fullscreen_50hz != 0);
    SDL_SetRenderVSync(ren, settings.vsync ? 1 : 0);
    // Pacing: "locked" = one Amiga frame per display refresh (50 Hz displays);
    // otherwise frames are emulated on a 49.92 Hz clock and shown at the next refresh.
    bool locked = false;
    int lock_div = 1;       // refreshes per Amiga frame when locked (100 Hz = 2)
    uint64_t presents = 0;
    double acc = 0, last_time = next;
    double frame_dt = frame_seconds; // real time per Amiga frame at the chosen game speed
    auto update_pacing = [&] {
        const float hz = window_refresh(win);
        frame_dt = frame_seconds * 100.0 / settings.speed;
        lock_div = pal_multiple(hz);
        locked = settings.vsync && lock_div > 0 && settings.speed == 100;
        if (!locked) lock_div = 1;
        // The sound runs with the game: faster and higher, or slower and lower.
        if (audio)
            SDL_SetAudioStreamFrequencyRatio(audio, locked ? float(hz / lock_div * frame_seconds)
                                                           : float(settings.speed / 100.0));
        log_line("display " + std::to_string(hz) + " Hz, " +
                 (locked ? "locked to refresh, 1 frame per " + std::to_string(lock_div) + " refresh(es)" : settings.vsync ? "vsync, 49.92 Hz clock" : "no vsync, 49.92 Hz clock") +
                 ", game speed " + std::to_string(settings.speed) + " %");
    };
    update_pacing();
    if (fullscreen) SDL_HideCursor();
    else SDL_ShowCursor();

    // Automated tests: SB2_TEST_KEYS="<frame>:<key name>,..." injects key presses
    // (SDL key names, e.g. 300:F5); SB2_TEST_SHOT=<prefix> saves a BMP after each.
    struct TestKey { uint32_t frame; SDL_Scancode sc; SDL_Keymod mod; }; // "Ctrl+Q", "Alt+F4": with that modifier
    std::vector<TestKey> test_keys;
    if (const char* tk = SDL_getenv("SB2_TEST_KEYS")) {
        std::string s = tk;
        size_t p = 0;
        while (p < s.size()) {
            size_t e = s.find(',', p);
            if (e == std::string::npos) e = s.size();
            const std::string item = s.substr(p, e - p);
            const size_t colon = item.find(':');
            if (colon != std::string::npos) {
                std::string name = item.substr(colon + 1);
                SDL_Keymod kmod = SDL_KMOD_NONE;
                if (name.rfind("Ctrl+", 0) == 0) { kmod = SDL_KMOD_LCTRL; name = name.substr(5); }
                else if (name.rfind("Alt+", 0) == 0) { kmod = SDL_KMOD_LALT; name = name.substr(4); }
                SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
                if (sc != SDL_SCANCODE_UNKNOWN) test_keys.push_back({uint32_t(std::atoi(item.c_str())), sc, kmod});
            }
            p = e + 1;
        }
    }
    const char* test_shot = SDL_getenv("SB2_TEST_SHOT");
    std::ofstream test_pcm; // SB2_TEST_PCM=<file>: the sound output (also with --mute)
    std::ofstream test_pcm_map;
    if (const char* tp = SDL_getenv("SB2_TEST_PCM")) {
        test_pcm.open(fs::u8path(tp), std::ios::binary);
        test_pcm_map.open(fs::u8path(std::string(tp) + ".txt"));
    }
    uint32_t shot_at = 0, test_tick = 0; // counts presented frames (m.frame jumps on state loads)
    bool quit_asked = false;             // Ctrl+Q pressed once, waiting for the second
    // Main menu: Esc / pad Back asks "quit the game? yes / no" (the game holds meanwhile).
    bool quit_dialog = false, quit_yes = false;
    int quit_stick = 0; // last stick side while the question shows (-1, 0, 1)
    auto close_quit_dialog = [&](bool quit) {
        if (quit) running = false;
        quit_dialog = false;
        swallow_fire = true; // the confirming press does not reach the menu
    };

    // Skip intro (launcher option, both modes): the game runs unseen and silent with
    // two fire presses, the ones a player would give - on the title picture
    // (frame 900, skips the story) and in the arena (frame 1300, loads the menu) -
    // and the player starts at the main menu (shown from about frame 1550). The
    // emulation is deterministic from power-on, so this lands the same every time.
    if (settings.skip_intro && m.frame < 900) {
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderPresent(ren);
        while (m.frame < 1560) {
            const uint32_t f = m.frame;
            const bool fire = (f >= 900 && f < 909) || (f >= 1300 && f < 1309);
            for (int p = 0; p < 2; ++p) {
                m.input.up[p] = m.input.down[p] = m.input.left[p] = m.input.right[p] = false;
                m.input.fire[p] = p == 0 && fire;
            }
            if (!rt.run_frame()) break;
            m.audio_out.clear();
        }
        m.input.fire[0] = false;
        log_line("intro skipped, frame " + std::to_string(m.frame));
    }

    show_osd(sb2::tr("F1: keys and options", "F1: Tasten und Optionen"));
    while (running) {
        ++test_tick;
        // Press on the given tick, release 12 ticks later, so joystick keys are seen by
        // at least one emulated frame at any display rate.
        for (const auto& k : test_keys) {
            const bool down = k.frame == test_tick;
            if (!down && k.frame + 12 != test_tick) continue;
            SDL_Event e{};
            e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            e.key.scancode = k.sc;
            e.key.down = down;
            e.key.mod = k.mod;
            SDL_PushEvent(&e);
            if (down) shot_at = test_tick + 5;
        }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            sb2::frontend_note_input(ev);
            switch (ev.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED: update_pacing(); break;
            // Minimised: the game holds (like a paused emulator), no sound, no CPU load.
            case SDL_EVENT_WINDOW_MINIMIZED: minimized = true; if (audio) SDL_ClearAudioStream(audio); break;
            case SDL_EVENT_WINDOW_RESTORED: minimized = false; break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (quit_dialog && (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY)) {
                    const int side = ev.gaxis.value < -16000 ? -1 : ev.gaxis.value > 16000 ? 1 : 0;
                    if (side && side != quit_stick) quit_yes = !quit_yes;
                    quit_stick = side;
                }
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
            case SDL_EVENT_GAMEPAD_REMOVED: sb2::frontend_pad_event(ev); break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                const bool down = ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                const uint8_t b = ev.gbutton.button;
                if (quit_dialog) { // the quit question: d-pad chooses, fire confirms, Back = no
                    if (!down) break;
                    if (has_button(settings.pad_escape, b)) close_quit_dialog(false);
                    else if (has_button(settings.pad_fire, b)) close_quit_dialog(quit_yes);
                    else if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT || b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT ||
                             b == SDL_GAMEPAD_BUTTON_DPAD_UP || b == SDL_GAMEPAD_BUTTON_DPAD_DOWN)
                        quit_yes = !quit_yes;
                    break;
                }
                if (down && has_button(settings.pad_escape, b) && !info_page && is_main_menu(m)) {
                    quit_dialog = true;
                    quit_yes = false;
                    quit_stick = 0;
                    if (audio) SDL_ClearAudioStream(audio);
                    break;
                }
                if (has_button(settings.pad_rewind, b)) {
                    rewind_pad = down;
                    break;
                }
                if (has_button(settings.pad_clip, b)) {
                    if (down) {
                        const std::string f = save_clip(replay_team.empty() ? std::string("clip") : "goal_" + replay_team);
                        show_osd(f.empty() ? std::string(sb2::tr("Nothing recorded yet", "Noch nichts aufgezeichnet"))
                                           : sb2::tr("Clip saved: ", "Clip gesichert: ") + f);
                    }
                    break;
                }
                if ((replay_phase || slow_game_replay) && has_button(settings.pad_escape, b)) {
                    if (down) {
                        if (replay_phase) replay_skip = replay_user_skip = true;
                        slow_game_replay = false;
                    }
                    break;
                }
                if (g_career && has_button(settings.pad_tactic, b)) {
                    if (down) next_tactic();
                    break;
                }
                // Enhanced: career info like Tab; Back or fire closes it.
                if (info_page && down && has_button(settings.pad_fire, b)) {
                    info_page = 0;
                    swallow_fire = true;
                    if (audio) SDL_ClearAudioStream(audio);
                    break;
                }
                if ((g_career || match_report.has_report()) &&
                    (has_button(settings.pad_info, b) || (info_page && has_button(settings.pad_escape, b)))) {
                    if (down) {
                        if (has_button(settings.pad_info, b)) {
                            if (!info_page) {
                                report_open = !g_career;
                                info_sections = g_career ? career_sections(m.ram, settings.tactic) : report_sections();
                            }
                            info_page = (info_page + 1) % int(info_sections.size() + 1);
                        } else {
                            info_page = 0;
                        }
                        if (audio) SDL_ClearAudioStream(audio);
                    }
                    break;
                }
                // Keys of the original: any key pauses a match, Esc then quits it.
                int code = -1;
                if (has_button(settings.pad_pause, b)) code = 0x19;       // P
                else if (has_button(settings.pad_escape, b)) code = 0x45; // Esc
                if (code >= 0) m.input.keys.push_back(uint8_t(code | (down ? 0 : 0x80)));
                break;
            }
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                const bool down = ev.type == SDL_EVENT_KEY_DOWN;
                const SDL_Scancode sc = ev.key.scancode;
                const bool alt_enter = sc == SDL_SCANCODE_RETURN && (ev.key.mod & SDL_KMOD_ALT);
                // Quit to Windows: Ctrl+Q twice (the second within 2 s), or Alt+F4. The save
                // disk is written on the way out as when the window is closed.
                if (down && !ev.key.repeat &&
                    ((sc == SDL_SCANCODE_Q && (ev.key.mod & SDL_KMOD_CTRL)) ||
                     (sc == SDL_SCANCODE_F4 && (ev.key.mod & SDL_KMOD_ALT)))) {
                    if (sc == SDL_SCANCODE_F4 || (quit_asked && SDL_GetTicks() < osd_until)) running = false;
                    else {
                        quit_asked = true;
                        show_osd(sb2::tr("Ctrl+Q again: quit to Windows", "Nochmal Strg+Q: zu Windows beenden"));
                    }
                    break;
                }
                if (down && sc != SDL_SCANCODE_LCTRL && sc != SDL_SCANCODE_RCTRL) quit_asked = false;
                if (quit_dialog && down) {
                    // Left/right (or up/down, also the joystick keys) choose, fire/Enter/Space
                    // confirm, Esc or N = no, J/Y = yes. Releases go on as usual.
                    bool fire = sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER || sc == SDL_SCANCODE_SPACE;
                    bool move = sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_RIGHT || sc == SDL_SCANCODE_UP ||
                                sc == SDL_SCANCODE_DOWN;
                    for (int p = 0; p < 2; ++p)
                        for (int a = 0; a < kActions; ++a)
                            for (SDL_Scancode k : settings.keys[p][a])
                                if (k == sc) (a == kActions - 1 ? fire : move) = true;
                    if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_N) close_quit_dialog(false);
                    else if (sc == SDL_SCANCODE_J || sc == SDL_SCANCODE_Y) close_quit_dialog(true);
                    else if (fire) close_quit_dialog(quit_yes);
                    else if (move) quit_yes = !quit_yes;
                    break;
                }
                if (down && !ev.key.repeat && sc == SDL_SCANCODE_ESCAPE && !info_page && is_main_menu(m)) {
                    quit_dialog = true;
                    quit_yes = false;
                    quit_stick = 0;
                    if (audio) SDL_ClearAudioStream(audio);
                    break;
                }
                if (down && !ev.key.repeat && sc == SDL_SCANCODE_F1) {
                    if (help_open) info_page = 0;
                    else {
                        info_sections = {help_lines()};
                        info_page = 1;
                    }
                    help_open = info_page != 0;
                    if (audio) SDL_ClearAudioStream(audio);
                    break;
                }
                if (help_open && down && !ev.key.repeat && sc == SDL_SCANCODE_ESCAPE) {
                    info_page = 0;
                    help_open = false;
                    if (audio) SDL_ClearAudioStream(audio);
                    break;
                }
                if (help_open && sc == SDL_SCANCODE_TAB) { // leave the overview for the career info
                    info_page = 0;
                    help_open = false;
                }
                // Career info (Tab): league, squads, market with exact values; the game pauses.
                // Fire (any joystick fire key) closes it like Esc.
                if (info_page && down && !ev.key.repeat) {
                    bool is_fire = false;
                    for (int p = 0; p < 2; ++p)
                        for (SDL_Scancode k : settings.keys[p][kActions - 1]) is_fire |= k == sc;
                    if (is_fire) {
                        info_page = 0;
                        swallow_fire = true;
                        if (audio) SDL_ClearAudioStream(audio);
                        break;
                    }
                }
                if ((g_career || match_report.has_report() || report_open) &&
                    (sc == SDL_SCANCODE_TAB || (info_page && sc == SDL_SCANCODE_ESCAPE))) {
                    if (down && !ev.key.repeat) {
                        if (sc == SDL_SCANCODE_ESCAPE) info_page = 0;
                        else {
                            if (!info_page) {
                                report_open = !g_career;
                                info_sections = g_career ? career_sections(m.ram, settings.tactic) : report_sections();
                            }
                            info_page = (info_page + 1) % int(info_sections.size() + 1);
                        }
                        if (audio) SDL_ClearAudioStream(audio);
                    }
                    break;
                }
                if (sc == SDL_SCANCODE_BACKSPACE) {
                    rewind_key = down;
                    break;
                }
                if ((replay_phase || slow_game_replay) && sc == SDL_SCANCODE_ESCAPE) {
                    if (down) {
                        if (replay_phase) replay_skip = replay_user_skip = true;
                        slow_game_replay = false;
                    }
                    break;
                }
                if (down && (sc == SDL_SCANCODE_F11 || alt_enter)) {
                    fullscreen = !fullscreen;
                    apply_fullscreen(win, fullscreen, settings.fullscreen_50hz != 0);
                    update_pacing();
                    if (fullscreen) SDL_HideCursor(); else SDL_ShowCursor();
                    if (!windowed) { settings.fullscreen = fullscreen; save_settings(settings); }
                    break;
                }
                if (down && sc == SDL_SCANCODE_F10) {
                    scale_mode = (scale_mode + 1) % 3;
                    SDL_SetRenderLogicalPresentation(ren, logical_w, kViewH, kScaleModes[scale_mode]);
                    settings.scale = scale_mode;
                    save_settings(settings);
                    static const char* const kScaleNames[3][2] = {
                        {"Picture: fit", "Bild: einpassen"}, {"Picture: integer scaling", "Bild: ganzzahlig"},
                        {"Picture: stretched", "Bild: gestreckt"}};
                    show_osd(sb2::tr(kScaleNames[scale_mode][0], kScaleNames[scale_mode][1]));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F7) {
                    settings.crt = (settings.crt + 1) % 3;
                    save_settings(settings);
                    static const char* const kCrtNames[3][2] = {
                        {"Scanlines: off", "Scanlines: aus"}, {"Scanlines: light", "Scanlines: leicht"},
                        {"Scanlines: strong", "Scanlines: kraeftig"}};
                    show_osd(sb2::tr(kCrtNames[settings.crt][0], kCrtNames[settings.crt][1]));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F9) {
                    // Sound: authentic A500 filters -> RC filter only -> unfiltered.
                    m.audio_filter = (m.audio_filter + 1) % 3;
                    settings.filter = m.audio_filter;
                    save_settings(settings);
                    static const char* const kFilterNames[3][2] = {
                        {"Sound: authentic A500 filters", "Klang: authentische A500-Filter"},
                        {"Sound: basic filter only", "Klang: nur Grundfilter"},
                        {"Sound: unfiltered", "Klang: ungefiltert"}};
                    show_osd(sb2::tr(kFilterNames[m.audio_filter][0], kFilterNames[m.audio_filter][1]));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F12 && (SDL_GetModState() & SDL_KMOD_SHIFT)) {
                    const std::string f = save_clip(replay_phase && !replay_team.empty() ? "goal_" + replay_team : "clip");
                    show_osd(f.empty() ? std::string(sb2::tr("Nothing recorded yet", "Noch nichts aufgezeichnet"))
                                       : sb2::tr("Clip saved: ", "Clip gesichert: ") + f);
                    break;
                }
                if (down && sc == SDL_SCANCODE_F12) {
                    settings.camera = (settings.camera + 1) % 6;
                    save_settings(settings);
                    static const char* const kCam[6][2] = {{"Camera: original view", "Kamera: Original-Ausschnitt"},
                                                           {"Camera: further out (1.5x)", "Kamera: weiter raus (1,5x)"},
                                                           {"Camera: far out (2x)", "Kamera: ganz weit raus (2x)"},
                                                           {"Camera: 16:9 widescreen", "Kamera: 16:9 Breitbild"},
                                                           {"Camera: 16:9, further out (1.5x)", "Kamera: 16:9, weiter raus (1,5x)"},
                                                           {"Camera: 16:9, far out (2x)", "Kamera: 16:9, ganz weit raus (2x)"}};
                    show_osd(sb2::tr(kCam[settings.camera][0], kCam[settings.camera][1]));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F4 && (SDL_GetModState() & SDL_KMOD_CTRL)) {
                    // Which parts of the armour take the team colour.
                    settings.armor_parts = sb2::next_armor_choice(settings.armor_parts);
                    if (!settings.team_colors) settings.team_colors = 1;
                    save_settings(settings);
                    const auto& a = sb2::armor_choice(settings.armor_parts);
                    show_osd(sb2::frontend_ascii(std::string(sb2::tr("Team colour on: ", "Teamfarbe auf: ")) +
                                                 sb2::tr(a.en, a.de)));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F4 && (SDL_GetModState() & SDL_KMOD_SHIFT)) {
                    // Original -> each colour for the own team -> original.
                    const int next_col = sb2::step_team_color(settings.team_colors ? settings.team_own : -1, 1);
                    settings.team_colors = next_col >= 0 ? 1 : 0;
                    if (next_col >= 0) settings.team_own = next_col;
                    save_settings(settings);
                    const auto& c = sb2::kTeamColors[settings.team_own];
                    show_osd(sb2::frontend_ascii(
                        settings.team_colors ? std::string(sb2::tr("Team colour: ", "Teamfarbe: ")) + sb2::tr(c.en, c.de) +
                                                   sb2::tr(", opponents vary", ", Gegner wechselnd")
                                             : std::string(sb2::tr("Team colours: original", "Teamfarben: Original"))));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F4) {
                    settings.smooth = settings.smooth == 0 ? 2 : settings.smooth == 2 ? 1 : 0;
                    save_settings(settings);
                    show_osd(settings.smooth == 1   ? sb2::tr("Picture: smoothed", "Bild: geglaettet")
                             : settings.smooth == 2 ? sb2::tr("Picture: sharp, even pixels", "Bild: scharf, gleichmaessige Pixel")
                                                    : sb2::tr("Picture: original pixels", "Bild: Original-Pixel"));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F3) {
                    settings.menu_tips ^= 1;
                    save_settings(settings);
                    if (!settings.menu_tips) tip = nullptr;
                    show_osd(settings.menu_tips ? sb2::tr("Menu help: on", "Menue-Hilfe: an")
                                                : sb2::tr("Menu help: off", "Menue-Hilfe: aus"));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F2 && g_career && (SDL_GetModState() & SDL_KMOD_SHIFT)) {
                    next_tactic();
                    break;
                }
                if (down && sc == SDL_SCANCODE_F2) {
                    settings.speed = settings.speed >= 120 ? 80 : settings.speed + 10;
                    save_settings(settings);
                    update_pacing();
                    show_osd(std::string(sb2::tr("Game speed: ", "Spieltempo: ")) + std::to_string(settings.speed) +
                             (settings.speed == 100 ? sb2::tr(" % (original)", " % (Original)") : " %"));
                    break;
                }
                if (down && sc == SDL_SCANCODE_F6) {
                    settings.state_slot = settings.state_slot % 4 + 1;
                    save_settings(settings);
                    const std::string n = std::to_string(settings.state_slot);
                    std::error_code fe;
                    const bool used = fs::exists(save_path("state" + n + ".sav"), fe);
                    show_osd(std::string(sb2::tr("Save slot ", "Speicherplatz ")) + n +
                             (used ? sb2::tr(" (in use)", " (belegt)") : sb2::tr(" (empty)", " (leer)")));
                    break;
                }
                if (down && (sc == SDL_SCANCODE_F5 || sc == SDL_SCANCODE_F8)) {
                    // Slot 1 keeps the old file names, so earlier states stay loadable.
                    const std::string slot = std::to_string(settings.state_slot);
                    const fs::path path = save_path("state" + slot + ".sav");
                    const std::string slot_note = std::string(" [") + slot + "]";
                    if (sc == SDL_SCANCODE_F5) {
                        const auto data = m.save_state(game_id);
                        std::ofstream o(path, std::ios::binary);
                        o.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
                        if (o && g_career) snapshot_career(save_path("state" + slot + "_career"));
                        show_osd(o ? sb2::tr("State saved (F8 loads)", "Spielstand gesichert (F8 laedt)") + slot_note
                                   : sb2::tr("Saving the state failed", "Sichern fehlgeschlagen"));
                    } else {
                        std::ifstream in(path, std::ios::binary);
                        std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                        if (!data.empty() && m.load_state(data, game_id)) {
                            wide_valid = false; // drawn again from the loaded state
                            match_report.reset();
                            highlights.clear();
                            clip_at = 0;
                            replay_phase = 0;
                            replay_at = 0;
                            input_log.clear();
                            replay_points.clear();
                            game_replay_last = 0;
                            slow_game_replay = false;
                            if (audio) SDL_ClearAudioStream(audio);
                            if (g_career) {
                                restore_career(save_path("state" + slot + "_career"));
                                season_watcher = sb2::career::SeasonWatcher{}; // start watching afresh
                                match_watcher = sb2::career::MatchWatcher{};
                            }
                            show_osd(sb2::tr("State loaded", "Spielstand geladen") + slot_note);
                        } else {
                            show_osd(data.empty() ? sb2::tr("No saved state yet (F5 saves)", "Noch kein Spielstand (F5 sichert)")
                                                  : sb2::tr("This state does not fit this game", "Spielstand passt nicht zu diesem Spiel"));
                        }
                    }
                    break;
                }
                // Joystick keys from settings.ini (defaults: player 1 arrows + right ctrl / space,
                // player 2 WASD + left shift).
                bool joystick_key = false;
                for (int p = 0; p < 2; ++p) {
                    bool* const targets[kActions] = {&kb_up[p], &kb_down[p], &kb_left[p], &kb_right[p], &kb_fire[p]};
                    for (int a = 0; a < kActions; ++a)
                        for (SDL_Scancode k : settings.keys[p][a])
                            if (k == sc) { *targets[a] = down; joystick_key = true; }
                }
                // The original pauses a match on any key. On a PC keyboard the joystick keys sit
                // among the others, so in a match only P (pause) and Esc (quit when paused) reach
                // the game, never a joystick key. Menus get every key (name entry). A release
                // goes through only if its press did.
                if (!ev.key.repeat && sc < SDL_SCANCODE_COUNT) {
                    int code = amiga_keycode(sc);
                    const bool match_key = !joystick_key && (code == 0x19 || code == 0x45); // P, Esc
                    const bool send = down ? (match_key || !sb2::is_match_display(m)) : key_sent[sc];
                    key_sent[sc] = down && send;
                    if (code >= 0 && send) m.input.keys.push_back(uint8_t(code | (down ? 0 : 0x80)));
                }
                break;
            }
            default: break;
            }
        }

        for (int p = 0; p < 2; ++p) {
            bool up = kb_up[p], dn = kb_down[p], lt = kb_left[p], rt_ = kb_right[p], fire = kb_fire[p];
            if (SDL_Gamepad* g = pads[p].pad) {
                const int dead = 12000;
                int ax = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), ay = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
                up |= ay < -dead || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP);
                dn |= ay > dead || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
                lt |= ax < -dead || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
                rt_ |= ax > dead || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
                for (SDL_GamepadButton b : settings.pad_fire) fire |= SDL_GetGamepadButton(g, b);
            }
            m.input.up[p] = up; m.input.down[p] = dn; m.input.left[p] = lt; m.input.right[p] = rt_; m.input.fire[p] = fire;
        }
        if (swallow_fire) { // the press that closed the info page does not reach the game
            if (m.input.fire[0] || m.input.fire[1]) m.input.fire[0] = m.input.fire[1] = false;
            else swallow_fire = false;
        }

        if (minimized) {
            pace_restart = true; // time spent minimised is not game time
            SDL_Delay(50);
            next = last_time = double(SDL_GetPerformanceCounter()) / freq;
            acc = 0;
            continue;
        }
        if (info_page || rewinding || quit_dialog) pace_restart = true; // paused on purpose
        // How many Amiga frames are due this pass.
        int steps = 1;
        if (locked) steps = (presents++ % uint64_t(lock_div)) == 0 ? 1 : 0;
        else if (settings.vsync) {
            const double now_t = double(SDL_GetPerformanceCounter()) / freq;
            acc += now_t - last_time;
            last_time = now_t;
            if (acc > 0.25) acc = frame_dt; // stalled (window dragged, ...): no catch-up burst
            steps = 0;
            while (acc >= frame_dt && steps < 3) { acc -= frame_dt; ++steps; }
        }
        {
            // Measured emulation rate in 10 s windows (should be 49.92 frames/s at 100 %):
            // the first window is logged, later ones only when they are off by more than 2 %.
            // Counts the frames scheduled here, not m.frame (a loaded state moves that).
            static double rate_t0 = 0;
            static uint64_t scheduled = 0, rate_f0 = 0;
            static int windows = 0;
            scheduled += uint64_t(steps);
            const double t = double(SDL_GetPerformanceCounter()) / freq;
            if (pace_restart) { rate_t0 = 0; pace_restart = false; }
            if (rate_t0 == 0) { rate_t0 = t; rate_f0 = scheduled; }
            else if (t - rate_t0 >= 10.0) {
                const double rate = double(scheduled - rate_f0) / (t - rate_t0);
                const double want = 49.92 * settings.speed / 100.0;
                if (windows++ == 0 || std::abs(rate - want) > want * 0.02)
                    log_line("pace: " + std::to_string(rate) + " frames/s" + (windows > 1 ? " (slow window)" : ""));
                rate_t0 = t;
                rate_f0 = scheduled;
            }
        }
        if (quit_dialog) steps = 0; // the game holds while the quit question shows
        bool failed = false;
        bool wide_draw = false;
        const bool want_rewind = (rewind_key || rewind_pad) && settings.rewind > 0 && !info_page;
        if (want_rewind && !rewinding && !rewind_ring.empty()) {
            rewinding = true;
            rewind_pos = rewind_ring.size(); // first step goes to the newest point
            rewind_tick = 0;
            rewind_from = m.frame;
            if (audio) SDL_ClearAudioStream(audio);
        }
        if (rewinding && !want_rewind) {
            // Play on from the point shown; everything after it is gone.
            rewinding = false;
            if (rewind_pos < rewind_ring.size() && m.load_state(rewind_ring[rewind_pos], game_id)) {
                rewind_ring.resize(rewind_pos + 1);
                match_report.reset();
                highlights.clear();
                clip_at = 0;
                replay_at = 0;
                input_log.clear();
                replay_points.clear();
                game_replay_last = 0;
                slow_game_replay = false;
                log_line("rewind: back " + std::to_string(rewind_from - m.frame) + " frames to " + std::to_string(m.frame));
                if (g_career) {
                    season_watcher = sb2::career::SeasonWatcher{};
                    match_watcher = sb2::career::MatchWatcher{};
                }
            }
            wide_valid = false;
            m.audio_out.clear();
            if (audio) SDL_ClearAudioStream(audio);
        }
        if (rewinding) {
            // Two steps back per tenth of a second (4x speed backwards); each point is
            // shown by running one silent frame from it.
            steps = 0;
            if (rewind_tick++ % 2 == 0 && rewind_pos > 0) {
                --rewind_pos;
                if (m.load_state(rewind_ring[rewind_pos], game_id)) {
                    for (int p = 0; p < 2; ++p)
                        m.input.up[p] = m.input.down[p] = m.input.left[p] = m.input.right[p] = m.input.fire[p] = false;
                    rt.watch_hits = 0;
                    if (!rt.run_frame()) failed = true;
                    paint_teams();
                    if (rt.watch_hits & 2) wide_replay = true;
                    if (rt.watch_hits & 1) { wide_replay = false; wide_draw = true; }
                    m.audio_out.clear();
                }
            }
            const uint32_t back = rewind_from > m.frame ? rewind_from - m.frame : 0;
            char secs[32];
            std::snprintf(secs, sizeof secs, " -%.1f s", back / 49.92);
            show_osd(std::string(rewind_pos == 0 ? sb2::tr("<< Rewind (oldest point)", "<< Zurueck (aeltester Punkt)")
                                                 : sb2::tr("<< Rewind", "<< Zurueck")) + secs);
        }
        if (replay_phase && (want_rewind || rewinding)) replay_skip = true;
        if (slow_game_replay && !replay_phase) {
            // The game's own replay in slow motion: half the frames; fire ends it.
            const bool live_fire = m.input.fire[0] || m.input.fire[1];
            if (!live_fire) slow_fire_free = true;
            else if (slow_fire_free) slow_game_replay = false;
            if (slow_game_replay) {
                slow_feed_frames = steps; // the sound keeps real time
                slow_acc += steps;
                steps = slow_acc / 2;
                slow_acc %= 2;
            }
        }
        if (!replay_phase && replay_at && m.frame >= replay_at && !info_page && !rewinding) {
            // Start: the newest saved point at least 4 s before the goal.
            replay_at = 0;
            // Not before the end of the game's own action replay of an earlier goal.
            const uint32_t from = replay_goal > 200 ? replay_goal - 200 : 0;
            size_t pick = replay_points.size();
            for (size_t i = 0; i < replay_points.size(); ++i) {
                if (replay_points[i].frame <= replay_floor || replay_points[i].frame >= replay_goal) continue;
                if (replay_points[i].frame <= from || pick == replay_points.size()) pick = i;
            }
            if (pick < replay_points.size() && replay_points[pick].frame < replay_goal && !input_log.empty() &&
                input_log.front().frame <= replay_points[pick].frame) {
                replay_resume = m.save_state(game_id);
                replay_keys = m.input.keys;
                replay_point = pick;
                replay_to = replay_single ? replay_to_live : replay_goal + 30;
                replay_user_skip = false;
                if (m.load_state(replay_points[pick].state, game_id)) {
                    replay_diverged = 0;
                    replay_phase = 1;
                    replay_slow = 0;
                    replay_fire_free = false;
                    replay_skip = false;
                    wide_valid = false;
                    if (audio) SDL_ClearAudioStream(audio);
                    log_line("replay: frames " + std::to_string(replay_points[pick].frame) + "-" + std::to_string(replay_to) +
                             ", goal at " + std::to_string(replay_goal) + " by " + replay_team);
                }
            }
        }
        if (replay_phase) {
            // Fire (pressed anew) or Esc ends it.
            const bool live_fire = m.input.fire[0] || m.input.fire[1];
            if (!live_fire) replay_fire_free = true;
            else if (replay_fire_free) replay_skip = replay_user_skip = true;
            int n = 0;
            if (!info_page) {
                if (replay_phase == 1) n = steps;
                else { replay_slow += steps; n = replay_slow / 2; replay_slow %= 2; } // half speed
            }
            steps = 0;
            for (int k = 0; k < n && !replay_skip; ++k) {
                // The inputs of the original pass, frame by frame.
                const InputRec* rec = nullptr;
                if (!input_log.empty() && m.frame >= input_log.front().frame) {
                    const size_t i = m.frame - input_log.front().frame;
                    if (i < input_log.size() && input_log[i].frame == m.frame) rec = &input_log[i];
                }
                for (int p = 0; p < 2; ++p) {
                    bool* const t[5] = {&m.input.up[p], &m.input.down[p], &m.input.left[p], &m.input.right[p], &m.input.fire[p]};
                    for (int a = 0; a < 5; ++a) *t[a] = rec && rec->b[p][a];
                }
                if (rec) m.input.keys = rec->keys;
                else m.input.keys.clear();
                rt.watch_hits = 0;
                if (!rt.run_frame()) { failed = true; break; }
                paint_teams();
                if (rec && rec->hash && ram_hash() != rec->hash && !replay_diverged) replay_diverged = rec->frame;
                if (rt.watch_hits & 2) wide_replay = true;
                if (rt.watch_hits & 1) { wide_replay = false; wide_draw = true; }
                if (replay_phase == 2) m.audio_out.clear(); // slow motion: silent
                if (m.frame >= replay_to) {
                    if (replay_phase == 1 && !replay_single && m.load_state(replay_points[replay_point].state, game_id)) {
                        replay_phase = 2;
                        replay_slow = 0;
                        wide_valid = false;
                        if (audio) SDL_ClearAudioStream(audio);
                        break;
                    }
                    replay_skip = true;
                }
            }
            if (replay_skip) {
                log_line(replay_diverged ? "replay: left the original at frame " + std::to_string(replay_diverged)
                                         : std::string("replay: in step with the match"));
                m.load_state(replay_resume, game_id);
                m.input.keys = replay_keys;
                replay_phase = 0;
                replay_skip = false;
                wide_valid = false;
                wide_replay = false;
                // Pass two: the game's own replay, now going on, in slow motion.
                slow_game_replay = replay_single && !replay_user_skip;
                slow_fire_free = false;
                slow_acc = 0;
                slow_frames = 0;
                slow_audio.clear();
                slow_audio_due = 0;
                slow_feed_frames = 0;
                if (slow_game_replay) {
                    // Our pass ended on the goal (its sound, the horn's start, stays queued);
                    // the game's replay plays on from there. Run it ahead at normal speed, no
                    // input, for its sound, then go back.
                    std::vector<int16_t> pass_audio = std::move(m.audio_out);
                    const auto here = m.save_state(game_id);
                    const auto held = m.input;
                    for (int p = 0; p < 2; ++p)
                        m.input.up[p] = m.input.down[p] = m.input.left[p] = m.input.right[p] = m.input.fire[p] = false;
                    m.input.keys.clear();
                    m.audio_out = goal_frame_audio;
                    int ahead = 0;
                    while (ahead < 1500) {
                        rt.watch_hits = 0;
                        if (!rt.run_frame()) break;
                        ++ahead;
                        if (rt.watch_hits & 1) break; // the match is drawn again
                    }
                    slow_audio.assign(m.audio_out.begin(), m.audio_out.end());
                    slow_audio_per_frame = ahead ? double(m.audio_out.size()) / (ahead + 1) : 0;
                    m.load_state(here, game_id);
                    m.input = held;
                    rt.watch_hits = 0;
                    m.audio_out = std::move(pass_audio);
                } else {
                    m.audio_out.clear();
                    if (audio) SDL_ClearAudioStream(audio);
                }
                if (settings.auto_clips) {
                    const std::string f = save_clip("goal_" + replay_team);
                    if (!f.empty()) show_osd(sb2::tr("Goal clip saved: ", "Tor-Clip gesichert: ") + f);
                }
                replay_team.clear();
            }
        }
        for (int k = 0; k < steps && !info_page; ++k) {
            fix_gym_team_key(m.ram);
            if (sb2::is_match_display(m)) {
                // For goal replays: a state every 10 frames and every frame's input (10 s).
                if (m.frame % 10 == 0) {
                    ReplayPoint rp;
                    if (replay_points.size() >= 50) {
                        rp = std::move(replay_points.front());
                        replay_points.pop_front();
                    }
                    rp.frame = m.frame;
                    rp.state = m.save_state(game_id);
                    replay_points.push_back(std::move(rp));
                }
                if (!input_log.empty() && input_log.back().frame + 1 != m.frame) input_log.clear(); // jumped
                InputRec ir{m.frame, {}, m.input.keys};
                for (int p = 0; p < 2; ++p) {
                    const bool v[5] = {m.input.up[p], m.input.down[p], m.input.left[p], m.input.right[p], m.input.fire[p]};
                    for (int a = 0; a < 5; ++a) ir.b[p][a] = v[a];
                }
                input_log.push_back(std::move(ir));
                if (input_log.size() > 600) input_log.pop_front();
            }
            InputRec* logged = !input_log.empty() && input_log.back().frame == m.frame ? &input_log.back() : nullptr;
            if (settings.rewind > 0 && m.frame % kRewindEvery == 0) {
                rewind_ring.push_back(m.save_state(game_id));
                while (rewind_ring.size() > size_t(settings.rewind) * 50 / kRewindEvery) rewind_ring.pop_front();
            }
            rt.watch_hits = 0;
            sb2::g_diag.frame = m.frame;
            sb2::g_diag.pc = m.cpu.pc;
            if (crash_test && m.frame >= crash_test) *static_cast<volatile int*>(nullptr) = 0; // test the crash report
            const size_t audio_mark = m.audio_out.size();
            if (!rt.run_frame()) { failed = true; break; }
            paint_teams();
            if (logged) logged->hash = ram_hash();
            if (!game_fonts.ok()) {
                game_fonts.capture(m.ram);
                if (game_fonts.ok()) log_line("report screen: game fonts found");
            }
            const bool game_replaying = (rt.watch_hits & 2) != 0;
            if (game_replaying) wide_replay = true; // replay: drawn differently, original view
            if (rt.watch_hits & 1) { wide_replay = false; wide_draw = true; }
            // Enhanced team tactic: Brutal Deluxe's AI zones (the original swaps zones at
            // change of ends, so both teams are set every frame).
            if (g_career && settings.tactic > 0) sb2::career::apply_tactic(m.ram, sb2::career::Tactic(settings.tactic));
            if (!game_replaying && !slow_game_replay) // clips: the live action only
                highlights.push(m.framebuffer.data() + kViewY * amiga::kFbWidth + kViewX, amiga::kFbWidth);
            if (slow_game_replay) {
                m.audio_out.clear(); // slow motion: silent
                // Ends when the game draws the match again (or after 30 s of frames, to be safe).
                if ((rt.watch_hits & 1) || ++slow_frames > 1500) slow_game_replay = false;
            }
            const bool report_done = match_report.update(m.ram, sb2::is_match_display(m));
            for (int t = 0; t < 2; ++t) {
                const int g = sb2::is_match_display(m) || report_done ? match_report.goals_seen(t) : 0;
                const bool wanted = settings.replay == 2 ||
                                    (settings.replay == 1 && (t == 0 || match_report.two_players()));
                // Fallback when the game showed no replay of its own (none in the last 8 s):
                // ours does both passes, after the celebration.
                if (g > goals_known[t] && wanted && game_replay_last + 400 < m.frame && !replay_at) {
                    replay_goal = m.frame;
                    replay_floor = game_replay_last;
                    replay_at = m.frame + 100;
                    replay_single = false;
                    replay_team = match_report.team_name(t);
                }
                goals_known[t] = g;
            }
            if (game_replaying && sb2::is_match_display(m)) {
                // The game starts its action replay (only done for goals): ours comes first,
                // from the live scene up to here; the game's replay then runs in slow motion.
                // Scorer as in handle_score_goal: ball at the top goal -> the score counter
                // that ->score_team_1 (0x196) points to, else ->score_team_2 (0x19a). The two
                // pointers change places at half time (change of ends).
                const uint32_t ptr = last_ball_y < 0x20 ? 0x196u : 0x19au;
                const uint32_t counter = uint32_t(m.ram[ptr]) << 24 | uint32_t(m.ram[ptr + 1]) << 16 |
                                         uint32_t(m.ram[ptr + 2]) << 8 | m.ram[ptr + 3];
                const int t = counter == 0x52a0 ? 0 : 1;
                const bool wanted = settings.replay == 2 ||
                                    (settings.replay == 1 && (t == 0 || match_report.two_players()));
                if (game_replay_last + 100 < m.frame && wanted && !replay_phase) { // new replay (it draws every 2nd-4th frame)
                    replay_goal = replay_to_live = m.frame - 1;
                    goal_frame_audio.assign(m.audio_out.begin() + std::ptrdiff_t(audio_mark), m.audio_out.end());
                    replay_floor = game_replay_last;
                    replay_at = m.frame;
                    replay_single = true;
                    replay_team = match_report.team_name(t);
                    game_replay_last = m.frame;
                    break; // the rest of the game's replay waits for ours
                }
                game_replay_last = m.frame;
            } else if (sb2::is_match_display(m)) {
                uint16_t y;
                std::memcpy(&y, m.ram.data() + 0x5fce + 0x16, 2);
                last_ball_y = int((y >> 8) | (y << 8)) & 0xffff; // big-endian word
            }
            if (clip_at && m.frame >= clip_at) {
                clip_at = 0;
                const std::string f = save_clip(std::string("goal_") + clip_team);
                if (!f.empty()) show_osd(sb2::tr("Goal clip saved: ", "Tor-Clip gesichert: ") + f);
            }
            if (report_done) {
                log_line(match_report.summary());
                if (settings.match_report && !info_page) {
                    info_sections = report_sections();
                    info_page = 1;
                    report_open = true;
                    help_open = false;
                    if (audio) SDL_ClearAudioStream(audio);
                } else {
                    show_osd(std::string(sb2::tr("Match report: ", "Spielbericht: ")) +
                             (sb2::frontend_pad_active() ? sb2::frontend_pad_label(settings.pad_info) : std::string("Tab")));
                }
            }
            if (const char* t = settings.menu_tips ? menu_tip(m) : nullptr) {
                tip = t;
                tip_miss = 0;
            } else if (++tip_miss > 25) tip = nullptr;
        }
        if (failed) {
            fatal("The game stopped: " + rt.error);
            break;
        }
        if (!slow_game_replay) slow_audio.clear(); // ended (or fire): the live sound goes on
        else if (!info_page && !rewinding && slow_feed_frames > 0 && !slow_audio.empty()) {
            slow_audio_due += slow_feed_frames * slow_audio_per_frame;
            const size_t n = std::min(size_t(slow_audio_due) & ~size_t(1), slow_audio.size());
            m.audio_out.insert(m.audio_out.end(), slow_audio.begin(), slow_audio.begin() + std::ptrdiff_t(n));
            slow_audio.erase(slow_audio.begin(), slow_audio.begin() + std::ptrdiff_t(n));
            slow_audio_due -= double(n);
        }
        slow_feed_frames = 0;
        if (test_pcm) { // tests: the sound as it goes out, raw s16 stereo, and a frame map beside it
            test_pcm_map << test_pcm.tellp() / 4 << ' ' << m.frame << ' ' << replay_phase << ' ' << slow_game_replay << '\n';
            test_pcm.write(reinterpret_cast<const char*>(m.audio_out.data()), std::streamsize(m.audio_out.size() * 2));
        }
        if (audio && !m.audio_out.empty()) {
            // Keep latency bounded: drop audio if more than ~100 ms is queued.
            if (SDL_GetAudioStreamQueued(audio) < amiga::kAudioRate * 4 / 10)
                SDL_PutAudioStreamData(audio, m.audio_out.data(), int(m.audio_out.size() * sizeof(int16_t)));
        }
        m.audio_out.clear(); // also without a sound device (--mute)
        if (m.frame % 250 == 0) store_save_disk(m);
        for (int k = 0; k < 2; ++k) {
            const uint32_t saves = k ? m.cup_saves : m.league_saves, loads = k ? m.cup_loads : m.league_loads;
            const std::string snap = k ? "savedisk_cup_career" : "savedisk_league_career";
            if (saves != seen_saves[k]) {
                seen_saves[k] = saves;
                if (g_career) snapshot_career(save_path(snap));
            }
            if (loads != seen_loads[k]) {
                seen_loads[k] = loads;
                std::error_code fe;
                if (g_career && fs::exists(save_path(snap), fe)) {
                    restore_career(save_path(snap));
                    season_watcher = sb2::career::SeasonWatcher{};
                    match_watcher = sb2::career::MatchWatcher{};
                    show_osd(sb2::tr("Career set back to the disk save", "Karriere auf Disketten-Stand gesetzt"));
                }
            }
        }
        if (g_career && m.frame % 25 == 0 && !info_page) {
            sb2::career::SeasonRecord rec;
            if (season_watcher.update(m.ram, rec)) {
                auto state = sb2::career::load_career(g_mode_dir);
                const auto res = sb2::career::on_season_end(m.ram, state, rec, career_opt);
                sb2::career::save_career(g_mode_dir, state);
                for (const auto& l : res.log) log_line(l);
                std::string msg = std::string(sb2::tr("Season ", "Saison ")) + std::to_string(res.season) +
                                  sb2::tr(" archived (Tab)", " archiviert (Tab)");
                if (res.market > 0)
                    msg += std::string(", ") + std::to_string(res.market) +
                           sb2::tr(" back on the market", " zurueck auf dem Markt");
                show_osd(msg);
                if (settings.season_summary && !res.summary.empty()) {
                    // Season review first, the usual career pages behind it (Tab).
                    info_sections = career_sections(m.ram, settings.tactic);
                    // 34 lines fit on a page; a long review continues on the next one.
                    std::vector<std::vector<std::string>> review;
                    for (size_t i = 1; i < res.summary.size(); i += 33) {
                        review.push_back({res.summary[0]});
                        for (size_t k = i; k < std::min(res.summary.size(), i + 33); ++k) review.back().push_back(res.summary[k]);
                    }
                    info_sections.insert(info_sections.begin(), review.begin(), review.end());
                    info_page = 1;
                    if (audio) SDL_ClearAudioStream(audio);
                }
            }
            std::vector<sb2::career::PlayerTally> match;
            if (match_watcher.update(m.ram, match)) {
                auto state = sb2::career::load_career(g_mode_dir);
                const int wages = sb2::career::on_match(m.ram, state, match, career_opt);
                sb2::career::save_career(g_mode_dir, state);
                if (wages > 0) show_osd(std::string(sb2::tr("Wages paid: ", "Gehaelter gezahlt: ")) + std::to_string(wages));
            }
        }

        // Wide camera: drawn by the game after each drawn match frame; kept while the
        // match screen stays (pause), dropped for replays and other screens.
        // Camera shown: the replay uses 1.5x (normal speed) and the original zoom (slow motion).
        const int cam = replay_phase == 1 ? (settings.camera >= 3 ? 4 : 1)
                        : replay_phase == 2 ? (settings.camera >= 3 ? 3 : 0) : settings.camera;
        static int wide_camera = 0;
        static bool wide_broken = false; // the game's drawing code did not behave: off until F12
        if (cam != wide_camera) wide_broken = false;
        if (!cam || wide_broken || !sb2::is_match_display(m) || wide_replay) wide_valid = false;
        else if (wide_draw || !wide_valid || cam != wide_camera) {
            // Also right away when switched on or after loading, even while paused.
            wide_camera = cam;
            // Zoom 1, 1.5 or 2: the picture (pitch + status bar) is 200 * zoom lines high and,
            // in 16:9, 16/9 of that wide - at most the whole pitch (640), then lower.
            static const int kWideW[3] = {320, 480, 640};
            const int z2 = 2 + cam % 3; // zoom * 2
            int ww = kWideW[cam % 3], wh = ww * 184 / 320;
            if (cam >= 3) {
                int H = 100 * z2;
                ww = std::min(640, (H * 16 / 9 + 1) & ~1);
                if (H * 16 > ww * 9 + 9) H = ww * 9 / 16;
                wh = H - 8 * z2;
            }
            wide_draws.clear();
            recording_wide = true;
            wide_valid = sb2::render_wide_view(m, rt, ww, wh, wide);
            recording_wide = false;
            if (!wide_valid) {
                wide_broken = true;
                log_line("wide camera: the game's drawing code did not run as expected, original view");
            }
        }
        wide_camera = cam;
        void* pixels;
        int pitch;
        const bool smooth = settings.smooth == 1 && tex4;
        SDL_Texture* shown = smooth ? tex4 : tex;
        if (wide_valid) {
            // Pitch at 1:1 world pixels, the original status bar below, scaled to the width.
            const int W = wide.w, bar = 8 * (2 + cam % 3), bar_w = std::min(W, bar * 20),
                      bar_x = (W - bar_w) / 2, H = wide.h + bar;
            wide_rgb.resize(size_t(W) * H);
            sb2::wide_view_rgb(wide, m, kViewY, wide_rgb.data(), W);
            if (settings.team_colors && settings.armor_parts && armor.prepare(m.ram)) {
                const auto tc = team_rgb();
                armor.paint(wide_rgb.data(), W, W, wide.h, wide.x, wide.y,
                            [&](int y) { return m.line_palette[size_t(std::clamp(kViewY + wide.line[size_t(y)], 0,
                                                                                 amiga::kFbHeight - 1))].data(); },
                            wide_draws, settings.armor_parts, tc.first, tc.second);
            }
            for (int y = 0; y < bar; ++y) {
                const uint32_t* src = m.framebuffer.data() + (kViewY + 184 + y * 16 / bar) * amiga::kFbWidth + kViewX;
                uint32_t* dst = wide_rgb.data() + size_t(wide.h + y) * W;
                std::fill(dst, dst + W, 0u);
                for (int x = 0; x < bar_w; ++x) dst[bar_x + x] = src[x * 320 / bar_w];
            }
            if (W != wide_tex_w || H != wide_tex_h) {
                if (wide_tex) SDL_DestroyTexture(wide_tex);
                if (wide_tex2) SDL_DestroyTexture(wide_tex2);
                wide_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);
                wide_tex2 = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, W * 2, H * 2);
                if (wide_tex) SDL_SetTextureScaleMode(wide_tex, SDL_SCALEMODE_NEAREST);
                if (wide_tex2) SDL_SetTextureScaleMode(wide_tex2, SDL_SCALEMODE_LINEAR);
                wide_tex_w = W;
                wide_tex_h = H;
            }
            if (smooth && wide_tex2 && SDL_LockTexture(wide_tex2, nullptr, &pixels, &pitch)) {
                scale2x(wide_rgb.data(), W, H, W, static_cast<uint32_t*>(pixels), pitch / 4);
                SDL_UnlockTexture(wide_tex2);
                shown = wide_tex2;
            } else if (wide_tex && SDL_LockTexture(wide_tex, nullptr, &pixels, &pitch)) {
                for (int y = 0; y < H; ++y)
                    std::memcpy(static_cast<uint8_t*>(pixels) + y * pitch, wide_rgb.data() + size_t(y) * W, size_t(W) * 4);
                SDL_UnlockTexture(wide_tex);
                shown = wide_tex;
            }
        } else if (smooth) {
            scale2x(m.framebuffer.data() + kViewY * amiga::kFbWidth + kViewX, kViewW, kViewH, amiga::kFbWidth,
                    view2.data(), kViewW * 2);
            if (SDL_LockTexture(tex4, nullptr, &pixels, &pitch)) {
                scale2x(view2.data(), kViewW * 2, kViewH * 2, kViewW * 2, static_cast<uint32_t*>(pixels), pitch / 4);
                SDL_UnlockTexture(tex4);
            }
        } else if (SDL_LockTexture(tex, nullptr, &pixels, &pitch)) {
            for (int y = 0; y < kViewH; ++y) {
                const uint32_t* src = m.framebuffer.data() + (kViewY + y) * amiga::kFbWidth + kViewX;
                std::memcpy(static_cast<uint8_t*>(pixels) + y * pitch, src, kViewW * 4);
            }
            SDL_UnlockTexture(tex);
        }
        {
            // 16:9 cameras keep their width also for the close-up of a replay, so the
            // picture (and the monitor in it) stays the size it has in play.
            const int want_w = (wide_valid || (sb2::is_match_display(m) && (replay_phase || wide_replay))) &&
                                       settings.camera >= 3
                                   ? 356
                                   : kViewW;
            if (want_w != logical_w) {
                logical_w = want_w;
                SDL_SetRenderLogicalPresentation(ren, logical_w, kViewH, kScaleModes[scale_mode]);
            }
        }
        if (settings.smooth == 2 && shown) {
            // Sharp: enlarged by a whole number with hard pixels to at least the output
            // size, then scaled down softly - every Amiga pixel the same size, soft only
            // where two pixels meet (plain hard scaling at 6.9x makes rows 6 or 7 high).
            static SDL_Texture* sharp_tex = nullptr;
            static int sharp_w = 0, sharp_h = 0;
            SDL_FRect dst;
            float sw = 0, sh = 0;
            if (SDL_GetRenderLogicalPresentationRect(ren, &dst) && SDL_GetTextureSize(shown, &sw, &sh) && sh > 0) {
                const int k = std::max(1, int(std::ceil(dst.h / sh - 0.01f)));
                const int tw = std::min(8192, int(sw) * k), th = std::min(8192, int(sh) * k);
                if (k > 1 && (tw != sharp_w || th != sharp_h || !sharp_tex)) {
                    if (sharp_tex) SDL_DestroyTexture(sharp_tex);
                    sharp_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, tw, th);
                    if (sharp_tex) SDL_SetTextureScaleMode(sharp_tex, SDL_SCALEMODE_LINEAR);
                    sharp_w = tw;
                    sharp_h = th;
                }
                if (k > 1 && sharp_tex && SDL_SetRenderTarget(ren, sharp_tex)) {
                    SDL_ScaleMode old_mode = SDL_SCALEMODE_NEAREST;
                    SDL_GetTextureScaleMode(shown, &old_mode);
                    SDL_SetTextureScaleMode(shown, SDL_SCALEMODE_NEAREST);
                    SDL_RenderTexture(ren, shown, nullptr, nullptr);
                    SDL_SetTextureScaleMode(shown, old_mode);
                    SDL_SetRenderTarget(ren, nullptr);
                    shown = sharp_tex;
                }
            }
        }
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        if (!wide_valid && logical_w > kViewW) { // original view inside the 16:9 frame: centred
            const SDL_FRect mid{float(logical_w - kViewW) / 2, 0, float(kViewW), float(kViewH)};
            SDL_RenderTexture(ren, shown, nullptr, &mid);
        } else {
            SDL_RenderTexture(ren, shown, nullptr, nullptr);
        }
        if (wide_valid && wide.monitor) {
            // The monitor (goal picture, texts) at its original size and place, not zoomed.
            static SDL_Texture* mon_tex = nullptr;
            static std::vector<uint32_t> mon(size_t(sb2::kMonitorW) * sb2::kMonitorH);
            if (!mon_tex) {
                mon_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, sb2::kMonitorW,
                                            sb2::kMonitorH);
                if (mon_tex) SDL_SetTextureScaleMode(mon_tex, SDL_SCALEMODE_NEAREST);
            }
            if (mon_tex) {
                sb2::monitor_rgb(wide, m, kViewY, mon.data());
                SDL_UpdateTexture(mon_tex, nullptr, mon.data(), sb2::kMonitorW * 4);
                const SDL_FRect md{float(sb2::kMonitorX), float(sb2::kMonitorY), float(sb2::kMonitorW),
                                   float(sb2::kMonitorH)};
                SDL_RenderTexture(ren, mon_tex, nullptr, &md);
            }
        }
        if (settings.crt) {
            // Scanlines: a dark band at the bottom of every Amiga line, drawn in output
            // pixels (only when a line is at least 2 pixels high).
            SDL_FRect dst;
            const int pic_lines = wide_valid ? wide_tex_h : kViewH;
            if (SDL_GetRenderLogicalPresentationRect(ren, &dst) && dst.h >= 2.0f * pic_lines) {
                int lw, lh;
                SDL_RendererLogicalPresentation mode;
                SDL_GetRenderLogicalPresentation(ren, &lw, &lh, &mode);
                SDL_SetRenderLogicalPresentation(ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
                const float row = dst.h / pic_lines, band = row * (settings.crt == 1 ? 0.35f : 0.5f);
                static std::vector<SDL_FRect> lines;
                lines.clear();
                for (int y = 0; y < pic_lines; ++y) lines.push_back({dst.x, dst.y + (y + 1) * row - band, dst.w, band});
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 0, 0, 0, settings.crt == 1 ? 70 : 130);
                SDL_RenderFillRects(ren, lines.data(), int(lines.size()));
                SDL_SetRenderLogicalPresentation(ren, lw, lh, mode);
            }
        }
        if (tip && !info_page) {
            // Menu help: bottom of the right panel (under the heads / the body), at half
            // size (4x4 game pixels per letter), wrapped to the panel width.
            SDL_SetRenderScale(ren, 0.5f, 0.5f);
            std::vector<std::string> lines;
            {
                std::string word, line;
                const std::string all = std::string(tip) + " ";
                for (char ch : all) {
                    if (ch != ' ') { word += ch; continue; }
                    if (!line.empty() && line.size() + 1 + word.size() > 41) { lines.push_back(line); line.clear(); }
                    line += (line.empty() ? "" : " ") + word;
                    word.clear();
                }
                if (!line.empty()) lines.push_back(line);
            }
            const float h = float(lines.size()) * 10 + 6;
            SDL_FRect box{290, 398 - h, 340, h};
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 200);
            SDL_RenderFillRect(ren, &box);
            SDL_SetRenderDrawColor(ren, 255, 225, 120, 255);
            for (size_t i = 0; i < lines.size(); ++i) SDL_RenderDebugText(ren, 294, box.y + 4 + 10 * float(i), lines[i].c_str());
            SDL_SetRenderScale(ren, 1, 1);
        }
        if (replay_phase || slow_game_replay) {
            const bool padm = sb2::frontend_pad_active();
            const std::string hint =
                (padm ? sb2::frontend_pad_label(settings.pad_clip) : std::string(sb2::tr("Shift+F12", "Umschalt+F12"))) +
                sb2::tr(": save clip   ", ": Clip sichern   ") +
                (padm ? sb2::frontend_pad_label(settings.pad_fire) : std::string(sb2::tr("Fire/Esc", "Feuer/Esc"))) +
                sb2::tr(": skip", ": weiter");
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            // No banner at the top: the game's monitor already says who scored.
            // Bottom left, at half size, above the status bar.
            SDL_SetRenderScale(ren, 0.5f, 0.5f);
            const SDL_FRect b2{8, 2 * 182 - 14, float(hint.size() * 8 + 8), 13};
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 190);
            SDL_RenderFillRect(ren, &b2);
            SDL_SetRenderDrawColor(ren, 255, 225, 120, 255);
            SDL_RenderDebugText(ren, 12, b2.y + 3, hint.c_str());
            SDL_SetRenderScale(ren, 1, 1);
        }
        if (!osd_text.empty() && SDL_GetTicks() < osd_until && !replay_phase && !slow_game_replay) {
            // Drawn in the 320x200 game space; the debug font is 8x8 and ASCII only.
            const float w = float(osd_text.size() * 8 + 8);
            SDL_FRect box{4, 4, w, 14};
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 170);
            SDL_RenderFillRect(ren, &box);
            SDL_SetRenderDrawColor(ren, 230, 235, 255, 255);
            SDL_RenderDebugText(ren, 8, 7, osd_text.c_str());
        }
        if (!info_page) help_open = report_open = false; // closed by fire or Tab
        if (info_page && report_open && native_report) {
            // Match report in the game's look, 320x200 over the last match picture.
            if (!report_tex) {
                report_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, kViewW, kViewH);
                if (report_tex) SDL_SetTextureScaleMode(report_tex, SDL_SCALEMODE_NEAREST);
            }
            const bool padm = sb2::frontend_pad_active();
            const std::string hint =
                (padm ? sb2::frontend_pad_label(settings.pad_info) : std::string("TAB")) + sb2::tr(" NEXT   ", " WEITER   ") +
                (padm ? sb2::frontend_pad_label(settings.pad_fire) : std::string(sb2::tr("ESC", "ESC"))) +
                sb2::tr(" BACK TO THE GAME", " ZURUECK");
            sb2::draw_report_screen(report_px.data(), game_fonts, match_report.final_report(), info_page,
                                    m.framebuffer.data() + kViewY * amiga::kFbWidth + kViewX, amiga::kFbWidth,
                                    match_report.german, hint);
            if (report_tex) {
                SDL_UpdateTexture(report_tex, nullptr, report_px.data(), kViewW * 4);
                SDL_SetRenderLogicalPresentation(ren, kViewW, kViewH, SDL_LOGICAL_PRESENTATION_LETTERBOX);
                SDL_RenderTexture(ren, report_tex, nullptr, nullptr);
                SDL_SetRenderLogicalPresentation(ren, logical_w, kViewH, kScaleModes[scale_mode]);
            }
        } else if (info_page) {
            // Own 640x400 space so the tables fit; restored afterwards.
            SDL_SetRenderLogicalPresentation(ren, 640, 400, SDL_LOGICAL_PRESENTATION_LETTERBOX);
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 0, 0, 16, 235);
            SDL_FRect all{0, 0, 640, 400};
            SDL_RenderFillRect(ren, &all);
            SDL_SetRenderDrawColor(ren, 255, 210, 90, 255);
            const std::string head =
                help_open ? std::string("SPEEDBALL 2 - BRUTALLY ENHANCED   ") +
                                sb2::tr("F1/Esc/fire: back to the game", "F1/Esc/Feuer: zurueck zum Spiel")
                          : std::string(report_open ? sb2::tr("MATCH REPORT", "SPIELBERICHT")
                                                    : sb2::tr("CAREER INFO", "KARRIERE-INFO")) +
                                "  " + std::to_string(info_page) + "/" +
                                std::to_string(info_sections.size()) + "   " +
                                (sb2::frontend_pad_active()
                                     ? sb2::frontend_pad_label(settings.pad_info) + sb2::tr(": next page  ", ": weiter  ") +
                                           sb2::frontend_pad_label(settings.pad_fire) + sb2::tr(": back to the game",
                                                                                               ": zurueck zum Spiel")
                                     : std::string(sb2::tr("Tab: next page  Esc/fire: back to the game",
                                                           "Tab: weiter  Esc/Feuer: zurueck zum Spiel")));
            SDL_RenderDebugText(ren, 16, 12, head.c_str());
            float y = 34;
            bool first = true;
            for (const auto& full : info_sections[size_t(info_page - 1)]) {
                if (first) SDL_SetRenderDrawColor(ren, 140, 200, 255, 255);
                else SDL_SetRenderDrawColor(ren, 230, 235, 255, 255);
                // 78 columns fit (8 px font from x 16); longer lines wrap at a space,
                // the rest indented.
                std::string line = full;
                for (;;) {
                    constexpr size_t kCols = 78;
                    if (line.size() <= kCols) { SDL_RenderDebugText(ren, 16, y, line.c_str()); break; }
                    size_t cut = line.rfind(' ', kCols);
                    if (cut == std::string::npos || cut < 20) cut = kCols;
                    SDL_RenderDebugText(ren, 16, y, line.substr(0, cut).c_str());
                    y += 10;
                    const size_t rest = line.find_first_not_of(' ', cut);
                    line = rest == std::string::npos ? std::string() : "      " + line.substr(rest);
                    if (line.empty()) break;
                }
                y += first ? 14 : 10;
                first = false;
            }
            SDL_SetRenderLogicalPresentation(ren, logical_w, kViewH, kScaleModes[scale_mode]);
        }
        if (quit_dialog) {
            // "Quit the game?" over the dimmed menu, in the game's fonts (taken from the menu).
            const bool de = std::string(sb2::tr("en", "de")) == "de";
            const bool padm = sb2::frontend_pad_active();
            const std::string title = de ? "SPIEL VERLASSEN" : "QUIT THE GAME";
            const std::string yes = de ? "JA" : "YES", no = de ? "NEIN" : "NO";
            const std::string hint =
                padm ? sb2::frontend_pad_label(settings.pad_fire) + (de ? " BESTAETIGT   " : " CONFIRMS   ") +
                           sb2::frontend_pad_label(settings.pad_escape) + (de ? " ZURUECK" : " BACK")
                     : std::string(de ? "FEUER BESTAETIGT   ESC ZURUECK" : "FIRE CONFIRMS   ESC BACK");
            if (!report_tex) {
                report_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, kViewW, kViewH);
                if (report_tex) SDL_SetTextureScaleMode(report_tex, SDL_SCALEMODE_NEAREST);
            }
            if (report_tex && game_fonts.ok()) {
                using F = sb2::GameFonts;
                const uint32_t* src = m.framebuffer.data() + kViewY * amiga::kFbWidth + kViewX;
                for (int y = 0; y < kViewH; ++y)
                    for (int x = 0; x < kViewW; ++x)
                        report_px[size_t(y * kViewW + x)] = (src[y * amiga::kFbWidth + x] >> 2) & 0x3f3f3fu;
                const int bx = 24, by = 56, bw = kViewW - 48, bh = 92;
                for (int y = by; y < by + bh; ++y)
                    for (int x = bx; x < bx + bw; ++x) {
                        const bool edge = y == by || y == by + bh - 1 || x == bx || x == bx + bw - 1;
                        report_px[size_t(y * kViewW + x)] = edge ? 0x8890a8u : 0x080810u;
                    }
                auto center = [&](int y, const std::string& s, F::Font f) {
                    game_fonts.draw(report_px.data(), kViewW, kViewW, kViewH, (kViewW - F::width(s, f)) / 2, y, s, f);
                };
                center(by + 12, title, F::kMenu);
                // The choice: the chosen one orange between arrows like the menu's, the other white.
                for (int i = 0; i < 2; ++i) {
                    const std::string& w = i ? no : yes;
                    const bool chosen = (i == 0) == quit_yes;
                    const int cx = kViewW / 2 + (i ? 44 : -44), tw = F::width(w, F::kOrange), ty = by + 44;
                    game_fonts.draw(report_px.data(), kViewW, kViewW, kViewH, cx - tw / 2, ty, w,
                                    chosen ? F::kOrange : F::kWhite);
                    if (!chosen) continue;
                    for (int r = 0; r < 7; ++r) { // triangles pointing at the word, 7 lines high
                        const int len = 4 - std::abs(r - 3);
                        for (int k = 0; k < len; ++k) {
                            report_px[size_t((ty + r) * kViewW + cx - tw / 2 - 9 + k)] = 0xe0a040u;
                            report_px[size_t((ty + r) * kViewW + cx + tw / 2 + 8 - k)] = 0xe0a040u;
                        }
                    }
                }
                center(by + 72, hint, F::kGreen);
                SDL_UpdateTexture(report_tex, nullptr, report_px.data(), kViewW * 4);
                SDL_SetRenderLogicalPresentation(ren, kViewW, kViewH, SDL_LOGICAL_PRESENTATION_LETTERBOX);
                SDL_RenderTexture(ren, report_tex, nullptr, nullptr);
                SDL_SetRenderLogicalPresentation(ren, logical_w, kViewH, kScaleModes[scale_mode]);
            } else {
                // No game fonts (yet): the plain overlay font.
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 0, 0, 16, 220);
                SDL_FRect box{40, 70, 240, 60};
                SDL_RenderFillRect(ren, &box);
                const std::string line = title + "?   " + (quit_yes ? "[" + yes + "]  " + no : yes + "  [" + no + "]");
                SDL_SetRenderDrawColor(ren, 255, 225, 120, 255);
                SDL_RenderDebugText(ren, 160 - float(line.size()) * 4, 86, line.c_str());
                SDL_SetRenderDrawColor(ren, 230, 235, 255, 255);
                SDL_RenderDebugText(ren, 160 - float(hint.size()) * 4, 108, hint.c_str());
            }
        }
        if (test_shot && shot_at && test_tick == shot_at) {
            if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) {
                SDL_SaveBMP(sf, (std::string(test_shot) + std::to_string(test_tick) + "_f" + std::to_string(m.frame) + ".bmp").c_str());
                SDL_DestroySurface(sf);
            }
            if (const char* ro = SDL_getenv("SB2_TEST_RAM_OUT")) { // tests: chip RAM at each screenshot
                std::ofstream o(std::string(ro) + std::to_string(test_tick) + ".bin", std::ios::binary);
                o.write(reinterpret_cast<const char*>(m.ram.data()), std::streamsize(m.ram.size()));
            }
        }
        SDL_RenderPresent(ren);

        // Without vsync: pace to the PAL frame rate by sleeping.
        if (!settings.vsync) {
            next += frame_dt;
            double now = double(SDL_GetPerformanceCounter()) / freq;
            if (next > now) SDL_DelayPrecise(uint64_t((next - now) * 1e9));
            else if (now - next > 0.25) next = now; // fell far behind: resync
        }
    }

    store_save_disk(m);
    if (audio) SDL_DestroyAudioStream(audio);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    unload_game_module(mod);
    SDL_Quit();
    return 0;
}
