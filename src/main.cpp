#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include "core/profile_engine.hpp"
#include "platform/win_platform.hpp"
#include "ui/main_window.hpp"
#include "core/cli_mode.hpp"
#include "core/agy_cli_quota.hpp"
#include "core/i18n.hpp"
#include "core/version.hpp"
#include "ui/theme.hpp"
#include <shellapi.h>
#include <cwchar>
#include <string>
#include <vector>

namespace {

void write_cli_stdout(const std::string& text) {
    HANDLE hout = GetStdHandle(STD_OUTPUT_HANDLE);
    bool attached = false;
    if (!hout || hout == INVALID_HANDLE_VALUE || GetFileType(hout) == FILE_TYPE_UNKNOWN) {
        attached = (AttachConsole(ATTACH_PARENT_PROCESS) != FALSE);
        hout = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (hout && hout != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hout, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    }
    if (attached) FreeConsole();
}

bool has_cli_flag(const std::vector<std::string>& args, const char* a, const char* b) {
    for (const auto& x : args) {
        if (x == a || (b && x == b)) return true;
    }
    return false;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    // Enable crisp Per-Monitor V2 DPI awareness on Windows 10/11 (dynamic lookup for compatibility)
    {
        using SetDpiCtxFn = BOOL (WINAPI *)(DPI_AWARENESS_CONTEXT);
        HMODULE hUser = GetModuleHandleW(L"user32.dll");
        if (hUser) {
            auto fn = reinterpret_cast<SetDpiCtxFn>(
                reinterpret_cast<void*>(GetProcAddress(hUser, "SetProcessDpiAwarenessContext")));
            if (fn) {
                fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            }
        }
    }
    // Read-only CLI flags (--list, --usage [--json], --status, --version, --help)
    // Bypass single-instance mutex so they work cleanly even while the GUI is running.
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        std::vector<std::string> args;
        if (argv) {
            for (int i = 1; i < argc; ++i) {
                int need = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, nullptr, 0, nullptr, nullptr);
                if (need > 1) {
                    std::string s(static_cast<size_t>(need - 1), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, &s[0], need, nullptr, nullptr);
                    args.push_back(std::move(s));
                }
            }
            LocalFree(argv);
        }
        if (!args.empty()) {
            // Fast pure path: --help/-h and --version/-v must not construct ProfileEngine or touch disk
            if (has_cli_flag(args, "--help", "-h")) {
                std::string help_out =
                    std::string("Antigravity Quick Switcher ") + AQS_VERSION_STR + " (read-only CLI)\n"
                    "Usage:\n"
                    "  AntigravityQuickSwitcher.exe --list              List saved accounts\n"
                    "  AntigravityQuickSwitcher.exe --usage [--json]    Show Weekly & 5-Hour quota\n"
                    "  AntigravityQuickSwitcher.exe --status            Show active account & IDE state\n"
                    "  AntigravityQuickSwitcher.exe --version           Print version\n"
                    "  AntigravityQuickSwitcher.exe --help              Show this help\n";
                write_cli_stdout(help_out);
                return 0;
            }
            if (has_cli_flag(args, "--version", "-v")) {
                write_cli_stdout(std::string("Antigravity Quick Switcher ") + AQS_VERSION_STR + "\n");
                return 0;
            }

            aqs::WinPlatformOps cli_plat;
            aqs::ProfileEngine cli_eng(aqs::WinPlatformOps::default_app_storage_dir(), &cli_plat);
            cli_eng.load_config();
            aqs::CliAccountBindingStore cli_binds(cli_eng.storage_root() / "cli_bindings.json");
            cli_binds.load();
            auto cli_res = aqs::run_cli_command(
                args, cli_eng, cli_binds, cli_plat.is_antigravity_running(),
                aqs::current_unix_epoch(), AQS_VERSION_STR);
            if (cli_res.handled) {
                write_cli_stdout(cli_res.output);
                return cli_res.exit_code;
            }
        }
    }

    // Optional safe handoff flag from companion IDE extension: --focus-account <profile_id>
    std::string focus_account_id;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (int i = 1; i + 1 < argc; ++i) {
                if (std::wcscmp(argv[i], L"--focus-account") == 0) {
                    int need = WideCharToMultiByte(CP_UTF8, 0, argv[i + 1], -1, nullptr, 0, nullptr, nullptr);
                    if (need > 1) {
                        focus_account_id.assign(static_cast<size_t>(need - 1), '\0');
                        WideCharToMultiByte(CP_UTF8, 0, argv[i + 1], -1, &focus_account_id[0], need, nullptr, nullptr);
                    }
                    break;
                }
            }
            LocalFree(argv);
        }
    }

    // Prevent multiple concurrent instances from racing on profile files
    HANDLE single_mutex = CreateMutexW(nullptr, TRUE, L"Local\\AntigravityQuickSwitcher3Mutex");
    if (single_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"AntigravityQuickSwitcher3Wnd", nullptr);
        if (existing) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
            if (!focus_account_id.empty()) {
                COPYDATASTRUCT cds{};
                cds.dwData = 0xA951;
                cds.cbData = static_cast<DWORD>(focus_account_id.size() + 1);
                cds.lpData = const_cast<char*>(focus_account_id.c_str());
                SendMessageW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds));
            }
        }
        CloseHandle(single_mutex);
        return 0;
    }

    HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    Gdiplus::GdiplusStartupInput gdi_in;
    ULONG_PTR gdi_token = 0;
    if (Gdiplus::GdiplusStartup(&gdi_token, &gdi_in, nullptr) != Gdiplus::Ok) {
        if (SUCCEEDED(hr_com)) CoUninitialize();
        if (single_mutex) CloseHandle(single_mutex);
        return 1;
    }

    aqs::WinPlatformOps platform;
    aqs::ProfileEngine engine(aqs::WinPlatformOps::default_app_storage_dir(), &platform);
    engine.load_config();

    int exit_code = 0;
    {
        aqs::MainWindow win(engine, platform);
        if (win.create(hInstance, nCmdShow)) {
            if (!focus_account_id.empty()) {
                win.focus_and_switch_account(focus_account_id);
            }
            exit_code = win.run_message_loop();
        }
    }

    aqs::theme::shutdown_fonts();
    Gdiplus::GdiplusShutdown(gdi_token);
    if (SUCCEEDED(hr_com)) CoUninitialize();
    if (single_mutex) CloseHandle(single_mutex);
    return exit_code;
}
