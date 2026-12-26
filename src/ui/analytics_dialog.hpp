#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../core/i18n.hpp"
#include "../core/profile_engine.hpp"
#include <string>

namespace aqs {

// Liquid Glass Quota Analytics, Side-by-Side Account Comparison & GDI+ Consumption History Chart.
void show_analytics_dialog(HWND parent,
                           const I18n& i18n,
                           const ProfileEngine& engine,
                           const std::string& initial_profile_id);

} // namespace aqs
