#pragma once

// REX save edit adapter: WEB_API-v2 edit JSON -> patched REX save bytes.
//
// This builds on the read-only walker (`world_rex.hpp`): the walker records the
// absolute file offset of every editable value and every validated integrity
// marker, so this file only has to decide HOW each edit maps onto bytes.
//
// Two classes of edits:
//
//  * Fixed-width value patches (turn/year/season, faction treasury/status,
//    character age and strategy-map position, trait points, unit counts,
//    settlement population/level, building level).  These never move bytes and
//    therefore never invalidate an integrity marker - REX has no world checksum
//    (unlike M2), so a value patch is complete in itself.
//
//  * Structural edits (turns_per_year sequence, trait/ancillary add-remove,
//    settlement ownership transfer between factions' settlement pointer lists,
//    BUILDING add/remove, UNIT add/remove).  These splice bytes and then rebase
//    every absolute marker value after the insertion point, followed by a full
//    re-walk of the patched save.  Added/removed BUILDING and UNIT objects are
//    also added to / removed from the matching campaign-trailer verification
//    tables so those tables stay in step with the world payload.  Refusals are
//    precise: building edits require the settlement's construction/recruitment
//    queues to be provably empty (their item layouts are not transcribed), the
//    core building is never removable, unit removal refuses the army's last
//    unit, a named general's unit, a character bodyguard and unaddressed units.
//
// Edit addressing (documented for the UI):
//   settements[].buildings[]: `name` matches the saved building name and, when
//     absent, appends a new BUILDING record (level required); `id` addresses the
//     building slot index reported in buildings[].  `remove:true` removes.
//   armies[].units[]: `id` = slot index reported in unit_details[].id patches the
//     existing unit's count; `name` + `count` patches the first unit with that
//     name or appends one when absent; `add:true` forces an append (an army may
//     hold several units of the same type); `remove:true` removes.  Appending to
//     a navy writes the UNIT_SHIP damage word the engine loader expects.
//
// Container support: both native-pointer REX containers are editable.
//   V2 (magic 0xEEEE, bias 0): marker words are written as the absolute position.
//   V3 (magic 0xEEEF, metadata block, bias N): marker words are written as
//   `position - bias`, and the metadata block/container of the input is preserved
//   byte-for-byte.  Legacy 0xBBFC (32-bit truncated pointers) is refused.
//
// The adapter is deliberately a single function with no HTTP/base64 knowledge so
// editor-api can wire it with one call.  `out` is only written on success; on
// any invalid request `error` says why and `out` is untouched.

#include "save_format.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

// Parses `request_json` (either the /api/apply-json body, which may carry an
// "edits" member, or the bare edits object), applies the requested edits to
// `save`, and stores the patched save bytes in `out`.
//
// Returns true on success.  On failure returns false with a human-readable
// `error`; `out` is left untouched.  Requests this read path cannot satisfy
// safely (castle edits, building/unit add-remove, REX-to-M2 conversion) are
// refused with an explicit error instead of guessing.
bool apply_rex_edit_json(const std::vector<uint8_t>& save, const SaveHeader& header,
                         const std::string& request_json, std::vector<uint8_t>& out,
                         std::string& error);

}  // namespace savedit
