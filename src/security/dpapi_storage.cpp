#include "security/dpapi_storage.hpp"
#include "security/crypto_vault.hpp"
#include "common/utf_utils.hpp"
#include <dpapi.h>
#include <algorithm>
#include <cstring>
#include <cwctype>

namespace cime {

namespace {

const uint8_t kVaultMagic[8] = {'C', 'I', 'M', 'E', 'V', 'L', 'T', '1'};
const uint8_t kBackupMagic[8] = {'C', 'I', 'M', 'E', 'B', 'A', 'K', '1'};
const uint8_t kEntropy[] = "CipherIME-DPAPI-HabitVault-Entropy-v1";

bool write_atomic(const std::wstring& path, const uint8_t* data, size_t len) {
    std::wstring tmp = path + L".tmp";
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(hf, data, (DWORD)len, &written, nullptr);
    FlushFileBuffers(hf);
    CloseHandle(hf);
    if (!ok || written != len) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool read_all(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart <= 0 || fsz.QuadPart > 64 * 1024 * 1024) {
        CloseHandle(hf);
        return false;
    }
    out.resize((size_t)fsz.QuadPart);
    DWORD rd = 0;
    BOOL ok = ReadFile(hf, out.data(), (DWORD)out.size(), &rd, nullptr);
    CloseHandle(hf);
    return ok && rd == out.size();
}

} // namespace

bool SecurityGuard::save_dpapi_file(const std::wstring& path, const std::vector<uint8_t>& plaintext) {
    DATA_BLOB in_blob{};
    in_blob.pbData = const_cast<BYTE*>(plaintext.data());
    in_blob.cbData = (DWORD)plaintext.size();

    DATA_BLOB ent_blob{};
    ent_blob.pbData = const_cast<BYTE*>(kEntropy);
    ent_blob.cbData = (DWORD)(sizeof(kEntropy) - 1);

    DATA_BLOB out_blob{};
    if (!CryptProtectData(&in_blob, L"CipherIME Encrypted User Habit Vault",
                          &ent_blob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        return false;
    }

    std::vector<uint8_t> file_buf(sizeof(kVaultMagic) + out_blob.cbData);
    std::memcpy(file_buf.data(), kVaultMagic, sizeof(kVaultMagic));
    std::memcpy(file_buf.data() + sizeof(kVaultMagic), out_blob.pbData, out_blob.cbData);
    LocalFree(out_blob.pbData);

    return write_atomic(path, file_buf.data(), file_buf.size());
}

bool SecurityGuard::load_dpapi_file(const std::wstring& path, std::vector<uint8_t>& out_plaintext) {
    std::vector<uint8_t> file_buf;
    if (!read_all(path, file_buf)) return false;
    if (file_buf.size() <= sizeof(kVaultMagic) ||
        std::memcmp(file_buf.data(), kVaultMagic, sizeof(kVaultMagic)) != 0) {
        return false;
    }

    DATA_BLOB in_blob{};
    in_blob.pbData = file_buf.data() + sizeof(kVaultMagic);
    in_blob.cbData = (DWORD)(file_buf.size() - sizeof(kVaultMagic));

    DATA_BLOB ent_blob{};
    ent_blob.pbData = const_cast<BYTE*>(kEntropy);
    ent_blob.cbData = (DWORD)(sizeof(kEntropy) - 1);

    DATA_BLOB out_blob{};
    if (!CryptUnprotectData(&in_blob, nullptr, &ent_blob, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        return false;
    }

    out_plaintext.assign(out_blob.pbData, out_blob.pbData + out_blob.cbData);
    SecureZeroMemory(out_blob.pbData, out_blob.cbData);
    LocalFree(out_blob.pbData);
    return true;
}

bool SecurityGuard::export_encrypted_backup(const std::wstring& path,
                                            const std::vector<uint8_t>& plaintext,
                                            const std::string& passphrase) {
    std::vector<uint8_t> cipher;
    if (!CryptoVault::encrypt_bytes(plaintext.data(), plaintext.size(), passphrase, cipher))
        return false;
    std::vector<uint8_t> file_buf(sizeof(kBackupMagic) + cipher.size());
    std::memcpy(file_buf.data(), kBackupMagic, sizeof(kBackupMagic));
    std::memcpy(file_buf.data() + sizeof(kBackupMagic), cipher.data(), cipher.size());
    return write_atomic(path, file_buf.data(), file_buf.size());
}

bool SecurityGuard::import_encrypted_backup(const std::wstring& path,
                                            const std::string& passphrase,
                                            std::vector<uint8_t>& out_plaintext) {
    std::vector<uint8_t> file_buf;
    if (!read_all(path, file_buf)) return false;
    if (file_buf.size() <= sizeof(kBackupMagic) ||
        std::memcmp(file_buf.data(), kBackupMagic, sizeof(kBackupMagic)) != 0) {
        return false;
    }
    return CryptoVault::decrypt_bytes(file_buf.data() + sizeof(kBackupMagic),
                                      file_buf.size() - sizeof(kBackupMagic),
                                      passphrase, out_plaintext);
}

bool SecurityGuard::apply_anti_capture(HWND hwnd, bool enable) {
    if (!hwnd) return false;
    // WDA_EXCLUDEFROMCAPTURE = 0x00000011 (Windows 10 2004+ & Windows 11)
    constexpr DWORD kExcludeFromCapture = 0x00000011;
    constexpr DWORD kMonitor = 0x00000001;
    if (!enable) {
        return SetWindowDisplayAffinity(hwnd, WDA_NONE) != FALSE;
    }
    if (SetWindowDisplayAffinity(hwnd, kExcludeFromCapture) != FALSE) return true;
    return SetWindowDisplayAffinity(hwnd, kMonitor) != FALSE;
}

bool SecurityGuard::is_sensitive_window(const std::wstring& title, const std::wstring& process_name) {
    auto lower = [](std::wstring s) {
        for (auto& ch : s) ch = (wchar_t)towlower(ch);
        return s;
    };
    std::wstring tl = lower(title);
    std::wstring pl = lower(process_name);

    static const wchar_t* kSensitiveProcs[] = {
        L"keepass", L"bitwarden", L"1password", L"enpass", L"lastpass", L"credentialuibroker"
    };
    for (auto* p : kSensitiveProcs) {
        if (pl.find(p) != std::wstring::npos) return true;
    }

    static const wchar_t* kSensitiveKeywords[] = {
        L"密码", L"支付", L"网银", L"银行", L"口令", L"登录密码", L"password", L"sign in", L"log in",
        L"vault", L"keychain", L"authenticator", L"banking", L"wallet"
    };
    for (auto* kw : kSensitiveKeywords) {
        if (tl.find(kw) != std::wstring::npos) return true;
    }
    return false;
}

} // namespace cime
