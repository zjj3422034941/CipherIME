#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <functional>
#include <vector>
#include "common/config.hpp"
#include "core/ime_engine.hpp"

namespace cime {

class CandidateWindow {
public:
    struct Callbacks {
        std::function<void(int idx_in_page)> on_click_candidate;
        std::function<void()> on_prev_page;
        std::function<void()> on_next_page;
    };

    bool create(HINSTANCE hinst, Callbacks cb);
    void destroy();
    void update_and_show(const IMEStateSnapshot& snap, ThemeId theme,
                         CandidateLayout layout, POINT anchor_screen);
    void hide();
    bool is_visible() const { return visible_; }
    HWND hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_msg(UINT msg, WPARAM wp, LPARAM lp);
    void paint(HDC hdc);
    void recompute_layout(int& out_w, int& out_h);

    HWND hwnd_ = nullptr;
    Callbacks cb_{};
    IMEStateSnapshot snap_{};
    ThemeId theme_ = ThemeId::SogouLight;
    CandidateLayout layout_ = CandidateLayout::Horizontal;
    bool visible_ = false;
    int last_horiz_w_ = 0; // Anti-jitter quantized width during a single composition
    int hover_cand_ = -1;
    int hover_nav_ = 0; // -1 prev, +1 next

    std::vector<Gdiplus::RectF> cand_rects_;
    Gdiplus::RectF prev_rect_{};
    Gdiplus::RectF next_rect_{};
};

} // namespace cime
