// Shared V3 save-metadata builder: custom offices + engine-variant role overlay.
//
// Mirrors the engine loaders:
//   * src/game/descr_offices_ex.cpp (OFFICE_DEFS::parse_file / set_value)
//   * src/game/descr_engine_variants_records_ex.cpp (parse_file)
// and the metadata block write/read order in
//   src/game/save_game_metadata.cpp (save_offices / save_roles).
//
// The editor writes this payload when converting a V2 save to V3 (or when
// re-writing a V3 save); the engine reads it back on load and exposes it through
// its own registry, so the editor must never write a block the engine would
// reject: the block's size limits are enforced here.
#include "v3_metadata.hpp"

#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace savedit {
namespace {

// Limits from src/game/save_game_metadata.cpp (the engine's load-time checks).
constexpr size_t kMaxOffices = 256;
constexpr size_t kMaxModes = 64;
constexpr size_t kMaxAssignments = 256;
constexpr size_t kMaxOfficeList = 64;   // restrictions / benefits per office
constexpr size_t kMaxSubjects = 256;    // subjects per assignment
constexpr size_t kMaxString = 512;      // readCString buffer (NUL included)

bool equals_nocase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string lower_ascii(const std::string& text) {
    std::string out = text;
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string trim(const std::string& text) {
    size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) ++begin;
    size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return text.substr(begin, end - begin);
}

// Both registries accept ';' and '//' comments (descr_offices_ex.cpp /
// descr_engine_variants_records_ex.cpp strip_comment).
std::string strip_comment(const std::string& line) {
    std::string text = line;
    const size_t semicolon = text.find(';');
    if (semicolon != std::string::npos) text = text.substr(0, semicolon);
    const size_t slash = text.find("//");
    if (slash != std::string::npos) text = text.substr(0, slash);
    return trim(text);
}

std::string first_token(const std::string& text) {
    size_t end = 0;
    while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
    return text.substr(0, end);
}

std::string rest_after_first_token(const std::string& text) {
    size_t end = 0;
    while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
    return trim(text.substr(end));
}

// Comma/whitespace separated list (engine split_list/split_subjects).  A leading
// run of separators is consumed first, which also handles "a, b".
std::vector<std::string> split_list(const std::string& text) {
    std::vector<std::string> result;
    std::string token;
    for (char c : text) {
        if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
            if (!token.empty()) {
                result.push_back(token);
                token.clear();
            }
        }
        else {
            token.push_back(c);
        }
    }
    if (!token.empty()) result.push_back(token);
    return result;
}

bool parse_uint(const std::string& text, uint32_t& value) {
    if (text.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(text.c_str(), &end, 10);
    if (errno != 0 || end == text.c_str() || *end != '\0' || parsed > 0xFFFFFFFFul) return false;
    value = uint32_t(parsed);
    return true;
}

bool parse_int(const std::string& text, int32_t& value) {
    if (text.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const long parsed = std::strtol(text.c_str(), &end, 10);
    if (errno != 0 || end == text.c_str() || *end != '\0') return false;
    if (parsed < -2147483647L - 1 || parsed > 2147483647L) return false;
    value = int32_t(parsed);
    return true;
}

bool read_lines(const std::string& path, std::vector<std::string>& lines) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    lines.clear();
    std::string line;
    bool first = true;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            first = false;
            if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        lines.push_back(line);
    }
    return true;
}

std::string join_path(const std::string& directory, const char* file) {
    if (directory.empty()) return file;
    const char last = directory.back();
    if (last == '/' || last == '\\') return directory + file;
    return directory + "/" + file;
}

// First data directory that provides `file` wins (mod data overlays base data),
// exactly like datafiles::Tables and the engine's VFS.
bool read_overlay_file(const std::vector<std::string>& dirs, const char* file,
                       std::vector<std::string>& lines, std::string& path) {
    for (const std::string& directory : dirs) {
        if (directory.empty()) continue;
        const std::string candidate = join_path(directory, file);
        if (read_lines(candidate, lines)) {
            path = candidate;
            return true;
        }
    }
    path.clear();
    return false;
}

bool check_string(const std::string& text, const std::string& where, std::vector<std::string>& notes) {
    if (text.size() < kMaxString) return true;
    notes.push_back(where + ": string is longer than the engine metadata limit (" +
                    std::to_string(kMaxString - 1) + " characters); refusing to build the metadata block");
    return false;
}

bool check_office(const Office& office, std::vector<std::string>& notes) {
    const std::string where = "descr_offices_ex.txt: office '" + office.id + "'";
    if (!check_string(office.id, where, notes) || !check_string(office.title_key, where, notes) ||
        !check_string(office.description_key, where, notes)) {
        return false;
    }
    if (office.restrictions.size() > kMaxOfficeList) {
        notes.push_back(where + ": more than " + std::to_string(kMaxOfficeList) +
                        " restrictions; the engine would reject the metadata block");
        return false;
    }
    if (office.benefits.size() > kMaxOfficeList) {
        notes.push_back(where + ": more than " + std::to_string(kMaxOfficeList) +
                        " benefits; the engine would reject the metadata block");
        return false;
    }
    for (const std::string& token : office.restrictions) {
        if (!check_string(token, where + " restriction", notes)) return false;
    }
    for (const std::string& token : office.benefits) {
        if (!check_string(token, where + " benefit", notes)) return false;
    }
    return true;
}

Office* find_office(std::vector<Office>& offices, const std::string& id) {
    for (Office& office : offices) {
        if (equals_nocase(office.id, id)) return &office;
    }
    return nullptr;
}

bool parse_offices(const std::vector<std::string>& lines, const std::string& path,
                   std::vector<Office>& offices, std::vector<std::string>& notes) {
    Office* current = nullptr;
    for (const std::string& raw : lines) {
        const std::string line = strip_comment(raw);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            const std::string inner = trim(line.substr(1, line.size() - 2));
            const std::string keyword = first_token(inner);
            const std::string id = rest_after_first_token(inner);
            if (equals_nocase(keyword, "office") && !id.empty()) {
                Office* existing = find_office(offices, id);
                if (existing != nullptr) {
                    notes.push_back("descr_offices_ex.txt: duplicate office '" + id +
                                    "'; merging/last value wins");
                    current = existing;
                }
                else {
                    offices.emplace_back();
                    offices.back().id = id;
                    current = &offices.back();
                }
            }
            else {
                notes.push_back("descr_offices_ex.txt: unknown section '[" + inner + "]'; ignored");
                current = nullptr;
            }
            continue;
        }
        if (current == nullptr) continue;
        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            notes.push_back("descr_offices_ex.txt: line without '=' ignored: '" + line + "'");
            continue;
        }
        const std::string key = trim(line.substr(0, equals));
        const std::string value = trim(line.substr(equals + 1));
        if (equals_nocase(key, "title_key")) {
            current->title_key = value;
        }
        else if (equals_nocase(key, "description_key")) {
            current->description_key = value;
        }
        else if (equals_nocase(key, "rank") || equals_nocase(key, "quantity") ||
                 equals_nocase(key, "duration")) {
            uint32_t number = 0;
            if (!parse_uint(value, number)) {
                notes.push_back("descr_offices_ex.txt: office '" + current->id + "': " + key +
                                " '" + value + "' is not an unsigned integer; keeping default");
            }
            else if (equals_nocase(key, "rank")) {
                current->rank = number;
            }
            else if (equals_nocase(key, "quantity")) {
                current->quantity = number;
            }
            else {
                current->duration = number;
            }
        }
        else if (equals_nocase(key, "sittings")) {
            int32_t number = 0;
            if (!parse_int(value, number)) {
                notes.push_back("descr_offices_ex.txt: office '" + current->id + "': sittings '" + value +
                                "' is not an integer; keeping default");
            }
            else {
                current->sittings = number;
            }
        }
        else if (equals_nocase(key, "restrictions")) {
            current->restrictions = split_list(value);
        }
        else if (equals_nocase(key, "benefits")) {
            current->benefits = split_list(value);
        }
        else {
            notes.push_back("descr_offices_ex.txt: office '" + current->id + "': unknown field '" + key +
                            "'; ignored");
        }
    }
    if (offices.size() > kMaxOffices) {
        notes.push_back("descr_offices_ex.txt: " + std::to_string(offices.size()) +
                        " offices exceed the engine metadata limit (" + std::to_string(kMaxOffices) + ")");
        return false;
    }
    for (const Office& office : offices) {
        if (!check_office(office, notes)) return false;
    }
    notes.push_back("V3 metadata: " + std::to_string(offices.size()) +
                    " custom office(s) from " + path);
    return true;
}

bool known_role(const std::string& role) {
    return equals_nocase(role, "senate") || equals_nocase(role, "papacy");
}

RoleMode* find_mode(std::vector<RoleMode>& modes, const std::string& scope, const std::string& role) {
    for (RoleMode& mode : modes) {
        if (equals_nocase(mode.scope, scope) && equals_nocase(mode.role, role)) return &mode;
    }
    return nullptr;
}

RoleAssignment* find_assignment(std::vector<RoleAssignment>& assignments, const std::string& scope,
                                const std::string& role, const std::string& holder) {
    for (RoleAssignment& assignment : assignments) {
        if (equals_nocase(assignment.scope, scope) && equals_nocase(assignment.role, role) &&
            equals_nocase(assignment.holder, holder)) {
            return &assignment;
        }
    }
    return nullptr;
}

bool parse_role_overlay(const std::vector<std::string>& lines, const std::string& path,
                        std::vector<RoleMode>& modes, std::vector<RoleAssignment>& assignments,
                        std::vector<std::string>& notes) {
    std::string scope;  // empty == global
    for (const std::string& raw : lines) {
        const std::string line = strip_comment(raw);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            const std::string inner = trim(line.substr(1, line.size() - 2));
            const std::string section = first_token(inner);
            const std::string rest = rest_after_first_token(inner);
            if (equals_nocase(section, "global")) {
                scope.clear();
            }
            else if (equals_nocase(section, "campaign")) {
                if (rest.empty()) {
                    notes.push_back("descr_engine_variants_records_ex.txt: [campaign] needs a folder "
                                    "name; section ignored");
                    scope.clear();
                }
                else {
                    scope = rest;
                }
            }
            else {
                notes.push_back("descr_engine_variants_records_ex.txt: unknown section '[" + inner +
                                "]'; ignored");
                scope.clear();
            }
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            notes.push_back("descr_engine_variants_records_ex.txt: line without '=' ignored: '" + line + "'");
            continue;
        }
        const std::string key = trim(line.substr(0, equals));
        const std::string value = trim(line.substr(equals + 1));
        const std::string first = first_token(key);
        const size_t dot = first.find('.');
        if (dot == std::string::npos) {
            notes.push_back("descr_engine_variants_records_ex.txt: expected 'role.key', got '" + first +
                            "'; ignored");
            continue;
        }
        const std::string role = lower_ascii(first.substr(0, dot));
        const std::string field = first.substr(dot + 1);
        if (!known_role(role)) {
            notes.push_back("descr_engine_variants_records_ex.txt: unknown role '" + role +
                            "'; entry ignored");
            continue;
        }
        if (equals_nocase(field, "mode")) {
            RoleMode mode;
            mode.scope = scope;
            mode.role = role;
            if (equals_nocase(value, "override")) {
                mode.override_mode = true;
            }
            else if (equals_nocase(value, "fallback")) {
                mode.override_mode = false;
            }
            else {
                notes.push_back("descr_engine_variants_records_ex.txt: " + role +
                                ".mode expects override or fallback, got '" + value + "'; ignored");
                continue;
            }
            RoleMode* existing = find_mode(modes, scope, role);
            if (existing != nullptr) {
                notes.push_back("descr_engine_variants_records_ex.txt: duplicate " + role +
                                ".mode in scope '" + (scope.empty() ? "global" : scope) +
                                "'; last value wins");
                *existing = mode;
            }
            else {
                modes.push_back(std::move(mode));
            }
        }
        else {
            RoleAssignment assignment;
            assignment.scope = scope;
            assignment.role = role;
            assignment.holder = field;
            assignment.subjects = split_list(value);
            RoleAssignment* existing = find_assignment(assignments, scope, role, field);
            if (existing != nullptr) {
                notes.push_back("descr_engine_variants_records_ex.txt: duplicate " + role +
                                " assignment for holder '" + field + "' in scope '" +
                                (scope.empty() ? "global" : scope) + "'; last value wins");
                *existing = assignment;
            }
            else {
                assignments.push_back(std::move(assignment));
            }
        }
    }
    if (modes.size() > kMaxModes) {
        notes.push_back("descr_engine_variants_records_ex.txt: " + std::to_string(modes.size()) +
                        " role mode(s) exceed the engine metadata limit (" + std::to_string(kMaxModes) + ")");
        return false;
    }
    if (assignments.size() > kMaxAssignments) {
        notes.push_back("descr_engine_variants_records_ex.txt: " + std::to_string(assignments.size()) +
                        " role assignment(s) exceed the engine metadata limit (" +
                        std::to_string(kMaxAssignments) + ")");
        return false;
    }
    for (const RoleMode& mode : modes) {
        const std::string where = "descr_engine_variants_records_ex.txt: " + mode.role + ".mode";
        if (!check_string(mode.scope, where, notes) || !check_string(mode.role, where, notes)) return false;
    }
    for (const RoleAssignment& assignment : assignments) {
        const std::string where = "descr_engine_variants_records_ex.txt: " + assignment.role + " assignment '" +
                                  assignment.holder + "'";
        if (!check_string(assignment.scope, where, notes) || !check_string(assignment.role, where, notes) ||
            !check_string(assignment.holder, where, notes)) {
            return false;
        }
        if (assignment.subjects.size() > kMaxSubjects) {
            notes.push_back(where + ": more than " + std::to_string(kMaxSubjects) +
                            " subjects; the engine would reject the metadata block");
            return false;
        }
        for (const std::string& subject : assignment.subjects) {
            if (!check_string(subject, where + " subject", notes)) return false;
        }
    }
    notes.push_back("V3 metadata: " + std::to_string(modes.size()) + " role mode(s), " +
                    std::to_string(assignments.size()) + " role assignment(s) from " + path);
    return true;
}

}  // namespace

bool build_v3_metadata(const std::vector<std::string>& data_dirs, SaveHeader& header,
                       std::vector<std::string>& notes) {
    header.offices.clear();
    header.role_modes.clear();
    header.role_assignments.clear();

    if (data_dirs.empty()) {
        notes.push_back("V3 metadata: no data directories supplied; writing an empty metadata block");
        return true;
    }

    bool ok = true;
    std::vector<std::string> lines;
    std::string path;
    if (read_overlay_file(data_dirs, "descr_offices_ex.txt", lines, path)) {
        // A file that exists but yields no definitions is just an empty registry.
        if (!parse_offices(lines, path, header.offices, notes)) ok = false;
    }
    else {
        notes.push_back("V3 metadata: descr_offices_ex.txt not found in the data directories; "
                        "writing no custom offices");
    }
    lines.clear();
    path.clear();
    if (read_overlay_file(data_dirs, "descr_engine_variants_records_ex.txt", lines, path)) {
        if (!parse_role_overlay(lines, path, header.role_modes, header.role_assignments, notes)) ok = false;
    }
    else {
        notes.push_back("V3 metadata: descr_engine_variants_records_ex.txt not found in the data "
                        "directories; writing no role overlay");
    }

    if (!ok) {
        // Never hand back a partially built block the engine might reject.
        header.offices.clear();
        header.role_modes.clear();
        header.role_assignments.clear();
    }
    return ok;
}

}  // namespace savedit
