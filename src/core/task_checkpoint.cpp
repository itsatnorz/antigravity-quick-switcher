#include "task_checkpoint.hpp"
#include "json_mini.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace aqs {

namespace {

struct CmdOutput {
    bool launched = false;
    int exit_code = -1;
    std::string stdout_text;
};

std::string trim_line(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

#ifdef _WIN32
std::wstring quote_win_arg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    bool needs_quote = (arg.find_first_of(L" \t\"") != std::wstring::npos);
    if (!needs_quote) return arg;
    std::wstring out = L"\"";
    size_t bs_count = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++bs_count;
        } else if (c == L'"') {
            out.append(bs_count * 2 + 1, L'\\');
            out.push_back(L'"');
            bs_count = 0;
        } else {
            out.append(bs_count, L'\\');
            bs_count = 0;
            out.push_back(c);
        }
    }
    out.append(bs_count * 2, L'\\');
    out += L"\"";
    return out;
}

std::wstring resolve_exe_without_cwd(const std::string& exe) {
    std::wstring wexe = utf8_to_wide(exe);
    if (wexe.empty()) return L"";
    if (wexe.find(L'\\') != std::wstring::npos || wexe.find(L'/') != std::wstring::npos) {
        DWORD attr = GetFileAttributesW(wexe.c_str());
        return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? wexe : L"";
    }
    wchar_t path_env[32768] = {};
    DWORD plen = GetEnvironmentVariableW(L"PATH", path_env, static_cast<DWORD>(std::size(path_env)));
    if (plen == 0 || plen >= std::size(path_env)) return L"";
    std::wstring pname = wexe;
    if (pname.size() < 4 || (pname.substr(pname.size() - 4) != L".exe" && pname.substr(pname.size() - 4) != L".EXE")) {
        pname += L".exe";
    }
    std::wstring ps(path_env, plen);
    size_t start = 0;
    while (start <= ps.size()) {
        size_t semi = ps.find(L';', start);
        std::wstring dir = (semi == std::wstring::npos) ? ps.substr(start) : ps.substr(start, semi - start);
        while (!dir.empty() && (dir.front() == L'"' || dir.front() == L' ')) dir.erase(dir.begin());
        while (!dir.empty() && (dir.back() == L'"' || dir.back() == L' ')) dir.pop_back();
        if (!dir.empty() && dir != L".") {
            std::wstring cand = dir + (dir.back() == L'\\' ? L"" : L"\\") + pname;
            DWORD attr = GetFileAttributesW(cand.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                return cand;
            }
        }
        if (semi == std::wstring::npos) break;
        start = semi + 1;
    }
    return L"";
}

CmdOutput run_readonly_process(const std::string& exe, const std::vector<std::string>& args, DWORD timeout_ms = 5000) {
    CmdOutput res;
    std::wstring resolved = resolve_exe_without_cwd(exe);
    if (resolved.empty()) return res;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
        return res;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmdline = quote_win_arg(resolved);
    for (const auto& a : args) {
        cmdline += L" ";
        cmdline += quote_win_arg(utf8_to_wide(a));
    }
    std::vector<wchar_t> cmd_buf(cmdline.begin(), cmdline.end());
    cmd_buf.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(
        resolved.c_str(),
        cmd_buf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    CloseHandle(write_pipe);
    if (!ok) {
        CloseHandle(read_pipe);
        return res;
    }

    res.launched = true;
    char buf[4096];
    constexpr size_t kMaxCapture = 256 * 1024;
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    bool timed_out = false;

    while (true) {
        DWORD avail = 0;
        if (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD to_read = std::min<DWORD>(avail, sizeof(buf));
            DWORD got = 0;
            if (ReadFile(read_pipe, buf, to_read, &got, nullptr) && got > 0) {
                if (res.stdout_text.size() < kMaxCapture) {
                    size_t take = std::min(static_cast<size_t>(got), kMaxCapture - res.stdout_text.size());
                    res.stdout_text.append(buf, take);
                }
            }
            continue;
        }
        DWORD wait_res = WaitForSingleObject(pi.hProcess, 25);
        if (wait_res == WAIT_OBJECT_0) {
            // Drain any remaining buffered bytes
            while (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD got = 0;
                if (!ReadFile(read_pipe, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) || got == 0) break;
                if (res.stdout_text.size() < kMaxCapture) {
                    size_t take = std::min(static_cast<size_t>(got), kMaxCapture - res.stdout_text.size());
                    res.stdout_text.append(buf, take);
                }
            }
            break;
        }
        if (GetTickCount64() >= deadline) {
            timed_out = true;
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 1000);
            break;
        }
    }
    CloseHandle(read_pipe);

    DWORD code = timed_out ? 124 : 1;
    if (!timed_out) GetExitCodeProcess(pi.hProcess, &code);
    res.exit_code = static_cast<int>(code);

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return res;
}
#else
CmdOutput run_readonly_process(const std::string& exe, const std::vector<std::string>& args, int timeout_ms = 5000) {
    CmdOutput res;
    int pipefd[2];
    if (pipe(pipefd) != 0) return res;

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return res;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(const_cast<char*>(exe.c_str()));
        for (const auto& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);
        execvp(exe.c_str(), argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    char buf[4096];
    constexpr size_t kMaxCapture = 256 * 1024;
    auto start_tp = std::chrono::steady_clock::now();
    bool timed_out = false;

    while (true) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_tp).count();
        if (elapsed >= timeout_ms) {
            timed_out = true;
            kill(pid, SIGKILL);
            break;
        }
        struct pollfd pfd{};
        pfd.fd = pipefd[0];
        pfd.events = POLLIN;
        int rem = static_cast<int>(std::min<long long>(timeout_ms - elapsed, 50));
        int pr = poll(&pfd, 1, rem);
        if (pr > 0) {
            ssize_t n = read(pipefd[0], buf, sizeof(buf));
            if (n <= 0) break;
            if (res.stdout_text.size() < kMaxCapture) {
                size_t take = std::min(static_cast<size_t>(n), kMaxCapture - res.stdout_text.size());
                res.stdout_text.append(buf, take);
            }
        } else if (pr < 0) {
            break;
        }
    }
    close(pipefd[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    if (timed_out) {
        res.launched = true;
        res.exit_code = 124;
    } else if (WIFEXITED(status)) {
        int code = WEXITSTATUS(status);
        if (code == 127) {
            res.launched = false;
            res.exit_code = 127;
        } else {
            res.launched = true;
            res.exit_code = code;
        }
    }
    return res;
}
#endif

} // namespace

bool is_sensitive_repo_filename(const std::string& rel_path) {
    std::string low = rel_path;
    for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    size_t sl = low.find_last_of("/\\");
    std::string base = (sl == std::string::npos) ? low : low.substr(sl + 1);
    if (base == ".env" || base.rfind(".env.", 0) == 0) return true;
    if (base == "credentials.json" || base == "secrets.json" || base == "id_rsa" || base == "id_ed25519") return true;
    if (base.find("secret") != std::string::npos && base.find(".example") == std::string::npos) return true;
    auto ends = [&](const char* suf) {
        std::string s(suf);
        return base.size() >= s.size() && base.compare(base.size() - s.size(), s.size(), s) == 0;
    };
    return ends(".pem") || ends(".key") || ends(".p12") || ends(".pfx") || ends(".jks");
}

GitWorkspaceState inspect_git_workspace(const fs::path& project_path,
                                        const std::string& git_executable) {
    GitWorkspaceState st;
    if (project_path.empty()) {
        st.status_note = "No project path provided.";
        return st;
    }

    std::error_code ec;
    if (!fs::exists(project_path, ec) || !fs::is_directory(project_path, ec)) {
        st.status_note = "Project folder does not exist.";
        return st;
    }

    auto u8p = project_path.u8string();
    const std::string path_str(reinterpret_cast<const char*>(u8p.data()), u8p.size());
#ifdef _WIN32
    const std::string null_hooks = "NUL";
#else
    const std::string null_hooks = "/dev/null";
#endif

    // 1. Verify git is available and whether project_path is inside a Git work tree (read-only).
    CmdOutput check = run_readonly_process(git_executable, {"--no-optional-locks", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=" + null_hooks, "-C", path_str, "rev-parse", "--is-inside-work-tree"});
    if (!check.launched) {
        st.git_available = false;
        st.is_git_repo = false;
        st.status_note = "Git executable not found in PATH.";
        return st;
    }

    st.git_available = true;
    if (check.exit_code != 0 || trim_line(check.stdout_text) != "true") {
        st.is_git_repo = false;
        st.status_note = "Folder is not a Git repository.";
        return st;
    }

    st.is_git_repo = true;

    // 2. Current branch (read-only)
    CmdOutput br = run_readonly_process(git_executable, {"--no-optional-locks", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=" + null_hooks, "-C", path_str, "rev-parse", "--abbrev-ref", "HEAD"});
    if (br.launched && br.exit_code == 0) {
        st.branch = trim_line(br.stdout_text);
    } else {
        st.branch = "(unborn/unknown)";
    }

    // 3. Latest commit hash + subject (read-only)
    CmdOutput log = run_readonly_process(git_executable, {"--no-optional-locks", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=" + null_hooks, "-C", path_str, "log", "-1", "--format=%h%x09%s"});
    if (log.launched && log.exit_code == 0) {
        std::string line = trim_line(log.stdout_text);
        size_t tab = line.find('\t');
        if (tab != std::string::npos) {
            st.commit_hash = line.substr(0, tab);
            st.commit_subject = line.substr(tab + 1);
        } else {
            st.commit_hash = line;
        }
    } else {
        st.commit_hash = "(no commits)";
    }

    // 4. Changed files list via porcelain status (read-only)
    CmdOutput por = run_readonly_process(git_executable, {"--no-optional-locks", "-c", "core.fsmonitor=false", "-c", "core.hooksPath=" + null_hooks, "-C", path_str, "status", "--porcelain"});
    if (por.launched && por.exit_code == 0) {
        std::istringstream iss(por.stdout_text);
        std::string line;
        constexpr size_t kMaxFiles = 100;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) {
                st.changed_files.push_back(line);
                if (st.changed_files.size() >= kMaxFiles) break;
            }
        }
    }

    return st;
}

static std::string strip_git_porcelain_prefix(const std::string& raw) {
    std::string fn = raw;
    if (fn.size() >= 3 && fn[2] == ' ' &&
        (fn[0] == '?' || fn[0] == 'M' || fn[0] == 'A' || fn[0] == 'D' ||
         fn[0] == 'R' || fn[0] == 'C' || fn[0] == 'U' || fn[0] == '!' || fn[0] == ' ')) {
        fn = fn.substr(3);
    } else if (fn.size() >= 2 && fn[1] == ' ' &&
               (fn[0] == 'M' || fn[0] == 'A' || fn[0] == 'D' || fn[0] == 'R' || fn[0] == '?')) {
        fn = fn.substr(2);
    }
    while (!fn.empty() && fn.front() == ' ') fn.erase(fn.begin());
    return fn;
}

std::string generate_recovery_prompt(const TaskCheckpoint& cp, bool persian) {
    std::ostringstream oss;
    if (persian) {
        oss << "لطفاً ادامه این تسک را در پروژه زیر پیش ببر:\n\n";
        if (!cp.task_description.empty()) {
            oss << "شرح تسک: " << cp.task_description << "\n";
        }
        if (!cp.project_path.empty()) {
            oss << "مسیر پروژه: " << cp.project_path << "\n";
        }
        if (!cp.account_label.empty()) {
            oss << "حساب قبلی: " << cp.account_label << "\n";
        }
        if (!cp.created_at.empty()) {
            oss << "زمان ثبت چک‌پوینت: " << cp.created_at << "\n";
        }
        if (cp.git.is_git_repo) {
            oss << "شاخه Git: " << cp.git.branch;
            if (!cp.git.commit_hash.empty()) {
                oss << " (آخرین کامیت: " << cp.git.commit_hash;
                if (!cp.git.commit_subject.empty()) oss << " - " << cp.git.commit_subject;
                oss << ")";
            }
            oss << "\n";
            if (!cp.git.changed_files.empty()) {
                oss << "فایل‌های تغییریافته (" << cp.git.changed_files.size() << "):\n";
                for (const auto& f : cp.git.changed_files) {
                    oss << "  - " << strip_git_porcelain_prefix(f) << "\n";
                }
            } else {
                oss << "فایل‌های تغییریافته: تمیز (تغییر ذخیره‌نشده‌ای نیست)\n";
            }
        } else {
            if (!cp.git.status_note.empty()) {
                oss << "وضعیت Git: در دسترس نیست (" << cp.git.status_note << ")\n";
            }
            if (!cp.git.changed_files.empty()) {
                oss << "فایل‌های اخیراً ویرایش‌شده پروژه (" << cp.git.changed_files.size() << "):\n";
                for (const auto& f : cp.git.changed_files) {
                    oss << "  - " << strip_git_porcelain_prefix(f) << "\n";
                }
            }
        }
        if (!cp.last_prompt.empty()) {
            oss << "\nآخرین پرامپت ثبت‌شده:\n" << cp.last_prompt << "\n";
        }
        if (!cp.next_steps.empty()) {
            oss << "\nمراحل بعدی:\n" << cp.next_steps << "\n";
        }
        if (!cp.recovery_notes.empty()) {
            oss << "\nیادداشت‌های بازیابی:\n" << cp.recovery_notes << "\n";
        }
        oss << "\nتوجه: این خلاصه فقط از یادداشت‌های ثبت‌شده کاربر و وضعیت خواندنی Git ساخته شده و تاریخچه پنهان گفتگوی قبلی Antigravity به صورت خودکار بازیابی نمی‌شود.";
        return oss.str();
    }

    oss << "Please continue this task in the following workspace:\n\n";
    if (!cp.task_description.empty()) {
        oss << "Task: " << cp.task_description << "\n";
    }
    if (!cp.project_path.empty()) {
        oss << "Project path: " << cp.project_path << "\n";
    }
    if (!cp.account_label.empty()) {
        oss << "Previous account: " << cp.account_label << "\n";
    }
    if (!cp.created_at.empty()) {
        oss << "Checkpoint recorded at: " << cp.created_at << "\n";
    }
    if (cp.git.is_git_repo) {
        oss << "Git branch: " << cp.git.branch;
        if (!cp.git.commit_hash.empty()) {
            oss << " (latest commit: " << cp.git.commit_hash;
            if (!cp.git.commit_subject.empty()) oss << " - " << cp.git.commit_subject;
            oss << ")";
        }
        oss << "\n";
        if (!cp.git.changed_files.empty()) {
            oss << "Changed files (" << cp.git.changed_files.size() << "):\n";
            for (const auto& f : cp.git.changed_files) {
                oss << "  - " << strip_git_porcelain_prefix(f) << "\n";
            }
        } else {
            oss << "Changed files: clean working tree\n";
        }
    } else {
        if (!cp.git.status_note.empty()) {
            oss << "Git status: unavailable (" << cp.git.status_note << ")\n";
        }
        if (!cp.git.changed_files.empty()) {
            oss << "Recently edited project files (" << cp.git.changed_files.size() << "):\n";
            for (const auto& f : cp.git.changed_files) {
                oss << "  - " << strip_git_porcelain_prefix(f) << "\n";
            }
        }
    }
    if (!cp.last_prompt.empty()) {
        oss << "\nLast prompt:\n" << cp.last_prompt << "\n";
    }
    if (!cp.next_steps.empty()) {
        oss << "\nNext steps:\n" << cp.next_steps << "\n";
    }
    if (!cp.recovery_notes.empty()) {
        oss << "\nRecovery notes:\n" << cp.recovery_notes << "\n";
    }
    oss << "\nNote: This recovery prompt was generated from user-recorded task notes and read-only local Git status; prior hidden Antigravity agent context is not automatically restored.";
    return oss.str();
}

CheckpointStore::CheckpointStore(fs::path file_path)
    : file_path_(std::move(file_path)) {}

bool CheckpointStore::default_atomic_replace(const fs::path& tmp_path, const fs::path& target_path) {
#ifdef _WIN32
    // Safe Windows atomic replacement: NEVER deletes target_path before commit.
    // If MoveFileExW fails, target_path remains completely intact.
    std::wstring tmp_w = tmp_path.wstring();
    std::wstring dst_w = target_path.wstring();
    if (MoveFileExW(tmp_w.c_str(), dst_w.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    return false;
#else
    // POSIX rename(2) atomically replaces target_path without deleting it beforehand.
    std::error_code ec;
    fs::rename(tmp_path, target_path, ec);
    return !ec;
#endif
}

std::string CheckpointStore::current_iso_timestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

std::string CheckpointStore::make_checkpoint_id() {
    static std::atomic<uint32_t> seq{0};
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    std::ostringstream oss;
    oss << "chk_" << std::put_time(&tm_buf, "%Y%m%d_%H%M%S") << "_" << (++seq);
    return oss.str();
}

bool CheckpointStore::load() {
    checkpoints_.clear();
    last_error_.clear();
    std::error_code ec;
    if (!fs::exists(file_path_, ec)) {
        return true; // Fresh store is valid
    }
    std::ifstream ifs(file_path_, std::ios::binary);
    if (!ifs) {
        last_error_ = "read_failed";
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string raw = oss.str();
    if (raw.empty()) return true;

    try {
        JsonValue root = JsonParser::parse(raw);
        if (!root.is_object()) {
            last_error_ = "parse_failed";
            return false;
        }
        const JsonValue* arr = root.get("checkpoints");
        if (!arr || !arr->is_array()) return true;

        for (const auto& item : arr->arr_val) {
            if (!item.is_object()) continue;
            TaskCheckpoint cp;
            cp.id = item.get_string("id");
            cp.created_at = item.get_string("created_at");
            cp.account_id = item.get_string("account_id");
            cp.account_label = item.get_string("account_label");
            cp.project_path = item.get_string("project_path");
            cp.task_description = item.get_string("task_description");
            cp.last_prompt = item.get_string("last_prompt");
            cp.next_steps = item.get_string("next_steps");
            cp.recovery_notes = item.get_string("recovery_notes");

            if (const JsonValue* gv = item.get("git"); gv && gv->is_object()) {
                cp.git.git_available = gv->get_bool("git_available", false);
                cp.git.is_git_repo = gv->get_bool("is_git_repo", false);
                cp.git.branch = gv->get_string("branch");
                cp.git.commit_hash = gv->get_string("commit_hash");
                cp.git.commit_subject = gv->get_string("commit_subject");
                cp.git.status_note = gv->get_string("status_note");
                if (const JsonValue* cf = gv->get("changed_files"); cf && cf->is_array()) {
                    for (const auto& f : cf->arr_val) {
                        if (f.is_string()) cp.git.changed_files.push_back(f.str_val);
                    }
                }
            }
            if (!cp.id.empty()) {
                checkpoints_.push_back(std::move(cp));
            }
        }
        return true;
    } catch (...) {
        last_error_ = "parse_failed";
        return false;
    }
}

bool CheckpointStore::save() const {
    last_error_.clear();
    std::error_code ec;
    if (file_path_.has_parent_path()) {
        fs::create_directories(file_path_.parent_path(), ec);
        if (ec) {
            last_error_ = "dir_create_failed";
            return false;
        }
    }

    JsonValue root = JsonValue::make_object();
    root.obj_val["version"] = JsonValue::make_string("1.0");
    JsonValue arr = JsonValue::make_array();

    for (const auto& cp : checkpoints_) {
        JsonValue item = JsonValue::make_object();
        item.obj_val["id"] = JsonValue::make_string(cp.id);
        item.obj_val["created_at"] = JsonValue::make_string(cp.created_at);
        item.obj_val["account_id"] = JsonValue::make_string(cp.account_id);
        item.obj_val["account_label"] = JsonValue::make_string(cp.account_label);
        item.obj_val["project_path"] = JsonValue::make_string(cp.project_path);
        item.obj_val["task_description"] = JsonValue::make_string(cp.task_description);
        item.obj_val["last_prompt"] = JsonValue::make_string(cp.last_prompt);
        item.obj_val["next_steps"] = JsonValue::make_string(cp.next_steps);
        item.obj_val["recovery_notes"] = JsonValue::make_string(cp.recovery_notes);

        JsonValue gv = JsonValue::make_object();
        gv.obj_val["git_available"] = JsonValue::make_bool(cp.git.git_available);
        gv.obj_val["is_git_repo"] = JsonValue::make_bool(cp.git.is_git_repo);
        gv.obj_val["branch"] = JsonValue::make_string(cp.git.branch);
        gv.obj_val["commit_hash"] = JsonValue::make_string(cp.git.commit_hash);
        gv.obj_val["commit_subject"] = JsonValue::make_string(cp.git.commit_subject);
        gv.obj_val["status_note"] = JsonValue::make_string(cp.git.status_note);

        JsonValue cf = JsonValue::make_array();
        for (const auto& f : cp.git.changed_files) {
            cf.arr_val.push_back(JsonValue::make_string(f));
        }
        gv.obj_val["changed_files"] = std::move(cf);
        item.obj_val["git"] = std::move(gv);

        arr.arr_val.push_back(std::move(item));
    }

    root.obj_val["checkpoints"] = std::move(arr);

    // 1. Write complete payload to temporary file in the same directory.
    //    Never touch or delete file_path_ before replacement succeeds.
    fs::path tmp = file_path_;
    tmp += ".tmp";

    if (fs::is_directory(tmp, ec)) {
        last_error_ = "temp_write_failed";
        return false;
    }

    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            last_error_ = "temp_write_failed";
            return false;
        }
        ofs << root.dump(2) << "\n";
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            std::error_code rm_ec;
            fs::remove(tmp, rm_ec);
            last_error_ = "temp_write_failed";
            return false;
        }
    }

    // 2. Atomically replace file_path_ with tmp without ever deleting file_path_ first.
    bool replaced = replace_fn_ ? replace_fn_(tmp, file_path_)
                                : default_atomic_replace(tmp, file_path_);
    if (!replaced) {
        // Clean up orphaned temp file; previous valid file_path_ remains intact.
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        last_error_ = "replace_failed";
        return false;
    }
    return true;
}

const TaskCheckpoint* CheckpointStore::find(const std::string& id) const {
    for (const auto& cp : checkpoints_) {
        if (cp.id == id) return &cp;
    }
    return nullptr;
}

bool CheckpointStore::add_checkpoint(TaskCheckpoint cp, TaskCheckpoint* out_saved) {
    if (cp.id.empty()) cp.id = make_checkpoint_id();
    if (cp.created_at.empty()) cp.created_at = current_iso_timestamp();
    checkpoints_.insert(checkpoints_.begin(), cp); // newest first
    if (!save()) {
        // Roll back in-memory state so memory matches preserved on-disk state.
        checkpoints_.erase(checkpoints_.begin());
        return false;
    }
    if (out_saved) *out_saved = cp;
    return true;
}

bool CheckpointStore::delete_checkpoint(const std::string& id) {
    auto it = std::find_if(checkpoints_.begin(), checkpoints_.end(),
                           [&](const TaskCheckpoint& cp) { return cp.id == id; });
    if (it == checkpoints_.end()) return false;
    size_t idx = static_cast<size_t>(it - checkpoints_.begin());
    TaskCheckpoint backup = *it;
    checkpoints_.erase(it);
    if (!save()) {
        // Restore in-memory state on persistence failure.
        checkpoints_.insert(checkpoints_.begin() + static_cast<std::ptrdiff_t>(idx), std::move(backup));
        return false;
    }
    return true;
}

bool save_checkpoint_for_ui(const fs::path& storage_root,
                            TaskCheckpoint cp,
                            const I18n& i18n,
                            std::string& out_ui_msg,
                            bool& out_is_error,
                            TaskCheckpoint* out_saved,
                            CheckpointStore::ReplaceFn replace_hook) {
    CheckpointStore store(storage_root / "checkpoints.json");
    if (replace_hook) {
        store.set_replace_hook(std::move(replace_hook));
    }
    if (!store.load()) {
        out_is_error = true;
        out_ui_msg = i18n.tr("chk_save_failed");
        return false;
    }
    if (!store.add_checkpoint(std::move(cp), out_saved)) {
        out_is_error = true;
        out_ui_msg = i18n.tr("chk_save_failed");
        return false;
    }
    out_is_error = false;
    out_ui_msg = i18n.tr("chk_saved_ok");
    return true;
}

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool contains_icase(const std::string& haystack, const std::string& needle_lower) {
    if (needle_lower.empty()) return true;
    return to_lower_ascii(haystack).find(needle_lower) != std::string::npos;
}

JsonValue checkpoint_to_json(const TaskCheckpoint& cp, bool redact) {
    auto clean = [&](const std::string& s) -> std::string {
        return redact ? redact_sensitive_text(s) : s;
    };
    JsonValue item = JsonValue::make_object();
    item.obj_val["id"] = JsonValue::make_string(cp.id);
    item.obj_val["created_at"] = JsonValue::make_string(cp.created_at);
    item.obj_val["account_id"] = JsonValue::make_string(cp.account_id);
    item.obj_val["account_label"] = JsonValue::make_string(cp.account_label);
    item.obj_val["project_path"] = JsonValue::make_string(cp.project_path);
    item.obj_val["task_description"] = JsonValue::make_string(clean(cp.task_description));
    item.obj_val["last_prompt"] = JsonValue::make_string(clean(cp.last_prompt));
    item.obj_val["next_steps"] = JsonValue::make_string(clean(cp.next_steps));
    item.obj_val["recovery_notes"] = JsonValue::make_string(clean(cp.recovery_notes));

    JsonValue gv = JsonValue::make_object();
    gv.obj_val["git_available"] = JsonValue::make_bool(cp.git.git_available);
    gv.obj_val["is_git_repo"] = JsonValue::make_bool(cp.git.is_git_repo);
    gv.obj_val["branch"] = JsonValue::make_string(cp.git.branch);
    gv.obj_val["commit_hash"] = JsonValue::make_string(cp.git.commit_hash);
    gv.obj_val["commit_subject"] = JsonValue::make_string(clean(cp.git.commit_subject));
    gv.obj_val["status_note"] = JsonValue::make_string(cp.git.status_note);

    JsonValue cf = JsonValue::make_array();
    for (const auto& f : cp.git.changed_files) {
        cf.arr_val.push_back(JsonValue::make_string(f));
    }
    gv.obj_val["changed_files"] = std::move(cf);
    item.obj_val["git"] = std::move(gv);
    return item;
}

bool parse_checkpoint_json_item(const JsonValue& item, TaskCheckpoint& cp) {
    if (!item.is_object()) return false;
    cp.id = item.get_string("id");
    if (cp.id.empty()) return false;
    cp.created_at = item.get_string("created_at");
    cp.account_id = item.get_string("account_id");
    cp.account_label = item.get_string("account_label");
    cp.project_path = item.get_string("project_path");
    cp.task_description = item.get_string("task_description");
    cp.last_prompt = item.get_string("last_prompt");
    cp.next_steps = item.get_string("next_steps");
    cp.recovery_notes = item.get_string("recovery_notes");

    if (const JsonValue* gv = item.get("git"); gv && gv->is_object()) {
        cp.git.git_available = gv->get_bool("git_available", false);
        cp.git.is_git_repo = gv->get_bool("is_git_repo", false);
        cp.git.branch = gv->get_string("branch");
        cp.git.commit_hash = gv->get_string("commit_hash");
        cp.git.commit_subject = gv->get_string("commit_subject");
        cp.git.status_note = gv->get_string("status_note");
        if (const JsonValue* cf = gv->get("changed_files"); cf && cf->is_array()) {
            size_t count = 0;
            for (const auto& f : cf->arr_val) {
                if (f.is_string()) {
                    cp.git.changed_files.push_back(f.str_val);
                    if (++count >= 200) break;
                }
            }
        }
    }
    return true;
}

} // namespace

std::string redact_sensitive_text(const std::string& input) {
    if (input.empty()) return input;
    std::string out = input;
    static const std::regex kPatterns[] = {
        std::regex(R"((Bearer\s+)[A-Za-z0-9._\-]{8,})", std::regex::icase),
        std::regex(R"(\b(ghp|gho|ghu|ghs|ghr)_[A-Za-z0-9]{10,}\b)"),
        std::regex(R"(\bsk-[A-Za-z0-9_\-]{12,}\b)"),
        std::regex(R"(\bAIza[0-9A-Za-z_\-]{16,}\b)"),
        std::regex(R"(\bya29\.[0-9A-Za-z_\-\.]{16,}\b)"),
        std::regex(R"(((?:password|passwd|secret|api[_-]?key|access[_-]?token|refresh[_-]?token)\s*[:=]\s*)[^\s,;'"\)\]]{4,})",
                   std::regex::icase)
    };
    out = std::regex_replace(out, kPatterns[0], "$1[REDACTED]");
    out = std::regex_replace(out, kPatterns[1], "[REDACTED_TOKEN]");
    out = std::regex_replace(out, kPatterns[2], "[REDACTED_KEY]");
    out = std::regex_replace(out, kPatterns[3], "[REDACTED_API_KEY]");
    out = std::regex_replace(out, kPatterns[4], "[REDACTED_OAUTH]");
    out = std::regex_replace(out, kPatterns[5], "$1[REDACTED]");
    return out;
}

bool validate_checkpoint_transfer_path(const fs::path& p, std::string& out_reason) {
    out_reason.clear();
    if (p.empty()) {
        out_reason = "empty_path";
        return false;
    }
    // Reject any path traversal component ("..")
    for (const auto& part : p) {
        if (part == "..") {
            out_reason = "path_traversal";
            return false;
        }
    }
    std::string ext = to_lower_ascii(p.extension().string());
    if (ext != ".json") {
        out_reason = "invalid_extension";
        return false;
    }
    std::error_code ec;
    if (fs::is_directory(p, ec)) {
        out_reason = "is_directory";
        return false;
    }
    return true;
}

std::vector<TaskCheckpoint> filter_checkpoints(const std::vector<TaskCheckpoint>& list,
                                               const CheckpointFilter& filter) {
    std::string kw = to_lower_ascii(filter.keyword);
    std::string proj = to_lower_ascii(filter.project_substring);
    std::vector<TaskCheckpoint> out;
    out.reserve(list.size());

    for (const auto& cp : list) {
        if (!filter.account_id.empty() && cp.account_id != filter.account_id) {
            continue;
        }
        if (!proj.empty() && !contains_icase(cp.project_path, proj)) {
            continue;
        }
        if (!kw.empty()) {
            bool matched = contains_icase(cp.task_description, kw) ||
                           contains_icase(cp.last_prompt, kw) ||
                           contains_icase(cp.next_steps, kw) ||
                           contains_icase(cp.recovery_notes, kw) ||
                           contains_icase(cp.project_path, kw) ||
                           contains_icase(cp.account_label, kw) ||
                           contains_icase(cp.git.branch, kw) ||
                           contains_icase(cp.git.commit_subject, kw);
            if (!matched) continue;
        }
        out.push_back(cp);
    }
    return out;
}

bool CheckpointStore::export_to_file(const fs::path& dst_path, std::string& out_error) const {
    out_error.clear();
    if (!validate_checkpoint_transfer_path(dst_path, out_error)) {
        return false;
    }

    std::error_code ec;
    if (dst_path.has_parent_path()) {
        fs::create_directories(dst_path.parent_path(), ec);
        if (ec) {
            out_error = "dir_create_failed";
            return false;
        }
    }

    JsonValue root = JsonValue::make_object();
    root.obj_val["schema"] = JsonValue::make_string("aqs.checkpoints.export");
    root.obj_val["version"] = JsonValue::make_string("1.0");
    root.obj_val["exported_at"] = JsonValue::make_string(current_iso_timestamp());
    root.obj_val["redacted"] = JsonValue::make_bool(true);

    JsonValue arr = JsonValue::make_array();
    for (const auto& cp : checkpoints_) {
        arr.arr_val.push_back(checkpoint_to_json(cp, true));
    }
    root.obj_val["checkpoints"] = std::move(arr);

    fs::path tmp = dst_path;
    tmp += ".tmp";
    if (fs::is_directory(tmp, ec)) {
        out_error = "temp_write_failed";
        return false;
    }
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            out_error = "temp_write_failed";
            return false;
        }
        ofs << root.dump(2) << "\n";
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            std::error_code rm_ec;
            fs::remove(tmp, rm_ec);
            out_error = "temp_write_failed";
            return false;
        }
    }

    bool replaced = replace_fn_ ? replace_fn_(tmp, dst_path)
                                : default_atomic_replace(tmp, dst_path);
    if (!replaced) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        out_error = "replace_failed";
        return false;
    }
    return true;
}

bool CheckpointStore::import_from_file(const fs::path& src_path,
                                       size_t& out_imported_count,
                                       std::string& out_error) {
    out_imported_count = 0;
    out_error.clear();
    if (!validate_checkpoint_transfer_path(src_path, out_error)) {
        return false;
    }

    std::error_code ec;
    if (!fs::exists(src_path, ec) || !fs::is_regular_file(src_path, ec)) {
        out_error = "file_not_found";
        return false;
    }
    auto fsize = fs::file_size(src_path, ec);
    if (ec || fsize == 0 || fsize > 5 * 1024 * 1024) {
        out_error = "invalid_file_size";
        return false;
    }

    std::ifstream ifs(src_path, std::ios::binary);
    if (!ifs) {
        out_error = "read_failed";
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string raw = oss.str();

    std::vector<TaskCheckpoint> incoming;
    try {
        JsonValue root = JsonParser::parse(raw);
        if (!root.is_object()) {
            out_error = "invalid_schema";
            return false;
        }
        const JsonValue* arr = root.get("checkpoints");
        if (!arr || !arr->is_array()) {
            out_error = "missing_checkpoints_array";
            return false;
        }
        for (const auto& item : arr->arr_val) {
            TaskCheckpoint cp;
            if (!parse_checkpoint_json_item(item, cp)) {
                out_error = "invalid_checkpoint_item";
                return false;
            }
            incoming.push_back(std::move(cp));
            if (incoming.size() >= kMaxCheckpoints) break;
        }
    } catch (...) {
        out_error = "parse_failed";
        return false;
    }

    std::vector<TaskCheckpoint> backup = checkpoints_;
    size_t added = 0;
    for (const auto& cp : incoming) {
        if (find(cp.id) != nullptr) continue;
        checkpoints_.push_back(cp);
        ++added;
    }
    if (added == 0) {
        return true;
    }

    // Keep newest-first ordering by created_at descending
    std::stable_sort(checkpoints_.begin(), checkpoints_.end(),
                     [](const TaskCheckpoint& a, const TaskCheckpoint& b) {
                         return a.created_at > b.created_at;
                     });
    if (checkpoints_.size() > kMaxCheckpoints) {
        checkpoints_.resize(kMaxCheckpoints);
    }

    if (!save()) {
        checkpoints_ = std::move(backup);
        out_error = last_error_.empty() ? "save_failed" : last_error_;
        return false;
    }
    out_imported_count = added;
    return true;
}

} // namespace aqs
