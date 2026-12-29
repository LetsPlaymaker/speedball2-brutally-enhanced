#include "adf.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace sb2 {

Adf Adf::load(const std::string& path) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary); // UTF-8 path (umlauts)
    if (!in) throw std::runtime_error("cannot open ADF: " + path);
    Adf adf;
    adf.data_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (adf.data_.size() != kAdfSize)
        throw std::runtime_error("not a standard 880 KB ADF (size " +
                                 std::to_string(adf.data_.size()) + "): " + path);
    return adf;
}

const uint8_t* Adf::sector(size_t index) const {
    if ((index + 1) * kSectorSize > data_.size()) throw std::out_of_range("ADF sector out of range");
    return data_.data() + index * kSectorSize;
}

std::vector<uint8_t> Adf::sectors(size_t first, size_t count) const {
    if ((first + count) * kSectorSize > data_.size()) throw std::out_of_range("ADF sector range out of range");
    auto begin = data_.begin() + first * kSectorSize;
    return std::vector<uint8_t>(begin, begin + count * kSectorSize);
}

uint32_t Adf::crc32() const { return sb2::crc32(data_.data(), data_.size()); }

uint32_t crc32(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

} // namespace sb2
