#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include "common/config.hpp"

namespace cime {

constexpr ULONG_PTR kCipherImeInjectMagic = 0x43494D45ULL; // "CIME"

struct ForegroundContext {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring process_name;
    std::wstring window_title;
    SceneType scene = SceneType::General;
    bool sensitive_window = false;
    POINT caret_screen{0, 0};
    bool caret_valid = false;
};

class Win32Platform {
public:
    static void enable_dpi_awareness();
    static float get_window_dpi_scale(HWND hwnd);

    // Apply Windows 11 rounded corners + dark/light immersive titlebar + crisp border
    static void apply_modern_chrome(HWND hwnd, bool dark_mode, bool rounded = true, COLORREF border_color = 0xFFFFFFFF);

    // Query foreground app process, scene classification, sensitive window guard, and caret screen position
    static ForegroundContext query_foreground_context();
    static SceneType classify_process_scene(const std::wstring& proc_name);

    // Compute a safe on-screen position for a popup near anchor point without clipping monitor bounds
    static POINT clamp_popup_to_monitor(POINT desired, int width, int height);

    // Inject UTF-8 text into active Windows app via SendInput (KEYEVENTF_UNICODE) without touching clipboard
    static bool inject_unicode_text(const std::string& utf8_text);
    static bool inject_virtual_key(WORD vk);

    // Clipboard helpers for Ctrl+Alt+D decrypt popup
    static std::string read_clipboard_utf8();
    static bool write_clipboard_utf8(const std::string& utf8_text);

    // Query current process working set RAM in MB (for live telemetry!)
    static double current_memory_mb();
};

} // namespace cime
