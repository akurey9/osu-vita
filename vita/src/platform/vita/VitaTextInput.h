#pragma once
// Text entry with the system on-screen keyboard (sceImeDialog), for the profile name.

#include <functional>
#include <optional>
#include <string>

namespace odv {

// Opens the keyboard with `title` and `initial` text (UTF-8) and calls `drawFrame` once per frame until
// the player confirms or cancels; the renderer must swap with the common-dialog flag meanwhile
// (VitaGLRenderer::setCommonDialogActive). Returns the text on confirm, nullopt on cancel or failure.
std::optional<std::string> vitaAskText(const std::string& title, const std::string& initial, int maxLength,
                                       const std::function<void()>& drawFrame);
// Why the keyboard did not open the last time (the system's error code, as hex), or "" when it did.
const std::string& vitaTextInputError();

} // namespace odv
