#include "editions.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace savedit {
namespace {

using VersionMap = std::map<std::string, uint32_t>;
using EditionEntry = std::pair<const char*, uint32_t>;

// Tables are generated from work/phase1/edition-tables.json. Provenance:
//   M2EX 6 Nov 2026  Autosave_000_000.sav version table
//   M2EX 4 Dec 2026  engine tag rex-m2ex-2026-12-04-7c1e582c8; the
//                    WORLD_MAP_STREAMING_GAME_TILE class is declared through
//                    VERSION_DETAILS (value 2) rather than DEFINE_PERSISTENCE_VERSION
//   M2EX 25/26 Dec   current release fixture F-001b
//   REX WORLD 35     REX Gold Quicksave version table
//   REX 25/26 Dec    current release fixture F-006b
//   8/15/22/Pontus/24 Dec 2026 M2EX tables: exact class sets recovered from
//   m2sav 2026-12-25's schema/edition keys and confirmed by mutating a 6 Nov
//   class table and reading m2sav's edition label (see
//   work/phase1/historical-edition-tables.md). No real historical save body is
//   available yet, so these labels are header-table exact but their campaign
//   bodies remain unvalidated. WORLD 14 with the 22 Dec keys is not a named
//   m2sav edition (m2sav calls it unknown) and is deliberately not registered.
const EditionEntry kM2Base[] = {
    {"ACQUISITION_MISSION", 1u}, {"AI_CHEAT_MANAGER", 1u}, {"AI_FACTION_BASE", 1u}, {"AI_GLOBAL_PRODUCTION_CONTROLLER", 1u},
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 1u}, {"ANCILLARY_UNIT", 1u}, {"ARMY", 3u}, {"ASSASSINATION_MISSION", 1u},
    {"BUILDING", 2u}, {"BUILDING_CONSTRUCTION_ITEM", 1u}, {"CALENDER", 3u}, {"CHARACTER", 4u},
    {"CHARACTER_ACTION_DETAILS", 1u}, {"CHARACTER_DB", 1u}, {"CHARACTER_PATHS", 1u}, {"CHARACTER_RECORD", 14u},
    {"CULTURE_SAVE", 1u}, {"DENOUNCEMENT_MISSION", 1u}, {"DIPLOMATIC_ATTITUDE", 4u}, {"DIPLOMATIC_PROPOSITION", 3u},
    {"ECONOMICS_DATA", 1u}, {"EVENT_DETAILS", 4u}, {"EVENT_MANAGER", 1u}, {"FACTION", 16u},
    {"FACTION_ECONOMICS", 1u}, {"FAMOUS_BATTLE_DETAIL", 1u}, {"FAMOUS_BATTLE_SITE_MANAGER", 1u}, {"FOG_OF_WAR_TABLE", 5u},
    {"FORT", 3u}, {"FORT_MANAGER", 2u}, {"FORT_SHROUD", 1u}, {"GARRISON_RESIDENCE", 1u},
    {"GROUND_TILE", 1u}, {"HOLD_REGIONS", 3u}, {"HORDE", 1u}, {"HUMAN_PLAYER_DATA", 1u},
    {"JOURNAL_EVENT", 1u}, {"LEGION_DESCRIPTION", 1u}, {"LOG_EVENT", 1u}, {"MAP_REGIONS", 2u},
    {"MARRIAGE_MISSION", 1u}, {"MERCENARIES_POOL", 1u}, {"MERCENARY_DESCRIPTION", 1u}, {"MISSION", 6u},
    {"MISSION_FACTORY", 1u}, {"OFFICER", 1u}, {"OUTLIVE_FACTIONS", 2u}, {"PORT", 1u},
    {"PORT_MANAGER", 2u}, {"PORT_SHROUD", 1u}, {"POSITION", 1u}, {"RECRUITMENT_ITEM", 3u},
    {"RECRUITMENT_POOL", 1u}, {"RELIGION_SAVE", 1u}, {"RESOURCE", 1u}, {"RESOURCE_HEADER", 1u},
    {"RESOURCE_ID", 2u}, {"RESOURCE_MANAGER", 3u}, {"ROAD", 1u}, {"ROAD_MANAGER", 2u},
    {"SETTLEMENT", 5u}, {"SETTLEMENT_BUILDINGS", 1u}, {"SETTLEMENT_BUILDING_DAMAGE", 1u}, {"SETTLEMENT_HEADER", 1u},
    {"SETTLEMENT_MANAGER", 2u}, {"SETTLEMENT_MECHANICS", 2u}, {"SETTLEMENT_MECHANICS_STATS", 4u}, {"SETTLEMENT_SHROUD", 1u},
    {"SIEGE", 1u}, {"SIEGE_ENGINE_QUEUE_ITEM", 1u}, {"SOLDIER_PERSISTENT", 4u}, {"STRATEGY_DATE", 1u},
    {"STRATEGY_MAP", 3u}, {"STRATEGY_MAP_POSITION", 1u}, {"UNIT", 3u}, {"UNIT_ARTILLERY", 1u},
    {"UNIT_DB", 1u}, {"UNIT_SHIP", 1u}, {"WATCHTOWER", 1u}, {"WATCHTOWER_MANAGER", 2u},
    {"WATCHTOWER_SHROUD", 1u}, {"WIN_CONDITION", 1u}, {"WORLD", 13u}, {"WORLD_MAP", 1u},
    {"WORLD_MAP_PARAMETERS", 1u}, {"WORLD_MAP_STREAMING_GAME_TILE", 2u},
};
const EditionEntry kM2Dec4Overrides[] = {
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 2u}, {"ARMY", 4u}, {"RESOURCE_MANAGER", 5u}, {"SETTLEMENT_MECHANICS_STATS", 5u},
    {"UNIT", 4u},
};
const EditionEntry kM2Dec8Overrides[] = {
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 2u}, {"ARMY", 5u}, {"FACTION", 17u}, {"RESOURCE_MANAGER", 5u},
    {"SETTLEMENT_MECHANICS_STATS", 5u}, {"UNIT", 5u},
};
const EditionEntry kM2Dec15Overrides[] = {
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 2u}, {"ARMY", 5u}, {"CHARACTER_RECORD", 15u}, {"FACTION", 17u},
    {"RESOURCE_MANAGER", 5u}, {"SETTLEMENT_MECHANICS_STATS", 5u}, {"UNIT", 6u},
};
const EditionEntry kM2Dec22Overrides[] = {
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 2u}, {"ARMY", 5u}, {"CHARACTER_RECORD", 15u}, {"FACTION", 17u},
    {"RECRUITMENT_ITEM", 4u}, {"RESOURCE_MANAGER", 5u}, {"SETTLEMENT", 7u},
    {"SETTLEMENT_MECHANICS_STATS", 5u}, {"UNIT", 6u},
};
const EditionEntry kM2Pontus2Overrides[] = {
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 2u}, {"ARMY", 5u}, {"CHARACTER_RECORD", 15u}, {"FACTION", 17u},
    {"RECRUITMENT_ITEM", 4u}, {"RESOURCE_MANAGER", 5u}, {"SETTLEMENT", 7u},
    {"SETTLEMENT_MECHANICS_STATS", 5u}, {"UNIT", 6u}, {"WORLD", 15u},
};
const EditionEntry kM2Dec24Overrides[] = {
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 2u}, {"ARMY", 5u}, {"CHARACTER_RECORD", 15u}, {"FACTION", 17u},
    {"RECRUITMENT_ITEM", 4u}, {"RESOURCE_MANAGER", 5u}, {"ROAD_MANAGER", 3u}, {"SETTLEMENT", 7u},
    {"SETTLEMENT_MECHANICS_STATS", 5u}, {"UNIT", 6u}, {"WORLD", 15u},
};
const EditionEntry kM2CurrentOverrides[] = {
    {"AI_GLOBAL_STRATEGY_DIRECTOR", 2u}, {"ARMY", 5u}, {"CHARACTER", 5u}, {"CHARACTER_RECORD", 15u},
    {"ECONOMICS_DATA", 2u}, {"FACTION", 21u}, {"FORT", 4u}, {"GARRISON_RESIDENCE", 2u},
    {"RECRUITMENT_ITEM", 4u}, {"RESOURCE_MANAGER", 5u}, {"ROAD_MANAGER", 3u}, {"SETTLEMENT", 8u},
    {"SETTLEMENT_MECHANICS_STATS", 6u}, {"UNIT", 6u}, {"WORLD", 15u},
};
const EditionEntry kRexBase[] = {
    {"AI_SENATE_FACTION", 12u}, {"AI_SENATE_FACTION_DATA", 5u}, {"ANCILLARY_UNIT", 1u}, {"ANNEX_CITY_BUILDER", 1u},
    {"APPEASE_BUILDER", 1u}, {"ARMY", 4u}, {"ASSASSINATION_BUILDER", 2u}, {"ASSASSINATION_MISSION", 5u},
    {"ASSIST_FACTION_BUILDER", 1u}, {"ATTACK_OUTLAW_FACTION_BUILDER", 2u}, {"BLOCKADE_PORT_BUILDER", 3u}, {"BREAK_ALLIANCE_BUILDER", 2u},
    {"BROKER_PEACE_BUILDER", 1u}, {"BUILDING", 2u}, {"BUILDING_CONSTRUCTION_ITEM", 2u}, {"BUILD_ARMY_BUILDER", 1u},
    {"CALENDER", 4u}, {"CEASE_HOSTILITIES_BUILDER", 2u}, {"CHARACTER", 8u}, {"CHARACTER_ACTION_DETAILS", 4u},
    {"CHARACTER_DB", 1u}, {"CHARACTER_PATHS", 1u}, {"CHARACTER_RECORD", 19u}, {"CULTURE_SAVE", 1u},
    {"DECLARE_WAR_BUILDER", 2u}, {"DEMAND_SUICIDE_BUILDER", 1u}, {"DIPLOMATIC_ATTITUDE", 3u}, {"ECONOMICS_DATA", 3u},
    {"EVENT_DETAILS", 1u}, {"EVENT_MANAGER", 4u}, {"EXACT_TRIBUTE_BUILDER", 1u}, {"FACTION", 28u},
    {"FACTION_ECONOMICS", 1u}, {"FAMOUS_BATTLE_DETAIL", 3u}, {"FAMOUS_BATTLE_SITE_MANAGER", 1u}, {"FOG_OF_WAR_TABLE", 4u},
    {"FORT", 5u}, {"FORT_MANAGER", 2u}, {"FORT_SHROUD", 3u}, {"GET_MAP_INFO_BUILDER", 1u},
    {"GIVE_BACK_CITY_BUILDER", 1u}, {"GIVE_CASH_BUILDER", 1u}, {"GROUND_TILE", 1u}, {"HELP_PLAYER_BUILDER", 1u},
    {"HOLD_REGIONS", 1u}, {"HORDE", 5u}, {"HUMAN_PLAYER_DATA", 1u}, {"IMPERATOR", 1u},
    {"JOURNAL_EVENT", 1u}, {"LANDMARK_MANAGER", 3u}, {"LEAVE_REGION_BUILDER", 1u}, {"LEGION_DESCRIPTION", 1u},
    {"LOG_EVENT", 1u}, {"MAKE_ALLIANCE_BUILDER", 1u}, {"MAKE_TRADE_AGREEMENT_BUILDER", 1u}, {"MAP_REGIONS", 7u},
    {"MERCENARY_DESCRIPTION", 2u}, {"MISSION_HISTORY_ENTRY", 1u}, {"OFFICE", 1u}, {"OFFICER", 1u},
    {"OUTLIVE_FACTIONS", 2u}, {"POLITICAL_ASSASSINATION", 1u}, {"PORT", 4u}, {"PORT_MANAGER", 2u},
    {"PORT_SHROUD", 2u}, {"POSITION", 1u}, {"RECRUITMENT_ITEM", 5u}, {"RECRUITMENT_POOL", 1u},
    {"RELIGION_VERSION", 2u}, {"RESOURCE", 2u}, {"RESOURCE_HEADER", 1u}, {"RESOURCE_ID", 2u},
    {"RESOURCE_MANAGER", 3u}, {"ROAD", 2u}, {"ROAD_MANAGER", 2u}, {"SENATE_EVENT", 1u},
    {"SENATE_MISSION_IMPL", 2u}, {"SENATE_SERVICE_HISTORY", 1u}, {"SETTLEMENT", 12u}, {"SETTLEMENT_MANAGER", 2u},
    {"SETTLEMENT_MECHANICS_STATS", 7u}, {"SETTLEMENT_PLAN_PERSISTING", 1u}, {"SETTLEMENT_PLAN_SLOT_POSITION", 1u}, {"SETTLEMENT_SHROUD", 3u},
    {"SIEGE", 1u}, {"SIEGE_ENGINE_QUEUE_ITEM", 1u}, {"SOLDIER_PERSISTENT", 4u}, {"STRATEGY_DATE", 1u},
    {"STRATEGY_MAP", 7u}, {"STRATEGY_MAP_POSITION", 1u}, {"SUBJUGATE_BUILDER", 1u}, {"TAKE_CITY_BASE_BUILDER", 2u},
    {"TAKE_ROME", 2u}, {"UNIT", 5u}, {"UNIT_ARTILLERY", 1u}, {"UNIT_DB", 1u},
    {"UNIT_SHIP", 1u}, {"WATCHTOWER", 2u}, {"WATCHTOWER_MANAGER", 2u}, {"WATCHTOWER_SHROUD", 1u},
    {"WIN_CONDITION", 3u}, {"WONDER_SHROUD", 2u}, {"WORLD", 35u}, {"WORLD_MAP", 3u},
    {"WORLD_MAP_PARAMETERS", 3u}, {"WORLD_MAP_STREAMING_GAME_TILE", 1u},
};
const EditionEntry kRexCurrentOverrides[] = {
    {"AI_SENATE_FACTION", 17u}, {"ARMY", 6u}, {"CHARACTER_RECORD", 20u}, {"FACTION", 29u},
    {"RECRUITMENT_ITEM", 6u}, {"ROAD_MANAGER", 3u}, {"SETTLEMENT", 14u}, {"UNIT", 7u},
    {"WORLD", 38u}, {"WORLD_MAP_PARAMETERS", 4u},
};

VersionMap make_map(const EditionEntry* entries, size_t count) {
    VersionMap map;
    for (size_t i = 0; i < count; ++i) map.emplace(entries[i].first, entries[i].second);
    return map;
}

VersionMap with_overrides(const EditionEntry* base, size_t base_count,
                          const EditionEntry* overrides, size_t override_count) {
    VersionMap map = make_map(base, base_count);
    for (size_t i = 0; i < override_count; ++i) map[overrides[i].first] = overrides[i].second;
    return map;
}

bool matches(const SaveHeader& header, const VersionMap& expected) {
    if (header.versions.size() != expected.size()) return false;
    for (const auto& entry : header.versions) {
        const auto found = expected.find(entry.first);
        if (found == expected.end() || found->second != entry.second) return false;
    }
    return true;
}

const VersionMap& m2_base_map() {
    static const VersionMap map = make_map(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]));
    return map;
}
const VersionMap& m2_dec4_map() {
    static const VersionMap map = with_overrides(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]),
                                                 kM2Dec4Overrides, sizeof(kM2Dec4Overrides) / sizeof(kM2Dec4Overrides[0]));
    return map;
}
const VersionMap& m2_dec8_map() {
    static const VersionMap map = with_overrides(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]),
                                                 kM2Dec8Overrides, sizeof(kM2Dec8Overrides) / sizeof(kM2Dec8Overrides[0]));
    return map;
}
const VersionMap& m2_dec15_map() {
    static const VersionMap map = with_overrides(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]),
                                                 kM2Dec15Overrides, sizeof(kM2Dec15Overrides) / sizeof(kM2Dec15Overrides[0]));
    return map;
}
const VersionMap& m2_dec22_map() {
    static const VersionMap map = with_overrides(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]),
                                                 kM2Dec22Overrides, sizeof(kM2Dec22Overrides) / sizeof(kM2Dec22Overrides[0]));
    return map;
}
const VersionMap& m2_pontus2_map() {
    static const VersionMap map = with_overrides(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]),
                                                 kM2Pontus2Overrides, sizeof(kM2Pontus2Overrides) / sizeof(kM2Pontus2Overrides[0]));
    return map;
}
const VersionMap& m2_dec24_map() {
    static const VersionMap map = with_overrides(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]),
                                                 kM2Dec24Overrides, sizeof(kM2Dec24Overrides) / sizeof(kM2Dec24Overrides[0]));
    return map;
}
const VersionMap& m2_current_map() {
    static const VersionMap map = with_overrides(kM2Base, sizeof(kM2Base) / sizeof(kM2Base[0]),
                                                 kM2CurrentOverrides, sizeof(kM2CurrentOverrides) / sizeof(kM2CurrentOverrides[0]));
    return map;
}
const VersionMap& rex_base_map() {
    static const VersionMap map = make_map(kRexBase, sizeof(kRexBase) / sizeof(kRexBase[0]));
    return map;
}
const VersionMap& rex_current_map() {
    static const VersionMap map = with_overrides(kRexBase, sizeof(kRexBase) / sizeof(kRexBase[0]),
                                                 kRexCurrentOverrides, sizeof(kRexCurrentOverrides) / sizeof(kRexCurrentOverrides[0]));
    return map;
}

struct EditionCandidate {
    const char* id;
    const char* label;
    const VersionMap* map;
};

// m2sav-style nearest edition for an unknown table: fewest differing classes,
// ties by candidate order. Differences are "CLASS save!=nearest" strings in
// class-name order, so the CLI/UI can say exactly what did not match.
void fill_nearest(const SaveHeader& header, const EditionCandidate* candidates, size_t count,
                  EditionInfo& info) {
    VersionMap actual;
    for (const auto& entry : header.versions) actual[entry.first] = entry.second;
    int best_distance = std::numeric_limits<int>::max();
    for (size_t candidate = 0; candidate < count; ++candidate) {
        const VersionMap& expected = *candidates[candidate].map;
        std::vector<std::string> differences;
        int distance = 0;
        auto a = actual.begin();
        auto e = expected.begin();
        while (a != actual.end() || e != expected.end()) {
            if (e == expected.end() || (a != actual.end() && a->first < e->first)) {
                differences.push_back(a->first + " " + std::to_string(a->second) + "!=missing");
                ++a;
                ++distance;
            }
            else if (a == actual.end() || e->first < a->first) {
                differences.push_back(e->first + " missing!=" + std::to_string(e->second));
                ++e;
                ++distance;
            }
            else {
                if (a->second != e->second) {
                    differences.push_back(a->first + " " + std::to_string(a->second) + "!=" +
                                          std::to_string(e->second));
                    ++distance;
                }
                ++a;
                ++e;
            }
        }
        if (distance < best_distance) {
            best_distance = distance;
            info.nearest_id = candidates[candidate].id;
            info.nearest_label = candidates[candidate].label;
            info.differences = std::move(differences);
        }
    }
}

}  // namespace

EditionInfo detect_edition(const SaveHeader& header) {
    // Chronological order: on a distance tie (e.g. WORLD 14 with the 22 Dec
    // keys is one class from both 22 Dec and Pontus #2) the older table wins,
    // matching m2sav's "nearest M2EX 22 Dec 2026: WORLD 14!=13".
    static const EditionCandidate m2_candidates[] = {
        {"m2ex-2026-11-06", "M2EX 6 Nov 2026", &m2_base_map()},
        {"m2ex-2026-12-04", "M2EX 4 Dec 2026", &m2_dec4_map()},
        {"m2ex-2026-12-08", "M2EX 8 Dec 2026", &m2_dec8_map()},
        {"m2ex-2026-12-15", "M2EX 15 Dec 2026", &m2_dec15_map()},
        {"m2ex-2026-12-22", "M2EX 22 Dec 2026", &m2_dec22_map()},
        {"m2ex-2026-12-22-pontus2", "M2EX Pontus #2 Testing Edition (22 Dec 2026)", &m2_pontus2_map()},
        {"m2ex-2026-12-24", "M2EX 24 Dec 2026", &m2_dec24_map()},
        {"m2ex-2026-12-25", "M2EX 25/26 Dec 2026", &m2_current_map()},
    };
    static const EditionCandidate rex_candidates[] = {
        {"rex-world35", "REX WORLD 35 baseline", &rex_base_map()},
        {"rex-2026-12-25", "REX 25/26 Dec 2026", &rex_current_map()},
    };
    if (header.engine == EngineVariant::M2EX) {
        if (matches(header, m2_current_map())) return {"m2ex-2026-12-25", "M2EX 25/26 Dec 2026", true};
        if (matches(header, m2_dec24_map())) return {"m2ex-2026-12-24", "M2EX 24 Dec 2026", true};
        if (matches(header, m2_pontus2_map())) return {"m2ex-2026-12-22-pontus2", "M2EX Pontus #2 Testing Edition (22 Dec 2026)", true};
        if (matches(header, m2_dec22_map())) return {"m2ex-2026-12-22", "M2EX 22 Dec 2026", true};
        if (matches(header, m2_dec15_map())) return {"m2ex-2026-12-15", "M2EX 15 Dec 2026", true};
        if (matches(header, m2_dec8_map())) return {"m2ex-2026-12-08", "M2EX 8 Dec 2026", true};
        if (matches(header, m2_dec4_map())) return {"m2ex-2026-12-04", "M2EX 4 Dec 2026", true};
        if (matches(header, m2_base_map())) return {"m2ex-2026-11-06", "M2EX 6 Nov 2026", true};
        EditionInfo info;
        info.label = "Unknown M2EX class set";
        fill_nearest(header, m2_candidates, sizeof(m2_candidates) / sizeof(m2_candidates[0]), info);
        return info;
    }
    if (header.engine == EngineVariant::REX) {
        if (matches(header, rex_current_map())) return {"rex-2026-12-25", "REX 25/26 Dec 2026", true};
        if (matches(header, rex_base_map())) return {"rex-world35", "REX WORLD 35 baseline", true};
        EditionInfo info;
        info.label = "Unknown REX class set";
        fill_nearest(header, rex_candidates, sizeof(rex_candidates) / sizeof(rex_candidates[0]), info);
        return info;
    }
    return {"", "Unknown engine", false};
}

}  // namespace savedit
