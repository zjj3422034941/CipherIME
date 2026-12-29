#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "common/config.hpp"

namespace cime {

struct ScoreBreakdown {
    double s_base = 0.0;
    double s_user = 0.0;
    double s_ctx = 0.0;
    double s_scene = 0.0;
    double s_recency = 0.0;
    double p_neg = 0.0;
    double total = 0.0;
};

struct UserWordEntry {
    std::string word;
    std::string syl_pinyin; // e.g. "mi'yu'nei'he"
    std::string full_pinyin; // e.g. "miyuneihe"
    std::string initials;    // e.g. "mynh"
    double count = 0.0;
    int64_t last_ts = 0;
    double pinned_boost = 0.0;
    bool is_user_created = false;
};

struct CountTs {
    double count = 0.0;
    int64_t last_ts = 0;
};

struct HabitStats {
    uint64_t total_commits = 0;
    uint64_t total_chars = 0;
    uint64_t today_chars = 0;
    uint32_t typing_cpm = 0;
    int peak_time_slot = 2; // 0:00-06, 1:06-12, 2:12-18, 3:18-24
    uint64_t slot_chars[4] = {};
    size_t learned_words = 0;
    size_t user_created_words = 0;
    size_t bigram_pairs = 0;
    size_t trigram_pairs = 0;
    size_t custom_phrases = 0;
    uint64_t scene_commits[5] = {};
};

class HabitEngine {
public:
    HabitEngine();

    static int64_t current_epoch_sec();

    // Compute 6-dimensional personalized score breakdown
    ScoreBreakdown score_candidate(
        const std::string& word,
        const std::string& raw_pinyin,
        double base_log_freq,
        uint32_t base_bigram_weight,
        const std::string& prev1,
        const std::string& prev2,
        SceneType scene,
        double half_life_days,
        int64_t now_ts = 0) const;

    // Lookup user-created / habit-learned words matching full, syllable, initials, or prefix
    std::vector<UserWordEntry> match_user_words_full(const std::string& full_py) const;
    std::vector<UserWordEntry> match_user_words_initials(const std::string& initials) const;
    std::vector<UserWordEntry> match_user_words_prefix(const std::string& prefix) const;

    // Context-driven next-word association from user's personal bigrams & trigrams
    std::vector<std::pair<std::string, double>> predict_next_words(
        const std::string& prev1,
        const std::string& prev2,
        SceneType scene,
        double half_life_days,
        size_t limit = 10,
        int64_t now_ts = 0) const;

    // Record a committed word (no-op if zero_trace == true)
    void record_commit(const std::string& word,
                       const std::string& syl_pinyin,
                       const std::string& raw_input,
                       const std::string& prev1,
                       const std::string& prev2,
                       SceneType scene,
                       bool zero_trace,
                       int64_t now_ts = 0);

    // Record implicit negative feedback: user skipped top-ranked candidate A and picked B
    void record_skip(const std::string& raw_pinyin,
                     const std::string& skipped_word,
                     const std::string& chosen_word,
                     bool zero_trace,
                     int64_t now_ts = 0);

    // Strong negative feedback: user backspaced just-committed word A and retyped same pinyin -> B
    void record_backspace_correction(const std::string& raw_pinyin,
                                     const std::string& wrong_word,
                                     const std::string& right_word,
                                     bool zero_trace,
                                     int64_t now_ts = 0);

    // Auto new-word discovery from multi-segment compositions (promotes on 2nd occurrence)
    bool record_composed_phrase(const std::string& word,
                                const std::string& syl_pinyin,
                                SceneType scene,
                                bool zero_trace,
                                int64_t now_ts = 0);

    // Learn frequently used English tokens in mixed CN/EN typing
    void record_english_token(const std::string& token, bool zero_trace, int64_t now_ts = 0);
    std::vector<std::string> match_english_whitelist(const std::string& prefix) const;

    // Learn personal key confusion habits
    void record_typo_pair(char typed, char intended, bool zero_trace);
    std::vector<std::pair<char, char>> top_typo_pairs(size_t limit = 4) const;

    // User management controls (for Workbench analytics & lexicon panel)
    void pin_word(const std::string& word, const std::string& syl_pinyin = "");
    void forget_word(const std::string& word);
    void reset_scene(SceneType scene);
    void set_custom_phrase(const std::string& abbr, const std::string& text);
    void remove_custom_phrase(const std::string& abbr);
    std::vector<std::pair<std::string, std::string>> lookup_custom_phrases(const std::string& raw_input) const;
    const std::unordered_map<std::string, std::string>& all_custom_phrases() const { return custom_phrases_; }

    // Import Sogou-style text lexicon (lines of "pinyin word" or "word pinyin" or "word")
    size_t import_sogou_txt(const std::wstring& file_path);

    // Analytics queries for Workbench dashboard
    HabitStats get_stats() const;
    std::vector<UserWordEntry> top_words(size_t limit = 20) const;
    std::vector<UserWordEntry> recent_user_created(size_t limit = 15) const;
    std::vector<std::pair<std::string, double>> top_scene_words(SceneType scene, size_t limit = 10) const;
    bool is_user_created(const std::string& word) const;
    bool is_habit_promoted(const std::string& word) const;

    // Binary serialization (to be wrapped by SecurityGuard::save_dpapi_file / export_encrypted_backup)
    std::vector<uint8_t> serialize() const;
    bool deserialize(const std::vector<uint8_t>& data);

    // Encrypted persistence helpers
    bool save_encrypted(const std::wstring& vault_path) const;
    bool load_encrypted(const std::wstring& vault_path);

    bool is_dirty() const { return dirty_; }
    void clear_dirty() const { dirty_ = false; }

private:
    static double decay_factor(int64_t last_ts, int64_t now_ts, double half_life_days);
    static void derive_pinyin_keys(const std::string& syl_pinyin, std::string& full_out, std::string& init_out);

    uint64_t total_commits_ = 0;
    uint64_t total_chars_ = 0;
    uint32_t today_ymd_ = 0;
    uint64_t today_chars_ = 0;
    uint64_t slot_chars_[4] = {};
    uint32_t last_cpm_ = 0;
    std::vector<std::pair<int64_t, uint32_t>> recent_speed_log_;
    uint64_t scene_commits_[5] = {};

    std::unordered_map<std::string, UserWordEntry> words_;
    // key = prev1 + "\t" + next
    std::unordered_map<std::string, CountTs> bigrams_;
    // key = prev2 + "\t" + prev1 + "\t" + next
    std::unordered_map<std::string, CountTs> trigrams_;
    // scene_words_[scene][word]
    std::unordered_map<std::string, CountTs> scene_words_[5];
    // key = raw_pinyin + "\t" + word
    std::unordered_map<std::string, CountTs> skip_penalties_;
    std::unordered_map<std::string, CountTs> retype_penalties_;
    // Nursery for multi-segment new word discovery: word -> (syl_pinyin, count)
    std::unordered_map<std::string, std::pair<std::string, int>> new_word_nursery_;
    // English mix whitelist: lowercase -> (canonical_token, CountTs)
    std::unordered_map<std::string, std::pair<std::string, CountTs>> english_whitelist_;
    // Custom phrases: abbr -> text
    std::unordered_map<std::string, std::string> custom_phrases_;
    // Typo pairs: (typed<<8 | intended) -> count
    std::unordered_map<uint16_t, uint32_t> typo_pairs_;

    mutable bool dirty_ = false;
};

} // namespace cime
