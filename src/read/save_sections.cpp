#include "save_sections.hpp"

#include "stream.hpp"

#include <cstdint>
#include <sstream>

namespace savedit {
namespace {

// MERCENARIES_MANAGER::save_mercenaries writes no integrity marker, so the
// block has to be walked to reach the factions marker. Layout from
// src/game/mercenaries.cpp (MERCENARIES_POOL::save and its description record).
void skip_mercenaries(SaveStream& stream) {
    const uint32_t pools = stream.u32();
    if (pools > 100000) throw ParseError("mercenaries: implausible pool count");
    for (uint32_t pool = 0; pool < pools; ++pool) {
        stream.resource_id();
        const uint32_t descriptions = stream.u32();
        if (descriptions > 10000) throw ParseError("mercenaries: implausible description count");
        for (uint32_t d = 0; d < descriptions; ++d) {
            stream.resource_id();   // unit id
            stream.skip(4 * 2);     // experience, cost
            stream.skip(4 * 2);     // replenish low/high
            stream.skip(4);         // max allowed
            stream.skip(4);         // available
            stream.skip(2 * 2);     // description/pool indexes
            stream.skip(4 * 2);     // start/end year
            stream.u8();            // crusading only
            const uint8_t religions = stream.u8();
            stream.skip(size_t(religions) * 4);
            const uint8_t events = stream.u8();
            for (uint8_t e = 0; e < events; ++e) stream.resource_id();
        }
        const uint32_t disbanded = stream.u32();
        if (disbanded > 10000) throw ParseError("mercenaries: implausible disbanded count");
        for (uint32_t d = 0; d < disbanded; ++d) {
            stream.resource_id();
            stream.skip(4);
        }
        const uint32_t regions = stream.u32();
        if (regions > 10000) throw ParseError("mercenaries: implausible pool region count");
        stream.skip(size_t(regions) * 4);
    }
}

void skip_marker(SaveStream& stream) {
    const Marker marker = stream.begin_marker();
    stream.skip_block(marker);
}

size_t take_marker(SaveStream& stream, size_t* end) {
    const Marker marker = stream.begin_marker();
    *end = marker.end();
    return marker.pos;
}

}  // namespace

WorldSectionMap locate_world_sections(const std::vector<uint8_t>& data, const SaveHeader& header) {
    WorldSectionMap map;
    map.world_version = header.world_version;
    if (header.engine != EngineVariant::M2EX) {
        map.error = "diplomacy/messages read model supports M2EX saves only";
        return map;
    }
    if (header.world_version < 13 || header.world_version > 15) {
        std::ostringstream out;
        out << "M2EX WORLD version " << header.world_version
            << " is outside the supported 13-15 range for the diplomacy/messages read model";
        map.error = out.str();
        return map;
    }
    if (header.marker_style != MarkerStyle::RANGED || header.world_end == 0) {
        map.error = "world payload does not use ranged M2 integrity markers";
        return map;
    }
    try {
        SaveStream stream(data, header.world_start, header.marker_bias);
        const Marker world = stream.begin_marker();
        map.world_marker = world.pos;
        map.world_end = world.end();
        if (uint64_t(world.end()) != uint64_t(header.world_end)) {
            throw ParseError("world marker end does not match the header probe");
        }

        stream.unistring();  // world_map_parameters: campaign directory
        stream.unistring();  // world_map_parameters: campaign name
        stream.u8();         // APP_MAJOR
        stream.u8();         // APP_MINOR
        skip_marker(stream); // player_data
        skip_marker(stream); // hotseat_prefs
        stream.unistring();  // file_name
        stream.u8();         // fog_of_war flag
        stream.u32();        // turn number
        skip_marker(stream); // calender

        skip_marker(stream); // world_map
        skip_marker(stream); // strategy_map
        skip_marker(stream); // event_manager
        skip_marker(stream); // resource_manager
        skip_marker(stream); // road_manager
        map.diplomacy_marker = take_marker(stream, &map.diplomacy_end);
        stream.seek(map.diplomacy_end);

        skip_marker(stream); // settlement_manager
        skip_marker(stream); // port_manager
        skip_marker(stream); // fort_manager
        skip_marker(stream); // watchtower_manager
        skip_mercenaries(stream);
        map.factions_marker = take_marker(stream, &map.factions_end);
        stream.seek(map.factions_end);

        skip_marker(stream); // per-faction fog of war
        map.event_log_marker = take_marker(stream, &map.event_log_end);
        stream.seek(map.event_log_end);
        if (stream.tell() > map.world_end) {
            throw ParseError("event-log block extends past the world payload end");
        }
        map.located = true;
    }
    catch (const std::exception& error) {
        map.error = std::string("world section locator: ") + error.what();
    }
    return map;
}

}  // namespace savedit
