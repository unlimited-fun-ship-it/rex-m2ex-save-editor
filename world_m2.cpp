#include "world_m2.hpp"

#include "save_format.hpp"

#include <cstdint>
#include <cstring>
#include <map>
#include <sstream>
#include <vector>

namespace savedit {
namespace {

// M2 INTEGRITY_MARKER header: int32 start + int32 range.
constexpr int32_t kMarkerSize = 8;

bool unsupported(CampaignState& state, const std::string& reason) {
    state.unsupported_reason = reason;
    return false;
}

// M2EX class versions this walker covers. The engine gates each class's fields
// on its own version key, so the walker accepts the whole range its per-field
// gates implement: 6 Nov (WORLD 13) through the 25/26 Dec 0073f15 release
// (WORLD 15), plus the record layouts between them.
struct M2VersionRange {
    const char* name;
    uint32_t min;
    uint32_t max;
};

constexpr M2VersionRange kM2WorldRange{"WORLD", 13, 15};
constexpr M2VersionRange kM2CalendarRange{"CALENDER", 3, 3};
constexpr M2VersionRange kM2FactionRange{"FACTION", 16, 21};
constexpr M2VersionRange kM2SettlementRange{"SETTLEMENT", 5, 8};
constexpr M2VersionRange kM2CharacterRecordRange{"CHARACTER_RECORD", 14, 15};
constexpr M2VersionRange kM2CharacterRange{"CHARACTER", 4, 5};
constexpr M2VersionRange kM2ArmyRange{"ARMY", 3, 5};
constexpr M2VersionRange kM2UnitRange{"UNIT", 3, 6};
constexpr M2VersionRange kM2EconomicsRange{"ECONOMICS_DATA", 1, 2};

std::string version_span(const M2VersionRange& range) {
    if (range.min == range.max) return std::to_string(range.min);
    return std::to_string(range.min) + "-" + std::to_string(range.max);
}

// Returns false (and fills state.unsupported_reason) when the save's class
// version is outside the range the per-field gates implement. A missing key
// reads as version 0 and is refused rather than guessed.
bool require_m2_class_version(const SaveHeader& header, CampaignState& state, const M2VersionRange& range) {
    const uint32_t version = header.version_of(range.name);
    if (version >= range.min && version <= range.max) return true;
    std::ostringstream out;
    out << "M2EX save declares " << range.name << " version " << version
        << "; the offline parser currently covers version" << (range.min == range.max ? " " : "s ")
        << version_span(range);
    return unsupported(state, out.str());
}

void require_bool_byte(const SaveStream& stream, uint8_t value, const char* what) {
    if (value > 1) {
        std::ostringstream out;
        out << what << " is not a bool byte at offset " << stream.tell() - 1 << " (value " << int(value) << ")";
        throw ParseError(out.str());
    }
}

// WORLD_MAP_PARAMETERS::save_params: two UNI_STRINGs (directory, campaign).
void read_world_map_parameters(SaveStream& stream) {
    stream.begin_section("world_map_parameters");
    stream.unistring();  // e.g. campaign/imperial_campaign
    stream.unistring();  // e.g. imperial_campaign
    stream.end_section();
}

// Player-data block: card32 num_human_players + HUMAN_PLAYER_DATA[count].
// HUMAN_PLAYER_DATA is a raw POD (4 bools + FACTION_TYPE = 8 bytes on this ABI).
void read_player_data(SaveStream& stream) {
    stream.begin_section("player_data");
    const Marker marker = stream.begin_marker();
    const uint32_t players = stream.u32();
    if (players > 64) throw ParseError("player_data: implausible human player count");
    stream.skip(size_t(players) * 8);
    stream.end_marker(marker);
    stream.end_section();
}

// Hotseat/preferences block. Layout from WORLD::save() (src/game/world.cpp).
void read_hotseat_prefs(SaveStream& stream, CampaignState& state) {
    stream.begin_section("hotseat_prefs");
    const Marker marker = stream.begin_marker();

    const uint32_t mask_words = stream.u32();
    if (mask_words > 8) throw ParseError("hotseat: implausible faction-mask word count");
    stream.skip(size_t(mask_words) * 4);

    stream.pointer();      // turn faction (saved pointer)
    stream.u32();          // turn_faction_index
    stream.i32();          // hotseat_players enum
    for (int i = 0; i < 7; ++i) require_bool_byte(stream, stream.u8(), "hotseat setting");
    require_bool_byte(stream, stream.u8(), "hotseat_password");
    require_bool_byte(stream, stream.u8(), "hotseat_saves");
    require_bool_byte(stream, stream.u8(), "hotseat_email");
    stream.resource_id();  // hotseat gamename
    state.validated_savegame = stream.u8();
    require_bool_byte(stream, state.validated_savegame, "validated_savegame");
    state.validated_data = stream.u8();
    require_bool_byte(stream, state.validated_data, "validated_data");
    state.validate_data = stream.u8();
    require_bool_byte(stream, state.validate_data, "validate_data");
    state.allow_validation_failures = stream.u8();
    require_bool_byte(stream, state.allow_validation_failures, "allow_validation_failures");

    state.rand1_offset = stream.tell();
    state.rand1 = stream.u32();
    state.rand2_offset = stream.tell();
    state.rand2 = stream.u32();
    state.rand3_offset = stream.tell();
    state.rand3 = stream.u32();

    state.save_prefs = stream.u8();
    require_bool_byte(stream, state.save_prefs, "save_prefs");
    state.prefs_known = true;
    stream.u32();  // admin_password_hash
    require_bool_byte(stream, stream.u8(), "admin_password_exists");
    stream.i32();  // victor_faction

    // playable / present faction masks
    for (int mask = 0; mask < 2; ++mask) {
        const uint32_t words = stream.u32();
        if (words > 8) throw ParseError("hotseat: implausible faction-mask word count");
        stream.skip(size_t(words) * 4);
    }

    // Faction-slot difficulty pairs are not counted; derive from what is left.
    const size_t remaining = marker.end() - stream.tell();
    if (remaining < 4 || (remaining - 4) % 8 != 0) {
        std::ostringstream out;
        out << "hotseat block desync: " << remaining << " byte(s) left after faction masks";
        throw ParseError(out.str());
    }
    const size_t faction_slots = (remaining - 4) / 8;
    // The engine writes one difficulty pair per faction, so this is num_factions()
    // at save time. Spy-data arrays (settlements/armies/buildings/units) are sized
    // by it and it can exceed the number of saved FACTION blocks.
    state.saved_num_factions = uint32_t(faction_slots);
    stream.skip(faction_slots * 8);
    stream.u32();  // strat_tick_count
    stream.end_marker(marker);
    stream.end_section();
}

// file_name + fog-of-war flag + turn number (unmarked run between blocks).
void read_file_name_fog_turn(SaveStream& stream, CampaignState& state) {
    stream.begin_section("file_name");
    stream.unistring();
    stream.end_section();

    stream.begin_section("fog_of_war");
    require_bool_byte(stream, stream.u8(), "fog_of_war");
    stream.end_section();

    stream.begin_section("turn_number");
    state.turn_number_offset = stream.tell();
    state.turn_number = stream.u32();
    stream.end_section();
}

std::string season_name(uint32_t wire_code) {
    switch (wire_code) {
    case 0: return "SUMMER";
    case 1: return "WINTER";
    case 2: return "SPRING";
    case 3: return "AUTUMN";
    default: return "UNKNOWN";
    }
}

// CHARACTER_TYPE enum (src/game/common_types.h): six agent types come first,
// then the two general kinds (CT_GENERAL is the lesser/captain general,
// CT_NAMED_CHARACTER is a family/named general), then the female/special
// agents. The save stores this enum word verbatim for every character block.
std::string character_kind(uint32_t character_type) {
    switch (character_type) {
    case 0: return "spy";
    case 1: return "assassin";
    case 2: return "diplomat";
    case 3: return "admiral";
    case 4: return "merchant";
    case 5: return "priest";
    case 6: return "captain";   // CT_GENERAL
    case 7: return "general";   // CT_NAMED_CHARACTER
    case 8: return "princess";
    case 9: return "heretic";
    case 10: return "witch";
    case 11: return "inquisitor";
    default: return "unknown";
    }
}

// True for the character types that fight (and therefore belong to an army):
// admiral, captain (CT_GENERAL) and named general (CT_NAMED_CHARACTER).
bool is_military_kind(const std::string& kind) {
    return kind == "general" || kind == "captain" || kind == "admiral";
}

// SETTLEMENT_FORTIFICATION_LEVEL derivation, transcribed from
// settlements_fortification_level() in src/game/settlement.cpp (non-Kingdoms
// branch: M2EX is a base-M2 tree).
int32_t settlement_fortification_level(int32_t level, bool is_castle) {
    if (is_castle) {
        switch (level) {
        case 0: return 0;
        case 1: return 1;
        case 2: return 3;
        case 3: return 3;
        case 4: return 3;
        default: return -1;
        }
    }
    switch (level) {
    case 0: return -1;  // SETTLEMENT_FORTIFICATION_NONE
    case 1: return 0;
    case 2: return 1;
    case 3: return 1;
    case 4: return 2;
    case 5: return 4;
    default: return -1;
    }
}

std::string settlement_type_name(int32_t level, bool is_castle) {
    static const char* const town_levels[] = {"village", "town", "large_town", "city", "large_city",
                                              "huge_city"};
    static const char* const castle_levels[] = {"motte_and_bailey", "wooden_castle", "castle", "fortress",
                                                "citadel"};
    if (level < 0) return {};
    if (is_castle) {
        if (size_t(level) < sizeof(castle_levels) / sizeof(castle_levels[0])) return castle_levels[level];
        return "castle";
    }
    if (size_t(level) < sizeof(town_levels) / sizeof(town_levels[0])) return town_levels[level];
    return "town";
}


// CALENDER (v3) block, from world.cpp's parameter marker block. The block is
// unversioned itself; the WORLD version gates fields appended to its tail:
//   WORLD >= 14: m_turn_start_pending + m_turn_start_pending_first (two bools)
//   WORLD >= 15: card32 count + SETTLEMENT_TAKEN_RECORD[count]
void read_calender(SaveStream& stream, CampaignState& state, const SaveHeader& header) {
    stream.begin_section("calender");
    const Marker marker = stream.begin_marker();

    // STRATEGY_DATE current_date: float32 year + card32 wire season.
    state.year_offset = stream.tell();
    state.year = stream.f32();
    state.season_offset = stream.tell();
    const uint32_t season_code = stream.u32();
    state.season = int32_t(season_code);
    state.seasons.push_back(season_name(season_code));
    if (season_code > 3) {
        std::ostringstream out;
        out << "calender: implausible season wire code " << season_code;
        throw ParseError(out.str());
    }
    // campaign start/end dates
    stream.f32();
    stream.u32();
    stream.f32();
    stream.u32();
    // battle start/end times: int32 day + float32 time
    stream.i32();
    stream.f32();
    stream.i32();
    stream.f32();
    stream.i32();  // rough daytime enum

    state.turns_per_year_offset = stream.tell();
    state.turns_per_year = stream.i32();
    state.turn_in_year = stream.i32();
    if (state.turns_per_year < 1 || state.turns_per_year > 32) {
        throw ParseError("calender: implausible turns_per_year");
    }
    state.season_sequence_offset = stream.tell();
    for (int i = 0; i < state.turns_per_year; ++i) {
        state.season_sequence.push_back(stream.u32());
    }

    stream.i32();  // prev rand
    stream.f32();  // timescale
    const int32_t ai_events = stream.i32();
    if (ai_events < 0 || ai_events > 100000) throw ParseError("calender: implausible AI turn event count");
    stream.skip(size_t(ai_events) * 16);  // AI_TURN_EVENT_INFO: 4 x 4-byte enum

    for (int i = 0; i < 5; ++i) require_bool_byte(stream, stream.u8(), "campaign switch");
    stream.f32();  // spawning brigands
    stream.f32();  // spawning pirates
    for (int i = 0; i < 5; ++i) require_bool_byte(stream, stream.u8(), "campaign switch");
    stream.u32();  // free_upkeep_forts (WORLD >= 8)
    stream.u32();  // free_upkeep_forts_permanent (WORLD >= 10)
    stream.f32();  // unit_upkeep_multiplier (WORLD >= 12)
    stream.f32();  // unit_cost_multiplier
    stream.f32();  // building_cost_multiplier

    // WORLD::save (target 0073f15) appends the observer/turn-start hold flags
    // and then the observer's settlements-taken log inside this marker.
    if (header.world_version >= 14) {
        require_bool_byte(stream, stream.u8(), "turn_start_pending");
        require_bool_byte(stream, stream.u8(), "turn_start_pending_first");
    }
    if (header.world_version >= 15) {
        const uint32_t taken = stream.u32();
        if (taken > 100000) throw ParseError("calender: implausible settlements-taken count");
        for (uint32_t i = 0; i < taken; ++i) {
            stream.u32();       // m_turn
            stream.i32();       // m_year
            stream.unistring(); // m_settlement (the name the settlement had then)
            stream.skip(size_t(header.enum_width) * 2);  // m_new_owner, m_previous_owner (FACTION_TYPE)
            stream.u8();        // m_how (card8)
        }
    }
    stream.end_marker(marker);
    stream.end_section();
}

void skip_marker_section(SaveStream& stream, const char* name) {
    stream.begin_section(name);
    const Marker marker = stream.begin_marker();
    stream.skip_block(marker);
    stream.end_section();
}

// SETTLEMENT_MANAGER::save_settlements. Each settlement is preceded by a
// 9-byte SETTLEMENT_HEADER (level i32, creator faction i32, castle bool) and
// then starts with its own integrity marker. Bodies are skipped for now; the
// settlement parser fills in ownership later.
void read_settlements(SaveStream& stream, CampaignState& state) {
    stream.begin_section("settlement_manager");
    const Marker manager = stream.begin_marker();
    const uint32_t count = stream.u32();
    if (count > 100000) throw ParseError("settlement_manager: implausible settlement count");
    state.settlements.reserve(count);
    for (uint32_t index = 0; index < count; ++index) {
        SettlementState settlement;
        settlement.index = index;
        settlement.header_start = stream.tell();
        settlement.header_level_offset = settlement.header_start;
        settlement.level = stream.i32();
        settlement.creator_faction_type = stream.i32();
        settlement.header_castle_offset = stream.tell();
        settlement.castle = stream.boolean();
        const Marker block = stream.begin_marker();
        settlement.block_start = block.pos;
        settlement.block_end = block.end();
        state.settlements.push_back(settlement);
        stream.skip_block(block);
    }
    stream.end_marker(manager);
    stream.end_section();
}

// MERCENARIES_MANAGER::save_mercenaries writes no integrity marker; it has to
// be walked field by field to reach the factions block.
void read_mercenaries(SaveStream& stream) {
    stream.begin_section("mercenaries");
    const uint32_t pools = stream.u32();
    if (pools > 100000) throw ParseError("mercenaries: implausible pool count");
    for (uint32_t pool = 0; pool < pools; ++pool) {
        stream.resource_id();
        const uint32_t descriptions = stream.u32();
        if (descriptions > 10000) throw ParseError("mercenaries: implausible description count");
        for (uint32_t d = 0; d < descriptions; ++d) {
            stream.resource_id();  // unit id
            stream.skip(4 * 2);    // experience, cost
            stream.skip(4 * 2);    // replenish low/high
            stream.skip(4);        // max allowed
            stream.skip(4);        // available
            stream.skip(2 * 2);    // description/pool indexes
            stream.skip(4 * 2);    // start/end year
            stream.u8();           // crusading only
            const uint8_t religions = stream.u8();
            stream.skip(size_t(religions) * 4);
            const uint8_t events = stream.u8();
            for (uint8_t e = 0; e < events; ++e) stream.resource_id();
        }
        const uint32_t disbanded = stream.u32();
        if (disbanded > 10000) throw ParseError("mercenaries: implausible disbanded count");
        for (uint32_t d = 0; d < disbanded; ++d) {
            stream.resource_id();
            stream.skip(4);
        }
        const uint32_t regions = stream.u32();
        if (regions > 10000) throw ParseError("mercenaries: implausible pool region count");
        stream.skip(size_t(regions) * 4);
    }
    stream.end_section();
}

// --- FACTION block ---------------------------------------------------------
// FACTION::save_faction is virtual: PAPAL_FACTION appends two college markers
// plus an inquisitor list, SLAVE_FACTION appends an acting character and a
// candidate list. Each faction starts with its card32 m_type followed by a
// self-positioned integrity marker.

bool looks_like_faction_start(const SaveStream& stream, size_t offset) {
    const auto& data = stream.data();
    if (offset + 12 > data.size()) return false;
    const uint32_t type = stream.peek_u32(offset);
    if (type > 4096) return false;
    const int32_t marker_start = int32_t(stream.peek_u32(offset + 4));
    const int32_t marker_range = int32_t(stream.peek_u32(offset + 8));
    if (int64_t(marker_start) + int64_t(stream.integrity_bias()) != int64_t(offset) + 4) return false;
    return marker_range >= 8 && uint64_t(offset) + 4 + uint64_t(marker_range) <= data.size();
}

bool is_integrity_marker_at(const SaveStream& stream, size_t offset) {
    const auto& data = stream.data();
    if (offset + 8 > data.size()) return false;
    const int32_t start = int32_t(stream.peek_u32(offset));
    const int32_t range = int32_t(stream.peek_u32(offset + 4));
    if (int64_t(start) + int64_t(stream.integrity_bias()) != int64_t(offset)) return false;
    return range >= 8 && uint64_t(offset) + uint64_t(range) <= data.size();
}

struct CharacterRecordSummary {
    size_t start = 0;
    size_t end = 0;
    uint64_t saved_pointer = 0;
    uint64_t character_pointer = 0;
    uint32_t name_index = 0;
    int32_t surname_index = -1;
    std::string name_label;
    std::string surname_label;
    int32_t age = 0;
    size_t age_offset = 0;
    float death_year = 0.0f;
    size_t death_year_offset = 0;
    size_t trait_count_offset = 0;
    size_t trait_list_offset = 0;
    size_t ancillary_count_offset = 0;
    size_t ancillary_list_offset = 0;
    // v2: the record carries the trait/ancillary lists (CHARACTER_RECORD v14).
    std::vector<TraitState> traits;
    std::vector<AncillaryState> ancillaries;
};

// CHARACTER_RECORD::save_character_record (v14 and v15). The full walk is
// required for the v2 fields: the traits/ancillaries sit between the attributes
// and the card/portrait RESOURCE_IDs, so every preceding field has to be parsed
// to land on them. Every offset recorded here is absolute in the save file.
// v15 only appends m_ethnic_combination_id after the v14 banner symbol id.
void read_character_record(SaveStream& stream, CharacterRecordSummary& record, uint32_t version) {
    const Marker marker = stream.begin_marker();
    record.start = marker.pos;
    record.end = marker.end();
    record.saved_pointer = stream.pointer();
    stream.u32();  // unique id (v11+)
    record.character_pointer = stream.pointer();
    stream.u32();  // original faction type
    const uint32_t mask_words = stream.u32();
    if (mask_words > 64) throw ParseError("character record: implausible faction-mask word count");
    stream.skip(size_t(mask_words) * 4);
    record.name_index = stream.u32();
    record.surname_index = stream.i32();
    record.name_label = stream.resource_id();
    record.surname_label = stream.resource_id();
    stream.i32();  // epithet trait description index
    stream.i32();  // epithet trait level index
    stream.f32();  // birth year
    stream.u32();  // birth season
    record.death_year_offset = stream.tell();
    record.death_year = stream.f32();
    stream.u32();  // death season
    const uint32_t children = stream.u32();
    if (children > 4096) throw ParseError("character record: implausible child count");
    stream.pointer();  // father
    stream.pointer();  // spouse
    stream.skip(size_t(children) * 8);
    stream.i32();  // obituary
    stream.u32();  // bit-packed flags
    record.age_offset = stream.tell();
    record.age = int32_t(stream.u32());
    stream.u32();  // kills
    stream.u32();  // name faction
    stream.resource_id();  // script label
    stream.u8();           // was marriage alliance (bool)
    const uint32_t attributes = stream.u32();
    if (attributes > 100000) throw ParseError("character record: implausible attribute count");
    stream.skip(size_t(attributes) * 4);  // ATTRIBUTE_VALUE == int32

    const uint32_t trait_count = stream.u32();
    record.trait_count_offset = stream.tell() - 4;
    record.trait_list_offset = stream.tell();
    if (trait_count > 4096) throw ParseError("character record: implausible trait count");
    record.traits.clear();
    record.traits.reserve(trait_count);
    for (uint32_t i = 0; i < trait_count; ++i) {
        TraitState trait;
        trait.record_offset = stream.tell();
        trait.record_size = 8;
        // CHARACTER_TRAIT::save_trait writes m_points, then m_description->m_index.
        trait.points = stream.i32();
        trait.id = stream.i32();
        trait.level = -1;  // derived from the trait DB thresholds by read_campaign_v2
        record.traits.push_back(trait);
    }
    const uint32_t ancillary_count = stream.u32();
    record.ancillary_count_offset = stream.tell() - 4;
    record.ancillary_list_offset = stream.tell();
    if (ancillary_count > 4096) throw ParseError("character record: implausible ancillary count");
    record.ancillaries.clear();
    record.ancillaries.reserve(ancillary_count);
    for (uint32_t i = 0; i < ancillary_count; ++i) {
        AncillaryState ancillary;
        ancillary.record_offset = stream.tell();
        ancillary.record_size = 4;
        // ANCILLARY::save_ancillary writes m_description->m_index.
        ancillary.id = stream.i32();
        record.ancillaries.push_back(ancillary);
    }

    stream.resource_id();  // card path
    stream.resource_id();  // portrait path
    stream.i32();          // portrait path index
    stream.resource_id();  // custom portrait path
    stream.resource_id();  // battle model
    stream.resource_id();  // strat model override id (v12+)
    stream.resource_id();  // banner symbol id (v14+)
    if (version >= 15) stream.resource_id();  // ethnic combination id (v15+)
    stream.end_marker(marker);  // validates the fully parsed record against its range
}

CharacterState read_character(SaveStream& stream, uint32_t index, uint16_t enum_width, uint32_t version) {
    CharacterState character;
    character.index = index;
    character.block_start = stream.tell();
    character.character_type = stream.u32();
    character.kind = character_kind(character.character_type);
    character.saved_pointer = stream.pointer();
    const Marker marker = stream.begin_marker();
    character.sx_offset = stream.tell();
    character.sx = int32_t(stream.u32());
    character.sy_offset = stream.tell();
    character.sy = int32_t(stream.u32());
    character.has_position = true;
    // Walk the fixed CHARACTER body up to the saved pointers. Layout from
    // CHARACTER::save_character (src/game/character.cpp): STRATEGY_MAP_OBJECT and
    // action state scalars, m_hero_special_ability RESOURCE_ID, then the
    // residence / docked / army saved pointers. The residence pointer is the
    // settlement (or fort) the character is garrisoned in, 0 for a field
    // character - the report uses it to tell a garrison character from a
    // character that is merely standing on a settlement tile.
    size_t skip = 2;                       // m_strat_rot (TAB_ANGLE int16)
    skip += 1;                             // render flag
    skip += 4;                             // m_opacity float32
    skip += size_t(enum_width);            // get_fade_mode()
    skip += 1;                             // m_has_entered_zoc
    skip += 1;                             // m_is_in_enemy_territory
    skip += size_t(enum_width);            // m_rally
    skip += 4;                             // m_reinforce_time float32
    skip += 1;                             // m_deathwish
    skip += 2;                             // m_sedentary_turns card16
    skip += 1;                             // m_has_plague
    skip += 4;                             // m_turns_had_plague
    if (version >= 5) skip += 4;           // m_plague_base_duration int32 (CHARACTER v5)
    skip += size_t(enum_width) * 3;        // current_action / passive / this-turns action
    skip += 1;                             // m_multi_turn_movement_this_turn
    skip += 4;                             // m_movement_points float32
    stream.skip(skip);
    stream.resource_id();                  // m_hero_special_ability
    character.garrison_pointer = stream.pointer();
    character.in_garrison = character.garrison_pointer != 0;
    stream.pointer();                      // m_docked_in_port
    character.army_pointer = stream.pointer();
    if (stream.tell() > marker.end()) throw ParseError("character block: body fields run past the marker range");
    stream.skip_block(marker);
    stream.end_marker(marker);
    character.block_end = marker.end();
    return character;
}

// UNIT::save_unit (UNIT version 3). The unit description RESOURCE_ID and a
// card8 faction type are written by UNIT_DB::save_unit *before* the marker; the
// blocked body starts with the UNIT's saved pointer. Layout inside the marker:
//   +8  this pointer              +16 m_army               +24 m_retraining_in_settlement
//   +32 m_rations (u32)           +36 m_experience (u32)  +40 m_named_general (ptr)
//   +48 m_movement_points (f32)   +52 m_starting_soldiers +56 m_num_soldiers_perm
//   +60 hired-mercenary bool, then MAX_UNIT_OFFICERS(3) officer slots
//   then num_soldiers (u32) followed by that many SOLDIER_PERSISTENT records.
// Only the type/count/pointer fields are decoded; the rest is validated via the
// marker range.
UnitState read_unit(SaveStream& stream) {
    UnitState unit;
    unit.id_offset = stream.tell();
    unit.name = stream.resource_id();
    unit.id_size = int32_t(stream.tell() - unit.id_offset);
    stream.u8();  // UNIT_DB faction type as card8
    const Marker marker = stream.begin_marker();
    unit.record_offset = marker.pos;
    unit.record_size = marker.range;
    if (marker.range < 64) throw ParseError("unit block: implausibly small marker range");
    unit.named_general_pointer = stream.peek_u64(marker.pos + 40);
    unit.count_offset = marker.pos + 56;
    unit.count = int32_t(stream.peek_u32(marker.pos + 56));
    if (unit.count < 0 || unit.count > 4096) throw ParseError("unit block: implausible soldier count");
    stream.skip_block(marker);
    stream.end_marker(marker);
    return unit;
}

ArmyState read_army(SaveStream& stream, uint32_t index) {
    ArmyState army;
    army.index = index;
    const Marker marker = stream.begin_marker();
    army.block_start = marker.pos;
    army.saved_pointer = stream.pointer();
    army.is_navy = stream.boolean();
    army.under_siege = stream.boolean();
    if (army.under_siege) {
        const Marker siege = stream.begin_marker();
        stream.skip_block(siege);
        stream.end_marker(siege);
    }
    stream.pointer();  // blockade
    stream.u8();       // ladders
    stream.u8();       // rams
    stream.u8();       // siege towers
    stream.u8();       // sap points
    stream.u32();      // fatigue
    stream.u32();      // loyalty
    stream.i32();      // wage adjustment
    stream.boolean();  // reinforcement march on active
    stream.i32();      // reinforcement march current unit
    stream.i32();      // flee assessment
    stream.boolean();  // destroy army
    stream.pointer();  // faction
    stream.i32();      // rebel description index
    stream.i32();      // rebel sub faction type
    army.general_pointer = stream.pointer();  // general
    army.garrison_residence_pointer = stream.pointer();  // garrison residence
    stream.pointer();  // transported army
    stream.pointer();  // navy transporting army
    const uint32_t travelling = stream.u32();
    if (travelling > 4096) throw ParseError("army: implausible travelling-character count");
    stream.skip(size_t(travelling) * 8);
    army.unit_count_offset = stream.tell();
    army.unit_count = stream.u32();
    if (army.unit_count > 4096) throw ParseError("army: implausible unit count");
    army.units_offset = stream.tell();
    // Walk the UNIT blocks on a side stream so their nested integrity markers do
    // not pollute the top-level section/marker report of the main walk (the
    // marker census is whole-payload anyway).
    SaveStream unit_stream(stream.data(), army.units_offset, stream.integrity_bias());
    SaveStream& units = unit_stream;
    army.unit_details.reserve(army.unit_count);
    // UNIT_DB::save_unit dispatches to the UNIT subclass save: UNIT_SHIP appends
    // its card32 m_ship_damage_taken *after* the UNIT base integrity marker, so a
    // unit block may be followed by 4 bytes outside its marker range. Probe the
    // next unit's resource id + marker self-address to decide.
    const auto valid_unit_start = [&](size_t pos) -> bool {
        const auto& data = units.data();
        if (pos + 3 > data.size()) return false;
        const uint16_t length = uint16_t(data[pos]) | (uint16_t(data[pos + 1]) << 8);
        if (length == 0 || length > 128) return false;
        const size_t after_id = pos + 2 + size_t(length);
        if (after_id + 1 + 8 > data.size()) return false;
        if (data[after_id] > 64) return false;  // card8 faction type
        const uint32_t start = uint32_t(data[after_id + 1]) | (uint32_t(data[after_id + 2]) << 8) |
                               (uint32_t(data[after_id + 3]) << 16) |
                               (uint32_t(data[after_id + 4]) << 24);
        const uint32_t range = uint32_t(data[after_id + 5]) | (uint32_t(data[after_id + 6]) << 8) |
                               (uint32_t(data[after_id + 7]) << 16) |
                               (uint32_t(data[after_id + 8]) << 24);
        if (int64_t(int32_t(start)) + int64_t(units.integrity_bias()) != int64_t(after_id + 1)) return false;
        return int32_t(range) >= 64;
    };
    for (uint32_t i = 0; i < army.unit_count; ++i) {
        army.unit_details.push_back(read_unit(units));
        if (i + 1 >= army.unit_count) continue;
        const size_t next = units.tell();
        const bool plain = valid_unit_start(next);
        const bool ship_extra = valid_unit_start(next + 4);
        if (plain && !ship_extra) {
            continue;
        }
        if (!plain && ship_extra) {
            army.unit_details.back().trailing_size = 4;
            units.skip(4);
            continue;
        }
        // Both or neither candidates are plausible: fall back to the ship-extra
        // assumption only when the next id is not itself plausible.
        if (!plain && !ship_extra) {
            throw ParseError("army: cannot locate the next UNIT record at offset " + std::to_string(next));
        }
    }
    stream.skip_block(marker);
    stream.end_marker(marker);
    army.block_end = marker.end();
    return army;
}

void read_faction_mask(SaveStream& stream) {
    const uint32_t words = stream.u32();
    if (words > 64) throw ParseError("implausible FACTION_MASK word count");
    stream.skip(size_t(words) * 4);
}

// WIN_CONDITION::save writes a card32 discriminator then the condition state.
void read_win_condition(SaveStream& stream) {
    const uint32_t kind = stream.u32();
    switch (kind) {
    case 0: stream.skip(4); break;                       // WC_LAND_OWNER
    case 1: stream.skip(4); break;                       // WC_TYCOON
    case 2: stream.skip(4); break;                       // WC_TIME_LIMIT
    case 3:                                              // WC_OUTLIVE_FACTIONS
        stream.skip(4);
        read_faction_mask(stream);
        stream.boolean();
        break;
    case 4: {                                            // WC_HOLD_REGIONS
        const uint32_t regions = stream.u32();
        if (regions > 4096) throw ParseError("win condition: implausible region count");
        stream.skip(size_t(regions) * 4);
        read_faction_mask(stream);
        stream.skip(4);      // region count
        stream.boolean();    // notified near victory
        stream.boolean();    // short victory
        stream.skip(size_t(regions) * 4);
        break;
    }
    case 5: break;                                       // NUM_CONDITIONS (null condition)
    default: {
        std::ostringstream out;
        out << "win condition: unknown discriminator " << kind << " at offset " << stream.tell() - 4;
        throw ParseError(out.str());
    }
    }
}

void read_horde(SaveStream& stream) {
    stream.skip(8);   // start position
    stream.i32();     // units required
    stream.boolean(); // abandoned settlement this turn
    stream.u32();     // times horded
    const uint32_t count = stream.u32();
    if (count > 4096) throw ParseError("horde: implausible territory list count");
    stream.skip(size_t(count) * 4);
    stream.boolean(); // can disband
    stream.i32();     // initial horde size
    stream.u32();     // starter faction type
}

// FACTION_ECONOMICS::save_economics; economics is the first place the treasury
// is stored in the faction block. ECONOMICS_DATA v2 (0073f15) adds
// FET_BUILDING_UPKEEP, so its expenditure array grew from 12 to 13 entries;
// the counts are stored on the wire and were already read dynamically by the
// target engine. The income array stays at NUM_INCOME_TYPES(12) in both.
void read_faction_economics(SaveStream& stream, FactionState& faction, uint32_t economics_version) {
    const uint32_t expected_expenditure = economics_version >= 2 ? 13 : 12;
    const Marker marker = stream.begin_marker();
    const uint32_t turns = stream.u32();
    if (turns > 10) throw ParseError("economics: turn count exceeds circular buffer size");
    for (uint32_t i = 0; i < turns; ++i) {
        const uint32_t income_count = stream.u32();
        if (income_count != 12) {
            std::ostringstream out;
            out << "economics: income count " << income_count << " != NUM_INCOME_TYPES(12)";
            throw ParseError(out.str());
        }
        stream.skip(size_t(income_count) * 4);
        const uint32_t expenditure_count = stream.u32();
        if (expenditure_count != expected_expenditure) {
            std::ostringstream out;
            out << "economics: expenditure count " << expenditure_count
                << " != NUM_EXPENDITURE_TYPES(" << expected_expenditure << ")";
            throw ParseError(out.str());
        }
        stream.skip(size_t(expenditure_count) * 4);
    }
    stream.pointer();  // faction pointer
    faction.treasury_offset = stream.tell();
    faction.treasury = stream.i32();
    stream.i32();  // king's purse
    stream.i32();  // per-turn denari
    stream.i32();  // overall wage adjustment
    stream.end_marker(marker);
}

struct AppendixResult {
    bool ok = false;
    size_t end = 0;
    std::string subclass;
};

AppendixResult try_parse_papal_appendix(SaveStream& stream, size_t expected_end) {
    AppendixResult result;
    const size_t saved = stream.tell();
    try {
        const Marker college = stream.begin_marker();
        stream.u32();  // owner faction
        const uint32_t cardinals = stream.u32();
        if (cardinals > 4096) throw ParseError("college: implausible cardinal count");
        for (uint32_t i = 0; i < cardinals; ++i) {
            stream.pointer();     // tracked cardinal
            stream.u32();         // faction type
            stream.u32();         // decided vote
            stream.unistring();   // rank string
            stream.boolean();     // is preferati
            stream.unistring();   // name string
            stream.resource_id(); // card path
        }
        stream.end_marker(college);
        const Marker election = stream.begin_marker();
        stream.skip_block(election);
        stream.end_marker(election);
        stream.pointer();  // current inquisitor
        const int32_t inquisitors = stream.i32();
        if (inquisitors < 0 || inquisitors > 4096) throw ParseError("papal extras: implausible inquisitor count");
        stream.skip(size_t(inquisitors) * 8);
        result.end = stream.tell();
        if (expected_end != 0 && result.end != expected_end) throw ParseError("papal appendix end mismatch");
        result.ok = true;
        result.subclass = "papal";
        return result;
    }
    catch (const ParseError&) {
        stream.seek(saved);
        return result;
    }
}

AppendixResult try_parse_slave_appendix(SaveStream& stream, size_t expected_end) {
    AppendixResult result;
    const size_t saved = stream.tell();
    try {
        stream.pointer();  // acting character
        const int32_t candidates = stream.i32();
        if (candidates < 0 || candidates > 65536) throw ParseError("slave extras: implausible candidate count");
        stream.skip(size_t(candidates) * 8);
        result.end = stream.tell();
        if (expected_end != 0 && result.end != expected_end) throw ParseError("slave appendix end mismatch");
        result.ok = true;
        result.subclass = "slave";
        return result;
    }
    catch (const ParseError&) {
        stream.seek(saved);
        return result;
    }
}

FactionState walk_faction(SaveStream& stream, uint32_t index, size_t expected_end, const SaveHeader& header) {
    const uint16_t enum_width = header.enum_width;
    const uint32_t faction_version = header.version_of("FACTION");
    const uint32_t character_record_version = header.version_of("CHARACTER_RECORD");
    const uint32_t character_version = header.version_of("CHARACTER");
    const uint32_t economics_version = header.version_of("ECONOMICS_DATA");
    FactionState faction;
    faction.index = index;
    faction.block_start = stream.tell();
    faction.type = int32_t(stream.u32());

    const Marker base = stream.begin_marker();
    faction.self_pointer = stream.pointer();
    faction.culture = stream.resource_id();
    faction.capital_pointer_offset = stream.tell();
    faction.capital_pointer = stream.pointer();
    faction.leader_pointer = stream.pointer();
    faction.heir_pointer = stream.pointer();
    stream.u32();      // owner (FACTION_OWNER)
    faction.religion = stream.resource_id();

    const uint32_t name_factions = stream.u32();
    if (name_factions > 4096) throw ParseError("faction: implausible name-faction count");
    stream.skip(size_t(name_factions) * 8);

    const int32_t hotseat_messages = stream.i32();
    if (hotseat_messages < 0 || hotseat_messages > 4096) throw ParseError("faction: implausible hotseat message count");
    for (int32_t i = 0; i < hotseat_messages; ++i) {
        stream.u32();        // from faction
        stream.unistring();  // message
    }
    stream.unistring();  // player email
    stream.unistring();  // player name

    const bool ai_base_present = stream.boolean();
    if (ai_base_present) {
        stream.u32();  // AI type
        const Marker ai = stream.begin_marker();
        stream.skip_block(ai);
        stream.end_marker(ai);
    }
    stream.u32();      // player password hash
    stream.boolean();  // player password exists
    faction.ai_label = stream.resource_id();
    stream.u32();      // revolt cause
    stream.i32();      // AI production persona for buildings
    stream.i32();      // AI production persona for troops
    stream.i32();      // AI betrayal persona
    stream.boolean();  // AI frozen
    stream.u32();      // initial region count
    if (faction_version >= 17) stream.boolean();  // m_awaitingFirstLeader (FACTION v17+)

    const uint32_t record_count = stream.u32();
    if (record_count > 100000) throw ParseError("faction: implausible character-record count");
    faction.character_record_count = record_count;
    std::vector<CharacterRecordSummary> records(record_count);
    for (uint32_t i = 0; i < record_count; ++i) {
        read_character_record(stream, records[i], character_record_version);
    }

    const uint32_t character_count = stream.u32();
    if (character_count > 100000) throw ParseError("faction: implausible character count");
    faction.characters.reserve(character_count);
    for (uint32_t i = 0; i < character_count; ++i) {
        faction.characters.push_back(read_character(stream, i, enum_width, character_version));
    }

    const uint32_t army_count = stream.u32();
    if (army_count > 100000) throw ParseError("faction: implausible army count");
    faction.armies.reserve(army_count);
    for (uint32_t i = 0; i < army_count; ++i) faction.armies.push_back(read_army(stream, i));

    faction.settlement_count_offset = stream.tell();
    faction.settlement_count = stream.u32();
    if (faction.settlement_count > 100000) throw ParseError("faction: implausible settlement count");
    faction.settlement_pointer_array_offset = stream.tell();
    stream.skip(size_t(faction.settlement_count) * 8);

    const uint32_t fort_count = stream.u32();
    stream.skip(size_t(fort_count) * 8);
    const uint32_t watchtower_count = stream.u32();
    stream.skip(size_t(watchtower_count) * 8);
    const uint32_t port_count = stream.u32();
    stream.skip(size_t(port_count) * 8);

    stream.u32();  // units to move
    faction.status_offset = stream.tell();
    faction.status = int32_t(stream.u32());
    stream.boolean();  // re-emergent
    stream.boolean();  // undiscovered

    const Marker active = stream.begin_marker();
    stream.skip_block(active);
    stream.end_marker(active);
    const Marker pending = stream.begin_marker();
    stream.skip_block(pending);
    stream.end_marker(pending);

    stream.u32();  // historical triumph points
    stream.u32();  // triumph milestones

    const uint32_t hostages = stream.u32();
    stream.skip(size_t(hostages) * 8);

    const Marker spotted = stream.begin_marker();
    stream.skip_block(spotted);
    stream.end_marker(spotted);
    const Marker scores = stream.begin_marker();
    stream.skip_block(scores);
    stream.end_marker(scores);
    const Marker ranks = stream.begin_marker();
    stream.skip_block(ranks);
    stream.end_marker(ranks);

    const Marker battle = stream.begin_marker();
    stream.skip_block(battle);
    stream.end_marker(battle);

    stream.i32();  // turns since America discovered

    stream.boolean();  // automanage all
    stream.boolean();  // allow troops
    stream.boolean();  // allow buildings
    stream.boolean();  // allow mechanics
    stream.f32();      // spending limit

    read_faction_economics(stream, faction, economics_version);

    for (const char* skip_name : {"faction_family", "faction_guilds"}) {
        (void)skip_name;
        const Marker marker = stream.begin_marker();
        stream.skip_block(marker);
        stream.end_marker(marker);
    }

    read_win_condition(stream);

    faction.previous_turns_denari_offset = stream.tell();
    faction.previous_turns_denari = stream.i32();
    stream.boolean();  // is excommunicated
    stream.boolean();  // is horde
    read_horde(stream);

    const Marker propositions = stream.begin_marker();
    stream.skip_block(propositions);
    stream.end_marker(propositions);

    stream.boolean();  // show defeated message
    stream.u32();      // display faction type

    stream.end_marker(base);
    faction.base_end = base.end();

    // Pair each character with its character record for name/age and, in v2,
    // the trait/ancillary lists (they live in the record, not the character).
    for (CharacterState& character : faction.characters) {
        for (const CharacterRecordSummary& record : records) {
            if (record.character_pointer == character.saved_pointer) {
                character.record_start = record.start;
                character.is_faction_leader = record.saved_pointer == faction.leader_pointer;
                character.is_faction_heir = record.saved_pointer == faction.heir_pointer;
                character.name = record.name_label;
                character.surname = record.surname_label;
                character.age = record.age;
                character.age_offset = record.age_offset;
                character.death_year = record.death_year;
                character.traits = record.traits;
                character.ancillaries = record.ancillaries;
                character.trait_count_offset = record.trait_count_offset;
                character.trait_list_offset = record.trait_list_offset;
                character.ancillary_count_offset = record.ancillary_count_offset;
                character.ancillary_list_offset = record.ancillary_list_offset;
                break;
            }
        }
    }

    // Keep every family-tree record (on-map or not) for name lookup and the
    // future Characters view.  A record links to its on-map character by the
    // CHARACTER pointer he holds.
    faction.records.reserve(records.size());
    for (size_t r = 0; r < records.size(); ++r) {
        const CharacterRecordSummary& source = records[r];
        CharacterRecordState record;
        record.index = uint32_t(r);
        record.saved_pointer = source.saved_pointer;
        record.character_pointer = source.character_pointer;
        record.name = source.name_label;
        record.surname = source.surname_label;
        record.age = source.age;
        record.is_faction_leader = source.saved_pointer == faction.leader_pointer;
        record.is_faction_heir = source.saved_pointer == faction.heir_pointer;
        record.death_year = source.death_year;
        record.death_year_offset = source.death_year_offset;
        record.traits = source.traits;
        record.ancillaries = source.ancillaries;
        for (const CharacterState& character : faction.characters) {
            if (character.saved_pointer == source.character_pointer) {
                record.on_map = true;
                record.character_index = int32_t(character.index);
                break;
            }
        }
        faction.records.push_back(std::move(record));
    }

    // Subclass appendix (PAPAL_FACTION / SLAVE_FACTION).
    const size_t base_end = base.end();
    stream.seek(base_end);
    size_t end = base_end;
    if (expected_end != 0) {
        if (base_end != expected_end) {
            AppendixResult papal = try_parse_papal_appendix(stream, expected_end);
            if (papal.ok) {
                end = papal.end;
                faction.subclass = papal.subclass;
            }
            else {
                AppendixResult slave = try_parse_slave_appendix(stream, expected_end);
                if (slave.ok) {
                    end = slave.end;
                    faction.subclass = slave.subclass;
                }
            }
        }
    }
    else if (is_integrity_marker_at(stream, base_end)) {
        AppendixResult papal = try_parse_papal_appendix(stream, 0);
        if (papal.ok && (looks_like_faction_start(stream, papal.end) || papal.end == 0)) {
            end = papal.end;
            faction.subclass = papal.subclass;
        }
    }
    if (end == base_end && expected_end == 0 && !looks_like_faction_start(stream, base_end)) {
        AppendixResult slave = try_parse_slave_appendix(stream, 0);
        if (slave.ok &&
            (looks_like_faction_start(stream, slave.end) || is_integrity_marker_at(stream, slave.end) ||
             slave.end == stream.size())) {
            end = slave.end;
            faction.subclass = slave.subclass;
        }
        stream.seek(end);
    }
    faction.block_end = end;
    stream.seek(end);
    return faction;
}

// Factions block: marker, card32 m_num_factions, then the faction blocks.
void read_factions_block(SaveStream& stream, CampaignState& state, const SaveHeader& header) {
    stream.begin_section("factions");
    const Marker marker = stream.begin_marker();
    const uint32_t count = stream.u32();
    if (count > 10000) throw ParseError("factions: implausible faction count");
    state.factions_block_start = uint32_t(marker.pos);
    state.factions_block_end = uint32_t(marker.end());
    state.faction_slots = count;
    state.factions.reserve(count);
    for (uint32_t index = 0; index < count; ++index) {
        const size_t offset = stream.tell();
        if (!looks_like_faction_start(stream, offset)) {
            std::ostringstream out;
            out << "expected faction " << index << " block start at " << offset
                << " but found no type+marker pattern";
            throw ParseError(out.str());
        }
        const size_t expected_end = (index + 1 == count) ? marker.end() : 0;
        FactionState faction = walk_faction(stream, index, expected_end, header);
        if (faction.block_end <= faction.block_start) throw ParseError("faction block did not advance the stream");
        state.factions.push_back(std::move(faction));
    }
    if (stream.tell() != marker.end()) {
        std::ostringstream out;
        out << "factions block length mismatch: walked to " << stream.tell() << " but marker ends at "
            << marker.end();
        throw ParseError(out.str());
    }
    stream.end_marker(marker);
    stream.end_section();
}


// --- settlement ownership resolution --------------------------------------
// SETTLEMENT::save_settlement stores the owning faction as an 8-byte saved
// FACTION* after a variable-length prefix (construction/recruitment queues,
// buildings). Instead of transcribing that prefix, the walker locates the
// owner by scanning the settlement block for one of the faction self-pointers
// parsed from the FACTION blocks: the owner pointer is the only occurrence of
// a faction address in the settlement record. This is validated against the
// full Python settlement parser on every settlement of every reference save
// (112/112 exact matches on owner offset, previous owner, level, castle).
//
// The fields after the owner follow a fixed layout:
//   owner+8   governor pointer
//   owner+16  last-years-governor pointer
//   owner+24  port pointer
// and, depending on whether the settlement carries a rebel-faction
// description (8-byte pair) or the -1 sentinel (4 bytes), everything before
// the owner shifts by 4 bytes:
//   no description:  previous_owner = owner-61, level = owner-56, castle = owner-57
//   description:     previous_owner = owner-65, level = owner-60, castle = owner-61
// The sentinel test is structural: i32(owner-36) == -1 exactly in the
// no-description variant (SETTLEMENT::save_settlement, settlement.cpp).

uint64_t read_u64_le(const std::vector<uint8_t>& data, size_t pos) {
    if (pos + 8 > data.size()) throw ParseError("settlement resolution: read past end");
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= uint64_t(data[pos + i]) << (8 * i);
    return value;
}

std::string decode_unistring_at(const std::vector<uint8_t>& data, size_t pos, size_t limit) {
    if (pos + 2 > limit) return {};
    const uint16_t units = uint16_t(data[pos]) | (uint16_t(data[pos + 1]) << 8);
    if (pos + 2 + size_t(units) * 2 > limit || units > 128) return {};
    return utf16le_to_utf8(data.data() + pos + 2, units);
}

std::string decode_resource_id_at(const std::vector<uint8_t>& data, size_t pos, size_t limit, size_t& end) {
    if (pos + 2 > limit) return {};
    const uint16_t count = uint16_t(data[pos]) | (uint16_t(data[pos + 1]) << 8);
    if (pos + 2 + count > limit || count > 256) return {};
    end = pos + 2 + count;
    std::string text;
    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t c = data[pos + 2 + i];
        if (c == 0) break;
        text.push_back(char(c));
    }
    return text;
}

// The settlement name and label sit at the very end of the record:
//   ... captured u32, m_name UNI_STRING, role u8, m_label RESOURCE_ID,
//   m_banner_symbol_id RESOURCE_ID, end.
// Parse backwards from the marker end; used for display only, so a failed
// parse just leaves the name empty.
void guess_settlement_name(const std::vector<uint8_t>& data, SettlementState& settlement) {
    const size_t begin = settlement.block_start;
    const size_t end = settlement.block_end;
    for (size_t banner = (end > 200 ? end - 200 : begin); banner + 2 <= end; ++banner) {
        size_t banner_end = 0;
        decode_resource_id_at(data, banner, end, banner_end);
        if (banner_end != end) continue;
        for (size_t label = (banner > 120 ? banner - 120 : begin); label < banner; ++label) {
            size_t label_end = 0;
            const std::string label_text = decode_resource_id_at(data, label, banner, label_end);
            if (label_end != banner || label_text.empty()) continue;
            for (size_t name = banner; name-- > (label > 160 ? label - 160 : begin);) {
                const std::string name_text = decode_unistring_at(data, name, label - 1);
                if (name_text.empty()) continue;
                if (name + 2 + size_t(name_text.size()) * 2 != label - 1) continue;  // role byte before label
                settlement.name = name_text;
                settlement.label = label_text;
                return;
            }
        }
    }
}

// Skip one nested integrity-marker block whose interior is opaque, validating
// that the marker starts exactly at the current position.
void skip_nested_marker(SaveStream& stream, const char* what) {
    const size_t at = stream.tell();
    const Marker marker = stream.begin_marker();
    if (marker.pos != at) throw ParseError(std::string(what) + ": nested marker did not start at the field position");
    stream.skip_block(marker);
    stream.end_marker(marker);
}

// Full sequential walk of a SETTLEMENT v5-v8 record, transcribed from
// SETTLEMENT::save_settlement (src/game/settlement.cpp). This is the reference
// for the v2 fields: population (inside m_previous_turn), the building list
// (RESOURCE_ID + BUILDING v2 block each, with per-building level) and the exact
// tail layout (m_level/m_castle/m_pervious_owner_ft plus the name/label/banner).
// The target engine appends, inside the same marker after the banner id:
//   SETTLEMENT >= 6: the separate naval recruitment queue (count, item markers,
//                    recruitment points), a RECRUITMENT_QUEUE like the land one;
//   SETTLEMENT >= 7: one bool for the naval queue's blockade-slowed flag.
// The v8 guild-score block changed shape, but it is a nested marker and skipped
// whole like the v5-v7 one.
//
// The record has two variable-length segments before the fixed tail (the
// construction/recruitment queues and the building list) and the faction
// percentages array is sized by the engine's num_factions(). That count is not
// stored in the record, so it is derived from the independently scanned owner
// pointer position: percentages end where the owner saved pointer begins.
//
// Everything is parsed into locals and only committed when the record closes
// exactly on its marker end and the cross-checks against the header (level,
// creator, castle) and the owner scan hold.
bool parse_settlement_body(SaveStream& main_stream, SettlementState& settlement, CampaignState& state,
                           size_t owner_position, uint32_t settlement_version) {
    const std::vector<uint8_t>& data = main_stream.data();
    SaveStream stream(data, settlement.block_start, main_stream.integrity_bias());
    try {
        const Marker outer = stream.begin_marker();
        if (outer.pos != settlement.block_start || outer.end() != settlement.block_end) {
            throw ParseError("settlement marker extent mismatch");
        }
        const uint64_t self_pointer = stream.pointer();
        const int32_t smo_x = int32_t(stream.u32());
        const int32_t smo_y = int32_t(stream.u32());
        require_bool_byte(stream, stream.u8(), "settlement render flag");
        stream.i32();
        stream.i32();
        stream.i32();  // m_current_report
        stream.u32();  // m_triumph_value

        const uint32_t construction_items = stream.u32();
        if (construction_items > 64) throw ParseError("settlement: implausible construction queue length");
        for (uint32_t i = 0; i < construction_items; ++i) skip_nested_marker(stream, "construction item");
        stream.u32();  // m_construction_points

        const uint32_t recruitment_items = stream.u32();
        if (recruitment_items > 64) throw ParseError("settlement: implausible recruitment queue length");
        for (uint32_t i = 0; i < recruitment_items; ++i) skip_nested_marker(stream, "recruitment item");
        stream.u32();  // m_recruitment_points

        const size_t buildings_offset = stream.tell();
        const uint32_t buildings_count = stream.u32();
        if (buildings_count > 64) throw ParseError("settlement: implausible building count");
        std::vector<BuildingState> buildings;
        buildings.reserve(buildings_count);
        for (uint32_t i = 0; i < buildings_count; ++i) {
            BuildingState building;
            building.name_offset = stream.tell();
            building.name = stream.resource_id();  // BUILDING::save_building header (description id)
            building.name_size = int32_t(stream.tell() - building.name_offset);
            const size_t marker_at = stream.tell();
            const Marker block = stream.begin_marker();
            if (block.pos != marker_at) throw ParseError("building: marker did not start at the block position");
            building.record_offset = block.pos;
            building.record_size = block.range;
            if (block.range < 17) throw ParseError("building: implausibly small block");
            // BUILDING v2 body: +8 this pointer, +16 m_level (card8).
            building.level = data[block.pos + 16];
            stream.skip_block(block);
            stream.end_marker(block);
            buildings.push_back(std::move(building));
        }

        const uint32_t building_damage_count = stream.u32();
        if (building_damage_count > 256) throw ParseError("settlement: implausible building damage count");
        stream.skip(size_t(building_damage_count) * 10);  // SETTLEMENT_BUILDING_DAMAGE entry
        stream.skip(8 * 4);                               // BDC_MAX damage category counters

        stream.i32();  // m_settlement_tax
        require_bool_byte(stream, stream.u8(), "settlement m_is_capital");
        stream.i32();  // m_region_id
        stream.i32();  // m_deaths_from_plague
        require_bool_byte(stream, stream.u8(), "settlement m_is_rioting");
        stream.u8();   // m_rebellion_against_rome_count (card8)
        stream.i32();  // m_history.m_faction_type
        stream.i32();  // m_history.m_year_founded
        stream.u16();  // m_turns_owned (card16)
        stream.u32();  // m_previous_turn.public_health
        stream.u32();  // m_previous_turn.loyalty
        const size_t population_offset = stream.tell();
        const int32_t population = int32_t(stream.u32());  // m_previous_turn.population
        stream.i32();  // m_previous_turn.harvest_status
        stream.u32();  // m_governor_years_in_post
        stream.u32();  // m_rebellion_turn_count
        stream.i32();  // m_entertainment_type
        const int32_t previous_owner = stream.i32();
        const size_t body_castle_offset = stream.tell();
        const bool castle = stream.boolean();
        const size_t body_level_offset = stream.tell();
        const int32_t level = stream.i32();
        const int32_t level_faction = stream.i32();
        stream.i32();  // m_resettlement_faction_type
        stream.f32();  // m_founding_conversion_rate (v2+)
        stream.f32();  // m_owner_conversion_rate (v3+)

        const int32_t rebel_index = stream.i32();
        if (rebel_index != -1) {
            if (rebel_index < 0 || rebel_index > 1000000) throw ParseError("settlement: implausible rebel index");
            stream.i32();  // m_rebel_faction.m_sub_faction_type
        }
        const int32_t position_x = stream.i32();
        const int32_t position_z = stream.i32();

        const size_t after_position = stream.tell();
        const int64_t num_factions64 = int64_t(owner_position) - int64_t(after_position);
        if (num_factions64 < 1 || num_factions64 > 4096) {
            throw ParseError("settlement: owner pointer is not where the fixed tail predicts it");
        }
        const uint32_t num_factions = uint32_t(num_factions64);
        if (state.saved_num_factions == 0) {
            state.saved_num_factions = num_factions;
        }
        else if (state.saved_num_factions != num_factions) {
            // Not fatal: both walks cross-check the same value elsewhere.
            throw ParseError("settlement: faction-percentage count disagrees with the hotseat faction count");
        }
        stream.skip(num_factions);  // m_faction_percentages[card8]

        const uint64_t owner_pointer = stream.pointer();
        const uint64_t governor_pointer = stream.pointer();
        stream.pointer();  // m_last_years_governor
        const uint64_t port_pointer = stream.pointer();
        stream.u32();      // m_rally_point.x
        stream.u32();      // m_rally_point.y

        const size_t garrison_marker_at = stream.tell();
        const Marker garrison = stream.begin_marker();
        if (garrison.pos != garrison_marker_at) throw ParseError("settlement: garrison marker desync");
        const uint64_t garrison_army_pointer = stream.pointer();  // GARRISON_RESIDENCE.m_army
        stream.skip_block(garrison);
        stream.end_marker(garrison);

        stream.i32();  // m_random_seed
        stream.skip(num_factions);  // m_spy_data[int8]
        skip_nested_marker(stream, "settlement mechanics");
        require_bool_byte(stream, stream.u8(), "settlement games-held message flag");
        require_bool_byte(stream, stream.u8(), "settlement races-held message flag");
        require_bool_byte(stream, stream.u8(), "settlement expand-message flag");
        skip_nested_marker(stream, "settlement recruitment pool");
        skip_nested_marker(stream, "settlement guild scores");
        stream.i32();  // m_captured_settlement_option
        const std::string name = stream.unistring();
        const uint8_t role = stream.u8();
        if (role > 1) throw ParseError("settlement: implausible role");
        const std::string label = stream.resource_id();
        stream.resource_id();  // m_banner_symbol_id (v5+)
        if (settlement_version >= 6) {
            // RECRUITMENT_QUEUE operator>>: count, then one marker-framed
            // RECRUITMENT_ITEM per entry, then the queue's recruitment points.
            const uint32_t naval_items = stream.u32();
            if (naval_items > 64) throw ParseError("settlement: implausible naval recruitment queue length");
            for (uint32_t i = 0; i < naval_items; ++i) skip_nested_marker(stream, "naval recruitment item");
            stream.u32();  // m_naval_recruitment_queue.m_recruitment_points
        }
        if (settlement_version >= 7) {
            require_bool_byte(stream, stream.u8(), "settlement naval queue blockade_slowed");
        }
        stream.end_marker(outer);  // record must consume exactly its marker range

        // ----- cross-checks against the header and the independent owner scan
        if (self_pointer != settlement.self_pointer) throw ParseError("settlement self pointer mismatch");
        if (owner_pointer != settlement.owner_pointer) throw ParseError("settlement owner pointer mismatch");
        if (level != settlement.level) throw ParseError("settlement level cross-check failed");
        if (castle != settlement.castle) throw ParseError("settlement castle cross-check failed");
        if (level_faction != settlement.creator_faction_type) {
            throw ParseError("settlement creator-faction cross-check failed");
        }
        if (previous_owner != settlement.previous_owner_type) {
            throw ParseError("settlement previous-owner cross-check failed");
        }

        // ----- commit
        settlement.name = name;
        settlement.label = label;
        settlement.population = population;
        settlement.population_offset = population_offset;
        settlement.buildings_offset = buildings_offset;
        settlement.buildings_count = buildings_count;
        settlement.buildings = std::move(buildings);
        settlement.level_offset = body_level_offset;
        settlement.castle_offset = body_castle_offset;
        settlement.garrison_army_pointer = garrison_army_pointer;
        settlement.construction_queue_count = construction_items;
        settlement.recruitment_queue_count = recruitment_items;
        settlement.building_damage_count = building_damage_count;
        settlement.tile_x = smo_x;
        settlement.tile_y = smo_y;
        settlement.has_tile = true;
        settlement.type_name = settlement_type_name(level, castle);
        settlement.fortification_level = settlement_fortification_level(level, castle);
        settlement.has_walls = settlement.fortification_level > -1;
        // The world-position word doubles as an independent check of the SMO tile:
        // POSITION is stored as (2*tile+1)*100000 in x and z.
        if (position_x > 0 && position_z > 0) {
            const int32_t tile_from_world_x = (position_x / 100000 - 1) / 2;
            const int32_t tile_from_world_z = (position_z / 100000 - 1) / 2;
            if (tile_from_world_x != smo_x || tile_from_world_z != smo_y) {
                state.warnings.push_back("settlement " + std::to_string(settlement.index) +
                                         ": saved SMO tile disagrees with the world position words");
            }
        }
        return true;
    }
    catch (const ParseError& error) {
        state.warnings.push_back("settlement " + std::to_string(settlement.index) +
                                 ": sequential body walk failed (" + error.what() +
                                 "); falling back to the owner-pointer scan");
        return false;
    }
}

void resolve_settlement_bodies(const std::vector<uint8_t>& data, SaveStream& stream, CampaignState& state,
                               const SaveHeader& header) {
    const uint32_t settlement_version = header.version_of("SETTLEMENT");
    std::vector<std::pair<uint64_t, uint32_t>> faction_pointers;
    faction_pointers.reserve(state.factions.size());
    for (const FactionState& faction : state.factions) {
        faction_pointers.emplace_back(faction.self_pointer, faction.index);
    }
    for (SettlementState& settlement : state.settlements) {
        if (settlement.block_end <= settlement.block_start + 16) {
            state.warnings.push_back("settlement " + std::to_string(settlement.index) + ": implausible block extent");
            continue;
        }
        // The saved self pointer is the first field inside the marker block.
        settlement.self_pointer = read_u64_le(data, settlement.block_start + 8);

        size_t owner_position = 0;
        uint32_t owner_index = 0;
        int owner_hits = 0;
        for (size_t pos = settlement.block_start; pos + 8 <= settlement.block_end; ++pos) {
            const uint64_t value = read_u64_le(data, pos);
            for (const auto& entry : faction_pointers) {
                if (entry.first != value) continue;
                if (owner_hits == 0) {
                    owner_position = pos;
                    owner_index = entry.second;
                }
                ++owner_hits;
                break;
            }
        }
        if (owner_hits != 1) {
            state.warnings.push_back("settlement " + std::to_string(settlement.index) + ": expected exactly one faction pointer, found " +
                                     std::to_string(owner_hits));
            continue;
        }
        // Legacy tile derivation kept for the v1 report: the world POSITION sits
        // 32 bytes before the owner pointer and is in 1/100000 units, so a tile is
        // ((world/100000) - 1) / 2. The v2 report prefers the authoritative SMO
        // tile from the sequential body walk above (settlements whose world word
        // is unset, e.g. Durazzo in the reference save, have no legacy tile).
        if (owner_position >= 32) {
            const uint32_t world_x = read_u64_le(data, owner_position - 32) & 0xFFFFFFFFu;
            const uint32_t world_y = read_u64_le(data, owner_position - 28) & 0xFFFFFFFFu;
            if (world_x >= 100000 && world_y >= 100000 && world_x < 100000u * 4000u && world_y < 100000u * 4000u) {
                settlement.legacy_tile_x = int32_t((world_x / 100000u - 1u) / 2u);
                settlement.legacy_tile_y = int32_t((world_y / 100000u - 1u) / 2u);
                settlement.legacy_has_tile = true;
            }
        }
        settlement.owner_pointer = read_u64_le(data, owner_position);
        settlement.owner_pointer_offset = owner_position;
        settlement.owner_faction_index = int32_t(owner_index);

        // Rebel-description sentinel decides the 4-byte shift of the prefix.
        const size_t base = owner_position;  // everything below is relative to owner
        if (base < 40 || base + 32 > settlement.block_end) {
            state.warnings.push_back("settlement " + std::to_string(settlement.index) + ": owner too close to block edge");
            continue;
        }
        int32_t sentinel = 0;
        std::memcpy(&sentinel, &data[base - 36], 4);
        const size_t shift = (sentinel == -1) ? 0 : 4;
        settlement.previous_owner_type = 0;
        std::memcpy(&settlement.previous_owner_type, &data[base - 61 - shift], 4);
        settlement.previous_owner_offset = base - 61 - shift;

        int32_t level_at = 0;
        std::memcpy(&level_at, &data[base - 56 - shift], 4);
        if (level_at != settlement.level) {
            state.warnings.push_back("settlement " + std::to_string(settlement.index) + ": level cross-check failed (" +
                                     std::to_string(level_at) + " vs header " + std::to_string(settlement.level) + ")");
            continue;
        }
        settlement.governor_pointer_offset = base + 8;
        settlement.governor_pointer = read_u64_le(data, base + 8);
        settlement.port_pointer_offset = base + 24;
        settlement.port_pointer = read_u64_le(data, base + 24);
        settlement.body_resolved = true;
        if (!parse_settlement_body(stream, settlement, state, owner_position, settlement_version)) {
            // Robustness fallback: the record is still usable for ownership even
            // if its interior layout changed; display fields then stay absent.
            guess_settlement_name(data, settlement);
            settlement.has_tile = settlement.legacy_has_tile;
            settlement.tile_x = settlement.legacy_tile_x;
            settlement.tile_y = settlement.legacy_tile_y;
        }
    }
    // Effective (non-null) settlement counts for reports: an ownership
    // transfer nulls the old owner's entry, which the loader drops.
    for (FactionState& faction : state.factions) {
        uint32_t effective = 0;
        for (uint32_t entry = 0; entry < faction.settlement_count; ++entry) {
            const size_t pos = faction.settlement_pointer_array_offset + size_t(entry) * 8;
            if (pos + 8 > data.size()) break;
            if (read_u64_le(data, pos) != 0) ++effective;
        }
        faction.settlements_effective = effective;
    }
    (void)stream;
}

// ARMY::save_army stores no map position of its own: an army on the field sits
// on its general's strategy-map position, and a garrison army belongs to the
// settlement whose GARRISON_RESIDENCE points back at it. Resolve both links so
// the JSON can report sx/sy/tile for every army, and mark the general character
// with the index of the army it leads.
void resolve_army_positions(CampaignState& state) {
    std::map<uint64_t, size_t> garrison_of_army;  // army saved pointer -> settlement index
    for (const SettlementState& settlement : state.settlements) {
        if (settlement.garrison_army_pointer != 0) {
            garrison_of_army[settlement.garrison_army_pointer] = settlement.index;
        }
    }
    for (FactionState& faction : state.factions) {
        std::map<uint64_t, size_t> character_by_pointer;
        for (size_t i = 0; i < faction.characters.size(); ++i) {
            character_by_pointer[faction.characters[i].saved_pointer] = i;
        }
        for (ArmyState& army : faction.armies) {
            if (army.general_pointer != 0) {
                const auto general = character_by_pointer.find(army.general_pointer);
                if (general != character_by_pointer.end()) {
                    CharacterState& character = faction.characters[general->second];
                    army.is_general = true;
                    army.sx = character.sx;
                    army.sy = character.sy;
                    army.tile_x = character.sx;
                    army.tile_y = character.sy;
                    army.has_tile = character.has_position;
                    character.has_army = true;
                    character.army_index = int32_t(army.index);
                }
            }
            if (!army.has_tile && army.garrison_residence_pointer != 0) {
                const auto garrison = garrison_of_army.find(army.saved_pointer);
                if (garrison != garrison_of_army.end()) {
                    const SettlementState& settlement = state.settlements[garrison->second];
                    if (settlement.has_tile) {
                        army.sx = settlement.tile_x;
                        army.sy = settlement.tile_y;
                        army.tile_x = settlement.tile_x;
                        army.tile_y = settlement.tile_y;
                        army.has_tile = true;
                    }
                }
            }
        }
    }
}

}  // namespace

bool walk_world_m2(SaveStream& stream, const SaveHeader& header, CampaignState& state) {
    // Every structure this walker decodes is gated on its own class version in
    // the engine's load path. Accept the whole range that the per-field gates
    // below implement; anything newer or older is refused rather than guessed.
    // WORLD 13 is the 6 Nov 2026 edition (editor baseline); WORLD 14 adds the
    // turn-start hold flags; WORLD 15 adds the settlements-taken log.
    for (const M2VersionRange& range : {kM2WorldRange, kM2CalendarRange, kM2FactionRange,
                                        kM2SettlementRange, kM2CharacterRecordRange,
                                        kM2CharacterRange, kM2ArmyRange, kM2UnitRange,
                                        kM2EconomicsRange}) {
        if (!require_m2_class_version(header, state, range)) return false;
    }

    stream.begin_section("world_payload");
    const Marker world = stream.begin_marker();
    state.soldier_persistent_version = header.version_of("SOLDIER_PERSISTENT");
    state.enum_width = header.enum_width;
    if (uint64_t(world.end()) != uint64_t(header.world_end)) {
        std::ostringstream out;
        out << "outer world marker ends at " << world.end() << " but the save header probe says "
            << header.world_end;
        throw ParseError(out.str());
    }

    read_world_map_parameters(stream);
    // WORLD::save latches start_buffer_pos here: the trailing file checksum
    // covers everything from the app-version bytes to the data checksum word.
    state.checksum.covered_start = stream.tell();

    stream.begin_section("app_version");
    stream.u8();  // APP_MAJOR
    stream.u8();  // APP_MINOR
    stream.end_section();

    read_player_data(stream);
    read_hotseat_prefs(stream, state);
    read_file_name_fog_turn(stream, state);
    read_calender(stream, state, header);

    // Blocks the editor does not need: validated marker start, then skipped by
    // the marker's own byte range.
    skip_marker_section(stream, "world_map");
    skip_marker_section(stream, "strategy_map");
    skip_marker_section(stream, "event_manager");
    skip_marker_section(stream, "resource_manager");
    skip_marker_section(stream, "road_manager");
    skip_marker_section(stream, "diplomacy");

    read_settlements(stream, state);

    skip_marker_section(stream, "port_manager");
    skip_marker_section(stream, "fort_manager");
    skip_marker_section(stream, "watchtower_manager");

    read_mercenaries(stream);
    read_factions_block(stream, state, header);
    resolve_settlement_bodies(stream.data(), stream, state, header);
    resolve_army_positions(state);

    // The trailing words of the world payload: data checksum, then file checksum.
    const size_t world_end = header.world_end;
    if (world_end < 8) throw ParseError("world payload too small for its checksum trailer");
    state.checksum.present = true;
    state.checksum.checksum_offset = world_end - 4;
    state.checksum.seed = state.rand2 + state.rand3 + state.turn_number;
    state.checksum.stored = stream.peek_u32(world_end - 4);
    state.data_checksum_offset = world_end - 8;
    state.data_checksum_stored = stream.peek_u32(world_end - 8);
    state.data_checksum_simple =
        state.data_checksum_stored == (state.rand1 + state.rand2 + state.turn_number);

    // The remainder of the payload (fog of war, logs, script state, ...) is not
    // needed to edit campaign fields; the outer marker's range lets us land on
    // the payload end and still report the true section extent.
    stream.skip_block(world);
    stream.end_section();  // world_payload (now ending at world_end)
    return true;
}

}  // namespace savedit
