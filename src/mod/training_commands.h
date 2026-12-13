#pragma once
// The training menu's Command List (docs/training-menu.md): each fighter's
// moves from the game's command lists, drawn with the game's own icons.
// Render thread.

#include "mod/hub_screen.h"

#include <array>
#include <string>

struct ImDrawList;

namespace sfv::mod {

// Asks the game thread for both fighters' lists (codes and balance
// versions, -1 the newest) unless it holds them already.
void TrainingCommandsOpen(const std::array<std::string, 2>& codes, const std::array<int, 2>& versions);
// Draws it in the menu's pane and reads the pads; true when B leaves it.
bool TrainingCommandsDraw(const HubFonts& f, ImDrawList* d, float x0, float y0, float x1, float y1);

} // namespace sfv::mod
