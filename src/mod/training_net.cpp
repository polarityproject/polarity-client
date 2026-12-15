// Online Training: the menu owner's actions in its netplay input (docs/online-training.md).

#include "mod/training_net.h"

#include "core/state.h"

#include "mod/flow.h"
#include "mod/local_input.h"
#include "mod/log.h"
#include "mod/training_extras.h"
#include "mod/training_menu.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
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
    uint8_t needs = 0;        // this tick needs confirmed ticks (NeedsConfirmedTicks)
    uint8_t applyPending = 0; // the live options go to the battle on the next confirmed tick
    uint8_t unused[2] = {};   // the region's bytes are all set, padding included
};

static_assert(sizeof(Shared) % 8 == 0);

Shared g_shared;
std::atomic<bool> g_active{false};
// Whether every player's input for the tick being driven is known.
std::atomic<bool> g_tickConfirmed{true};
// The swap as of the last tick run, for the overlay's thread.
std::atomic<bool> g_swappedShown{false};
std::atomic<int> g_local{0};
bool g_startWas = false;
// The game's Restart Battle shortcut: LS, this player's own setting. The
// game reads it from pads a session clears, so the session sends a restart.
constexpr uint32_t kLsPadKey = 1u << 12;
std::atomic<bool> g_restartShortcut{false};
bool g_lsWas = false;
std::mutex g_outboxMutex;
std::deque<uint8_t> g_outbox;
uint8_t g_sendingSeq = 0;
uint8_t g_loggedSeq = 0; // the log names each action once, replays aside
// Characters applied on a confirmed tick, for the driver (each game once).
std::atomic<bool> g_characterSelect{false};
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
// the held menu (its options and actions), or options or a restart waiting
// for a confirmed tick. With the menu closed a tick has none and runs as in
// versus.
bool NeedsConfirmedTicks() { return g_shared.held || g_shared.restartPending || g_shared.applyPending; }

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
            if (g_tickConfirmed) g_characterSelect = true;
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
    g_swappedShown = false;
    g_local = localPlayer;
    g_lastConfirmedTick = 0;
    g_startWas = false;
    g_lsWas = false;
    g_characterSelect = false;
    {
        std::lock_guard lock(g_outboxMutex);
        g_outbox.clear();
        g_sendingSeq = 0;
        g_loggedSeq = 0;
    }
    const bool set = TrainingSetLive(start);
    TrainingNetReadShortcuts();
    TrainingHoldBattle(false);
    TrainingIgnoreGamePauses(true);
    g_active = true;
    if (localPlayer < 0) Log("training net: on, this game watches%s", set ? "" : " (no live options yet)");
    else Log("training net: on, this game is P%d%s", localPlayer + 1, set ? "" : " (no live options yet)");
}

void TrainingNetEnd() {
    if (!g_active.exchange(false)) return;
    TrainingIgnoreGamePauses(false);
    g_tickConfirmed = true;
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
    // After a KO, Training's phases pick the next one from the round's
    // result, and the phase after that clears it.
    if (uint8_t* result = FlowRoundResult()) out.push_back({"training.result", result, kRoundResultBytes});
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
    const bool ls = (InputGamePadKeys() & kLsPadKey) != 0;
    if (ls && !g_lsWas && owner && g_restartShortcut && !TrainingMenuBusy()) {
        Log("training net: LS restarts the battle (the Restart Battle shortcut)");
        Queue(kRestart);
    }
    g_lsWas = ls;
    const PackedInput sending = Sending(owner);
    if (TrainingMenuBusy()) raw = 0;
    return raw | sending;
}

void TrainingNetTick(FrameInputs* in) {
    if (!g_active) return;
    if (const uint32_t tick = FlowDrivenTicks() + 1; g_tickConfirmed) {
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
    if (g_shared.applyPending && g_tickConfirmed) {
        g_shared.applyPending = 0;
        TrainingApplyLive();
    }
    // The game's restart resets the round outside the snapshot.
    if (g_shared.restartPending && g_tickConfirmed) {
        g_shared.restartPending = 0;
        TrainingRestartBattle();
    }
    if (g_shared.held) in->p[0] = in->p[1] = 0;
    if (g_shared.swapped) std::swap(in->p[0], in->p[1]);
    g_swappedShown = g_shared.swapped != 0;
    g_shared.needs = NeedsConfirmedTicks() ? 1 : 0;
    if (g_shared.needs) g_needSeen = true;
}

bool TrainingNetNeedsConfirmed() { return g_active && g_shared.needs; }

bool TrainingNetTakeNeedSeen() { return g_needSeen.exchange(false); }

void TrainingNetSetTickConfirmed(bool confirmed) { g_tickConfirmed = confirmed; }

void TrainingNetReadShortcuts() {
    TrainingShortcuts s{};
    const bool on = TrainingReadShortcuts(&s) && s[shortcut::kRestart] != 0;
    if (on != g_restartShortcut.exchange(on)) Log("training net: the Restart Battle shortcut (LS) is %s", on ? "on" : "off");
}

bool TrainingNetTakeCharacterSelect() { return g_characterSelect.exchange(false); }

bool TrainingNetOwnsMenu() { return g_active && g_local == Owner(); }

bool TrainingNetSwapped() { return g_active && g_swappedShown; }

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
