#pragma once
// The battle HUD's round-win marks across Battle Log loads (docs/replays.md).

#include "mod/image.h"

#include <array>
#include <cstdint>

namespace sfv::mod {

// Checks the cockpit code the marks rely on and hooks its frame update to
// note the cockpit; false: loads leave the marks as they are.
bool HudMarksInstall(const GameImage& image);
// A battle ended: its cockpit goes with it.
void HudMarksForget();

// The cockpit's mark state, +0x1E0 to +0x220.
struct HudMarks {
    bool valid = false;
    std::array<uint8_t, 0x40> raw{};
};

// The marks as the HUD has them now (game thread).
HudMarks HudMarksSave();
// Puts saved marks back: redraws each mark that differs, then writes the
// state (game thread). Logs what it redrew.
void HudMarksRestore(const HudMarks& saved);

} // namespace sfv::mod
