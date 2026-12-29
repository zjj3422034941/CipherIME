#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <functional>
#include <vector>
#include "common/config.hpp"

namespace cime {

enum class StatusBtnId : int {
    None = -1,
    DragLogo = 0,
    ToggleCnEn = 1,
    TogglePunct = 2,
    ToggleCipher = 3,
    ToggleZeroTrace = 4,
    OpenSecureKbd = 5,
    DecryptClip = 6,
    OpenWorkbench = 7
};

class StatusBarWindow {
public:
    bool create(HINSTANCE hinst, const AppConfig& cfg, std::function<void(StatusBtnId)> on_click);
    void destroy();
    void refresh(const AppConfig& cfg, bool auto_sensitive_now, bool secure_kbd_open);
    void show(bool visible);
    HWND hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_msg(UINT msg, WPARAM wp, LPARAM lp);
    void paint(HDC hdc);
    void layout_buttons();

    struct Btn {
        StatusBtnId id;
        Gdiplus::RectF rect;
    };

    HWND hwnd_ = nullptr;
    std::function<void(StatusBtnId)> on_click_;
    AppConfig cfg_{};
    bool auto_sensitive_ = false;
    bool secure_kbd_open_ = false;
    StatusBtnId hover_id_ = StatusBtnId::None;
    std::vector<Btn> btns_;

    // Manual drag without activating window
    bool dragging_ = false;
    POINT drag_start_cursor_{};
    POINT drag_start_win_{};
};

} // namespace cime
