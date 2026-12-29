#include "core/v_mode_eval.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cctype>

namespace cime {

namespace {

// Clean recursive-descent math expression parser: supports + - * / % ^ ( ) and unary minus
struct ExprParser {
    const std::string& s;
    size_t pos = 0;
    bool ok = true;

    void skip_ws() {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
    }

    double parse_expr() {
        double v = parse_term();
        while (ok) {
            skip_ws();
            if (pos < s.size() && s[pos] == '+') { ++pos; v += parse_term(); }
            else if (pos < s.size() && s[pos] == '-') { ++pos; v -= parse_term(); }
            else break;
        }
        return v;
    }

    double parse_term() {
        double v = parse_power();
        while (ok) {
            skip_ws();
            if (pos < s.size() && s[pos] == '*') { ++pos; v *= parse_power(); }
            else if (pos < s.size() && s[pos] == '/') {
                ++pos;
                double d = parse_power();
                if (std::fabs(d) < 1e-12) { ok = false; return 0.0; }
                v /= d;
            } else if (pos < s.size() && s[pos] == '%') {
                ++pos;
                double d = parse_power();
                if (std::fabs(d) < 1e-12) { ok = false; return 0.0; }
                v = std::fmod(v, d);
            } else break;
        }
        return v;
    }

    double parse_power() {
        double base = parse_unary();
        skip_ws();
        if (ok && pos < s.size() && s[pos] == '^') {
            ++pos;
            double exp = parse_power();
            base = std::pow(base, exp);
        }
        return base;
    }

    double parse_unary() {
        skip_ws();
        if (pos < s.size() && s[pos] == '+') { ++pos; return parse_unary(); }
        if (pos < s.size() && s[pos] == '-') { ++pos; return -parse_unary(); }
        return parse_primary();
    }

    double parse_primary() {
        skip_ws();
        if (pos < s.size() && s[pos] == '(') {
            ++pos;
            double v = parse_expr();
            skip_ws();
            if (pos < s.size() && s[pos] == ')') ++pos;
            else ok = false;
            return v;
        }
        size_t start = pos;
        bool has_digit = false;
        while (pos < s.size() && std::isdigit((unsigned char)s[pos])) { ++pos; has_digit = true; }
        if (pos < s.size() && s[pos] == '.') {
            ++pos;
            while (pos < s.size() && std::isdigit((unsigned char)s[pos])) { ++pos; has_digit = true; }
        }
        if (!has_digit) { ok = false; return 0.0; }
        return std::strtod(s.substr(start, pos - start).c_str(), nullptr);
    }
};

std::string format_number(double v) {
    if (std::isnan(v) || std::isinf(v)) return "";
    if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e15) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.0f", std::round(v));
        return buf;
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6f", v);
    std::string s(buf);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

bool is_pure_number(const std::string& s) {
    if (s.empty()) return false;
    bool dot = false, digit = false;
    for (char c : s) {
        if (std::isdigit((unsigned char)c)) digit = true;
        else if (c == '.' && !dot) dot = true;
        else return false;
    }
    return digit;
}

} // namespace

bool VModeEvaluator::eval_math(const std::string& expr, double& out_val) {
    if (expr.empty()) return false;
    bool has_op = false;
    for (char c : expr) {
        if (c == '+' || c == '-' || c == '*' || c == '/' || c == '^' || c == '%' || c == '(') {
            has_op = true;
            break;
        }
    }
    if (!has_op) return false;
    ExprParser p{expr};
    double v = p.parse_expr();
    p.skip_ws();
    if (!p.ok || p.pos != expr.size() || std::isnan(v) || std::isinf(v)) return false;
    out_val = v;
    return true;
}

std::string VModeEvaluator::to_chinese_number(int64_t val, bool uppercase) {
    static const char* kDigLo[10] = {"零","一","二","三","四","五","六","七","八","九"};
    static const char* kDigHi[10] = {"零","壹","贰","叁","肆","伍","陆","柒","捌","玖"};
    static const char* kUnitLo[4] = {"","十","百","千"};
    static const char* kUnitHi[4] = {"","拾","佰","仟"};
    static const char* kSec[4]    = {"","万","亿","兆"};

    const char** dig = uppercase ? kDigHi : kDigLo;
    const char** unit = uppercase ? kUnitHi : kUnitLo;

    if (val == 0) return dig[0];
    std::string prefix;
    if (val < 0) { prefix = "负"; val = -val; }

    auto section_str = [&](int sec) -> std::string {
        std::string r;
        bool zero = false;
        int d[4] = {sec % 10, (sec / 10) % 10, (sec / 100) % 10, (sec / 1000) % 10};
        for (int i = 3; i >= 0; --i) {
            if (d[i] == 0) {
                if (!r.empty()) zero = true;
            } else {
                if (zero) { r += dig[0]; zero = false; }
                r += dig[d[i]];
                r += unit[i];
            }
        }
        return r;
    };

    std::string res;
    int sec_idx = 0;
    bool need_zero = false;
    while (val > 0 && sec_idx < 4) {
        int sec = (int)(val % 10000);
        if (sec == 0) {
            if (!res.empty()) need_zero = true;
        } else {
            std::string ss = section_str(sec);
            if (need_zero) { res = std::string(dig[0]) + res; need_zero = false; }
            res = ss + kSec[sec_idx] + res;
            if (sec < 1000 && val >= 10000) need_zero = true;
        }
        val /= 10000;
        ++sec_idx;
    }
    return prefix + res;
}

std::string VModeEvaluator::to_financial_rmb(const std::string& num_str) {
    if (!is_pure_number(num_str)) return {};
    static const char* kDigHi[10] = {"零","壹","贰","叁","肆","伍","陆","柒","捌","玖"};

    auto dot = num_str.find('.');
    std::string int_part = (dot == std::string::npos) ? num_str : num_str.substr(0, dot);
    std::string frac_part = (dot == std::string::npos) ? "" : num_str.substr(dot + 1);
    if (int_part.size() > 13) return {};

    int64_t yuan = int_part.empty() ? 0 : std::strtoll(int_part.c_str(), nullptr, 10);
    std::string out = to_chinese_number(yuan, true) + "元";

    int jiao = (frac_part.size() >= 1 && std::isdigit((unsigned char)frac_part[0])) ? (frac_part[0] - '0') : 0;
    int fen  = (frac_part.size() >= 2 && std::isdigit((unsigned char)frac_part[1])) ? (frac_part[1] - '0') : 0;

    if (jiao == 0 && fen == 0) {
        out += "整";
    } else {
        if (jiao > 0) out += std::string(kDigHi[jiao]) + "角";
        else if (yuan > 0) out += "零";
        if (fen > 0) out += std::string(kDigHi[fen]) + "分";
    }
    return out;
}

std::vector<VModeResult> VModeEvaluator::evaluate(const std::string& raw_input) {
    std::vector<VModeResult> out;
    if (raw_input.size() < 2) return out;
    if (raw_input[0] != 'v' && raw_input[0] != '=') return out;

    std::string body = raw_input.substr(1);
    if (body.empty()) return out;

    // 1. Arithmetic expression calculator (e.g. "v12*34+56" or "=100/4")
    double val = 0.0;
    if (eval_math(body, val)) {
        std::string ans = format_number(val);
        if (!ans.empty()) {
            out.push_back({ans, "计算结果"});
            out.push_back({body + "=" + ans, "算式"});
            if (val >= 0.0 && val < 1e12) {
                std::string rmb = to_financial_rmb(ans);
                if (!rmb.empty()) out.push_back({rmb, "大写金额"});
            }
        }
        return out;
    }

    // 2. Pure number conversion in v-mode (e.g. "v1234.56", "v2026")
    if (raw_input[0] == 'v' && is_pure_number(body)) {
        std::string rmb = to_financial_rmb(body);
        if (!rmb.empty()) out.push_back({rmb, "财务大写"});
        if (body.find('.') == std::string::npos && body.size() <= 12) {
            int64_t n = std::strtoll(body.c_str(), nullptr, 10);
            out.push_back({to_chinese_number(n, false), "中文数字"});
            out.push_back({to_chinese_number(n, true), "大写数字"});
            // Digit-by-digit year/code reading (e.g. 2026 -> 二〇二六)
            static const char* kYr[10] = {"〇","一","二","三","四","五","六","七","八","九"};
            std::string yr;
            for (char c : body) yr += kYr[c - '0'];
            out.push_back({yr, "逐位读法"});
        }
    }
    return out;
}

} // namespace cime
