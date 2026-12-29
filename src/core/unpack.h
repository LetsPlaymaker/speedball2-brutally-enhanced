// Decompressors for the main binary as found on the different disk releases.
//
// The main binary lives at sector 0x16 (22) of the disk. The loader puts it at
// 0x32000; the packed stream starts 10 bytes in and unpacks to 0x000084.
// Two packers are known:
//   - "CLS-RZR" release: backwards bit-stream LZ (packed length 0x48814).
//   - "DC" / "CSL" releases: simple forward byte-oriented LZ in segments.
// Algorithms follow simon-frankau/speedball2-re-amiga tools/unpack.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace sb2 {

// Unpacked size of the main binary (0x000084 - 0x05ca20).
constexpr size_t kMainUnpackedSize = 0x5ca20 - 0x84;
constexpr uint32_t kMainLoadAddress = 0x84;

// Returns nullopt if the stream is malformed.
std::optional<std::vector<uint8_t>> unpack_cls(const uint8_t* packed, size_t len);
std::optional<std::vector<uint8_t>> unpack_dc(const uint8_t* packed, size_t len);

// The checksum the original decompressor computes over the first 150000
// bytes of the unpacked image (result left in D6, later stored at 0x80).
uint16_t loader_checksum(const std::vector<uint8_t>& image, size_t n = 150000);

} // namespace sb2
