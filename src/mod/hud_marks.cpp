// The battle HUD's round-win marks across Battle Log loads (docs/replays.md).

#include "mod/hud_marks.h"

#include "mod/log.h"
#include "mod/sfv_offsets.h"

#include <MinHook.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace sfv::mod {

namespace {

constexpr game::CodeSite kFrameUpdate{
    "cockpit frame update", 0x403220, {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x70, 0x18, 0x48, 0x89, 0x78, 0x20, 0x55, 0x41, 0x54, 0x41, 0x55}};
constexpr game::CodeSite kGotoAndStop{
    "HUD element GotoAndStop", 0x2FA2A0, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x89, 0x91, 0x88, 0x00, 0x00, 0x00, 0xE8}};
// The frame update's mark step: key side * 100 + count + 10, the count at
// +0x200 + side * 0x18, the type stored at +0x1F0 + side * 0x18 + count * 4.
constexpr uint32_t kMarkKeyRva = 0x403280;
constexpr uint8_t kMarkKeyBytes[] = {0x4F, 0x8D, 0x24, 0x76, 0x45, 0x6B, 0xF5, 0x64, 0x48, 0x8D, 0x55, 0x60, 0x46, 0x03, 0xB4, 0xE7,
                                     0x00, 0x02, 0x00, 0x00, 0x48, 0x8D, 0x8F, 0x18, 0x01, 0x00, 0x00, 0x45, 0x8D, 0x46, 0x0A};
constexpr uint32_t kMarkStoreRva = 0x40331D;
constexpr uint8_t kMarkStoreBytes[] = {0x4A, 0x8D, 0x04, 0xE7, 0x48, 0x8B, 0x88, 0x00, 0x02, 0x00, 0x00, 0x48, 0x83, 0xF9, 0x03, 0x73,
                                       0x0E, 0x89, 0xB4, 0x88, 0xF0, 0x01, 0x00, 0x00, 0x48, 0xFF, 0x80, 0x00, 0x02, 0x00, 0x00};
constexpr uint32_t kCockpitVtable = 0x2C63BB8, kElementVtable = 0x2C4E598;
constexpr size_t kMarksOff = 0x1E0, kElementsOff = 0x118, kElementCountOff = 0x120, kElementStride = 0x20, kElementPtrOff = 8;
// Within HudMarks::raw: each side's mark types (int[3]) and count (uint64).
constexpr size_t kTypesOff = 0x10, kCountOff = 0x20, kSideStride = 0x18;
constexpr int kSides = 2, kMarksPerSide = 3, kSideKeys = 100, kMarkKey = 10, kMarkPlayKey = 7, kEmptyFrame = 1;

using UpdateFn = void (*)(void* cockpit);
using GotoFn = void (*)(void* element, int frame);

UpdateFn g_origUpdate = nullptr;
GotoFn g_gotoAndStop = nullptr;
uintptr_t g_base = 0;
std::atomic<void*> g_cockpit{nullptr};

void UpdateDetour(void* cockpit) {
    if (*static_cast<const uintptr_t*>(cockpit) == g_base + kCockpitVtable) g_cockpit = cockpit;
    g_origUpdate(cockpit);
}

uint8_t* Cockpit() {
    auto* c = static_cast<uint8_t*>(g_cockpit.load());
    if (!c || !IsReadable(c, kMarksOff + sizeof(HudMarks::raw)) || *reinterpret_cast<const uintptr_t*>(c) != g_base + kCockpitVtable) {
        return nullptr;
    }
    return c;
}

void* Element(const uint8_t* cockpit, int key) {
    const auto* entries = *reinterpret_cast<const uint8_t* const*>(cockpit + kElementsOff);
    const int count = *reinterpret_cast<const int32_t*>(cockpit + kElementCountOff);
    if (!entries || count <= 0 || !IsReadable(entries, static_cast<size_t>(count) * kElementStride)) return nullptr;
    for (int i = 0; i < count; i++) {
        const uint8_t* e = entries + static_cast<size_t>(i) * kElementStride;
        if (*reinterpret_cast<const int32_t*>(e) != key) continue;
        void* element = *reinterpret_cast<void* const*>(e + kElementPtrOff);
        if (IsReadable(element, sizeof(uintptr_t)) && *static_cast<const uintptr_t*>(element) == g_base + kElementVtable) return element;
    }
    return nullptr;
}

// The frame a mark shows: its type once won, else the empty frame.
int MarkFrame(const HudMarks& m, int side, int mark) {
    const uint8_t* s = m.raw.data() + side * kSideStride;
    uint64_t count = 0;
    std::memcpy(&count, s + kCountOff, sizeof(count));
    if (static_cast<uint64_t>(mark) >= count) return kEmptyFrame;
    int type = 0;
    std::memcpy(&type, s + kTypesOff + mark * sizeof(int), sizeof(type));
    return type;
}

} // namespace

bool HudMarksInstall(const GameImage& image) {
    g_base = image.base;
    void* update = image.At<void*>(kFrameUpdate.rva);
    const bool ok = std::memcmp(update, kFrameUpdate.bytes, sizeof(kFrameUpdate.bytes)) == 0 &&
                    std::memcmp(image.At<const void*>(kGotoAndStop.rva), kGotoAndStop.bytes, sizeof(kGotoAndStop.bytes)) == 0 &&
                    std::memcmp(image.At<const void*>(kMarkKeyRva), kMarkKeyBytes, sizeof(kMarkKeyBytes)) == 0 &&
                    std::memcmp(image.At<const void*>(kMarkStoreRva), kMarkStoreBytes, sizeof(kMarkStoreBytes)) == 0;
    if (!ok) {
        Log("hud marks: signature mismatch: loads leave the round-win marks as they are");
        return false;
    }
    if (MH_CreateHook(update, reinterpret_cast<void*>(&UpdateDetour), reinterpret_cast<void**>(&g_origUpdate)) != MH_OK ||
        MH_EnableHook(update) != MH_OK) {
        Log("hud marks: hook failed: loads leave the round-win marks as they are");
        return false;
    }
    g_gotoAndStop = image.At<GotoFn>(kGotoAndStop.rva);
    return true;
}

void HudMarksForget() { g_cockpit = nullptr; }

HudMarks HudMarksSave() {
    HudMarks m;
    if (const uint8_t* c = Cockpit()) {
        std::memcpy(m.raw.data(), c + kMarksOff, m.raw.size());
        m.valid = true;
    }
    return m;
}

void HudMarksRestore(const HudMarks& saved) {
    uint8_t* c = Cockpit();
    if (!saved.valid || !c || !g_gotoAndStop) return;
    const HudMarks now = HudMarksSave();
    std::string redrawn;
    for (int side = 0; side < kSides; side++) {
        for (int mark = 0; mark < kMarksPerSide; mark++) {
            const int want = MarkFrame(saved, side, mark), had = MarkFrame(now, side, mark);
            if (want == had) continue;
            if (void* e = Element(c, side * kSideKeys + kMarkKey + mark)) g_gotoAndStop(e, want);
            if (void* e = Element(c, side * kSideKeys + kMarkPlayKey + mark)) g_gotoAndStop(e, kEmptyFrame);
            char b[48];
            std::snprintf(b, sizeof(b), "%sP%d mark %d %d to %d", redrawn.empty() ? "" : ", ", side + 1, mark + 1, had, want);
            redrawn += b;
        }
    }
    std::memcpy(c + kMarksOff, saved.raw.data(), saved.raw.size());
    if (!redrawn.empty()) Log("hud marks: %s", redrawn.c_str());
}

} // namespace sfv::mod
