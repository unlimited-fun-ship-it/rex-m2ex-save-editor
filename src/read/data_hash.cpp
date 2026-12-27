#include "data_hash.hpp"

#include "checksum.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <sys/stat.h>

namespace savedit {

namespace {

const char* const kFileNames[] = {
    "descr_campaign_ai_db_ex.xml",
    "descr_campaign_db.xml",
    "descr_character.txt",
    "descr_cultures.txt",
    "descr_diplomacy.xml",
    "descr_faction_standing.txt",
    "descr_missions.txt",
    "descr_settlement_mechanics.xml",
    "descr_ship.txt",
    "descr_sm_resources.txt",
    "export_descr_ancillaries.txt",
    "export_descr_character_traits.txt",
    "export_descr_buildings.txt",
    "export_descr_guilds.txt",
};

const char* const kUnitFileName = "export_descr_unit.txt";

std::string hex32(uint32_t value) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08x", static_cast<unsigned>(value));
    return std::string(buffer);
}

std::string json_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                    out += buffer;
                }
                else {
                    out.push_back(raw);
                }
        }
    }
    return out;
}

std::string quoted(const std::string& text) {
    return "\"" + json_escape(text) + "\"";
}

bool is_regular_file(const std::string& path) {
    struct stat info;
    if (::stat(path.c_str(), &info) != 0) return false;
    return (info.st_mode & S_IFMT) == S_IFREG;
}

std::string join_path(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    const char last = dir[dir.size() - 1];
    if (last == '/' || last == '\\') return dir + name;
    return dir + "/" + name;
}

// Open and read one hashed data file from the first data root that has it.
// The engine's checksum_file() checksums an unopened/absent buffer as 0, so a
// missing file contributes 0; the report still records it as unavailable so a
// full comparison is not claimed.
void read_hashed_file(const std::vector<std::string>& data_dirs, const std::string& name,
                      DataHashFileInfo& out) {
    out = DataHashFileInfo();
    out.name = name;
    out.present = false;
    out.readable = false;
    out.size = 0;
    out.checksum = 0;
    if (data_dirs.empty()) {
        out.error = "no data dir supplied";
        return;
    }
    for (const std::string& dir : data_dirs) {
        if (dir.empty()) continue;
        const std::string path = join_path(dir, name);
        if (!is_regular_file(path)) continue;
        out.present = true;
        out.resolved_path = path;
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            out.error = "file exists but could not be opened";
            return;
        }
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),
                                         std::istreambuf_iterator<char>());
        if (input.bad()) {
            out.error = "read failed";
            return;
        }
        out.readable = true;
        out.size = bytes.size();
        out.checksum = checksum_buffer(0, bytes.data(), bytes.size());
        return;
    }
    out.error = "not found in any data dir";
}

}  // namespace

const std::vector<std::string>& data_hash_file_names() {
    static const std::vector<std::string> names(std::begin(kFileNames), std::end(kFileNames));
    return names;
}

const char* data_hash_unit_file_name() {
    return kUnitFileName;
}

const char* data_hash_status_text(DataHashStatus status) {
    switch (status) {
        case DataHashStatus::NotApplicable: return "not-applicable";
        case DataHashStatus::NotEvaluated: return "not-evaluated";
        case DataHashStatus::Indeterminate: return "indeterminate";
        case DataHashStatus::Match: return "match";
        case DataHashStatus::Mismatch: return "mismatch";
    }
    return "not-applicable";
}

DataHashReport build_data_hash_report(const DataHashSaveInfo& save, const DataHashOptions& options) {
    DataHashReport report;
    report.algorithm =
        "WORLD::calculate_data_checksum(): sum of checksum_file() over the 14 data files + "
        "unit_db.game_init_checksum(); CA_CORE::CheckSumBuffer()/checksum_combine() "
        "(engine src/game/world.cpp, src/core/ca_libs/core/core.cpp, src/game/unit_db.cpp)";
    report.save = save;
    report.options = options;

    // --- the 14 file checksums, in the engine's open order -------------------
    uint32_t sum = 0;
    bool all_available = true;
    int order = 0;
    for (const std::string& name : data_hash_file_names()) {
        ++order;
        DataHashFileInfo file;
        read_hashed_file(options.data_dirs, name, file);
        file.engine_order = order;
        sum = uint32_t(sum + file.checksum);  // engine's card32 += wraps mod 2^32
        if (!file.present || !file.readable) all_available = false;
        report.files.push_back(file);

        DataHashInputInfo input;
        input.engine_order = order;
        input.name = name;
        input.kind = "file";
        input.file_checksummed = true;
        input.note = "checksum_file() over the raw bytes; missing/unreadable file contributes 0";
        report.hashed_inputs.push_back(input);
    }
    report.file_hash_sum = sum;
    report.all_files_available = all_available && !report.files.empty();

    DataHashInputInfo unit_input;
    unit_input.engine_order = order + 1;
    unit_input.name = kUnitFileName;
    unit_input.kind = "unit_records";
    unit_input.file_checksummed = false;
    unit_input.note =
        "the engine does not checksum this file as a byte stream; it adds "
        "unit_db.game_init_checksum() over the parsed UNIT_DESCRIPTION records (including derived "
        "power/ownership/attribute values and hashes of cross-referenced DB names)";
    report.hashed_inputs.push_back(unit_input);

    report.unit_known = options.unit_checksum_known;
    report.unit_checksum = options.unit_checksum;
    report.unit_source = options.unit_checksum_source;

    // --- save side ------------------------------------------------------------
    report.stored_equals_seed_sum =
        save.data_checksum_known && save.seeds_known &&
        save.reported_data_checksum == save.seed_sum;

    if (save.validate_data && save.data_checksum_known && save.seeds_known) {
        report.reported_mod_data_hash_known = true;
        report.reported_mod_data_hash = uint32_t(save.reported_data_checksum - save.seed_sum);
    }

    if (report.reported_mod_data_hash_known && report.all_files_available) {
        report.unit_implied_known = true;
        report.unit_implied = uint32_t(report.reported_mod_data_hash - report.file_hash_sum);
    }

    if (report.unit_known && report.all_files_available) {
        report.computed_mod_data_hash_known = true;
        report.computed_mod_data_hash = uint32_t(report.file_hash_sum + report.unit_checksum);
        if (save.seeds_known) {
            report.computed_data_checksum_known = true;
            report.computed_data_checksum =
                uint32_t(report.computed_mod_data_hash + save.seed_sum);
        }
    }
    if (report.reported_mod_data_hash_known && report.computed_mod_data_hash_known) {
        report.mismatch_delta =
            uint32_t(report.reported_mod_data_hash - report.computed_mod_data_hash);
    }

    // --- verdict --------------------------------------------------------------
    if (!save.flags_known) {
        report.status = DataHashStatus::NotApplicable;
        report.summary =
            "this save layout has no [hotseat] load-check fields (REX or unknown); data hashing "
            "is not evaluated";
    }
    else if (!save.data_checksum_known) {
        report.status = DataHashStatus::Indeterminate;
        report.summary =
            "the save's stored data checksum is not available; data hashing is not evaluated";
    }
    else if (!save.validate_data) {
        report.status = DataHashStatus::NotEvaluated;
        std::ostringstream text;
        text << "validate_data=0: the game does not compare hashed data for this save; the stored "
                "value ";
        text << save.reported_data_checksum << " (" << hex32(save.reported_data_checksum) << ")";
        if (save.seeds_known) {
            if (report.stored_equals_seed_sum) {
                text << " is rand1 + rand2 + turn (" << save.seed_sum << "), as expected";
            }
            else {
                text << " is not the seed sum (" << save.seed_sum << ", " << hex32(save.seed_sum)
                     << ")";
            }
        }
        text << "; the 14 file checksums are reported for information only";
        report.summary = text.str();
    }
    else if (!save.seeds_known) {
        report.status = DataHashStatus::Indeterminate;
        report.summary =
            "validate_data=1 but the save's random seed sum is unknown; the seedless mod-data "
            "hash cannot be isolated";
    }
    else if (!report.all_files_available) {
        report.status = DataHashStatus::Indeterminate;
        std::ostringstream text;
        size_t missing = 0;
        for (const DataHashFileInfo& file : report.files) {
            if (!file.present || !file.readable) ++missing;
        }
        text << "validate_data=1 but " << missing << " of " << report.files.size()
             << " hashed data files are missing/unreadable under the supplied data dirs; the "
                "engine's checksum_file() treats a missing file as 0, so a full comparison is not "
                "meaningful (data hash 0x"
             << std::hex << report.reported_mod_data_hash << " reported)";
        report.summary = text.str();
    }
    else if (report.unit_known) {
        if (report.reported_mod_data_hash == report.computed_mod_data_hash) {
            report.status = DataHashStatus::Match;
            std::ostringstream text;
            text << "validate_data=1: the 14 hashed data files (" << hex32(report.file_hash_sum)
                 << ") plus the supplied unit checksum (" << hex32(report.unit_checksum)
                 << ") reproduce the save's mod-data hash " << hex32(report.reported_mod_data_hash)
                 << "; the data hash matches";
            report.summary = text.str();
        }
        else {
            report.status = DataHashStatus::Mismatch;
            std::ostringstream text;
            text << "validate_data=1: the 14 hashed data files (" << hex32(report.file_hash_sum)
                 << ") plus the supplied unit checksum (" << hex32(report.unit_checksum)
                 << ") give mod-data hash " << hex32(report.computed_mod_data_hash)
                 << ", but the save stores " << hex32(report.reported_mod_data_hash)
                 << " (difference " << hex32(report.mismatch_delta)
                 << "); the game refuses the save unless allow_validation_failures is set";
            report.summary = text.str();
        }
    }
    else {
        report.status = DataHashStatus::Indeterminate;
        std::ostringstream text;
        text << "validate_data=1: the 14 hashed data files hash to " << hex32(report.file_hash_sum)
             << " and the save's mod-data hash " << hex32(report.reported_mod_data_hash)
             << " implies a unit checksum of " << hex32(report.unit_implied)
             << "; unit checksums from export_descr_unit.txt are not recomputed (the engine hashes "
                "parsed unit records; m2sav 2026-12-25 cannot recompute this part either), so a "
                "full match cannot be evaluated";
        report.summary = text.str();
    }

    // --- notes ----------------------------------------------------------------
    if (save.flags_known && !save.validate_data && save.data_checksum_known && save.seeds_known &&
        !report.stored_equals_seed_sum) {
        report.notes.push_back(
            "the stored data checksum is not the seed sum, but validate_data=0: the game does not "
            "compare hashed data for this save, so the value is informational only");
    }
    if (save.flags_known && !save.save_prefs) {
        report.notes.push_back(
            "save_prefs=0: on load the game keeps its current configuration's [hotseat] "
            "validate_data value, not this save's recorded flag");
    }
    if (save.flags_known && save.validate_data && !save.file_checks_passed) {
        report.notes.push_back(
            "the save records file_checks_passed=0 (sticky); the world loader can refuse it "
            "independently of the current data hash");
    }
    if (save.flags_known && save.validate_data && !save.data_checks_passed) {
        report.notes.push_back(
            "the save records data_checks_passed=0 (sticky); the world loader can refuse it "
            "independently of the current data hash");
    }
    if (save.flags_known && save.validate_data && save.allow_validation_failures) {
        report.notes.push_back(
            "allow_validation_failures=1: the world loader accepts a failed file or data check");
    }
    if (report.unit_known) {
        report.notes.push_back(
            "unit checksum supplied externally (" +
            (options.unit_checksum_source.empty() ? std::string("source not stated")
                                                  : options.unit_checksum_source) +
            "); this service does not recompute it");
    }
    else {
        report.notes.push_back(
            "unit checksum not recomputed: the engine hashes parsed UNIT_DESCRIPTION records from "
            "export_descr_unit.txt (derived stats, ownership masks, attribute and cross-DB name "
            "hashes), not the file bytes");
    }
    if (save.validate_data && report.unit_implied_known && !report.unit_known) {
        report.notes.push_back(
            "the implied unit checksum is only the difference between the save's mod-data hash and "
            "the 14 file checksums; it is not evidence that the data files match unless it equals "
            "the engine's unit DB checksum");
    }
    if (report.reported_mod_data_hash_known && save.validate_data && save.seeds_known) {
        // The engine's stored value includes the 14 file checksums + unit checksum + seeds.
        report.notes.push_back(
            "stored data checksum = seed sum + mod-data hash; mod-data hash = 14 file checksums + "
            "unit_db.game_init_checksum()");
    }
    return report;
}

std::string data_hash_report_json(const DataHashReport& report) {
    std::ostringstream out;
    out << "{";
    out << "\"schema\":" << report.schema;
    out << ",\"algorithm\":" << quoted(report.algorithm);
    out << ",\"status\":" << quoted(data_hash_status_text(report.status));
    out << ",\"summary\":" << quoted(report.summary);
    out << ",\"data_dirs\":[";
    for (size_t i = 0; i < report.options.data_dirs.size(); ++i) {
        if (i) out << ",";
        out << quoted(report.options.data_dirs[i]);
    }
    out << "]";
    out << ",\"hashed_inputs\":[";
    for (size_t i = 0; i < report.hashed_inputs.size(); ++i) {
        const DataHashInputInfo& input = report.hashed_inputs[i];
        if (i) out << ",";
        out << "{\"engine_order\":" << input.engine_order << ",\"name\":" << quoted(input.name)
            << ",\"kind\":" << quoted(input.kind)
            << ",\"file_checksummed\":" << (input.file_checksummed ? "true" : "false")
            << ",\"note\":" << quoted(input.note) << "}";
    }
    out << "]";
    out << ",\"files\":[";
    for (size_t i = 0; i < report.files.size(); ++i) {
        const DataHashFileInfo& file = report.files[i];
        if (i) out << ",";
        out << "{\"engine_order\":" << file.engine_order << ",\"name\":" << quoted(file.name)
            << ",\"resolved_path\":" << quoted(file.resolved_path)
            << ",\"present\":" << (file.present ? "true" : "false")
            << ",\"readable\":" << (file.readable ? "true" : "false")
            << ",\"size\":" << file.size << ",\"checksum\":" << file.checksum
            << ",\"checksum_hex\":" << quoted(hex32(file.checksum))
            << ",\"error\":" << quoted(file.error) << "}";
    }
    out << "]";
    out << ",\"file_hash_sum\":" << report.file_hash_sum;
    out << ",\"file_hash_sum_hex\":" << quoted(hex32(report.file_hash_sum));
    out << ",\"all_files_available\":" << (report.all_files_available ? "true" : "false");

    out << ",\"save\":{";
    out << "\"flags_known\":" << (report.save.flags_known ? "true" : "false");
    out << ",\"validate_data\":" << (report.save.validate_data ? "true" : "false");
    out << ",\"allow_validation_failures\":"
        << (report.save.allow_validation_failures ? "true" : "false");
    out << ",\"save_prefs\":" << (report.save.save_prefs ? "true" : "false");
    out << ",\"file_checks_passed\":" << (report.save.file_checks_passed ? "true" : "false");
    out << ",\"data_checks_passed\":" << (report.save.data_checks_passed ? "true" : "false");
    out << ",\"reported_checksum_known\":"
        << (report.save.data_checksum_known ? "true" : "false");
    out << ",\"reported_data_checksum\":" << report.save.reported_data_checksum;
    out << ",\"reported_data_checksum_hex\":"
        << quoted(hex32(report.save.reported_data_checksum));
    out << ",\"seeds_known\":" << (report.save.seeds_known ? "true" : "false");
    out << ",\"rand1\":" << report.save.rand1;
    out << ",\"rand2\":" << report.save.rand2;
    out << ",\"turn\":" << report.save.turn;
    out << ",\"seed_sum\":" << report.save.seed_sum;
    out << ",\"seed_sum_hex\":" << quoted(hex32(report.save.seed_sum));
    out << ",\"stored_equals_seed_sum\":"
        << (report.stored_equals_seed_sum ? "true" : "false");
    out << ",\"reported_mod_data_hash\":" << report.reported_mod_data_hash;
    out << ",\"reported_mod_data_hash_hex\":"
        << quoted(hex32(report.reported_mod_data_hash));
    out << ",\"reported_mod_data_hash_known\":"
        << (report.reported_mod_data_hash_known ? "true" : "false");
    out << "}";

    out << ",\"unit\":{";
    out << "\"engine_input\":" << quoted(kUnitFileName);
    out << ",\"recomputed\":false";
    out << ",\"status\":" << quoted(report.unit_known ? "supplied" : "not-computed");
    out << ",\"checksum_known\":" << (report.unit_known ? "true" : "false");
    if (report.unit_known) {
        out << ",\"checksum\":" << report.unit_checksum;
        out << ",\"checksum_hex\":" << quoted(hex32(report.unit_checksum));
    }
    else {
        out << ",\"checksum\":null";
        out << ",\"checksum_hex\":null";
    }
    out << ",\"source\":" << quoted(report.unit_source);
    out << ",\"implied_from_save_known\":"
        << (report.unit_implied_known ? "true" : "false");
    out << ",\"implied_from_save\":" << report.unit_implied;
    out << ",\"implied_from_save_hex\":" << quoted(hex32(report.unit_implied));
    out << ",\"reason\":"
        << quoted("the engine checksums parsed UNIT_DESCRIPTION records (export_descr_unit.txt), "
                  "not the file bytes; not recomputed here (m2sav 2026-12-25 cannot recompute it "
                  "either); pass the engine unit_db.game_init_checksum() (e.g. from the engine's "
                  "--dump-db units dump) to evaluate a full match");
    out << "}";

    out << ",\"computed\":{";
    out << "\"mod_data_hash_known\":" << (report.computed_mod_data_hash_known ? "true" : "false");
    out << ",\"mod_data_hash\":" << report.computed_mod_data_hash;
    out << ",\"mod_data_hash_hex\":" << quoted(hex32(report.computed_mod_data_hash));
    out << ",\"data_checksum_known\":"
        << (report.computed_data_checksum_known ? "true" : "false");
    out << ",\"data_checksum\":" << report.computed_data_checksum;
    out << ",\"data_checksum_hex\":" << quoted(hex32(report.computed_data_checksum));
    out << ",\"matches_reported\":";
    if (report.reported_mod_data_hash_known && report.computed_mod_data_hash_known) {
        out << (report.reported_mod_data_hash == report.computed_mod_data_hash ? "true" : "false");
    }
    else {
        out << "null";
    }
    out << ",\"mismatch_delta\":" << report.mismatch_delta;
    out << ",\"mismatch_delta_hex\":" << quoted(hex32(report.mismatch_delta));
    out << "}";

    out << ",\"notes\":[";
    for (size_t i = 0; i < report.notes.size(); ++i) {
        if (i) out << ",";
        out << quoted(report.notes[i]);
    }
    out << "]";
    out << "}";
    return out.str();
}

}  // namespace savedit

// ---------------------------------------------------------------------------
// Optional standalone driver for tests and manual probing:
//   g++ -std=c++17 -O2 -DSAVEDIT_DATA_HASH_STANDALONE data_hash.cpp checksum.cpp -o data_hash_cli
// The editor build does not define SAVEDIT_DATA_HASH_STANDALONE.
// ---------------------------------------------------------------------------
#ifdef SAVEDIT_DATA_HASH_STANDALONE

namespace {

void print_usage() {
    std::fprintf(stderr,
                 "usage: data_hash_cli --data-dir DIR [--data-dir DIR...] [options]\n"
                 "  --flags-unknown | --validate-data 0|1   save flags (default: flags unknown)\n"
                 "  --allow-validation-failures 0|1         default 1\n"
                 "  --save-prefs 0|1                        default 1\n"
                 "  --file-checks-passed 0|1                default 1\n"
                 "  --data-checks-passed 0|1                default 1\n"
                 "  --reported-data-checksum N              stored data checksum (0x.. or decimal)\n"
                 "  --seed-sum N | --rand1 N --rand2 N --turn N\n"
                 "  --unit-checksum N [--unit-checksum-source TEXT]\n"
                 "  --data-dirs 'DIR;DIR'                    overlay form of --data-dir\n"
                 "  --help\n"
                 "Prints the P2-07 data-hash report JSON. Exit 0 unless arguments are invalid.\n");
}

bool parse_u32(const char* text, uint32_t& value) {
    if (text == nullptr || *text == '\0') return false;
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(text, &end, 0);
    if (end == text || *end != '\0' || parsed > 0xFFFFFFFFul) return false;
    value = static_cast<uint32_t>(parsed);
    return true;
}

bool parse_bool(const char* text, bool& value) {
    const std::string arg = text == nullptr ? std::string() : std::string(text);
    if (arg == "1" || arg == "true" || arg == "yes") {
        value = true;
        return true;
    }
    if (arg == "0" || arg == "false" || arg == "no") {
        value = false;
        return true;
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    savedit::DataHashSaveInfo save;
    savedit::DataHashOptions options;
    bool seed_sum_given = false;
    bool seed_parts_given = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&](const char* what) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "error: %s needs a value\n", what);
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        }
        else if (arg == "--data-dir") {
            options.data_dirs.push_back(next("--data-dir"));
        }
        else if (arg == "--data-dirs") {
            const std::string value = next("--data-dirs");
            size_t start = 0;
            while (start <= value.size()) {
                const size_t end = value.find(';', start);
                const std::string part = value.substr(start, end == std::string::npos ? end : end - start);
                if (!part.empty()) options.data_dirs.push_back(part);
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }
        else if (arg == "--flags-unknown") {
            save.flags_known = false;
        }
        else if (arg == "--validate-data") {
            const char* value = next("--validate-data");
            bool parsed = false;
            if (!parse_bool(value, parsed)) {
                std::fprintf(stderr, "error: bad --validate-data value: %s\n", value);
                return 2;
            }
            save.flags_known = true;
            save.validate_data = parsed;
        }
        else if (arg == "--allow-validation-failures") {
            const char* value = next("--allow-validation-failures");
            if (!parse_bool(value, save.allow_validation_failures)) {
                std::fprintf(stderr, "error: bad --allow-validation-failures value: %s\n", value);
                return 2;
            }
            save.flags_known = true;
        }
        else if (arg == "--save-prefs") {
            const char* value = next("--save-prefs");
            if (!parse_bool(value, save.save_prefs)) {
                std::fprintf(stderr, "error: bad --save-prefs value: %s\n", value);
                return 2;
            }
            save.flags_known = true;
        }
        else if (arg == "--file-checks-passed") {
            const char* value = next("--file-checks-passed");
            if (!parse_bool(value, save.file_checks_passed)) {
                std::fprintf(stderr, "error: bad --file-checks-passed value: %s\n", value);
                return 2;
            }
            save.flags_known = true;
        }
        else if (arg == "--data-checks-passed") {
            const char* value = next("--data-checks-passed");
            if (!parse_bool(value, save.data_checks_passed)) {
                std::fprintf(stderr, "error: bad --data-checks-passed value: %s\n", value);
                return 2;
            }
            save.flags_known = true;
        }
        else if (arg == "--reported-data-checksum") {
            const char* value = next("--reported-data-checksum");
            if (!parse_u32(value, save.reported_data_checksum)) {
                std::fprintf(stderr, "error: bad --reported-data-checksum value: %s\n", value);
                return 2;
            }
            save.data_checksum_known = true;
        }
        else if (arg == "--seed-sum") {
            const char* value = next("--seed-sum");
            if (!parse_u32(value, save.seed_sum)) {
                std::fprintf(stderr, "error: bad --seed-sum value: %s\n", value);
                return 2;
            }
            save.seeds_known = true;
            seed_sum_given = true;
        }
        else if (arg == "--rand1") {
            if (!parse_u32(next("--rand1"), save.rand1)) {
                std::fprintf(stderr, "error: bad --rand1 value\n");
                return 2;
            }
            seed_parts_given = true;
        }
        else if (arg == "--rand2") {
            if (!parse_u32(next("--rand2"), save.rand2)) {
                std::fprintf(stderr, "error: bad --rand2 value\n");
                return 2;
            }
            seed_parts_given = true;
        }
        else if (arg == "--turn") {
            if (!parse_u32(next("--turn"), save.turn)) {
                std::fprintf(stderr, "error: bad --turn value\n");
                return 2;
            }
            seed_parts_given = true;
        }
        else if (arg == "--unit-checksum") {
            const char* value = next("--unit-checksum");
            if (!parse_u32(value, options.unit_checksum)) {
                std::fprintf(stderr, "error: bad --unit-checksum value: %s\n", value);
                return 2;
            }
            options.unit_checksum_known = true;
        }
        else if (arg == "--unit-checksum-source") {
            options.unit_checksum_source = next("--unit-checksum-source");
        }
        else {
            std::fprintf(stderr, "error: unknown argument: %s\n", arg.c_str());
            print_usage();
            return 2;
        }
    }
    if (seed_parts_given) {
        save.seeds_known = true;
        if (!seed_sum_given) {
            save.seed_sum = uint32_t(save.rand1 + save.rand2 + save.turn);
        }
    }
    const savedit::DataHashReport report = savedit::build_data_hash_report(save, options);
    std::printf("%s\n", savedit::data_hash_report_json(report).c_str());
    return 0;
}

#endif  // SAVEDIT_DATA_HASH_STANDALONE
