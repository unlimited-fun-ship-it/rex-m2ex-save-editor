#include "web_ui.hpp"
#include "update.hpp"
#include "auto_data.hpp"
#include "base64.hpp"
#include "campaign.hpp"
#include "campaign_script.hpp"
#include "data_files.hpp"
#include "data_hash.hpp"
#include "diplomacy.hpp"
#include "editions.hpp"
#include "messages.hpp"
#include "lowlevel.hpp"
#include "lzo1x.hpp"
#include "json_min.hpp"
#include "save_format.hpp"

// Optional shared V3-metadata builder (offices + role overlay) from the data
// workstream. When v3_metadata.cpp is built (CMake defines
// SAVEDIT_HAS_V3_METADATA_BUILDER) the converter embeds metadata from the game
// data files through it; otherwise the transport falls back to reading
// descr_offices_ex.txt itself and finally to an empty metadata block.
#ifdef SAVEDIT_HAS_V3_METADATA_BUILDER
#include "v3_metadata.hpp"
#endif

// The REX world parser/edit writer (world_rex.*) lands independently of this
// file: probe for it at compile time so the API transport keeps building on a
// tree where the parser has not been added yet, and automatically reports and
// edits REX campaign data once it is present.
//
//   world_rex.hpp      read API (read_rex_world/rex_report_json) - optional
//   world_rex_edit.hpp/.cpp
//                      edit adapter (apply_rex_edit_json) - optional. The
//                      build defines SAVEDIT_HAS_WORLD_REX_EDIT only when the
//                      .cpp is present, so the transport never links an
//                      undefined adapter. It takes precedence over the
//                      fixed-width RexEdit path below.
//   SAVEDIT_DISABLE_REX_EDITING
//                      explicit opt-out for exotic builds.
#if defined(__has_include)
#if __has_include("world_rex.hpp")
#include "world_rex.hpp"
#define SAVEDIT_HAS_WORLD_REX 1
#if !defined(SAVEDIT_DISABLE_REX_EDITING)
#define SAVEDIT_HAS_REX_EDITING 1
#endif
#endif
#endif
// Set by CMakeLists.txt when world_rex_edit.cpp exists (checked there so the
// compiler include can never be satisfied without a matching definition).
#ifdef SAVEDIT_HAS_WORLD_REX_EDIT
#include "world_rex_edit.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "ws2_32.lib")
using socket_t = SOCKET;
using socklen_t = int;
#define CLOSE_SOCKET closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
#define INVALID_SOCKET (-1)
#define CLOSE_SOCKET close
#endif

namespace {

constexpr int kDefaultPort = 8765;
constexpr size_t kMaxBody = 256u * 1024u * 1024u;

// Result of the opt-in startup update check, exposed to the browser through
// /api/update/startup.  No update is installed by this path.
savedit::UpdateCheck g_startup_update_check;
std::string g_startup_update_mode = "off";
bool g_startup_update_ran = false;

bool send_all(socket_t socket, const void* data, size_t size) {
    const char* bytes = static_cast<const char*>(data);
    while (size > 0) {
#ifdef _WIN32
        const int sent = send(socket, bytes, int(size), 0);
#else
        const ssize_t sent = send(socket, bytes, size, 0);
#endif
        if (sent <= 0) return false;
        bytes += sent;
        size -= size_t(sent);
    }
    return true;
}

void respond(socket_t socket, int status, const std::string& content_type, const std::string& body,
             const std::string& extra_headers = {}) {
    std::ostringstream head;
    head << "HTTP/1.1 " << status << (status == 200 ? " OK" : status == 400 ? " Bad Request" : " Error") << "\r\n";
    head << "Content-Type: " << content_type << "\r\n";
    head << "Content-Length: " << body.size() << "\r\n";
    head << "Cache-Control: no-store\r\n";
    head << "Connection: close\r\n";
    if (!extra_headers.empty()) head << extra_headers;
    head << "\r\n";
    const std::string header = head.str();
    if (!send_all(socket, header.data(), header.size())) return;
    send_all(socket, body.data(), body.size());
}


bool parse_int(const std::string& text, int& value) {
    if (text.empty()) return false;
    try {
        size_t used = 0;
        value = std::stoi(text, &used);
        return used == text.size();
    }
    catch (...) {
        return false;
    }
}

bool parse_float(const std::string& text, float& value) {
    if (text.empty()) return false;
    try {
        size_t used = 0;
        value = std::stof(text, &used);
        return used == text.size();
    }
    catch (...) {
        return false;
    }
}

// Parses "1=1000,2=2500" into pairs. Used by the HTTP edit headers and CLI.
bool parse_pair_list(const std::string& text, std::vector<std::pair<uint32_t, int32_t>>& out) {
    size_t start = 0;
    while (start <= text.size()) {
        const size_t comma = text.find(',', start);
        const std::string item = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!item.empty()) {
            const size_t equals = item.find('=');
            if (equals == std::string::npos) return false;
            int key = 0;
            int value = 0;
            if (!parse_int(item.substr(0, equals), key)) return false;
            if (!parse_int(item.substr(equals + 1), value)) return false;
            if (key < 0) return false;
            out.emplace_back(uint32_t(key), int32_t(value));
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return true;
}

// "0:0=55;1:2=30" -> character age edits.
bool parse_character_age_list(const std::string& text, std::vector<savedit::CharacterEdit>& out) {
    size_t start = 0;
    while (start <= text.size()) {
        const size_t semicolon = text.find(';', start);
        const std::string item =
            text.substr(start, semicolon == std::string::npos ? std::string::npos : semicolon - start);
        if (!item.empty()) {
            const size_t equals = item.find('=');
            if (equals == std::string::npos) return false;
            const std::string key = item.substr(0, equals);
            const size_t colon = key.find(':');
            if (colon == std::string::npos) return false;
            int faction = 0;
            int character = 0;
            int age = 0;
            if (!parse_int(key.substr(0, colon), faction)) return false;
            if (!parse_int(key.substr(colon + 1), character)) return false;
            if (!parse_int(item.substr(equals + 1), age)) return false;
            if (faction < 0 || character < 0) return false;
            savedit::CharacterEdit edit;
            edit.faction_index = uint32_t(faction);
            edit.character_index = uint32_t(character);
            edit.set_age = true;
            edit.age = age;
            out.push_back(edit);
        }
        if (semicolon == std::string::npos) break;
        start = semicolon + 1;
    }
    return true;
}

// "0:0=100,140;1:2=90,80" -> character position edits.
bool parse_character_pos_list(const std::string& text, std::vector<savedit::CharacterEdit>& out) {
    size_t start = 0;
    while (start <= text.size()) {
        const size_t semicolon = text.find(';', start);
        const std::string item =
            text.substr(start, semicolon == std::string::npos ? std::string::npos : semicolon - start);
        if (!item.empty()) {
            const size_t equals = item.find('=');
            if (equals == std::string::npos) return false;
            const std::string key = item.substr(0, equals);
            const size_t colon = key.find(':');
            if (colon == std::string::npos) return false;
            int faction = 0;
            int character = 0;
            if (!parse_int(key.substr(0, colon), faction)) return false;
            if (!parse_int(key.substr(colon + 1), character)) return false;
            const std::string value = item.substr(equals + 1);
            const size_t comma = value.find(',');
            if (comma == std::string::npos) return false;
            int sx = 0;
            int sy = 0;
            if (!parse_int(value.substr(0, comma), sx)) return false;
            if (!parse_int(value.substr(comma + 1), sy)) return false;
            if (faction < 0 || character < 0) return false;
            savedit::CharacterEdit edit;
            edit.faction_index = uint32_t(faction);
            edit.character_index = uint32_t(character);
            edit.set_position = true;
            edit.sx = sx;
            edit.sy = sy;
            // A position and an age edit for the same character merge.
            bool merged = false;
            for (savedit::CharacterEdit& existing : out) {
                if (existing.faction_index == edit.faction_index &&
                    existing.character_index == edit.character_index) {
                    existing.set_position = true;
                    existing.sx = sx;
                    existing.sy = sy;
                    merged = true;
                    break;
                }
            }
            if (!merged) out.push_back(edit);
        }
        if (semicolon == std::string::npos) break;
        start = semicolon + 1;
    }
    return true;
}

// ---- v2 JSON API helpers --------------------------------------------------
//
// The HTTP transport for POST /api/report and POST /api/apply-json, plus the
// headless --report-v2 / --apply-json CLI modes, share everything below: the
// request JSON schema (WEB_API.md "Edit JSON schema") is converted here into
// savedit::CampaignEditV2, applied in memory, and only then written out. A
// failed request therefore can never leave a partial output file behind.

// Defined below the request helpers; declared here for handle_v2_api.
std::string combined_report_json(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                                 const savedit::CampaignState& campaign, bool include_layout,
                                 const std::string& filename = "uploaded.sav", bool v2 = false);
std::string combined_report_json_with_campaign(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                                               const std::string& campaign_json, const std::string& filename);
std::string degraded_campaign_json(const savedit::SaveHeader& header, const std::string& reason);

// ---- data-directory + conversion plumbing ---------------------------------
// Auto-detection is best-effort (`detect_data_dirs_for_save` never throws and
// returns empty dirs until the data workstream implements it); an explicit
// data-dir list always wins over detection.

struct DataDirContext {
    savedit::DataOptions options;     // effective dirs handed to the parsers
    std::vector<std::string> notes;   // discovery trace / warnings
    bool auto_detected = false;       // dirs came from save-path detection
    bool config_detected = false;     // dirs came from the editor config roots
};

struct SaveConversion {
    std::vector<uint8_t> data;        // converted save bytes (only on success)
    std::vector<std::string> warnings;  // user-facing notes (empty metadata, dropped offices, ...)
    uint16_t source_magic = 0;
    uint16_t target_magic = 0;
    bool no_op = false;               // already in the requested container
    int64_t metadata_bytes = 0;       // inserted (V3) or removed (V2) metadata block size
    size_t markers_rebased = 0;       // integrity-marker start words rewritten
    size_t custom_offices = 0;        // metadata offices carried/dropped
    size_t role_entries = 0;          // metadata role modes + assignments
};

std::string file_basename(const std::string& path);
bool path_exists(const std::string& path);
std::vector<std::string> split_overlay_dirs(const std::string& text);
// Parses the optional "data_dir" (string) and "data_dirs" (array of strings)
// members of a v2 request/CLI flag into DataOptions. Returns false + error on a
// schema type error.
bool read_data_options(const savedit::JsonValue* data_dir, const savedit::JsonValue* data_dirs,
                       savedit::DataOptions& options, std::string& error);
// Explicit dirs win; otherwise auto-detect from save_path (empty path = none).
DataDirContext resolve_data_dirs(const savedit::DataOptions& explicit_options, const std::string& save_path);
// Extracts the save bytes of a v2 request: inline "save_b64" or server-local
// "save_path" (read from disk). `save_path` is returned for auto-detection.
bool load_request_save(const savedit::JsonValue& request, std::vector<uint8_t>& save,
                       std::string& save_path, std::string& error);
// V2 <-> V3 conversion through save_format's apply_edits path, with the extra
// repairs a container change needs: legacy/ranged integrity-marker rebase and
// M2EX world-checksum refresh when a V3 metadata block is removed, and empty/
// data-file-built metadata insertion for V2 -> V3. Throws std::runtime_error on
// invalid input; the converted bytes are always re-parsed before returning.
SaveConversion convert_save(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                            uint16_t target_magic, const DataDirContext& dirs);
std::string with_report_additions(const std::string& campaign_json, const savedit::SaveHeader& header,
                                  const DataDirContext& dirs);
std::vector<savedit::Office> load_office_data_files(const std::vector<std::string>& dirs,
                                                    std::vector<std::string>& notes);

std::vector<uint8_t> read_file(const std::string& path);

// Campaign-object JSON for the v2 report endpoints/CLI. Dispatches on the
// engine variant: M2EX uses read_campaign_v2/campaign_json_v2, REX uses the
// REX world parser (read_rex_world/rex_report_json) when it is linked in.
std::string v2_campaign_report_json(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                                    const DataDirContext& dirs);

// The parser source may add the turns_per_year edit field to CampaignEditV2
// additively; detect it at compile time so the transport keeps building while
// the struct does not expose it yet and returns a clean 400 in that case.
namespace detail {

template <typename T, typename = void>
struct has_set_turns_per_year : std::false_type {};

template <typename T>
struct has_set_turns_per_year<T, std::void_t<decltype(std::declval<T&>().set_turns_per_year)>> : std::true_type {};

template <typename T, typename = void>
struct has_points : std::false_type {};

template <typename T>
struct has_points<T, std::void_t<decltype(std::declval<T&>().points)>> : std::true_type {};

// m2-parser adds TraitEdit::points additively: when the linked struct exposes
// it, pass a raw points value through (the applier uses it when > 0 and derives
// points from the level via the trait DB otherwise). Requests without "points"
// keep using level only.
template <typename Trait>
bool apply_trait_points_edit(Trait& trait, int32_t points) {
    if constexpr (has_points<Trait>::value) {
        trait.points = points;
        return true;
    }
    else {
        (void)trait;
        (void)points;
        return false;
    }
}

template <typename Edit>
bool apply_turns_per_year_edit(Edit& edit, int32_t value) {
    if constexpr (has_set_turns_per_year<Edit>::value) {
        edit.set_turns_per_year = true;
        edit.turns_per_year = value;
        return true;
    }
    else {
        (void)edit;
        (void)value;
        return false;
    }
}

template <typename Edit>
bool campaign_edit_v2_has_changes(const Edit& edit) {
    if (edit.set_turn || edit.set_year || edit.set_season) return true;
    if (!edit.factions.empty() || !edit.settlements.empty() || !edit.characters.empty() || !edit.armies.empty()) {
        return true;
    }
    if constexpr (has_set_turns_per_year<Edit>::value) {
        if (edit.set_turns_per_year) return true;
    }
    return false;
}

}  // namespace detail

std::string json_error_text(const std::string& message) {
    savedit::JsonValue object = savedit::JsonValue::make_object();
    object.members.emplace_back("error", savedit::JsonValue::make_string(message));
    return savedit::dump_json(object);
}

void respond_json_error(socket_t client, int status, const std::string& message) {
    respond(client, status, "application/json", json_error_text(message));
}

bool json_read_i32(const savedit::JsonValue& value, int32_t& out) {
    int64_t number = 0;
    if (!value.get_int64(number) || number < int64_t(std::numeric_limits<int32_t>::min()) ||
        number > int64_t(std::numeric_limits<int32_t>::max())) {
        return false;
    }
    out = int32_t(number);
    return true;
}

bool json_read_u32(const savedit::JsonValue& value, uint32_t& out) {
    int64_t number = 0;
    if (!value.get_int64(number) || number < 0 ||
        number > int64_t(std::numeric_limits<uint32_t>::max())) {
        return false;
    }
    out = uint32_t(number);
    return true;
}

bool json_read_bool(const savedit::JsonValue& value, bool& out) {
    if (!value.is_bool()) return false;
    out = value.boolean;
    return true;
}

// Parses the "edits" object into CampaignEditV2. Unknown members are ignored
// for forward compatibility; type/range errors become a message for the 400.
bool parse_campaign_edit_json(const savedit::JsonValue& root, savedit::CampaignEditV2& edit,
                              std::string& error) {
    if (!root.is_object()) {
        error = "\"edits\" must be a JSON object";
        return false;
    }
    const auto set_error = [&error](const std::string& text) {
        error = text;
        return false;
    };

    if (const savedit::JsonValue* value = root.find("turn")) {
        if (!json_read_u32(*value, edit.turn)) return set_error("edits.turn must be an unsigned integer");
        edit.set_turn = true;
    }
    if (const savedit::JsonValue* value = root.find("year")) {
        double number = 0.0;
        if (!value->get_double(number) || number < -1.0e9 || number > 1.0e9) {
            return set_error("edits.year must be a number");
        }
        edit.set_year = true;
        edit.year_value = float(number);
    }
    if (const savedit::JsonValue* value = root.find("season")) {
        if (!json_read_i32(*value, edit.season_value)) return set_error("edits.season must be an integer");
        edit.set_season = true;
    }
    if (const savedit::JsonValue* value = root.find("turns_per_year")) {
        int32_t number = 0;
        if (!json_read_i32(*value, number)) return set_error("edits.turns_per_year must be an integer");
        if (!detail::apply_turns_per_year_edit(edit, number)) {
            return set_error(
                "edits.turns_per_year is not supported by this build: the v2 parser does not expose that edit");
        }
    }

    if (const savedit::JsonValue* value = root.find("factions")) {
        if (!value->is_array()) return set_error("edits.factions must be an array");
        for (size_t i = 0; i < value->items.size(); ++i) {
            const savedit::JsonValue& item = value->items[i];
            const std::string where = "edits.factions[" + std::to_string(i) + "]";
            if (!item.is_object()) return set_error(where + " must be an object");
            savedit::FactionEditV2 faction;
            const savedit::JsonValue* index = item.find("index");
            if (index == nullptr) return set_error(where + ".index is required");
            if (!json_read_u32(*index, faction.index)) {
                return set_error(where + ".index must be an unsigned integer");
            }
            if (const savedit::JsonValue* gold = item.find("gold")) {
                if (!json_read_i32(*gold, faction.gold)) return set_error(where + ".gold must be an integer");
                faction.set_gold = true;
            }
            if (const savedit::JsonValue* status = item.find("status")) {
                if (!json_read_i32(*status, faction.status)) {
                    return set_error(where + ".status must be an integer");
                }
                faction.set_status = true;
            }
            edit.factions.push_back(std::move(faction));
        }
    }

    if (const savedit::JsonValue* value = root.find("settlements")) {
        if (!value->is_array()) return set_error("edits.settlements must be an array");
        for (size_t i = 0; i < value->items.size(); ++i) {
            const savedit::JsonValue& item = value->items[i];
            const std::string where = "edits.settlements[" + std::to_string(i) + "]";
            if (!item.is_object()) return set_error(where + " must be an object");
            savedit::SettlementEditV2 settlement;
            const savedit::JsonValue* index = item.find("index");
            if (index == nullptr) return set_error(where + ".index is required");
            if (!json_read_u32(*index, settlement.index)) {
                return set_error(where + ".index must be an unsigned integer");
            }
            if (const savedit::JsonValue* owner = item.find("owner")) {
                if (!json_read_i32(*owner, settlement.owner) || settlement.owner < 0) {
                    return set_error(where + ".owner must be a non-negative faction index");
                }
                settlement.set_owner = true;
            }
            if (const savedit::JsonValue* population = item.find("population")) {
                if (!json_read_i32(*population, settlement.population)) {
                    return set_error(where + ".population must be an integer");
                }
                settlement.set_population = true;
            }
            if (const savedit::JsonValue* level = item.find("level")) {
                if (!json_read_i32(*level, settlement.level)) {
                    return set_error(where + ".level must be an integer");
                }
                settlement.set_level = true;
            }
            if (const savedit::JsonValue* castle = item.find("castle")) {
                if (!json_read_bool(*castle, settlement.castle)) {
                    return set_error(where + ".castle must be a boolean");
                }
                settlement.set_castle = true;
            }
            if (const savedit::JsonValue* buildings = item.find("buildings")) {
                if (!buildings->is_array()) return set_error(where + ".buildings must be an array");
                for (size_t b = 0; b < buildings->items.size(); ++b) {
                    const savedit::JsonValue& building_item = buildings->items[b];
                    const std::string building_where = where + ".buildings[" + std::to_string(b) + "]";
                    if (!building_item.is_object()) return set_error(building_where + " must be an object");
                    savedit::BuildingEdit building;
                    // Buildings are addressed by numeric id for M2EX, but the REX
                    // edit adapter also accepts a building 'name' (add/remove),
                    // because the REX report exposes names and the adapter resolves
                    // them from the raw request JSON. A name-only entry therefore
                    // leaves id = -1 here; the M2EX applier then fails cleanly.
                    const savedit::JsonValue* id = building_item.find("id");
                    if (id != nullptr) {
                        if (!json_read_i32(*id, building.id)) {
                            return set_error(building_where + ".id must be an integer");
                        }
                    }
                    else if (building_item.find("name") == nullptr) {
                        return set_error(building_where + ".id is required (or a 'name' for REX saves)");
                    }
                    if (const savedit::JsonValue* level = building_item.find("level")) {
                        if (!json_read_i32(*level, building.level)) {
                            return set_error(building_where + ".level must be an integer");
                        }
                    }
                    if (const savedit::JsonValue* remove = building_item.find("remove")) {
                        if (!json_read_bool(*remove, building.remove)) {
                            return set_error(building_where + ".remove must be a boolean");
                        }
                    }
                    settlement.buildings.push_back(std::move(building));
                }
            }
            edit.settlements.push_back(std::move(settlement));
        }
    }

    if (const savedit::JsonValue* value = root.find("characters")) {
        if (!value->is_array()) return set_error("edits.characters must be an array");
        for (size_t i = 0; i < value->items.size(); ++i) {
            const savedit::JsonValue& item = value->items[i];
            const std::string where = "edits.characters[" + std::to_string(i) + "]";
            if (!item.is_object()) return set_error(where + " must be an object");
            savedit::CharacterEditV2 character;
            const savedit::JsonValue* faction = item.find("faction");
            if (faction == nullptr) return set_error(where + ".faction is required");
            if (!json_read_u32(*faction, character.faction_index)) {
                return set_error(where + ".faction must be an unsigned integer");
            }
            const savedit::JsonValue* index = item.find("index");
            if (index == nullptr) return set_error(where + ".index is required");
            if (!json_read_u32(*index, character.character_index)) {
                return set_error(where + ".index must be an unsigned integer");
            }
            if (const savedit::JsonValue* age = item.find("age")) {
                if (!json_read_i32(*age, character.age)) return set_error(where + ".age must be an integer");
                character.set_age = true;
            }
            const savedit::JsonValue* sx = item.find("sx");
            const savedit::JsonValue* sy = item.find("sy");
            if ((sx == nullptr) != (sy == nullptr)) {
                return set_error(where + ".sx and " + where + ".sy must be given together");
            }
            if (sx != nullptr && sy != nullptr) {
                if (!json_read_i32(*sx, character.sx) || !json_read_i32(*sy, character.sy)) {
                    return set_error(where + ".sx/.sy must be integers");
                }
                character.set_position = true;
            }
            if (const savedit::JsonValue* traits = item.find("traits")) {
                if (!traits->is_array()) return set_error(where + ".traits must be an array");
                for (size_t t = 0; t < traits->items.size(); ++t) {
                    const savedit::JsonValue& trait_item = traits->items[t];
                    const std::string trait_where = where + ".traits[" + std::to_string(t) + "]";
                    if (!trait_item.is_object()) return set_error(trait_where + " must be an object");
                    savedit::TraitEdit trait;
                    const savedit::JsonValue* id = trait_item.find("id");
                    if (id == nullptr) return set_error(trait_where + ".id is required");
                    if (!json_read_i32(*id, trait.id)) return set_error(trait_where + ".id must be an integer");
                    if (const savedit::JsonValue* level = trait_item.find("level")) {
                        if (!json_read_i32(*level, trait.level)) {
                            return set_error(trait_where + ".level must be an integer");
                        }
                    }
                    if (const savedit::JsonValue* points = trait_item.find("points")) {
                        int32_t points_value = 0;
                        if (!json_read_i32(*points, points_value) || points_value < 0) {
                            return set_error(trait_where + ".points must be a non-negative integer");
                        }
                        if (!detail::apply_trait_points_edit(trait, points_value)) {
                            return set_error(trait_where +
                                             ".points is not supported by this build: the v2 parser does not "
                                             "expose trait points");
                        }
                    }
                    if (const savedit::JsonValue* remove = trait_item.find("remove")) {
                        if (!json_read_bool(*remove, trait.remove)) {
                            return set_error(trait_where + ".remove must be a boolean");
                        }
                    }
                    character.traits.push_back(std::move(trait));
                }
            }
            if (const savedit::JsonValue* ancillaries = item.find("ancillaries")) {
                if (!ancillaries->is_array()) return set_error(where + ".ancillaries must be an array");
                for (size_t a = 0; a < ancillaries->items.size(); ++a) {
                    const savedit::JsonValue& ancillary_item = ancillaries->items[a];
                    const std::string ancillary_where = where + ".ancillaries[" + std::to_string(a) + "]";
                    if (!ancillary_item.is_object()) return set_error(ancillary_where + " must be an object");
                    savedit::AncillaryEdit ancillary;
                    const savedit::JsonValue* id = ancillary_item.find("id");
                    if (id == nullptr) return set_error(ancillary_where + ".id is required");
                    if (!json_read_i32(*id, ancillary.id)) {
                        return set_error(ancillary_where + ".id must be an integer");
                    }
                    if (const savedit::JsonValue* remove = ancillary_item.find("remove")) {
                        if (!json_read_bool(*remove, ancillary.remove)) {
                            return set_error(ancillary_where + ".remove must be a boolean");
                        }
                    }
                    character.ancillaries.push_back(std::move(ancillary));
                }
            }
            edit.characters.push_back(std::move(character));
        }
    }

    if (const savedit::JsonValue* value = root.find("armies")) {
        if (!value->is_array()) return set_error("edits.armies must be an array");
        for (size_t i = 0; i < value->items.size(); ++i) {
            const savedit::JsonValue& item = value->items[i];
            const std::string where = "edits.armies[" + std::to_string(i) + "]";
            if (!item.is_object()) return set_error(where + " must be an object");
            savedit::ArmyEditV2 army;
            const savedit::JsonValue* faction = item.find("faction");
            if (faction == nullptr) return set_error(where + ".faction is required");
            if (!json_read_u32(*faction, army.faction_index)) {
                return set_error(where + ".faction must be an unsigned integer");
            }
            const savedit::JsonValue* index = item.find("index");
            if (index == nullptr) return set_error(where + ".index is required");
            if (!json_read_u32(*index, army.army_index)) {
                return set_error(where + ".index must be an unsigned integer");
            }
            if (const savedit::JsonValue* units = item.find("units")) {
                if (!units->is_array()) return set_error(where + ".units must be an array");
                for (size_t u = 0; u < units->items.size(); ++u) {
                    const savedit::JsonValue& unit_item = units->items[u];
                    const std::string unit_where = where + ".units[" + std::to_string(u) + "]";
                    if (!unit_item.is_object()) return set_error(unit_where + " must be an object");
                    savedit::UnitEdit unit;
                    // Units are addressed by numeric id for M2EX, but the REX
                    // report exposes unit *names* only (unit_details carry no
                    // stable numeric id) and the REX edit adapter resolves names
                    // from the raw request JSON. A missing id is therefore not a
                    // schema error here: leave id = -1 and let the
                    // engine-specific applier resolve it (or produce its own
                    // precise error).
                    unit.id = -1;
                    if (const savedit::JsonValue* id = unit_item.find("id")) {
                        if (!json_read_i32(*id, unit.id)) {
                            return set_error(unit_where + ".id must be an integer");
                        }
                    }
                    if (const savedit::JsonValue* count = unit_item.find("count")) {
                        if (!json_read_i32(*count, unit.count)) {
                            return set_error(unit_where + ".count must be an integer");
                        }
                    }
                    if (const savedit::JsonValue* remove = unit_item.find("remove")) {
                        if (!json_read_bool(*remove, unit.remove)) {
                            return set_error(unit_where + ".remove must be a boolean");
                        }
                    }
                    army.units.push_back(std::move(unit));
                }
            }
            edit.armies.push_back(std::move(army));
        }
    }

    return true;
}

// Resolves "target" / "convert": {"to": ...} from both the request object and
// the nested edits object (WEB_API.md places them in the edit schema; accepting
// them at the body level as well keeps hand-written curl requests simple).
// Conflicting values are an error rather than silent last-wins.
bool resolve_target_setting(const savedit::JsonValue& body, const savedit::JsonValue& edits, std::string& target,
                            std::string& error) {
    std::string found;
    bool have = false;
    const auto consider = [&](const std::string& where, const savedit::JsonValue& value) {
        if (!value.is_string()) {
            error = where + " must be a string";
            return false;
        }
        const std::string& text = value.text;
        if (text != "keep" && text != "v2" && text != "v3") {
            error = where + " must be one of \"keep\", \"v2\", \"v3\"";
            return false;
        }
        if (have && found != text) {
            error = where + " conflicts with another target/convert setting";
            return false;
        }
        found = text;
        have = true;
        return true;
    };
    const auto process = [&](const savedit::JsonValue& source, const std::string& prefix) {
        if (!source.is_object()) return true;
        if (const savedit::JsonValue* value = source.find("target")) {
            if (!consider(prefix + "target", *value)) return false;
        }
        if (const savedit::JsonValue* convert = source.find("convert")) {
            if (!convert->is_object()) {
                error = prefix + "convert must be an object";
                return false;
            }
            if (const savedit::JsonValue* to = convert->find("to")) {
                if (!consider(prefix + "convert.to", *to)) return false;
            }
        }
        return true;
    };
    if (!process(edits, "edits.")) return false;
    if (&body != &edits && !process(body, "")) return false;
    target = have ? found : "keep";
    return true;
}

struct V2EditRequest {
    savedit::CampaignEditV2 edit;
    std::string target = "keep";  // "keep" | "v2" | "v3"
    std::string data_dir;
    std::vector<std::string> data_dirs;  // ordered overlay; takes precedence over data_dir
    std::string filename;
};

// Parses a v2 edit request JSON object. `require_edits_member` is true for the
// HTTP body (which wraps the schema in "edits") and false for a bare --edits
// file (which may be either the wrapper or the edit schema itself).
bool parse_edit_request(const savedit::JsonValue& body, bool require_edits_member, V2EditRequest& request,
                        std::string& error) {
    if (!body.is_object()) {
        error = "request body must be a JSON object";
        return false;
    }
    const savedit::JsonValue* edits = body.find("edits");
    const savedit::JsonValue* edit_root = nullptr;
    if (edits != nullptr) {
        if (!edits->is_object()) {
            error = "\"edits\" must be a JSON object";
            return false;
        }
        edit_root = edits;
    }
    else if (require_edits_member) {
        error = "\"edits\" is required";
        return false;
    }
    else {
        edit_root = &body;
    }
    if (const savedit::JsonValue* value = body.find("data_dir")) {
        if (!value->is_string()) {
            error = "\"data_dir\" must be a string";
            return false;
        }
        request.data_dir = value->text;
    }
    if (const savedit::JsonValue* value = body.find("data_dirs")) {
        if (!value->is_array()) {
            error = "\"data_dirs\" must be an array of strings";
            return false;
        }
        std::vector<std::string> dirs;
        for (const savedit::JsonValue& item : value->items) {
            if (!item.is_string()) {
                error = "\"data_dirs\" must be an array of strings";
                return false;
            }
            if (!item.text.empty()) dirs.push_back(item.text);
        }
        request.data_dirs = std::move(dirs);
    }
    if (const savedit::JsonValue* value = body.find("filename")) {
        if (!value->is_string()) {
            error = "\"filename\" must be a string";
            return false;
        }
        request.filename = value->text;
    }
    if (!parse_campaign_edit_json(*edit_root, request.edit, error)) return false;
    return resolve_target_setting(body, *edit_root, request.target, error);
}

// Keeps the X-Save-Filename / Content-Disposition value header-safe: strip any
// path, control characters and quoting characters, collapse anything outside a
// conservative filename alphabet to '_', enforce a sane length.
std::string sanitize_save_filename(const std::string& requested) {
    std::string base = requested;
    const size_t slash = base.find_last_of("/\\");
    if (slash != std::string::npos) base = base.substr(slash + 1);
    std::string safe;
    safe.reserve(base.size());
    for (char c : base) {
        const unsigned char byte = static_cast<unsigned char>(c);
        const bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                           (byte >= '0' && byte <= '9') || c == '.' || c == '_' || c == '-' || c == ' ' ||
                           c == '(' || c == ')';
        safe.push_back(plain ? c : '_');
    }
    if (safe.empty() || safe == "." || safe == "..") return "edited.sav";
    if (safe.size() > 120) safe.resize(120);
    return safe;
}

#if defined(SAVEDIT_HAS_REX_EDITING) && !defined(SAVEDIT_HAS_WORLD_REX_EDIT)
// Converts the generic v2 edit request into the REX fixed-width edit model.
// REX editing scope is deliberately narrow (structural edits need marker
// rebasing and are a follow-up): turn/year/season, faction gold/status,
// character age/position/existing-trait points, and unit counts. Everything
// else is refused with a clear message instead of silently ignored.
bool convert_to_rex_edit(const savedit::CampaignEditV2& edit, savedit::RexEdit& rex_edit,
                         std::string& error) {
    if (edit.set_turn) {
        rex_edit.set_turn = true;
        rex_edit.turn = edit.turn;
    }
    if (edit.set_year) {
        const double year = double(edit.year_value);
        if (year != std::floor(year) || year < double(std::numeric_limits<int32_t>::min()) ||
            year > double(std::numeric_limits<int32_t>::max())) {
            error = "REX saves store the year as a whole number; edits.year must be integral";
            return false;
        }
        rex_edit.set_year = true;
        rex_edit.year = int32_t(year);
    }
    if (edit.set_season) {
        rex_edit.set_season = true;
        rex_edit.season = edit.season_value;
    }
    if (edit.set_turns_per_year) {
        error = "edits.turns_per_year is not supported for REX saves yet (structural edit)";
        return false;
    }
    for (const savedit::FactionEditV2& faction_edit : edit.factions) {
        savedit::RexFactionEdit rex_faction;
        rex_faction.index = faction_edit.index;
        rex_faction.set_gold = faction_edit.set_gold;
        rex_faction.gold = faction_edit.gold;
        rex_faction.set_status = faction_edit.set_status;
        rex_faction.status = faction_edit.status;
        rex_edit.factions.push_back(rex_faction);
    }
    if (!edit.settlements.empty()) {
        error = "settlement edits are not supported for REX saves yet (structural edit)";
        return false;
    }
    for (const savedit::CharacterEditV2& character_edit : edit.characters) {
        if (!character_edit.ancillaries.empty()) {
            error = "ancillary edits are not supported for REX saves yet (structural edit)";
            return false;
        }
        savedit::RexCharacterEdit rex_character;
        rex_character.faction = character_edit.faction_index;
        rex_character.character = character_edit.character_index;
        rex_character.set_age = character_edit.set_age;
        rex_character.age = character_edit.age;
        rex_character.set_position = character_edit.set_position;
        rex_character.sx = character_edit.sx;
        rex_character.sy = character_edit.sy;
        for (const savedit::TraitEdit& trait_edit : character_edit.traits) {
            if (trait_edit.remove) {
                error = "removing traits is not supported for REX saves yet (structural edit)";
                return false;
            }
            savedit::RexTraitPointsEdit rex_trait;
            rex_trait.id = trait_edit.id;
            if (trait_edit.points > 0) {
                rex_trait.points = trait_edit.points;
            }
            else if (trait_edit.level > 0) {
                error = "edits.characters[].traits[].level needs explicit \"points\" on REX saves "
                        "(the REX parser does not load the trait DB yet)";
                return false;
            }
            else {
                rex_trait.points = trait_edit.points;
            }
            rex_character.traits.push_back(rex_trait);
        }
        rex_edit.characters.push_back(std::move(rex_character));
    }
    for (const savedit::ArmyEditV2& army_edit : edit.armies) {
        for (const savedit::UnitEdit& unit_edit : army_edit.units) {
            if (unit_edit.remove) {
                error = "removing units is not supported for REX saves yet (structural edit)";
                return false;
            }
            if (unit_edit.id < 0) {
                error = "unit edits without a numeric id need the REX edit adapter (world_rex_edit.cpp); "
                        "this build only supports unit slot-index edits";
                return false;
            }
            savedit::RexUnitCountEdit rex_unit;
            rex_unit.faction = army_edit.faction_index;
            rex_unit.army = army_edit.army_index;
            rex_unit.unit = uint32_t(unit_edit.id);
            rex_unit.count = unit_edit.count;
            rex_edit.units.push_back(rex_unit);
        }
    }
    return true;
}
#endif  // SAVEDIT_HAS_REX_EDITING && !SAVEDIT_HAS_WORLD_REX_EDIT

// Current REX (WORLD 36-38) has only the verified fixed-width edit subset:
// turn/year/season, faction gold, settlement population and character age.
// Reject everything else from the parsed request, then build a normalized
// request containing only those fields; the REX edit adapter receives that
// normalized JSON, so unrecognized raw fields cannot bypass the scope.
bool build_rex_current_fixed_edit(const savedit::CampaignEditV2& edit, uint32_t world_version,
                                  std::string& out, std::string& error) {
    const std::string prefix = "REX WORLD " + std::to_string(world_version) +
                               " is limited to fixed-width edits: ";
    if (edit.set_turns_per_year) {
        error = prefix + "turns_per_year is structural and is not yet validated for this class version";
        return false;
    }
    for (const savedit::FactionEditV2& faction : edit.factions) {
        if (faction.set_status) {
            error = prefix + "faction status edits are not yet validated for this class version";
            return false;
        }
    }
    for (const savedit::SettlementEditV2& settlement : edit.settlements) {
        if (settlement.set_owner || settlement.set_level || settlement.set_castle ||
            !settlement.buildings.empty()) {
            error = prefix + "settlement ownership/level/castle/building edits are not yet validated for this class version";
            return false;
        }
    }
    for (const savedit::CharacterEditV2& character : edit.characters) {
        if (character.set_position || !character.traits.empty() || !character.ancillaries.empty()) {
            error = prefix + "character position/trait/ancillary edits are not yet validated for this class version";
            return false;
        }
    }
    for (const savedit::ArmyEditV2& army : edit.armies) {
        if (!army.units.empty()) {
            error = prefix + "unit count/add/remove edits are not yet validated for this class version";
            return false;
        }
    }
    int32_t year = 0;
    if (edit.set_year) {
        const double value = double(edit.year_value);
        if (!std::isfinite(value) || value != std::floor(value) ||
            value < double(std::numeric_limits<int32_t>::min()) ||
            value > double(std::numeric_limits<int32_t>::max())) {
            error = "REX saves store the year as a whole number; edits.year must be an integral value";
            return false;
        }
        year = int32_t(value);
    }
    std::ostringstream json;
    json << "{";
    bool first = true;
    auto separator = [&]() {
        if (!first) json << ",";
        first = false;
    };
    if (edit.set_turn) {
        separator();
        json << "\"turn\":" << edit.turn;
    }
    if (edit.set_year) {
        separator();
        json << "\"year\":" << year;
    }
    if (edit.set_season) {
        separator();
        json << "\"season\":" << edit.season_value;
    }
    bool first_faction = true;
    for (const savedit::FactionEditV2& faction : edit.factions) {
        if (!faction.set_gold) continue;
        if (first_faction) {
            separator();
            json << "\"factions\":[";
        }
        else {
            json << ",";
        }
        first_faction = false;
        json << "{\"index\":" << faction.index << ",\"gold\":" << faction.gold << "}";
    }
    if (!first_faction) json << "]";
    bool first_settlement = true;
    for (const savedit::SettlementEditV2& settlement : edit.settlements) {
        if (!settlement.set_population) continue;
        if (first_settlement) {
            separator();
            json << "\"settlements\":[";
        }
        else {
            json << ",";
        }
        first_settlement = false;
        json << "{\"index\":" << settlement.index << ",\"population\":" << settlement.population << "}";
    }
    if (!first_settlement) json << "]";
    bool first_character = true;
    for (const savedit::CharacterEditV2& character : edit.characters) {
        if (!character.set_age) continue;
        if (first_character) {
            separator();
            json << "\"characters\":[";
        }
        else {
            json << ",";
        }
        first_character = false;
        json << "{\"faction\":" << character.faction_index
             << ",\"index\":" << character.character_index
             << ",\"age\":" << character.age << "}";
    }
    if (!first_character) json << "]";
    json << "}";
    out = json.str();
    return true;
}

// Applies a v2 edit request entirely in memory. On failure `out` is left
// untouched and `error` carries the message for the 400 JSON response.
// `request_json` is the raw request text (HTTP body or --edits file) and is what
// the REX edit adapter parses; the M2EX path uses the already-validated
// V2EditRequest struct.
bool apply_v2_edit_request(const std::vector<uint8_t>& save, const V2EditRequest& request,
                           const std::string& request_json, std::vector<uint8_t>& out, std::string& error) {
    try {
        const savedit::SaveHeader header = savedit::parse_save(save);
        const savedit::EditionInfo edition = savedit::detect_edition(header);
        // Preserve pre-Phase-1 edit compatibility for old baseline engines;
        // current layout versions require an exact registered class set.
        const bool legacy_compatible =
            (header.engine == savedit::EngineVariant::M2EX && header.world_version == 13) ||
            (header.engine == savedit::EngineVariant::REX && header.world_version == 35);
        if (!edition.known && !legacy_compatible) {
            error = "unregistered class-version set is read-only";
            if (!edition.nearest_label.empty()) {
                error += " (nearest " + edition.nearest_label + ":";
                for (size_t i = 0; i < edition.differences.size(); ++i) {
                    error += i ? ", " : " ";
                    error += edition.differences[i];
                }
                error += ")";
            }
            return false;
        }
        if (header.engine == savedit::EngineVariant::REX && !header.campaign_edit_supported()) {
            if (!detail::campaign_edit_v2_has_changes(request.edit) &&
                (request.target.empty() || request.target == "keep")) {
                out = save;
                return true;
            }
            error = "REX campaign version " + std::to_string(header.world_version) +
                    " is read-only in this build: new class versions are parsed before their edit writers";
            return false;
        }
        if (header.engine == savedit::EngineVariant::REX) {
#ifdef SAVEDIT_HAS_WORLD_REX_EDIT
            // The REX edit writer landed as world_rex_edit.hpp/.cpp (checked in
            // CMakeLists so the symbol always has a definition). It parses the
            // request JSON itself and keeps REX byte-splicing/marker rebasing in
            // the parser module; `out` is only written on success.
            std::vector<uint8_t> rex_output;
            std::string rex_request = request_json;
            if (header.campaign_fixed_width_only()) {
                if (!request.target.empty() && request.target != "keep") {
                    error = "target/convert is not supported for REX saves (REX is a V2 engine)";
                    return false;
                }
                if (!build_rex_current_fixed_edit(request.edit, header.world_version, rex_request, error)) {
                    return false;
                }
            }
            if (!savedit::apply_rex_edit_json(save, header, rex_request, rex_output, error)) {
                if (error.empty()) error = "REX edit request failed";
                return false;
            }
            out = std::move(rex_output);
            return true;
#elif defined(SAVEDIT_HAS_REX_EDITING)
            (void)request_json;
            if (!request.target.empty() && request.target != "keep") {
                error = "target/convert is not supported for REX saves (REX is a V2 engine)";
                return false;
            }
            if (!detail::campaign_edit_v2_has_changes(request.edit)) {
                out = save;
                return true;
            }
            savedit::RexEdit rex_edit;
            if (!convert_to_rex_edit(request.edit, rex_edit, error)) return false;
            const savedit::RexWorldState state = savedit::read_rex_world(save, header);
            if (!state.supported) {
                error = "REX save is not supported by the world parser: " + state.unsupported_reason;
                return false;
            }
            out = savedit::apply_rex_edits(save, state, rex_edit);
            return true;
#else
            (void)request_json;
            // The M2EX fixed-width applier does not understand the REX payload;
            // refuse REX edits cleanly when the REX edit writer is not linked.
            error = "REX editing not implemented yet";
            return false;
#endif
        }
        if (!detail::campaign_edit_v2_has_changes(request.edit)) {
            // A no-op apply is a valid request (the UI may submit an untouched
            // form); it still has to honour an explicit target conversion.
            if (request.target.empty() || request.target == "keep") {
                out = save;
                return true;
            }
            savedit::EditOptions options;
            options.target_magic = request.target == "v3" ? savedit::MAGIC_V3 : savedit::MAGIC_V2;
            out = savedit::apply_edits(save, header, options);
            return true;
        }
        savedit::DataOptions data;
        data.data_dir = request.data_dir;
        data.data_dirs = request.data_dirs;
        const savedit::CampaignState state = savedit::read_campaign_v2(save, header, data);
        std::vector<uint8_t> edited = savedit::apply_campaign_edits_v2(save, state, request.edit);
        if (request.target == "v2" || request.target == "v3") {
            savedit::EditOptions options;
            options.target_magic = request.target == "v3" ? savedit::MAGIC_V3 : savedit::MAGIC_V2;
            const savedit::SaveHeader refreshed = savedit::parse_save(edited);
            edited = savedit::apply_edits(edited, refreshed, options);
        }
        out = std::move(edited);
        return true;
    }
    catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

// Serves the v2 JSON endpoints: POST /api/report, /api/apply-json, /api/convert
// and /api/detect-data. Every error path is a 400 with a {"error": "..."} JSON
// body; reports/conversions/edits are produced in memory first, so a failed
// request never writes partial output.
void handle_v2_api(socket_t client, const std::string& path, const std::string& body) {
    savedit::JsonValue request;
    try {
        request = savedit::parse_json(body);
    }
    catch (const std::exception& exception) {
        respond_json_error(client, 400, exception.what());
        return;
    }
    if (!request.is_object()) {
        respond_json_error(client, 400, "request body must be a JSON object");
        return;
    }

    // /api/detect-data: server-side data-directory discovery for a local path.
    if (path == "/api/detect-data") {
        const savedit::JsonValue* path_value = request.find("path");
        if (path_value == nullptr) {
            respond_json_error(client, 400, "\"path\" is required");
            return;
        }
        if (!path_value->is_string()) {
            respond_json_error(client, 400, "\"path\" must be a string");
            return;
        }
        if (path_value->text.empty()) {
            respond_json_error(client, 400, "\"path\" is empty");
            return;
        }
        const savedit::DataDirDetection detection = savedit::detect_data_dirs_for_save(path_value->text);
        std::string response = "{\"dirs\":[";
        for (size_t i = 0; i < detection.dirs.size(); ++i) {
            if (i) response += ",";
            response += savedit::json_escape(detection.dirs[i]);
        }
        response += "],\"notes\":[";
        size_t note_count = 0;
        for (const std::string& note : detection.notes) {
            if (note_count++) response += ",";
            response += savedit::json_escape(note);
        }
        if (!path_exists(path_value->text)) {
            if (note_count++) response += ",";
            response += savedit::json_escape("path does not exist: " + path_value->text);
        }
        response += "],\"save_root\":" + savedit::json_escape(detection.save_root);
        response += ",\"save_path\":" + savedit::json_escape(path_value->text) + "}";
        respond(client, 200, "application/json", response);
        return;
    }

    std::string error;
    savedit::DataOptions explicit_data;
    if (!read_data_options(request.find("data_dir"), request.find("data_dirs"), explicit_data, error)) {
        respond_json_error(client, 400, error);
        return;
    }
    std::vector<uint8_t> save;
    std::string save_path;
    if (!load_request_save(request, save, save_path, error)) {
        respond_json_error(client, 400, error);
        return;
    }

    if (path == "/api/report") {
        std::string filename = save_path.empty() ? "uploaded.sav" : file_basename(save_path);
        if (const savedit::JsonValue* value = request.find("filename")) {
            if (!value->is_string()) {
                respond_json_error(client, 400, "\"filename\" must be a string");
                return;
            }
            filename = value->text;
        }
        const DataDirContext dirs = resolve_data_dirs(explicit_data, save_path);
        try {
            const savedit::SaveHeader header = savedit::parse_save(save);
            const std::string campaign_json = v2_campaign_report_json(save, header, dirs);
            const std::string report = combined_report_json_with_campaign(save, header, campaign_json, filename);
            respond(client, 200, "application/json", report);
        }
        catch (const std::exception& exception) {
            respond_json_error(client, 400, exception.what());
        }
        return;
    }

    if (path == "/api/convert") {
        const savedit::JsonValue* target_value = request.find("target");
        if (target_value == nullptr) {
            respond_json_error(client, 400, "\"target\" is required (\"v2\" or \"v3\")");
            return;
        }
        if (!target_value->is_string()) {
            respond_json_error(client, 400, "\"target\" must be \"v2\" or \"v3\"");
            return;
        }
        uint16_t target_magic = 0;
        if (target_value->text == "v2") target_magic = savedit::MAGIC_V2;
        else if (target_value->text == "v3") target_magic = savedit::MAGIC_V3;
        if (target_magic == 0) {
            respond_json_error(client, 400, "\"target\" must be \"v2\" or \"v3\"");
            return;
        }
        std::string filename = std::string("converted-") + (target_magic == savedit::MAGIC_V2 ? "v2" : "v3") +
                               ".sav";
        if (const savedit::JsonValue* value = request.find("filename")) {
            if (!value->is_string()) {
                respond_json_error(client, 400, "\"filename\" must be a string");
                return;
            }
            filename = value->text;
        }
        const DataDirContext dirs = resolve_data_dirs(explicit_data, save_path);
        try {
            const savedit::SaveHeader header = savedit::parse_save(save);
            const SaveConversion conversion = convert_save(save, header, target_magic, dirs);
            for (const std::string& warning : conversion.warnings) {
                std::cerr << "warning: " << warning << "\n";
            }
            const std::string safe_name = sanitize_save_filename(filename);
            respond(client, 200, "application/octet-stream",
                    std::string(conversion.data.begin(), conversion.data.end()),
                    "X-Save-Filename: " + safe_name +
                        "\r\nContent-Disposition: attachment; filename=\"" + safe_name + "\"\r\n");
        }
        catch (const std::exception& exception) {
            respond_json_error(client, 400, exception.what());
        }
        return;
    }

    // /api/apply-json
    V2EditRequest edit_request;
    if (!parse_edit_request(request, true, edit_request, error)) {
        respond_json_error(client, 400, error);
        return;
    }
    const DataDirContext dirs = resolve_data_dirs(explicit_data, save_path);
    edit_request.data_dir = dirs.options.data_dir;
    edit_request.data_dirs = dirs.options.data_dirs;
    std::vector<uint8_t> edited;
    if (!apply_v2_edit_request(save, edit_request, body, edited, error)) {
        respond_json_error(client, 400, error);
        return;
    }
    std::string filename = edit_request.filename;
    if (filename.empty() && !save_path.empty()) filename = file_basename(save_path);
    const std::string safe_name = sanitize_save_filename(filename);
    respond(client, 200, "application/octet-stream", std::string(edited.begin(), edited.end()),
            "X-Save-Filename: " + safe_name +
                "\r\nContent-Disposition: attachment; filename=\"" + safe_name + "\"\r\n");
}

bool insert_campaign_check(std::string& json, const std::string& check_json);

std::string combined_report_json_with_campaign(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                                               const std::string& campaign_json, const std::string& filename) {
    savedit::SaveHeader copy = header;
    std::string head = savedit::header_json(copy, filename);
    if (!head.empty() && head.back() == '}') head.pop_back();
    head += ",\"file_size\":" + std::to_string(save.size());
    std::string campaign_out = campaign_json;
    try {
        const savedit::CachedScript script = savedit::read_cached_script(save);
        if (script.found) {
            head += ",\"campaign\":" + campaign_out;
            head += ",\"script\":{\"source_path\":" + savedit::json_escape(script.source_path) +
                    ",\"text_size\":" + std::to_string(script.text_size) +
                    ",\"stored_size\":" + std::to_string(script.stored_size) +
                    ",\"chunk_offset\":" + std::to_string(script.chunk_offset) +
                    ",\"text_offset\":" + std::to_string(script.text_offset) +
                    ",\"state_size\":" + std::to_string(script.state_size) +
                    ",\"line_count\":" + std::to_string(script.line_count) +
                    ",\"text\":" + savedit::json_escape(script.text) + "}";
        }
        else {
            if (script.marker_found) {
                std::string check = "{\"code\":\"script\",\"severity\":\"error\",\"message\":" +
                                    savedit::json_escape("cached campaign script is present but cannot be decoded: " +
                                                         script.error) +
                                    ",\"indices\":{}}";
                insert_campaign_check(campaign_out, check);
            }
            head += ",\"campaign\":" + campaign_out;
        }
    }
    catch (const std::exception&) {
        head += ",\"campaign\":" + campaign_out;
        // The script is an optional read-only view; never fail a save report.
    }
    head += "}";
    return head;
}

// Report fallback used when the v2 campaign reader throws on a save whose
// wrapper parsed. Mirrors the v1 /api/inspect contract: a recognised save always
// produces a 200 report, with the failure described in campaign.reason.
std::string degraded_campaign_json(const savedit::SaveHeader& header, const std::string& reason) {
    savedit::CampaignState state;
    state.engine = header.engine;
    state.world_version = header.world_version;
    state.unsupported_reason = reason;
    state.supported = false;
    try {
        return savedit::campaign_json_v2(state, false);
    }
    catch (...) {
        std::string out = "{\"supported\":false,\"engine\":\"";
        out += header.engine == savedit::EngineVariant::M2EX
                   ? "m2ex"
                   : (header.engine == savedit::EngineVariant::REX ? "rex" : "unknown");
        out += "\",\"world_version\":" + std::to_string(header.world_version);
        out += ",\"reason\":" + savedit::json_escape(reason) + "}";
        return out;
    }
}

// ---- edit capability advertisement ---------------------------------------
// The desk UI auto-enables its edit controls from the *campaign object* alone
// (it probes editable === true / read_only === false / edits_supported === true
// / capabilities.edits|apply === true). The transport therefore injects an
// engine-accurate capability block into every supported v2 campaign report,
// after the parser owns the object. Unsupported reports stay read-only (no
// flags). Additive: v1 reports and the parser JSON are untouched.
std::string edit_capabilities_fragment(savedit::EngineVariant engine) {
    bool rex_edit_linked = false;
#if defined(SAVEDIT_HAS_WORLD_REX_EDIT) || defined(SAVEDIT_HAS_REX_EDITING)
    rex_edit_linked = true;
#endif
    const bool supported_engine =
        engine == savedit::EngineVariant::M2EX || (engine == savedit::EngineVariant::REX && rex_edit_linked);
    if (!supported_engine) return {};
    std::string fragment = "\"editable\":true,\"edits_supported\":true,\"read_only\":false,\"edit_scope\":";
    if (engine == savedit::EngineVariant::REX) {
        // Both REX containers are editable: native V2 saves, and the
        // converter-produced V3 form (metadata block + biased markers) which the
        // REX engine loads and the edit adapter rewrites in place. Keep the note
        // honest about the partial scope and the edits that may be refused.
        fragment += "\"partial\",\"edit_notes\":\"REX editing (V2 and converter-produced V3 saves, "
                    "editable in place): turn/year/season, treasury/status, character age/position/trait "
                    "points, unit counts/add by id or name, settlement population/level, building levels/add, "
                    "trait/ancillary add-remove; building add/remove requires provably-empty settlement "
                    "queues and refuses core/damaged buildings; unit remove refuses the last unit, a named "
                    "general's unit or a bodyguard; settlement ownership and castle edits may be refused\"";
    }
    else {
        fragment += "\"full\"";
    }
    fragment += ",";
    return fragment;
}

// Insert one check object into the campaign report's "checks":[...] array.
// The report string is generated by campaign_json_v2; this keeps the data-hash
// diagnostic in the same checks surface without changing the campaign parser.
bool insert_campaign_check(std::string& json, const std::string& check_json) {
    const std::string key = "\"checks\":[";
    const size_t pos = json.find(key);
    if (pos == std::string::npos) return false;
    const size_t begin = pos + key.size();
    int depth = 1;
    bool in_string = false;
    bool escaped = false;
    bool has_content = false;
    for (size_t i = begin; i < json.size(); ++i) {
        const char c = json[i];
        if (in_string) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') in_string = false;
            continue;
        }
        if (c == '"') {
            in_string = true;
            continue;
        }
        if (c == '[') ++depth;
        else if (c == ']') {
            --depth;
            if (depth == 0) {
                json.insert(i, (has_content ? "," : "") + check_json);
                return true;
            }
        }
        else if (!std::isspace(static_cast<unsigned char>(c))) {
            has_content = true;
        }
    }
    return false;
}

// Append one top-level campaign member, keeping the campaign JSON object valid.
bool append_campaign_field(std::string& json, const std::string& key, const std::string& value) {
    if (json.size() < 2 || json.back() != '}') return false;
    json.pop_back();
    json += ",\"" + key + "\":" + value + "}";
    return true;
}

// m2sav-compatible stance check inserted into the report checks array.
std::string stance_check_json(const savedit::DiplomacyMismatch& mismatch) {
    return "{\"code\":\"stance\",\"severity\":\"warning\",\"message\":" +
           savedit::json_escape(mismatch.subject + ": " + mismatch.text) + ",\"indices\":{}}";
}

// P2-07: construct the data-hash report inputs from a parsed M2EX campaign.
// Shared by the report (campaign.data_hash) and the CLI.
savedit::DataHashSaveInfo data_hash_save_info(const savedit::CampaignState& campaign) {
    savedit::DataHashSaveInfo info;
    if (!campaign.prefs_known) return info;
    info.flags_known = true;
    info.validate_data = campaign.validate_data;
    info.allow_validation_failures = campaign.allow_validation_failures;
    info.save_prefs = campaign.save_prefs;
    info.file_checks_passed = campaign.validated_savegame;
    info.data_checks_passed = campaign.validated_data;
    info.data_checksum_known = campaign.world_end >= 8;
    info.reported_data_checksum = campaign.data_checksum_stored;
    info.seeds_known = true;
    info.rand1 = campaign.rand1;
    info.rand2 = campaign.rand2;
    info.turn = campaign.turn_number;
    info.seed_sum = campaign.rand1 + campaign.rand2 + campaign.turn_number;
    return info;
}

std::string v2_campaign_report_json(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                                    const DataDirContext& dirs) {
#ifdef SAVEDIT_HAS_WORLD_REX
    if (header.engine == savedit::EngineVariant::REX) {
        // REX campaign data comes from the REX world parser; it reports desyncs
        // as supported=false + reason instead of throwing.
        try {
            // Three-argument overload resolves the data tables/overlay for REX
            // names (the two-argument form is the no-data-dir fallback).
            const savedit::RexWorldState rex = savedit::read_rex_world(save, header, dirs.options);
            std::string rex_json = savedit::rex_report_json(rex, false);
            if (rex.supported) {
                const std::vector<std::string> faction_names;
                const savedit::DiplomacyMatrix matrix = savedit::read_diplomacy_rex(save, header, rex);
                if (matrix.parsed) {
                    const std::vector<savedit::DiplomacyFaction> factions =
                        savedit::diplomacy_factions_from_rex(rex, faction_names);
                    const std::vector<savedit::DiplomacyRow> rows = savedit::diplomacy_rows(matrix, factions);
                    const std::vector<savedit::DiplomacyMismatch> mismatches =
                        savedit::diplomacy_stance_mismatches(matrix, factions);
                    append_campaign_field(rex_json, "diplomacy",
                                          savedit::diplomacy_json(matrix, factions, rows, mismatches));
                    for (const savedit::DiplomacyMismatch& mismatch : mismatches) {
                        insert_campaign_check(rex_json, stance_check_json(mismatch));
                    }
                }
            }
            return with_report_additions(rex_json, header, dirs);
        }
        catch (const std::exception& exception) {
            return degraded_campaign_json(header, exception.what());
        }
    }
#else
    if (header.engine == savedit::EngineVariant::REX) {
        return degraded_campaign_json(header, "REX world parser is not linked in this build");
    }
#endif
    // M2EX (or unrecognised) saves: the v2 campaign layer reports unsupported
    // worlds as supported=false + reason, but stay defensive about throws.
    try {
        const savedit::CampaignState campaign = savedit::read_campaign_v2(save, header, dirs.options);
        // M2EX V2/V3 saves are both editable; the V3 flag only gates REX.
        std::string campaign_json = savedit::campaign_json_v2(campaign, false);
        if (campaign.supported && campaign_json.size() >= 2 && campaign_json.back() == '}') {
            const std::vector<std::string> faction_names = campaign.data_tables.factions;
            const savedit::DiplomacyMatrix matrix = savedit::read_diplomacy(save, header);
            if (matrix.parsed) {
                const std::vector<savedit::DiplomacyFaction> factions =
                    savedit::diplomacy_factions_from_campaign(campaign, header, faction_names);
                const std::vector<savedit::DiplomacyRow> rows = savedit::diplomacy_rows(matrix, factions);
                const std::vector<savedit::DiplomacyMismatch> mismatches =
                    savedit::diplomacy_stance_mismatches(matrix, factions);
                append_campaign_field(campaign_json, "diplomacy",
                                      savedit::diplomacy_json(matrix, factions, rows, mismatches));
                for (const savedit::DiplomacyMismatch& mismatch : mismatches) {
                    insert_campaign_check(campaign_json, stance_check_json(mismatch));
                }
            }
            const savedit::MessageLog log = savedit::read_messages(save, header);
            append_campaign_field(campaign_json, "messages", savedit::messages_json(log, faction_names));
        }
        if (campaign.supported && campaign.prefs_known && campaign_json.size() >= 2 &&
            campaign_json.back() == '}') {
            savedit::DataHashOptions hash_options;
            hash_options.data_dirs = dirs.options.effective_dirs();
            const savedit::DataHashReport hash_report =
                savedit::build_data_hash_report(data_hash_save_info(campaign), hash_options);
            if (hash_report.save.validate_data) {
                std::string check = "{\"code\":\"data_hash\",\"severity\":";
                if (hash_report.status == savedit::DataHashStatus::Mismatch) {
                    check += "\"error\",\"message\":" +
                             savedit::json_escape("save uses data hashing and the loaded data differs from the save: " +
                                                  hash_report.summary);
                }
                else if (hash_report.status == savedit::DataHashStatus::Indeterminate) {
                    check += "\"note\",\"message\":" +
                             savedit::json_escape("save uses [hotseat] validate_data; exact data-hash match is not evaluated "
                                                  "without the engine unit checksum: " + hash_report.summary);
                }
                else {
                    check += "\"note\",\"message\":" +
                             savedit::json_escape("save uses [hotseat] validate_data: " + hash_report.summary);
                }
                check += ",\"indices\":{}}";
                insert_campaign_check(campaign_json, check);
            }
            campaign_json.pop_back();
            campaign_json += ",\"data_hash\":" + savedit::data_hash_report_json(hash_report) + "}";
        }
        return with_report_additions(campaign_json, header, dirs);
    }
    catch (const std::exception& exception) {
        return degraded_campaign_json(header, exception.what());
    }
}

std::string combined_report_json(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                                 const savedit::CampaignState& campaign, bool include_layout,
                                 const std::string& filename, bool v2) {
    const std::string campaign_json = v2 ? savedit::campaign_json_v2(campaign, include_layout)
                                         : savedit::campaign_json(campaign, include_layout);
    return combined_report_json_with_campaign(save, header, campaign_json, filename);
}


std::string header_value(const std::string& headers, const std::string& name) {
    std::string lower;
    lower.reserve(headers.size());
    for (char c : headers) lower.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    const std::string needle = name + ":";
    const size_t at = lower.find(needle);
    if (at == std::string::npos) return {};
    size_t start = at + needle.size();
    while (start < headers.size() && (headers[start] == ' ' || headers[start] == '\t')) ++start;
    size_t end = start;
    while (end < headers.size() && headers[end] != '\r' && headers[end] != '\n') ++end;
    return headers.substr(start, end - start);
}

std::string http_date_filename() {
    return "edited.sav";
}

void open_browser(const std::string& url) {
#ifdef _WIN32
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    const std::string command = "xdg-open '" + url + "' >/dev/null 2>&1 &";
    (void)std::system(command.c_str());
#endif
}

#ifdef _WIN32
bool init_sockets() {
    WSADATA data{};
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
}
void shutdown_sockets() { WSACleanup(); }
#else
bool init_sockets() { return true; }
void shutdown_sockets() {}
#endif


std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string read_text_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Writes through a sibling temporary file and renames it into place, so a
// failed write (disk full, permissions) cannot leave a half-written save.
void write_file_atomic(const std::string& path, const std::vector<uint8_t>& bytes) {
    const std::string temporary = path + ".partial";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write " + temporary);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        out.close();
        if (!out) {
            std::remove(temporary.c_str());
            throw std::runtime_error("cannot write " + temporary);
        }
    }
    if (std::rename(temporary.c_str(), path.c_str()) != 0) {
#ifdef _WIN32
        // std::rename does not replace an existing file on Windows.
        std::remove(path.c_str());
        if (std::rename(temporary.c_str(), path.c_str()) == 0) return;
#endif
        std::remove(temporary.c_str());
        throw std::runtime_error("cannot replace " + path);
    }
}


// ---- data-directory + save-conversion helpers -----------------------------
// The transport owns the data-dir policy and the V2<->V3 command; the actual
// container rewrite reuses save_format's apply_edits/EditOptions path (same as
// the old --target flag) and then repairs what a container change needs:
//   * V2 -> V3 inserts a metadata block: the block's world_marker_bias makes the
//     unchanged world payload's absolute markers valid again, so no world bytes
//     are touched.
//   * V3 -> V2 removes that block and shifts the world payload back: every
//     integrity-marker start word is rewritten to its new absolute position and
//     the M2EX world checksum is refreshed (REX has no world checksum).
// The converted bytes are always re-parsed and marker/checksum-validated before
// the caller may write them, so a failed conversion never produces output.

std::string file_basename(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool path_exists(const std::string& path) {
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    return in.good();
}

std::vector<std::string> split_overlay_dirs(const std::string& text) {
    std::vector<std::string> dirs;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t separator = text.find(';', start);
        const std::string item = text.substr(start, separator == std::string::npos ? std::string::npos
                                                                                   : separator - start);
        size_t begin = 0;
        size_t end = item.size();
        while (begin < end && std::isspace(static_cast<unsigned char>(item[begin]))) ++begin;
        while (end > begin && std::isspace(static_cast<unsigned char>(item[end - 1]))) --end;
        std::string trimmed = item.substr(begin, end - begin);
        if (trimmed.size() >= 2 && trimmed.front() == '"' && trimmed.back() == '"') {
            trimmed = trimmed.substr(1, trimmed.size() - 2);
        }
        if (!trimmed.empty()) dirs.push_back(trimmed);
        if (separator == std::string::npos) break;
        start = separator + 1;
    }
    return dirs;
}

bool read_data_options(const savedit::JsonValue* data_dir, const savedit::JsonValue* data_dirs,
                       savedit::DataOptions& options, std::string& error) {
    if (data_dir != nullptr) {
        if (!data_dir->is_string()) {
            error = "\"data_dir\" must be a string";
            return false;
        }
        options.data_dir = data_dir->text;
    }
    if (data_dirs != nullptr) {
        if (!data_dirs->is_array()) {
            error = "\"data_dirs\" must be an array of strings";
            return false;
        }
        std::vector<std::string> dirs;
        for (const savedit::JsonValue& item : data_dirs->items) {
            if (!item.is_string()) {
                error = "\"data_dirs\" must be an array of strings";
                return false;
            }
            if (!item.text.empty()) dirs.push_back(item.text);
        }
        options.data_dirs = std::move(dirs);
    }
    return true;
}

// Editor-owned roots config (P2-01).  Environment override:
//   M2TW_SAVE_EDITOR_CONFIG=/path/to/config
// Default paths: $XDG_CONFIG_HOME/m2tw-save-editor/config,
//                $HOME/.config/m2tw-save-editor/config (non-Windows),
//                %APPDATA%/m2tw-save-editor/config (Windows).
// Keys: m2tw_root and m2ex_root; each is an install/mod root whose data/
// directory is used when a save is not under an install tree.  auto_update is
// the opt-in startup update check mode (off|check).  The editor writes only
// the auto_update key back to this config; game folders are never written.
struct EditorRoots {
    std::string m2tw_root;
    std::string m2ex_root;
    std::string auto_update = "off";
    std::string config_path;
    std::vector<std::string> notes;
};

std::string trim_config_text(const std::string& value) {
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(value[begin]))) ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
    std::string out = value.substr(begin, end - begin);
    if (out.size() >= 2 && ((out.front() == '"' && out.back() == '"') ||
                            (out.front() == '\'' && out.back() == '\''))) {
        out = out.substr(1, out.size() - 2);
    }
    return out;
}

std::string normalize_update_mode(std::string value);

std::string editor_config_path() {
    if (const char* override_path = std::getenv("M2TW_SAVE_EDITOR_CONFIG")) {
        if (*override_path) return override_path;
    }
#ifdef _WIN32
    if (const char* appdata = std::getenv("APPDATA")) {
        if (*appdata) return std::string(appdata) + "/m2tw-save-editor/config";
    }
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME")) {
        if (*xdg) return std::string(xdg) + "/m2tw-save-editor/config";
    }
    if (const char* home = std::getenv("HOME")) {
        if (*home) return std::string(home) + "/.config/m2tw-save-editor/config";
    }
#endif
    return {};
}

EditorRoots load_editor_roots() {
    EditorRoots roots;
    roots.config_path = editor_config_path();
    if (roots.config_path.empty()) return roots;
    std::ifstream in(roots.config_path, std::ios::binary);
    if (!in) {
        roots.notes.push_back("config not found: " + roots.config_path);
        return roots;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t comment = line.find_first_of("#;");
        if (comment != std::string::npos) line = line.substr(0, comment);
        const size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        std::string key = trim_config_text(line.substr(0, equals));
        std::string value = trim_config_text(line.substr(equals + 1));
        for (char& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (key == "m2tw_root") roots.m2tw_root = value;
        else if (key == "m2ex_root") roots.m2ex_root = value;
        else if (key == "auto_update") {
            const std::string mode = normalize_update_mode(value);
            if (!mode.empty()) roots.auto_update = mode;
        }
    }
    roots.notes.push_back("config: " + roots.config_path);
    return roots;
}

std::string normalize_update_mode(std::string value) {
    for (char& c : value) c = char(std::tolower(static_cast<unsigned char>(c)));
    value = trim_config_text(value);
    if (value == "off" || value == "0" || value == "false" || value == "no" || value == "none") return "off";
    if (value == "check" || value == "notify" || value == "check-only" || value == "on" || value == "1" || value == "true" || value == "yes") return "check";
    return {};
}

bool save_auto_update_mode(const std::string& requested, std::string& error) {
    const std::string mode = normalize_update_mode(requested);
    if (mode.empty()) {
        error = "auto_update must be one of: off, check";
        return false;
    }
    const std::string path = editor_config_path();
    if (path.empty()) {
        error = "no editor config path could be resolved (set M2TW_SAVE_EDITOR_CONFIG)";
        return false;
    }
    const std::filesystem::path file_path(path);
    std::error_code ec;
    if (file_path.has_parent_path()) {
        std::filesystem::create_directories(file_path.parent_path(), ec);
        if (ec && !std::filesystem::exists(file_path.parent_path())) {
            error = "could not create config directory: " + ec.message();
            return false;
        }
    }
    std::string kept;
    {
        std::ifstream in(path, std::ios::binary);
        std::string line;
        while (std::getline(in, line)) {
            std::string original = line;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string probe = line;
            const size_t comment = probe.find_first_of("#;");
            if (comment != std::string::npos) probe = probe.substr(0, comment);
            const size_t equals = probe.find('=');
            std::string key = equals == std::string::npos ? std::string() : trim_config_text(probe.substr(0, equals));
            for (char& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
            if (key == "auto_update") continue;
            kept += original;
            kept += "\n";
        }
    }
    kept += "auto_update = " + mode + "\n";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "could not write config file: " + path;
        return false;
    }
    out << kept;
    if (!out) {
        error = "could not finish writing config file: " + path;
        return false;
    }
    return true;
}


bool directory_has_data_file(const std::string& directory) {
    if (directory.empty()) return false;
    static const char* const names[] = {
        "export_descr_character_traits.txt", "descr_sm_factions.txt",
        "descr_campaign_db.xml", "world/maps/base/map_regions.tga"
    };
    for (const char* name : names) {
        std::ifstream in(directory + "/" + name, std::ios::binary);
        if (in.good()) return true;
    }
    return false;
}

DataDirContext resolve_data_dirs(const savedit::DataOptions& explicit_options, const std::string& save_path) {
    DataDirContext context;
    context.options = explicit_options;
    if (!context.options.effective_dirs().empty()) return context;  // explicit always wins
    if (!save_path.empty()) {
        const savedit::DataDirDetection detection = savedit::detect_data_dirs_for_save(save_path);
        context.notes = detection.notes;
        context.options.data_dirs = detection.dirs;
        context.auto_detected = !detection.dirs.empty();
    }
    if (context.options.effective_dirs().empty()) {
        const EditorRoots roots = load_editor_roots();
        context.notes.insert(context.notes.end(), roots.notes.begin(), roots.notes.end());
        std::vector<std::string> dirs;
        for (const std::string& root : {roots.m2ex_root, roots.m2tw_root}) {
            if (root.empty()) continue;
            const std::string with_data = root + "/data";
            if (directory_has_data_file(with_data)) dirs.push_back(with_data);
            else if (directory_has_data_file(root)) dirs.push_back(root);
        }
        if (!dirs.empty()) {
            context.options.data_dirs = dirs;
            context.config_detected = true;
            context.notes.push_back("config roots supplied " + std::to_string(dirs.size()) + " data dir(s)");
        }
    }
    // Legacy single-directory parsers: a one-entry overlay is exactly --data-dir.
    if (context.options.data_dirs.size() == 1) context.options.data_dir = context.options.data_dirs.front();
    return context;
}

std::vector<savedit::Office> load_office_data_files(const std::vector<std::string>& dirs,
                                                    std::vector<std::string>& notes) {
    std::vector<savedit::Office> offices;
    for (const std::string& dir : dirs) {
        if (dir.empty()) continue;
        std::string path = dir;
        if (path.back() != '/' && path.back() != '\\') path += '/';
        path += "descr_offices_ex.txt";
        std::ifstream in(path, std::ios::binary);
        if (!in) continue;
        // The engine's VFS overlays mod files over the base install, so the
        // first data directory that provides the file defines the office table.
        std::string line;
        savedit::Office current;
        bool in_office = false;
        size_t parsed = 0;
        const auto flush = [&]() {
            if (in_office) {
                offices.push_back(current);
                current = savedit::Office();
            }
            in_office = false;
        };
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t semicolon = line.find(';');
            if (semicolon != std::string::npos) line = line.substr(0, semicolon);
            const size_t slashes = line.find("//");
            if (slashes != std::string::npos) line = line.substr(0, slashes);
            size_t begin = 0;
            size_t end = line.size();
            while (begin < end && std::isspace(static_cast<unsigned char>(line[begin]))) ++begin;
            while (end > begin && std::isspace(static_cast<unsigned char>(line[end - 1]))) --end;
            line = line.substr(begin, end - begin);
            if (line.empty()) continue;
            if (line.front() == '[' && line.back() == ']') {
                flush();
                std::string header = line.substr(1, line.size() - 2);
                size_t word_end = 0;
                while (word_end < header.size() && !std::isspace(static_cast<unsigned char>(header[word_end]))) {
                    ++word_end;
                }
                std::string kind = header.substr(0, word_end);
                for (char& c : kind) c = char(std::tolower(static_cast<unsigned char>(c)));
                if (kind == "office" && word_end < header.size()) {
                    std::string id = header.substr(word_end);
                    size_t id_begin = 0;
                    while (id_begin < id.size() && std::isspace(static_cast<unsigned char>(id[id_begin]))) {
                        ++id_begin;
                    }
                    id = id.substr(id_begin);
                    if (!id.empty()) {
                        current = savedit::Office();
                        current.id = id;
                        in_office = true;
                        ++parsed;
                    }
                }
                continue;
            }
            if (!in_office) continue;
            const size_t equals = line.find('=');
            if (equals == std::string::npos) continue;
            std::string key = line.substr(0, equals);
            std::string value = line.substr(equals + 1);
            size_t key_begin = 0;
            size_t key_end = key.size();
            while (key_begin < key_end && std::isspace(static_cast<unsigned char>(key[key_begin]))) ++key_begin;
            while (key_end > key_begin && std::isspace(static_cast<unsigned char>(key[key_end - 1]))) --key_end;
            key = key.substr(key_begin, key_end - key_begin);
            size_t value_begin = 0;
            size_t value_end = value.size();
            while (value_begin < value_end && std::isspace(static_cast<unsigned char>(value[value_begin]))) ++value_begin;
            while (value_end > value_begin &&
                   std::isspace(static_cast<unsigned char>(value[value_end - 1]))) --value_end;
            value = value.substr(value_begin, value_end - value_begin);
            const auto split_tokens = [](const std::string& text) {
                std::vector<std::string> tokens;
                std::string token;
                for (char c : text) {
                    if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
                        if (!token.empty()) tokens.push_back(token);
                        token.clear();
                    }
                    else {
                        token.push_back(c);
                    }
                }
                if (!token.empty()) tokens.push_back(token);
                return tokens;
            };
            const auto parse_number = [](const std::string& text, int64_t& out) {
                try {
                    size_t used = 0;
                    out = std::stoll(text, &used);
                    return used == text.size();
                }
                catch (...) {
                    return false;
                }
            };
            if (key == "restrictions") {
                current.restrictions = split_tokens(value);
            }
            else if (key == "benefits") {
                current.benefits = split_tokens(value);
            }
            else if (key == "title_key") {
                current.title_key = value;
            }
            else if (key == "description_key") {
                current.description_key = value;
            }
            else if (key == "rank" || key == "quantity" || key == "duration" || key == "sittings") {
                int64_t number = 0;
                if (parse_number(value, number)) {
                    if (key == "rank") current.rank = uint32_t(number);
                    else if (key == "quantity") current.quantity = uint32_t(number);
                    else if (key == "duration") current.duration = uint32_t(number);
                    else current.sittings = int32_t(number);
                }
                else {
                    notes.push_back("descr_offices_ex.txt: office " + current.id + ": " + key +
                                    " is not an integer: " + value);
                }
            }
            else {
                notes.push_back("descr_offices_ex.txt: office " + current.id + ": unknown field '" + key + "'");
            }
        }
        flush();
        notes.push_back("V3 office metadata source: " + path + " (" + std::to_string(offices.size()) +
                        " custom offices)");
        break;  // the first overlay directory that provides the file wins
    }
    return offices;
}

bool load_request_save(const savedit::JsonValue& request, std::vector<uint8_t>& save,
                       std::string& save_path, std::string& error) {
    save_path.clear();
    const savedit::JsonValue* b64 = request.find("save_b64");
    const savedit::JsonValue* path = request.find("save_path");
    if (path != nullptr) {
        if (!path->is_string()) {
            error = "\"save_path\" must be a string";
            return false;
        }
        save_path = path->text;
    }
    if (b64 != nullptr) {
        if (!b64->is_string()) {
            error = "\"save_b64\" must be a base64 string";
            return false;
        }
        if (b64->text.empty()) {
            error = "\"save_b64\" is empty";
            return false;
        }
        std::string decode_error;
        if (!savedit::base64_decode(b64->text, save, decode_error)) {
            error = "\"save_b64\" is not valid base64: " + decode_error;
            return false;
        }
        return true;
    }
    if (save_path.empty()) {
        error = "\"save_b64\" or \"save_path\" is required";
        return false;
    }
    try {
        save = read_file(save_path);
    }
    catch (const std::exception& exception) {
        error = std::string("cannot read save_path: ") + exception.what();
        return false;
    }
    if (save.empty()) {
        error = "save_path file is empty";
        return false;
    }
    return true;
}

namespace {

const char* magic_version_label(uint16_t magic) {
    return magic == savedit::MAGIC_V3 ? "v3" : magic == savedit::MAGIC_V2 ? "v2" : "legacy";
}

// Rewrites the M2EX ranged integrity-marker start words after the world payload
// moved by -delta (V3 metadata removal). The V2 container has no marker bias, so
// every start word must become the marker's new absolute position; ranges stay.
size_t rebase_m2_markers(std::vector<uint8_t>& converted, const std::vector<uint8_t>& source,
                         const savedit::CampaignState& state, int64_t delta) {
    size_t patched = 0;
    if (delta <= 0) return 0;
    for (size_t pos = state.world_start; pos + 8 <= state.world_end; ++pos) {
        int32_t start = 0;
        int32_t range = 0;
        std::memcpy(&start, &source[pos], sizeof(start));
        std::memcpy(&range, &source[pos + 4], sizeof(range));
        if (int64_t(start) + int64_t(state.marker_bias) != int64_t(pos)) continue;
        if (range < 8 || int64_t(pos) + int64_t(range) > int64_t(state.world_end)) continue;
        const int64_t shifted = int64_t(pos) - delta;
        if (shifted <= 0 || size_t(shifted) + 4 > converted.size()) continue;
        const uint32_t value = uint32_t(shifted);
        std::memcpy(&converted[size_t(shifted)], &value, sizeof(value));
        ++patched;
    }
    return patched;
}

#ifdef SAVEDIT_HAS_WORLD_REX
// Rewrites the REX legacy integrity-marker words (single absolute-offset word)
// after the world payload moved by -delta. The REX walker validated every marker
// offset, so only those words are touched.
size_t rebase_rex_markers(std::vector<uint8_t>& converted, const savedit::RexWorldState& state,
                          int64_t delta) {
    size_t patched = 0;
    if (delta <= 0) return 0;
    for (const savedit::RexMarkerCheck& marker : state.markers) {
        const int64_t shifted = int64_t(marker.offset) - delta;
        if (shifted <= 0 || size_t(shifted) + 4 > converted.size()) continue;
        const uint32_t value = uint32_t(shifted);
        std::memcpy(&converted[size_t(shifted)], &value, sizeof(value));
        ++patched;
    }
    return patched;
}
#endif

// Refuses to hand back a converted save the editor cannot parse again.
void validate_converted_save(const std::vector<uint8_t>& converted, savedit::EngineVariant engine) {
    const savedit::SaveHeader out_header = savedit::parse_save(converted);
    if (out_header.engine != engine) {
        throw std::runtime_error("conversion changed the detected engine variant");
    }
    if (engine == savedit::EngineVariant::M2EX) {
        const savedit::CampaignState state = savedit::read_campaign(converted, out_header);
        if (!state.supported) {
            throw std::runtime_error("converted save failed to re-parse: " + state.unsupported_reason);
        }
        if (state.checksum.present && !state.checksum_verified) {
            throw std::runtime_error("converted save failed world-checksum verification");
        }
        return;
    }
#ifdef SAVEDIT_HAS_WORLD_REX
    if (engine == savedit::EngineVariant::REX) {
        const savedit::RexWorldState rex = savedit::read_rex_world(converted, out_header);
        if (!rex.supported) {
            throw std::runtime_error("converted REX save failed to re-parse: " + rex.unsupported_reason);
        }
        if (rex.marker_failures != 0) {
            throw std::runtime_error("converted REX save has " + std::to_string(rex.marker_failures) +
                                     " invalid integrity markers");
        }
        return;
    }
#endif
    throw std::runtime_error("cannot verify a conversion for this engine variant");
}

}  // namespace

SaveConversion convert_save(const std::vector<uint8_t>& save, const savedit::SaveHeader& header,
                            uint16_t target_magic, const DataDirContext& dirs) {
    SaveConversion result;
    result.source_magic = header.magic;
    result.target_magic = target_magic;
    if (target_magic != savedit::MAGIC_V2 && target_magic != savedit::MAGIC_V3) {
        throw std::runtime_error("unsupported conversion target");
    }
    if (header.engine != savedit::EngineVariant::M2EX && header.engine != savedit::EngineVariant::REX) {
        throw std::runtime_error("cannot convert an unrecognised save engine; only M2EX and REX saves are supported");
    }
    if (header.magic == target_magic) {
        result.no_op = true;
        result.data = save;
        result.warnings.push_back(std::string("save is already ") + magic_version_label(target_magic) +
                                  "; nothing to convert");
        return result;
    }

    if (target_magic == savedit::MAGIC_V3) {
        if (header.magic != savedit::MAGIC_V2) {
            throw std::runtime_error("only V2 saves can be converted to V3");
        }
        savedit::SaveHeader target_header = header;
        target_header.offices.clear();
        target_header.role_modes.clear();
        target_header.role_assignments.clear();
        std::vector<std::string> metadata_notes;
#ifdef SAVEDIT_HAS_V3_METADATA_BUILDER
        const bool built = savedit::build_v3_metadata(dirs.options.effective_dirs(), target_header, metadata_notes);
        for (const std::string& note : metadata_notes) result.warnings.push_back(note);
        if (!built) {
            result.warnings.push_back(
                "V3 metadata: the shared data-file registry resolved no custom offices; writing an empty "
                "metadata block");
        }
#else
        target_header.offices = load_office_data_files(dirs.options.effective_dirs(), metadata_notes);
        for (const std::string& note : metadata_notes) result.warnings.push_back(note);
        if (target_header.offices.empty()) {
            result.warnings.push_back(
                "V3 metadata: no custom offices found in the declared/detected data directories; writing an "
                "empty metadata block (custom offices and the role overlay are not embedded)");
        }
        else {
            result.warnings.push_back(
                "V3 metadata: embedding " + std::to_string(target_header.offices.size()) +
                " custom offices from descr_offices_ex.txt; the role overlay has no data-file source and is "
                "left empty");
        }
#endif
        result.custom_offices = target_header.offices.size();
        result.role_entries = target_header.role_modes.size() + target_header.role_assignments.size();
        savedit::EditOptions options;
        options.target_magic = savedit::MAGIC_V3;
        std::vector<uint8_t> converted = savedit::apply_edits(save, target_header, options);
        const savedit::SaveHeader out_header = savedit::parse_save(converted);
        result.metadata_bytes = int64_t(out_header.world_start) - int64_t(header.world_start);
        if (result.metadata_bytes <= 0) {
            throw std::runtime_error("V3 metadata block was not inserted as expected");
        }
        validate_converted_save(converted, header.engine);
        result.data = std::move(converted);
        return result;
    }

    // target_magic == MAGIC_V2
    if (header.magic != savedit::MAGIC_V3) {
        throw std::runtime_error("only V3 saves can be converted to V2");
    }
    savedit::EditOptions options;
    options.target_magic = savedit::MAGIC_V2;
    std::vector<uint8_t> converted = savedit::apply_edits(save, header, options);
    const savedit::SaveHeader out_header = savedit::parse_save(converted);
    const int64_t delta = int64_t(header.world_start) - int64_t(out_header.world_start);
    if (delta <= 0) throw std::runtime_error("V3 metadata block size could not be determined");
    result.metadata_bytes = delta;
    result.custom_offices = header.offices.size();
    result.role_entries = header.role_modes.size() + header.role_assignments.size();
    if (result.custom_offices != 0 || result.role_entries != 0) {
        result.warnings.push_back(
            "V3 metadata is dropped by the V2 container: " + std::to_string(result.custom_offices) +
            " custom offices and " + std::to_string(result.role_entries) +
            " role entries cannot be represented in V2");
    }
    if (header.engine == savedit::EngineVariant::M2EX) {
        const savedit::CampaignState source = savedit::read_campaign(save, header);
        if (!source.supported) {
            throw std::runtime_error("cannot convert: M2EX campaign parse failed: " + source.unsupported_reason);
        }
        result.markers_rebased = rebase_m2_markers(converted, save, source, delta);
        if (source.checksum.present) {
            savedit::WorldChecksumInfo checksum = source.checksum;
            checksum.checksum_offset = size_t(int64_t(checksum.checksum_offset) - delta);
            checksum.covered_start = size_t(int64_t(checksum.covered_start) - delta);
            checksum.stored = 0;
            savedit::update_world_checksum(converted, checksum);
        }
    }
#ifdef SAVEDIT_HAS_WORLD_REX
    else {
        const savedit::RexWorldState source = savedit::read_rex_world(save, header);
        if (!source.supported) {
            throw std::runtime_error("cannot convert: REX campaign parse failed: " + source.unsupported_reason);
        }
        result.markers_rebased = rebase_rex_markers(converted, source, delta);
    }
#endif
    validate_converted_save(converted, header.engine);
    result.data = std::move(converted);
    return result;
}

// Adds the transport-owned capabilities/data-dir facts to the parser's campaign
// JSON object: edit capability flags (already engine-aware), conversion
// availability, and the effective data-dir overlay used for name resolution.
std::string with_report_additions(const std::string& campaign_json, const savedit::SaveHeader& header,
                                  const DataDirContext& dirs) {
    if (campaign_json.size() < 2 || campaign_json.front() != '{') return campaign_json;
    bool parser_reports_data_dirs = false;
    try {
        const savedit::JsonValue value = savedit::parse_json(campaign_json);
        const savedit::JsonValue* supported = value.find("supported");
        if (supported == nullptr || !supported->is_bool() || !supported->boolean) return campaign_json;
        // Parsers that already emit the effective overlay themselves own that key
        // (REX does today); injecting a second "data_dirs" member would duplicate it.
        parser_reports_data_dirs = value.find("data_dirs") != nullptr;
    }
    catch (const std::exception&) {
        return campaign_json;
    }
    const bool legacy_compatible =
        (header.engine == savedit::EngineVariant::M2EX && header.world_version == 13) ||
        (header.engine == savedit::EngineVariant::REX && header.world_version == 35);
    std::string fragment;
    if (!header.campaign_edit_supported() ||
        (!savedit::detect_edition(header).known && !legacy_compatible)) {
        // Newer parsed class layouts and unregistered current-layout class
        // sets are read-only; report that explicitly so UI/API clients cannot
        // treat them as editable merely because parsing succeeded. Old
        // baseline layouts keep the pre-Phase-1 compatibility exception.
        fragment = "\"editable\":false,\"edits_supported\":false,\"read_only\":true,";
    }
    else if (header.campaign_fixed_width_only()) {
        const std::string engine_name = header.engine == savedit::EngineVariant::REX ? "REX" : "M2EX";
        const std::string notes =
            "Current " + engine_name + " class versions: fixed-width edits only "
            "(turn, year, season, faction treasury, settlement population, character age). "
            "Structural, status, position and trait edits are refused until their writers are validated";
        fragment = "\"editable\":true,\"edits_supported\":true,\"read_only\":false,"
                   "\"edit_scope\":\"partial\",\"edit_notes\":\"" + notes + "\",";
    }
    if (fragment.empty()) fragment = edit_capabilities_fragment(header.engine);
    if (fragment.empty()) {
        if (header.engine == savedit::EngineVariant::M2EX || header.engine == savedit::EngineVariant::REX) {
            // Editing not linked in this build, but the container conversion still
            // works: advertise the honest read-only state plus convert_targets.
            fragment = "\"editable\":false,\"edits_supported\":false,\"read_only\":true,";
        }
        else {
            return campaign_json;
        }
    }
    // Conversion availability (save_format path; both supported engines).
    fragment += "\"convert_targets\":[\"v2\",\"v3\"],";
    const std::vector<std::string> dirs_used = dirs.options.effective_dirs();
    if (!dirs_used.empty() && !parser_reports_data_dirs) {
        fragment += "\"data_dirs\":[";
        for (size_t i = 0; i < dirs_used.size(); ++i) {
            if (i) fragment += ",";
            fragment += savedit::json_escape(dirs_used[i]);
        }
        fragment += "],\"data_dirs_source\":\"";
        fragment += dirs.auto_detected ? "auto" : "explicit";
        fragment += "\",";
    }
    if (!dirs.notes.empty()) {
        fragment += "\"data_dir_notes\":[";
        for (size_t i = 0; i < dirs.notes.size(); ++i) {
            if (i) fragment += ",";
            fragment += savedit::json_escape(dirs.notes[i]);
        }
        fragment += "],";
    }
    std::string out = campaign_json;
    out.insert(1, fragment);
    return out;
}

struct CliEditArgs {
    std::string out_path;
    std::string treasury;
    std::string status;
    std::string owner;
    std::string turn;
    std::string world_year;
    std::string world_season;
    std::string target;
    std::string char_age;
    std::string char_pos;
    // v2 CLI modes
    std::string edits_path;
    std::string data_dir;
    std::string data_dirs;  // ordered overlay, ';' separated
    std::string unit_checksum;         // --data-hash: external engine unit_db checksum (hex/dec)
    std::string unit_checksum_source;  // optional provenance label
    std::string faction_filter;  // --faction for read commands
    bool notes = false;          // --notes for --scan
    std::string hex_length;      // optional length for --hex
    std::string script_lines;    // --script-lines A-B (1-based)
    std::string script_grep;     // --script-grep text
    std::string script_reencode_path;  // --script-reencode <file>
    long low_depth = -1;          // --depth for --tree
    bool low_all = false;         // --all for --tree
    bool low_family = false;      // --family for --links
    std::string low_at;           // --at for --tree/--roundtrip
    std::string low_class;        // --class for --decode
    std::string low_target;       // --decode target
    bool dip_tsv = false;         // --diplomacy --tsv
    bool dip_json = false;        // --diplomacy --json
    bool msg_tsv = false;         // --messages --tsv
    bool msg_json = false;        // --messages --json
    bool msg_text = false;        // --messages --text
    bool msg_missions = false;    // --messages --missions
    bool update_json = false;     // --check-updates/--update --json
    std::string update_target;    // --update-target <path>
    bool auto_update_set = false; // --auto-update / --no-auto-update
    std::string auto_update_mode; // check or off
};

void print_startup_update_notice(const savedit::UpdateCheck& info) {
    if (!info.ok) {
        std::cerr << "startup update check failed: " << info.error << "\n";
        return;
    }
    if (info.available) {
        std::cerr << "UPDATE AVAILABLE: " << info.current_version << " -> " << info.latest_version
                  << " (tag " << info.tag << ")"
                  << (info.release_url.empty() ? "" : "; " + info.release_url) << "\n"
                  << "Run --update or use the editor's Update now button.\n";
    }
    else {
        std::cerr << "Update check: already up to date (" << info.latest_version << ").\n";
    }
}

int run_cli_set_auto_update(const std::string& mode) {
    std::string error;
    if (!save_auto_update_mode(mode, error)) {
        std::cerr << "error: " << error << "\n";
        return 2;
    }
    const std::string normalized = normalize_update_mode(mode);
    std::cout << "auto_update = " << normalized << " (startup update check; config: "
              << editor_config_path() << ")\n";
    return 0;
}

int run_cli_version() {
    std::cout << savedit::editor_version_string() << "\n";
    return 0;
}

int run_cli_check_updates(const CliEditArgs& args) {
    const savedit::UpdateCheck info = savedit::check_for_update();
    if (args.update_json) {
        std::cout << savedit::update_check_json(info) << "\n";
    }
    else {
        std::cout << savedit::editor_version_string() << "\n";
        if (!info.ok) std::cerr << "error: " << info.error << "\n";
        else if (info.available) {
            std::cout << "Update available: " << info.latest_version << " (tag " << info.tag << ")\n";
            if (!info.release_url.empty()) std::cout << "Release: " << info.release_url << "\n";
            if (!info.asset_name.empty()) std::cout << "Asset: " << info.asset_name << "\n";
            if (!info.notes.empty()) std::cout << "Notes:\n" << info.notes << "\n";
        }
        else {
            std::cout << "Already up to date (latest " << info.latest_version << ").\n";
        }
    }
    return info.ok ? 0 : 2;
}

int run_cli_update(const CliEditArgs& args) {
    const savedit::UpdateApply applied = savedit::apply_update(args.update_target);
    if (args.update_json) std::cout << savedit::update_apply_json(applied) << "\n";
    else if (!applied.error.empty()) std::cerr << "error: " << applied.error << "\n";
    else std::cout << applied.message << "\n";
    return applied.ok ? 0 : 2;
}

int run_cli_edit(const std::string& path, const CliEditArgs& args) {
    if (args.out_path.empty()) {
        std::cerr << "error: --edit needs --out <file>\n";
        return 2;
    }
    std::vector<uint8_t> save = read_file(path);
    savedit::SaveHeader header = savedit::parse_save(save);
    const savedit::CampaignState campaign = savedit::read_campaign(save, header);
    savedit::CampaignEdit edit;
    bool wants_edit = false;
    if (!args.treasury.empty()) {
        if (!parse_pair_list(args.treasury, edit.faction_treasury)) throw std::runtime_error("bad --treasury");
        wants_edit = true;
    }
    if (!args.status.empty()) {
        if (!parse_pair_list(args.status, edit.faction_status)) throw std::runtime_error("bad --status");
        wants_edit = true;
    }
    if (!args.owner.empty()) {
        if (!parse_pair_list(args.owner, edit.settlement_owner)) throw std::runtime_error("bad --owner");
        wants_edit = true;
    }
    int number = 0;
    if (!args.turn.empty()) {
        if (!parse_int(args.turn, number)) throw std::runtime_error("bad --turn");
        edit.set_turn = true;
        edit.turn = uint32_t(number);
        wants_edit = true;
    }
    float number_float = 0.0f;
    if (!args.world_year.empty()) {
        if (!parse_float(args.world_year, number_float)) throw std::runtime_error("bad --world-year");
        edit.set_year = true;
        edit.year_value = number_float;
        wants_edit = true;
    }
    if (!args.world_season.empty()) {
        if (!parse_int(args.world_season, number)) throw std::runtime_error("bad --world-season");
        edit.set_season = true;
        edit.season_value = number;
        wants_edit = true;
    }
    if (!args.char_age.empty()) {
        if (!parse_character_age_list(args.char_age, edit.character_edits)) {
            throw std::runtime_error("bad --char-age (expect faction:character=age[;...])");
        }
        wants_edit = true;
    }
    if (!args.char_pos.empty()) {
        if (!parse_character_pos_list(args.char_pos, edit.character_edits)) {
            throw std::runtime_error("bad --char-pos (expect faction:character=sx,sy[;...])");
        }
        wants_edit = true;
    }
    if (wants_edit) {
        if (!campaign.supported) {
            throw std::runtime_error("campaign state not editable: " + campaign.unsupported_reason);
        }
        if (!savedit::campaign_is_editable(campaign)) {
            throw std::runtime_error("campaign state not editable: this class version is read-only until its edit writer is validated");
        }
        save = savedit::apply_campaign_edits(save, campaign, edit);
    }
    if (!args.target.empty()) {
        savedit::EditOptions options;
        if (args.target == "v2") options.target_magic = savedit::MAGIC_V2;
        else if (args.target == "v3") options.target_magic = savedit::MAGIC_V3;
        else throw std::runtime_error("bad --target (v2|v3)");
        const savedit::SaveHeader refreshed = savedit::parse_save(save);
        save = savedit::apply_edits(save, refreshed, options);
    }
    std::ofstream out(args.out_path, std::ios::binary);
    if (!out) throw std::runtime_error("cannot write " + args.out_path);
    out.write(reinterpret_cast<const char*>(save.data()), std::streamsize(save.size()));
    out.close();
    const savedit::SaveHeader written_header = savedit::parse_save(save);
    const savedit::CampaignState written = savedit::read_campaign(save, written_header);
    std::cout << "wrote " << args.out_path << ": " << save.size() << " bytes";
    if (written.supported) {
        std::cout << ", checksum " << (written.checksum_verified ? "VERIFIED" : "MISMATCH");
    }
    std::cout << "\n";
    return written.supported ? (written.checksum_verified ? 0 : 1) : 0;
}

// --report-v2: same JSON report as POST /api/report (v2 campaign JSON, no
// layout bloat) so the report path is testable without a browser. REX saves are
// dispatched to the REX world parser; M2EX saves use the v2 campaign layer.
savedit::DataOptions cli_data_options(const CliEditArgs& args) {
    savedit::DataOptions options;
    options.data_dir = args.data_dir;
    if (!args.data_dirs.empty()) options.data_dirs = split_overlay_dirs(args.data_dirs);
    return options;
}

// Prints the data directories actually used (and any discovery notes) to stderr
// so the textual CLI report/edit/convert paths stay transparent.
void print_data_dir_context(const DataDirContext& dirs, const std::string& save_path) {
    const std::vector<std::string> effective = dirs.options.effective_dirs();
    if (effective.empty()) {
        if (!save_path.empty()) {
            std::cerr << "data dirs: none detected for " << save_path << "\n";
        }
        return;
    }
    std::cerr << (dirs.config_detected ? "config data dirs: "
                                      : (dirs.auto_detected ? "auto-detected data dirs: " : "data dirs: "));
    for (size_t i = 0; i < effective.size(); ++i) {
        if (i) std::cerr << ";";
        std::cerr << effective[i];
    }
    std::cerr << "\n";
    for (const std::string& note : dirs.notes) std::cerr << "note: " << note << "\n";
}

int run_cli_report_v2(const std::string& path, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    print_data_dir_context(dirs, path);
    const std::string campaign_json = v2_campaign_report_json(save, header, dirs);
    std::cout << combined_report_json_with_campaign(save, header, campaign_json, path) << "\n";
    return 0;
}

// --data-hash: P2-07 data-hash report. Reads the 14 hashed data files from the
// resolved data roots and compares them with the save's stored data checksum.
// The save flag semantics are the engine's (WORLD::save/load): when
// [hotseat] validate_data is on, the stored value is
// rand1 + rand2 + turn + 14 file checksums + unit_db.game_init_checksum().
// The unit DB checksum is not recomputable from the file bytes (the engine
// hashes parsed UNIT_DESCRIPTION records, and m2sav cannot recompute it
// either); --unit-checksum lets a caller supply the engine's
// game_init_checksum (e.g. from `M2EX.exe --dump-db`) for an exact verdict.
int run_cli_data_hash(const std::string& path, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    print_data_dir_context(dirs, path);

    savedit::DataHashSaveInfo info;
    if (header.engine == savedit::EngineVariant::M2EX) {
        try {
            const savedit::CampaignState campaign = savedit::read_campaign_v2(save, header, dirs.options);
            if (campaign.supported && campaign.prefs_known) {
                info.flags_known = true;
                info.validate_data = campaign.validate_data;
                info.allow_validation_failures = campaign.allow_validation_failures;
                info.save_prefs = campaign.save_prefs;
                info.file_checks_passed = campaign.validated_savegame;
                info.data_checks_passed = campaign.validated_data;
                info.data_checksum_known = campaign.world_end >= 8;
                info.reported_data_checksum = campaign.data_checksum_stored;
                info.seeds_known = true;
                info.rand1 = campaign.rand1;
                info.rand2 = campaign.rand2;
                info.turn = campaign.turn_number;
                info.seed_sum = campaign.rand1 + campaign.rand2 + campaign.turn_number;
            }
        }
        catch (const std::exception&) {
            // The file-side report still runs; save flags stay unknown, so the
            // verdict is "not-applicable" rather than a fabricated comparison.
        }
    }

    savedit::DataHashOptions options;
    options.data_dirs = dirs.options.effective_dirs();
    if (!args.unit_checksum.empty()) {
        char* end = nullptr;
        const unsigned long parsed = std::strtoul(args.unit_checksum.c_str(), &end, 0);
        if (end == args.unit_checksum.c_str() || *end != '\0' || parsed > 0xFFFFFFFFul) {
            std::cerr << "error: bad --unit-checksum (expected a 32-bit value, hex or decimal)\n";
            return 2;
        }
        options.unit_checksum_known = true;
        options.unit_checksum = static_cast<uint32_t>(parsed);
        options.unit_checksum_source =
            args.unit_checksum_source.empty() ? "supplied on the command line" : args.unit_checksum_source;
    }
    const savedit::DataHashReport report = savedit::build_data_hash_report(info, options);
    std::cout << savedit::data_hash_report_json(report) << "\n";
    return 0;
}

// ---- character name lookup (console and in-game names) --------------------

std::string normalize_character_search(const std::string& text) {
    std::string out;
    bool pending_space = false;
    for (const char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c == '_' || std::isspace(c)) {
            pending_space = true;
            continue;
        }
        if (pending_space && !out.empty()) out.push_back(' ');
        pending_space = false;
        out.push_back(char(std::tolower(c)));
    }
    return out;
}

std::string json_text(const savedit::JsonValue* object, const char* key) {
    if (object == nullptr) return {};
    const savedit::JsonValue* value = object->find(key);
    return value != nullptr && value->is_string() ? value->text : std::string();
}

bool json_flag(const savedit::JsonValue* object, const char* key, bool fallback = false) {
    if (object == nullptr) return fallback;
    const savedit::JsonValue* value = object->find(key);
    return value != nullptr && value->is_bool() ? value->boolean : fallback;
}

int64_t json_integer(const savedit::JsonValue* object, const char* key, int64_t fallback = -1) {
    if (object == nullptr) return fallback;
    const savedit::JsonValue* value = object->find(key);
    if (value == nullptr) return fallback;
    int64_t number = 0;
    if (value->is_number() && value->get_int64(number)) return number;
    if (value->is_object()) {
        const savedit::JsonValue* nested = value->find("value");
        if (nested != nullptr && nested->is_number() && nested->get_int64(number)) return number;
    }
    return fallback;
}

std::string joined_character_name(const std::string& forename, const std::string& surname) {
    if (surname.empty()) return forename;
    if (forename.empty()) return surname;
    return forename + " " + surname;
}

struct CharacterNameCandidate {
    int64_t faction_index = 0;
    int64_t faction_type = 0;
    std::string faction_key;
    int64_t record_index = -1;
    int64_t character_index = -1;
    bool on_map = false;
    std::string console_name;
    std::string display_name;
    std::string kind;
    int64_t age = -1;
    int64_t sx = 0;
    int64_t sy = 0;
    bool is_leader = false;
    bool is_heir = false;
};

int run_cli_character(const std::string& path, const std::string& query, const CliEditArgs& args) {
    if (query.empty()) {
        std::cerr << "error: --character needs a name\n";
        return 2;
    }
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    const std::string campaign_json = v2_campaign_report_json(save, header, dirs);
    const std::string report_text = combined_report_json_with_campaign(save, header, campaign_json, path);
    const savedit::JsonValue report = savedit::parse_json(report_text);
    const savedit::JsonValue* campaign = report.find("campaign");
    const savedit::JsonValue* factions = campaign != nullptr ? campaign->find("factions") : nullptr;
    if (factions == nullptr || !factions->is_array() || campaign->find("supported") == nullptr ||
        !json_flag(campaign, "supported")) {
        std::cerr << "error: campaign is not supported for character lookup\n";
        return 2;
    }
    std::vector<CharacterNameCandidate> candidates;
    for (const savedit::JsonValue& faction : factions->items) {
        const int64_t faction_index = json_integer(&faction, "index", 0);
        const int64_t faction_type = json_integer(&faction, "type", faction_index);
        const std::string faction_key = json_text(&faction, "faction_key");
        const savedit::JsonValue* characters = faction.find("characters");
        const savedit::JsonValue* records = faction.find("records");
        if (records != nullptr && records->is_array() && !records->items.empty()) {
            for (const savedit::JsonValue& record : records->items) {
                CharacterNameCandidate candidate;
                candidate.faction_index = faction_index;
                candidate.faction_type = faction_type;
                candidate.faction_key = faction_key;
                candidate.record_index = json_integer(&record, "index", -1);
                candidate.character_index = json_integer(&record, "character_index", -1);
                candidate.on_map = json_flag(&record, "on_map");
                candidate.console_name = json_text(&record, "console_name");
                if (candidate.console_name.empty()) {
                    candidate.console_name = joined_character_name(json_text(&record, "name"),
                                                                 json_text(&record, "surname"));
                }
                candidate.display_name = json_text(&record, "display_name");
                if (candidate.display_name.empty()) candidate.display_name = candidate.console_name;
                candidate.age = json_integer(&record, "age", -1);
                candidate.is_leader = json_flag(&record, "is_faction_leader");
                candidate.is_heir = json_flag(&record, "is_faction_heir");
                if (candidate.on_map && characters != nullptr && characters->is_array() &&
                    candidate.character_index >= 0) {
                    for (const savedit::JsonValue& character : characters->items) {
                        if (json_integer(&character, "index", -1) != candidate.character_index) continue;
                        candidate.kind = json_text(&character, "kind");
                        candidate.sx = json_integer(&character, "sx", 0);
                        candidate.sy = json_integer(&character, "sy", 0);
                        break;
                    }
                }
                candidates.push_back(std::move(candidate));
            }
            continue;
        }
        if (characters == nullptr || !characters->is_array()) continue;
        for (const savedit::JsonValue& character : characters->items) {
            CharacterNameCandidate candidate;
            candidate.faction_index = faction_index;
            candidate.faction_type = faction_type;
            candidate.faction_key = faction_key;
            candidate.record_index = json_integer(&character, "index", -1);
            candidate.character_index = candidate.record_index;
            candidate.on_map = true;
            candidate.console_name = json_text(&character, "console_name");
            if (candidate.console_name.empty()) {
                candidate.console_name = json_text(&character, "name");
                if (candidate.console_name.empty()) {
                    candidate.console_name = joined_character_name(json_text(&character, "name_label"),
                                                                   json_text(&character, "surname_label"));
                }
            }
            candidate.display_name = json_text(&character, "display_name");
            if (candidate.display_name.empty()) candidate.display_name = candidate.console_name;
            candidate.kind = json_text(&character, "kind");
            candidate.age = json_integer(&character, "age", -1);
            candidate.sx = json_integer(&character, "sx", 0);
            candidate.sy = json_integer(&character, "sy", 0);
            candidate.is_leader = json_flag(&character, "is_faction_leader");
            candidate.is_heir = json_flag(&character, "is_faction_heir");
            candidates.push_back(std::move(candidate));
        }
    }

    const std::string normalized_query = normalize_character_search(query);
    std::vector<size_t> exact;
    std::vector<size_t> substring;
    std::vector<size_t> words;
    std::vector<std::string> tokens;
    {
        std::string token;
        for (const char c : normalized_query) {
            if (c == ' ') {
                if (!token.empty()) tokens.push_back(token);
                token.clear();
            }
            else {
                token.push_back(c);
            }
        }
        if (!token.empty()) tokens.push_back(token);
    }
    auto has_all_words = [&](const std::string& text) {
        if (tokens.empty()) return false;
        for (const std::string& token : tokens) {
            if (text.find(token) == std::string::npos) return false;
        }
        return true;
    };
    for (size_t i = 0; i < candidates.size(); ++i) {
        const std::string console_norm = normalize_character_search(candidates[i].console_name);
        const std::string display_norm = normalize_character_search(candidates[i].display_name);
        if (console_norm == normalized_query || display_norm == normalized_query) {
            exact.push_back(i);
        }
        if (console_norm.find(normalized_query) != std::string::npos ||
            display_norm.find(normalized_query) != std::string::npos) {
            substring.push_back(i);
        }
        if (has_all_words(console_norm) || has_all_words(display_norm)) words.push_back(i);
    }
    std::string match;
    std::vector<size_t> matches;
    if (!exact.empty()) {
        match = exact.size() == 1 ? "exact" : "ambiguous";
        matches = exact;
    }
    else if (!substring.empty()) {
        match = substring.size() == 1 ? "substring" : "ambiguous";
        matches = substring;
    }
    else if (!words.empty()) {
        match = words.size() == 1 ? "word" : "ambiguous";
        matches = words;
    }
    else {
        match = "not_found";
    }
    std::cout << "{\"query\":" << savedit::json_escape(query)
              << ",\"match\":" << savedit::json_escape(match)
              << ",\"count\":" << matches.size() << ",\"matches\":[";
    for (size_t i = 0; i < matches.size(); ++i) {
        const CharacterNameCandidate& c = candidates[matches[i]];
        if (i) std::cout << ",";
        std::cout << "{\"faction\":" << c.faction_type
                  << ",\"faction_index\":" << c.faction_index
                  << ",\"faction_key\":" << savedit::json_escape(c.faction_key)
                  << ",\"record_index\":" << c.record_index
                  << ",\"character_index\":" << c.character_index
                  << ",\"on_map\":" << (c.on_map ? "true" : "false")
                  << ",\"console_name\":" << savedit::json_escape(c.console_name)
                  << ",\"display_name\":" << savedit::json_escape(c.display_name)
                  << ",\"kind\":" << savedit::json_escape(c.kind)
                  << ",\"age\":" << c.age
                  << ",\"sx\":" << c.sx << ",\"sy\":" << c.sy
                  << ",\"is_faction_leader\":" << (c.is_leader ? "true" : "false")
                  << ",\"is_faction_heir\":" << (c.is_heir ? "true" : "false") << "}";
    }
    std::cout << "]}\n";
    return match == "exact" || match == "substring" || match == "word" ? 0 : 2;
}

// --check-antitraits <traits-file | mod-folder>: definition-only AntiTrait
// checks (P2-08).  No save is read.  The rules mirror the documented engine
// faults: a shared anti-trait (named by two or more trait definitions) and the
// legacy NoGoingBackLevel push (>= 2); unknown names, duplicate definitions
// and lists over 20 are reported too.
int run_cli_check_antitraits(const std::string& input) {
    std::vector<std::string> candidates;
    candidates.push_back(input);
    candidates.push_back(input + "/data/export_descr_character_traits.txt");
    candidates.push_back(input + "/export_descr_character_traits.txt");
    savedit::datafiles::Tables tables;
    std::string loaded;
    for (const std::string& candidate : candidates) {
        if (path_exists(candidate) && tables.load_traits_file(candidate)) {
            loaded = candidate;
            break;
        }
    }
    if (loaded.empty()) {
        std::cerr << "error: no export_descr_character_traits.txt found at " << input << "\n";
        return 2;
    }
    auto lower = [](const std::string& text) {
        std::string out;
        out.reserve(text.size());
        for (const char c : text) out.push_back(char(std::tolower(static_cast<unsigned char>(c))));
        return out;
    };
    std::map<std::string, int> trait_counts;
    for (const auto& trait : tables.traits) ++trait_counts[lower(trait.name)];
    std::map<std::string, std::string> anti_display;
    std::map<std::string, std::vector<size_t>> anti_refs;
    int with_anti = 0;
    int with_no_going_back = 0;
    int unknown_refs = 0;
    int over_limit = 0;
    std::vector<size_t> no_going_back;
    for (size_t i = 0; i < tables.traits.size(); ++i) {
        const auto& trait = tables.traits[i];
        if (!trait.anti_traits.empty()) ++with_anti;
        if (trait.no_going_back_level > 0) ++with_no_going_back;
        if (trait.anti_traits.size() > 20) ++over_limit;
        if (trait.no_going_back_level >= 2 && !trait.anti_traits.empty()) no_going_back.push_back(i);
        for (const std::string& anti : trait.anti_traits) {
            const std::string key = lower(anti);
            anti_display.emplace(key, anti);
            anti_refs[key].push_back(i);
            if (trait_counts.find(key) == trait_counts.end()) ++unknown_refs;
        }
    }
    int shared = 0;
    int duplicate_traits = 0;
    for (const auto& entry : anti_refs) {
        if (entry.second.size() >= 2) ++shared;
    }
    for (const auto& entry : trait_counts) {
        if (entry.second > 1) ++duplicate_traits;
    }
    std::cout << loaded << "\n";
    std::cout << tables.traits.size() << " traits, " << with_anti << " with AntiTraits, "
              << with_no_going_back << " with NoGoingBackLevel\n";
    std::cout << "(not tested in game)\n\n";
    std::cout << "== kingdoms.exe: AntiTraits with NoGoingBackLevel 2 or more: "
              << no_going_back.size() << " traits\n";
    for (const size_t index : no_going_back) {
        const auto& trait = tables.traits[index];
        std::cout << "  line " << trait.line << " " << trait.name << ": NoGoingBackLevel "
                  << trait.no_going_back_level << " of " << trait.levels << " levels, "
                  << trait.effects << " effects\n";
    }
    std::cout << "== both engines: traits named by two or more AntiTraits lists: " << shared << "\n";
    for (const auto& entry : anti_refs) {
        if (entry.second.size() < 2) continue;
        std::cout << "  " << anti_display[entry.first] << ":";
        for (const size_t index : entry.second) std::cout << " " << tables.traits[index].name;
        std::cout << "\n";
    }
    std::cout << "== AntiTraits naming no trait in the file: " << unknown_refs << "\n";
    if (unknown_refs > 0) {
        for (const auto& entry : anti_refs) {
            if (trait_counts.find(entry.first) == trait_counts.end()) {
                std::cout << "  " << anti_display[entry.first] << " (from";
                for (const size_t index : entry.second) std::cout << " " << tables.traits[index].name;
                std::cout << ")\n";
            }
        }
    }
    std::cout << "== traits defined more than once: " << duplicate_traits << "\n";
    for (const auto& entry : trait_counts) {
        if (entry.second > 1) {
            std::cout << "  " << entry.first << " x " << entry.second << "\n";
        }
    }
    std::cout << "== AntiTraits lists over 20 entries: " << over_limit << "\n";
    for (const auto& trait : tables.traits) {
        if (trait.anti_traits.size() > 20) {
            std::cout << "  " << trait.name << ": " << trait.anti_traits.size() << " entries\n";
        }
    }
    return 0;
}

// --hex <save> <offset> [length]: raw byte dump (offset may be 0x-prefixed or
// decimal).  A low-level inspection aid; it never writes.
int run_cli_hex(const std::string& path, const std::string& offset_text, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    char* end = nullptr;
    unsigned long long offset = std::strtoull(offset_text.c_str(), &end, 0);
    if (end == offset_text.c_str() || *end != '\0') {
        std::cerr << "error: --hex offset must be a number: " << offset_text << "\n";
        return 2;
    }
    size_t length = 64;
    if (!args.hex_length.empty()) {
        char* length_end = nullptr;
        unsigned long long parsed = std::strtoull(args.hex_length.c_str(), &length_end, 0);
        if (length_end == args.hex_length.c_str() || *length_end != '\0') {
            std::cerr << "error: --hex length must be a number: " << args.hex_length << "\n";
            return 2;
        }
        length = size_t(std::min<unsigned long long>(parsed, 4096));
    }
    if (offset >= save.size()) {
        std::cerr << "error: --hex offset " << offset << " is past the file size " << save.size() << "\n";
        return 2;
    }
    const size_t start = size_t(offset);
    const size_t end_pos = std::min(save.size(), start + length);
    for (size_t base = start; base < end_pos; base += 16) {
        std::ostringstream out;
        out << std::hex << std::setw(8) << std::setfill('0') << base << "  ";
        for (size_t i = 0; i < 16; ++i) {
            if (base + i < end_pos) out << std::setw(2) << std::setfill('0') << int(save[base + i]) << " ";
            else out << "   ";
        }
        out << " |";
        for (size_t i = 0; i < 16 && base + i < end_pos; ++i) {
            const unsigned char c = save[base + i];
            out << (c >= 32 && c < 127 ? char(c) : '.');
        }
        out << "|";
        std::cout << out.str() << "\n";
    }
    return 0;
}

// --diplomacy / --messages: P2-09/P2-10 read models, matching m2sav's
// diplomacy/messages commands.  Faction names come from the loaded data, then
// from the campaign layer; REX diplomacy uses the REX world walk, while the
// REX event log is refused (not located in the post-faction walk).
int run_cli_diplomacy(const std::string& path, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    savedit::datafiles::Tables tables;
    tables.load(dirs.options.effective_dirs());
    std::vector<std::string> faction_names = tables.faction_keys;
    savedit::DiplomacyMatrix matrix;
    std::vector<savedit::DiplomacyFaction> factions;
    if (header.engine == savedit::EngineVariant::REX) {
#ifdef SAVEDIT_HAS_WORLD_REX
        const savedit::RexWorldState rex = savedit::read_rex_world(save, header, dirs.options);
        if (!rex.supported) {
            std::cerr << "error: REX world walk failed: "
                      << (rex.unsupported_reason.empty() ? "unknown reason" : rex.unsupported_reason) << "\n";
            return 2;
        }
        matrix = savedit::read_diplomacy_rex(save, header, rex);
        if (matrix.parsed) factions = savedit::diplomacy_factions_from_rex(rex, faction_names);
#else
        std::cerr << "error: REX parser is not linked in this build\n";
        return 2;
#endif
    }
    else {
        const savedit::CampaignState campaign = savedit::read_campaign(save, header);
        if (faction_names.empty()) faction_names = campaign.data_tables.factions;
        matrix = savedit::read_diplomacy(save, header);
        if (matrix.parsed && campaign.supported) {
            factions = savedit::diplomacy_factions_from_campaign(campaign, header, faction_names);
        }
    }
    if (!matrix.parsed) {
        std::cerr << "error: " << matrix.error << "\n";
        return 2;
    }
    const std::vector<savedit::DiplomacyRow> rows = savedit::diplomacy_rows(matrix, factions);
    const std::vector<savedit::DiplomacyMismatch> mismatches =
        savedit::diplomacy_stance_mismatches(matrix, factions);
    if (args.dip_json) std::cout << savedit::diplomacy_json(matrix, factions, rows, mismatches) << "\n";
    else if (args.dip_tsv) std::cout << savedit::diplomacy_tsv(rows);
    else std::cout << savedit::diplomacy_text(rows);
    return 0;
}

int run_cli_messages(const std::string& path, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    savedit::datafiles::Tables tables;
    tables.load(dirs.options.effective_dirs());
    std::vector<std::string> faction_names = tables.faction_keys;
    if (faction_names.empty() && header.engine != savedit::EngineVariant::REX) {
        const savedit::CampaignState campaign = savedit::read_campaign(save, header);
        faction_names = campaign.data_tables.factions;
    }
    const savedit::MessageLog log = savedit::read_messages(save, header);
    if (!log.parsed) {
        std::cerr << "error: " << log.error << "\n";
        return 2;
    }
    if (args.msg_json) {
        std::cout << savedit::messages_json(log, faction_names) << "\n";
        return 0;
    }
    if (args.msg_missions) std::cout << savedit::missions_tsv(log, faction_names);
    else if (args.msg_tsv) std::cout << savedit::messages_tsv(log, faction_names);
    else std::cout << savedit::messages_text(log, faction_names, args.msg_text);
    std::cerr << savedit::messages_summary(log, args.msg_missions) << "\n";
    return 0;
}

// --tree/--decode/--links/--roundtrip: P2-12 low-level inspection.  The
// detailed implementation lives in lowlevel.cpp; this just maps CLI options.
int run_cli_lowlevel(const std::string& mode, const std::string& path, const CliEditArgs& args) {
    savedit::lowlevel::CliOptions options;
    options.mode = mode;
    options.path = path;
    options.target = args.low_target;
    options.at = args.low_at;
    options.class_name = args.low_class;
    options.depth = args.low_depth;
    options.all = args.low_all;
    options.family = args.low_family;
    return savedit::lowlevel::run_cli(options);
}

// --info <save>: compact JSON overview used by scripts; m2sav's full info also
// carries the chunk tree/versions, which remain for P2-12.
int run_cli_info(const std::string& path, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    const std::string campaign_json = v2_campaign_report_json(save, header, dirs);
    const std::string report_text = combined_report_json_with_campaign(save, header, campaign_json, path);
    const savedit::JsonValue report = savedit::parse_json(report_text);
    const savedit::JsonValue* campaign = report.find("campaign");
    if (campaign == nullptr) {
        std::cerr << "error: report has no campaign\n";
        return 2;
    }
    auto count = [&](const char* key) {
        const savedit::JsonValue* value = campaign->find(key);
        return value != nullptr && value->is_array() ? value->items.size() : 0;
    };
    int64_t records = 0;
    int64_t faction_armies = 0;
    int64_t faction_characters = 0;
    int64_t faction_count = 0;
    const savedit::JsonValue* factions = campaign->find("factions");
    if (factions != nullptr && factions->is_array()) {
        faction_count = int64_t(factions->items.size());
        for (const savedit::JsonValue& faction : factions->items) {
            const savedit::JsonValue* list = faction.find("records");
            if (list != nullptr && list->is_array()) records += int64_t(list->items.size());
            const savedit::JsonValue* armies = faction.find("armies");
            if (armies != nullptr && armies->is_array()) faction_armies += int64_t(armies->items.size());
            const savedit::JsonValue* characters = faction.find("characters");
            if (characters != nullptr && characters->is_array()) faction_characters += int64_t(characters->items.size());
        }
    }
    const std::string engine = json_text(&report, "engine");
    std::cout << "{\"engine\":" << savedit::json_escape(engine)
              << ",\"world_version\":" << json_integer(&report, "world_version", 0)
              << ",\"file_size\":" << json_integer(&report, "file_size", int64_t(save.size()))
              << ",\"campaign_supported\":" << (json_flag(campaign, "supported") ? "true" : "false")
              << ",\"data_files\":";
    const savedit::JsonValue* files = campaign->find("data_files");
    if (files != nullptr && files->is_object()) {
        // Re-emit the flags in a stable compact form.
        std::cout << "{";
        bool first = true;
        for (const auto& member : files->members) {
            if (!first) std::cout << ",";
            first = false;
            std::cout << savedit::json_escape(member.first) << ":" << (json_flag(files, member.first.c_str()) ? "true" : "false");
        }
        std::cout << "}";
    }
    else {
        std::cout << "{}";
    }
    std::cout << ",\"counts\":{\"factions\":" << faction_count
              << ",\"settlements\":" << count("settlements")
              << ",\"armies\":" << faction_armies
              << ",\"characters\":" << faction_characters
              << ",\"agents\":" << count("agents")
              << ",\"records\":" << records
              << "},\"checks\":";
    const savedit::JsonValue* checks = campaign->find("checks");
    int errors = 0, warnings = 0, notes = 0;
    if (checks != nullptr && checks->is_array()) {
        for (const savedit::JsonValue& check : checks->items) {
            const std::string severity = json_text(&check, "severity");
            if (severity == "error") ++errors;
            else if (severity == "warning") ++warnings;
            else ++notes;
        }
    }
    std::cout << "{\"errors\":" << errors << ",\"warnings\":" << warnings
              << ",\"notes\":" << notes << "}}\n";
    return 0;
}

// --foreign-armies <save> <faction>: other factions' armies (rebels included)
// standing in regions the selected faction holds; navies, garrisons and
// army-less/region-less positions are excluded.  Regions come from
// map_regions.tga + descr_regions.txt.
int run_cli_foreign_armies(const std::string& path, const std::string& faction_query,
                           const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    const std::string campaign_json = v2_campaign_report_json(save, header, dirs);
    const std::string report_text = combined_report_json_with_campaign(save, header, campaign_json, path);
    const savedit::JsonValue report = savedit::parse_json(report_text);
    const savedit::JsonValue* campaign = report.find("campaign");
    const savedit::JsonValue* factions = campaign != nullptr ? campaign->find("factions") : nullptr;
    if (campaign == nullptr || factions == nullptr || !factions->is_array() || !json_flag(campaign, "supported")) {
        std::cerr << "error: campaign is not supported for foreign armies\n";
        return 2;
    }
    const savedit::JsonValue* selected = nullptr;
    std::string query = faction_query;
    for (char& c : query) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (const savedit::JsonValue& faction : factions->items) {
        std::string key = json_text(&faction, "faction_key");
        std::string type = json_text(&faction, "type");
        for (char& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : type) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (key == query || type == query ||
            std::to_string(json_integer(&faction, "index", -2)) == query ||
            std::to_string(json_integer(&faction, "type", -2)) == query) {
            selected = &faction;
            break;
        }
    }
    if (selected == nullptr) {
        std::cerr << "error: no faction matches " << faction_query << "\n";
        return 2;
    }
    const int64_t selected_index = json_integer(selected, "index", -1);
    const std::string selected_key = json_text(selected, "faction_key");
    std::map<std::string, int64_t> region_owner;
    const savedit::JsonValue* all_settlements = campaign->find("settlements");
    if (all_settlements != nullptr && all_settlements->is_array()) {
        for (const savedit::JsonValue& settlement : all_settlements->items) {
            const std::string region = json_text(&settlement, "region");
            if (!region.empty()) region_owner[region] = json_integer(&settlement, "owner_faction", -1);
        }
    }
    std::vector<std::string> rows;
    for (const savedit::JsonValue& faction : factions->items) {
        const int64_t faction_index = json_integer(&faction, "index", -1);
        if (faction_index == selected_index) continue;
        const savedit::JsonValue* armies = faction.find("armies");
        const savedit::JsonValue* characters = faction.find("characters");
        if (armies == nullptr || !armies->is_array()) continue;
        for (const savedit::JsonValue& army : armies->items) {
            if (json_flag(&army, "is_navy") || json_flag(&army, "in_garrison")) continue;
            const std::string region = json_text(&army, "region");
            if (region.empty()) continue;
            const auto owner = region_owner.find(region);
            if (owner == region_owner.end() || owner->second != selected_index) continue;
            std::string general_console;
            std::string general_display;
            const int64_t general_pointer = json_integer(&army, "general", 0);
            if (characters != nullptr && characters->is_array()) {
                for (const savedit::JsonValue& character : characters->items) {
                    if (json_integer(&character, "pointer", -1) != general_pointer) continue;
                    general_console = json_text(&character, "console_name");
                    general_display = json_text(&character, "display_name");
                    break;
                }
            }
            int64_t soldiers = 0;
            const savedit::JsonValue* unit_details = army.find("unit_details");
            if (unit_details != nullptr && unit_details->is_array()) {
                for (const savedit::JsonValue& unit : unit_details->items) {
                    soldiers += json_integer(&unit, "count", 0);
                }
            }
            std::ostringstream row;
            row << "{\"army_index\":" << json_integer(&army, "index", -1)
                << ",\"faction\":" << savedit::json_escape(json_text(&faction, "faction_key"))
                << ",\"faction_index\":" << faction_index
                << ",\"general\":" << savedit::json_escape(general_console)
                << ",\"general_display\":" << savedit::json_escape(general_display)
                << ",\"soldiers\":" << soldiers
                << ",\"region\":" << savedit::json_escape(region)
                << ",\"sx\":" << json_integer(&army, "sx", 0)
                << ",\"sy\":" << json_integer(&army, "sy", 0) << "}";
            rows.push_back(row.str());
        }
    }
    const bool map_loaded = campaign->find("map_regions") != nullptr &&
                            json_flag(campaign->find("map_regions"), "loaded");
    std::cout << "{\"faction\":" << savedit::json_escape(selected_key)
              << ",\"faction_index\":" << selected_index
              << ",\"map_loaded\":" << (map_loaded ? "true" : "false")
              << ",\"count\":" << rows.size() << ",\"armies\":[";
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i) std::cout << ",";
        std::cout << rows[i];
    }
    std::cout << "]}\n";
    return 0;
}

// --factions / --settlements / --armies / --characters / --records / --scan:
// read-only views over the same v2 report the browser uses.  Every command is
// JSON except --scan, whose human summary mirrors m2sav's Problems wording.
int run_cli_read_view(const std::string& mode, const std::string& path, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    const std::string campaign_json = v2_campaign_report_json(save, header, dirs);
    const std::string report_text = combined_report_json_with_campaign(save, header, campaign_json, path);
    const savedit::JsonValue report = savedit::parse_json(report_text);
    const savedit::JsonValue* campaign = report.find("campaign");
    const savedit::JsonValue* factions = campaign != nullptr ? campaign->find("factions") : nullptr;
    if (campaign == nullptr || factions == nullptr || !factions->is_array() || !json_flag(campaign, "supported")) {
        std::cerr << "error: campaign is not supported for " << mode << "\n";
        return 2;
    }
    auto lower = [](std::string text) {
        for (char& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    struct FactionRow {
        const savedit::JsonValue* value = nullptr;
        int64_t index = -1;
        int64_t type = -1;
        std::string key;
    };
    std::vector<FactionRow> rows;
    for (const savedit::JsonValue& faction : factions->items) {
        FactionRow row;
        row.value = &faction;
        row.index = json_integer(&faction, "index", -1);
        row.type = json_integer(&faction, "type", row.index);
        row.key = json_text(&faction, "faction_key");
        if (row.key.empty()) row.key = json_text(&faction, "name");
        rows.push_back(row);
    }
    const FactionRow* selected = nullptr;
    if (!args.faction_filter.empty() && mode != "scan") {
        const std::string query = lower(args.faction_filter);
        for (const FactionRow& row : rows) {
            if (lower(row.key) == query || std::to_string(row.index) == query ||
                std::to_string(row.type) == query) {
                selected = &row;
                break;
            }
        }
        if (selected == nullptr) {
            std::cerr << "error: no faction matches " << args.faction_filter << "\n";
            return 2;
        }
    }
    auto faction_key = [&](int64_t index) {
        for (const FactionRow& row : rows) {
            if (row.index == index) return row.key;
        }
        return std::string();
    };
    auto display_of = [&](const savedit::JsonValue* array, int64_t pointer, const char* field) {
        if (array == nullptr || !array->is_array()) return std::string();
        for (const savedit::JsonValue& item : array->items) {
            if (json_integer(&item, "pointer", -1) == pointer) return json_text(&item, field);
        }
        return std::string();
    };
    auto soldiers_of = [&](const savedit::JsonValue& army) {
        int64_t total = 0;
        const savedit::JsonValue* units = army.find("unit_details");
        if (units != nullptr && units->is_array()) {
            for (const savedit::JsonValue& unit : units->items) total += json_integer(&unit, "count", 0);
        }
        return total;
    };
    if (mode == "scan") {
        const savedit::JsonValue* checks = campaign->find("checks");
        int errors = 0, warnings = 0, notes = 0;
        if (checks != nullptr && checks->is_array()) {
            for (const savedit::JsonValue& check : checks->items) {
                const std::string severity = json_text(&check, "severity");
                if (severity == "error") ++errors;
                else if (severity == "warning") ++warnings;
                else ++notes;
            }
        }
        auto section = [&](const char* title, const std::string& severity) {
            std::vector<const savedit::JsonValue*> found;
            if (checks != nullptr && checks->is_array()) {
                for (const savedit::JsonValue& check : checks->items) {
                    if (json_text(&check, "severity") == severity) found.push_back(&check);
                }
            }
            if (found.empty()) return;
            std::cout << title << " (" << found.size() << ")\n";
            for (const savedit::JsonValue* check : found) {
                std::cout << "  [" << json_text(check, "code") << "] " << json_text(check, "message") << "\n";
            }
            std::cout << "\n";
        };
        section("ERRORS", "error");
        section("WARNINGS", "warning");
        if (args.notes) section("NOTES", "note");
        std::cout << errors << " error(s), " << warnings << " warning(s), " << notes << " note(s)\n";
        return 0;
    }
    std::vector<std::string> items;
    if (mode == "factions") {
        for (const FactionRow& row : rows) {
            if (selected != nullptr && row.index != selected->index) continue;
            const savedit::JsonValue* value = row.value;
            std::string faction_name = json_text(value, "name");
            if (faction_name.empty()) faction_name = row.key;
            const savedit::JsonValue* characters = value->find("characters");
            const savedit::JsonValue* records = value->find("records");
            std::string leader;
            std::string heir;
            auto scan_flags = [&](const savedit::JsonValue* list) {
                if (list == nullptr || !list->is_array()) return;
                for (const savedit::JsonValue& item : list->items) {
                    if (json_flag(&item, "is_faction_leader")) leader = json_text(&item, "display_name");
                    if (json_flag(&item, "is_faction_heir")) heir = json_text(&item, "display_name");
                }
            };
            scan_flags(records);
            if (leader.empty() || heir.empty()) scan_flags(characters);
            const savedit::JsonValue* armies = value->find("armies");
            std::ostringstream out;
            out << "{\"index\":" << row.index << ",\"type\":" << row.type
                << ",\"faction_key\":" << savedit::json_escape(row.key)
                << ",\"name\":" << savedit::json_escape(faction_name)
                << ",\"culture\":" << savedit::json_escape(json_text(value, "culture"))
                << ",\"religion\":" << savedit::json_escape(json_text(value, "religion"))
                << ",\"leader\":" << savedit::json_escape(leader)
                << ",\"heir\":" << savedit::json_escape(heir)
                << ",\"settlements\":" << json_integer(value, "settlements", 0)
                << ",\"armies\":" << (armies != nullptr && armies->is_array() ? armies->items.size() : 0)
                << ",\"characters\":" << (characters != nullptr && characters->is_array() ? characters->items.size() : 0)
                << ",\"records\":" << (records != nullptr && records->is_array() ? records->items.size() : 0)
                << "}";
            items.push_back(out.str());
        }
    }
    else if (mode == "agents") {
        const savedit::JsonValue* agents = campaign->find("agents");
        if (agents != nullptr && agents->is_array()) {
            for (const savedit::JsonValue& agent : agents->items) {
                const int64_t faction = json_integer(&agent, "faction", -1);
                if (selected != nullptr && faction != selected->index) continue;
                std::ostringstream out;
                out << "{\"faction\":" << savedit::json_escape(faction_key(faction))
                    << ",\"faction_index\":" << faction
                    << ",\"character\":" << json_integer(&agent, "character", -1)
                    << ",\"kind\":" << savedit::json_escape(json_text(&agent, "kind"))
                    << ",\"name\":" << savedit::json_escape(json_text(&agent, "name"))
                    << ",\"sx\":" << json_integer(&agent, "sx", 0)
                    << ",\"sy\":" << json_integer(&agent, "sy", 0) << "}";
                items.push_back(out.str());
            }
        }
    }
    else if (mode == "settlements") {
        const savedit::JsonValue* settlements = campaign->find("settlements");
        if (settlements != nullptr && settlements->is_array()) {
            for (const savedit::JsonValue& settlement : settlements->items) {
                const int64_t owner = json_integer(&settlement, "owner_faction", -1);
                if (selected != nullptr && owner != selected->index) continue;
                std::ostringstream out;
                out << "{\"index\":" << json_integer(&settlement, "index", -1)
                    << ",\"name\":" << savedit::json_escape(json_text(&settlement, "name"))
                    << ",\"region\":" << savedit::json_escape(json_text(&settlement, "region"))
                    << ",\"level\":" << json_integer(&settlement, "level", 0)
                    << ",\"castle\":" << (json_flag(&settlement, "castle") ? "true" : "false")
                    << ",\"owner_faction\":" << owner
                    << ",\"owner\":" << savedit::json_escape(faction_key(owner))
                    << ",\"population\":" << json_integer(&settlement, "population", 0)
                    << ",\"buildings\":[";
                const savedit::JsonValue* buildings = settlement.find("buildings");
                if (buildings != nullptr && buildings->is_array()) {
                    for (size_t b = 0; b < buildings->items.size(); ++b) {
                        const savedit::JsonValue& building = buildings->items[b];
                        if (b) out << ",";
                        out << "{\"id\":" << json_integer(&building, "id", -1)
                            << ",\"name\":" << savedit::json_escape(json_text(&building, "name"))
                            << ",\"level\":" << json_integer(&building, "level", 0) << "}";
                    }
                }
                out << "]}";
                items.push_back(out.str());
            }
        }
    }
    else if (mode == "armies" || mode == "characters" || mode == "records") {
        for (const FactionRow& row : rows) {
            if (selected != nullptr && row.index != selected->index) continue;
            const savedit::JsonValue* value = row.value;
            if (mode == "records") {
                const savedit::JsonValue* records = value->find("records");
                if (records == nullptr || !records->is_array()) continue;
                for (const savedit::JsonValue& record : records->items) {
                    std::ostringstream out;
                    out << "{\"faction\":" << savedit::json_escape(row.key)
                        << ",\"faction_index\":" << row.index
                        << ",\"index\":" << json_integer(&record, "index", -1)
                        << ",\"name\":" << savedit::json_escape(json_text(&record, "name"))
                        << ",\"surname\":" << savedit::json_escape(json_text(&record, "surname"))
                        << ",\"console_name\":" << savedit::json_escape(json_text(&record, "console_name"))
                        << ",\"display_name\":" << savedit::json_escape(json_text(&record, "display_name"))
                        << ",\"age\":" << json_integer(&record, "age", -1)
                        << ",\"is_alive\":" << (json_flag(&record, "is_alive") ? "true" : "false")
                        << ",\"death_year\":" << json_integer(&record, "death_year", 0)
                        << ",\"on_map\":" << (json_flag(&record, "on_map") ? "true" : "false")
                        << ",\"character_index\":" << json_integer(&record, "character_index", -1)
                        << ",\"is_faction_leader\":" << (json_flag(&record, "is_faction_leader") ? "true" : "false")
                        << ",\"is_faction_heir\":" << (json_flag(&record, "is_faction_heir") ? "true" : "false") << "}";
                    items.push_back(out.str());
                }
                continue;
            }
            if (mode == "armies") {
                const savedit::JsonValue* armies = value->find("armies");
                const savedit::JsonValue* characters = value->find("characters");
                if (armies == nullptr || !armies->is_array()) continue;
                for (const savedit::JsonValue& army : armies->items) {
                    const int64_t general = json_integer(&army, "general", 0);
                    std::ostringstream out;
                    out << "{\"faction\":" << savedit::json_escape(row.key)
                        << ",\"faction_index\":" << row.index
                        << ",\"index\":" << json_integer(&army, "index", -1)
                        << ",\"general_pointer\":" << general
                        << ",\"general\":" << savedit::json_escape(display_of(characters, general, "console_name"))
                        << ",\"general_display\":" << savedit::json_escape(display_of(characters, general, "display_name"))
                        << ",\"soldiers\":" << soldiers_of(army)
                        << ",\"region\":" << savedit::json_escape(json_text(&army, "region"))
                        << ",\"sx\":" << json_integer(&army, "sx", 0)
                        << ",\"sy\":" << json_integer(&army, "sy", 0)
                        << ",\"is_navy\":" << (json_flag(&army, "is_navy") ? "true" : "false")
                        << ",\"in_garrison\":" << (json_flag(&army, "in_garrison") ? "true" : "false") << "}";
                    items.push_back(out.str());
                }
                continue;
            }
            const savedit::JsonValue* characters = value->find("characters");
            if (characters == nullptr || !characters->is_array()) continue;
            for (const savedit::JsonValue& character : characters->items) {
                std::ostringstream out;
                out << "{\"faction\":" << savedit::json_escape(row.key)
                    << ",\"faction_index\":" << row.index
                    << ",\"index\":" << json_integer(&character, "index", -1)
                    << ",\"name\":" << savedit::json_escape(json_text(&character, "name"))
                    << ",\"surname\":" << savedit::json_escape(json_text(&character, "surname"))
                    << ",\"console_name\":" << savedit::json_escape(json_text(&character, "console_name"))
                    << ",\"display_name\":" << savedit::json_escape(json_text(&character, "display_name"))
                    << ",\"kind\":" << savedit::json_escape(json_text(&character, "kind"))
                    << ",\"age\":" << json_integer(&character, "age", -1)
                    << ",\"is_alive\":" << (json_flag(&character, "is_alive") ? "true" : "false")
                    << ",\"death_year\":" << json_integer(&character, "death_year", 0)
                    << ",\"region\":" << savedit::json_escape(json_text(&character, "region"))
                    << ",\"sx\":" << json_integer(&character, "sx", 0)
                    << ",\"sy\":" << json_integer(&character, "sy", 0)
                    << ",\"army_index\":" << json_integer(&character, "army_index", -1)
                    << ",\"is_faction_leader\":" << (json_flag(&character, "is_faction_leader") ? "true" : "false")
                    << ",\"is_faction_heir\":" << (json_flag(&character, "is_faction_heir") ? "true" : "false") << "}";
                items.push_back(out.str());
            }
        }
    }
    // Replace the placeholder count with the actual number of items.
    std::string output = "{\"mode\":" + savedit::json_escape(mode);
    if (selected != nullptr) {
        output += ",\"faction\":" + savedit::json_escape(selected->key) +
                  ",\"faction_index\":" + std::to_string(selected->index);
    }
    output += ",\"count\":" + std::to_string(items.size()) + ",\"items\":[";
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) output += ",";
        output += items[i];
    }
    output += "]}\n";
    std::cout << output;
    return 0;
}

// --script <save> [--out <file>]: cached campaign script read-only summary and
// optional decoded text output.  Compression/script-swap is not implemented.
int run_cli_script(const std::string& path, const CliEditArgs& args) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::CachedScript script = savedit::read_cached_script(save);
    if (!script.found) {
        std::cerr << "error: cached campaign script not available: " << script.error << "\n";
        return 2;
    }
    std::cout << "script        " << script.source_path << "\n";
    std::cout << "size          " << script.text_size << " bytes, " << script.line_count
              << " lines (LZO1X, " << script.stored_size << " bytes in the save at 0x"
              << std::hex << script.text_offset << std::dec << ")\n";
    std::cout << "chunk         0x" << std::hex << script.chunk_offset << std::dec
              << ", state " << script.state_size << " bytes\n";
    if (!args.out_path.empty()) {
        std::vector<uint8_t> text(script.text.begin(), script.text.end());
        write_file_atomic(args.out_path, text);
        std::cout << "wrote " << args.out_path << ": " << text.size() << " bytes\n";
    }
    if (!args.script_reencode_path.empty()) {
        const std::vector<uint8_t> text(script.text.begin(), script.text.end());
        std::vector<uint8_t> compressed;
        std::string error;
        if (!savedit::lzo1x_compress_literal(text, compressed, error)) {
            std::cerr << "error: script re-encode failed: " << error << "\n";
            return 2;
        }
        // Round-trip check before writing: decode the compressed stream and
        // require the exact original text back.
        std::vector<uint8_t> check;
        if (!savedit::lzo1x_decompress(compressed, text.size(), check, error) || check != text) {
            std::cerr << "error: script re-encode round-trip failed: " << error << "\n";
            return 2;
        }
        write_file_atomic(args.script_reencode_path, compressed);
        std::cout << "re-encoded " << args.script_reencode_path << ": " << compressed.size()
                  << " bytes (literal-only LZO1X, round-trip verified)\n";
    }
    if (!args.script_lines.empty() || !args.script_grep.empty()) {
        std::vector<std::string> lines;
        std::string line;
        for (const char c : script.text) {
            if (c == '\n') {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                lines.push_back(line);
                line.clear();
            }
            else {
                line.push_back(c);
            }
        }
        if (!line.empty()) {
            if (line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
        size_t first = 1;
        size_t last = lines.size();
        if (!args.script_lines.empty()) {
            const size_t dash = args.script_lines.find('-');
            const std::string first_text = args.script_lines.substr(0, dash);
            const std::string last_text = dash == std::string::npos ? first_text
                                                                   : args.script_lines.substr(dash + 1);
            char* end = nullptr;
            const long parsed_first = std::strtol(first_text.c_str(), &end, 10);
            if (end == first_text.c_str() || parsed_first < 1) {
                std::cerr << "error: --script-lines needs A or A-B (1-based)\n";
                return 2;
            }
            first = size_t(parsed_first);
            if (dash != std::string::npos) {
                char* last_end = nullptr;
                const long parsed_last = std::strtol(last_text.c_str(), &last_end, 10);
                if (last_end == last_text.c_str() || parsed_last < long(first)) {
                    std::cerr << "error: --script-lines range is invalid\n";
                    return 2;
                }
                last = size_t(parsed_last);
            }
        }
        const std::string needle = args.script_grep;
        for (size_t i = first; i <= last && i <= lines.size(); ++i) {
            if (!needle.empty() && lines[i - 1].find(needle) == std::string::npos) continue;
            std::cout << (i) << ": " << lines[i - 1] << "\n";
        }
    }
    return 0;
}

// --apply-json: headless equivalent of POST /api/apply-json. The --edits file
// may be either the full request wrapper or a bare edit-schema object.
int run_cli_apply_json(const std::string& path, const CliEditArgs& args) {
    if (args.out_path.empty()) {
        std::cerr << "error: --apply-json needs --out <file>\n";
        return 2;
    }
    if (args.edits_path.empty()) {
        std::cerr << "error: --apply-json needs --edits <file.json>\n";
        return 2;
    }
    const std::vector<uint8_t> save = read_file(path);
    const std::string edits_text = read_text_file(args.edits_path);
    const savedit::JsonValue edits_json = savedit::parse_json(edits_text);
    V2EditRequest request;
    std::string error;
    if (!parse_edit_request(edits_json, false, request, error)) throw std::runtime_error(error);
    // Explicit CLI flags win over the edit file's data_dir(s); otherwise detect
    // from the save path, matching the report path.
    savedit::DataOptions explicit_data;
    if (!args.data_dir.empty() || !args.data_dirs.empty()) {
        explicit_data = cli_data_options(args);
    }
    else {
        explicit_data.data_dir = request.data_dir;
        explicit_data.data_dirs = request.data_dirs;
    }
    const DataDirContext dirs = resolve_data_dirs(explicit_data, path);
    print_data_dir_context(dirs, path);
    request.data_dir = dirs.options.data_dir;
    request.data_dirs = dirs.options.data_dirs;
    std::vector<uint8_t> edited;
    if (!apply_v2_edit_request(save, request, edits_text, edited, error)) throw std::runtime_error(error);
    write_file_atomic(args.out_path, edited);
    const savedit::SaveHeader written_header = savedit::parse_save(edited);
#ifdef SAVEDIT_HAS_WORLD_REX
    if (written_header.engine == savedit::EngineVariant::REX) {
        // Verify a REX edit by re-walking the edited payload with the REX
        // parser; the v1 M2EX campaign parser does not read REX worlds.
        const savedit::RexWorldState written = savedit::read_rex_world(edited, written_header);
        std::cout << "wrote " << args.out_path << ": " << edited.size() << " bytes";
        if (!written.supported) {
            std::cout << ", REX parse UNSUPPORTED: " << written.unsupported_reason << "\n";
            return 1;
        }
        std::cout << ", REX parse supported (" << written.marker_checks << " markers checked, "
                  << written.factions.size() << " factions)\n";
        return 0;
    }
#endif
    const savedit::CampaignState written = savedit::read_campaign(edited, written_header);
    std::cout << "wrote " << args.out_path << ": " << edited.size() << " bytes";
    if (written.supported) {
        std::cout << ", checksum " << (written.checksum_verified ? "VERIFIED" : "MISMATCH");
    }
    std::cout << "\n";
    return written.supported ? (written.checksum_verified ? 0 : 1) : 0;
}

// --convert-v2 / --convert-v3: rewrite the save container through
// save_format's apply_edits path (metadata insertion/removal, marker rebase and
// M2EX checksum refresh), then write atomically. V2 -> V3 embeds office metadata
// from the data files when available; otherwise it warns and writes an empty
// metadata block.
int run_cli_convert(const std::string& path, const std::string& mode, const CliEditArgs& args) {
    if (args.out_path.empty()) {
        std::cerr << "error: --" << mode << " needs --out <file>\n";
        return 2;
    }
    const uint16_t target_magic = mode == "convert-v3" ? savedit::MAGIC_V3 : savedit::MAGIC_V2;
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    const DataDirContext dirs = resolve_data_dirs(cli_data_options(args), path);
    print_data_dir_context(dirs, path);
    const SaveConversion conversion = convert_save(save, header, target_magic, dirs);
    for (const std::string& warning : conversion.warnings) {
        std::cerr << "warning: " << warning << "\n";
    }
    write_file_atomic(args.out_path, conversion.data);
    std::cout << "converted " << path << ": " << save.size() << " bytes ("
              << (conversion.source_magic == savedit::MAGIC_V3
                      ? "v3"
                      : conversion.source_magic == savedit::MAGIC_V2 ? "v2" : "legacy")
              << ") -> " << args.out_path << ": " << conversion.data.size() << " bytes ("
              << (target_magic == savedit::MAGIC_V3 ? "v3" : "v2") << ")";
    if (conversion.metadata_bytes != 0) std::cout << ", metadata " << conversion.metadata_bytes << " bytes";
    if (conversion.markers_rebased != 0) std::cout << ", " << conversion.markers_rebased << " markers rebased";
    std::cout << "\n";
    return 0;
}

int run_cli(const std::string& mode, const std::string& path) {
    const std::vector<uint8_t> save = read_file(path);
    const savedit::SaveHeader header = savedit::parse_save(save);
    if (mode == "versions") {
        // Read-only class-version table, as stored in the save wrapper. Order
        // matches the file; this is the same table m2sav reports under
        // `versions` (before any newer-class refusal).
        for (const auto& entry : header.versions) {
            std::cout << std::setw(4) << entry.second << "  " << entry.first << "\n";
        }
        return 0;
    }
    const savedit::CampaignState campaign = savedit::read_campaign(save, header);
    if (mode == "inspect") {
#ifdef SAVEDIT_HAS_WORLD_REX
        if (header.engine == savedit::EngineVariant::REX) {
            // The v1 M2EX campaign reader cannot decode the REX payload; use the
            // REX world parser when it is linked so --inspect is useful for both
            // engines. Fall back to the M2EX-only report if the walk refuses.
            try {
                const savedit::RexWorldState rex = savedit::read_rex_world(save, header);
                if (rex.supported) {
                    std::cout << combined_report_json_with_campaign(
                                     save, header, savedit::rex_report_json(rex, true), path)
                              << "\n";
                    return 0;
                }
            }
            catch (const std::exception&) {
                // fall through to the existing M2EX-only report
            }
        }
#endif
        std::cout << combined_report_json(save, header, campaign, true, path) << "\n";
        return 0;
    }
    if (mode == "layout") {
        std::cout << savedit::campaign_json(campaign, true) << "\n";
        return campaign.supported ? 0 : 1;
    }
    // verify
    std::cout << "file            : " << path << "\n";
    std::cout << "size            : " << save.size() << " bytes\n";
    std::cout << "engine          : "
              << (header.engine == savedit::EngineVariant::M2EX ? "m2ex"
                      : header.engine == savedit::EngineVariant::REX ? "rex"
                                                                     : "unknown")
              << "\n";
    std::cout << "magic           : 0x" << std::hex << header.magic << std::dec << " (world version "
              << header.world_version << ")\n";
    {
        const savedit::EditionInfo edition = savedit::detect_edition(header);
        std::cout << "edition         : " << edition.label;
        if (!edition.known && !edition.nearest_label.empty()) {
            std::cout << " (nearest " << edition.nearest_label << ": ";
            for (size_t i = 0; i < edition.differences.size(); ++i) {
                if (i) std::cout << ", ";
                std::cout << edition.differences[i];
            }
            std::cout << ")";
        }
        std::cout << "\n";
    }
    std::cout << "marker style    : "
              << (header.marker_style == savedit::MarkerStyle::RANGED ? "ranged (M2)"
                      : header.marker_style == savedit::MarkerStyle::LEGACY ? "legacy (RTW)"
                                                                            : "unknown")
              << "\n";
    std::cout << "world           : [" << header.world_start << ", " << header.world_end << ") of " << save.size()
              << " bytes\n";
    std::cout << "campaign parse  : " << (campaign.supported ? "supported" : "UNSUPPORTED");
    if (!campaign.supported && !campaign.unsupported_reason.empty()) {
        std::cout << " (" << campaign.unsupported_reason << ")";
    }
    std::cout << "\n";
    if (campaign.supported) {
        if (campaign.prefs_known) {
            std::cout << "load flags      : validated_savegame=" << (campaign.validated_savegame ? 1 : 0)
                      << ", validated_data=" << (campaign.validated_data ? 1 : 0)
                      << ", validate_data=" << (campaign.validate_data ? 1 : 0)
                      << ", allow_validation_failures=" << (campaign.allow_validation_failures ? 1 : 0)
                      << ", save_prefs=" << (campaign.save_prefs ? 1 : 0) << "\n";
            std::cout << "load check      : data hashing "
                      << (campaign.validate_data ? "required (not evaluated in Phase 1)" : "disabled") << "\n";
        }
        std::cout << "markers checked : " << campaign.markers.size() << " (walked), "
                  << campaign.marker_scan_count << " (whole-payload scan)\n";
        std::cout << "turn number     : " << campaign.turn_number << " (offset " << campaign.turn_number_offset
                  << ")\n";
        std::cout << "date            : year " << campaign.year << ", season " << campaign.season << " (year offset "
                  << campaign.year_offset << ", season offset " << campaign.season_offset << ")\n";
        std::cout << "factions        : " << campaign.factions.size() << "\n";
        std::cout << "settlements     : " << campaign.settlements.size() << "\n";
        std::cout << "world checksum  : stored " << campaign.checksum.stored << ", computed "
                  << campaign.checksum_computed << " -> " << (campaign.checksum_verified ? "VERIFIED" : "MISMATCH")
                  << "\n";
        for (const auto& faction : campaign.factions) {
            std::cout << "  faction[" << faction.index << "] type " << faction.type << " " << faction.name
                      << " gold=" << faction.treasury << " status=" << faction.status
                      << " chars=" << faction.characters.size() << " armies=" << faction.armies.size() << "\n";
        }
        size_t resolved = 0;
        for (const auto& settlement : campaign.settlements) {
            if (settlement.body_resolved) ++resolved;
            std::cout << "  settlement[" << settlement.index << "] " << settlement.name << " ("
                      << settlement.label << ") level=" << settlement.level
                      << " castle=" << (settlement.castle ? "yes" : "no") << " owner=faction "
                      << settlement.owner_faction_index << " prev=" << settlement.previous_owner_type << "\n";
        }
        std::cout << "settlements resolved: " << resolved << "/" << campaign.settlements.size() << "\n";
        for (const auto& faction : campaign.factions) {
            std::cout << "  faction " << faction.index << " type " << faction.type << " settlements="
                      << faction.settlement_count << " capital_ptr=" << faction.capital_pointer << "\n";
        }
    }
#ifdef SAVEDIT_HAS_WORLD_REX
    // REX validation: the v1 campaign parser above only understands M2EX worlds,
    // so a REX save always reports "UNSUPPORTED" there. REX is a supported
    // engine for reading/editing now, so append its own validation lines
    // (keeping every M2EX line byte-identical) and make the exit code reflect
    // the REX result: 0 iff the REX world parsed and every marker validated.
    if (!campaign.supported && header.engine == savedit::EngineVariant::REX) {
        const savedit::RexWorldState rex = savedit::read_rex_world(save, header);
        if (rex.supported) {
            std::cout << "rex parse       : supported (" << rex.factions.size() << " factions, "
                      << rex.settlements.size() << " settlements)\n";
            std::cout << "rex markers     : " << rex.marker_checks << " checked, " << rex.marker_failures
                      << " failures\n";
        }
        else {
            std::cout << "rex parse       : UNSUPPORTED (" << rex.unsupported_reason << ")\n";
        }
        return (rex.supported && rex.marker_failures == 0) ? 0 : 1;
    }
#endif
    return (campaign.supported && campaign.checksum_verified) ? 0 : 1;
}

void handle_client(socket_t client) {
    std::string request;
    char buffer[8192];
    size_t header_end = std::string::npos;
    while (header_end == std::string::npos) {
#ifdef _WIN32
        const int received = recv(client, buffer, sizeof(buffer), 0);
#else
        const ssize_t received = recv(client, buffer, sizeof(buffer), 0);
#endif
        if (received <= 0) { CLOSE_SOCKET(client); return; }
        request.append(buffer, size_t(received));
        header_end = request.find("\r\n\r\n");
        if (request.size() > 1024 * 1024) { CLOSE_SOCKET(client); return; }
    }
    const std::string headers = request.substr(0, header_end);
    const size_t body_start = header_end + 4;
    const size_t first_space = headers.find(' ');
    const std::string method = first_space == std::string::npos ? std::string() : headers.substr(0, first_space);
    std::string path;
    if (first_space != std::string::npos) {
        const size_t second_space = headers.find(' ', first_space + 1);
        const size_t length = second_space == std::string::npos ? std::string::npos : second_space - (first_space + 1);
        path = headers.substr(first_space + 1, length);
    }
    const bool v2_endpoint = path == "/api/report" || path == "/api/apply-json" || path == "/api/convert" ||
                             path == "/api/detect-data";
    size_t content_length = 0;
    const std::string length_text = header_value(headers, "content-length");
    if (!length_text.empty()) {
        try { content_length = size_t(std::stoull(length_text)); } catch (...) { content_length = 0; }
    }
    if (content_length > kMaxBody) {
        if (v2_endpoint) respond_json_error(client, 400, "request body is too large");
        else respond(client, 400, "text/plain", "body too large");
        CLOSE_SOCKET(client);
        return;
    }
    // curl sends "Expect: 100-continue" for larger POST bodies and waits for
    // the interim response before it starts transmitting; answer it up front so
    // base64 save uploads from the command line do not stall.
    if (content_length > 0) {
        std::string expect = header_value(headers, "expect");
        for (char& c : expect) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (expect == "100-continue") send_all(client, "HTTP/1.1 100 Continue\r\n\r\n", 25);
    }
    while (request.size() < body_start + content_length) {
#ifdef _WIN32
        const int received = recv(client, buffer, sizeof(buffer), 0);
#else
        const ssize_t received = recv(client, buffer, sizeof(buffer), 0);
#endif
        if (received <= 0) break;
        request.append(buffer, size_t(received));
    }
    const std::string body = request.substr(body_start, std::min(content_length, request.size() - body_start));

    if (method == "GET" && path == "/") {
        respond(client, 200, "text/html; charset=utf-8", savedit::web_ui_html());
    }
    else if (method == "GET" && path == "/api/version") {
        const std::string body = std::string("{\"name\":\"REX/M2EX Save Editor\",\"version\":") +
                                 savedit::json_escape(savedit::editor_version()) + "}";
        respond(client, 200, "application/json", body);
    }
    else if (method == "GET" && path == "/api/update/check") {
        const savedit::UpdateCheck info = savedit::check_for_update();
        respond(client, 200, "application/json", savedit::update_check_json(info));
    }
    else if (method == "GET" && path == "/api/update/startup") {
        std::string body = std::string("{\"ran\":") + (g_startup_update_ran ? "true" : "false") +
                           ",\"mode\":" + savedit::json_escape(g_startup_update_mode) +
                           ",\"check\":";
        if (g_startup_update_ran) body += savedit::update_check_json(g_startup_update_check);
        else body += "null";
        body += "}";
        respond(client, 200, "application/json", body);
    }
    else if (method == "GET" && path == "/api/settings") {
        const EditorRoots roots = load_editor_roots();
        const std::string body = std::string("{\"auto_update\":") + savedit::json_escape(roots.auto_update) + "}";
        respond(client, 200, "application/json", body);
    }
    else if (method == "POST" && path == "/api/settings") {
        try {
            const savedit::JsonValue request = savedit::parse_json(body);
            const savedit::JsonValue* mode = request.is_object() ? request.find("auto_update") : nullptr;
            if (!mode || !mode->is_string()) {
                respond_json_error(client, 400, "expected {\"auto_update\":\"off\"|\"check\"}");
            }
            else {
                const std::string normalized = normalize_update_mode(mode->text);
                if (normalized.empty()) {
                    respond_json_error(client, 400, "auto_update must be off or check");
                }
                else {
                    std::string error;
                    if (!save_auto_update_mode(normalized, error)) {
                        respond_json_error(client, 400, error);
                    }
                    else {
                        const std::string reply = std::string("{\"ok\":true,\"auto_update\":") +
                                                  savedit::json_escape(normalized) + "}";
                        respond(client, 200, "application/json", reply);
                    }
                }
            }
        }
        catch (const std::exception& error) {
            respond_json_error(client, 400, error.what());
        }
    }
    else if (method == "POST" && path == "/api/update/apply") {
        const savedit::UpdateApply applied = savedit::apply_update();
        respond(client, 200, "application/json", savedit::update_apply_json(applied));
    }
    else if (method == "POST" && v2_endpoint) {
        handle_v2_api(client, path, body);
    }
    else if (method == "POST" && (path == "/api/inspect" || path == "/api/apply")) {
        try {
            std::vector<uint8_t> save(body.begin(), body.end());
            savedit::SaveHeader parsed = savedit::parse_save(save);
            if (path == "/api/inspect") {
                const savedit::CampaignState campaign = savedit::read_campaign(save, parsed);
                respond(client, 200, "application/json", combined_report_json(save, parsed, campaign, false));
            }
            else {
                savedit::EditOptions edits;
                const std::string year_text = header_value(headers, "x-year");
                const std::string season_text = header_value(headers, "x-season");
                const std::string target_text = header_value(headers, "x-target");
                float year = 0.0f;
                int season = 0;
                if (!year_text.empty() && parse_float(year_text, year)) edits.year = year;
                if (!season_text.empty() && parse_int(season_text, season)) edits.season = uint8_t(season);
                if (target_text == "v2") edits.target_magic = savedit::MAGIC_V2;
                if (target_text == "v3") edits.target_magic = savedit::MAGIC_V3;

                std::vector<uint8_t> edited = save;
                const savedit::CampaignState campaign = savedit::read_campaign(save, parsed);
                savedit::CampaignEdit campaign_edit;
                bool wants_campaign_edit = false;
                const std::string treasury_text = header_value(headers, "x-treasury");
                if (!treasury_text.empty()) {
                    if (!parse_pair_list(treasury_text, campaign_edit.faction_treasury)) {
                        respond(client, 400, "text/plain", "bad X-Treasury");
                        CLOSE_SOCKET(client);
                        return;
                    }
                    wants_campaign_edit = true;
                }
                const std::string status_text = header_value(headers, "x-faction-status");
                if (!status_text.empty()) {
                    if (!parse_pair_list(status_text, campaign_edit.faction_status)) {
                        respond(client, 400, "text/plain", "bad X-Faction-Status");
                        CLOSE_SOCKET(client);
                        return;
                    }
                    wants_campaign_edit = true;
                }
                const std::string owner_text = header_value(headers, "x-settlement-owner");
                if (!owner_text.empty()) {
                    if (!parse_pair_list(owner_text, campaign_edit.settlement_owner)) {
                        respond(client, 400, "text/plain", "bad X-Settlement-Owner");
                        CLOSE_SOCKET(client);
                        return;
                    }
                    wants_campaign_edit = true;
                }
                const std::string turn_text = header_value(headers, "x-turn");
                int turn = 0;
                if (!turn_text.empty() && parse_int(turn_text, turn)) {
                    campaign_edit.set_turn = true;
                    campaign_edit.turn = uint32_t(turn);
                    wants_campaign_edit = true;
                }
                const std::string world_year_text = header_value(headers, "x-world-year");
                float world_year = 0.0f;
                if (!world_year_text.empty() && parse_float(world_year_text, world_year)) {
                    campaign_edit.set_year = true;
                    campaign_edit.year_value = world_year;
                    wants_campaign_edit = true;
                }
                const std::string char_age_text = header_value(headers, "x-character-age");
                if (!char_age_text.empty()) {
                    if (!parse_character_age_list(char_age_text, campaign_edit.character_edits)) {
                        respond(client, 400, "text/plain", "bad X-Character-Age");
                        CLOSE_SOCKET(client);
                        return;
                    }
                    wants_campaign_edit = true;
                }
                const std::string char_pos_text = header_value(headers, "x-character-pos");
                if (!char_pos_text.empty()) {
                    if (!parse_character_pos_list(char_pos_text, campaign_edit.character_edits)) {
                        respond(client, 400, "text/plain", "bad X-Character-Pos");
                        CLOSE_SOCKET(client);
                        return;
                    }
                    wants_campaign_edit = true;
                }
                const std::string world_season_text = header_value(headers, "x-world-season");
                int world_season = 0;
                if (!world_season_text.empty() && parse_int(world_season_text, world_season)) {
                    campaign_edit.set_season = true;
                    campaign_edit.season_value = world_season;
                    wants_campaign_edit = true;
                }
                if (wants_campaign_edit) {
                    edited = savedit::apply_campaign_edits(save, campaign, campaign_edit);
                }
                if (edits.year || edits.season || edits.target_magic) {
                    const savedit::SaveHeader refreshed = savedit::parse_save(edited);
                    edited = savedit::apply_edits(edited, refreshed, edits);
                }
                respond(client, 200, "application/octet-stream", std::string(edited.begin(), edited.end()),
                        "Content-Disposition: attachment; filename=\"" + http_date_filename() + "\"\r\n");
            }
        }
        catch (const std::exception& e) {
            respond(client, 400, "text/plain", e.what());
        }
    }
    else {
        respond(client, 400, "text/plain", "not found");
    }
    CLOSE_SOCKET(client);
}

}  // namespace

int main(int argc, char** argv) {
    int port = kDefaultPort;
    bool no_browser = false;
    std::string cli_mode;
    std::string cli_file;
    std::string cli_query;
    CliEditArgs cli_edit;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (arg == "--no-browser") no_browser = true;
        else if (arg == "--version") cli_mode = "version";
        else if (arg == "--check-updates") cli_mode = "check-updates";
        else if (arg == "--update") cli_mode = "update";
        else if (arg == "--auto-update") {
            cli_edit.auto_update_set = true;
            cli_edit.auto_update_mode = "check";
            if (i + 1 < argc) {
                const std::string next = argv[i + 1];
                if (next == "check" || next == "off") {
                    cli_edit.auto_update_mode = next;
                    ++i;
                }
            }
        }
        else if (arg.rfind("--auto-update=", 0) == 0) {
            cli_edit.auto_update_set = true;
            cli_edit.auto_update_mode = arg.substr(std::string("--auto-update=").size());
        }
        else if (arg == "--no-auto-update") {
            cli_edit.auto_update_set = true;
            cli_edit.auto_update_mode = "off";
        }
        else if (arg == "--set-auto-update" && i + 1 < argc) {
            cli_mode = "set-auto-update";
            cli_query = argv[++i];
        }
        else if (arg == "--update-target" && i + 1 < argc) cli_edit.update_target = argv[++i];
        else if (arg == "--character" && i + 2 < argc) {
            cli_mode = "character";
            cli_file = argv[++i];
            cli_query = argv[++i];
        }
        else if (arg == "--check-antitraits" && i + 1 < argc) {
            cli_mode = "check-antitraits";
            cli_file = argv[++i];
        }
        else if (arg == "--foreign-armies" && i + 2 < argc) {
            cli_mode = "foreign-armies";
            cli_file = argv[++i];
            cli_query = argv[++i];
        }
        else if ((arg == "--tree" || arg == "--links" || arg == "--roundtrip") && i + 1 < argc) {
            cli_mode = arg.substr(2);
            cli_file = argv[++i];
        }
        else if (arg == "--decode" && i + 2 < argc) {
            cli_mode = "decode";
            cli_file = argv[++i];
            cli_edit.low_target = argv[++i];
        }
        else if (arg == "--hex" && i + 2 < argc) {
            cli_mode = "hex";
            cli_file = argv[++i];
            cli_query = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') cli_edit.hex_length = argv[++i];
        }
        else if ((arg == "--inspect" || arg == "--verify" || arg == "--layout" || arg == "--versions" || arg == "--edit" ||
                  arg == "--report-v2" || arg == "--apply-json" || arg == "--convert-v2" ||
                  arg == "--convert-v3" || arg == "--factions" || arg == "--settlements" ||
                  arg == "--armies" || arg == "--characters" || arg == "--records" ||
                  arg == "--agents" || arg == "--scan" || arg == "--script" ||
                  arg == "--info" || arg == "--data-hash" || arg == "--diplomacy" ||
                  arg == "--messages") &&
                 i + 1 < argc) {
            cli_mode = arg.substr(2);
            cli_file = argv[++i];
        }
        else if (arg == "--out" && i + 1 < argc) cli_edit.out_path = argv[++i];
        else if (arg == "--treasury" && i + 1 < argc) cli_edit.treasury = argv[++i];
        else if (arg == "--status" && i + 1 < argc) cli_edit.status = argv[++i];
        else if (arg == "--owner" && i + 1 < argc) cli_edit.owner = argv[++i];
        else if (arg == "--turn" && i + 1 < argc) cli_edit.turn = argv[++i];
        else if (arg == "--world-year" && i + 1 < argc) cli_edit.world_year = argv[++i];
        else if (arg == "--world-season" && i + 1 < argc) cli_edit.world_season = argv[++i];
        else if (arg == "--target" && i + 1 < argc) cli_edit.target = argv[++i];
        else if (arg == "--char-age" && i + 1 < argc) cli_edit.char_age = argv[++i];
        else if (arg == "--char-pos" && i + 1 < argc) cli_edit.char_pos = argv[++i];
        else if (arg == "--edits" && i + 1 < argc) cli_edit.edits_path = argv[++i];
        else if (arg == "--data-dir" && i + 1 < argc) cli_edit.data_dir = argv[++i];
        else if (arg == "--data-dirs" && i + 1 < argc) cli_edit.data_dirs = argv[++i];
        else if (arg == "--unit-checksum" && i + 1 < argc) cli_edit.unit_checksum = argv[++i];
        else if (arg == "--unit-checksum-source" && i + 1 < argc) cli_edit.unit_checksum_source = argv[++i];
        else if (arg == "--faction" && i + 1 < argc) cli_edit.faction_filter = argv[++i];
        else if (arg == "--notes") cli_edit.notes = true;
        else if (arg == "--script-lines" && i + 1 < argc) cli_edit.script_lines = argv[++i];
        else if (arg == "--script-grep" && i + 1 < argc) cli_edit.script_grep = argv[++i];
        else if (arg == "--script-reencode" && i + 1 < argc) cli_edit.script_reencode_path = argv[++i];
        else if (arg == "--depth" && i + 1 < argc) cli_edit.low_depth = std::strtol(argv[++i], nullptr, 10);
        else if (arg == "--at" && i + 1 < argc) cli_edit.low_at = argv[++i];
        else if (arg == "--all") cli_edit.low_all = true;
        else if (arg == "--family") cli_edit.low_family = true;
        else if (arg == "--class" && i + 1 < argc) cli_edit.low_class = argv[++i];
        else if (arg == "--tsv") cli_edit.dip_tsv = cli_edit.msg_tsv = true;
        else if (arg == "--json") cli_edit.dip_json = cli_edit.msg_json = cli_edit.update_json = true;
        else if (arg == "--text") cli_edit.msg_text = true;
        else if (arg == "--missions") cli_edit.msg_missions = true;
        else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: save_editor_gui [--port 8765] [--no-browser]\n"
                         "       save_editor_gui --version              print the editor version\n"
                         "       save_editor_gui --auto-update [check|off] [--no-auto-update]\n"
                         "                                              check GitHub Releases on this startup and notify\n"
                         "       save_editor_gui --set-auto-update <off|check>\n"
                         "                                              persist the startup update check preference\n"
                         "       save_editor_gui --check-updates [--json]\n"
                         "                                              check GitHub Releases for a newer version\n"
                         "       save_editor_gui --update [--json] [--update-target <path>]\n"
                         "                                              download, SHA-256 verify and install/update\n"
                         "       save_editor_gui --inspect <save.sav>   print full save + campaign report (JSON)\n"
                         "       save_editor_gui --layout <save.sav>    print parsed campaign layout (JSON)\n"
                         "       save_editor_gui --verify <save.sav>    human-readable parse/checksum verification\n"
                         "       save_editor_gui --versions <save.sav>  print the save's class-version table\n"
                         "       save_editor_gui --report-v2 <save.sav> [--data-dir <dir>]\n"
                         "                                              print the v2 JSON report (same as /api/report)\n"
                         "       save_editor_gui --character <save.sav> <name> [--data-dir <dir>]\n"
                         "                                              JSON lookup by console or in-game name (exact/substring/word)\n"
                         "       save_editor_gui --check-antitraits <traits-file|mod-folder>\n"
                         "                                              definition-only AntiTrait fault report\n"
                         "       save_editor_gui --foreign-armies <save.sav> <faction> [--data-dir <dir>]\n"
                         "                                              foreign armies in a faction's regions (JSON)\n"
                         "       save_editor_gui --factions <save.sav> [--data-dir <dir>]\n"
                         "       save_editor_gui --settlements|--armies|--characters|--records|--agents <save.sav>\n"
                         "                       [--faction <key|index>] [--data-dir <dir>]  filtered JSON read views\n"
                         "       save_editor_gui --scan <save.sav> [--notes] [--data-dir <dir>]\n"
                         "                                              diagnostics summary (errors/warnings/notes)\n"
                         "       save_editor_gui --tree <save.sav> [--depth N] [--at OFFSET|PATH] [--all]\n"
                         "       save_editor_gui --decode <save.sav> <OFFSET|PATH> [--class C]\n"
                         "       save_editor_gui --links <save.sav> [--family]\n"
                         "       save_editor_gui --roundtrip <save.sav> [--at OFFSET|PATH]\n"
                         "                                              P2-12 low-level inspection / identity probes\n"
                         "       save_editor_gui --hex <save.sav> <offset> [length]\n"
                         "                                              raw byte dump (offset 0x.. or decimal)\n"
                         "       save_editor_gui --data-hash <save.sav> [--data-dir <dir>]\n"
                         "                       [--unit-checksum <hex|dec> [--unit-checksum-source <text>]]\n"
                         "                                              P2-07 data-hash report: 14 hashed files, stored checksum, match\n"
                         "       save_editor_gui --diplomacy <save.sav> [--tsv|--json] [--data-dir <dir>]\n"
                         "       save_editor_gui --messages <save.sav> [--tsv|--json|--text|--missions] [--data-dir <dir>]\n"
                         "                                              P2-09/P2-10 diplomacy and event-log views\n"
                         "       save_editor_gui --info <save.sav> [--data-dir <dir>]\n"
                         "                                              compact JSON overview (counts/checks/data flags)\n"
                         "       save_editor_gui --script <save.sav> [--out <script.txt>]\n"
                         "                       [--script-lines A-B] [--script-grep text]\n"
                         "                       [--script-reencode <file>]  LZO1X literal-only re-encode\n"
                         "                                              cached campaign script summary/text (LZO1X decode)\n"
                         "       save_editor_gui --edit <save.sav> --out <out.sav> [--treasury 0=1000] [--status 0=1]\n"
                         "                       [--owner <settlement>=<faction>] [--turn N] [--world-year Y]\n"
                         "                       [--world-season S] [--target v2|v3]\n"
                         "                       [--char-age <faction>:<character>=<age>[;...]]\n"
                         "                       [--char-pos <faction>:<character>=<sx>,<sy>[;...]]\n"
                         "       save_editor_gui --apply-json <save.sav> --edits <edits.json> --out <out.sav>\n"
                         "                       [--data-dir <dir>] [--data-dirs <d1;d2>]\n"
                         "                                              apply a v2 edit request headlessly\n"
                         "       save_editor_gui --convert-v3 <save.sav> --out <out.sav> [--data-dir <dir>]\n"
                         "                       [--data-dirs <d1;d2>]  add a V3 metadata block (V2 -> V3)\n"
                         "       save_editor_gui --convert-v2 <save.sav> --out <out.sav>\n"
                         "                                              strip the V3 metadata block (V3 -> V2)\n"
                         "       (--report-v2/--apply-json/--convert-* auto-detect the game data dirs from\n"
                         "        the save path when no --data-dir/--data-dirs is given)\n";
            return 0;
        }
    }
    {
        const bool skip_startup_check = cli_mode == "version" || cli_mode == "check-updates" ||
                                        cli_mode == "update" || cli_mode == "set-auto-update";
        if (!skip_startup_check) {
            std::string mode;
            if (cli_edit.auto_update_set) {
                mode = normalize_update_mode(cli_edit.auto_update_mode);
                if (mode.empty()) {
                    std::cerr << "error: --auto-update accepts check or off\n";
                    return 2;
                }
            }
            else {
                mode = load_editor_roots().auto_update;
            }
            if (!mode.empty() && mode != "off") {
                g_startup_update_ran = true;
                g_startup_update_mode = mode;
                g_startup_update_check = savedit::check_for_update();
                print_startup_update_notice(g_startup_update_check);
            }
        }
    }
    if (!cli_mode.empty()) {
        try {
            if (cli_mode == "version") return run_cli_version();
            if (cli_mode == "set-auto-update") return run_cli_set_auto_update(cli_query);
            if (cli_mode == "check-updates") return run_cli_check_updates(cli_edit);
            if (cli_mode == "update") return run_cli_update(cli_edit);
            if (cli_mode == "edit") return run_cli_edit(cli_file, cli_edit);
            if (cli_mode == "report-v2") return run_cli_report_v2(cli_file, cli_edit);
            if (cli_mode == "character") return run_cli_character(cli_file, cli_query, cli_edit);
            if (cli_mode == "check-antitraits") return run_cli_check_antitraits(cli_file);
            if (cli_mode == "foreign-armies") return run_cli_foreign_armies(cli_file, cli_query, cli_edit);
            if (cli_mode == "factions" || cli_mode == "settlements" || cli_mode == "armies" ||
                cli_mode == "characters" || cli_mode == "records" || cli_mode == "agents" ||
                cli_mode == "scan") {
                return run_cli_read_view(cli_mode, cli_file, cli_edit);
            }
            if (cli_mode == "hex") return run_cli_hex(cli_file, cli_query, cli_edit);
            if (cli_mode == "script") return run_cli_script(cli_file, cli_edit);
            if (cli_mode == "info") return run_cli_info(cli_file, cli_edit);
            if (cli_mode == "data-hash") return run_cli_data_hash(cli_file, cli_edit);
            if (cli_mode == "diplomacy") return run_cli_diplomacy(cli_file, cli_edit);
            if (cli_mode == "messages") return run_cli_messages(cli_file, cli_edit);
            if (cli_mode == "tree" || cli_mode == "decode" || cli_mode == "links" ||
                cli_mode == "roundtrip") {
                return run_cli_lowlevel(cli_mode, cli_file, cli_edit);
            }
            if (cli_mode == "apply-json") return run_cli_apply_json(cli_file, cli_edit);
            if (cli_mode == "convert-v2" || cli_mode == "convert-v3") {
                return run_cli_convert(cli_file, cli_mode, cli_edit);
            }
            return run_cli(cli_mode, cli_file);
        }
        catch (const std::exception& error) {
            std::cerr << "error: " << error.what() << "\n";
            return 2;
        }
    }
    if (!init_sockets()) {
        std::cerr << "socket initialisation failed\n";
        return 1;
    }
    socket_t listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == INVALID_SOCKET) {
        std::cerr << "cannot create socket\n";
        return 1;
    }
    int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(uint16_t(port));
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(listener, 16) != 0) {
        std::cerr << "cannot bind localhost:" << port << "\n";
        CLOSE_SOCKET(listener);
        return 1;
    }
    const std::string url = "http://127.0.0.1:" + std::to_string(port) + "/";
    std::cout << "Save editor GUI: " << url << "\n";
    if (!no_browser) open_browser(url);
    while (true) {
        sockaddr_in peer{};
        socklen_t peer_len = sizeof(peer);
        socket_t client = accept(listener, reinterpret_cast<sockaddr*>(&peer), &peer_len);
        if (client == INVALID_SOCKET) continue;
        std::thread(handle_client, client).detach();
    }
    shutdown_sockets();
    return 0;
}
