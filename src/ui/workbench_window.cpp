#include "ui/workbench_window.hpp"
#include "ui/themes.hpp"
#include "ui/vector_icons.hpp"
#include "security/crypto_vault.hpp"
#include "security/dpapi_storage.hpp"
#include "platform_win/win32_platform.hpp"
#include "common/utf_utils.hpp"
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cime {

namespace {
const wchar_t* kWbClass = L"CipherIME_ModernWorkbench";
constexpr int kWinW    = 980;
constexpr int kWinH    = 654;
constexpr int kTopBarH = 44;
constexpr int kSideW   = 168;
constexpr float kContentW = 684.0f;
constexpr float kContentX = (float)kSideW + ((float)(kWinW - kSideW) - kContentW) * 0.5f; // 232.0f
constexpr UINT_PTR kStatsTimerId = 1001;

const char* slot_label(int slot) {
    switch (slot % 4) {
        case 0: return "00:00~06:00";
        case 1: return "06:00~12:00";
        case 2: return "12:00~18:00";
        default: return "18:00~24:00";
    }
}
} // namespace

bool WorkbenchWindow::create(HINSTANCE hinst, AppConfig& cfg, Lexicon& lex,
                             HabitEngine& habits, IMEEngine& ime, LexiconUpdater& updater, Callbacks cb) {
    cfg_ = &cfg;
    lex_ = &lex;
    habits_ = &habits;
    ime_ = &ime;
    updater_ = &updater;
    cb_ = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWbClass;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = (wa.left + wa.right - kWinW) / 2;
    int y = (wa.top + wa.bottom - kWinH) / 2;

    // Frameless modern Sogou-style window with Win11 DWM rounded corners & shadow
    hwnd_ = CreateWindowExW(
        0, kWbClass, L"密语输入法",
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, kWinW, kWinH, nullptr, nullptr, hinst, this);
    if (!hwnd_) return false;

    create_child_edits(hinst);
    update_edit_theme();
    switch_tab(0);
    SetTimer(hwnd_, kStatsTimerId, 1200, nullptr);
    return true;
}

void WorkbenchWindow::create_child_edits(HINSTANCE hinst) {
    edit_font_ = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

    auto make_edit = [&](int x, int y, int w, int h, DWORD extra) -> HWND {
        HWND he = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | extra,
                                  x, y, w, h, hwnd_, nullptr, hinst, nullptr);
        SendMessageW(he, WM_SETFONT, (WPARAM)edit_font_, TRUE);
        return he;
    };

    int cx = (int)kContentX;
    // Tab 1 (加密安全): passphrase input
    edit_passphrase_ = make_edit(cx + 124, 185, 388, 22, ES_AUTOHSCROLL);
    set_edit_utf8(edit_passphrase_, cfg_->session_passphrase);

    // Tab 2 (输入): live typing practice box (exact center inside ed frame y=414..604)
    edit_sandbox_ = make_edit(cx + 22, 420, (int)kContentW - 44, 176,
                              ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN);
    set_edit_utf8(edit_sandbox_,
                  "直接在这里试试打字（也支持微信、浏览器、记事本等任意软件）：\r\n"
                  "• 日常联想：输入 woxiangqu（我想去 / 我想去玩 / 我想去吃）\r\n"
                  "• 职业切词：在左侧「职业模式」开启生物学后输入 jiyinbianji，开启计算机后输入 fanxiangchuanbo\r\n\r\n");

    // Tab 6 (智能联想): add custom phrase inputs (exact vertical center inside y=558..592)
    edit_phrase_abbr_ = make_edit(cx + 24, 564, 116, 22, ES_AUTOHSCROLL);
    set_edit_utf8(edit_phrase_abbr_, "hy");
    edit_phrase_text_ = make_edit(cx + 168, 564, 356, 22, ES_AUTOHSCROLL);
    set_edit_utf8(edit_phrase_text_, "欢迎使用密语输入法");
}

void WorkbenchWindow::update_edit_theme() {
    auto th = get_theme_palette(cfg_->theme);
    Win32Platform::apply_modern_chrome(hwnd_, th.is_dark, true, th.border_ref);
    if (edit_bg_brush_) DeleteObject(edit_bg_brush_);
    edit_bg_brush_ = CreateSolidBrush(th.edit_bg_ref);
    for (HWND h : {edit_sandbox_, edit_passphrase_, edit_phrase_abbr_, edit_phrase_text_}) {
        if (h) InvalidateRect(h, nullptr, TRUE);
    }
}

void WorkbenchWindow::switch_tab(int tab_idx) {
    active_tab_ = std::clamp(tab_idx, 0, 8);
    ShowWindow(edit_passphrase_, active_tab_ == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(edit_sandbox_, active_tab_ == 2 ? SW_SHOW : SW_HIDE);
    ShowWindow(edit_phrase_abbr_, active_tab_ == 6 ? SW_SHOW : SW_HIDE);
    ShowWindow(edit_phrase_text_, active_tab_ == 6 ? SW_SHOW : SW_HIDE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void WorkbenchWindow::destroy() {
    if (hwnd_) {
        KillTimer(hwnd_, kStatsTimerId);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (edit_font_) { DeleteObject(edit_font_); edit_font_ = nullptr; }
    if (edit_bg_brush_) { DeleteObject(edit_bg_brush_); edit_bg_brush_ = nullptr; }
}

void WorkbenchWindow::show_and_focus() {
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
    refresh_all();
}

void WorkbenchWindow::refresh_all() {
    if (!hwnd_) return;
    update_edit_theme();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void WorkbenchWindow::show_toast(const std::string& msg) {
    toast_msg_ = msg;
    toast_ticks_ = 3;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

std::string WorkbenchWindow::get_edit_utf8(HWND hEdit) const {
    if (!hEdit) return {};
    int len = GetWindowTextLengthW(hEdit);
    if (len <= 0) return {};
    std::wstring w((size_t)len, L'\0');
    GetWindowTextW(hEdit, w.data(), len + 1);
    return wide_to_utf8(w);
}

void WorkbenchWindow::set_edit_utf8(HWND hEdit, const std::string& s) {
    if (!hEdit) return;
    std::wstring w = utf8_to_wide(s);
    SetWindowTextW(hEdit, w.c_str());
}

void WorkbenchWindow::paint_chrome_and_sidebar(Gdiplus::Graphics& g, const ThemePalette& th, int w, int h) {
    // Outer soft gray shell (matches Sogou screenshot #F5F6F8)
    Gdiplus::SolidBrush shell_br(th.bg_sidebar);
    g.FillRectangle(&shell_br, 0, 0, w, h);

    // Top bar brand logo + title
    ui_draw::fill_round_rect(g, Gdiplus::RectF(14.0f, 11.0f, 22.0f, 22.0f), 6.0f, th.accent);
    ui_draw::draw_text(g, "密", Gdiplus::RectF(14.0f, 11.0f, 22.0f, 22.0f), 12.5f, true, th.accent_text,
                       Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
    ui_draw::draw_text(g, "密语输入法", Gdiplus::RectF(42.0f, 10.0f, 110.0f, 24.0f), 13.5f, true, th.text_primary);

    // Top-right minimalist window buttons (Theme Toggle, Minimize, Close-to-Tray)
    Gdiplus::RectF r_th((float)w - 114.0f, 8.0f, 30.0f, 28.0f);
    Gdiplus::RectF r_min((float)w - 78.0f, 8.0f, 30.0f, 28.0f);
    Gdiplus::RectF r_cls((float)w - 42.0f, 8.0f, 30.0f, 28.0f);
    hits_.push_back({"win_theme", r_th});
    hits_.push_back({"win_min", r_min});
    hits_.push_back({"win_close", r_cls});

    if (hover_id_ == "win_theme") ui_draw::fill_round_rect(g, r_th, 6.0f, th.bg_card_hover);
    ui_icon::draw(g, th.is_dark ? ui_icon::Kind::Sun : ui_icon::Kind::Moon,
                  r_th.X + 15.0f, r_th.Y + 14.0f, 14.0f, th.text_secondary, 1.5f);

    if (hover_id_ == "win_min") ui_draw::fill_round_rect(g, r_min, 6.0f, th.bg_card_hover);
    ui_icon::draw(g, ui_icon::Kind::Minimize, r_min.X + 15.0f, r_min.Y + 14.0f, 14.0f, th.text_secondary, 1.6f);

    if (hover_id_ == "win_close") ui_draw::fill_round_rect(g, r_cls, 6.0f, th.danger_red);
    ui_icon::draw(g, ui_icon::Kind::Close, r_cls.X + 15.0f, r_cls.Y + 14.0f, 13.0f,
                  hover_id_ == "win_close" ? th.accent_text : th.text_secondary, 1.6f);

    // Pure white (or dark surface) rounded main content sheet on right!
    Gdiplus::Color sheet_col = th.is_dark ? Gdiplus::Color(255, 28, 30, 36) : Gdiplus::Color(255, 255, 255, 255);
    Gdiplus::RectF sheet((float)kSideW, (float)kTopBarH, (float)(w - kSideW) + 12.0f, (float)(h - kTopBarH) + 12.0f);
    ui_draw::fill_round_rect(g, sheet, 14.0f, sheet_col);

    // Left Navigation Rail: Top 2 featured white pill cards (just like Sogou!)
    struct Nav { int idx; const char* lbl; ui_icon::Kind ic; bool featured; };
    Nav navs[9] = {
        {0, "个人主页",   ui_icon::Kind::User,     true},
        {1, "加密安全",   ui_icon::Kind::Shield,   true},
        {2, "输入",       ui_icon::Kind::Keyboard, false},
        {3, "外观",       ui_icon::Kind::Palette,  false},
        {4, "快捷键",     ui_icon::Kind::Command,  false},
        {5, "词库管理",   ui_icon::Kind::Database, false},
        {6, "智能联想",   ui_icon::Kind::Sparkles, false},
        {7, "同步与备份", ui_icon::Kind::Sync,     false},
        {8, "关于",       ui_icon::Kind::Info,     false}
    };

    float y = (float)kTopBarH + 6.0f;
    for (int i = 0; i < 9; ++i) {
        if (i == 2) {
            // Subtle divider between top featured pills and categorized settings
            Gdiplus::Pen sep(th.divider, 1.0f);
            g.DrawLine(&sep, 18.0f, y + 4.0f, (float)kSideW - 18.0f, y + 4.0f);
            y += 14.0f;
        }
        Gdiplus::RectF nr(12.0f, y, (float)kSideW - 24.0f, navs[i].featured ? 40.0f : 38.0f);
        std::string nid = "nav_" + std::to_string(navs[i].idx);
        hits_.push_back({nid, nr});

        bool active = (active_tab_ == navs[i].idx);
        bool hov = (hover_id_ == nid);

        if (navs[i].featured) {
            Gdiplus::Color pill_bg = th.is_dark
                                         ? (active ? th.bg_card_hover : th.bg_card)
                                         : Gdiplus::Color(255, 255, 255, 255);
            ui_draw::fill_round_rect(g, nr, 10.0f, pill_bg);
            if (active || hov) ui_draw::stroke_round_rect(g, nr, 10.0f, active ? th.accent_soft : th.border, 1.0f);
        } else if (active) {
            Gdiplus::Color act_bg = th.is_dark ? th.bg_card : Gdiplus::Color(255, 255, 255, 255);
            ui_draw::fill_round_rect(g, nr, 9.0f, act_bg);
        } else if (hov) {
            ui_draw::fill_round_rect(g, nr, 9.0f, th.bg_card_hover);
        }

        Gdiplus::Color fg = active ? th.accent : th.text_primary;
        Gdiplus::Color ic = active ? th.accent : th.text_secondary;
        ui_icon::draw(g, navs[i].ic, nr.X + 22.0f, nr.Y + nr.Height * 0.5f, 15.5f, ic, 1.6f);
        ui_draw::draw_text(g, navs[i].lbl, Gdiplus::RectF(nr.X + 40.0f, nr.Y, nr.Width - 44.0f, nr.Height),
                           13.0f, active, fg);
        y += navs[i].featured ? 48.0f : 44.0f;
    }

    // Crisp outer window border
    ui_draw::stroke_round_rect(g, Gdiplus::RectF(0.5f, 0.5f, (float)w - 1.0f, (float)h - 1.0f), 8.0f, th.border, 1.0f);
}

void WorkbenchWindow::paint_page_profile(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    auto st = habits_->get_stats();
    float y = (float)kTopBarH + 26.0f;

    // 1. Top Profile Banner Card (matches Sogou soft peach-to-ice gradient + 3-col bottom strip!)
    Gdiplus::RectF banner(x0, y, cw, 152.0f);
    Gdiplus::GraphicsPath bpath;
    ui_draw::add_round_rect(bpath, banner, 12.0f);
    g.SetClip(&bpath);

    Gdiplus::RectF top_half(x0, y, cw, 102.0f);
    Gdiplus::Color g_left  = th.is_dark ? Gdiplus::Color(255, 52, 38, 34) : Gdiplus::Color(255, 255, 242, 235);
    Gdiplus::Color g_right = th.is_dark ? Gdiplus::Color(255, 32, 42, 58) : Gdiplus::Color(255, 240, 247, 255);
    Gdiplus::LinearGradientBrush grad(Gdiplus::PointF(x0, y), Gdiplus::PointF(x0 + cw, y), g_left, g_right);
    g.FillRectangle(&grad, top_half);

    Gdiplus::SolidBrush bot_br(th.is_dark ? th.bg_card : Gdiplus::Color(255, 252, 253, 255));
    g.FillRectangle(&bot_br, x0, y + 102.0f, cw, 50.0f);
    g.ResetClip();
    ui_draw::stroke_round_rect(g, banner, 12.0f, th.border, 1.0f);

    // Avatar circle
    Gdiplus::SolidBrush av_bg(Gdiplus::Color(255, 255, 165, 120));
    g.FillEllipse(&av_bg, x0 + 26.0f, y + 23.0f, 54.0f, 54.0f);
    Gdiplus::SolidBrush av_in(th.accent);
    g.FillEllipse(&av_in, x0 + 32.0f, y + 29.0f, 42.0f, 42.0f);
    ui_icon::draw(g, ui_icon::Kind::Shield, x0 + 53.0f, y + 50.0f, 22.0f, th.accent_text, 1.8f);

    ui_draw::draw_text(g, "本地加密账户", Gdiplus::RectF(x0 + 96.0f, y + 27.0f, 220.0f, 24.0f), 16.0f, true, th.text_primary);
    ui_draw::draw_text(g, "Windows DPAPI 静态加密 · 习惯数据仅存于本机",
                       Gdiplus::RectF(x0 + 96.0f, y + 54.0f, 340.0f, 20.0f), 12.0f, false, th.text_secondary);

    // Prominent warm orange pill CTA button (just like "登录" in Sogou!)
    Gdiplus::RectF cta(x0 + cw - 144.0f, y + 32.0f, 118.0f, 38.0f);
    hits_.push_back({"btn_open_kbd", cta});
    ui_draw::fill_round_rect(g, cta, 19.0f, hover_id_ == "btn_open_kbd" ? th.accent_hover : th.accent);
    ui_draw::draw_text(g, "加密软键盘", cta, 13.5f, true, th.accent_text,
                       Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);

    // Bottom 3-column summary strip inside banner
    Gdiplus::Pen vsep(th.divider, 1.0f);
    float col3 = cw / 3.0f;
    struct StripItem { const char* nav_id; ui_icon::Kind ic; Gdiplus::Color col; std::string txt; };
    StripItem strips[3] = {
        {"nav_3", ui_icon::Kind::Palette,  Gdiplus::Color(255, 139, 92, 246), "我的皮肤  3"},
        {"nav_5", ui_icon::Kind::Database, Gdiplus::Color(255, 245, 158, 11), "职业词库  " + std::to_string(lex_->enabled_pack_count())},
        {"nav_6", ui_icon::Kind::Sparkles, Gdiplus::Color(255, 239, 68, 68),  "习得词条  " + std::to_string(st.learned_words)}
    };
    for (int i = 0; i < 3; ++i) {
        Gdiplus::RectF sr(x0 + i * col3, y + 102.0f, col3, 50.0f);
        hits_.push_back({strips[i].nav_id, sr});
        if (i > 0) g.DrawLine(&vsep, sr.X, sr.Y + 14.0f, sr.X, sr.Y + 36.0f);
        float tx = sr.X + col3 * 0.5f - 48.0f;
        ui_icon::draw(g, strips[i].ic, tx + 10.0f, sr.Y + 25.0f, 16.0f, strips[i].col, 1.65f);
        ui_draw::draw_text(g, strips[i].txt, Gdiplus::RectF(tx + 24.0f, sr.Y, 100.0f, 50.0f),
                           13.0f, hover_id_ == strips[i].nav_id, th.text_primary);
    }

    // 2. 2x2 Clean Stat Cards Grid (exact match to Sogou screenshot!)
    y += 168.0f;
    float gap = 16.0f;
    float card_w = (cw - gap) * 0.5f;
    float card_h = 104.0f;

    char tot_num[32], today_num[32], spd_num[32], mem_sub[64];
    std::string tot_unit = "字";
    if (st.total_chars >= 10000) {
        std::snprintf(tot_num, sizeof(tot_num), "%.1f", (double)st.total_chars / 10000.0);
        tot_unit = "万字";
    } else {
        std::snprintf(tot_num, sizeof(tot_num), "%llu", (unsigned long long)st.total_chars);
    }
    std::snprintf(today_num, sizeof(today_num), "%llu", (unsigned long long)st.today_chars);
    std::snprintf(spd_num, sizeof(spd_num), "%u", st.typing_cpm);
    std::snprintf(mem_sub, sizeof(mem_sub), "轻量引擎 · 当前内存 %.0f MB", Win32Platform::current_memory_mb());

    struct StatCard {
        const char* title;
        std::string big;
        std::string unit;
        std::string sub;
        ui_icon::Kind ic;
    };
    StatCard scs[4] = {
        {"累计输入", tot_num, tot_unit, "已自动沉淀 " + std::to_string(st.learned_words) + " 个习惯词条", ui_icon::Kind::Calendar},
        {"今日输入", today_num, "字", "越用越贴合你的表达与职业习惯", ui_icon::Kind::BarChart},
        {"输入速度", spd_num, "字/分", "纯原生 C++20 引擎 · 检索 0.04ms", ui_icon::Kind::Bolt},
        {"输入时段", slot_label(st.peak_time_slot), "", mem_sub, ui_icon::Kind::Clock}
    };

    for (int i = 0; i < 4; ++i) {
        int col = i % 2, row = i / 2;
        Gdiplus::RectF cr(x0 + col * (card_w + gap), y + row * (card_h + 14.0f), card_w, card_h);
        ui_draw::fill_round_rect(g, cr, 12.0f, th.bg_card);

        ui_draw::draw_text(g, scs[i].title, Gdiplus::RectF(cr.X + 20.0f, cr.Y + 14.0f, 160.0f, 20.0f),
                           12.5f, false, th.text_secondary);
        ui_icon::draw(g, scs[i].ic, cr.X + cr.Width - 26.0f, cr.Y + 24.0f, 16.0f, th.text_secondary, 1.5f);

        float big_sz = (i == 3) ? 24.0f : 28.0f;
        float bw = ui_draw::measure_text_width(g, scs[i].big, big_sz, true);
        ui_draw::draw_text(g, scs[i].big, Gdiplus::RectF(cr.X + 20.0f, cr.Y + 36.0f, bw + 8.0f, 34.0f),
                           big_sz, true, th.text_primary);
        if (!scs[i].unit.empty()) {
            ui_draw::draw_text(g, scs[i].unit, Gdiplus::RectF(cr.X + 24.0f + bw, cr.Y + 48.0f, 60.0f, 20.0f),
                               12.0f, false, th.text_secondary);
        }
        ui_draw::draw_text(g, scs[i].sub, Gdiplus::RectF(cr.X + 20.0f, cr.Y + 76.0f, cr.Width - 40.0f, 18.0f),
                           11.5f, false, th.text_muted);
    }

    // 3. Bottom Quick-Navigation List Card (exact match to Sogou bottom list!)
    y += 238.0f;
    Gdiplus::RectF list_card(x0, y, cw, 168.0f);
    ui_draw::fill_round_rect(g, list_card, 12.0f, th.bg_card);

    struct LinkRow { const char* id; const char* title; const char* right_hint; };
    LinkRow rows[4] = {
        {"nav_1", "加密键盘与密文上屏设置", cfg_->cipher_output_mode ? "密文已开" : "防截屏保护"},
        {"nav_5", "职业切词数据库管理",     "日常 / 生活 / 计算机 / 生物学"},
        {"nav_7", "词库与加密备份设置",     "DPAPI 本地加密"},
        {"nav_2", "全局开关与打字体验区",   cfg_->global_hook_enabled ? "全局已开启" : "已暂停"}
    };
    for (int i = 0; i < 4; ++i) {
        Gdiplus::RectF rr(x0, y + i * 42.0f, cw, 42.0f);
        hits_.push_back({rows[i].id, rr});
        if (hover_id_ == rows[i].id) ui_draw::fill_round_rect(g, rr, 10.0f, th.bg_card_hover);
        if (i > 0) {
            Gdiplus::Pen dp(th.divider, 1.0f);
            g.DrawLine(&dp, x0 + 20.0f, rr.Y, x0 + cw - 20.0f, rr.Y);
        }
        ui_draw::draw_text(g, rows[i].title, Gdiplus::RectF(rr.X + 20.0f, rr.Y, 340.0f, 42.0f),
                           13.5f, false, th.text_primary);
        ui_draw::draw_text(g, rows[i].right_hint, Gdiplus::RectF(rr.X + cw - 240.0f, rr.Y, 200.0f, 42.0f),
                           11.5f, false, th.text_muted, Gdiplus::StringAlignmentFar);
        ui_icon::draw(g, ui_icon::Kind::ChevronRight, rr.X + cw - 22.0f, rr.Y + 21.0f, 13.0f, th.text_muted, 1.5f);
    }
}

void WorkbenchWindow::paint_page_security(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 26.0f;
    ui_draw::draw_text(g, "加密安全中心", Gdiplus::RectF(x0, y, 300.0f, 26.0f), 18.0f, true, th.text_primary);
    ui_draw::draw_text(g, "防窃听随机加密键盘 · AES-256-GCM 密文聊天 · 自动无痕隐私保护",
                       Gdiplus::RectF(x0, y + 28.0f, cw, 20.0f), 12.0f, false, th.text_secondary);

    // Card 1: Cipher Chat
    Gdiplus::RectF c1(x0, y + 64.0f, cw, 232.0f);
    ui_draw::fill_round_rect(g, c1, 12.0f, th.bg_card);
    ui_draw::draw_text(g, "密文聊天与一键解密", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 14.0f, 240.0f, 22.0f), 14.5f, true, th.text_primary);

    ui_draw::draw_text(g, "加密口令", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 46.0f, 90.0f, 34.0f), 13.0f, false, th.text_secondary);
    ui_draw::fill_round_rect(g, Gdiplus::RectF(c1.X + 114.0f, c1.Y + 46.0f, 408.0f, 34.0f), 8.0f, th.bg_input);
    ui_draw::stroke_round_rect(g, Gdiplus::RectF(c1.X + 114.0f, c1.Y + 46.0f, 408.0f, 34.0f), 8.0f, th.border, 1.0f);
    Gdiplus::RectF b_pass(c1.X + 534.0f, c1.Y + 46.0f, 130.0f, 34.0f);
    hits_.push_back({"sec_apply_pass", b_pass});
    ui_draw::draw_button(g, b_pass, "保存口令", true, hover_id_ == "sec_apply_pass", th, 12.5f);

    Gdiplus::Pen div(th.divider, 1.0f);
    g.DrawLine(&div, c1.X + 20.0f, c1.Y + 96.0f, c1.X + cw - 20.0f, c1.Y + 96.0f);
    ui_draw::draw_text(g, "开启密文上屏（打字确认后自动加密发出，Ctrl+Alt+E）", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 108.0f, 480.0f, 24.0f),
                       13.0f, false, th.text_primary);
    Gdiplus::RectF sw_c(c1.X + cw - 68.0f, c1.Y + 108.0f, 48.0f, 24.0f);
    hits_.push_back({"tog_cipher_out", sw_c});
    ui_draw::draw_toggle_switch(g, sw_c, cfg_->cipher_output_mode, th);

    ui_draw::draw_text(g, "密文样式", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 150.0f, 90.0f, 30.0f), 13.0f, false, th.text_secondary);
    Gdiplus::RectF f1(c1.X + 114.0f, c1.Y + 150.0f, 136.0f, 30.0f);
    Gdiplus::RectF f2(c1.X + 260.0f, c1.Y + 150.0f, 136.0f, 30.0f);
    Gdiplus::RectF b_dec(c1.X + cw - 150.0f, c1.Y + 150.0f, 130.0f, 30.0f);
    hits_.push_back({"sec_fmt_b64", f1});
    hits_.push_back({"sec_fmt_stego", f2});
    hits_.push_back({"btn_decrypt_clip", b_dec});
    ui_draw::draw_button(g, f1, "标准紧凑密文", cfg_->cipher_format == CipherFormat::CompactBase64, hover_id_ == "sec_fmt_b64", th, 12.0f);
    ui_draw::draw_button(g, f2, "中文伪装隐写", cfg_->cipher_format == CipherFormat::ChineseStego, hover_id_ == "sec_fmt_stego", th, 12.0f);
    ui_draw::draw_button(g, b_dec, "解密剪贴板", false, hover_id_ == "btn_decrypt_clip", th, 12.0f);

    ui_draw::draw_text(g, "复制收到的密文后按 Ctrl+Alt+D，可在防截屏浮窗中阅后即焚查看明文",
                       Gdiplus::RectF(c1.X + 20.0f, c1.Y + 196.0f, cw - 40.0f, 20.0f), 11.5f, false, th.text_muted);

    // Card 2: Anti-Keylogger Virtual Keyboard
    Gdiplus::RectF c2(x0, y + 312.0f, cw, 240.0f);
    ui_draw::fill_round_rect(g, c2, 12.0f, th.bg_card);
    ui_draw::draw_text(g, "防窃听随机加密键盘与无痕隐私", Gdiplus::RectF(c2.X + 20.0f, c2.Y + 16.0f, 300.0f, 24.0f), 14.5f, true, th.text_primary);
    Gdiplus::RectF b_kbd(c2.X + cw - 150.0f, c2.Y + 12.0f, 130.0f, 32.0f);
    hits_.push_back({"btn_open_kbd", b_kbd});
    ui_draw::draw_button(g, b_kbd, "打开加密软键盘", true, hover_id_ == "btn_open_kbd", th, 12.0f);

    struct Row { const char* id; const char* lbl; bool val; };
    Row rows[4] = {
        {"tog_anti_cap",   "软键盘与解密浮窗防截屏/防录屏隐身",           cfg_->secure_kbd_anti_capture},
        {"tog_kbd_reshuf", "每次点击加密键盘按键后自动重新洗牌",          cfg_->secure_kbd_reshuffle_each_key},
        {"tog_stealth",    "防窥隐形点击（点击时不显示按键高亮）",        cfg_->secure_kbd_stealth_click},
        {"tog_auto_pwd",   "检测到密码/网银窗口自动进入无痕模式（0 写入）", cfg_->auto_detect_password_win}
    };
    for (int i = 0; i < 4; ++i) {
        float ry = c2.Y + 62.0f + i * 43.0f;
        if (i > 0) g.DrawLine(&div, c2.X + 20.0f, ry - 8.0f, c2.X + cw - 20.0f, ry - 8.0f);
        ui_draw::draw_text(g, rows[i].lbl, Gdiplus::RectF(c2.X + 20.0f, ry, 520.0f, 24.0f), 13.0f, false, th.text_primary);
        Gdiplus::RectF sw(c2.X + cw - 68.0f, ry, 48.0f, 24.0f);
        hits_.push_back({rows[i].id, sw});
        ui_draw::draw_toggle_switch(g, sw, rows[i].val, th);
    }
}

void WorkbenchWindow::paint_page_input(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 26.0f;
    ui_draw::draw_text(g, "输入设置与试打体验", Gdiplus::RectF(x0, y, 300.0f, 26.0f), 18.0f, true, th.text_primary);

    // Card 1: Core input switches + Double Pinyin Scheme + Fuzzy Pinyin
    Gdiplus::RectF c1(x0, y + 42.0f, cw, 244.0f);
    ui_draw::fill_round_rect(g, c1, 12.0f, th.bg_card);
    Gdiplus::Pen div(th.divider, 1.0f);

    struct Sw { const char* id; const char* lbl; bool v; };
    Sw sws[3] = {
        {"set_global_hook", "Windows 全局跨应用接管（支持微信 / 记事本 / 浏览器 / VS Code）", cfg_->global_hook_enabled},
        {"tog_typo",        "智能拼音纠错（相邻键误触 / 漏字 / 顺序颠倒自动修复）",          cfg_->enable_typo_correction},
        {"tog_vmode",       "v 模式扩展（v12*34 计算器、v1234.56 财务金额大写）",             cfg_->enable_v_mode}
    };
    for (int i = 0; i < 3; ++i) {
        float ry = c1.Y + 14.0f + i * 42.0f;
        if (i > 0) g.DrawLine(&div, c1.X + 20.0f, ry - 9.0f, c1.X + cw - 20.0f, ry - 9.0f);
        ui_draw::draw_text(g, sws[i].lbl, Gdiplus::RectF(c1.X + 20.0f, ry, 540.0f, 24.0f), 13.0f, false, th.text_primary);
        Gdiplus::RectF sr(c1.X + cw - 68.0f, ry, 48.0f, 24.0f);
        hits_.push_back({sws[i].id, sr});
        ui_draw::draw_toggle_switch(g, sr, sws[i].v, th);
    }

    g.DrawLine(&div, c1.X + 20.0f, c1.Y + 140.0f, c1.X + cw - 20.0f, c1.Y + 140.0f);
    ui_draw::draw_text(g, "拼音方案", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 150.0f, 84.0f, 28.0f), 12.5f, false, th.text_secondary);
    DoublePinyinScheme schemes[4] = {DoublePinyinScheme::FullPinyin, DoublePinyinScheme::Xiaohe,
                                     DoublePinyinScheme::Ziranma, DoublePinyinScheme::SogouSP};
    for (int i = 0; i < 4; ++i) {
        Gdiplus::RectF sr(c1.X + 114.0f + i * 138.0f, c1.Y + 150.0f, 128.0f, 28.0f);
        std::string sid = "set_scheme_" + std::to_string((int)schemes[i]);
        hits_.push_back({sid, sr});
        ui_draw::draw_button(g, sr, scheme_name_zh(schemes[i]), cfg_->pinyin_scheme == schemes[i], hover_id_ == sid, th, 11.5f);
    }

    g.DrawLine(&div, c1.X + 20.0f, c1.Y + 188.0f, c1.X + cw - 20.0f, c1.Y + 188.0f);
    ui_draw::draw_text(g, "模糊音容错", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 200.0f, 90.0f, 28.0f), 12.5f, false, th.text_secondary);
    struct Fuz { const char* id; const char* lbl; bool on; };
    Fuz fuzs[6] = {
        {"fuz_z", "z/zh", cfg_->fuzzy.z_zh}, {"fuz_c", "c/ch", cfg_->fuzzy.c_ch},
        {"fuz_s", "s/sh", cfg_->fuzzy.s_sh}, {"fuz_l", "l/n",  cfg_->fuzzy.l_n},
        {"fuz_in","in/ing", cfg_->fuzzy.in_ing}, {"fuz_en","en/eng", cfg_->fuzzy.en_eng}
    };
    for (int i = 0; i < 6; ++i) {
        Gdiplus::RectF fr(c1.X + 114.0f + i * 91.0f, c1.Y + 200.0f, 82.0f, 28.0f);
        hits_.push_back({fuzs[i].id, fr});
        ui_draw::draw_button(g, fr, fuzs[i].lbl, fuzs[i].on, hover_id_ == fuzs[i].id, th, 11.5f);
    }

    // Card 2: Spacious Live Practice Sandbox (wraps edit_sandbox_)
    Gdiplus::RectF c2(x0, y + 300.0f, cw, 248.0f);
    ui_draw::fill_round_rect(g, c2, 12.0f, th.bg_card);
    ui_draw::draw_text(g, "即时试打体验区", Gdiplus::RectF(c2.X + 20.0f, c2.Y + 12.0f, 180.0f, 24.0f), 14.0f, true, th.text_primary);
    Gdiplus::RectF clr(c2.X + cw - 82.0f, c2.Y + 10.0f, 64.0f, 26.0f);
    hits_.push_back({"btn_clear_sandbox", clr});
    ui_draw::draw_button(g, clr, "清空", false, hover_id_ == "btn_clear_sandbox", th, 11.5f);

    Gdiplus::RectF ed(c2.X + 14.0f, c2.Y + 44.0f, cw - 28.0f, 190.0f);
    ui_draw::fill_round_rect(g, ed, 8.0f, th.bg_input);
    ui_draw::stroke_round_rect(g, ed, 8.0f, th.border, 1.0f);
}

void WorkbenchWindow::paint_page_appearance(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 26.0f;
    ui_draw::draw_text(g, "外观与候选栏皮肤", Gdiplus::RectF(x0, y, 300.0f, 26.0f), 18.0f, true, th.text_primary);
    ui_draw::draw_text(g, "选择你喜欢的主题皮肤，主窗口、悬浮候选框、状态条与加密键盘将同步切换",
                       Gdiplus::RectF(x0, y + 28.0f, cw, 20.0f), 12.0f, false, th.text_secondary);

    struct ThemeOpt { ThemeId id; const char* name; const char* desc; Gdiplus::Color c1; Gdiplus::Color c2; };
    ThemeOpt topts[3] = {
        {ThemeId::SogouLight,   "搜狗暖橙白", "清爽白底 + 暖橙高亮", Gdiplus::Color(255, 245, 246, 248), Gdiplus::Color(255, 255, 107, 43)},
        {ThemeId::MidnightDark, "暗夜极客黑", "深灰护眼 + 科技蓝",   Gdiplus::Color(255, 30, 31, 36),    Gdiplus::Color(255, 59, 130, 246)},
        {ThemeId::CyberShield,  "安全护盾蓝", "深海蓝 + 翡翠绿",     Gdiplus::Color(255, 19, 29, 48),    Gdiplus::Color(255, 16, 185, 129)}
    };
    float gap = 16.0f;
    float tw = (cw - gap * 2.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        Gdiplus::RectF tr(x0 + i * (tw + gap), y + 68.0f, tw, 132.0f);
        std::string tid = "set_theme_" + std::to_string((int)topts[i].id);
        hits_.push_back({tid, tr});
        bool sel = (cfg_->theme == topts[i].id);
        ui_draw::fill_round_rect(g, tr, 12.0f, hover_id_ == tid ? th.bg_card_hover : th.bg_card);
        ui_draw::stroke_round_rect(g, tr, 12.0f, sel ? th.accent : th.border, sel ? 2.0f : 1.0f);

        // Mini preview swatch
        ui_draw::fill_round_rect(g, Gdiplus::RectF(tr.X + 16.0f, tr.Y + 16.0f, tr.Width - 32.0f, 48.0f), 8.0f, topts[i].c1);
        ui_draw::fill_round_rect(g, Gdiplus::RectF(tr.X + 26.0f, tr.Y + 28.0f, 52.0f, 24.0f), 6.0f, topts[i].c2);
        ui_draw::draw_text(g, topts[i].name, Gdiplus::RectF(tr.X + 16.0f, tr.Y + 76.0f, tr.Width - 32.0f, 22.0f), 14.0f, true, th.text_primary);
        ui_draw::draw_text(g, topts[i].desc, Gdiplus::RectF(tr.X + 16.0f, tr.Y + 100.0f, tr.Width - 32.0f, 18.0f), 11.5f, false, th.text_muted);
    }

    // Candidate count & Horizontal/Vertical layout card
    Gdiplus::RectF c2(x0, y + 220.0f, cw, 144.0f);
    ui_draw::fill_round_rect(g, c2, 12.0f, th.bg_card);
    Gdiplus::Pen div(th.divider, 1.0f);
    ui_draw::draw_text(g, "候选栏每页显示词数", Gdiplus::RectF(c2.X + 20.0f, c2.Y + 20.0f, 220.0f, 28.0f), 13.5f, true, th.text_primary);
    int ps[3] = {5, 7, 9};
    for (int i = 0; i < 3; ++i) {
        Gdiplus::RectF pr(c2.X + cw - 260.0f + i * 82.0f, c2.Y + 18.0f, 70.0f, 32.0f);
        std::string pid = "set_ps_" + std::to_string(ps[i]);
        hits_.push_back({pid, pr});
        ui_draw::draw_button(g, pr, std::to_string(ps[i]) + " 个", cfg_->page_size == ps[i], hover_id_ == pid, th, 12.5f);
    }
    g.DrawLine(&div, c2.X + 20.0f, c2.Y + 72.0f, c2.X + cw - 20.0f, c2.Y + 72.0f);
    ui_draw::draw_text(g, "候选栏排列方向", Gdiplus::RectF(c2.X + 20.0f, c2.Y + 92.0f, 220.0f, 28.0f), 13.5f, true, th.text_primary);
    Gdiplus::RectF lh(c2.X + cw - 210.0f, c2.Y + 90.0f, 90.0f, 32.0f);
    Gdiplus::RectF lv(c2.X + cw - 110.0f, c2.Y + 90.0f, 90.0f, 32.0f);
    hits_.push_back({"set_layout_0", lh});
    hits_.push_back({"set_layout_1", lv});
    ui_draw::draw_button(g, lh, "横排显示", cfg_->candidate_layout == CandidateLayout::Horizontal, hover_id_ == "set_layout_0", th, 12.5f);
    ui_draw::draw_button(g, lv, "竖排显示", cfg_->candidate_layout == CandidateLayout::Vertical, hover_id_ == "set_layout_1", th, 12.5f);
}

void WorkbenchWindow::paint_page_hotkeys(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 26.0f;
    ui_draw::draw_text(g, "快捷键一览", Gdiplus::RectF(x0, y, 300.0f, 26.0f), 18.0f, true, th.text_primary);
    ui_draw::draw_text(g, "所有核心操作均支持全局快捷键，不打断当前打字节奏",
                       Gdiplus::RectF(x0, y + 28.0f, cw, 20.0f), 12.0f, false, th.text_secondary);

    Gdiplus::RectF card(x0, y + 66.0f, cw, 392.0f);
    ui_draw::fill_round_rect(g, card, 12.0f, th.bg_card);
    Gdiplus::Pen div(th.divider, 1.0f);

    struct HK { const char* name; const char* desc; const char* key; };
    HK list[7] = {
        {"中 / 英文快速切换",     "轻按一次释放即可切换",                     "Shift"},
        {"选词与联想续写",        "直接选词上屏或继续联想续写",               "空格 / 1 ~ 9"},
        {"候选栏翻页",            "切换上一页 / 下一页候选词",                "- / =  或  PgUp / PgDn"},
        {"防窃听随机加密键盘",    "唤起 / 隐藏防截屏乱序软键盘",              "Ctrl + Shift + K"},
        {"AES-256 密文上屏开关",  "开启后打字上屏自动转为密文",               "Ctrl + Alt + E"},
        {"一键解密剪贴板密文",    "弹出防截屏阅后即焚明文窗口",               "Ctrl + Alt + D"},
        {"紧急暂停 / 恢复全局接管","临时停用或恢复跨应用钩子",                "Ctrl + Alt + F12"}
    };
    for (int i = 0; i < 7; ++i) {
        float ry = card.Y + i * 56.0f;
        if (i > 0) g.DrawLine(&div, card.X + 20.0f, ry, card.X + cw - 20.0f, ry);
        ui_draw::draw_text(g, list[i].name, Gdiplus::RectF(card.X + 22.0f, ry + 8.0f, 280.0f, 22.0f), 13.5f, true, th.text_primary);
        ui_draw::draw_text(g, list[i].desc, Gdiplus::RectF(card.X + 22.0f, ry + 30.0f, 340.0f, 18.0f), 11.5f, false, th.text_muted);

        float kw = ui_draw::measure_text_width(g, list[i].key, 12.0f, true) + 24.0f;
        Gdiplus::RectF kr(card.X + cw - kw - 22.0f, ry + 14.0f, kw, 28.0f);
        ui_draw::fill_round_rect(g, kr, 7.0f, th.bg_input);
        ui_draw::stroke_round_rect(g, kr, 7.0f, th.border, 1.0f);
        ui_draw::draw_text(g, list[i].key, kr, 12.0f, true, th.accent,
                           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
    }
}

void WorkbenchWindow::paint_page_packs(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 20.0f;
    ui_draw::draw_text(g, "词库管理中心", Gdiplus::RectF(x0, y, 220.0f, 26.0f), 18.0f, true, th.text_primary);

    auto ust = updater_ ? updater_->status() : UpdaterStatus{};
    Gdiplus::RectF b_chk(x0 + cw - 208.0f, y, 94.0f, 30.0f);
    Gdiplus::RectF b_upd(x0 + cw - 106.0f, y, 106.0f, 30.0f);
    hits_.push_back({"upd_check_now", b_chk});
    hits_.push_back({"upd_all_now", b_upd});
    ui_draw::draw_button(g, b_chk, ust.busy ? "检查中..." : "检查更新", false, hover_id_ == "upd_check_now", th, 12.0f);
    ui_draw::draw_button(g, b_upd, "立即更新全部", true, hover_id_ == "upd_all_now", th, 12.0f);

    // Overview Status Card
    Gdiplus::RectF ov(x0, y + 38.0f, cw, 92.0f);
    ui_draw::fill_round_rect(g, ov, 12.0f, th.bg_card);
    char stat1[192];
    std::snprintf(stat1, sizeof(stat1), "总词条 %zu · 已启用 %zu 词库 (%zu 词) · 占用 %.2f MB · 可用更新 %d",
                  lex_->total_installed_entries(), lex_->enabled_pack_count(), lex_->entry_count(),
                  (double)lex_->total_disk_bytes() / (1024.0 * 1024.0), ust.available_updates);
    ui_draw::draw_text(g, stat1, Gdiplus::RectF(ov.X + 16.0f, ov.Y + 10.0f, cw - 32.0f, 20.0f), 12.5f, true, th.text_primary);

    std::string sub_line = "状态：" + ust.status_text + "  |  上次检查：" + ust.last_check_time;
    ui_draw::draw_text(g, sub_line, Gdiplus::RectF(ov.X + 16.0f, ov.Y + 34.0f, cw - 32.0f, 18.0f),
                       11.5f, false, ust.stage == UpdaterStage::Failed ? th.security_amber : th.text_secondary);

    ui_draw::draw_text(g, "后台自动更新", Gdiplus::RectF(ov.X + 16.0f, ov.Y + 60.0f, 90.0f, 22.0f), 12.0f, false, th.text_primary);
    Gdiplus::RectF sw_auto(ov.X + 102.0f, ov.Y + 59.0f, 44.0f, 22.0f);
    hits_.push_back({"upd_tog_auto", sw_auto});
    ui_draw::draw_toggle_switch(g, sw_auto, cfg_->auto_update_lexicon, th);

    ui_draw::draw_text(g, "更新周期:", Gdiplus::RectF(ov.X + 166.0f, ov.Y + 60.0f, 64.0f, 22.0f), 12.0f, false, th.text_muted);
    int hrs[4] = {6, 12, 24, 72};
    for (int i = 0; i < 4; ++i) {
        Gdiplus::RectF hr(ov.X + 230.0f + i * 54.0f, ov.Y + 58.0f, 48.0f, 24.0f);
        std::string hid = "upd_hr_" + std::to_string(hrs[i]);
        hits_.push_back({hid, hr});
        ui_draw::draw_button(g, hr, std::to_string(hrs[i]) + "h", cfg_->update_interval_hours == hrs[i], hover_id_ == hid, th, 11.0f);
    }

    if (ust.busy && ust.total_bytes > 0) {
        float pct = std::min(1.0f, (float)ust.downloaded_bytes / (float)ust.total_bytes);
        Gdiplus::RectF pb(ov.X + cw - 190.0f, ov.Y + 64.0f, 174.0f, 12.0f);
        ui_draw::fill_round_rect(g, pb, 6.0f, th.bg_input);
        ui_draw::fill_round_rect(g, Gdiplus::RectF(pb.X, pb.Y, std::max(8.0f, pb.Width * pct), pb.Height), 6.0f, th.accent);
    }

    const char* stabs[4] = {"我的词库", "在线词库", "网络热词", "更新记录"};
    float ty = y + 140.0f;
    for (int i = 0; i < 4; ++i) {
        Gdiplus::RectF tr(x0 + i * 102.0f, ty, 94.0f, 28.0f);
        std::string sid = "pack_sub_" + std::to_string(i);
        hits_.push_back({sid, tr});
        ui_draw::draw_button(g, tr, stabs[i], pack_subtab_ == i, hover_id_ == sid, th, 12.0f);
    }

    float list_y = ty + 38.0f;
    if (pack_subtab_ == 0) {
        auto packs = lex_->list_packs();
        float gap = 12.0f;
        float card_w = (cw - gap) * 0.5f;
        float card_h = 94.0f;
        for (size_t i = 0; i < packs.size() && i < 6; ++i) {
            const auto& p = packs[i];
            int col = (int)(i % 2), row = (int)(i / 2);
            Gdiplus::RectF cr(x0 + col * (card_w + gap), list_y + row * (card_h + 10.0f), card_w, card_h);
            ui_draw::fill_round_rect(g, cr, 10.0f, th.bg_card);
            ui_draw::stroke_round_rect(g, cr, 10.0f, p.enabled ? th.accent : th.border, p.enabled ? 1.3f : 1.0f);

            ui_draw::draw_text(g, p.display_name, Gdiplus::RectF(cr.X + 14.0f, cr.Y + 10.0f, 160.0f, 22.0f), 14.0f, true, th.text_primary);
            if (p.is_core) {
                ui_draw::draw_pill_badge(g, cr.X + cr.Width - 76.0f, cr.Y + 10.0f, 22.0f, "核心常驻", th.accent_soft, th.accent, 10.5f);
            } else {
                Gdiplus::RectF sw(cr.X + cr.Width - 58.0f, cr.Y + 10.0f, 44.0f, 22.0f);
                hits_.push_back({"pack_toggle_" + p.id, sw});
                ui_draw::draw_toggle_switch(g, sw, p.enabled, th);
            }
            std::string ver = updater_ ? updater_->installed_version(p.id) : "builtin";
            char meta[128];
            std::snprintf(meta, sizeof(meta), "%u 词 · %.1f KB · v%s", p.entry_count, (double)p.file_size_bytes / 1024.0, ver.c_str());
            ui_draw::draw_text(g, meta, Gdiplus::RectF(cr.X + 14.0f, cr.Y + 38.0f, cr.Width - 28.0f, 18.0f), 11.5f, false, th.text_secondary);

            float bx = cr.X + 14.0f;
            if (updater_ && updater_->has_backup(p.id)) {
                Gdiplus::RectF br(bx, cr.Y + 62.0f, 68.0f, 22.0f);
                hits_.push_back({"pack_rollback_" + p.id, br});
                ui_draw::draw_button(g, br, "恢复旧版", false, hover_id_ == ("pack_rollback_" + p.id), th, 10.5f);
                bx += 74.0f;
            }
            if (!p.is_core) {
                Gdiplus::RectF bd(bx, cr.Y + 62.0f, 52.0f, 22.0f);
                hits_.push_back({"pack_del_" + p.id, bd});
                ui_draw::draw_button(g, bd, "删除", false, hover_id_ == ("pack_del_" + p.id), th, 10.5f);
            }
        }
    } else if (pack_subtab_ == 1 || pack_subtab_ == 2) {
        auto rm = updater_ ? updater_->remote_manifest() : RemoteManifest{};
        std::vector<RemotePackInfo> filtered;
        for (const auto& rp : rm.packs) {
            if (pack_subtab_ == 2 && rp.tier != "hot") continue;
            if (pack_subtab_ == 1 && rp.tier == "hot") continue;
            filtered.push_back(rp);
        }
        if (filtered.empty()) {
            Gdiplus::RectF ec(x0, list_y, cw, 160.0f);
            ui_draw::fill_round_rect(g, ec, 12.0f, th.bg_card);
            ui_draw::draw_text(g, "点击右上角「检查更新」拉取在线分类词库清单（支持完全离线运行）",
                               Gdiplus::RectF(ec.X + 20.0f, ec.Y + 66.0f, cw - 40.0f, 24.0f),
                               13.0f, false, th.text_muted, Gdiplus::StringAlignmentCenter);
        } else {
            float gap = 12.0f, card_w = (cw - gap) * 0.5f, card_h = 94.0f;
            for (size_t i = 0; i < filtered.size() && i < 6; ++i) {
                const auto& rp = filtered[i];
                int col = (int)(i % 2), row = (int)(i / 2);
                Gdiplus::RectF cr(x0 + col * (card_w + gap), list_y + row * (card_h + 10.0f), card_w, card_h);
                ui_draw::fill_round_rect(g, cr, 10.0f, th.bg_card);
                ui_draw::stroke_round_rect(g, cr, 10.0f, th.border, 1.0f);

                ui_draw::draw_text(g, rp.name, Gdiplus::RectF(cr.X + 14.0f, cr.Y + 10.0f, 180.0f, 22.0f), 14.0f, true, th.text_primary);
                char meta[128];
                std::snprintf(meta, sizeof(meta), "%s · %u 词 · %.1f KB · %s",
                              rp.category.c_str(), rp.entry_count, (double)rp.full_size / 1024.0, rp.license.c_str());
                ui_draw::draw_text(g, meta, Gdiplus::RectF(cr.X + 14.0f, cr.Y + 36.0f, cr.Width - 28.0f, 18.0f), 11.0f, false, th.text_secondary);

                std::string cur_v = updater_->installed_version(rp.id);
                bool up_to_date = (cur_v == rp.version);
                Gdiplus::RectF bi(cr.X + cr.Width - 96.0f, cr.Y + 58.0f, 82.0f, 26.0f);
                std::string iid = "pack_dl_" + rp.id;
                if (!up_to_date) hits_.push_back({iid, bi});
                ui_draw::draw_button(g, bi, up_to_date ? "已最新" : "下载/更新", !up_to_date, hover_id_ == iid, th, 11.5f);
            }
        }
    } else {
        auto hist = updater_ ? updater_->history() : std::vector<UpdateLogEntry>{};
        Gdiplus::RectF hc(x0, list_y, cw, 300.0f);
        ui_draw::fill_round_rect(g, hc, 12.0f, th.bg_card);
        if (hist.empty()) {
            ui_draw::draw_text(g, "暂无词库更新记录", Gdiplus::RectF(hc.X, hc.Y + 130.0f, cw, 24.0f),
                               13.0f, false, th.text_muted, Gdiplus::StringAlignmentCenter);
        } else {
            int shown = 0;
            for (int i = (int)hist.size() - 1; i >= 0 && shown < 8; --i, ++shown) {
                const auto& h = hist[i];
                char line[192];
                std::snprintf(line, sizeof(line), "[%s] %s (%s) %s -> %s  +%u/~%u/-%u  %s",
                              h.timestamp.c_str(), h.pack_id.c_str(), h.mode.c_str(),
                              h.from_ver.c_str(), h.to_ver.c_str(), h.added, h.updated, h.removed,
                              h.success ? "成功" : "失败");
                ui_draw::draw_text(g, line, Gdiplus::RectF(hc.X + 16.0f, hc.Y + 14.0f + shown * 34.0f, cw - 32.0f, 24.0f),
                                   11.5f, false, h.success ? th.text_primary : th.security_amber);
            }
        }
    }

    Gdiplus::RectF imp(x0, y + 492.0f, cw, 56.0f);
    ui_draw::fill_round_rect(g, imp, 12.0f, th.bg_card);
    ui_draw::draw_text(g, "本地词库扩展（支持 .txt / Rime .dict.yaml）与缓存维护",
                       Gdiplus::RectF(imp.X + 16.0f, imp.Y + 18.0f, 380.0f, 22.0f), 12.5f, true, th.text_primary);
    Gdiplus::RectF b_clr(imp.X + cw - 244.0f, imp.Y + 12.0f, 102.0f, 32.0f);
    Gdiplus::RectF b_imp(imp.X + cw - 132.0f, imp.Y + 12.0f, 116.0f, 32.0f);
    hits_.push_back({"upd_clean_cache", b_clr});
    hits_.push_back({"pack_import_txt", b_imp});
    ui_draw::draw_button(g, b_clr, "清理缓存", false, hover_id_ == "upd_clean_cache", th, 12.0f);
    ui_draw::draw_button(g, b_imp, "+ 导入词库", true, hover_id_ == "pack_import_txt", th, 12.0f);
}

void WorkbenchWindow::paint_page_smart(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 26.0f;
    ui_draw::draw_text(g, "智能联想与习惯自适应", Gdiplus::RectF(x0, y, 320.0f, 26.0f), 18.0f, true, th.text_primary);
    ui_draw::draw_text(g, "融合词频、语境、软件场景与负反馈纠错，深度使用后越打越顺手",
                       Gdiplus::RectF(x0, y + 28.0f, cw, 20.0f), 12.0f, false, th.text_secondary);

    // Card 1: Smart Toggles
    Gdiplus::RectF c1(x0, y + 60.0f, cw, 176.0f);
    ui_draw::fill_round_rect(g, c1, 12.0f, th.bg_card);
    Gdiplus::Pen div(th.divider, 1.0f);

    ui_draw::draw_text(g, "打字中实时联想补全（输入时智能推荐后续词）", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 10.0f, 480.0f, 24.0f), 13.0f, false, th.text_primary);
    Gdiplus::RectF sw1(c1.X + cw - 68.0f, c1.Y + 10.0f, 48.0f, 24.0f);
    hits_.push_back({"set_assoc", sw1});
    ui_draw::draw_toggle_switch(g, sw1, cfg_->post_commit_association, th);

    g.DrawLine(&div, c1.X + 20.0f, c1.Y + 44.0f, c1.X + cw - 20.0f, c1.Y + 44.0f);
    ui_draw::draw_text(g, "上屏后继续弹出续写联想框（默认关闭，选词即消失）", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 54.0f, 480.0f, 24.0f), 13.0f, false, th.text_primary);
    Gdiplus::RectF sw_pop(c1.X + cw - 68.0f, c1.Y + 54.0f, 48.0f, 24.0f);
    hits_.push_back({"set_assoc_popup", sw_pop});
    ui_draw::draw_toggle_switch(g, sw_pop, cfg_->post_commit_popup, th);

    g.DrawLine(&div, c1.X + 20.0f, c1.Y + 88.0f, c1.X + cw - 20.0f, c1.Y + 88.0f);
    ui_draw::draw_text(g, "按前台软件自动区分习惯（编程 IDE / 聊天 / 办公）", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 98.0f, 480.0f, 24.0f), 13.0f, false, th.text_primary);
    Gdiplus::RectF sw2(c1.X + cw - 68.0f, c1.Y + 98.0f, 48.0f, 24.0f);
    hits_.push_back({"scene_auto", sw2});
    ui_draw::draw_toggle_switch(g, sw2, cfg_->auto_scene_detect, th);

    g.DrawLine(&div, c1.X + 20.0f, c1.Y + 132.0f, c1.X + cw - 20.0f, c1.Y + 132.0f);
    ui_draw::draw_text(g, "个性化学习（本地记录常用词与新词，关闭后零记忆）", Gdiplus::RectF(c1.X + 20.0f, c1.Y + 142.0f, 480.0f, 24.0f), 13.0f, false, th.text_primary);
    Gdiplus::RectF sw3(c1.X + cw - 68.0f, c1.Y + 142.0f, 48.0f, 24.0f);
    hits_.push_back({"tog_learning", sw3});
    ui_draw::draw_toggle_switch(g, sw3, cfg_->enable_learning, th);

    // Card 2: Top Learned Personal Words
    Gdiplus::RectF c2(x0, y + 246.0f, cw, 162.0f);
    ui_draw::fill_round_rect(g, c2, 12.0f, th.bg_card);
    ui_draw::draw_text(g, "已学会的高频个人词条", Gdiplus::RectF(c2.X + 20.0f, c2.Y + 14.0f, 240.0f, 24.0f), 14.0f, true, th.text_primary);

    auto tops = habits_->top_words(24);
    if (tops.empty()) {
        ui_draw::draw_text(g, "正常使用打字后，你的高频习惯词和自造新词会自动展示在这里",
                           Gdiplus::RectF(c2.X + 20.0f, c2.Y + 100.0f, cw - 40.0f, 24.0f),
                           12.5f, false, th.text_muted, Gdiplus::StringAlignmentCenter);
    } else {
        float px = c2.X + 20.0f, py = c2.Y + 52.0f;
        for (const auto& w : tops) {
            std::string lbl = w.word + (w.is_user_created ? " · 自造" : "");
            float bw = ui_draw::measure_text_width(g, lbl, 12.0f, true) + 22.0f;
            if (px + bw > c2.X + cw - 20.0f) {
                px = c2.X + 20.0f;
                py += 34.0f;
                if (py + 28.0f > c2.Y + c2.Height - 14.0f) break;
            }
            ui_draw::draw_pill_badge(g, px, py, 26.0f, lbl,
                                     w.is_user_created ? th.security_amber_soft : th.accent_soft,
                                     w.is_user_created ? th.security_amber : th.accent, 12.0f);
            px += bw + 8.0f;
        }
    }

    // Card 3: Custom Phrase Quick Add (wraps edit_phrase_abbr_ & edit_phrase_text_)
    Gdiplus::RectF c3(x0, y + 422.0f, cw, 118.0f);
    ui_draw::fill_round_rect(g, c3, 12.0f, th.bg_card);
    ui_draw::draw_text(g, "自定义快捷短语（内置 rq=今日日期，sj=当前时间）", Gdiplus::RectF(c3.X + 20.0f, c3.Y + 14.0f, 440.0f, 22.0f), 13.5f, true, th.text_primary);
    ui_draw::draw_text(g, "缩写码", Gdiplus::RectF(c3.X + 20.0f, c3.Y + 44.0f, 120.0f, 18.0f), 11.5f, false, th.text_muted);
    ui_draw::draw_text(g, "展开短语内容", Gdiplus::RectF(c3.X + 164.0f, c3.Y + 44.0f, 200.0f, 18.0f), 11.5f, false, th.text_muted);

    ui_draw::fill_round_rect(g, Gdiplus::RectF(c3.X + 16.0f, c3.Y + 66.0f, 132.0f, 34.0f), 8.0f, th.bg_input);
    ui_draw::stroke_round_rect(g, Gdiplus::RectF(c3.X + 16.0f, c3.Y + 66.0f, 132.0f, 34.0f), 8.0f, th.border, 1.0f);
    ui_draw::fill_round_rect(g, Gdiplus::RectF(c3.X + 160.0f, c3.Y + 66.0f, 372.0f, 34.0f), 8.0f, th.bg_input);
    ui_draw::stroke_round_rect(g, Gdiplus::RectF(c3.X + 160.0f, c3.Y + 66.0f, 372.0f, 34.0f), 8.0f, th.border, 1.0f);

    Gdiplus::RectF b_add(c3.X + 544.0f, c3.Y + 66.0f, 120.0f, 34.0f);
    hits_.push_back({"hab_add_phrase", b_add});
    ui_draw::draw_button(g, b_add, "+ 添加短语", true, hover_id_ == "hab_add_phrase", th, 12.5f);
}

void WorkbenchWindow::paint_page_sync(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 26.0f;
    ui_draw::draw_text(g, "本地加密存储与词库备份", Gdiplus::RectF(x0, y, 320.0f, 26.0f), 18.0f, true, th.text_primary);
    ui_draw::draw_text(g, "你的打字习惯与自造词仅在本机以 Windows DPAPI 加密保存，支持跨设备加密迁移",
                       Gdiplus::RectF(x0, y + 28.0f, cw, 20.0f), 12.0f, false, th.text_secondary);

    Gdiplus::RectF c1(x0, y + 66.0f, cw, 232.0f);
    ui_draw::fill_round_rect(g, c1, 12.0f, th.bg_card);
    Gdiplus::Pen div(th.divider, 1.0f);

    struct Act { const char* id; const char* title; const char* sub; const char* btn; bool pri; };
    Act acts[4] = {
        {"hab_save_now",     "立即加密保存个人习惯库", "写入 data\\user_habits.cime（DPAPI 绑定账户）", "立即保存", true},
        {"sec_export_bak",   "导出跨设备加密备份",     "使用当前会话口令 AES-256-GCM 加密为 .cimebak", "导出备份", false},
        {"sec_import_bak",   "从加密备份恢复习惯",     "验证口令并无损还原历史习惯与短语",              "导入备份", false},
        {"hab_import_sogou", "导入搜狗文本词库 (.txt)", "兼容搜狗导出的拼音词库与自定义短语格式",        "选择文件", false}
    };
    for (int i = 0; i < 4; ++i) {
        float ry = c1.Y + i * 58.0f;
        if (i > 0) g.DrawLine(&div, c1.X + 20.0f, ry, c1.X + cw - 20.0f, ry);
        ui_draw::draw_text(g, acts[i].title, Gdiplus::RectF(c1.X + 20.0f, ry + 10.0f, 360.0f, 20.0f), 13.5f, true, th.text_primary);
        ui_draw::draw_text(g, acts[i].sub, Gdiplus::RectF(c1.X + 20.0f, ry + 32.0f, 440.0f, 18.0f), 11.5f, false, th.text_muted);
        Gdiplus::RectF br(c1.X + cw - 124.0f, ry + 13.0f, 104.0f, 32.0f);
        hits_.push_back({acts[i].id, br});
        ui_draw::draw_button(g, br, acts[i].btn, acts[i].pri, hover_id_ == acts[i].id, th, 12.0f);
    }
}

void WorkbenchWindow::paint_page_about(Gdiplus::Graphics& g, const ThemePalette& th, float x0, float cw) {
    float y = (float)kTopBarH + 40.0f;
    Gdiplus::RectF card(x0, y, cw, 290.0f);
    ui_draw::fill_round_rect(g, card, 14.0f, th.bg_card);

    ui_draw::fill_round_rect(g, Gdiplus::RectF(card.X + cw * 0.5f - 28.0f, card.Y + 32.0f, 56.0f, 56.0f), 16.0f, th.accent);
    ui_draw::draw_text(g, "密", Gdiplus::RectF(card.X + cw * 0.5f - 28.0f, card.Y + 32.0f, 56.0f, 56.0f),
                       26.0f, true, th.accent_text, Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);

    ui_draw::draw_text(g, "密语输入法 CipherIME", Gdiplus::RectF(card.X, card.Y + 102.0f, cw, 28.0f),
                       19.0f, true, th.text_primary, Gdiplus::StringAlignmentCenter);
    ui_draw::draw_text(g, "纯原生 C++20 · Win32/GDI+ · Windows CNG AES-256-GCM & DPAPI",
                       Gdiplus::RectF(card.X, card.Y + 134.0f, cw, 22.0f), 12.5f, false, th.text_secondary, Gdiplus::StringAlignmentCenter);

    char info[128];
    std::snprintf(info, sizeof(info), "已启用 %zu 个切词数据库（%zu 词 · %zu 联想对） · 当前内存 %.1f MB",
                  lex_->enabled_pack_count(), lex_->entry_count(), lex_->bigram_count(), Win32Platform::current_memory_mb());
    ui_draw::draw_text(g, info, Gdiplus::RectF(card.X + 20.0f, card.Y + 178.0f, cw - 40.0f, 22.0f),
                       12.5f, false, th.accent, Gdiplus::StringAlignmentCenter);

    ui_draw::draw_text(g, "零 Python / Electron 运行时依赖 · 毫秒级检索 · 隐私数据 100% 本地加密",
                       Gdiplus::RectF(card.X + 20.0f, card.Y + 214.0f, cw - 40.0f, 22.0f),
                       12.0f, false, th.text_muted, Gdiplus::StringAlignmentCenter);
}

void WorkbenchWindow::paint(HDC hdc) {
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

    auto th = get_theme_palette(cfg_->theme);
    hits_.clear();
    paint_chrome_and_sidebar(g, th, w, h);

    switch (active_tab_) {
        case 0: paint_page_profile(g, th, kContentX, kContentW); break;
        case 1: paint_page_security(g, th, kContentX, kContentW); break;
        case 2: paint_page_input(g, th, kContentX, kContentW); break;
        case 3: paint_page_appearance(g, th, kContentX, kContentW); break;
        case 4: paint_page_hotkeys(g, th, kContentX, kContentW); break;
        case 5: paint_page_packs(g, th, kContentX, kContentW); break;
        case 6: paint_page_smart(g, th, kContentX, kContentW); break;
        case 7: paint_page_sync(g, th, kContentX, kContentW); break;
        default: paint_page_about(g, th, kContentX, kContentW); break;
    }

    if (toast_ticks_ > 0 && !toast_msg_.empty()) {
        float tw = ui_draw::measure_text_width(g, toast_msg_, 12.5f, true) + 32.0f;
        Gdiplus::RectF tr((float)w - tw - 28.0f, (float)kTopBarH + 14.0f, tw, 32.0f);
        ui_draw::fill_round_rect(g, tr, 8.0f, th.security_green);
        ui_draw::draw_text(g, toast_msg_, tr, 12.5f, true, th.accent_text,
                           Gdiplus::StringAlignmentCenter, Gdiplus::StringAlignmentCenter);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void WorkbenchWindow::handle_click(const std::string& id) {
    if (id == "win_min") { ShowWindow(hwnd_, SW_MINIMIZE); return; }
    if (id == "win_close") {
        ShowWindow(hwnd_, SW_HIDE);
        if (cb_.on_minimize_to_tray) cb_.on_minimize_to_tray();
        return;
    }
    if (id == "win_theme") {
        cfg_->theme = (cfg_->theme == ThemeId::SogouLight) ? ThemeId::MidnightDark : ThemeId::SogouLight;
        update_edit_theme();
        if (cb_.on_config_changed) cb_.on_config_changed();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (id.rfind("nav_", 0) == 0) {
        switch_tab(id[4] - '0');
        return;
    }
    if (id.rfind("pack_sub_", 0) == 0) {
        pack_subtab_ = std::stoi(id.substr(9));
    } else if (id == "upd_check_now") {
        if (updater_) { updater_->check_async(); show_toast("后台正在检查词库更新..."); }
    } else if (id == "upd_all_now") {
        if (updater_) { updater_->update_all_async(); show_toast("后台正在增量更新词库..."); }
    } else if (id == "upd_tog_auto") {
        cfg_->auto_update_lexicon = !cfg_->auto_update_lexicon;
        show_toast(cfg_->auto_update_lexicon ? "已开启后台自动更新" : "已关闭自动更新（完全离线模式）");
    } else if (id.rfind("upd_hr_", 0) == 0) {
        cfg_->update_interval_hours = std::stoi(id.substr(7));
        show_toast("自动更新周期已设为每 " + std::to_string(cfg_->update_interval_hours) + " 小时");
    } else if (id == "upd_clean_cache") {
        if (updater_) { updater_->cleanup_staging_cache(); show_toast("已清理词库临时下载缓存"); }
    } else if (id.rfind("pack_dl_", 0) == 0) {
        std::string pid = id.substr(8);
        if (updater_) { updater_->install_pack_async(pid, true); show_toast("后台正在下载安装：" + pid); }
    } else if (id.rfind("pack_rollback_", 0) == 0) {
        std::string pid = id.substr(14);
        std::string err;
        if (updater_ && updater_->rollback_pack(pid, &err)) {
            if (cb_.on_packs_changed) cb_.on_packs_changed();
            show_toast("已回滚旧版本：" + pid);
        } else {
            show_toast("回滚失败：" + err);
        }
    } else if (id.rfind("pack_del_", 0) == 0) {
        std::string pid = id.substr(9);
        if (lex_->remove_pack(pid)) {
            if (cb_.on_packs_changed) cb_.on_packs_changed();
            show_toast("已卸载并删除词库：" + pid);
        }
    } else if (id.rfind("pack_toggle_", 0) == 0) {
        std::string pid = id.substr(12);
        bool cur = lex_->is_pack_enabled(pid);
        if (lex_->set_pack_enabled(pid, !cur)) {
            if (cb_.on_packs_changed) cb_.on_packs_changed();
            show_toast(!cur ? ("已热加载切词库：" + pid) : ("已卸载并释放内存：" + pid));
        }
    } else if (id == "pack_import_txt") {
        wchar_t fname[MAX_PATH] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = L"词库文本 (*.txt;*.yaml)\0*.txt;*.yaml\0";
        ofn.lpstrFile = fname;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST;
        if (GetOpenFileNameW(&ofn)) {
            std::wstring full(fname);
            auto sl = full.find_last_of(L"\\/");
            std::wstring base = (sl == std::wstring::npos) ? full : full.substr(sl + 1);
            auto dot = base.find_last_of(L'.');
            if (dot != std::wstring::npos) base = base.substr(0, dot);
            std::string name = wide_to_utf8(base);
            std::string pid = "custom_" + std::to_string(lex_->list_packs().size() + 1);
            std::wstring pdir = get_exe_dir() + L"\\data\\packs";
            if (lex_->import_custom_txt_pack(full, pid, name.empty() ? "自定义词库" : name, pdir)) {
                if (cb_.on_packs_changed) cb_.on_packs_changed();
                show_toast("已编译并加载词库：" + name);
            } else {
                show_toast("导入失败：请检查文本格式");
            }
        }
    } else if (id == "set_global_hook") {
        cfg_->global_hook_enabled = !cfg_->global_hook_enabled;
        if (cb_.on_config_changed) cb_.on_config_changed();
        show_toast(cfg_->global_hook_enabled ? "全局输入法已开启" : "全局输入法已暂停");
    } else if (id == "tog_typo") {
        cfg_->enable_typo_correction = !cfg_->enable_typo_correction;
        ime_->invalidate_cache();
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "tog_vmode") {
        cfg_->enable_v_mode = !cfg_->enable_v_mode;
        ime_->invalidate_cache();
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id.rfind("set_scheme_", 0) == 0) {
        cfg_->pinyin_scheme = (DoublePinyinScheme)std::stoi(id.substr(11));
        ime_->invalidate_cache();
        show_toast(std::string("已切换拼音方案：") + scheme_name_zh(cfg_->pinyin_scheme));
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id.rfind("set_layout_", 0) == 0) {
        cfg_->candidate_layout = (CandidateLayout)std::stoi(id.substr(11));
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "btn_toggle_cn") {
        cfg_->chinese_mode = !cfg_->chinese_mode;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "tog_cn_punct") {
        cfg_->cn_punctuation = !cfg_->cn_punctuation;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "btn_open_kbd") {
        if (cb_.on_toggle_secure_kbd) cb_.on_toggle_secure_kbd();
    } else if (id == "btn_decrypt_clip") {
        if (cb_.on_decrypt_clipboard) cb_.on_decrypt_clipboard();
    } else if (id == "btn_clear_sandbox") {
        set_edit_utf8(edit_sandbox_, "");
    } else if (id == "tog_cipher_out") {
        cfg_->cipher_output_mode = !cfg_->cipher_output_mode;
        if (cb_.on_config_changed) cb_.on_config_changed();
        show_toast(cfg_->cipher_output_mode ? "已开启 AES-256 密文上屏" : "已恢复明文上屏");
    } else if (id == "sec_apply_pass") {
        std::string p = get_edit_utf8(edit_passphrase_);
        if (p.size() < 4) show_toast("口令长度至少 4 位");
        else { cfg_->session_passphrase = p; show_toast("加密口令已保存"); }
    } else if (id == "sec_fmt_b64") {
        cfg_->cipher_format = CipherFormat::CompactBase64;
        show_toast("已切换为标准紧凑密文");
    } else if (id == "sec_fmt_stego") {
        cfg_->cipher_format = CipherFormat::ChineseStego;
        show_toast("已切换为中文伪装隐写");
    } else if (id == "tog_anti_cap") {
        cfg_->secure_kbd_anti_capture = !cfg_->secure_kbd_anti_capture;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "tog_kbd_reshuf") {
        cfg_->secure_kbd_reshuffle_each_key = !cfg_->secure_kbd_reshuffle_each_key;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "tog_stealth") {
        cfg_->secure_kbd_stealth_click = !cfg_->secure_kbd_stealth_click;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "tog_auto_pwd") {
        cfg_->auto_detect_password_win = !cfg_->auto_detect_password_win;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "set_assoc") {
        cfg_->post_commit_association = !cfg_->post_commit_association;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "set_assoc_popup") {
        cfg_->post_commit_popup = !cfg_->post_commit_popup;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "scene_auto") {
        cfg_->auto_scene_detect = !cfg_->auto_scene_detect;
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "tog_learning") {
        cfg_->enable_learning = !cfg_->enable_learning;
        show_toast(cfg_->enable_learning ? "已开启本地个性化学习" : "已关闭个性化学习（零记忆）");
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id.rfind("set_ps_", 0) == 0) {
        cfg_->page_size = std::stoi(id.substr(7));
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id.rfind("set_theme_", 0) == 0) {
        cfg_->theme = (ThemeId)std::stoi(id.substr(10));
        update_edit_theme();
        if (cb_.on_config_changed) cb_.on_config_changed();
    } else if (id == "fuz_z") cfg_->fuzzy.z_zh = !cfg_->fuzzy.z_zh;
    else if (id == "fuz_c") cfg_->fuzzy.c_ch = !cfg_->fuzzy.c_ch;
    else if (id == "fuz_s") cfg_->fuzzy.s_sh = !cfg_->fuzzy.s_sh;
    else if (id == "fuz_l") cfg_->fuzzy.l_n = !cfg_->fuzzy.l_n;
    else if (id == "fuz_in") cfg_->fuzzy.in_ing = !cfg_->fuzzy.in_ing;
    else if (id == "fuz_en") cfg_->fuzzy.en_eng = !cfg_->fuzzy.en_eng;
    else if (id == "hab_add_phrase") {
        std::string ab = get_edit_utf8(edit_phrase_abbr_);
        std::string tx = get_edit_utf8(edit_phrase_text_);
        if (!ab.empty() && !tx.empty()) {
            habits_->set_custom_phrase(ab, tx);
            show_toast("已添加短语：" + ab + " → " + tx);
        }
    } else if (id == "hab_save_now") {
        if (cb_.on_save_vault) cb_.on_save_vault();
        show_toast("习惯库已 DPAPI 加密保存");
    } else if (id == "hab_import_sogou") {
        wchar_t fname[MAX_PATH] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = L"搜狗词库文本 (*.txt)\0*.txt\0";
        ofn.lpstrFile = fname;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST;
        if (GetOpenFileNameW(&ofn)) {
            size_t cnt = habits_->import_sogou_txt(fname);
            show_toast("成功导入 " + std::to_string(cnt) + " 条搜狗词条");
        }
    } else if (id == "sec_export_bak") {
        wchar_t fname[MAX_PATH] = L"cipherime_habits.cimebak";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = L"CipherIME 加密备份 (*.cimebak)\0*.cimebak\0";
        ofn.lpstrFile = fname;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileNameW(&ofn)) {
            auto raw = habits_->serialize();
            bool ok = SecurityGuard::export_encrypted_backup(fname, raw, cfg_->session_passphrase);
            secure_wipe(raw);
            show_toast(ok ? "加密备份已导出" : "导出失败");
        }
    } else if (id == "sec_import_bak") {
        wchar_t fname[MAX_PATH] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd_;
        ofn.lpstrFilter = L"CipherIME 加密备份 (*.cimebak)\0*.cimebak\0";
        ofn.lpstrFile = fname;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST;
        if (GetOpenFileNameW(&ofn)) {
            std::vector<uint8_t> raw;
            if (SecurityGuard::import_encrypted_backup(fname, cfg_->session_passphrase, raw) &&
                habits_->deserialize(raw)) {
                secure_wipe(raw);
                if (cb_.on_save_vault) cb_.on_save_vault();
                show_toast("加密备份已恢复");
            } else {
                show_toast("导入失败：口令错误或文件损坏");
            }
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK WorkbenchWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WorkbenchWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<WorkbenchWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<WorkbenchWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->handle_msg(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT WorkbenchWindow::handle_msg(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_NCHITTEST: {
            POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
            ScreenToClient(hwnd_, &pt);
            // Allow dragging the frameless window from top bar (excluding right window buttons)
            if (pt.y >= 0 && pt.y <= kTopBarH && pt.x < kWinW - 122) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)wp;
            auto th = get_theme_palette(cfg_->theme);
            SetTextColor(dc, th.edit_fg_ref);
            SetBkColor(dc, th.edit_bg_ref);
            return (LRESULT)edit_bg_brush_;
        }
        case WM_TIMER:
            if (wp == kStatsTimerId) {
                if (toast_ticks_ > 0) --toast_ticks_;
                if (IsWindowVisible(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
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
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            std::string hid;
            for (const auto& h : hits_) {
                if (ui_draw::pt_in_rectf(x, y, h.rect)) { hid = h.id; break; }
            }
            if (hid != hover_id_) {
                hover_id_ = hid;
                SetCursor(LoadCursorW(nullptr, hid.empty() ? IDC_ARROW : IDC_HAND));
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float x = (float)(short)LOWORD(lp);
            float y = (float)(short)HIWORD(lp);
            for (const auto& h : hits_) {
                if (ui_draw::pt_in_rectf(x, y, h.rect)) {
                    handle_click(h.id);
                    return 0;
                }
            }
            return 0;
        }
        case WM_CLOSE:
            ShowWindow(hwnd_, SW_HIDE);
            if (cb_.on_minimize_to_tray) cb_.on_minimize_to_tray();
            return 0;
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace cime
