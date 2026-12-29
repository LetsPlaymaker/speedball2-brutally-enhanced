#include "career_flow.h"

#include <fstream>
#include <iterator>

namespace sb2::career {

namespace {

std::string read_text(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> read_lines(const std::filesystem::path& p) {
    std::vector<std::string> out;
    std::ifstream in(p, std::ios::binary);
    for (std::string l; std::getline(in, l);) {
        if (out.empty() && l.compare(0, 3, "\xef\xbb\xbf") == 0) l.erase(0, 3);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) out.push_back(l);
    }
    return out;
}

void write_text(const std::filesystem::path& p, const std::string& text) {
    std::ofstream(p, std::ios::binary) << text;
}

std::string join(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& l : lines) out += l + "\n";
    return out;
}

const char* tr(bool de, const char* en, const char* german) { return de ? german : en; }

} // namespace

CareerState load_career(const std::filesystem::path& dir) {
    CareerState s;
    s.totals = parse_tallies(read_text(dir / "career_players.txt"));
    s.seasons = parse_season_rows(read_text(dir / "career_seasons.txt"));
    s.roster = parse_roster(read_text(dir / "career_squad.txt"));
    s.history = read_lines(dir / "career_history.txt");
    s.development = read_lines(dir / "career_development.txt");
    s.finance = read_lines(dir / "career_finance.txt");
    return s;
}

void save_career(const std::filesystem::path& dir, const CareerState& s) {
    write_text(dir / "career_players.txt", format_tallies(s.totals));
    write_text(dir / "career_seasons.txt", format_season_rows(s.seasons));
    write_text(dir / "career_squad.txt", format_roster(s.roster));
    write_text(dir / "career_history.txt", join(s.history));
    write_text(dir / "career_development.txt", join(s.development));
    write_text(dir / "career_finance.txt", join(s.finance));
}

SeasonEndResult on_season_end(std::vector<uint8_t>& ram, CareerState& s, const SeasonRecord& rec,
                              const CareerOptions& opt) {
    const bool de = opt.german;
    SeasonEndResult res;
    const int no = res.season = int(s.history.size()) + 1;
    const size_t dev0 = s.development.size(), fin0 = s.finance.size();
    const std::string season = std::string(tr(de, "Season ", "Saison ")) + std::to_string(no);
    s.history.push_back(season_line(rec, no, de));

    // History rows first: ages and values as they were during the season.
    sync_roster(ram, s.roster);
    const auto rows = season_rows(ram, no, s.totals, s.seasons, s.roster);
    s.seasons.insert(s.seasons.end(), rows.begin(), rows.end());

    if (opt.development) {
        const auto lines = develop_squad(ram, s.roster, no, de);
        s.development.push_back(season + ":");
        s.development.insert(s.development.end(), lines.begin(), lines.end());
        res.log.push_back("season " + std::to_string(no) + ": squad developed");
    }
    if (opt.budget) {
        for (int d = 0; d < 2; ++d)
            for (size_t i = 0; i < rec.division[d].size(); ++i)
                if (rec.division[d][i].addr == kTeamTable) {
                    res.prize = prize_money(d + 1, int(i) + 1);
                    const int cash = change_cash(ram, res.prize);
                    s.finance.push_back(season + tr(de, ": prize money +", ": Praemie +") + std::to_string(res.prize) +
                                        tr(de, ", cash ", ", Kasse ") + std::to_string(cash));
                }
    }
    if (opt.budget && opt.contracts) {
        const auto lines = renew_contracts(ram, s.roster, no, de, res.fees);
        if (!lines.empty()) {
            s.development.push_back(std::string(tr(de, "Contracts after season ", "Vertraege nach Saison ")) +
                                    std::to_string(no) + ":");
            s.development.insert(s.development.end(), lines.begin(), lines.end());
        }
        if (res.fees > 0)
            s.finance.push_back(season + tr(de, ": signing fees -", ": Handgelder -") + std::to_string(res.fees) +
                                tr(de, ", cash ", ", Kasse ") + std::to_string(cash(ram, 0)));
        for (const auto& l : lines) s.finance.push_back(l.substr(2));
    }
    if (opt.market) {
        const auto lines = renew_market(ram, no, de);
        if (!lines.empty()) {
            s.development.push_back(std::string(tr(de, "Transfer market after season ", "Transfermarkt nach Saison ")) +
                                    std::to_string(no) + ":");
            s.development.insert(s.development.end(), lines.begin(), lines.end());
        }
        res.market = int(lines.size());
    }
    if (opt.evolution) {
        res.evolution = evolve_league(ram, no);
        res.log.push_back("season " + std::to_string(no) + ": league evolution +" + std::to_string(res.evolution));
    }
    // Season review: the archive line, then this season's money and squad news.
    res.summary.push_back(std::string(tr(de, "Season review ", "Saisonbilanz ")) + std::to_string(no));
    {
        // The archive line in two parts: own result, then the champions.
        const std::string& h = s.history.back();
        const size_t cut = h.find(tr(de, "champions:", "Meister:"));
        std::string own = cut == std::string::npos ? h : h.substr(0, cut);
        while (!own.empty() && own.back() == ' ') own.pop_back();
        res.summary.push_back("  " + own);
        if (cut != std::string::npos) res.summary.push_back("  " + h.substr(cut));
    }
    if (fin0 < s.finance.size()) {
        res.summary.push_back(tr(de, "Money", "Geld"));
        // Only the season's totals; the single signings follow under the contracts.
        for (size_t i = fin0; i < s.finance.size(); ++i)
            if (s.finance[i].rfind(season, 0) == 0) res.summary.push_back("  " + s.finance[i]);
    }
    for (size_t i = dev0; i < s.development.size(); ++i)
        res.summary.push_back(s.development[i] == season + ":" ? std::string(tr(de, "Squad", "Kader")) : s.development[i]);
    if (opt.evolution)
        res.summary.push_back(std::string(tr(de, "The other teams grew by ", "Die anderen Teams wuchsen um ")) +
                              std::to_string(int(res.evolution * 10 + 0.5) / 10) + "." +
                              std::to_string(int(res.evolution * 10 + 0.5) % 10) +
                              tr(de, " per value.", " je Wert."));
    return res;
}

int on_match(std::vector<uint8_t>& ram, CareerState& s, const std::vector<PlayerTally>& match, const CareerOptions& opt) {
    add_tallies(s.totals, match);
    if (!opt.budget) return 0;
    const int wages = squad_wages(ram);
    if (wages <= 0) return 0;
    const int left = change_cash(ram, -wages);
    s.finance.push_back(std::string(tr(opt.german, "Match ", "Spiel ")) + std::to_string(teams(ram)[0].played) +
                        tr(opt.german, ": wages -", ": Gehaelter -") + std::to_string(wages) +
                        tr(opt.german, ", cash ", ", Kasse ") + std::to_string(left));
    return wages;
}

} // namespace sb2::career
