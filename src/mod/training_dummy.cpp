// Training's dummy controller (training_dummy.h).

#include "mod/training_dummy.h"

#include "mod/battle_driver.h"
#include "mod/battle_setup.h"
#include "mod/flow.h"
#include "mod/log.h"
#include "mod/sfv_offsets.h"
#include "mod/training_ai.h"
#include "mod/training_net.h"

#include <MinHook.h>

#include <intrin.h>

#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>

namespace sfv::mod {

namespace {

// The controller (vtable rva 0x2C60568, 0x1D0 bytes) runs the dummy's
// wake-up and guard recovery actions and Playback from two phase 2 tasks (rva
// 0x3DE3F0, 0x3DE1A0). It stays out of the snapshot, as do the recorder and
// the playback component it drives: rolling the controller back alone
// desynced Playback. So online its tasks run on confirmed ticks only, like
// the CPU's think (training_ai.h): it sees each tick once, on its final
// inputs.
constexpr game::CodeSite kCtor{
    "dummy controller constructor", 0x3C7DE0, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8, 0x3E, 0x42}};
constexpr game::CodeSite kDtor{
    "dummy controller destructor", 0x3C8F00, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48}};
constexpr game::CodeSite kActionTask{
    "dummy action task", 0x3DE3F0, {0x40, 0x55, 0x53, 0x41, 0x56, 0x48, 0x8D, 0x6C, 0x24, 0xB9, 0x48, 0x81, 0xEC, 0xE0, 0x00, 0x00}};
constexpr game::CodeSite kTimerTask{
    "dummy timer task", 0x3DE1A0, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x33, 0xFF, 0x48, 0x8B, 0xD9, 0x48}};
// A recording's countdown and time limit run in a state machine inside the
// snapshot, on every tick: it marks the controller ready to record (rva
// 0x3DEDF0) and ends the recording (rva 0x3DEE10, which also copies it to its
// slot). Online these take effect on confirmed ticks only, as the tasks do.
constexpr game::CodeSite kRecordReady{
    "dummy record ready", 0x3DEDF0, {0xC7, 0x81, 0x1C, 0x01, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}};
constexpr game::CodeSite kRecordEnd{
    "dummy record end", 0x3DEE10, {0x40, 0x57, 0x48, 0x83, 0xEC, 0x50, 0x8B, 0x81, 0x1C, 0x01, 0x00, 0x00, 0x48, 0x8B, 0xF9, 0x83}};
// The playback component's record tick (rva 0x4C0110) appends the tick's
// input to the recorder's in-progress entry, skipping the first tick after
// the start (its flag at +0x104). The flag and the entry's writer (its write
// position) stay out of the snapshot, so online it runs on confirmed ticks
// only: each tick's input goes in once.
constexpr game::CodeSite kRecordTick{
    "playback component record tick", 0x4C0110, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x83, 0xB9, 0x04, 0x01, 0x00, 0x00}};
// The controller's component at +0x40 takes the battle phase machine's
// events (rva 0x3D69A0); one ends a finished recording (state 13): it stops
// the controller and sets it back to 0. The phase machine is in the snapshot
// and sends the event again on a replayed tick, so online the handler runs on
// confirmed ticks only.
constexpr game::CodeSite kPhaseEvent{
    "dummy controller phase event", 0x3D69A0, {0x40, 0x57, 0x48, 0x83, 0xEC, 0x50, 0xF6, 0x42, 0x08, 0x07, 0x48, 0x8B, 0xF9, 0x0F, 0x84, 0xD1}};
// Before a recording runs, the action task waits for the player's first
// press on its pad (controller +0xFC) and then hands the dummy that pad. It
// reads the press from the game's input manager (rva 0x4CF800 new presses,
// 0x4CEF40 held), local to each machine and cleared online, so online it gets
// the press from the tick's inputs instead.
constexpr game::CodeSite kPadPressed{
    "input manager pad pressed", 0x4CF800, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x49, 0x8B, 0xF8, 0x83, 0xFA, 0x01}};
constexpr game::CodeSite kPadHeld{
    "input manager pad held", 0x4CEF40, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x49, 0x8B, 0xF8, 0x83, 0xFA, 0x01}};
// When the dummy's mode hands it to the second pad, the game checks that pad
// (rva 0x4D1A30, the return at 0x3CAC9E) and posts "No controller found for
// P2" (Notice_INFO_0007) without it. Online the dummy's input comes from the
// session, so the check answers connected.
constexpr game::CodeSite kPadConnected{
    "input manager pad connected", 0x4D1A30, {0x33, 0xC0, 0x83, 0xFA, 0x01, 0x77, 0x18, 0x4C, 0x8B, 0x41, 0x08, 0x4D, 0x85, 0xC0, 0x74, 0x0F}};
constexpr uint32_t kSecondPadCheckReturn = 0x3CAC9E;
// Pausing hands the controller's component at +0x48 an event (rva 0x3D39E0):
// for the pause event (its type at rva 0x3A652C0, words +8 = 0, +0xC = on) it
// ends a Playback recording. Online the game's pauses are left out
// (training_game.h), so a pause during a recording sends it from here. The
// handler also takes the battle's events: one sets the controller waiting for
// the dummy to get up (state 14, at 0x3D3C22). Those come from each tick, the
// predicted ones too, so online they take effect on confirmed ticks only, as
// the tasks do.
constexpr game::CodeSite kEventHandler{
    "dummy event handler", 0x3D39E0, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x55, 0x57, 0x41, 0x55, 0x41, 0x56}};
constexpr uint32_t kPauseEventType = 0x3A652C0;
constexpr size_t kStateAt = 0x11C;
// From the player's first press a recording runs in state 4 (Playback, set by
// the controller's start, rva 0x3E31E0) or 12 (wake-up and guard, rva
// 0x3DE4FC). The game then reads the dummy's input from the player's pad.
constexpr int32_t kPlaybackRecordingState = 4, kActionRecordingState = 12;
constexpr size_t kEventComponentAt = 0x48;
constexpr uint32_t kActionTaskEnd = 0x3DEA08;
constexpr uint32_t kVtable = 0x2C60568;
constexpr size_t kSize = 0x1D0;

// While a recorded action plays, the controller hands the dummy to it: the
// player's control type goes from 3 (the CPU) to 0 with pad -1, and back
// after. The battle reads them each tick (rva 0x3864BD, 0x44A6E0). The game
// finds the players' records from the controller's components (rva 0x2F85B0).
constexpr uint32_t kPlayerRecords = 0x2F85B0;
constexpr size_t kComponentsAt = 0xE8;
constexpr size_t kControlSize = 8;
constexpr const char* kControlNames[] = {"training.ctrl.0", "training.ctrl.1"};

// The playback component (vtable rva 0x2C72AF0, built at rva 0x4A3DF0) plays
// a recorded action or Playback slot into the dummy's input: each tick its play
// step (vtable[3], rva 0x4C0020) reads the slot's frame at +0xF8, and a task
// it registers (rva 0x4BFBA0) moves +0xF8 on unless +0x108 is set. The game's
// rollback leaves the component out, so a game that ran more ticks on
// predictions played the action further ahead. Its play fields (+0xF8 frame,
// +0xFC slot, +0x100 side, +0x104 the record tick's skip, +0x108 advanced) are
// rollback regions too (`training.play.N`).
constexpr game::CodeSite kUnitCtor{
    "playback component constructor", 0x4A3DF0, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8, 0x02, 0x54, 0xFD, 0xFF, 0x48, 0x8D}};
constexpr game::CodeSite kUnitDtor{
    "playback component destructor", 0x4A5E20, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x05, 0xBF, 0xCC, 0x7C}};
constexpr uint32_t kUnitVtable = 0x2C72AF0;
constexpr size_t kUnitPlayAt = 0xF8, kUnitPlaySize = 0x14;
constexpr const char* kUnitNames[] = {"training.play.0", "training.play.1", "training.play.2", "training.play.3"};

using PlayerRecordsFn = uint8_t* (*)(uint8_t* components);

// A phase 8 task (vtable rva 0x2C643E0, run by rva 0x432080) keeps each
// player's control type as it last saw it (+0x50, an int per player) and
// clears that player's input ring when the type changes (rva 0x44A6E0). Its
// copy rolls back with the type, and replayed ticks, which leave phase 8 out,
// run this task alone, or a tick run again after a rollback skips the clear
// its first run made.
constexpr game::CodeSite kCheckCtor{
    "control check constructor", 0x3EA3D0, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x02, 0x48, 0x8B, 0xDA}};
constexpr game::CodeSite kCheckDtor{
    "control check destructor", 0x3EBAF0, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x05, 0xDF, 0x88, 0x87}};
constexpr uint32_t kCheckVtable = 0x2C643E0;
constexpr size_t kCheckFieldsAt = 0x50;
constexpr size_t kCheckFieldsSize = 0xC;

// The game runs it on some ticks only (none while a recording runs), so a
// replayed tick runs it only when that tick's first run did.
constexpr game::CodeSite kCheckTask{
    "control check task", 0x432080, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xE8, 0xA2, 0x80, 0x01, 0x00, 0xC7, 0x43}};

// The training reset's callback (rva 0x448B40, registered by the check's
// vtable slot 5 on the battle's event bus) asks for the check: it sets
// +0x58, and the next tick runs the task. That word rolls back with the
// copy. A reset from outside a driven tick is one game's own, so online it
// would clear one side's ring: online Training leaves it out.
constexpr game::CodeSite kResetCallback{
    "training reset callback", 0x448B40, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x33}};
constexpr int kResetCallsLogged = 40;

using CheckTaskFn = void (*)(uint8_t*);
using CheckCtorFn = uint8_t* (*)(uint8_t*, void*);
using CheckDtorFn = uint8_t* (*)(uint8_t*, uint32_t);

using CtorFn = uint8_t* (*)(uint8_t*);
using DtorFn = void (*)(uint8_t*);
using TaskFn = void (*)(uint8_t*);

uintptr_t g_base = 0;
CtorFn g_origCtor = nullptr;
DtorFn g_origDtor = nullptr;
std::mutex g_mutex;
uint8_t* g_controller = nullptr;
uint8_t* g_units[std::size(kUnitNames)] = {};
using UnitCtorFn = uint8_t* (*)(uint8_t*);
using UnitDtorFn = uint8_t* (*)(uint8_t*, uint32_t);
UnitCtorFn g_origUnitCtor = nullptr;
UnitDtorFn g_origUnitDtor = nullptr;
CheckCtorFn g_origCheckCtor = nullptr;
CheckDtorFn g_origCheckDtor = nullptr;
uint8_t* g_check = nullptr;
CheckTaskFn g_origCheckTask = nullptr;
uint32_t g_checkRanAt[64] = {};
using ResetCallbackFn = void (*)(uint8_t* check, void* a2, void* a3, void* a4);
ResetCallbackFn g_origResetCallback = nullptr;
int g_resetCallsLogged = 0;
TaskFn g_origActionTask = nullptr;
TaskFn g_origTimerTask = nullptr;
TaskFn g_origRecordReady = nullptr;
TaskFn g_origRecordEnd = nullptr;
using RecordTickFn = void (*)(uint8_t* component, const uint32_t* inputs);
RecordTickFn g_origRecordTick = nullptr;
using EventFn = void (*)(uint8_t* component, void* event);
EventFn g_origPhaseEvent = nullptr;
EventFn g_origEventHandler = nullptr;
using PadKeysFn = uint32_t (*)(void* manager, int pad, void* filter);
PadKeysFn g_origPadPressed = nullptr;
PadKeysFn g_origPadHeld = nullptr;
using PadConnectedFn = int32_t (*)(void* manager, int pad);
PadConnectedFn g_origPadConnected = nullptr;

bool IsController(const uint8_t* p) {
    return p && IsReadable(p, kSize) && *reinterpret_cast<const uintptr_t*>(p) == g_base + kVtable;
}

uint8_t* CtorDetour(uint8_t* self) {
    uint8_t* r = g_origCtor(self);
    std::lock_guard lock(g_mutex);
    g_controller = self;
    return r;
}

bool IsUnit(const uint8_t* p) {
    return p && IsReadable(p, kUnitPlayAt + kUnitPlaySize) && *reinterpret_cast<const uintptr_t*>(p) == g_base + kUnitVtable;
}

uint8_t* UnitCtorDetour(uint8_t* self) {
    uint8_t* r = g_origUnitCtor(self);
    std::lock_guard lock(g_mutex);
    for (uint8_t*& u : g_units) {
        if (!u) {
            u = self;
            return r;
        }
    }
    Log("training dummy: more than %zu playback components; the newest stays out of the rollback state", std::size(g_units));
    return r;
}

uint8_t* UnitDtorDetour(uint8_t* self, uint32_t flags) {
    {
        std::lock_guard lock(g_mutex);
        for (uint8_t*& u : g_units) {
            if (u == self) u = nullptr;
        }
    }
    return g_origUnitDtor(self, flags);
}

void DtorDetour(uint8_t* self) {
    {
        std::lock_guard lock(g_mutex);
        if (g_controller == self) g_controller = nullptr;
    }
    g_origDtor(self);
}

void ActionTaskDetour(uint8_t* self) {
    if (!TrainingAiSkipsTick()) g_origActionTask(self);
}

void TimerTaskDetour(uint8_t* self) {
    if (!TrainingAiSkipsTick()) g_origTimerTask(self);
}

bool FromActionTask(const void* returnAddress) {
    const auto at = reinterpret_cast<uintptr_t>(returnAddress);
    return at >= g_base + kActionTask.rva && at < g_base + kActionTaskEnd;
}

uint32_t PadPressedDetour(void* manager, int pad, void* filter) {
    const uint32_t keys = g_origPadPressed(manager, pad, filter);
    return TrainingNetActive() && FromActionTask(_ReturnAddress()) ? TrainingNetPadKeys(pad, true) : keys;
}

uint32_t PadHeldDetour(void* manager, int pad, void* filter) {
    const uint32_t keys = g_origPadHeld(manager, pad, filter);
    return TrainingNetActive() && FromActionTask(_ReturnAddress()) ? TrainingNetPadKeys(pad, false) : keys;
}

int32_t PadConnectedDetour(void* manager, int pad) {
    const bool notice = reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_base + kSecondPadCheckReturn;
    return notice && TrainingNetActive() ? 1 : g_origPadConnected(manager, pad);
}

void RecordReadyDetour(uint8_t* self) {
    if (!TrainingAiSkipsTick()) g_origRecordReady(self);
}

void RecordEndDetour(uint8_t* self) {
    if (!TrainingAiSkipsTick()) g_origRecordEnd(self);
}

void RecordTickDetour(uint8_t* component, const uint32_t* inputs) {
    if (!TrainingAiSkipsTick()) g_origRecordTick(component, inputs);
}

void PhaseEventDetour(uint8_t* component, void* event) {
    if (!TrainingAiSkipsTick()) g_origPhaseEvent(component, event);
}

void EventHandlerDetour(uint8_t* component, void* event) {
    if (!TrainingAiSkipsTick()) g_origEventHandler(component, event);
}

bool IsCheck(const uint8_t* p) {
    return p && IsReadable(p, kCheckFieldsAt + kCheckFieldsSize) && *reinterpret_cast<const uintptr_t*>(p) == g_base + kCheckVtable;
}

uint8_t* CheckCtorDetour(uint8_t* self, void* owner) {
    uint8_t* r = g_origCheckCtor(self, owner);
    std::lock_guard lock(g_mutex);
    g_check = self;
    return r;
}

uint8_t* CheckDtorDetour(uint8_t* self, uint32_t flags) {
    {
        std::lock_guard lock(g_mutex);
        if (g_check == self) g_check = nullptr;
    }
    return g_origCheckDtor(self, flags);
}

void CheckTaskDetour(uint8_t* check) {
    if (!BattleInReplayedTick()) {
        const uint32_t tick = FlowDrivenTicks();
        g_checkRanAt[tick % std::size(g_checkRanAt)] = tick;
    }
    g_origCheckTask(check);
}

void ResetCallbackDetour(uint8_t* check, void* a2, void* a3, void* a4) {
    const bool online = TrainingNetActive();
    const bool driven = BattleInDrivenTick();
    if (online && g_resetCallsLogged < kResetCallsLogged) {
        g_resetCallsLogged++;
        Log("training dummy: reset callback at tick %u (%s, from rva 0x%llX)%s", FlowDrivenTicks(),
            !driven ? "outside a driven tick" : BattleInReplayedTick()  ? "replayed"
                                            : TrainingAiTickConfirmed() ? "confirmed"
                                                                        : "predicted",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(_ReturnAddress()) - g_base), driven ? "" : ", left out");
    }
    if (online && !driven) return;
    g_origResetCallback(check, a2, a3, a4);
}

bool Hook(const GameImage& image, const game::CodeSite& site, void* detour, void** original) {
    void* target = image.At<void*>(site.rva);
    if (std::memcmp(target, site.bytes, sizeof(site.bytes)) != 0) {
        Log("training dummy: signature mismatch at %s", site.name);
        return false;
    }
    return MH_CreateHook(target, detour, original) == MH_OK && MH_EnableHook(target) == MH_OK;
}

} // namespace

bool TrainingDummyInstall(const GameImage& image) {
    g_base = image.base;
    if (!Hook(image, kDtor, reinterpret_cast<void*>(&DtorDetour), reinterpret_cast<void**>(&g_origDtor)) ||
        !Hook(image, kCtor, reinterpret_cast<void*>(&CtorDetour), reinterpret_cast<void**>(&g_origCtor)) ||
        !Hook(image, kActionTask, reinterpret_cast<void*>(&ActionTaskDetour), reinterpret_cast<void**>(&g_origActionTask)) ||
        !Hook(image, kTimerTask, reinterpret_cast<void*>(&TimerTaskDetour), reinterpret_cast<void**>(&g_origTimerTask)) ||
        !Hook(image, kRecordReady, reinterpret_cast<void*>(&RecordReadyDetour), reinterpret_cast<void**>(&g_origRecordReady)) ||
        !Hook(image, kRecordEnd, reinterpret_cast<void*>(&RecordEndDetour), reinterpret_cast<void**>(&g_origRecordEnd)) ||
        !Hook(image, kRecordTick, reinterpret_cast<void*>(&RecordTickDetour), reinterpret_cast<void**>(&g_origRecordTick)) ||
        !Hook(image, kPhaseEvent, reinterpret_cast<void*>(&PhaseEventDetour), reinterpret_cast<void**>(&g_origPhaseEvent)) ||
        !Hook(image, kPadPressed, reinterpret_cast<void*>(&PadPressedDetour), reinterpret_cast<void**>(&g_origPadPressed)) ||
        !Hook(image, kPadHeld, reinterpret_cast<void*>(&PadHeldDetour), reinterpret_cast<void**>(&g_origPadHeld))) {
        Log("training dummy: hook failed: the dummy's actions stay out of online Training's rollback state");
        return false;
    }
    if (!Hook(image, kCheckDtor, reinterpret_cast<void*>(&CheckDtorDetour), reinterpret_cast<void**>(&g_origCheckDtor)) ||
        !Hook(image, kCheckCtor, reinterpret_cast<void*>(&CheckCtorDetour), reinterpret_cast<void**>(&g_origCheckCtor))) {
        Log("training dummy: hook failed: the control check stays out of online Training's rollback state");
        return false;
    }
    if (!Hook(image, kPadConnected, reinterpret_cast<void*>(&PadConnectedDetour), reinterpret_cast<void**>(&g_origPadConnected)))
        Log("training dummy: hook failed: online the second pad's notice can show while recording");
    if (!Hook(image, kCheckTask, reinterpret_cast<void*>(&CheckTaskDetour), reinterpret_cast<void**>(&g_origCheckTask))) {
        Log("training dummy: hook failed: replayed ticks run the control check on every tick");
        return false;
    }
    if (!Hook(image, kResetCallback, reinterpret_cast<void*>(&ResetCallbackDetour), reinterpret_cast<void**>(&g_origResetCallback)))
        Log("training dummy: hook failed: a reset outside the battle's ticks can clear one game's input ring");
    if (!Hook(image, kUnitDtor, reinterpret_cast<void*>(&UnitDtorDetour), reinterpret_cast<void**>(&g_origUnitDtor)) ||
        !Hook(image, kUnitCtor, reinterpret_cast<void*>(&UnitCtorDetour), reinterpret_cast<void**>(&g_origUnitCtor))) {
        Log("training dummy: hook failed: the playback component stays out of online Training's rollback state");
        return false;
    }
    if (!Hook(image, kEventHandler, reinterpret_cast<void*>(&EventHandlerDetour), reinterpret_cast<void**>(&g_origEventHandler))) {
        Log("training dummy: hook failed: the dummy's wake-up actions stay out of online Training's rollback state");
        return false;
    }
    return true;
}

bool TrainingDummyPause() {
    uint8_t* controller = nullptr;
    {
        std::lock_guard lock(g_mutex);
        if (IsController(g_controller)) controller = g_controller;
    }
    if (!controller || !g_origEventHandler) return false;

    struct PauseEvent {
        const void* const* vtable;
        int32_t kind;
        int32_t on;
    };

    using TypeFn = const void* (*)(const PauseEvent*);
    static const TypeFn typeOf = [](const PauseEvent*) -> const void* { return reinterpret_cast<const void*>(g_base + kPauseEventType); };
    static const void* const vtable[] = {reinterpret_cast<const void*>(typeOf)};
    PauseEvent event{vtable, 0, 1};
    g_origEventHandler(controller + kEventComponentAt, &event);
    return true;
}

bool TrainingDummyRecording() {
    std::lock_guard lock(g_mutex);
    if (!IsController(g_controller)) return false;
    const int32_t state = *reinterpret_cast<int32_t*>(g_controller + kStateAt);
    return state == 3 || state == 4 || (state >= 8 && state <= 12);
}

bool TrainingDummyHasPad() {
    std::lock_guard lock(g_mutex);
    if (!IsController(g_controller)) return false;
    const int32_t state = *reinterpret_cast<int32_t*>(g_controller + kStateAt);
    return state == kPlaybackRecordingState || state == kActionRecordingState;
}

int32_t TrainingDummyState() {
    std::lock_guard lock(g_mutex);
    if (!IsController(g_controller)) return -1;
    return *reinterpret_cast<int32_t*>(g_controller + kStateAt);
}

std::pair<int32_t, int32_t> TrainingDummyControl(int player) {
    std::lock_guard lock(g_mutex);
    if (!IsController(g_controller) || player < 0 || player >= static_cast<int>(std::size(kControlNames))) return {0, 0};
    const uint8_t* records = reinterpret_cast<PlayerRecordsFn>(g_base + kPlayerRecords)(g_controller + kComponentsAt);
    if (!records) return {0, 0};
    const auto* at = reinterpret_cast<const int32_t*>(records + player * battledata::kRecordStride + battledata::kCtrlType);
    return {at[0], at[1]};
}

std::vector<TrainingDummyRegion> TrainingDummyRegions() {
    std::lock_guard lock(g_mutex);
    std::vector<TrainingDummyRegion> out;
    if (IsCheck(g_check)) out.push_back({"training.ctrlcheck", g_check + kCheckFieldsAt, kCheckFieldsSize});
    for (size_t i = 0; i < std::size(g_units); i++) {
        if (IsUnit(g_units[i])) out.push_back({kUnitNames[i], g_units[i] + kUnitPlayAt, kUnitPlaySize});
    }
    if (!IsController(g_controller)) return out;
    uint8_t* records = reinterpret_cast<PlayerRecordsFn>(g_base + kPlayerRecords)(g_controller + kComponentsAt);
    if (!records) return out;
    for (size_t p = 0; p < std::size(kControlNames); p++) {
        out.push_back({kControlNames[p], records + p * battledata::kRecordStride + battledata::kCtrlType, kControlSize});
    }
    return out;
}

void TrainingDummyRunCheck() {
    const uint32_t tick = FlowDrivenTicks();
    if (g_checkRanAt[tick % std::size(g_checkRanAt)] != tick) return;
    uint8_t* check = nullptr;
    {
        std::lock_guard lock(g_mutex);
        if (IsCheck(g_check)) check = g_check;
    }
    if (check) g_origCheckTask(check);
}

} // namespace sfv::mod
