#include "math/JavaNumbers.h"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace odv::jvm {

Decimal shortestDecimal(float f) {
    Decimal d;
    d.negative = std::signbit(f);
    const float a = std::fabs(f);
    char buf[64];

    // printf's %e rounds the exact binary value correctly, so the first digit
    // count that parses back to the same float gives the shortest (and, among
    // equally short candidates, the closest) representation.
    for (int n = 1; n <= 9; ++n) {
        std::snprintf(buf, sizeof(buf), "%.*e", n - 1, static_cast<double>(a));
        if (std::strtof(buf, nullptr) == a) break;
    }

    std::string digits;
    const char* p = buf;
    for (; *p && *p != 'e'; ++p)
        if (*p >= '0' && *p <= '9') digits += *p;
    d.exponent = *p == 'e' ? std::atoi(p + 1) : 0;

    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    d.digits = digits;
    return d;
}

std::string floatToString(float f) {
    if (std::isnan(f)) return "NaN";
    if (std::isinf(f)) return f > 0 ? "Infinity" : "-Infinity";
    if (f == 0.f) return std::signbit(f) ? "-0.0" : "0.0";

    const Decimal d = shortestDecimal(f);
    std::string s = d.negative ? "-" : "";

    if (d.exponent >= -3 && d.exponent < 7) {
        if (d.exponent >= 0) {
            std::string intPart = d.digits.substr(0, std::min<size_t>(d.digits.size(), d.exponent + 1));
            while (static_cast<int>(intPart.size()) < d.exponent + 1) intPart += '0';
            std::string frac =
                d.digits.size() > static_cast<size_t>(d.exponent + 1) ? d.digits.substr(d.exponent + 1) : "0";
            s += intPart + "." + frac;
        } else {
            s += "0." + std::string(-d.exponent - 1, '0') + d.digits;
        }
    } else {
        s += d.digits.substr(0, 1) + "." + (d.digits.size() > 1 ? d.digits.substr(1) : "0") + "E" +
             std::to_string(d.exponent);
    }
    return s;
}

namespace {
std::string formatJava(bool negative, const std::string& digits, int exponent) {
    std::string s = negative ? "-" : "";
    if (exponent >= -3 && exponent < 7) {
        if (exponent >= 0) {
            std::string intPart = digits.substr(0, std::min<size_t>(digits.size(), exponent + 1));
            while (static_cast<int>(intPart.size()) < exponent + 1) intPart += '0';
            std::string frac = digits.size() > static_cast<size_t>(exponent + 1) ? digits.substr(exponent + 1) : "0";
            s += intPart + "." + frac;
        } else {
            s += "0." + std::string(-exponent - 1, '0') + digits;
        }
    } else {
        s += digits.substr(0, 1) + "." + (digits.size() > 1 ? digits.substr(1) : "0") + "E" + std::to_string(exponent);
    }
    return s;
}
} // namespace

std::string doubleToString(double d) {
    if (std::isnan(d)) return "NaN";
    if (std::isinf(d)) return d > 0 ? "Infinity" : "-Infinity";
    if (d == 0.0) return std::signbit(d) ? "-0.0" : "0.0";
    const double a = std::fabs(d);
    char buf[64];
    for (int n = 1; n <= 17; ++n) {
        std::snprintf(buf, sizeof(buf), "%.*e", n - 1, a);
        if (std::strtod(buf, nullptr) == a) break;
    }
    std::string digits;
    const char* p = buf;
    for (; *p && *p != 'e'; ++p)
        if (*p >= '0' && *p <= '9') digits += *p;
    const int exponent = *p == 'e' ? std::atoi(p + 1) : 0;
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    return formatJava(std::signbit(d), digits, exponent);
}

float preciseRoundBy(float v, int precision) {
    if (precision < 0) throw std::invalid_argument("Precision must be non-negative");
    if (std::isnan(v) || std::isinf(v)) return v;
    if (std::fabs(v) >= FLT_MAX) return v >= 0 ? std::numeric_limits<float>::infinity()
                                               : -std::numeric_limits<float>::infinity();
    if (v == 0.f) return 0.f;  // BigDecimal has no negative zero

    // BigDecimal(Float.toString(v)).setScale(precision, HALF_UP).toFloat()
    const Decimal d = shortestDecimal(v);
    const int n = static_cast<int>(d.digits.size());
    const int keep = d.exponent + precision + 1;  // digits with weight >= 10^-precision
    if (keep >= n) return v;                       // already representable at this scale

    std::string kept = keep > 0 ? d.digits.substr(0, keep) : "";
    const bool roundUp = keep >= 0 && d.digits[keep] >= '5';
    if (roundUp) {
        int i = static_cast<int>(kept.size()) - 1;
        for (; i >= 0 && kept[i] == '9'; --i) kept[i] = '0';
        if (i >= 0) ++kept[i];
        else kept.insert(kept.begin(), '1');
    }
    if (kept.empty()) return 0.f;

    // `kept` is the unscaled value; the result is kept * 10^-precision, parsed
    // with correct rounding (BigDecimal.floatValue goes through parseFloat).
    std::string text = (d.negative ? "-" : "") + kept + "e-" + std::to_string(precision);
    return std::strtof(text.c_str(), nullptr);
}

namespace {

std::string trimJvm(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && static_cast<unsigned char>(s[b]) <= 0x20) ++b;
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= 0x20) --e;
    return s.substr(b, e - b);
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

} // namespace

std::optional<float> toFloatOrNull(const std::string& in) {
    std::string s = trimJvm(in);
    if (s.empty()) return std::nullopt;

    size_t i = 0;
    bool neg = false;
    if (s[i] == '+' || s[i] == '-') neg = s[i++] == '-';
    std::string rest = s.substr(i);
    if (!rest.empty() && (rest.back() == 'f' || rest.back() == 'F' || rest.back() == 'd' || rest.back() == 'D') &&
        rest != "NaN" && rest != "Infinity")
        rest.pop_back();

    if (rest == "NaN") return std::numeric_limits<float>::quiet_NaN();
    if (rest == "Infinity") return neg ? -std::numeric_limits<float>::infinity() : std::numeric_limits<float>::infinity();

    // Decimal grammar: digits [. digits] [e [+-] digits], with at least one mantissa digit.
    size_t j = 0;
    size_t mantissaDigits = 0;
    while (j < rest.size() && isDigit(rest[j])) ++j, ++mantissaDigits;
    if (j < rest.size() && rest[j] == '.') {
        ++j;
        while (j < rest.size() && isDigit(rest[j])) ++j, ++mantissaDigits;
    }
    if (mantissaDigits == 0) return std::nullopt;
    if (j < rest.size() && (rest[j] == 'e' || rest[j] == 'E')) {
        ++j;
        if (j < rest.size() && (rest[j] == '+' || rest[j] == '-')) ++j;
        size_t expDigits = 0;
        while (j < rest.size() && isDigit(rest[j])) ++j, ++expDigits;
        if (expDigits == 0) return std::nullopt;
    }
    if (j != rest.size()) return std::nullopt;  // hex floats are not accepted here

    float v = std::strtof(rest.c_str(), nullptr);
    return neg ? -v : v;
}

std::optional<int64_t> toLongOrNull(const std::string& s) {
    if (s.empty()) return std::nullopt;
    size_t i = 0;
    bool neg = false;
    if (s[0] == '+' || s[0] == '-') {
        neg = s[0] == '-';
        if (s.size() == 1) return std::nullopt;
        i = 1;
    }
    // Accumulate negatively so Long.MIN_VALUE parses.
    int64_t result = 0;
    const int64_t limit = neg ? std::numeric_limits<int64_t>::min() : -std::numeric_limits<int64_t>::max();
    for (; i < s.size(); ++i) {
        if (!isDigit(s[i])) return std::nullopt;
        const int digit = s[i] - '0';
        if (result < limit / 10) return std::nullopt;
        result *= 10;
        if (result < limit + digit) return std::nullopt;
        result -= digit;
    }
    return neg ? result : -result;
}

std::optional<int32_t> toIntOrNull(const std::string& s) {
    auto v = toLongOrNull(s);
    if (!v || *v < std::numeric_limits<int32_t>::min() || *v > std::numeric_limits<int32_t>::max()) return std::nullopt;
    return static_cast<int32_t>(*v);
}

} // namespace odv::jvm
