#pragma once

#include <string>

namespace aqs {

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool valid = false;
};

struct UpdateCheckResult {
    bool ok = false;
    bool update_available = false;
    std::string current_version;
    std::string latest_version;
    std::string release_url;     // Verified https://github.com/... URL only
    std::string changelog_notes; // Short plain-text excerpt
    std::string sha256_hint;     // Optional 64-hex SHA-256 extracted from release notes
    std::string error_code;
};

// Parses "v1.0.0" or "1.0.0" strictly.
SemVer parse_semver(const std::string& raw);

// Returns -1 if a < b, 0 if equal, +1 if a > b.
int compare_semver(const SemVer& a, const SemVer& b);

// Allows ONLY https://github.com/ URLs (rejects http://, file://, javascript:, etc.).
bool is_trusted_release_url(const std::string& url);

// Pure offline parser for GitHub Releases API JSON payload (unit-testable without network).
UpdateCheckResult parse_github_release_json(const std::string& json_body,
                                            const std::string& current_version);

// Strictly opt-in, user-triggered, read-only HTTPS check against GitHub Releases API.
// NEVER downloads executables or runs silent auto-installers.
UpdateCheckResult check_github_release_readonly(const std::string& repo_owner_slash_name,
                                                const std::string& current_version);

} // namespace aqs
