#include "cli_mode.hpp"
#include "account_advisor.hpp"
#include "account_plan.hpp"

#include <algorithm>
#include <sstream>

namespace aqs {

namespace {

std::string json_escape_cli(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) out += ' ';
                else out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string fmt_pct_cli(int pct) {
    if (pct < 0) return "Unknown";
    return std::to_string(pct) + "%";
}

bool has_flag(const std::vector<std::string>& args, const std::string& a, const std::string& b = "") {
    for (const auto& x : args) {
        if (x == a || (!b.empty() && x == b)) return true;
    }
    return false;
}

} // namespace

CliInvocationResult run_cli_command(const std::vector<std::string>& args,
                                    const ProfileEngine& engine,
                                    const CliAccountBindingStore& bindings,
                                    bool ide_running,
                                    int64_t now_epoch,
                                    const std::string& app_version) {
    CliInvocationResult res;
    if (args.empty()) return res;

    bool want_help    = has_flag(args, "--help", "-h");
    bool want_version = has_flag(args, "--version", "-v");
    bool want_list    = has_flag(args, "--list");
    bool want_usage   = has_flag(args, "--usage");
    bool want_status  = has_flag(args, "--status");
    bool want_json    = has_flag(args, "--json");

    if (!want_help && !want_version && !want_list && !want_usage && !want_status) {
        return res;
    }
    res.handled = true;

    if (want_help) {
        std::ostringstream os;
        os << "Antigravity Quick Switcher " << app_version << " (read-only CLI)\n"
           << "Usage:\n"
           << "  AntigravityQuickSwitcher.exe --list              List saved accounts\n"
           << "  AntigravityQuickSwitcher.exe --usage [--json]    Show Weekly & 5-Hour quota\n"
           << "  AntigravityQuickSwitcher.exe --status            Show active account & IDE state\n"
           << "  AntigravityQuickSwitcher.exe --version           Print version\n"
           << "  AntigravityQuickSwitcher.exe --help              Show this help\n";
        res.output = os.str();
        return res;
    }

    if (want_version) {
        res.output = "Antigravity Quick Switcher " + app_version + "\n";
        return res;
    }

    const auto& cfg = engine.config();
    std::string active_id = cfg.last_selected_profile_id;
    AccountPlanStore plans(engine.storage_root() / "account_plans.json");
    plans.load();

    if (want_json && (want_list || want_usage || want_status)) {
        std::ostringstream os;
        os << "{\n"
           << "  \"version\": \"" << json_escape_cli(app_version) << "\",\n"
           << "  \"ide_running\": " << (ide_running ? "true" : "false") << ",\n"
           << "  \"active_profile_id\": \"" << json_escape_cli(active_id) << "\",\n"
           << "  \"accounts\": [\n";
        for (size_t i = 0; i < cfg.profiles.size(); ++i) {
            const auto& p = cfg.profiles[i];
            auto a = assess_account_quota(p, cfg.switch_mode, now_epoch);
            std::string masked = mask_email_for_display(bindings.bound_email(p.id));
            ResolvedAccountPlan rp = resolve_account_plan(plans.get_override(p.id), p.quota);
            os << "    {\n"
               << "      \"id\": \"" << json_escape_cli(p.id) << "\",\n"
               << "      \"label\": \"" << json_escape_cli(p.label) << "\",\n"
               << "      \"plan_code\": \"" << json_escape_cli(rp.code) << "\",\n"
               << "      \"plan_label\": \"" << json_escape_cli(rp.label_en) << "\",\n"
               << "      \"plan_features\": \"" << json_escape_cli(rp.features_en) << "\",\n"
               << "      \"active\": " << (p.id == active_id ? "true" : "false") << ",\n"
               << "      \"has_snapshot\": " << (p.has_snapshot ? "true" : "false") << ",\n"
               << "      \"masked_email\": \"" << json_escape_cli(masked) << "\",\n"
               << "      \"weekly_pct\": " << a.weekly_view.remaining_pct << ",\n"
               << "      \"five_hour_pct\": " << a.five_hour_view.remaining_pct << ",\n"
               << "      \"weekly_reset_elapsed\": " << (a.weekly_view.reset_elapsed ? "true" : "false") << ",\n"
               << "      \"five_hour_reset_elapsed\": " << (a.five_hour_view.reset_elapsed ? "true" : "false") << "\n"
               << "    }" << (i + 1 < cfg.profiles.size() ? "," : "") << "\n";
        }
        os << "  ]\n}\n";
        res.output = os.str();
        return res;
    }

    if (want_status) {
        std::string active_lbl = "None";
        for (const auto& p : cfg.profiles) {
            if (p.id == active_id) { active_lbl = p.label; break; }
        }
        std::ostringstream os;
        os << "IDE: " << (ide_running ? "Running" : "Stopped") << "\n"
           << "Active Account: " << active_lbl << "\n"
           << "Saved Accounts: " << cfg.profiles.size() << "\n";
        res.output = os.str();
        return res;
    }

    if (want_list || want_usage) {
        std::ostringstream os;
        os << "Antigravity Quick Switcher " << app_version
           << " | IDE: " << (ide_running ? "Running" : "Stopped") << "\n";
        if (cfg.profiles.empty()) {
            os << "(No saved accounts)\n";
        } else {
            for (size_t i = 0; i < cfg.profiles.size(); ++i) {
                const auto& p = cfg.profiles[i];
                auto a = assess_account_quota(p, cfg.switch_mode, now_epoch);
                std::string masked = mask_email_for_display(bindings.bound_email(p.id));
                ResolvedAccountPlan rp = resolve_account_plan(plans.get_override(p.id), p.quota);
                os << (i + 1) << ". "
                   << (p.id == active_id ? "[ACTIVE] " : "         ")
                   << p.label << " [" << rp.label_en << "]";
                if (!masked.empty()) os << " (" << masked << ")";
                os << " | Weekly: " << fmt_pct_cli(a.weekly_view.remaining_pct)
                   << " | 5h: " << ((a.weekly_view.remaining_pct >= 0 && a.five_hour_view.remaining_pct < 0) ? std::string("Weekly-only (Free)") : fmt_pct_cli(a.five_hour_view.remaining_pct)) << "\n";
            }
        }
        res.output = os.str();
        return res;
    }

    return res;
}

} // namespace aqs
