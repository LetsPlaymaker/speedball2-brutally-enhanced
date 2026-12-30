#include "launcher_ui.h"
#include "frontend/diag.h"

#include "career/career.h"
#include "core/adf.h"
#include "core/gamedata.h"
#include "frontend/armor.h"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace sb2 {
namespace {

constexpr int kW = 640, kH = 400; // logical launcher canvas
constexpr int kCols = (kW - 48) / 8;

enum class State { NeedDisk, Building, Ready, NoCompiler, Failed };

struct Shared {
    std::mutex mu;
    std::deque<std::string> log;
    float progress = 0;
    bool done = false;
    BuildResult result = BuildResult::Ok;
    std::string message;
    std::string picked; // from the file dialog (may arrive on another thread)
};

std::vector<std::string> wrap(const std::string& text, size_t cols) {
    std::vector<std::string> out;
    size_t p = 0;
    while (p <= text.size()) {
        size_t nl = text.find('\n', p);
        std::string para = text.substr(p, nl == std::string::npos ? std::string::npos : nl - p);
        while (para.size() > cols) {
            size_t cut = para.rfind(' ', cols);
            if (cut == std::string::npos || cut == 0) cut = cols;
            out.push_back(para.substr(0, cut));
            para = para.substr(cut + (para[cut] == ' ' ? 1 : 0));
        }
        out.push_back(para);
        if (nl == std::string::npos) break;
        p = nl + 1;
    }
    return out;
}

// The SDL debug font is ASCII only: spell out German umlauts.
std::string ascii(const std::string& s) {
    static const std::pair<const char*, const char*> map[] = {
        {"\xc3\xa4", "ae"}, {"\xc3\xb6", "oe"}, {"\xc3\xbc", "ue"}, {"\xc3\x84", "Ae"},
        {"\xc3\x96", "Oe"}, {"\xc3\x9c", "Ue"}, {"\xc3\x9f", "ss"}};
    std::string out = s;
    for (auto& [from, to] : map)
        for (size_t p; (p = out.find(from)) != std::string::npos;) out.replace(p, 2, to);
    return out;
}

void text(SDL_Renderer* r, float x, float y, const std::string& s, float scale, Uint8 cr, Uint8 cg, Uint8 cb) {
    SDL_SetRenderScale(r, scale, scale);
    SDL_SetRenderDrawColor(r, cr, cg, cb, 255);
    SDL_RenderDebugText(r, x / scale, y / scale, ascii(s).c_str());
    SDL_SetRenderScale(r, 1, 1);
}


// The picture the game shows after a won match (the cheering faces): overlay file 12
// of the game disk, an IFF ILBM. Read from the user's own disk - nothing is shipped.
// Returns the top-left 320x200 as XRGB.
// File `n` of the game disk's overlay directory (sector 622, as read_overlay reads it):
// start sector and sector count at 0x10 + 4n. Empty if not there.
std::vector<uint8_t> disk_overlay(const std::vector<uint8_t>& disk, size_t n) {
    constexpr size_t kDir = 622 * 512;
    if (disk.size() < kDir + 512 || std::memcmp(&disk[kDir], "CA1990", 6) != 0 || 0x14 + 4 * n > 512) return {};
    auto be16 = [&](size_t p) { return size_t(disk[p]) << 8 | disk[p + 1]; };
    const size_t start = be16(kDir + 0x10 + 4 * n) * 512, len = be16(kDir + 0x12 + 4 * n) * 512;
    if (start + len > disk.size()) return {};
    return std::vector<uint8_t>(disk.begin() + std::ptrdiff_t(start), disk.begin() + std::ptrdiff_t(start + len));
}

bool victory_picture(const std::vector<uint8_t>& disk, std::vector<uint32_t>& out) {
    const std::vector<uint8_t> file = disk_overlay(disk, 12);
    const size_t len = file.size();
    if (len < 12 || std::memcmp(file.data(), "FORM", 4) != 0) return false;
    const uint8_t* f = file.data();
    auto be32 = [&](size_t p) { return uint32_t(f[p]) << 24 | uint32_t(f[p + 1]) << 16 | uint32_t(f[p + 2]) << 8 | f[p + 3]; };
    int w = 0, h = 0, planes = 0, comp = 0;
    std::vector<uint32_t> cmap;
    const uint8_t* body = nullptr;
    size_t body_len = 0;
    for (size_t p = 12; p + 8 <= len;) {
        const uint32_t n = be32(p + 4);
        if (p + 8 + n > len) break;
        if (std::memcmp(f + p, "BMHD", 4) == 0 && n >= 20) {
            w = int(f[p + 8]) << 8 | f[p + 9];
            h = int(f[p + 10]) << 8 | f[p + 11];
            planes = f[p + 16];
            comp = f[p + 18];
        } else if (std::memcmp(f + p, "CMAP", 4) == 0) {
            for (uint32_t i = 0; i + 2 < n; i += 3)
                cmap.push_back(uint32_t(f[p + 8 + i]) << 16 | uint32_t(f[p + 9 + i]) << 8 | f[p + 10 + i]);
        } else if (std::memcmp(f + p, "BODY", 4) == 0) {
            body = f + p + 8;
            body_len = n;
        }
        p += 8 + n + (n & 1);
    }
    if (!body || w < 320 || h < 200 || planes < 1 || planes > 8 || cmap.empty()) return false;
    const size_t row_bytes = size_t((w + 15) / 16) * 2;
    std::vector<uint8_t> row(row_bytes * size_t(planes));
    out.assign(320 * 200, 0);
    size_t i = 0;
    for (int y = 0; y < 200; ++y) {
        for (int pl = 0; pl < planes; ++pl) {
            uint8_t* r = &row[size_t(pl) * row_bytes];
            size_t got = 0;
            while (got < row_bytes) {
                if (i >= body_len) return false;
                if (comp == 0) { r[got++] = body[i++]; continue; }
                const int c = body[i++];
                if (c < 128) {
                    for (int k = 0; k <= c && got < row_bytes && i < body_len; ++k) r[got++] = body[i++];
                } else if (c > 128) {
                    if (i >= body_len) return false;
                    const uint8_t v = body[i++];
                    for (int k = 0; k < 257 - c && got < row_bytes; ++k) r[got++] = v;
                }
            }
        }
        for (int x = 0; x < 320; ++x) {
            size_t v = 0;
            for (int pl = 0; pl < planes; ++pl)
                if (row[size_t(pl) * row_bytes + size_t(x / 8)] & (0x80 >> (x & 7))) v |= size_t(1) << pl;
            out[size_t(y) * 320 + size_t(x)] = 0xff000000u | (v < cmap.size() ? cmap[v] : 0);
        }
    }
    return true;
}

} // namespace

// A 16x10 pixel flag, 2 screen pixels per flag pixel: German or British.
// Dimmed when not chosen.
void draw_flag(SDL_Renderer* ren, float x, float y, bool german, bool on) {
    for (int py = 0; py < 10; ++py)
        for (int px = 0; px < 16; ++px) {
            int r, g, b;
            if (german) {
                if (py < 3) r = g = b = 20;
                else if (py < 7) { r = 221; g = 0; b = 0; }
                else { r = 255; g = 206; b = 0; }
            } else {
                // Union Jack: blue field, white and red diagonals, white-edged red cross.
                const float cx = px + 0.5f, cy = py + 0.5f;
                const float d1 = std::fabs(cx * 10 - cy * 16) / 18.87f;          // to the line (0,0)-(16,10)
                const float d2 = std::fabs(cx * 10 + cy * 16 - 160) / 18.87f;    // to the line (0,10)-(16,0)
                const float d = std::min(d1, d2);
                const float ax = std::fabs(cx - 8), ay = std::fabs(cy - 5);
                r = 1; g = 33; b = 105;
                if (d < 1.3f) { r = g = b = 255; }
                if (d < 0.55f) { r = 200; g = 16; b = 46; }
                if (ax < 2.0f || ay < 2.0f) { r = g = b = 255; }
                if (ax < 1.0f || ay < 1.0f) { r = 200; g = 16; b = 46; }
            }
            if (!on) { r = r / 3 + 20; g = g / 3 + 25; b = b / 3 + 45; }
            SDL_SetRenderDrawColor(ren, Uint8(r), Uint8(g), Uint8(b), 255);
            const SDL_FRect c{x + 2.0f * px, y + 2.0f * py, 2, 2};
            SDL_RenderFillRect(ren, &c);
        }
}

std::string frontend_ascii(const std::string& s) { return ascii(s); }

// Indices are stored in settings.ini (team_own, ...): new colours only at the end.
const TeamColor kTeamColors[] = {
    {0x2277cc, "blue", "Blau"},           {0xcc5533, "red", "Rot"},
    {0x33aa44, "green", "Grün"},          {0xddbb22, "yellow", "Gelb"},
    {0xee8822, "orange", "Orange"},       {0x8844bb, "purple", "Lila"},
    {0x22aaaa, "turquoise", "Türkis"},    {0xdd5599, "pink", "Pink"},
    {0xd8d8d8, "white", "Weiß"},          {0x3a3a3a, "black", "Schwarz"},
    {0xccaa33, "gold", "Gold"},           {0x99a2ae, "silver", "Silber"},
    {0x1f3f8f, "navy", "Marineblau"},     {0x55aaee, "sky blue", "Himmelblau"},
    {0x8a1f2f, "bordeaux", "Bordeaux"},   {0x1f6a2f, "dark green", "Dunkelgrün"},
    {0x99cc22, "lime", "Limette"},        {0x55ddaa, "mint", "Mint"},
    {0x7a4a26, "brown", "Braun"},         {0xc8b48a, "beige", "Beige"},
    {0xb07ad8, "lilac", "Flieder"},       {0xcc22aa, "magenta", "Magenta"},
    {0x7a7a2a, "olive", "Oliv"},          {0x1f6f7f, "petrol", "Petrol"},
};
const int kTeamColorCount = int(sizeof kTeamColors / sizeof kTeamColors[0]);

namespace {
// The order the launcher and Shift+F4 step through: by hue, then white, silver, black.
const int kTeamColorOrder[] = {0, 12, 13, 23, 6, 17, 2, 15, 16, 22, 3, 10, 19, 4, 18, 1, 14, 7, 21, 5, 20, 8, 11, 9};
static_assert(sizeof kTeamColorOrder / sizeof kTeamColorOrder[0] == sizeof kTeamColors / sizeof kTeamColors[0]);

// CIE Lab of an sRGB colour (D65).
void to_lab(uint32_t c, double lab[3]) {
    auto lin = [](double u) { return u <= 0.04045 ? u / 12.92 : std::pow((u + 0.055) / 1.055, 2.4); };
    const double r = lin(double((c >> 16) & 255) / 255), g = lin(double((c >> 8) & 255) / 255), b = lin(double(c & 255) / 255);
    const double X = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047, Y = 0.2126 * r + 0.7152 * g + 0.0722 * b,
                 Z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
    auto f = [](double u) { return u > 0.008856 ? std::cbrt(u) : 7.787 * u + 16.0 / 116; };
    lab[0] = 116 * f(Y) - 16;
    lab[1] = 500 * (f(X) - f(Y));
    lab[2] = 200 * (f(Y) - f(Z));
}
} // namespace

int step_team_color(int index, int dir) {
    const int n = kTeamColorCount;
    int pos = -1; // -1: original
    for (int i = 0; i < n; ++i)
        if (kTeamColorOrder[i] == index) pos = i;
    pos = (pos + 1 + dir + (n + 1)) % (n + 1) - 1;
    return pos < 0 ? -1 : kTeamColorOrder[pos];
}

bool team_colors_similar(int a, int b) {
    if (a == b) return true;
    if (a < 0 || b < 0 || a >= kTeamColorCount || b >= kTeamColorCount) return false;
    if ((a == 0 && b == 6) || (a == 6 && b == 0)) return true; // blue / turquoise on the small helmets
    double la[3], lb[3];
    to_lab(kTeamColors[a].rgb, la);
    to_lab(kTeamColors[b].rgb, lb);
    const double d = std::sqrt((la[0] - lb[0]) * (la[0] - lb[0]) + (la[1] - lb[1]) * (la[1] - lb[1]) +
                               (la[2] - lb[2]) * (la[2] - lb[2]));
    return d < 46; // gold/yellow 13 ... purple/pink 45 (Lab distance)
}

const ArmorChoice kArmorChoices[] = {
    {0, "helmet stripe", "Helmstreifen"},
    {1, "helmet", "Helm"},
    {9, "helmet + gloves", "Helm + Handschuhe"},
    {3, "helmet + plates", "Helm + Platten"},
    {2, "plates", "Platten"},
    {7, "whole armour", "ganze Rüstung"},
    {15, "armour + gloves", "Rüstung + Handschuhe"},
};
const int kArmorChoiceCount = int(sizeof kArmorChoices / sizeof kArmorChoices[0]);

int next_armor_choice(int parts) {
    for (int i = 0; i < kArmorChoiceCount; ++i)
        if (kArmorChoices[i].parts == parts) return kArmorChoices[(i + 1) % kArmorChoiceCount].parts;
    return kArmorChoices[0].parts;
}

const ArmorChoice& armor_choice(int parts) {
    static ArmorChoice own{0, "own choice (armor_parts)", "eigene Auswahl (armor_parts)"};
    for (int i = 0; i < kArmorChoiceCount; ++i)
        if (kArmorChoices[i].parts == parts) return kArmorChoices[i];
    own.parts = parts;
    return own;
}

int team_color_for_opponent(int own, uint32_t key) {
    int cand[32], n = 0;
    for (int i = 0; i < kTeamColorCount; ++i)
        if (!team_colors_similar(i, own)) cand[n++] = i;
    if (n == 0) return own;
    const uint32_t h = (key ^ (key >> 13)) * 2654435761u;
    return cand[(h >> 16) % uint32_t(n)];
}

LauncherOutcome run_launcher(SDL_Window* win, SDL_Renderer* ren, const BuildPaths& paths, LauncherStart start,
                             const fs::path& disk, const std::string& note, GameMode& mode,
                             std::vector<LauncherOption>& options, int& skip_intro, int& smooth, int& camera,
                             int& speed, int& team_colors, int& armor_parts, int& stereo, int& difficulty,
                             int& language,
                             bool enhanced_available) {
    (void)win; // the window is the renderer's; kept in the signature for the caller
    // Tests: SB2_LAUNCHER_SHOT=<prefix> saves a BMP every 2 seconds.
    const char* shot = SDL_getenv("SB2_LAUNCHER_SHOT");
    SDL_SetRenderLogicalPresentation(ren, kW, kH, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_ShowCursor();
    // Language: as set, otherwise the system's.
    auto apply_language = [&] {
        if (language == 1 || language == 2) { set_german(language == 1); return; }
        int n = 0;
        SDL_Locale** loc = SDL_GetPreferredLocales(&n);
        set_german(loc && n > 0 && loc[0]->language && SDL_strcmp(loc[0]->language, "de") == 0);
        SDL_free(loc);
    };
    apply_language();
    auto toggle_language = [&] {
        language = std::string(tr("en", "de")) == "de" ? 2 : 1;
        apply_language();
    };
    auto next_speed = [&] { speed = speed >= 120 ? 80 : speed + 10; };
    auto prev_speed = [&] { speed = speed <= 80 ? 120 : speed - 10; };
    // From the player's own disk, once it is there: the victory picture as background and
    // the player sprites with the game's colours for the armour preview.
    struct Art {
        bool tried = false;
        SDL_Texture* bg = nullptr;
        ArmorPainter armor;
        bool armor_ok = false;
        uint16_t pal[16] = {};
    };
    Art art;
    auto load_art = [&](const std::vector<fs::path>& candidates) {
        art.tried = true;
        for (const auto& p : candidates) {
            if (p.empty()) continue;
            try {
                const Adf adf = Adf::load(p.u8string());
                std::vector<uint32_t> pic;
                if (!art.bg && victory_picture(adf.bytes(), pic)) {
                    art.bg = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, 320, 200);
                    if (art.bg) {
                        SDL_UpdateTexture(art.bg, nullptr, pic.data(), 320 * 4);
                        SDL_SetTextureScaleMode(art.bg, SDL_SCALEMODE_NEAREST);
                    }
                }
                GameData gd = build_game_data(adf);
                // The match sprites (players included) come from overlay 18, which the game
                // loads to sprites_game_misc (0x3a2d6) - not in the start image.
                const std::vector<uint8_t> ov = disk_overlay(adf.bytes(), 18);
                constexpr size_t kSpritesGameMisc = 0x3a2d6;
                if (ov.empty() || kSpritesGameMisc + ov.size() > gd.memory.size()) continue;
                std::copy(ov.begin(), ov.end(), gd.memory.begin() + std::ptrdiff_t(kSpritesGameMisc));
                art.armor_ok = art.armor.prepare(gd.memory);
                for (int i = 0; i < 16; ++i) art.pal[i] = uint16_t(gd.memory[0xf2 + 2 * i] << 8 | gd.memory[0xf3 + 2 * i]);
                if (art.armor_ok) return;
            } catch (const std::exception&) {
            }
        }
    };
    bool adv_page = false; // the settings page of ENHANCED (extras for the original game)
    int adv_sel = 0;
    constexpr int kAdvRows = 8;
    auto armor_step = [&](int dir) {
        int i = 0;
        for (int k = 0; k < kArmorChoiceCount; ++k)
            if (kArmorChoices[k].parts == armor_parts) i = k;
        armor_parts = kArmorChoices[(i + dir + kArmorChoiceCount) % kArmorChoiceCount].parts;
        if (!team_colors) team_colors = 3; // the parts need a team colour: green, as the default
    };
    // Changes the value of a settings row one step forward (+1) or back (-1).
    auto adv_change = [&](int row, int dir) {
        switch (row) {
        case 0: skip_intro ^= 1; break;
        case 1: { // original -> sharp -> smoothed
            static const int order[3] = {0, 2, 1};
            int i = smooth == 2 ? 1 : smooth == 1 ? 2 : 0;
            smooth = order[(i + dir + 3) % 3];
            break;
        }
        case 2: camera = (camera + dir + 6) % 6; break;
        case 3: if (dir > 0) next_speed(); else prev_speed(); break;
        case 4: team_colors = step_team_color(team_colors - 1, dir) + 1; break;
        case 5: armor_step(dir); break;
        case 6: { // stereo width: original (hard left/right), 75, 50, 25 %, mono
            static const int widths[5] = {100, 75, 50, 25, 0};
            int i = 0;
            for (int k = 0; k < 5; ++k)
                if (widths[k] == stereo) i = k;
            stereo = widths[(i + dir + 5) % 5];
            break;
        }
        case 7: difficulty = std::clamp(difficulty + dir, -2, 2); break;
        default: break;
        }
    };
    if (!enhanced_available) mode = GameMode::Classic;
    // Heap-allocated so a build still running when the window is closed can finish detached.
    auto shp = std::make_shared<Shared>();
    Shared& sh = *shp;
    std::thread worker;
    State state = State::NeedDisk;
    std::string message = note;

    fs::path building_adf;     // the disk being built from (for the background picture)
    Uint64 build_started = 0;  // ms, for the elapsed time on the build page
    auto start_build = [&](const fs::path& adf) {
        if (worker.joinable()) worker.join();
        {
            std::lock_guard<std::mutex> l(sh.mu);
            sh.log.clear();
            sh.progress = 0;
            sh.done = false;
        }
        state = State::Building;
        message.clear();
        building_adf = adf;
        build_started = SDL_GetTicks();
        worker = std::thread([shp, adf, paths] {
            Shared& sh = *shp;
            BuildCallbacks cb;
            cb.log = [&sh](const std::string& s) {
                diag_log("build: " + s); // also in speedball2.log, for bug reports
                std::lock_guard<std::mutex> l(sh.mu);
                sh.log.push_back(s);
                while (sh.log.size() > 12) sh.log.pop_front();
            };
            cb.progress = [&sh](float p) { std::lock_guard<std::mutex> l(sh.mu); sh.progress = p; };
            std::string msg;
            BuildResult r = build_game(adf, paths, cb, msg);
            std::lock_guard<std::mutex> l(sh.mu);
            sh.result = r;
            sh.message = msg;
            sh.done = true;
        });
    };

    // A disk image lying in the game's folder is found by itself (checked once per
    // file: it must be a Speedball 2 disk the game can be made from).
    fs::path found_adf;
    std::vector<fs::path> rejected;
    std::vector<std::pair<std::string, uintmax_t>> seen_files;
    auto scan_folder = [&] {
        std::error_code ec;
        std::vector<std::pair<std::string, uintmax_t>> files;
        // The disks folder (where the package asks for it) and the game's folder itself.
        for (const fs::path& dir : {paths.exe_dir / "disks", paths.exe_dir}) {
            if (!fs::is_directory(dir, ec)) continue;
            for (const auto& e : fs::directory_iterator(dir, ec)) {
                std::string ext = e.path().extension().u8string();
                for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
                if (ext == ".adf" && e.is_regular_file(ec)) files.push_back({e.path().u8string(), e.file_size(ec)});
            }
        }
        std::sort(files.begin(), files.end());
        if (files == seen_files) return;
        seen_files = files;
        found_adf.clear();
        for (const auto& [name, size] : files) {
            const fs::path f = fs::u8path(name);
            if (std::find(rejected.begin(), rejected.end(), f) != rejected.end()) continue;
            try {
                build_game_data(Adf::load(name));
                found_adf = f;
                break;
            } catch (const std::exception&) {
            }
        }
    };

    // Another disk: no system file dialog (Windows would remember its folders in the
    // registry - nothing of the game is kept outside its folder). The disk screen asks for
    // the .adf in the disks folder or dropped onto the window.
    auto choose_file = [&] {
        state = State::NeedDisk;
        message.clear();
        seen_files.clear();
    };
    if (start == LauncherStart::Build) start_build(disk);
    else if (start == LauncherStart::Menu) state = State::Ready;

    // Tests: SB2_LAUNCHER_KEYS="<tick>:<key name>,..." presses keys at the given ticks.
    std::vector<std::pair<Uint64, SDL_Scancode>> test_keys;
    struct TestClick { Uint64 tick; float x, y; Uint8 button; };
    std::vector<TestClick> test_clicks; // "<tick>:click@x@y" / "rclick@x@y", launcher canvas coordinates
    if (const char* tk = SDL_getenv("SB2_LAUNCHER_KEYS")) {
        std::string all = tk;
        size_t pos = 0;
        while (pos < all.size()) {
            size_t comma = all.find(',', pos);
            if (comma == std::string::npos) comma = all.size();
            const std::string item = all.substr(pos, comma - pos);
            const size_t colon = item.find(':');
            if (colon != std::string::npos) {
                const std::string what = item.substr(colon + 1);
                float cx = 0, cy = 0;
                if (std::sscanf(what.c_str(), "click@%f@%f", &cx, &cy) == 2)
                    test_clicks.push_back({std::stoull(item.substr(0, colon)), cx, cy, SDL_BUTTON_LEFT});
                else if (std::sscanf(what.c_str(), "rclick@%f@%f", &cx, &cy) == 2)
                    test_clicks.push_back({std::stoull(item.substr(0, colon)), cx, cy, SDL_BUTTON_RIGHT});
                const SDL_Scancode sc = SDL_GetScancodeFromName(what.c_str());
                if (sc != SDL_SCANCODE_UNKNOWN) test_keys.push_back({std::stoull(item.substr(0, colon)), sc});
            }
            pos = comma + 1;
        }
    }

    LauncherOutcome outcome = LauncherOutcome::Quit;
    bool running = true;
    bool opt_page = false; // Enhanced option page
    int pad_focus = mode == GameMode::Enhanced ? 1 : 0; // gamepad, main screen: 0/1 the START buttons, 2 SETTINGS
    int opt_sel = 0;
    // First option this one needs that is switched off (-1: all there).
    auto opt_missing = [&](int i) {
        for (int n : {options[size_t(i)].needs, options[size_t(i)].needs2})
            if (n >= 0 && !options[size_t(n)].value) return n;
        return -1;
    };
    auto opt_active = [&](int i) { return opt_missing(i) < 0; };
    // Mouse: clickable areas from the last drawn frame (launcher canvas coordinates).
    enum Hit { HitClassic, HitEnhanced, HitOptions, HitBack, HitStartClassic, HitStartEnhanced, HitSkipIntro,
               HitBuildFound, HitChoose, HitSmooth, HitCamera, HitSpeed, HitTeamColors, HitLanguage, HitLangDe, HitLangEn,
               HitAdvanced, HitAdvRow0 = 40, HitAdvPrev0 = 50, HitAdvNext0 = 60, HitOption0 = 100 };
    std::vector<std::pair<SDL_FRect, int>> hits;
    auto hit_at = [&](float x, float y) {
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) // last drawn is on top
            if (x >= it->first.x && x < it->first.x + it->first.w && y >= it->first.y && y < it->first.y + it->first.h)
                return it->second;
        return -1;
    };
    auto button = [&](float x, float y, float w, const char* label, int id, float h = 17) {
        SDL_FRect r{x, y, w, h};
        SDL_SetRenderDrawColor(ren, 34, 50, 96, 255);
        SDL_RenderFillRect(ren, &r);
        SDL_SetRenderDrawColor(ren, 140, 200, 255, 255);
        SDL_RenderRect(ren, &r);
        text(ren, x + (w - 8 * float(ascii(label).size())) / 2, y + (h - 7) / 2, label, 1, 235, 240, 255);
        hits.push_back({r, id});
    };
    Uint64 tick = 0;
    while (running) {
        for (const auto& [t, sc] : test_keys)
            if (t == tick) {
                SDL_Event k{};
                k.type = SDL_EVENT_KEY_DOWN;
                k.key.scancode = sc;
                k.key.down = true;
                SDL_PushEvent(&k);
            }
        for (const auto& c : test_clicks)
            if (c.tick == tick) {
                SDL_Event k{};
                k.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                k.button.button = c.button;
                k.button.down = true;
                k.button.clicks = 1;
                k.button.windowID = SDL_GetWindowID(SDL_GetRenderWindow(ren));
                SDL_RenderCoordinatesToWindow(ren, c.x, c.y, &k.button.x, &k.button.y);
                SDL_PushEvent(&k);
            }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            frontend_pad_event(ev);
            frontend_note_input(ev);
            if (ev.type == SDL_EVENT_QUIT) { running = false; outcome = LauncherOutcome::Quit; continue; }
            int click = -1, hover = -1; // mouse targets (Hit ids)
            bool right_click = false;
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_WHEEL) {
                SDL_ConvertEventToRenderCoordinates(ren, &ev);
                if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                    if (ev.button.button == SDL_BUTTON_LEFT) click = hit_at(ev.button.x, ev.button.y);
                    if (ev.button.button == SDL_BUTTON_RIGHT) right_click = true;
                }
                if (ev.type == SDL_EVENT_MOUSE_MOTION) hover = hit_at(ev.motion.x, ev.motion.y);
            }
            if (click == HitLanguage ||
                (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode == SDL_SCANCODE_L) ||
                (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) {
                toggle_language();
                continue;
            }
            if (click == HitLangDe || click == HitLangEn) {
                language = click == HitLangDe ? 1 : 2;
                apply_language();
                continue;
            }
            // START plays from every page: the button, ENTER, gamepad START.
            if ((state == State::Ready || state == State::NoCompiler) &&
                (click == HitStartClassic || (click == HitStartEnhanced && adv_page) ||
                 (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat &&
                  (ev.key.scancode == SDL_SCANCODE_RETURN || ev.key.scancode == SDL_SCANCODE_KP_ENTER)) ||
                 (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == SDL_GAMEPAD_BUTTON_START)) &&
                (adv_page || opt_page || click == HitStartClassic)) {
                if (click == HitStartEnhanced) mode = GameMode::Enhanced;
                if (click == HitStartClassic) mode = GameMode::Classic;
                running = false;
                outcome = LauncherOutcome::Play;
                continue;
            }
            if (adv_page) {
                bool back = right_click || click == HitBack;
                int move = 0, change = 0;
                if (ev.type == SDL_EVENT_MOUSE_WHEEL) move = ev.wheel.y > 0 ? -1 : ev.wheel.y < 0 ? 1 : 0;
                if (hover >= HitAdvRow0 && hover < HitAdvRow0 + kAdvRows) adv_sel = hover - HitAdvRow0;
                if (click >= HitAdvRow0 && click < HitAdvRow0 + kAdvRows) { adv_sel = click - HitAdvRow0; change = 1; }
                if (click >= HitAdvPrev0 && click < HitAdvPrev0 + kAdvRows) { adv_sel = click - HitAdvPrev0; change = -1; }
                if (click >= HitAdvNext0 && click < HitAdvNext0 + kAdvRows) { adv_sel = click - HitAdvNext0; change = 1; }
                if (ev.type == SDL_EVENT_KEY_DOWN) {
                    const SDL_Scancode sc = ev.key.scancode;
                    if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_BACKSPACE) back = !ev.key.repeat;
                    if (sc == SDL_SCANCODE_UP) move = -1;
                    if (sc == SDL_SCANCODE_DOWN) move = 1;
                    if (sc == SDL_SCANCODE_LEFT) change = -1;
                    if (sc == SDL_SCANCODE_RIGHT) change = 1;
                    if (!ev.key.repeat && sc == SDL_SCANCODE_SPACE) change = 1;
                }
                if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                    const int b = ev.gbutton.button;
                    if (b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_BACK) back = true;
                    if (b == SDL_GAMEPAD_BUTTON_DPAD_UP) move = -1;
                    if (b == SDL_GAMEPAD_BUTTON_DPAD_DOWN) move = 1;
                    if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT) change = -1;
                    if (b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT || b == SDL_GAMEPAD_BUTTON_SOUTH) change = 1;
                }
                if (move) adv_sel = (adv_sel + move + kAdvRows) % kAdvRows;
                if (change) adv_change(adv_sel, change);
                if (back) adv_page = false;
                continue;
            }
            if (opt_page) {
                bool back = right_click || click == HitBack, toggle = false;
                int move = 0;
                if (ev.type == SDL_EVENT_MOUSE_WHEEL) move = ev.wheel.y > 0 ? -1 : ev.wheel.y < 0 ? 1 : 0;
                if (hover >= HitOption0) opt_sel = hover - HitOption0;
                if (click >= HitOption0) {
                    opt_sel = click - HitOption0;
                    toggle = true;
                }
                if (ev.type == SDL_EVENT_KEY_DOWN) {
                    const SDL_Scancode sc = ev.key.scancode;
                    if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_S || sc == SDL_SCANCODE_BACKSPACE) back = !ev.key.repeat;
                    if (sc == SDL_SCANCODE_UP) move = -1;
                    if (sc == SDL_SCANCODE_DOWN) move = 1;
                    if (!ev.key.repeat && (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER || sc == SDL_SCANCODE_SPACE ||
                                           sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_RIGHT))
                        toggle = true;
                }
                if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                    const int b = ev.gbutton.button;
                    if (b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_NORTH || b == SDL_GAMEPAD_BUTTON_BACK) back = true;
                    if (b == SDL_GAMEPAD_BUTTON_DPAD_UP) move = -1;
                    if (b == SDL_GAMEPAD_BUTTON_DPAD_DOWN) move = 1;
                    if (b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_START || b == SDL_GAMEPAD_BUTTON_DPAD_LEFT ||
                        b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT)
                        toggle = true;
                }
                const int n = int(options.size());
                if (move && n) opt_sel = (opt_sel + move + n) % n;
                if (toggle && n) options[size_t(opt_sel)].value ^= 1;
                if (back) opt_page = false;
                continue;
            }
            bool confirm = frontend_pad_confirm(ev);
            if ((state == State::Ready || state == State::NoCompiler) && ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                // Gamepad on the main screen: CLASSIC START (0), ENHANCED START (1), SETTINGS (2).
                const auto b = ev.gbutton.button;
                int f = pad_focus;
                if (b == SDL_GAMEPAD_BUTTON_DPAD_DOWN) f = pad_focus == 0 ? 1 : pad_focus;
                if (b == SDL_GAMEPAD_BUTTON_DPAD_UP) f = 0;
                if (b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) f = pad_focus == 1 ? 2 : pad_focus;
                if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT) f = pad_focus == 2 ? 1 : pad_focus;
                if (f != pad_focus || b == SDL_GAMEPAD_BUTTON_DPAD_DOWN || b == SDL_GAMEPAD_BUTTON_DPAD_UP ||
                    b == SDL_GAMEPAD_BUTTON_DPAD_LEFT || b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) {
                    pad_focus = f;
                    if (f < 2) mode = f == 0 ? GameMode::Classic : GameMode::Enhanced;
                    continue;
                }
                if (b == SDL_GAMEPAD_BUTTON_SOUTH && pad_focus == 2) { adv_page = true; continue; }
            }
            bool other = false; // secondary action: choose another disk
            // Mouse on the mode cards: a click selects, a click on the chosen card (or a
            // double click) plays; the options button opens the Enhanced options.
            if ((state == State::Ready || state == State::NoCompiler) && click >= 0) {
                if (click == HitAdvanced) {
                    adv_page = true;
                    continue;
                }
                if (click == HitOptions && !options.empty()) {
                    mode = GameMode::Enhanced;
                    opt_page = true;
                    continue;
                }
                if (click == HitStartClassic || click == HitStartEnhanced) {
                    mode = click == HitStartClassic ? GameMode::Classic : GameMode::Enhanced;
                    confirm = true;
                }
                if (click == HitClassic || click == HitEnhanced) {
                    const GameMode m2 = click == HitClassic ? GameMode::Classic : GameMode::Enhanced;
                    if (m2 == mode || ev.button.clicks >= 2) confirm = true;
                    mode = m2;
                }
            }
            // Disk screens: the buttons (build from the found file / choose a file).
            bool build_found = false;
            if ((state == State::NeedDisk || state == State::Failed) && click == HitBuildFound) build_found = true;
            if ((state == State::NeedDisk || state == State::Failed) && click == HitChoose) other = true;
            if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.scancode == SDL_SCANCODE_RETURN || ev.key.scancode == SDL_SCANCODE_KP_ENTER ||
                    ev.key.scancode == SDL_SCANCODE_SPACE)
                    confirm = true;
                if (ev.key.scancode == SDL_SCANCODE_O || ev.key.scancode == SDL_SCANCODE_F3) other = true;
                if (ev.key.scancode == SDL_SCANCODE_I && (state == State::Ready || state == State::NoCompiler)) skip_intro ^= 1;
                if (ev.key.scancode == SDL_SCANCODE_G && (state == State::Ready || state == State::NoCompiler))
                    smooth = smooth == 0 ? 2 : smooth == 2 ? 1 : 0;
                if (ev.key.scancode == SDL_SCANCODE_K && (state == State::Ready || state == State::NoCompiler))
                    camera = (camera + 1) % 6;
                if (ev.key.scancode == SDL_SCANCODE_R && (state == State::Ready || state == State::NoCompiler))
                    armor_step(1);
                if (ev.key.scancode == SDL_SCANCODE_A && (state == State::Ready || state == State::NoCompiler)) {
                    adv_page = true;
                    continue;
                }
                if (ev.key.scancode == SDL_SCANCODE_F && (state == State::Ready || state == State::NoCompiler))
                    team_colors = step_team_color(team_colors - 1, 1) + 1;
                if (ev.key.scancode == SDL_SCANCODE_T && (state == State::Ready || state == State::NoCompiler))
                    next_speed();
                if (ev.key.scancode == SDL_SCANCODE_ESCAPE && state != State::Building) {
                    running = false;
                    outcome = LauncherOutcome::Quit;
                }
            }
            if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == SDL_GAMEPAD_BUTTON_WEST) other = true;
            // Mode choice (Ready screen): left/right, up/down, C / E, d-pad.
            if (state == State::Ready || state == State::NoCompiler) {
                if (ev.type == SDL_EVENT_KEY_DOWN) {
                    const SDL_Scancode sc = ev.key.scancode;
                    if (sc == SDL_SCANCODE_LEFT || sc == SDL_SCANCODE_UP || sc == SDL_SCANCODE_C) mode = GameMode::Classic;
                    if (sc == SDL_SCANCODE_RIGHT || sc == SDL_SCANCODE_DOWN || sc == SDL_SCANCODE_E)
                        mode = GameMode::Enhanced;
                    if (sc == SDL_SCANCODE_S && !ev.key.repeat && !options.empty()) {
                        mode = GameMode::Enhanced;
                        opt_page = true;
                        continue;
                    }
                }
                if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                    const int b = ev.gbutton.button;

                    if (b == SDL_GAMEPAD_BUTTON_NORTH && !options.empty()) {
                        mode = GameMode::Enhanced;
                        opt_page = true;
                        continue;
                    }
                }
            }
            if (ev.type == SDL_EVENT_DROP_FILE && ev.drop.data && state != State::Building) start_build(fs::u8path(ev.drop.data));
            if (state == State::Building) continue;
            if (confirm && (state == State::NeedDisk || state == State::Failed) && !found_adf.empty()) build_found = true;
            if (build_found && !found_adf.empty()) {
                start_build(found_adf);
                continue;
            }
            if (confirm) {
                if (state == State::Ready || state == State::NoCompiler) { running = false; outcome = LauncherOutcome::Play; }
                else choose_file();
            } else if (other) choose_file();
        }
        {
            std::string picked;
            {
                std::lock_guard<std::mutex> l(sh.mu);
                picked.swap(sh.picked);
            }
            if (!picked.empty() && state != State::Building) start_build(fs::u8path(picked));
        }
        if (state == State::Building) {
            std::lock_guard<std::mutex> l(sh.mu);
            if (sh.done) {
                message = sh.message;
                switch (sh.result) {
                case BuildResult::Ok: state = State::Ready; break;
                case BuildResult::NoCompiler: state = State::NoCompiler; break;
                case BuildResult::BadDisk:
                    state = State::NeedDisk;
                    if (!found_adf.empty()) {
                        rejected.push_back(found_adf);
                        seen_files.clear(); // rescan
                    }
                    break;
                case BuildResult::CompileFailed: state = State::Failed; break;
                }
            }
        }

        if ((state == State::NeedDisk || state == State::Failed) && tick % 60 == 0) scan_folder();

        // ---- Draw ----
        if (!art.tried && (state == State::Ready || state == State::NoCompiler || !found_adf.empty() ||
                           !building_adf.empty()))
            load_art({disk, paths.disk(), found_adf, building_adf});
        hits.clear();
        SDL_SetRenderDrawColor(ren, 8, 10, 22, 255);
        SDL_RenderClear(ren);
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        if (art.bg) {
            // The cheering faces from the disk, dimmed, over the whole window (stretched to
            // its width; the 640x400 canvas is letterboxed inside).
            SDL_SetRenderLogicalPresentation(ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
            int ow = 0, oh = 0;
            SDL_GetCurrentRenderOutputSize(ren, &ow, &oh);
            const SDL_FRect full{0, 0, float(ow), float(oh)};
            SDL_RenderTexture(ren, art.bg, nullptr, &full);
            SDL_SetRenderDrawColor(ren, 6, 8, 20, 120);
            SDL_RenderFillRect(ren, &full);
            SDL_SetRenderLogicalPresentation(ren, kW, kH, SDL_LOGICAL_PRESENTATION_LETTERBOX);
        }
        for (int y = 0; y < 86; y += 2) { // steel title band
            Uint8 v = Uint8(40 + y);
            SDL_SetRenderDrawColor(ren, Uint8(v / 3), Uint8(v / 2), v, art.bg ? 205 : 255);
            SDL_FRect band{0, float(y), float(kW), 2};
            SDL_RenderFillRect(ren, &band);
        }
        text(ren, 24, 18, "SPEEDBALL 2", 4, 235, 240, 255);
        text(ren, 26, 56, "BRUTALLY ENHANCED  -  AMIGA RECOMP", 2, 150, 190, 255);
        text(ren, float(kW - 24 - 8 * int(sizeof("v" SB2_VERSION_SHORT) - 1)), 42, "v" SB2_VERSION_SHORT, 1, 150, 190, 255);
        {
            // Language: two pixel flags, the chosen one lit and framed (key L switches).
            const bool de = std::string(tr("en", "de")) == "de";
            for (int k = 0; k < 2; ++k) {
                const float fx = float(kW - 24 - 2 * 32 - 8 + k * 40), fy = 14;
                const bool on = (k == 0) == de;
                draw_flag(ren, fx, fy, k == 0, on);
                const SDL_FRect fr{fx - 2, fy - 2, 36, 24};
                if (on) {
                    SDL_SetRenderDrawColor(ren, 255, 225, 120, 255);
                    SDL_RenderRect(ren, &fr);
                }
                hits.push_back({fr, k == 0 ? HitLangDe : HitLangEn});
            }
            const std::string lang_key = frontend_pad_active() ? frontend_pad_label(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) : "L";
            text(ren, float(kW - 24 - 2 * 32 - 8 - 8 - 8 * int(lang_key.size())), 21, lang_key, 1, 150, 190, 255);
        }

        float y = 110;
        auto para = [&](const std::string& s, Uint8 r, Uint8 g, Uint8 b) {
            for (auto& l : wrap(s, kCols)) { text(ren, 24, y, l, 1, r, g, b); y += 11; }
            y += 6;
        };
        if (adv_page) {
            text(ren, 24, y, tr("SETTINGS", "EINSTELLUNGEN"), 2, 255, 230, 140);
            button(float(kW - 24 - 104), y, 104, tr("< BACK", "< ZURUECK"), HitBack);
            button(float(kW - 24 - 104 - 12 - 168), y, 168,
                   mode == GameMode::Enhanced ? "START ENHANCED" : "START CLASSIC",
                   mode == GameMode::Enhanced ? HitStartEnhanced : HitStartClassic);
            y += 30;
            static const char* const kSmooth[3][2] = {{"original pixels", "Original-Pixel"},
                                                      {"smoothed, rounded edges", "geglättet, runde Kanten"},
                                                      {"sharp, even pixels", "scharf, gleichmäßige Pixel"}};
            static const char* const kCamName[6][2] = {
                {"original view", "Original-Ausschnitt"},     {"further out (1.5x)", "weiter raus (1,5x)"},
                {"far out (2x)", "ganz weit raus (2x)"},      {"16:9 widescreen", "16:9 Breitbild"},
                {"16:9, further out (1.5x)", "16:9, weiter raus (1,5x)"},
                {"16:9, far out (2x)", "16:9, ganz weit raus (2x)"}};
            const std::string names[kAdvRows] = {tr("Skip intro", "Intro überspringen"), tr("Graphics", "Grafik"),
                                                 tr("Camera", "Kamera"), tr("Game speed", "Spieltempo"),
                                                 tr("Team colour", "Teamfarbe"), tr("Armour", "Rüstung"),
                                                 tr("Stereo", "Stereo"), tr("Difficulty", "Schwierigkeit")};
            const std::string values[kAdvRows] = {
                skip_intro ? tr("on - start at the main menu", "an - gleich ins Hauptmenü") : tr("off", "aus"),
                tr(kSmooth[smooth][0], kSmooth[smooth][1]),
                tr(kCamName[camera][0], kCamName[camera][1]),
                std::to_string(speed) + " %",
                team_colors ? std::string(tr(kTeamColors[team_colors - 1].en, kTeamColors[team_colors - 1].de))
                            : std::string(tr("original (blue / red)", "Original (Blau / Rot)")),
                tr(armor_choice(armor_parts).en, armor_choice(armor_parts).de),
                stereo >= 100 ? std::string(tr("original (hard left/right)", "Original (hart links/rechts)"))
                : stereo <= 0 ? std::string(tr("mono", "Mono"))
                              : std::to_string(stereo) + tr(" % width", " % Breite"),
                std::string(difficulty == 0    ? tr("original", "Original")
                            : difficulty == -2 ? tr("very easy (-20 %)", "sehr leicht (-20 %)")
                            : difficulty == -1 ? tr("easier (-10 %)", "leichter (-10 %)")
                            : difficulty == 1  ? tr("harder (+10 %)", "schwerer (+10 %)")
                                               : tr("very hard (+20 %)", "sehr schwer (+20 %)"))};
            static const char* const kAdvHelp[kAdvRows][2] = {
                {"Skips the logos and the story: the game starts at the main menu.",
                 "Überspringt Logos und Vorgeschichte: das Spiel beginnt im Hauptmenü."},
                {"Original: the Amiga's pixels. Sharp: every pixel the same size, also at odd window sizes. "
                 "Smoothed: rounded edges. In the game: F4.",
                 "Original: die Amiga-Pixel. Scharf: jeder Pixel gleich groß, auch bei krummen Fenstergrößen. "
                 "Geglättet: runde Kanten. Im Spiel: F4."},
                {"How much of the pitch you see; 16:9 fills wide screens. Goal replays show 1.5x, then the "
                 "close-up in slow motion. In the game: F12.",
                 "Wie viel vom Spielfeld du siehst; 16:9 füllt Breitbild-Monitore. Tor-Wiederholungen zeigen "
                 "1,5x, dann die Nahaufnahme in Zeitlupe. Im Spiel: F12."},
                {"The whole Amiga runs faster or slower (80-120 %), music included. In the game: F2.",
                 "Der ganze Amiga läuft schneller oder langsamer (80-120 %), Musik inklusive. Im Spiel: F2."},
                {"Your team's colour. Every computer team gets its own - never yours or a similar one. Only the "
                 "picture changes, the game stays the original. In the game: Shift+F4.",
                 "Die Farbe deines Teams. Jedes Computerteam bekommt eine eigene - nie deine und keine ähnliche. "
                 "Nur das Bild ändert sich, das Spiel bleibt das Original. Im Spiel: Umschalt+F4."},
                {"Which parts of the armour wear the team colour - the picture on the right shows it. "
                 "In the game: Ctrl+F4.",
                 "Welche Teile der Rüstung die Teamfarbe tragen - das Bild rechts zeigt es. Im Spiel: Strg+F4."},
                {"The Amiga plays its four sound channels hard left and right - with headphones some sounds "
                 "are in one ear only. Less width mixes a part of each side into the other.",
                 "Der Amiga spielt seine vier Tonkanäle hart links und rechts - mit Kopfhörer sind manche "
                 "Geräusche nur auf einem Ohr. Weniger Breite mischt einen Teil jeder Seite in die andere."},
                {"ENHANCED only (changes the game): the computer teams' player values - speed, power, reactions "
                 "and so on - 10 or 20 % lower or higher. Original: as the game comes. CLASSIC always plays the "
                 "original.",
                 "Nur ENHANCED (verändert das Spiel): die Werte der Computer-Spieler - Tempo, Kraft, Reaktion usw. - "
                 "10 oder 20 % niedriger oder höher. Original: so wie das Spiel es mitbringt. CLASSIC spielt immer "
                 "das Original."}};
            const bool padm = frontend_pad_active();
            for (int i = 0; i < kAdvRows; ++i) {
                const bool sel = i == adv_sel, dim = i == 5 && !team_colors;
                const SDL_FRect bar{20, y - 4, 404, 17};
                hits.push_back({bar, HitAdvRow0 + i});
                SDL_SetRenderDrawColor(ren, sel ? 40 : 14, sel ? 56 : 18, sel ? 104 : 34, 215);
                SDL_RenderFillRect(ren, &bar);
                if (sel) {
                    SDL_SetRenderDrawColor(ren, 255, 225, 120, 255);
                    SDL_RenderRect(ren, &bar);
                }
                const Uint8 c = sel ? 255 : 210;
                text(ren, 30, y, names[i], 1, c, c, 255);
                // "<  value  >": the arrows step back and forth (also LEFT/RIGHT).
                const float vx = 186;
                const SDL_FRect lp{vx - 6, y - 4, 18, 17}, rp{vx + 20 + 8 * float(ascii(values[i]).size()), y - 4, 18, 17};
                hits.push_back({lp, HitAdvPrev0 + i});
                hits.push_back({rp, HitAdvNext0 + i});
                text(ren, vx, y, "<", 1, 255, 225, 120);
                text(ren, vx + 16, y, values[i], 1, dim ? 130 : 255, dim ? 140 : 240, dim ? 160 : 200);
                text(ren, rp.x + 6, y, ">", 1, 255, 225, 120);
                if (i == 4 && team_colors) {
                    const uint32_t cc = kTeamColors[team_colors - 1].rgb;
                    SDL_SetRenderDrawColor(ren, Uint8(cc >> 16), Uint8(cc >> 8), Uint8(cc), 255);
                    const SDL_FRect sw{rp.x + 22, y - 1, 10, 10};
                    SDL_RenderFillRect(ren, &sw);
                }
                y += 18;
            }
            // Preview: two players as they look in the match with the chosen colour and parts.
            {
                const SDL_FRect box{432, 142, 188, 122};
                SDL_SetRenderDrawColor(ren, 0x55, 0x77, 0x99, 235); // like the pitch
                SDL_RenderFillRect(ren, &box);
                SDL_SetRenderDrawColor(ren, 140, 200, 255, 255);
                SDL_RenderRect(ren, &box);
                if (art.armor_ok) {
                    const uint32_t team = team_colors ? kTeamColors[team_colors - 1].rgb : 0;
                    static uint32_t pix[32 * 32];
                    const int frames[2] = {0, 96};
                    for (int k = 0; k < 2; ++k) {
                        if (!art.armor.preview(frames[k], armor_parts, team, art.pal, pix)) continue;
                        for (int py = 0; py < 32; ++py)
                            for (int px = 0; px < 32; ++px) {
                                const uint32_t c = pix[py * 32 + px];
                                if (!(c >> 24)) continue;
                                SDL_SetRenderDrawColor(ren, Uint8(c >> 16), Uint8(c >> 8), Uint8(c), 255);
                                const SDL_FRect d{box.x + 0 + 94 * float(k) + 3 * float(px), box.y + 10 + 3 * float(py), 3, 3};
                                SDL_RenderFillRect(ren, &d);
                            }
                    }
                } else {
                    float ly = box.y + 10;
                    for (const auto& l : wrap(tr("Preview after the game was made from your disk.",
                                                 "Vorschau, sobald das Spiel aus deiner Diskette gebaut ist."), 21)) {
                        text(ren, box.x + 8, ly, l, 1, 200, 210, 230);
                        ly += 11;
                    }
                }
                text(ren, box.x + 4, box.y + box.h - 11, tr("preview", "Vorschau"), 1, 200, 215, 235);
            }
            y += 8;
            para(tr(kAdvHelp[adv_sel][0], kAdvHelp[adv_sel][1]), 200, 215, 240);
            y = float(kH - 52);
            para(padm ? tr("D-pad UP/DOWN: choose   LEFT/RIGHT: change   START: play   B: back",
                           "Steuerkreuz HOCH/RUNTER: wählen   LINKS/RECHTS: ändern   START: spielen   B: zurück")
                      : tr("UP/DOWN: choose   LEFT/RIGHT or the arrows: change   ENTER: play   ESC: back",
                           "HOCH/RUNTER: wählen   LINKS/RECHTS oder Pfeile: ändern   ENTER: spielen   ESC: zurück"),
                 220, 220, 230);
        } else if (opt_page) {
            text(ren, 24, y, tr("ENHANCED OPTIONS", "ENHANCED-OPTIONEN"), 2, 255, 230, 140);
            button(float(kW - 24 - 104), y, 104, tr("< BACK", "< ZURUECK"), HitBack);
            y += 30;
            for (size_t i = 0; i < options.size(); ++i) {
                const auto& o = options[i];
                const bool sel = int(i) == opt_sel, active = opt_active(int(i));
                const SDL_FRect bar{20, y - 3, float(kW - 40), 16};
                hits.push_back({bar, HitOption0 + int(i)});
                if (sel) {
                    SDL_SetRenderDrawColor(ren, 28, 40, 78, 255);
                    SDL_RenderFillRect(ren, &bar);
                }
                const Uint8 c = active ? (sel ? 255 : 210) : 110;
                text(ren, 32, y, o.value ? "[X]" : "[ ]", 1, c, c, active ? 255 : 120);
                text(ren, 72, y, tr(o.en, o.de), 1, c, c, active ? 255 : 120);
                if (!active)
                    text(ren, 72 + 8 * float(ascii(tr(o.en, o.de)).size()) + 12, y,
                         std::string("(") + tr("needs: ", "braucht: ") + tr(options[size_t(opt_missing(int(i)))].en,
                                                                      options[size_t(opt_missing(int(i)))].de) + ")",
                         1, 140, 110, 110);
                y += 18;
            }
            y += 10;
            if (!options.empty()) {
                const auto& o = options[size_t(opt_sel)];
                para(tr(o.help_en, o.help_de), 170, 190, 220);
            }
            y = float(kH - 60);
            para(tr("UP/DOWN: choose   ENTER / gamepad A / click: on/off   ESC / gamepad B / right click: back",
                    "HOCH/RUNTER: wählen   ENTER / Gamepad A / Klick: an/aus   ESC / Gamepad B / Rechtsklick: zurück"),
                 220, 220, 230);
        } else switch (state) {
        case State::NeedDisk:
            text(ren, 24, y, tr("STEP 1 OF 2:  YOUR DISK", "SCHRITT 1 VON 2:  DEINE DISKETTE"), 2, 255, 230, 140);
            y += 26;
            para(tr("You need the Amiga disk \"Speedball 2 - Brutal Deluxe\" (ImageWorks, 1990) as a disk image, "
                    "a file ending in .adf. The game is made from it once; nothing is included.",
                    "Du brauchst die Amiga-Diskette \"Speedball 2 - Brutal Deluxe\" (ImageWorks, 1990) als "
                    "Diskettenabbild, also eine Datei mit der Endung .adf. Das Spiel wird einmalig daraus gebaut."),
                 220, 220, 230);
            if (!found_adf.empty()) {
                para(tr("FOUND:", "GEFUNDEN:"), 140, 230, 150);
                para("  " + found_adf.filename().u8string(), 235, 240, 255);
                button(24, y, 260, tr("BUILD THE GAME FROM IT", "SPIEL DARAUS BAUEN"), HitBuildFound, 24);
                y += 34;
                para(tr("Click the button or press ENTER. Takes 1-3 minutes, only this once.",
                        "Klick auf den Knopf oder drück ENTER. Dauert 1-3 Minuten, nur dieses eine Mal."),
                     220, 220, 230);
            } else {
                para(tr("Easiest way: copy the .adf file into the folder disks - it is found by itself:",
                        "Am einfachsten: Kopier die .adf-Datei in den Ordner disks - sie wird dann von selbst erkannt:"),
                     220, 220, 230);
                para("  " + (paths.exe_dir / "disks").u8string(), 140, 200, 255);
                para(tr("Or drag the file onto this window.", "Oder zieh die Datei auf dieses Fenster."),
                     220, 220, 230);
            }
            if (!message.empty()) para(message, 255, 140, 120);
            break;
        case State::Building: {
            text(ren, 24, y, tr("STEP 2 OF 2:  BUILDING THE GAME", "SCHRITT 2 VON 2:  SPIEL WIRD GEBAUT"), 2, 255, 230, 140);
            y += 26;
            para(tr("The game is being made from your disk. This happens only once and takes 1-3 minutes. "
                    "Please wait and keep this window open - the game choice appears by itself.",
                    "Das Spiel entsteht gerade aus deiner Diskette. Das passiert nur einmal und dauert 1-3 Minuten. "
                    "Bitte warten und das Fenster offen lassen - danach erscheint die Spielauswahl von selbst."),
                 220, 220, 230);
            std::lock_guard<std::mutex> l(sh.mu);
            SDL_FRect frame{24, y, float(kW - 48), 14};
            SDL_SetRenderDrawColor(ren, 70, 90, 140, 255);
            SDL_RenderRect(ren, &frame);
            SDL_FRect bar{26, y + 2, float(kW - 52) * std::clamp(sh.progress, 0.0f, 1.0f), 10};
            SDL_SetRenderDrawColor(ren, 110, 170, 255, 255);
            SDL_RenderFillRect(ren, &bar);
            // Indeterminate shimmer while the compiler works.
            float sx = 26 + float((tick / 2) % unsigned(kW - 80));
            SDL_FRect sh_r{sx, y + 2, 24, 10};
            SDL_SetRenderDrawColor(ren, 180, 215, 255, 255);
            SDL_RenderFillRect(ren, &sh_r);
            y += 20;
            {
                const unsigned secs = unsigned((SDL_GetTicks() - build_started) / 1000);
                char tb[96];
                std::snprintf(tb, sizeof tb, "%s %u:%02u   %d %%", tr("Time:", "Zeit:"), secs / 60, secs % 60,
                              int(std::clamp(sh.progress, 0.0f, 1.0f) * 100.0f + 0.5f));
                text(ren, 24, y, tb, 1, 200, 215, 240);
            }
            y += 16;
            {
                std::vector<std::string> lines;
                for (auto& line : sh.log)
                    for (auto& w : wrap(line, kCols)) lines.push_back(w);
                // A dark panel under the log keeps it readable over the background picture.
                SDL_FRect panel{18, y - 4, float(kW - 36), float(lines.size()) * 10 + 8};
                SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(ren, 6, 10, 24, 200);
                SDL_RenderFillRect(ren, &panel);
                for (auto& w : lines) { text(ren, 24, y, w, 1, 170, 180, 200); y += 10; }
            }
            break;
        }
        case State::Ready:
        case State::NoCompiler: {
            if (state == State::NoCompiler) para(message, 255, 210, 120);
            // Two cards, one above the other: CLASSIC (the original game, START) and ENHANCED
            // (the extras around it; ERWEITERT opens their settings, the career START too
            // where that mode is built in).
            const bool padm = frontend_pad_active();
            const float cx = 24, cw = float(kW - 48);
            auto card_frame = [&](float cy, float chh, bool sel, int hit) {
                const SDL_FRect card{cx, cy, cw, chh};
                hits.push_back({card, hit});
                SDL_SetRenderDrawColor(ren, sel ? 22 : 12, sel ? 32 : 16, sel ? 66 : 32, 222);
                SDL_RenderFillRect(ren, &card);
                SDL_SetRenderDrawColor(ren, sel ? 140 : 80, sel ? 200 : 110, 255, 255);
                SDL_RenderRect(ren, &card);
                if (sel) {
                    const SDL_FRect inner{cx + 2, cy + 2, cw - 4, chh - 4};
                    SDL_RenderRect(ren, &inner);
                }
            };
            auto focus_frame = [&](float bx, float by, float bw, float bh) {
                const SDL_FRect f{bx - 3, by - 3, bw + 6, bh + 6};
                SDL_SetRenderDrawColor(ren, 255, 225, 120, 255);
                SDL_RenderRect(ren, &f);
            };
            const bool classic_sel = mode == GameMode::Classic;
            // CLASSIC
            {
                const float ch = 80;
                card_frame(y, ch, classic_sel, HitClassic);
                text(ren, cx + 12, y + 12, "CLASSIC", 2, 255, 230, 140);
                button(cx + cw - 12 - 120, y + 10, 120, "START", HitStartClassic, 22);
                if (padm && pad_focus == 0) focus_frame(cx + cw - 132, y + 10, 120, 22);
                float ty = y + 40;
                for (auto& l : wrap(tr("The original Amiga game from 1990, unchanged: rules, modes, league and feel. "
                                       "Start the game here - the extras below come along.",
                                       "Das Amiga-Original von 1990, unverändert: Regeln, Modi, Liga und Spielgefühl. "
                                       "Hier startest du das Spiel - die Extras darunter sind dabei."),
                                    size_t((cw - 24) / 8))) {
                    text(ren, cx + 12, ty, l, 1, 225, 228, 240);
                    ty += 11;
                }
                y += ch + 10;
            }
            // ENHANCED
            {
                const float ch = 112;
                card_frame(y, ch, !classic_sel, HitEnhanced);
                text(ren, cx + 12, y + 12, "ENHANCED", 2, 255, 230, 140);
                const char* adv = tr("SETTINGS", "ERWEITERT");
                button(cx + cw - 12 - 120, y + 10, 120, adv, HitAdvanced, 22);
                button(cx + cw - 12 - 120 - 12 - 120, y + 10, 120, "START", HitStartEnhanced, 22);
                if (padm && pad_focus == 1) focus_frame(cx + cw - 12 - 120 - 12 - 120, y + 10, 120, 22);
                if (padm && pad_focus == 2) focus_frame(cx + cw - 132, y + 10, 120, 22);
                if (state == State::Ready && !options.empty()) // the career's options (set aside in v1.0)
                    button(cx + cw - 12 - 120 - 12 - 120 - 12 - 112, y + 10, 112, tr("CAREER", "KARRIERE"), HitOptions, 22);
                const std::string desc = tr(
                    "The original with extras: save states (F5/F8), rewind (hold Backspace), goal replays with slow "
                    "motion, match report (Tab), wider and 16:9 camera, team colours down to the armour, sharper "
                    "graphics, game speed - these apply to CLASSIC too. Only here: options that change the game, "
                    "such as the difficulty; with its own saves and leagues. SETTINGS sets everything.",
                    "Das Original mit Extras: Spielstände (F5/F8), Zurückspulen (Rücktaste halten), Tor-Wiederholung "
                    "mit Zeitlupe, Spielbericht (Tab), weitere und 16:9-Kamera, Teamfarben bis in die Rüstung, "
                    "schärfere Grafik, Spieltempo - die gelten auch für CLASSIC. Nur hier: Optionen, die das Spiel "
                    "verändern, z. B. die Schwierigkeit; mit eigenen Spielständen und Ligen. ERWEITERT stellt alles ein.");
                float ty = y + 40;
                for (auto& l : wrap(desc, size_t((cw - 24) / 8))) {
                    text(ren, cx + 12, ty, l, 1, 225, 228, 240);
                    ty += 11;
                }
                y += ch + 10;
            }
            // Current settings in one line.
            {
                static const char* const kCamShort[6][2] = {{"original", "Original"}, {"1.5x", "1,5x"}, {"2x", "2x"},
                                                            {"16:9", "16:9"}, {"16:9 1.5x", "16:9 1,5x"},
                                                            {"16:9 2x", "16:9 2x"}};
                const std::string now =
                    std::string(tr("Now: ", "Jetzt: ")) +
                    (smooth == 2 ? tr("sharp", "scharf") : smooth ? tr("smoothed", "geglättet") : tr("original pixels", "Original-Pixel")) +
                    " | " + tr("camera ", "Kamera ") + tr(kCamShort[camera][0], kCamShort[camera][1]) + " | " +
                    std::to_string(speed) + " % | " +
                    (team_colors ? std::string(tr(kTeamColors[team_colors - 1].en, kTeamColors[team_colors - 1].de)) + " (" +
                                       tr(armor_choice(armor_parts).en, armor_choice(armor_parts).de) + ")"
                                 : std::string(tr("original colours", "Originalfarben"))) +
                    (skip_intro ? tr(" | no intro", " | ohne Intro") : "");
                for (auto& l : wrap(now, kCols)) {
                    text(ren, 24, y, l, 1, 170, 200, 255);
                    y += 11;
                }
                y += 6;
            }
            const std::string pad_help =
                std::string(tr("Play: ", "Spielen: ")) + frontend_pad_label(SDL_GAMEPAD_BUTTON_START) + tr(" or ", " oder ") +
                frontend_pad_label(SDL_GAMEPAD_BUTTON_SOUTH) + tr(" on a START.  Choose: D-pad.  ", " auf einem START.  Wählen: Steuerkreuz.  ") +
                tr("Other disk: ", "Andere Diskette: ") +
                frontend_pad_label(SDL_GAMEPAD_BUTTON_WEST) + ".  " + tr("Language: ", "Sprache: ") +
                frontend_pad_label(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) + ".";
            para(state == State::Ready
                     ? (padm ? pad_help
                             : std::string(tr("Play: a START button or ENTER (the framed card; UP/DOWN chooses). "
                                              "Settings: A. Other disk: O. Language: L. Quit: ESC.",
                                              "Spielen: ein START-Knopf oder ENTER (die umrahmte Kachel; HOCH/RUNTER "
                                              "wählt). Einstellungen: A. Andere Diskette: O. Sprache: L. Beenden: ESC.")))
                 : state == State::Ready
                     ? tr("Play: START or ENTER (gamepad A). Choose: click a card or UP/DOWN. Settings: A. Career "
                          "options: S (gamepad Y). Other disk: O (gamepad X). Quit: ESC.",
                          "Spielen: START oder ENTER (Gamepad A). Wählen: Kachel anklicken oder HOCH/RUNTER. "
                          "Einstellungen: A. Karriere-Optionen: S (Gamepad Y). Andere Diskette: O (Gamepad X). "
                          "Beenden: ESC.")
                     : tr("LEFT/RIGHT: choose   ENTER / gamepad A: play in compatibility mode   O / gamepad X: other disk",
                          "LINKS/RECHTS: wählen   ENTER / Gamepad A: im Kompatibilitätsmodus spielen   O / Gamepad X: andere Diskette"),
                 220, 220, 230);
            if (state == State::Ready && !message.empty()) para(message, 170, 180, 200);
            break;
        }
        case State::Failed:
            para(tr("The build failed.", "Der Bau ist fehlgeschlagen."), 255, 140, 120);
            para(message, 200, 170, 170);
            if (!found_adf.empty()) button(24, y, 260, tr("BUILD AGAIN", "NOCHMAL BAUEN"), HitBuildFound, 24);
            else para(tr("Put the .adf into the folder disks or drag it onto this window.",
                         "Leg die .adf in den Ordner disks oder zieh sie auf dieses Fenster."),
                      220, 220, 230);
            y += 34;
            para(tr("ESC: quit", "ESC: beenden"), 220, 220, 230);
            break;
        }
        text(ren, 24, kH - 20, tr("No game data is included - everything is made from your disk.", "Enthält keine Spieldaten - alles entsteht aus deiner Diskette."), 1, 90, 100, 130);
        if (shot && tick % 120 == 60) {
            if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) {
                SDL_SaveBMP(sf, (std::string(shot) + std::to_string(tick / 120) + ".bmp").c_str());
                SDL_DestroySurface(sf);
            }
        }
        SDL_RenderPresent(ren);
        SDL_Delay(16);
        ++tick;
    }
    if (worker.joinable()) {
        if (state == State::Building) worker.detach();
        else worker.join();
    }
    return outcome;
}

LauncherOutcome run_career_hub(SDL_Window* win, SDL_Renderer* ren, const CareerHub& hub, int& tactic) {
    (void)win;
    SDL_SetRenderLogicalPresentation(ren, kW, kH, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_ShowCursor();
    const bool de = std::string(tr("en", "de")) == "de";
    const char* shot = SDL_getenv("SB2_LAUNCHER_SHOT");
    // Tests: SB2_HUB_KEYS="<tick>:<key>,..." like SB2_LAUNCHER_KEYS.
    std::vector<std::pair<Uint64, SDL_Scancode>> test_keys;
    if (const char* tk = SDL_getenv("SB2_HUB_KEYS")) {
        std::string all = tk;
        size_t pos = 0;
        while (pos < all.size()) {
            size_t comma = all.find(',', pos);
            if (comma == std::string::npos) comma = all.size();
            const std::string item = all.substr(pos, comma - pos);
            const size_t colon = item.find(':');
            if (colon != std::string::npos) {
                const SDL_Scancode sc = SDL_GetScancodeFromName(item.substr(colon + 1).c_str());
                if (sc != SDL_SCANCODE_UNKNOWN) test_keys.push_back({std::stoull(item.substr(0, colon)), sc});
            }
            pos = comma + 1;
        }
    }
    enum { HitPlay = 1, HitBack, HitTactic0 = 10 };
    std::vector<std::pair<SDL_FRect, int>> hits;
    auto hit_at = [&](float x, float y) {
        for (auto it = hits.rbegin(); it != hits.rend(); ++it)
            if (x >= it->first.x && x < it->first.x + it->first.w && y >= it->first.y && y < it->first.y + it->first.h)
                return it->second;
        return -1;
    };
    auto button = [&](float x, float y, float w, const std::string& label, int id, bool on, float h = 20) {
        SDL_FRect r{x, y, w, h};
        SDL_SetRenderDrawColor(ren, on ? 70 : 34, on ? 100 : 50, on ? 170 : 96, 255);
        SDL_RenderFillRect(ren, &r);
        SDL_SetRenderDrawColor(ren, on ? 255 : 140, on ? 230 : 200, on ? 140 : 255, 255);
        SDL_RenderRect(ren, &r);
        text(ren, x + (w - 8 * float(ascii(label).size())) / 2, y + (h - 7) / 2, label, 1, 235, 240, 255);
        hits.push_back({r, id});
    };
    LauncherOutcome outcome = LauncherOutcome::Quit;
    bool running = true;
    Uint64 tick = 0;
    while (running) {
        for (const auto& [t, sc] : test_keys)
            if (t == tick) {
                SDL_Event k{};
                k.type = SDL_EVENT_KEY_DOWN;
                k.key.scancode = sc;
                k.key.down = true;
                SDL_PushEvent(&k);
            }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            frontend_pad_event(ev);
            frontend_note_input(ev);
            if (ev.type == SDL_EVENT_QUIT) { running = false; outcome = LauncherOutcome::Quit; continue; }
            int click = -1;
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                SDL_ConvertEventToRenderCoordinates(ren, &ev);
                if (ev.button.button == SDL_BUTTON_LEFT) click = hit_at(ev.button.x, ev.button.y);
                if (ev.button.button == SDL_BUTTON_RIGHT) click = HitBack;
            }
            if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                const SDL_Scancode sc = ev.key.scancode;
                if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER || sc == SDL_SCANCODE_SPACE) click = HitPlay;
                if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_BACKSPACE) click = HitBack;
                if (sc == SDL_SCANCODE_LEFT) tactic = (tactic + career::kTactics - 1) % career::kTactics;
                if (sc == SDL_SCANCODE_RIGHT || sc == SDL_SCANCODE_F2) tactic = (tactic + 1) % career::kTactics;
                if (sc >= SDL_SCANCODE_1 && sc < SDL_SCANCODE_1 + career::kTactics) tactic = int(sc - SDL_SCANCODE_1);
            }
            if (frontend_pad_confirm(ev)) click = HitPlay;
            if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                const int b = ev.gbutton.button;
                if (b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_BACK) click = HitBack;
                if (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT) tactic = (tactic + career::kTactics - 1) % career::kTactics;
                if (b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT || b == SDL_GAMEPAD_BUTTON_WEST) tactic = (tactic + 1) % career::kTactics;
            }
            if (click >= HitTactic0 && click < HitTactic0 + career::kTactics) tactic = click - HitTactic0;
            if (click == HitPlay) { running = false; outcome = LauncherOutcome::Play; }
            if (click == HitBack) { running = false; outcome = LauncherOutcome::Back; }
        }

        hits.clear();
        SDL_SetRenderDrawColor(ren, 8, 10, 22, 255);
        SDL_RenderClear(ren);
        for (int y = 0; y < 44; y += 2) {
            Uint8 v = Uint8(40 + y * 2);
            SDL_SetRenderDrawColor(ren, Uint8(v / 3), Uint8(v / 2), v, 255);
            SDL_FRect band{0, float(y), float(kW), 2};
            SDL_RenderFillRect(ren, &band);
        }
        text(ren, 24, 12, tr("CAREER  -  BRUTAL DELUXE", "KARRIERE  -  BRUTAL DELUXE"), 2, 255, 230, 140);
        float y = 54;
        // Left: where the career stands, the squad.
        text(ren, 24, y, tr("STATUS", "STAND"), 1, 140, 200, 255);
        y += 12;
        for (const auto& l : hub.status)
            for (auto& w : wrap(l, 72)) { text(ren, 24, y, w, 1, 225, 228, 240); y += 10; }
        y += 6;
        if (!hub.squad.empty()) {
            text(ren, 24, y, tr("SQUAD", "KADER"), 1, 140, 200, 255);
            y += 12;
            for (size_t i = 0; i < hub.squad.size(); ++i)
                text(ren, 24 + float(i % 2) * 300, y + float(i / 2) * 10, hub.squad[i], 1, 200, 205, 220);
            y += float((hub.squad.size() + 1) / 2) * 10 + 6;
        }
        // Tactic.
        y = std::max(y, 214.0f);
        text(ren, 24, y, tr("TEAM TACTIC  (in the game: F2 / gamepad X)", "TAKTIK  (im Spiel: F2 / Gamepad X)"), 1,
             140, 200, 255);
        y += 13;
        for (int t = 0; t < career::kTactics; ++t)
            button(24 + float(t) * 196, y, 184, career::tactic_name(career::Tactic(t), de), HitTactic0 + t, t == tactic);
        y += 25;
        const char* tactic_help[3][2] = {
            {"The original positions of your team.", "Die Original-Aufstellung deiner Mannschaft."},
            {"Defence and midfield move up: more pressure, but gaps at the back.",
             "Abwehr und Mittelfeld ruecken auf: mehr Druck, aber Luecken hinten."},
            {"Midfield and attack drop back: safer at the back, less pressure up front.",
             "Mittelfeld und Angriff ziehen sich zurueck: hinten sicherer, vorne weniger Druck."}};
        text(ren, 24, y, tactic_help[tactic][de ? 1 : 0], 1, 200, 205, 220);
        y += 16;
        // How to go on.
        text(ren, 24, y, tr("HOW TO GO ON IN THE GAME", "SO GEHT ES IM SPIEL WEITER"), 1, 140, 200, 255);
        y += 12;
        const std::string how =
            hub.fresh ? tr("New career: 1 PLAYER GAME -> LEAGUE -> NEW GAME. Between matches the manager screen "
                           "(line-up, transfers, gym) opens; Tab shows the career info.",
                           "Neue Karriere: 1 PLAYER GAME -> LEAGUE -> NEW GAME. Zwischen den Spielen kommt der "
                           "Manager (Aufstellung, Transfers, Training); Tab zeigt die Karriere-Info.")
                      : tr("Continue: 1 PLAYER GAME -> LEAGUE -> LOAD GAME (your save disk). Save in the manager "
                           "with SAV. New career: NEW GAME instead. Tab shows the career info.",
                           "Weiterspielen: 1 PLAYER GAME -> LEAGUE -> LOAD GAME (deine Speicherdiskette). Sichern "
                           "im Manager mit SAV. Neue Karriere: NEW GAME. Tab zeigt die Karriere-Info.");
        for (auto& w : wrap(how, 74)) { text(ren, 24, y, w, 1, 225, 228, 240); y += 10; }
        // Buttons.
        button(24, float(kH - 44), 220, tr("ON TO THE GAME", "WEITER ZUM SPIEL"), HitPlay, true, 26);
        button(float(kW - 24 - 150), float(kH - 44), 150, tr("< BACK", "< ZURUECK"), HitBack, false, 26);
        text(ren, 24, float(kH - 12),
             tr("ENTER / pad A: play    LEFT/RIGHT: tactic    ESC / pad B: back",
                "ENTER / Pad A: spielen    LINKS/RECHTS: Taktik    ESC / Pad B: zurück"),
             1, 90, 100, 130);
        if (shot && tick % 120 == 60) {
            if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) {
                SDL_SaveBMP(sf, (std::string(shot) + "hub" + std::to_string(tick / 120) + ".bmp").c_str());
                SDL_DestroySurface(sf);
            }
        }
        SDL_RenderPresent(ren);
        SDL_Delay(16);
        ++tick;
    }
    return outcome;
}

} // namespace sb2
