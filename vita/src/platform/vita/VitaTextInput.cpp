// sceImeDialog (psp2/ime_dialog.h) over vitaGL.

#include "platform/vita/VitaTextInput.h"

#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/system_param.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "gfx/BitmapFont.h"

namespace odv {

namespace {

std::vector<SceWChar16> toUtf16(const std::string& utf8, size_t maxUnits) {
    std::vector<SceWChar16> out;
    for (uint32_t cp : gfx::decodeUtf8(utf8)) {
        if (out.size() + 2 > maxUnits) break;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<SceWChar16>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<SceWChar16>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<SceWChar16>(cp));
        }
    }
    out.push_back(0);
    return out;
}

std::string toUtf8(const SceWChar16* s) {
    std::string out;
    for (size_t i = 0; s[i]; ++i) {
        uint32_t cp = s[i];
        if (cp >= 0xD800 && cp < 0xDC00 && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            ++i;
        }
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
    return out;
}

void initCommonDialogOnce() {
    static bool done = false;
    if (done) return;
    done = true;
    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    std::memset(&init, 0, sizeof(init));
    std::memset(&boot, 0, sizeof(boot));
    sceAppUtilInit(&init, &boot);  // fails harmlessly if something already initialised it
    SceCommonDialogConfigParam config;
    sceCommonDialogConfigParamInit(&config);
    int language = 0, enter = 0;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &language) >= 0)
        config.language = static_cast<SceSystemParamLang>(language);
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter) >= 0)
        config.enterButtonAssign = static_cast<SceSystemParamEnterButtonAssign>(enter);
    sceCommonDialogSetConfigParam(&config);
}

std::string& lastError() {
    static std::string e;
    return e;
}

} // namespace

const std::string& vitaTextInputError() { return lastError(); }

std::optional<std::string> vitaAskText(const std::string& title, const std::string& initial, int maxLength,
                                       const std::function<void()>& drawFrame) {
    initCommonDialogOnce();
    if (maxLength < 1) maxLength = 1;
    if (maxLength > SCE_IME_DIALOG_MAX_TEXT_LENGTH) maxLength = SCE_IME_DIALOG_MAX_TEXT_LENGTH;

    std::vector<SceWChar16> titleText = toUtf16(title, SCE_IME_DIALOG_MAX_TITLE_LENGTH);
    std::vector<SceWChar16> initialText = toUtf16(initial, static_cast<size_t>(maxLength) + 1);
    std::vector<SceWChar16> buffer(static_cast<size_t>(SCE_IME_DIALOG_MAX_TEXT_LENGTH) + 1, 0);

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0;  // every language the system offers
    param.languagesForced = SCE_FALSE;
    param.type = SCE_IME_TYPE_DEFAULT;
    param.option = 0;
    param.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    param.title = titleText.data();
    param.maxTextLength = static_cast<SceUInt32>(maxLength);
    param.initialText = initialText.data();
    param.inputTextBuffer = buffer.data();
    lastError().clear();
    int r = sceImeDialogInit(&param);
    if (r < 0) {
        // A keyboard left behind (not terminated) keeps any new one from opening: end it and try again.
        sceImeDialogTerm();
        r = sceImeDialogInit(&param);
    }
    if (r < 0) {
        char code[16];
        std::snprintf(code, sizeof(code), "0x%08X", static_cast<unsigned>(r));
        lastError() = code;
        return std::nullopt;
    }

    std::optional<std::string> result;
    for (int guard = 0; guard < 60 * 60 * 10; ++guard) {  // at most ten minutes
        const SceCommonDialogStatus status = sceImeDialogGetStatus();
        if (status == SCE_COMMON_DIALOG_STATUS_FINISHED) {
            SceImeDialogResult r;
            std::memset(&r, 0, sizeof(r));
            sceImeDialogGetResult(&r);
            if (r.button == SCE_IME_DIALOG_BUTTON_ENTER) result = toUtf8(buffer.data());
            break;
        }
        if (status != SCE_COMMON_DIALOG_STATUS_RUNNING) break;
        drawFrame();
    }
    sceImeDialogTerm();
    return result;
}

} // namespace odv
