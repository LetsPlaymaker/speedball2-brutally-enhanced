// sb2recomp: command-line front end of the static recompiler (src/recomp).
//
//   sb2recomp <memory.bin> <outdir> [roots.txt ...]
#include "core/adf.h"
#include "recomp/recomp.h"

#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: sb2recomp <memory.bin> <outdir> [roots.txt ...]\n");
        return 2;
    }
    try {
        std::ifstream in(fs::u8path(argv[1]), std::ios::binary);
        std::vector<uint8_t> mem((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::vector<uint32_t> roots;
        for (int k = 3; k < argc; ++k) {
            auto r = sb2::read_roots(fs::u8path(argv[k]));
            roots.insert(roots.end(), r.begin(), r.end());
        }
        auto st = sb2::recompile(mem, roots, fs::u8path(argv[2]), sb2::crc32(mem.data(), mem.size()));
        std::printf("blocks=%zu insns=%zu files=%zu pointer_roots=%zu\n", st.blocks, st.insns, st.sources.size(),
                    st.pointer_roots);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "sb2recomp: %s\n", e.what());
        return 1;
    }
    return 0;
}
