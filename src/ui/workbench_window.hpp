#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <functional>
#include <string>
#include <vector>
#include "common/config.hpp"
#include "core/ime_engine.hpp"
#include "core/habit_engine.hpp"
#include "core/lexicon.hpp"
#include "net/lexicon_updater.hpp"

namespace cime {

class WorkbenchWindow {
public:
    struct Callbacks {
        std::function<void()> on_config_changed;
        std::function<void()> on_toggle_secure_kbd;
        std::function<void()> on_decrypt_clipboard;
        std::function<void()> on_save_vault;
        std::function<void()> on_packs_changed;
        std::function<void()> on_minimize_to_tray;
    };

    bool create(HINSTANCE hinst, AppConfig& cfg, Lexicon& lex, HabitEngine& habits,
                IMEEngine& ime, LexiconUpdater& updater, Callbacks cb);
    void destroy();
    void show_and_focus();
    void switch_tab(int tab_idx);
    void refresh_all();
    HWND hwnd() const { return hwnd_; }
    bool is_visible() const { return hwnd_ && IsWindowVisible(hwnd_); }

private:
    struct HitItem {
        std::string id;
        Gdiplus::RectF rect;
    };

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_msg(UINT msg, WPARAM wp, LPARAM lp);
    void create_child_edits(HINSTANCE hinst);
    void update_edit_theme();
    void paint(HDC hdc);

    void paint_chrome_and_sidebar(Gdiplus::Graphics& g, const struct ThemePalette& th, int w, int h);
    void paint_page_profile(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_security(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_input(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_appearance(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_hotkeys(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_packs(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_smart(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_sync(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);
    void paint_page_about(Gdiplus::Graphics& g, const struct ThemePalette& th, float x0, float cw);

    void handle_click(const std::string& id);
    std::string get_edit_utf8(HWND hEdit) const;
    void set_edit_utf8(HWND hEdit, const std::string& s);
    void show_toast(const std::string& msg);

    HWND hwnd_ = nullptr;
    AppConfig* cfg_ = nullptr;
    Lexicon* lex_ = nullptr;
    HabitEngine* habits_ = nullptr;
    IMEEngine* ime_ = nullptr;
    LexiconUpdater* updater_ = nullptr;
    Callbacks cb_{};

    // 0:个人主页 1:加密安全 2:输入 3:外观 4:快捷键 5:词库管理 6:智能联想 7:同步与备份 8:关于
    int active_tab_ = 0;
    int pack_subtab_ = 0; // 0:我的词库 1:在线词库 2:网络热词 3:更新记录
    std::string hover_id_;
    std::vector<HitItem> hits_;
    std::string toast_msg_;
    int toast_ticks_ = 0;

    HFONT edit_font_ = nullptr;
    HBRUSH edit_bg_brush_ = nullptr;
    HWND edit_sandbox_ = nullptr;
    HWND edit_passphrase_ = nullptr;
    HWND edit_phrase_abbr_ = nullptr;
    HWND edit_phrase_text_ = nullptr;
};

} // namespace cime
