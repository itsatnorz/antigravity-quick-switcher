#include "dialogs.hpp"
#include "dialog_helpers.hpp"
#include "../core/account_plan.hpp"
#include "theme.hpp"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>
#include <vector>

namespace aqs {

using dlg_detail::browse_for_exe;
using dlg_detail::browse_for_folder;
using dlg_detail::create_ui_font;
using dlg_detail::hit_rect;
using dlg_detail::run_modal_loop;

namespace {

std::wstring friendly_backup_title(const std::string& raw, bool rtl) {
    if (raw.rfind("pre_switch_", 0) == 0) return rtl ? L"پشتیبان خودکار" : L"Auto-Snapshot";
    if (raw.rfind("pre_save_", 0) == 0)   return rtl ? L"پشتیبان پیش از ذخیره" : L"Pre-Save Snapshot";
    if (raw.rfind("manual", 0) == 0)      return rtl ? L"پشتیبان دستی" : L"Manual Backup";
    return utf8_to_wide(raw);
}

// ---------- Liquid Glass 4.1 Settings & Backups Dialog (Fixed RTL + Dual Theme) ----------

enum SettingsBtnId {
    SBTN_NONE = 0,
    SBTN_EXE_BROWSE,
    SBTN_DATA_BROWSE,
    SBTN_AUTODETECT,
    SBTN_AUTOSYNC_CYCLE,
    SBTN_THEME_DARK_BLUE,
    SBTN_THEME_LIGHT_ORANGE,
    SBTN_MODE_SNAPSHOT,
    SBTN_MODE_ISOLATED,
    SBTN_BACKUP_NOW,
    SBTN_RESTORE,
    SBTN_OPEN_DIR,
    SBTN_PRUNE_BACKUPS,
    SBTN_SAVE,
    SBTN_CLOSE
};

struct SettingsBtn {
    SettingsBtnId id;
    std::string label_key;
    Gdiplus::RectF rect;
    bool primary = false;
};

struct SettingsDlgState {
    const I18n* i18n = nullptr;
    ProfileEngine* engine = nullptr;
    IPlatformOps* platform = nullptr;
    std::string* status_msg = nullptr;
    bool changed = false;
    bool done = false;

    SwitchMode selected_mode = SwitchMode::SnapshotSwap;
    int auto_sync_min = 3;
    std::string selected_theme = "dark_blue";
    std::string original_theme = "dark_blue";

    HWND edit_exe = nullptr;
    HWND edit_data = nullptr;
    std::vector<BackupEntry> backups;
    int selected_backup_idx = -1;
    int hovered_backup_idx = -1;
    int backup_scroll_y = 0;

    float client_w = 580.0f;
    Gdiplus::RectF well_exe{};
    Gdiplus::RectF well_data{};
    Gdiplus::RectF bak_card{};
    float bak_rows_top = 368.0f;
    float bak_row_h = 46.0f;

    std::vector<SettingsBtn> buttons;
    SettingsBtnId hovered = SBTN_NONE;
    float mode_anim = 1.0f;
    float pulse_t = 0.0f;

    HFONT font = nullptr;
    HBRUSH input_brush = nullptr;
};

void refresh_backups(SettingsDlgState* st) {
    st->backups = st->engine->list_backups();
    if (!st->backups.empty()) {
        if (st->selected_backup_idx < 0 ||
            st->selected_backup_idx >= static_cast<int>(st->backups.size())) {
            st->selected_backup_idx = 0;
        }
    } else {
        st->selected_backup_idx = -1;
    }
    st->backup_scroll_y = 0;
}

void build_settings_layout(SettingsDlgState* st, float fw) {
    st->client_w = fw;
    bool rtl = st->i18n->is_rtl();
    const float pad = 24.0f;
    const float browse_w = 98.0f;
    const float gap = 10.0f;
    const float well_w = fw - pad * 2.0f - browse_w - gap;

    // Logical LTR coordinates, then cleanly mirrored once via mirror_rect (no WS_EX_LAYOUTRTL conflict!)
    st->well_exe  = theme::mirror_rect(Gdiplus::RectF(pad, 42.0f,  well_w, 36.0f), fw, rtl);
    st->well_data = theme::mirror_rect(Gdiplus::RectF(pad, 112.0f, well_w, 36.0f), fw, rtl);

    float full_w = fw - pad * 2.0f;
    float half_seg = (full_w - 12.0f) * 0.5f;

    st->bak_card = Gdiplus::RectF(pad, 360.0f, full_w, 178.0f);
    st->bak_rows_top = 402.0f;

    float act_w = (full_w - 24.0f) / 4.0f;
    float mode_card_w = (full_w - 10.0f) * 0.5f;

    st->buttons = {
        {SBTN_EXE_BROWSE,         "dlg_browse",         theme::mirror_rect({pad + well_w + gap, 42.0f,  browse_w, 36.0f}, fw, rtl), false},
        {SBTN_DATA_BROWSE,        "dlg_browse",         theme::mirror_rect({pad + well_w + gap, 112.0f, browse_w, 36.0f}, fw, rtl), false},
        {SBTN_AUTODETECT,         "dlg_autodetect",     theme::mirror_rect({pad, 158.0f, 134.0f, 30.0f}, fw, rtl), false},
        {SBTN_AUTOSYNC_CYCLE,     "dlg_autosync",       theme::mirror_rect({pad + 144.0f, 158.0f, full_w - 144.0f, 30.0f}, fw, rtl), false},

        // Theme segmented pill (Dark Blue | Light Orange)
        {SBTN_THEME_DARK_BLUE,    "theme_dark_blue",    theme::mirror_rect({pad + 4.0f, 204.0f, half_seg, 32.0f}, fw, rtl), false},
        {SBTN_THEME_LIGHT_ORANGE, "theme_light_orange", theme::mirror_rect({pad + 8.0f + half_seg, 204.0f, half_seg, 32.0f}, fw, rtl), false},

        // Two Modern Animated Glass Mode Cards (Snapshot Swap | Isolated Profiles)
        {SBTN_MODE_SNAPSHOT,      "mode_snapshot",      theme::mirror_rect({pad, 276.0f, mode_card_w, 70.0f}, fw, rtl), false},
        {SBTN_MODE_ISOLATED,      "mode_isolated",      theme::mirror_rect({pad + mode_card_w + 10.0f, 276.0f, mode_card_w, 70.0f}, fw, rtl), false},

        // Backup actions row (4 clean actions including Prune Old Backups)
        {SBTN_BACKUP_NOW,         "dlg_backup_now",     theme::mirror_rect({pad, 554.0f, act_w, 36.0f}, fw, rtl), false},
        {SBTN_RESTORE,            "dlg_restore_backup", theme::mirror_rect({pad + act_w + 8.0f, 554.0f, act_w, 36.0f}, fw, rtl), false},
        {SBTN_PRUNE_BACKUPS,      "dlg_prune_backups",  theme::mirror_rect({pad + (act_w + 8.0f) * 2.0f, 554.0f, act_w, 36.0f}, fw, rtl), false},
        {SBTN_OPEN_DIR,           "dlg_open_backups",   theme::mirror_rect({pad + (act_w + 8.0f) * 3.0f, 554.0f, act_w, 36.0f}, fw, rtl), false},

        // Footer Save / Close
        {SBTN_SAVE,               "dlg_save_settings",  theme::mirror_rect({fw - pad - 102.0f - 10.0f - 102.0f, 612.0f, 102.0f, 36.0f}, fw, rtl), true},
        {SBTN_CLOSE,              "dlg_close",          theme::mirror_rect({fw - pad - 102.0f, 612.0f, 102.0f, 36.0f}, fw, rtl), false}
    };
}

void rebuild_input_brush(SettingsDlgState* st) {
    if (st->input_brush) DeleteObject(st->input_brush);
    st->input_brush = CreateSolidBrush(theme::CrSurfaceInput());
}

int hit_backup_row(const SettingsDlgState* st, float mx, float my) {
    if (mx < st->bak_card.X + 8.0f || mx > st->bak_card.X + st->bak_card.Width - 8.0f) return -1;
    if (my < st->bak_rows_top || my > st->bak_card.Y + st->bak_card.Height - 8.0f) return -1;
    int idx = static_cast<int>((my - st->bak_rows_top + static_cast<float>(st->backup_scroll_y)) / st->bak_row_h);
    if (idx >= 0 && idx < static_cast<int>(st->backups.size())) return idx;
    return -1;
}

LRESULT CALLBACK settings_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<SettingsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<SettingsDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            float fw = static_cast<float>(std::max(1L, rc.right - rc.left));

            st->selected_mode = st->engine->config().switch_mode;
            st->selected_theme = st->engine->config().theme;
            st->original_theme = st->engine->config().theme;
            st->font = create_ui_font(9);
            rebuild_input_brush(st);
            build_settings_layout(st, fw);
            refresh_backups(st);
            SetTimer(hwnd, 6199, 30, nullptr);

            // Position EDIT controls strictly inside their mirrored glass wells (paths are always LTR!)
            HINSTANCE hi = GetModuleHandleW(nullptr);
            st->edit_exe = CreateWindowExW(
                0, L"EDIT",
                utf8_to_wide(st->engine->config().antigravity_exe_path).c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT,
                static_cast<int>(st->well_exe.X) + 14,
                static_cast<int>(st->well_exe.Y) + 8,
                static_cast<int>(st->well_exe.Width) - 28,
                20, hwnd, reinterpret_cast<HMENU>(2001), hi, nullptr);
            SendMessageW(st->edit_exe, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->edit_data = CreateWindowExW(
                0, L"EDIT",
                utf8_to_wide(st->engine->config().antigravity_data_dir).c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT,
                static_cast<int>(st->well_data.X) + 14,
                static_cast<int>(st->well_data.Y) + 8,
                static_cast<int>(st->well_data.Width) - 28,
                20, hwnd, reinterpret_cast<HMENU>(2003), hi, nullptr);
            SendMessageW(st->edit_data, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            return 0;
        }
        case WM_TIMER:
            if (wp == 6199 && st) {
                if (st->mode_anim < 1.0f) st->mode_anim = std::min(1.0f, st->mode_anim + 0.12f);
                st->pulse_t += 0.04f;
                if (st->pulse_t >= 6.28318f) st->pulse_t -= 6.28318f;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            float view_h = (st->bak_card.Y + st->bak_card.Height - 8.0f) - st->bak_rows_top;
            int max_sc = std::max(0, static_cast<int>(std::ceil(static_cast<float>(st->backups.size()) * st->bak_row_h - view_h)));
            st->backup_scroll_y = std::clamp(st->backup_scroll_y - (delta / 120) * 28, 0, max_sc);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max(1, static_cast<int>(rc.right - rc.left));
            int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
            float fw = static_cast<float>(w);
            float fh = static_cast<float>(h);
            bool rtl = st->i18n->is_rtl();
            const float pad = 24.0f;

            Gdiplus::Bitmap bmp(w, h, PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&bmp);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
            theme::draw_liquid_ambient_bg(g, fw, fh);

            Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
            Gdiplus::Font flbl(&ff, 8.8f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font frow(&ff, 9.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font fsub(&ff, 8.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::Font fbadge(&ff, 7.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);

            Gdiplus::SolidBrush br_pri(theme::TextPrimary());
            Gdiplus::SolidBrush br_sec(theme::TextSecondary());
            Gdiplus::SolidBrush br_ter(theme::TextTertiary());
            Gdiplus::SolidBrush br_on_acc(theme::TextOnAccent());

            Gdiplus::StringFormat sf_l;
            sf_l.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_l.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sf_l.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            sf_l.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                                (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));

            Gdiplus::StringFormat sf_c;
            sf_c.SetAlignment(Gdiplus::StringAlignmentCenter);
            sf_c.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf_c.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            // 1. Executable & User Data Labels + Glass Wells (cleanly aligned with mirrored wells)
            g.DrawString(st->i18n->trw("dlg_exe_path").c_str(), -1, &flbl,
                         Gdiplus::RectF(pad + 4.0f, 18.0f, fw - pad * 2.0f - 8.0f, 20.0f), &sf_l, &br_sec);
            theme::draw_glass_well(g, st->well_exe, 17.0f);

            g.DrawString(st->i18n->trw("dlg_data_dir").c_str(), -1, &flbl,
                         Gdiplus::RectF(pad + 4.0f, 88.0f, fw - pad * 2.0f - 8.0f, 20.0f), &sf_l, &br_sec);
            theme::draw_glass_well(g, st->well_data, 17.0f);

            // 2. Theme Segmented Pill Track (Dark Blue | Light Orange)
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 202.0f, fw - pad * 2.0f, 40.0f), 20.0f);

            // 3. Switch Mode Segmented Pill Track
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 262.0f, fw - pad * 2.0f, 40.0f), 20.0f);

            // 4. Custom-Painted Liquid Glass Local Backups Card
            theme::draw_glass_panel(g, st->bak_card, 18.0f, false, false);

            Gdiplus::RectF hdr_txt_r = theme::mirror_rect(
                Gdiplus::RectF(st->bak_card.X + 18.0f, st->bak_card.Y + 11.0f, st->bak_card.Width - 130.0f, 22.0f),
                fw, rtl);
            g.DrawString(st->i18n->trw("dlg_backups_label").c_str(), -1, &flbl, hdr_txt_r, &sf_l, &br_pri);

            {
                Gdiplus::RectF cnt_r = theme::mirror_rect(
                    Gdiplus::RectF(st->bak_card.X + st->bak_card.Width - 104.0f, st->bak_card.Y + 11.0f, 88.0f, 22.0f),
                    fw, rtl);
                Gdiplus::GraphicsPath cp;
                theme::add_rounded_rect(cp, cnt_r, 11.0f);
                Gdiplus::SolidBrush cbr(theme::BadgeFill());
                g.FillPath(&cbr, &cp);
                Gdiplus::Pen cpen(theme::BadgeRim(), 1.0f);
                g.DrawPath(&cpen, &cp);
                std::wstring cnt_txt = std::to_wstring(st->backups.size()) + (rtl ? L" پشتیبان" : L" Backups");
                g.DrawString(cnt_txt.c_str(), -1, &fbadge, cnt_r, &sf_c, &br_pri);
            }

            {
                Gdiplus::Pen hp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&hp, st->bak_card.X + 16.0f, st->bak_rows_top - 4.0f,
                           st->bak_card.X + st->bak_card.Width - 16.0f, st->bak_rows_top - 4.0f);
            }

            // Clipped backup rows (properly mirrored in RTL!)
            {
                Gdiplus::GraphicsState cs = g.Save();
                g.SetClip(Gdiplus::RectF(st->bak_card.X + 6.0f, st->bak_rows_top, st->bak_card.Width - 12.0f,
                                         (st->bak_card.Y + st->bak_card.Height - 8.0f) - st->bak_rows_top));
                if (st->backups.empty()) {
                    std::wstring empty_w = rtl ? L"هنوز نسخه‌ای ذخیره نشده است." : L"No local backups yet.";
                    g.DrawString(empty_w.c_str(), -1, &fsub,
                                 Gdiplus::RectF(st->bak_card.X + 18.0f, st->bak_rows_top + 38.0f,
                                                st->bak_card.Width - 36.0f, 24.0f),
                                 &sf_c, &br_ter);
                }
                for (size_t i = 0; i < st->backups.size(); ++i) {
                    const auto& b = st->backups[i];
                    float ry = st->bak_rows_top + static_cast<float>(i) * st->bak_row_h - static_cast<float>(st->backup_scroll_y);
                    if (ry + st->bak_row_h < st->bak_rows_top || ry > st->bak_card.Y + st->bak_card.Height) continue;

                    bool sel = (static_cast<int>(i) == st->selected_backup_idx);
                    bool hov = (static_cast<int>(i) == st->hovered_backup_idx);
                    Gdiplus::RectF rr(st->bak_card.X + 10.0f, ry + 2.0f, st->bak_card.Width - 20.0f, st->bak_row_h - 4.0f);

                    if (sel || hov) {
                        Gdiplus::GraphicsPath rp;
                        theme::add_rounded_rect(rp, rr, 11.0f);
                        Gdiplus::SolidBrush rbr(theme::RowHighlightFill(sel));
                        g.FillPath(&rbr, &rp);
                        if (sel) {
                            Gdiplus::Pen rpen(theme::RowHighlightRim(), 1.0f);
                            g.DrawPath(&rpen, &rp);
                        }
                    }

                    // Indicator dot
                    Gdiplus::RectF dot_r = theme::mirror_rect(
                        Gdiplus::RectF(rr.X + 12.0f, rr.Y + 17.0f, 7.0f, 7.0f), fw, rtl);
                    Gdiplus::SolidBrush dbr(i == 0 ? theme::AccentPrimary() : theme::TextTertiary());
                    g.FillEllipse(&dbr, dot_r);

                    // Title + timestamp
                    std::wstring title_w = friendly_backup_title(b.name, rtl);
                    if (!b.profile_hint.empty()) {
                        title_w += L"  ·  " + utf8_to_wide(b.profile_hint);
                    }
                    Gdiplus::RectF tr = theme::mirror_rect(
                        Gdiplus::RectF(rr.X + 28.0f, rr.Y + 3.0f, rr.Width - 114.0f, 20.0f), fw, rtl);
                    g.DrawString(title_w.c_str(), -1, &frow, tr, &sf_l, &br_pri);

                    std::wstring sub_w = b.created_at.empty() ? utf8_to_wide(b.name) : utf8_to_wide(b.created_at);
                    Gdiplus::RectF sr = theme::mirror_rect(
                        Gdiplus::RectF(rr.X + 28.0f, rr.Y + 22.0f, rr.Width - 114.0f, 17.0f), fw, rtl);
                    g.DrawString(sub_w.c_str(), -1, &fsub, sr, &sf_l, &br_ter);

                    // "Latest" pill badge on row 0
                    if (i == 0) {
                        Gdiplus::RectF lr = theme::mirror_rect(
                            Gdiplus::RectF(rr.X + rr.Width - 76.0f, rr.Y + 10.0f, 64.0f, 22.0f), fw, rtl);
                        Gdiplus::GraphicsPath lp;
                        theme::add_rounded_rect(lp, lr, 11.0f);
                        Gdiplus::SolidBrush lbg(theme::BadgeFill());
                        g.FillPath(&lbg, &lp);
                        Gdiplus::Pen lpen(theme::BadgeRim(), 1.0f);
                        g.DrawPath(&lpen, &lp);
                        g.DrawString(rtl ? L"جدیدترین" : L"Latest", -1, &fbadge, lr, &sf_c, &br_pri);
                    }

                    if (i + 1 < st->backups.size()) {
                        Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                        g.DrawLine(&dp, rr.X + 10.0f, ry + st->bak_row_h, rr.X + rr.Width - 10.0f, ry + st->bak_row_h);
                    }
                }
                g.Restore(cs);
            }

            // Bottom subtle divider
            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, pad, 600.0f, fw - pad, 600.0f);
            }

            // 5. Draw all pill buttons & segmented controls
            for (const auto& b : st->buttons) {
                bool hov = (st->hovered == b.id);
                bool is_seg_theme = (b.id == SBTN_THEME_DARK_BLUE || b.id == SBTN_THEME_LIGHT_ORANGE);
                bool is_seg_mode  = (b.id == SBTN_MODE_SNAPSHOT || b.id == SBTN_MODE_ISOLATED);

                if (b.id == SBTN_AUTOSYNC_CYCLE) {
                    std::wstring sync_lbl;
                    if (st->auto_sync_min <= 0) {
                        sync_lbl = rtl ? L"همگام‌سازی خودکار سهمیه: خاموش" : L"Auto-Sync Quota: Off";
                    } else {
                        sync_lbl = rtl
                            ? (L"همگام‌سازی خودکار سهمیه: هر " + localize_display_digits(std::to_wstring(st->auto_sync_min), true) + L" دقیقه")
                            : (L"Auto-Sync Quota: Every " + std::to_wstring(st->auto_sync_min) + L" min");
                    }
                    theme::draw_glass_pill_button(g, b.rect, sync_lbl,
                                                  false, false, hov, false, 8.2f, false, rtl);
                    continue;
                }
                if (is_seg_mode) {
                    bool is_snap = (b.id == SBTN_MODE_SNAPSHOT);
                    bool is_on = is_snap ? (st->selected_mode == SwitchMode::SnapshotSwap)
                                         : (st->selected_mode == SwitchMode::IsolatedDataDir);
                    float pulse = 0.5f + 0.5f * std::sin(st->pulse_t);
                    Gdiplus::Color acc = theme::AccentPrimary();
                    Gdiplus::Color em(255, 16, 185, 129);
                    Gdiplus::RectF cr = b.rect;
                    if (hov && !is_on) cr.Y -= 1.5f;

                    Gdiplus::GraphicsPath cp;
                    theme::add_rounded_rect(cp, cr, 13.0f);
                    Gdiplus::Color fill = is_on
                        ? Gdiplus::Color(theme::is_light() ? 24 : 38, acc.GetR(), acc.GetG(), acc.GetB())
                        : (hov ? theme::RowHighlightFill(false)
                               : (theme::is_light() ? Gdiplus::Color(255, 255, 255, 255)
                                                    : Gdiplus::Color(255, 20, 25, 36)));
                    Gdiplus::SolidBrush cbr(fill);
                    g.FillPath(&cbr, &cp);
                    Gdiplus::Pen cpn(is_on ? acc : theme::HairlineColor(), is_on ? 1.6f : 1.0f);
                    g.DrawPath(&cpn, &cp);

                    // Pulsing active indicator dot in leading top corner
                    Gdiplus::RectF dot = rtl
                        ? Gdiplus::RectF(cr.GetRight() - 18.0f, cr.Y + 13.0f, 8.0f, 8.0f)
                        : Gdiplus::RectF(cr.X + 12.0f, cr.Y + 13.0f, 8.0f, 8.0f);
                    if (is_on) {
                        Gdiplus::SolidBrush halo(Gdiplus::Color(static_cast<BYTE>(55 + 65 * pulse), em.GetR(), em.GetG(), em.GetB()));
                        g.FillEllipse(&halo, dot.X - 4.0f, dot.Y - 4.0f, 16.0f, 16.0f);
                        Gdiplus::SolidBrush dbr(em);
                        g.FillEllipse(&dbr, dot);
                    } else {
                        Gdiplus::Pen dpn(theme::HairlineColor(), 1.2f);
                        g.DrawEllipse(&dpn, dot);
                    }

                    std::wstring m_title = is_snap
                        ? (rtl ? L"جایگزینی امن نشست" : L"Safe Session Swap")
                        : (rtl ? L"پروفایل‌های مجزا" : L"Isolated Profiles");
                    std::wstring m_badge = is_snap
                        ? (rtl ? L"پیشنهادی · سریع" : L"Recommended")
                        : L"--user-data-dir";
                    std::wstring m_sub = is_snap
                        ? (rtl ? L"تعویض اتمیک نشست بدون لاگین مجدد" : L"Atomic session swap, zero re-login")
                        : (rtl ? L"پوشه کاربری جداگانه برای هر اکانت" : L"Dedicated data folder per account");

                    Gdiplus::Font fmt(&ff, 8.7f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
                    Gdiplus::Font fms(&ff, 7.4f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
                    Gdiplus::Font fmb(&ff, 7.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
                    Gdiplus::SolidBrush tpri(is_on ? theme::TextPrimary() : theme::TextSecondary());
                    Gdiplus::SolidBrush tsec(theme::TextSecondary());

                    Gdiplus::RectF tr = rtl
                        ? Gdiplus::RectF(cr.X + 10.0f, cr.Y + 8.0f, cr.Width - 34.0f, 19.0f)
                        : Gdiplus::RectF(cr.X + 26.0f, cr.Y + 8.0f, cr.Width - 36.0f, 19.0f);
                    g.DrawString(m_title.c_str(), -1, &fmt, tr, &sf_l, &tpri);

                    Gdiplus::RectF sr(cr.X + 12.0f, cr.Y + 28.0f, cr.Width - 24.0f, 17.0f);
                    g.DrawString(m_sub.c_str(), -1, &fms, sr, &sf_l, &tsec);

                    Gdiplus::RectF br_pill = rtl
                        ? Gdiplus::RectF(cr.GetRight() - 104.0f, cr.Y + 47.0f, 92.0f, 17.0f)
                        : Gdiplus::RectF(cr.X + 12.0f, cr.Y + 47.0f, 96.0f, 17.0f);
                    Gdiplus::GraphicsPath bp;
                    theme::add_rounded_rect(bp, br_pill, 8.0f);
                    Gdiplus::SolidBrush bfill(is_on
                        ? Gdiplus::Color(48, em.GetR(), em.GetG(), em.GetB())
                        : Gdiplus::Color(28, 148, 163, 184));
                    g.FillPath(&bfill, &bp);
                    Gdiplus::SolidBrush btxt(is_on ? em : theme::TextTertiary());
                    g.DrawString(m_badge.c_str(), -1, &fmb, br_pill, &sf_c, &btxt);
                } else if (is_seg_theme) {
                    bool is_on = false;
                    if (b.id == SBTN_THEME_DARK_BLUE)    is_on = (st->selected_theme != "light_orange");
                    if (b.id == SBTN_THEME_LIGHT_ORANGE) is_on = (st->selected_theme == "light_orange");

                    if (is_on) {
                        theme::draw_luminous_segment_pill(g, b.rect);
                    }
                    Gdiplus::Font fseg(&ff, 8.6f, is_on ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
                    Gdiplus::SolidBrush tbr(is_on
                                                ? (theme::is_light() ? theme::TextOnAccent() : theme::TextPrimary())
                                                : (hov ? theme::TextPrimary() : theme::TextSecondary()));
                    g.DrawString(st->i18n->trw(b.label_key).c_str(), -1, &fseg, b.rect, &sf_c, &tbr);
                } else {
                    theme::draw_glass_pill_button(g, b.rect, st->i18n->trw(b.label_key),
                                                  b.primary, false, hov, false, 8.8f, b.primary, rtl);
                }
            }

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            SettingsBtnId h = SBTN_NONE;
            for (const auto& b : st->buttons) {
                if (hit_rect(b.rect, mx, my)) {
                    h = b.id;
                    break;
                }
            }
            int bh = hit_backup_row(st, mx, my);
            if (h != st->hovered || bh != st->hovered_backup_idx) {
                st->hovered = h;
                st->hovered_backup_idx = bh;
                SetCursor(LoadCursorW(nullptr, (h != SBTN_NONE || bh >= 0) ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));

            int bh = hit_backup_row(st, mx, my);
            if (bh >= 0) {
                st->selected_backup_idx = bh;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            SettingsBtnId clicked = SBTN_NONE;
            for (const auto& b : st->buttons) {
                if (hit_rect(b.rect, mx, my)) {
                    clicked = b.id;
                    break;
                }
            }
            switch (clicked) {
                case SBTN_EXE_BROWSE: {
                    wchar_t cur[MAX_PATH * 2] = {};
                    GetWindowTextW(st->edit_exe, cur, MAX_PATH * 2 - 1);
                    std::wstring chosen = browse_for_exe(hwnd, cur);
                    if (!chosen.empty()) SetWindowTextW(st->edit_exe, chosen.c_str());
                    break;
                }
                case SBTN_DATA_BROWSE: {
                    std::wstring chosen = browse_for_folder(hwnd);
                    if (!chosen.empty()) SetWindowTextW(st->edit_data, chosen.c_str());
                    break;
                }
                case SBTN_AUTOSYNC_CYCLE:
                    if (st->auto_sync_min == 0) st->auto_sync_min = 1;
                    else if (st->auto_sync_min == 1) st->auto_sync_min = 3;
                    else if (st->auto_sync_min == 3) st->auto_sync_min = 5;
                    else st->auto_sync_min = 0;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case SBTN_AUTODETECT:
                    SetWindowTextW(st->edit_exe, utf8_to_wide(st->platform->detect_antigravity_exe()).c_str());
                    SetWindowTextW(st->edit_data, utf8_to_wide(st->platform->detect_antigravity_data_dir()).c_str());
                    break;
                case SBTN_THEME_DARK_BLUE:
                case SBTN_THEME_LIGHT_ORANGE:
                    st->selected_theme = (clicked == SBTN_THEME_LIGHT_ORANGE) ? "light_orange" : "dark_blue";
                    theme::set_theme_code(st->selected_theme);
                    rebuild_input_brush(st);
                    theme::apply_win11_glass_frame(hwnd);
                    InvalidateRect(st->edit_exe, nullptr, TRUE);
                    InvalidateRect(st->edit_data, nullptr, TRUE);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case SBTN_MODE_SNAPSHOT:
                    st->selected_mode = SwitchMode::SnapshotSwap;
                    st->mode_anim = 0.0f;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case SBTN_MODE_ISOLATED:
                    st->selected_mode = SwitchMode::IsolatedDataDir;
                    st->mode_anim = 0.0f;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                case SBTN_OPEN_DIR:
                    ShellExecuteW(hwnd, L"open", st->engine->backups_dir().wstring().c_str(),
                                  nullptr, nullptr, SW_SHOWNORMAL);
                    break;
                case SBTN_PRUNE_BACKUPS: {
                    bool rtl = st->i18n->is_rtl();
                    // Collect auto-backups (pre_switch_* / pre_save_*) beyond the 5 newest; never touch manual backups
                    std::vector<std::filesystem::path> to_remove;
                    int auto_seen = 0;
                    for (const auto& b : st->backups) {
                        bool is_auto = (b.name.rfind("pre_switch_", 0) == 0 || b.name.rfind("pre_save_", 0) == 0);
                        if (is_auto) {
                            ++auto_seen;
                            if (auto_seen > 5) {
                                to_remove.push_back(b.path);
                            }
                        }
                    }
                    if (to_remove.empty()) {
                        MessageBoxW(hwnd,
                                    rtl ? L"همه پشتیبان‌های خودکار کمتر یا مساوی ۵ عدد هستند؛ موردی برای پاکسازی وجود ندارد."
                                        : L"You have 5 or fewer auto-backups. Nothing to prune.",
                                    st->i18n->trw("app_window_title").c_str(), MB_OK | MB_ICONINFORMATION);
                        break;
                    }
                    std::wstring prompt = rtl
                        ? (L"آیا " + std::to_wstring(to_remove.size()) + L" پشتیبان خودکار قدیمی حذف شوند؟ (۵ پشتیبان خودکار آخر و همه پشتیبان‌های دستی حفظ می‌شوند)")
                        : (L"Delete " + std::to_wstring(to_remove.size()) + L" older auto-backups? (The 5 newest auto-backups and all manual backups will be kept.)");
                    if (MessageBoxW(hwnd, prompt.c_str(), st->i18n->trw("app_window_title").c_str(),
                                    MB_YESNO | MB_ICONQUESTION) == IDYES) {
                        size_t removed = 0;
                        std::error_code ec;
                        for (const auto& rp : to_remove) {
                            std::filesystem::remove_all(rp, ec);
                            if (!ec) ++removed;
                        }
                        refresh_backups(st);
                        if (st->status_msg) {
                            *st->status_msg = rtl
                                ? ("پاکسازی انجام شد: " + std::to_string(removed) + " پشتیبان خودکار قدیمی حذف شد.")
                                : ("Pruned " + std::to_string(removed) + " older auto-backups.");
                        }
                        st->changed = true;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    break;
                }
                case SBTN_BACKUP_NOW: {
                    if (st->platform->is_antigravity_running()) {
                        MessageBoxW(hwnd, st->i18n->trw("err_close_before_capture").c_str(),
                                    st->i18n->trw("app_window_title").c_str(), MB_OK | MB_ICONWARNING);
                        break;
                    }
                    std::string name = "manual_backup";
                    auto res = st->engine->create_backup(name, st->engine->config().last_selected_profile_id, false);
                    if (!res.ok && res.code == "backup_exists") {
                        std::string msg_s = st->i18n->tr("confirm_backup_overwrite_msg");
                        size_t pos = msg_s.find("%s");
                        if (pos != std::string::npos) msg_s.replace(pos, 2, name);
                        int ans = MessageBoxW(hwnd, utf8_to_wide(msg_s).c_str(),
                                              st->i18n->trw("confirm_backup_overwrite_title").c_str(),
                                              MB_YESNO | MB_ICONQUESTION);
                        if (ans == IDYES) {
                            res = st->engine->create_backup(name, st->engine->config().last_selected_profile_id, true);
                        }
                    }
                    if (res.ok) {
                        refresh_backups(st);
                        if (st->status_msg) *st->status_msg = st->i18n->tr("status_backup_ok");
                        st->changed = true;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else if (res.code != "backup_exists") {
                        MessageBoxW(hwnd, utf8_to_wide(res.message).c_str(),
                                    st->i18n->trw("app_window_title").c_str(), MB_OK | MB_ICONERROR);
                    }
                    break;
                }
                case SBTN_RESTORE: {
                    if (st->selected_backup_idx < 0 ||
                        st->selected_backup_idx >= static_cast<int>(st->backups.size())) break;
                    auto res = st->engine->restore_backup(st->backups[static_cast<size_t>(st->selected_backup_idx)].path);
                    if (res.ok) {
                        if (st->status_msg) *st->status_msg = st->i18n->tr("status_restore_ok");
                        st->changed = true;
                        MessageBoxW(hwnd, st->i18n->trw("status_restore_ok").c_str(),
                                    st->i18n->trw("app_window_title").c_str(), MB_OK | MB_ICONINFORMATION);
                    } else {
                        MessageBoxW(hwnd, utf8_to_wide(res.message).c_str(),
                                    st->i18n->trw("app_window_title").c_str(), MB_OK | MB_ICONERROR);
                    }
                    break;
                }
                case SBTN_SAVE: {
                    wchar_t buf[MAX_PATH * 2] = {};
                    GetWindowTextW(st->edit_exe, buf, MAX_PATH * 2 - 1);
                    st->engine->config_mut().antigravity_exe_path = wide_to_utf8(buf);
                    GetWindowTextW(st->edit_data, buf, MAX_PATH * 2 - 1);
                    st->engine->config_mut().antigravity_data_dir = wide_to_utf8(buf);
                    st->engine->config_mut().switch_mode = st->selected_mode;
                    st->engine->config_mut().theme = st->selected_theme;
                    st->engine->save_config();
                    {
                        AccountPlanStore pstore(st->engine->storage_root() / "account_plans.json");
                        pstore.load();
                        pstore.set_auto_sync_interval_min(st->auto_sync_min);
                    }
                    st->changed = true;
                    st->done = true;
                    DestroyWindow(hwnd);
                    break;
                }
                case SBTN_CLOSE:
                    theme::set_theme_code(st->original_theme);
                    st->done = true;
                    DestroyWindow(hwnd);
                    break;
                default:
                    break;
            }
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, theme::CrTextPrimary());
            SetBkColor(hdc, theme::CrSurfaceInput());
            return reinterpret_cast<LRESULT>(st->input_brush);
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDCANCEL) {
                theme::set_theme_code(st->original_theme);
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            theme::set_theme_code(st->original_theme);
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 6199);
            if (st->font) DeleteObject(st->font);
            if (st->input_brush) DeleteObject(st->input_brush);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}


} // namespace

bool show_settings_dialog(HWND parent,
                          const I18n& i18n,
                          ProfileEngine& engine,
                          IPlatformOps& platform,
                          std::string& out_status_msg) {
    static bool registered = false;
    const wchar_t* cls = L"AQS41SettingsDialogClass";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = settings_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    SettingsDlgState st;
    st.i18n = &i18n;
    st.engine = &engine;
    st.platform = &platform;
    st.status_msg = &out_status_msg;
    {
        AccountPlanStore pstore(engine.storage_root() / "account_plans.json");
        pstore.load();
        st.auto_sync_min = pstore.auto_sync_interval_min();
    }

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 596, h = 674;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    // Never use WS_EX_LAYOUTRTL with GDI+ offscreen bitmaps; mirror explicitly instead.
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, i18n.trw("dlg_settings_title").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return false;

    run_modal_loop(parent, dlg, st.done);
    return st.changed;
}



} // namespace aqs
