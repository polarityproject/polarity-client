#pragma once
// The Polarity training menu (docs/training-menu.md): Start in Training opens
// it in place of the game's pause menu. Basic, Dummy and Gauges pages over the
// game's training options; the game's own screens (Command List, Controller
// Setting, Version Select, the recordings) open through the game's menu.

#include "mod/hub_screen.h"

namespace sfv::mod {

void TrainingMenuInstall();
// The saved choice (polarity.ini [training] menu, on by default).
bool TrainingMenuEnabled();
void TrainingMenuSetEnabled(bool on);
bool TrainingMenuOpen();
// Open, asked for, or waiting for the pads to come up after it closed.
bool TrainingMenuBusy();
// Online Training (training_net.h): the owner's Start opens it; closing sends
// the changes as netplay actions instead of writing them here.
void TrainingMenuAskOnline();
// Render thread, every frame: opens on a pause press, draws while open.
void TrainingMenuFrame(const HubFonts& fonts);
// Tests (`training menu`, `training page <n>`): opens it, or turns its page.
void TrainingMenuAsk();
void TrainingMenuPage(int page);
// Tests (`training screen <item>`): chooses a row that opens the game's item.
void TrainingMenuScreenForTest(int item);

} // namespace sfv::mod
