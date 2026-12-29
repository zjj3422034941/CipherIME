#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "core/lexicon.hpp"

namespace cime {

struct RemoteDeltaInfo {
    std::string from_version;
    std::string url;
    uint64_t size = 0;
    std::string sha256;
    uint32_t added = 0;
    uint32_t updated = 0;
    uint32_t removed = 0;
};

struct RemotePackInfo {
    std::string id;
    std::string name;
    std::string description;
    std::string category;
    std::string tier;    // "core", "domain", "hot"
    std::string license;
    std::string version;
    uint32_t entry_count = 0;
    uint32_t bigram_count = 0;
    std::string full_url;
    uint64_t full_size = 0;
    std::string full_sha256;
    std::vector<RemoteDeltaInfo> deltas;
};

struct RemoteManifest {
    int schema_version = 0;
    std::string release_version;
    std::string published_at;
    int64_t published_ts = 0;
    std::string min_client_version;
    std::string changelog;
    std::vector<RemotePackInfo> packs;
};

struct UpdateLogEntry {
    std::string timestamp;
    std::string pack_id;
    std::string from_ver;
    std::string to_ver;
    std::string mode; // "delta" / "full" / "rollback"
    uint32_t added = 0;
    uint32_t updated = 0;
    uint32_t removed = 0;
    bool success = false;
    std::string message;
};

enum class UpdaterStage : int {
    Idle = 0,
    Checking = 1,
    Downloading = 2,
    Verifying = 3,
    Applying = 4,
    Done = 5,
    Offline = 6,
    Failed = 7
};

struct UpdaterStatus {
    UpdaterStage stage = UpdaterStage::Idle;
    bool busy = false;
    std::string current_pack;
    std::string status_text = "就绪（支持离线使用）";
    uint64_t downloaded_bytes = 0;
    uint64_t total_bytes = 0;
    int available_updates = 0;
    std::string latest_release_version;
    std::string last_check_time = "从未检查";
    int64_t last_check_ts = 0;
    uint32_t last_added = 0;
    uint32_t last_updated = 0;
    uint32_t last_removed = 0;
};

// Native Windows WinHTTP + CNG background lexicon updater.
// Features: incremental CIMD delta patching, HTTP Range (206) resume, auto-retry,
// SHA-256 integrity + HMAC-SHA256 manifest signature verification, atomic hot-swap,
// automatic & manual rollback, and strict read-only privacy (zero user data upload).
class LexiconUpdater {
public:
    LexiconUpdater(Lexicon& lexicon, const std::wstring& data_dir, const std::wstring& packs_dir);
    ~LexiconUpdater();

    void set_manifest_url(const std::string& url);
    void set_signing_key(const std::string& key);
    void set_on_status_changed(std::function<void()> cb);

    // Synchronous operations (safe to call from worker threads or automated tests)
    bool check_for_updates(std::string* out_err = nullptr);
    bool install_or_update_pack(const std::string& pack_id, bool enable_if_new = true, std::string* out_err = nullptr);
    int update_all_installed(std::string* out_err = nullptr);
    bool rollback_pack(const std::string& pack_id, std::string* out_err = nullptr);
    bool has_backup(const std::string& pack_id) const;

    // Non-blocking background operations (never stall live typing or UI!)
    void check_async();
    void update_all_async();
    void install_pack_async(const std::string& pack_id, bool enable_if_new = true);

    // Query real state & history
    UpdaterStatus status() const;
    RemoteManifest remote_manifest() const;
    std::string installed_version(const std::string& pack_id) const;
    std::vector<UpdateLogEntry> history() const;
    void cleanup_staging_cache();

    // Crypto helpers (Windows CNG)
    static std::string sha256_file_hex(const std::wstring& path);
    static std::string hmac_sha256_hex(const std::string& data, const std::string& key);
    static bool parse_manifest_json(const std::string& json_text, RemoteManifest& out);

private:
    bool http_get_string(const std::string& url, std::string& out_body, int* out_http_status = nullptr);
    bool http_download_resumable(const std::string& url, const std::wstring& dest_part_path,
                                 uint64_t expected_size, std::string* out_err = nullptr);
    std::string resolve_url(const std::string& rel_or_abs) const;
    void load_local_state();
    void save_local_state() const;
    void append_history(const UpdateLogEntry& rec);
    void set_status_text(UpdaterStage st, const std::string& text, const std::string& pack = "");
    void notify_ui();
    void recompute_available_updates_locked();

    Lexicon& lexicon_;
    std::wstring data_dir_;
    std::wstring packs_dir_;
    std::wstring staging_dir_;
    std::wstring backup_dir_;
    std::wstring state_file_;
    std::wstring history_file_;

    std::string manifest_url_ = "http://127.0.0.1:18765/manifest.json";
    std::string signing_key_ = "CipherIME-Lexicon-Release-Signing-Key-2026-v1";
    std::function<void()> on_status_changed_;

    mutable std::mutex mu_;
    UpdaterStatus status_;
    RemoteManifest manifest_;
    bool has_manifest_ = false;
    std::unordered_map<std::string, std::string> installed_versions_;
    std::vector<UpdateLogEntry> history_;

    std::mutex worker_mu_;
    std::thread worker_;
    std::atomic<bool> stop_flag_{false};
};

} // namespace cime
