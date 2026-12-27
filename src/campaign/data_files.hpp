#pragma once

// Shared parsers for the game data files that name campaign data:
//   export_descr_character_traits.txt  (trait order + level thresholds)
//   export_descr_ancillaries.txt       (ancillary order)
//   export_descr_unit.txt              (unit type order)
//   export_descr_buildings.txt         (building chains + levels)
//   descr_sm_factions.txt              (faction key order)
//
// Both campaign parsers (M2EX campaign.cpp and REX world_rex.cpp) use this so an
// id resolved from a save means the same thing in both engines.  A table that
// cannot be found simply stays empty: numeric ids are still reported.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace savedit {
namespace datafiles {

struct TraitDef {
    std::string name;                // internal name from descr
    std::vector<int> thresholds;     // Level n thresholds in file order
    std::vector<std::string> anti_traits;
    int no_going_back_level = 0;     // level number, not points
    int levels = 0;
    int effects = 0;
    int line = 0;                    // 1-based file line of the Trait line
};

struct AncillaryDef {
    std::string name;
    bool unique = false;             // `Unique` line in export_descr_ancillaries.txt
};

struct UnitDef {
    std::string name;
};

struct BuildingDef {
    std::string name;                        // chain name
    std::vector<std::string> levels;         // level names in file order
    int plugins = 0;                         // plugin slots declared on the `plugins` line (saved block sizing)
};

// A region from descr_regions.txt and map_regions.tga: name, owning settlement,
// starting owner, RGB key and (0-based) map coordinates measured from the top.
struct MapRegionDef {
    std::string name;
    std::string settlement;
    std::string owner;
    int r = 0;
    int g = 0;
    int b = 0;
};

// Decoded map region lookup: pixel -> region index; black/white marker pixels
// (settlements/ports) fall back to the nearest region colour.
struct MapData {
    int width = 0;
    int height = 0;
    std::vector<MapRegionDef> regions;
    std::vector<int16_t> pixels;         // region index or -1 (unknown/water/marker)
    std::vector<uint32_t> pixel_colors;  // 0xRRGGBB per pixel
    bool loaded = false;

    int region_at(int x, int y) const;
    int region_for_settlement(const std::string& settlement) const;
    std::string region_name_at(int x, int y) const;
};

struct Tables {
    std::vector<TraitDef> traits;
    std::vector<AncillaryDef> ancillaries;
    std::vector<UnitDef> units;
    std::vector<BuildingDef> buildings;
    std::vector<std::string> faction_keys;
    std::vector<std::string> guilds;                  // export_descr_guilds.txt, engine load order
    // text/english/names.txt: internal label (El_Cid) -> in-game text (El Cid).
    std::map<std::string, std::string> display_names;
    // descr_campaign_db.xml: tag -> attribute value (tolerant, last duplicate wins).
    std::map<std::string, std::string> campaign_db;
    MapData map;
    bool traits_ok = false;
    bool ancillaries_ok = false;
    bool units_ok = false;
    bool buildings_ok = false;
    bool factions_ok = false;
    bool names_ok = false;
    bool guilds_ok = false;
    bool campaign_db_ok = false;
    bool map_regions_ok = false;

    // Loads every present file from `dirs`, earlier entries take precedence
    // (mod data directory before the base install data directory).  Never
    // throws; missing/unreadable files leave their table empty.
    bool load(const std::vector<std::string>& dirs);

    // Loads just one trait definitions file (used by check-antitraits without a
    // save).  Missing/unreadable returns false and leaves traits empty.
    bool load_traits_file(const std::string& path);

    // Tolerant campaign DB lookup: missing key returns the fallback.
    std::string campaign_db_value(const std::string& key, const std::string& fallback = {}) const;
    int campaign_db_int(const std::string& key, int fallback = 0) const;

    // Resolved names, or an empty string when the id/table is unavailable.
    std::string trait_name(int index) const;
    std::string ancillary_name(int index) const;
    std::string unit_name(int index) const;
    std::string building_name(int index) const;
    std::string building_level_name(int building_index, int level) const;
    std::string faction_key(int index) const;

    // Character name text.  `display_name` maps an internal saved label via
    // names.txt (falling back to the internal label); `full_console_name` joins
    // the internal forename/surname; `full_display_name` joins the mapped text.
    std::string display_name(const std::string& internal) const;
    std::string full_console_name(const std::string& forename, const std::string& surname) const;
    std::string full_display_name(const std::string& forename, const std::string& surname) const;
    int trait_index(const std::string& name) const;
    int ancillary_index(const std::string& name) const;
    int unit_index(const std::string& name) const;
    int building_index(const std::string& name) const;

    // Level derived from the trait's points via the thresholds, or -1 when the
    // trait table is not loaded.  Level 0/1 follow the engine's own rule:
    // the level is the highest threshold index (1-based) whose points are <=
    // the character's points, capped at the threshold count.
    int trait_level_from_points(int trait_index, int points) const;

    // Data-file paths that were actually read (for reports/diagnostics).
    std::vector<std::string> loaded_paths;
};

}  // namespace datafiles
}  // namespace savedit
