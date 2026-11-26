#include "utils/Json.h"

#include <cstdio>

#include "math/JavaNumbers.h"

namespace odv::json {

const Value* Value::get(const std::string& key) const {
    const Value* found = nullptr;
    for (const auto& m : members)
        if (m.first == key) found = &m.second;
    return found;
}

void Value::set(const std::string& key, Value v) {
    for (auto& m : members) {
        if (m.first == key) {
            m.second = std::move(v);
            return;
        }
    }
    members.emplace_back(key, std::move(v));
}

const std::string& Value::content() const {
    static const std::string kNull = "null";
    if (!isPrimitive()) throw std::invalid_argument("Element is not a JsonPrimitive");
    return type == Type::Null ? kNull : text;
}

std::optional<int32_t> Value::intOrNull() const { return jvm::toIntOrNull(content()); }
std::optional<float> Value::floatOrNull() const { return jvm::toFloatOrNull(content()); }

std::optional<bool> Value::booleanOrNull() const {
    const std::string& c = content();
    auto ieq = [&](const char* w) {
        size_t i = 0;
        for (; w[i]; ++i) {
            if (i >= c.size()) return false;
            char ch = c[i];
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            if (ch != w[i]) return false;
        }
        return i == c.size();
    };
    if (ieq("true")) return true;
    if (ieq("false")) return false;
    return std::nullopt;
}

// ---------------------------------------------------------------------------

namespace {

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    Value parseDocument() {
        Value v = parseValue();
        skipWs();
        if (pos_ != s_.size()) fail("trailing characters");
        return v;
    }

private:
    const std::string& s_;
    size_t pos_ = 0;
    int depth_ = 0;

    [[noreturn]] void fail(const char* what) const {
        throw ParseError(std::string("JSON parse error at ") + std::to_string(pos_) + ": " + what);
    }

    void skipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) ++pos_;
    }

    char peek() {
        skipWs();
        if (pos_ >= s_.size()) fail("unexpected end");
        return s_[pos_];
    }

    void expect(char c) {
        if (peek() != c) fail("unexpected character");
        ++pos_;
    }

    bool consumeWord(const char* w) {
        size_t n = 0;
        while (w[n]) ++n;
        if (s_.compare(pos_, n, w) != 0) return false;
        pos_ += n;
        return true;
    }

    Value parseValue() {
        if (++depth_ > 256) fail("nesting too deep");
        Value v;
        const char c = peek();
        if (c == '{') v = parseObject();
        else if (c == '[') v = parseArray();
        else if (c == '"') v = Value::string(parseString());
        else if (consumeWord("true")) v = Value::boolean(true);
        else if (consumeWord("false")) v = Value::boolean(false);
        else if (consumeWord("null")) v = Value::null();
        else v = parseNumber();
        --depth_;
        return v;
    }

    Value parseObject() {
        expect('{');
        Value v = Value::object();
        if (peek() == '}') {
            ++pos_;
            return v;
        }
        for (;;) {
            if (peek() != '"') fail("expected key");
            std::string key = parseString();
            expect(':');
            v.members.emplace_back(std::move(key), parseValue());
            const char c = peek();
            ++pos_;
            if (c == '}') return v;
            if (c != ',') fail("expected , or }");
        }
    }

    Value parseArray() {
        expect('[');
        Value v = Value::array();
        if (peek() == ']') {
            ++pos_;
            return v;
        }
        for (;;) {
            v.items.push_back(parseValue());
            const char c = peek();
            ++pos_;
            if (c == ']') return v;
            if (c != ',') fail("expected , or ]");
        }
    }

    Value parseNumber() {
        const size_t start = pos_;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        auto digits = [&] {
            size_t n = 0;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_, ++n;
            return n;
        };
        if (digits() == 0) fail("invalid value");
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (digits() == 0) fail("invalid number");
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (digits() == 0) fail("invalid number");
        }
        return Value::number(s_.substr(start, pos_ - start));
    }

    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    uint32_t hex4() {
        if (pos_ + 4 > s_.size()) fail("bad \\u escape");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else fail("bad \\u escape");
        }
        return v;
    }

    std::string parseString() {
        expect('"');
        std::string out;
        for (;;) {
            if (pos_ >= s_.size()) fail("unterminated string");
            const char c = s_[pos_++];
            if (c == '"') return out;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= s_.size()) fail("unterminated escape");
            const char e = s_[pos_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00 && pos_ + 6 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        const size_t save = pos_;
                        pos_ += 2;
                        const uint32_t lo = hex4();
                        if (lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else pos_ = save;
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: fail("bad escape");
            }
        }
    }
};

void writeTo(std::string& out, const Value& v) {
    switch (v.type) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool:
        case Value::Type::Number: out += v.text; break;
        case Value::Type::String: out += quote(v.text); break;
        case Value::Type::Array:
            out += '[';
            for (size_t i = 0; i < v.items.size(); ++i) {
                if (i) out += ',';
                writeTo(out, v.items[i]);
            }
            out += ']';
            break;
        case Value::Type::Object:
            out += '{';
            for (size_t i = 0; i < v.members.size(); ++i) {
                if (i) out += ',';
                out += quote(v.members[i].first);
                out += ':';
                writeTo(out, v.members[i].second);
            }
            out += '}';
            break;
    }
}

} // namespace

Value parse(const std::string& text) { return Parser(text).parseDocument(); }

std::string write(const Value& v) {
    std::string out;
    writeTo(out, v);
    return out;
}

std::string quote(const std::string& s) {
    // kotlinx printQuoted: escapes ", \ and control characters; other text verbatim.
    std::string out = "\"";
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += ch;
                }
        }
    }
    out += '"';
    return out;
}

} // namespace odv::json
