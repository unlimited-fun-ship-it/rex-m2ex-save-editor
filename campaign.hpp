#pragma once

// Campaign-state layer built on top of the raw save wrapper (save_format.*).
//
// The WORLD payload is a sequential serialization of the whole campaign. This
// module walks it just far enough to locate the editable campaign fields and
// records the absolute file offset of every value it understands, so edits are
// fixed-width byte patches plus a world-checksum refresh.
//
// Scope is deliberately conservative: a save whose engine variant, WORLD
// version or marker layout is not understood is reported as unsupported and is
// never written to.

#include "checksum.hpp"
#include "data_files.hpp"
#include "save_format.hpp"
#include "stream.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace savedit {

// ---- v2 report/edit model ------------------------------------------------

struct TraitState {
    int32_t id = -1;
    int32_t level = 0;       // derived from `points` + the trait DB thresholds (v2, -1 when unknown)
    int32_t points = 0;      // raw saved trait points (CHARACTER_TRAIT::m_points)
    std::string name;        // resolved when a data dir is supplied
    size_t record_offset = 0; // absolute file offset of the trait record when known
    int32_t record_size = 0;
};

struct AncillaryState {
    int32_t id = -1;
    std::string name;
    size_t record_offset = 0;
    int32_t record_size = 0;
};

struct BuildingState {
    int32_t id = -1;
    int32_t level = 0;
    std::string name;
    size_t record_offset = 0;  // absolute file offset of the building INTEGRITY_MARKER
    int32_t record_size = 0;
    size_t name_offset = 0;    // absolute file offset of the description RESOURCE_ID (card16 + bytes)
    int32_t name_size = 0;     // whole RESOURCE_ID wire size (2 + payload bytes)
};

struct UnitState {
    int32_t id = -1;
    int32_t count = 0;
    std::string name;
    size_t record_offset = 0;   // absolute file offset of the UNIT INTEGRITY_MARKER
    int32_t record_size = 0;
    size_t id_offset = 0;       // absolute file offset of the description RESOURCE_ID
    int32_t id_size = 0;
    size_t count_offset = 0;    // absolute file offset of m_num_soldiers_perm
    uint64_t named_general_pointer = 0;
    int32_t trailing_size = 0;  // bytes written after the UNIT marker by the subclass (UNIT_SHIP: 4)
};

struct CheckResult {
    std::string code;       // e.g. "army_on_foreign_settlement"
    std::string severity;   // "error" / "warning"
    std::string message;
    int32_t faction = -1;   // optional indices
    int32_t character = -1;
    int32_t army = -1;
    int32_t settlement = -1;
};

struct DataOptions {
    std::string data_dir;                 // single directory (legacy CLI flag)
    std::vector<std::string> data_dirs;   // ordered overlay (mod data first, base data last)

    // The list the parsers should read: an explicit overlay list wins, else the
    // single legacy directory when set.
    std::vector<std::string> effective_dirs() const {
        if (!data_dirs.empty()) return data_dirs;
        if (!data_dir.empty()) return {data_dir};
        return {};
    }
};

struct DataFilesInfo {
    bool traits = false;
    bool ancillaries = false;
    bool buildings = false;
    bool units = false;
    bool names = false;
    bool guilds = false;
    bool campaign_db = false;
    bool map_regions = false;
};

// Ordered name tables parsed from the game's data/ directory. The engine derives
// every saved trait/ancillary/building/unit *index* from the definition order of
// the corresponding export_descr_*.txt file, so the list order here is the id
// space used by the save. Empty when no data dir is supplied (numeric ids only).
struct DataTables {
    std::string data_dir;
    DataFilesInfo files;                                // which required tables resolved
    std::vector<std::string> traits;                    // export_descr_character_traits.txt, file order
    std::vector<std::vector<int32_t>> trait_thresholds; // per trait: level thresholds, level 0 == 0 first
    std::vector<std::vector<std::string>> trait_anti_traits;  // per trait: AntiTraits names
    std::vector<std::string> ancillaries;               // export_descr_ancillaries.txt, file order
    std::vector<bool> ancillary_unique;                 // per ancillary: Unique flag
    std::vector<std::string> buildings;                 // export_descr_buildings.txt, file order
    std::vector<std::vector<std::string>> building_levels;  // per building: level names in order
    std::vector<uint32_t> building_plugins;             // per building: number_of_plugins (block sizing)
    std::vector<std::string> units;                     // export_descr_unit.txt, file order
    std::vector<std::string> factions;                  // descr_sm_factions.txt, file order == FACTION_TYPE
    std::vector<std::string> guilds;                    // export_descr_guilds.txt, engine load order
    std::map<std::string, std::string> display_names;   // text/english/names.txt: internal -> in-game text
    std::map<std::string, std::string> campaign_db;     // descr_campaign_db.xml: tag -> value
    datafiles::MapData map;                             // map_regions.tga + descr_regions.txt
    bool loaded = false;
};

struct CharacterState {
    uint32_t index = 0;
    size_t block_start = 0;
    size_t block_end = 0;
    size_t record_start = 0;
    uint64_t saved_pointer = 0;
    std::string name;         // explicit name label when the save stores one
    std::string surname;
    int32_t age = 0;
    size_t age_offset = 0;    // CHARACTER_RECORD age word
    int32_t sx = 0;           // strategy-map position
    int32_t sy = 0;
    size_t sx_offset = 0;     // CHARACTER block position words
    size_t sy_offset = 0;
    uint32_t character_type = 0;
    std::string kind;                // "general", "spy", "diplomat", ... (v2)
    int32_t army_index = -1;         // index into FactionState::armies, -1 if none (v2)
    std::vector<TraitState> traits;          // v2
    std::vector<AncillaryState> ancillaries; // v2
    size_t trait_count_offset = 0;           // record's num_traits card32 (v2)
    size_t trait_list_offset = 0;            // first trait entry (v2)
    size_t ancillary_count_offset = 0;       // record's num_ancillaries card32 (v2)
    size_t ancillary_list_offset = 0;        // first ancillary entry (v2)
    uint64_t garrison_pointer = 0;           // saved residence pointer (settlement/fort) when garrisoned (v2)
    uint64_t army_pointer = 0;               // saved ARMY pointer this character belongs to (v2)
    bool in_garrison = false;                // v2
    bool has_position = false;
    bool has_army = false;           // this character is the general of an army
    bool is_faction_leader = false;  // faction leader/heir pointers matched this record
    bool is_faction_heir = false;
    float death_year = 0.0f;         // 0 == alive
};

// One family-tree record (CHARACTER_RECORD) as walked for a faction.  Names
// are the saved internal labels; on-map records link to a CharacterState.
struct CharacterRecordState {
    uint32_t index = 0;
    uint64_t saved_pointer = 0;
    uint64_t character_pointer = 0;
    std::string name;
    std::string surname;
    int32_t age = 0;
    bool on_map = false;
    int32_t character_index = -1;
    bool is_faction_leader = false;
    bool is_faction_heir = false;
    float death_year = 0.0f;         // 0 == alive; non-zero == death year
    size_t death_year_offset = 0;    // absolute file offset of death_year
    std::vector<TraitState> traits;
    std::vector<AncillaryState> ancillaries;
};

struct ArmyState {
    uint32_t index = 0;
    size_t block_start = 0;
    size_t block_end = 0;
    uint64_t saved_pointer = 0;
    uint32_t unit_count = 0;
    size_t unit_count_offset = 0;    // absolute file offset of the num-units card32
    size_t units_offset = 0;         // absolute file offset of the first UNIT record
    uint64_t general_pointer = 0;
    uint64_t garrison_residence_pointer = 0;
    bool is_general = false;         // v2: the general pointer resolved to one of its faction's characters
    bool is_navy = false;
    bool under_siege = false;
    int32_t sx = 0;                  // v2: army map position (follows its general)
    int32_t sy = 0;
    bool has_tile = false;
    int32_t tile_x = 0;
    int32_t tile_y = 0;
    std::vector<UnitState> unit_details;  // v2
};

struct FactionState {
    uint32_t index = 0;              // order inside the save's faction array
    int32_t type = -1;               // FACTION_TYPE enum
    uint64_t self_pointer = 0;       // saved at-save-time address (identity token)
    std::string name;                // resolved from the game's data if available
    std::string culture;
    std::string religion;
    std::string ai_label;
    std::string subclass;            // "papal" / "slave" for the FACTION subclasses
    size_t block_start = 0;
    size_t block_end = 0;
    size_t base_end = 0;
    size_t settlement_count_offset = 0;          // card32 num_settlements
    size_t settlement_pointer_array_offset = 0;  // start of m_settlements[] saved pointers
    uint64_t capital_pointer = 0;
    size_t capital_pointer_offset = 0;
    uint64_t leader_pointer = 0;
    uint64_t heir_pointer = 0;
    int32_t treasury = 0;
    size_t treasury_offset = 0;
    int32_t previous_turns_denari = 0;
    size_t previous_turns_denari_offset = 0;
    int32_t status = 0;              // FACTION_STATUS
    size_t status_offset = 0;
    uint32_t character_record_count = 0;  // family-tree records walked for this faction
    std::vector<CharacterRecordState> records;
    std::vector<CharacterState> characters;
    std::vector<ArmyState> armies;
    uint32_t settlement_count = 0;             // count word in the save (may include nulled entries)
    uint32_t settlements_effective = 0;        // non-null entries in the pointer array
};

struct SettlementState {
    uint32_t index = 0;
    size_t block_start = 0;          // settlement INTEGRITY_MARKER position
    size_t block_end = 0;            // marker position + range
    size_t header_start = 0;         // 9-byte SETTLEMENT_HEADER before the marker
    std::string name;                // display name resolved from the block tail
    std::string label;               // region label RESOURCE_ID
    int32_t level = 0;
    int32_t creator_faction_type = -1;
    bool castle = false;
    uint64_t self_pointer = 0;       // saved SETTLEMENT*, at marker_start + 8
    bool has_tile = false;           // settlement map tile resolved
    int32_t tile_x = 0;
    int32_t tile_y = 0;
    // v1-compatible tile: derived from the saved world-position words exactly as
    // the original parser did. campaign_json (v1) reports this pair so its output
    // stays byte-identical; the v2 report uses the authoritative SMO tile above.
    bool legacy_has_tile = false;
    int32_t legacy_tile_x = 0;
    int32_t legacy_tile_y = 0;
    uint64_t owner_pointer = 0;      // saved FACTION* of the owning faction
    int32_t owner_faction_index = -1; // resolved against FactionState::self_pointer
    int32_t owner_faction_type = -1;  // FACTION_TYPE of the owner (for reports)
    int32_t previous_owner_type = -1;
    size_t owner_pointer_offset = 0;
    size_t previous_owner_offset = 0;
    uint64_t governor_pointer = 0;
    size_t governor_pointer_offset = 0;
    uint64_t port_pointer = 0;
    size_t port_pointer_offset = 0;
    bool body_resolved = false;      // ownership fields located and validated
    // ---- v2 additions ----
    int32_t population = 0;
    size_t population_offset = 0;
    std::string type_name;           // derived label: village/town/city/castle/...
    bool has_walls = false;
    int32_t fortification_level = -1;  // SETTLEMENT_FORTIFICATION_LEVEL, -1 when not derived
    std::vector<BuildingState> buildings;
    uint32_t buildings_count = 0;
    size_t buildings_offset = 0;       // absolute file offset of the buildings count card32
    size_t level_offset = 0;           // body m_level (int32)
    size_t castle_offset = 0;          // body m_castle (1 byte bool)
    size_t header_level_offset = 0;    // SETTLEMENT_HEADER level (int32)
    size_t header_castle_offset = 0;   // SETTLEMENT_HEADER castle (1 byte bool)
    uint64_t garrison_army_pointer = 0; // army garrisoned in this settlement (from GARRISON_RESIDENCE)
    uint32_t construction_queue_count = 0;
    uint32_t recruitment_queue_count = 0;
    uint32_t building_damage_count = 0;
};

struct CampaignState {
    bool supported = false;               // true when the world payload was fully walked
    bool edition_known = false;           // exact class-version set is registered
    std::string unsupported_reason;
    EngineVariant engine = EngineVariant::UNKNOWN;
    uint32_t world_version = 0;
    size_t world_start = 0;
    size_t world_end = 0;
    int32_t marker_bias = 0;
    // Independent integrity-marker census over the whole payload. Editing an
    // ownership transfer inserts bytes, so every marker after the insertion
    // must be rebased; the count staying stable is the cheap global self-check.
    size_t marker_scan_count = 0;
    uint32_t turn_number = 0;
    size_t turn_number_offset = 0;
    float year = 0.0f;
    size_t year_offset = 0;
    int32_t season = 0;
    size_t season_offset = 0;
    std::vector<uint32_t> season_sequence;  // visual season per turn (wire codes)
    std::vector<std::string> seasons;       // human readable, for reports
    uint32_t rand1 = 0;
    uint32_t rand2 = 0;
    uint32_t rand3 = 0;
    size_t rand1_offset = 0;
    size_t rand2_offset = 0;
    size_t rand3_offset = 0;
    size_t data_checksum_offset = 0;
    uint32_t data_checksum_stored = 0;
    bool data_checksum_simple = false;  // stored == rand1 + rand2 + turn (validate-data pref off)
    // Save preference flags parsed from the M2EX hotseat/prefs block. These are
    // informational basics; full data-hash comparison is Phase 2 (READ-11).
    bool prefs_known = false;
    bool validated_savegame = false;
    bool validated_data = false;
    bool validate_data = false;
    bool allow_validation_failures = false;
    bool save_prefs = false;
    uint32_t turns_per_year = 2;
    int32_t turn_in_year = 0;
    size_t turns_per_year_offset = 0;     // absolute file offset of the CALENDER turns-per-year card32
    size_t season_sequence_offset = 0;    // absolute file offset of the first season-sequence entry
    uint32_t saved_num_factions = 0;      // engine's num_factions() at save time (spy-data array length)
    uint32_t soldier_persistent_version = 0;  // SOLDIER_PERSISTENT wire version (unit count edits)
    uint16_t enum_width = 4;              // save-wide enum serialization width (from the header)
    uint32_t factions_block_start = 0;
    uint32_t factions_block_end = 0;
    uint32_t faction_slots = 0;  // stored m_num_factions
    WorldChecksumInfo checksum;
    uint32_t checksum_computed = 0;   // recomputed over the parsed payload
    bool checksum_verified = false;   // computed == stored (parser self-check)
    std::vector<FactionState> factions;
    std::vector<SettlementState> settlements;
    std::vector<Section> sections;
    std::vector<Marker> markers;
    std::vector<std::string> warnings;
    // ---- v2 additions ----
    std::vector<CheckResult> checks;   // consistency checks over the parsed state
    DataFilesInfo data_files;
    DataTables data_tables;            // filled by read_campaign_v2 when a data dir resolves
};

// Full parse of the world payload into editable campaign state. Never writes.
// On unsupported input, returns a state with supported == false and a reason.
CampaignState read_campaign(const std::vector<uint8_t>& data, const SaveHeader& header);

// Human/machine readable report of a CampaignState.
std::string campaign_json(const CampaignState& state, bool include_layout);

// One character edit: age (stored in the CHARACTER_RECORD) and/or strategy-map
// position (stored at the head of the CHARACTER block). The army follows its
// general's position, so a position edit moves the army too.
struct CharacterEdit {
    uint32_t faction_index = 0;
    uint32_t character_index = 0;
    bool set_age = false;
    int32_t age = 0;
    bool set_position = false;
    int32_t sx = 0;
    int32_t sy = 0;
};

// ---- v2 edit request ------------------------------------------------------

struct TraitEdit {
    int32_t id = -1;
    int32_t level = 0;
    int32_t points = 0;   // raw saved points; takes precedence over `level` when > 0
    bool remove = false;
};

struct AncillaryEdit {
    int32_t id = -1;
    bool remove = false;
};

struct BuildingEdit {
    int32_t id = -1;
    int32_t level = 0;
    bool remove = false;
};

struct UnitEdit {
    int32_t id = -1;
    int32_t count = 0;
    bool remove = false;
};

struct CharacterEditV2 {
    uint32_t faction_index = 0;
    uint32_t character_index = 0;
    bool set_age = false;
    int32_t age = 0;
    bool set_position = false;
    int32_t sx = 0;
    int32_t sy = 0;
    std::vector<TraitEdit> traits;
    std::vector<AncillaryEdit> ancillaries;
};

struct SettlementEditV2 {
    uint32_t index = 0;
    bool set_owner = false;
    int32_t owner = -1;
    bool set_population = false;
    int32_t population = 0;
    bool set_level = false;
    int32_t level = 0;
    bool set_castle = false;
    bool castle = false;
    std::vector<BuildingEdit> buildings;
};

struct FactionEditV2 {
    uint32_t index = 0;
    bool set_gold = false;
    int32_t gold = 0;
    bool set_status = false;
    int32_t status = 0;
};

struct ArmyEditV2 {
    uint32_t faction_index = 0;
    uint32_t army_index = 0;
    std::vector<UnitEdit> units;
};

struct CampaignEditV2 {
    bool set_turn = false;
    uint32_t turn = 0;
    bool set_year = false;
    float year_value = 0.0f;
    bool set_season = false;
    int32_t season_value = 0;
    bool set_turns_per_year = false;
    int32_t turns_per_year = 0;
    std::vector<FactionEditV2> factions;
    std::vector<SettlementEditV2> settlements;
    std::vector<CharacterEditV2> characters;
    std::vector<ArmyEditV2> armies;
    // v2 -> v3 conversion is handled by the existing SaveHeader conversion path.
};

// Campaign edit request: only the fields listed as set are changed.
struct CampaignEdit {
    // Character edits
    // Faction edits, keyed by an entry in FactionState::index (NOT faction type).
    std::vector<std::pair<uint32_t, int32_t>> faction_treasury;     // (faction index, new gold)
    std::vector<std::pair<uint32_t, int32_t>> faction_status;      // (faction index, new status)
    // Settlement edits: (settlement index, new owner faction index)
    std::vector<std::pair<uint32_t, int32_t>> settlement_owner;
    bool set_turn = false;
    uint32_t turn = 0;
    bool set_year = false;   // NOTE: year is a float in the world calendar
    float year_value = 0.0f;
    bool set_season = false;
    int32_t season_value = 0;
    std::vector<CharacterEdit> character_edits;
};

// Applies fixed-width patches in place, then refreshes the world checksum.
// Throws ParseError on unsupported/invalid requests.
std::vector<uint8_t> apply_campaign_edits(const std::vector<uint8_t>& data, const CampaignState& state,
                                          const CampaignEdit& edit);

// True when the save can be written by apply_campaign_edits.
bool campaign_is_editable(const CampaignState& state);

// ---- v2 API ---------------------------------------------------------------

// Parses a campaign and optionally resolves data-file names from options.data_dir.
CampaignState read_campaign_v2(const std::vector<uint8_t>& data, const SaveHeader& header,
                               const DataOptions& options);

// JSON report including the v2 additions (checks, agents, details). The v1
// campaign_json remains unchanged for existing callers.
std::string campaign_json_v2(const CampaignState& state, bool include_layout);

// Applies a v2 edit request in place. Throws ParseError on invalid requests.
std::vector<uint8_t> apply_campaign_edits_v2(const std::vector<uint8_t>& data, const CampaignState& state,
                                             const CampaignEditV2& edit);

}  // namespace savedit
