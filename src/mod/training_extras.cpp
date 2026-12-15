// The game data behind the training menu's sub-menus (training_extras.h).

#include "mod/training_extras.h"

#include "core/game.h"
#include "mod/log.h"
#include "mod/sfv_offsets.h"

#include <cstring>

namespace sfv::mod {

namespace {

// (options save, &array): stores the shortcuts (the save's +0x110), as the
// Shortcuts screen does when it closes; it then has the input manager
// (rva 0x4CF330) read its keys again (rva 0x4D8B90).
constexpr game::CodeSite kStoreShortcuts{
    "shortcuts store", 0x7A1600, {0x48, 0x81, 0xC1, 0x10, 0x01, 0x00, 0x00, 0x48, 0x3B, 0xCA, 0x74, 0x08, 0x45, 0x33, 0xC0, 0xE9}};
// (options save, 1): marks the options save changed (its +0xE3), so the game
// writes it to disk; the Shortcuts screen does this before it stores.
constexpr game::CodeSite kMarkOptionsChanged{"options changed", 0x7A1650, {0x88, 0x91, 0xE3, 0x00, 0x00, 0x00, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}};
constexpr game::CodeSite kInputManager{
    "input manager", 0x4CF330, {0x48, 0x83, 0xEC, 0x28, 0x8B, 0x05, 0x9E, 0x5D, 0x5A, 0x03, 0xA8, 0x01, 0x75, 0x4F, 0x83, 0xC8}};
constexpr game::CodeSite kInputRefresh{
    "input refresh", 0x4D8B90, {0x48, 0x83, 0xEC, 0x38, 0x48, 0x89, 0x5C, 0x24, 0x40, 0x33, 0xDB, 0x48, 0x89, 0x6C, 0x24, 0x48}};
// (profile, &config): the profile's Button Settings (+0xB0), with its
// changed flag (+0xD2).
constexpr game::CodeSite kSetKeyConfig{
    "key config set", 0x7A0150, {0x0F, 0xB6, 0x42, 0x0F, 0x4C, 0x8B, 0xCA, 0x4C, 0x8B, 0xD9, 0x38, 0x81, 0xBF, 0x00, 0x00, 0x00}};
// (player, &main): the input manager's pad for that player takes the
// profile's Button Settings (the main profile's when *main is 1).
constexpr game::CodeSite kApplyKeyConfig{
    "key config apply", 0x9AD990, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56}};
// The game instance (rva 0x521690), its profile save (rva 0x68E080, the
// user's profiles at +0xD0, the main one at +0x30 of that) and its system
// save (rva 0x68E0D0, the options save at +0x60). Rva 0x69CC30 tells every
// local player the profile changed.
constexpr uint32_t kGameInstance = 0x521690, kProfileSave = 0x68E080, kSystemSave = 0x68E0D0, kProfilesChanged = 0x69CC30;
constexpr size_t kProfilesOff = 0xD0, kMainProfileOff = 0x30, kProfilesDirtyOff = 0xB4, kOptionsSaveOff = 0x60;
constexpr size_t kShortcutsOff = 0x110, kKeyConfigOff = 0xB0;
// The Button Settings types' layouts (TYPE A, B, C), 15 int32 each.
constexpr uint32_t kKeyTypeTables[] = {0x2EAAB58, 0x2EAABE0, 0x2EAAC50};

struct GameArray {
    int32_t* data;
    int32_t count, capacity;
};

using StoreShortcutsFn = void (*)(void* save, const GameArray* values);
using GetFn = void* (*)();
using OfFn = void* (*)(void*);
using SetKeyConfigFn = void (*)(void* profile, const uint8_t* config);
using ApplyKeyConfigFn = void (*)(int32_t player, const uint8_t* main);

uintptr_t g_base = 0;
bool g_ready = false;

template <class T>
T At(uint32_t rva) {
    return reinterpret_cast<T>(g_base + rva);
}

void* Field(void* object, size_t off) {
    auto* at = static_cast<uint8_t*>(object) + off;
    return object && IsReadable(at, sizeof(void*)) ? *reinterpret_cast<void**>(at) : nullptr;
}

void* OptionsSave() {
    void* instance = At<GetFn>(kGameInstance)();
    return Field(instance ? At<OfFn>(kSystemSave)(instance) : nullptr, kOptionsSaveOff);
}

void* Profiles() {
    void* instance = At<GetFn>(kGameInstance)();
    return Field(instance ? At<OfFn>(kProfileSave)(instance) : nullptr, kProfilesOff);
}

uint8_t* MainProfile() {
    auto* p = static_cast<uint8_t*>(Field(Profiles(), kMainProfileOff));
    return IsReadable(p + kKeyConfigOff, sizeof(KeyConfig)) ? p : nullptr;
}

GameArray* Shortcuts() {
    auto* save = static_cast<uint8_t*>(OptionsSave());
    if (!save || !IsReadable(save + kShortcutsOff, sizeof(GameArray))) return nullptr;
    auto* a = reinterpret_cast<GameArray*>(save + kShortcutsOff);
    return a->count == kShortcutCount && IsReadable(a->data, sizeof(int32_t) * kShortcutCount) ? a : nullptr;
}

bool Matches(const GameImage& image, const game::CodeSite& site) {
    return std::memcmp(image.At<const void*>(site.rva), site.bytes, sizeof(site.bytes)) == 0;
}

} // namespace

bool TrainingExtrasInstall(const GameImage& image) {
    g_base = image.base;
    for (const game::CodeSite* site : {&kStoreShortcuts, &kMarkOptionsChanged, &kInputManager, &kInputRefresh, &kSetKeyConfig, &kApplyKeyConfig}) {
        if (!Matches(image, *site)) {
            Log("training extras: signature mismatch at %s: the training menu's sub-menus stay off", site->name);
            return false;
        }
    }
    g_ready = true;
    return true;
}

bool TrainingReadShortcuts(TrainingShortcuts* out) {
    const GameArray* a = g_ready ? Shortcuts() : nullptr;
    if (!a) return false;
    std::memcpy(out->data(), a->data, sizeof(int32_t) * kShortcutCount);
    return true;
}

bool TrainingWriteShortcuts(const TrainingShortcuts& values) {
    void* save = g_ready ? OptionsSave() : nullptr;
    if (!save || !Shortcuts()) return false;
    TrainingShortcuts copy = values;
    const GameArray from{copy.data(), kShortcutCount, kShortcutCount};
    At<void (*)(void*, bool)>(kMarkOptionsChanged.rva)(save, true);
    At<StoreShortcutsFn>(kStoreShortcuts.rva)(save, &from);
    using InputRefreshFn = void (*)(void*);
    if (void* input = At<GetFn>(kInputManager.rva)()) At<InputRefreshFn>(kInputRefresh.rva)(input);
    Log("training extras: shortcuts stored");
    return true;
}

bool KeyConfigRead(KeyConfig* out) {
    const uint8_t* p = g_ready ? MainProfile() : nullptr;
    if (!p) return false;
    std::memcpy(out->data(), p + kKeyConfigOff, sizeof(KeyConfig));
    return true;
}

bool KeyConfigWrite(const KeyConfig& config) {
    uint8_t* p = g_ready ? MainProfile() : nullptr;
    if (!p) return false;
    if (std::memcmp(p + kKeyConfigOff, config.data(), sizeof(KeyConfig)) != 0) {
        static_cast<uint8_t*>(Profiles())[kProfilesDirtyOff] = 1;
        At<SetKeyConfigFn>(kSetKeyConfig.rva)(p, config.data());
        At<void (*)(void*)>(kProfilesChanged)(At<GetFn>(kGameInstance)());
    }
    const uint8_t main = 1;
    At<ApplyKeyConfigFn>(kApplyKeyConfig.rva)(0, &main);
    Log("training extras: Button Settings type %d set", config[kKeyTypeAt]);
    return true;
}

KeyConfig KeyConfigOfType(int type, const KeyConfig& custom) {
    KeyConfig c = custom;
    c[kKeyTypeAt] = static_cast<uint8_t>(type);
    if (type < 0 || type >= kKeyCustom || !g_base) return c;
    const auto* table = At<const int32_t*>(kKeyTypeTables[type]);
    for (int i = 0; i < kKeyFunctions; i++) c[i] = static_cast<uint8_t>(table[i]);
    return c;
}

} // namespace sfv::mod
