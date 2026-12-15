#pragma once
// Online Training (docs/online-training.md): the training menu's owner sends
// its menu's actions in the top byte of its netplay input, so both games apply
// them on the same tick and a rollback replays them. The shared state (who
// owns the menu, the hold, the live options) is part of the rollback state.

#include "core/game.h"
#include "mod/training_game.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sfv::mod {

enum class TrainingNetAction : uint8_t { Resume,
                                         Restart,
                                         Swap,
                                         Characters };

struct TrainingNetRegion {
    const char* name;
    uint8_t* ptr;
    size_t size;
};

// Game thread, at the session's frozen start: both games set the same live
// options and nobody holds the battle. `localPlayer` is this game's netplay
// player (0 the host), or -1 for a spectator, which never holds the menu.
void TrainingNetBegin(int localPlayer, const TrainingOptions& start);
void TrainingNetEnd();
bool TrainingNetActive();
// What the rollback state adds while the session is in Training.
std::vector<TrainingNetRegion> TrainingNetRegions();
// The local input netplay sends this tick: the owner's Start opens the menu,
// the menu's queued actions ride along, and nothing else goes while it is open.
PackedInput TrainingNetLocalInput(PackedInput raw);
// Before every tick, replayed ones too: applies the owner's action, clears the
// byte from both inputs and gives each fighter its player's input.
void TrainingNetTick(FrameInputs* inputs);
// Game thread: reads this player's Restart Battle shortcut. While it is on,
// the menu owner's LS restarts the battle on both games; the game's other
// shortcuts stay out of a session.
void TrainingNetReadShortcuts();
// Before each driven tick: whether every player's input for it is known.
// Options and restarts apply on confirmed ticks only.
void TrainingNetSetTickConfirmed(bool confirmed);
// Whether the last tick run has something that runs on confirmed ticks only
// (the held menu, options or a restart waiting). False with the menu closed:
// those ticks run as in versus.
bool TrainingNetNeedsConfirmed();
// Whether any tick run since the last call needed confirmed ticks; clears it.
bool TrainingNetTakeNeedSeen();
// This game holds the menu: P1's player, or P2's after a swap.
bool TrainingNetOwnsMenu();
// Any thread: the players are swapped (P2's player plays the left fighter
// and holds the menu), as of the last tick run.
bool TrainingNetSwapped();
// The battle is held by the other player's menu (any player's, watching).
bool TrainingNetHeldByOther();
// The player who holds the menu (0 P1, 1 P2).
int TrainingNetMenuOwner();
// This game watches the session: it holds no seat.
bool TrainingNetWatching();
// Once, after a confirmed tick applied Characters: the session goes to the
// character select over the held battle, then into Training again.
bool TrainingNetTakeCharacterSelect();

// The menu closed: sends the options that changed, then the action.
void TrainingNetMenuClosed(const TrainingOptions& before, const TrainingOptions& after, TrainingNetAction action);
// Tests (`nettraining hold|resume|restart|swap|characters|set <slot> <value>`).
void TrainingNetSendForTest(const char* what, int slot, int value);

} // namespace sfv::mod
