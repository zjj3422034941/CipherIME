#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <string>
#include "common/config.hpp"

namespace cime {

class DecryptPopupWindow {
public:
    bool create(HINSTANCE hinst);
    void destroy();

    // Display decrypted plaintext (or error message) in anti-capture auto-burn popup
    void show_result(const std::string& title,
                     const std::string& plaintext,
                     bool success,
                     ThemeId theme,
                     int burn_seconds,
                     bool anti_capture);
    void hide_and_wipe();

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_msg(UINT msg, WPARAM wp, LPARAM lp);
    void paint(HDC hdc);

    HWND hwnd_ = nullptr;
    ThemeId theme_ = ThemeId::MidnightDark;
    std::string title_;
    std::string plaintext_;
    bool success_ = false;
    int total_ticks_ = 100;
    int remain_ticks_ = 100;
    int hover_btn_ = 0; // 1 = copy, 2 = burn now

    Gdiplus::RectF copy_rect_{};
    Gdiplus::RectF close_rect_{};
};

} // namespace cime
