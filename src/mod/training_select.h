#pragma once
// Training's character select, offline: the overlay's select screen in place
// of the game's slower one. The player picks the stage, their own character
// and loadout, then the dummy's; Training then starts again with them.
// Online sessions keep the lobby's select (each player picks their own).

#include "core/game.h"
#include "mod/hub_screen.h"

namespace sfv::mod {

enum class TrainingSelectState { Open,
                                 Cancelled,
                                 Started };

// Render thread: opens it on Training's setup (the picks it starts from).
void TrainingSelectOpen(const MatchSetup& current);
// Render thread, each frame while open: draws it and reads the pads.
// Started once Training is on its way with the picks (the screen stays up,
// loading, until the new battle is made: TrainingSelectLoaded).
TrainingSelectState TrainingSelectDraw(const HubFonts& f, bool takeInput);
// The new battle was made, or the launch gave up.
bool TrainingSelectLoaded();

} // namespace sfv::mod
