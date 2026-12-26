#include "dialogs.hpp"
#include "theme.hpp"
#include "../core/task_checkpoint.hpp"

#include <windowsx.h>
#include <algorithm>
#include <fstream>
#include <atomic>
#include <memory>
#include <string>

namespace aqs {

namespace {

inline bool hit_rect(const Gdiplus::RectF& r, float x, float y) {
    return x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height;
}

inline void run_modal_loop(HWND parent, HWND dlg, bool& done_flag) {
    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);
    MSG msg{};
    while (!done_flag) {
        BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
        if (gm == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (gm < 0) break;
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(parent, TRUE);
    SetActiveWindow(parent);
    RedrawWindow(parent, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

inline std::string read_edit_utf8(HWND h) {
    if (!h) return {};
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring ws(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(h, ws.data(), len + 1);
    ws.resize(static_cast<size_t>(len));
    return wide_to_utf8(ws);
}

void draw_file_pill(Gdiplus::Graphics& g, const Gdiplus::RectF& r,
                    const std::wstring& txt, Gdiplus::Font& font) {
    Gdiplus::GraphicsPath p;
    theme::add_rounded_rect(p, r, 6.0f);
    Gdiplus::Color acc = theme::AccentPrimary();
    Gdiplus::SolidBrush br(Gdiplus::Color(theme::is_light() ? 24 : 36, acc.GetR(), acc.GetG(), acc.GetB()));
    g.FillPath(&br, &p);
    Gdiplus::Pen pn(Gdiplus::Color(theme::is_light() ? 90 : 120, acc.GetR(), acc.GetG(), acc.GetB()), 0.9f);
    g.DrawPath(&pn, &p);
    Gdiplus::SolidBrush tbr(theme::TextPrimary());
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(txt.c_str(), -1, &font, r, &sf, &tbr);
}

} // namespace

// ============================================================================
// Transparent 1-Click Smart Handoff Pre-Switch Dialog (v1.9.0)
// Shows exact detected workspace, branch, modified files & clear Ctrl+V steps
// ============================================================================
namespace {


struct GitInitResult {
    bool ok = false;
    std::string error_code;   // "git_not_found", "sensitive_files_detected", "git_failed"
    std::string detail;
};

static std::wstring resolve_git_exe_safe() {
    wchar_t path_env[32768]{};
    DWORD n = GetEnvironmentVariableW(L"PATH", path_env, 32768);
    if (n > 0 && n < 32768) {
        std::wstring pe(path_env, n);
        size_t pos = 0;
        while (pos <= pe.size()) {
            size_t sep = pe.find(L';', pos);
            std::wstring dir = (sep == std::wstring::npos) ? pe.substr(pos) : pe.substr(pos, sep - pos);
            if (!dir.empty() && dir != L".") {
                if (dir.front() == L'"' && dir.back() == L'"' && dir.size() >= 2)
                    dir = dir.substr(1, dir.size() - 2);
                if (!dir.empty()) {
                    std::wstring cand = dir + (dir.back() == L'\\' ? L"" : L"\\") + L"git.exe";
                    DWORD attr = GetFileAttributesW(cand.c_str());
                    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                        return cand;
                    }
                }
            }
            if (sep == std::wstring::npos) break;
            pos = sep + 1;
        }
    }
    return {};
}

static bool run_hidden_git(const std::wstring& git_exe, const std::wstring& args,
                           const std::wstring& cwd, DWORD timeout_ms = 10000,
                           std::string* out_stdout = nullptr) {
    if (git_exe.empty()) return false;
    std::wstring cmd = L"\"" + git_exe + L"\" -c core.hooksPath=NUL -c core.fsmonitor=false --no-optional-locks " + args;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE h_rd = nullptr, h_wr = nullptr;
    if (out_stdout) {
        if (!CreatePipe(&h_rd, &h_wr, &sa, 0)) return false;
        SetHandleInformation(h_rd, HANDLE_FLAG_INHERIT, 0);
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | (out_stdout ? STARTF_USESTDHANDLES : 0);
    si.wShowWindow = SW_HIDE;
    if (out_stdout) {
        si.hStdOutput = h_wr;
        si.hStdError = h_wr;
    }

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(git_exe.c_str(), cmd.data(), nullptr, nullptr, out_stdout ? TRUE : FALSE,
                        CREATE_NO_WINDOW, nullptr, cwd.c_str(), &si, &pi)) {
        if (h_rd) CloseHandle(h_rd);
        if (h_wr) CloseHandle(h_wr);
        return false;
    }
    if (h_wr) CloseHandle(h_wr);

    DWORD start_tick = GetTickCount();
    bool timed_out = false;
    if (out_stdout) {
        out_stdout->clear();
        char buf[1024];
        for (;;) {
            DWORD avail = 0;
            if (PeekNamedPipe(h_rd, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD got = 0;
                if (ReadFile(h_rd, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) && got > 0) {
                    if (out_stdout->size() < 262144) out_stdout->append(buf, got);
                }
            } else {
                DWORD w = WaitForSingleObject(pi.hProcess, 25);
                if (w == WAIT_OBJECT_0) {
                    while (PeekNamedPipe(h_rd, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                        DWORD got = 0;
                        if (!ReadFile(h_rd, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) || got == 0) break;
                        if (out_stdout->size() < 262144) out_stdout->append(buf, got);
                    }
                    break;
                }
            }
            if (GetTickCount() - start_tick >= timeout_ms) {
                timed_out = true;
                TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 1000);
                break;
            }
        }
        CloseHandle(h_rd);
    } else {
        DWORD wait = WaitForSingleObject(pi.hProcess, timeout_ms);
        if (wait != WAIT_OBJECT_0) {
            timed_out = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
        }
    }

    DWORD exit_code = 1;
    if (!timed_out) GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (!timed_out && exit_code == 0);
}

// Ensures heavy build folders AND common secret/credential files are ignored before local Git baseline.
static bool ensure_smart_gitignore(const std::string& project_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path gi_path = fs::path(utf8_to_wide(project_path)) / L".gitignore";
    std::string existing;
    if (fs::exists(gi_path, ec)) {
        std::ifstream in(gi_path, std::ios::binary);
        existing.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    const char* defaults[] = {
        "node_modules/", "dist/", "build/", "out/", ".next/",
        ".venv/", "venv/", "__pycache__/", "*.log", ".DS_Store", "Thumbs.db",
        ".env", ".env.*", "*.pem", "*.key", "*.p12", "*.pfx",
        "credentials.json", "*secret*", "id_rsa", "id_ed25519"
    };
    std::string to_add;
    for (const char* pat : defaults) {
        if (existing.find(pat) == std::string::npos) {
            to_add += pat;
            to_add += "\n";
        }
    }
    if (!to_add.empty()) {
        std::ofstream out(gi_path, std::ios::binary | std::ios::app);
        if (!out) return false;
        if (!existing.empty() && existing.back() != '\n') out << "\n";
        if (existing.empty()) out << "# Auto-generated by Antigravity Quick Switcher\n";
        out << to_add;
    }
    return true;
}

// 1-Click Local Git Activation & Baseline: verifies Git first (never mutates .gitignore if Git missing),
// adds build+secret ignores, stages, scans staged files for secrets, and commits locally with real exit checks.
static GitInitResult run_silent_git_init(const std::string& project_path) {
    GitInitResult res;
    if (project_path.empty()) {
        res.error_code = "git_failed";
        return res;
    }
    std::wstring git_exe = resolve_git_exe_safe();
    std::wstring cwd = utf8_to_wide(project_path);
    if (git_exe.empty() || !run_hidden_git(git_exe, L"--version", cwd, 5000)) {
        res.error_code = "git_not_found";
        return res;
    }
    if (!ensure_smart_gitignore(project_path)) {
        res.error_code = "git_failed";
        res.detail = "gitignore_write_failed";
        return res;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(fs::path(cwd) / L".git", ec)) {
        if (!run_hidden_git(git_exe, L"init -b main", cwd, 8000)) {
            if (!run_hidden_git(git_exe, L"init", cwd, 8000)) {
                res.error_code = "git_failed";
                return res;
            }
        }
    } else {
        run_hidden_git(git_exe, L"symbolic-ref HEAD refs/heads/main", cwd, 5000);
    }
    if (!run_hidden_git(git_exe, L"add -A", cwd, 15000)) {
        res.error_code = "git_failed";
        return res;
    }
    // Inspect staged files and abort commit if any sensitive/secret file slipped past .gitignore
    std::string staged_out;
    if (run_hidden_git(git_exe, L"diff --cached --name-only", cwd, 8000, &staged_out)) {
        size_t p = 0;
        while (p < staged_out.size()) {
            size_t nl = staged_out.find('\n', p);
            std::string line = (nl == std::string::npos) ? staged_out.substr(p) : staged_out.substr(p, nl - p);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (!line.empty() && is_sensitive_repo_filename(line)) {
                run_hidden_git(git_exe, L"reset", cwd, 8000);
                res.error_code = "sensitive_files_detected";
                res.detail = line;
                return res;
            }
            if (nl == std::string::npos) break;
            p = nl + 1;
        }
    }
    if (!run_hidden_git(
            git_exe,
            L"-c user.name=\"Antigravity User\" -c user.email=\"local@antigravity.local\" "
            L"commit -m \"Initial local baseline (Antigravity Quick Switcher)\"",
            cwd, 15000)) {
        res.error_code = "git_failed";
        return res;
    }
    res.ok = true;
    return res;
}

enum PreSwitchBtnId { PS_NONE = 0, PS_SAVE_SWITCH = 1, PS_DIRECT_SWITCH = 2, PS_CANCEL = 3, PS_INIT_GIT = 4 };
constexpr int kQuickNoteEditId = 4101;

struct PreSwitchDlgState {
    const I18n* i18n = nullptr;
    std::string from_label;
    std::string to_label;
    bool ide_running = false;
    LiveHandoffPreview preview;
    PreSwitchChoice choice = PreSwitchChoice::Cancel;
    std::string quick_note;
    bool done = false;

    HWND edit_note = nullptr;
    HFONT edit_font = nullptr;
    HBRUSH edit_brush = nullptr;

    Gdiplus::RectF r_save{};
    Gdiplus::RectF r_direct{};
    Gdiplus::RectF r_cancel{};
    Gdiplus::RectF r_init_git{};
    bool git_just_inited = false;
    bool git_init_busy = false;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    float anim_t = 0.0f;
    PreSwitchBtnId hovered = PS_NONE;
};

constexpr UINT kWmGitInitDone = WM_APP + 11;

LRESULT CALLBACK pre_switch_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<PreSwitchDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<PreSwitchDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);

            bool rtl = st->i18n->is_rtl();
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max(1, static_cast<int>(rc.right - rc.left));

            st->edit_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                                        theme::ui_font_family_name(rtl));
            st->edit_brush = CreateSolidBrush(theme::CrSurfaceInput());

            DWORD ex = rtl ? (WS_EX_RTLREADING | WS_EX_RIGHT) : 0;
            st->edit_note = CreateWindowExW(
                ex, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (rtl ? ES_RIGHT : ES_LEFT),
                36, 286, w - 72, 24,
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kQuickNoteEditId)),
                GetModuleHandleW(nullptr), nullptr);
            if (st->edit_note) {
                SendMessageW(st->edit_note, WM_SETFONT, reinterpret_cast<WPARAM>(st->edit_font), TRUE);
                theme::apply_dark_control_theme(st->edit_note);
                const wchar_t* cue = rtl
                    ? L"الان دقیقاً وسط چی بودی؟ (مثلاً: ادامه گزارش ورد — اختیاری)..."
                    : L"What were you in the middle of? (e.g. Finish Word report — optional)...";
                SendMessageW(st->edit_note, 0x1501 /* EM_SETCUEBANNER */, TRUE, reinterpret_cast<LPARAM>(cue));
            }
            SetTimer(hwnd, 4199, 30, nullptr);
            return 0;
        }
        case WM_TIMER:
            if (wp == 4199 && st) {
                st->anim_t += 0.012f;
                if (st->anim_t >= 1.0f) st->anim_t -= 1.0f;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_DESTROY:
            if (st && st->alive) st->alive->store(false);
            KillTimer(hwnd, 4199);
            if (st) {
                if (st->edit_font) { DeleteObject(st->edit_font); st->edit_font = nullptr; }
                if (st->edit_brush) { DeleteObject(st->edit_brush); st->edit_brush = nullptr; }
            }
            return 0;
        case WM_CTLCOLOREDIT: {
            HDC ehdc = reinterpret_cast<HDC>(wp);
            SetTextColor(ehdc, theme::CrTextPrimary());
            SetBkColor(ehdc, theme::CrSurfaceInput());
            return reinterpret_cast<LRESULT>(st && st->edit_brush ? st->edit_brush : GetStockObject(NULL_BRUSH));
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
            Gdiplus::Font f_hdr(&ff, 11.4f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_sub(&ff, 8.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_card_h(&ff, 8.8f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_item(&ff, 8.2f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::Font f_pill(&ff, 7.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_tip(&ff, 7.8f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);

            Gdiplus::SolidBrush br_pri(theme::TextPrimary());
            Gdiplus::SolidBrush br_sec(theme::TextSecondary());
            Gdiplus::SolidBrush br_ter(theme::TextTertiary());
            Gdiplus::SolidBrush br_acc(theme::AccentPrimary());
            Gdiplus::SolidBrush br_ok(theme::StatusRunning());

            Gdiplus::StringFormat sf_l;
            sf_l.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_l.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sf_l.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            sf_l.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                                (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));

            Gdiplus::StringFormat sf_wrap;
            sf_wrap.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_wrap.SetLineAlignment(Gdiplus::StringAlignmentNear);
            if (rtl) sf_wrap.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            // 1. Animated Transfer Route Header (Visual Flow: From Account -> glowing orb -> To Account)
            Gdiplus::RectF ico_r = theme::mirror_rect(Gdiplus::RectF(pad, 16.0f, 44.0f, 44.0f), fw, rtl);
            theme::draw_accent_glass_orb(g, ico_r, L"⇄", true, rtl);

            std::wstring to_w = utf8_to_wide(st->to_label);
            std::wstring from_w = utf8_to_wide(st->from_label);
            std::wstring title_w = rtl ? (L"انتقال هوشمند به «" + to_w + L"»")
                                       : (L"Smart Handoff to \"" + to_w + L"\"");
            Gdiplus::RectF title_r = theme::mirror_rect(
                Gdiplus::RectF(pad + 56.0f, 14.0f, fw - pad * 2.0f - 56.0f, 24.0f), fw, rtl);
            g.DrawString(title_w.c_str(), -1, &f_hdr, title_r, &sf_l, &br_pri);

            // Live animated mini-transfer pill strip beneath title
            {
                Gdiplus::Color em(255, 16, 185, 129);
                Gdiplus::RectF strip = theme::mirror_rect(
                    Gdiplus::RectF(pad + 56.0f, 42.0f, fw - pad * 2.0f - 56.0f, 22.0f), fw, rtl);
                std::wstring route_w = (!from_w.empty() && from_w != to_w)
                    ? (rtl ? (L"از " + from_w + L"  ←  " + to_w) : (from_w + L"  →  " + to_w))
                    : (rtl ? L"آماده انتقال امن و خودکار نشست" : L"Ready for safe automated handoff");
                g.DrawString(route_w.c_str(), -1, &f_sub, strip, &sf_l, &br_acc);

                // Subtle glowing moving energy spark traveling across the header underline
                float lx1 = pad + 56.0f;
                float lx2 = fw - pad;
                if (rtl) { lx1 = pad; lx2 = fw - pad - 56.0f; }
                Gdiplus::Pen base_ln(theme::HairlineColor(), 1.0f);
                g.DrawLine(&base_ln, lx1, 67.0f, lx2, 67.0f);
                float sx = rtl ? (lx2 - st->anim_t * (lx2 - lx1)) : (lx1 + st->anim_t * (lx2 - lx1));
                Gdiplus::SolidBrush sp_halo(Gdiplus::Color(90, em.GetR(), em.GetG(), em.GetB()));
                g.FillEllipse(&sp_halo, sx - 7.0f, 67.0f - 3.5f, 14.0f, 7.0f);
                Gdiplus::SolidBrush sp_core(em);
                g.FillEllipse(&sp_core, sx - 2.5f, 67.0f - 2.5f, 5.0f, 5.0f);
            }

            // 2. Live Detected Workspace Context Card (so user SEES exactly where work stopped!)
            Gdiplus::RectF card(pad, 76.0f, fw - pad * 2.0f, 178.0f);
            theme::draw_glass_panel(g, card, 14.0f, false, false);

            // Row 1: Detected active project + green live dot
            Gdiplus::RectF dot_r = theme::mirror_rect(Gdiplus::RectF(card.X + 16.0f, card.Y + 18.0f, 9.0f, 9.0f), fw, rtl);
            g.FillEllipse(&br_ok, dot_r);
            std::wstring proj_line;
            if (!st->preview.project_name.empty()) {
                proj_line = rtl
                    ? (L"پروژه فعال شناسایی‌شده: " + utf8_to_wide(st->preview.project_name))
                    : (L"Active Workspace: " + utf8_to_wide(st->preview.project_name));
                bool is_unborn = (st->preview.branch == "(unborn/unknown)" || st->preview.branch == "unborn");
                if (st->git_just_inited) {
                    proj_line += rtl ? L"   ·   شاخه main (آماده ✓)" : L"   ·   branch main (ready ✓)";
                } else if (!st->preview.branch.empty() && !is_unborn) {
                    proj_line += rtl
                        ? (L"   ·   شاخه " + utf8_to_wide(st->preview.branch))
                        : (L"   ·   branch " + utf8_to_wide(st->preview.branch));
                } else if (is_unborn) {
                    proj_line += rtl ? L"   ·   نیاز به ثبت نقطه شروع Git" : L"   ·   Git baseline needed";
                }
            } else {
                proj_line = rtl ? L"پروژه فعلی روی دیسک دست‌نخورده باقی می‌ماند"
                                : L"Your current project files stay untouched on disk";
            }
            Gdiplus::RectF pr_r = theme::mirror_rect(
                Gdiplus::RectF(card.X + 32.0f, card.Y + 12.0f, card.Width - 48.0f, 22.0f), fw, rtl);
            g.DrawString(proj_line.c_str(), -1, &f_card_h, pr_r, &sf_l, &br_pri);

            // Row 2: Project path + Prominent Glowing Auto-Git Pill / 1-Click Activation
            st->r_init_git = Gdiplus::RectF(0, 0, 0, 0);
            if (!st->preview.project_path.empty()) {
                bool is_unborn_repo = (st->preview.branch == "(unborn/unknown)" || st->preview.branch == "unborn");
                bool show_git_btn = ((!st->preview.is_git_repo || is_unborn_repo) && !st->git_just_inited);
                float pill_w = show_git_btn ? 196.0f : 172.0f;
                Gdiplus::RectF path_r = theme::mirror_rect(
                    Gdiplus::RectF(card.X + 32.0f, card.Y + 35.0f, card.Width - 54.0f - pill_w, 18.0f), fw, rtl);
                g.DrawString(utf8_to_wide(st->preview.project_path).c_str(), -1, &f_tip, path_r, &sf_l, &br_ter);
                Gdiplus::RectF gpill = theme::mirror_rect(
                    Gdiplus::RectF(card.GetRight() - 14.0f - pill_w, card.Y + 30.0f, pill_w, 24.0f), fw, rtl);
                if (show_git_btn) {
                    st->r_init_git = gpill;
                    std::wstring btn_lbl = st->git_init_busy
                        ? (rtl ? L"⏳ در حال ثبت Git..." : L"⏳ Setting up Git...")
                        : (is_unborn_repo
                            ? (rtl ? L"⚡ تکمیل Git و ثبت نقطه شروع" : L"⚡ Finalize Git + .gitignore")
                            : (rtl ? L"⚡ فعال‌سازی خودکار Git (۱ کلیک)" : L"⚡ Auto-Init Git + .gitignore"));
                    theme::draw_glass_pill_button(
                        g, st->r_init_git, btn_lbl,
                        !st->git_init_busy, false, !st->git_init_busy && st->hovered == PS_INIT_GIT, false, 7.5f, true, rtl);
                } else {
                    Gdiplus::Color em(255, 16, 185, 129);
                    Gdiplus::GraphicsPath gp;
                    theme::add_rounded_rect(gp, gpill, 12.0f);
                    Gdiplus::SolidBrush gfill(Gdiplus::Color(theme::is_light() ? 30 : 44, em.GetR(), em.GetG(), em.GetB()));
                    g.FillPath(&gfill, &gp);
                    Gdiplus::Pen gpen(em, 1.0f);
                    g.DrawPath(&gpen, &gp);
                    Gdiplus::SolidBrush gtxt(em);
                    Gdiplus::StringFormat sfc;
                    sfc.SetAlignment(Gdiplus::StringAlignmentCenter);
                    sfc.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                    if (rtl) sfc.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);
                    std::wstring glbl = rtl ? L"✓ Git محلی هوشمند فعال" : L"✓ Smart Local Git Active";
                    g.DrawString(glbl.c_str(), -1, &f_pill, gpill, &sfc, &gtxt);
                }
            }

            // Row 3: Exact modified / recently edited files pills (so user KNOWS what transfers!)
            std::wstring files_hdr;
            if (!st->preview.modified_files.empty()) {
                std::wstring cnt = localize_display_digits(std::to_wstring(st->preview.modified_files.size()), rtl);
                files_hdr = rtl
                    ? (st->preview.is_git_repo
                           ? (L"فایل‌های تغییرکرده‌ای که به اکانت جدید معرفی می‌شوند (" + cnt + L" فایل):")
                           : (L"آخرین فایل‌های ویرایش‌شده که به اکانت جدید معرفی می‌شوند (" + cnt + L" فایل):"))
                    : (st->preview.is_git_repo
                           ? (L"Modified files handed off to the new account (" + cnt + L" files):")
                           : (L"Recently edited files handed off to the new account (" + cnt + L" files):"));
            } else {
                files_hdr = rtl
                    ? L"تغییر جدیدی در فایل‌ها ثبت نشده؛ پرامپت ادامه کار بر اساس یادداشت زیر ساخته می‌شود:"
                    : L"No uncommitted file edits detected; Resume Prompt will use your note below:";
            }
            Gdiplus::RectF fh_r = theme::mirror_rect(
                Gdiplus::RectF(card.X + 16.0f, card.Y + 58.0f, card.Width - 32.0f, 20.0f), fw, rtl);
            g.DrawString(files_hdr.c_str(), -1, &f_item, fh_r, &sf_l, &br_sec);

            // Render up to 3 filename pills cleanly across the row
            if (!st->preview.modified_files.empty()) {
                size_t show_n = std::min<size_t>(st->preview.modified_files.size(), 3);
                float avail_w = card.Width - 32.0f;
                float gap = 8.0f;
                float pill_w = (avail_w - gap * static_cast<float>(show_n - 1)) / static_cast<float>(show_n);
                for (size_t i = 0; i < show_n; ++i) {
                    std::string fn = st->preview.modified_files[i];
                    if (fn.size() > 3 && (fn[2] == ' ' && (fn[0] == '?' || fn[0] == 'M' || fn[0] == 'A' || fn[0] == 'D' || fn[0] == 'R' || fn[0] == ' '))) {
                        fn = fn.substr(3);
                    }
                    while (!fn.empty() && fn.front() == ' ') fn.erase(fn.begin());
                    if (!fn.empty() && (fn.back() == '/' || fn.back() == '\\')) fn.pop_back();
                    size_t sl = fn.find_last_of("/\\");
                    if (sl != std::string::npos && sl + 1 < fn.size()) fn = fn.substr(sl + 1);
                    Gdiplus::RectF pr(card.X + 16.0f + static_cast<float>(i) * (pill_w + gap),
                                      card.Y + 84.0f, pill_w, 24.0f);
                    draw_file_pill(g, pr, utf8_to_wide(fn), f_pill);
                }
            }

            // Divider + Clear 2-step instruction of what happens next
            {
                Gdiplus::Pen dp(theme::HairlineColor(), 0.9f);
                g.DrawLine(&dp, card.X + 14.0f, card.Y + 118.0f, card.X + card.Width - 14.0f, card.Y + 118.0f);
            }
            std::wstring next_w = rtl
                ? L"بعد از سوییچ: پرامپت آماده در کلیپ‌بورد کپی می‌شود و به چت IDE تزریق نمی‌شود — فقط در چت جدید Ctrl+V بزنید."
                : L"After switching: Resume Prompt auto-copies to Clipboard and is never injected into IDE chat — simply press Ctrl+V in your new chat.";
            Gdiplus::RectF nr = theme::mirror_rect(
                Gdiplus::RectF(card.X + 16.0f, card.Y + 126.0f, card.Width - 32.0f, 44.0f), fw, rtl);
            g.DrawString(next_w.c_str(), -1, &f_tip, nr, &sf_wrap, &br_sec);

            // 3. Label + Glass Frame around inline optional task note
            Gdiplus::RectF lbl_r = theme::mirror_rect(
                Gdiplus::RectF(pad, 260.0f, fw - pad * 2.0f, 18.0f), fw, rtl);
            g.DrawString(rtl ? L"یادداشت کوتاه برای اکانت جدید (اختیاری):"
                             : L"Quick note for the new account (optional):",
                         -1, &f_item, lbl_r, &sf_l, &br_sec);

            Gdiplus::RectF inp_box(pad, 280.0f, fw - pad * 2.0f, 36.0f);
            {
                Gdiplus::GraphicsPath ip;
                theme::add_rounded_rect(ip, inp_box, 10.0f);
                Gdiplus::SolidBrush ibr(theme::SurfaceInputFill());
                g.FillPath(&ibr, &ip);
                Gdiplus::Pen ipen(theme::HairlineColor(), 1.1f);
                g.DrawPath(&ipen, &ip);
            }

            // 4. Three Modern Action Buttons
            float btn_y = fh - 56.0f;
            float btn_h = 38.0f;
            st->r_save   = theme::mirror_rect(Gdiplus::RectF(pad, btn_y, 206.0f, btn_h), fw, rtl);
            st->r_direct = theme::mirror_rect(Gdiplus::RectF(pad + 216.0f, btn_y, 142.0f, btn_h), fw, rtl);
            st->r_cancel = theme::mirror_rect(Gdiplus::RectF(fw - pad - 98.0f, btn_y, 98.0f, btn_h), fw, rtl);

            theme::draw_glass_pill_button(g, st->r_save,
                                          rtl ? L"انتقال هوشمند و سوییچ" : L"Smart Handoff & Switch",
                                          true, false, st->hovered == PS_SAVE_SWITCH, false, 8.8f, true, rtl);
            theme::draw_glass_pill_button(g, st->r_direct,
                                          rtl ? L"سوییچ مستقیم" : L"Switch Directly",
                                          false, false, st->hovered == PS_DIRECT_SWITCH, false, 8.7f, false, rtl);
            theme::draw_glass_pill_button(g, st->r_cancel,
                                          st->i18n->trw("dlg_cancel"),
                                          false, false, st->hovered == PS_CANCEL, false, 8.5f, false, rtl);

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            PreSwitchBtnId h = PS_NONE;
            if (hit_rect(st->r_save, mx, my)) h = PS_SAVE_SWITCH;
            else if (hit_rect(st->r_direct, mx, my)) h = PS_DIRECT_SWITCH;
            else if (hit_rect(st->r_cancel, mx, my)) h = PS_CANCEL;
            else if (st->r_init_git.Width > 0.0f && hit_rect(st->r_init_git, mx, my)) h = PS_INIT_GIT;
            if (h != st->hovered) {
                st->hovered = h;
                SetCursor(LoadCursorW(nullptr, h != PS_NONE ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            if (hit_rect(st->r_save, mx, my)) {
                st->quick_note = read_edit_utf8(st->edit_note);
                st->choice = PreSwitchChoice::CreateCheckpointThenSwitch;
                st->done = true;
                DestroyWindow(hwnd);
            } else if (hit_rect(st->r_direct, mx, my)) {
                st->choice = PreSwitchChoice::SwitchWithoutCheckpoint;
                st->done = true;
                DestroyWindow(hwnd);
            } else if (hit_rect(st->r_cancel, mx, my)) {
                st->choice = PreSwitchChoice::Cancel;
                st->done = true;
                DestroyWindow(hwnd);
            } else if (st->r_init_git.Width > 0.0f && hit_rect(st->r_init_git, mx, my) && !st->git_init_busy) {
                bool rtl = st->i18n->is_rtl();
                std::wstring confirm_msg = rtl
                    ? L"این کار روی پوشه پروژه موارد زیر را انجام می‌دهد:\n\n"
                      L"• ساخت یا به‌روزرسانی .gitignore (حذف فایل‌های build و فایل‌های حساس مانند .env و *.key)\n"
                      L"• اجرای git init -b main (فقط محلی، بدون ارسال به اینترنت)\n"
                      L"• ثبت یک کامیت اولیه محلی (پس از بررسی نبود فایل‌های کلید/رمز)\n\n"
                      L"ادامه می‌دهید؟"
                    : L"This will perform the following local-only actions in your project folder:\n\n"
                      L"• Create/update .gitignore (ignoring build folders and secrets like .env, *.key)\n"
                      L"• Run local git init -b main (no remote push)\n"
                      L"• Create an initial local baseline commit (aborts if secret files are staged)\n\n"
                      L"Continue?";
                std::wstring confirm_title = rtl ? L"تأیید فعال‌سازی Git محلی" : L"Confirm Local Git Setup";
                if (MessageBoxW(hwnd, confirm_msg.c_str(), confirm_title.c_str(), MB_YESNO | MB_ICONQUESTION) != IDYES) {
                    return 0;
                }
                st->git_init_busy = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                struct GitInitTask {
                    HWND hwnd;
                    std::string proj_path;
                    std::shared_ptr<std::atomic<bool>> alive;
                };
                auto* task = new GitInitTask{hwnd, st->preview.project_path, st->alive};
                HANDLE hThread = CreateThread(
                    nullptr, 0,
                    [](LPVOID param) -> DWORD {
                        std::unique_ptr<GitInitTask> t(reinterpret_cast<GitInitTask*>(param));
                        auto* res = new GitInitResult();
                        try {
                            *res = run_silent_git_init(t->proj_path);
                        } catch (...) {
                            res->ok = false;
                            res->error_code = "git_failed";
                        }
                        if (t->alive && t->alive->load()) {
                            if (!PostMessageW(t->hwnd, kWmGitInitDone, res->ok ? 1 : 0, reinterpret_cast<LPARAM>(res))) {
                                delete res;
                            }
                        } else {
                            delete res;
                        }
                        return 0;
                    },
                    task, 0, nullptr);
                if (hThread) {
                    CloseHandle(hThread);
                } else {
                    delete task;
                    st->git_init_busy = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                st->choice = PreSwitchChoice::Cancel;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (wp == VK_RETURN) {
                st->quick_note = read_edit_utf8(st->edit_note);
                st->choice = PreSwitchChoice::CreateCheckpointThenSwitch;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case kWmGitInitDone: {
            std::unique_ptr<GitInitResult> res(reinterpret_cast<GitInitResult*>(lp));
            st->git_init_busy = false;
            if (wp == 1) {
                st->preview.is_git_repo = true;
                st->preview.branch = "main";
                st->preview.modified_files.clear();
                st->git_just_inited = true;
            } else if (res) {
                bool rtl = st->i18n->is_rtl();
                std::wstring err_msg;
                if (res->error_code == "git_not_found") {
                    err_msg = rtl
                        ? L"ابزار Git روی سیستم پیدا نشد. هیچ تغییری در .gitignore یا پوشه پروژه انجام نشد."
                        : L"Git was not found in PATH. No changes were made to .gitignore or your project.";
                } else if (res->error_code == "sensitive_files_detected") {
                    std::wstring fn = utf8_to_wide(res->detail);
                    err_msg = rtl
                        ? (L"عملیات کامیت برای امنیت متوقف شد چون فایل حساس شناسایی شد: " + fn)
                        : (L"Baseline commit aborted for safety because a sensitive file was staged: " + fn);
                } else {
                    err_msg = rtl
                        ? L"فعال‌سازی Git محلی ناموفق بود. لطفاً وضعیت پوشه و نصب Git را بررسی کنید."
                        : L"Local Git initialization failed. Please check Git installation and folder permissions.";
                }
                MessageBoxW(hwnd, err_msg.c_str(),
                            rtl ? L"خطا در فعال‌سازی Git" : L"Local Git Setup Failed",
                            MB_OK | MB_ICONWARNING);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_CLOSE:
            st->choice = PreSwitchChoice::Cancel;
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

PreSwitchChoice show_pre_switch_choice_dialog(HWND parent,
                                              const I18n& i18n,
                                              const std::string& from_label,
                                              const std::string& to_label,
                                              bool ide_running,
                                              std::string* out_quick_note,
                                              const LiveHandoffPreview* preview) {
    static bool registered = false;
    const wchar_t* cls = L"AQS190PreSwitchDialogClass";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = pre_switch_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    PreSwitchDlgState st;
    st.i18n = &i18n;
    st.from_label = from_label;
    st.to_label = to_label;
    st.ide_running = ide_running;
    if (preview) st.preview = *preview;

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 552, h = 428;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    std::wstring cap = i18n.is_rtl() ? L"انتقال هوشمند و تغییر حساب" : L"Smart Handoff & Switch";
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, cap.c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return PreSwitchChoice::Cancel;

    run_modal_loop(parent, dlg, st.done);
    if (out_quick_note) *out_quick_note = st.quick_note;
    return st.choice;
}

} // namespace aqs
