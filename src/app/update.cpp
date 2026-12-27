#include "update.hpp"

#include "json_min.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace savedit {
namespace {

const char* const kDefaultApiUrl =
    "https://api.github.com/repos/unlimited-fun-ship-it/rex-m2ex-save-editor/releases/latest";

std::string trim(std::string value) {
    size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) ++begin;
    size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
    return value.substr(begin, end - begin);
}

std::string lower(std::string value) {
    for (char& c : value) c = char(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

std::string env_or(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    return (value && *value) ? std::string(value) : fallback;
}

std::string platform_asset_name() {
    const std::string override_name = env_or("SAVEDIT_UPDATE_ASSET", "");
    if (!override_name.empty()) return override_name;
#ifdef _WIN32
    return "rex-m2ex-save-editor-windows-x86_64.exe";
#else
    return "rex-m2ex-save-editor-linux-x86_64";
#endif
}

bool looks_like_url(const std::string& url) {
    if (url.find("https://") == 0 || url.find("http://") == 0) return true;
    return false;
}

// Safe shell quoting. Update URLs are fixed/release-provided and target paths
// are local paths; still refuse quotes/newlines and use platform-appropriate
// quoting before handing anything to the system shell.
bool quote_arg(const std::string& value, std::string& out) {
    if (value.empty()) return false;
    for (char c : value) {
        if (c == '\n' || c == '\r' || c == '\0' || c == '"') return false;
    }
#ifdef _WIN32
    std::string escaped;
    escaped.reserve(value.size() + 2);
    escaped.push_back('"');
    for (char c : value) {
        if (c == '%') escaped.push_back('%');  // cmd expands %NAME%
        escaped.push_back(c);
    }
    escaped.push_back('"');
    out = escaped;
#else
    out = "'";
    for (char c : value) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out += "'";
#endif
    return true;
}

#ifdef _WIN32
FILE* open_pipe(const std::string& command) { return _popen(command.c_str(), "r"); }
int close_pipe(FILE* pipe) { return _pclose(pipe); }
#else
FILE* open_pipe(const std::string& command) { return popen(command.c_str(), "r"); }
int close_pipe(FILE* pipe) {
    const int raw = pclose(pipe);
    if (raw == -1) return -1;
    if (WIFEXITED(raw)) return WEXITSTATUS(raw);
    return raw;
}
#endif

std::string user_agent() {
    return std::string("rex-m2ex-save-editor/") + editor_version();
}

bool fetch_text(const std::string& url, std::string& out, std::string& error) {
    if (!looks_like_url(url)) {
        error = "unsupported update URL (only http/https are allowed)";
        return false;
    }
    std::string quoted_url;
    if (!quote_arg(url, quoted_url)) {
        error = "invalid update URL";
        return false;
    }
#ifdef _WIN32
    const std::string redirect = " 2>NUL";
#else
    const std::string redirect = " 2>/dev/null";
#endif
    const std::string command = "curl -fsSL --max-time 30 -H \"User-Agent: " + user_agent() +
                                "\" -H \"Accept: application/vnd.github+json\" " + quoted_url + redirect;
    FILE* pipe = open_pipe(command);
    if (!pipe) {
        error = "could not start curl (is it installed?)";
        return false;
    }
    out.clear();
    char buffer[4096];
    size_t n = 0;
    while ((n = std::fread(buffer, 1, sizeof(buffer), pipe)) > 0) out.append(buffer, n);
    const int status = close_pipe(pipe);
    if (status != 0) {
        error = "update network request failed (curl exit " + std::to_string(status) + ")";
        return false;
    }
    if (out.empty()) {
        error = "update network request returned no data";
        return false;
    }
    return true;
}

bool download_file(const std::string& url, const std::string& path, std::string& error) {
    if (!looks_like_url(url)) {
        error = "unsupported update download URL (only http/https are allowed)";
        return false;
    }
    std::string quoted_url;
    std::string quoted_path;
    if (!quote_arg(url, quoted_url) || !quote_arg(path, quoted_path)) {
        error = "invalid update download URL or path";
        return false;
    }
    const std::string command = "curl -fsSL --max-time 120 -H \"User-Agent: " + user_agent() +
                                "\" -o " + quoted_path + " " + quoted_url;
#ifdef _WIN32
    const int status = std::system(command.c_str());
#else
    const int raw = std::system(command.c_str());
    const int status = (raw == -1) ? -1 : ((raw >> 8) & 0xFF);
#endif
    if (status != 0) {
        error = "update download failed (curl exit " + std::to_string(status) + ")";
        return false;
    }
    return true;
}

// Small FIPS 180-4 SHA-256 implementation (no external crypto dependency).
class Sha256 {
public:
    Sha256() { reset(); }

    void update(const uint8_t* data, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            buffer_[buffer_len_++] = data[i];
            if (buffer_len_ == 64) {
                transform(buffer_);
                total_ += 64;
                buffer_len_ = 0;
            }
        }
    }

    std::string hex() {
        const uint64_t total_bits = (total_ + buffer_len_) * 8;
        buffer_[buffer_len_++] = 0x80;
        if (buffer_len_ > 56) {
            while (buffer_len_ < 64) buffer_[buffer_len_++] = 0;
            transform(buffer_);
            buffer_len_ = 0;
        }
        while (buffer_len_ < 56) buffer_[buffer_len_++] = 0;
        for (int i = 7; i >= 0; --i) buffer_[buffer_len_++] = uint8_t((total_bits >> (i * 8)) & 0xFF);
        transform(buffer_);
        static const char* digits = "0123456789abcdef";
        std::string result;
        result.reserve(64);
        for (uint32_t word : state_) {
            for (int shift = 28; shift >= 0; shift -= 4) result.push_back(digits[(word >> shift) & 0xF]);
        }
        return result;
    }

private:
    std::array<uint32_t, 8> state_{};
    uint8_t buffer_[64]{};
    size_t buffer_len_ = 0;
    uint64_t total_ = 0;

    void reset() {
        state_ = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                  0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
        buffer_len_ = 0;
        total_ = 0;
    }

    static uint32_t rotr(uint32_t value, unsigned count) {
        return (value >> count) | (value << (32 - count));
    }

    void transform(const uint8_t* block) {
        static const uint32_t k[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
            0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
            0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
            0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
            0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
            0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
            0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
            0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
            0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) |
                   (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t temp1 = h + s1 + ch + k[i] + w[i];
            const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = s0 + maj;
            h = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
        state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
    }
};

bool sha256_file(const std::string& path, std::string& hex, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot read downloaded update file";
        return false;
    }
    Sha256 hash;
    char buffer[8192];
    while (file) {
        file.read(buffer, sizeof(buffer));
        const std::streamsize n = file.gcount();
        if (n > 0) hash.update(reinterpret_cast<const uint8_t*>(buffer), size_t(n));
    }
    hex = hash.hex();
    return true;
}

std::string self_path() {
#ifdef _WIN32
    char buffer[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameA(nullptr, buffer, DWORD(sizeof(buffer)));
    if (n > 0 && n < sizeof(buffer)) return std::string(buffer, n);
    return std::string();
#else
    char buffer[4096];
    const ssize_t n = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (n > 0) return std::string(buffer, size_t(n));
    return std::string();
#endif
}

std::string version_from_tag(std::string tag) {
    tag = trim(tag);
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
    return tag;
}

// Numeric dotted version comparison; pre-release/build suffixes are ignored for
// ordering (this project uses plain x.y.z tags).
std::vector<int> version_parts(const std::string& version) {
    std::vector<int> parts;
    std::string current;
    for (char c : version) {
        if (c >= '0' && c <= '9') current.push_back(c);
        else if (c == '.') {
            parts.push_back(current.empty() ? 0 : std::atoi(current.c_str()));
            current.clear();
        }
        else break;
    }
    parts.push_back(current.empty() ? 0 : std::atoi(current.c_str()));
    return parts;
}

int compare_versions(const std::string& left, const std::string& right) {
    const std::vector<int> a = version_parts(left);
    const std::vector<int> b = version_parts(right);
    const size_t n = std::max(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const int av = i < a.size() ? a[i] : 0;
        const int bv = i < b.size() ? b[i] : 0;
        if (av < bv) return -1;
        if (av > bv) return 1;
    }
    return 0;
}

std::string truncate_notes(std::string notes) {
    constexpr size_t kMax = 2000;
    if (notes.size() > kMax) {
        notes.resize(kMax);
        notes += "...";
    }
    return notes;
}

bool parse_checksum(const std::string& text, const std::string& asset, std::string& checksum) {
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        std::string hash, name;
        if (!(fields >> hash)) continue;
        if (!(fields >> name)) continue;
        if (!name.empty() && name[0] == '*') name.erase(0, 1);
        if (name != asset) continue;
        if (hash.size() != 64) continue;
        bool valid = true;
        for (char c : hash) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) { valid = false; break; }
        }
        if (!valid) continue;
        checksum = lower(hash);
        return true;
    }
    return false;
}

std::string staged_path(const std::string& target) {
    std::string lowered = lower(target);
    if (lowered.size() >= 4 && lowered.compare(lowered.size() - 4, 4, ".exe") == 0) {
        return target.substr(0, target.size() - 4) + ".new.exe";
    }
    return target + ".new";
}

UpdateApply apply_update_impl(const UpdateCheck& info, const std::string& target_override) {
    UpdateApply result;
    result.current_version = info.current_version;
    result.latest_version = info.latest_version;
    result.available = info.available;
    if (!info.ok) {
        result.error = info.error.empty() ? "update check failed" : info.error;
        return result;
    }
    if (!info.available) {
        result.ok = true;
        result.message = "Already up to date (" + info.current_version + ").";
        return result;
    }
    if (info.asset_url.empty() || info.checksum_asset_url.empty()) {
        result.error = "latest release has no downloadable asset or SHA256SUMS for this platform";
        return result;
    }
    const std::string target = target_override.empty() ? self_path() : target_override;
    if (target.empty()) {
        result.error = "could not determine the current executable path; pass --update-target";
        return result;
    }
    std::string checksum_text;
    std::string error;
    if (!fetch_text(info.checksum_asset_url, checksum_text, error)) {
        result.error = "could not download SHA256SUMS: " + error;
        return result;
    }
    std::string expected;
    if (!parse_checksum(checksum_text, info.asset_name, expected)) {
        result.error = "SHA256SUMS does not contain the selected asset (" + info.asset_name + ")";
        return result;
    }
    const std::string staged = staged_path(target);
    std::remove(staged.c_str());
    if (!download_file(info.asset_url, staged, error)) {
        result.error = error;
        return result;
    }
    result.downloaded = true;
    std::string actual;
    if (!sha256_file(staged, actual, error)) {
        std::remove(staged.c_str());
        result.error = error;
        return result;
    }
    if (actual != expected) {
        std::remove(staged.c_str());
        result.error = "SHA-256 mismatch: expected " + expected + ", got " + actual;
        return result;
    }
#ifndef _WIN32
    ::chmod(staged.c_str(), 0755);
#endif
    // Try an atomic-ish rename swap. A running Windows executable cannot be
    // replaced, so fall back to left-behind .new.exe with clear instructions.
    const std::string backup = target + ".old";
    std::remove(backup.c_str());
    bool moved_old = false;
    if (std::rename(target.c_str(), backup.c_str()) == 0) {
        moved_old = true;
        if (std::rename(staged.c_str(), target.c_str()) == 0) {
            result.ok = true;
            result.installed = true;
            result.restart_required = true;
            result.path = target;
            result.backup = backup;
            result.message = "Updated to " + info.latest_version + ". Restart the editor to run the new version.";
            return result;
        }
        // restore the previous binary
        std::rename(backup.c_str(), target.c_str());
    }
    (void)moved_old;
    result.ok = true;
    result.downloaded = true;
    result.installed = false;
    result.restart_required = true;
    result.path = staged;
    result.message = "Downloaded and verified " + info.asset_name + " (" + expected.substr(0, 12) +
                     "...) to " + staged + ". Close the editor and replace " + target + " with this file.";
    return result;
}

}  // namespace

const char* editor_version() { return SAVEDIT_VERSION; }

std::string editor_version_string() {
    return std::string("REX/M2EX Save Editor ") + editor_version();
}

UpdateCheck check_for_update() {
    UpdateCheck info;
    info.current_version = editor_version();
    const std::string api_url = env_or("SAVEDIT_UPDATE_API_URL", kDefaultApiUrl);
    std::string text;
    if (!fetch_text(api_url, text, info.error)) return info;
    try {
        const JsonValue root = parse_json(text);
        if (!root.is_object()) throw JsonError("release response is not an object");
        const JsonValue* tag = root.find("tag_name");
        if (!tag || !tag->is_string()) throw JsonError("release response has no tag_name");
        info.tag = tag->text;
        info.latest_version = version_from_tag(info.tag);
        const JsonValue* url = root.find("html_url");
        if (url && url->is_string()) info.release_url = url->text;
        const JsonValue* body = root.find("body");
        if (body && body->is_string()) info.notes = truncate_notes(body->text);
        const std::string wanted_asset = platform_asset_name();
        const JsonValue* assets = root.find("assets");
        if (assets && assets->is_array()) {
            for (const JsonValue& asset : assets->items) {
                if (!asset.is_object()) continue;
                const JsonValue* name = asset.find("name");
                const JsonValue* download = asset.find("browser_download_url");
                if (!name || !name->is_string() || !download || !download->is_string()) continue;
                if (name->text == wanted_asset) {
                    info.asset_name = name->text;
                    info.asset_url = download->text;
                }
                else if (name->text == "SHA256SUMS") {
                    info.checksum_asset_url = download->text;
                }
            }
        }
        info.available = compare_versions(info.latest_version, info.current_version) > 0;
        info.ok = true;
    }
    catch (const std::exception& error) {
        info.ok = false;
        info.error = std::string("could not parse release metadata: ") + error.what();
    }
    return info;
}

UpdateApply apply_update(const std::string& target_override) {
    const UpdateCheck info = check_for_update();
    return apply_update_impl(info, target_override);
}

std::string update_check_json(const UpdateCheck& info) {
    std::string out = "{\"ok\":";
    out += info.ok ? "true" : "false";
    out += ",\"current_version\":" + json_escape(info.current_version);
    out += ",\"latest_version\":" + json_escape(info.latest_version);
    out += ",\"available\":";
    out += info.available ? "true" : "false";
    out += ",\"tag\":" + json_escape(info.tag);
    out += ",\"release_url\":" + json_escape(info.release_url);
    out += ",\"asset_name\":" + json_escape(info.asset_name);
    out += ",\"asset_url\":" + json_escape(info.asset_url);
    out += ",\"checksum_url\":" + json_escape(info.checksum_asset_url);
    out += ",\"notes\":" + json_escape(info.notes);
    out += ",\"error\":" + json_escape(info.error) + "}";
    return out;
}

std::string update_apply_json(const UpdateApply& info) {
    std::string out = "{\"ok\":";
    out += info.ok ? "true" : "false";
    out += ",\"available\":";
    out += info.available ? "true" : "false";
    out += ",\"installed\":";
    out += info.installed ? "true" : "false";
    out += ",\"downloaded\":";
    out += info.downloaded ? "true" : "false";
    out += ",\"restart_required\":";
    out += info.restart_required ? "true" : "false";
    out += ",\"current_version\":" + json_escape(info.current_version);
    out += ",\"latest_version\":" + json_escape(info.latest_version);
    out += ",\"message\":" + json_escape(info.message);
    out += ",\"path\":" + json_escape(info.path);
    out += ",\"backup\":" + json_escape(info.backup);
    out += ",\"error\":" + json_escape(info.error) + "}";
    return out;
}

}  // namespace savedit
