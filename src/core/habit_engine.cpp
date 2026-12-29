#include "core/habit_engine.hpp"
#include "security/dpapi_storage.hpp"
#include "common/utf_utils.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

namespace cime {

namespace {

constexpr double kLn2 = 0.6931471805599453;

void write_u32(std::vector<uint8_t>& b, uint32_t v) {
    size_t o = b.size();
    b.resize(o + 4);
    std::memcpy(b.data() + o, &v, 4);
}
void write_u64(std::vector<uint8_t>& b, uint64_t v) {
    size_t o = b.size();
    b.resize(o + 8);
    std::memcpy(b.data() + o, &v, 8);
}
void write_f64(std::vector<uint8_t>& b, double v) {
    size_t o = b.size();
    b.resize(o + 8);
    std::memcpy(b.data() + o, &v, 8);
}
void write_str(std::vector<uint8_t>& b, const std::string& s) {
    uint32_t len = (uint32_t)s.size();
    write_u32(b, len);
    b.insert(b.end(), s.begin(), s.end());
}

struct Reader {
    const uint8_t* ptr;
    size_t size;
    size_t pos = 0;

    bool read_u32(uint32_t& v) {
        if (pos + 4 > size) return false;
        std::memcpy(&v, ptr + pos, 4);
        pos += 4;
        return true;
    }
    bool read_u64(uint64_t& v) {
        if (pos + 8 > size) return false;
        std::memcpy(&v, ptr + pos, 8);
        pos += 8;
        return true;
    }
    bool read_f64(double& v) {
        if (pos + 8 > size) return false;
        std::memcpy(&v, ptr + pos, 8);
        pos += 8;
        return true;
    }
    bool read_str(std::string& s) {
        uint32_t len = 0;
        if (!read_u32(len) || pos + len > size || len > 65536) return false;
        s.assign(reinterpret_cast<const char*>(ptr + pos), len);
        pos += len;
        return true;
    }
};

} // namespace

HabitEngine::HabitEngine() {
    // Seed a few practical default custom phrases & English tech tokens
    custom_phrases_["cime"] = "密语输入法 CipherIME";
    custom_phrases_["yx"] = "user@example.com";
    int64_t now = current_epoch_sec();
    for (const char* tok : {"API", "JSON", "HTTP", "SQL", "Git", "Bug", "TODO", "OK", "CPU", "RAM", "UI", "VSCode"}) {
        std::string low = tok;
        std::transform(low.begin(), low.end(), low.begin(), ::tolower);
        english_whitelist_[low] = {tok, {2.0, now}};
    }
}

int64_t HabitEngine::current_epoch_sec() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

double HabitEngine::decay_factor(int64_t last_ts, int64_t now_ts, double half_life_days) {
    if (last_ts <= 0 || now_ts <= last_ts || half_life_days <= 0.1) return 1.0;
    double dt_days = (double)(now_ts - last_ts) / 86400.0;
    return std::exp(-kLn2 * dt_days / half_life_days);
}

void HabitEngine::derive_pinyin_keys(const std::string& syl_pinyin, std::string& full_out, std::string& init_out) {
    full_out.clear();
    init_out.clear();
    bool at_start = true;
    for (char c : syl_pinyin) {
        if (c == '\'' || c == ' ') {
            at_start = true;
        } else if (c >= 'a' && c <= 'z') {
            full_out.push_back(c);
            if (at_start) {
                init_out.push_back(c);
                at_start = false;
            }
        } else if (c >= 'A' && c <= 'Z') {
            char lc = (char)(c - 'A' + 'a');
            full_out.push_back(lc);
            if (at_start) {
                init_out.push_back(lc);
                at_start = false;
            }
        }
    }
}

ScoreBreakdown HabitEngine::score_candidate(
    const std::string& word,
    const std::string& raw_pinyin,
    double base_log_freq,
    uint32_t base_bigram_weight,
    const std::string& prev1,
    const std::string& prev2,
    SceneType scene,
    double half_life_days,
    int64_t now_ts) const {
    if (now_ts == 0) now_ts = current_epoch_sec();

    ScoreBreakdown sb;
    // 1. Base dictionary score
    sb.s_base = base_log_freq;

    // 2. Personal long-term frequency + user-created boost + pin boost + recency
    // Damped S-curve for count==1 so a single accidental click never permanently hijacks #1,
    // while confirmed intentional uses (count >= 2) reliably promote the word!
    auto wit = words_.find(word);
    if (wit != words_.end()) {
        const auto& u = wit->second;
        double d = decay_factor(u.last_ts, now_ts, half_life_days);
        double eff_cnt = u.count * d;
        double damp = (eff_cnt < 1.5) ? 0.35 : 1.0;
        sb.s_user = damp * 2.85 * std::log1p(eff_cnt) + u.pinned_boost;
        if (u.is_user_created) sb.s_user += 4.2;

        // 5. Short-term burst recency boost (decays with 12-hour half-life, damped on single click)
        double dt_hours = (now_ts > u.last_ts) ? ((double)(now_ts - u.last_ts) / 3600.0) : 0.0;
        sb.s_recency = damp * 3.0 * std::exp(-kLn2 * dt_hours / 12.0) * std::min(1.0, u.count / 2.0);
    }

    // 3. Context score (personal trigram + personal bigram + base bigram)
    double ctx_signal = 0.0;
    if (!prev1.empty()) {
        std::string bkey = prev1 + "\t" + word;
        auto bit = bigrams_.find(bkey);
        if (bit != bigrams_.end()) {
            ctx_signal += bit->second.count * decay_factor(bit->second.last_ts, now_ts, half_life_days);
        }
        if (!prev2.empty()) {
            std::string tkey = prev2 + "\t" + prev1 + "\t" + word;
            auto tit = trigrams_.find(tkey);
            if (tit != trigrams_.end()) {
                ctx_signal += 2.4 * tit->second.count * decay_factor(tit->second.last_ts, now_ts, half_life_days);
            }
        }
    }
    sb.s_ctx = 4.4 * std::log1p(ctx_signal) + (base_bigram_weight > 0 ? 0.95 * std::log1p((double)base_bigram_weight) : 0.0);

    // 4. Scene-specific habit profile score
    int si = std::clamp((int)scene, 0, 4);
    auto sit = scene_words_[si].find(word);
    if (sit != scene_words_[si].end()) {
        double d = decay_factor(sit->second.last_ts, now_ts, half_life_days);
        sb.s_scene = 4.5 * std::log1p(sit->second.count * d);
    }

    // 6. Implicit negative feedback (skip + backspace-retype correction)
    if (!raw_pinyin.empty()) {
        std::string key = raw_pinyin + "\t" + word;
        auto skit = skip_penalties_.find(key);
        if (skit != skip_penalties_.end()) {
            double d = decay_factor(skit->second.last_ts, now_ts, half_life_days);
            sb.p_neg += 2.8 * std::log1p(skit->second.count * d);
        }
        auto rtit = retype_penalties_.find(key);
        if (rtit != retype_penalties_.end()) {
            double d = decay_factor(rtit->second.last_ts, now_ts, half_life_days);
            sb.p_neg += 9.5 * std::log1p(rtit->second.count * d);
        }
    }

    sb.total = sb.s_base + sb.s_user + sb.s_ctx + sb.s_scene + sb.s_recency - sb.p_neg;
    return sb;
}

std::vector<UserWordEntry> HabitEngine::match_user_words_full(const std::string& full_py) const {
    std::vector<UserWordEntry> out;
    if (full_py.empty()) return out;
    for (const auto& [w, entry] : words_) {
        if (!entry.full_pinyin.empty() && entry.full_pinyin == full_py) {
            out.push_back(entry);
        }
    }
    return out;
}

std::vector<UserWordEntry> HabitEngine::match_user_words_initials(const std::string& initials) const {
    std::vector<UserWordEntry> out;
    if (initials.size() < 2) return out;
    for (const auto& [w, entry] : words_) {
        if (!entry.initials.empty() && entry.initials == initials) {
            out.push_back(entry);
        }
    }
    return out;
}

std::vector<UserWordEntry> HabitEngine::match_user_words_prefix(const std::string& prefix) const {
    std::vector<UserWordEntry> out;
    if (prefix.size() < 3) return out;
    for (const auto& [w, entry] : words_) {
        if (entry.full_pinyin.size() > prefix.size() &&
            entry.full_pinyin.compare(0, prefix.size(), prefix) == 0) {
            out.push_back(entry);
        }
    }
    return out;
}

std::vector<std::pair<std::string, double>> HabitEngine::predict_next_words(
    const std::string& prev1,
    const std::string& prev2,
    SceneType scene,
    double half_life_days,
    size_t limit,
    int64_t now_ts) const {
    if (prev1.empty()) return {};
    if (now_ts == 0) now_ts = current_epoch_sec();

    std::unordered_map<std::string, double> scores;
    std::string bprefix = prev1 + "\t";
    for (const auto& [k, ct] : bigrams_) {
        if (k.size() > bprefix.size() && k.compare(0, bprefix.size(), bprefix) == 0) {
            std::string nxt = k.substr(bprefix.size());
            double d = decay_factor(ct.last_ts, now_ts, half_life_days);
            scores[nxt] += 5.0 * std::log1p(ct.count * d);
        }
    }

    if (!prev2.empty()) {
        std::string tprefix = prev2 + "\t" + prev1 + "\t";
        for (const auto& [k, ct] : trigrams_) {
            if (k.size() > tprefix.size() && k.compare(0, tprefix.size(), tprefix) == 0) {
                std::string nxt = k.substr(tprefix.size());
                double d = decay_factor(ct.last_ts, now_ts, half_life_days);
                scores[nxt] += 8.5 * std::log1p(ct.count * d);
            }
        }
    }

    int si = std::clamp((int)scene, 0, 4);
    for (auto& [w, sc] : scores) {
        auto sit = scene_words_[si].find(w);
        if (sit != scene_words_[si].end()) {
            sc += 2.0 * std::log1p(sit->second.count * decay_factor(sit->second.last_ts, now_ts, half_life_days));
        }
    }

    std::vector<std::pair<std::string, double>> ranked(scores.begin(), scores.end());
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (ranked.size() > limit) ranked.resize(limit);
    return ranked;
}

void HabitEngine::record_commit(const std::string& word,
                                const std::string& syl_pinyin,
                                const std::string& raw_input,
                                const std::string& prev1,
                                const std::string& prev2,
                                SceneType scene,
                                bool zero_trace,
                                int64_t now_ts) {
    if (zero_trace || word.empty()) return;
    if (now_ts == 0) now_ts = current_epoch_sec();

    ++total_commits_;
    size_t nchars = utf8_char_count(word);
    total_chars_ += nchars;

    // Update daily counter, 6-hour active slot, and rolling typing speed (chars/min)
    std::time_t tt = (std::time_t)now_ts;
    std::tm lt{};
    localtime_s(&lt, &tt);
    uint32_t ymd = (uint32_t)((lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday);
    if (today_ymd_ != ymd) {
        today_ymd_ = ymd;
        today_chars_ = 0;
    }
    today_chars_ += nchars;
    slot_chars_[(lt.tm_hour / 6) % 4] += nchars;

    recent_speed_log_.push_back({now_ts, (uint32_t)nchars});
    while (!recent_speed_log_.empty() && (now_ts - recent_speed_log_.front().first) > 60) {
        recent_speed_log_.erase(recent_speed_log_.begin());
    }
    uint64_t win_chars = 0;
    for (const auto& p : recent_speed_log_) win_chars += p.second;
    if (recent_speed_log_.size() >= 2) {
        int64_t span = std::max<int64_t>(5, now_ts - recent_speed_log_.front().first);
        last_cpm_ = (uint32_t)std::min<uint64_t>(300, (win_chars * 60) / (uint64_t)span);
    } else if (win_chars > 0 && last_cpm_ == 0) {
        last_cpm_ = (uint32_t)std::max<uint64_t>(18, win_chars * 12);
    }

    int si = std::clamp((int)scene, 0, 4);
    ++scene_commits_[si];

    auto& u = words_[word];
    if (u.word.empty()) u.word = word;
    if (!syl_pinyin.empty() && u.syl_pinyin.empty()) {
        u.syl_pinyin = syl_pinyin;
        derive_pinyin_keys(syl_pinyin, u.full_pinyin, u.initials);
    } else if (!raw_input.empty() && u.full_pinyin.empty()) {
        u.full_pinyin = raw_input;
    }
    u.count = u.count * decay_factor(u.last_ts, now_ts, 30.0) + 1.0;
    u.last_ts = now_ts;

    auto& sc = scene_words_[si][word];
    sc.count = sc.count * decay_factor(sc.last_ts, now_ts, 30.0) + 1.0;
    sc.last_ts = now_ts;

    if (!prev1.empty()) {
        auto& bg = bigrams_[prev1 + "\t" + word];
        bg.count = bg.count * decay_factor(bg.last_ts, now_ts, 30.0) + 1.0;
        bg.last_ts = now_ts;

        if (!prev2.empty()) {
            auto& tg = trigrams_[prev2 + "\t" + prev1 + "\t" + word];
            tg.count = tg.count * decay_factor(tg.last_ts, now_ts, 30.0) + 1.0;
            tg.last_ts = now_ts;
        }
    }

    // Choosing a word reduces any prior skip/retype penalty on it
    if (!raw_input.empty()) {
        std::string key = raw_input + "\t" + word;
        if (auto it = skip_penalties_.find(key); it != skip_penalties_.end()) {
            it->second.count *= 0.4;
            if (it->second.count < 0.2) skip_penalties_.erase(it);
        }
    }

    dirty_ = true;
}

void HabitEngine::record_skip(const std::string& raw_pinyin,
                              const std::string& skipped_word,
                              const std::string& chosen_word,
                              bool zero_trace,
                              int64_t now_ts) {
    if (zero_trace || raw_pinyin.empty() || skipped_word.empty() || skipped_word == chosen_word) return;
    if (now_ts == 0) now_ts = current_epoch_sec();

    auto& sp = skip_penalties_[raw_pinyin + "\t" + skipped_word];
    sp.count = sp.count * decay_factor(sp.last_ts, now_ts, 30.0) + 1.0;
    sp.last_ts = now_ts;
    dirty_ = true;
}

void HabitEngine::record_backspace_correction(const std::string& raw_pinyin,
                                              const std::string& wrong_word,
                                              const std::string& right_word,
                                              bool zero_trace,
                                              int64_t now_ts) {
    if (zero_trace || raw_pinyin.empty() || wrong_word.empty() || wrong_word == right_word) return;
    if (now_ts == 0) now_ts = current_epoch_sec();

    auto& rp = retype_penalties_[raw_pinyin + "\t" + wrong_word];
    rp.count = rp.count * decay_factor(rp.last_ts, now_ts, 30.0) + 2.0;
    rp.last_ts = now_ts;

    // Also slightly reinforce the corrected word
    auto& u = words_[right_word];
    if (u.word.empty()) u.word = right_word;
    u.count += 1.5;
    u.last_ts = now_ts;
    dirty_ = true;
}

bool HabitEngine::record_composed_phrase(const std::string& word,
                                         const std::string& syl_pinyin,
                                         SceneType scene,
                                         bool zero_trace,
                                         int64_t now_ts) {
    if (zero_trace || word.empty() || syl_pinyin.empty()) return false;
    size_t chars = utf8_char_count(word);
    if (chars < 2 || chars > 8) return false;
    if (now_ts == 0) now_ts = current_epoch_sec();

    auto& n = new_word_nursery_[word];
    n.first = syl_pinyin;
    n.second += 1;

    // Promote to personal lexicon on 2nd occurrence!
    if (n.second >= 2) {
        auto& u = words_[word];
        u.word = word;
        u.syl_pinyin = syl_pinyin;
        derive_pinyin_keys(syl_pinyin, u.full_pinyin, u.initials);
        u.is_user_created = true;
        u.count = std::max(u.count, 0.0) + 2.5;
        u.last_ts = now_ts;

        int si = std::clamp((int)scene, 0, 4);
        auto& sc = scene_words_[si][word];
        sc.count += 1.5;
        sc.last_ts = now_ts;
        dirty_ = true;
        return true;
    }
    dirty_ = true;
    return false;
}

void HabitEngine::record_english_token(const std::string& token, bool zero_trace, int64_t now_ts) {
    if (zero_trace || token.size() < 2 || token.size() > 32) return;
    if (now_ts == 0) now_ts = current_epoch_sec();
    std::string low = token;
    std::transform(low.begin(), low.end(), low.begin(), ::tolower);
    auto& e = english_whitelist_[low];
    e.first = token;
    e.second.count += 1.0;
    e.second.last_ts = now_ts;
    dirty_ = true;
}

std::vector<std::string> HabitEngine::match_english_whitelist(const std::string& prefix) const {
    if (prefix.size() < 2) return {};
    std::string low = prefix;
    std::transform(low.begin(), low.end(), low.begin(), ::tolower);

    std::vector<std::pair<std::string, double>> hits;
    for (const auto& [k, val] : english_whitelist_) {
        if (k.rfind(low, 0) == 0 && val.second.count >= 2.0) {
            hits.push_back({val.first, val.second.count});
        }
    }
    std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<std::string> out;
    for (size_t i = 0; i < hits.size() && i < 3; ++i) out.push_back(hits[i].first);
    return out;
}

void HabitEngine::record_typo_pair(char typed, char intended, bool zero_trace) {
    if (zero_trace || typed == intended) return;
    uint16_t k = ((uint16_t)(uint8_t)typed << 8) | (uint8_t)intended;
    typo_pairs_[k] += 1;
    dirty_ = true;
}

std::vector<std::pair<char, char>> HabitEngine::top_typo_pairs(size_t limit) const {
    std::vector<std::pair<uint16_t, uint32_t>> items(typo_pairs_.begin(), typo_pairs_.end());
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<std::pair<char, char>> out;
    for (const auto& [k, cnt] : items) {
        if (cnt < 2) break;
        out.push_back({(char)(k >> 8), (char)(k & 0xFF)});
        if (out.size() >= limit) break;
    }
    return out;
}

void HabitEngine::pin_word(const std::string& word, const std::string& syl_pinyin) {
    if (word.empty()) return;
    auto& u = words_[word];
    u.word = word;
    if (!syl_pinyin.empty()) {
        u.syl_pinyin = syl_pinyin;
        derive_pinyin_keys(syl_pinyin, u.full_pinyin, u.initials);
    }
    u.pinned_boost = 15.0;
    u.is_user_created = true;
    u.count = std::max(u.count, 3.0);
    u.last_ts = current_epoch_sec();
    dirty_ = true;
}

void HabitEngine::forget_word(const std::string& word) {
    words_.erase(word);
    new_word_nursery_.erase(word);
    for (int i = 0; i < 5; ++i) scene_words_[i].erase(word);
    for (auto it = bigrams_.begin(); it != bigrams_.end(); ) {
        if (it->first.find(word) != std::string::npos) it = bigrams_.erase(it);
        else ++it;
    }
    dirty_ = true;
}

void HabitEngine::reset_scene(SceneType scene) {
    int si = std::clamp((int)scene, 0, 4);
    scene_words_[si].clear();
    scene_commits_[si] = 0;
    dirty_ = true;
}

void HabitEngine::set_custom_phrase(const std::string& abbr, const std::string& text) {
    if (abbr.empty() || text.empty()) return;
    std::string k = abbr;
    std::transform(k.begin(), k.end(), k.begin(), ::tolower);
    custom_phrases_[k] = text;
    dirty_ = true;
}

void HabitEngine::remove_custom_phrase(const std::string& abbr) {
    std::string k = abbr;
    std::transform(k.begin(), k.end(), k.begin(), ::tolower);
    custom_phrases_.erase(k);
    dirty_ = true;
}

std::vector<std::pair<std::string, std::string>> HabitEngine::lookup_custom_phrases(const std::string& raw_input) const {
    std::vector<std::pair<std::string, std::string>> out;
    if (raw_input.empty()) return out;

    // Built-in dynamic time/date macros like Sogou ("rq", "sj", "xq")
    if (raw_input == "rq" || raw_input == "riqi") {
        std::time_t t = std::time(nullptr);
        std::tm lt{};
        localtime_s(&lt, &t);
        char buf1[32], buf2[48];
        std::snprintf(buf1, sizeof(buf1), "%04d-%02d-%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
        std::snprintf(buf2, sizeof(buf2), "%04d年%d月%d日", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
        out.push_back({buf1, "动态日期"});
        out.push_back({buf2, "中文日期"});
    } else if (raw_input == "sj" || raw_input == "shijian") {
        std::time_t t = std::time(nullptr);
        std::tm lt{};
        localtime_s(&lt, &t);
        char buf1[32], buf2[32];
        std::snprintf(buf1, sizeof(buf1), "%02d:%02d", lt.tm_hour, lt.tm_min);
        std::snprintf(buf2, sizeof(buf2), "%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
        out.push_back({buf1, "当前时间"});
        out.push_back({buf2, "精确时间"});
    } else if (raw_input == "xq" || raw_input == "xingqi") {
        static const char* kDays[] = {"星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"};
        std::time_t t = std::time(nullptr);
        std::tm lt{};
        localtime_s(&lt, &t);
        out.push_back({kDays[lt.tm_wday % 7], "动态星期"});
    }

    auto it = custom_phrases_.find(raw_input);
    if (it != custom_phrases_.end()) {
        out.push_back({it->second, "自定义短语"});
    }
    return out;
}

size_t HabitEngine::import_sogou_txt(const std::wstring& file_path) {
    // Supports common Sogou exported txt formats:
    //   1) 'sou'gou'shu'ru'fa 搜狗输入法
    //   2) sou'gou 搜狗
    //   3) abbr=text (Sogou custom phrase format: yx,1=user@mail.com)
    std::string utf8_path = wide_to_utf8(file_path);
    std::ifstream ifs(file_path.c_str());
    if (!ifs.is_open()) return 0;

    size_t imported = 0;
    std::string line;
    int64_t now = current_epoch_sec();
    while (std::getline(ifs, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        auto eq = line.find('=');
        if (eq != std::string::npos) {
            std::string left = line.substr(0, eq);
            std::string right = line.substr(eq + 1);
            auto comma = left.find(',');
            if (comma != std::string::npos) left = left.substr(0, comma);
            if (!left.empty() && !right.empty()) {
                set_custom_phrase(left, right);
                ++imported;
            }
            continue;
        }

        std::istringstream iss(line);
        std::string a, b;
        if (iss >> a >> b) {
            // Strip leading apostrophe in Sogou format `'zhong'guo 中国`
            if (!a.empty() && a[0] == '\'') a = a.substr(1);
            bool a_is_ascii = std::all_of(a.begin(), a.end(), [](unsigned char c) { return c < 128; });
            std::string py = a_is_ascii ? a : b;
            std::string word = a_is_ascii ? b : a;
            if (!word.empty() && !py.empty()) {
                auto& u = words_[word];
                u.word = word;
                u.syl_pinyin = py;
                derive_pinyin_keys(py, u.full_pinyin, u.initials);
                u.is_user_created = true;
                u.count = std::max(u.count, 3.0);
                u.last_ts = now;
                ++imported;
            }
        }
    }
    if (imported > 0) dirty_ = true;
    return imported;
}

HabitStats HabitEngine::get_stats() const {
    HabitStats st;
    st.total_commits = total_commits_;
    st.total_chars = total_chars_;

    std::time_t now_t = std::time(nullptr);
    std::tm lt{};
    localtime_s(&lt, &now_t);
    uint32_t cur_ymd = (uint32_t)((lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday);
    st.today_chars = (today_ymd_ == cur_ymd) ? today_chars_ : 0;
    st.typing_cpm = last_cpm_;
    int best_slot = lt.tm_hour / 6;
    uint64_t best_val = 0;
    for (int i = 0; i < 4; ++i) {
        st.slot_chars[i] = slot_chars_[i];
        if (slot_chars_[i] > best_val) { best_val = slot_chars_[i]; best_slot = i; }
    }
    st.peak_time_slot = best_slot;

    st.learned_words = words_.size();
    st.bigram_pairs = bigrams_.size();
    st.trigram_pairs = trigrams_.size();
    st.custom_phrases = custom_phrases_.size();
    for (int i = 0; i < 5; ++i) st.scene_commits[i] = scene_commits_[i];
    for (const auto& [w, e] : words_) {
        if (e.is_user_created) ++st.user_created_words;
    }
    return st;
}

std::vector<UserWordEntry> HabitEngine::top_words(size_t limit) const {
    std::vector<UserWordEntry> list;
    list.reserve(words_.size());
    for (const auto& [w, e] : words_) list.push_back(e);
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        return (a.count + a.pinned_boost) > (b.count + b.pinned_boost);
    });
    if (list.size() > limit) list.resize(limit);
    return list;
}

std::vector<UserWordEntry> HabitEngine::recent_user_created(size_t limit) const {
    std::vector<UserWordEntry> list;
    for (const auto& [w, e] : words_) {
        if (e.is_user_created) list.push_back(e);
    }
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.last_ts > b.last_ts; });
    if (list.size() > limit) list.resize(limit);
    return list;
}

std::vector<std::pair<std::string, double>> HabitEngine::top_scene_words(SceneType scene, size_t limit) const {
    int si = std::clamp((int)scene, 0, 4);
    std::vector<std::pair<std::string, double>> out;
    for (const auto& [w, ct] : scene_words_[si]) {
        out.push_back({w, ct.count});
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (out.size() > limit) out.resize(limit);
    return out;
}

bool HabitEngine::is_user_created(const std::string& word) const {
    auto it = words_.find(word);
    return it != words_.end() && it->second.is_user_created;
}

bool HabitEngine::is_habit_promoted(const std::string& word) const {
    auto it = words_.find(word);
    return it != words_.end() && (it->second.count >= 2.0 || it->second.pinned_boost > 0.0);
}

std::vector<uint8_t> HabitEngine::serialize() const {
    std::vector<uint8_t> b;
    b.reserve(4096);
    const char magic[4] = {'H', 'B', 'T', '1'};
    b.insert(b.end(), magic, magic + 4);
    write_u64(b, total_commits_);
    write_u64(b, total_chars_);
    for (int i = 0; i < 5; ++i) write_u64(b, scene_commits_[i]);

    write_u32(b, (uint32_t)words_.size());
    for (const auto& [w, u] : words_) {
        write_str(b, u.word);
        write_str(b, u.syl_pinyin);
        write_f64(b, u.count);
        write_u64(b, (uint64_t)u.last_ts);
        write_f64(b, u.pinned_boost);
        b.push_back(u.is_user_created ? 1 : 0);
    }

    auto write_ct_map = [&](const std::unordered_map<std::string, CountTs>& m) {
        write_u32(b, (uint32_t)m.size());
        for (const auto& [k, v] : m) {
            write_str(b, k);
            write_f64(b, v.count);
            write_u64(b, (uint64_t)v.last_ts);
        }
    };
    write_ct_map(bigrams_);
    write_ct_map(trigrams_);
    for (int i = 0; i < 5; ++i) write_ct_map(scene_words_[i]);
    write_ct_map(skip_penalties_);
    write_ct_map(retype_penalties_);

    write_u32(b, (uint32_t)custom_phrases_.size());
    for (const auto& [k, v] : custom_phrases_) {
        write_str(b, k);
        write_str(b, v);
    }

    write_u32(b, (uint32_t)english_whitelist_.size());
    for (const auto& [k, val] : english_whitelist_) {
        write_str(b, k);
        write_str(b, val.first);
        write_f64(b, val.second.count);
        write_u64(b, (uint64_t)val.second.last_ts);
    }

    write_u32(b, (uint32_t)typo_pairs_.size());
    for (const auto& [k, cnt] : typo_pairs_) {
        write_u32(b, (uint32_t)k);
        write_u32(b, cnt);
    }

    // Optional v2 tail: daily & time-slot stats (backward-compatible!)
    write_u32(b, 0x53543230u); // "ST20"
    write_u32(b, today_ymd_);
    write_u64(b, today_chars_);
    write_u32(b, last_cpm_);
    for (int i = 0; i < 4; ++i) write_u64(b, slot_chars_[i]);
    return b;
}

bool HabitEngine::deserialize(const std::vector<uint8_t>& data) {
    if (data.size() < 4 || std::memcmp(data.data(), "HBT1", 4) != 0) return false;
    Reader r{data.data(), data.size(), 4};

    if (!r.read_u64(total_commits_) || !r.read_u64(total_chars_)) return false;
    for (int i = 0; i < 5; ++i) {
        if (!r.read_u64(scene_commits_[i])) return false;
    }

    words_.clear();
    uint32_t n = 0;
    if (!r.read_u32(n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        UserWordEntry u;
        uint64_t ts = 0;
        if (!r.read_str(u.word) || !r.read_str(u.syl_pinyin) ||
            !r.read_f64(u.count) || !r.read_u64(ts) || !r.read_f64(u.pinned_boost) ||
            r.pos >= r.size) return false;
        u.last_ts = (int64_t)ts;
        u.is_user_created = (r.ptr[r.pos++] != 0);
        derive_pinyin_keys(u.syl_pinyin, u.full_pinyin, u.initials);
        words_[u.word] = std::move(u);
    }

    auto read_ct_map = [&](std::unordered_map<std::string, CountTs>& m) -> bool {
        m.clear();
        uint32_t cnt = 0;
        if (!r.read_u32(cnt)) return false;
        for (uint32_t i = 0; i < cnt; ++i) {
            std::string k;
            CountTs v;
            uint64_t ts = 0;
            if (!r.read_str(k) || !r.read_f64(v.count) || !r.read_u64(ts)) return false;
            v.last_ts = (int64_t)ts;
            m[std::move(k)] = v;
        }
        return true;
    };

    if (!read_ct_map(bigrams_) || !read_ct_map(trigrams_)) return false;
    for (int i = 0; i < 5; ++i) {
        if (!read_ct_map(scene_words_[i])) return false;
    }
    if (!read_ct_map(skip_penalties_) || !read_ct_map(retype_penalties_)) return false;

    custom_phrases_.clear();
    if (!r.read_u32(n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        std::string k, v;
        if (!r.read_str(k) || !r.read_str(v)) return false;
        custom_phrases_[std::move(k)] = std::move(v);
    }

    english_whitelist_.clear();
    if (!r.read_u32(n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        std::string k, tok;
        CountTs ct;
        uint64_t ts = 0;
        if (!r.read_str(k) || !r.read_str(tok) || !r.read_f64(ct.count) || !r.read_u64(ts)) return false;
        ct.last_ts = (int64_t)ts;
        english_whitelist_[std::move(k)] = {std::move(tok), ct};
    }

    typo_pairs_.clear();
    if (!r.read_u32(n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t k = 0, c = 0;
        if (!r.read_u32(k) || !r.read_u32(c)) return false;
        typo_pairs_[(uint16_t)k] = c;
    }

    // Optional v2 tail (if present)
    uint32_t tail_magic = 0;
    if (r.read_u32(tail_magic) && tail_magic == 0x53543230u) {
        r.read_u32(today_ymd_);
        r.read_u64(today_chars_);
        r.read_u32(last_cpm_);
        for (int i = 0; i < 4; ++i) r.read_u64(slot_chars_[i]);
    }

    dirty_ = false;
    return true;
}

bool HabitEngine::save_encrypted(const std::wstring& vault_path) const {
    auto raw = serialize();
    bool ok = SecurityGuard::save_dpapi_file(vault_path, raw);
    secure_wipe(raw);
    if (ok) dirty_ = false;
    return ok;
}

bool HabitEngine::load_encrypted(const std::wstring& vault_path) {
    std::vector<uint8_t> raw;
    if (!SecurityGuard::load_dpapi_file(vault_path, raw)) return false;
    bool ok = deserialize(raw);
    secure_wipe(raw);
    return ok;
}

} // namespace cime
