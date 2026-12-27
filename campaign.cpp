#include "campaign.hpp"

#include "editions.hpp"
#include "world_m2.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace savedit {
namespace {

std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned char>(c));
                out += buffer;
            }
            else {
                out += c;
            }
            break;
        }
    }
    out += "\"";
    return out;
}

void write_u32_at(std::vector<uint8_t>& data, size_t pos, uint32_t value) {
    if (pos + 4 > data.size()) throw ParseError("campaign edit past end of save");
    data[pos] = uint8_t(value & 0xFF);
    data[pos + 1] = uint8_t((value >> 8) & 0xFF);
    data[pos + 2] = uint8_t((value >> 16) & 0xFF);
    data[pos + 3] = uint8_t((value >> 24) & 0xFF);
}

}  // namespace

namespace {
size_t count_world_markers(const std::vector<uint8_t>& data, const SaveHeader& header) {
    if (header.world_end <= header.world_start || header.world_end > data.size()) return 0;
    size_t count = 0;
    for (size_t pos = header.world_start; pos + 8 <= header.world_end; ++pos) {
        uint32_t start_bits = 0;
        std::memcpy(&start_bits, &data[pos], 4);
        const int32_t start = int32_t(start_bits);
        if (int64_t(start) + int64_t(header.marker_bias) != int64_t(pos)) continue;
        uint32_t range_bits = 0;
        std::memcpy(&range_bits, &data[pos + 4], 4);
        const int32_t range = int32_t(range_bits);
        if (range < 8) continue;
        if (uint64_t(pos) + uint64_t(range) > header.world_end) continue;
        ++count;
    }
    return count;
}
}  // namespace

CampaignState read_campaign(const std::vector<uint8_t>& data, const SaveHeader& header) {
    (void)data;
    CampaignState state;
    state.engine = header.engine;
    state.world_version = header.world_version;
    state.edition_known = detect_edition(header).known;
    if (header.marker_style != MarkerStyle::RANGED) {
        state.unsupported_reason = "world payload does not use ranged integrity markers; the offline campaign parser currently supports only M2EX saves";
        return state;
    }
    if (!header.is_m2()) {
        state.unsupported_reason = "unrecognised engine variant (expected M2EX)";
        return state;
    }
    if (header.world_end == 0) {
        state.unsupported_reason = "world payload end could not be determined";
        return state;
    }
    state.world_start = header.world_start;
    state.world_end = header.world_end;
    state.marker_bias = header.marker_bias;
    try {
        SaveStream stream(data, header.world_start, header.marker_bias);
        if (!walk_world_m2(stream, header, state)) {
            if (state.unsupported_reason.empty()) {
                state.unsupported_reason = "M2EX world payload parser: WORLD version " +
                                           std::to_string(header.world_version) + " is not implemented yet";
            }
            return state;
        }
        state.sections = stream.sections();
        state.markers = stream.markers();
        state.marker_scan_count = count_world_markers(data, header);
        for (SettlementState& settlement : state.settlements) {
            if (settlement.owner_faction_index >= 0 &&
                size_t(settlement.owner_faction_index) < state.factions.size()) {
                settlement.owner_faction_type = state.factions[size_t(settlement.owner_faction_index)].type;
            }
        }
        state.checksum_computed = compute_world_checksum(data, state.checksum);
        state.checksum_verified =
            state.checksum.present && state.checksum_computed == state.checksum.stored;
        state.supported = true;
    }
    catch (const ParseError& error) {
        state.unsupported_reason = std::string("world payload desync: ") + error.what();
        state.warnings.push_back(state.unsupported_reason);
        state.supported = false;
    }
    return state;
}

bool campaign_is_editable(const CampaignState& state) {
    // M2EX WORLD 13 has the full verified edit set; WORLD 14/15 have the
    // fixed-width subset only (enforced in apply_campaign_edits*). Current
    // layouts require a registered class-version set; an old WORLD 13 save with
    // an unregistered hybrid table (e.g. the historic Autosave_002_001 V3
    // fixture, where only RESOURCE_MANAGER/SETTLEMENT_MECHANICS_STATS changed)
    // keeps the pre-Phase-1 edit compatibility. REX has its own edit path and
    // version gate.
    return state.supported && state.engine == EngineVariant::M2EX &&
           (state.world_version == 13 || state.edition_known) &&
           state.world_version <= 15;
}

std::string campaign_json_impl(const CampaignState& state, bool include_layout, bool v2) {
    std::ostringstream out;
    out << "{";
    if (v2) out << "\"v2\":true,";
    out << "\"supported\":" << (state.supported ? "true" : "false") << ",";
    out << "\"engine\":\""
        << (state.engine == EngineVariant::M2EX ? "m2ex" : state.engine == EngineVariant::REX ? "rex" : "unknown")
        << "\",";
    out << "\"world_version\":" << state.world_version;
    if (!state.unsupported_reason.empty()) {
        out << ",\"reason\":" << json_string(state.unsupported_reason);
    }
    if (state.supported) {
        out << ",\"marker_scan_count\":" << state.marker_scan_count;
        out << ",\"turn_number\":{\"value\":" << state.turn_number << ",\"offset\":" << state.turn_number_offset
            << "}";
        out << ",\"year\":{\"value\":" << state.year << ",\"offset\":" << state.year_offset << "}";
        out << ",\"season\":{\"value\":" << state.season << ",\"offset\":" << state.season_offset;
        if (!state.seasons.empty()) out << ",\"name\":" << json_string(state.seasons.front());
        out << "}";
        out << ",\"turns_per_year\":" << state.turns_per_year << ",\"turn_in_year\":" << state.turn_in_year;
        out << ",\"factions_block\":[" << state.factions_block_start << "," << state.factions_block_end << ","
            << state.faction_slots << "]";
        out << ",\"data_checksum\":{\"offset\":" << state.data_checksum_offset << ",\"stored\":"
            << state.data_checksum_stored << ",\"simple\":" << (state.data_checksum_simple ? "true" : "false")
            << "}";
        if (state.prefs_known) {
            out << ",\"load_check\":{\"flags_known\":true"
                << ",\"validated_savegame\":" << (state.validated_savegame ? "true" : "false")
                << ",\"validated_data\":" << (state.validated_data ? "true" : "false")
                << ",\"validate_data\":" << (state.validate_data ? "true" : "false")
                << ",\"allow_validation_failures\":" << (state.allow_validation_failures ? "true" : "false")
                << ",\"save_prefs\":" << (state.save_prefs ? "true" : "false")
                << ",\"data_hash_check\":\""
                << (state.validate_data ? "required-not-evaluated" : "disabled") << "\"}";
        }
        out << ",\"checksum\":{\"offset\":" << state.checksum.checksum_offset
            << ",\"covered_start\":" << state.checksum.covered_start << ",\"seed\":" << state.checksum.seed
            << ",\"stored\":" << state.checksum.stored << ",\"computed\":" << state.checksum_computed
            << ",\"verified\":" << (state.checksum_verified ? "true" : "false") << "}";
        out << ",\"factions\":[";
        for (size_t i = 0; i < state.factions.size(); ++i) {
            const FactionState& faction = state.factions[i];
            if (i) out << ",";
            out << "{";
            out << "\"index\":" << faction.index << ",\"type\":" << faction.type << ",\"name\":"
                << json_string(faction.name);
            if (v2) {
                std::string faction_key;
                if (faction.type >= 0 && size_t(faction.type) < state.data_tables.factions.size()) {
                    faction_key = state.data_tables.factions[size_t(faction.type)];
                }
                out << ",\"faction_key\":" << json_string(faction_key);
                out << ",\"culture\":" << json_string(faction.culture)
                    << ",\"religion\":" << json_string(faction.religion)
                    << ",\"character_records\":" << faction.character_record_count;
                int32_t capital_settlement = -1;
                if (faction.capital_pointer != 0) {
                    for (const SettlementState& settlement : state.settlements) {
                        if (settlement.self_pointer == faction.capital_pointer) {
                            capital_settlement = int32_t(settlement.index);
                            break;
                        }
                    }
                }
                out << ",\"capital_settlement\":" << capital_settlement;
            }
            out << ",\"treasury\":{\"value\":" << faction.treasury << ",\"offset\":" << faction.treasury_offset
                << "}";
            out << ",\"previous_turns_denari\":{\"value\":" << faction.previous_turns_denari
                << ",\"offset\":" << faction.previous_turns_denari_offset << "}";
            out << ",\"status\":{\"value\":" << faction.status << ",\"offset\":" << faction.status_offset << "}";
            out << ",\"block\":[" << faction.block_start << "," << faction.block_end << "]";
            out << ",\"settlements\":" << faction.settlements_effective;
            out << ",\"settlement_count_word\":" << faction.settlement_count;
            const auto display_label = [&state](const std::string& internal) {
                const auto found = state.data_tables.display_names.find(internal);
                return found == state.data_tables.display_names.end() ? internal : found->second;
            };
            out << ",\"characters\":[";
            for (size_t c = 0; c < faction.characters.size(); ++c) {
                const CharacterState& character = faction.characters[c];
                if (c) out << ",";
                out << "{\"index\":" << character.index << ",\"name\":" << json_string(character.name)
                    << ",\"surname\":" << json_string(character.surname)
                    << ",\"age\":" << character.age << ",\"sx\":" << character.sx << ",\"sy\":" << character.sy
                    << ",\"has_position\":" << (character.has_position ? "true" : "false")
                    << ",\"has_army\":" << (character.has_army ? "true" : "false")
                    << ",\"is_faction_leader\":" << (character.is_faction_leader ? "true" : "false")
                    << ",\"is_faction_heir\":" << (character.is_faction_heir ? "true" : "false")
                    << ",\"pointer\":" << character.saved_pointer
                    << ",\"age_offset\":" << character.age_offset << ",\"sx_offset\":" << character.sx_offset
                    << ",\"sy_offset\":" << character.sy_offset << ",\"block\":["
                    << character.block_start << "," << character.block_end << "]";
                if (v2) {
                    const std::string console_name = character.surname.empty()
                                                         ? character.name
                                                         : character.name + " " + character.surname;
                    const std::string display_name =
                        character.surname.empty()
                            ? display_label(character.name)
                            : display_label(character.name) + " " + display_label(character.surname);
                    out << ",\"console_name\":" << json_string(console_name)
                        << ",\"display_name\":" << json_string(display_name)
                        << ",\"death_year\":" << character.death_year
                        << ",\"is_alive\":" << (character.death_year == 0.0f ? "true" : "false")
                        << ",\"region\":" << json_string(
                               state.data_tables.map.region_name_at(character.sx, character.sy));
                    out << ",\"kind\":" << json_string(character.kind);
                    out << ",\"army_index\":" << character.army_index;
                    out << ",\"in_garrison\":" << (character.in_garrison ? "true" : "false");
                    out << ",\"traits\":[";
                    for (size_t t = 0; t < character.traits.size(); ++t) {
                        const TraitState& trait = character.traits[t];
                        if (t) out << ",";
                        out << "{\"id\":" << trait.id << ",\"points\":" << trait.points
                            << ",\"level\":" << trait.level << ",\"offset\":" << trait.record_offset
                            << ",\"size\":" << trait.record_size;
                        if (!trait.name.empty()) out << ",\"name\":" << json_string(trait.name);
                        out << "}";
                    }
                    out << "],\"ancillaries\":[";
                    for (size_t a = 0; a < character.ancillaries.size(); ++a) {
                        const AncillaryState& ancillary = character.ancillaries[a];
                        if (a) out << ",";
                        out << "{\"id\":" << ancillary.id
                            << ",\"offset\":" << ancillary.record_offset
                            << ",\"size\":" << ancillary.record_size;
                        if (!ancillary.name.empty()) out << ",\"name\":" << json_string(ancillary.name);
                        out << "}";
                    }
                    out << "]";
                }
                out << "}";
            }
            out << "],\"records\":[";
            for (size_t r = 0; r < faction.records.size(); ++r) {
                const CharacterRecordState& record = faction.records[r];
                if (r) out << ",";
                const std::string console_name = record.surname.empty()
                                                     ? record.name
                                                     : record.name + " " + record.surname;
                const std::string display_name =
                    record.surname.empty()
                        ? display_label(record.name)
                        : display_label(record.name) + " " + display_label(record.surname);
                out << "{\"index\":" << record.index
                    << ",\"name\":" << json_string(record.name)
                    << ",\"surname\":" << json_string(record.surname)
                    << ",\"console_name\":" << json_string(console_name)
                    << ",\"display_name\":" << json_string(display_name)
                    << ",\"age\":" << record.age
                    << ",\"death_year\":" << record.death_year
                    << ",\"death_year_offset\":" << record.death_year_offset
                    << ",\"is_alive\":" << (record.death_year == 0.0f ? "true" : "false")
                    << ",\"on_map\":" << (record.on_map ? "true" : "false")
                    << ",\"character_index\":" << record.character_index
                    << ",\"is_faction_leader\":" << (record.is_faction_leader ? "true" : "false")
                    << ",\"is_faction_heir\":" << (record.is_faction_heir ? "true" : "false")
                    << "}";
            }
            out << "],\"armies\":[";
            for (size_t a = 0; a < faction.armies.size(); ++a) {
                const ArmyState& army = faction.armies[a];
                if (a) out << ",";
                out << "{\"index\":" << army.index << ",\"units\":" << army.unit_count << ",\"general\":"
                    << army.general_pointer << ",\"pointer\":" << army.saved_pointer << ",\"block\":["
                    << army.block_start << "," << army.block_end << "]";
                if (v2) {
                    out << ",\"sx\":" << army.sx << ",\"sy\":" << army.sy << ",\"tile\":["
                        << (army.has_tile ? army.tile_x : -1) << ","
                        << (army.has_tile ? army.tile_y : -1) << "]"
                        << ",\"is_general\":" << (army.is_general ? "true" : "false")
                        << ",\"is_navy\":" << (army.is_navy ? "true" : "false")
                        << ",\"in_garrison\":" << (army.garrison_residence_pointer != 0 ? "true" : "false")
                        << ",\"region\":" << json_string(
                               state.data_tables.map.region_name_at(army.sx, army.sy));
                    out << ",\"unit_details\":[";
                    for (size_t u = 0; u < army.unit_details.size(); ++u) {
                        const UnitState& unit = army.unit_details[u];
                        if (u) out << ",";
                        out << "{\"id\":" << unit.id << ",\"count\":" << unit.count
                            << ",\"offset\":" << unit.record_offset << ",\"size\":" << unit.record_size
                            << ",\"count_offset\":" << unit.count_offset;
                        if (!unit.name.empty()) out << ",\"name\":" << json_string(unit.name);
                        out << "}";
                    }
                    out << "]";
                }
                out << "}";
            }
            out << "]}";
        }
        out << "],\"settlements\":[";
        for (size_t i = 0; i < state.settlements.size(); ++i) {
            const SettlementState& settlement = state.settlements[i];
            if (i) out << ",";
            int settlement_region = state.data_tables.map.region_for_settlement(settlement.name);
            if (settlement_region < 0) {
                const int tile_x = v2 ? (settlement.has_tile ? settlement.tile_x : -1)
                                      : (settlement.legacy_has_tile ? settlement.legacy_tile_x : -1);
                const int tile_y = v2 ? (settlement.has_tile ? settlement.tile_y : -1)
                                      : (settlement.legacy_has_tile ? settlement.legacy_tile_y : -1);
                settlement_region = state.data_tables.map.region_at(tile_x, tile_y);
            }
            const std::string settlement_region_name =
                settlement_region >= 0 && size_t(settlement_region) < state.data_tables.map.regions.size()
                    ? state.data_tables.map.regions[size_t(settlement_region)].name
                    : std::string();
            out << "{\"index\":" << settlement.index << ",\"name\":" << json_string(settlement.name)
                << ",\"label\":" << json_string(settlement.label)
                << ",\"region\":" << json_string(settlement_region_name)
                << ",\"level\":" << settlement.level
                << ",\"castle\":" << (settlement.castle ? "true" : "false") << ",\"owner_faction\":"
                << settlement.owner_faction_index << ",\"owner_faction_type\":" << settlement.owner_faction_type
                << ",\"owner_pointer\":" << settlement.owner_pointer
                << ",\"previous_owner\":" << settlement.previous_owner_type << ",\"governor\":"
                << (settlement.governor_pointer != 0 ? "true" : "false") << ",\"port\":"
                << (settlement.port_pointer != 0 ? "true" : "false") << ",\"resolved\":"
                << (settlement.body_resolved ? "true" : "false") << ",\"tile\":["
                << (v2 ? (settlement.has_tile ? settlement.tile_x : -1)
                       : (settlement.legacy_has_tile ? settlement.legacy_tile_x : -1))
                << ","
                << (v2 ? (settlement.has_tile ? settlement.tile_y : -1)
                       : (settlement.legacy_has_tile ? settlement.legacy_tile_y : -1))
                << "]";
            if (v2) {
                out << ",\"population\":{\"value\":" << settlement.population
                    << ",\"offset\":" << settlement.population_offset << "}";
                out << ",\"buildings\":[";
                for (size_t b = 0; b < settlement.buildings.size(); ++b) {
                    const BuildingState& building = settlement.buildings[b];
                    if (b) out << ",";
                    out << "{\"id\":" << building.id << ",\"level\":" << building.level
                        << ",\"offset\":" << building.record_offset << ",\"size\":" << building.record_size
                        << ",\"name\":" << json_string(building.name);
                    if (!state.data_tables.building_levels.empty() && building.id >= 0 &&
                        size_t(building.id) < state.data_tables.building_levels.size()) {
                        const std::vector<std::string>& levels = state.data_tables.building_levels[size_t(building.id)];
                        if (building.level >= 0 && size_t(building.level) < levels.size()) {
                            out << ",\"level_name\":" << json_string(levels[size_t(building.level)]);
                        }
                    }
                    out << "}";
                }
                out << "],\"type_name\":" << json_string(settlement.type_name)
                    << ",\"has_walls\":" << (settlement.has_walls ? "true" : "false")
                    << ",\"fortification_level\":" << settlement.fortification_level;
            }
            out << ",\"block\":[" << settlement.block_start << "," << settlement.block_end << "]}";
        }
        out << "]";
        if (v2) {
            out << ",\"data_files\":{\"traits\":" << (state.data_files.traits ? "true" : "false")
                << ",\"ancillaries\":" << (state.data_files.ancillaries ? "true" : "false")
                << ",\"buildings\":" << (state.data_files.buildings ? "true" : "false")
                << ",\"units\":" << (state.data_files.units ? "true" : "false")
                << ",\"names\":" << (state.data_files.names ? "true" : "false")
                << ",\"guilds\":" << (state.data_files.guilds ? "true" : "false")
                << ",\"campaign_db\":" << (state.data_files.campaign_db ? "true" : "false")
                << ",\"map_regions\":" << (state.data_files.map_regions ? "true" : "false") << "}";
            out << ",\"guilds\":[";
            for (size_t g = 0; g < state.data_tables.guilds.size(); ++g) {
                if (g) out << ",";
                out << json_string(state.data_tables.guilds[g]);
            }
            out << "],\"campaign_db\":{";
            bool first_db = true;
            for (const auto& entry : state.data_tables.campaign_db) {
                if (!first_db) out << ",";
                first_db = false;
                out << json_string(entry.first) << ":" << json_string(entry.second);
            }
            out << "}";
            out << ",\"map_regions\":{\"loaded\":"
                << (state.data_tables.map.loaded ? "true" : "false")
                << ",\"width\":" << state.data_tables.map.width
                << ",\"height\":" << state.data_tables.map.height
                << ",\"regions\":[";
            for (size_t r = 0; r < state.data_tables.map.regions.size(); ++r) {
                const datafiles::MapRegionDef& region = state.data_tables.map.regions[r];
                if (r) out << ",";
                out << "{\"name\":" << json_string(region.name)
                    << ",\"settlement\":" << json_string(region.settlement)
                    << ",\"owner\":" << json_string(region.owner) << "}";
            }
            out << "]}";
            out << ",\"agents\":[";
            bool first_agent = true;
            for (const FactionState& faction : state.factions) {
                for (const CharacterState& character : faction.characters) {
                    if (character.kind == "general" || character.kind == "captain" ||
                        character.kind == "admiral") {
                        continue;
                    }
                    out << (first_agent ? "" : ",");
                    first_agent = false;
                    out << "{\"faction\":" << faction.index << ",\"character\":" << character.index
                        << ",\"kind\":" << json_string(character.kind)
                        << ",\"name\":" << json_string(character.name) << ",\"sx\":" << character.sx
                        << ",\"sy\":" << character.sy << "}";
                }
            }
            out << "],\"checks\":[";
            for (size_t i = 0; i < state.checks.size(); ++i) {
                const CheckResult& check = state.checks[i];
                if (i) out << ",";
                out << "{\"code\":" << json_string(check.code)
                    << ",\"severity\":" << json_string(check.severity)
                    << ",\"message\":" << json_string(check.message) << ",\"indices\":{";
                bool first_index = true;
                const auto add_index = [&](const char* name, int32_t value) {
                    if (value < 0) return;
                    if (!first_index) out << ",";
                    first_index = false;
                    out << "\"" << name << "\":" << value;
                };
                add_index("faction", check.faction);
                add_index("character", check.character);
                add_index("army", check.army);
                add_index("settlement", check.settlement);
                out << "}}";
            }
            out << "]";
        }
    }
    if (!state.warnings.empty()) {
        out << ",\"warnings\":[";
        for (size_t i = 0; i < state.warnings.size(); ++i) {
            if (i) out << ",";
            out << json_string(state.warnings[i]);
        }
        out << "]";
    }
    if (v2 && !state.supported) {
        // The UI tolerates missing additive v2 keys, but a stable shape keeps the
        // report consumer simple: unsupported worlds report empty v2 collections.
        out << ",\"data_files\":{\"traits\":false,\"ancillaries\":false,\"buildings\":false,"
               "\"units\":false,\"names\":false,\"guilds\":false,\"campaign_db\":false,"
               "\"map_regions\":false}";
        out << ",\"agents\":[],\"checks\":[]";
    }
    if (include_layout) {
        out << ",\"sections\":[";
        for (size_t i = 0; i < state.sections.size(); ++i) {
            if (i) out << ",";
            out << "{\"name\":" << json_string(state.sections[i].name) << ",\"start\":" << state.sections[i].start
                << ",\"end\":" << state.sections[i].end << "}";
        }
        out << "],\"markers\":[";
        for (size_t i = 0; i < state.markers.size(); ++i) {
            if (i) out << ",";
            out << "{\"pos\":" << state.markers[i].pos << ",\"range\":" << state.markers[i].range << "}";
        }
        out << "]";
    }
    out << "}";
    return out.str();
}

std::string campaign_json(const CampaignState& state, bool include_layout) {
    return campaign_json_impl(state, include_layout, false);
}

std::string campaign_json_v2(const CampaignState& state, bool include_layout) {
    return campaign_json_impl(state, include_layout, true);
}

namespace {

// --- settlement ownership transfer ---------------------------------------
// The engine stores each faction's owned settlements twice: the authoritative
// FACTION* inside the settlement record and a pointer array inside the FACTION
// block. A consistent offline transfer therefore has to:
//   * rewrite the settlement's owner pointer and previous-owner type,
//   * null the settlement's entry in the old owner's pointer array (in place),
//   * append the settlement to the new owner's pointer array (+8 bytes, count+1),
//   * clear the old owner's capital pointer if it was this settlement,
//   * move the port's controlling faction if the settlement owns a port,
//   * clear a governor belonging to the old faction,
//   * shift every integrity marker's stored start / enclosing range that the
//     8-byte insertion moved, then refresh the world checksum.

uint64_t read_u64_at(const std::vector<uint8_t>& data, size_t pos) {
    if (pos + 8 > data.size()) throw ParseError("settlement edit: read past end of save");
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= uint64_t(data[pos + i]) << (8 * i);
    return value;
}

uint32_t read_u32_at(const std::vector<uint8_t>& data, size_t pos) {
    if (pos + 4 > data.size()) throw ParseError("settlement edit: read past end of save");
    return uint32_t(data[pos]) | (uint32_t(data[pos + 1]) << 8) | (uint32_t(data[pos + 2]) << 16) |
           (uint32_t(data[pos + 3]) << 24);
}

void write_u64_at(std::vector<uint8_t>& data, size_t pos, uint64_t value) {
    if (pos + 8 > data.size()) throw ParseError("settlement edit: write past end of save");
    for (int i = 0; i < 8; ++i) data[pos + i] = uint8_t((value >> (8 * i)) & 0xFF);
}

struct MarkerSpan {
    size_t pos = 0;
    int32_t range = 0;
};

std::vector<MarkerSpan> scan_integrity_markers(const std::vector<uint8_t>& data, size_t world_start,
                                               size_t world_end, int32_t bias) {
    std::vector<MarkerSpan> markers;
    if (world_end > data.size() || world_end <= world_start) return markers;
    for (size_t pos = world_start; pos + 8 <= world_end; ++pos) {
        const int32_t start = int32_t(read_u32_at(data, pos));
        const int32_t range = int32_t(read_u32_at(data, pos + 4));
        if (int64_t(start) + int64_t(bias) != int64_t(pos)) continue;
        if (range < 8 || uint64_t(pos) + uint64_t(range) > world_end) continue;
        MarkerSpan span;
        span.pos = pos;
        span.range = range;
        markers.push_back(span);
    }
    return markers;
}

struct OwnershipPatch {
    size_t pos = 0;
    uint64_t value = 0;
    int width = 4;
};

struct OwnershipInsertion {
    size_t pos = 0;
    std::vector<uint64_t> values;
};

const CharacterState* find_character(const CampaignState& state, uint64_t pointer, uint32_t& faction_index) {
    for (const FactionState& faction : state.factions) {
        for (const CharacterState& character : faction.characters) {
            if (character.saved_pointer == pointer) {
                faction_index = faction.index;
                return &character;
            }
        }
    }
    return nullptr;
}

// Locate the port block that stores `port_pointer` as its own saved pointer.
// PORT_BUILDING::save_building_port writes: marker, saved this pointer, ...,
// m_controlling_faction at marker_start + 36. The port's own pointer also
// appears in the settlement record, so skip the settlement block when scanning.
size_t find_port_controlling_faction_offset(const std::vector<uint8_t>& data, const CampaignState& state,
                                            const SettlementState& settlement) {
    if (settlement.port_pointer == 0) return 0;
    for (size_t pos = state.world_start; pos + 8 <= state.world_end; ++pos) {
        if (pos >= settlement.block_start && pos < settlement.block_end) continue;
        if (read_u64_at(data, pos) != settlement.port_pointer) continue;
        if (pos < 8) continue;
        const int32_t marker_start = int32_t(read_u32_at(data, pos - 8));
        if (int64_t(marker_start) + int64_t(state.marker_bias) != int64_t(pos - 8)) continue;
        return pos + 28;  // marker_start + 36
    }
    return 0;
}

std::vector<uint8_t> apply_settlement_ownership_transfers(
    const std::vector<uint8_t>& data, const CampaignState& state,
    const std::vector<std::pair<uint32_t, int32_t>>& transfers) {
    std::vector<OwnershipPatch> patches;
    std::map<uint32_t, std::vector<uint64_t>> insertions_by_faction;  // target faction -> settlement pointers
    std::set<uint32_t> edited_settlements;
    for (const auto& transfer : transfers) {
        const uint32_t settlement_index = transfer.first;
        const int32_t target_index = transfer.second;
        if (settlement_index >= state.settlements.size()) throw ParseError("settlement index out of range");
        if (target_index < 0 || size_t(target_index) >= state.factions.size()) {
            throw ParseError("target faction index out of range");
        }
        if (!edited_settlements.insert(settlement_index).second) {
            throw ParseError("duplicate settlement transfer for index " + std::to_string(settlement_index));
        }
        const SettlementState& settlement = state.settlements[settlement_index];
        if (!settlement.body_resolved) {
            throw ParseError("settlement " + std::to_string(settlement_index) +
                             " ownership fields were not resolved; cannot transfer");
        }
        const int32_t old_index = settlement.owner_faction_index;
        if (old_index < 0 || size_t(old_index) >= state.factions.size()) {
            throw ParseError("settlement " + std::to_string(settlement_index) + " has no resolved owner");
        }
        if (old_index == target_index) continue;
        const FactionState& old_faction = state.factions[size_t(old_index)];
        const FactionState& new_faction = state.factions[size_t(target_index)];

        // W1: authoritative owner pointer, W2: previous owner type.
        patches.push_back({settlement.owner_pointer_offset, new_faction.self_pointer, 8});
        patches.push_back({settlement.previous_owner_offset, uint64_t(uint32_t(old_faction.type)), 4});

        // Old owner's settlement pointer array: null the entry in place (the
        // loader drops null pointers, so no size change is needed).
        bool found_in_old = false;
        for (uint32_t entry = 0; entry < old_faction.settlement_count; ++entry) {
            const size_t pos = old_faction.settlement_pointer_array_offset + size_t(entry) * 8;
            if (pos + 8 > data.size()) break;
            if (read_u64_at(data, pos) == settlement.self_pointer) {
                patches.push_back({pos, 0, 8});
                found_in_old = true;
                break;
            }
        }
        if (!found_in_old) {
            throw ParseError("settlement " + std::to_string(settlement_index) +
                             " is not listed in its owner faction's settlement array");
        }

        // New owner's array gets one appended 8-byte pointer.
        insertions_by_faction[uint32_t(target_index)].push_back(settlement.self_pointer);

        // Capital pointer.
        if (old_faction.capital_pointer != 0 && old_faction.capital_pointer == settlement.self_pointer) {
            patches.push_back({old_faction.capital_pointer_offset, 0, 8});
        }

        // Governor: clear if the governor belongs to the old faction (the
        // runtime evacuates garrison/governor on ownership change; leaving a
        // foreign governor would be inconsistent).
        if (settlement.governor_pointer != 0) {
            uint32_t governor_faction = 0;
            if (find_character(state, settlement.governor_pointer, governor_faction) != nullptr &&
                governor_faction == uint32_t(old_index)) {
                patches.push_back({settlement.governor_pointer_offset, 0, 8});
                patches.push_back({settlement.governor_pointer_offset + 8, 0, 8});  // last-years-governor
            }
        }

        // Port controlling faction.
        const size_t port_faction_offset = find_port_controlling_faction_offset(data, state, settlement);
        if (port_faction_offset != 0) {
            patches.push_back({port_faction_offset, new_faction.self_pointer, 8});
        }
    }

    if (patches.empty() && insertions_by_faction.empty()) return data;

    std::vector<OwnershipInsertion> insertions;
    for (const auto& entry : insertions_by_faction) {
        const FactionState& faction = state.factions[size_t(entry.first)];
        OwnershipInsertion insertion;
        insertion.pos = faction.settlement_pointer_array_offset + size_t(faction.settlement_count) * 8;
        insertion.values = entry.second;
        insertions.push_back(insertion);
        patches.push_back({faction.settlement_count_offset,
                           uint64_t(faction.settlement_count) + uint64_t(entry.second.size()), 4});
    }

    const std::vector<MarkerSpan> markers =
        scan_integrity_markers(data, state.world_start, state.world_end, state.marker_bias);

    // Insert newest-first so earlier absolute offsets stay valid.
    std::sort(insertions.begin(), insertions.end(),
              [](const OwnershipInsertion& a, const OwnershipInsertion& b) { return a.pos > b.pos; });
    std::vector<uint8_t> out = data;
    size_t total_inserted = 0;
    for (const OwnershipInsertion& insertion : insertions) {
        std::vector<uint8_t> bytes;
        bytes.reserve(insertion.values.size() * 8);
        for (uint64_t value : insertion.values) {
            for (int i = 0; i < 8; ++i) bytes.push_back(uint8_t((value >> (8 * i)) & 0xFF));
        }
        if (insertion.pos > out.size()) throw ParseError("settlement edit: insertion past end of save");
        out.insert(out.begin() + std::ptrdiff_t(insertion.pos), bytes.begin(), bytes.end());
        total_inserted += bytes.size();
    }
    const auto shift_of = [&](size_t original_pos) -> size_t {
        size_t shift = 0;
        for (const OwnershipInsertion& insertion : insertions) {
            if (insertion.pos <= original_pos) shift += insertion.values.size() * 8;
        }
        return shift;
    };
    for (const OwnershipPatch& patch : patches) {
        const size_t pos = patch.pos + shift_of(patch.pos);
        if (patch.width == 8) {
            write_u64_at(out, pos, patch.value);
        }
        else {
            write_u32_at(out, pos, uint32_t(patch.value));
        }
    }
    // Re-point every integrity marker that the insertion moved or lengthened.
    for (const MarkerSpan& marker : markers) {
        const size_t new_pos = marker.pos + shift_of(marker.pos);
        size_t added = 0;
        for (const OwnershipInsertion& insertion : insertions) {
            const size_t insertion_end = insertion.pos + insertion.values.size() * 8;
            if (insertion.pos > marker.pos && insertion.pos < size_t(marker.pos) + size_t(marker.range)) {
                added += insertion_end - insertion.pos;
            }
        }
        write_u32_at(out, new_pos, uint32_t(int64_t(new_pos) - int64_t(state.marker_bias)));
        write_u32_at(out, new_pos + 4, uint32_t(int32_t(marker.range) + int32_t(added)));
    }
    // Refresh the trailing world checksum (coverage start is unchanged, the
    // checksum word moved with the payload end).
    const size_t new_world_end = state.world_end + total_inserted;
    WorldChecksumInfo info = state.checksum;
    info.checksum_offset = new_world_end - 4;
    info.stored = read_u32_at(out, info.checksum_offset);
    update_world_checksum(out, info);
    return out;
}

// M2EX WORLD 14/15 added fields that the structural writers have not been
// validated against. Until they are, only fields whose offsets the parser has
// verified are editable. The API advertises this as a partial edit scope.
void require_current_m2_fixed_width_edit(const CampaignState& state, const CampaignEdit& edit) {
    if (state.world_version < 14) return;
    if (!edit.settlement_owner.empty()) {
        throw ParseError("M2EX WORLD " + std::to_string(state.world_version) +
                         " is limited to fixed-width edits: settlement ownership transfer is not yet validated for this class version");
    }
    if (!edit.faction_status.empty()) {
        throw ParseError("M2EX WORLD " + std::to_string(state.world_version) +
                         " is limited to fixed-width edits: faction status edits are not yet validated for this class version");
    }
    for (const CharacterEdit& character : edit.character_edits) {
        if (character.set_position) {
            throw ParseError("M2EX WORLD " + std::to_string(state.world_version) +
                             " is limited to fixed-width edits: character position edits are not yet validated for this class version");
        }
    }
}

void require_current_m2_fixed_width_edit(const CampaignState& state, const CampaignEditV2& edit) {
    if (state.world_version < 14) return;
    const std::string prefix = "M2EX WORLD " + std::to_string(state.world_version) +
                               " is limited to fixed-width edits: ";
    if (edit.set_turns_per_year) {
        throw ParseError(prefix + "turns_per_year is structural and is not yet validated for this class version");
    }
    for (const FactionEditV2& faction : edit.factions) {
        if (faction.set_status) {
            throw ParseError(prefix + "faction status edits are not yet validated for this class version");
        }
    }
    for (const SettlementEditV2& settlement : edit.settlements) {
        if (settlement.set_owner || settlement.set_level || settlement.set_castle ||
            !settlement.buildings.empty()) {
            throw ParseError(prefix + "settlement ownership/level/castle/building edits are not yet validated for this class version");
        }
    }
    for (const CharacterEditV2& character : edit.characters) {
        if (character.set_position || !character.traits.empty() || !character.ancillaries.empty()) {
            throw ParseError(prefix + "character position/trait/ancillary edits are not yet validated for this class version");
        }
    }
    for (const ArmyEditV2& army : edit.armies) {
        if (!army.units.empty()) {
            throw ParseError(prefix + "unit count/add/remove edits are not yet validated for this class version");
        }
    }
}

}  // namespace

std::vector<uint8_t> apply_campaign_edits(const std::vector<uint8_t>& data, const CampaignState& state,
                                          const CampaignEdit& edit) {
    if (!campaign_is_editable(state)) {
        const std::string reason = !state.edition_known
                                       ? "unregistered class-version set is read-only"
                                       : state.unsupported_reason.empty()
                                             ? "this class version is read-only until its edit writer is validated"
                                             : state.unsupported_reason;
        throw ParseError("campaign state not editable: " + reason);
    }
    require_current_m2_fixed_width_edit(state, edit);
    std::vector<uint8_t> out = data;
    const CampaignState* active = &state;
    CampaignState refreshed;
    if (!edit.settlement_owner.empty()) {
        out = apply_settlement_ownership_transfers(out, state, edit.settlement_owner);
        const SaveHeader transferred_header = parse_save(out);
        refreshed = read_campaign(out, transferred_header);
        if (!refreshed.supported) {
            throw ParseError("save failed to re-parse after ownership transfer: " + refreshed.unsupported_reason);
        }
        active = &refreshed;
    }
    for (const auto& entry : edit.faction_treasury) {
        if (entry.first >= active->factions.size()) throw ParseError("faction index out of range");
        write_u32_at(out, active->factions[entry.first].treasury_offset, uint32_t(entry.second));
    }
    for (const auto& entry : edit.faction_status) {
        if (entry.first >= active->factions.size()) throw ParseError("faction index out of range");
        write_u32_at(out, active->factions[entry.first].status_offset, uint32_t(entry.second));
    }
    if (edit.set_turn) {
        write_u32_at(out, active->turn_number_offset, edit.turn);
        // The trailing data checksum is rand1 + rand2 + turn_number when the
        // save was written with data validation off (the normal case). Keep it
        // coherent; when the save's data checksum includes the data-dependent
        // term we cannot recompute it offline and leave it untouched (the
        // engine only validates it when the validate-data preference is on).
        if (active->data_checksum_simple) {
            write_u32_at(out, active->data_checksum_offset, active->rand1 + active->rand2 + edit.turn);
        }
    }
    if (edit.set_year) {
        uint32_t bits = 0;
        std::memcpy(&bits, &edit.year_value, sizeof(bits));
        write_u32_at(out, active->year_offset, bits);
    }
    if (edit.set_season) write_u32_at(out, active->season_offset, uint32_t(edit.season_value));
    for (const CharacterEdit& character_edit : edit.character_edits) {
        if (character_edit.faction_index >= active->factions.size()) {
            throw ParseError("character edit: faction index out of range");
        }
        const FactionState& faction = active->factions[character_edit.faction_index];
        if (character_edit.character_index >= faction.characters.size()) {
            throw ParseError("character edit: character index out of range");
        }
        const CharacterState& character = faction.characters[character_edit.character_index];
        if (character_edit.set_age) {
            if (character.age_offset == 0) throw ParseError("character edit: age offset unknown");
            if (character_edit.age < 0 || character_edit.age > 200) {
                throw ParseError("character edit: age must be 0..200");
            }
            write_u32_at(out, character.age_offset, uint32_t(character_edit.age));
        }
        if (character_edit.set_position) {
            if (!character.has_position) throw ParseError("character edit: position not parsed");
            if (character_edit.sx < 0 || character_edit.sy < 0 || character_edit.sx > 2000 ||
                character_edit.sy > 2000) {
                throw ParseError("character edit: position out of range");
            }
            if (character.has_army) {
                for (const SettlementState& settlement : active->settlements) {
                    if (settlement.has_tile && settlement.tile_x == character_edit.sx &&
                        settlement.tile_y == character_edit.sy) {
                        throw ParseError(
                            "character edit: target tile is settlement '" + settlement.name +
                            "'. The engine requires an army general on a settlement tile to be part of that "
                            "settlement's garrison state, which the offline editor does not rewrite; pick a "
                            "field tile instead.");
                    }
                }
            }
            write_u32_at(out, character.sx_offset, uint32_t(character_edit.sx));
            write_u32_at(out, character.sy_offset, uint32_t(character_edit.sy));
        }
    }

    // Refresh the world checksum. Its seed embeds the turn number, so it must be
    // rebuilt from the (possibly edited) bytes rather than the stored value.
    WorldChecksumInfo info = active->checksum;
    if (edit.set_turn && info.present) {
        info.seed = active->rand2 + active->rand3 + edit.turn;
    }
    if (info.present) update_world_checksum(out, info);
    return out;
}

// ===========================================================================
// v2 edit machinery: structural splices (insert/remove bytes plus a global
// integrity-marker rebase and checksum refresh) and fixed-width byte patches.
// ===========================================================================

namespace {

void write_byte_at(std::vector<uint8_t>& data, size_t pos, uint8_t value) {
    if (pos >= data.size()) throw ParseError("campaign edit past end of save");
    data[pos] = value;
}

void append_u32_le(std::vector<uint8_t>& out, uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t((value >> (8 * i)) & 0xFF));
}

void append_u64_le(std::vector<uint8_t>& out, uint64_t value) {
    for (int i = 0; i < 8; ++i) out.push_back(uint8_t((value >> (8 * i)) & 0xFF));
}

void append_card16_bytes(std::vector<uint8_t>& out, const std::string& payload) {
    out.push_back(uint8_t(payload.size() & 0xFF));
    out.push_back(uint8_t((payload.size() >> 8) & 0xFF));
    out.insert(out.end(), payload.begin(), payload.end());
}

// One structural byte edit: at `pos`, remove `remove_bytes` bytes and insert
// `bytes` (in that order). `inserted_markers` lists offsets inside `bytes` where
// an INTEGRITY_MARKER header starts; the helper writes its absolute start.
struct SpliceEditV2 {
    size_t pos = 0;
    std::vector<uint8_t> bytes;
    size_t remove_bytes = 0;
    std::vector<size_t> inserted_markers;
};

struct BytePatchV2 {
    size_t pos = 0;
    uint64_t value = 0;
    int width = 4;
};

// Applies all structural edits at once. Integrity markers store their own
// absolute offset and their enclosing range, so every marker after an insertion
// and every range containing one has to be rebased - exactly like the ownership
// transfer machinery, but generalised to arbitrrary insert/remove sets.
std::vector<uint8_t> apply_structural_edits(const std::vector<uint8_t>& data, const CampaignState& state,
                                            std::vector<SpliceEditV2> splices,
                                            std::vector<BytePatchV2> patches) {
    if (splices.empty() && patches.empty()) return data;
    std::sort(splices.begin(), splices.end(),
              [](const SpliceEditV2& a, const SpliceEditV2& b) { return a.pos < b.pos; });
    for (size_t i = 1; i < splices.size(); ++i) {
        if (splices[i].pos == splices[i - 1].pos) {
            throw ParseError("structural edit: two edits target the same offset " +
                             std::to_string(splices[i].pos));
        }
    }
    // Final position of each splice (after all earlier splices shifted it) and
    // the net delta each one contributes.
    std::vector<size_t> final_positions(splices.size());
    int64_t running = 0;
    for (size_t i = 0; i < splices.size(); ++i) {
        final_positions[i] = size_t(int64_t(splices[i].pos) + running);
        running += int64_t(splices[i].bytes.size()) - int64_t(splices[i].remove_bytes);
    }
    const int64_t total_delta = running;
    // Write the absolute marker starts for inserted blocks (their ranges are
    // already part of the inserted bytes).
    for (size_t i = 0; i < splices.size(); ++i) {
        for (size_t offset : splices[i].inserted_markers) {
            if (offset + 8 > splices[i].bytes.size()) {
                throw ParseError("structural edit: inserted marker offset out of range");
            }
            const size_t absolute = final_positions[i] + offset;
            const uint32_t start_word = uint32_t(int64_t(absolute) - int64_t(state.marker_bias));
            for (int b = 0; b < 4; ++b) splices[i].bytes[offset + size_t(b)] = uint8_t((start_word >> (8 * b)) & 0xFF);
        }
    }
    const auto shift_of = [&](size_t original_pos) -> size_t {
        int64_t shift = 0;
        for (const SpliceEditV2& splice : splices) {
            if (splice.pos <= original_pos) {
                shift += int64_t(splice.bytes.size()) - int64_t(splice.remove_bytes);
            }
        }
        return size_t(int64_t(original_pos) + shift);
    };

    std::vector<uint8_t> out = data;
    // Apply newest-first so the earlier absolute offsets stay valid.
    for (size_t index = splices.size(); index-- > 0;) {
        const SpliceEditV2& splice = splices[index];
        if (splice.pos > out.size()) throw ParseError("structural edit: edit past end of save");
        if (splice.remove_bytes > 0) {
            if (splice.pos + splice.remove_bytes > out.size()) {
                throw ParseError("structural edit: removal past end of save");
            }
            out.erase(out.begin() + std::ptrdiff_t(splice.pos),
                      out.begin() + std::ptrdiff_t(splice.pos + splice.remove_bytes));
        }
        if (!splice.bytes.empty()) {
            out.insert(out.begin() + std::ptrdiff_t(splice.pos), splice.bytes.begin(), splice.bytes.end());
        }
    }
    // Rebase every integrity marker of the world payload.
    const std::vector<MarkerSpan> markers =
        scan_integrity_markers(data, state.world_start, state.world_end, state.marker_bias);
    for (const MarkerSpan& marker : markers) {
        const size_t new_pos = shift_of(marker.pos);
        int64_t added = 0;
        for (const SpliceEditV2& splice : splices) {
            if (splice.pos > marker.pos && splice.pos < marker.pos + size_t(marker.range)) {
                added += int64_t(splice.bytes.size()) - int64_t(splice.remove_bytes);
            }
        }
        const int64_t new_range = int64_t(marker.range) + added;
        if (new_range < 8) throw ParseError("structural edit: marker range would become invalid");
        write_u32_at(out, new_pos, uint32_t(int64_t(new_pos) - int64_t(state.marker_bias)));
        write_u32_at(out, new_pos + 4, uint32_t(int32_t(new_range)));
    }
    for (const BytePatchV2& patch : patches) {
        const size_t pos = shift_of(patch.pos);
        if (patch.width == 8) {
            write_u64_at(out, pos, patch.value);
        }
        else if (patch.width == 4) {
            write_u32_at(out, pos, uint32_t(patch.value));
        }
        else {
            write_byte_at(out, pos, uint8_t(patch.value));
        }
    }
    (void)total_delta;
    return out;
}

// Resolve the points a trait edit should store: an explicit positive `points`
// value always wins; otherwise the edit's `level` is converted through the
// thresholds parsed from export_descr_character_traits.txt (the save itself
// stores points, never a level).
int32_t trait_points_for_edit(const CampaignState& state, const TraitEdit& trait, const std::string& where) {
    if (trait.id < 0) throw ParseError(where + ": trait id must be >= 0");
    if (trait.points > 0) return trait.points;
    if (size_t(trait.id) >= state.data_tables.trait_thresholds.size()) {
        throw ParseError(where + ": setting trait " + std::to_string(trait.id) +
                         " by level needs data_dir with export_descr_character_traits.txt "
                         "(or set points explicitly)");
    }
    const std::vector<int32_t>& thresholds = state.data_tables.trait_thresholds[size_t(trait.id)];
    if (trait.level < 0 || size_t(trait.level) >= thresholds.size()) {
        throw ParseError(where + ": trait " + std::to_string(trait.id) + " level " +
                         std::to_string(trait.level) + " is out of range 0.." +
                         std::to_string(thresholds.size() - 1));
    }
    return thresholds[size_t(trait.level)];
}

std::string character_where(const CharacterEditV2& edit) {
    return "character " + std::to_string(edit.faction_index) + ":" +
           std::to_string(edit.character_index);
}

// Builds the trait list edits (remove entries / append entries) for one
// character. Replacing points or a level of an existing trait is a fixed-width
// patch and happens later.
void build_trait_splices(const CampaignState& state, const CharacterEditV2& edit,
                         const CharacterState& character, std::vector<SpliceEditV2>& splices,
                         std::vector<BytePatchV2>& patches) {
    const std::string where = character_where(edit);
    struct Entry {
        int32_t id = -1;
        int32_t points = 0;
        int32_t original = -1;  // index into character.traits, -1 for appended
    };
    std::vector<Entry> entries;
    for (size_t i = 0; i < character.traits.size(); ++i) {
        entries.push_back({character.traits[i].id, character.traits[i].points, int32_t(i)});
    }
    for (const TraitEdit& trait_edit : edit.traits) {
        if (trait_edit.id < 0) throw ParseError(where + ": trait id must be >= 0");
        auto found = std::find_if(entries.begin(), entries.end(),
                                  [&](const Entry& entry) { return entry.id == trait_edit.id; });
        if (trait_edit.remove) {
            if (found == entries.end()) {
                throw ParseError(where + ": trait id " + std::to_string(trait_edit.id) +
                                 " is not present on this character");
            }
            entries.erase(found);
            continue;
        }
        const int32_t points = trait_points_for_edit(state, trait_edit, where);
        if (found != entries.end()) {
            found->points = points;
        }
        else {
            if (size_t(trait_edit.id) >= state.data_tables.traits.size()) {
                throw ParseError(where + ": adding trait id " + std::to_string(trait_edit.id) +
                                 " needs data_dir with export_descr_character_traits.txt");
            }
            Entry added;
            added.id = trait_edit.id;
            added.points = points;
            entries.push_back(added);
        }
    }
    // Removed originals.
    std::vector<bool> survived(character.traits.size(), false);
    for (const Entry& entry : entries) {
        if (entry.original >= 0) survived[size_t(entry.original)] = true;
    }
    for (size_t i = 0; i < character.traits.size(); ++i) {
        if (survived[i]) continue;
        SpliceEditV2 splice;
        splice.pos = character.traits[i].record_offset;
        splice.remove_bytes = 8;
        splices.push_back(splice);
    }
    // Appended entries.
    std::vector<uint8_t> blob;
    for (const Entry& entry : entries) {
        if (entry.original >= 0) continue;
        append_u32_le(blob, uint32_t(entry.points));
        append_u32_le(blob, uint32_t(entry.id));
    }
    if (!blob.empty()) {
        if (character.trait_list_offset == 0) {
            throw ParseError(where + ": character has no character record; traits cannot be edited");
        }
        SpliceEditV2 splice;
        splice.pos = character.trait_list_offset + character.traits.size() * 8;
        splice.bytes = std::move(blob);
        splices.push_back(splice);
    }
    if (character.trait_count_offset == 0) {
        throw ParseError(where + ": character has no character record; traits cannot be edited");
    }
    if (entries.size() != character.traits.size()) {
        patches.push_back({character.trait_count_offset, uint64_t(entries.size()), 4});
    }
}

// Builds the ancillary list edits; entries are single int32 indexes.
void build_ancillary_splices(const CampaignState& state, const CharacterEditV2& edit,
                             const CharacterState& character, std::vector<SpliceEditV2>& splices,
                             std::vector<BytePatchV2>& patches) {
    const std::string where = character_where(edit);
    struct Entry {
        int32_t id = -1;
        int32_t original = -1;
    };
    std::vector<Entry> entries;
    for (size_t i = 0; i < character.ancillaries.size(); ++i) {
        entries.push_back({character.ancillaries[i].id, int32_t(i)});
    }
    for (const AncillaryEdit& ancillary_edit : edit.ancillaries) {
        if (ancillary_edit.id < 0) throw ParseError(where + ": ancillary id must be >= 0");
        auto found = std::find_if(entries.begin(), entries.end(),
                                  [&](const Entry& entry) { return entry.id == ancillary_edit.id; });
        if (ancillary_edit.remove) {
            if (found == entries.end()) {
                throw ParseError(where + ": ancillary id " + std::to_string(ancillary_edit.id) +
                                 " is not present on this character");
            }
            entries.erase(found);
            continue;
        }
        if (found == entries.end()) {
            if (!state.data_tables.ancillaries.empty() &&
                size_t(ancillary_edit.id) >= state.data_tables.ancillaries.size()) {
                throw ParseError(where + ": ancillary id " + std::to_string(ancillary_edit.id) +
                                 " is outside export_descr_ancillaries.txt");
            }
            entries.push_back({ancillary_edit.id, -1});
        }
    }
    std::vector<bool> survived(character.ancillaries.size(), false);
    for (const Entry& entry : entries) {
        if (entry.original >= 0) survived[size_t(entry.original)] = true;
    }
    for (size_t i = 0; i < character.ancillaries.size(); ++i) {
        if (survived[i]) continue;
        SpliceEditV2 splice;
        splice.pos = character.ancillaries[i].record_offset;
        splice.remove_bytes = 4;
        splices.push_back(splice);
    }
    std::vector<uint8_t> blob;
    for (const Entry& entry : entries) {
        if (entry.original >= 0) continue;
        append_u32_le(blob, uint32_t(entry.id));
    }
    if (!blob.empty()) {
        if (character.ancillary_list_offset == 0) {
            throw ParseError(where + ": character has no character record; ancillaries cannot be edited");
        }
        SpliceEditV2 splice;
        splice.pos = character.ancillary_list_offset + character.ancillaries.size() * 4;
        splice.bytes = std::move(blob);
        splices.push_back(splice);
    }
    if (character.ancillary_count_offset == 0) {
        throw ParseError(where + ": character has no character record; ancillaries cannot be edited");
    }
    if (entries.size() != character.ancillaries.size()) {
        patches.push_back({character.ancillary_count_offset, uint64_t(entries.size()), 4});
    }
}

// A fixed unit count is stored twice: m_num_soldiers_perm at marker+56 and the
// soldier-persistent array length after the officer slots. SOLDIER_PERSISTENT
// v4 is the full 8-byte struct per soldier, so growing/shrinking the unit means splicing that
// array at its end; the two count words then stay consistent for the engine's
// load-time cross-check.
struct UnitLayout {
    size_t starting_soldiers_word = 0;
    size_t num_soldiers_perm_word = 0;
    size_t num_soldiers_word = 0;
    size_t soldier_array_start = 0;
    int32_t count = 0;
};

UnitLayout locate_unit_layout(const std::vector<uint8_t>& data, const UnitState& unit) {
    UnitLayout layout;
    if (unit.record_offset == 0 || unit.record_size < 64) {
        throw ParseError("unit edit: unit record offsets are not known");
    }
    const size_t block_end = unit.record_offset + size_t(unit.record_size);
    size_t pos = unit.record_offset + 8;
    pos += 8 * 3;  // this, army, retraining-settlement pointers
    pos += 8;      // rations + experience
    pos += 8;      // named-general pointer
    pos += 4;      // movement points
    layout.starting_soldiers_word = pos;
    pos += 4;
    layout.num_soldiers_perm_word = pos;
    layout.count = int32_t(read_u32_at(data, pos));
    pos += 4;
    pos += 1;  // hired-mercenary bool
    for (int officer = 0; officer < 3; ++officer) {
        if (pos + 1 > block_end) throw ParseError("unit edit: officer slots past unit block");
        const uint8_t present = data[pos++];
        if (present > 1) throw ParseError("unit edit: officer flag is not a bool");
        if (present) pos += 6 + 8;  // SOLDIER_PERSISTENT v4 + CHARACTER_RECORD pointer
    }
    layout.num_soldiers_word = pos;
    const uint32_t saved_soldiers = read_u32_at(data, pos);
    layout.soldier_array_start = pos + 4;
    if (int32_t(saved_soldiers) != layout.count) {
        throw ParseError("unit edit: saved soldier-array length disagrees with the unit count");
    }
    if (layout.soldier_array_start + size_t(layout.count) * 8 > block_end) {
        throw ParseError("unit edit: soldier array extends past the unit block");
    }
    return layout;
}

void build_unit_splices(const std::vector<uint8_t>& data, const CampaignState& state, const ArmyEditV2& edit,
                        const ArmyState& army, std::vector<SpliceEditV2>& splices,
                        std::vector<BytePatchV2>& patches) {
    const std::string where = "army " + std::to_string(edit.faction_index) + ":" +
                              std::to_string(edit.army_index);
    if (state.soldier_persistent_version != 4) {
        throw ParseError("unit edits need SOLDIER_PERSISTENT version 4 (this save declares " +
                         std::to_string(state.soldier_persistent_version) + ")");
    }
    std::vector<int32_t> seen_ids;
    for (const UnitEdit& unit_edit : edit.units) {
        if (unit_edit.id < 0) throw ParseError(where + ": unit id must be >= 0");
        if (unit_edit.remove) {
            throw ParseError(where + ": removing units is not supported by the offline editor");
        }
        if (std::find(seen_ids.begin(), seen_ids.end(), unit_edit.id) != seen_ids.end()) {
            throw ParseError(where + ": duplicate edit for unit id " + std::to_string(unit_edit.id));
        }
        seen_ids.push_back(unit_edit.id);
        if (unit_edit.count == 0) continue;  // count not requested
        if (unit_edit.count < 1 || unit_edit.count > 1024) {
            throw ParseError(where + ": unit count must be 1..1024");
        }
        const UnitState* unit = nullptr;
        for (const UnitState& candidate : army.unit_details) {
            if (candidate.id == unit_edit.id) {
                unit = &candidate;
                break;
            }
        }
        // Without a data dir the reported id is -1; fall back to matching the
        // requested id as a position index into the unit list.
        if (unit == nullptr && state.data_tables.units.empty() && size_t(unit_edit.id) < army.unit_details.size()) {
            unit = &army.unit_details[size_t(unit_edit.id)];
        }
        if (unit == nullptr) {
            throw ParseError(where + ": no unit with id " + std::to_string(unit_edit.id) + " in this army");
        }
        const UnitLayout layout = locate_unit_layout(data, *unit);
        const int32_t delta = unit_edit.count - layout.count;
        if (delta == 0) continue;
        // Grow appends after the last soldier; shrink removes the trailing
        // soldiers, so the splice always starts at the smaller of the counts.
        const int32_t keep = std::min<int32_t>(layout.count, unit_edit.count);
        const size_t splice_pos = layout.soldier_array_start + size_t(keep) * 8;
        SpliceEditV2 splice;
        splice.pos = splice_pos;
        if (delta > 0) {
            std::vector<uint8_t> last;
            if (layout.count > 0) {
                last.assign(data.begin() + std::ptrdiff_t(layout.soldier_array_start + size_t(layout.count - 1) * 8),
                            data.begin() + std::ptrdiff_t(layout.soldier_array_start + size_t(layout.count) * 8));
            }
            else {
                last.assign(8, 0);
            }
            for (int32_t i = 0; i < delta; ++i) splice.bytes.insert(splice.bytes.end(), last.begin(), last.end());
        }
        else {
            splice.remove_bytes = size_t(-delta) * 8;
        }
        splices.push_back(splice);
        patches.push_back({layout.num_soldiers_perm_word, uint64_t(uint32_t(unit_edit.count)), 4});
        patches.push_back({layout.num_soldiers_word, uint64_t(uint32_t(unit_edit.count)), 4});
        const uint32_t starting = read_u32_at(data, layout.starting_soldiers_word);
        if (starting > uint32_t(unit_edit.count)) {
            patches.push_back({layout.starting_soldiers_word, uint64_t(uint32_t(unit_edit.count)), 4});
        }
    }
}

// Building add: synthesise a BUILDING v2 block. The save stores the building
// type as the RESOURCE_ID description name, then a marker block whose size
// depends on the description's plugin slot count and on the engine's
// num_factions() (spy-data array). A unique saved pointer is minted (nothing
// references buildings by pointer, the list is positional).
uint64_t unique_saved_pointer(const std::vector<uint8_t>& data, size_t begin, size_t end, uint64_t seed) {
    const auto present = [&](uint64_t value) -> bool {
        for (size_t pos = begin; pos + 8 <= end; pos += 4) {
            uint64_t candidate = 0;
            for (int i = 0; i < 8; ++i) candidate |= uint64_t(data[pos + size_t(i)]) << (8 * i);
            if (candidate == value) return true;
        }
        return false;
    };
    uint64_t value = seed;
    for (int attempt = 0; attempt < 100000; ++attempt, value += 8) {
        if (!present(value)) return value;
    }
    throw ParseError("building add: could not mint a unique saved pointer");
}

std::vector<uint8_t> build_building_block(const CampaignState& state, int32_t building_id, uint32_t level,
                                          int32_t faction_creator, uint64_t saved_pointer, size_t relative_offset) {
    if (size_t(building_id) >= state.data_tables.buildings.size()) {
        throw ParseError("building add: building id is outside export_descr_buildings.txt");
    }
    const uint32_t plugins = size_t(building_id) < state.data_tables.building_plugins.size()
                                 ? state.data_tables.building_plugins[size_t(building_id)]
                                 : 0;
    const uint32_t num_factions = state.saved_num_factions;
    if (num_factions == 0) throw ParseError("building add: engine faction count is not known");
    if (plugins > 8) throw ParseError("building add: implausible plugin slot count");
    std::vector<uint8_t> block;
    append_u32_le(block, 0);  // marker start placeholder
    const uint32_t block_size = uint32_t(29 + 2 * plugins + num_factions);
    append_u32_le(block, block_size);
    append_u64_le(block, saved_pointer);
    block.push_back(uint8_t(level));  // m_level (card8)
    append_u32_le(block, plugins);
    for (uint32_t p = 0; p < plugins; ++p) {
        block.push_back(0xFF);  // plugin level int8(-1)
        block.push_back(0x00);  // plugin creator card8
    }
    append_u32_le(block, uint32_t(faction_creator));
    append_u32_le(block, 100);  // m_health_percent
    for (uint32_t f = 0; f < num_factions; ++f) block.push_back(0xFF);  // m_spy_data int8(-1)
    (void)relative_offset;
    return block;
}

void build_settlement_splices(const std::vector<uint8_t>& data, const CampaignState& state,
                              const CampaignEditV2& edit, std::vector<SpliceEditV2>& splices,
                              std::vector<BytePatchV2>& patches) {
    for (const SettlementEditV2& settlement_edit : edit.settlements) {
        if (settlement_edit.buildings.empty()) continue;
        if (settlement_edit.index >= state.settlements.size()) {
            throw ParseError("settlement edit: index out of range");
        }
        const SettlementState& settlement = state.settlements[settlement_edit.index];
        const std::string where = "settlement " + std::to_string(settlement_edit.index);
        if (settlement.buildings_offset == 0) {
            throw ParseError(where + ": building list was not parsed; cannot edit buildings");
        }
        if (settlement.construction_queue_count != 0 || settlement.recruitment_queue_count != 0 ||
            settlement.building_damage_count != 0) {
            throw ParseError(where + ": building add/remove is refused while the settlement has a "
                                     "construction/recruitment queue or building damage entries");
        }
        struct BuildingEntry {
            int32_t id = -1;
            int32_t level = 0;
            size_t name_offset = 0;
            int32_t name_size = 0;
            size_t record_offset = 0;
            int32_t record_size = 0;
            int32_t original = -1;
        };
        std::vector<BuildingEntry> entries;
        for (size_t i = 0; i < settlement.buildings.size(); ++i) {
            const BuildingState& building = settlement.buildings[i];
            entries.push_back({building.id, building.level, building.name_offset, building.name_size,
                               building.record_offset, building.record_size, int32_t(i)});
        }
        std::vector<int32_t> touched;
        for (const BuildingEdit& building_edit : settlement_edit.buildings) {
            if (building_edit.id < 0) {
                throw ParseError(where + ": building edits need data_dir with export_descr_buildings.txt "
                                         "(the save only stores the building name)");
            }
            if (std::find(touched.begin(), touched.end(), building_edit.id) != touched.end()) {
                throw ParseError(where + ": duplicate edit for building id " +
                                 std::to_string(building_edit.id));
            }
            touched.push_back(building_edit.id);
            auto found = std::find_if(entries.begin(), entries.end(),
                                      [&](const BuildingEntry& entry) { return entry.id == building_edit.id; });
            if (building_edit.remove) {
                if (found == entries.end()) {
                    throw ParseError(where + ": no building with id " + std::to_string(building_edit.id));
                }
                entries.erase(found);
                continue;
            }
            // Validate the level against the data table when available.
            if (!state.data_tables.building_levels.empty() &&
                size_t(building_edit.id) < state.data_tables.building_levels.size()) {
                const size_t levels = state.data_tables.building_levels[size_t(building_edit.id)].size();
                if (levels > 0 && (building_edit.level < 0 || size_t(building_edit.level) >= levels)) {
                    throw ParseError(where + ": building " + std::to_string(building_edit.id) + " level " +
                                     std::to_string(building_edit.level) + " is out of range 0.." +
                                     std::to_string(levels - 1));
                }
            }
            else if (building_edit.level < 0 || building_edit.level > 63) {
                throw ParseError(where + ": building level out of range");
            }
            if (found != entries.end()) {
                found->level = building_edit.level;  // fixed-width patch later
            }
            else {
                if (state.saved_num_factions == 0) {
                    throw ParseError(where + ": building add: engine faction count is not known");
                }
                BuildingEntry added;
                added.id = building_edit.id;
                added.level = building_edit.level;
                entries.push_back(added);
            }
        }
        // Structurally remove original buildings no longer present.
        std::vector<bool> survived(settlement.buildings.size(), false);
        for (const BuildingEntry& entry : entries) {
            if (entry.original >= 0) survived[size_t(entry.original)] = true;
        }
        for (size_t i = 0; i < settlement.buildings.size(); ++i) {
            if (survived[i]) continue;
            SpliceEditV2 splice;
            splice.pos = settlement.buildings[i].name_offset;
            splice.remove_bytes = size_t(settlement.buildings[i].name_size) +
                                  size_t(settlement.buildings[i].record_size);
            splices.push_back(splice);
        }
        // Structurally append new buildings after the last existing one.
        size_t list_end = settlement.buildings_offset + 4;
        for (const BuildingState& building : settlement.buildings) {
            list_end += size_t(building.name_size) + size_t(building.record_size);
        }
        std::vector<uint8_t> blob;
        std::vector<size_t> marker_offsets;
        uint64_t pointer_seed = 0x000003A000000001ull;
        const int32_t creator = settlement.owner_faction_type;
        for (const BuildingEntry& entry : entries) {
            if (entry.original >= 0) continue;
            const std::string& name = state.data_tables.buildings[size_t(entry.id)];
            append_card16_bytes(blob, name + std::string(1, '\0'));
            marker_offsets.push_back(blob.size());
            const uint64_t pointer = unique_saved_pointer(data, state.world_start, state.world_end, pointer_seed);
            pointer_seed = pointer + 0x1000;
            const std::vector<uint8_t> block =
                build_building_block(state, entry.id, uint32_t(entry.level), creator, pointer, blob.size());
            blob.insert(blob.end(), block.begin(), block.end());
        }
        if (!blob.empty()) {
            SpliceEditV2 splice;
            splice.pos = list_end;
            splice.bytes = std::move(blob);
            splice.inserted_markers = marker_offsets;
            splices.push_back(splice);
        }
        if (entries.size() != settlement.buildings.size()) {
            patches.push_back({settlement.buildings_offset, uint64_t(entries.size()), 4});
        }
    }
}

void build_structural_edits(const std::vector<uint8_t>& data, const CampaignState& state,
                            const CampaignEditV2& edit, std::vector<SpliceEditV2>& splices,
                            std::vector<BytePatchV2>& patches) {
    if (edit.set_turns_per_year) {
        const int32_t next = edit.turns_per_year;
        if (next < 1 || next > 32) throw ParseError("turns_per_year must be 1..32");
        if (state.turns_per_year_offset == 0 || state.season_sequence_offset == 0) {
            throw ParseError("turns_per_year edit: calendar offsets are not known");
        }
        if (state.turn_in_year >= next) {
            throw ParseError("turns_per_year edit: the current turn-in-year (" +
                             std::to_string(state.turn_in_year) + ") must stay below turns_per_year");
        }
        const int32_t delta = next - state.turns_per_year;
        if (delta > 0) {
            SpliceEditV2 splice;
            splice.pos = state.season_sequence_offset + size_t(state.turns_per_year) * 4;
            splice.bytes.assign(size_t(delta) * 4, 0);  // new seasons use the first wire code
            splices.push_back(splice);
        }
        else if (delta < 0) {
            SpliceEditV2 splice;
            splice.pos = state.season_sequence_offset + size_t(next) * 4;
            splice.remove_bytes = size_t(-delta) * 4;
            splices.push_back(splice);
        }
        patches.push_back({state.turns_per_year_offset, uint64_t(uint32_t(next)), 4});
    }
    for (const CharacterEditV2& character_edit : edit.characters) {
        if (character_edit.faction_index >= state.factions.size()) {
            throw ParseError("character edit: faction index out of range");
        }
        const FactionState& faction = state.factions[character_edit.faction_index];
        if (character_edit.character_index >= faction.characters.size()) {
            throw ParseError("character edit: character index out of range");
        }
        const CharacterState& character = faction.characters[character_edit.character_index];
        if (!character_edit.traits.empty()) build_trait_splices(state, character_edit, character, splices, patches);
        if (!character_edit.ancillaries.empty()) {
            build_ancillary_splices(state, character_edit, character, splices, patches);
        }
    }
    for (const ArmyEditV2& army_edit : edit.armies) {
        if (army_edit.faction_index >= state.factions.size()) {
            throw ParseError("army edit: faction index out of range");
        }
        const FactionState& faction = state.factions[army_edit.faction_index];
        if (army_edit.army_index >= faction.armies.size()) {
            throw ParseError("army edit: army index out of range");
        }
        if (!army_edit.units.empty()) {
            build_unit_splices(data, state, army_edit, faction.armies[army_edit.army_index], splices, patches);
        }
    }
    build_settlement_splices(data, state, edit, splices, patches);
}

// ---- fixed-width phase ----------------------------------------------------

// The re-parsed state used between the structural and fixed phases comes from
// read_campaign (v1), which leaves data-table indexes at -1; the building name
// string is always saved, so resolve the id from the original data tables.
int32_t resolved_building_id(const CampaignState& original, const BuildingState& building) {
    if (building.id >= 0) return building.id;
    for (size_t i = 0; i < original.data_tables.buildings.size(); ++i) {
        if (original.data_tables.buildings[i] == building.name) return int32_t(i);
    }
    return -1;
}

void apply_fixed_edits(std::vector<uint8_t>& out, const CampaignState& original, const CampaignState& current,
                       const CampaignEditV2& edit) {
    for (const FactionEditV2& faction_edit : edit.factions) {
        if (faction_edit.index >= current.factions.size()) throw ParseError("faction edit: index out of range");
        const FactionState& faction = current.factions[faction_edit.index];
        if (faction_edit.set_gold) write_u32_at(out, faction.treasury_offset, uint32_t(faction_edit.gold));
        if (faction_edit.set_status) write_u32_at(out, faction.status_offset, uint32_t(faction_edit.status));
    }
    if (edit.set_turn) {
        write_u32_at(out, current.turn_number_offset, edit.turn);
        if (current.data_checksum_simple) {
            write_u32_at(out, current.data_checksum_offset, current.rand1 + current.rand2 + edit.turn);
        }
    }
    if (edit.set_year) {
        uint32_t bits = 0;
        std::memcpy(&bits, &edit.year_value, sizeof(bits));
        write_u32_at(out, current.year_offset, bits);
    }
    if (edit.set_season) write_u32_at(out, current.season_offset, uint32_t(edit.season_value));

    for (const SettlementEditV2& settlement_edit : edit.settlements) {
        if (settlement_edit.index >= current.settlements.size()) {
            throw ParseError("settlement edit: index out of range");
        }
        const SettlementState& settlement = current.settlements[settlement_edit.index];
        if (settlement_edit.set_population) {
            if (settlement_edit.population < 0 || settlement_edit.population > 1000000000) {
                throw ParseError("settlement edit: population out of range");
            }
            if (settlement.population_offset == 0) {
                throw ParseError("settlement edit: population offset is not known for this settlement");
            }
            write_u32_at(out, settlement.population_offset, uint32_t(settlement_edit.population));
        }
        const bool target_castle = settlement_edit.set_castle ? settlement_edit.castle : settlement.castle;
        const int32_t target_level = settlement_edit.set_level ? settlement_edit.level : settlement.level;
        if (settlement_edit.set_level && (target_level < 0 || target_level > 5)) {
            throw ParseError("settlement edit: level out of range 0..5");
        }
        if (target_castle && target_level > 4) {
            throw ParseError("settlement edit: a castle cannot be level 5");
        }
        if (settlement_edit.set_level || settlement_edit.set_castle) {
            if (settlement.level_offset == 0 || settlement.castle_offset == 0 ||
                settlement.header_level_offset == 0) {
                throw ParseError("settlement edit: level/castle offsets are not known for this settlement");
            }
            write_u32_at(out, settlement.header_level_offset, uint32_t(target_level));
            write_byte_at(out, settlement.header_castle_offset, target_castle ? 1 : 0);
            write_u32_at(out, settlement.level_offset, uint32_t(target_level));
            write_byte_at(out, settlement.castle_offset, target_castle ? 1 : 0);
        }
        for (const BuildingEdit& building_edit : settlement_edit.buildings) {
            if (building_edit.remove) continue;
            const BuildingState* building = nullptr;
            for (const BuildingState& candidate : settlement.buildings) {
                if (resolved_building_id(original, candidate) == building_edit.id) {
                    building = &candidate;
                    break;
                }
            }
            if (building == nullptr) continue;  // newly appended; already written correctly
            const int32_t data_id = resolved_building_id(original, *building);
            if (!original.data_tables.building_levels.empty() && data_id >= 0 &&
                size_t(data_id) < original.data_tables.building_levels.size()) {
                const size_t levels = original.data_tables.building_levels[size_t(data_id)].size();
                if (levels > 0 && (building_edit.level < 0 || size_t(building_edit.level) >= levels)) {
                    throw ParseError("settlement edit: building level out of range");
                }
            }
            if (building->record_offset == 0) {
                throw ParseError("settlement edit: building record offset is not known");
            }
            write_byte_at(out, building->record_offset + 16, uint8_t(building_edit.level));
        }
    }

    for (const CharacterEditV2& character_edit : edit.characters) {
        if (character_edit.faction_index >= current.factions.size()) {
            throw ParseError("character edit: faction index out of range");
        }
        const FactionState& faction = current.factions[character_edit.faction_index];
        if (character_edit.character_index >= faction.characters.size()) {
            throw ParseError("character edit: character index out of range");
        }
        const CharacterState& character = faction.characters[character_edit.character_index];
        const std::string where = character_where(character_edit);
        if (character_edit.set_age) {
            if (character.age_offset == 0) throw ParseError(where + ": age offset unknown");
            if (character_edit.age < 0 || character_edit.age > 200) {
                throw ParseError(where + ": age must be 0..200");
            }
            write_u32_at(out, character.age_offset, uint32_t(character_edit.age));
        }
        if (character_edit.set_position) {
            if (!character.has_position) throw ParseError(where + ": position not parsed");
            if (character_edit.sx < 0 || character_edit.sy < 0 || character_edit.sx > 2000 ||
                character_edit.sy > 2000) {
                throw ParseError(where + ": position out of range");
            }
            if (character.has_army) {
                for (const SettlementState& settlement : current.settlements) {
                    if (settlement.has_tile && settlement.tile_x == character_edit.sx &&
                        settlement.tile_y == character_edit.sy) {
                        throw ParseError(where + ": target tile is settlement '" + settlement.name +
                                         "'. The engine requires an army general on a settlement tile to be part "
                                         "of that settlement's garrison state, which the offline editor does not "
                                         "rewrite; pick a field tile instead.");
                    }
                }
            }
            write_u32_at(out, character.sx_offset, uint32_t(character_edit.sx));
            write_u32_at(out, character.sy_offset, uint32_t(character_edit.sy));
        }
        for (const TraitEdit& trait_edit : character_edit.traits) {
            if (trait_edit.remove) continue;
            const TraitState* trait = nullptr;
            for (const TraitState& candidate : character.traits) {
                if (candidate.id == trait_edit.id) {
                    trait = &candidate;
                    break;
                }
            }
            if (trait == nullptr) continue;  // appended by the structural phase with the right points
            const int32_t points = trait_points_for_edit(original, trait_edit, where);
            if (trait->record_offset == 0) throw ParseError(where + ": trait record offset unknown");
            write_u32_at(out, trait->record_offset, uint32_t(points));
        }
    }
}

}  // namespace

std::vector<uint8_t> apply_campaign_edits_v2(const std::vector<uint8_t>& data, const CampaignState& state,
                                             const CampaignEditV2& edit) {
    if (!campaign_is_editable(state)) {
        const std::string reason = !state.edition_known
                                       ? "unregistered class-version set is read-only"
                                       : state.unsupported_reason.empty()
                                             ? "this class version is read-only until its edit writer is validated"
                                             : state.unsupported_reason;
        throw ParseError("campaign state not editable: " + reason);
    }
    require_current_m2_fixed_width_edit(state, edit);
    std::vector<SpliceEditV2> splices;
    std::vector<BytePatchV2> patches;
    build_structural_edits(data, state, edit, splices, patches);
    std::vector<uint8_t> out = data;
    CampaignState current = state;
    if (!splices.empty() || !patches.empty()) {
        out = apply_structural_edits(data, state, std::move(splices), std::move(patches));
        const SaveHeader header = parse_save(out);
        CampaignState reparsed = read_campaign(out, header);
        if (!reparsed.supported) {
            throw ParseError("save failed to re-parse after the structural edit: " + reparsed.unsupported_reason);
        }
        current = std::move(reparsed);
    }
    // Settlement ownership transfer keeps its own splice+marker-rebase path.
    std::vector<std::pair<uint32_t, int32_t>> transfers;
    for (const SettlementEditV2& settlement_edit : edit.settlements) {
        if (settlement_edit.set_owner) transfers.emplace_back(settlement_edit.index, settlement_edit.owner);
    }
    if (!transfers.empty()) {
        out = apply_settlement_ownership_transfers(out, current, transfers);
        const SaveHeader header = parse_save(out);
        CampaignState reparsed = read_campaign(out, header);
        if (!reparsed.supported) {
            throw ParseError("save failed to re-parse after ownership transfer: " + reparsed.unsupported_reason);
        }
        current = std::move(reparsed);
    }
    apply_fixed_edits(out, state, current, edit);
    if (current.checksum.present) {
        WorldChecksumInfo info = current.checksum;
        if (edit.set_turn) info.seed = current.rand2 + current.rand3 + edit.turn;
        update_world_checksum(out, info);
    }
    return out;
}

}  // namespace savedit

