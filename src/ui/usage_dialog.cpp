#include "dialogs.hpp"
#include "theme.hpp"
#include "../core/account_plan.hpp"
#include "../core/agy_cli_quota.hpp"
#include "../core/quota_analytics.hpp"
#include "../core/quota_snapshot.hpp"

#include <windowsx.h>
#include <shlobj.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace aqs {

namespace {

inline bool hit_rect(const Gdiplus::RectF& r, float x, float y) {
    return x >= r.X && x <= (r.X + r.Width) && y >= r.Y && y <= (r.Y + r.Height);
}

inline HFONT create_ui_font(int pt, bool bold, bool rtl) {
    HDC hdc = GetDC(nullptr);
    int log_y = hdc ? GetDeviceCaps(hdc, LOGPIXELSY) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    int h = -MulDiv(pt, log_y, 72);
    return CreateFontW(h, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                       rtl ? L"Tahoma" : L"Segoe UI");
}

inline void run_modal_loop(HWND parent, HWND dlg, bool& done) {
    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);
    MSG msg{};
    while (!done) {
        BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
        if (gm == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (gm < 0) break;
        if (msg.hwnd == dlg || IsChild(dlg, msg.hwnd)) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                PostMessageW(dlg, WM_CLOSE, 0, 0);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
}

enum UsageBtnId {
    UBTN_NONE = 0,
    UBTN_PARSE_SAVE,
    UBTN_AUTO_CLI,
    UBTN_CHECK_LOCAL,
    UBTN_COPY_AGY_CMD,
    UBTN_CLEAR,
    UBTN_CLOSE
};

constexpr const wchar_t* kAgyInstallCmdW = L"irm https://antigravity.google/cli/install.ps1 | iex";

inline bool copy_wide_text_to_clipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        CloseClipboard();
        return false;
    }
    void* dst = GlobalLock(hMem);
    if (dst) {
        std::memcpy(dst, text.c_str(), bytes);
        GlobalUnlock(hMem);
    } else {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

struct UsageBtn {
    UsageBtnId id;
    std::string label_key;
    Gdiplus::RectF rect;
    bool primary = false;
    bool danger = false;
};

constexpr UINT WM_APP_CLI_DONE = WM_APP + 42;
constexpr UINT_PTR TIMER_CLI_POLL = 4201;
constexpr UINT_PTR TIMER_IDE_WATCH = 4202;
constexpr UINT_PTR TIMER_USAGE_ANIM = 4203;

struct CliAsyncPayload {
    std::atomic<bool> hwnd_alive{true};
    AgyCliQuotaResult result;
};

struct UsageDlgState {
    const I18n* i18n = nullptr;
    ProfileEngine* engine = nullptr;
    const IPlatformOps* platform = nullptr;
    std::string active_profile_id;
    std::string profile_id;
    std::string* status_msg = nullptr;
    bool changed = false;
    bool done = false;

    HWND edit_paste = nullptr;
    Gdiplus::RectF plan_pills[5]{};
    int hovered_plan = -1;
    HFONT font = nullptr;
    HBRUSH input_brush = nullptr;

    Gdiplus::RectF well_paste{};
    std::vector<UsageBtn> buttons;
    UsageBtnId hovered = UBTN_NONE;
    std::wstring feedback_line;
    bool feedback_is_err = false;

    bool cli_loading = false;
    bool ide_open_cached = false;
    bool agy_cli_available = true;
    DWORD cli_start_tick = 0;
    int cli_anim_tick = 0;
    float gauge_anim = 0.0f;
    std::shared_ptr<CliAsyncPayload> cli_payload;
};

inline bool usage_is_active_card(const UsageDlgState* st) {
    if (!st || !st->engine) return false;
    std::string eff = !st->active_profile_id.empty()
                          ? st->active_profile_id
                          : st->engine->config().last_selected_profile_id;
    return (!eff.empty() && st->profile_id == eff);
}

inline bool usage_is_ide_open(const UsageDlgState* st) {
    if (!st) return false;
    return st->platform ? st->platform->is_antigravity_running() : true;
}

inline bool usage_auto_cli_locked(const UsageDlgState* st) {
    return (!usage_is_ide_open(st) || !usage_is_active_card(st));
}

std::filesystem::path get_win_user_home_dir() {
    PWSTR p = nullptr;
    std::filesystem::path res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &p)) && p) {
        res = std::filesystem::path(p);
        CoTaskMemFree(p);
    }
    return res;
}




std::wstring format_provenance_badge(const I18n* i18n, QuotaProvenance prov, const std::string& src_file = "") {
    switch (prov) {
        case QuotaProvenance::UserCaptured:
            return i18n->trw("prov_user");
        case QuotaProvenance::Estimated:
            return i18n->trw("prov_est");
        case QuotaProvenance::VerifiedLocalConfig:
            return src_file.empty() ? i18n->trw("prov_local")
                                    : (i18n->trw("prov_local") + L" (" + utf8_to_wide(src_file) + L")");
        default:
            return i18n->trw("usage_unknown");
    }
}

void build_usage_layout(UsageDlgState* st, float fw) {
    bool rtl = st->i18n->is_rtl();
    const float pad = 24.0f;
    const float full_w = fw - pad * 2.0f;

    st->well_paste = Gdiplus::RectF(pad, 352.0f, full_w, 122.0f);

    float btn_y1 = 490.0f;
    float btn_y2 = 562.0f;
    st->buttons = {
        {UBTN_PARSE_SAVE,  "usage_parse_save", theme::mirror_rect({pad, btn_y1, 138.0f, 36.0f}, fw, rtl), true, false},
        {UBTN_AUTO_CLI,    "usage_auto_cli",   theme::mirror_rect({pad + 144.0f, btn_y1, 142.0f, 36.0f}, fw, rtl), false, false},
        {UBTN_CHECK_LOCAL, "usage_read_local", theme::mirror_rect({pad + 292.0f, btn_y1, 152.0f, 36.0f}, fw, rtl), false, false},
        {UBTN_CLEAR,       "usage_clear",      theme::mirror_rect({fw - pad - 88.0f, btn_y1, 88.0f, 36.0f}, fw, rtl), false, true},
    };
    if (!st->agy_cli_available) {
        st->buttons.push_back(
            {UBTN_COPY_AGY_CMD, "usage_copy_agy_cmd", theme::mirror_rect({pad, btn_y2, 228.0f, 34.0f}, fw, rtl), false, false}
        );
    }
    st->buttons.push_back(
        {UBTN_CLOSE, "dlg_close", theme::mirror_rect({fw - pad - 114.0f, btn_y2, 114.0f, 34.0f}, fw, rtl), false, false}
    );
}

LRESULT CALLBACK usage_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<UsageDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<UsageDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            float fw = static_cast<float>(std::max(1L, rc.right - rc.left));

            st->font = create_ui_font(9, false, st->i18n ? st->i18n->is_rtl() : false);
            st->input_brush = CreateSolidBrush(theme::CrSurfaceInput());
            st->agy_cli_available = is_agy_cli_available();
            build_usage_layout(st, fw);

            HINSTANCE hi = GetModuleHandleW(nullptr);
            st->edit_paste = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                    ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | ES_LEFT,
                static_cast<int>(st->well_paste.X) + 12,
                static_cast<int>(st->well_paste.Y) + 10,
                static_cast<int>(st->well_paste.Width) - 24,
                static_cast<int>(st->well_paste.Height) - 20,
                hwnd, reinterpret_cast<HMENU>(3001), hi, nullptr);
            SendMessageW(st->edit_paste, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            theme::apply_dark_control_theme(st->edit_paste);

            st->ide_open_cached = usage_is_ide_open(st);
            if (!st->agy_cli_available && st->feedback_line.empty()) {
                st->feedback_line = (st->i18n && st->i18n->is_rtl())
                    ? L"ابزار agy نصب نیست — برای آپدیت خودکار در PowerShell بزنید: irm https://antigravity.google/cli/install.ps1 | iex (یا متن را بالا Paste کنید)"
                    : L"agy CLI not found — install in PowerShell: irm https://antigravity.google/cli/install.ps1 | iex (or paste usage above)";
            }
            st->gauge_anim = 0.0f;
            SetTimer(hwnd, TIMER_IDE_WATCH, 1000, nullptr);
            SetTimer(hwnd, TIMER_USAGE_ANIM, 30, nullptr);
            SetFocus(st->edit_paste);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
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
            Gdiplus::Font f_hdr(&ff, 10.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_lbl(&ff, 8.8f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_val(&ff, 8.6f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::Font f_sm(&ff, 8.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);

            Gdiplus::SolidBrush br_pri(theme::TextPrimary());
            Gdiplus::SolidBrush br_sec(theme::TextSecondary());
            Gdiplus::SolidBrush br_ter(theme::TextTertiary());
            Gdiplus::SolidBrush br_acc(theme::AccentPrimary());
            Gdiplus::SolidBrush br_err(theme::DangerText());

            Gdiplus::StringFormat sf_l;
            sf_l.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_l.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sf_l.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            sf_l.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                                (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));

            const AccountProfile* prof = st->engine->find_profile(st->profile_id);
            CliAccountBindingStore bstore(st->engine->storage_root() / "cli_bindings.json");
            bstore.load();
            std::string bound_email = mask_email_for_display(bstore.bound_email(st->profile_id));

            std::wstring title_line = st->i18n->trw("dlg_usage_title");
            if (prof) title_line += L"  ·  " + utf8_to_wide(prof->label);
            float title_w = bound_email.empty() ? (fw - pad * 2.0f) : (fw - pad * 2.0f - 220.0f);
            Gdiplus::RectF title_r = theme::mirror_rect(Gdiplus::RectF(pad, 12.0f, title_w, 26.0f), fw, rtl);
            g.DrawString(title_line.c_str(), -1, &f_hdr, title_r, &sf_l, &br_pri);

            // Subtle bound-email badge in dialog header when this card is bound to an email
            if (!bound_email.empty()) {
                Gdiplus::RectF em_r = theme::mirror_rect(
                    Gdiplus::RectF(fw - pad - 210.0f, 13.0f, 210.0f, 24.0f), fw, rtl);
                Gdiplus::GraphicsPath emp;
                theme::add_rounded_rect(emp, em_r, 8.0f);
                Gdiplus::SolidBrush emb(theme::SurfaceInputFill());
                Gdiplus::Pen empe(theme::HairlineColor(), 1.0f);
                g.FillPath(&emb, &emp);
                g.DrawPath(&empe, &emp);
                Gdiplus::StringFormat sf_ec;
                sf_ec.SetAlignment(Gdiplus::StringAlignmentCenter);
                sf_ec.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sf_ec.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
                sf_ec.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
                std::wstring em_w = utf8_to_wide(bound_email);
                g.DrawString(em_w.c_str(), -1, &f_sm, em_r, &sf_ec, &br_sec);
            }

            // Top HUD Card: Dual Animated Circular Ring Gauges + Pixel-Segmented Bars + Metadata
            Gdiplus::RectF card(pad, 44.0f, fw - pad * 2.0f, 244.0f);
            theme::draw_glass_panel(g, card, 14.0f, false, false);

            int64_t now_ep = current_unix_epoch();
            QuotaSnapshot q = prof ? prof->quota : QuotaSnapshot{};
            float ease_g = 1.0f - std::pow(1.0f - std::clamp(st->gauge_anim, 0.0f, 1.0f), 3.0f);

            auto vw = project_quota_bucket(q.weekly, q.captured_at_epoch, now_ep, false);
            auto v5 = project_quota_bucket(q.five_hour, q.captured_at_epoch, now_ep, true);

            // Side-by-side HUD gauge tiles (Weekly & 5-Hour)
            float tile_gap = 12.0f;
            float tile_w = (card.Width - 32.0f - tile_gap) * 0.5f;
            float tile_h = 126.0f;
            float tile_y = card.Y + 12.0f;

            auto draw_hud_tile = [&](float lx, const std::wstring& label, const ProjectedBucketView& bv, bool is_5h) {
                Gdiplus::RectF tr = theme::mirror_rect(Gdiplus::RectF(lx, tile_y, tile_w, tile_h), fw, rtl);
                theme::draw_glass_well(g, tr, 10.0f);

                Gdiplus::Color gauge_col = theme::TextTertiary();
                if (bv.remaining_pct >= 0) {
                    if (bv.remaining_pct == 0) gauge_col = theme::DangerText();
                    else if (bv.remaining_pct <= 20 || bv.stale) gauge_col = theme::WarningText();
                    else gauge_col = theme::StatusRunning();
                }

                std::wstring center_pct = (bv.remaining_pct >= 0)
                                              ? format_percent_localized(bv.remaining_pct, rtl)
                                              : L"—";
                Gdiplus::RectF ring_r = theme::mirror_rect(
                    Gdiplus::RectF(lx + 12.0f, tile_y + 14.0f, 74.0f, 74.0f), fw, rtl);
                theme::draw_circular_ring_gauge(g, ring_r, bv.remaining_pct, ease_g,
                                                gauge_col, center_pct, label, rtl);

                // Right/left info column beside the ring
                float info_x = lx + 96.0f;
                float info_w = tile_w - 108.0f;
                Gdiplus::RectF l1 = theme::mirror_rect(Gdiplus::RectF(info_x, tile_y + 16.0f, info_w, 20.0f), fw, rtl);
                g.DrawString(label.c_str(), -1, &f_lbl, l1, &sf_l, &br_pri);

                std::wstring sub1;
                if (bv.remaining_pct >= 0) {
                    sub1 = L"[" + format_provenance_badge(st->i18n, bv.pct_provenance) + L"]";
                    if (bv.stale && !bv.reset_elapsed) sub1 += L" · " + st->i18n->trw("usage_stale");
                } else {
                    sub1 = st->i18n->trw("usage_unknown");
                }
                Gdiplus::RectF l2 = theme::mirror_rect(Gdiplus::RectF(info_x, tile_y + 38.0f, info_w, 18.0f), fw, rtl);
                g.DrawString(sub1.c_str(), -1, &f_sm, l2, &sf_l, &br_sec);

                std::wstring sub2;
                if (bv.remaining_pct >= 0) {
                    if (bv.reset_elapsed) {
                        sub2 = st->i18n->trw("usage_reset_passed");
                    } else if (is_5h && bv.remaining_pct >= 100) {
                        sub2 = rtl ? L"آماده (۵ ساعت کامل)" : L"Ready (Full 5h)";
                    } else if (bv.seconds_until_reset >= 0) {
                        std::wstring dur = rtl ? format_duration_fa(bv.seconds_until_reset)
                                               : utf8_to_wide(format_duration_en(bv.seconds_until_reset));
                        sub2 = (rtl ? L"ریست: " : L"Reset: ") + dur;
                    }
                }
                Gdiplus::RectF l3 = theme::mirror_rect(Gdiplus::RectF(info_x, tile_y + 58.0f, info_w, 18.0f), fw, rtl);
                Gdiplus::SolidBrush br_sub2(bv.remaining_pct == 0 ? theme::DangerText()
                                            : (bv.stale || (bv.remaining_pct > 0 && bv.remaining_pct <= 20))
                                                  ? theme::WarningText()
                                                  : theme::TextTertiary());
                if (!sub2.empty()) {
                    g.DrawString(sub2.c_str(), -1, &f_sm, l3, &sf_l, &br_sub2);
                }

                // Artistic 16-block Pixel-Segmented Bar along the bottom of the tile
                Gdiplus::RectF pbr = theme::mirror_rect(
                    Gdiplus::RectF(lx + 12.0f, tile_y + tile_h - 18.0f, tile_w - 24.0f, 8.0f), fw, rtl);
                theme::draw_pixel_segmented_bar(g, pbr, bv.remaining_pct, ease_g, gauge_col, 16, rtl);
            };

            draw_hud_tile(card.X + 16.0f, st->i18n->trw("usage_weekly"), vw, false);
                        bool is_weekly_only = (vw.remaining_pct >= 0 && v5.remaining_pct < 0);
            if (is_weekly_only) {
                // Draw refined Starter/Free Weekly-Only badge on the 5-Hour tile
                float lx = card.X + 16.0f + tile_w + tile_gap;
                Gdiplus::RectF tr = theme::mirror_rect(Gdiplus::RectF(lx, tile_y, tile_w, tile_h), fw, rtl);
                theme::draw_glass_well(g, tr, 10.0f);
                Gdiplus::Color free_col = theme::is_light() ? Gdiplus::Color(255, 99, 102, 241)
                                                            : Gdiplus::Color(255, 129, 140, 248);
                Gdiplus::RectF ring_r = theme::mirror_rect(
                    Gdiplus::RectF(lx + 12.0f, tile_y + 14.0f, 74.0f, 74.0f), fw, rtl);
                theme::draw_circular_ring_gauge(g, ring_r, -1, 1.0f, free_col, L"∞",
                                                rtl ? L"پایه" : L"Free", rtl);
                float info_x = lx + 96.0f;
                float info_w = tile_w - 108.0f;
                Gdiplus::RectF l1 = theme::mirror_rect(Gdiplus::RectF(info_x, tile_y + 18.0f, info_w, 20.0f), fw, rtl);
                Gdiplus::RectF l2 = theme::mirror_rect(Gdiplus::RectF(info_x, tile_y + 42.0f, info_w, 20.0f), fw, rtl);
                Gdiplus::RectF l3 = theme::mirror_rect(Gdiplus::RectF(info_x, tile_y + 64.0f, info_w, 20.0f), fw, rtl);
                g.DrawString((rtl ? L"پلن پایه (رایگان)" : L"Starter Tier (Free)"), -1, &f_lbl, l1, &sf_l, &br_pri);
                g.DrawString((rtl ? L"فقط سهمیه هفتگی دارد" : L"Weekly quota only"), -1, &f_sm, l2, &sf_l, &br_sec);
                g.DrawString((rtl ? L"سقف ۵ ساعته ندارد" : L"No 5-hour burst bucket"), -1, &f_sm, l3, &sf_l, &br_ter);
            } else {
                draw_hud_tile(card.X + 16.0f + tile_w + tile_gap, st->i18n->trw("usage_5h"), v5, true);
            }

            // Subtle divider line above metadata rows
            {
                Gdiplus::Pen div_pen(theme::HairlineColor(), 0.8f);
                g.DrawLine(&div_pen, card.X + 16.0f, card.Y + 148.0f, card.X + card.Width - 16.0f, card.Y + 148.0f);
            }

            auto draw_kv = [&](float ry, const std::wstring& k, const std::wstring& v, bool warn) {
                Gdiplus::RectF kr = theme::mirror_rect(
                    Gdiplus::RectF(card.X + 18.0f, ry, 122.0f, 20.0f), fw, rtl);
                Gdiplus::RectF vr = theme::mirror_rect(
                    Gdiplus::RectF(card.X + 142.0f, ry, card.Width - 160.0f, 20.0f), fw, rtl);
                g.DrawString(k.c_str(), -1, &f_lbl, kr, &sf_l, &br_sec);
                g.DrawString(v.c_str(), -1, &f_val, vr, &sf_l, warn ? &br_err : &br_pri);
            };

            AccountPlanStore pstore(st->engine->storage_root() / "account_plans.json");
            pstore.load();
            AccountPlanTier cur_override = pstore.get_override(st->profile_id);
            ResolvedAccountPlan rp = resolve_account_plan(cur_override, q);
            draw_kv(card.Y + 156.0f, st->i18n->trw("usage_plan"), L"", false);
            {
                const wchar_t* pills_fa[5] = { L"خودکار", L"رایگان", L"پرو", L"پرو اشتراکی", L"اولترا" };
                const wchar_t* pills_en[5] = { L"Auto", L"Free", L"Pro", L"Shared Pro", L"Ultra" };
                float px = card.X + 142.0f;
                float py = card.Y + 152.0f;
                float pw_arr[5] = { 74.0f, 68.0f, 58.0f, 102.0f, 68.0f };
                float pgap = 6.0f;
                for (int pi = 0; pi < 5; ++pi) {
                    Gdiplus::RectF pr = theme::mirror_rect(Gdiplus::RectF(px, py, pw_arr[pi], 24.0f), fw, rtl);
                    st->plan_pills[pi] = pr;
                    bool is_sel = (static_cast<int>(cur_override) == pi);
                    bool is_hov = (st->hovered_plan == pi);
                    theme::draw_glass_pill_button(g, pr, rtl ? pills_fa[pi] : pills_en[pi],
                                                  is_sel, false, is_hov, false, 7.6f, is_sel, rtl);
                    px += pw_arr[pi] + pgap;
                }
            }
            draw_kv(card.Y + 182.0f, rtl ? L"ویژگی‌های پلن:" : L"Plan Features:",
                    rtl ? rp.features_fa : rp.features_en_w, false);

            std::wstring cap_v = q.captured_at_iso.empty()
                                     ? st->i18n->trw("usage_unknown")
                                     : utf8_to_wide(q.captured_at_iso);
            if (q.ai_credit_overages == OverageState::Enabled) {
                cap_v += L"  ·  " + st->i18n->trw("usage_overages") + L" " + st->i18n->trw("usage_enabled");
            }
            draw_kv(card.Y + 210.0f, st->i18n->trw("usage_captured_at"), cap_v, false);

            // Dedicated fixed loading / lock slot (y=294..324) — paste box below NEVER shifts or flickers
            if (st->cli_loading) {
                DWORD elapsed_s = (GetTickCount() - st->cli_start_tick) / 1000;
                std::wstring wait_txt = rtl
                    ? (L"در حال خواندن سهمیه از Antigravity CLI...  (" +
                       localize_display_digits(std::to_wstring(elapsed_s), true) +
                       L" ثانیه  ·  معمولاً ۳ تا ۱۰ ثانیه)")
                    : (L"Reading quota from Antigravity CLI...  (" +
                       std::to_wstring(elapsed_s) + L"s  ·  typically 3–10s)");
                Gdiplus::RectF wait_r(pad + 2.0f, 293.0f, fw - pad * 2.0f - 4.0f, 16.0f);
                g.DrawString(wait_txt.c_str(), -1, &f_sm, wait_r, &sf_l, &br_acc);

                // Minimalist artistic Game-HUD Pixel-Wave Loader
                Gdiplus::RectF atr(pad, 311.0f, fw - pad * 2.0f, 12.0f);
                theme::draw_pixel_wave_loader(g, atr, st->cli_anim_tick, theme::AccentPrimary());
            } else if (usage_auto_cli_locked(st)) {
                bool ide_ok = usage_is_ide_open(st);
                std::wstring lock_hint;
                if (rtl) {
                    lock_hint = !ide_ok
                        ? L"خواندن خودکار قفل است: اول Antigravity IDE را با این اکانت باز کنید."
                        : L"خواندن خودکار قفل است: فقط روی اکانت فعال قابل استفاده است.";
                } else {
                    lock_hint = !ide_ok
                        ? L"Auto-Read locked: open Antigravity IDE with this account first."
                        : L"Auto-Read locked: only available on the active account card.";
                }
                Gdiplus::SolidBrush br_warn(theme::WarningText());
                Gdiplus::RectF lr(pad + 2.0f, 298.0f, fw - pad * 2.0f - 4.0f, 18.0f);
                g.DrawString(lock_hint.c_str(), -1, &f_sm, lr, &sf_l, &br_warn);
            }
            // Fixed-position paste label (never moves during loading)
            g.DrawString(st->i18n->trw("usage_paste_hint").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad + 2.0f, 328.0f, fw - pad * 2.0f, 22.0f), &sf_l, &br_sec);
            theme::draw_glass_well(g, st->well_paste, 10.0f);

            // Feedback line (dedicated full-width row above bottom action buttons)
            if (!st->feedback_line.empty()) {
                Gdiplus::RectF fbr = theme::mirror_rect(
                    Gdiplus::RectF(pad, 534.0f, fw - pad * 2.0f, 22.0f), fw, rtl);
                g.DrawString(st->feedback_line.c_str(), -1, &f_sm, fbr, &sf_l,
                             st->feedback_is_err ? &br_err : &br_acc);
            }

            // Crisp modern buttons (locked/disabled buttons now show a clear subtle 1px muted frame)
            bool auto_locked = usage_auto_cli_locked(st);
            for (const auto& b : st->buttons) {
                bool dis = (st->cli_loading && (b.id == UBTN_AUTO_CLI || b.id == UBTN_PARSE_SAVE || b.id == UBTN_CLEAR)) ||
                           (b.id == UBTN_AUTO_CLI && auto_locked);
                bool hov = (!dis && st->hovered == b.id);
                theme::draw_glass_pill_button(g, b.rect, st->i18n->trw(b.label_key),
                                              b.primary, b.danger, hov, false, 8.7f, b.primary, rtl, dis);
            }

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            UsageBtnId h = UBTN_NONE;
            for (const auto& b : st->buttons) {
                if (hit_rect(b.rect, mx, my)) {
                    h = b.id;
                    break;
                }
            }
            int hp = -1;
            for (int pi = 0; pi < 5; ++pi) {
                if (hit_rect(st->plan_pills[pi], mx, my)) { hp = pi; break; }
            }
            if (h != st->hovered || hp != st->hovered_plan) {
                st->hovered = h;
                st->hovered_plan = hp;
                SetCursor(LoadCursorW(nullptr, (h != UBTN_NONE || hp >= 0) ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            for (int pi = 0; pi < 5; ++pi) {
                if (hit_rect(st->plan_pills[pi], mx, my)) {
                    AccountPlanStore pstore(st->engine->storage_root() / "account_plans.json");
                    pstore.load();
                    pstore.set_override(st->profile_id, static_cast<AccountPlanTier>(pi));
                    st->changed = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            UsageBtnId clicked = UBTN_NONE;
            for (const auto& b : st->buttons) {
                if (hit_rect(b.rect, mx, my)) {
                    clicked = b.id;
                    break;
                }
            }
            if (st->cli_loading && (clicked == UBTN_PARSE_SAVE || clicked == UBTN_CLEAR)) return 0;
            if (clicked == UBTN_PARSE_SAVE) {
                int len = GetWindowTextLengthW(st->edit_paste);
                std::wstring wbuf(static_cast<size_t>(std::max(0, len)) + 1, L'\0');
                if (len > 0) GetWindowTextW(st->edit_paste, &wbuf[0], len + 1);
                wbuf.resize(static_cast<size_t>(std::max(0, len)));

                int64_t now_ep = current_unix_epoch();
                std::time_t tt = static_cast<std::time_t>(now_ep);
                std::tm tm_buf{};
                localtime_s(&tm_buf, &tt);
                char iso[32] = {};
                std::strftime(iso, sizeof(iso), "%Y-%m-%d %H:%M:%S", &tm_buf);

                QuotaSnapshot parsed = parse_models_usage_text(wide_to_utf8(wbuf), now_ep, iso);
                if (!parsed.has_any_data()) {
                    st->feedback_line = st->i18n->trw("usage_parse_empty");
                    st->feedback_is_err = true;
                } else {
                    st->engine->update_profile_quota(st->profile_id, parsed);
                    {
                        QuotaHistoryStore hist(st->engine->storage_root() / "quota_history.json");
                        hist.load();
                        const AccountProfile* p_after = st->engine->find_profile(st->profile_id);
                        hist.record_snapshot(st->profile_id, p_after ? p_after->label : st->profile_id, parsed);
                    }
                    st->changed = true;
                    st->feedback_line = st->i18n->trw("usage_saved_ok");
                    st->feedback_is_err = false;
                    if (st->status_msg) *st->status_msg = st->i18n->tr("usage_saved_ok");
                    SetWindowTextW(st->edit_paste, L"");
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (clicked == UBTN_AUTO_CLI) {
                if (st->cli_loading || usage_auto_cli_locked(st)) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                st->cli_loading = true;
                st->cli_start_tick = GetTickCount();
                st->cli_anim_tick = 0;
                st->feedback_line = st->i18n->is_rtl()
                    ? L"در حال اتصال به Antigravity CLI..."
                    : L"Connecting to Antigravity CLI...";
                st->feedback_is_err = false;
                auto payload = std::make_shared<CliAsyncPayload>();
                st->cli_payload = payload;
                SetTimer(hwnd, TIMER_CLI_POLL, 60, nullptr);
                struct ThreadCtx {
                    HWND hwnd;
                    std::shared_ptr<CliAsyncPayload> payload;
                };
                auto* tctx = new ThreadCtx{hwnd, payload};
                HANDLE ht = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
                    std::unique_ptr<ThreadCtx> ctx(static_cast<ThreadCtx*>(p));
                    int64_t now_ep = current_unix_epoch();
                    std::time_t tt = static_cast<std::time_t>(now_ep);
                    std::tm tm_buf{};
                    localtime_s(&tm_buf, &tt);
                    char iso[32] = {};
                    std::strftime(iso, sizeof(iso), "%Y-%m-%d %H:%M:%S", &tm_buf);
                    ctx->payload->result = fetch_quota_from_agy_cli(now_ep, iso);
                    if (ctx->payload->hwnd_alive.load()) {
                        PostMessageW(ctx->hwnd, WM_APP_CLI_DONE, 0, 0);
                    }
                    return 0;
                }, tctx, 0, nullptr);
                if (ht) {
                    CloseHandle(ht);
                } else {
                    delete tctx;
                    KillTimer(hwnd, TIMER_CLI_POLL);
                    st->cli_loading = false;
                    st->cli_payload.reset();
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (clicked == UBTN_CHECK_LOCAL) {
                auto rd = st->engine->refresh_local_overages_config(st->profile_id, get_win_user_home_dir());
                if (rd.provenance == QuotaProvenance::VerifiedLocalConfig && rd.state != OverageState::Unknown) {
                    std::string m = st->i18n->tr("usage_local_found");
                    size_t pos = m.find("%s");
                    if (pos != std::string::npos) m.replace(pos, 2, rd.source_file);
                    st->feedback_line = utf8_to_wide(m);
                    st->feedback_is_err = false;
                    st->changed = true;
                    if (st->status_msg) *st->status_msg = m;
                } else {
                    st->feedback_line = st->i18n->trw("usage_local_none");
                    st->feedback_is_err = false;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (clicked == UBTN_COPY_AGY_CMD) {
                if (copy_wide_text_to_clipboard(hwnd, kAgyInstallCmdW)) {
                    st->feedback_line = st->i18n->is_rtl()
                        ? L"دستور نصب agy در کلیپ‌بورد کپی شد — در PowerShell جای‌گذاری کنید."
                        : L"Copied agy install command to clipboard — paste it in PowerShell.";
                    st->feedback_is_err = false;
                } else {
                    st->feedback_line = st->i18n->is_rtl()
                        ? L"کپی در کلیپ‌بورد ناموفق بود."
                        : L"Failed to copy command to clipboard.";
                    st->feedback_is_err = true;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (clicked == UBTN_CLEAR) {
                st->engine->clear_profile_quota(st->profile_id);
                {
                    CliAccountBindingStore bstore(st->engine->storage_root() / "cli_bindings.json");
                    bstore.load();
                    bstore.clear_binding(st->profile_id);
                }
                st->changed = true;
                st->feedback_line = L"";
                st->feedback_is_err = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (clicked == UBTN_CLOSE) {
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, theme::CrTextPrimary());
            SetBkColor(hdc, theme::CrSurfaceInput());
            return reinterpret_cast<LRESULT>(st->input_brush);
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_TIMER:
            if (wp == TIMER_CLI_POLL && st->cli_loading) {
                st->cli_anim_tick++;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == TIMER_IDE_WATCH) {
                bool now_open = usage_is_ide_open(st);
                if (now_open != st->ide_open_cached) {
                    st->ide_open_cached = now_open;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (wp == TIMER_USAGE_ANIM) {
                if (st->gauge_anim < 1.0f) {
                    st->gauge_anim = std::min(1.0f, st->gauge_anim + 0.12f);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    KillTimer(hwnd, TIMER_USAGE_ANIM);
                }
                return 0;
            }
            break;
        case WM_APP_CLI_DONE: {
            KillTimer(hwnd, TIMER_CLI_POLL);
            st->cli_loading = false;
            if (st->cli_payload) {
                AgyCliQuotaResult cli = st->cli_payload->result;
                st->cli_payload.reset();
                if (cli.ok && cli.snapshot.has_any_data()) {
                    CliAccountBindingStore bstore(st->engine->storage_root() / "cli_bindings.json");
                    bstore.load();
                    auto chk = bstore.check_binding(st->profile_id, cli.cli_email);
                    if (!chk.allowed) {
                        std::wstring em_live = utf8_to_wide(mask_email_for_display(cli.cli_email));
                        std::wstring msg;
                        if (chk.error_code == "owned_by_other_card") {
                            const AccountProfile* other = st->engine->find_profile(chk.conflicting_card_id);
                            std::wstring other_lbl = other ? utf8_to_wide(other->label) : utf8_to_wide(chk.conflicting_card_id);
                            msg = st->i18n->is_rtl()
                                ? (L"ذخیره متوقف شد — تضاد اکانت شناسایی شد!\n\nایمیل فعلی CLI (" + em_live +
                                   L") متعلق به کارت «" + other_lbl + L"» است، نه این کارت.\n\n"
                                   L"برای جلوگیری از قاطی شدن سهمیه‌ها، اول به اکانت درست سوییچ کنید.")
                                : (L"Save blocked — Account mismatch detected!\n\nThe active CLI email (" + em_live +
                                   L") is bound to \"" + other_lbl + L"\", not this card.\n\n"
                                   L"Switch to the matching account first to avoid mixing up quotas.");
                        } else {
                            std::wstring em_exp = utf8_to_wide(mask_email_for_display(chk.expected_email));
                            msg = st->i18n->is_rtl()
                                ? (L"ذخیره متوقف شد — تضاد اکانت شناسایی شد!\n\nاین کارت به ایمیل " + em_exp +
                                   L" متصل است، اما CLI الان روی " + em_live + L" لاگین است.\n\n"
                                   L"برای تغییر ایمیل این کارت، ابتدا دکمه «پاک کردن» را بزنید.")
                                : (L"Save blocked — Account mismatch detected!\n\nThis card is bound to " + em_exp +
                                   L", but CLI is signed in as " + em_live + L".\n\n"
                                   L"Click Clear first if you want to rebind this card.");
                        }
                        st->feedback_line = st->i18n->is_rtl()
                            ? L"تضاد ایمیل اکانت شناسایی شد — ذخیره متوقف شد."
                            : L"Account email mismatch detected — save blocked.";
                        st->feedback_is_err = true;
                        UINT rtl_mb = st->i18n->is_rtl() ? (MB_RTLREADING | MB_RIGHT) : 0;
                        MessageBoxW(hwnd, msg.c_str(),
                                    st->i18n->trw("app_window_title").c_str(), MB_OK | MB_ICONERROR | rtl_mb);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }

                    st->engine->update_profile_quota(st->profile_id, cli.snapshot);
                    if (!cli.cli_email.empty()) {
                        bstore.bind_email(st->profile_id, cli.cli_email);
                    }
                    {
                        QuotaHistoryStore hist(st->engine->storage_root() / "quota_history.json");
                        hist.load();
                        const AccountProfile* p_after = st->engine->find_profile(st->profile_id);
                        hist.record_snapshot(st->profile_id, p_after ? p_after->label : st->profile_id, cli.snapshot);
                    }
                    st->changed = true;
                    st->gauge_anim = 0.0f;
                    SetTimer(hwnd, TIMER_USAGE_ANIM, 30, nullptr);
                    st->feedback_line = st->i18n->trw("usage_cli_ok");
                    st->feedback_is_err = false;
                    if (st->status_msg) *st->status_msg = st->i18n->tr("usage_cli_ok");
                } else if (!cli.cli_found || cli.error_code == kAgyErrorCliNotFound) {
                    st->feedback_line = st->i18n->trw("usage_cli_missing");
                    st->feedback_is_err = true;
                    if (st->agy_cli_available) {
                        st->agy_cli_available = false;
                        RECT cur_rc{};
                        GetClientRect(hwnd, &cur_rc);
                        build_usage_layout(st, static_cast<float>(std::max(1L, cur_rc.right - cur_rc.left)));
                    }
                } else {
                    st->feedback_line = st->i18n->trw("usage_cli_empty");
                    st->feedback_is_err = true;
                    bool is_to = (cli.raw_excerpt.find("timeout=yes") != std::string::npos);
                    std::wstring diag = is_to
                        ? (st->i18n->is_rtl()
                            ? L"زمان انتظار برای پاسخ ابزار agy تمام شد (احتمالاً اتصال اینترنت/VPN کند بوده یا Antigravity هنوز در حال بارگذاری بوده است).\n\nیک بار دیگر «خواندن خودکار» را بزنید یا متن سهمیه را از IDE کپی و بالا جای‌گذاری کنید."
                            : L"Timed out waiting for 'agy' CLI (slow network/VPN or Antigravity IDE still initializing).\n\nTry Auto-Read again, or paste usage text from IDE Settings > Models & Usage.")
                        : st->i18n->trw("usage_cli_empty");
                    if (!cli.error_code.empty() || !cli.raw_excerpt.empty()) {
                        diag += L"\n\n[" + utf8_to_wide(cli.error_code) + L"]\n" + utf8_to_wide(cli.raw_excerpt);
                    }
                    UINT rtl_mb = st->i18n->is_rtl() ? (MB_RTLREADING | MB_RIGHT) : 0;
                    MessageBoxW(hwnd, diag.c_str(),
                                st->i18n->trw("app_window_title").c_str(), MB_OK | MB_ICONWARNING | rtl_mb);
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_CLI_POLL);
            KillTimer(hwnd, TIMER_IDE_WATCH);
            KillTimer(hwnd, TIMER_USAGE_ANIM);
            if (st->cli_payload) st->cli_payload->hwnd_alive.store(false);
            if (st->font) DeleteObject(st->font);
            if (st->input_brush) DeleteObject(st->input_brush);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

bool show_usage_dialog(HWND parent,
                       const I18n& i18n,
                       const std::string& profile_id,
                       ProfileEngine& engine,
                       std::string& out_status_msg,
                       const IPlatformOps* platform,
                       const std::string& active_profile_id) {
    static bool registered = false;
    const wchar_t* cls = L"AQS010UsageDialogClass";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = usage_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    UsageDlgState st;
    st.i18n = &i18n;
    st.engine = &engine;
    st.platform = platform;
    st.active_profile_id = active_profile_id;
    st.profile_id = profile_id;
    st.status_msg = &out_status_msg;

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 680, h = 672;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, i18n.trw("dlg_usage_title").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return false;

    run_modal_loop(parent, dlg, st.done);
    return st.changed;
}

} // namespace aqs
