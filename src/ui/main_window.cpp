#include "main_window.hpp"
#include "analytics_dialog.hpp"
#include "history_dialog.hpp"
#include "../core/switch_history.hpp"
#include "dialogs.hpp"
#include "../core/quota_analytics.hpp"
#include "../core/account_plan.hpp"
#include "../core/agy_cli_quota.hpp"
#include "../core/profile_search.hpp"
#include "theme.hpp"
#include "../core/task_checkpoint.hpp"
#include "../core/json_mini.hpp"
#include <fstream>

#include <windowsx.h>
#include <commctrl.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <memory>

namespace aqs {

namespace {
constexpr UINT_PTR kStatusTimerId = 101;
constexpr UINT_PTR kAnimTimerId = 102;
constexpr UINT_PTR kAutoSyncTimerId = 103;
constexpr UINT_PTR kCountdownTimerId = 104;
constexpr UINT WM_APP_BG_SYNC_DONE = WM_APP + 43;


static void copy_utf8_to_clipboard(HWND hwnd, const std::string& utf8) {
    if (utf8.empty()) return;
    std::wstring ws = utf8_to_wide(utf8);
    if (ws.empty()) return;
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    size_t bytes = (ws.size() + 1) * sizeof(wchar_t);
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hmem) {
        void* dst = GlobalLock(hmem);
        if (dst) {
            memcpy(dst, ws.c_str(), bytes);
            GlobalUnlock(hmem);
            SetClipboardData(CF_UNICODETEXT, hmem);
        } else {
            GlobalFree(hmem);
        }
    }
    CloseClipboard();
}

static std::string decode_file_uri_to_path(const std::string& uri) {
    std::string s = uri;
    const std::string prefix = "file:///";
    if (s.rfind(prefix, 0) == 0) s = s.substr(prefix.size());
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = {s[i + 1], s[i + 2], 0};
            char* endp = nullptr;
            long v = std::strtol(hex, &endp, 16);
            if (endp == hex + 2) {
                out.push_back(static_cast<char>(v));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i] == '/' ? '\\' : s[i]);
    }
    return out;
}

static std::string detect_recent_antigravity_workspace(const std::filesystem::path& antigravity_user_dir,
                                                       const std::filesystem::path& storage_root) {
    std::filesystem::path st_path = antigravity_user_dir / "globalStorage" / "storage.json";
    std::error_code ec;
    if (std::filesystem::exists(st_path, ec)) {
        std::ifstream ifs(st_path, std::ios::binary);
        if (ifs) {
            std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            auto find_uri = [&](const std::string& key) -> std::string {
                size_t pos = raw.find(key);
                if (pos == std::string::npos) return {};
                size_t q1 = raw.find("file:///", pos);
                if (q1 == std::string::npos || q1 - pos > 300) return {};
                size_t q2 = raw.find('"', q1);
                if (q2 == std::string::npos) return {};
                std::string p = decode_file_uri_to_path(raw.substr(q1, q2 - q1));
                if (!p.empty() && std::filesystem::exists(std::filesystem::u8path(p), ec)) return p;
                return {};
            };
            if (auto p = find_uri("\"lastActiveWindow\""); !p.empty()) return p;
            if (auto p = find_uri("\"folder\""); !p.empty()) return p;
            if (auto p = find_uri("\"folderUri\""); !p.empty()) return p;
        }
    }
    CheckpointStore cs(storage_root / "checkpoints.json");
    if (cs.load() && !cs.list().empty() && !cs.list().front().project_path.empty()) {
        return cs.list().front().project_path;
    }
    return {};
}

static std::vector<std::string> find_recently_modified_files(const std::filesystem::path& root, size_t max_files = 5) {
    struct Entry { int64_t mtime; std::string rel; };
    std::vector<Entry> found;
    std::error_code ec;
    if (root.empty() || !std::filesystem::exists(root, ec)) return {};
    int visited = 0;
    auto it = std::filesystem::recursive_directory_iterator(
        root, std::filesystem::directory_options::skip_permission_denied, ec);
    for (auto end = std::filesystem::recursive_directory_iterator(); it != end && visited < 1500; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        ++visited;
        const auto& p = it->path();
        std::string name = wide_to_utf8(p.filename().wstring());
        if (it->is_directory(ec)) {
            if (name == ".git" || name == "node_modules" || name == "build" || name == "dist" ||
                name == ".next" || name == "__pycache__" || name == ".venv" || name == "venv" ||
                name == "target" || name == ".vscode") {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        if (!name.empty() && name[0] == '.') continue;
        auto ft = it->last_write_time(ec);
        if (ec) { ec.clear(); continue; }
        int64_t ts = std::chrono::duration_cast<std::chrono::seconds>(ft.time_since_epoch()).count();
        std::string rel = wide_to_utf8(std::filesystem::relative(p, root, ec).wstring());
        if (!ec && !rel.empty()) found.push_back({ts, rel});
    }
    std::sort(found.begin(), found.end(), [](const Entry& a, const Entry& b) { return a.mtime > b.mtime; });
    std::vector<std::string> out;
    for (size_t i = 0; i < found.size() && i < max_files; ++i) out.push_back(found[i].rel);
    return out;
}

static LiveHandoffPreview scan_live_handoff_preview(const std::filesystem::path& antigravity_user_dir,
                                                    const std::filesystem::path& storage_root) {
    LiveHandoffPreview pv;
    pv.project_path = detect_recent_antigravity_workspace(antigravity_user_dir, storage_root);
    if (pv.project_path.empty()) return pv;
    std::filesystem::path p = std::filesystem::u8path(pv.project_path);
    pv.project_name = wide_to_utf8(p.filename().wstring());
    if (pv.project_name.empty()) pv.project_name = pv.project_path;

    GitWorkspaceState gs = inspect_git_workspace(p);
    pv.is_git_repo = gs.is_git_repo;
    pv.branch = gs.branch;
    if (gs.is_git_repo && !gs.changed_files.empty()) {
        for (size_t i = 0; i < gs.changed_files.size() && i < 8; ++i) {
            pv.modified_files.push_back(gs.changed_files[i]);
        }
    } else {
        pv.modified_files = find_recently_modified_files(p, 5);
    }
    return pv;
}

static bool perform_instant_smart_handoff(HWND hwnd,
                                          const I18n& i18n,
                                          const std::filesystem::path& antigravity_user_dir,
                                          const std::filesystem::path& storage_root,
                                          const std::string& from_id,
                                          const std::string& from_label,
                                          const std::string& to_label,
                                          const std::string& quick_note,
                                          const LiveHandoffPreview& pv,
                                          std::string& out_msg) {
    std::string proj_dir = pv.project_path.empty()
        ? detect_recent_antigravity_workspace(antigravity_user_dir, storage_root)
        : pv.project_path;
    TaskCheckpoint cp;
    cp.id = "handoff_" + std::to_string(current_unix_epoch());
    cp.account_id = from_id;
    cp.account_label = from_label;
    int64_t created_ep = current_unix_epoch();
    {
        std::time_t tt = std::time(nullptr);
        std::tm tm_loc{};
        localtime_s(&tm_loc, &tt);
        char buf[32]{};
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_loc);
        cp.created_at = buf;
    }
    cp.project_path = proj_dir;
    std::string proj_lbl = pv.project_name.empty() ? (i18n.is_rtl() ? "پروژه فعال" : "active project") : pv.project_name;
    cp.task_description = quick_note.empty()
        ? (i18n.is_rtl() ? ("ادامه کار روی پروژه «" + proj_lbl + "»")
                         : ("Continue work on \"" + proj_lbl + "\""))
        : quick_note;
    cp.last_prompt = quick_note;
    cp.next_steps = i18n.is_rtl()
        ? "ابتدا فایل‌های تغییرکرده زیر را بخوان، بررسی کن چه بخشی کامل شده و چه بخشی ناقص مانده و دقیقاً از همان‌جا ادامه بده (کارهای انجام‌شده را دوباره تکرار نکن)."
        : "Read the modified files listed below first, check what is already completed vs unfinished, and continue directly from where work stopped without redoing completed parts.";
    if (!proj_dir.empty()) {
        cp.git = inspect_git_workspace(std::filesystem::u8path(proj_dir));
        if (cp.git.changed_files.empty() && !pv.modified_files.empty()) {
            cp.git.changed_files = pv.modified_files;
        }
    }

    std::string prompt = generate_recovery_prompt(cp, i18n.is_rtl());
    copy_utf8_to_clipboard(hwnd, prompt);

    CheckpointStore store(storage_root / "checkpoints.json");
    store.load();
    store.add_checkpoint(cp);

    JsonValue obj = JsonValue::make_object();
    obj.obj_val["id"] = JsonValue::make_string(cp.id);
    obj.obj_val["from_label"] = JsonValue::make_string(from_label);
    obj.obj_val["to_label"] = JsonValue::make_string(to_label);
    obj.obj_val["project_dir"] = JsonValue::make_string(proj_dir);
    obj.obj_val["project_name"] = JsonValue::make_string(pv.project_name);
    obj.obj_val["branch"] = JsonValue::make_string(cp.git.branch);
    obj.obj_val["changed_files_count"] = JsonValue::make_number(static_cast<double>(cp.git.changed_files.size()));
    JsonValue files_arr = JsonValue::make_array();
    for (const auto& f : cp.git.changed_files) {
        files_arr.arr_val.push_back(JsonValue::make_string(f));
    }
    obj.obj_val["changed_files"] = std::move(files_arr);
    obj.obj_val["created_epoch"] = JsonValue::make_number(static_cast<double>(created_ep));
    obj.obj_val["prompt"] = JsonValue::make_string(prompt);
    {
        std::filesystem::path target = storage_root / "pending_handoff.json";
        std::filesystem::path tmp = target;
        tmp += ".tmp." + std::to_string(GetCurrentProcessId()) + "." + std::to_string(GetTickCount());
        std::string payload = obj.dump(2);
        HANDLE hf = CreateFileW(tmp.wstring().c_str(), GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            BOOL ok_w = WriteFile(hf, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr);
            if (ok_w && written == payload.size()) {
                FlushFileBuffers(hf);
            }
            CloseHandle(hf);
            if (ok_w && written == payload.size()) {
                MoveFileExW(tmp.wstring().c_str(), target.wstring().c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            } else {
                DeleteFileW(tmp.wstring().c_str());
            }
        }
    }

    out_msg = i18n.is_rtl()
        ? "پرامپت ادامه کار در کلیپ‌بورد کپی شد (فقط Ctrl+V بزنید)."
        : "Resume prompt copied to clipboard (press Ctrl+V in IDE).";
    return true;
}

struct BgQuotaSyncResult {
    std::string profile_id;
    AgyCliQuotaResult res;
};

struct BgQuotaSyncArgs {
    HWND hwnd = nullptr;
    std::string profile_id;
    int64_t captured_epoch = 0;
    std::string captured_iso;
};

DWORD WINAPI bg_quota_sync_thread(LPVOID param) {
    std::unique_ptr<BgQuotaSyncArgs> args(reinterpret_cast<BgQuotaSyncArgs*>(param));
    auto* out = new BgQuotaSyncResult{};
    out->profile_id = args->profile_id;
    try {
        out->res = fetch_quota_from_agy_cli(args->captured_epoch, args->captured_iso);
    } catch (...) {
        out->res.ok = false;
        out->res.error_code = "unexpected_exception";
    }
    if (args->hwnd && IsWindow(args->hwnd)) {
        if (!PostMessageW(args->hwnd, WM_APP_BG_SYNC_DONE, 0, reinterpret_cast<LPARAM>(out))) {
            delete out;
        }
    } else {
        delete out;
    }
    return 0;
}
constexpr int kGlobalHotkeyId = 9001;
constexpr int kSearchEditId = 5101;
constexpr UINT WM_TRAYICON = WM_APP + 42;
constexpr UINT IDM_TRAY_SHOW = 40001;
constexpr UINT IDM_TRAY_EXIT = 40002;
constexpr UINT IDM_TRAY_ACCT_BASE = 41000;

constexpr int kWinWidth = 786;
constexpr int kWinHeight = 704;
constexpr float kCardsTop = 176.0f;
constexpr float kCardsBottomMargin = 148.0f;
constexpr float kCardHeight = 116.0f;
constexpr float kCardGap = 14.0f;
} // namespace

MainWindow::MainWindow(ProfileEngine& engine, IPlatformOps& platform)
    : engine_(engine),
      platform_(platform),
      cached_bindings_(engine.storage_root() / "cli_bindings.json"),
      cached_plans_(engine.storage_root() / "account_plans.json") {
    wm_taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
    refresh_cached_stores_if_needed();
    i18n_.set_code(engine_.config().language);
    theme::set_theme_code(engine_.config().theme);
    active_profile_id_ = engine_.config().last_selected_profile_id;
    if (active_profile_id_.empty() && !engine_.config().profiles.empty()) {
        active_profile_id_ = engine_.config().profiles.front().id;
    }
    selected_profile_id_ = active_profile_id_;
    status_text_ = i18n_.tr("status_ready");
}

void MainWindow::refresh_cached_stores_if_needed() {
    namespace fs = std::filesystem;
    std::error_code ec;
    auto file_mtime = [&](const fs::path& p) -> int64_t {
        if (!fs::exists(p, ec)) return 0;
        auto ft = fs::last_write_time(p, ec);
        if (ec) return 0;
        return static_cast<int64_t>(ft.time_since_epoch().count());
    };
    int64_t bm = file_mtime(engine_.storage_root() / "cli_bindings.json");
    if (bm != cached_bindings_mtime_) {
        cached_bindings_.load();
        cached_bindings_mtime_ = bm;
    }
    int64_t pm = file_mtime(engine_.storage_root() / "account_plans.json");
    if (pm != cached_plans_mtime_) {
        cached_plans_.load();
        cached_plans_mtime_ = pm;
    }
}

MainWindow::~MainWindow() {
    remove_tray_icon();
    if (hwnd_) {
        KillTimer(hwnd_, kStatusTimerId);
        KillTimer(hwnd_, kAnimTimerId);
        KillTimer(hwnd_, kAutoSyncTimerId);
        KillTimer(hwnd_, kCountdownTimerId);
        if (hotkey_registered_) {
            UnregisterHotKey(hwnd_, kGlobalHotkeyId);
            hotkey_registered_ = false;
        }
    }
    if (search_font_) { DeleteObject(search_font_); search_font_ = nullptr; }
    if (search_brush_) { DeleteObject(search_brush_); search_brush_ = nullptr; }
}

void MainWindow::init_tray_icon() {
    if (tray_added_ || !hwnd_) return;
    ZeroMemory(&nid_, sizeof(nid_));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = LoadIconW(hinst_, MAKEINTRESOURCEW(101));
    wcsncpy(nid_.szTip, i18n_.trw("app_window_title").c_str(), 127);
    if (Shell_NotifyIconW(NIM_ADD, &nid_)) {
        tray_added_ = true;
    }
}

void MainWindow::remove_tray_icon() {
    if (!tray_added_) return;
    Shell_NotifyIconW(NIM_DELETE, &nid_);
    tray_added_ = false;
}

void MainWindow::update_window_chrome() {
    if (!hwnd_) return;
    std::wstring title = i18n_.trw("app_window_title");
    SetWindowTextW(hwnd_, title.c_str());
    if (tray_added_) {
        ZeroMemory(nid_.szTip, sizeof(nid_.szTip));
        wcsncpy(nid_.szTip, title.c_str(), 127);
        Shell_NotifyIconW(NIM_MODIFY, &nid_);
    }
}

void MainWindow::show_tray_menu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const auto& profiles = engine_.config().profiles;
    for (size_t i = 0; i < profiles.size() && i < 20; ++i) {
        const auto& p = profiles[i];
        UINT flags = MF_STRING;
        if (p.id == active_profile_id_) flags |= MF_CHECKED;
        if (!p.has_snapshot && engine_.config().switch_mode == SwitchMode::SnapshotSwap) {
            flags |= MF_GRAYED;
        }
        std::wstring item_txt = utf8_to_wide(p.label);
        if (!p.notes.empty()) {
            item_txt += L"  (" + utf8_to_wide(p.notes) + L")";
        }
        AppendMenuW(menu, flags, IDM_TRAY_ACCT_BASE + static_cast<UINT>(i), item_txt.c_str());
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SHOW, i18n_.trw("tray_show").c_str());
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, i18n_.trw("tray_exit").c_str());

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                              pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);

    if (cmd == IDM_TRAY_SHOW) {
        ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
    } else if (cmd == IDM_TRAY_EXIT) {
        DestroyWindow(hwnd_);
    } else if (cmd >= IDM_TRAY_ACCT_BASE && cmd < IDM_TRAY_ACCT_BASE + profiles.size()) {
        size_t idx = cmd - IDM_TRAY_ACCT_BASE;
        if (!busy_) {
            on_switch_account(profiles[idx].id);
        }
    }
}

bool MainWindow::create(HINSTANCE hInstance, int nCmdShow) {
    hinst_ = hInstance;
    const wchar_t* cls_name = L"AntigravityQuickSwitcher3Wnd";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(101));
    wc.hIconSm = LoadIconW(hInstance, MAKEINTRESOURCEW(101));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = cls_name;

    if (!RegisterClassExW(&wc)) {
        return false;
    }

    int screen_w = GetSystemMetrics(SM_CXSCREEN);
    int screen_h = GetSystemMetrics(SM_CYSCREEN);
    int x = (screen_w - kWinWidth) / 2;
    int y = (screen_h - kWinHeight) / 2;

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME | WS_CLIPCHILDREN;
    hwnd_ = CreateWindowExW(
        0, cls_name, i18n_.trw("app_window_title").c_str(), style,
        x, y, kWinWidth, kWinHeight,
        nullptr, nullptr, hInstance, this);
    if (!hwnd_) return false;

    theme::apply_win11_glass_frame(hwnd_);
    init_tray_icon();
    refresh_running_status();
    SetTimer(hwnd_, kStatusTimerId, 1500, nullptr);
    intro_anim_ = 0.0f;
    SetTimer(hwnd_, kAnimTimerId, 45, nullptr);
    {
        AccountPlanStore pstore(engine_.storage_root() / "account_plans.json");
        pstore.load();
        int iv_min = pstore.auto_sync_interval_min();
        if (iv_min > 0) {
            SetTimer(hwnd_, kAutoSyncTimerId, static_cast<UINT>(iv_min) * 60000U, nullptr);
        }
    }
    SetTimer(hwnd_, kCountdownTimerId, 30000, nullptr);   // Live reset countdown & post-reset check

    // Quick Search edit control (v1.1.0)
    bool rtl = i18n_.is_rtl();
    search_font_ = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                               theme::ui_font_family_name(rtl));
    search_brush_ = CreateSolidBrush(theme::CrSurfaceInput());
    edit_search_ = CreateWindowExW(
        0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (rtl ? ES_RIGHT : ES_LEFT),
        38, 134, 520, 22,
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSearchEditId)), hInstance, nullptr);
    if (edit_search_) {
        SendMessageW(edit_search_, WM_SETFONT, reinterpret_cast<WPARAM>(search_font_), TRUE);
        theme::apply_dark_control_theme(edit_search_);
        const wchar_t* cue = rtl ? L"جست‌وجوی سریع اکانت (Ctrl+Alt+S)..."
                                 : L"Quick search accounts (Ctrl+Alt+S)...";
        SendMessageW(edit_search_, 0x1501 /* EM_SETCUEBANNER */, TRUE, reinterpret_cast<LPARAM>(cue));
    }

    // Global Hotkey: Ctrl+Alt+S to summon switcher from anywhere on Windows 11
    if (RegisterHotKey(hwnd_, kGlobalHotkeyId, MOD_CONTROL | MOD_ALT | 0x4000 /* MOD_NOREPEAT */, 'S')) {
        hotkey_registered_ = true;
    }

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);
    return true;
}

int MainWindow::run_message_loop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && edit_search_ && msg.hwnd == edit_search_) {
            if (msg.wParam == VK_ESCAPE) {
                search_query_.clear();
                SetWindowTextW(edit_search_, L"");
                SetFocus(hwnd_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                continue;
            }
            if (msg.wParam == VK_DOWN || msg.wParam == VK_UP || msg.wParam == VK_RETURN) {
                SendMessageW(hwnd_, WM_KEYDOWN, msg.wParam, msg.lParam);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void MainWindow::focus_and_switch_account(const std::string& profile_id) {
    if (!engine_.find_profile(profile_id)) return;
    selected_profile_id_ = profile_id;
    if (hwnd_) {
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (!busy_ && profile_id != active_profile_id_) {
            on_switch_account(profile_id);
        }
    }
}

LRESULT CALLBACK MainWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handle_message(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT MainWindow::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    if (wm_taskbar_created_ != 0 && msg == wm_taskbar_created_) {
        tray_added_ = false;
        init_tray_icon();
        return 0;
    }
    switch (msg) {
        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lp);
            if (suggested) {
                SetWindowPos(hwnd_, nullptr,
                             suggested->left, suggested->top,
                             suggested->right - suggested->left,
                             suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_TRAYICON:
            if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
                ShowWindow(hwnd_, SW_RESTORE);
                SetForegroundWindow(hwnd_);
            } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                show_tray_menu();
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 680;
            mmi->ptMinTrackSize.y = 560;
            return 0;
        }
        case WM_SIZE:
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_COPYDATA: {
            auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (cds && cds->dwData == 0xA951 && cds->lpData && cds->cbData > 0 && cds->cbData < 256) {
                std::string pid(static_cast<const char*>(cds->lpData), cds->cbData);
                while (!pid.empty() && pid.back() == '\0') pid.pop_back();
                if (!pid.empty() && !busy_) {
                    focus_and_switch_account(pid);
                }
                return TRUE;
            }
            return FALSE;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            paint(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_CTLCOLOREDIT:
            if (reinterpret_cast<HWND>(lp) == edit_search_) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, theme::CrTextPrimary());
                SetBkColor(hdc, theme::CrSurfaceInput());
                if (search_brush_) DeleteObject(search_brush_);
                search_brush_ = CreateSolidBrush(theme::CrSurfaceInput());
                return reinterpret_cast<LRESULT>(search_brush_);
            }
            break;
        case WM_COMMAND:
            if (LOWORD(wp) == kSearchEditId && HIWORD(wp) == EN_CHANGE && edit_search_) {
                int len = GetWindowTextLengthW(edit_search_);
                std::wstring wb(static_cast<size_t>(std::max(0, len)) + 1, L'\0');
                if (len > 0) GetWindowTextW(edit_search_, &wb[0], len + 1);
                wb.resize(static_cast<size_t>(std::max(0, len)));
                search_query_ = wide_to_utf8(wb);
                scroll_y_ = 0;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_HOTKEY:
            if (wp == kGlobalHotkeyId) {
                if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
                ShowWindow(hwnd_, SW_SHOW);
                SetForegroundWindow(hwnd_);
                if (edit_search_) {
                    SetFocus(edit_search_);
                    SendMessageW(edit_search_, EM_SETSEL, 0, -1);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_KEYDOWN: {
            if (busy_) break;
            if (wp == VK_ESCAPE && !search_query_.empty()) {
                search_query_.clear();
                if (edit_search_) SetWindowTextW(edit_search_, L"");
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if ((wp == VK_DOWN || wp == VK_UP) && !visible_indices_.empty()) {
                const auto& profs = engine_.config().profiles;
                std::vector<size_t> valid_idx;
                valid_idx.reserve(visible_indices_.size());
                for (size_t idx : visible_indices_) {
                    if (idx < profs.size()) valid_idx.push_back(idx);
                }
                if (valid_idx.empty()) return 0;
                int cur_pos = -1;
                for (size_t k = 0; k < valid_idx.size(); ++k) {
                    if (profs[valid_idx[k]].id == selected_profile_id_) {
                        cur_pos = static_cast<int>(k);
                        break;
                    }
                }
                int n = static_cast<int>(valid_idx.size());
                int next_pos = (wp == VK_DOWN) ? ((cur_pos + 1) % n) : ((cur_pos <= 0 ? n : cur_pos) - 1);
                selected_profile_id_ = profs[valid_idx[static_cast<size_t>(next_pos)]].id;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_RETURN && !selected_profile_id_.empty()) {
                on_switch_account(selected_profile_id_);
                return 0;
            }
            break;
        }
        case WM_APP_BG_SYNC_DONE:
            on_background_quota_sync_done(lp);
            return 0;
        case WM_TIMER:
            if (wp == kStatusTimerId && !busy_) {
                refresh_running_status();
                if (pending_post_launch_sync_ && antigravity_running_) {
                    ++post_launch_ticks_;
                    if (post_launch_ticks_ >= 3) {
                        pending_post_launch_sync_ = false;
                        trigger_background_quota_sync(false);
                    }
                }
            } else if (wp == kAutoSyncTimerId && !busy_) {
                if (antigravity_running_) {
                    trigger_background_quota_sync(false);
                }
            } else if (wp == kCountdownTimerId && !busy_) {
                if (IsWindowVisible(hwnd_)) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                if (antigravity_running_ && !active_profile_id_.empty()) {
                    if (const AccountProfile* ap = engine_.find_profile(active_profile_id_)) {
                        int64_t now_ep = current_unix_epoch();
                        auto vw = project_quota_bucket(ap->quota.weekly, ap->quota.captured_at_epoch, now_ep, false);
                        auto v5 = project_quota_bucket(ap->quota.five_hour, ap->quota.captured_at_epoch, now_ep, true);
                        if ((vw.reset_elapsed || v5.reset_elapsed) && (now_ep - last_bg_sync_epoch_ >= 45)) {
                            trigger_background_quota_sync(true);
                        }
                    }
                }
            } else if (wp == kAnimTimerId) {
                bool need_repaint = false;
                if (intro_anim_ < 1.0f) {
                    intro_anim_ = std::min(1.0f, intro_anim_ + 0.11f);
                    need_repaint = true;
                }
                if (antigravity_running_) {
                    pulse_tick_ = (pulse_tick_ + 1) % 60;
                    need_repaint = true;
                }
                if (need_repaint && IsWindowVisible(hwnd_)) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            scroll_y_ -= (delta / 120) * 34;
            scroll_y_ = std::clamp(scroll_y_, 0, max_scroll_y_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int hit = hit_test(mx, my);
            if (hit != hovered_zone_idx_) {
                hovered_zone_idx_ = hit;
                SetCursor(LoadCursorW(nullptr, hit >= 0 ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (busy_) return 0;
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int hit = hit_test(mx, my);
            if (hit < 0) return 0;
            const HitZone z = zones_[static_cast<size_t>(hit)];
            switch (z.kind) {
                case ZoneKind::History:
                    on_open_history();
                    break;
                case ZoneKind::Analytics:
                    on_open_analytics();
                    break;
                case ZoneKind::Checkpoints:
                    on_open_checkpoints();
                    break;
                case ZoneKind::Help:
                    on_open_help();
                    break;
                case ZoneKind::ThemeToggle:
                    on_toggle_theme();
                    break;
                case ZoneKind::LangToggle:
                    on_toggle_language();
                    break;
                case ZoneKind::Settings:
                    on_open_settings();
                    break;
                case ZoneKind::AddAccount:
                    on_add_account();
                    break;
                case ZoneKind::SwitchAccount:
                    if (!selected_profile_id_.empty()) {
                        on_switch_account(selected_profile_id_);
                    }
                    break;
                case ZoneKind::CardSelect:
                    selected_profile_id_ = z.profile_id;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                case ZoneKind::CardUsage:
                    on_open_usage(z.profile_id);
                    break;
                case ZoneKind::CardSave:
                    on_save_current_session(z.profile_id);
                    break;
                case ZoneKind::CardRename:
                    on_rename_account(z.profile_id);
                    break;
                case ZoneKind::CardDelete:
                    on_delete_account(z.profile_id);
                    break;
                case ZoneKind::RecommendationSwitch:
                    on_confirm_recommended_switch(z.profile_id);
                    break;
                case ZoneKind::SortToggle:
                    sort_mode_ = next_sort_mode(sort_mode_);
                    scroll_y_ = 0;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    break;
                default:
                    break;
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            if (busy_) return 0;
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int hit = hit_test(mx, my);
            if (hit >= 0 && zones_[static_cast<size_t>(hit)].kind == ZoneKind::CardSelect) {
                std::string target_id = zones_[static_cast<size_t>(hit)].profile_id;
                on_switch_account(target_id);
            }
            return 0;
        }
        case WM_DESTROY:
            remove_tray_icon();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void MainWindow::refresh_running_status() {
    bool running = platform_.is_antigravity_running();
    if (running != antigravity_running_) {
        bool just_started = (!antigravity_running_ && running);
        antigravity_running_ = running;
        if (just_started) {
            pending_post_launch_sync_ = true;
            post_launch_ticks_ = 0;
        } else if (!running) {
            pending_post_launch_sync_ = false;
            activity_sync_due_epoch_ = 0;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    // Adaptive Fast Sync (v1.8.0): read-only mtime stat() on state.vscdb (zero DB lock, zero token reads).
    if (antigravity_running_ && !busy_ && !bg_sync_in_flight_) {
        std::filesystem::path vscdb = std::filesystem::u8path(engine_.config().antigravity_data_dir) / "User" / "globalStorage" / "state.vscdb";
        std::error_code ec;
        auto ft = std::filesystem::last_write_time(vscdb, ec);
        if (!ec) {
            int64_t mtime_sec = std::chrono::duration_cast<std::chrono::seconds>(ft.time_since_epoch()).count();
            int64_t now_ep = current_unix_epoch();
            if (last_vscdb_mtime_ == 0) {
                last_vscdb_mtime_ = mtime_sec;
            } else if (mtime_sec != last_vscdb_mtime_) {
                last_vscdb_mtime_ = mtime_sec;
                activity_sync_due_epoch_ = now_ep + 12;
            }
            if (activity_sync_due_epoch_ > 0 && now_ep >= activity_sync_due_epoch_) {
                activity_sync_due_epoch_ = 0;
                AccountPlanStore pstore(engine_.storage_root() / "account_plans.json");
                pstore.load();
                if (pstore.auto_sync_interval_min() > 0) {
                    trigger_background_quota_sync(false);
                }
            }
        }
    }
}

void MainWindow::show_tray_balloon(const std::wstring& title, const std::wstring& body) {
    if (!tray_added_) return;
    NOTIFYICONDATAW n = nid_;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_INFO;
    wcsncpy(n.szInfoTitle, title.c_str(), 63);
    n.szInfoTitle[63] = L'\0';
    wcsncpy(n.szInfo, body.c_str(), 255);
    n.szInfo[255] = L'\0';
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

void MainWindow::trigger_background_quota_sync(bool force_now) {
    if (bg_sync_in_flight_ || busy_ || !antigravity_running_ || active_profile_id_.empty()) return;
    int64_t now_ep = current_unix_epoch();
    if (!force_now && (now_ep - last_bg_sync_epoch_ < 25)) return;

    bg_sync_in_flight_ = true;
    last_bg_sync_epoch_ = now_ep;

    auto* args = new BgQuotaSyncArgs{};
    args->hwnd = hwnd_;
    args->profile_id = active_profile_id_;
    args->captured_epoch = now_ep;
    {
        std::time_t tt = std::time(nullptr);
        std::tm tm_loc{};
        localtime_s(&tm_loc, &tt);
        char buf[32]{};
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_loc);
        args->captured_iso = buf;
    }

    HANDLE th = CreateThread(nullptr, 0, bg_quota_sync_thread, args, 0, nullptr);
    if (th) {
        CloseHandle(th);
    } else {
        delete args;
        bg_sync_in_flight_ = false;
    }
}

void MainWindow::on_background_quota_sync_done(LPARAM lp) {
    std::unique_ptr<BgQuotaSyncResult> done(reinterpret_cast<BgQuotaSyncResult*>(lp));
    bg_sync_in_flight_ = false;
    if (!done) return;
    if (!done->res.ok) {
        if (done->res.error_code == kAgyErrorCliNotFound) {
            agy_cli_missing_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    agy_cli_missing_ = false;
    if (done->profile_id != active_profile_id_) return;

    const AccountProfile* prof = engine_.find_profile(done->profile_id);
    if (!prof) return;

    CliAccountBindingStore binding_store(engine_.storage_root() / "cli_bindings.json");
    binding_store.load();
    if (!done->res.cli_email.empty()) {
        auto chk = binding_store.check_binding(done->profile_id, done->res.cli_email);
        if (!chk.allowed) {
            std::string masked = mask_email_for_display(done->res.cli_email);
            bool rtl = i18n_.is_rtl();
            std::string warn = rtl
                ? ("هشدار همگام‌سازی: ایمیل داخل Antigravity IDE (" + masked + ") با کارت فعال فرق دارد — برای جلوگیری از قاطی شدن ذخیره نشد.")
                : ("Auto-sync paused: Antigravity IDE email (" + masked + ") differs from active card — skipped safely.");
            set_status(warn, false, true);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        binding_store.bind_email(done->profile_id, done->res.cli_email);
    }

    int old_wk = prof->quota.weekly.remaining_pct;
    int old_5h = prof->quota.five_hour.remaining_pct;
    QuotaSnapshot merged = done->res.snapshot;
    if (merged.ai_credit_overages == OverageState::Unknown &&
        prof->quota.ai_credit_overages != OverageState::Unknown) {
        merged.ai_credit_overages = prof->quota.ai_credit_overages;
        merged.overages_provenance = prof->quota.overages_provenance;
        merged.overages_source_file = prof->quota.overages_source_file;
    }

    engine_.update_profile_quota(done->profile_id, merged);
    {
        QuotaHistoryStore hist(engine_.storage_root() / "quota_history.json");
        hist.load();
        hist.record_snapshot(done->profile_id, prof->label, merged);
    }

    int new_wk = merged.weekly.remaining_pct;
    int new_5h = merged.five_hour.remaining_pct;
    bool changed = (old_wk != new_wk || old_5h != new_5h);

    if (changed) {
        bool rtl = i18n_.is_rtl();
        std::string msg = rtl
            ? ("همگام‌سازی خودکار: سهمیه «" + prof->label + "» به‌روزرسانی شد.")
            : ("Auto-sync: updated quota for \"" + prof->label + "\".");
        set_status(msg, false, false);

        if ((new_wk == 0 || new_5h == 0) && (old_wk != 0 && old_5h != 0)) {
            RecommendationResult rec = current_recommendation();
            if (rec.has_recommendation()) {
                show_tray_balloon(
                    rtl ? L"سهمیه اکانت فعال تمام شد" : L"Active Account Quota Exhausted",
                    rtl ? (L"پیشنهاد: تغییر به «" + utf8_to_wide(rec.recommended_profile_label) + L"»")
                        : (L"Suggested: switch to \"" + utf8_to_wide(rec.recommended_profile_label) + L"\""));
            }
        } else if ((old_5h == 0 && new_5h >= 90) || (old_wk == 0 && new_wk >= 90)) {
            show_tray_balloon(
                rtl ? L"سهمیه ریست شد!" : L"Quota Window Reset!",
                rtl ? (L"سهمیه «" + utf8_to_wide(prof->label) + L"» دوباره شارژ شد.")
                    : (L"Quota for \"" + utf8_to_wide(prof->label) + L"\" is fresh again."));
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::set_status(const std::string& utf8_msg, bool is_error, bool is_verify) {
    status_text_ = utf8_msg;
    status_is_error_ = is_error;
    status_is_verify_ = is_verify;
    InvalidateRect(hwnd_, nullptr, FALSE);
    UpdateWindow(hwnd_);
}

std::string MainWindow::format_with_arg(const std::string& key, const std::string& arg) const {
    std::string tmpl = i18n_.tr(key);
    size_t pos = tmpl.find("%s");
    if (pos != std::string::npos) {
        tmpl.replace(pos, 2, arg);
    }
    return tmpl;
}

RecommendationResult MainWindow::current_recommendation() const {
    return evaluate_account_recommendation(engine_.config().profiles,
                                           engine_.config().switch_mode,
                                           active_profile_id_,
                                           current_unix_epoch());
}

std::string MainWindow::format_recommendation_reason(const RecommendationResult& rec) const {
    std::string reason_key = "rec_reason_weekly";
    if (rec.exhaustion_reason == ExhaustionReason::FiveHourExhausted) {
        reason_key = "rec_reason_5h";
    } else if (rec.exhaustion_reason == ExhaustionReason::BothExhausted) {
        reason_key = "rec_reason_both";
    }
    std::string out = format_with_arg(reason_key, rec.active_profile_label);
    if (rec.has_recommendation()) {
        if (i18n_.is_rtl()) {
            out += " · " + rec.recommended_profile_label + ": " +
                   i18n_.tr("usage_weekly") + " " + to_persian_digits_utf8(std::to_string(rec.recommended_weekly_pct)) + "\xD9\xAA، " +
                   i18n_.tr("usage_5h") + " " + to_persian_digits_utf8(std::to_string(rec.recommended_five_hour_pct)) + "\xD9\xAA";
        } else {
            out += " · " + rec.recommended_profile_label + ": " +
                   i18n_.tr("usage_weekly") + " " + std::to_string(rec.recommended_weekly_pct) + "%, " +
                   i18n_.tr("usage_5h") + " " + std::to_string(rec.recommended_five_hour_pct) + "%";
        }
    } else {
        out += " · " + i18n_.tr("rec_no_cand_hint");
    }
    return out;
}

int MainWindow::hit_test(float x, float y) const {
    for (int i = static_cast<int>(zones_.size()) - 1; i >= 0; --i) {
        const auto& r = zones_[static_cast<size_t>(i)].rect;
        if (x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height) {
            return i;
        }
    }
    return -1;
}

void MainWindow::rebuild_layout(float client_w, float client_h) {
    zones_.clear();
    const bool rtl = i18n_.is_rtl();
    const float pad = 26.0f;

    // Header glass pills: [History] [Analytics] [Tasks] [Help] [Theme] [Lang] [Settings]
    Gdiplus::RectF btn_settings(client_w - pad - 74.0f, 18.0f, 74.0f, 32.0f);
    Gdiplus::RectF btn_lang(btn_settings.X - 5.0f - 44.0f, 18.0f, 44.0f, 32.0f);
    Gdiplus::RectF btn_theme(btn_lang.X - 5.0f - 52.0f, 18.0f, 52.0f, 32.0f);
    Gdiplus::RectF btn_help(btn_theme.X - 5.0f - 52.0f, 18.0f, 52.0f, 32.0f);
    Gdiplus::RectF btn_chk(btn_help.X - 5.0f - 58.0f, 18.0f, 58.0f, 32.0f);
    Gdiplus::RectF btn_ana(btn_chk.X - 5.0f - 66.0f, 18.0f, 66.0f, 32.0f);
    Gdiplus::RectF btn_hist(btn_ana.X - 5.0f - 60.0f, 18.0f, 60.0f, 32.0f);
    zones_.push_back({ZoneKind::History, "", theme::mirror_rect(btn_hist, client_w, rtl)});
    zones_.push_back({ZoneKind::Analytics, "", theme::mirror_rect(btn_ana, client_w, rtl)});
    zones_.push_back({ZoneKind::Checkpoints, "", theme::mirror_rect(btn_chk, client_w, rtl)});
    zones_.push_back({ZoneKind::Help, "", theme::mirror_rect(btn_help, client_w, rtl)});
    zones_.push_back({ZoneKind::ThemeToggle, "", theme::mirror_rect(btn_theme, client_w, rtl)});
    zones_.push_back({ZoneKind::LangToggle, "", theme::mirror_rect(btn_lang, client_w, rtl)});
    zones_.push_back({ZoneKind::Settings, "", theme::mirror_rect(btn_settings, client_w, rtl)});

    // Optional Smart Account Recommendation banner (never switches automatically)
    RecommendationResult rec = current_recommendation();
    bool show_rec_banner = (rec.status == RecommendationStatus::ExhaustedWithCandidate ||
                            rec.status == RecommendationStatus::ExhaustedNoCandidate);
    float search_y = show_rec_banner ? 202.0f : 128.0f;
    float cards_top = show_rec_banner ? 248.0f : kCardsTop;

    // Sort pill right beside quick search input
    float sort_w = 152.0f;
    Gdiplus::RectF r_sort_logical(client_w - pad - sort_w, search_y, sort_w, 32.0f);
    zones_.push_back({ZoneKind::SortToggle, "", theme::mirror_rect(r_sort_logical, client_w, rtl)});

    if (edit_search_) {
        Gdiplus::RectF sr_log(pad + 10.0f, search_y + 6.0f, (client_w - pad * 2.0f) - sort_w - 28.0f, 20.0f);
        Gdiplus::RectF sr = theme::mirror_rect(sr_log, client_w, rtl);
        MoveWindow(edit_search_, static_cast<int>(sr.X), static_cast<int>(sr.Y),
                   static_cast<int>(sr.Width), static_cast<int>(sr.Height), TRUE);
    }

    if (rec.has_recommendation()) {
        float btn_w = 132.0f;
        float btn_h = 34.0f;
        Gdiplus::RectF r_rec(client_w - pad - 14.0f - btn_w, 124.0f + (68.0f - btn_h) * 0.5f, btn_w, btn_h);
        zones_.push_back({ZoneKind::RecommendationSwitch, rec.recommended_profile_id,
                          theme::mirror_rect(r_rec, client_w, rtl)});
    }

    // Build masked-email lookup for privacy-safe fuzzy search
    refresh_cached_stores_if_needed();
    const CliAccountBindingStore& bs_rl = cached_bindings_;
    const auto& profiles = engine_.config().profiles;
    std::map<std::string, std::string> masked_map;
    for (const auto& pr : profiles) {
        std::string em = mask_email_for_display(bs_rl.bound_email(pr.id));
        if (!em.empty()) masked_map[pr.id] = em;
    }

    visible_indices_ = filter_and_sort_profiles(
        profiles, engine_.config().switch_mode, current_unix_epoch(),
        search_query_, sort_mode_, masked_map);

    // Scrollable account glass cards
    float viewport_h = client_h - cards_top - kCardsBottomMargin;
    float total_h = visible_indices_.empty()
                        ? 0.0f
                        : static_cast<float>(visible_indices_.size()) * kCardHeight +
                              static_cast<float>(visible_indices_.size() - 1) * kCardGap;
    max_scroll_y_ = std::max(0, static_cast<int>(std::ceil(total_h - viewport_h)));
    scroll_y_ = std::clamp(scroll_y_, 0, max_scroll_y_);

    float card_w = client_w - pad * 2.0f;
    for (size_t pos = 0; pos < visible_indices_.size(); ++pos) {
        const auto& prof = profiles[visible_indices_[pos]];
        float cy = cards_top + static_cast<float>(pos) * (kCardHeight + kCardGap) - static_cast<float>(scroll_y_);
        if (cy + kCardHeight < cards_top - 6.0f || cy > cards_top + viewport_h + 6.0f) {
            continue;
        }
        Gdiplus::RectF card_r(pad, cy, card_w, kCardHeight);
        zones_.push_back({ZoneKind::CardSelect, prof.id, theme::mirror_rect(card_r, client_w, rtl)});

        float btn_y = cy + 18.0f;
        float btn_h = 26.0f;
        Gdiplus::RectF r_del(pad + card_w - 14.0f - 48.0f, btn_y, 48.0f, btn_h);
        Gdiplus::RectF r_ren(r_del.X - 4.0f - 46.0f, btn_y, 46.0f, btn_h);
        Gdiplus::RectF r_sav(r_ren.X - 4.0f - 50.0f, btn_y, 50.0f, btn_h);
        Gdiplus::RectF r_usg(r_sav.X - 4.0f - 54.0f, btn_y, 54.0f, btn_h);

        zones_.push_back({ZoneKind::CardUsage, prof.id, theme::mirror_rect(r_usg, client_w, rtl)});
        zones_.push_back({ZoneKind::CardSave, prof.id, theme::mirror_rect(r_sav, client_w, rtl)});
        zones_.push_back({ZoneKind::CardRename, prof.id, theme::mirror_rect(r_ren, client_w, rtl)});
        zones_.push_back({ZoneKind::CardDelete, prof.id, theme::mirror_rect(r_del, client_w, rtl)});
    }

    // Bottom glass action pills
    float act_y = client_h - 118.0f;
    float switch_w = 186.0f;
    float add_w = 160.0f;
    Gdiplus::RectF r_switch(pad, act_y, switch_w, 44.0f);
    Gdiplus::RectF r_add(client_w - pad - add_w, act_y, add_w, 44.0f);
    zones_.push_back({ZoneKind::SwitchAccount, "", theme::mirror_rect(r_switch, client_w, rtl)});
    zones_.push_back({ZoneKind::AddAccount, "", theme::mirror_rect(r_add, client_w, rtl)});
}

void MainWindow::draw_rounded_button(Gdiplus::Graphics&, const Gdiplus::RectF&, const std::wstring&,
                                     const Gdiplus::Color&, const Gdiplus::Color&, const Gdiplus::Color&,
                                     float, float, bool, bool) {}

void MainWindow::paint(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int w = std::max(1, static_cast<int>(rc.right - rc.left));
    int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
    float fw = static_cast<float>(w);
    float fh = static_cast<float>(h);
    const bool rtl = i18n_.is_rtl();
    const float pad = 26.0f;

    rebuild_layout(fw, fh);

    Gdiplus::Bitmap backbuf(w, h, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(&backbuf);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    theme::draw_liquid_ambient_bg(g, fw, fh);

    Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
    Gdiplus::Font f_title(&ff, 12.8f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::Font f_card_title(&ff, 10.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::Font f_sub(&ff, 8.6f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
    Gdiplus::Font f_small(&ff, 8.2f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);

    Gdiplus::StringFormat sf_start;
    sf_start.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_start.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_start.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf_start.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                            (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));

    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (rtl) sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

    Gdiplus::StringFormat sf_wrap;
    sf_wrap.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_wrap.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (rtl) sf_wrap.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

    Gdiplus::SolidBrush br_primary(theme::TextPrimary());
    Gdiplus::SolidBrush br_secondary(theme::TextSecondary());
    Gdiplus::SolidBrush br_tertiary(theme::TextTertiary());

    // 1. Header + Minimal Orbital Mark
    {
        Gdiplus::RectF ico_r = theme::mirror_rect(Gdiplus::RectF(pad, 22.0f, 22.0f, 22.0f), fw, rtl);
        Gdiplus::Pen op(theme::TextPrimary(), 1.4f);
        g.DrawEllipse(&op, ico_r.X + 2.0f, ico_r.Y + 6.0f, 18.0f, 10.0f);
        g.DrawEllipse(&op, ico_r.X + 6.0f, ico_r.Y + 2.0f, 10.0f, 18.0f);
        Gdiplus::SolidBrush cdot(theme::AccentPrimary());
        g.FillEllipse(&cdot, ico_r.X + 9.0f, ico_r.Y + 9.0f, 4.0f, 4.0f);

        Gdiplus::RectF r_title = theme::mirror_rect(
            Gdiplus::RectF(pad + 28.0f, 18.0f, fw - pad * 2.0f - 486.0f, 32.0f), fw, rtl);
        g.DrawString(i18n_.trw("app_title").c_str(), -1, &f_title, r_title, &sf_start, &br_primary);
    }

    for (size_t idx = 0; idx < zones_.size(); ++idx) {
        const auto& z = zones_[idx];
        bool hov = (static_cast<int>(idx) == hovered_zone_idx_);
        if (z.kind == ZoneKind::History) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("history_btn"),
                                          false, false, hov, false, 8.2f, false, rtl);
        } else if (z.kind == ZoneKind::Analytics) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("analytics_btn"),
                                          false, false, hov, false, 8.2f, false, rtl);
        } else if (z.kind == ZoneKind::Checkpoints) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("checkpoints_btn"),
                                          false, false, hov, false, 8.3f, false, rtl);
        } else if (z.kind == ZoneKind::Help) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("help"),
                                          false, false, hov, false, 8.3f, false, rtl);
        } else if (z.kind == ZoneKind::ThemeToggle) {
            std::wstring th_lbl = theme::is_light()
                                      ? i18n_.trw("theme_to_dark")
                                      : i18n_.trw("theme_to_light");
            theme::draw_glass_pill_button(g, z.rect, th_lbl,
                                          false, false, hov, false, 8.4f, false, rtl);
        } else if (z.kind == ZoneKind::LangToggle) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("lang_toggle"),
                                          false, false, hov, false, 8.4f, false, rtl);
        } else if (z.kind == ZoneKind::Settings) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("settings"),
                                          false, false, hov, false, 8.4f, false, rtl);
        }
    }

    // Hairline divider beneath header
    {
        Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
        g.DrawLine(&dp, 0.0f, 64.0f, fw, 64.0f);
    }

    // 2. Centered Floating Glass Status Capsule
    {
        float cap_w = 256.0f;
        float cap_h = 34.0f;
        Gdiplus::RectF cap_r((fw - cap_w) * 0.5f, 82.0f, cap_w, cap_h);
        theme::draw_glass_panel(g, cap_r, 17.0f, false, false);

        float dot_x = rtl ? (cap_r.X + cap_r.Width - 24.0f) : (cap_r.X + 16.0f);
        if (antigravity_running_) {
            float pwave = 0.5f - 0.5f * std::cos(static_cast<float>(pulse_tick_) / 60.0f * 6.283185f);
            float halo_pad = 2.0f + pwave * 3.5f;
            BYTE halo_a = static_cast<BYTE>(95.0f * (1.0f - pwave * 0.7f));
            Gdiplus::Color sc = theme::StatusRunning();
            Gdiplus::SolidBrush halo_br(Gdiplus::Color(halo_a, sc.GetR(), sc.GetG(), sc.GetB()));
            g.FillEllipse(&halo_br, dot_x - halo_pad, cap_r.Y + 13.0f - halo_pad,
                          8.0f + halo_pad * 2.0f, 8.0f + halo_pad * 2.0f);
        }
        Gdiplus::SolidBrush dot_br(antigravity_running_ ? theme::StatusRunning() : theme::StatusStopped());
        g.FillEllipse(&dot_br, dot_x, cap_r.Y + 13.0f, 8.0f, 8.0f);

        std::wstring status_line = i18n_.trw("ide_label") + L"  ·  " +
                                   i18n_.trw(antigravity_running_ ? "status_running" : "status_stopped");
        Gdiplus::RectF txt_r(cap_r.X + 26.0f, cap_r.Y, cap_r.Width - 36.0f, cap_r.Height);
        g.DrawString(status_line.c_str(), -1, &f_sub, txt_r, &sf_center, &br_primary);
    }

    // 2b. Smart Account Recommendation Advisory Banner (when active account is freshly 0%)
    RecommendationResult rec = current_recommendation();
    bool show_rec_banner = (rec.status == RecommendationStatus::ExhaustedWithCandidate ||
                            rec.status == RecommendationStatus::ExhaustedNoCandidate);
    float search_y = show_rec_banner ? 202.0f : 128.0f;
    float cards_top = show_rec_banner ? 248.0f : kCardsTop;

    // 2c. Quick Search well + Smart Sort cycle button
    {
        float sort_w = 152.0f;
        Gdiplus::RectF sw_log(pad, search_y, (fw - pad * 2.0f) - sort_w - 8.0f, 32.0f);
        theme::draw_glass_well(g, theme::mirror_rect(sw_log, fw, rtl), 8.0f);

        std::wstring sort_lbl;
        switch (sort_mode_) {
            case ProfileSortMode::HealthiestFirst: sort_lbl = rtl ? L"مرتب‌سازی: سالم‌ترین" : L"Sort: Healthiest"; break;
            case ProfileSortMode::NameAZ:          sort_lbl = rtl ? L"مرتب‌سازی: نام (A-Z)" : L"Sort: Name (A-Z)"; break;
            case ProfileSortMode::RecentlySaved:   sort_lbl = rtl ? L"مرتب‌سازی: جدیدترین" : L"Sort: Recent"; break;
            case ProfileSortMode::ManualOrder:
            default:                               sort_lbl = rtl ? L"مرتب‌سازی: دستی" : L"Sort: Manual"; break;
        }
        for (size_t zi = 0; zi < zones_.size(); ++zi) {
            if (zones_[zi].kind == ZoneKind::SortToggle) {
                bool hov = (static_cast<int>(zi) == hovered_zone_idx_);
                theme::draw_glass_pill_button(g, zones_[zi].rect, sort_lbl,
                                              false, false, hov, false, 8.2f, false, rtl);
                break;
            }
        }
    }

    if (show_rec_banner) {
        Gdiplus::RectF ban_r(pad, 124.0f, fw - pad * 2.0f, 68.0f);
        theme::draw_glass_panel(g, ban_r, 18.0f, rec.has_recommendation(), false);

        // Colored accent rim for immediate visual clarity
        Gdiplus::GraphicsPath bp;
        theme::add_rounded_rect(bp, ban_r, 18.0f);
        Gdiplus::Pen bpen(rec.has_recommendation() ? theme::AccentPrimary() : theme::DangerText(), 1.2f);
        g.DrawPath(&bpen, &bp);

        float text_w = rec.has_recommendation() ? (ban_r.Width - 166.0f) : (ban_r.Width - 28.0f);
        Gdiplus::RectF t1 = theme::mirror_rect(Gdiplus::RectF(pad + 16.0f, 132.0f, text_w, 22.0f), fw, rtl);
        Gdiplus::RectF t2 = theme::mirror_rect(Gdiplus::RectF(pad + 16.0f, 155.0f, text_w, 30.0f), fw, rtl);

        std::wstring ban_title = rec.has_recommendation()
                                     ? utf8_to_wide(format_with_arg("rec_banner_title", rec.recommended_profile_label))
                                     : i18n_.trw("rec_no_cand_title");
        std::wstring ban_reason = utf8_to_wide(format_recommendation_reason(rec));

        Gdiplus::Font f_ban_title(&ff, 9.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
        Gdiplus::SolidBrush br_ban_title(rec.has_recommendation() ? theme::AccentPrimary() : theme::DangerText());
        g.DrawString(ban_title.c_str(), -1, &f_ban_title, t1, &sf_start, &br_ban_title);
        g.DrawString(ban_reason.c_str(), -1, &f_small, t2, &sf_wrap, &br_secondary);

        if (rec.has_recommendation()) {
            for (size_t idx = 0; idx < zones_.size(); ++idx) {
                if (zones_[idx].kind == ZoneKind::RecommendationSwitch) {
                    bool hov = (static_cast<int>(idx) == hovered_zone_idx_);
                    theme::draw_glass_pill_button(g, zones_[idx].rect, i18n_.trw("rec_btn_review_switch"),
                                                  true, false, hov, false, 8.6f, true, rtl);
                    break;
                }
            }
        }
    }

    // 3. Scrollable Liquid Glass Account Cards
    float viewport_h = fh - cards_top - kCardsBottomMargin;
    Gdiplus::RectF clip_r(pad - 6.0f, cards_top - 6.0f, fw - pad * 2.0f + 12.0f, viewport_h + 12.0f);
    g.SetClip(clip_r);

    refresh_cached_stores_if_needed();
    const CliAccountBindingStore& binding_store = cached_bindings_;
    const AccountPlanStore& plan_store = cached_plans_;
    float ease_anim = 1.0f - std::pow(1.0f - std::clamp(intro_anim_, 0.0f, 1.0f), 3.0f);

    const auto& profiles = engine_.config().profiles;
    if (visible_indices_.empty()) {
        std::wstring empty_msg = rtl
            ? L"اکانتی مطابق جست‌وجو پیدا نشد — Esc برای پاک کردن."
            : L"No matching accounts found — press Esc to clear.";
        Gdiplus::RectF er(pad, cards_top + 28.0f, fw - pad * 2.0f, 36.0f);
        g.DrawString(empty_msg.c_str(), -1, &f_sub, er, &sf_center, &br_secondary);
    }
    for (size_t pos = 0; pos < visible_indices_.size(); ++pos) {
        size_t i = visible_indices_[pos];
        if (i >= profiles.size()) continue;
        const auto& p = profiles[i];
        float cy = cards_top + static_cast<float>(pos) * (kCardHeight + kCardGap) - static_cast<float>(scroll_y_);
        if (cy + kCardHeight < cards_top - 6.0f || cy > cards_top + viewport_h + 6.0f) continue;

        bool is_sel = (p.id == selected_profile_id_);
        bool row_hov = (hovered_zone_idx_ >= 0 &&
                        static_cast<size_t>(hovered_zone_idx_) < zones_.size() &&
                        zones_[static_cast<size_t>(hovered_zone_idx_)].profile_id == p.id);

        Gdiplus::RectF card_r = theme::mirror_rect(Gdiplus::RectF(pad, cy, fw - pad * 2.0f, kCardHeight), fw, rtl);
        theme::draw_glass_panel(g, card_r, 20.0f, is_sel, row_hov);

        // 3D Luminous Glass Orb Avatar (Sapphire Blue or Sunset Orange)
        Gdiplus::RectF av_r = theme::mirror_rect(Gdiplus::RectF(pad + 18.0f, cy + 18.0f, 42.0f, 42.0f), fw, rtl);
        theme::draw_accent_glass_orb(g, av_r, localize_display_digits(std::to_wstring(i + 1), rtl), is_sel, rtl);

        // Account Name + Plan Tier Badge
        ResolvedAccountPlan plan_info = resolve_account_plan(plan_store.get_override(p.id), p.quota);
        std::wstring plan_badge = rtl ? plan_info.badge_fa : plan_info.badge_en;
        std::wstring title_line = utf8_to_wide(p.label);
        if (!plan_badge.empty()) {
            title_line += L"   [" + plan_badge + L"]";
        }
        Gdiplus::RectF lbl_r = theme::mirror_rect(
            Gdiplus::RectF(pad + 72.0f, cy + 16.0f, (fw - pad * 2.0f) - 294.0f, 22.0f), fw, rtl);
        g.DrawString(title_line.c_str(), -1, &f_card_title, lbl_r, &sf_start, &br_primary);

        // Subtitle: Note/email or saved timestamp + subtle active state
        bool is_ready = p.has_snapshot || engine_.config().switch_mode == SwitchMode::IsolatedDataDir;
        std::string bound_email = mask_email_for_display(binding_store.bound_email(p.id));
        std::wstring sub_w;
        if (!bound_email.empty()) {
            sub_w = utf8_to_wide(bound_email);
            if (!p.notes.empty()) {
                sub_w += L"  ·  " + utf8_to_wide(p.notes);
            }
        } else if (!p.notes.empty()) {
            sub_w = utf8_to_wide(p.notes);
        } else if (engine_.config().switch_mode == SwitchMode::IsolatedDataDir) {
            sub_w = i18n_.trw("hint_isolated");
        } else if (p.has_snapshot) {
            sub_w = utf8_to_wide(p.saved_at);
        } else {
            sub_w = i18n_.trw("hint_empty");
        }
        bool is_active = (p.id == active_profile_id_);
        if (is_active && is_ready) {
            sub_w = L"✓ " + i18n_.trw("state_active") + L"  ·  " + sub_w;
        } else if (rec.has_recommendation() && p.id == rec.recommended_profile_id) {
            sub_w = L"★ " + i18n_.trw("rec_card_tag") + L"  ·  " + sub_w;
        } else if (is_ready) {
            sub_w = i18n_.trw("state_saved") + L"  ·  " + sub_w;
        } else {
            sub_w = i18n_.trw("state_empty") + L"  ·  " + sub_w;
        }
        Gdiplus::RectF sub_r = theme::mirror_rect(
            Gdiplus::RectF(pad + 72.0f, cy + 40.0f, (fw - pad * 2.0f) - 294.0f, 19.0f), fw, rtl);
        g.DrawString(sub_w.c_str(), -1, &f_small, sub_r, &sf_start, &br_secondary);

        // Row 3: Separate Weekly & 5-Hour Quota Pills (Exhausted vs Stale vs Unknown vs Healthy)
        {
            int64_t now_ep = current_unix_epoch();
            auto assess = assess_account_quota(p, engine_.config().switch_mode, now_ep);
            bool wk_low = false, fh_low = false;
            classify_limit_warning(assess, 20, &wk_low, &fh_low);

            auto format_pill = [&](const std::wstring& name, const ProjectedBucketView& pv,
                                   BucketHealth bh, bool is_low, bool is_5h) -> std::wstring {
                if (bh == BucketHealth::Unknown) return name + L": " + i18n_.trw("usage_unknown");
                if (pv.reset_elapsed) {
                    return name + L": " + (rtl ? L"ریست شد · آماده همگام‌سازی" : L"Reset · Ready to Sync");
                }
                std::wstring out = name + L": " + format_percent_localized(pv.remaining_pct, rtl);
                if (bh == BucketHealth::Exhausted) {
                    out += L" · " + i18n_.trw("usage_exhausted");
                } else if (bh == BucketHealth::Stale) {
                    out += L" · " + i18n_.trw("usage_stale");
                } else if (is_5h && pv.remaining_pct >= 100) {
                    out += rtl ? L" · آماده (کامل)" : L" · Ready (Full)";
                } else {
                    if (is_low) out += L" · " + i18n_.trw("usage_low_limit");
                    if (!pv.reset_elapsed && pv.seconds_until_reset >= 0) {
                        std::wstring d = rtl ? format_duration_fa(pv.seconds_until_reset)
                                             : utf8_to_wide(format_duration_en(pv.seconds_until_reset));
                        out += L" · ~" + d;
                    }
                }
                return out;
            };

            Gdiplus::Font f_qp(&ff, 7.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            float pill_y = cy + 68.0f;
            float pill_h = 24.0f;
            float pill_w = ((fw - pad * 2.0f) - 44.0f) * 0.5f;

            auto draw_qpill = [&](float lx, const std::wstring& txt, int pct, BucketHealth bh, bool is_low) {
                Gdiplus::RectF pr = theme::mirror_rect(Gdiplus::RectF(lx, pill_y, pill_w, pill_h), fw, rtl);
                Gdiplus::GraphicsPath pp;
                theme::add_rounded_rect(pp, pr, 9.0f);

                Gdiplus::Color bg_col, rim, txt_col, gauge_col;
                if (bh == BucketHealth::Exhausted) {
                    bg_col    = theme::is_light() ? Gdiplus::Color(255, 254, 242, 242) : Gdiplus::Color(255, 41, 19, 24);
                    rim       = theme::is_light() ? Gdiplus::Color(255, 248, 113, 113) : Gdiplus::Color(255, 185, 28, 28);
                    txt_col   = theme::DangerText();
                    gauge_col = theme::DangerText();
                } else if (bh == BucketHealth::Stale || is_low) {
                    bg_col    = theme::is_light() ? Gdiplus::Color(255, 255, 251, 235) : Gdiplus::Color(255, 38, 30, 15);
                    rim       = theme::is_light() ? Gdiplus::Color(255, 245, 158, 11)  : Gdiplus::Color(255, 180, 83, 9);
                    txt_col   = theme::WarningText();
                    gauge_col = theme::WarningText();
                } else if (bh == BucketHealth::Unknown || pct < 0) {
                    bg_col    = theme::is_light() ? Gdiplus::Color(255, 241, 245, 249) : Gdiplus::Color(255, 27, 32, 41);
                    rim       = theme::is_light() ? Gdiplus::Color(255, 203, 213, 225) : Gdiplus::Color(255, 45, 53, 69);
                    txt_col   = theme::is_light() ? Gdiplus::Color(255, 100, 116, 139) : Gdiplus::Color(255, 139, 148, 166);
                    gauge_col = txt_col;
                } else {
                    // Healthy (>20%): crisp emerald semantic tint
                    bg_col    = theme::is_light() ? Gdiplus::Color(255, 236, 253, 245) : Gdiplus::Color(255, 13, 36, 29);
                    rim       = theme::is_light() ? Gdiplus::Color(255, 52, 211, 153)  : Gdiplus::Color(255, 16, 120, 84);
                    txt_col   = theme::is_light() ? Gdiplus::Color(255, 4, 120, 87)    : Gdiplus::Color(255, 52, 211, 153);
                    gauge_col = theme::StatusRunning();
                }

                Gdiplus::SolidBrush pbg(bg_col);
                g.FillPath(&pbg, &pp);
                Gdiplus::Pen ppen(rim, 1.0f);
                g.DrawPath(&ppen, &pp);

                float text_inset_l = 8.0f;
                float text_inset_r = 8.0f;
                if (pct >= 0) {
                    float ring_sz = 16.0f;
                    float rx = rtl ? (pr.X + pr.Width - ring_sz - 6.0f) : (pr.X + 6.0f);
                    theme::draw_mini_ring_gauge(g, Gdiplus::RectF(rx, pr.Y + 4.0f, ring_sz, ring_sz),
                                                pct, ease_anim, gauge_col);
                    if (rtl) text_inset_r = 26.0f;
                    else text_inset_l = 26.0f;
                }

                Gdiplus::SolidBrush ptb(txt_col);
                Gdiplus::RectF tr(pr.X + text_inset_l, pr.Y, pr.Width - text_inset_l - text_inset_r, pr.Height);
                g.DrawString(txt.c_str(), -1, &f_qp, tr, &sf_center, &ptb);

                // Crisp pixel-segmented micro-bar directly underneath each pill
                Gdiplus::RectF pbr(pr.X + 4.0f, pr.Y + pill_h + 4.5f, pr.Width - 8.0f, 4.5f);
                theme::draw_pixel_segmented_bar(g, pbr, pct, ease_anim, gauge_col, 14, rtl);
            };

            bool free_weekly_only = (assess.weekly_view.remaining_pct >= 0 &&
                                     assess.five_hour_view.remaining_pct < 0);
            std::wstring fh_txt = free_weekly_only
                ? (rtl ? L"پلن پایه · فقط هفتگی" : L"Starter Tier · Weekly Only")
                : format_pill(i18n_.trw("usage_5h"), assess.five_hour_view, assess.five_hour_health, fh_low, true);

            draw_qpill(pad + 18.0f,
                       format_pill(i18n_.trw("usage_weekly"), assess.weekly_view, assess.weekly_health, wk_low, false),
                       assess.weekly_view.remaining_pct, assess.weekly_health, wk_low);
            draw_qpill(pad + 18.0f + pill_w + 8.0f,
                       fh_txt,
                       assess.five_hour_view.remaining_pct, assess.five_hour_health, fh_low);
        }
    }

    // Quiet bubbly ghost pill actions on each card
    for (size_t idx = 0; idx < zones_.size(); ++idx) {
        const auto& z = zones_[idx];
        bool hov = (static_cast<int>(idx) == hovered_zone_idx_);
        if (z.kind == ZoneKind::CardUsage) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("usage_btn"),
                                          false, false, hov, true, 8.1f, hov, rtl);
        } else if (z.kind == ZoneKind::CardSave) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("save_session"),
                                          false, false, hov, true, 8.2f, hov, rtl);
        } else if (z.kind == ZoneKind::CardRename) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("rename"),
                                          false, false, hov, true, 8.2f, false, rtl);
        } else if (z.kind == ZoneKind::CardDelete) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("delete"),
                                          false, true, hov, true, 8.2f, false, rtl);
        }
    }

    g.ResetClip();

    // Hairline divider above footer
    {
        Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
        g.DrawLine(&dp, 0.0f, fh - 134.0f, fw, fh - 134.0f);
    }

    // 4. Primary Glossy Accent Pill + Secondary Frosted Glass Pill
    for (size_t idx = 0; idx < zones_.size(); ++idx) {
        const auto& z = zones_[idx];
        bool hov = (static_cast<int>(idx) == hovered_zone_idx_);
        if (z.kind == ZoneKind::SwitchAccount) {
            theme::draw_glass_pill_button(g, z.rect, i18n_.trw("switch_account"),
                                          true, false, hov, false, 10.0f, true, rtl);
        } else if (z.kind == ZoneKind::AddAccount) {
            std::wstring add_lbl = L"+  " + i18n_.trw("add_account");
            theme::draw_glass_pill_button(g, z.rect, add_lbl,
                                          false, false, hov, false, 9.4f, false, rtl);
        }
    }

    // 5. Status Footer
    Gdiplus::RectF foot_r(pad, fh - 58.0f, fw - pad * 2.0f, 38.0f);
    if (status_is_error_ || status_is_verify_) {
        theme::draw_glass_panel(g, foot_r, 16.0f, status_is_verify_, false);
    }
    Gdiplus::RectF ft_r(foot_r.X + (status_is_error_ || status_is_verify_ ? 14.0f : 4.0f),
                        foot_r.Y + 2.0f,
                        foot_r.Width - (status_is_error_ || status_is_verify_ ? 28.0f : 8.0f),
                        foot_r.Height - 4.0f);
    Gdiplus::SolidBrush ft_br(status_is_error_
                                  ? theme::DangerText()
                                  : (status_is_verify_ ? theme::AccentPrimary() : theme::TextTertiary()));
    std::string footer_msg = status_text_;
    if (agy_cli_missing_ && !status_is_error_ && !status_is_verify_ &&
        status_text_ == i18n_.tr("status_ready")) {
        footer_msg = rtl
            ? "نکته: agy CLI نصب نیست — برای همگام‌سازی خودکار سهمیه دستور نصب در «راهنما» را بزنید (کپی/پیست همیشه فعال است)."
            : "Tip: agy CLI not installed — see Help for the 1-line PowerShell install for live auto-sync (copy/paste always works).";
    }
    g.DrawString(utf8_to_wide(footer_msg).c_str(), -1, &f_small, ft_r, &sf_wrap, &ft_br);

    Gdiplus::Graphics screen(hdc);
    screen.DrawImage(&backbuf, 0, 0);
}

void MainWindow::on_open_history() {
    std::string msg;
    if (show_history_dialog(hwnd_, i18n_, engine_, msg)) {
        i18n_.set_code(engine_.config().language);
        theme::set_theme_code(engine_.config().theme);
        theme::apply_win11_glass_frame(hwnd_);
        if (edit_search_) {
            theme::apply_dark_control_theme(edit_search_);
            if (search_brush_) { DeleteObject(search_brush_); search_brush_ = nullptr; }
            search_brush_ = CreateSolidBrush(theme::CrSurfaceInput());
            InvalidateRect(edit_search_, nullptr, TRUE);
            UpdateWindow(edit_search_);
        }
        if (edit_search_) {
            theme::apply_dark_control_theme(edit_search_);
            if (search_brush_) { DeleteObject(search_brush_); search_brush_ = nullptr; }
            search_brush_ = CreateSolidBrush(theme::CrSurfaceInput());
            InvalidateRect(edit_search_, nullptr, TRUE);
            UpdateWindow(edit_search_);
        }
        update_window_chrome();
    }
    if (!msg.empty()) set_status(msg, false, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_open_analytics() {
    show_analytics_dialog(hwnd_, i18n_, engine_,
                          selected_profile_id_.empty() ? active_profile_id_ : selected_profile_id_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_open_checkpoints() {
    std::string active_lbl;
    if (const AccountProfile* cur = engine_.find_profile(active_profile_id_)) {
        active_lbl = cur->label;
    }
    std::string msg;
    show_checkpoints_dialog(hwnd_, i18n_, engine_.storage_root(),
                            active_profile_id_, active_lbl, msg);
    if (!msg.empty()) set_status(msg, false, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_open_help() {
    show_help_dialog(hwnd_, i18n_);
}

void MainWindow::on_toggle_theme() {
    std::string next_theme = theme::is_light() ? "dark_blue" : "light_orange";
    theme::set_theme_code(next_theme);
    engine_.config_mut().theme = next_theme;
    engine_.save_config();
    theme::apply_win11_glass_frame(hwnd_);
    if (edit_search_) {
        theme::apply_dark_control_theme(edit_search_);
        if (search_brush_) { DeleteObject(search_brush_); search_brush_ = nullptr; }
        search_brush_ = CreateSolidBrush(theme::CrSurfaceInput());
        InvalidateRect(edit_search_, nullptr, TRUE);
        UpdateWindow(edit_search_);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_toggle_language() {
    i18n_.lang = (i18n_.lang == Language::English) ? Language::Persian : Language::English;
    engine_.config_mut().language = i18n_.code();
    engine_.save_config();
    update_window_chrome();
    set_status(i18n_.tr("status_ready"));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_open_settings() {
    std::string msg;
    if (show_settings_dialog(hwnd_, i18n_, engine_, platform_, msg)) {
        AccountPlanStore pstore(engine_.storage_root() / "account_plans.json");
        pstore.load();
        int iv_min = pstore.auto_sync_interval_min();
        KillTimer(hwnd_, kAutoSyncTimerId);
        if (iv_min > 0) {
            SetTimer(hwnd_, kAutoSyncTimerId, static_cast<UINT>(iv_min) * 60000U, nullptr);
        }
        theme::set_theme_code(engine_.config().theme);
        theme::apply_win11_glass_frame(hwnd_);
        if (edit_search_) {
            theme::apply_dark_control_theme(edit_search_);
            if (search_brush_) { DeleteObject(search_brush_); search_brush_ = nullptr; }
            search_brush_ = CreateSolidBrush(theme::CrSurfaceInput());
            InvalidateRect(edit_search_, nullptr, TRUE);
            UpdateWindow(edit_search_);
        }
        if (!msg.empty()) set_status(msg, false, false);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::on_add_account() {
    std::string label, note;
    if (!show_profile_name_dialog(hwnd_, i18n_, i18n_.trw("dlg_add_title"), L"", L"", label, note)) {
        return;
    }
    auto res = engine_.add_profile(label, note);
    if (!res.ok) {
        set_status(res.code == "max_profiles" ? i18n_.tr("err_max_profiles") : res.message, true);
        return;
    }
    selected_profile_id_ = res.message;
    engine_.config_mut().last_selected_profile_id = selected_profile_id_;
    engine_.save_config();
    set_status(i18n_.tr("status_ready"));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_rename_account(const std::string& profile_id) {
    const AccountProfile* p = engine_.find_profile(profile_id);
    if (!p) return;
    std::string new_label, new_note;
    if (!show_profile_name_dialog(hwnd_, i18n_, i18n_.trw("dlg_rename_title"),
                                  utf8_to_wide(p->label), utf8_to_wide(p->notes),
                                  new_label, new_note)) {
        return;
    }
    auto res = engine_.rename_profile(profile_id, new_label, new_note);
    if (!res.ok) {
        set_status(res.message, true);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_delete_account(const std::string& profile_id) {
    const AccountProfile* p = engine_.find_profile(profile_id);
    if (!p) return;
    std::string msg = format_with_arg("confirm_delete_msg", p->label);
    int ans = MessageBoxW(hwnd_, utf8_to_wide(msg).c_str(),
                          i18n_.trw("confirm_delete_title").c_str(),
                          MB_YESNO | MB_ICONWARNING);
    if (ans != IDYES) return;

    engine_.delete_profile(profile_id);
    if (active_profile_id_ == profile_id) {
        active_profile_id_ = engine_.config().last_selected_profile_id;
    }
    selected_profile_id_ = active_profile_id_;
    set_status(i18n_.tr("status_ready"));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_open_usage(const std::string& profile_id) {
    std::string msg;
    if (show_usage_dialog(hwnd_, i18n_, profile_id, engine_, msg, &platform_, active_profile_id_)) {
        if (!msg.empty()) set_status(msg, false, false);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::on_save_current_session(const std::string& profile_id) {
    const AccountProfile* p = engine_.find_profile(profile_id);
    if (!p) return;

    if (platform_.is_antigravity_running()) {
        set_status(i18n_.tr("err_close_before_capture"), true);
        return;
    }

    auto res = engine_.capture_current_session(profile_id, false);
    if (!res.ok && res.code == "overwrite_confirm_required") {
        std::string msg = format_with_arg("confirm_overwrite_msg", p->label);
        int ans = MessageBoxW(hwnd_, utf8_to_wide(msg).c_str(),
                              i18n_.trw("confirm_overwrite_title").c_str(),
                              MB_YESNO | MB_ICONQUESTION);
        if (ans != IDYES) return;
        res = engine_.capture_current_session(profile_id, true);
    }

    if (res.ok) {
        active_profile_id_ = profile_id;
        selected_profile_id_ = profile_id;
        set_status(format_with_arg("status_saved_ok", p->label));
    } else {
        set_status(res.message, true);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_confirm_recommended_switch(const std::string& target_profile_id) {
    const AccountProfile* target = engine_.find_profile(target_profile_id);
    if (!target) return;
    std::string label = target->label;

    SwitchWorkflowCallbacks cb;
    cb.confirm_recommendation = [&](const RecommendationResult& rec) -> bool {
        std::string body = format_recommendation_reason(rec) + "\n\n" +
                           format_with_arg("confirm_rec_switch_prompt", rec.recommended_profile_label);
        int ans = MessageBoxW(hwnd_,
                              utf8_to_wide(body).c_str(),
                              i18n_.trw("confirm_rec_switch_title").c_str(),
                              MB_YESNO | MB_ICONQUESTION);
        return ans == IDYES;
    };
    cb.ask_preswitch = [&](const std::string& tgt_lbl) -> PreSwitchChoice {
        std::string cur_lbl;
        if (const AccountProfile* cur = engine_.find_profile(active_profile_id_)) {
            cur_lbl = cur->label;
        }
        return show_pre_switch_choice_dialog(hwnd_, i18n_, cur_lbl, tgt_lbl, antigravity_running_);
    };
    cb.create_checkpoint = [&](const std::string& cur_id, const std::string& cur_lbl, std::string& out_msg) -> bool {
        return show_create_checkpoint_dialog(hwnd_, i18n_, engine_.storage_root(),
                                             cur_id, cur_lbl, true, out_msg);
    };
    cb.on_progress = [&](const std::string& stage_key) {
        set_status(i18n_.tr(stage_key), false, false);
        UpdateWindow(hwnd_);
    };

    busy_ = true;
    SwitchWorkflowOutcome out = run_safe_switch_workflow(
        engine_, active_profile_id_, target_profile_id, true, current_unix_epoch(), cb);
    busy_ = false;
    refresh_running_status();

    {
        std::string prev_id = active_profile_id_;
        std::string prev_lbl;
        if (const AccountProfile* cur = engine_.find_profile(prev_id)) prev_lbl = cur->label;
        SwitchHistoryStore hs(engine_.storage_root() / "history.json");
        hs.load();
        SwitchHistoryEntry ev;
        ev.from_profile_id = prev_id;
        ev.from_label = prev_lbl;
        ev.to_profile_id = target_profile_id;
        ev.to_label = label;
        ev.trigger = "recommendation";
        ev.checkpoint_created = out.checkpoint_saved;
        ev.outcome = out.switched ? "switched" : (out.cancelled ? "cancelled" : (out.status_code == "checkpoint_failed" ? "checkpoint_failed" : "failed"));
        ev.note = out.status_code;
        hs.record_event(std::move(ev));
    }
    active_profile_id_ = out.active_profile_id;
    if (out.switched) {
        selected_profile_id_ = out.active_profile_id;
        set_status(format_with_arg("status_switched_verify", label), false, true);
    } else if (out.cancelled) {
        // Zero changes made; keep UI clean.
    } else if (out.status_code == "checkpoint_failed") {
        set_status(out.status_message.empty() ? i18n_.tr("chk_switch_aborted") : out.status_message, true);
    } else if (out.status_code == "profile_empty") {
        set_status(format_with_arg("err_profile_empty", label), true);
    } else if (out.status_code == "exe_missing") {
        set_status(i18n_.tr("err_exe_missing"), true);
    } else if (out.status_code == "close_failed") {
        set_status(i18n_.tr("err_running_close"), true);
    } else if (out.status_code == "validation_failed") {
        set_status(i18n_.tr("err_validation_failed"), true);
    } else if (out.status_code == "switch_rolled_back") {
        set_status(i18n_.tr("err_switch_rolled_back"), true);
    } else {
        set_status(out.status_message.empty() ? i18n_.tr("err_switch_failed") : out.status_message, true);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_switch_account(const std::string& profile_id) {
    const AccountProfile* p = engine_.find_profile(profile_id);
    if (!p) return;
    std::string label = p->label;

    std::filesystem::path ag_user_dir = std::filesystem::u8path(engine_.config().antigravity_data_dir) / "User";
    LiveHandoffPreview live_pv = scan_live_handoff_preview(ag_user_dir, engine_.storage_root());
    std::string quick_handoff_note;
    SwitchWorkflowCallbacks cb;
    cb.ask_preswitch = [&](const std::string& tgt_lbl) -> PreSwitchChoice {
        std::string cur_lbl;
        if (const AccountProfile* cur = engine_.find_profile(active_profile_id_)) {
            cur_lbl = cur->label;
        }
        return show_pre_switch_choice_dialog(hwnd_, i18n_, cur_lbl, tgt_lbl, antigravity_running_,
                                             &quick_handoff_note, &live_pv);
    };
    cb.create_checkpoint = [&](const std::string& cur_id, const std::string& cur_lbl, std::string& out_msg) -> bool {
        return perform_instant_smart_handoff(hwnd_, i18n_, ag_user_dir,
                                             engine_.storage_root(), cur_id, cur_lbl, label,
                                             quick_handoff_note, live_pv, out_msg);
    };
    cb.on_progress = [&](const std::string& stage_key) {
        set_status(i18n_.tr(stage_key), false, false);
        UpdateWindow(hwnd_);
    };

    busy_ = true;
    SwitchWorkflowOutcome out = run_safe_switch_workflow(
        engine_, active_profile_id_, profile_id, false, current_unix_epoch(), cb);
    busy_ = false;
    refresh_running_status();

    {
        std::string prev_id = active_profile_id_;
        std::string prev_lbl;
        if (const AccountProfile* cur = engine_.find_profile(prev_id)) prev_lbl = cur->label;
        SwitchHistoryStore hs(engine_.storage_root() / "history.json");
        hs.load();
        SwitchHistoryEntry ev;
        ev.from_profile_id = prev_id;
        ev.from_label = prev_lbl;
        ev.to_profile_id = profile_id;
        ev.to_label = label;
        ev.trigger = "manual";
        ev.checkpoint_created = out.checkpoint_saved;
        ev.outcome = out.switched ? "switched" : (out.cancelled ? "cancelled" : (out.status_code == "checkpoint_failed" ? "checkpoint_failed" : "failed"));
        ev.note = out.status_code;
        hs.record_event(std::move(ev));
    }
    active_profile_id_ = out.active_profile_id;
    if (out.switched) {
        selected_profile_id_ = out.active_profile_id;
        set_status(format_with_arg("status_switched_verify", label), false, true);
    } else if (out.cancelled) {
        // Cancel makes zero changes.
    } else if (out.status_code == "checkpoint_failed") {
        set_status(out.status_message.empty() ? i18n_.tr("chk_switch_aborted") : out.status_message, true);
    } else if (out.status_code == "profile_empty") {
        set_status(format_with_arg("err_profile_empty", label), true);
    } else if (out.status_code == "exe_missing") {
        set_status(i18n_.tr("err_exe_missing"), true);
    } else if (out.status_code == "close_failed") {
        set_status(i18n_.tr("err_running_close"), true);
    } else if (out.status_code == "validation_failed") {
        set_status(i18n_.tr("err_validation_failed"), true);
    } else if (out.status_code == "switch_rolled_back") {
        set_status(i18n_.tr("err_switch_rolled_back"), true);
    } else {
        set_status(out.status_message.empty() ? i18n_.tr("err_switch_failed") : out.status_message, true);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

} // namespace aqs
