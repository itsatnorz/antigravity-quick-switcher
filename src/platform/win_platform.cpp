#include "win_platform.hpp"
#include "../core/i18n.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wincred.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace aqs {

namespace {

std::wstring to_lower_w(std::wstring s) {
    for (auto& ch : s) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return s;
}

bool is_antigravity_process_name(const std::wstring& exe_name) {
    std::wstring low = to_lower_w(exe_name);
    return low == L"antigravity ide.exe" || low == L"antigravity.exe";
}

bool is_verified_antigravity_process_path(DWORD pid) {
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return false;
    wchar_t buf[1024] = {};
    DWORD len = static_cast<DWORD>(std::size(buf));
    bool ok = (QueryFullProcessImageNameW(hp, 0, buf, &len) != FALSE);
    CloseHandle(hp);
    if (!ok || len == 0) return false;
    std::wstring low = to_lower_w(std::wstring(buf, len));
    if (low.find(L"quickswitcher") != std::wstring::npos) return false;
    return (low.find(L"\\antigravity ide\\antigravity ide.exe") != std::wstring::npos ||
            low.find(L"\\antigravity\\antigravity.exe") != std::wstring::npos ||
            low.find(L"\\antigravity ide\\antigravity.exe") != std::wstring::npos);
}

std::vector<DWORD> find_antigravity_pids() {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (is_antigravity_process_name(pe.szExeFile) &&
                is_verified_antigravity_process_path(pe.th32ProcessID)) {
                pids.push_back(pe.th32ProcessID);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pids;
}

struct EnumCloseCtx {
    const std::vector<DWORD>* pids;
};

BOOL CALLBACK close_matching_windows_cb(HWND hwnd, LPARAM lparam) {
    auto* ctx = reinterpret_cast<EnumCloseCtx*>(lparam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (std::find(ctx->pids->begin(), ctx->pids->end(), pid) != ctx->pids->end()) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    return TRUE;
}

std::wstring get_known_folder(REFKNOWNFOLDERID rfid) {
    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(rfid, 0, nullptr, &path)) && path) {
        result = path;
        CoTaskMemFree(path);
    }
    return result;
}

bool is_antigravity_cred_target(const std::wstring& target) {
    std::wstring low = to_lower_w(target);
    if (low.find(L"quickswitcher") != std::wstring::npos) return false;
    return low == L"gemini:antigravity" ||
           low == L"gemini/antigravity" ||
           low == L"antigravity:gemini" ||
           low.rfind(L"antigravity:", 0) == 0 ||
           low.rfind(L"antigravity/", 0) == 0;
}

} // namespace

fs::path WinPlatformOps::default_app_storage_dir() {
    wchar_t override_buf[32768]{};
    DWORD n = GetEnvironmentVariableW(L"AQS_STORAGE_DIR", override_buf, 32768);
    if (n > 0 && n < 32768) {
        fs::path ov(std::wstring(override_buf, n));
        if (ov.is_absolute()) {
            return ov;
        }
    }
    std::wstring local = get_known_folder(FOLDERID_LocalAppData);
    if (local.empty()) {
        return fs::current_path() / "AntigravityQuickSwitcherData";
    }
    return fs::path(local) / L"AntigravityQuickSwitcher";
}

bool WinPlatformOps::is_antigravity_running() const {
    return !find_antigravity_pids().empty();
}

bool WinPlatformOps::close_antigravity_safely(int timeout_ms) {
    auto pids = find_antigravity_pids();
    if (pids.empty()) return true;

    // 1. Politely request all Antigravity IDE windows to close via WM_CLOSE
    EnumCloseCtx ctx{&pids};
    EnumWindows(close_matching_windows_cb, reinterpret_cast<LPARAM>(&ctx));

    int waited = 0;
    const int step_ms = 250;
    while (waited < timeout_ms) {
        Sleep(step_ms);
        waited += step_ms;
        if (find_antigravity_pids().empty()) {
            // Brief grace pause so SQLite WAL/SHM handles flush cleanly
            Sleep(300);
            return true;
        }
    }

    // 2. Graceful timeout expired; terminate remaining child/renderer processes cleanly
    pids = find_antigravity_pids();
    for (DWORD pid : pids) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (h) {
            TerminateProcess(h, 0);
            WaitForSingleObject(h, 2000);
            CloseHandle(h);
        }
    }

    Sleep(350);
    return find_antigravity_pids().empty();
}

bool WinPlatformOps::launch_antigravity(const std::string& exe_path,
                                        const std::vector<std::string>& args) {
    std::wstring wexe = utf8_to_wide(exe_path);
    DWORD attr = wexe.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(wexe.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }

    std::wstring cmd = L"\"" + wexe + L"\"";
    for (const auto& a : args) {
        std::wstring wa = utf8_to_wide(a);
        wa.erase(std::remove_if(wa.begin(), wa.end(), [](wchar_t c) {
            return c == L'"' || c == L'\r' || c == L'\n';
        }), wa.end());
        cmd += L" \"" + wa + L"\"";
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back(L'\0');

    std::wstring work_dir = fs::path(wexe).parent_path().wstring();
    BOOL ok = CreateProcessW(
        wexe.c_str(),
        cmd_buf.data(),
        nullptr,
        nullptr,
        FALSE,
        DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
        nullptr,
        work_dir.empty() ? nullptr : work_dir.c_str(),
        &si,
        &pi);

    if (!ok) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

std::string WinPlatformOps::detect_antigravity_exe() const {
    std::vector<std::wstring> candidates;

    // 2. Current user's %LOCALAPPDATA%
    std::wstring local = get_known_folder(FOLDERID_LocalAppData);
    if (!local.empty()) {
        candidates.push_back(local + L"\\Programs\\Antigravity IDE\\Antigravity IDE.exe");
        candidates.push_back(local + L"\\Programs\\Antigravity\\Antigravity.exe");
    }

    // 3. System-wide Program Files
    std::wstring prog = get_known_folder(FOLDERID_ProgramFiles);
    if (!prog.empty()) {
        candidates.push_back(prog + L"\\Antigravity IDE\\Antigravity IDE.exe");
        candidates.push_back(prog + L"\\Antigravity\\Antigravity.exe");
    }

    for (const auto& c : candidates) {
        DWORD attr = GetFileAttributesW(c.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            return wide_to_utf8(c);
        }
    }

    // Default to known path so user can immediately see/adjust it in Settings
    return candidates.empty() ? "" : wide_to_utf8(candidates.front());
}

std::string WinPlatformOps::detect_antigravity_data_dir() const {
    std::wstring roaming = get_known_folder(FOLDERID_RoamingAppData);
    if (roaming.empty()) return "";

    std::vector<std::wstring> candidates = {
        roaming + L"\\Antigravity IDE",
        roaming + L"\\antigravity-ide",
        roaming + L"\\Antigravity"
    };

    for (const auto& c : candidates) {
        DWORD attr = GetFileAttributesW(c.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            return wide_to_utf8(c);
        }
    }

    return wide_to_utf8(candidates.front());
}

bool WinPlatformOps::capture_protected_credential(CredentialSnapshot& out_snap) const {
    out_snap = CredentialSnapshot{};
    DWORD count = 0;
    PCREDENTIALW* creds = nullptr;
    if (!CredEnumerateW(nullptr, 0, &count, &creds) || !creds) {
        return true; // Not an error if no matching keyring entry exists
    }

    bool ok = true;
    for (DWORD i = 0; i < count; ++i) {
        if (!creds[i] || !creds[i]->TargetName) continue;
        std::wstring target(creds[i]->TargetName);
        if (!is_antigravity_cred_target(target)) continue;

        if (creds[i]->CredentialBlob && creds[i]->CredentialBlobSize > 0) {
            DATA_BLOB in_blob{};
            in_blob.pbData = creds[i]->CredentialBlob;
            in_blob.cbData = creds[i]->CredentialBlobSize;

            DATA_BLOB out_blob{};
            // Encrypt locally with Windows DPAPI tied to current Windows user account
            if (CryptProtectData(&in_blob, L"AQS3", nullptr, nullptr, nullptr,
                                 CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
                out_snap.present = true;
                out_snap.target_name = wide_to_utf8(target);
                out_snap.protected_blob.assign(out_blob.pbData,
                                               out_blob.pbData + out_blob.cbData);
                LocalFree(out_blob.pbData);
            } else {
                ok = false;
            }
        }
        break;
    }

    for (DWORD i = 0; i < count; ++i) {
        if (creds[i] && creds[i]->CredentialBlob && creds[i]->CredentialBlobSize > 0) {
            SecureZeroMemory(creds[i]->CredentialBlob, creds[i]->CredentialBlobSize);
        }
    }
    CredFree(creds);
    return ok;
}

bool WinPlatformOps::restore_protected_credential(const CredentialSnapshot& snap) const {
    if (!snap.present || snap.protected_blob.empty() || snap.target_name.empty()) {
        return true;
    }
    std::wstring wtarget_chk = utf8_to_wide(snap.target_name);
    if (!is_antigravity_cred_target(wtarget_chk)) {
        return false;
    }

    DATA_BLOB in_blob{};
    in_blob.pbData = const_cast<BYTE*>(snap.protected_blob.data());
    in_blob.cbData = static_cast<DWORD>(snap.protected_blob.size());

    DATA_BLOB out_blob{};
    if (!CryptUnprotectData(&in_blob, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        return false;
    }

    std::wstring wtarget = utf8_to_wide(snap.target_name);
    std::wstring wuser = L"antigravity";

    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(wtarget.c_str());
    cred.CredentialBlobSize = out_blob.cbData;
    cred.CredentialBlob = out_blob.pbData;
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName = const_cast<LPWSTR>(wuser.c_str());

    BOOL written = CredWriteW(&cred, 0);
    // Wipe decrypted buffer from memory immediately
    SecureZeroMemory(out_blob.pbData, out_blob.cbData);
    LocalFree(out_blob.pbData);
    return written != FALSE;
}

bool WinPlatformOps::clear_active_credential() const {
    DWORD count = 0;
    PCREDENTIALW* creds = nullptr;
    if (!CredEnumerateW(nullptr, 0, &count, &creds) || !creds) {
        return true;
    }
    for (DWORD i = 0; i < count; ++i) {
        if (!creds[i] || !creds[i]->TargetName) continue;
        if (is_antigravity_cred_target(creds[i]->TargetName)) {
            CredDeleteW(creds[i]->TargetName, creds[i]->Type, 0);
        }
    }
    CredFree(creds);
    return true;
}

} // namespace aqs
