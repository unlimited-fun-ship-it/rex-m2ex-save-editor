#include "save_format.hpp"

#include "editions.hpp"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace savedit {
namespace {

struct Reader {
    const std::vector<uint8_t>& data;
    size_t pos = 0;

    uint8_t u8() {
        if (pos + 1 > data.size()) throw std::runtime_error("truncated u8");
        return data[pos++];
    }
    uint16_t u16() {
        if (pos + 2 > data.size()) throw std::runtime_error("truncated u16");
        const uint16_t v = uint16_t(data[pos]) | (uint16_t(data[pos + 1]) << 8);
        pos += 2;
        return v;
    }
    uint32_t u32() {
        if (pos + 4 > data.size()) throw std::runtime_error("truncated u32");
        const uint32_t v = uint32_t(data[pos]) | (uint32_t(data[pos + 1]) << 8) |
                           (uint32_t(data[pos + 2]) << 16) | (uint32_t(data[pos + 3]) << 24);
        pos += 4;
        return v;
    }
    int32_t i32() { return int32_t(u32()); }
    float f32() {
        const uint32_t bits = u32();
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    std::string cstr() {
        const auto end = std::find(data.begin() + pos, data.end(), uint8_t(0));
        if (end == data.end()) throw std::runtime_error("unterminated cstring");
        std::string out(reinterpret_cast<const char*>(data.data() + pos), size_t(end - (data.begin() + pos)));
        pos = size_t(end - data.begin()) + 1;
        return out;
    }
};

void append_u16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(uint8_t(v & 0xFF));
    out.push_back(uint8_t((v >> 8) & 0xFF));
}
void append_u32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t((v >> (8 * i)) & 0xFF));
}
void append_i32(std::vector<uint8_t>& out, int32_t v) { append_u32(out, uint32_t(v)); }
void append_cstr(std::vector<uint8_t>& out, const std::string& text) {
    out.insert(out.end(), text.begin(), text.end());
    out.push_back(0);
}

uint32_t read_u32_at(const std::vector<uint8_t>& data, size_t pos) {
    return uint32_t(data[pos]) | (uint32_t(data[pos + 1]) << 8) | (uint32_t(data[pos + 2]) << 16) |
           (uint32_t(data[pos + 3]) << 24);
}
void write_u32_at(std::vector<uint8_t>& data, size_t pos, uint32_t v) {
    for (int i = 0; i < 4; ++i) data[pos + i] = uint8_t((v >> (8 * i)) & 0xFF);
}

SaveHeader parse_inner(const std::vector<uint8_t>& data, size_t offset) {
    Reader r{data, offset};
    SaveHeader header;
    header.magic = r.u16();
    if (header.magic != MAGIC_V1 && header.magic != MAGIC_V2 && header.magic != MAGIC_V3) {
        throw std::runtime_error("unrecognised save magic");
    }
    const uint32_t max_key_len = r.u32();
    const uint32_t count = r.u32();
    if (max_key_len > 4096 || count > 1'000'000) throw std::runtime_error("implausible version registry");
    for (uint32_t i = 0; i < count; ++i) {
        std::string key = r.cstr();
        if (key.size() > max_key_len) throw std::runtime_error("version key longer than declared max");
        header.versions.emplace_back(std::move(key), r.u32());
    }
    header.enum_width = r.u16();
    if (header.enum_width != 1 && header.enum_width != 2 && header.enum_width != 4 && header.enum_width != 8) {
        throw std::runtime_error("implausible enum width");
    }

    if (header.magic == MAGIC_V3) {
        const uint32_t block_version = r.u32();
        if (block_version < 1 || block_version > 3) throw std::runtime_error("unsupported metadata version");
        header.marker_bias = block_version >= 3 ? r.i32() : 0;
        const uint32_t office_count = r.u32();
        if (office_count > 256) throw std::runtime_error("implausible office count");
        for (uint32_t i = 0; i < office_count; ++i) {
            Office office;
            office.id = r.cstr();
            office.title_key = r.cstr();
            office.description_key = r.cstr();
            office.rank = r.u32();
            office.quantity = r.u32();
            office.duration = r.u32();
            office.sittings = r.i32();
            uint32_t n = r.u32();
            if (n > 64) throw std::runtime_error("implausible restriction count");
            for (uint32_t k = 0; k < n; ++k) office.restrictions.push_back(r.cstr());
            n = r.u32();
            if (n > 64) throw std::runtime_error("implausible benefit count");
            for (uint32_t k = 0; k < n; ++k) office.benefits.push_back(r.cstr());
            header.offices.push_back(std::move(office));
        }
        if (block_version >= 2) {
            const uint32_t mode_count = r.u32();
            if (mode_count > 64) throw std::runtime_error("implausible role mode count");
            for (uint32_t i = 0; i < mode_count; ++i) {
                RoleMode mode;
                mode.scope = r.cstr();
                mode.role = r.cstr();
                mode.override_mode = r.u32() != 0;
                header.role_modes.push_back(std::move(mode));
            }
            const uint32_t assignment_count = r.u32();
            if (assignment_count > 256) throw std::runtime_error("implausible role assignment count");
            for (uint32_t i = 0; i < assignment_count; ++i) {
                RoleAssignment assignment;
                assignment.scope = r.cstr();
                assignment.role = r.cstr();
                assignment.holder = r.cstr();
                const uint32_t n = r.u32();
                if (n > 256) throw std::runtime_error("implausible subject count");
                for (uint32_t k = 0; k < n; ++k) assignment.subjects.push_back(r.cstr());
                header.role_assignments.push_back(std::move(assignment));
            }
        }
    }

    header.wrapper_size = uint32_t(offset);
    if (offset != 0) {
        header.wrapper_version = uint8_t(data[0] & 0x7F);
        header.wrapper_completed = data[0] < 128;
    }
    else {
        header.wrapper_version = 0;
        header.wrapper_completed = true;
    }
    header.world_start = uint32_t(r.pos);
    header.world_size = uint32_t(data.size() - r.pos);
    header.world_version = header.version_of("WORLD");
    if (header.world_version == 0) {
        // Registry entries can be zero-valued legally; fall back to the key set.
        for (const auto& entry : header.versions) {
            if (entry.first == "WORLD") header.world_version = entry.second;
        }
    }
    // Engine variant: the two trees write disjoint subsystem version keys.
    if (header.version_of("RELIGION_SAVE") || header.version_of("SETTLEMENT_MECHANICS") ||
        header.version_of("MISSION_FACTORY") || header.version_of("SETTLEMENT_BUILDINGS")) {
        header.engine = EngineVariant::M2EX;
    }
    else if (header.version_of("AI_SENATE_FACTION") || header.version_of("OFFICE") ||
             header.version_of("IMPERATOR") || header.version_of("SENATE_MISSION_IMPL")) {
        header.engine = EngineVariant::REX;
    }
    if (header.world_size < 16) throw std::runtime_error("world payload too small");

    // Probe the leading world marker to learn the payload extent.
    // RANGED (M2): int32 start (== world_start - bias) followed by int32 range.
    // LEGACY (RTW): a single int32 start only.
    if (header.world_start + 8 <= data.size()) {
        const int32_t marker_start = int32_t(read_u32_at(data, header.world_start));
        if (int64_t(marker_start) + int64_t(header.marker_bias) == int64_t(header.world_start)) {
            const int32_t range = int32_t(read_u32_at(data, header.world_start + 4));
            if (range >= 8 && uint64_t(header.world_start) + uint64_t(range) <= data.size()) {
                header.marker_style = MarkerStyle::RANGED;
                header.world_end = uint32_t(header.world_start) + uint32_t(range);
                header.campaign_trailer_start = header.world_end;
            }
            else {
                header.marker_style = MarkerStyle::LEGACY;
            }
        }
        else if (header.world_start + 4 <= data.size()) {
            header.marker_style = MarkerStyle::LEGACY;
        }
    }

    if (offset >= 7) {
        const uint8_t lp = data[offset - 7];
        const uint8_t se = data[offset - 6];
        const uint8_t mo = data[offset - 5];
        float year = 0.0f;
        const uint32_t bits = read_u32_at(data, offset - 4);
        std::memcpy(&year, &bits, sizeof(year));
        if (lp < 64 && se < 4 && mo < 4 && year > 0.0f && year < 5000.0f) {
            header.local_player = lp;
            header.season = se;
            header.campaign_mode = mo;
            header.year = year;
            header.tail_decodable = true;
        }
    }
    return header;
}

std::vector<uint8_t> build_header(uint16_t magic, const SaveHeader& header) {
    std::vector<uint8_t> out;
    append_u16(out, magic);
    uint32_t max_key = 0;
    for (const auto& entry : header.versions) max_key = std::max(max_key, uint32_t(entry.first.size()));
    append_u32(out, max_key);
    append_u32(out, uint32_t(header.versions.size()));
    for (const auto& entry : header.versions) {
        append_cstr(out, entry.first);
        append_u32(out, entry.second);
    }
    append_u16(out, header.enum_width);
    return out;
}

std::vector<uint8_t> build_metadata(const SaveHeader& header, int32_t marker_bias) {
    std::vector<uint8_t> out;
    append_u32(out, 3);
    append_i32(out, marker_bias);
    append_u32(out, uint32_t(header.offices.size()));
    for (const auto& office : header.offices) {
        append_cstr(out, office.id);
        append_cstr(out, office.title_key);
        append_cstr(out, office.description_key);
        append_u32(out, office.rank);
        append_u32(out, office.quantity);
        append_u32(out, office.duration);
        append_i32(out, office.sittings);
        append_u32(out, uint32_t(office.restrictions.size()));
        for (const auto& token : office.restrictions) append_cstr(out, token);
        append_u32(out, uint32_t(office.benefits.size()));
        for (const auto& token : office.benefits) append_cstr(out, token);
    }
    append_u32(out, uint32_t(header.role_modes.size()));
    for (const auto& mode : header.role_modes) {
        append_cstr(out, mode.scope);
        append_cstr(out, mode.role);
        append_u32(out, mode.override_mode ? 1 : 0);
    }
    append_u32(out, uint32_t(header.role_assignments.size()));
    for (const auto& assignment : header.role_assignments) {
        append_cstr(out, assignment.scope);
        append_cstr(out, assignment.role);
        append_cstr(out, assignment.holder);
        append_u32(out, uint32_t(assignment.subjects.size()));
        for (const auto& subject : assignment.subjects) append_cstr(out, subject);
    }
    return out;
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
        default: out += c; break;
        }
    }
    return out;
}

}  // namespace

SaveHeader parse_save(const std::vector<uint8_t>& data) {
    std::string last_error = "no valid inner save stream";
    const size_t limit = std::min<size_t>(data.size(), 1'000'000);
    for (size_t offset = 0; offset + 2 < limit; ++offset) {
        const uint16_t magic = uint16_t(data[offset]) | (uint16_t(data[offset + 1]) << 8);
        if (magic != MAGIC_V1 && magic != MAGIC_V2 && magic != MAGIC_V3) continue;
        try {
            return parse_inner(data, offset);
        }
        catch (const std::exception& e) {
            last_error = e.what();
        }
    }
    throw std::runtime_error("not a campaign save: " + last_error);
}

std::vector<uint8_t> apply_edits(const std::vector<uint8_t>& data, const SaveHeader& header, const EditOptions& options) {
    if (!header.tail_decodable && (options.year || options.season)) {
        throw std::runtime_error("campaign header tail is not decodable; refusing to edit year/season");
    }
    if (options.year && (*options.year <= 0.0f || *options.year >= 5000.0f)) {
        throw std::runtime_error("year must be between 0 and 5000");
    }
    if (options.season && *options.season > 3) throw std::runtime_error("season must be 0..3");

    std::vector<uint8_t> out = data;
    if (options.year) {
        const uint32_t bits = [&] {
            const float value = *options.year;
            uint32_t v = 0;
            std::memcpy(&v, &value, sizeof(v));
            return v;
        }();
        write_u32_at(out, header.wrapper_size - 4, bits);
    }
    if (options.season) out[header.wrapper_size - 6] = *options.season;

    if (!options.target_magic || *options.target_magic == header.magic) return out;

    std::vector<uint8_t> prefix(out.begin(), out.begin() + header.wrapper_size);
    std::vector<uint8_t> world(out.begin() + header.world_start, out.end());
    if (*options.target_magic == MAGIC_V2) {
        if (header.magic != MAGIC_V3) throw std::runtime_error("only V3 can be converted to V2");
        std::vector<uint8_t> result = prefix;
        std::vector<uint8_t> hdr = build_header(MAGIC_V2, header);
        result.insert(result.end(), hdr.begin(), hdr.end());
        result.insert(result.end(), world.begin(), world.end());
        return result;
    }
    if (*options.target_magic == MAGIC_V3) {
        if (header.magic != MAGIC_V2) throw std::runtime_error("only V2 can be converted to V3");
        const std::vector<uint8_t> metadata0 = build_metadata(header, 0);
        const std::vector<uint8_t> metadata = build_metadata(header, int32_t(metadata0.size()));
        std::vector<uint8_t> result = prefix;
        std::vector<uint8_t> hdr = build_header(MAGIC_V3, header);
        result.insert(result.end(), hdr.begin(), hdr.end());
        result.insert(result.end(), metadata.begin(), metadata.end());
        result.insert(result.end(), world.begin(), world.end());
        return result;
    }
    throw std::runtime_error("unsupported target save format");
}

std::string header_json(const SaveHeader& header, const std::string& filename) {
    std::ostringstream out;
    out << "{";
    out << "\"file\":\"" << json_escape(filename) << "\",";
    out << "\"magic\":\"0x" << std::hex << header.magic << std::dec << "\",";
    out << "\"version\":\"" << (header.magic == MAGIC_V3 ? "v3" : header.magic == MAGIC_V2 ? "v2" : "legacy") << "\",";
    out << "\"wrapper_size\":" << header.wrapper_size << ",";
    out << "\"wrapper_version\":" << int(header.wrapper_version) << ",";
    out << "\"wrapper_completed\":" << (header.wrapper_completed ? "true" : "false") << ",";
    out << "\"world_start\":" << header.world_start << ",";
    out << "\"world_end\":" << header.world_end << ",";
    out << "\"campaign_trailer_start\":" << header.campaign_trailer_start << ",";
    out << "\"world_version\":" << header.world_version << ",";
    {
        const EditionInfo edition = detect_edition(header);
        out << "\"edition_known\":" << (edition.known ? "true" : "false") << ",";
        if (!edition.id.empty()) out << "\"edition_id\":\"" << json_escape(edition.id) << "\",";
        out << "\"edition\":\"" << json_escape(edition.label) << "\",";
        if (!edition.known && !edition.nearest_label.empty()) {
            out << "\"edition_nearest_id\":\"" << json_escape(edition.nearest_id) << "\",";
            out << "\"edition_nearest\":\"" << json_escape(edition.nearest_label) << "\",";
            out << "\"edition_differences\":[";
            for (size_t i = 0; i < edition.differences.size(); ++i) {
                if (i) out << ",";
                out << "\"" << json_escape(edition.differences[i]) << "\"";
            }
            out << "],";
        }
    }
    out << "\"engine\":\""
        << (header.engine == EngineVariant::M2EX ? "m2ex" : header.engine == EngineVariant::REX ? "rex" : "unknown")
        << "\",";
    out << "\"marker_style\":\""
        << (header.marker_style == MarkerStyle::RANGED ? "ranged"
                : header.marker_style == MarkerStyle::LEGACY       ? "legacy"
                                                                   : "unknown")
        << "\",";
    out << "\"world_size\":" << header.world_size << ",";
    out << "\"marker_bias\":" << header.marker_bias << ",";
    out << "\"tail_decodable\":" << (header.tail_decodable ? "true" : "false") << ",";
    if (header.year) out << "\"year\":" << *header.year << ",";
    if (header.season) out << "\"season\":" << int(*header.season) << ",";
    if (header.local_player) out << "\"local_player\":" << int(*header.local_player) << ",";
    if (header.campaign_mode) out << "\"campaign_mode\":" << int(*header.campaign_mode) << ",";
    out << "\"versions\":" << header.versions.size() << ",";
    out << "\"offices\":[";
    for (size_t i = 0; i < header.offices.size(); ++i) {
        if (i) out << ",";
        out << "{\"id\":\"" << json_escape(header.offices[i].id) << "\",\"title\":\""
            << json_escape(header.offices[i].title_key) << "\"}";
    }
    out << "],\"role_modes\":" << header.role_modes.size() << ",";
    out << "\"role_assignments\":" << header.role_assignments.size();
    out << "}";
    return out.str();
}

}  // namespace savedit
