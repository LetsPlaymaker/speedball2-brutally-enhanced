// sb2cputest: checks the shared 68000 semantics against the SingleStepTests
// 68000 suite (converted by cputest_conv.py, read from stdin).
//
//   python cputest_conv.py ADD.b.json.gz | sb2cputest ADD.b [-v]
//
// Prints one summary line: passed / failed / skipped (address errors) and how
// many passing tests also match the reference cycle count.
#include "m68k/ops.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace m68k {
uint32_t hw_read(Cpu&, uint32_t, int) { return 0; }
void hw_write(Cpu&, uint32_t, uint32_t, int) {}
} // namespace m68k

using namespace m68k;

struct State {
    uint32_t r[19] = {}; // d0-7, a0-6, usp, ssp, sr, pc
    uint32_t pf[2] = {};
    std::vector<std::pair<uint32_t, uint8_t>> ram;
};

static bool parse_state(const std::string& line, State& s, bool prefetch) {
    std::istringstream in(line.substr(2));
    for (auto& v : s.r) in >> v;
    if (prefetch) in >> s.pf[0] >> s.pf[1];
    size_t n = 0;
    in >> n;
    s.ram.resize(n);
    for (auto& e : s.ram) { uint32_t a, b; in >> a >> b; e = {a, uint8_t(b)}; }
    return bool(in);
}

int main(int argc, char** argv) {
    const std::string label = argc > 1 ? argv[1] : "?";
    const bool verbose = argc > 2 && std::strcmp(argv[2], "-v") == 0;
    static std::vector<uint8_t> mem(0x1000000, 0);
    Cpu c;
    c.ram = mem.data();

    std::string name, li, lf, ll;
    unsigned pass = 0, fail = 0, skip = 0, cyc_ok = 0, shown = 0;
    std::map<int, unsigned> cyc_diff; // our - reference
    while (std::getline(std::cin, name) && std::getline(std::cin, li) && std::getline(std::cin, lf) &&
           std::getline(std::cin, ll)) {
        State in, out;
        parse_state(li, in, true);
        parse_state(lf, out, false);
        unsigned ref_cycles = 0, addrerr = 0;
        std::sscanf(ll.c_str(), "L %u %u", &ref_cycles, &addrerr);
        if (addrerr) { ++skip; continue; }

        for (auto& e : in.ram) mem[e.first & 0xffffff] = e.second;
        const uint32_t pc = in.r[18];
        wr16(c, pc, in.pf[0]);
        wr16(c, pc + 2, in.pf[1]);

        for (int k = 0; k < 8; ++k) c.d[k] = in.r[k];
        for (int k = 0; k < 7; ++k) c.a[k] = in.r[8 + k];
        c.sr_sys = 0;
        set_ccr(c, in.r[17]);
        c.sr_sys = in.r[17] & 0xa700;
        const bool sup = in.r[17] & 0x2000;
        c.a[7] = sup ? in.r[16] : in.r[15];
        c.other_sp = sup ? in.r[15] : in.r[16];
        c.pc = pc;
        c.cycles = 0;
        c.stopped = false;

        Insn i = decode(pc, fetch_ram, &c);
        exec(c, i);

        // Compare.
        uint32_t got[19];
        for (int k = 0; k < 8; ++k) got[k] = c.d[k];
        for (int k = 0; k < 7; ++k) got[8 + k] = c.a[k];
        const bool sup_now = c.sr_sys & 0x2000;
        got[15] = sup_now ? c.other_sp : c.a[7];
        got[16] = sup_now ? c.a[7] : c.other_sp;
        got[17] = get_sr(c);
        got[18] = c.pc;
        std::string diff;
        static const char* kNames[19] = {"d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a0", "a1",
                                         "a2", "a3", "a4", "a5", "a6", "usp", "ssp", "sr", "pc"};
        for (int k = 0; k < 19; ++k) {
            uint32_t want = k == 17 ? (out.r[k] & 0xa71f) : out.r[k];
            uint32_t have = k == 18 ? (got[k] & 0xffffff) : got[k];
            if (k == 18) want &= 0xffffff;
            if (have != want) {
                char b[64];
                std::snprintf(b, sizeof b, " %s=%x(want %x)", kNames[k], have, want);
                diff += b;
            }
        }
        for (auto& e : out.ram) {
            if (mem[e.first & 0xffffff] != e.second) {
                char b[64];
                std::snprintf(b, sizeof b, " [%x]=%02x(want %02x)", e.first, mem[e.first & 0xffffff], e.second);
                diff += b;
                break;
            }
        }
        if (diff.empty()) {
            ++pass;
            int d = int(c.cycles) - int(ref_cycles);
            if (d == 0) ++cyc_ok;
            else if (verbose && cyc_diff[d] < 3) std::printf("  CYC %s: ours %d ref %u\n", name.c_str() + 2, int(c.cycles), ref_cycles);
            ++cyc_diff[d];
        } else {
            ++fail;
            if (verbose || shown < 3) { std::printf("  FAIL %s:%s\n", name.c_str() + 2, diff.c_str()); ++shown; }
        }
        // Clean memory touched by this test.
        for (auto& e : in.ram) mem[e.first & 0xffffff] = 0;
        for (auto& e : out.ram) mem[e.first & 0xffffff] = 0;
        for (uint32_t k = 0; k < 4; ++k) mem[(pc + k) & 0xffffff] = 0;
    }
    std::printf("%-12s pass %5u  fail %5u  skip %4u  cycles-exact %5u/%u", label.c_str(), pass, fail, skip, cyc_ok, pass);
    // Most common cycle deviation, to guide the timing table.
    int worst = 0;
    unsigned worst_n = 0;
    for (auto& kv : cyc_diff)
        if (kv.first != 0 && kv.second > worst_n) { worst = kv.first; worst_n = kv.second; }
    if (worst_n) std::printf("  (most common off-by %+d: %u)", worst, worst_n);
    std::printf("\n");
    return fail ? 1 : 0;
}
