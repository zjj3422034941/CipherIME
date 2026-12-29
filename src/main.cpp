#include <windows.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <ctime>
#include <memory>
#include <string>
#include <queue>
#include "common/config.hpp"
#include "common/utf_utils.hpp"
#include "core/lexicon.hpp"
#include "core/habit_engine.hpp"
#include "core/ime_engine.hpp"
#include "net/lexicon_updater.hpp"
#include "security/crypto_vault.hpp"
#include "platform_win/win32_platform.hpp"
#include "platform_win/keyboard_hook.hpp"
#include "ui/candidate_window.hpp"
#include "ui/status_bar.hpp"
#include "ui/secure_keyboard.hpp"
#include "ui/decrypt_popup.hpp"
#include "ui/workbench_window.hpp"

using namespace cime;

namespace {

constexpr UINT WM_APP_TRAY         = WM_APP + 1;
constexpr UINT WM_APP_INJECT_TEXT  = WM_APP + 2;
constexpr UINT WM_APP_INJECT_VK    = WM_APP + 3;
constexpr UINT WM_APP_HOTKEY       = WM_APP + 4;
constexpr UINT WM_APP_UPDATE_UI    = WM_APP + 5;
constexpr UINT WM_APP_UPDATER_EVT  = WM_APP + 6;
constexpr UINT_PTR kAutoSaveTimer  = 2001;
constexpr UINT_PTR kFocusPollTimer = 2002;
constexpr UINT_PTR kUpdateTimer    = 2003;

enum TrayCmd : UINT {
    ID_TRAY_WORKBENCH = 3001,
    ID_TRAY_SECKBD    = 3002,
    ID_TRAY_CIPHER    = 3003,
    ID_TRAY_DECRYPT   = 3004,
    ID_TRAY_HOOK      = 3005,
    ID_TRAY_EXIT      = 3006
};

struct AppController {
    HINSTANCE hinst = nullptr;
    HWND msg_hwnd = nullptr;
    NOTIFYICONDATAW nid{};

    AppConfig config;
    Lexicon lexicon;
    HabitEngine habits;
    std::unique_ptr<IMEEngine> ime;
    std::unique_ptr<LexiconUpdater> updater;
    GlobalKeyboardHook hook;

    CandidateWindow cand_win;
    StatusBarWindow status_bar;
    SecureKeyboardWindow sec_kbd;
    DecryptPopupWindow dec_popup;
    WorkbenchWindow workbench;

    std::wstring vault_path;
    std::wstring packs_cfg_path;
    HWND last_fg_hwnd = nullptr;
    ForegroundContext last_fg{};
    POINT locked_anchor_{0, 0};
    bool anchor_locked_ = false;

    void sync_hook_state() {
        if (config.global_hook_enabled) {
            if (!hook.is_installed()) {
                HookCallbacks hcb;
                hcb.is_ime_active = [this]() { return config.global_hook_enabled; };
                hcb.on_hotkey = [this](HotkeyEvent ev) {
                    PostMessageW(msg_hwnd, WM_APP_HOTKEY, (WPARAM)ev, 0);
                };
                hcb.on_key_down = [this](UINT vk, bool shift, bool caps) -> bool {
                    return handle_hook_key(vk, shift, caps);
                };
                hook.install(hinst, std::move(hcb));
            }
        } else {
            hook.uninstall();
            ime->reset_composition(false);
            cand_win.hide();
        }
        status_bar.refresh(config, last_fg.sensitive_window, sec_kbd.is_visible());
    }

    void post_inject_text(const std::string& utf8) {
        if (utf8.empty()) return;
        auto* payload = new std::string(utf8);
        PostMessageW(msg_hwnd, WM_APP_INJECT_TEXT, 0, reinterpret_cast<LPARAM>(payload));
    }

    bool handle_hook_key(UINT vk, bool shift, bool caps) {
        if (!config.chinese_mode) return false;

        // Refresh foreground app context & detect window switches
        ForegroundContext fg = Win32Platform::query_foreground_context();
        if (fg.hwnd && fg.hwnd != last_fg_hwnd) {
            last_fg_hwnd = fg.hwnd;
            ime->reset_composition(false);
        }
        last_fg = fg;
        ime->set_context(fg.scene, fg.sensitive_window);

        KeyActionResult res;

        // Letters A-Z (when not shifted & CapsLock off -> Chinese pinyin)
        if (vk >= 'A' && vk <= 'Z' && !shift && !caps) {
            res = ime->on_letter((char)('a' + (vk - 'A')));
        }
        // v-mode / '=' math calculator & financial uppercase input (digits & math operators while in v-mode!)
        else if (config.enable_v_mode && !ime->is_composing() && vk == VK_OEM_PLUS && !shift) {
            res = ime->on_v_mode_char('=');
        } else if (ime->is_v_mode_active() &&
                   ((vk >= '0' && vk <= '9') || vk == VK_OEM_PERIOD || vk == VK_OEM_PLUS ||
                    vk == VK_OEM_MINUS || vk == VK_OEM_2)) {
            char vc = 0;
            if (vk >= '0' && vk <= '9' && !shift) vc = (char)('0' + (vk - '0'));
            else if (vk == '8' && shift) vc = '*';
            else if (vk == '9' && shift) vc = '(';
            else if (vk == '0' && shift) vc = ')';
            else if (vk == '6' && shift) vc = '^';
            else if (vk == '5' && shift) vc = '%';
            else if (vk == VK_OEM_PLUS && shift) vc = '+';
            else if (vk == VK_OEM_MINUS && !shift) vc = '-';
            else if (vk == VK_OEM_2 && !shift) vc = '/';
            else if (vk == VK_OEM_PERIOD && !shift) vc = '.';
            if (vc) res = ime->on_v_mode_char(vc);
        }
        // Apostrophe separator when composing
        else if (vk == VK_OEM_7 && !shift && ime->is_composing()) {
            res = ime->on_letter('\'');
        }
        // Digits 1-9 when popup is visible
        else if (vk >= '1' && vk <= '9' && !shift && ime->is_popup_visible()) {
            res = ime->on_digit((int)(vk - '0'));
        }
        // Space
        else if (vk == VK_SPACE && ime->is_popup_visible()) {
            res = ime->on_space();
        }
        // Backspace
        else if (vk == VK_BACK) {
            res = ime->on_backspace();
        }
        // Enter
        else if (vk == VK_RETURN && ime->is_popup_visible()) {
            res = ime->on_enter();
        }
        // Escape
        else if (vk == VK_ESCAPE && ime->is_popup_visible()) {
            res = ime->on_escape();
        }
        // Page Prev / Next (- / = / PageUp / PageDown)
        else if ((vk == VK_OEM_MINUS || vk == VK_PRIOR) && !shift && ime->is_popup_visible()) {
            res = ime->on_page_prev();
        } else if ((vk == VK_OEM_PLUS || vk == VK_NEXT) && !shift && ime->is_popup_visible()) {
            res = ime->on_page_next();
        }
        // Up/Down: switch candidate highlight; Left/Right: mid-pinyin cursor editing!
        else if (vk == VK_UP && ime->is_popup_visible()) {
            res = ime->on_move_selection(-1);
        } else if (vk == VK_DOWN && ime->is_popup_visible()) {
            res = ime->on_move_selection(1);
        } else if (vk == VK_LEFT && ime->is_composing()) {
            res = ime->on_move_pinyin_cursor(-1);
        } else if (vk == VK_RIGHT && ime->is_composing()) {
            res = ime->on_move_pinyin_cursor(1);
        }
        // Punctuation (Chinese punctuation mapping + auto-commit when composing)
        else {
            char punct = 0;
            if (!shift) {
                switch (vk) {
                    case VK_OEM_COMMA:  punct = ','; break;
                    case VK_OEM_PERIOD: punct = '.'; break;
                    case VK_OEM_1:      punct = ';'; break;
                    case VK_OEM_7:      punct = '\''; break;
                    case VK_OEM_5:      punct = '\\'; break;
                    default: break;
                }
            } else {
                switch (vk) {
                    case '1':           punct = '!'; break;
                    case '9':           punct = '('; break;
                    case '0':           punct = ')'; break;
                    case VK_OEM_1:      punct = ':'; break;
                    case VK_OEM_2:      punct = '?'; break;
                    case VK_OEM_7:      punct = '"'; break;
                    case VK_OEM_COMMA:  punct = '<'; break;
                    case VK_OEM_PERIOD: punct = '>'; break;
                    default: break;
                }
            }
            if (punct) {
                res = ime->on_punctuation(punct);
            }
        }

        if (!res.commit_text.empty()) {
            post_inject_text(res.commit_text);
        }
        if (res.ui_changed) {
            PostMessageW(msg_hwnd, WM_APP_UPDATE_UI, 0, 0);
        }
        return res.consumed;
    }

    void update_candidate_ui() {
        auto snap = ime->snapshot();
        if (snap.active) {
            if (!anchor_locked_) {
                ForegroundContext fg = Win32Platform::query_foreground_context();
                last_fg = fg;
                locked_anchor_ = fg.caret_screen;
                anchor_locked_ = true;
            }
            cand_win.update_and_show(snap, config.theme, config.candidate_layout, locked_anchor_);
        } else {
            anchor_locked_ = false;
            cand_win.hide();
        }
        status_bar.refresh(config, last_fg.sensitive_window, sec_kbd.is_visible());
        if (workbench.is_visible()) {
            InvalidateRect(workbench.hwnd(), nullptr, FALSE);
        }
    }

    void trigger_decrypt_clipboard() {
        std::string clip = Win32Platform::read_clipboard_utf8();
        if (clip.empty()) {
            dec_popup.show_result("剪贴板为空", "请先复制一段密文后再按 Ctrl+Alt+D 解密。",
                                  false, config.theme, 5, config.secure_kbd_anti_capture);
            return;
        }
        std::string plain;
        CipherFormat fmt = CipherFormat::CompactBase64;
        if (CryptoVault::decrypt_text_auto(clip, config.session_passphrase, plain, &fmt)) {
            std::string title = (fmt == CipherFormat::ChineseStego)
                                    ? "解密成功（中文伪装密文）"
                                    : "解密成功（AES-256-GCM）";
            dec_popup.show_result(title, plain, true, config.theme,
                                  config.decrypt_popup_burn_seconds, config.secure_kbd_anti_capture);
            secure_wipe(plain);
        } else {
            dec_popup.show_result("解密失败", "未检测到有效密文，或口令不匹配。",
                                  false, config.theme, 6, config.secure_kbd_anti_capture);
        }
    }

    void handle_hotkey(HotkeyEvent ev) {
        switch (ev) {
            case HotkeyEvent::ToggleChineseEnglish:
                if (ime->is_composing()) {
                    auto r = ime->on_enter();
                    if (!r.commit_text.empty()) post_inject_text(r.commit_text);
                } else {
                    ime->reset_composition(false);
                }
                config.chinese_mode = !config.chinese_mode;
                update_candidate_ui();
                break;
            case HotkeyEvent::ToggleSecureKeyboard:
                sec_kbd.toggle_show();
                status_bar.refresh(config, last_fg.sensitive_window, sec_kbd.is_visible());
                break;
            case HotkeyEvent::ToggleCipherOutput:
                config.cipher_output_mode = !config.cipher_output_mode;
                update_candidate_ui();
                break;
            case HotkeyEvent::DecryptClipboard:
                trigger_decrypt_clipboard();
                break;
            case HotkeyEvent::EmergencyToggleHook:
                config.global_hook_enabled = !config.global_hook_enabled;
                sync_hook_state();
                workbench.refresh_all();
                break;
        }
    }

    void setup_tray() {
        nid.cbSize = sizeof(nid);
        nid.hWnd = msg_hwnd;
        nid.uID = 101;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        nid.hIcon = LoadIconW(nullptr, IDI_SHIELD);
        wcscpy_s(nid.szTip, L"密语输入法 CipherIME (右键菜单 / 双击打开工作台)");
        Shell_NotifyIconW(NIM_ADD, &nid);
    }

    void show_tray_menu() {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, ID_TRAY_WORKBENCH, L"打开工作台与习惯画像");
        AppendMenuW(menu, MF_STRING, ID_TRAY_SECKBD,    L"防窃听随机加密键盘 (Ctrl+Shift+K)");
        AppendMenuW(menu, MF_STRING | (config.cipher_output_mode ? MF_CHECKED : 0),
                    ID_TRAY_CIPHER, L"AES-256-GCM 密文上屏 (Ctrl+Alt+E)");
        AppendMenuW(menu, MF_STRING, ID_TRAY_DECRYPT,   L"一键解密剪贴板 (Ctrl+Alt+D)");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (config.global_hook_enabled ? MF_CHECKED : 0),
                    ID_TRAY_HOOK, L"启用 Windows 全局跨应用接管");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT,      L"保存习惯库并退出");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(msg_hwnd);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, msg_hwnd, nullptr);
        DestroyMenu(menu);
    }

    void shutdown() {
        hook.uninstall();
        habits.save_encrypted(vault_path);
        Shell_NotifyIconW(NIM_DELETE, &nid);
        dec_popup.destroy();
        sec_kbd.destroy();
        cand_win.destroy();
        status_bar.destroy();
        workbench.destroy();
        PostQuitMessage(0);
    }
};

AppController* g_app = nullptr;

LRESULT CALLBACK msg_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_app) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
        case WM_APP_INJECT_TEXT: {
            auto* ptr = reinterpret_cast<std::string*>(lp);
            if (ptr) {
                Win32Platform::inject_unicode_text(*ptr);
                secure_wipe(*ptr);
                delete ptr;
            }
            return 0;
        }
        case WM_APP_INJECT_VK:
            Win32Platform::inject_virtual_key((WORD)wp);
            return 0;
        case WM_APP_HOTKEY:
            g_app->handle_hotkey((HotkeyEvent)wp);
            return 0;
        case WM_APP_UPDATE_UI:
            g_app->update_candidate_ui();
            return 0;
        case WM_APP_UPDATER_EVT:
            if (g_app->ime) g_app->ime->invalidate_cache();
            g_app->lexicon.save_pack_selection(g_app->packs_cfg_path);
            g_app->workbench.refresh_all();
            return 0;
        case WM_TIMER:
            if (wp == kAutoSaveTimer) {
                if (g_app->habits.is_dirty()) {
                    g_app->habits.save_encrypted(g_app->vault_path);
                }
            } else if (wp == kFocusPollTimer) {
                ForegroundContext fg = Win32Platform::query_foreground_context();
                if (fg.sensitive_window != g_app->last_fg.sensitive_window) {
                    g_app->last_fg = fg;
                    g_app->status_bar.refresh(g_app->config, fg.sensitive_window, g_app->sec_kbd.is_visible());
                }
            } else if (wp == kUpdateTimer) {
                if (g_app->config.auto_update_lexicon && g_app->updater) {
                    auto ust = g_app->updater->status();
                    int64_t now_s = (int64_t)std::time(nullptr);
                    if (!ust.busy && now_s - ust.last_check_ts >= (int64_t)g_app->config.update_interval_hours * 3600) {
                        g_app->updater->check_async();
                    }
                }
            }
            return 0;
        case WM_APP_TRAY:
            if (lp == WM_RBUTTONUP) g_app->show_tray_menu();
            else if (lp == WM_LBUTTONDBLCLK) g_app->workbench.show_and_focus();
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case ID_TRAY_WORKBENCH: g_app->workbench.show_and_focus(); break;
                case ID_TRAY_SECKBD:    g_app->handle_hotkey(HotkeyEvent::ToggleSecureKeyboard); break;
                case ID_TRAY_CIPHER:    g_app->handle_hotkey(HotkeyEvent::ToggleCipherOutput); break;
                case ID_TRAY_DECRYPT:   g_app->trigger_decrypt_clipboard(); break;
                case ID_TRAY_HOOK:      g_app->handle_hotkey(HotkeyEvent::EmergencyToggleHook); break;
                case ID_TRAY_EXIT:      g_app->shutdown(); break;
            }
            return 0;
        case WM_QUERYENDSESSION:
            g_app->habits.save_encrypted(g_app->vault_path);
            return TRUE;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, LPWSTR cmdline, int) {
    bool preview_capture = (cmdline && wcsstr(cmdline, L"--capture-preview") != nullptr);

    // Single-instance guard (skip when capturing preview screenshots)
    HANDLE hMutex = nullptr;
    if (!preview_capture) {
        hMutex = CreateMutexW(nullptr, TRUE, L"Local\\CipherIME_SingleInstance_Mutex");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (HWND existing = FindWindowW(L"CipherIME_ModernWorkbench", nullptr)) {
                ShowWindow(existing, SW_RESTORE);
                SetForegroundWindow(existing);
            }
            return 0;
        }
    }

    Win32Platform::enable_dpi_awareness();

    Gdiplus::GdiplusStartupInput gdip_in;
    ULONG_PTR gdip_tok = 0;
    Gdiplus::GdiplusStartup(&gdip_tok, &gdip_in, nullptr);

    AppController app;
    g_app = &app;
    app.hinst = hinst;

    // 1. Discover & load modular profession lexicon databases (data/packs/*.cimedb)
    std::wstring packs_dir = resolve_data_path(L"packs");
    app.packs_cfg_path = resolve_data_path(L"enabled_packs.txt");
    if (!app.lexicon.discover_packs(packs_dir)) {
        // Fallback to single lexicon.bin if packs dir missing
        std::wstring lex_path = resolve_data_path(L"lexicon.bin");
        if (!app.lexicon.load(lex_path)) {
            MessageBoxW(nullptr,
                        L"未找到切词数据库 data\\packs\\daily.cimedb，请先运行 build.ps1 编译词库。",
                        L"密语输入法 CipherIME", MB_ICONERROR | MB_OK);
            Gdiplus::GdiplusShutdown(gdip_tok);
            return 1;
        }
    } else {
        app.lexicon.load_pack_selection(app.packs_cfg_path);
    }

    // 2. Load DPAPI-encrypted user habit vault
    app.vault_path = resolve_data_path(L"user_habits.cime");
    app.habits.load_encrypted(app.vault_path);

    // 3. Create core IME Engine & Background Lexicon Updater
    app.ime = std::make_unique<IMEEngine>(app.lexicon, app.habits, app.config);
    app.updater = std::make_unique<LexiconUpdater>(app.lexicon, resolve_data_path(L""), packs_dir);
    app.updater->set_manifest_url(app.config.lexicon_manifest_url);

    // 4. Hidden controller window for safe async SendInput + Tray icon
    WNDCLASSEXW mwc{};
    mwc.cbSize = sizeof(mwc);
    mwc.lpfnWndProc = msg_wnd_proc;
    mwc.hInstance = hinst;
    mwc.lpszClassName = L"CipherIME_Controller";
    RegisterClassExW(&mwc);
    app.msg_hwnd = CreateWindowExW(0, mwc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hinst, nullptr);
    app.setup_tray();

    // 5. Create Floating UI Windows (Candidate Bar, Status Capsule, Secure Keyboard, Decrypt Popup, Workbench)
    CandidateWindow::Callbacks ccb;
    ccb.on_click_candidate = [&](int idx) {
        auto r = app.ime->on_select_page_index(idx);
        if (!r.commit_text.empty()) app.post_inject_text(r.commit_text);
        app.update_candidate_ui();
    };
    ccb.on_prev_page = [&]() { app.ime->on_page_prev(); app.update_candidate_ui(); };
    ccb.on_next_page = [&]() { app.ime->on_page_next(); app.update_candidate_ui(); };
    app.cand_win.create(hinst, std::move(ccb));

    app.status_bar.create(hinst, app.config, [&](StatusBtnId bid) {
        switch (bid) {
            case StatusBtnId::ToggleCnEn:      app.handle_hotkey(HotkeyEvent::ToggleChineseEnglish); break;
            case StatusBtnId::TogglePunct:     app.config.cn_punctuation = !app.config.cn_punctuation; app.update_candidate_ui(); break;
            case StatusBtnId::ToggleCipher:    app.handle_hotkey(HotkeyEvent::ToggleCipherOutput); break;
            case StatusBtnId::ToggleZeroTrace: app.config.zero_trace_mode = !app.config.zero_trace_mode; app.update_candidate_ui(); break;
            case StatusBtnId::OpenSecureKbd:   app.handle_hotkey(HotkeyEvent::ToggleSecureKeyboard); break;
            case StatusBtnId::DecryptClip:     app.trigger_decrypt_clipboard(); break;
            case StatusBtnId::OpenWorkbench:   app.workbench.show_and_focus(); break;
            default: break;
        }
    });

    SecureKeyboardWindow::Callbacks skcb;
    skcb.on_inject_text = [&](const std::string& txt) { app.post_inject_text(txt); };
    skcb.on_inject_vk = [&](WORD vk) { PostMessageW(app.msg_hwnd, WM_APP_INJECT_VK, vk, 0); };
    skcb.on_state_changed = [&]() { app.status_bar.refresh(app.config, app.last_fg.sensitive_window, app.sec_kbd.is_visible()); };
    app.sec_kbd.create(hinst, app.config, std::move(skcb));

    app.dec_popup.create(hinst);

    WorkbenchWindow::Callbacks wbcb;
    wbcb.on_config_changed = [&]() {
        app.sync_hook_state();
        app.sec_kbd.refresh_theme();
        app.update_candidate_ui();
    };
    wbcb.on_toggle_secure_kbd = [&]() { app.handle_hotkey(HotkeyEvent::ToggleSecureKeyboard); };
    wbcb.on_decrypt_clipboard = [&]() { app.trigger_decrypt_clipboard(); };
    wbcb.on_save_vault = [&]() { app.habits.save_encrypted(app.vault_path); };
    wbcb.on_packs_changed = [&]() {
        app.lexicon.save_pack_selection(app.packs_cfg_path);
        app.ime->reset_composition(false);
    };
    wbcb.on_minimize_to_tray = [&]() {};
    app.updater->set_on_status_changed([&]() {
        if (app.msg_hwnd) PostMessageW(app.msg_hwnd, WM_APP_UPDATER_EVT, 0, 0);
    });
    app.workbench.create(hinst, app.config, app.lexicon, app.habits, *app.ime, *app.updater, std::move(wbcb));
    app.workbench.show_and_focus();

    // Optional automated visual self-check mode (--capture-preview)
    if (preview_capture) {
        auto save_hwnd_png = [](HWND hw, const std::wstring& path) {
            UpdateWindow(hw);
            RECT rc{};
            GetClientRect(hw, &rc);
            int w = rc.right - rc.left, h = rc.bottom - rc.top;
            if (w <= 0 || h <= 0) return;
            HDC sdc = GetDC(hw);
            HDC mdc = CreateCompatibleDC(sdc);
            HBITMAP bmp = CreateCompatibleBitmap(sdc, w, h);
            HGDIOBJ old = SelectObject(mdc, bmp);
            if (!PrintWindow(hw, mdc, PW_CLIENTONLY | 0x00000002u)) {
                SendMessageW(hw, WM_PRINTCLIENT, (WPARAM)mdc, PRF_CLIENT);
            } else {
                // Also render WM_PRINTCLIENT for popup windows without child edits
                if (GetWindow(hw, GW_CHILD) == nullptr) {
                    SendMessageW(hw, WM_PRINTCLIENT, (WPARAM)mdc, PRF_CLIENT);
                }
            }
            Gdiplus::Bitmap gbmp(bmp, nullptr);
            CLSID png_clsid{};
            UINT num = 0, sz = 0;
            Gdiplus::GetImageEncodersSize(&num, &sz);
            if (sz > 0) {
                std::vector<uint8_t> buf(sz);
                auto* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
                Gdiplus::GetImageEncoders(num, sz, info);
                for (UINT i = 0; i < num; ++i) {
                    if (wcscmp(info[i].MimeType, L"image/png") == 0) { png_clsid = info[i].Clsid; break; }
                }
                gbmp.Save(path.c_str(), &png_clsid, nullptr);
            }
            SelectObject(mdc, old);
            DeleteObject(bmp);
            DeleteDC(mdc);
            ReleaseDC(hw, sdc);
        };

        std::wstring pdir = get_exe_dir() + L"\\build\\preview";
        CreateDirectoryW((get_exe_dir() + L"\\build").c_str(), nullptr);
        CreateDirectoryW(pdir.c_str(), nullptr);

        app.config.secure_kbd_anti_capture = false;
        // Let DWM finish first frame before capturing tab 0
        Sleep(120);
        app.workbench.switch_tab(0);
        SendMessageW(app.workbench.hwnd(), WM_PAINT, 0, 0);
        save_hwnd_png(app.workbench.hwnd(), pdir + L"\\1_profile.png");
        app.workbench.switch_tab(1);
        save_hwnd_png(app.workbench.hwnd(), pdir + L"\\2_security.png");
        app.workbench.switch_tab(2);
        save_hwnd_png(app.workbench.hwnd(), pdir + L"\\3_input.png");
        app.workbench.switch_tab(5);
        save_hwnd_png(app.workbench.hwnd(), pdir + L"\\4_packs.png");
        app.workbench.switch_tab(6);
        save_hwnd_png(app.workbench.hwnd(), pdir + L"\\5_smart.png");

        save_hwnd_png(app.status_bar.hwnd(), pdir + L"\\4_status_bar.png");

        for (char c : std::string("woxiangqu")) app.ime->on_letter(c);
        app.cand_win.update_and_show(app.ime->snapshot(), app.config.theme, app.config.candidate_layout, POINT{120, 120});
        save_hwnd_png(app.cand_win.hwnd(), pdir + L"\\5_candidate_bar.png");

        // Also capture post-commit association popup right after committing "我想去"
        app.config.post_commit_popup = true;
        app.ime->on_space();
        app.cand_win.update_and_show(app.ime->snapshot(), app.config.theme, app.config.candidate_layout, POINT{120, 220});
        save_hwnd_png(app.cand_win.hwnd(), pdir + L"\\5b_assoc_bar.png");
        app.config.post_commit_popup = false;
        app.ime->reset_composition(true);

        app.sec_kbd.show(true);
        save_hwnd_png(app.sec_kbd.hwnd(), pdir + L"\\6_secure_keyboard.png");

        // Also capture dark theme preview
        app.config.theme = ThemeId::MidnightDark;
        app.workbench.switch_tab(0);
        app.workbench.refresh_all();
        save_hwnd_png(app.workbench.hwnd(), pdir + L"\\7_home_dark.png");

        app.shutdown();
        Gdiplus::GdiplusShutdown(gdip_tok);
        return 0;
    }

    // 6. Activate Global Windows Keyboard Hook, Periodic Auto-Save & Background Lexicon Auto-Update
    app.sync_hook_state();
    SetTimer(app.msg_hwnd, kAutoSaveTimer, 20000, nullptr);
    SetTimer(app.msg_hwnd, kFocusPollTimer, 800, nullptr);
    SetTimer(app.msg_hwnd, kUpdateTimer, 300000, nullptr); // Check update schedule every 5 min
    if (app.config.auto_update_lexicon) {
        auto ust = app.updater->status();
        int64_t now_s = (int64_t)std::time(nullptr);
        if (now_s - ust.last_check_ts >= (int64_t)app.config.update_interval_hours * 3600) {
            app.updater->check_async();
        }
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Gdiplus::GdiplusShutdown(gdip_tok);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
