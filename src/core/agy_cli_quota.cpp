#include "agy_cli_quota.hpp"
#include "i18n.hpp"
#include "json_mini.hpp"
#include "task_checkpoint.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <cwchar>
#include <fstream>
#include <regex>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace aqs {

namespace {

std::string to_lower_copy(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string trim_copy(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

int64_t days_from_civil(int y, unsigned m, unsigned d) {
    y -= (m <= 2) ? 1 : 0;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? static_cast<unsigned>(-3) : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

int64_t parse_iso8601_utc_epoch(const std::string& iso) {
    static const std::regex kIsoRe(R"(^(\d{4})-(\d{2})-(\d{2})[Tt ](\d{2}):(\d{2}):(\d{2})(?:\.\d+)?[Zz]$)");
    std::smatch m;
    if (!std::regex_match(iso, m, kIsoRe)) return -1;
    int yr = std::stoi(m[1].str());
    unsigned mo = static_cast<unsigned>(std::stoi(m[2].str()));
    unsigned dy = static_cast<unsigned>(std::stoi(m[3].str()));
    int hh = std::stoi(m[4].str());
    int mm = std::stoi(m[5].str());
    int ss = std::stoi(m[6].str());
    if (mo < 1 || mo > 12 || dy < 1 || dy > 31 || hh > 23 || mm > 59 || ss > 60) return -1;
    int64_t days = days_from_civil(yr, mo, dy);
    return days * 86400 + hh * 3600 + mm * 60 + ss;
}

int parse_duration_seconds_loose(const std::string& text) {
    if (text.empty()) return -1;
    std::string low = to_lower_copy(text);
    int64_t total = 0;
    bool matched = false;
    static const std::regex kDurRe(R"((\d+)\s*(d|day|days|h|hr|hrs|hour|hours|m|min|mins|minute|minutes|s|sec|secs))");
    auto begin = std::sregex_iterator(low.begin(), low.end(), kDurRe);
    auto end = std::sregex_iterator();
    constexpr int64_t kMaxDurationSec = 365LL * 86400;
    for (auto it = begin; it != end; ++it) {
        int64_t val = 0;
        try {
            val = std::stoll((*it)[1].str());
        } catch (...) {
            return -1;
        }
        if (val < 0 || val > 36500000LL) return -1;
        std::string u = (*it)[2].str();
        matched = true;
        if (u[0] == 'd') total += val * 86400;
        else if (u[0] == 'h') total += val * 3600;
        else if (u[0] == 'm') total += val * 60;
        else if (u[0] == 's') total += val;
        if (total > kMaxDurationSec) return -1;
    }
    return matched ? static_cast<int>(total) : -1;
}

int extract_pct_from_obj(const JsonValue& obj) {
    const char* pct_keys[] = {
        "remaining_pct", "remainingPercent", "remainingPercentage",
        "percentRemaining", "remaining", "pct", "percent"
    };
    for (const char* k : pct_keys) {
        if (const JsonValue* v = obj.get(k); v && v->is_number()) {
            double d = v->num_val;
            if (d >= 0.0 && d <= 1.0 && std::string(k) == "remaining") {
                return std::clamp(static_cast<int>(std::lround(d * 100.0)), 0, 100);
            }
            if (d >= 0.0 && d <= 100.0) {
                return std::clamp(static_cast<int>(std::lround(d)), 0, 100);
            }
        }
    }
    const char* frac_keys[] = { "remainingFraction", "remaining_fraction", "fractionRemaining" };
    for (const char* k : frac_keys) {
        if (const JsonValue* v = obj.get(k); v && v->is_number()) {
            double d = v->num_val;
            if (d >= 0.0 && d <= 1.0) {
                return std::clamp(static_cast<int>(std::lround(d * 100.0)), 0, 100);
            }
        }
    }
    return -1;
}

int64_t extract_reset_epoch_from_obj(const JsonValue& obj, int64_t now_epoch, bool& is_exact) {
    is_exact = false;
    const char* iso_keys[] = { "reset_time", "resetTime", "reset_at", "resetAt" };
    for (const char* k : iso_keys) {
        std::string s = obj.get_string(k);
        if (!s.empty()) {
            int64_t ep = parse_iso8601_utc_epoch(s);
            if (ep > 0) {
                is_exact = true;
                return ep;
            }
        }
    }
    const char* epoch_keys[] = { "resetAtEpoch", "reset_at_epoch", "resetTimestamp" };
    for (const char* k : epoch_keys) {
        if (const JsonValue* v = obj.get(k); v && v->is_number() && std::isfinite(v->num_val) && v->num_val > 1000000000.0 && v->num_val < 4102444800.0) {
            is_exact = true;
            return static_cast<int64_t>(std::llround(v->num_val));
        }
    }
    const char* sec_keys[] = {
        "reset_in_seconds", "resetInSeconds", "resetsInSeconds", "secondsUntilReset"
    };
    for (const char* k : sec_keys) {
        if (const JsonValue* v = obj.get(k); v && v->is_number() && std::isfinite(v->num_val) && v->num_val >= 0.0 && v->num_val <= 31536000.0) {
            return now_epoch + static_cast<int64_t>(std::llround(v->num_val));
        }
    }
    const char* str_keys[] = { "resetsIn", "resetIn", "reset_in", "resetLabel", "description" };
    for (const char* k : str_keys) {
        std::string s = obj.get_string(k);
        if (!s.empty()) {
            int secs = parse_duration_seconds_loose(s);
            if (secs >= 0) return now_epoch + secs;
        }
    }
    return 0;
}

void fill_bucket_from_obj(const JsonValue& obj, QuotaBucket& bucket, int64_t now_epoch) {
    int pct = extract_pct_from_obj(obj);
    if (pct >= 0) {
        bucket.remaining_pct = pct;
        bucket.pct_provenance = QuotaProvenance::VerifiedLocalConfig;
    }
    bool is_exact = false;
    int64_t reset_ep = extract_reset_epoch_from_obj(obj, now_epoch, is_exact);
    if (reset_ep > 0) {
        bucket.reset_at_epoch = reset_ep;
        bucket.reset_provenance = is_exact ? QuotaProvenance::VerifiedLocalConfig
                                           : QuotaProvenance::Estimated;
    }
}

void parse_groups_array(const JsonValue* groups_arr, QuotaSnapshot& snap, int64_t captured_epoch) {
    if (!groups_arr || !groups_arr->is_array()) return;
    for (const auto& grp : groups_arr->arr_val) {
        if (!grp.is_object()) continue;
        const JsonValue* buckets = grp.get("buckets");
        if (!buckets || !buckets->is_array()) continue;
        for (const auto& b : buckets->arr_val) {
            if (!b.is_object()) continue;
            std::string tag = to_lower_copy(b.get_string("window") + " " +
                                            b.get_string("id") + " " +
                                            b.get_string("name"));
            if (tag.find("week") != std::string::npos) {
                if (!snap.weekly.has_pct()) {
                    fill_bucket_from_obj(b, snap.weekly, captured_epoch);
                }
            } else if (tag.find("5h") != std::string::npos ||
                       tag.find("five") != std::string::npos ||
                       tag.find("5-hour") != std::string::npos ||
                       tag.find("5 hour") != std::string::npos) {
                if (!snap.five_hour.has_pct()) {
                    fill_bucket_from_obj(b, snap.five_hour, captured_epoch);
                }
            }
        }
    }
}

std::string safe_excerpt(const std::string& s, size_t max_len = 220) {
    std::string clean = redact_sensitive_text(s);
    if (clean.size() > max_len) clean = clean.substr(0, max_len) + "...";
    return clean;
}

#ifdef _WIN32
void drain_pipe_nonblocking(HANDLE pipe_r, std::string& out_str) {
    char buf[4096];
    DWORD avail = 0;
    while (PeekNamedPipe(pipe_r, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
        DWORD to_read = (avail < sizeof(buf)) ? avail : static_cast<DWORD>(sizeof(buf));
        DWORD bytes_read = 0;
        if (!ReadFile(pipe_r, buf, to_read, &bytes_read, nullptr) || bytes_read == 0) break;
        if (out_str.size() < 256 * 1024) {
            out_str.append(buf, bytes_read);
        }
    }
}

bool ends_with_ci(const std::wstring& s, const wchar_t* suffix) {
    size_t slen = wcslen(suffix);
    if (s.size() < slen) return false;
    size_t off = s.size() - slen;
    for (size_t i = 0; i < slen; ++i) {
        wchar_t a = s[off + i];
        wchar_t b = suffix[i];
        if (a >= L'A' && a <= L'Z') a = static_cast<wchar_t>(a - L'A' + L'a');
        if (b >= L'A' && b <= L'Z') b = static_cast<wchar_t>(b - L'A' + L'a');
        if (a != b) return false;
    }
    return true;
}

std::vector<std::wstring> agy_fallback_candidates_win() {
    std::vector<std::wstring> candidates;
    wchar_t local_app[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring la(local_app);
        candidates.push_back(la + L"\\agy\\bin\\agy.exe");
        candidates.push_back(la + L"\\Programs\\Antigravity IDE\\bin\\agy.cmd");
        candidates.push_back(la + L"\\Programs\\Antigravity IDE\\resources\\app\\bin\\agy.cmd");
    }
    wchar_t user_prof[MAX_PATH] = {};
    DWORD u = GetEnvironmentVariableW(L"USERPROFILE", user_prof, MAX_PATH);
    if (u > 0 && u < MAX_PATH) {
        candidates.push_back(std::wstring(user_prof) + L"\\.antigravity\\bin\\agy.exe");
    }
    return candidates;
}

std::wstring resolve_agy_executable_win() {
    wchar_t found_buf[MAX_PATH] = {};
    if (SearchPathW(nullptr, L"agy", L".exe", MAX_PATH, found_buf, nullptr) > 0) {
        return std::wstring(found_buf);
    }
    if (SearchPathW(nullptr, L"agy", L".cmd", MAX_PATH, found_buf, nullptr) > 0) {
        return std::wstring(found_buf);
    }
    for (const auto& cand : agy_fallback_candidates_win()) {
        DWORD attr = GetFileAttributesW(cand.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            return cand;
        }
    }
    return L"";
}

bool run_agy_args_win_once(const std::wstring& exe_path,
                           const std::wstring& args,
                           DWORD timeout_ms,
                           std::string& out_stdout,
                           std::string& out_diag,
                           bool& out_found) {
    out_stdout.clear();
    out_diag.clear();
    out_found = false;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE out_r = nullptr, out_w = nullptr;
    HANDLE err_r = nullptr, err_w = nullptr;
    if (!CreatePipe(&out_r, &out_w, &sa, 0)) {
        out_diag = "CreatePipe(stdout) failed";
        return false;
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);

    if (!CreatePipe(&err_r, &err_w, &sa, 0)) {
        CloseHandle(out_r);
        CloseHandle(out_w);
        out_diag = "CreatePipe(stderr) failed";
        return false;
    }
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    HANDLE nul_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = (nul_in != INVALID_HANDLE_VALUE) ? nul_in : nullptr;
    si.hStdOutput = out_w;
    si.hStdError = err_w;

    PROCESS_INFORMATION pi{};
    std::wstring cmd;
    if (ends_with_ci(exe_path, L".cmd") || ends_with_ci(exe_path, L".bat")) {
        for (wchar_t c : args) {
            if (c == L'&' || c == L'|' || c == L';' || c == L'<' || c == L'>' ||
                c == L'^' || c == L'\r' || c == L'\n' || c == L'"') {
                CloseHandle(out_r);
                CloseHandle(out_w);
                CloseHandle(err_r);
                CloseHandle(err_w);
                if (nul_in != INVALID_HANDLE_VALUE) CloseHandle(nul_in);
                out_diag = "Unsafe characters rejected for cmd wrapper";
                return false;
            }
        }
        wchar_t comspec[MAX_PATH] = {};
        DWORD cs_len = GetEnvironmentVariableW(L"COMSPEC", comspec, MAX_PATH);
        std::wstring cmd_exe = (cs_len > 0 && cs_len < MAX_PATH) ? std::wstring(comspec) : L"cmd.exe";
        cmd = L"\"" + cmd_exe + L"\" /D /S /C \"\"" + exe_path + L"\" " + args + L"\"";
    } else {
        cmd = L"\"" + exe_path + L"\" " + args;
    }
    std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back(L'\0');

    BOOL ok = CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(out_w);
    CloseHandle(err_w);
    if (nul_in != INVALID_HANDLE_VALUE) CloseHandle(nul_in);
    if (!ok) {
        DWORD le = GetLastError();
        CloseHandle(out_r);
        CloseHandle(err_r);
        out_found = false;
        out_diag = "CreateProcessW failed (err=" + std::to_string(le) + ")";
        return false;
    }
    out_found = true;

    std::string out_stderr;
    DWORD start_tick = GetTickCount();
    bool timed_out = false;
    for (;;) {
        drain_pipe_nonblocking(out_r, out_stdout);
        drain_pipe_nonblocking(err_r, out_stderr);
        DWORD wait_res = WaitForSingleObject(pi.hProcess, 40);
        if (wait_res == WAIT_OBJECT_0) {
            drain_pipe_nonblocking(out_r, out_stdout);
            drain_pipe_nonblocking(err_r, out_stderr);
            break;
        }
        if (GetTickCount() - start_tick > timeout_ms) {
            timed_out = true;
            TerminateProcess(pi.hProcess, 1);
            break;
        }
    }

    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(out_r);
    CloseHandle(err_r);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (timed_out || exit_code != 0 || out_stdout.empty()) {
        std::ostringstream oss;
        oss << "exit=" << exit_code
            << ", timeout=" << (timed_out ? "yes" : "no")
            << ", stdout_len=" << out_stdout.size()
            << ", stderr_len=" << out_stderr.size();
        if (!out_stderr.empty()) oss << "\nstderr: " << safe_excerpt(out_stderr);
        if (!out_stdout.empty()) oss << "\nstdout: " << safe_excerpt(out_stdout);
        out_diag = oss.str();
    }
    return (!timed_out && exit_code == 0);
}
#endif

bool run_agy_subcommand(const std::string& agy_executable,
                        const std::string& subargs,
                        int timeout_ms,
                        std::string& out_stdout,
                        std::string& out_diag,
                        bool& out_found) {
    out_stdout.clear();
    out_diag.clear();
    out_found = false;
    if (agy_executable.empty()) return false;

#ifdef _WIN32
    std::wstring wargs(subargs.begin(), subargs.end());
    std::wstring wexe = (agy_executable == "agy")
        ? resolve_agy_executable_win()
        : utf8_to_wide(agy_executable);
    if (wexe.empty()) {
        out_found = false;
        out_diag = "agy CLI not found in PATH or fallback locations";
        return false;
    }
    return run_agy_args_win_once(wexe, wargs, static_cast<DWORD>(timeout_ms), out_stdout, out_diag, out_found);
#else
    (void)timeout_ms;
    for (char c : agy_executable) {
        if (c == ';' || c == '&' || c == '|' || c == '`' || c == '$' || c == '\n' || c == '\r') {
            return false;
        }
    }
    std::string cmd = "\"" + agy_executable + "\" " + subargs + " 2>/dev/null";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return false;
    char buf[4096];
    while (fgets(buf, sizeof(buf), pipe)) {
        if (out_stdout.size() > 256 * 1024) break;
        out_stdout += buf;
    }
    int rc = pclose(pipe);
    out_found = (rc != 127 && rc != (127 << 8));
    if (rc != 0) out_diag = "rc=" + std::to_string(rc);
    return (rc == 0);
#endif
}

bool write_text_atomic_local(const std::filesystem::path& target, const std::string& content) {
    std::error_code ec;
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
#ifdef _WIN32
    if (!MoveFileExW(tmp.wstring().c_str(), target.wstring().c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
#else
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
#endif
}

} // namespace

std::string parse_agy_login_status_email(const std::string& raw_output) {
    if (raw_output.empty()) return "";
    // Matches e.g.: "Signed in as user@gmail.com (Google OAuth)." or masked "ata****a@gmail.com"
    static const std::regex kEmailRe(R"(([A-Za-z0-9._%+\-*]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,}))");
    std::smatch m;
    if (std::regex_search(raw_output, m, kEmailRe)) {
        return to_lower_copy(trim_copy(m[1].str()));
    }
    return "";
}

std::string fetch_agy_signed_in_email(const std::string& agy_executable) {
    std::string out, diag;
    bool found = false;
    if (!run_agy_subcommand(agy_executable, "login --status", 12000, out, diag, found)) {
        // Still try parsing if stdout contained the email
        if (out.empty()) return "";
    }
    return parse_agy_login_status_email(out);
}

AgyCliQuotaResult parse_agy_usage_output(const std::string& raw_output,
                                         int64_t captured_epoch,
                                         const std::string& captured_iso) {
    AgyCliQuotaResult res;
    res.cli_found = true;
    res.snapshot.captured_at_epoch = captured_epoch;
    res.snapshot.captured_at_iso = captured_iso;

    if (raw_output.empty()) {
        res.error_code = "parse_empty";
        return res;
    }
    res.raw_excerpt = safe_excerpt(raw_output);

    size_t first_brace = raw_output.find('{');
    if (first_brace != std::string::npos) {
        try {
            JsonValue root = JsonParser::parse(raw_output.substr(first_brace));
            if (root.is_object()) {
                for (const char* pk : {"plan", "planName", "plan_name", "tier"}) {
                    std::string pn = root.get_string(pk);
                    if (!pn.empty()) {
                        res.snapshot.plan_name = pn;
                        res.snapshot.plan_provenance = QuotaProvenance::VerifiedLocalConfig;
                        break;
                    }
                }

                if (const JsonValue* cmd = root.get("command"); cmd && cmd->is_object()) {
                    if (const JsonValue* data = cmd->get("data"); data && data->is_object()) {
                        parse_groups_array(data->get("groups"), res.snapshot, captured_epoch);
                    }
                }
                if (const JsonValue* data = root.get("data"); data && data->is_object()) {
                    parse_groups_array(data->get("groups"), res.snapshot, captured_epoch);
                }
                parse_groups_array(root.get("groups"), res.snapshot, captured_epoch);

                for (const char* wk : {"weekly", "weeklyLimit", "weekly_limit", "weeklyQuota"}) {
                    if (const JsonValue* obj = root.get(wk); obj && obj->is_object()) {
                        if (!res.snapshot.weekly.has_pct()) {
                            fill_bucket_from_obj(*obj, res.snapshot.weekly, captured_epoch);
                        }
                        break;
                    }
                }
                for (const char* fk : {"fiveHour", "five_hour", "fiveHourLimit", "five_hour_limit", "fiveHourQuota"}) {
                    if (const JsonValue* obj = root.get(fk); obj && obj->is_object()) {
                        if (!res.snapshot.five_hour.has_pct()) {
                            fill_bucket_from_obj(*obj, res.snapshot.five_hour, captured_epoch);
                        }
                        break;
                    }
                }

                for (const char* ak : {"quotas", "modelGroups", "model_groups", "models"}) {
                    const JsonValue* arr = root.get(ak);
                    if (!arr || !arr->is_array()) continue;
                    for (const auto& item : arr->arr_val) {
                        if (!item.is_object()) continue;
                        std::string name = to_lower_copy(item.get_string("name") + " " +
                                                         item.get_string("group") + " " +
                                                         item.get_string("window") + " " +
                                                         item.get_string("type"));
                        if (const JsonValue* wk = item.get("weekly"); wk && wk->is_object()) {
                            if (!res.snapshot.weekly.has_pct()) {
                                fill_bucket_from_obj(*wk, res.snapshot.weekly, captured_epoch);
                            }
                        }
                        if (const JsonValue* fh = item.get("fiveHour"); fh && fh->is_object()) {
                            if (!res.snapshot.five_hour.has_pct()) {
                                fill_bucket_from_obj(*fh, res.snapshot.five_hour, captured_epoch);
                            }
                        }
                        if (const JsonValue* fh2 = item.get("five_hour"); fh2 && fh2->is_object()) {
                            if (!res.snapshot.five_hour.has_pct()) {
                                fill_bucket_from_obj(*fh2, res.snapshot.five_hour, captured_epoch);
                            }
                        }
                        if (name.find("week") != std::string::npos && !res.snapshot.weekly.has_pct()) {
                            fill_bucket_from_obj(item, res.snapshot.weekly, captured_epoch);
                        } else if ((name.find("5") != std::string::npos || name.find("five") != std::string::npos) &&
                                   !res.snapshot.five_hour.has_pct()) {
                            fill_bucket_from_obj(item, res.snapshot.five_hour, captured_epoch);
                        }
                    }
                }

                if (res.snapshot.has_any_data()) {
                    res.ok = true;
                    return res;
                }
            }
        } catch (...) {
            // Fall through to text parser
        }
    }

    QuotaSnapshot parsed = parse_models_usage_text(raw_output, captured_epoch, captured_iso);
    if (parsed.has_any_data()) {
        if (parsed.weekly.has_pct()) parsed.weekly.pct_provenance = QuotaProvenance::VerifiedLocalConfig;
        if (parsed.five_hour.has_pct()) parsed.five_hour.pct_provenance = QuotaProvenance::VerifiedLocalConfig;
        res.snapshot = std::move(parsed);
        res.ok = true;
        return res;
    }

    res.error_code = "parse_empty";
    return res;
}

AgyCliQuotaResult fetch_quota_from_agy_cli(int64_t captured_epoch,
                                           const std::string& captured_iso,
                                           const std::string& agy_executable) {
    AgyCliQuotaResult res;
    std::string stdout_text;
    std::string diag_text;
    bool found = false;
    bool ok = run_agy_subcommand(agy_executable, "usage --json", 40000, stdout_text, diag_text, found);
    res.cli_found = found;
    if (!found) {
        res.error_code = kAgyErrorCliNotFound;
        res.raw_excerpt = diag_text;
        return res;
    }
    if (!ok && stdout_text.empty()) {
        res.error_code = "cli_failed";
        res.raw_excerpt = diag_text;
        return res;
    }
    auto parsed = parse_agy_usage_output(stdout_text, captured_epoch, captured_iso);
    if (parsed.ok) {
        parsed.cli_email = fetch_agy_signed_in_email(agy_executable);
    } else if (!diag_text.empty()) {
        parsed.raw_excerpt = diag_text;
    }
    return parsed;
}

// ---------- CliAccountBindingStore ----------

std::string mask_email_for_display(const std::string& email) {
    size_t s = 0, n = email.size();
    while (s < n && std::isspace(static_cast<unsigned char>(email[s]))) ++s;
    while (n > s && std::isspace(static_cast<unsigned char>(email[n - 1]))) --n;
    std::string e = email.substr(s, n - s);
    if (e.empty()) return "";
    size_t at = e.find('@');
    if (at == std::string::npos || at == 0 || at + 1 >= e.size()) return e;
    std::string local = e.substr(0, at);
    std::string domain = e.substr(at); // includes '@'
    if (local.find('*') != std::string::npos) return e; // already masked
    if (local.size() <= 2) {
        return local.substr(0, 1) + "***" + domain;
    }
    if (local.size() <= 4) {
        return local.substr(0, 2) + "***" + domain;
    }
    if (local.size() <= 6) {
        return local.substr(0, 2) + "***" + local.substr(local.size() - 1) + domain;
    }
    // Preserve length cue + last 2 chars so similar-prefix emails of different lengths stay distinct
    size_t hidden = local.size() - 5;
    size_t star_count = std::clamp<size_t>(hidden, 2, 6);
    return local.substr(0, 3) + std::string(star_count, '*') + local.substr(local.size() - 2) + domain;
}

CliAccountBindingStore::CliAccountBindingStore(std::filesystem::path file_path)
    : file_path_(std::move(file_path)) {}

bool CliAccountBindingStore::load() {
    bindings_.clear();
    std::error_code ec;
    if (!std::filesystem::exists(file_path_, ec)) return true;
    std::ifstream ifs(file_path_, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    try {
        JsonValue root = JsonParser::parse(oss.str());
        if (!root.is_object()) return false;
        const JsonValue* b = root.get("bindings");
        if (b && b->is_object()) {
            for (const auto& [k, v] : b->obj_val) {
                if (v.is_string() && !v.str_val.empty()) {
                    bindings_[k] = to_lower_copy(trim_copy(v.str_val));
                }
            }
        }
        return true;
    } catch (...) {
        bindings_.clear();
        return false;
    }
}

bool CliAccountBindingStore::save() const {
    JsonValue root = JsonValue::make_object();
    root.obj_val["version"] = JsonValue::make_number(1);
    JsonValue b = JsonValue::make_object();
    for (const auto& [k, v] : bindings_) {
        b.obj_val[k] = JsonValue::make_string(v);
    }
    root.obj_val["bindings"] = std::move(b);
    return write_text_atomic_local(file_path_, root.dump(2) + "\n");
}

std::string CliAccountBindingStore::bound_email(const std::string& profile_id) const {
    auto it = bindings_.find(profile_id);
    return (it == bindings_.end()) ? "" : it->second;
}

CliBindingCheckResult CliAccountBindingStore::check_binding(const std::string& profile_id,
                                                            const std::string& live_email) const {
    CliBindingCheckResult res;
    std::string norm = to_lower_copy(trim_copy(live_email));
    if (norm.empty()) {
        res.allowed = true; // CLI didn't return an email; caller still enforces active-card + IDE-open lock
        return res;
    }
    // 1. If this card already has a bound email, it MUST match
    auto it = bindings_.find(profile_id);
    if (it != bindings_.end() && !it->second.empty() && it->second != norm) {
        res.allowed = false;
        res.error_code = "card_email_mismatch";
        res.expected_email = it->second;
        return res;
    }
    // 2. No other card may already own this email
    for (const auto& [pid, em] : bindings_) {
        if (pid != profile_id && em == norm) {
            res.allowed = false;
            res.error_code = "owned_by_other_card";
            res.conflicting_card_id = pid;
            res.expected_email = em;
            return res;
        }
    }
    res.allowed = true;
    return res;
}

bool CliAccountBindingStore::bind_email(const std::string& profile_id, const std::string& live_email) {
    std::string norm = to_lower_copy(trim_copy(live_email));
    if (profile_id.empty() || norm.empty()) return false;
    auto chk = check_binding(profile_id, norm);
    if (!chk.allowed) return false;
    bindings_[profile_id] = norm;
    return save();
}

bool CliAccountBindingStore::clear_binding(const std::string& profile_id) {
    bindings_.erase(profile_id);
    return save();
}


bool is_agy_cli_available() {
#ifdef _WIN32
    return !resolve_agy_executable_win().empty();
#else
    return false;
#endif
}

} // namespace aqs
