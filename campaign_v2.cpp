// v2 campaign layer: optional resolution of the game's data tables and the
// consistency checks that the report exposes.
//
// The save only stores numeric description indexes (traits, ancillaries) or
// description names (buildings, units). The engine derives those indexes from
// the definition order of the text files in the game's data/ directory, so the
// data directories are all that is needed to turn the numbers into names - and
// to turn a requested trait level into the trait *points* the save stores.
//
// The file parsing itself lives in the shared data_files layer (also used by the
// REX parser); this file adapts its ordered tables into CampaignState and
// resolves the save's ids against them.  An ordered overlay list (mod data first,
// base install data last) is honoured, first directory wins per file.
//
// Everything here is strictly optional: a missing/unreadable/renamed data file
// must degrade to numeric ids and never fail the campaign parse.
#include "campaign.hpp"

#include "data_files.hpp"

#include <cstdlib>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace savedit {
namespace {

// CHARACTER_TYPE classification mirror of world_m2.cpp (military kinds belong to
// an army; everything else is an agent).
bool is_military_kind(const std::string& kind) {
    return kind == "general" || kind == "captain" || kind == "admiral";
}

// Adapts the shared ordered tables into the campaign-state representation used
// by the JSON report and the edit layer.  The engine prepends a synthetic level 0
// with threshold 0 to every trait; the shared table stores only the file
// thresholds for levels 1..N, so a 0 is prepended here.
void adopt_tables(const datafiles::Tables& shared, DataTables& tables) {
    tables = DataTables();
    tables.files.traits = shared.traits_ok;
    tables.files.ancillaries = shared.ancillaries_ok;
    tables.files.buildings = shared.buildings_ok;
    tables.files.units = shared.units_ok;
    tables.files.names = shared.names_ok;
    tables.files.guilds = shared.guilds_ok;
    tables.files.campaign_db = shared.campaign_db_ok;
    tables.files.map_regions = shared.map_regions_ok;
    for (const datafiles::TraitDef& trait : shared.traits) {
        tables.traits.push_back(trait.name);
        std::vector<int32_t> thresholds;
        thresholds.reserve(trait.thresholds.size() + 1);
        thresholds.push_back(0);  // synthetic base level of CHARACTER_TRAIT_DESCRIPTION
        for (int threshold : trait.thresholds) thresholds.push_back(int32_t(threshold));
        tables.trait_thresholds.push_back(std::move(thresholds));
        tables.trait_anti_traits.push_back(trait.anti_traits);
    }
    for (const datafiles::AncillaryDef& ancillary : shared.ancillaries) {
        tables.ancillaries.push_back(ancillary.name);
        tables.ancillary_unique.push_back(ancillary.unique);
    }
    for (const datafiles::UnitDef& unit : shared.units) {
        tables.units.push_back(unit.name);
    }
    for (const datafiles::BuildingDef& building : shared.buildings) {
        tables.buildings.push_back(building.name);
        tables.building_levels.push_back(building.levels);
        tables.building_plugins.push_back(building.plugins > 0 ? uint32_t(building.plugins) : 0u);
    }
    tables.factions = shared.faction_keys;
    tables.guilds = shared.guilds;
    tables.display_names = shared.display_names;
    tables.campaign_db = shared.campaign_db;
    tables.map = shared.map;
    tables.loaded = tables.files.traits || tables.files.ancillaries || tables.files.buildings ||
                    tables.files.units || tables.files.names || tables.files.guilds ||
                    tables.files.campaign_db || tables.files.map_regions || !tables.factions.empty();
}

// Resolves the ids stored in the save against the shared ordered tables.
void resolve_names_and_levels(CampaignState& state, const datafiles::Tables& shared) {
    for (FactionState& faction : state.factions) {
        for (CharacterState& character : faction.characters) {
            for (TraitState& trait : character.traits) {
                trait.name = shared.trait_name(trait.id);
                const int level = shared.trait_level_from_points(trait.id, trait.points);
                if (level >= 0) trait.level = int32_t(level);
            }
            for (AncillaryState& ancillary : character.ancillaries) {
                ancillary.name = shared.ancillary_name(ancillary.id);
            }
        }
        for (ArmyState& army : faction.armies) {
            for (UnitState& unit : army.unit_details) {
                if (shared.units_ok) unit.id = shared.unit_index(unit.name);
            }
        }
    }
    for (SettlementState& settlement : state.settlements) {
        for (BuildingState& building : settlement.buildings) {
            if (shared.buildings_ok) building.id = shared.building_index(building.name);
        }
    }
}


// ---- diagnostic checks (P2-09 starter: the checks whose data is available) --
std::string diagnostic_settlement_level(int level) {
    switch (level) {
        case 0: return "village";
        case 1: return "town";
        case 2: return "large_town";
        case 3: return "city";
        case 4: return "large_city";
        default: return "level " + std::to_string(level);
    }
}

std::string diagnostic_faction_key(const CampaignState& state, const FactionState& faction) {
    if (faction.type >= 0 && size_t(faction.type) < state.data_tables.factions.size()) {
        return state.data_tables.factions[size_t(faction.type)];
    }
    return faction.name;
}

// ---- consistency checks ---------------------------------------------------
int32_t settlement_at_tile(const CampaignState& state, int32_t x, int32_t y) {
    for (const SettlementState& settlement : state.settlements) {
        if (settlement.has_tile && settlement.tile_x == x && settlement.tile_y == y) {
            return int32_t(settlement.index);
        }
    }
    return -1;
}

void fill_checks(const std::vector<uint8_t>& data, CampaignState& state) {
    state.checks.clear();
    // 1. Residence invariant: an army/general may only stand on a settlement tile
    // its own faction owns. A garrison army's tile is its settlement, so a
    // foreign army garrisoned in a settlement is exactly this violation.
    for (const FactionState& faction : state.factions) {
        for (const ArmyState& army : faction.armies) {
            if (!army.has_tile) continue;
            const int32_t settlement_index = settlement_at_tile(state, army.tile_x, army.tile_y);
            if (settlement_index < 0) continue;
            const SettlementState& settlement = state.settlements[size_t(settlement_index)];
            if (settlement.owner_faction_index == int32_t(faction.index)) continue;
            CheckResult check;
            check.code = "army_on_foreign_settlement";
            check.severity = "error";
            check.message = "army " + std::to_string(army.index) + " of faction " + std::to_string(faction.index) +
                            " stands on settlement '" + settlement.name + "' (index " +
                            std::to_string(settlement_index) + ") owned by faction " +
                            std::to_string(settlement.owner_faction_index);
            check.faction = int32_t(faction.index);
            check.army = int32_t(army.index);
            check.settlement = settlement_index;
            state.checks.push_back(std::move(check));
        }
    }
    // 2. Military character on a settlement tile with no army and no garrison
    // link. A garrisoned character stores its residence pointer; only a
    // character with neither an army nor a residence is genuinely unlinked.
    // Current M2EX saves also persist a "captain" character for each
    // general-less field army; it stores no army pointer, so treat a captain
    // standing on the tile of a same-faction army whose general is unset as
    // linked rather than reporting it as lost.
    for (const FactionState& faction : state.factions) {
        for (const CharacterState& character : faction.characters) {
            if (!character.has_position || character.has_army || character.in_garrison) continue;
            if (!is_military_kind(character.kind)) continue;
            const int32_t settlement_index = settlement_at_tile(state, character.sx, character.sy);
            if (settlement_index < 0) continue;
            const SettlementState& settlement = state.settlements[size_t(settlement_index)];
            if (settlement.governor_pointer != 0 && settlement.governor_pointer == character.saved_pointer) {
                continue;
            }
            if (character.kind == "captain") {
                bool belongs_to_general_less_army = false;
                for (const ArmyState& army : faction.armies) {
                    if (!army.has_tile) continue;
                    if (army.general_pointer != 0) continue;
                    if (army.tile_x == character.sx && army.tile_y == character.sy) {
                        belongs_to_general_less_army = true;
                        break;
                    }
                }
                if (belongs_to_general_less_army) continue;
            }
            CheckResult check;
            check.code = "character_on_settlement_without_army";
            check.severity = "warning";
            check.message = "character " + std::to_string(character.index) + " of faction " +
                            std::to_string(faction.index) + " (" + character.name + ", " + character.kind +
                            ") stands on settlement '" + settlement.name + "' (owner faction " +
                            std::to_string(settlement.owner_faction_index) + ") without an army or governor link";
            check.faction = int32_t(faction.index);
            check.character = int32_t(character.index);
            check.settlement = settlement_index;
            state.checks.push_back(std::move(check));
        }
    }
    // 3. Settlement owner pointer vs the owner faction's settlement pointer list.
    for (const SettlementState& settlement : state.settlements) {
        if (settlement.owner_faction_index < 0) continue;
        if (size_t(settlement.owner_faction_index) >= state.factions.size()) {
            CheckResult check;
            check.code = "settlement_owner_mismatch";
            check.severity = "error";
            check.message = "settlement '" + settlement.name + "' (index " + std::to_string(settlement.index) +
                            ") has an owner pointer that is not a saved faction";
            check.settlement = int32_t(settlement.index);
            check.faction = settlement.owner_faction_index;
            state.checks.push_back(std::move(check));
            continue;
        }
        const FactionState& owner = state.factions[size_t(settlement.owner_faction_index)];
        bool listed = false;
        for (uint32_t entry = 0; entry < owner.settlement_count && !listed; ++entry) {
            const size_t pos = owner.settlement_pointer_array_offset + size_t(entry) * 8;
            if (pos + 8 > data.size()) break;
            uint64_t pointer = 0;
            for (int byte = 0; byte < 8; ++byte) pointer |= uint64_t(data[pos + size_t(byte)]) << (8 * byte);
            listed = pointer == settlement.self_pointer;
        }
        if (listed) continue;
        CheckResult check;
        check.code = "settlement_owner_mismatch";
        check.severity = "error";
        check.message = "settlement '" + settlement.name + "' (index " + std::to_string(settlement.index) +
                        ") names faction " + std::to_string(settlement.owner_faction_index) +
                        " as its owner, but that faction's settlement pointer list does not contain it";
        check.settlement = int32_t(settlement.index);
        check.faction = settlement.owner_faction_index;
        state.checks.push_back(std::move(check));
    }

    // 4. Walls/level: a town's core_building level must be settlement.level - 1
    // (wooden_pallisade for a town, wooden_wall for a large_town, ...).  The
    // local 6 Nov baseline has 0 mismatches; m2sav's [walls/level] warning.
    if (state.data_files.buildings) {
        int core_id = -1;
        for (size_t i = 0; i < state.data_tables.buildings.size(); ++i) {
            if (state.data_tables.buildings[i] == "core_building") {
                core_id = int(i);
                break;
            }
        }
        if (core_id >= 0) {
            for (const SettlementState& settlement : state.settlements) {
                if (settlement.level < 1) continue;
                int32_t core_level = -1;
                for (const BuildingState& building : settlement.buildings) {
                    if (building.id == core_id) {
                        core_level = building.level;
                        break;
                    }
                }
                if (core_level < 0) continue;
                const int expected = settlement.level - 1;
                if (core_level == expected) continue;
                std::string wall_name = "level " + std::to_string(core_level);
                if (size_t(core_id) < state.data_tables.building_levels.size() &&
                    core_level < int32_t(state.data_tables.building_levels[size_t(core_id)].size())) {
                    wall_name = state.data_tables.building_levels[size_t(core_id)][size_t(core_level)];
                }
                CheckResult check;
                check.code = "walls_vs_level";
                check.severity = "warning";
                check.message = "settlement '" + settlement.name + "' is a " +
                                diagnostic_settlement_level(settlement.level) + " but its walls (" +
                                wall_name + ") go with a " +
                                diagnostic_settlement_level(core_level + 1) + "; it may not be able to upgrade";
                check.faction = settlement.owner_faction_index;
                check.settlement = int32_t(settlement.index);
                state.checks.push_back(std::move(check));
            }
        }
    }

    // 4b. Two buildings of one chain in a settlement (DIAG-02 / m2sav
    // [building chain]).  The local baseline has none; a positive fixture
    // needs a structurally duplicated building list, which the editor's
    // structured add path refuses by design.
    for (const SettlementState& settlement : state.settlements) {
        std::map<int32_t, int> counts;
        for (const BuildingState& building : settlement.buildings) {
            if (building.id >= 0) ++counts[building.id];
        }
        for (const auto& entry : counts) {
            if (entry.second < 2) continue;
            std::string chain = "id " + std::to_string(entry.first);
            if (size_t(entry.first) < state.data_tables.buildings.size()) {
                chain = state.data_tables.buildings[size_t(entry.first)];
            }
            CheckResult check;
            check.code = "building_chain_duplicate";
            check.severity = "warning";
            check.message = "settlement '" + settlement.name + "' has " +
                            std::to_string(entry.second) + " buildings of chain '" + chain + "'";
            check.faction = settlement.owner_faction_index;
            check.settlement = int32_t(settlement.index);
            state.checks.push_back(std::move(check));
        }
    }

    // 5. Ancillary limit: M2EX descr_campaign_db max_number_of_ancillaries,
    // falling back to 8 when the tag is absent/unreadable.  m2sav reports
    // [ancillary limit] errors for living characters over the limit.
    int ancillary_limit = 8;
    bool limit_from_db = false;
    const auto limit_entry = state.data_tables.campaign_db.find("max_number_of_ancillaries");
    if (limit_entry != state.data_tables.campaign_db.end()) {
        char* end = nullptr;
        const long parsed = std::strtol(limit_entry->second.c_str(), &end, 10);
        if (end != limit_entry->second.c_str() && parsed > 0 && parsed < 1000) {
            ancillary_limit = int(parsed);
            limit_from_db = true;
        }
    }
    for (const FactionState& faction : state.factions) {
        for (const CharacterRecordState& record : faction.records) {
            if (record.death_year != 0.0f) continue;
            if (int(record.ancillaries.size()) <= ancillary_limit) continue;
            CheckResult check;
            check.code = "ancillary_limit";
            check.severity = "error";
            check.message = "character " + record.name + " (" + diagnostic_faction_key(state, faction) +
                            ") has " + std::to_string(record.ancillaries.size()) +
                            " ancillaries; the limit is " + std::to_string(ancillary_limit) +
                            (limit_from_db ? " (descr_campaign_db.xml)" : " (M2EX default)");
            check.faction = int32_t(faction.index);
            check.character = record.character_index;
            state.checks.push_back(std::move(check));
        }
    }

    // 6. Unique ancillary held by more than one living character.  Both
    // categories in the plan (unique and one-per-faction title) share this
    // check; the local data marks uniqueness with the `Unique` line.
    if (state.data_tables.ancillary_unique.size() == state.data_tables.ancillaries.size()) {
        for (size_t id = 0; id < state.data_tables.ancillary_unique.size(); ++id) {
            if (!state.data_tables.ancillary_unique[id]) continue;
            std::vector<std::pair<const FactionState*, const CharacterRecordState*>> holders;
            for (const FactionState& faction : state.factions) {
                for (const CharacterRecordState& record : faction.records) {
                    if (record.death_year != 0.0f) continue;
                    for (const AncillaryState& ancillary : record.ancillaries) {
                        if (ancillary.id == int32_t(id)) {
                            holders.emplace_back(&faction, &record);
                            break;
                        }
                    }
                }
            }
            if (holders.size() < 2) continue;
            CheckResult check;
            check.code = "unique_ancillary";
            check.severity = "error";
            check.message = "ancillary '" + state.data_tables.ancillaries[id] +
                            "' is Unique but " + std::to_string(holders.size()) +
                            " living characters hold it:";
            for (size_t h = 0; h < holders.size(); ++h) {
                check.message += (h ? ", " : " ") + holders[h].second->name;
            }
            check.faction = int32_t(holders[0].first->index);
            check.character = holders[0].second->character_index;
            state.checks.push_back(std::move(check));
        }
    }

    // 7. Traits/ancillaries whose ids are outside the loaded mod tables (a save
    // from another mod version).  Only checked when that table loaded.
    for (const FactionState& faction : state.factions) {
        for (const CharacterRecordState& record : faction.records) {
            for (const TraitState& trait : record.traits) {
                if (!state.data_files.traits) continue;
                if (trait.id >= 0 && size_t(trait.id) < state.data_tables.traits.size()) continue;
                CheckResult check;
                check.code = "missing_definition";
                check.severity = "error";
                check.message = "character " + record.name + " (" + diagnostic_faction_key(state, faction) +
                                ") has trait id " + std::to_string(trait.id) +
                                " which is missing from export_descr_character_traits.txt";
                check.faction = int32_t(faction.index);
                check.character = record.character_index;
                state.checks.push_back(std::move(check));
            }
            for (const AncillaryState& ancillary : record.ancillaries) {
                if (!state.data_files.ancillaries) continue;
                if (ancillary.id >= 0 && size_t(ancillary.id) < state.data_tables.ancillaries.size()) continue;
                CheckResult check;
                check.code = "missing_definition";
                check.severity = "error";
                check.message = "character " + record.name + " (" + diagnostic_faction_key(state, faction) +
                                ") has ancillary id " + std::to_string(ancillary.id) +
                                " which is missing from export_descr_ancillaries.txt";
                check.faction = int32_t(faction.index);
                check.character = record.character_index;
                state.checks.push_back(std::move(check));
            }
        }
    }

    // 8. Dead faction leader/heir: the record still pointed to by the faction's
    // leader/heir slot has a non-zero death year.  (M2EX death year 0 == alive.)
    for (const FactionState& faction : state.factions) {
        for (const CharacterRecordState& record : faction.records) {
            if (!record.is_faction_leader && !record.is_faction_heir) continue;
            if (record.death_year == 0.0f) continue;
            CheckResult check;
            check.code = "dead_leader_heir";
            check.severity = "error";
            check.message = "faction " + diagnostic_faction_key(state, faction) + " has dead " +
                            std::string(record.is_faction_leader ? "leader" : "heir") + " " +
                            record.name + " (death year " + std::to_string(int(record.death_year)) + ")";
            check.faction = int32_t(faction.index);
            check.character = record.character_index;
            state.checks.push_back(std::move(check));
        }
    }

    // 9. Shared anti-trait notes: two held traits that both name the same
    // AntiTrait (m2sav's [shared anti-trait] note).  Only on-map/family
    // records with valid trait ids; no save scan yet for legacy NoGoingBackLevel.
    if (state.data_files.traits && state.data_tables.trait_anti_traits.size() == state.data_tables.traits.size()) {
        for (const FactionState& faction : state.factions) {
            for (const CharacterRecordState& record : faction.records) {
                if (record.death_year != 0.0f) continue;
                std::map<std::string, std::vector<std::string>> anti_to_held;
                std::vector<std::string> held_order;
                for (const TraitState& trait : record.traits) {
                    if (trait.id < 0 || size_t(trait.id) >= state.data_tables.traits.size()) continue;
                    const std::string trait_name = state.data_tables.traits[size_t(trait.id)];
                    if (std::find(held_order.begin(), held_order.end(), trait_name) == held_order.end()) {
                        held_order.push_back(trait_name);
                    }
                    for (const std::string& anti : state.data_tables.trait_anti_traits[size_t(trait.id)]) {
                        auto& list = anti_to_held[anti];
                        if (std::find(list.begin(), list.end(), trait_name) == list.end()) list.push_back(trait_name);
                    }
                }
                for (const auto& entry : anti_to_held) {
                    if (entry.second.size() < 2) continue;
                    CheckResult check;
                    check.code = "anti_trait";
                    check.severity = "note";
                    check.message = "character " + record.name + " (" + diagnostic_faction_key(state, faction) +
                                    ") has " + entry.second[0] + " and " + entry.second[1] +
                                    ", whose AntiTraits all name " + entry.first + ": a gain of " +
                                    entry.first + " can wipe out the second trait";
                    check.faction = int32_t(faction.index);
                    check.character = record.character_index;
                    state.checks.push_back(std::move(check));
                }
            }
        }
    }
}

}  // namespace

CampaignState read_campaign_v2(const std::vector<uint8_t>& data, const SaveHeader& header,
                               const DataOptions& options) {
    CampaignState state = read_campaign(data, header);
    if (!state.supported) {
        return state;
    }
    // Ordered overlay: explicit --data-dir lists win, else the single legacy dir.
    const std::vector<std::string> dirs = options.effective_dirs();
    datafiles::Tables shared;
    shared.load(dirs);
    adopt_tables(shared, state.data_tables);
    state.data_tables.data_dir = dirs.empty() ? std::string() : dirs.front();
    state.data_files = state.data_tables.files;
    resolve_names_and_levels(state, shared);
    fill_checks(data, state);
    return state;
}

}  // namespace savedit
