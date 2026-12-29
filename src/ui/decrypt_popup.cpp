#include "ui/decrypt_popup.hpp"
#include "ui/themes.hpp"
#include "ui/vector_icons.hpp"
#include "security/dpapi_storage.hpp"
#include "platform_win/win32_platform.hpp"
#include "common/utf_utils.hpp"
#include <algorithm>
#include <cstdio>

namespace cime {

namespace {
const wchar_t* kDecClass = L"CipherIME_DecryptPopup";
constexpr int kPopW = 440;
constexpr int kPopH = 192;
constexpr UINT_PTR kBurnTimerId = 901;
}

bool DecryptPopupWindow::create(HINSTANCE hinst) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kDecClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kDecClass, L"密文解密", WS_POPUP,
        0, 0, kPopW, kPopH, nullptr, nullptr, hinst, this);
    if (!hwnd_) return false;
    copy_rect_ = Gdiplus::RectF(kPopW - 186.0f, kPopH - 46.0f, 82.0f, 32.0f);
    close_rect_ = Gdiplus::RectF(kPopW - 96.0f, kPopH - 46.0f, 80.0f, 32.0f);
    return true;
}

void DecryptPopupWindow::destroy() {
    hide_and_wipe();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void DecryptPopupWindow::show_result(const std::string& title,
                                     const std::string& plaintext,
                                     bool success,
                                     ThemeId theme,
                                     int burn_seconds,
                                     bool anti_capture) {
    if (!hwnd_) return;
    secure_wipe(plaintext_);
    title_ = title;
    plaintext_ = plaintext;
    success_ = success;
    theme_ = theme;
    total_ticks_ = std::max(30, burn_seconds * 10);
    remain_ticks_ = total_ticks_;

    auto th = get_theme_palette(theme_);
    Win32Platform::apply_modern_chrome(hwnd_, th.is_dark, true, th.border_ref);
    SecurityGuard::apply_anti_capture(hwnd_, anti_capture);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.right - kPopW - 24;
    int y = wa.bottom - kPopH - 76;

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, kPopW, kPopH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(hwnd_, kBurnTimerId, 100, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void DecryptPopupWindow::hide_and_wipe() {
    if (hwnd_) {
        KillTimer(hwnd_, kBurnTimerId);
        ShowWindow(hwnd_, SW_HIDE);
    }
    secure_wipe(plaintext_);
}

void DecryptPopupWindow::paint(HDC hdc) {
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, kPopW, kPopH);
    HGDIOBJ old = SelectObject(mem, bmp);

    Gdiplus::Graphics g(mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    auto th = get_theme_palette(theme_);
    Gdiplus::SolidBrush bg(th.bg_card);
    g.FillRectangle(&bg, 0, 0, kPopW, kPopH);
    ui_draw::stroke_round_rect(g, Gdiplus::RectF(0.5f, 0.5f, kPopW - 1.0f, kPopH - 1.0f), 8.0f,
                               success_ ? th.security_green : th.danger_red, 1.2f);

    ui_icon::draw(g, success_ ? ui_icon::Kind::Unlock : ui_icon::Kind::Shield,
                  26.0f, 24.0f, 16.0f, success_ ? th.security_green : th.danger_red, 1.6f);
    ui_draw::draw_text(g, title_, Gdiplus::RectF(40.0f, 12.0f, 260.0f, 24.0f), 14.0f, true,
                       success_ ? th.security_green : th.danger_red);

    char timer_buf[48];
    std::snprintf(timer_buf, sizeof(timer_buf), "%.0fs 后销毁", (remain_ticks_ + 9) / 10.0);
    ui_draw::draw_text(g, timer_buf, Gdiplus::RectF(kPopW - 120.0f, 12.0f, 104.0f, 24.0f), 11.5f, false,
                       th.text_muted, Gdiplus::StringAlignmentFar);

    Gdiplus::RectF box(16.0f, 46.0f, kPopW - 32.0f, 88.0f);
    ui_draw::fill_round_rect(g, box, 8.0f, th.bg_input);
    ui_draw::stroke_round_rect(g, box, 8.0f, th.border, 1.0f);

    std::wstring wp = utf8_to_wide(plaintext_);
    Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
    Gdiplus::Font font(&fam, 14.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush tbr(th.text_primary);
    Gdiplus::StringFormat fmt;
    fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
    g.DrawString(wp.c_str(), (INT)wp.size(), &font,
                 Gdiplus::RectF(box.X + 12.0f, box.Y + 10.0f, box.Width - 24.0f, box.Height - 20.0f), &fmt, &tbr);

    float ratio = (total_ticks_ > 0) ? ((float)remain_ticks_ / (float)total_ticks_) : 0.0f;
    ui_draw::fill_round_rect(g, Gdiplus::RectF(16.0f, kPopH - 33.0f, 220.0f, 5.0f), 2.5f, th.bg_window);
    if (ratio > 0.01f) {
        ui_draw::fill_round_rect(g, Gdiplus::RectF(16.0f, kPopH - 33.0f, 220.0f * ratio, 5.0f), 2.5f,
                                 success_ ? th.security_green : th.danger_red);
    }

    if (success_) {
        ui_draw::draw_button(g, copy_rect_, "复制明文", false, hover_btn_ == 1, th, 12.0f);
    }
    ui_draw::draw_button(g, close_rect_, "立即关闭", true, hover_btn_ == 2, th, 12.0f);

    BitBlt(hdc, 0, 0, kPopW, kPopH, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK DecryptPopupWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DecryptPopupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<DecryptPopupWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<DecryptPopupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->handle_msg(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT DecryptPopupWindow::handle_msg(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (wp == kBurnTimerId) {
                --remain_ticks_;
                if (remain_ticks_ <= 0) hide_and_wipe();
                else InvalidateRect(hwnd_, nullptr, FALSE);
            }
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
            int hb = 0;
            if (success_ && ui_draw::pt_in_rectf(x, y, copy_rect_)) hb = 1;
            else if (ui_draw::pt_in_rectf(x, y, close_rect_)) hb = 2;
            if (hb != hover_btn_) {
                hover_btn_ = hb;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            if (success_ && ui_draw::pt_in_rectf(x, y, copy_rect_)) {
                Win32Platform::write_clipboard_utf8(plaintext_);
                hide_and_wipe();
            } else if (ui_draw::pt_in_rectf(x, y, close_rect_)) {
                hide_and_wipe();
            }
            return 0;
        }
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace cime
