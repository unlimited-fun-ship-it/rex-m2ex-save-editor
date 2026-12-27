#pragma once

// Low-level reader for the REX/M2EX campaign save WORLD payload.
//
// The engine writes this stream through CA_CORE::OUTPUT_BUFFER. This class is a
// from-scratch mirror of the corresponding INPUT_BUFFER reads: fixed-width
// little-endian scalars, 8-byte saved pointers, card16-prefixed UTF-16 strings,
// and the M2 INTEGRITY_MARKER. It records every marker it reads and every
// section it walks so the parser can report exactly where it is.
//
// Marker format (M2 tree, src/core/ca_libs/include/core_buffers.h):
//   int32 start   absolute file position of the marker itself, minus the bias
//   int32 range   byte length of the block, patched when the marker is destroyed
// On read the engine validates start + integrity_bias == marker position, then
// at scope end validates consumed length == range. A range also lets an offline
// parser skip a block it does not care about.

#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace savedit {

class ParseError : public std::runtime_error {
public:
    explicit ParseError(const std::string& message) : std::runtime_error(message) {}
};

struct Marker {
    size_t pos = 0;          // absolute file offset of the marker header
    int32_t range = 0;       // block byte length (header included)
    size_t end() const { return pos + size_t(range); }
};

struct Section {
    std::string name;
    size_t start = 0;
    size_t end = 0;
};

struct RecordedValue {
    std::string name;
    size_t offset = 0;
    int64_t integer = 0;
    double number = 0.0;
    bool is_float = false;
    bool is_unsigned = false;
};

class SaveStream {
public:
    // `data` must outlive the stream. `integrity_bias` is the world_marker_bias
    // stored by V3 metadata block v3 (0 for engine-written saves).
    SaveStream(const std::vector<uint8_t>& data, size_t pos = 0, int32_t integrity_bias = 0);

    size_t tell() const { return pos_; }
    size_t size() const { return data_.size(); }
    bool eob() const { return pos_ >= data_.size(); }
    void seek(size_t pos);
    void skip(size_t bytes);
    int32_t integrity_bias() const { return integrity_bias_; }

    // Fixed-width little-endian scalars.
    uint8_t u8();
    int8_t i8();
    uint16_t u16();
    int16_t i16();
    uint32_t u32();
    int32_t i32();
    uint64_t u64();
    int64_t i64();
    float f32();
    double f64();
    bool boolean();          // engine writes sizeof(bool) == 1 byte here

    // Saved pointer. The save format sets pointer width 8 (V2/V3); the value is
    // the at-save-time address, useful only as an identity token.
    uint64_t pointer();

    // NUL-terminated 8-bit string (char[] fields).
    std::string cstr();

    // RESOURCE_ID::read: card16 byte count (0 = unset) followed by that many
    // bytes including a trailing NUL. Returns the text without the NUL.
    std::string resource_id();

    // card16 code-unit count followed by UTF-16LE code units, as written by
    // read_unistring/write_unistring (src/game/romans_utils.cpp). Converted to
    // UTF-8; invalid surrogates are replaced.
    std::string unistring();

    // Raw bytes (fixed-size arrays / opaque tails).
    void raw(void* destination, size_t bytes);
    std::vector<uint8_t> bytes(size_t count);

    // --- integrity markers -------------------------------------------------
    Marker begin_marker();                   // reads (start, range), validates start
    void end_marker(const Marker& marker);   // validates consumed length == range
    void skip_block(const Marker& marker);   // seek to marker.end(), no interior parse

    // --- diagnostics -------------------------------------------------------
    void begin_section(const std::string& name);
    void end_section();
    void expect_position(size_t expected, const std::string& what) const;
    void fail(const std::string& what) const { throw ParseError(what); }

    void record_u32(const std::string& name, uint32_t value);
    void record_i32(const std::string& name, int32_t value);
    void record_float(const std::string& name, float value);
    void record_u64(const std::string& name, uint64_t value);
    void record_u8(const std::string& name, uint8_t value);

    const std::vector<Section>& sections() const { return sections_; }
    const std::vector<Marker>& markers() const { return markers_; }
    const std::vector<RecordedValue>& values() const { return values_; }

    // Utility used by callers that need to look at the underlying buffer.
    const std::vector<uint8_t>& data() const { return data_; }
    uint32_t peek_u32(size_t pos) const;
    uint64_t peek_u64(size_t pos) const;

private:
    void require(size_t bytes, const char* what) const;
    void push_section(const std::string& name);
    void record(const std::string& name, size_t offset, int64_t integer, bool is_unsigned);
    void record_float(const std::string& name, size_t offset, double number);

    const std::vector<uint8_t>& data_;
    size_t pos_ = 0;
    int32_t integrity_bias_ = 0;
    std::vector<Section> sections_;
    std::vector<Marker> markers_;
    std::vector<RecordedValue> values_;
};

// Encode a UTF-8 string as the wire format above (for tests / synthetic saves).
std::vector<uint8_t> encode_unistring(const std::string& utf8);
// Convert UTF-16LE bytes to UTF-8.
std::string utf16le_to_utf8(const uint8_t* data, size_t code_units);

}  // namespace savedit
