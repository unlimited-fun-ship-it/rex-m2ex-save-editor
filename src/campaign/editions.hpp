#pragma once

#include "save_format.hpp"

#include <string>
#include <vector>

namespace savedit {

// A recognised known class-version table. Detection is by exact match of the
// saved version registry (names and values), never by a WORLD number alone.
// For an unknown table, nearest_id/label name the closest registered table and
// differences lists each changed class as "CLASS save!=nearest" (m2sav style).
struct EditionInfo {
    std::string id;
    std::string label;
    bool known = false;
    std::string nearest_id;
    std::string nearest_label;
    std::vector<std::string> differences;
};

// Identifies the save's exact class-version set against the tables under
// work/phase1/edition-tables.json. Unknown tables return known=false; callers
// must keep treating them as unknown/newer and never as a known edition.
EditionInfo detect_edition(const SaveHeader& header);

}  // namespace savedit
