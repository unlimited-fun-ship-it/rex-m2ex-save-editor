// Shared parsers for the game's export_descr_* / descr_sm_factions text files.
//
// Every table is an *ordered list*: the engine derives the numeric indexes that
// are stored in campaign saves from the definition order in these files, so the
// order produced here is the id space the save format uses.  The parsers mirror
// the engine's own loaders:
//   * traits      - src/game/character_traits_db.cpp parse_character_traits()
//                   (`while word_is("Trait")`, then per-level `Threshold`
//                   lines; the trigger section that follows is ignored)
//   * ancillaries - src/game/character_ancillaries_db.cpp parse_ancillaries()
//                   (`while word_is("Ancillary")`, triggers ignored)
//   * units       - src/game/unit_db.cpp UNIT_DESCRIPTION::read()
//                   (one record per `type <phrase>` line, file order)
//   * buildings   - src/game/building_db.cpp parse_description()
//                   (`building <chain> { .. levels a b c { .. } ..
//                   plugins <name...> { .. } }`; block content is brace-scoped)
//   * factions    - src/game/faction_db.cpp open_faction_db()
//                   (one record per `faction <key>` line, file order ==
//                   FACTION_TYPE)
//
// A missing/unreadable file leaves its table empty and a false *_ok flag; the
// campaign parsers then keep numeric ids.  Nothing here throws.
#include "data_files.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace savedit {
namespace datafiles {
namespace {

// ---- text helpers ---------------------------------------------------------

void strip_utf8_bom(std::string& line) {
    if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
        static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
        line.erase(0, 3);
    }
}

std::string trim(const std::string& text) {
    size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) ++begin;
    size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return text.substr(begin, end - begin);
}

// The data files use ';' for comments.  Definitions never contain one before
// the interesting token, so cutting at the first ';' is what the engine's
// DESCR_PARSER does as well (comments and blank lines are skipped).
std::string strip_comment(const std::string& line) {
    const size_t comment = line.find(';');
    return trim(comment == std::string::npos ? line : line.substr(0, comment));
}

std::vector<std::string> split_words(const std::string& line) {
    std::vector<std::string> words;
    std::string current;
    for (char c : line) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!current.empty()) {
                words.push_back(current);
                current.clear();
            }
        }
        else {
            current.push_back(c);
        }
    }
    if (!current.empty()) words.push_back(current);
    return words;
}

char lower_ascii(char c) { return char(std::tolower(static_cast<unsigned char>(c))); }

bool equal_ci(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (lower_ascii(a[i]) != lower_ascii(b[i])) return false;
    }
    return true;
}

// Only ASCII keywords are case-folded; data identifiers are compared exactly
// first (the game is case-sensitive for RESOURCE_IDs) and case-insensitively
// as a fallback for hand-edited files.
std::string lower_copy(const std::string& text) {
    std::string out = text;
    for (char& c : out) c = lower_ascii(c);
    return out;
}

bool parse_int(const std::string& text, int& value) {
    if (text.empty()) return false;
    try {
        size_t used = 0;
        const int parsed = std::stoi(text, &used);
        if (used != text.size()) return false;
        value = parsed;
        return true;
    }
    catch (...) {
        return false;
    }
}

bool read_lines(const std::string& path, std::vector<std::string>& lines) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    lines.clear();
    std::string line;
    bool first = true;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            strip_utf8_bom(line);
            first = false;
        }
        lines.push_back(line);
    }
    return true;
}

std::string join_path(const std::string& directory, const char* file) {
    if (directory.empty()) return file;
    const char last = directory.back();
    if (last == '/' || last == '\\') return directory + file;
    return directory + "/" + file;
}

// Counts brace nesting on a line.  Quoted strings do not occur in these files;
// inline `requires factions { a b }` clauses net to zero, which is all that is
// needed to tell top-level `building` lines from block content.
void brace_delta(const std::string& line, int& depth) {
    for (char c : line) {
        if (c == '{') ++depth;
        else if (c == '}') --depth;
    }
    if (depth < 0) depth = 0;
}

// ---- trait table ----------------------------------------------------------

void parse_traits(const std::vector<std::string>& lines, Tables& tables) {
    TraitDef current;
    bool have_current = false;
    for (size_t line_index = 0; line_index < lines.size(); ++line_index) {
        const std::string line = strip_comment(lines[line_index]);
        if (line.empty()) continue;
        const std::vector<std::string> words = split_words(line);
        if (words.empty()) continue;
        const std::string& head = words[0];
        if (equal_ci(head, "Trait") && words.size() >= 2) {
            if (have_current) tables.traits.push_back(current);
            current = TraitDef();
            current.name = words[1];
            current.line = int(line_index + 1);
            have_current = true;
            continue;
        }
        // The trigger section follows the trait definitions; the engine stops
        // reading traits there, so anything after it is not part of the index space.
        if (equal_ci(head, "Trigger")) break;
        if (!have_current) continue;
        if (equal_ci(head, "Threshold") && words.size() >= 2) {
            int threshold = 0;
            if (parse_int(words[1], threshold)) current.thresholds.push_back(threshold);
        }
        else if (equal_ci(head, "AntiTraits")) {
            for (size_t i = 1; i < words.size(); ++i) {
                std::string anti = words[i];
                while (!anti.empty() && (anti.back() == ',' || anti.back() == ';')) anti.pop_back();
                if (!anti.empty()) current.anti_traits.push_back(std::move(anti));
            }
        }
        else if (equal_ci(head, "NoGoingBackLevel") && words.size() >= 2) {
            int level = 0;
            if (parse_int(words[1], level)) current.no_going_back_level = level;
        }
        else if (equal_ci(head, "Level")) {
            ++current.levels;
        }
        else if (equal_ci(head, "Effect")) {
            ++current.effects;
        }
    }
    if (have_current) tables.traits.push_back(current);
    tables.traits_ok = !tables.traits.empty();
}

// ---- ancillary table ------------------------------------------------------

void parse_ancillaries(const std::vector<std::string>& lines, Tables& tables) {
    AncillaryDef current;
    bool have_current = false;
    for (const std::string& raw : lines) {
        const std::string line = strip_comment(raw);
        if (line.empty()) continue;
        const std::vector<std::string> words = split_words(line);
        if (words.empty()) continue;
        if (equal_ci(words[0], "Ancillary") && words.size() >= 2) {
            if (have_current) tables.ancillaries.push_back(current);
            current = AncillaryDef();
            current.name = words[1];
            have_current = true;
            continue;
        }
        // Trigger definitions follow the ancillary definitions and reference
        // them (AcquireAncillary etc.); they are not part of the id space.
        if (equal_ci(words[0], "Trigger")) break;
        if (have_current && equal_ci(words[0], "Unique")) current.unique = true;
    }
    if (have_current) tables.ancillaries.push_back(current);
    tables.ancillaries_ok = !tables.ancillaries.empty();
}

// ---- unit table -----------------------------------------------------------

void parse_units(const std::vector<std::string>& lines, Tables& tables) {
    for (const std::string& raw : lines) {
        const std::string line = strip_comment(raw);
        if (line.empty()) continue;
        const std::vector<std::string> words = split_words(line);
        if (words.size() < 2) continue;
        if (!equal_ci(words[0], "type")) continue;
        // The unit type is a phrase (it contains spaces), exactly as the engine
        // reads it with parser.phrase() after the `type` keyword.
        std::string name;
        for (size_t i = 1; i < words.size(); ++i) {
            if (!name.empty()) name.push_back(' ');
            name += words[i];
        }
        if (name.empty()) continue;
        UnitDef def;
        def.name = name;
        tables.units.push_back(def);
    }
    tables.units_ok = !tables.units.empty();
}

// ---- building table -------------------------------------------------------

bool is_brace_token(const std::string& token) { return token == "{" || token == "}"; }

void parse_buildings(const std::vector<std::string>& lines, Tables& tables) {
    int depth = 0;
    bool have_current = false;
    bool have_levels = false;
    bool have_plugins = false;
    BuildingDef current;

    for (const std::string& raw : lines) {
        const std::string line = strip_comment(raw);
        if (line.empty()) continue;
        const std::vector<std::string> words = split_words(line);
        if (!words.empty()) {
            const std::string& head = words[0];
            if (depth == 0 && equal_ci(head, "building") && words.size() >= 2) {
                if (have_current) tables.buildings.push_back(current);
                current = BuildingDef();
                current.name = words[1];
                have_current = true;
                have_levels = false;
                have_plugins = false;
            }
            else if (have_current && depth == 1 && !have_levels && equal_ci(head, "levels")) {
                std::vector<std::string> levels;
                for (size_t i = 1; i < words.size(); ++i) {
                    if (is_brace_token(words[i])) continue;
                    levels.push_back(words[i]);
                }
                current.levels = std::move(levels);
                have_levels = true;
            }
            else if (have_current && depth == 1 && !have_plugins && equal_ci(head, "plugins")) {
                // `plugins <name> <name> ...` declares the number of plugin
                // slots; the saved BUILDING block is sized from it (the campaign
                // edit code appends a block with 2 bytes per plugin slot).
                int count = 0;
                for (size_t i = 1; i < words.size(); ++i) {
                    if (is_brace_token(words[i])) continue;
                    ++count;
                }
                current.plugins = count;
                have_plugins = true;
            }
        }
        brace_delta(line, depth);
    }
    if (have_current) tables.buildings.push_back(current);
    tables.buildings_ok = !tables.buildings.empty();
}

// ---- faction key table ----------------------------------------------------

void parse_factions(const std::vector<std::string>& lines, Tables& tables) {
    for (const std::string& raw : lines) {
        const std::string line = strip_comment(raw);
        if (line.empty()) continue;
        const std::vector<std::string> words = split_words(line);
        if (words.size() < 2) continue;
        if (!equal_ci(words[0], "faction")) continue;
        // `faction <key> [shadowed_by ... | shadowing ... | spawned_by ...]`:
        // some files write a comma after the key (mongols, spawned_on_event).
        std::string key = words[1];
        while (!key.empty() && (key.back() == ',' || key.back() == ';')) key.pop_back();
        if (!key.empty()) tables.faction_keys.push_back(std::move(key));
    }
    tables.factions_ok = !tables.faction_keys.empty();
}

// text/english/names.txt: `{Internal_Name}In game name` per line.  The first
// line is a marker (e.g. "M2TW strings") and comments/blank lines are ignored.
void parse_display_names(const std::vector<std::string>& lines, Tables& tables) {
    for (const std::string& raw : lines) {
        const std::string line = trim(raw);
        if (line.empty() || line[0] == ';') continue;
        if (line[0] != '{') continue;
        const size_t close = line.find('}', 1);
        if (close == std::string::npos) continue;
        const std::string key = line.substr(1, close - 1);
        const std::string value = trim(line.substr(close + 1));
        if (key.empty() || value.empty()) continue;
        tables.display_names.emplace(key, value);
    }
    tables.names_ok = !tables.display_names.empty();
}

// export_descr_guilds.txt: one `Guild <name>` line per guild, in load order.
void parse_guilds(const std::vector<std::string>& lines, Tables& tables) {
    for (const std::string& raw : lines) {
        const std::string line = strip_comment(raw);
        if (line.empty()) continue;
        const std::vector<std::string> words = split_words(line);
        if (!words.empty() && equal_ci(words[0], "Trigger")) break;
        if (words.size() >= 2 && equal_ci(words[0], "Guild")) {
            tables.guilds.push_back(words[1]);
        }
    }
    tables.guilds_ok = !tables.guilds.empty();
}

// descr_campaign_db.xml: tolerate the mod files' occasional unquoted bool
// attribute (`bool=false`), comments, XML declarations and nested sections.
// The relevant values are leaf tags with one attribute; tag -> value.
void parse_campaign_db(const std::vector<std::string>& lines, Tables& tables) {
    std::string text;
    for (const std::string& line : lines) {
        text += line;
        text.push_back('\n');
    }
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t open = text.find('<', pos);
        if (open == std::string::npos) break;
        if (text.compare(open, 4, "<!--") == 0) {
            const size_t end = text.find("-->", open + 4);
            pos = end == std::string::npos ? text.size() : end + 3;
            continue;
        }
        if (text.compare(open, 2, "<?") == 0) {
            const size_t end = text.find("?>", open + 2);
            pos = end == std::string::npos ? text.size() : end + 2;
            continue;
        }
        const size_t close = text.find('>', open + 1);
        if (close == std::string::npos) break;
        pos = close + 1;
        std::string body = trim(text.substr(open + 1, close - open - 1));
        if (body.empty() || body[0] == '/' || body[0] == '!') continue;
        const size_t space = body.find_first_of(" \t\r\n");
        const std::string name = body.substr(0, space == std::string::npos ? body.size() : space);
        if (name.empty()) continue;
        const size_t equals = body.find('=');
        if (equals == std::string::npos) continue;
        size_t value_start = equals + 1;
        while (value_start < body.size() && std::isspace(static_cast<unsigned char>(body[value_start]))) ++value_start;
        std::string value;
        if (value_start < body.size() && (body[value_start] == '"' || body[value_start] == '\'')) {
            const char quote = body[value_start++];
            const size_t value_end = body.find(quote, value_start);
            value = body.substr(value_start, value_end == std::string::npos ? std::string::npos : value_end - value_start);
        }
        else {
            size_t value_end = value_start;
            while (value_end < body.size() && !std::isspace(static_cast<unsigned char>(body[value_end])) &&
                   body[value_end] != '/' && body[value_end] != '>') {
                ++value_end;
            }
            value = body.substr(value_start, value_end - value_start);
        }
        if (!value.empty()) tables.campaign_db[name] = value;
    }
    tables.campaign_db_ok = !tables.campaign_db.empty();
}


// ---- map regions (descr_regions.txt + map_regions.tga) --------------------

bool read_binary_file(const std::string& path, std::vector<uint8_t>& bytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !bytes.empty();
}

// descr_regions.txt: an unindented region name followed by indented fields
// (settlement, owner, rebel owner, "R G B", resources, ...).  Only the name,
// settlement, starting owner and RGB are needed for coordinate lookup.
void parse_descr_regions(const std::vector<std::string>& lines, MapData& map) {
    std::string current;
    std::vector<std::string> fields;
    std::vector<MapRegionDef> regions;
    const auto flush = [&]() {
        if (current.empty() || fields.size() < 4) return;
        MapRegionDef region;
        region.name = current;
        region.settlement = fields[0];
        region.owner = fields[1];
        std::istringstream rgb(fields[3]);
        if (!(rgb >> region.r >> region.g >> region.b)) return;
        regions.push_back(std::move(region));
    };
    for (const std::string& raw : lines) {
        const std::string line = trim(raw);
        if (line.empty() || line[0] == ';') continue;
        if (line[0] == '{' || line[0] == '}') continue;
        const bool top_level = !raw.empty() && raw[0] != ' ' && raw[0] != '\t';
        if (top_level) {
            flush();
            current = line;
            fields.clear();
            continue;
        }
        if (!current.empty()) fields.push_back(line);
    }
    flush();
    if (!regions.empty()) map.regions = std::move(regions);
}

bool load_map_regions(const std::vector<std::string>& dirs, Tables& tables) {
    for (const std::string& directory : dirs) {
        if (directory.empty()) continue;
        const std::string tga_path = join_path(directory, "world/maps/base/map_regions.tga");
        const std::string descr_path = join_path(directory, "world/maps/base/descr_regions.txt");
        std::vector<uint8_t> tga;
        std::vector<std::string> lines;
        if (!read_binary_file(tga_path, tga) || !read_lines(descr_path, lines)) continue;
        MapData map;
        parse_descr_regions(lines, map);
        if (map.regions.empty() || tga.size() < 18) continue;
        const size_t id_length = tga[0];
        const size_t color_map_type = tga[1];
        const size_t image_type = tga[2];
        const int width = int(tga[12]) | (int(tga[13]) << 8);
        const int height = int(tga[14]) | (int(tga[15]) << 8);
        const int bpp = tga[16];
        const size_t color_map_bytes = color_map_type
                                           ? ((size_t(tga[5]) | (size_t(tga[6]) << 8)) *
                                              ((size_t(tga[7]) + 7) / 8))
                                           : 0;
        const size_t data_offset = 18 + id_length + color_map_bytes;
        if (width <= 0 || height <= 0 || (image_type != 2 && image_type != 10) ||
            (bpp != 24 && bpp != 32) || tga.size() <= data_offset) continue;
        const size_t bytes_per_pixel = size_t(bpp / 8);
        const size_t pixel_count = size_t(width) * size_t(height);
        std::vector<uint8_t> raw(pixel_count * bytes_per_pixel, 0);
        if (image_type == 2) {
            if (tga.size() - data_offset < raw.size()) continue;
            std::copy(tga.begin() + std::ptrdiff_t(data_offset),
                      tga.begin() + std::ptrdiff_t(data_offset + raw.size()), raw.begin());
        }
        else {
            size_t src = data_offset;
            size_t dst_pixel = 0;
            while (dst_pixel < pixel_count && src < tga.size()) {
                const uint8_t packet = tga[src++];
                const size_t count = size_t(packet & 0x7f) + 1;
                if (packet & 0x80) {
                    if (src + bytes_per_pixel > tga.size()) break;
                    for (size_t i = 0; i < count && dst_pixel < pixel_count; ++i, ++dst_pixel) {
                        std::copy(tga.begin() + std::ptrdiff_t(src),
                                  tga.begin() + std::ptrdiff_t(src + bytes_per_pixel),
                                  raw.begin() + std::ptrdiff_t(dst_pixel * bytes_per_pixel));
                    }
                    src += bytes_per_pixel;
                }
                else {
                    const size_t bytes = count * bytes_per_pixel;
                    if (src + bytes > tga.size()) break;
                    for (size_t i = 0; i < count && dst_pixel < pixel_count; ++i, ++dst_pixel) {
                        std::copy(tga.begin() + std::ptrdiff_t(src + i * bytes_per_pixel),
                                  tga.begin() + std::ptrdiff_t(src + (i + 1) * bytes_per_pixel),
                                  raw.begin() + std::ptrdiff_t(dst_pixel * bytes_per_pixel));
                    }
                    src += bytes;
                }
            }
            if (dst_pixel < pixel_count) continue;
        }
        std::map<uint32_t, int> by_color;
        for (size_t i = 0; i < map.regions.size(); ++i) {
            const MapRegionDef& region = map.regions[i];
            by_color[uint32_t((region.r & 0xff) << 16 | (region.g & 0xff) << 8 | (region.b & 0xff))] = int(i);
        }
        map.width = width;
        map.height = height;
        map.pixels.assign(pixel_count, -1);
        map.pixel_colors.assign(pixel_count, 0);
        for (size_t i = 0; i < pixel_count; ++i) {
            const uint8_t* p = raw.data() + i * bytes_per_pixel;
            const uint32_t color = uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | uint32_t(p[0]);
            map.pixel_colors[i] = color;
            const auto found = by_color.find(color);
            if (found != by_color.end()) map.pixels[i] = int16_t(found->second);
        }
        map.loaded = true;
        tables.map = std::move(map);
        tables.map_regions_ok = true;
        tables.loaded_paths.push_back(tga_path);
        tables.loaded_paths.push_back(descr_path);
        return true;
    }
    return false;
}

// ---- lookup helpers -------------------------------------------------------

template <typename T>
int find_index(const std::vector<T>& items, const std::string& name) {
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].name == name) return int(i);
    }
    const std::string needle = lower_copy(name);
    for (size_t i = 0; i < items.size(); ++i) {
        if (lower_copy(items[i].name) == needle) return int(i);
    }
    return -1;
}

}  // namespace

int MapData::region_at(int x, int y) const {
    if (!loaded || x < 0 || y < 0 || x >= width || y >= height) return -1;
    const size_t index = size_t(y) * size_t(width) + size_t(x);
    if (pixels[index] >= 0) return pixels[index];
    // Black/white pixels are settlement/port markers, not water.  For those,
    // use the nearest region colour (settlement tiles sit in their region).
    const uint32_t color = pixel_colors[index];
    if (color != 0x000000u && color != 0xffffffu) return -1;
    int best = -1;
    int best_distance = 1000000;
    for (int radius = 1; radius <= 3 && best < 0; ++radius) {
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (dx == 0 && dy == 0) continue;
                if (std::abs(dx) != radius && std::abs(dy) != radius) continue;
                const int nx = x + dx;
                const int ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
                const int candidate = pixels[size_t(ny) * size_t(width) + size_t(nx)];
                if (candidate < 0) continue;
                const int distance = dx * dx + dy * dy;
                if (distance < best_distance) {
                    best_distance = distance;
                    best = candidate;
                }
            }
        }
    }
    return best;
}

int MapData::region_for_settlement(const std::string& settlement) const {
    for (size_t i = 0; i < regions.size(); ++i) {
        if (regions[i].settlement == settlement) return int(i);
    }
    const std::string needle = lower_copy(settlement);
    for (size_t i = 0; i < regions.size(); ++i) {
        if (lower_copy(regions[i].settlement) == needle) return int(i);
    }
    return -1;
}

std::string MapData::region_name_at(int x, int y) const {
    const int index = region_at(x, y);
    if (index < 0 || size_t(index) >= regions.size()) return {};
    return regions[size_t(index)].name;
}

bool Tables::load(const std::vector<std::string>& dirs) {
    traits.clear();
    ancillaries.clear();
    units.clear();
    buildings.clear();
    faction_keys.clear();
    guilds.clear();
    display_names.clear();
    campaign_db.clear();
    map = MapData();
    traits_ok = ancillaries_ok = units_ok = buildings_ok = factions_ok = names_ok = false;
    guilds_ok = campaign_db_ok = map_regions_ok = false;
    loaded_paths.clear();

    std::vector<std::string> lines;
    // First data directory that contains a file wins it (mod data overlays the
    // base install data).  Different files may come from different directories.
    const auto load_first = [&](const char* file, const auto& parse) -> bool {
        for (const std::string& directory : dirs) {
            if (directory.empty()) continue;
            const std::string path = join_path(directory, file);
            if (!read_lines(path, lines)) continue;
            loaded_paths.push_back(path);
            parse(lines, *this);
            return true;
        }
        return false;
    };

    load_first("export_descr_character_traits.txt", parse_traits);
    load_first("export_descr_ancillaries.txt", parse_ancillaries);
    load_first("export_descr_unit.txt", parse_units);
    load_first("export_descr_buildings.txt", parse_buildings);
    load_first("descr_sm_factions.txt", parse_factions);
    load_first("export_descr_guilds.txt", parse_guilds);
    load_first("descr_campaign_db.xml", parse_campaign_db);
    if (!load_first("text/english/names.txt", parse_display_names)) {
        load_first("text/names.txt", parse_display_names);
    }
    load_map_regions(dirs, *this);
    return traits_ok || ancillaries_ok || units_ok || buildings_ok || factions_ok || names_ok ||
           guilds_ok || campaign_db_ok || map_regions_ok;
}

bool Tables::load_traits_file(const std::string& path) {
    traits.clear();
    traits_ok = false;
    loaded_paths.clear();
    std::vector<std::string> lines;
    if (!read_lines(path, lines)) return false;
    loaded_paths.push_back(path);
    parse_traits(lines, *this);
    return traits_ok;
}

std::string Tables::campaign_db_value(const std::string& key, const std::string& fallback) const {
    const auto found = campaign_db.find(key);
    return found == campaign_db.end() ? fallback : found->second;
}

int Tables::campaign_db_int(const std::string& key, int fallback) const {
    const auto found = campaign_db.find(key);
    if (found == campaign_db.end()) return fallback;
    int value = fallback;
    return parse_int(found->second, value) ? value : fallback;
}

std::string Tables::trait_name(int index) const {
    if (index < 0 || size_t(index) >= traits.size()) return {};
    return traits[size_t(index)].name;
}

std::string Tables::ancillary_name(int index) const {
    if (index < 0 || size_t(index) >= ancillaries.size()) return {};
    return ancillaries[size_t(index)].name;
}

std::string Tables::unit_name(int index) const {
    if (index < 0 || size_t(index) >= units.size()) return {};
    return units[size_t(index)].name;
}

std::string Tables::building_name(int index) const {
    if (index < 0 || size_t(index) >= buildings.size()) return {};
    return buildings[size_t(index)].name;
}

std::string Tables::building_level_name(int building_index, int level) const {
    if (building_index < 0 || size_t(building_index) >= buildings.size()) return {};
    const std::vector<std::string>& levels = buildings[size_t(building_index)].levels;
    if (level < 0 || size_t(level) >= levels.size()) return {};
    return levels[size_t(level)];
}

std::string Tables::faction_key(int index) const {
    if (index < 0 || size_t(index) >= faction_keys.size()) return {};
    return faction_keys[size_t(index)];
}

std::string Tables::display_name(const std::string& internal) const {
    const auto found = display_names.find(internal);
    if (found != display_names.end()) return found->second;
    return internal;
}

std::string Tables::full_console_name(const std::string& forename, const std::string& surname) const {
    if (surname.empty()) return forename;
    if (forename.empty()) return surname;
    return forename + " " + surname;
}

std::string Tables::full_display_name(const std::string& forename, const std::string& surname) const {
    return full_console_name(display_name(forename), display_name(surname));
}

int Tables::trait_index(const std::string& name) const { return find_index(traits, name); }
int Tables::ancillary_index(const std::string& name) const { return find_index(ancillaries, name); }
int Tables::unit_index(const std::string& name) const { return find_index(units, name); }
int Tables::building_index(const std::string& name) const { return find_index(buildings, name); }

int Tables::trait_level_from_points(int trait_index_value, int points) const {
    // The engine's CHARACTER_TRAIT_DESCRIPTION always has a synthetic level 0
    // with threshold 0; the file thresholds describe levels 1..N.  The current
    // level is the number of level thresholds reached, capped at N.
    if (!traits_ok || trait_index_value < 0 || size_t(trait_index_value) >= traits.size()) return -1;
    const std::vector<int>& thresholds = traits[size_t(trait_index_value)].thresholds;
    int level = 0;
    for (int threshold : thresholds) {
        if (points >= threshold) ++level;
    }
    if (level > int(thresholds.size())) level = int(thresholds.size());
    return level;
}

}  // namespace datafiles
}  // namespace savedit
