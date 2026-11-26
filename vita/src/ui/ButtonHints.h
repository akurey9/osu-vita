#pragma once
// Text with the Vita's button images in it: "{cross} Download  {l}+{r} Scan". Tokens: {cross} {circle}
// {square} {triangle} {l} {r} {start} {select} {up} {down} {left} {right}. Each image is drawn at the
// font's line height (START/SELECT keep their wider shape); {l} and {r} stay text ("L1", "R1"); unknown
// tokens are drawn as text. Without the images (host tests), the button names are written out instead.

#include <string>

#include "gfx/DrawList.h"
#include "ui/UiResources.h"

namespace odv::ui {

float measureHint(const UiResources& ui, const gfx::BitmapFont& font, const std::string& text);
// Returns the width drawn.
float drawHint(gfx::SpriteBatch& b, const UiResources& ui, const gfx::BitmapFont& font, const std::string& text, float x, float y,
               gfx::Rgba8 color = {});

// The images UiResources loads for the tokens ("buttons/cross", ...).
extern const char* const kButtonImageNames[12];

} // namespace odv::ui
