#pragma once
#include <string>
#include <vector>
#include "common/config.hpp"

namespace cime {

// Modular Double Pinyin (双拼) decoder supporting Xiaohe (小鹤), Ziranma (自然码), and Sogou (搜狗双拼).
// Converts 2-keystroke double-pinyin pairs into valid full-pinyin syllable strings (apostrophe-separated)
// so the entire downstream Viterbi, Lexicon, and HabitEngine work seamlessly!
class DoublePinyin {
public:
    // Decode raw double-pinyin string into apostrophe-separated full pinyin (e.g. "ni'hc" -> "ni'hao")
    // Returns top valid decoded full-pinyin strings (handles ambiguous final keys cleanly).
    static std::vector<std::string> decode_to_full_pinyin(const std::string& raw, DoublePinyinScheme scheme);
};

} // namespace cime
