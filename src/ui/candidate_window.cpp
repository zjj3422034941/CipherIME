#include "ui/candidate_window.hpp"
#include "ui/themes.hpp"
#include "ui/vector_icons.hpp"
#include "platform_win/win32_platform.hpp"
#include <algorithm>

namespace cime {

namespace {
const wchar_t* kCandClassName = L"CipherIME_CandidateWindow";
}

bool CandidateWindow::create(HINSTANCE hinst, Callbacks cb) {
    cb_ = std::move(cb);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kCandClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kCandClassName, L"", WS_POPUP,
        0, 0, 340, 86, nullptr, nullptr, hinst, this);
    if (!hwnd_) return false;
    Win32Platform::apply_modern_chrome(hwnd_, false, true);
    return true;
}

void CandidateWindow::destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void CandidateWindow::recompute_layout(int& out_w, int& out_h) {
    HDC dc = GetDC(hwnd_);
    Gdiplus::Graphics g(dc);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    std::string top_str = snap_.is_association_mode
                              ? "联想续写  按数字键连续上屏"
                              : (snap_.committed_prefix + snap_.display_pinyin);
    float top_w = ui_draw::measure_text_width(g, top_str, 14.0f, true) + 128.0f;

    cand_rects_.clear();

    if (layout_ == CandidateLayout::Vertical) {
        float row_y = 44.0f;
        float row_h = 32.0f;
        float max_w = std::max(240.0f, top_w);
        for (size_t i = 0; i < snap_.page_candidates.size(); ++i) {
            const auto& c = snap_.page_candidates[i];
            float tw = ui_draw::measure_text_width(g, c.text, 15.0f, true);
            float item_w = 28.0f + tw + 36.0f;
            if (item_w > max_w) max_w = item_w;
        }
        if (max_w > 520.0f) max_w = 520.0f;
        for (size_t i = 0; i < snap_.page_candidates.size(); ++i) {
            cand_rects_.emplace_back(10.0f, row_y + (float)i * (row_h + 2.0f), max_w - 20.0f, row_h);
        }
        float bottom_y = row_y + (float)snap_.page_candidates.size() * (row_h + 2.0f);
        if (snap_.total_pages > 1) {
            prev_rect_ = Gdiplus::RectF(max_w - 64.0f, bottom_y + 2.0f, 26.0f, 24.0f);
            next_rect_ = Gdiplus::RectF(max_w - 34.0f, bottom_y + 2.0f, 26.0f, 24.0f);
            bottom_y += 30.0f;
        } else {
            prev_rect_ = Gdiplus::RectF(0, 0, 0, 0);
            next_rect_ = Gdiplus::RectF(0, 0, 0, 0);
            bottom_y += 8.0f;
        }
        ReleaseDC(hwnd_, dc);
        out_w = (int)max_w;
        out_h = (int)bottom_y;
        return;
    }

    float cx = 14.0f;
    float row_y = 44.0f;
    float row_h = 34.0f;

    for (size_t i = 0; i < snap_.page_candidates.size(); ++i) {
        const auto& c = snap_.page_candidates[i];
        float tw = ui_draw::measure_text_width(g, c.text, 15.5f, true);
        bool show_dot = (!snap_.is_association_mode &&
                         (c.tag == CandidateTag::Association || c.tag == CandidateTag::PrefixComplete));
        float extra = show_dot ? 14.0f : 0.0f;
        float item_w = std::max(58.0f, 26.0f + tw + 16.0f + extra);
        cand_rects_.emplace_back(cx, row_y, item_w, row_h);
        cx += item_w + 6.0f;
    }

    float nav_w = (snap_.total_pages > 1) ? 74.0f : 14.0f;
    float raw_w = std::max({320.0f, top_w, cx + nav_w + 8.0f});
    if (raw_w > 860.0f) raw_w = 860.0f;

    // Anti-jitter width quantization (24px steps + hysteresis on shrink)
    int quant_w = (((int)raw_w + 23) / 24) * 24;
    if (last_horiz_w_ > 0 && quant_w < last_horiz_w_ && (last_horiz_w_ - quant_w) <= 48) {
        quant_w = last_horiz_w_;
    }
    last_horiz_w_ = quant_w;
    float total_w = (float)quant_w;

    if (snap_.total_pages > 1) {
        prev_rect_ = Gdiplus::RectF(total_w - 64.0f, row_y + 4.0f, 26.0f, 26.0f);
        next_rect_ = Gdiplus::RectF(total_w - 34.0f, row_y + 4.0f, 26.0f, 26.0f);
    } else {
        prev_rect_ = Gdiplus::RectF(0, 0, 0, 0);
        next_rect_ = Gdiplus::RectF(0, 0, 0, 0);
    }

    ReleaseDC(hwnd_, dc);
    out_w = quant_w;
    out_h = 86;
}

void CandidateWindow::update_and_show(const IMEStateSnapshot& snap, ThemeId theme,
                                      CandidateLayout layout, POINT anchor_screen) {
    snap_ = snap;
    theme_ = theme;
    layout_ = layout;
    hover_cand_ = -1;
    hover_nav_ = 0;

    if (!snap.active || snap.page_candidates.empty()) {
        hide();
        return;
    }

    int w = 340, h = 86;
    recompute_layout(w, h);
    POINT pos = Win32Platform::clamp_popup_to_monitor(anchor_screen, w, h);

    auto pal = get_theme_palette(theme_);
    Win32Platform::apply_modern_chrome(hwnd_, pal.is_dark, true, pal.border_ref);

    SetWindowPos(hwnd_, HWND_TOPMOST, pos.x, pos.y, w, h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void CandidateWindow::hide() {
    last_horiz_w_ = 0;
    if (visible_ && hwnd_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
    }
}

void CandidateWindow::paint(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC mem_dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem_dc, bmp);

    Gdiplus::Graphics g(mem_dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    auto th = get_theme_palette(theme_);
    Gdiplus::SolidBrush bg_br(th.bg_card);
    g.FillRectangle(&bg_br, 0, 0, w, h);

    ui_draw::stroke_round_rect(g, Gdiplus::RectF(0.5f, 0.5f, (float)w - 1.0f, (float)h - 1.0f), 8.0f, th.border, 1.0f);

    // Top row: ultra-clean pinyin or association indicator
    if (snap_.is_association_mode) {
        ui_icon::draw(g, ui_icon::Kind::Sparkles, 23.0f, 19.0f, 14.0f, th.accent, 1.5f);
        ui_draw::draw_text(g, "联想续写", Gdiplus::RectF(34.0f, 8.0f, 70.0f, 22.0f), 13.0f, true, th.accent);
        ui_draw::draw_text(g, "按数字键继续上屏", Gdiplus::RectF(100.0f, 8.0f, 150.0f, 22.0f), 11.5f, false, th.text_muted);
    } else {
        float x = 16.0f;
        if (!snap_.committed_prefix.empty()) {
            float pw = ui_draw::measure_text_width(g, snap_.committed_prefix, 15.0f, true);
            ui_draw::draw_text(g, snap_.committed_prefix, Gdiplus::RectF(x, 8.0f, pw + 4.0f, 24.0f),
                               15.0f, true, th.text_primary);
            x += pw + 4.0f;
        }
        ui_draw::draw_text(g, snap_.display_pinyin, Gdiplus::RectF(x, 8.0f, (float)w - x - 90.0f, 24.0f),
                           14.5f, true, th.accent);
    }

    // Show ONLY active security pill on top-right (zero visual clutter)
    float rx = (float)w - 12.0f;
    if (snap_.cipher_output_active) {
        float bw = 58.0f;
        rx -= bw;
        ui_draw::fill_round_rect(g, Gdiplus::RectF(rx, 9.0f, bw, 20.0f), 10.0f, th.security_green_soft);
        ui_icon::draw(g, ui_icon::Kind::Lock, rx + 13.0f, 19.0f, 11.0f, th.security_green, 1.4f);
        ui_draw::draw_text(g, "密文", Gdiplus::RectF(rx + 21.0f, 9.0f, 34.0f, 20.0f), 11.0f, true, th.security_green);
        rx -= 6.0f;
    }
    if (snap_.zero_trace_active) {
        float bw = 58.0f;
        rx -= bw;
        ui_draw::fill_round_rect(g, Gdiplus::RectF(rx, 9.0f, bw, 20.0f), 10.0f, th.security_amber_soft);
        ui_icon::draw(g, ui_icon::Kind::Shield, rx + 13.0f, 19.0f, 11.0f, th.security_amber, 1.4f);
        ui_draw::draw_text(g, "无痕", Gdiplus::RectF(rx + 21.0f, 9.0f, 34.0f, 20.0f), 11.0f, true, th.security_amber);
    }

    // Clean thin divider
    Gdiplus::Pen div_pen(th.divider, 1.0f);
    g.DrawLine(&div_pen, 12.0f, 38.0f, (float)w - 12.0f, 38.0f);

    // Bottom row: spacious numbered candidates
    for (size_t i = 0; i < snap_.page_candidates.size() && i < cand_rects_.size(); ++i) {
        const auto& c = snap_.page_candidates[i];
        const auto& r = cand_rects_[i];
        bool selected = ((int)i == snap_.selected_in_page);
        bool hovered = ((int)i == hover_cand_);

        if (selected) {
            ui_draw::fill_round_rect(g, r, 7.0f, th.accent);
        } else if (hovered) {
            ui_draw::fill_round_rect(g, r, 7.0f, th.bg_card_hover);
        }

        std::string num = std::to_string(i + 1);
        Gdiplus::Color num_col = selected ? Gdiplus::Color(210, 255, 255, 255) : th.text_muted;
        Gdiplus::Color txt_col = selected ? th.accent_text : th.text_primary;

        ui_draw::draw_text(g, num, Gdiplus::RectF(r.X + 8.0f, r.Y, 16.0f, r.Height), 13.0f, true, num_col);
        ui_draw::draw_text(g, c.text, Gdiplus::RectF(r.X + 25.0f, r.Y, r.Width - 30.0f, r.Height),
                           15.5f, selected, txt_col);

        // Subtle association sparkle dot on live-associated candidates
        if (!snap_.is_association_mode &&
            (c.tag == CandidateTag::Association || c.tag == CandidateTag::PrefixComplete)) {
            Gdiplus::Color scol = selected ? Gdiplus::Color(220, 255, 255, 255) : th.accent;
            ui_icon::draw(g, ui_icon::Kind::Sparkles, r.X + r.Width - 11.0f, r.Y + 11.0f, 9.0f, scol, 1.2f);
        }
    }

    // Crisp vector page chevrons
    if (snap_.total_pages > 1) {
        auto draw_nav = [&](const Gdiplus::RectF& nr, ui_icon::Kind k, bool enabled, bool hov) {
            if (hov && enabled) ui_draw::fill_round_rect(g, nr, 6.0f, th.bg_card_hover);
            Gdiplus::Color col = enabled ? th.text_secondary : th.text_muted;
            ui_icon::draw(g, k, nr.X + nr.Width * 0.5f, nr.Y + nr.Height * 0.5f, 13.0f, col, 1.6f);
        };
        draw_nav(prev_rect_, ui_icon::Kind::ChevronLeft, snap_.page_index > 0, hover_nav_ == -1);
        draw_nav(next_rect_, ui_icon::Kind::ChevronRight, snap_.page_index + 1 < snap_.total_pages, hover_nav_ == 1);
    }

    BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
    SelectObject(mem_dc, old);
    DeleteObject(bmp);
    DeleteDC(mem_dc);
}

LRESULT CALLBACK CandidateWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    CandidateWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<CandidateWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<CandidateWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->handle_msg(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CandidateWindow::handle_msg(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PRINTCLIENT:
            paint((HDC)wp);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd_, &ps);
            paint(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            int hc = -1, hn = 0;
            for (size_t i = 0; i < cand_rects_.size(); ++i) {
                if (ui_draw::pt_in_rectf(x, y, cand_rects_[i])) { hc = (int)i; break; }
            }
            if (ui_draw::pt_in_rectf(x, y, prev_rect_)) hn = -1;
            else if (ui_draw::pt_in_rectf(x, y, next_rect_)) hn = 1;
            if (hc != hover_cand_ || hn != hover_nav_) {
                hover_cand_ = hc;
                hover_nav_ = hn;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            for (size_t i = 0; i < cand_rects_.size(); ++i) {
                if (ui_draw::pt_in_rectf(x, y, cand_rects_[i])) {
                    if (cb_.on_click_candidate) cb_.on_click_candidate((int)i);
                    return 0;
                }
            }
            if (ui_draw::pt_in_rectf(x, y, prev_rect_) && cb_.on_prev_page) cb_.on_prev_page();
            else if (ui_draw::pt_in_rectf(x, y, next_rect_) && cb_.on_next_page) cb_.on_next_page();
            return 0;
        }
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace cime
