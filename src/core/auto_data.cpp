// Automatic discovery of a save file's game/mod data directories.
//
// A save names campaign records by numeric index, and those indexes only make
// sense against the export_descr_* text files of the data directory the game
// loaded the campaign from.  The editor is usually pointed at a save copied out
// of an install, so the data directory can be found from the save path:
//
//   <install>/saves/<file>.sav                  -> <install>/data
//   <install>/mods/<mod>/saves/<file>.sav       -> <install>/mods/<mod>/data
//                                                  then <install>/data (overlay)
//
// Both separators are accepted (a Windows path can be inspected on a unix
// host); only directories that actually exist on this machine are returned.
// Nothing here throws.
#include "auto_data.hpp"

#include <cctype>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace savedit {
namespace {

bool equal_ci(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// Splits on both '/' and '\\' and drops empty / "." components.  ".." pops the
// previous component (lexical normalisation, no filesystem access).
std::vector<std::string> split_path(const std::string& path) {
    std::vector<std::string> parts;
    std::string current;
    const auto flush = [&]() {
        if (current.empty() || current == ".") {
            current.clear();
            return;
        }
        if (current == "..") {
            if (!parts.empty() && parts.back() != "..") {
                parts.pop_back();
            }
            else {
                parts.push_back(current);
            }
            current.clear();
            return;
        }
        parts.push_back(current);
        current.clear();
    };
    for (char c : path) {
        if (c == '/' || c == '\\') {
            flush();
        }
        else {
            current.push_back(c);
        }
    }
    flush();
    return parts;
}

// style: 0 = relative, 1 = unix-style absolute, 2 = UNC (\\server\share).
std::string join_path(const std::vector<std::string>& parts, size_t begin, size_t end, int style) {
    // A drive-letter first component ("C:") already makes the path absolute on
    // Windows; a leading slash is only added for the unix/UNC styles.
    const bool drive_root = begin < end && parts[begin].size() == 2 && parts[begin][1] == ':';
    std::string out;
    if (style == 2) out = "//";
    else if (style == 1 && !drive_root) out.push_back('/');
    for (size_t i = begin; i < end; ++i) {
        if (!out.empty() && out.back() != '/') out.push_back('/');
        out += parts[i];
    }
    return out;
}

bool is_directory(const std::string& path) {
    if (path.empty()) return false;
    std::error_code error;
    const bool result = std::filesystem::is_directory(std::filesystem::path(path), error);
    return result && !error;
}

// Notes are plain text so the API/UI can surface them in a warning list.
void note(DataDirDetection& detection, std::string text) {
    detection.notes.push_back(std::move(text));
}

}  // namespace

DataDirDetection detect_data_dirs_for_save(const std::string& save_path) {
    DataDirDetection detection;
    detection.save_path = save_path;

    const std::vector<std::string> parts = split_path(save_path);
    if (parts.empty()) {
        note(detection, "no usable save path supplied; data directories are not auto-detected");
        return detection;
    }

    // Find the closest `saves` directory component (there should be exactly one
    // in a game/mod layout, but use the last one for sub-directories like
    // saves/mp_saves/...).
    int saves_index = -1;
    for (int i = int(parts.size()) - 1; i >= 0; --i) {
        if (equal_ci(parts[size_t(i)], "saves")) {
            saves_index = i;
            break;
        }
    }
    if (saves_index < 0) {
        note(detection,
             "save path has no 'saves' directory component (" + save_path +
                 "); a game or mod install could not be derived");
        return detection;
    }
    if (saves_index == 0) {
        note(detection,
             "save path starts at the 'saves' directory (" + save_path +
                 "); the install root is not in the path");
        return detection;
    }

    int path_style = 0;
    if (save_path.size() >= 2 && (save_path[0] == '/' || save_path[0] == '\\') &&
        (save_path[1] == '/' || save_path[1] == '\\')) {
        path_style = 2;  // UNC: \\server\share\...
    }
    else if (!save_path.empty() && (save_path.front() == '/' || save_path.front() == '\\')) {
        path_style = 1;
    }

    // <install>/mods/<mod>/saves -> mod root + install root
    size_t mods_index = size_t(saves_index);
    bool is_mod = false;
    if (saves_index >= 2 && equal_ci(parts[size_t(saves_index) - 2], "mods")) {
        is_mod = true;
        mods_index = size_t(saves_index) - 2;
    }

    std::vector<std::string> candidates;
    std::string mod_data;
    std::string install_data;
    if (is_mod) {
        const std::string mod_root = join_path(parts, 0, size_t(saves_index), path_style);
        const std::string install_root = join_path(parts, 0, mods_index, path_style);
        detection.save_root = mod_root;
        mod_data = mod_root + "/data";
        install_data = install_root + "/data";
        candidates.push_back(mod_data);
        if (install_data != mod_data) candidates.push_back(install_data);
        note(detection, "save is inside a mod directory: mod root '" + mod_root + "'");
        note(detection, "mod data directory is tried before the base install data directory");
    }
    else {
        const std::string install_root = join_path(parts, 0, size_t(saves_index), path_style);
        detection.save_root = install_root;
        install_data = install_root + "/data";
        candidates.push_back(install_data);
        note(detection, "save is inside a base install: install root '" + install_root + "'");
    }

    for (const std::string& candidate : candidates) {
        if (is_directory(candidate)) {
            detection.dirs.push_back(candidate);
            note(detection, "using data directory '" + candidate + "'");
        }
        else {
            note(detection, "candidate data directory '" + candidate + "' does not exist");
        }
    }
    if (detection.dirs.empty()) {
        note(detection,
             "no data directory found next to the save; name resolution falls back to numeric ids");
    }
    return detection;
}

}  // namespace savedit
