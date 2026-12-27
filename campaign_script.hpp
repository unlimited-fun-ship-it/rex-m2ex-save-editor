#pragma once

// Read-only cached campaign script: locate CAMPAIGN_SCRIPT in a save, decode
// its LZO1X text and expose the metadata needed by a Script view/CLI.
#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

struct CachedScript {
    bool found = false;
    bool marker_found = false;  // campaign_script.txt structure located (decode may have failed)
    std::string source_path;
    uint32_t text_size = 0;
    uint32_t stored_size = 0;
    size_t chunk_offset = 0;
    size_t text_offset = 0;
    size_t state_offset = 0;
    size_t state_size = 0;
    size_t line_count = 0;
    std::string text;
    std::string error;
};

CachedScript read_cached_script(const std::vector<uint8_t>& save);

}  // namespace savedit
