#pragma once
#include <string>
#include <vector>
#include "common/config.hpp"

namespace cime {

struct Segmentation {
    std::vector<std::string> syllables;   // e.g. {"jin", "tian"} or {"z", "g", "r"}
    std::vector<bool> is_abbrev;          // true if token is initial-only abbreviation
    size_t raw_consumed = 0;              // letters consumed from raw input
    std::string display_pinyin;           // e.g. "jin'tian"
    std::string full_joined;              // e.g. "jintian"
    std::string initials;                 // e.g. "jt"
    double quality = 0.0;                 // higher is better
    bool is_pure_full = false;            // all tokens are full valid syllables
};

struct TypoCandidate {
    std::string pinyin;
    double edit_cost = 1.0; // Lower cost = more plausible typo (e.g. adjacent key=1.0, swap=0.9, dup=0.8, missing=1.2)
};

class PinyinParser {
public:
    static bool is_valid_syllable(const std::string& s);
    static bool is_valid_initial(const std::string& s);
    static std::string extract_initial(const std::string& syl);

    // Return top-K segmentations (handles full, ambiguous xi'an/xian, fangan, initials, mixed, explicit ')
    static std::vector<Segmentation> segment(const std::string& raw_input, int max_results = 6);

    // Expand one syllable into fuzzy equivalents according to config
    static std::vector<std::string> expand_fuzzy_syllable(const std::string& syl, const FuzzyConfig& cfg);

    // Expand initials string for fuzzy matching (l/n, f/h)
    static std::vector<std::string> expand_fuzzy_initials(const std::string& init, const FuzzyConfig& cfg);

    // Comprehensive QWERTY typo generator:
    //   1) Duplicate key collapse (niihao -> nihao)
    //   2) Adjacent letter transposition (shijain -> shijian)
    //   3) QWERTY neighbor key substitution (nihap -> nihao)
    //   4) Missing vowel/nasal recovery (wmen -> women, zhonggu -> zhongguo)
    static std::vector<TypoCandidate> generate_typo_candidates(
        const std::string& raw,
        const std::vector<std::pair<char, char>>& user_confusions = {});
};

} // namespace cime
