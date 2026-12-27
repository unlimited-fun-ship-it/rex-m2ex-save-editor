#pragma once

// Standard (RFC 4648) base64 encode/decode for the v2 HTTP API, which carries
// the raw save bytes as a base64 JSON string. Self-contained: the editor does
// not link third-party libraries. Decode is strict about the alphabet but
// tolerates embedded whitespace and omitted '=' padding, and reports every
// problem as a clean error instead of throwing on malformed browser input (the
// throwing wrapper exists for callers that prefer exceptions).

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace savedit {

class Base64Error : public std::runtime_error {
public:
    explicit Base64Error(const std::string& message) : std::runtime_error(message) {}
};

std::string base64_encode(const std::vector<uint8_t>& data);
std::string base64_encode(const uint8_t* data, size_t size);

// Decodes into `out`. Returns false and fills `error` on malformed input; `out`
// is left untouched unless decoding fully succeeds.
bool base64_decode(const std::string& text, std::vector<uint8_t>& out, std::string& error);

// Throwing wrapper used where an exception is more convenient.
std::vector<uint8_t> base64_decode(const std::string& text);

}  // namespace savedit
