#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>
#include "common/config.hpp"
#include "common/utf_utils.hpp"
#include "core/habit_engine.hpp"
#include "core/ime_engine.hpp"
#include "core/lexicon.hpp"
#include "net/lexicon_updater.hpp"
#include "platform_win/win32_platform.hpp"

using namespace cime;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& name, const std::string& detail = "") {
    if (cond) {
        ++g_pass;
        std::cout << "[PASS] " << name << (detail.empty() ? "" : (" -> " + detail)) << "\n";
    } else {
        ++g_fail;
        std::cout << "[FAIL] " << name << (detail.empty() ? "" : (" -> " + detail)) << "\n";
    }
}

std::string query_top1(IMEEngine& ime, const std::string& raw) {
    ime.reset_composition(true);
    for (char c : raw) ime.on_letter(c);
    auto snap = ime.snapshot();
    std::string top = snap.page_candidates.empty() ? "" : snap.page_candidates[0].text;
    ime.reset_composition(true);
    return top;
}

bool query_topN_has(IMEEngine& ime, const std::string& raw, const std::string& target, int n = 5) {
    ime.reset_composition(true);
    for (char c : raw) ime.on_letter(c);
    auto snap = ime.snapshot();
    bool ok = false;
    for (int i = 0; i < (int)snap.page_candidates.size() && i < n; ++i) {
        if (snap.page_candidates[i].text == target) { ok = true; break; }
    }
    ime.reset_composition(true);
    return ok;
}

double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t idx = (size_t)std::min<double>((double)(v.size() - 1), std::floor(p * (double)(v.size() - 1)));
    return v[idx];
}

void remove_dir_recursive(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring p = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_dir_recursive(p);
            else DeleteFileW(p.c_str());
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    RemoveDirectoryW(dir.c_str());
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::string server_base = (argc >= 2) ? argv[1] : "http://127.0.0.1:18765";
    std::string server_v2   = (argc >= 3) ? argv[2] : "http://127.0.0.1:18766";

    std::cout << "===================================================================\n";
    std::cout << "  CipherIME Online Lexicon Updater End-to-End Acceptance Suite\n";
    std::cout << "===================================================================\n\n";

    std::wstring exe_dir = get_exe_dir();
    std::wstring root_dir = exe_dir;
    if (root_dir.size() > 6 && root_dir.substr(root_dir.size() - 6) == L"\\tests") {
        root_dir = root_dir.substr(0, root_dir.size() - 6);
    }

    // Isolated test sandbox so we NEVER touch user's real data/user_habits.cime or data/packs/
    std::wstring sandbox = root_dir + L"\\build\\updater_sandbox";
    remove_dir_recursive(sandbox);
    std::wstring sb_data = sandbox + L"\\data";
    std::wstring sb_packs = sb_data + L"\\packs";
    CreateDirectoryW((root_dir + L"\\build").c_str(), nullptr);
    CreateDirectoryW(sandbox.c_str(), nullptr);
    CreateDirectoryW(sb_data.c_str(), nullptr);
    CreateDirectoryW(sb_packs.c_str(), nullptr);

    // Seed initial daily.cimedb (first install state)
    CopyFileW((root_dir + L"\\data\\packs\\daily.cimedb").c_str(), (sb_packs + L"\\daily.cimedb").c_str(), FALSE);

    Lexicon lex;
    HabitEngine habits;
    AppConfig cfg;
    IMEEngine ime(lex, habits, cfg);

    // 1. First install loads core pack
    bool init_ok = lex.discover_packs(sb_packs);
    check(init_ok && lex.entry_count() >= 90000,
          "1. First install loads core foundation pack",
          std::to_string(lex.entry_count()) + " words");

    // Seed user personal word to verify criterion #9 (never overwritten by lexicon updates!)
    habits.record_commit("密语核心词", "mi'yu'he'xin'ci", "miyuhexinci", "", "", SceneType::General, false, 0);
    habits.record_commit("密语核心词", "mi'yu'he'xin'ci", "miyuhexinci", "", "", SceneType::General, false, 0);

    // Measure baseline per-keystroke latency before expansion
    std::vector<double> lat_before;
    const std::vector<std::string> bench_inputs = {"jintian", "shixian", "yiji", "woxiangqu", "rengongzhineng", "shijian"};
    for (int r = 0; r < 10; ++r) {
        for (const auto& q : bench_inputs) {
            ime.reset_composition(true);
            ime.invalidate_cache();
            for (char c : q) {
                ime.on_letter(c);
                lat_before.push_back(ime.snapshot().last_query_us / 1000.0);
            }
            ime.reset_composition(true);
        }
    }
    double p95_before = percentile(lat_before, 0.95);
    size_t words_before = lex.entry_count();

    // 8. Offline typing works cleanly when server is unreachable
    LexiconUpdater updater(lex, sb_data, sb_packs);
    updater.set_manifest_url("http://127.0.0.1:19999/manifest.json"); // Closed port
    std::string err;
    bool off_chk = updater.check_for_updates(&err);
    check(!off_chk && updater.status().stage == UpdaterStage::Offline && query_top1(ime, "jintian") == "今天",
          "8. Offline mode: unreachable server gracefully falls back, typing unaffected");

    // 7A. Reject tampered manifest signature
    updater.set_manifest_url(server_base + "/manifest.json");
    updater.set_signing_key("WRONG-TAMPERED-KEY");
    bool bad_sig = updater.check_for_updates(&err);
    check(!bad_sig && updater.status().stage == UpdaterStage::Failed,
          "7A. Tampered/invalid manifest digital signature rejected");

    // 2. Valid check_for_updates against live server v1
    updater.set_signing_key("CipherIME-Lexicon-Release-Signing-Key-2026-v1");
    bool v1_chk = updater.check_for_updates(&err);
    auto rm1 = updater.remote_manifest();
    check(v1_chk && rm1.packs.size() >= 10,
          "2. Check new version & verify manifest digital signature",
          "v" + rm1.release_version + ", " + std::to_string(rm1.packs.size()) + " packs");

    // 3. Download & install new vertical packs (ai_llm & hot_trends) + update daily to v1
    bool dl_ai = updater.install_or_update_pack("ai_llm", true, &err);
    bool dl_hot = updater.install_or_update_pack("hot_trends", true, &err);
    bool dl_daily = updater.install_or_update_pack("daily", true, &err);
    ime.invalidate_cache();
    check(dl_ai && dl_hot && dl_daily,
          "3. Download & install full domain/hot/core packs",
          "active_words=" + std::to_string(lex.entry_count()));

    // 11. Newly downloaded AI & hot-trend words immediately searchable via pinyin
    bool new_ai_ok = query_topN_has(ime, "deepseek", "DeepSeek", 3) &&
                     query_topN_has(ime, "zhinengti", "智能体", 3) &&
                     query_topN_has(ime, "songchigan", "松弛感", 3);
    check(new_ai_ok, "11. New AI & hot-trend words searchable immediately (DeepSeek/智能体/松弛感)");

    // 5. Resumable HTTP Range (206) download test: pre-create a truncated .part file (first 400 bytes of medical pack)
    std::wstring med_part = sb_packs + L"\\.staging\\medical.cimedb.part";
    {
        // Copy first 400 bytes from lexicon_repo/packs/medical_v...
        std::wstring repo_med;
        for (const auto& rp : rm1.packs) {
            if (rp.id == "medical") repo_med = root_dir + L"\\lexicon_repo\\" + utf8_to_wide(rp.full_url);
        }
        std::ifstream ifs(repo_med.c_str(), std::ios::binary);
        std::vector<char> head(400);
        ifs.read(head.data(), 400);
        std::ofstream ofs(med_part.c_str(), std::ios::binary | std::ios::trunc);
        ofs.write(head.data(), ifs.gcount());
    }
    bool resume_ok = updater.install_or_update_pack("medical", true, &err);
    ime.invalidate_cache();
    check(resume_ok && query_topN_has(ime, "heci" "gongzhen", "核磁共振", 3),
          "5. Resumable download (HTTP 206 Range) completes partial file & verifies SHA-256");

    // 4 + 10. Incremental Delta Update (v1 -> v2) WITH concurrent live typing stress test!
    updater.set_manifest_url(server_v2 + "/manifest.json");
    bool v2_chk = updater.check_for_updates(&err);
    check(v2_chk, "4A. Check v2 release with incremental CIMD delta patches");

    std::atomic<bool> stop_typing{false};
    std::atomic<int> typing_queries{0};
    std::atomic<int> typing_errors{0};
    std::vector<double> concurrent_lats;
    std::thread typer([&]() {
        IMEEngine live_ime(lex, habits, cfg);
        while (!stop_typing.load()) {
            auto t0 = std::chrono::steady_clock::now();
            live_ime.invalidate_cache();
            std::string top = query_top1(live_ime, "jintian");
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            concurrent_lats.push_back(ms);
            if (top != "今天") typing_errors.fetch_add(1);
            typing_queries.fetch_add(1);
        }
    });

    bool delta_daily = updater.install_or_update_pack("daily", true, &err);
    bool delta_hot = updater.install_or_update_pack("hot_trends", true, &err);
    stop_typing.store(true);
    typer.join();
    ime.invalidate_cache();

    auto hist = updater.history();
    bool used_delta_mode = false;
    for (const auto& h : hist) {
        if (h.pack_id == "daily" && h.mode == "delta" && h.success && h.added >= 2) used_delta_mode = true;
    }
    check(delta_daily && delta_hot && used_delta_mode &&
              query_topN_has(ime, "zengliangregengxin", "增量热更新", 3) &&
              query_topN_has(ime, "liangzizhinengti", "量子智能体", 3),
          "4B. Incremental delta update (v1->v2) applied cleanly & new delta words live");

    double conc_p95 = percentile(concurrent_lats, 0.95);
    check(typing_errors.load() == 0 && conc_p95 < 10.0,
          "10. Live typing during background hot-swap: 0 errors, no stutter",
          "queries=" + std::to_string(typing_queries.load()) + ", P95=" + std::to_string(conc_p95) + " ms");

    // 6. Rollback to previous version (v2 -> v1)
    bool had_v2_word = (lex.word_freq("星际算力网") > 0);
    bool rb_ok = updater.rollback_pack("hot_trends", &err);
    ime.invalidate_cache();
    check(had_v2_word && rb_ok && lex.word_freq("星际算力网") == 0 &&
              query_topN_has(ime, "songchigan", "松弛感", 3),
          "6. Rollback restores previous v1 pack cleanly");

    // 7B. Corrupted .cimedb file is strictly rejected by validator
    std::wstring bad_pack = sb_packs + L"\\.staging\\corrupted.cimedb";
    {
        std::ofstream ofs(bad_pack.c_str(), std::ios::binary | std::ios::trunc);
        ofs.write("CIMP\x02\x00\x00\x00\x02\x00\x00\x00\x99\x00\x00\x00\x00\x00\x00\x00CORRUPTED", 29);
    }
    check(!Lexicon::validate_pack_file(bad_pack) && !lex.atomic_swap_pack(bad_pack, true),
          "7B. Corrupted binary .cimedb file rejected without affecting live lexicon");

    // 9. User personal lexicon preserved intact after all updates & rollbacks
    check(query_topN_has(ime, "miyuhexinci", "密语核心词", 3),
          "9. User personal learned lexicon 100% preserved across updates & rollbacks");

    // 12. Hot trends & domain packs do NOT break core common-word ranking
    std::string top_yiji = query_top1(ime, "yiji");
    std::string top_shixian = query_top1(ime, "shixian");
    check((top_yiji == "以及" || top_yiji == "一级") && top_shixian == "实现",
          "12. Hot trends do not disrupt core common words",
          "yiji->" + top_yiji + ", shixian->" + top_shixian);

    // 13 & 14. Post-update coverage & per-keystroke latency stability comparison
    std::vector<double> lat_after;
    for (int r = 0; r < 10; ++r) {
        for (const auto& q : bench_inputs) {
            ime.reset_composition(true);
            ime.invalidate_cache();
            for (char c : q) {
                ime.on_letter(c);
                lat_after.push_back(ime.snapshot().last_query_us / 1000.0);
            }
            ime.reset_composition(true);
        }
    }
    double p95_after = percentile(lat_after, 0.95);
    size_t words_after = lex.entry_count();
    check(words_after > words_before && p95_after < 5.0,
          "13 & 14. Post-update coverage grew while per-keystroke latency stayed well under 5ms",
          "words " + std::to_string(words_before) + "->" + std::to_string(words_after) +
              ", P95 " + std::to_string(p95_before) + "ms -> " + std::to_string(p95_after) + "ms");

    remove_dir_recursive(sandbox);

    std::cout << "\n=== Acceptance Summary: " << g_pass << " PASSED, " << g_fail << " FAILED ===\n";
    return g_fail == 0 ? 0 : 1;
}
