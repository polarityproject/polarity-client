#pragma once
// Starting the game again, with or without Polarity (docs/startup.md
// "Starting the game again").

#include <string>

namespace sfv::mod {

enum class RestartWith { Polarity,
                         NoPolarity };

// Starts a new game process that waits for this one to end, then asks
// `window` to close. False (and why) if the new process could not start;
// this game then keeps running.
bool GameRestart(void* window, RestartWith with, std::string* error);

} // namespace sfv::mod
