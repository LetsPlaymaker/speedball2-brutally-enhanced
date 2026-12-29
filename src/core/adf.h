// ADF (Amiga Disk File) access: a raw dump of an 880 KB DD floppy,
// 80 cylinders x 2 heads x 11 sectors x 512 bytes, in linear sector order.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sb2 {

constexpr size_t kSectorSize = 512;
constexpr size_t kSectorsPerTrack = 11;
constexpr size_t kAdfSize = 80 * 2 * kSectorsPerTrack * kSectorSize; // 901120

class Adf {
public:
    // Loads an ADF from disk. Throws std::runtime_error on failure.
    static Adf load(const std::string& path);

    const std::vector<uint8_t>& bytes() const { return data_; }
    const uint8_t* sector(size_t index) const;
    // Copies `count` sectors starting at `first`.
    std::vector<uint8_t> sectors(size_t first, size_t count) const;
    uint32_t crc32() const;

private:
    std::vector<uint8_t> data_;
};

uint32_t crc32(const uint8_t* data, size_t len);

} // namespace sb2
