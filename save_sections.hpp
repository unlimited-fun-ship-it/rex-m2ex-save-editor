#pragma once

// Read-only locator for the WORLD payload sections used by the Diplomacy and
// Messages read models (P2-09/P2-10).
//
// The existing campaign parser (world_m2.cpp) walks only as far as the campaign
// fields it edits and then skips to the end of the world marker; it does not
// describe the event log, and its section list is not a stable public contract
// for the position of the diplomacy block. This module locates both blocks
// directly from engine-source layout, using only the save wrapper header and
// the ranged integrity markers:
//
//   world_map_parameters   UNI_STRING directory + UNI_STRING campaign
//   app_version            APP_MAJOR, APP_MINOR (u8 x2)
//   player_data            marker
//   hotseat_prefs          marker
//   file_name              UNI_STRING
//   fog_of_war             bool (u8)
//   turn_number            card32
//   calender               marker
//   world_map              marker
//   strategy_map           marker
//   event_manager          marker
//   resource_manager       marker
//   road_manager           marker
//   diplomacy              marker   <- DIPLOMACY_MANAGER::write
//   settlement_manager     marker
//   port_manager           marker
//   fort_manager           marker
//   watchtower_manager     marker
//   mercenaries            unmarked MERCENARIES_MANAGER::save_mercenaries walk
//   factions               marker
//   fog_of_war (per faction) marker
//   LOG_EVENT::s_save      marker   <- event log
//
// Engine source: src/game/world.cpp WORLD::save/load, faction_diplomacy.cpp
// DIPLOMACY_MANAGER::write, logging.cpp LOG_EVENT::s_save, mercenaries.cpp
// MERCENARIES_MANAGER::save_mercenaries.
//
// Scope: M2EX only (the M2 ranged-marker tree), WORLD class version 13-15.
// REX uses a different manager set and has no event log of this shape; callers
// must treat an unsupported result as "not parsed", never as "empty".

#include "save_format.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

struct WorldSectionMap {
    bool located = false;
    std::string error;
    uint32_t world_version = 0;
    size_t world_marker = 0;
    size_t world_end = 0;
    // Marker positions (the 8-byte integrity header) and the end of each block
    // (marker position + declared range). The payload starts at marker + 8.
    size_t diplomacy_marker = 0;
    size_t diplomacy_end = 0;
    size_t factions_marker = 0;
    size_t factions_end = 0;
    size_t event_log_marker = 0;
    size_t event_log_end = 0;
};

// Locates the diplomacy and event-log blocks. Never writes and never throws for
// unsupported layouts; inspect `located` and `error`.
WorldSectionMap locate_world_sections(const std::vector<uint8_t>& data, const SaveHeader& header);

}  // namespace savedit
