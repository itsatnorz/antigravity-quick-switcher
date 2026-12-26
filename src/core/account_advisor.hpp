#pragma once

#include "profile_engine.hpp"
#include "quota_snapshot.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace aqs {

enum class BucketHealth {
    Unknown,    // No captured percentage
    Stale,      // Reset window elapsed OR capture age exceeded freshness window
    Exhausted,  // Freshly captured 0% remaining
    Healthy     // Freshly captured > 0% remaining
};

enum class AccountHealthStatus {
    Unknown,    // Missing required quota data (never fabricated as exhausted or healthy)
    Stale,      // At least one bucket is stale/expired and none are freshly exhausted
    Exhausted,  // At least one bucket is freshly 0%
    Healthy     // Both Weekly and Five-Hour buckets are fresh and > 0%
};

enum class ExhaustionReason {
    None,
    WeeklyExhausted,
    FiveHourExhausted,
    BothExhausted
};

enum class RecommendationStatus {
    NoActionNeeded,          // Active account is healthy
    ActiveUnknown,           // Active account has unknown/incomplete quota data
    ActiveStale,             // Active account's quota data is stale/expired (refresh needed)
    ExhaustedWithCandidate,  // Active account is freshly exhausted and a healthy saved candidate exists
    ExhaustedNoCandidate     // Active account is freshly exhausted, but no healthy saved candidate exists
};

struct AccountQuotaAssessment {
    std::string profile_id;
    std::string profile_label;
    bool is_ready_to_switch = false;

    ProjectedBucketView weekly_view;
    ProjectedBucketView five_hour_view;
    BucketHealth weekly_health = BucketHealth::Unknown;
    BucketHealth five_hour_health = BucketHealth::Unknown;

    AccountHealthStatus overall_status = AccountHealthStatus::Unknown;
    ExhaustionReason exhaustion_reason = ExhaustionReason::None;

    bool is_exhausted() const { return overall_status == AccountHealthStatus::Exhausted; }
    bool is_healthy_candidate() const {
        return is_ready_to_switch && overall_status == AccountHealthStatus::Healthy;
    }
};

struct RecommendationResult {
    RecommendationStatus status = RecommendationStatus::ActiveUnknown;
    ExhaustionReason exhaustion_reason = ExhaustionReason::None;

    std::string active_profile_id;
    std::string active_profile_label;

    std::string recommended_profile_id;
    std::string recommended_profile_label;
    int recommended_weekly_pct = -1;
    int recommended_five_hour_pct = -1;

    bool has_recommendation() const {
        return status == RecommendationStatus::ExhaustedWithCandidate &&
               !recommended_profile_id.empty();
    }
};

// Classify a single projected quota bucket into Unknown / Stale / Exhausted / Healthy.
BucketHealth classify_bucket_health(const ProjectedBucketView& view);

// Assess a single saved account's quota health without modifying any state.
AccountQuotaAssessment assess_account_quota(const AccountProfile& profile,
                                            SwitchMode switch_mode,
                                            int64_t now_epoch);

// Evaluate whether to recommend switching from active_profile_id to another healthy account.
// - Never mutates profiles or triggers switching.
// - Distinguishes Exhausted (fresh 0%) from Stale and Unknown.
// - Recommends another account ONLY if it is ready to switch and BOTH Weekly & 5-Hour
//   quotas are available, fresh (non-stale), and > 0%.
RecommendationResult evaluate_account_recommendation(const std::vector<AccountProfile>& profiles,
                                                     SwitchMode switch_mode,
                                                     const std::string& active_profile_id,
                                                     int64_t now_epoch);


enum class PreSwitchChoice {
    Cancel,
    SwitchWithoutCheckpoint,
    CreateCheckpointThenSwitch
};

struct SwitchWorkflowCallbacks {
    // Called only when from_recommendation == true. Must return true for explicit user confirmation.
    std::function<bool(const RecommendationResult&)> confirm_recommendation;
    // Called before switching to let user choose Yes (checkpoint+switch), No (switch only), or Cancel.
    std::function<PreSwitchChoice(const std::string& target_label)> ask_preswitch;
    // Called only when ask_preswitch returns CreateCheckpointThenSwitch.
    // Must return true ONLY if the checkpoint was safely saved to disk.
    std::function<bool(const std::string& active_id,
                       const std::string& active_label,
                       std::string& out_msg)> create_checkpoint;
    // Optional stage progress callback forwarded to ProfileEngine::switch_to_profile.
    ProfileEngine::ProgressCallback on_progress;
};

struct SwitchWorkflowOutcome {
    bool switched = false;
    bool cancelled = false;
    bool checkpoint_attempted = false;
    bool checkpoint_saved = false;
    std::string active_profile_id; // Updated to target ONLY if switched == true; otherwise previous active ID
    std::string status_code;       // "switched", "cancelled", "recommendation_declined", "recommendation_invalid", "checkpoint_failed", or engine error code
    std::string status_message;
    bool is_error = false;
};

// Orchestrates the safe end-to-end Recommendation -> Confirmation -> Pre-Switch Checkpoint -> Switch flow.
// - Never switches automatically without explicit user confirmation.
// - Cancel makes zero changes.
// - No proceeds with switching without creating a checkpoint.
// - Yes saves a checkpoint first and ABORTS switching if checkpoint persistence fails.
// - Preserves previous active_profile_id on cancel, checkpoint failure, or switch failure.
SwitchWorkflowOutcome run_safe_switch_workflow(ProfileEngine& engine,
                                               const std::string& current_active_profile_id,
                                               const std::string& target_profile_id,
                                               bool from_recommendation,
                                               int64_t now_epoch,
                                               const SwitchWorkflowCallbacks& cb);

} // namespace aqs
