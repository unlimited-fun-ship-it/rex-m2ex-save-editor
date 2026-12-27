#include "diplomacy.hpp"

#include "campaign.hpp"
#include "json_min.hpp"
#include "save_sections.hpp"
#include "stream.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace savedit {
namespace {

bool active_status(int32_t status) {
    // FACTION_STATUS (src/game/factiontypes.h): ALIVE, DEATH_PENDING, DEAD,
    // DEAD_UNTIL_RESURRECTED, DEAD_UNTIL_EMERGED.
    return status == 0 || status == 1;
}

std::string faction_name_or_number(const std::vector<std::string>& names, int32_t type) {
    if (type >= 0 && size_t(type) < names.size() && !names[size_t(type)].empty()) return names[size_t(type)];
    return std::to_string(type);
}

std::string json_number(float value) {
    if (!std::isfinite(value)) return "0";
    std::ostringstream out;
    out << std::setprecision(9) << value;
    return out.str();
}

void append_u32_array(std::ostringstream& out, const std::vector<uint32_t>& values) {
    out << "[";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out << ",";
        out << values[i];
    }
    out << "]";
}

void append_i32_array(std::ostringstream& out, const std::vector<int32_t>& values) {
    out << "[";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out << ",";
        out << values[i];
    }
    out << "]";
}

void append_string_array(std::ostringstream& out, const std::vector<std::string>& values) {
    out << "[";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out << ",";
        out << json_escape(values[i]);
    }
    out << "]";
}

}  // namespace

const char* diplomacy_stance_label(int32_t stance) {
    switch (stance) {
    case 0: return "allied";
    case 600: return "war";
    default: return "neutral";
    }
}

const char* diplomacy_stance_name(int32_t stance) {
    switch (stance) {
    case 0: return "allied";
    case 100: return "suspicious";
    case 200: return "neutral";
    case 400: return "hostile";
    case 600: return "at war";
    default: return "unknown";
    }
}

DiplomacyMatrix read_diplomacy(const std::vector<uint8_t>& data, const SaveHeader& header) {
    DiplomacyMatrix matrix;
    matrix.world_version = header.world_version;
    matrix.attitude_version = header.version_of("DIPLOMATIC_ATTITUDE");
    try {
        if (header.engine != EngineVariant::M2EX) {
            matrix.error = "diplomacy read model supports M2EX saves only";
            return matrix;
        }
        if (matrix.attitude_version == 0) {
            matrix.error = "save version table has no DIPLOMATIC_ATTITUDE class";
            return matrix;
        }
        if (matrix.attitude_version > 4) {
            matrix.error = "DIPLOMATIC_ATTITUDE version " + std::to_string(matrix.attitude_version) +
                           " is newer than the 2-4 layouts this reader understands";
            return matrix;
        }
        const WorldSectionMap sections = locate_world_sections(data, header);
        if (!sections.located) {
            matrix.error = sections.error;
            return matrix;
        }
        matrix.marker_offset = sections.diplomacy_marker;
        matrix.marker_end = sections.diplomacy_end;
        SaveStream stream(data, sections.diplomacy_marker, header.marker_bias);
        const Marker marker = stream.begin_marker();
        if (marker.end() != sections.diplomacy_end) throw ParseError("diplomacy marker end changed while re-reading");

        const uint32_t nf = stream.u32();
        if (nf > 512) throw ParseError("diplomacy: implausible saved faction count " + std::to_string(nf));
        matrix.saved_faction_count = nf;

        matrix.marriages.assign(nf, std::vector<int32_t>(nf, 0));
        for (uint32_t i = 0; i < nf; ++i) {
            for (uint32_t j = 0; j < nf; ++j) matrix.marriages[i][j] = stream.i32();
        }

        matrix.attitudes.assign(nf, std::vector<DiplomacyAttitude>(nf));
        for (uint32_t i = 0; i < nf; ++i) {
            for (uint32_t j = 0; j < nf; ++j) {
                DiplomacyAttitude& attitude = matrix.attitudes[i][j];
                if (matrix.attitude_version <= 1) {
                    // v1 was an incompatible raw struct dump; the engine skips
                    // 132 bytes and keeps constructor defaults.
                    stream.skip(132);
                }
                else {
                    attitude.previous_stance_offset = stream.tell();
                    attitude.previous_stance = stream.i32();
                    attitude.current_stance_offset = stream.tell();
                    attitude.current_stance = stream.i32();
                    attitude.trade_rights = stream.u32();
                    attitude.military_access = stream.u32();
                    attitude.is_known = stream.boolean();
                    attitude.last_diplomacy_result = stream.boolean();
                    attitude.is_trustworthy = stream.boolean();
                    attitude.is_protectorate = stream.boolean();
                    attitude.faction_standing = stream.f32();
                    attitude.protectorate_amount = stream.i32();
                    attitude.total_duration_as_ally = stream.u32();
                    attitude.total_duration_as_enemy = stream.u32();
                    attitude.num_turns_at_current_stance = stream.u32();
                    attitude.num_turns_trade_rights = stream.u32();
                    attitude.num_turns_military_access = stream.u32();
                    attitude.num_turns_as_protectorate = stream.u32();
                    attitude.number_of_times_treaty_broken = stream.u32();
                    attitude.number_of_assists = stream.u32();
                    attitude.number_of_failures = stream.u32();
                    attitude.number_of_empty_threats = stream.u32();
                    attitude.number_of_valid_threats = stream.u32();
                    attitude.military_escape_window = stream.i32();
                    attitude.wins_in_battle = stream.u32();
                    attitude.tribute_denari_per_turn = stream.i32();
                    attitude.tribute_denari_num_turns = stream.i32();

                    const uint32_t region_words = stream.u32();
                    if (region_words > 256) {
                        throw ParseError("diplomacy: implausible regions_owned_before_war word count " +
                                         std::to_string(region_words));
                    }
                    attitude.regions_owned_before_war.resize(region_words);
                    for (uint32_t w = 0; w < region_words; ++w) attitude.regions_owned_before_war[w] = stream.u32();

                    attitude.last_diplomacy_meeting = stream.i32();
                    attitude.diplomatic_success = stream.i32();
                    attitude.diplomatic_balance = stream.i32();
                    attitude.last_map_update = stream.i32();
                    attitude.num_turns_agreed_ceasefire_offset = stream.tell();
                    attitude.num_turns_agreed_ceasefire = stream.i32();
                }
                if (matrix.attitude_version >= 4) attitude.is_client = stream.boolean();
                if (matrix.attitude_version < 3) {
                    // Version 2 stored the standing on the old core-attitude
                    // scale; the engine rescaled it on read.
                    if (attitude.faction_standing >= 200.0f) {
                        attitude.faction_standing = -(attitude.faction_standing - 200.0f) / 800.0f;
                    }
                    else {
                        attitude.faction_standing = -(attitude.faction_standing - 200.0f) / 400.0f;
                    }
                }
            }
        }

        matrix.forever_wars.assign(nf, {});
        // DIPLOMACY_MANAGER::read reads FACTION_MASK entries only when WORLD
        // version >= 13; the locator already restricts to 13-15.
        for (uint32_t i = 0; i < nf; ++i) {
            const uint32_t words = stream.u32();
            if (words > 256) throw ParseError("diplomacy: implausible forever-war mask word count " + std::to_string(words));
            matrix.forever_wars[i].resize(words);
            for (uint32_t w = 0; w < words; ++w) matrix.forever_wars[i][w] = stream.u32();
        }
        stream.end_marker(marker);
        matrix.supported = true;
        matrix.parsed = true;
    }
    catch (const std::exception& error) {
        matrix.error = std::string("diplomacy: ") + error.what();
    }
    return matrix;
}

std::vector<DiplomacyFaction> diplomacy_factions_from_campaign(const CampaignState& campaign,
                                                               const SaveHeader& header,
                                                               const std::vector<std::string>& faction_names) {
    std::vector<std::string> names = faction_names;
    if (names.empty()) names = campaign.data_tables.factions;
    std::vector<DiplomacyFaction> factions;
    factions.reserve(campaign.factions.size());
    for (const FactionState& faction : campaign.factions) {
        DiplomacyFaction info;
        info.type = faction.type;
        info.present = true;
        info.status = faction.status;
        info.name = faction_name_or_number(names, faction.type);
        info.player = header.local_player.has_value() && int32_t(*header.local_player) == faction.type;
        factions.push_back(info);
    }
    std::stable_sort(factions.begin(), factions.end(),
                     [](const DiplomacyFaction& a, const DiplomacyFaction& b) { return a.type < b.type; });
    return factions;
}

std::vector<DiplomacyRow> diplomacy_rows(const DiplomacyMatrix& matrix,
                                         const std::vector<DiplomacyFaction>& factions) {
    std::vector<DiplomacyRow> rows;
    if (!matrix.parsed) return rows;
    const uint32_t nf = matrix.saved_faction_count;
    std::vector<DiplomacyFaction> present;
    for (const DiplomacyFaction& faction : factions) {
        if (faction.present && faction.type >= 0 && uint32_t(faction.type) < nf) present.push_back(faction);
    }
    std::stable_sort(present.begin(), present.end(),
                     [](const DiplomacyFaction& a, const DiplomacyFaction& b) { return a.type < b.type; });
    for (const DiplomacyFaction& self : present) {
        DiplomacyRow row;
        row.type = self.type;
        row.name = self.name.empty() ? std::to_string(self.type) : self.name;
        row.player = self.player;
        row.active = active_status(self.status);
        row.status = row.active ? "alive" : "inactive";
        if (self.player) row.status += ", player";
        const auto& attitudes = matrix.attitudes[size_t(self.type)];
        for (const DiplomacyFaction& other : present) {
            if (other.type == self.type) continue;
            const DiplomacyAttitude& attitude = attitudes[size_t(other.type)];
            if (attitude.current_stance == 0) row.allies.push_back({other.type, other.name.empty() ? std::to_string(other.type) : other.name});
            else if (attitude.current_stance == 600) row.at_war.push_back({other.type, other.name.empty() ? std::to_string(other.type) : other.name});
            if (attitude.current_stance == 200 && attitude.num_turns_agreed_ceasefire >= 0) {
                DiplomacyCeasefire ceasefire;
                ceasefire.type = other.type;
                ceasefire.name = other.name.empty() ? std::to_string(other.type) : other.name;
                ceasefire.turns = attitude.num_turns_agreed_ceasefire;
                ceasefire.inactive = !active_status(other.status);
                row.ceasefires.push_back(ceasefire);
            }
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<DiplomacyMismatch> diplomacy_stance_mismatches(const DiplomacyMatrix& matrix,
                                                           const std::vector<DiplomacyFaction>& factions) {
    std::vector<DiplomacyMismatch> mismatches;
    if (!matrix.parsed) return mismatches;
    const uint32_t nf = matrix.saved_faction_count;
    std::vector<DiplomacyFaction> active;
    for (const DiplomacyFaction& faction : factions) {
        if (faction.present && active_status(faction.status) && faction.type >= 0 && uint32_t(faction.type) < nf) {
            active.push_back(faction);
        }
    }
    std::stable_sort(active.begin(), active.end(),
                     [](const DiplomacyFaction& a, const DiplomacyFaction& b) { return a.type < b.type; });
    for (size_t a = 0; a < active.size(); ++a) {
        for (size_t b = a + 1; b < active.size(); ++b) {
            const DiplomacyFaction& first = active[a];
            const DiplomacyFaction& second = active[b];
            const int32_t first_stance = matrix.attitudes[size_t(first.type)][size_t(second.type)].current_stance;
            const int32_t second_stance = matrix.attitudes[size_t(second.type)][size_t(first.type)].current_stance;
            const int32_t first_label = first_stance == 0 ? 0 : (first_stance == 600 ? 600 : 200);
            const int32_t second_label = second_stance == 0 ? 0 : (second_stance == 600 ? 600 : 200);
            if (first_label == second_label) continue;
            DiplomacyMismatch mismatch;
            mismatch.first_type = first.type;
            mismatch.second_type = second.type;
            mismatch.first_name = first.name.empty() ? std::to_string(first.type) : first.name;
            mismatch.second_name = second.name.empty() ? std::to_string(second.type) : second.name;
            mismatch.first_stance = first_stance;
            mismatch.second_stance = second_stance;
            mismatch.subject = mismatch.first_name + " / " + mismatch.second_name;
            std::ostringstream text;
            text << mismatch.first_name << " is " << diplomacy_stance_label(first_stance) << " towards "
                 << mismatch.second_name << ", but " << mismatch.second_name << " is "
                 << diplomacy_stance_label(second_stance) << " towards " << mismatch.first_name
                 << "; the game sets both. Fix: set-stance, or the Diplomacy tab";
            mismatch.text = text.str();
            mismatch.line = "[stance] " + mismatch.subject + ": " + mismatch.text;
            mismatches.push_back(std::move(mismatch));
        }
    }
    return mismatches;
}

std::string diplomacy_tsv(const std::vector<DiplomacyRow>& rows) {
    std::ostringstream out;
    out << "faction\tstatus\tallied\tat_war\tceasefire\n";
    for (const DiplomacyRow& row : rows) {
        out << row.name << '\t' << row.status << '\t';
        for (size_t i = 0; i < row.allies.size(); ++i) {
            if (i) out << ", ";
            out << row.allies[i].name;
        }
        out << '\t';
        for (size_t i = 0; i < row.at_war.size(); ++i) {
            if (i) out << ", ";
            out << row.at_war[i].name;
        }
        out << '\t';
        for (size_t i = 0; i < row.ceasefires.size(); ++i) {
            if (i) out << ", ";
            const DiplomacyCeasefire& ceasefire = row.ceasefires[i];
            out << ceasefire.name;
            if (ceasefire.inactive) out << " (inactive)";
            out << " (" << ceasefire.turns << (ceasefire.turns == 1 ? " turn ago" : " turns ago") << ")";
        }
        out << '\n';
    }
    return out.str();
}

std::string diplomacy_text(const std::vector<DiplomacyRow>& rows) {
    std::ostringstream out;
    for (const DiplomacyRow& row : rows) {
        out << row.name << " (" << row.status << ")\n";
        out << "  allied   ";
        if (row.allies.empty()) out << "-";
        else {
            for (size_t i = 0; i < row.allies.size(); ++i) {
                if (i) out << ", ";
                out << row.allies[i].name;
            }
        }
        out << "\n  at war   ";
        if (row.at_war.empty()) out << "-";
        else {
            for (size_t i = 0; i < row.at_war.size(); ++i) {
                if (i) out << ", ";
                out << row.at_war[i].name;
            }
        }
        if (!row.ceasefires.empty()) {
            out << "\n  ceasefire agreed with  ";
            for (size_t i = 0; i < row.ceasefires.size(); ++i) {
                if (i) out << ", ";
                const DiplomacyCeasefire& ceasefire = row.ceasefires[i];
                out << ceasefire.name;
                if (ceasefire.inactive) out << " (inactive)";
                out << " (" << ceasefire.turns << (ceasefire.turns == 1 ? " turn ago" : " turns ago") << ")";
            }
        }
        out << '\n';
    }
    return out.str();
}

std::string diplomacy_json(const DiplomacyMatrix& matrix,
                           const std::vector<DiplomacyFaction>& factions,
                           const std::vector<DiplomacyRow>& rows,
                           const std::vector<DiplomacyMismatch>& mismatches) {
    std::ostringstream out;
    out << "{\"mode\":\"diplomacy\""
        << ",\"supported\":" << (matrix.supported ? "true" : "false")
        << ",\"parsed\":" << (matrix.parsed ? "true" : "false")
        << ",\"error\":" << json_escape(matrix.error)
        << ",\"world_version\":" << matrix.world_version
        << ",\"attitude_version\":" << matrix.attitude_version
        << ",\"rex_layout\":" << (matrix.rex_layout ? "true" : "false")
        << ",\"faction_count\":" << matrix.saved_faction_count
        << ",\"marker_offset\":" << matrix.marker_offset
        << ",\"marker_end\":" << matrix.marker_end
        << ",\"view_available\":" << (!factions.empty() ? "true" : "false");

    // Summary counts over the raw matrix (all saved slots).
    uint32_t allied = 0, at_war = 0, ceasefires = 0, marriages_nonzero = 0;
    for (const auto& row : matrix.marriages) {
        for (int32_t value : row) if (value != 0) ++marriages_nonzero;
    }
    for (const auto& row : matrix.attitudes) {
        for (const DiplomacyAttitude& attitude : row) {
            if (attitude.current_stance == 0) ++allied;
            else if (attitude.current_stance == 600) ++at_war;
            if (attitude.num_turns_agreed_ceasefire >= 0) ++ceasefires;
        }
    }
    out << ",\"matrix_summary\":{\"directed_allied\":" << allied
        << ",\"directed_at_war\":" << at_war
        << ",\"ceasefire_entries\":" << ceasefires
        << ",\"marriage_values_nonzero\":" << marriages_nonzero << "}";

    out << ",\"rows\":[";
    for (size_t i = 0; i < rows.size(); ++i) {
        const DiplomacyRow& row = rows[i];
        if (i) out << ",";
        out << "{\"type\":" << row.type
            << ",\"name\":" << json_escape(row.name)
            << ",\"status\":" << json_escape(row.status)
            << ",\"active\":" << (row.active ? "true" : "false")
            << ",\"player\":" << (row.player ? "true" : "false");
        std::vector<std::string> allies, at_war_names;
        for (const DiplomacyFactionRef& ally : row.allies) allies.push_back(ally.name);
        for (const DiplomacyFactionRef& enemy : row.at_war) at_war_names.push_back(enemy.name);
        out << ",\"allies\":";
        append_string_array(out, allies);
        out << ",\"at_war\":";
        append_string_array(out, at_war_names);
        out << ",\"ceasefires\":[";
        for (size_t c = 0; c < row.ceasefires.size(); ++c) {
            const DiplomacyCeasefire& ceasefire = row.ceasefires[c];
            if (c) out << ",";
            out << "{\"type\":" << ceasefire.type
                << ",\"name\":" << json_escape(ceasefire.name)
                << ",\"turns\":" << ceasefire.turns
                << ",\"inactive\":" << (ceasefire.inactive ? "true" : "false") << "}";
        }
        out << "]}";
    }
    out << "]";

    out << ",\"mismatches\":[";
    for (size_t i = 0; i < mismatches.size(); ++i) {
        const DiplomacyMismatch& mismatch = mismatches[i];
        if (i) out << ",";
        out << "{\"first\":" << json_escape(mismatch.first_name)
            << ",\"second\":" << json_escape(mismatch.second_name)
            << ",\"first_type\":" << mismatch.first_type
            << ",\"second_type\":" << mismatch.second_type
            << ",\"first_stance\":" << mismatch.first_stance
            << ",\"second_stance\":" << mismatch.second_stance
            << ",\"subject\":" << json_escape(mismatch.subject)
            << ",\"text\":" << json_escape(mismatch.text)
            << ",\"line\":" << json_escape(mismatch.line) << "}";
    }
    out << "]";

    out << ",\"matrix\":{\"attitudes\":[";
    for (size_t i = 0; i < matrix.attitudes.size(); ++i) {
        if (i) out << ",";
        out << "[";
        for (size_t j = 0; j < matrix.attitudes[i].size(); ++j) {
            const DiplomacyAttitude& attitude = matrix.attitudes[i][j];
            if (j) out << ",";
            out << "{\"previous_stance\":" << attitude.previous_stance
                << ",\"current_stance\":" << attitude.current_stance
                << ",\"current_stance_offset\":" << attitude.current_stance_offset
                << ",\"previous_stance_offset\":" << attitude.previous_stance_offset
                << ",\"num_turns_agreed_ceasefire\":" << attitude.num_turns_agreed_ceasefire
                << ",\"num_turns_agreed_ceasefire_offset\":" << attitude.num_turns_agreed_ceasefire_offset
                << ",\"is_known\":" << (attitude.is_known ? "true" : "false")
                << ",\"last_diplomacy_result\":" << (attitude.last_diplomacy_result ? "true" : "false")
                << ",\"is_trustworthy\":" << (attitude.is_trustworthy ? "true" : "false")
                << ",\"is_protectorate\":" << (attitude.is_protectorate ? "true" : "false")
                << ",\"is_client\":" << (attitude.is_client ? "true" : "false")
                << ",\"trade_rights\":" << attitude.trade_rights
                << ",\"military_access\":" << attitude.military_access
                << ",\"faction_standing\":" << json_number(attitude.faction_standing)
                << ",\"aggression_level\":" << attitude.aggression_level
                << ",\"num_turns_at_current_stance\":" << attitude.num_turns_at_current_stance
                << ",\"military_escape_window\":" << attitude.military_escape_window
                << ",\"regions_owned_before_war\":";
            append_u32_array(out, attitude.regions_owned_before_war);
            out << "}";
        }
        out << "]";
    }
    out << "],\"forever_wars\":[";
    for (size_t i = 0; i < matrix.forever_wars.size(); ++i) {
        if (i) out << ",";
        append_u32_array(out, matrix.forever_wars[i]);
    }
    out << "],\"marriages\":[";
    for (size_t i = 0; i < matrix.marriages.size(); ++i) {
        if (i) out << ",";
        append_i32_array(out, matrix.marriages[i]);
    }
    out << "]}}";
    return out.str();
}

}  // namespace savedit
