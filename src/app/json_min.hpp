#pragma once

// Minimal dependency-free JSON reader/writer for the save editor's v2 API.
//
// The editor is deliberately standalone (no third-party libraries), so the HTTP
// endpoints and the --apply-json CLI mode share this small parser instead of
// vendoring a JSON library. It implements the RFC 8259 grammar: objects,
// arrays, strings with escapes and UTF-16 surrogate pairs, numbers, and the
// three literals. All errors are reported as JsonError with the byte offset of
// the offending character so callers can return a clean 400 to the browser.

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace savedit {

class JsonError : public std::runtime_error {
public:
    explicit JsonError(const std::string& message) : std::runtime_error(message) {}
};

// In-memory JSON value. Object members keep their insertion order so dumped
// output is stable and easy to eyeball in tests.
class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string number_text;  // original literal, preserved verbatim when dumping
    std::string text;         // String payload (UTF-8)
    std::vector<JsonValue> items;
    std::vector<std::pair<std::string, JsonValue>> members;

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Number; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    // Object member lookup; nullptr when absent or when this is not an object.
    const JsonValue* find(const std::string& key) const;

    // Number conversions. get_int64 accepts only JSON integer literals (no
    // fraction or exponent) that fit in int64: the edit schema uses it for
    // indices/counts, so a fractional value is a clean error rather than a
    // silent truncation. get_double accepts any finite JSON number.
    bool get_int64(int64_t& out) const;
    bool get_double(double& out) const;

    static JsonValue make_object();
    static JsonValue make_array();
    static JsonValue make_string(std::string value);
    static JsonValue make_number(double value);
};

// Parses UTF-8 JSON text. Throws JsonError("invalid JSON at byte N: ...").
JsonValue parse_json(const std::string& text);

// Escapes a UTF-8 string as a JSON string literal (including the quotes).
std::string json_escape(const std::string& text);

// Serializes compactly. Numbers parsed by parse_json keep their literal form.
std::string dump_json(const JsonValue& value);

}  // namespace savedit
