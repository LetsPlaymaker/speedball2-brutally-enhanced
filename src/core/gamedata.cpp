#include "gamedata.h"
#include "unpack.h"

#include <stdexcept>

namespace sb2 {

const MemPatch kCopyProtectionPatches[3] = {
    {0x00dcc8, 0xd5a10a2c, 0x4e75d350},
    {0x011006, 0xd59c8551, 0x4e714e75},
    {0x0025d6, 0x8a2e7f1d, 0x03034841},
};

const BytePatch kCopyProtectionBypass[3] = {
    // init_tables: `bset.b D1,(0x836a).l` turns an instruction in load_game_data
    // into an F-line trap that enters the Copylock decoder -> 3x nop.
    {0x0084ba, {0x03, 0xf9, 0x00, 0x00, 0x83, 0x6a}, {0x4e, 0x71, 0x4e, 0x71, 0x4e, 0x71}},
    // load_game_data: the trap target itself (`06b9` before modification) -> nop.
    // Execution then falls through harmlessly to the stack restore, as after trap_f_2.
    {0x00836a, {0x06, 0xb9}, {0x4e, 0x71}},
    // int_vertb: self-modifying `addq.l #4,(0x159cc).l` + `eori.l` that decrypt
    // the copy-protection block one long per frame -> `bra.b 0x159d0`.
    {0x0159c0, {0x58, 0xb9}, {0x60, 0x0e}},
};

const char* packer_name(Packer p) {
    switch (p) {
    case Packer::ClsRzr: return "CLS-RZR (bitstream LZ)";
    case Packer::Dc: return "DC/CSL (segment LZ)";
    }
    return "?";
}

static void put32(std::vector<uint8_t>& m, uint32_t a, uint32_t v) {
    m[a] = uint8_t(v >> 24); m[a + 1] = uint8_t(v >> 16); m[a + 2] = uint8_t(v >> 8); m[a + 3] = uint8_t(v);
}


namespace {

// Known re-releases of the same game differ from the reference image
// ([cr CLS - RZR], loader checksum 0xfbef) only in a few places: cracker hooks
// (e.g. a jsr into cracker code at $7f800 that is not part of the image),
// intro credits, and the (never executed) encrypted protection code. These
// regions are set back to the reference contents so every supported disk
// yields the identical game - and the identical game module.
struct Region { uint32_t addr; std::vector<uint8_t> bytes; };
const Region kNormalise[] = {
    {0x07fd6, {0x26, 0x7c, 0x00, 0xdf, 0xf0, 0x04, 0x70, 0x00, 0x24, 0x13, 0x02, 0x82, 0x00, 0x01, 0xff, 0xff, 0x0c, 0x82, 0x00, 0x01, 0x2c, 0x00, 0x62, 0x00, 0x00, 0x08, 0x52, 0x40, 0x66, 0xea, 0x60, 0xfe}},
    {0x0cc74, {0x41, 0xf9, 0x00, 0x03, 0x61, 0xd6}},
    {0x1549c, {0x75, 0x20, 0xe7, 0x0d, 0x9c, 0x38, 0x95, 0x0d, 0xb8, 0x04, 0x13, 0x09, 0x1a, 0xc0, 0x73, 0x09, 0x19, 0x20}},
    {0x174fe, {0x4c, 0x5b, 0x7f, 0xe6, 0x7d, 0x9c, 0x25, 0xf9, 0x8c, 0x72, 0x93, 0x8f, 0x83, 0xad, 0x6f, 0x06, 0x7f, 0xc9, 0x29, 0x4e, 0x40, 0x2b, 0x46, 0x0d, 0x33, 0x82, 0x6e, 0x06, 0x7b, 0xee, 0x2a, 0x6b, 0x1c, 0x2c, 0x3a, 0x30, 0x3d, 0x92, 0x6e, 0xc6, 0x74, 0x4c, 0x6a, 0xae, 0xff, 0xeb, 0xfc, 0x00, 0x40, 0x92, 0x58, 0x06, 0x6a, 0x3e, 0x7e, 0x55, 0xb0, 0x09, 0xa9, 0xc6, 0x60, 0xeb, 0x13, 0x06, 0x67}},
    {0x3f09a, {0x3f, 0xff}},
    {0x49bd0, {0x49, 0x4d, 0x41, 0x47, 0x45, 0x57, 0x4f, 0x52, 0x4b, 0x53, 0x0c, 0x19, 0x50, 0x52, 0x45, 0x53, 0x45, 0x4e, 0x54, 0x53}},
};
const uint16_t kNormalisedChecksums[] = {0x077b, 0x80c6, 0xd334, 0x167f};
constexpr uint16_t kReferenceChecksum = 0xfbef;
constexpr uint32_t kReferenceImageCrc = 0x2dd3731cu;

} // namespace

GameData build_game_data(const Adf& adf) {
    GameData gd{};
    gd.adf_crc32 = adf.crc32();

    const uint8_t* start = adf.sector(kMainSector) + kPackedOffset;
    const size_t avail = adf.bytes().size() - kMainSector * kSectorSize - kPackedOffset;

    if (auto r = unpack_cls(start, kPackedLenCls); r && r->size() == kMainUnpackedSize) {
        gd.packer = Packer::ClsRzr;
        gd.main = std::move(*r);
    } else if (auto r2 = unpack_dc(start, avail); r2 && r2->size() >= kMainUnpackedSize) {
        gd.packer = Packer::Dc;
        r2->resize(kMainUnpackedSize); // DC adds a harmless trailing 0xffff
        gd.main = std::move(*r2);
    } else {
        throw std::runtime_error("disk not recognised: main binary could not be unpacked");
    }
    gd.checksum = loader_checksum(gd.main);

    // Sanity check: the game's entry must start with recognisable code, and the
    // copy-protection patch sites must hold the expected pre-patch values.
    gd.memory.assign(kChipRamSize, 0);
    std::copy(gd.main.begin(), gd.main.end(), gd.memory.begin() + kMainLoadAddress);
    for (const auto& p : kCopyProtectionPatches) {
        uint32_t v = uint32_t(gd.memory[p.addr]) << 24 | gd.memory[p.addr + 1] << 16 |
                     gd.memory[p.addr + 2] << 8 | gd.memory[p.addr + 3];
        if (v != p.before)
            throw std::runtime_error("unexpected bytes at a copy-protection patch site; unsupported disk variant");
        put32(gd.memory, p.addr, p.after);
    }
    // Disarm the mechanism itself, so no self-modifying or trace-mode code runs.
    for (const auto& p : kCopyProtectionBypass) {
        for (size_t i = 0; i < p.before.size(); ++i)
            if (gd.memory[p.addr + i] != p.before[i])
                throw std::runtime_error("unexpected bytes at a copy-protection bypass site; unsupported disk variant");
        std::copy(p.after.begin(), p.after.end(), gd.memory.begin() + p.addr);
    }

    // Low-memory state left behind by the boot chain (see RE notes).
    gd.memory[0] = 0x34; gd.memory[1] = 0x60;   // written by the decompressor
    put32(gd.memory, 0x28, 0);                  // no extra RAM above 512 KB
    put32(gd.memory, 0x80, gd.checksum);        // game stores D6 here itself; harmless

    // Normalise known variants to the reference game.
    for (uint16_t cs : kNormalisedChecksums) {
        if (gd.checksum != cs) continue;
        std::vector<uint8_t> mem = gd.memory;
        for (const auto& r : kNormalise) std::copy(r.bytes.begin(), r.bytes.end(), mem.begin() + r.addr);
        put32(mem, 0x80, kReferenceChecksum);
        if (crc32(mem.data(), mem.size()) == kReferenceImageCrc) {
            gd.memory = std::move(mem);
            gd.original_checksum = gd.checksum;
            gd.checksum = kReferenceChecksum;
        }
    }
    return gd;
}

} // namespace sb2
