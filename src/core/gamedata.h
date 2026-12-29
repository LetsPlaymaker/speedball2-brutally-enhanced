// Turns a user-supplied Speedball 2 ADF into the initial 68000 memory image
// the game expects when its entry point (0x000084) is reached.
#pragma once

#include "adf.h"

#include <cstdint>
#include <string>
#include <vector>

namespace sb2 {

constexpr uint32_t kChipRamSize = 0x80000; // 512 KB, the game assumes a flat 512 KB
constexpr uint32_t kEntryPoint = 0x84;
constexpr size_t kMainSector = 0x16;
constexpr size_t kPackedOffset = 10; // packed stream starts 10 bytes into the load
constexpr size_t kPackedLenCls = 0x48814;
constexpr size_t kOverlayDirSector = 0x26e;

enum class Packer { ClsRzr, Dc };

struct GameData {
    Packer packer;
    uint32_t adf_crc32 = 0;
    uint16_t checksum = 0;          // loader checksum over the unpacked image
    uint16_t original_checksum = 0; // nonzero: a variant normalised to the reference game
    std::vector<uint8_t> main;      // unpacked main binary, loads at 0x84
    std::vector<uint8_t> memory;    // 512 KB initial memory image
};

// Throws std::runtime_error if the disk is not a recognised Speedball 2 disk.
GameData build_game_data(const Adf& adf);

const char* packer_name(Packer p);

// The three longs the (cracked) Copylock trace decoder patches into memory.
// The net effect of the whole copy-protection chain; applied statically so the
// trace-vector machinery never has to run.
struct MemPatch { uint32_t addr, before, after; };
extern const MemPatch kCopyProtectionPatches[3];

// Neutralises the copy-protection machinery (vblank decryptor, F-line hook).
struct BytePatch { uint32_t addr; std::vector<uint8_t> before, after; };
extern const BytePatch kCopyProtectionBypass[3];

} // namespace sb2
