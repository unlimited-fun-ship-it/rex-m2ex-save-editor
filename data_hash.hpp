#pragma once

// P2-07 data-hash service: the engine's WORLD::calculate_data_checksum().
//
// Engine source (work/engine-src at the target build):
//   src/game/world.cpp  WORLD::calculate_data_checksum()
//     data_checksum = sum of checksum_file() over 14 data files, in the order
//     below, plus unit_db.game_init_checksum().
//   src/core/ca_libs/core/core.cpp  checksum_file(), CheckSumBuffer(),
//                                   checksum_combine().
//   src/game/unit_db.cpp  UNIT_DB::refreshTableDerived():
//     m_game_init_checksum = checksum_combine(...) over each parsed
//     UNIT_DESCRIPTION::checksum() (export_descr_unit.txt records, including
//     derived power/ownership/attribute values and hashes of cross-referenced
//     DB names).
//
// What this service does:
//   * reads the exact 14 hashed data files from one or more data roots (the
//     first root that has a file wins, matching the editor's overlay order);
//   * computes every file checksum with the engine's CheckSumBuffer arithmetic
//     (including its partial-word-from-the-buffer-start behaviour);
//   * builds a report model for the save side: validate_data, stored data
//     checksum, seed sum, the seedless "mod-data hash" the engine stores when
//     [hotseat] validate_data is on, and the resulting match/not-evaluated
//     verdict.
//
// What this service deliberately does NOT do (the same boundary m2sav 2026-12-25
// documents): recompute the unit_db checksum. The engine does not checksum
// export_descr_unit.txt as a file; it checksums the parsed UNIT_DESCRIPTION
// records (180+ fields, derived stats, cross-DB name hashes), and m2sav reports
// that it "can't recompute that part". Here the unit checksum is reported as
// not recomputed, with the value implied by the save (stored mod-data hash minus
// the 14 file checksums); a caller that knows the engine's unit DB checksum
// (e.g. from the engine's own `M2EX.exe --dump-db <dir>` canonical units dump,
// `game_init_checksum`) may supply it to get an exact match/mismatch verdict.
//
// This module never writes to any data file or save.

#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

// The engine's file list and order, exactly as WORLD::calculate_data_checksum()
// opens them. Keep in sync with src/game/world.cpp.
const std::vector<std::string>& data_hash_file_names();

// The file the engine parses for unit records (added to the checksum through
// unit_db.game_init_checksum(), not through checksum_file()).
const char* data_hash_unit_file_name();

struct DataHashFileInfo {
    std::string name;
    int engine_order = 0;  // 1-based, engine open order
    std::string resolved_path;
    bool present = false;
    bool readable = false;
    uint64_t size = 0;
    uint32_t checksum = 0;
    std::string error;
};

struct DataHashInputInfo {
    int engine_order = 0;
    std::string name;
    std::string kind;  // "file" or "unit_records"
    bool file_checksummed = false;
    std::string note;
};

// Values taken from the parsed save's [hotseat] / WORLD_PARAMS block. The
// integration fills these from CampaignState; the service itself does not parse
// saves. A save layout without these fields (REX, unknown wrappers) leaves
// flags_known = false.
struct DataHashSaveInfo {
    bool flags_known = false;
    bool validate_data = false;
    bool allow_validation_failures = false;
    bool save_prefs = false;
    bool file_checks_passed = true;  // WORLD_PARAMS::m_validated_savegame
    bool data_checks_passed = true;  // WORLD_PARAMS::m_validated_data
    bool data_checksum_known = false;
    uint32_t reported_data_checksum = 0;
    bool seeds_known = false;
    uint32_t rand1 = 0;  // [hotseat] random seeds (m2sav: seed_s1/s2/s3)
    uint32_t rand2 = 0;
    uint32_t turn = 0;
    // rand1 + rand2 + turn (mod 2^32). The engine writes only this sum into the
    // save; callers fill it from CampaignState::{rand1,rand2,turn_number}.
    uint32_t seed_sum = 0;
};

struct DataHashOptions {
    // Data roots in precedence order (editor --data-dir / --data-dirs order).
    std::vector<std::string> data_dirs;
    // Optional engine unit_db.game_init_checksum() value (e.g. from the engine
    // canonical units dump). Never invented by the service.
    bool unit_checksum_known = false;
    uint32_t unit_checksum = 0;
    std::string unit_checksum_source;
};

enum class DataHashStatus {
    NotApplicable,  // save has no load-check fields (REX / unknown layout)
    NotEvaluated,   // validate_data is off: the stored value is only the seed sum
    Indeterminate,  // validate_data is on but a full comparison is not possible
    Match,          // supplied unit checksum + 14 file checksums match the save
    Mismatch        // supplied unit checksum + 14 file checksums differ from the save
};

const char* data_hash_status_text(DataHashStatus status);

struct DataHashReport {
    int schema = 1;
    std::string algorithm;
    DataHashStatus status = DataHashStatus::NotApplicable;
    std::string summary;
    std::vector<std::string> notes;

    DataHashSaveInfo save;
    DataHashOptions options;

    std::vector<DataHashFileInfo> files;   // 14 entries, engine order
    std::vector<DataHashInputInfo> hashed_inputs;  // 14 files + the unit records
    bool all_files_available = false;
    uint32_t file_hash_sum = 0;  // engine sum; an absent file contributes 0

    // Derived from the save side.
    bool stored_equals_seed_sum = false;  // "simple mode" (validate_data off)
    bool reported_mod_data_hash_known = false;
    uint32_t reported_mod_data_hash = 0;  // reported_data_checksum - seed_sum

    // Unit side.
    bool unit_implied_known = false;  // reported_mod_data_hash - file_hash_sum
    uint32_t unit_implied = 0;
    bool unit_known = false;  // supplied externally, never computed here
    uint32_t unit_checksum = 0;
    std::string unit_source;

    // Expected values (only when the unit checksum is supplied and files are available).
    bool computed_mod_data_hash_known = false;
    uint32_t computed_mod_data_hash = 0;  // file_hash_sum + unit_checksum
    bool computed_data_checksum_known = false;
    uint32_t computed_data_checksum = 0;  // + seed_sum
    uint32_t mismatch_delta = 0;          // reported - computed (mod 2^32)
};

// Reads the 14 files from options.data_dirs (first match wins), computes their
// checksums, and derives the report. Cheap enough to call on demand; no state.
DataHashReport build_data_hash_report(const DataHashSaveInfo& save, const DataHashOptions& options);

// Stable JSON serialisation of the report (used by the headless CLI and tests).
std::string data_hash_report_json(const DataHashReport& report);

}  // namespace savedit
