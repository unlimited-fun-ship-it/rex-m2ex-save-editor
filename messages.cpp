#include "messages.hpp"

#include "json_min.hpp"
#include "save_sections.hpp"
#include "stream.hpp"

#include <cstdint>
#include <iomanip>
#include <map>
#include <sstream>

namespace savedit {
namespace {

// Reads one enum-sized value (the save-wide enum width comes from the wrapper).
uint32_t read_enum(SaveStream& stream, uint16_t width) {
    switch (width) {
    case 1: return stream.u8();
    case 2: return stream.u16();
    case 4: return stream.u32();
    case 8: return uint32_t(stream.u64());
    default: throw ParseError("event log: unsupported enum width " + std::to_string(width));
    }
}

int32_t read_signed_enum(SaveStream& stream, uint16_t width) {
    return int32_t(read_enum(stream, width));
}

std::string name_or_number(const std::vector<std::string>& names, uint32_t type) {
    if (size_t(type) < names.size() && !names[size_t(type)].empty()) return names[size_t(type)];
    return std::to_string(type);
}


}  // namespace

std::string message_type_key(uint32_t event_id) {
    switch (event_id) {
    case 0: return "marriage";
    case 1: return "adoption";
    case 2: return "navy blockaded";
    case 3: return "uncovered hidden agent";
    case 4: return "hidden agent compromised";  // inferred; id not seen in fixtures
    case 5: return "governor appointed";
    case 6: return "settlement besieged";
    case 7: return "natural death";
    case 8: return "birth";
    case 9: return "coming of age";
    case 10: return "new faction leader";
    case 11: return "new faction heir";
    case 12: return "faction defeated";
    case 13: return "died in battle";           // inferred; id not seen in fixtures
    default: return "event " + std::to_string(event_id);
    }
}

std::string mission_type_key(uint32_t event_id) {
    switch (event_id) {
    case 14: return "assassination mission";
    case 16: return "acquisition mission";
    case 17: return "denouncement mission";
    case 18: return "marriage mission";         // inferred; id not seen in fixtures
    default: return "mission " + std::to_string(event_id);
    }
}

std::string format_message_year(float year) {
    std::ostringstream out;
    out << std::setprecision(8) << year;
    return out.str();
}

MessageLog read_messages(const std::vector<uint8_t>& data, const SaveHeader& header) {
    MessageLog log;
    log.world_version = header.world_version;
    log.enum_width = header.enum_width;
    try {
        if (header.engine != EngineVariant::M2EX) {
            log.error = "messages read model supports M2EX saves only";
            return log;
        }
        if (header.version_of("JOURNAL_EVENT") != 1 && header.version_of("JOURNAL_EVENT") != 0) {
            log.error = "JOURNAL_EVENT version " + std::to_string(header.version_of("JOURNAL_EVENT")) +
                        " is not the version-1 layout this reader understands";
            return log;
        }
        if (header.version_of("LOG_EVENT") != 1 && header.version_of("LOG_EVENT") != 0) {
            log.error = "LOG_EVENT version " + std::to_string(header.version_of("LOG_EVENT")) +
                        " is not the version-1 layout this reader understands";
            return log;
        }
        const WorldSectionMap sections = locate_world_sections(data, header);
        if (!sections.located) {
            log.error = sections.error;
            return log;
        }
        log.marker_offset = sections.event_log_marker;
        log.marker_end = sections.event_log_end;
        SaveStream stream(data, sections.event_log_marker, header.marker_bias);
        const Marker marker = stream.begin_marker();
        if (marker.end() != sections.event_log_end) throw ParseError("event-log marker end changed while re-reading");

        const uint32_t count = stream.u32();
        if (count > 2000000) throw ParseError("event log: implausible event count " + std::to_string(count));
        log.event_count = count;
        std::vector<EventMessage> messages;
        std::vector<EventMission> missions;
        messages.reserve(count / 2 + 1);
        uint32_t disasters = 0;
        uint32_t others = 0;
        for (uint32_t index = 0; index < count; ++index) {
            const size_t entry_offset = stream.tell();
            const uint32_t event_id = read_enum(stream, header.enum_width);
            if (event_id <= 13) {
                EventMessage message;
                message.index = index;
                message.event_id = event_id;
                message.year = stream.f32();
                message.season = stream.u32();
                message.faction_type = read_enum(stream, header.enum_width);
                message.subject = stream.unistring();
                message.title = stream.unistring();
                message.text = stream.unistring();
                messages.push_back(std::move(message));
            }
            else if (event_id == 14 || event_id == 16 || event_id == 17 || event_id == 18) {
                EventMission mission;
                mission.index = index;
                mission.event_id = event_id;
                mission.character_pointer = stream.u64();
                mission.faction_type = read_enum(stream, header.enum_width);
                mission.success = read_signed_enum(stream, header.enum_width);
                mission.outcome = read_signed_enum(stream, header.enum_width);
                missions.push_back(std::move(mission));
            }
            else if (event_id == 15) {
                ++disasters;
            }
            else {
                std::ostringstream out;
                out << "event log entry " << index << " at offset " << entry_offset
                    << " has unknown event id " << event_id;
                throw ParseError(out.str());
            }
        }
        stream.end_marker(marker);
        log.messages = std::move(messages);
        log.missions = std::move(missions);
        log.message_count = uint32_t(log.messages.size());
        log.mission_count = uint32_t(log.missions.size());
        log.disaster_count = disasters;
        log.other_count = others;
        log.supported = true;
        log.parsed = true;
    }
    catch (const std::exception& error) {
        log.error = std::string("messages: ") + error.what();
    }
    return log;
}

std::string messages_tsv(const MessageLog& log, const std::vector<std::string>& faction_names) {
    std::ostringstream out;
    out << "index\tdate\tseason\ttype\tfaction\tsubject\ttitle\ttext\n";
    for (const EventMessage& message : log.messages) {
        out << message.index << '\t'
            << format_message_year(message.year) << '\t'
            << message.season << '\t'
            << message_type_key(message.event_id) << '\t'
            << name_or_number(faction_names, message.faction_type) << '\t'
            << message.subject << '\t'
            << message.title << '\t'
            << message.text << '\n';
    }
    return out.str();
}

std::string messages_text(const MessageLog& log, const std::vector<std::string>& faction_names, bool with_text) {
    std::ostringstream out;
    for (const EventMessage& message : log.messages) {
        out << std::left << std::setw(9) << format_message_year(message.year)
            << std::setw(15) << name_or_number(faction_names, message.faction_type)
            << std::setw(31) << message.title
            << message.subject << '\n';
        if (with_text) out << "         " << message.text << '\n';
    }
    return out.str();
}

std::string missions_tsv(const MessageLog& log, const std::vector<std::string>& faction_names) {
    std::ostringstream out;
    out << "index\ttype\tfaction\tcharacter\tcharacter_type\tfaction_type\tsuccess\toutcome\n";
    for (const EventMission& mission : log.missions) {
        const std::string faction = name_or_number(faction_names, mission.faction_type);
        out << mission.index << '\t'
            << mission_type_key(mission.event_id) << '\t'
            << "\t"                       // character's faction: unresolved (m2sav prints empty)
            << "?\t"                      // character: unresolved (m2sav prints "?")
            << "\t"                       // character_type: unresolved
            << mission.faction_type << " (" << faction << ")\t"
            << mission.success << '\t'
            << mission.outcome << '\n';
    }
    return out.str();
}

std::string messages_summary(const MessageLog& log, bool listing_missions) {
    std::ostringstream out;
    out << log.message_count << " messages and " << log.mission_count << " AI mission records in the log";
    if (!log.messages.empty()) {
        out << "; messages from " << format_message_year(log.messages.front().year) << " to "
            << format_message_year(log.messages.back().year);
    }
    if (log.mission_count > 0 && !listing_missions) out << " (--missions lists those)";
    return out.str();
}

std::string messages_json(const MessageLog& log, const std::vector<std::string>& faction_names) {
    std::ostringstream out;
    out << "{\"mode\":\"messages\""
        << ",\"supported\":" << (log.supported ? "true" : "false")
        << ",\"parsed\":" << (log.parsed ? "true" : "false")
        << ",\"error\":" << json_escape(log.error)
        << ",\"world_version\":" << log.world_version
        << ",\"enum_width\":" << log.enum_width
        << ",\"marker_offset\":" << log.marker_offset
        << ",\"marker_end\":" << log.marker_end
        << ",\"event_count\":" << log.event_count
        << ",\"message_count\":" << log.message_count
        << ",\"mission_count\":" << log.mission_count
        << ",\"disaster_count\":" << log.disaster_count
        << ",\"other_count\":" << log.other_count
        << ",\"type_counts\":[";
    // Type counts in event-id order so output is deterministic.
    {
        bool first = true;
        for (uint32_t id = 0; id <= 18; ++id) {
            uint32_t count = 0;
            for (const EventMessage& message : log.messages) {
                if (message.event_id == id) ++count;
            }
            if (count == 0) continue;
            if (!first) out << ",";
            first = false;
            out << "{\"type\":" << json_escape(message_type_key(id)) << ",\"count\":" << count << "}";
        }
    }
    out << "],\"messages\":[";
    for (size_t i = 0; i < log.messages.size(); ++i) {
        const EventMessage& message = log.messages[i];
        if (i) out << ",";
        out << "{\"index\":" << message.index
            << ",\"event_id\":" << message.event_id
            << ",\"type\":" << json_escape(message_type_key(message.event_id))
            << ",\"year\":" << format_message_year(message.year)
            << ",\"date\":" << json_escape(format_message_year(message.year))
            << ",\"season\":" << message.season
            << ",\"faction_type\":" << message.faction_type
            << ",\"faction\":" << json_escape(name_or_number(faction_names, message.faction_type))
            << ",\"subject\":" << json_escape(message.subject)
            << ",\"title\":" << json_escape(message.title)
            << ",\"text\":" << json_escape(message.text) << "}";
    }
    out << "],\"missions\":[";
    for (size_t i = 0; i < log.missions.size(); ++i) {
        const EventMission& mission = log.missions[i];
        if (i) out << ",";
        std::ostringstream pointer;
        pointer << "0x" << std::hex << mission.character_pointer;
        out << "{\"index\":" << mission.index
            << ",\"event_id\":" << mission.event_id
            << ",\"type\":" << json_escape(mission_type_key(mission.event_id))
            << ",\"character_pointer\":" << json_escape(pointer.str())
            << ",\"faction_type\":" << mission.faction_type
            << ",\"faction\":" << json_escape(name_or_number(faction_names, mission.faction_type))
            << ",\"success\":" << mission.success
            << ",\"outcome\":" << mission.outcome << "}";
    }
    out << "]}";
    return out.str();
}

}  // namespace savedit
