#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif

namespace aqs::theme {

enum class AppTheme {
    DarkBlue,     // Modern Matte Charcoal-Slate + Cobalt Blue (Win11 Fluent / Linear)
    LightOrange   // Modern Warm Alabaster + Ember Orange (Win11 Fluent)
};

inline AppTheme& active_theme() {
    static AppTheme t = AppTheme::DarkBlue;
    return t;
}

inline bool is_light() { return active_theme() == AppTheme::LightOrange; }

inline std::string theme_code() {
    return is_light() ? "light_orange" : "dark_blue";
}

inline void set_theme_code(const std::string& code) {
    active_theme() = (code == "light_orange") ? AppTheme::LightOrange : AppTheme::DarkBlue;
}

// ---------- Dynamic Semantic Palette (Modern Matte Fluent) ----------

inline Gdiplus::Color SurfaceInputFill() {
    return is_light() ? Gdiplus::Color(255, 249, 250, 251)
                      : Gdiplus::Color(255, 13, 16, 22);
}

inline Gdiplus::Color TextPrimary() {
    return is_light() ? Gdiplus::Color(255, 17, 24, 39)
                      : Gdiplus::Color(255, 236, 240, 248);
}

inline Gdiplus::Color TextSecondary() {
    return is_light() ? Gdiplus::Color(255, 75, 85, 99)
                      : Gdiplus::Color(255, 152, 162, 179);
}

inline Gdiplus::Color TextTertiary() {
    return is_light() ? Gdiplus::Color(255, 107, 114, 128)
                      : Gdiplus::Color(255, 108, 118, 136);
}

inline Gdiplus::Color TextOnAccent() {
    return Gdiplus::Color(255, 255, 255, 255);
}

inline Gdiplus::Color AccentPrimary() {
    return is_light() ? Gdiplus::Color(255, 234, 88, 12)
                      : Gdiplus::Color(255, 59, 130, 246);
}

inline Gdiplus::Color StatusRunning() {
    return is_light() ? Gdiplus::Color(255, 16, 185, 129)
                      : Gdiplus::Color(255, 52, 211, 153);
}

inline Gdiplus::Color StatusStopped() {
    return is_light() ? Gdiplus::Color(255, 156, 163, 175)
                      : Gdiplus::Color(255, 113, 125, 146);
}

inline Gdiplus::Color DangerText() {
    return is_light() ? Gdiplus::Color(255, 220, 38, 38)
                      : Gdiplus::Color(255, 248, 113, 113);
}

inline Gdiplus::Color WarningText() {
    return is_light() ? Gdiplus::Color(255, 217, 119, 6)
                      : Gdiplus::Color(255, 251, 191, 36);
}

inline Gdiplus::Color HairlineColor() {
    return is_light() ? Gdiplus::Color(255, 229, 231, 235)
                      : Gdiplus::Color(255, 38, 43, 54);
}

inline Gdiplus::Color RowHighlightFill(bool selected) {
    if (is_light()) {
        return selected ? Gdiplus::Color(255, 255, 247, 237)
                        : Gdiplus::Color(255, 243, 244, 246);
    }
    return selected ? Gdiplus::Color(255, 27, 36, 52)
                    : Gdiplus::Color(255, 26, 30, 40);
}

inline Gdiplus::Color RowHighlightRim() {
    return is_light() ? Gdiplus::Color(255, 234, 88, 12)
                      : Gdiplus::Color(255, 59, 130, 246);
}

inline Gdiplus::Color BadgeFill() {
    return is_light() ? Gdiplus::Color(28, 234, 88, 12)
                      : Gdiplus::Color(30, 59, 130, 246);
}

inline Gdiplus::Color BadgeRim() {
    return is_light() ? Gdiplus::Color(90, 234, 88, 12)
                      : Gdiplus::Color(95, 59, 130, 246);
}

inline COLORREF CrSurfaceInput() {
    return is_light() ? RGB(249, 250, 251) : RGB(13, 16, 22);
}

inline COLORREF CrTextPrimary() {
    return is_light() ? RGB(17, 24, 39) : RGB(236, 240, 248);
}

inline COLORREF CrCaption() {
    return is_light() ? RGB(246, 247, 249) : RGB(15, 17, 21);
}

inline COLORREF CrBorderGlass() {
    return is_light() ? RGB(226, 230, 236) : RGB(38, 43, 54);
}


inline bool is_font_installed(const wchar_t* face_name) {
    struct Probe { bool found = false; };
    Probe probe;
    HDC hdc = GetDC(nullptr);
    if (!hdc) return false;
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy(lf.lfFaceName, face_name, LF_FACESIZE - 1);
    EnumFontFamiliesExW(
        hdc, &lf,
        [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp) -> int {
            reinterpret_cast<Probe*>(lp)->found = true;
            return 0;
        },
        reinterpret_cast<LPARAM>(&probe), 0);
    ReleaseDC(nullptr, hdc);
    return probe.found;
}

inline std::unique_ptr<Gdiplus::PrivateFontCollection>& embedded_font_collection_ptr() {
    static std::unique_ptr<Gdiplus::PrivateFontCollection> pfc;
    return pfc;
}

inline std::vector<HANDLE>& embedded_gdi_font_handles() {
    static std::vector<HANDLE> handles;
    return handles;
}

inline bool& embedded_vazir_ready() {
    static bool ready = false;
    return ready;
}

inline bool& embedded_fonts_initialized() {
    static bool initialized = false;
    return initialized;
}

// Loads embedded Vazirmatn Regular & Bold TTF from Win32 RCDATA (301, 302) for both GDI & GDI+.
inline void load_embedded_fonts() {
    if (embedded_fonts_initialized()) return;
    embedded_fonts_initialized() = true;
    auto& pfc = embedded_font_collection_ptr();
    if (!pfc) pfc = std::make_unique<Gdiplus::PrivateFontCollection>();
    HMODULE mod = GetModuleHandleW(nullptr);
    const WORD ids[2] = {301, 302};
    for (WORD id : ids) {
        HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(id), RT_RCDATA);
        if (!res) continue;
        HGLOBAL hmem = LoadResource(mod, res);
        if (!hmem) continue;
        void* ptr = LockResource(hmem);
        DWORD sz = SizeofResource(mod, res);
        if (ptr && sz > 0) {
            DWORD installed = 0;
            HANDLE hfont = AddFontMemResourceEx(ptr, sz, nullptr, &installed);
            if (hfont) embedded_gdi_font_handles().push_back(hfont);
            if (pfc->AddMemoryFont(ptr, static_cast<INT>(sz)) == Gdiplus::Ok) {
                embedded_vazir_ready() = true;
            }
        }
    }
}

// Must be called BEFORE Gdiplus::GdiplusShutdown() so PrivateFontCollection is destroyed while GDI+ is alive.
inline void shutdown_fonts() {
    embedded_vazir_ready() = false;
    embedded_fonts_initialized() = false;
    embedded_font_collection_ptr().reset();
    for (HANDLE h : embedded_gdi_font_handles()) {
        if (h) RemoveFontMemResourceEx(h);
    }
    embedded_gdi_font_handles().clear();
}

inline const Gdiplus::FontCollection* ui_font_collection(bool rtl) {
    load_embedded_fonts();
    auto& pfc = embedded_font_collection_ptr();
    return (rtl && embedded_vazir_ready() && pfc) ? pfc.get() : nullptr;
}

// Returns embedded Vazirmatn for Persian RTL (guaranteed crisp on every Windows 11 PC), Segoe UI for LTR.
inline const wchar_t* ui_font_family_name(bool rtl) {
    load_embedded_fonts();
    if (!rtl) return L"Segoe UI";
    if (embedded_vazir_ready()) return L"Vazirmatn";
    static const wchar_t* cached_fa = nullptr;
    if (!cached_fa) {
        if (is_font_installed(L"Vazirmatn")) {
            cached_fa = L"Vazirmatn";
        } else if (is_font_installed(L"Vazir")) {
            cached_fa = L"Vazir";
        } else {
            cached_fa = L"Segoe UI";
        }
    }
    return cached_fa;
}

inline void apply_win11_glass_frame(HWND hwnd) {
    BOOL dark = is_light() ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    COLORREF cap = CrCaption();
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &cap, sizeof(cap));
    COLORREF brd = CrBorderGlass();
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &brd, sizeof(brd));
}

inline void add_rounded_rect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float radius) {
    float max_r = std::min(r.Width, r.Height) * 0.5f;
    float rad = std::min(radius, max_r);
    if (rad <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    float d = rad * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline Gdiplus::RectF mirror_rect(const Gdiplus::RectF& r, float container_w, bool rtl) {
    if (!rtl) return r;
    return Gdiplus::RectF(container_w - (r.X + r.Width), r.Y, r.Width, r.Height);
}

// Clean, matte Windows 11 Fluent / Linear canvas (zero Windows 7 glossy bokeh)
inline void draw_liquid_ambient_bg(Gdiplus::Graphics& g, float w, float h) {
    if (is_light()) {
        Gdiplus::SolidBrush bg(Gdiplus::Color(255, 246, 247, 249));
        g.FillRectangle(&bg, 0.0f, 0.0f, w, h);
    } else {
        Gdiplus::LinearGradientBrush bg(
            Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(0.0f, h),
            Gdiplus::Color(255, 15, 17, 21),
            Gdiplus::Color(255, 12, 14, 18));
        bg.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        g.FillRectangle(&bg, 0.0f, 0.0f, w, h);
    }
}

// Clean elevated matte card with crisp 1px hairline border (Linear / Win11 Fluent)
inline void draw_glass_panel(Gdiplus::Graphics& g,
                             const Gdiplus::RectF& r,
                             float radius,
                             bool selected,
                             bool hovered) {
    // Clamp overly bulbous radii into a crisp modern 12px card radius
    float rad = std::min(radius, 12.0f);

    // Subtle grounding shadow
    {
        Gdiplus::RectF sh_r(r.X, r.Y + 2.0f, r.Width, r.Height);
        Gdiplus::GraphicsPath sh_p;
        add_rounded_rect(sh_p, sh_r, rad);
        Gdiplus::SolidBrush sh_br(
            is_light() ? Gdiplus::Color(selected ? 18 : 10, 15, 23, 42)
                       : Gdiplus::Color(selected ? 52 : 34, 0, 0, 0));
        g.FillPath(&sh_br, &sh_p);
    }

    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, r, rad);

    if (is_light()) {
        Gdiplus::Color fill_c = selected
                                    ? Gdiplus::Color(255, 255, 251, 247)
                                    : (hovered ? Gdiplus::Color(255, 255, 255, 255)
                                               : Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::SolidBrush body(fill_c);
        g.FillPath(&body, &path);

        Gdiplus::Color rim_c = selected
                                   ? Gdiplus::Color(255, 234, 88, 12)
                                   : (hovered ? Gdiplus::Color(255, 203, 213, 225)
                                              : Gdiplus::Color(255, 226, 230, 236));
        Gdiplus::Pen rim_pen(rim_c, selected ? 1.4f : 1.0f);
        g.DrawPath(&rim_pen, &path);
    } else {
        Gdiplus::Color fill_c = selected
                                    ? Gdiplus::Color(255, 24, 30, 42)
                                    : (hovered ? Gdiplus::Color(255, 26, 30, 39)
                                               : Gdiplus::Color(255, 22, 25, 32));
        Gdiplus::SolidBrush body(fill_c);
        g.FillPath(&body, &path);

        Gdiplus::Color rim_c = selected
                                   ? Gdiplus::Color(255, 59, 130, 246)
                                   : (hovered ? Gdiplus::Color(255, 54, 62, 78)
                                              : Gdiplus::Color(255, 38, 43, 54));
        Gdiplus::Pen rim_pen(rim_c, selected ? 1.35f : 1.0f);
        g.DrawPath(&rim_pen, &path);
    }
}

// Flat modern rounded-square account badge (replaces Windows 7 glossy 3D orb)
inline void draw_accent_glass_orb(Gdiplus::Graphics& g,
                                  const Gdiplus::RectF& r,
                                  const std::wstring& number,
                                  bool selected, bool rtl = false) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, r, 10.0f);

    Gdiplus::Color fill_c, rim_c, txt_c;
    if (is_light()) {
        fill_c = selected ? Gdiplus::Color(255, 234, 88, 12)
                          : Gdiplus::Color(255, 243, 244, 246);
        rim_c  = selected ? Gdiplus::Color(255, 194, 65, 12)
                          : Gdiplus::Color(255, 220, 224, 232);
        txt_c  = selected ? Gdiplus::Color(255, 255, 255, 255)
                          : Gdiplus::Color(255, 55, 65, 81);
    } else {
        fill_c = selected ? Gdiplus::Color(255, 37, 99, 235)
                          : Gdiplus::Color(255, 31, 37, 48);
        rim_c  = selected ? Gdiplus::Color(255, 96, 165, 250)
                          : Gdiplus::Color(255, 48, 56, 70);
        txt_c  = selected ? Gdiplus::Color(255, 255, 255, 255)
                          : Gdiplus::Color(255, 209, 217, 230);
    }

    Gdiplus::SolidBrush br(fill_c);
    g.FillPath(&br, &path);
    Gdiplus::Pen rim(rim_c, 1.0f);
    g.DrawPath(&rim, &path);

    Gdiplus::FontFamily ff(ui_font_family_name(rtl), ui_font_collection(rtl));
    Gdiplus::Font font(&ff, 11.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::SolidBrush tbr(txt_c);
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(number.c_str(), -1, &font, r, &sf, &tbr);
}

// Recessed matte surface for text inputs / segmented tracks
inline void draw_glass_well(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius) {
    float rad = std::min(radius, 10.0f);
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, r, rad);
    Gdiplus::SolidBrush fill(SurfaceInputFill());
    g.FillPath(&fill, &path);

    Gdiplus::Pen pen(HairlineColor(), 1.0f);
    g.DrawPath(&pen, &path);
}

// Clean modern rounded button (crisp 8px radius, flat matte surfaces, zero glossy sheen)
inline void draw_glass_pill_button(Gdiplus::Graphics& g,
                                   const Gdiplus::RectF& r,
                                   const std::wstring& label,
                                   bool primary,
                                   bool danger,
                                   bool hovered,
                                   bool ghost,
                                   float font_pt,
                                   bool bold,
                                   bool rtl,
                                   bool disabled = false) {
    float radius = std::min(8.0f, r.Height * 0.45f);
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, r, radius);

    if (disabled) {
        Gdiplus::Color fill_c = is_light() ? Gdiplus::Color(255, 243, 245, 248)
                                           : Gdiplus::Color(255, 21, 25, 33);
        Gdiplus::Color rim_c  = is_light() ? Gdiplus::Color(255, 218, 223, 232)
                                           : Gdiplus::Color(255, 44, 50, 64);
        Gdiplus::SolidBrush body(fill_c);
        g.FillPath(&body, &path);
        Gdiplus::Pen pen(rim_c, 1.0f);
        g.DrawPath(&pen, &path);
    } else if (primary) {
        Gdiplus::Color fill_c, rim_c;
        if (is_light()) {
            fill_c = hovered ? Gdiplus::Color(255, 249, 115, 22) : Gdiplus::Color(255, 234, 88, 12);
            rim_c  = Gdiplus::Color(255, 194, 65, 12);
        } else {
            fill_c = hovered ? Gdiplus::Color(255, 79, 143, 247) : Gdiplus::Color(255, 59, 130, 246);
            rim_c  = Gdiplus::Color(255, 96, 165, 250);
        }
        Gdiplus::SolidBrush body(fill_c);
        g.FillPath(&body, &path);
        Gdiplus::Pen pen(rim_c, 1.0f);
        g.DrawPath(&pen, &path);
    } else if (!ghost || hovered) {
        Gdiplus::Color fill_c, rim_c;
        if (is_light()) {
            fill_c = danger ? Gdiplus::Color(hovered ? 38 : 18, 220, 38, 38)
                            : (hovered ? Gdiplus::Color(255, 243, 244, 246)
                                       : Gdiplus::Color(255, 255, 255, 255));
            rim_c  = danger ? Gdiplus::Color(hovered ? 160 : 90, 220, 38, 38)
                            : (hovered ? Gdiplus::Color(255, 203, 213, 225)
                                       : Gdiplus::Color(255, 226, 230, 236));
        } else {
            fill_c = danger ? Gdiplus::Color(hovered ? 56 : 28, 239, 68, 68)
                            : (hovered ? Gdiplus::Color(255, 38, 43, 55)
                                       : Gdiplus::Color(255, 29, 33, 42));
            rim_c  = danger ? Gdiplus::Color(hovered ? 175 : 95, 248, 113, 113)
                            : (hovered ? Gdiplus::Color(255, 68, 76, 94)
                                       : Gdiplus::Color(255, 45, 51, 64));
        }
        Gdiplus::SolidBrush body(fill_c);
        g.FillPath(&body, &path);
        Gdiplus::Pen pen(rim_c, 1.0f);
        g.DrawPath(&pen, &path);
    }

    Gdiplus::Color text_col = disabled
                                  ? TextTertiary()
                                  : (primary
                                         ? TextOnAccent()
                                         : (danger ? (hovered ? DangerText() : TextTertiary())
                                                   : (hovered ? TextPrimary() : (ghost ? TextSecondary() : TextPrimary()))));

    Gdiplus::FontFamily ff(ui_font_family_name(rtl), ui_font_collection(rtl));
    Gdiplus::Font font(&ff, font_pt, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
    Gdiplus::SolidBrush tbr(text_col);
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (rtl) sf.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);
    g.DrawString(label.c_str(), -1, &font, r, &sf, &tbr);
}

// Clean segmented toggle active pill
inline void draw_luminous_segment_pill(Gdiplus::Graphics& g, const Gdiplus::RectF& r) {
    float rad = std::min(7.0f, r.Height * 0.42f);
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, r, rad);

    Gdiplus::Color fill_c = is_light() ? Gdiplus::Color(255, 234, 88, 12)
                                       : Gdiplus::Color(255, 37, 99, 235);
    Gdiplus::Color rim_c  = is_light() ? Gdiplus::Color(255, 194, 65, 12)
                                       : Gdiplus::Color(255, 96, 165, 250);
    Gdiplus::SolidBrush body(fill_c);
    g.FillPath(&body, &path);
    Gdiplus::Pen pen(rim_c, 1.0f);
    g.DrawPath(&pen, &path);
}


// Native Win11 Dark/Light scrollbar & control theme for EDIT / LISTBOX controls (dynamically loaded from uxtheme.dll)
inline void apply_dark_control_theme(HWND ctrl) {
    if (!ctrl) return;
    using SetWindowThemeFn = HRESULT (WINAPI *)(HWND, LPCWSTR, LPCWSTR);
    static HMODULE hUx = LoadLibraryW(L"uxtheme.dll");
    static auto fn = hUx ? reinterpret_cast<SetWindowThemeFn>(reinterpret_cast<void*>(GetProcAddress(hUx, "SetWindowTheme"))) : nullptr;
    if (fn) {
        fn(ctrl, is_light() ? L"Explorer" : L"DarkMode_Explorer", nullptr);
    }
}

// Compact mini circular ring gauge (ideal for account cards & comparison rows)
inline void draw_mini_ring_gauge(Gdiplus::Graphics& g,
                                 const Gdiplus::RectF& r,
                                 int pct,
                                 float anim_progress,
                                 const Gdiplus::Color& stroke_col) {
    float pad = 2.0f;
    Gdiplus::RectF arc_r(r.X + pad, r.Y + pad, r.Width - pad * 2.0f, r.Height - pad * 2.0f);
    Gdiplus::Color track_c = is_light() ? Gdiplus::Color(255, 222, 227, 235)
                                        : Gdiplus::Color(255, 38, 44, 58);
    Gdiplus::Pen track_pen(track_c, 2.4f);
    g.DrawEllipse(&track_pen, arc_r);

    if (pct >= 0) {
        float frac = std::clamp(static_cast<float>(pct) / 100.0f, 0.0f, 1.0f) *
                     std::clamp(anim_progress, 0.0f, 1.0f);
        float sweep = (pct > 0) ? std::max(10.0f, 360.0f * frac) : 0.0f;
        if (sweep > 0.5f) {
            Gdiplus::Pen val_pen(stroke_col, 2.6f);
            val_pen.SetStartCap(Gdiplus::LineCapRound);
            val_pen.SetEndCap(Gdiplus::LineCapRound);
            g.DrawArc(&val_pen, arc_r, -90.0f, sweep);
        }
    }
}

// Crisp Teenage Engineering / Linear-inspired circular donut gauge with animated sweep
inline void draw_circular_ring_gauge(Gdiplus::Graphics& g,
                                     const Gdiplus::RectF& r,
                                     int pct,
                                     float anim_progress,
                                     const Gdiplus::Color& stroke_col,
                                     const std::wstring& center_txt,
                                     const std::wstring& sub_txt,
                                     bool rtl) {
    float thick = 6.2f;
    float inset = thick * 0.5f + 2.0f;
    Gdiplus::RectF arc_r(r.X + inset, r.Y + inset, r.Width - inset * 2.0f, r.Height - inset * 2.0f);

    // Subtle segmented track ring
    Gdiplus::Color track_c = is_light() ? Gdiplus::Color(255, 228, 232, 239)
                                        : Gdiplus::Color(255, 32, 37, 48);
    Gdiplus::Pen track_pen(track_c, thick);
    g.DrawEllipse(&track_pen, arc_r);

    if (pct > 0) {
        float frac = std::clamp(static_cast<float>(pct) / 100.0f, 0.0f, 1.0f) *
                     std::clamp(anim_progress, 0.0f, 1.0f);
        float sweep = std::max(8.0f, 360.0f * frac);
        // Subtle soft halo behind arc in dark mode
        if (!is_light()) {
            Gdiplus::Color glow_c(48, stroke_col.GetR(), stroke_col.GetG(), stroke_col.GetB());
            Gdiplus::Pen glow_pen(glow_c, thick + 3.0f);
            glow_pen.SetStartCap(Gdiplus::LineCapRound);
            glow_pen.SetEndCap(Gdiplus::LineCapRound);
            g.DrawArc(&glow_pen, arc_r, -90.0f, sweep);
        }
        Gdiplus::Pen val_pen(stroke_col, thick);
        val_pen.SetStartCap(Gdiplus::LineCapRound);
        val_pen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawArc(&val_pen, arc_r, -90.0f, sweep);
    }

    // Center bold percentage & tiny sub-caption
    Gdiplus::FontFamily ff(ui_font_family_name(rtl), ui_font_collection(rtl));
    Gdiplus::Font f_pct(&ff, 11.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::Font f_sub(&ff, 6.8f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
    Gdiplus::SolidBrush br_pct(pct >= 0 ? TextPrimary() : TextTertiary());
    Gdiplus::SolidBrush br_sub(TextTertiary());
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (rtl) sf.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

    if (!sub_txt.empty()) {
        Gdiplus::RectF r_pct(r.X, r.Y + r.Height * 0.22f, r.Width, r.Height * 0.36f);
        Gdiplus::RectF r_sub(r.X, r.Y + r.Height * 0.56f, r.Width, r.Height * 0.24f);
        g.DrawString(center_txt.c_str(), -1, &f_pct, r_pct, &sf, &br_pct);
        g.DrawString(sub_txt.c_str(), -1, &f_sub, r_sub, &sf, &br_sub);
    } else {
        g.DrawString(center_txt.c_str(), -1, &f_pct, r, &sf, &br_pct);
    }
}

// Artistic Pixel-Segmented LED/Block Progress Bar (discrete crisp micro-blocks)
inline void draw_pixel_segmented_bar(Gdiplus::Graphics& g,
                                     const Gdiplus::RectF& r,
                                     int pct,
                                     float anim_progress,
                                     const Gdiplus::Color& fill_col,
                                     int segments,
                                     bool rtl) {
    if (segments < 4) segments = 4;
    const float gap = 2.5f;
    float block_w = (r.Width - gap * static_cast<float>(segments - 1)) / static_cast<float>(segments);
    if (block_w < 2.0f) block_w = 2.0f;

    int lit_count = 0;
    if (pct > 0) {
        float eff = std::clamp(static_cast<float>(pct) / 100.0f, 0.0f, 1.0f) *
                    std::clamp(anim_progress, 0.0f, 1.0f);
        lit_count = std::max(1, static_cast<int>(std::round(eff * static_cast<float>(segments))));
        if (lit_count > segments) lit_count = segments;
    }

    Gdiplus::Color empty_c = is_light() ? Gdiplus::Color(255, 229, 233, 240)
                                        : Gdiplus::Color(255, 30, 35, 46);
    Gdiplus::Color empty_rim = is_light() ? Gdiplus::Color(255, 214, 220, 230)
                                          : Gdiplus::Color(255, 42, 49, 64);

    for (int i = 0; i < segments; ++i) {
        int visual_idx = rtl ? (segments - 1 - i) : i;
        float bx = r.X + static_cast<float>(visual_idx) * (block_w + gap);
        Gdiplus::RectF br(bx, r.Y, block_w, r.Height);
        Gdiplus::GraphicsPath bp;
        add_rounded_rect(bp, br, 2.0f);

        if (i < lit_count) {
            bool is_tip = (i == lit_count - 1);
            Gdiplus::Color c = fill_col;
            if (is_tip && !is_light()) {
                // Crisp subtle highlight on active leading pixel
                c = Gdiplus::Color(255,
                                   static_cast<BYTE>(std::min(255, static_cast<int>(fill_col.GetR()) + 28)),
                                   static_cast<BYTE>(std::min(255, static_cast<int>(fill_col.GetG()) + 28)),
                                   static_cast<BYTE>(std::min(255, static_cast<int>(fill_col.GetB()) + 28)));
            }
            Gdiplus::SolidBrush sb(c);
            g.FillPath(&sb, &bp);
        } else {
            Gdiplus::SolidBrush eb(empty_c);
            Gdiplus::Pen ep(empty_rim, 0.6f);
            g.FillPath(&eb, &bp);
            g.DrawPath(&ep, &bp);
        }
    }
}

// Minimalist artistic Game-HUD Pixel-Wave Loader (for async CLI polling)
inline void draw_pixel_wave_loader(Gdiplus::Graphics& g,
                                   const Gdiplus::RectF& r,
                                   int tick,
                                   const Gdiplus::Color& accent_col) {
    const int cols = 28;
    const float gap = 3.0f;
    float bw = (r.Width - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    if (bw < 3.0f) bw = 3.0f;

    float head = std::fmod(static_cast<float>(tick) * 0.65f, static_cast<float>(cols));
    Gdiplus::Color base_c = is_light() ? Gdiplus::Color(255, 226, 231, 238)
                                       : Gdiplus::Color(255, 30, 36, 48);

    for (int i = 0; i < cols; ++i) {
        float dist = std::fabs(static_cast<float>(i) - head);
        float wrap_dist = std::min(dist, static_cast<float>(cols) - dist);
        float wave = std::exp(-(wrap_dist * wrap_dist) / 8.5f); // crisp Gaussian pixel pulse
        // Secondary subtle harmonic ripple
        float ripple = 0.5f + 0.5f * std::sin(static_cast<float>(i) * 0.45f - static_cast<float>(tick) * 0.25f);
        float energy = std::clamp(wave * 0.85f + ripple * 0.15f, 0.0f, 1.0f);

        float bh = std::max(3.0f, r.Height * (0.28f + 0.72f * energy));
        float by = r.Y + (r.Height - bh) * 0.5f;
        float bx = r.X + static_cast<float>(i) * (bw + gap);

        Gdiplus::RectF pr(bx, by, bw, bh);
        Gdiplus::GraphicsPath pp;
        add_rounded_rect(pp, pr, 1.6f);

        BYTE a = static_cast<BYTE>(std::clamp(45.0f + energy * 210.0f, 45.0f, 255.0f));
        Gdiplus::Color col = (wave > 0.14f)
                                 ? Gdiplus::Color(a, accent_col.GetR(), accent_col.GetG(), accent_col.GetB())
                                 : base_c;
        Gdiplus::SolidBrush sb(col);
        g.FillPath(&sb, &pp);
    }
}

} // namespace aqs::theme
