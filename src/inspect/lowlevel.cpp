#include "lowlevel.hpp"

#include "campaign.hpp"
#include "checksum.hpp"
#include "save_format.hpp"
#include "stream.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace savedit {
namespace lowlevel {
namespace {

using Bytes = std::vector<uint8_t>;

// ---- small byte/format helpers -------------------------------------------

Bytes read_file_bytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool has(const Bytes& data, size_t pos, size_t width) {
    return pos <= data.size() && width <= data.size() - pos;
}

uint32_t read_u32(const Bytes& data, size_t pos) {
    uint32_t value = 0;
    if (!has(data, pos, 4)) return value;
    std::memcpy(&value, &data[pos], 4);
    return value;
}

uint64_t read_u64(const Bytes& data, size_t pos) {
    uint64_t value = 0;
    if (!has(data, pos, 8)) return value;
    std::memcpy(&value, &data[pos], 8);
    return value;
}

void write_u32(Bytes& data, size_t pos, uint32_t value) {
    if (!has(data, pos, 4)) throw std::runtime_error("lowlevel: write past end of buffer");
    for (int i = 0; i < 4; ++i) data[pos + size_t(i)] = uint8_t((value >> (8 * i)) & 0xFF);
}

std::string comma_num(uint64_t value) {
    const std::string digits = std::to_string(value);
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i != 0 && (digits.size() - i) % 3 == 0) out.push_back(',');
        out.push_back(digits[i]);
    }
    return out;
}

std::string hex_short(uint64_t value) {
    std::ostringstream out;
    out << std::hex << std::nouppercase << value;
    return out.str();
}

std::string hex_off(size_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << std::nouppercase << std::setw(7) << std::setfill('0') << value;
    return out.str();
}

std::string hex8(size_t value) {
    std::ostringstream out;
    out << std::hex << std::nouppercase << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') out.push_back('\\');
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string fmt_ptr(uint64_t value) {
    if (value == 0) return "null";
    return "@" + hex_short(value);
}

// m2sav prints large u32 values with their hex form, e.g. "2971444722 (0xb11ca5f2)".
std::string fmt_u32(uint32_t value) {
    std::ostringstream out;
    out << value;
    if (value > 0xFFFFu) out << " (0x" << std::hex << std::nouppercase << value << ")";
    return out.str();
}

std::string fmt_i32(int32_t value) {
    return std::to_string(value);
}

std::string fmt_u8(uint8_t value) {
    return std::to_string(unsigned(value));
}

std::string fmt_plain_number(double value) {
    std::ostringstream out;
    if (std::fabs(value - std::round(value)) < 1e-9 && std::fabs(value) < 1e15) {
        out << static_cast<long long>(std::llround(value));
    }
    else {
        out << value;
    }
    return out.str();
}

// m2sav's date display: "1080 (season 0)".
std::string fmt_date(double year, int season) {
    return fmt_plain_number(year) + " (season " + std::to_string(season) + ")";
}

std::string lowercase(std::string text) {
    for (char& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// ---- chunk tree -----------------------------------------------------------

struct MarkerSpan {
    size_t pos = 0;
    int32_t range = 0;
};

// Same census as campaign.cpp's count_world_markers: every self-describing
// ranged integrity marker under the world payload is a chunk. The parser's
// CampaignState::markers only holds the markers the walker explicitly read
// (915 on the baseline), while the chunk tree needs all of them (2,650).
std::vector<MarkerSpan> scan_markers(const Bytes& data, const SaveHeader& header) {
    std::vector<MarkerSpan> markers;
    if (header.marker_style != MarkerStyle::RANGED) return markers;
    if (header.world_end == 0 || header.world_end > data.size() || header.world_start >= header.world_end) {
        return markers;
    }
    const size_t end = header.world_end;
    for (size_t pos = header.world_start; pos + 8 <= end; ++pos) {
        const int32_t start = int32_t(read_u32(data, pos));
        const int32_t range = int32_t(read_u32(data, pos + 4));
        if (int64_t(start) + int64_t(header.marker_bias) != int64_t(pos)) continue;
        if (range < 8) continue;
        if (uint64_t(pos) + uint64_t(range) > end) continue;
        markers.push_back({pos, range});
    }
    return markers;
}

struct Node {
    size_t pos = 0;
    size_t range = 0;
    int depth = 0;            // relative to the tree root
    std::string path;         // "/", "/13", "/13/12", ...
    std::vector<int> children;
    std::string annotation;   // "  @pointer  \"string\"" appended by the annotator
};

struct Tree {
    std::vector<Node> nodes;
    std::vector<int> roots;
    int root = -1;
    int max_depth = 0;
    size_t marker_count = 0;
    std::vector<std::string> warnings;
    std::map<size_t, int> by_pos;
    std::map<std::string, int> by_path;

    const Node* find_node(size_t pos) const {
        auto it = by_pos.find(pos);
        return it == by_pos.end() ? nullptr : &nodes[size_t(it->second)];
    }
    int find_path(const std::string& path) const {
        auto it = by_path.find(path);
        return it == by_path.end() ? -1 : it->second;
    }
    // Deepest chunk containing offset (the decode/--at lookup rule).
    int containing(size_t offset) const {
        int best = -1;
        int best_depth = -1;
        for (size_t i = 0; i < nodes.size(); ++i) {
            const Node& node = nodes[i];
            if (node.pos <= offset && offset < node.pos + node.range && node.depth > best_depth) {
                best = int(i);
                best_depth = node.depth;
            }
        }
        return best;
    }
};

Tree build_tree(const Bytes& data, const SaveHeader& header, const std::vector<MarkerSpan>& markers) {
    (void)data;
    Tree tree;
    tree.marker_count = markers.size();
    std::vector<MarkerSpan> sorted = markers;
    std::sort(sorted.begin(), sorted.end(), [](const MarkerSpan& a, const MarkerSpan& b) {
        if (a.pos != b.pos) return a.pos < b.pos;
        return a.range > b.range;
    });
    std::vector<int> stack;
    for (const MarkerSpan& marker : sorted) {
        while (!stack.empty()) {
            const Node& parent = tree.nodes[size_t(stack.back())];
            if (parent.pos <= marker.pos &&
                marker.pos + size_t(marker.range) <= parent.pos + parent.range) {
                break;
            }
            stack.pop_back();
        }
        Node node;
        node.pos = marker.pos;
        node.range = size_t(marker.range);
        const int index = int(tree.nodes.size());
        tree.nodes.push_back(node);
        if (stack.empty()) {
            tree.roots.push_back(index);
        }
        else {
            tree.nodes[size_t(stack.back())].children.push_back(index);
        }
        stack.push_back(index);
    }
    if (tree.roots.empty()) return tree;

    // A well-formed M2EX payload has one root marker at world_start covering
    // the payload end. Prefer that marker if the scan ever finds a stray outer
    // marker; report anything else instead of hiding it.
    int root = -1;
    for (int candidate : tree.roots) {
        const Node& node = tree.nodes[size_t(candidate)];
        if (node.pos == header.world_start) {
            if (root < 0 || node.range > tree.nodes[size_t(root)].range) root = candidate;
        }
    }
    if (root < 0) {
        root = tree.roots.front();
        for (int candidate : tree.roots) {
            if (tree.nodes[size_t(candidate)].range > tree.nodes[size_t(root)].range) root = candidate;
        }
    }
    tree.root = root;
    if (tree.roots.size() > 1) {
        tree.warnings.push_back("marker scan found " + std::to_string(tree.roots.size()) +
                                " top-level chunks; showing the one at world_start");
    }
    const Node& root_node = tree.nodes[size_t(root)];
    if (root_node.pos != header.world_start) {
        tree.warnings.push_back("root chunk starts at " + hex_off(root_node.pos) + ", not at world_start " +
                                hex_off(header.world_start));
    }
    if (root_node.pos + root_node.range != header.world_end) {
        tree.warnings.push_back("root chunk ends at " + hex_off(root_node.pos + root_node.range) +
                                ", not at world_end " + hex_off(header.world_end));
    }

    // Paths and depths in pre-order; child order is marker position order.
    std::function<void(int, int, const std::string&)> assign = [&](int index, int depth,
                                                                   const std::string& path) {
        Node& node = tree.nodes[size_t(index)];
        node.depth = depth;
        node.path = path;
        tree.by_pos[node.pos] = index;
        tree.by_path[path] = index;
        tree.max_depth = std::max(tree.max_depth, depth);
        for (size_t i = 0; i < node.children.size(); ++i) {
            const int child = node.children[i];
            const std::string child_path = (path == "/" ? "" : path) + "/" + std::to_string(i);
            assign(child, depth + 1, child_path);
        }
    };
    assign(root, 0, "/");
    return tree;
}

// ---- parsed-object index (annotations, decode, links) ---------------------

struct Field {
    size_t offset = 0;
    std::string name;
    std::string type;
    std::string value;
};

struct KnownObject {
    std::string class_name;
    size_t pos = 0;
    uint64_t self_pointer = 0;
    bool tree_pointer = false;       // m2sav prints @pointer for this class
    std::vector<std::string> preview;  // quoted strings after @pointer in the tree
    std::string descriptor;          // "# object: ..." line for decode
    std::vector<Field> fields;       // exact-offset fields known to the parser
    std::vector<std::string> link_notes;  // "# links: ..." values without known offsets
};

struct ModelIndex {
    std::map<size_t, KnownObject> objects;         // marker position -> object
    std::map<size_t, std::string> section_class;   // marker position -> class from section layout
    std::map<size_t, std::string> section_name;    // marker position -> section name
    std::map<uint64_t, std::string> pointer_class; // object address -> class
};

// m2sav's class names for the root children the editor names as sections.
std::string section_class_name(const std::string& section) {
    static const std::map<std::string, std::string> names = {
        {"player_data", "WORLD_POINTERS"},
        {"hotseat_prefs", "WORLD_PARAMS"},
        {"calender", "WORLD_CALENDAR"},
        {"world_map", "WORLD_MAP"},
        {"strategy_map", "STRATEGY_MAP"},
        {"event_manager", "EVENT_MANAGER"},
        {"resource_manager", "RESOURCE_MANAGER"},
        {"road_manager", "ROAD_MANAGER"},
        {"diplomacy", "DIPLOMACY_MANAGER"},
        {"settlement_manager", "SETTLEMENT_MANAGER"},
        {"port_manager", "PORT_MANAGER"},
        {"fort_manager", "FORT_LIST"},
        {"watchtower_manager", "WATCHTOWER_LIST"},
        {"factions", "FACTION_LIST"},
    };
    auto it = names.find(section);
    return it == names.end() ? std::string() : it->second;
}

// Resource string wire size helper: card16 length (bytes) + bytes, including
// the trailing NUL. Used only to report string fields we already hold.
struct ParsedUString {
    bool ok = false;
    std::string text;
    size_t size = 0;
};

ParsedUString read_ustring(const Bytes& data, size_t pos, size_t limit) {
    ParsedUString result;
    if (pos + 2 > limit || pos + 2 > data.size()) return result;
    const uint16_t units = uint16_t(data[pos]) | (uint16_t(data[pos + 1]) << 8);
    if (units > 4096) return result;
    const size_t bytes = size_t(units) * 2;
    if (pos + 2 + bytes > limit || pos + 2 + bytes > data.size()) return result;
    result.text = utf16le_to_utf8(&data[pos + 2], units);
    result.size = 2 + bytes;
    result.ok = true;
    return result;
}

std::string resolve_pointer(uint64_t pointer, const std::map<uint64_t, std::string>& index) {
    if (pointer == 0) return "null";
    auto it = index.find(pointer);
    if (it == index.end()) return "unresolved";
    return it->second;
}

std::string join_strings(const std::vector<std::string>& parts, const std::string& separator) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += separator;
        out += parts[i];
    }
    return out;
}

std::string field_width_type(const std::string& type) {
    if (type == "ptr" || type == "u64") return "8";
    if (type == "u32" || type == "i32" || type == "f32" || type == "date") return "4";
    if (type == "u16") return "2";
    if (type == "u8") return "1";
    return "1";
}

// Adds a field only when its offset lies inside the chunk's marker range, so
// a layout mismatch can never print a value from a neighbouring chunk.
void add_field(KnownObject& object, const Node& node, const std::string& name,
               const std::string& type, size_t offset, const std::string& value) {
    if (offset < node.pos || offset >= node.pos + node.range) return;
    const size_t width = field_width_type(type) == "8"   ? 8
                         : field_width_type(type) == "4" ? 4
                         : field_width_type(type) == "2" ? 2
                                                          : 1;
    if (offset + width > node.pos + node.range) return;
    object.fields.push_back({offset, name, type, value});
}

ModelIndex build_model(const Bytes& data, const SaveHeader& header, const CampaignState& state,
                       const Tree& tree) {
    ModelIndex index;
    const Node* root_node = tree.find_node(header.world_start);
    const auto node_at = [&](size_t pos) -> const Node* { return tree.find_node(pos); };
    const auto add_object = [&](const KnownObject& object) {
        index.objects[object.pos] = object;
    };

    // Root: campaign path/name strings live at root+8; everything else comes
    // from the parsed state offsets.
    if (root_node != nullptr) {
        KnownObject root;
        root.class_name = "WORLD";
        root.pos = root_node->pos;
        std::ostringstream descriptor;
        descriptor << "world payload root, world version " << state.world_version;
        if (state.supported) {
            descriptor << ", " << state.factions.size() << " factions, "
                       << state.settlements.size() << " settlements";
        }
        root.descriptor = descriptor.str();
        const ParsedUString path = read_ustring(data, root_node->pos + 8, root_node->pos + root_node->range);
        if (path.ok) {
            root.preview.push_back(path.text);
            add_field(root, *root_node, "campaign_path", "ustr", root_node->pos + 8, quoted(path.text));
            const ParsedUString name =
                read_ustring(data, root_node->pos + 8 + path.size, root_node->pos + root_node->range);
            if (name.ok) {
                root.preview.push_back(name.text);
                add_field(root, *root_node, "campaign_name", "ustr", root_node->pos + 8 + path.size,
                          quoted(name.text));
            }
        }
        if (state.supported) {
            add_field(root, *root_node, "turn", "u32", state.turn_number_offset,
                      fmt_u32(state.turn_number));
            add_field(root, *root_node, "date", "date", state.year_offset,
                      fmt_date(double(state.year), state.season));
            add_field(root, *root_node, "data_checksum", "u32", state.data_checksum_offset,
                      fmt_u32(state.data_checksum_stored));
            if (state.checksum.present) {
                add_field(root, *root_node, "file_checksum", "u32", state.checksum.checksum_offset,
                          fmt_u32(state.checksum.stored));
            }
        }
        add_object(root);
    }

    if (!state.supported) {
        // Even without a campaign walk, section names still locate the chunk
        // roots for decode's class header (no object/field decoding).
        for (const Section& section : state.sections) {
            const std::string class_name = section_class_name(section.name);
            if (!class_name.empty() && tree.find_node(section.start) != nullptr) {
                index.section_class[section.start] = class_name;
                index.section_name[section.start] = section.name;
            }
        }
        return index;
    }

    // Faction list chunk.
    if (const Node* list_node = node_at(state.factions_block_start)) {
        KnownObject list;
        list.class_name = "FACTION_LIST";
        list.pos = list_node->pos;
        list.descriptor = "faction list, " + std::to_string(state.faction_slots) + " faction slots";
        add_field(list, *list_node, "factions", "u32", list_node->pos + 8,
                  fmt_u32(state.faction_slots));
        add_object(list);
    }

    // Factions and their records/characters/armies/units.
    for (const FactionState& faction : state.factions) {
        const Node* faction_node = node_at(faction.block_start + 4);
        if (faction_node != nullptr) {
            KnownObject object;
            object.class_name = "FACTION";
            object.pos = faction_node->pos;
            object.self_pointer = faction.self_pointer;
            object.tree_pointer = true;
            if (!faction.culture.empty()) object.preview.push_back(faction.culture);
            if (!faction.religion.empty()) object.preview.push_back(faction.religion);
            {
                std::ostringstream descriptor;
                descriptor << "faction " << faction.index << ", type " << faction.type;
                if (!faction.culture.empty()) descriptor << ", culture " << quoted(faction.culture);
                if (!faction.religion.empty()) descriptor << ", religion " << quoted(faction.religion);
                descriptor << ", " << faction.records.size() << " records, "
                           << faction.characters.size() << " characters, " << faction.armies.size()
                           << " armies";
                object.descriptor = descriptor.str();
            }
            add_field(object, *faction_node, "self", "ptr", faction_node->pos + 8,
                      fmt_ptr(faction.self_pointer));
            add_field(object, *faction_node, "culture", "culture", faction_node->pos + 16,
                      quoted(faction.culture));
            add_field(object, *faction_node, "capital", "ptr", faction.capital_pointer_offset,
                      fmt_ptr(faction.capital_pointer));
            add_field(object, *faction_node, "leader", "ptr", faction.capital_pointer_offset + 8,
                      fmt_ptr(faction.leader_pointer));
            add_field(object, *faction_node, "heir", "ptr", faction.capital_pointer_offset + 16,
                      fmt_ptr(faction.heir_pointer));
            add_field(object, *faction_node, "religion", "religion", faction.capital_pointer_offset + 28,
                      quoted(faction.religion));
            add_field(object, *faction_node, "treasury", "i32", faction.treasury_offset,
                      fmt_i32(faction.treasury));
            add_field(object, *faction_node, "status", "u32", faction.status_offset,
                      fmt_u32(uint32_t(faction.status)));
            add_field(object, *faction_node, "previous_turns_denari", "i32",
                      faction.previous_turns_denari_offset,
                      fmt_i32(faction.previous_turns_denari));
            add_object(object);
        }

        // Family-tree records: the parser does not retain each record's marker
        // offset, but death_year_offset is inside the record and records are
        // direct children of the faction chunk, so the containing child is the
        // record's marker. Fall back to the on-map character's record_start.
        for (const CharacterRecordState& record : faction.records) {
            size_t record_pos = 0;
            if (faction_node != nullptr) {
                for (int child_index : faction_node->children) {
                    const Node& child = tree.nodes[size_t(child_index)];
                    if (child.pos <= record.death_year_offset &&
                        record.death_year_offset < child.pos + child.range) {
                        record_pos = child.pos;
                        break;
                    }
                }
            }
            if (record_pos == 0 && record.character_index >= 0 &&
                size_t(record.character_index) < faction.characters.size()) {
                record_pos = faction.characters[size_t(record.character_index)].record_start;
            }
            const Node* record_node = record_pos == 0 ? nullptr : node_at(record_pos);
            if (record_node == nullptr) continue;
            KnownObject object;
            object.class_name = "CHARACTER_RECORD";
            object.pos = record_node->pos;
            object.self_pointer = record.saved_pointer;
            object.tree_pointer = true;
            if (!record.name.empty()) object.preview.push_back(record.name);
            if (!record.surname.empty()) object.preview.push_back(record.surname);
            {
                std::ostringstream descriptor;
                descriptor << "faction " << faction.index << " record " << record.index;
                if (!record.name.empty()) descriptor << " " << quoted(record.name);
                if (!record.surname.empty()) descriptor << " " << quoted(record.surname);
                descriptor << (record.on_map ? ", on map" : ", not on map") << ", age " << record.age;
                object.descriptor = descriptor.str();
            }
            add_field(object, *record_node, "self", "ptr", record_node->pos + 8,
                      fmt_ptr(record.saved_pointer));
            add_field(object, *record_node, "character", "ptr", record_node->pos + 20,
                      fmt_ptr(record.character_pointer));
            add_field(object, *record_node, "death", "date", record.death_year_offset,
                      fmt_plain_number(record.death_year));
            add_object(object);
        }

        for (const ArmyState& army : faction.armies) {
            const Node* army_node = node_at(army.block_start);
            if (army_node != nullptr) {
                KnownObject object;
                object.class_name = "ARMY";
                object.pos = army_node->pos;
                object.self_pointer = army.saved_pointer;
                object.tree_pointer = true;
                if (!army.unit_details.empty() && !army.unit_details.front().name.empty()) {
                    object.preview.push_back(army.unit_details.front().name);
                }
                {
                    std::ostringstream descriptor;
                    descriptor << "faction " << faction.index << " army " << army.index << ", "
                               << army.unit_count << " units";
                    if (army.is_navy) descriptor << ", navy";
                    if (army.is_general) descriptor << ", general";
                    object.descriptor = descriptor.str();
                }
                add_field(object, *army_node, "self", "ptr", army_node->pos + 8,
                          fmt_ptr(army.saved_pointer));
                add_field(object, *army_node, "units", "u32", army.unit_count_offset,
                          fmt_u32(army.unit_count));
                add_object(object);
            }
            // Units have no parsed self-pointer field, but the marker layout is
            // documented in world_m2.cpp (self +8, army +16, ...); read the
            // fixed head only when the marker range is large enough.
            for (size_t unit_ordinal = 0; unit_ordinal < army.unit_details.size(); ++unit_ordinal) {
                const UnitState& unit = army.unit_details[unit_ordinal];
                const Node* unit_node = node_at(unit.record_offset);
                if (unit_node == nullptr) continue;
                KnownObject object;
                object.class_name = "UNIT";
                object.pos = unit_node->pos;
                object.self_pointer = read_u64(data, unit_node->pos + 8);
                object.tree_pointer = true;
                {
                    std::ostringstream descriptor;
                    descriptor << "faction " << faction.index << " army " << army.index << " unit "
                               << unit_ordinal << " " << quoted(unit.name) << ", " << unit.count
                               << " soldiers";
                    object.descriptor = descriptor.str();
                }
                if (unit_node->range >= 64) {
                    add_field(object, *unit_node, "self", "ptr", unit_node->pos + 8,
                              fmt_ptr(object.self_pointer));
                    add_field(object, *unit_node, "army", "ptr", unit_node->pos + 16,
                              fmt_ptr(read_u64(data, unit_node->pos + 16)));
                    add_field(object, *unit_node, "rations", "u32", unit_node->pos + 32,
                              fmt_u32(read_u32(data, unit_node->pos + 32)));
                    add_field(object, *unit_node, "experience", "u32", unit_node->pos + 36,
                              fmt_u32(read_u32(data, unit_node->pos + 36)));
                    add_field(object, *unit_node, "named_general", "ptr", unit_node->pos + 40,
                              fmt_ptr(unit.named_general_pointer));
                    add_field(object, *unit_node, "starting_soldiers", "u32", unit_node->pos + 52,
                              fmt_u32(read_u32(data, unit_node->pos + 52)));
                    add_field(object, *unit_node, "num_soldiers_perm", "u32", unit_node->pos + 56,
                              fmt_u32(uint32_t(unit.count)));
                }
                add_object(object);
            }
        }

        for (const CharacterState& character : faction.characters) {
            const Node* character_node = node_at(character.block_start + 12);
            if (character_node == nullptr) continue;
            KnownObject object;
            object.class_name = "CHARACTER";
            object.pos = character_node->pos;
            object.self_pointer = character.saved_pointer;
            object.tree_pointer = false;  // m2sav prints no @pointer for CHARACTER
            {
                std::ostringstream descriptor;
                descriptor << "faction " << faction.index << " character " << character.index << " "
                           << quoted(character.name.empty() ? character.surname : character.name);
                if (!character.kind.empty()) descriptor << " (" << character.kind << ")";
                if (character.is_faction_leader) descriptor << ", faction leader";
                if (character.is_faction_heir) descriptor << ", faction heir";
                if (character.has_position) descriptor << ", position " << character.sx << ","
                                                       << character.sy;
                object.descriptor = descriptor.str();
            }
            add_field(object, *character_node, "x", "u32", character.sx_offset,
                      fmt_u32(uint32_t(character.sx)));
            add_field(object, *character_node, "y", "u32", character.sy_offset,
                      fmt_u32(uint32_t(character.sy)));
            object.link_notes.push_back("army=" + fmt_ptr(character.army_pointer));
            object.link_notes.push_back("in_settlement=" + fmt_ptr(character.garrison_pointer));
            add_object(object);
        }
    }

    // Settlements and their building chunks.
    for (const SettlementState& settlement : state.settlements) {
        const Node* settlement_node = node_at(settlement.block_start);
        if (settlement_node != nullptr) {
            KnownObject object;
            object.class_name = "SETTLEMENT";
            object.pos = settlement_node->pos;
            object.self_pointer = settlement.self_pointer;
            object.tree_pointer = true;
            if (!settlement.buildings.empty() && !settlement.buildings.front().name.empty()) {
                object.preview.push_back(settlement.buildings.front().name);
            }
            {
                std::ostringstream descriptor;
                descriptor << "settlement " << settlement.index << " " << quoted(settlement.name)
                           << " (" << settlement.label << "), owner faction "
                           << settlement.owner_faction_index << ", level " << settlement.level
                           << (settlement.castle ? ", castle" : ", town");
                object.descriptor = descriptor.str();
            }
            add_field(object, *settlement_node, "self", "ptr", settlement_node->pos + 8,
                      fmt_ptr(settlement.self_pointer));
            add_field(object, *settlement_node, "level", "u32", settlement.level_offset,
                      fmt_u32(uint32_t(settlement.level)));
            add_field(object, *settlement_node, "castle", "u8", settlement.castle_offset,
                      fmt_u8(settlement.castle ? 1 : 0));
            add_field(object, *settlement_node, "faction", "ptr", settlement.owner_pointer_offset,
                      fmt_ptr(settlement.owner_pointer));
            add_field(object, *settlement_node, "governor", "ptr", settlement.governor_pointer_offset,
                      fmt_ptr(settlement.governor_pointer));
            add_field(object, *settlement_node, "port", "ptr", settlement.port_pointer_offset,
                      fmt_ptr(settlement.port_pointer));
            // The editor's editable population is m2sav's field_9a0
            // (m_previous_turn.population); m2sav's current_population is a
            // different offset the editor does not parse.
            add_field(object, *settlement_node, "population", "u32",
                      settlement.population_offset, fmt_u32(uint32_t(settlement.population)));
            add_field(object, *settlement_node, "building_count", "u32", settlement.buildings_offset,
                      fmt_u32(settlement.buildings_count));
            object.link_notes.push_back("garrison_army=" +
                                        fmt_ptr(settlement.garrison_army_pointer));
            add_object(object);
        }
        for (const BuildingState& building : settlement.buildings) {
            const Node* building_node = node_at(building.record_offset);
            if (building_node == nullptr) continue;
            KnownObject object;
            object.class_name = "BUILDING";
            object.pos = building_node->pos;
            object.self_pointer = read_u64(data, building_node->pos + 8);
            object.tree_pointer = true;
            {
                std::ostringstream descriptor;
                descriptor << "settlement " << settlement.index << " building " << building.id
                           << " " << quoted(building.name) << ", level " << building.level;
                object.descriptor = descriptor.str();
            }
            if (building_node->range >= 17) {
                add_field(object, *building_node, "self", "ptr", building_node->pos + 8,
                          fmt_ptr(object.self_pointer));
                add_field(object, *building_node, "level", "u8", building_node->pos + 16,
                          fmt_u8(read_u32(data, building_node->pos + 16) & 0xFFu));
            }
            add_object(object);
        }
    }

    // ROAD and PORT_BUILDING chunks are not decoded by the editor parser but
    // are framed by the parsed section ranges; index their self pointers so
    // tree annotations and SETTLEMENT.port resolve like m2sav.
    for (const auto& section_entry :
         {std::pair<const char*, const char*>{"road_manager", "ROAD"},
          std::pair<const char*, const char*>{"port_manager", "PORT_BUILDING"}}) {
        const Section* section = nullptr;
        for (const Section& candidate : state.sections) {
            if (candidate.name == section_entry.first) {
                section = &candidate;
                break;
            }
        }
        if (section == nullptr) continue;
        const Node* list_node = node_at(section->start);
        if (list_node == nullptr) continue;
        if (section->end != 0 && list_node->pos + list_node->range != section->end) continue;
        for (int child_index : list_node->children) {
            const Node& child = tree.nodes[size_t(child_index)];
            KnownObject object;
            object.class_name = section_entry.second;
            object.pos = child.pos;
            object.self_pointer = read_u64(data, child.pos + 8);
            object.tree_pointer = true;
            object.descriptor = std::string(std::string(section_entry.second) == "ROAD" ? "road"
                                                                                              : "port building") +
                                " chunk (inferred from the " + section->name + " section)";
            add_field(object, child, "self", "ptr", child.pos + 8, fmt_ptr(object.self_pointer));
            add_object(object);
        }
    }

    // Section roots that are not already parsed objects get m2sav's class name
    // for the decode header (e.g. /3 -> WORLD_MAP, /9 -> SETTLEMENT_MANAGER).
    for (const Section& section : state.sections) {
        const std::string class_name = section_class_name(section.name);
        if (class_name.empty()) continue;
        if (tree.find_node(section.start) == nullptr) continue;
        if (index.objects.count(section.start) != 0) continue;
        index.section_class[section.start] = class_name;
        index.section_name[section.start] = section.name;
    }

    // Address table for pointer resolution. Parsed objects come first; the
    // raw self words of units/buildings/roads/ports are covered by objects too.
    for (const auto& entry : index.objects) {
        const KnownObject& object = entry.second;
        if (object.self_pointer != 0) index.pointer_class.emplace(object.self_pointer, object.class_name);
    }
    return index;
}

void annotate_tree(Tree& tree, const Bytes& data, const ModelIndex& index) {
    for (Node& node : tree.nodes) {
        node.annotation.clear();
        auto object_it = index.objects.find(node.pos);
        if (object_it != index.objects.end()) {
            const KnownObject& object = object_it->second;
            std::string pointer_part;
            if (object.tree_pointer && object.self_pointer != 0) {
                pointer_part = "@" + hex_short(object.self_pointer);
            }
            std::vector<std::string> previews;
            for (const std::string& text : object.preview) previews.push_back(quoted(text));
            const std::string preview_part = join_strings(previews, " ");
            if (!pointer_part.empty()) node.annotation = pointer_part;
            if (!preview_part.empty()) {
                if (!node.annotation.empty()) node.annotation += "  ";
                node.annotation += preview_part;
            }
            continue;
        }
        // m2sav prints a pointer for chunks whose first pointer field is an
        // object address (e.g. FACTION_FAMILY.faction). We do not know that
        // class's layout, but the +8 word plus the address table is enough to
        // recognise it without guessing field names.
        if (node.pos + 16 <= node.pos + node.range && node.pos + 16 <= data.size()) {
            const uint64_t pointer = read_u64(data, node.pos + 8);
            if (pointer != 0 && index.pointer_class.count(pointer) != 0) {
                node.annotation = "@" + hex_short(pointer);
            }
        }
    }
}

// ---- tree rendering -------------------------------------------------------

std::string node_line(const Tree& tree, int index, int relative_depth) {
    const Node& node = tree.nodes[size_t(index)];
    std::string line(size_t(relative_depth) * 2, ' ');
    line += node.path;
    const size_t offset_column = 15 + size_t(relative_depth) * 2;
    if (line.size() < offset_column) {
        line.append(offset_column - line.size(), ' ');
    }
    else {
        line.push_back(' ');
    }
    line += hex_off(node.pos);
    line += "  ";
    const std::string size_text = comma_num(node.range);
    if (size_text.size() < 9) line.append(9 - size_text.size(), ' ');
    line += size_text;
    line += " B";
    if (!node.children.empty()) {
        line += "  " + std::to_string(node.children.size()) + " children";
    }
    if (!node.annotation.empty()) line += "  " + node.annotation;
    return line;
}

void render_tree(std::ostream& out, const Tree& tree, int index, int relative_depth, long max_depth,
                 bool all, bool selected_root);

void render_children(std::ostream& out, const Tree& tree, int index, int relative_depth,
                     long max_depth, bool all) {
    const std::vector<int>& children = tree.nodes[size_t(index)].children;
    size_t i = 0;
    while (i < children.size()) {
        // m2sav collapses a run of six or more consecutive siblings that have
        // the same number of children: first two, "... N more with K children
        // each, MIN-MAX bytes", last one. The world's direct sections are never
        // collapsed (the full tree's root is special); --at subtrees collapse
        // normally.
        const bool collapse = !all && index != tree.root;
        if (collapse) {
            const size_t child_count = tree.nodes[size_t(children[i])].children.size();
            size_t j = i;
            while (j < children.size() &&
                   tree.nodes[size_t(children[j])].children.size() == child_count) {
                ++j;
            }
            const size_t run = j - i;
            if (run >= 6) {
                render_tree(out, tree, children[i], relative_depth + 1, max_depth, all, false);
                render_tree(out, tree, children[i + 1], relative_depth + 1, max_depth, all, false);
                uint64_t minimum = std::numeric_limits<uint64_t>::max();
                uint64_t maximum = 0;
                for (size_t k = i + 2; k + 1 < j; ++k) {
                    minimum = std::min<uint64_t>(minimum, tree.nodes[size_t(children[k])].range);
                    maximum = std::max<uint64_t>(maximum, tree.nodes[size_t(children[k])].range);
                }
                out << std::string(size_t(relative_depth + 1) * 2, ' ') << "... " << (run - 3)
                    << " more with " << child_count << " children each, " << minimum << "-" << maximum
                    << " bytes\n";
                render_tree(out, tree, children[j - 1], relative_depth + 1, max_depth, all, false);
                i = j;
                continue;
            }
        }
        render_tree(out, tree, children[i], relative_depth + 1, max_depth, all, false);
        ++i;
    }
}

void render_tree(std::ostream& out, const Tree& tree, int index, int relative_depth, long max_depth,
                 bool all, bool selected_root) {
    (void)selected_root;
    out << node_line(tree, index, relative_depth) << "\n";
    if (relative_depth >= max_depth) return;
    if (tree.nodes[size_t(index)].children.empty()) return;
    render_children(out, tree, index, relative_depth, max_depth, all);
}

int resolve_target_node(const Tree& tree, const std::string& target, size_t* offset_out = nullptr) {
    if (target.empty()) throw std::runtime_error("missing offset or /path");
    if (target[0] == '/') {
        const int index = tree.find_path(target);
        if (index < 0) throw std::runtime_error("no chunk at path " + target);
        if (offset_out) *offset_out = tree.nodes[size_t(index)].pos;
        return index;
    }
    char* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::strtoull(target.c_str(), &end, 0);
    if (end == target.c_str() || *end != '\0' || errno != 0) {
        throw std::runtime_error("not a chunk offset or /path: " + target);
    }
    if (parsed > std::numeric_limits<size_t>::max()) throw std::runtime_error("offset out of range");
    const size_t offset = size_t(parsed);
    const int index = tree.containing(offset);
    if (index < 0) throw std::runtime_error("offset " + target + " is not inside any chunk");
    if (offset_out) *offset_out = offset;
    return index;
}

// ---- output for each command ---------------------------------------------

int run_tree(const Bytes& save, const SaveHeader& header, const CampaignState& state,
             const CliOptions& options) {
    if (header.marker_style != MarkerStyle::RANGED || header.world_end == 0) {
        throw std::runtime_error(
            "tree: only M2EX ranged-marker saves are supported (this save uses legacy/unknown markers; "
            "REX tree support is not implemented)");
    }
    const std::vector<MarkerSpan> markers = scan_markers(save, header);
    if (markers.empty()) throw std::runtime_error("tree: no ranged integrity markers found in the world payload");
    Tree tree = build_tree(save, header, markers);
    for (const std::string& warning : tree.warnings) std::cerr << "warning: " << warning << "\n";
    const ModelIndex index = build_model(save, header, state, tree);
    annotate_tree(tree, save, index);

    int selected = tree.root;
    size_t at_offset = 0;
    bool have_at_offset = false;
    if (!options.at.empty()) {
        selected = resolve_target_node(tree, options.at, &at_offset);
        have_at_offset = options.at[0] != '/';
        (void)at_offset;
        (void)have_at_offset;
    }
    long max_depth = options.depth < 0 ? 1 : options.depth;
    if (max_depth < 0) throw std::runtime_error("--depth must be zero or more");
    render_tree(std::cout, tree, selected, 0, max_depth, options.all, true);
    return 0;
}

std::string format_field_line(const Field& field) {
    std::string name = field.name;
    if (name.size() < 23) {
        name.append(23 - name.size(), ' ');
    }
    else {
        name.push_back(' ');
    }
    std::string type = field.type;
    if (type.size() < 5) type.append(5 - type.size(), ' ');
    return hex8(field.offset) + "   " + name + type + " " + field.value;
}

int run_decode(const Bytes& save, const SaveHeader& header, const CampaignState& state,
               const CliOptions& options) {
    if (header.marker_style != MarkerStyle::RANGED || header.world_end == 0) {
        throw std::runtime_error(
            "decode: only M2EX ranged-marker saves are supported (REX decode is not implemented)");
    }
    if (!state.supported) {
        throw std::runtime_error("decode: the editor parser does not support this save layout" +
                                 (state.unsupported_reason.empty() ? std::string()
                                                                   : ": " + state.unsupported_reason));
    }
    const std::vector<MarkerSpan> markers = scan_markers(save, header);
    if (markers.empty()) throw std::runtime_error("decode: no ranged integrity markers found");
    Tree tree = build_tree(save, header, markers);
    const ModelIndex index = build_model(save, header, state, tree);
    const int selected = resolve_target_node(tree, options.target);
    const Node& node = tree.nodes[size_t(selected)];

    std::string class_name = "UNKNOWN";
    const auto object_it = index.objects.find(node.pos);
    const KnownObject* object = object_it == index.objects.end() ? nullptr : &object_it->second;
    if (object != nullptr) {
        class_name = object->class_name;
    }
    else {
        auto section_it = index.section_class.find(node.pos);
        if (section_it != index.section_class.end()) class_name = section_it->second;
    }

    if (!options.class_name.empty()) {
        if (class_name == "UNKNOWN") {
            throw std::runtime_error("decode: no decoded layout for " + node.path +
                                     "; --class cannot be applied");
        }
        if (lowercase(options.class_name) != lowercase(class_name)) {
            throw std::runtime_error("decode: " + node.path + " is " + class_name + ", not " +
                                     options.class_name);
        }
    }

    std::cout << class_name << " " << node.path << " 0x" << hex_short(node.pos) << " ("
              << comma_num(node.range) << " bytes)\n";
    if (object != nullptr) {
        if (!object->descriptor.empty()) std::cout << "# object: " << object->descriptor << "\n";
        for (const Field& field : object->fields) {
            std::cout << format_field_line(field) << "\n";
        }
        if (!object->link_notes.empty()) {
            std::cout << "# links:";
            for (const std::string& note : object->link_notes) std::cout << " " << note;
            std::cout << "\n";
        }
        if (object->fields.empty()) {
            std::cout << "# fields: none decoded for this class; use --hex for raw bytes\n";
        }
    }
    else {
        auto section_it = index.section_name.find(node.pos);
        if (section_it != index.section_name.end()) {
            std::cout << "# object: section " << section_it->second << " (class " << class_name
                      << ")\n";
        }
        else {
            std::cout << "# object: chunk not decoded by the editor parser\n";
        }
        std::cout << "# fields: none decoded for this class; use --hex for raw bytes\n";
    }
    return 0;
}

int run_links(const Bytes& save, const SaveHeader& header, const CampaignState& state,
              const CliOptions& options) {
    if (header.marker_style != MarkerStyle::RANGED || header.world_end == 0) {
        throw std::runtime_error(
            "links: only M2EX ranged-marker saves are supported (REX links are not implemented)");
    }
    if (!state.supported) {
        throw std::runtime_error("links: the editor parser does not support this save layout" +
                                 (state.unsupported_reason.empty() ? std::string()
                                                                   : ": " + state.unsupported_reason));
    }
    const std::vector<MarkerSpan> markers = scan_markers(save, header);
    if (markers.empty()) throw std::runtime_error("links: no ranged integrity markers found");
    Tree tree = build_tree(save, header, markers);
    const ModelIndex index = build_model(save, header, state, tree);
    if (options.family) {
        std::cerr << "note: --family consistency lines are not implemented in this low-level subset; "
                     "showing the plain links listing\n";
    }

    std::map<std::string, std::map<std::string, size_t>> fields;
    const auto add = [&](const std::string& field, uint64_t pointer) {
        fields[field][resolve_pointer(pointer, index.pointer_class)] += 1;
    };

    for (const FactionState& faction : state.factions) {
        add("FACTION.capital", faction.capital_pointer);
        add("FACTION.leader", faction.leader_pointer);
        add("FACTION.heir", faction.heir_pointer);
        if (faction.settlement_pointer_array_offset != 0) {
            for (uint32_t i = 0; i < faction.settlement_count; ++i) {
                const size_t offset = faction.settlement_pointer_array_offset + size_t(i) * 8;
                if (!has(save, offset, 8)) break;
                add("FACTION.settlements[]", read_u64(save, offset));
            }
        }
        for (const ArmyState& army : faction.armies) {
            add("ARMY.general", army.general_pointer);
            add("ARMY.garrison_residence", army.garrison_residence_pointer);
            for (const UnitState& unit : army.unit_details) {
                add("UNIT.named_general", unit.named_general_pointer);
            }
        }
        for (const CharacterState& character : faction.characters) {
            add("CHARACTER.army", character.army_pointer);
            add("CHARACTER.in_settlement", character.garrison_pointer);
        }
        for (const CharacterRecordState& record : faction.records) {
            add("CHARACTER_RECORD.character", record.character_pointer);
        }
    }
    for (const SettlementState& settlement : state.settlements) {
        add("GARRISON_RESIDENCE.army", settlement.garrison_army_pointer);
        add("SETTLEMENT.faction", settlement.owner_pointer);
        add("SETTLEMENT.governor", settlement.governor_pointer);
        add("SETTLEMENT.port", settlement.port_pointer);
    }

    std::cout << comma_num(index.pointer_class.size()) << " objects indexed by address\n";
    for (const auto& field : fields) {
        std::vector<std::pair<std::string, size_t>> targets(field.second.begin(), field.second.end());
        std::sort(targets.begin(), targets.end(), [](const auto& a, const auto& b) {
            if (a.second != b.second) return a.second > b.second;
            return a.first < b.first;
        });
        std::ostringstream row;
        row << field.first;
        if (row.str().size() < 40) row << std::string(40 - row.str().size(), ' ');
        row << " ";
        for (size_t i = 0; i < targets.size(); ++i) {
            if (i) row << ", ";
            row << targets[i].first << " " << targets[i].second;
        }
        std::cout << row.str() << "\n";
    }
    std::cerr << "links: " << fields.size()
              << " pointer fields reported; m2sav lists 44 on the same baseline and the omitted "
                 "fields are not retained by the editor parser (see work/phase2/lowlevel.md)\n";
    return 0;
}

int run_roundtrip(const Bytes& save, const SaveHeader& header, const CampaignState& state,
                  const CliOptions& options) {
    if (header.marker_style != MarkerStyle::RANGED || header.world_end == 0) {
        throw std::runtime_error(
            "roundtrip: only M2EX ranged-marker saves are supported (REX roundtrip is not implemented)");
    }
    const std::vector<MarkerSpan> markers = scan_markers(save, header);
    if (markers.empty()) throw std::runtime_error("roundtrip: no ranged integrity markers found");
    Tree tree = build_tree(save, header, markers);
    for (const std::string& warning : tree.warnings) std::cerr << "warning: " << warning << "\n";

    // Identity: the editor is a fixed-width patcher, not a serializer. Its
    // save_format no-op edit takes a copy of the wrapper and returns it
    // untouched, so byte identity here proves the wrapper path is lossless.
    const std::vector<uint8_t> noop = apply_edits(save, header, EditOptions{});
    const bool identity = noop == save;
    const bool parse_ok = state.supported;
    bool checksum_identity_ok = false;
    if (parse_ok && state.checksum.present) {
        checksum_identity_ok = compute_world_checksum(save, state.checksum) == state.checksum.stored;
    }
    std::cout << "identity      " << (identity ? "OK" : "FAIL") << ", " << comma_num(save.size())
              << " bytes " << (identity ? "identical" : "DIFFER") << " (no-op save_format edit";
    if (state.checksum.present) {
        std::cout << "; checksum " << (checksum_identity_ok ? "VERIFIED" : "MISMATCH");
    }
    else {
        std::cout << "; checksum not available";
    }
    std::cout << "; the parser is not a field serialiser)\n";

    const size_t checksum_offset =
        state.checksum.present ? state.checksum.checksum_offset
                               : (header.world_end >= 4 ? size_t(header.world_end) - 4 : size_t(header.world_end));
    int target = -1;
    if (!options.at.empty()) {
        target = resolve_target_node(tree, options.at);
        if (tree.nodes[size_t(target)].pos == header.world_start) {
            throw std::runtime_error("roundtrip: --at selects the root chunk; choose a leaf chunk");
        }
    }
    else {
        // First deepest leaf before the world checksum word; deterministic and
        // structurally deep enough that ancestors, siblings and markers after
        // the insertion all exercise the rebase.
        int best_depth = -1;
        for (size_t i = 0; i < tree.nodes.size(); ++i) {
            const Node& node = tree.nodes[i];
            if (!node.children.empty()) continue;
            if (node.pos + node.range > checksum_offset) continue;
            if (node.depth > best_depth) {
                best_depth = node.depth;
                target = int(i);
            }
        }
    }
    if (target < 0) {
        throw std::runtime_error("roundtrip: no leaf chunk ends before the world checksum word");
    }
    const Node& target_node = tree.nodes[size_t(target)];
    const size_t insert_at = target_node.pos + target_node.range;
    if (insert_at > checksum_offset) {
        throw std::runtime_error("roundtrip: insertion target ends after the world checksum word");
    }
    if (insert_at < header.world_start || insert_at > header.world_end) {
        throw std::runtime_error("roundtrip: insertion point outside the world payload");
    }

    const size_t old_world_end = header.world_end;
    const size_t new_world_end = old_world_end + 16;
    Bytes probe = save;
    probe.insert(probe.begin() + std::ptrdiff_t(insert_at), 16, 0);
    // Rebase every ranged marker that the insertion moved or lengthened. A
    // marker containing the insertion point (including the target leaf whose
    // end is the insertion point) grows by 16; markers at/after it move.
    std::set<std::pair<size_t, int32_t>> expected;
    for (const MarkerSpan& marker : markers) {
        const bool covers = marker.pos < insert_at && insert_at <= marker.pos + size_t(marker.range);
        const size_t new_pos = marker.pos + (marker.pos >= insert_at ? 16 : 0);
        const size_t new_range = size_t(marker.range) + (covers ? 16 : 0);
        expected.insert({new_pos, int32_t(new_range)});
        write_u32(probe, new_pos, uint32_t(int64_t(new_pos) - int64_t(header.marker_bias)));
        write_u32(probe, new_pos + 4, uint32_t(new_range));
    }

    // Recompute the trailing world checksum over the new covered range and
    // seed, exactly as the parser does for edits.
    WorldChecksumInfo probe_info = state.checksum;
    bool checksum_recomputed = false;
    bool checksum_probe_ok = false;
    if (probe_info.present) {
        if (insert_at <= probe_info.covered_start) probe_info.covered_start += 16;
        probe_info.checksum_offset += 16;
        update_world_checksum(probe, probe_info);
        checksum_recomputed = true;
        checksum_probe_ok = read_u32(probe, probe_info.checksum_offset) ==
                            compute_world_checksum(probe, probe_info);
    }

    SaveHeader probe_header = header;
    probe_header.world_end = uint32_t(new_world_end);
    const std::vector<MarkerSpan> rescan = scan_markers(probe, probe_header);
    std::set<std::pair<size_t, int32_t>> actual;
    for (const MarkerSpan& marker : rescan) actual.insert({marker.pos, marker.range});
    const bool markers_ok = rescan.size() == markers.size() && actual == expected;

    // The trailer (CST1 metadata etc.) must move with the payload untouched.
    const Bytes old_tail(save.begin() + std::ptrdiff_t(old_world_end), save.end());
    const Bytes new_tail(probe.begin() + std::ptrdiff_t(new_world_end), probe.end());
    const bool tail_ok = old_tail == new_tail;
    const bool root_grew = actual.count({header.world_start, int32_t(tree.nodes[size_t(tree.root)].range + 16)}) != 0;
    const bool target_grew = actual.count({target_node.pos, int32_t(target_node.range + 16)}) != 0;

    std::cout << "insert test   grew " << target_node.path << " (0x" << hex_short(target_node.pos)
              << ") by 16 bytes: all " << comma_num(markers.size())
              << " markers consistent after rebase; ";
    if (checksum_recomputed) {
        std::cout << "checksum recomputed and " << (checksum_probe_ok ? "valid" : "INVALID");
    }
    else {
        std::cout << "checksum NOT verified (no world checksum information)";
    }
    std::cout << "; tail " << (tail_ok ? "unchanged" : "CHANGED") << "\n";

    const bool complete = parse_ok && state.checksum.present;
    const bool pass = identity && markers_ok && tail_ok && root_grew && target_grew &&
                      (!complete || (checksum_identity_ok && checksum_probe_ok));
    if (pass) {
        if (complete) {
            std::cout << "PASS\n";
        }
        else {
            std::cout << "PARTIAL PASS (structural checks only; campaign parse/checksum unavailable"
                      << (state.unsupported_reason.empty() ? std::string() : ": " + state.unsupported_reason)
                      << ")\n";
        }
        return 0;
    }
    std::cout << "FAIL\n";
    return 1;
}

}  // namespace

int run_cli(const CliOptions& options) {
    const Bytes save = read_file_bytes(options.path);
    const SaveHeader header = parse_save(save);
    const CampaignState state = read_campaign(save, header);
    if (options.mode == "tree") return run_tree(save, header, state, options);
    if (options.mode == "decode") return run_decode(save, header, state, options);
    if (options.mode == "links") return run_links(save, header, state, options);
    if (options.mode == "roundtrip") return run_roundtrip(save, header, state, options);
    throw std::runtime_error("unknown low-level mode: " + options.mode);
}

}  // namespace lowlevel
}  // namespace savedit
