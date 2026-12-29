#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "common/config.hpp"

namespace cime {

class CryptoVault {
public:
    // Cryptographically secure random bytes via Windows CNG (BCryptGenRandom)
    static bool csprng_bytes(uint8_t* out, size_t len);
    static uint32_t csprng_u32(uint32_t bound_exclusive);

    // Unbiased Fisher-Yates shuffle using CSPRNG
    template <typename T>
    static void csprng_shuffle(std::vector<T>& items) {
        if (items.size() <= 1) return;
        for (size_t i = items.size() - 1; i > 0; --i) {
            uint32_t j = csprng_u32((uint32_t)(i + 1));
            std::swap(items[i], items[j]);
        }
    }

    // Raw authenticated encryption: PBKDF2-HMAC-SHA256 (100k) + AES-256-GCM
    // Output blob format: [16B salt][12B nonce][16B auth_tag][ciphertext...]
    static bool encrypt_bytes(const uint8_t* plain, size_t plain_len,
                              const std::string& passphrase,
                              std::vector<uint8_t>& out_blob);

    static bool decrypt_bytes(const uint8_t* blob, size_t blob_len,
                              const std::string& passphrase,
                              std::vector<uint8_t>& out_plain);

    // High-level text encryption for IME Cipher-Input mode
    static bool encrypt_text(const std::string& utf8_plain,
                             const std::string& passphrase,
                             CipherFormat format,
                             std::string& out_cipher_text);

    // Auto-detects 【密文1:...】 or 「中文隐写...」 (even embedded inside chat text) and decrypts
    static bool decrypt_text_auto(const std::string& input_utf8,
                                  const std::string& passphrase,
                                  std::string& out_plain_utf8,
                                  CipherFormat* detected_format = nullptr);

    static bool looks_like_ciphertext(const std::string& input_utf8);

    // URL-safe Base64 & Chinese Steganography helpers
    static std::string base64url_encode(const uint8_t* data, size_t len);
    static bool base64url_decode(const std::string& b64, std::vector<uint8_t>& out);

    static std::string chinese_stego_encode(const uint8_t* data, size_t len);
    static bool chinese_stego_decode(const std::string& utf8_chars, std::vector<uint8_t>& out);
};

} // namespace cime
