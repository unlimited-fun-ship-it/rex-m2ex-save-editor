#include "world_rex.hpp"

#include "campaign.hpp"    // DataOptions (additive name-resolution overlay)
#include "data_files.hpp"  // shared export_descr_* / descr_sm_factions tables

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace savedit {
namespace {

// ---- wire constants -------------------------------------------------------
// REX manager end-magics and record sentinels (src/game_rtw/*.cpp).  They are
// plain card32 values written by the engine, used here only as structural
// evidence for blocks whose interior this parser does not transcribe.
constexpr uint32_t SETTLEMENT_MANAGER_SAVE_END = 0xFCFCACACu;
constexpr uint32_t SETTLEMENT_SAVE_END = 0xFCFCFCFCu;
constexpr uint32_t PORT_MANAGER_SAVE_END = 0xFEBAABACu;
constexpr uint32_t FORT_MANAGER_SAVE_END = 0x28236135u;
constexpr uint32_t WATCHTOWER_MANAGER_SAVE_END = 0xAD21712Cu;

// Script::Persist trailer framing ('CST1'/'CSTe', 'SPR1'/'SPRe'),
// src/game/scripting/Persist.h.
constexpr uint32_t TRAILER_MAGIC = 0x31545343u;
constexpr uint32_t TRAILER_END_MAGIC = 0x65545343u;
constexpr uint32_t SCRIPT_BLOCK_MAGIC = 0x31525053u;
constexpr uint32_t SCRIPT_BLOCK_END_MAGIC = 0x65525053u;

// Optional religion-unrest runtime-overrides block inside the trailer body,
// after the script end magic (v1, src/game/religion_unrest_config.cpp).  The
// engine's card32 constant is 0x52554346 ('RUCF' big-endian); written as a
// little-endian card32 the bytes on disk are "FCUR", exactly like the 'CST1'
// trailer magic below.
constexpr uint32_t RUCF_MAGIC = 0x52554346u;
constexpr uint16_t RUCF_VERSION = 1;

// WORD sizes of the fixed structures this parser walks.  All of them come from
// the engine's own save/load pairs; see docs/saveformat/rex-world-v35.md and the
// comments on each section below.
constexpr size_t NUM_FACTION_SCORE_CATEGORIES = 4;
constexpr size_t NUM_ATTRIBUTE_TYPES = 113;   // ATTRIBUTE_TYPE terminator COUNT
constexpr size_t NUM_ANCILLARY_UNIT_TYPES = 5;
constexpr size_t ECONOMICS_DATA_BYTES = (10 + 12) * 4;  // 10 income + 12 expenditure int32

struct RexParseError : public std::runtime_error {
    explicit RexParseError(const std::string& message) : std::runtime_error(message) {}
};

uint16_t read_u16_at(const std::vector<uint8_t>& data, size_t pos) {
    if (pos + 2 > data.size()) return 0;
    return uint16_t(uint16_t(data[pos]) | (uint16_t(data[pos + 1]) << 8));
}

uint32_t read_u32_at(const std::vector<uint8_t>& data, size_t pos) {
    if (pos + 4 > data.size()) throw RexParseError("read past end of file");
    return uint32_t(data[pos]) | (uint32_t(data[pos + 1]) << 8) | (uint32_t(data[pos + 2]) << 16) |
           (uint32_t(data[pos + 3]) << 24);
}

int32_t read_i32_at(const std::vector<uint8_t>& data, size_t pos) {
    return int32_t(read_u32_at(data, pos));
}

// A structural integrity marker word stores the absolute position of the word
// itself.  Converter-produced V3 saves shift the payload by the metadata block
// length without rewriting those words, so the bias must be added before the
// self-reference test (the engine's loader does the same).
bool is_marker_word(const std::vector<uint8_t>& data, size_t pos, int32_t bias) {
    if (pos + 4 > data.size()) return false;
    return int64_t(read_u32_at(data, pos)) + bias == int64_t(pos);
}

std::string hex_offset(size_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

const char* winter_spring_summer_autumn(uint32_t season_code) {
    switch (season_code) {
    case 0: return "winter";
    case 1: return "spring";
    case 2: return "summer";
    case 3: return "autumn";
    default: return "unknown";
    }
}

const char* character_kind(uint32_t type) {
    switch (type) {
    case 0: return "spy";
    case 1: return "assassin";
    case 2: return "diplomat";
    case 3: return "admiral";
    case 4: return "general";
    case 5: return "named_character";
    default: return "unknown";
    }
}

std::string json_escape(const std::string& text) {
    std::string out;
    for (char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += ' ';
            }
            else {
                out += c;
            }
            break;
        }
    }
    return out;
}

std::string json_string(const std::string& text) { return "\"" + json_escape(text) + "\""; }

// ---- container-aware reader ----------------------------------------------
// REX integrity markers are single absolute card32 offsets, so every position
// in this parser is an absolute file offset and a marker is valid exactly when
// its value equals its own offset.
class Walker {
public:
    Walker(const std::vector<uint8_t>& data, size_t pos, RexWorldState& state, int32_t marker_bias)
        : data_(data), pos_(pos), state_(state), limit_(data.size()), bias_(marker_bias) {}

    size_t pos() const { return pos_; }
    void set_limit(size_t limit) { limit_ = limit; }
    void seek(size_t pos) {
        if (pos > data_.size()) throw RexParseError("seek past end of file");
        pos_ = pos;
    }
    size_t size() const { return data_.size(); }
    const std::vector<uint8_t>& data() const { return data_; }

    void require(size_t bytes, const char* what) const {
        if (pos_ + bytes > data_.size()) {
            std::ostringstream out;
            out << "truncated save reading " << what << " at offset " << pos_ << " (" << bytes
                << " byte(s), file size " << data_.size() << ")";
            throw RexParseError(out.str());
        }
    }

    uint8_t u8() {
        require(1, "u8");
        return data_[pos_++];
    }
    int8_t i8() { return int8_t(u8()); }
    uint16_t u16() {
        require(2, "u16");
        const uint16_t v = uint16_t(data_[pos_]) | uint16_t(uint16_t(data_[pos_ + 1]) << 8);
        pos_ += 2;
        return v;
    }
    int16_t i16() { return int16_t(u16()); }
    uint32_t u32() {
        require(4, "u32");
        const uint32_t v = read_u32_at(data_, pos_);
        pos_ += 4;
        return v;
    }
    int32_t i32() { return int32_t(u32()); }
    uint64_t u64() {
        require(8, "u64");
        const uint64_t low = read_u32_at(data_, pos_);
        const uint64_t high = read_u32_at(data_, pos_ + 4);
        pos_ += 8;
        return low | (high << 32);
    }
    float f32() {
        const uint32_t bits = u32();
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    bool boolean() { return u8() != 0; }

    // Saved pointer, V2 saves are written with the 8-byte native pointer width
    // (0xEEEE magic).  This parser only accepts REX V2 payloads with WORLD 35.
    uint64_t pointer() { return u64(); }

    // RESOURCE_ID::write/read: card16 byte count including the trailing NUL
    // (0 = unset), followed by that many bytes.
    std::string resource_id() {
        const uint16_t count = u16();
        if (count == 0) return {};
        require(count, "RESOURCE_ID");
        size_t length = count;
        for (size_t i = 0; i < count; ++i) {
            if (data_[pos_ + i] == 0) {
                length = i;
                break;
            }
        }
        std::string out(reinterpret_cast<const char*>(&data_[pos_]), length);
        pos_ += count;
        return out;
    }

    // write_unistring/read_unistring: card16 UTF-16 code-unit count + units.
    std::string unistring() {
        const uint16_t units = u16();
        require(size_t(units) * 2, "unistring");
        std::string out;
        out.reserve(units);
        for (size_t i = 0; i < units; ++i) {
            const uint32_t unit = uint32_t(data_[pos_ + i * 2]) | (uint32_t(data_[pos_ + i * 2 + 1]) << 8);
            if (unit < 0x80) {
                out.push_back(char(unit));
            }
            else if (unit < 0x800) {
                out.push_back(char(0xC0 | (unit >> 6)));
                out.push_back(char(0x80 | (unit & 0x3F)));
            }
            else {
                out.push_back(char(0xE0 | (unit >> 12)));
                out.push_back(char(0x80 | ((unit >> 6) & 0x3F)));
                out.push_back(char(0x80 | (unit & 0x3F)));
            }
        }
        pos_ += size_t(units) * 2;
        return out;
    }

    void skip(size_t bytes) {
        require(bytes, "byte block");
        pos_ += bytes;
    }

    // ---- integrity markers ------------------------------------------------
    // The engine writes card32(file.tell()) before a block and validates it on
    // read.  A mismatch is a desync: report the exact offset and stop.
    size_t marker(const std::string& section) {
        const size_t offset = pos_;
        const uint32_t declared = u32();
        RexMarkerCheck check;
        check.offset = offset;
        check.declared = declared;
        check.section = section;
        check.ok = (int64_t(declared) + bias_ == int64_t(offset));
        state_.markers.push_back(check);
        if (!check.ok) {
            ++state_.marker_failures;
            std::ostringstream out;
            out << "integrity marker desync in " << section << " at offset " << offset
                << " (0x" << std::hex << offset << std::dec << "): stored value " << declared
                << " != marker position";
            throw RexParseError(out.str());
        }
        ++state_.marker_checks;
        return offset;
    }

    void begin_section(const std::string& name) {
        RexSectionRange section;
        section.name = name;
        section.start = pos_;
        state_.sections.push_back(section);
    }
    void end_section() {
        if (!state_.sections.empty()) state_.sections.back().end = pos_;
    }
    void opaque(const std::string& name, size_t start, size_t end, const std::string& reason) {
        RexOpaqueBlock block;
        block.name = name;
        block.start = start;
        block.end = end;
        block.reason = reason;
        state_.opaque_blocks.push_back(block);
        if (end > data_.size() || start > end) {
            std::ostringstream out;
            out << "internal parser error: opaque block " << name << " [" << start << "," << end
                << ") outside the file";
            throw RexParseError(out.str());
        }
    }

    // First self-referential card32 at or after `from`: a structural integrity
    // marker written by the engine.  Used only to BOUND blocks whose interior is
    // opaque to this parser; every consumer still validates the found marker
    // against the surrounding known layout.
    size_t next_marker_from(size_t from) const {
        for (size_t p = from; p + 4 <= limit_ && p + 4 <= data_.size(); ++p) {
            if (int64_t(read_u32_at(data_, p)) + bias_ == int64_t(p)) return p;
        }
        return limit_ <= data_.size() ? limit_ : data_.size();
    }

    // Number of self-referential card32 words in [start, end).  False positives
    // are ~2^-32 per byte offset, so this is the engine's own marker count.
    static size_t marker_census(const std::vector<uint8_t>& data, size_t start, size_t end,
                                int32_t bias) {
        size_t count = 0;
        for (size_t p = start; p + 4 <= end; ++p) {
            if (int64_t(read_u32_at(data, p)) + bias == int64_t(p)) ++count;
        }
        return count;
    }
    size_t marker_census(size_t start, size_t end) const { return marker_census(data_, start, end, bias_); }

private:
    const std::vector<uint8_t>& data_;
    size_t pos_;
    RexWorldState& state_;
    size_t limit_ = 0;
    // Converter-produced V3 saves insert a metadata block ahead of the untouched
    // world payload, so the payload's stored absolute markers carry a bias equal
    // to the block length (the engine applies the same bias while loading).
    int32_t bias_ = 0;
};

// ---- trailer --------------------------------------------------------------
// Script::Persist::writeTrailer (src/game/scripting/Persist.cpp):
//   card32 'CST1'; card32 bodyBytes; <body: five verification tables,
//   card32 characterRecordFloor, script block>; card32 'CSTe'.
// Each verification table is card32 count + count * { ptr item; card32 reused;
// card32 slot } (16 bytes per entry).  The script block is fully framed with its
// own magic/version/payload length, so the trailer body is skippable.
bool parse_trailer_tables(const std::vector<uint8_t>& data, size_t& pos, size_t end, uint32_t& count,
                          const char* what) {
    if (pos + 4 > end) return false;
    count = read_u32_at(data, pos);
    pos += 4;
    if (count > 1'000'000u) return false;
    const size_t bytes = size_t(count) * 16;
    if (pos + bytes > end) return false;
    (void)what;
    pos += bytes;
    return true;
}

bool try_parse_trailer(const std::vector<uint8_t>& data, size_t start, RexTrailer& trailer) {
    trailer = RexTrailer();
    if (start + 8 > data.size()) return false;
    if (read_u32_at(data, start) != TRAILER_MAGIC) return false;
    const uint32_t body_bytes = read_u32_at(data, start + 4);
    const size_t body_start = start + 8;
    const size_t body_end = body_start + size_t(body_bytes);
    if (body_end + 4 > data.size() || body_end < body_start) return false;

    size_t pos = body_start;
    uint32_t counts[5] = {0, 0, 0, 0, 0};
    const char* names[5] = {"unit", "army", "building", "character", "settlement"};
    for (int i = 0; i < 5; ++i) {
        if (!parse_trailer_tables(data, pos, body_end, counts[i], names[i])) return false;
    }
    if (pos + 4 > body_end) return false;
    const uint32_t floor = read_u32_at(data, pos);
    pos += 4;
    if (pos + 4 > body_end || read_u32_at(data, pos) != SCRIPT_BLOCK_MAGIC) return false;
    const size_t script_start = pos;
    pos += 4;
    if (pos + 4 > body_end) return false;
    const uint32_t script_version = read_u32_at(data, pos);
    pos += 4;
    if (script_version < 1 || script_version > 1000) return false;
    if (pos + 4 > body_end) return false;
    const uint32_t payload_bytes = read_u32_at(data, pos);
    pos += 4;
    if (pos + 4 > body_end) return false;
    const uint32_t flags = read_u32_at(data, pos);
    pos += 4;
    if (pos + 4 > body_end) return false;
    const uint32_t rng_bytes = read_u32_at(data, pos);
    pos += 4;
    if (rng_bytes > 64 && rng_bytes != 0xFFFFFFFFu) return false;
    if (pos + rng_bytes > body_end) return false;
    pos += rng_bytes;
    if (pos + 4 > body_end) return false;
    const uint32_t vm_count = read_u32_at(data, pos);
    pos += 4;
    if (vm_count > 2) return false;
    for (uint32_t vm = 0; vm < vm_count; ++vm) {
        if (pos + 8 > body_end) return false;
        pos += 4;  // card8 vmKind + 3 pad
        if (pos + 4 > body_end) return false;
        const uint32_t ns_count = read_u32_at(data, pos);
        pos += 4;
        if (ns_count > 4096) return false;
        for (uint32_t ns = 0; ns < ns_count; ++ns) {
            if (pos + 4 > body_end) return false;
            const uint32_t name_len = read_u32_at(data, pos);
            pos += 4;
            if (name_len > 1024 || pos + name_len > body_end) return false;
            pos += name_len;
            if (pos + 4 > body_end) return false;
            const uint32_t pay_len = read_u32_at(data, pos);
            pos += 4;
            if (pay_len > (16u << 20) || pos + pay_len > body_end) return false;
            pos += pay_len;
        }
    }
    if (pos + 4 > body_end) return false;
    const uint32_t file_count = read_u32_at(data, pos);
    pos += 4;
    if (file_count > 4096) return false;
    for (uint32_t f = 0; f < file_count; ++f) {
        if (pos + 4 > body_end) return false;
        const uint32_t name_len = read_u32_at(data, pos);
        pos += 4;
        if (name_len > 1024 || pos + name_len > body_end) return false;
        pos += name_len;
        if (pos + 4 > body_end) return false;
        const uint32_t byte_len = read_u32_at(data, pos);
        pos += 4;
        if (byte_len > (64u << 20) || pos + byte_len > body_end) return false;
        pos += byte_len;
    }
    if (pos + 4 > body_end) return false;
    const uint32_t script_end_magic = read_u32_at(data, pos);
    pos += 4;
    if (script_end_magic != SCRIPT_BLOCK_END_MAGIC) return false;
    // The current build may append the optional 'RUCF' block after the script
    // block; it is fully framed (magic + version + payload length) and must end
    // exactly at the trailer body end.  A save without it ends here.
    bool body_consumed = (pos == body_end);
    bool rucf_present = false;
    uint32_t rucf_payload_bytes = 0;
    if (!body_consumed && pos + 10 <= body_end && read_u32_at(data, pos) == RUCF_MAGIC) {
        const uint16_t rucf_version = read_u16_at(data, pos + 4);
        const uint32_t rucf_payload = read_u32_at(data, pos + 6);
        if (rucf_version != RUCF_VERSION) return false;
        if (uint64_t(pos) + 10u + uint64_t(rucf_payload) != uint64_t(body_end)) return false;
        rucf_present = true;
        rucf_payload_bytes = rucf_payload;
        body_consumed = true;
    }
    if (!body_consumed) return false;
    if (body_end + 4 > data.size()) return false;
    if (read_u32_at(data, body_end) != TRAILER_END_MAGIC) return false;

    trailer.present = true;
    trailer.start = start;
    trailer.end = body_end + 4;
    trailer.declared_body_bytes = body_bytes;
    trailer.end_magic_ok = true;
    trailer.ends_at_eof = (trailer.end == data.size());
    trailer.unit_table = counts[0];
    trailer.army_table = counts[1];
    trailer.building_table = counts[2];
    trailer.character_table = counts[3];
    trailer.settlement_table = counts[4];
    trailer.character_record_floor = floor;
    trailer.script_block_start = script_start;
    trailer.script_block_version = script_version;
    trailer.script_payload_bytes = payload_bytes;
    trailer.script_flags = flags;
    trailer.script_rng_bytes = rng_bytes;
    trailer.script_vm_count = vm_count;
    trailer.script_file_count = file_count;
    trailer.script_end_magic_ok = true;
    trailer.rucf_present = rucf_present;
    trailer.rucf_payload_bytes = rucf_payload_bytes;
    return true;
}

// Locates and validates the campaign trailer (WORLD >= 33).  The trailer is the
// only structurally framed part of the file and gives the world payload's exact
// end, which the forward walk needs for its final section.
RexTrailer find_trailer(const std::vector<uint8_t>& data, size_t world_start) {
    for (size_t pos = world_start; pos + 8 <= data.size(); ++pos) {
        if (read_u32_at(data, pos) != TRAILER_MAGIC) continue;
        RexTrailer trailer;
        if (try_parse_trailer(data, pos, trailer)) return trailer;
    }
    return RexTrailer();
}

// ---- world payload parser -------------------------------------------------
class WorldParser {
public:
    WorldParser(const std::vector<uint8_t>& data, const SaveHeader& header, RexWorldState& state)
        : w_(data, header.world_start, state, header.marker_bias), header_(header), state_(state),
          data_(data) {
        const uint32_t world_ver = header.version_of("WORLD");
        state.world_version = world_ver != 0 ? world_ver : header.world_version;
        state.world_start = header.world_start;
        state.marker_bias = header.marker_bias;
        state.file_magic = header.magic;
    }

    void run() {
        if (header_.magic != MAGIC_V2 && header_.magic != MAGIC_V3) {
            throw RexParseError("REX payload parser requires the native-pointer save format "
                             "(magic 0xEEEE) or its V3 metadata-block form (0xEEEF); this file uses " +
                             hex_offset(header_.magic));
        }
        if (state_.world_version < 35 || state_.world_version > 38) {
            throw RexParseError("REX WORLD version " + std::to_string(state_.world_version) +
                             " is not implemented (this parser covers WORLD 35..38 from the engine's "
                             "version gates); refusing to guess");
        }
        // Every subsystem the walk depends on is checked against the versions whose
        // save/load path was transcribed from the target engine.  A class bumped past
        // its known range is refused rather than walked with a stale layout; classes
        // held inside an opaque, marker-bounded block (AI, fog of war, queues, the
        // settlement tail) are reported by record_class_versions() but not gated.
        require_range("WORLD_MAP_PARAMETERS", 3, 4);
        require_range("MAP_REGIONS", 7, 7);
        require_range("CALENDER", 4, 4);
        require_range("STRATEGY_MAP", 7, 7);
        require_range("EVENT_MANAGER", 3, 4);
        require_range("RESOURCE_MANAGER", 3, 3);
        require_range("LANDMARK_MANAGER", 2, 3);
        require_range("ROAD_MANAGER", 2, 3);
        require_range("FACTION", 28, 29);
        require_range("SETTLEMENT", 12, 14);
        require_range("CHARACTER", 8, 8);
        require_range("CHARACTER_RECORD", 19, 20);
        require_range("ARMY", 4, 6);
        require_range("UNIT", 5, 7);
        require_range("SETTLEMENT_MECHANICS_STATS", 5, 7);
        require_range("BUILDING", 2, 2);
        require_range("FACTION_ECONOMICS", 1, 1);
        require_range("ECONOMICS_DATA", 3, 3);
        record_class_versions();
        trailer_ = find_trailer(data_, header_.world_start);
        if (!trailer_.present) {
            throw RexParseError("no valid campaign trailer ('CST1' ... 'CSTe') found; the WORLD>=33 "
                             "payload end cannot be determined without it");
        }
        if (!trailer_.ends_at_eof) {
            state_.warnings.push_back("campaign trailer ends at " + hex_offset(trailer_.end) +
                                      " but the file is " + hex_offset(data_.size()) +
                                      " bytes; trailing bytes are not part of the save stream");
        }
        state_.trailer = trailer_;
        state_.world_end = trailer_.start;
        w_.set_limit(trailer_.start);

        // Independent marker census over the world payload (the engine's own
        // self-check: a marker word is valid exactly when it equals its offset).
        state_.marker_scan_count =
            Walker::marker_census(data_, header_.world_start, trailer_.start, header_.marker_bias);

        w_.begin_section("world");
        w_.marker("world.begin");
        parse_params();
        parse_players_and_hotseat();
        parse_parameters_block();
        parse_world_map();
        parse_campaign_map();
        parse_managers();
        parse_settlement_managers();
        resolve_settlements();
        parse_tail();
        w_.end_section();
        resolve_owners_and_checks();

        if (state_.factions.size() != size_t(state_.faction_slots)) {
            std::ostringstream out;
            out << "faction block walk found " << state_.factions.size() << " faction record(s) but the "
                << "save declares " << state_.faction_slots;
            throw RexParseError(out.str());
        }
        state_.supported = true;
    }

private:
    // Refuses a subsystem version outside the range whose save/load layout this
    // parser actually transcribed.  The engine bumps each class independently of
    // WORLD, so this is a per-class gate, not a WORLD-version matrix.
    uint32_t require_range(const char* name, uint32_t min_version, uint32_t max_version) const {
        const uint32_t version = header_.version_of(name);
        if (version < min_version || version > max_version) {
            std::ostringstream out;
            out << "REX " << name << " version " << version << " is not supported (this parser covers ";
            if (min_version == max_version) out << min_version;
            else out << min_version << ".." << max_version;
            out << "); refusing to guess";
            throw RexParseError(out.str());
        }
        return version;
    }

    // Registry entries the report/tests use as evidence.  Includes classes whose
    // blocks stay opaque so a reader can see the full current version set.
    void record_class_versions() {
        static const char* const names[] = {
            "WORLD", "WORLD_MAP_PARAMETERS", "MAP_REGIONS", "CALENDER", "STRATEGY_MAP",
            "EVENT_MANAGER", "RESOURCE_MANAGER", "LANDMARK_MANAGER", "ROAD_MANAGER",
            "FACTION", "SETTLEMENT", "CHARACTER", "CHARACTER_RECORD", "ARMY", "UNIT",
            "RECRUITMENT_ITEM", "SETTLEMENT_MECHANICS_STATS", "BUILDING",
            "FACTION_ECONOMICS", "ECONOMICS_DATA", "AI_SENATE_FACTION", "FOG_OF_WAR_TABLE",
        };
        state_.class_versions.clear();
        for (const char* name : names) {
            const uint32_t version = header_.version_of(name);
            if (version != 0) state_.class_versions.emplace_back(name, version);
        }
        if (state_.class_versions.empty() || state_.class_versions.front().first != "WORLD") {
            state_.class_versions.insert(state_.class_versions.begin(), {"WORLD", state_.world_version});
        }
    }

    struct CharacterRecordSummary {
        size_t record_offset = 0;
        size_t record_end = 0;
        uint64_t character_pointer = 0;
        uint32_t unique_id = 0;
        int32_t name_index = -1;
        int32_t surname_index = -1;
        std::string name_label;
        std::string surname_label;
        int32_t age = 0;
        size_t age_offset = 0;
        int32_t kills = 0;
        size_t trait_count_offset = 0;
        size_t ancillary_count_offset = 0;
        std::vector<RexTrait> traits;
        std::vector<RexAncillary> ancillaries;
        bool is_alive = false;
        bool is_male = false;
        bool is_child = false;
        bool is_faction_leader = false;
        bool is_faction_heir = false;
    };
    std::vector<CharacterRecordSummary> record_summaries_;
    std::vector<uint8_t> faction_types_seen_ = std::vector<uint8_t>(64, 0);
    uint32_t settlements_unresolved_ = 0;

    // (1) WORLD_MAP_PARAMETERS::save_params: two unistrings, and (v4) the
    // land-bridges on/off byte.
    void parse_params() {
        w_.begin_section("world_map_params");
        w_.unistring();  // m_directory
        w_.unistring();  // m_campaign
        state_.map_params_version = header_.version_of("WORLD_MAP_PARAMETERS");
        if (state_.map_params_version >= 4) {
            state_.land_bridges_offset = w_.pos();
            state_.land_bridges = w_.boolean();
        }
        w_.end_section();
        w_.marker("world_map_params.end");
    }

    // (2) hotseat/player block.  The per-faction difficulty array length is
    // num_factions() at save time; the save does not store it, so resolve it by
    // requiring the marker that follows the whole block to land exactly where the
    // engine put it (trying each plausible faction count).
    void parse_players_and_hotseat() {
        w_.begin_section("players");
        const size_t block_start = w_.pos();
        state_.num_human_players = w_.u32();
        if (state_.num_human_players > 64) throw RexParseError("implausible num_human_players");
        state_.players.clear();
        for (uint32_t i = 0; i < state_.num_human_players; ++i) {
            RexPlayerData player;
            player.in_battle = w_.boolean();
            player.completed_phase = w_.boolean();
            player.autoresolve_chosen = w_.boolean();
            player.autoresolve = w_.boolean();
            player.faction_type = w_.i32();
            state_.players.push_back(player);
        }
        state_.human_faction_mask = read_faction_mask();
        state_.turn_faction_pointer = w_.pointer();
        state_.turn_faction_index = w_.u32();
        state_.playable_faction_mask = read_faction_mask();
        state_.present_faction_mask = read_faction_mask();

        size_t chosen = 0;
        size_t chosen_end = 0;
        size_t chosen_tick_offset = 0;
        std::vector<uint32_t> chosen_campaign;
        std::vector<uint32_t> chosen_battle;
        std::string chosen_file_name;
        for (size_t nf = 1; nf <= 64; ++nf) {
            Walker probe(data_, w_.pos(), state_, state_.marker_bias);
            bool ok = true;
            try {
                std::vector<uint32_t> campaign;
                std::vector<uint32_t> battle;
                for (size_t i = 0; i < nf; ++i) {
                    campaign.push_back(probe.u32());
                    battle.push_back(probe.u32());
                }
                const size_t tick_offset = probe.pos();
                const uint32_t tick = probe.u32();
                const std::string file_name = probe.unistring();
                const size_t marker_pos = probe.pos();
                if (!is_marker_word(data_, marker_pos, state_.marker_bias)) continue;
                chosen = nf;
                chosen_end = marker_pos;
                chosen_tick_offset = tick_offset;
                chosen_campaign = std::move(campaign);
                chosen_battle = std::move(battle);
                chosen_file_name = file_name;
                (void)tick;
                break;
            }
            catch (const RexParseError&) {
                ok = false;
            }
            (void)ok;
        }
        if (chosen == 0) {
            throw RexParseError("cannot resolve the saved faction count: no candidate count makes the "
                             "hotseat block end on an integrity marker");
        }
        state_.campaign_difficulties = std::move(chosen_campaign);
        state_.battle_difficulties = std::move(chosen_battle);
        state_.file_name = chosen_file_name;
        state_.strat_tick_count = read_u32_at(data_, chosen_tick_offset);
        w_.seek(chosen_end);
        w_.end_section();
        w_.marker("players.end");
        (void)block_start;
    }

    std::vector<uint32_t> read_faction_mask() {
        // FACTION_MASK (WORLD >= 27): card32 word count followed by that many words.
        const uint32_t words = w_.u32();
        if (words > 64) throw RexParseError("implausible FACTION_MASK word count");
        std::vector<uint32_t> out;
        for (uint32_t i = 0; i < words; ++i) out.push_back(w_.u32());
        return out;
    }

    // (3) parameters block: fog, calendar, RAND state, campaign switches,
    // multipliers.  Everything here is fixed width; the offsets are the edit
    // targets for turn/year/season and the campaign multipliers.
    void parse_parameters_block() {
        w_.begin_section("parameters");
        state_.fog_of_war = w_.boolean();
        state_.turn_number_offset = w_.pos();
        state_.turn_number = w_.u32();
        parse_calender();
        state_.rand_state_offset = w_.pos();
        state_.rand_state = w_.u64();
        state_.marian_reforms = w_.boolean();
        state_.marian_reforms_disabled = w_.boolean();
        state_.rebelling_characters = w_.boolean();
        state_.gladiator_uprising_disabled = w_.boolean();
        state_.night_battles_enabled = w_.boolean();
        state_.brigand_spawn_rate = w_.f32();
        state_.pirate_spawn_rate = w_.f32();
        state_.free_upkeep_forts = w_.u32();
        state_.free_upkeep_forts_permanent = w_.u32();
        state_.unit_upkeep_multiplier = w_.f32();
        state_.unit_cost_multiplier = w_.f32();
        state_.building_cost_multiplier = w_.f32();
        state_.romano_british_have_emerged = w_.boolean();
        state_.show_date_as_turns_remaining = w_.boolean();
        state_.first_time_call_offset = w_.pos();
        state_.first_time_call = w_.boolean();
        // WORLD v37: the observer's held turn start.
        if (state_.world_version >= 37) {
            state_.turn_start_pending_offset = w_.pos();
            state_.turn_start_pending = w_.boolean();
            state_.turn_start_pending_first = w_.boolean();
        }
        // WORLD v38: the log of settlements taken (SETTLEMENT_TAKEN_RECORD):
        //   card32 turn, int32 year, UNI_STRING settlement, int32 new owner,
        //   int32 previous owner, card8 how.
        if (state_.world_version >= 38) {
            state_.settlements_taken_offset = w_.pos();
            const uint32_t taken = w_.u32();
            if (taken > 1'000'000) throw RexParseError("implausible settlements-taken log length");
            for (uint32_t i = 0; i < taken; ++i) {
                w_.u32();       // m_turn
                w_.i32();       // m_year
                w_.unistring(); // m_settlement
                w_.i32();       // m_new_owner (FACTION_TYPE)
                w_.i32();       // m_previous_owner (FACTION_TYPE)
                w_.u8();        // m_how (SETTLEMENT_TAKEN_RECORD::HOW)
            }
            state_.settlements_taken_count = taken;
        }
        w_.end_section();
        w_.marker("parameters.end");
    }

    // CALENDER::operator<< (CALENDER version 4).  STRATEGY_DATE is int32 year +
    // card32 season wire code; BATTLE_TIME is int32 day + float32 time; VECTOR_3
    // is three floats; DAYTIME is an int32 enum.
    void parse_calender() {
        w_.begin_section("calender");
        state_.year_offset = w_.pos();
        state_.year = w_.i32();
        state_.season_offset = w_.pos();
        state_.season = int32_t(w_.u32());
        w_.i32();  // campaign start year
        w_.u32();  // campaign start season
        w_.i32();  // campaign end year
        w_.u32();  // campaign end season
        w_.i32();
        w_.f32();  // battle time
        w_.i32();
        w_.f32();  // battle end time
        w_.u32();  // rough daytime
        w_.f32();  // last daytime angle
        w_.f32();  // next daytime angle
        w_.f32();  // current moon angle
        w_.u8();   // current moon phase
        w_.skip(12);  // current moon position (3 floats)
        w_.f32();  // moon radius
        w_.f32();  // current sun angle
        w_.skip(12);  // current sun position
        w_.f32();  // sun radius
        w_.f32();  // latitude
        state_.turns_per_year_offset = w_.pos();
        state_.turns_per_year = w_.u32();
        if (state_.turns_per_year < 1 || state_.turns_per_year > 32) {
            throw RexParseError("implausible turns_per_year in the calendar");
        }
        state_.turn_in_year_offset = w_.pos();
        state_.turn_in_year = w_.i32();
        state_.season_sequence.clear();
        for (uint32_t i = 0; i < state_.turns_per_year; ++i) {
            state_.season_sequence.push_back(w_.u32());
        }
        w_.end_section();
    }

    // (4) WORLD_MAP::save_world_map: card32 streamed-tile count, 16-byte
    // STREAMING_GAME_TILE records, then the regions with their frontier roads.
    void parse_world_map() {
        w_.begin_section("world_map");
        state_.world_map_start = w_.pos();
        state_.world_map_streamed_tiles = w_.u32();
        if (state_.world_map_streamed_tiles > 1'000'000) {
            throw RexParseError("implausible streamed tile count in the world map");
        }
        w_.skip(size_t(state_.world_map_streamed_tiles) * 16);
        state_.world_map_regions = w_.u32();
        if (state_.world_map_regions > 100'000) throw RexParseError("implausible region count");
        const uint32_t map_regions_version = header_.version_of("MAP_REGIONS");
        for (uint32_t r = 0; r < state_.world_map_regions; ++r) {
            w_.u8();   // road_level
            w_.u32();  // farming_level
            w_.u32();  // harvest status
            w_.u32();  // famine threat
            w_.pointer();  // internal ROAD*
            const uint8_t devastated = w_.u8();
            w_.skip(size_t(devastated) * 4);
            if (map_regions_version >= 6) {
                const uint32_t beliefs = w_.u32();
                if (beliefs > 256) throw RexParseError("implausible belief count in a region");
                w_.skip(size_t(beliefs) * 4);
            }
            w_.skip(8);  // prior official religion (COMMITMENT: 2 int32)
            w_.skip(8);  // official religion
            if (map_regions_version >= 7) w_.unistring();  // custom name override
            const uint32_t frontiers = w_.u32();
            if (frontiers > 100'000) throw RexParseError("implausible frontier count");
            w_.skip(size_t(frontiers) * 8);  // frontier.road saved pointers
        }
        state_.world_map_end = w_.pos();
        w_.end_section();
    }

    // (5) STRATEGY_MAP::save_campaign_map.
    void parse_campaign_map() {
        w_.begin_section("campaign_map");
        state_.campaign_map_start = w_.pos();
        w_.skip(8);   // camera STRATEGY_MAP_POSITION
        w_.f32();     // yaw
        w_.f32();     // pitch
        w_.f32();     // zoom
        if (w_.boolean()) {
            w_.i32();  // conflict type
            w_.boolean();  // night battle
            w_.pointer();
            w_.pointer();  // both armies
        }
        if (w_.boolean()) {
            w_.pointer();
            w_.pointer();
            w_.pointer();
            w_.i32();      // reason
            w_.boolean();  // horde
            w_.boolean();  // display scroll
            w_.f32();      // loot proportion
        }
        const uint32_t pending = w_.u32();
        if (pending > 10'000) throw RexParseError("implausible pending capture choice count");
        for (uint32_t i = 0; i < pending; ++i) {
            w_.pointer();
            w_.pointer();
            w_.pointer();
            w_.i32();
            w_.boolean();
            w_.boolean();
            w_.f32();
        }
        state_.campaign_map_end = w_.pos();
        w_.end_section();
        w_.marker("campaign_map.end");
    }

    // (6) managers: EVENT_MANAGER, RESOURCE_MANAGER, LANDMARK_MANAGER,
    // ROAD_MANAGER and DIPLOMACY_MANAGER, in WORLD::save order.
    void parse_managers() {
        w_.begin_section("managers");
        state_.managers_start = w_.pos();
        const uint32_t event_version = header_.version_of("EVENT_MANAGER");
        if (event_version < 3) {
            throw RexParseError("EVENT_MANAGER version below 3 is not supported by this parser");
        }
        state_.manager_event_count = w_.u32();
        if (state_.manager_event_count > 100'000) throw RexParseError("implausible event count");
        for (uint32_t i = 0; i < state_.manager_event_count; ++i) {
            w_.resource_id();  // category
            w_.resource_id();  // type
            w_.skip(8);        // STRATEGY_DATE
            const uint32_t positions = w_.u32();
            if (positions > 10'000) throw RexParseError("implausible event position count");
            w_.skip(size_t(positions) * 8);
            w_.u32();  // scale
            w_.boolean();  // warning
            const uint32_t regions = w_.u32();
            if (regions > 10'000) throw RexParseError("implausible event region count");
            w_.skip(size_t(regions) * 4);
        }
        if (event_version >= 4) {
            const uint32_t counters = w_.u32();
            if (counters > 100'000) throw RexParseError("implausible event counter count");
            for (uint32_t i = 0; i < counters; ++i) {
                w_.resource_id();
                w_.i32();
            }
        }

        // RESOURCE_MANAGER::save_resources: count + RESOURCE::save_resource.
        state_.manager_resource_count = w_.u32();
        if (state_.manager_resource_count > 1'000'000) throw RexParseError("implausible resource count");
        for (uint32_t i = 0; i < state_.manager_resource_count; ++i) {
            w_.skip(12);       // RESOURCE_HEADER (card16 index + pad + STRATEGY_MAP_POSITION)
            w_.resource_id();  // resource type name (RESOURCE_MANAGER v3+)
            w_.pointer();      // saved this
            w_.i32();          // turns left
            w_.boolean();      // render state
        }

        // LANDMARK_MANAGER::save_landmarks.
        state_.manager_landmark_count = w_.u32();
        if (state_.manager_landmark_count > 100'000) throw RexParseError("implausible landmark count");
        const uint32_t landmark_version = header_.version_of("LANDMARK_MANAGER");
        for (uint32_t i = 0; i < state_.manager_landmark_count; ++i) {
            w_.resource_id();  // landmark description id
            w_.skip(8);        // STRATEGY_MAP_POSITION
            w_.pointer();      // owning faction
            if (landmark_version >= 3) {
                w_.f32();  // angle
                w_.i32();  // captured_by faction type
                w_.u32();  // captured turn
            }
        }

        // ROAD_MANAGER::save_roads: count + ROAD::save_road (marker-framed).
        state_.manager_road_count = w_.u32();
        if (state_.manager_road_count > 1'000'000) throw RexParseError("implausible road count");
        for (uint32_t i = 0; i < state_.manager_road_count; ++i) {
            w_.pointer();  // saved this
            w_.marker("road.begin");
            w_.i32();  // region 1
            w_.i32();  // region 2
            w_.u32();  // trade value
            w_.i32();  // resource id
            const uint32_t road_tiles = w_.u32();
            if (road_tiles > 1'000'000) throw RexParseError("implausible road path length");
            w_.skip(size_t(road_tiles) * 8);
            const uint32_t unbuilt_tiles = w_.u32();
            if (unbuilt_tiles > 1'000'000) throw RexParseError("implausible unbuilt road path length");
            w_.skip(size_t(unbuilt_tiles) * 8);
            w_.boolean();  // truncated
            w_.marker("road.end");
        }
        // ROAD_MANAGER v3: the road plan (src/game/road_plan_world.h):
        //   card32 link count; per link: int32 region a, int32 region b,
        //   card32 tile count, then that many int32 map-tile indices.
        if (header_.version_of("ROAD_MANAGER") >= 3) {
            state_.road_plan_start = w_.pos();
            const uint32_t links = w_.u32();
            if (links > 1'000'000) throw RexParseError("implausible road plan link count");
            for (uint32_t i = 0; i < links; ++i) {
                w_.i32();  // region a
                w_.i32();  // region b
                const uint32_t tiles = w_.u32();
                if (tiles > 1'000'000) throw RexParseError("implausible road plan path length");
                w_.skip(size_t(tiles) * 4);
            }
            state_.road_plan_links = links;
            state_.road_plan_end = w_.pos();
        }

        // DIPLOMACY_MANAGER::write: count + count^2 DIPLOMATIC_ATTITUDE +
        // count FACTION_MASK forever-war words (WORLD >= 35).
        state_.manager_diplomacy_factions = w_.u32();
        if (state_.manager_diplomacy_factions > 256) {
            throw RexParseError("implausible diplomacy faction count");
        }
        const uint32_t nf = state_.manager_diplomacy_factions;
        for (uint32_t i = 0; i < nf * nf; ++i) {
            w_.i32();  // previous stance
            w_.i32();  // current stance
            w_.u32();  // trade rights (card32)
            w_.u32();  // military access (card32)
            w_.skip(4);  // four bools
            w_.i32();  // aggression level
            w_.i32();  // protectorate amount
            w_.skip(7 * 4);  // duration/treaty/assist/failure/threat counters
            w_.skip(4 * 4);  // escape window, wins, tribute per turn, tribute turns
            const uint32_t region_words = w_.u32();
            if (region_words > 256) throw RexParseError("implausible diplomacy region-mask word count");
            w_.skip(size_t(region_words) * 4);
            w_.skip(4 * 4);  // last meeting, success, balance, last map update
            w_.boolean();  // client flag
        }
        for (uint32_t i = 0; i < nf; ++i) {
            const uint32_t words = w_.u32();
            if (words > 64) throw RexParseError("implausible forever-war mask word count");
            w_.skip(size_t(words) * 4);
        }
        state_.managers_end = w_.pos();
        w_.end_section();
        w_.marker("managers.end");
    }

    // (7) SETTLEMENT_MANAGER::save_settlements, then the PORT / FORT /
    // WATCHTOWER / MERCENARIES managers.  Settlement records are framed by
    // SETTLEMENT_SAVE_END sentinels; their interiors are kept opaque until the
    // construction/recruitment-queue and mechanics sub-layouts are transcribed.
    void parse_settlement_managers() {
        w_.begin_section("settlements");
        state_.settlements_start = w_.pos();
        if (w_.u32() != SETTLEMENT_MANAGER_SAVE_END) {
            throw RexParseError("settlement manager start sentinel missing");
        }
        state_.settlement_count = w_.u32();
        if (state_.settlement_count > 100'000) throw RexParseError("implausible settlement count");
        for (uint32_t i = 0; i < state_.settlement_count; ++i) {
            RexSettlement settlement;
            settlement.index = i;
            settlement.plan_id = w_.resource_id();
            settlement.block_start = w_.pos();
            w_.marker("settlement.begin");
            settlement.saved_pointer = w_.pointer();
            if (w_.u32() != SETTLEMENT_SAVE_END) {
                throw RexParseError("settlement record start sentinel missing at " + hex_offset(w_.pos() - 4));
            }
            settlement.sx = int32_t(w_.u32());
            settlement.sy = int32_t(w_.u32());
            settlement.display = w_.boolean();
            // Find the matching end sentinel.  This is the engine's own record
            // framing, not a guessed length; the next record's plan id and
            // marker (and the manager end sentinel after the last record) are
            // validated below, so a false positive cannot go unnoticed.
            const size_t body_start = w_.pos();
            size_t body_end = data_.size();
            for (size_t p = body_start; p + 4 <= data_.size(); ++p) {
                if (read_u32_at(data_, p) == SETTLEMENT_SAVE_END) {
                    body_end = p;
                    break;
                }
            }
            if (body_end >= data_.size()) throw RexParseError("settlement record end sentinel not found");
            w_.opaque("settlement[" + std::to_string(i) + "]", body_start, body_end,
                      "SETTLEMENT v12 body (queues/buildings/mechanics) not transcribed; "
                      "record is framed by SETTLEMENT_SAVE_END sentinels");
            w_.seek(body_end + 4);
            settlement.block_end = w_.pos();
            state_.settlements.push_back(std::move(settlement));
        }
        if (w_.u32() != SETTLEMENT_MANAGER_SAVE_END) {
            throw RexParseError("settlement manager end sentinel missing");
        }

        state_.settlements_end = w_.pos();
        w_.end_section();
        // No marker separates the settlement manager from the port/fort/
        // watchtower/mercenary managers: they share the block that the next
        // integrity marker (before the faction block) closes.

        // PORT_MANAGER / FORT_MANAGER / WATCHTOWER_MANAGER have start+end
        // magics around a count word, so each block can be bounded exactly.
        state_.port_count = skip_manager_block(PORT_MANAGER_SAVE_END, "ports");
        state_.fort_count = skip_manager_block(FORT_MANAGER_SAVE_END, "forts");
        state_.watchtower_count = skip_manager_block(WATCHTOWER_MANAGER_SAVE_END, "watchtowers");

        // MERCENARIES_MANAGER::save_mercenaries has no end magic: bound it with
        // the marker + num_factions + first-faction structural signature that
        // WORLD::save writes immediately afterwards.
        const size_t mercs_start = w_.pos();
        state_.mercenary_pool_count = w_.u32();
        if (state_.mercenary_pool_count > 1'000'000) {
            throw RexParseError("implausible mercenary pool count");
        }
        size_t factions_word = 0;
        size_t first_faction_after = 0;
        for (size_t p = mercs_start; p + 24 <= state_.world_end; ++p) {
            if (!is_marker_word(data_, p, state_.marker_bias)) continue;
            const uint32_t nf = read_u32_at(data_, p + 4);
            if (nf == 0 || nf > 64) continue;
            if (!validate_faction_header(p + 8, first_faction_after)) continue;
            factions_word = p + 4;
            break;
        }
        if (factions_word == 0) {
            throw RexParseError("cannot locate the faction block after the mercenaries manager");
        }
        w_.opaque("mercenaries", mercs_start + 4, factions_word - 4,
                  "MERCENARIES_POOL v1 body not transcribed; bounded by the faction-block marker");
        w_.seek(factions_word - 4);
        w_.marker("factions.begin");
        parse_factions_at();
    }

    uint32_t skip_manager_block(uint32_t magic, const std::string& name) {
        const size_t start = w_.pos();
        if (w_.u32() != magic) {
            throw RexParseError(name + " manager start magic missing at " + hex_offset(start));
        }
        const uint32_t count = w_.u32();
        if (count > 1'000'000) throw RexParseError("implausible " + name + " count");
        size_t end = data_.size();
        for (size_t p = w_.pos(); p + 4 <= data_.size(); ++p) {
            if (read_u32_at(data_, p) == magic) {
                end = p;
                break;
            }
        }
        if (end >= data_.size()) throw RexParseError(name + " manager end magic not found");
        w_.opaque(name, w_.pos(), end, name + " object bodies not transcribed; block is bounded by its "
                                      "manager start/end magic");
        w_.seek(end + 4);
        return count;
    }

    // (8) faction block: `m_num_factions`, then FACTION::save_faction per slot.
    void parse_factions_at() {
        w_.begin_section("factions");
        state_.factions_block_start = w_.pos();
        state_.faction_slots = w_.u32();
        if (state_.faction_slots == 0 || state_.faction_slots > 64) {
            throw RexParseError("implausible num_factions in the faction block");
        }
        state_.factions.reserve(state_.faction_slots);
        faction_types_seen_.assign(64, 0);
        for (uint32_t i = 0; i < state_.faction_slots; ++i) {
            RexFaction faction;
            faction.index = i;
            faction.block_start = w_.pos();
            parse_faction_body(faction);
            faction.block_end = w_.pos();
            if (faction.type >= 0 && faction.type < 64) faction_types_seen_[size_t(faction.type)] = 1;
            state_.factions.push_back(std::move(faction));
        }
        state_.factions_block_end = w_.pos();
        w_.end_section();
        // The marker after the faction block closes the fog-of-war tables that
        // follow, so it is located from the payload tail in parse_tail().
    }

    // A faction record starts with FACTION_TYPE (int32), the saved FACTION*
    // (8 bytes) and the faction's opening integrity marker.  Character blocks
    // have the same three-word shape (type + pointer + marker), so candidates
    // are validated by walking the full faction header (culture RESOURCE_ID +
    // four words + closing marker) before they are accepted.
    bool validate_faction_header(size_t q, size_t& after) const {
        if (q + 16 > state_.world_end) return false;
        if (read_u32_at(data_, q) > 64) return false;
        const uint64_t self = uint64_t(read_u32_at(data_, q + 4)) |
                              (uint64_t(read_u32_at(data_, q + 8)) << 32);
        // A saved pointer is an at-save-time heap address; anything below the
        // payload's own offset range is in-payload data, not a faction pointer.
        // (The 32-bit-pointer builds write zero-extended addresses below 4 GiB,
        // so 4 GiB cannot be used as the threshold.)
        if (self < 0x100000ull) return false;
        if (!is_marker_word(data_, q + 12, state_.marker_bias)) return false;
        size_t pos = q + 16;
        if (pos + 2 > state_.world_end) return false;
        const uint16_t culture_len = uint16_t(read_u32_at(data_, pos) & 0xFFFF);
        if (culture_len > 256) return false;
        pos += 2;
        if (pos + culture_len + 8 + 8 + 8 + 4 > state_.world_end) return false;
        pos += culture_len;
        // capital / leader / heir pointers may legitimately be null; the owner
        // word is a FACTION_OWNER enum.
        for (int i = 0; i < 3; ++i) {
            const uint64_t pointer = uint64_t(read_u32_at(data_, pos + size_t(i) * 8)) |
                                     (uint64_t(read_u32_at(data_, pos + size_t(i) * 8 + 4)) << 32);
            if (pointer != 0 && pointer < 0x100000ull) return false;
        }
        pos += 8 + 8 + 8 + 4;
        if (pos + 4 > state_.world_end) return false;
        if (!is_marker_word(data_, pos, state_.marker_bias)) return false;
        after = pos + 4;
        return true;
    }

    void parse_faction_body(RexFaction& faction) {
        faction.type = w_.i32();
        faction.self_pointer = w_.pointer();
        w_.marker("faction.begin");
        faction.culture = w_.resource_id();
        faction.capital_pointer = w_.pointer();
        faction.leader_pointer = w_.pointer();
        faction.heir_pointer = w_.pointer();
        faction.owner_kind = w_.i32();  // FACTION_OWNER enum (not a pointer)
        w_.marker("faction.ptrs");

        faction.has_ai = w_.boolean();
        if (faction.has_ai) {
            faction.ai_type = w_.i32();
            const size_t ai_start = w_.pos();
            // AI_FACTION_BASE::save writes a save version, the cheat manager, the
            // global production controller and the subclass body.  That body is
            // not transcribed, so find its end marker by validating what
            // FACTION::save_faction writes immediately after it: three persona
            // words, initial_region_count, num_character_records, then the first
            // record's own marker (or the post-records marker when there are no
            // records).
            size_t ai_end = 0;
            size_t scan = ai_start + 8;
            while (true) {
                const size_t candidate = w_.next_marker_from(scan);
                if (candidate + 28 > state_.world_end) break;
                const uint32_t num_records = read_u32_at(data_, candidate + 20);
                if (num_records > 100'000) {
                    scan = candidate + 4;
                    continue;
                }
                if (!is_marker_word(data_, candidate + 24, state_.marker_bias)) {
                    scan = candidate + 4;
                    continue;
                }
                ai_end = candidate;
                break;
            }
            if (ai_end == 0) throw RexParseError("cannot bound the faction AI block");
            w_.opaque("faction[" + std::to_string(faction.index) + "].ai", ai_start, ai_end,
                      "AI_FACTION_BASE subclass body not transcribed; bounded by the marker that "
                      "precedes the faction's persona/record block");
            w_.seek(ai_end);
        }
        w_.marker("faction.ai.end");
        w_.i32();  // AI production persona for buildings
        w_.i32();  // AI production persona for troops
        w_.i32();  // AI betrayal persona
        w_.u32();  // initial region count

        faction.character_record_count = w_.u32();
        if (faction.character_record_count > 100'000) {
            throw RexParseError("implausible character record count");
        }
        record_summaries_.clear();
        record_summaries_.reserve(faction.character_record_count);
        for (uint32_t r = 0; r < faction.character_record_count; ++r) {
            w_.marker("faction[" + std::to_string(faction.index) + "].record[" +
                      std::to_string(r) + "].begin");
            const size_t record_start = w_.pos();
            CharacterRecordSummary summary;
            summary.record_offset = record_start;
            parse_character_record(summary);
            const size_t record_end = w_.pos();
            summary.record_end = record_end;
            if (!is_marker_word(data_, record_end, state_.marker_bias)) {
                throw RexParseError("character record " + std::to_string(r) + " of faction " +
                                 std::to_string(faction.index) + " does not end on an integrity marker");
            }
            w_.opaque("faction[" + std::to_string(faction.index) + "].record[" + std::to_string(r) + "]",
                      record_start, record_end,
                      "CHARACTER_RECORD walked for framing; traits/ancillaries/age extracted");
            record_summaries_.push_back(std::move(summary));
        }
        w_.marker("faction.records.end");

        faction.character_count = w_.u32();
        if (faction.character_count > 100'000) throw RexParseError("implausible character count");
        faction.characters.reserve(faction.character_count);
        for (uint32_t c = 0; c < faction.character_count; ++c) {
            RexCharacter character;
            character.index = c;
            w_.marker("faction[" + std::to_string(faction.index) + "].character[" +
                      std::to_string(c) + "].begin");
            character.character_type = w_.u32();
            character.saved_pointer = w_.pointer();
            character.block_start = w_.marker("character.begin");
            character.kind = character_kind(character.character_type);
            parse_character_body(character);
            character.block_end = w_.pos();
            apply_record_summary(character);
            faction.characters.push_back(std::move(character));
        }
        w_.marker("faction.characters.end");

        faction.army_count = w_.u32();
        if (faction.army_count > 100'000) throw RexParseError("implausible army count");
        faction.armies.reserve(faction.army_count);
        for (uint32_t a = 0; a < faction.army_count; ++a) {
            RexArmy army;
            army.index = a;
            army.block_start = w_.pos();
            parse_army(army);
            army.block_end = w_.pos();
            faction.armies.push_back(std::move(army));
        }
        w_.marker("faction.armies.end");

        // Walk the rest of FACTION::save_faction far enough to read the
        // settlement pointer list and the faction status, then stop (the
        // win-condition/horde tail is still opaque).
        parse_faction_tail(faction);
        link_army_positions(faction);

        // Advance to the next faction slot.  FACTION::save_faction starts with
        // the FACTION_TYPE word, then the saved FACTION*, then the faction's
        // opening integrity marker, so the next slot is the first position with
        // that exact signature.  (Faction tails are not walked, so this is the
        // only way to find the next slot without transcribing every manager.)
        const size_t tail_after_family = w_.pos();
        size_t next = 0;
        size_t next_after = 0;
        for (size_t p = w_.pos(); p + 24 <= state_.world_end; ++p) {
            if (!validate_faction_header(p, next_after)) continue;
            const uint32_t candidate_type = read_u32_at(data_, p);
            if (candidate_type < faction_types_seen_.size() && faction_types_seen_[candidate_type]) {
                continue;  // factions each carry a distinct FACTION_TYPE
            }
            next = p;
            break;
        }
        if (next == 0) {
            if (faction.index + 1 < state_.faction_slots) {
                throw RexParseError("cannot locate faction slot " + std::to_string(faction.index + 1) +
                                 " after faction " + std::to_string(faction.index));
            }
            state_.warnings.push_back("last faction tail (settlements/missions/scores/economics/"
                                      "win-condition/horde) is bounded by the end-located post-faction "
                                      "sections, not walked forward");
            return;
        }
        // The family block closing marker and the win-condition/horde tail are
        // not transcribed; the span up to the next faction slot is recorded so
        // the edit path's marker rebase covers the real markers inside it.
        w_.opaque("faction[" + std::to_string(faction.index) + "].tail_after_family",
                  tail_after_family, next,
                  "FACTION_FAMILY tail + win-condition/horde not transcribed; bounded by the next "
                  "faction slot");
        w_.seek(next);
    }

    // CHARACTER_RECORD::save_character_record (CHARACTER_RECORD v19).
    // Walked for framing; the editable values (age/traits/ancillaries) are
    // recorded by the caller through parse_character_record_fields().
    // CHARACTER_RECORD::save_character_record (CHARACTER_RECORD v19).  The
    // record carries the character's family data plus the editable age, trait
    // points and ancillaries; the record's m_character pointer links it to the
    // CHARACTER block that is written later in the same faction.
    void parse_character_record(CharacterRecordSummary& summary) {
        w_.pointer();  // saved this (record address)
        summary.unique_id = w_.u32();
        summary.character_pointer = w_.pointer();  // m_character saved pointer
        w_.i32();  // original faction type
        const uint32_t previous_words = w_.u32();
        if (previous_words > 64) throw RexParseError("implausible previous-faction mask");
        w_.skip(size_t(previous_words) * 4);
        summary.name_index = int32_t(w_.u32());
        summary.surname_index = int32_t(w_.u32());
        summary.name_label = w_.resource_id();
        summary.surname_label = w_.resource_id();
        w_.i32();  // epithet trait description index
        w_.i32();  // epithet trait level index
        w_.skip(8 + 8);  // birth date, death date (STRATEGY_DATE each)
        const uint32_t num_children = w_.u32();
        if (num_children > 1'000'000) throw RexParseError("implausible child count");
        w_.pointer();  // father
        w_.pointer();  // spouse
        w_.skip(size_t(num_children) * 8);
        // SENATE_SERVICE_HISTORY: current office + start date + count + records.
        w_.i32();
        w_.skip(8);
        const uint32_t services = w_.u32();
        if (services > 1'000'000) throw RexParseError("implausible senate service count");
        w_.skip(size_t(services) * 20);
        w_.i32();  // obituary (DEATH_TYPE)
        const uint32_t flags = w_.u32();
        summary.age_offset = w_.pos();
        summary.age = int32_t(w_.u32());
        summary.kills = int32_t(w_.u32());
        w_.skip(NUM_ATTRIBUTE_TYPES * 4);  // ATTRIBUTE_VALUE array (113 x int32)
        const uint32_t num_traits = w_.u32();
        if (num_traits > 100'000) throw RexParseError("implausible trait count");
        summary.trait_count_offset = w_.pos() - 4;
        for (uint32_t t = 0; t < num_traits; ++t) {
            RexTrait trait;
            trait.points_offset = w_.pos();
            trait.points = w_.i32();
            trait.id = w_.i32();
            summary.traits.push_back(trait);
        }
        const uint32_t num_ancillaries = w_.u32();
        if (num_ancillaries > 100'000) throw RexParseError("implausible ancillary count");
        summary.ancillary_count_offset = w_.pos() - 4;
        for (uint32_t a = 0; a < num_ancillaries; ++a) {
            RexAncillary ancillary;
            ancillary.id = w_.i32();
            summary.ancillaries.push_back(ancillary);
        }
        w_.resource_id();  // card path
        w_.resource_id();  // portrait path
        w_.i32();          // portrait path index
        w_.resource_id();  // custom portrait path
        w_.resource_id();  // battle model id
        w_.resource_id();  // strat model override id
        w_.resource_id();  // banner symbol id
        // CHARACTER_RECORD v20: campaign-map ethnicity look, appended at the tail.
        if (header_.version_of("CHARACTER_RECORD") >= 20) {
            w_.u32();          // m_ethnic_seed
            w_.resource_id();  // m_ethnic_combination_id
        }
        summary.is_alive = (flags & 1) != 0;
        summary.is_male = (flags & 2) != 0;
        summary.is_child = (flags & 4) != 0;
        summary.is_faction_leader = (flags & 8) != 0;
        summary.is_faction_heir = (flags & 16) != 0;
    }

    // CHARACTER::save_character body after its opening marker.  The editable
    // position words are at the head; the rest of the record is fixed width
    // except for the optional multi-tile path action block.
    // CHARACTER::save_character body after its opening marker.  The editable
    // position words are at the head; the rest of the record is fixed width
    // except for the optional multi-tile path action block.
    void parse_character_body(RexCharacter& character) {
        character.sx_offset = w_.pos();
        character.sx = int32_t(w_.u32());
        character.sy_offset = w_.pos();
        character.sy = int32_t(w_.u32());
        character.has_position = true;
        w_.i16();        // strategy map rotation (TAB_ANGLE: int16)
        w_.boolean();    // rendered
        w_.f32();        // opacity
        w_.boolean();    // in enemy zone of control
        w_.boolean();    // in enemy territory
        w_.i32();        // rally state
        w_.f32();        // reinforce time
        w_.i32();        // senate position
        w_.boolean();    // deathwish
        w_.u16();        // sedentary turns
        w_.boolean();    // has plague
        w_.i32();        // turns had plague
        w_.i32();        // current action state
        w_.i32();        // current passive state
        w_.i32();        // this turn's action
        w_.boolean();    // multi-turn movement this turn
        w_.f32();        // movement points
        character.garrison_pointer_offset = w_.pos();
        character.garrison_pointer = w_.pointer();
        w_.pointer();    // docked in port
        character.army_pointer_offset = w_.pos();
        character.army_pointer = w_.pointer();
        character.bodyguard_pointer_offset = w_.pos();
        character.bodyguard_pointer = w_.pointer();
        w_.pointer();    // attached to army
        w_.boolean();    // hostage
        w_.pointer();    // captor
        const uint8_t paths = w_.u8();
        for (uint8_t p = 0; p < paths; ++p) {
            const uint32_t tiles = w_.u32();
            if (tiles > 1'000'000) throw RexParseError("implausible character path length");
            w_.skip(size_t(tiles) * 8);
        }
        w_.i32();  // random seed
        const uint32_t nf = state_.faction_slots;
        w_.skip(size_t(nf));  // spy knowledge bytes
        const bool multi_path_action = w_.boolean();
        if (multi_path_action) {
            // CHARACTER_ACTION_DETAILS sub-layout is not transcribed; fall back
            // to the character's own end marker so the surrounding walk stays
            // exact, and record the gap as opaque.
            const size_t opaque_start = w_.pos();
            const size_t end = w_.next_marker_from(opaque_start);
            if (end >= data_.size()) throw RexParseError("cannot bound the multi-tile path action block");
            w_.opaque("character.action_details", opaque_start, end,
                      "CHARACTER_ACTION_DETAILS not transcribed; bounded by the character end marker");
            w_.seek(end);
        }
        w_.marker("character.end");
    }

    // The army body has no integrity markers; every field is fixed width per
    // ARMY v4..v6 / UNIT v5..v7, so it is walked completely.
    void parse_army(RexArmy& army) {
        const uint32_t army_version = header_.version_of("ARMY");
        const uint32_t unit_version = header_.version_of("UNIT");
        army.saved_pointer = w_.pointer();
        army.is_navy = w_.boolean();
        army.under_siege = w_.boolean();
        if (army.under_siege) {
            // SIEGE::save_siege (SIEGE v1): TRACKED_OBJECT pointer, garrison and
            // besieging army pointers, build points, the engine queue (raw
            // SIEGE_ENGINE_QUEUE_ITEM: enum + 2 bools + pad + 3 int32 = 20 bytes),
            // eight sap-point durations, then the siege counters.
            w_.pointer();  // saved this
            w_.pointer();  // garrison residence under siege
            w_.pointer();  // besieging army
            w_.i32();      // build points
            const int32_t queue_items = w_.i32();
            if (queue_items < 0 || queue_items > 1000) {
                throw RexParseError("implausible siege engine queue length");
            }
            w_.skip(size_t(queue_items) * 20);
            w_.skip(8 * 4);  // sap point durations
            w_.i32();        // duration of siege
            w_.i32();        // siege casualties
            w_.i32();        // number of assaults
            w_.boolean();    // siege finished
            w_.u32();        // pre-siege army size
        }
        w_.pointer();  // blockade (SM::PORT*)
        w_.u8();       // ladders
        w_.u8();       // rams
        w_.u8();       // siege towers
        w_.u8();       // sap points
        w_.u32();      // fatigue
        w_.u32();      // loyalty
        w_.i32();      // wage adjustment
        w_.boolean();  // reinforcement march active
        w_.i32();      // reinforcement march current unit
        w_.i32();      // flee assessment
        w_.boolean();  // destroy army
        army.faction_pointer = w_.pointer();
        w_.i32();  // rebel faction description index
        w_.i32();  // rebel sub-faction type
        army.general_pointer = w_.pointer();
        army.garrison_pointer = w_.pointer();
        w_.pointer();  // transported army
        w_.pointer();  // navy transporting army
        const uint32_t travelling = w_.u32();
        if (travelling > 100'000) throw RexParseError("implausible travelling character count");
        w_.skip(size_t(travelling) * 8);
        army.unit_count_offset = w_.pos();
        army.unit_count = w_.u32();
        if (army.unit_count > 10'000) throw RexParseError("implausible unit count");
        army.units_offset = w_.pos();
        army.units.reserve(army.unit_count);
        for (uint32_t u = 0; u < army.unit_count; ++u) {
            RexUnit unit;
            unit.record_start = w_.pos();
            unit.name = w_.resource_id();
            w_.u8();  // unit faction type
            unit.saved_pointer = w_.pointer();  // saved this
            w_.pointer();  // m_army
            w_.pointer();  // retraining settlement
            w_.u32();      // rations
            unit.experience = int32_t(w_.u32());
            unit.named_general_pointer = w_.pointer();  // named general
            w_.f32();      // movement points
            unit.starting_soldiers = int32_t(w_.u32());
            unit.count_offset = w_.pos();
            unit.count = int32_t(w_.u32());
            w_.boolean();  // hired mercenary
            const uint32_t officers = w_.u32();
            if (officers > 64) throw RexParseError("implausible unit officer slot count");
            unit.officer_count = int32_t(officers);
            for (uint32_t o = 0; o < officers; ++o) {
                if (w_.boolean()) {
                    w_.skip(8);    // SOLDIER_PERSISTENT (raw struct, 8 bytes)
                    w_.pointer();  // character record
                }
            }
            unit.roster_count_offset = w_.pos();
            const uint32_t soldiers = w_.u32();
            if (soldiers > 10'000) throw RexParseError("implausible soldier count in a unit");
            unit.roster_count = int32_t(soldiers);
            unit.soldier_array_start = w_.pos();
            w_.skip(size_t(soldiers) * 8);  // SOLDIER_PERSISTENT records
            unit.soldier_array_end = w_.pos();
            w_.skip(size_t(state_.faction_slots));  // spy knowledge bytes
            w_.unistring();  // legionary name
            w_.u32();        // permanent morale bonus (UNIT v5)
            if (unit_version >= 6) {
                w_.f32();  // m_replenish_carry (fractional men owed)
            }
            if (unit_version >= 7) {
                // m_ethnic_composition: count + per entry (byte length, name
                // bytes, card32 count).
                const uint32_t entries = w_.u32();
                if (entries > 4096) throw RexParseError("implausible unit ethnic composition count");
                for (uint32_t e = 0; e < entries; ++e) {
                    const uint32_t name_length = w_.u32();
                    if (name_length > 1024) {
                        throw RexParseError("implausible unit ethnicity name length");
                    }
                    w_.skip(size_t(name_length));
                    w_.u32();  // soldier count of this ethnicity
                }
            }
            if (army.is_navy) {
                // UNIT_SHIP::save_unit appends m_ship_damage_taken after the
                // UNIT body.  Every unit of a navy is a UNIT_SHIP.
                w_.u32();
            }
            unit.record_end = w_.pos();
            army.units.push_back(std::move(unit));
        }
        army.units_end = w_.pos();
        w_.skip(NUM_ANCILLARY_UNIT_TYPES * 8);  // ANCILLARY_UNIT: two card32 each
        w_.i32();  // random seed
        w_.skip(size_t(state_.faction_slots));  // spy knowledge bytes
        w_.u8();
        w_.u8();
        w_.u8();       // banner rgb
        w_.boolean();  // banner colour set
        // ARMY v5: the script's prebattle withdraw rule (card8 enum).
        if (army_version >= 5) w_.u8();
        // ARMY v6: the script's attack ban (bool).
        if (army_version >= 6) w_.boolean();
    }

    // FACTION::save_faction tail after the armies: settlement/fort/watchtower/
    // port pointer lists, units-to-move + FACTION_STATUS, re-emergent flag, the
    // senate mission lists (opaque but marker-bounded), triumph/hostage/spotted/
    // score/battle-log blocks, automanage options, then the economics + family
    // sub-blocks (each marker-framed).  The win-condition/horde tail after the
    // family block is left opaque.  On any mismatch, fall back to only locating
    // the economics block by its marker pair.
    void parse_faction_tail(RexFaction& faction) {
        const size_t tail_start = w_.pos();
        int tail_stage = 0;
        try {
            struct Walker& w = w_;
            auto read_pointers = [&](uint32_t count, std::vector<uint64_t>* out) {
                if (count > 100'000) throw RexParseError("implausible pointer list length");
                if (out) {
                    out->reserve(out->size() + count);
                    for (uint32_t i = 0; i < count; ++i) out->push_back(w.pointer());
                }
                else {
                    w.skip(size_t(count) * 8);
                }
            };
            tail_stage = 1;
            faction.settlement_count_offset = w.pos();
            faction.settlement_count = w.u32();
            faction.settlement_pointer_array_offset = w.pos();
            read_pointers(faction.settlement_count, &faction.settlement_pointers);
            for (uint64_t pointer : faction.settlement_pointers) {
                if (pointer != 0) ++faction.settlements_effective;
            }
            tail_stage = 2;
            w.marker("faction.settlements.end");
            const uint32_t forts = w.u32();
            read_pointers(forts, nullptr);
            tail_stage = 3;
            w.marker("faction.forts.end");
            faction.watchtower_count = w.u32();
            read_pointers(faction.watchtower_count, nullptr);
            tail_stage = 4;
            w.marker("faction.watchtowers.end");
            faction.port_count = w.u32();
            read_pointers(faction.port_count, nullptr);
            tail_stage = 5;
            w.marker("faction.ports.end");
            faction.units_to_move_offset = w.pos();
            faction.units_to_move = w.u32();
            faction.status_offset = w.pos();
            faction.status = w.i32();
            tail_stage = 6;
            w.marker("faction.status.end");
            w.boolean();  // re-emergent flag
            tail_stage = 7;
            w.marker("faction.reemergent.end");
            // Senate mission lists: layout not transcribed, bounded by the
            // marker before the triumph counters.
            {
                const size_t missions_start = w.pos();
                size_t missions_end = 0;
                size_t scan = missions_start + 8;
                while (true) {
                    const size_t candidate = w.next_marker_from(scan);
                    if (candidate + 12 > state_.world_end) break;
                    const uint32_t points = read_u32_at(data_, candidate + 4);
                    const uint32_t milestones = read_u32_at(data_, candidate + 8);
                    if (points > 1'000'000'000u || milestones > 1'000'000u) {
                        scan = candidate + 4;
                        continue;
                    }
                    if (!is_marker_word(data_, candidate + 12, state_.marker_bias)) {
                        scan = candidate + 4;
                        continue;
                    }
                    missions_end = candidate;
                    break;
                }
                if (missions_end == 0) throw RexParseError("cannot bound the senate mission lists");
                w.opaque("faction[" + std::to_string(faction.index) + "].missions", missions_start,
                         missions_end, "SENATE_MISSION lists not transcribed; marker-bounded");
                w.seek(missions_end);
            }
            tail_stage = 8;
            w.marker("faction.missions.end");  // closes the mission lists
            w.u32();  // historical triumph points
            w.u32();  // triumph milestones
            tail_stage = 9;
            w.marker("faction.triumph.end");
            faction.hostage_count = w.u32();
            read_pointers(faction.hostage_count, nullptr);
            tail_stage = 10;
            w.marker("faction.hostages.end");
            const uint32_t spotted = w.u32();
            read_pointers(spotted, nullptr);
            tail_stage = 11;
            w.marker("faction.spotted.end");
            const uint32_t scores = w.u32();
            if (scores > 100'000) throw RexParseError("implausible faction score count");
            w.skip(size_t(scores) * 24);  // FACTION_SCORE: 6 float32, raw
            tail_stage = 12;
            w.marker("faction.scores.end");
            w.u32();  // victories
            w.u32();  // defeats
            w.i32();  // last opponent
            tail_stage = 13;
            w.marker("faction.battlelog.end");
            const uint32_t results = w.u32();
            if (results > 100'000) throw RexParseError("implausible battle result count");
            w.skip(size_t(results) * 12);  // FACTION_BATTLE_RESULTS: 3 x int32
            tail_stage = 14;
            w.marker("faction.battleresults.end");
            w.i32();  // triumph timer
            w.i32();  // wonder timer
            w.boolean();
            w.boolean();
            w.boolean();
            w.boolean();  // automanage options
            w.f32();      // automanage spending limit
            tail_stage = 15;
            w.marker("faction.automanage.end");
            // Economics sub-block: the faction marker immediately followed by
            // FACTION_ECONOMICS' own marker.
            tail_stage = 17;
            w.marker("faction.economics.begin");  // FACTION_ECONOMICS' own marker
            const uint32_t turns = w.u32();
            if (turns > 10) throw RexParseError("implausible economics history length");
            const size_t economics_start = w.pos();
            w.skip(size_t(turns) * ECONOMICS_DATA_BYTES);
            if (w.pointer() != faction.self_pointer) {
                throw RexParseError("economics faction pointer mismatch");
            }
            faction.treasury_offset = w.pos();
            faction.treasury = w.i32();
            faction.denari_per_turn_offset = w.pos();
            faction.denari_per_turn = w.i32();
            w.i32();  // overall wage adjustment
            tail_stage = 18;
            const size_t family_marker = w.next_marker_from(w.pos());
            if (family_marker == 0 || family_marker >= state_.world_end) {
                throw RexParseError("cannot locate the family block marker");
            }
            w.opaque("faction[" + std::to_string(faction.index) + "].family", w.pos(), family_marker,
                     "FACTION_FAMILY (marriage/adoption options, house names) not transcribed");
            w.seek(family_marker);
            w.marker("faction.family.begin");
            w.pointer();  // faction pointer
            // FACTION_FAMILY tail (marriage/adoption options + house names) is
            // not transcribed; stop here and let the caller bound to the next
            // faction slot.
            (void)economics_start;
        }
        catch (const std::exception&) {
            state_.warnings.push_back("faction " + std::to_string(faction.index) +
                                      " tail walk incomplete (stage " + std::to_string(tail_stage) +
                                      "); only the economics block was located");
            w_.seek(tail_start);
            faction.settlement_count = 0;
            faction.settlement_count_offset = 0;
            faction.settlement_pointer_array_offset = 0;
            faction.settlement_pointers.clear();
            faction.settlements_effective = 0;
            faction.port_count = 0;
            faction.fort_count = 0;
            faction.watchtower_count = 0;
            faction.hostage_count = 0;
            faction.status = 0;
            faction.status_offset = 0;
            faction.units_to_move = 0;
            faction.units_to_move_offset = 0;
            locate_faction_economics(faction);
        }
    }

    // FACTION_ECONOMICS::save_economics + FACTION_FAMILY::save_family are
    // framed by adjacent markers: WORLD::save writes a marker, then economics
    // starts with its own marker.  The validated payload shape pins the treasury
    // offset without a full faction-tail walk.
    void locate_faction_economics(RexFaction& faction) {
        const size_t search_start = w_.pos();
        const size_t search_end = data_.size();
        size_t p = search_start;
        for (int guard = 0; guard < 4096; ++guard) {
            p = w_.next_marker_from(p);
            if (p + 8 >= search_end) break;
            if (!is_marker_word(data_, p + 4, state_.marker_bias)) {
                p += 4;
                continue;  // need two adjacent markers (faction marker + economics marker)
            }
            const uint32_t turns = read_u32_at(data_, p + 8);
            if (turns > 10) {
                p += 4;
                continue;
            }
            const size_t data_start = p + 12;
            const size_t data_end = data_start + size_t(turns) * ECONOMICS_DATA_BYTES;
            if (data_end + 8 + 12 + 4 > search_end) break;
            const uint64_t faction_pointer = [&]() {
                return uint64_t(read_u32_at(data_, data_end)) |
                       (uint64_t(read_u32_at(data_, data_end + 4)) << 32);
            }();
            if (faction_pointer == 0 || faction_pointer != faction.self_pointer) {
                // The faction pointer is written at the end of the economics
                // block; require it to be the same at-save-time address.
                p += 4;
                continue;
            }
            const int32_t denari = int32_t(read_u32_at(data_, data_end + 8));
            const int32_t per_turn = int32_t(read_u32_at(data_, data_end + 12));
            const int32_t wage = int32_t(read_u32_at(data_, data_end + 16));
            const size_t family_marker = data_end + 20;
            if (!is_marker_word(data_, family_marker, state_.marker_bias)) {
                p += 4;
                continue;
            }
            if (denari < -2'000'000'000 || denari > 2'000'000'000) {
                p += 4;
                continue;
            }
            if (wage < 0 || wage > 100) {
                p += 4;
                continue;
            }
            faction.treasury = denari;
            faction.treasury_offset = data_end + 8;
            faction.denari_per_turn = per_turn;
            faction.denari_per_turn_offset = data_end + 12;
            return;
        }
        state_.warnings.push_back("faction " + std::to_string(faction.index) +
                                  " (type " + std::to_string(faction.type) +
                                  "): treasury offset not located; FACTION tail walk is not transcribed");
    }

    void link_army_positions(RexFaction& faction) {
        for (RexArmy& army : faction.armies) {
            army.is_general = false;
            for (const RexCharacter& character : faction.characters) {
                if (army.general_pointer != 0 && army.general_pointer == character.saved_pointer) {
                    army.is_general = true;
                    army.has_position = character.has_position;
                    army.sx = character.sx;
                    army.sy = character.sy;
                    break;
                }
            }
        }
        for (RexCharacter& character : faction.characters) {
            character.army_index = -1;
            character.has_army = false;
            for (const RexArmy& army : faction.armies) {
                if (character.army_pointer != 0 && character.army_pointer == army.saved_pointer) {
                    character.army_index = int32_t(army.index);
                    character.has_army = true;
                    break;
                }
            }
        }
    }

    // One BUILDING::save_building record (BUILDING v2).  The description
    // RESOURCE_ID is the building's name; level is the saved level index; the
    // plugin count is stored in the record (m_plugin_levels/m_plugin_creators
    // are serialized pairwise).
    void parse_building_record(Walker& w, RexBuilding& building) {
        building.name = w.resource_id();
        building.saved_pointer = w.pointer();  // saved this
        building.level_offset = w.pos();
        building.level = int32_t(w.u8());
        const uint32_t plugins = w.u32();
        if (plugins > 64) throw RexParseError("implausible building plugin count");
        building.plugin_count = int32_t(plugins);
        w.skip(size_t(plugins) * 2);
        w.i32();  // faction creator
        building.health_percent = int32_t(w.u32());  // health percent
        w.skip(16);  // SETTLEMENT_PLAN_SLOT_POSITION: bool + pad + VECTOR_3
        w.skip(size_t(state_.faction_slots));  // spy knowledge bytes
        building.type_name = building.name;
    }

    // Resolves a settlement record's editable state.  The record layout is:
    //   marker, THIS*, SETTLEMENT_SAVE_END, position, display, report, triumph,
    //   CONSTRUCTION_QUEUE, RECRUITMENT_QUEUE, SETTLEMENT_BUILDINGS (one
    //   integrity marker per building), plan/defences, fixed settlement state,
    //   owner/governor/garrison pointers, SETTLEMENT_MECHANICS (ends with a
    //   marker), SETTLEMENT's own marker, then the tail with the display name.
    // The queues are not transcribed; the buildings are reached through their
    // own integrity markers and the pre-mechanics state starts exactly where the
    // last building record ends.  The mechanics sub-block is walked as a whole
    // because its trailing marker is known from the record framing, which makes
    // the live population value exact.
    bool resolve_settlement(RexSettlement& settlement) {
        try {
            std::vector<size_t> markers;
            for (size_t p = settlement.block_start; p + 4 <= settlement.block_end; ++p) {
                if (is_marker_word(data_, p, state_.marker_bias)) markers.push_back(p);
            }
if (markers.size() < 2) return false;
            // The last two markers of a record are adjacent: the mechanics end
            // marker followed by the SETTLEMENT's own post-mechanics marker.
            size_t mechanics_marker = 0;
            for (size_t i = 0; i + 1 < markers.size(); ++i) {
                if (markers[i + 1] == markers[i] + 4) {
                    mechanics_marker = markers[i];
                    break;
                }
            }
if (mechanics_marker == 0) return false;
            const size_t settlement_marker = mechanics_marker + 4;
            std::vector<size_t> building_markers;
            for (size_t marker_pos : markers) {
                if (marker_pos >= mechanics_marker) break;
                if (marker_pos != settlement.block_start) building_markers.push_back(marker_pos);
            }

            RexWorldState scratch_state;
            Walker w(data_, settlement.block_start, scratch_state, state_.marker_bias);
            w.marker("settlement.resolve.begin");
            settlement.saved_pointer = w.pointer();
if (w.u32() != SETTLEMENT_SAVE_END) return false;
            settlement.sx = int32_t(w.u32());
            settlement.sy = int32_t(w.u32());
            settlement.display = w.boolean();
            w.skip(3 * 4);  // SETTLEMENT_REPORT_DETAILS (3 int32)
            w.u32();        // triumph value
            const size_t head_end = w.pos();
            settlement.head_end = head_end;
            const size_t first_building =
                building_markers.empty() ? mechanics_marker : building_markers.front();
            if (first_building <= head_end) return false;
            // The construction/recruitment queues sit between the record head
            // and the first building marker; their item layouts are not
            // transcribed.  Prove them empty (both counts zero and the building
            // count word exactly where the first building marker expects it) so
            // structural building edits have a safe subset; anything else stays
            // queue_state 0 (unknown) and is refused.
            settlement.queue_state = 0;
            {
                size_t queue_pos = head_end;
                const uint32_t construction_count = read_u32_at(data_, queue_pos);
                if (construction_count == 0 && !building_markers.empty()) {
                    queue_pos += 4;  // construction count
                    queue_pos += 4;  // construction points
                    const uint32_t recruitment_count = read_u32_at(data_, queue_pos);
                    if (recruitment_count == 0) {
                        queue_pos += 4;  // recruitment count
                        queue_pos += 4;  // recruitment points
                        const uint32_t count_word = read_u32_at(data_, queue_pos);
                        if (first_building == queue_pos + 4 &&
                            count_word == uint32_t(building_markers.size())) {
                            settlement.queue_state = 1;
                        }
                    }
                }
            }
            settlement.buildings_count = uint32_t(building_markers.size());
            size_t after_last_building = first_building;
            if (building_markers.empty()) {
                // A settlement with no BUILDING records: both queues and the
                // building count must then be empty.  CONSTRUCTION_QUEUE writes
                // count + items + construction points; RECRUITMENT_QUEUE writes
                // count + items + recruitment points; SETTLEMENT_BUILDINGS then
                // writes the building count.  Only the empty case is walked here
                // (queue items reference buildings/descriptions and need the
                // full item layout), which is exactly the zero-building case.
                w.seek(head_end);
                if (w.u32() != 0) return false;  // construction queue
                w.u32();                          // construction points
                if (w.u32() != 0) return false;  // recruitment queue
                w.u32();                          // recruitment points
                if (w.u32() != 0) return false;  // building count
                settlement.queue_state = 1;  // both queues and the building list are empty
                after_last_building = w.pos();
            }
            for (size_t i = 0; i < building_markers.size(); ++i) {
                const size_t marker_pos = building_markers[i];
                w.seek(marker_pos);
                w.marker("settlement.building");
                RexBuilding building;
                building.record_offset = marker_pos;
                parse_building_record(w, building);
                building.record_end = w.pos();
                if (i + 1 < building_markers.size()) {
                    if (w.pos() != building_markers[i + 1]) return false;
                }
                after_last_building = w.pos();
                settlement.buildings.push_back(std::move(building));
            }
            settlement.buildings_count = uint32_t(settlement.buildings.size());
            settlement.buildings_count_offset =
                settlement.buildings.empty() ? (after_last_building - 4) : (first_building - 4);
            settlement.buildings_end = after_last_building;
            // SETTLEMENT_BUILDINGS tail: plan-applied persisting block (raw
            // 300-byte CHECKED_ARRAY<card8,300>), fortification faction type,
            // SETTLEMENT_DEFENCE_CAPABILITIES (4 int32), breach count (card8).
            w.seek(after_last_building);
            w.skip(300 + 4 + 16 + 1);
            // Fixed settlement state up to the owner pointer.
            (void)0;
            w.i32();        // tax level
            w.boolean();    // is capital
            w.i32();        // region id
            w.boolean();    // has plague
            w.i32();        // turns had plague
            w.i32();        // deaths from plague
            w.boolean();    // is rioting
            w.u8();         // rebellion against rome count
            w.skip(8);      // SETTLEMENT_HISTORY: FACTION_TYPE + int32 year
            w.u16();        // turns owned
            (void)0;
            // SETTLEMENT_PREVIOUS_TURN: public health, loyalty, population, harvest
            w.u32();
            w.u32();
            settlement.previous_population_offset = w.pos();
            settlement.previous_population = int32_t(w.u32());
            w.u32();  // harvest status
            w.u32();  // governor years in post
            w.u32();  // rebellion turn count
            w.i32();  // entertainment type
            (void)0;
            settlement.previous_owner_offset = w.pos();
            settlement.previous_owner_type = w.i32();
            settlement.level_offset = w.pos();
            settlement.level = w.i32();
            w.i32();  // level faction type
            w.i32();  // resettlement faction type
            const int32_t rebel_index = w.i32();
            if (rebel_index != -1) w.i32();  // rebel sub-faction type
            (void)0;
            w.skip(8);  // POSITION (2 int32 world position)
            w.skip(size_t(state_.faction_slots));  // faction percentage bytes
            (void)0;
            settlement.owner_pointer_offset = w.pos();
            settlement.owner_pointer = w.pointer();
            settlement.governor_pointer_offset = w.pos();
            settlement.governor_pointer = w.pointer();
            w.pointer();  // last year's governor
            settlement.port_pointer_offset = w.pos();
            settlement.port_pointer = w.pointer();
            w.skip(8);  // rally point
            settlement.garrison_army_pointer_offset = w.pos();
            settlement.garrison_army_pointer = w.pointer();
            const uint8_t besiegers = w.u8();
            w.skip(size_t(besiegers) * 8);
            w.u32();  // initial siege duration
            w.u32();  // siege duration
            w.u32();  // siege casualties
            w.u32();  // pre-siege population
            w.boolean();  // ready to surrender
            w.boolean();  // gate open
            w.skip(16);   // SETTLEMENT_DEFENCE_CAPABILITIES
            w.i32();      // random seed
            w.skip(size_t(state_.faction_slots));  // spy knowledge bytes

            (void)0;
            // SETTLEMENT_MECHANICS::save.  The stats block layout depends on
            // SETTLEMENT_MECHANICS_STATS (v7 added one population pip; pre-v6
            // wrote int32 pips, v6+ writes float32 - both are 4 bytes here).
            const uint32_t mechanics_stats_version = header_.version_of("SETTLEMENT_MECHANICS_STATS");
            const uint32_t pop_pip_count = mechanics_stats_version >= 7 ? 17u : 16u;
            const uint32_t mechanics_version = w.u32();  // SETTLEMENT_MECHANICS_VERSION5 constant
            (void)mechanics_version;
            w.skip(2 * 4);            // farm base rating + rebelliousness
            w.skip(7 * 4);            // population deltas
            w.skip(10 * 4);           // money deltas
            w.skip(size_t(pop_pip_count) * 4);  // m_previous population pips
            w.i32();                  // m_previous.m_population
            const uint32_t order_count = w.u32();
if (order_count > 4096) return false;
            w.skip(size_t(order_count) * 4);    // m_previous order pips
            w.i32();                  // m_previous.m_order
            w.skip(17 * 4);           // m_previous money amounts
            w.i32();                  // m_previous.m_money_generated
            const uint32_t belief_count = w.u32();
if (belief_count > 256) return false;
            w.skip(size_t(belief_count) * 4);   // religious profile
            const uint32_t conversion_count = w.u32();
if (conversion_count > 256) return false;
            w.skip(size_t(conversion_count) * 4 * 4);  // CONVERSION_PROFILE x NUM_CONVERSION_FACTORS
            settlement.population_offset = w.pos();
            settlement.population = int32_t(w.u32());  // m_current.m_population (live)
            w.i32();  // m_current.m_order
if (w.pos() != mechanics_marker) return false;
if (!is_marker_word(data_, mechanics_marker, state_.marker_bias)) return false;
if (!is_marker_word(data_, settlement_marker, state_.marker_bias)) return false;

            // Tail: two message flags, traded-from faction, expand flag, name
            // (UNI_STRING), then role/label/pool/banner before the end sentinel.
            w.seek(settlement_marker + 4);
            w.boolean();
            w.boolean();
            w.i32();  // traded from
            w.boolean();
            settlement.name_offset = w.pos();
            settlement.name = w.unistring();
if (w.pos() >= settlement.block_end) return false;

            settlement.mechanics_marker = mechanics_marker;
            settlement.settlement_marker = settlement_marker;
            settlement.resolved = true;
            switch (settlement.level) {
            case 0: settlement.type_name = "village"; break;
            case 1: settlement.type_name = "town"; break;
            case 2: settlement.type_name = "large_town"; break;
            case 3: settlement.type_name = "city"; break;
            case 4: settlement.type_name = "large_city"; break;
            case 5: settlement.type_name = "huge_city"; break;
            default: settlement.type_name = "unknown"; break;
            }
            for (const RexBuilding& building : settlement.buildings) {
                if (building.name.find("wall") != std::string::npos) settlement.has_walls = true;
            }
            // Carry the validated inner markers into the report.  The record's
            // two framing markers (the mechanics end marker and the
            // SETTLEMENT's own post-mechanics marker) are validated by the
            // layout check above, so they are recorded as well: the edit path
            // rebases exactly this set.
            for (size_t i = 1; i < scratch_state.markers.size(); ++i) {
                state_.markers.push_back(scratch_state.markers[i]);
                ++state_.marker_checks;
            }
            for (size_t pair_marker : {mechanics_marker, settlement_marker}) {
                RexMarkerCheck check;
                check.offset = pair_marker;
                check.declared = uint32_t(int64_t(pair_marker) - int64_t(state_.marker_bias));
                check.section = "settlement.framing";
                check.ok = true;
                state_.markers.push_back(check);
                ++state_.marker_checks;
            }
            return true;
        }
        catch (const std::exception&) {
            settlement.resolved = false;
            settlement.buildings.clear();
            return false;
        }
    }

    // Settlement bodies are resolved after the faction block has been walked:
    // several SETTLEMENT fields are per-faction arrays whose width is
    // saved_num_factions(), which the settlement block itself does not store.
    void resolve_settlements() {
        if (state_.factions.empty()) return;
        w_.begin_section("settlement_bodies");
        for (RexSettlement& settlement : state_.settlements) {
            if (!resolve_settlement(settlement)) ++settlements_unresolved_;
        }
        w_.end_section();
        if (settlements_unresolved_ > 0) {
            state_.warnings.push_back(std::to_string(settlements_unresolved_) +
                                      " settlement record(s) kept opaque: their internal build/queue "
                                      "layout did not validate against SETTLEMENT v" +
                                      std::to_string(header_.version_of("SETTLEMENT")));
        }
    }

    // Post-passes that need both factions and settlements: owner pointer
    // resolution, the flattened non-military character list (`agents`) and the
    // residence/owner consistency checks the UI's Inquisition panel consumes.
    void resolve_owners_and_checks() {
        for (RexSettlement& settlement : state_.settlements) {
            settlement.owner_faction_index = -1;
            settlement.owner_faction_type = -1;
            if (settlement.owner_pointer == 0) continue;
            for (const RexFaction& faction : state_.factions) {
                if (faction.self_pointer == settlement.owner_pointer) {
                    settlement.owner_faction_index = int32_t(faction.index);
                    settlement.owner_faction_type = faction.type;
                    break;
                }
            }
        }
        // Mark character bodyguard units (unit removal must refuse them).
        for (RexFaction& faction : state_.factions) {
            for (RexCharacter& character : faction.characters) {
                if (character.bodyguard_pointer == 0) continue;
                for (RexArmy& army : faction.armies) {
                    for (RexUnit& unit : army.units) {
                        if (unit.saved_pointer == character.bodyguard_pointer) unit.is_bodyguard = true;
                    }
                }
            }
        }
        state_.agents.clear();
        for (const RexFaction& faction : state_.factions) {
            for (const RexCharacter& character : faction.characters) {
                const bool non_military = character.character_type == 0 /*spy*/ ||
                                          character.character_type == 1 /*assassin*/ ||
                                          character.character_type == 2 /*diplomat*/;
                if (!non_military) continue;
                RexWorldState::Agent agent;
                agent.faction = int32_t(faction.index);
                agent.character = int32_t(character.index);
                agent.kind = character.kind;
                agent.name_label = character.name_label;
                agent.sx = character.sx;
                agent.sy = character.sy;
                agent.unique_id = character.unique_id;
                state_.agents.push_back(std::move(agent));
            }
        }
        state_.checks.clear();
        // The owning faction's settlement pointer list must contain the
        // settlement it names as owner (the same cross-check the engine relies
        // on when it relinks settlement lists at load).
        for (const RexFaction& faction : state_.factions) {
            for (uint64_t pointer : faction.settlement_pointers) {
                if (pointer == 0) continue;
                int32_t settlement_index = -1;
                for (const RexSettlement& settlement : state_.settlements) {
                    if (settlement.saved_pointer == pointer) {
                        settlement_index = int32_t(settlement.index);
                        break;
                    }
                }
                if (settlement_index < 0) continue;
                const RexSettlement& settlement = state_.settlements[size_t(settlement_index)];
                if (settlement.owner_pointer == faction.self_pointer) continue;
                RexWorldState::Check check;
                check.code = "settlement_owner_mismatch";
                check.severity = "error";
                check.message = "settlement " + std::to_string(settlement_index) +
                                " is in faction " + std::to_string(faction.index) +
                                "'s settlement list but its saved owner pointer is another faction";
                check.faction = int32_t(faction.index);
                check.settlement = settlement_index;
                state_.checks.push_back(std::move(check));
            }
        }
        // A settlement's saved owner pointer must resolve to a faction.
        for (const RexSettlement& settlement : state_.settlements) {
            if (settlement.owner_pointer == 0 || settlement.owner_faction_index >= 0) continue;
            RexWorldState::Check check;
            check.code = "settlement_owner_mismatch";
            check.severity = "error";
            check.message = "settlement " + std::to_string(settlement.index) + " (" +
                            settlement.name + ") names an owner pointer that is not any faction's " +
                            "saved address";
            check.settlement = int32_t(settlement.index);
            state_.checks.push_back(std::move(check));
        }
        // The engine's residence invariant: an army whose general stands on a
        // settlement tile must belong to the settlement's owner.
        for (const RexFaction& faction : state_.factions) {
            for (const RexArmy& army : faction.armies) {
                if (!army.has_position) continue;
                for (const RexSettlement& settlement : state_.settlements) {
                    if (settlement.sx != army.sx || settlement.sy != army.sy) continue;
                    if (settlement.owner_faction_index < 0 ||
                        settlement.owner_faction_index == int32_t(faction.index)) {
                        continue;
                    }
                    RexWorldState::Check check;
                    check.code = "army_on_foreign_settlement";
                    check.severity = "error";
                    check.message = "army " + std::to_string(army.index) + " of faction " +
                                    std::to_string(faction.index) + " stands on settlement " +
                                    std::to_string(settlement.index) + " owned by faction " +
                                    std::to_string(settlement.owner_faction_index);
                    check.army = int32_t(army.index);
                    check.settlement = int32_t(settlement.index);
                    check.faction = int32_t(faction.index);
                    state_.checks.push_back(std::move(check));
                }
            }
        }
        // A character on a settlement tile with no army link (and not the saved
        // governor) is the "character without an army" warning class.
        for (const RexFaction& faction : state_.factions) {
            for (const RexCharacter& character : faction.characters) {
                if (!character.has_position || character.has_army) continue;
                if (character.garrison_pointer != 0) continue;  // in a settlement/fort residence
                for (const RexSettlement& settlement : state_.settlements) {
                    if (settlement.sx != character.sx || settlement.sy != character.sy) continue;
                    if (settlement.governor_pointer != 0 &&
                        settlement.governor_pointer == character.saved_pointer) {
                        continue;
                    }
                    RexWorldState::Check check;
                    check.code = "character_on_settlement_without_army";
                    check.severity = "warning";
                    check.message = "character " + std::to_string(character.index) + " of faction " +
                                    std::to_string(faction.index) + " stands on settlement " +
                                    std::to_string(settlement.index) + " without an army";
                    check.character = int32_t(character.index);
                    check.settlement = int32_t(settlement.index);
                    check.faction = int32_t(faction.index);
                    state_.checks.push_back(std::move(check));
                }
            }
        }
    }

    // (9) Tail: the post-faction sections are located from the END of the
    // payload.  WORLD::save writes a fixed marker sequence after the faction
    // block: [fog] [LOG_EVENT] [battle sites] [world leaders] [image paths]
    // [advisor/win/names/assist/faction groups/harvests] [LEGION_DB+RELIGION]
    // [script source + state].  The trailer gives the exact world end, so the
    // last markers are enumerated backwards; the fixed-width world-leaders
    // table validates the marker pair around it, and everything else is
    // reported as a named opaque span with the reason it is not transcribed.
    void parse_tail() {
        w_.begin_section("post_faction");
        const size_t tail_start = w_.pos();
        // Enumerate every self-referential word in the tail as a CANDIDATE.  A
        // marker word can only be trusted by the structure around it: an edit
        // that shifts the payload can turn an ordinary data word into an
        // accidental `stored == position` coincidence, so the nearest six
        // backwards hits are not necessarily the engine's markers.  Pick the
        // sequence by the fixed tail relations instead:
        //   script marker: script section parse ends at/before the trailer;
        //   religion marker: nearest candidate below the script marker;
        //   misc marker: nearest candidate below the religion marker;
        //   leaders marker: candidate L below misc with L + 20 in the candidates
        //   (the world-leaders table is 4 x card32 between the pair).
        const int32_t bias = state_.marker_bias;
        std::vector<size_t> candidates;
        for (size_t p = tail_start; p + 4 <= state_.world_end; ++p) {
            if (int64_t(read_u32_at(data_, p)) + int64_t(bias) == int64_t(p)) {
                candidates.push_back(p);
            }
        }
        std::sort(candidates.begin(), candidates.end());
        std::reverse(candidates.begin(), candidates.end());  // nearest to the end first
        const auto is_candidate = [&candidates](size_t p) {
            return std::find(candidates.begin(), candidates.end(), p) != candidates.end();
        };
        // Dry-run of the script section framing: RESOURCE_ID, and when a script
        // is present two sizes followed by the source bytes; the walk must not
        // run past the trailer.
        const auto script_framing_valid = [&](size_t marker) {
            if (marker + 4 > state_.world_end) return false;
            size_t pos = marker + 4;
            if (pos + 2 > state_.world_end) return false;
            const uint32_t resource_length = read_u16_at(data_, pos);
            pos += 2;
            if (resource_length > 4096 || pos + resource_length > state_.world_end) return false;
            pos += resource_length;
            if (resource_length > 1) {  // non-empty RESOURCE_ID: sizes + source bytes
                if (pos + 8 > state_.world_end) return false;
                const int32_t source_size = read_i32_at(data_, pos + 4);
                pos += 8;
                if (source_size < 0 || uint64_t(pos) + uint64_t(source_size) > state_.world_end) {
                    return false;
                }
            }
            return true;
        };
        size_t script_marker = 0;
        for (size_t candidate : candidates) {
            if (script_framing_valid(candidate)) {
                script_marker = candidate;
                break;
            }
        }
        if (script_marker == 0) {
            throw RexParseError("cannot enumerate the post-faction marker sequence from the payload end");
        }
        size_t religion_marker = 0;
        for (size_t candidate : candidates) {
            if (candidate < script_marker) {
                religion_marker = candidate;
                break;
            }
        }
        size_t misc_marker = 0;
        for (size_t candidate : candidates) {
            if (candidate < religion_marker) {
                misc_marker = candidate;
                break;
            }
        }
        size_t leaders_marker = 0;
        size_t images_marker = 0;
        for (size_t candidate : candidates) {
            if (candidate >= misc_marker) continue;
            if (!is_candidate(candidate + 20)) continue;
            leaders_marker = candidate;
            images_marker = candidate + 20;
            break;
        }
        if (religion_marker == 0 || misc_marker == 0 || leaders_marker == 0 ||
            images_marker == 0) {
            throw RexParseError("cannot enumerate the post-faction marker sequence from the payload end");
        }
        // Keep the pre-leaders region end marker in the census (it was part of
        // the previous six-marker sequence); it is not required by the framing.
        size_t pre_leaders_end_marker = 0;
        for (size_t candidate : candidates) {
            if (candidate < leaders_marker) {
                pre_leaders_end_marker = candidate;
                break;
            }
        }
        std::vector<size_t> markers_desc = {script_marker, religion_marker, misc_marker,
                                            images_marker, leaders_marker};
        if (pre_leaders_end_marker != 0) markers_desc.push_back(pre_leaders_end_marker);
        for (size_t i = 0; i < markers_desc.size(); ++i) {
            RexMarkerCheck check;
            check.offset = markers_desc[i];
            check.declared = uint32_t(int64_t(markers_desc[i]) - int64_t(state_.marker_bias));
            check.section = "post_faction.marker[" + std::to_string(i) + "]";
            check.ok = true;
            state_.markers.push_back(check);
            ++state_.marker_checks;
        }

        // world leaders table: NUM_FACTION_SCORE_CATEGORIES x FACTION_TYPE.
        const size_t leaders_start = leaders_marker + 4;
        if (leaders_start + 16 != images_marker) {
            throw RexParseError("world-leaders section does not end on the expected marker (expected " +
                             hex_offset(leaders_start + 16) + ", found " + hex_offset(images_marker) + ")");
        }
        state_.world_leaders_offset = leaders_start;
        for (size_t i = 0; i < NUM_FACTION_SCORE_CATEGORIES; ++i) {
            state_.world_leaders[i] = read_u32_at(data_, leaders_start + i * 4);
        }
        state_.warnings.push_back("post-faction sections before the world-leaders table (fog of war, "
                                  "LOG_EVENT, famous battle sites) are bounded but not transcribed");

        w_.opaque("post_faction.pre_leaders", tail_start, leaders_marker,
                  "fog-of-war tables / LOG_EVENT / famous battle sites; located from the payload tail, "
                  "interior not transcribed");
        w_.opaque("image_paths", images_marker + 4, misc_marker,
                  "CHARACTER_DB::save_image_paths; interior not transcribed");
        w_.opaque("advisor_win_names_assistance_faction_groups_harvests", misc_marker + 4,
                  religion_marker,
                  "advisor verbosity, WIN_CONDITION state, NAME_DB allocations, assistance manager, "
                  "faction groups, slave faction type and harvests; interior not transcribed");
        w_.opaque("legion_db_religion", religion_marker + 4, script_marker,
                  "LEGION_DB::save + RELIGION::save; interior not transcribed");

        // script source + execution state: RESOURCE_ID, then (when a script is
        // present) original/compressed sizes, the source bytes and SCRIPT::save.
        // The section ends exactly at the trailer start.
        w_.seek(script_marker + 4);
        state_.script_start = script_marker;
        state_.script_end = state_.world_end;
        const std::string script_source = w_.resource_id();
        if (!script_source.empty()) {
            w_.i32();  // original source size
            const int32_t source_size = w_.i32();
            if (source_size < 0) throw RexParseError("implausible world script source size");
            w_.skip(size_t(source_size));
            state_.warnings.push_back("world script source and SCRIPT::save state are not transcribed");
        }
        if (w_.pos() > state_.world_end) {
            throw RexParseError("world script section runs past the campaign trailer");
        }
        if (w_.pos() < state_.world_end) {
            w_.opaque("world_script_state", w_.pos(), state_.world_end,
                      "SCRIPT::save execution state not transcribed; ends at the campaign trailer");
            w_.seek(state_.world_end);
        }
        w_.end_section();
    }



    void apply_record_summary(RexCharacter& character) {
        for (const CharacterRecordSummary& record : record_summaries_) {
            if (record.character_pointer != character.saved_pointer) continue;
            character.record_offset = record.record_offset;
            character.record_end = record.record_end;
            character.unique_id = record.unique_id;
            character.name_index = record.name_index;
            character.surname_index = record.surname_index;
            character.name_label = record.name_label;
            character.surname_label = record.surname_label;
            character.age = record.age;
            character.age_offset = record.age_offset;
            character.kills = record.kills;
            character.is_alive = record.is_alive;
            character.is_male = record.is_male;
            character.is_child = record.is_child;
            character.is_faction_leader = record.is_faction_leader;
            character.is_faction_heir = record.is_faction_heir;
            if (character.trait_count_offset == 0) {
                character.trait_count_offset = record.trait_count_offset;
                character.ancillary_count_offset = record.ancillary_count_offset;
            }
            character.traits = record.traits;
            character.ancillaries = record.ancillaries;
            return;
        }
        state_.warnings.push_back("character " + std::to_string(character.index) +
                                  " (pointer " + hex_offset(size_t(character.saved_pointer)) +
                                  ") has no matching CHARACTER_RECORD");
    }

    Walker w_;
    const SaveHeader& header_;
    RexWorldState& state_;
    const std::vector<uint8_t>& data_;
    RexTrailer trailer_;
};

}  // namespace

RexWorldState read_rex_world(const std::vector<uint8_t>& data, const SaveHeader& header) {
    RexWorldState state;
    state.engine = header.engine;
    state.world_version = header.version_of("WORLD");
    if (state.engine != EngineVariant::REX) {
        state.unsupported_reason = "not a REX save (engine variant is not rex)";
        return state;
    }
    if (state.world_version == 0) state.world_version = header.world_version;
    try {
        WorldParser parser(data, header, state);
        parser.run();
        std::sort(state.markers.begin(), state.markers.end(),
                  [](const RexMarkerCheck& a, const RexMarkerCheck& b) {
                      return a.offset < b.offset;
                  });
    }
    catch (const std::exception& error) {
        state.supported = false;
        state.unsupported_reason = std::string("REX world payload walk failed: ") + error.what();
        state.warnings.push_back(state.unsupported_reason);
    }
    return state;
}

// ---------------------------------------------------------------------------
// Data-file name resolution (shared datafiles::Tables)
// ---------------------------------------------------------------------------

void resolve_rex_names(RexWorldState& state, const DataOptions& options) {
    state.data_files = RexWorldState::DataFiling();
    state.data_dirs = options.effective_dirs();
    state.data_paths.clear();
    if (!state.supported || state.data_dirs.empty()) return;
    datafiles::Tables tables;
    tables.load(state.data_dirs);
    state.data_files.traits = tables.traits_ok;
    state.data_files.ancillaries = tables.ancillaries_ok;
    state.data_files.buildings = tables.buildings_ok;
    state.data_files.units = tables.units_ok;
    state.data_files.factions = tables.factions_ok;
    state.data_files.names = tables.names_ok;
    state.data_files.guilds = tables.guilds_ok;
    state.data_files.campaign_db = tables.campaign_db_ok;
    state.data_files.map_regions = tables.map_regions_ok;
    state.data_paths = tables.loaded_paths;
    for (RexFaction& faction : state.factions) {
        if (tables.factions_ok) faction.faction_key = tables.faction_key(faction.type);
        for (RexCharacter& character : faction.characters) {
            character.console_name = tables.full_console_name(character.name_label, character.surname_label);
            character.display_name = tables.full_display_name(character.name_label, character.surname_label);
            for (RexTrait& trait : character.traits) {
                trait.name = tables.trait_name(trait.id);
                trait.level = tables.trait_level_from_points(trait.id, trait.points);
            }
            for (RexAncillary& ancillary : character.ancillaries) {
                ancillary.name = tables.ancillary_name(ancillary.id);
            }
        }
        for (RexArmy& army : faction.armies) {
            for (RexUnit& unit : army.units) {
                unit.id = tables.unit_index(unit.name);
                if (unit.id >= 0) {
                    unit.display_name = tables.unit_name(unit.id);
                    if (unit.display_name.empty()) unit.display_name = unit.name;
                }
            }
        }
    }
    for (RexSettlement& settlement : state.settlements) {
        for (RexBuilding& building : settlement.buildings) {
            building.id = tables.building_index(building.name);
            if (building.id >= 0) {
                building.level_name = tables.building_level_name(building.id, building.level);
                const std::string chain = tables.building_name(building.id);
                if (!chain.empty()) building.type_name = chain;
                else if (!building.level_name.empty()) building.type_name = building.level_name;
                else building.type_name = building.name;
            }
        }
    }
}

RexWorldState read_rex_world(const std::vector<uint8_t>& data, const SaveHeader& header,
                             const DataOptions& options) {
    RexWorldState state = read_rex_world(data, header);
    resolve_rex_names(state, options);
    return state;
}

// ---------------------------------------------------------------------------
// JSON report
// ---------------------------------------------------------------------------

namespace {

void append_value_offset(std::ostringstream& out, const char* key, int64_t value, size_t offset) {
    out << ",\"" << key << "\":{\"value\":" << value << ",\"offset\":" << offset << "}";
}

}  // namespace

std::string rex_report_json(const RexWorldState& state, bool include_layout) {
    std::ostringstream out;
    out << "{";
    out << "\"supported\":" << (state.supported ? "true" : "false") << ",";
    out << "\"engine\":\"rex\",";
    out << "\"world_version\":" << state.world_version;
    if (!state.unsupported_reason.empty()) {
        out << ",\"reason\":" << json_string(state.unsupported_reason);
    }
    if (!state.supported) {
        out << ",\"warnings\":[";
        for (size_t i = 0; i < state.warnings.size(); ++i) {
            if (i) out << ",";
            out << json_string(state.warnings[i]);
        }
        out << "]}";
        return out.str();
    }
    out << ",\"marker_scan_count\":" << state.marker_scan_count;
    out << ",\"marker_checks\":" << state.marker_checks;
    out << ",\"marker_failures\":" << state.marker_failures;
    append_value_offset(out, "turn_number", state.turn_number, state.turn_number_offset);
    append_value_offset(out, "year", state.year, state.year_offset);
    out << ",\"season\":{\"value\":" << state.season << ",\"offset\":" << state.season_offset
        << ",\"name\":" << json_string(winter_spring_summer_autumn(uint32_t(state.season))) << "}";
    out << ",\"turns_per_year\":" << state.turns_per_year;
    out << ",\"turn_in_year\":" << state.turn_in_year;
    out << ",\"factions_block\":[" << state.factions_block_start << "," << state.factions_block_end
        << "," << state.faction_slots << "]";
    out << ",\"data_checksum\":{\"offset\":0,\"stored\":0,\"simple\":false,"
           "\"present\":false}";
    out << ",\"checksum\":{\"offset\":0,\"covered_start\":0,\"seed\":0,\"stored\":0,\"computed\":0,"
           "\"verified\":false,\"present\":false}";

    // world / player / parameter evidence
    out << ",\"rex\":{";
    out << "\"world_start\":" << state.world_start << ",\"world_end\":" << state.world_end;
    out << ",\"file_magic\":\"0x" << std::hex << state.file_magic << std::dec << "\"";
    out << ",\"marker_bias\":" << state.marker_bias;
    out << ",\"class_versions\":{";
    for (size_t i = 0; i < state.class_versions.size(); ++i) {
        if (i) out << ",";
        out << json_string(state.class_versions[i].first) << ":" << state.class_versions[i].second;
    }
    out << "}";
    out << ",\"num_human_players\":" << state.num_human_players;
    out << ",\"players\":[";
    for (size_t i = 0; i < state.players.size(); ++i) {
        if (i) out << ",";
        out << "{\"in_battle\":" << (state.players[i].in_battle ? "true" : "false")
            << ",\"completed_phase\":" << (state.players[i].completed_phase ? "true" : "false")
            << ",\"autoresolve_chosen\":" << (state.players[i].autoresolve_chosen ? "true" : "false")
            << ",\"autoresolve\":" << (state.players[i].autoresolve ? "true" : "false")
            << ",\"faction_type\":" << state.players[i].faction_type << "}";
    }
    out << "],\"human_faction_mask\":[";
    for (size_t i = 0; i < state.human_faction_mask.size(); ++i) {
        if (i) out << ",";
        out << state.human_faction_mask[i];
    }
    out << "],\"playable_faction_mask\":[";
    for (size_t i = 0; i < state.playable_faction_mask.size(); ++i) {
        if (i) out << ",";
        out << state.playable_faction_mask[i];
    }
    out << "],\"present_faction_mask\":[";
    for (size_t i = 0; i < state.present_faction_mask.size(); ++i) {
        if (i) out << ",";
        out << state.present_faction_mask[i];
    }
    out << "],\"turn_faction_index\":" << state.turn_faction_index;
    out << ",\"turn_faction_pointer\":" << state.turn_faction_pointer;
    out << ",\"campaign_difficulties\":[";
    for (size_t i = 0; i < state.campaign_difficulties.size(); ++i) {
        if (i) out << ",";
        out << state.campaign_difficulties[i];
    }
    out << "],\"battle_difficulties\":[";
    for (size_t i = 0; i < state.battle_difficulties.size(); ++i) {
        if (i) out << ",";
        out << state.battle_difficulties[i];
    }
    out << "],\"strat_tick_count\":" << state.strat_tick_count;
    out << ",\"file_name\":" << json_string(state.file_name);
    out << ",\"fog_of_war\":" << (state.fog_of_war ? "true" : "false");
    out << ",\"rand_state\":" << state.rand_state << ",\"rand_state_offset\":" << state.rand_state_offset;
    out << ",\"marian_reforms\":" << (state.marian_reforms ? "true" : "false");
    out << ",\"marian_reforms_disabled\":" << (state.marian_reforms_disabled ? "true" : "false");
    out << ",\"rebelling_characters\":" << (state.rebelling_characters ? "true" : "false");
    out << ",\"gladiator_uprising_disabled\":" << (state.gladiator_uprising_disabled ? "true" : "false");
    out << ",\"night_battles_enabled\":" << (state.night_battles_enabled ? "true" : "false");
    out << ",\"brigand_spawn_rate\":" << state.brigand_spawn_rate;
    out << ",\"pirate_spawn_rate\":" << state.pirate_spawn_rate;
    out << ",\"free_upkeep_forts\":" << state.free_upkeep_forts;
    out << ",\"free_upkeep_forts_permanent\":" << state.free_upkeep_forts_permanent;
    out << ",\"unit_upkeep_multiplier\":" << state.unit_upkeep_multiplier;
    out << ",\"unit_cost_multiplier\":" << state.unit_cost_multiplier;
    out << ",\"building_cost_multiplier\":" << state.building_cost_multiplier;
    out << ",\"romano_british_have_emerged\":" << (state.romano_british_have_emerged ? "true" : "false");
    out << ",\"show_date_as_turns_remaining\":"
        << (state.show_date_as_turns_remaining ? "true" : "false");
    out << ",\"first_time_call\":" << (state.first_time_call ? "true" : "false");
    out << ",\"turn_start_pending\":" << (state.turn_start_pending ? "true" : "false")
        << ",\"turn_start_pending_first\":" << (state.turn_start_pending_first ? "true" : "false")
        << ",\"turn_start_pending_offset\":" << state.turn_start_pending_offset;
    out << ",\"settlements_taken\":" << state.settlements_taken_count
        << ",\"settlements_taken_offset\":" << state.settlements_taken_offset;
    out << ",\"land_bridges\":" << (state.land_bridges ? "true" : "false")
        << ",\"land_bridges_offset\":" << state.land_bridges_offset
        << ",\"map_params_version\":" << state.map_params_version;
    out << ",\"season_sequence\":[";
    for (size_t i = 0; i < state.season_sequence.size(); ++i) {
        if (i) out << ",";
        out << state.season_sequence[i];
    }
    out << "],\"world_map\":{\"streamed_tiles\":" << state.world_map_streamed_tiles
        << ",\"regions\":" << state.world_map_regions << ",\"start\":" << state.world_map_start
        << ",\"end\":" << state.world_map_end << "}";
    out << ",\"campaign_map\":{\"start\":" << state.campaign_map_start
        << ",\"end\":" << state.campaign_map_end << "}";
    out << ",\"managers\":{\"start\":" << state.managers_start << ",\"end\":" << state.managers_end
        << ",\"events\":" << state.manager_event_count
        << ",\"resources\":" << state.manager_resource_count
        << ",\"landmarks\":" << state.manager_landmark_count
        << ",\"roads\":" << state.manager_road_count
        << ",\"road_plan_links\":" << state.road_plan_links
        << ",\"road_plan\":[" << state.road_plan_start << "," << state.road_plan_end << "]"
        << ",\"diplomacy_factions\":" << state.manager_diplomacy_factions << "}";
    out << ",\"settlements_block\":{\"start\":" << state.settlements_start
        << ",\"end\":" << state.settlements_end << ",\"count\":" << state.settlement_count
        << ",\"ports\":" << state.port_count << ",\"forts\":" << state.fort_count
        << ",\"watchtowers\":" << state.watchtower_count
        << ",\"mercenary_pools\":" << state.mercenary_pool_count << "}";
    out << ",\"fog_table_count\":" << state.fog_table_count;
    out << ",\"log_event_count\":" << state.log_event_count;
    out << ",\"world_leaders\":[";
    for (size_t i = 0; i < NUM_FACTION_SCORE_CATEGORIES; ++i) {
        if (i) out << ",";
        out << int32_t(state.world_leaders[i]);
    }
    out << "],\"world_leaders_offset\":" << state.world_leaders_offset;
    out << ",\"script\":{\"start\":" << state.script_start << ",\"end\":" << state.script_end << "}";
    out << ",\"unit_id_note\":\"unit_details[].id is the unit slot index inside its army; "
           "type_id is the export_descr_unit index when name tables were loaded\"";
    out << ",\"data_dirs\":[";
    for (size_t i = 0; i < state.data_dirs.size(); ++i) {
        if (i) out << ",";
        out << json_string(state.data_dirs[i]);
    }
    out << "],\"data_paths\":[";
    for (size_t i = 0; i < state.data_paths.size(); ++i) {
        if (i) out << ",";
        out << json_string(state.data_paths[i]);
    }
    out << "]";
    out << "}";  // rex

    // trailer
    out << ",\"trailer\":{";
    if (state.trailer.present) {
        out << "\"present\":true,\"start\":" << state.trailer.start << ",\"end\":" << state.trailer.end
            << ",\"body_bytes\":" << state.trailer.declared_body_bytes
            << ",\"ends_at_eof\":" << (state.trailer.ends_at_eof ? "true" : "false")
            << ",\"tables\":{\"unit\":" << state.trailer.unit_table
            << ",\"army\":" << state.trailer.army_table
            << ",\"building\":" << state.trailer.building_table
            << ",\"character\":" << state.trailer.character_table
            << ",\"settlement\":" << state.trailer.settlement_table << "}"
            << ",\"character_record_floor\":" << state.trailer.character_record_floor
            << ",\"script_block\":{\"start\":" << state.trailer.script_block_start
            << ",\"version\":" << state.trailer.script_block_version
            << ",\"payload_bytes\":" << state.trailer.script_payload_bytes
            << ",\"flags\":" << state.trailer.script_flags
            << ",\"rng_bytes\":" << state.trailer.script_rng_bytes
            << ",\"vm_count\":" << state.trailer.script_vm_count
            << ",\"file_count\":" << state.trailer.script_file_count << "}"
            << ",\"rucf\":{\"present\":" << (state.trailer.rucf_present ? "true" : "false")
            << ",\"payload_bytes\":" << state.trailer.rucf_payload_bytes << "},";
        out << "\"warnings\":[";
        for (size_t i = 0; i < state.trailer.warnings.size(); ++i) {
            if (i) out << ",";
            out << json_string(state.trailer.warnings[i]);
        }
        out << "]";
    }
    else {
        out << "\"present\":false";
    }
    out << "}";

    // factions
    out << ",\"factions\":[";
    for (size_t f = 0; f < state.factions.size(); ++f) {
        const RexFaction& faction = state.factions[f];
        if (f) out << ",";
        out << "{\"index\":" << faction.index << ",\"type\":" << faction.type
            << ",\"name\":\"\",\"name_label\":\"\""
            << ",\"faction_key\":" << json_string(faction.faction_key)
            << ",\"culture\":" << json_string(faction.culture)
            << ",\"block\":[" << faction.block_start << "," << faction.block_end << "]"
            << ",\"pointer\":" << faction.self_pointer;
        if (faction.treasury_offset) {
            append_value_offset(out, "treasury", faction.treasury, faction.treasury_offset);
            append_value_offset(out, "denari_per_turn", faction.denari_per_turn,
                                faction.denari_per_turn_offset);
        }
        if (faction.previous_turns_denari_offset) {
            append_value_offset(out, "previous_turns_denari", faction.previous_turns_denari,
                                faction.previous_turns_denari_offset);
        }
        if (faction.status_offset) {
            append_value_offset(out, "status", faction.status, faction.status_offset);
        }
        out << ",\"has_ai\":" << (faction.has_ai ? "true" : "false");
        if (faction.has_ai) out << ",\"ai_type\":" << faction.ai_type;
        out << ",\"settlements\":" << faction.settlements_effective
            << ",\"settlement_count_word\":" << faction.settlement_count
            << ",\"settlement_list\":[";
        for (size_t i = 0; i < faction.settlement_pointers.size(); ++i) {
            if (i) out << ",";
            int32_t settlement_index = -1;
            for (const RexSettlement& settlement : state.settlements) {
                if (settlement.saved_pointer == faction.settlement_pointers[i]) {
                    settlement_index = int32_t(settlement.index);
                    break;
                }
            }
            out << settlement_index;
        }
        out << "]"
            << ",\"character_records\":" << faction.character_record_count
            << ",\"characters\":[";
        for (size_t c = 0; c < faction.characters.size(); ++c) {
            const RexCharacter& character = faction.characters[c];
            if (c) out << ",";
            out << "{\"index\":" << character.index
                << ",\"kind\":" << json_string(character.kind)
                << ",\"type\":" << character.character_type
                << ",\"unique_id\":" << character.unique_id
                << ",\"name_label\":" << json_string(character.name_label)
                << ",\"surname_label\":" << json_string(character.surname_label)
                << ",\"console_name\":" << json_string(character.console_name)
                << ",\"display_name\":" << json_string(character.display_name)
                << ",\"name_index\":" << character.name_index
                << ",\"surname_index\":" << character.surname_index;
            append_value_offset(out, "age", character.age, character.age_offset);
            out << ",\"kills\":" << character.kills
                << ",\"is_alive\":" << (character.is_alive ? "true" : "false")
                << ",\"is_male\":" << (character.is_male ? "true" : "false")
                << ",\"is_faction_leader\":" << (character.is_faction_leader ? "true" : "false")
                << ",\"is_faction_heir\":" << (character.is_faction_heir ? "true" : "false")
                << ",\"army_index\":" << character.army_index
                << ",\"has_position\":" << (character.has_position ? "true" : "false")
                << ",\"sx\":" << character.sx << ",\"sy\":" << character.sy
                << ",\"sx_offset\":" << character.sx_offset << ",\"sy_offset\":" << character.sy_offset
                << ",\"pointer\":" << character.saved_pointer
                << ",\"block\":[" << character.block_start << "," << character.block_end << "]"
                << ",\"record\":[" << character.record_offset << "," << character.record_end << "]"
                << ",\"traits\":[";
            for (size_t t = 0; t < character.traits.size(); ++t) {
                if (t) out << ",";
                out << "{\"id\":" << character.traits[t].id
                    << ",\"points\":" << character.traits[t].points
                    << ",\"points_offset\":" << character.traits[t].points_offset
                    << ",\"level\":" << character.traits[t].level;
                if (!character.traits[t].name.empty()) {
                    out << ",\"name\":" << json_string(character.traits[t].name);
                }
                out << "}";
            }
            out << "],\"ancillaries\":[";
            for (size_t a = 0; a < character.ancillaries.size(); ++a) {
                if (a) out << ",";
                out << "{\"id\":" << character.ancillaries[a].id;
                if (!character.ancillaries[a].name.empty()) {
                    out << ",\"name\":" << json_string(character.ancillaries[a].name);
                }
                out << "}";
            }
            out << "],\"trait_count_offset\":" << character.trait_count_offset
                << ",\"ancillary_count_offset\":" << character.ancillary_count_offset << "}";
        }
        out << "],\"armies\":[";
        for (size_t a = 0; a < faction.armies.size(); ++a) {
            const RexArmy& army = faction.armies[a];
            if (a) out << ",";
            out << "{\"index\":" << army.index << ",\"pointer\":" << army.saved_pointer
                << ",\"units\":" << army.unit_count
                << ",\"unit_count_offset\":" << army.unit_count_offset
                << ",\"units_offset\":" << army.units_offset
                << ",\"is_navy\":" << (army.is_navy ? "true" : "false")
                << ",\"is_general\":" << (army.is_general ? "true" : "false")
                << ",\"has_position\":" << (army.has_position ? "true" : "false")
                << ",\"sx\":" << army.sx << ",\"sy\":" << army.sy
                << ",\"tile\":[" << (army.has_position ? army.sx : -1) << ","
                << (army.has_position ? army.sy : -1) << "]"
                << ",\"general\":" << army.general_pointer
                << ",\"block\":[" << army.block_start << "," << army.block_end << "]"
                << ",\"unit_details\":[";
            for (size_t u = 0; u < army.units.size(); ++u) {
                if (u) out << ",";
                // `id` is the unit slot index inside the army (REX does not load
                // the unit-description database, so this is the addressable
                // handle the edit API uses; M2 reports the db index here).
                out << "{\"id\":" << u
                    << ",\"name\":" << json_string(army.units[u].name)
                    << ",\"type_id\":" << army.units[u].id;
                if (!army.units[u].display_name.empty()) {
                    out << ",\"display_name\":" << json_string(army.units[u].display_name);
                }
                out << ",\"count\":" << army.units[u].count
                    << ",\"count_offset\":" << army.units[u].count_offset
                    << ",\"roster_count\":" << army.units[u].roster_count
                    << ",\"starting\":" << army.units[u].starting_soldiers
                    << ",\"experience\":" << army.units[u].experience
                    << ",\"record\":[" << army.units[u].record_start << ","
                    << army.units[u].record_end << "]"
                    << ",\"named_general\":" << (army.units[u].named_general_pointer != 0 ? "true" : "false")
                    << ",\"bodyguard\":" << (army.units[u].is_bodyguard ? "true" : "false")
                    << "}";
            }
            out << "]}";
        }
        out << "]}";
    }
    out << "],\"settlements\":[";
    for (size_t s = 0; s < state.settlements.size(); ++s) {
        const RexSettlement& settlement = state.settlements[s];
        if (s) out << ",";
        out << "{\"index\":" << settlement.index << ",\"plan_id\":" << json_string(settlement.plan_id)
            << ",\"name\":" << json_string(settlement.name)
            << ",\"label\":" << json_string(settlement.label)
            << ",\"level\":" << settlement.level
            << ",\"level_offset\":" << settlement.level_offset
            << ",\"castle\":" << (settlement.castle ? "true" : "false")
            << ",\"castle_offset\":0"
            << ",\"type_name\":" << json_string(settlement.type_name)
            << ",\"has_walls\":" << (settlement.has_walls ? "true" : "false")
            << ",\"fortification_level\":-1"
            << ",\"owner_faction\":" << settlement.owner_faction_index
            << ",\"owner_faction_type\":" << settlement.owner_faction_type
            << ",\"owner_pointer\":" << settlement.owner_pointer
            << ",\"owner_pointer_offset\":" << settlement.owner_pointer_offset
            << ",\"previous_owner\":" << settlement.previous_owner_type
            << ",\"previous_owner_offset\":" << settlement.previous_owner_offset
            << ",\"governor\":" << (settlement.governor_pointer != 0 ? "true" : "false")
            << ",\"port\":" << (settlement.port_pointer != 0 ? "true" : "false")
            << ",\"resolved\":" << (settlement.resolved ? "true" : "false")
            << ",\"sx\":" << settlement.sx << ",\"sy\":" << settlement.sy
            << ",\"tile\":[" << settlement.sx << "," << settlement.sy << "]"
            << ",\"display\":" << (settlement.display ? "true" : "false")
            << ",\"block\":[" << settlement.block_start << "," << settlement.block_end << "]"
            << ",\"mechanics_marker\":" << settlement.mechanics_marker
            << ",\"head_end\":" << settlement.head_end
            << ",\"queue_state\":" << int(settlement.queue_state)
            << ",\"buildings_count_offset\":" << settlement.buildings_count_offset
            << ",\"buildings_end\":" << settlement.buildings_end;
        out << ",\"population\":{\"value\":" << settlement.population
            << ",\"offset\":" << settlement.population_offset << "}";
        out << ",\"previous_population\":{\"value\":" << settlement.previous_population
            << ",\"offset\":" << settlement.previous_population_offset << "}";
        out << ",\"buildings\":[";
        for (size_t b = 0; b < settlement.buildings.size(); ++b) {
            const RexBuilding& building = settlement.buildings[b];
            if (b) out << ",";
            out << "{\"id\":" << building.id << ",\"name\":" << json_string(building.name)
                << ",\"level\":" << building.level
                << ",\"plugins\":" << building.plugin_count;
            if (!building.level_name.empty()) {
                out << ",\"level_name\":" << json_string(building.level_name);
            }
            out << ",\"type_name\":" << json_string(building.type_name)
                << ",\"level_offset\":" << building.level_offset
                << ",\"record\":[" << building.record_offset << "," << building.record_end
                << "]}";
        }
        out << "]}";
    }
    out << "]";

    // top-level agents / checks / data_files (WEB_API v2 additive keys)
    out << ",\"agents\":[";
    for (size_t i = 0; i < state.agents.size(); ++i) {
        const RexWorldState::Agent& agent = state.agents[i];
        if (i) out << ",";
        out << "{\"faction\":" << agent.faction << ",\"character\":" << agent.character
            << ",\"kind\":" << json_string(agent.kind)
            << ",\"name\":" << json_string(agent.name_label)
            << ",\"unique_id\":" << agent.unique_id
            << ",\"sx\":" << agent.sx << ",\"sy\":" << agent.sy << "}";
    }
    out << "],\"checks\":[";
    for (size_t i = 0; i < state.checks.size(); ++i) {
        const RexWorldState::Check& check = state.checks[i];
        if (i) out << ",";
        out << "{\"code\":" << json_string(check.code)
            << ",\"severity\":" << json_string(check.severity)
            << ",\"message\":" << json_string(check.message)
            << ",\"indices\":{\"faction\":" << check.faction
            << ",\"character\":" << check.character
            << ",\"army\":" << check.army
            << ",\"settlement\":" << check.settlement << "}}";
    }
    out << "],\"data_files\":{\"traits\":"
        << (state.data_files.traits ? "true" : "false")
        << ",\"ancillaries\":" << (state.data_files.ancillaries ? "true" : "false")
        << ",\"buildings\":" << (state.data_files.buildings ? "true" : "false")
        << ",\"units\":" << (state.data_files.units ? "true" : "false")
        << ",\"factions\":" << (state.data_files.factions ? "true" : "false")
        << ",\"names\":" << (state.data_files.names ? "true" : "false")
        << ",\"guilds\":" << (state.data_files.guilds ? "true" : "false")
        << ",\"campaign_db\":" << (state.data_files.campaign_db ? "true" : "false")
        << ",\"map_regions\":" << (state.data_files.map_regions ? "true" : "false") << "}";

    out << ",\"warnings\":[";
    for (size_t i = 0; i < state.warnings.size(); ++i) {
        if (i) out << ",";
        out << json_string(state.warnings[i]);
    }
    out << "]";

    if (include_layout) {
        out << ",\"sections\":[";
        for (size_t i = 0; i < state.sections.size(); ++i) {
            if (i) out << ",";
            out << "{\"name\":" << json_string(state.sections[i].name)
                << ",\"start\":" << state.sections[i].start << ",\"end\":" << state.sections[i].end
                << "}";
        }
        out << "],\"markers\":[";
        for (size_t i = 0; i < state.markers.size(); ++i) {
            if (i) out << ",";
            out << "{\"offset\":" << state.markers[i].offset << ",\"declared\":"
                << state.markers[i].declared << ",\"ok\":"
                << (state.markers[i].ok ? "true" : "false") << ",\"section\":"
                << json_string(state.markers[i].section) << "}";
        }
        out << "],\"opaque_blocks\":[";
        for (size_t i = 0; i < state.opaque_blocks.size(); ++i) {
            if (i) out << ",";
            out << "{\"name\":" << json_string(state.opaque_blocks[i].name)
                << ",\"start\":" << state.opaque_blocks[i].start
                << ",\"end\":" << state.opaque_blocks[i].end
                << ",\"reason\":" << json_string(state.opaque_blocks[i].reason) << "}";
        }
        out << "]";
    }
    out << "}";
    return out.str();
}

// ---------------------------------------------------------------------------
// Fixed-width edit application
// ---------------------------------------------------------------------------

namespace {

void rex_write_u32(std::vector<uint8_t>& data, size_t offset, uint32_t value,
                   size_t world_start, size_t world_end) {
    if (offset < world_start || offset + 4 > world_end || offset + 4 > data.size()) {
        std::ostringstream out;
        out << "REX edit target offset " << offset << " is outside the world payload";
        throw RexParseError(out.str());
    }
    for (int i = 0; i < 4; ++i) data[offset + size_t(i)] = uint8_t((value >> (8 * i)) & 0xFF);
}

void rex_write_i32(std::vector<uint8_t>& data, size_t offset, int32_t value,
                   size_t world_start, size_t world_end) {
    rex_write_u32(data, offset, uint32_t(value), world_start, world_end);
}

}  // namespace

std::vector<uint8_t> apply_rex_edits(const std::vector<uint8_t>& data, const RexWorldState& state,
                                     const RexEdit& edit) {
    if (!state.supported) {
        throw RexParseError("REX save is not supported by the parser: " + state.unsupported_reason);
    }
    std::vector<uint8_t> out = data;
    const size_t world_start = state.world_start;
    const size_t world_end = state.world_end;
    if (edit.set_turn) {
        rex_write_u32(out, state.turn_number_offset, edit.turn, world_start, world_end);
    }
    if (edit.set_year) {
        rex_write_i32(out, state.year_offset, edit.year, world_start, world_end);
    }
    if (edit.set_season) {
        if (edit.season < 0 || edit.season > 3) throw RexParseError("season must be 0..3");
        rex_write_u32(out, state.season_offset, uint32_t(edit.season), world_start, world_end);
    }
    for (const RexFactionEdit& faction_edit : edit.factions) {
        if (faction_edit.index >= state.factions.size()) {
            throw RexParseError("faction index out of range: " + std::to_string(faction_edit.index));
        }
        const RexFaction& faction = state.factions[faction_edit.index];
        if (faction_edit.set_gold) {
            if (faction.treasury_offset == 0) {
                throw RexParseError("faction " + std::to_string(faction_edit.index) +
                                 " has no located treasury offset");
            }
            rex_write_i32(out, faction.treasury_offset, faction_edit.gold, world_start, world_end);
        }
        if (faction_edit.set_status) {
            if (faction.status_offset == 0) {
                throw RexParseError("faction " + std::to_string(faction_edit.index) +
                                 " has no located status offset");
            }
            rex_write_i32(out, faction.status_offset, faction_edit.status, world_start, world_end);
        }
    }
    for (const RexCharacterEdit& character_edit : edit.characters) {
        if (character_edit.faction >= state.factions.size()) {
            throw RexParseError("character edit: faction index out of range");
        }
        const RexFaction& faction = state.factions[character_edit.faction];
        if (character_edit.character >= faction.characters.size()) {
            throw RexParseError("character edit: character index out of range");
        }
        const RexCharacter& character = faction.characters[character_edit.character];
        if (character_edit.set_age) {
            rex_write_u32(out, character.age_offset, uint32_t(character_edit.age), world_start,
                          world_end);
        }
        if (character_edit.set_position) {
            rex_write_u32(out, character.sx_offset, uint32_t(character_edit.sx), world_start,
                          world_end);
            rex_write_u32(out, character.sy_offset, uint32_t(character_edit.sy), world_start,
                          world_end);
        }
        for (const RexTraitPointsEdit& trait_edit : character_edit.traits) {
            bool found = false;
            for (const RexTrait& trait : character.traits) {
                if (trait.id != trait_edit.id) continue;
                rex_write_i32(out, trait.points_offset, trait_edit.points, world_start, world_end);
                found = true;
                break;
            }
            if (!found) {
                throw RexParseError("character " + std::to_string(character_edit.character) +
                                 " has no trait id " + std::to_string(trait_edit.id) +
                                 "; adding traits is a structural edit (not enabled yet)");
            }
        }
    }
    for (const RexUnitCountEdit& unit_edit : edit.units) {
        if (unit_edit.faction >= state.factions.size()) {
            throw RexParseError("unit edit: faction index out of range");
        }
        const RexFaction& faction = state.factions[unit_edit.faction];
        if (unit_edit.army >= faction.armies.size()) {
            throw RexParseError("unit edit: army index out of range");
        }
        const RexArmy& army = faction.armies[unit_edit.army];
        if (unit_edit.unit >= army.units.size()) {
            throw RexParseError("unit edit: unit index out of range");
        }
        rex_write_i32(out, army.units[unit_edit.unit].count_offset, unit_edit.count, world_start,
                      world_end);
    }
    return out;
}

}  // namespace savedit
