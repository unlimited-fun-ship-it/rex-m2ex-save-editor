#include "base64.hpp"

namespace savedit {
namespace {

constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int decode_char(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool is_base64_space(unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

}  // namespace

std::string base64_encode(const uint8_t* data, size_t size) {
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    size_t i = 0;
    while (i + 3 <= size) {
        const uint32_t chunk = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8) | uint32_t(data[i + 2]);
        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 6) & 0x3F]);
        out.push_back(kAlphabet[chunk & 0x3F]);
        i += 3;
    }
    const size_t remaining = size - i;
    if (remaining == 1) {
        const uint32_t chunk = uint32_t(data[i]) << 16;
        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back('=');
        out.push_back('=');
    }
    else if (remaining == 2) {
        const uint32_t chunk = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8);
        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 6) & 0x3F]);
        out.push_back('=');
    }
    return out;
}

std::string base64_encode(const std::vector<uint8_t>& data) {
    return base64_encode(data.data(), data.size());
}

bool base64_decode(const std::string& text, std::vector<uint8_t>& out, std::string& error) {
    error.clear();
    // Strip whitespace first; JSON strings produced by browsers/tools can carry
    // line breaks when the base64 was emitted for a text file.
    std::string clean;
    clean.reserve(text.size());
    size_t line = 1;
    size_t column = 1;
    size_t first_bad_line = 0;
    size_t first_bad_column = 0;
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const size_t current_line = line;
        const size_t current_column = column;
        if (ch == '\n') {
            ++line;
            column = 1;
        }
        else {
            ++column;
        }
        if (is_base64_space(c)) continue;
        const bool valid = decode_char(c) >= 0 || c == '=';
        if (!valid) {
            if (first_bad_line == 0) {
                first_bad_line = current_line;
                first_bad_column = current_column;
            }
            continue;
        }
        clean.push_back(ch);
    }
    if (first_bad_line != 0) {
        error = "base64 contains an invalid character at line " + std::to_string(first_bad_line) + ", column " +
                std::to_string(first_bad_column);
        return false;
    }
    if (clean.empty()) {
        // An empty payload is legal (zero-byte save will be rejected later by
        // the save parser with a clearer message), so return empty success.
        out.clear();
        return true;
    }
    const size_t length = clean.size();
    if (length % 4 == 1) {
        error = "base64 has an invalid length (" + std::to_string(length) +
                " characters; a multiple of 4 is expected)";
        return false;
    }
    size_t padding = 0;
    while (padding < 2 && length > padding && clean[length - 1 - padding] == '=') ++padding;
    if (padding > 0 && length % 4 != 0) {
        error = "base64 padding is not at the end of a 4-character group";
        return false;
    }
    const size_t data_length = length - padding;
    for (size_t i = 0; i < data_length; ++i) {
        const int value = decode_char(static_cast<unsigned char>(clean[i]));
        if (value < 0) {
            error = "base64 data contains '=' before the final padding";
            return false;
        }
    }
    if (padding > 0 && data_length % 4 != 4 - padding) {
        // e.g. "AAAA=" (3 padding chars would be needed to complete the group).
        error = "base64 padding does not match the encoded data length";
        return false;
    }
    if (padding == 0 && data_length % 4 == 1) {
        error = "base64 is truncated";
        return false;
    }
    std::vector<uint8_t> decoded;
    decoded.reserve(data_length / 4 * 3 + 2);
    uint32_t buffer = 0;
    int bits = 0;
    for (size_t i = 0; i < data_length; ++i) {
        buffer = (buffer << 6) | uint32_t(decode_char(static_cast<unsigned char>(clean[i])));
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            decoded.push_back(uint8_t((buffer >> bits) & 0xFF));
        }
    }
    if (bits > 0 && (buffer & ((1u << bits) - 1u)) != 0) {
        error = "base64 has non-zero trailing bits";
        return false;
    }
    out = std::move(decoded);
    return true;
}

std::vector<uint8_t> base64_decode(const std::string& text) {
    std::vector<uint8_t> out;
    std::string error;
    if (!base64_decode(text, out, error)) throw Base64Error(error);
    return out;
}

}  // namespace savedit
