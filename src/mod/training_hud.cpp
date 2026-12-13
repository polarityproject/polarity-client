// Online Training's HUD (training_hud.h).

#include "mod/training_hud.h"

#include "mod/log.h"

#include <atomic>

namespace sfv::mod {

namespace {

std::atomic<bool> g_online{false};

} // namespace

void TrainingHudSetOnline(bool online) {
    if (g_online.exchange(online) != online) Log("training hud: %s", online ? "fighters' names for online Training" : "the game's own names");
}

bool TrainingHudOnline() { return g_online; }

} // namespace sfv::mod
