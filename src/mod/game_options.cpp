// The game's Graphics Settings and Sound Settings (game_options.h).

#include "mod/game_options.h"

#include "mod/config.h"
#include "mod/flow.h"
#include "mod/log.h"
#include "mod/sfv_offsets.h"
#include "mod/ui_sound.h"

#include <windows.h>

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace sfv::mod {

namespace {

// GEngine; its GameUserSettings (a KiwiGameUserSettings, known by its
// vtable) at +0x1A0. Slot 0x1D8 of that vtable is ApplySettings(bool), the
// game's own (rva 0x7AB6A0): the resolution and window mode, the quality
// groups below as the engine's scalability levels, then the ini written.
// The Graphics page calls it with true when it closes after a change.
constexpr uint32_t kEngine = 0x3D878C8, kKiwiSettingsVtable = 0x2E40210;
constexpr size_t kUserSettingsOff = 0x1A0, kApplySlot = 0x1D8;
constexpr game::CodeSite kApplySettings{
    "apply settings", 0x7AB6A0, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x0F, 0xB6, 0xB9, 0x70, 0x06, 0x00}};
// GameUserSettings fields: ResolutionSizeX/Y, FullscreenMode (GameWindowMode;
// the page's ON and OFF write 0 and 2, rva 0xBCB160). 3, the engine's
// windowed mirror, reads as Windowed.
constexpr size_t kWidthOff = 0x48, kHeightOff = 0x4C, kWindowModeOff = 0x64;
// (page, choice): the Graphics page's Full Screen Mode row takes a choice, 0
// for ON and 1 for OFF. The page also calls it as it opens, with the choice
// it shows: OFF for Borderless.
constexpr game::CodeSite kPageWindowMode{
    "graphics page window mode", 0xBCB160, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48}};
constexpr int32_t kPageChoiceOff = 1;
// KiwiGameUserSettings' quality groups (KiwiScalability*): bGroupQuality at
// +0, the group's level at +4. In the engine's FQualityLevels order:
// resolution, view distance, anti-aliasing, shadow, post-processing,
// texture, effects. View distance is not on the page; presets set it too.
constexpr size_t kGroupOffs[7] = {0x74, 0x80, 0x90, 0xA0, 0xCC, 0x108, 0x11C};
// The page's six rows, as indexes into kGroupOffs.
constexpr int kRowGroup[static_cast<size_t>(GameQualityGroup::Count)] = {0, 2, 4, 3, 5, 6};

struct QualityLevels {
    int32_t level[7];
};

// FQualityLevels::SetFromSingleQualityLevel and the engine's benchmark (the
// page's Automatic Settings, work scale 10).
constexpr game::CodeSite kSingleLevel{
    "single quality level", 0x1BE6150, {0x4C, 0x8D, 0x05, 0x91, 0xDF, 0x68, 0x01, 0x48, 0x63, 0xC2, 0x89, 0x51, 0x04, 0x41, 0x8B, 0x04}};
constexpr game::CodeSite kBenchmark{
    "quality benchmark", 0x1BCCA80, {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x18, 0x57, 0x48, 0x81, 0xEC, 0x90, 0x01, 0x00, 0x00, 0x0F}};
constexpr int kBenchmarkWork = 10;
// RHIGetAvailableResolutions(&modes, ignore refresh rates), as the page
// builds its list; FMemory::Free for the array it fills.
constexpr game::CodeSite kResolutions{
    "available resolutions", 0x1552ED0, {0x4C, 0x8B, 0xC9, 0x48, 0x8B, 0x0D, 0xB6, 0x51, 0x5A, 0x02, 0x44, 0x0F, 0xB6, 0xC2, 0x48, 0x8B}};
constexpr game::CodeSite kFree{"memory free", 0x1130C40, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0x0D, 0xA8, 0x67, 0x99, 0x02}};

struct ScreenMode {
    uint32_t width, height, refresh;
};

struct ModeArray {
    ScreenMode* data;
    int32_t count, capacity;
};

// The game instance (rva 0x521690), its system save (rva 0x68E0D0) and that
// save's KWOptionSettingsSave (+0x60). Its KWSoundConfigs at +0x30: BGM, SE,
// voice, system voice and extra voice volumes (0.0 to 1.0), Information
// Voice at +0x78. The Picture Quality preset at +0x120.
constexpr uint32_t kGameInstance = 0x521690, kSystemSave = 0x68E0D0;
constexpr size_t kInstanceSavesOff = 0x50, kOptionsSaveOff = 0x60, kInformationVoiceOff = 0x78, kPresetOff = 0x120;
constexpr size_t kVolumeOffs[static_cast<size_t>(GameVolume::Count)] = {0x30, 0x34, 0x38, 0x3C, 0xA4};
// Saving, as the Sound page does when it closes after a change: slot 0x228
// of a save object's vtable (rva 0xE11D90) flags it to be written, and rva
// 0x69CC30 (the game instance) writes the save files of flagged objects.
// The writes wait a second after a change, so a run of presses writes once.
constexpr size_t kFlagSaveSlot = 0x228;
constexpr game::CodeSite kFlagSave{"save flag", 0xE11D90, {0xC6, 0x41, 0x28, 0x01, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}};
constexpr game::CodeSite kWriteSaves{"saves write", 0x69CC30, {0xE9, 0x9B, 0x8A, 0x77, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}};
constexpr int kSaveDelayFrames = 60;
// (options save): sets the sound categories from its volumes, as the Sound
// page does.
constexpr game::CodeSite kApplySound{
    "sound options apply", 0x79BDE0, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0xF3, 0x0F, 0x10, 0x49, 0x30, 0x0F, 0x29, 0x74, 0x24, 0x20}};

// The engine's console manager (made at start, before the mod's commands
// run). FindConsoleVariable takes a wide name; a variable's Set takes the
// value as text and who set it, which ranks: a Set by a lower rank than the
// last is ignored. The game's own helper (rva 0x7A5C20) sets by code.
constexpr uint32_t kConsoleManager = 0x3AB0FE8;
constexpr size_t kFindVariableSlot = 0x90, kGetFlagsSlot = 0x18, kSetFlagsSlot = 0x20, kSetSlot = 0x58, kGetIntSlot = 0x60,
                 kGetFloatSlot = 0x68;
constexpr uint32_t kSetByMask = 0xFF000000u, kSetByScalability = 0x01000000u, kSetByCode = 0x08000000u,
                   kSetByConsole = 0x09000000u;

// How often the objects are looked for again: while found, and until then.
constexpr uint64_t kRefreshMs = 2000, kRetryMs = 200;
// The start's lookups, 30 frames apart, until the game's objects are there.
constexpr int kStartRetryFrames = 30, kStartTries = 400;

uintptr_t g_base = 0;
bool g_graphics = false, g_sound = false;
// Found on the game thread, read from any.
std::atomic<uint8_t*> g_settings{nullptr}, g_options{nullptr};
std::atomic<uint64_t> g_lookedAt{0};
std::atomic<bool> g_motionBlur{true};
bool g_saves = false;
std::atomic<bool> g_savePending{false};
using PageWindowModeFn = void (*)(void*, int32_t);
PageWindowModeFn g_origPageWindowMode = nullptr;

template <class T>
T At(uint32_t rva) {
    return reinterpret_cast<T>(g_base + rva);
}

template <class T>
T& FieldAt(uint8_t* object, size_t off) {
    return *reinterpret_cast<T*>(object + off);
}

template <class R, class... A>
R Virtual(void* object, size_t slot, A... args) {
    auto* vtable = *static_cast<uint8_t**>(object);
    return (*reinterpret_cast<R (**)(void*, A...)>(vtable + slot))(object, args...);
}

// Game thread.
void* FindVariable(const wchar_t* name) {
    void* manager = *At<void**>(kConsoleManager);
    return manager ? Virtual<void*>(manager, kFindVariableSlot, name) : nullptr;
}

bool Matches(const GameImage& image, const game::CodeSite& site) {
    return std::memcmp(image.At<const void*>(site.rva), site.bytes, sizeof(site.bytes)) == 0;
}

// Game thread.
void LookUp() {
    uint8_t* settings = nullptr;
    // The game instance getter reads GEngine without checking it, and it is
    // still null early in the game's start.
    auto* engine = *At<uint8_t**>(kEngine);
    if (!engine) return;
    if (IsReadable(engine + kUserSettingsOff, sizeof(void*))) {
        auto* s = FieldAt<uint8_t*>(engine, kUserSettingsOff);
        if (s && IsReadable(s, 0x130) && *reinterpret_cast<uintptr_t*>(s) == g_base + kKiwiSettingsVtable) settings = s;
    }
    using GetFn = void* (*)();
    using OfFn = uint8_t* (*)(void*);
    void* instance = At<GetFn>(kGameInstance)();
    // The system save getter reads the instance's +0x50 unchecked too.
    auto* savesAt = static_cast<uint8_t*>(instance) + kInstanceSavesOff;
    const bool saves = instance && IsReadable(savesAt, sizeof(void*)) && *reinterpret_cast<void**>(savesAt);
    uint8_t* system = saves ? At<OfFn>(kSystemSave)(instance) : nullptr;
    uint8_t* options = system && IsReadable(system + kOptionsSaveOff, sizeof(void*)) ? FieldAt<uint8_t*>(system, kOptionsSaveOff) : nullptr;
    options = options && IsReadable(options, kPresetOff + sizeof(int32_t)) ? options : nullptr;
    const bool changed = settings != g_settings.exchange(settings);
    if (options != g_options.exchange(options) || changed)
        Log("game options: user settings %p, options save %p", static_cast<void*>(settings), static_cast<void*>(options));
}

// Game thread. Borderless stays when the page opens; there, choosing ON and
// then OFF still leaves it.
void PageWindowModeDetour(void* page, int32_t choice) {
    uint8_t* settings = g_settings;
    if (choice == kPageChoiceOff && settings &&
        FieldAt<int32_t>(settings, kWindowModeOff) == static_cast<int32_t>(GameWindowMode::Borderless)) {
        Log("game options: the game's Graphics page leaves Borderless on");
        return;
    }
    g_origPageWindowMode(page, choice);
}

void HookPageWindowMode(const GameImage& image) {
    void* target = At<void*>(kPageWindowMode.rva);
    if (Matches(image, kPageWindowMode) &&
        MH_CreateHook(target, reinterpret_cast<void*>(&PageWindowModeDetour), reinterpret_cast<void**>(&g_origPageWindowMode)) == MH_OK &&
        MH_EnableHook(target) == MH_OK)
        return;
    Log("game options: no hook at %s: opening the game's Graphics page turns Borderless off", kPageWindowMode.name);
}

// Any thread: asks the game thread to find the objects again now and then.
void LookUpSoon() {
    const uint64_t now = GetTickCount64();
    uint64_t last = g_lookedAt;
    const uint64_t wait = g_settings && g_options ? kRefreshMs : kRetryMs;
    if (now - last < wait || !g_lookedAt.compare_exchange_strong(last, now)) return;
    FlowRunOnGameThread(LookUp);
}

void ApplyGraphics(uint8_t* settings) {
    auto* vtable = *reinterpret_cast<uint8_t**>(settings);
    using ApplyFn = void (*)(void*, bool);
    auto apply = *reinterpret_cast<ApplyFn*>(vtable + kApplySlot);
    if (reinterpret_cast<uintptr_t>(apply) != g_base + kApplySettings.rva) {
        Log("game options: ApplySettings is not the game's: graphics not applied");
        return;
    }
    apply(settings, true);
}

// Game thread: flags the options save and writes the game's saves a
// second from now (once for any number of calls before then).
void SaveSoon(uint8_t* options) {
    if (!g_saves) return;
    auto* vtable = *reinterpret_cast<uint8_t**>(options);
    if (*reinterpret_cast<uintptr_t*>(vtable + kFlagSaveSlot) != g_base + kFlagSave.rva) {
        Log("game options: the options save's flag is not the game's: not saved");
        return;
    }
    Virtual<void>(options, kFlagSaveSlot);
    if (g_savePending.exchange(true)) return;
    FlowRunOnGameThreadAfter(kSaveDelayFrames, [] {
        g_savePending = false;
        void* instance = At<void* (*)()>(kGameInstance)();
        if (!instance) return;
        At<void (*)(void*)>(kWriteSaves.rva)(instance);
        Log("game options: the game's saves written");
    });
}

void SetPresetSaved(uint8_t* options, GamePreset preset) {
    FieldAt<int32_t>(options, kPresetOff) = static_cast<int32_t>(preset);
    SaveSoon(options);
}

void SetGroup(uint8_t* settings, int group, int level) {
    FieldAt<uint8_t>(settings, kGroupOffs[group]) = 1;
    FieldAt<int32_t>(settings, kGroupOffs[group] + 4) = level;
}

// The display's sizes, smallest first, as the game's page lists them.
std::vector<std::pair<int, int>> Resolutions() {
    ModeArray modes{};
    using ResolutionsFn = bool (*)(ModeArray*, bool);
    const bool ok = At<ResolutionsFn>(kResolutions.rva)(&modes, true);
    std::vector<std::pair<int, int>> list;
    for (int32_t i = 0; ok && i < modes.count; ++i) {
        const std::pair<int, int> size{static_cast<int>(modes.data[i].width), static_cast<int>(modes.data[i].height)};
        if (std::find(list.begin(), list.end(), size) == list.end()) list.push_back(size);
    }
    if (modes.data) At<void (*)(void*)>(kFree.rva)(modes.data);
    std::sort(list.begin(), list.end());
    return list;
}

// Game thread. Off: r.MotionBlurQuality held at 0, set at the console's
// rank so the quality groups, which set it at a lower one, leave it. On:
// back to the groups' rank, and the game's ApplySettings sets it as the
// post-processing group says (0 at Low and Medium).
void ApplyMotionBlur(bool on) {
    void* v = FindVariable(L"r.MotionBlurQuality");
    if (!v) {
        Log("game options: r.MotionBlurQuality not found: motion blur unchanged");
        return;
    }
    if (!on) {
        Virtual<void>(v, kSetSlot, L"0", kSetByConsole);
        return;
    }
    const uint32_t flags = Virtual<uint32_t>(v, kGetFlagsSlot);
    Virtual<void>(v, kSetFlagsSlot, (flags & ~kSetByMask) | kSetByScalability);
    if (uint8_t* settings = g_settings) ApplyGraphics(settings);
}

// Game thread: finds the objects ahead of the settings screen's first
// frame, then turns motion blur off if the player has.
void StartUp(int tries) {
    LookUp();
    if (!g_settings) {
        if (tries > 0) FlowRunOnGameThreadAfter(kStartRetryFrames, [tries] { StartUp(tries - 1); });
        return;
    }
    if (g_graphics && !g_motionBlur) {
        ApplyMotionBlur(false);
        Log("game options: motion blur off");
    }
}

// A press, run on the game thread against the values there at that moment,
// so presses quicker than the game thread each count. `change` returns false
// when there is nothing to change (the end of a list); otherwise the game's
// ApplySettings follows.
template <class F>
void ChangeGraphics(const char* what, F change) {
    if (!g_graphics) return;
    FlowRunOnGameThread([what, change] {
        LookUp();
        uint8_t* settings = g_settings;
        uint8_t* options = g_options;
        if (!settings || !options) {
            Log("game options: the game's settings not found: %s not changed", what);
            return;
        }
        if (!change(settings, options)) return;
        ApplyGraphics(settings);
        Log("game options: %s changed and applied", what);
    });
}

template <class F>
void ChangeSound(const char* what, F change) {
    if (!g_sound) return;
    FlowRunOnGameThread([what, change] {
        LookUp();
        uint8_t* options = g_options;
        if (!options) {
            Log("game options: the options save not found: %s not changed", what);
            return;
        }
        if (!change(options)) return;
        SaveSoon(options);
        // While the mod mutes the game, the volumes come back with it.
        if (!UiSoundGameMuted()) At<void (*)(void*)>(kApplySound.rva)(options);
        Log("game options: %s changed", what);
    });
}

} // namespace

bool GameOptionsInstall(const GameImage& image) {
    g_base = image.base;
    g_graphics = g_sound = true;
    for (const game::CodeSite* site : {&kApplySettings, &kSingleLevel, &kBenchmark, &kResolutions, &kFree}) {
        if (!Matches(image, *site)) {
            Log("game options: signature mismatch at %s: the Graphics tab stays empty", site->name);
            g_graphics = false;
        }
    }
    for (const game::CodeSite* site : {&kApplySound}) {
        if (!Matches(image, *site)) {
            Log("game options: signature mismatch at %s: the Audio tab stays empty", site->name);
            g_sound = false;
        }
    }
    // Without saving, a change would be gone at the next start.
    g_saves = Matches(image, kFlagSave) && Matches(image, kWriteSaves);
    if (!g_saves) {
        Log("game options: signature mismatch at the save: the Graphics and Audio tabs stay empty");
        g_graphics = g_sound = false;
    }
    if (g_graphics) HookPageWindowMode(image);
    g_motionBlur = ConfigReadMainIni(L"graphics", L"motion_blur", 1) != 0;
    if (g_graphics || g_sound) FlowRunOnGameThread([] { StartUp(kStartTries); });
    return g_graphics || g_sound;
}

bool GameSoundRead(GameSound* out) {
    if (!g_sound) return false;
    LookUpSoon();
    uint8_t* options = g_options;
    if (!options) return false;
    for (size_t i = 0; i < out->volume.size(); ++i) {
        const float v = FieldAt<float>(options, kVolumeOffs[i]);
        out->volume[i] = std::clamp(static_cast<int>(std::lround(v * kGameVolumeMax)), 0, kGameVolumeMax);
    }
    out->informationVoice = FieldAt<uint8_t>(options, kInformationVoiceOff) != 0;
    return true;
}

void GameSoundStep(GameVolume which, int delta) {
    const size_t off = kVolumeOffs[static_cast<size_t>(which)];
    ChangeSound("a volume", [off, delta](uint8_t* options) {
        float& v = FieldAt<float>(options, off);
        const int level = static_cast<int>(std::lround(v * kGameVolumeMax));
        const int next = std::clamp(level + delta, 0, kGameVolumeMax);
        if (next == level) return false;
        v = static_cast<float>(next) / kGameVolumeMax;
        return true;
    });
}

void GameSoundToggleInformationVoice() {
    ChangeSound("Information Voice", [](uint8_t* options) {
        uint8_t& on = FieldAt<uint8_t>(options, kInformationVoiceOff);
        on = on ? 0 : 1;
        return true;
    });
}

bool GameGraphicsRead(GameGraphics* out) {
    if (!g_graphics) return false;
    LookUpSoon();
    uint8_t* settings = g_settings;
    uint8_t* options = g_options;
    if (!settings || !options) return false;
    out->width = static_cast<int>(FieldAt<uint32_t>(settings, kWidthOff));
    out->height = static_cast<int>(FieldAt<uint32_t>(settings, kHeightOff));
    const int32_t mode = FieldAt<int32_t>(settings, kWindowModeOff);
    out->window = mode >= 0 && mode < static_cast<int32_t>(GameWindowMode::Count) ? static_cast<GameWindowMode>(mode) : GameWindowMode::Windowed;
    const int32_t preset = FieldAt<int32_t>(options, kPresetOff);
    out->preset = preset >= 0 && preset < static_cast<int32_t>(GamePreset::Count) ? static_cast<GamePreset>(preset) : GamePreset::Custom;
    for (size_t i = 0; i < out->group.size(); ++i) out->group[i] = FieldAt<int32_t>(settings, kGroupOffs[kRowGroup[i]] + 4);
    return true;
}

void GameGraphicsStepResolution(int delta) {
    ChangeGraphics("Resolution", [delta](uint8_t* settings, uint8_t*) {
        const std::vector<std::pair<int, int>> modes = Resolutions();
        uint32_t& w = FieldAt<uint32_t>(settings, kWidthOff);
        uint32_t& h = FieldAt<uint32_t>(settings, kHeightOff);
        // The next size up or down from the current one, which may not be a
        // listed one; no wrapping, as on the game's page.
        const std::pair<int, int> now{static_cast<int>(w), static_cast<int>(h)};
        auto at = delta > 0 ? std::upper_bound(modes.begin(), modes.end(), now) : std::lower_bound(modes.begin(), modes.end(), now);
        if (delta > 0 ? at == modes.end() : at == modes.begin()) return false;
        if (delta < 0) --at;
        w = static_cast<uint32_t>(at->first);
        h = static_cast<uint32_t>(at->second);
        return true;
    });
}

void GameGraphicsStepWindowMode(int delta) {
    ChangeGraphics("Full Screen Mode", [delta](uint8_t* settings, uint8_t*) {
        int32_t& mode = FieldAt<int32_t>(settings, kWindowModeOff);
        const int32_t last = static_cast<int32_t>(GameWindowMode::Count) - 1;
        const int32_t next = std::clamp(mode, 0, last) + delta;
        if (next < 0 || next > last) return false;
        mode = next;
        return true;
    });
}

void GameGraphicsStepPreset(int delta) {
    ChangeGraphics("Picture Quality", [delta](uint8_t* settings, uint8_t* options) {
        const int now = FieldAt<int32_t>(options, kPresetOff);
        const int next = now + delta;
        if (next < 0 || next >= static_cast<int>(GamePreset::Count)) return false;
        const auto preset = static_cast<GamePreset>(next);
        SetPresetSaved(options, preset);
        if (preset == GamePreset::Custom) return true;
        QualityLevels levels{};
        if (preset == GamePreset::Auto) {
            using BenchmarkFn = QualityLevels* (*)(QualityLevels*, int32_t);
            At<BenchmarkFn>(kBenchmark.rva)(&levels, kBenchmarkWork);
        } else {
            using SingleFn = void (*)(QualityLevels*, int32_t);
            At<SingleFn>(kSingleLevel.rva)(&levels, next);
        }
        for (int g = 0; g < 7; ++g) SetGroup(settings, g, levels.level[g]);
        return true;
    });
}

void GameGraphicsStepGroup(GameQualityGroup group, int delta) {
    const int g = kRowGroup[static_cast<size_t>(group)];
    const bool scaling = group == GameQualityGroup::ResolutionScaling;
    ChangeGraphics("a quality group", [g, scaling, delta](uint8_t* settings, uint8_t* options) {
        const int now = FieldAt<int32_t>(settings, kGroupOffs[g] + 4);
        const int next = now + delta;
        if (next < (scaling ? kScalingMin : 0) || next > (scaling ? kScalingMax : kQualityLevelMax)) return false;
        SetPresetSaved(options, GamePreset::Custom);
        SetGroup(settings, g, next);
        return true;
    });
}

void GameOptionsSaveSoon() {
    FlowRunOnGameThread([] {
        LookUp();
        if (uint8_t* options = g_options) SaveSoon(options);
    });
}

bool GameMotionBlur() { return g_motionBlur; }

void GameMotionBlurToggle() {
    if (!g_graphics) return;
    const bool on = !g_motionBlur;
    g_motionBlur = on;
    ConfigSaveMainIni(L"graphics", L"motion_blur", on ? 1 : 0);
    FlowRunOnGameThread([on] {
        LookUp();
        ApplyMotionBlur(on);
        Log("game options: motion blur %s", on ? "on" : "off");
    });
}

void GameCvarResearch(const std::string& name, const std::string& value) {
    FlowRunOnGameThread([name, value] {
        const std::wstring wide(name.begin(), name.end());
        void* v = FindVariable(wide.c_str());
        if (!v) {
            Log("cvar %s: not found", name.c_str());
            return;
        }
        if (!value.empty()) {
            const std::wstring text(value.begin(), value.end());
            Virtual<void>(v, kSetSlot, text.c_str(), kSetByConsole);
        }
        const uintptr_t vtable = *static_cast<uintptr_t*>(v);
        Log("cvar %s at %p (vtable rva 0x%llX): %d / %.3f, flags 0x%08X", name.c_str(), v, static_cast<unsigned long long>(vtable - g_base),
            Virtual<int32_t>(v, kGetIntSlot), static_cast<double>(Virtual<float>(v, kGetFloatSlot)), Virtual<uint32_t>(v, kGetFlagsSlot));
    });
}

} // namespace sfv::mod
