#include "match_report.h"

#include "career.h"

#include <algorithm>
#include <cstdio>

namespace sb2::career {

namespace {

// Game addresses (Amiga version, see reference/speedball2-re-amiga/symbols.md).
constexpr uint32_t kMatchSeconds = 0x176;   // byte: seconds left in the half, 90..0
constexpr uint32_t kMatchHalf = 0x178;      // byte: 0 first half, 1 second half
constexpr uint32_t kWithBall = 0x1ba;       // long: sprite holding the ball, 0 = none
constexpr uint32_t kInjured = 0x1be;        // long: sprite lying injured, 0 = none
constexpr uint32_t kOurTeam = 0x1c2, kOtherTeam = 0x1c6; // long: team structs
constexpr uint32_t kScore[2] = {0x52a0, 0x52a2};        // word: points
constexpr uint32_t kBonus[2] = {0x52a4, 0x52a6};        // word: bonus points
constexpr uint32_t kOppHalf[2] = {0x52ac, 0x52ae};      // word: seconds in the opponents' half
constexpr uint32_t kSprites[2] = {kSpritesP1, kSpritesP2};
constexpr uint32_t kSquadTable[2] = {kSquadP1, 0x5b3c};

uint8_t rb(const std::vector<uint8_t>& r, uint32_t a) { return a < r.size() ? r[a] : 0; }
uint16_t rw(const std::vector<uint8_t>& r, uint32_t a) { return uint16_t(rb(r, a) << 8 | rb(r, a + 1)); }
uint32_t rl(const std::vector<uint8_t>& r, uint32_t a) { return (uint32_t(rw(r, a)) << 16 | rw(r, a + 2)) & 0xffffff; }

std::string pad_right(std::string s, size_t n) {
    if (s.size() > n) s.resize(n);
    return s + std::string(n - s.size(), ' ');
}
std::string pad_left(const std::string& s, size_t n) { return s.size() >= n ? s : std::string(n - s.size(), ' ') + s; }

} // namespace

std::string MatchReport::clock_text(int clock) const {
    // Game clock: two halves of 90 game seconds.
    char buf[24];
    std::snprintf(buf, sizeof buf, "%s %d:%02d", clock >= 90 ? (german ? "2.HZ" : "2ND") : (german ? "1.HZ" : "1ST"),
                  (clock >= 90 ? clock - 90 : clock) / 60, (clock >= 90 ? clock - 90 : clock) % 60);
    return buf;
}

std::string MatchReport::player_name(int team, int player) const {
    const auto& pl = side_[team].players;
    if (player < 0 || player >= int(pl.size())) return "?";
    if (team == 0 || two_names_) return pl[size_t(player)].name;
    // Computer teams have no player names of their own (the game reuses the squad's).
    const int slot = pl[size_t(player)].slot;
    if (slot == 0) return german ? "TORWART" : "KEEPER";
    return std::string(german ? "SPIELER " : "PLAYER ") + std::to_string(slot + 1);
}

int MatchReport::player_index(const std::vector<uint8_t>& r, int team, uint32_t sprite) {
    // A sprite keeps its stats block for the whole match; a substitute takes over the
    // block (the game moves the squad entries and zeroes the sprite's counters). So a
    // player is the block together with the name of the squad entry now using it.
    const uint32_t block = rl(r, sprite + 0x5c);
    std::string name = "?";
    int slot = 99;
    for (int i = 0; i < 12; ++i) {
        const uint32_t e = rl(r, kSquadTable[team] + uint32_t(i) * 4);
        if (rl(r, e) != block) continue;
        slot = i;
        if (rl(r, e + 4)) name = game_string(r, rl(r, e + 4));
        break;
    }
    auto& pl = side_[team].players;
    for (size_t i = 0; i < pl.size(); ++i)
        if (pl[i].block == block && pl[i].name == name) return int(i);
    Player p;
    p.block = block;
    p.name = name;
    p.slot = slot;
    pl.push_back(p);
    return int(pl.size() - 1);
}

void MatchReport::start(const std::vector<uint8_t>& r) {
    tracking_ = true;
    first_sample_ = true;
    frames_ = 0;
    events_.clear();
    injured_ = rl(r, kInjured);
    std::vector<std::string> names[2];
    for (int t = 0; t < 2; ++t) {
        side_[t] = Side{};
        const uint32_t team = rl(r, t ? kOtherTeam : kOurTeam);
        side_[t].name = team ? game_string(r, rl(r, team), 2) : "";
        if (side_[t].name.empty()) side_[t].name = t ? (german ? "SPIELER 2" : "PLAYER 2") : (german ? "SPIELER 1" : "PLAYER 1");
        for (int i = 0; i < 12; ++i) {
            const uint32_t e = rl(r, kSquadTable[t] + uint32_t(i) * 4);
            names[t].push_back(rl(r, e + 4) ? game_string(r, rl(r, e + 4)) : "");
        }
        std::sort(names[t].begin(), names[t].end());
        // Counted from zero: a match picked up later (loaded state) keeps what the game has.
        for (auto& b : base_[t])
            for (int& v : b) v = 0;
    }
    // A computer team carries copies of the squad's names; only a second human squad differs.
    two_names_ = names[0] != names[1];
    if (side_[0].name == side_[1].name) side_[1].name += " (2)";
}

void MatchReport::sample(const std::vector<uint8_t>& r) {
    ++frames_;
    half_ = rb(r, kMatchHalf);
    seconds_ = rb(r, kMatchSeconds);
    const int clock = half_ >= 2 ? 180 : std::clamp(half_ * 90 + (90 - seconds_), 0, 180);
    const uint32_t ball = rl(r, kWithBall), injured = rl(r, kInjured);
    for (int t = 0; t < 2; ++t) {
        Side& s = side_[t];
        s.points = rw(r, kScore[t]);
        s.bonus = rw(r, kBonus[t]);
        s.opp_half = rw(r, kOppHalf[t]);
        for (int k = 0; k < kFieldSprites; ++k) {
            const uint32_t sp = rl(r, kSprites[t] + uint32_t(k) * 4);
            if (!sp) continue;
            const int idx = player_index(r, t, sp);
            Player& p = s.players[size_t(idx)];
            // The game's counters on the sprite: goals, tackles, saves (keeper only).
            const int cur[3] = {rb(r, sp + 0x3f), rb(r, sp + 0x40), k == 0 ? rb(r, sp + 0x41) : 0};
            int add[3];
            for (int c = 0; c < 3; ++c) {
                add[c] = cur[c] >= base_[t][k][c] ? cur[c] - base_[t][k][c] : cur[c]; // reset: counts anew
                base_[t][k][c] = cur[c];
            }
            p.goals += add[0];
            p.tackles += add[1];
            p.saves += add[2];
            s.goals += add[0];
            s.tackles += add[1];
            s.saves += add[2];
            if (!first_sample_)
                for (int g = 0; g < add[0]; ++g) events_.push_back({clock, t, idx, false});
            if (ball == sp) {
                ++s.possession;
                ++p.ball;
            }
            if (injured == sp && injured != injured_) {
                ++s.injuries;
                events_.push_back({clock, t, idx, true});
            }
        }
    }
    injured_ = injured;
    first_sample_ = false;
}

bool MatchReport::update(const std::vector<uint8_t>& r, bool in_match) {
    if (in_match) {
        if (!tracking_) start(r);
        sample(r);
        return false;
    }
    if (!tracking_) return false;
    tracking_ = false;
    // Final whistle: the game moves on to "half 2" (clock back at 90) before it leaves
    // the match screen. Anything else was quit or interrupted.
    if (half_ < 2 || frames_ < 50) return false;
    build();
    return true;
}

void MatchReport::build() {
    const bool de = german;
    const Side& a = side_[0];
    const Side& b = side_[1];
    std::vector<std::string> p1;
    p1.push_back(std::string(de ? "SPIELBERICHT   " : "MATCH REPORT   ") + a.name + "  " + std::to_string(a.points) + " : " +
                 std::to_string(b.points) + "  " + b.name);
    auto row = [&](const char* en, const char* ge, const std::string& x, const std::string& y) {
        p1.push_back(pad_right(de ? ge : en, 30) + pad_left(x, 16) + pad_left(y, 18));
    };
    p1.push_back(pad_right("", 30) + pad_left(a.name.substr(0, 15), 16) + pad_left(b.name.substr(0, 17), 18));
    const uint64_t ball = a.possession + b.possession;
    auto pct = [&](uint64_t v) { return ball ? std::to_string(int((v * 100 + ball / 2) / ball)) + " %" : std::string("-"); };
    row("Points", "Punkte", std::to_string(a.points), std::to_string(b.points));
    row("Goals", "Tore", std::to_string(a.goals), std::to_string(b.goals));
    row("Shots at goal", "Torschuesse", std::to_string(a.goals + b.saves), std::to_string(b.goals + a.saves));
    row("Saves", "Paraden", std::to_string(a.saves), std::to_string(b.saves));
    row("Successful tackles", "Erfolgreiche Tacklings", std::to_string(a.tackles), std::to_string(b.tackles));
    row("Ball possession", "Ballbesitz", pct(a.possession), pct(b.possession));
    row("Time in opponents' half", "Zeit in gegn. Haelfte", std::to_string(a.opp_half) + " s",
        std::to_string(b.opp_half) + " s");
    row("Bonus points", "Bonuspunkte", std::to_string(a.bonus), std::to_string(b.bonus));
    row("Players injured", "Verletzte Spieler", std::to_string(a.injuries), std::to_string(b.injuries));

    // Player of the match: goals, tackles, saves and time on the ball, both teams.
    int best_t = -1, best_s = -1;
    double best = -1;
    for (int t = 0; t < 2; ++t)
        for (size_t i = 0; i < side_[t].players.size(); ++i) {
            const Player& p = side_[t].players[i];
            const double ball_share = ball ? 100.0 * double(p.ball) / double(ball) : 0;
            const double v = p.goals * 10.0 + p.tackles * 4.0 + p.saves * 5.0 + ball_share / 2;
            if (v > best) { best = v; best_t = t; best_s = int(i); }
        }
    p1.push_back("");
    if (best_t >= 0)
        p1.push_back(std::string(de ? "Spieler des Spiels: " : "Player of the match: ") + player_name(best_t, best_s) + " (" +
                     side_[best_t].name + ")");

    p1.push_back("");
    p1.push_back(de ? "Tore und Verletzungen:" : "Goals and injuries:");
    if (events_.empty()) p1.push_back(de ? "  keine" : "  none");
    // Room for 34 lines per page; the rest goes on with the players page.
    const size_t room = p1.size() < 34 ? 34 - p1.size() : 0;
    std::vector<std::string> ev;
    for (const auto& e : events_) {
        const std::string who = player_name(e.team, e.player);
        ev.push_back("  " + clock_text(e.clock) + "  " + pad_right(side_[e.team].name, 16) +
                     (e.injury ? (de ? "verletzt: " : "injured: ") : (de ? "Tor: " : "goal: ")) + who);
    }
    for (size_t i = 0; i < ev.size() && i < room; ++i) p1.push_back(ev[i]);

    std::vector<std::string> p2;
    p2.push_back(de ? "SPIELBERICHT - SPIELER" : "MATCH REPORT - PLAYERS");
    for (size_t i = room; i < ev.size(); ++i) p2.push_back(ev[i]);
    for (int t = 0; t < 2; ++t) {
        p2.push_back("");
        p2.push_back(pad_right(side_[t].name, 22) + (de ? "  Tore  Tacklings  Paraden  Ballbesitz"
                                                      : "  Goals   Tackles    Saves  On the ball"));
        std::vector<int> order;
        for (size_t i = 0; i < side_[t].players.size(); ++i) order.push_back(int(i));
        std::stable_sort(order.begin(), order.end(),
                         [&](int x, int y) { return side_[t].players[size_t(x)].slot < side_[t].players[size_t(y)].slot; });
        for (int i : order) {
            const Player& p = side_[t].players[size_t(i)];
            const uint64_t team_ball = side_[t].possession;
            const std::string share = team_ball ? std::to_string(int((p.ball * 100 + team_ball / 2) / team_ball)) + " %" : "-";
            p2.push_back("  " + pad_right(player_name(t, i), 20) + pad_left(std::to_string(p.goals), 7) +
                         pad_left(std::to_string(p.tackles), 11) + pad_left(std::to_string(p.saves), 9) +
                         pad_left(share, 13));
        }
    }
    p2.push_back("");
    p2.push_back(de ? "Ballbesitz je Spieler: Anteil am Ballbesitz des eigenen Teams."
                    : "On the ball: share of the own team's possession.");

    last_ = {p1, p2};

    // The same as data.
    Final f;
    for (int t = 0; t < 2; ++t) {
        f.team[t] = side_[t].name;
        f.points[t] = side_[t].points;
    }
    auto frow = [&](const char* en, const char* ge, const std::string& x, const std::string& y) {
        f.rows.push_back({de ? ge : en, x, y});
    };
    frow("GOALS", "TORE", std::to_string(a.goals), std::to_string(b.goals));
    frow("SHOTS AT GOAL", "TORSCHUESSE", std::to_string(a.goals + b.saves), std::to_string(b.goals + a.saves));
    frow("SAVES", "PARADEN", std::to_string(a.saves), std::to_string(b.saves));
    frow("TACKLES", "TACKLINGS", std::to_string(a.tackles), std::to_string(b.tackles));
    frow("POSSESSION", "BALLBESITZ", pct(a.possession), pct(b.possession));
    frow("IN OPP HALF", "IN GEGN HAELFTE", std::to_string(a.opp_half) + " S", std::to_string(b.opp_half) + " S");
    frow("BONUS POINTS", "BONUSPUNKTE", std::to_string(a.bonus), std::to_string(b.bonus));
    frow("INJURED", "VERLETZTE", std::to_string(a.injuries), std::to_string(b.injuries));
    if (best_t >= 0) {
        f.mvp = player_name(best_t, best_s);
        f.mvp_team = best_t;
    }
    for (const auto& e : events_) f.events.push_back({clock_text(e.clock), e.team, player_name(e.team, e.player), e.injury});
    for (int t = 0; t < 2; ++t) {
        std::vector<int> order;
        for (size_t i = 0; i < side_[t].players.size(); ++i) order.push_back(int(i));
        std::stable_sort(order.begin(), order.end(),
                         [&](int x, int y) { return side_[t].players[size_t(x)].slot < side_[t].players[size_t(y)].slot; });
        for (int i : order) {
            const Player& p = side_[t].players[size_t(i)];
            const uint64_t team_ball = side_[t].possession;
            f.players[t].push_back({player_name(t, i), p.goals, p.tackles, p.saves,
                                    team_ball ? int((p.ball * 100 + team_ball / 2) / team_ball) : -1});
        }
    }
    final_ = std::move(f);
    summary_ = "match report: " + a.name + " " + std::to_string(a.points) + " : " + std::to_string(b.points) + " " + b.name +
               ", goals " + std::to_string(a.goals) + ":" + std::to_string(b.goals) + ", events " +
               std::to_string(events_.size());
}

} // namespace sb2::career
