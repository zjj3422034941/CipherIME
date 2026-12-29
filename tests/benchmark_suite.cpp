#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <string>
#include <vector>

#include "common/config.hpp"
#include "common/utf_utils.hpp"
#include "core/double_pinyin.hpp"
#include "core/habit_engine.hpp"
#include "core/ime_engine.hpp"
#include "core/lexicon.hpp"
#include "core/v_mode_eval.hpp"
#include "platform_win/win32_platform.hpp"

using namespace cime;

namespace {

struct EvalCase {
    std::string category;
    std::vector<std::string> context; // prior committed words
    std::string input;
    std::string expected;
};

int rank_of(const std::vector<Candidate>& cands, const std::string& target) {
    for (size_t i = 0; i < cands.size(); ++i) {
        if (cands[i].text == target) return (int)i + 1; // 1-indexed
    }
    return 0;
}

double percentile(std::vector<double> vals, double p) {
    if (vals.empty()) return 0.0;
    std::sort(vals.begin(), vals.end());
    size_t idx = (size_t)std::min<double>((double)(vals.size() - 1), std::floor(p * (double)(vals.size() - 1)));
    return vals[idx];
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::printf("===================================================================\n");
    std::printf("  CipherIME Professional IME Quality & Performance Benchmark Suite\n");
    std::printf("===================================================================\n\n");

    auto t_load0 = std::chrono::steady_clock::now();
    Lexicon lex;
    lex.discover_packs(resolve_data_path(L"packs"));
    lex.set_pack_enabled("cs", true);
    lex.set_pack_enabled("biology", true);
    double cold_load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_load0).count();
    double mem_mb = Win32Platform::current_memory_mb();

    AppConfig cfg;
    HabitEngine habits;
    IMEEngine ime(lex, habits, cfg);

    // Held-out multi-domain evaluation benchmark (Daily, Office, News, Ambiguity, Context, Long Sentence, Initials, CS, Bio)
    std::vector<EvalCase> corpus = {
        // Daily Chat
        {"日常聊天", {}, "woxiangqu", "我想去"},
        {"日常聊天", {}, "nizaiganma", "你在干嘛"},
        {"日常聊天", {}, "jintiantianqizhenhao", "今天天气真好"},
        {"日常聊天", {}, "woxiangquchihuoguo", "我想去吃火锅"},
        {"日常聊天", {}, "buhaoyisi", "不好意思"},
        {"日常聊天", {}, "meiwenti", "没问题"},
        {"日常聊天", {}, "meiguanxi", "没关系"},
        {"日常聊天", {}, "wobuzhidao", "我不知道"},
        {"日常聊天", {}, "wojuede", "我觉得"},
        {"日常聊天", {}, "xinkule", "辛苦了"},
        // Office & News
        {"办公新闻", {}, "fangan", "方案"},
        {"办公新闻", {}, "shijian", "时间"},
        {"办公新闻", {}, "xuqiu", "需求"},
        {"办公新闻", {}, "pingshen", "评审"},
        {"办公新闻", {}, "zhoubao", "周报"},
        {"办公新闻", {}, "zhongguo", "中国"},
        {"办公新闻", {}, "zhongguoren", "中国人"},
        {"办公新闻", {}, "rengongzhineng", "人工智能"},
        {"办公新闻", {}, "yinsi", "隐私"},
        {"办公新闻", {}, "yiji", "以及"},
        // Ambiguous Segmentation
        {"切分歧义", {}, "xi'an", "西安"},
        {"切分歧义", {}, "xian", "先"},
        {"切分歧义", {}, "fang'an", "方案"},
        {"切分歧义", {}, "shixian", "实现"},
        // Contextual Semantic Disambiguation (exact benchmark scenarios!)
        {"语境消歧", {"我想"}, "qu", "去"},
        {"语境消歧", {"这个问题", "需要"}, "jiejue", "解决"},
        {"语境消歧", {"我们要", "努力"}, "shixian", "实现"},
        {"语境消歧", {"请", "提前"}, "shixian", "事先"},
        {"语境消歧", {"挡住", "了", "我", "的"}, "shixian", "视线"},
        {"语境消歧", {"完成", "任务", "的"}, "shixian", "时限"},
        {"语境消歧", {"请大家"}, "zhuyi", "注意"},
        {"语境消歧", {"银行"}, "zhanghu", "账户"},
        // Long Sentences
        {"长句组词", {}, "jintiantianqibucuo", "今天天气不错"},
        {"长句组词", {}, "woxiangquchihuoguo", "我想去吃火锅"},
        {"长句组词", {}, "jiyincexusuanfa", "基因测序算法"},
        // Initials & Mixed
        {"简拼混拼", {}, "sgsrf", "搜狗输入法"},
        {"简拼混拼", {}, "rgzn", "人工智能"},
        {"简拼混拼", {}, "zgren", "中国人"},
        // Domain Packs (CS & Biology)
        {"专业词库", {}, "fanxiangchuanbo", "反向传播"},
        {"专业词库", {}, "zhuyilijizhi", "注意力机制"},
        {"专业词库", {}, "fenbushishiwu", "分布式事务"},
        {"专业词库", {}, "tuoyanghetanghesuan", "脱氧核糖核酸"},
        {"专业词库", {}, "jiyinbianji", "基因编辑"},
        {"专业词库", {}, "danbaizhizhedie", "蛋白质折叠"},
    };

    int top1 = 0, top3 = 0, top5 = 0;
    std::vector<double> latencies_ms;
    latencies_ms.reserve(corpus.size() * 4);

    std::printf("--- 1. Core Accuracy & Contextual Disambiguation (Fresh User) ---\n");
    for (const auto& ec : corpus) {
        ime.reset_composition(true);
        for (const auto& w : ec.context) ime.push_context_word(w);

        auto t0 = std::chrono::steady_clock::now();
        auto cands = ime.query_candidates(ec.input, SceneType::General);
        double dt = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        latencies_ms.push_back(dt);

        int r = rank_of(cands, ec.expected);
        if (r == 1) ++top1;
        if (r >= 1 && r <= 3) ++top3;
        if (r >= 1 && r <= 5) ++top5;
        if (r != 1) {
            std::printf("  [RANK=%d] (%s) input='%s' expected='%s' got#1='%s'\n",
                        r, ec.category.c_str(), ec.input.c_str(), ec.expected.c_str(),
                        cands.empty() ? "" : cands[0].text.c_str());
        }
    }

    // 2. Typo Correction Accuracy & False-Correction Rate
    std::vector<std::pair<std::string, std::string>> typo_cases = {
        {"nihap", "你好"},       // adjacent key (p -> o)
        {"shijain", "时间"},     // transposition (ai -> ia)
        {"wmen", "我们"},        // missing vowel (o)
        {"zhonggu", "中国"},     // missing trailing vowel / prefix completion
        {"niihao", "你好"},      // duplicate keystroke (ii -> i)
        {"jintiam", "今天"},     // adjacent key (m -> n)
    };
    int typo_hit = 0;
    for (const auto& [inp, exp] : typo_cases) {
        ime.reset_composition(true);
        auto t0 = std::chrono::steady_clock::now();
        auto cands = ime.query_candidates(inp, SceneType::General);
        latencies_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        int r = rank_of(cands, exp);
        if (r >= 1 && r <= 3) ++typo_hit;
        else std::printf("  [TYPO MISS] '%s' expected '%s' got#1='%s'\n",
                         inp.c_str(), exp.c_str(), cands.empty() ? "" : cands[0].text.c_str());
    }

    // False-correction check on valid pinyin (must be 0%)
    std::vector<std::string> valid_checks = {"jintian", "shijian", "fangan", "shixian", "yiji", "nihao", "zhongguo"};
    int false_corr = 0;
    for (const auto& vp : valid_checks) {
        ime.reset_composition(true);
        auto cands = ime.query_candidates(vp, SceneType::General);
        if (!cands.empty() && cands[0].tag == CandidateTag::TypoCorrected) ++false_corr;
    }

    // 3. Double Pinyin (Xiaohe) + v-mode Calculator + Financial Uppercase + Mid-Pinyin Edit + Partial Undo
    cfg.pinyin_scheme = DoublePinyinScheme::Xiaohe;
    ime.invalidate_cache();
    auto sp_cands = ime.query_candidates("nihc", SceneType::General); // ni'hao in Xiaohe!
    bool xiaohe_ok = !sp_cands.empty() && sp_cands[0].text == "你好";
    cfg.pinyin_scheme = DoublePinyinScheme::FullPinyin;
    ime.invalidate_cache();

    auto vm_math = ime.query_candidates("v12*34+56", SceneType::General);
    bool math_ok = !vm_math.empty() && vm_math[0].text == "464";
    auto vm_rmb = ime.query_candidates("v1234.56", SceneType::General);
    bool rmb_ok = !vm_rmb.empty() && vm_rmb[0].text == "壹仟贰佰叁拾肆元伍角陆分";

    // Mid-pinyin cursor edit: type "niha", move left 1 ("nih|a"), insert 'o' -> "nihoa" -> fix, or "nhao" -> move left 3 ("n|hao") -> insert 'i' -> "nihao"!
    ime.reset_composition(true);
    for (char c : std::string("nhao")) ime.on_letter(c);
    ime.on_move_pinyin_cursor(-3);
    ime.on_letter('i');
    auto snap_mid = ime.snapshot();
    bool mid_edit_ok = (snap_mid.raw_pinyin == "nihao" && !snap_mid.page_candidates.empty() && snap_mid.page_candidates[0].text == "你好");

    // Partial-segment undo on Backspace
    ime.reset_composition(true);
    for (char c : std::string("jintiantianqi")) ime.on_letter(c);
    // Select partial "今天" if present, then backspace to undo partial commit
    auto all_c = ime.all_candidates();
    int jt_idx = rank_of(all_c, "今天") - 1;
    bool partial_undo_ok = false;
    if (jt_idx >= 0) {
        ime.commit_candidate_at((size_t)jt_idx);
        bool after_partial = (ime.snapshot().committed_prefix == "今天" && ime.snapshot().raw_pinyin == "tianqi");
        // Move cursor to start of remaining "tianqi" and backspace to undo ONLY "今天"
        ime.on_move_pinyin_cursor(-6);
        ime.on_backspace();
        partial_undo_ok = after_partial && ime.snapshot().committed_prefix.empty() && ime.snapshot().raw_pinyin == "jintiantianqi";
    }

    // 4. Latency P50 / P95 / P99 benchmark (200 cold + warm mixed queries)
    std::vector<double> perf_samples;
    perf_samples.reserve(200);
    for (int i = 0; i < 200; ++i) {
        const auto& ec = corpus[i % corpus.size()];
        if (i < 100) ime.invalidate_cache(); // 100 cold + 100 LRU warm
        auto t0 = std::chrono::steady_clock::now();
        ime.query_candidates(ec.input, SceneType::General);
        perf_samples.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }

    double p50 = percentile(perf_samples, 0.50);
    double p95 = percentile(perf_samples, 0.95);
    double p99 = percentile(perf_samples, 0.99);

    std::printf("\n--- 2. Quantitative Benchmark Report (Measured on This Machine) ---\n");
    std::printf("  Cold Lexicon Load (4 packs):  %.1f ms\n", cold_load_ms);
    std::printf("  Process Working Set RAM:      %.2f MB\n", mem_mb);
    std::printf("  Corpus Size:                  %zu cases (8 domains)\n", corpus.size());
    std::printf("  Top-1 Accuracy:               %.1f%% (%d/%zu)\n", 100.0 * top1 / corpus.size(), top1, corpus.size());
    std::printf("  Top-3 Hit Rate:               %.1f%% (%d/%zu)\n", 100.0 * top3 / corpus.size(), top3, corpus.size());
    std::printf("  Top-5 Hit Rate:               %.1f%% (%d/%zu)\n", 100.0 * top5 / corpus.size(), top5, corpus.size());
    std::printf("  Typo Correction (Top-3):      %.1f%% (%d/%zu)\n", 100.0 * typo_hit / typo_cases.size(), typo_hit, typo_cases.size());
    std::printf("  False-Correction Rate:        %.1f%% (%d/%zu)\n", 100.0 * false_corr / valid_checks.size(), false_corr, valid_checks.size());
    std::printf("  Query Latency P50 / P95 / P99: %.3f ms / %.3f ms / %.3f ms (Target P95 < 10 ms)\n", p50, p95, p99);
    std::printf("  Xiaohe Double Pinyin ('nihc'->你好): %s\n", xiaohe_ok ? "PASS" : "FAIL");
    std::printf("  v-mode Math ('v12*34+56'->464):      %s\n", math_ok ? "PASS" : "FAIL");
    std::printf("  v-mode RMB ('v1234.56'->大写):       %s\n", rmb_ok ? "PASS" : "FAIL");
    std::printf("  Mid-Pinyin Cursor Edit:              %s\n", mid_edit_ok ? "PASS" : "FAIL");
    std::printf("  Partial-Segment Undo on Backspace:   %s\n", partial_undo_ok ? "PASS" : "FAIL");
    std::printf("  Competitors (Sogou/MS/Baidu):        未实测 (external desktop apps not automated)\n");

    bool ok = (top1 * 100 >= (int)corpus.size() * 90) && (typo_hit == (int)typo_cases.size()) &&
              (false_corr == 0) && (p95 < 10.0) && xiaohe_ok && math_ok && rmb_ok && mid_edit_ok && partial_undo_ok;
    std::printf("\n=== Benchmark Gate: %s ===\n", ok ? "ALL PASSED" : "NEEDS TUNING");
    return ok ? 0 : 1;
}
