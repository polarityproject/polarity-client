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
// The battle is held by the other player's menu.
bool TrainingNetHeldByOther();
// Once, after a confirmed tick applied Characters: the session goes to the
// character select over the held battle, then into Training again.
bool TrainingNetTakeCharacterSelect();
// The menu closed: sends the options that changed, then the action.
void TrainingNetMenuClosed(const TrainingOptions& before, const TrainingOptions& after, TrainingNetAction action);
// Game thread, the menu owner: one of the game's record screens opens over
// the held battle. Its writes of the record options (when it closes) land in
// a copy: the live ones are rollback state.
void TrainingNetScreenOpened();
// Game thread: the screen closed. Each change in the copy goes to both games
// as an action.
void TrainingNetScreenClosed();
// Game thread: the game's screen closed the game's menu itself. Without a
// recording asked, the battle resumes.
void TrainingNetScreenGone();
// Game thread: the game's Training asked for its pause menu (a recording
// ended). Online it never opens: the recording joins the owner's set, and the
// owner's Polarity menu opens instead. Returns false when no session is on.
bool TrainingNetGamePause();
// No action waits to be sent.
bool TrainingNetSent();
// Tests (`nettraining hold|resume|restart|swap|characters|set <slot> <value>|record <index> <value>|recordstart <slot> <kind>`).
void TrainingNetSendForTest(const char* what, int slot, int value);

} // namespace sfv::mod
