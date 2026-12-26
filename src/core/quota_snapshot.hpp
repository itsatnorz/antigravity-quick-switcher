#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace aqs {

enum class QuotaProvenance {
    Unknown,             // No trustworthy data available
    UserCaptured,        // Explicitly pasted/entered by user from Antigravity Settings > Models & Usage
    Estimated,           // Mathematically projected countdown from a UserCaptured snapshot
    VerifiedLocalConfig  // Read-only from an explicit key in an allowlisted non-secret config JSON
};

enum class OverageState {
    Unknown,
    Disabled,
    Enabled
};

struct QuotaBucket {
    int remaining_pct = -1;                              // -1 = Unknown, 0..100 = captured %
    int64_t reset_at_epoch = 0;                          // 0 = Unknown; UTC/epoch seconds
    QuotaProvenance pct_provenance = QuotaProvenance::Unknown;
    QuotaProvenance reset_provenance = QuotaProvenance::Unknown;

    bool has_pct() const {
        return remaining_pct >= 0 && remaining_pct <= 100 &&
               pct_provenance != QuotaProvenance::Unknown;
    }
    bool has_reset() const {
        return reset_at_epoch > 0 && reset_provenance != QuotaProvenance::Unknown;
    }
    bool has_any() const { return has_pct() || has_reset(); }
};

struct QuotaSnapshot {
    std::string plan_name;
    QuotaProvenance plan_provenance = QuotaProvenance::Unknown;

    // Weekly and Five-Hour limits are ALWAYS stored and displayed separately.
    QuotaBucket weekly;
    QuotaBucket five_hour;

    OverageState ai_credit_overages = OverageState::Unknown;
    QuotaProvenance overages_provenance = QuotaProvenance::Unknown;
    std::string overages_source_file; // Non-empty only for VerifiedLocalConfig (e.g. "config.json")

    int64_t captured_at_epoch = 0;
    std::string captured_at_iso;

    bool has_any_data() const {
        return (!plan_name.empty() && plan_provenance != QuotaProvenance::Unknown) ||
               weekly.has_any() || five_hour.has_any() ||
               (ai_credit_overages != OverageState::Unknown &&
                overages_provenance != QuotaProvenance::Unknown);
    }
};

struct ProjectedBucketView {
    int remaining_pct = -1;
    QuotaProvenance pct_provenance = QuotaProvenance::Unknown;

    int64_t seconds_until_reset = -1; // -1 = Unknown, 0 = reset window passed
    QuotaProvenance reset_provenance = QuotaProvenance::Unknown;

    bool reset_elapsed = false; // True when now_epoch >= reset_at_epoch
    bool stale = false;         // True when reset elapsed OR capture age exceeds freshness window
};

struct LocalOveragesReading {
    OverageState state = OverageState::Unknown;
    QuotaProvenance provenance = QuotaProvenance::Unknown;
    std::string source_file; // Filename only (never full path with username)
};

// Serialization helpers for QuotaProvenance / OverageState
std::string provenance_to_string(QuotaProvenance p);
QuotaProvenance provenance_from_string(const std::string& s);
std::string overage_to_string(OverageState st);
OverageState overage_from_string(const std::string& s);

// Parses raw text pasted from Antigravity IDE (Settings > Models & Usage).
// - Labels all extracted values as QuotaProvenance::UserCaptured (never Verified).
// - Keeps Weekly and Five-Hour limits completely separate.
// - Never fabricates missing fields; unparsed fields stay Unknown.
QuotaSnapshot parse_models_usage_text(const std::string& raw_text,
                                      int64_t now_epoch,
                                      const std::string& now_iso);

// Projects a single bucket forward to now_epoch.
// - Countdown projections are labeled QuotaProvenance::Estimated.
// - Flags expired/stale snapshots clearly for refresh.
ProjectedBucketView project_quota_bucket(const QuotaBucket& bucket,
                                         int64_t captured_at_epoch,
                                         int64_t now_epoch,
                                         bool is_five_hour);

// Strict allowlist, read-only local config reader for AI credit overages.
// Checks ONLY:
//   1. <user_home>/.gemini/config/config.json  (explicit boolean "useAiCredits" or userSettings.useAiCredits)
//   2. <user_home>/.gemini/antigravity-cli/settings.json (explicit boolean "useG1Credits")
// Never inspects auth databases, credentials, tokens, cookies, or any file outside this allowlist.
LocalOveragesReading read_allowlisted_overages_config(const std::filesystem::path& user_home_dir);

// Human-readable duration formatters (English & Persian)
std::string format_duration_en(int64_t seconds);
std::wstring format_duration_fa(int64_t seconds);

// Current Unix epoch seconds
int64_t current_unix_epoch();

} // namespace aqs
