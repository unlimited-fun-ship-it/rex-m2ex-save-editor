#pragma once

// Read-only diplomacy model for M2EX campaign saves (P2-09 one-sided stances,
// P2-10 Diplomacy view), plus a REX equivalent when the REX world walk is
// available (see read_diplomacy_rex).
//
// The save stores DIPLOMACY_MANAGER::write (src/game/faction_diplomacy.cpp):
//   card32 saved_faction_count
//   int32  marriages[saved_nf][saved_nf]
//   DIPLOMATIC_ATTITUDE attitudes[saved_nf][saved_nf]
//   FACTION_MASK forever_wars[saved_nf]        (WORLD version >= 13)
//
// DIPLOMATIC_ATTITUDE (src/game/diplomatic_attitude.cpp, version 4 in the
// 6 Nov 2026 M2EX build) is a fixed-width record with a trailing dynamic region
// bitfield and a final is_client bool. See DiplomacyAttitude for the field
// order; byte offsets are retained for future EDIT-06 work, this module only
// reads.
//
// All functions here are read-only and never throw for parse errors: the
// result carries parsed/supported and an error string.

#include "save_format.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace savedit {

struct CampaignState;
struct RexWorldState;

// DIPLOMATIC_STANCE (src/game/common_types.h). Anything other than ALLIED or
// AT_WAR is treated as neutral by the m2sav view and the one-sided check.
enum class DiplomacyStance : int32_t {
    Allied = 0,
    Suspicious = 100,
    Neutral = 200,
    Hostile = 400,
    AtWar = 600,
};

struct DiplomacyAttitude {
    int32_t previous_stance = 200;
    int32_t current_stance = 200;
    uint32_t trade_rights = 0;
    uint32_t military_access = 0;
    bool is_known = false;
    bool last_diplomacy_result = false;
    bool is_trustworthy = false;
    bool is_protectorate = false;
    float faction_standing = 0.0f;
    int32_t protectorate_amount = 0;
    uint32_t total_duration_as_ally = 0;
    uint32_t total_duration_as_enemy = 0;
    uint32_t num_turns_at_current_stance = 0;
    uint32_t num_turns_trade_rights = 0;
    uint32_t num_turns_military_access = 0;
    uint32_t num_turns_as_protectorate = 0;
    uint32_t number_of_times_treaty_broken = 0;
    uint32_t number_of_assists = 0;
    uint32_t number_of_failures = 0;
    uint32_t number_of_empty_threats = 0;
    uint32_t number_of_valid_threats = 0;
    int32_t military_escape_window = 0;
    uint32_t wins_in_battle = 0;
    int32_t tribute_denari_per_turn = 0;
    int32_t tribute_denari_num_turns = 0;
    std::vector<uint32_t> regions_owned_before_war;
    int32_t last_diplomacy_meeting = 0;
    int32_t diplomatic_success = 0;
    int32_t diplomatic_balance = 0;
    int32_t last_map_update = 0;
    int32_t num_turns_agreed_ceasefire = -1;   // M2EX only; always -1 for REX
    bool is_client = false;
    // REX/RTW stores an aggression level where M2EX stores faction_standing;
    // this is 0 in M2EX saves. See read_diplomacy_rex.
    int32_t aggression_level = 0;
    // Absolute file offsets of fields needed by a future stance edit. 0 when
    // the record was not parsed from a file (the parser fills these on read).
    size_t previous_stance_offset = 0;
    size_t current_stance_offset = 0;
    size_t num_turns_agreed_ceasefire_offset = 0;
};

struct DiplomacyMatrix {
    bool parsed = false;
    bool supported = false;
    std::string error;
    uint32_t world_version = 0;
    uint32_t attitude_version = 0;
    uint32_t saved_faction_count = 0;
    bool rex_layout = false;      // true for read_diplomacy_rex: no marriages, no ceasefire counter, aggression_level instead of faction_standing
    size_t marker_offset = 0;
    size_t marker_end = 0;
    std::vector<std::vector<int32_t>> marriages;
    std::vector<std::vector<DiplomacyAttitude>> attitudes;
    std::vector<std::vector<uint32_t>> forever_wars;
};

// One row of the view: a faction that has a FACTION block in this save, plus
// the stances its own matrix row stores. Presence/status/player and names come
// from the caller (diplomacy_factions_from_campaign fills them from a parsed
// CampaignState; saves outside the editor's supported class set can pass an
// explicit list, or skip the view and use the matrix directly).
struct DiplomacyFaction {
    int32_t type = -1;       // FACTION_TYPE (data-file order, 0..23)
    std::string name;
    bool present = false;    // has a FACTION block in the save
    int32_t status = -1;     // FACTION_STATUS: 0 ALIVE, 1 DEATH_PENDING, 2 DEAD, 3 DEAD_UNTIL_RESURRECTED, 4 DEAD_UNTIL_EMERGED
    bool player = false;
};

struct DiplomacyFactionRef {
    int32_t type = -1;
    std::string name;
};

struct DiplomacyCeasefire {
    int32_t type = -1;
    std::string name;
    int32_t turns = 0;
    bool inactive = false;
};

struct DiplomacyRow {
    int32_t type = -1;
    std::string name;
    std::string status;      // "alive", "alive, player", "inactive"
    bool active = false;
    bool player = false;
    std::vector<DiplomacyFactionRef> allies;     // current_stance == DS_ALLIED, present factions, type order
    std::vector<DiplomacyFactionRef> at_war;     // current_stance == DS_AT_WAR, present factions, type order
    std::vector<DiplomacyCeasefire> ceasefires;  // current_stance == DS_NEUTRAL && num_turns_agreed_ceasefire >= 0
};

struct DiplomacyMismatch {
    int32_t first_type = -1;
    int32_t second_type = -1;
    std::string first_name;
    std::string second_name;
    int32_t first_stance = 200;
    int32_t second_stance = 200;
    std::string subject;     // "england / france"
    std::string text;        // "england is allied towards france, but france is neutral towards england; the game sets both. Fix: set-stance, or the Diplomacy tab"
    std::string line;        // "[stance] " + subject + ": " + text  (m2sav scan wording)
};

// Parses the M2EX diplomacy section. WORLD 13-15, DIPLOMATIC_ATTITUDE 2-4
// (v2/v3 lack the trailing is_client byte; v2 standing is rescaled exactly as
// the engine read path does). Never throws.
DiplomacyMatrix read_diplomacy(const std::vector<uint8_t>& data, const SaveHeader& header);

// REX/RTW diplomacy, for callers that already parsed the REX world (the REX
// marker layout is the legacy single-word form and the diplomacy block sits
// inside the managers walk, so the REX world state supplies managers_start/end
// and the manager counts used to validate the re-walk). REX DIPLOMATIC_ATTITUDE
// v2/v3: no marriage matrix, aggression_level in place of faction_standing, no
// num_turns_agreed_ceasefire, is_client present from v3. Never throws; refuses
// a state whose world walk did not succeed.
DiplomacyMatrix read_diplomacy_rex(const std::vector<uint8_t>& data, const SaveHeader& header,
                                   const RexWorldState& rex);

// Faction metadata for the view, from a parsed campaign state. Names come from
// `faction_names` when supplied, else from campaign.data_tables.factions, else
// the numeric type. `player` is marked for the local player type recorded in
// the save wrapper (header.local_player). A faction is active when its status
// is ALIVE or DEATH_PENDING; present faction blocks with any other status are
// inactive (m2sav's "eliminated or not spawned").
std::vector<DiplomacyFaction> diplomacy_factions_from_campaign(const CampaignState& campaign,
                                                               const SaveHeader& header,
                                                               const std::vector<std::string>& faction_names = {});

// REX equivalent: present factions and status from rex.factions, players from
// rex.players (human faction types), names from `faction_names` then
// rex.factions[].faction_key then the numeric type.
std::vector<DiplomacyFaction> diplomacy_factions_from_rex(const RexWorldState& rex,
                                                          const std::vector<std::string>& faction_names = {});

// Rows in faction type order, present factions only. Lists in type order.
std::vector<DiplomacyRow> diplomacy_rows(const DiplomacyMatrix& matrix,
                                         const std::vector<DiplomacyFaction>& factions);

// One-sided stance check matching m2sav's [stance] warning: compare the two
// directions of the stored stance, normalising allied/war/other; only pairs
// where both present factions are active. Pairs are emitted in first-type order.
std::vector<DiplomacyMismatch> diplomacy_stance_mismatches(const DiplomacyMatrix& matrix,
                                                           const std::vector<DiplomacyFaction>& factions);

// m2sav's three-way display label: allied (0), war (600), neutral otherwise.
// `stance_name` keeps the raw enum name for reports.
const char* diplomacy_stance_label(int32_t stance);
const char* diplomacy_stance_name(int32_t stance);

// Renderers matching m2sav's `diplomacy [--tsv]` view. `--tsv` is
// faction/status/allied/at_war/ceasefire; text repeats the same lists with
// "-" for empty allied/at war and a ceasefire line only when non-empty.
std::string diplomacy_tsv(const std::vector<DiplomacyRow>& rows);
std::string diplomacy_text(const std::vector<DiplomacyRow>& rows);

// JSON report for CLI/API/tests. Includes the view, mismatches, a compact
// matrix (both stance directions + ceasefire + offsets) and summary counts.
std::string diplomacy_json(const DiplomacyMatrix& matrix,
                           const std::vector<DiplomacyFaction>& factions,
                           const std::vector<DiplomacyRow>& rows,
                           const std::vector<DiplomacyMismatch>& mismatches);

}  // namespace savedit
