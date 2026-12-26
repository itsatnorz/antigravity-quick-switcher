#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../core/i18n.hpp"
#include "../core/profile_engine.hpp"
#include "../core/account_advisor.hpp"
#include <string>
#include <vector>

namespace aqs {

// Modal dialog to create or edit an account name + optional note/email.
bool show_profile_name_dialog(HWND parent,
                              const I18n& i18n,
                              const std::wstring& title,
                              const std::wstring& initial_name,
                              const std::wstring& initial_note,
                              std::string& out_utf8_name,
                              std::string& out_utf8_note);

// Modal Settings & Backup Recovery dialog.
bool show_settings_dialog(HWND parent,
                          const I18n& i18n,
                          ProfileEngine& engine,
                          IPlatformOps& platform,
                          std::string& out_status_msg);

// Modal In-App Bilingual Step-by-Step Visual Guide & Security Tour dialog.
void show_help_dialog(HWND parent, const I18n& i18n);

// Modal Models & Usage Snapshot dialog (paste parser + allowlisted read-only local config check).
bool show_usage_dialog(HWND parent,
                       const I18n& i18n,
                       const std::string& profile_id,
                       ProfileEngine& engine,
                       std::string& out_status_msg,
                       const IPlatformOps* platform = nullptr,
                       const std::string& active_profile_id = "");

// Modal Create Task Checkpoint dialog (read-only Git preview + task notes).
bool show_create_checkpoint_dialog(HWND parent,
                                   const I18n& i18n,
                                   const std::filesystem::path& storage_root,
                                   const std::string& active_account_id,
                                   const std::string& active_account_label,
                                   bool pre_switch_mode,
                                   std::string& out_status_msg);

// Modal Saved Task Checkpoints & Recovery Prompt inspector dialog.
void show_checkpoints_dialog(HWND parent,
                             const I18n& i18n,
                             const std::filesystem::path& storage_root,
                             const std::string& active_account_id,
                             const std::string& active_account_label,
                             std::string& out_status_msg);

// Live-scanned active workspace context preview shown BEFORE switching accounts.
struct LiveHandoffPreview {
    std::string project_name;
    std::string project_path;
    std::string branch;
    bool is_git_repo = false;
    std::vector<std::string> modified_files; // Git changed files or most recently edited files
};

// Modern, transparent Pre-Switch Smart Handoff dialog with live workspace context preview.
PreSwitchChoice show_pre_switch_choice_dialog(HWND parent,
                                              const I18n& i18n,
                                              const std::string& from_label,
                                              const std::string& to_label,
                                              bool ide_running,
                                              std::string* out_quick_note = nullptr,
                                              const LiveHandoffPreview* preview = nullptr);

} // namespace aqs
