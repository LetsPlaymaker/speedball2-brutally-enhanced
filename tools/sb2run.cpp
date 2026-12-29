// sb2run: headless runner for testing the recompiled game.
//
//   sb2run <memory.bin> <disk.adf> [frames] [screenshot-prefix]
//
// Runs the given number of frames, writes BMP screenshots every 50 frames
// (if a prefix is given) and the list of code addresses that had to be
// interpreted (feed back into sb2recomp as extra roots).
#include "core/adf.h"
#include "core/unpack.h"
#include "runtime/game_module.h"
#include "career/career.h"
#include "career/career_flow.h"
#include "career/match_report.h"
#include "runtime/runtime.h"
#include "runtime/wideview.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <filesystem>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

static void write_bmp(const std::string& path, const uint32_t* px, int w, int h) {
    std::ofstream o(path, std::ios::binary);
    const uint32_t row = uint32_t(w) * 3, pad = (4 - row % 4) % 4, size = 54 + (row + pad) * h;
    auto u32 = [&](uint32_t v) { o.put(char(v)); o.put(char(v >> 8)); o.put(char(v >> 16)); o.put(char(v >> 24)); };
    auto u16 = [&](uint16_t v) { o.put(char(v)); o.put(char(v >> 8)); };
    o.put('B'); o.put('M'); u32(size); u32(0); u32(54);
    u32(40); u32(uint32_t(w)); u32(uint32_t(h)); u16(1); u16(24); u32(0); u32(size - 54); u32(2835); u32(2835); u32(0); u32(0);
    for (int y = h - 1; y >= 0; --y) {
        for (int x = 0; x < w; ++x) { uint32_t p = px[y * w + x]; o.put(char(p)); o.put(char(p >> 8)); o.put(char(p >> 16)); }
        for (uint32_t k = 0; k < pad; ++k) o.put(0);
    }
}

// SB2_TACTIC measurement (see the frame loop).
static const char* tactic_env = std::getenv("SB2_TACTIC");
static double depth_sum[3] = {}, depth_n = 0;

int main(int argc, char** argv) {
    if (std::getenv("SB2_UNBUFFERED")) std::setvbuf(stdout, nullptr, _IONBF, 0); // long runs: keep every line
    if (argc < 3) {
        std::fprintf(stderr, "usage: sb2run <memory.bin> <disk.adf> [frames] [screenshot-prefix]\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<uint8_t> mem((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (mem.size() != m68k::kRamSize) { std::fprintf(stderr, "bad memory image\n"); return 1; }
    const int frames = argc > 3 ? std::atoi(argv[3]) : 250;
    const std::string shot = argc > 4 ? argv[4] : "";

    amiga::Machine m;
    m.game_disk = sb2::Adf::load(argv[2]).bytes();
    m.blitter_timing = std::getenv("SB2_INSTANT_BLIT") == nullptr;
    // Game module: $SB2_GAME, else next to the executable; SB2_GAME=none forces the interpreter.
    std::string mod_path = (std::filesystem::absolute(argv[0]).parent_path() / sb2::game_module_filename()).u8string();
    if (const char* g = std::getenv("SB2_GAME")) mod_path = g;
    sb2::GameModuleHandle mod;
    if (mod_path != "none") {
        mod = sb2::load_game_module(mod_path);
        if (!mod) std::fprintf(stderr, "game module %s: %s (interpreter only)\n", mod_path.c_str(), mod.error.c_str());
    }
    sb2::Runtime rt(m, mod ? mod.module->blocks : nullptr, mod ? mod.module->block_count : 0);
    const auto t0 = std::chrono::steady_clock::now();
    uint16_t checksum = uint16_t(mem[0x80] << 8 | mem[0x81]);
    // SB2_SAVE_AT=<frame>:<file> writes a save state there that the game loads with F8
    // (tied to the unpatched image, like the game's own states).
    const uint32_t game_id = sb2::crc32(mem.data(), mem.size());
    int save_at = -1;
    std::string save_file;
    if (const char* sa = std::getenv("SB2_SAVE_AT")) {
        const std::string v = sa;
        const size_t colon = v.find(':');
        if (colon != std::string::npos) { save_at = std::atoi(v.c_str()); save_file = v.substr(colon + 1); }
    }
    if (std::getenv("SB2_CAREER")) // endless league (Phase A2)
        std::printf("endless league patch: %s\n", sb2::career::apply_endless_league(mem) ? "applied" : "FAILED");
    if (std::getenv("SB2_CUP"))
        std::printf("career cup patch: %s\n", sb2::career::apply_career_cup(mem) ? "applied" : "FAILED");
    rt.reset(mem, checksum);
    // SB2_SAVEDISK=<base>: keep the save disk in <base>.adf / <base>.map across runs.
    const char* savedisk = std::getenv("SB2_SAVEDISK");
    if (savedisk) {
        std::ifstream d(std::string(savedisk) + ".adf", std::ios::binary), w(std::string(savedisk) + ".map", std::ios::binary);
        std::vector<uint8_t> disk((std::istreambuf_iterator<char>(d)), std::istreambuf_iterator<char>());
        std::vector<uint8_t> map((std::istreambuf_iterator<char>(w)), std::istreambuf_iterator<char>());
        if (disk.size() == m.save_disk.size() && map.size() == m.save_written.size()) {
            m.save_disk = std::move(disk);
            m.save_written = std::move(map);
            std::printf("save disk %s loaded\n", savedisk);
        }
    }
    if (const char* ls = std::getenv("SB2_LOAD_STATE")) { // start from a save state (game F5 or SB2_SAVE_AT)
        std::ifstream sin(ls, std::ios::binary);
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(sin)), std::istreambuf_iterator<char>());
        std::printf("load state %s: %s\n", ls, !data.empty() && m.load_state(data, game_id) ? "ok" : "FAILED");
    }
    sb2::career::SeasonWatcher seasons;
    sb2::career::MatchWatcher matches;
    sb2::career::CareerState career; // Enhanced career data (kept in memory; SB2_CAREER_DIR saves it)
    if (const char* mm = std::getenv("SB2_SEASON_MIN")) seasons.min_matches = std::atoi(mm);

    // SB2_POKE="<frame>:<hex addr>:<hex word>,..." writes 16-bit values into chip RAM (testing).
    struct Poke { int frame; uint32_t addr; uint16_t value; };
    std::vector<Poke> pokes;
    if (const char* pk = std::getenv("SB2_POKE")) {
        std::string s = pk;
        size_t p = 0;
        while (p < s.size()) {
            size_t e = s.find(',', p);
            if (e == std::string::npos) e = s.size();
            Poke k{};
            unsigned a = 0, v = 0;
            if (std::sscanf(s.substr(p, e - p).c_str(), "%d:%x:%x", &k.frame, &a, &v) == 3) {
                k.addr = a; k.value = uint16_t(v);
                pokes.push_back(k);
            }
            p = e + 1;
        }
    }

    // Optional input script: "fire@100-110,up@200-260,key45@300" (key = raw Amiga keycode, hex).
    struct Press { std::string what; int from, to; };
    std::vector<Press> script;
    if (argc > 5) {
        std::string s = argv[5];
        size_t p = 0;
        while (p < s.size()) {
            size_t e = s.find(',', p);
            if (e == std::string::npos) e = s.size();
            std::string tok = s.substr(p, e - p);
            size_t at = tok.find('@'), dash = tok.find('-', at);
            Press pr{tok.substr(0, at), std::atoi(tok.c_str() + at + 1), 0};
            pr.to = dash == std::string::npos ? pr.from : std::atoi(tok.c_str() + dash + 1);
            script.push_back(pr);
            p = e + 1;
        }
    }

    // Optional profile: SB2_PROFILE=<from>-<to> (frames) -> CPU time per code block.
    std::map<uint32_t, uint64_t> profile;
    int prof_from = -1, prof_to = -1;
    if (const char* p = std::getenv("SB2_PROFILE")) std::sscanf(p, "%d-%d", &prof_from, &prof_to);

    // Save-state check: SB2_STATE_TEST=<frame> saves a state there, runs to the end,
    // loads the state, runs to the end again and compares the two outcomes.
    const int state_at = std::getenv("SB2_STATE_TEST") ? std::atoi(std::getenv("SB2_STATE_TEST")) : -1;
    std::vector<uint8_t> snapshot;
    bool replaying = false;
    uint32_t first_crc = 0;
    uint64_t first_cycles = 0;

    for (int f = 0; f < frames; ++f) {
        if (f == state_at && !replaying) snapshot = m.save_state(1);
        if (f == save_at && !replaying) {
            const auto data = m.save_state(game_id);
            std::ofstream o(save_file, std::ios::binary);
            o.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
            std::printf("frame %d: state saved to %s\n", f, save_file.c_str());
        }
        rt.profile = (f >= prof_from && f < prof_to) ? &profile : nullptr;
        for (int p = 0; p < 2; ++p)
            m.input.fire[p] = m.input.up[p] = m.input.down[p] = m.input.left[p] = m.input.right[p] = false;
        for (const auto& pr : script) {
            if (f < pr.from || f > pr.to) continue;
            // A trailing "2" addresses player 2 (fire2, up2, pulse2, ...).
            const bool p2 = pr.what.size() > 1 && pr.what.back() == '2' && pr.what.rfind("key", 0) != 0;
            const int p = p2 ? 1 : 0;
            const std::string what = p2 ? pr.what.substr(0, pr.what.size() - 1) : pr.what;
            if (what == "fire") m.input.fire[p] = true;
            else if (what == "up") m.input.up[p] = true;
            else if (what == "down") m.input.down[p] = true;
            else if (what == "left") m.input.left[p] = true;
            else if (what == "right") m.input.right[p] = true;
            else if (what == "pulse" && (f - pr.from) % 200 < 3) m.input.fire[p] = true; // fire every 4 s
            else if (pr.what.rfind("key", 0) == 0 && f == pr.from) {
                uint8_t code = uint8_t(std::stoul(pr.what.substr(3), nullptr, 16));
                m.input.keys.push_back(code);
                m.input.keys.push_back(uint8_t(code | 0x80));
            }
        }
        if (std::getenv("SB2_AUTOEXIT")) {
            // Test autopilot: keep the manager/transfer/gym keypad cursor on EXIT
            // (third entry of each 12-byte keypad table), so fire pulses go straight on.
            const uint32_t cur = uint32_t(m.ram[0x3c80]) << 24 | m.ram[0x3c81] << 16 | m.ram[0x3c82] << 8 | m.ram[0x3c83];
            static const uint32_t kTables[3][2] = {{0x3dac, 0x3e24}, {0x3e54, 0x3ecc}, {0x3efc, 0x3f74}};
            for (const auto& t : kTables)
                if (cur >= t[0] && cur < t[1]) {
                    const uint32_t exit = t[0] + 0x18;
                    m.ram[0x3c80] = 0; m.ram[0x3c81] = 0; m.ram[0x3c82] = uint8_t(exit >> 8); m.ram[0x3c83] = uint8_t(exit);
                    m.ram[0x3c84] = 0; m.ram[0x3c85] = 0; m.ram[0x3c86] = 0; m.ram[0x3c87] = 2;
                }
        }
        if (std::getenv("SB2_FORCE_WIN")) { // test only: Brutal Deluxe (our_team) leads 50:0 in every match
            const uint32_t our = uint32_t(m.ram[0x1c2]) << 24 | m.ram[0x1c3] << 16 | m.ram[0x1c4] << 8 | m.ram[0x1c5];
            if (our == 0x7b50) { m.ram[0x52a0] = 0; m.ram[0x52a1] = 50; m.ram[0x52a2] = 0; m.ram[0x52a3] = 0; }
        }
        for (const auto& k : pokes)
            if (k.frame == f) { m.ram[k.addr & 0x7fffe] = uint8_t(k.value >> 8); m.ram[(k.addr & 0x7fffe) + 1] = uint8_t(k.value); }
        if (f % 25 == 0 && std::getenv("SB2_SPRITEWATCH")) { // in-match values of player 1's 9 field sprites
            static std::string last[9];
            for (int i = 0; i < 9; ++i) {
                const uint32_t sp = (uint32_t(m.ram[0x6bda + i * 4 + 1]) << 16 | m.ram[0x6bda + i * 4 + 2] << 8 | m.ram[0x6bda + i * 4 + 3]);
                std::string cur;
                for (int k = 0x48; k < 0x50; ++k) cur += " " + std::to_string(m.ram[sp + uint32_t(k)]);
                if (cur != last[i]) {
                    std::printf("frame %d: sprite %d:%s\n", f, i, cur.c_str());
                    last[i] = cur;
                }
            }
        }
        if (f % 25 == 0 && std::getenv("SB2_SQUADWATCH")) { // report every change of an own-squad stats block
            static std::string last[12];
            for (int i = 0; i < 12; ++i) {
                auto L = [&](uint32_t a) { return uint32_t(m.ram[a]) << 24 | m.ram[a + 1] << 16 | m.ram[a + 2] << 8 | m.ram[a + 3]; };
                const uint32_t pl = L(0x5a64 + uint32_t(i) * 4) & 0xffffff, st = L(pl) & 0xffffff;
                std::string cur = sb2::career::game_string(m.ram, L(pl + 4) & 0xffffff);
                for (int k = 0; k < 11; ++k) cur += " " + std::to_string(m.ram[st + uint32_t(k)]);
                if (cur != last[i]) {
                    if (!last[i].empty()) std::printf("frame %d: slot %d: %s -> %s\n", f, i, last[i].c_str(), cur.c_str());
                    last[i] = cur;
                }
            }
        }
        if (f % 25 == 0) {
            // Same career flow as the game (src/career/career_flow.cpp).
            static sb2::career::CareerOptions opt = [] {
                sb2::career::CareerOptions o;
                o.development = std::getenv("SB2_DEVELOP") != nullptr;
                o.budget = std::getenv("SB2_BUDGET") != nullptr;
                o.contracts = o.budget;
                o.evolution = std::getenv("SB2_EVOLVE") != nullptr;
                o.market = std::getenv("SB2_CAREER") != nullptr && std::getenv("SB2_NO_MARKET") == nullptr;
                return o;
            }();
            sb2::career::SeasonRecord rec;
            if (seasons.update(m.ram, rec)) {
                const size_t dev0 = career.development.size(), fin0 = career.finance.size();
                const auto res = sb2::career::on_season_end(m.ram, career, rec, opt);
                std::printf("frame %d: %s\n", f, career.history.back().c_str());
                for (size_t i = dev0; i < career.development.size(); ++i)
                    std::printf("frame %d: %s\n", f, career.development[i].c_str());
                for (size_t i = fin0; i < career.finance.size(); ++i)
                    std::printf("frame %d: finance: %s\n", f, career.finance[i].c_str());
                if (opt.evolution) std::printf("frame %d: league evolution +%.2f per value\n", f, res.evolution);
                if (std::getenv("SB2_REVIEW"))
                    for (const auto& l : res.summary) std::printf("frame %d: review | %s\n", f, l.c_str());
            }
            std::vector<sb2::career::PlayerTally> match;
            if (matches.update(m.ram, match)) {
                const int before = sb2::career::cash(m.ram, 0);
                const int wages = sb2::career::on_match(m.ram, career, match, opt);
                std::printf("frame %d: match counted (%zu players)", f, match.size());
                if (opt.budget) std::printf(", cash %d, wages %d -> %d", before, wages, sb2::career::cash(m.ram, 0));
                std::printf("\n");
            }
        }
        rt.watch_pc[0] = sb2::kDrawGame;
        rt.watch_pc[1] = sb2::kReplayFrame;
        rt.watch_hits = 0;
        if (!rt.run_frame()) {
            std::fprintf(stderr, "frame %d: %s\n", f, rt.error.c_str());
            break;
        }
        // SB2_WIDE=WxH: renders the wide match view after every drawn match frame (the
        // match must run on unchanged); screenshots then show it as <shot>w<frame>.bmp.
        static const char* wide_env = std::getenv("SB2_WIDE");
        static sb2::WideView wide;
        static int wide_frames = 0, wide_fail = 0;
        static uint32_t wide_last_hits = 0;
        if (wide_env && (rt.watch_hits & 1)) {
            int ww = 640, wh = 368;
            std::sscanf(wide_env, "%dx%d", &ww, &wh);
            if (sb2::render_wide_view(m, rt, ww, wh, wide)) ++wide_frames; else ++wide_fail;
        }
        // SB2_REPORT=1: match report (both modes' overlay) printed when a match ends.
        static const bool report_env = std::getenv("SB2_REPORT") != nullptr;
        static sb2::career::MatchReport report;
        if (report_env && report.update(m.ram, sb2::is_match_display(m))) {
            std::printf("frame %d: %s\n", f, report.summary().c_str());
            for (const auto& page : report.pages())
                for (const auto& line : page) std::printf("  | %s\n", line.c_str());
        }
        if (std::getenv("SB2_COPPER") && (f % 25 == 0 || rt.watch_hits != wide_last_hits))
            std::printf("f%d cop=%06x match=%d hits=%u\n", f, m.copper_list(), int(sb2::is_match_display(m)),
                        rt.watch_hits);
        wide_last_hits = rt.watch_hits;
        if (wide_env && f == frames - 1) std::printf("wide view: %d frames, %d failed\n", wide_frames, wide_fail);
        { // the game's own saves/loads on the save disk
            static uint32_t seen[4] = {};
            const uint32_t now[4] = {m.league_saves, m.league_loads, m.cup_saves, m.cup_loads};
            static const char* const names[4] = {"league save", "league load", "cup save", "cup load"};
            for (int k = 0; k < 4; ++k)
                if (now[k] != seen[k]) { std::printf("frame %d: save disk %s (%u)\n", f, names[k], now[k]); seen[k] = now[k]; }
        }
        // SB2_TACTIC=1 attacking / 2 defensive (Enhanced team tactic, every frame like the game);
        // SB2_TACTIC=0 only measures. Prints where player 1's outfield players stood on average.
        if (tactic_env) {
            const int t = std::atoi(tactic_env);
            if (t > 0) sb2::career::apply_tactic(m.ram, sb2::career::Tactic(t));
            if (f > 4300) {
                // Distance from the own goal line, per line (1 defence, 2 midfield, 3+4 attack).
                for (int i = 0; i < 9; ++i) {
                    const uint32_t sp = (uint32_t(m.ram[0x6bda + i * 4 + 1]) << 16 | m.ram[0x6bda + i * 4 + 2] << 8 |
                                         m.ram[0x6bda + i * 4 + 3]);
                    const int grp = m.ram[sp + 0x47];
                    if (grp < 1 || grp > 4) continue;
                    const int y = m.ram[sp + 0x16] << 8 | m.ram[sp + 0x17];
                    const double depth = m.ram[sp + 0x46] ? y - 0x30 : 0x450 - y;
                    depth_sum[std::min(grp, 3) - 1] += depth;
                }
                depth_n += 1;
            }
        }
        if (const char* w = std::getenv("SB2_WATCH")) { // comma-separated hex addresses, printed per frame
            std::string s = w;
            std::printf("f%d pc=%06x sp=%06x [", f, m.cpu.pc, m.cpu.a[7]);
            for (int k = 0; k < 6; ++k) std::printf(" %06x", m68k::rd32(m.cpu, m.cpu.a[7] + 4 * k) & 0xffffff);
            std::printf(" ]");
            size_t p = 0;
            while (p < s.size()) {
                size_t e = s.find(',', p);
                if (e == std::string::npos) e = s.size();
                uint32_t a = uint32_t(std::stoul(s.substr(p, e - p), nullptr, 16));
                std::printf(" %06x=%02x", a, m.ram[a & 0x7ffff]);
                p = e + 1;
            }
            std::printf("\n");
        }
        static const int shot_every = std::getenv("SB2_SHOT_EVERY") ? std::max(1, std::atoi(std::getenv("SB2_SHOT_EVERY"))) : 50;
        static const int shot_from = std::getenv("SB2_SHOT_FROM") ? std::atoi(std::getenv("SB2_SHOT_FROM")) : 0;
        if (!shot.empty() && shot != "-" && f + 1 >= shot_from && (f + 1) % shot_every == 0)
        {
            write_bmp(shot + std::to_string(f + 1) + ".bmp", m.framebuffer.data(), amiga::kFbWidth, amiga::kFbHeight);
            if (wide_env && !wide.idx.empty()) {
                std::vector<uint32_t> px(size_t(wide.w) * wide.h);
                sb2::wide_view_rgb(wide, m, 18, px.data(), wide.w);
                write_bmp(shot + "w" + std::to_string(f + 1) + ".bmp", px.data(), wide.w, wide.h);
            }
        }
        if (f == frames - 1 && state_at >= 0 && !snapshot.empty()) {
            const uint32_t crc = sb2::crc32(m.ram.data(), m.ram.size());
            if (!replaying) {
                first_crc = crc;
                first_cycles = m.cpu.cycles;
                if (!m.load_state(snapshot, 1)) { std::printf("state test: load failed\n"); break; }
                std::printf("state test: %zu bytes saved at frame %d, replaying\n", snapshot.size(), state_at);
                replaying = true;
                f = state_at - 1;
            } else {
                std::printf("state test: %s (ram %08x/%08x, cycles %llu/%llu)\n",
                            crc == first_crc && m.cpu.cycles == first_cycles ? "IDENTICAL" : "DIFFERENT", first_crc, crc,
                            (unsigned long long)first_cycles, (unsigned long long)m.cpu.cycles);
            }
        }
    }
    if (const char* wav = std::getenv("SB2_WAV")) { // dump all audio produced
        std::ofstream o(wav, std::ios::binary);
        const uint32_t bytes = uint32_t(m.audio_out.size() * 2);
        auto u32 = [&](uint32_t v) { o.write(reinterpret_cast<const char*>(&v), 4); };
        auto u16 = [&](uint16_t v) { o.write(reinterpret_cast<const char*>(&v), 2); };
        o.write("RIFF", 4); u32(36 + bytes); o.write("WAVEfmt ", 8); u32(16); u16(1); u16(2);
        u32(amiga::kAudioRate); u32(amiga::kAudioRate * 4); u16(4); u16(16); o.write("data", 4); u32(bytes);
        o.write(reinterpret_cast<const char*>(m.audio_out.data()), bytes);
    }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("time=%.2fs (%.0f frames/s)\n", secs, m.frame / secs);
    const auto& c = m.cpu;
    std::printf("frames=%u cycles=%llu pc=%06x sr=%04x blocks=%llu interp=%llu irqs=%llu blits=%llu\n", m.frame,
                (unsigned long long)c.cycles, c.pc, m68k::get_sr(c), (unsigned long long)rt.blocks_run,
                (unsigned long long)rt.interp_steps, (unsigned long long)rt.interrupts, (unsigned long long)m.blits);
    std::printf("interpreted entry points: %zu\n", rt.interp_entries.size());
    std::printf("blit stall cycles: %llu\n", (unsigned long long)m.blit_wait_cycles);
    if (!career.totals.empty())
        for (const auto& line : sb2::career::tally_page(career.totals, false)) std::printf("%s\n", line.c_str());
    if (!career.seasons.empty())
        for (const auto& line : sb2::career::history_page(m.ram, career.seasons, false)) std::printf("%s\n", line.c_str());
    if (!career.roster.empty())
        for (const auto& line : sb2::career::squad_page(m.ram, career.roster, false)) std::printf("%s\n", line.c_str());
    if (const char* dir = std::getenv("SB2_CAREER_DIR")) sb2::career::save_career(dir, career);
    if (!profile.empty()) {
        const double total = double(prof_to - prof_from) * amiga::kCyclesPerFrame;
        std::vector<std::pair<uint64_t, uint32_t>> top;
        uint64_t sum = 0;
        for (auto& kv : profile) { top.push_back({kv.second, kv.first}); sum += kv.second; }
        std::sort(top.rbegin(), top.rend());
        std::printf("profile frames %d-%d: blocks account for %.1f%% of CPU time\n", prof_from, prof_to, 100.0 * sum / total);
        for (size_t k = 0; k < top.size() && k < 15; ++k)
            std::printf("  %06x  %5.1f%%\n", top[k].second, 100.0 * top[k].first / total);
    }
    if (tactic_env && depth_n > 0)
        std::printf("tactic %s: mean distance from own goal line: defence %.0f, midfield %.0f, attack %.0f\n", tactic_env,
                    depth_sum[0] / (2 * depth_n), depth_sum[1] / (3 * depth_n), depth_sum[2] / (3 * depth_n));
    if (savedisk) {
        std::ofstream d(std::string(savedisk) + ".adf", std::ios::binary), w(std::string(savedisk) + ".map", std::ios::binary);
        d.write(reinterpret_cast<const char*>(m.save_disk.data()), std::streamsize(m.save_disk.size()));
        w.write(reinterpret_cast<const char*>(m.save_written.data()), std::streamsize(m.save_written.size()));
    }
    if (const char* ro = std::getenv("SB2_RAM_OUT")) { // chip RAM at the end (for sb2career)
        std::ofstream o(ro, std::ios::binary);
        o.write(reinterpret_cast<const char*>(m.ram.data()), std::streamsize(m.ram.size()));
    }
    std::ofstream d("discovered.txt");
    for (uint32_t a : rt.interp_entries) { char b[16]; std::snprintf(b, sizeof b, "%06x\n", a); d << b; }
    return 0;
}
