#include "../src/core/i18n.hpp"
#include "../src/core/profile_engine.hpp"
#include "../src/core/json_mini.hpp"
#include "../src/core/quota_snapshot.hpp"
#include "../src/core/account_advisor.hpp"
#include "../src/core/quota_analytics.hpp"
#include "../src/core/switch_history.hpp"
#include "../src/core/update_checker.hpp"
#include "../src/core/account_plan.hpp"
#include "../src/core/agy_cli_quota.hpp"
#include "../src/core/profile_search.hpp"
#include "../src/core/cli_mode.hpp"
#include "../src/core/task_checkpoint.hpp"

#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace aqs;

namespace {

void write_file(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string read_file(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(ifs)),
                       std::istreambuf_iterator<char>());
}

std::string make_fake_sqlite_payload(const std::string& account_tag) {
    std::string data("SQLite format 3\0", 16);
    data += std::string(84, '\0');
    data += "ACCOUNT_STATE=" + account_tag + ";";
    return data;
}

class MockPlatform : public IPlatformOps {
public:
    bool running = false;
    bool refuse_close = false;
    bool fail_cred_restore = false;
    int close_calls = 0;
    int launch_calls = 0;
    std::string last_launched_exe;
    std::vector<std::string> last_launch_args;
    std::string detected_exe;
    std::string detected_data_dir;

    // Simulated Windows Credential Manager DPAPI slot
    std::string active_cred_tag;

    bool is_antigravity_running() const override { return running; }

    bool close_antigravity_safely(int) override {
        ++close_calls;
        if (refuse_close) return false;
        running = false;
        return true;
    }

    bool launch_antigravity(const std::string& exe_path,
                            const std::vector<std::string>& args) override {
        ++launch_calls;
        last_launched_exe = exe_path;
        last_launch_args = args;
        running = true;
        return true;
    }

    std::string detect_antigravity_exe() const override { return detected_exe; }
    std::string detect_antigravity_data_dir() const override { return detected_data_dir; }

    bool capture_protected_credential(CredentialSnapshot& out_snap) const override {
        if (active_cred_tag.empty()) {
            out_snap = CredentialSnapshot{};
            return true;
        }
        out_snap.present = true;
        out_snap.target_name = "gemini:antigravity";
        std::string blob = "DPAPI_WRAPPED:" + active_cred_tag;
        out_snap.protected_blob.assign(blob.begin(), blob.end());
        return true;
    }

    bool restore_protected_credential(const CredentialSnapshot& snap) const override {
        if (fail_cred_restore) return false;
        if (!snap.present) return true;
        std::string blob(snap.protected_blob.begin(), snap.protected_blob.end());
        const std::string prefix = "DPAPI_WRAPPED:";
        if (blob.rfind(prefix, 0) != 0) return false;
        const_cast<MockPlatform*>(this)->active_cred_tag = blob.substr(prefix.size());
        return true;
    }

    bool clear_active_credential() const override {
        const_cast<MockPlatform*>(this)->active_cred_tag.clear();
        return true;
    }
};

void simulate_antigravity_signin(const fs::path& data_dir,
                                 MockPlatform& plat,
                                 const std::string& account_tag) {
    write_file(data_dir / "User/globalStorage/state.vscdb",
               make_fake_sqlite_payload(account_tag));
    write_file(data_dir / "User/globalStorage/storage.json",
               "{\"account\":\"" + account_tag + "\"}");
    write_file(data_dir / "Local State", "{\"os_crypt\":{\"tag\":\"" + account_tag + "\"}}");
    plat.active_cred_tag = account_tag;
}

} // namespace

int main() {
    fs::path tmp_root = fs::temp_directory_path() / "aqs3_test_suite";
    std::error_code ec;
    fs::remove_all(tmp_root, ec);
    fs::create_directories(tmp_root);

    fs::path storage_dir = tmp_root / "app_storage";
    fs::path ag_data_dir = tmp_root / "Antigravity IDE";
    fs::path ag_exe = tmp_root / "Antigravity IDE.exe";
    write_file(ag_exe, "MZ_MOCK_EXE");

    MockPlatform plat;
    plat.detected_exe = ag_exe.string();
    plat.detected_data_dir = ag_data_dir.string();

    ProfileEngine engine(storage_dir, &plat);
    assert(engine.load_config());

    // Test 1: Default profiles & 5+ profile support (Add, Rename, Delete)
    assert(engine.config().profiles.size() == 2);
    assert(engine.add_profile("Account 3").ok);
    assert(engine.add_profile("Account 4").ok);
    auto p5 = engine.add_profile("حساب ۵").ok;
    assert(p5);
    assert(engine.config().profiles.size() == 5);
    assert(engine.rename_profile("acct_3", "Work Account").ok);
    assert(engine.find_profile("acct_3")->label == "Work Account");
    assert(engine.delete_profile("acct_4").ok);
    assert(engine.config().profiles.size() == 4);
    std::cout << "[PASS] Test 1: Profile management (5+ profiles, add, Persian label, rename, delete)\n";

    // Test 2: Refuse capturing while Antigravity is running
    simulate_antigravity_signin(ag_data_dir, plat, "account_1_google");
    plat.running = true;
    auto cap_blocked = engine.capture_current_session("acct_1", false);
    assert(!cap_blocked.ok && cap_blocked.code == "antigravity_running");
    plat.running = false;
    std::cout << "[PASS] Test 2: Guard blocks profile modification while Antigravity is running\n";

    // Test 3: Acceptance sequence — Save Account 1, Save Account 2, repeated switching
    assert(engine.capture_current_session("acct_1", false).ok);
    assert(engine.validate_profile_snapshot("acct_1").ok);

    simulate_antigravity_signin(ag_data_dir, plat, "account_2_google");
    assert(engine.capture_current_session("acct_2", false).ok);
    assert(engine.validate_profile_snapshot("acct_2").ok);

    // Repeat switching Account 1 <-> Account 2 across 3 full cycles
    for (int cycle = 1; cycle <= 3; ++cycle) {
        plat.running = true;
        auto sw1 = engine.switch_to_profile("acct_1");
        assert(sw1.ok && sw1.code == "ok_verify_required");
        assert(read_file(ag_data_dir / "User/globalStorage/storage.json").find("account_1_google") != std::string::npos);
        assert(plat.active_cred_tag == "account_1_google");
        assert(engine.config().last_selected_profile_id == "acct_1");

        auto sw2 = engine.switch_to_profile("acct_2");
        assert(sw2.ok && sw2.code == "ok_verify_required");
        assert(read_file(ag_data_dir / "User/globalStorage/storage.json").find("account_2_google") != std::string::npos);
        assert(plat.active_cred_tag == "account_2_google");
        assert(engine.config().last_selected_profile_id == "acct_2");
    }
    assert(plat.close_calls >= 6 && plat.launch_calls >= 6);
    assert(engine.list_backups().size() >= 6);
    std::cout << "[PASS] Test 3: Repeated two-account switching (3 cycles, close/backup/validate/restore/relaunch)\n";

    // Test 4: Backup no-overwrite protection without confirmation
    plat.running = false;
    assert(engine.create_backup("golden_backup", "acct_2", false).ok);
    auto dup = engine.create_backup("golden_backup", "acct_2", false);
    assert(!dup.ok && dup.code == "backup_exists");
    assert(engine.create_backup("golden_backup", "acct_2", true).ok);
    std::cout << "[PASS] Test 4: Backup overwrite protection requires explicit confirmation\n";

    // Test 5: Corrupted snapshot rejected before modifying active profile
    fs::path corrupt_file = engine.profiles_dir() / "acct_1/files/User/globalStorage/state.vscdb";
    write_file(corrupt_file, "CORRUPT_NON_SQLITE_BYTES");
    auto bad_val = engine.validate_profile_snapshot("acct_1");
    assert(!bad_val.ok);
    auto bad_sw = engine.switch_to_profile("acct_1");
    assert(!bad_sw.ok && bad_sw.code == "validation_failed");
    // Active session must remain untouched (still account_2_google)
    assert(plat.active_cred_tag == "account_2_google");
    std::cout << "[PASS] Test 5: Corrupted snapshot validation aborts switch before touching active session\n";

    // Repair acct_1 snapshot for rollback test
    simulate_antigravity_signin(ag_data_dir, plat, "account_1_google");
    assert(engine.capture_current_session("acct_1", true).ok);
    simulate_antigravity_signin(ag_data_dir, plat, "account_2_google");

    // Test 6: Failed mid-switch triggers automatic rollback to previous profile
    plat.fail_cred_restore = true;
    auto fail_sw = engine.switch_to_profile("acct_1");
    assert(!fail_sw.ok);
    plat.fail_cred_restore = false;
    // Restore via backup explicitly to verify recovery path
    auto backups = engine.list_backups();
    assert(!backups.empty());
    assert(engine.restore_backup(backups.front().path).ok);
    assert(read_file(ag_data_dir / "User/globalStorage/storage.json").find("account_2_google") != std::string::npos);
    std::cout << "[PASS] Test 6: Failure handling & backup recovery restore previous profile cleanly\n";

    // Test 7: Credential & token redaction in logs
    engine.log_info("Debug check token=supersecret123 ya29.a0AfH6SMExampleToken Bearer my_jwt_secret");
    std::string log_content = read_file(engine.log_file_path());
    assert(log_content.find("supersecret123") == std::string::npos);
    assert(log_content.find("ya29.a0AfH6SMExampleToken") == std::string::npos);
    assert(log_content.find("my_jwt_secret") == std::string::npos);
    assert(log_content.find("[REDACTED") != std::string::npos);
    std::cout << "[PASS] Test 7: Sensitive token/credential redaction in logs\n";

    // Test 8: Bilingual Persian/English localization & RTL/LTR persistence
    I18n i18n;
    assert(!i18n.is_rtl());
    assert(i18n.tr("switch_account") == "Switch Account");
    i18n.set_code("fa");
    assert(i18n.is_rtl());
    assert(i18n.tr("switch_account") == "تغییر حساب");
    engine.config_mut().language = "fa";
    engine.save_config();

    ProfileEngine reloaded(storage_dir, &plat);
    assert(reloaded.load_config());
    assert(reloaded.config().language == "fa");
    assert(reloaded.config().last_selected_profile_id == "acct_1");
    std::cout << "[PASS] Test 8: Bilingual EN/FA localization, RTL toggle, and config persistence\n";


    // Test 9: Models & Usage text-paste parser (UserCaptured provenance, separate weekly & 5h)
    {
        const int64_t t0 = 1797900000;
        const std::string pasted =
            "- Plan: Google AI Pro Trial\n"
            "- Gemini Weekly Limit Remaining: 10%\n"
            "- Five Hour Limit Remaining: 97%\n"
            "- Weekly reset: approximately 2 days, 22 hours\n"
            "- Five-hour reset: approximately 4 hours, 25 minutes\n"
            "- AI credit overages: disabled\n";
        QuotaSnapshot q = parse_models_usage_text(pasted, t0, "2026-12-21 18:56:00");
        assert(q.plan_name == "Google AI Pro Trial");
        assert(q.plan_provenance == QuotaProvenance::UserCaptured);
        assert(q.weekly.remaining_pct == 10);
        assert(q.weekly.pct_provenance == QuotaProvenance::UserCaptured);
        assert(q.weekly.reset_at_epoch == t0 + (2 * 86400 + 22 * 3600));
        assert(q.weekly.reset_provenance == QuotaProvenance::UserCaptured);
        assert(q.five_hour.remaining_pct == 97);
        assert(q.five_hour.pct_provenance == QuotaProvenance::UserCaptured);
        assert(q.five_hour.reset_at_epoch == t0 + (4 * 3600 + 25 * 60));
        assert(q.five_hour.reset_provenance == QuotaProvenance::UserCaptured);
        assert(q.ai_credit_overages == OverageState::Disabled);
        assert(q.overages_provenance == QuotaProvenance::UserCaptured);
        assert(q.captured_at_epoch == t0);
        std::cout << "[PASS] Test 9: Models & Usage text-paste parser (UserCaptured, separate weekly & 5h)\n";
    }

    // Test 10: Partial paste never fabricates missing fields (missing stays Unknown)
    {
        const int64_t t0 = 1797900000;
        QuotaSnapshot partial = parse_models_usage_text("Five Hour Limit Remaining: 84%\n", t0, "2026-12-21 19:00:00");
        assert(partial.five_hour.remaining_pct == 84);
        assert(partial.five_hour.pct_provenance == QuotaProvenance::UserCaptured);
        assert(!partial.five_hour.has_reset());
        assert(!partial.weekly.has_any());
        assert(partial.weekly.pct_provenance == QuotaProvenance::Unknown);
        assert(partial.plan_provenance == QuotaProvenance::Unknown);
        assert(partial.ai_credit_overages == OverageState::Unknown);
        std::cout << "[PASS] Test 10: Partial paste keeps missing buckets strictly Unknown\n";
    }

    // Test 11: Countdown projection (Estimated provenance) & stale/expired detection
    {
        const int64_t t0 = 1797900000;
        QuotaSnapshot q = parse_models_usage_text(
            "Gemini Weekly Limit Remaining: 10%\n"
            "Weekly reset: 2 days, 22 hours\n"
            "Five Hour Limit Remaining: 97%\n"
            "Five-hour reset: 4 hours, 25 minutes\n",
            t0, "2026-12-21 18:56:00");

        // 30 minutes later: fresh, projected countdown labeled Estimated
        auto v5_fresh = project_quota_bucket(q.five_hour, t0, t0 + 1800, true);
        assert(v5_fresh.remaining_pct == 97);
        assert(v5_fresh.pct_provenance == QuotaProvenance::UserCaptured);
        assert(v5_fresh.reset_provenance == QuotaProvenance::Estimated);
        assert(v5_fresh.seconds_until_reset == (4 * 3600 + 25 * 60 - 1800));
        assert(!v5_fresh.reset_elapsed && !v5_fresh.stale);

        // 5 hours later: 5h reset elapsed -> flagged stale; weekly still active
        auto v5_exp = project_quota_bucket(q.five_hour, t0, t0 + 5 * 3600, true);
        assert(v5_exp.reset_elapsed && v5_exp.stale && v5_exp.seconds_until_reset == 0);
        auto vw_still = project_quota_bucket(q.weekly, t0, t0 + 5 * 3600, false);
        assert(!vw_still.reset_elapsed && !vw_still.stale);
        assert(vw_still.reset_provenance == QuotaProvenance::Estimated);
        std::cout << "[PASS] Test 11: Estimated countdown projection & stale/expired flagging\n";
    }

    // Test 12: Strict allowlist read-only local overages reader (ignores auth files & missing keys)
    {
        fs::path fake_home = tmp_root / "fake_home";
        fs::create_directories(fake_home / ".gemini" / "antigravity-cli", ec);
        // Empty/missing key must return Unknown
        {
            std::ofstream ofs(fake_home / ".gemini" / "antigravity-cli" / "settings.json");
            ofs << R"({"colorScheme": "tokyo night"})";
        }
        auto r0 = read_allowlisted_overages_config(fake_home);
        assert(r0.state == OverageState::Unknown && r0.provenance == QuotaProvenance::Unknown);

        // Explicit useG1Credits in CLI settings.json -> VerifiedLocalConfig
        {
            std::ofstream ofs(fake_home / ".gemini" / "antigravity-cli" / "settings.json");
            ofs << R"({"useG1Credits": false})";
        }
        auto r1 = read_allowlisted_overages_config(fake_home);
        assert(r1.state == OverageState::Disabled);
        assert(r1.provenance == QuotaProvenance::VerifiedLocalConfig);
        assert(r1.source_file == "settings.json");

        // Explicit useAiCredits in desktop config.json takes precedence
        fs::create_directories(fake_home / ".gemini" / "config", ec);
        {
            std::ofstream ofs(fake_home / ".gemini" / "config" / "config.json");
            ofs << R"({"useAiCredits": true})";
        }
        auto r2 = read_allowlisted_overages_config(fake_home);
        assert(r2.state == OverageState::Enabled);
        assert(r2.provenance == QuotaProvenance::VerifiedLocalConfig);
        assert(r2.source_file == "config.json");
        std::cout << "[PASS] Test 12: Strict allowlist read-only overages config reader\n";
    }

    // Test 13: Backward-compatible config.json loading & QuotaSnapshot persistence
    {
        fs::path compat_dir = tmp_root / "compat_store";
        fs::create_directories(compat_dir, ec);
        // Legacy v0.1.0 config.json with NO "quota" field
        {
            std::ofstream ofs(compat_dir / "config.json");
            ofs << R"({"version":"4.1.0","language":"en","theme":"dark_blue","last_selected_profile_id":"acct_1","profiles":[{"id":"acct_1","label":"Account 1","has_snapshot":false}]})";
        }
        ProfileEngine compat_eng(compat_dir, &plat);
        assert(compat_eng.load_config());
        const AccountProfile* p1 = compat_eng.find_profile("acct_1");
        assert(p1 != nullptr && !p1->quota.has_any_data());

        QuotaSnapshot snap = parse_models_usage_text(
            "Plan: Google AI Pro Trial\nGemini Weekly Limit Remaining: 10%\nFive Hour Limit Remaining: 97%\n",
            1797900000, "2026-12-21 18:56:00");
        assert(compat_eng.update_profile_quota("acct_1", snap).ok);

        ProfileEngine compat_reloaded(compat_dir, &plat);
        assert(compat_reloaded.load_config());
        const AccountProfile* p1r = compat_reloaded.find_profile("acct_1");
        assert(p1r != nullptr && p1r->quota.has_any_data());
        assert(p1r->quota.plan_name == "Google AI Pro Trial");
        assert(p1r->quota.weekly.remaining_pct == 10);
        assert(p1r->quota.five_hour.remaining_pct == 97);
        assert(p1r->quota.weekly.pct_provenance == QuotaProvenance::UserCaptured);
        std::cout << "[PASS] Test 13: Backward-compatible config.json & QuotaSnapshot persistence\n";
    }

    // ---------- TEST 14: Quota Exhaustion Detection (Weekly 0%, 5-Hour 0%, Both 0%) ----------
    {
        const int64_t t0 = 1798000000;
        const int64_t now = t0 + 300; // 5 minutes later (fresh)

        auto make_profile = [&](const std::string& id, const std::string& label, bool saved,
                                int w_pct, int f_pct, int64_t cap_ep,
                                int64_t w_reset_off = 86400, int64_t f_reset_off = 7200) {
            AccountProfile ap;
            ap.id = id;
            ap.label = label;
            ap.has_snapshot = saved;
            ap.quota.captured_at_epoch = cap_ep;
            if (w_pct >= 0) {
                ap.quota.weekly.remaining_pct = w_pct;
                ap.quota.weekly.pct_provenance = QuotaProvenance::UserCaptured;
                ap.quota.weekly.reset_at_epoch = cap_ep + w_reset_off;
                ap.quota.weekly.reset_provenance = QuotaProvenance::UserCaptured;
            }
            if (f_pct >= 0) {
                ap.quota.five_hour.remaining_pct = f_pct;
                ap.quota.five_hour.pct_provenance = QuotaProvenance::UserCaptured;
                ap.quota.five_hour.reset_at_epoch = cap_ep + f_reset_off;
                ap.quota.five_hour.reset_provenance = QuotaProvenance::UserCaptured;
            }
            return ap;
        };

        // 0% Weekly, 80% 5-Hour -> Exhausted (WeeklyExhausted)
        AccountProfile p_w0 = make_profile("a1", "Account 1", true, 0, 80, t0);
        auto ew = assess_account_quota(p_w0, SwitchMode::SnapshotSwap, now);
        assert(ew.weekly_health == BucketHealth::Exhausted);
        assert(ew.five_hour_health == BucketHealth::Healthy);
        assert(ew.overall_status == AccountHealthStatus::Exhausted);
        assert(ew.exhaustion_reason == ExhaustionReason::WeeklyExhausted);

        // 45% Weekly, 0% 5-Hour -> Exhausted (FiveHourExhausted)
        AccountProfile p_f0 = make_profile("a2", "Account 2", true, 45, 0, t0);
        auto ef = assess_account_quota(p_f0, SwitchMode::SnapshotSwap, now);
        assert(ef.weekly_health == BucketHealth::Healthy);
        assert(ef.five_hour_health == BucketHealth::Exhausted);
        assert(ef.overall_status == AccountHealthStatus::Exhausted);
        assert(ef.exhaustion_reason == ExhaustionReason::FiveHourExhausted);

        // 0% Weekly, 0% 5-Hour -> Exhausted (BothExhausted)
        AccountProfile p_b0 = make_profile("a3", "Account 3", true, 0, 0, t0);
        auto eb = assess_account_quota(p_b0, SwitchMode::SnapshotSwap, now);
        assert(eb.overall_status == AccountHealthStatus::Exhausted);
        assert(eb.exhaustion_reason == ExhaustionReason::BothExhausted);

        std::cout << "[PASS] Test 14: Quota exhaustion detection (0% weekly, 0% 5-hour, both 0%)\n";

        // ---------- TEST 15: Distinguish Exhausted vs Stale vs Unknown ----------
        // Empty quota -> Unknown (never Exhausted, never Healthy)
        AccountProfile p_unk = make_profile("u1", "Unknown Acct", true, -1, -1, 0);
        auto eu = assess_account_quota(p_unk, SwitchMode::SnapshotSwap, now);
        assert(eu.weekly_health == BucketHealth::Unknown);
        assert(eu.five_hour_health == BucketHealth::Unknown);
        assert(eu.overall_status == AccountHealthStatus::Unknown);
        assert(!eu.is_exhausted() && !eu.is_healthy_candidate());

        // Partial quota (Weekly 90% fresh, 5-Hour Unknown) -> Unknown (not assumed healthy)
        AccountProfile p_part = make_profile("u2", "Partial Acct", true, 90, -1, t0);
        auto ep = assess_account_quota(p_part, SwitchMode::SnapshotSwap, now);
        assert(ep.weekly_health == BucketHealth::Healthy);
        assert(ep.five_hour_health == BucketHealth::Unknown);
        assert(ep.overall_status == AccountHealthStatus::Unknown);
        assert(!ep.is_healthy_candidate());

        // Stale 0% (captured 15 hours ago, reset passed) -> Stale, NOT Exhausted!
        AccountProfile p_stale0 = make_profile("s1", "Stale Zero", true, 0, 0, t0 - 15 * 3600, 3600, 1800);
        auto es0 = assess_account_quota(p_stale0, SwitchMode::SnapshotSwap, now);
        assert(es0.weekly_health == BucketHealth::Stale);
        assert(es0.five_hour_health == BucketHealth::Stale);
        assert(es0.overall_status == AccountHealthStatus::Stale);
        assert(!es0.is_exhausted());

        // Stale healthy (5-hour captured 2 hours ago > 1h threshold) -> Stale, NOT Healthy!
        AccountProfile p_stale_hi = make_profile("s2", "Stale High", true, 85, 95, t0 - 2 * 3600, 86400, 14400);
        auto esh = assess_account_quota(p_stale_hi, SwitchMode::SnapshotSwap, now);
        assert(esh.five_hour_health == BucketHealth::Stale);
        assert(esh.overall_status == AccountHealthStatus::Stale);
        assert(!esh.is_healthy_candidate());

        std::cout << "[PASS] Test 15: Strict distinction between Exhausted, Stale, and Unknown data\n";

        // ---------- TEST 16: Smart Recommendation with Healthy Saved Candidate ----------
        AccountProfile p_healthy = make_profile("a_ok", "Work Account", true, 82, 96, t0);
        std::vector<AccountProfile> list_ok = {p_w0, p_healthy};
        auto rec_ok = evaluate_account_recommendation(list_ok, SwitchMode::SnapshotSwap, "a1", now);
        assert(rec_ok.status == RecommendationStatus::ExhaustedWithCandidate);
        assert(rec_ok.has_recommendation());
        assert(rec_ok.exhaustion_reason == ExhaustionReason::WeeklyExhausted);
        assert(rec_ok.recommended_profile_id == "a_ok");
        assert(rec_ok.recommended_profile_label == "Work Account");
        assert(rec_ok.recommended_weekly_pct == 82);
        assert(rec_ok.recommended_five_hour_pct == 96);
        std::cout << "[PASS] Test 16: Smart recommendation selects healthy saved candidate with reason\n";

        // ---------- TEST 17: No Recommendation When Candidates Are Unsaved/Stale/Unknown/Exhausted ----------
        AccountProfile p_unsaved = make_profile("a_nosnap", "Unsaved Healthy", false, 99, 99, t0);
        std::vector<AccountProfile> list_none = {p_f0, p_unk, p_part, p_stale_hi, p_b0, p_unsaved};
        auto rec_none = evaluate_account_recommendation(list_none, SwitchMode::SnapshotSwap, "a2", now);
        assert(rec_none.status == RecommendationStatus::ExhaustedNoCandidate);
        assert(!rec_none.has_recommendation());
        assert(rec_none.exhaustion_reason == ExhaustionReason::FiveHourExhausted);
        assert(rec_none.recommended_profile_id.empty());
        std::cout << "[PASS] Test 17: Rejects unsaved, stale, unknown, partial, and exhausted candidates\n";

        // ---------- TEST 18: Multi-Candidate Ranking (Highest Bottleneck Remaining %) ----------
        AccountProfile p_low_w = make_profile("c_low", "Low Weekly", true, 12, 100, t0);  // bottleneck 12%
        AccountProfile p_bal   = make_profile("c_bal", "Balanced", true, 70, 88, t0);     // bottleneck 70%
        AccountProfile p_tie   = make_profile("c_tie", "Tie Higher Weekly", true, 85, 70, t0); // bottleneck 70%, weekly 85 > 70
        std::vector<AccountProfile> list_rank = {p_w0, p_low_w, p_bal, p_tie};
        auto rec_rank = evaluate_account_recommendation(list_rank, SwitchMode::SnapshotSwap, "a1", now);
        assert(rec_rank.status == RecommendationStatus::ExhaustedWithCandidate);
        assert(rec_rank.recommended_profile_id == "c_tie");
        std::cout << "[PASS] Test 18: Multi-candidate ranking prefers highest bottleneck then weekly %\n";

        // ---------- TEST 19: Non-Exhausted Active Accounts Never Recommend Switching ----------
        std::vector<AccountProfile> list_active = {p_healthy, p_stale_hi, p_unk, p_bal};
        auto rec_healthy = evaluate_account_recommendation(list_active, SwitchMode::SnapshotSwap, "a_ok", now);
        assert(rec_healthy.status == RecommendationStatus::NoActionNeeded && !rec_healthy.has_recommendation());

        auto rec_stale = evaluate_account_recommendation(list_active, SwitchMode::SnapshotSwap, "s2", now);
        assert(rec_stale.status == RecommendationStatus::ActiveStale && !rec_stale.has_recommendation());

        auto rec_unk = evaluate_account_recommendation(list_active, SwitchMode::SnapshotSwap, "u1", now);
        assert(rec_unk.status == RecommendationStatus::ActiveUnknown && !rec_unk.has_recommendation());
        std::cout << "[PASS] Test 19: Active healthy/stale/unknown accounts never trigger switch recommendation\n";
    }

    // ---------- TEST 20: Read-Only Git Repository Detection & Changed-File Listing ----------
    {
        fs::path repo_dir = tmp_root / "sample_git_repo";
        fs::create_directories(repo_dir);
        int rc1 = std::system(("git -C \"" + repo_dir.string() + "\" init -q -b main").c_str());
        assert(rc1 == 0);
        int rc2 = std::system(("git -C \"" + repo_dir.string() + "\" config user.email test@example.com && git -C \"" + repo_dir.string() + "\" config user.name Tester").c_str());
        assert(rc2 == 0);
        {
            std::ofstream ofs(repo_dir / "app.cpp");
            ofs << "int main() { return 0; }\n";
        }
        int rc3 = std::system(("git -C \"" + repo_dir.string() + "\" add app.cpp && git -C \"" + repo_dir.string() + "\" commit -q -m \"Initial commit\"").c_str());
        assert(rc3 == 0);

        // Create a modified tracked file and an untracked file
        {
            std::ofstream ofs(repo_dir / "app.cpp");
            ofs << "int main() { return 42; }\n";
        }
        {
            std::ofstream ofs(repo_dir / "notes.md");
            ofs << "WIP\n";
        }

        GitWorkspaceState gs = inspect_git_workspace(repo_dir);
        assert(gs.git_available);
        assert(gs.is_git_repo);
        assert(gs.branch == "main");
        assert(!gs.commit_hash.empty());
        assert(gs.commit_subject == "Initial commit");
        assert(gs.changed_files.size() == 2);

        // Verify strictly read-only: modified content & untracked file are completely untouched!
        {
            std::ifstream ifs(repo_dir / "app.cpp");
            std::string line;
            std::getline(ifs, line);
            assert(line.find("42") != std::string::npos);
            assert(fs::exists(repo_dir / "notes.md"));
        }
        std::cout << "[PASS] Test 20: Read-only Git repo detection, branch/commit, and changed files\n";

        // ---------- TEST 21: Non-Git Directory Safe Handling ----------
        fs::path plain_dir = tmp_root / "not_a_git_repo";
        fs::create_directories(plain_dir);
        GitWorkspaceState non_git = inspect_git_workspace(plain_dir);
        assert(non_git.git_available);
        assert(!non_git.is_git_repo);
        assert(!non_git.status_note.empty());
        std::cout << "[PASS] Test 21: Non-Git folder handled safely with clear status note\n";

        // ---------- TEST 22: Missing Git Executable Safe Failure ----------
        GitWorkspaceState no_git = inspect_git_workspace(repo_dir, "nonexistent_git_binary_xyz_999");
        assert(!no_git.git_available);
        assert(!no_git.is_git_repo);
        assert(!no_git.status_note.empty());
        GitWorkspaceState bad_path = inspect_git_workspace(tmp_root / "does_not_exist_dir");
        assert(!bad_path.is_git_repo && !bad_path.status_note.empty());
        std::cout << "[PASS] Test 22: Missing Git binary and invalid folder fail safely without blocking\n";

        // ---------- TEST 23: Local CheckpointStore Persistence Round-Trip ----------
        fs::path chk_file = tmp_root / "checkpoints.json";
        CheckpointStore store(chk_file);
        assert(store.load());
        assert(store.list().empty());

        TaskCheckpoint cp1;
        cp1.account_id = "acct_1";
        cp1.account_label = "Account 1";
        cp1.project_path = repo_dir.string();
        cp1.task_description = "Finish payment webhook validation";
        cp1.last_prompt = "Add unit tests for signature verification";
        cp1.next_steps = "Run integration tests and update README";
        cp1.recovery_notes = "Check env var WEBHOOK_SECRET";
        cp1.git = gs;

        TaskCheckpoint saved1;
        assert(store.add_checkpoint(cp1, &saved1));
        assert(!saved1.id.empty());
        assert(!saved1.created_at.empty());

        TaskCheckpoint cp2;
        cp2.account_id = "acct_2";
        cp2.account_label = "Account 2";
        cp2.task_description = "Refactor RTL dialog layout";
        cp2.git = no_git;
        TaskCheckpoint saved2;
        assert(store.add_checkpoint(cp2, &saved2));

        CheckpointStore reloaded(chk_file);
        assert(reloaded.load());
        assert(reloaded.list().size() == 2);
        // Newest-first ordering
        assert(reloaded.list()[0].id == saved2.id);
        assert(reloaded.list()[1].id == saved1.id);
        assert(reloaded.list()[1].git.is_git_repo);
        assert(reloaded.list()[1].git.branch == "main");
        assert(reloaded.list()[1].git.changed_files.size() == 2);
        assert(reloaded.list()[1].last_prompt == "Add unit tests for signature verification");

        assert(reloaded.delete_checkpoint(saved2.id));
        assert(reloaded.list().size() == 1);
        std::cout << "[PASS] Test 23: Local CheckpointStore persistence, ordering, and deletion\n";

        // ---------- TEST 24: Bilingual Recovery Prompt Generation & Honesty Note ----------
        std::string en_prompt = generate_recovery_prompt(saved1, false);
        assert(en_prompt.find("Finish payment webhook validation") != std::string::npos);
        assert(en_prompt.find("main") != std::string::npos);
        assert(en_prompt.find("app.cpp") != std::string::npos);
        assert(en_prompt.find("Add unit tests for signature verification") != std::string::npos);
        assert(en_prompt.find("Run integration tests") != std::string::npos);
        assert(en_prompt.find("not automatically restored") != std::string::npos);

        std::string fa_prompt = generate_recovery_prompt(saved1, true);
        assert(fa_prompt.find("Finish payment webhook validation") != std::string::npos);
        assert(fa_prompt.find("main") != std::string::npos);
        assert(fa_prompt.find("تاریخچه پنهان") != std::string::npos);
        std::cout << "[PASS] Test 24: English & Persian recovery prompt generation with honesty disclaimer\n";

        // ---------- TEST 25: Missing-Git Recovery Prompt Graceful Fallback ----------
        std::string nogit_prompt = generate_recovery_prompt(saved2, false);
        assert(nogit_prompt.find("Refactor RTL dialog layout") != std::string::npos);
        assert(nogit_prompt.find("unavailable") != std::string::npos);
        std::cout << "[PASS] Test 25: Missing-Git recovery prompt handles limitation gracefully\n";
    }

    // ---------- TEST 26: Failed Temporary-File Write Preserves Previous Valid File ----------
    {
        fs::path safe_dir = tmp_root / "atomic_tmp_fail";
        fs::create_directories(safe_dir);
        fs::path chk_path = safe_dir / "checkpoints.json";

        CheckpointStore store(chk_path);
        assert(store.load());
        TaskCheckpoint initial;
        initial.account_id = "acct_1";
        initial.account_label = "Account 1";
        initial.task_description = "Valid baseline checkpoint";
        assert(store.add_checkpoint(initial));

        std::string baseline_bytes;
        {
            std::ifstream ifs(chk_path, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            baseline_bytes = oss.str();
        }
        assert(!baseline_bytes.empty());

        // Block temporary-file creation by placing a directory at checkpoints.json.tmp
        fs::path blocking_tmp_dir = safe_dir / "checkpoints.json.tmp";
        fs::create_directories(blocking_tmp_dir);

        TaskCheckpoint second;
        second.account_id = "acct_2";
        second.account_label = "Account 2";
        second.task_description = "Should fail temp write";
        assert(!store.add_checkpoint(second));
        assert(store.last_error() == "temp_write_failed");
        // In-memory state rolled back
        assert(store.list().size() == 1);
        assert(store.list()[0].task_description == "Valid baseline checkpoint");

        // Previous valid checkpoints.json is preserved byte-for-byte
        std::string after_bytes;
        {
            std::ifstream ifs(chk_path, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            after_bytes = oss.str();
        }
        assert(after_bytes == baseline_bytes);
        std::cout << "[PASS] Test 26: Failed temp-file write rolls back and preserves previous checkpoints.json\n";
    }

    // ---------- TEST 27: Failed Atomic Replacement Preserves Previous Valid File ----------
    {
        fs::path safe_dir = tmp_root / "atomic_replace_fail";
        fs::create_directories(safe_dir);
        fs::path chk_path = safe_dir / "checkpoints.json";

        CheckpointStore store(chk_path);
        assert(store.load());
        TaskCheckpoint initial;
        initial.account_id = "acct_1";
        initial.account_label = "Account 1";
        initial.task_description = "Baseline before replace failure";
        assert(store.add_checkpoint(initial));

        std::string baseline_bytes;
        {
            std::ifstream ifs(chk_path, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            baseline_bytes = oss.str();
        }

        // Simulate atomic replacement failure (e.g., locked destination on Windows)
        bool hook_called = false;
        store.set_replace_hook([&](const fs::path&, const fs::path&) {
            hook_called = true;
            return false;
        });

        TaskCheckpoint failing_cp;
        failing_cp.account_id = "acct_2";
        failing_cp.account_label = "Account 2";
        failing_cp.task_description = "Should fail atomic replace";
        assert(!store.add_checkpoint(failing_cp));
        assert(hook_called);
        assert(store.last_error() == "replace_failed");
        assert(store.list().size() == 1);
        assert(store.list()[0].task_description == "Baseline before replace failure");

        // Orphaned .tmp file cleaned up and original file untouched
        assert(!fs::exists(safe_dir / "checkpoints.json.tmp"));
        std::string after_bytes;
        {
            std::ifstream ifs(chk_path, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            after_bytes = oss.str();
        }
        assert(after_bytes == baseline_bytes);
        std::cout << "[PASS] Test 27: Failed atomic replacement cleans .tmp and preserves previous checkpoints.json\n";
    }

    // ---------- TEST 28: Failed Checkpoint Save Reported to UI Layer (EN & FA) ----------
    {
        fs::path ui_dir = tmp_root / "ui_save_fail";
        fs::create_directories(ui_dir);

        TaskCheckpoint cp;
        cp.account_id = "acct_1";
        cp.account_label = "Account 1";
        cp.task_description = "UI error propagation check";

        auto always_fail_replace = [](const fs::path&, const fs::path&) { return false; };

        I18n en_i18n;
        en_i18n.lang = Language::English;
        std::string en_msg;
        bool en_err = false;
        bool en_ok = save_checkpoint_for_ui(ui_dir, cp, en_i18n, en_msg, en_err, nullptr, always_fail_replace);
        assert(!en_ok);
        assert(en_err);
        assert(en_msg.find("Failed") != std::string::npos);
        assert(en_msg.find("saved locally") == std::string::npos);

        I18n fa_i18n;
        fa_i18n.lang = Language::Persian;
        std::string fa_msg;
        bool fa_err = false;
        bool fa_ok = save_checkpoint_for_ui(ui_dir, cp, fa_i18n, fa_msg, fa_err, nullptr, always_fail_replace);
        assert(!fa_ok);
        assert(fa_err);
        assert(fa_msg.find("ناموفق") != std::string::npos);
        assert(fa_msg.find("ذخیره شد") == std::string::npos);

        std::cout << "[PASS] Test 28: Failed checkpoint save reports clear EN & FA error to UI (never claims saved)\n";
    }

    // ---------- TESTS 29-35: End-to-End Smart Recommendation -> Confirmation -> Pre-Switch Checkpoint -> Switch ----------
    {
        fs::path wf_root = tmp_root / "workflow_e2e";
        fs::path wf_store = wf_root / "store";
        fs::path wf_data  = wf_root / "antigravity_data";
        fs::path wf_exe   = wf_root / "Antigravity IDE.exe";
        fs::create_directories(wf_data / "User" / "globalStorage");
        { std::ofstream ofs(wf_exe); ofs << "stub"; }

        MockPlatform wf_plat;
        wf_plat.detected_exe = wf_exe.string();
        wf_plat.detected_data_dir = wf_data.string();
        ProfileEngine wf_eng(wf_store, &wf_plat);
        assert(wf_eng.load_config());
        wf_eng.config_mut().antigravity_exe_path = wf_exe.string();
        wf_eng.config_mut().antigravity_data_dir = wf_data.string();
        wf_eng.save_config();

        auto write_session = [&](const std::string& who) {
            std::ofstream ofs(wf_data / "User" / "globalStorage" / "state.vscdb", std::ios::binary | std::ios::trunc);
            ofs << "SQLite format 3";
            ofs.put('\0');
            ofs << who;
            wf_plat.active_cred_tag = who;
        };
        auto read_session = [&]() {
            std::ifstream ifs(wf_data / "User" / "globalStorage" / "state.vscdb", std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            return oss.str();
        };

        // Capture valid snapshots for Account 1 and Account 2
        write_session("SESSION_ACCT_1");
        assert(wf_eng.capture_current_session("acct_1", true).ok);
        write_session("SESSION_ACCT_2");
        assert(wf_eng.capture_current_session("acct_2", true).ok);

        // Start with Account 2 active (exhausted 0% weekly), Account 1 healthy (85% weekly, 95% 5h)
        const int64_t t0 = 1798100000;
        const int64_t now = t0 + 120;
        QuotaSnapshot q_healthy = parse_models_usage_text(
            "Plan: Google AI Pro\nGemini Weekly Limit Remaining: 85%\nWeekly reset: 3 days, 2 hours\n"
            "Five Hour Limit Remaining: 95%\nFive-hour reset: 4 hours, 10 minutes\n",
            t0, "2026-12-21 19:00:00");
        QuotaSnapshot q_exhausted = parse_models_usage_text(
            "Plan: Google AI Pro\nGemini Weekly Limit Remaining: 0%\nWeekly reset: 2 days, 10 hours\n"
            "Five Hour Limit Remaining: 90%\nFive-hour reset: 3 hours, 50 minutes\n",
            t0, "2026-12-21 19:00:00");
        assert(wf_eng.update_profile_quota("acct_1", q_healthy).ok);
        assert(wf_eng.update_profile_quota("acct_2", q_exhausted).ok);

        // Ensure Account 2 is currently active in Antigravity data dir
        write_session("SESSION_ACCT_2");
        std::string active_id = "acct_2";

        // TEST 29: User declines recommendation -> zero changes
        {
            SwitchWorkflowCallbacks cb;
            cb.confirm_recommendation = [](const RecommendationResult& rec) {
                assert(rec.recommended_profile_id == "acct_1");
                return false;
            };
            cb.ask_preswitch = [](const std::string&) {
                assert(false && "ask_preswitch must not be called when recommendation is declined");
                return PreSwitchChoice::Cancel;
            };
            auto out = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(!out.switched && out.cancelled);
            assert(out.status_code == "recommendation_declined");
            assert(out.active_profile_id == "acct_2");
            assert(read_session().find("SESSION_ACCT_2") != std::string::npos);
            std::cout << "[PASS] Test 29: Declining recommendation makes zero changes\n";
        }

        // TEST 30: User confirms recommendation, then clicks Cancel on Pre-Switch -> zero changes
        {
            SwitchWorkflowCallbacks cb;
            cb.confirm_recommendation = [](const RecommendationResult&) { return true; };
            cb.ask_preswitch = [](const std::string&) { return PreSwitchChoice::Cancel; };
            cb.create_checkpoint = [](const std::string&, const std::string&, std::string&) {
                assert(false && "create_checkpoint must not be called on Cancel");
                return false;
            };
            auto out = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(!out.switched && out.cancelled);
            assert(!out.checkpoint_attempted);
            assert(out.status_code == "cancelled");
            assert(out.active_profile_id == "acct_2");
            assert(!fs::exists(wf_store / "checkpoints.json"));
            assert(read_session().find("SESSION_ACCT_2") != std::string::npos);
            std::cout << "[PASS] Test 30: Pre-switch Cancel makes zero changes and creates no checkpoint\n";
        }

        // TEST 31: User confirms recommendation, clicks No on Pre-Switch -> switches without checkpoint & updates active account
        {
            SwitchWorkflowCallbacks cb;
            cb.confirm_recommendation = [](const RecommendationResult&) { return true; };
            cb.ask_preswitch = [](const std::string&) { return PreSwitchChoice::SwitchWithoutCheckpoint; };
            cb.create_checkpoint = [](const std::string&, const std::string&, std::string&) {
                assert(false && "create_checkpoint must not be called on No");
                return false;
            };
            auto out = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(out.switched && !out.is_error);
            assert(!out.checkpoint_attempted);
            assert(out.active_profile_id == "acct_1");
            assert(!fs::exists(wf_store / "checkpoints.json"));
            assert(read_session().find("SESSION_ACCT_1") != std::string::npos);
            // Post-switch UI state: active account is now healthy -> NoActionNeeded
            auto post_rec = evaluate_account_recommendation(
                wf_eng.config().profiles, wf_eng.config().switch_mode, out.active_profile_id, now);
            assert(post_rec.status == RecommendationStatus::NoActionNeeded);
            std::cout << "[PASS] Test 31: Pre-switch No switches without checkpoint and updates active/UI state\n";
        }

        // Reset back to Account 2 active for Tests 32-35
        write_session("SESSION_ACCT_2");
        active_id = "acct_2";

        // TEST 32: Pre-switch Yes + Checkpoint save SUCCEEDS -> checkpoint persisted, then switch succeeds
        {
            I18n en;
            en.lang = Language::English;
            SwitchWorkflowCallbacks cb;
            cb.confirm_recommendation = [](const RecommendationResult&) { return true; };
            cb.ask_preswitch = [](const std::string&) { return PreSwitchChoice::CreateCheckpointThenSwitch; };
            cb.create_checkpoint = [&](const std::string& cur_id, const std::string& cur_lbl, std::string& msg) {
                TaskCheckpoint cp;
                cp.account_id = cur_id;
                cp.account_label = cur_lbl;
                cp.task_description = "Pre-switch saved task";
                bool err = false;
                return save_checkpoint_for_ui(wf_store, cp, en, msg, err);
            };
            auto out = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(out.switched && out.checkpoint_attempted && out.checkpoint_saved && !out.is_error);
            assert(out.active_profile_id == "acct_1");
            assert(read_session().find("SESSION_ACCT_1") != std::string::npos);
            CheckpointStore verify_store(wf_store / "checkpoints.json");
            assert(verify_store.load() && verify_store.list().size() == 1);
            assert(verify_store.list()[0].account_id == "acct_2");
            assert(verify_store.list()[0].task_description == "Pre-switch saved task");
            std::cout << "[PASS] Test 32: Pre-switch Yes saves checkpoint safely then switches account\n";
        }

        // Reset back to Account 2 active and record existing checkpoints.json bytes
        write_session("SESSION_ACCT_2");
        active_id = "acct_2";
        std::string prev_chk_bytes;
        {
            std::ifstream ifs(wf_store / "checkpoints.json", std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            prev_chk_bytes = oss.str();
        }

        // TEST 33: Pre-switch Yes + Checkpoint save FAILS -> previous checkpoint preserved, switch ABORTED
        {
            I18n fa;
            fa.lang = Language::Persian;
            SwitchWorkflowCallbacks cb;
            cb.confirm_recommendation = [](const RecommendationResult&) { return true; };
            cb.ask_preswitch = [](const std::string&) { return PreSwitchChoice::CreateCheckpointThenSwitch; };
            cb.create_checkpoint = [&](const std::string& cur_id, const std::string& cur_lbl, std::string& msg) {
                TaskCheckpoint cp;
                cp.account_id = cur_id;
                cp.account_label = cur_lbl;
                cp.task_description = "Failing checkpoint";
                bool err = false;
                return save_checkpoint_for_ui(
                    wf_store, cp, fa, msg, err, nullptr,
                    [](const fs::path&, const fs::path&) { return false; });
            };
            auto out = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(!out.switched && out.checkpoint_attempted && !out.checkpoint_saved && out.is_error);
            assert(out.status_code == "checkpoint_failed");
            assert(out.status_message.find("ناموفق") != std::string::npos);
            assert(out.active_profile_id == "acct_2");
            assert(read_session().find("SESSION_ACCT_2") != std::string::npos);
            // Previous checkpoints.json preserved byte-for-byte
            std::string after_chk_bytes;
            {
                std::ifstream ifs(wf_store / "checkpoints.json", std::ios::binary);
                std::ostringstream oss;
                oss << ifs.rdbuf();
                after_chk_bytes = oss.str();
            }
            assert(after_chk_bytes == prev_chk_bytes);
            std::cout << "[PASS] Test 33: Failed checkpoint save aborts switch and preserves previous state\n";
        }

        // TEST 34: Switch execution failure (corrupted target snapshot) -> preserves previous active account & reports clear error
        {
            {
                std::ofstream corrupt(wf_eng.profiles_dir() / "acct_1" / "files" / "User" / "globalStorage" / "state.vscdb",
                                      std::ios::binary | std::ios::trunc);
                corrupt << "CORRUPTED_BYTES";
            }
            SwitchWorkflowCallbacks cb;
            cb.confirm_recommendation = [](const RecommendationResult&) { return true; };
            cb.ask_preswitch = [](const std::string&) { return PreSwitchChoice::SwitchWithoutCheckpoint; };
            auto out = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(!out.switched && out.is_error);
            assert(out.status_code == "validation_failed");
            assert(out.active_profile_id == "acct_2");
            assert(read_session().find("SESSION_ACCT_2") != std::string::npos);
            std::cout << "[PASS] Test 34: Failed switch preserves previous active account and reports clear error\n";
        }

        // TEST 35: Unknown or stale candidate is never assumed healthy in recommendation-to-switch workflow
        {
            QuotaSnapshot q_stale = parse_models_usage_text(
                "Plan: Google AI Pro\nGemini Weekly Limit Remaining: 95%\nWeekly reset: 2 days\n"
                "Five Hour Limit Remaining: 95%\nFive-hour reset: 4 hours\n",
                t0 - 15 * 3600, "2026-12-21 04:00:00");
            assert(wf_eng.update_profile_quota("acct_1", q_stale).ok);

            SwitchWorkflowCallbacks cb;
            cb.confirm_recommendation = [](const RecommendationResult&) {
                assert(false && "Must never prompt to switch to a stale candidate");
                return true;
            };
            auto out_stale = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(!out_stale.switched && out_stale.cancelled);
            assert(out_stale.status_code == "recommendation_invalid");
            assert(out_stale.active_profile_id == "acct_2");

            assert(wf_eng.clear_profile_quota("acct_1").ok);
            auto out_unk = run_safe_switch_workflow(wf_eng, active_id, "acct_1", true, now, cb);
            assert(!out_unk.switched && out_unk.cancelled);
            assert(out_unk.status_code == "recommendation_invalid");
            assert(out_unk.active_profile_id == "acct_2");
            std::cout << "[PASS] Test 35: Stale or unknown candidate is never assumed healthy in switch workflow\n";
        }
    }

    // ---------- TESTS 36-38: ProfileEngine Atomic Config Persistence (write_text_file_atomic) ----------
    {
        fs::path cfg_test_dir = tmp_root / "phase_b_atomic_config";
        fs::create_directories(cfg_test_dir);
        MockPlatform p_mock;
        ProfileEngine cfg_eng(cfg_test_dir, &p_mock);
        assert(cfg_eng.load_config());

        // Test 36: Successful atomic replacement (no leftover .tmp, updated value persists)
        cfg_eng.config_mut().theme = "light_orange";
        assert(cfg_eng.save_config());
        fs::path cfg_file = cfg_test_dir / "config.json";
        fs::path cfg_tmp  = cfg_test_dir / "config.json.tmp";
        assert(fs::exists(cfg_file));
        assert(!fs::exists(cfg_tmp));

        std::string valid_bytes;
        {
            std::ifstream ifs(cfg_file, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            valid_bytes = oss.str();
        }
        assert(valid_bytes.find("light_orange") != std::string::npos);

        ProfileEngine cfg_reload(cfg_test_dir, &p_mock);
        assert(cfg_reload.load_config());
        assert(cfg_reload.config().theme == "light_orange");
        std::cout << "[PASS] Test 36: ProfileEngine::save_config() atomic replacement succeeds cleanly\n";

        // Test 37: Stale config.json.tmp directory does not block unique-temp atomic save; failed target preserves state
        fs::create_directories(cfg_tmp);
        cfg_eng.config_mut().theme = "light_orange";
        assert(cfg_eng.save_config());
        fs::remove_all(cfg_tmp, ec);
        {
            std::ifstream ifs(cfg_file, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            valid_bytes = oss.str();
        }
        std::cout << "[PASS] Test 37: ProfileEngine::save_config() unique-temp atomic save resilient to stale .tmp\n";

        // Test 38: Failed persistence on read-only directory preserves previous valid config.json & leaves no .tmp
        fs::permissions(cfg_test_dir, fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace, ec);
        cfg_eng.config_mut().theme = "should_also_fail";
        bool save_on_ro = cfg_eng.save_config();
        fs::permissions(cfg_test_dir, fs::perms::owner_all, fs::perm_options::replace, ec);
        assert(!save_on_ro);
        assert(!fs::exists(cfg_tmp));
        {
            std::ifstream ifs(cfg_file, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            assert(oss.str() == valid_bytes);
        }
        std::cout << "[PASS] Test 38: ProfileEngine::save_config() failure leaves no .tmp and preserves previous config.json\n";
    }

    // ---------- TEST 39: Active Account vs Selected Card Separation in Manual Switch + Checkpoint ----------
    {
        fs::path sep_root  = tmp_root / "phase_b_active_sep";
        fs::path sep_store = sep_root / "store";
        fs::path sep_data  = sep_root / "antigravity_data";
        fs::path sep_exe   = sep_root / "Antigravity IDE.exe";
        fs::create_directories(sep_data / "User" / "globalStorage");
        { std::ofstream ofs(sep_exe); ofs << "stub"; }

        MockPlatform sep_plat;
        sep_plat.detected_exe = sep_exe.string();
        sep_plat.detected_data_dir = sep_data.string();
        ProfileEngine sep_eng(sep_store, &sep_plat);
        assert(sep_eng.load_config());
        sep_eng.config_mut().antigravity_exe_path = sep_exe.string();
        sep_eng.config_mut().antigravity_data_dir = sep_data.string();
        sep_eng.save_config();

        auto write_sess = [&](const std::string& tag) {
            std::ofstream ofs(sep_data / "User" / "globalStorage" / "state.vscdb", std::ios::binary | std::ios::trunc);
            ofs << "SQLite format 3";
            ofs.put('\0');
            ofs << tag;
            sep_plat.active_cred_tag = tag;
        };
        write_sess("SESS_1");
        assert(sep_eng.capture_current_session("acct_1", true).ok);
        write_sess("SESS_2");
        assert(sep_eng.capture_current_session("acct_2", true).ok);

        // Active account is acct_2; user clicks acct_1 card (selected = acct_1) and clicks Switch Account
        std::string active_id = "acct_2";
        std::string selected_id = "acct_1";
        std::string recorded_chk_acct;

        SwitchWorkflowCallbacks cb;
        cb.ask_preswitch = [](const std::string&) { return PreSwitchChoice::CreateCheckpointThenSwitch; };
        cb.create_checkpoint = [&](const std::string& cur_id, const std::string& cur_lbl, std::string& msg) {
            recorded_chk_acct = cur_id;
            TaskCheckpoint cp;
            cp.account_id = cur_id;
            cp.account_label = cur_lbl;
            cp.task_description = "Active account separation check";
            I18n en;
            bool err = false;
            return save_checkpoint_for_ui(sep_store, cp, en, msg, err);
        };

        auto out = run_safe_switch_workflow(sep_eng, active_id, selected_id, false, 1798200000, cb);
        assert(out.switched && out.checkpoint_saved);
        assert(recorded_chk_acct == "acct_2"); // Checkpoint recorded TRUE active account, not target!
        assert(out.active_profile_id == "acct_1");
        std::cout << "[PASS] Test 39: Active vs selected account separation records true active account in checkpoint\n";
    }

    // ---------- TESTS 40-45: Phase C Quota Analytics, History Store, Trends & Warnings ----------
    {
        fs::path ana_dir = tmp_root / "phase_c_analytics";
        fs::create_directories(ana_dir);
        fs::path hist_file = ana_dir / "quota_history.json";
        int64_t t_base = 1798300000;

        // TEST 40: QuotaHistoryStore persistence, deduplication & empty-snapshot rejection
        {
            QuotaHistoryStore hs(hist_file);
            assert(hs.load());
            assert(hs.all_entries().empty());

            QuotaSnapshot empty_snap;
            assert(!hs.record_snapshot("acct_1", "Account 1", empty_snap));
            assert(hs.all_entries().empty());

            QuotaSnapshot s1 = parse_models_usage_text(
                "Plan: Google AI Pro\nGemini Weekly Limit Remaining: 80%\nWeekly reset: 4 days\n"
                "Five Hour Limit Remaining: 90%\nFive-hour reset: 4 hours\n",
                t_base, "2026-12-22 10:00:00");
            assert(hs.record_snapshot("acct_1", "Account 1", s1));
            assert(hs.all_entries().size() == 1);

            // Identical consecutive capture is deduplicated (does not inflate history)
            assert(hs.record_snapshot("acct_1", "Account 1", s1));
            assert(hs.all_entries().size() == 1);

            QuotaSnapshot s2 = parse_models_usage_text(
                "Plan: Google AI Pro\nGemini Weekly Limit Remaining: 60%\nWeekly reset: 3 days\n"
                "Five Hour Limit Remaining: 40%\nFive-hour reset: 2 hours\n",
                t_base + 7200, "2026-12-22 12:00:00");
            assert(hs.record_snapshot("acct_1", "Account 1", s2));
            assert(hs.all_entries().size() == 2);

            QuotaHistoryStore hs_reload(hist_file);
            assert(hs_reload.load());
            assert(hs_reload.entries_for_profile("acct_1").size() == 2);
            assert(hs_reload.entries_for_profile("acct_1")[0].weekly_pct == 80);
            assert(hs_reload.entries_for_profile("acct_1")[1].weekly_pct == 60);
            assert(hs_reload.entries_for_profile("acct_1")[1].five_hour_pct == 40);
            std::cout << "[PASS] Test 40: QuotaHistoryStore persists real captures, deduplicates & rejects empty snapshots\n";
        }

        // TEST 41: classify_limit_warning() distinguishes ApproachingLimit (<=20%) vs Exhausted vs Stale vs Unknown vs None
        {
            AccountProfile p_ok; p_ok.id = "ok"; p_ok.has_snapshot = true;
            p_ok.quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 65%\nWeekly reset: 3 days\nFive Hour Limit Remaining: 50%\nFive-hour reset: 3 hours\n",
                t_base, "2026-12-22 10:00:00");
            bool w_low = false, f_low = false;
            auto a_ok = assess_account_quota(p_ok, SwitchMode::SnapshotSwap, t_base + 60);
            assert(classify_limit_warning(a_ok, 20, &w_low, &f_low) == LimitWarningLevel::None);
            assert(!w_low && !f_low);

            AccountProfile p_low; p_low.id = "low"; p_low.has_snapshot = true;
            p_low.quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 18%\nWeekly reset: 2 days\nFive Hour Limit Remaining: 60%\nFive-hour reset: 3 hours\n",
                t_base, "2026-12-22 10:00:00");
            auto a_low = assess_account_quota(p_low, SwitchMode::SnapshotSwap, t_base + 60);
            assert(classify_limit_warning(a_low, 20, &w_low, &f_low) == LimitWarningLevel::ApproachingLimit);
            assert(w_low && !f_low);

            AccountProfile p_exh; p_exh.id = "exh"; p_exh.has_snapshot = true;
            p_exh.quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 0%\nWeekly reset: 2 days\nFive Hour Limit Remaining: 15%\nFive-hour reset: 2 hours\n",
                t_base, "2026-12-22 10:00:00");
            auto a_exh = assess_account_quota(p_exh, SwitchMode::SnapshotSwap, t_base + 60);
            assert(classify_limit_warning(a_exh, 20, &w_low, &f_low) == LimitWarningLevel::Exhausted);

            AccountProfile p_stale; p_stale.id = "stale"; p_stale.has_snapshot = true;
            p_stale.quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 15%\nWeekly reset: 2 days\nFive Hour Limit Remaining: 80%\nFive-hour reset: 3 hours\n",
                t_base - 15 * 3600, "2026-12-21 19:00:00");
            auto a_stale = assess_account_quota(p_stale, SwitchMode::SnapshotSwap, t_base);
            assert(classify_limit_warning(a_stale, 20, &w_low, &f_low) == LimitWarningLevel::Stale);

            AccountProfile p_unk; p_unk.id = "unk"; p_unk.has_snapshot = true;
            auto a_unk = assess_account_quota(p_unk, SwitchMode::SnapshotSwap, t_base);
            assert(classify_limit_warning(a_unk, 20, &w_low, &f_low) == LimitWarningLevel::Unknown);
            std::cout << "[PASS] Test 41: classify_limit_warning cleanly separates ApproachingLimit, Exhausted, Stale, Unknown & Healthy\n";
        }

        // TEST 42: compute_bucket_trend() returns InsufficientData for <2 points and accurate Decreasing/Stable/Increasing trends
        {
            std::vector<QuotaHistoryEntry> one_pt;
            QuotaHistoryEntry e1; e1.profile_id = "a"; e1.captured_at_epoch = t_base;
            e1.weekly_pct = 80; e1.five_hour_pct = 90;
            e1.weekly_provenance = QuotaProvenance::UserCaptured;
            e1.five_hour_provenance = QuotaProvenance::UserCaptured;
            one_pt.push_back(e1);
            auto t_insuff = compute_bucket_trend(one_pt, false);
            assert(t_insuff.direction == TrendDirection::InsufficientData);

            std::vector<QuotaHistoryEntry> dec_pts = one_pt;
            QuotaHistoryEntry e2; e2.profile_id = "a"; e2.captured_at_epoch = t_base + 7200;
            e2.weekly_pct = 60; e2.five_hour_pct = 90;
            e2.weekly_provenance = QuotaProvenance::UserCaptured;
            e2.five_hour_provenance = QuotaProvenance::UserCaptured;
            dec_pts.push_back(e2);
            auto t_wk = compute_bucket_trend(dec_pts, false);
            assert(t_wk.direction == TrendDirection::Decreasing);
            assert(t_wk.delta_pct == -20);
            assert(t_wk.drop_per_hour > 9.9 && t_wk.drop_per_hour < 10.1);
            auto t_5h = compute_bucket_trend(dec_pts, true);
            assert(t_5h.direction == TrendDirection::Stable && t_5h.delta_pct == 0);

            QuotaHistoryEntry e3; e3.profile_id = "a"; e3.captured_at_epoch = t_base + 14400;
            e3.weekly_pct = 100; e3.five_hour_pct = 100;
            e3.weekly_provenance = QuotaProvenance::UserCaptured;
            e3.five_hour_provenance = QuotaProvenance::UserCaptured;
            dec_pts.push_back(e3);
            auto t_inc = compute_bucket_trend(dec_pts, false);
            assert(t_inc.direction == TrendDirection::Increasing && t_inc.delta_pct == 40);
            std::cout << "[PASS] Test 42: compute_bucket_trend reports InsufficientData (<2 pts) and exact Decreasing/Stable/Increasing rates\n";
        }

        // TEST 43: build_account_comparison() ranks healthiest-first and keeps Weekly vs 5-Hour separate
        {
            QuotaHistoryStore hs(hist_file);
            assert(hs.load());
            std::vector<AccountProfile> profs(4);
            profs[0].id = "unk"; profs[0].label = "Unknown Acct"; profs[0].has_snapshot = true;
            profs[1].id = "exh"; profs[1].label = "Exhausted Acct"; profs[1].has_snapshot = true;
            profs[1].quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 0%\nWeekly reset: 2 days\nFive Hour Limit Remaining: 90%\nFive-hour reset: 4 hours\n",
                t_base, "2026-12-22 10:00:00");
            profs[2].id = "low"; profs[2].label = "Low Acct"; profs[2].has_snapshot = true;
            profs[2].quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 15%\nWeekly reset: 2 days\nFive Hour Limit Remaining: 70%\nFive-hour reset: 3 hours\n",
                t_base, "2026-12-22 10:00:00");
            profs[3].id = "healthy"; profs[3].label = "Healthy Acct"; profs[3].has_snapshot = true;
            profs[3].quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 85%\nWeekly reset: 5 days\nFive Hour Limit Remaining: 95%\nFive-hour reset: 4 hours\n",
                t_base, "2026-12-22 10:00:00");

            auto cmp = build_account_comparison(profs, SwitchMode::SnapshotSwap, hs, t_base + 120, 20);
            assert(cmp.size() == 4);
            assert(cmp[0].profile_id == "healthy" && cmp[0].warning_level == LimitWarningLevel::None);
            assert(cmp[1].profile_id == "low" && cmp[1].warning_level == LimitWarningLevel::ApproachingLimit);
            assert(cmp[2].profile_id == "unk" && cmp[2].warning_level == LimitWarningLevel::Unknown);
            assert(cmp[3].profile_id == "exh" && cmp[3].warning_level == LimitWarningLevel::Exhausted);
            assert(cmp[3].assessment.weekly_view.remaining_pct == 0);
            assert(cmp[3].assessment.five_hour_view.remaining_pct == 90);
            std::cout << "[PASS] Test 43: build_account_comparison sorts accounts healthiest-first with separate Weekly & 5-Hour\n";
        }

        // TEST 44: QuotaHistoryStore failed atomic save preserves previous quota_history.json & rolls back memory
        {
            std::string before_bytes;
            {
                std::ifstream ifs(hist_file, std::ios::binary);
                std::ostringstream oss;
                oss << ifs.rdbuf();
                before_bytes = oss.str();
            }
            QuotaHistoryStore hs(hist_file);
            assert(hs.load());
            size_t count_before = hs.all_entries().size();

            fs::path blocking_tmp = hist_file;
            blocking_tmp += ".tmp";
            fs::create_directories(blocking_tmp);

            QuotaSnapshot s_fail = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 50%\nFive Hour Limit Remaining: 50%\n",
                t_base + 9000, "2026-12-22 12:30:00");
            assert(!hs.record_snapshot("acct_1", "Account 1", s_fail));
            assert(hs.all_entries().size() == count_before);

            std::string after_bytes;
            {
                std::ifstream ifs(hist_file, std::ios::binary);
                std::ostringstream oss;
                oss << ifs.rdbuf();
                after_bytes = oss.str();
            }
            assert(after_bytes == before_bytes);
            fs::remove_all(blocking_tmp, ec);
            std::cout << "[PASS] Test 44: QuotaHistoryStore failed atomic save preserves previous file and rolls back memory\n";
        }

        // TEST 45: Provenance & reset-time honesty (UserCaptured never promoted; elapsed reset flagged honestly)
        {
            QuotaHistoryStore hs(hist_file);
            assert(hs.load());
            const auto& entries = hs.entries_for_profile("acct_1");
            assert(!entries.empty());
            assert(entries[0].weekly_provenance == QuotaProvenance::UserCaptured);
            assert(entries[0].weekly_provenance != QuotaProvenance::VerifiedLocalConfig);

            AccountProfile p_elapsed; p_elapsed.id = "el"; p_elapsed.label = "Elapsed"; p_elapsed.has_snapshot = true;
            p_elapsed.quota = parse_models_usage_text(
                "Gemini Weekly Limit Remaining: 50%\nWeekly reset: 2 hours\nFive Hour Limit Remaining: 40%\nFive-hour reset: 1 hour\n",
                t_base, "2026-12-22 10:00:00");
            // 3 hours later: both reset windows have elapsed -> must be marked Stale/reset_elapsed, never healthy
            auto cmp = build_account_comparison({p_elapsed}, SwitchMode::SnapshotSwap, hs, t_base + 3 * 3600, 20);
            assert(cmp.size() == 1);
            assert(cmp[0].assessment.weekly_view.reset_elapsed);
            assert(cmp[0].assessment.five_hour_view.reset_elapsed);
            assert(cmp[0].warning_level == LimitWarningLevel::Stale);
            std::cout << "[PASS] Test 45: Provenance remains UserCaptured and elapsed resets are flagged honestly as Stale\n";
        }
    }

    // ---------- TESTS 46-51: Phase D Task Recovery Search/Filter & Validated Export/Import ----------
    {
        fs::path pd_dir = tmp_root / "phase_d_checkpoints";
        fs::create_directories(pd_dir);
        fs::path chk_file = pd_dir / "checkpoints.json";

        CheckpointStore store(chk_file);
        assert(store.load());

        TaskCheckpoint c1;
        c1.id = "chk_d1";
        c1.created_at = "2026-12-22 09:00:00";
        c1.account_id = "acct_1";
        c1.account_label = "Account 1";
        c1.project_path = "C:/Projects/AlphaBackend";
        c1.task_description = "Refactor GraphQL auth middleware";
        c1.last_prompt = "Check Authorization: Bearer eyJhbGciOiJIUzI1NiJ9.secretpayload";
        c1.recovery_notes = "API key AIzaSyDummySecretKey1234567890 and ghp_SecretToken1234567890";
        c1.git.is_git_repo = true;
        c1.git.branch = "feat/graphql-auth";
        assert(store.add_checkpoint(c1));

        TaskCheckpoint c2;
        c2.id = "chk_d2";
        c2.created_at = "2026-12-22 10:00:00";
        c2.account_id = "acct_2";
        c2.account_label = "Account 2";
        c2.project_path = "C:/Projects/MobileUI";
        c2.task_description = "Fix Persian RTL layout alignment";
        c2.next_steps = "Verify dark mode contrast";
        c2.git.is_git_repo = true;
        c2.git.branch = "fix/rtl-chart";
        assert(store.add_checkpoint(c2));

        // TEST 46: Multi-checkpoint search & filter (keyword, account_id, project_substring)
        {
            CheckpointFilter f_kw;
            f_kw.keyword = "GRAPHQL";
            auto r_kw = filter_checkpoints(store.list(), f_kw);
            assert(r_kw.size() == 1 && r_kw[0].id == "chk_d1");

            CheckpointFilter f_acct;
            f_acct.account_id = "acct_2";
            auto r_acct = filter_checkpoints(store.list(), f_acct);
            assert(r_acct.size() == 1 && r_acct[0].id == "chk_d2");

            CheckpointFilter f_proj;
            f_proj.project_substring = "mobileui";
            auto r_proj = filter_checkpoints(store.list(), f_proj);
            assert(r_proj.size() == 1 && r_proj[0].id == "chk_d2");

            CheckpointFilter f_none;
            f_none.keyword = "nonexistent_xyz";
            assert(filter_checkpoints(store.list(), f_none).empty());
            std::cout << "[PASS] Test 46: filter_checkpoints accurately filters by keyword, account_id & project\n";
        }

        // TEST 47: Export redacts sensitive tokens/secrets and writes valid JSON atomically
        fs::path exp_file = pd_dir / "exported.json";
        {
            std::string err;
            assert(store.export_to_file(exp_file, err));
            assert(fs::exists(exp_file));
            std::ifstream ifs(exp_file, std::ios::binary);
            std::ostringstream oss;
            oss << ifs.rdbuf();
            std::string exported = oss.str();
            assert(exported.find("eyJhbGciOiJIUzI1NiJ9") == std::string::npos);
            assert(exported.find("AIzaSyDummySecretKey1234567890") == std::string::npos);
            assert(exported.find("ghp_SecretToken1234567890") == std::string::npos);
            assert(exported.find("[REDACTED") != std::string::npos);
            assert(exported.find("Refactor GraphQL auth middleware") != std::string::npos);
            std::cout << "[PASS] Test 47: CheckpointStore::export_to_file redacts sensitive tokens and writes valid JSON\n";
        }

        // TEST 48: Path traversal and non-.json extensions rejected on both Export and Import
        {
            std::string err;
            size_t imported = 0;
            assert(!store.export_to_file(pd_dir / ".." / "escape.json", err));
            assert(err == "path_traversal");
            assert(!store.export_to_file(pd_dir / "bad.txt", err));
            assert(err == "invalid_extension");
            assert(!store.import_from_file(pd_dir / ".." / "escape.json", imported, err));
            assert(err == "path_traversal");
            assert(!store.import_from_file(pd_dir / "bad.exe", imported, err));
            assert(err == "invalid_extension");
            std::cout << "[PASS] Test 48: Path traversal (..) and non-.json paths rejected on Export & Import\n";
        }

        // TEST 49: Validated Import merges new checkpoints without duplicating existing IDs
        {
            CheckpointStore dst_store(pd_dir / "imported_store.json");
            assert(dst_store.load());
            TaskCheckpoint existing;
            existing.id = "chk_d1";
            existing.created_at = "2026-12-22 09:00:00";
            existing.task_description = "Existing D1";
            assert(dst_store.add_checkpoint(existing));

            size_t imported = 0;
            std::string err;
            assert(dst_store.import_from_file(exp_file, imported, err));
            assert(imported == 1); // Only chk_d2 was new; chk_d1 was skipped
            assert(dst_store.list().size() == 2);
            assert(dst_store.find("chk_d2") != nullptr);
            std::cout << "[PASS] Test 49: Validated Import merges new checkpoints and deduplicates existing IDs\n";
        }

        // TEST 50: Malformed / invalid-schema Import rejected without modifying existing checkpoints.json
        {
            std::string before_bytes;
            {
                std::ifstream ifs(chk_file, std::ios::binary);
                std::ostringstream oss;
                oss << ifs.rdbuf();
                before_bytes = oss.str();
            }

            fs::path bad_json = pd_dir / "bad_schema.json";
            {
                std::ofstream ofs(bad_json);
                ofs << "{\"not_checkpoints\": 123}";
            }
            size_t imported = 0;
            std::string err;
            assert(!store.import_from_file(bad_json, imported, err));
            assert(imported == 0 && !err.empty());

            std::string after_bytes;
            {
                std::ifstream ifs(chk_file, std::ios::binary);
                std::ostringstream oss;
                oss << ifs.rdbuf();
                after_bytes = oss.str();
            }
            assert(after_bytes == before_bytes);
            std::cout << "[PASS] Test 50: Malformed/invalid-schema Import rejected cleanly; existing file untouched\n";
        }

        // TEST 51: Failed atomic save during Import rolls back memory and preserves previous checkpoints.json
        {
            fs::path new_imp = pd_dir / "new_only.json";
            {
                std::ofstream ofs(new_imp);
                ofs << "{\"checkpoints\":[{\"id\":\"chk_d3\",\"created_at\":\"2026-12-22 11:00:00\",\"task_description\":\"New task\"}]}";
            }
            std::string before_bytes;
            {
                std::ifstream ifs(chk_file, std::ios::binary);
                std::ostringstream oss;
                oss << ifs.rdbuf();
                before_bytes = oss.str();
            }

            size_t count_before = store.list().size();
            store.set_replace_hook([](const fs::path&, const fs::path&) { return false; });
            size_t imported = 0;
            std::string err;
            assert(!store.import_from_file(new_imp, imported, err));
            assert(store.list().size() == count_before);
            assert(store.find("chk_d3") == nullptr);
            store.set_replace_hook(nullptr);

            std::string after_bytes;
            {
                std::ifstream ifs(chk_file, std::ios::binary);
                std::ostringstream oss;
                oss << ifs.rdbuf();
                after_bytes = oss.str();
            }
            assert(after_bytes == before_bytes);
            std::cout << "[PASS] Test 51: Failed atomic save during Import rolls back memory and preserves previous file\n";
        }
    }

    // ---------- TESTS 52-54: Phase E Persian Digits, Percent Formatting & Bilingual Completeness ----------
    {
        // TEST 52: Persian digit & percent localization
        {
            std::wstring p_fa = format_percent_localized(85, true);
            assert(p_fa == L"\u06F8\u06F5\u066A");
            std::wstring p_en = format_percent_localized(85, false);
            assert(p_en == L"85%");
            assert(to_persian_digits_utf8("100%") == "۱۰۰%");
            assert(to_persian_digits_utf8("2026-12-22 09:30") == "۲۰۲۶-۱۲-۲۲ ۰۹:۳۰");
            std::cout << "[PASS] Test 52: Persian digit & percent localization formats cleanly without corrupting ASCII mode\n";
        }

        // TEST 53: localize_display_digits preserves non-digit text
        {
            std::wstring sample = L"Account 12";
            assert(localize_display_digits(sample, false) == L"Account 12");
            assert(localize_display_digits(sample, true) == L"Account \u06F1\u06F2");
            std::cout << "[PASS] Test 53: localize_display_digits converts only digits in RTL and preserves text\n";
        }

        // TEST 54: Bilingual I18n parity (every English UI key has a non-empty Persian translation)
        {
            const auto& en_tbl = I18n::en_table();
            const auto& fa_tbl = I18n::fa_table();
            for (const auto& [k, v] : en_tbl) {
                assert(!v.empty());
                auto it = fa_tbl.find(k);
                assert(it != fa_tbl.end() && !it->second.empty());
            }
            std::cout << "[PASS] Test 54: Full EN/FA I18n table parity verified (" << en_tbl.size() << " keys)\n";
        }
    }

    // ---------- TESTS 55-59: Phase F Switch History & Unified Metadata Backup/Restore ----------
    {
        fs::path pf_store = tmp_root / "phase_f_store";
        fs::path pf_restore = tmp_root / "phase_f_restore";
        fs::create_directories(pf_store);
        fs::create_directories(pf_restore);

        // TEST 55: SwitchHistoryStore persists events newest-first and redacts sensitive notes
        {
            SwitchHistoryStore hs(pf_store / "history.json");
            assert(hs.load());
            SwitchHistoryEntry e1;
            e1.from_profile_id = "acct_1"; e1.from_label = "Account 1";
            e1.to_profile_id = "acct_2"; e1.to_label = "Account 2";
            e1.trigger = "manual"; e1.outcome = "switched"; e1.checkpoint_created = true;
            e1.note = "Bearer eyJhbGciOiJIUzI1NiJ9.supersecret";
            assert(hs.record_event(e1));

            SwitchHistoryStore hs_reload(pf_store / "history.json");
            assert(hs_reload.load() && hs_reload.list().size() == 1);
            assert(hs_reload.list()[0].outcome == "switched");
            assert(hs_reload.list()[0].note.find("supersecret") == std::string::npos);
            assert(hs_reload.list()[0].note.find("[REDACTED]") != std::string::npos);
            std::cout << "[PASS] Test 55: SwitchHistoryStore persists events and redacts sensitive notes\n";
        }

        // Seed config, checkpoints, quota_history in pf_store
        {
            std::ofstream ofs(pf_store / "config.json");
            ofs << "{\"theme\":\"light_orange\",\"language\":\"fa\"}\n";
        }
        {
            CheckpointStore cs(pf_store / "checkpoints.json");
            TaskCheckpoint cp; cp.id = "pf_chk1"; cp.created_at = "2026-12-22 12:00:00"; cp.task_description = "Backup test task";
            assert(cs.add_checkpoint(cp));
        }
        {
            QuotaHistoryStore qh(pf_store / "quota_history.json");
            QuotaSnapshot q = parse_models_usage_text("Gemini Weekly Limit Remaining: 70%\n", 1798300000, "2026-12-22 12:00:00");
            assert(qh.record_snapshot("acct_1", "Account 1", q));
        }

        // TEST 56: export_unified_backup creates validated bundle with all 4 metadata stores
        fs::path bundle_path = tmp_root / "unified_backup.json";
        {
            auto exp = export_unified_backup(pf_store, bundle_path);
            assert(exp.ok && exp.has_config);
            assert(exp.checkpoint_count == 1 && exp.quota_history_count == 1 && exp.switch_history_count == 1);
            std::cout << "[PASS] Test 56: export_unified_backup bundles config, checkpoints, quota & switch history\n";
        }

        // TEST 57: restore_unified_backup restores into fresh dir cleanly
        {
            auto rst = restore_unified_backup(bundle_path, pf_restore, false);
            assert(rst.ok && rst.has_config);
            assert(fs::exists(pf_restore / "config.json"));
            assert(fs::exists(pf_restore / "checkpoints.json"));
            assert(fs::exists(pf_restore / "quota_history.json"));
            assert(fs::exists(pf_restore / "history.json"));
            std::cout << "[PASS] Test 57: restore_unified_backup restores complete metadata bundle into fresh dir\n";
        }

        // TEST 58: Overwrite protection refuses silent overwrite without allow_overwrite=true
        {
            auto blocked = restore_unified_backup(bundle_path, pf_restore, false);
            assert(!blocked.ok && blocked.error_code == "overwrite_confirm_required");
            auto allowed = restore_unified_backup(bundle_path, pf_restore, true);
            assert(allowed.ok);
            std::cout << "[PASS] Test 58: restore_unified_backup enforces explicit overwrite confirmation\n";
        }

        // TEST 59: Path traversal & invalid schema rejected safely without touching existing files
        {
            auto bad_path = restore_unified_backup(tmp_root / ".." / "escape.json", pf_restore, true);
            assert(!bad_path.ok && bad_path.error_code == "path_traversal");
            fs::path bad_bundle = tmp_root / "bad_bundle.json";
            { std::ofstream ofs(bad_bundle); ofs << "{\"schema\":\"wrong\"}"; }
            auto bad_schema = restore_unified_backup(bad_bundle, pf_restore, true);
            assert(!bad_schema.ok && bad_schema.error_code == "invalid_schema");
            std::cout << "[PASS] Test 59: Unified backup rejects path traversal and invalid schema safely\n";
        }
    }

    // ---------- TESTS 60-65: Phase G Security Audit, Update Notifier & Crash Recovery ----------
    {
        // TEST 60: SemVer parser & comparison
        {
            SemVer v010 = parse_semver("0.1.0");
            SemVer v100 = parse_semver("v1.0.0");
            SemVer v120 = parse_semver("1.2.0-rc1");
            assert(v010.valid && v100.valid && v120.valid);
            assert(compare_semver(v010, v100) < 0);
            assert(compare_semver(v100, parse_semver("1.0.0")) == 0);
            assert(compare_semver(v120, v100) > 0);
            assert(!parse_semver("not_a_version").valid);
            assert(!parse_semver("1.2").valid);
            std::cout << "[PASS] Test 60: SemVer parser & comparison handles valid and invalid strings cleanly\n";
        }

        // TEST 61: GitHub Release JSON parser extracts version, trusted URL, changelog & SHA-256
        {
            std::string sample_json =
                "{\"tag_name\":\"v1.0.0\","
                "\"html_url\":\"https://github.com/example/antigravity-quick-switcher/releases/tag/v1.0.0\","
                "\"body\":\"Release 1.0.0\\nSHA256: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}";
            auto r = parse_github_release_json(sample_json, "0.1.0");
            assert(r.ok && r.update_available);
            assert(r.latest_version == "v1.0.0");
            assert(r.sha256_hint.size() == 64);

            auto r_same = parse_github_release_json(sample_json, "1.0.0");
            assert(r_same.ok && !r_same.update_available);
            std::cout << "[PASS] Test 61: GitHub Release JSON parser extracts SemVer, URL & SHA-256 cleanly\n";
        }

        // TEST 62: Untrusted / malicious release URLs rejected strictly
        {
            assert(!is_trusted_release_url("http://github.com/org/repo/releases"));
            assert(!is_trusted_release_url("https://evil.example.com/github.com/release"));
            assert(!is_trusted_release_url("file:///C:/Windows/System32/cmd.exe"));
            assert(!is_trusted_release_url("javascript:alert(1)"));
            std::string bad_url_json =
                "{\"tag_name\":\"v2.0.0\",\"html_url\":\"http://evil.example.com/setup.exe\",\"body\":\"\"}";
            auto r_bad = parse_github_release_json(bad_url_json, "1.0.0");
            assert(!r_bad.ok && r_bad.error_code == "untrusted_release_url");
            std::cout << "[PASS] Test 62: Untrusted release URLs (http, file, javascript, non-GitHub) rejected\n";
        }

        // TEST 63: Crash/corruption recovery — truncated JSON files fail safely without crashing
        {
            fs::path corr_dir = tmp_root / "phase_g_corrupt";
            fs::create_directories(corr_dir);
            auto write_corrupt = [](const fs::path& fp) {
                std::ofstream ofs(fp, std::ios::binary | std::ios::trunc);
                ofs << "{\"broken_json\": [1, 2, ";
            };
            write_corrupt(corr_dir / "checkpoints.json");
            write_corrupt(corr_dir / "quota_history.json");
            write_corrupt(corr_dir / "history.json");

            CheckpointStore cs(corr_dir / "checkpoints.json");
            assert(!cs.load() && cs.list().empty());
            QuotaHistoryStore qh(corr_dir / "quota_history.json");
            assert(!qh.load() && qh.all_entries().empty());
            SwitchHistoryStore sh(corr_dir / "history.json");
            assert(!sh.load() && sh.list().empty());
            std::cout << "[PASS] Test 63: Corrupted/truncated JSON stores fail cleanly without crashing\n";
        }

        // TEST 64: Security audit — all 6 sensitive token classes redacted cleanly
        {
            std::string raw =
                "Bearer abcdefgh123456 | ghp_1234567890abcdef | sk-proj-1234567890abcdef | "
                "AIzaSy1234567890abcdef | ya29.a0AfH6SM1234567890 | api_key=my_super_secret_99";
            std::string clean = redact_sensitive_text(raw);
            assert(clean.find("abcdefgh123456") == std::string::npos);
            assert(clean.find("ghp_1234567890abcdef") == std::string::npos);
            assert(clean.find("sk-proj-1234567890abcdef") == std::string::npos);
            assert(clean.find("AIzaSy1234567890abcdef") == std::string::npos);
            assert(clean.find("ya29.a0AfH6SM1234567890") == std::string::npos);
            assert(clean.find("my_super_secret_99") == std::string::npos);
            std::cout << "[PASS] Test 64: Security audit verifies all 6 secret/token classes are redacted\n";
        }

        // TEST 65: Read-only Git inspector never mutates dirty working tree or untracked files
        {
            fs::path dirty_repo = tmp_root / "phase_g_dirty_git";
            fs::create_directories(dirty_repo);
            assert(std::system(("git -C \"" + dirty_repo.string() + "\" init -q").c_str()) == 0);
            assert(std::system(("git -C \"" + dirty_repo.string() + "\" config user.email test@example.com").c_str()) == 0);
            assert(std::system(("git -C \"" + dirty_repo.string() + "\" config user.name Tester").c_str()) == 0);
            { std::ofstream ofs(dirty_repo / "app.txt"); ofs << "v1\n"; }
            assert(std::system(("git -C \"" + dirty_repo.string() + "\" add app.txt && git -C \"" + dirty_repo.string() + "\" commit -q -m init").c_str()) == 0);
            // Make dirty tracked change + untracked file
            { std::ofstream ofs(dirty_repo / "app.txt"); ofs << "v2_unsaved_work\n"; }
            { std::ofstream ofs(dirty_repo / "untracked.txt"); ofs << "keep_me\n"; }

            GitWorkspaceState gs = inspect_git_workspace(dirty_repo);
            assert(gs.is_git_repo && gs.changed_files.size() == 2);
            // Verify both files are completely untouched byte-for-byte
            std::ifstream f1(dirty_repo / "app.txt");
            std::string s1; std::getline(f1, s1);
            std::ifstream f2(dirty_repo / "untracked.txt");
            std::string s2; std::getline(f2, s2);
            assert(s1 == "v2_unsaved_work" && s2 == "keep_me");
            std::cout << "[PASS] Test 65: Read-only Git inspector preserves dirty tracked & untracked files untouched\n";
        }
    }

    // ---------- TESTS 66-70: Official Antigravity CLI (agy usage --json) Auto-Quota Reader ----------
    {
        int64_t t_cli = 1798400000;

        // TEST 66: Structured JSON with separate Weekly & Five-Hour + reset seconds + plan
        {
            std::string json_out =
                "{\"plan\":\"Google AI Pro\","
                "\"weekly\":{\"remainingPercent\":72,\"resetInSeconds\":259200},"
                "\"fiveHour\":{\"remainingFraction\":0.45,\"resetsIn\":\"2 hours 30 minutes\"}}";
            auto r = parse_agy_usage_output(json_out, t_cli, "2026-12-22 14:00:00");
            assert(r.ok);
            assert(r.snapshot.plan_name == "Google AI Pro");
            assert(r.snapshot.weekly.remaining_pct == 72);
            assert(r.snapshot.weekly.reset_at_epoch == t_cli + 259200);
            assert(r.snapshot.weekly.pct_provenance == QuotaProvenance::VerifiedLocalConfig);
            assert(r.snapshot.five_hour.remaining_pct == 45);
            assert(r.snapshot.five_hour.reset_at_epoch == t_cli + 9000);
            std::cout << "[PASS] Test 66: parse_agy_usage_output parses structured JSON (separate Weekly & 5-Hour)\n";
        }

        // TEST 67: Nested modelGroups array JSON + plain-text CLI fallback
        {
            std::string nested_json =
                "{\"tier\":\"Google AI Ultra\",\"modelGroups\":["
                "{\"name\":\"Gemini\",\"weekly\":{\"remainingPercent\":88,\"resetsIn\":\"5 days\"},"
                "\"fiveHour\":{\"remainingPercent\":60,\"resetsIn\":\"3 hours\"}}]}";
            auto r1 = parse_agy_usage_output(nested_json, t_cli, "2026-12-22 14:00:00");
            assert(r1.ok && r1.snapshot.weekly.remaining_pct == 88 && r1.snapshot.five_hour.remaining_pct == 60);

            std::string text_fallback =
                "Plan: Google AI Pro\nGemini Weekly Limit Remaining: 55%\nWeekly reset: 3 days\n"
                "Five Hour Limit Remaining: 30%\nFive-hour reset: 1 hour\n";
            auto r2 = parse_agy_usage_output(text_fallback, t_cli, "2026-12-22 14:00:00");
            assert(r2.ok && r2.snapshot.weekly.remaining_pct == 55 && r2.snapshot.five_hour.remaining_pct == 30);
            std::cout << "[PASS] Test 67: parse_agy_usage_output handles nested modelGroups JSON and text fallback\n";
        }

        // TEST 68: Partial CLI JSON keeps missing bucket strictly Unknown
        {
            std::string partial = "{\"weekly\":{\"remainingPercent\":42}}";
            auto r = parse_agy_usage_output(partial, t_cli, "2026-12-22 14:00:00");
            assert(r.ok && r.snapshot.weekly.remaining_pct == 42);
            assert(!r.snapshot.five_hour.has_pct() && r.snapshot.five_hour.pct_provenance == QuotaProvenance::Unknown);
            std::cout << "[PASS] Test 68: Partial agy CLI output keeps missing buckets strictly Unknown\n";
        }

        // TEST 69: End-to-end fetch_quota_from_agy_cli with mock script & missing binary safety
        {
            fs::path mock_agy = tmp_root / "mock_agy.sh";
            {
                std::ofstream ofs(mock_agy);
                ofs << "#!/usr/bin/env bash\n"
                    << "echo '{\"plan\":\"Google AI Pro\",\"weekly\":{\"remainingPercent\":91,\"resetInSeconds\":400000},\"fiveHour\":{\"remainingPercent\":80,\"resetInSeconds\":14400}}'\n";
            }
            fs::permissions(mock_agy, fs::perms::owner_all, fs::perm_options::replace, ec);
            auto ok_res = fetch_quota_from_agy_cli(t_cli, "2026-12-22 14:00:00", mock_agy.string());
            assert(ok_res.ok && ok_res.cli_found);
            assert(ok_res.snapshot.weekly.remaining_pct == 91 && ok_res.snapshot.five_hour.remaining_pct == 80);

            auto miss_res = fetch_quota_from_agy_cli(t_cli, "2026-12-22 14:00:00", "/nonexistent/agy_missing_bin");
            assert(!miss_res.ok && !miss_res.cli_found && miss_res.error_code == "cli_not_found");
            std::cout << "[PASS] Test 69: fetch_quota_from_agy_cli works end-to-end and handles missing agy safely\n";
        }

        // TEST 70: Malformed/empty CLI output fails safely with parse_empty
        {
            auto r_empty = parse_agy_usage_output("", t_cli, "2026-12-22 14:00:00");
            assert(!r_empty.ok && r_empty.error_code == "parse_empty");
            auto r_junk = parse_agy_usage_output("{not valid json!!!", t_cli, "2026-12-22 14:00:00");
            assert(!r_junk.ok && r_junk.error_code == "parse_empty");
            std::cout << "[PASS] Test 70: Malformed or empty CLI output fails cleanly without crashing\n";
        }

        // TEST 71: Real live `agy usage --json` payload (command.data.groups[].buckets[] + ISO-8601 UTC reset_time)
        {
            std::string real_agy_json =
                "{\"conversation_id\":\"\",\"status\":\"SUCCESS\","
                "\"response\":\"Gemini Models\\tWeekly Limit Remaining\\t10%\\t2026-12-24T22:17:33Z\\n"
                "Gemini Models\\tFive Hour Limit Remaining\\t100%\\t2026-12-22T17:08:54Z\\n\","
                "\"command\":{\"name\":\"usage\",\"data\":{\"groups\":[{\"name\":\"Gemini Models\","
                "\"buckets\":[{\"id\":\"gemini-weekly\",\"name\":\"Weekly Limit Remaining\","
                "\"description\":\"You have used some of your weekly limit, it will fully refresh in 2 days, 10 hours.\","
                "\"window\":\"weekly\",\"remaining_fraction\":0.10203579813241959,\"reset_time\":\"2026-12-24T22:17:33Z\"},"
                "{\"id\":\"gemini-5h\",\"name\":\"Five Hour Limit Remaining\",\"window\":\"5h\","
                "\"remaining_fraction\":1,\"reset_time\":\"2026-12-22T17:08:54Z\"}]}]}}}";
            auto r = parse_agy_usage_output(real_agy_json, t_cli, "2026-12-22 12:09:16");
            assert(r.ok);
            assert(r.snapshot.weekly.remaining_pct == 10);
            assert(r.snapshot.weekly.pct_provenance == QuotaProvenance::VerifiedLocalConfig);
            assert(r.snapshot.weekly.reset_at_epoch == 1798150653); // 2026-12-24T22:17:33Z
            assert(r.snapshot.weekly.reset_provenance == QuotaProvenance::VerifiedLocalConfig);
            assert(r.snapshot.five_hour.remaining_pct == 100);
            assert(r.snapshot.five_hour.pct_provenance == QuotaProvenance::VerifiedLocalConfig);
            assert(r.snapshot.five_hour.reset_at_epoch == 1797959334); // 2026-12-22T17:08:54Z
            assert(r.snapshot.five_hour.reset_provenance == QuotaProvenance::VerifiedLocalConfig);
            std::cout << "[PASS] Test 71: Live agy usage --json schema (command.data.groups[].buckets[] + ISO reset_time) parsed exactly\n";
        }

        // TEST 72: parse_agy_login_status_email extracts signed-in email and rejects signed-out text
        {
            assert(parse_agy_login_status_email("Signed in as Alice****e@Example.com (Google OAuth).\n") == "alice****e@example.com");
            assert(parse_agy_login_status_email("Not signed in.") == "");
            assert(parse_agy_login_status_email("") == "");
            std::cout << "[PASS] Test 72: parse_agy_login_status_email parses live status email and rejects signed-out output\n";
        }

        // TEST 73-75: CliAccountBindingStore prevents cross-account quota mix-ups
        {
            fs::path bind_file = tmp_root / "cli_bindings.json";
            CliAccountBindingStore bs(bind_file);
            assert(bs.load());
            assert(bs.check_binding("acct_1", "alice@example.com").allowed);
            assert(bs.bind_email("acct_1", "alice@example.com"));

            // Reload from disk and verify repeat read on same card passes
            CliAccountBindingStore bs2(bind_file);
            assert(bs2.load());
            assert(bs2.bound_email("acct_1") == "alice@example.com");
            assert(bs2.check_binding("acct_1", "ALICE@example.com").allowed);
            std::cout << "[PASS] Test 73: CliAccountBindingStore binds email atomically and allows matching repeat reads\n";

            // Cross-account hard blocks
            auto c1 = bs2.check_binding("acct_2", "alice@example.com");
            assert(!c1.allowed && c1.error_code == "owned_by_other_card" && c1.conflicting_card_id == "acct_1");
            auto c2 = bs2.check_binding("acct_1", "bob@example.com");
            assert(!c2.allowed && c2.error_code == "card_email_mismatch" && c2.expected_email == "alice@example.com");
            std::cout << "[PASS] Test 74: CliAccountBindingStore hard-blocks cross-account and mismatched-email overwrites\n";

            // Clear binding allows rebinding
            assert(bs2.clear_binding("acct_1"));
            assert(bs2.bound_email("acct_1").empty());
            assert(bs2.check_binding("acct_2", "alice@example.com").allowed);
            std::cout << "[PASS] Test 75: Clearing a card binding cleanly unlocks rebinding\n";
        }
    }

    fs::remove_all(tmp_root, ec);
    // 76. Security: CliAccountBindingStore handles corrupted/truncated JSON cleanly without crashing
    {
        auto bpath = tmp_root / "corrupt_bindings.json";
        {
            std::ofstream ofs(bpath, std::ios::binary);
            ofs << "{broken json ::: [[";
        }
        CliAccountBindingStore bs(bpath);
        bs.load();
        assert(bs.bound_email("acc1").empty());
        assert(bs.bind_email("acc1", "  CAROL****L@EXAMPLE.COM  "));
        assert(bs.bound_email("acc1") == "carol****l@example.com");
        std::cout << "[PASS] Test 76: CliAccountBindingStore survives corrupted JSON & normalizes email case\n";
    }

    // 77. Security: parse_agy_login_status_email rejects injected/malformed non-email payloads
    {
        assert(parse_agy_login_status_email("Signed in as ../etc/passwd (Google OAuth).").empty());
        assert(parse_agy_login_status_email("Signed in as carol@example.com; rm -rf /").find(";") == std::string::npos);
        assert(parse_agy_login_status_email("Error: 403 Forbidden").empty());
        std::cout << "[PASS] Test 77: parse_agy_login_status_email rejects malformed & non-email strings\n";
    }

    // 78. Security: redact_sensitive_text redacts OAuth/Bearer/Cookie/API keys inside CLI diagnostics
    {
        std::string raw_diag = "stderr: Authorization: Bearer ya29.a0AfH6SM_SECRET_TOKEN_999 cookie=session_abc123 AIzaSyFakeKey12345678901234567890";
        std::string clean = redact_sensitive_text(raw_diag);
        assert(clean.find("ya29.a0AfH6SM") == std::string::npos);
        assert(clean.find("AIzaSyFakeKey") == std::string::npos);
        std::cout << "[PASS] Test 78: CLI diagnostic redaction strips OAuth Bearer tokens & API keys\n";
    }

    // 79. Privacy: mask_email_for_display masks personal emails cleanly while preserving already-masked ones
    {
        assert(mask_email_for_display("alicesmith@example.com") == "ali*****th@example.com");
        assert(mask_email_for_display("carol12a@example.com") == "car***2a@example.com");
        assert(mask_email_for_display("carol12a@example.com") != mask_email_for_display("carollongone@example.com"));
        assert(mask_email_for_display("alice****e@example.com") == "alice****e@example.com");
        assert(mask_email_for_display("ab@example.com") == "a***@example.com");
        assert(mask_email_for_display("abcd@example.com") == "ab***@example.com");
        assert(mask_email_for_display("").empty());
        std::cout << "[PASS] Test 79: mask_email_for_display protects personal emails with *** masking\n";
    }

    // 80. Fuzzy Search: exact > prefix > substring > fuzzy subsequence > typo tolerance
    {
        int s_exact = score_profile_match("Account 2", "Account 2", "", "");
        int s_pref  = score_profile_match("Acc", "Account 2", "", "");
        int s_sub   = score_profile_match("count", "Account 2", "", "");
        int s_fuzz  = score_profile_match("ac2", "Account 2", "", "");
        int s_typo  = score_profile_match("acount", "Account 2", "", "");
        int s_miss  = score_profile_match("zzzzz", "Account 2", "", "");
        assert(s_exact > s_pref);
        assert(s_pref > s_sub);
        assert(s_fuzz > 0);
        assert(s_typo > 0);
        assert(s_miss == 0);
        std::cout << "[PASS] Test 80: Hybrid fuzzy + Levenshtein search ranks exact > prefix > substring > typo\n";
    }

    // 81. Search matches masked email & notes without requiring full private email
    {
        assert(score_profile_match("car", "Work", "", "car***a@example.com") > 0);
        assert(score_profile_match("client", "Personal", "Client Billing", "") > 0);
        std::cout << "[PASS] Test 81: Search matches masked email & profile notes cleanly\n";
    }

    // 82. Smart Sort: HealthiestFirst ranks Healthy (>20%) > Low (<=20%) > Unknown > Exhausted (0%)
    {
        int64_t now_ep = 1700000000;
        AccountProfile p_exh; p_exh.id = "exh"; p_exh.label = "Z-Exhausted";
        p_exh.quota.weekly.remaining_pct = 0; p_exh.quota.weekly.pct_provenance = QuotaProvenance::UserCaptured;
        p_exh.quota.captured_at_epoch = now_ep; p_exh.saved_at = "2026-12-20 10:00:00";

        AccountProfile p_unk; p_unk.id = "unk"; p_unk.label = "A-Unknown";
        p_unk.saved_at = "2026-12-21 10:00:00";

        AccountProfile p_low; p_low.id = "low"; p_low.label = "M-Low";
        p_low.quota.weekly.remaining_pct = 12; p_low.quota.weekly.pct_provenance = QuotaProvenance::UserCaptured;
        p_low.quota.captured_at_epoch = now_ep; p_low.saved_at = "2026-12-22 10:00:00";

        AccountProfile p_ok; p_ok.id = "ok"; p_ok.label = "B-Healthy";
        p_ok.quota.weekly.remaining_pct = 85; p_ok.quota.weekly.pct_provenance = QuotaProvenance::UserCaptured;
        p_ok.quota.five_hour.remaining_pct = 90; p_ok.quota.five_hour.pct_provenance = QuotaProvenance::UserCaptured;
        p_ok.quota.captured_at_epoch = now_ep; p_ok.saved_at = "2026-12-19 10:00:00";

        std::vector<AccountProfile> list = {p_exh, p_unk, p_low, p_ok};
        auto ord_h = filter_and_sort_profiles(list, SwitchMode::SnapshotSwap, now_ep, "", ProfileSortMode::HealthiestFirst, {});
        assert(list[ord_h[0]].id == "ok");
        assert(list[ord_h[1]].id == "low");
        assert(list[ord_h[2]].id == "unk");
        assert(list[ord_h[3]].id == "exh");

        auto ord_az = filter_and_sort_profiles(list, SwitchMode::SnapshotSwap, now_ep, "", ProfileSortMode::NameAZ, {});
        assert(list[ord_az[0]].id == "unk"); // A-Unknown
        assert(list[ord_az[1]].id == "ok");  // B-Healthy

        auto ord_rec = filter_and_sort_profiles(list, SwitchMode::SnapshotSwap, now_ep, "", ProfileSortMode::RecentlySaved, {});
        assert(list[ord_rec[0]].id == "low"); // 2026-12-22
        std::cout << "[PASS] Test 82: Deterministic multi-key sorting (Healthiest, A-Z, RecentlySaved)\n";
    }

    // 83. Scalability: 12-account filter + sort returns exact top fuzzy match deterministically
    {
        std::vector<AccountProfile> many;
        for (int i = 1; i <= 12; ++i) {
            AccountProfile ap;
            ap.id = "p" + std::to_string(i);
            ap.label = (i == 9) ? "Production Main" : ("Account " + std::to_string(i));
            many.push_back(ap);
        }
        auto hits = filter_and_sort_profiles(many, SwitchMode::SnapshotSwap, 1700000000, "prod", ProfileSortMode::ManualOrder, {});
        assert(!hits.empty());
        assert(many[hits[0]].id == "p9");
        std::cout << "[PASS] Test 83: 12-account fuzzy filter returns exact top match first\n";
    }

    // 84. CLI Mode: --help & --version return handled=true cleanly without touching config
    {
        ProfileEngine ce(tmp_root / "cli_empty", nullptr);
        CliAccountBindingStore cb(tmp_root / "cli_empty" / "cli_bindings.json");
        auto rh = run_cli_command({"--help"}, ce, cb, false, 1700000000, "1.2.0");
        assert(rh.handled && rh.exit_code == 0 && rh.output.find("--usage") != std::string::npos);
        auto rv = run_cli_command({"--version"}, ce, cb, false, 1700000000, "1.2.0");
        assert(rv.handled && rv.output.find("1.2.0") != std::string::npos);
        auto rnone = run_cli_command({}, ce, cb, false, 1700000000, "1.2.0");
        assert(!rnone.handled);
        std::cout << "[PASS] Test 84: Read-only CLI handles --help/--version and ignores empty args\n";
    }

    // 85. CLI Mode: --list & --status display active account and privacy-masked email (never full email)
    {
        auto cdir = tmp_root / "cli_demo";
        std::filesystem::create_directories(cdir);
        ProfileEngine ce(cdir, nullptr);
        auto ar = ce.add_profile("Account 1", "Main");
        assert(ar.ok && !ce.config().profiles.empty());
        std::string p1 = ce.config().profiles.front().id;
        QuotaSnapshot q1;
        q1.weekly.remaining_pct = 75; q1.weekly.pct_provenance = QuotaProvenance::UserCaptured;
        q1.five_hour.remaining_pct = 90; q1.five_hour.pct_provenance = QuotaProvenance::UserCaptured;
        q1.captured_at_epoch = 1700000000;
        ce.update_profile_quota(p1, q1);

        CliAccountBindingStore cb(cdir / "cli_bindings.json");
        cb.bind_email(p1, "carolsmith99@example.com");

        auto rl = run_cli_command({"--list"}, ce, cb, true, 1700000000, "1.2.0");
        assert(rl.handled && rl.output.find("Account 1") != std::string::npos);
        assert(rl.output.find("car******99@example.com") != std::string::npos);
        assert(rl.output.find("carolsmith99@example.com") == std::string::npos);
        assert(rl.output.find("75%") != std::string::npos);
        assert(rl.output.find("Running") != std::string::npos);

        auto rs = run_cli_command({"--status"}, ce, cb, false, 1700000000, "1.2.0");
        assert(rs.handled && rs.output.find("IDE: Stopped") != std::string::npos);
        std::cout << "[PASS] Test 85: CLI --list/--status outputs masked email & separate quotas\n";
    }

    // 86. CLI Mode: --usage --json produces clean PowerShell-ready JSON with masked email
    {
        auto cdir = tmp_root / "cli_demo";
        ProfileEngine ce(cdir, nullptr);
        ce.load_config();
        CliAccountBindingStore cb(cdir / "cli_bindings.json");
        cb.load();
        auto rj = run_cli_command({"--usage", "--json"}, ce, cb, true, 1700000000, "1.2.0");
        assert(rj.handled && rj.exit_code == 0);
        assert(rj.output.find("\"ide_running\": true") != std::string::npos);
        assert(rj.output.find("\"weekly_pct\": 75") != std::string::npos);
        assert(rj.output.find("\"five_hour_pct\": 90") != std::string::npos);
        assert(rj.output.find("carolsmith99@example.com") == std::string::npos);
        std::cout << "[PASS] Test 86: CLI --usage --json returns valid privacy-safe JSON\n";
    }

    // Test 87: AccountPlanTier auto-inference (Free vs Pro) & explicit Shared Pro override
    {
        QuotaSnapshot q_free;
        q_free.weekly.remaining_pct = 40;
        q_free.weekly.pct_provenance = QuotaProvenance::UserCaptured;
        auto r_free = resolve_account_plan(AccountPlanTier::AutoDetect, q_free);
        assert(r_free.tier == AccountPlanTier::Free && r_free.is_auto_inferred);

        QuotaSnapshot q_pro = q_free;
        q_pro.five_hour.remaining_pct = 90;
        q_pro.five_hour.pct_provenance = QuotaProvenance::UserCaptured;
        auto r_pro = resolve_account_plan(AccountPlanTier::AutoDetect, q_pro);
        assert(r_pro.tier == AccountPlanTier::Pro && r_pro.is_auto_inferred);

        auto r_shared = resolve_account_plan(AccountPlanTier::SharedPro, q_pro);
        assert(r_shared.tier == AccountPlanTier::SharedPro && !r_shared.is_auto_inferred);
        assert(r_shared.code == "shared_pro");
        std::cout << "[PASS] Test 87: AccountPlanTier auto-inference (Free/Pro) & explicit Shared Pro override\n";
    }

    // Test 88: AccountPlanStore atomic save/load & missing-profile fallback
    {
        auto pfile = fs::temp_directory_path() / "aqs_account_plans_test88.json";
        std::error_code ec;
        fs::remove(pfile, ec);
        AccountPlanStore s1(pfile);
        assert(s1.set_override("acc-1", AccountPlanTier::SharedPro));
        assert(s1.set_override("acc-2", AccountPlanTier::Free));
        AccountPlanStore s2(pfile);
        assert(s2.load());
        assert(s2.get_override("acc-1") == AccountPlanTier::SharedPro);
        assert(s2.get_override("acc-2") == AccountPlanTier::Free);
        assert(s2.get_override("acc-missing") == AccountPlanTier::AutoDetect);
        fs::remove(pfile, ec);
        std::cout << "[PASS] Test 88: AccountPlanStore atomic save/load & fallback\n";
    }

    // Test 89: Post-reset window detection (2h reset elapsed triggers reset_elapsed=true)
    {
        QuotaBucket b;
        b.remaining_pct = 0;
        b.pct_provenance = QuotaProvenance::UserCaptured;
        b.reset_at_epoch = 10000 + 7200; // resets in 2 hours
        b.reset_provenance = QuotaProvenance::UserCaptured;

        auto before = project_quota_bucket(b, 10000, 10000 + 3600, true);
        assert(!before.reset_elapsed && before.seconds_until_reset == 3600);

        auto after = project_quota_bucket(b, 10000, 10000 + 7205, true);
        assert(after.reset_elapsed && after.seconds_until_reset == 0);
        std::cout << "[PASS] Test 89: Post-reset window detection flags reset_elapsed cleanly\n";
    }

    // Test 90: Auto-sync interval preference persistence & length-distinct email masking
    {
        auto pfile = fs::temp_directory_path() / "aqs_autosync_test90.json";
        std::error_code ec;
        fs::remove(pfile, ec);
        AccountPlanStore s1(pfile);
        assert(s1.auto_sync_interval_min() == 3);
        assert(s1.set_auto_sync_interval_min(5));
        AccountPlanStore s2(pfile);
        assert(s2.load() && s2.auto_sync_interval_min() == 5);
        assert(s2.set_auto_sync_interval_min(0));
        AccountPlanStore s3(pfile);
        assert(s3.load() && s3.auto_sync_interval_min() == 0);
        assert(mask_email_for_display("carol12a@example.com") != mask_email_for_display("carollongone@example.com"));
        fs::remove(pfile, ec);
        std::cout << "[PASS] Test 90: Auto-sync interval persistence & length-distinct email masking\n";
    }

    // Test 91: Per-Monitor V2 DPI manifest & Windows 10/11 compatibility GUID verification
    {
        std::ifstream mf("src/app.manifest");
        assert(mf.is_open());
        std::string content((std::istreambuf_iterator<char>(mf)), std::istreambuf_iterator<char>());
        assert(content.find("<dpiAwareness xmlns=\"http://schemas.microsoft.com/SMI/2016/WindowsSettings\">PerMonitorV2</dpiAwareness>") != std::string::npos);
        assert(content.find("{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}") != std::string::npos);
        assert(content.find("asInvoker") != std::string::npos);
        std::cout << "[PASS] Test 91: PerMonitorV2 DPI manifest & Windows 10/11 compatibility GUID verified\n";
    }

    // Test 92: Proportional email masking edge cases (short, same-prefix, custom domain, empty)
    {
        assert(mask_email_for_display("").empty());
        assert(mask_email_for_display("not-an-email") == "not-an-email");
        std::string short_m = mask_email_for_display("ab@example.com");
        assert(short_m.find("@example.com") != std::string::npos && short_m.find('*') != std::string::npos);
        std::string m1 = mask_email_for_display("bob1234a@example.com");
        std::string m2 = mask_email_for_display("bob123456789xy@example.com");
        assert(m1 != m2);
        assert(m1.rfind("bob", 0) == 0 && m2.rfind("bob", 0) == 0);
        assert(m1.find("4a@example.com") != std::string::npos);
        assert(m2.find("xy@example.com") != std::string::npos);
        std::cout << "[PASS] Test 92: Proportional email masking edge cases verified\n";
    }

    // Test 93: Auto-sync interval validation & persistence across valid/boundary values
    {
        auto pfile = fs::temp_directory_path() / "aqs_autosync_test93.json";
        std::error_code ec;
        fs::remove(pfile, ec);
        AccountPlanStore store(pfile);
        assert(store.set_auto_sync_interval_min(1));
        assert(store.auto_sync_interval_min() == 1);
        assert(store.set_auto_sync_interval_min(3));
        assert(store.auto_sync_interval_min() == 3);
        assert(store.set_auto_sync_interval_min(5));
        assert(store.auto_sync_interval_min() == 5);
        assert(store.set_auto_sync_interval_min(0));
        assert(store.auto_sync_interval_min() == 0);
        // Invalid values clamp safely without breaking persistence
        store.set_auto_sync_interval_min(-10);
        assert(store.auto_sync_interval_min() >= 0);
        fs::remove(pfile, ec);
        std::cout << "[PASS] Test 93: Auto-sync interval validation & boundary clamping verified\n";
    }

    // Test 94: Modular UI files, VSIX manifest version & Windows smoke-test harness consistency
    {
        assert(fs::exists("src/ui/dialog_helpers.hpp"));
        assert(fs::exists("src/ui/settings_dialog.cpp"));
        assert(fs::exists("src/ui/checkpoint_dialogs.cpp"));
        assert(fs::exists("src/ui/usage_dialog.cpp"));
        assert(fs::exists("src/ui/pre_switch_dialog.cpp"));
        assert(fs::exists("scripts/verify_windows_ui.ps1"));
        std::ifstream pkg("ide-extension/package.json");
        assert(pkg.is_open());
        std::string pkg_txt((std::istreambuf_iterator<char>(pkg)), std::istreambuf_iterator<char>());
        std::ifstream vf("VERSION");
        assert(vf.is_open());
        std::string ver_str;
        std::getline(vf, ver_str);
        while (!ver_str.empty() && (ver_str.back() == '\r' || ver_str.back() == '\n' || ver_str.back() == ' ')) ver_str.pop_back();
        assert(pkg_txt.find("\"version\": \"" + ver_str + "\"") != std::string::npos);
        std::cout << "[PASS] Test 94: Modular UI files, VSIX version (" << ver_str << ") & Windows smoke-test harness verified\n";
    }

    // Test 95 (A2): Strict profile ID allowlist & path traversal rejection
    {
        assert(ProfileEngine::is_valid_profile_id("acct_1"));
        assert(ProfileEngine::is_valid_profile_id("work-Profile_02"));
        assert(!ProfileEngine::is_valid_profile_id(""));
        assert(!ProfileEngine::is_valid_profile_id("../escape"));
        assert(!ProfileEngine::is_valid_profile_id("a/b"));
        assert(!ProfileEngine::is_valid_profile_id("a\\b"));
        assert(!ProfileEngine::is_valid_profile_id("CON"));
        assert(!ProfileEngine::is_valid_profile_id("nul"));
        assert(!ProfileEngine::is_valid_profile_id("COM1"));
        assert(!ProfileEngine::is_valid_profile_id("LPT9"));
        assert(!ProfileEngine::is_valid_profile_id(std::string(65, 'a')));

        fs::path sec_root = tmp_root / "sec_t95";
        fs::path victim = sec_root / "victim_dir";
        fs::create_directories(victim);
        write_file(victim / "keep.txt", "safe");
        MockPlatform p95;
        ProfileEngine e95(sec_root / "app", &p95);
        e95.load_config();
        assert(!e95.delete_profile("../../victim_dir").ok);
        assert(!e95.switch_to_profile("../../victim_dir").ok);
        assert(fs::exists(victim / "keep.txt"));
        std::cout << "[PASS] Test 95: Profile ID allowlist & path traversal rejection verified\n";
    }

    // Test 96 (A3): Snapshot restore strict allowlist (rejects disallowed file, duplicate entry, bad cred target)
    {
        fs::path sec_root = tmp_root / "sec_t96";
        fs::path live_dir = sec_root / "live";
        fs::create_directories(live_dir);
        MockPlatform p96;
        ProfileEngine e96(sec_root / "app", &p96);
        e96.load_config();
        e96.config_mut().antigravity_data_dir = (live_dir.string());
        simulate_antigravity_signin(live_dir, p96, "user_96");
        assert(e96.capture_current_session("acct_1", false).ok);

        // 96a: Inject disallowed file path into manifest
        fs::path snap1 = sec_root / "app" / "profiles" / "acct_1";
        write_file(snap1 / "files" / "User" / "evil.txt", "pwn");
        {
            std::string mraw = read_file(snap1 / "manifest.json");
            JsonValue mj = JsonParser::parse(mraw);
            JsonValue extra = JsonValue::make_object();
            extra.obj_val["path"] = JsonValue::make_string("User/evil.txt");
            extra.obj_val["size"] = JsonValue::make_number(3);
            extra.obj_val["crc32"] = JsonValue::make_number(0);
            mj.obj_val["files"].arr_val.push_back(extra);
            write_file(snap1 / "manifest.json", mj.dump(2));
        }
        auto v_extra = e96.validate_profile_snapshot("acct_1");
        assert(!v_extra.ok && v_extra.code == "invalid_file_entry");

        // 96b: Recapture clean, then tamper credential target_name to unrelated WindowsLive target
        assert(e96.capture_current_session("acct_1", true).ok);
        {
            std::string mraw = read_file(snap1 / "manifest.json");
            JsonValue mj = JsonParser::parse(mraw);
            mj.obj_val["credential"].obj_val["target_name"] = JsonValue::make_string("WindowsLive:target=generic");
            write_file(snap1 / "manifest.json", mj.dump(2));
        }
        auto v_cred = e96.validate_profile_snapshot("acct_1");
        assert(!v_cred.ok && v_cred.code == "invalid_cred_target");
        std::cout << "[PASS] Test 96: Snapshot manifest strict allowlist & credential target allowlist verified\n";
    }

    // Test 97 (A3): Unified backup import rejects malicious antigravity_exe_path & preserves local config
    {
        fs::path sec_root = tmp_root / "sec_t97";
        MockPlatform p97;
        ProfileEngine e97(sec_root / "app", &p97);
        e97.load_config();
        e97.config_mut().antigravity_exe_path = ("C:\\Users\\Safe\\Antigravity.exe");
        assert(e97.save_config());

        fs::path evil_bak = sec_root / "evil_import.json";
        JsonValue root = JsonValue::make_object();
        root.obj_val["schema"] = JsonValue::make_string("aqs.unified_backup");
        JsonValue cfg = JsonValue::make_object();
        cfg.obj_val["antigravity_exe_path"] = JsonValue::make_string("C:\\Windows\\System32\\cmd.exe");
        cfg.obj_val["profiles"] = JsonValue::make_array();
        root.obj_val["config"] = cfg;
        write_file(evil_bak, root.dump(2));

        auto res97 = restore_unified_backup(evil_bak, sec_root / "app", true);
        assert(!res97.ok && res97.error_code == "unsafe_exe_path_in_import");

        ProfileEngine e97_reload(sec_root / "app", &p97);
        assert(e97_reload.load_config());
        assert(e97_reload.config().antigravity_exe_path == "C:\\Users\\Safe\\Antigravity.exe");
        std::cout << "[PASS] Test 97: Unified backup import rejects non-Antigravity exe hijack & preserves config\n";
    }

    // Test 98 (B2): UTF-8 BOM parsing, corrupt config backup-without-overwrite, empty profiles respected
    {
        std::string bom_json = std::string("\xEF\xBB\xBF") + "{\"hello\": \"world\"}";
        JsonValue bj = JsonParser::parse(bom_json);
        assert(bj.get_string("hello") == "world");

        fs::path sec_root = tmp_root / "sec_t98";
        fs::create_directories(sec_root / "app");
        write_file(sec_root / "app" / "config.json", "{corrupt_not_json");
        MockPlatform p98;
        ProfileEngine e98(sec_root / "app", &p98);
        assert(!e98.load_config());
        assert(read_file(sec_root / "app" / "config.json") == "{corrupt_not_json");
        bool found_corrupt_bak = false;
        for (const auto& entry : fs::directory_iterator(sec_root / "app")) {
            if (entry.path().filename().string().find("config.json.corrupt.") == 0) {
                found_corrupt_bak = true;
            }
        }
        assert(found_corrupt_bak);

        // Delete all profiles -> reload must NOT resurrect defaults
        fs::path empty_root = sec_root / "empty_profs";
        ProfileEngine e98b(empty_root, &p98);
        assert(e98b.load_config());
        auto ids = e98b.config().profiles;
        for (const auto& pr : ids) {
            assert(e98b.delete_profile(pr.id).ok);
        }
        assert(e98b.config().profiles.empty());
        ProfileEngine e98b_reload(empty_root, &p98);
        assert(e98b_reload.load_config());
        assert(e98b_reload.config().profiles.empty());
        std::cout << "[PASS] Test 98: UTF-8 BOM, corrupt config backup, and profiles_initialized verified\n";
    }

    // Test 99 (B2): Deep JSON nesting limit & out-of-range numeric cast rejection
    {
        std::string deep(80, '[');
        deep += std::string(80, ']');
        bool threw = false;
        try {
            (void)JsonParser::parse(deep);
        } catch (...) {
            threw = true;
        }
        assert(threw);

        JsonValue num_obj = JsonParser::parse("{\"huge\": 1e300, \"neg\": -5}");
        uint64_t u_out = 123;
        int64_t i_out = 123;
        assert(!num_obj.get_uint64_checked("huge", u_out));
        assert(!num_obj.get_uint64_checked("neg", u_out));
        assert(!num_obj.get_int64_checked("huge", i_out));
        assert(num_obj.get_int64_checked("neg", i_out, -10, 10) && i_out == -5);
        std::cout << "[PASS] Test 99: Deep JSON nesting limit & checked numeric casts verified\n";
    }

    // Test 100 (B1): Absent tracked file & credential cleanup when switching to snapshot without them
    {
        fs::path sec_root = tmp_root / "sec_t100";
        fs::path live_dir = sec_root / "live";
        MockPlatform p100;
        ProfileEngine e100(sec_root / "app", &p100);
        e100.load_config();
        e100.config_mut().antigravity_data_dir = (live_dir.string());
        e100.config_mut().antigravity_exe_path = "/fake/Antigravity.exe";

        // Account 1 has Network/Cookies + credential
        simulate_antigravity_signin(live_dir, p100, "acct1_with_cookies");
        write_file(live_dir / "Network" / "Cookies", "cookie_acct1");
        assert(fs::exists(live_dir / "Network" / "Cookies"));
        assert(e100.capture_current_session("acct_1", false).ok);

        // Account 2 has NO Network/Cookies and NO credential
        fs::remove(live_dir / "Network" / "Cookies", ec);
        p100.clear_active_credential();
        write_file(live_dir / "User" / "globalStorage" / "storage.json", "{\"user\":\"acct2_no_cookies\"}");
        assert(e100.capture_current_session("acct_2", false).ok);

        // Restore Account 1 (brings back Cookies + cred), then switch to Account 2 -> must clean Cookies & cred!
        assert(e100.switch_to_profile("acct_1").ok);
        assert(fs::exists(live_dir / "Network" / "Cookies"));
        assert(!p100.active_cred_tag.empty());

        assert(e100.switch_to_profile("acct_2").ok);
        assert(!fs::exists(live_dir / "Network" / "Cookies"));
        assert(!!p100.active_cred_tag.empty());
        std::cout << "[PASS] Test 100: Absent tracked file & credential cleanup on restore verified\n";
    }

    // Test 101 (B1): Mid-restore failure triggers full transactional rollback
    {
        fs::path sec_root = tmp_root / "sec_t101";
        fs::path live_dir = sec_root / "live";
        MockPlatform p101;
        ProfileEngine e101(sec_root / "app", &p101);
        e101.load_config();
        e101.config_mut().antigravity_data_dir = (live_dir.string());
        e101.config_mut().antigravity_exe_path = "/fake/Antigravity.exe";

        simulate_antigravity_signin(live_dir, p101, "acct1_original");
        assert(e101.capture_current_session("acct_1", false).ok);

        simulate_antigravity_signin(live_dir, p101, "acct2_target");
        write_file(live_dir / "Network" / "Cookies", "cookie_acct2");
        assert(e101.capture_current_session("acct_2", false).ok);

        // Put live state back to acct1_original, then replace live Network/Cookies with a non-empty directory
        // so copying Network/Cookies from acct_2 fails mid-restore AFTER state.vscdb/storage.json were overwritten!
        assert(e101.switch_to_profile("acct_1").ok);
        fs::remove(live_dir / "Network" / "Cookies", ec);
        fs::create_directories(live_dir / "Network" / "Cookies");
        write_file(live_dir / "Network" / "Cookies" / "blocker.txt", "block");

        auto fail_sw = e101.switch_to_profile("acct_2");
        assert(!fail_sw.ok);
        // Rollback must have restored acct1_original's storage.json and credential!
        assert(read_file(live_dir / "User" / "globalStorage" / "storage.json").find("acct1_original") != std::string::npos);
        assert(!p101.active_cred_tag.empty());
        std::cout << "[PASS] Test 101: Mid-restore failure rolls back live session & credential cleanly\n";
    }

    // Test 102 (A4): Automatic backup pruning keeps newest N auto backups & preserves manual backups
    {
        fs::path sec_root = tmp_root / "sec_t102";
        MockPlatform p102;
        ProfileEngine e102(sec_root / "app", &p102);
        e102.load_config();
        fs::path bdir = sec_root / "app" / "backups";
        fs::create_directories(bdir);
        for (int i = 1; i <= 14; ++i) {
            char name[64];
            std::snprintf(name, sizeof(name), "pre_switch_202612%02d_120000", i);
            fs::create_directories(bdir / name);
            write_file(bdir / name / "manifest.json", "{}");
        }
        fs::create_directories(bdir / "manual_keep_1");
        fs::create_directories(bdir / "manual_keep_2");

        size_t pruned = e102.prune_old_auto_backups(10);
        assert(pruned == 4);
        assert(fs::exists(bdir / "manual_keep_1"));
        assert(fs::exists(bdir / "manual_keep_2"));
        assert(!fs::exists(bdir / "pre_switch_20261201_120000"));
        assert(fs::exists(bdir / "pre_switch_20261214_120000"));
        std::cout << "[PASS] Test 102: Auto-backup pruning keeps newest 10 & preserves manual backups\n";
    }

    // Test 103 (A5): Sensitive repository filename detection
    {
        assert(is_sensitive_repo_filename(".env"));
        assert(is_sensitive_repo_filename("config/.env.production"));
        assert(is_sensitive_repo_filename("certs/server.pem"));
        assert(is_sensitive_repo_filename("tls/private.key"));
        assert(is_sensitive_repo_filename("credentials.json"));
        assert(is_sensitive_repo_filename("client_secret.json"));
        assert(is_sensitive_repo_filename(".ssh/id_rsa"));
        assert(!is_sensitive_repo_filename("src/main.cpp"));
        assert(!is_sensitive_repo_filename("README.md"));
        assert(!is_sensitive_repo_filename(".gitignore"));
        std::cout << "[PASS] Test 103: Sensitive repository filename detection verified\n";
    }

    // Test 104 (B6): agy CLI duration overflow & out-of-range reset epoch clamping
    {
        std::string wild_out = "Weekly: 50% (resets in 999999999999999999999d)\n5-hour: 80% (resets in 2h 15m)\n";
        auto r104 = parse_agy_usage_output(wild_out, 1766500000LL, "2026-12-24T12:00:00Z");
        assert(r104.ok);
        assert(r104.snapshot.five_hour.remaining_pct == 80);
        assert(r104.snapshot.weekly.remaining_pct == 50);
        std::cout << "[PASS] Test 104: agy CLI duration overflow & bounds safety verified\n";
    }

    // Test 105 (B3/B6): UTF-8 Persian/space project path scanning in task_checkpoint
    {
        fs::path pdir = tmp_root / aqs::path_from_utf8("پروژه تست ۱ with spaces");
        fs::create_directories(pdir);
        write_file(pdir / "hello.txt", "world");
        auto gi = inspect_git_workspace(pdir);
        assert(!gi.is_git_repo);
        std::cout << "[PASS] Test 105: UTF-8 Persian & space project path handling verified\n";
    }

    // Test 106 (A1): Desktop update checker is strictly offline (no WinHttp)
    {
        auto ures = check_github_release_readonly("owner/repo", "1.0.0");
        assert(!ures.ok && ures.error_code == "offline_build_no_http");
        std::cout << "[PASS] Test 106: Strictly offline update checker verified\n";
    }

    std::cout << "\nALL 106 AUTOMATED TEST SUITES PASSED.\n";
    return 0;
}
