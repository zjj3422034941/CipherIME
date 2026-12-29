#pragma once
#include <windows.h>
#include <functional>
#include <string>

namespace cime {

enum class HotkeyEvent : int {
    ToggleChineseEnglish = 1,
    ToggleSecureKeyboard = 2,
    ToggleCipherOutput   = 3,
    DecryptClipboard     = 4,
    EmergencyToggleHook  = 5
};

struct HookCallbacks {
    // Returns true if key should be swallowed (handled by IME)
    std::function<bool(UINT vk, bool shift, bool caps)> on_key_down;
    std::function<void(HotkeyEvent ev)> on_hotkey;
    std::function<bool()> is_ime_active;
};

class GlobalKeyboardHook {
public:
    GlobalKeyboardHook() = default;
    ~GlobalKeyboardHook() { uninstall(); }

    bool install(HINSTANCE hinst, HookCallbacks callbacks);
    void uninstall();
    bool is_installed() const { return hook_ != nullptr; }

private:
    static LRESULT CALLBACK low_level_proc(int nCode, WPARAM wParam, LPARAM lParam);
    LRESULT handle_event(WPARAM wParam, const KBDLLHOOKSTRUCT* kb);

    HHOOK hook_ = nullptr;
    HookCallbacks cb_{};

    // Track solo Shift tap to toggle CN/EN just like Sogou
    bool shift_pressed_ = false;
    bool other_key_with_shift_ = false;

    static GlobalKeyboardHook* s_instance_;
};

} // namespace cime
