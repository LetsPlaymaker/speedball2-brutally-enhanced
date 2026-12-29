#include "unpack.h"

#include <algorithm>

namespace sb2 {

namespace {

// Bit reader that consumes the packed data backwards from its end,
// LSB-first within each byte, as the CLS-RZR decompressor does.
class BackwardBits {
public:
    BackwardBits(std::vector<uint8_t> data) : d_(std::move(data)) {}

    bool init(uint32_t& unpacked_len) {
        if (d_.size() < 8) return false;
        byte_ = d_.size() - 4;
        bit_ = 7;
        unpacked_len = long_at(byte_);
        // The first long is not fully packed: drop the leading 1 bit and
        // everything above it, then rewrite it.
        uint32_t v = long_at(byte_ - 4);
        if (v == 0) return false;
        while (!(v & 0x80000000u)) { v <<= 1; ++bit_; }
        v <<= 1; ++bit_;
        d_[byte_ - 4] = uint8_t(v >> 24);
        d_[byte_ - 3] = uint8_t(v >> 16);
        d_[byte_ - 2] = uint8_t(v >> 8);
        d_[byte_ - 1] = uint8_t(v);
        byte_ -= bit_ >> 3;
        bit_ &= 7;
        return true;
    }

    bool ok() const { return ok_; }
    bool at_end() const { return byte_ == 0 && bit_ == 7; }

    unsigned bit() {
        if (++bit_ == 8) {
            if (byte_ == 0) { ok_ = false; return 0; }
            --byte_;
            bit_ = 0;
        }
        return (d_[byte_] >> bit_) & 1;
    }

    size_t bits(int n) {
        size_t r = 0;
        for (int i = 0; i < n; ++i) r = (r << 1) | bit();
        return r;
    }

private:
    uint32_t long_at(size_t a) const {
        return uint32_t(d_[a]) << 24 | uint32_t(d_[a + 1]) << 16 | uint32_t(d_[a + 2]) << 8 | d_[a + 3];
    }

    std::vector<uint8_t> d_;
    size_t byte_ = 0;
    unsigned bit_ = 0;
    bool ok_ = true;
};

} // namespace

std::optional<std::vector<uint8_t>> unpack_cls(const uint8_t* packed, size_t len) {
    BackwardBits b(std::vector<uint8_t>(packed, packed + len));
    uint32_t unpacked_len = 0;
    if (!b.init(unpacked_len) || unpacked_len == 0 || unpacked_len > 0x80000) return std::nullopt;

    std::vector<uint8_t> out;
    out.reserve(unpacked_len);

    auto copy_out = [&](size_t n) {
        for (size_t i = 0; i < n; ++i) out.push_back(uint8_t(b.bits(8)));
    };
    auto var_dist_short = [&]() -> size_t { return b.bit() == 0 ? b.bits(14) : b.bits(8); };
    auto var_dist = [&]() -> size_t {
        if (b.bit() == 0) return b.bits(16);
        if (b.bit() == 0) return b.bits(12);
        return b.bits(8);
    };
    bool bad = false;
    auto copy_back = [&](size_t n, size_t dist) {
        if (dist == 0 || dist > out.size()) { bad = true; return; }
        for (size_t i = 0; i < n; ++i) out.push_back(out[out.size() - dist]);
    };

    while (b.ok() && !bad && out.size() <= unpacked_len) {
        size_t header = b.bits(3);
        if (header == 7) {
            if (b.bit()) {
                size_t n = b.bits(10);
                if (n == 0) n = b.bits(12);
                copy_out(n);
            } else {
                copy_out(b.bits(4) + 7);
            }
        } else if (header != 0) {
            copy_out(header);
        }

        if (b.at_end()) break;

        switch (b.bits(2)) {
        case 0: { size_t d = b.bits(8); copy_back(2, d); break; }
        case 1: { size_t d = var_dist_short(); copy_back(3, d); break; }
        case 2: { size_t d = var_dist(); copy_back(4, d); break; }
        default: {
            size_t ext = b.bits(2);
            size_t n;
            if (ext == 3) n = b.bits(8);
            else if (ext == 2) n = b.bits(2) + 7;
            else n = ext + 5;
            size_t d = var_dist();
            copy_back(n, d);
            break;
        }
        }
    }

    if (!b.ok() || bad || out.size() != unpacked_len) return std::nullopt;
    std::reverse(out.begin(), out.end());
    return out;
}

std::optional<std::vector<uint8_t>> unpack_dc(const uint8_t* packed, size_t len) {
    std::vector<uint8_t> out;
    size_t p = 0;
    auto rd16 = [&](size_t at) { return uint16_t(packed[at] | packed[at + 1] << 8); };

    for (;;) {
        if (p + 2 > len) return std::nullopt;
        size_t seg_len = rd16(p);
        p += 2;
        if (seg_len == 0) break;
        if (p + seg_len > len) return std::nullopt;
        // Look-back offsets are absolute within the segment's own output.
        std::vector<uint8_t> seg;
        size_t q = p, end = p + seg_len;
        while (q < end) {
            uint8_t op = packed[q++];
            if (!(op & 0x80)) {
                if (q + op > end) return std::nullopt;
                seg.insert(seg.end(), packed + q, packed + q + op);
                q += op;
                continue;
            }
            size_t n;
            if (op == 0xff) { if (q + 2 > end) return std::nullopt; n = rd16(q); q += 2; }
            else n = op & 0x7f;
            if (q + 2 > end) return std::nullopt;
            size_t start = rd16(q);
            q += 2;
            for (size_t i = 0; i < n; ++i) {
                if (start + i >= seg.size()) return std::nullopt;
                seg.push_back(seg[start + i]);
            }
        }
        out.insert(out.end(), seg.begin(), seg.end());
        p = end;
        if (out.size() > 0x80000) return std::nullopt;
    }
    return out;
}

uint16_t loader_checksum(const std::vector<uint8_t>& image, size_t n) {
    n = std::min(n, image.size());
    uint16_t sum = 0;
    size_t counter = n;
    for (size_t i = 0; i < n; ++i) {
        sum = uint16_t(sum + image[i]);
        unsigned r = unsigned(counter + 1) & 7;
        sum = uint16_t((sum << r) | (sum >> ((16 - r) & 15)));
        --counter;
    }
    return sum;
}

} // namespace sb2
