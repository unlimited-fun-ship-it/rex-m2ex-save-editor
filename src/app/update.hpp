#pragma once

// Manual release update support (P4/update): version string, GitHub Releases
// check, SHA-256 verification and a download-and-replace helper.
//
// The editor stays standalone and offline by default. Network access only
// happens when the user runs --check-updates/--update or presses "Check for
// updates"/"Update now" in the UI. HTTPS is delegated to the system `curl`
// command (Windows 10+ and most Linux installs provide it); no TLS library is
// bundled.

#include <string>

#ifndef SAVEDIT_VERSION
#define SAVEDIT_VERSION "0.0.0-dev"
#endif

namespace savedit {

const char* editor_version();
std::string editor_version_string();

struct UpdateCheck {
    bool ok = false;
    bool available = false;
    std::string current_version;
    std::string latest_version;
    std::string tag;
    std::string release_url;
    std::string asset_name;
    std::string asset_url;
    std::string checksum_asset_url;
    std::string notes;
    std::string error;
};

struct UpdateApply {
    bool ok = false;
    bool available = false;
    bool installed = false;
    bool downloaded = false;
    bool restart_required = false;
    std::string current_version;
    std::string latest_version;
    std::string message;
    std::string path;       // installed path, or staged .new path when not installed
    std::string backup;     // previous binary path when installed by rename
    std::string error;
};

// Queries the latest GitHub release. Honors SAVEDIT_UPDATE_API_URL (used by
// tests/mirrors) and SAVEDIT_UPDATE_ASSET (platform asset override).
UpdateCheck check_for_update();

// Checks, downloads the platform asset plus SHA256SUMS, verifies the SHA-256
// and tries to replace the current executable (or target_override). On Windows
// a running executable cannot be replaced, so the verified file is left as
// <target>.new.exe and the caller is told to replace it after closing the
// editor. On other systems the replacement is a rename and the editor must be
// restarted.
UpdateApply apply_update(const std::string& target_override = "");

std::string update_check_json(const UpdateCheck& info);
std::string update_apply_json(const UpdateApply& info);

}  // namespace savedit
