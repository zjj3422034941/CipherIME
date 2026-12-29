#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>
#include <cstring>

namespace cime {

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out((size_t)len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), len);
    return out;
}

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), out.data(), len, nullptr, nullptr);
    return out;
}

// Count UTF-8 codepoints (e.g., Chinese characters)
inline size_t utf8_char_count(const std::string& s) {
    size_t cnt = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++cnt;
    }
    return cnt;
}

// Split UTF-8 string into individual UTF-8 character strings
inline std::vector<std::string> utf8_split_chars(const std::string& s) {
    std::vector<std::string> res;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        size_t len = 1;
        if ((c & 0x80) == 0x00) len = 1;
        else if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > s.size()) len = s.size() - i;
        res.push_back(s.substr(i, len));
        i += len;
    }
    return res;
}

// Securely zero a std::string's internal buffer before clearing
inline void secure_wipe(std::string& s) {
    if (!s.empty()) {
        SecureZeroMemory(s.data(), s.size());
        s.clear();
    }
}

inline void secure_wipe(std::vector<uint8_t>& v) {
    if (!v.empty()) {
        SecureZeroMemory(v.data(), v.size());
        v.clear();
    }
}

inline std::wstring get_exe_dir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf, len);
    auto pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

inline std::wstring resolve_data_path(const std::wstring& filename) {
    std::wstring dir = get_exe_dir();
    std::wstring p1 = dir + L"\\data\\" + filename;
    if (GetFileAttributesW(p1.c_str()) != INVALID_FILE_ATTRIBUTES) return p1;
    // Also check parent directory (e.g. when running tests from tests/ or build/)
    auto pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos) {
        std::wstring p2 = dir.substr(0, pos) + L"\\data\\" + filename;
        if (GetFileAttributesW(p2.c_str()) != INVALID_FILE_ATTRIBUTES) return p2;
    }
    CreateDirectoryW((dir + L"\\data").c_str(), nullptr);
    return p1;
}

} // namespace cime
