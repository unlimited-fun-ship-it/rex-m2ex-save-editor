// REX/RTW diplomacy read model.
//
// REX uses the legacy single-word integrity marker, so the M2EX marker-range
// locator cannot find the diplomacy block. The REX world walker
// (world_rex.cpp) has already walked the managers section and records its
// bounds and counts; this module re-walks the managers from
// rex.managers_start to the DIPLOMACY_MANAGER block and validates the walk
// against every count the REX state exposes plus rex.managers_end.
//
// Engine source: src/game_rtw/world.cpp (manager order + marker placement),
// src/game_rtw/faction_diplomacy.cpp (DIPLOMACY_MANAGER::write: count, then
// count^2 DIPLOMATIC_ATTITUDE, then count FACTION_MASK forever wars for
// WORLD >= 35), src/game_rtw/diplomatic_attitude.cpp (v3 layout: no marriage
// matrix, aggression_level in place of M2EX's faction_standing, no ceasefire
// counter, is_client from v3), src/game_rtw/resources.cpp, landmarks/roads in
// the same world save order as world_rex.cpp.

#include "diplomacy.hpp"

#include "stream.hpp"
#include "world_rex.hpp"

#include <algorithm>
#include <cstdint>
#include <sstream>

namespace savedit {
namespace {

// save_integrity_marker in the RTW tree: card32 absolute file position.
void read_legacy_marker(SaveStream& stream, int32_t bias, const char* what) {
    const size_t position = stream.tell();
    const uint32_t declared = stream.u32();
    if (int64_t(declared) + int64_t(bias) != int64_t(position)) {
        std::ostringstream out;
        out << "REX integrity marker desync in " << what << " at offset " << position
            << ": stored value " << declared << " != marker position";
        throw ParseError(out.str());
    }
}

}  // namespace

DiplomacyMatrix read_diplomacy_rex(const std::vector<uint8_t>& data, const SaveHeader& header,
                                   const RexWorldState& rex) {
    DiplomacyMatrix matrix;
    matrix.rex_layout = true;
    matrix.world_version = header.world_version;
    matrix.attitude_version = header.version_of("DIPLOMATIC_ATTITUDE");
    try {
        if (header.engine != EngineVariant::REX) {
            matrix.error = "REX diplomacy reader called for a non-REX save";
            return matrix;
        }
        if (!rex.supported) {
            matrix.error = "REX world walk did not succeed: " +
                           (rex.unsupported_reason.empty() ? std::string("unknown reason") : rex.unsupported_reason);
            return matrix;
        }
        if (header.world_version < 35 || header.world_version > 38) {
            matrix.error = "REX WORLD version " + std::to_string(header.world_version) +
                           " is outside the supported 35-38 range";
            return matrix;
        }
        if (rex.managers_start == 0 || rex.managers_end <= rex.managers_start) {
            matrix.error = "REX world state has no managers bounds";
            return matrix;
        }
        if (matrix.attitude_version < 2 || matrix.attitude_version > 3) {
            matrix.error = "REX DIPLOMATIC_ATTITUDE version " + std::to_string(matrix.attitude_version) +
                           " is not a 2-3 layout this reader understands";
            return matrix;
        }

        SaveStream stream(data, rex.managers_start, header.marker_bias);

        // EVENT_MANAGER::save_events. world_rex refuses EVENT_MANAGER < 3.
        const uint32_t event_version = header.version_of("EVENT_MANAGER");
        if (event_version < 3) {
            matrix.error = "REX EVENT_MANAGER version below 3 is not supported by this reader";
            return matrix;
        }
        const uint32_t events = stream.u32();
        if (events != rex.manager_event_count) {
            throw ParseError("REX event count mismatch while re-walking managers");
        }
        for (uint32_t i = 0; i < events; ++i) {
            stream.resource_id();  // category
            stream.resource_id();  // type
            stream.skip(8);        // STRATEGY_DATE
            const uint32_t positions = stream.u32();
            if (positions > 10000) throw ParseError("implausible event position count");
            stream.skip(size_t(positions) * 8);
            stream.u32();    // scale
            stream.u8();     // warning
            const uint32_t regions = stream.u32();
            if (regions > 10000) throw ParseError("implausible event region count");
            stream.skip(size_t(regions) * 4);
        }
        if (event_version >= 4) {
            const uint32_t counters = stream.u32();
            if (counters > 100000) throw ParseError("implausible event counter count");
            for (uint32_t i = 0; i < counters; ++i) {
                stream.resource_id();
                stream.i32();
            }
        }

        // RESOURCE_MANAGER: v3+ stores the resource type name (world_rex reads
        // it unconditionally; target REX saves are v3).
        if (header.version_of("RESOURCE_MANAGER") < 3) {
            matrix.error = "REX RESOURCE_MANAGER version below 3 is not supported by this reader";
            return matrix;
        }
        const uint32_t resources = stream.u32();
        if (resources != rex.manager_resource_count) {
            throw ParseError("REX resource count mismatch while re-walking managers");
        }
        for (uint32_t i = 0; i < resources; ++i) {
            stream.skip(12);       // RESOURCE_HEADER
            stream.resource_id();  // resource type name
            stream.pointer();      // saved this
            stream.i32();          // turns left
            stream.u8();           // render state
        }

        // LANDMARK_MANAGER.
        const uint32_t landmarks = stream.u32();
        if (landmarks != rex.manager_landmark_count) {
            throw ParseError("REX landmark count mismatch while re-walking managers");
        }
        const uint32_t landmark_version = header.version_of("LANDMARK_MANAGER");
        for (uint32_t i = 0; i < landmarks; ++i) {
            stream.resource_id();  // landmark description id
            stream.skip(8);        // STRATEGY_MAP_POSITION
            stream.pointer();      // owning faction
            if (landmark_version >= 3) {
                stream.f32();  // angle
                stream.i32();  // captured_by faction type
                stream.u32();  // captured turn
            }
        }

        // ROAD_MANAGER: count + ROAD records (marker-framed) + v3 road plan.
        const uint32_t roads = stream.u32();
        if (roads != rex.manager_road_count) {
            throw ParseError("REX road count mismatch while re-walking managers");
        }
        for (uint32_t i = 0; i < roads; ++i) {
            stream.pointer();  // saved this
            read_legacy_marker(stream, header.marker_bias, "road.begin");
            stream.i32();  // region 1
            stream.i32();  // region 2
            stream.u32();  // trade value
            stream.i32();  // resource id
            const uint32_t road_tiles = stream.u32();
            if (road_tiles > 1000000) throw ParseError("implausible road path length");
            stream.skip(size_t(road_tiles) * 8);
            const uint32_t unbuilt_tiles = stream.u32();
            if (unbuilt_tiles > 1000000) throw ParseError("implausible unbuilt road path length");
            stream.skip(size_t(unbuilt_tiles) * 8);
            stream.u8();   // truncated
            read_legacy_marker(stream, header.marker_bias, "road.end");
        }
        if (header.version_of("ROAD_MANAGER") >= 3) {
            const uint32_t links = stream.u32();
            if (links != rex.road_plan_links) {
                throw ParseError("REX road-plan link count mismatch while re-walking managers");
            }
            for (uint32_t i = 0; i < links; ++i) {
                stream.i32();  // region a
                stream.i32();  // region b
                const uint32_t tiles = stream.u32();
                if (tiles > 1000000) throw ParseError("implausible road-plan path length");
                stream.skip(size_t(tiles) * 4);
            }
        }

        // DIPLOMACY_MANAGER::write (RTW tree): no marriage matrix.
        matrix.marker_offset = stream.tell();
        const uint32_t nf = stream.u32();
        if (nf > 256) throw ParseError("implausible diplomacy faction count " + std::to_string(nf));
        if (nf != rex.manager_diplomacy_factions) {
            throw ParseError("REX diplomacy faction count mismatch while re-walking managers");
        }
        matrix.saved_faction_count = nf;
        matrix.attitudes.assign(nf, std::vector<DiplomacyAttitude>(nf));
        for (uint32_t i = 0; i < nf; ++i) {
            for (uint32_t j = 0; j < nf; ++j) {
                DiplomacyAttitude& attitude = matrix.attitudes[i][j];
                attitude.previous_stance_offset = stream.tell();
                attitude.previous_stance = stream.i32();
                attitude.current_stance_offset = stream.tell();
                attitude.current_stance = stream.i32();
                attitude.trade_rights = stream.u32();
                attitude.military_access = stream.u32();
                attitude.is_known = stream.boolean();
                attitude.last_diplomacy_result = stream.boolean();
                attitude.is_trustworthy = stream.boolean();
                attitude.is_protectorate = stream.boolean();
                attitude.aggression_level = stream.i32();
                attitude.protectorate_amount = stream.i32();
                attitude.total_duration_as_ally = stream.u32();
                attitude.total_duration_as_enemy = stream.u32();
                attitude.number_of_times_treaty_broken = stream.u32();
                attitude.number_of_assists = stream.u32();
                attitude.number_of_failures = stream.u32();
                attitude.number_of_empty_threats = stream.u32();
                attitude.number_of_valid_threats = stream.u32();
                attitude.military_escape_window = stream.i32();
                attitude.wins_in_battle = stream.u32();
                attitude.tribute_denari_per_turn = stream.i32();
                attitude.tribute_denari_num_turns = stream.i32();
                const uint32_t region_words = stream.u32();
                if (region_words > 256) throw ParseError("implausible diplomacy region-mask word count");
                attitude.regions_owned_before_war.resize(region_words);
                for (uint32_t w = 0; w < region_words; ++w) attitude.regions_owned_before_war[w] = stream.u32();
                attitude.last_diplomacy_meeting = stream.i32();
                attitude.diplomatic_success = stream.i32();
                attitude.diplomatic_balance = stream.i32();
                attitude.last_map_update = stream.i32();
                if (matrix.attitude_version >= 3) attitude.is_client = stream.boolean();
                // RTW has no agreed-ceasefire counter; keep the "not in a
                // ceasefire" sentinel so the shared view never invents one.
                attitude.num_turns_agreed_ceasefire = -1;
            }
        }
        matrix.forever_wars.assign(nf, {});
        if (header.world_version >= 35) {
            for (uint32_t i = 0; i < nf; ++i) {
                const uint32_t words = stream.u32();
                if (words > 64) throw ParseError("implausible forever-war mask word count " + std::to_string(words));
                matrix.forever_wars[i].resize(words);
                for (uint32_t w = 0; w < words; ++w) matrix.forever_wars[i][w] = stream.u32();
            }
        }
        matrix.marker_end = stream.tell();
        if (matrix.marker_end != rex.managers_end) {
            std::ostringstream out;
            out << "REX diplomacy re-walk ended at " << matrix.marker_end << " but the REX world walk says managers end at "
                << rex.managers_end;
            throw ParseError(out.str());
        }
        matrix.supported = true;
        matrix.parsed = true;
    }
    catch (const std::exception& error) {
        matrix.error = std::string("REX diplomacy: ") + error.what();
    }
    return matrix;
}

std::vector<DiplomacyFaction> diplomacy_factions_from_rex(const RexWorldState& rex,
                                                          const std::vector<std::string>& faction_names) {
    std::vector<DiplomacyFaction> factions;
    factions.reserve(rex.factions.size());
    for (const RexFaction& faction : rex.factions) {
        DiplomacyFaction info;
        info.type = faction.type;
        info.present = true;
        info.status = faction.status;
        if (faction.type >= 0 && size_t(faction.type) < faction_names.size() && !faction_names[size_t(faction.type)].empty()) {
            info.name = faction_names[size_t(faction.type)];
        }
        else if (!faction.faction_key.empty()) {
            info.name = faction.faction_key;
        }
        else {
            info.name = std::to_string(faction.type);
        }
        for (const RexPlayerData& player : rex.players) {
            if (player.faction_type == faction.type) info.player = true;
        }
        factions.push_back(info);
    }
    std::stable_sort(factions.begin(), factions.end(),
                     [](const DiplomacyFaction& a, const DiplomacyFaction& b) { return a.type < b.type; });
    return factions;
}

}  // namespace savedit
