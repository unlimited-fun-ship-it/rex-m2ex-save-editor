#include "campaign_script.hpp"

#include "lzo1x.hpp"

#include <algorithm>
#include <cstring>

namespace savedit {
namespace {

uint32_t read_u32(const std::vector<uint8_t>& bytes, size_t offset) {
    return uint32_t(bytes[offset]) | (uint32_t(bytes[offset + 1]) << 8) |
           (uint32_t(bytes[offset + 2]) << 16) | (uint32_t(bytes[offset + 3]) << 24);
}

size_t count_lines(const std::string& text) {
    if (text.empty()) return 0;
    size_t lines = 0;
    for (const char c : text) {
        if (c == '\n') ++lines;
    }
    if (text.back() != '\n') ++lines;
    return lines;
}

}  // namespace

CachedScript read_cached_script(const std::vector<uint8_t>& save) {
    CachedScript script;
    const std::string marker = "campaign_script.txt";
    const auto marker_bytes = std::vector<uint8_t>(marker.begin(), marker.end());
    size_t search_from = 0;
    while (search_from + marker_bytes.size() <= save.size()) {
        const auto begin = save.begin() + std::ptrdiff_t(search_from);
        const auto found = std::search(begin, save.end(), marker_bytes.begin(), marker_bytes.end());
        if (found == save.end()) break;
        const size_t marker_pos = size_t(found - save.begin());
        search_from = marker_pos + 1;
        // The path is a length-prefixed string preceded by a null byte; find
        // its start by walking back to the previous null.  The prefix includes
        // the terminating null byte.
        if (marker_pos < 3) continue;
        size_t path_start = marker_pos;
        while (path_start > 0 && save[path_start - 1] != 0) --path_start;
        if (path_start < 2) continue;
        const size_t path_len = marker_pos + marker_bytes.size() - path_start;
        const uint16_t prefix = uint16_t(save[path_start - 2]) | (uint16_t(save[path_start - 1]) << 8);
        const size_t path_end = marker_pos + marker_bytes.size();
        if (prefix != path_len + 1 || path_end >= save.size() || save[path_end] != 0) continue;
        const size_t text_size_offset = path_start + prefix;  // path + terminating null
        if (text_size_offset + 8 > save.size() || path_start < 10) continue;
        const uint32_t text_size = read_u32(save, text_size_offset);
        const uint32_t stored_size = read_u32(save, text_size_offset + 4);
        const size_t text_offset = text_size_offset + 8;
        if (text_size == 0 || text_size > 64u * 1024u * 1024u || stored_size == 0 ||
            stored_size > 16u * 1024u * 1024u || text_offset + stored_size > save.size()) {
            continue;
        }
        // Chunk header: 4-byte marker + 4-byte size before the 10-byte path
        // prefix/string portion.  Only use it when plausible, for state bounds.
        const size_t chunk_offset = path_start - 10;
        size_t state_offset = text_offset + stored_size;
        size_t state_size = 0;
        if (chunk_offset + 8 <= save.size()) {
            const uint32_t chunk_size = read_u32(save, chunk_offset + 4);
            if (chunk_size > 0 && chunk_offset + chunk_size <= save.size() &&
                chunk_offset + chunk_size >= state_offset) {
                state_size = chunk_offset + chunk_size - state_offset;
            }
        }
        script.marker_found = true;
        std::vector<uint8_t> compressed(save.begin() + std::ptrdiff_t(text_offset),
                                         save.begin() + std::ptrdiff_t(text_offset + stored_size));
        std::vector<uint8_t> text_bytes;
        std::string error;
        if (!lzo1x_decompress(compressed, text_size, text_bytes, error)) {
            script.error = error;
            continue;
        }
        script.found = true;
        script.source_path = std::string(reinterpret_cast<const char*>(save.data() + path_start), path_len);
        script.text_size = text_size;
        script.stored_size = stored_size;
        script.chunk_offset = chunk_offset;
        script.text_offset = text_offset;
        script.state_offset = state_offset;
        script.state_size = state_size;
        script.text.assign(reinterpret_cast<const char*>(text_bytes.data()), text_bytes.size());
        script.line_count = count_lines(script.text);
        script.error.clear();
        return script;
    }
    if (script.error.empty()) script.error = "campaign_script.txt chunk not found";
    return script;
}

}  // namespace savedit
