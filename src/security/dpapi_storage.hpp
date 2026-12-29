#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace cime {

class SecurityGuard {
public:
    // Save sensitive data encrypted at rest via Windows DPAPI (bound to current Windows user)
    static bool save_dpapi_file(const std::wstring& path, const std::vector<uint8_t>& plaintext);
    static bool load_dpapi_file(const std::wstring& path, std::vector<uint8_t>& out_plaintext);

    // Cross-device portable encrypted backup (.cimebak) using AES-256-GCM + passphrase
    static bool export_encrypted_backup(const std::wstring& path,
                                        const std::vector<uint8_t>& plaintext,
                                        const std::string& passphrase);
    static bool import_encrypted_backup(const std::wstring& path,
                                        const std::string& passphrase,
                                        std::vector<uint8_t>& out_plaintext);

    // Protect sensitive windows (Secure Virtual Keyboard, Decrypt Popup) from screenshots/recordings
    static bool apply_anti_capture(HWND hwnd, bool enable);

    // Heuristic check for password / banking / vault windows to auto-engage Zero-Trace Privacy Mode
    static bool is_sensitive_window(const std::wstring& title, const std::wstring& process_name);
};

} // namespace cime
