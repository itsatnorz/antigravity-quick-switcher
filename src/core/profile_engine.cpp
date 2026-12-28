#include "profile_engine.hpp"
#include "json_mini.hpp"
#include "version.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <set>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <regex>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>
#include <aclapi.h>
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace aqs {

namespace {

std::string path_to_utf8(const fs::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}


// Tracked Antigravity IDE session files relative to %APPDATA%\Antigravity IDE
const std::vector<std::string>& tracked_relative_files() {
    static const std::vector<std::string> files = {
        "User/globalStorage/state.vscdb",
        "User/globalStorage/state.vscdb-wal",
        "User/globalStorage/state.vscdb-shm",
        "User/globalStorage/storage.json",
        "Local State",
        "Network/Cookies"
    };
    return files;
}

std::string read_text_file(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return "";
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void apply_owner_only_acl(const fs::path& dir, const ProfileEngine* logger = nullptr) {
#ifdef _WIN32
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return;
    }
    DWORD needed = 0;
    GetTokenInformation(hToken, TokenUser, nullptr, 0, &needed);
    if (needed == 0) {
        CloseHandle(hToken);
        return;
    }
    std::vector<unsigned char> buf(needed);
    if (!GetTokenInformation(hToken, TokenUser, buf.data(), needed, &needed)) {
        CloseHandle(hToken);
        return;
    }
    CloseHandle(hToken);

    auto* token_user = reinterpret_cast<TOKEN_USER*>(buf.data());
    LPWSTR sid_str = nullptr;
    if (!ConvertSidToStringSidW(token_user->User.Sid, &sid_str) || !sid_str) {
        return;
    }
    std::wstring sddl = L"D:P(A;OICI;FA;;;" + std::wstring(sid_str) + L")(A;OICI;FA;;;SY)";
    LocalFree(sid_str);

    PSECURITY_DESCRIPTOR sd = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        PACL dacl = nullptr;
        BOOL dacl_present = FALSE;
        BOOL dacl_defaulted = FALSE;
        if (GetSecurityDescriptorDacl(sd, &dacl_present, &dacl, &dacl_defaulted) && dacl_present) {
            std::wstring wpath = dir.wstring();
            DWORD rc = SetNamedSecurityInfoW(const_cast<LPWSTR>(wpath.c_str()), SE_FILE_OBJECT,
                                             DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                             nullptr, nullptr, dacl, nullptr);
            if (rc != ERROR_SUCCESS && logger) {
                logger->log_error("apply_owner_only_acl failed for " + path_to_utf8(dir) +
                                  " (SetNamedSecurityInfoW error=" + std::to_string(rc) + ")");
            }
        }
        LocalFree(sd);
    }
#else
    (void)dir;
    (void)logger;
#endif
}

bool has_symlink_or_reparse(const fs::path& p) {
    std::error_code ec;
    auto st = fs::symlink_status(p, ec);
    if (ec) return false;
    if (fs::is_symlink(st)) return true;
#ifdef _WIN32
    DWORD attr = GetFileAttributesW(p.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    return false;
}

bool is_path_strictly_under(const fs::path& candidate, const fs::path& base_dir) {
    std::error_code ec;
    fs::path norm_base = fs::weakly_canonical(base_dir, ec);
    if (ec) norm_base = base_dir.lexically_normal();
    fs::path norm_cand = fs::weakly_canonical(candidate, ec);
    if (ec) norm_cand = candidate.lexically_normal();

    if (norm_cand == norm_base) return false;
    auto b_it = norm_base.begin();
    auto c_it = norm_cand.begin();
    for (; b_it != norm_base.end(); ++b_it, ++c_it) {
        if (c_it == norm_cand.end() || *b_it != *c_it) return false;
    }
    return c_it != norm_cand.end();
}

bool write_text_file_atomic(const fs::path& p, const std::string& content) {
    std::error_code ec;
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
        if (ec) return false;
    }
    static std::atomic<uint64_t> seq{0};
    uint64_t id = ++seq;
#ifdef _WIN32
    uint64_t pid = static_cast<uint64_t>(GetCurrentProcessId());
#else
    uint64_t pid = static_cast<uint64_t>(getpid());
#endif
    fs::path tmp = p;
    tmp += ".tmp." + std::to_string(pid) + "." + std::to_string(id);
    if (fs::is_directory(tmp, ec)) {
        return false;
    }
#ifdef _WIN32
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    size_t total = 0;
    bool write_ok = true;
    while (total < content.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(content.size() - total, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(hf, content.data() + total, chunk, &written, nullptr) || written != chunk) {
            write_ok = false;
            break;
        }
        total += written;
    }
    if (write_ok) FlushFileBuffers(hf);
    CloseHandle(hf);
    if (!write_ok) {
        fs::remove(tmp, ec);
        return false;
    }
    std::wstring tmp_w = tmp.wstring();
    std::wstring dst_w = p.wstring();
    if (!MoveFileExW(tmp_w.c_str(), dst_w.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        return false;
    }
    return true;
#else
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    size_t total = 0;
    bool write_ok = true;
    while (total < content.size()) {
        ssize_t n = ::write(fd, content.data() + total, content.size() - total);
        if (n <= 0) { write_ok = false; break; }
        total += static_cast<size_t>(n);
    }
    if (write_ok) ::fsync(fd);
    ::close(fd);
    if (!write_ok) {
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        return false;
    }
    return true;
#endif
}

bool read_binary_file(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;
    ifs.seekg(0, std::ios::end);
    auto sz = ifs.tellg();
    if (sz < 0) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    if (sz > 0) {
        ifs.read(reinterpret_cast<char*>(out.data()), sz);
    }
    return ifs.good() || ifs.eof();
}

bool write_binary_file(const fs::path& p, const std::vector<uint8_t>& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }
    ofs.flush();
    return ofs.good();
}


bool copy_file_overwrite(const fs::path& src, const fs::path& dst, std::string& err_detail) {
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
#ifdef _WIN32
    // Use native Win32 CopyFileW to avoid MinGW GCC 12 std::filesystem::copy_file
    // overwrite_existing bug and retry briefly on transient file-lock flushes.
    DWORD last_err = 0;
    for (int attempt = 0; attempt < 6; ++attempt) {
        SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
            return true;
        }
        last_err = GetLastError();
        if (last_err == ERROR_SHARING_VIOLATION || last_err == ERROR_LOCK_VIOLATION ||
            last_err == ERROR_ACCESS_DENIED) {
            Sleep(250);
            continue;
        }
        break;
    }
    err_detail = "Win32 error " + std::to_string(last_err);
    return false;
#else
    std::ifstream in(src, std::ios::binary);
    if (!in) { err_detail = "cannot open source"; return false; }
    std::ofstream out(dst, std::ios::binary | std::ios::trunc);
    if (!out) { err_detail = "cannot open destination"; return false; }
    out << in.rdbuf();
    out.flush();
    if (!out.good()) { err_detail = "write error"; return false; }
    return true;
#endif
}

} // namespace

ProfileEngine::ProfileEngine(fs::path app_storage_dir, IPlatformOps* platform)
    : storage_root_(std::move(app_storage_dir)), platform_(platform) {
    std::error_code ec;
    fs::create_directories(storage_root_, ec);
    fs::create_directories(profiles_dir(), ec);
    fs::create_directories(backups_dir(), ec);
    apply_owner_only_acl(profiles_dir(), this);
    apply_owner_only_acl(backups_dir(), this);
}

std::string ProfileEngine::current_timestamp_iso() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_buf);
    return std::string(buf);
}

std::string ProfileEngine::current_timestamp_compact() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm_buf);
    return std::string(buf);
}

std::string ProfileEngine::sanitize_id(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '_' || c == '-') {
            out.push_back(static_cast<char>(std::tolower(c)));
        } else if (c == ' ') {
            out.push_back('_');
        }
    }
    if (out.empty()) out = "profile";
    return out;
}

bool ProfileEngine::is_valid_profile_id(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char ch : id) {
        if (!(std::isalnum(ch) || ch == '_' || ch == '-')) return false;
    }
    std::string up = id;
    for (char& ch : up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (up == "CON" || up == "PRN" || up == "AUX" || up == "NUL") return false;
    if (up.size() == 4 && (up.rfind("COM", 0) == 0 || up.rfind("LPT", 0) == 0) &&
        up[3] >= '1' && up[3] <= '9') {
        return false;
    }
    return true;
}

bool ProfileEngine::is_valid_credential_target(const std::string& target) {
    if (target.empty() || target.size() > 128) return false;
    std::string low = target;
    for (char& ch : low) {
        if (static_cast<unsigned char>(ch) < 0x20 || ch == '\r' || ch == '\n') return false;
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (low.find("quickswitcher") != std::string::npos) return false;
    return low == "gemini:antigravity" ||
           low == "gemini/antigravity" ||
           low == "antigravity:gemini" ||
           low.rfind("antigravity:", 0) == 0 ||
           low.rfind("antigravity/", 0) == 0;
}

bool ProfileEngine::is_tracked_relative_file(const std::string& rel) {
    for (const auto& allowed : tracked_relative_files()) {
        if (rel == allowed) return true;
    }
    return false;
}

std::string ProfileEngine::redact_sensitive_text(const std::string& input) {
    std::string s = input;
    try {
        // Redact Google OAuth access tokens (ya29.*), refresh tokens (1//*), Bearer tokens, JWTs
        static const std::regex re_ya29(R"(ya29\.[A-Za-z0-9\-_\.]+)");
        static const std::regex re_refresh(R"(1//[A-Za-z0-9\-_\.]{16,})");
        static const std::regex re_bearer(R"((Bearer\s+)[A-Za-z0-9\-_\.=]+)", std::regex::icase);
        static const std::regex re_jwt(R"(eyJ[A-Za-z0-9\-_]+\.eyJ[A-Za-z0-9\-_]+\.[A-Za-z0-9\-_]+)");
        static const std::regex re_kv(R"(((?:token|secret|password|cookie|authorization)\s*[:=]\s*)[^\s,;\"']+)",
                                      std::regex::icase);
        s = std::regex_replace(s, re_ya29, "[REDACTED_TOKEN]");
        s = std::regex_replace(s, re_refresh, "[REDACTED_REFRESH]");
        s = std::regex_replace(s, re_bearer, "$1[REDACTED]");
        s = std::regex_replace(s, re_jwt, "[REDACTED_JWT]");
        s = std::regex_replace(s, re_kv, "$1[REDACTED]");
    } catch (...) {
        // Never throw from log redaction
    }
    return s;
}

void ProfileEngine::log_info(const std::string& msg) const {
    std::ofstream ofs(log_file_path(), std::ios::app);
    if (ofs) {
        ofs << "[" << current_timestamp_iso() << "] [INFO] "
            << redact_sensitive_text(msg) << "\n";
    }
}

void ProfileEngine::log_error(const std::string& msg) const {
    std::ofstream ofs(log_file_path(), std::ios::app);
    if (ofs) {
        ofs << "[" << current_timestamp_iso() << "] [ERROR] "
            << redact_sensitive_text(msg) << "\n";
    }
}

uint32_t ProfileEngine::crc32_file(const fs::path& file_path) {
    static std::array<uint32_t, 256> table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int j = 0; j < 8; ++j) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();

    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs) return 0;
    uint32_t crc = 0xFFFFFFFFu;
    char buf[8192];
    while (ifs) {
        ifs.read(buf, sizeof(buf));
        std::streamsize n = ifs.gcount();
        for (std::streamsize i = 0; i < n; ++i) {
            crc = table[(crc ^ static_cast<unsigned char>(buf[i])) & 0xFFu] ^ (crc >> 8);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

bool ProfileEngine::is_valid_sqlite_header(const fs::path& file_path) {
    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs) return false;
    char hdr[16] = {};
    ifs.read(hdr, 16);
    if (ifs.gcount() < 16) return false;
    static const char kMagic[16] = {'S','Q','L','i','t','e',' ','f','o','r','m','a','t',' ','3','\0'};
    return std::memcmp(hdr, kMagic, 16) == 0;
}

bool ProfileEngine::load_config() {
    config_corrupt_ = false;
    profiles_initialized_ = false;
    std::error_code ec;
    bool file_exists = fs::exists(config_path(), ec);
    std::string raw = file_exists ? read_text_file(config_path()) : "";

    if (file_exists) {
        if (raw.empty()) {
            config_corrupt_ = true;
            log_error("config.json exists but is empty; refusing to overwrite.");
            return false;
        }
        try {
            JsonValue root = JsonParser::parse(raw);
            if (!root.is_object()) {
                throw std::runtime_error("root JSON is not an object");
            }
            config_.language = root.get_string("language", "en");
            if (config_.language != "en" && config_.language != "fa") config_.language = "en";
            config_.theme = root.get_string("theme", "dark_blue");
            if (config_.theme != "dark_blue" && config_.theme != "light_orange") config_.theme = "dark_blue";
            config_.antigravity_exe_path = root.get_string("antigravity_exe_path", "");
            config_.antigravity_data_dir = root.get_string("antigravity_data_dir", "");
            config_.last_selected_profile_id = root.get_string("last_selected_profile_id", "");
            if (!config_.last_selected_profile_id.empty() && !is_valid_profile_id(config_.last_selected_profile_id)) {
                config_.last_selected_profile_id.clear();
            }
            std::string mode = root.get_string("switch_mode", "snapshot_swap");
            config_.switch_mode = (mode == "isolated_data_dir")
                                      ? SwitchMode::IsolatedDataDir
                                      : SwitchMode::SnapshotSwap;
            profiles_initialized_ = root.get_bool("profiles_initialized", true);
            config_.profiles.clear();
            std::set<std::string> seen_ids;
            if (const JsonValue* arr = root.get("profiles"); arr && arr->is_array()) {
                for (const auto& item : arr->arr_val) {
                    if (!item.is_object()) continue;
                    if (config_.profiles.size() >= kMaxProfiles) break;
                    AccountProfile p;
                    p.id = item.get_string("id", "");
                    p.label = item.get_string("label", "");
                    if (!is_valid_profile_id(p.id) || p.label.empty() || !seen_ids.insert(p.id).second) {
                        log_error("Skipped invalid or duplicate profile id in config.json.");
                        continue;
                    }
                    p.has_snapshot = item.get_bool("has_snapshot", false);
                    p.saved_at = item.get_string("saved_at", "");
                    p.last_used_at = item.get_string("last_used_at", "");
                    p.notes = item.get_string("notes", "");
                    if (const JsonValue* q = item.get("quota"); q && q->is_object()) {
                        p.quota.plan_name = q->get_string("plan_name", "");
                        p.quota.plan_provenance = provenance_from_string(q->get_string("plan_provenance", "unknown"));
                        p.quota.ai_credit_overages = overage_from_string(q->get_string("ai_credit_overages", "unknown"));
                        p.quota.overages_provenance = provenance_from_string(q->get_string("overages_provenance", "unknown"));
                        p.quota.overages_source_file = q->get_string("overages_source_file", "");
                        int64_t cap_ep = 0;
                        if (q->get_int64_checked("captured_at_epoch", cap_ep, 0, 4102444800LL)) {
                            p.quota.captured_at_epoch = cap_ep;
                        }
                        p.quota.captured_at_iso = q->get_string("captured_at_iso", "");

                        auto load_bucket = [](const JsonValue* b, QuotaBucket& out) {
                            if (!b || !b->is_object()) return;
                            int64_t pct = -1;
                            if (b->get_int64_checked("remaining_pct", pct, -1, 100)) {
                                out.remaining_pct = static_cast<int>(pct);
                            }
                            int64_t rep = 0;
                            if (b->get_int64_checked("reset_at_epoch", rep, 0, 4102444800LL)) {
                                out.reset_at_epoch = rep;
                            }
                            out.pct_provenance = provenance_from_string(b->get_string("pct_provenance", "unknown"));
                            out.reset_provenance = provenance_from_string(b->get_string("reset_provenance", "unknown"));
                        };
                        load_bucket(q->get("weekly"), p.quota.weekly);
                        load_bucket(q->get("five_hour"), p.quota.five_hour);
                    }
                    config_.profiles.push_back(std::move(p));
                }
            }
        } catch (const std::exception& ex) {
            config_corrupt_ = true;
            log_error(std::string("Corrupt config.json preserved without overwrite: ") + ex.what());
            fs::path bak = storage_root_ / ("config.json.corrupt." + current_timestamp_compact() + ".bak");
            std::string cerr;
            copy_file_overwrite(config_path(), bak, cerr);
            return false;
        }
    }

    // Auto-detect paths if empty
    if (config_.antigravity_exe_path.empty() && platform_) {
        config_.antigravity_exe_path = platform_->detect_antigravity_exe();
    }
    if (config_.antigravity_data_dir.empty() && platform_) {
        config_.antigravity_data_dir = platform_->detect_antigravity_data_dir();
    }

    // Seed default Account 1 & Account 2 ONLY on first-ever run (never resurrect after intentional deletion)
    if (!file_exists && !profiles_initialized_ && config_.profiles.empty()) {
        AccountProfile a1;
        a1.id = "acct_1";
        a1.label = "Account 1";
        AccountProfile a2;
        a2.id = "acct_2";
        a2.label = "Account 2";
        config_.profiles.push_back(a1);
        config_.profiles.push_back(a2);
        config_.last_selected_profile_id = "acct_1";
        profiles_initialized_ = true;
        save_config();
    }
    if (config_.last_selected_profile_id.empty() && !config_.profiles.empty()) {
        config_.last_selected_profile_id = config_.profiles.front().id;
    }

    return true;
}

bool ProfileEngine::save_config() const {
    JsonValue root = JsonValue::make_object();
    root.obj_val["version"] = JsonValue::make_string(AQS_VERSION_STR);
    root.obj_val["profiles_initialized"] = JsonValue::make_bool(true);
    root.obj_val["language"] = JsonValue::make_string(config_.language);
    root.obj_val["theme"] = JsonValue::make_string(config_.theme);
    root.obj_val["antigravity_exe_path"] = JsonValue::make_string(config_.antigravity_exe_path);
    root.obj_val["antigravity_data_dir"] = JsonValue::make_string(config_.antigravity_data_dir);
    root.obj_val["last_selected_profile_id"] = JsonValue::make_string(config_.last_selected_profile_id);
    root.obj_val["switch_mode"] = JsonValue::make_string(
        config_.switch_mode == SwitchMode::IsolatedDataDir ? "isolated_data_dir" : "snapshot_swap");

    JsonValue arr = JsonValue::make_array();
    for (const auto& p : config_.profiles) {
        JsonValue item = JsonValue::make_object();
        item.obj_val["id"] = JsonValue::make_string(p.id);
        item.obj_val["label"] = JsonValue::make_string(p.label);
        item.obj_val["has_snapshot"] = JsonValue::make_bool(p.has_snapshot);
        item.obj_val["saved_at"] = JsonValue::make_string(p.saved_at);
        item.obj_val["last_used_at"] = JsonValue::make_string(p.last_used_at);
        item.obj_val["notes"] = JsonValue::make_string(p.notes);
        if (p.quota.has_any_data()) {
            JsonValue q = JsonValue::make_object();
            q.obj_val["plan_name"] = JsonValue::make_string(p.quota.plan_name);
            q.obj_val["plan_provenance"] = JsonValue::make_string(provenance_to_string(p.quota.plan_provenance));
            q.obj_val["ai_credit_overages"] = JsonValue::make_string(overage_to_string(p.quota.ai_credit_overages));
            q.obj_val["overages_provenance"] = JsonValue::make_string(provenance_to_string(p.quota.overages_provenance));
            q.obj_val["overages_source_file"] = JsonValue::make_string(p.quota.overages_source_file);
            q.obj_val["captured_at_epoch"] = JsonValue::make_number(static_cast<double>(p.quota.captured_at_epoch));
            q.obj_val["captured_at_iso"] = JsonValue::make_string(p.quota.captured_at_iso);

            auto save_bucket = [](const QuotaBucket& b) {
                JsonValue bo = JsonValue::make_object();
                bo.obj_val["remaining_pct"] = JsonValue::make_number(static_cast<double>(b.remaining_pct));
                bo.obj_val["reset_at_epoch"] = JsonValue::make_number(static_cast<double>(b.reset_at_epoch));
                bo.obj_val["pct_provenance"] = JsonValue::make_string(provenance_to_string(b.pct_provenance));
                bo.obj_val["reset_provenance"] = JsonValue::make_string(provenance_to_string(b.reset_provenance));
                return bo;
            };
            q.obj_val["weekly"] = save_bucket(p.quota.weekly);
            q.obj_val["five_hour"] = save_bucket(p.quota.five_hour);
            item.obj_val["quota"] = std::move(q);
        }
        arr.arr_val.push_back(std::move(item));
    }
    root.obj_val["profiles"] = std::move(arr);
    return write_text_file_atomic(config_path(), root.dump(2));
}

const AccountProfile* ProfileEngine::find_profile(const std::string& id) const {
    for (const auto& p : config_.profiles) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

OperationResult ProfileEngine::update_profile_quota(const std::string& id, const QuotaSnapshot& snap) {
    for (auto& p : config_.profiles) {
        if (p.id == id) {
            p.quota = snap;
            save_config();
            log_info("Updated usage snapshot for profile: " + id);
            return {true, false, "ok", "Usage snapshot updated."};
        }
    }
    return {false, false, "not_found", "Profile not found."};
}

OperationResult ProfileEngine::clear_profile_quota(const std::string& id) {
    for (auto& p : config_.profiles) {
        if (p.id == id) {
            p.quota = QuotaSnapshot{};
            save_config();
            log_info("Cleared usage snapshot for profile: " + id);
            return {true, false, "ok", "Usage snapshot cleared."};
        }
    }
    return {false, false, "not_found", "Profile not found."};
}

LocalOveragesReading ProfileEngine::refresh_local_overages_config(const std::string& id,
                                                                  const fs::path& user_home_dir) {
    LocalOveragesReading rd = read_allowlisted_overages_config(user_home_dir);
    if (rd.provenance == QuotaProvenance::VerifiedLocalConfig && rd.state != OverageState::Unknown) {
        for (auto& p : config_.profiles) {
            if (p.id == id) {
                p.quota.ai_credit_overages = rd.state;
                p.quota.overages_provenance = rd.provenance;
                p.quota.overages_source_file = rd.source_file;
                save_config();
                log_info("Verified local overages config (" + rd.source_file + ") for profile: " + id);
                break;
            }
        }
    }
    return rd;
}

OperationResult ProfileEngine::add_profile(const std::string& label, const std::string& notes) {
    if (config_.profiles.size() >= kMaxProfiles) {
        return {false, false, "max_profiles", "Maximum number of profiles reached."};
    }
    std::string trimmed = label;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
    if (trimmed.empty()) {
        return {false, false, "empty_label", "Profile label cannot be empty."};
    }

    int suffix = static_cast<int>(config_.profiles.size()) + 1;
    std::string id = "acct_" + std::to_string(suffix);
    while (find_profile(id) != nullptr) {
        ++suffix;
        id = "acct_" + std::to_string(suffix);
    }

    AccountProfile p;
    p.id = id;
    p.label = trimmed;
    p.has_snapshot = false;
    p.notes = notes;
    config_.profiles.push_back(p);
    save_config();
    log_info("Added profile: " + id);
    return {true, false, "ok", id};
}

OperationResult ProfileEngine::rename_profile(const std::string& id, const std::string& new_label, const std::string& new_notes) {
    std::string trimmed = new_label;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
    if (trimmed.empty()) {
        return {false, false, "empty_label", "Profile label cannot be empty."};
    }
    for (auto& p : config_.profiles) {
        if (p.id == id) {
            p.label = trimmed;
            if (new_notes != "__KEEP__") p.notes = new_notes;
            save_config();
            log_info("Renamed profile: " + id);
            return {true, false, "ok", "Renamed."};
        }
    }
    return {false, false, "not_found", "Profile not found."};
}

OperationResult ProfileEngine::delete_profile(const std::string& id) {
    if (!is_valid_profile_id(id)) {
        return {false, false, "invalid_profile_id", "Invalid profile identifier."};
    }
    auto it = std::find_if(config_.profiles.begin(), config_.profiles.end(),
                           [&](const AccountProfile& p) { return p.id == id; });
    if (it == config_.profiles.end()) {
        return {false, false, "not_found", "Profile not found."};
    }
    config_.profiles.erase(it);
    std::error_code ec;
    fs::path sdir = snapshot_dir_for(id);
    if (is_path_strictly_under(sdir, profiles_dir()) && !has_symlink_or_reparse(sdir)) {
        fs::remove_all(sdir, ec);
    }
    if (config_.last_selected_profile_id == id) {
        config_.last_selected_profile_id = config_.profiles.empty() ? "" : config_.profiles.front().id;
    }
    save_config();
    log_info("Deleted profile: " + id);
    return {true, false, "ok", "Deleted."};
}

OperationResult ProfileEngine::copy_active_session_to_dir(const fs::path& dest_dir,
                                                          const std::string& label_hint) const {
    if (config_.antigravity_data_dir.empty()) {
        return {false, false, "no_data_dir", "Antigravity user-data directory is not configured."};
    }
    fs::path data_root = path_from_utf8(config_.antigravity_data_dir);
    std::error_code ec;
    if (!fs::exists(data_root, ec)) {
        return {false, false, "data_dir_missing", "Antigravity user-data directory does not exist."};
    }

    // Stage into a temporary sibling directory first for atomicity
    fs::path stage_dir = dest_dir;
    stage_dir += ".staging";
    fs::remove_all(stage_dir, ec);
    fs::create_directories(stage_dir, ec);
    if (ec) {
        return {false, false, "mkdir_failed", "Could not create staging directory."};
    }

    JsonValue manifest = JsonValue::make_object();
    manifest.obj_val["schema_version"] = JsonValue::make_number(3);
    manifest.obj_val["created_at"] = JsonValue::make_string(current_timestamp_iso());
    manifest.obj_val["profile_hint"] = JsonValue::make_string(label_hint);
    JsonValue files_arr = JsonValue::make_array();

    int copied_count = 0;
    for (const auto& rel : tracked_relative_files()) {
        fs::path src = data_root / path_from_utf8(rel);
        if (!fs::exists(src, ec) || !fs::is_regular_file(src, ec)) continue;

        fs::path dst = stage_dir / "files" / path_from_utf8(rel);
        std::string copy_err;
        if (!copy_file_overwrite(src, dst, copy_err)) {
            fs::remove_all(stage_dir, ec);
            return {false, false, "copy_failed", "Failed copying session file: " + rel + " (" + copy_err + ")"};
        }

        uint32_t crc = crc32_file(dst);
        uintmax_t sz = fs::file_size(dst, ec);
        JsonValue fobj = JsonValue::make_object();
        fobj.obj_val["path"] = JsonValue::make_string(rel);
        fobj.obj_val["size"] = JsonValue::make_number(static_cast<double>(sz));
        fobj.obj_val["crc32"] = JsonValue::make_number(static_cast<double>(crc));
        files_arr.arr_val.push_back(std::move(fobj));
        ++copied_count;
    }

    // Capture protected OS keyring credential if present
    bool has_cred = false;
    if (platform_) {
        CredentialSnapshot cred;
        if (platform_->capture_protected_credential(cred) && cred.present && !cred.protected_blob.empty()) {
            fs::path cred_file = stage_dir / "credential.dpapi";
            if (!write_binary_file(cred_file, cred.protected_blob)) {
                fs::remove_all(stage_dir, ec);
                return {false, false, "cred_write_failed", "Failed saving protected credential snapshot."};
            }
            JsonValue cobj = JsonValue::make_object();
            cobj.obj_val["target_name"] = JsonValue::make_string(cred.target_name);
            cobj.obj_val["size"] = JsonValue::make_number(static_cast<double>(cred.protected_blob.size()));
            cobj.obj_val["crc32"] = JsonValue::make_number(static_cast<double>(crc32_file(cred_file)));
            manifest.obj_val["credential"] = std::move(cobj);
            has_cred = true;
        }
    }

    if (copied_count == 0 && !has_cred) {
        fs::remove_all(stage_dir, ec);
        return {false, false, "no_session_data",
                "No Antigravity session files or keyring entries found in the configured data directory."};
    }

    manifest.obj_val["files"] = std::move(files_arr);
    if (!write_text_file_atomic(stage_dir / "manifest.json", manifest.dump(2))) {
        fs::remove_all(stage_dir, ec);
        return {false, false, "manifest_write_failed", "Failed writing snapshot manifest."};
    }

    // Safe two-phase swap: preserve previous snapshot as .prev until new snapshot commits
    fs::path prev_dir = dest_dir;
    prev_dir += ".prev";
    fs::remove_all(prev_dir, ec);
    ec.clear();
    bool had_prev = fs::exists(dest_dir, ec);
    if (had_prev) {
        fs::rename(dest_dir, prev_dir, ec);
        if (ec) {
            fs::remove_all(stage_dir, ec);
            return {false, false, "commit_failed", "Failed rotating previous snapshot directory."};
        }
    }
    ec.clear();
    fs::rename(stage_dir, dest_dir, ec);
    if (ec) {
        if (had_prev) {
            std::error_code rb_ec;
            fs::rename(prev_dir, dest_dir, rb_ec);
        }
        fs::remove_all(stage_dir, ec);
        return {false, false, "commit_failed", "Failed committing snapshot directory."};
    }
    if (had_prev) {
        std::error_code rm_ec;
        fs::remove_all(prev_dir, rm_ec);
    }
    apply_owner_only_acl(dest_dir, this);

    return {true, false, "ok", "Snapshot captured."};
}

OperationResult ProfileEngine::validate_snapshot_dir(const fs::path& dir) const {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec) || has_symlink_or_reparse(dir)) {
        return {false, false, "missing_snapshot", "Snapshot directory does not exist or is unsafe."};
    }
    fs::path manifest_path = dir / "manifest.json";
    if (has_symlink_or_reparse(manifest_path)) {
        return {false, false, "invalid_manifest", "Snapshot manifest is a symlink or reparse point."};
    }
    std::string raw = read_text_file(manifest_path);
    if (raw.empty()) {
        return {false, false, "missing_manifest", "Snapshot manifest.json is missing or empty."};
    }

    JsonValue manifest;
    try {
        manifest = JsonParser::parse(raw);
    } catch (...) {
        return {false, false, "corrupt_manifest", "Snapshot manifest.json is corrupted."};
    }
    if (!manifest.is_object()) {
        return {false, false, "invalid_manifest", "Invalid manifest format."};
    }

    const JsonValue* files = manifest.get("files");
    const JsonValue* cred = manifest.get("credential");
    int valid_items = 0;

    fs::path files_root = dir / "files";
    if (fs::exists(files_root, ec) && has_symlink_or_reparse(files_root)) {
        return {false, false, "invalid_file_entry", "Snapshot files directory is a symlink or reparse point."};
    }

    std::set<std::string> seen_files;
    if (files && files->is_array()) {
        for (const auto& f : files->arr_val) {
            if (!f.is_object()) {
                return {false, false, "invalid_file_entry", "Manifest file entry is not an object."};
            }
            std::string rel = f.get_string("path", "");
            uint64_t expected_sz = 0;
            uint64_t expected_crc64 = 0;
            if (!f.get_uint64_checked("size", expected_sz, 2ULL * 1024 * 1024 * 1024) ||
                !f.get_uint64_checked("crc32", expected_crc64, 0xFFFFFFFFULL)) {
                return {false, false, "invalid_file_entry", "Invalid file size or CRC32 in manifest."};
            }
            uint32_t expected_crc = static_cast<uint32_t>(expected_crc64);
            if (!is_tracked_relative_file(rel)) {
                return {false, false, "invalid_file_entry", "Disallowed file path in manifest: " + rel};
            }
            if (!seen_files.insert(rel).second) {
                return {false, false, "invalid_file_entry", "Duplicate file path in manifest: " + rel};
            }

            fs::path fp = files_root / path_from_utf8(rel);
            if (has_symlink_or_reparse(fp) || !is_path_strictly_under(fp, files_root)) {
                return {false, false, "invalid_file_entry", "Unsafe symlink or path escape: " + rel};
            }
            if (!fs::exists(fp, ec) || !fs::is_regular_file(fp, ec)) {
                return {false, false, "missing_file", "Snapshot file missing: " + rel};
            }
            if (fs::file_size(fp, ec) != expected_sz) {
                return {false, false, "size_mismatch", "Snapshot file size mismatch: " + rel};
            }
            if (crc32_file(fp) != expected_crc) {
                return {false, false, "crc_mismatch", "Snapshot file checksum mismatch: " + rel};
            }
            if (rel == "User/globalStorage/state.vscdb") {
                if (!is_valid_sqlite_header(fp)) {
                    return {false, false, "invalid_sqlite", "state.vscdb does not have a valid SQLite header."};
                }
            }
            ++valid_items;
        }
    }

    if (cred && cred->is_object()) {
        std::string target_name = cred->get_string("target_name", "");
        if (!is_valid_credential_target(target_name)) {
            return {false, false, "invalid_cred_target", "Disallowed credential target_name in manifest."};
        }
        fs::path cp = dir / "credential.dpapi";
        uint64_t expected_sz = 0;
        uint64_t expected_crc64 = 0;
        if (!cred->get_uint64_checked("size", expected_sz, 1024ULL * 1024) ||
            !cred->get_uint64_checked("crc32", expected_crc64, 0xFFFFFFFFULL)) {
            return {false, false, "cred_corrupt", "Invalid credential size or CRC32."};
        }
        if (has_symlink_or_reparse(cp) || !fs::exists(cp, ec) ||
            fs::file_size(cp, ec) != expected_sz || crc32_file(cp) != static_cast<uint32_t>(expected_crc64)) {
            return {false, false, "cred_corrupt", "Protected credential snapshot failed checksum check."};
        }
        ++valid_items;
    }

    if (valid_items == 0) {
        return {false, false, "empty_snapshot", "Snapshot contains no restorable files or credentials."};
    }
    return {true, false, "ok", "Snapshot validated."};
}

OperationResult ProfileEngine::restore_session_from_dir(const fs::path& src_dir) const {
    if (platform_ && platform_->is_antigravity_running()) {
        return {false, false, "antigravity_running",
                "Cannot modify profile files while Antigravity IDE is running."};
    }
    auto val = validate_snapshot_dir(src_dir);
    if (!val.ok) return val;

    fs::path data_root = path_from_utf8(config_.antigravity_data_dir);
    std::error_code ec;
    fs::create_directories(data_root, ec);
    if (ec) {
        return {false, false, "data_dir_failed", "Could not prepare Antigravity data directory."};
    }

    // Re-check right before mutating live data (TOCTOU guard)
    if (platform_ && platform_->is_antigravity_running()) {
        return {false, false, "antigravity_running",
                "Antigravity IDE started during validation; aborting restore."};
    }

    JsonValue manifest = JsonParser::parse(read_text_file(src_dir / "manifest.json"));

    // Capture live state into temporary rollback directory so mid-restore failure rolls back cleanly
    fs::path rb_dir = storage_root_ / ("rollback_tmp_" + current_timestamp_compact());
    fs::remove_all(rb_dir, ec);
    fs::create_directories(rb_dir, ec);
    std::vector<std::string> live_existed;
    for (const auto& rel : tracked_relative_files()) {
        fs::path live_p = data_root / path_from_utf8(rel);
        if (fs::exists(live_p, ec) && fs::is_regular_file(live_p, ec)) {
            std::string ce;
            if (copy_file_overwrite(live_p, rb_dir / path_from_utf8(rel), ce)) {
                live_existed.push_back(rel);
            }
        }
    }
    CredentialSnapshot prev_cred;
    bool had_prev_cred = false;
    if (platform_ && platform_->capture_protected_credential(prev_cred) && prev_cred.present) {
        had_prev_cred = true;
    }

    auto do_rollback = [&]() {
        for (const auto& rel : tracked_relative_files()) {
            fs::path live_p = data_root / path_from_utf8(rel);
            fs::path bak_p = rb_dir / path_from_utf8(rel);
            if (fs::exists(bak_p, ec)) {
                std::string ce;
                copy_file_overwrite(bak_p, live_p, ce);
            } else {
                fs::remove(live_p, ec);
            }
        }
        if (platform_) {
            if (had_prev_cred) {
                platform_->restore_protected_credential(prev_cred);
            } else {
                platform_->clear_active_credential();
            }
        }
        fs::remove_all(rb_dir, ec);
    };

    std::set<std::string> restored_set;
    if (const JsonValue* files = manifest.get("files"); files && files->is_array()) {
        for (const auto& f : files->arr_val) {
            restored_set.insert(f.get_string("path", ""));
        }
    }

    // Remove tracked files absent in target snapshot (including stale WAL/SHM/Cookies) so no hybrid account survives
    for (const auto& rel : tracked_relative_files()) {
        if (restored_set.find(rel) == restored_set.end()) {
            fs::remove(data_root / path_from_utf8(rel), ec);
            ec.clear();
        }
    }

    // Copy target snapshot files
    if (const JsonValue* files = manifest.get("files"); files && files->is_array()) {
        for (const auto& f : files->arr_val) {
            std::string rel = f.get_string("path", "");
            fs::path src = src_dir / "files" / path_from_utf8(rel);
            fs::path dst = data_root / path_from_utf8(rel);
            if (has_symlink_or_reparse(dst)) {
                do_rollback();
                return {false, true, "unsafe_destination", "Destination file is a symlink or reparse point: " + rel};
            }
            std::string copy_err;
            if (!copy_file_overwrite(src, dst, copy_err)) {
                do_rollback();
                return {false, true, "restore_copy_failed", "Failed restoring file: " + rel + " (" + copy_err + ")"};
            }
        }
    }

    // Restore or clear OS credential so previous account's credential never bleeds over
    if (platform_) {
        if (const JsonValue* cred = manifest.get("credential"); cred && cred->is_object()) {
            CredentialSnapshot snap;
            snap.present = true;
            snap.target_name = cred->get_string("target_name", "");
            if (!is_valid_credential_target(snap.target_name)) {
                do_rollback();
                return {false, true, "invalid_cred_target", "Disallowed credential target_name."};
            }
            if (!read_binary_file(src_dir / "credential.dpapi", snap.protected_blob)) {
                do_rollback();
                return {false, true, "cred_read_failed", "Failed reading protected credential file."};
            }
            if (!platform_->restore_protected_credential(snap)) {
                do_rollback();
                return {false, true, "cred_restore_failed", "Failed restoring Windows Credential Manager entry."};
            }
        } else {
            platform_->clear_active_credential();
        }
    }

    fs::remove_all(rb_dir, ec);
    return {true, false, "ok", "Restored session."};
}

OperationResult ProfileEngine::capture_current_session(const std::string& profile_id,
                                                       bool allow_overwrite) {
    if (!is_valid_profile_id(profile_id)) {
        return {false, false, "invalid_profile_id", "Invalid profile identifier."};
    }
    if (platform_ && platform_->is_antigravity_running()) {
        return {false, false, "antigravity_running",
                "Close Antigravity IDE completely before saving a profile."};
    }

    AccountProfile* target = nullptr;
    for (auto& p : config_.profiles) {
        if (p.id == profile_id) {
            target = &p;
            break;
        }
    }
    if (!target) {
        return {false, false, "not_found", "Profile not found."};
    }

    fs::path dest = snapshot_dir_for(profile_id);
    std::error_code ec;
    if (fs::exists(dest, ec) && !allow_overwrite) {
        return {false, false, "overwrite_confirm_required",
                "Profile already has a saved snapshot."};
    }

    // Safety backup before overwriting an existing profile snapshot
    if (fs::exists(dest, ec)) {
        create_backup("pre_save_" + current_timestamp_compact() + "_" + sanitize_id(profile_id),
                      target->label, false);
    }

    auto res = copy_active_session_to_dir(dest, target->label);
    if (!res.ok) {
        log_error("Capture failed for " + profile_id + ": " + res.message);
        return res;
    }

    auto val = validate_snapshot_dir(dest);
    if (!val.ok) {
        log_error("Post-capture validation failed for " + profile_id + ": " + val.message);
        return val;
    }

    target->has_snapshot = true;
    target->saved_at = current_timestamp_iso();
    config_.last_selected_profile_id = profile_id;
    save_config();
    log_info("Captured and validated session for profile: " + profile_id);
    return {true, false, "ok", "Profile snapshot saved."};
}

OperationResult ProfileEngine::validate_profile_snapshot(const std::string& profile_id) const {
    if (!is_valid_profile_id(profile_id)) {
        return {false, false, "invalid_profile_id", "Invalid profile identifier."};
    }
    return validate_snapshot_dir(snapshot_dir_for(profile_id));
}

size_t ProfileEngine::prune_old_auto_backups(size_t keep_newest) {
    auto all = list_backups();
    std::vector<BackupEntry> autos;
    for (const auto& b : all) {
        if (b.name.rfind("pre_switch_", 0) == 0 || b.name.rfind("pre_save_", 0) == 0) {
            autos.push_back(b);
        }
    }
    size_t removed = 0;
    for (size_t i = keep_newest; i < autos.size(); ++i) {
        if (is_path_strictly_under(autos[i].path, backups_dir()) && !has_symlink_or_reparse(autos[i].path)) {
            std::error_code ec;
            fs::remove_all(autos[i].path, ec);
            if (!ec) ++removed;
        }
    }
    return removed;
}

OperationResult ProfileEngine::create_backup(const std::string& backup_name,
                                             const std::string& profile_hint,
                                             bool allow_overwrite,
                                             fs::path* out_backup_path) {
    std::string clean_name = sanitize_id(backup_name);
    if (clean_name.empty()) {
        clean_name = "backup_" + current_timestamp_compact();
    }
    fs::path dest = backups_dir() / clean_name;
    std::error_code ec;
    if (fs::exists(dest, ec) && !allow_overwrite) {
        return {false, false, "backup_exists",
                "Backup already exists and overwrite was not confirmed."};
    }

    auto res = copy_active_session_to_dir(dest, profile_hint);
    if (!res.ok) {
        log_error("Backup failed (" + clean_name + "): " + res.message);
        return res;
    }
    if (out_backup_path) *out_backup_path = dest;
    log_info("Created backup: " + clean_name);
    return {true, false, "ok", clean_name};
}

std::vector<BackupEntry> ProfileEngine::list_backups() const {
    std::vector<BackupEntry> entries;
    std::error_code ec;
    if (!fs::exists(backups_dir(), ec)) return entries;

    for (const auto& entry : fs::directory_iterator(backups_dir(), ec)) {
        if (!entry.is_directory()) continue;
        BackupEntry b;
        b.name = path_to_utf8(entry.path().filename());
        b.path = entry.path();
        std::string raw = read_text_file(entry.path() / "manifest.json");
        if (!raw.empty()) {
            try {
                JsonValue m = JsonParser::parse(raw);
                b.created_at = m.get_string("created_at", "");
                b.profile_hint = m.get_string("profile_hint", "");
            } catch (...) {}
        }
        entries.push_back(std::move(b));
    }

    std::sort(entries.begin(), entries.end(), [](const BackupEntry& a, const BackupEntry& b) {
        return a.name > b.name; // Newest first
    });
    return entries;
}

OperationResult ProfileEngine::restore_backup(const fs::path& backup_path) {
    if (platform_ && platform_->is_antigravity_running()) {
        if (!platform_->close_antigravity_safely(8000)) {
            return {false, false, "close_failed",
                    "Antigravity IDE could not be closed safely before restore."};
        }
    }
    auto res = restore_session_from_dir(backup_path);
    if (res.ok) {
        log_info("Restored backup: " + path_to_utf8(backup_path.filename()));
    } else {
        log_error("Failed restoring backup: " + res.message);
    }
    return res;
}

OperationResult ProfileEngine::switch_to_profile(const std::string& profile_id,
                                                 ProgressCallback on_progress) {
    auto notify = [&](const std::string& stage) {
        if (on_progress) on_progress(stage);
    };

    if (!is_valid_profile_id(profile_id)) {
        return {false, false, "invalid_profile_id", "Invalid profile identifier."};
    }
    AccountProfile* target = nullptr;
    for (auto& p : config_.profiles) {
        if (p.id == profile_id) {
            target = &p;
            break;
        }
    }
    if (!target) {
        return {false, false, "not_found", "Selected profile not found."};
    }

    if (config_.antigravity_exe_path.empty()) {
        return {false, false, "exe_missing", "Antigravity IDE executable path is not set."};
    }

    // Mode B: Isolated --user-data-dir
    if (config_.switch_mode == SwitchMode::IsolatedDataDir) {
        notify("status_closing");
        if (platform_ && platform_->is_antigravity_running()) {
            if (!platform_->close_antigravity_safely(8000)) {
                return {false, false, "close_failed", "Could not close Antigravity IDE safely."};
            }
        }
        fs::path iso_dir = isolated_dir_for(profile_id);
        std::error_code ec;
        fs::create_directories(iso_dir, ec);

        notify("status_launching");
        std::vector<std::string> args = {"--user-data-dir=" + path_to_utf8(iso_dir)};
        if (platform_ && !platform_->launch_antigravity(config_.antigravity_exe_path, args)) {
            return {false, false, "launch_failed", "Failed launching Antigravity IDE."};
        }

        target->last_used_at = current_timestamp_iso();
        config_.last_selected_profile_id = profile_id;
        save_config();
        log_info("Launched Antigravity in isolated profile mode: " + profile_id);
        return {true, false, "ok_verify_required",
                "Antigravity launched with isolated profile. Verify active account inside IDE."};
    }

    // Mode A: Managed Profile Snapshot Swap (Default)
    if (!target->has_snapshot) {
        return {false, false, "profile_empty", "Selected profile has no saved session yet."};
    }

    // Step 1: Validate target BEFORE closing or touching active session
    notify("status_validating");
    auto val = validate_profile_snapshot(profile_id);
    if (!val.ok) {
        log_error("Pre-switch validation failed for " + profile_id + ": " + val.message);
        return {false, false, "validation_failed", val.message};
    }

    // Step 2: Safely close Antigravity completely
    notify("status_closing");
    if (platform_ && platform_->is_antigravity_running()) {
        if (!platform_->close_antigravity_safely(8000)) {
            log_error("Aborting switch: Antigravity IDE remained running.");
            return {false, false, "close_failed", "Could not close Antigravity IDE safely."};
        }
    }

    // Step 3: Mandatory unique pre-switch backup (never overwrites existing backups)
    notify("status_backing_up");
    std::string prev_hint = config_.last_selected_profile_id.empty()
                                ? "unknown"
                                : config_.last_selected_profile_id;
    std::string base_backup_name = "pre_switch_" + current_timestamp_compact() + "_" + sanitize_id(prev_hint);
    std::string backup_name = base_backup_name;
    int collision = 1;
    std::error_code ec;
    while (fs::exists(backups_dir() / backup_name, ec)) {
        backup_name = base_backup_name + "_" + std::to_string(collision++);
    }

    fs::path pre_switch_backup_path;
    auto bak = create_backup(backup_name, prev_hint, false, &pre_switch_backup_path);
    if (!bak.ok && bak.code != "no_session_data") {
        log_error("Aborting switch: pre-switch backup failed: " + bak.message);
        return {false, false, "backup_failed", bak.message};
    }
    prune_old_auto_backups(10);

    // Step 4: Restore target profile snapshot; automatically roll back on failure
    notify("status_restoring");
    auto rest = restore_session_from_dir(snapshot_dir_for(profile_id));
    if (!rest.ok) {
        log_error("Restore failed for " + profile_id + ": " + rest.message + " — attempting rollback.");
        bool rolled_back = false;
        if (!pre_switch_backup_path.empty()) {
            auto rb = restore_session_from_dir(pre_switch_backup_path);
            rolled_back = rb.ok;
            if (rolled_back) {
                log_info("Automatic rollback to pre-switch backup succeeded.");
            } else {
                log_error("Automatic rollback failed: " + rb.message);
            }
        }
        return {false, rolled_back,
                rolled_back ? "switch_rolled_back" : "switch_failed",
                rest.message};
    }

    // Step 5: Relaunch Antigravity IDE
    notify("status_launching");
    if (platform_ && !platform_->launch_antigravity(config_.antigravity_exe_path, {})) {
        log_error("Relaunch failed after restoring profile " + profile_id);
        return {false, false, "launch_failed",
                "Profile activated, but Antigravity IDE failed to launch. Check executable path in Settings."};
    }

    target->last_used_at = current_timestamp_iso();
    config_.last_selected_profile_id = profile_id;
    save_config();
    log_info("Activated profile " + profile_id + " and launched Antigravity IDE (user verification required).");
    return {true, false, "ok_verify_required",
            "Antigravity launched. Please verify the active Google account inside Antigravity IDE."};
}

} // namespace aqs
