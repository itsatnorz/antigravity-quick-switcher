#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>

#include "../core/i18n.hpp"
#include "../core/account_advisor.hpp"
#include "../core/profile_engine.hpp"
#include "../core/profile_search.hpp"
#include "../core/agy_cli_quota.hpp"
#include "../core/account_plan.hpp"
#include <string>
#include <vector>

namespace aqs {

class MainWindow {
public:
    MainWindow(ProfileEngine& engine, IPlatformOps& platform);
    ~MainWindow();

    bool create(HINSTANCE hInstance, int nCmdShow);
    int run_message_loop();
    void focus_and_switch_account(const std::string& profile_id);

private:
    enum class ZoneKind {
        None,
        History,
        Analytics,
        Checkpoints,
        Help,
        ThemeToggle,
        LangToggle,
        Settings,
        SwitchAccount,
        AddAccount,
        CardSelect,
        CardUsage,
        CardSave,
        CardRename,
        CardDelete,
        RecommendationSwitch,
        SortToggle
    };

    struct HitZone {
        ZoneKind kind = ZoneKind::None;
        std::string profile_id;
        Gdiplus::RectF rect;
    };

    ProfileEngine& engine_;
    IPlatformOps& platform_;
    I18n i18n_;

    HWND hwnd_ = nullptr;
    HINSTANCE hinst_ = nullptr;
    NOTIFYICONDATAW nid_{};
    bool tray_added_ = false;

    bool antigravity_running_ = false;
    bool busy_ = false;
    int scroll_y_ = 0;
    int max_scroll_y_ = 0;

    std::string active_profile_id_;   // Last actually switched/active account
    std::string selected_profile_id_; // Currently highlighted card in UI
    std::string status_text_;
    bool status_is_error_ = false;
    bool status_is_verify_ = false;

    std::vector<HitZone> zones_;
    int hovered_zone_idx_ = -1;
    float intro_anim_ = 0.0f;
    int pulse_tick_ = 0;

    // v1.1.0 Quick Search, Smart Sorting & Global Hotkey (Ctrl+Alt+S)
    HWND edit_search_ = nullptr;
    HFONT search_font_ = nullptr;
    HBRUSH search_brush_ = nullptr;
    std::string search_query_;
    ProfileSortMode sort_mode_ = ProfileSortMode::ManualOrder;
    std::vector<size_t> visible_indices_;
    bool hotkey_registered_ = false;

    // v1.4.0 Background Auto-Quota Sync & Post-Reset Recovery
    bool bg_sync_in_flight_ = false;
    int64_t last_bg_sync_epoch_ = 0;
    bool pending_post_launch_sync_ = false;
    int post_launch_ticks_ = 0;
    int64_t last_vscdb_mtime_ = 0;
    int64_t activity_sync_due_epoch_ = 0;

    // v1.0.0 Cached UI stores (avoid disk reads on every WM_PAINT), TaskbarCreated & agy hint
    UINT wm_taskbar_created_ = 0;
    bool agy_cli_missing_ = false;
    CliAccountBindingStore cached_bindings_;
    int64_t cached_bindings_mtime_ = -1;
    AccountPlanStore cached_plans_;
    int64_t cached_plans_mtime_ = -1;
    void refresh_cached_stores_if_needed();

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    void init_tray_icon();
    void update_window_chrome();
    void remove_tray_icon();
    void show_tray_menu();

    void rebuild_layout(float client_w, float client_h);
    void paint(HDC hdc);
    void draw_rounded_button(Gdiplus::Graphics& g,
                             const Gdiplus::RectF& r,
                             const std::wstring& label,
                             const Gdiplus::Color& fill,
                             const Gdiplus::Color& border,
                             const Gdiplus::Color& text_col,
                             float radius,
                             float font_pt,
                             bool bold,
                             bool rtl);

    void refresh_running_status();
    void trigger_background_quota_sync(bool force_now = false);
    void on_background_quota_sync_done(LPARAM lp);
    void show_tray_balloon(const std::wstring& title, const std::wstring& body);
    void set_status(const std::string& utf8_msg, bool is_error = false, bool is_verify = false);
    std::string format_with_arg(const std::string& key, const std::string& arg) const;

    void on_open_history();
    void on_open_analytics();
    void on_open_checkpoints();
    void on_open_help();
    void on_toggle_theme();
    void on_toggle_language();
    void on_open_settings();
    void on_add_account();
    void on_rename_account(const std::string& profile_id);
    void on_delete_account(const std::string& profile_id);
    void on_open_usage(const std::string& profile_id);
    void on_save_current_session(const std::string& profile_id);
    void on_switch_account(const std::string& profile_id);
    void on_confirm_recommended_switch(const std::string& target_profile_id);
    RecommendationResult current_recommendation() const;
    std::string format_recommendation_reason(const RecommendationResult& rec) const;

    int hit_test(float x, float y) const;
};

} // namespace aqs
