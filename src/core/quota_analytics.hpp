#pragma once

#include "account_advisor.hpp"
#include "profile_engine.hpp"
#include "quota_snapshot.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace aqs {

enum class LimitWarningLevel {
    None,             // Both buckets fresh and above warning threshold
    Unknown,          // Missing trustworthy data (never assumed healthy)
    Stale,            // Expired or stale capture (refresh needed)
    ApproachingLimit, // Fresh remaining % is > 0 and <= threshold (e.g. 20%)
    Exhausted         // Fresh 0% remaining on weekly and/or 5-hour
};

enum class TrendDirection {
    InsufficientData, // Fewer than 2 real recorded points for this bucket
    Decreasing,       // Remaining % dropped since previous capture
    Stable,           // Unchanged remaining %
    Increasing        // Remaining % increased (e.g. after a reset)
};

struct QuotaHistoryEntry {
    std::string profile_id;
    std::string profile_label;
    int64_t captured_at_epoch = 0;
    std::string captured_at_iso;

    // Weekly and 5-hour are ALWAYS stored separately; -1 = Unknown.
    int weekly_pct = -1;
    int five_hour_pct = -1;
    QuotaProvenance weekly_provenance = QuotaProvenance::Unknown;
    QuotaProvenance five_hour_provenance = QuotaProvenance::Unknown;
    std::string plan_name;
};

struct BucketTrend {
    TrendDirection direction = TrendDirection::InsufficientData;
    int delta_pct = 0;            // latest - previous (only valid when direction != InsufficientData)
    double drop_per_hour = 0.0;   // > 0 only when Decreasing and elapsed >= 60s
    size_t sample_count = 0;
};

struct AccountAnalyticsSummary {
    std::string profile_id;
    std::string profile_label;
    std::string plan_name;
    std::string captured_at_iso;
    QuotaProvenance plan_provenance = QuotaProvenance::Unknown;
    OverageState overages = OverageState::Unknown;
    QuotaProvenance overages_provenance = QuotaProvenance::Unknown;

    AccountQuotaAssessment assessment;
    LimitWarningLevel warning_level = LimitWarningLevel::Unknown;
    bool weekly_low = false;
    bool five_hour_low = false;

    BucketTrend weekly_trend;
    BucketTrend five_hour_trend;
    size_t history_count = 0;
};

// Local atomic history store (<storage_root>/quota_history.json).
// Never fabricates entries; records ONLY real snapshots with at least one valid %.
class QuotaHistoryStore {
public:
    static constexpr size_t kMaxTotalEntries = 200;

    explicit QuotaHistoryStore(std::filesystem::path file_path);

    bool load();
    bool save() const;

    // Records a real snapshot if it contains at least one valid % (weekly or 5h).
    // Returns false if snapshot has no valid % or persistence fails (rolling back memory on failure).
    bool record_snapshot(const std::string& profile_id,
                         const std::string& profile_label,
                         const QuotaSnapshot& snap);

    const std::vector<QuotaHistoryEntry>& all_entries() const { return entries_; }
    std::vector<QuotaHistoryEntry> entries_for_profile(const std::string& profile_id) const;

private:
    std::filesystem::path file_path_;
    std::vector<QuotaHistoryEntry> entries_; // Stored chronologically (oldest -> newest)
};

// Classify approaching-limit / exhausted / stale / unknown warning level for an assessment.
LimitWarningLevel classify_limit_warning(const AccountQuotaAssessment& assessment,
                                         int low_threshold_pct = 20,
                                         bool* out_weekly_low = nullptr,
                                         bool* out_five_hour_low = nullptr);

// Compute consumption trend strictly from real recorded history entries (never fabricates).
BucketTrend compute_bucket_trend(const std::vector<QuotaHistoryEntry>& profile_entries,
                                 bool is_five_hour);

// Build a sorted side-by-side comparison of all saved accounts (healthiest first).
std::vector<AccountAnalyticsSummary> build_account_comparison(
    const std::vector<AccountProfile>& profiles,
    SwitchMode switch_mode,
    const QuotaHistoryStore& history,
    int64_t now_epoch,
    int low_threshold_pct = 20);

} // namespace aqs
