#pragma once

#include "i18n.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace aqs {

struct GitWorkspaceState {
    bool git_available = false;
    bool is_git_repo = false;
    std::string branch;
    std::string commit_hash;
    std::string commit_subject;
    std::vector<std::string> changed_files;
    std::string status_note; // Human-readable explanation when Git is missing or folder is not a repo
};

struct TaskCheckpoint {
    std::string id;
    std::string created_at;       // ISO-8601 local timestamp
    std::string account_id;
    std::string account_label;
    std::string project_path;
    std::string task_description;
    std::string last_prompt;
    std::string next_steps;
    std::string recovery_notes;
    GitWorkspaceState git;
};

// Strictly read-only Git workspace inspector.
// Runs ONLY read-only Git commands (rev-parse, log -1, status --porcelain).
// NEVER runs git reset, checkout, clean, stash, commit, or any mutating command.
// Never throws; on missing Git or non-Git folder, returns a safe state with status_note.
bool is_sensitive_repo_filename(const std::string& rel_path);

GitWorkspaceState inspect_git_workspace(const std::filesystem::path& project_path,
                                        const std::string& git_executable = "git");

// Generates a copyable recovery prompt to resume the task in Antigravity IDE.
// Explicitly states that it reflects user-recorded notes and local Git status only,
// and does not claim to recover inaccessible Antigravity hidden agent context.
std::string generate_recovery_prompt(const TaskCheckpoint& cp, bool persian = false);

// Local JSON store for TaskCheckpoints (<storage_root>/checkpoints.json).
// Uses safe atomic replacement (never deletes existing file before replacement commits).
// Stores recovery metadata locally only; never uploads source code or collects credentials.
struct CheckpointFilter {
    std::string keyword;           // Case-insensitive search across task, prompt, notes, project, account, git
    std::string account_id;        // Optional exact account_id filter
    std::string project_substring; // Optional case-insensitive project_path substring
};

// Filter checkpoints by keyword, account, and/or project (case-insensitive ASCII).
std::vector<TaskCheckpoint> filter_checkpoints(const std::vector<TaskCheckpoint>& list,
                                               const CheckpointFilter& filter);

// Redacts sensitive token/credential patterns before exporting checkpoints.
std::string redact_sensitive_text(const std::string& input);

// Rejects empty paths, path traversal (".."), and non-.json paths.
bool validate_checkpoint_transfer_path(const std::filesystem::path& p, std::string& out_reason);

class CheckpointStore {
public:
    using ReplaceFn = std::function<bool(const std::filesystem::path& tmp_path,
                                         const std::filesystem::path& target_path)>;

    explicit CheckpointStore(std::filesystem::path file_path);

    bool load();
    bool save() const;

    const std::vector<TaskCheckpoint>& list() const { return checkpoints_; }
    const TaskCheckpoint* find(const std::string& id) const;

    // Adds a checkpoint (assigns id & created_at if empty) and persists atomically to disk.
    // Returns true ONLY if persistence succeeded. On failure, rolls back in-memory state.
    bool add_checkpoint(TaskCheckpoint cp, TaskCheckpoint* out_saved = nullptr);

    // Removes a checkpoint metadata entry and persists atomically to disk.
    // Returns true ONLY if persistence succeeded. On failure, restores in-memory state.
    bool delete_checkpoint(const std::string& id);

    static constexpr size_t kMaxCheckpoints = 500;

    // Exports all checkpoints atomically to a validated .json path with sensitive-token redaction.
    bool export_to_file(const std::filesystem::path& dst_path, std::string& out_error) const;

    // Validates schema & path, merges new checkpoints (deduplicated by id), and persists atomically.
    // On invalid JSON or save failure, existing checkpoints remain completely untouched.
    bool import_from_file(const std::filesystem::path& src_path,
                          size_t& out_imported_count,
                          std::string& out_error);

    const std::filesystem::path& file_path() const { return file_path_; }
    const std::string& last_error() const { return last_error_; }

    // Optional hook for unit testing replacement failure without risking real files.
    void set_replace_hook(ReplaceFn fn) { replace_fn_ = std::move(fn); }

private:
    std::filesystem::path file_path_;
    std::vector<TaskCheckpoint> checkpoints_; // Stored newest-first
    mutable std::string last_error_;
    ReplaceFn replace_fn_;

    static bool default_atomic_replace(const std::filesystem::path& tmp_path,
                                       const std::filesystem::path& target_path);
    static std::string make_checkpoint_id();
    static std::string current_iso_timestamp();
};

// UI-facing persistence helper used by dialogs and tested directly by unit tests.
// Returns true on success; on failure sets out_is_error=true and a localized EN/FA error message.
bool save_checkpoint_for_ui(const std::filesystem::path& storage_root,
                            TaskCheckpoint cp,
                            const I18n& i18n,
                            std::string& out_ui_msg,
                            bool& out_is_error,
                            TaskCheckpoint* out_saved = nullptr,
                            CheckpointStore::ReplaceFn replace_hook = nullptr);

} // namespace aqs
