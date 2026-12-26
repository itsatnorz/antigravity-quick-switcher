#include "dialogs.hpp"
#include "dialog_helpers.hpp"
#include "../core/task_checkpoint.hpp"
#include "theme.hpp"

#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace aqs {

using dlg_detail::browse_for_folder;
using dlg_detail::create_ui_font;
using dlg_detail::get_win_documents_dir;
using dlg_detail::get_win_user_home_dir;
using dlg_detail::hit_rect;
using dlg_detail::run_modal_loop;

// ---------- Liquid Glass Task Recovery & Checkpoint Dialogs (EN LTR + FA RTL) ----------

namespace {

std::wstring get_edit_wide_text(HWND hEdit) {
    if (!hEdit) return L"";
    int len = GetWindowTextLengthW(hEdit);
    if (len <= 0) return L"";
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(hEdit, &buf[0], len + 1);
    buf.resize(static_cast<size_t>(len));
    return buf;
}

std::wstring lf_to_crlf_wide(const std::string& utf8) {
    std::string out;
    out.reserve(utf8.size() + 64);
    for (size_t i = 0; i < utf8.size(); ++i) {
        if (utf8[i] == '\n' && (i == 0 || utf8[i - 1] != '\r')) {
            out.push_back('\r');
        }
        out.push_back(utf8[i]);
    }
    return utf8_to_wide(out);
}

bool copy_wide_to_clipboard(HWND owner, const std::wstring& text) {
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
        memcpy(dst, text.c_str(), bytes);
        GlobalUnlock(hMem);
    }
    SetClipboardData(CF_UNICODETEXT, hMem);
    CloseClipboard();
    return true;
}

std::wstring format_git_preview_line(const GitWorkspaceState& git, bool rtl) {
    if (git.is_git_repo) {
        std::wstring br = utf8_to_wide(git.branch);
        std::wstring ch = utf8_to_wide(git.commit_hash);
        if (rtl) {
            return L"شاخه: " + br + L"  ·  کامیت: " + ch +
                   L"  ·  فایل‌های تغییریافته: " + std::to_wstring(git.changed_files.size());
        }
        return L"Branch: " + br + L"  ·  Commit: " + ch +
               L"  ·  Changed files: " + std::to_wstring(git.changed_files.size());
    }
    if (!git.status_note.empty()) {
        return utf8_to_wide(git.status_note);
    }
    return rtl ? L"پوشه پروژه انتخاب نشده (اختیاری)" : L"No project folder selected (optional)";
}

// ----- Create Checkpoint Modal -----

struct CreateChkState {
    const I18n* i18n = nullptr;
    std::filesystem::path storage_root;
    std::string account_id;
    std::string account_label;
    bool pre_switch_mode = false;
    std::string* status_msg = nullptr;
    bool saved = false;
    bool done = false;

    GitWorkspaceState git_state;
    std::wstring feedback_line;
    bool feedback_is_error = false;

    HWND edit_path = nullptr;
    HWND edit_task = nullptr;
    HWND edit_prompt = nullptr;
    HWND edit_next = nullptr;
    HWND edit_notes = nullptr;
    HFONT font = nullptr;
    HBRUSH input_brush = nullptr;

    Gdiplus::RectF r_browse{};
    Gdiplus::RectF r_scan{};
    Gdiplus::RectF r_save{};
    Gdiplus::RectF r_skip{};
    int hovered = 0; // 1=browse, 2=scan, 3=save, 4=skip
};

void refresh_git_preview(CreateChkState* st, HWND hwnd) {
    std::string path_u8 = wide_to_utf8(get_edit_wide_text(st->edit_path));
    if (path_u8.empty()) {
        st->git_state = GitWorkspaceState{};
    } else {
        st->git_state = inspect_git_workspace(std::filesystem::path(path_u8));
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

LRESULT CALLBACK create_chk_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<CreateChkState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<CreateChkState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            float fw = static_cast<float>(std::max(1L, rc.right - rc.left));
            bool rtl = st->i18n->is_rtl();

            st->font = create_ui_font(9, false, st->i18n ? st->i18n->is_rtl() : false);
            st->input_brush = CreateSolidBrush(theme::CrSurfaceInput());
            DWORD align = rtl ? ES_RIGHT : ES_LEFT;
            HINSTANCE hi = GetModuleHandleW(nullptr);

            Gdiplus::RectF path_well = theme::mirror_rect(
                Gdiplus::RectF(28.0f, 102.0f, fw - 28.0f * 2.0f - 178.0f, 30.0f), fw, rtl);
            st->edit_path = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT,
                static_cast<int>(path_well.X) + 8, static_cast<int>(path_well.Y) + 5,
                static_cast<int>(path_well.Width) - 16, 20,
                hwnd, reinterpret_cast<HMENU>(3001), hi, nullptr);
            SendMessageW(st->edit_path, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            int full_x = 36;
            int full_w = static_cast<int>(fw) - 72;

            st->edit_task = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | align,
                full_x, 208, full_w, 20,
                hwnd, reinterpret_cast<HMENU>(3002), hi, nullptr);
            SendMessageW(st->edit_task, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->edit_prompt = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | align,
                full_x, 274, full_w, 52,
                hwnd, reinterpret_cast<HMENU>(3003), hi, nullptr);
            SendMessageW(st->edit_prompt, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            theme::apply_dark_control_theme(st->edit_prompt);

            st->edit_next = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | align,
                full_x, 368, full_w, 52,
                hwnd, reinterpret_cast<HMENU>(3004), hi, nullptr);
            SendMessageW(st->edit_next, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            theme::apply_dark_control_theme(st->edit_next);

            st->edit_notes = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | align,
                full_x, 462, full_w, 46,
                hwnd, reinterpret_cast<HMENU>(3005), hi, nullptr);
            SendMessageW(st->edit_notes, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            theme::apply_dark_control_theme(st->edit_notes);

            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, theme::CrTextPrimary());
            SetBkColor(hdc, theme::CrSurfaceInput());
            return reinterpret_cast<LRESULT>(st->input_brush);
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
            const float pad = 28.0f;

            Gdiplus::Bitmap bmp(w, h, PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&bmp);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
            theme::draw_liquid_ambient_bg(g, fw, fh);

            Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
            Gdiplus::Font f_lbl(&ff, 8.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_sm(&ff, 8.1f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);

            Gdiplus::SolidBrush br_pri(theme::TextPrimary());
            Gdiplus::SolidBrush br_sec(theme::TextSecondary());
            Gdiplus::SolidBrush br_warn(theme::WarningText());
            Gdiplus::SolidBrush br_err(theme::DangerText());

            Gdiplus::StringFormat sf;
            sf.SetAlignment(Gdiplus::StringAlignmentNear);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            Gdiplus::StringFormat sf_wrap;
            sf_wrap.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_wrap.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf_wrap.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            // 0. Clear Helpful Intro Banner (explains why Checkpoints exist & how to use Ctrl+V)
            {
                Gdiplus::RectF banner(pad, 14.0f, fw - pad * 2.0f, 50.0f);
                Gdiplus::Color acc = theme::AccentPrimary();
                Gdiplus::GraphicsPath bp;
                theme::add_rounded_rect(bp, banner, 12.0f);
                Gdiplus::SolidBrush bfill(Gdiplus::Color(theme::is_light() ? 22 : 34, acc.GetR(), acc.GetG(), acc.GetB()));
                g.FillPath(&bfill, &bp);
                Gdiplus::Pen bpen(Gdiplus::Color(theme::is_light() ? 80 : 115, acc.GetR(), acc.GetG(), acc.GetB()), 1.0f);
                g.DrawPath(&bpen, &bp);
                std::wstring intro = rtl
                    ? L"چک‌پوینت چیست؟ وضعیت فعلی پروژه (مسیر + Git) و یادداشت کار را ذخیره می‌کند تا در اکانت جدید فقط با Ctrl+V دقیقاً از ادامه کار پیش بروید."
                    : L"What is a Checkpoint? Saves your project path, Git state, and task notes so you can press Ctrl+V in your new account to resume seamlessly.";
                g.DrawString(intro.c_str(), -1, &f_sm,
                             Gdiplus::RectF(banner.X + 14.0f, banner.Y + 4.0f, banner.Width - 28.0f, banner.Height - 8.0f),
                             &sf_wrap, &br_pri);
            }

            // 1. Project Path + Browse + Scan Git
            g.DrawString(st->i18n->trw("chk_project_path").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad, 74.0f, fw - pad * 2.0f, 22.0f), &sf, &br_pri);

            Gdiplus::RectF path_well = theme::mirror_rect(
                Gdiplus::RectF(pad, 102.0f, fw - pad * 2.0f - 178.0f, 30.0f), fw, rtl);
            theme::draw_glass_well(g, path_well, 12.0f);

            st->r_browse = theme::mirror_rect(Gdiplus::RectF(fw - pad - 170.0f, 102.0f, 82.0f, 30.0f), fw, rtl);
            st->r_scan   = theme::mirror_rect(Gdiplus::RectF(fw - pad - 82.0f,  102.0f, 82.0f, 30.0f), fw, rtl);
            theme::draw_glass_pill_button(g, st->r_browse, st->i18n->trw("dlg_browse"),
                                          false, false, st->hovered == 1, false, 8.2f, false, rtl);
            theme::draw_glass_pill_button(g, st->r_scan, st->i18n->trw("chk_scan_git"),
                                          false, false, st->hovered == 2, false, 8.2f, false, rtl);

            // 2. Read-only Git preview strip
            Gdiplus::RectF git_r(pad, 138.0f, fw - pad * 2.0f, 30.0f);
            theme::draw_glass_panel(g, git_r, 12.0f, false, false);
            std::wstring git_line = st->i18n->trw("chk_git_preview") + L"  " +
                                    format_git_preview_line(st->git_state, rtl);
            Gdiplus::SolidBrush& git_br = (!st->git_state.is_git_repo && !st->git_state.status_note.empty())
                                              ? br_warn : br_sec;
            g.DrawString(git_line.c_str(), -1, &f_sm,
                         Gdiplus::RectF(git_r.X + 12.0f, git_r.Y, git_r.Width - 24.0f, git_r.Height),
                         &sf, &git_br);

            // 3. Task description (clean 8px gap below label)
            g.DrawString(st->i18n->trw("chk_task_desc").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad, 176.0f, fw - pad * 2.0f, 22.0f), &sf, &br_pri);
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 203.0f, fw - pad * 2.0f, 30.0f), 12.0f);

            // 4. Last prompt (clean 8px gap below label)
            g.DrawString(st->i18n->trw("chk_last_prompt").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad, 241.0f, fw - pad * 2.0f, 22.0f), &sf, &br_pri);
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 268.0f, fw - pad * 2.0f, 64.0f), 12.0f);

            // 5. Next steps (clean 8px gap below label)
            g.DrawString(st->i18n->trw("chk_next_steps").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad, 336.0f, fw - pad * 2.0f, 22.0f), &sf, &br_pri);
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 362.0f, fw - pad * 2.0f, 64.0f), 12.0f);

            // 6. Recovery notes (clean 8px gap below label)
            g.DrawString(st->i18n->trw("chk_notes").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad, 430.0f, fw - pad * 2.0f, 22.0f), &sf, &br_pri);
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 456.0f, fw - pad * 2.0f, 58.0f), 12.0f);

            // 7. Honest note / feedback
            std::wstring note_txt = st->feedback_line.empty()
                                        ? st->i18n->trw("chk_honest_note")
                                        : st->feedback_line;
            g.DrawString(note_txt.c_str(), -1, &f_sm,
                         Gdiplus::RectF(pad, 520.0f, fw - pad * 2.0f, 32.0f),
                         &sf_wrap, st->feedback_is_error ? &br_err : &br_sec);

            // 8. Footer buttons
            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, 0.0f, fh - 60.0f, fw, fh - 60.0f);
            }
            st->r_save = theme::mirror_rect(Gdiplus::RectF(fw - pad - 146.0f, fh - 48.0f, 146.0f, 36.0f), fw, rtl);
            st->r_skip = theme::mirror_rect(Gdiplus::RectF(fw - pad - 146.0f - 10.0f - 104.0f, fh - 48.0f, 104.0f, 36.0f), fw, rtl);

            theme::draw_glass_pill_button(g, st->r_save, st->i18n->trw("chk_save_btn"),
                                          true, false, st->hovered == 3, false, 9.0f, true, rtl);
            theme::draw_glass_pill_button(g, st->r_skip,
                                          st->i18n->trw(st->pre_switch_mode ? "chk_skip_btn" : "dlg_cancel"),
                                          false, false, st->hovered == 4, false, 9.0f, false, rtl);

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int h = 0;
            if (hit_rect(st->r_browse, mx, my)) h = 1;
            else if (hit_rect(st->r_scan, mx, my)) h = 2;
            else if (hit_rect(st->r_save, mx, my)) h = 3;
            else if (hit_rect(st->r_skip, mx, my)) h = 4;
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
            if (hit_rect(st->r_browse, mx, my)) {
                std::wstring folder = browse_for_folder(hwnd);
                if (!folder.empty()) {
                    SetWindowTextW(st->edit_path, folder.c_str());
                    refresh_git_preview(st, hwnd);
                }
            } else if (hit_rect(st->r_scan, mx, my)) {
                refresh_git_preview(st, hwnd);
            } else if (hit_rect(st->r_save, mx, my)) {
                std::string path_u8   = wide_to_utf8(get_edit_wide_text(st->edit_path));
                std::string task_u8   = wide_to_utf8(get_edit_wide_text(st->edit_task));
                std::string prompt_u8 = wide_to_utf8(get_edit_wide_text(st->edit_prompt));
                std::string next_u8   = wide_to_utf8(get_edit_wide_text(st->edit_next));
                std::string notes_u8  = wide_to_utf8(get_edit_wide_text(st->edit_notes));

                if (task_u8.empty() && path_u8.empty()) {
                    st->feedback_line = st->i18n->trw("chk_need_desc");
                    st->feedback_is_error = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }

                TaskCheckpoint cp;
                cp.account_id = st->account_id;
                cp.account_label = st->account_label;
                cp.project_path = path_u8;
                cp.task_description = task_u8;
                cp.last_prompt = prompt_u8;
                cp.next_steps = next_u8;
                cp.recovery_notes = notes_u8;
                if (!path_u8.empty()) {
                    cp.git = inspect_git_workspace(std::filesystem::path(path_u8));
                }

                std::string handoff_prompt = generate_recovery_prompt(cp, st->i18n->is_rtl());

                std::string ui_msg;
                bool ui_err = false;
                if (!save_checkpoint_for_ui(st->storage_root, std::move(cp), *st->i18n, ui_msg, ui_err)) {
                    st->saved = false;
                    st->feedback_line = utf8_to_wide(ui_msg);
                    st->feedback_is_error = true;
                    if (st->status_msg) *st->status_msg = ui_msg;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }

                if (!handoff_prompt.empty() && OpenClipboard(hwnd)) {
                    EmptyClipboard();
                    std::wstring wprompt = utf8_to_wide(handoff_prompt);
                    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, (wprompt.size() + 1) * sizeof(wchar_t));
                    if (hmem) {
                        void* ptr = GlobalLock(hmem);
                        if (ptr) {
                            memcpy(ptr, wprompt.c_str(), (wprompt.size() + 1) * sizeof(wchar_t));
                            GlobalUnlock(hmem);
                            SetClipboardData(CF_UNICODETEXT, hmem);
                        } else {
                            GlobalFree(hmem);
                        }
                    }
                    CloseClipboard();
                    ui_msg = st->i18n->is_rtl()
                        ? "چک‌پوینت ذخیره شد و پرامپت ادامه کار در کلیپ‌بورد کپی شد (در اکانت جدید Ctrl+V بزنید)."
                        : "Checkpoint saved & Resume Handoff Prompt copied to clipboard (paste with Ctrl+V in new account).";
                }
                st->saved = true;
                if (st->status_msg) *st->status_msg = ui_msg;
                st->done = true;
                DestroyWindow(hwnd);
            } else if (hit_rect(st->r_skip, mx, my)) {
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
        case WM_DESTROY:
            if (st && st->font) DeleteObject(st->font);
            if (st && st->input_brush) DeleteObject(st->input_brush);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ----- Saved Checkpoints & Recovery Prompt Inspector Modal -----

struct CheckpointsDlgState {
    const I18n* i18n = nullptr;
    std::filesystem::path storage_root;
    std::string account_id;
    std::string account_label;
    std::string* status_msg = nullptr;
    bool done = false;

    std::vector<TaskCheckpoint> all_items;
    std::vector<TaskCheckpoint> items;
    int selected_idx = -1;
    std::wstring feedback_line;
    bool feedback_is_err = false;

    HWND edit_search = nullptr;
    HWND edit_preview = nullptr;
    int list_scroll = 0;
    int hovered_item = -1;
    Gdiplus::RectF r_list_area{};
    HFONT font = nullptr;
    HBRUSH input_brush = nullptr;

    Gdiplus::RectF r_copy{};
    Gdiplus::RectF r_new{};
    Gdiplus::RectF r_export{};
    Gdiplus::RectF r_import{};
    Gdiplus::RectF r_del{};
    Gdiplus::RectF r_close{};
    int hovered = 0; // 1=copy, 2=new, 3=del, 4=close, 5=export, 6=import
};

void apply_checkpoint_filter_ui(CheckpointsDlgState* st) {
    std::string kw;
    if (st->edit_search) {
        int len = GetWindowTextLengthW(st->edit_search);
        if (len > 0) {
            std::wstring wbuf(static_cast<size_t>(len) + 1, L'\0');
            GetWindowTextW(st->edit_search, &wbuf[0], len + 1);
            wbuf.resize(static_cast<size_t>(len));
            kw = wide_to_utf8(wbuf);
        }
    }

    CheckpointFilter f;
    f.keyword = kw;
    st->items = filter_checkpoints(st->all_items, f);
    st->list_scroll = 0;
    st->hovered_item = -1;

    if (!st->items.empty()) {
        st->selected_idx = 0;
        std::string prompt = generate_recovery_prompt(st->items[0], st->i18n->is_rtl());
        SetWindowTextW(st->edit_preview, lf_to_crlf_wide(prompt).c_str());
    } else {
        st->selected_idx = -1;
        SetWindowTextW(st->edit_preview,
                       st->all_items.empty() ? st->i18n->trw("chk_empty_list").c_str()
                                             : st->i18n->trw("chk_no_matches").c_str());
    }
    if (st->edit_preview) {
        InvalidateRect(GetParent(st->edit_preview), nullptr, FALSE);
    }
}

void reload_checkpoints_ui(CheckpointsDlgState* st) {
    CheckpointStore store(st->storage_root / "checkpoints.json");
    store.load();
    st->all_items = store.list();
    apply_checkpoint_filter_ui(st);
}

LRESULT CALLBACK checkpoints_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<CheckpointsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<CheckpointsDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max(1, static_cast<int>(rc.right - rc.left));
            bool rtl = st->i18n->is_rtl();

            st->font = create_ui_font(9, false, st->i18n ? st->i18n->is_rtl() : false);
            st->input_brush = CreateSolidBrush(theme::CrSurfaceInput());
            HINSTANCE hi = GetModuleHandleW(nullptr);

            DWORD align = rtl ? ES_RIGHT : ES_LEFT;
            DWORD ex_rtl = rtl ? WS_EX_RTLREADING : 0;
            st->edit_search = CreateWindowExW(
                ex_rtl, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | align,
                34, 101, w - 68, 22,
                hwnd, reinterpret_cast<HMENU>(3103), hi, nullptr);
            SendMessageW(st->edit_search, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->edit_preview = CreateWindowExW(
                ex_rtl, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | align,
                34, 314, w - 68, 200,
                hwnd, reinterpret_cast<HMENU>(3102), hi, nullptr);
            SendMessageW(st->edit_preview, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            theme::apply_dark_control_theme(st->edit_preview);

            reload_checkpoints_ui(st);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, theme::CrTextPrimary());
            SetBkColor(hdc, theme::CrSurfaceInput());
            return reinterpret_cast<LRESULT>(st->input_brush);
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            int max_scr = std::max(0, static_cast<int>(st->items.size()) * 46 - 128);
            st->list_scroll = std::clamp(st->list_scroll - (delta / 120) * 32, 0, max_scr);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_COMMAND: {
            if (LOWORD(wp) == 3103 && HIWORD(wp) == EN_CHANGE) {
                apply_checkpoint_filter_ui(st);
            }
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
            const float pad = 26.0f;

            Gdiplus::Bitmap bmp(w, h, PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&bmp);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
            theme::draw_liquid_ambient_bg(g, fw, fh);

            Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
            Gdiplus::Font f_lbl(&ff, 8.8f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_sm(&ff, 8.1f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::SolidBrush br_pri(theme::TextPrimary());
            Gdiplus::SolidBrush br_acc(theme::AccentPrimary());
            Gdiplus::SolidBrush br_sec(theme::TextSecondary());
            Gdiplus::SolidBrush br_err(theme::DangerText());

            Gdiplus::StringFormat sf;
            sf.SetAlignment(Gdiplus::StringAlignmentNear);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            // Top friendly info banner explaining what Tasks/Checkpoints do
            {
                Gdiplus::RectF banner(pad, 14.0f, fw - pad * 2.0f, 44.0f);
                Gdiplus::Color acc = theme::AccentPrimary();
                Gdiplus::GraphicsPath bp;
                theme::add_rounded_rect(bp, banner, 12.0f);
                Gdiplus::SolidBrush bfill(Gdiplus::Color(theme::is_light() ? 22 : 34, acc.GetR(), acc.GetG(), acc.GetB()));
                g.FillPath(&bfill, &bp);
                Gdiplus::Pen bpen(Gdiplus::Color(theme::is_light() ? 80 : 115, acc.GetR(), acc.GetG(), acc.GetB()), 1.0f);
                g.DrawPath(&bpen, &bp);
                std::wstring info = rtl
                    ? L"آرشیو چک‌پوینت‌ها و انتقال‌های هوشمند — روی هر تسک کلیک کنید تا پرامپت ادامه کارش آماده کپی (Ctrl+V) شود."
                    : L"Smart Handoff & Checkpoint Archive — select any saved task below to inspect or re-copy its Resume Prompt (Ctrl+V).";
                g.DrawString(info.c_str(), -1, &f_sm,
                             Gdiplus::RectF(banner.X + 14.0f, banner.Y, banner.Width - 28.0f, banner.Height),
                             &sf, &br_pri);
            }

            g.DrawString(st->i18n->trw("chk_search_placeholder").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad, 68.0f, fw - pad * 2.0f, 22.0f), &sf, &br_pri);
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 95.0f, fw - pad * 2.0f, 34.0f), 11.0f);

            st->r_list_area = Gdiplus::RectF(pad, 136.0f, fw - pad * 2.0f, 138.0f);
            theme::draw_glass_well(g, st->r_list_area, 14.0f);
            {
                Gdiplus::GraphicsState lgs = g.Save();
                g.SetClip(Gdiplus::RectF(st->r_list_area.X + 4.0f, st->r_list_area.Y + 4.0f,
                                         st->r_list_area.Width - 8.0f, st->r_list_area.Height - 8.0f));
                Gdiplus::Font f_it_t(&ff, 8.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
                Gdiplus::Font f_it_m(&ff, 7.6f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
                Gdiplus::StringFormat sf_tr;
                sf_tr.SetAlignment(Gdiplus::StringAlignmentNear);
                sf_tr.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sf_tr.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
                sf_tr.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                                     (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));

                if (st->items.empty()) {
                    Gdiplus::StringFormat sfc;
                    sfc.SetAlignment(Gdiplus::StringAlignmentCenter);
                    sfc.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                    std::wstring empty_w = st->all_items.empty() ? st->i18n->trw("chk_empty_list")
                                                                 : st->i18n->trw("chk_no_matches");
                    g.DrawString(empty_w.c_str(), -1, &f_sm, st->r_list_area, &sfc, &br_sec);
                } else {
                    const float row_h = 40.0f;
                    const float row_gap = 6.0f;
                    Gdiplus::Color acc = theme::AccentPrimary();
                    for (size_t i = 0; i < st->items.size(); ++i) {
                        float ry = st->r_list_area.Y + 8.0f + static_cast<float>(i) * (row_h + row_gap)
                                   - static_cast<float>(st->list_scroll);
                        if (ry + row_h < st->r_list_area.Y || ry > st->r_list_area.GetBottom()) continue;
                        Gdiplus::RectF rr(st->r_list_area.X + 8.0f, ry, st->r_list_area.Width - 16.0f, row_h);
                        bool sel = (static_cast<int>(i) == st->selected_idx);
                        bool hov = (static_cast<int>(i) == st->hovered_item);

                        Gdiplus::GraphicsPath rp;
                        theme::add_rounded_rect(rp, rr, 10.0f);
                        Gdiplus::Color rfill = sel
                            ? Gdiplus::Color(theme::is_light() ? 32 : 44, acc.GetR(), acc.GetG(), acc.GetB())
                            : (hov ? theme::RowHighlightFill(false)
                                   : (theme::is_light() ? Gdiplus::Color(255, 255, 255, 255)
                                                        : Gdiplus::Color(255, 22, 27, 38)));
                        Gdiplus::Color rrim = sel ? acc : theme::HairlineColor();
                        Gdiplus::SolidBrush rbr(rfill);
                        g.FillPath(&rbr, &rp);
                        Gdiplus::Pen rpn(rrim, sel ? 1.3f : 0.9f);
                        g.DrawPath(&rpn, &rp);

                        if (sel) {
                            Gdiplus::RectF dr = rtl
                                ? Gdiplus::RectF(rr.GetRight() - 16.0f, rr.Y + 16.0f, 7.0f, 7.0f)
                                : Gdiplus::RectF(rr.X + 10.0f, rr.Y + 16.0f, 7.0f, 7.0f);
                            g.FillEllipse(&br_acc, dr);
                        }

                        const auto& it = st->items[i];
                        std::wstring title_w = utf8_to_wide(it.task_description.empty() ? it.account_label : it.task_description);
                        std::wstring meta_w = utf8_to_wide(it.account_label + "  ·  " + it.created_at);
                        float text_x = rtl ? (rr.X + 12.0f) : (rr.X + (sel ? 24.0f : 12.0f));
                        float text_w = rr.Width - (sel ? 36.0f : 24.0f);
                        g.DrawString(title_w.c_str(), -1, &f_it_t,
                                     Gdiplus::RectF(text_x, rr.Y + 3.0f, text_w, 19.0f), &sf_tr, &br_pri);
                        g.DrawString(meta_w.c_str(), -1, &f_it_m,
                                     Gdiplus::RectF(text_x, rr.Y + 21.0f, text_w, 16.0f), &sf_tr, &br_sec);
                    }
                }
                g.Restore(lgs);
            }

            g.DrawString(st->i18n->trw("chk_prompt_label").c_str(), -1, &f_lbl,
                         Gdiplus::RectF(pad, 282.0f, fw - pad * 2.0f, 22.0f), &sf, &br_pri);
            theme::draw_glass_well(g, Gdiplus::RectF(pad, 306.0f, fw - pad * 2.0f, 214.0f), 14.0f);

            Gdiplus::StringFormat sf_wrap;
            sf_wrap.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_wrap.SetLineAlignment(Gdiplus::StringAlignmentNear);
            if (rtl) sf_wrap.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            std::wstring fb = st->feedback_line.empty() ? st->i18n->trw("chk_honest_note") : st->feedback_line;
            g.DrawString(fb.c_str(), -1, &f_sm,
                         Gdiplus::RectF(pad, 526.0f, fw - pad * 2.0f, 40.0f),
                         &sf_wrap, st->feedback_line.empty() ? &br_sec : (st->feedback_is_err ? &br_err : &br_acc));

            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, 0.0f, fh - 60.0f, fw, fh - 60.0f);
            }

            st->r_copy   = theme::mirror_rect(Gdiplus::RectF(pad, fh - 48.0f, 148.0f, 36.0f), fw, rtl);
            st->r_new    = theme::mirror_rect(Gdiplus::RectF(pad + 154.0f, fh - 48.0f, 114.0f, 36.0f), fw, rtl);
            st->r_export = theme::mirror_rect(Gdiplus::RectF(pad + 274.0f, fh - 48.0f, 76.0f, 36.0f), fw, rtl);
            st->r_import = theme::mirror_rect(Gdiplus::RectF(pad + 356.0f, fh - 48.0f, 76.0f, 36.0f), fw, rtl);
            st->r_del    = theme::mirror_rect(Gdiplus::RectF(pad + 438.0f, fh - 48.0f, 74.0f, 36.0f), fw, rtl);
            st->r_close  = theme::mirror_rect(Gdiplus::RectF(fw - pad - 88.0f, fh - 48.0f, 88.0f, 36.0f), fw, rtl);

            theme::draw_glass_pill_button(g, st->r_copy, st->i18n->trw("chk_copy_btn"),
                                          true, false, st->hovered == 1, false, 8.3f, true, rtl);
            theme::draw_glass_pill_button(g, st->r_new, st->i18n->trw("chk_new_btn"),
                                          false, false, st->hovered == 2, false, 8.3f, false, rtl);
            theme::draw_glass_pill_button(g, st->r_export, st->i18n->trw("chk_export_btn"),
                                          false, false, st->hovered == 5, false, 8.3f, false, rtl);
            theme::draw_glass_pill_button(g, st->r_import, st->i18n->trw("chk_import_btn"),
                                          false, false, st->hovered == 6, false, 8.3f, false, rtl);
            theme::draw_glass_pill_button(g, st->r_del, st->i18n->trw("delete"),
                                          false, true, st->hovered == 3, false, 8.3f, false, rtl);
            theme::draw_glass_pill_button(g, st->r_close, st->i18n->trw("dlg_close"),
                                          false, false, st->hovered == 4, false, 8.5f, false, rtl);

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int h = 0;
            if (hit_rect(st->r_copy, mx, my)) h = 1;
            else if (hit_rect(st->r_new, mx, my)) h = 2;
            else if (hit_rect(st->r_del, mx, my)) h = 3;
            else if (hit_rect(st->r_close, mx, my)) h = 4;
            else if (hit_rect(st->r_export, mx, my)) h = 5;
            else if (hit_rect(st->r_import, mx, my)) h = 6;
            int hi_item = -1;
            if (hit_rect(st->r_list_area, mx, my) && !st->items.empty()) {
                int idx = static_cast<int>((my - st->r_list_area.Y - 8.0f + static_cast<float>(st->list_scroll)) / 46.0f);
                if (idx >= 0 && idx < static_cast<int>(st->items.size())) hi_item = idx;
            }
            if (h != st->hovered || hi_item != st->hovered_item) {
                st->hovered = h;
                st->hovered_item = hi_item;
                SetCursor(LoadCursorW(nullptr, (h || hi_item >= 0) ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            if (hit_rect(st->r_list_area, mx, my) && !st->items.empty()) {
                int idx = static_cast<int>((my - st->r_list_area.Y - 8.0f + static_cast<float>(st->list_scroll)) / 46.0f);
                if (idx >= 0 && idx < static_cast<int>(st->items.size())) {
                    st->selected_idx = idx;
                    std::string prompt = generate_recovery_prompt(
                        st->items[static_cast<size_t>(idx)], st->i18n->is_rtl());
                    SetWindowTextW(st->edit_preview, lf_to_crlf_wide(prompt).c_str());
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            if (hit_rect(st->r_copy, mx, my)) {
                if (st->selected_idx >= 0 && st->selected_idx < static_cast<int>(st->items.size())) {
                    std::string prompt = generate_recovery_prompt(
                        st->items[static_cast<size_t>(st->selected_idx)], st->i18n->is_rtl());
                    if (copy_wide_to_clipboard(hwnd, lf_to_crlf_wide(prompt))) {
                        st->feedback_line = st->i18n->trw("chk_copied_ok");
                        st->feedback_is_err = false;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("chk_copied_ok");
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            } else if (hit_rect(st->r_new, mx, my)) {
                std::string msg_out;
                if (show_create_checkpoint_dialog(hwnd, *st->i18n, st->storage_root,
                                                  st->account_id, st->account_label,
                                                  false, msg_out)) {
                    reload_checkpoints_ui(st);
                    st->feedback_line = st->i18n->trw("chk_saved_ok");
                    st->feedback_is_err = false;
                    if (st->status_msg) *st->status_msg = msg_out;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (hit_rect(st->r_export, mx, my)) {
                std::wstring init_dir = get_win_documents_dir();
                wchar_t file_buf[MAX_PATH] = L"antigravity_checkpoints.json";
                OPENFILENAMEW ofn{};
                ofn.lpstrInitialDir = init_dir.empty() ? nullptr : init_dir.c_str();
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"JSON Files (*.json)\0*.json\0";
                ofn.lpstrDefExt = L"json";
                ofn.lpstrFile = file_buf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
                if (GetSaveFileNameW(&ofn)) {
                    CheckpointStore store(st->storage_root / "checkpoints.json");
                    std::string err;
                    if (store.load() && store.export_to_file(std::filesystem::path(file_buf), err)) {
                        st->feedback_line = st->i18n->trw("chk_export_ok");
                        st->feedback_is_err = false;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("chk_export_ok");
                    } else {
                        st->feedback_line = st->i18n->trw("chk_export_failed");
                        st->feedback_is_err = true;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("chk_export_failed");
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (hit_rect(st->r_import, mx, my)) {
                std::wstring init_dir = get_win_documents_dir();
                wchar_t file_buf[MAX_PATH] = L"";
                OPENFILENAMEW ofn{};
                ofn.lpstrInitialDir = init_dir.empty() ? nullptr : init_dir.c_str();
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"JSON Files (*.json)\0*.json\0";
                ofn.lpstrFile = file_buf;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&ofn)) {
                    CheckpointStore store(st->storage_root / "checkpoints.json");
                    size_t imported = 0;
                    std::string err;
                    if (store.load() && store.import_from_file(std::filesystem::path(file_buf), imported, err)) {
                        reload_checkpoints_ui(st);
                        if (imported == 0) {
                            st->feedback_line = st->i18n->trw("chk_import_none");
                            st->feedback_is_err = false;
                            if (st->status_msg) *st->status_msg = st->i18n->tr("chk_import_none");
                        } else {
                            std::string m = st->i18n->tr("chk_import_ok");
                            size_t pos = m.find("%s");
                            if (pos != std::string::npos) m.replace(pos, 2, std::to_string(imported));
                            st->feedback_line = utf8_to_wide(m);
                            st->feedback_is_err = false;
                            if (st->status_msg) *st->status_msg = m;
                        }
                    } else {
                        st->feedback_line = st->i18n->trw("chk_import_failed");
                        st->feedback_is_err = true;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("chk_import_failed");
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            } else if (hit_rect(st->r_del, mx, my)) {
                if (st->selected_idx >= 0 && st->selected_idx < static_cast<int>(st->items.size())) {
                    CheckpointStore store(st->storage_root / "checkpoints.json");
                    if (!store.load() || !store.delete_checkpoint(st->items[static_cast<size_t>(st->selected_idx)].id)) {
                        st->feedback_line = st->i18n->trw("chk_delete_failed");
                        st->feedback_is_err = true;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("chk_delete_failed");
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        reload_checkpoints_ui(st);
                        st->feedback_line = st->i18n->trw("chk_deleted_ok");
                        st->feedback_is_err = false;
                        if (st->status_msg) *st->status_msg = st->i18n->tr("chk_deleted_ok");
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            } else if (hit_rect(st->r_close, mx, my)) {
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
        case WM_DESTROY:
            if (st && st->font) DeleteObject(st->font);
            if (st && st->input_brush) DeleteObject(st->input_brush);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

bool show_create_checkpoint_dialog(HWND parent,
                                   const I18n& i18n,
                                   const std::filesystem::path& storage_root,
                                   const std::string& active_account_id,
                                   const std::string& active_account_label,
                                   bool pre_switch_mode,
                                   std::string& out_status_msg) {
    static bool registered = false;
    const wchar_t* cls = L"AQS010CreateCheckpointDlg";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = create_chk_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    CreateChkState st;
    st.i18n = &i18n;
    st.storage_root = storage_root;
    st.account_id = active_account_id;
    st.account_label = active_account_label;
    st.pre_switch_mode = pre_switch_mode;
    st.status_msg = &out_status_msg;

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 620, h = 582;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, i18n.trw("dlg_new_chk_title").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return false;

    run_modal_loop(parent, dlg, st.done);
    return st.saved;
}

void show_checkpoints_dialog(HWND parent,
                             const I18n& i18n,
                             const std::filesystem::path& storage_root,
                             const std::string& active_account_id,
                             const std::string& active_account_label,
                             std::string& out_status_msg) {
    static bool registered = false;
    const wchar_t* cls = L"AQS010CheckpointsDlg";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = checkpoints_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    CheckpointsDlgState st;
    st.i18n = &i18n;
    st.storage_root = storage_root;
    st.account_id = active_account_id;
    st.account_label = active_account_label;
    st.status_msg = &out_status_msg;

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 724, h = 674;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, i18n.trw("dlg_checkpoints_title").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return;

    run_modal_loop(parent, dlg, st.done);
}


} // namespace aqs
