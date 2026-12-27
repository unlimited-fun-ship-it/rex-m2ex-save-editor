#include "checksum.hpp"

#include <cstring>

namespace savedit {

uint32_t checksum_combine(uint32_t c0, uint32_t c1) {
    const int32_t shift = int32_t(((c1 ^ c0) + 13u) & 0x1fu);
    return ((c0 >> shift) | (c0 << (shift ^ 0x1f))) ^ c1;
}

uint32_t checksum_buffer(uint32_t sum, const uint8_t* data, size_t length) {
    if (length == 0) return sum;
    const size_t count = length >> 2;
    for (size_t i = 0; i < count; ++i) {
        uint32_t c1 = 0;
        std::memcpy(&c1, data + i * 4, sizeof(c1));  // little-endian host, same as engine save path
        const int32_t shift = int32_t(((c1 ^ sum) + 13u) & 0x1fu);
        sum = ((sum >> shift) | (sum << (shift ^ 0x1f))) ^ c1;
    }
    // The engine folds the partial word from the START of the buffer, not from
    // the word-aligned tail (core.cpp keeps `data` pointing at the beginning).
    // Reproduce that exactly so the value matches saves in the wild.
    uint32_t last = 0;
    const uint8_t* partial = data;
    switch (length & 3u) {
    case 3:
        last <<= 8;
        last += *partial++;
        [[fallthrough]];
    case 2:
        last <<= 8;
        last += *partial++;
        [[fallthrough]];
    case 1:
        last <<= 8;
        last += *partial++;
        break;
    case 0:
        return sum;
    }
    return checksum_combine(sum, last);
}

uint32_t compute_world_checksum(const std::vector<uint8_t>& data, const WorldChecksumInfo& info) {
    if (!info.present) return 0;
    if (info.checksum_offset > data.size() || info.covered_start > info.checksum_offset) return 0;
    return checksum_buffer(info.seed, data.data() + info.covered_start,
                           info.checksum_offset - info.covered_start);
}

uint32_t update_world_checksum(std::vector<uint8_t>& data, const WorldChecksumInfo& info) {
    const uint32_t value = compute_world_checksum(data, info);
    if (info.present && info.checksum_offset + 4 <= data.size()) {
        data[info.checksum_offset] = uint8_t(value & 0xFF);
        data[info.checksum_offset + 1] = uint8_t((value >> 8) & 0xFF);
        data[info.checksum_offset + 2] = uint8_t((value >> 16) & 0xFF);
        data[info.checksum_offset + 3] = uint8_t((value >> 24) & 0xFF);
    }
    return value;
}

}  // namespace savedit
