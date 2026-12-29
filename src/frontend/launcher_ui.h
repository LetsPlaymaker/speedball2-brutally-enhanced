// Launcher screen inside speedball2: lets the player pick their disk image and
// builds the native game module from it (see launcher/builder.h).
#pragma once

#include "launcher/builder.h"

#include <SDL3/SDL.h>

#include <string>
#include <vector>

namespace sb2 {

enum class LauncherStart {
    NeedDisk,  // no usable disk installed yet
    Build,     // disk installed, game module missing or out of date: build right away
    Menu,      // everything ready, opened on request (--setup)
};

enum class LauncherOutcome { Play, Quit, Back };

// Classic: the unchanged Amiga game (only comfort around it: display, sound,
// input, save states). Enhanced: the Phase A2 career features on top.
enum class GameMode { Classic, Enhanced };

// An Enhanced on/off option shown on the launcher's option page.
struct LauncherOption {
    const char* en;
    const char* de;
    const char* help_en;
    const char* help_de;
    int value = 1;
    int needs = -1; // index of an option that must be on for this one to work
    int needs2 = -1; // a second one
};

// Shared with the game loop so gamepads opened here stay open.
void frontend_pad_event(const SDL_Event& ev);
bool frontend_pad_confirm(const SDL_Event& ev); // "A"/Start pressed
// Last device used (gamepad or keyboard/mouse): texts show matching buttons.
void frontend_note_input(const SDL_Event& ev);
bool frontend_pad_active();
// Button name as printed on the connected pad (A, Cross, LB, L1, ...).
std::string frontend_pad_label(SDL_GamepadButton b);
std::string frontend_pad_label(const std::vector<SDL_GamepadButton>& list);

// Team colours (both modes, only the picture): the game's two team colours ($27C blue,
// player 1, and $C53 red) are replaced in the output. The player picks the own colour;
// a computer opponent gets one of its own per team (never the own or a similar one).
struct TeamColor { uint32_t rgb; const char* en; const char* de; };
extern const TeamColor kTeamColors[];
extern const int kTeamColorCount;
bool team_colors_similar(int a, int b);
// Next (dir 1) or previous (-1) colour in display order; -1 = original.
int step_team_color(int index, int dir);
// Colour for a computer team (key: the team's address in the game) next to `own`.
int team_color_for_opponent(int own, uint32_t key);
// Which parts of the armour take the team colour (sb2::ArmorPart bits), in the order
// the launcher (key R) and the game (Ctrl+F4) step through them.
struct ArmorChoice { int parts; const char* en; const char* de; };
extern const ArmorChoice kArmorChoices[];
extern const int kArmorChoiceCount;
int next_armor_choice(int parts);
const ArmorChoice& armor_choice(int parts);
// German umlauts spelled out (the debug font is ASCII only).
std::string frontend_ascii(const std::string& s);

// `disk` is the image to build from for LauncherStart::Build.
// `mode` comes in preselected (last choice) and returns the player's choice.
// `skip_intro`, `smooth` and `camera` (0 original, 1 wider, 2 widest) can be switched
// on the game choice screen, as can `speed` (game speed in percent, 80-120).
// `language`: 0 system, 1 German, 2 English (button / key L; applied at once).
// Without `enhanced_available` only Classic is offered (v1.0).
LauncherOutcome run_launcher(SDL_Window* win, SDL_Renderer* ren, const BuildPaths& paths, LauncherStart start,
                             const std::filesystem::path& disk, const std::string& note, GameMode& mode,
                             std::vector<LauncherOption>& options, int& skip_intro, int& smooth, int& camera,
                             int& speed, int& team_colors, // 0 off, else own colour + 1
                             int& armor_parts, int& stereo, int& difficulty,
                             int& language,
                             bool enhanced_available);

// Career screen (Enhanced), shown after START: where the career stands (from the
// career files), the team tactic to choose, and how to go on in the game.
struct CareerHub {
    std::vector<std::string> status; // seasons, last results, cash
    std::vector<std::string> squad;  // one line per player
    bool fresh = true;               // no career files yet
};
// Play: on to the game; Back: back to the game choice; Quit: window closed.
LauncherOutcome run_career_hub(SDL_Window* win, SDL_Renderer* ren, const CareerHub& hub, int& tactic);

} // namespace sb2
