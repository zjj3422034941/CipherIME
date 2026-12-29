#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <string>
#include "common/config.hpp"
#include "common/utf_utils.hpp"

namespace cime {

struct ThemePalette {
    bool is_dark = false;
    Gdiplus::Color bg_window;
    Gdiplus::Color bg_sidebar;
    Gdiplus::Color bg_card;
    Gdiplus::Color bg_card_hover;
    Gdiplus::Color bg_input;
    Gdiplus::Color border;
    Gdiplus::Color divider;
    Gdiplus::Color text_primary;
    Gdiplus::Color text_secondary;
    Gdiplus::Color text_muted;
    Gdiplus::Color accent;
    Gdiplus::Color accent_hover;
    Gdiplus::Color accent_soft;
    Gdiplus::Color accent_text;
    Gdiplus::Color security_green;
    Gdiplus::Color security_green_soft;
    Gdiplus::Color security_amber;
    Gdiplus::Color security_amber_soft;
    Gdiplus::Color danger_red;
    COLORREF edit_bg_ref;
    COLORREF edit_fg_ref;
    COLORREF border_ref;
};

inline ThemePalette get_theme_palette(ThemeId id) {
    ThemePalette p;
    if (id == ThemeId::SogouLight) {
        // Modern Sogou-style crisp light canvas + warm coral-orange accent (#FF6B2B)
        p.is_dark             = false;
        p.bg_window           = Gdiplus::Color(255, 245, 246, 248);  // Outer sidebar/chrome
        p.bg_sidebar          = Gdiplus::Color(255, 245, 246, 248);
        p.bg_card             = Gdiplus::Color(255, 247, 248, 250);  // Subtle card on pure white sheet
        p.bg_card_hover       = Gdiplus::Color(255, 239, 242, 247);
        p.bg_input            = Gdiplus::Color(255, 255, 255, 255);
        p.border              = Gdiplus::Color(255, 234, 237, 242);
        p.divider             = Gdiplus::Color(255, 238, 240, 244);
        p.text_primary        = Gdiplus::Color(255, 28, 32, 38);
        p.text_secondary      = Gdiplus::Color(255, 96, 104, 118);
        p.text_muted          = Gdiplus::Color(255, 152, 160, 174);
        p.accent              = Gdiplus::Color(255, 255, 107, 43);   // Signature Sogou Warm Orange
        p.accent_hover        = Gdiplus::Color(255, 238, 90, 28);
        p.accent_soft         = Gdiplus::Color(255, 255, 243, 236);
        p.accent_text         = Gdiplus::Color(255, 255, 255, 255);
        p.security_green      = Gdiplus::Color(255, 16, 185, 129);
        p.security_green_soft = Gdiplus::Color(255, 236, 253, 245);
        p.security_amber      = Gdiplus::Color(255, 245, 158, 11);
        p.security_amber_soft = Gdiplus::Color(255, 255, 251, 235);
        p.danger_red          = Gdiplus::Color(255, 239, 68, 68);
        p.edit_bg_ref         = RGB(255, 255, 255);
        p.edit_fg_ref         = RGB(28, 32, 38);
        p.border_ref          = RGB(228, 232, 238);
    } else if (id == ThemeId::CyberShield) {
        p.is_dark             = true;
        p.bg_window           = Gdiplus::Color(255, 15, 23, 38);
        p.bg_sidebar          = Gdiplus::Color(255, 19, 29, 48);
        p.bg_card             = Gdiplus::Color(255, 24, 36, 58);
        p.bg_card_hover       = Gdiplus::Color(255, 32, 47, 74);
        p.bg_input            = Gdiplus::Color(255, 16, 25, 42);
        p.border              = Gdiplus::Color(255, 45, 63, 94);
        p.divider             = Gdiplus::Color(255, 35, 50, 76);
        p.text_primary        = Gdiplus::Color(255, 241, 245, 249);
        p.text_secondary      = Gdiplus::Color(255, 156, 175, 204);
        p.text_muted          = Gdiplus::Color(255, 100, 120, 152);
        p.accent              = Gdiplus::Color(255, 16, 185, 129);
        p.accent_hover        = Gdiplus::Color(255, 5, 150, 105);
        p.accent_soft         = Gdiplus::Color(255, 20, 56, 58);
        p.accent_text         = Gdiplus::Color(255, 255, 255, 255);
        p.security_green      = Gdiplus::Color(255, 52, 211, 153);
        p.security_green_soft = Gdiplus::Color(255, 18, 56, 52);
        p.security_amber      = Gdiplus::Color(255, 251, 191, 36);
        p.security_amber_soft = Gdiplus::Color(255, 60, 48, 22);
        p.danger_red          = Gdiplus::Color(255, 248, 113, 113);
        p.edit_bg_ref         = RGB(16, 25, 42);
        p.edit_fg_ref         = RGB(241, 245, 249);
        p.border_ref          = RGB(45, 63, 94);
    } else {
        // Refined Fluent Dark
        p.is_dark             = true;
        p.bg_window           = Gdiplus::Color(255, 24, 24, 27);
        p.bg_sidebar          = Gdiplus::Color(255, 30, 31, 36);
        p.bg_card             = Gdiplus::Color(255, 35, 37, 44);
        p.bg_card_hover       = Gdiplus::Color(255, 45, 48, 58);
        p.bg_input            = Gdiplus::Color(255, 24, 26, 31);
        p.border              = Gdiplus::Color(255, 56, 60, 72);
        p.divider             = Gdiplus::Color(255, 46, 50, 60);
        p.text_primary        = Gdiplus::Color(255, 244, 244, 246);
        p.text_secondary      = Gdiplus::Color(255, 161, 166, 179);
        p.text_muted          = Gdiplus::Color(255, 113, 118, 132);
        p.accent              = Gdiplus::Color(255, 59, 130, 246);
        p.accent_hover        = Gdiplus::Color(255, 37, 99, 235);
        p.accent_soft         = Gdiplus::Color(255, 30, 46, 74);
        p.accent_text         = Gdiplus::Color(255, 255, 255, 255);
        p.security_green      = Gdiplus::Color(255, 52, 211, 153);
        p.security_green_soft = Gdiplus::Color(255, 20, 52, 44);
        p.security_amber      = Gdiplus::Color(255, 251, 191, 36);
        p.security_amber_soft = Gdiplus::Color(255, 58, 46, 20);
        p.danger_red          = Gdiplus::Color(255, 248, 113, 113);
        p.edit_bg_ref         = RGB(24, 26, 31);
        p.edit_fg_ref         = RGB(244, 244, 246);
        p.border_ref          = RGB(56, 60, 72);
    }
    return p;
}

namespace ui_draw {

inline void add_round_rect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float radius) {
    float d = radius * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    if (d <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    path.CloseFigure();
}

inline void fill_round_rect(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius, Gdiplus::Color col) {
    Gdiplus::GraphicsPath path;
    add_round_rect(path, r, radius);
    Gdiplus::SolidBrush br(col);
    g.FillPath(&br, &path);
}

inline void stroke_round_rect(Gdiplus::Graphics& g, const Gdiplus::RectF& r, float radius,
                              Gdiplus::Color col, float width = 1.0f) {
    Gdiplus::GraphicsPath path;
    add_round_rect(path, r, radius);
    Gdiplus::Pen pen(col, width);
    g.DrawPath(&pen, &path);
}

inline void draw_text(Gdiplus::Graphics& g, const std::string& utf8, const Gdiplus::RectF& r,
                      float size_px, bool bold, Gdiplus::Color col,
                      Gdiplus::StringAlignment h_align = Gdiplus::StringAlignmentNear,
                      Gdiplus::StringAlignment v_align = Gdiplus::StringAlignmentCenter) {
    std::wstring w = utf8_to_wide(utf8);
    Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
    Gdiplus::Font font(&fam, size_px, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush br(col);
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(h_align);
    fmt.SetLineAlignment(v_align);
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(w.c_str(), (INT)w.size(), &font, r, &fmt, &br);
}

inline float measure_text_width(Gdiplus::Graphics& g, const std::string& utf8, float size_px, bool bold = false) {
    if (utf8.empty()) return 0.0f;
    std::wstring w = utf8_to_wide(utf8);
    Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
    Gdiplus::Font font(&fam, size_px, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::RectF out;
    g.MeasureString(w.c_str(), (INT)w.size(), &font, Gdiplus::PointF(0, 0), &out);
    return out.Width;
}

inline float draw_pill_badge(Gdiplus::Graphics& g, float x, float y, float h,
                             const std::string& text, Gdiplus::Color bg, Gdiplus::Color fg, float font_px = 11.5f) {
    float tw = measure_text_width(g, text, font_px, true);
    float w = tw + 16.0f;
    Gdiplus::RectF r(x, y, w, h);
    fill_round_rect(g, r, h * 0.5f, bg);
    draw_text(g, text, r, font_px, true, fg, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
    return w;
}

inline void draw_toggle_switch(Gdiplus::Graphics& g, const Gdiplus::RectF& r, bool on, const ThemePalette& th) {
    Gdiplus::Color track = on ? th.accent : th.border;
    fill_round_rect(g, r, r.Height * 0.5f, track);
    float pad = 3.0f;
    float d = r.Height - pad * 2.0f;
    float kx = on ? (r.X + r.Width - d - pad) : (r.X + pad);
    Gdiplus::SolidBrush knob(Gdiplus::Color(255, 255, 255, 255));
    g.FillEllipse(&knob, kx, r.Y + pad, d, d);
}

inline void draw_button(Gdiplus::Graphics& g, const Gdiplus::RectF& r, const std::string& text,
                        bool primary, bool hovered, const ThemePalette& th, float font_px = 13.0f) {
    Gdiplus::Color bg = primary ? (hovered ? th.accent_hover : th.accent)
                                : (hovered ? th.bg_card_hover : th.bg_card);
    Gdiplus::Color fg = primary ? th.accent_text : th.text_primary;
    fill_round_rect(g, r, 8.0f, bg);
    if (!primary) stroke_round_rect(g, r, 8.0f, th.border, 1.0f);
    draw_text(g, text, r, font_px, primary, fg, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
}

inline bool pt_in_rectf(float x, float y, const Gdiplus::RectF& r) {
    return x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height;
}

} // namespace ui_draw

} // namespace cime
