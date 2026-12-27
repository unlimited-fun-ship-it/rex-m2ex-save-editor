#pragma once

// Read-only faction event-log model for M2EX campaign saves (P2-10 Messages
// view and the event half of the "messages" oracle).
//
// The log is LOG_EVENT::s_save (src/game/logging.cpp), stored after the
// per-faction fog-of-war block:
//
//   INTEGRITY_MARKER
//     card32 event_count
//     for each event:
//       card32 event_id (LOG_EVENT_ENUM, src/game/logging.h)
//       id 0..13  JOURNAL_EVENT: STRATEGY_DATE { float32 year, card32 season_wire }
//                                 FACTION_TYPE faction, UNI_STRING subject, title, text
//       id 14/16/17/18  mission: TRACKED_POINTER (8 bytes), FACTION_TYPE,
//                                 MISSION_SUCCESS_LEVEL, MISSION_OUTCOME
//       id 15     DISASTER_VOLCANO: no payload
//
// The 19 ids and their creators are the LOG_EVENT_ENUM table in logging.h;
// journal payloads are JOURNAL_EVENT::save (logging.cpp) and the mission
// payloads are the four *_MISSION::save methods in faction_event.cpp.
//
// Scope: M2EX WORLD 13-15 only. The m2sav type labels for the 12 event kinds
// observed in real saves are exact; labels for ids 4 and 13 (never produced by
// the fixtures) are inferred from the engine class names. Mission character
// pointers are exposed raw; m2sav itself prints "?" for the saved missions
// examined, so this reader does not resolve them either.

#include "save_format.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

struct EventMessage {
    uint32_t index = 0;      // position in the persisted event log (m2sav TSV index)
    uint32_t event_id = 0;   // LOG_EVENT_ENUM value, 0..13
    float year = 0.0f;
    uint32_t season = 0;     // wire code: 0 summer, 1 winter, 2 spring, 3 autumn
    uint32_t faction_type = 0;
    std::string subject;
    std::string title;
    std::string text;
};

struct EventMission {
    uint32_t index = 0;
    uint32_t event_id = 0;
    uint64_t character_pointer = 0;
    uint32_t faction_type = 0;
    int32_t success = 0;
    int32_t outcome = 0;
};

struct MessageLog {
    bool parsed = false;
    bool supported = false;
    std::string error;
    uint32_t world_version = 0;
    uint32_t enum_width = 4;
    size_t marker_offset = 0;
    size_t marker_end = 0;
    uint32_t event_count = 0;
    uint32_t message_count = 0;
    uint32_t mission_count = 0;
    uint32_t disaster_count = 0;
    uint32_t other_count = 0;
    std::vector<EventMessage> messages;
    std::vector<EventMission> missions;
};


// Parses the event log. Never throws; result carries parsed/supported/error.
MessageLog read_messages(const std::vector<uint8_t>& data, const SaveHeader& header);

// m2sav-style lowercase keys, e.g. "settlement besieged", "birth",
// "denouncement mission".
std::string message_type_key(uint32_t event_id);
std::string mission_type_key(uint32_t event_id);

// Year text used in both output modes ("1080", "1080.25", "1243.5").
std::string format_message_year(float year);

// m2sav renderers. `faction_names` is indexed by FACTION_TYPE; a missing/empty
// entry falls back to the numeric type. TSV always includes the text column.
std::string messages_tsv(const MessageLog& log, const std::vector<std::string>& faction_names);
std::string messages_text(const MessageLog& log, const std::vector<std::string>& faction_names, bool with_text);
std::string missions_tsv(const MessageLog& log, const std::vector<std::string>& faction_names);
// The summary m2sav writes to stderr, e.g.
// "9 messages and 0 AI mission records in the log; messages from 1080 to 1082".
// With mission records present, m2sav appends " (--missions lists those)" to
// the plain messages command only; pass listing_missions=true when the caller
// is already printing the mission table so that suffix is omitted.
std::string messages_summary(const MessageLog& log, bool listing_missions = false);

// Structured JSON for API/tests. Includes every message and mission, the
// per-type counts, and the raw mission fields.
std::string messages_json(const MessageLog& log, const std::vector<std::string>& faction_names);

}  // namespace savedit
