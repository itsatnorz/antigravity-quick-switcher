#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace aqs {

struct SwitchHistoryEntry {
    std::string id;
    std::string timestamp;       // ISO local timestamp
    std::string from_profile_id;
    std::string from_label;
    std::string to_profile_id;
    std::string to_label;
    std::string trigger;         // "manual" or "recommendation"
    std::string outcome;         // "switched", "cancelled", "checkpoint_failed", "failed"
    bool checkpoint_created = false;
    std::string note;
};

// Local atomic switch-history store (<storage_root>/history.json).
// Never stores passwords, OAuth tokens, cookies, or session database contents.
class SwitchHistoryStore {
public:
    static constexpr size_t kMaxEntries = 300;

    explicit SwitchHistoryStore(std::filesystem::path file_path);

    bool load();
    bool save() const;

    // Appends a new entry (newest-first in memory) and persists atomically.
    // On save failure, rolls back in-memory state and returns false.
    bool record_event(SwitchHistoryEntry entry);

    const std::vector<SwitchHistoryEntry>& list() const { return entries_; }
    const std::filesystem::path& file_path() const { return file_path_; }

private:
    std::filesystem::path file_path_;
    std::vector<SwitchHistoryEntry> entries_; // newest-first
    static std::string make_id();
    static std::string current_iso();
};

struct UnifiedBackupSummary {
    bool ok = false;
    std::string error_code;
    bool has_config = false;
    size_t checkpoint_count = 0;
    size_t quota_history_count = 0;
    size_t switch_history_count = 0;
};

// Rejects empty paths, path traversal (".."), and non-.json paths.
bool validate_backup_bundle_path(const std::filesystem::path& p, std::string& out_error);

// Exports non-secret app metadata (config.json, checkpoints.json, quota_history.json, history.json)
// into a single validated, token-redacted JSON bundle atomically.
// Never copies profile snapshots, DPAPI blobs, cookies, or SQLite auth databases.
UnifiedBackupSummary export_unified_backup(const std::filesystem::path& storage_root,
                                           const std::filesystem::path& dst_bundle_path);

// Validates and restores a unified JSON bundle into storage_root atomically.
// If any target file already exists and allow_overwrite == false, returns ok=false, error_code="overwrite_confirm_required".
UnifiedBackupSummary restore_unified_backup(const std::filesystem::path& src_bundle_path,
                                            const std::filesystem::path& storage_root,
                                            bool allow_overwrite);

} // namespace aqs
