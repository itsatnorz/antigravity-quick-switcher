#include "quota_analytics.hpp"
#include "json_mini.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace aqs {

namespace {

bool atomic_save_json_file(const fs::path& target, const std::string& content) {
    std::error_code ec;
    if (target.has_parent_path()) {
        fs::create_directories(target.parent_path(), ec);
        if (ec) return false;
    }
    fs::path tmp = target;
    tmp += ".tmp";
    if (fs::is_directory(tmp, ec)) {
        return false;
    }
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            std::error_code rm_ec;
            fs::remove(tmp, rm_ec);
            return false;
        }
    }
#ifdef _WIN32
    std::wstring tmp_w = tmp.wstring();
    std::wstring dst_w = target.wstring();
    if (!MoveFileExW(tmp_w.c_str(), dst_w.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        return false;
    }
    return true;
#else
    fs::rename(tmp, target, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        return false;
    }
    return true;
#endif
}

int warning_rank(LimitWarningLevel lvl) {
    // Higher rank sorts first (healthiest accounts at top)
    switch (lvl) {
        case LimitWarningLevel::None:             return 4;
        case LimitWarningLevel::ApproachingLimit: return 3;
        case LimitWarningLevel::Stale:            return 2;
        case LimitWarningLevel::Unknown:          return 1;
        case LimitWarningLevel::Exhausted:        return 0;
    }
    return 0;
}

} // namespace

QuotaHistoryStore::QuotaHistoryStore(fs::path file_path)
    : file_path_(std::move(file_path)) {}

bool QuotaHistoryStore::load() {
    entries_.clear();
    std::error_code ec;
    if (!fs::exists(file_path_, ec)) {
        return true;
    }
    std::ifstream ifs(file_path_, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string raw = oss.str();
    if (raw.empty()) return true;

    try {
        JsonValue root = JsonParser::parse(raw);
        if (!root.is_object()) return false;
        const JsonValue* arr = root.get("entries");
        if (!arr || !arr->is_array()) return true;

        for (const auto& item : arr->arr_val) {
            if (!item.is_object()) continue;
            QuotaHistoryEntry e;
            e.profile_id = item.get_string("profile_id");
            e.profile_label = item.get_string("profile_label");
            e.captured_at_epoch = static_cast<int64_t>(item.get_number("captured_at_epoch", 0.0));
            e.captured_at_iso = item.get_string("captured_at_iso");
            e.weekly_pct = static_cast<int>(item.get_number("weekly_pct", -1.0));
            e.five_hour_pct = static_cast<int>(item.get_number("five_hour_pct", -1.0));
            e.weekly_provenance = provenance_from_string(item.get_string("weekly_provenance", "unknown"));
            e.five_hour_provenance = provenance_from_string(item.get_string("five_hour_provenance", "unknown"));
            e.plan_name = item.get_string("plan_name");

            if (!e.profile_id.empty() && e.captured_at_epoch > 0 &&
                (e.weekly_pct >= 0 || e.five_hour_pct >= 0)) {
                entries_.push_back(std::move(e));
            }
        }
        std::stable_sort(entries_.begin(), entries_.end(),
                         [](const QuotaHistoryEntry& a, const QuotaHistoryEntry& b) {
                             return a.captured_at_epoch < b.captured_at_epoch;
                         });
        return true;
    } catch (...) {
        return false;
    }
}

bool QuotaHistoryStore::save() const {
    JsonValue root = JsonValue::make_object();
    root.obj_val["version"] = JsonValue::make_string("1.0");
    JsonValue arr = JsonValue::make_array();

    for (const auto& e : entries_) {
        JsonValue item = JsonValue::make_object();
        item.obj_val["profile_id"] = JsonValue::make_string(e.profile_id);
        item.obj_val["profile_label"] = JsonValue::make_string(e.profile_label);
        item.obj_val["captured_at_epoch"] = JsonValue::make_number(static_cast<double>(e.captured_at_epoch));
        item.obj_val["captured_at_iso"] = JsonValue::make_string(e.captured_at_iso);
        item.obj_val["weekly_pct"] = JsonValue::make_number(static_cast<double>(e.weekly_pct));
        item.obj_val["five_hour_pct"] = JsonValue::make_number(static_cast<double>(e.five_hour_pct));
        item.obj_val["weekly_provenance"] = JsonValue::make_string(provenance_to_string(e.weekly_provenance));
        item.obj_val["five_hour_provenance"] = JsonValue::make_string(provenance_to_string(e.five_hour_provenance));
        item.obj_val["plan_name"] = JsonValue::make_string(e.plan_name);
        arr.arr_val.push_back(std::move(item));
    }

    root.obj_val["entries"] = std::move(arr);
    return atomic_save_json_file(file_path_, root.dump(2) + "\n");
}

bool QuotaHistoryStore::record_snapshot(const std::string& profile_id,
                                        const std::string& profile_label,
                                        const QuotaSnapshot& snap) {
    // Never record empty or fabricated entries.
    if (profile_id.empty() || snap.captured_at_epoch <= 0) return false;
    if (!snap.weekly.has_pct() && !snap.five_hour.has_pct()) return false;

    QuotaHistoryEntry entry;
    entry.profile_id = profile_id;
    entry.profile_label = profile_label;
    entry.captured_at_epoch = snap.captured_at_epoch;
    entry.captured_at_iso = snap.captured_at_iso;
    entry.weekly_pct = snap.weekly.has_pct() ? snap.weekly.remaining_pct : -1;
    entry.five_hour_pct = snap.five_hour.has_pct() ? snap.five_hour.remaining_pct : -1;
    entry.weekly_provenance = snap.weekly.has_pct() ? snap.weekly.pct_provenance : QuotaProvenance::Unknown;
    entry.five_hour_provenance = snap.five_hour.has_pct() ? snap.five_hour.pct_provenance : QuotaProvenance::Unknown;
    entry.plan_name = snap.plan_name;

    // Deduplicate identical consecutive entry for the same profile at the same timestamp
    for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
        if (it->profile_id == profile_id) {
            if (it->captured_at_epoch == entry.captured_at_epoch &&
                it->weekly_pct == entry.weekly_pct &&
                it->five_hour_pct == entry.five_hour_pct) {
                return true;
            }
            break;
        }
    }

    std::vector<QuotaHistoryEntry> backup = entries_;
    entries_.push_back(std::move(entry));
    std::stable_sort(entries_.begin(), entries_.end(),
                     [](const QuotaHistoryEntry& a, const QuotaHistoryEntry& b) {
                         return a.captured_at_epoch < b.captured_at_epoch;
                     });
    if (entries_.size() > kMaxTotalEntries) {
        entries_.erase(entries_.begin(),
                       entries_.begin() + static_cast<std::ptrdiff_t>(entries_.size() - kMaxTotalEntries));
    }

    if (!save()) {
        entries_ = std::move(backup);
        return false;
    }
    return true;
}

std::vector<QuotaHistoryEntry> QuotaHistoryStore::entries_for_profile(const std::string& profile_id) const {
    std::vector<QuotaHistoryEntry> out;
    for (const auto& e : entries_) {
        if (e.profile_id == profile_id) {
            out.push_back(e);
        }
    }
    return out;
}

LimitWarningLevel classify_limit_warning(const AccountQuotaAssessment& assessment,
                                         int low_threshold_pct,
                                         bool* out_weekly_low,
                                         bool* out_five_hour_low) {
    bool w_low = (assessment.weekly_health == BucketHealth::Healthy &&
                  assessment.weekly_view.remaining_pct > 0 &&
                  assessment.weekly_view.remaining_pct <= low_threshold_pct);
    bool f_low = (assessment.five_hour_health == BucketHealth::Healthy &&
                  assessment.five_hour_view.remaining_pct > 0 &&
                  assessment.five_hour_view.remaining_pct <= low_threshold_pct);
    if (out_weekly_low) *out_weekly_low = w_low;
    if (out_five_hour_low) *out_five_hour_low = f_low;

    if (assessment.overall_status == AccountHealthStatus::Exhausted) {
        return LimitWarningLevel::Exhausted;
    }
    if (assessment.overall_status == AccountHealthStatus::Stale) {
        return LimitWarningLevel::Stale;
    }
    if (assessment.overall_status == AccountHealthStatus::Unknown) {
        return LimitWarningLevel::Unknown;
    }
    if (w_low || f_low) {
        return LimitWarningLevel::ApproachingLimit;
    }
    return LimitWarningLevel::None;
}

BucketTrend compute_bucket_trend(const std::vector<QuotaHistoryEntry>& profile_entries,
                                 bool is_five_hour) {
    BucketTrend trend;
    std::vector<std::pair<int64_t, int>> pts;
    for (const auto& e : profile_entries) {
        int pct = is_five_hour ? e.five_hour_pct : e.weekly_pct;
        QuotaProvenance prov = is_five_hour ? e.five_hour_provenance : e.weekly_provenance;
        if (pct >= 0 && pct <= 100 && prov != QuotaProvenance::Unknown) {
            pts.emplace_back(e.captured_at_epoch, pct);
        }
    }
    trend.sample_count = pts.size();
    if (pts.size() < 2) {
        trend.direction = TrendDirection::InsufficientData;
        return trend;
    }

    const auto& prev = pts[pts.size() - 2];
    const auto& curr = pts[pts.size() - 1];
    trend.delta_pct = curr.second - prev.second;

    if (trend.delta_pct < 0) {
        trend.direction = TrendDirection::Decreasing;
        int64_t dt = curr.first - prev.first;
        if (dt >= 60) {
            trend.drop_per_hour = (static_cast<double>(-trend.delta_pct) * 3600.0) / static_cast<double>(dt);
        }
    } else if (trend.delta_pct > 0) {
        trend.direction = TrendDirection::Increasing;
    } else {
        trend.direction = TrendDirection::Stable;
    }
    return trend;
}

std::vector<AccountAnalyticsSummary> build_account_comparison(
    const std::vector<AccountProfile>& profiles,
    SwitchMode switch_mode,
    const QuotaHistoryStore& history,
    int64_t now_epoch,
    int low_threshold_pct) {
    std::vector<AccountAnalyticsSummary> list;
    list.reserve(profiles.size());

    for (const auto& p : profiles) {
        AccountAnalyticsSummary s;
        s.profile_id = p.id;
        s.profile_label = p.label;
        s.plan_name = p.quota.plan_name;
        s.plan_provenance = p.quota.plan_provenance;
        s.captured_at_iso = p.quota.captured_at_iso;
        s.overages = p.quota.ai_credit_overages;
        s.overages_provenance = p.quota.overages_provenance;

        s.assessment = assess_account_quota(p, switch_mode, now_epoch);
        s.warning_level = classify_limit_warning(s.assessment, low_threshold_pct,
                                                 &s.weekly_low, &s.five_hour_low);

        auto prof_hist = history.entries_for_profile(p.id);
        s.history_count = prof_hist.size();
        s.weekly_trend = compute_bucket_trend(prof_hist, false);
        s.five_hour_trend = compute_bucket_trend(prof_hist, true);

        list.push_back(std::move(s));
    }

    std::stable_sort(list.begin(), list.end(),
                     [](const AccountAnalyticsSummary& a, const AccountAnalyticsSummary& b) {
                         int ra = warning_rank(a.warning_level);
                         int rb = warning_rank(b.warning_level);
                         if (ra != rb) return ra > rb;

                         int min_a = std::min(a.assessment.weekly_view.remaining_pct,
                                              a.assessment.five_hour_view.remaining_pct);
                         int min_b = std::min(b.assessment.weekly_view.remaining_pct,
                                              b.assessment.five_hour_view.remaining_pct);
                         if (min_a != min_b) return min_a > min_b;
                         return a.assessment.weekly_view.remaining_pct > b.assessment.weekly_view.remaining_pct;
                     });
    return list;
}

} // namespace aqs
