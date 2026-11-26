#include "ui/I18n.h"

#include <unordered_map>

#include "utils/Json.h"

namespace odv::i18n {

namespace {
std::string g_code = "en";
std::unordered_map<std::string, std::string> g_table;
} // namespace

const std::vector<Language>& languages() {
    static const std::vector<Language> list = {
        {"en", "English"},
        {"es", "Español"},
        {"fr", "Français"},
        {"de", "Deutsch"},
        {"it", "Italiano"},
        {"pt-BR", "Português (Brasil)"},
        {"pl", "Polski"},
        {"id", "Bahasa Indonesia"},
        {"tr", "Türkçe"},
        {"vi", "Tiếng Việt"},
        {"ru", "Русский"},
        {"uk", "Українська"},
        {"el", "Ελληνικά"},
        {"ja", "日本語"},
        {"ko", "한국어"},
        {"zh-CN", "简体中文"},
        {"zh-TW", "繁體中文"},
        {"th", "ไทย"},
        // Arabic is shaped and in visual order (the font draws left to right): العربية.
        {"ar", "ﺔﻴﺑﺮﻌﻟﺍ"},
    };
    return list;
}

int languageIndex(const std::string& code) {
    const auto& list = languages();
    for (size_t i = 0; i < list.size(); ++i)
        if (code == list[i].code) return static_cast<int>(i);
    return 0;
}

void setTable(const std::string& code, const std::string& text) {
    g_table.clear();
    g_code = code;
    if (code == "en" || text.empty()) return;
    try {
        const json::Value root = json::parse(text);
        if (!root.isObject()) return;
        for (const auto& [key, value] : root.members)
            if (value.type == json::Value::Type::String && !value.text.empty()) g_table[key] = value.text;
    } catch (const std::exception&) {
        g_table.clear();
    }
}

void setLanguage(const std::string& code, const Reader& read) {
    const std::string c = languages()[static_cast<size_t>(languageIndex(code))].code;
    if (c == "en" || !read) {
        setTable("en", "");
        return;
    }
    const auto text = read("lang/" + c + ".json");
    setTable(c, text ? *text : std::string());
}

const std::string& currentLanguage() { return g_code; }

std::string tr(const std::string& english) {
    if (g_table.empty()) return english;
    auto it = g_table.find(english);
    return it == g_table.end() ? english : it->second;
}

} // namespace odv::i18n
