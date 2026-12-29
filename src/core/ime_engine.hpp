#pragma once
#include <cstdint>
#include <list>
#include <string>
#include <unordered_map>
#include <vector>
#include "common/config.hpp"
#include "core/lexicon.hpp"
#include "core/habit_engine.hpp"
#include "core/pinyin_parser.hpp"

namespace cime {

enum class CandidateTag : uint8_t {
    Normal = 0,
    Sentence = 1,       // Viterbi full-sentence decode
    HabitPromoted = 2,  // Ranked up by deep user habit
    UserCreated = 3,    // Auto-learned or pinned personal word
    Association = 4,    // Forward / post-commit association
    PrefixComplete = 5, // Prefix long-word completion
    CustomMacro = 6,    // Dynamic date/time, v-mode calculator/currency, or custom phrase
    EnglishMix = 7,     // Raw English / learned tech token
    TypoCorrected = 8   // Smart typo recovery
};

struct Candidate {
    std::string text;
    std::string syl_pinyin;
    size_t consumed_syllables = 0;
    size_t consumed_raw_chars = 0;
    CandidateTag tag = CandidateTag::Normal;
    ScoreBreakdown breakdown{};
    bool is_multi_segment = false;
};

struct IMEStateSnapshot {
    bool active = false;
    bool is_association_mode = false;
    std::string committed_prefix;
    std::string display_pinyin;   // with '|' caret when editing mid-pinyin
    std::string raw_pinyin;
    size_t raw_cursor = 0;
    std::vector<Candidate> page_candidates;
    int selected_in_page = 0;
    int page_index = 0;
    int total_pages = 0;
    double last_query_us = 0.0;
    SceneType active_scene = SceneType::General;
    bool zero_trace_active = false;
    bool cipher_output_active = false;
};

struct KeyActionResult {
    bool consumed = false;
    std::string commit_text;
    std::string commit_plain;
    bool ui_changed = false;
};

class IMEEngine {
public:
    IMEEngine(Lexicon& lexicon, HabitEngine& habits, AppConfig& config);

    void set_context(SceneType scene, bool auto_sensitive_window);

    // Core input events
    KeyActionResult on_letter(char ch);
    KeyActionResult on_v_mode_char(char ch); // digits/operators inside v-mode or '=' calculator
    KeyActionResult on_backspace();
    KeyActionResult on_space();
    KeyActionResult on_enter();
    KeyActionResult on_escape();
    KeyActionResult on_digit(int digit_1_to_9);
    KeyActionResult on_page_prev();
    KeyActionResult on_page_next();
    KeyActionResult on_move_selection(int delta);
    KeyActionResult on_move_pinyin_cursor(int delta); // Left/Right mid-pinyin editing!
    KeyActionResult on_select_page_index(int idx_in_page);
    KeyActionResult on_punctuation(char ascii_punct);

    void reset_composition(bool clear_context = false);
    void invalidate_cache();

    // Direct query API (also used by automated benchmark & test suites)
    std::vector<Candidate> query_candidates(const std::string& raw_input,
                                            SceneType scene,
                                            int64_t now_ts = 0);

    // Push context words directly (for contextual disambiguation tests & external sync)
    void push_context_word(const std::string& word);

    std::string commit_candidate_at(size_t global_index, int64_t now_ts = 0);

    IMEStateSnapshot snapshot() const;
    bool is_composing() const { return !raw_input_.empty() || !committed_prefix_.empty(); }
    bool is_v_mode_active() const {
        return config_.enable_v_mode && !raw_input_.empty() && (raw_input_[0] == 'v' || raw_input_[0] == '=');
    }
    bool is_popup_visible() const { return is_composing() || (!assoc_candidates_.empty() && in_assoc_mode_); }
    bool is_zero_trace() const { return config_.zero_trace_mode || auto_sensitive_window_ || !config_.enable_learning; }

    const std::string& prev_word1() const { return prev1_; }
    const std::string& prev_word2() const { return prev2_; }
    const std::vector<Candidate>& all_candidates() const {
        return in_assoc_mode_ ? assoc_candidates_ : candidates_;
    }

private:
    struct PartialSeg {
        std::string text;
        std::string syl_py;
        std::string raw_slice;
    };

    void rebuild_candidates(int64_t now_ts = 0);
    void build_viterbi_sentence(const Segmentation& seg,
                                const std::string& raw_input,
                                SceneType scene,
                                int64_t now_ts,
                                std::vector<Candidate>& out_cands) const;
    void enter_association_mode(int64_t now_ts = 0);
    std::string finalize_output(const std::string& plain_text);
    std::string semantic_head(size_t skip = 0) const;
    std::string make_cache_key(const std::string& raw_input, SceneType scene) const;

    Lexicon& lexicon_;
    HabitEngine& habits_;
    AppConfig& config_;

    SceneType active_scene_ = SceneType::General;
    bool auto_sensitive_window_ = false;

    std::string raw_input_;
    size_t raw_cursor_ = 0; // Mid-pinyin editing cursor!
    std::string display_pinyin_;
    std::string committed_prefix_;
    std::string committed_prefix_syl_;
    std::vector<PartialSeg> partial_stack_; // Enables single-step partial segment undo on Backspace!

    std::vector<Candidate> candidates_;
    std::vector<Candidate> assoc_candidates_;
    bool in_assoc_mode_ = false;
    int page_index_ = 0;
    int selected_in_page_ = 0;
    double last_query_us_ = 0.0;

    // Context history (rolling window of up to 6 words for semantic head extraction!)
    std::string prev1_;
    std::string prev2_;
    std::vector<std::string> ctx_window_;

    // Backspace-retype negative feedback tracker
    std::string last_commit_word_;
    std::string last_commit_raw_pinyin_;
    int64_t last_commit_ts_ = 0;
    size_t pending_backspace_count_ = 0;
    std::string correction_target_word_;
    std::string correction_target_pinyin_;

    // Fast LRU query cache (64 entries -> < 3us on repeated / backspaced prefixes)
    struct CacheEntry {
        std::string key;
        std::string display_py;
        std::vector<Candidate> cands;
    };
    mutable std::list<CacheEntry> lru_list_;
    mutable std::unordered_map<std::string, std::list<CacheEntry>::iterator> lru_map_;
    uint64_t cache_epoch_ = 1;

    bool open_dquote_ = true;
    bool open_squote_ = true;
};

} // namespace cime
