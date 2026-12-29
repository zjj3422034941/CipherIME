#include <windows.h>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "common/config.hpp"
#include "common/utf_utils.hpp"
#include "core/habit_engine.hpp"
#include "core/ime_engine.hpp"
#include "core/lexicon.hpp"
#include "core/pinyin_parser.hpp"
#include "platform_win/win32_platform.hpp"
#include "security/crypto_vault.hpp"
#include "security/dpapi_storage.hpp"

using namespace cime;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* name, const std::string& detail = "") {
    if (cond) {
        ++g_pass;
        std::printf("[PASS] %s%s%s\n", name, detail.empty() ? "" : " -> ", detail.c_str());
    } else {
        ++g_fail;
        std::printf("[FAIL] %s%s%s\n", name, detail.empty() ? "" : " -> ", detail.c_str());
    }
}

bool contains_cand(const std::vector<Candidate>& cands, const std::string& target, size_t within_top = 10) {
    for (size_t i = 0; i < cands.size() && i < within_top; ++i) {
        if (cands[i].text == target) return true;
    }
    return false;
}

int find_rank(const std::vector<Candidate>& cands, const std::string& target) {
    for (size_t i = 0; i < cands.size(); ++i) {
        if (cands[i].text == target) return (int)i;
    }
    return -1;
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::printf("=== CipherIME Native C++20 Verification Suite ===\n\n");

    // 1. Modular Profession Lexicon Packs discovery & load speed + memory footprint
    Lexicon lex;
    auto t0 = std::chrono::steady_clock::now();
    std::wstring packs_dir = resolve_data_path(L"packs");
    bool loaded = lex.discover_packs(packs_dir);
    double load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    double mem_mb = Win32Platform::current_memory_mb();
    auto all_packs = lex.list_packs();
    check(loaded && all_packs.size() >= 5 && lex.entry_count() > 100000, "Modular profession packs discovery & load",
          std::to_string(all_packs.size()) + " packs discovered (" + std::to_string(lex.enabled_pack_count()) + " active), " +
          std::to_string(lex.entry_count()) + " words in " + std::to_string((int)load_ms) + "ms, RAM=" + std::to_string(mem_mb).substr(0, 5) + " MB");
    check(mem_mb < 40.0, "Low memory footprint (< 40 MB)", std::to_string(mem_mb).substr(0, 5) + " MB");

    AppConfig cfg;
    HabitEngine habits;
    IMEEngine ime(lex, habits, cfg);

    // 2. Sogou-grade Pinyin: Full, Ambiguity, Initials, Mixed, Viterbi Sentence, Fuzzy, Macros
    auto c_jt = ime.query_candidates("jintian", SceneType::General);
    check(!c_jt.empty() && c_jt[0].text == "今天", "Full pinyin 'jintian'", c_jt.empty() ? "" : c_jt[0].text);

    auto c_xian = ime.query_candidates("xi'an", SceneType::General);
    check(contains_cand(c_xian, "西安", 3), "Explicit separator 'xi'an' -> 西安");

    auto c_sgsrf = ime.query_candidates("sgsrf", SceneType::General);
    check(!c_sgsrf.empty() && c_sgsrf[0].text == "搜狗输入法", "Initials 'sgsrf' -> 搜狗输入法",
          c_sgsrf.empty() ? "" : c_sgsrf[0].text);

    auto c_mix = ime.query_candidates("zgren", SceneType::General);
    check(contains_cand(c_mix, "中国人", 3), "Mixed pinyin 'zgren' -> 中国人");

    auto c_sent = ime.query_candidates("jintiantianqizhenhao", SceneType::General);
    check(!c_sent.empty() && c_sent[0].text == "今天天气真好", "Long sentence 'jintiantianqizhenhao'",
          c_sent.empty() ? "" : c_sent[0].text);

    auto c_viterbi = ime.query_candidates("jintiantianqibucuo", SceneType::General);
    std::string vit_dbg;
    for (size_t i = 0; i < c_viterbi.size() && i < 4; ++i) {
        if (i) vit_dbg += " | ";
        vit_dbg += c_viterbi[i].text + "(" + std::to_string(c_viterbi[i].breakdown.total).substr(0, 5) + ")";
    }
    check(!c_viterbi.empty() && c_viterbi[0].text == "今天天气不错", "Unseen Viterbi sentence 'jintiantianqibucuo'", vit_dbg);

    // Spoken fluency & live forward association tests (exact user repro: woxiangqu!)
    auto c_wxq = ime.query_candidates("woxiangqu", SceneType::General);
    std::string wxq_dbg;
    for (size_t i = 0; i < c_wxq.size() && i < 5; ++i) {
        if (i) wxq_dbg += " | ";
        wxq_dbg += c_wxq[i].text;
    }
    check(!c_wxq.empty() && c_wxq[0].text == "我想去" &&
          (contains_cand(c_wxq, "我想去玩", 5) || contains_cand(c_wxq, "我想去吃火锅", 5) || contains_cand(c_wxq, "我想去旅游", 5)),
          "Spoken + live association 'woxiangqu'", wxq_dbg);

    auto c_cuo = ime.query_candidates("cuo", SceneType::General);
    check(!c_cuo.empty() && c_cuo[0].text == "错", "Clean polyphone 'cuo' -> 错 (never 最)",
          c_cuo.empty() ? "" : c_cuo[0].text);

    auto c_nz = ime.query_candidates("nizai", SceneType::General);
    check(!c_nz.empty() && c_nz[0].text == "你在" && contains_cand(c_nz, "你在干嘛", 5),
          "Spoken + live association 'nizai' -> 你在 / 你在干嘛");

    auto c_long_spoken = ime.query_candidates("woxiangquchihuoguo", SceneType::General);
    check(!c_long_spoken.empty() && c_long_spoken[0].text == "我想去吃火锅",
          "Unseen spoken sentence 'woxiangquchihuoguo'",
          c_long_spoken.empty() ? "" : c_long_spoken[0].text);

    auto c_fuz = ime.query_candidates("zongguo", SceneType::General);
    check(contains_cand(c_fuz, "中国", 5), "Fuzzy pinyin z/zh 'zongguo' -> 中国");

    auto c_pref = ime.query_candidates("rengong", SceneType::General);
    check(contains_cand(c_pref, "人工智能", 8), "Prefix completion 'rengong' -> 人工智能");

    auto c_rq = ime.query_candidates("rq", SceneType::General);
    check(!c_rq.empty() && c_rq[0].tag == CandidateTag::CustomMacro && c_rq[0].text.find('-') != std::string::npos,
          "Dynamic date macro 'rq'", c_rq.empty() ? "" : c_rq[0].text);

    // Query latency benchmark
    std::vector<std::string> bench_inputs = {"jintian", "sgsrf", "jintiantianqizhenhao", "rengong", "zongguo", "jb", "wx", "jiami"};
    auto bt0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 80; ++i) {
        ime.query_candidates(bench_inputs[i % bench_inputs.size()], SceneType::General);
    }
    double avg_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - bt0).count() / 80.0;
    check(avg_ms < 3.0, "Sub-3ms query latency benchmark", std::to_string(avg_ms).substr(0, 5) + " ms avg");

    // 3. Default desktop Sogou comfort: popup disappears immediately after commit!
    ime.reset_composition(true);
    for (char ch : std::string("jintian")) ime.on_letter(ch);
    auto sp_clean = ime.on_space();
    check(sp_clean.commit_text == "今天" && !ime.snapshot().active,
          "Desktop Sogou comfort: candidate bar vanishes immediately after commit");

    // Optional opt-in post-commit association popup still works when enabled
    cfg.post_commit_popup = true;
    ime.reset_composition(true);
    for (char ch : std::string("jintian")) ime.on_letter(ch);
    auto sp = ime.on_space();
    auto snap_assoc = ime.snapshot();
    check(sp.commit_text == "今天" && snap_assoc.is_association_mode &&
          contains_cand(snap_assoc.page_candidates, "天气", 5),
          "Opt-in post-commit association after '今天' -> includes '天气'");

    // Chain association commit
    int tq_idx = find_rank(snap_assoc.page_candidates, "天气");
    if (tq_idx >= 0) {
        auto r2 = ime.on_select_page_index(tq_idx);
        auto snap_assoc2 = ime.snapshot();
        check(r2.commit_text == "天气" && snap_assoc2.is_association_mode && !snap_assoc2.page_candidates.empty(),
              "Chained post-commit association after '天气'",
              snap_assoc2.page_candidates.empty() ? "" : snap_assoc2.page_candidates[0].text);
    }
    cfg.post_commit_popup = false;
    ime.reset_composition(true);

    // 4. Deep User Habit Adaptation Tests
    int64_t t_base = 1800000000;

    // 4a. App/Scene Differentiation: 'jb' -> Coding ("脚本") vs Chat ("加班")
    for (int i = 0; i < 6; ++i) {
        habits.record_commit("脚本", "jiao'ben", "jb", "", "", SceneType::Coding, false, t_base + i * 60);
        habits.record_commit("加班", "jia'ban", "jb", "", "", SceneType::Chat, false, t_base + i * 60);
    }
    auto jb_code = ime.query_candidates("jb", SceneType::Coding, t_base + 500);
    auto jb_chat = ime.query_candidates("jb", SceneType::Chat, t_base + 500);
    check(!jb_code.empty() && jb_code[0].text == "脚本", "Scene habit: Coding 'jb' -> #1 脚本",
          jb_code.empty() ? "" : jb_code[0].text);
    check(!jb_chat.empty() && jb_chat[0].text == "加班", "Scene habit: Chat 'jb' -> #1 加班",
          jb_chat.empty() ? "" : jb_chat[0].text);

    // Exact user repro: learned word '首先' (shou'xian) MUST NEVER hijack full pinyin 'shixian' (实现)!
    for (int i = 0; i < 5; ++i) {
        habits.record_commit("首先", "shou'xian", "shouxian", "", "", SceneType::General, false, t_base + 550 + i);
    }
    auto c_sx = ime.query_candidates("shixian", SceneType::General, t_base + 560);
    check(!c_sx.empty() && c_sx[0].text == "实现" && !contains_cand(c_sx, "首先", 10),
          "Full pinyin 'shixian' -> #1 实现 (never hijacked by learned '首先')",
          c_sx.empty() ? "" : c_sx[0].text);

    // 4b. Auto New-Word Discovery (multi-segment phrase -> promoted on 2nd use!)
    bool p1 = habits.record_composed_phrase("密语内核", "mi'yu'nei'he", SceneType::Coding, false, t_base + 600);
    bool p2 = habits.record_composed_phrase("密语内核", "mi'yu'nei'he", SceneType::Coding, false, t_base + 700);
    auto c_mynh = ime.query_candidates("mynh", SceneType::Coding, t_base + 800);
    auto c_full_nw = ime.query_candidates("miyuneihe", SceneType::Coding, t_base + 800);
    check(!p1 && p2 && !c_mynh.empty() && c_mynh[0].text == "密语内核" && c_mynh[0].tag == CandidateTag::UserCreated,
          "Auto new-word discovery '密语内核' via initials 'mynh'");
    check(!c_full_nw.empty() && c_full_nw[0].text == "密语内核",
          "Auto new-word discovery '密语内核' via full 'miyuneihe'");

    // 4c. Personal Context Bigram Association Learning ("跑一下" -> "单测")
    for (int i = 0; i < 4; ++i) {
        habits.record_commit("单测", "dan'ce", "dc", "跑一下", "", SceneType::Coding, false, t_base + 900 + i);
    }
    auto pred = habits.predict_next_words("跑一下", "", SceneType::Coding, 30.0, 5, t_base + 950);
    check(!pred.empty() && pred[0].first == "单测", "Personal context association '跑一下' -> '单测'");

    // 4d. Time Decay (old burst 120 days ago fades vs fresh habit today)
    for (int i = 0; i < 5; ++i) {
        habits.record_commit("旧项目", "jiu'xiang'mu", "xm", "", "", SceneType::General, false, t_base);
    }
    int64_t t_future = t_base + 120LL * 86400LL;
    for (int i = 0; i < 3; ++i) {
        habits.record_commit("新方案", "xin'fang'an", "xm", "", "", SceneType::General, false, t_future);
    }
    auto s_old = habits.score_candidate("旧项目", "xm", 8.0, 0, "", "", SceneType::General, 30.0, t_future);
    auto s_new = habits.score_candidate("新方案", "xm", 8.0, 0, "", "", SceneType::General, 30.0, t_future);
    check(s_new.total > s_old.total, "Time decay: fresh word overtakes 120-day stale word",
          "new=" + std::to_string(s_new.total).substr(0, 5) + " > old=" + std::to_string(s_old.total).substr(0, 5));

    // 4e. Implicit Negative Feedback (skip & backspace-retype correction)
    auto before_neg = ime.query_candidates("ceshi", SceneType::General, t_future);
    if (before_neg.size() >= 2) {
        std::string top0 = before_neg[0].text;
        std::string top1 = before_neg[1].text;
        habits.record_backspace_correction("ceshi", top0, top1, false, t_future + 10);
        habits.record_skip("ceshi", top0, top1, false, t_future + 20);
        auto after_neg = ime.query_candidates("ceshi", SceneType::General, t_future + 30);
        check(!after_neg.empty() && after_neg[0].text == top1,
              "Negative feedback (backspace-retype + skip) flips top candidate",
              top0 + " -> " + (after_neg.empty() ? "" : after_neg[0].text));
    }

    // 5. Three-Layer Security & Encrypted Keyboard Verification
    std::string secret_msg = "明晚八点老地方见面，验证码 849201！";
    std::string pass = "MySuperSecretKey#2026";

    // 5a. AES-256-GCM Compact Ciphertext round-trip + semantic security (distinct nonces)
    std::string c1, c2, d1;
    bool e1 = CryptoVault::encrypt_text(secret_msg, pass, CipherFormat::CompactBase64, c1);
    bool e2 = CryptoVault::encrypt_text(secret_msg, pass, CipherFormat::CompactBase64, c2);
    CipherFormat det1 = CipherFormat::ChineseStego;
    bool dec1 = CryptoVault::decrypt_text_auto("好友发来: " + c1 + " 请查收", pass, d1, &det1);
    check(e1 && e2 && c1 != c2 && dec1 && d1 == secret_msg && det1 == CipherFormat::CompactBase64,
          "AES-256-GCM Compact Ciphertext round-trip + unique random nonces");

    // 5b. Chinese Steganography Camouflage round-trip
    std::string stego, d_stego;
    CipherFormat det2 = CipherFormat::CompactBase64;
    bool es = CryptoVault::encrypt_text(secret_msg, pass, CipherFormat::ChineseStego, stego);
    bool ds = CryptoVault::decrypt_text_auto(stego, pass, d_stego, &det2);
    check(es && ds && d_stego == secret_msg && det2 == CipherFormat::ChineseStego,
          "AES-256-GCM Chinese Stego camouflage round-trip");

    // 5c. Wrong passphrase & 1-bit tamper rejection
    std::string d_wrong, d_tamper;
    bool wrong_ok = CryptoVault::decrypt_text_auto(c1, "WrongPassphrase", d_wrong);
    std::string tampered = c1;
    size_t mid = tampered.size() / 2;
    tampered[mid] = (tampered[mid] == 'A') ? 'B' : 'A';
    bool tamper_ok = CryptoVault::decrypt_text_auto(tampered, pass, d_tamper);
    check(!wrong_ok && !tamper_ok, "AES-256-GCM rejects wrong passphrase and tampered ciphertext");

    // 5d. CSPRNG Shuffled Virtual Keyboard distribution
    std::vector<char> base_keys = {'a','b','c','d','e','f','g','h','i','j','k','l','m',
                                   'n','o','p','q','r','s','t','u','v','w','x','y','z'};
    std::set<std::string> layouts;
    bool all_valid_perm = true;
    for (int i = 0; i < 30; ++i) {
        auto k = base_keys;
        CryptoVault::csprng_shuffle(k);
        std::string s(k.begin(), k.end());
        layouts.insert(s);
        std::set<char> uniq(k.begin(), k.end());
        if (uniq.size() != 26) all_valid_perm = false;
    }
    check(all_valid_perm && layouts.size() == 30, "CSPRNG Virtual Keyboard shuffle (30/30 unique valid permutations)");

    // 5e. Zero-Trace Privacy Mode guarantees ZERO writes to habit DB
    auto st_before = habits.get_stats();
    bool sens_detect = SecurityGuard::is_sensitive_window(L"招商银行网银 - 输入登录密码", L"msedge.exe");
    habits.record_commit("银行卡密码", "yin'hang'ka", "yhk", "", "", SceneType::Browser, true, t_future + 100);
    habits.record_composed_phrase("机密口令", "ji'mi'kou'ling", SceneType::Browser, true, t_future + 100);
    auto st_after = habits.get_stats();
    check(sens_detect && st_before.total_commits == st_after.total_commits &&
          st_before.learned_words == st_after.learned_words,
          "Zero-Trace guard: sensitive window detected & zero writes to HabitEngine");

    // 5f. Windows DPAPI Encrypted At-Rest Habit Vault verification
    std::wstring tmp_vault = resolve_data_path(L"test_vault_tmp.cime");
    bool saved = habits.save_encrypted(tmp_vault);
    std::ifstream raw_f(tmp_vault.c_str(), std::ios::binary);
    std::string disk_bytes((std::istreambuf_iterator<char>(raw_f)), std::istreambuf_iterator<char>());
    raw_f.close();
    bool no_plaintext_leak = (disk_bytes.find("密语内核") == std::string::npos &&
                              disk_bytes.find("脚本") == std::string::npos &&
                              disk_bytes.find("加班") == std::string::npos);

    HabitEngine restored;
    bool loaded_vault = restored.load_encrypted(tmp_vault);
    DeleteFileW(tmp_vault.c_str());
    check(saved && no_plaintext_leak && loaded_vault &&
          restored.get_stats().total_commits == habits.get_stats().total_commits &&
          restored.is_user_created("密语内核"),
          "DPAPI encrypted habit vault: zero plaintext on disk + lossless restore");

    // 6. Profession Database Pack Hot-Loading & Cross-Domain Viterbi Segmentation Tests
    // Initially 'biology' and 'cs' are unloaded (0 MB RAM)
    check(!lex.is_pack_enabled("biology") && !lex.is_pack_enabled("cs"),
          "Profession packs 'biology' & 'cs' unloaded by default (zero RAM overhead)");

    // 6a. Hot-load Biology pack -> DNA, gene editing, protein folding, cell division associations!
    bool bio_on = lex.set_pack_enabled("biology", true);
    auto c_dna = ime.query_candidates("tuoyanghetanghesuan", SceneType::General);
    auto c_ge  = ime.query_candidates("jiyinbianji", SceneType::General);
    auto c_pf  = ime.query_candidates("danbaizhizhedie", SceneType::General);
    auto c_cell = ime.query_candidates("xibao", SceneType::General);
    check(bio_on && !c_dna.empty() && c_dna[0].text == "脱氧核糖核酸",
          "Biology pack hot-load: 'tuoyanghetanghesuan' -> 脱氧核糖核酸",
          c_dna.empty() ? "" : c_dna[0].text);
    check(!c_ge.empty() && c_ge[0].text == "基因编辑" && contains_cand(c_ge, "基因编辑技术", 5),
          "Biology pack: 'jiyinbianji' -> 基因编辑 + live assoc 基因编辑技术");
    check(!c_pf.empty() && c_pf[0].text == "蛋白质折叠",
          "Biology pack: 'danbaizhizhedie' -> 蛋白质折叠");
    check(!c_cell.empty() && c_cell[0].text == "细胞" && contains_cand(c_cell, "细胞分裂", 5),
          "Biology pack: 'xibao' -> 细胞 + live assoc 细胞分裂");

    // 6b. Hot-load Computer Science pack -> backprop, attention, distributed tx, memory leak!
    bool cs_on = lex.set_pack_enabled("cs", true);
    auto c_bp = ime.query_candidates("fanxiangchuanbo", SceneType::Coding);
    auto c_at = ime.query_candidates("zhuyilijizhi", SceneType::Coding);
    auto c_dt = ime.query_candidates("fenbushishiwu", SceneType::Coding);
    auto c_mc = ime.query_candidates("neicun", SceneType::Coding);
    check(cs_on && !c_bp.empty() && c_bp[0].text == "反向传播",
          "CS pack hot-load: 'fanxiangchuanbo' -> 反向传播");
    check(!c_at.empty() && c_at[0].text == "注意力机制",
          "CS pack: 'zhuyilijizhi' -> 注意力机制");
    check(!c_dt.empty() && c_dt[0].text == "分布式事务",
          "CS pack: 'fenbushishiwu' -> 分布式事务");
    check(!c_mc.empty() && c_mc[0].text == "内存" && contains_cand(c_mc, "内存泄漏", 5),
          "CS pack: 'neicun' -> 内存 + live assoc 内存泄漏");

    // 6c. Cross-disciplinary Viterbi segmentation (Biology + CS enabled together -> Bioinformatics!)
    auto c_bioinfo = ime.query_candidates("jiyincexusuanfa", SceneType::Coding);
    check(!c_bioinfo.empty() && c_bioinfo[0].text == "基因测序算法",
          "Cross-pack Viterbi (Biology + CS): 'jiyincexusuanfa' -> 基因测序算法",
          c_bioinfo.empty() ? "" : c_bioinfo[0].text);

    // 6c2. Exact user repro: even with Biology & Finance enabled, 'yiji' MUST rank '以及'/'已经' ahead of '一级结构'!
    lex.set_pack_enabled("finance", true);
    auto c_yiji = ime.query_candidates("yiji", SceneType::General);
    std::string yiji_dbg;
    for (size_t i = 0; i < c_yiji.size() && i < 5; ++i) {
        if (i) yiji_dbg += " | ";
        yiji_dbg += c_yiji[i].text;
    }
    check(!c_yiji.empty() && c_yiji[0].text == "以及" && contains_cand(c_yiji, "已经", 5),
          "Daily exact/prefix protection 'yiji' with Biology+Finance ON", yiji_dbg);
    lex.set_pack_enabled("finance", false);

    // 6d. Hot-unload Biology pack frees memory & removes domain boost cleanly
    bool bio_off = lex.set_pack_enabled("biology", false);
    check(bio_off && !lex.is_pack_enabled("biology"), "Biology pack hot-unload works cleanly");

    // 6e. Custom user profession .txt pack compilation & instant load
    std::wstring tmp_txt = resolve_data_path(L"tmp_law_pack.txt");
    {
        std::ofstream ofs(tmp_txt.c_str(), std::ios::trunc);
        ofs << "min'fa'dian 民法典 920000\n";
        ofs << "shan'yi'qu'de 善意取得 900000\n";
        ofs << "民法典 -> 司法解释 25000\n";
    }
    bool imp_ok = lex.import_custom_txt_pack(tmp_txt, "tmp_law", "法学测试库", packs_dir);
    auto c_law = ime.query_candidates("minfadian", SceneType::Office);
    lex.set_pack_enabled("tmp_law", false);
    DeleteFileW(tmp_txt.c_str());
    DeleteFileW((packs_dir + L"\\tmp_law.cimedb").c_str());
    check(imp_ok && !c_law.empty() && c_law[0].text == "民法典" && contains_cand(c_law, "民法典司法解释", 5),
          "Custom profession .txt pack import + instant live association");

    std::printf("\n=== Summary: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
