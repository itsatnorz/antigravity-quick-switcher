#include "quota_snapshot.hpp"
#include "json_mini.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <regex>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

namespace aqs {

namespace {

std::string trim_str(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string strip_leading_bullet(std::string s) {
    s = trim_str(s);
    // Strip common ASCII bullets (-, *, •)
    while (!s.empty() && (s.front() == '-' || s.front() == '*')) {
        s.erase(s.begin());
        s = trim_str(s);
    }
    // Strip UTF-8 bullet "•" (E2 80 A2)
    if (s.size() >= 3 &&
        static_cast<unsigned char>(s[0]) == 0xE2 &&
        static_cast<unsigned char>(s[1]) == 0x80 &&
        static_cast<unsigned char>(s[2]) == 0xA2) {
        s.erase(0, 3);
        s = trim_str(s);
    }
    return s;
}

// Parse a duration expression like "approximately 2 days, 22 hours", "4 hours, 25 minutes",
// "2d 22h", "4h 25m", "31h 0m 14s" into seconds. Returns -1 if no duration token found.
int64_t parse_duration_seconds(const std::string& text) {
    std::string low = to_lower_ascii(text);
    bool matched_any = false;
    int64_t total = 0;

    auto extract_unit = [&](const std::regex& re, int64_t mult) {
        std::smatch m;
        if (std::regex_search(low, m, re) && m.size() >= 2) {
            try {
                int64_t val = std::stoll(m[1].str());
                if (val >= 0 && val <= 10000) {
                    total += val * mult;
                    matched_any = true;
                }
            } catch (...) {}
        }
    };

    static const std::regex re_days(R"((\d+)\s*(?:days?|d)\b)");
    static const std::regex re_hours(R"((\d+)\s*(?:hours?|hrs?|hr|h)\b)");
    static const std::regex re_mins(R"((\d+)\s*(?:minutes?|mins?|min|m)\b)");
    static const std::regex re_secs(R"((\d+)\s*(?:seconds?|secs?|sec|s)\b)");

    extract_unit(re_days, 86400);
    extract_unit(re_hours, 3600);
    extract_unit(re_mins, 60);
    extract_unit(re_secs, 1);

    return matched_any ? total : -1;
}

// Parse percentage 0..100 (e.g., "10%", "97%", "99.22%") -> rounded integer 0..100, or -1 if absent.
int parse_percentage(const std::string& text) {
    static const std::regex re_pct(R"((\d{1,3})(?:\.(\d+))?\s*%)");
    std::smatch m;
    if (std::regex_search(text, m, re_pct) && m.size() >= 2) {
        try {
            double v = std::stod(m[1].str() + (m[2].matched ? ("." + m[2].str()) : ""));
            if (v >= 0.0 && v <= 100.0) {
                return static_cast<int>(v + 0.5);
            }
        } catch (...) {}
    }
    return -1;
}

std::string read_small_file_readonly(const fs::path& p) {
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return "";
    auto sz = fs::file_size(p, ec);
    if (ec || sz == 0 || sz > 256 * 1024) return ""; // Safety cap: 256 KB max for config JSON
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return "";
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::wstring to_persian_digits(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (c >= L'0' && c <= L'9') {
            out.push_back(static_cast<wchar_t>(0x06F0 + (c - L'0')));
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

int64_t current_unix_epoch() {
    auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
}

std::string provenance_to_string(QuotaProvenance p) {
    switch (p) {
        case QuotaProvenance::UserCaptured:        return "user_captured";
        case QuotaProvenance::Estimated:           return "estimated";
        case QuotaProvenance::VerifiedLocalConfig: return "verified_local_config";
        default:                                   return "unknown";
    }
}

QuotaProvenance provenance_from_string(const std::string& s) {
    if (s == "user_captured")         return QuotaProvenance::UserCaptured;
    if (s == "estimated")             return QuotaProvenance::Estimated;
    if (s == "verified_local_config") return QuotaProvenance::VerifiedLocalConfig;
    return QuotaProvenance::Unknown;
}

std::string overage_to_string(OverageState st) {
    switch (st) {
        case OverageState::Disabled: return "disabled";
        case OverageState::Enabled:  return "enabled";
        default:                     return "unknown";
    }
}

OverageState overage_from_string(const std::string& s) {
    if (s == "disabled") return OverageState::Disabled;
    if (s == "enabled")  return OverageState::Enabled;
    return OverageState::Unknown;
}

QuotaSnapshot parse_models_usage_text(const std::string& raw_text,
                                      int64_t now_epoch,
                                      const std::string& now_iso) {
    QuotaSnapshot snap;
    if (raw_text.empty()) return snap;

    std::vector<std::string> lines;
    {
        std::istringstream iss(raw_text);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string cleaned = strip_leading_bullet(line);
            if (!cleaned.empty()) lines.push_back(cleaned);
        }
    }

    enum class PendingContext { None, Plan, Weekly, FiveHour, Overages };
    PendingContext pending = PendingContext::None;

    for (const auto& line : lines) {
        std::string low = to_lower_ascii(line);
        bool mentions_weekly = (low.find("weekly") != std::string::npos);
        bool mentions_five_hr = (low.find("five hour") != std::string::npos ||
                                 low.find("five-hour") != std::string::npos ||
                                 low.find("5-hour") != std::string::npos ||
                                 low.find("5 hour") != std::string::npos ||
                                 low.find("5h") != std::string::npos);
        bool mentions_reset = (low.find("reset") != std::string::npos ||
                               low.find("refresh") != std::string::npos);
        bool mentions_overage = (low.find("overage") != std::string::npos ||
                                 low.find("ai credit") != std::string::npos ||
                                 low.find("use ai credits") != std::string::npos);
        bool mentions_plan = (low.find("plan") != std::string::npos);

        // 1. Plan line (e.g., "Plan: Google AI Pro Trial" or "Your Plan: Google AI Pro")
        if (mentions_plan && !mentions_weekly && !mentions_five_hr && !mentions_overage) {
            size_t colon = line.find(':');
            if (colon != std::string::npos) {
                std::string val = trim_str(line.substr(colon + 1));
                if (!val.empty()) {
                    snap.plan_name = val;
                    snap.plan_provenance = QuotaProvenance::UserCaptured;
                    pending = PendingContext::None;
                    continue;
                }
            }
            pending = PendingContext::Plan;
            continue;
        }
        if (pending == PendingContext::Plan && !mentions_weekly && !mentions_five_hr &&
            !mentions_overage && parse_percentage(line) < 0) {
            snap.plan_name = line;
            snap.plan_provenance = QuotaProvenance::UserCaptured;
            pending = PendingContext::None;
            continue;
        }

        // 2. AI Credit Overages (e.g., "AI credit overages: disabled" / "Never" / "Always" / "Enabled")
        if (mentions_overage) {
            if (low.find("disabled") != std::string::npos ||
                low.find("never") != std::string::npos ||
                low.find("off") != std::string::npos ||
                low.find("false") != std::string::npos) {
                snap.ai_credit_overages = OverageState::Disabled;
                snap.overages_provenance = QuotaProvenance::UserCaptured;
                pending = PendingContext::None;
            } else if (low.find("enabled") != std::string::npos ||
                       low.find("always") != std::string::npos ||
                       low.find("on") != std::string::npos ||
                       low.find("true") != std::string::npos) {
                snap.ai_credit_overages = OverageState::Enabled;
                snap.overages_provenance = QuotaProvenance::UserCaptured;
                pending = PendingContext::None;
            } else {
                pending = PendingContext::Overages;
            }
            continue;
        }
        if (pending == PendingContext::Overages) {
            if (low == "disabled" || low == "never" || low == "off") {
                snap.ai_credit_overages = OverageState::Disabled;
                snap.overages_provenance = QuotaProvenance::UserCaptured;
                pending = PendingContext::None;
                continue;
            } else if (low == "enabled" || low == "always" || low == "on") {
                snap.ai_credit_overages = OverageState::Enabled;
                snap.overages_provenance = QuotaProvenance::UserCaptured;
                pending = PendingContext::None;
                continue;
            }
        }

        // 3. Weekly Limit & Weekly Reset (strictly separate from Five-Hour!)
        if (mentions_weekly && !mentions_five_hr) {
            int pct = parse_percentage(line);
            if (pct >= 0) {
                snap.weekly.remaining_pct = pct;
                snap.weekly.pct_provenance = QuotaProvenance::UserCaptured;
            }
            int64_t dur = parse_duration_seconds(line);
            if (dur >= 0) {
                snap.weekly.reset_at_epoch = now_epoch + dur;
                snap.weekly.reset_provenance = QuotaProvenance::UserCaptured;
            }
            pending = PendingContext::Weekly;
            continue;
        }

        // 4. Five-Hour Limit & Five-Hour Reset (strictly separate from Weekly!)
        if (mentions_five_hr && !mentions_weekly) {
            int pct = parse_percentage(line);
            if (pct >= 0) {
                snap.five_hour.remaining_pct = pct;
                snap.five_hour.pct_provenance = QuotaProvenance::UserCaptured;
            }
            int64_t dur = parse_duration_seconds(line);
            if (dur >= 0) {
                snap.five_hour.reset_at_epoch = now_epoch + dur;
                snap.five_hour.reset_provenance = QuotaProvenance::UserCaptured;
            }
            pending = PendingContext::FiveHour;
            continue;
        }

        // 5. Continuation line directly beneath a Weekly or Five-Hour heading (multi-line UI copy-paste)
        if (pending == PendingContext::Weekly || pending == PendingContext::FiveHour) {
            QuotaBucket& target = (pending == PendingContext::Weekly) ? snap.weekly : snap.five_hour;
            int pct = parse_percentage(line);
            if (pct >= 0 && !target.has_pct()) {
                target.remaining_pct = pct;
                target.pct_provenance = QuotaProvenance::UserCaptured;
            }
            if (mentions_reset || parse_duration_seconds(line) >= 0) {
                int64_t dur = parse_duration_seconds(line);
                if (dur >= 0 && !target.has_reset()) {
                    target.reset_at_epoch = now_epoch + dur;
                    target.reset_provenance = QuotaProvenance::UserCaptured;
                }
            }
        }
    }

    if (snap.has_any_data()) {
        snap.captured_at_epoch = now_epoch;
        snap.captured_at_iso = now_iso;
    }
    return snap;
}

ProjectedBucketView project_quota_bucket(const QuotaBucket& bucket,
                                         int64_t captured_at_epoch,
                                         int64_t now_epoch,
                                         bool is_five_hour) {
    ProjectedBucketView v;

    if (bucket.has_pct()) {
        v.remaining_pct = bucket.remaining_pct;
        v.pct_provenance = bucket.pct_provenance;
    }

    if (bucket.has_reset()) {
        int64_t diff = bucket.reset_at_epoch - now_epoch;
        if (diff <= 0) {
            v.seconds_until_reset = 0;
            v.reset_elapsed = true;
            v.stale = true;
            v.reset_provenance = QuotaProvenance::Estimated;
        } else {
            v.seconds_until_reset = diff;
            v.reset_elapsed = false;
            // Any forward-projected countdown is explicitly labeled Estimated
            v.reset_provenance = QuotaProvenance::Estimated;
        }
    }

    // Age-based staleness check (even if reset hasn't elapsed yet)
    if (captured_at_epoch > 0 && now_epoch > captured_at_epoch && bucket.has_any()) {
        int64_t age_sec = now_epoch - captured_at_epoch;
        int64_t stale_threshold = is_five_hour ? (3600) : (12 * 3600); // 1h for 5h bucket, 12h for weekly
        if (age_sec >= stale_threshold) {
            v.stale = true;
        }
    }

    return v;
}

LocalOveragesReading read_allowlisted_overages_config(const fs::path& user_home_dir) {
    LocalOveragesReading out;
    if (user_home_dir.empty()) return out;

    // Strict 2-file non-secret allowlist (never opens auth DBs, cookies, tokens, or Credential Manager).
    // 1. Desktop/shared config: <home>/.gemini/config/config.json -> boolean "useAiCredits"
    {
        fs::path p = user_home_dir / ".gemini" / "config" / "config.json";
        std::string raw = read_small_file_readonly(p);
        if (!raw.empty()) {
            try {
                JsonValue root = JsonParser::parse(raw);
                if (root.is_object()) {
                    const JsonValue* v = root.get("useAiCredits");
                    if (!v) {
                        if (const JsonValue* us = root.get("userSettings"); us && us->is_object()) {
                            v = us->get("useAiCredits");
                        }
                    }
                    if (v && v->is_bool()) {
                        out.state = v->bool_val ? OverageState::Enabled : OverageState::Disabled;
                        out.provenance = QuotaProvenance::VerifiedLocalConfig;
                        out.source_file = "config.json";
                        return out;
                    }
                }
            } catch (...) {
                // Ignore malformed JSON; never fabricate a value
            }
        }
    }

    // 2. Antigravity CLI config: <home>/.gemini/antigravity-cli/settings.json -> boolean "useG1Credits"
    {
        fs::path p = user_home_dir / ".gemini" / "antigravity-cli" / "settings.json";
        std::string raw = read_small_file_readonly(p);
        if (!raw.empty()) {
            try {
                JsonValue root = JsonParser::parse(raw);
                if (root.is_object()) {
                    const JsonValue* v = root.get("useG1Credits");
                    if (v && v->is_bool()) {
                        out.state = v->bool_val ? OverageState::Enabled : OverageState::Disabled;
                        out.provenance = QuotaProvenance::VerifiedLocalConfig;
                        out.source_file = "settings.json";
                        return out;
                    }
                }
            } catch (...) {
                // Ignore malformed JSON
            }
        }
    }

    // Neither allowlisted file contained an explicit boolean key -> remain Unknown.
    return out;
}

std::string format_duration_en(int64_t seconds) {
    if (seconds < 0) return "Unknown";
    if (seconds == 0) return "0m";
    int64_t days = seconds / 86400;
    int64_t hours = (seconds % 86400) / 3600;
    int64_t mins = (seconds % 3600) / 60;
    if (days > 0) {
        return std::to_string(days) + "d " + std::to_string(hours) + "h";
    }
    if (hours > 0) {
        return std::to_string(hours) + "h " + std::to_string(mins) + "m";
    }
    if (mins > 0) {
        return std::to_string(mins) + "m";
    }
    return "<1m";
}

std::wstring format_duration_fa(int64_t seconds) {
    if (seconds < 0) return L"نامشخص";
    if (seconds == 0) return L"۰ دقیقه";
    int64_t days = seconds / 86400;
    int64_t hours = (seconds % 86400) / 3600;
    int64_t mins = (seconds % 3600) / 60;
    if (days > 0) {
        return to_persian_digits(std::to_wstring(days)) + L" روز و " +
               to_persian_digits(std::to_wstring(hours)) + L" ساعت";
    }
    if (hours > 0) {
        return to_persian_digits(std::to_wstring(hours)) + L" ساعت و " +
               to_persian_digits(std::to_wstring(mins)) + L" دقیقه";
    }
    if (mins > 0) {
        return to_persian_digits(std::to_wstring(mins)) + L" دقیقه";
    }
    return L"کمتر از ۱ دقیقه";
}

} // namespace aqs
