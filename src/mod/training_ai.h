#pragma once
// The fighters' CPU parts (CharaAIPart): the CPU's own state, which the game's
// rollback leaves out. Online Training keeps the CPU's thinking to ticks whose
// inputs are confirmed and adds its fields to the rollback state
// (docs/online-training.md).

#include "mod/image.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sfv::mod {

bool TrainingAiInstall(const GameImage& image);

struct TrainingAiRegion {
    uint8_t* ptr;
    size_t size;
    bool checked; // plain values, so part of the checksum
};

// The live parts, in the order the game made them.
std::vector<uint8_t*> TrainingAiParts();
// Each part's CPU state, for the rollback state: the part's own fields (they
// hold this process's addresses, so they stay out of the checksum) and its
// think timer.
std::vector<TrainingAiRegion> TrainingAiRegions();
// While on, the CPU parts think only on confirmed ticks (TrainingAiSetTickConfirmed):
// their behaviour objects live on the heap, out of any snapshot, so they must
// see each tick once and on its final inputs. The session simulates every
// predicted tick again once its inputs arrive.
void TrainingAiThinkConfirmedOnly(bool on);
// Before each driven tick: whether every player's input for it is known.
void TrainingAiSetTickConfirmed(bool confirmed);
bool TrainingAiTickConfirmed();
// Before each driven tick, from its state: whether something on it runs on
// confirmed ticks only (online Training's TrainingNetTick). Player Controlled
// with the menu closed needs none, and then every tick runs as in versus.
void TrainingAiSetTickNeedsConfirmed(bool needs);
// Whether the tick being driven is one the CPU parts skip (an unconfirmed tick
// that needs confirmed ticks, while TrainingAiThinkConfirmedOnly is on).
bool TrainingAiSkipsTick();
// Research (`training ai [qwords]`): logs each part's address and first words.
void TrainingAiLog(int qwords);

} // namespace sfv::mod
