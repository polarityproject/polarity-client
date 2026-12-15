// Online Training: the menu owner's actions in its netplay input (docs/online-training.md).

#include "mod/training_net.h"

#include "core/state.h"

#include "mod/battle_driver.h"
#include "mod/flow.h"
#include "mod/log.h"
#include "mod/training_ai.h"
#include "mod/training_dummy.h"
#include "mod/training_menu.h"
#include "mod/training_records.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <string_view>
#include <utility>

namespace sfv::mod {

namespace {

// The action byte: 0 none, 1 + slot * 8 + value sets one live option, then the
// menu's own actions (a recording's start carries its kind and slot in the
// low 16 bits), then 210 + index sets a record option to the value in the
// input's low 16 bits. The byte below it numbers the action: the owner
// sends it every frame until its own tick applies it (netplay can drop a
// frame's local input), and both games apply each number once.
constexpr int kActionShift = 24;
constexpr int kSeqShift = 16;
constexpr PackedInput kActionMask = 0xFFu << kActionShift;
constexpr PackedInput kSeqMask = 0xFFu << kSeqShift;
constexpr int kValuesPerSlot = 8;
constexpr uint8_t kSetOptionFirst = 1;
constexpr uint8_t kHold = 200, kResume = 201, kRestart = 202, kSwap = 203, kCharacters = 204, kRecord = 205;
constexpr int kRecordKindShift = 8;
constexpr int32_t kRecordSlotMask = 0xFF;
constexpr uint8_t kRecordOptionFirst = 210;
constexpr PackedInput kValueMask = 0xFFFF;
constexpr int kEntryActionShift = 16; // an outbox entry: the action, then its value

// The part of the rollback state Training adds (training.net). Every field is
// set by ticks alone, so both games hold the same bytes.
struct alignas(8) Shared {
    uint8_t held = 0;
    uint8_t swapped = 0;
    uint8_t lastSeq = 0;
    uint8_t restartPending = 0; // a restart on the next confirmed tick

    uint32_t restarts = 0;
    uint32_t actions = 0;
    uint16_t recordStart = 0; // kind and slot of a recording that starts on the next confirmed tick
    uint8_t recording = 0;
    uint8_t recordStop = 0;              // a pause during the recording, for the next confirmed tick
    uint16_t lastKeys[kNumPlayers] = {}; // each battle pad's directions and buttons on the tick before
    uint8_t needTail = 0;                // ticks that still need confirmed ticks after the last that did
    uint8_t needs = 0;                   // this tick needs confirmed ticks (NeedsConfirmedTicks)
    uint8_t applyPending = 0;            // the live options go to the battle on the next confirmed tick
};

// Leaving CPU or Dummy, the game resets the dummy's CPU part and controller on
// the ticks after the change (seen: the CPU's think timer on the first tick).
// Those must still run confirmed only.
constexpr uint8_t kNeedTailTicks = 60;

Shared g_shared;
// This tick's directions and buttons per battle pad: held, and new since the tick before.
uint16_t g_keysHeld[kNumPlayers] = {};
uint16_t g_keysPressed[kNumPlayers] = {};
constexpr PackedInput kPadKeys = kUp | kDown | kLeft | kRight | kLP | kMP | kHP | kLK | kMK | kHK;
std::atomic<bool> g_active{false};
std::atomic<int> g_local{0};
bool g_startWas = false;
std::mutex g_outboxMutex;
std::deque<uint32_t> g_outbox;
uint8_t g_sendingSeq = 0;
uint8_t g_loggedSeq = 0; // the log names each action once, replays aside
// Each player's recordings; the recorder holds g_recordsOwner's. A swap loads
// the new owner's on the first confirmed tick after it, so each game loads it
// once, on the same tick, and no rollback goes back across the load.
std::array<TrainingRecordSet, kNumPlayers> g_records;
bool g_haveRecords = false;
int g_recordsOwner = 0;
// Characters applied on a confirmed tick, for the driver (each game once).
std::atomic<bool> g_characterSelect{false};
// The dummy controller's state as the last tick began, and how that tick ran:
// the controller is outside the snapshot, so its changes are logged.
int32_t g_controllerSeen = -1;
bool g_lastTickConfirmed = false, g_lastTickReplayed = false;
// Whether the last confirmed tick gave the dummy the owner's input.
bool g_copiedConfirmed = false;
// Each player's control type and pad as the last confirmed tick began.
std::pair<int32_t, int32_t> g_controlSeen[kNumPlayers];
// The last tick run on confirmed inputs; a confirmed tick at or before it
// runs again.
uint32_t g_lastConfirmedTick = 0;
// A confirmed tick count this far back is a new battle, not a repeat.
constexpr uint32_t kNewBattleTicks = 600;
// A tick since the last TrainingNetTakeNeedSeen needed confirmed ticks.
std::atomic<bool> g_needSeen{false};

void Queue(uint8_t action, uint16_t value = 0) {
    std::lock_guard lock(g_outboxMutex);
    g_outbox.push_back(static_cast<uint32_t>(action) << kEntryActionShift | value);
}

bool IsRecordOption(uint8_t action) { return action >= kRecordOptionFirst && action < kRecordOptionFirst + kTrainingRecordOptionCount; }

// Actions whose value takes the input's low 16 bits: no buttons that frame.
bool CarriesValue(uint8_t action) { return IsRecordOption(action) || action == kRecord; }

uint8_t NextSeq(uint8_t seq) { return seq == 0xFF ? 1 : seq + 1; }

// The action and its number for this frame's input: the oldest one not applied yet.
PackedInput Sending(bool owner) {
    std::lock_guard lock(g_outboxMutex);
    if (!owner) g_outbox.clear();
    if (g_sendingSeq && g_shared.lastSeq == g_sendingSeq) {
        if (!g_outbox.empty()) g_outbox.pop_front();
        g_sendingSeq = 0;
    }
    if (g_outbox.empty()) return 0;
    if (!g_sendingSeq) g_sendingSeq = NextSeq(g_shared.lastSeq);
    const uint32_t entry = g_outbox.front();
    return static_cast<PackedInput>(entry >> kEntryActionShift) << kActionShift | static_cast<PackedInput>(g_sendingSeq) << kSeqShift |
           (entry & kValueMask);
}

int Owner() { return g_shared.swapped ? 1 : 0; }

// Online the dummy is the other player (Player Controlled): the Dummy page's
// options never change.
bool DummyOption(int slot) {
    using O = TrainingOption;
    switch (static_cast<O>(slot)) {
        case O::Status:
        case O::State:
        case O::Guard:
        case O::GuardSwitch:
        case O::Recovery:
        case O::Counter:
        case O::Stun:
        case O::CpuLevel:
        case O::PlaybackInfo: return true;
        default: return false;
    }
}

// Whether this tick's state has something that runs on confirmed ticks only:
// the dummy as Dummy, CPU or Playback Recording (the CPU's think and the
// dummy controller), the held menu (its options and actions), or a restart,
// recording or recordings load waiting for a confirmed tick. Player Controlled
// with the menu closed has none: its ticks run as in versus, once the tail
// after the last tick that had some has run out (TrainingNetTick).
bool NeedsConfirmedTicks() {
    if (g_shared.held || g_shared.restartPending || g_shared.applyPending || g_shared.recordStart || g_shared.recording || g_shared.recordStop) return true;
    if (g_haveRecords && g_recordsOwner != Owner()) return true;
    const int32_t* live = TrainingLiveOptions();
    return !live || live[static_cast<int>(TrainingOption::Status)] != static_cast<int>(TrainingStatus::Player);
}

void Apply(uint8_t action, uint8_t seq, int32_t value) {
    const auto ahead = static_cast<uint8_t>(seq - g_loggedSeq);
    const bool replayed = ahead == 0 || ahead >= 0x80;
    if (!replayed) g_loggedSeq = seq;
    g_shared.actions++;
    if (action >= kSetOptionFirst && action < kSetOptionFirst + kTrainingOptionCount * kValuesPerSlot) {
        const int slot = (action - kSetOptionFirst) / kValuesPerSlot, choice = (action - kSetOptionFirst) % kValuesPerSlot;
        if (DummyOption(slot)) {
            if (!replayed) Log("training net: option %d (the dummy's) left out", slot);
            return;
        }
        if (int32_t* live = TrainingLiveOptions()) live[slot] = choice;
        if (!replayed) Log("training net: option %d set to %d", slot, choice);
        return;
    }
    if (IsRecordOption(action)) {
        const int index = action - kRecordOptionFirst;
        if (int32_t* live = TrainingLiveRecordOptions()) live[index] = value;
        if (g_haveRecords) g_records[Owner()].options[index] = value;
        if (g_haveRecords && Owner() == g_local) TrainingRecordsKeepOwnOption(index, value);
        if (!replayed) Log("training net: record option %d set to %d", index, value);
        return;
    }
    switch (action) {
        case kHold:
            if (g_shared.recording) g_shared.recordStop = 1;
            g_shared.held = 1;
            TrainingHoldBattle(true);
            break;
        case kResume:
        case kRestart:
        case kSwap:
            g_shared.applyPending = 1;
            if (action == kRestart) {
                g_shared.restartPending = 1;
                g_shared.restarts++;
            }
            if (action == kSwap) {
                g_shared.swapped ^= 1;
                if (g_haveRecords) TrainingRecordsSetOptions(g_records[Owner()]);
            }
            g_shared.held = 0;
            TrainingHoldBattle(false);
            break;
        case kRecord:
            g_shared.applyPending = 1;
            g_shared.recordStart = static_cast<uint16_t>(value);
            g_shared.held = 0;
            TrainingHoldBattle(false);
            break;
        case kCharacters:
            g_shared.applyPending = 1;
            g_shared.held = 1;
            TrainingHoldBattle(true);
            if (TrainingAiTickConfirmed()) g_characterSelect = true;
            break;
        default:
            if (!replayed) Log("training net: unknown action %u", action);
            return;
    }
    if (!replayed) {
        const char* names[] = {"hold", "resume", "restart", "swap", "character select", "record"};
        Log("training net: %s (P%d holds the menu)", names[action - kHold], Owner() + 1);
    }
}

// The game's own start of a recording: online a recording starts only from
// the menu's action, on both games on the same tick.
bool OnRecordStart(int kind, int slot) {
    if (!g_active) return false;
    Log("training net: the game's own recording start (kind %d, slot %d) left out", kind, slot);
    return true;
}

// On a confirmed tick only: the recorder and the dummy controller are outside the snapshot.
void StartRecording() {
    const int kind = g_shared.recordStart >> kRecordKindShift, slot = g_shared.recordStart & kRecordSlotMask;
    g_shared.recordStart = 0;
    g_shared.recording = 1;
    if (!TrainingStartRecording(kind, slot)) Log("training net: no live settings for the recording");
}

// On a confirmed tick: the recordings as they stand go to the recording player.
void FinishRecording() {
    g_shared.recording = 0;
    std::vector<uint8_t> blob;
    if (g_haveRecords && TrainingRecordsReadRecorder(&blob)) {
        g_records[Owner()].blob = blob;
        TrainingRecordsRecorded(blob, Owner() == g_local);
        Log("training net: P%d's recordings now %zu bytes (hash %016llX)", Owner() + 1, blob.size(),
            static_cast<unsigned long long>(Hash64(blob.data(), blob.size())));
    }
}

// A pause during a recording, on a confirmed tick: the controller gets the
// game's pause event, which ends a Playback recording.
void StopRecording() {
    g_shared.recordStop = 0;
    if (!TrainingDummyPause()) Log("training net: no dummy controller for the pause");
    if (TrainingDummyRecording()) {
        Log("training net: the recording goes on after the pause");
        return;
    }
    Log("training net: the pause ended the recording");
    FinishRecording();
}

// Online the game's pauses are left out; the one a recording's end sends
// ends it here.
void OnPauseLeftOut(bool on) {
    if (on && g_shared.recording) TrainingNetGamePause();
}

} // namespace

void TrainingNetBegin(int localPlayer, const TrainingOptions& start, const std::array<TrainingRecordSet, kNumPlayers>* records) {
    g_shared = Shared{};
    g_shared.needTail = kNeedTailTicks;
    g_shared.needs = 1;
    g_local = localPlayer;
    g_lastConfirmedTick = 0;
    g_controllerSeen = -1;
    g_copiedConfirmed = false;
    for (auto& c : g_controlSeen) c = {};
    g_startWas = false;
    g_characterSelect = false;
    TrainingSetRecordStartHandler(&OnRecordStart);
    {
        std::lock_guard lock(g_outboxMutex);
        g_outbox.clear();
        g_sendingSeq = 0;
        g_loggedSeq = 0;
    }
    const bool set = TrainingSetLive(start);
    g_haveRecords = records != nullptr && (*records)[0].charaId >= 0 && (*records)[1].charaId >= 0;
    if (g_haveRecords) {
        g_records = *records;
        TrainingRecordsBegin(g_records[0].charaId);
        TrainingRecordsLoad(g_records[0]);
        TrainingRecordsSetOptions(g_records[0]);
        g_recordsOwner = 0;
    }
    TrainingHoldBattle(false);
    TrainingIgnoreGamePauses(true);
    TrainingSetPauseLeftOutHandler(&OnPauseLeftOut);
    TrainingAiThinkConfirmedOnly(true);
    TrainingAiSetTickNeedsConfirmed(true);
    g_needSeen = true;
    g_active = true;
    if (localPlayer < 0) Log("training net: on, this game watches%s", set ? "" : " (no live options yet)");
    else Log("training net: on, this game is P%d%s", localPlayer + 1, set ? "" : " (no live options yet)");
}

void TrainingNetEnd() {
    if (!g_active.exchange(false)) return;
    TrainingSetRecordStartHandler(nullptr);
    TrainingIgnoreGamePauses(false);
    TrainingSetPauseLeftOutHandler(nullptr);
    TrainingAiThinkConfirmedOnly(false);
    if (std::exchange(g_haveRecords, false)) TrainingRecordsEnd();
    std::lock_guard lock(g_outboxMutex);
    g_outbox.clear();
    Log("training net: off");
}

bool TrainingNetActive() { return g_active; }

bool TrainingNetRecording() { return g_active && g_shared.recording; }

std::vector<TrainingNetRegion> TrainingNetRegions() {
    std::vector<TrainingNetRegion> out;
    if (!g_active) return out;
    out.push_back({"training.net", reinterpret_cast<uint8_t*>(&g_shared), sizeof(g_shared)});
    if (int32_t* live = TrainingLiveOptions()) out.push_back({"training.options", reinterpret_cast<uint8_t*>(live), sizeof(int32_t) * kTrainingOptionCount});
    if (int32_t* live = TrainingLiveRecordOptions()) {
        out.push_back({"training.record", reinterpret_cast<uint8_t*>(live), sizeof(int32_t) * kTrainingRecordOptionCount});
    }
    for (const TrainingDummyRegion& r : TrainingDummyRegions()) out.push_back({r.name, r.ptr, r.size});
    // After a KO, Training's phases pick the next one from the round's
    // result, and the phase after that clears it.
    if (uint8_t* result = FlowRoundResult()) out.push_back({"training.result", result, kRoundResultBytes});
    if (g_haveRecords) {
        static const char* const kSlotNames[] = {"training.slot.0", "training.slot.1", "training.slot.2", "training.slot.3",
                                                 "training.slot.4", "training.slot.5", "training.slot.6", "training.slot.7",
                                                 "training.slot.8", "training.slot.9", "training.slot.10", "training.slot.11",
                                                 "training.slot.12", "training.slot.13", "training.slot.14", "training.slot.15"};
        const auto slots = TrainingRecordsStateRegions();
        for (size_t i = 0; i < slots.size() && i < std::size(kSlotNames); i++) out.push_back({kSlotNames[i], slots[i].first, slots[i].second});
    }
    // Names last the session: the region list holds the pointers.
    static const char* const kPartNames[] = {"training.ai.0", "training.ai.1", "training.ai.2", "training.ai.3"};
    static const char* const kValueNames[] = {"training.cpu.0", "training.cpu.1", "training.cpu.2", "training.cpu.3", "training.cpu.4", "training.cpu.5", "training.cpu.6", "training.cpu.7"};
    size_t parts = 0, values = 0;
    for (const TrainingAiRegion& r : TrainingAiRegions()) {
        if (r.checked && values < std::size(kValueNames)) out.push_back({kValueNames[values++], r.ptr, r.size});
        else if (!r.checked && parts < std::size(kPartNames)) out.push_back({kPartNames[parts++], r.ptr, r.size});
    }
    return out;
}

PackedInput TrainingNetLocalInput(PackedInput raw) {
    if (!g_active) return raw;
    const bool start = (raw & kStart) != 0;
    const bool pressed = start && !g_startWas;
    g_startWas = start;
    raw &= ~(kStart | kActionMask | kSeqMask);
    const bool owner = TrainingNetOwnsMenu();
    if (pressed && owner && !TrainingMenuBusy()) {
        TrainingMenuAskOnline();
        Queue(kHold);
    }
    const PackedInput sending = Sending(owner);
    if (TrainingMenuBusy() || CarriesValue(static_cast<uint8_t>(sending >> kActionShift))) raw = 0;
    return raw | sending;
}

void TrainingNetTick(FrameInputs* in) {
    if (!g_active) return;
    if (const int32_t state = TrainingDummyState(); state != g_controllerSeen) {
        Log("training net: dummy controller %d -> %d after tick %u (%s%s)", g_controllerSeen, state, FlowDrivenTicks(),
            g_lastTickConfirmed ? "confirmed" : "predicted", g_lastTickReplayed ? ", replayed" : "");
        g_controllerSeen = state;
    }
    g_lastTickConfirmed = TrainingAiTickConfirmed();
    g_lastTickReplayed = BattleInReplayedTick();
    if (const uint32_t tick = FlowDrivenTicks() + 1; g_lastTickConfirmed) {
        if (tick <= g_lastConfirmedTick && tick + kNewBattleTicks > g_lastConfirmedTick) Log("training net: confirmed tick %u runs again (last confirmed %u)", tick, g_lastConfirmedTick);
        g_lastConfirmedTick = tick;
    }
    const auto action = static_cast<uint8_t>(in->p[Owner()] >> kActionShift);
    const auto seq = static_cast<uint8_t>(in->p[Owner()] >> kSeqShift);
    const auto value = static_cast<int32_t>(in->p[Owner()] & kValueMask);
    for (PackedInput& p : in->p) p &= ~(kActionMask | kSeqMask);
    if (CarriesValue(action)) in->p[Owner()] = 0;
    if (action && seq && seq != g_shared.lastSeq) {
        g_shared.lastSeq = seq;
        Apply(action, seq, value);
    }
    // Applying the options also writes outside the snapshot (the training
    // settings, the dummy controller's mode), so it runs once, on the
    // confirmed run.
    if (g_shared.applyPending && TrainingAiTickConfirmed()) {
        g_shared.applyPending = 0;
        TrainingApplyLive();
    }
    // The game's restart reloads the recorder and resets the round outside the snapshot.
    if (g_shared.restartPending && TrainingAiTickConfirmed()) {
        g_shared.restartPending = 0;
        TrainingRestartBattle();
    }
    if (g_shared.recordStart && TrainingAiTickConfirmed()) StartRecording();
    if (g_shared.recordStop && TrainingAiTickConfirmed()) StopRecording();
    if (g_haveRecords && g_recordsOwner != Owner() && TrainingAiTickConfirmed()) {
        TrainingRecordsLoad(g_records[Owner()]);
        g_recordsOwner = Owner();
    }
    if (g_shared.held) in->p[0] = in->p[1] = 0;
    if (g_shared.swapped) std::swap(in->p[0], in->p[1]);
    // Online each side's input comes from its player, so the dummy (fighter
    // 1) takes the owner's, which is fighter 0's. The controller's state is a
    // confirmed tick's, the same on both games when a tick runs confirmed.
    const bool copy = g_shared.recording && TrainingDummyHasPad();
    if (copy) in->p[1] = in->p[0];
    for (int p = 0; p < kNumPlayers && TrainingAiTickConfirmed(); p++) {
        if (const auto c = TrainingDummyControl(p); c != g_controlSeen[p]) {
            Log("training net: P%d control %d pad %d -> %d pad %d before tick %u", p + 1, g_controlSeen[p].first, g_controlSeen[p].second, c.first, c.second,
                FlowDrivenTicks() + 1);
            g_controlSeen[p] = c;
        }
    }
    if (TrainingAiTickConfirmed() && copy != g_copiedConfirmed) {
        g_copiedConfirmed = copy;
        Log("training net: the dummy %s the owner's input from tick %u", copy ? "takes" : "stops taking", FlowDrivenTicks() + 1);
    }
    for (int i = 0; i < kNumPlayers; i++) {
        const auto keys = static_cast<uint16_t>(in->p[i] & kPadKeys);
        g_keysHeld[i] = keys;
        g_keysPressed[i] = keys & ~g_shared.lastKeys[i];
        g_shared.lastKeys[i] = keys;
    }
    if (NeedsConfirmedTicks()) g_shared.needTail = kNeedTailTicks;
    else if (g_shared.needTail) g_shared.needTail--;
    g_shared.needs = g_shared.needTail ? 1 : 0;
    TrainingAiSetTickNeedsConfirmed(g_shared.needs);
    if (g_shared.needs) g_needSeen = true;
}

bool TrainingNetNeedsConfirmed() { return g_active && g_shared.needs; }

bool TrainingNetTakeNeedSeen() { return g_needSeen.exchange(false); }

uint32_t TrainingNetPadKeys(int pad, bool pressed) {
    if (pad < 0 || pad >= kNumPlayers) return 0;
    return pressed ? g_keysPressed[pad] : g_keysHeld[pad];
}

bool TrainingNetTakeCharacterSelect() { return g_characterSelect.exchange(false); }

bool TrainingNetOwnsMenu() { return g_active && g_local == Owner(); }

bool TrainingNetHeldByOther() { return g_active && g_shared.held && g_local != Owner(); }

int TrainingNetMenuOwner() { return Owner(); }

bool TrainingNetWatching() { return g_active && g_local < 0; }

void TrainingNetMenuClosed(const TrainingOptions& before, const TrainingOptions& after, TrainingNetAction action, const TrainingNetEdits& edits) {
    for (int i = 0; i < kTrainingOptionCount; i++) {
        if (before[i] == after[i] || DummyOption(i)) continue;
        Queue(static_cast<uint8_t>(kSetOptionFirst + i * kValuesPerSlot + std::clamp(after[i], 0, kValuesPerSlot - 1)));
    }
    for (int i = 0; edits.recordBefore && edits.recordAfter && i < kTrainingRecordOptionCount; i++) {
        if (edits.recordBefore[i] == edits.recordAfter[i]) continue;
        Queue(static_cast<uint8_t>(kRecordOptionFirst + i), static_cast<uint16_t>(std::clamp<int32_t>(edits.recordAfter[i], 0, kValueMask)));
    }
    if (edits.recordSlot >= 0) {
        Queue(kRecord, static_cast<uint16_t>(edits.recordKind << kRecordKindShift | (edits.recordSlot & kRecordSlotMask)));
        return;
    }
    Queue(action == TrainingNetAction::Restart      ? kRestart
          : action == TrainingNetAction::Swap       ? kSwap
          : action == TrainingNetAction::Characters ? kCharacters
                                                    : kResume);
}

void TrainingNetSendForTest(const char* what, int slot, int value) {
    const std::string_view w = what;
    if (w == "hold") Queue(kHold);
    else if (w == "resume") Queue(kResume);
    else if (w == "restart") Queue(kRestart);
    else if (w == "swap") Queue(kSwap);
    else if (w == "characters") Queue(kCharacters);
    else if (w == "recordstart") Queue(kRecord, static_cast<uint16_t>(value << kRecordKindShift | (slot & kRecordSlotMask)));
    else if (w == "set" && slot >= 0 && slot < kTrainingOptionCount) {
        Queue(static_cast<uint8_t>(kSetOptionFirst + slot * kValuesPerSlot + std::clamp(value, 0, kValuesPerSlot - 1)));
    } else if (w == "record" && slot >= 0 && slot < kTrainingRecordOptionCount) {
        Queue(static_cast<uint8_t>(kRecordOptionFirst + slot), static_cast<uint16_t>(std::clamp<int>(value, 0, kValueMask)));
    }
}

bool TrainingNetGamePause() {
    if (!g_active) return false;
    const bool confirmed = TrainingAiTickConfirmed();
    Log("training net: the game's pause (recording %d, %s tick)", g_shared.recording, confirmed ? "a confirmed" : "a predicted");
    if (g_shared.recording && confirmed) FinishRecording();
    if (TrainingNetOwnsMenu() && !TrainingMenuBusy()) {
        TrainingMenuAskOnline();
        Queue(kHold);
    }
    return true;
}

} // namespace sfv::mod
