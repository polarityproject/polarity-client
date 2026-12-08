// The game's Training as the Polarity training menu drives it (docs/training-menu.md).

#include "mod/training_game.h"

#include "mod/flow.h"
#include "mod/log.h"
#include "mod/sfv_offsets.h"
#include "mod/ue4.h"

#include <MinHook.h>

#include <atomic>
#include <cstring>

namespace sfv::mod {

namespace {

constexpr game::CodeSite kSettingsCtor{
    "training settings constructor", 0x4A3D60, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8, 0xC2, 0x82, 0xE4, 0xFF, 0x48, 0x8D}};
constexpr game::CodeSite kSettingsDtor{
    "training settings destructor", 0x4A4C60, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x05, 0x8B, 0xD5, 0x7C, 0x02, 0x48, 0x8B, 0xD9}};
constexpr game::CodeSite kSettingsApply{
    "training settings apply", 0x4A8B50, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8, 0xE2, 0xF4, 0xFF, 0xFF, 0x48, 0x8B}};
constexpr game::CodeSite kSetOption{
    "training option set", 0x4BCB20, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x0F, 0xB6, 0x02, 0x48, 0x8B, 0xD9, 0x85, 0xC0, 0x78, 0x66}};
// (settings + kOptionsOff, &index, value): the record options sit 0x10 after the options.
constexpr game::CodeSite kSetRecordOption{
    "training record option set", 0x4BCD60, {0x0F, 0xB6, 0x02, 0x85, 0xC0, 0x78, 0x0F, 0x3B, 0x41, 0x18, 0x7D, 0x0A, 0x8B, 0xD0, 0x48, 0x8B}};
// (settings): starts the recording the settings ask for; Apply runs it when the request flag is set.
constexpr game::CodeSite kRecordStart{
    "training record start", 0x4A8F40, {0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x48, 0x8D, 0x6C, 0x24, 0xB0, 0x48, 0x81, 0xEC}};
constexpr game::CodeSite kOpenPauseMenu{
    "battle state open pause menu", 0x66C400, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xFA, 0x48, 0x8B, 0xD9, 0xE8}};
constexpr game::CodeSite kBattleBroadcast{
    "battle event broadcast", 0x4C9840, {0x48, 0x8B, 0x49, 0x18, 0x48, 0x85, 0xC9, 0x0F, 0x85, 0x03, 0x00, 0x00, 0x00, 0xC3, 0xCC, 0xCC}};
constexpr game::CodeSite kTrainingMenuEvent{
    "training state menu event", 0x594B50, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x83}};

constexpr game::CodeSite kMenuDecide{
    "pause menu decide", 0xA105C0, {0x4C, 0x8B, 0xDC, 0x55, 0x53, 0x41, 0x57, 0x49, 0x8D, 0xAB, 0x28, 0xFF, 0xFF, 0xFF, 0x48, 0x81}};
constexpr game::CodeSite kMenuCursorItem{
    "pause menu cursor item", 0xA11AC0, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x8B, 0x81, 0x68, 0x04, 0x00, 0x00, 0x48, 0x8B, 0xD9, 0x85}};
constexpr game::CodeSite kMenuClose{
    "pause menu close", 0x9F5500, {0x48, 0x89, 0x5C, 0x24, 0x18, 0x56, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x8D, 0x54, 0x24, 0x30, 0x4C}};

// The game's pause menu (WSTrainingPauseMenuGFxPlayer): decide runs the item
// under the cursor; the item comes from the cursor item function, which the
// menu's own step at +0x4A0 follows (it changes once an item opens its screen).
constexpr char kGameMenuClass[] = "WSTrainingPauseMenuGFxPlayer";
constexpr size_t kGameMenuSize = 0x4C0, kGameMenuStepOff = 0x4A0, kStateScanEnd = 0x800, kManagerScanEnd = 0x400;
// The menu's step: 1 opening, 2 on its pages, higher while a screen of its own is up.
constexpr int32_t kGameMenuIdleStep = 2;
constexpr int kItemTries = 40, kItemEveryFrames = 3, kPauseAgainFrames = 60;

constexpr uint32_t kSettingsVtable = 0x2C721F8, kTrainingStateVtable = 0x2DA8B70;
constexpr size_t kOptionsOff = 0xF8, kRecordOptionsOff = 0x108, kSettingsSize = 0x178, kMenuEventSlotOff = 0x610;
// The settings' recording request: the flag, the kind (1 Playback Recording, 2 wake-up, 3 guard recovery) and the slot.
constexpr size_t kRecordRequestOff = 0x168, kRecordKindOff = 0x16C, kRecordSlotOff = 0x170;
constexpr uint32_t kCharaSelectEventName = 0x3968F30, kExitEventName = 0x3968F50;
constexpr size_t kEventNameOff = 0x28;
constexpr uint32_t kPauseRequestVtable = 0x2C6DF18;
constexpr size_t kPauseFlagsOff = 0x190;
// The bit online Training holds the battle with: the battle's update stops
// while +0x190 is set and +0x194 is clear.
constexpr uint32_t kHoldMask = 0x40000000;
constexpr int32_t kAllPlayers = -1;
constexpr uint32_t kBattleCommandVtable = 0x2C694B0;
constexpr int32_t kRestartCommand = 2, kRestartArg = 1;
constexpr uint64_t kInlineStringCapacity = 7; // an empty string in the event's own buffer

struct GameString {
    const wchar_t* data;
    int32_t count, capacity;
};

struct GameArray {
    int32_t* data;
    int32_t count, capacity;
};

struct MenuEvent {
    uint8_t head[kEventNameOff];
    GameString name;
};

// The battle's pause request: kind 0, on or off, the players it is for.
struct PauseRequest {
    uintptr_t vtable;
    int32_t kind, on, players, pad;
};

// A battle command (what the game's Restart Battle sends): an empty string, then
// the command, its argument and the players.
struct BattleCommand {
    uintptr_t vtable;
    wchar_t text[8];
    uint64_t size, capacity;
    int32_t command, arg, players, pad;
};

using CtorFn = void* (*)(uint8_t*);
using DtorFn = void (*)(uint8_t*);
using ApplyFn = void (*)(uint8_t*);
using SetOptionFn = void (*)(GameArray*, const uint8_t*, int);
using SetRecordOptionFn = void (*)(uint8_t*, const uint8_t*, int32_t);
using RecordStartFn = void (*)(uint8_t*);
using OpenPauseFn = void (*)(uint8_t*, int);
using MenuEventFn = void (*)(uint8_t*, void*, MenuEvent*);
using BroadcastFn = void (*)(uint8_t*, const void*);
using DecideFn = void (*)(uint8_t*);
using CursorItemFn = int (*)(uint8_t*);

uintptr_t g_base = 0;
const SfvGame* g_game = nullptr;
BroadcastFn g_broadcast = nullptr;
CtorFn g_origCtor = nullptr;
DtorFn g_origDtor = nullptr;
OpenPauseFn g_origOpenPause = nullptr;
ApplyFn g_apply = nullptr;
SetOptionFn g_setOption = nullptr;
SetRecordOptionFn g_origSetRecordOption = nullptr;
std::atomic<uint8_t*> g_settings{nullptr};
std::atomic<uint8_t*> g_state{nullptr};
std::atomic<int> g_player{0};
std::atomic<bool (*)()> g_pauseHandler{nullptr};
DecideFn g_decide = nullptr;
DecideFn g_closeMenu = nullptr;
CursorItemFn g_origCursorItem = nullptr;
std::atomic<int> g_forcedItem{-1};
std::atomic<int32_t*> g_recordWrites{nullptr};
std::atomic<bool> g_ignorePauses{false};
std::atomic<void (*)(bool)> g_pauseLeftOutHandler{nullptr};
RecordStartFn g_origRecordStart = nullptr;
std::atomic<bool (*)(int, int)> g_recordStartHandler{nullptr};
std::atomic<void (*)()> g_screenGoneHandler{nullptr};
std::atomic<bool> g_watchOver{false}; // the screen being watched handed its start over
// The players a Start press paused for (a bit each, P1's 2), as the battle
// keeps them; the game's menu clears only those as it closes.
std::atomic<uint32_t> g_startPausedFor{2};
// Whether the game's own pause menu is open over Training, and the latest
// follow of it (an older one stops).
std::atomic<bool> g_gameMenuUp{false};
std::atomic<int> g_menuFollow{0};

uint32_t PauseFlags();

// The game's pause menu queues pause requests (closing it sends one off), and
// the battle's scheduler delivers them in the next update: online, on one
// game only. The mod's own calls go to the original.
void BroadcastDetour(uint8_t* battle, const void* event) {
    if (g_ignorePauses && event && *static_cast<const uintptr_t*>(event) == g_base + kPauseRequestVtable) {
        const auto on = static_cast<const PauseRequest*>(event)->on;
        Log("training: the game's pause request (on %d) left out", on);
        if (auto* handler = g_pauseLeftOutHandler.load()) handler(on != 0);
        return;
    }
    g_broadcast(battle, event);
}

// The game's record screens set the record options through this, step by step.
void SetRecordOptionDetour(uint8_t* options, const uint8_t* index, int32_t value) {
    int32_t* to = g_recordWrites;
    uint8_t* s = g_settings;
    if (to && s && options == s + kOptionsOff && *index < kTrainingRecordOptionCount) {
        to[*index] = value;
        return;
    }
    g_origSetRecordOption(options, index, value);
}

void FinishRecordScreen();

void RecordStartDetour(uint8_t* settings) {
    auto* handler = g_recordStartHandler.load();
    if (handler && settings == g_settings &&
        handler(*reinterpret_cast<int32_t*>(settings + kRecordKindOff), *reinterpret_cast<int32_t*>(settings + kRecordSlotOff))) {
        settings[kRecordRequestOff] = 0;
        g_watchOver = true;
        FlowRunOnGameThread([] { FinishRecordScreen(); });
        return;
    }
    g_origRecordStart(settings);
}

int CursorItemDetour(uint8_t* menu) {
    const int forced = g_forcedItem;
    return forced >= 0 ? forced : g_origCursorItem(menu);
}

void* CtorDetour(uint8_t* self) {
    void* r = g_origCtor(self);
    g_settings = self;
    Log("training: settings component made");
    return r;
}

void DtorDetour(uint8_t* self) {
    uint8_t* expected = self;
    if (g_settings.compare_exchange_strong(expected, nullptr)) Log("training: settings component gone");
    g_origDtor(self);
}

bool IsTrainingState(const uint8_t* state) {
    return IsReadable(state, sizeof(uintptr_t)) && *reinterpret_cast<const uintptr_t*>(state) == g_base + kTrainingStateVtable;
}

uint8_t* FindGameMenu(uint8_t* state);
void FollowNewGameMenu();

void OpenPauseDetour(uint8_t* state, int player) {
    if (IsTrainingState(state)) {
        g_state = state;
        g_player = player;
        if (const uint32_t paused = PauseFlags() & ~kHoldMask; paused && paused != ~kHoldMask) g_startPausedFor = paused;
        auto* handler = g_pauseHandler.load();
        if (handler && handler()) return;
        g_origOpenPause(state, player);
        FollowNewGameMenu();
        return;
    }
    g_origOpenPause(state, player);
}

GameArray* LiveOptions() {
    uint8_t* s = g_settings;
    if (!s || !IsReadable(s, kSettingsSize) || *reinterpret_cast<const uintptr_t*>(s) != g_base + kSettingsVtable) return nullptr;
    auto* a = reinterpret_cast<GameArray*>(s + kOptionsOff);
    if (a->count != kTrainingOptionCount || !IsReadable(a->data, sizeof(int32_t) * kTrainingOptionCount)) return nullptr;
    return a;
}

uint8_t* LiveState() {
    uint8_t* s = g_state;
    return IsTrainingState(s) ? s : nullptr;
}

// The battle object, which takes the pause requests and battle commands.
uint8_t* AnyBattle() {
    uint8_t* battle = g_game ? g_game->BattleFrameObject() : nullptr;
    return battle && IsReadable(battle, kPauseFlagsOff + sizeof(uint64_t)) ? battle : nullptr;
}

uint8_t* LiveBattle() { return LiveState() ? AnyBattle() : nullptr; }

uint32_t PauseFlags() {
    const uint8_t* battle = AnyBattle();
    return battle ? *reinterpret_cast<const uint32_t*>(battle + kPauseFlagsOff) : 0;
}

// Online the game's pause never opens, so the state comes from the scene manager.
uint8_t* FindState() {
    if (uint8_t* s = LiveState()) return s;
    auto* manager = static_cast<uint8_t*>(FlowSceneManager());
    for (size_t at = 0; manager && at + sizeof(uintptr_t) <= kManagerScanEnd; at += sizeof(uintptr_t)) {
        if (!IsReadable(manager + at, sizeof(uintptr_t))) return nullptr;
        auto* candidate = *reinterpret_cast<uint8_t**>(manager + at);
        if (!IsTrainingState(candidate)) continue;
        g_state = candidate;
        Log("training: the Training state at scene manager +0x%zX", at);
        return candidate;
    }
    return nullptr;
}

void BroadcastRestart(uint8_t* battle) {
    const BattleCommand restart{g_base + kBattleCommandVtable, {}, 0, kInlineStringCapacity, kRestartCommand, kRestartArg, kAllPlayers, 0};
    g_broadcast(battle, &restart);
}

// The training state's open pause menu: a pointer in the state to an object of the menu's class.
uint8_t* FindGameMenu(uint8_t* state) {
    for (size_t at = 0; at + sizeof(uintptr_t) <= kStateScanEnd; at += sizeof(uintptr_t)) {
        if (!IsReadable(state + at, sizeof(uintptr_t))) return nullptr;
        auto* candidate = *reinterpret_cast<uint8_t**>(state + at);
        if (!IsReadable(candidate, kGameMenuSize)) continue;
        if (ue4::ObjectName(ue4::ClassOf(candidate)) == kGameMenuClass) return candidate;
    }
    return nullptr;
}

// Checks every few frames until the menu is gone (it may take a few frames to
// come up).
void FollowGameMenu(int follow, bool seen, int triesLeft) {
    if (follow != g_menuFollow) return;
    uint8_t* state = LiveState();
    const bool found = state && FindGameMenu(state);
    if (found || (!seen && triesLeft > 0)) {
        FlowRunOnGameThreadAfter(kItemEveryFrames, [follow, seen, found, triesLeft] { FollowGameMenu(follow, seen || found, triesLeft - 1); });
        return;
    }
    g_gameMenuUp = false;
}

void FollowNewGameMenu() {
    g_gameMenuUp = true;
    FollowGameMenu(++g_menuFollow, false, kItemTries);
}

int32_t MenuStep(const uint8_t* menu) { return *reinterpret_cast<const int32_t*>(menu + kGameMenuStepOff); }

bool BattlePaused() { return (PauseFlags() & ~kHoldMask) != 0; }

// Offline, the game's menu asks the battle to run again as it closes, a few
// frames later. Once it runs, the battle pauses as a Start press pauses it,
// and that opens the Polarity menu: the game's menu runs an item only over a
// paused battle.
void PauseAgain(int framesLeft) {
    if (!LiveBattle()) return;
    if (BattlePaused() && framesLeft > 0) {
        FlowRunOnGameThreadAfter(1, [framesLeft] { PauseAgain(framesLeft - 1); });
        return;
    }
    if (BattlePaused()) Log("training: the battle did not run again after the game's menu closed");
    TrainingRequestPause(true);
}

// While one of the game's screens is up: once the player backs out to the
// game's menu, it closes and the Polarity menu opens in its place. A screen
// that closes the menu itself (Start Recording) ends the watch.
void WatchGameMenu() {
    if (g_watchOver) return;
    uint8_t* state = LiveState();
    uint8_t* menu = state ? FindGameMenu(state) : nullptr;
    if (!menu) {
        Log("training: the game's menu closed itself (battle flags %x)", PauseFlags());
        if (auto* handler = g_screenGoneHandler.load()) handler();
        return;
    }
    if (MenuStep(menu) > kGameMenuIdleStep) {
        FlowRunOnGameThreadAfter(kItemEveryFrames, [] { WatchGameMenu(); });
        return;
    }
    g_closeMenu(menu);
    Log("training: back from the game's screen (battle flags %x)", PauseFlags());
    // Online the battle stays held and the menu's pause requests are left out.
    if (g_ignorePauses) OpenPauseDetour(state, g_player);
    else PauseAgain(kPauseAgainFrames);
}

// A recording's start went to the session instead: the game's menu, which
// waits for its own unpause (left out online), closes now.
void FinishRecordScreen() {
    uint8_t* state = LiveState();
    uint8_t* menu = state ? FindGameMenu(state) : nullptr;
    if (menu) g_closeMenu(menu);
    Log("training: the game's menu %s after Start Recording (battle flags %x)", menu ? "closed" : "already gone", PauseFlags());
    if (auto* handler = g_screenGoneHandler.load()) handler();
}

// After an item ran: a screen of the game's own is up, or the item acted and
// the menu closed (Save Status).
void AfterGameMenuItem(int item) {
    uint8_t* state = LiveState();
    uint8_t* menu = state ? FindGameMenu(state) : nullptr;
    const int32_t step = menu ? MenuStep(menu) : 0;
    Log("training: the game's menu ran item %d (%s %d)", item, menu ? "step" : "closed, step", step);
    if (step > kGameMenuIdleStep) WatchGameMenu();
}

// Once the game's menu is on its pages, runs `item` once, as if the player had
// chosen it.
void RunGameMenuItem(int item, int triesLeft) {
    uint8_t* state = LiveState();
    uint8_t* menu = state ? FindGameMenu(state) : nullptr;
    if (menu && MenuStep(menu) == kGameMenuIdleStep) {
        g_forcedItem = item;
        g_decide(menu);
        g_forcedItem = -1;
        FlowRunOnGameThreadAfter(kItemEveryFrames, [item] { AfterGameMenuItem(item); });
        return;
    }
    if (triesLeft <= 0) {
        Log("training: the game's menu did not come up for item %d", item);
        return;
    }
    FlowRunOnGameThreadAfter(kItemEveryFrames, [item, triesLeft] { RunGameMenuItem(item, triesLeft - 1); });
}

bool Hook(const GameImage& image, const game::CodeSite& site, void* detour, void** original) {
    void* target = image.At<void*>(site.rva);
    return MH_CreateHook(target, detour, original) == MH_OK && MH_EnableHook(target) == MH_OK;
}

bool Matches(const GameImage& image, const game::CodeSite& site) {
    return std::memcmp(image.At<const void*>(site.rva), site.bytes, sizeof(site.bytes)) == 0;
}

} // namespace

bool TrainingGameInstall(const GameImage& image, const SfvGame* game) {
    g_base = image.base;
    g_game = game;
    for (const game::CodeSite* site : {&kSettingsCtor, &kSettingsDtor, &kSettingsApply, &kSetOption, &kSetRecordOption, &kRecordStart, &kOpenPauseMenu, &kBattleBroadcast, &kTrainingMenuEvent, &kMenuDecide, &kMenuCursorItem, &kMenuClose}) {
        if (!Matches(image, *site)) {
            Log("training: signature mismatch at %s: the game's own training menu stays", site->name);
            return false;
        }
    }
    const auto* handlerSlot = image.At<const uintptr_t*>(kTrainingStateVtable + kMenuEventSlotOff);
    if (*handlerSlot != image.base + kTrainingMenuEvent.rva) {
        Log("training: the training state's menu event is not where it was: the game's own training menu stays");
        return false;
    }
    g_apply = image.At<ApplyFn>(kSettingsApply.rva);
    g_setOption = image.At<SetOptionFn>(kSetOption.rva);
    g_decide = image.At<DecideFn>(kMenuDecide.rva);
    g_closeMenu = image.At<DecideFn>(kMenuClose.rva);
    if (!Hook(image, kSettingsCtor, reinterpret_cast<void*>(&CtorDetour), reinterpret_cast<void**>(&g_origCtor)) ||
        !Hook(image, kSettingsDtor, reinterpret_cast<void*>(&DtorDetour), reinterpret_cast<void**>(&g_origDtor)) ||
        !Hook(image, kOpenPauseMenu, reinterpret_cast<void*>(&OpenPauseDetour), reinterpret_cast<void**>(&g_origOpenPause)) ||
        !Hook(image, kMenuCursorItem, reinterpret_cast<void*>(&CursorItemDetour), reinterpret_cast<void**>(&g_origCursorItem)) ||
        !Hook(image, kSetRecordOption, reinterpret_cast<void*>(&SetRecordOptionDetour), reinterpret_cast<void**>(&g_origSetRecordOption)) ||
        !Hook(image, kRecordStart, reinterpret_cast<void*>(&RecordStartDetour), reinterpret_cast<void**>(&g_origRecordStart)) ||
        !Hook(image, kBattleBroadcast, reinterpret_cast<void*>(&BroadcastDetour), reinterpret_cast<void**>(&g_broadcast))) {
        Log("training: hook failed: the game's own training menu stays");
        return false;
    }
    return true;
}

void TrainingSetPauseHandler(bool (*handler)()) { g_pauseHandler = handler; }

void TrainingRedirectRecordWrites(int32_t* to) { g_recordWrites = to; }

void TrainingIgnoreGamePauses(bool on) { g_ignorePauses = on; }

void TrainingSetPauseLeftOutHandler(void (*handler)(bool on)) { g_pauseLeftOutHandler = handler; }

void TrainingSetRecordStartHandler(bool (*handler)(int kind, int slot)) { g_recordStartHandler = handler; }

void TrainingSetScreenGoneHandler(void (*handler)()) { g_screenGoneHandler = handler; }

bool TrainingStartRecording(int kind, int slot) {
    if (!LiveOptions()) return false;
    uint8_t* s = g_settings;
    *reinterpret_cast<int32_t*>(s + kRecordKindOff) = kind;
    *reinterpret_cast<int32_t*>(s + kRecordSlotOff) = slot;
    g_origRecordStart(s);
    Log("training: recording started (kind %d, slot %d, battle flags %x)", kind, slot, PauseFlags());
    return true;
}

bool TrainingReadOptions(TrainingOptions* out) {
    const GameArray* a = LiveOptions();
    if (!a) return false;
    std::memcpy(out->data(), a->data, sizeof(int32_t) * kTrainingOptionCount);
    return true;
}

void TrainingWriteOptions(const TrainingOptions& options) {
    GameArray* a = LiveOptions();
    if (!a) {
        Log("training: no live settings to write");
        return;
    }
    int changed = 0;
    for (int i = 0; i < kTrainingOptionCount; i++) {
        if (a->data[i] == options[i]) continue;
        const uint8_t slot = static_cast<uint8_t>(i);
        g_setOption(a, &slot, options[i]);
        changed++;
    }
    g_apply(g_settings);
    Log("training: %d options set, applied", changed);
}

TrainingOptions TrainingDefaults() {
    return {0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 3, 2, 3, 3, 0, 2, 3, 3, 0, 1, 0, 0};
}

bool TrainingRequestPause(bool on) {
    uint8_t* battle = LiveBattle();
    if (!battle) return false;
    const int32_t players = on ? static_cast<int32_t>(g_startPausedFor.load()) : kAllPlayers;
    const PauseRequest request{g_base + kPauseRequestVtable, 0, on ? 1 : 0, players, 0};
    g_broadcast(battle, &request);
    Log("training: battle pause %s (flags %x)", on ? "on" : "off", *reinterpret_cast<const uint32_t*>(battle + kPauseFlagsOff));
    return true;
}

bool TrainingGameMenuUp() { return g_gameMenuUp; }

bool TrainingRestart() {
    uint8_t* battle = LiveBattle();
    if (!battle) return false;
    BroadcastRestart(battle);
    Log("training: restart");
    return true;
}

void TrainingOpenGameMenu(int item, int player) {
    uint8_t* state = FindState();
    if (!state) {
        Log("training: no Training state for the game's menu");
        return;
    }
    if (player >= 0) g_player = player;
    g_watchOver = false;
    const uint32_t flags = PauseFlags();
    g_origOpenPause(state, g_player);
    FollowNewGameMenu();
    Log("training: the game's menu for P%d (battle flags %x, then %x)", g_player.load() + 1, flags, PauseFlags());
    if (item >= 0) RunGameMenuItem(item, kItemTries);
}

bool TrainingSendEvent(TrainingEvent event) {
    uint8_t* state = FindState();
    if (!state) return false;
    const auto* name = reinterpret_cast<const GameString*>(g_base + (event == TrainingEvent::Exit ? kExitEventName : kCharaSelectEventName));
    if (!name->data || name->count <= 1) return false;
    MenuEvent e{};
    e.name = *name;
    const auto handler = *reinterpret_cast<MenuEventFn*>(*reinterpret_cast<uintptr_t*>(state) + kMenuEventSlotOff);
    Log("training: menu event %s", event == TrainingEvent::Exit ? "EXIT_BATTLE" : "BACK_TO_CHARASELECT");
    handler(state, nullptr, &e);
    return true;
}

int32_t* TrainingLiveOptions() {
    GameArray* a = LiveOptions();
    return a ? a->data : nullptr;
}

int32_t* TrainingLiveRecordOptions() {
    if (!LiveOptions()) return nullptr;
    auto* a = reinterpret_cast<GameArray*>(g_settings + kRecordOptionsOff);
    if (a->count != kTrainingRecordOptionCount || !IsReadable(a->data, sizeof(int32_t) * kTrainingRecordOptionCount)) return nullptr;
    return a->data;
}

void TrainingApplyLive() {
    if (LiveOptions()) g_apply(g_settings);
}

bool TrainingSetLive(const TrainingOptions& options) {
    int32_t* live = TrainingLiveOptions();
    if (!live) return false;
    std::memcpy(live, options.data(), sizeof(int32_t) * kTrainingOptionCount);
    g_apply(g_settings);
    return true;
}

bool TrainingHoldBattle(bool on) {
    uint8_t* battle = AnyBattle();
    if (!battle) return false;
    auto* flags = reinterpret_cast<uint32_t*>(battle + kPauseFlagsOff);
    if (on) flags[0] |= kHoldMask;
    else {
        flags[0] &= ~kHoldMask;
        flags[1] &= ~kHoldMask;
    }
    return true;
}

bool TrainingBattleHeld() {
    const uint8_t* battle = AnyBattle();
    return battle && (*reinterpret_cast<const uint32_t*>(battle + kPauseFlagsOff) & kHoldMask) != 0;
}

bool TrainingRestartBattle() {
    uint8_t* battle = AnyBattle();
    if (!battle) return false;
    BroadcastRestart(battle);
    return true;
}

} // namespace sfv::mod
