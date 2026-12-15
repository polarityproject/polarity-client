// Online Training: the menu owner's actions in its netplay input (docs/online-training.md).

#include "mod/training_net.h"

#include "core/state.h"

#include "mod/battle_driver.h"
#include "mod/flow.h"
#include "mod/log.h"
#include "mod/training_ai.h"
#include "mod/training_dummy.h"
#include "mod/training_menu.h"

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
// menu's own actions. The byte below it numbers the action: the owner
// sends it every frame until its own tick applies it (netplay can drop a
// frame's local input), and both games apply each number once.
constexpr int kActionShift = 24;
constexpr int kSeqShift = 16;
constexpr PackedInput kActionMask = 0xFFu << kActionShift;
constexpr PackedInput kSeqMask = 0xFFu << kSeqShift;
constexpr int kValuesPerSlot = 8;
constexpr uint8_t kSetOptionFirst = 1;
constexpr uint8_t kHold = 200, kResume = 201, kRestart = 202, kSwap = 203, kCharacters = 204;

// The part of the rollback state Training adds (training.net). Every field is
// set by ticks alone, so both games hold the same bytes.
struct alignas(8) Shared {
    uint8_t held = 0;
    uint8_t swapped = 0;
    uint8_t lastSeq = 0;
    uint8_t restartPending = 0; // a restart on the next confirmed tick

    uint32_t restarts = 0;
    uint32_t actions = 0;
    uint16_t lastKeys[kNumPlayers] = {}; // each battle pad's directions and buttons on the tick before
    uint8_t needTail = 0;                // ticks that still need confirmed ticks after the last that did
    uint8_t needs = 0;                   // this tick needs confirmed ticks (NeedsConfirmedTicks)
    uint8_t applyPending = 0;            // the live options go to the battle on the next confirmed tick
    uint8_t unused[5] = {};              // the region's bytes are all set, padding included
};

static_assert(sizeof(Shared) % 8 == 0);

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
std::deque<uint8_t> g_outbox;
uint8_t g_sendingSeq = 0;
uint8_t g_loggedSeq = 0; // the log names each action once, replays aside
// Characters applied on a confirmed tick, for the driver (each game once).
std::atomic<bool> g_characterSelect{false};
// The dummy controller's state as the last tick began, and how that tick ran:
// the controller is outside the snapshot, so its changes are logged.
int32_t g_controllerSeen = -1;
bool g_lastTickConfirmed = false, g_lastTickReplayed = false;
// Each player's control type and pad as the last confirmed tick began.
std::pair<int32_t, int32_t> g_controlSeen[kNumPlayers];
// The last tick run on confirmed inputs; a confirmed tick at or before it
// runs again.
uint32_t g_lastConfirmedTick = 0;
// A confirmed tick count this far back is a new battle, not a repeat.
constexpr uint32_t kNewBattleTicks = 600;
// A tick since the last TrainingNetTakeNeedSeen needed confirmed ticks.
std::atomic<bool> g_needSeen{false};

void Queue(uint8_t action) {
    std::lock_guard lock(g_outboxMutex);
    g_outbox.push_back(action);
}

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
    return static_cast<PackedInput>(g_outbox.front()) << kActionShift | static_cast<PackedInput>(g_sendingSeq) << kSeqShift;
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
// dummy controller), the held menu (its options and actions), or a restart
// waiting for a confirmed tick. Player Controlled with the menu closed has
// none: its ticks run as in versus, once the tail after the last tick that
// had some has run out (TrainingNetTick).
bool NeedsConfirmedTicks() {
    if (g_shared.held || g_shared.restartPending || g_shared.applyPending) return true;
    const int32_t* live = TrainingLiveOptions();
    return !live || live[static_cast<int>(TrainingOption::Status)] != static_cast<int>(TrainingStatus::Player);
}

void Apply(uint8_t action, uint8_t seq) {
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
    switch (action) {
        case kHold:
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
            if (action == kSwap) g_shared.swapped ^= 1;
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
        const char* names[] = {"hold", "resume", "restart", "swap", "character select"};
        Log("training net: %s (P%d holds the menu)", names[action - kHold], Owner() + 1);
    }
}

} // namespace

void TrainingNetBegin(int localPlayer, const TrainingOptions& start) {
    g_shared = Shared{};
    g_shared.needTail = kNeedTailTicks;
    g_shared.needs = 1;
    g_local = localPlayer;
    g_lastConfirmedTick = 0;
    g_controllerSeen = -1;
    for (auto& c : g_controlSeen) c = {};
    g_startWas = false;
    g_characterSelect = false;
    {
        std::lock_guard lock(g_outboxMutex);
        g_outbox.clear();
        g_sendingSeq = 0;
        g_loggedSeq = 0;
    }
    const bool set = TrainingSetLive(start);
    TrainingHoldBattle(false);
    TrainingIgnoreGamePauses(true);
    TrainingAiThinkConfirmedOnly(true);
    TrainingAiSetTickNeedsConfirmed(true);
    g_needSeen = true;
    g_active = true;
    if (localPlayer < 0) Log("training net: on, this game watches%s", set ? "" : " (no live options yet)");
    else Log("training net: on, this game is P%d%s", localPlayer + 1, set ? "" : " (no live options yet)");
}

void TrainingNetEnd() {
    if (!g_active.exchange(false)) return;
    TrainingIgnoreGamePauses(false);
    TrainingAiThinkConfirmedOnly(false);
    std::lock_guard lock(g_outboxMutex);
    g_outbox.clear();
    Log("training net: off");
}

bool TrainingNetActive() { return g_active; }

std::vector<TrainingNetRegion> TrainingNetRegions() {
    std::vector<TrainingNetRegion> out;
    if (!g_active) return out;
    out.push_back({"training.net", reinterpret_cast<uint8_t*>(&g_shared), sizeof(g_shared)});
    if (int32_t* live = TrainingLiveOptions()) out.push_back({"training.options", reinterpret_cast<uint8_t*>(live), sizeof(int32_t) * kTrainingOptionCount});
    for (const TrainingDummyRegion& r : TrainingDummyRegions()) out.push_back({r.name, r.ptr, r.size});
    // After a KO, Training's phases pick the next one from the round's
    // result, and the phase after that clears it.
    if (uint8_t* result = FlowRoundResult()) out.push_back({"training.result", result, kRoundResultBytes});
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
    if (TrainingMenuBusy()) raw = 0;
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
    for (PackedInput& p : in->p) p &= ~(kActionMask | kSeqMask);
    if (action && seq && seq != g_shared.lastSeq) {
        g_shared.lastSeq = seq;
        Apply(action, seq);
    }
    // Applying the options also writes outside the snapshot (the training
    // settings, the dummy controller's mode), so it runs once, on the
    // confirmed run.
    if (g_shared.applyPending && TrainingAiTickConfirmed()) {
        g_shared.applyPending = 0;
        TrainingApplyLive();
    }
    // The game's restart resets the round outside the snapshot.
    if (g_shared.restartPending && TrainingAiTickConfirmed()) {
        g_shared.restartPending = 0;
        TrainingRestartBattle();
    }
    if (g_shared.held) in->p[0] = in->p[1] = 0;
    if (g_shared.swapped) std::swap(in->p[0], in->p[1]);
    for (int p = 0; p < kNumPlayers && TrainingAiTickConfirmed(); p++) {
        if (const auto c = TrainingDummyControl(p); c != g_controlSeen[p]) {
            Log("training net: P%d control %d pad %d -> %d pad %d before tick %u", p + 1, g_controlSeen[p].first, g_controlSeen[p].second, c.first, c.second,
                FlowDrivenTicks() + 1);
            g_controlSeen[p] = c;
        }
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

void TrainingNetMenuClosed(const TrainingOptions& before, const TrainingOptions& after, TrainingNetAction action) {
    for (int i = 0; i < kTrainingOptionCount; i++) {
        if (before[i] == after[i] || DummyOption(i)) continue;
        Queue(static_cast<uint8_t>(kSetOptionFirst + i * kValuesPerSlot + std::clamp(after[i], 0, kValuesPerSlot - 1)));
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
    else if (w == "set" && slot >= 0 && slot < kTrainingOptionCount) {
        Queue(static_cast<uint8_t>(kSetOptionFirst + slot * kValuesPerSlot + std::clamp(value, 0, kValuesPerSlot - 1)));
    }
}

} // namespace sfv::mod
