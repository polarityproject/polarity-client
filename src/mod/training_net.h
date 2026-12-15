#pragma once
// Online Training (docs/online-training.md): the training menu's owner sends
// its menu's actions in the top byte of its netplay input, so both games apply
// them on the same tick and a rollback replays them. The shared state (who
// owns the menu, the hold, the live options) is part of the rollback state.

#include "core/game.h"
#include "mod/training_game.h"
#include "mod/training_records.h"

#include <array>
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
// player (0 the host). `records`: each player's recordings for the dummy's
// character; the menu owner's play (nullptr: each game keeps its own).
// `localPlayer` -1: a spectator, which never holds the menu or keeps the
// players' recordings as its own.
void TrainingNetBegin(int localPlayer, const TrainingOptions& start, const std::array<TrainingRecordSet, kNumPlayers>* records);
void TrainingNetEnd();
bool TrainingNetActive();
// A recording runs (from Start Recording to its end). Replayed ticks then run
// in full: its countdown and end run in a phase lean replays leave out.
bool TrainingNetRecording();
// The battle pad's directions and buttons this tick (pressed: only those new
// since the tick before), from the tick's inputs: the same on both games.
uint32_t TrainingNetPadKeys(int pad, bool pressed);
// What the rollback state adds while the session is in Training.
std::vector<TrainingNetRegion> TrainingNetRegions();
// The local input netplay sends this tick: the owner's Start opens the menu,
// the menu's queued actions ride along, and nothing else goes while it is open.
PackedInput TrainingNetLocalInput(PackedInput raw);
// Before every tick, replayed ones too: applies the owner's action, clears the
// byte from both inputs and gives each fighter its player's input.
void TrainingNetTick(FrameInputs* inputs);
// Whether the last tick run has something that runs on confirmed ticks only
// (the dummy as Dummy, CPU or Playback Recording, the held menu, a restart,
// recording or recordings load waiting). False with the dummy Player
// Controlled and the menu closed: those ticks run as in versus.
bool TrainingNetNeedsConfirmed();
// Whether any tick run since the last call needed confirmed ticks; clears it.
bool TrainingNetTakeNeedSeen();
// This game holds the menu: P1's player, or P2's after a swap.
bool TrainingNetOwnsMenu();
// The battle is held by the other player's menu (any player's, watching).
bool TrainingNetHeldByOther();
// The player who holds the menu (0 P1, 1 P2).
int TrainingNetMenuOwner();
// This game watches the session: it holds no seat.
bool TrainingNetWatching();
// Once, after a confirmed tick applied Characters: the session goes to the
// character select over the held battle, then into Training again.
bool TrainingNetTakeCharacterSelect();

// What else the menu's sub-menus send when it closes.
struct TrainingNetEdits {
    const int32_t* recordBefore = nullptr; // the record options (24 each); nullptr: none edited
    const int32_t* recordAfter = nullptr;
    int recordKind = 0, recordSlot = -1; // a recording that starts instead of the action
};

// The menu closed: sends the options that changed, the sub-menus' edits,
// then the action (or the recording's start).
void TrainingNetMenuClosed(const TrainingOptions& before, const TrainingOptions& after, TrainingNetAction action,
                           const TrainingNetEdits& edits = {});
// Game thread: the game's Training asked for its pause menu (a recording
// ended). Online it never opens: the recording joins the owner's set, and the
// owner's Polarity menu opens instead. Returns false when no session is on.
bool TrainingNetGamePause();
// Tests (`nettraining hold|resume|restart|swap|characters|set <slot> <value>|record <index> <value>|recordstart <slot> <kind>`).
void TrainingNetSendForTest(const char* what, int slot, int value);

} // namespace sfv::mod
