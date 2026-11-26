#pragma once
// Ports of com.osudroid.ui.skinning.{IniReader (SkinIniReader.kt), SkinConversion.kt}:
// osu! skin.ini -> the skin.json structure osu!droid reads.

#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include "utils/Json.h"

namespace odv::skin {

struct IniError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// A parsed value, typed as IniReader.parseObject does:
// "0"/"1" -> bool, integers -> int, decimals -> float, "1,2,3" -> int list, else the raw string.
using IniValue = std::variant<bool, int, float, std::vector<int>, std::string>;

class IniReader {
public:
    // Parses skin.ini text (UTF-8; a BOM is ignored).
    explicit IniReader(const std::string& text);

    const IniValue* get(const std::string& section, const std::string& key) const;

    // ini.get<Boolean>(section, key): a bool, or an int 0/1; nullopt otherwise.
    std::optional<bool> getBool(const std::string& section, const std::string& key) const;
    // ini.get<IntArray>(section, key).
    const std::vector<int>* getInts(const std::string& section, const std::string& key) const;

    const std::map<std::string, std::map<std::string, IniValue>>& sections() const { return map_; }

private:
    std::map<std::string, std::map<std::string, IniValue>> map_;
};

// SkinConverter.convertToJson. Throws IniError where Kotlin would throw
// (a colour with fewer than three components).
json::Value convertToJson(const IniReader& ini);

// SkinConverter.mergeMissing: fills `target` with keys from `source` it is missing, recursively.
void mergeMissing(json::Value& target, const json::Value& source);

} // namespace odv::skin
