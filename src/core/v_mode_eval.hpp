#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cime {

struct VModeResult {
    std::string text;
    std::string label;
};

// Sogou-style "v" mode utility engine:
//   - Math calculator: "v12*34+56", "v(100-25)/3", "v2^10" -> exact result
//   - Chinese Financial Uppercase Currency: "v1234.56" -> "壹仟贰佰叁拾肆元伍角陆分"
//   - Chinese Number & Year: "v2026" -> "二〇二六", "二千零二十六"
class VModeEvaluator {
public:
    static std::vector<VModeResult> evaluate(const std::string& raw_input);

    // Pure helpers also exposed for unit testing
    static bool eval_math(const std::string& expr, double& out_val);
    static std::string to_financial_rmb(const std::string& num_str);
    static std::string to_chinese_number(int64_t val, bool uppercase = false);
};

} // namespace cime
