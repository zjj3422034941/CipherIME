#pragma once
#include <cstdint>
#include <string>

namespace cime {

enum class ThemeId : int {
    SogouLight = 0,
    MidnightDark = 1,
    CyberShield = 2
};

enum class SceneType : int {
    General = 0,
    Coding = 1,
    Chat = 2,
    Office = 3,
    Browser = 4
};

inline const char* scene_name_zh(SceneType s) {
    switch (s) {
        case SceneType::Coding:  return "编程IDE";
        case SceneType::Chat:    return "聊天社交";
        case SceneType::Office:  return "文档办公";
        case SceneType::Browser: return "浏览搜索";
        default:                 return "通用场景";
    }
}

inline const char* scene_code(SceneType s) {
    switch (s) {
        case SceneType::Coding:  return "coding";
        case SceneType::Chat:    return "chat";
        case SceneType::Office:  return "office";
        case SceneType::Browser: return "browser";
        default:                 return "general";
    }
}

enum class CipherFormat : int {
    CompactBase64 = 0, // 【密文1:...】
    ChineseStego  = 1  // 「中文隐写伪装」
};

enum class DoublePinyinScheme : int {
    FullPinyin = 0, // 全拼 (默认)
    Xiaohe     = 1, // 小鹤双拼
    Ziranma    = 2, // 自然码
    SogouSP    = 3  // 搜狗双拼
};

inline const char* scheme_name_zh(DoublePinyinScheme s) {
    switch (s) {
        case DoublePinyinScheme::Xiaohe:  return "小鹤双拼";
        case DoublePinyinScheme::Ziranma: return "自然码双拼";
        case DoublePinyinScheme::SogouSP: return "搜狗双拼";
        default:                          return "全拼";
    }
}

enum class CandidateLayout : int {
    Horizontal = 0, // 横排 (默认)
    Vertical   = 1  // 竖排
};

struct FuzzyConfig {
    bool z_zh = true;
    bool c_ch = true;
    bool s_sh = true;
    bool l_n = false;
    bool f_h = false;
    bool in_ing = true;
    bool en_eng = true;
    bool an_ang = false;
};

struct AppConfig {
    // IME behavior
    bool global_hook_enabled = true;
    bool chinese_mode = true;
    bool cn_punctuation = true;
    bool post_commit_association = true;  // Live in-composition association + silent context reranking
    bool post_commit_popup = false;       // Lingering popup after commit (OFF by default, like desktop Sogou!)
    bool enable_typo_correction = true;   // Smart QWERTY/transposition/missing/duplicate typo repair
    bool enable_learning = true;          // User self-learning toggle (can be disabled for strict privacy)
    bool enable_v_mode = true;            // Sogou v-mode: math calculator, financial uppercase, numbers
    DoublePinyinScheme pinyin_scheme = DoublePinyinScheme::FullPinyin;
    CandidateLayout candidate_layout = CandidateLayout::Horizontal;
    int page_size = 5; // 5, 7, or 9
    ThemeId theme = ThemeId::SogouLight;
    FuzzyConfig fuzzy{};

    // Habit Engine
    double decay_half_life_days = 30.0;
    bool auto_scene_detect = true;
    SceneType manual_scene_override = SceneType::General;

    // Security & Encrypted Keyboard
    bool cipher_output_mode = false;       // Encrypt committed text via AES-256-GCM
    CipherFormat cipher_format = CipherFormat::CompactBase64;
    bool zero_trace_mode = false;          // Manual privacy zero-trace toggle
    bool auto_detect_password_win = true;  // Auto zero-trace in password/bank windows
    bool secure_kbd_reshuffle_each_key = false;
    bool secure_kbd_stealth_click = false; // No visual highlight when clicking keys
    bool secure_kbd_anti_capture = true;   // WDA_EXCLUDEFROMCAPTURE
    int decrypt_popup_burn_seconds = 10;

    // Active session passphrase (kept in memory; default provided for instant demo, changeable in UI)
    std::string session_passphrase = "CipherIME-Default-Key-2026";

    // Online Lexicon Auto-Update (Strict privacy: read-only GET downloads, zero user data upload)
    bool auto_update_lexicon = true;
    int update_interval_hours = 24;      // Default: check core & domain packs every 24h
    int hot_update_interval_hours = 6;   // Default: check hot-trend pack every 6h
    double hot_trend_half_life_days = 14.0;
    std::string lexicon_manifest_url = "https://cdn.jsdelivr.net/gh/zjj3422034941/CipherIME@main/lexicon_repo/manifest.json";
};

} // namespace cime
