#include "ui/secure_keyboard.hpp"
#include "ui/themes.hpp"
#include "ui/vector_icons.hpp"
#include "security/crypto_vault.hpp"
#include "security/dpapi_storage.hpp"
#include "platform_win/win32_platform.hpp"
#include "common/utf_utils.hpp"

namespace cime {

namespace {
const wchar_t* kSecKbdClass = L"CipherIME_SecureKeyboard";
constexpr int kKbdW = 648;
constexpr int kKbdH_Direct = 286;
constexpr int kKbdH_Buffer = 336;
constexpr float kHeaderDragH = 46.0f;

std::string shift_digit_symbol(char d) {
    switch (d) {
        case '1': return "!"; case '2': return "@"; case '3': return "#";
        case '4': return "$"; case '5': return "%"; case '6': return "^";
        case '7': return "&"; case '8': return "*"; case '9': return "(";
        case '0': return ")"; default: return std::string(1, d);
    }
}
} // namespace

bool SecureKeyboardWindow::create(HINSTANCE hinst, AppConfig& cfg, Callbacks cb) {
    cfg_ = &cfg;
    cb_ = std::move(cb);

    digits_ = {'0','1','2','3','4','5','6','7','8','9'};
    letters_ = {'a','b','c','d','e','f','g','h','i','j','k','l','m',
                'n','o','p','q','r','s','t','u','v','w','x','y','z'};
    reshuffle();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kSecKbdClass;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = (wa.left + wa.right - kKbdW) / 2;
    int y = wa.bottom - kKbdH_Direct - 72;

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kSecKbdClass, L"加密安全键盘", WS_POPUP,
        x, y, kKbdW, kKbdH_Direct, nullptr, nullptr, hinst, this);
    if (!hwnd_) return false;

    refresh_theme();
    SecurityGuard::apply_anti_capture(hwnd_, cfg_->secure_kbd_anti_capture);
    rebuild_layout();
    return true;
}

void SecureKeyboardWindow::destroy() {
    secure_wipe(secure_buf_);
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void SecureKeyboardWindow::reshuffle() {
    CryptoVault::csprng_shuffle(digits_);
    CryptoVault::csprng_shuffle(letters_);
    rebuild_layout();
    if (hwnd_ && visible_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void SecureKeyboardWindow::refresh_theme() {
    if (!hwnd_ || !cfg_) return;
    auto th = get_theme_palette(cfg_->theme);
    Win32Platform::apply_modern_chrome(hwnd_, th.is_dark, true, th.border_ref);
    SecurityGuard::apply_anti_capture(hwnd_, cfg_->secure_kbd_anti_capture);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SecureKeyboardWindow::toggle_show() {
    show(!visible_);
}

void SecureKeyboardWindow::show(bool visible) {
    if (!hwnd_) return;
    if (visible) {
        reshuffle();
        SecurityGuard::apply_anti_capture(hwnd_, cfg_->secure_kbd_anti_capture);
        int h = cipher_buffer_mode_ ? kKbdH_Buffer : kKbdH_Direct;
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, kKbdW, h,
                     SWP_NOMOVE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        visible_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else {
        secure_wipe(secure_buf_);
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
    }
    if (cb_.on_state_changed) cb_.on_state_changed();
}

void SecureKeyboardWindow::rebuild_layout() {
    keys_.clear();
    // Clean, simple header controls (right aligned)
    keys_.push_back({Gdiplus::RectF(366.0f, 9.0f, 72.0f, 28.0f), "洗牌", "洗牌", KeyAction::ReshuffleNow, true, false});
    keys_.push_back({Gdiplus::RectF(446.0f, 9.0f, 76.0f, 28.0f),
                     cfg_ && cfg_->secure_kbd_stealth_click ? "防窥:开" : "防窥:关",
                     cfg_ && cfg_->secure_kbd_stealth_click ? "防窥:开" : "防窥:关",
                     KeyAction::ToggleStealth, true, cfg_ && cfg_->secure_kbd_stealth_click});
    keys_.push_back({Gdiplus::RectF(530.0f, 9.0f, 74.0f, 28.0f),
                     cipher_buffer_mode_ ? "密文上屏" : "直输密码",
                     cipher_buffer_mode_ ? "密文上屏" : "直输密码",
                     KeyAction::ToggleBufferMode, true, cipher_buffer_mode_});
    keys_.push_back({Gdiplus::RectF(610.0f, 9.0f, 28.0f, 28.0f), "", "", KeyAction::Close, true, false});

    float y = 56.0f;

    // Optional Masked Buffer Strip
    if (cipher_buffer_mode_) {
        keys_.push_back({Gdiplus::RectF(452.0f, y + 3.0f, 58.0f, 34.0f), "清空", "清空", KeyAction::ClearBuf, false, false});
        keys_.push_back({Gdiplus::RectF(518.0f, y + 3.0f, 116.0f, 34.0f), "加密上屏", "加密上屏", KeyAction::CommitCipherBuf, false, true});
        y += 50.0f;
    }

    const float gap = 6.0f;
    const float key_h = 48.0f;

    // Row 1: 10 shuffled digits + Backspace
    float x = 14.0f;
    for (int i = 0; i < 10; ++i) {
        std::string lo(1, digits_[i]);
        std::string hi = shift_digit_symbol(digits_[i]);
        keys_.push_back({Gdiplus::RectF(x, y, 50.0f, key_h), lo, hi, KeyAction::Char});
        x += 50.0f + gap;
    }
    keys_.push_back({Gdiplus::RectF(x, y, 60.0f, key_h), "", "", KeyAction::Backspace});
    y += key_h + gap;

    // Row 2: 10 shuffled letters + Shift
    x = 14.0f;
    for (int i = 0; i < 10; ++i) {
        std::string lo(1, letters_[i]);
        std::string hi(1, (char)(letters_[i] - 'a' + 'A'));
        keys_.push_back({Gdiplus::RectF(x, y, 50.0f, key_h), lo, hi, KeyAction::Char});
        x += 50.0f + gap;
    }
    keys_.push_back({Gdiplus::RectF(x, y, 60.0f, key_h), "", "", KeyAction::Shift, false, shift_on_});
    y += key_h + gap;

    // Row 3: 9 shuffled letters + Enter
    x = 22.0f;
    for (int i = 10; i < 19; ++i) {
        std::string lo(1, letters_[i]);
        std::string hi(1, (char)(letters_[i] - 'a' + 'A'));
        keys_.push_back({Gdiplus::RectF(x, y, 52.0f, key_h), lo, hi, KeyAction::Char});
        x += 52.0f + gap;
    }
    keys_.push_back({Gdiplus::RectF(x, y, 88.0f, key_h), "", "", KeyAction::Enter, false, false});
    y += key_h + gap;

    // Row 4: 7 shuffled letters + Space
    x = 22.0f;
    for (int i = 19; i < 26; ++i) {
        std::string lo(1, letters_[i]);
        std::string hi(1, (char)(letters_[i] - 'a' + 'A'));
        keys_.push_back({Gdiplus::RectF(x, y, 52.0f, key_h), lo, hi, KeyAction::Char});
        x += 52.0f + gap;
    }
    keys_.push_back({Gdiplus::RectF(x, y, 204.0f, key_h), "空格", "空格", KeyAction::Space});
}

void SecureKeyboardWindow::handle_key_click(const KeyBtn& k) {
    switch (k.action) {
        case KeyAction::Char: {
            std::string ch = shift_on_ ? k.shifted_label : k.label;
            if (cipher_buffer_mode_) secure_buf_ += ch;
            else if (cb_.on_inject_text) cb_.on_inject_text(ch);
            if (cfg_ && cfg_->secure_kbd_reshuffle_each_key) reshuffle();
            break;
        }
        case KeyAction::Space:
            if (cipher_buffer_mode_) secure_buf_.push_back(' ');
            else if (cb_.on_inject_text) cb_.on_inject_text(" ");
            break;
        case KeyAction::Backspace:
            if (cipher_buffer_mode_) {
                if (!secure_buf_.empty()) secure_buf_.pop_back();
            } else if (cb_.on_inject_vk) {
                cb_.on_inject_vk(VK_BACK);
            }
            break;
        case KeyAction::Enter:
            if (cipher_buffer_mode_) handle_key_click(KeyBtn{{}, "", "", KeyAction::CommitCipherBuf});
            else if (cb_.on_inject_vk) cb_.on_inject_vk(VK_RETURN);
            break;
        case KeyAction::Shift:
            shift_on_ = !shift_on_;
            rebuild_layout();
            break;
        case KeyAction::ClearBuf:
            secure_wipe(secure_buf_);
            break;
        case KeyAction::CommitCipherBuf:
            if (!secure_buf_.empty() && cfg_ && cb_.on_inject_text) {
                std::string cipher;
                if (CryptoVault::encrypt_text(secure_buf_, cfg_->session_passphrase, cfg_->cipher_format, cipher)) {
                    cb_.on_inject_text(cipher);
                }
                secure_wipe(secure_buf_);
            }
            break;
        case KeyAction::ToggleBufferMode: {
            cipher_buffer_mode_ = !cipher_buffer_mode_;
            secure_wipe(secure_buf_);
            rebuild_layout();
            int h = cipher_buffer_mode_ ? kKbdH_Buffer : kKbdH_Direct;
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, kKbdW, h, SWP_NOMOVE | SWP_NOACTIVATE);
            break;
        }
        case KeyAction::ReshuffleNow:
            reshuffle();
            break;
        case KeyAction::ToggleReshuffleEach:
            if (cfg_) cfg_->secure_kbd_reshuffle_each_key = !cfg_->secure_kbd_reshuffle_each_key;
            rebuild_layout();
            break;
        case KeyAction::ToggleStealth:
            if (cfg_) cfg_->secure_kbd_stealth_click = !cfg_->secure_kbd_stealth_click;
            rebuild_layout();
            break;
        case KeyAction::Close:
            show(false);
            return;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void SecureKeyboardWindow::paint(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);

    Gdiplus::Graphics g(mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

    auto th = get_theme_palette(cfg_ ? cfg_->theme : ThemeId::SogouLight);
    Gdiplus::SolidBrush bg(th.bg_window);
    g.FillRectangle(&bg, 0, 0, w, h);

    // Clean top bar
    Gdiplus::SolidBrush hdr(th.bg_card);
    g.FillRectangle(&hdr, 0, 0, w, (int)kHeaderDragH);
    Gdiplus::Pen sep(th.divider, 1.0f);
    g.DrawLine(&sep, 0.0f, kHeaderDragH, (float)w, kHeaderDragH);
    ui_draw::stroke_round_rect(g, Gdiplus::RectF(0.5f, 0.5f, (float)w - 1.0f, (float)h - 1.0f), 8.0f, th.border, 1.0f);

    // Title with crisp vector Shield icon + anti-capture badge
    ui_icon::draw(g, ui_icon::Kind::Shield, 26.0f, 23.0f, 18.0f, th.security_green, 1.7f);
    ui_draw::draw_text(g, "加密安全键盘", Gdiplus::RectF(40.0f, 9.0f, 110.0f, 28.0f), 14.5f, true, th.text_primary);
    ui_draw::draw_pill_badge(g, 146.0f, 13.0f, 20.0f,
                             cfg_ && cfg_->secure_kbd_anti_capture ? "防截屏保护中" : "无痕模式",
                             th.security_green_soft, th.security_green, 11.0f);

    // Masked secure buffer bar
    if (cipher_buffer_mode_) {
        Gdiplus::RectF br(14.0f, 58.0f, 430.0f, 36.0f);
        ui_draw::fill_round_rect(g, br, 8.0f, th.bg_card);
        ui_draw::stroke_round_rect(g, br, 8.0f, th.security_green, 1.0f);
        std::string masked;
        if (secure_buf_.empty()) {
            masked = "在此点击按键，内容全程隐藏，点击右侧「加密上屏」";
        } else {
            for (size_t i = 0; i < secure_buf_.size() && i < 28; ++i) masked += "* ";
            masked += " (" + std::to_string(secure_buf_.size()) + ")";
        }
        ui_draw::draw_text(g, masked, Gdiplus::RectF(br.X + 12.0f, br.Y, br.Width - 24.0f, br.Height),
                           12.5f, !secure_buf_.empty(), secure_buf_.empty() ? th.text_muted : th.security_green);
    }

    bool stealth = cfg_ && cfg_->secure_kbd_stealth_click;

    for (size_t i = 0; i < keys_.size(); ++i) {
        const auto& k = keys_[i];
        bool hov = ((int)i == hover_idx_) && (!stealth || k.is_header);
        bool prs = ((int)i == pressed_idx_) && (!stealth || k.is_header);

        Gdiplus::Color fill = th.bg_card;
        Gdiplus::Color fg = th.text_primary;
        Gdiplus::Color bd = th.border;

        if (k.accent) {
            fill = hov ? th.accent_hover : th.accent;
            fg = th.accent_text;
            bd = fill;
        } else if (k.action == KeyAction::Close) {
            fill = hov ? th.danger_red : th.bg_window;
            fg = hov ? th.accent_text : th.text_secondary;
            bd = fill;
        } else if (prs) {
            fill = th.accent;
            fg = th.accent_text;
            bd = fill;
        } else if (hov) {
            fill = th.bg_card_hover;
        }

        float rad = k.is_header ? 7.0f : 8.0f;
        ui_draw::fill_round_rect(g, k.rect, rad, fill);
        ui_draw::stroke_round_rect(g, k.rect, rad, bd, 1.0f);

        float cx = k.rect.X + k.rect.Width * 0.5f;
        float cy = k.rect.Y + k.rect.Height * 0.5f;

        if (k.action == KeyAction::Close) {
            ui_icon::draw(g, ui_icon::Kind::Close, cx, cy, 13.0f, fg, 1.7f);
        } else if (k.action == KeyAction::Backspace) {
            ui_icon::draw(g, ui_icon::Kind::Backspace, cx, cy, 19.0f, fg, 1.6f);
        } else if (k.action == KeyAction::Shift) {
            ui_icon::draw(g, ui_icon::Kind::ShiftArrow, cx, cy, 17.0f, fg, 1.6f);
        } else if (k.action == KeyAction::Enter) {
            ui_icon::draw(g, ui_icon::Kind::EnterArrow, cx, cy, 18.0f, fg, 1.6f);
        } else if (k.action == KeyAction::ReshuffleNow) {
            ui_icon::draw(g, ui_icon::Kind::Shuffle, k.rect.X + 18.0f, cy, 13.0f, fg, 1.5f);
            ui_draw::draw_text(g, "洗牌", Gdiplus::RectF(k.rect.X + 28.0f, k.rect.Y, 40.0f, k.rect.Height),
                               12.0f, false, fg, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
        } else {
            const std::string& txt = shift_on_ ? k.shifted_label : k.label;
            float fsz = k.is_header ? 12.0f : (k.action == KeyAction::Char ? 16.5f : 13.0f);
            ui_draw::draw_text(g, txt, k.rect, fsz, k.action == KeyAction::Char || k.accent, fg,
                               Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
        }
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK SecureKeyboardWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    SecureKeyboardWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<SecureKeyboardWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SecureKeyboardWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->handle_msg(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SecureKeyboardWindow::handle_msg(UINT msg, WPARAM wp, LPARAM lp) {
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
                             drag_win_.x + (cur.x - drag_cursor_.x),
                             drag_win_.y + (cur.y - drag_cursor_.y),
                             0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                return 0;
            }
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            int hi = -1;
            for (size_t i = 0; i < keys_.size(); ++i) {
                if (ui_draw::pt_in_rectf(x, y, keys_[i].rect)) { hi = (int)i; break; }
            }
            if (hi != hover_idx_) {
                hover_idx_ = hi;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE:
            hover_idx_ = -1;
            pressed_idx_ = -1;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            for (size_t i = 0; i < keys_.size(); ++i) {
                if (ui_draw::pt_in_rectf(x, y, keys_[i].rect)) {
                    pressed_idx_ = (int)i;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    handle_key_click(keys_[i]);
                    return 0;
                }
            }
            if (y <= kHeaderDragH) {
                dragging_ = true;
                GetCursorPos(&drag_cursor_);
                RECT wr{};
                GetWindowRect(hwnd_, &wr);
                drag_win_ = {wr.left, wr.top};
                SetCapture(hwnd_);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (dragging_) {
                dragging_ = false;
                ReleaseCapture();
            }
            if (pressed_idx_ != -1) {
                pressed_idx_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace cime
