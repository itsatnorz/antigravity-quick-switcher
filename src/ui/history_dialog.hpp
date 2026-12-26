#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../core/i18n.hpp"
#include "../core/profile_engine.hpp"
#include <string>

namespace aqs {

// Liquid Glass Switch History & Unified Metadata Backup/Restore dialog.
// Returns true if a unified backup was restored (caller should reload config).
bool show_history_dialog(HWND parent,
                         const I18n& i18n,
                         ProfileEngine& engine,
                         std::string& out_status_msg);

} // namespace aqs
