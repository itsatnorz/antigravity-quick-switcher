#include "update_checker.hpp"
#include "json_mini.hpp"

#include <algorithm>
#include <cctype>
#include <regex>


namespace aqs {

SemVer parse_semver(const std::string& raw) {
    SemVer v;
    if (raw.empty()) return v;
    size_t pos = 0;
    if (raw[0] == 'v' || raw[0] == 'V') pos = 1;

    int parts[3] = {0, 0, 0};
    int part_idx = 0;
    bool has_digit = false;

    for (; pos < raw.size(); ++pos) {
        char c = raw[pos];
        if (c >= '0' && c <= '9') {
            has_digit = true;
            if (parts[part_idx] > 100000) return SemVer{};
            parts[part_idx] = parts[part_idx] * 10 + (c - '0');
        } else if (c == '.') {
            if (!has_digit || part_idx >= 2) return SemVer{};
            ++part_idx;
            has_digit = false;
        } else if (c == '-' || c == '+') {
            break; // Ignore prerelease/build suffix after X.Y.Z
        } else {
            return SemVer{};
        }
    }
    if (!has_digit || part_idx != 2) return SemVer{};
    v.major = parts[0];
    v.minor = parts[1];
    v.patch = parts[2];
    v.valid = true;
    return v;
}

int compare_semver(const SemVer& a, const SemVer& b) {
    if (a.major != b.major) return (a.major < b.major) ? -1 : 1;
    if (a.minor != b.minor) return (a.minor < b.minor) ? -1 : 1;
    if (a.patch != b.patch) return (a.patch < b.patch) ? -1 : 1;
    return 0;
}

bool is_trusted_release_url(const std::string& url) {
    static const std::string kPrefix = "https://github.com/";
    if (url.size() <= kPrefix.size()) return false;
    if (url.compare(0, kPrefix.size(), kPrefix) != 0) return false;
    for (unsigned char c : url) {
        if (c < 0x21 || c == '"' || c == '\'' || c == '<' || c == '>' || c == '\\') {
            return false;
        }
    }
    return true;
}

UpdateCheckResult parse_github_release_json(const std::string& json_body,
                                            const std::string& current_version) {
    UpdateCheckResult res;
    res.current_version = current_version;

    SemVer cur = parse_semver(current_version);
    if (!cur.valid) {
        res.error_code = "invalid_current_version";
        return res;
    }

    try {
        JsonValue root = JsonParser::parse(json_body);
        if (!root.is_object()) {
            res.error_code = "invalid_json";
            return res;
        }
        std::string tag = root.get_string("tag_name");
        std::string html_url = root.get_string("html_url");
        std::string body = root.get_string("body");

        SemVer latest = parse_semver(tag);
        if (!latest.valid) {
            res.error_code = "invalid_latest_version";
            return res;
        }
        if (!is_trusted_release_url(html_url)) {
            res.error_code = "untrusted_release_url";
            return res;
        }

        res.latest_version = tag;
        res.release_url = html_url;
        res.update_available = (compare_semver(cur, latest) < 0);

        // Extract optional 64-hex SHA-256 digest from release notes if published
        static const std::regex kShaRe(R"(\b[a-fA-F0-9]{64}\b)");
        std::smatch m;
        if (std::regex_search(body, m, kShaRe)) {
            res.sha256_hint = m.str(0);
        }

        if (body.size() > 360) {
            res.changelog_notes = body.substr(0, 360) + "...";
        } else {
            res.changelog_notes = body;
        }
        res.ok = true;
        return res;
    } catch (...) {
        res.error_code = "parse_failed";
        return res;
    }
}

UpdateCheckResult check_github_release_readonly(const std::string& repo_owner_slash_name,
                                                const std::string& current_version) {
    UpdateCheckResult res;
    res.current_version = current_version;
    if (repo_owner_slash_name.empty() || repo_owner_slash_name.find('/') == std::string::npos) {
        res.error_code = "invalid_repo";
        return res;
    }
    res.error_code = "offline_build_no_http";
    return res;
}

} // namespace aqs
