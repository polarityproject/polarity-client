#pragma once

// Online Training's HUD: the fighters' names as offline Versus shows them, in
// place of P1's Fighter Profile (name, title and rank icon).

namespace sfv::mod {

// Whether the netplay session's battles are online Training: set at each of
// its jumps, cleared when the session ends. The battle setup then clears the
// profile fields from both players' records (battle_setup.cpp).
void TrainingHudSetOnline(bool online);
bool TrainingHudOnline();

} // namespace sfv::mod
