#pragma once
// The training menu's sub-menus as rows (docs/training-menu.md): the
// recording and playback settings, the shortcuts, Version Select and the
// Button Settings. Their edits wait in TrainingEdits until the menu closes.
// Render thread unless said otherwise.

#include "core/game.h"
#include "mod/training_extras.h"
#include "mod/training_game.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sfv::mod {

enum class TrainingSub { None,
                         Recording,
                         Playback,
                         RecordGuard,
                         RecordWakeup,
                         SetGuard,
                         SetWakeup,
                         Shortcuts,
                         Versions,
                         Controller,
                         CommandList,
                         Characters, // the select screen (training_select.h)
                         Count };

constexpr int kTrainingRecorderSlots = 15;
using TrainingRecordOptions = std::array<int32_t, kTrainingRecordOptionCount>;

// What the sub-menus show and change, read when the menu opens.
struct TrainingEdits {
    bool ready = false;
    TrainingRecordOptions record{}, recordBefore{};
    std::array<int, kTrainingRecorderSlots> frames{}; // each recorder slot's length (0 empty)
    bool haveShortcuts = false;
    TrainingShortcuts shortcuts{}, shortcutsBefore{};
    bool haveVersions = false;
    MatchSetup setup; // Training's, as it began
    TrainingVersions versions{}, versionsBefore{};
    std::array<std::string, 2> charas;        // the fighters' codes
    std::array<int, 2> charaVersions{-1, -1}; // and balance versions
    bool haveKeys = false;
    KeyConfig keys{}, keysBefore{};
    int recordKind = 0, recordSlot = -1; // Start Recording chosen (kind 1 to 3, slot 0 to 4)
    bool online = false;                 // online Training: Shortcut Settings has Restart Battle only
};

// Game thread: reads them (*e.ready says it worked).
void TrainingEditsRead(TrainingEdits* e);
// Game thread: stores the edits that changed. `online` keeps to this
// player's own: the Button Settings and the shortcuts.
void TrainingEditsApply(const TrainingEdits& e, bool online);
// The versions changed: Training starts again with them (the game's own
// change runs from a task the retail game never calls).
bool TrainingEditsNewVersions(const TrainingEdits& e);
// Training's setup with the new versions.
MatchSetup TrainingEditsSetup(const TrainingEdits& e);

struct TrainingSubRow {
    std::string label, value, hint;
    const char* glyph = nullptr; // a pad glyph shown as the value
    bool steps = false;          // left and right change it
    bool takesKey = false;       // a pad button pressed on it is set there
    bool dim = false;            // nothing to change (an empty slot)
    bool gapBefore = false;
    int id = 0;
};

std::string TrainingSubTitle(TrainingSub sub);
std::vector<TrainingSubRow> TrainingSubRows(TrainingSub sub, const TrainingEdits& e);
void TrainingSubStep(TrainingSub sub, TrainingEdits* e, int id, int delta);
// A pad button (4 X ... 11 RT) pressed on a row that takes one.
void TrainingSubKey(TrainingSub sub, TrainingEdits* e, int id, uint8_t key);
// What choosing a row leads to.
enum class TrainingChoice { Stay,
                            Close,     // the menu closes (Start Recording)
                            Preview }; // the Button Preview opens
TrainingChoice TrainingSubChoose(TrainingSub sub, TrainingEdits* e, int id);

} // namespace sfv::mod
