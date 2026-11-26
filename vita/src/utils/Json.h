#pragma once
// Minimal JSON for mod serialisation (the APIMod list kotlinx.serialization
// produces) and, later, the online API.
//
// Primitives keep their source text (`text`), mirroring kotlinx's
// JsonPrimitive.content, so the Kotlin accessors (intOrNull, floatOrNull,
// booleanOrNull) can be reproduced exactly, including their acceptance of
// quoted numbers.

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace odv::json {

struct ParseError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    std::string text;  // Bool: "true"/"false"; Number: the literal; String: the decoded string
    std::vector<Value> items;
    std::vector<std::pair<std::string, Value>> members;

    static Value null() { return {}; }
    static Value boolean(bool b) { return {Type::Bool, b ? "true" : "false", {}, {}}; }
    static Value number(std::string literal) { return {Type::Number, std::move(literal), {}, {}}; }
    static Value string(std::string s) { return {Type::String, std::move(s), {}, {}}; }
    static Value array() { return {Type::Array, {}, {}, {}}; }
    static Value object() { return {Type::Object, {}, {}, {}}; }

    bool isNull() const { return type == Type::Null; }
    bool isPrimitive() const { return type != Type::Array && type != Type::Object; }
    bool isObject() const { return type == Type::Object; }
    bool isArray() const { return type == Type::Array; }

    // Object member lookup (last occurrence wins, like kotlinx's map).
    const Value* get(const std::string& key) const;
    void set(const std::string& key, Value v);

    // kotlinx JsonPrimitive.content ("null" for JsonNull). Throws for arrays/objects,
    // as `.jsonPrimitive` does.
    const std::string& content() const;
    std::optional<int32_t> intOrNull() const;
    std::optional<float> floatOrNull() const;
    std::optional<bool> booleanOrNull() const;
};

Value parse(const std::string& text);  // throws ParseError
std::string write(const Value& v);     // compact, like Json.encodeToString
std::string quote(const std::string& s);

} // namespace odv::json
