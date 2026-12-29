#include "core/double_pinyin.hpp"
#include "core/pinyin_parser.hpp"
#include <unordered_map>

namespace cime {

namespace {

std::string map_initial(char c, DoublePinyinScheme scheme) {
    if (scheme == DoublePinyinScheme::Xiaohe || scheme == DoublePinyinScheme::Ziranma ||
        scheme == DoublePinyinScheme::SogouSP) {
        if (c == 'v') return "zh";
        if (c == 'i') return "ch";
        if (c == 'u') return "sh";
    }
    if (c == 'o' && (scheme == DoublePinyinScheme::Xiaohe || scheme == DoublePinyinScheme::Ziranma ||
                     scheme == DoublePinyinScheme::SogouSP)) {
        return ""; // zero-initial marker (e.g. oa -> a, oe -> e, og -> eng, etc.)
    }
    return std::string(1, c);
}

std::vector<std::string> map_finals(char c, DoublePinyinScheme scheme) {
    if (scheme == DoublePinyinScheme::Xiaohe) {
        switch (c) {
            case 'a': return {"a"};
            case 'o': return {"o", "uo"};
            case 'e': return {"e"};
            case 'i': return {"i"};
            case 'u': return {"u"};
            case 'v': return {"v", "ui"};
            case 'q': return {"iu"};
            case 'w': return {"ei"};
            case 'r': return {"uan"};
            case 't': return {"ue", "ve"};
            case 'y': return {"un"};
            case 'p': return {"ie"};
            case 's': return {"ong", "iong"};
            case 'd': return {"ai"};
            case 'f': return {"en"};
            case 'g': return {"eng"};
            case 'h': return {"ang"};
            case 'j': return {"an"};
            case 'k': return {"ing", "uai"};
            case 'l': return {"iang", "uang"};
            case 'z': return {"ou"};
            case 'x': return {"ia", "ua"};
            case 'c': return {"ao"};
            case 'b': return {"in"};
            case 'n': return {"iao"};
            case 'm': return {"ian"};
            default:  return {};
        }
    }
    // Ziranma & SogouSP share almost identical final layout (minor difference on ';' which we handle via 'y' for ing)
    switch (c) {
        case 'a': return {"a"};
        case 'o': return {"o", "uo"};
        case 'e': return {"e"};
        case 'i': return {"i"};
        case 'u': return {"u"};
        case 'v': return {"v", "ui"};
        case 'q': return {"iu"};
        case 'w': return {"ia", "ua"};
        case 'r': return {"uan", "er"};
        case 't': return {"ue", "ve"};
        case 'y': return {"uai", "ing"};
        case 'p': return {"un"};
        case 's': return {"ong", "iong"};
        case 'd': return {"iang", "uang"};
        case 'f': return {"en"};
        case 'g': return {"eng"};
        case 'h': return {"ang"};
        case 'j': return {"an"};
        case 'k': return {"ao"};
        case 'l': return {"ai"};
        case 'z': return {"ei"};
        case 'x': return {"ie"};
        case 'c': return {"iao"};
        case 'b': return {"ou"};
        case 'n': return {"in"};
        case 'm': return {"ian"};
        default:  return {};
    }
}

} // namespace

std::vector<std::string> DoublePinyin::decode_to_full_pinyin(const std::string& raw, DoublePinyinScheme scheme) {
    if (scheme == DoublePinyinScheme::FullPinyin || raw.empty()) return {raw};

    std::string clean;
    for (char c : raw) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c >= 'a' && c <= 'z') clean.push_back(c);
    }
    if (clean.empty()) return {raw};

    std::vector<std::string> paths = {""};
    size_t i = 0;
    while (i + 1 < clean.size()) {
        char c1 = clean[i];
        char c2 = clean[i + 1];
        std::string init = map_initial(c1, scheme);
        auto fins = map_finals(c2, scheme);

        std::vector<std::string> valid_syls;
        // Zero-initial direct syllables in Xiaohe/Ziranma (e.g. "aa" -> "a", "an" -> "an", "en" -> "en", "er" -> "er")
        std::string pair_str = clean.substr(i, 2);
        if ((c1 == 'a' || c1 == 'e' || c1 == 'o') && PinyinParser::is_valid_syllable(pair_str)) {
            valid_syls.push_back(pair_str);
        }
        for (const auto& f : fins) {
            std::string cand = init + f;
            if (PinyinParser::is_valid_syllable(cand)) {
                valid_syls.push_back(cand);
            }
        }
        if (valid_syls.empty()) {
            // Fallback: keep raw initial
            valid_syls.push_back(init.empty() ? std::string(1, c1) : init);
        }

        std::vector<std::string> next_paths;
        for (const auto& p : paths) {
            for (const auto& s : valid_syls) {
                next_paths.push_back(p.empty() ? s : (p + "'" + s));
                if (next_paths.size() >= 6) break;
            }
            if (next_paths.size() >= 6) break;
        }
        paths = std::move(next_paths);
        i += 2;
    }

    // Trailing single keystroke (user is halfway through typing a double-pinyin syllable)
    if (i < clean.size()) {
        std::string init = map_initial(clean[i], scheme);
        if (init.empty()) init = std::string(1, clean[i]);
        for (auto& p : paths) {
            if (!p.empty()) p.push_back('\'');
            p += init;
        }
    }

    return paths;
}

} // namespace cime
