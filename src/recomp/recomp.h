// Static recompiler 68000 -> C++ for the Speedball 2 memory image.
//
// Discovers basic blocks by recursive descent from the entry point, the given
// roots (function seeds) and code pointers found in the code itself, then
// emits one C++ function per block plus a lookup table. Every block also
// records its original bytes so the runtime only runs it while memory still
// holds that code (overlays, self-modifying code); otherwise the interpreter
// takes over.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sb2 {

struct RecompStats {
    size_t blocks = 0, insns = 0, pointer_roots = 0;
    std::vector<std::filesystem::path> sources; // generated .cpp files
};

// Reads hex addresses, one per line ('#' starts a comment). Missing file: no roots.
std::vector<uint32_t> read_roots(const std::filesystem::path& path);

// `memory` is the 512 KB initial image. Replaces any earlier output in `outdir`.
// `source_crc` is recorded in the output (gen::kSourceCrc) so the runtime can
// tell whether a compiled game module belongs to the disk being played.
RecompStats recompile(const std::vector<uint8_t>& memory, const std::vector<uint32_t>& roots,
                      const std::filesystem::path& outdir, uint32_t source_crc);

} // namespace sb2
