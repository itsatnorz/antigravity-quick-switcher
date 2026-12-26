#include "account_plan.hpp"
#include "json_mini.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace aqs {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool contains_any(const std::string& hay, std::initializer_list<const char*> needles) {
    for (const char* n : needles) {
        if (hay.find(n) != std::string::npos) return true;
    }
    return false;
}

ResolvedAccountPlan make_resolved(AccountPlanTier tier, bool inferred) {
    ResolvedAccountPlan r;
    r.tier = tier;
    r.is_auto_inferred = inferred;
    switch (tier) {
        case AccountPlanTier::Free:
            r.code = "free";
            r.label_en = "Free (Starter)";
            r.features_en = "Weekly quota only · Standard models · No 5-hour cap";
            r.badge_fa = L"رایگان";
            r.badge_en = L"Free";
            r.title_fa = inferred ? L"رایگان (تشخیص خودکار)" : L"رایگان (پایه)";
            r.title_en = inferred ? L"Free / Starter (Auto)" : L"Free (Starter)";
            r.features_fa = L"فقط سهمیه هفتگی · مدل‌های پایه · بدون سقف ۵ ساعته";
            r.features_en_w = L"Weekly quota only · Standard models · No 5-hour cap";
            break;
        case AccountPlanTier::Pro:
            r.code = "pro";
            r.label_en = "Google AI Pro";
            r.features_en = "5-hour + Weekly quotas · Paid Pro models (varies by plan or trial)";
            r.badge_fa = L"پرو";
            r.badge_en = L"Pro";
            r.title_fa = inferred ? L"پرو (تشخیص خودکار)" : L"پرو (AI Pro)";
            r.title_en = inferred ? L"Pro (Auto-Detected)" : L"Google AI Pro";
            r.features_fa = L"سهمیه ۵ ساعته + هفتگی · مدل‌های پلن پرو (بر اساس اشتراک یا دوره آزمایشی)";
            r.features_en_w = L"5-hour + Weekly quotas · Paid Pro models (varies by plan or trial)";
            break;
        case AccountPlanTier::SharedPro:
            r.code = "shared_pro";
            r.label_en = "Shared Pro (Family)";
            r.features_en = "Family/Shared Pro · 5-hour + Weekly quotas · Pro models";
            r.badge_fa = L"پرو اشتراکی";
            r.badge_en = L"Shared Pro";
            r.title_fa = L"پرو اشتراکی (فمیلی)";
            r.title_en = L"Shared Pro (Family)";
            r.features_fa = L"اشتراک پرو گروهی · سهمیه ۵ ساعته + هفتگی · مدل‌های پیشرفته";
            r.features_en_w = L"Family/Shared Pro · 5-hour + Weekly quotas · Pro models";
            break;
        case AccountPlanTier::Ultra:
            r.code = "ultra";
            r.label_en = "AI Ultra / Team";
            r.features_en = "Highest 5h & Weekly caps · AI overage credits · Top priority";
            r.badge_fa = L"اولترا";
            r.badge_en = L"Ultra";
            r.title_fa = inferred ? L"اولترا / تیمی (تشخیص خودکار)" : L"اولترا / تیمی";
            r.title_en = inferred ? L"AI Ultra / Team (Auto)" : L"AI Ultra / Team";
            r.features_fa = L"بالاترین سقف ۵ ساعته و هفتگی · اعتبار اضافه AI · اولویت حداکثری";
            r.features_en_w = L"Highest 5h & Weekly caps · AI overage credits · Top priority";
            break;
        case AccountPlanTier::AutoDetect:
        default:
            r.tier = AccountPlanTier::AutoDetect;
            r.code = "unknown";
            r.label_en = "Unknown";
            r.features_en = "Select a plan or run Auto-Read to detect tier capabilities";
            r.badge_fa = L"";
            r.badge_en = L"";
            r.title_fa = L"نامشخص (قابل انتخاب)";
            r.title_en = L"Unknown (Selectable)";
            r.features_fa = L"برای نمایش دقیق ویژگی‌ها، پلن را انتخاب کنید یا خواندن خودکار بزنید";
            r.features_en_w = L"Select a plan or run Auto-Read to detect tier capabilities";
            break;
    }
    return r;
}

} // namespace

std::string plan_tier_to_string(AccountPlanTier tier) {
    switch (tier) {
        case AccountPlanTier::Free: return "free";
        case AccountPlanTier::Pro: return "pro";
        case AccountPlanTier::SharedPro: return "shared_pro";
        case AccountPlanTier::Ultra: return "ultra";
        case AccountPlanTier::AutoDetect:
        default: return "auto";
    }
}

AccountPlanTier plan_tier_from_string(const std::string& s) {
    std::string lo = to_lower_ascii(s);
    if (lo == "free" || lo == "starter") return AccountPlanTier::Free;
    if (lo == "pro" || lo == "ai_pro") return AccountPlanTier::Pro;
    if (lo == "shared_pro" || lo == "family" || lo == "shared") return AccountPlanTier::SharedPro;
    if (lo == "ultra" || lo == "team" || lo == "enterprise") return AccountPlanTier::Ultra;
    return AccountPlanTier::AutoDetect;
}

ResolvedAccountPlan resolve_account_plan(AccountPlanTier override_tier,
                                         const QuotaSnapshot& q) {
    if (override_tier != AccountPlanTier::AutoDetect) {
        return make_resolved(override_tier, false);
    }

    if (!q.plan_name.empty() && q.plan_provenance != QuotaProvenance::Unknown) {
        std::string lo = to_lower_ascii(q.plan_name);
        if (contains_any(lo, {"ultra", "team", "enterprise", "business"})) {
            return make_resolved(AccountPlanTier::Ultra, true);
        }
        if (contains_any(lo, {"shared", "family", "group"})) {
            return make_resolved(AccountPlanTier::SharedPro, true);
        }
        if (contains_any(lo, {"pro", "plus", "paid", "one ai"})) {
            return make_resolved(AccountPlanTier::Pro, true);
        }
        if (contains_any(lo, {"free", "starter", "basic", "individual"})) {
            return make_resolved(AccountPlanTier::Free, true);
        }
    }

    // Smart transparent inference from quota bucket shape
    if (q.weekly.has_pct() && !q.five_hour.has_pct()) {
        return make_resolved(AccountPlanTier::Free, true);
    }
    if (q.weekly.has_pct() && q.five_hour.has_pct()) {
        return make_resolved(AccountPlanTier::Pro, true);
    }

    return make_resolved(AccountPlanTier::AutoDetect, false);
}

AccountPlanStore::AccountPlanStore(std::filesystem::path file_path)
    : file_path_(std::move(file_path)) {}

bool AccountPlanStore::load() {
    plans_.clear();
    std::error_code ec;
    if (!std::filesystem::exists(file_path_, ec)) return true;

    std::ifstream in(file_path_, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string raw = ss.str();
    if (raw.empty()) return true;

    try {
        JsonValue root = JsonParser::parse(raw);
        if (!root.is_object()) return false;
        if (const auto* map_v = root.get("plans"); map_v && map_v->is_object()) {
            for (const auto& [k, v] : map_v->obj_val) {
                if (v.is_string()) {
                    AccountPlanTier tier = plan_tier_from_string(v.str_val);
                    if (tier != AccountPlanTier::AutoDetect) {
                        plans_[k] = tier;
                    }
                }
            }
        }
        if (const auto* iv = root.get("auto_sync_interval_min"); iv && iv->is_number()) {
            int m = static_cast<int>(iv->num_val);
            if (m == 0 || m == 1 || m == 3 || m == 5) {
                auto_sync_interval_min_ = m;
            }
        }
        return true;
    } catch (...) {
        plans_.clear();
        return false;
    }
}

bool AccountPlanStore::save() const {
    std::error_code ec;
    if (file_path_.has_parent_path()) {
        std::filesystem::create_directories(file_path_.parent_path(), ec);
    }

    JsonValue root = JsonValue::make_object();
    root.obj_val["schema_version"] = JsonValue::make_number(1);
    JsonValue obj = JsonValue::make_object();
    for (const auto& kv : plans_) {
        if (kv.second != AccountPlanTier::AutoDetect) {
            obj.obj_val[kv.first] = JsonValue::make_string(plan_tier_to_string(kv.second));
        }
    }
    root.obj_val["auto_sync_interval_min"] = JsonValue::make_number(auto_sync_interval_min_);
    root.obj_val["plans"] = std::move(obj);

    std::string payload = root.dump(2) + "\n";
    auto tmp_path = file_path_;
    tmp_path += ".tmp";

    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out.good()) return false;
    }

#ifdef _WIN32
    if (!MoveFileExW(tmp_path.c_str(), file_path_.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    return true;
#else
    std::filesystem::rename(tmp_path, file_path_, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    return true;
#endif
}

AccountPlanTier AccountPlanStore::get_override(const std::string& profile_id) const {
    auto it = plans_.find(profile_id);
    return (it != plans_.end()) ? it->second : AccountPlanTier::AutoDetect;
}

bool AccountPlanStore::set_override(const std::string& profile_id, AccountPlanTier tier) {
    if (profile_id.empty()) return false;
    if (tier == AccountPlanTier::AutoDetect) {
        plans_.erase(profile_id);
    } else {
        plans_[profile_id] = tier;
    }
    return save();
}

bool AccountPlanStore::clear_override(const std::string& profile_id) {
    plans_.erase(profile_id);
    return save();
}

bool AccountPlanStore::set_auto_sync_interval_min(int minutes) {
    if (minutes != 0 && minutes != 1 && minutes != 3 && minutes != 5) {
        minutes = 3;
    }
    auto_sync_interval_min_ = minutes;
    return save();
}

} // namespace aqs
