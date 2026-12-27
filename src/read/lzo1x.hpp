#pragma once

// Small in-tree LZO1X decompressor (no external LZO library).  Used only for
// read-only campaign script inspection; compression/swap is not here yet.
#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

// Decompresses an LZO1X stream into at most `expected_size` bytes.  Returns
// false with a short reason on malformed/too-short input; output is cleared.
bool lzo1x_decompress(const std::vector<uint8_t>& input, size_t expected_size,
                      std::vector<uint8_t>& output, std::string& error);

// Re-encodes bytes as a valid (literal-only, uncompressed) LZO1X stream.  This
// is the re-encode ground work for script swap; it is larger than the input
// and is not a real compressor.  Round-trips through lzo1x_decompress.
bool lzo1x_compress_literal(const std::vector<uint8_t>& input, std::vector<uint8_t>& output,
                            std::string& error);

}  // namespace savedit
