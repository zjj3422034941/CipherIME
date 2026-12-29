#include "security/crypto_vault.hpp"
#include "common/utf_utils.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <cstring>
#include <unordered_map>

namespace cime {

namespace {

constexpr size_t SALT_LEN  = 16;
constexpr size_t NONCE_LEN = 12;
constexpr size_t TAG_LEN   = 16;
constexpr size_t KEY_LEN   = 32;
constexpr ULONGLONG PBKDF2_ITERS = 100000;

bool derive_key_pbkdf2(const std::string& passphrase,
                       const uint8_t* salt,
                       uint8_t key_out[KEY_LEN]) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
        return false;

    NTSTATUS st = BCryptDeriveKeyPBKDF2(
        hAlg,
        (PUCHAR)passphrase.data(), (ULONG)passphrase.size(),
        (PUCHAR)salt, (ULONG)SALT_LEN,
        PBKDF2_ITERS,
        (PUCHAR)key_out, (ULONG)KEY_LEN,
        0);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return st == 0;
}

// 256 completely distinct, natural-looking common Chinese characters for lossless byte-to-Hanzi steganography
const std::vector<std::string>& stego_table() {
    static const std::vector<std::string> tbl = [] {
        const char* raw =
            "春风花草云山水月星辰日夜晴雨雪霜雾露雷电虹霞光影明暗清朗微澜"
            "青山绿柳红梅翠竹松柏梧桐桃李杏梨荷莲菊兰桂枫杨榆槐桑茶稻麦禾"
            "飞鸟游鱼鸣蝉舞蝶鸿雁白鹭苍鹰画眉黄鹂杜鹃锦鲤灵鹿玉兔骏马祥龙"
            "琴棋书画诗词歌赋笔墨纸砚卷轴印章玉佩金樽银灯铜镜瓷瓶锦缎丝绸"
            "亭台楼阁轩榭廊桥庭院园林小径石阶竹篱柴门窗棂朱扉青瓦白墙画栋"
            "东海西湖指南北辰江河湖海溪涧泉瀑波涛涟漪沧溟烟波浩渺澄澈碧空"
            "晨曦暮霭朝露夕阳寒暑春秋岁序流年时光须臾刹那永恒悠远宁静安然"
            "仁义礼智信诚谦和雅正宽厚明德致远淡泊宁静志存高远海纳百川润物"
            "思念归途远行寻梦听风观海赏月品茗煮茶读书习字漫步登高望远抒怀"
            "欢喜欣慰愉悦舒畅从容坦荡自在逍遥安康顺遂吉祥如意美满团圆丰盈";
        std::vector<std::string> chars = utf8_split_chars(raw);
        std::vector<std::string> unique;
        std::unordered_map<std::string, bool> seen;
        for (const auto& c : chars) {
            if (!seen[c]) {
                seen[c] = true;
                unique.push_back(c);
                if (unique.size() == 256) break;
            }
        }
        return unique;
    }();
    return tbl;
}

const std::unordered_map<std::string, uint8_t>& stego_reverse_table() {
    static const std::unordered_map<std::string, uint8_t> rev = [] {
        std::unordered_map<std::string, uint8_t> m;
        const auto& tbl = stego_table();
        for (size_t i = 0; i < tbl.size() && i < 256; ++i) {
            m[tbl[i]] = (uint8_t)i;
        }
        return m;
    }();
    return rev;
}

} // namespace

bool CryptoVault::csprng_bytes(uint8_t* out, size_t len) {
    if (len == 0) return true;
    return BCryptGenRandom(nullptr, out, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

uint32_t CryptoVault::csprng_u32(uint32_t bound_exclusive) {
    if (bound_exclusive <= 1) return 0;
    uint32_t limit = (UINT32_MAX / bound_exclusive) * bound_exclusive;
    uint32_t v = 0;
    do {
        if (!csprng_bytes(reinterpret_cast<uint8_t*>(&v), sizeof(v))) {
            return GetTickCount() % bound_exclusive;
        }
    } while (v >= limit);
    return v % bound_exclusive;
}

bool CryptoVault::encrypt_bytes(const uint8_t* plain, size_t plain_len,
                                const std::string& passphrase,
                                std::vector<uint8_t>& out_blob) {
    uint8_t salt[SALT_LEN]{};
    uint8_t nonce[NONCE_LEN]{};
    uint8_t tag[TAG_LEN]{};
    uint8_t key[KEY_LEN]{};

    if (!csprng_bytes(salt, SALT_LEN) || !csprng_bytes(nonce, NONCE_LEN)) return false;
    if (!derive_key_pbkdf2(passphrase, salt, key)) {
        SecureZeroMemory(key, KEY_LEN);
        return false;
    }

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool ok = false;

    do {
        if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) break;
        if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                              (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) break;
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0, key, KEY_LEN, 0) != 0) break;

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = nonce;
        authInfo.cbNonce = NONCE_LEN;
        authInfo.pbTag = tag;
        authInfo.cbTag = TAG_LEN;

        std::vector<uint8_t> cipher(plain_len);
        ULONG out_len = 0;
        NTSTATUS st = BCryptEncrypt(
            hKey,
            (PUCHAR)(plain_len ? plain : (const uint8_t*)""), (ULONG)plain_len,
            &authInfo,
            nullptr, 0,
            plain_len ? cipher.data() : nullptr, (ULONG)cipher.size(),
            &out_len, 0);
        if (st != 0) break;

        out_blob.resize(SALT_LEN + NONCE_LEN + TAG_LEN + out_len);
        std::memcpy(out_blob.data(), salt, SALT_LEN);
        std::memcpy(out_blob.data() + SALT_LEN, nonce, NONCE_LEN);
        std::memcpy(out_blob.data() + SALT_LEN + NONCE_LEN, tag, TAG_LEN);
        if (out_len > 0) {
            std::memcpy(out_blob.data() + SALT_LEN + NONCE_LEN + TAG_LEN, cipher.data(), out_len);
        }
        ok = true;
    } while (false);

    if (hKey) BCryptDestroyKey(hKey);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    SecureZeroMemory(key, KEY_LEN);
    return ok;
}

bool CryptoVault::decrypt_bytes(const uint8_t* blob, size_t blob_len,
                                const std::string& passphrase,
                                std::vector<uint8_t>& out_plain) {
    if (blob_len < SALT_LEN + NONCE_LEN + TAG_LEN) return false;

    const uint8_t* salt = blob;
    const uint8_t* nonce = blob + SALT_LEN;
    const uint8_t* tag = blob + SALT_LEN + NONCE_LEN;
    const uint8_t* cipher = blob + SALT_LEN + NONCE_LEN + TAG_LEN;
    size_t cipher_len = blob_len - (SALT_LEN + NONCE_LEN + TAG_LEN);

    uint8_t key[KEY_LEN]{};
    if (!derive_key_pbkdf2(passphrase, salt, key)) {
        SecureZeroMemory(key, KEY_LEN);
        return false;
    }

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool ok = false;

    do {
        if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) break;
        if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                              (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) break;
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0, key, KEY_LEN, 0) != 0) break;

        uint8_t nonce_copy[NONCE_LEN];
        uint8_t tag_copy[TAG_LEN];
        std::memcpy(nonce_copy, nonce, NONCE_LEN);
        std::memcpy(tag_copy, tag, TAG_LEN);

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = nonce_copy;
        authInfo.cbNonce = NONCE_LEN;
        authInfo.pbTag = tag_copy;
        authInfo.cbTag = TAG_LEN;

        out_plain.resize(cipher_len);
        ULONG out_len = 0;
        NTSTATUS st = BCryptDecrypt(
            hKey,
            (PUCHAR)(cipher_len ? cipher : (const uint8_t*)""), (ULONG)cipher_len,
            &authInfo,
            nullptr, 0,
            cipher_len ? out_plain.data() : nullptr, (ULONG)out_plain.size(),
            &out_len, 0);
        if (st != 0) {
            secure_wipe(out_plain);
            break;
        }
        out_plain.resize(out_len);
        ok = true;
    } while (false);

    if (hKey) BCryptDestroyKey(hKey);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    SecureZeroMemory(key, KEY_LEN);
    return ok;
}

std::string CryptoVault::base64url_encode(const uint8_t* data, size_t len) {
    static const char* kChars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= len) {
        uint32_t v = ((uint32_t)data[i] << 16) | ((uint32_t)data[i + 1] << 8) | data[i + 2];
        out.push_back(kChars[(v >> 18) & 63]);
        out.push_back(kChars[(v >> 12) & 63]);
        out.push_back(kChars[(v >> 6) & 63]);
        out.push_back(kChars[v & 63]);
        i += 3;
    }
    if (i < len) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) v |= (uint32_t)data[i + 1] << 8;
        out.push_back(kChars[(v >> 18) & 63]);
        out.push_back(kChars[(v >> 12) & 63]);
        if (i + 1 < len) out.push_back(kChars[(v >> 6) & 63]);
    }
    return out;
}

bool CryptoVault::base64url_decode(const std::string& b64, std::vector<uint8_t>& out) {
    out.clear();
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-' || c == '+') return 62;
        if (c == '_' || c == '/') return 63;
        return -1;
    };
    uint32_t acc = 0;
    int bits = 0;
    for (char c : b64) {
        if (c == '=' || c == ' ' || c == '\r' || c == '\n' || c == '\t') continue;
        int d = val(c);
        if (d < 0) return false;
        acc = (acc << 6) | (uint32_t)d;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((uint8_t)((acc >> bits) & 0xFF));
        }
    }
    return !out.empty();
}

std::string CryptoVault::chinese_stego_encode(const uint8_t* data, size_t len) {
    const auto& tbl = stego_table();
    if (tbl.size() < 256) return {};
    std::string out;
    out.reserve(len * 3 + 16);
    for (size_t i = 0; i < len; ++i) {
        out += tbl[data[i]];
        // Insert subtle natural punctuation every 8 chars for visual camouflage
        if ((i + 1) % 8 == 0 && (i + 1) < len) {
            out += ((i + 1) % 16 == 0) ? "。" : "，";
        }
    }
    return out;
}

bool CryptoVault::chinese_stego_decode(const std::string& utf8_chars, std::vector<uint8_t>& out) {
    out.clear();
    const auto& rev = stego_reverse_table();
    auto chars = utf8_split_chars(utf8_chars);
    out.reserve(chars.size());
    for (const auto& ch : chars) {
        if (ch == "，" || ch == "。" || ch == " " || ch == "\n" || ch == "\r" || ch == "\t") continue;
        auto it = rev.find(ch);
        if (it == rev.end()) return false;
        out.push_back(it->second);
    }
    return out.size() >= SALT_LEN + NONCE_LEN + TAG_LEN;
}

bool CryptoVault::encrypt_text(const std::string& utf8_plain,
                               const std::string& passphrase,
                               CipherFormat format,
                               std::string& out_cipher_text) {
    std::vector<uint8_t> blob;
    if (!encrypt_bytes(reinterpret_cast<const uint8_t*>(utf8_plain.data()),
                       utf8_plain.size(), passphrase, blob)) {
        return false;
    }
    if (format == CipherFormat::CompactBase64) {
        out_cipher_text = "【密文1:" + base64url_encode(blob.data(), blob.size()) + "】";
    } else {
        out_cipher_text = "「" + chinese_stego_encode(blob.data(), blob.size()) + "」";
    }
    secure_wipe(blob);
    return true;
}

bool CryptoVault::looks_like_ciphertext(const std::string& s) {
    if (s.find("【密文1:") != std::string::npos && s.find("】") != std::string::npos) return true;
    auto a = s.find("「");
    auto b = s.rfind("」");
    if (a != std::string::npos && b != std::string::npos && b > a + 90) return true;
    return false;
}

bool CryptoVault::decrypt_text_auto(const std::string& input_utf8,
                                    const std::string& passphrase,
                                    std::string& out_plain_utf8,
                                    CipherFormat* detected_format) {
    // 1. Check Compact Base64 format: 【密文1:...】
    const std::string prefix = "【密文1:";
    const std::string suffix = "】";
    auto p = input_utf8.find(prefix);
    if (p != std::string::npos) {
        auto start = p + prefix.size();
        auto end = input_utf8.find(suffix, start);
        if (end != std::string::npos && end > start) {
            std::vector<uint8_t> blob, plain;
            if (base64url_decode(input_utf8.substr(start, end - start), blob) &&
                decrypt_bytes(blob.data(), blob.size(), passphrase, plain)) {
                out_plain_utf8.assign(reinterpret_cast<const char*>(plain.data()), plain.size());
                if (detected_format) *detected_format = CipherFormat::CompactBase64;
                secure_wipe(plain);
                return true;
            }
        }
    }

    // 2. Check Chinese Stego format: 「...」
    const std::string sp = "「";
    const std::string ss = "」";
    auto a = input_utf8.find(sp);
    auto b = input_utf8.rfind(ss);
    if (a != std::string::npos && b != std::string::npos && b > a + sp.size()) {
        std::vector<uint8_t> blob, plain;
        if (chinese_stego_decode(input_utf8.substr(a + sp.size(), b - a - sp.size()), blob) &&
            decrypt_bytes(blob.data(), blob.size(), passphrase, plain)) {
            out_plain_utf8.assign(reinterpret_cast<const char*>(plain.data()), plain.size());
            if (detected_format) *detected_format = CipherFormat::ChineseStego;
            secure_wipe(plain);
            return true;
        }
    }

    return false;
}

} // namespace cime
