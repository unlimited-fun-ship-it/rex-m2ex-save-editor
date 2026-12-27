#include "stream.hpp"

#include <cstring>
#include <sstream>

namespace savedit {
namespace {

uint32_t read_u32_le(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

void append_utf8(std::string& out, uint32_t code_point) {
    if (code_point <= 0x7F) {
        out.push_back(char(code_point));
    }
    else if (code_point <= 0x7FF) {
        out.push_back(char(0xC0 | (code_point >> 6)));
        out.push_back(char(0x80 | (code_point & 0x3F)));
    }
    else if (code_point <= 0xFFFF) {
        out.push_back(char(0xE0 | (code_point >> 12)));
        out.push_back(char(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(char(0x80 | (code_point & 0x3F)));
    }
    else {
        out.push_back(char(0xF0 | (code_point >> 18)));
        out.push_back(char(0x80 | ((code_point >> 12) & 0x3F)));
        out.push_back(char(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(char(0x80 | (code_point & 0x3F)));
    }
}

}  // namespace

std::string utf16le_to_utf8(const uint8_t* data, size_t code_units) {
    std::string out;
    out.reserve(code_units);
    for (size_t i = 0; i < code_units; ++i) {
        const uint32_t unit = uint32_t(data[i * 2]) | (uint32_t(data[i * 2 + 1]) << 8);
        if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < code_units) {
            const uint32_t low = uint32_t(data[(i + 1) * 2]) | (uint32_t(data[(i + 1) * 2 + 1]) << 8);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                append_utf8(out, 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
                ++i;
                continue;
            }
        }
        append_utf8(out, unit);
    }
    return out;
}

std::vector<uint8_t> encode_unistring(const std::string& utf8) {
    std::vector<uint32_t> points;
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        uint32_t cp = c;
        size_t extra = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        if (i + extra >= utf8.size()) { cp = 0xFFFD; extra = 0; }
        for (size_t k = 0; k < extra; ++k) cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + 1 + k]) & 0x3F);
        points.push_back(cp);
        i += 1 + extra;
    }
    std::vector<uint8_t> out;
    const uint16_t units = uint16_t(points.size());
    out.push_back(uint8_t(units & 0xFF));
    out.push_back(uint8_t(units >> 8));
    for (uint32_t cp : points) {
        if (cp > 0xFFFF) {
            cp -= 0x10000;
            const uint16_t high = uint16_t(0xD800 + (cp >> 10));
            const uint16_t low = uint16_t(0xDC00 + (cp & 0x3FF));
            out.push_back(uint8_t(high & 0xFF));
            out.push_back(uint8_t(high >> 8));
            out.push_back(uint8_t(low & 0xFF));
            out.push_back(uint8_t(low >> 8));
        }
        else {
            out.push_back(uint8_t(cp & 0xFF));
            out.push_back(uint8_t(cp >> 8));
        }
    }
    return out;
}

SaveStream::SaveStream(const std::vector<uint8_t>& data, size_t pos, int32_t integrity_bias)
    : data_(data), pos_(pos), integrity_bias_(integrity_bias) {}

void SaveStream::require(size_t bytes, const char* what) const {
    if (pos_ + bytes > data_.size()) {
        std::ostringstream out;
        out << "truncated save: need " << bytes << " byte(s) for " << what << " at offset " << pos_
            << ", world payload size " << data_.size();
        throw ParseError(out.str());
    }
}

uint8_t SaveStream::u8() {
    require(1, "u8");
    return data_[pos_++];
}

int8_t SaveStream::i8() { return int8_t(u8()); }

uint16_t SaveStream::u16() {
    require(2, "u16");
    const uint16_t v = uint16_t(data_[pos_]) | uint16_t(uint16_t(data_[pos_ + 1]) << 8);
    pos_ += 2;
    return v;
}

int16_t SaveStream::i16() { return int16_t(u16()); }

uint32_t SaveStream::u32() {
    require(4, "u32");
    const uint32_t v = read_u32_le(&data_[pos_]);
    pos_ += 4;
    return v;
}

int32_t SaveStream::i32() { return int32_t(u32()); }

uint64_t SaveStream::u64() {
    require(8, "u64");
    const uint64_t low = read_u32_le(&data_[pos_]);
    const uint64_t high = read_u32_le(&data_[pos_ + 4]);
    pos_ += 8;
    return low | (high << 32);
}

int64_t SaveStream::i64() { return int64_t(u64()); }

float SaveStream::f32() {
    const uint32_t bits = u32();
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

double SaveStream::f64() {
    const uint64_t bits = u64();
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool SaveStream::boolean() {
    // sizeof(bool) == 1 on MSVC and on the mingw-w64 ABI this project cross-compiles with.
    return u8() != 0;
}

uint64_t SaveStream::pointer() { return u64(); }

std::string SaveStream::cstr() {
    const size_t start = pos_;
    while (true) {
        require(1, "cstr");
        if (data_[pos_] == 0) break;
        ++pos_;
    }
    std::string out(reinterpret_cast<const char*>(&data_[start]), pos_ - start);
    ++pos_;
    return out;
}

std::string SaveStream::resource_id() {
    const uint16_t count = u16();
    if (count == 0) return {};
    require(count, "RESOURCE_ID bytes");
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

std::string SaveStream::unistring() {
    const uint16_t units = u16();
    require(size_t(units) * 2, "unistring");
    const std::string out = utf16le_to_utf8(&data_[pos_], units);
    pos_ += size_t(units) * 2;
    return out;
}

void SaveStream::raw(void* destination, size_t bytes) {
    require(bytes, "raw bytes");
    if (bytes) std::memcpy(destination, &data_[pos_], bytes);
    pos_ += bytes;
}

std::vector<uint8_t> SaveStream::bytes(size_t count) {
    require(count, "byte block");
    std::vector<uint8_t> out(data_.begin() + std::ptrdiff_t(pos_), data_.begin() + std::ptrdiff_t(pos_ + count));
    pos_ += count;
    return out;
}

Marker SaveStream::begin_marker() {
    Marker marker;
    marker.pos = pos_;
    const int32_t start = i32();
    marker.range = i32();
    if (int64_t(start) + int64_t(integrity_bias_) != int64_t(marker.pos)) {
        std::ostringstream out;
        out << "integrity marker desync at offset " << marker.pos << ": stored start " << start
            << " + bias " << integrity_bias_ << " != " << marker.pos << " (declared range " << marker.range << ")";
        throw ParseError(out.str());
    }
    if (marker.range < 8) {
        std::ostringstream out;
        out << "integrity marker at offset " << marker.pos << " has implausible range " << marker.range;
        throw ParseError(out.str());
    }
    if (marker.end() > data_.size()) {
        std::ostringstream out;
        out << "integrity marker at offset " << marker.pos << " range " << marker.range
            << " extends past the world payload end";
        throw ParseError(out.str());
    }
    markers_.push_back(marker);
    return marker;
}

void SaveStream::end_marker(const Marker& marker) {
    if (pos_ != marker.end()) {
        std::ostringstream out;
        out << "integrity marker block ending mismatch: block at " << marker.pos << " declared " << marker.range
            << " byte(s) (end " << marker.end() << ") but parser reached " << pos_ << " (delta "
            << int64_t(pos_) - int64_t(marker.end()) << ")";
        throw ParseError(out.str());
    }
}

void SaveStream::skip_block(const Marker& marker) {
    pos_ = marker.end();
}

void SaveStream::seek(size_t pos) {
    if (pos > data_.size()) {
        std::ostringstream out;
        out << "seek past end of world payload: " << pos << " > " << data_.size();
        throw ParseError(out.str());
    }
    pos_ = pos;
}

void SaveStream::skip(size_t bytes) { seek(pos_ + bytes); }

void SaveStream::begin_section(const std::string& name) { push_section(name); }

void SaveStream::push_section(const std::string& name) {
    Section section;
    section.name = name;
    section.start = pos_;
    sections_.push_back(section);
}

void SaveStream::end_section() {
    if (sections_.empty()) return;
    sections_.back().end = pos_;
}

void SaveStream::expect_position(size_t expected, const std::string& what) const {
    if (pos_ != expected) {
        std::ostringstream out;
        out << what << ": expected offset " << expected << " but parser is at " << pos_ << " (delta "
            << int64_t(pos_) - int64_t(expected) << ")";
        throw ParseError(out.str());
    }
}

void SaveStream::record(const std::string& name, size_t offset, int64_t integer, bool is_unsigned) {
    RecordedValue value;
    value.name = name;
    value.offset = offset;
    value.integer = integer;
    value.is_unsigned = is_unsigned;
    values_.push_back(value);
}

void SaveStream::record_u32(const std::string& name, uint32_t value) {
    record(name, pos_ - 4, int64_t(value), true);
}
void SaveStream::record_i32(const std::string& name, int32_t value) {
    record(name, pos_ - 4, int64_t(value), false);
}
void SaveStream::record_u8(const std::string& name, uint8_t value) {
    record(name, pos_ - 1, int64_t(value), true);
}
void SaveStream::record_u64(const std::string& name, uint64_t value) {
    record(name, pos_ - 8, int64_t(value), true);
}

void SaveStream::record_float(const std::string& name, size_t offset, double number) {
    RecordedValue value;
    value.name = name;
    value.offset = offset;
    value.number = number;
    value.is_float = true;
    values_.push_back(value);
}

void SaveStream::record_float(const std::string& name, float value) {
    record_float(name, pos_ - 4, double(value));
}

uint32_t SaveStream::peek_u32(size_t pos) const {
    if (pos + 4 > data_.size()) throw ParseError("peek past end");
    return read_u32_le(&data_[pos]);
}

uint64_t SaveStream::peek_u64(size_t pos) const {
    if (pos + 8 > data_.size()) throw ParseError("peek past end");
    return uint64_t(read_u32_le(&data_[pos])) | (uint64_t(read_u32_le(&data_[pos + 4])) << 32);
}

}  // namespace savedit
