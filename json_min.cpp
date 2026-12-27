#include "json_min.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace savedit {
namespace {

constexpr size_t kMaxDepth = 64;

[[noreturn]] void fail(const std::string& text, size_t pos) {
    throw JsonError("invalid JSON at byte " + std::to_string(pos) + ": " + text);
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }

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

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    JsonValue parse() {
        skip_space();
        JsonValue value = parse_value(0);
        skip_space();
        if (pos_ != text_.size()) fail("unexpected trailing characters", pos_);
        return value;
    }

private:
    void skip_space() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            }
            else {
                break;
            }
        }
    }

    bool consume(char expected) {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    void expect_literal(const char* literal) {
        const size_t length = std::strlen(literal);
        if (text_.compare(pos_, length, literal) != 0) fail(std::string("expected '") + literal + "'", pos_);
        pos_ += length;
    }

    JsonValue parse_value(size_t depth) {
        if (depth > kMaxDepth) fail("nesting is too deep", pos_);
        if (pos_ >= text_.size()) fail("unexpected end of input", pos_);
        switch (text_[pos_]) {
        case '{':
            return parse_object(depth);
        case '[':
            return parse_array(depth);
        case '"': {
            JsonValue value;
            value.type = JsonValue::Type::String;
            value.text = parse_string();
            return value;
        }
        case 't': {
            expect_literal("true");
            JsonValue value;
            value.type = JsonValue::Type::Bool;
            value.boolean = true;
            return value;
        }
        case 'f': {
            expect_literal("false");
            JsonValue value;
            value.type = JsonValue::Type::Bool;
            value.boolean = false;
            return value;
        }
        case 'n':
            expect_literal("null");
            return JsonValue();
        default:
            if (text_[pos_] == '-' || is_digit(text_[pos_])) return parse_number();
            fail("expected a JSON value", pos_);
        }
    }

    JsonValue parse_object(size_t depth) {
        JsonValue value = JsonValue::make_object();
        ++pos_;  // '{'
        skip_space();
        if (consume('}')) return value;
        while (true) {
            skip_space();
            if (pos_ >= text_.size() || text_[pos_] != '"') fail("expected an object key string", pos_);
            std::string key = parse_string();
            skip_space();
            if (!consume(':')) fail("expected ':' after object key", pos_);
            skip_space();
            JsonValue member = parse_value(depth + 1);
            value.members.emplace_back(std::move(key), std::move(member));
            skip_space();
            if (consume(',')) continue;
            if (consume('}')) break;
            fail("expected ',' or '}'", pos_);
        }
        return value;
    }

    JsonValue parse_array(size_t depth) {
        JsonValue value = JsonValue::make_array();
        ++pos_;  // '['
        skip_space();
        if (consume(']')) return value;
        while (true) {
            skip_space();
            value.items.push_back(parse_value(depth + 1));
            skip_space();
            if (consume(',')) continue;
            if (consume(']')) break;
            fail("expected ',' or ']'", pos_);
        }
        return value;
    }

    // Called with pos_ on the opening quote; returns the decoded UTF-8 payload.
    std::string parse_string() {
        ++pos_;  // '"'
        std::string out;
        while (pos_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_]);
            if (c == '"') {
                ++pos_;
                return out;
            }
            if (c < 0x20) fail("unescaped control character in string", pos_);
            if (c != '\\') {
                out.push_back(char(c));
                ++pos_;
                continue;
            }
            ++pos_;  // '\\'
            if (pos_ >= text_.size()) fail("unterminated escape in string", pos_);
            switch (text_[pos_]) {
            case '"':
                out.push_back('"');
                ++pos_;
                break;
            case '\\':
                out.push_back('\\');
                ++pos_;
                break;
            case '/':
                out.push_back('/');
                ++pos_;
                break;
            case 'b':
                out.push_back('\b');
                ++pos_;
                break;
            case 'f':
                out.push_back('\f');
                ++pos_;
                break;
            case 'n':
                out.push_back('\n');
                ++pos_;
                break;
            case 'r':
                out.push_back('\r');
                ++pos_;
                break;
            case 't':
                out.push_back('\t');
                ++pos_;
                break;
            case 'u': {
                uint32_t code_point = parse_hex4();
                if (code_point >= 0xD800 && code_point <= 0xDBFF) {
                    // High surrogate: a matching low surrogate must follow.
                    if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
                        fail("lone high surrogate in string", pos_);
                    }
                    ++pos_;  // '\\', parse_hex4 consumes the 'u'
                    const uint32_t low = parse_hex4();
                    if (low < 0xDC00 || low > 0xDFFF) fail("invalid low surrogate in string", pos_);
                    code_point = 0x10000 + ((code_point - 0xD800) << 10) + (low - 0xDC00);
                }
                else if (code_point >= 0xDC00 && code_point <= 0xDFFF) {
                    fail("lone low surrogate in string", pos_);
                }
                append_utf8(out, code_point);
                break;
            }
            default:
                fail("invalid escape in string", pos_);
            }
        }
        fail("unterminated string", pos_);
    }

    // pos_ is on the 'u' of a \u escape; consumes 'u' and four hex digits.
    uint32_t parse_hex4() {
        ++pos_;  // 'u'
        if (pos_ + 4 > text_.size()) fail("truncated \\u escape", pos_);
        uint32_t value = 0;
        for (size_t i = 0; i < 4; ++i) {
            const int digit = hex_digit(text_[pos_ + i]);
            if (digit < 0) fail("invalid \\u escape", pos_ + i);
            value = (value << 4) | uint32_t(digit);
        }
        pos_ += 4;
        return value;
    }

    JsonValue parse_number() {
        const size_t start = pos_;
        consume('-');
        if (pos_ >= text_.size()) fail("truncated number", start);
        if (text_[pos_] == '0') {
            ++pos_;
        }
        else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
        }
        else {
            fail("invalid number", start);
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || !is_digit(text_[pos_])) fail("invalid fraction in number", start);
            while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || !is_digit(text_[pos_])) fail("invalid exponent in number", start);
            while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
        }
        JsonValue value;
        value.type = JsonValue::Type::Number;
        value.number_text = text_.substr(start, pos_ - start);
        const char* begin = value.number_text.c_str();
        char* end = nullptr;
        value.number = std::strtod(begin, &end);
        if (end != begin + value.number_text.size() || !std::isfinite(value.number)) {
            fail("number out of range", start);
        }
        return value;
    }

    const std::string& text_;
    size_t pos_ = 0;
};

void dump_value(const JsonValue& value, std::string& out) {
    switch (value.type) {
    case JsonValue::Type::Null:
        out += "null";
        break;
    case JsonValue::Type::Bool:
        out += value.boolean ? "true" : "false";
        break;
    case JsonValue::Type::Number:
        if (!value.number_text.empty()) {
            out += value.number_text;
        }
        else {
            char buffer[40];
            std::snprintf(buffer, sizeof(buffer), "%.17g", value.number);
            out += buffer;
        }
        break;
    case JsonValue::Type::String:
        out += json_escape(value.text);
        break;
    case JsonValue::Type::Array:
        out.push_back('[');
        for (size_t i = 0; i < value.items.size(); ++i) {
            if (i) out.push_back(',');
            dump_value(value.items[i], out);
        }
        out.push_back(']');
        break;
    case JsonValue::Type::Object:
        out.push_back('{');
        for (size_t i = 0; i < value.members.size(); ++i) {
            if (i) out.push_back(',');
            out += json_escape(value.members[i].first);
            out.push_back(':');
            dump_value(value.members[i].second, out);
        }
        out.push_back('}');
        break;
    }
}

}  // namespace

const JsonValue* JsonValue::find(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& member : members) {
        if (member.first == key) return &member.second;
    }
    return nullptr;
}

bool JsonValue::get_int64(int64_t& out) const {
    if (type != Type::Number || number_text.empty()) return false;
    const std::string& raw = number_text;
    size_t i = 0;
    bool negative = false;
    if (raw[i] == '-') {
        negative = true;
        ++i;
    }
    if (i >= raw.size()) return false;
    for (size_t k = i; k < raw.size(); ++k) {
        if (!is_digit(raw[k])) return false;  // fractions/exponents are not integers
    }
    if (raw[i] == '0' && raw.size() - i != 1) return false;  // no leading zeroes
    // Accumulate with a bound so arbitrarily long literals cannot overflow.
    constexpr unsigned long long kMinMagnitude = 9223372036854775808ULL;  // |INT64_MIN|
    unsigned long long magnitude = 0;
    for (; i < raw.size(); ++i) {
        const unsigned long long digit = static_cast<unsigned long long>(raw[i] - '0');
        if (magnitude > (kMinMagnitude - digit) / 10ULL) return false;
        magnitude = magnitude * 10ULL + digit;
    }
    if (negative) {
        if (magnitude == kMinMagnitude) {
            out = std::numeric_limits<int64_t>::min();
        }
        else {
            out = -static_cast<int64_t>(magnitude);
        }
    }
    else {
        if (magnitude > static_cast<unsigned long long>(std::numeric_limits<int64_t>::max())) return false;
        out = static_cast<int64_t>(magnitude);
    }
    return true;
}

bool JsonValue::get_double(double& out) const {
    if (type != Type::Number || !std::isfinite(number)) return false;
    out = number;
    return true;
}

JsonValue JsonValue::make_object() {
    JsonValue value;
    value.type = Type::Object;
    return value;
}

JsonValue JsonValue::make_array() {
    JsonValue value;
    value.type = Type::Array;
    return value;
}

JsonValue JsonValue::make_string(std::string text_value) {
    JsonValue value;
    value.type = Type::String;
    value.text = std::move(text_value);
    return value;
}

JsonValue JsonValue::make_number(double number_value) {
    JsonValue value;
    value.type = Type::Number;
    value.number = number_value;
    return value;
}

JsonValue parse_json(const std::string& text) {
    Parser parser(text);
    return parser.parse();
}

std::string json_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned char>(c));
                out += buffer;
            }
            else {
                out.push_back(c);
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

std::string dump_json(const JsonValue& value) {
    std::string out;
    dump_value(value, out);
    return out;
}

}  // namespace savedit
