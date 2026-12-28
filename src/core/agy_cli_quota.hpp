#pragma once

#include "quota_snapshot.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace aqs {

inline constexpr const char* kAgyErrorCliNotFound = "cli_not_found";

struct AgyCliQuotaResult {
    bool ok = false;
    bool cli_found = false;
    std::string error_code;   // "", "cli_not_found", "cli_failed", "parse_empty"
    std::string raw_excerpt;  // Short diagnostic snippet (never contains secrets)
    std::string cli_email;    // Optional signed-in email from `agy login --status`
    QuotaSnapshot snapshot;
};

struct CliBindingCheckResult {
    bool allowed = false;
    std::string error_code;           // "", "card_email_mismatch", "owned_by_other_card"
    std::string expected_email;       // Bound email on this card (if mismatch)
    std::string conflicting_card_id;  // Other profile_id that owns live_email
};

// Pure offline parser for `agy usage --json` output (supports structured JSON and text fallback).
// Keeps Weekly and Five-Hour quotas strictly separate; missing fields remain Unknown.
AgyCliQuotaResult parse_agy_usage_output(const std::string& raw_output,
                                         int64_t captured_epoch,
                                         const std::string& captured_iso);

// Pure offline parser for `agy login --status` output (e.g. "Signed in as user@gmail.com (Google OAuth).").
// Returns normalized lowercase email, or empty string if not signed in.
std::string parse_agy_login_status_email(const std::string& raw_output);

// Masks an email for privacy-safe UI display (e.g. 'ata***a@gmail.com').
std::string mask_email_for_display(const std::string& email);

// Fast, non-blocking check whether official 'agy' CLI is installed in PATH or standard Antigravity locations.
bool is_agy_cli_available();

// Runs the official read-only Antigravity CLI (`agy login --status`) to identify the signed-in email.
std::string fetch_agy_signed_in_email(const std::string& agy_executable = "agy");

// Runs the official read-only Antigravity CLI (`agy usage --json`) with a strict timeout.
// Also fetches the signed-in email via `agy login --status` so UI can prevent cross-account mix-ups.
// Never touches OAuth tokens, cookies, passwords, or auth databases.
AgyCliQuotaResult fetch_quota_from_agy_cli(int64_t captured_epoch,
                                           const std::string& captured_iso,
                                           const std::string& agy_executable = "agy");

// Atomic local store binding each profile_id to its verified CLI email address
// so Auto-Read can NEVER overwrite one account's card with another account's quota.
class CliAccountBindingStore {
public:
    explicit CliAccountBindingStore(std::filesystem::path file_path);

    bool load();
    bool save() const;

    std::string bound_email(const std::string& profile_id) const;
    CliBindingCheckResult check_binding(const std::string& profile_id,
                                        const std::string& live_email) const;
    bool bind_email(const std::string& profile_id, const std::string& live_email);
    bool clear_binding(const std::string& profile_id);

private:
    std::filesystem::path file_path_;
    std::map<std::string, std::string> bindings_; // profile_id -> normalized email
};

} // namespace aqs
