// Match report (both modes): statistics of a finished match, read from the game's
// memory while it runs. Nothing is written to the game, so Classic stays the
// original; the report is only shown on top (info overlay) and never saved.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sb2::career {

class MatchReport {
public:
    // Call once per emulated frame. `in_match`: the match screen is displayed
    // (sb2::is_match_display). Returns true once when a match has just ended with
    // the final whistle (not when it was quit); the report is then ready.
    bool update(const std::vector<uint8_t>& ram, bool in_match);

    // Starts afresh, e.g. after loading a state or rewinding.
    void reset() { tracking_ = false; }

    bool has_report() const { return !last_.empty(); }
    // The last report as data, for a screen of its own (short upper-case labels).
    struct Final {
        struct Row { std::string label, a, b; };
        struct Player { std::string name; int goals = 0, tackles = 0, saves = 0, share = -1; };
        struct Event { std::string clock; int team = 0; std::string who; bool injury = false; };
        std::string team[2];
        int points[2] = {};
        std::vector<Row> rows;
        std::string mvp;
        int mvp_team = -1;
        std::vector<Event> events;
        std::vector<Player> players[2];
    };
    const Final& final_report() const { return final_; }
    // Overlay pages (each a list of lines, the first a heading), at most 78 columns.
    const std::vector<std::vector<std::string>>& pages() const { return last_; }
    // Goals seen so far in the running match, per side (0 = player 1's team).
    int goals_seen(int team) const {
        int n = 0;
        for (const auto& e : events_) n += !e.injury && e.team == team;
        return n;
    }
    // The second side is a human squad (own player names), so both are players.
    bool two_players() const { return two_names_; }
    const std::string& team_name(int team) const { return side_[team].name; }
    // One line for the log.
    const std::string& summary() const { return summary_; }

    bool german = false;

private:
    struct Event { int clock; int team; int player; bool injury; };
    struct Player {
        uint32_t block = 0;   // the game's stats block of this player
        std::string name;
        int slot = 0;         // squad slot when first seen (computer teams: shown as number)
        int goals = 0, tackles = 0, saves = 0;
        uint64_t ball = 0;    // frames with the ball
    };
    struct Side {
        std::string name;
        int points = 0, goals = 0, saves = 0, tackles = 0, bonus = 0, opp_half = 0;
        uint64_t possession = 0; // frames with the ball
        int injuries = 0;        // own players injured
        std::vector<Player> players;
    };

    bool tracking_ = false;
    bool two_names_ = false; // the second side has its own player names (two players)
    int half_ = 0, seconds_ = 0;
    uint32_t injured_ = 0;
    int base_[2][9][3] = {};     // per sprite: goals, tackles, saves counted so far
    bool first_sample_ = true;
    uint64_t frames_ = 0;
    Side side_[2];
    std::vector<Event> events_;
    std::vector<std::vector<std::string>> last_;
    Final final_;
    std::string summary_;

    void start(const std::vector<uint8_t>& ram);
    void sample(const std::vector<uint8_t>& ram);
    void build();
    std::string clock_text(int clock) const;
    std::string player_name(int team, int player) const;
    int player_index(const std::vector<uint8_t>& ram, int team, uint32_t sprite);
};

} // namespace sb2::career
