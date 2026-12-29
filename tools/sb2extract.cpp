// sb2extract: unpacks a user-supplied Speedball 2 ADF into the initial memory
// image used by the recompiler and runtime. Nothing from the disk is shipped
// with this project; everything is derived from the player's own disk.
//
//   sb2extract <disk.adf> <outdir>
#include "core/adf.h"
#include "core/gamedata.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

static void write_file(const fs::path& p, const std::vector<uint8_t>& d) {
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size()));
    if (!out) throw std::runtime_error("cannot write " + p.string());
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: sb2extract <disk.adf> <outdir>\n");
        return 2;
    }
    try {
        auto adf = sb2::Adf::load(argv[1]);
        auto gd = sb2::build_game_data(adf);
        fs::path out = fs::u8path(argv[2]);
        fs::create_directories(out);
        write_file(out / "main.bin", gd.main);
        write_file(out / "memory.bin", gd.memory);
        std::ofstream m(out / "manifest.txt");
        char buf[256];
        std::snprintf(buf, sizeof buf, "adf_crc32=%08x\npacker=%s\nloader_checksum=%04x\nmain_size=%zu\n",
                      gd.adf_crc32, sb2::packer_name(gd.packer), gd.checksum, gd.main.size());
        m << buf;
        std::printf("%s", buf);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
