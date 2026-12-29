#include "core/pinyin_parser.hpp"
#include <unordered_set>
#include <algorithm>
#include <cmath>

namespace cime {

namespace {

const std::unordered_set<std::string>& valid_syllables_set() {
    static const std::unordered_set<std::string> s = {
        "a","ai","an","ang","ao",
        "ba","bai","ban","bang","bao","bei","ben","beng","bi","bian","biao","bie","bin","bing","bo","bu",
        "ca","cai","can","cang","cao","ce","cen","ceng","cha","chai","chan","chang","chao","che","chen","cheng",
        "chi","chong","chou","chu","chua","chuai","chuan","chuang","chui","chun","chuo","ci","cong","cou","cu",
        "cuan","cui","cun","cuo",
        "da","dai","dan","dang","dao","de","dei","den","deng","di","dia","dian","diao","die","ding","diu","dong",
        "dou","du","duan","dui","dun","duo",
        "e","ei","en","eng","er",
        "fa","fan","fang","fei","fen","feng","fiao","fo","fou","fu",
        "ga","gai","gan","gang","gao","ge","gei","gen","geng","gong","gou","gu","gua","guai","guan","guang","gui",
        "gun","guo",
        "ha","hai","han","hang","hao","he","hei","hen","heng","hm","hng","hong","hou","hu","hua","huai","huan",
        "huang","hui","hun","huo",
        "ji","jia","jian","jiang","jiao","jie","jin","jing","jiong","jiu","ju","juan","jue","jun",
        "ka","kai","kan","kang","kao","ke","kei","ken","keng","kong","kou","ku","kua","kuai","kuan","kuang","kui",
        "kun","kuo",
        "la","lai","lan","lang","lao","le","lei","leng","li","lia","lian","liang","liao","lie","lin","ling","liu",
        "lo","long","lou","lu","luan","lue","lun","luo","lv","lve",
        "m","ma","mai","man","mang","mao","me","mei","men","meng","mi","mian","miao","mie","min","ming","miu","mo",
        "mou","mu",
        "n","na","nai","nan","nang","nao","ne","nei","nen","neng","ng","ni","nian","niang","niao","nie","nin",
        "ning","niu","nong","nou","nu","nuan","nue","nun","nuo","nv","nve",
        "o","ou",
        "pa","pai","pan","pang","pao","pei","pen","peng","pi","pian","piao","pie","pin","ping","po","pou","pu",
        "qi","qia","qian","qiang","qiao","qie","qin","qing","qiong","qiu","qu","quan","que","qun",
        "ran","rang","rao","re","ren","reng","ri","rong","rou","ru","rua","ruan","rui","run","ruo",
        "sa","sai","san","sang","sao","se","sen","seng","sha","shai","shan","shang","shao","she","shei","shen",
        "sheng","shi","shou","shu","shua","shuai","shuan","shuang","shui","shun","shuo","si","song","sou","su",
        "suan","sui","sun","suo",
        "ta","tai","tan","tang","tao","te","tei","teng","ti","tian","tiao","tie","ting","tong","tou","tu","tuan",
        "tui","tun","tuo",
        "wa","wai","wan","wang","wei","wen","weng","wo","wu",
        "xi","xia","xian","xiang","xiao","xie","xin","xing","xiong","xiu","xu","xuan","xue","xun",
        "ya","yan","yang","yao","ye","yi","yin","ying","yo","yong","you","yu","yuan","yue","yun",
        "za","zai","zan","zang","zao","ze","zei","zen","zeng","zha","zhai","zhan","zhang","zhao","zhe","zhei",
        "zhen","zheng","zhi","zhong","zhou","zhu","zhua","zhuai","zhuan","zhuang","zhui","zhun","zhuo","zi",
        "zong","zou","zu","zuan","zui","zun","zuo"
    };
    return s;
}

bool is_syllable_prefix(const std::string& p) {
    if (p.empty() || p.size() > 6) return false;
    static const std::unordered_set<std::string> prefixes = [] {
        std::unordered_set<std::string> ps;
        for (const auto& syl : valid_syllables_set()) {
            for (size_t i = 1; i <= syl.size(); ++i) {
                ps.insert(syl.substr(0, i));
            }
        }
        return ps;
    }();
    return prefixes.count(p) > 0;
}

} // namespace

bool PinyinParser::is_valid_syllable(const std::string& s) {
    return valid_syllables_set().count(s) > 0;
}

bool PinyinParser::is_valid_initial(const std::string& s) {
    if (s == "zh" || s == "ch" || s == "sh") return true;
    if (s.size() == 1) {
        char c = s[0];
        return c >= 'a' && c <= 'z' && c != 'i' && c != 'u' && c != 'v';
    }
    return false;
}

std::string PinyinParser::extract_initial(const std::string& syl) {
    if (syl.empty()) return "";
    return syl.substr(0, 1);
}

std::vector<Segmentation> PinyinParser::segment(const std::string& raw_input, int max_results) {
    std::string clean;
    clean.reserve(raw_input.size());
    for (char c : raw_input) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || c == '\'') clean.push_back(c);
    }
    if (clean.empty()) return {};

    // Beam search over positions in clean string
    struct BeamState {
        std::vector<std::string> syls;
        std::vector<bool> abbrev;
        double score = 0.0;
    };

    const size_t N = clean.size();
    const size_t BEAM_WIDTH = 14;
    std::vector<std::vector<BeamState>> dp(N + 1);
    dp[0].push_back(BeamState{{}, {}, 0.0});

    for (size_t i = 0; i < N; ++i) {
        if (dp[i].empty()) continue;

        // Sort & prune beam at position i
        if (dp[i].size() > BEAM_WIDTH) {
            std::sort(dp[i].begin(), dp[i].end(),
                      [](const BeamState& a, const BeamState& b) { return a.score > b.score; });
            dp[i].resize(BEAM_WIDTH);
        }

        if (clean[i] == '\'') {
            for (const auto& st : dp[i]) {
                BeamState nxt = st;
                nxt.score += 0.2; // explicit separator hint
                dp[i + 1].push_back(std::move(nxt));
            }
            continue;
        }

        // Try lengths 6 down to 1
        bool found_full_len_gt1 = false;
        for (size_t len = std::min<size_t>(6, N - i); len >= 1; --len) {
            std::string sub = clean.substr(i, len);
            if (sub.find('\'') != std::string::npos) continue;

            bool full = is_valid_syllable(sub);
            bool init = (!full) && is_valid_initial(sub);
            bool tail_prefix = (!full && !init && (i + len == N) && is_syllable_prefix(sub));

            if (!full && !init && !tail_prefix) continue;

            double delta = 0.0;
            bool is_ab = false;
            if (full) {
                if (len > 1) found_full_len_gt1 = true;
                // Strongly reward full multi-letter syllables; slightly prefer natural boundaries
                delta = 2.6 * (double)len - 0.8;
                if (len == 1) delta = 0.6; // a/e/o standalone
                is_ab = false;
            } else if (init) {
                // Initial abbreviation (e.g., zh/ch/sh or single consonant)
                delta = (len == 2) ? 1.1 : 0.35;
                if (found_full_len_gt1 && len == 1) delta -= 0.4;
                is_ab = true;
            } else {
                // Incomplete trailing prefix (e.g. user is halfway typing "zhon")
                delta = 0.8 * (double)len - 0.5;
                is_ab = true;
            }

            for (const auto& st : dp[i]) {
                BeamState nxt = st;
                nxt.syls.push_back(sub);
                nxt.abbrev.push_back(is_ab);
                nxt.score += delta;
                dp[i + len].push_back(std::move(nxt));
            }
        }
    }

    // Collect results from dp[N]
    auto& finals = dp[N];
    if (finals.empty()) {
        // Fallback: split char by char
        Segmentation fb;
        for (char c : clean) {
            if (c == '\'') continue;
            fb.syllables.push_back(std::string(1, c));
            fb.is_abbrev.push_back(!is_valid_syllable(std::string(1, c)));
        }
        fb.raw_consumed = clean.size();
        for (size_t k = 0; k < fb.syllables.size(); ++k) {
            if (k) fb.display_pinyin.push_back('\'');
            fb.display_pinyin += fb.syllables[k];
            fb.full_joined += fb.syllables[k];
            fb.initials += fb.syllables[k][0];
        }
        fb.quality = -5.0;
        return {fb};
    }

    std::sort(finals.begin(), finals.end(),
              [](const BeamState& a, const BeamState& b) { return a.score > b.score; });

    std::vector<Segmentation> results;
    std::unordered_set<std::string> seen;
    for (const auto& st : finals) {
        if (st.syls.empty()) continue;
        Segmentation seg;
        seg.syllables = st.syls;
        seg.is_abbrev = st.abbrev;
        seg.raw_consumed = clean.size();
        seg.quality = st.score;
        seg.is_pure_full = true;
        for (size_t k = 0; k < st.syls.size(); ++k) {
            if (k) seg.display_pinyin.push_back('\'');
            seg.display_pinyin += st.syls[k];
            seg.full_joined += st.syls[k];
            seg.initials.push_back(st.syls[k][0]);
            if (st.abbrev[k]) seg.is_pure_full = false;
        }
        if (seen.insert(seg.display_pinyin).second) {
            results.push_back(std::move(seg));
            if ((int)results.size() >= max_results) break;
        }
    }
    return results;
}

std::vector<std::string> PinyinParser::expand_fuzzy_syllable(const std::string& syl, const FuzzyConfig& cfg) {
    std::vector<std::string> cur = {syl};

    auto add_unique = [](std::vector<std::string>& vec, const std::string& v) {
        if (is_valid_syllable(v) && std::find(vec.begin(), vec.end(), v) == vec.end()) {
            vec.push_back(v);
        }
    };

    // Initial fuzzy pairs
    auto apply_prefix_swap = [&](const std::string& a, const std::string& b) {
        size_t n = cur.size();
        for (size_t i = 0; i < n; ++i) {
            const std::string s = cur[i];
            if (s.rfind(b, 0) == 0 && b.size() > a.size()) {
                add_unique(cur, a + s.substr(b.size()));
            } else if (s.rfind(a, 0) == 0 && !(b.size() > a.size() && s.rfind(b, 0) == 0)) {
                add_unique(cur, b + s.substr(a.size()));
            } else if (a.size() == b.size()) {
                if (s.rfind(a, 0) == 0) add_unique(cur, b + s.substr(a.size()));
                else if (s.rfind(b, 0) == 0) add_unique(cur, a + s.substr(b.size()));
            }
        }
    };

    if (cfg.z_zh) apply_prefix_swap("z", "zh");
    if (cfg.c_ch) apply_prefix_swap("c", "ch");
    if (cfg.s_sh) apply_prefix_swap("s", "sh");
    if (cfg.l_n)  apply_prefix_swap("l", "n");
    if (cfg.f_h)  apply_prefix_swap("f", "h");

    // Final fuzzy pairs
    auto apply_suffix_swap = [&](const std::string& a, const std::string& b) {
        size_t n = cur.size();
        for (size_t i = 0; i < n; ++i) {
            const std::string s = cur[i];
            if (s.size() > b.size() && s.compare(s.size() - b.size(), b.size(), b) == 0) {
                add_unique(cur, s.substr(0, s.size() - b.size()) + a);
            } else if (s.size() > a.size() && s.compare(s.size() - a.size(), a.size(), a) == 0) {
                add_unique(cur, s.substr(0, s.size() - a.size()) + b);
            }
        }
    };

    if (cfg.in_ing) apply_suffix_swap("in", "ing");
    if (cfg.en_eng) apply_suffix_swap("en", "eng");
    if (cfg.an_ang) apply_suffix_swap("an", "ang");

    return cur;
}

std::vector<std::string> PinyinParser::expand_fuzzy_initials(const std::string& init, const FuzzyConfig& cfg) {
    std::vector<std::string> res = {init};
    if (!cfg.l_n && !cfg.f_h) return res;
    if (init.size() > 6) return res; // cap combinatorial explosion

    for (size_t pos = 0; pos < init.size() && res.size() < 8; ++pos) {
        char c = init[pos];
        char alt = 0;
        if (cfg.l_n && c == 'l') alt = 'n';
        else if (cfg.l_n && c == 'n') alt = 'l';
        else if (cfg.f_h && c == 'f') alt = 'h';
        else if (cfg.f_h && c == 'h') alt = 'f';
        if (alt) {
            size_t n = res.size();
            for (size_t i = 0; i < n && res.size() < 8; ++i) {
                std::string s = res[i];
                s[pos] = alt;
                res.push_back(std::move(s));
            }
        }
    }
    return res;
}

std::vector<TypoCandidate> PinyinParser::generate_typo_candidates(
    const std::string& raw,
    const std::vector<std::pair<char, char>>& user_confusions) {
    std::vector<TypoCandidate> out;
    if (raw.size() < 3 || raw.size() > 24) return out;
    std::unordered_set<std::string> seen = {raw};

    auto push_if_new = [&](const std::string& cand, double cost) {
        if (cand.size() >= 2 && seen.insert(cand).second) {
            out.push_back({cand, cost});
        }
    };

    // 1. Duplicate keystroke collapse (e.g. "niihao" -> "nihao", "zhonggguo" -> "zhongguo")
    for (size_t i = 0; i + 1 < raw.size(); ++i) {
        if (raw[i] == raw[i + 1]) {
            push_if_new(raw.substr(0, i) + raw.substr(i + 1), 0.75);
        }
    }

    // 2. Adjacent character transposition (e.g. "shijain" -> "shijian", "nihoa" -> "nihao")
    for (size_t i = 0; i + 1 < raw.size(); ++i) {
        if (raw[i] == raw[i + 1]) continue;
        std::string t = raw;
        std::swap(t[i], t[i + 1]);
        push_if_new(t, 0.85);
    }

    // 3. Personalized user key-confusion substitutions
    for (const auto& [from, to] : user_confusions) {
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == from) {
                std::string t = raw;
                t[i] = to;
                push_if_new(t, 0.90);
            }
        }
    }

    // 4. Full QWERTY keyboard adjacent-key substitution (e.g. "nihap" -> "nihao" since p is next to o!)
    static const char* kNeighbors[26] = {
        "sqwz",   // a
        "vghn",   // b
        "xdfv",   // c
        "serfcx", // d
        "wsdr",   // e
        "drtgvc", // f
        "ftyhbv", // g
        "gyujnb", // h
        "ujko",   // i
        "huikmn", // j
        "jiolm",  // k
        "kop",    // l
        "njk",    // m
        "bhjm",   // n
        "iklp",   // o
        "ol",     // p
        "wa",     // q
        "edft",   // r
        "awedxz", // s
        "rfgy",   // t
        "yhji",   // u
        "cfgb",   // v
        "qase",   // w
        "zsdc",   // x
        "tghu",   // y
        "asx"     // z
    };
    for (size_t i = 0; i < raw.size() && out.size() < 28; ++i) {
        char c = raw[i];
        if (c < 'a' || c > 'z') continue;
        for (const char* p = kNeighbors[c - 'a']; *p; ++p) {
            std::string t = raw;
            t[i] = *p;
            // Prioritize variants that actually improve full-pinyin segmentability
            auto segs = segment(t, 1);
            if (!segs.empty() && segs[0].is_pure_full) {
                push_if_new(t, 1.05);
            }
        }
    }

    // 5. Missing-letter recovery (e.g. "wmen" -> "women", "zhonggu" -> "zhongguo", "shjia" -> "shijian")
    static const char kInsertVowels[] = {'o', 'i', 'a', 'e', 'u', 'n', 'g'};
    for (size_t i = 1; i <= raw.size() && out.size() < 36; ++i) {
        // Focus insertion after an unsegmented consonant or at trailing boundary
        if (i < raw.size() && (raw[i - 1] == 'a' || raw[i - 1] == 'e' || raw[i - 1] == 'i' || raw[i - 1] == 'o' || raw[i - 1] == 'u'))
            continue;
        for (char ins : kInsertVowels) {
            std::string t = raw.substr(0, i) + ins + raw.substr(i);
            auto segs = segment(t, 1);
            if (!segs.empty() && segs[0].is_pure_full) {
                push_if_new(t, 1.25);
            }
        }
    }

    std::sort(out.begin(), out.end(), [](const TypoCandidate& a, const TypoCandidate& b) {
        return a.edit_cost < b.edit_cost;
    });
    if (out.size() > 18) out.resize(18);
    return out;
}

} // namespace cime
