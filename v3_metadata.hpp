#pragma once

// Shared builder for the V3 save-metadata block payload.
//
// A V3 save carries an optional metadata block (src/game/save_game_metadata.cpp)
// with two data-defined registries:
//   * descr_offices_ex.txt               - custom office-title definitions
//                                          (`[office <id>]` sections, engine
//                                          OFFICE_DEFS order)
//   * descr_engine_variants_records_ex.txt - per-campaign role overlay
//                                          (`[global]` / `[campaign <folder>]`
//                                          sections with `<role>.mode` and
//                                          `<role>.<holder> = <subjects>` lines,
//                                          engine ENGINE_VARIANT_RECORDS order)
//
// Both files live in the game/mod data directories and are resolved with the
// same ordered-overlay rule as datafiles::Tables: walking `data_dirs` front to
// back, the first directory that contains a file defines that file (the mod
// data directory overlays the base install data directory).  A missing file is
// not an error: the corresponding list simply stays empty and a note explains it.
//
// The parser mirrors the engine's own loaders field for field, including the
// duplicate rules (offices merge by id with last value winning; role modes are
// unique per scope+role, assignments per scope+role+holder, last definition
// wins) and the engine's metadata block limits, which are enforced here so the
// editor never writes a metadata block the engine would reject on load.
#include "save_format.hpp"

#include <string>
#include <vector>

namespace savedit {

// Fills (and, on entry, replaces) header.offices / header.role_modes /
// header.role_assignments from the data files found in `data_dirs`, appending
// human-readable diagnostics to `notes`.
//
// Returns false only on a hard failure: a registry that would exceed the
// engine's metadata limits (office/mode/assignment/list sizes or a string
// length the loader cannot read back).  Missing or unreadable files, unknown
// fields/sections/roles and invalid numbers are tolerated: they produce a note
// and default/empty entries, and the function still returns true.
bool build_v3_metadata(const std::vector<std::string>& data_dirs, SaveHeader& header,
                       std::vector<std::string>& notes);

}  // namespace savedit
