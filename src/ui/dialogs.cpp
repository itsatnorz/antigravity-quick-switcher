#include "dialogs.hpp"
#include "dialog_helpers.hpp"
#include "theme.hpp"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <algorithm>
#include <string>
#include <vector>

namespace aqs {

namespace dlg_detail {

HFONT create_ui_font(int pt, bool bold, bool rtl) {
    HDC hdc = GetDC(nullptr);
    int log_y = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(nullptr, hdc);
    return CreateFontW(
        -MulDiv(pt, log_y, 72),
        0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, theme::ui_font_family_name(rtl));
}

std::wstring browse_for_exe(HWND owner, const std::wstring& initial) {
    wchar_t buf[MAX_PATH * 2] = {};
    if (!initial.empty() && initial.size() < MAX_PATH * 2 - 1) {
        wcsncpy(buf, initial.c_str(), MAX_PATH * 2 - 1);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) return std::wstring(buf);
    return L"";
}

std::wstring browse_for_folder(HWND owner) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return L"";
    wchar_t path[MAX_PATH] = {};
    std::wstring result;
    if (SHGetPathFromIDListW(pidl, path)) result = path;
    CoTaskMemFree(pidl);
    return result;
}

bool hit_rect(const Gdiplus::RectF& r, float x, float y) {
    return x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height;
}

void run_modal_loop(HWND parent, HWND dlg, bool& done_flag) {
    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG m{};
    while (!done_flag) {
        BOOL gm = GetMessageW(&m, nullptr, 0, 0);
        if (gm == 0) {
            PostQuitMessage(static_cast<int>(m.wParam));
            break;
        }
        if (gm < 0) break;
        if (!IsDialogMessageW(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }

    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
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

std::wstring get_win_documents_dir() {
    PWSTR p = nullptr;
    std::wstring res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p)) && p) {
        res = p;
        CoTaskMemFree(p);
        return res;
    }
    return get_win_user_home_dir().wstring();
}

} // namespace dlg_detail

using dlg_detail::create_ui_font;
using dlg_detail::hit_rect;
using dlg_detail::run_modal_loop;

namespace {

// ---------- Liquid Glass 4.1 New / Edit Account Dialog (True RTL + Dual Theme) ----------

struct NameDlgState {
    const I18n* i18n = nullptr;
    std::wstring initial_name;
    std::wstring initial_note;
    std::string result_name;
    std::string result_note;
    bool accepted = false;
    bool done = false;

    HWND edit_name = nullptr;
    HWND edit_note = nullptr;
    HFONT font = nullptr;
    HBRUSH input_brush = nullptr;

    Gdiplus::RectF r_ok{};
    Gdiplus::RectF r_cancel{};
    int hovered = 0;
};

LRESULT CALLBACK name_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<NameDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<NameDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);

            RECT rc{};
            GetClientRect(hwnd, &rc);
            float fw = static_cast<float>(std::max(1L, rc.right - rc.left));
            bool rtl = st->i18n->is_rtl();

            st->font = create_ui_font(9, false, st->i18n ? st->i18n->is_rtl() : false);
            st->input_brush = CreateSolidBrush(theme::CrSurfaceInput());

            DWORD align_style = rtl ? ES_RIGHT : ES_LEFT;
            int edit_x = 36;
            int edit_w = static_cast<int>(fw) - 72;

            HINSTANCE hi = GetModuleHandleW(nullptr);
            st->edit_name = CreateWindowExW(
                0, L"EDIT", st->initial_name.c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | align_style,
                edit_x, 50, edit_w, 20, hwnd, reinterpret_cast<HMENU>(1001), hi, nullptr);
            SendMessageW(st->edit_name, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->edit_note = CreateWindowExW(
                0, L"EDIT", st->initial_note.c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | align_style,
                edit_x, 118, edit_w, 20, hwnd, reinterpret_cast<HMENU>(1004), hi, nullptr);
            SendMessageW(st->edit_note, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->r_ok     = theme::mirror_rect(Gdiplus::RectF(fw - 22.0f - 102.0f - 10.0f - 102.0f, 168.0f, 102.0f, 36.0f), fw, rtl);
            st->r_cancel = theme::mirror_rect(Gdiplus::RectF(fw - 22.0f - 102.0f, 168.0f, 102.0f, 36.0f), fw, rtl);

            SetFocus(st->edit_name);
            SendMessageW(st->edit_name, EM_SETSEL, 0, -1);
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

            Gdiplus::Bitmap bmp(w, h, PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&bmp);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
            theme::draw_liquid_ambient_bg(g, fw, fh);

            Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
            Gdiplus::Font flbl(&ff, 8.8f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::SolidBrush br_lbl(theme::TextSecondary());
            Gdiplus::StringFormat sf;
            sf.SetAlignment(Gdiplus::StringAlignmentNear);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            g.DrawString(st->i18n->trw("dlg_profile_name").c_str(), -1, &flbl,
                         Gdiplus::RectF(26.0f, 18.0f, fw - 52.0f, 20.0f), &sf, &br_lbl);
            theme::draw_glass_well(g, Gdiplus::RectF(22.0f, 42.0f, fw - 44.0f, 36.0f), 17.0f);

            g.DrawString(st->i18n->trw("dlg_profile_note").c_str(), -1, &flbl,
                         Gdiplus::RectF(26.0f, 86.0f, fw - 52.0f, 20.0f), &sf, &br_lbl);
            theme::draw_glass_well(g, Gdiplus::RectF(22.0f, 110.0f, fw - 44.0f, 36.0f), 17.0f);

            theme::draw_glass_pill_button(g, st->r_ok, st->i18n->trw("dlg_ok"),
                                          true, false, st->hovered == 1, false, 9.2f, true, rtl);
            theme::draw_glass_pill_button(g, st->r_cancel, st->i18n->trw("dlg_cancel"),
                                          false, false, st->hovered == 2, false, 9.2f, false, rtl);

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int h = hit_rect(st->r_ok, mx, my) ? 1 : (hit_rect(st->r_cancel, mx, my) ? 2 : 0);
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
            if (hit_rect(st->r_ok, mx, my)) {
                SendMessageW(hwnd, WM_COMMAND, IDOK, 0);
            } else if (hit_rect(st->r_cancel, mx, my)) {
                SendMessageW(hwnd, WM_COMMAND, IDCANCEL, 0);
            }
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, theme::CrTextPrimary());
            SetBkColor(hdc, theme::CrSurfaceInput());
            return reinterpret_cast<LRESULT>(st->input_brush);
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == IDOK) {
                wchar_t buf[256] = {};
                GetWindowTextW(st->edit_name, buf, 255);
                st->result_name = wide_to_utf8(buf);
                wchar_t nbuf[256] = {};
                GetWindowTextW(st->edit_note, nbuf, 255);
                st->result_note = wide_to_utf8(nbuf);
                st->accepted = true;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL) {
                st->accepted = false;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (st->font) DeleteObject(st->font);
            if (st->input_brush) DeleteObject(st->input_brush);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}


} // namespace

bool show_profile_name_dialog(HWND parent,
                              const I18n& i18n,
                              const std::wstring& title,
                              const std::wstring& initial_name,
                              const std::wstring& initial_note,
                              std::string& out_utf8_name,
                              std::string& out_utf8_note) {
    static bool registered = false;
    const wchar_t* cls = L"AQS41NameDialogClass";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = name_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    NameDlgState st;
    st.i18n = &i18n;
    st.initial_name = initial_name;
    st.initial_note = initial_note;

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 424, h = 258;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    // Never use WS_EX_LAYOUTRTL with GDI+ offscreen bitmaps (causes child EDIT / bitmap mismatch).
    // All RTL mirroring is handled cleanly via theme::mirror_rect().
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, title.c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return false;

    run_modal_loop(parent, dlg, st.done);
    if (st.accepted) {
        out_utf8_name = st.result_name;
        out_utf8_note = st.result_note;
        return true;
    }
    return false;
}


// ---------- Modern 6-Step Interactive Visual Guide Tour (Nano Banana 3 RCDATA 311..316) ----------

constexpr UINT_PTR TIMER_HELP_ANIM = 5021;
constexpr int kGuideStepCount = 8;

struct GuideStep {
    std::wstring tab_label;
    std::wstring badge_text;
    std::wstring title;
    std::wstring bullets[3];
    std::wstring pro_tip;
};

static std::vector<GuideStep> build_guide_steps(bool rtl) {
    if (rtl) {
        return {
            {L"۱ جستجو", L"گام ۱ از ۸",
             L"جستجوی هوشمند اکانت‌ها و پاکسازی فوری با Esc",
             {
                 L"در نوار جستجوی بالا کافی است چند حرف کوتاه مثل ac2 یا نام پلن (pro) را تایپ کنید.",
                 L"فیلتر هم‌زمان عمل می‌کند و حتی با غلط املایی کوچک، اکانت درست را بالا می‌آورد.",
                 L"هر وقت خواستید لیست کامل برگردد، فقط یک بار کلید Esc را بزنید تا جستجو پاک شود."
             },
             L"نکته: با Ctrl+Alt+S از هر جای ویندوز سوییچر را باز کنید و همان لحظه تایپ کنید."},
            {L"۲ سوییچ", L"گام ۲ از ۸",
             L"راه‌اندازی یک‌باره و جابه‌جایی اتمیک و بدون خطا",
             {
                 L"فقط یک بار برای هر اکانت: در IDE وارد شوید، آن را ببندید و روی کارت دکمه «ذخیره» را بزنید.",
                 L"از آن به بعد با دابل‌کلیک روی کارت (یا کلید Ctrl+Alt+S)، سوییچ کاملاً خودکار و امن انجام می‌شود.",
                 L"پیش از هر تغییر، پشتیبان اتمیک گرفته می‌شود تا در صورت خطا، حساب قبلی سالم برگردد."
             },
             L"نکته: کلید میانبر سراسری Ctrl+Alt+S در هر برنامه‌ای روی ویندوز ۱۱ کار می‌کند."},
            {L"۳ سهمیه", L"گام ۳ از ۸",
             L"پایش زنده سهمیه (~۱۵ ثانیه پس از تسک) و انتخاب پلن",
             {
                 L"الگوریتم Adaptive Fast Sync تغییر فایل IDE را فقط‌خواندنی تشخیص داده و ~۱۵ ثانیه بعد سهمیه را به‌روز می‌کند.",
                 L"سهمیه هفتگی و ۵ ساعته جداگانه نمایش داده می‌شوند و اکانت رایگان با برچسب «پلن پایه» مشخص است.",
                 L"در پنجره «مصرف» می‌توانید پلن هر اکانت (رایگان، پرو، پرو اشتراکی، اولترا) را دقیق تنظیم کنید."
             },
             L"نصب agy در PowerShell: irm https://antigravity.google/cli/install.ps1 | iex (بدون آن هم کپی/پیست فعال است)."},
            {L"۴ انتقال", L"گام ۴ از ۸",
             L"انتقال هوشمند پروژه وقتی سهمیه تمام شد + آرشیو «تسک‌ها»",
             {
                 L"کدهای شما روی دیسک دست‌نخورده می‌مانند؛ پیش از سوییچ، پروژه و فایل‌های تغییریافته زنده اسکن می‌شوند.",
                 L"پرامپت آماده ادامه کار خودکار در کلیپ‌بورد کپی و در بخش «تسک‌ها» (چک‌پوینت‌ها) هم بایگانی می‌شود.",
                 L"پرامپت به چت IDE تزریق نمی‌شود؛ فقط در کلیپ‌بورد کپی می‌شود تا در اکانت جدید با Ctrl+V جای‌گذاری کنید."
             },
             L"نکته: از دکمه «تسک‌ها» در نوار بالا هر زمان می‌توانید تاریخچه چک‌پوینت‌ها را ببینید و کپی کنید."},
            {L"۵ گیت", L"گام ۵ از ۸",
             L"فعال‌سازی Git محلی با ۱ کلیک (بدون نیاز به GitHub و ترمینال)",
             {
                 L"اگر پوشه پروژه هنوز Git نداشته باشد، درست داخل پنجره سوییچ دکمه «فعال‌سازی Git (۱ کلیک)» ظاهر می‌شود.",
                 L"به‌طور خودکار .gitignore (مثل node_modules و dist) و نقطه شروع ساخته می‌شود تا هرگز هشدار 10K در IDE نبینید.",
                 L"حتی اگر Git فعال نباشد، سوییچر به‌طور پیش‌فرض ۵ فایل اخیر ویرایش‌شده پروژه را خودکار تشخیص می‌دهد."
             },
             L"نکته: Git محلی ۱۰۰٪ آفلاین روی سیستم خودتان است و هیچ کدی به اینترنت ارسال نمی‌کند."},
            {L"۶ اکستنشن", L"گام ۶ از ۸",
             L"اکستنشن نوار وضعیت IDE و دکمه Resume Ready (Ctrl+V)",
             {
                 L"نصب‌کننده ویندوز اکستنشن نوار پایین Antigravity IDE را به‌طور خودکار ثبت و فعال می‌کند.",
                 L"رنگ نوار وضعیت زنده تغییر می‌کند: عادی در حالت سالم، نارنجی زیر ۲۰٪ و قرمز در ۰٪.",
                 L"پس از انتقال هوشمند، نشانگر سبز Resume Ready (Ctrl+V) ظاهر می‌شود و با کلیک روی آن خلاصه کار را می‌بینید."
             },
             L"نکته: با کلیک روی نوار وضعیت پایین IDE می‌توانید بدون ترک ادیتور بین اکانت‌ها سوییچ کنید."},
            {L"۷ امنیت", L"گام ۷ از ۸",
             L"اجرای محلی بدون ارسال داده و بدون پچ کردن باینری IDE",
             {
                 L"فایل‌های نشست محلی (state.vscdb، Cookies) و اعتبارنامه ویندوز را بدون رمزگشایی توکن جابه‌جا می‌کند؛ پیش از بازیابی هدر SQLite و CRC32 بررسی می‌شود.",
                 L"ایمیل‌ها به‌صورت ایمن و قابل تفکیک (مثل ata****sa@gmail.com) در برنامه و IDE نمایش داده می‌شوند.",
                 L"باینری دسکتاپ کاملاً آفلاین است (بدون کلاینت HTTP) و فایل SHA256SUMS.txt برای هر انتشار منتشر می‌شود."
             },
             L"نکته: از بخش تنظیمات > پاک‌سازی قدیمی می‌توانید ۵ پشتیبان اخیر را نگه دارید و بقیه را پاک کنید."},
            {L"۸ آمار", L"گام ۸ از ۸",
             L"نمودار زنده مصرف، دایره‌های سهمیه و مدیریت پشتیبان‌ها",
             {
                 L"در بخش «آمار» سهمیه هفتگی و ۵ ساعته هر حساب با نمودار دایره‌ای زنده و خط پیکسلی نمایش داده می‌شود.",
                 L"هر بار سهمیه به‌روز شود، نقطه جدید بلافاصله روی نمودار ثبت و روند مصرف محاسبه می‌شود.",
                 L"در «تنظیمات» می‌توانید بین جایگزینی امن نشست یا پروفایل مجزا انتخاب کرده و پشتیبان‌ها را مدیریت کنید."
             },
             L"نکته: روی هر ردیف در جدول «آمار» کلیک کنید تا نمودار دایره‌ای و خطی همان اکانت زنده اجرا شود."}
        };
    }
    return {
        {L"1 Search", L"Step 1 of 8",
         L"Instant Smart Search & 1-Tap Esc Reset",
         {
             L"Type any short query like ac2, plan name (pro), or note snippet in the top bar to filter instantly.",
             L"Fuzzy matching ranks the closest account right away even with small typos.",
             L"Press Esc anytime to clear the search filter and restore your full account list."
         },
         L"Pro Tip: Press Ctrl+Alt+S from any Windows 11 app to pop up the switcher and type immediately."},
        {L"2 Switch", L"Step 2 of 8",
         L"One-Time Capture & Atomic 1-Click Switching",
         {
             L"Once per account: sign in to Antigravity IDE, close IDE completely, and click Save on that card.",
             L"Afterward, double-click any card (or press Ctrl+Alt+S) for automatic, atomic profile switching.",
             L"An automatic safety backup is created before every switch so your previous state can never break."
         },
         L"Pro Tip: Global hotkey Ctrl+Alt+S brings up the switcher from any Windows 11 desktop or app."},
        {L"3 Quotas", L"Step 3 of 8",
         L"Activity-Aware Quota Sync (~15s) & Plan Tiers",
         {
             L"Adaptive Fast Sync watches read-only IDE file activity and refreshes quotas via agy CLI ~15s after a task.",
             L"Weekly and 5-hour buckets stay separate, with clear 'Starter · Weekly Only' labels for free accounts.",
             L"Inside Usage, pick or auto-detect each account's plan (Free, Pro, Shared Pro, Ultra)."
         },
         L"Install agy (PowerShell): irm https://antigravity.google/cli/install.ps1 | iex (copy/paste also always works)."},
        {L"4 Handoff", L"Step 4 of 8",
         L"Smart Handoff at 0% + Saved Checkpoints Archive",
         {
             L"Your code stays untouched on disk; before switching, your active project & changed files are live-scanned.",
             L"A structured Resume Prompt is copied to your clipboard AND archived in the Tasks (Checkpoints) window.",
             L"We never inject into IDE chat — the Resume Prompt copies to your clipboard so you simply press Ctrl+V."
         },
         L"Pro Tip: Click 'Tasks' in the top bar anytime to browse, search, or re-copy saved handoff checkpoints."},
        {L"5 Git", L"Step 5 of 8",
         L"1-Click Local Git Activation (Zero GitHub or Terminal)",
         {
             L"If a project folder isn't a Git repo yet, a direct 'Enable Git (1-Click)' button appears right in the switch dialog.",
             L"Automatically creates a smart .gitignore (node_modules, dist, build) & baseline commit so IDE never warns about 10K files.",
             L"Even without Git, Smart Handoff automatically detects your 5 most recently edited files out of the box."
         },
         L"Pro Tip: Local Git stays 100% offline on your machine and never uploads your code anywhere."},
        {L"6 IDE Bar", L"Step 6 of 8",
         L"Live IDE Status Bar & 'Resume Ready (Ctrl+V)' Pill",
         {
             L"The Windows installer automatically registers the companion status bar extension in Antigravity IDE.",
             L"Status colors adapt live: normal when healthy, amber under 20%, and red at 0% exhausted.",
             L"After a Smart Handoff, a green 'Resume Ready (Ctrl+V)' badge appears — click it to inspect your summary."
         },
         L"Pro Tip: Click the bottom-right status pill inside Antigravity IDE to switch accounts directly."},
        {L"7 Security", L"Step 7 of 8",
         L"Local-First Offline Architecture & Rollback Safety",
         {
             L"Copies/restores local session files (state.vscdb, Cookies) & Windows Credential entries without parsing tokens; verifies SQLite header & CRC32.",
             L"Emails are length-distinct masked (e.g. ata****sa@gmail.com) across both desktop app and IDE extension.",
             L"The desktop binary is strictly offline (no HTTP client linked), with SHA256SUMS.txt published for every release."
         },
         L"Pro Tip: Use Settings > Prune Old to keep your 5 newest auto-snapshots plus all manual backups."},
        {L"8 Stats", L"Step 8 of 8",
         L"Live Donut Gauges, Pixel Usage Chart & Smart Backups",
         {
             L"Analytics visualizes each account's Weekly & 5-Hour quotas with live animated donuts and a pixel-stepped chart.",
             L"Every automatic quota sync immediately plots a new data point so usage drops appear in real time.",
             L"In Settings, switch between Safe Session Swap or Isolated Profiles and prune old snapshots in 1 click."
         },
         L"Pro Tip: Click any account row in Analytics to smoothly animate its live quota chart and trend."}
    };
}

static float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
static float smoothstep(float a, float b, float x) {
    float t = clamp01((x - a) / std::max(0.0001f, b - a));
    return t * t * (3.0f - 2.0f * t);
}

// Draws a crisp rounded glass box helper for live animated demos
static void anim_glass_box(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float rad,
                           Gdiplus::Color fill, Gdiplus::Color rim, float rim_w = 1.1f) {
    Gdiplus::GraphicsPath p;
    theme::add_rounded_rect(p, r, rad);
    Gdiplus::SolidBrush br(fill);
    g.FillPath(&br, &p);
    Gdiplus::Pen pn(rim, rim_w);
    g.DrawPath(&pn, &p);
}

// Draws a sleek animated keyboard keycap that visibly depresses when press (0..1) > 0
static void anim_keycap(Gdiplus::Graphics& g, const Gdiplus::RectF& base, const std::wstring& label,
                        Gdiplus::Font& font, float press, Gdiplus::Color accent) {
    Gdiplus::RectF r = base;
    r.Y += press * 3.0f;
    // Shadow under keycap
    if (press < 0.85f) {
        Gdiplus::RectF sh = base;
        sh.Y += 3.5f;
        anim_glass_box(g, sh, 8.0f, Gdiplus::Color(110, 0, 0, 0), Gdiplus::Color(0, 0, 0, 0), 0.0f);
    }
    Gdiplus::Color fill = press > 0.25f
        ? Gdiplus::Color(235, accent.GetR(), accent.GetG(), accent.GetB())
        : Gdiplus::Color(255, 34, 42, 58);
    Gdiplus::Color rim = press > 0.25f
        ? Gdiplus::Color(255, 255, 255, 255)
        : Gdiplus::Color(140, 148, 163, 184);
    anim_glass_box(g, r, 8.0f, fill, rim, press > 0.25f ? 1.5f : 1.0f);

    if (press > 0.2f) {
        float expand = press * 14.0f;
        Gdiplus::RectF rip(r.X - expand * 0.5f, r.Y - expand * 0.5f, r.Width + expand, r.Height + expand);
        BYTE a = static_cast<BYTE>(150.0f * (1.0f - press * 0.8f));
        Gdiplus::GraphicsPath rp;
        theme::add_rounded_rect(rp, rip, 10.0f);
        Gdiplus::Pen rpn(Gdiplus::Color(a, accent.GetR(), accent.GetG(), accent.GetB()), 1.8f);
        g.DrawPath(&rpn, &rp);
    }

    Gdiplus::SolidBrush tbr(Gdiplus::Color(255, 248, 250, 252));
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(label.c_str(), -1, &font, r, &sf, &tbr);
}

// Draws ONLY the currently active step's live looping interactive UI animation (t in 0..1)
static void draw_live_step_animation(Gdiplus::Graphics& g, const Gdiplus::RectF& stage,
                                     int step, float t, bool rtl,
                                     Gdiplus::FontFamily& ff) {
    // Rich dark midnight glass backdrop with subtle ambient radial glow
    {
        Gdiplus::LinearGradientBrush bg(
            Gdiplus::PointF(stage.X, stage.Y), Gdiplus::PointF(stage.X, stage.GetBottom()),
            Gdiplus::Color(255, 13, 18, 29), Gdiplus::Color(255, 19, 26, 40));
        g.FillRectangle(&bg, stage);

        // Subtle animated accent ambient glow behind demo
        float gx = stage.X + stage.Width * (0.25f + 0.5f * (0.5f + 0.5f * std::sin(t * 6.28318f)));
        Gdiplus::GraphicsPath gp;
        gp.AddEllipse(gx - 180.0f, stage.Y - 40.0f, 360.0f, 220.0f);
        Gdiplus::PathGradientBrush pgb(&gp);
        Gdiplus::Color acc = theme::AccentPrimary();
        pgb.SetCenterColor(Gdiplus::Color(36, acc.GetR(), acc.GetG(), acc.GetB()));
        Gdiplus::Color surr(0, acc.GetR(), acc.GetG(), acc.GetB());
        INT cnt = 1;
        pgb.SetSurroundColors(&surr, &cnt);
        g.FillPath(&pgb, &gp);

        // Subtle dot grid for modern SaaS demo feel
        Gdiplus::SolidBrush dot_br(Gdiplus::Color(28, 148, 163, 184));
        for (float dy = stage.Y + 22.0f; dy < stage.GetBottom() - 16.0f; dy += 28.0f) {
            for (float dx = stage.X + 26.0f; dx < stage.GetRight() - 20.0f; dx += 34.0f) {
                g.FillEllipse(&dot_br, dx, dy, 2.0f, 2.0f);
            }
        }
    }

    Gdiplus::Font f_big(&ff, 11.2f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::Font f_med(&ff, 9.2f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::Font f_sm(&ff, 8.2f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
    Gdiplus::Font f_xs(&ff, 7.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);

    Gdiplus::Color acc = theme::AccentPrimary();
    Gdiplus::Color emerald(255, 16, 185, 129);
    Gdiplus::Color amber(255, 245, 158, 11);
    Gdiplus::Color rose(255, 244, 63, 94);
    Gdiplus::Color card_bg(235, 24, 31, 46);
    Gdiplus::Color card_rim(120, 148, 163, 184);
    Gdiplus::SolidBrush br_white(Gdiplus::Color(255, 245, 248, 255));
    Gdiplus::SolidBrush br_muted(Gdiplus::Color(255, 156, 170, 192));
    Gdiplus::SolidBrush br_em(emerald);
    Gdiplus::SolidBrush br_amb(amber);
    Gdiplus::SolidBrush br_acc(acc);

    Gdiplus::StringFormat sf_c;
    sf_c.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_c.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::StringFormat sf_l;
    sf_l.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_l.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::StringFormat sf_rtl;
    sf_rtl.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_rtl.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (rtl) sf_rtl.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

    float cx = stage.X + stage.Width * 0.5f;
    float cy = stage.Y + stage.Height * 0.5f;

    if (step == 0) {
        // STEP 1: Live typing "a" -> "ac" -> "ac2", filtering Account 1 out, then pressing Esc to restore!
        bool typed_a   = (t >= 0.12f && t < 0.72f);
        bool typed_ac  = (t >= 0.22f && t < 0.72f);
        bool typed_ac2 = (t >= 0.32f && t < 0.72f);
        float filter_p = (t < 0.72f) ? smoothstep(0.32f, 0.44f, t) : (1.0f - smoothstep(0.72f, 0.84f, t));
        float esc_press = (t >= 0.66f && t <= 0.78f) ? std::sin(clamp01((t - 0.66f) / 0.12f) * 3.14159f) : 0.0f;

        std::wstring query = typed_ac2 ? L"ac2" : (typed_ac ? L"ac" : (typed_a ? L"a" : L""));
        bool caret_on = (static_cast<int>(t * 14.0f) % 2) == 0;

        // Search bar + Esc keycap row
        Gdiplus::RectF sb(cx - 210.0f, stage.Y + 46.0f, 340.0f, 38.0f);
        anim_glass_box(g, sb, 11.0f, Gdiplus::Color(245, 19, 25, 38),
                       typed_a ? acc : card_rim, typed_a ? 1.5f : 1.0f);

        std::wstring disp = query.empty()
            ? (rtl ? L"جستجو (مثلاً ac2)..." : L"Search (e.g. ac2)...")
            : (query + (caret_on ? L"|" : L""));
        g.DrawString(disp.c_str(), -1, &f_med,
                     Gdiplus::RectF(sb.X + 14.0f, sb.Y, sb.Width - 110.0f, sb.Height),
                     &sf_l, query.empty() ? &br_muted : &br_white);

        // Live match badge inside search bar
        Gdiplus::RectF mb(sb.GetRight() - 88.0f, sb.Y + 7.0f, 78.0f, 24.0f);
        anim_glass_box(g, mb, 12.0f,
                       filter_p > 0.5f ? Gdiplus::Color(48, 16, 185, 129) : Gdiplus::Color(35, 148, 163, 184),
                       filter_p > 0.5f ? emerald : card_rim, 1.0f);
        std::wstring mtxt = filter_p > 0.5f ? (rtl ? L"۱ نتیجه" : L"1 Match") : (rtl ? L"۲ حساب" : L"2 Accts");
        g.DrawString(mtxt.c_str(), -1, &f_xs, mb, &sf_c, filter_p > 0.5f ? &br_em : &br_muted);

        // Esc Keycap
        anim_keycap(g, Gdiplus::RectF(sb.GetRight() + 14.0f, sb.Y + 2.0f, 64.0f, 34.0f), L"Esc", f_med, esc_press, acc);

        // Account 1 card (fades & slides away when filtered)
        float a1_alpha = 1.0f - filter_p;
        if (a1_alpha > 0.03f) {
            BYTE a = static_cast<BYTE>(255.0f * a1_alpha);
            Gdiplus::RectF c1(cx - 210.0f - filter_p * 30.0f, stage.Y + 100.0f, 418.0f, 46.0f);
            anim_glass_box(g, c1, 12.0f, Gdiplus::Color(static_cast<BYTE>(220 * a1_alpha), 24, 31, 46),
                           Gdiplus::Color(static_cast<BYTE>(110 * a1_alpha), 148, 163, 184), 1.0f);
            Gdiplus::SolidBrush b1(Gdiplus::Color(a, 235, 240, 250));
            Gdiplus::SolidBrush b1m(Gdiplus::Color(a, 148, 163, 184));
            g.DrawString(L"Account 1   [Pro Shared]   ·   W: 9%   5h: 97%", -1, &f_sm,
                         Gdiplus::RectF(c1.X + 16.0f, c1.Y, c1.Width - 32.0f, c1.Height), &sf_l, &b1);
        }

        // Account 2 card (slides up smoothly into top slot & glows emerald on match!)
        float c2_y = stage.Y + 156.0f - filter_p * 56.0f;
        Gdiplus::RectF c2(cx - 210.0f, c2_y, 418.0f, 48.0f);
        anim_glass_box(g, c2, 12.0f,
                       filter_p > 0.5f ? Gdiplus::Color(45, 16, 185, 129) : card_bg,
                       filter_p > 0.5f ? emerald : card_rim,
                       filter_p > 0.5f ? 1.7f : 1.0f);
        std::wstring c2_txt = filter_p > 0.5f
            ? (rtl ? L"✓  Account 2  —  پیدا شد با «ac2»" : L"✓  Account 2  —  Matched \"ac2\"")
            : L"Account 2   [Starter]   ·   W: 100%";
        g.DrawString(c2_txt.c_str(), -1, &f_med,
                     Gdiplus::RectF(c2.X + 16.0f, c2.Y, c2.Width - 32.0f, c2.Height),
                     &sf_l, filter_p > 0.5f ? &br_em : &br_white);

        // Live phase caption at bottom of stage
        std::wstring cap = esc_press > 0.1f
            ? (rtl ? L"کلید Esc زده شد ← پاک‌سازی فوری و بازگشت همه اکانت‌ها" : L"Esc pressed → Instant reset to all accounts")
            : (filter_p > 0.5f
                ? (rtl ? L"فیلتر زنده با تایپ «ac2»" : L"Live filtered as you type \"ac2\"")
                : (rtl ? L"در حال تایپ در نوار جستجو..." : L"Typing in search bar..."));
        g.DrawString(cap.c_str(), -1, &f_sm,
                     Gdiplus::RectF(stage.X + 20.0f, stage.GetBottom() - 34.0f, stage.Width - 40.0f, 22.0f),
                     &sf_c, &br_muted);
    } else if (step == 1) {
        // STEP 2: Atomic 1-Click Switch + Ctrl+Alt+S + curved energy packet + backup shield
        float key_p = (t >= 0.12f && t <= 0.28f) ? std::sin(clamp01((t - 0.12f) / 0.16f) * 3.14159f) : 0.0f;
        float travel = smoothstep(0.24f, 0.72f, t);
        bool switched = (t >= 0.70f);

        Gdiplus::RectF c1(cx - 258.0f, cy - 36.0f, 178.0f, 76.0f);
        Gdiplus::RectF c2(cx + 80.0f,  cy - 36.0f, 178.0f, 76.0f);

        anim_glass_box(g, c1, 14.0f,
                       !switched ? Gdiplus::Color(44, acc.GetR(), acc.GetG(), acc.GetB()) : card_bg,
                       !switched ? acc : card_rim, !switched ? 1.8f : 1.0f);
        anim_glass_box(g, c2, 14.0f,
                       switched ? Gdiplus::Color(48, 16, 185, 129) : card_bg,
                       switched ? emerald : card_rim, switched ? 1.8f : 1.0f);

        g.DrawString(L"Account 1", -1, &f_med, Gdiplus::RectF(c1.X, c1.Y + 14.0f, c1.Width, 24.0f), &sf_c, &br_white);
        g.DrawString(!switched ? (rtl ? L"● فعال" : L"● Active") : (rtl ? L"ذخیره‌شده" : L"Saved"),
                     -1, &f_xs, Gdiplus::RectF(c1.X, c1.Y + 42.0f, c1.Width, 20.0f),
                     &sf_c, !switched ? &br_acc : &br_muted);

        g.DrawString(L"Account 2", -1, &f_med, Gdiplus::RectF(c2.X, c2.Y + 14.0f, c2.Width, 24.0f), &sf_c, &br_white);
        g.DrawString(switched ? (rtl ? L"✓ فعال شد" : L"✓ Switched!") : (rtl ? L"آماده سوییچ" : L"Ready"),
                     -1, &f_xs, Gdiplus::RectF(c2.X, c2.Y + 42.0f, c2.Width, 20.0f),
                     &sf_c, switched ? &br_em : &br_muted);

        // Curved arc from Account 1 to Account 2
        Gdiplus::Pen arc_bg(Gdiplus::Color(70, 148, 163, 184), 2.0f);
        arc_bg.SetDashStyle(Gdiplus::DashStyleDash);
        g.DrawBezier(&arc_bg, c1.GetRight(), cy, cx - 25.0f, cy - 68.0f, cx + 25.0f, cy - 68.0f, c2.X, cy);

        // Animated glowing energy packet along Bezier
        if (travel > 0.01f && travel < 0.99f) {
            float u = travel;
            float inv = 1.0f - u;
            float px = inv*inv*inv*c1.GetRight() + 3*inv*inv*u*(cx - 25.0f) + 3*inv*u*u*(cx + 25.0f) + u*u*u*c2.X;
            float py = inv*inv*inv*cy + 3*inv*inv*u*(cy - 68.0f) + 3*inv*u*u*(cy - 68.0f) + u*u*u*cy;
            Gdiplus::SolidBrush halo(Gdiplus::Color(80, acc.GetR(), acc.GetG(), acc.GetB()));
            g.FillEllipse(&halo, px - 14.0f, py - 14.0f, 28.0f, 28.0f);
            Gdiplus::SolidBrush core(Gdiplus::Color(255, 255, 255, 255));
            g.FillEllipse(&core, px - 5.5f, py - 5.5f, 11.0f, 11.0f);
        }

        // Center Atomic Backup pill
        float bak_glow = (travel > 0.35f && travel < 0.68f) ? 1.0f : 0.0f;
        Gdiplus::RectF bp(cx - 64.0f, cy - 14.0f, 128.0f, 28.0f);
        anim_glass_box(g, bp, 14.0f,
                       bak_glow > 0.5f ? Gdiplus::Color(55, 16, 185, 129) : Gdiplus::Color(235, 20, 27, 40),
                       bak_glow > 0.5f ? emerald : card_rim, 1.2f);
        g.DrawString(rtl ? L"پشتیبان اتمیک ✓" : L"Atomic Backup ✓", -1, &f_xs, bp, &sf_c,
                     bak_glow > 0.5f ? &br_em : &br_muted);

        // Ctrl+Alt+S keycap below
        anim_keycap(g, Gdiplus::RectF(cx - 76.0f, stage.GetBottom() - 62.0f, 152.0f, 32.0f),
                    L"Ctrl + Alt + S", f_med, key_p, acc);
    } else if (step == 2) {
        // STEP 3: Live Animated Circular Quota Rings + Adaptive Fast Sync Pulse + Plan Pills
        float fill_p = smoothstep(0.05f, 0.58f, t);
        int w_pct = static_cast<int>(std::round(9.0f * fill_p));
        int h_pct = static_cast<int>(std::round(97.0f * fill_p));

        // Two animated radial rings on left/center
        auto draw_ring = [&](float rx, float ry, float rad, float pct, Gdiplus::Color col,
                             const std::wstring& val, const std::wstring& lbl) {
            Gdiplus::RectF rr(rx - rad, ry - rad, rad * 2.0f, rad * 2.0f);
            Gdiplus::Pen track(Gdiplus::Color(48, 148, 163, 184), 8.0f);
            g.DrawEllipse(&track, rr);
            if (pct > 0.5f) {
                Gdiplus::Pen arc_p(col, 8.0f);
                arc_p.SetStartCap(Gdiplus::LineCapRound);
                arc_p.SetEndCap(Gdiplus::LineCapRound);
                g.DrawArc(&arc_p, rr, -90.0f, 360.0f * (pct / 100.0f));
            }
            g.DrawString(val.c_str(), -1, &f_big, Gdiplus::RectF(rx - 44.0f, ry - 18.0f, 88.0f, 22.0f), &sf_c, &br_white);
            g.DrawString(lbl.c_str(), -1, &f_xs, Gdiplus::RectF(rx - 52.0f, ry + 6.0f, 104.0f, 18.0f), &sf_c, &br_muted);
        };

        draw_ring(cx - 175.0f, cy - 8.0f, 48.0f, 9.0f * fill_p, amber,
                  std::to_wstring(w_pct) + L"%", rtl ? L"سهمیه هفتگی" : L"Weekly");
        draw_ring(cx - 45.0f, cy - 8.0f, 48.0f, 97.0f * fill_p, emerald,
                  std::to_wstring(h_pct) + L"%", rtl ? L"سهمیه ۵ ساعته" : L"5h Bucket");

        // Pulsing Adaptive Fast Sync pill
        float pulse = 0.5f + 0.5f * std::sin(t * 12.566f);
        Gdiplus::RectF sp(cx - 215.0f, stage.GetBottom() - 48.0f, 210.0f, 28.0f);
        anim_glass_box(g, sp, 14.0f,
                       Gdiplus::Color(static_cast<BYTE>(28 + 24 * pulse), acc.GetR(), acc.GetG(), acc.GetB()),
                       acc, 1.2f);
        g.DrawString(rtl ? L"↻ همگام‌سازی سریع (~۱۵ ثانیه)" : L"↻ Adaptive Fast Sync (~15s)",
                     -1, &f_xs, sp, &sf_c, &br_white);

        // Animated Plan Selector stack on right
        const wchar_t* plans[4] = {L"Starter (Free)", L"Pro", L"Pro Shared", L"Ultra"};
        Gdiplus::Color pcols[4] = {Gdiplus::Color(255, 148, 163, 184), acc, emerald, amber};
        int active_plan = static_cast<int>(t * 4.0f) % 4;
        for (int i = 0; i < 4; ++i) {
            Gdiplus::RectF pr(cx + 54.0f, stage.Y + 42.0f + i * 44.0f, 184.0f, 34.0f);
            bool on = (i == active_plan);
            anim_glass_box(g, pr, 10.0f,
                           on ? Gdiplus::Color(52, pcols[i].GetR(), pcols[i].GetG(), pcols[i].GetB()) : card_bg,
                           on ? pcols[i] : card_rim, on ? 1.6f : 0.9f);
            Gdiplus::SolidBrush pb(on ? Gdiplus::Color(255, 255, 255, 255) : Gdiplus::Color(255, 156, 170, 192));
            g.DrawString(plans[i], -1, &f_sm, pr, &sf_c, &pb);
        }
    } else if (step == 3) {
        // STEP 4: Smart Handoff: Scan First-App -> Copy Resume Prompt -> Ctrl+V into New Account + Tasks Archive
        float scan_p = smoothstep(0.06f, 0.34f, t);
        float fly_p  = smoothstep(0.36f, 0.62f, t);
        float paste_p = (t >= 0.64f && t <= 0.80f) ? std::sin(clamp01((t - 0.64f) / 0.16f) * 3.14159f) : 0.0f;
        bool pasted = (t >= 0.72f);

        // Left: Project Card with animated scanline
        Gdiplus::RectF proj(cx - 270.0f, cy - 58.0f, 196.0f, 114.0f);
        anim_glass_box(g, proj, 14.0f, card_bg, scan_p > 0.1f ? acc : card_rim, 1.3f);
        g.DrawString(L"First-App", -1, &f_med, Gdiplus::RectF(proj.X + 14.0f, proj.Y + 12.0f, proj.Width - 28.0f, 22.0f), &sf_l, &br_white);
        g.DrawString(L"• app.js (edited)", -1, &f_xs, Gdiplus::RectF(proj.X + 14.0f, proj.Y + 42.0f, proj.Width - 28.0f, 18.0f), &sf_l, &br_em);
        g.DrawString(L"• style.css (edited)", -1, &f_xs, Gdiplus::RectF(proj.X + 14.0f, proj.Y + 62.0f, proj.Width - 28.0f, 18.0f), &sf_l, &br_em);
        g.DrawString(L"• report.py (new)", -1, &f_xs, Gdiplus::RectF(proj.X + 14.0f, proj.Y + 82.0f, proj.Width - 28.0f, 18.0f), &sf_l, &br_amb);
        if (scan_p > 0.01f && scan_p < 0.99f) {
            float sy = proj.Y + 10.0f + scan_p * (proj.Height - 20.0f);
            Gdiplus::Pen spn(acc, 2.2f);
            g.DrawLine(&spn, proj.X + 6.0f, sy, proj.GetRight() - 6.0f, sy);
        }

        // Right: New Account IDE Chat Box receiving Ctrl+V
        Gdiplus::RectF chat(cx + 68.0f, cy - 58.0f, 206.0f, 114.0f);
        anim_glass_box(g, chat, 14.0f,
                       pasted ? Gdiplus::Color(40, 16, 185, 129) : card_bg,
                       pasted ? emerald : card_rim, pasted ? 1.6f : 1.0f);
        g.DrawString(rtl ? L"چت اکانت جدید" : L"New Account Chat", -1, &f_med,
                     Gdiplus::RectF(chat.X + 12.0f, chat.Y + 12.0f, chat.Width - 24.0f, 22.0f), &sf_c, &br_white);
        if (pasted) {
            g.DrawString(rtl ? L"✓ پرامپت ادامه کار پیست شد!" : L"✓ Resume Prompt Pasted!", -1, &f_xs,
                         Gdiplus::RectF(chat.X + 12.0f, chat.Y + 46.0f, chat.Width - 24.0f, 22.0f), &sf_c, &br_em);
            g.DrawString(rtl ? L"آرشیو در بخش «تسک‌ها» ✓" : L"Saved in Tasks Archive ✓", -1, &f_xs,
                         Gdiplus::RectF(chat.X + 12.0f, chat.Y + 74.0f, chat.Width - 24.0f, 20.0f), &sf_c, &br_acc);
        } else {
            g.DrawString(rtl ? L"منتظر Ctrl+V..." : L"Waiting for Ctrl+V...", -1, &f_sm,
                         Gdiplus::RectF(chat.X + 12.0f, chat.Y + 52.0f, chat.Width - 24.0f, 22.0f), &sf_c, &br_muted);
        }

        // Flying clipboard prompt chip
        if (fly_p > 0.01f && fly_p < 0.99f) {
            float fx = (proj.GetRight() - 20.0f) + fly_p * (chat.X - proj.GetRight() + 40.0f);
            Gdiplus::RectF chip(fx - 42.0f, cy - 16.0f - std::sin(fly_p * 3.14159f) * 28.0f, 84.0f, 30.0f);
            anim_glass_box(g, chip, 10.0f, Gdiplus::Color(240, acc.GetR(), acc.GetG(), acc.GetB()),
                           Gdiplus::Color(255, 255, 255, 255), 1.3f);
            g.DrawString(L"Prompt", -1, &f_xs, chip, &sf_c, &br_white);
        }

        // Ctrl+V keycap at bottom center
        anim_keycap(g, Gdiplus::RectF(cx - 56.0f, stage.GetBottom() - 56.0f, 112.0f, 32.0f),
                    L"Ctrl + V", f_med, paste_p, emerald);
    } else if (step == 4) {
        // STEP 5: 1-Click Local Git Activation transforming No-Git -> main branch + diff rows!
        float click_p = (t >= 0.34f && t <= 0.46f) ? std::sin(clamp01((t - 0.34f) / 0.12f) * 3.14159f) : 0.0f;
        float git_on = smoothstep(0.42f, 0.56f, t);

        Gdiplus::RectF box(cx - 240.0f, stage.Y + 38.0f, 480.0f, 168.0f);
        anim_glass_box(g, box, 16.0f,
                       git_on > 0.5f ? Gdiplus::Color(28, 16, 185, 129) : card_bg,
                       git_on > 0.5f ? emerald : amber, 1.5f);

        // Header row inside card
        g.DrawString(L"A:\\Antigravity-Projects\\First-App", -1, &f_med,
                     Gdiplus::RectF(box.X + 18.0f, box.Y + 14.0f, 300.0f, 24.0f), &sf_l, &br_white);

        Gdiplus::RectF pill(box.GetRight() - 148.0f, box.Y + 13.0f, 132.0f, 26.0f);
        anim_glass_box(g, pill, 13.0f,
                       git_on > 0.5f ? Gdiplus::Color(55, 16, 185, 129) : Gdiplus::Color(50, 245, 158, 11),
                       git_on > 0.5f ? emerald : amber, 1.1f);
        g.DrawString(git_on > 0.5f ? L"⎇ main · Git OK" : L"No Git Repo", -1, &f_xs, pill, &sf_c,
                     git_on > 0.5f ? &br_em : &br_amb);

        if (git_on < 0.5f) {
            // 1-Click Enable Git button being clicked by animated cursor
            Gdiplus::RectF gbtn(cx - 108.0f, box.Y + 74.0f + click_p * 2.5f, 216.0f, 38.0f);
            anim_glass_box(g, gbtn, 11.0f,
                           click_p > 0.2f ? emerald : acc,
                           Gdiplus::Color(255, 255, 255, 255), 1.3f);
            g.DrawString(rtl ? L"فعال‌سازی Git (۱ کلیک)" : L"Enable Git (1-Click)",
                         -1, &f_med, gbtn, &sf_c, &br_white);

            // Animated pointer gliding to button
            float cur_p = smoothstep(0.08f, 0.34f, t);
            float mx = (box.X + 40.0f) + cur_p * (cx + 28.0f - (box.X + 40.0f));
            float my = (box.GetBottom() - 14.0f) + cur_p * (gbtn.Y + 22.0f - (box.GetBottom() - 14.0f));
            Gdiplus::PointF pts[4] = {{mx, my}, {mx, my + 18.0f}, {mx + 5.0f, my + 13.0f}, {mx + 13.0f, my + 14.0f}};
            Gdiplus::SolidBrush cbr(Gdiplus::Color(255, 255, 255, 255));
            g.FillPolygon(&cbr, pts, 4);
        } else {
            // 3 Diff rows sliding in cleanly
            const wchar_t* diffs[3] = {
                L"M   src/dashboard.js      (+42 / -8 lines)",
                L"M   src/theme.css         (+19 / -4 lines)",
                L"A   scripts/report.py     (new file)"
            };
            for (int i = 0; i < 3; ++i) {
                float row_p = smoothstep(0.50f + i * 0.08f, 0.62f + i * 0.08f, t);
                Gdiplus::RectF dr(box.X + 18.0f + (1.0f - row_p) * 24.0f, box.Y + 54.0f + i * 32.0f,
                                  box.Width - 36.0f, 26.0f);
                anim_glass_box(g, dr, 8.0f, Gdiplus::Color(static_cast<BYTE>(210 * row_p), 18, 25, 38),
                               Gdiplus::Color(static_cast<BYTE>(90 * row_p), 16, 185, 129), 0.9f);
                Gdiplus::SolidBrush db(Gdiplus::Color(static_cast<BYTE>(255 * row_p), 220, 245, 235));
                g.DrawString(diffs[i], -1, &f_xs, Gdiplus::RectF(dr.X + 12.0f, dr.Y, dr.Width - 24.0f, dr.Height), &sf_l, &db);
            }
        }
    } else if (step == 5) {
        // STEP 6: Antigravity IDE Bottom Status Bar + Resume Ready Pill + Quick Pick Menu
        float menu_p = smoothstep(0.28f, 0.45f, t) * (1.0f - smoothstep(0.84f, 0.96f, t));
        float pill_p = smoothstep(0.08f, 0.25f, t);

        // Floating Quick Pick dropdown above status bar
        if (menu_p > 0.03f) {
            BYTE a = static_cast<BYTE>(255.0f * menu_p);
            Gdiplus::RectF qp(cx - 175.0f, stage.Y + 26.0f + (1.0f - menu_p) * 14.0f, 350.0f, 128.0f);
            anim_glass_box(g, qp, 12.0f, Gdiplus::Color(static_cast<BYTE>(245 * menu_p), 22, 28, 42),
                           Gdiplus::Color(static_cast<BYTE>(150 * menu_p), acc.GetR(), acc.GetG(), acc.GetB()), 1.3f);
            Gdiplus::SolidBrush wbr(Gdiplus::Color(a, 245, 248, 255));
            Gdiplus::SolidBrush mbr(Gdiplus::Color(a, 156, 170, 192));
            g.DrawString(L"Antigravity Quick Switcher — Pick an account", -1, &f_xs,
                         Gdiplus::RectF(qp.X + 14.0f, qp.Y + 10.0f, qp.Width - 28.0f, 20.0f), &sf_l, &mbr);
            Gdiplus::RectF r1(qp.X + 10.0f, qp.Y + 38.0f, qp.Width - 20.0f, 34.0f);
            anim_glass_box(g, r1, 8.0f, Gdiplus::Color(static_cast<BYTE>(35 * menu_p), 148, 163, 184),
                           Gdiplus::Color(0, 0, 0, 0), 0.0f);
            g.DrawString(L"✓ Account 1   W: 9% · 5h: 97%", -1, &f_sm,
                         Gdiplus::RectF(r1.X + 12.0f, r1.Y, r1.Width - 24.0f, r1.Height), &sf_l, &wbr);
            Gdiplus::RectF r2(qp.X + 10.0f, qp.Y + 78.0f, qp.Width - 20.0f, 36.0f);
            anim_glass_box(g, r2, 8.0f, Gdiplus::Color(static_cast<BYTE>(220 * menu_p), acc.GetR(), acc.GetG(), acc.GetB()),
                           Gdiplus::Color(a, 255, 255, 255), 1.0f);
            g.DrawString(L"→ Account 2   Switch Safely", -1, &f_med,
                         Gdiplus::RectF(r2.X + 12.0f, r2.Y, r2.Width - 24.0f, r2.Height), &sf_l, &wbr);
        }

        // Realistic IDE bottom status bar
        Gdiplus::RectF bar(stage.X + 24.0f, stage.GetBottom() - 62.0f, stage.Width - 48.0f, 34.0f);
        anim_glass_box(g, bar, 9.0f, Gdiplus::Color(255, 24, 30, 44), card_rim, 1.0f);
        g.DrawString(L"Antigravity IDE   ·   main", -1, &f_xs,
                     Gdiplus::RectF(bar.X + 14.0f, bar.Y, 180.0f, bar.Height), &sf_l, &br_muted);

        // Live Account Quota Status Pill
        Gdiplus::RectF ap(bar.GetRight() - 184.0f, bar.Y + 4.0f, 176.0f, 26.0f);
        anim_glass_box(g, ap, 7.0f, Gdiplus::Color(235, 196, 138, 12), amber, 1.0f);
        g.DrawString(L"Account 1 · W:9% 5h:97%", -1, &f_xs, ap, &sf_c, &br_white);

        // Glowing Green Resume Ready Pill sliding in beside it
        if (pill_p > 0.05f) {
            Gdiplus::RectF rp(ap.X - 174.0f - (1.0f - pill_p) * 18.0f, bar.Y + 4.0f, 166.0f, 26.0f);
            anim_glass_box(g, rp, 7.0f,
                           Gdiplus::Color(static_cast<BYTE>(230 * pill_p), 16, 165, 115),
                           Gdiplus::Color(static_cast<BYTE>(255 * pill_p), 110, 231, 183), 1.1f);
            g.DrawString(L"Resume Ready (Ctrl+V)", -1, &f_xs, rp, &sf_c, &br_white);
        }
    } else if (step == 6) {
        // STEP 7: 100% Local Security Shield + Animated Checkmark + 3 Sequential Verification Badges
        float pulse = 0.5f + 0.5f * std::sin(t * 6.28318f);
        float sh_cx = cx - 150.0f;
        float sh_cy = cy - 4.0f;

        // Pulsing emerald halo
        Gdiplus::SolidBrush halo(Gdiplus::Color(static_cast<BYTE>(28 + 26 * pulse), 16, 185, 129));
        g.FillEllipse(&halo, sh_cx - 64.0f, sh_cy - 64.0f, 128.0f, 128.0f);

        // Shield polygon
        Gdiplus::PointF shield[6] = {
            {sh_cx, sh_cy - 44.0f},
            {sh_cx + 38.0f, sh_cy - 28.0f},
            {sh_cx + 34.0f, sh_cy + 12.0f},
            {sh_cx, sh_cy + 44.0f},
            {sh_cx - 34.0f, sh_cy + 12.0f},
            {sh_cx - 38.0f, sh_cy - 28.0f}
        };
        Gdiplus::SolidBrush sfill(Gdiplus::Color(240, 18, 34, 34));
        Gdiplus::Pen srim(emerald, 2.4f);
        g.FillPolygon(&sfill, shield, 6);
        g.DrawPolygon(&srim, shield, 6);

        // Animated checkmark inside shield
        float ck_p = smoothstep(0.10f, 0.38f, t);
        Gdiplus::Pen cpen(emerald, 3.6f);
        cpen.SetStartCap(Gdiplus::LineCapRound);
        cpen.SetEndCap(Gdiplus::LineCapRound);
        if (ck_p > 0.05f) {
            float p1 = clamp01(ck_p * 2.0f);
            g.DrawLine(&cpen, sh_cx - 14.0f, sh_cy + 2.0f,
                       sh_cx - 14.0f + 10.0f * p1, sh_cy + 2.0f + 11.0f * p1);
        }
        if (ck_p > 0.5f) {
            float p2 = clamp01((ck_p - 0.5f) * 2.0f);
            g.DrawLine(&cpen, sh_cx - 4.0f, sh_cy + 13.0f,
                       sh_cx - 4.0f + 22.0f * p2, sh_cy + 13.0f - 24.0f * p2);
        }

        // 3 Security chips lighting up sequentially on right
        const wchar_t* items[3] = {
            rtl ? L"✓  بازیابی تراکنشی + هدر SQLite و CRC32" : L"✓  Transactional Restore + SQLite Header & CRC32",
            rtl ? L"✓  آفلاین کامل بدون ارسال داده یا پچ باینری" : L"✓  Strictly Offline — No Token Parsing or Patching",
            rtl ? L"✓  انتشار با فایل بررسی SHA256SUMS"      : L"✓  Verified Release with SHA256SUMS.txt"
        };
        for (int i = 0; i < 3; ++i) {
            float ip = smoothstep(0.18f + i * 0.18f, 0.34f + i * 0.18f, t);
            Gdiplus::RectF ir(cx - 40.0f, stage.Y + 48.0f + i * 50.0f, 290.0f, 38.0f);
            anim_glass_box(g, ir, 11.0f,
                           ip > 0.5f ? Gdiplus::Color(42, 16, 185, 129) : card_bg,
                           ip > 0.5f ? emerald : card_rim, ip > 0.5f ? 1.4f : 0.9f);
            Gdiplus::SolidBrush tb(ip > 0.5f ? Gdiplus::Color(255, 240, 253, 248) : Gdiplus::Color(255, 148, 163, 184));
            g.DrawString(items[i], -1, &f_sm, Gdiplus::RectF(ir.X + 12.0f, ir.Y, ir.Width - 24.0f, ir.Height),
                         rtl ? &sf_rtl : &sf_l, &tb);
        }
    } else {
        // STEP 8: Live Animated Donut Gauges + Pixel-Stepped Usage Chart
        float reveal = smoothstep(0.05f, 0.72f, t);
        float pulse = 0.5f + 0.5f * std::sin(t * 12.566f);

        // Mini Donut on left
        float dcx = cx - 185.0f, dcy = cy - 4.0f, drad = 46.0f;
        Gdiplus::RectF rr(dcx - drad, dcy - drad, drad * 2.0f, drad * 2.0f);
        Gdiplus::Pen trk(Gdiplus::Color(48, 148, 163, 184), 7.5f);
        g.DrawEllipse(&trk, rr);
        Gdiplus::Pen ap(emerald, 7.5f);
        ap.SetStartCap(Gdiplus::LineCapRound);
        ap.SetEndCap(Gdiplus::LineCapRound);
        g.DrawArc(&ap, rr, -90.0f, 360.0f * 0.93f * reveal);
        int dpct = static_cast<int>(std::round(93.0f * reveal));
        g.DrawString((std::to_wstring(dpct) + L"%").c_str(), -1, &f_big,
                     Gdiplus::RectF(dcx - 40.0f, dcy - 14.0f, 80.0f, 22.0f), &sf_c, &br_white);
        g.DrawString(rtl ? L"سهمیه ۵ ساعته" : L"5h Live", -1, &f_xs,
                     Gdiplus::RectF(dcx - 48.0f, dcy + 10.0f, 96.0f, 18.0f), &sf_c, &br_muted);

        // Animated Pixel-Stepped Chart on right
        Gdiplus::RectF pl(cx - 102.0f, stage.Y + 46.0f, 360.0f, 154.0f);
        anim_glass_box(g, pl, 12.0f, Gdiplus::Color(235, 18, 24, 36), card_rim, 1.0f);
        Gdiplus::PointF pts[7] = {
            {pl.X + 20.0f,  pl.Y + 26.0f},
            {pl.X + 76.0f,  pl.Y + 26.0f},
            {pl.X + 132.0f, pl.Y + 42.0f},
            {pl.X + 188.0f, pl.Y + 58.0f},
            {pl.X + 244.0f, pl.Y + 86.0f},
            {pl.X + 300.0f, pl.Y + 98.0f},
            {pl.X + 336.0f, pl.Y + 114.0f}
        };
        Gdiplus::GraphicsState gs2 = g.Save();
        g.SetClip(Gdiplus::RectF(pl.X, pl.Y, pl.Width * reveal, pl.Height));
        std::vector<Gdiplus::PointF> stp;
        stp.push_back(pts[0]);
        for (int i = 1; i < 7; ++i) {
            float mx = (pts[i - 1].X + pts[i].X) * 0.5f;
            stp.push_back({mx, pts[i - 1].Y});
            stp.push_back({mx, pts[i].Y});
            stp.push_back(pts[i]);
        }
        Gdiplus::Pen lp(emerald, 2.4f);
        g.DrawLines(&lp, stp.data(), static_cast<INT>(stp.size()));
        for (int i = 0; i < 7; ++i) {
            if (i == 6) {
                float pr = 5.0f + 4.0f * pulse;
                Gdiplus::SolidBrush gl(Gdiplus::Color(90, 16, 185, 129));
                g.FillRectangle(&gl, pts[i].X - pr, pts[i].Y - pr, pr * 2.0f, pr * 2.0f);
            }
            g.FillRectangle(&br_em, pts[i].X - 3.0f, pts[i].Y - 3.0f, 6.0f, 6.0f);
        }
        g.Restore(gs2);
        g.DrawString(rtl ? L"نمودار پیکسلی زنده مصرف توکن" : L"Live Pixel-Stepped Quota History",
                     -1, &f_xs, Gdiplus::RectF(pl.X + 12.0f, pl.GetBottom() - 24.0f, pl.Width - 24.0f, 18.0f),
                     &sf_c, &br_muted);
    }
}

struct HelpDlgState {
    const I18n* i18n = nullptr;
    bool done = false;
    int active_step = 0;
    float step_anim = 0.0f;   // 0..1 smooth entrance transition ONLY for the active step
    float loop_t = 0.0f;      // 0..1 continuous live demo cycle ONLY for the active step

    Gdiplus::RectF r_tabs[kGuideStepCount]{};
    Gdiplus::RectF r_prev{};
    Gdiplus::RectF r_next{};
    Gdiplus::RectF r_close{};
    int hovered_tab = -1;
    int hovered_btn = 0; // 1=prev, 2=next, 3=close
};

static void select_guide_step(HWND hwnd, HelpDlgState* st, int idx) {
    int clamped = std::clamp(idx, 0, kGuideStepCount - 1);
    if (clamped == st->active_step) return;
    st->active_step = clamped;
    st->step_anim = 0.0f;
    st->loop_t = 0.0f;
    InvalidateRect(hwnd, nullptr, FALSE);
}

LRESULT CALLBACK help_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<HelpDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<HelpDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);
            SetTimer(hwnd, TIMER_HELP_ANIM, 30, nullptr);
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_HELP_ANIM && st) {
                if (st->step_anim < 1.0f) {
                    st->step_anim = std::min(1.0f, st->step_anim + 0.11f);
                }
                st->loop_t += 0.006f; // ~5.0 seconds per smooth looping live UI demo
                if (st->loop_t >= 1.0f) st->loop_t -= 1.0f;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_HELP_ANIM);
            return 0;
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
            Gdiplus::Font f_tab(&ff, 8.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_badge(&ff, 7.6f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_title(&ff, 10.4f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_body(&ff, 8.6f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::Font f_tip(&ff, 8.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);

            Gdiplus::SolidBrush br_pri(theme::TextPrimary());
            Gdiplus::SolidBrush br_sec(theme::TextSecondary());
            Gdiplus::SolidBrush br_acc(theme::AccentPrimary());
            Gdiplus::Color acc = theme::AccentPrimary();

            Gdiplus::StringFormat sf_line;
            sf_line.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_line.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf_line.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

            Gdiplus::StringFormat sf_wrap(Gdiplus::StringFormat::GenericTypographic());
            sf_wrap.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_wrap.SetLineAlignment(Gdiplus::StringAlignmentNear);
            int wflags = Gdiplus::StringFormatFlagsMeasureTrailingSpaces;
            if (rtl) wflags |= Gdiplus::StringFormatFlagsDirectionRightToLeft;
            sf_wrap.SetFormatFlags(wflags);

            auto steps = build_guide_steps(rtl);
            const GuideStep& cur = steps[static_cast<size_t>(st->active_step)];

            float u = 1.0f - std::pow(1.0f - st->step_anim, 3.0f);
            float slide_y = (1.0f - u) * 10.0f;

            // 1. Header Title
            Gdiplus::RectF hdr_r(pad, 14.0f, fw - pad * 2.0f, 28.0f);
            g.DrawString(st->i18n->trw("dlg_help_title").c_str(), -1, &f_hdr, hdr_r, &sf_line, &br_pri);

            // 2. Crisp Single-Line 7-Step Navigation Pills Strip
            float tab_y = 48.0f;
            float tab_h = 30.0f;
            float gap = 6.0f;
            float tab_w = (fw - pad * 2.0f - gap * (kGuideStepCount - 1)) / static_cast<float>(kGuideStepCount);
            for (int i = 0; i < kGuideStepCount; ++i) {
                int slot = rtl ? (kGuideStepCount - 1 - i) : i;
                Gdiplus::RectF tr(pad + slot * (tab_w + gap), tab_y, tab_w, tab_h);
                st->r_tabs[i] = tr;
                bool is_act = (i == st->active_step);
                bool is_hov = (i == st->hovered_tab);

                Gdiplus::GraphicsPath tp;
                theme::add_rounded_rect(tp, tr, 9.0f);
                Gdiplus::Color fill = is_act
                    ? acc
                    : (is_hov ? Gdiplus::Color(theme::is_light() ? 32 : 42, acc.GetR(), acc.GetG(), acc.GetB())
                              : (theme::is_light() ? Gdiplus::Color(255, 255, 255, 255)
                                                   : Gdiplus::Color(255, 24, 30, 42)));
                Gdiplus::Color rim = is_act ? acc : theme::HairlineColor();
                Gdiplus::SolidBrush tbr(fill);
                g.FillPath(&tbr, &tp);
                Gdiplus::Pen tpn(rim, 1.0f);
                g.DrawPath(&tpn, &tp);

                Gdiplus::SolidBrush txt_br(is_act ? Gdiplus::Color(255, 255, 255, 255) : theme::TextSecondary());
                Gdiplus::StringFormat sfc;
                sfc.SetAlignment(Gdiplus::StringAlignmentCenter);
                sfc.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sfc.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                                   (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));
                g.DrawString(steps[static_cast<size_t>(i)].tab_label.c_str(), -1, &f_tab, tr, &sfc, &txt_br);
            }

            // 3. LIVE Animated Interactive Demo Stage (ONLY active step animates!)
            Gdiplus::RectF hero(pad, 88.0f + slide_y, fw - pad * 2.0f, 252.0f);
            {
                Gdiplus::GraphicsPath hp;
                theme::add_rounded_rect(hp, hero, 16.0f);
                Gdiplus::GraphicsState gs = g.Save();
                g.SetClip(&hp);

                draw_live_step_animation(g, hero, st->active_step, st->loop_t, rtl, ff);

                // Smooth live loop progress bar at bottom edge of stage
                float bar_h = 3.5f;
                Gdiplus::SolidBrush bgb(Gdiplus::Color(65, 255, 255, 255));
                g.FillRectangle(&bgb, hero.X, hero.GetBottom() - bar_h, hero.Width, bar_h);
                Gdiplus::SolidBrush fgb(acc);
                float prog_w = hero.Width * st->loop_t;
                g.FillRectangle(&fgb, rtl ? (hero.GetRight() - prog_w) : hero.X,
                                hero.GetBottom() - bar_h, prog_w, bar_h);

                // Floating sleek glass live-badge in top corner
                Gdiplus::RectF bdg = rtl
                    ? Gdiplus::RectF(hero.GetRight() - 106.0f, hero.Y + 10.0f, 94.0f, 24.0f)
                    : Gdiplus::RectF(hero.X + 12.0f, hero.Y + 10.0f, 102.0f, 24.0f);
                anim_glass_box(g, bdg, 12.0f, Gdiplus::Color(205, 15, 20, 30),
                               Gdiplus::Color(150, acc.GetR(), acc.GetG(), acc.GetB()), 1.0f);
                Gdiplus::SolidBrush btxt(Gdiplus::Color(255, 245, 248, 255));
                Gdiplus::StringFormat sfb;
                sfb.SetAlignment(Gdiplus::StringAlignmentCenter);
                sfb.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                if (rtl) sfb.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);
                g.DrawString(cur.badge_text.c_str(), -1, &f_badge, bdg, &sfb, &btxt);

                g.Restore(gs);

                Gdiplus::Pen hrim(theme::HairlineColor(), 1.2f);
                g.DrawPath(&hrim, &hp);
            }

            // 4. Clean Structured Explanation Card Below Stage (Generous spacing, ZERO clipping)
            Gdiplus::RectF content_card(pad, 352.0f + slide_y * 0.4f, fw - pad * 2.0f, fh - 418.0f);
            theme::draw_glass_panel(g, content_card, 16.0f, false, false);

            Gdiplus::RectF tr(content_card.X + 18.0f, content_card.Y + 14.0f, content_card.Width - 36.0f, 26.0f);
            g.DrawString(cur.title.c_str(), -1, &f_title, tr, &sf_line, &br_pri);

            float by = content_card.Y + 46.0f;
            float inner_w = content_card.Width - 52.0f;
            for (int b = 0; b < 3; ++b) {
                Gdiplus::RectF dot = rtl
                    ? Gdiplus::RectF(content_card.GetRight() - 24.0f, by + 6.0f, 7.0f, 7.0f)
                    : Gdiplus::RectF(content_card.X + 18.0f, by + 6.0f, 7.0f, 7.0f);
                g.FillEllipse(&br_acc, dot);

                Gdiplus::RectF br_r = rtl
                    ? Gdiplus::RectF(content_card.X + 18.0f, by, inner_w, 42.0f)
                    : Gdiplus::RectF(content_card.X + 34.0f, by, inner_w, 42.0f);
                Gdiplus::RectF meas{};
                g.MeasureString(cur.bullets[b].c_str(), -1, &f_body,
                                Gdiplus::RectF(0, 0, inner_w, 160.0f), &sf_wrap, &meas);
                g.DrawString(cur.bullets[b].c_str(), -1, &f_body, br_r, &sf_wrap, &br_sec);
                by += std::max(24.0f, std::ceil(meas.Height) + 8.0f);
            }

            // Pro-Tip Banner anchored cleanly inside bottom of content card (tall enough for 1-2 lines, never clips)
            Gdiplus::RectF tip_box(content_card.X + 16.0f, content_card.GetBottom() - 48.0f,
                                   content_card.Width - 32.0f, 36.0f);
            {
                Gdiplus::GraphicsPath tp;
                theme::add_rounded_rect(tp, tip_box, 10.0f);
                Gdiplus::SolidBrush tfill(Gdiplus::Color(theme::is_light() ? 24 : 36, acc.GetR(), acc.GetG(), acc.GetB()));
                g.FillPath(&tfill, &tp);
                Gdiplus::Pen tpen(Gdiplus::Color(theme::is_light() ? 80 : 115, acc.GetR(), acc.GetG(), acc.GetB()), 0.9f);
                g.DrawPath(&tpen, &tp);
                Gdiplus::RectF tip_tr(tip_box.X + 14.0f, tip_box.Y + 2.0f, tip_box.Width - 28.0f, tip_box.Height - 4.0f);
                g.DrawString(cur.pro_tip.c_str(), -1, &f_tip, tip_tr, &sf_line, &br_acc);
            }

            // 5. Footer Navigation Bar
            float fy = fh - 52.0f;
            float fh_btn = 36.0f;
            st->r_prev  = theme::mirror_rect(Gdiplus::RectF(pad, fy, 106.0f, fh_btn), fw, rtl);
            st->r_next  = theme::mirror_rect(Gdiplus::RectF(pad + 116.0f, fy, 126.0f, fh_btn), fw, rtl);
            st->r_close = theme::mirror_rect(Gdiplus::RectF(fw - pad - 104.0f, fy, 104.0f, fh_btn), fw, rtl);

            theme::draw_glass_pill_button(g, st->r_prev,
                                          rtl ? L"→ قبلی" : L"← Back",
                                          false, false, st->hovered_btn == 1, st->active_step == 0, 8.7f, false, rtl);
            std::wstring next_lbl = (st->active_step == kGuideStepCount - 1)
                ? (rtl ? L"شروع کار ✓" : L"Got It ✓")
                : (rtl ? L"بعدی ←" : L"Next →");
            theme::draw_glass_pill_button(g, st->r_next, next_lbl,
                                          true, false, st->hovered_btn == 2, false, 8.8f, true, rtl);
            theme::draw_glass_pill_button(g, st->r_close, st->i18n->trw("dlg_close"),
                                          false, false, st->hovered_btn == 3, false, 8.6f, false, rtl);

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            int ht = -1;
            for (int i = 0; i < kGuideStepCount; ++i) {
                if (hit_rect(st->r_tabs[i], mx, my)) { ht = i; break; }
            }
            int hb = 0;
            if (hit_rect(st->r_prev, mx, my)) hb = 1;
            else if (hit_rect(st->r_next, mx, my)) hb = 2;
            else if (hit_rect(st->r_close, mx, my)) hb = 3;
            if (ht != st->hovered_tab || hb != st->hovered_btn) {
                st->hovered_tab = ht;
                st->hovered_btn = hb;
                SetCursor(LoadCursorW(nullptr, (ht >= 0 || hb > 0) ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            for (int i = 0; i < kGuideStepCount; ++i) {
                if (hit_rect(st->r_tabs[i], mx, my)) {
                    select_guide_step(hwnd, st, i);
                    return 0;
                }
            }
            if (hit_rect(st->r_prev, mx, my) && st->active_step > 0) {
                select_guide_step(hwnd, st, st->active_step - 1);
            } else if (hit_rect(st->r_next, mx, my)) {
                if (st->active_step < kGuideStepCount - 1) {
                    select_guide_step(hwnd, st, st->active_step + 1);
                } else {
                    st->done = true;
                    DestroyWindow(hwnd);
                }
            } else if (hit_rect(st->r_close, mx, my)) {
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            bool rtl = st->i18n->is_rtl();
            if (wp == VK_ESCAPE) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (wp == VK_RIGHT) {
                select_guide_step(hwnd, st, st->active_step + (rtl ? -1 : 1));
                return 0;
            }
            if (wp == VK_LEFT) {
                select_guide_step(hwnd, st, st->active_step + (rtl ? 1 : -1));
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void show_help_dialog(HWND parent, const I18n& i18n) {
    static bool registered = false;
    const wchar_t* cls = L"AQS210HelpAnimTourClass";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = help_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    HelpDlgState st;
    st.i18n = &i18n;

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 816, h = 688;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, i18n.trw("dlg_help_title").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return;

    run_modal_loop(parent, dlg, st.done);
}

} // namespace aqs
