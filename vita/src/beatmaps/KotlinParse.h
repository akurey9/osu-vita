#pragma once
// JVM-compatible string handling for the beatmap parser:
//  - Kotlin String.split (keeps trailing empty strings) + dropLastWhile empty
//  - String.toInt()      (strict: optional sign + ASCII digits, overflow throws)
//  - String.toFloat()/toDouble() (Java FloatingDecimal grammar: trims chars
//    <= ' ', accepts NaN/Infinity and an f/F/d/D suffix; hex floats are not
//    supported and throw)
// Failures throw NumberFormatError so the caller can skip the line, like Kotlin.

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace odv::kt {

struct NumberFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        size_t pos = s.find(sep, start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            return out;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
}

inline std::vector<std::string> dropLastEmpty(std::vector<std::string> v) {
    while (!v.empty() && v.back().empty()) v.pop_back();
    return v;
}

inline std::vector<std::string> splitDrop(const std::string& s, char sep) { return dropLastEmpty(split(s, sep)); }

// Kotlin `trim { it <= ' ' }`.
inline std::string trimJava(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && static_cast<unsigned char>(s[b]) <= ' ') ++b;
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') --e;
    return s.substr(b, e - b);
}

inline bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

inline std::optional<int32_t> toIntOrNull(const std::string& s) {
    if (s.empty()) return std::nullopt;
    size_t i = 0;
    bool neg = false;
    if (s[0] == '-' || s[0] == '+') {
        if (s.size() == 1) return std::nullopt;
        neg = s[0] == '-';
        i = 1;
    }
    int64_t v = 0;
    for (; i < s.size(); ++i) {
        char c = s[i];
        if (c < '0' || c > '9') return std::nullopt;
        v = v * 10 + (c - '0');
        if (v > 2147483648LL) return std::nullopt;
    }
    if (neg) v = -v;
    if (v > std::numeric_limits<int32_t>::max() || v < std::numeric_limits<int32_t>::min()) return std::nullopt;
    return static_cast<int32_t>(v);
}

inline int32_t toInt(const std::string& s) {
    auto v = toIntOrNull(s);
    if (!v) throw NumberFormatError("For input string: \"" + s + "\"");
    return *v;
}

// Validates the Java decimal floating-point grammar and returns the
// substring strtod/strtof should consume (suffix removed), or nullopt.
inline std::optional<std::string> javaFloatLiteral(const std::string& raw, bool& isNaN, int& infSign) {
    isNaN = false;
    infSign = 0;
    std::string s = trimJava(raw);
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';

    std::string rest = s.substr(i);
    if (rest == "NaN") { isNaN = true; return std::string(); }
    if (rest == "Infinity") { infSign = neg ? -1 : 1; return std::string(); }

    size_t j = i;
    size_t digits = 0;
    while (j < s.size() && s[j] >= '0' && s[j] <= '9') { ++j; ++digits; }
    if (j < s.size() && s[j] == '.') {
        ++j;
        while (j < s.size() && s[j] >= '0' && s[j] <= '9') { ++j; ++digits; }
    }
    if (digits == 0) return std::nullopt;

    if (j < s.size() && (s[j] == 'e' || s[j] == 'E')) {
        ++j;
        if (j < s.size() && (s[j] == '+' || s[j] == '-')) ++j;
        size_t expDigits = 0;
        while (j < s.size() && s[j] >= '0' && s[j] <= '9') { ++j; ++expDigits; }
        if (expDigits == 0) return std::nullopt;
    }

    size_t end = j;
    if (j < s.size() && (s[j] == 'f' || s[j] == 'F' || s[j] == 'd' || s[j] == 'D')) ++j;
    if (j != s.size()) return std::nullopt;

    return s.substr(0, end);
}

inline double toDouble(const std::string& s) {
    bool nan;
    int inf;
    auto lit = javaFloatLiteral(s, nan, inf);
    if (!lit) throw NumberFormatError("For input string: \"" + s + "\"");
    if (nan) return std::numeric_limits<double>::quiet_NaN();
    if (inf) return inf * std::numeric_limits<double>::infinity();
    return std::strtod(lit->c_str(), nullptr);
}

inline float toFloat(const std::string& s) {
    bool nan;
    int inf;
    auto lit = javaFloatLiteral(s, nan, inf);
    if (!lit) throw NumberFormatError("For input string: \"" + s + "\"");
    if (nan) return std::numeric_limits<float>::quiet_NaN();
    if (inf) return inf * std::numeric_limits<float>::infinity();
    // strtof rounds the decimal directly to float, like Float.parseFloat.
    return std::strtof(lit->c_str(), nullptr);
}

} // namespace odv::kt
