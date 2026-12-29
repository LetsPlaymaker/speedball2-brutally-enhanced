// Typed view of the game's career data in chip RAM (Amiga version, normalised
// image). Addresses come from the speedball2-re-amiga disassembly and were
// checked against the memory image. This is the base for Phase A2: reading
// (and later extending) league, squads, market and cash without touching the
// original game logic.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sb2::career {

// Memory map.
constexpr uint32_t kTeamTable = 0x7b50; // 16 team structs, 0x40 bytes each
constexpr uint32_t kTeamSize = 0x40;
constexpr int kTeams = 16;
constexpr uint32_t kMarket = 0x5c32;    // market players, 0x12 bytes each
constexpr uint32_t kMarketSize = 0x12;
constexpr int kMarketPlayers = 18;
constexpr uint32_t kSquadP1 = 0x5a64;   // team_info_table: 12 player pointers
constexpr uint32_t kSquadP2 = 0x5b3c;   // team_info_table_other
constexpr int kSquad = 12;
constexpr uint32_t kCashP1 = 0x1e2, kCashP2 = 0x1e4;
constexpr uint32_t kDivision[2] = {0x388a, 0x38aa}; // 8 team pointers each
// League points as the game awards them: 10 per win, 5 per draw, plus every
// point scored (checked after a scripted league round).

// Player attributes in the order the game shows them.
constexpr int kStats = 8;
extern const char* const kStatNames[kStats]; // AGR ATT DEF SPD THR POW STA INT

struct Player {
    std::string name;   // empty for the own squad (the game shows positions)
    uint8_t flags = 0;  // stats byte 0
    uint8_t kind = 0;   // stats byte 2
    std::array<uint8_t, kStats> stats{};
    uint32_t addr = 0;  // address of the player struct
};

struct Team {
    std::string name, short_name;
    uint16_t played = 0, won = 0, drawn = 0, lost = 0, points_for = 0, points_against = 0, league_points = 0;
    uint8_t placing = 0, old_placing = 0;
    std::array<uint8_t, 8> defense{}, midfield{}, attack{}, substitutes{}, full_team{};
    int division = 0;   // 1 or 2
    uint32_t addr = 0;
    // Ratings as the fixture screen shows them (mean of the 8 values).
    static int mean(const std::array<uint8_t, 8>& v) { int s = 0; for (uint8_t x : v) s += x; return s / 8; }
};

// Decodes a game string (leading control bytes skipped, the game's digit glyphs
// '[' '\' ']' ... mapped back to '0' '1' '2' ...).
std::string game_string(const std::vector<uint8_t>& ram, uint32_t addr, int prefix = 0);

std::vector<Team> teams(const std::vector<uint8_t>& ram);
// One division, current standing: league points, then point difference, then points for.
std::vector<Team> standings(const std::vector<uint8_t>& ram, int division);
std::vector<Player> market(const std::vector<uint8_t>& ram);
std::vector<Player> squad(const std::vector<uint8_t>& ram, int side); // 0 = player 1
uint16_t cash(const std::vector<uint8_t>& ram, int side);

// Human-readable report (league by placing, squads, market).
std::string report(const std::vector<uint8_t>& ram, bool german = false);

// --- Endless league (Phase A2, opt-in) ---------------------------------------
// The original league ends after the first season in division 1 and when
// promotion from division 2 is missed. This patch replaces the season-end
// decision in game_league (0x9408, 38 bytes) with: play-off (7th of div 1 vs
// 2nd of div 2), promotion/relegation (8th <-> 9th), the champion screen if
// Brutal Deluxe won division 1, then always "NEW SEASON". All routines called
// are the game's own. Returns false (and changes nothing) if the bytes there
// are not the expected original ones.
bool apply_endless_league(std::vector<uint8_t>& mem);
// Career cup (Enhanced): after every league season, before "NEW SEASON", the
// 16 league teams play the game's own cup (4 knock-out rounds, two legs, the
// game's cup screens and trophy) - without the cup mode's cash doubling and
// without resetting cash or market. A 384-byte routine goes into the unused chip
// RAM gap below the status bar and is called from the endless league patch's
// spare bytes. Needs apply_endless_league first; false (nothing changed) otherwise.
bool apply_career_cup(std::vector<uint8_t>& mem);

// --- Season history ----------------------------------------------------------
constexpr int kSeasonMatches = 14; // 2 x 7 rounds, every team plays every other twice

struct SeasonRecord {
    std::vector<Team> division[2]; // final standings
};

// Watches RAM (a few times per second is enough) and reports each completed
// season once: it keeps the table after every complete round (all teams have
// played equally often) and reports the last one when the next season starts,
// i.e. the final table before play-off and promotion change the divisions.
class SeasonWatcher {
public:
    // Seasons with fewer matches (abandoned games) are not reported. Tests lower it.
    int min_matches = kSeasonMatches;
    // Returns true when a season has just been completed (record filled).
    bool update(const std::vector<uint8_t>& ram, SeasonRecord& record);
private:
    SeasonRecord last_;
    int last_round_ = 0;
};

// --- Market renewal (Enhanced, with the endless league) ----------------------
// The original takes a bought player off the market for good (change_time -1) and
// drops the squad player he replaced, so over many seasons the market runs dry.
// At season end every bought slot gets the name of a player no longer in use
// (the one let go) with slightly changed values and a new turn on the market.
// Uses only the game's own 30-name table, so save disks keep their format.
// Returns one line per returning player.
std::vector<std::string> renew_market(std::vector<uint8_t>& ram, int season, bool german);

// --- Team tactic (Enhanced) ----------------------------------------------------
// Every field player sprite carries the zone the AI keeps him in without the ball
// (+0x36 x_min, +0x38 x_max, +0x3a y_min, +0x3c y_max). The original uses three
// fixed bands along the pitch (defence, midfield, attack; mirrored for the team
// playing down) and swaps them between the teams when they change ends.
// apply_tactic writes, for both teams, the original band of each player's group
// and direction, and for Brutal Deluxe (player 1) the band of the chosen tactic.
// Balanced (0) changes nothing; it is not called then. Only the y bands change.
enum class Tactic { Balanced = 0, Attacking = 1, Defensive = 2 };
constexpr int kTactics = 3;
const char* tactic_name(Tactic t, bool german);
// Returns true if the sprite tables look like a running match (and zones were set).
bool apply_tactic(std::vector<uint8_t>& ram, Tactic t);

// --- League evolution (opt-in, with the endless league) -----------------------
// Each team's defense/midfield/attack/substitutes entries are 8 attribute values
// (AGR..INT) that the game copies to the 3 players of that group before a match
// (populate_opposition_player_stats). At each new season every computer team
// improves a little (0..6 per value, +1 in division 2), capped at 250, so the
// endless league keeps up with a Brutal Deluxe trained in the gym. Deterministic
// per season. Returns the average increase per value.
double evolve_league(std::vector<uint8_t>& ram, int season);

// --- Player statistics ---------------------------------------------------------
// Per-match statistics live in the 9 player sprites of each side
// (sprites_table_player_1/2 at 0x6bda/0x6bfe, sprite+0x5c -> stats block of the
// squad member). Bytes, checked against the game's STATISTICS screen:
// +0x3e time in possession, +0x3f goals, +0x40 successful tackles,
// +0x41 saves (counted for the first sprite = goalkeeper), +0x42 substitutions.
constexpr uint32_t kSpritesP1 = 0x6bda, kSpritesP2 = 0x6bfe;
constexpr int kFieldSprites = 9;

struct PlayerTally {
    std::string name;
    int matches = 0, goals = 0, tackles = 0, saves = 0, possession = 0;
};

// Statistics of side 0 (Brutal Deluxe in a league game) for the match that just ended.
std::vector<PlayerTally> match_tallies(const std::vector<uint8_t>& ram);

// Reports Brutal Deluxe's finished league matches: true once per match (when the
// game adds it to the table), with the per-player numbers of that match.
class MatchWatcher {
public:
    bool update(const std::vector<uint8_t>& ram, std::vector<PlayerTally>& match);
private:
    int last_played_ = -1;
};

// Adds a match to career totals (by player name).
void add_tallies(std::vector<PlayerTally>& totals, const std::vector<PlayerTally>& match);
// Text file: one "name;matches;goals;tackles;saves;possession" line per player.
std::vector<PlayerTally> parse_tallies(const std::string& text);
std::string format_tallies(const std::vector<PlayerTally>& totals);
// Overlay page lines, best scorers first.
std::vector<std::string> tally_page(std::vector<PlayerTally> totals, bool german);

// One line per season for the history file / overlay.
std::string season_line(const SeasonRecord& r, int season, bool german);

// --- Squad ageing and youth (Enhanced) -------------------------------------------
// Ages live outside the game (career_squad.txt); the game only has the attribute
// bytes, which develop_squad changes between seasons: young players grow, players
// past 30 decline, at 35 a player retires and a youth player (17-18, about 70 % of
// his values, "NAME II") takes his squad slot.
struct SquadMember {
    std::string name;   // game name of the slot
    int age = 0;
    int generation = 1; // 2 = first youth player in this slot ("II"), ...
    int contract = 0;   // seasons left on the contract (0 = not set yet)
    std::string display() const; // "GORDON", "GORDON II", ...
};
// Contracts (Enhanced, with the budget): at season end every contract runs one
// season down; an expiring one is renewed for 3 seasons for a signing fee of
// 100 + a quarter of the player's value (taken from the cash). If the cash is
// short, the player leaves and a youth player takes the squad slot. Returns
// report lines; `paid` receives the total of all fees.
std::vector<std::string> renew_contracts(std::vector<uint8_t>& ram, std::vector<SquadMember>& roster, int season,
                                         bool german, int& paid);
int signing_fee(const std::vector<uint8_t>& ram, const std::string& name);
// Adds members for squad players not known yet (new game, transfers), ages from the name.
void sync_roster(const std::vector<uint8_t>& ram, std::vector<SquadMember>& roster);
// Season end: everyone one year older, attributes develop. Returns report lines.
std::vector<std::string> develop_squad(std::vector<uint8_t>& ram, std::vector<SquadMember>& roster, int season,
                                       bool german);
// Text file: "name;age;generation" per line.
std::vector<SquadMember> parse_roster(const std::string& text);
std::string format_roster(const std::vector<SquadMember>& roster);
// --- Player history per season (Enhanced) ------------------------------------------
// One row per player and season; the season's numbers are the career totals
// minus everything recorded for earlier seasons.
struct SeasonRow {
    int season = 0;
    PlayerTally t;   // that season's numbers (t.name = game name)
    int age = 0;     // age during the season (0 = unknown)
    int average = 0; // attribute average at season end
};
std::vector<SeasonRow> season_rows(const std::vector<uint8_t>& ram, int season, const std::vector<PlayerTally>& totals,
                                   const std::vector<SeasonRow>& earlier, const std::vector<SquadMember>& roster);
// Text file: "season;name;matches;goals;tackles;saves;possession;age;average" per line.
std::vector<SeasonRow> parse_season_rows(const std::string& text);
std::string format_season_rows(const std::vector<SeasonRow>& rows);
// Overlay page: records and the current squad's last seasons.
std::vector<std::string> history_page(const std::vector<uint8_t>& ram, const std::vector<SeasonRow>& rows, bool german);

// --- Budget (Enhanced) -------------------------------------------------------------
// Player value as the game computes it (get_player_value): per attribute
// (value - 100) / 10 steps times that attribute's gym price (upgrades_table).
int player_value(const std::vector<uint8_t>& ram, uint32_t stats_block);
// Wages for one league match: 1/25 of the own squad's total value.
int squad_wages(const std::vector<uint8_t>& ram);
// Season-end prize money for Brutal Deluxe's final placing (division 1 or 2, place 1..8).
int prize_money(int division, int place);
// Adds (or with a negative amount takes) cash for player 1, kept within 0..60000.
// Returns the new balance.
int change_cash(std::vector<uint8_t>& ram, int amount);

// Overlay page: squad with ages and attributes.
std::vector<std::string> squad_page(const std::vector<uint8_t>& ram, const std::vector<SquadMember>& roster, bool german);

} // namespace sb2::career
