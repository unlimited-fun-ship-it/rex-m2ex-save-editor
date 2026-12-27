#include "lzo1x.hpp"

#include <algorithm>
#include <cstring>

namespace savedit {
namespace {

constexpr size_t kM2MaxOffset = 0x800;

}  // namespace

bool lzo1x_decompress(const std::vector<uint8_t>& input, size_t expected_size,
                      std::vector<uint8_t>& output, std::string& error) {
    output.clear();
    if (input.empty()) {
        error = "empty LZO stream";
        return false;
    }
    output.assign(expected_size, 0);
    const size_t input_size = input.size();
    size_t ip = 0;
    size_t op = 0;
    const auto fail = [&](const char* reason) {
        error = reason;
        return false;
    };
    const auto need_input = [&](size_t count) { return count <= input_size && ip <= input_size - count; };
    const auto copy_literals = [&](size_t count) {
        if (!need_input(count) || count > expected_size || op > expected_size - count) return false;
        std::memcpy(output.data() + op, input.data() + ip, count);
        ip += count;
        op += count;
        return true;
    };
    const auto copy_match = [&](size_t offset, size_t extra) {
        // Copy 2 + extra bytes; m_pos = op - offset.
        if (offset == 0 || offset > op || extra > expected_size) return false;
        const size_t total = 2 + extra;
        if (total > expected_size || op > expected_size - total) return false;
        size_t source = op - offset;
        for (size_t i = 0; i < total; ++i) output[op + i] = output[source + i];
        op += total;
        return true;
    };

    size_t t = 0;
    if (!need_input(1)) return fail("truncated initial byte");
    if (input[0] > 17) {
        t = input[0] - 17;
        ip = 1;
        if (t < 4) goto match_next;
        if (!copy_literals(t)) return fail("initial literal overrun");
        goto first_literal_run;
    }

    for (;;) {
        if (!need_input(3)) return fail("truncated literal run");
        t = input[ip++];
        if (t >= 16) goto match;
        if (t == 0) {
            while (ip < input_size && input[ip] == 0) {
                t += 255;
                if (t > expected_size + 1024) return fail("literal length overflow");
                ++ip;
            }
            if (!need_input(1)) return fail("truncated literal length");
            t += 15 + input[ip++];
        }
        if (!copy_literals(t + 3)) return fail("literal run overrun");

    first_literal_run:
        if (!need_input(1)) return fail("truncated match after literal");
        t = input[ip++];
        if (t >= 16) goto match;
        {
            if (!need_input(1)) return fail("truncated short match offset");
            const size_t offset = 1 + kM2MaxOffset + (t >> 2) + (size_t(input[ip++]) << 2);
            if (!copy_match(offset, 1)) return fail("short match overrun");
            goto match_done;
        }
    }

match:
    if (t >= 64) {
        if (!need_input(1)) return fail("truncated match offset A");
        const size_t offset = 1 + ((t >> 2) & 7) + (size_t(input[ip++]) << 3);
        t = (t >> 5) - 1;
        if (!copy_match(offset, t)) return fail("match overrun A");
        goto match_done;
    }
    if (t >= 32) {
        t &= 31;
        if (t == 0) {
            while (ip < input_size && input[ip] == 0) {
                t += 255;
                if (t > expected_size + 1024) return fail("match length overflow");
                ++ip;
            }
            if (!need_input(1)) return fail("truncated match length");
            t += 31 + input[ip++];
        }
        if (!need_input(2)) return fail("truncated match offset B");
        const size_t offset = 1 + (input[ip] >> 2) + (size_t(input[ip + 1]) << 6);
        ip += 2;
        if (!copy_match(offset, t)) return fail("match overrun B");
        goto match_done;
    }
    if (t >= 16) {
        size_t offset = (t & 8) << 11;
        t &= 7;
        if (t == 0) {
            while (ip < input_size && input[ip] == 0) {
                t += 255;
                if (t > expected_size + 1024) return fail("match length overflow");
                ++ip;
            }
            if (!need_input(1)) return fail("truncated match length");
            t += 7 + input[ip++];
        }
        if (!need_input(2)) return fail("truncated match offset C");
        offset += (input[ip] >> 2) + (size_t(input[ip + 1]) << 6);
        ip += 2;
        if (offset == 0) goto eof_found;
        offset += 0x4000;
        if (!copy_match(offset, t)) return fail("match overrun C");
        goto match_done;
    }
    {
        if (!need_input(1)) return fail("truncated short match");
        const size_t offset = 1 + (t >> 2) + (size_t(input[ip++]) << 2);
        if (offset == 0 || offset > op || op + 2 > expected_size) return fail("short match overrun");
        size_t source = op - offset;
        output[op++] = output[source++];
        output[op++] = output[source];
        goto match_done;
    }

match_done:
    if (ip < 2) return fail("truncated match trailer");
    t = input[ip - 2] & 3;
    if (t == 0) {
        // The next token is a literal run: continue the outer loop.
        // (The outer loop's header is a for(;;) label before the literal read.)
        // Re-enter through the label by jumping with a small state: use a
        // dedicated label placed at the literal-run start below.
        goto outer_literal;
    }
    // Fall through to match_next.

match_next:
    if (t > 3 || t == 0) return fail("bad trailing literal count");
    if (!copy_literals(t)) return fail("trailing literal overrun");
    if (!need_input(1)) return fail("truncated next match");
    t = input[ip++];
    goto match;

eof_found:
    if (ip != input_size) return fail("LZO input not fully consumed");
    if (op > expected_size) return fail("LZO output overrun");
    output.resize(op);
    return true;

outer_literal:
    // Re-entry point after a match with zero trailing literals.  The outer
    // for(;;) body starts with the same token read; emulate it via goto.
    // (Kept separate so the C++ goto rules stay simple.)
    for (;;) {
        if (!need_input(3)) return fail("truncated literal run");
        t = input[ip++];
        if (t >= 16) goto match;
        if (t == 0) {
            while (ip < input_size && input[ip] == 0) {
                t += 255;
                if (t > expected_size + 1024) return fail("literal length overflow");
                ++ip;
            }
            if (!need_input(1)) return fail("truncated literal length");
            t += 15 + input[ip++];
        }
        if (!copy_literals(t + 3)) return fail("literal run overrun");
        goto first_literal_run;
    }
}

bool lzo1x_compress_literal(const std::vector<uint8_t>& input, std::vector<uint8_t>& output,
                            std::string& error) {
    output.clear();
    const size_t size = input.size();
    if (size == 0) {
        output = {0x11, 0x00, 0x00};
        return true;
    }
    if (size < 4) {
        // The initial special token copies exactly `size` literals when the
        // first byte is 17+size; for size < 4 the decoder goes through
        // match_next, which copies them and then reads the EOF token.
        output.push_back(uint8_t(17 + size));
        output.insert(output.end(), input.begin(), input.end());
        output.insert(output.end(), {0x11, 0x00, 0x00});
        return true;
    }
    if (size <= 238) {
        output.push_back(uint8_t(17 + size));
        output.insert(output.end(), input.begin(), input.end());
        output.insert(output.end(), {0x11, 0x00, 0x00});
        return true;
    }
    // Outer literal run: token 0, repeated 0xff bytes, a final length byte,
    // then `size` literal bytes.  length-3 = zeros*255 + 15 + final.
    const size_t literal_code = size - 3;
    size_t zeros = (literal_code - 15) / 255;
    size_t final_byte = literal_code - 15 - zeros * 255;
    if (final_byte == 0) {
        if (zeros == 0) {
            error = "literal-only encoder: unsupported length";
            return false;
        }
        --zeros;
        final_byte = 255;
    }
    output.push_back(0x00);
    output.insert(output.end(), zeros, 0x00);
    output.push_back(uint8_t(final_byte));
    output.insert(output.end(), input.begin(), input.end());
    output.insert(output.end(), {0x11, 0x00, 0x00});
    return true;
}

}  // namespace savedit
