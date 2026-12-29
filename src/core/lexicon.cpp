#include "core/lexicon.hpp"
#include "common/utf_utils.hpp"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace cime {

namespace {

constexpr double kLn2 = 0.6931471805599453094;

int64_t now_epoch_sec() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

int64_t filetime_to_epoch(const FILETIME& ft) {
    ULARGE_INTEGER ull{};
    ull.LowPart = ft.dwLowDateTime;
    ull.HighPart = ft.dwHighDateTime;
    if (ull.QuadPart < 116444736000000000ULL) return 0;
    return (int64_t)((ull.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

bool read_file_bytes(const std::wstring& path, std::vector<uint8_t>& out, size_t max_bytes = 0,
                     uint64_t* out_full_size = nullptr, int64_t* out_mtime = nullptr) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart < 16) {
        CloseHandle(hf);
        return false;
    }
    if (out_full_size) *out_full_size = (uint64_t)fsz.QuadPart;
    if (out_mtime) {
        FILETIME ft_write{};
        if (GetFileTime(hf, nullptr, nullptr, &ft_write)) {
            *out_mtime = filetime_to_epoch(ft_write);
        }
    }

    size_t to_read = (size_t)fsz.QuadPart;
    if (max_bytes > 0 && to_read > max_bytes) to_read = max_bytes;

    out.resize(to_read);
    DWORD total = 0;
    while (total < to_read) {
        DWORD chunk = 0;
        if (!ReadFile(hf, out.data() + total, (DWORD)(to_read - total), &chunk, nullptr) || chunk == 0)
            break;
        total += chunk;
    }
    CloseHandle(hf);
    out.resize(total);
    return total >= 16;
}

int pack_sort_order(const std::string& id) {
    if (id == "daily") return 0;
    if (id == "life") return 1;
    if (id == "hot_trends") return 2;
    if (id == "ai_llm") return 3;
    if (id == "cs") return 4;
    if (id == "finance") return 5;
    if (id == "biology") return 6;
    if (id == "medical") return 7;
    if (id == "law") return 8;
    if (id == "ecommerce") return 9;
    if (id == "gaming") return 10;
    return 100;
}

struct RawEntryRec {
    std::string word;
    std::string syl_py;
    uint32_t freq = 0;
};

struct RawBigramRec {
    std::string w1;
    std::string w2;
    uint32_t weight = 0;
};

bool write_cimp_v2(const std::wstring& out_path,
                   const std::string& pack_id,
                   const std::string& display_name,
                   const std::string& desc,
                   uint32_t flags,
                   const std::vector<RawEntryRec>& ents,
                   const std::vector<RawBigramRec>& bgs) {
    std::ofstream ofs(out_path.c_str(), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;

    uint32_t ver = 2;
    uint32_t ne = (uint32_t)ents.size();
    uint32_t nb = (uint32_t)bgs.size();
    ofs.write("CIMP", 4);
    ofs.write(reinterpret_cast<const char*>(&ver), 4);
    ofs.write(reinterpret_cast<const char*>(&flags), 4);
    ofs.write(reinterpret_cast<const char*>(&ne), 4);
    ofs.write(reinterpret_cast<const char*>(&nb), 4);

    auto wr_s = [&](const std::string& s) {
        uint8_t l = (uint8_t)std::min<size_t>(s.size(), 255);
        ofs.write(reinterpret_cast<const char*>(&l), 1);
        ofs.write(s.data(), l);
    };
    wr_s(pack_id);
    wr_s(display_name);
    wr_s(desc);

    for (const auto& e : ents) {
        if (e.word.empty() || e.syl_py.empty() || e.word.size() > 255 || e.syl_py.size() > 255) continue;
        uint8_t wl = (uint8_t)e.word.size(), pl = (uint8_t)e.syl_py.size();
        ofs.write(reinterpret_cast<const char*>(&wl), 1);
        ofs.write(reinterpret_cast<const char*>(&pl), 1);
        ofs.write(reinterpret_cast<const char*>(&e.freq), 4);
        ofs.write(e.word.data(), wl);
        ofs.write(e.syl_py.data(), pl);
    }
    for (const auto& b : bgs) {
        if (b.w1.empty() || b.w2.empty() || b.w1.size() > 255 || b.w2.size() > 255) continue;
        uint8_t l1 = (uint8_t)b.w1.size(), l2 = (uint8_t)b.w2.size();
        ofs.write(reinterpret_cast<const char*>(&l1), 1);
        ofs.write(reinterpret_cast<const char*>(&l2), 1);
        ofs.write(reinterpret_cast<const char*>(&b.weight), 4);
        ofs.write(b.w1.data(), l1);
        ofs.write(b.w2.data(), l2);
    }
    ofs.flush();
    return ofs.good();
}

} // namespace

uint64_t Lexicon::fnv1a64(std::string_view s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

LexMatch Lexicon::PackData::make_match(uint32_t idx) const {
    const auto& e = entries[idx];
    LexMatch m;
    m.word = std::string(view(e.word_off, e.word_len));
    m.syl_pinyin = std::string(view(e.syl_off, e.syl_len));
    m.freq = e.freq;
    m.char_count = e.char_count;
    m.from_domain_pack = info.is_domain;
    m.from_hot_pack = info.is_hot;

    if (info.is_hot) {
        // L5 Hot-Trend time decay (14-day half-life) + calibrated ceiling so hot words never hijack core exact words
        int64_t now_ts = now_epoch_sec();
        double dt_days = (info.updated_ts > 0 && now_ts > info.updated_ts)
                             ? (double)(now_ts - info.updated_ts) / 86400.0
                             : 0.0;
        double decay = std::exp(-kLn2 * dt_days / 14.0);
        double eff_freq = std::max(100.0, (double)e.freq * decay);
        m.log_freq = std::min(13.2, std::log1p(eff_freq));
    } else if (info.is_domain) {
        // L4 Domain packs explicitly chosen by the user get a calibrated domain-affinity boost
        m.log_freq = std::log1p((double)e.freq) + 2.6;
    } else {
        m.log_freq = std::log1p((double)e.freq);
    }
    return m;
}

bool Lexicon::PackData::read_header_only(const std::wstring& path) {
    std::vector<uint8_t> hdr;
    uint64_t full_sz = 0;
    int64_t mtime = 0;
    if (!read_file_bytes(path, hdr, 1024, &full_sz, &mtime)) return false;

    info.file_path = path;
    info.file_size_bytes = full_sz;
    info.updated_ts = mtime;

    if (hdr.size() >= 20 && std::memcmp(hdr.data(), "CIMP", 4) == 0) {
        uint32_t ver = 0, flags = 0, ne = 0, nb = 0;
        std::memcpy(&ver, hdr.data() + 4, 4);
        std::memcpy(&flags, hdr.data() + 8, 4);
        std::memcpy(&ne, hdr.data() + 12, 4);
        std::memcpy(&nb, hdr.data() + 16, 4);
        if (ver != 2) return false;
        if (ne > 5000000 || nb > 5000000) return false;

        size_t pos = 20;
        auto read_short = [&](std::string& s) -> bool {
            if (pos >= hdr.size()) return false;
            uint8_t len = hdr[pos++];
            if (pos + len > hdr.size()) return false;
            s.assign(reinterpret_cast<const char*>(hdr.data() + pos), len);
            pos += len;
            return true;
        };
        if (!read_short(info.id) || !read_short(info.display_name) || !read_short(info.description))
            return false;
        if (info.id.empty()) return false;
        info.entry_count = ne;
        info.bigram_count = nb;
        info.is_core = (flags & 0x01) != 0;
        info.is_hot = (flags & 0x04) != 0 || (info.id == "hot_trends");
        info.is_domain = ((flags & 0x02) != 0) && !info.is_hot;
        info.tier = info.is_core ? PackTier::Core : (info.is_hot ? PackTier::HotTrend : PackTier::Domain);
        return true;
    }

    if (hdr.size() >= 16 && std::memcmp(hdr.data(), "CIME", 4) == 0) {
        uint32_t ver = 0, ne = 0, nb = 0;
        std::memcpy(&ver, hdr.data() + 4, 4);
        std::memcpy(&ne, hdr.data() + 8, 4);
        std::memcpy(&nb, hdr.data() + 12, 4);
        if (ver != 1 || ne > 5000000 || nb > 5000000) return false;
        info.id = "daily";
        info.display_name = "日常通用";
        info.description = "基础词库";
        info.entry_count = ne;
        info.bigram_count = nb;
        info.is_core = true;
        info.is_domain = false;
        info.is_hot = false;
        info.tier = PackTier::Core;
        return true;
    }
    return false;
}

void Lexicon::PackData::unload() {
    loaded = false;
    std::vector<char>().swap(arena);
    std::vector<Entry>().swap(entries);
    std::vector<BigramEntry>().swap(bigrams);
    std::vector<HashRef>().swap(syl_index);
    std::vector<HashRef>().swap(full_index);
    std::vector<HashRef>().swap(init_index);
    std::vector<HashRef>().swap(word_index);
    std::vector<uint32_t>().swap(prefix_sorted);
    std::vector<HashRef>().swap(bigram_index);
}

bool Lexicon::PackData::load_full_data() {
    if (loaded) return true;
    std::vector<uint8_t> raw;
    uint64_t full_sz = 0;
    int64_t mtime = 0;
    if (!read_file_bytes(info.file_path, raw, 0, &full_sz, &mtime)) return false;
    info.file_size_bytes = full_sz;
    info.updated_ts = mtime;

    uint32_t num_entries = 0, num_bigrams = 0;
    size_t pos = 0;

    if (raw.size() >= 20 && std::memcmp(raw.data(), "CIMP", 4) == 0) {
        uint32_t ver = 0, flags = 0;
        std::memcpy(&ver, raw.data() + 4, 4);
        std::memcpy(&flags, raw.data() + 8, 4);
        std::memcpy(&num_entries, raw.data() + 12, 4);
        std::memcpy(&num_bigrams, raw.data() + 16, 4);
        if (ver != 2 || num_entries > 5000000 || num_bigrams > 5000000) return false;
        pos = 20;
        for (int s = 0; s < 3; ++s) {
            if (pos >= raw.size()) return false;
            uint8_t l = raw[pos++];
            pos += l;
        }
        if (pos > raw.size()) return false;
    } else if (raw.size() >= 16 && std::memcmp(raw.data(), "CIME", 4) == 0) {
        uint32_t ver = 0;
        std::memcpy(&ver, raw.data() + 4, 4);
        std::memcpy(&num_entries, raw.data() + 8, 4);
        std::memcpy(&num_bigrams, raw.data() + 12, 4);
        if (ver != 1 || num_entries > 5000000 || num_bigrams > 5000000) return false;
        pos = 16;
    } else {
        return false;
    }

    arena.reserve(raw.size() * 2);
    entries.reserve(num_entries);
    syl_index.reserve(num_entries);
    full_index.reserve(num_entries);
    init_index.reserve(num_entries);
    word_index.reserve(num_entries);
    prefix_sorted.reserve(num_entries);
    bigrams.reserve(num_bigrams);
    bigram_index.reserve(num_bigrams);

    auto append_str = [&](const char* ptr, size_t len) -> uint32_t {
        uint32_t off = (uint32_t)arena.size();
        arena.insert(arena.end(), ptr, ptr + len);
        return off;
    };

    uint32_t parsed_entries = 0;
    for (uint32_t i = 0; i < num_entries; ++i) {
        if (pos + 6 > raw.size()) return false; // Truncated/corrupted file!
        uint8_t wlen = raw[pos];
        uint8_t plen = raw[pos + 1];
        uint32_t freq = 0;
        std::memcpy(&freq, raw.data() + pos + 2, 4);
        pos += 6;
        if (pos + wlen + plen > raw.size() || wlen == 0 || plen == 0) return false;

        const char* wptr = reinterpret_cast<const char*>(raw.data() + pos);
        const char* pptr = reinterpret_cast<const char*>(raw.data() + pos + wlen);
        pos += wlen + plen;

        std::string full_py;
        full_py.reserve(plen);
        std::string inits;
        inits.reserve(8);
        bool at_start = true;
        uint8_t syl_count = 0;
        for (uint8_t k = 0; k < plen; ++k) {
            char c = pptr[k];
            if (c == '\'') {
                at_start = true;
            } else {
                full_py.push_back(c);
                if (at_start) {
                    inits.push_back(c);
                    ++syl_count;
                    at_start = false;
                }
            }
        }

        Entry e;
        e.word_off = append_str(wptr, wlen);
        e.word_len = wlen;
        e.syl_off = append_str(pptr, plen);
        e.syl_len = plen;
        e.full_off = append_str(full_py.data(), full_py.size());
        e.full_len = (uint16_t)full_py.size();
        e.init_off = append_str(inits.data(), inits.size());
        e.init_len = (uint8_t)inits.size();
        e.char_count = syl_count;
        e.freq = freq;

        uint32_t idx = (uint32_t)entries.size();
        entries.push_back(e);

        syl_index.push_back({fnv1a64(std::string_view(pptr, plen)), idx});
        full_index.push_back({fnv1a64(full_py), idx});
        word_index.push_back({fnv1a64(std::string_view(wptr, wlen)), idx});
        if (syl_count >= 2) {
            init_index.push_back({fnv1a64(inits), idx});
            prefix_sorted.push_back(idx);
        }
        ++parsed_entries;
    }

    for (uint32_t i = 0; i < num_bigrams; ++i) {
        if (pos + 6 > raw.size()) return false;
        uint8_t l1 = raw[pos];
        uint8_t l2 = raw[pos + 1];
        uint32_t wt = 0;
        std::memcpy(&wt, raw.data() + pos + 2, 4);
        pos += 6;
        if (pos + l1 + l2 > raw.size() || l1 == 0 || l2 == 0) return false;

        const char* p1 = reinterpret_cast<const char*>(raw.data() + pos);
        const char* p2 = reinterpret_cast<const char*>(raw.data() + pos + l1);
        pos += l1 + l2;

        BigramEntry b;
        b.w1_off = append_str(p1, l1);
        b.w1_len = l1;
        b.w2_off = append_str(p2, l2);
        b.w2_len = l2;
        b.weight = wt;

        uint32_t bidx = (uint32_t)bigrams.size();
        bigrams.push_back(b);
        bigram_index.push_back({fnv1a64(std::string_view(p1, l1)), bidx});
    }

    auto cmp_hash = [&](const HashRef& a, const HashRef& b) {
        if (a.hash != b.hash) return a.hash < b.hash;
        return a.idx < b.idx;
    };
    std::sort(syl_index.begin(), syl_index.end(), cmp_hash);
    std::sort(full_index.begin(), full_index.end(), cmp_hash);
    std::sort(init_index.begin(), init_index.end(), cmp_hash);
    std::sort(word_index.begin(), word_index.end(), cmp_hash);
    std::sort(bigram_index.begin(), bigram_index.end(),
              [&](const HashRef& a, const HashRef& b) {
                  if (a.hash != b.hash) return a.hash < b.hash;
                  return bigrams[a.idx].weight > bigrams[b.idx].weight;
              });

    std::sort(prefix_sorted.begin(), prefix_sorted.end(), [&](uint32_t a, uint32_t b) {
        std::string_view fa = view(entries[a].full_off, entries[a].full_len);
        std::string_view fb = view(entries[b].full_off, entries[b].full_len);
        if (fa != fb) return fa < fb;
        return entries[a].freq > entries[b].freq;
    });

    arena.shrink_to_fit();
    info.entry_count = parsed_entries;
    info.bigram_count = (uint32_t)bigrams.size();
    loaded = !entries.empty();
    return loaded;
}

bool Lexicon::validate_pack_file(const std::wstring& path, PackInfo* out_info) {
    PackData probe;
    if (!probe.read_header_only(path)) return false;
    if (!probe.load_full_data()) return false;
    if (out_info) *out_info = probe.info;
    return true;
}

bool Lexicon::apply_delta_patch(const std::wstring& base_cimedb,
                                const std::wstring& delta_path,
                                const std::wstring& out_cimedb,
                                DeltaApplyStats* out_stats) {
    std::vector<uint8_t> base_raw, delta_raw;
    if (!read_file_bytes(base_cimedb, base_raw)) return false;
    if (!read_file_bytes(delta_path, delta_raw)) return false;

    // 1. Parse base CIMP v2
    if (base_raw.size() < 20 || std::memcmp(base_raw.data(), "CIMP", 4) != 0) return false;
    uint32_t ver = 0, flags = 0, ne = 0, nb = 0;
    std::memcpy(&ver, base_raw.data() + 4, 4);
    std::memcpy(&flags, base_raw.data() + 8, 4);
    std::memcpy(&ne, base_raw.data() + 12, 4);
    std::memcpy(&nb, base_raw.data() + 16, 4);
    if (ver != 2) return false;
    size_t pos = 20;
    auto rd_s = [&](const std::vector<uint8_t>& buf, size_t& p, std::string& s) -> bool {
        if (p >= buf.size()) return false;
        uint8_t l = buf[p++];
        if (p + l > buf.size()) return false;
        s.assign(reinterpret_cast<const char*>(buf.data() + p), l);
        p += l;
        return true;
    };
    std::string pack_id, disp_name, desc;
    if (!rd_s(base_raw, pos, pack_id) || !rd_s(base_raw, pos, disp_name) || !rd_s(base_raw, pos, desc))
        return false;

    std::unordered_map<std::string, RawEntryRec> entry_map;
    entry_map.reserve(ne + 256);
    for (uint32_t i = 0; i < ne; ++i) {
        if (pos + 6 > base_raw.size()) return false;
        uint8_t wl = base_raw[pos], pl = base_raw[pos + 1];
        uint32_t freq = 0;
        std::memcpy(&freq, base_raw.data() + pos + 2, 4);
        pos += 6;
        if (pos + wl + pl > base_raw.size()) return false;
        std::string w(reinterpret_cast<const char*>(base_raw.data() + pos), wl);
        std::string py(reinterpret_cast<const char*>(base_raw.data() + pos + wl), pl);
        pos += wl + pl;
        std::string key = w + "\t" + py;
        entry_map[key] = {std::move(w), std::move(py), freq};
    }

    std::unordered_map<std::string, RawBigramRec> bg_map;
    bg_map.reserve(nb + 64);
    for (uint32_t i = 0; i < nb; ++i) {
        if (pos + 6 > base_raw.size()) return false;
        uint8_t l1 = base_raw[pos], l2 = base_raw[pos + 1];
        uint32_t wt = 0;
        std::memcpy(&wt, base_raw.data() + pos + 2, 4);
        pos += 6;
        if (pos + l1 + l2 > base_raw.size()) return false;
        std::string w1(reinterpret_cast<const char*>(base_raw.data() + pos), l1);
        std::string w2(reinterpret_cast<const char*>(base_raw.data() + pos + l1), l2);
        pos += l1 + l2;
        std::string key = w1 + "\t" + w2;
        bg_map[key] = {std::move(w1), std::move(w2), wt};
    }

    // 2. Parse CIMD v1 delta
    if (delta_raw.size() < 20 || std::memcmp(delta_raw.data(), "CIMD", 4) != 0) return false;
    uint32_t dver = 0, n_del = 0, n_ups = 0, n_bg = 0;
    std::memcpy(&dver, delta_raw.data() + 4, 4);
    std::memcpy(&n_del, delta_raw.data() + 8, 4);
    std::memcpy(&n_ups, delta_raw.data() + 12, 4);
    std::memcpy(&n_bg, delta_raw.data() + 16, 4);
    if (dver != 1) return false;
    size_t dpos = 20;

    DeltaApplyStats st{};
    for (uint32_t i = 0; i < n_del; ++i) {
        if (dpos + 2 > delta_raw.size()) return false;
        uint8_t wl = delta_raw[dpos], pl = delta_raw[dpos + 1];
        dpos += 2;
        if (dpos + wl + pl > delta_raw.size()) return false;
        std::string w(reinterpret_cast<const char*>(delta_raw.data() + dpos), wl);
        std::string py(reinterpret_cast<const char*>(delta_raw.data() + dpos + wl), pl);
        dpos += wl + pl;
        if (entry_map.erase(w + "\t" + py) > 0) ++st.removed;
    }

    for (uint32_t i = 0; i < n_ups; ++i) {
        if (dpos + 6 > delta_raw.size()) return false;
        uint8_t wl = delta_raw[dpos], pl = delta_raw[dpos + 1];
        uint32_t freq = 0;
        std::memcpy(&freq, delta_raw.data() + dpos + 2, 4);
        dpos += 6;
        if (dpos + wl + pl > delta_raw.size()) return false;
        std::string w(reinterpret_cast<const char*>(delta_raw.data() + dpos), wl);
        std::string py(reinterpret_cast<const char*>(delta_raw.data() + dpos + wl), pl);
        dpos += wl + pl;
        std::string key = w + "\t" + py;
        if (entry_map.count(key)) ++st.updated;
        else ++st.added;
        entry_map[key] = {std::move(w), std::move(py), freq};
    }

    for (uint32_t i = 0; i < n_bg; ++i) {
        if (dpos + 6 > delta_raw.size()) return false;
        uint8_t l1 = delta_raw[dpos], l2 = delta_raw[dpos + 1];
        uint32_t wt = 0;
        std::memcpy(&wt, delta_raw.data() + dpos + 2, 4);
        dpos += 6;
        if (dpos + l1 + l2 > delta_raw.size()) return false;
        std::string w1(reinterpret_cast<const char*>(delta_raw.data() + dpos), l1);
        std::string w2(reinterpret_cast<const char*>(delta_raw.data() + dpos + l1), l2);
        dpos += l1 + l2;
        bg_map[w1 + "\t" + w2] = {std::move(w1), std::move(w2), wt};
        ++st.bigrams_added;
    }

    std::vector<RawEntryRec> out_ents;
    out_ents.reserve(entry_map.size());
    for (auto& kv : entry_map) out_ents.push_back(std::move(kv.second));
    std::sort(out_ents.begin(), out_ents.end(), [](const RawEntryRec& a, const RawEntryRec& b) {
        if (a.freq != b.freq) return a.freq > b.freq;
        if (a.word != b.word) return a.word < b.word;
        return a.syl_py < b.syl_py;
    });

    std::vector<RawBigramRec> out_bgs;
    out_bgs.reserve(bg_map.size());
    for (auto& kv : bg_map) out_bgs.push_back(std::move(kv.second));
    std::sort(out_bgs.begin(), out_bgs.end(), [](const RawBigramRec& a, const RawBigramRec& b) {
        if (a.weight != b.weight) return a.weight > b.weight;
        if (a.w1 != b.w1) return a.w1 < b.w1;
        return a.w2 < b.w2;
    });

    if (!write_cimp_v2(out_cimedb, pack_id, disp_name, desc, flags, out_ents, out_bgs))
        return false;
    if (out_stats) *out_stats = st;
    return validate_pack_file(out_cimedb);
}

bool Lexicon::discover_packs(const std::wstring& packs_dir) {
    std::vector<std::unique_ptr<PackData>> next_packs;
    std::wstring pattern = packs_dir + L"\\*.cimedb";
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW(pattern.c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return false;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring full = packs_dir + L"\\" + fd.cFileName;
        auto pd = std::make_unique<PackData>();
        if (pd->read_header_only(full)) {
            next_packs.push_back(std::move(pd));
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);

    std::sort(next_packs.begin(), next_packs.end(), [](const auto& a, const auto& b) {
        int oa = pack_sort_order(a->info.id);
        int ob = pack_sort_order(b->info.id);
        if (oa != ob) return oa < ob;
        return a->info.id < b->info.id;
    });

    // Default enabled: core foundation ("daily") + "life"
    for (auto& p : next_packs) {
        if (p->info.is_core || p->info.id == "life") {
            p->info.enabled = p->load_full_data();
        }
    }

    {
        std::unique_lock lk(mu_);
        packs_ = std::move(next_packs);
    }
    return is_loaded();
}

bool Lexicon::set_pack_enabled(const std::string& pack_id, bool enable) {
    // Load off-lock if enabling so we never stall live typing!
    std::wstring path_to_load;
    {
        std::shared_lock lk(mu_);
        for (const auto& p : packs_) {
            if (p->info.id == pack_id) {
                if (p->info.is_core && !enable) return false;
                if (enable && !p->loaded) path_to_load = p->info.file_path;
                break;
            }
        }
    }

    if (enable && !path_to_load.empty()) {
        auto fresh = std::make_unique<PackData>();
        if (!fresh->read_header_only(path_to_load) || !fresh->load_full_data()) return false;
        fresh->info.enabled = true;
        std::unique_lock lk(mu_);
        for (auto& p : packs_) {
            if (p->info.id == pack_id) {
                p = std::move(fresh);
                return true;
            }
        }
        return false;
    }

    std::unique_lock lk(mu_);
    for (auto& p : packs_) {
        if (p->info.id == pack_id) {
            if (p->info.is_core && !enable) return false;
            if (enable) {
                p->info.enabled = p->loaded ? true : p->load_full_data();
                return p->info.enabled;
            } else {
                p->info.enabled = false;
                p->unload(); // Immediately free RAM!
                return true;
            }
        }
    }
    return false;
}

bool Lexicon::is_pack_enabled(const std::string& pack_id) const {
    std::shared_lock lk(mu_);
    for (const auto& p : packs_) {
        if (p->info.id == pack_id) return p->info.enabled && p->loaded;
    }
    return false;
}

bool Lexicon::atomic_swap_pack(const std::wstring& new_cimedb_path, bool enable_if_new) {
    // 1. Fully validate & build indices OFF-LOCK (zero typing stall!)
    auto fresh = std::make_unique<PackData>();
    if (!fresh->read_header_only(new_cimedb_path)) return false;

    bool should_load = enable_if_new || fresh->info.is_core;
    {
        std::shared_lock lk(mu_);
        for (const auto& p : packs_) {
            if (p->info.id == fresh->info.id) {
                should_load = p->info.enabled || fresh->info.is_core;
                break;
            }
        }
    }
    if (should_load) {
        if (!fresh->load_full_data()) return false;
        fresh->info.enabled = true;
    } else {
        // Still verify full file integrity even if pack is currently disabled
        if (!validate_pack_file(new_cimedb_path)) return false;
        fresh->info.enabled = false;
    }

    // 2. Microsecond atomic pointer swap under unique_lock
    std::unique_ptr<PackData> old_pack;
    {
        std::unique_lock lk(mu_);
        bool replaced = false;
        for (auto& p : packs_) {
            if (p->info.id == fresh->info.id) {
                old_pack = std::move(p);
                p = std::move(fresh);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            packs_.push_back(std::move(fresh));
            std::sort(packs_.begin(), packs_.end(), [](const auto& a, const auto& b) {
                int oa = pack_sort_order(a->info.id);
                int ob = pack_sort_order(b->info.id);
                if (oa != ob) return oa < ob;
                return a->info.id < b->info.id;
            });
        }
    }
    // old_pack freed safely outside the lock
    return true;
}

bool Lexicon::remove_pack(const std::string& pack_id) {
    std::wstring path_to_del;
    std::unique_ptr<PackData> removed;
    {
        std::unique_lock lk(mu_);
        for (auto it = packs_.begin(); it != packs_.end(); ++it) {
            if ((*it)->info.id == pack_id) {
                if ((*it)->info.is_core) return false; // Protect core pack
                path_to_del = (*it)->info.file_path;
                removed = std::move(*it);
                packs_.erase(it);
                break;
            }
        }
    }
    if (!removed) return false;
    removed->unload();
    if (!path_to_del.empty()) DeleteFileW(path_to_del.c_str());
    return true;
}

void Lexicon::load_pack_selection(const std::wstring& cfg_path) {
    std::ifstream ifs(cfg_path.c_str());
    if (!ifs.is_open()) return;
    std::unordered_map<std::string, bool> desired;
    std::string line;
    while (std::getline(ifs, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) desired[line] = true;
    }
    auto list = list_packs();
    for (const auto& p : list) {
        if (p.is_core) {
            set_pack_enabled(p.id, true);
        } else {
            set_pack_enabled(p.id, desired.count(p.id) > 0);
        }
    }
}

void Lexicon::save_pack_selection(const std::wstring& cfg_path) const {
    auto list = list_packs();
    std::ofstream ofs(cfg_path.c_str(), std::ios::trunc);
    if (!ofs.is_open()) return;
    for (const auto& p : list) {
        if (p.enabled) ofs << p.id << "\n";
    }
}

bool Lexicon::import_custom_txt_pack(const std::wstring& txt_path,
                                     const std::string& pack_id,
                                     const std::string& display_name,
                                     const std::wstring& packs_dir) {
    // Supports:
    //  1) CipherIME/Sogou .txt: "ji'yin'bian'ji 基因编辑 [freq]" or "基因编辑 ji'yin'bian'ji [freq]"
    //  2) Rime .dict.yaml: "基因编辑\tji yin bian ji\t800000" (auto-skips YAML header --- ... )
    //  3) Custom domain bigrams: "wordA -> wordB [weight]"
    std::ifstream ifs(txt_path.c_str());
    if (!ifs.is_open()) return false;

    std::vector<RawEntryRec> ents;
    std::vector<RawBigramRec> bgs;

    std::string line;
    bool in_yaml_hdr = false;
    while (std::getline(ifs, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
        if (line == "---") { in_yaml_hdr = true; continue; }
        if (line == "...") { in_yaml_hdr = false; continue; }
        if (in_yaml_hdr) continue;
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        auto arrow = line.find("->");
        if (arrow != std::string::npos) {
            std::string left = line.substr(0, arrow);
            std::string right = line.substr(arrow + 2);
            std::istringstream ls(left), rs(right);
            std::string w1, w2;
            uint32_t wt = 18000;
            if ((ls >> w1) && (rs >> w2)) {
                rs >> wt;
                bgs.push_back({w1, w2, wt});
            }
            continue;
        }

        // Tab-separated Rime .dict.yaml format: word \t space-separated-pinyin [\t weight]
        auto t1 = line.find('\t');
        if (t1 != std::string::npos) {
            std::string w = line.substr(0, t1);
            auto t2 = line.find('\t', t1 + 1);
            std::string py_raw = (t2 == std::string::npos) ? line.substr(t1 + 1) : line.substr(t1 + 1, t2 - t1 - 1);
            uint32_t freq = 500000;
            if (t2 != std::string::npos) {
                try { freq = (uint32_t)std::stoul(line.substr(t2 + 1)); } catch (...) {}
            }
            std::string py;
            for (char c : py_raw) {
                if (c == ' ') { if (!py.empty() && py.back() != '\'') py.push_back('\''); }
                else if ((c >= 'a' && c <= 'z') || c == '\'') py.push_back(c);
                else if (c >= 'A' && c <= 'Z') py.push_back((char)(c - 'A' + 'a'));
            }
            if (!w.empty() && !py.empty() && w.size() <= 255 && py.size() <= 255) {
                ents.push_back({w, py, std::max<uint32_t>(freq, 100)});
            }
            continue;
        }

        std::istringstream iss(line);
        std::string a, b;
        uint32_t freq = 800000;
        if (iss >> a >> b) {
            iss >> freq;
            if (!a.empty() && a[0] == '\'') a = a.substr(1);
            bool a_ascii = std::all_of(a.begin(), a.end(), [](unsigned char c) { return c < 128; });
            std::string py = a_ascii ? a : b;
            std::string w = a_ascii ? b : a;
            if (!w.empty() && !py.empty() && w.size() <= 255 && py.size() <= 255) {
                ents.push_back({w, py, freq});
            }
        }
    }
    if (ents.empty() && bgs.empty()) return false;

    std::sort(ents.begin(), ents.end(), [](const RawEntryRec& x, const RawEntryRec& y) { return x.freq > y.freq; });

    CreateDirectoryW(packs_dir.c_str(), nullptr);
    std::wstring out_path = packs_dir + L"\\" + utf8_to_wide(pack_id) + L".cimedb";
    if (!write_cimp_v2(out_path, pack_id, display_name, "用户自定义专业词库", 0x02, ents, bgs))
        return false;

    return atomic_swap_pack(out_path, true);
}

bool Lexicon::load(const std::wstring& bin_path) {
    auto pd = std::make_unique<PackData>();
    if (!pd->read_header_only(bin_path)) return false;
    pd->info.enabled = pd->load_full_data();
    if (!pd->info.enabled) return false;
    std::unique_lock lk(mu_);
    packs_.clear();
    packs_.push_back(std::move(pd));
    return true;
}

std::vector<PackInfo> Lexicon::list_packs() const {
    std::shared_lock lk(mu_);
    std::vector<PackInfo> out;
    out.reserve(packs_.size());
    for (const auto& p : packs_) out.push_back(p->info);
    return out;
}

bool Lexicon::is_loaded() const {
    std::shared_lock lk(mu_);
    for (const auto& p : packs_) {
        if (p->info.enabled && p->loaded) return true;
    }
    return false;
}

size_t Lexicon::entry_count() const {
    std::shared_lock lk(mu_);
    size_t tot = 0;
    for (const auto& p : packs_) {
        if (p->info.enabled && p->loaded) tot += p->entries.size();
    }
    return tot;
}

size_t Lexicon::total_installed_entries() const {
    std::shared_lock lk(mu_);
    size_t tot = 0;
    for (const auto& p : packs_) tot += p->info.entry_count;
    return tot;
}

size_t Lexicon::bigram_count() const {
    std::shared_lock lk(mu_);
    size_t tot = 0;
    for (const auto& p : packs_) {
        if (p->info.enabled && p->loaded) tot += p->bigrams.size();
    }
    return tot;
}

size_t Lexicon::enabled_pack_count() const {
    std::shared_lock lk(mu_);
    size_t c = 0;
    for (const auto& p : packs_) {
        if (p->info.enabled && p->loaded) ++c;
    }
    return c;
}

uint64_t Lexicon::total_disk_bytes() const {
    std::shared_lock lk(mu_);
    uint64_t b = 0;
    for (const auto& p : packs_) b += p->info.file_size_bytes;
    return b;
}

std::vector<LexMatch> Lexicon::lookup_syllables(std::string_view syl_py, size_t limit) const {
    std::shared_lock lk(mu_);
    std::vector<LexMatch> out;
    uint64_t h = fnv1a64(syl_py);
    for (const auto& p : packs_) {
        if (!p->info.enabled || !p->loaded) continue;
        auto it = std::lower_bound(p->syl_index.begin(), p->syl_index.end(), h,
                                   [](const PackData::HashRef& r, uint64_t val) { return r.hash < val; });
        size_t taken = 0;
        for (; it != p->syl_index.end() && it->hash == h && taken < limit; ++it) {
            const auto& e = p->entries[it->idx];
            if (p->view(e.syl_off, e.syl_len) == syl_py) {
                out.push_back(p->make_match(it->idx));
                ++taken;
            }
        }
    }
    if (out.size() > 1) {
        std::sort(out.begin(), out.end(), [](const LexMatch& a, const LexMatch& b) {
            return a.log_freq > b.log_freq;
        });
        if (out.size() > limit) out.resize(limit);
    }
    return out;
}

std::vector<LexMatch> Lexicon::lookup_full(std::string_view full_py, size_t limit) const {
    std::shared_lock lk(mu_);
    std::vector<LexMatch> out;
    uint64_t h = fnv1a64(full_py);
    for (const auto& p : packs_) {
        if (!p->info.enabled || !p->loaded) continue;
        auto it = std::lower_bound(p->full_index.begin(), p->full_index.end(), h,
                                   [](const PackData::HashRef& r, uint64_t val) { return r.hash < val; });
        size_t taken = 0;
        for (; it != p->full_index.end() && it->hash == h && taken < limit; ++it) {
            const auto& e = p->entries[it->idx];
            if (p->view(e.full_off, e.full_len) == full_py) {
                out.push_back(p->make_match(it->idx));
                ++taken;
            }
        }
    }
    if (out.size() > 1) {
        std::sort(out.begin(), out.end(), [](const LexMatch& a, const LexMatch& b) {
            return a.log_freq > b.log_freq;
        });
        if (out.size() > limit) out.resize(limit);
    }
    return out;
}

std::vector<LexMatch> Lexicon::lookup_initials(std::string_view initials, size_t limit) const {
    std::shared_lock lk(mu_);
    std::vector<LexMatch> out;
    if (initials.size() < 2) return out;
    uint64_t h = fnv1a64(initials);
    for (const auto& p : packs_) {
        if (!p->info.enabled || !p->loaded) continue;
        auto it = std::lower_bound(p->init_index.begin(), p->init_index.end(), h,
                                   [](const PackData::HashRef& r, uint64_t val) { return r.hash < val; });
        size_t taken = 0;
        for (; it != p->init_index.end() && it->hash == h && taken < limit; ++it) {
            const auto& e = p->entries[it->idx];
            if (p->view(e.init_off, e.init_len) == initials) {
                out.push_back(p->make_match(it->idx));
                ++taken;
            }
        }
    }
    if (out.size() > 1) {
        std::sort(out.begin(), out.end(), [](const LexMatch& a, const LexMatch& b) {
            return a.log_freq > b.log_freq;
        });
        if (out.size() > limit) out.resize(limit);
    }
    return out;
}

std::vector<LexMatch> Lexicon::lookup_prefix(std::string_view full_prefix, size_t limit) const {
    std::shared_lock lk(mu_);
    std::vector<LexMatch> out;
    if (full_prefix.size() < 3) return out;
    for (const auto& p : packs_) {
        if (!p->info.enabled || !p->loaded) continue;
        auto it = std::lower_bound(p->prefix_sorted.begin(), p->prefix_sorted.end(), full_prefix,
                                   [&](uint32_t idx, std::string_view pref) {
                                       return p->view(p->entries[idx].full_off, p->entries[idx].full_len) < pref;
                                   });
        std::vector<uint32_t> pool;
        for (int scanned = 0; it != p->prefix_sorted.end() && scanned < 200; ++it, ++scanned) {
            std::string_view fp = p->view(p->entries[*it].full_off, p->entries[*it].full_len);
            if (fp.size() < full_prefix.size() || fp.substr(0, full_prefix.size()) != full_prefix) break;
            if (fp.size() > full_prefix.size()) pool.push_back(*it);
        }
        std::sort(pool.begin(), pool.end(), [&](uint32_t a, uint32_t b) {
            return p->entries[a].freq > p->entries[b].freq;
        });
        for (size_t i = 0; i < pool.size() && i < limit; ++i) {
            out.push_back(p->make_match(pool[i]));
        }
    }
    if (out.size() > 1) {
        std::sort(out.begin(), out.end(), [](const LexMatch& a, const LexMatch& b) {
            return a.log_freq > b.log_freq;
        });
        if (out.size() > limit) out.resize(limit);
    }
    return out;
}

std::vector<BigramMatch> Lexicon::lookup_bigrams(std::string_view prev_word, size_t limit) const {
    std::shared_lock lk(mu_);
    std::vector<BigramMatch> out;
    if (prev_word.empty()) return out;
    uint64_t h = fnv1a64(prev_word);
    for (const auto& p : packs_) {
        if (!p->info.enabled || !p->loaded) continue;
        auto it = std::lower_bound(p->bigram_index.begin(), p->bigram_index.end(), h,
                                   [](const PackData::HashRef& r, uint64_t val) { return r.hash < val; });
        size_t taken = 0;
        for (; it != p->bigram_index.end() && it->hash == h && taken < limit; ++it) {
            const auto& b = p->bigrams[it->idx];
            if (p->view(b.w1_off, b.w1_len) == prev_word) {
                uint32_t w = p->info.is_domain ? (uint32_t)(b.weight * 1.5) : b.weight;
                out.push_back({std::string(p->view(b.w2_off, b.w2_len)), w});
                ++taken;
            }
        }
    }
    if (out.size() > 1) {
        std::sort(out.begin(), out.end(), [](const BigramMatch& a, const BigramMatch& b) {
            return a.weight > b.weight;
        });
        if (out.size() > limit) out.resize(limit);
    }
    return out;
}

uint32_t Lexicon::bigram_weight(std::string_view w1, std::string_view w2) const {
    std::shared_lock lk(mu_);
    if (w1.empty() || w2.empty()) return 0;
    uint64_t h = fnv1a64(w1);
    uint32_t best = 0;
    for (const auto& p : packs_) {
        if (!p->info.enabled || !p->loaded) continue;
        auto it = std::lower_bound(p->bigram_index.begin(), p->bigram_index.end(), h,
                                   [](const PackData::HashRef& r, uint64_t val) { return r.hash < val; });
        for (; it != p->bigram_index.end() && it->hash == h; ++it) {
            const auto& b = p->bigrams[it->idx];
            if (p->view(b.w1_off, b.w1_len) == w1 && p->view(b.w2_off, b.w2_len) == w2) {
                uint32_t w = p->info.is_domain ? (uint32_t)(b.weight * 1.5) : b.weight;
                if (w > best) best = w;
            }
        }
    }
    return best;
}

uint32_t Lexicon::word_freq(std::string_view word) const {
    std::shared_lock lk(mu_);
    uint64_t h = fnv1a64(word);
    uint32_t best = 0;
    for (const auto& p : packs_) {
        if (!p->info.enabled || !p->loaded) continue;
        auto it = std::lower_bound(p->word_index.begin(), p->word_index.end(), h,
                                   [](const PackData::HashRef& r, uint64_t val) { return r.hash < val; });
        for (; it != p->word_index.end() && it->hash == h; ++it) {
            const auto& e = p->entries[it->idx];
            if (p->view(e.word_off, e.word_len) == word && e.freq > best) best = e.freq;
        }
    }
    return best;
}

} // namespace cime
