#pragma once
// The game's Training as the Polarity training menu drives it
// (docs/training-menu.md): the live options, the pause menu Start opens and
// the training state's events.

#include "mod/image.h"
#include "mod/sfv_game.h"

#include <array>

namespace sfv::mod {

enum class TrainingOption {
    KeyDisplay,
    AttackData,
    Side,
    StartPosition,
    Status,
    State,
    Guard,
    Recovery,
    Counter,
    Stun,
    CpuLevel,
    Health1P,
    Critical1P,
    VGauge1P,
    VTimer1P,
    Health2P,
    Critical2P,
    VGauge2P,
    VTimer2P,
    PlaybackInfo,
    FrameColor,
    GuardSwitch,
    Count
};

constexpr int kTrainingOptionCount = static_cast<int>(TrainingOption::Count);
using TrainingOptions = std::array<int, kTrainingOptionCount>;
// The record options (TrainingMenuSettingsSave.RecordOptions): the Recording,
// Playback, Set Wake-Up and Set Guard Recovery settings. The last two are the
// dummy character's wake-up and guard recovery intervals, which the game keeps
// per character with its recordings.
constexpr int kTrainingRecordOptionCount = 24;

enum class TrainingStatus { Dummy,
                            Cpu,
                            Player,
                            Playback };

enum class TrainingEvent { CharacterSelect,
                           Exit };

bool TrainingGameInstall(const GameImage& image, const SfvGame* game);
// Called on the game thread when Training would open the game's pause menu
// (the battle is paused by then); true takes the press (the game's menu stays
// closed, the battle stays paused).
void TrainingSetPauseHandler(bool (*handler)());
// The live options; false outside Training.
bool TrainingReadOptions(TrainingOptions* out);
// Game thread: sets the options that differ, keeps them in the save and
// applies them as the game's menu does when it closes.
void TrainingWriteOptions(const TrainingOptions& options);
TrainingOptions TrainingDefaults();
// Game thread: asks the battle to pause (which opens the pause menu) or to run
// again, as a Start press does.
bool TrainingRequestPause(bool on);
// Game thread: restarts the battle as the game's Restart Battle does.
bool TrainingRestart();

// The game's pause menu items the Polarity menu opens straight away (the
// menu's own item numbers).
namespace game_menu_item {
constexpr int kCommandList = 11, kKeyConfig = 12, kShortcuts = 14, kRecordWakeup = 24, kRecordGuard = 25, kSetWakeup = 26,
              kSetGuard = 27, kRecordSettings = 32, kPlaySettings = 33, kSaveState = 48, kReplayState = 49, kVersionSelect = 51;
} // namespace game_menu_item

// Game thread: opens the game's own pause menu over the paused battle and,
// with `item`, that item's screen as if the player had chosen it. `player`
// drives it (-1: the one who last paused).
void TrainingOpenGameMenu(int item = -1, int player = -1);
// Whether the game's own pause menu (or one of its screens) is up over Training.
bool TrainingGameMenuUp();
// Game thread: the training state's handling of a menu choice.
bool TrainingSendEvent(TrainingEvent event);

// Online Training (training_net.h): the live options without the save, and
// the battle's hold, both inside the rollback state.
// The live options' 22 values, or nullptr outside Training.
int32_t* TrainingLiveOptions();
// The live record options' 24 values, or nullptr outside Training.
int32_t* TrainingLiveRecordOptions();
// Game thread: the game's own sets of the record options (its screens set
// them step by step) go to `to` instead of the live ones (24 values;
// nullptr: to the live ones again).
void TrainingRedirectRecordWrites(int32_t* to);
// The game's start of a recording (Start Recording on its screens): the
// handler gets the kind and slot and returns true to leave the start out.
void TrainingSetRecordStartHandler(bool (*handler)(int kind, int slot));
// Called when one of the game's screens closed the game's menu itself.
void TrainingSetScreenGoneHandler(void (*handler)());
// Game thread: starts the recording of that kind (1 Playback Recording, 2
// wake-up, 3 guard recovery) and slot, as the game's screens do.
bool TrainingStartRecording(int kind, int slot);
// Applies the live options to the battle, as the game's menu does on close.
void TrainingApplyLive();
// Sets the live options that differ, without the save; false outside Training.
bool TrainingSetLive(const TrainingOptions& options);
// Holds the battle (its update stops) or lets it run, by the battle's own flags.
bool TrainingHoldBattle(bool on);
// While on, the game's own pause requests are left out: online the hold
// pauses both games on one tick (the game's pause menu sends them on one).
void TrainingIgnoreGamePauses(bool on);
// Called on the game thread with each pause request left out (a recording's
// end sends one from the battle's tick).
void TrainingSetPauseLeftOutHandler(void (*handler)(bool on));
bool TrainingBattleHeld();
// Restarts the battle without the training state's pause menu (Restart Battle's command).
bool TrainingRestartBattle();

} // namespace sfv::mod
