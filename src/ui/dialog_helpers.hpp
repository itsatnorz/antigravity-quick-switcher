#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <filesystem>
#include <string>

namespace aqs::dlg_detail {

HFONT create_ui_font(int pt, bool bold = false, bool rtl = false);
std::wstring browse_for_exe(HWND owner, const std::wstring& initial);
std::wstring browse_for_folder(HWND owner);
bool hit_rect(const Gdiplus::RectF& r, float x, float y);
void run_modal_loop(HWND parent, HWND dlg, bool& done_flag);
std::filesystem::path get_win_user_home_dir();
std::wstring get_win_documents_dir();

} // namespace aqs::dlg_detail
