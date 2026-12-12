// Input hints: the poller, the hints it sends and the "hints:" counts (input_hints.h).

#include "mod/input_hints.h"

#include "core/input_hints_model.h"
#include "core/key_names.h"
#include "core/transport.h"
#include "mod/lifecycle.h"
#include "mod/local_input.h"
#include "mod/log.h"

#include <algorithm>
#include <atomic>
#include <thread>

namespace sfv::mod {

namespace {

// XInput's own deadzone and trigger threshold. The game's are not known: the
// model check counts and logs the frames where these give other keys.
constexpr int16_t kStickThreshold = 7849;
constexpr uint8_t kTriggerThreshold = 30;
constexpr int kReportUpdates = 600;
constexpr int kMissLogs = 8;
constexpr ULONGLONG kKeyboardReadMs = 2000;
// The poller runs while a fight was noted this recently (HintsNoteFight).
constexpr ULONGLONG kFightHoldMs = 250;
// The keyboard is read while it was used this recently (a key message).
constexpr ULONGLONG kKeyboardHoldMs = 10000;
// Hints go out once the model and the input sent have matched the game this
// many frames in a row.
constexpr int kGateFrames = 30;

// What the poller works from (written by the game thread) and what it found.
struct Shared {
    uint32_t table[kHintsTableKeys] = {};
    bool haveTable = false;
    int vk[kKeyboardSlots] = {};
    HWND window = nullptr;
    uint32_t value = 0;    // the battle value the poller works out, Start and Back left out
    int64_t changedAt = 0; // QPC when it last changed
    bool haveValue = false;
};

SRWLOCK g_lock = SRWLOCK_INIT;
Shared g_shared;
std::atomic<int> g_mode{static_cast<int>(HintsMode::Off)};
// 2 ms: the A/B in the plan found 1 ms no better (more wrong hints) for about
// twice the CPU.
std::atomic<int> g_periodMs{2};
std::atomic<bool> g_hintRollback{true};
// `hints trace on`: a log line per hint sent, per change of the input sent and
// (NetplaySession) per hint received, for timing studies.
std::atomic<bool> g_trace{false};
std::atomic<ULONGLONG> g_fightAt{0};
std::atomic<bool> g_polling{false}; // the poller is past its wait and polling
HANDLE g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
std::atomic<bool> g_running{false};
std::atomic<bool> g_reportAsked{false};
// The poller's costs since the last report.
std::atomic<uint64_t> g_ticks{0};
std::atomic<int64_t> g_busyQpc{0}, g_maxQpc{0};
std::atomic<uint64_t> g_cpu100ns{0};
std::atomic<bool> g_highResTimer{false};

// Where hints go (HintsSetLink). The poller sends under the shared lock.
SRWLOCK g_linkLock = SRWLOCK_INIT;
ITransport* g_link = nullptr;
uint64_t g_linkPeer = 0, g_linkMatch = 0;
std::atomic<uint32_t> g_linkSeq{0};
// The frame the game's next read is stored at (-1: no session), the last
// input handed to GekkoNet, and the frames in a row the gate has held.
// The frame moves on once per GekkoNet update, at the game's pad read
// (HintsNotePadRead): a change seen after that read goes into the next one.
// Moving it only after the input update returned labelled changes seen in
// between a frame early (wrong hints).
std::atomic<int> g_target{-1};
bool g_targetMoved = false; // since the last HintsNoteSent (game thread)
std::atomic<uint32_t> g_lastSent{0};
std::atomic<int> g_gateRun{0};
std::atomic<uint64_t> g_hintsSent{0}, g_hintsSentTotal{0};

int64_t Qpc() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

double QpcMs(int64_t ticks) {
    static const double perMs = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart) / 1000.0;
    }();
    return static_cast<double>(ticks) / perMs;
}

uint32_t KeysOfPad(const XINPUT_GAMEPAD& g) {
    const HintsPadSample s{g.wButtons, g.bLeftTrigger, g.bRightTrigger, g.sThumbLX, g.sThumbLY};
    return HintsPadKeysOfXInput(s, kStickThreshold, kTriggerThreshold);
}

uint32_t KeyboardKeys(const int vk[kKeyboardSlots]) {
    uint32_t keys = 0;
    for (int slot = 0; slot < kKeyboardSlots; slot++) {
        if (vk[slot] && (GetAsyncKeyState(vk[slot]) & 0x8000)) keys |= PadKeyOfSlot(slot);
    }
    return keys;
}

HintsMode Mode() { return static_cast<HintsMode>(g_mode.load()); }

bool PollerWanted() {
    const HintsMode mode = Mode();
    return mode == HintsMode::Always || (mode == HintsMode::Fights && GetTickCount64() - g_fightAt < kFightHoldMs);
}

uint64_t ThreadCpu100ns() {
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0;
    auto value = [](const FILETIME& f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    return value(kernel) + value(user);
}

// Sends the poller's value as a hint for the game's next read, when it
// differs from what the peer would predict without it.
// `target` is the frame taken before the poll: a pad read between the two
// may have seen the change.
void HintsSend(uint32_t value, int target) {
    static int lastTarget = -1;
    static uint32_t lastHint = 0;
    if (target < 0 || g_gateRun < kGateFrames) return;
    const uint32_t sent = g_lastSent;
    const uint32_t hint = value | (sent & kHintsStartBack);
    if (hint == (target == lastTarget ? lastHint : sent)) return;
    AcquireSRWLockShared(&g_linkLock);
    if (g_link) {
        HintsPacket packet;
        packet.matchId = g_linkMatch;
        packet.seq = ++g_linkSeq;
        packet.frame = target;
        packet.input = hint;
        const auto bytes = HintsEncode(packet);
        g_link->Send(g_linkPeer, bytes.data(), bytes.size());
        if (g_trace) Log("hints: trace sent frame %d value %04X", target, hint);
        g_hintsSent++;
        g_hintsSentTotal++;
    }
    ReleaseSRWLockShared(&g_linkLock);
    lastTarget = target;
    lastHint = hint;
}

// One poll: pad 0's XInput pad and, while the game's window is in front, the
// keyboard, through the live table.
void HintsPollOnce() {
    uint32_t table[kHintsTableKeys];
    int vk[kKeyboardSlots];
    HWND window;
    {
        AcquireSRWLockShared(&g_lock);
        const bool have = g_shared.haveTable;
        std::copy(std::begin(g_shared.table), std::end(g_shared.table), table);
        std::copy(std::begin(g_shared.vk), std::end(g_shared.vk), vk);
        window = g_shared.window;
        ReleaseSRWLockShared(&g_lock);
        if (!have) return;
    }
    const int target = g_target;
    uint32_t keys = 0;
    XINPUT_STATE state{};
    if (InputPeekState(0, &state) == ERROR_SUCCESS) keys |= KeysOfPad(state.Gamepad);
    const bool keyboardUsed = GetTickCount64() - InputKeyboardUsedAt() < kKeyboardHoldMs;
    if (keyboardUsed && window && InputRealForegroundWindow() == window) keys |= KeyboardKeys(vk);
    const uint32_t value = HintsBattleOf(keys & ~kHintsStartBack, table) & ~kHintsStartBack;
    const int64_t now = Qpc();
    AcquireSRWLockExclusive(&g_lock);
    if (!g_shared.haveValue || g_shared.value != value) {
        g_shared.value = value;
        g_shared.changedAt = now;
        g_shared.haveValue = true;
    }
    ReleaseSRWLockExclusive(&g_lock);
    HintsSend(value, target);
}

void HintsPoller() {
    ThreadGuard running;
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    g_highResTimer = timer != nullptr;
    Log("hints: poller started (%s)", timer ? "high-resolution timer" : "Sleep");
    const uint64_t cpuStart = ThreadCpu100ns();
    uint64_t sinceCpu = 0;
    while (Mode() != HintsMode::Off && !Stopping()) {
        if (!PollerWanted()) {
            if (g_polling.exchange(false)) {
                AcquireSRWLockExclusive(&g_lock);
                g_shared.haveValue = false;
                ReleaseSRWLockExclusive(&g_lock);
            }
            WaitForSingleObject(g_wake, 250);
            g_cpu100ns = ThreadCpu100ns() - cpuStart;
            continue;
        }
        g_polling = true;
        const int periodMs = g_periodMs;
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -10000LL * periodMs;
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, 100);
        } else {
            Sleep(periodMs);
        }
        const int64_t start = Qpc();
        HintsPollOnce();
        const int64_t busy = Qpc() - start;
        g_ticks++;
        g_busyQpc += busy;
        int64_t max = g_maxQpc;
        while (busy > max && !g_maxQpc.compare_exchange_weak(max, busy)) {}
        if (++sinceCpu >= 250) {
            sinceCpu = 0;
            g_cpu100ns = ThreadCpu100ns() - cpuStart;
        }
    }
    if (timer) CloseHandle(timer);
    g_polling = false;
    AcquireSRWLockExclusive(&g_lock);
    g_shared.haveValue = false;
    ReleaseSRWLockExclusive(&g_lock);
    Log("hints: poller stopped");
    g_running = false;
}

// The game thread's counts since the last report.
struct Counts {
    int updates = 0, screenUpdates = 0, idleUpdates = 0;
    int tableMatch = 0, tableMiss = 0;
    int padMatch = 0, padMiss = 0; // pad 0's XInput pad and the keyboard
    int allMatch = 0, allMiss = 0; // every XInput pad and the keyboard
    int changes = 0, unseen = 0;
    int gateClosed = 0, sentMiss = 0; // frames without hints; inputs sent that were not the game's read
    int movedAtRead = 0;              // updates whose hint frame moved at the pad read
    int padReads = 0;                 // the game's pad 0 reads
    HintsLeads leads;
    int64_t since = 0;
    uint64_t cpuAt = 0;
};

Counts g_counts;
int g_tableMissLogs = 0, g_padMissLogs = 0, g_unseenLogs = 0, g_sentMissLogs = 0;
uint32_t g_lastBattle = 0; // the game's last read (+0x14), Start and Back left out

void HintsLogReport() {
    Counts& c = g_counts;
    const int64_t now = Qpc();
    const double wallMs = c.since ? QpcMs(now - c.since) : 0;
    const uint64_t ticks = g_ticks.exchange(0);
    const double busyMs = QpcMs(g_busyQpc.exchange(0));
    const double maxMs = QpcMs(g_maxQpc.exchange(0));
    const uint64_t cpu = g_cpu100ns;
    const double cpuMs = (cpu - std::min(cpu, c.cpuAt)) / 10000.0;
    static const char* const kModes[] = {"off", "fights", "always"};
    Log("hints: %d updates (%d with a Polarity screen open, %d with the poller waiting) in %.1f s; %s, every %d ms; "
        "poller %llu ticks (%.0f a second, %s), %.1f us a tick, max %.0f us, CPU %.2f%% of a core",
        c.updates, c.screenUpdates, c.idleUpdates, wallMs / 1000.0, kModes[g_mode.load()], g_periodMs.load(), ticks,
        wallMs > 0 ? ticks * 1000.0 / wallMs : 0.0, g_highResTimer ? "timer" : "sleep",
        ticks ? busyMs * 1000.0 / ticks : 0.0, maxMs * 1000.0,
        wallMs > 0 ? cpuMs * 100.0 / wallMs : 0.0);
    Log("hints: %d changes read by the game: %d seen earlier by the poller (lead median %.2f ms, p90 %.2f, max %.1f), "
        "%d not seen; model: table %d of %d, pad 0 + keyboard %d of %d, all pads + keyboard %d of %d",
        c.changes, c.leads.Count(), c.leads.Percentile(0.5), c.leads.Percentile(0.9), c.leads.Max(), c.unseen,
        c.tableMatch, c.tableMatch + c.tableMiss, c.padMatch, c.padMatch + c.padMiss, c.allMatch,
        c.allMatch + c.allMiss);
    Log("hints: %llu hints sent; %d polled updates without hints (model or input not matched yet), %d inputs sent "
        "that were not the game's read; the hint frame moved at the pad read in %d of %d updates (%d pad reads)",
        static_cast<unsigned long long>(g_hintsSent.exchange(0)), c.gateClosed, c.sentMiss, c.movedAtRead, c.updates,
        c.padReads);
    c = Counts{};
    c.since = now;
    c.cpuAt = cpu;
}

// Whether the model gave the game's read this update: the table and pad 0
// with the keyboard.
bool HintsCheckModel(const HintsFrameRead& read, uint32_t battle, const int vk[kKeyboardSlots]) {
    Counts& c = g_counts;
    const uint32_t keys = read.padKeys & ~kHintsStartBack;
    const uint32_t viaTable = HintsBattleOf(keys, read.table) & ~kHintsStartBack;
    if (viaTable == battle) {
        c.tableMatch++;
    } else {
        c.tableMiss++;
        if (g_tableMissLogs++ < kMissLogs) Log("hints: table miss: keys %04X give %04X, the game read %04X", keys, viaTable, battle);
    }
    const uint32_t keyboard = KeyboardKeys(vk);
    uint32_t pad0 = keyboard, all = keyboard;
    XINPUT_GAMEPAD first{};
    for (DWORD user = 0; user < XUSER_MAX_COUNT; user++) {
        XINPUT_GAMEPAD g;
        if (!InputLastRead(user, &g)) continue;
        if (user == 0) {
            first = g;
            pad0 |= KeysOfPad(g);
        }
        all |= KeysOfPad(g);
    }
    pad0 &= ~kHintsStartBack;
    all &= ~kHintsStartBack;
    (pad0 == keys ? c.padMatch : c.padMiss)++;
    (all == keys ? c.allMatch : c.allMiss)++;
    if (pad0 != keys && g_padMissLogs++ < kMissLogs) {
        Log("hints: pad miss: the game's keys %04X, pad 0 + keyboard %04X (all pads %04X); pad 0 buttons %04X stick %d %d "
            "triggers %u %u, keyboard %04X",
            keys, pad0, all, first.wButtons, first.sThumbLX, first.sThumbLY, first.bLeftTrigger, first.bRightTrigger,
            keyboard);
    }
    return viaTable == battle && pad0 == keys;
}

} // namespace

void HintsSetMode(HintsMode mode) {
    static const char* const kModes[] = {"off", "in netplay fights", "always"};
    g_mode = static_cast<int>(mode);
    SetEvent(g_wake);
    if (mode != HintsMode::Off && !g_running.exchange(true)) std::thread(HintsPoller).detach();
    Log("hints: measuring %s", kModes[static_cast<int>(mode)]);
}

bool HintsEnabled() { return Mode() != HintsMode::Off; }

void HintsSetPeriod(int ms) {
    g_periodMs = std::clamp(ms, 1, 16);
    Log("hints: the poller polls every %d ms", g_periodMs.load());
}

void HintsSetRollback(bool on) {
    g_hintRollback = on;
    Log("hints: a peer's hint that contradicts frames already run %s", on ? "rolls back at once" : "waits for the input");
}

bool HintsRollback() { return g_hintRollback; }

void HintsSetTrace(bool on) {
    g_trace = on;
    Log("hints: trace %s", on ? "on" : "off");
}

bool HintsTrace() { return g_trace; }

void HintsNoteFight() {
    if (Mode() != HintsMode::Fights) return;
    g_fightAt = GetTickCount64();
    if (!g_polling) SetEvent(g_wake);
}

void HintsRequestReport() { g_reportAsked = true; }

HintsMode HintsCurrentMode() { return Mode(); }

int HintsPeriod() { return g_periodMs; }

uint64_t HintsSentTotal() { return g_hintsSentTotal; }

void HintsSetLink(ITransport* channel, uint64_t peer, uint64_t matchId) {
    AcquireSRWLockExclusive(&g_linkLock);
    g_link = channel;
    g_linkPeer = peer;
    g_linkMatch = matchId;
    g_linkSeq = 0;
    ReleaseSRWLockExclusive(&g_linkLock);
    g_target = -1;
    g_gateRun = 0;
}

void HintsNotePadRead() {
    if (!HintsEnabled()) return;
    g_counts.padReads++;
    if (g_targetMoved) return;
    g_targetMoved = true;
    if (g_target >= 0) g_target++;
    g_counts.movedAtRead++;
}

void HintsNoteSent(int nextFrame, uint32_t input) {
    if (!HintsEnabled()) return;
    if (g_trace && input != g_lastSent) Log("hints: trace input frame %d value %04X", nextFrame - 1, input);
    g_lastSent = input;
    g_target = nextFrame;
    g_targetMoved = false;
    if (!g_polling || (input & ~kHintsStartBack) == g_lastBattle) return;
    g_gateRun = 0;
    g_counts.sentMiss++;
    if (g_sentMissLogs++ < kMissLogs) {
        Log("hints: the input sent (%04X) is not the game's read (%04X)", input & ~kHintsStartBack, g_lastBattle);
    }
}

void HintsNoteFrame(const HintsFrameRead& read) {
    if (!HintsEnabled() || !read.table) return;
    static ULONGLONG keyboardAt = 0;
    static int vk[kKeyboardSlots] = {};
    if (!keyboardAt || GetTickCount64() - keyboardAt > kKeyboardReadMs) {
        keyboardAt = GetTickCount64();
        InputReadKeyboardAssign(vk, nullptr);
    }
    const int64_t now = Qpc();
    uint32_t pollerValue = 0;
    int64_t changedAt = 0;
    bool havePoller = false;
    AcquireSRWLockExclusive(&g_lock);
    std::copy(read.table, read.table + kHintsTableKeys, g_shared.table);
    g_shared.haveTable = true;
    std::copy(std::begin(vk), std::end(vk), g_shared.vk);
    g_shared.window = InputGameWindow();
    pollerValue = g_shared.value;
    changedAt = g_shared.changedAt;
    havePoller = g_shared.haveValue;
    ReleaseSRWLockExclusive(&g_lock);

    Counts& c = g_counts;
    if (!c.since) c.since = now;
    static uint32_t previous = 0;
    static bool havePrevious = false;
    const uint32_t battle = read.battle & ~kHintsStartBack;
    g_lastBattle = battle;
    // Without a pad read in the update (no pad 0), the frame moves on here.
    if (!g_targetMoved) {
        g_targetMoved = true;
        if (g_target >= 0) g_target++;
    }
    c.updates++;
    if (!g_polling) {
        c.idleUpdates++;
        havePrevious = false;
        g_gateRun = 0;
    } else if (read.screenInput) {
        c.screenUpdates++;
        havePrevious = false;
        g_gateRun = 0;
    } else {
        g_gateRun = HintsCheckModel(read, battle, vk) ? std::min(g_gateRun + 1, kGateFrames) : 0;
        if (g_gateRun < kGateFrames) c.gateClosed++;
        if (havePrevious && battle != previous) {
            c.changes++;
            if (havePoller && pollerValue == battle) {
                c.leads.Add(QpcMs(now - changedAt));
            } else {
                c.unseen++;
                if (g_unseenLogs++ < kMissLogs) {
                    Log("hints: not seen: the game read %04X (was %04X), the poller had %04X", battle, previous,
                        pollerValue);
                }
            }
        }
        previous = battle;
        havePrevious = true;
    }
    if (g_reportAsked.exchange(false)) {
        HintsLogReport();
    } else if (c.updates >= kReportUpdates) {
        // Outside fights the poller waits: nothing to report.
        if (c.idleUpdates < c.updates) {
            HintsLogReport();
        } else {
            const uint64_t cpu = g_cpu100ns;
            c = Counts{};
            c.since = now;
            c.cpuAt = cpu;
        }
    }
}

} // namespace sfv::mod
