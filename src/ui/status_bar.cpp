#include "ui/status_bar.hpp"
#include "ui/themes.hpp"
#include "ui/vector_icons.hpp"
#include "platform_win/win32_platform.hpp"

namespace cime {

namespace {
const wchar_t* kStatusClass = L"CipherIME_StatusCapsule";
// Ultra-minimal WeType/Sogou floating capsule: only 5 crisp icon controls!
constexpr int kBarW = 216;
constexpr int kBarH = 42;
}

bool StatusBarWindow::create(HINSTANCE hinst, const AppConfig& cfg, std::function<void(StatusBtnId)> on_click) {
    cfg_ = cfg;
    on_click_ = std::move(on_click);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kStatusClass;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.right - kBarW - 24;
    int y = wa.bottom - kBarH - 20;

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kStatusClass, L"", WS_POPUP | WS_VISIBLE,
        x, y, kBarW, kBarH, nullptr, nullptr, hinst, this);
    if (!hwnd_) return false;

    layout_buttons();
    auto pal = get_theme_palette(cfg_.theme);
    Win32Platform::apply_modern_chrome(hwnd_, pal.is_dark, true, pal.border_ref);
    return true;
}

void StatusBarWindow::destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void StatusBarWindow::show(bool visible) {
    if (hwnd_) ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void StatusBarWindow::layout_buttons() {
    btns_.clear();
    float x = 6.0f;
    auto add = [&](StatusBtnId id, float w) {
        btns_.push_back({id, Gdiplus::RectF(x, 5.0f, w, 32.0f)});
        x += w + 5.0f;
    };
    add(StatusBtnId::DragLogo, 34.0f);
    add(StatusBtnId::ToggleCnEn, 36.0f);
    add(StatusBtnId::ToggleCipher, 40.0f);
    add(StatusBtnId::OpenSecureKbd, 40.0f);
    add(StatusBtnId::OpenWorkbench, 38.0f);
}

void StatusBarWindow::refresh(const AppConfig& cfg, bool auto_sensitive_now, bool secure_kbd_open) {
    cfg_ = cfg;
    auto_sensitive_ = auto_sensitive_now;
    secure_kbd_open_ = secure_kbd_open;
    if (hwnd_) {
        auto pal = get_theme_palette(cfg_.theme);
        Win32Platform::apply_modern_chrome(hwnd_, pal.is_dark, true, pal.border_ref);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void StatusBarWindow::paint(HDC hdc) {
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, kBarW, kBarH);
    HGDIOBJ old = SelectObject(mem, bmp);

    Gdiplus::Graphics g(mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    auto th = get_theme_palette(cfg_.theme);
    Gdiplus::SolidBrush bg(th.bg_card);
    g.FillRectangle(&bg, 0, 0, kBarW, kBarH);
    ui_draw::stroke_round_rect(g, Gdiplus::RectF(0.5f, 0.5f, kBarW - 1.0f, kBarH - 1.0f), 8.0f, th.border, 1.0f);

    for (const auto& b : btns_) {
        bool hov = (hover_id_ == b.id);
        float cx = b.rect.X + b.rect.Width * 0.5f;
        float cy = b.rect.Y + b.rect.Height * 0.5f;

        switch (b.id) {
            case StatusBtnId::DragLogo: {
                Gdiplus::Color col = cfg_.global_hook_enabled ? th.accent : th.text_muted;
                ui_draw::fill_round_rect(g, b.rect, 7.0f, col);
                ui_draw::draw_text(g, "密", b.rect, 14.5f, true, th.accent_text,
                                   Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
                break;
            }
            case StatusBtnId::ToggleCnEn: {
                if (hov) ui_draw::fill_round_rect(g, b.rect, 7.0f, th.bg_card_hover);
                Gdiplus::Color col = cfg_.chinese_mode ? th.text_primary : th.text_muted;
                ui_draw::draw_text(g, cfg_.chinese_mode ? "中" : "英", b.rect, 14.5f, true, col,
                                   Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
                break;
            }
            case StatusBtnId::ToggleCipher: {
                bool on = cfg_.cipher_output_mode;
                if (on) ui_draw::fill_round_rect(g, b.rect, 7.0f, th.security_green_soft);
                else if (hov) ui_draw::fill_round_rect(g, b.rect, 7.0f, th.bg_card_hover);
                ui_icon::draw(g, on ? ui_icon::Kind::Lock : ui_icon::Kind::Unlock,
                              cx, cy, 16.0f, on ? th.security_green : th.text_secondary, 1.65f);
                break;
            }
            case StatusBtnId::OpenSecureKbd: {
                bool on = secure_kbd_open_;
                if (on) ui_draw::fill_round_rect(g, b.rect, 7.0f, th.accent_soft);
                else if (hov) ui_draw::fill_round_rect(g, b.rect, 7.0f, th.bg_card_hover);
                ui_icon::draw(g, ui_icon::Kind::Keyboard,
                              cx, cy, 17.0f, on ? th.accent : th.text_secondary, 1.65f);
                break;
            }
            case StatusBtnId::OpenWorkbench: {
                if (hov) ui_draw::fill_round_rect(g, b.rect, 7.0f, th.bg_card_hover);
                ui_icon::draw(g, ui_icon::Kind::Sliders, cx, cy, 15.5f, th.text_secondary, 1.65f);
                break;
            }
            default: break;
        }
    }

    BitBlt(hdc, 0, 0, kBarW, kBarH, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK StatusBarWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    StatusBarWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<StatusBarWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<StatusBarWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->handle_msg(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT StatusBarWindow::handle_msg(UINT msg, WPARAM wp, LPARAM lp) {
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
            if (dragging_) {
                POINT cur{};
                GetCursorPos(&cur);
                SetWindowPos(hwnd_, HWND_TOPMOST,
                             drag_start_win_.x + (cur.x - drag_start_cursor_.x),
                             drag_start_win_.y + (cur.y - drag_start_cursor_.y),
                             0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                return 0;
            }
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            StatusBtnId h = StatusBtnId::None;
            for (const auto& b : btns_) {
                if (ui_draw::pt_in_rectf(x, y, b.rect)) { h = b.id; break; }
            }
            if (h != hover_id_) {
                hover_id_ = h;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (hover_id_ != StatusBtnId::None) {
                hover_id_ = StatusBtnId::None;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            for (const auto& b : btns_) {
                if (ui_draw::pt_in_rectf(x, y, b.rect)) {
                    if (b.id == StatusBtnId::DragLogo) {
                        dragging_ = true;
                        GetCursorPos(&drag_start_cursor_);
                        RECT wr{};
                        GetWindowRect(hwnd_, &wr);
                        drag_start_win_ = {wr.left, wr.top};
                        SetCapture(hwnd_);
                    } else if (on_click_) {
                        on_click_(b.id);
                    }
                    return 0;
                }
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (dragging_) {
                dragging_ = false;
                ReleaseCapture();
            }
            return 0;
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace cime
