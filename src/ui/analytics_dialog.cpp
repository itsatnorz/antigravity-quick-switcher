#include "analytics_dialog.hpp"
#include "theme.hpp"
#include "../core/quota_analytics.hpp"

#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <vector>

namespace aqs {

namespace {

bool hit_rect_f(const Gdiplus::RectF& r, float x, float y) {
    return x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height;
}

struct RowHit {
    std::string profile_id;
    Gdiplus::RectF rect;
};

struct AnalyticsDlgState {
    const I18n* i18n = nullptr;
    const ProfileEngine* engine = nullptr;
    std::string selected_profile_id;
    bool done = false;

    std::vector<AccountAnalyticsSummary> summaries;
    QuotaHistoryStore* history = nullptr;
    int64_t now_epoch = 0;

    int table_scroll_y = 0;
    int max_table_scroll_y = 0;
    std::vector<RowHit> row_hits;
    int hovered_row = -1;

    Gdiplus::RectF r_close{};
    bool close_hovered = false;
    float anim_p = 0.0f;
    float pulse_t = 0.0f;
};

std::wstring format_warning_label(const I18n* i18n, LimitWarningLevel lvl) {
    switch (lvl) {
        case LimitWarningLevel::None:
            return i18n->trw("ana_status_healthy");
        case LimitWarningLevel::ApproachingLimit:
            return i18n->trw("ana_status_low");
        case LimitWarningLevel::Exhausted:
            return i18n->trw("ana_status_exhausted");
        case LimitWarningLevel::Stale:
            return i18n->trw("ana_status_stale");
        default:
            return i18n->trw("ana_status_unknown");
    }
}

Gdiplus::Color warning_color(LimitWarningLevel lvl) {
    switch (lvl) {
        case LimitWarningLevel::None:
            return theme::StatusRunning();
        case LimitWarningLevel::ApproachingLimit:
        case LimitWarningLevel::Stale:
            return theme::WarningText();
        case LimitWarningLevel::Exhausted:
            return theme::DangerText();
        default:
            return theme::TextTertiary();
    }
}

std::wstring format_bucket_cell(const I18n* i18n,
                                const ProjectedBucketView& pv,
                                BucketHealth bh,
                                bool rtl,
                                bool is_5h = false,
                                bool free_weekly_only = false) {
    if (is_5h && free_weekly_only) {
        return rtl ? L"پلن پایه · فقط هفتگی" : L"Starter · Weekly Only";
    }
    if (bh == BucketHealth::Unknown || pv.remaining_pct < 0) {
        return i18n->trw("usage_unknown");
    }
    std::wstring out = format_percent_localized(pv.remaining_pct, rtl);
    if (bh == BucketHealth::Exhausted) {
        out += L" · " + i18n->trw("usage_exhausted");
    } else if (bh == BucketHealth::Stale) {
        out += L" · " + i18n->trw("usage_stale");
    } else if (is_5h && pv.remaining_pct >= 100 && !pv.reset_elapsed) {
        out += rtl ? L" · آماده" : L" · Ready";
    } else if (!pv.reset_elapsed && pv.seconds_until_reset >= 0) {
        std::wstring d = rtl ? format_duration_fa(pv.seconds_until_reset)
                             : utf8_to_wide(format_duration_en(pv.seconds_until_reset));
        out += L" · ~" + d;
    }
    return out;
}

std::wstring format_trend_cell(const I18n* i18n, const BucketTrend& wk, const BucketTrend& fh) {
    const BucketTrend& t = (wk.direction != TrendDirection::InsufficientData) ? wk : fh;
    switch (t.direction) {
        case TrendDirection::Decreasing: {
            std::wstring s = L"↓ " + std::to_wstring(t.delta_pct) + L"%";
            if (t.drop_per_hour >= 0.1) {
                std::ostringstream oss;
                oss << std::fixed << std::setprecision(1) << t.drop_per_hour;
                s += L" (" + utf8_to_wide(oss.str()) + L"%/h)";
            }
            return s;
        }
        case TrendDirection::Increasing:
            return L"↑ +" + std::to_wstring(t.delta_pct) + L"%";
        case TrendDirection::Stable:
            return i18n->trw("ana_trend_stable");
        default:
            return i18n->trw("ana_trend_insufficient");
    }
}

void draw_history_chart(Gdiplus::Graphics& g,
                        const Gdiplus::RectF& chart_card,
                        const AnalyticsDlgState* st,
                        bool rtl) {
    theme::draw_glass_panel(g, chart_card, 16.0f, false, false);

    Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
    Gdiplus::Font f_hdr(&ff, 9.4f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::Font f_big(&ff, 11.2f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
    Gdiplus::Font f_sm(&ff, 7.8f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
    Gdiplus::Font f_leg(&ff, 7.8f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);

    Gdiplus::SolidBrush br_pri(theme::TextPrimary());
    Gdiplus::SolidBrush br_sec(theme::TextSecondary());
    Gdiplus::SolidBrush br_ter(theme::TextTertiary());

    Gdiplus::StringFormat sf_l;
    sf_l.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_l.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_l.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf_l.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                        (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));

    Gdiplus::StringFormat sf_c;
    sf_c.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_c.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (rtl) sf_c.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);

    const AccountAnalyticsSummary* sel_sum = nullptr;
    for (const auto& s : st->summaries) {
        if (s.profile_id == st->selected_profile_id) {
            sel_sum = &s;
            break;
        }
    }

    float u = 1.0f - std::pow(1.0f - std::clamp(st->anim_p, 0.0f, 1.0f), 3.0f);
    float pulse = 0.5f + 0.5f * std::sin(st->pulse_t);

    std::wstring hdr_txt = st->i18n->trw("ana_chart_title");
    if (sel_sum && !sel_sum->profile_label.empty()) {
        hdr_txt += L"  ·  " + utf8_to_wide(sel_sum->profile_label);
    }
    Gdiplus::RectF hdr_r(chart_card.X + 16.0f, chart_card.Y + 10.0f, chart_card.Width - 32.0f, 22.0f);
    g.DrawString(hdr_txt.c_str(), -1, &f_hdr, hdr_r, &sf_l, &br_pri);

    // Split bottom card into: [Live Animated Donut Panel (196px)] + [Animated Pixel-Stepped Line Chart]
    const float donut_w = 196.0f;
    Gdiplus::RectF donut_box = rtl
        ? Gdiplus::RectF(chart_card.GetRight() - donut_w - 14.0f, chart_card.Y + 38.0f, donut_w, chart_card.Height - 50.0f)
        : Gdiplus::RectF(chart_card.X + 14.0f, chart_card.Y + 38.0f, donut_w, chart_card.Height - 50.0f);
    theme::draw_glass_well(g, donut_box, 12.0f);

    // Draw two sleek animated circular Donut gauges (Weekly & 5-Hour) inside donut_box
    int live_wk = sel_sum ? sel_sum->assessment.weekly_view.remaining_pct : -1;
    int live_5h = sel_sum ? sel_sum->assessment.five_hour_view.remaining_pct : -1;

    auto draw_donut = [&](float dcx, float dcy, float rad, int pct, Gdiplus::Color col, const std::wstring& lbl) {
        Gdiplus::RectF rr(dcx - rad, dcy - rad, rad * 2.0f, rad * 2.0f);
        Gdiplus::Pen track(Gdiplus::Color(theme::is_light() ? 35 : 52, 148, 163, 184), 6.5f);
        g.DrawEllipse(&track, rr);
        if (pct >= 0) {
            float sweep = 360.0f * (static_cast<float>(std::clamp(pct, 0, 100)) / 100.0f) * u;
            if (sweep > 1.0f) {
                Gdiplus::Pen arc_p(col, 6.5f);
                arc_p.SetStartCap(Gdiplus::LineCapRound);
                arc_p.SetEndCap(Gdiplus::LineCapRound);
                g.DrawArc(&arc_p, rr, -90.0f, sweep);

                // Glowing active tip bead
                float ang = (-90.0f + sweep) * 3.1415926f / 180.0f;
                float tx = dcx + std::cos(ang) * rad;
                float ty = dcy + std::sin(ang) * rad;
                Gdiplus::SolidBrush halo(Gdiplus::Color(static_cast<BYTE>(60 + 55 * pulse), col.GetR(), col.GetG(), col.GetB()));
                g.FillEllipse(&halo, tx - 6.0f, ty - 6.0f, 12.0f, 12.0f);
                Gdiplus::SolidBrush tip(Gdiplus::Color(255, 255, 255, 255));
                g.FillEllipse(&tip, tx - 2.5f, ty - 2.5f, 5.0f, 5.0f);
            }
            int disp_pct = static_cast<int>(std::round(static_cast<float>(pct) * u));
            std::wstring vstr = format_percent_localized(disp_pct, rtl);
            g.DrawString(vstr.c_str(), -1, &f_big,
                         Gdiplus::RectF(dcx - 38.0f, dcy - 14.0f, 76.0f, 22.0f), &sf_c, &br_pri);
        } else {
            g.DrawString(L"—", -1, &f_big,
                         Gdiplus::RectF(dcx - 32.0f, dcy - 14.0f, 64.0f, 22.0f), &sf_c, &br_ter);
        }
        g.DrawString(lbl.c_str(), -1, &f_sm,
                     Gdiplus::RectF(dcx - 46.0f, dcy + rad + 6.0f, 92.0f, 18.0f), &sf_c, &br_sec);
    };

    float dcy = donut_box.Y + donut_box.Height * 0.44f;
    Gdiplus::Color wk_col = (live_wk >= 0 && live_wk <= 20)
        ? (live_wk == 0 ? theme::DangerText() : theme::WarningText())
        : theme::AccentPrimary();
    draw_donut(donut_box.X + donut_box.Width * 0.27f, dcy, 34.0f, live_wk, wk_col,
               rtl ? L"هفتگی" : L"Weekly");
    draw_donut(donut_box.X + donut_box.Width * 0.73f, dcy, 34.0f, live_5h, theme::StatusRunning(),
               rtl ? L"۵ ساعته" : L"5-Hour");

    // Plot area beside donut_box
    float plot_x = rtl ? (chart_card.X + 52.0f) : (donut_box.GetRight() + 50.0f);
    float plot_w = chart_card.Width - donut_w - 84.0f;
    Gdiplus::RectF plot(plot_x, chart_card.Y + 56.0f, plot_w, chart_card.Height - 90.0f);
    theme::draw_glass_well(g, plot, 10.0f);

    // Compact legend above plot
    float leg_y = chart_card.Y + 35.0f;
    const float item_w = 122.0f;
    auto draw_legend_item = [&](int idx, const Gdiplus::Color& col, const std::wstring& txt) {
        Gdiplus::SolidBrush b(col);
        Gdiplus::StringFormat sf_leg;
        sf_leg.SetAlignment(Gdiplus::StringAlignmentNear);
        sf_leg.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        if (rtl) {
            sf_leg.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);
            float rx = plot.GetRight() - static_cast<float>(idx) * item_w;
            g.FillRectangle(&b, rx - 8.0f, leg_y + 4.0f, 8.0f, 8.0f);
            g.DrawString(txt.c_str(), -1, &f_leg, Gdiplus::RectF(rx - item_w + 4.0f, leg_y, item_w - 16.0f, 16.0f), &sf_leg, &br_sec);
        } else {
            float lx = plot.X + static_cast<float>(idx) * item_w;
            g.FillRectangle(&b, lx, leg_y + 4.0f, 8.0f, 8.0f);
            g.DrawString(txt.c_str(), -1, &f_leg, Gdiplus::RectF(lx + 12.0f, leg_y, item_w - 16.0f, 16.0f), &sf_leg, &br_sec);
        }
    };
    draw_legend_item(0, theme::AccentPrimary(), st->i18n->trw("ana_legend_weekly"));
    draw_legend_item(1, theme::StatusRunning(), st->i18n->trw("ana_legend_5h"));
    draw_legend_item(2, theme::WarningText(), st->i18n->trw("ana_legend_warn"));

    // Pixel-grid backdrop inside plot
    {
        Gdiplus::Pen pg(Gdiplus::Color(theme::is_light() ? 18 : 22, 148, 163, 184), 1.0f);
        for (float gx = plot.X + 24.0f; gx < plot.GetRight() - 10.0f; gx += 24.0f) {
            g.DrawLine(&pg, gx, plot.Y + 6.0f, gx, plot.GetBottom() - 6.0f);
        }
    }

    Gdiplus::Pen grid_pen(theme::HairlineColor(), 1.0f);
    Gdiplus::StringFormat sf_axis;
    sf_axis.SetAlignment(Gdiplus::StringAlignmentFar);
    sf_axis.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    auto y_for_pct = [&](int pct) -> float {
        float clamped = static_cast<float>(std::clamp(pct, 0, 100)) / 100.0f;
        return plot.Y + plot.Height - 10.0f - clamped * (plot.Height - 20.0f);
    };

    const int grid_vals[3] = {0, 50, 100};
    for (int gv : grid_vals) {
        float gy = y_for_pct(gv);
        g.DrawLine(&grid_pen, plot.X + 6.0f, gy, plot.X + plot.Width - 6.0f, gy);
        std::wstring lbl = format_percent_localized(gv, rtl);
        g.DrawString(lbl.c_str(), -1, &f_sm,
                     Gdiplus::RectF(plot.X - 46.0f, gy - 8.0f, 42.0f, 16.0f),
                     &sf_axis, &br_ter);
    }

    // 20% warning dashed line
    {
        float y20 = y_for_pct(20);
        Gdiplus::Pen warn_pen(theme::WarningText(), 1.0f);
        warn_pen.SetDashStyle(Gdiplus::DashStyleDash);
        g.DrawLine(&warn_pen, plot.X + 6.0f, y20, plot.X + plot.Width - 6.0f, y20);
    }

    std::vector<QuotaHistoryEntry> pts;
    if (st->history && !st->selected_profile_id.empty()) {
        pts = st->history->entries_for_profile(st->selected_profile_id);
    }
    // Always append current live reading if newer/different so chart NEVER lags behind table!
    if (sel_sum && (live_wk >= 0 || live_5h >= 0)) {
        bool need_live = pts.empty() ||
                         pts.back().weekly_pct != live_wk ||
                         pts.back().five_hour_pct != live_5h;
        if (need_live) {
            QuotaHistoryEntry live_e;
            live_e.profile_id = sel_sum->profile_id;
            live_e.profile_label = sel_sum->profile_label;
            live_e.weekly_pct = live_wk;
            live_e.five_hour_pct = live_5h;
            live_e.captured_at_iso = !sel_sum->captured_at_iso.empty() ? sel_sum->captured_at_iso : (rtl ? "آخرین ثبت" : "Latest");
            pts.push_back(live_e);
        }
    }
    if (pts.size() > 24) {
        pts.erase(pts.begin(), pts.end() - 24);
    }

    size_t valid_wk = 0, valid_5h = 0;
    for (const auto& e : pts) {
        if (e.weekly_pct >= 0) ++valid_wk;
        if (e.five_hour_pct >= 0) ++valid_5h;
    }

    if (valid_wk < 2 && valid_5h < 2) {
        Gdiplus::RectF empty_r(plot.X + 18.0f, plot.Y + 14.0f, plot.Width - 36.0f, plot.Height - 28.0f);
        std::wstring day1 = rtl
            ? L"نقطه اول شما ثبت شد ✓\nپس از یک بار مصرف توکن یا همگام‌سازی بعدی، نمودار پیکسلی به‌طور خودکار رسم می‌شود (داده جعلی ساخته نمی‌شود)."
            : L"First real reading recorded ✓\nAfter your next prompt or auto-sync, the pixel-stepped trend line will plot automatically (never fabricated).";
        g.DrawString(day1.c_str(), -1, &f_sm, empty_r, &sf_c, &br_sec);
    } else {
        auto x_for_idx = [&](size_t idx) -> float {
            if (pts.size() <= 1) return plot.X + plot.Width * 0.5f;
            float frac = static_cast<float>(idx) / static_cast<float>(pts.size() - 1);
            return plot.X + 14.0f + frac * (plot.Width - 28.0f);
        };

        // Animated left-to-right clip reveal for the pixel-stepped chart
        Gdiplus::GraphicsState pgs = g.Save();
        g.SetClip(Gdiplus::RectF(plot.X, plot.Y, plot.Width * (0.04f + 0.96f * u), plot.Height));

        auto plot_pixel_stepped = [&](bool is_5h, const Gdiplus::Color& col) {
            std::vector<Gdiplus::PointF> raw;
            for (size_t i = 0; i < pts.size(); ++i) {
                int v = is_5h ? pts[i].five_hour_pct : pts[i].weekly_pct;
                if (v < 0) continue;
                raw.push_back(Gdiplus::PointF(std::round(x_for_idx(i)), std::round(y_for_pct(v))));
            }
            if (raw.empty()) return;

            // Build crisp pixel-stepped path (horizontal -> vertical steps)
            std::vector<Gdiplus::PointF> stepped;
            stepped.push_back(raw[0]);
            for (size_t i = 1; i < raw.size(); ++i) {
                float mid_x = std::round((raw[i - 1].X + raw[i].X) * 0.5f);
                stepped.push_back(Gdiplus::PointF(mid_x, raw[i - 1].Y));
                stepped.push_back(Gdiplus::PointF(mid_x, raw[i].Y));
                stepped.push_back(raw[i]);
            }

            if (stepped.size() >= 2) {
                // Soft vertical glow fill underneath pixel line
                Gdiplus::GraphicsPath area;
                area.AddLines(stepped.data(), static_cast<INT>(stepped.size()));
                area.AddLine(stepped.back().X, plot.GetBottom() - 6.0f, stepped.front().X, plot.GetBottom() - 6.0f);
                area.CloseFigure();
                Gdiplus::LinearGradientBrush afill(
                    Gdiplus::PointF(plot.X, plot.Y), Gdiplus::PointF(plot.X, plot.GetBottom()),
                    Gdiplus::Color(theme::is_light() ? 38 : 48, col.GetR(), col.GetG(), col.GetB()),
                    Gdiplus::Color(0, col.GetR(), col.GetG(), col.GetB()));
                g.FillPath(&afill, &area);

                Gdiplus::Pen line_pen(col, 2.2f);
                line_pen.SetLineJoin(Gdiplus::LineJoinMiter);
                g.DrawLines(&line_pen, stepped.data(), static_cast<INT>(stepped.size()));
            }

            // Sharp pixel square nodes + pulsing beacon on the newest live point!
            Gdiplus::SolidBrush dot_br(col);
            Gdiplus::Pen dot_rim(theme::SurfaceInputFill(), 1.0f);
            for (size_t i = 0; i < raw.size(); ++i) {
                const auto& pt = raw[i];
                if (i + 1 == raw.size()) {
                    float pr = 5.5f + 4.5f * pulse;
                    Gdiplus::SolidBrush glow(Gdiplus::Color(static_cast<BYTE>(95 * (1.0f - pulse * 0.5f)), col.GetR(), col.GetG(), col.GetB()));
                    g.FillRectangle(&glow, pt.X - pr, pt.Y - pr, pr * 2.0f, pr * 2.0f);
                }
                g.FillRectangle(&dot_br, pt.X - 3.0f, pt.Y - 3.0f, 6.0f, 6.0f);
                g.DrawRectangle(&dot_rim, pt.X - 3.0f, pt.Y - 3.0f, 6.0f, 6.0f);
            }
        };

        plot_pixel_stepped(false, theme::AccentPrimary());
        plot_pixel_stepped(true, theme::StatusRunning());
        g.Restore(pgs);

        if (!pts.empty()) {
            std::wstring t_first = utf8_to_wide(pts.front().captured_at_iso);
            std::wstring t_last = utf8_to_wide(pts.back().captured_at_iso);
            Gdiplus::StringFormat sf_left;
            sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            Gdiplus::StringFormat sf_right;
            sf_right.SetAlignment(Gdiplus::StringAlignmentFar);
            sf_right.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            float ty = plot.Y + plot.Height + 4.0f;
            g.DrawString(t_first.c_str(), -1, &f_sm,
                         Gdiplus::RectF(plot.X, ty, plot.Width * 0.5f, 18.0f), &sf_left, &br_ter);
            g.DrawString(t_last.c_str(), -1, &f_sm,
                         Gdiplus::RectF(plot.X + plot.Width * 0.5f, ty, plot.Width * 0.5f, 18.0f), &sf_right, &br_ter);
        }
    }
}

LRESULT CALLBACK analytics_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<AnalyticsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<AnalyticsDlgState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            theme::apply_win11_glass_frame(hwnd);
            SetTimer(hwnd, 5199, 30, nullptr);
            return 0;
        }
        case WM_TIMER:
            if (wp == 5199 && st) {
                if (st->anim_p < 1.0f) st->anim_p = std::min(1.0f, st->anim_p + 0.065f);
                st->pulse_t += 0.03f;
                if (st->pulse_t >= 6.28318f) st->pulse_t -= 6.28318f;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_DESTROY:
            KillTimer(hwnd, 5199);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            st->table_scroll_y = std::clamp(st->table_scroll_y - (delta / 120) * 32, 0, st->max_table_scroll_y);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max(1, static_cast<int>(rc.right - rc.left));
            int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
            float fw = static_cast<float>(w);
            float fh = static_cast<float>(h);
            bool rtl = st->i18n->is_rtl();
            const float pad = 22.0f;

            Gdiplus::Bitmap bmp(w, h, PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&bmp);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
            theme::draw_liquid_ambient_bg(g, fw, fh);

            Gdiplus::FontFamily ff(theme::ui_font_family_name(rtl), theme::ui_font_collection(rtl));
            Gdiplus::Font f_hdr(&ff, 11.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_th(&ff, 8.2f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_cell(&ff, 8.3f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);
            Gdiplus::Font f_cell_b(&ff, 8.4f, Gdiplus::FontStyleBold, Gdiplus::UnitPoint);
            Gdiplus::Font f_sm(&ff, 7.6f, Gdiplus::FontStyleRegular, Gdiplus::UnitPoint);

            Gdiplus::SolidBrush br_pri(theme::TextPrimary());
            Gdiplus::SolidBrush br_sec(theme::TextSecondary());
            Gdiplus::SolidBrush br_ter(theme::TextTertiary());

            Gdiplus::StringFormat sf_l;
            sf_l.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_l.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sf_l.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            sf_l.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap |
                                (rtl ? Gdiplus::StringFormatFlagsDirectionRightToLeft : 0));

            // Header
            g.DrawString(st->i18n->trw("dlg_analytics_title").c_str(), -1, &f_hdr,
                         Gdiplus::RectF(pad, 12.0f, fw - pad * 2.0f, 28.0f), &sf_l, &br_pri);
            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, 0.0f, 48.0f, fw, 48.0f);
            }

            // Section 1: Side-by-side Account Comparison Table
            Gdiplus::RectF tbl_card(pad, 58.0f, fw - pad * 2.0f, 232.0f);
            theme::draw_glass_panel(g, tbl_card, 16.0f, false, false);

            float col_x[5];
            float col_w[5];
            float inner_w = tbl_card.Width - 24.0f;
            col_w[0] = inner_w * 0.19f; // Account
            col_w[1] = inner_w * 0.24f; // Weekly
            col_w[2] = inner_w * 0.24f; // 5-Hour
            col_w[3] = inner_w * 0.17f; // Trend
            col_w[4] = inner_w * 0.16f; // Status
            col_x[0] = tbl_card.X + 12.0f;
            for (int c = 1; c < 5; ++c) col_x[c] = col_x[c - 1] + col_w[c - 1];

            const char* col_keys[5] = {
                "ana_col_account", "ana_col_weekly", "ana_col_5h", "ana_col_trend", "ana_col_status"
            };
            float th_y = tbl_card.Y + 8.0f;
            for (int c = 0; c < 5; ++c) {
                Gdiplus::RectF hr = theme::mirror_rect(Gdiplus::RectF(col_x[c] + 4.0f, th_y, col_w[c] - 8.0f, 22.0f), fw, rtl);
                g.DrawString(st->i18n->trw(col_keys[c]).c_str(), -1, &f_th, hr, &sf_l, &br_sec);
            }
            {
                Gdiplus::Pen dp(theme::HairlineColor(), 1.0f);
                g.DrawLine(&dp, tbl_card.X + 12.0f, th_y + 26.0f, tbl_card.X + tbl_card.Width - 12.0f, th_y + 26.0f);
            }

            float rows_top = th_y + 30.0f;
            float rows_h = tbl_card.Height - 58.0f;
            const float row_h = 34.0f;
            float total_rows_h = static_cast<float>(st->summaries.size()) * (row_h + 4.0f);
            st->max_table_scroll_y = std::max(0, static_cast<int>(std::ceil(total_rows_h - rows_h)));
            st->table_scroll_y = std::clamp(st->table_scroll_y, 0, st->max_table_scroll_y);

            st->row_hits.clear();
            {
                Gdiplus::GraphicsState cs = g.Save();
                g.SetClip(Gdiplus::RectF(tbl_card.X + 8.0f, rows_top, tbl_card.Width - 16.0f, rows_h));

                for (size_t i = 0; i < st->summaries.size(); ++i) {
                    const auto& s = st->summaries[i];
                    float ry = rows_top + static_cast<float>(i) * (row_h + 4.0f) - static_cast<float>(st->table_scroll_y);
                    if (ry + row_h < rows_top || ry > rows_top + rows_h) continue;

                    Gdiplus::RectF row_r(tbl_card.X + 10.0f, ry, tbl_card.Width - 20.0f, row_h);
                    bool is_sel = (s.profile_id == st->selected_profile_id);
                    bool is_hov = (static_cast<int>(st->row_hits.size()) == st->hovered_row);
                    st->row_hits.push_back({s.profile_id, row_r});

                    if (is_sel || is_hov) {
                        Gdiplus::GraphicsPath rp;
                        theme::add_rounded_rect(rp, row_r, 10.0f);
                        Gdiplus::SolidBrush rbg(theme::RowHighlightFill(is_sel));
                        g.FillPath(&rbg, &rp);
                        if (is_sel) {
                            Gdiplus::Pen rpen(theme::RowHighlightRim(), 1.0f);
                            g.DrawPath(&rpen, &rp);
                        }
                    }

                    std::wstring c_acct = utf8_to_wide(s.profile_label);
                    bool free_wk_only = (s.assessment.weekly_view.remaining_pct >= 0 &&
                                         s.assessment.five_hour_view.remaining_pct < 0);
                    std::wstring c_wk = format_bucket_cell(st->i18n, s.assessment.weekly_view, s.assessment.weekly_health, rtl, false, false);
                    std::wstring c_5h = format_bucket_cell(st->i18n, s.assessment.five_hour_view, s.assessment.five_hour_health, rtl, true, free_wk_only);
                    std::wstring c_tr = format_trend_cell(st->i18n, s.weekly_trend, s.five_hour_trend);
                    std::wstring c_st = format_warning_label(st->i18n, s.warning_level);

                    Gdiplus::SolidBrush br_wk(s.assessment.weekly_health == BucketHealth::Exhausted
                                                  ? theme::DangerText()
                                                  : ((s.weekly_low || s.assessment.weekly_health == BucketHealth::Stale)
                                                         ? theme::WarningText()
                                                         : theme::TextPrimary()));
                    Gdiplus::SolidBrush br_5h(s.assessment.five_hour_health == BucketHealth::Exhausted
                                                  ? theme::DangerText()
                                                  : ((s.five_hour_low || s.assessment.five_hour_health == BucketHealth::Stale)
                                                         ? theme::WarningText()
                                                         : theme::TextPrimary()));
                    Gdiplus::SolidBrush br_st(warning_color(s.warning_level));

                    Gdiplus::RectF r0 = theme::mirror_rect(Gdiplus::RectF(col_x[0] + 4.0f, ry, col_w[0] - 8.0f, row_h), fw, rtl);
                    Gdiplus::RectF r1 = theme::mirror_rect(Gdiplus::RectF(col_x[1] + 4.0f, ry, col_w[1] - 8.0f, row_h), fw, rtl);
                    Gdiplus::RectF r2 = theme::mirror_rect(Gdiplus::RectF(col_x[2] + 4.0f, ry, col_w[2] - 8.0f, row_h), fw, rtl);
                    Gdiplus::RectF r3 = theme::mirror_rect(Gdiplus::RectF(col_x[3] + 4.0f, ry, col_w[3] - 8.0f, row_h), fw, rtl);
                    Gdiplus::RectF r4 = theme::mirror_rect(Gdiplus::RectF(col_x[4] + 4.0f, ry, col_w[4] - 8.0f, row_h), fw, rtl);

                    auto draw_bucket_with_ring = [&](const Gdiplus::RectF& cell_r, const std::wstring& txt,
                                                     int pct, BucketHealth bh, bool low, Gdiplus::SolidBrush& br) {
                        if (pct >= 0) {
                            Gdiplus::Color gc = (bh == BucketHealth::Exhausted) ? theme::DangerText()
                                              : ((low || bh == BucketHealth::Stale) ? theme::WarningText()
                                                                                    : theme::StatusRunning());
                            float rsz = 16.0f;
                            float rx = rtl ? (cell_r.X + cell_r.Width - rsz) : cell_r.X;
                            theme::draw_mini_ring_gauge(g, Gdiplus::RectF(rx, cell_r.Y + (cell_r.Height - rsz) * 0.5f, rsz, rsz),
                                                        pct, 1.0f, gc);
                            Gdiplus::RectF tr = rtl ? Gdiplus::RectF(cell_r.X, cell_r.Y, cell_r.Width - 22.0f, cell_r.Height)
                                                    : Gdiplus::RectF(cell_r.X + 22.0f, cell_r.Y, cell_r.Width - 22.0f, cell_r.Height);
                            g.DrawString(txt.c_str(), -1, &f_cell, tr, &sf_l, &br);
                        } else {
                            g.DrawString(txt.c_str(), -1, &f_cell, cell_r, &sf_l, &br);
                        }
                    };

                    g.DrawString(c_acct.c_str(), -1, &f_cell_b, r0, &sf_l, &br_pri);
                    draw_bucket_with_ring(r1, c_wk, s.assessment.weekly_view.remaining_pct, s.assessment.weekly_health, s.weekly_low, br_wk);
                    draw_bucket_with_ring(r2, c_5h, s.assessment.five_hour_view.remaining_pct, s.assessment.five_hour_health, s.five_hour_low, br_5h);
                    g.DrawString(c_tr.c_str(), -1, &f_cell, r3, &sf_l, &br_sec);
                    g.DrawString(c_st.c_str(), -1, &f_cell_b, r4, &sf_l, &br_st);
                }
                g.Restore(cs);
            }

            // Hint at bottom of table card
            g.DrawString(st->i18n->trw("ana_select_hint").c_str(), -1, &f_sm,
                         Gdiplus::RectF(tbl_card.X + 14.0f, tbl_card.Y + tbl_card.Height - 20.0f,
                                        tbl_card.Width - 28.0f, 16.0f),
                         &sf_l, &br_ter);

            // Section 2: GDI+ Consumption History Chart
            Gdiplus::RectF chart_card(pad, 302.0f, fw - pad * 2.0f, fh - 302.0f - 64.0f);
            draw_history_chart(g, chart_card, st, rtl);

            // Honest provenance note + Close button
            st->r_close = theme::mirror_rect(
                Gdiplus::RectF(fw - pad - 104.0f, fh - 48.0f, 104.0f, 34.0f), fw, rtl);
            Gdiplus::RectF note_r = theme::mirror_rect(
                Gdiplus::RectF(pad, fh - 50.0f, fw - pad * 2.0f - 118.0f, 38.0f), fw, rtl);
            Gdiplus::StringFormat sf_wrap;
            sf_wrap.SetAlignment(Gdiplus::StringAlignmentNear);
            sf_wrap.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            if (rtl) sf_wrap.SetFormatFlags(Gdiplus::StringFormatFlagsDirectionRightToLeft);
            g.DrawString(st->i18n->trw("ana_honest_note").c_str(), -1, &f_sm, note_r, &sf_wrap, &br_ter);

            theme::draw_glass_pill_button(g, st->r_close, st->i18n->trw("dlg_close"),
                                          false, false, st->close_hovered, false, 8.8f, false, rtl);

            Gdiplus::Graphics scr(hdc);
            scr.DrawImage(&bmp, 0, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            bool ch = hit_rect_f(st->r_close, mx, my);
            int hr = -1;
            for (size_t i = 0; i < st->row_hits.size(); ++i) {
                if (hit_rect_f(st->row_hits[i].rect, mx, my)) {
                    hr = static_cast<int>(i);
                    break;
                }
            }
            if (ch != st->close_hovered || hr != st->hovered_row) {
                st->close_hovered = ch;
                st->hovered_row = hr;
                SetCursor(LoadCursorW(nullptr, (ch || hr >= 0) ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float mx = static_cast<float>(GET_X_LPARAM(lp));
            float my = static_cast<float>(GET_Y_LPARAM(lp));
            if (hit_rect_f(st->r_close, mx, my)) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            for (const auto& rh : st->row_hits) {
                if (hit_rect_f(rh.rect, mx, my)) {
                    st->selected_profile_id = rh.profile_id;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

void show_analytics_dialog(HWND parent,
                           const I18n& i18n,
                           const ProfileEngine& engine,
                           const std::string& initial_profile_id) {
    static bool registered = false;
    const wchar_t* cls = L"AQS100AnalyticsDialogClass";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = analytics_dlg_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
        registered = true;
    }

    QuotaHistoryStore hist(engine.storage_root() / "quota_history.json");
    hist.load();

    AnalyticsDlgState st;
    st.i18n = &i18n;
    st.engine = &engine;
    st.history = &hist;
    st.now_epoch = current_unix_epoch();
    st.summaries = build_account_comparison(
        engine.config().profiles, engine.config().switch_mode, hist, st.now_epoch, 20);
    st.selected_profile_id = initial_profile_id;
    if (st.selected_profile_id.empty() && !st.summaries.empty()) {
        st.selected_profile_id = st.summaries.front().profile_id;
    }

    RECT prc{};
    GetWindowRect(parent, &prc);
    int w = 780, h = 620;
    int x = prc.left + ((prc.right - prc.left) - w) / 2;
    int y = prc.top + ((prc.bottom - prc.top) - h) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, cls, i18n.trw("dlg_analytics_title").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!dlg) return;

    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG msg{};
    while (!st.done) {
        BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
        if (gm == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (gm < 0) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
}

} // namespace aqs
