#pragma once
// The game data behind the training menu's sub-menus (docs/training-menu.md):
// the shortcuts, the fighters' V-Skill and V-Trigger, and the player's Button
// Settings. Game thread unless said otherwise.

#include "mod/image.h"

#include <array>
#include <cstdint>

namespace sfv::mod {

bool TrainingExtrasInstall(const GameImage& image);

// The training shortcuts (KWOptionSettingsSave.ShortcutOptions), 0 OFF, 1 ON.
constexpr int kShortcutCount = 14;
using TrainingShortcuts = std::array<int32_t, kShortcutCount>;

namespace shortcut {
constexpr int kRestart = 0, kStatus = 3, kState = 4, kGuard = 5, kRecovery = 6, kCounter = 7, kDummyCpu = 8, kSaveStatus = 12,
              kReplayStatus = 13;
} // namespace shortcut

bool TrainingReadShortcuts(TrainingShortcuts* out);
// Stores them in the options save as the game's Shortcuts screen does.
bool TrainingWriteShortcuts(const TrainingShortcuts& values);

// Each fighter's V-Skill and V-Trigger (0 I, 1 II).
struct TrainingVersions {
    std::array<uint8_t, 2> vskill{}, vtrigger{};
    bool operator==(const TrainingVersions&) const = default;
};

// The Button Settings (KWKeyConfigs): for each function (0 LP, 1 MP, 2 LK,
// 3 MK, 4 3P, 5 HP, 6 3K, 7 HK, 8 LP+LK, 9 MP+MK, 10 HP+HK, 11 LP+MP,
// 12 LK+MK, 13 MK+HP, 14 MP+LK) the pad key it is on (0 up ... 4 X, 5 Y,
// 6 A, 7 B, 8 LB, 9 RB, 10 LT, 11 RT, 12 LS, 13 RS, 17 none), then the type
// (0 TYPE A, 1 TYPE B, 2 TYPE C, 3 CUSTOM).
constexpr int kKeyFunctions = 15, kKeyTypeAt = 15, kKeyCustom = 3, kKeyNone = 17;
using KeyConfig = std::array<uint8_t, 16>;
bool KeyConfigRead(KeyConfig* out);
// Sets P1's Button Settings in the profile and the input manager, as the
// game's Controller Settings screen does when it closes.
bool KeyConfigWrite(const KeyConfig& config);
// The layout a type gives (TYPE A to C); CUSTOM keeps `custom`'s keys.
KeyConfig KeyConfigOfType(int type, const KeyConfig& custom);

} // namespace sfv::mod
