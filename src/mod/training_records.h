#pragma once
// Training's recordings: the slots the recorder holds and the save's
// recordings and record options, for the training menu and research.

#include <cstdint>

namespace sfv::mod {

// The frames recorded in the recorder's slot (0 to 14: Playback Recording,
// guard recovery, wake-up, five each); 0 when it is empty. Any thread.
int TrainingRecordsSlotFrames(int slot);
// Research and tests (`training records [load <chara id> | option <i> <v> |
// entry <chara id>]`): the recorder's slots and the live record options;
// `load` plays that character's saved recordings, `option` sets a saved
// record option, `entry` logs a character's save entry. Game thread.
void TrainingRecordsLog();
bool TrainingRecordsLoadSaved(int charaId);
bool TrainingRecordsSetSavedOption(int index, int value);
void TrainingRecordsLogEntry(int charaId);

} // namespace sfv::mod
