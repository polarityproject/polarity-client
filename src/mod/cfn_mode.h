#pragma once
// Connect to CFN: the game again without Polarity, to play on Capcom's
// servers (docs/overlay.md "Connect to CFN").

#include <string>

namespace sfv::mod {

// The loader can start the game without Polarity for one run.
bool CfnModeOffered();
// The mod paks that change battle data ("x.pak, y.pak"; "" when none). The
// game loads them on Capcom's servers too.
std::string CfnModeBattleMods();
// Backs up the profile saves, then starts the game again without Polarity.
// False (and why) when either fails; this game then keeps running.
bool CfnModeStart(void* window, std::string* error);

// [loader] load in polarity.ini: whether the game starts with Polarity.
bool CfnModeStartsWithPolarity();
void CfnModeSetStartsWithPolarity(bool with);

} // namespace sfv::mod
