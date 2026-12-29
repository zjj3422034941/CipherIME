#include "platform_win/win32_platform.hpp"
#include "security/dpapi_storage.hpp"
#include "common/utf_utils.hpp"
#include <dwmapi.h>
#include <psapi.h>
#include <algorithm>
#include <cwctype>
#include <vector>

namespace cime {

void Win32Platform::enable_dpi_awareness() {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        using Fn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(u32, "SetProcessDpiAwarenessContext")));
        if (fn) {
            fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            return;
        }
    }
    SetProcessDPIAware();
}

float Win32Platform::get_window_dpi_scale(HWND hwnd) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32 && hwnd) {
        using Fn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(u32, "GetDpiForWindow")));
        if (fn) {
            UINT dpi = fn(hwnd);
            if (dpi >= 96) return (float)dpi / 96.0f;
        }
    }
    HDC dc = GetDC(hwnd);
    int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(hwnd, dc);
    return (float)dpi / 96.0f;
}

void Win32Platform::apply_modern_chrome(HWND hwnd, bool dark_mode, bool rounded, COLORREF border_color) {
    if (!hwnd) return;
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20
    BOOL dm = dark_mode ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &dm, sizeof(dm));

    // DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2, DWMWCP_DONOTROUND = 1
    DWORD corner = rounded ? 2 : 1;
    DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));

    // DWMWA_BORDER_COLOR = 34
    if (border_color != 0xFFFFFFFF) {
        DwmSetWindowAttribute(hwnd, 34, &border_color, sizeof(border_color));
    }
}

SceneType Win32Platform::classify_process_scene(const std::wstring& proc_name) {
    std::wstring low = proc_name;
    for (auto& c : low) c = (wchar_t)towlower(c);

    static const wchar_t* kCoding[] = {
        L"code.exe", L"cursor.exe", L"devenv.exe", L"idea64.exe", L"clion64.exe",
        L"pycharm64.exe", L"goland64.exe", L"webstorm64.exe", L"windowsterminal.exe",
        L"wt.exe", L"powershell.exe", L"pwsh.exe", L"cmd.exe", L"sublime_text.exe", L"nvim.exe"
    };
    for (auto* p : kCoding) if (low == p) return SceneType::Coding;

    static const wchar_t* kChat[] = {
        L"wechat.exe", L"weixin.exe", L"qq.exe", L"tim.exe", L"dingtalk.exe",
        L"feishu.exe", L"lark.exe", L"telegram.exe", L"slack.exe", L"discord.exe", L"teams.exe"
    };
    for (auto* p : kChat) if (low == p) return SceneType::Chat;

    static const wchar_t* kOffice[] = {
        L"winword.exe", L"excel.exe", L"powerpnt.exe", L"wps.exe", L"et.exe",
        L"wpp.exe", L"notion.exe", L"obsidian.exe", L"typora.exe", L"notepad.exe", L"wordpad.exe"
    };
    for (auto* p : kOffice) if (low == p) return SceneType::Office;

    static const wchar_t* kBrowser[] = {
        L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe"
    };
    for (auto* p : kBrowser) if (low == p) return SceneType::Browser;

    return SceneType::General;
}

ForegroundContext Win32Platform::query_foreground_context() {
    ForegroundContext ctx;
    ctx.hwnd = GetForegroundWindow();
    if (!ctx.hwnd) return ctx;

    DWORD tid = GetWindowThreadProcessId(ctx.hwnd, &ctx.pid);

    wchar_t title_buf[512] = {};
    GetWindowTextW(ctx.hwnd, title_buf, 511);
    ctx.window_title = title_buf;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ctx.pid);
    if (hProc) {
        wchar_t path_buf[MAX_PATH] = {};
        DWORD sz = MAX_PATH;
        if (QueryFullProcessImageNameW(hProc, 0, path_buf, &sz)) {
            std::wstring full(path_buf, sz);
            auto pos = full.find_last_of(L"\\/");
            ctx.process_name = (pos == std::wstring::npos) ? full : full.substr(pos + 1);
        }
        CloseHandle(hProc);
    }

    ctx.scene = classify_process_scene(ctx.process_name);
    ctx.sensitive_window = SecurityGuard::is_sensitive_window(ctx.window_title, ctx.process_name);

    // 1. Try Win32 GUIThreadInfo caret tracking
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    if (tid && GetGUIThreadInfo(tid, &gti) && gti.hwndCaret) {
        RECT r = gti.rcCaret;
        if (r.right > r.left || r.bottom > r.top) {
            POINT pt{r.left, r.bottom + 6};
            if (ClientToScreen(gti.hwndCaret, &pt)) {
                ctx.caret_screen = pt;
                ctx.caret_valid = true;
            }
        }
    }

    // 2. Fallback for custom-rendered apps (Chrome, WeChat, VS Code)
    if (!ctx.caret_valid) {
        RECT wr{};
        POINT cursor{};
        GetCursorPos(&cursor);
        if (GetWindowRect(ctx.hwnd, &wr)) {
            if (PtInRect(&wr, cursor)) {
                ctx.caret_screen = {cursor.x + 12, cursor.y + 24};
            } else {
                ctx.caret_screen = {wr.left + (wr.right - wr.left) / 2 - 140, wr.bottom - 130};
            }
            ctx.caret_valid = true;
        } else {
            ctx.caret_screen = {cursor.x + 12, cursor.y + 24};
            ctx.caret_valid = true;
        }
    }

    return ctx;
}

POINT Win32Platform::clamp_popup_to_monitor(POINT desired, int width, int height) {
    HMONITOR mon = MonitorFromPoint(desired, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return desired;

    RECT wa = mi.rcWork;
    POINT out = desired;
    if (out.x + width > wa.right - 8) out.x = wa.right - width - 8;
    if (out.x < wa.left + 8) out.x = wa.left + 8;
    if (out.y + height > wa.bottom - 8) {
        // Flip above caret if near bottom edge
        out.y = desired.y - height - 34;
        if (out.y < wa.top + 8) out.y = wa.bottom - height - 8;
    }
    if (out.y < wa.top + 8) out.y = wa.top + 8;
    return out;
}

bool Win32Platform::inject_unicode_text(const std::string& utf8_text) {
    if (utf8_text.empty()) return true;
    std::wstring wide = utf8_to_wide(utf8_text);
    if (wide.empty()) return false;

    std::vector<INPUT> inputs;
    inputs.reserve(wide.size() * 2);
    for (wchar_t wc : wide) {
        INPUT dn{};
        dn.type = INPUT_KEYBOARD;
        dn.ki.wScan = wc;
        dn.ki.dwFlags = KEYEVENTF_UNICODE;
        dn.ki.dwExtraInfo = kCipherImeInjectMagic;
        inputs.push_back(dn);

        INPUT up = dn;
        up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        inputs.push_back(up);
    }

    // Send in reasonable chunks so long ciphertexts inject smoothly
    constexpr size_t kChunk = 128;
    for (size_t i = 0; i < inputs.size(); i += kChunk) {
        UINT n = (UINT)std::min(kChunk, inputs.size() - i);
        if (SendInput(n, inputs.data() + i, sizeof(INPUT)) == 0) return false;
    }
    return true;
}

bool Win32Platform::inject_virtual_key(WORD vk) {
    INPUT ins[2]{};
    ins[0].type = INPUT_KEYBOARD;
    ins[0].ki.wVk = vk;
    ins[0].ki.dwExtraInfo = kCipherImeInjectMagic;

    ins[1].type = INPUT_KEYBOARD;
    ins[1].ki.wVk = vk;
    ins[1].ki.dwFlags = KEYEVENTF_KEYUP;
    ins[1].ki.dwExtraInfo = kCipherImeInjectMagic;

    return SendInput(2, ins, sizeof(INPUT)) == 2;
}

std::string Win32Platform::read_clipboard_utf8() {
    if (!OpenClipboard(nullptr)) return {};
    std::string result;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (ptr) {
            result = wide_to_utf8(ptr);
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return result;
}

bool Win32Platform::write_clipboard_utf8(const std::string& utf8_text) {
    std::wstring wide = utf8_to_wide(utf8_text);
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        CloseClipboard();
        return false;
    }
    void* ptr = GlobalLock(hMem);
    if (ptr) {
        memcpy(ptr, wide.c_str(), bytes);
        GlobalUnlock(hMem);
        SetClipboardData(CF_UNICODETEXT, hMem);
    }
    CloseClipboard();
    return true;
}

double Win32Platform::current_memory_mb() {
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return (double)pmc.WorkingSetSize / (1024.0 * 1024.0);
    }
    return 0.0;
}

} // namespace cime
