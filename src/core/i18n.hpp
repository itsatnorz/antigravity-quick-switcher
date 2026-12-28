#pragma once

#include <string>
#include "version.hpp"
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace aqs {

enum class Language {
    English,
    Persian
};

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return L"";
#ifdef _WIN32
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], len);
    return out;
#else
    std::wstring out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(static_cast<wchar_t>(c));
    return out;
#endif
}

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return "";
#ifdef _WIN32
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &out[0], len, nullptr, nullptr);
    return out;
#else
    std::string out;
    out.reserve(w.size());
    for (wchar_t c : w) out.push_back(static_cast<char>(c & 0xFF));
    return out;
#endif
}


// Converts ASCII digits 0-9 to Persian digits ۰-۹ for UI display (UTF-16/wchar_t).
inline std::wstring to_persian_digits(const std::wstring& s) {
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

// Converts ASCII digits 0-9 to UTF-8 Persian digits ۰-۹.
inline std::string to_persian_digits_utf8(const std::string& s) {
    static const char* kFaDigits[10] = {
        "۰", "۱", "۲", "۳", "۴", "۵", "۶", "۷", "۸", "۹"
    };
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if (c >= '0' && c <= '9') {
            out += kFaDigits[c - '0'];
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

inline std::wstring localize_display_digits(const std::wstring& s, bool rtl) {
    return rtl ? to_persian_digits(s) : s;
}

inline std::wstring format_percent_localized(int pct, bool rtl) {
    if (rtl) {
        return to_persian_digits(std::to_wstring(pct)) + L"\u066A";
    }
    return std::to_wstring(pct) + L"%";
}

struct I18n {
    Language lang = Language::English;

    bool is_rtl() const { return lang == Language::Persian; }

    std::string code() const { return lang == Language::Persian ? "fa" : "en"; }

    void set_code(const std::string& c) {
        lang = (c == "fa" || c == "FA" || c == "persian") ? Language::Persian : Language::English;
    }

    std::string tr(const std::string& key) const {
        const auto& table = (lang == Language::Persian) ? fa_table() : en_table();
        auto it = table.find(key);
        if (it != table.end()) return it->second;
        auto it_en = en_table().find(key);
        return it_en != en_table().end() ? it_en->second : key;
    }

    std::wstring trw(const std::string& key) const {
        return utf8_to_wide(tr(key));
    }

    static const std::unordered_map<std::string, std::string>& en_table() {
        static const std::unordered_map<std::string, std::string> t = {
            {"app_title", "Antigravity Switcher"},
            {"app_window_title", "Antigravity Quick Switcher " AQS_VERSION_STR},
            {"lang_toggle", "فارسی"},
            {"theme_to_light", "Light"},
            {"theme_to_dark", "Dark"},
            {"theme_dark_blue", "Dark Blue"},
            {"theme_light_orange", "Light Orange"},
            {"dlg_theme_label", "Theme"},
            {"status_running", "Running"},
            {"status_stopped", "Stopped"},
            {"ide_label", "Antigravity IDE"},
            {"active_profile_label", "Selected:"},
            {"none_selected", "None"},
            {"switch_account", "Switch Account"},
            {"add_account", "Add Account"},
            {"settings", "Settings"},
            {"help", "Guide"},
            {"dlg_help_title", "Quick Guide & Security"},
            {"save_session", "Save"},
            {"rename", "Edit"},
            {"delete", "Delete"},
            {"state_active", "Active"},
            {"state_saved", "Saved"},
            {"state_empty", "Not saved"},
            {"hint_empty", "Sign in to Antigravity, close it, then click Save"},
            {"hint_isolated", "Isolated user-data folder"},
            {"status_ready", "Double-click any saved account to switch, or use the tray icon."},
            {"status_closing", "Closing Antigravity IDE safely..."},
            {"status_backing_up", "Creating safety backup..."},
            {"status_validating", "Checking profile integrity..."},
            {"status_restoring", "Activating profile..."},
            {"status_launching", "Launching Antigravity IDE..."},
            {"status_switched_verify", "Launched with \"%s\". Confirm the active Google account inside Antigravity."},
            {"status_saved_ok", "Saved current session to \"%s\"."},
            {"status_backup_ok", "Manual backup saved."},
            {"status_restore_ok", "Backup restored. Open Antigravity IDE to verify."},
            {"err_running_close", "Antigravity IDE is still running. Close it manually and try again."},
            {"err_exe_missing", "Antigravity IDE.exe not found. Set the path in Settings."},
            {"err_profile_empty", "\"%s\" has no saved session yet. Sign in via Antigravity, close it, then click Save."},
            {"err_validation_failed", "Profile failed integrity check. Switch cancelled without changes."},
            {"err_switch_rolled_back", "Switch failed and was automatically restored to the previous profile."},
            {"err_switch_failed", "Switch failed. Restore a backup from Settings."},
            {"err_max_profiles", "Maximum number of profiles (10) reached."},
            {"confirm_delete_title", "Delete Profile"},
            {"confirm_delete_msg", "Delete \"%s\" and its local snapshot? Your backups will remain untouched."},
            {"confirm_overwrite_title", "Update Saved Session?"},
            {"confirm_overwrite_msg", "\"%s\" already has a saved session. Replace it with the current Antigravity session?"},
            {"confirm_backup_overwrite_title", "Overwrite Backup?"},
            {"confirm_backup_overwrite_msg", "Backup \"%s\" already exists. Replace it?"},
            {"dlg_add_title", "New Account"},
            {"dlg_rename_title", "Edit Account"},
            {"dlg_profile_name", "Account name"},
            {"dlg_profile_note", "Short note or email (optional)"},
            {"dlg_ok", "Save"},
            {"dlg_cancel", "Cancel"},
            {"dlg_settings_title", "Settings & Backups"},
            {"dlg_exe_path", "Antigravity IDE executable"},
            {"dlg_data_dir", "Antigravity user data folder"},
            {"dlg_switch_mode", "Switching method"},
            {"mode_snapshot", "Profile Snapshot Swap (Recommended)"},
            {"mode_isolated", "Isolated --user-data-dir profiles"},
            {"dlg_autodetect", "Auto-Detect"},
            {"dlg_browse", "Browse..."},
            {"dlg_backup_now", "Back Up Now"},
            {"dlg_restore_backup", "Restore Selected"},
            {"dlg_open_backups", "Open Folder"},
            {"dlg_prune_backups", "Prune Old"},
            {"dlg_backups_label", "Local backups"},
            {"dlg_close", "Close"},
            {"dlg_save_settings", "Save"},
            {"err_close_before_capture", "Close Antigravity IDE completely before saving or restoring a profile."},
            {"tray_show", "Show Window"},
            {"tray_exit", "Exit"},
            {"tray_switch_header", "Quick Switch"},
            {"usage_btn", "Usage"},
            {"dlg_usage_title", "Models & Usage Snapshot"},
            {"usage_paste_hint", "Paste text from Antigravity IDE (Settings > Models & Usage):"},
            {"usage_parse_save", "Parse & Save"},
            {"usage_read_local", "Check Local Config"},
            {"usage_copy_agy_cmd", "Copy agy install command"},
            {"usage_clear", "Clear"},
            {"usage_weekly", "Weekly"},
            {"usage_5h", "5-Hour"},
            {"usage_plan", "Plan"},
            {"usage_overages", "AI Credit Overages"},
            {"usage_unknown", "Unknown"},
            {"usage_disabled", "Disabled"},
            {"usage_enabled", "Enabled"},
            {"prov_user", "User Captured"},
            {"prov_est", "Estimated"},
            {"prov_local", "Local Config"},
            {"usage_stale", "Refresh needed"},
            {"usage_captured_at", "Captured:"},
            {"usage_resets_in", "Est. reset:"},
            {"usage_reset_passed", "Reset window passed — recheck in IDE"},
            {"usage_saved_ok", "Usage snapshot saved (User Captured)."},
            {"usage_parse_empty", "No recognizable usage fields found in pasted text."},
            {"usage_local_found", "Local overages setting verified from %s."},
            {"usage_local_none", "No explicit overages key found in allowlisted local config (Unknown)."},
            {"usage_exhausted", "Exhausted"},
            {"rec_card_tag", "Recommended"},
            {"rec_banner_title", "Recommended: Switch to \"%s\""},
            {"rec_no_cand_title", "Quota Exhausted — No Healthy Alternative"},
            {"rec_reason_weekly", "\"%s\" hit 0% Weekly quota"},
            {"rec_reason_5h", "\"%s\" hit 0% 5-Hour quota"},
            {"rec_reason_both", "\"%s\" hit 0% Weekly & 5-Hour quota"},
            {"rec_no_cand_hint", "Refresh Usage on another saved account to see recommendations."},
            {"rec_btn_review_switch", "Review & Switch"},
            {"confirm_rec_switch_title", "Confirm Recommended Switch"},
            {"confirm_rec_switch_prompt", "Switch Antigravity IDE to \"%s\" now?"},
            {"checkpoints_btn", "Tasks"},
            {"dlg_checkpoints_title", "Task Recovery & Checkpoints"},
            {"dlg_new_chk_title", "Create Task Checkpoint"},
            {"chk_project_path", "Project workspace folder (optional for read-only Git status)"},
            {"chk_scan_git", "Scan Git"},
            {"chk_task_desc", "Short task description"},
            {"chk_last_prompt", "Last prompt (optional)"},
            {"chk_next_steps", "Next steps (optional)"},
            {"chk_notes", "Recovery notes (optional)"},
            {"chk_git_preview", "Read-only Git preview:"},
            {"chk_honest_note", "Saves local notes & read-only Git status only. Never modifies project files or recovers hidden AI chat state."},
            {"chk_save_btn", "Save & Copy Prompt"},
            {"chk_skip_btn", "Skip"},
            {"chk_new_btn", "New Checkpoint"},
            {"chk_copy_btn", "Copy Recovery Prompt"},
            {"chk_copied_ok", "Recovery prompt copied to clipboard."},
            {"chk_saved_ok", "Task checkpoint saved locally."},
            {"chk_save_failed", "Failed to save task checkpoint locally. Previous checkpoints were preserved."},
            {"chk_delete_failed", "Failed to update checkpoints file. Previous checkpoints were preserved."},
            {"chk_switch_aborted", "Account switch aborted because the checkpoint was not saved."},
            {"chk_deleted_ok", "Checkpoint metadata deleted (project files untouched)."},
            {"chk_list_label", "Saved checkpoints (local only)"},
            {"chk_prompt_label", "Copyable recovery prompt for Antigravity IDE"},
            {"chk_empty_list", "No checkpoints saved yet. Click New Checkpoint to record your current task."},
            {"chk_need_desc", "Enter a short task description or scan a project folder before saving."},
            {"chk_preswitch_title", "Pre-Switch Task Checkpoint"},
            {"chk_preswitch_msg", "Create a local Task Recovery Checkpoint before switching to \"%s\"?\n\nWhat will be saved locally:\n• Your task description, last prompt, next steps, and notes\n• Project path, active account, and timestamp\n• Read-only Git branch, latest commit, and changed files (if available)\n\nClick Yes to create a checkpoint, No to switch directly, or Cancel to abort."},
            {"analytics_btn", "Analytics"},
            {"dlg_analytics_title", "Quota Analytics & Comparison"},
            {"usage_low_limit", "Low"},
            {"ana_col_account", "Account"},
            {"ana_col_weekly", "Weekly"},
            {"ana_col_5h", "5-Hour"},
            {"ana_col_trend", "Trend"},
            {"ana_col_status", "Status"},
            {"ana_status_healthy", "Healthy"},
            {"ana_status_low", "Approaching Limit"},
            {"ana_status_exhausted", "Exhausted"},
            {"ana_status_stale", "Refresh Needed"},
            {"ana_status_unknown", "Unknown"},
            {"ana_trend_insufficient", "Need 2+ captures"},
            {"ana_trend_decreasing", "Decreasing"},
            {"ana_trend_stable", "Stable"},
            {"ana_trend_increasing", "Increased"},
            {"ana_chart_title", "Consumption History"},
            {"ana_chart_empty", "Not enough real captures yet (at least 2 Usage captures required to plot a real trend)."},
            {"ana_legend_weekly", "Weekly %"},
            {"ana_legend_5h", "5-Hour %"},
            {"ana_legend_warn", "20% warning"},
            {"ana_honest_note", "Plots only real User Captured snapshots. Weekly & 5-Hour remain separate; Estimated resets shown only when valid."},
            {"ana_select_hint", "Click any account row above to inspect its history chart."},
            {"chk_search_placeholder", "Search checkpoints (task, project, account, branch)..."},
            {"chk_export_btn", "Export"},
            {"chk_import_btn", "Import"},
            {"chk_export_ok", "Checkpoints exported safely (sensitive tokens redacted)."},
            {"chk_export_failed", "Export failed. Check destination path and permissions."},
            {"chk_import_ok", "Imported %s checkpoint(s) safely."},
            {"chk_import_none", "No new checkpoints found in file (all IDs already exist)."},
            {"chk_import_failed", "Import rejected: invalid or unsafe JSON. Existing checkpoints preserved."},
            {"chk_no_matches", "No checkpoints match your search filter."},
            {"history_btn", "History"},
            {"dlg_history_title", "Switch History & Unified Backup"},
            {"hist_col_time", "Time"},
            {"hist_col_route", "From → To"},
            {"hist_col_trigger", "Trigger"},
            {"hist_col_outcome", "Result"},
            {"hist_trig_manual", "Manual"},
            {"hist_trig_rec", "Recommended"},
            {"hist_out_switched", "Switched"},
            {"hist_out_cancelled", "Cancelled"},
            {"hist_out_chk_fail", "Checkpoint failed"},
            {"hist_out_failed", "Failed"},
            {"hist_empty", "No switch events recorded yet."},
            {"hist_export_backup", "Export Backup"},
            {"hist_restore_backup", "Restore Backup"},
            {"hist_backup_hint", "Exports/restores settings, checkpoints, quota history & switch history only (never passwords or session DBs)."},
            {"hist_export_ok", "Unified metadata backup exported safely (tokens redacted)."},
            {"hist_export_fail", "Failed to export backup. Check destination path."},
            {"hist_restore_confirm_title", "Overwrite Existing Metadata?"},
            {"hist_restore_confirm_msg", "Restoring this backup will replace your current settings, checkpoints, and history files. Continue?"},
            {"hist_restore_ok", "Unified backup restored safely. Settings reloaded."},
            {"hist_restore_fail", "Restore rejected: invalid or unsafe backup file. Existing data preserved."},
            {"upd_check_btn", "Check Updates"},
            {"upd_up_to_date", "You are running the latest version (%s)."},
            {"upd_available_title", "Update Available"},
            {"upd_available_msg", "A newer release (%s) is available on GitHub.\nNo files are downloaded automatically. Open the official release page in your browser?"},
            {"upd_offline_err", "Could not check for updates (offline or unavailable)."},
            {"usage_auto_cli", "Auto-Read IDE"},
            {"usage_cli_ok", "Quota read automatically from official Antigravity CLI (agy)."},
            {"usage_cli_missing", "Antigravity CLI (agy) not found in PATH. Install CLI or paste Models & Usage text below."},
            {"usage_cli_empty", "Antigravity CLI returned no quota data (sign in to IDE or paste text below)."}
        };
        return t;
    }

    static const std::unordered_map<std::string, std::string>& fa_table() {
        static const std::unordered_map<std::string, std::string> t = {
            {"app_title", "آنتی‌گرویتی سوئیچر"},
            {"app_window_title", "Antigravity Quick Switcher " AQS_VERSION_STR},
            {"lang_toggle", "EN"},
            {"theme_to_light", "روشن"},
            {"theme_to_dark", "تیره"},
            {"theme_dark_blue", "دارک آبی"},
            {"theme_light_orange", "روشن سفید نارنجی"},
            {"dlg_theme_label", "تم ظاهری"},
            {"status_running", "در حال اجرا"},
            {"status_stopped", "متوقف"},
            {"ide_label", "Antigravity IDE"},
            {"active_profile_label", "انتخاب‌شده:"},
            {"none_selected", "هیچ‌کدام"},
            {"switch_account", "تغییر حساب"},
            {"add_account", "افزودن حساب"},
            {"settings", "تنظیمات"},
            {"help", "راهنما"},
            {"dlg_help_title", "راهنمای سریع و امنیت"},
            {"save_session", "ذخیره"},
            {"rename", "ویرایش"},
            {"delete", "حذف"},
            {"state_active", "فعال"},
            {"state_saved", "ذخیره‌شده"},
            {"state_empty", "ذخیره‌نشده"},
            {"hint_empty", "در Antigravity وارد شوید، ببندیدش و دکمه ذخیره را بزنید"},
            {"hint_isolated", "پوشه داده مجزا (--user-data-dir)"},
            {"status_ready", "روی هر حساب ذخیره‌شده دوبار کلیک کنید یا از آیکون کنار ساعت استفاده کنید."},
            {"status_closing", "در حال بستن ایمن Antigravity IDE..."},
            {"status_backing_up", "در حال تهیه پشتیبان ایمن..."},
            {"status_validating", "در حال بررسی سلامت پروفایل..."},
            {"status_restoring", "در حال فعال‌سازی پروفایل..."},
            {"status_launching", "در حال اجرای Antigravity IDE..."},
            {"status_switched_verify", "با پروفایل «%s» اجرا شد. حساب فعال را در داخل Antigravity چک کنید."},
            {"status_saved_ok", "نشست فعلی در «%s» ذخیره شد."},
            {"status_backup_ok", "نسخه پشتیبان ذخیره شد."},
            {"status_restore_ok", "پشتیبان بازیابی شد. Antigravity IDE را باز کنید."},
            {"err_running_close", "Antigravity IDE هنوز باز است. دستی ببندید و دوباره تلاش کنید."},
            {"err_exe_missing", "فایل Antigravity IDE.exe پیدا نشد. از تنظیمات مسیر را مشخص کنید."},
            {"err_profile_empty", "«%s» هنوز نشستی ندارد. در Antigravity وارد شوید، ببندیدش و ذخیره را بزنید."},
            {"err_validation_failed", "فایل‌های پروفایل آسیب دیده است. عملیات بدون تغییر لغو شد."},
            {"err_switch_rolled_back", "تغییر حساب ناموفق بود و پروفایل قبلی خودکار برگردانده شد."},
            {"err_switch_failed", "تغییر حساب ناموفق بود. از تنظیمات یک پشتیبان بازیابی کنید."},
            {"err_max_profiles", "حداکثر ۱۰ پروفایل قابل ثبت است."},
            {"confirm_delete_title", "حذف پروفایل"},
            {"confirm_delete_msg", "«%s» و نسخه محلی آن حذف شود؟ پشتیبان‌های قبلی حفظ می‌شوند."},
            {"confirm_overwrite_title", "به‌روزرسانی نشست؟"},
            {"confirm_overwrite_msg", "«%s» از قبل ذخیره شده است. با نشست فعلی جایگزین شود؟"},
            {"confirm_backup_overwrite_title", "بازنویسی پشتیبان؟"},
            {"confirm_backup_overwrite_msg", "پشتیبان «%s» وجود دارد. جایگزین شود؟"},
            {"dlg_add_title", "حساب جدید"},
            {"dlg_rename_title", "ویرایش حساب"},
            {"dlg_profile_name", "نام حساب"},
            {"dlg_profile_note", "یادداشت کوتاه یا ایمیل (اختیاری)"},
            {"dlg_ok", "ذخیره"},
            {"dlg_cancel", "انصراف"},
            {"dlg_settings_title", "تنظیمات و پشتیبان‌ها"},
            {"dlg_exe_path", "مسیر فایل اجرایی Antigravity IDE"},
            {"dlg_data_dir", "پوشه داده‌های کاربری Antigravity"},
            {"dlg_switch_mode", "روش تغییر حساب"},
            {"mode_snapshot", "جایگزینی نشست و کلید محلی (پیشنهادی)"},
            {"mode_isolated", "پروفایل‌های مجزا با --user-data-dir"},
            {"dlg_autodetect", "تشخیص خودکار"},
            {"dlg_browse", "انتخاب..."},
            {"dlg_backup_now", "پشتیبان‌گیری"},
            {"dlg_restore_backup", "بازیابی انتخاب‌شده"},
            {"dlg_open_backups", "باز کردن پوشه"},
            {"dlg_prune_backups", "پاکسازی قدیمی‌ها"},
            {"dlg_backups_label", "نسخه‌های پشتیبان محلی"},
            {"dlg_close", "بستن"},
            {"dlg_save_settings", "ذخیره"},
            {"err_close_before_capture", "لطفاً قبل از ذخیره یا بازیابی، Antigravity IDE را کامل ببندید."},
            {"tray_show", "نمایش پنجره"},
            {"tray_exit", "خروج"},
            {"tray_switch_header", "تغییر سریع"},
            {"usage_btn", "مصرف"},
            {"dlg_usage_title", "وضعیت مصرف و سهمیه"},
            {"usage_paste_hint", "متن بخش Settings > Models & Usage را از Antigravity اینجا جای‌گذاری کنید:"},
            {"usage_parse_save", "پردازش و ذخیره"},
            {"usage_read_local", "بررسی تنظیم محلی"},
            {"usage_copy_agy_cmd", "کپی دستور نصب agy"},
            {"usage_clear", "پاک کردن"},
            {"usage_weekly", "هفتگی"},
            {"usage_5h", "۵ ساعته"},
            {"usage_plan", "پلن"},
            {"usage_overages", "اعتبار اضافه AI"},
            {"usage_unknown", "نامشخص"},
            {"usage_disabled", "غیرفعال"},
            {"usage_enabled", "فعال"},
            {"prov_user", "ثبت کاربر"},
            {"prov_est", "تخمینی"},
            {"prov_local", "تنظیم محلی"},
            {"usage_stale", "نیاز به بررسی"},
            {"usage_captured_at", "زمان ثبت:"},
            {"usage_resets_in", "ریست تخمینی:"},
            {"usage_reset_passed", "زمان ریست گذشته — در IDE بررسی کنید"},
            {"usage_saved_ok", "وضعیت مصرف ذخیره شد (ثبت کاربر)."},
            {"usage_parse_empty", "مقدار معتبری در متن جای‌گذاری‌شده پیدا نشد."},
            {"usage_local_found", "تنظیم اعتبار اضافه از فایل محلی %s خوانده شد."},
            {"usage_local_none", "کلید صریحی در فایل‌های مجاز محلی پیدا نشد (نامشخص ماند)."},
            {"usage_exhausted", "تمام‌شده"},
            {"rec_card_tag", "پیشنهادی"},
            {"rec_banner_title", "پیشنهاد: تغییر به «%s»"},
            {"rec_no_cand_title", "سهمیه تمام شد — جایگزین سالمی یافت نشد"},
            {"rec_reason_weekly", "سهمیه هفتگی «%s» به ۰٪ رسید"},
            {"rec_reason_5h", "سهمیه ۵ ساعته «%s» به ۰٪ رسید"},
            {"rec_reason_both", "سهمیه هفتگی و ۵ ساعته «%s» به ۰٪ رسید"},
            {"rec_no_cand_hint", "وضعیت مصرف سایر حساب‌های ذخیره‌شده را به‌روزرسانی کنید."},
            {"rec_btn_review_switch", "بررسی و تغییر"},
            {"confirm_rec_switch_title", "تأیید تغییر حساب پیشنهادی"},
            {"confirm_rec_switch_prompt", "آیا می‌خواهید Antigravity IDE به حساب «%s» تغییر یابد؟"},
            {"checkpoints_btn", "تسک‌ها"},
            {"dlg_checkpoints_title", "بازیابی تسک و چک‌پوینت‌ها"},
            {"dlg_new_chk_title", "ثبت چک‌پوینت تسک"},
            {"chk_project_path", "پوشه پروژه (اختیاری برای خواندن وضعیت فقط‌خواندنی Git)"},
            {"chk_scan_git", "بررسی Git"},
            {"chk_task_desc", "شرح کوتاه تسک فعلی"},
            {"chk_last_prompt", "آخرین پرامپت (اختیاری)"},
            {"chk_next_steps", "مراحل بعدی (اختیاری)"},
            {"chk_notes", "یادداشت‌های بازیابی (اختیاری)"},
            {"chk_git_preview", "پیش‌نمایش فقط‌خواندنی Git:"},
            {"chk_honest_note", "با ذخیره چک‌پوینت، پرامپت ادامه کار + وضعیت فقط‌خواندنی Git خودکار در کلیپ‌بورد کپی می‌شود تا در اکانت جدید فقط Ctrl+V بزنید."},
            {"chk_save_btn", "ذخیره و کپی پرامپت"},
            {"chk_skip_btn", "رد شدن"},
            {"chk_new_btn", "چک‌پوینت جدید"},
            {"chk_copy_btn", "کپی پرامپت بازیابی"},
            {"chk_copied_ok", "پرامپت بازیابی در کلیپ‌بورد کپی شد."},
            {"chk_saved_ok", "چک‌پوینت تسک به صورت محلی ذخیره شد."},
            {"chk_save_failed", "ذخیره محلی چک‌پوینت تسک ناموفق بود. چک‌پوینت‌های قبلی بدون تغییر حفظ شدند."},
            {"chk_delete_failed", "به‌روزرسانی فایل چک‌پوینت‌ها ناموفق بود. چک‌پوینت‌های قبلی حفظ شدند."},
            {"chk_switch_aborted", "تغییر حساب انجام نشد زیرا چک‌پوینت ذخیره نشد."},
            {"chk_deleted_ok", "اطلاعات چک‌پوینت حذف شد (فایل‌های پروژه دست‌نخورده ماندند)."},
            {"chk_list_label", "چک‌پوینت‌های ذخیره‌شده (فقط محلی)"},
            {"chk_prompt_label", "پرامپت قابل کپی برای ادامه کار در Antigravity IDE"},
            {"chk_empty_list", "هنوز چک‌پوینتی ثبت نشده است. برای ثبت تسک فعلی «چک‌پوینت جدید» را بزنید."},
            {"chk_need_desc", "لطفاً شرح کوتاه تسک را وارد کنید یا پوشه پروژه را انتخاب کنید."},
            {"chk_preswitch_title", "چک‌پوینت پیش از تغییر حساب"},
            {"chk_preswitch_msg", "آیا پیش از تغییر حساب به «%s» یک چک‌پوینت محلی برای بازیابی تسک ثبت شود؟\n\nموارد ذخیره‌شده به صورت محلی:\n• شرح تسک، آخرین پرامپت، مراحل بعدی و یادداشت‌ها\n• مسیر پروژه، حساب فعال و زمان ثبت\n• شاخه Git، آخرین کامیت و لیست فایل‌های تغییریافته (فقط‌خواندنی)\n\nبرای ثبت چک‌پوینت «بله»، برای تغییر مستقیم «خیر» و برای لغو «انصراف» را بزنید."},
            {"analytics_btn", "آمار"},
            {"dlg_analytics_title", "آمار و مقایسه سهمیه حساب‌ها"},
            {"usage_low_limit", "نزدیک محدودیت"},
            {"ana_col_account", "حساب"},
            {"ana_col_weekly", "هفتگی"},
            {"ana_col_5h", "۵ ساعته"},
            {"ana_col_trend", "روند"},
            {"ana_col_status", "وضعیت"},
            {"ana_status_healthy", "سالم"},
            {"ana_status_low", "نزدیک محدودیت"},
            {"ana_status_exhausted", "تمام‌شده"},
            {"ana_status_stale", "نیاز به بررسی"},
            {"ana_status_unknown", "نامشخص"},
            {"ana_trend_insufficient", "نیاز به ۲+ ثبت"},
            {"ana_trend_decreasing", "کاهشی"},
            {"ana_trend_stable", "ثابت"},
            {"ana_trend_increasing", "افزایشی"},
            {"ana_chart_title", "نمودار تاریخچه مصرف"},
            {"ana_chart_empty", "هنوز داده واقعی کافی ثبت نشده است (برای رسم نمودار حداقل ۲ بار ثبت مصرف لازم است)."},
            {"ana_legend_weekly", "سهمیه هفتگی"},
            {"ana_legend_5h", "سهمیه ۵ ساعته"},
            {"ana_legend_warn", "آستانه هشدار ۲۰٪"},
            {"ana_honest_note", "فقط داده‌های واقعی ثبت‌شده توسط کاربر نمایش داده می‌شوند. هفتگی و ۵ ساعته جدا هستند و زمان ریست فقط در صورت اعتبار نمایش داده می‌شود."},
            {"ana_select_hint", "برای مشاهده نمودار تاریخچه، روی ردیف هر حساب کلیک کنید."},
            {"chk_search_placeholder", "جستجوی چک‌پوینت‌ها (تسک، پروژه، حساب، شاخه)..."},
            {"chk_export_btn", "خروجی"},
            {"chk_import_btn", "ورودی"},
            {"chk_export_ok", "چک‌پوینت‌ها با موفقیت و با سانسور توکن‌های حساس خروجی گرفته شدند."},
            {"chk_export_failed", "خروجی گرفتن ناموفق بود. مسیر و دسترسی فایل را بررسی کنید."},
            {"chk_import_ok", "تعداد %s چک‌پوینت با موفقیت و پس از اعتبارسنجی وارد شد."},
            {"chk_import_none", "چک‌پوینت جدیدی در فایل نبود (همه شناسه‌ها از قبل وجود دارند)."},
            {"chk_import_failed", "ورودی رد شد: فایل JSON نامعتبر یا ناایمن است. چک‌پوینت‌های قبلی حفظ شدند."},
            {"chk_no_matches", "هیچ چک‌پوینتی با عبارت جستجو مطابقت ندارد."},
            {"history_btn", "تاریخچه"},
            {"dlg_history_title", "تاریخچه تغییر حساب و پشتیبان یکپارچه"},
            {"hist_col_time", "زمان"},
            {"hist_col_route", "از ← به"},
            {"hist_col_trigger", "نوع"},
            {"hist_col_outcome", "نتیجه"},
            {"hist_trig_manual", "دستی"},
            {"hist_trig_rec", "پیشنهادی"},
            {"hist_out_switched", "انجام شد"},
            {"hist_out_cancelled", "لغو شد"},
            {"hist_out_chk_fail", "خطای چک‌پوینت"},
            {"hist_out_failed", "ناموفق"},
            {"hist_empty", "هنوز هیچ رویداد تغییر حسابی ثبت نشده است."},
            {"hist_export_backup", "خروجی پشتیبان"},
            {"hist_restore_backup", "بازیابی پشتیبان"},
            {"hist_backup_hint", "فقط تنظیمات، چک‌پوینت‌ها و تاریخچه ذخیره/بازیابی می‌شوند (هرگز رمز یا پایگاه داده نشست شامل نمی‌شود)."},
            {"hist_export_ok", "پشتیبان یکپارچه با موفقیت و با سانسور توکن‌های حساس ذخیره شد."},
            {"hist_export_fail", "ذخیره پشتیبان ناموفق بود. مسیر فایل را بررسی کنید."},
            {"hist_restore_confirm_title", "بازنویسی اطلاعات فعلی؟"},
            {"hist_restore_confirm_msg", "بازیابی این پشتیبان فایل‌های تنظیمات، چک‌پوینت‌ها و تاریخچه فعلی را جایگزین می‌کند. ادامه می‌دهید؟"},
            {"hist_restore_ok", "پشتیبان یکپارچه با موفقیت بازیابی شد و تنظیمات بارگذاری گردید."},
            {"hist_restore_fail", "بازیابی رد شد: فایل پشتیبان نامعتبر یا ناایمن است. داده‌های قبلی حفظ شدند."},
            {"upd_check_btn", "بررسی آپدیت"},
            {"upd_up_to_date", "شما از آخرین نسخه برنامه (%s) استفاده می‌کنید."},
            {"upd_available_title", "نسخه جدید در دسترس است"},
            {"upd_available_msg", "نسخه جدیدتری (%s) روی GitHub منتشر شده است.\nهیچ فایلی خودکار دانلود یا نصب نمی‌شود. صفحه رسمی انتشار در مرورگر باز شود؟"},
            {"upd_offline_err", "امکان بررسی آپدیت وجود نداشت (آفلاین یا در دسترس نیست)."},
            {"usage_auto_cli", "خواندن خودکار"},
            {"usage_cli_ok", "سهمیه به‌صورت خودکار از CLI رسمی Antigravity (agy) خوانده و ذخیره شد."},
            {"usage_cli_missing", "دستور agy در سیستم یافت نشد. CLI را نصب کنید یا متن Models & Usage را پایین جای‌گذاری کنید."},
            {"usage_cli_empty", "داده سهمیه‌ای از CLI دریافت نشد (در IDE وارد شوید یا متن را پایین جای‌گذاری کنید)."}
        };
        return t;
    }
};

} // namespace aqs
