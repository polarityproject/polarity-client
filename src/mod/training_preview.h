#pragma once
// The Controller Setting's Button Preview (docs/training-menu.md): the
// stick and the six attacks light up as the pad presses them, through the
// Button Settings being edited. Render thread.

#include "mod/hub_screen.h"
#include "mod/training_extras.h"

struct ImDrawList;

namespace sfv::mod {

// Starts it over: B has to be held anew to close it.
void TrainingPreviewOpen();
// Draws it in the menu's pane and reads the pads; true when it closes.
bool TrainingPreviewDraw(const HubFonts& f, ImDrawList* d, const KeyConfig& keys, float x0, float y0, float x1, float y1);

} // namespace sfv::mod
