#pragma once
// Online Training's recordings (docs/online-training.md): the dummy's recorded
// slots (Playback Recording, wake-up and guard recovery actions) and the record
// options come from the save of the player who holds the menu, so both games
// play the same ones. Each player's save stays as it was.

#include "mod/image.h"
#include "mod/training_game.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sfv::mod {

struct TrainingRecordSet {
    int32_t charaId = -1; // the game's unique id of the dummy's character
    std::array<int32_t, kTrainingRecordOptionCount> options{};
    std::vector<uint8_t> blob; // the save's recordings for the character (`#BTR`)
    // The player's saved Training options: the host's are the session's start.
    bool haveTraining = false;
    TrainingOptions training{};
    bool operator==(const TrainingRecordSet&) const = default;
};

bool TrainingRecordsInstall(const GameImage& image);
// Game thread: this game's saved set for the character (by its code). A
// character without recordings gets the game's empty set.
bool TrainingRecordsReadOwn(const std::string& code, TrainingRecordSet* out);
// The wire form (lobby Records messages).
std::vector<uint8_t> TrainingRecordsEncode(const TrainingRecordSet& set);
std::optional<TrainingRecordSet> TrainingRecordsDecode(const std::vector<uint8_t>& bytes);
// Game thread: the recorder's slots hold this set from now on. While a session
// is on (TrainingRecordsBegin), the game's own loads (a restart) read the set
// in force too, and the game stores none of it in the save. The slots' buffers
// are outside any snapshot: load only on a tick no rollback goes back past.
bool TrainingRecordsLoad(const TrainingRecordSet& set);
// Game thread: the live record options (a rollback region) take the set's.
bool TrainingRecordsSetOptions(const TrainingRecordSet& set);
// The recorder's slots' sizes and play states (16 blocks; the pointers left
// out): rollback regions while a session's set plays.
std::vector<std::pair<uint8_t*, size_t>> TrainingRecordsStateRegions();
// Game thread: an online session starts (`charaId`: the dummy's).
void TrainingRecordsBegin(int32_t charaId);
// Game thread: the recorder's slots as a `#BTR` blob, through the game's own
// writer.
bool TrainingRecordsReadRecorder(std::vector<uint8_t>* blob);
// Game thread: a recording made online. The set in force takes the blob (a
// restart loads it), and when `own`, this player's save takes it at the end.
void TrainingRecordsRecorded(const std::vector<uint8_t>& blob, bool own);
// Game thread: this player changed one of its own record options online; it
// stays when the session ends.
void TrainingRecordsKeepOwnOption(int index, int32_t value);
// Any thread: the session ends. At the game thread's next frame this player's
// own recordings, record options and intervals come back, whatever the battle
// wrote.
void TrainingRecordsEnd();
// Research and tests (`training records [load <chara id> | option <i> <v>]`):
// the recorder's slots and the live record options; `load` plays that
// character's saved recordings, `option` sets a saved record option.
// The frames recorded in the recorder's slot (0 to 14: Playback Recording,
// guard recovery, wake-up, five each); 0 when it is empty. Any thread.
int TrainingRecordsSlotFrames(int slot);
void TrainingRecordsLog();
bool TrainingRecordsLoadSaved(int charaId);
bool TrainingRecordsSetSavedOption(int index, int value);
void TrainingRecordsLogEntry(int charaId);

} // namespace sfv::mod
