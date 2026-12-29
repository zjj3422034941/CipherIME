#pragma once
#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cime {

enum class PackTier : uint8_t {
    Core     = 0, // L1/L2 Foundation & Modern Chinese
    Domain   = 1, // L4 Professional & Vertical Domains
    HotTrend = 2  // L5 Time-decayed Internet Hot Trends
};

struct LexMatch {
    std::string word;
    std::string syl_pinyin;
    uint32_t freq = 0;
    double log_freq = 0.0;
    uint8_t char_count = 0;
    bool from_domain_pack = false;
    bool from_hot_pack = false;
};

struct BigramMatch {
    std::string next_word;
    uint32_t weight = 0;
};

struct PackInfo {
    std::string id;
    std::string display_name;
    std::string description;
    std::wstring file_path;
    uint32_t entry_count = 0;
    uint32_t bigram_count = 0;
    uint64_t file_size_bytes = 0;
    int64_t updated_ts = 0;
    PackTier tier = PackTier::Domain;
    bool is_core = false;
    bool is_domain = false;
    bool is_hot = false;
    bool enabled = false;
};

struct DeltaApplyStats {
    uint32_t added = 0;
    uint32_t updated = 0;
    uint32_t removed = 0;
    uint32_t bigrams_added = 0;
};

// Thread-safe, modular, multi-tier hot-loadable flat-arena lexicon database.
// Supports atomic lock-minimized hot-swapping during live typing, CIMD v1 delta patching,
// L5 hot-trend exponential time decay, and zero-RAM unloaded packs.
class Lexicon {
public:
    // Discover all *.cimedb packs in data/packs/ (reads headers only -> 0 RAM for disabled packs)
    bool discover_packs(const std::wstring& packs_dir);

    // Hot-load or hot-unload a profession/hot database pack at runtime
    bool set_pack_enabled(const std::string& pack_id, bool enable);
    bool is_pack_enabled(const std::string& pack_id) const;

    // Atomically swap an existing pack or register a newly downloaded pack (zero typing interruption!)
    bool atomic_swap_pack(const std::wstring& new_cimedb_path, bool enable_if_new = true);

    // Unload and permanently delete a non-core pack from disk
    bool remove_pack(const std::string& pack_id);

    // Validate a .cimedb file's binary structure before accepting it
    static bool validate_pack_file(const std::wstring& path, PackInfo* out_info = nullptr);

    // Apply a CIMD v1 binary delta patch onto an existing .cimedb to produce a new complete .cimedb
    static bool apply_delta_patch(const std::wstring& base_cimedb,
                                  const std::wstring& delta_path,
                                  const std::wstring& out_cimedb,
                                  DeltaApplyStats* out_stats = nullptr);

    // Persist & restore user's selected profession packs (data/enabled_packs.txt)
    void load_pack_selection(const std::wstring& cfg_path);
    void save_pack_selection(const std::wstring& cfg_path) const;

    // Compile a user-provided .txt or Rime .dict.yaml into a reusable .cimedb pack & enable it
    bool import_custom_txt_pack(const std::wstring& txt_path,
                                const std::string& pack_id,
                                const std::string& display_name,
                                const std::wstring& packs_dir);

    // Legacy single-file loader (supports both CIMP v2 & CIME v1)
    bool load(const std::wstring& bin_path);

    std::vector<PackInfo> list_packs() const;
    bool is_loaded() const;
    size_t entry_count() const;
    size_t total_installed_entries() const;
    size_t bigram_count() const;
    size_t enabled_pack_count() const;
    uint64_t total_disk_bytes() const;

    // Unified cross-pack thread-safe queries
    std::vector<LexMatch> lookup_syllables(std::string_view syl_py, size_t limit = 30) const;
    std::vector<LexMatch> lookup_full(std::string_view full_py, size_t limit = 30) const;
    std::vector<LexMatch> lookup_initials(std::string_view initials, size_t limit = 25) const;
    std::vector<LexMatch> lookup_prefix(std::string_view full_prefix, size_t limit = 12) const;
    std::vector<BigramMatch> lookup_bigrams(std::string_view prev_word, size_t limit = 12) const;
    uint32_t bigram_weight(std::string_view w1, std::string_view w2) const;
    uint32_t word_freq(std::string_view word) const;

    static uint64_t fnv1a64(std::string_view s);

private:
    struct PackData {
        struct Entry {
            uint32_t word_off = 0;
            uint32_t syl_off = 0;
            uint32_t full_off = 0;
            uint32_t init_off = 0;
            uint16_t word_len = 0;
            uint16_t syl_len = 0;
            uint16_t full_len = 0;
            uint8_t init_len = 0;
            uint8_t char_count = 0;
            uint32_t freq = 0;
        };
        struct HashRef {
            uint64_t hash;
            uint32_t idx;
        };
        struct BigramEntry {
            uint32_t w1_off = 0;
            uint32_t w2_off = 0;
            uint16_t w1_len = 0;
            uint16_t w2_len = 0;
            uint32_t weight = 0;
        };

        PackInfo info;
        bool loaded = false;
        std::vector<char> arena;
        std::vector<Entry> entries;
        std::vector<BigramEntry> bigrams;
        std::vector<HashRef> syl_index;
        std::vector<HashRef> full_index;
        std::vector<HashRef> init_index;
        std::vector<HashRef> word_index;
        std::vector<uint32_t> prefix_sorted;
        std::vector<HashRef> bigram_index;

        std::string_view view(uint32_t off, uint16_t len) const {
            return std::string_view(arena.data() + off, len);
        }
        LexMatch make_match(uint32_t idx) const;
        bool read_header_only(const std::wstring& path);
        bool load_full_data();
        void unload();
    };

    mutable std::shared_mutex mu_;
    std::vector<std::unique_ptr<PackData>> packs_;
};

} // namespace cime
