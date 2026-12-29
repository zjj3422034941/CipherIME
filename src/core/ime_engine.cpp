#include "core/ime_engine.hpp"
#include "core/double_pinyin.hpp"
#include "core/v_mode_eval.hpp"
#include "security/crypto_vault.hpp"
#include "common/utf_utils.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace cime {

namespace {

bool is_stop_particle(const std::string& w) {
    static const std::unordered_set<std::string> stops = {
        "的", "了", "着", "过", "地", "得", "吗", "呢", "吧", "啊", "哦", "嗯",
        "我", "你", "他", "她", "它", "这", "那", "我的", "你的", "他的", "她的",
        "一个", "一下", "一些", "很", "非常", "太", "真", "也", "都", "就", "才"
    };
    return stops.count(w) > 0;
}

} // namespace

IMEEngine::IMEEngine(Lexicon& lexicon, HabitEngine& habits, AppConfig& config)
    : lexicon_(lexicon), habits_(habits), config_(config) {}

void IMEEngine::set_context(SceneType scene, bool auto_sensitive_window) {
    active_scene_ = config_.auto_scene_detect ? scene : config_.manual_scene_override;
    auto_sensitive_window_ = config_.auto_detect_password_win && auto_sensitive_window;
}

void IMEEngine::invalidate_cache() {
    lru_list_.clear();
    lru_map_.clear();
    ++cache_epoch_;
}

void IMEEngine::push_context_word(const std::string& word) {
    if (word.empty()) return;
    prev2_ = prev1_;
    prev1_ = word;
    ctx_window_.push_back(word);
    if (ctx_window_.size() > 6) ctx_window_.erase(ctx_window_.begin());
    invalidate_cache();
}

std::string IMEEngine::semantic_head(size_t skip) const {
    size_t found = 0;
    for (auto it = ctx_window_.rbegin(); it != ctx_window_.rend(); ++it) {
        if (is_stop_particle(*it)) continue;
        if (found == skip) return *it;
        ++found;
    }
    return (skip == 0) ? prev1_ : prev2_;
}

std::string IMEEngine::make_cache_key(const std::string& raw_input, SceneType scene) const {
    std::string k;
    k.reserve(raw_input.size() + 48);
    k += raw_input;
    k.push_back('|');
    k += prev1_;
    k.push_back('|');
    k += semantic_head(0);
    k.push_back('|');
    k += std::to_string((int)scene);
    k.push_back('|');
    k += std::to_string((int)config_.pinyin_scheme);
    k.push_back('|');
    k += std::to_string(cache_epoch_);
    return k;
}

void IMEEngine::reset_composition(bool clear_context) {
    raw_input_.clear();
    raw_cursor_ = 0;
    display_pinyin_.clear();
    committed_prefix_.clear();
    committed_prefix_syl_.clear();
    partial_stack_.clear();
    candidates_.clear();
    assoc_candidates_.clear();
    in_assoc_mode_ = false;
    page_index_ = 0;
    selected_in_page_ = 0;
    if (clear_context) {
        prev1_.clear();
        prev2_.clear();
        ctx_window_.clear();
        invalidate_cache();
    }
}

void IMEEngine::build_viterbi_sentence(const Segmentation& seg,
                                      const std::string& raw_input,
                                      SceneType scene,
                                      int64_t now_ts,
                                      std::vector<Candidate>& out_cands) const {
    const size_t L = seg.syllables.size();
    if (L < 2 || L > 16) return;

    struct Node {
        double best_score = -1e18;
        int prev_node = -1;
        std::string word;
        std::string syl_py;
        int segments = 0;
    };

    std::vector<Node> dp(L + 1);
    dp[0].best_score = 0.0;
    std::string sem_h = semantic_head(0);

    for (size_t i = 0; i < L; ++i) {
        if (dp[i].best_score <= -1e17) continue;
        std::string prev_w = (i == 0) ? prev1_ : dp[i].word;
        std::string prev2_w = (i == 0) ? prev2_ : (dp[i].prev_node >= 0 ? dp[dp[i].prev_node].word : prev1_);

        size_t max_span = std::min<size_t>(5, L - i);
        for (size_t span = 1; span <= max_span; ++span) {
            std::string span_syl, span_full, span_init;
            bool any_abbrev = false;
            for (size_t k = 0; k < span; ++k) {
                if (k) span_syl.push_back('\'');
                span_syl += seg.syllables[i + k];
                span_full += seg.syllables[i + k];
                span_init.push_back(seg.syllables[i + k][0]);
                if (seg.is_abbrev[i + k]) any_abbrev = true;
            }

            std::vector<std::pair<std::string, double>> span_opts;
            constexpr double kLogNorm = 17.5;
            if (!any_abbrev) {
                auto hits = lexicon_.lookup_syllables(span_syl, span == 1 ? 6 : 4);
                for (const auto& h : hits) {
                    uint32_t bg = lexicon_.bigram_weight(prev_w, h.word);
                    if (i == 0 && !sem_h.empty() && sem_h != prev_w) {
                        bg = std::max(bg, lexicon_.bigram_weight(sem_h, h.word));
                    }
                    auto sb = habits_.score_candidate(std::string(h.word), span_full, h.log_freq, bg,
                                                      prev_w, prev2_w, scene, config_.decay_half_life_days, now_ts);
                    double word_logp = (sb.s_base - kLogNorm)
                                       + 0.48 * (sb.s_user + sb.s_ctx + sb.s_scene + sb.s_recency - sb.p_neg)
                                       + (span >= 2 ? 0.85 : -1.25);
                    span_opts.push_back({std::string(h.word), word_logp});
                }
                auto uhits = habits_.match_user_words_full(span_full);
                for (const auto& u : uhits) {
                    auto sb = habits_.score_candidate(u.word, span_full, 12.0, 0,
                                                      prev_w, prev2_w, scene, config_.decay_half_life_days, now_ts);
                    double word_logp = (12.0 - kLogNorm) + 0.55 * (sb.s_user + sb.s_scene + sb.s_ctx) + 1.5;
                    span_opts.push_back({u.word, word_logp});
                }
            } else if (span >= 2) {
                auto ihits = lexicon_.lookup_initials(span_init, 3);
                for (const auto& h : ihits) {
                    auto sb = habits_.score_candidate(std::string(h.word), span_init, h.log_freq, 0,
                                                      prev_w, prev2_w, scene, config_.decay_half_life_days, now_ts);
                    double word_logp = (h.log_freq - kLogNorm - 1.5) + 0.4 * (sb.s_user + sb.s_scene);
                    span_opts.push_back({std::string(h.word), word_logp});
                }
            }

            if (span_opts.empty()) continue;
            auto best_it = std::max_element(span_opts.begin(), span_opts.end(),
                                            [](const auto& a, const auto& b) { return a.second < b.second; });
            double cand_sc = dp[i].best_score + best_it->second;
            if (cand_sc > dp[i + span].best_score) {
                dp[i + span].best_score = cand_sc;
                dp[i + span].prev_node = (int)i;
                dp[i + span].word = best_it->first;
                dp[i + span].syl_py = span_syl;
                dp[i + span].segments = dp[i].segments + 1;
            }
        }
    }

    if (dp[L].best_score > -1e17 && dp[L].segments >= 2) {
        std::vector<std::string> parts_w, parts_p;
        int cur = (int)L;
        while (cur > 0 && dp[cur].prev_node >= 0) {
            parts_w.push_back(dp[cur].word);
            parts_p.push_back(dp[cur].syl_py);
            cur = dp[cur].prev_node;
        }
        std::reverse(parts_w.begin(), parts_w.end());
        std::reverse(parts_p.begin(), parts_p.end());

        Candidate c;
        bool all_single_chars = true;
        for (size_t i = 0; i < parts_w.size(); ++i) {
            if (utf8_char_count(parts_w[i]) >= 2) all_single_chars = false;
            c.text += parts_w[i];
            if (i) c.syl_pinyin.push_back('\'');
            c.syl_pinyin += parts_p[i];
        }
        c.consumed_syllables = L;
        c.consumed_raw_chars = raw_input.size();
        c.tag = CandidateTag::Sentence;
        c.is_multi_segment = true;
        double per_syl_logp = dp[L].best_score / (double)L;
        double mapped_score = 27.5 + 2.0 * per_syl_logp - (all_single_chars ? 2.0 : 0.0);
        c.breakdown.s_base = mapped_score;
        c.breakdown.total = mapped_score;
        out_cands.push_back(std::move(c));
    }
}

std::vector<Candidate> IMEEngine::query_candidates(const std::string& raw_input,
                                                   SceneType scene,
                                                   int64_t now_ts) {
    auto t0 = std::chrono::steady_clock::now();

    // Fast LRU cache lookup when using real-time timestamp (now_ts == 0)
    std::string ckey;
    if (now_ts == 0 && raw_input != "rq" && raw_input != "sj" && raw_input != "xq") {
        ckey = make_cache_key(raw_input, scene);
        auto it = lru_map_.find(ckey);
        if (it != lru_map_.end()) {
            lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
            display_pinyin_ = it->second->display_py;
            last_query_us_ = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            return it->second->cands;
        }
    }

    if (now_ts == 0) now_ts = HabitEngine::current_epoch_sec();

    std::vector<Candidate> pool;
    std::unordered_map<std::string, size_t> dedup;

    auto add_candidate = [&](Candidate&& c) {
        auto it = dedup.find(c.text);
        if (it == dedup.end()) {
            dedup[c.text] = pool.size();
            pool.push_back(std::move(c));
        } else {
            auto& ex = pool[it->second];
            if (c.breakdown.total > ex.breakdown.total) {
                ex = std::move(c);
            }
        }
    };

    // Layer 0A: Sogou v-mode / '=' Math Calculator & Chinese Financial Currency Converter
    if (config_.enable_v_mode && !raw_input.empty() && (raw_input[0] == 'v' || raw_input[0] == '=')) {
        auto vres = VModeEvaluator::evaluate(raw_input);
        if (!vres.empty()) {
            display_pinyin_ = raw_input;
            for (size_t i = 0; i < vres.size(); ++i) {
                Candidate c;
                c.text = vres[i].text;
                c.syl_pinyin = raw_input;
                c.consumed_raw_chars = raw_input.size();
                c.tag = CandidateTag::CustomMacro;
                c.breakdown.s_user = 40.0 - 0.5 * (double)i;
                c.breakdown.total = c.breakdown.s_user;
                add_candidate(std::move(c));
            }
            Candidate en;
            en.text = raw_input;
            en.consumed_raw_chars = raw_input.size();
            en.tag = CandidateTag::EnglishMix;
            en.breakdown.total = 1.0;
            add_candidate(std::move(en));
            last_query_us_ = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            return pool;
        }
    }

    // Layer 0B: Dynamic Macros (rq/sj/xq) & Custom User Phrases
    // Short abbreviations (rq/sj/xq) take top priority; full-pinyin words (shijian/riqi) sit right below #1 exact word
    auto macros = habits_.lookup_custom_phrases(raw_input);
    const bool is_full_word_macro = (raw_input == "shijian" || raw_input == "riqi" ||
                                     raw_input == "xingqi" || raw_input == "jintian");
    const double macro_base = is_full_word_macro ? 26.5 : 38.0;
    for (size_t mi = 0; mi < macros.size(); ++mi) {
        Candidate c;
        c.text = macros[mi].first;
        c.syl_pinyin = raw_input;
        c.consumed_raw_chars = raw_input.size();
        c.tag = CandidateTag::CustomMacro;
        c.breakdown.s_user = macro_base - 0.5 * (double)mi;
        c.breakdown.total = c.breakdown.s_user;
        add_candidate(std::move(c));
    }

    // Double Pinyin expansion (if user enabled Xiaohe / Ziranma / Sogou Double Pinyin)
    std::vector<Segmentation> segs;
    if (config_.pinyin_scheme != DoublePinyinScheme::FullPinyin) {
        auto decoded = DoublePinyin::decode_to_full_pinyin(raw_input, config_.pinyin_scheme);
        for (const auto& d : decoded) {
            auto sub_segs = PinyinParser::segment(d, 2);
            for (auto& ss : sub_segs) {
                ss.raw_consumed = raw_input.size();
                segs.push_back(std::move(ss));
            }
        }
    } else {
        segs = PinyinParser::segment(raw_input, 5);
    }

    if (!segs.empty()) {
        display_pinyin_ = segs[0].display_pinyin;
    } else {
        display_pinyin_ = raw_input;
    }

    // Extract true semantic head words (skips stop-particles like 的/了/我的) for contextual disambiguation!
    const std::string sem_h1 = semantic_head(0);
    const std::string sem_h2 = semantic_head(1);

    auto push_lex = [&](const LexMatch& m, size_t consumed_syls, size_t consumed_raw,
                        double tier_bonus, CandidateTag default_tag) {
        std::string w(m.word);
        // Combine direct prev1 bigram + semantic head bigram (e.g., "挡住了我的" -> sem_h1="挡住" -> "视线"!)
        uint32_t bg_direct = lexicon_.bigram_weight(prev1_, m.word);
        uint32_t bg_sem1   = (!sem_h1.empty() && sem_h1 != prev1_) ? lexicon_.bigram_weight(sem_h1, m.word) : 0;
        uint32_t bg_sem2   = (!sem_h2.empty() && sem_h2 != prev1_ && sem_h2 != sem_h1)
                                 ? (uint32_t)(lexicon_.bigram_weight(sem_h2, m.word) * 0.65)
                                 : 0;
        uint32_t bg = std::max({bg_direct, bg_sem1, bg_sem2});

        auto sb = habits_.score_candidate(w, raw_input, m.log_freq, bg, prev1_, prev2_,
                                          scene, config_.decay_half_life_days, now_ts);
        // Extra semantic disambiguation boost when strong contextual collocation matches
        if (bg >= 15000) {
            sb.s_ctx += 3.6;
            sb.total += 3.6;
        }
        sb.total += tier_bonus;

        Candidate c;
        c.text = std::move(w);
        c.syl_pinyin = std::string(m.syl_pinyin);
        c.consumed_syllables = consumed_syls;
        c.consumed_raw_chars = consumed_raw;
        c.breakdown = sb;
        if (habits_.is_user_created(c.text)) c.tag = CandidateTag::UserCreated;
        else if (sb.s_user + sb.s_scene + sb.s_ctx >= 4.5) c.tag = CandidateTag::HabitPromoted;
        else c.tag = default_tag;
        add_candidate(std::move(c));
    };

    bool has_strong_exact = false;

    // Layer 1: Exact & Ambiguous Full-Pinyin matches across top segmentations (xian -> 先/现/线/西安, fangan -> 方案/反感)
    // Also match exact English/mixed-script domain terms (e.g. deepseek -> DeepSeek, chatgpt -> ChatGPT)
    if (config_.pinyin_scheme == DoublePinyinScheme::FullPinyin && raw_input.size() >= 2) {
        auto fhits = lexicon_.lookup_full(raw_input, 8);
        for (const auto& m : fhits) {
            bool has_ascii = false;
            for (unsigned char ch : m.word) { if (ch < 128) { has_ascii = true; break; } }
            if (has_ascii) {
                has_strong_exact = true;
                push_lex(m, 0, raw_input.size(), 19.5, CandidateTag::Normal);
            }
        }
    }

    const bool primary_is_single_syl = (!segs.empty() && segs[0].is_pure_full && segs[0].syllables.size() == 1);
    for (size_t si = 0; si < segs.size(); ++si) {
        const auto& seg = segs[si];
        double seg_penalty = (si == 0) ? 0.0 : (primary_is_single_syl ? -2.2 * (double)si : -0.65 * (double)si);

        if (seg.is_pure_full) {
            auto shits = lexicon_.lookup_syllables(seg.display_pinyin, 24);
            if (!shits.empty()) has_strong_exact = true;
            for (const auto& m : shits) {
                push_lex(m, seg.syllables.size(), raw_input.size(), 18.0 + seg_penalty, CandidateTag::Normal);
            }

            // Fuzzy syllable expansion (configurable by user)
            if (seg.syllables.size() <= 3) {
                std::vector<std::vector<std::string>> expanded;
                bool has_fuzzy = false;
                for (const auto& s : seg.syllables) {
                    auto f = PinyinParser::expand_fuzzy_syllable(s, config_.fuzzy);
                    if (f.size() > 1) has_fuzzy = true;
                    expanded.push_back(std::move(f));
                }
                if (has_fuzzy) {
                    std::vector<std::string> combos = {""};
                    for (size_t k = 0; k < expanded.size(); ++k) {
                        std::vector<std::string> next_c;
                        for (const auto& pre : combos) {
                            for (const auto& opt : expanded[k]) {
                                next_c.push_back(k == 0 ? opt : (pre + "'" + opt));
                                if (next_c.size() >= 16) break;
                            }
                            if (next_c.size() >= 16) break;
                        }
                        combos = std::move(next_c);
                    }
                    for (const auto& fpy : combos) {
                        if (fpy == seg.display_pinyin) continue;
                        auto fhits = lexicon_.lookup_syllables(fpy, 8);
                        for (const auto& m : fhits) {
                            push_lex(m, seg.syllables.size(), raw_input.size(), 12.0 + seg_penalty, CandidateTag::Normal);
                        }
                    }
                }
            }
        }

        // Exact user-learned words matching full pinyin
        for (const auto& u : habits_.match_user_words_full(seg.full_joined)) {
            has_strong_exact = true;
            auto sb = habits_.score_candidate(u.word, raw_input, 9.5, 0, prev1_, prev2_,
                                              scene, config_.decay_half_life_days, now_ts);
            sb.total += 19.0 + seg_penalty;
            Candidate c;
            c.text = u.word;
            c.syl_pinyin = u.syl_pinyin;
            c.consumed_syllables = seg.syllables.size();
            c.consumed_raw_chars = raw_input.size();
            c.breakdown = sb;
            c.tag = u.is_user_created ? CandidateTag::UserCreated : CandidateTag::HabitPromoted;
            add_candidate(std::move(c));
        }

        // Layer 3: Initials / Mixed-pinyin match (ONLY when input is abbreviated/mixed!)
        if (!seg.is_pure_full && seg.initials.size() >= 2) {
            auto syl_prefixes_match = [&](std::string_view word_syl_py) -> bool {
                if (word_syl_py.empty()) return false;
                size_t start = 0;
                for (size_t k = 0; k < seg.syllables.size(); ++k) {
                    auto ap = word_syl_py.find('\'', start);
                    std::string_view wsyl = (ap == std::string_view::npos)
                                                ? word_syl_py.substr(start)
                                                : word_syl_py.substr(start, ap - start);
                    if (wsyl.empty() || wsyl.size() < seg.syllables[k].size() ||
                        wsyl.substr(0, seg.syllables[k].size()) != seg.syllables[k]) {
                        return false;
                    }
                    if (ap == std::string_view::npos) {
                        if (k + 1 < seg.syllables.size()) return false;
                        break;
                    }
                    start = ap + 1;
                }
                return true;
            };

            auto init_variants = PinyinParser::expand_fuzzy_initials(seg.initials, config_.fuzzy);
            for (size_t vi = 0; vi < init_variants.size(); ++vi) {
                double fpen = (vi == 0) ? 0.0 : -1.5;
                bool is_exact_init_query = (raw_input == seg.initials);
                double init_tier = is_exact_init_query ? 15.0 : 12.0;

                auto ihits = lexicon_.lookup_initials(init_variants[vi], is_exact_init_query ? 24 : 10);
                for (const auto& m : ihits) {
                    if (!is_exact_init_query && !syl_prefixes_match(m.syl_pinyin)) continue;
                    push_lex(m, seg.syllables.size(), raw_input.size(), init_tier + seg_penalty + fpen, CandidateTag::Normal);
                }

                for (const auto& u : habits_.match_user_words_initials(init_variants[vi])) {
                    if (!is_exact_init_query && !syl_prefixes_match(u.syl_pinyin)) continue;
                    auto sb = habits_.score_candidate(u.word, raw_input, 9.0, 0, prev1_, prev2_,
                                                      scene, config_.decay_half_life_days, now_ts);
                    sb.total += (is_exact_init_query ? 16.5 : 13.0) + seg_penalty + fpen;
                    Candidate c;
                    c.text = u.word;
                    c.syl_pinyin = u.syl_pinyin;
                    c.consumed_syllables = seg.syllables.size();
                    c.consumed_raw_chars = raw_input.size();
                    c.breakdown = sb;
                    c.tag = u.is_user_created ? CandidateTag::UserCreated : CandidateTag::HabitPromoted;
                    add_candidate(std::move(c));
                }
            }
        }
    }

    // Layer 2: Viterbi Full-Sentence Decoder (multi-syllable continuous input)
    if (!segs.empty() && segs[0].syllables.size() >= 2) {
        std::vector<Candidate> sent_cands;
        build_viterbi_sentence(segs[0], raw_input, scene, now_ts, sent_cands);
        for (auto& sc : sent_cands) {
            if (segs[0].is_pure_full && sc.breakdown.total >= 21.0) has_strong_exact = true;
            add_candidate(std::move(sc));
        }

        // Layer 6A: Partial-prefix words (for partial selection, capped cleanly below full-length matches)
        const auto& s0 = segs[0];
        size_t consumed_chars = 0;
        std::string pre_syl;
        for (size_t k = 0; k + 1 < s0.syllables.size() && k < 4; ++k) {
            if (k) pre_syl.push_back('\'');
            pre_syl += s0.syllables[k];
            consumed_chars += s0.syllables[k].size();
            auto phits = lexicon_.lookup_syllables(pre_syl, 3);
            for (const auto& m : phits) {
                double bonus = (k == 0) ? -5.5 : (0.5 + 1.2 * (double)k);
                push_lex(m, k + 1, consumed_chars, bonus, CandidateTag::Normal);
                if (k == 0) {
                    auto it = dedup.find(std::string(m.word));
                    if (it != dedup.end() && pool[it->second].consumed_raw_chars < raw_input.size()) {
                        pool[it->second].breakdown.total = std::min(pool[it->second].breakdown.total, 14.0);
                    }
                }
            }
        }
    }

    // Layer 4A: Prefix Long-Word / Mid-Syllable Completion (e.g. "yiji" -> "已经", "zhonggu" -> "中国")
    if (raw_input.size() >= 3 && config_.pinyin_scheme == DoublePinyinScheme::FullPinyin) {
        std::string clean_raw;
        for (char c : raw_input) if (c >= 'a' && c <= 'z') clean_raw.push_back(c);
        size_t typed_syls = segs.empty() ? 2 : segs[0].syllables.size();
        auto pref_hits = lexicon_.lookup_prefix(clean_raw, 10);
        for (const auto& m : pref_hits) {
            int extra_chars = std::max(0, (int)m.char_count - (int)typed_syls);
            double domain_strip = (m.from_domain_pack || m.from_hot_pack) ? -3.0 : 0.0;
            double pref_tier = (extra_chars == 0 ? 13.5 : 11.5 - 1.6 * (double)extra_chars) + domain_strip;
            push_lex(m, 0, raw_input.size(), pref_tier, CandidateTag::PrefixComplete);
        }
        for (const auto& u : habits_.match_user_words_prefix(clean_raw)) {
            auto sb = habits_.score_candidate(u.word, raw_input, 7.5, 0, prev1_, prev2_,
                                              scene, config_.decay_half_life_days, now_ts);
            sb.total += 12.0;
            Candidate c;
            c.text = u.word;
            c.syl_pinyin = u.syl_pinyin;
            c.consumed_raw_chars = raw_input.size();
            c.breakdown = sb;
            c.tag = CandidateTag::PrefixComplete;
            add_candidate(std::move(c));
        }
    }

    // Layer 5: Smart Typo Correction (ONLY when exact full-pinyin is absent/weak -> 0% over-correction on valid pinyin!)
    if (config_.enable_typo_correction && config_.pinyin_scheme == DoublePinyinScheme::FullPinyin &&
        !has_strong_exact && raw_input.size() >= 3) {
        auto typos = PinyinParser::generate_typo_candidates(raw_input, habits_.top_typo_pairs());
        for (const auto& tc : typos) {
            auto thits = lexicon_.lookup_full(tc.pinyin, 4);
            for (const auto& m : thits) {
                double typo_tier = 15.5 - 2.2 * tc.edit_cost;
                push_lex(m, 0, raw_input.size(), typo_tier, CandidateTag::TypoCorrected);
            }
        }
    }

    // Layer 4B: Live In-Composition Forward Association
    if (config_.post_commit_association && !pool.empty()) {
        const Candidate* best_full = nullptr;
        for (const auto& c : pool) {
            if (c.consumed_raw_chars == raw_input.size() &&
                c.tag != CandidateTag::CustomMacro &&
                c.tag != CandidateTag::EnglishMix &&
                c.tag != CandidateTag::PrefixComplete &&
                c.tag != CandidateTag::TypoCorrected &&
                utf8_char_count(c.text) <= 5) {
                if (!best_full || c.breakdown.total > best_full->breakdown.total) {
                    best_full = &c;
                }
            }
        }
        if (best_full) {
            std::string base_text = best_full->text;
            std::string base_syl = best_full->syl_pinyin;
            double base_tot = best_full->breakdown.total;
            auto chars = utf8_split_chars(base_text);

            std::vector<std::pair<std::string, double>> fwd;
            std::unordered_set<std::string> fwd_seen;

            auto gather_fwd = [&](const std::string& key, double scale) {
                for (const auto& [nxt, sc] : habits_.predict_next_words(key, "", scene, config_.decay_half_life_days, 4, now_ts)) {
                    if (fwd_seen.insert(nxt).second) fwd.push_back({nxt, (sc + 8.0) * scale});
                }
                for (const auto& bm : lexicon_.lookup_bigrams(key, 6)) {
                    if (bm.weight < 8000 && scale < 0.9) continue;
                    std::string nxt(bm.next_word);
                    if (fwd_seen.insert(nxt).second) {
                        fwd.push_back({nxt, std::log1p((double)bm.weight) * scale});
                    }
                }
            };

            gather_fwd(base_text, 1.0);
            if (fwd.size() < 3 && chars.size() >= 3) {
                gather_fwd(chars[chars.size() - 2] + chars[chars.size() - 1], 0.85);
            }
            if (fwd.size() < 3 && chars.size() >= 2) {
                gather_fwd(chars.back(), 0.72);
            }

            std::sort(fwd.begin(), fwd.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            int added = 0;
            for (const auto& [nxt, fsc] : fwd) {
                if (utf8_char_count(base_text) + utf8_char_count(nxt) > 7) continue;
                Candidate ac;
                ac.text = base_text + nxt;
                ac.syl_pinyin = base_syl;
                ac.consumed_raw_chars = raw_input.size();
                ac.tag = CandidateTag::Association;
                double cap = (fsc >= 10.0) ? 26.8 : 23.5;
                double assoc_score = std::min(base_tot - 2.2 - 0.45 * added, cap - 0.45 * added);
                if (fsc >= 9.0) assoc_score = std::max(assoc_score, 22.0 - 0.4 * added);
                ac.breakdown.s_ctx = fsc;
                ac.breakdown.total = assoc_score;
                add_candidate(std::move(ac));
                if (++added >= 3) break;
            }
        }
    }

    // Layer 6B: Mixed English Whitelist + Raw English fallback
    for (const auto& tok : habits_.match_english_whitelist(raw_input)) {
        Candidate c;
        c.text = tok;
        c.consumed_raw_chars = raw_input.size();
        c.tag = CandidateTag::EnglishMix;
        c.breakdown.s_user = 10.5;
        c.breakdown.total = 10.5;
        add_candidate(std::move(c));
    }

    if (!raw_input.empty()) {
        Candidate en;
        en.text = raw_input;
        en.consumed_raw_chars = raw_input.size();
        en.tag = CandidateTag::EnglishMix;
        en.breakdown.total = 1.0;
        add_candidate(std::move(en));
    }

    std::sort(pool.begin(), pool.end(), [](const Candidate& a, const Candidate& b) {
        return a.breakdown.total > b.breakdown.total;
    });
    if (pool.size() > 45) pool.resize(45);

    // Insert into LRU cache (cap 64)
    if (!ckey.empty()) {
        lru_list_.push_front({ckey, display_pinyin_, pool});
        lru_map_[ckey] = lru_list_.begin();
        if (lru_list_.size() > 64) {
            lru_map_.erase(lru_list_.back().key);
            lru_list_.pop_back();
        }
    }

    last_query_us_ = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    return pool;
}

void IMEEngine::rebuild_candidates(int64_t now_ts) {
    if (raw_input_.empty()) {
        candidates_.clear();
        display_pinyin_.clear();
        page_index_ = 0;
        selected_in_page_ = 0;
        return;
    }
    in_assoc_mode_ = false;
    assoc_candidates_.clear();
    candidates_ = query_candidates(raw_input_, active_scene_, now_ts);
    page_index_ = 0;
    selected_in_page_ = 0;
}

void IMEEngine::enter_association_mode(int64_t now_ts) {
    assoc_candidates_.clear();
    in_assoc_mode_ = false;
    if (!config_.post_commit_popup || prev1_.empty()) return;
    if (now_ts == 0) now_ts = HabitEngine::current_epoch_sec();

    std::unordered_map<std::string, double> merged;
    auto collect_for_key = [&](const std::string& key, const std::string& p2, double scale) {
        for (const auto& [w, sc] : habits_.predict_next_words(key, p2, active_scene_,
                                                              config_.decay_half_life_days, 12, now_ts)) {
            merged[w] = std::max(merged[w], (sc + 8.0) * scale);
        }
        for (const auto& bm : lexicon_.lookup_bigrams(key, 15)) {
            std::string w(bm.next_word);
            auto sb = habits_.score_candidate(w, "", std::log1p((double)bm.weight) * 0.75, bm.weight,
                                              key, p2, active_scene_, config_.decay_half_life_days, now_ts);
            merged[w] = std::max(merged[w], sb.total * scale);
        }
    };

    collect_for_key(prev1_, prev2_, 1.0);
    auto chars = utf8_split_chars(prev1_);
    if (merged.size() < 6 && chars.size() >= 3) {
        collect_for_key(chars[chars.size() - 2] + chars[chars.size() - 1], "", 0.80);
    }
    if (merged.size() < 6 && chars.size() >= 2) {
        collect_for_key(chars.back(), "", 0.65);
    }
    if (merged.empty()) return;

    std::vector<std::pair<std::string, double>> ranked(merged.begin(), merged.end());
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (ranked.size() > 15) ranked.resize(15);

    for (const auto& [w, sc] : ranked) {
        Candidate c;
        c.text = w;
        c.tag = CandidateTag::Association;
        c.breakdown.s_ctx = sc;
        c.breakdown.total = sc;
        assoc_candidates_.push_back(std::move(c));
    }
    in_assoc_mode_ = !assoc_candidates_.empty();
    page_index_ = 0;
    selected_in_page_ = 0;
}

std::string IMEEngine::finalize_output(const std::string& plain_text) {
    if (!config_.cipher_output_mode || plain_text.empty()) return plain_text;
    std::string cipher;
    if (CryptoVault::encrypt_text(plain_text, config_.session_passphrase, config_.cipher_format, cipher)) {
        return cipher;
    }
    return plain_text;
}

std::string IMEEngine::commit_candidate_at(size_t global_index, int64_t now_ts) {
    if (now_ts == 0) now_ts = HabitEngine::current_epoch_sec();
    bool zt = is_zero_trace();

    if (in_assoc_mode_) {
        if (global_index >= assoc_candidates_.size()) return {};
        std::string chosen = assoc_candidates_[global_index].text;
        habits_.record_commit(chosen, "", "", prev1_, prev2_, active_scene_, zt, now_ts);
        if (!zt) push_context_word(chosen);
        last_commit_word_ = chosen;
        last_commit_raw_pinyin_.clear();
        last_commit_ts_ = now_ts;
        pending_backspace_count_ = 0;
        enter_association_mode(now_ts);
        return finalize_output(chosen);
    }

    if (global_index >= candidates_.size()) return {};
    Candidate chosen = candidates_[global_index];

    if (global_index > 0 && !candidates_.empty() &&
        candidates_[0].consumed_raw_chars == chosen.consumed_raw_chars &&
        candidates_[0].tag != CandidateTag::CustomMacro) {
        habits_.record_skip(raw_input_, candidates_[0].text, chosen.text, zt, now_ts);
    }

    if (!correction_target_word_.empty() &&
        correction_target_pinyin_ == raw_input_ &&
        correction_target_word_ != chosen.text) {
        habits_.record_backspace_correction(raw_input_, correction_target_word_, chosen.text, zt, now_ts);
        correction_target_word_.clear();
        correction_target_pinyin_.clear();
    }

    // Partial segment commit (pushes onto undoable partial_stack_!)
    size_t consumed = chosen.consumed_raw_chars;
    if (consumed > 0 && consumed < raw_input_.size()) {
        size_t next_pos = consumed;
        while (next_pos < raw_input_.size() && raw_input_[next_pos] == '\'') ++next_pos;
        partial_stack_.push_back({chosen.text, chosen.syl_pinyin, raw_input_.substr(0, next_pos)});
        committed_prefix_ += chosen.text;
        if (!committed_prefix_syl_.empty() && !chosen.syl_pinyin.empty()) committed_prefix_syl_.push_back('\'');
        committed_prefix_syl_ += chosen.syl_pinyin;

        raw_input_ = raw_input_.substr(next_pos);
        raw_cursor_ = raw_input_.size();
        rebuild_candidates(now_ts);
        return {};
    }

    // Complete commit
    std::string final_word = committed_prefix_ + chosen.text;
    std::string final_syl = committed_prefix_syl_;
    if (!final_syl.empty() && !chosen.syl_pinyin.empty()) final_syl.push_back('\'');
    final_syl += chosen.syl_pinyin;
    std::string orig_raw = raw_input_;
    bool was_multi = (!partial_stack_.empty()) || chosen.is_multi_segment;

    if (chosen.tag == CandidateTag::EnglishMix) {
        habits_.record_english_token(final_word, zt, now_ts);
    } else if (chosen.tag != CandidateTag::CustomMacro) {
        habits_.record_commit(final_word, final_syl, orig_raw, prev1_, prev2_, active_scene_, zt, now_ts);
        if (was_multi && !final_syl.empty()) {
            habits_.record_composed_phrase(final_word, final_syl, active_scene_, zt, now_ts);
        }
    }

    if (!zt && chosen.tag != CandidateTag::EnglishMix && chosen.tag != CandidateTag::CustomMacro) {
        push_context_word(final_word);
    } else {
        invalidate_cache();
    }

    last_commit_word_ = final_word;
    last_commit_raw_pinyin_ = orig_raw;
    last_commit_ts_ = now_ts;
    pending_backspace_count_ = 0;

    raw_input_.clear();
    raw_cursor_ = 0;
    display_pinyin_.clear();
    committed_prefix_.clear();
    committed_prefix_syl_.clear();
    partial_stack_.clear();
    candidates_.clear();
    page_index_ = 0;
    selected_in_page_ = 0;

    if (chosen.tag != CandidateTag::EnglishMix && chosen.tag != CandidateTag::CustomMacro) {
        enter_association_mode(now_ts);
    }
    return finalize_output(final_word);
}

KeyActionResult IMEEngine::on_letter(char ch) {
    KeyActionResult res;
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '\'') {
        if (in_assoc_mode_) {
            in_assoc_mode_ = false;
            assoc_candidates_.clear();
        }
        if (raw_input_.size() < 48) {
            char lc = (ch >= 'A' && ch <= 'Z') ? (char)(ch - 'A' + 'a') : ch;
            raw_cursor_ = std::min(raw_cursor_, raw_input_.size());
            raw_input_.insert(raw_input_.begin() + (ptrdiff_t)raw_cursor_, lc);
            ++raw_cursor_;
            rebuild_candidates();
        }
        res.consumed = true;
        res.ui_changed = true;
    }
    return res;
}

KeyActionResult IMEEngine::on_v_mode_char(char ch) {
    KeyActionResult res;
    if (!config_.enable_v_mode) return res;
    if (raw_input_.size() < 48) {
        raw_cursor_ = std::min(raw_cursor_, raw_input_.size());
        raw_input_.insert(raw_input_.begin() + (ptrdiff_t)raw_cursor_, ch);
        ++raw_cursor_;
        rebuild_candidates();
    }
    res.consumed = true;
    res.ui_changed = true;
    return res;
}

KeyActionResult IMEEngine::on_move_pinyin_cursor(int delta) {
    KeyActionResult res;
    if (!is_composing() || raw_input_.empty()) return res;
    int next = (int)raw_cursor_ + delta;
    next = std::clamp(next, 0, (int)raw_input_.size());
    raw_cursor_ = (size_t)next;
    res.consumed = true;
    res.ui_changed = true;
    return res;
}

KeyActionResult IMEEngine::on_backspace() {
    KeyActionResult res;
    if (in_assoc_mode_) {
        in_assoc_mode_ = false;
        assoc_candidates_.clear();
        res.consumed = false;
        res.ui_changed = true;
    }

    if (!raw_input_.empty() && raw_cursor_ > 0) {
        raw_input_.erase(raw_input_.begin() + (ptrdiff_t)(raw_cursor_ - 1));
        --raw_cursor_;
        if (raw_input_.empty() && committed_prefix_.empty()) {
            candidates_.clear();
            display_pinyin_.clear();
        } else {
            rebuild_candidates();
        }
        res.consumed = true;
        res.ui_changed = true;
        return res;
    }

    // Undo ONLY the last partial committed segment back into editable pinyin (just like Sogou!)
    if (!partial_stack_.empty()) {
        PartialSeg last = std::move(partial_stack_.back());
        partial_stack_.pop_back();
        committed_prefix_.clear();
        committed_prefix_syl_.clear();
        for (const auto& ps : partial_stack_) {
            committed_prefix_ += ps.text;
            if (!committed_prefix_syl_.empty() && !ps.syl_py.empty()) committed_prefix_syl_.push_back('\'');
            committed_prefix_syl_ += ps.syl_py;
        }
        raw_input_ = last.raw_slice + raw_input_;
        raw_cursor_ = last.raw_slice.size();
        rebuild_candidates();
        res.consumed = true;
        res.ui_changed = true;
        return res;
    }

    // Monitor rapid backspace right after commit for negative feedback
    int64_t now = HabitEngine::current_epoch_sec();
    if (!last_commit_word_.empty() && !last_commit_raw_pinyin_.empty() && (now - last_commit_ts_) <= 5) {
        ++pending_backspace_count_;
        if (pending_backspace_count_ >= utf8_char_count(last_commit_word_)) {
            correction_target_word_ = last_commit_word_;
            correction_target_pinyin_ = last_commit_raw_pinyin_;
            last_commit_word_.clear();
            pending_backspace_count_ = 0;
        }
    }
    return res;
}

KeyActionResult IMEEngine::on_space() {
    KeyActionResult res;
    if (in_assoc_mode_) {
        in_assoc_mode_ = false;
        assoc_candidates_.clear();
        res.consumed = false;
        res.ui_changed = true;
        return res;
    }
    if (!is_composing()) return res;

    size_t idx = (size_t)(page_index_ * config_.page_size + selected_in_page_);
    std::string out = commit_candidate_at(idx);
    res.consumed = true;
    res.commit_text = std::move(out);
    res.ui_changed = true;
    return res;
}

KeyActionResult IMEEngine::on_enter() {
    KeyActionResult res;
    if (in_assoc_mode_) {
        in_assoc_mode_ = false;
        assoc_candidates_.clear();
        res.consumed = false;
        res.ui_changed = true;
        return res;
    }
    if (!is_composing()) return res;

    std::string plain = committed_prefix_ + raw_input_;
    if (committed_prefix_.empty()) {
        habits_.record_english_token(raw_input_, is_zero_trace());
    }
    reset_composition(false);
    res.consumed = true;
    res.commit_plain = plain;
    res.commit_text = finalize_output(plain);
    res.ui_changed = true;
    return res;
}

KeyActionResult IMEEngine::on_escape() {
    KeyActionResult res;
    if (!is_popup_visible()) return res;
    reset_composition(false);
    res.consumed = true;
    res.ui_changed = true;
    return res;
}

KeyActionResult IMEEngine::on_digit(int digit_1_to_9) {
    KeyActionResult res;
    if (!is_popup_visible()) return res;
    if (digit_1_to_9 < 1 || digit_1_to_9 > config_.page_size) {
        if (in_assoc_mode_) {
            in_assoc_mode_ = false;
            assoc_candidates_.clear();
            res.ui_changed = true;
        }
        return res;
    }
    return on_select_page_index(digit_1_to_9 - 1);
}

KeyActionResult IMEEngine::on_select_page_index(int idx_in_page) {
    KeyActionResult res;
    const auto& list = all_candidates();
    size_t global_idx = (size_t)(page_index_ * config_.page_size + idx_in_page);
    if (global_idx >= list.size()) {
        if (in_assoc_mode_) {
            in_assoc_mode_ = false;
            assoc_candidates_.clear();
            res.ui_changed = true;
        }
        return res;
    }
    res.consumed = true;
    res.commit_plain = list[global_idx].text;
    res.commit_text = commit_candidate_at(global_idx);
    res.ui_changed = true;
    return res;
}

KeyActionResult IMEEngine::on_page_prev() {
    KeyActionResult res;
    if (!is_popup_visible()) return res;
    if (page_index_ > 0) {
        --page_index_;
        selected_in_page_ = 0;
        res.ui_changed = true;
    }
    res.consumed = true;
    return res;
}

KeyActionResult IMEEngine::on_page_next() {
    KeyActionResult res;
    if (!is_popup_visible()) return res;
    const auto& list = all_candidates();
    int total_pages = (int)((list.size() + config_.page_size - 1) / config_.page_size);
    if (page_index_ + 1 < total_pages) {
        ++page_index_;
        selected_in_page_ = 0;
        res.ui_changed = true;
    }
    res.consumed = true;
    return res;
}

KeyActionResult IMEEngine::on_move_selection(int delta) {
    KeyActionResult res;
    if (!is_popup_visible()) return res;
    const auto& list = all_candidates();
    if (list.empty()) return res;

    int page_start = page_index_ * config_.page_size;
    int page_len = std::min(config_.page_size, (int)list.size() - page_start);
    int next = selected_in_page_ + delta;
    if (next < 0) {
        if (page_index_ > 0) {
            --page_index_;
            selected_in_page_ = config_.page_size - 1;
        }
    } else if (next >= page_len) {
        int total_pages = (int)((list.size() + config_.page_size - 1) / config_.page_size);
        if (page_index_ + 1 < total_pages) {
            ++page_index_;
            selected_in_page_ = 0;
        }
    } else {
        selected_in_page_ = next;
    }
    res.consumed = true;
    res.ui_changed = true;
    return res;
}

KeyActionResult IMEEngine::on_punctuation(char p) {
    KeyActionResult res;
    std::string prefix_out;
    if (is_composing()) {
        size_t idx = (size_t)(page_index_ * config_.page_size + selected_in_page_);
        prefix_out = commit_candidate_at(idx);
        in_assoc_mode_ = false;
        assoc_candidates_.clear();
        res.consumed = true;
        res.ui_changed = true;
    } else if (in_assoc_mode_) {
        in_assoc_mode_ = false;
        assoc_candidates_.clear();
        res.ui_changed = true;
    }

    if (!config_.cn_punctuation) {
        if (!prefix_out.empty()) res.commit_text = prefix_out + std::string(1, p);
        return res;
    }

    const char* mapped = nullptr;
    switch (p) {
        case ',': mapped = "，"; break;
        case '.': mapped = "。"; break;
        case '?': mapped = "？"; break;
        case '!': mapped = "！"; break;
        case ':': mapped = "："; break;
        case ';': mapped = "；"; break;
        case '(': mapped = "（"; break;
        case ')': mapped = "）"; break;
        case '<': mapped = "《"; break;
        case '>': mapped = "》"; break;
        case '\\': mapped = "、"; break;
        case '"':
            mapped = open_dquote_ ? "“" : "”";
            open_dquote_ = !open_dquote_;
            break;
        case '\'':
            mapped = open_squote_ ? "‘" : "’";
            open_squote_ = !open_squote_;
            break;
        default: break;
    }

    if (mapped) {
        res.consumed = true;
        res.commit_text = prefix_out + (config_.cipher_output_mode ? finalize_output(mapped) : std::string(mapped));
        res.ui_changed = true;
    } else if (!prefix_out.empty()) {
        res.commit_text = prefix_out + std::string(1, p);
    }
    return res;
}

IMEStateSnapshot IMEEngine::snapshot() const {
    IMEStateSnapshot s;
    s.active = is_popup_visible();
    s.is_association_mode = in_assoc_mode_;
    s.committed_prefix = committed_prefix_;
    // Show visible '|' caret when cursor is inside raw_input_ (mid-pinyin editing!)
    if (!raw_input_.empty() && raw_cursor_ < raw_input_.size()) {
        s.display_pinyin = raw_input_.substr(0, raw_cursor_) + "|" + raw_input_.substr(raw_cursor_);
    } else {
        s.display_pinyin = display_pinyin_;
    }
    s.raw_pinyin = raw_input_;
    s.raw_cursor = raw_cursor_;
    s.last_query_us = last_query_us_;
    s.active_scene = active_scene_;
    s.zero_trace_active = is_zero_trace();
    s.cipher_output_active = config_.cipher_output_mode;

    const auto& list = all_candidates();
    if (!list.empty()) {
        s.total_pages = (int)((list.size() + config_.page_size - 1) / config_.page_size);
        s.page_index = std::clamp(page_index_, 0, std::max(0, s.total_pages - 1));
        s.selected_in_page = selected_in_page_;
        size_t start = (size_t)(s.page_index * config_.page_size);
        size_t end = std::min(list.size(), start + (size_t)config_.page_size);
        for (size_t i = start; i < end; ++i) {
            s.page_candidates.push_back(list[i]);
        }
    }
    return s;
}

} // namespace cime
