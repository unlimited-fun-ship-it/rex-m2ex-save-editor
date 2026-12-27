#pragma once

// REX (Rome: Total War) WORLD-payload parser.
//
// This is a from-scratch transcription of the REX engine's own load path:
//   `WORLD::load`  (src/game_rtw/world.cpp) and the load functions of every
//   subsystem it calls, in save order.  Unlike the M2EX payload, REX uses the
//   legacy single-word integrity marker: `save_integrity_marker` writes one
//   card32 whose value is the absolute file offset of the marker itself, and
//   `load_integrity_marker` rejects the load when the value != the read
//   position.  There is no per-block byte range, so the payload can only be
//   understood by walking it in exactly the engine's save order; every marker
//   the engine validates is validated here too and reported by absolute offset.
//
// Scope of this file: read-only.  It reports the campaign-object shape from
// WEB_API.md plus REX-specific evidence (section order, marker census, the
// campaign trailer boundaries, per-value absolute offsets) so a future edit
// writer knows exactly what is fixed-width and where structural insertion is
// safe.  Nothing here writes to the payload.
//
// Version scope: WORLD v35 (the REX saves under test) and v38 (the current build,
// 0073f15e3), with the v36/v37 gates also implemented from the engine source.
// The layout deltas were transcribed from the target engine's save/load pairs:
//   WORLD v36  shared fog-of-war table per senate group (opaque here)
//   WORLD v37  m_turn_start_pending / m_turn_start_pending_first after first_time_call
//   WORLD v38  the settlements-taken log after those flags
//   WORLD_MAP_PARAMETERS v4  land_bridges byte after the two unistrings
//   FACTION v29  separate senate AI object after the AI base block (opaque span)
//   CHARACTER_RECORD v20  m_ethnic_seed + m_ethnic_combination_id at the record tail
//   ARMY v5/v6  prebattle withdraw rule (card8) + attack-prevented flag
//   UNIT v6/v7  replenish carry (float32) + ethnic composition entries at the tail
//   ROAD_MANAGER v3  road plan after the ROAD records
//   SETTLEMENT v13/v14  naval recruitment queue + blockade flag in the opaque tail
// Other versions are reported as unsupported with the version that failed rather
// than guessed.  Subsystem versions are gated from the version registry rather
// than paired with a WORLD version, because the engine bumps classes independently.

#include "save_format.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace savedit {

// Defined in campaign.hpp (kept as a forward declaration so this header stays
// independent of the campaign/M2 layer).
struct DataOptions;

// One `save_integrity_marker` occurrence, validated against its own position.
struct RexMarkerCheck {
    size_t offset = 0;      // absolute file offset of the marker word
    size_t declared = 0;    // the value read from the file (== offset for a valid marker)
    std::string section;    // walker section the marker closes/opens
    bool ok = false;
};

// A named contiguous byte range of the world payload.
struct RexSectionRange {
    std::string name;
    size_t start = 0;
    size_t end = 0;
};

// A region of the payload whose interior layout is NOT parsed yet; it is
// bounded by structural evidence (a validated marker, a manager end-magic or a
// sentinel) instead of by a guessed size.  Recorded so a future writer knows
// which bytes are opaque and why.
struct RexOpaqueBlock {
    std::string name;
    size_t start = 0;
    size_t end = 0;
    std::string reason;
};

struct RexPlayerData {
    bool in_battle = false;
    bool completed_phase = false;
    bool autoresolve_chosen = false;
    bool autoresolve = false;
    int32_t faction_type = -1;
};

struct RexTrait {
    int32_t id = -1;        // export_descr_character_traits file order
    int32_t points = 0;     // raw saved points (CHARACTER_TRAIT::m_points)
    size_t points_offset = 0;  // absolute offset of the saved points word
    std::string name;       // resolved from export_descr_character_traits when a data dir is supplied
    int32_t level = -1;     // derived from points via the trait thresholds, -1 when unknown
};

struct RexAncillary {
    int32_t id = -1;        // export_descr_ancillaries file order
    std::string name;
};

struct RexCharacter {
    uint32_t index = 0;                 // position in the faction's character array
    size_t record_offset = 0;           // CHARACTER_RECORD block (marker at this offset)
    size_t record_end = 0;
    size_t block_start = 0;             // CHARACTER block (marker at this offset)
    size_t block_end = 0;
    uint64_t saved_pointer = 0;         // at-save-time address (identity token)
    uint32_t unique_id = 0;             // CHARACTER_RECORD v14 unique id
    uint32_t character_type = 0;        // CHARACTER_TYPE enum word
    std::string kind;                   // general/captain/admiral/spy/...
    int32_t original_faction_type = -1;
    bool is_alive = false;
    bool is_male = false;
    bool is_child = false;
    bool is_faction_leader = false;
    bool is_faction_heir = false;
    int32_t age = 0;
    size_t age_offset = 0;              // absolute offset of CHARACTER_RECORD::m_age
    int32_t kills = 0;
    int32_t sx = 0;                     // strategy-map position (CHARACTER block)
    int32_t sy = 0;
    size_t sx_offset = 0;
    size_t sy_offset = 0;
    bool has_position = false;
    uint64_t army_pointer = 0;          // CHARACTER::m_army saved pointer
    size_t army_pointer_offset = 0;
    uint64_t garrison_pointer = 0;      // CHARACTER::m_garrison_residence saved pointer
    size_t garrison_pointer_offset = 0;
    uint64_t bodyguard_pointer = 0;     // CHARACTER::m_bodyguard_unit saved pointer
    size_t bodyguard_pointer_offset = 0;
    int32_t army_index = -1;            // resolved index into the faction's armies
    bool has_army = false;
    std::vector<RexTrait> traits;
    size_t trait_count_offset = 0;      // CHARACTER_RECORD num_traits card32
    std::vector<RexAncillary> ancillaries;
    size_t ancillary_count_offset = 0;  // CHARACTER_RECORD num_ancillaries card32
    std::string name_label;             // RESOURCE_ID label keys (not display text)
    std::string surname_label;
    int32_t name_index = -1;            // NAME_DB index words
    int32_t surname_index = -1;
    std::string console_name;           // internal forename + surname
    std::string display_name;           // names.txt text for forename + surname
};

struct RexUnit {
    int32_t id = -1;                    // index in the unit description list (resolved from the saved key)
    std::string name;                   // unit description RESOURCE_ID key (the edit address; the save stores the key)
    std::string display_name;           // resolved from export_descr_unit when a data dir is supplied
    uint64_t saved_pointer = 0;         // at-save-time UNIT address (identity token)
    uint64_t named_general_pointer = 0; // CHARACTER::m_named_general saved pointer (0 when none)
    bool is_bodyguard = false;          // this unit is a character's m_bodyguard_unit
    int32_t count = 0;                  // m_num_soldiers_perm (soldier count written to the record)
    size_t count_offset = 0;            // absolute offset of that field
    int32_t roster_count = 0;           // the separate num_soldiers word == sizeof(SOLDIER_PERSISTENT[])
    size_t roster_count_offset = 0;     // absolute offset of that word
    size_t soldier_array_start = 0;     // first SOLDIER_PERSISTENT record
    size_t soldier_array_end = 0;       // one past the last SOLDIER_PERSISTENT record
    size_t record_start = 0;
    size_t record_end = 0;
    int32_t starting_soldiers = 0;
    int32_t experience = 0;
    int32_t officer_count = 0;          // MAX_UNIT_OFFICERS slot word read from the record
};

struct RexArmy {
    uint32_t index = 0;
    size_t block_start = 0;             // absolute offset of the army pointer word
    size_t block_end = 0;
    uint64_t saved_pointer = 0;
    uint64_t faction_pointer = 0;
    uint64_t general_pointer = 0;
    uint64_t garrison_pointer = 0;
    bool is_navy = false;
    bool under_siege = false;
    uint32_t unit_count = 0;
    size_t unit_count_offset = 0;
    size_t units_offset = 0;
    size_t units_end = 0;               // end of the last UNIT record (== where a new unit goes)
    bool is_general = false;            // general pointer resolved to a character of the same faction
    int32_t sx = 0;                     // follows the general's saved position
    int32_t sy = 0;
    bool has_position = false;
    std::vector<RexUnit> units;
};

struct RexBuilding {
    int32_t id = -1;                    // building chain index in export_descr_buildings, -1 when unresolved
    int32_t level = 0;
    size_t level_offset = 0;
    std::string name;                   // building description RESOURCE_ID key (always present; edit address)
    std::string type_name;              // derived label (chain name / level name when resolved)
    std::string level_name;             // resolved level name from export_descr_buildings
    int32_t health_percent = 100;       // BUILDING::m_health_percent (0..100)
    int32_t plugin_count = 0;           // saved m_plugin_levels/m_plugin_creators slot count
    uint64_t saved_pointer = 0;         // at-save-time BUILDING address (identity token)
    size_t record_offset = 0;           // BUILDING block (marker at this offset)
    size_t record_end = 0;
};

struct RexBuilding;
struct RexSettlement {
    uint32_t index = 0;
    size_t block_start = 0;             // SETTLEMENT record start (integrity marker offset)
    size_t block_end = 0;               // first byte after the trailing SETTLEMENT_SAVE_END sentinel
    size_t mechanics_marker = 0;        // SETTLEMENT_MECHANICS trailing marker
    size_t settlement_marker = 0;       // SETTLEMENT's own post-mechanics marker (== mechanics_marker + 4)
    uint64_t saved_pointer = 0;
    std::string plan_id;                // plan RESOURCE_ID written before the record
    int32_t sx = 0;
    int32_t sy = 0;
    bool display = false;
    bool resolved = false;              // body (owner/level/population/buildings) parsed
    std::string name;                   // settlement UNI_STRING
    size_t name_offset = 0;
    std::string label;                  // region label RESOURCE_ID (not stored in the save)
    int32_t level = 0;
    size_t level_offset = 0;
    std::string type_name;              // derived: village/town/large_town/city/large_city/huge_city
    bool castle = false;                // REX has no castle flag (M2-only concept)
    bool has_walls = false;             // best effort: walls building present
    int32_t owner_faction_type = -1;
    int32_t owner_faction_index = -1;
    uint64_t owner_pointer = 0;
    size_t owner_pointer_offset = 0;
    uint64_t governor_pointer = 0;
    size_t governor_pointer_offset = 0;
    uint64_t port_pointer = 0;
    size_t port_pointer_offset = 0;
    uint64_t garrison_army_pointer = 0;
    size_t garrison_army_pointer_offset = 0;
    int32_t previous_owner_type = -1;
    size_t previous_owner_offset = 0;
    int32_t population = 0;             // SETTLEMENT_MECHANICS m_current.m_population (live value)
    size_t population_offset = 0;
    int32_t previous_population = 0;    // SETTLEMENT_PREVIOUS_TURN snapshot
    size_t previous_population_offset = 0;
    std::vector<RexBuilding> buildings;
    uint32_t buildings_count = 0;
    size_t buildings_count_offset = 0;  // the card32 num_buildings word
    size_t buildings_end = 0;           // end of the last BUILDING record (== where a new one goes)
    size_t head_end = 0;                // end of the fixed record head, start of the queues
    // Construction/recruitment queue state: 0 unknown, 1 proven empty, 2 non-empty
    // (or not provably empty).  Building add/remove only proceeds on proven-empty.
    uint8_t queue_state = 0;
};

struct RexFaction {
    uint32_t index = 0;
    int32_t type = -1;                  // FACTION_TYPE enum
    size_t block_start = 0;             // first byte of the faction record (type word)
    size_t block_end = 0;
    uint64_t self_pointer = 0;
    std::string culture;                // CULTURE_SAVE RESOURCE_ID key
    std::string faction_key;            // descr_sm_factions key resolved from the FACTION_TYPE order
    uint64_t capital_pointer = 0;
    uint64_t leader_pointer = 0;
    uint64_t heir_pointer = 0;
    int32_t owner_kind = 0;             // FACTION_OWNER enum (human/ai/networked)
    bool has_ai = false;
    int32_t ai_type = -1;               // AI_FACTION_TYPE word when has_ai
    int32_t treasury = 0;               // FACTION_ECONOMICS::m_denari
    size_t treasury_offset = 0;
    int32_t denari_per_turn = 0;
    size_t denari_per_turn_offset = 0;
    int32_t previous_turns_denari = 0;
    size_t previous_turns_denari_offset = 0;
    int32_t status = 0;                 // FACTION_STATUS
    size_t status_offset = 0;
    uint32_t units_to_move = 0;
    size_t units_to_move_offset = 0;
    uint32_t settlement_count = 0;
    size_t settlement_count_offset = 0;
    size_t settlement_pointer_array_offset = 0;
    uint32_t settlements_effective = 0;
    std::vector<uint64_t> settlement_pointers;
    uint32_t character_record_count = 0;
    uint32_t character_count = 0;
    uint32_t army_count = 0;
    uint32_t fort_count = 0;
    uint32_t watchtower_count = 0;
    uint32_t port_count = 0;
    uint32_t hostage_count = 0;
    std::vector<RexCharacter> characters;
    std::vector<RexArmy> armies;
};

// Campaign trailer (WORLD >= 33): Script::Persist::writeTrailer in
// src/game/scripting/Persist.cpp.  Bounds are absolute file offsets.
struct RexTrailer {
    bool present = false;
    size_t start = 0;                   // 'CST1' magic offset
    size_t end = 0;                     // one past the final 'CSTe' word (== file end normally)
    size_t declared_body_bytes = 0;
    bool end_magic_ok = false;
    bool ends_at_eof = false;
    uint32_t unit_table = 0;            // five verification tables: UNIT, ARMY, BUILDING, CHARACTER, SETTLEMENT
    uint32_t army_table = 0;
    uint32_t building_table = 0;
    uint32_t character_table = 0;
    uint32_t settlement_table = 0;
    uint32_t character_record_floor = 0;
    size_t script_block_start = 0;      // 'SPR1' magic offset
    uint32_t script_block_version = 0;
    uint32_t script_payload_bytes = 0;
    uint32_t script_flags = 0;
    uint32_t script_rng_bytes = 0;
    uint32_t script_vm_count = 0;
    uint32_t script_file_count = 0;
    bool script_end_magic_ok = false;
    // Optional religion-unrest runtime overrides block ('RUCF' v1), appended
    // after the script end magic inside the trailer body in the current build
    // (src/game/religion_unrest_config.cpp).  Absent from older saves.
    bool rucf_present = false;
    uint32_t rucf_payload_bytes = 0;
    std::vector<std::string> warnings;
};

// WORLD-header campaign state (the fixed part of the WORLD stream).
struct RexWorldState {
    bool supported = false;
    std::string unsupported_reason;
    EngineVariant engine = EngineVariant::REX;
    uint32_t world_version = 0;
    uint32_t file_magic = 0;
    // Version registry entries that the walk actually gates on (name -> version),
    // in the order the walk consumes them.  Evidence for the report and tests.
    std::vector<std::pair<std::string, uint32_t>> class_versions;
    size_t world_start = 0;
    size_t world_end = 0;               // == trailer.start when a trailer exists
    int32_t marker_bias = 0;
    size_t marker_scan_count = 0;       // independent self-referential marker census
    size_t marker_checks = 0;           // walker marker validations
    size_t marker_failures = 0;

    // player / hotseat block
    uint32_t num_human_players = 0;
    std::vector<RexPlayerData> players;
    std::vector<uint32_t> human_faction_mask;   // multi-word FACTION_MASK words
    uint32_t turn_faction_index = 0;
    uint64_t turn_faction_pointer = 0;
    std::vector<uint32_t> playable_faction_mask;
    std::vector<uint32_t> present_faction_mask;
    std::vector<uint32_t> campaign_difficulties;
    std::vector<uint32_t> battle_difficulties;
    uint32_t strat_tick_count = 0;
    std::string file_name;

    // parameters block (fixed width, edit targets)
    bool fog_of_war = false;
    uint32_t turn_number = 0;
    size_t turn_number_offset = 0;
    int32_t year = 0;                   // STRATEGY_DATE::year of m_current_date
    size_t year_offset = 0;
    int32_t season = 0;                 // raw season wire code (WINTER 0, SPRING 1, SUMMER 2, AUTUMN 3)
    size_t season_offset = 0;
    int32_t turn_in_year = 0;
    size_t turn_in_year_offset = 0;
    uint32_t turns_per_year = 2;
    size_t turns_per_year_offset = 0;
    std::vector<uint32_t> season_sequence;
    // WORLD_MAP_PARAMETERS v4: land_bridges on/off (1 byte after the campaign
    // unistring; older saves played without land bridges).
    uint32_t map_params_version = 0;
    bool land_bridges = false;
    size_t land_bridges_offset = 0;
    // WORLD v37+: observer's held turn start.
    bool turn_start_pending = false;
    bool turn_start_pending_first = false;
    size_t turn_start_pending_offset = 0;
    // WORLD v38+: log of settlements taken (records are walked, not interpreted).
    uint32_t settlements_taken_count = 0;
    size_t settlements_taken_offset = 0;
    uint64_t rand_state = 0;
    size_t rand_state_offset = 0;
    bool marian_reforms = false;
    bool marian_reforms_disabled = false;
    bool rebelling_characters = false;
    bool gladiator_uprising_disabled = false;
    bool night_battles_enabled = false;
    float brigand_spawn_rate = 0.0f;
    float pirate_spawn_rate = 0.0f;
    uint32_t free_upkeep_forts = 0;
    uint32_t free_upkeep_forts_permanent = 0;
    float unit_upkeep_multiplier = 1.0f;
    float unit_cost_multiplier = 1.0f;
    float building_cost_multiplier = 1.0f;
    bool romano_british_have_emerged = false;
    bool show_date_as_turns_remaining = false;
    bool first_time_call = false;
    size_t first_time_call_offset = 0;

    // world map / campaign map evidence
    uint32_t world_map_streamed_tiles = 0;
    uint32_t world_map_regions = 0;
    size_t world_map_start = 0;
    size_t world_map_end = 0;
    size_t campaign_map_start = 0;
    size_t campaign_map_end = 0;

    // managers block
    uint32_t manager_event_count = 0;
    uint32_t manager_resource_count = 0;
    uint32_t manager_landmark_count = 0;
    uint32_t manager_road_count = 0;
    // ROAD_MANAGER v3: the planned road links saved after the ROAD records.
    uint32_t road_plan_links = 0;
    size_t road_plan_start = 0;
    size_t road_plan_end = 0;
    uint32_t manager_diplomacy_factions = 0;
    size_t managers_start = 0;
    size_t managers_end = 0;

    // settlements managers
    uint32_t settlement_count = 0;
    size_t settlements_start = 0;
    size_t settlements_end = 0;
    uint32_t port_count = 0;
    uint32_t fort_count = 0;
    uint32_t watchtower_count = 0;
    uint32_t mercenary_pool_count = 0;

    // factions
    uint32_t faction_slots = 0;         // m_num_factions word
    size_t factions_block_start = 0;    // position of the num_factions word
    size_t factions_block_end = 0;      // marker that closes the faction block
    uint32_t fog_table_count = 0;
    std::vector<RexFaction> factions;
    std::vector<RexSettlement> settlements;

    // post-faction sections (fixed order, mostly opaque in v1 of this parser)
    uint32_t log_event_count = 0;
    uint32_t famous_battle_site_count = 0;
    size_t battle_sites_start = 0;
    size_t battle_sites_end = 0;
    uint32_t world_leaders[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    size_t world_leaders_offset = 0;
    size_t image_paths_start = 0;
    size_t image_paths_end = 0;
    uint32_t advisor_verbosity = 0;
    size_t advisor_verbosity_offset = 0;
    size_t win_condition_state_start = 0;
    size_t win_condition_state_end = 0;
    size_t name_allocations_start = 0;
    size_t name_allocations_end = 0;
    size_t assistance_start = 0;
    size_t assistance_end = 0;
    uint32_t faction_group_count = 0;
    int32_t slave_faction_type = -1;
    size_t slave_faction_type_offset = 0;
    uint32_t harvest_count = 0;
    size_t legion_db_start = 0;
    size_t legion_db_end = 0;
    size_t religion_start = 0;
    size_t religion_end = 0;
    size_t script_start = 0;
    size_t script_end = 0;

    // Flattened non-military characters (WEB_API v2 `agents`).
    struct Agent {
        int32_t faction = -1;
        int32_t character = -1;
        std::string kind;
        std::string name_label;
        int32_t sx = 0;
        int32_t sy = 0;
        int32_t unique_id = 0;
    };
    // Consistency checks over the parsed state (WEB_API v2 `checks`).
    struct Check {
        std::string code;
        std::string severity;  // "error" / "warning"
        std::string message;
        int32_t faction = -1;
        int32_t character = -1;
        int32_t army = -1;
        int32_t settlement = -1;
    };
    std::vector<Agent> agents;
    std::vector<Check> checks;

    // Data-file name resolution (shared datafiles::Tables; additive).
    struct DataFiling {
        bool traits = false;
        bool ancillaries = false;
        bool buildings = false;
        bool units = false;
        bool factions = false;
        bool names = false;
        bool guilds = false;
        bool campaign_db = false;
        bool map_regions = false;
    };
    DataFiling data_files;
    std::vector<std::string> data_dirs;    // ordered overlay directories that were requested
    std::vector<std::string> data_paths;   // data-file paths that were actually read

    // structural evidence
    RexTrailer trailer;
    std::vector<RexMarkerCheck> markers;
    std::vector<RexSectionRange> sections;
    std::vector<RexOpaqueBlock> opaque_blocks;
    std::vector<std::string> warnings;

    // convenience
    bool has_turn_number() const { return turn_number_offset != 0; }
    const RexSectionRange* find_section(const std::string& name) const {
        for (const RexSectionRange& section : sections) {
            if (section.name == name) return &section;
        }
        return nullptr;
    }
};

// ---- fixed-width edit path ------------------------------------------------
// REX has no world checksum (unlike M2): integrity is the legacy per-section
// markers plus the verification tables, and neither depends on the *values* of
// fixed-width fields.  Patching a value in place therefore never rebases a
// marker; the positions recorded by the walker are the byte offsets to write.
// Only fixed-width fields are handled here; structural edits (adding/removing
// traits, ancillaries, buildings, units, settlement ownership list splices)
// need marker rebasing and are a follow-up task.

struct RexFactionEdit {
    uint32_t index = 0;      // position in RexWorldState::factions
    bool set_gold = false;
    int32_t gold = 0;
    bool set_status = false;
    int32_t status = 0;
};

struct RexTraitPointsEdit {
    int32_t id = -1;         // export_descr_character_traits file order
    int32_t points = 0;
};

struct RexCharacterEdit {
    uint32_t faction = 0;
    uint32_t character = 0;
    bool set_age = false;
    int32_t age = 0;
    bool set_position = false;
    int32_t sx = 0;
    int32_t sy = 0;
    std::vector<RexTraitPointsEdit> traits;
};

struct RexUnitCountEdit {
    uint32_t faction = 0;
    uint32_t army = 0;
    uint32_t unit = 0;
    int32_t count = 0;
};

struct RexEdit {
    bool set_turn = false;
    uint32_t turn = 0;
    bool set_year = false;
    int32_t year = 0;
    bool set_season = false;
    int32_t season = 0;
    std::vector<RexFactionEdit> factions;
    std::vector<RexCharacterEdit> characters;
    std::vector<RexUnitCountEdit> units;
};

// Applies the fixed-width edits in place on a copy and returns the new save
// bytes.  Throws ParseError on an unsupported state, an out-of-range index or a
// request the read path cannot address; never partially writes a file.
std::vector<uint8_t> apply_rex_edits(const std::vector<uint8_t>& data,
                                     const RexWorldState& state, const RexEdit& edit);

// Parses the REX WORLD payload of `data` using the already-parsed container
// header.  Read-only; never throws out of the call (desyncs are reported in the
// returned state with supported == false and the failing marker offset).
RexWorldState read_rex_world(const std::vector<uint8_t>& data, const SaveHeader& header);

// Same walk, then resolves trait/ancillary/unit/building display names and the
// faction key from the shared data-file tables (export_descr_* +
// descr_sm_factions) found through the DataOptions overlay (mod data dir first,
// base data dir last).  Missing files leave the tables empty: numeric ids are
// still reported and the data_files flags stay false.  Additive overload - the
// two-argument call above keeps working unchanged.
RexWorldState read_rex_world(const std::vector<uint8_t>& data, const SaveHeader& header,
                             const DataOptions& options);

// Resolves data-file names on an already-parsed state (used by callers that
// parse first and attach a data directory later, e.g. a per-request --data-dir).
// Never throws; tables that cannot be read simply leave names empty.
void resolve_rex_names(RexWorldState& state, const DataOptions& options);

// Campaign-object JSON matching WEB_API.md's report shape, plus the REX
// evidence blocks (trailer/sections/markers/opaque_blocks).  `include_layout`
// adds sections[]/markers[] like campaign_json does for M2.
std::string rex_report_json(const RexWorldState& state, bool include_layout);

}  // namespace savedit
