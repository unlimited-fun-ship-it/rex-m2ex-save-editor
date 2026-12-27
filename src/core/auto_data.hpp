#pragma once

// Automatic discovery of the game data directories next to a save file.
//
// A save lives in "<install>/saves" (base game) or
// "<install>/saves" is not the only case: a mod save lives in
// "<install>/mods/<mod>/saves".  The data files that name campaign data live in
// "<install>/data" and (for a mod) "<install>/mods/<mod>/data", where the mod
// directory overlays the base one.  This helper returns the ordered overlay
// list (mod first, base last) so name resolution sees the same files the game
// would.

#include <string>
#include <vector>

namespace savedit {

struct DataDirDetection {
    std::vector<std::string> dirs;    // ordered overlay: first wins
    std::vector<std::string> notes;   // human-readable discovery trace/warnings
    std::string save_path;
    std::string save_root;            // <install> or <install>/mods/<mod>
};

// Inspects the save path's ancestors; never throws.  Returns empty dirs when
// nothing plausible is found (the caller then falls back to an explicit
// --data-dir or to numeric ids).
DataDirDetection detect_data_dirs_for_save(const std::string& save_path);

}  // namespace savedit
