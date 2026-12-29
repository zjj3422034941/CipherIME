#include "net/lexicon_updater.hpp"
#include "common/utf_utils.hpp"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace cime {

namespace {

std::string now_time_str() {
    std::time_t t = std::time(nullptr);
    std::tm tm_val{};
    localtime_s(&tm_val, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
    return buf;
}

int64_t now_epoch() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::string to_hex_lower(const uint8_t* data, size_t len) {
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4) & 0xF]);
        out.push_back(kHex[data[i] & 0xF]);
    }
    return out;
}

bool constant_time_eq(const std::string& a, const std::string& b) {
    if (a.size() != b.size() || a.empty()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

std::string trim_ws(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    return s.substr(i);
}

// Minimal, strict, dependency-free JSON reader for manifest.json
struct JsonScanner {
    const std::string& s;
    size_t pos = 0;

    void skip_ws() {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) ++pos;
    }
    bool consume(char c) {
        skip_ws();
        if (pos < s.size() && s[pos] == c) { ++pos; return true; }
        return false;
    }
    bool read_string(std::string& out) {
        skip_ws();
        if (pos >= s.size() || s[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < s.size()) {
            char c = s[pos++];
            if (c == '"') return true;
            if (c == '\\' && pos < s.size()) {
                char esc = s[pos++];
                if (esc == '"' || esc == '\\' || esc == '/') out.push_back(esc);
                else if (esc == 'n') out.push_back('\n');
                else if (esc == 'r') out.push_back('\r');
                else if (esc == 't') out.push_back('\t');
                else out.push_back(esc);
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool read_int64(int64_t& out) {
        skip_ws();
        size_t start = pos;
        if (pos < s.size() && s[pos] == '-') ++pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
        if (pos == start) return false;
        try {
            out = std::stoll(s.substr(start, pos - start));
            return true;
        } catch (...) { return false; }
    }
    bool skip_value() {
        skip_ws();
        if (pos >= s.size()) return false;
        char c = s[pos];
        if (c == '"') { std::string tmp; return read_string(tmp); }
        if (c == '{') {
            ++pos;
            if (consume('}')) return true;
            while (pos < s.size()) {
                std::string k;
                if (!read_string(k) || !consume(':') || !skip_value()) return false;
                if (consume(',')) continue;
                return consume('}');
            }
            return false;
        }
        if (c == '[') {
            ++pos;
            if (consume(']')) return true;
            while (pos < s.size()) {
                if (!skip_value()) return false;
                if (consume(',')) continue;
                return consume(']');
            }
            return false;
        }
        // number, bool, null
        while (pos < s.size() && s[pos] != ',' && s[pos] != '}' && s[pos] != ']' &&
               s[pos] != ' ' && s[pos] != '\n' && s[pos] != '\r' && s[pos] != '\t') {
            ++pos;
        }
        return true;
    }
};

bool parse_delta_obj(JsonScanner& js, RemoteDeltaInfo& d) {
    if (!js.consume('{')) return false;
    if (js.consume('}')) return true;
    while (js.pos < js.s.size()) {
        std::string k;
        if (!js.read_string(k) || !js.consume(':')) return false;
        int64_t iv = 0;
        if (k == "from_version") { if (!js.read_string(d.from_version)) return false; }
        else if (k == "url") { if (!js.read_string(d.url)) return false; }
        else if (k == "sha256") { if (!js.read_string(d.sha256)) return false; }
        else if (k == "size") { if (!js.read_int64(iv)) return false; d.size = (uint64_t)iv; }
        else if (k == "added") { if (!js.read_int64(iv)) return false; d.added = (uint32_t)iv; }
        else if (k == "updated") { if (!js.read_int64(iv)) return false; d.updated = (uint32_t)iv; }
        else if (k == "removed") { if (!js.read_int64(iv)) return false; d.removed = (uint32_t)iv; }
        else { if (!js.skip_value()) return false; }
        if (js.consume(',')) continue;
        return js.consume('}');
    }
    return false;
}

bool parse_pack_obj(JsonScanner& js, RemotePackInfo& p) {
    if (!js.consume('{')) return false;
    if (js.consume('}')) return true;
    while (js.pos < js.s.size()) {
        std::string k;
        if (!js.read_string(k) || !js.consume(':')) return false;
        int64_t iv = 0;
        if (k == "id") { if (!js.read_string(p.id)) return false; }
        else if (k == "name") { if (!js.read_string(p.name)) return false; }
        else if (k == "description") { if (!js.read_string(p.description)) return false; }
        else if (k == "category") { if (!js.read_string(p.category)) return false; }
        else if (k == "tier") { if (!js.read_string(p.tier)) return false; }
        else if (k == "license") { if (!js.read_string(p.license)) return false; }
        else if (k == "version") { if (!js.read_string(p.version)) return false; }
        else if (k == "full_url") { if (!js.read_string(p.full_url)) return false; }
        else if (k == "full_sha256") { if (!js.read_string(p.full_sha256)) return false; }
        else if (k == "entry_count") { if (!js.read_int64(iv)) return false; p.entry_count = (uint32_t)iv; }
        else if (k == "bigram_count") { if (!js.read_int64(iv)) return false; p.bigram_count = (uint32_t)iv; }
        else if (k == "full_size") { if (!js.read_int64(iv)) return false; p.full_size = (uint64_t)iv; }
        else if (k == "deltas") {
            if (!js.consume('[')) return false;
            if (!js.consume(']')) {
                while (js.pos < js.s.size()) {
                    RemoteDeltaInfo d;
                    if (!parse_delta_obj(js, d)) return false;
                    p.deltas.push_back(std::move(d));
                    if (js.consume(',')) continue;
                    if (!js.consume(']')) return false;
                    break;
                }
            }
        } else {
            if (!js.skip_value()) return false;
        }
        if (js.consume(',')) continue;
        return js.consume('}');
    }
    return false;
}

bool crack_url(const std::string& url, std::wstring& host, INTERNET_PORT& port,
               std::wstring& path, bool& is_https) {
    std::wstring wurl = utf8_to_wide(url);
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host_buf[256] = {};
    wchar_t path_buf[1024] = {};
    uc.lpszHostName = host_buf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path_buf;
    uc.dwUrlPathLength = 1024;
    if (!WinHttpCrackUrl(wurl.c_str(), (DWORD)wurl.size(), 0, &uc)) return false;
    host = host_buf;
    port = uc.nPort;
    path = path_buf;
    is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    return !host.empty();
}

} // namespace

LexiconUpdater::LexiconUpdater(Lexicon& lexicon, const std::wstring& data_dir, const std::wstring& packs_dir)
    : lexicon_(lexicon), data_dir_(data_dir), packs_dir_(packs_dir) {
    staging_dir_ = packs_dir_ + L"\\.staging";
    backup_dir_ = packs_dir_ + L"\\.backup";
    state_file_ = data_dir_ + L"\\update_state.txt";
    history_file_ = data_dir_ + L"\\update_history.txt";
    CreateDirectoryW(data_dir_.c_str(), nullptr);
    CreateDirectoryW(packs_dir_.c_str(), nullptr);
    CreateDirectoryW(staging_dir_.c_str(), nullptr);
    CreateDirectoryW(backup_dir_.c_str(), nullptr);
    load_local_state();
}

LexiconUpdater::~LexiconUpdater() {
    stop_flag_.store(true);
    std::lock_guard lk(worker_mu_);
    if (worker_.joinable()) worker_.join();
}

void LexiconUpdater::set_manifest_url(const std::string& url) {
    std::lock_guard lk(mu_);
    manifest_url_ = url;
}

void LexiconUpdater::set_signing_key(const std::string& key) {
    std::lock_guard lk(mu_);
    signing_key_ = key;
}

void LexiconUpdater::set_on_status_changed(std::function<void()> cb) {
    std::lock_guard lk(mu_);
    on_status_changed_ = std::move(cb);
}

void LexiconUpdater::notify_ui() {
    std::function<void()> cb;
    {
        std::lock_guard lk(mu_);
        cb = on_status_changed_;
    }
    if (cb) cb();
}

void LexiconUpdater::set_status_text(UpdaterStage st, const std::string& text, const std::string& pack) {
    {
        std::lock_guard lk(mu_);
        status_.stage = st;
        status_.status_text = text;
        if (!pack.empty()) status_.current_pack = pack;
    }
    notify_ui();
}

std::string LexiconUpdater::sha256_file_hex(const std::wstring& path) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return "";

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    std::string result;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
            std::vector<uint8_t> buf(65536);
            DWORD rd = 0;
            bool ok = true;
            while (ReadFile(hf, buf.data(), (DWORD)buf.size(), &rd, nullptr) && rd > 0) {
                if (BCryptHashData(h, buf.data(), rd, 0) != 0) { ok = false; break; }
            }
            if (ok) {
                uint8_t digest[32] = {};
                if (BCryptFinishHash(h, digest, sizeof(digest), 0) == 0) {
                    result = to_hex_lower(digest, sizeof(digest));
                }
            }
            BCryptDestroyHash(h);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    CloseHandle(hf);
    return result;
}

std::string LexiconUpdater::hmac_sha256_hex(const std::string& data, const std::string& key) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    std::string result;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) == 0) {
        if (BCryptCreateHash(alg, &h, nullptr, 0,
                             reinterpret_cast<PUCHAR>(const_cast<char*>(key.data())),
                             (ULONG)key.size(), 0) == 0) {
            if (BCryptHashData(h, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                               (ULONG)data.size(), 0) == 0) {
                uint8_t digest[32] = {};
                if (BCryptFinishHash(h, digest, sizeof(digest), 0) == 0) {
                    result = to_hex_lower(digest, sizeof(digest));
                }
            }
            BCryptDestroyHash(h);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return result;
}

bool LexiconUpdater::parse_manifest_json(const std::string& json_text, RemoteManifest& out) {
    out = RemoteManifest{};
    JsonScanner js{json_text, 0};
    if (!js.consume('{')) return false;
    if (js.consume('}')) return false;
    while (js.pos < js.s.size()) {
        std::string k;
        if (!js.read_string(k) || !js.consume(':')) return false;
        int64_t iv = 0;
        if (k == "schema_version") { if (!js.read_int64(iv)) return false; out.schema_version = (int)iv; }
        else if (k == "release_version") { if (!js.read_string(out.release_version)) return false; }
        else if (k == "published_at") { if (!js.read_string(out.published_at)) return false; }
        else if (k == "published_ts") { if (!js.read_int64(out.published_ts)) return false; }
        else if (k == "min_client_version") { if (!js.read_string(out.min_client_version)) return false; }
        else if (k == "changelog") { if (!js.read_string(out.changelog)) return false; }
        else if (k == "packs") {
            if (!js.consume('[')) return false;
            if (!js.consume(']')) {
                while (js.pos < js.s.size()) {
                    RemotePackInfo p;
                    if (!parse_pack_obj(js, p)) return false;
                    if (!p.id.empty()) out.packs.push_back(std::move(p));
                    if (js.consume(',')) continue;
                    if (!js.consume(']')) return false;
                    break;
                }
            }
        } else {
            if (!js.skip_value()) return false;
        }
        if (js.consume(',')) continue;
        return js.consume('}') && out.schema_version == 1 && !out.packs.empty();
    }
    return false;
}

std::string LexiconUpdater::resolve_url(const std::string& rel_or_abs) const {
    if (rel_or_abs.rfind("http://", 0) == 0 || rel_or_abs.rfind("https://", 0) == 0) {
        return rel_or_abs;
    }
    std::string base;
    {
        std::lock_guard lk(mu_);
        base = manifest_url_;
    }
    auto slash = base.rfind('/');
    if (slash == std::string::npos) return rel_or_abs;
    return base.substr(0, slash + 1) + rel_or_abs;
}

bool LexiconUpdater::http_get_string(const std::string& url, std::string& out_body, int* out_http_status) {
    std::wstring host, path;
    INTERNET_PORT port = 80;
    bool is_https = false;
    if (!crack_url(url, host, port, path, is_https)) return false;

    HINTERNET hSess = WinHttpOpen(L"CipherIME-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 4000, 5000, 5000, 10000);

    HINTERNET hConn = WinHttpConnect(hSess, host.c_str(), port, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return false; }

    DWORD flags = is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status_code = 0, sz = sizeof(status_code);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sz, WINHTTP_NO_HEADER_INDEX);
        if (out_http_status) *out_http_status = (int)status_code;
        if (status_code == 200) {
            out_body.clear();
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                std::string chunk(avail, '\0');
                DWORD rd = 0;
                if (WinHttpReadData(hReq, chunk.data(), avail, &rd) && rd > 0) {
                    out_body.append(chunk.data(), rd);
                } else break;
            }
            ok = true;
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return ok;
}

bool LexiconUpdater::http_download_resumable(const std::string& url, const std::wstring& dest_part_path,
                                             uint64_t expected_size, std::string* out_err) {
    std::wstring host, path;
    INTERNET_PORT port = 80;
    bool is_https = false;
    if (!crack_url(url, host, port, path, is_https)) {
        if (out_err) *out_err = "无效的下载地址";
        return false;
    }

    const int max_retries = 3;
    const int backoff_ms[3] = {250, 600, 1200};

    for (int attempt = 0; attempt < max_retries; ++attempt) {
        if (stop_flag_.load()) return false;

        // Check existing partial file size for HTTP Range resume
        uint64_t existing_bytes = 0;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(dest_part_path.c_str(), GetFileExInfoStandard, &fad)) {
            ULARGE_INTEGER uli{};
            uli.LowPart = fad.nFileSizeLow;
            uli.HighPart = fad.nFileSizeHigh;
            existing_bytes = uli.QuadPart;
            if (expected_size > 0 && existing_bytes >= expected_size) {
                return true; // Already completely downloaded
            }
        }

        HINTERNET hSess = WinHttpOpen(L"CipherIME-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSess) continue;
        WinHttpSetTimeouts(hSess, 4000, 5000, 5000, 15000);

        HINTERNET hConn = WinHttpConnect(hSess, host.c_str(), port, 0);
        if (!hConn) { WinHttpCloseHandle(hSess); continue; }

        DWORD flags = is_https ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); continue; }

        std::wstring extra_hdr;
        if (existing_bytes > 0) {
            extra_hdr = L"Range: bytes=" + std::to_wstring(existing_bytes) + L"-\r\n";
        }

        bool done = false;
        if (WinHttpSendRequest(hReq, extra_hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra_hdr.c_str(),
                               (DWORD)extra_hdr.size(), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hReq, nullptr)) {
            DWORD status_code = 0, sz = sizeof(status_code);
            WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sz, WINHTTP_NO_HEADER_INDEX);

            if (status_code == 200 || status_code == 206) {
                bool append_mode = (status_code == 206 && existing_bytes > 0);
                HANDLE hf = CreateFileW(dest_part_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                        append_mode ? OPEN_ALWAYS : CREATE_ALWAYS,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hf != INVALID_HANDLE_VALUE) {
                    if (append_mode) {
                        LARGE_INTEGER li{};
                        li.QuadPart = (LONGLONG)existing_bytes;
                        SetFilePointerEx(hf, li, nullptr, FILE_BEGIN);
                    } else {
                        existing_bytes = 0;
                    }

                    uint64_t written_total = existing_bytes;
                    {
                        std::lock_guard lk(mu_);
                        status_.downloaded_bytes = written_total;
                        status_.total_bytes = expected_size;
                    }

                    std::vector<uint8_t> buf(32768);
                    DWORD avail = 0;
                    bool io_ok = true;
                    while (!stop_flag_.load() && WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                        DWORD to_read = std::min<DWORD>(avail, (DWORD)buf.size());
                        DWORD rd = 0;
                        if (!WinHttpReadData(hReq, buf.data(), to_read, &rd) || rd == 0) {
                            io_ok = false;
                            break;
                        }
                        DWORD wr = 0;
                        if (!WriteFile(hf, buf.data(), rd, &wr, nullptr) || wr != rd) {
                            io_ok = false;
                            break;
                        }
                        written_total += wr;
                        {
                            std::lock_guard lk(mu_);
                            status_.downloaded_bytes = written_total;
                            if (expected_size > 0) status_.total_bytes = expected_size;
                        }
                    }
                    CloseHandle(hf);
                    if (io_ok && (expected_size == 0 || written_total == expected_size)) {
                        done = true;
                    }
                }
            }
        }

        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);

        if (done) return true;
        if (attempt + 1 < max_retries) Sleep(backoff_ms[attempt]);
    }

    if (out_err) *out_err = "下载失败（已自动重试 3 次）";
    return false;
}

void LexiconUpdater::recompute_available_updates_locked() {
    if (!has_manifest_) {
        status_.available_updates = 0;
        return;
    }
    auto local_packs = lexicon_.list_packs();
    std::unordered_map<std::string, bool> installed_ids;
    for (const auto& p : local_packs) installed_ids[p.id] = true;

    int cnt = 0;
    for (const auto& rp : manifest_.packs) {
        if (installed_ids.count(rp.id)) {
            auto it = installed_versions_.find(rp.id);
            if (it == installed_versions_.end() || it->second != rp.version) {
                ++cnt;
            }
        }
    }
    status_.available_updates = cnt;
    status_.latest_release_version = manifest_.release_version;
}

bool LexiconUpdater::check_for_updates(std::string* out_err) {
    set_status_text(UpdaterStage::Checking, "正在连接词库服务器检查更新...");
    std::string url, key;
    {
        std::lock_guard lk(mu_);
        url = manifest_url_;
        key = signing_key_;
    }

    std::string body;
    int http_code = 0;
    if (!http_get_string(url, body, &http_code)) {
        if (out_err) *out_err = "无法连接词库服务器（当前可继续离线打字）";
        set_status_text(UpdaterStage::Offline, "离线模式（服务器未连接，本地词库正常运行）");
        return false;
    }

    // Verify HMAC-SHA256 signature:
    // Preferred: atomic self-contained signed envelope inside manifest.json (zero CDN cache skew!)
    // Fallback: legacy separate manifest.sig file
    std::string payload_to_parse;
    const std::string env_prefix = "{\"signature\":\"";
    const std::string pay_marker = "\",\n\"payload\":";
    if (body.rfind(env_prefix, 0) == 0) {
        auto mpos = body.find(pay_marker, env_prefix.size());
        if (mpos == std::string::npos) {
            if (out_err) *out_err = "签名信封格式损坏，已拒绝";
            set_status_text(UpdaterStage::Failed, "安全校验失败：信封格式异常");
            return false;
        }
        std::string embedded_sig = body.substr(env_prefix.size(), mpos - env_prefix.size());
        std::string rest = body.substr(mpos + pay_marker.size());
        while (!rest.empty() && (rest.back() == '\r' || rest.back() == '\n' || rest.back() == ' ')) rest.pop_back();
        if (rest.empty() || rest.back() != '}') {
            if (out_err) *out_err = "签名信封尾部损坏，已拒绝";
            set_status_text(UpdaterStage::Failed, "安全校验失败：信封尾部异常");
            return false;
        }
        rest.pop_back(); // strip envelope closing '}'
        std::string expected_sig = hmac_sha256_hex(rest, key);
        if (!constant_time_eq(embedded_sig, expected_sig)) {
            if (out_err) *out_err = "词库清单数字签名校验失败（疑似被篡改），已拒绝";
            set_status_text(UpdaterStage::Failed, "安全校验失败：签名不匹配，已拒绝");
            return false;
        }
        payload_to_parse = std::move(rest);
    } else {
        std::string sig_url = resolve_url("manifest.sig");
        std::string sig_body;
        if (!http_get_string(sig_url, sig_body) || trim_ws(sig_body).empty()) {
            if (out_err) *out_err = "缺少词库清单数字签名，已拒绝更新";
            set_status_text(UpdaterStage::Failed, "安全校验失败：缺少数字签名");
            return false;
        }
        std::string expected_sig = hmac_sha256_hex(body, key);
        if (!constant_time_eq(trim_ws(sig_body), expected_sig)) {
            if (out_err) *out_err = "词库清单数字签名校验失败（疑似被篡改），已拒绝";
            set_status_text(UpdaterStage::Failed, "安全校验失败：签名不匹配，已拒绝");
            return false;
        }
        payload_to_parse = body;
    }

    RemoteManifest parsed;
    if (!parse_manifest_json(payload_to_parse, parsed)) {
        if (out_err) *out_err = "词库清单格式解析失败";
        set_status_text(UpdaterStage::Failed, "清单格式异常");
        return false;
    }

    {
        std::lock_guard lk(mu_);
        manifest_ = std::move(parsed);
        has_manifest_ = true;
        status_.last_check_ts = now_epoch();
        status_.last_check_time = now_time_str();
        recompute_available_updates_locked();
        if (status_.available_updates > 0) {
            status_.status_text = "发现 " + std::to_string(status_.available_updates) +
                                  " 个词库可更新 (v" + manifest_.release_version + ")";
        } else {
            status_.status_text = "已是最新版本 (v" + manifest_.release_version + ")";
        }
        status_.stage = UpdaterStage::Done;
    }
    save_local_state();
    notify_ui();
    return true;
}

bool LexiconUpdater::install_or_update_pack(const std::string& pack_id, bool enable_if_new, std::string* out_err) {
    RemotePackInfo target;
    std::string cur_ver;
    {
        std::lock_guard lk(mu_);
        if (!has_manifest_) {
            if (out_err) *out_err = "尚未拉取远端词库清单";
            return false;
        }
        bool found = false;
        for (const auto& p : manifest_.packs) {
            if (p.id == pack_id) { target = p; found = true; break; }
        }
        if (!found) {
            if (out_err) *out_err = "远端清单中不存在词库: " + pack_id;
            return false;
        }
        auto it = installed_versions_.find(pack_id);
        if (it != installed_versions_.end()) cur_ver = it->second;
    }

    std::wstring live_path = packs_dir_ + L"\\" + utf8_to_wide(pack_id) + L".cimedb";
    bool local_exists = (GetFileAttributesW(live_path.c_str()) != INVALID_FILE_ATTRIBUTES);

    // 1. Check if incremental delta patch is applicable
    const RemoteDeltaInfo* chosen_delta = nullptr;
    if (local_exists && !cur_ver.empty()) {
        for (const auto& d : target.deltas) {
            if (d.from_version == cur_ver) { chosen_delta = &d; break; }
        }
    }

    std::wstring staged_new = staging_dir_ + L"\\" + utf8_to_wide(pack_id) + L"_new.cimedb";
    DeleteFileW(staged_new.c_str());

    bool used_delta = false;
    DeltaApplyStats dstats{};

    if (chosen_delta) {
        set_status_text(UpdaterStage::Downloading, "正在增量下载 " + target.name + "...", pack_id);
        std::wstring delta_part = staging_dir_ + L"\\" + utf8_to_wide(pack_id) + L".cimedelta.part";
        std::string derr;
        if (http_download_resumable(resolve_url(chosen_delta->url), delta_part, chosen_delta->size, &derr)) {
            set_status_text(UpdaterStage::Verifying, "正在校验增量补丁 SHA-256...", pack_id);
            std::string got_sha = sha256_file_hex(delta_part);
            if (constant_time_eq(got_sha, chosen_delta->sha256)) {
                set_status_text(UpdaterStage::Applying, "正在后台应用增量补丁...", pack_id);
                if (Lexicon::apply_delta_patch(live_path, delta_part, staged_new, &dstats)) {
                    // Double-check resulting .cimedb matches full_sha256!
                    if (constant_time_eq(sha256_file_hex(staged_new), target.full_sha256)) {
                        used_delta = true;
                    }
                }
            }
            DeleteFileW(delta_part.c_str());
        }
    }

    // 2. Full pack download (if new pack or delta unavailable/mismatched)
    if (!used_delta) {
        set_status_text(UpdaterStage::Downloading, "正在下载 " + target.name + "...", pack_id);
        std::wstring full_part = staging_dir_ + L"\\" + utf8_to_wide(pack_id) + L".cimedb.part";
        std::string ferr;
        if (!http_download_resumable(resolve_url(target.full_url), full_part, target.full_size, &ferr)) {
            if (out_err) *out_err = ferr;
            set_status_text(UpdaterStage::Failed, target.name + " 下载失败", pack_id);
            return false;
        }
        set_status_text(UpdaterStage::Verifying, "正在校验完整性 SHA-256...", pack_id);
        std::string got_sha = sha256_file_hex(full_part);
        if (!constant_time_eq(got_sha, target.full_sha256)) {
            DeleteFileW(full_part.c_str());
            if (out_err) *out_err = "SHA-256 完整性校验失败，损坏或篡改的词库已被拒绝";
            set_status_text(UpdaterStage::Failed, "完整性校验失败，已拒绝损坏文件", pack_id);
            append_history({now_time_str(), pack_id, cur_ver, target.version, "full", 0, 0, 0, false, "SHA-256 mismatch"});
            return false;
        }
        MoveFileExW(full_part.c_str(), staged_new.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    // 3. Structural validation before touching live pack
    if (!Lexicon::validate_pack_file(staged_new)) {
        DeleteFileW(staged_new.c_str());
        if (out_err) *out_err = "词库二进制结构损坏，已拒绝安装";
        set_status_text(UpdaterStage::Failed, "词库结构校验失败，已拒绝", pack_id);
        return false;
    }

    // 4. Backup previous live pack for instant rollback
    std::wstring pack_bak_dir = backup_dir_ + L"\\" + utf8_to_wide(pack_id);
    std::wstring bak_path = pack_bak_dir + L"\\prev.cimedb";
    std::wstring bak_ver_file = pack_bak_dir + L"\\prev.ver";
    if (local_exists) {
        CreateDirectoryW(pack_bak_dir.c_str(), nullptr);
        CopyFileW(live_path.c_str(), bak_path.c_str(), FALSE);
        std::ofstream vofs(bak_ver_file.c_str(), std::ios::trunc);
        if (vofs.is_open()) vofs << (cur_ver.empty() ? "builtin" : cur_ver);
    }

    // 5. Atomic file replace + lock-minimized in-memory hot-swap (rollback automatically on failure!)
    set_status_text(UpdaterStage::Applying, "正在原子热切换 " + target.name + "...", pack_id);
    if (!MoveFileExW(staged_new.c_str(), live_path.c_str(), MOVEFILE_REPLACE_EXISTING) ||
        !lexicon_.atomic_swap_pack(live_path, enable_if_new)) {
        // Automatic rollback!
        if (local_exists && GetFileAttributesW(bak_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(bak_path.c_str(), live_path.c_str(), FALSE);
            lexicon_.atomic_swap_pack(live_path, true);
        }
        DeleteFileW(staged_new.c_str());
        if (out_err) *out_err = "原子切换失败，已自动回滚至旧版本";
        set_status_text(UpdaterStage::Failed, "更新失败，已自动回滚", pack_id);
        append_history({now_time_str(), pack_id, cur_ver, target.version, used_delta ? "delta" : "full",
                        0, 0, 0, false, "swap failed -> rolled back"});
        return false;
    }

    {
        std::lock_guard lk(mu_);
        installed_versions_[pack_id] = target.version;
        status_.last_added = used_delta ? dstats.added : target.entry_count;
        status_.last_updated = dstats.updated;
        status_.last_removed = dstats.removed;
        recompute_available_updates_locked();
        status_.stage = UpdaterStage::Done;
        status_.status_text = target.name + " 已更新至 v" + target.version +
                              (used_delta ? "（增量更新）" : "（完整安装）");
    }
    save_local_state();
    append_history({now_time_str(), pack_id, cur_ver.empty() ? "none" : cur_ver, target.version,
                    used_delta ? "delta" : "full",
                    used_delta ? dstats.added : target.entry_count,
                    dstats.updated, dstats.removed, true, "ok"});
    notify_ui();
    return true;
}

int LexiconUpdater::update_all_installed(std::string* out_err) {
    if (!check_for_updates(out_err)) return -1;

    auto local_packs = lexicon_.list_packs();
    std::vector<std::string> to_update;
    {
        std::lock_guard lk(mu_);
        for (const auto& lp : local_packs) {
            for (const auto& rp : manifest_.packs) {
                if (rp.id == lp.id) {
                    auto it = installed_versions_.find(lp.id);
                    if (it == installed_versions_.end() || it->second != rp.version) {
                        to_update.push_back(lp.id);
                    }
                    break;
                }
            }
        }
    }

    int updated_count = 0;
    for (const auto& pid : to_update) {
        if (stop_flag_.load()) break;
        if (install_or_update_pack(pid, false, out_err)) {
            ++updated_count;
        }
    }
    return updated_count;
}

bool LexiconUpdater::has_backup(const std::string& pack_id) const {
    std::wstring bak_path = backup_dir_ + L"\\" + utf8_to_wide(pack_id) + L"\\prev.cimedb";
    return GetFileAttributesW(bak_path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool LexiconUpdater::rollback_pack(const std::string& pack_id, std::string* out_err) {
    std::wstring pack_bak_dir = backup_dir_ + L"\\" + utf8_to_wide(pack_id);
    std::wstring bak_path = pack_bak_dir + L"\\prev.cimedb";
    std::wstring bak_ver_file = pack_bak_dir + L"\\prev.ver";
    std::wstring live_path = packs_dir_ + L"\\" + utf8_to_wide(pack_id) + L".cimedb";

    if (!Lexicon::validate_pack_file(bak_path)) {
        if (out_err) *out_err = "没有可用的有效历史备份版本";
        return false;
    }

    std::string old_ver = "builtin";
    std::ifstream vifs(bak_ver_file.c_str());
    if (vifs.is_open()) std::getline(vifs, old_ver);
    old_ver = trim_ws(old_ver);

    if (!CopyFileW(bak_path.c_str(), live_path.c_str(), FALSE) ||
        !lexicon_.atomic_swap_pack(live_path, true)) {
        if (out_err) *out_err = "回滚写入或热加载失败";
        return false;
    }

    std::string prev_live_ver;
    {
        std::lock_guard lk(mu_);
        prev_live_ver = installed_versions_[pack_id];
        installed_versions_[pack_id] = old_ver;
        recompute_available_updates_locked();
        status_.stage = UpdaterStage::Done;
        status_.status_text = "已将 " + pack_id + " 回滚至 v" + old_ver;
    }
    save_local_state();
    append_history({now_time_str(), pack_id, prev_live_ver, old_ver, "rollback", 0, 0, 0, true, "manual rollback"});
    notify_ui();
    return true;
}

void LexiconUpdater::check_async() {
    std::lock_guard wlk(worker_mu_);
    if (status().busy) return;
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard lk(mu_);
        status_.busy = true;
    }
    worker_ = std::thread([this]() {
        check_for_updates();
        {
            std::lock_guard lk(mu_);
            status_.busy = false;
        }
        notify_ui();
    });
}

void LexiconUpdater::update_all_async() {
    std::lock_guard wlk(worker_mu_);
    if (status().busy) return;
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard lk(mu_);
        status_.busy = true;
    }
    worker_ = std::thread([this]() {
        update_all_installed();
        {
            std::lock_guard lk(mu_);
            status_.busy = false;
        }
        notify_ui();
    });
}

void LexiconUpdater::install_pack_async(const std::string& pack_id, bool enable_if_new) {
    std::lock_guard wlk(worker_mu_);
    if (status().busy) return;
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard lk(mu_);
        status_.busy = true;
    }
    worker_ = std::thread([this, pack_id, enable_if_new]() {
        bool need_check = false;
        {
            std::lock_guard lk(mu_);
            need_check = !has_manifest_;
        }
        if (!need_check || check_for_updates()) {
            install_or_update_pack(pack_id, enable_if_new);
        }
        {
            std::lock_guard lk(mu_);
            status_.busy = false;
        }
        notify_ui();
    });
}

UpdaterStatus LexiconUpdater::status() const {
    std::lock_guard lk(mu_);
    return status_;
}

RemoteManifest LexiconUpdater::remote_manifest() const {
    std::lock_guard lk(mu_);
    return manifest_;
}

std::string LexiconUpdater::installed_version(const std::string& pack_id) const {
    std::lock_guard lk(mu_);
    auto it = installed_versions_.find(pack_id);
    return it == installed_versions_.end() ? "builtin" : it->second;
}

std::vector<UpdateLogEntry> LexiconUpdater::history() const {
    std::lock_guard lk(mu_);
    return history_;
}

void LexiconUpdater::cleanup_staging_cache() {
    std::wstring pat = staging_dir_ + L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW(pat.c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            std::wstring fp = staging_dir_ + L"\\" + fd.cFileName;
            DeleteFileW(fp.c_str());
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}

void LexiconUpdater::load_local_state() {
    std::ifstream ifs(state_file_.c_str());
    if (ifs.is_open()) {
        std::string line;
        while (std::getline(ifs, line)) {
            line = trim_ws(line);
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            if (k == "last_check_ts") {
                try { status_.last_check_ts = std::stoll(v); } catch (...) {}
            } else if (k == "last_check_time") {
                status_.last_check_time = v;
            } else if (k.rfind("ver.", 0) == 0) {
                installed_versions_[k.substr(4)] = v;
            }
        }
    }
    std::ifstream hifs(history_file_.c_str());
    if (hifs.is_open()) {
        std::string line;
        while (std::getline(hifs, line)) {
            line = trim_ws(line);
            if (line.empty()) continue;
            std::istringstream iss(line);
            UpdateLogEntry rec;
            std::string ok_str;
            if (std::getline(iss, rec.timestamp, '|') &&
                std::getline(iss, rec.pack_id, '|') &&
                std::getline(iss, rec.from_ver, '|') &&
                std::getline(iss, rec.to_ver, '|') &&
                std::getline(iss, rec.mode, '|') &&
                std::getline(iss, ok_str, '|')) {
                rec.success = (ok_str == "1");
                std::string a, u, r;
                if (std::getline(iss, a, '|') && std::getline(iss, u, '|') && std::getline(iss, r, '|')) {
                    try {
                        rec.added = (uint32_t)std::stoul(a);
                        rec.updated = (uint32_t)std::stoul(u);
                        rec.removed = (uint32_t)std::stoul(r);
                    } catch (...) {}
                }
                std::getline(iss, rec.message);
                history_.push_back(std::move(rec));
            }
        }
    }
}

void LexiconUpdater::save_local_state() const {
    std::lock_guard lk(mu_);
    std::ofstream ofs(state_file_.c_str(), std::ios::trunc);
    if (!ofs.is_open()) return;
    ofs << "last_check_ts=" << status_.last_check_ts << "\n";
    ofs << "last_check_time=" << status_.last_check_time << "\n";
    for (const auto& [pid, ver] : installed_versions_) {
        ofs << "ver." << pid << "=" << ver << "\n";
    }
}

void LexiconUpdater::append_history(const UpdateLogEntry& rec) {
    std::lock_guard lk(mu_);
    history_.push_back(rec);
    if (history_.size() > 60) history_.erase(history_.begin());
    std::ofstream ofs(history_file_.c_str(), std::ios::app);
    if (ofs.is_open()) {
        ofs << rec.timestamp << "|" << rec.pack_id << "|" << rec.from_ver << "|"
            << rec.to_ver << "|" << rec.mode << "|" << (rec.success ? "1" : "0") << "|"
            << rec.added << "|" << rec.updated << "|" << rec.removed << "|" << rec.message << "\n";
    }
}

} // namespace cime
