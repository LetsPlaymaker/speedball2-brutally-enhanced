// sb2career: prints league, squads and transfer market from a memory image
// (memory.bin) or a save state (state1.sav).
//
//   sb2career <memory.bin | state.sav>
#include "career/career.h"
#include "runtime/amiga.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: sb2career <memory.bin | state.sav>\n"); return 2; }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<uint8_t> ram;
    if (data.size() >= 16 && std::memcmp(data.data(), "SB2S", 4) == 0) {
        uint32_t id = 0;
        std::memcpy(&id, data.data() + 12, 4);
        amiga::Machine m;
        if (!m.load_state(data, id)) { std::fprintf(stderr, "state does not match this build\n"); return 1; }
        ram = m.ram;
    } else if (data.size() == m68k::kRamSize) {
        ram = data;
    } else {
        std::fprintf(stderr, "not a memory image or save state\n");
        return 1;
    }
    if (argc >= 3 && std::strcmp(argv[2], "--renew-market") == 0) {
        // Market renewal on this RAM (as at a season end), then the report.
        const int season = argc >= 4 ? std::atoi(argv[3]) : 1;
        for (const auto& line : sb2::career::renew_market(ram, season, true)) std::printf("%s\n", line.c_str());
        std::printf("%s", sb2::career::report(ram, true).c_str());
        return 0;
    }
    if (argc >= 4 && std::strcmp(argv[2], "--develop") == 0) {
        // Simulates N season ends of squad development (ages start fresh).
        std::vector<sb2::career::SquadMember> roster;
        sb2::career::sync_roster(ram, roster);
        for (const auto& line : sb2::career::squad_page(ram, roster, false)) std::printf("%s\n", line.c_str());
        const int n = std::atoi(argv[3]);
        // Optional: start cash and income per season for the contract simulation.
        const int income = argc >= 6 ? std::atoi(argv[5]) : 0;
        if (argc >= 5) sb2::career::change_cash(ram, std::atoi(argv[4]) - sb2::career::cash(ram, 0));
        for (int s = 1; s <= n; ++s) {
            std::printf("\nseason %d:\n", s);
            for (const auto& line : sb2::career::develop_squad(ram, roster, s, false)) std::printf("%s\n", line.c_str());
            if (argc >= 5) {
                sb2::career::change_cash(ram, income);
                int paid = 0;
                const auto lines = sb2::career::renew_contracts(ram, roster, s, false, paid);
                for (const auto& line : lines) std::printf("%s\n", line.c_str());
                std::printf("  contracts: fees %d, cash %d\n", paid, sb2::career::cash(ram, 0));
            }
        }
        std::printf("\n");
        for (const auto& line : sb2::career::squad_page(ram, roster, false)) std::printf("%s\n", line.c_str());
        return 0;
    }
    std::fputs(sb2::career::report(ram).c_str(), stdout);
    return 0;
}
