#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include "quota_snapshot.hpp"

namespace aqs {

inline std::filesystem::path path_from_utf8(const std::string& utf8) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

enum class SwitchMode {
    SnapshotSwap,    // Safe backup + atomic session & DPAPI keyring swap
    IsolatedDataDir  // Separate --user-data-dir per profile
};

struct AccountProfile {
    std::string id;            // Stable unique ID, e.g. "acct_1"
    std::string label;         // Display name, e.g. "Account 1"
    bool has_snapshot = false; // True once a valid session snapshot is saved
    std::string saved_at;      // ISO-8601 local timestamp
    std::string last_used_at;  // ISO-8601 local timestamp
    std::string notes;         // Optional non-sensitive user note
    QuotaSnapshot quota;       // Optional usage/quota snapshot (separate weekly & 5h)
};

struct AppConfig {
    std::string language = "en";       // "en" or "fa"
    std::string theme = "dark_blue";   // "dark_blue" or "light_orange"
    std::string antigravity_exe_path;
    std::string antigravity_data_dir;
    std::string last_selected_profile_id;
    SwitchMode switch_mode = SwitchMode::SnapshotSwap;
    std::vector<AccountProfile> profiles;
};

struct BackupEntry {
    std::string name;
    std::string created_at;
    std::string profile_hint;
    std::filesystem::path path;
};

struct OperationResult {
    bool ok = false;
    bool rolled_back = false;
    std::string code;    // Machine-readable status code
    std::string message; // Human-readable (non-sensitive) message
};

struct CredentialSnapshot {
    bool present = false;
    std::string target_name;
    std::vector<uint8_t> protected_blob; // DPAPI-encrypted bytes on Windows; opaque locally
};

// Abstract platform hooks so the core switching engine is 100% unit-testable
// on Linux and binds directly to Win32 APIs on Windows 11.
class IPlatformOps {
public:
    virtual ~IPlatformOps() = default;

    virtual bool is_antigravity_running() const = 0;
    virtual bool close_antigravity_safely(int timeout_ms) = 0;
    virtual bool launch_antigravity(const std::string& exe_path,
                                    const std::vector<std::string>& args) = 0;
    virtual std::string detect_antigravity_exe() const = 0;
    virtual std::string detect_antigravity_data_dir() const = 0;

    // Captures Windows Credential Manager Antigravity/Gemini credential encrypted via DPAPI.
    // Never returns plaintext tokens to logs or UI.
    virtual bool capture_protected_credential(CredentialSnapshot& out_snap) const = 0;
    virtual bool restore_protected_credential(const CredentialSnapshot& snap) const = 0;
    virtual bool clear_active_credential() const = 0;
};

class ProfileEngine {
public:
    static constexpr size_t kMinDefaultProfiles = 2;
    static constexpr size_t kMaxProfiles = 10;

    ProfileEngine(std::filesystem::path app_storage_dir, IPlatformOps* platform);

    bool load_config();
    bool save_config() const;

    const AppConfig& config() const { return config_; }
    AppConfig& config_mut() { return config_; }

    // Profile management
    OperationResult add_profile(const std::string& label, const std::string& notes = "");
    OperationResult rename_profile(const std::string& id, const std::string& new_label, const std::string& new_notes = "__KEEP__");
    OperationResult delete_profile(const std::string& id);
    const AccountProfile* find_profile(const std::string& id) const;
    OperationResult update_profile_quota(const std::string& id, const QuotaSnapshot& snap);
    OperationResult clear_profile_quota(const std::string& id);
    LocalOveragesReading refresh_local_overages_config(const std::string& id, const std::filesystem::path& user_home_dir);

    // Validation, Security Allowlists & Hashing
    static bool is_valid_profile_id(const std::string& id);
    static bool is_valid_credential_target(const std::string& target);
    static bool is_tracked_relative_file(const std::string& rel);
    static uint32_t crc32_file(const std::filesystem::path& file_path);
    static bool is_valid_sqlite_header(const std::filesystem::path& file_path);
    static std::string redact_sensitive_text(const std::string& input);

    bool config_corrupt() const { return config_corrupt_; }
    size_t prune_old_auto_backups(size_t keep_newest = 10);

    // Snapshot & Backup operations
    OperationResult capture_current_session(const std::string& profile_id, bool allow_overwrite);
    OperationResult validate_profile_snapshot(const std::string& profile_id) const;

    OperationResult create_backup(const std::string& backup_name,
                                  const std::string& profile_hint,
                                  bool allow_overwrite,
                                  std::filesystem::path* out_backup_path = nullptr);
    std::vector<BackupEntry> list_backups() const;
    OperationResult restore_backup(const std::filesystem::path& backup_path);

    // Main One-Click Switch workflow
    using ProgressCallback = std::function<void(const std::string& stage_key)>;
    OperationResult switch_to_profile(const std::string& profile_id,
                                      ProgressCallback on_progress = nullptr);

    std::filesystem::path storage_root() const { return storage_root_; }
    std::filesystem::path profiles_dir() const { return storage_root_ / "profiles"; }
    std::filesystem::path backups_dir() const { return storage_root_ / "backups"; }
    std::filesystem::path log_file_path() const { return storage_root_ / "switcher.log"; }
    std::filesystem::path isolated_dir_for(const std::string& profile_id) const {
        return storage_root_ / "isolated_userdata" / profile_id;
    }

    void log_info(const std::string& msg) const;
    void log_error(const std::string& msg) const;

private:
    std::filesystem::path storage_root_;
    IPlatformOps* platform_;
    AppConfig config_;
    bool config_corrupt_ = false;
    bool profiles_initialized_ = false;

    std::filesystem::path config_path() const { return storage_root_ / "config.json"; }
    std::filesystem::path snapshot_dir_for(const std::string& profile_id) const {
        return profiles_dir() / profile_id;
    }

    static std::string current_timestamp_iso();
    static std::string current_timestamp_compact();
    static std::string sanitize_id(const std::string& s);

    OperationResult copy_active_session_to_dir(const std::filesystem::path& dest_dir,
                                               const std::string& label_hint) const;
    OperationResult restore_session_from_dir(const std::filesystem::path& src_dir) const;
    OperationResult validate_snapshot_dir(const std::filesystem::path& dir) const;
};

} // namespace aqs
