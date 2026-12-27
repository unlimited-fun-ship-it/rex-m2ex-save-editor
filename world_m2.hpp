#pragma once

// M2EX (src/game tree) WORLD payload walker.
//
// This is a from-scratch transcription of the engine's own load path
// (WORLD::load in src/game/world.cpp and the save/load pair of every subsystem
// it calls). It walks the payload far enough to locate campaign fields the
// standalone editor can patch, validating every INTEGRITY_MARKER on the way.

#include "campaign.hpp"
#include "save_format.hpp"
#include "stream.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

// Walks the world payload. On success fills `state` (supported = true,
// factions/settlements/date populated) and returns true. On a format the parser
// does not cover, returns false; when the payload itself desyncs it throws
// ParseError.
bool walk_world_m2(SaveStream& stream, const SaveHeader& header, CampaignState& state);

}  // namespace savedit
