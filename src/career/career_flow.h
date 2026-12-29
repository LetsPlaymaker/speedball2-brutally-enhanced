// Enhanced career flow: what happens after every counted match and at every
// season end. Used by the game (speedball2) and the headless test runner, so
// both run exactly the same code. File handling for the career files is here too.
#pragma once

#include "career.h"

#include <filesystem>
#include <string>
#include <vector>

namespace sb2::career {

struct CareerOptions {
    bool development = true; // player ages, youth, retirement
    bool budget = true;      // wages, prize money
    bool contracts = true;   // signing fees (only with budget)
    bool evolution = true;   // computer teams grow
    bool market = true;      // bought market players are replaced (renew_market)
    bool german = false;
};

// Everything the career keeps outside the game's memory.
struct CareerState {
    std::vector<PlayerTally> totals;         // career_players.txt
    std::vector<SeasonRow> seasons;          // career_seasons.txt
    std::vector<SquadMember> roster;         // career_squad.txt
    std::vector<std::string> history;        // career_history.txt (one line per season)
    std::vector<std::string> development;    // career_development.txt
    std::vector<std::string> finance;        // career_finance.txt
};

CareerState load_career(const std::filesystem::path& dir);
void save_career(const std::filesystem::path& dir, const CareerState& state);

struct SeasonEndResult {
    int season = 0;          // number of the season just archived
    int prize = 0, fees = 0; // money in / out
    double evolution = 0;    // average league growth per value
    int market = 0;          // players back on the transfer market
    std::vector<std::string> summary; // season review page (title first)
    std::vector<std::string> log; // diagnostics
};
// Season end (the SeasonWatcher fired with `rec`): archive, history rows,
// development, prize money, contracts, league evolution - in that order.
SeasonEndResult on_season_end(std::vector<uint8_t>& ram, CareerState& state, const SeasonRecord& rec,
                              const CareerOptions& opt);
// A match was counted (the MatchWatcher fired): tallies and wages. Returns the wages paid.
int on_match(std::vector<uint8_t>& ram, CareerState& state, const std::vector<PlayerTally>& match,
             const CareerOptions& opt);

} // namespace sb2::career
