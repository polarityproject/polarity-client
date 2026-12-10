// The fighters' CPU parts (training_ai.h).

#include "mod/training_ai.h"

#include "mod/log.h"
#include "mod/sfv_offsets.h"

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

namespace sfv::mod {

namespace {

constexpr game::CodeSite kAiPartCtor{
    "CPU part constructor", 0x316A50, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48}};
constexpr game::CodeSite kAiPartDtor{
    "CPU part destructor", 0x318620, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41}};
// The part's per-tick task (registered by its vtable[11], rva 0x335140): it
// runs the think (0x33A880).
constexpr game::CodeSite kAiPartTask{
    "CPU part task", 0x32D9D0, {0x40, 0x57, 0x48, 0x83, 0xEC, 0x30, 0xF6, 0x81, 0xDC, 0x04, 0x00, 0x00, 0x10, 0x48, 0x89, 0x74}};
constexpr uint32_t kAiPartVtable = 0x2C4F758;
constexpr size_t kAiPartSize = 0x770;
// What the CPU changes as it plays: from its state fields to the end. The
// part's head (vtables, owners, its random stream) stays out.
constexpr size_t kAiStateAt = 0x120;
constexpr size_t kMostParts = 8;
// The part's think timer (floats and frame counts), a small object outside
// the game's rollback state.
constexpr size_t kTimerAt = 0x100;
constexpr uint32_t kTimerVtable = 0x2C4F8D0;
constexpr size_t kTimerFieldsAt = 0x18, kTimerFieldsSize = 0x10;

using CtorFn = uint8_t* (*)(uint8_t*);
using DtorFn = void (*)(uint8_t*);
using TaskFn = void (*)(uint8_t*);

uintptr_t g_base = 0;
CtorFn g_origCtor = nullptr;
DtorFn g_origDtor = nullptr;
TaskFn g_origTask = nullptr;
std::atomic<bool> g_confirmedOnly{false};
std::atomic<bool> g_tickConfirmed{true};
std::atomic<bool> g_tickNeedsConfirmed{true};
std::atomic<uint32_t> g_skipped{0};
std::mutex g_mutex;
std::vector<uint8_t*> g_parts;

bool IsPart(const uint8_t* p) {
    return IsReadable(p, kAiPartSize) && *reinterpret_cast<const uintptr_t*>(p) == g_base + kAiPartVtable;
}

// The object a part's pointer at `at` names, when it is of the class `vtable`.
uint8_t* Owned(const uint8_t* part, size_t at, uint32_t vtable, size_t end) {
    auto* p = *reinterpret_cast<uint8_t* const*>(part + at);
    return IsReadable(p, end) && *reinterpret_cast<const uintptr_t*>(p) == g_base + vtable ? p : nullptr;
}

uint8_t* CtorDetour(uint8_t* part) {
    uint8_t* r = g_origCtor(part);
    std::lock_guard lock(g_mutex);
    std::erase_if(g_parts, [part](uint8_t* p) { return p == part || !IsPart(p); });
    if (g_parts.size() < kMostParts) g_parts.push_back(part);
    return r;
}

void DtorDetour(uint8_t* part) {
    {
        std::lock_guard lock(g_mutex);
        std::erase(g_parts, part);
    }
    g_origDtor(part);
}

void TaskDetour(uint8_t* part) {
    if (TrainingAiSkipsTick()) {
        g_skipped++;
        return;
    }
    g_origTask(part);
}

bool Hook(const GameImage& image, const game::CodeSite& site, void* detour, void** original) {
    void* target = image.At<void*>(site.rva);
    if (std::memcmp(target, site.bytes, sizeof(site.bytes)) != 0) {
        Log("training ai: signature mismatch at %s", site.name);
        return false;
    }
    return MH_CreateHook(target, detour, original) == MH_OK && MH_EnableHook(target) == MH_OK;
}

} // namespace

bool TrainingAiInstall(const GameImage& image) {
    g_base = image.base;
    if (!Hook(image, kAiPartDtor, reinterpret_cast<void*>(&DtorDetour), reinterpret_cast<void**>(&g_origDtor)) ||
        !Hook(image, kAiPartCtor, reinterpret_cast<void*>(&CtorDetour), reinterpret_cast<void**>(&g_origCtor)) ||
        !Hook(image, kAiPartTask, reinterpret_cast<void*>(&TaskDetour), reinterpret_cast<void**>(&g_origTask))) {
        Log("training ai: hook failed: the CPU stays out of online Training's rollback state");
        return false;
    }
    return true;
}

void TrainingAiThinkConfirmedOnly(bool on) {
    if (g_confirmedOnly.exchange(on) == on) return;
    Log("training ai: the CPU thinks %s (%u unconfirmed ticks skipped)", on ? "on confirmed ticks only" : "on every tick",
        g_skipped.exchange(0));
}

void TrainingAiSetTickConfirmed(bool confirmed) { g_tickConfirmed = confirmed; }

bool TrainingAiTickConfirmed() { return g_tickConfirmed; }

void TrainingAiSetTickNeedsConfirmed(bool needs) { g_tickNeedsConfirmed = needs; }

bool TrainingAiSkipsTick() { return g_confirmedOnly && g_tickNeedsConfirmed && !g_tickConfirmed; }

std::vector<uint8_t*> TrainingAiParts() {
    std::lock_guard lock(g_mutex);
    std::vector<uint8_t*> live;
    for (uint8_t* p : g_parts) {
        if (IsPart(p)) live.push_back(p);
    }
    return live;
}

std::vector<TrainingAiRegion> TrainingAiRegions() {
    std::vector<TrainingAiRegion> out;
    for (uint8_t* p : TrainingAiParts()) {
        out.push_back({p + kAiStateAt, kAiPartSize - kAiStateAt, false});
        if (uint8_t* t = Owned(p, kTimerAt, kTimerVtable, kTimerFieldsAt + kTimerFieldsSize)) out.push_back({t + kTimerFieldsAt, kTimerFieldsSize, true});
    }
    return out;
}

void TrainingAiLog(int qwords) {
    const std::vector<uint8_t*> parts = TrainingAiParts();
    Log("training ai: %zu parts", parts.size());
    for (uint8_t* p : parts) {
        Log("training ai: part at %p", static_cast<void*>(p));
        const int n = std::clamp(qwords, 0, static_cast<int>(kAiPartSize / 8));
        for (int i = 0; i < n; i++) {
            const uint64_t v = reinterpret_cast<const uint64_t*>(p)[i];
            Log("training ai:   +%03X %016llX", i * 8, static_cast<unsigned long long>(v));
        }
    }
}

} // namespace sfv::mod
