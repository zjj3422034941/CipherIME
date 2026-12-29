#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <functional>
#include <string>
#include <vector>
#include "common/config.hpp"

namespace cime {

class SecureKeyboardWindow {
public:
    struct Callbacks {
        std::function<void(const std::string& utf8_text)> on_inject_text;
        std::function<void(WORD vk)> on_inject_vk;
        std::function<void()> on_state_changed;
    };

    bool create(HINSTANCE hinst, AppConfig& cfg, Callbacks cb);
    void destroy();
    void toggle_show();
    void show(bool visible);
    void reshuffle();
    void refresh_theme();
    bool is_visible() const { return visible_; }
    HWND hwnd() const { return hwnd_; }

private:
    enum class KeyAction {
        Char,
        Shift,
        Backspace,
        Space,
        Enter,
        ClearBuf,
        CommitCipherBuf,
        ToggleBufferMode,
        ReshuffleNow,
        ToggleReshuffleEach,
        ToggleStealth,
        Close
    };

    struct KeyBtn {
        Gdiplus::RectF rect;
        std::string label;
        std::string shifted_label;
        KeyAction action = KeyAction::Char;
        bool is_header = false;
        bool accent = false;
    };

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_msg(UINT msg, WPARAM wp, LPARAM lp);
    void rebuild_layout();
    void paint(HDC hdc);
    void handle_key_click(const KeyBtn& k);

    HWND hwnd_ = nullptr;
    AppConfig* cfg_ = nullptr;
    Callbacks cb_{};
    bool visible_ = false;
    bool shift_on_ = false;
    bool cipher_buffer_mode_ = false; // false = direct zero-trace inject, true = masked buffer -> AES-256-GCM commit
    std::string secure_buf_;          // wiped via SecureZeroMemory on commit/clear/hide

    std::vector<char> digits_;
    std::vector<char> letters_;
    std::vector<KeyBtn> keys_;
    int hover_idx_ = -1;
    int pressed_idx_ = -1;

    bool dragging_ = false;
    POINT drag_cursor_{};
    POINT drag_win_{};
};

} // namespace cime
