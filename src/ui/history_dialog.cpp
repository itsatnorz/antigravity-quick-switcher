#include "history_dialog.hpp"
#include "theme.hpp"
#include "../core/switch_history.hpp"

#include <commdlg.h>
#include <shlobj.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace aqs {

namespace {

bool hit_rect_hist(const Gdiplus::RectF& r, float x, float y) {
    return x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height;
}

std::wstring get_documents_dir_hist() {
    PWSTR p = nullptr;
    std::wstring res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p)) && p) {
        res = p;
        CoTaskMemFree(p);
    }
    return res;
}

struct HistoryDlgState {
    const I18n* i18n = nullptr;
    ProfileEngine* engine = nullptr;
    std::string* status_msg = nullptr;
    bool restored = false;
    bool done = false;

    std::vector<SwitchHistoryEntry> events;
    int scroll_y = 0;
    int max_scroll_y = 0;
    std::wstring feedback_line;
    bool feedback_is_err = false;

    Gdiplus::RectF r_export{};
    Gdiplus::RectF r_restore{};
    Gdiplus::RectF r_close{};
    int hovered = 0; // 1=export, 2=restore, 3=close
};

std::wstring outcome_label(const I18n* i18n, const std::string& outcome) {
    if (outcome == "switched") return i18n->trw("hist_out_switched");
    if (outcome == "cancelled") return i18n->trw("hist_out_cancelled");
    if (outcome == "checkpoint_failed") return i18n->trw("hist_out_chk_fail");
    return i18n->trw("hist_out_failed");
}

Gdiplus::Color outcome_color(const std::string& outcome) {
    if (outcome == "switched") return theme::StatusRunning();
    if (outcome == "cancelled") return theme::TextSecondary();
    return theme::DangerText();
}

LRESULT CALLBACK history_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<HistoryDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<HistoryDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            st->scroll_y = std::clamp(st->scroll_y - (delta / 120) * 32, 0, st->max_scroll_y);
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
            const float pad = 22.0f;

            Gdiplus::Bitmap bmp(w, h, PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&bmp);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
            theme::draw_liquid_ambient_bg(g, fw, fh);

            Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
            Gdiplus::Font f_hdr(&ff, 11.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_th(&ff, 8.2f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_cell(&ff, 8.1f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::Font f_sm(&ff, 7.6f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);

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

            Gdiplus::StringFormat sf_c;
            sf_c.SetAlignment(Gdiplus::StringAlignmentCenter);
            sf_c.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf_c.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            // Header
            g.DrawString(st->i18n->trw("dlg_history_title").c_str(), -1, &f_hdr,
                         Gdiplus::RectF(pad, 12.0f, fw - pad * 2.0f, 28.0f), &sf_l, &br_pri);
            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, 0.0f, 48.0f, fw, 48.0f);
            }

            // Events card
            Gdiplus::RectF card(pad, 58.0f, fw - pad * 2.0f, fh - 156.0f);
            theme::draw_glass_panel(g, card, 16.0f, false, false);

            float inner_w = card.Width - 24.0f;
            float cw[4] = { inner_w * 0.24f, inner_w * 0.34f, inner_w * 0.20f, inner_w * 0.22f };
            float cx[4] = { card.X + 12.0f, 0.0f, 0.0f, 0.0f };
            for (int i = 1; i < 4; ++i) cx[i] = cx[i - 1] + cw[i - 1];

            const char* hdr_keys[4] = { "hist_col_time", "hist_col_route", "hist_col_trigger", "hist_col_outcome" };
            for (int i = 0; i < 4; ++i) {
                Gdiplus::RectF hr = theme::mirror_rect(Gdiplus::RectF(cx[i] + 4.0f, card.Y + 8.0f, cw[i] - 8.0f, 22.0f), fw, rtl);
                g.DrawString(st->i18n->trw(hdr_keys[i]).c_str(), -1, &f_th, hr, &sf_l, &br_sec);
            }
            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, card.X + 12.0f, card.Y + 34.0f, card.X + card.Width - 12.0f, card.Y + 34.0f);
            }

            float rows_top = card.Y + 38.0f;
            float rows_h = card.Height - 46.0f;
            const float row_h = 30.0f;
            float total_h = static_cast<float>(st->events.size()) * (row_h + 2.0f);
            st->max_scroll_y = std::max(0, static_cast<int>(std::ceil(total_h - rows_h)));
            st->scroll_y = std::clamp(st->scroll_y, 0, st->max_scroll_y);

            if (st->events.empty()) {
                g.DrawString(st->i18n->trw("hist_empty").c_str(), -1, &f_cell,
                             Gdiplus::RectF(card.X + 18.0f, rows_top + 10.0f, card.Width - 36.0f, rows_h - 20.0f),
                             &sf_c, &br_sec);
            } else {
                Gdiplus::GraphicsState cs = g.Save();
                g.SetClip(Gdiplus::RectF(card.X + 8.0f, rows_top, card.Width - 16.0f, rows_h));
                for (size_t i = 0; i < st->events.size(); ++i) {
                    const auto& e = st->events[i];
                    float ry = rows_top + static_cast<float>(i) * (row_h + 2.0f) - static_cast<float>(st->scroll_y);
                    if (ry + row_h < rows_top || ry > rows_top + rows_h) continue;

                    std::wstring c0 = localize_display_digits(utf8_to_wide(e.timestamp), rtl);
                    std::wstring from_w = e.from_label.empty() ? L"—" : utf8_to_wide(e.from_label);
                    std::wstring to_w = e.to_label.empty() ? L"—" : utf8_to_wide(e.to_label);
                    std::wstring c1 = from_w + (rtl ? L"  ←  " : L"  →  ") + to_w;
                    std::wstring c2 = (e.trigger == "recommendation")
                                          ? st->i18n->trw("hist_trig_rec")
                                          : st->i18n->trw("hist_trig_manual");
                    std::wstring c3 = outcome_label(st->i18n, e.outcome);
                    if (e.checkpoint_created) c3 += L" ✓";

                    Gdiplus::SolidBrush br_out(outcome_color(e.outcome));
                    g.DrawString(c0.c_str(), -1, &f_cell, theme::mirror_rect({cx[0] + 4.0f, ry, cw[0] - 8.0f, row_h}, fw, rtl), &sf_l, &br_ter);
                    g.DrawString(c1.c_str(), -1, &f_cell, theme::mirror_rect({cx[1] + 4.0f, ry, cw[1] - 8.0f, row_h}, fw, rtl), &sf_l, &br_pri);
                    g.DrawString(c2.c_str(), -1, &f_cell, theme::mirror_rect({cx[2] + 4.0f, ry, cw[2] - 8.0f, row_h}, fw, rtl), &sf_l, &br_sec);
                    g.DrawString(c3.c_str(), -1, &f_cell, theme::mirror_rect({cx[3] + 4.0f, ry, cw[3] - 8.0f, row_h}, fw, rtl), &sf_l, &br_out);
                }
                g.Restore(cs);
            }

            // Feedback line + footer buttons
            std::wstring fb = st->feedback_line.empty() ? st->i18n->trw("hist_backup_hint") : st->feedback_line;
            g.DrawString(fb.c_str(), -1, &f_sm,
                         Gdiplus::RectF(pad, fh - 86.0f, fw - pad * 2.0f, 24.0f),
                         &sf_l, st->feedback_line.empty() ? &br_ter : (st->feedback_is_err ? &br_err : &br_acc));

            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, 0.0f, fh - 58.0f, fw, fh - 58.0f);
            }

            st->r_export  = theme::mirror_rect({pad, fh - 46.0f, 166.0f, 34.0f}, fw, rtl);
            st->r_restore = theme::mirror_rect({pad + 174.0f, fh - 46.0f, 174.0f, 34.0f}, fw, rtl);
            st->r_close   = theme::mirror_rect({fw - pad - 96.0f, fh - 46.0f, 96.0f, 34.0f}, fw, rtl);

            theme::draw_glass_pill_button(g, st->r_export, st->i18n->trw("hist_export_backup"),
                                          true, false, st->hovered == 1, false, 8.4f, true, rtl);
            theme::draw_glass_pill_button(g, st->r_restore, st->i18n->trw("hist_restore_backup"),
                                          false, false, st->hovered == 2, false, 8.4f, false, rtl);
            theme::draw_glass_pill_button(g, st->r_close, st->i18n->trw("dlg_close"),
                                          false, false, st->hovered == 3, false, 8.6f, false, rtl);

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int h = 0;
            if (hit_rect_hist(st->r_export, mx, my)) h = 1;
            else if (hit_rect_hist(st->r_restore, mx, my)) h = 2;
            else if (hit_rect_hist(st->r_close, mx, my)) h = 3;
            if (h != st->hovered) {
                st->hovered = h;
                SetCursor(LoadCursorW(nullptr, h ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            if (hit_rect_hist(st->r_export, mx, my)) {
                std::wstring init_dir = get_documents_dir_hist();
                wchar_t file_buf[MAX_PATH] = L"antigravity_switcher_backup.json";
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"JSON Files (*.json)\0*.json\0";
                ofn.lpstrDefExt = L"json";
                ofn.lpstrInitialDir = init_dir.empty() ? nullptr : init_dir.c_str();
                ofn.lpstrFile = file_buf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
                if (GetSaveFileNameW(&ofn)) {
                    auto res = export_unified_backup(st->engine->storage_root(), std::filesystem::path(file_buf));
                    if (res.ok) {
                        st->feedback_line = st->i18n->trw("hist_export_ok");
                        st->feedback_is_err = false;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("hist_export_ok");
                    } else {
                        st->feedback_line = st->i18n->trw("hist_export_fail");
                        st->feedback_is_err = true;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("hist_export_fail");
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (hit_rect_hist(st->r_restore, mx, my)) {
                std::wstring init_dir = get_documents_dir_hist();
                wchar_t file_buf[MAX_PATH] = L"";
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"JSON Files (*.json)\0*.json\0";
                ofn.lpstrInitialDir = init_dir.empty() ? nullptr : init_dir.c_str();
                ofn.lpstrFile = file_buf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    std::filesystem::path src(file_buf);
                    auto res = restore_unified_backup(src, st->engine->storage_root(), false);
                    if (!res.ok && res.error_code == "overwrite_confirm_required") {
                        int ans = MessageBoxW(hwnd,
                                              st->i18n->trw("hist_restore_confirm_msg").c_str(),
                                              st->i18n->trw("hist_restore_confirm_title").c_str(),
                                              MB_YESNO | MB_ICONWARNING);
                        if (ans != IDYES) return 0;
                        res = restore_unified_backup(src, st->engine->storage_root(), true);
                    }
                    if (res.ok) {
                        st->restored = true;
                        st->engine->load_config();
                        SwitchHistoryStore hs(st->engine->storage_root() / "history.json");
                        hs.load();
                        st->events = hs.list();
                        st->feedback_line = st->i18n->trw("hist_restore_ok");
                        st->feedback_is_err = false;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("hist_restore_ok");
                    } else {
                        st->feedback_line = st->i18n->trw("hist_restore_fail");
                        st->feedback_is_err = true;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("hist_restore_fail");
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (hit_rect_hist(st->r_close, mx, my)) {
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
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
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

bool show_history_dialog(HWND parent,
                         const I18n& i18n,
                         ProfileEngine& engine,
                         std::string& out_status_msg) {
    static bool registered = false;
    const wchar_t* cls = L"AQS100HistoryDialogClass";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = history_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    SwitchHistoryStore hs(engine.storage_root() / "history.json");
    hs.load();

    HistoryDlgState st;
    st.i18n = &i18n;
    st.engine = &engine;
    st.status_msg = &out_status_msg;
    st.events = hs.list();

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 740, h = 540;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, i18n.trw("dlg_history_title").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return false;

    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG msg{};
    while (!st.done) {
        BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
        if (gm == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (gm < 0) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    return st.restored;
}

} // namespace aqs
