#include "profile_search.hpp"

#include <algorithm>
#include <cctype>
#include <numeric>

namespace aqs {

namespace {

std::string fold_ascii_lower(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string trim_ws(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> split_tokens(const std::string& s) {
    std::vector<std::string> toks;
    std::string cur;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c >= 0x80) {
            cur.push_back(static_cast<char>(c));
        } else if (!cur.empty()) {
            toks.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) toks.push_back(std::move(cur));
    return toks;
}

// Bounded Levenshtein edit distance (O(m*n) space O(n)) with early bailout if > max_dist.
int bounded_levenshtein(const std::string& a, const std::string& b, int max_dist) {
    const int m = static_cast<int>(a.size());
    const int n = static_cast<int>(b.size());
    if (std::abs(m - n) > max_dist) return max_dist + 1;
    if (m == 0) return n;
    if (n == 0) return m;

    std::vector<int> prev(static_cast<size_t>(n + 1));
    std::vector<int> curr(static_cast<size_t>(n + 1));
    for (int j = 0; j <= n; ++j) prev[static_cast<size_t>(j)] = j;

    for (int i = 1; i <= m; ++i) {
        curr[0] = i;
        int row_min = curr[0];
        for (int j = 1; j <= n; ++j) {
            int cost = (a[static_cast<size_t>(i - 1)] == b[static_cast<size_t>(j - 1)]) ? 0 : 1;
            int val = std::min({
                prev[static_cast<size_t>(j)] + 1,
                curr[static_cast<size_t>(j - 1)] + 1,
                prev[static_cast<size_t>(j - 1)] + cost
            });
            curr[static_cast<size_t>(j)] = val;
            if (val < row_min) row_min = val;
        }
        if (row_min > max_dist) return max_dist + 1;
        prev.swap(curr);
    }
    return prev[static_cast<size_t>(n)];
}

// Ordered fuzzy subsequence scorer with consecutive streak bonus & gap penalty (Raycast/fzf style).
int fuzzy_subsequence_score(const std::string& needle, const std::string& hay) {
    if (needle.empty() || needle.size() > hay.size()) return 0;
    size_t ni = 0;
    int score = 0;
    int streak = 0;
    size_t last_match = 0;
    bool started = false;

    for (size_t hi = 0; hi < hay.size() && ni < needle.size(); ++hi) {
        if (hay[hi] == needle[ni]) {
            if (started) {
                size_t gap = hi - last_match - 1;
                if (gap == 0) {
                    ++streak;
                    score += 18 * streak;
                } else {
                    streak = 0;
                    score -= static_cast<int>(std::min<size_t>(gap * 2, 16));
                }
            } else {
                started = true;
                if (hi == 0) score += 25;
                else if (std::isspace(static_cast<unsigned char>(hay[hi - 1])) ||
                         hay[hi - 1] == '-' || hay[hi - 1] == '_' || hay[hi - 1] == '.') {
                    score += 16;
                }
            }
            last_match = hi;
            ++ni;
        }
    }
    if (ni != needle.size()) return 0;
    return std::max(10, 80 + score);
}

int health_rank_key(const AccountQuotaAssessment& a) {
    // Higher is healthier
    if (a.weekly_health == BucketHealth::Exhausted || a.five_hour_health == BucketHealth::Exhausted) {
        return 0;
    }
    bool any_healthy = (a.weekly_health == BucketHealth::Healthy || a.five_hour_health == BucketHealth::Healthy);
    bool any_stale = (a.weekly_health == BucketHealth::Stale || a.five_hour_health == BucketHealth::Stale);
    int w_pct = a.weekly_view.remaining_pct;
    int f_pct = a.five_hour_view.remaining_pct;
    int min_known = 101;
    if (w_pct >= 0) min_known = std::min(min_known, w_pct);
    if (f_pct >= 0) min_known = std::min(min_known, f_pct);

    if (any_healthy && !any_stale) {
        return (min_known <= 20) ? 3 : 4; // 4 = Healthy (>20%), 3 = Approaching Limit
    }
    if (any_healthy && any_stale) return 2;
    if (any_stale) return 1;
    return 1; // Unknown sits alongside stale above Exhausted
}

int bottleneck_pct(const AccountQuotaAssessment& a) {
    int w = a.weekly_view.remaining_pct;
    int f = a.five_hour_view.remaining_pct;
    if (w >= 0 && f >= 0) return std::min(w, f);
    if (w >= 0) return w;
    if (f >= 0) return f;
    return -1;
}

} // namespace

int score_profile_match(const std::string& raw_query,
                        const std::string& label,
                        const std::string& notes,
                        const std::string& masked_email) {
    std::string q = fold_ascii_lower(trim_ws(raw_query));
    if (q.empty()) return 1000;

    std::string lbl = fold_ascii_lower(label);
    std::string nts = fold_ascii_lower(notes);
    std::string eml = fold_ascii_lower(masked_email);

    // 1. Exact label match
    if (lbl == q) return 1000;

    // 2. Prefix match on label
    if (lbl.rfind(q, 0) == 0) {
        int len_bonus = std::max(0, 80 - static_cast<int>(lbl.size() - q.size()) * 2);
        return 520 + len_bonus;
    }

    // 3. Substring match on label (with word boundary bonus)
    size_t pos = lbl.find(q);
    if (pos != std::string::npos) {
        bool word_start = (pos == 0 ||
                           std::isspace(static_cast<unsigned char>(lbl[pos - 1])) ||
                           lbl[pos - 1] == '-' || lbl[pos - 1] == '_');
        return 300 + (word_start ? 120 : 0) - static_cast<int>(std::min<size_t>(pos * 2, 40));
    }

    // 4. Substring match on masked email or notes
    if (!eml.empty() && eml.find(q) != std::string::npos) return 240;
    if (!nts.empty() && nts.find(q) != std::string::npos) return 210;

    // 5. Fuzzy ordered subsequence on label (handles "ac2" -> "Account 2")
    int fz = fuzzy_subsequence_score(q, lbl);
    if (fz > 0) return fz;

    // 6. Bounded Levenshtein typo tolerance against label/notes tokens
    int max_dist = (q.size() >= 6) ? 2 : (q.size() >= 3 ? 1 : 0);
    if (max_dist > 0) {
        auto toks = split_tokens(lbl);
        for (const auto& t : toks) {
            int d = bounded_levenshtein(q, t, max_dist);
            if (d <= max_dist) {
                return 160 - d * 45;
            }
        }
        auto ntoks = split_tokens(nts);
        for (const auto& t : ntoks) {
            int d = bounded_levenshtein(q, t, max_dist);
            if (d <= max_dist) {
                return 130 - d * 40;
            }
        }
    }

    return 0;
}

std::vector<size_t> filter_and_sort_profiles(
    const std::vector<AccountProfile>& profiles,
    SwitchMode switch_mode,
    int64_t now_epoch,
    const std::string& raw_query,
    ProfileSortMode sort_mode,
    const std::map<std::string, std::string>& masked_emails) {
    struct Entry {
        size_t idx = 0;
        int score = 0;
        int h_rank = 0;
        int b_pct = -1;
        int w_pct = -1;
        std::string label_lc;
        std::string saved_at;
    };

    std::string q_trim = trim_ws(raw_query);
    bool has_query = !q_trim.empty();

    std::vector<Entry> items;
    items.reserve(profiles.size());
    for (size_t i = 0; i < profiles.size(); ++i) {
        const auto& p = profiles[i];
        std::string eml;
        if (auto it = masked_emails.find(p.id); it != masked_emails.end()) {
            eml = it->second;
        }
        int sc = score_profile_match(q_trim, p.label, p.notes, eml);
        if (has_query && sc <= 0) continue;

        Entry e;
        e.idx = i;
        e.score = sc;
        if (sort_mode == ProfileSortMode::HealthiestFirst) {
            auto a = assess_account_quota(p, switch_mode, now_epoch);
            e.h_rank = health_rank_key(a);
            e.b_pct = bottleneck_pct(a);
            e.w_pct = a.weekly_view.remaining_pct;
        }
        e.label_lc = fold_ascii_lower(p.label);
        e.saved_at = p.saved_at;
        items.push_back(std::move(e));
    }

    std::stable_sort(items.begin(), items.end(), [&](const Entry& a, const Entry& b) {
        // When user is actively typing a search query, relevance score takes top priority
        if (has_query && a.score != b.score) {
            return a.score > b.score;
        }
        switch (sort_mode) {
            case ProfileSortMode::HealthiestFirst:
                if (a.h_rank != b.h_rank) return a.h_rank > b.h_rank;
                if (a.b_pct != b.b_pct) return a.b_pct > b.b_pct;
                if (a.w_pct != b.w_pct) return a.w_pct > b.w_pct;
                if (a.label_lc != b.label_lc) return a.label_lc < b.label_lc;
                return a.idx < b.idx;
            case ProfileSortMode::NameAZ:
                if (a.label_lc != b.label_lc) return a.label_lc < b.label_lc;
                return a.idx < b.idx;
            case ProfileSortMode::RecentlySaved:
                if (a.saved_at != b.saved_at) return a.saved_at > b.saved_at;
                return a.idx < b.idx;
            case ProfileSortMode::ManualOrder:
            default:
                return a.idx < b.idx;
        }
    });

    std::vector<size_t> out;
    out.reserve(items.size());
    for (const auto& e : items) out.push_back(e.idx);
    return out;
}

} // namespace aqs
