#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace savedit {

constexpr uint16_t MAGIC_V1 = 0xBBFC;
constexpr uint16_t MAGIC_V2 = 0xEEEE;
constexpr uint16_t MAGIC_V3 = 0xEEEF;

struct Office {
    std::string id;
    std::string title_key;
    std::string description_key;
    uint32_t rank = 0;
    uint32_t quantity = 1;
    uint32_t duration = 0;
    int32_t sittings = 0;
    std::vector<std::string> restrictions;
    std::vector<std::string> benefits;
};

struct RoleMode {
    std::string scope;
    std::string role;
    bool override_mode = false;
};

struct RoleAssignment {
    std::string scope;
    std::string role;
    std::string holder;
    std::vector<std::string> subjects;
};

// Which engine wrote the save. The two source trees share the save wrapper but
// their WORLD payload layouts diverge from the first field onward.
enum class EngineVariant : uint8_t { UNKNOWN = 0, M2EX, REX };

// How the world payload marks integrity blocks.
//   RANGED  - M2 tree (INTEGRITY_MARKER: int32 start + int32 range). The leading
//             marker's range gives the exact end of the world payload, so blocks
//             can be skipped and the trailing file checksum located upfront.
//   LEGACY  - RTW tree (single int32 start, no length). Payload must be walked.
//   UNKNOWN - neither probe was conclusive; region editing is refused.
enum class MarkerStyle : uint8_t { UNKNOWN = 0, RANGED, LEGACY };

struct SaveHeader {
    uint16_t magic = 0;
    uint16_t enum_width = 4;
    uint32_t wrapper_size = 0;
    uint32_t world_start = 0;
    uint32_t world_size = 0;
    int32_t marker_bias = 0;
    // World payload bounds relative to the whole file. world_end == 0 when the
    // payload end could not be determined without a full walk.
    uint32_t world_end = 0;
    uint32_t campaign_trailer_start = 0;
    MarkerStyle marker_style = MarkerStyle::UNKNOWN;
    EngineVariant engine = EngineVariant::UNKNOWN;
    uint32_t world_version = 0;
    std::vector<std::pair<std::string, uint32_t>> versions;
    std::vector<Office> offices;
    std::vector<RoleMode> role_modes;
    std::vector<RoleAssignment> role_assignments;
    std::optional<uint8_t> local_player;
    std::optional<uint8_t> season;
    std::optional<uint8_t> campaign_mode;
    std::optional<float> year;
    bool tail_decodable = false;
    uint8_t wrapper_version = 0;
    bool wrapper_completed = true;

    uint32_t version_of(const std::string& name) const {
        for (const auto& entry : versions) {
            if (entry.first == name) return entry.second;
        }
        return 0;
    }
    bool is_m2() const { return engine == EngineVariant::M2EX; }
    bool is_rex() const { return engine == EngineVariant::REX; }
    // Whether any campaign-level edits are verified for this class layout.
    // Current M2EX/REX layouts support fixed-width fields only (see
    // campaign_fixed_width_only).
    bool campaign_edit_supported() const {
        if (engine == EngineVariant::M2EX) return world_version >= 13 && world_version <= 15;
        if (engine == EngineVariant::REX) return world_version >= 35 && world_version <= 38;
        return false;
    }
    // True when only the fixed-width edit subset is enabled for this layout.
    // The APIs advertise a partial scope; structural edits are refused by the
    // appropriate edit layer until their writers are validated.
    bool campaign_fixed_width_only() const {
        return (engine == EngineVariant::M2EX && world_version >= 14 && world_version <= 15) ||
               (engine == EngineVariant::REX && world_version >= 36 && world_version <= 38);
    }
};

struct EditOptions {
    std::optional<float> year;
    std::optional<uint8_t> season;
    std::optional<uint16_t> target_magic;  // V2 or V3
};

SaveHeader parse_save(const std::vector<uint8_t>& data);
std::vector<uint8_t> apply_edits(const std::vector<uint8_t>& data, const SaveHeader& header, const EditOptions& options);
std::string header_json(const SaveHeader& header, const std::string& filename);

}  // namespace savedit
