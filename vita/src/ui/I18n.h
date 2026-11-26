#pragma once
// UI languages. Interface text is written in English and passed through tr(); a language's table
// (assets/lang/<code>.json: {"English text": "translation", ...}) replaces it. Text without a translation
// stays English. Button tokens ({cross}, {l}, ...) are kept in translations as they are.
//
// Latin, Vietnamese and Cyrillic come from the base font. Greek, CJK, Thai and Arabic load an extra atlas per
// language (UiResources::setLanguage). Arabic tables are already shaped and in visual order.

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace odv::i18n {

struct Language {
    const char* code;        // "en", "pt-BR", ...
    const char* nativeName;  // shown in the language list, in its own language
};
const std::vector<Language>& languages();
int languageIndex(const std::string& code);  // 0 (English) when unknown

using Reader = std::function<std::optional<std::string>(const std::string& relativePath)>;
// Loads the language's table through `read` ("lang/<code>.json"); English (or a missing file) clears it.
void setLanguage(const std::string& code, const Reader& read);
// Sets a table directly (tests).
void setTable(const std::string& code, const std::string& json);
const std::string& currentLanguage();

// The text in the current language (English when there is no translation).
std::string tr(const std::string& english);

} // namespace odv::i18n
