#pragma once
// Training's dummy controller: the object that runs the dummy's wake-up and
// guard recovery actions. While one of them plays, it switches the player's
// control type; online Training adds the control words and the battle's copy
// of them to the rollback state (docs/online-training.md).

#include "mod/image.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace sfv::mod {

bool TrainingDummyInstall(const GameImage& image);

struct TrainingDummyRegion {
    const char* name;
    uint8_t* ptr;
    size_t size;
};

// Each player's control type and pad (while the controller lives), the
// control check's copy of them and the playback components' play fields, for
// the rollback state.
std::vector<TrainingDummyRegion> TrainingDummyRegions();

// Game thread: gives the controller the game's pause event, as a pause does
// offline: that ends a Playback recording. False without a controller.
bool TrainingDummyPause();
// The controller is in one of a recording's stages.
bool TrainingDummyRecording();
// A recording runs from the player's press: offline the dummy takes its input
// from the player's pad.
bool TrainingDummyHasPad();
// The controller's state (+0x11C), or -1 without a controller.
int32_t TrainingDummyState();
// A player's control type and pad in the battle data (each 0 without a
// controller).
std::pair<int32_t, int32_t> TrainingDummyControl(int player);

// Runs the control check's phase 8 task, for a replayed tick that leaves
// phase 8 out, when the tick's first run ran it. Game thread.
void TrainingDummyRunCheck();

} // namespace sfv::mod
