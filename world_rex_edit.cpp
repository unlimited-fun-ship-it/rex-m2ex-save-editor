#include "world_rex_edit.hpp"

#include "json_min.hpp"
#include "world_rex.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace savedit {
namespace {

// ---- byte helpers ---------------------------------------------------------
uint32_t get_u32(const std::vector<uint8_t>& data, size_t offset) {
    if (offset + 4 > data.size()) throw std::runtime_error("read past end of save");
    return uint32_t(data[offset]) | (uint32_t(data[offset + 1]) << 8) |
           (uint32_t(data[offset + 2]) << 16) | (uint32_t(data[offset + 3]) << 24);
}

void put_u32(std::vector<uint8_t>& data, size_t offset, uint32_t value) {
    if (offset + 4 > data.size()) throw std::runtime_error("write past end of save");
    for (int i = 0; i < 4; ++i) data[offset + size_t(i)] = uint8_t((value >> (8 * i)) & 0xFF);
}

void put_i32(std::vector<uint8_t>& data, size_t offset, int32_t value) {
    put_u32(data, offset, uint32_t(value));
}

void put_u64(std::vector<uint8_t>& data, size_t offset, uint64_t value) {
    put_u32(data, offset, uint32_t(value & 0xFFFFFFFFu));
    put_u32(data, offset + 4, uint32_t(value >> 32));
}

struct EditSession {
    std::vector<uint8_t> data;
    SaveHeader header;
    RexWorldState state;

    bool reparse(std::string& error) {
        try {
            state = read_rex_world(data, header);
        }
        catch (const std::exception& exception) {
            error = std::string("the edited save no longer parses: ") + exception.what();
            return false;
        }
        if (!state.supported) {
            error = "the edited save no longer parses: " + state.unsupported_reason;
            return false;
        }
        if (state.marker_failures != 0) {
            error = "the edited save has integrity-marker failures";
            return false;
        }
        return true;
    }
};

// The engine's integrity markers are card32 words whose value equals their own
// absolute offset.  A naive whole-payload census is not enough for a re-edit:
// after a splice, ordinary shifted data can become coincidentally
// self-referential, and a later edit would then "rebase" that data word and
// corrupt the save.  The real marker set is:
//   * every marker the walker validated (its positions are structural), plus
//   * census candidates inside the walker's explicit opaque spans (whose
//     interior is not transcribed, so a census is the only evidence there).
// Parsed regions contribute only validated markers, which keeps accidental
// self-referential data words out of the rebase set.
std::vector<size_t> collect_markers(const EditSession& session) {
    std::vector<size_t> markers;
    for (const RexMarkerCheck& check : session.state.markers) {
        if (check.ok) markers.push_back(check.offset);
    }
    // Only opaque spans that are KNOWN to carry engine markers are censused:
    // the post-faction section (fog-of-war tables, LOG_EVENT, famous battle
    // sites) and the AI controller body (the senate AI writes markers).  Other
    // opaque spans (character records, missions, family, image paths, ...) are
    // walked or marker-free, and a census there could pick up shifted ordinary
    // data; that is exactly how a second edit would corrupt the first one.
    for (const RexOpaqueBlock& block : session.state.opaque_blocks) {
        const bool marker_bearing =
            block.name.rfind("post_faction.pre_leaders", 0) == 0 ||
            block.name.find(".ai") != std::string::npos ||
            block.name.find(".tail_after_family") != std::string::npos;
        if (!marker_bearing) continue;
        const size_t end = std::min(block.end, session.state.world_end);
        for (size_t pos = block.start; pos + 4 <= end; ++pos) {
            if (int64_t(get_u32(session.data, pos)) + int64_t(session.state.marker_bias) ==
                int64_t(pos)) {
                markers.push_back(pos);
            }
        }
    }
    std::sort(markers.begin(), markers.end());
    markers.erase(std::unique(markers.begin(), markers.end()), markers.end());
    return markers;
}


// Splices `insert` over [pos, pos + remove_len) and rebases every absolute
// marker value after the splice point.  The spliced save is fully re-walked, so
// a structural edit that does not reproduce the engine's exact layout fails here
// instead of producing a corrupt file.
bool splice(EditSession& session, size_t pos, size_t remove_len, const std::vector<uint8_t>& insert,
            const char* what, std::string& error, bool allow_leading_marker = false) {
    const size_t world_start = session.state.world_start;
    const size_t world_end = session.state.world_end;
    if (pos < world_start || pos > world_end || pos + remove_len > world_end) {
        error = std::string("internal edit error: splice for ") + what +
                " is outside the world payload";
        return false;
    }
    const std::vector<size_t> markers = collect_markers(session);
    const int64_t delta = int64_t(insert.size()) - int64_t(remove_len);
    for (size_t marker : markers) {
        if (marker < pos) continue;
        if (marker >= pos + remove_len) continue;  // shifts below
        // A removed record may legitimately begin with its own integrity marker
        // (BUILDING records do); that marker is removed with the record and is
        // not rebased.  Any other marker inside the removed range is a bug.
        if (allow_leading_marker && marker == pos) continue;
        error = std::string("refusing to splice ") + what +
                " over an integrity marker at offset " + std::to_string(marker);
        return false;
    }

    std::vector<uint8_t> next;
    next.reserve(session.data.size() + size_t(delta > 0 ? delta : 0));
    next.insert(next.end(), session.data.begin(), session.data.begin() + std::ptrdiff_t(pos));
    next.insert(next.end(), insert.begin(), insert.end());
    next.insert(next.end(), session.data.begin() + std::ptrdiff_t(pos + remove_len),
                session.data.end());
    if (delta != 0) {
        // REX V3 stores every integrity marker word as `position - bias`, where
        // the bias is the size of the V3 metadata block that was inserted before
        // the world payload (header.marker_bias).  V2 saves have bias 0, so the
        // same expression covers both containers and the output keeps the input
        // container form.
        const int32_t bias = session.header.marker_bias;
        for (size_t marker : markers) {
            if (marker < pos) continue;
            if (allow_leading_marker && marker == pos) continue;  // removed with its record
            const size_t new_pos = size_t(int64_t(marker) + delta);
            const int64_t stored = int64_t(new_pos) - int64_t(bias);
            if (stored < 0 || stored > int64_t(UINT32_MAX)) {
                error = std::string("internal edit error: biased marker value for ") + what +
                        " is out of range";
                return false;
            }
            put_u32(next, new_pos, uint32_t(stored));
        }
    }
    session.data = std::move(next);
    if (std::getenv("REX_EDIT_DEBUG")) {
        std::fprintf(stderr, "[edit] state.markers=%zu world=[0x%zx,0x%zx)\n",
                     session.state.markers.size(), session.state.world_start, session.state.world_end);
        std::fprintf(stderr, "[edit] splice %s pos=0x%zx remove=%zu insert=%zu delta=%lld markers=%zu\n",
                     what, pos, remove_len, insert.size(), (long long)delta, markers.size());
    }
    return session.reparse(error);
}

// Re-resolves a faction/character/building/unit after a splice changed offsets.
bool find_character(EditSession& session, int64_t faction_index, int64_t character_index,
                    RexCharacter** out) {
    if (faction_index < 0 || size_t(faction_index) >= session.state.factions.size()) return false;
    RexFaction& faction = session.state.factions[size_t(faction_index)];
    if (character_index < 0 || size_t(character_index) >= faction.characters.size()) return false;
    *out = &faction.characters[size_t(character_index)];
    return true;
}

bool find_faction(EditSession& session, int64_t index, RexFaction** out) {
    if (index < 0 || size_t(index) >= session.state.factions.size()) return false;
    *out = &session.state.factions[size_t(index)];
    return true;
}

bool find_army(EditSession& session, int64_t faction_index, int64_t army_index, RexArmy** out) {
    if (faction_index < 0 || size_t(faction_index) >= session.state.factions.size()) return false;
    RexFaction& faction = session.state.factions[size_t(faction_index)];
    if (army_index < 0 || size_t(army_index) >= faction.armies.size()) return false;
    *out = &faction.armies[size_t(army_index)];
    return true;
}

bool find_settlement(EditSession& session, int64_t index, RexSettlement** out) {
    if (index < 0 || size_t(index) >= session.state.settlements.size()) return false;
    *out = &session.state.settlements[size_t(index)];
    return true;
}

// ---- JSON helpers ---------------------------------------------------------
const JsonValue* member(const JsonValue& object, const char* key) {
    return object.is_object() ? object.find(key) : nullptr;
}

bool json_int(const JsonValue& value, int64_t& out) { return value.get_int64(out); }

bool read_int_field(const JsonValue& object, const char* key, int64_t& out, std::string& error,
                    const char* context) {
    const JsonValue* field = member(object, key);
    if (!field) return false;
    if (!json_int(*field, out)) {
        error = std::string(context) + ": '" + key + "' must be an integer";
        return false;
    }
    return true;
}

std::string read_string_field(const JsonValue& object, const char* key) {
    const JsonValue* field = member(object, key);
    if (!field || !field->is_string()) return {};
    return field->text;
}

bool read_bool_field(const JsonValue& object, const char* key, bool default_value) {
    const JsonValue* field = member(object, key);
    if (!field || !field->is_bool()) return default_value;
    return field->boolean;
}

bool patch_int(EditSession& session, size_t offset, int32_t value, const char* what,
               std::string& error) {
    if (offset == 0 || offset < session.state.world_start ||
        offset + 4 > session.state.world_end) {
        error = std::string("this save has no located offset for ") + what;
        return false;
    }
    put_i32(session.data, offset, value);
    return true;
}

// ---- fixed-width edits ----------------------------------------------------
bool apply_header_edits(EditSession& session, const JsonValue& edits, std::string& error) {
    int64_t value = 0;
    if (read_int_field(edits, "turn", value, error, "edits")) {
        if (value < 0 || value > int64_t(UINT32_MAX)) {
            error = "turn out of range";
            return false;
        }
        if (!patch_int(session, session.state.turn_number_offset, int32_t(value), "turn", error)) {
            return false;
        }
    }
    if (read_int_field(edits, "year", value, error, "edits")) {
        if (value < -5000 || value > 5000) {
            error = "year out of range";
            return false;
        }
        if (!patch_int(session, session.state.year_offset, int32_t(value), "year", error)) {
            return false;
        }
    }
    if (read_int_field(edits, "season", value, error, "edits")) {
        if (value < 0 || value > 3) {
            error = "season must be 0..3";
            return false;
        }
        if (!patch_int(session, session.state.season_offset, int32_t(value), "season", error)) {
            return false;
        }
    }
    int64_t turns_per_year = 0;
    if (read_int_field(edits, "turns_per_year", value, error, "edits")) {
        turns_per_year = value;
    }
    if (turns_per_year != 0) {
        if (turns_per_year < 1 || turns_per_year > 32) {
            error = "turns_per_year must be 1..32";
            return false;
        }
        const uint32_t old_count = session.state.turns_per_year;
        const std::vector<uint32_t>& old_sequence = session.state.season_sequence;
        std::vector<uint8_t> sequence;
        for (int64_t i = 0; i < turns_per_year; ++i) {
            uint32_t season = 2;  // summer
            if (!old_sequence.empty()) season = old_sequence[size_t(i) % old_sequence.size()];
            const uint32_t word = season;
            for (int b = 0; b < 4; ++b) sequence.push_back(uint8_t((word >> (8 * b)) & 0xFF));
        }
        // The calendar header (turns_per_year + turn_in_year) lives before the
        // sequence and never moves: patch it first so the spliced save is
        // self-consistent when it is re-walked inside splice().
        put_i32(session.data, session.state.turn_in_year_offset,
                std::min<int32_t>(session.state.turn_in_year, int32_t(turns_per_year) - 1));
        put_u32(session.data, session.state.turns_per_year_offset, uint32_t(turns_per_year));
        const size_t sequence_start = session.state.turn_in_year_offset + 4;
        return splice(session, sequence_start, size_t(old_count) * 4, sequence, "turns_per_year",
                      error);
    }
    return true;
}

bool apply_faction_edits(EditSession& session, const JsonValue& edits, std::string& error) {
    const JsonValue* factions = member(edits, "factions");
    if (!factions) return true;
    if (!factions->is_array()) {
        error = "edits.factions must be an array";
        return false;
    }
    for (const JsonValue& entry : factions->items) {
        int64_t index = 0;
        if (!read_int_field(entry, "index", index, error, "factions[]")) {
            error = "factions[]: each entry needs an integer 'index'";
            return false;
        }
        RexFaction* faction = nullptr;
        if (!find_faction(session, index, &faction)) {
            error = "factions[]: faction index out of range: " + std::to_string(index);
            return false;
        }
        int64_t gold = 0;
        if (read_int_field(entry, "gold", gold, error, "factions[]")) {
            if (gold < -2'000'000'000 || gold > 2'000'000'000) {
                error = "factions[]: gold out of range";
                return false;
            }
            if (!patch_int(session, faction->treasury_offset, int32_t(gold), "faction treasury",
                           error)) {
                return false;
            }
        }
        int64_t status = 0;
        if (read_int_field(entry, "status", status, error, "factions[]")) {
            if (!patch_int(session, faction->status_offset, int32_t(status), "faction status",
                           error)) {
                return false;
            }
        }
    }
    return true;
}

// ---- structural: trait / ancillary add-remove -----------------------------
bool apply_trait_edit(EditSession& session, int64_t faction_index, int64_t character_index,
                      const JsonValue& entry, std::string& error) {
    int64_t trait_id = 0;
    if (!read_int_field(entry, "id", trait_id, error, "characters[].traits[]")) {
        error = "characters[].traits[]: each entry needs an integer 'id'";
        return false;
    }
    if (trait_id < 0 || trait_id > int64_t(INT32_MAX)) {
        error = "characters[].traits[]: trait id out of range";
        return false;
    }
    const bool remove = read_bool_field(entry, "remove", false);
    int64_t points = 0;
    const bool have_points = read_int_field(entry, "points", points, error, "characters[].traits[]");
    if (!error.empty()) return false;
    RexCharacter* character = nullptr;
    if (!find_character(session, faction_index, character_index, &character)) {
        error = "characters[]: faction/character index out of range";
        return false;
    }
    if (remove) {
        for (size_t i = 0; i < character->traits.size(); ++i) {
            if (character->traits[i].id != int32_t(trait_id)) continue;
            const size_t record_offset = character->traits[i].points_offset;
            put_u32(session.data, character->trait_count_offset,
                    uint32_t(character->traits.size() - 1));
            return splice(session, record_offset, 8, {}, "trait removal", error);
        }
        return true;  // removing an absent trait is a no-op
    }
    for (const RexTrait& trait : character->traits) {
        if (trait.id != int32_t(trait_id)) continue;
        if (!have_points) return true;  // nothing to patch
        if (!patch_int(session, trait.points_offset, int32_t(points), "trait points", error)) {
            return false;
        }
        return true;
    }
    // Append: the trait list lives immediately after the num_traits word.
    std::vector<uint8_t> record(8, 0);
    for (int i = 0; i < 4; ++i) record[size_t(i)] = uint8_t((uint32_t(points) >> (8 * i)) & 0xFF);
    for (int i = 0; i < 4; ++i) {
        record[size_t(4 + i)] = uint8_t((uint32_t(trait_id) >> (8 * i)) & 0xFF);
    }
    size_t insert_at = 0;
    if (!character->traits.empty()) {
        insert_at = character->traits.back().points_offset + 8;
    }
    else {
        insert_at = character->trait_count_offset + 4;
    }
    put_u32(session.data, character->trait_count_offset, uint32_t(character->traits.size() + 1));
    return splice(session, insert_at, 0, record, "trait append", error);
}

bool apply_ancillary_edit(EditSession& session, int64_t faction_index, int64_t character_index,
                          const JsonValue& entry, std::string& error) {
    int64_t ancillary_id = 0;
    if (!read_int_field(entry, "id", ancillary_id, error, "characters[].ancillaries[]")) {
        error = "characters[].ancillaries[]: each entry needs an integer 'id'";
        return false;
    }
    if (ancillary_id < 0 || ancillary_id > int64_t(INT32_MAX)) {
        error = "characters[].ancillaries[]: ancillary id out of range";
        return false;
    }
    const bool remove = read_bool_field(entry, "remove", false);
    RexCharacter* character = nullptr;
    if (!find_character(session, faction_index, character_index, &character)) {
        error = "characters[]: faction/character index out of range";
        return false;
    }
    if (remove) {
        // Ancillary records are a single description-index word each; their
        // absolute positions follow the trait list (4 bytes each).
        size_t first = 0;
        if (!character->ancillaries.empty()) {
            first = character->ancillary_count_offset + 4;
        }
        for (size_t i = 0; i < character->ancillaries.size(); ++i) {
            if (character->ancillaries[i].id != int32_t(ancillary_id)) continue;
            put_u32(session.data, character->ancillary_count_offset,
                    uint32_t(character->ancillaries.size() - 1));
            return splice(session, first + i * 4, 4, {}, "ancillary removal", error);
        }
        return true;
    }
    for (const RexAncillary& ancillary : character->ancillaries) {
        if (ancillary.id == int32_t(ancillary_id)) return true;  // already present
    }
    std::vector<uint8_t> record(4, 0);
    for (int i = 0; i < 4; ++i) {
        record[size_t(i)] = uint8_t((uint32_t(ancillary_id) >> (8 * i)) & 0xFF);
    }
    put_u32(session.data, character->ancillary_count_offset,
            uint32_t(character->ancillaries.size() + 1));
    size_t insert_at = 0;
    if (!character->ancillaries.empty()) {
        insert_at = character->ancillary_count_offset + 4 + character->ancillaries.size() * 4;
    }
    else {
        insert_at = character->ancillary_count_offset + 4;
    }
    return splice(session, insert_at, 0, record, "ancillary append", error);
}

// ---- structural: settlement ownership ------------------------------------
bool apply_settlement_owner_edit(EditSession& session, int64_t settlement_index,
                                 int64_t new_owner, std::string& error) {
    RexSettlement* settlement = nullptr;
    if (!find_settlement(session, settlement_index, &settlement)) {
        error = "settlements[]: settlement index out of range: " + std::to_string(settlement_index);
        return false;
    }
    RexFaction* new_faction = nullptr;
    if (!find_faction(session, new_owner, &new_faction)) {
        error = "settlements[]: new owner faction index out of range: " + std::to_string(new_owner);
        return false;
    }
    if (settlement->governor_pointer != 0) {
        error = "settlement " + std::to_string(settlement_index) +
                " has a seated governor; owner transfer is refused (detach the governor first)";
        return false;
    }
    const int32_t old_owner = settlement->owner_faction_index;
    const int32_t old_owner_type = settlement->owner_faction_type;
    const uint64_t settlement_pointer = settlement->saved_pointer;
    if (old_owner >= 0) {
        RexFaction* old_faction = &session.state.factions[size_t(old_owner)];
        if (old_faction->capital_pointer == settlement_pointer) {
            error = "settlement " + std::to_string(settlement_index) +
                    " is its owner's capital; transfer it only after setting another capital "
                    "(not supported by the fixed-width path)";
            return false;
        }
    }
    // 1. Remove the pointer from the old owner's settlement list.
    if (old_owner >= 0) {
        RexFaction* old_faction = &session.state.factions[size_t(old_owner)];
        const auto& pointers = old_faction->settlement_pointers;
        const auto it = std::find(pointers.begin(), pointers.end(), settlement_pointer);
        if (it == pointers.end()) {
            error = "settlement " + std::to_string(settlement_index) +
                    " is missing from its owner's settlement list";
            return false;
        }
        const size_t index = size_t(it - pointers.begin());
        const size_t record_offset = old_faction->settlement_pointer_array_offset + index * 8;
        put_u32(session.data, old_faction->settlement_count_offset,
                uint32_t(pointers.size() - 1));
        if (!splice(session, record_offset, 8, {}, "settlement list removal", error)) return false;
    }
    // 2. Append the pointer to the new owner's settlement list.
    {
        RexFaction* faction = nullptr;
        if (!find_faction(session, new_owner, &faction)) {
            error = "settlements[]: new owner faction disappeared after splice";
            return false;
        }
        std::vector<uint8_t> pointer_bytes(8, 0);
        for (int i = 0; i < 8; ++i) {
            pointer_bytes[size_t(i)] = uint8_t((settlement_pointer >> (8 * i)) & 0xFF);
        }
        const size_t insert_at =
            faction->settlement_pointer_array_offset + faction->settlement_pointers.size() * 8;
        put_u32(session.data, faction->settlement_count_offset,
                uint32_t(faction->settlement_pointers.size() + 1));
        if (!splice(session, insert_at, 0, pointer_bytes, "settlement list append", error)) {
            return false;
        }
    }
    // 3. Repoint the settlement itself and record the previous owner.
    {
        RexSettlement* fresh = nullptr;
        if (!find_settlement(session, settlement_index, &fresh)) {
            error = "settlement disappeared after splice";
            return false;
        }
        if (!find_faction(session, new_owner, &new_faction)) {
            error = "new owner faction disappeared after splice";
            return false;
        }
        put_u64(session.data, fresh->owner_pointer_offset, new_faction->self_pointer);
        put_i32(session.data, fresh->previous_owner_offset, old_owner_type >= 0 ? old_owner_type
                                                                                : int32_t(-1));
    }
    return session.reparse(error);
}

// ---- byte building blocks for synthesized records -------------------------
void append_bytes(std::vector<uint8_t>& out, const void* data, size_t size) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    out.insert(out.end(), bytes, bytes + size);
}
void append_u16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(uint8_t(value & 0xFF));
    out.push_back(uint8_t(value >> 8));
}
void append_u32(std::vector<uint8_t>& out, uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t((value >> (8 * i)) & 0xFF));
}
void append_i32(std::vector<uint8_t>& out, int32_t value) { append_u32(out, uint32_t(value)); }
void append_u64(std::vector<uint8_t>& out, uint64_t value) {
    append_u32(out, uint32_t(value & 0xFFFFFFFFu));
    append_u32(out, uint32_t(value >> 32));
}
void append_f32(std::vector<uint8_t>& out, float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    append_u32(out, bits);
}
void append_unistring(std::vector<uint8_t>& out, const std::string& text) {
    append_u16(out, uint16_t(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

// A synthesized object needs a unique saved pointer: the loader registers it by
// value, so a collision with a live object would alias the two.  Take the
// highest pointer this save actually uses and step past it.  Pointers inside
// records the walker does not parse (family-tree links) can in theory collide,
// but they live inside the same allocation arena, so stepping above the known
// maximum makes it vanishingly unlikely.
std::vector<uint64_t> known_pointers(const EditSession& session) {
    std::vector<uint64_t> pointers;
    for (const RexFaction& faction : session.state.factions) {
        pointers.push_back(faction.self_pointer);
        pointers.push_back(faction.capital_pointer);
        pointers.push_back(faction.leader_pointer);
        pointers.push_back(faction.heir_pointer);
        for (const RexCharacter& character : faction.characters) {
            pointers.push_back(character.saved_pointer);
            pointers.push_back(character.army_pointer);
            pointers.push_back(character.garrison_pointer);
            pointers.push_back(character.bodyguard_pointer);
            for (const RexArmy& army : faction.armies) {
                pointers.push_back(army.saved_pointer);
                pointers.push_back(army.general_pointer);
                pointers.push_back(army.garrison_pointer);
            }
        }
        for (const RexArmy& army : faction.armies) {
            pointers.push_back(army.saved_pointer);
            pointers.push_back(army.general_pointer);
            pointers.push_back(army.garrison_pointer);
            for (const RexUnit& unit : army.units) {
                pointers.push_back(unit.saved_pointer);
                pointers.push_back(unit.named_general_pointer);
            }
        }
    }
    for (const RexSettlement& settlement : session.state.settlements) {
        pointers.push_back(settlement.saved_pointer);
        pointers.push_back(settlement.owner_pointer);
        pointers.push_back(settlement.governor_pointer);
        pointers.push_back(settlement.port_pointer);
        pointers.push_back(settlement.garrison_army_pointer);
        for (const RexBuilding& building : settlement.buildings) {
            pointers.push_back(building.saved_pointer);
        }
    }
    return pointers;
}

uint64_t synthesize_pointer(const EditSession& session) {
    std::vector<uint64_t> pointers = known_pointers(session);
    uint64_t highest = 0;
    for (uint64_t pointer : pointers) highest = std::max(highest, pointer);
    if (highest < 0x100000ull) highest = 0x100000ull;
    // 16-byte alignment keeps the value plausible as an allocation address.
    uint64_t candidate = ((highest + 0x40ull) / 16ull) * 16ull + 16ull;
    for (;;) {
        bool collision = false;
        for (uint64_t pointer : pointers) {
            if (pointer == candidate) {
                collision = true;
                break;
            }
        }
        if (!collision) return candidate;
        candidate += 16;
    }
}

// BUILDING::save_building (BUILDING v2) with no plugins.  m_plugin_levels /
// m_plugin_creators counts are read from the record by the loader (v2), so a
// synthesized record may legitimately declare zero plugins.
std::vector<uint8_t> make_building_record(const EditSession& session, size_t insert_pos,
                                          const std::string& name, int32_t level,
                                          uint64_t settlement_pointer, int32_t faction_creator,
                                          uint64_t& out_pointer, std::string& error) {
    (void)settlement_pointer;
    std::vector<uint8_t> record;
    append_u16(record, uint16_t(name.size() + 1));
    record.insert(record.end(), name.begin(), name.end());
    record.push_back(0);
    std::vector<uint8_t> pointer_bytes(8, 0);
    const uint64_t pointer = synthesize_pointer(session);
    out_pointer = pointer;
    for (int i = 0; i < 8; ++i) pointer_bytes[size_t(i)] = uint8_t((pointer >> (8 * i)) & 0xFF);
    record.insert(record.end(), pointer_bytes.begin(), pointer_bytes.end());
    record.push_back(uint8_t(level & 0xFF));
    // BUILDING v2 reads num_plugins FROM THE RECORD and sizes the runtime plugin
    // arrays to that count, but capability queries index up to the BUILDING
    // DESCRIPTION's plugin count.  The legacy v1 wire format reserved 10 slots,
    // so synthesize 10 "no plugin" slots (level -1, creator 0): the arrays are
    // then at least as large as any description's plugin list, and a later
    // engine save shrinks them to the description count.
    constexpr uint32_t kSynthesizedPluginSlots = 10;
    append_u32(record, kSynthesizedPluginSlots);
    for (uint32_t plugin = 0; plugin < kSynthesizedPluginSlots; ++plugin) {
        record.push_back(0xFF);  // int8 plugin level -1 == no plugin
        record.push_back(0x00);  // card8 plugin creator
    }
    append_i32(record, faction_creator);
    append_u32(record, 100);  // health percent
    record.insert(record.end(), 16, 0);  // SETTLEMENT_PLAN_SLOT_POSITION (bool + pad + VECTOR_3)
    record.insert(record.end(), session.state.factions.size(), 0);  // spy knowledge bytes
    // Prepend the engine integrity marker: its stored value is the absolute
    // position of the marker word once spliced, minus the V3 bias.
    std::vector<uint8_t> out;
    const int64_t stored = int64_t(insert_pos) - int64_t(session.header.marker_bias);
    append_u32(out, uint32_t(stored));
    out.insert(out.end(), record.begin(), record.end());
    (void)error;
    return out;
}

// UNIT_DB::save_unit + UNIT::save_unit (UNIT v5) for a plain (non-ship) unit
// with no officers and no named general.  SOLDIER_PERSISTENT entries are 8 zero
// bytes each; the loader only requires num_soldiers == m_num_soldiers_perm.
// Best-effort soldier template for a synthesized unit: copy the last
// SOLDIER_PERSISTENT record of an existing unit with the same description so
// the new men carry a valid model/variant instead of a zeroed (engine-default)
// record.  Falls back to zeros when the save has no example unit.
std::vector<uint8_t> soldier_template(const EditSession& session, const std::string& name) {
    for (const RexFaction& faction : session.state.factions) {
        for (const RexArmy& army : faction.armies) {
            for (const RexUnit& unit : army.units) {
                if (unit.name != name || unit.roster_count <= 0) continue;
                if (unit.soldier_array_end < 8) continue;
                return std::vector<uint8_t>(
                    session.data.begin() + std::ptrdiff_t(unit.soldier_array_end - 8),
                    session.data.begin() + std::ptrdiff_t(unit.soldier_array_end));
            }
        }
    }
    return std::vector<uint8_t>(8, 0);
}

std::vector<uint8_t> make_unit_record(const EditSession& session, const RexArmy& army,
                                      int32_t faction_type, const std::string& name, int32_t count,
                                      uint64_t& out_pointer) {
    std::vector<uint8_t> record;
    append_u16(record, uint16_t(name.size() + 1));
    record.insert(record.end(), name.begin(), name.end());
    record.push_back(0);
    record.push_back(uint8_t(faction_type & 0xFF));  // UNIT_DB faction card8
    const uint64_t pointer = synthesize_pointer(session);
    out_pointer = pointer;
    append_u64(record, pointer);  // saved this
    append_u64(record, army.saved_pointer);            // m_army
    append_u64(record, 0);                             // retraining settlement
    append_u32(record, 0);                             // rations
    append_u32(record, 0);                             // experience
    append_u64(record, 0);                             // named general
    append_f32(record, 0.0f);                          // movement points
    append_u32(record, uint32_t(count));               // starting soldiers
    append_u32(record, uint32_t(count));               // m_num_soldiers_perm
    record.push_back(0);                               // hired mercenary
    append_u32(record, 0);                             // saved officer slots
    append_u32(record, uint32_t(count));               // num soldiers
    const std::vector<uint8_t> template_record = soldier_template(session, name);
    for (int32_t soldier = 0; soldier < count; ++soldier) {
        record.insert(record.end(), template_record.begin(), template_record.end());
    }
    record.insert(record.end(), session.state.factions.size(), 0);  // spy knowledge bytes
    append_u16(record, 0);                             // legionary name (empty unistring)
    append_u32(record, 0);                             // permanent morale bonus (UNIT v5)
    if (army.is_navy) {
        // UNIT_SHIP::save_unit appends m_ship_damage_taken after the UNIT body;
        // every unit of a navy is a UNIT_SHIP, so the record needs the word or
        // the next record starts four bytes late.
        append_u32(record, 0);
    }
    return record;
}

// The campaign trailer carries five verification tables (UNIT, ARMY, BUILDING,
// CHARACTER, SETTLEMENT), each `card32 count` + count * { ptr item; card32
// reused; card32 slot }.  The engine writes them from the save_ready flags, so a
// synthesized/removed object would otherwise leave the table out of step with
// the world payload.  Keeping them in step is the conservative choice: script
// handles translate by saved pointer, and a table entry that names a live object
// is exactly what the engine's own writer would have produced.
constexpr int kUnitVerificationTable = 0;
constexpr int kArmyVerificationTable = 1;
constexpr int kBuildingVerificationTable = 2;
constexpr int kCharacterVerificationTable = 3;
constexpr int kSettlementVerificationTable = 4;

bool locate_verification_table(EditSession& session, int table_index, size_t& count_offset,
                               size_t& entries_offset, uint32_t& count,
                               size_t& body_length_offset, std::string& error) {
    if (!session.state.trailer.present) {
        error = "this save has no campaign trailer to keep in step";
        return false;
    }
    body_length_offset = session.state.trailer.start + 4;
    size_t pos = session.state.trailer.start + 8;
    for (int table = 0; table < 5; ++table) {
        if (pos + 4 > session.data.size()) {
            error = "internal edit error: trailer verification table is truncated";
            return false;
        }
        const uint32_t table_count = get_u32(session.data, pos);
        if (table == table_index) {
            count_offset = pos;
            entries_offset = pos + 4;
            count = table_count;
            return true;
        }
        pos += 4 + size_t(table_count) * 16;
    }
    error = "internal edit error: verification table index out of range";
    return false;
}

bool tune_verification_table(EditSession& session, int table_index, bool add, uint64_t pointer,
                             std::string& error) {
    size_t count_offset = 0;
    size_t entries_offset = 0;
    size_t body_length_offset = 0;
    uint32_t count = 0;
    if (!locate_verification_table(session, table_index, count_offset, entries_offset, count,
                                   body_length_offset, error)) {
        return false;
    }
    std::vector<uint8_t> next = session.data;
    if (add) {
        if (count > 1'000'000u) {
            error = "internal edit error: verification table too large";
            return false;
        }
        uint32_t max_slot = 0;
        bool any = false;
        for (uint32_t i = 0; i < count; ++i) {
            const size_t entry = entries_offset + size_t(i) * 16;
            const uint32_t slot = get_u32(next, entry + 12);
            if (!any || slot > max_slot) {
                max_slot = slot;
                any = true;
            }
        }
        const uint32_t new_slot = any ? max_slot + 1 : 0;
        std::vector<uint8_t> entry(16, 0);
        for (int i = 0; i < 8; ++i) entry[size_t(i)] = uint8_t((pointer >> (8 * i)) & 0xFF);
        for (int i = 0; i < 4; ++i) entry[size_t(8 + i)] = 0;  // reused
        for (int i = 0; i < 4; ++i) {
            entry[size_t(12 + i)] = uint8_t((new_slot >> (8 * i)) & 0xFF);
        }
        const size_t insert_at = entries_offset + size_t(count) * 16;
        next.insert(next.begin() + std::ptrdiff_t(insert_at), entry.begin(), entry.end());
        put_u32(next, count_offset, count + 1);
        put_u32(next, body_length_offset, get_u32(session.data, body_length_offset) + 16);
        session.data = std::move(next);
        return session.reparse(error);
    }
    // Remove the entry naming this object; the remaining entries shift down.
    for (uint32_t i = 0; i < count; ++i) {
        const size_t entry = entries_offset + size_t(i) * 16;
        const uint64_t item = uint64_t(get_u32(next, entry)) |
                              (uint64_t(get_u32(next, entry + 4)) << 32);
        if (item != pointer) continue;
        next.erase(next.begin() + std::ptrdiff_t(entry),
                   next.begin() + std::ptrdiff_t(entry + 16));
        put_u32(next, count_offset, count - 1);
        put_u32(next, body_length_offset, get_u32(session.data, body_length_offset) - 16);
        session.data = std::move(next);
        return session.reparse(error);
    }
    // No entry: the object was never save_ready (possible for a synthesized
    // object that a previous edit added without table maintenance).  Nothing to do.
    return true;
}

bool add_building_edit(EditSession& session, int64_t settlement_index, const std::string& name,
                       int64_t level, std::string& error) {
    RexSettlement* settlement = nullptr;
    if (!find_settlement(session, settlement_index, &settlement)) {
        error = "settlements[]: settlement index out of range";
        return false;
    }
    if (name.empty()) {
        error = "buildings[] add: a building 'name' is required";
        return false;
    }
    if (level < 0 || level > 15) {
        error = "buildings[] add: level must be 0..15";
        return false;
    }
    if (settlement->buildings_count_offset == 0 || settlement->buildings_end == 0) {
        error = "settlements[]: building list offsets are not available for this settlement";
        return false;
    }
    if (settlement->queue_state != 1) {
        error = "settlements[]: building add is refused because the settlement's construction/"
                "recruitment queues are not provably empty (queue_state=" +
                std::to_string(int(settlement->queue_state)) + ")";
        return false;
    }
    for (const RexBuilding& building : settlement->buildings) {
        if (building.name == name) {
            error = "buildings[] add: settlement already has a building named '" + name + "'";
            return false;
        }
    }
    uint64_t new_pointer = 0;
    std::vector<uint8_t> record = make_building_record(
        session, settlement->buildings_end, name, int32_t(level), settlement->saved_pointer,
        settlement->owner_faction_type >= 0 ? settlement->owner_faction_type : 0, new_pointer,
        error);
    if (!error.empty()) return false;
    put_u32(session.data, settlement->buildings_count_offset,
            uint32_t(settlement->buildings_count + 1));
    if (!splice(session, settlement->buildings_end, 0, record, "building add", error)) return false;
    return tune_verification_table(session, kBuildingVerificationTable, true, new_pointer, error);
}

bool remove_building_edit(EditSession& session, int64_t settlement_index, int64_t building_ref,
                          const std::string& name, bool by_index, std::string& error) {
    RexSettlement* settlement = nullptr;
    if (!find_settlement(session, settlement_index, &settlement)) {
        error = "settlements[]: settlement index out of range";
        return false;
    }
    const RexBuilding* target = nullptr;
    if (!name.empty()) {
        for (const RexBuilding& building : settlement->buildings) {
            if (building.name == name) {
                target = &building;
                break;
            }
        }
    }
    else if (by_index && building_ref >= 0 &&
             size_t(building_ref) < settlement->buildings.size()) {
        target = &settlement->buildings[size_t(building_ref)];
    }
    if (!target) {
        error = "buildings[] remove: no building matched (provide 'name', or 'id' as the index "
                "reported in settlements[].buildings[])";
        return false;
    }
    if (target->name == "core_building" || target->name.rfind("core_building", 0) == 0) {
        error = "buildings[] remove: the core building cannot be removed (the settlement would "
                "have no core)";
        return false;
    }
    if (target->health_percent != 100) {
        error = "buildings[] remove: building '" + target->name + "' is damaged (health " +
                std::to_string(target->health_percent) + "%); repair it before removal";
        return false;
    }
    if (settlement->queue_state != 1) {
        error = "buildings[] remove: refused because the settlement's construction/recruitment "
                "queues are not provably empty (a queue item could reference this building)";
        return false;
    }
    const size_t record_start = target->record_offset;
    const size_t record_end = target->record_end;
    const uint64_t removed_pointer = target->saved_pointer;
    put_u32(session.data, settlement->buildings_count_offset,
            uint32_t(settlement->buildings_count - 1));
    // The record begins with its own integrity marker: remove it with the record.
    if (!splice(session, record_start, record_end - record_start, {}, "building remove", error,
                /*allow_leading_marker=*/true)) {
        return false;
    }
    return tune_verification_table(session, kBuildingVerificationTable, false, removed_pointer,
                                   error);
}

// UNIT v5 stores the soldier count TWICE: m_num_soldiers_perm (before the
// officer slots) and the num_soldiers word that sizes the SOLDIER_PERSISTENT
// array.  The REX loader asserts `num_soldiers == m_num_soldiers_perm` and
// resizes the roster from the second word, so a count edit must rewrite both
// words and grow/shrink the roster array itself.  Grown slots copy the unit's
// last soldier record (a zeroed SOLDIER_PERSISTENT has no valid model name);
// shrinking drops the tail records, which keeps edit+revert byte-identical.
bool patch_unit_count(EditSession& session, const RexUnit& unit, int64_t count, std::string& error) {
    if (count < 1 || count > 1'000) {
        error = "armies[].units[].count: unit strength must be 1..1000 "
                "(remove the unit instead of setting it to zero)";
        return false;
    }
    if (unit.roster_count_offset == 0 || unit.soldier_array_start == 0 ||
        unit.soldier_array_end == 0) {
        error = "armies[].units[].count: this unit's roster offsets are not available";
        return false;
    }
    const int64_t delta = count - int64_t(unit.roster_count);
    if (unit.roster_count != unit.count) {
        error = "armies[].units[].count: the saved soldier count and permanent strength already "
                "disagree; refusing to guess";
        return false;
    }
    put_u32(session.data, unit.count_offset, uint32_t(count));
    put_u32(session.data, unit.roster_count_offset, uint32_t(count));
    if (delta == 0) return true;
    if (delta > 0) {
        std::vector<uint8_t> template_record(8, 0);
        if (unit.roster_count > 0) {
            std::copy(session.data.begin() + std::ptrdiff_t(unit.soldier_array_end - 8),
                      session.data.begin() + std::ptrdiff_t(unit.soldier_array_end),
                      template_record.begin());
        }
        std::vector<uint8_t> grown;
        grown.reserve(size_t(delta) * 8);
        for (int64_t i = 0; i < delta; ++i) {
            grown.insert(grown.end(), template_record.begin(), template_record.end());
        }
        return splice(session, unit.soldier_array_end, 0, grown, "unit strength grow", error);
    }
    const size_t remove_at = size_t(int64_t(unit.soldier_array_end) + delta * 8);
    return splice(session, remove_at, size_t(-delta) * 8, {}, "unit strength shrink", error);
}

bool add_unit_edit(EditSession& session, int64_t faction_index, int64_t army_index,
                   const std::string& name, int64_t count, std::string& error) {
    if (name.empty()) {
        error = "units[] add: a unit 'name' is required";
        return false;
    }
    if (count <= 0 || count > 10'000) {
        error = "units[] add: count must be 1..10000";
        return false;
    }
    RexArmy* army = nullptr;
    if (!find_army(session, faction_index, army_index, &army)) {
        error = "armies[]: faction/army index out of range";
        return false;
    }
    if (army->units.size() >= 20) {
        error = "units[] add: army already has the engine maximum of 20 units";
        return false;
    }
    if (army->units_offset == 0 || army->units_end == 0) {
        error = "armies[]: unit list offsets are not available for this army";
        return false;
    }
    RexFaction* faction = nullptr;
    if (!find_faction(session, faction_index, &faction)) {
        error = "armies[]: faction index out of range";
        return false;
    }
    uint64_t new_pointer = 0;
    std::vector<uint8_t> record =
        make_unit_record(session, *army, faction->type, name, int32_t(count), new_pointer);
    put_u32(session.data, army->unit_count_offset, army->unit_count + 1);
    if (!splice(session, army->units_end, 0, record, "unit add", error)) return false;
    return tune_verification_table(session, kUnitVerificationTable, true, new_pointer, error);
}

bool remove_unit_edit(EditSession& session, int64_t faction_index, int64_t army_index,
                      int64_t unit_ref, const std::string& name, bool by_index,
                      std::string& error) {
    RexArmy* army = nullptr;
    if (!find_army(session, faction_index, army_index, &army)) {
        error = "armies[]: faction/army index out of range";
        return false;
    }
    const RexUnit* target = nullptr;
    if (!name.empty()) {
        for (const RexUnit& unit : army->units) {
            if (unit.name == name) {
                target = &unit;
                break;
            }
        }
    }
    else if (by_index && unit_ref >= 0 && size_t(unit_ref) < army->units.size()) {
        target = &army->units[size_t(unit_ref)];
    }
    if (!target) {
        error = "units[] remove: no unit matched (provide 'name', or 'id' as the index reported "
                "in unit_details[])";
        return false;
    }
    if (army->units.size() <= 1) {
        error = "units[] remove: removing the army's last unit is refused";
        return false;
    }
    if (target->named_general_pointer != 0) {
        error = "units[] remove: unit '" + target->name +
                "' has a named general attached; removal is refused";
        return false;
    }
    for (const RexFaction& faction : session.state.factions) {
        for (const RexCharacter& character : faction.characters) {
            if (character.bodyguard_pointer != 0 &&
                character.bodyguard_pointer == target->saved_pointer) {
                error = "units[] remove: unit '" + target->name +
                        "' is a character's bodyguard; removal is refused";
                return false;
            }
        }
    }
    const size_t record_start = target->record_start;
    const size_t record_end = target->record_end;
    const uint64_t removed_pointer = target->saved_pointer;
    put_u32(session.data, army->unit_count_offset, army->unit_count - 1);
    if (!splice(session, record_start, record_end - record_start, {}, "unit remove", error)) {
        return false;
    }
    return tune_verification_table(session, kUnitVerificationTable, false, removed_pointer, error);
}

bool apply_settlement_edits(EditSession& session, const JsonValue& edits, std::string& error) {
    const JsonValue* settlements = member(edits, "settlements");
    if (!settlements) return true;
    if (!settlements->is_array()) {
        error = "edits.settlements must be an array";
        return false;
    }
    for (const JsonValue& entry : settlements->items) {
        int64_t index = 0;
        if (!read_int_field(entry, "index", index, error, "settlements[]")) {
            error = "settlements[]: each entry needs an integer 'index'";
            return false;
        }
        RexSettlement* settlement = nullptr;
        if (!find_settlement(session, index, &settlement)) {
            error = "settlements[]: settlement index out of range: " + std::to_string(index);
            return false;
        }
        if (member(entry, "castle")) {
            error = "settlements[]: REX saves have no castle flag (castles are an M2EX concept)";
            return false;
        }
        // Ownership is resolved first: it rewrites the faction settlement
        // pointer lists and therefore invalidates every later offset.
        int64_t owner = 0;
        if (read_int_field(entry, "owner", owner, error, "settlements[]")) {
            if (!apply_settlement_owner_edit(session, index, owner, error)) return false;
        }
        RexSettlement* fresh = nullptr;
        if (!find_settlement(session, index, &fresh)) {
            error = "settlements[]: settlement disappeared after edits";
            return false;
        }
        int64_t population = 0;
        if (read_int_field(entry, "population", population, error, "settlements[]")) {
            if (population < 0 || population > 10'000'000) {
                error = "settlements[]: population out of range";
                return false;
            }
            if (!patch_int(session, fresh->population_offset, int32_t(population),
                           "settlement population", error)) {
                return false;
            }
        }
        int64_t level = 0;
        if (read_int_field(entry, "level", level, error, "settlements[]")) {
            if (level < 0 || level > 5) {
                error = "settlements[]: level must be 0..5";
                return false;
            }
            if (!patch_int(session, fresh->level_offset, int32_t(level), "settlement level",
                           error)) {
                return false;
            }
        }
        const JsonValue* buildings = member(entry, "buildings");
        if (buildings) {
            if (!buildings->is_array()) {
                error = "settlements[].buildings must be an array";
                return false;
            }
            for (const JsonValue& building_entry : buildings->items) {
                const bool remove = read_bool_field(building_entry, "remove", false);
                const std::string name = read_string_field(building_entry, "name");
                int64_t building_ref = -1;
                const bool have_id =
                    read_int_field(building_entry, "id", building_ref, error,
                                   "settlements[].buildings[]");
                if (!error.empty()) return false;
                int64_t new_level = 0;
                const bool have_level =
                    read_int_field(building_entry, "level", new_level, error,
                                   "settlements[].buildings[]");
                if (!error.empty()) return false;
                if (remove) {
                    if (!remove_building_edit(session, index, building_ref, name, have_id, error)) {
                        return false;
                    }
                    continue;
                }
                // Patch an existing building's level, or append a new building
                // when a name that is not present is supplied.
                RexSettlement* current = nullptr;
                if (!find_settlement(session, index, &current)) {
                    error = "settlements[]: settlement disappeared after edits";
                    return false;
                }
                const RexBuilding* target = nullptr;
                if (!name.empty()) {
                    for (const RexBuilding& building : current->buildings) {
                        if (building.name == name) {
                            target = &building;
                            break;
                        }
                    }
                }
                else if (have_id && building_ref >= 0 &&
                         size_t(building_ref) < current->buildings.size()) {
                    target = &current->buildings[size_t(building_ref)];
                }
                if (!target) {
                    if (name.empty()) {
                        error = "settlements[].buildings[]: no building matched (provide 'name', "
                                "or 'id' as the index reported in buildings[])";
                        return false;
                    }
                    if (!have_level) {
                        error = "settlements[].buildings[] add: a 'level' is required for a new "
                                "building";
                        return false;
                    }
                    if (!add_building_edit(session, index, name, new_level, error)) return false;
                    continue;
                }
                if (!have_level) {
                    error = "settlements[].buildings[]: 'level' is required when patching an "
                            "existing building";
                    return false;
                }
                if (new_level < 0 || new_level > 15) {
                    error = "settlements[].buildings[]: level out of range";
                    return false;
                }
                if (!patch_int(session, target->level_offset, int32_t(new_level),
                               "building level", error)) {
                    return false;
                }
            }
        }
    }
    return true;
}

// ---- character / army edits ----------------------------------------------
bool apply_character_edits(EditSession& session, const JsonValue& edits, std::string& error) {
    const JsonValue* characters = member(edits, "characters");
    if (!characters) return true;
    if (!characters->is_array()) {
        error = "edits.characters must be an array";
        return false;
    }
    for (const JsonValue& entry : characters->items) {
        int64_t faction_index = 0;
        int64_t character_index = 0;
        if (!read_int_field(entry, "faction", faction_index, error, "characters[]") ||
            !read_int_field(entry, "index", character_index, error, "characters[]")) {
            error = "characters[]: each entry needs integer 'faction' and 'index'";
            return false;
        }
        RexCharacter* character = nullptr;
        if (!find_character(session, faction_index, character_index, &character)) {
            error = "characters[]: faction/character index out of range";
            return false;
        }
        int64_t age = 0;
        if (read_int_field(entry, "age", age, error, "characters[]")) {
            if (age < 0 || age > 120) {
                error = "characters[]: age out of range 0..120";
                return false;
            }
            if (!patch_int(session, character->age_offset, int32_t(age), "character age", error)) {
                return false;
            }
        }
        int64_t sx = 0;
        int64_t sy = 0;
        if (read_int_field(entry, "sx", sx, error, "characters[]")) {
            if (!read_int_field(entry, "sy", sy, error, "characters[]")) {
                error = "characters[]: 'sx' requires 'sy'";
                return false;
            }
            if (sx < 0 || sy < 0 || sx > 2000 || sy > 2000) {
                error = "characters[]: position out of range";
                return false;
            }
            if (!patch_int(session, character->sx_offset, int32_t(sx), "character position",
                           error) ||
                !patch_int(session, character->sy_offset, int32_t(sy), "character position",
                           error)) {
                return false;
            }
        }
        const JsonValue* traits = member(entry, "traits");
        if (traits) {
            if (!traits->is_array()) {
                error = "characters[].traits must be an array";
                return false;
            }
            for (const JsonValue& trait_entry : traits->items) {
                if (!apply_trait_edit(session, faction_index, character_index, trait_entry, error)) {
                    return false;
                }
            }
        }
        const JsonValue* ancillaries = member(entry, "ancillaries");
        if (ancillaries) {
            if (!ancillaries->is_array()) {
                error = "characters[].ancillaries must be an array";
                return false;
            }
            for (const JsonValue& ancillary_entry : ancillaries->items) {
                if (!apply_ancillary_edit(session, faction_index, character_index, ancillary_entry,
                                          error)) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool apply_army_edits(EditSession& session, const JsonValue& edits, std::string& error) {
    const JsonValue* armies = member(edits, "armies");
    if (!armies) return true;
    if (!armies->is_array()) {
        error = "edits.armies must be an array";
        return false;
    }
    for (const JsonValue& entry : armies->items) {
        int64_t faction_index = 0;
        int64_t army_index = 0;
        if (!read_int_field(entry, "faction", faction_index, error, "armies[]") ||
            !read_int_field(entry, "index", army_index, error, "armies[]")) {
            error = "armies[]: each entry needs integer 'faction' and 'index'";
            return false;
        }
        RexArmy* army = nullptr;
        if (!find_army(session, faction_index, army_index, &army)) {
            error = "armies[]: faction/army index out of range";
            return false;
        }
        const JsonValue* units = member(entry, "units");
        if (!units) continue;
        if (!units->is_array()) {
            error = "armies[].units must be an array";
            return false;
        }
        for (const JsonValue& unit_entry : units->items) {
            const bool remove = read_bool_field(unit_entry, "remove", false);
            const std::string name = read_string_field(unit_entry, "name");
            int64_t unit_ref = -1;
            const bool have_id = read_int_field(unit_entry, "id", unit_ref, error,
                                                "armies[].units[]");
            if (!error.empty()) return false;
            int64_t count = 0;
            const bool have_count = read_int_field(unit_entry, "count", count, error,
                                                   "armies[].units[]");
            if (!error.empty()) return false;
            if (remove) {
                if (!remove_unit_edit(session, faction_index, army_index, unit_ref, name,
                                      have_id, error)) {
                    return false;
                }
                continue;
            }
            // Addressing rules (M2-compatible where possible):
            //   * `id` = the unit slot index reported in unit_details[].id ->
            //     patch that unit's count.
            //   * `name` + `count` -> patch the first unit with that name when
            //     one is present (the old count-by-name behaviour), else append
            //     a new unit of that type.
            //   * `name` + `count` + `add: true` -> always append (an army may
            //     hold several units of the same type).
            //   * `remove: true` -> remove the addressed unit.
            const bool force_add = read_bool_field(unit_entry, "add", false);
            bool patched_by_name = false;
            if (!remove && !have_id && !name.empty() && !force_add) {
                RexArmy* current = nullptr;
                if (!find_army(session, faction_index, army_index, &current)) {
                    error = "armies[]: army disappeared after edits";
                    return false;
                }
                for (const RexUnit& unit : current->units) {
                    if (unit.name != name) continue;
                    if (!have_count) {
                        error = "armies[].units[]: 'count' is required when patching an existing "
                                "unit";
                        return false;
                    }
                    if (!patch_unit_count(session, unit, count, error)) {
                        return false;
                    }
                    patched_by_name = true;
                    break;
                }
                if (patched_by_name) continue;
            }
            if (have_id) {
                RexArmy* current = nullptr;
                if (!find_army(session, faction_index, army_index, &current)) {
                    error = "armies[]: army disappeared after edits";
                    return false;
                }
                if (unit_ref < 0 || size_t(unit_ref) >= current->units.size()) {
                    error = "armies[].units[]: unit slot index out of range";
                    return false;
                }
                if (!have_count) {
                    error = "armies[].units[]: 'count' is required when patching an existing unit";
                    return false;
                }
                if (!patch_unit_count(session, current->units[size_t(unit_ref)], count, error)) {
                    return false;
                }
                continue;
            }
            if (name.empty()) {
                error = "armies[].units[]: provide 'id' (slot index) with 'count' to patch, or "
                        "'name' with 'count' to append a unit";
                return false;
            }
            if (!have_count) {
                error = "armies[].units[] add: a 'count' is required for a new unit";
                return false;
            }
            if (!add_unit_edit(session, faction_index, army_index, name, count, error)) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

bool apply_rex_edit_json(const std::vector<uint8_t>& save, const SaveHeader& header,
                         const std::string& request_json, std::vector<uint8_t>& out,
                         std::string& error) {
    error.clear();
    // V2 (0xEEEE, native-pointer) and V3 (0xEEEF, metadata block + marker bias)
    // are both editable.  Structural edits rebase each shifted marker word to
    // `new_position - header.marker_bias`, so the container and its metadata
    // block are preserved byte-for-byte and the output stays V3 when the input
    // was V3.  Legacy 0xBBFC saves use 32-bit truncated pointers and are not a
    // supported edit base.
    if (header.magic != MAGIC_V2 && header.magic != MAGIC_V3) {
        error = "REX legacy saves (magic 0xBBFC, 32-bit truncated pointers) are not editable; "
                "only the native-pointer containers (V2 0xEEEE, V3 0xEEEF) are supported";
        return false;
    }
    JsonValue request;
    try {
        request = parse_json(request_json);
    }
    catch (const std::exception& exception) {
        error = std::string("invalid JSON: ") + exception.what();
        return false;
    }
    if (!request.is_object()) {
        error = "edit request must be a JSON object";
        return false;
    }
    // Accept either the /api/apply-json body (which wraps the edits in "edits")
    // or a bare edits object.
    const JsonValue* edits = member(request, "edits");
    if (!edits) edits = &request;
    if (!edits->is_object()) {
        error = "'edits' must be a JSON object";
        return false;
    }
    const JsonValue* target = member(*edits, "target");
    if (!target) target = member(request, "target");
    if (target) {
        if (!target->is_string()) {
            error = "'target' must be a string";
            return false;
        }
        if (target->text != "keep" && !target->text.empty()) {
            error = "REX edits keep the source container form (V2 0xEEEE stays V2, V3 0xEEEF "
                    "stays V3); target=" + target->text +
                    " is not supported - use the save tool (to-v2/to-v3) for conversions";
            return false;
        }
    }
    const JsonValue* convert = member(*edits, "convert");
    if (convert) {
        error = "container conversion is not part of the REX edit path; REX edits preserve the "
                "source container (use the save tool to-v2/to-v3 for conversions)";
        return false;
    }

    try {
        RexWorldState state = read_rex_world(save, header);
        if (!state.supported) {
            error = "save is not a supported REX world payload: " + state.unsupported_reason;
            return false;
        }
        EditSession session;
        session.data = save;
        session.header = header;
        session.state = std::move(state);

        if (!apply_header_edits(session, *edits, error)) return false;
        if (!apply_faction_edits(session, *edits, error)) return false;
        if (!apply_settlement_edits(session, *edits, error)) return false;
        if (!apply_character_edits(session, *edits, error)) return false;
        if (!apply_army_edits(session, *edits, error)) return false;

        if (!session.reparse(error)) return false;
        out = std::move(session.data);
        return true;
    }
    catch (const std::exception& exception) {
        error = std::string("edit failed: ") + exception.what();
        return false;
    }
}

}  // namespace savedit
