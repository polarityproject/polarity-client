// The battle's KAB_CMN_C actors after a Battle Log seek (docs/replays.md).

#include "mod/kab_actors.h"

#include "mod/log.h"
#include "mod/ue4.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace sfv::mod {

namespace {

// The play request call (rva 0xE5F4B0): a request goes to +0x3A0 while
// +0x4A0 is clear, and sets it.
constexpr uint32_t kRequestSite = 0xE5F4B0;
constexpr uint8_t kRequestBytes[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57,
                                     0x48, 0x83, 0xEC, 0x30, 0x80, 0xB9, 0xA0, 0x04, 0x00, 0x00, 0x00};
// The request's copy into the actor (rva 0xE5F420): its time to +0x3A8.
constexpr uint32_t kCopySite = 0xE5F420;
constexpr uint8_t kCopyBytes[] = {0x8B, 0x07, 0x89, 0x83, 0xA0, 0x03, 0x00, 0x00, 0x8B, 0x47, 0x04, 0x89, 0x83,
                                  0xA4, 0x03, 0x00, 0x00, 0x8B, 0x47, 0x08, 0x89, 0x83, 0xA8, 0x03, 0x00, 0x00};
constexpr size_t kAskedTime = 0x3A8, kHasRequest = 0x4A0, kClock = 0x5B0, kActorSize = 0xBC0;
// Its outer, the posable mesh component, holds its animation data from
// +0x720; a dormant actor's is freed (null).
constexpr size_t kAnimData = 0x720, kComponentSize = 0x980;
// A playing actor's clock trails its asked time by a frame; one this close
// follows it.
constexpr float kTolerance = 1.5f / 60;

struct Actor {
    uint8_t* object;
    // Its asked time after the last tick, and whether that tick changed it.
    float asked;
    bool fresh;
};

bool g_ok = false;
uintptr_t g_base = 0;
std::atomic<bool> g_reseek{true};
std::vector<Actor> g_actors;

// Its asked time, or -1 without a request.
float AskedTime(const uint8_t* a) { return a[kHasRequest] ? *reinterpret_cast<const float*>(a + kAskedTime) : -1.0f; }

} // namespace

bool KabActorsInstall(const GameImage& image) {
    g_base = image.base;
    g_ok = std::memcmp(image.At<const uint8_t*>(kRequestSite), kRequestBytes, sizeof(kRequestBytes)) == 0 &&
           std::memcmp(image.At<const uint8_t*>(kCopySite), kCopyBytes, sizeof(kCopyBytes)) == 0;
    if (!g_ok) Log("kab actors: signature mismatch: seeks leave move-summoned characters as they are");
    return g_ok;
}

void KabActorsFind() {
    g_actors.clear();
    if (!g_ok || !ue4::EnsureObjects(g_base)) return;
    ue4::ForEachObject([](const void* object) {
        if (ue4::ObjectName(ue4::ClassOf(object)) != "KAB_CMN_C" || ue4::ObjectName(object).rfind("Default__", 0) == 0) return;
        auto* a = static_cast<uint8_t*>(const_cast<void*>(object));
        if (IsReadable(a, kActorSize)) g_actors.push_back({a, AskedTime(a), false});
    });
    Log("kab actors: %zu in this battle", g_actors.size());
}

void KabActorsTicked() {
    for (Actor& actor : g_actors) {
        if (!IsReadable(actor.object, kActorSize)) continue;
        const float asked = AskedTime(actor.object);
        actor.fresh = asked >= 0 && asked != actor.asked;
        actor.asked = asked;
    }
}

KabStuck KabActorsStuck(int frame) {
    KabStuck out;
    if (!g_ok || !g_reseek) return out;
    for (const Actor& actor : g_actors) {
        const uint8_t* a = actor.object;
        if (!actor.fresh || !IsReadable(a, kActorSize) || ue4::ObjectName(ue4::ClassOf(a)) != "KAB_CMN_C") continue;
        const float asked = AskedTime(a);
        const float clock = *reinterpret_cast<const float*>(a + kClock);
        if (!(asked >= 0)) continue;
        const auto* component = static_cast<const uint8_t*>(ue4::OuterOf(a));
        const bool dormant = IsReadable(component, kComponentSize) &&
                             ue4::ObjectName(ue4::ClassOf(component)) == "KWPosableSkeletalMeshComponent" &&
                             !*reinterpret_cast<void* const*>(component + kAnimData);
        if (!dormant && std::fabs(clock - asked) <= kTolerance) continue;
        const int start = frame - static_cast<int>(std::lround(asked * 60));
        if (out.partStart < 0 || start < out.partStart) out.partStart = start;
        char b[128];
        std::snprintf(b, sizeof(b), "%s%s at %.3f s%s, asked %.3f s", out.text.empty() ? "" : "; ", ue4::ObjectName(a).c_str(), clock,
                      dormant ? " (dormant)" : "", asked);
        out.text += b;
    }
    return out;
}

void KabActorsSetReseek(bool on) {
    g_reseek = on;
    Log("kabreseek: %s", on ? "a seek that leaves a move-summoned character stuck seeks again from before its part" : "off");
}

} // namespace sfv::mod
