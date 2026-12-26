#pragma once

#include "profile_engine.hpp"
#include "account_advisor.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace aqs {

enum class ProfileSortMode {
    ManualOrder = 0,
    HealthiestFirst = 1,
    NameAZ = 2,
    RecentlySaved = 3
};

inline ProfileSortMode next_sort_mode(ProfileSortMode m) {
    switch (m) {
        case ProfileSortMode::ManualOrder:     return ProfileSortMode::HealthiestFirst;
        case ProfileSortMode::HealthiestFirst: return ProfileSortMode::NameAZ;
        case ProfileSortMode::NameAZ:          return ProfileSortMode::RecentlySaved;
        default:                               return ProfileSortMode::ManualOrder;
    }
}

// Scores a single account profile against a user search query using a hybrid
// exact/prefix/word-boundary/fuzzy-subsequence + bounded Levenshtein algorithm.
// Returns > 0 if matched (higher = better rank), or 0 if no match.
// Empty query always returns 1000 so all profiles stay visible.
int score_profile_match(const std::string& raw_query,
                        const std::string& label,
                        const std::string& notes,
                        const std::string& masked_email);

// Pure, deterministic filter + multi-key sort returning indices into `profiles`.
// - ManualOrder: keeps original index order (matched items sorted by search score when query is non-empty).
// - HealthiestFirst: Healthy > Low > Stale > Unknown > Exhausted, then bottleneck %, weekly %, label.
// - NameAZ: case-insensitive alphabetical label.
// - RecentlySaved: newest saved_at string descending.
std::vector<size_t> filter_and_sort_profiles(
    const std::vector<AccountProfile>& profiles,
    SwitchMode switch_mode,
    int64_t now_epoch,
    const std::string& raw_query,
    ProfileSortMode sort_mode,
    const std::map<std::string, std::string>& masked_emails);

} // namespace aqs
