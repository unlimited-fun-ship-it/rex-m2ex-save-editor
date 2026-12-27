#pragma once

// The engine's save-game checksum, mirrored from
// src/core/ca_libs/core/core.cpp (checksum_combine / CheckSumBuffer).
//
// WORLD::save computes:
//   card32 file_checksum = CheckSumBuffer(rand2 + rand3 + turn_number,
//                                         world_bytes + checksum_start,
//                                         (world_end - 4) - checksum_start);
// and appends it as the last 4 bytes of the world payload. WORLD::load always
// validates it (version >= 5) and refuses the save when it does not match, so
// any offline edit must recompute it.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace savedit {

uint32_t checksum_combine(uint32_t c0, uint32_t c1);

// Identical arithmetic to CA_CORE::CheckSumBuffer. `length` counts bytes from
// `data`; the trailing partial word is folded in exactly as the engine does it.
uint32_t checksum_buffer(uint32_t sum, const uint8_t* data, size_t length);

struct WorldChecksumInfo {
    size_t checksum_offset = 0;  // absolute offset of the trailing file_checksum word
    size_t covered_start = 0;    // absolute offset of the first covered byte
    uint32_t seed = 0;           // rand2 + rand3 + turn_number (mod 2^32)
    uint32_t stored = 0;         // checksum word currently in the file
    bool present = false;
};

// Read the stored world checksum and its coverage/seed from the parsed state.
uint32_t compute_world_checksum(const std::vector<uint8_t>& data, const WorldChecksumInfo& info);

// Recompute and patch the trailing file_checksum word. Returns the new value.
uint32_t update_world_checksum(std::vector<uint8_t>& data, const WorldChecksumInfo& info);

}  // namespace savedit
