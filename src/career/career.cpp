#include "career.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace sb2::career {

const char* const kStatNames[kStats] = {"AGR", "ATT", "DEF", "SPD", "THR", "POW", "STA", "INT"};

namespace {

uint8_t b(const std::vector<uint8_t>& r, uint32_t a) { return a < r.size() ? r[a] : 0; }
uint16_t w(const std::vector<uint8_t>& r, uint32_t a) { return uint16_t(b(r, a) << 8 | b(r, a + 1)); }
uint32_t l(const std::vector<uint8_t>& r, uint32_t a) { return uint32_t(w(r, a)) << 16 | w(r, a + 2); }

template <size_t N> std::array<uint8_t, N> bytes(const std::vector<uint8_t>& r, uint32_t a) {
    std::array<uint8_t, N> out{};
    for (size_t i = 0; i < N; ++i) out[i] = b(r, a + uint32_t(i));
    return out;
}

Player read_player(const std::vector<uint8_t>& r, uint32_t addr) {
    Player p;
    p.addr = addr;
    const uint32_t st = l(r, addr) & 0xffffff, nm = l(r, addr + 4) & 0xffffff;
    if (nm) p.name = game_string(r, nm);
    p.flags = b(r, st);
    p.kind = b(r, st + 2);
    p.stats = bytes<kStats>(r, st + 3);
    return p;
}

} // namespace

std::string game_string(const std::vector<uint8_t>& ram, uint32_t addr, int prefix) {
    std::string s;
    uint32_t a = (addr & 0xffffff) + uint32_t(prefix); // prefix: position bytes the game rewrites when drawing
    for (; a < ram.size() && ram[a] && s.size() < 40; ++a) {
        const char c = char(ram[a]);
        s += (c >= '[' && c <= '[' + 9) ? char('0' + (c - '[')) : c;
    }
    return s;
}

std::vector<Team> teams(const std::vector<uint8_t>& r) {
    std::vector<Team> out;
    for (int i = 0; i < kTeams; ++i) {
        const uint32_t a = kTeamTable + uint32_t(i) * kTeamSize;
        Team t;
        t.addr = a;
        t.name = game_string(r, l(r, a), 2);
        t.short_name = game_string(r, l(r, a + 4), 2);
        for (int d = 0; d < 2; ++d)
            for (int k = 0; k < 8; ++k)
                if ((l(r, kDivision[d] + uint32_t(k) * 4) & 0xffffff) == a) t.division = d + 1;
        t.played = w(r, a + 0x08); t.won = w(r, a + 0x0a); t.drawn = w(r, a + 0x0c); t.lost = w(r, a + 0x0e);
        t.points_for = w(r, a + 0x10); t.points_against = w(r, a + 0x12); t.league_points = w(r, a + 0x14);
        t.placing = b(r, a + 0x16); t.old_placing = b(r, a + 0x17);
        t.defense = bytes<8>(r, a + 0x18); t.midfield = bytes<8>(r, a + 0x20); t.attack = bytes<8>(r, a + 0x28);
        t.substitutes = bytes<8>(r, a + 0x30); t.full_team = bytes<8>(r, a + 0x38);
        out.push_back(t);
    }
    return out;
}

std::vector<Team> standings(const std::vector<uint8_t>& r, int division) {
    std::vector<Team> out;
    for (const auto& t : teams(r))
        if (t.division == division) out.push_back(t);
    std::stable_sort(out.begin(), out.end(), [](const Team& x, const Team& y) {
        const int dx = x.points_for - x.points_against, dy = y.points_for - y.points_against;
        if (x.league_points != y.league_points) return x.league_points > y.league_points;
        if (dx != dy) return dx > dy;
        if (x.points_for != y.points_for) return x.points_for > y.points_for;
        return x.placing < y.placing;
    });
    return out;
}

std::vector<Player> market(const std::vector<uint8_t>& r) {
    std::vector<Player> out;
    for (int i = 0; i < kMarketPlayers; ++i) out.push_back(read_player(r, kMarket + uint32_t(i) * kMarketSize));
    return out;
}

std::vector<Player> squad(const std::vector<uint8_t>& r, int side) {
    std::vector<Player> out;
    const uint32_t table = side ? kSquadP2 : kSquadP1;
    for (int i = 0; i < kSquad; ++i) out.push_back(read_player(r, l(r, table + uint32_t(i) * 4) & 0xffffff));
    return out;
}

uint16_t cash(const std::vector<uint8_t>& r, int side) { return w(r, side ? kCashP2 : kCashP1); }

std::string report(const std::vector<uint8_t>& r, bool de) {
    std::string out;
    char line[256];
    for (int d = 1; d <= 2; ++d) {
        std::snprintf(line, sizeof line,
                      de ? "%sDivision %d\n  #  Team            Sp  S  U  N   T+   T-  Pkt   DEF MID ANG ERS\n"
                         : "%sDivision %d\n  #  team             P  W  D  L   PF   PA  Pts   DEF MID ATT SUB\n",
                      d == 1 ? "" : "\n", d);
        out += line;
        int pos = 0;
        for (const auto& t : standings(r, d)) {
            std::snprintf(line, sizeof line, " %2d  %-15s %2u %2u %2u %2u %4u %4u %4u   %3d %3d %3d %3d\n", ++pos,
                          t.name.c_str(), t.played, t.won, t.drawn, t.lost, t.points_for, t.points_against,
                          t.league_points, Team::mean(t.defense), Team::mean(t.midfield), Team::mean(t.attack),
                          Team::mean(t.substitutes));
            out += line;
        }
    }
    for (int side = 0; side < 2; ++side) {
        std::snprintf(line, sizeof line, de ? "\nKader Spieler %d (Credits %u)\n   " : "\nSquad player %d (cash %u)\n   ",
                      side + 1, cash(r, side));
        out += line;
        for (const char* n : kStatNames) { out += "  "; out += n; }
        out += "\n";
        int k = 0;
        for (const auto& p : squad(r, side)) {
            std::snprintf(line, sizeof line, " %2d", ++k);
            out += line;
            for (uint8_t v : p.stats) { std::snprintf(line, sizeof line, "  %3u", v); out += line; }
            out += p.name.empty() ? "\n" : "  " + p.name + "\n";
        }
    }
    out += de ? "\nTransfermarkt\n  Name     " : "\nTransfer market\n  name     ";
    for (const char* n : kStatNames) { out += "  "; out += n; }
    out += de ? "   Wert  Angebot\n" : "  value  offered\n";
    const int rounds = w(r, 0x3886); // num_management_rounds: the market moves once per manager visit
    for (const auto& p : market(r)) {
        std::snprintf(line, sizeof line, "  %-8s ", p.name.c_str());
        out += line;
        for (uint8_t v : p.stats) { std::snprintf(line, sizeof line, "  %3u", v); out += line; }
        const int when = w(r, p.addr + 0xe);
        std::string status;
        if (when == 0xffff) status = de ? "verkauft" : "sold";
        else if (w(r, p.addr + 0x10)) status = de ? "jetzt" : "now";
        else if (when == rounds) status = de ? "naechste Runde" : "next round";
        else if (when > rounds) status = "in " + std::to_string(when - rounds + 1) + (de ? " Runden" : " rounds");
        std::snprintf(line, sizeof line, "  %5d  %s\n", player_value(r, l(r, p.addr) & 0xffffff), status.c_str());
        out += line;
    }
    return out;
}

bool apply_endless_league(std::vector<uint8_t>& mem) {
    constexpr uint32_t kAt = 0x9408;
    // cmpi.b #8,(bd.placing).w / bls 0x9456 / bsr league_playoffs / bsr announce /
    // btst #6,(misc_flags).w / bne 0x9464 / cmpi.b #8,(bd.placing).w / bhi 0x9464
    static const uint8_t kOriginal[38] = {
        0x0c, 0x38, 0x00, 0x08, 0x7b, 0x66, 0x63, 0x00, 0x00, 0x46, 0x61, 0x00, 0xfd, 0xb0, 0x61, 0x00, 0xfd, 0x10, 0x08,
        0x38, 0x00, 0x06, 0x01, 0x72, 0x66, 0x00, 0x00, 0x42, 0x0c, 0x38, 0x00, 0x08, 0x7b, 0x66, 0x62, 0x00, 0x00, 0x38};
    static const uint8_t kPatch[38] = {
        0x61, 0x00, 0xfd, 0xba,             // 9408 bsr.w league_playoffs (91c4)
        0x61, 0x00, 0xfd, 0x1a,             // 940c bsr.w league_promote_relegate_announce (9128)
        0x08, 0x38, 0x00, 0x06, 0x01, 0x72, // 9410 btst.b #6,(misc_flags).w   (game quit)
        0x66, 0x00, 0x00, 0x4c,             // 9416 bne.w 9464 (rts)
        0x0c, 0x38, 0x00, 0x01, 0x7b, 0x66, // 941a cmpi.b #1,(bd.league_placing).w
        0x66, 0x00, 0x00, 0x06,             // 9420 bne.w 9428
        0x61, 0x00, 0x0d, 0x90,             // 9424 bsr.w win_league (a1b6)
        0x4e, 0x71, 0x4e, 0x71, 0x4e, 0x71, // 9428 nop x3 -> 942e: "NEW SEASON", bra new season
    };
    if (mem.size() < kAt + sizeof kOriginal) return false;
    if (std::equal(kPatch, kPatch + sizeof kPatch, mem.begin() + kAt)) return true; // already applied
    if (!std::equal(kOriginal, kOriginal + sizeof kOriginal, mem.begin() + kAt)) return false;
    std::copy(kPatch, kPatch + sizeof kPatch, mem.begin() + kAt);
    return true;
}

#include "career_cup_code.inc"

bool apply_career_cup(std::vector<uint8_t>& mem) {
    constexpr uint32_t kCall = 0x9428, kCode = kCareerCupAddr;
    static const uint8_t kNops[6] = {0x4e, 0x71, 0x4e, 0x71, 0x4e, 0x71};
    static const uint8_t kJsr[6] = {0x4e, 0xb9, uint8_t((kCode >> 24) & 0xff), uint8_t((kCode >> 16) & 0xff), uint8_t((kCode >> 8) & 0xff), uint8_t(kCode & 0xff)};
    // The cup routine calls into game_cup's helpers; check a few of them are where expected.
    static const struct { uint32_t at; uint8_t b[4]; } kSites[] = {
        {0x9cb6, {0x0c, 0x78, 0x00, 0x01}}, // game_cup round loop: cmpi.w #1,(round_number).w
        {0x9db4, {0x41, 0xf8, 0x38, 0x3a}}, // cup_match: lea (cup_teams).w,A0
        {0x9b42, {0x0c, 0x93, 0x00, 0x00}}, // put_bd_first: cmpi.l #team_brutal_deluxe,(A3)
        {0xa266, {0x4a, 0x38, 0x00, 0xee}}, // win_cup: tst.b (high_data_loaded).w
    };
    if (mem.size() < kCode + sizeof kCareerCupCode) return false;
    if (std::equal(kJsr, kJsr + 6, mem.begin() + kCall)) return true; // already applied
    if (!std::equal(kNops, kNops + 6, mem.begin() + kCall)) return false; // endless league patch missing
    for (const auto& s : kSites)
        if (!std::equal(s.b, s.b + 4, mem.begin() + s.at)) return false;
    for (size_t i = 0; i < sizeof kCareerCupCode; ++i)
        if (mem[kCode + i]) return false; // the gap must be unused
    std::copy(kCareerCupCode, kCareerCupCode + sizeof kCareerCupCode, mem.begin() + kCode);
    std::copy(kJsr, kJsr + 6, mem.begin() + kCall);
    return true;
}

bool SeasonWatcher::update(const std::vector<uint8_t>& ram, SeasonRecord& record) {
    const auto all = teams(ram);
    const int played = all.empty() ? 0 : all[0].played;
    bool equal = true;
    for (const auto& t : all)
        if (t.played != played) equal = false;
    if (!equal) return false; // a round is being played
    if (played > last_round_) { // a round has been completed
        last_round_ = played;
        last_.division[0] = standings(ram, 1);
        last_.division[1] = standings(ram, 2);
        return false;
    }
    if (played == 0 && last_round_ > 0) { // the next season (or a new game) has started
        const bool complete = last_round_ >= min_matches;
        last_round_ = 0;
        if (complete) record = last_;
        return complete;
    }
    return false;
}

double evolve_league(std::vector<uint8_t>& r, int season) {
    constexpr int kMax = 250;
    int total = 0, count = 0;
    for (const auto& t : teams(r)) {
        if (t.addr == kTeamTable || t.addr + kTeamSize > r.size()) continue; // Brutal Deluxe trains in the gym
        uint32_t x = uint32_t(season) * 2654435761u ^ t.addr * 40503u ^ 0x5b2du; // xorshift32 seed
        auto next = [&x] { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; };
        int team_sum = 0;
        for (uint32_t o = 0x18; o < 0x38; ++o) { // four groups x 8 attributes
            const int add = int(next() % 7) + (t.division == 2 ? 1 : 0);
            const int v = std::min(kMax, r[t.addr + o] + add);
            team_sum += v - r[t.addr + o];
            r[t.addr + o] = uint8_t(v);
        }
        const int mean_add = (team_sum + 16) / 32; // full-team rating follows the groups
        for (uint32_t o = 0x38; o < 0x40; ++o) r[t.addr + o] = uint8_t(std::min(kMax, r[t.addr + o] + mean_add));
        total += team_sum;
        count += 32;
    }
    return count ? double(total) / count : 0.0;
}

std::vector<PlayerTally> match_tallies(const std::vector<uint8_t>& r) {
    // Names: squad slot whose stats block the sprite uses.
    std::vector<std::pair<uint32_t, std::string>> names;
    for (int i = 0; i < kSquad; ++i) {
        const uint32_t pl = l(r, kSquadP1 + uint32_t(i) * 4) & 0xffffff;
        names.push_back({l(r, pl) & 0xffffff, game_string(r, l(r, pl + 4) & 0xffffff)});
    }
    std::vector<PlayerTally> out;
    for (int k = 0; k < kFieldSprites; ++k) {
        const uint32_t s = l(r, kSpritesP1 + uint32_t(k) * 4) & 0xffffff;
        const uint32_t st = l(r, s + 0x5c) & 0xffffff;
        PlayerTally t;
        for (const auto& n : names)
            if (n.first == st) t.name = n.second;
        if (t.name.empty()) continue;
        t.matches = 1;
        t.possession = b(r, s + 0x3e);
        t.goals = b(r, s + 0x3f);
        t.tackles = b(r, s + 0x40);
        t.saves = k == 0 ? b(r, s + 0x41) : 0;
        out.push_back(t);
    }
    return out;
}

bool MatchWatcher::update(const std::vector<uint8_t>& r, std::vector<PlayerTally>& match) {
    const int played = w(r, kTeamTable + 0x08); // Brutal Deluxe is always the first team struct
    const int last = last_played_;
    last_played_ = played;
    if (last < 0 || played != last + 1) return false; // first look, new season/game, or loaded state
    match = match_tallies(r);
    return !match.empty();
}

void add_tallies(std::vector<PlayerTally>& totals, const std::vector<PlayerTally>& match) {
    for (const auto& m : match) {
        auto it = std::find_if(totals.begin(), totals.end(), [&](const PlayerTally& t) { return t.name == m.name; });
        if (it == totals.end()) { totals.push_back(m); continue; }
        it->matches += m.matches; it->goals += m.goals; it->tackles += m.tackles;
        it->saves += m.saves; it->possession += m.possession;
    }
}

std::vector<PlayerTally> parse_tallies(const std::string& text) {
    std::vector<PlayerTally> out;
    size_t p = text.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0; // UTF-8 BOM from hand-edited files
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t semi = line.find(';');
        if (semi == std::string::npos || semi == 0) continue;
        PlayerTally t;
        t.name = line.substr(0, semi);
        if (std::sscanf(line.c_str() + semi + 1, "%d;%d;%d;%d;%d", &t.matches, &t.goals, &t.tackles, &t.saves,
                        &t.possession) == 5)
            out.push_back(t);
    }
    return out;
}

std::string format_tallies(const std::vector<PlayerTally>& totals) {
    std::string out;
    char line[128];
    for (const auto& t : totals) {
        std::snprintf(line, sizeof line, "%s;%d;%d;%d;%d;%d\n", t.name.c_str(), t.matches, t.goals, t.tackles, t.saves,
                      t.possession);
        out += line;
    }
    return out;
}

std::vector<std::string> tally_page(std::vector<PlayerTally> totals, bool de) {
    std::stable_sort(totals.begin(), totals.end(), [](const PlayerTally& a, const PlayerTally& b) {
        if (a.goals != b.goals) return a.goals > b.goals;
        return a.tackles > b.tackles;
    });
    std::vector<std::string> out{de ? "Spielerstatistik Brutal Deluxe (Karriere, Liga und Pokal)"
                                    : "Brutal Deluxe player statistics (career, league and cup)"};
    out.push_back(de ? "  Name       Spiele  Tore  Tackles  Paraden  Ballbesitz"
                     : "  name      matches goals  tackles    saves  possession");
    if (totals.empty()) out.push_back(de ? "  Noch kein Spiel gewertet." : "  No match counted yet.");
    char line[128];
    for (const auto& t : totals) {
        std::snprintf(line, sizeof line, "  %-10s %6d %5d %8d %8d %11d", t.name.c_str(), t.matches, t.goals, t.tackles,
                      t.saves, t.possession);
        out.push_back(line);
    }
    return out;
}

std::string season_line(const SeasonRecord& r, int season, bool de) {
    std::string bd;
    for (int d = 0; d < 2; ++d)
        for (size_t i = 0; i < r.division[d].size(); ++i)
            if (r.division[d][i].addr == kTeamTable) {
                const auto& t = r.division[d][i];
                char b[96];
                std::snprintf(b, sizeof b, de ? "Div %d Platz %zu, %u Pkt (%u:%u)" : "Div %d place %zu, %u pts (%u:%u)",
                              d + 1, i + 1, t.league_points, t.points_for, t.points_against);
                bd = b;
            }
    char line[200];
    std::snprintf(line, sizeof line, de ? "Saison %2d: %-34s Meister: %s / %s" : "Season %2d: %-34s champions: %s / %s",
                  season, bd.c_str(), r.division[0].empty() ? "-" : r.division[0][0].name.c_str(),
                  r.division[1].empty() ? "-" : r.division[1][0].name.c_str());
    return line;
}


// --- Squad ageing and youth ------------------------------------------------------

namespace {

constexpr int kRetireAge = 35, kMinStat = 100, kMaxStat = 250;
// 100 is the base of every attribute: the match engine lifts lower values back to 100
// and lets in-match values sink no further, so development stays in 100..250.

uint32_t name_hash(const std::string& n) {
    uint32_t h = 2166136261u; // FNV-1a
    for (unsigned char c : n) h = (h ^ c) * 16777619u;
    return h;
}

const char* roman(int g) {
    static const char* const r[] = {"", "", " II", " III", " IV", " V", " VI", " VII", " VIII", " IX", " X"};
    return g >= 0 && g <= 10 ? r[g] : " X+";
}

// The game keeps squad values in steps of 10 (start 100, market 180..250, and
// substitute_player rounds an injured player down to tens), so development moves
// each attribute by one step of 10 with an age-dependent chance (percent).
// Expected change per attribute and season: +6 (<=20), +4 (21-23), +1 (24-27),
// -1 (28-29), -3 (30-32), -5.5 (33-34).
void age_chances(int age, int& up, int& down) {
    if (age <= 20) { up = 60; down = 0; }
    else if (age <= 23) { up = 40; down = 0; }
    else if (age <= 27) { up = 10; down = 0; }
    else if (age <= 29) { up = 0; down = 10; }
    else if (age <= 32) { up = 0; down = 30; }
    else { up = 0; down = 55; }
}

uint32_t squad_stats_addr(const std::vector<uint8_t>& r, int slot) {
    const uint32_t pl = l(r, kSquadP1 + uint32_t(slot) * 4) & 0xffffff;
    return (l(r, pl) & 0xffffff) + 3; // flags, ?, kind, then the 8 attributes
}

std::string squad_name(const std::vector<uint8_t>& r, int slot) {
    const uint32_t pl = l(r, kSquadP1 + uint32_t(slot) * 4) & 0xffffff;
    return game_string(r, l(r, pl + 4) & 0xffffff);
}

} // namespace

std::string SquadMember::display() const { return name + roman(generation); }

void sync_roster(const std::vector<uint8_t>& r, std::vector<SquadMember>& roster) {
    // Fresh game (every squad value at the start value 100, no match yet): a new career.
    bool fresh = w(r, kTeamTable + 0x08) == 0;
    for (int i = 0; i < kSquad && fresh; ++i)
        for (int k = 0; k < kStats; ++k)
            if (b(r, squad_stats_addr(r, i) + uint32_t(k)) != 100) fresh = false;
    if (fresh) roster.clear();
    for (int i = 0; i < kSquad; ++i) {
        const std::string n = squad_name(r, i);
        if (n.empty()) continue;
        if (std::any_of(roster.begin(), roster.end(), [&](const SquadMember& m) { return m.name == n; })) continue;
        SquadMember m;
        m.name = n;
        m.age = 20 + int(name_hash(n) % 10); // 20..29, the same in every career
        m.contract = 2 + int((name_hash(n) >> 8) % 3); // 2..4 seasons
        roster.push_back(m);
    }
    for (auto& m : roster)
        if (m.contract <= 0) m.contract = 2 + int((name_hash(m.name) >> 8) % 3); // rosters from before contracts
}

namespace {

// A youth player takes over the squad slot at `stats` (retirement, departure).
// Returns the new attribute average.
int youth_takes_over(std::vector<uint8_t>& r, uint32_t stats, SquadMember& m, uint32_t rnd) {
    ++m.generation;
    m.age = 17 + int(rnd % 2);
    m.contract = 3;
    int sum = 0;
    for (int k = 0; k < kStats; ++k) {
        uint8_t& v = r[stats + uint32_t(k)];
        v = uint8_t(std::max(kMinStat, v * 70 / 100 / 10 * 10)); // tens, like all squad values
        sum += v;
    }
    return sum / kStats;
}

} // namespace

int signing_fee(const std::vector<uint8_t>& r, const std::string& name) {
    for (int i = 0; i < kSquad; ++i)
        if (squad_name(r, i) == name) return 100 + player_value(r, squad_stats_addr(r, i) - 3) / 4;
    return 100;
}

std::vector<std::string> renew_contracts(std::vector<uint8_t>& r, std::vector<SquadMember>& roster, int season, bool de,
                                         int& paid) {
    sync_roster(r, roster);
    paid = 0;
    std::vector<std::string> out;
    char line[200];
    for (int i = 0; i < kSquad; ++i) {
        const std::string n = squad_name(r, i);
        auto it = std::find_if(roster.begin(), roster.end(), [&](const SquadMember& m) { return m.name == n; });
        if (it == roster.end()) continue;
        if (--it->contract > 0) continue;
        const int fee = signing_fee(r, n);
        if (cash(r, 0) >= fee) {
            change_cash(r, -fee);
            paid += fee;
            it->contract = 3;
            std::snprintf(line, sizeof line,
                          de ? "  %s verlaengert um 3 Saisons, Handgeld %d" : "  %s signs for 3 more seasons, fee %d",
                          it->display().c_str(), fee);
        } else {
            const std::string old = it->display();
            const int avg = youth_takes_over(r, squad_stats_addr(r, i), *it,
                                             uint32_t(season) * 2654435761u ^ name_hash(n) ^ 0x1234u);
            std::snprintf(line, sizeof line,
                          de ? "  %s geht (Handgeld %d nicht bezahlbar) - Nachwuchs %s (%d) uebernimmt, Schnitt %d"
                             : "  %s leaves (fee %d not affordable) - youth player %s (%d) takes over, average %d",
                          old.c_str(), fee, it->display().c_str(), it->age, avg);
        }
        out.push_back(line);
    }
    return out;
}

std::vector<std::string> develop_squad(std::vector<uint8_t>& r, std::vector<SquadMember>& roster, int season, bool de) {
    sync_roster(r, roster);
    std::vector<std::string> out;
    char line[160];
    for (int i = 0; i < kSquad; ++i) {
        const std::string n = squad_name(r, i);
        auto it = std::find_if(roster.begin(), roster.end(), [&](const SquadMember& m) { return m.name == n; });
        const uint32_t st = squad_stats_addr(r, i);
        if (it == roster.end() || st + kStats > r.size()) continue;
        uint32_t x = uint32_t(season) * 2654435761u ^ name_hash(n) ^ uint32_t(it->generation) * 0x9e3779b9u ^ 0x7a3du;
        if (!x) x = 1;
        auto next = [&x] { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; };
        int before = 0, after = 0;
        for (int k = 0; k < kStats; ++k) before += r[st + uint32_t(k)];
        ++it->age;
        if (it->age >= kRetireAge) {
            const std::string old = it->display();
            const int old_age = it->age;
            const int avg = youth_takes_over(r, st, *it, next());
            std::snprintf(line, sizeof line,
                          de ? "  %s (%d) beendet die Karriere - Nachwuchs %s (%d) uebernimmt, Schnitt %d"
                             : "  %s (%d) retires - youth player %s (%d) takes over, average %d",
                          old.c_str(), old_age, it->display().c_str(), it->age, avg);
            out.push_back(line);
            continue;
        }
        int up, down;
        age_chances(it->age, up, down);
        for (int k = 0; k < kStats; ++k) {
            uint8_t& v = r[st + uint32_t(k)];
            const int roll = int(next() % 100);
            const int d = roll < up ? 10 : roll < up + down ? -10 : 0;
            if ((d > 0 && v + d <= kMaxStat) || (d < 0 && v + d >= kMinStat)) v = uint8_t(v + d);
            after += v;
        }
        std::snprintf(line, sizeof line, de ? "  %-14s %2d Jahre  %+5.1f  Schnitt %d" : "  %-14s age %2d  %+5.1f  average %d",
                      it->display().c_str(), it->age, double(after - before) / kStats, after / kStats);
        out.push_back(line);
    }
    return out;
}

std::vector<SeasonRow> season_rows(const std::vector<uint8_t>& r, int season, const std::vector<PlayerTally>& totals,
                                   const std::vector<SeasonRow>& earlier, const std::vector<SquadMember>& roster) {
    std::vector<SeasonRow> out;
    for (const auto& tot : totals) {
        SeasonRow row;
        row.season = season;
        row.t = tot;
        for (const auto& e : earlier)
            if (e.t.name == tot.name) {
                row.t.matches -= e.t.matches; row.t.goals -= e.t.goals; row.t.tackles -= e.t.tackles;
                row.t.saves -= e.t.saves; row.t.possession -= e.t.possession;
            }
        if (row.t.matches <= 0) continue;
        for (const auto& m : roster)
            if (m.name == tot.name) row.age = m.age;
        for (int i = 0; i < kSquad; ++i)
            if (squad_name(r, i) == tot.name) {
                int sum = 0;
                for (int k = 0; k < kStats; ++k) sum += b(r, squad_stats_addr(r, i) + uint32_t(k));
                row.average = sum / kStats;
            }
        out.push_back(row);
    }
    return out;
}

std::vector<SeasonRow> parse_season_rows(const std::string& text) {
    std::vector<SeasonRow> out;
    size_t p = text.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t a = line.find(';');
        const size_t c = a == std::string::npos ? a : line.find(';', a + 1);
        if (c == std::string::npos) continue;
        SeasonRow row;
        row.season = std::atoi(line.c_str());
        row.t.name = line.substr(a + 1, c - a - 1);
        if (std::sscanf(line.c_str() + c + 1, "%d;%d;%d;%d;%d;%d;%d", &row.t.matches, &row.t.goals, &row.t.tackles,
                        &row.t.saves, &row.t.possession, &row.age, &row.average) == 7)
            out.push_back(row);
    }
    return out;
}

std::string format_season_rows(const std::vector<SeasonRow>& rows) {
    std::string out;
    char line[160];
    for (const auto& x : rows) {
        std::snprintf(line, sizeof line, "%d;%s;%d;%d;%d;%d;%d;%d;%d\n", x.season, x.t.name.c_str(), x.t.matches, x.t.goals,
                      x.t.tackles, x.t.saves, x.t.possession, x.age, x.average);
        out += line;
    }
    return out;
}

std::vector<std::string> history_page(const std::vector<uint8_t>& r, const std::vector<SeasonRow>& rows, bool de) {
    std::vector<std::string> out{de ? "Spielerhistorie Brutal Deluxe" : "Brutal Deluxe player history"};
    if (rows.empty()) {
        out.push_back(de ? "  Noch keine abgeschlossene Saison." : "  No completed season yet.");
        return out;
    }
    char line[200];
    // Records: best single season and career totals.
    auto best_season = [&](int PlayerTally::*f, const char* what) {
        const SeasonRow* best = nullptr;
        for (const auto& x : rows)
            if (!best || x.t.*f > best->t.*f) best = &x;
        if (best && best->t.*f > 0) {
            std::snprintf(line, sizeof line, de ? "  %-22s %-10s %4d  (Saison %d)" : "  %-22s %-10s %4d  (season %d)", what,
                          best->t.name.c_str(), best->t.*f, best->season);
            out.push_back(line);
        }
    };
    out.push_back(de ? " Rekorde (eine Saison)" : " Records (one season)");
    best_season(&PlayerTally::goals, de ? "Tore" : "goals");
    best_season(&PlayerTally::tackles, de ? "Tackles" : "tackles");
    best_season(&PlayerTally::saves, de ? "Paraden" : "saves");
    best_season(&PlayerTally::possession, de ? "Ballbesitz" : "possession");
    // Current squad: one line per player with his last seasons (goals/tackles per season).
    out.push_back(de ? " Kader: Saisons (Spiele/Tore/Tackles), neueste zuerst"
                     : " Squad: seasons (matches/goals/tackles), latest first");
    for (int i = 0; i < kSquad; ++i) {
        const std::string n = squad_name(r, i);
        std::vector<const SeasonRow*> mine;
        for (const auto& x : rows)
            if (x.t.name == n) mine.push_back(&x);
        std::string s;
        std::snprintf(line, sizeof line, "  %-10s", n.c_str());
        s = line;
        if (mine.empty()) s += de ? " -" : " -";
        int shown = 0;
        for (auto it = mine.rbegin(); it != mine.rend() && shown < 5; ++it, ++shown) {
            std::snprintf(line, sizeof line, "  S%d %d/%d/%d", (*it)->season, (*it)->t.matches, (*it)->t.goals, (*it)->t.tackles);
            s += line;
        }
        out.push_back(s);
    }
    return out;
}

int player_value(const std::vector<uint8_t>& r, uint32_t st) {
    constexpr uint32_t kUpgrades = 0x3b4e; // upgrades_table: 8 pointers to upgrade descriptions
    int value = 0;
    for (int k = 0; k < kStats; ++k) {
        const uint32_t up = l(r, kUpgrades + uint32_t(k) * 4) & 0xffffff;
        const int index = int(w(r, up + 6)) - 0x45, price = w(r, up + 8);
        const int v = b(r, st + uint32_t(index));
        if (v > 100) value += (v - 100) / 10 * price;
    }
    return value;
}

int squad_wages(const std::vector<uint8_t>& r) {
    int total = 0;
    for (int i = 0; i < kSquad; ++i) total += player_value(r, squad_stats_addr(r, i) - 3);
    return total / 25;
}

int prize_money(int division, int place) {
    place = std::clamp(place, 1, 8);
    return division == 1 ? 1200 - 120 * (place - 1) : 600 - 60 * (place - 1);
}

int change_cash(std::vector<uint8_t>& r, int amount) {
    const int v = std::clamp(int(w(r, kCashP1)) + amount, 0, 60000);
    r[kCashP1] = uint8_t(v >> 8);
    r[kCashP1 + 1] = uint8_t(v);
    return v;
}

std::vector<SquadMember> parse_roster(const std::string& text) {
    std::vector<SquadMember> out;
    size_t p = text.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t semi = line.find(';');
        if (semi == std::string::npos || semi == 0) continue;
        SquadMember m;
        m.name = line.substr(0, semi);
        if (std::sscanf(line.c_str() + semi + 1, "%d;%d;%d", &m.age, &m.generation, &m.contract) >= 2) out.push_back(m);
    }
    return out;
}

std::string format_roster(const std::vector<SquadMember>& roster) {
    std::string out;
    for (const auto& m : roster) out += m.name + ";" + std::to_string(m.age) + ";" + std::to_string(m.generation) + ";" + std::to_string(m.contract) + "\n";
    return out;
}

std::vector<std::string> squad_page(const std::vector<uint8_t>& r, const std::vector<SquadMember>& roster, bool de) {
    std::vector<std::string> out{de ? "Kader Brutal Deluxe (Alter: bis 27 Zuwachs, ab 28 Abbau, mit 35 Karriereende)"
                                    : "Brutal Deluxe squad (age: grows until 27, declines from 28, retires at 35)"};
    // At most 78 columns: the info overlay shows 78.
    char line[200];
    std::snprintf(line, sizeof line, " %2s %-12s %3s", "", de ? "Name" : "name", de ? "Alt" : "age");
    std::string head = line;
    for (int k = 0; k < kStats; ++k) head += std::string(" ") + kStatNames[k];
    out.push_back(head + (de ? " Schnitt Vertrag Handgeld" : " average  contr.      fee"));
    for (int i = 0; i < kSquad; ++i) {
        const std::string n = squad_name(r, i);
        auto it = std::find_if(roster.begin(), roster.end(), [&](const SquadMember& m) { return m.name == n; });
        const uint32_t st = squad_stats_addr(r, i);
        std::string row;
        std::snprintf(line, sizeof line, " %2d %-12.12s %3s", i + 1,
                      it != roster.end() ? it->display().c_str() : n.c_str(),
                      it != roster.end() ? std::to_string(it->age).c_str() : "?");
        row = line;
        int sum = 0;
        for (int k = 0; k < kStats; ++k) {
            const int v = b(r, st + uint32_t(k));
            sum += v;
            std::snprintf(line, sizeof line, " %3d", v);
            row += line;
        }
        std::snprintf(line, sizeof line, " %7d %7d %8d", sum / kStats, it != roster.end() ? it->contract : 0,
                      signing_fee(r, n));
        out.push_back(row + line);
    }
    return out;
}


// --- Market renewal -----------------------------------------------------------
std::vector<std::string> renew_market(std::vector<uint8_t>& r, int season, bool de) {
    constexpr uint32_t kNames = 0x5dca;      // str_jams: the 30 player names (18 market + 12 Brutal Deluxe)
    constexpr uint32_t kRounds = 0x3886;     // num_management_rounds
    constexpr int kNameCount = 30;
    std::vector<std::string> out;
    if (r.size() < 0x7c000) return out;
    std::vector<uint32_t> names;
    for (uint32_t a = kNames; names.size() < kNameCount && a < kNames + 400;) {
        const uint32_t start = a;
        while (a < r.size() && r[a]) ++a;
        if (a == start) break;
        names.push_back(start);
        ++a;
    }
    if (names.size() != kNameCount) return out; // not the table we know
    auto used = [&](uint32_t nm) {
        for (int i = 0; i < kSquad; ++i)
            if ((l(r, (l(r, kSquadP1 + uint32_t(i) * 4) & 0xffffff) + 4) & 0xffffff) == nm) return true;
        for (int i = 0; i < kMarketPlayers; ++i) {
            const uint32_t pl = kMarket + uint32_t(i) * kMarketSize;
            if (w(r, pl + 0xe) != 0xffff && (l(r, pl + 4) & 0xffffff) == nm) return true;
        }
        return false;
    };
    const uint16_t rounds = w(r, kRounds);
    for (int i = 0; i < kMarketPlayers; ++i) {
        const uint32_t pl = kMarket + uint32_t(i) * kMarketSize;
        if (w(r, pl + 0xe) != 0xffff) continue; // still on the market (or waiting for its turn)
        uint32_t free_name = 0;
        for (uint32_t nm : names)
            if (!used(nm)) { free_name = nm; break; }
        if (!free_name) break;
        // The player let go for this transfer comes back to the market, a little changed.
        r[pl + 4] = 0; r[pl + 5] = uint8_t(free_name >> 16); r[pl + 6] = uint8_t(free_name >> 8); r[pl + 7] = uint8_t(free_name);
        uint32_t x = uint32_t(season) * 2246822519u ^ uint32_t(i) * 3266489917u ^ 0x9e37u;
        auto next = [&x] { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; };
        const uint32_t st = l(r, pl) & 0xffffff;
        for (uint32_t k = 3; k < 11; ++k) {
            static const int kStep[4] = {-20, -10, 0, 10};
            r[st + k] = uint8_t(std::clamp(int(r[st + k]) + kStep[next() % 4], 140, 250));
        }
        const uint16_t when = uint16_t(rounds + 1 + next() % 8);
        r[pl + 0xe] = uint8_t(when >> 8); r[pl + 0xf] = uint8_t(when);
        r[pl + 0x10] = 0; r[pl + 0x11] = 0; // not buyable yet; update_market offers it in its turn
        out.push_back("  " + game_string(r, free_name) + (de ? " ist zurueck auf dem Transfermarkt" : " is back on the transfer market"));
    }
    return out;
}

// --- Team tactic ---------------------------------------------------------------

const char* tactic_name(Tactic t, bool german) {
    switch (t) {
    case Tactic::Attacking: return german ? "Offensiv" : "Attacking";
    case Tactic::Defensive: return german ? "Defensiv" : "Defensive";
    default: return german ? "Ausgewogen (Original)" : "Balanced (original)";
    }
}

bool apply_tactic(std::vector<uint8_t>& ram, Tactic t) {
    // Bands for a team playing up (own goal at the bottom, y 0x450); groups:
    // 1 defence, 2 midfield, 3 centre forward, 4 wingers (0 = goalkeeper, untouched).
    struct Band { uint16_t lo, hi; };
    static const Band kOriginal[5] = {{0, 0}, {0x300, 0x450}, {0x180, 0x300}, {0x030, 0x180}, {0x030, 0x180}};
    static const Band kAttacking[5] = {{0, 0}, {0x200, 0x3a0}, {0x0e0, 0x260}, {0x030, 0x180}, {0x030, 0x180}};
    static const Band kDefensive[5] = {{0, 0}, {0x300, 0x450}, {0x220, 0x380}, {0x0c0, 0x220}, {0x0c0, 0x220}};
    auto wr16 = [&](uint32_t a, uint16_t v) {
        if (a + 1 < ram.size()) { ram[a] = uint8_t(v >> 8); ram[a + 1] = uint8_t(v); }
    };
    // Sanity: all 18 sprites in the two tables must point into the sprite area.
    uint32_t sprites[2][9];
    for (int team = 0; team < 2; ++team)
        for (int i = 0; i < 9; ++i) {
            const uint32_t s = l(ram, (team ? 0x6bfeu : 0x6bdau) + 4u * uint32_t(i)) & 0xffffff;
            if (s < 0x6300 || s > 0x6b00) return false;
            sprites[team][i] = s;
        }
    for (int team = 0; team < 2; ++team) {
        // Only Brutal Deluxe in one-player games (misc_flags bit 1); in two-player
        // matches both humans get the original zones.
        const bool own = team == 0 && (b(ram, 0x172) & 2);
        const Band* bands = own && t == Tactic::Attacking ? kAttacking
                            : own && t == Tactic::Defensive ? kDefensive
                                                           : kOriginal;
        for (uint32_t s : sprites[team]) {
            const int group = b(ram, s + 0x47);
            if (group < 1 || group > 4) continue;
            const bool down = b(ram, s + 0x46) != 0;
            Band band = bands[group];
            if (down) band = {uint16_t(0x480 - band.hi), uint16_t(0x480 - band.lo)}; // mirrored pitch
            if (w(ram, s + 0x3a) != band.lo) wr16(s + 0x3a, band.lo);
            if (w(ram, s + 0x3c) != band.hi) wr16(s + 0x3c, band.hi);
        }
    }
    return true;
}

} // namespace sb2::career
