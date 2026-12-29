#include "platform_win/keyboard_hook.hpp"
#include "platform_win/win32_platform.hpp"

namespace cime {

GlobalKeyboardHook* GlobalKeyboardHook::s_instance_ = nullptr;

bool GlobalKeyboardHook::install(HINSTANCE hinst, HookCallbacks callbacks) {
    if (hook_) return true;
    cb_ = std::move(callbacks);
    s_instance_ = this;
    hook_ = SetWindowsHookExW(WH_KEYBOARD_LL, low_level_proc, hinst, 0);
    if (!hook_) {
        s_instance_ = nullptr;
        return false;
    }
    return true;
}

void GlobalKeyboardHook::uninstall() {
    if (hook_) {
        UnhookWindowsHookEx(hook_);
        hook_ = nullptr;
    }
    if (s_instance_ == this) s_instance_ = nullptr;
    shift_pressed_ = false;
    other_key_with_shift_ = false;
}

LRESULT CALLBACK GlobalKeyboardHook::low_level_proc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && s_instance_) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (kb) {
            LRESULT r = s_instance_->handle_event(wParam, kb);
            if (r != 0) return r;
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

LRESULT GlobalKeyboardHook::handle_event(WPARAM wParam, const KBDLLHOOKSTRUCT* kb) {
    // Pass through our own SendInput Unicode injections & synthetic keys immediately!
    if ((kb->flags & LLKHF_INJECTED) || kb->dwExtraInfo == kCipherImeInjectMagic) {
        return 0;
    }

    const UINT vk = kb->vkCode;
    const bool is_down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
    const bool is_up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);

    const bool ctrl  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt   = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool lwin  = (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0;
    const bool rwin  = (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;

    // 1. Track solo Shift tap for Sogou-style CN/EN toggle
    if (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT) {
        if (is_down) {
            if (!shift_pressed_) {
                shift_pressed_ = true;
                other_key_with_shift_ = ctrl || alt || lwin || rwin;
            }
        } else if (is_up) {
            bool solo = shift_pressed_ && !other_key_with_shift_ && !ctrl && !alt && !lwin && !rwin;
            shift_pressed_ = false;
            other_key_with_shift_ = false;
            if (solo && cb_.on_hotkey && cb_.is_ime_active && cb_.is_ime_active()) {
                cb_.on_hotkey(HotkeyEvent::ToggleChineseEnglish);
            }
        }
        return 0;
    }

    if (is_down && shift_pressed_) {
        other_key_with_shift_ = true;
    }

    if (!is_down) return 0;

    // 2. Global App Hotkeys (even when in EN mode or paused!)
    if (ctrl && alt && (vk == 'P' || vk == VK_F12)) {
        if (cb_.on_hotkey) cb_.on_hotkey(HotkeyEvent::EmergencyToggleHook);
        return 1;
    }
    if (ctrl && shift && !alt && vk == 'K') {
        if (cb_.on_hotkey) cb_.on_hotkey(HotkeyEvent::ToggleSecureKeyboard);
        return 1;
    }
    if (ctrl && alt && !shift && vk == 'E') {
        if (cb_.on_hotkey) cb_.on_hotkey(HotkeyEvent::ToggleCipherOutput);
        return 1;
    }
    if (ctrl && !alt && !shift && !lwin && !rwin && vk == VK_SPACE) {
        if (cb_.on_hotkey && cb_.is_ime_active && cb_.is_ime_active()) {
            cb_.on_hotkey(HotkeyEvent::ToggleChineseEnglish);
            return 1;
        }
    }
    if (ctrl && alt && !shift && vk == 'D') {
        if (cb_.on_hotkey) cb_.on_hotkey(HotkeyEvent::DecryptClipboard);
        return 1;
    }

    // 3. Never interfere with system modifier shortcuts (Ctrl+C/V/A, Alt+Tab, Win+*, etc.)
    if (ctrl || alt || lwin || rwin) return 0;

    // 4. Delegate to IME Engine if active
    if (cb_.is_ime_active && !cb_.is_ime_active()) return 0;

    bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
    if (cb_.on_key_down && cb_.on_key_down(vk, shift, caps)) {
        return 1;
    }
    return 0;
}

} // namespace cime
