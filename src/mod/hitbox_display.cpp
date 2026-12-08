// The hitbox display: the actors' box lists drawn through the game's camera (docs/hitbox-display.md).

#include "mod/hitbox_display.h"

#include "mod/battle_actors.h"
#include "mod/config.h"
#include "mod/flow.h"
#include "mod/image.h"
#include "mod/log.h"
#include "mod/replay_driver.h"
#include "mod/sfv_game.h"
#include "mod/ue4.h"

#include <imgui.h>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>

namespace sfv::mod {

namespace {

using namespace actor;

constexpr size_t kCameraManager = 0x390, kPov = 0x370, kPovAspect = 0x28, kLocalPlayer = 0x360;
constexpr size_t kBattleCameraRegionSize = 528, kBattleCameraRegionAt = 0x100, kBattleCameraPartVtableAt = 0x18;
constexpr uint32_t kBattleCameraPartVtable = 0x2C4F4A0;
constexpr size_t kBattleControllers[] = {0x198, 0x1C0};
// Controller.Pawn, Actor.RootComponent, SceneComponent.RelativeLocation (their reflected offsets).
constexpr size_t kControllerPawn = 0x308, kActorRoot = 0x168, kRootLocation = 0x128;
constexpr float kUnit = 100.0f, kSameSpacing = 0.5f;
constexpr size_t kBoxX = 0, kBoxY = 4, kBoxW = 12, kBoxH = 16;
constexpr ULONGLONG kStaleMs = 250;
constexpr ULONGLONG kPausedMs = 150;

uintptr_t g_base = 0;
std::atomic<int> g_training{-1}, g_replays{-1};
std::atomic<bool> g_forced{false};
std::atomic<int> g_log{0};

std::mutex g_mutex;
std::vector<WorldBox> g_boxes;
// Where battle x = 0 on the floor is in the world (Unreal units). Stages put
// the fight off the world's origin: CHN at x = 30, TRN at 0.
float g_origin[3] = {};
std::atomic<ULONGLONG> g_collectedAt{0};
std::atomic<const uint8_t*> g_camera{nullptr};
std::atomic<uintptr_t> g_cameraVtable{0};
constexpr int kNoLayout = -1;
int g_cameraLayout = kNoLayout;
// Game thread: the battle's two player controllers, and whether the origin is known for this battle.
const uint8_t* g_controllers[2] = {};
bool g_originKnown = false;

template <class T>
T At(const uint8_t* p, size_t offset) {
    T v;
    std::memcpy(&v, p + offset, sizeof(T));
    return v;
}

bool ClassNamed(const void* object, const char* part) {
    return object && IsReadable(object, 0x30) && ue4::ObjectName(ue4::ClassOf(object)).find(part) != std::string::npos;
}

const uint8_t* ManagerOf(const uint8_t* controller) {
    if (!ClassNamed(controller, "PlayerController") || !IsReadable(controller + kCameraManager, 8) || !At<const void*>(controller, kLocalPlayer)) {
        return nullptr;
    }
    const auto* manager = At<const uint8_t*>(controller, kCameraManager);
    return ClassNamed(manager, "CameraManager") ? manager : nullptr;
}

// The camera manager of the controller with a local player; the battle's two
// controllers (g_controllers) when the battle camera leads to them.
const uint8_t* FindCameraManager(SfvGame& game) {
    g_controllers[0] = g_controllers[1] = nullptr;
    if (!ue4::EnsureObjects(g_base)) return nullptr;
    for (const StateRegion& r : game.Regions()) {
        if (r.size != kBattleCameraRegionSize || !IsReadable(r.ptr - kBattleCameraRegionAt, 0x200)) continue;
        if (At<uintptr_t>(r.ptr - kBattleCameraPartVtableAt, 0) != g_base + kBattleCameraPartVtable) continue;
        const uint8_t* manager = nullptr;
        for (size_t i = 0; i < std::size(kBattleControllers); i++) {
            const auto* controller = At<const uint8_t*>(r.ptr - kBattleCameraRegionAt, kBattleControllers[i]);
            if (ClassNamed(controller, "Controller")) g_controllers[i] = controller;
            if (!manager) manager = ManagerOf(controller);
        }
        if (manager) return manager;
    }
    const uint8_t* found = nullptr;
    ue4::ForEachObject([&](const void* object) {
        if (!found) found = ManagerOf(static_cast<const uint8_t*>(object));
    });
    Log("hitboxes: camera found by the object walk");
    return found;
}

// A controller's pawn's location (its root component's), in Unreal units.
bool PawnLocation(const uint8_t* controller, float out[3]) {
    const auto* pawn = controller && IsReadable(controller + kControllerPawn, 8) ? At<const uint8_t*>(controller, kControllerPawn) : nullptr;
    const auto* root = ClassNamed(pawn, "Pawn") && IsReadable(pawn + kActorRoot, 8) ? At<const uint8_t*>(pawn, kActorRoot) : nullptr;
    if (!root || !IsReadable(root + kRootLocation, sizeof(float) * 3)) return false;
    std::memcpy(out, root + kRootLocation, sizeof(float) * 3);
    return true;
}

// The origin from the fighters' pawns: their middle less the fighters' middle.
// A pawn follows its fighter a frame late while it moves, so only a frame where
// both stand on the floor as far apart as the fighters counts.
void LearnOrigin(const float fighters[2][2]) {
    float a[3], b[3];
    if (fighters[0][1] != 0 || fighters[1][1] != 0) return;
    const bool pawns = PawnLocation(g_controllers[0], a) && PawnLocation(g_controllers[1], b);
    if (!pawns || std::fabs(std::fabs(a[0] - b[0]) - std::fabs(fighters[0][0] - fighters[1][0]) * kUnit) > kSameSpacing) {
        if (g_log > 0) {
            Log("hitboxes: no origin yet: controllers %s / %s, pawns %s (%.1f %.1f)", g_controllers[0] ? ue4::Describe(g_controllers[0]).c_str() : "none",
                g_controllers[1] ? ue4::Describe(g_controllers[1]).c_str() : "none", pawns ? "placed" : "missing", pawns ? a[0] : 0, pawns ? b[0] : 0);
        }
        return;
    }
    const float origin[3] = {(a[0] + b[0] - (fighters[0][0] + fighters[1][0]) * kUnit) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2};
    {
        std::lock_guard lock(g_mutex);
        std::memcpy(g_origin, origin, sizeof(origin));
    }
    g_originKnown = true;
    Log("hitboxes: the battle's origin at %.1f %.1f %.1f", origin[0], origin[1], origin[2]);
}

bool Wanted() {
    if (g_forced) return true;
    const ReplayView v = ReplayViewNow();
    if (v.active) return !v.benchmark && HitboxesInReplays();
    return HitboxesInTraining() && FlowCurrentScene() == "TrainingBattleState";
}

// The boxes, and the fighters' positions (`fighters` of them, at most 2).
void Collect(SfvGame& game, std::vector<WorldBox>& boxes, float positions[2][2], int& fighters) {
    const bool logging = g_log > 0;
    std::string text;
    fighters = 0;
    const uintptr_t entryVtable = g_base + kEntryVtable;
    for (const StateRegion& r : game.Regions()) {
        if (r.size != kRegionSize || !IsReadable(r.ptr - kPosition, kPosition)) continue;
        const uintptr_t vt = At<uintptr_t>(r.ptr - kVtableAt, 0) - g_base;
        const bool fighter = vt == kFighterVtable;
        if (!fighter && vt != kEffectVtable) continue;
        const uint32_t side = At<uint32_t>(r.ptr, kSide);
        if (side > 1) continue;
        if (!fighter && !At<uint32_t>(r.ptr, kEffectLiveA) && !At<uint32_t>(r.ptr, kEffectLiveB)) continue;
        const auto* pos = At<const uint8_t*>(r.ptr - kPosition, 0);
        const size_t xy = fighter ? kFighterXY : kEffectXY;
        if (!pos || !IsReadable(pos + xy, 8)) continue;
        const float px = At<float>(pos, xy), py = At<float>(pos, xy + 4);
        if (fighter && fighters < 2) {
            positions[fighters][0] = px;
            positions[fighters++][1] = py;
        }
        if (logging) {
            char b[64];
            std::snprintf(b, sizeof(b), " | %s %.2f,%.2f:", fighter ? "F" : "E", px, py);
            text += b;
        }
        auto list = [&](size_t from, size_t to, bool hit) {
            for (size_t at = from; at + kEntrySize <= to; at += kEntrySize) {
                const uint8_t* e = r.ptr + at;
                if (At<uintptr_t>(e, kEntryVtableAt) != entryVtable) continue;
                const uint32_t id = At<uint32_t>(e, kEntryId);
                if (id == kEmptyEntryId) continue;
                const float bx = At<float>(e, kBoxX), by = At<float>(e, kBoxY), bw = At<float>(e, kBoxW), bh = At<float>(e, kBoxH);
                if (!(bw > 0 && bh > 0)) continue;
                WorldBox b{side ? px - bx - bw : px + bx, py + by, bw, bh, WorldBox::Hurt};
                if (hit) {
                    const uint8_t type = e[kEntryType];
                    if (type > 5) continue;
                    b.kind = type == 2 ? WorldBox::Throw : type == 4 ? WorldBox::Proximity
                                                                     : WorldBox::Hit;
                    boxes.push_back(b);
                } else {
                    const uint32_t type = At<uint32_t>(e, kEntryType);
                    if (type & 3) boxes.push_back(b);
                    if (type & 4) {
                        b.kind = WorldBox::Throwable;
                        boxes.push_back(b);
                    }
                }
                if (logging) {
                    char t[40];
                    std::snprintf(t, sizeof(t), " %s%u/%u", hit ? "H" : "u", id >> 16, (id >> 8) & 0xFF);
                    text += t;
                }
            }
        };
        list(kHitList, kHitListEnd, true);
        list(kHurtList, kHurtListEnd, false);
    }
    if (logging) Log("boxlog %d:%s", --g_log, text.c_str());
}

int ReadChoice(std::atomic<int>& cache, const wchar_t* key, int fallback) {
    int v = cache;
    if (v < 0) cache = v = ConfigReadMainIni(L"hitboxes", key, fallback) ? 1 : 0;
    return v;
}

} // namespace

bool HitboxesInTraining() { return ReadChoice(g_training, L"training", 1) != 0; }

bool HitboxesInReplays() { return ReadChoice(g_replays, L"replays", 0) != 0; }

void HitboxesSetInTraining(bool on) {
    g_training = on ? 1 : 0;
    ConfigSaveMainIni(L"hitboxes", L"training", on ? 1 : 0);
}

void HitboxesSetInReplays(bool on) {
    g_replays = on ? 1 : 0;
    ConfigSaveMainIni(L"hitboxes", L"replays", on ? 1 : 0);
}

void HitboxesSetForced(bool on) {
    g_forced = on;
    Log("hitboxes: %s in any battle", on ? "forced on" : "back to the choices");
}

void HitboxesCollect(SfvGame& game) {
    if (!g_base) g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!Wanted()) return;
    if (!ReplayViewNow().active && (GetTickCount64() - game.LastTickMs() > kPausedMs || game.PausedByPlayer())) {
        g_collectedAt = 0;
        return;
    }
    if (game.LayoutVersion() != g_cameraLayout) {
        g_cameraLayout = game.LayoutVersion();
        const uint8_t* manager = FindCameraManager(game);
        g_cameraVtable = manager ? At<uintptr_t>(manager, 0) : 0;
        g_camera = manager;
        g_originKnown = false;
        {
            std::lock_guard lock(g_mutex);
            std::fill(std::begin(g_origin), std::end(g_origin), 0.0f);
        }
        Log("hitboxes: %s, camera %s", FlowCurrentScene().c_str(), manager ? ue4::Describe(manager).c_str() : "not found");
    }
    std::vector<WorldBox> boxes;
    float positions[2][2];
    int fighters = 0;
    Collect(game, boxes, positions, fighters);
    if (!g_originKnown && fighters == 2) LearnOrigin(positions);
    {
        std::lock_guard lock(g_mutex);
        g_boxes = std::move(boxes);
    }
    g_collectedAt = GetTickCount64();
}

bool HitboxesVisible() {
    return g_camera.load() && GetTickCount64() - g_collectedAt.load() < kStaleMs;
}

std::vector<WorldBox> HitboxesSnapshot() {
    std::lock_guard lock(g_mutex);
    return g_boxes;
}

void HitboxesLog(int frames) { g_log = frames; }

void HitboxesDraw(ImDrawList* d, float width, float height) {
    if (!HitboxesVisible()) return;
    const uint8_t* manager = g_camera;
    if (!manager || !IsReadable(manager, kPov + 0x30) || At<uintptr_t>(manager, 0) != g_cameraVtable) return;
    float pov[7];
    std::memcpy(pov, manager + kPov, sizeof(pov));
    float aspect = At<float>(manager, kPov + kPovAspect);
    if (!(aspect > 1.2f && aspect < 2.5f)) aspect = 16.0f / 9.0f;
    const std::vector<WorldBox> boxes = HitboxesSnapshot();
    float origin[3];
    {
        std::lock_guard lock(g_mutex);
        std::memcpy(origin, g_origin, sizeof(origin));
    }
    if (boxes.empty() || !(pov[6] > 1 && pov[6] < 170)) return;
    float vx = 0, vy = 0, vw = width, vh = height;
    if (width / height > aspect) {
        vw = height * aspect;
        vx = (width - vw) / 2;
    } else {
        vh = width / aspect;
        vy = (height - vh) / 2;
    }
    constexpr float kRad = 3.14159265f / 180.0f;
    const float cp = std::cos(pov[3] * kRad), sp = std::sin(pov[3] * kRad);
    const float cy = std::cos(pov[4] * kRad), sy = std::sin(pov[4] * kRad);
    const float f[3] = {cp * cy, cp * sy, sp}, r[3] = {-sy, cy, 0}, u[3] = {-sp * cy, -sp * sy, cp};
    const float scale = vw * 0.5f / std::tan(pov[6] * 0.5f * kRad);
    bool ok = true;
    auto project = [&](float bx, float by) {
        const float p[3] = {origin[0] + bx * kUnit - pov[0], origin[1] - pov[1], origin[2] + by * kUnit - pov[2]};
        const float depth = p[0] * f[0] + p[1] * f[1] + p[2] * f[2];
        if (depth < 1.0f) {
            ok = false;
            return ImVec2();
        }
        return ImVec2(vx + vw * 0.5f + (p[0] * r[0] + p[1] * r[1] + p[2] * r[2]) / depth * scale,
                      vy + vh * 0.5f - (p[0] * u[0] + p[1] * u[1] + p[2] * u[2]) / depth * scale);
    };
    const float line = std::max(1.0f, height / 540.0f);
    d->PushClipRect(ImVec2(vx, vy), ImVec2(vx + vw, vy + vh), false);
    for (WorldBox::Kind kind : {WorldBox::Throwable, WorldBox::Hurt, WorldBox::Proximity, WorldBox::Throw, WorldBox::Hit}) {
        for (const WorldBox& b : boxes) {
            if (b.kind != kind) continue;
            ok = true;
            const ImVec2 p0 = project(b.x, b.y + b.h), p1 = project(b.x + b.w, b.y);
            if (!ok) continue;
            switch (kind) {
                case WorldBox::Hurt: d->AddRect(p0, p1, IM_COL32(40, 230, 70, 255), 0, 0, line); break;
                case WorldBox::Throwable:
                    d->AddRectFilled(p0, p1, IM_COL32(250, 220, 40, 70));
                    d->AddRect(p0, p1, IM_COL32(250, 220, 40, 210), 0, 0, line * 0.5f);
                    break;
                case WorldBox::Proximity:
                    d->AddRectFilled(p0, p1, IM_COL32(150, 150, 150, 60));
                    d->AddRect(p0, p1, IM_COL32(175, 175, 175, 170), 0, 0, line * 0.5f);
                    break;
                case WorldBox::Throw:
                    d->AddRectFilled(p0, p1, IM_COL32(40, 90, 250, 110));
                    d->AddRect(p0, p1, IM_COL32(70, 120, 255, 255), 0, 0, line);
                    break;
                case WorldBox::Hit:
                    d->AddRectFilled(p0, p1, IM_COL32(240, 40, 40, 110));
                    d->AddRect(p0, p1, IM_COL32(255, 60, 60, 255), 0, 0, line);
                    break;
            }
        }
    }
    d->PopClipRect();
}

} // namespace sfv::mod
