#pragma once

#include "quota_snapshot.hpp"

#include <filesystem>
#include <map>
#include <string>

namespace aqs {

enum class AccountPlanTier {
    AutoDetect = 0,
    Free = 1,
    Pro = 2,
    SharedPro = 3,
    Ultra = 4
};

struct ResolvedAccountPlan {
    AccountPlanTier tier = AccountPlanTier::AutoDetect; // AutoDetect here means Unknown
    bool is_auto_inferred = false;
    std::string code;         // "unknown", "free", "pro", "shared_pro", "ultra"
    std::string label_en;     // Short label for CLI/JSON
    std::string features_en;  // Capabilities summary (EN)
    std::wstring badge_fa;    // Compact pill badge (FA)
    std::wstring badge_en;    // Compact pill badge (EN)
    std::wstring title_fa;    // Full plan title (FA)
    std::wstring title_en;    // Full plan title (EN)
    std::wstring features_fa; // Capabilities summary (FA)
    std::wstring features_en_w;
};

std::string plan_tier_to_string(AccountPlanTier tier);
AccountPlanTier plan_tier_from_string(const std::string& s);

// Resolves the effective plan tier and capabilities for an account.
// If override_tier != AutoDetect, uses the user's explicit selection.
// Otherwise inspects q.plan_name and weekly/5-hour bucket presence transparently.
ResolvedAccountPlan resolve_account_plan(AccountPlanTier override_tier,
                                         const QuotaSnapshot& q);

// Atomic local store persisting optional per-account plan tier overrides in account_plans.json.
class AccountPlanStore {
public:
    explicit AccountPlanStore(std::filesystem::path file_path);

    bool load();
    bool save() const;

    AccountPlanTier get_override(const std::string& profile_id) const;
    bool set_override(const std::string& profile_id, AccountPlanTier tier);
    bool clear_override(const std::string& profile_id);

    // Background auto-sync interval in minutes (0 = Off, 1, 3 default, 5)
    int auto_sync_interval_min() const { return auto_sync_interval_min_; }
    bool set_auto_sync_interval_min(int minutes);

private:
    std::filesystem::path file_path_;
    std::map<std::string, AccountPlanTier> plans_;
    int auto_sync_interval_min_ = 3;
};

} // namespace aqs
