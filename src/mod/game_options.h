#pragma once
// The game's own Graphics Settings and Sound Settings, for the settings
// screen's Graphics and Audio tabs (docs/overlay.md). Rows read and write the
// objects the game's Options pages use, so a change on either side shows on
// the other. Reads are safe from any thread; changes are queued to the game
// thread and applied the way the game's pages apply them.

#include "mod/image.h"

#include <array>
#include <cstdint>
#include <string>

namespace sfv::mod {

bool GameOptionsInstall(const GameImage& image);
// Writes the options save to disk a second from now, as the game's pages do
// when they close after a change (any thread).
void GameOptionsSaveSoon();

// Sound Settings: the five volumes (0 to 10, as the game's page shows them)
// and Information Voice.
enum class GameVolume : uint8_t { Bgm,
                                  Sfx,
                                  CharacterVoice,
                                  AnnouncerVoice,
                                  OtherVoice,
                                  Count };
constexpr int kGameVolumeMax = 10;

struct GameSound {
    std::array<int, static_cast<size_t>(GameVolume::Count)> volume{};
    bool informationVoice = false;
};

bool GameSoundRead(GameSound* out);
// A press left (-1) or right (+1).
void GameSoundStep(GameVolume which, int delta);
void GameSoundToggleInformationVoice();

// Graphics Settings. The Picture Quality presets in the game's order; a
// change to one of the quality groups makes it Custom, as on the game's page.
enum class GamePreset : uint8_t { Low,
                                  Medium,
                                  High,
                                  Max,
                                  Auto,
                                  Custom,
                                  Count };
enum class GameQualityGroup : uint8_t { ResolutionScaling,
                                        AntiAliasing,
                                        PostProcessing,
                                        Shadow,
                                        Texture,
                                        Effects,
                                        Count };
// Resolution Scaling runs 50 to 100; the other groups 0 (Low) to 3 (Max).
constexpr int kScalingMin = 50, kScalingMax = 100, kQualityLevelMax = 3;

// The engine's window modes, its FullscreenMode values. The game's page
// offers Fullscreen (ON) and Windowed (OFF); Borderless is a window the size
// of the screen, drawn at the screen's resolution.
enum class GameWindowMode : uint8_t { Fullscreen,
                                      Borderless,
                                      Windowed,
                                      Count };

struct GameGraphics {
    int width = 0, height = 0;
    GameWindowMode window = GameWindowMode::Windowed;
    GamePreset preset = GamePreset::Low;
    std::array<int, static_cast<size_t>(GameQualityGroup::Count)> group{};
};

bool GameGraphicsRead(GameGraphics* out);
// Presses: a step through the sizes the game's page offers (the display's
// modes), through the presets, or through a group's levels, none wrapping.
void GameGraphicsStepResolution(int delta);
void GameGraphicsStepWindowMode(int delta);
void GameGraphicsStepPreset(int delta);
void GameGraphicsStepGroup(GameQualityGroup group, int delta);

// Motion blur, which the game's pages leave out: off holds the engine's
// r.MotionBlurQuality at 0 (polarity.ini [graphics] motion_blur, on by
// default). It shows only at Post-Processing High and Max.
bool GameMotionBlur();
void GameMotionBlurToggle();

// Research (`cvar`): logs a console variable, after setting it if `value`
// is given (as the console would).
void GameCvarResearch(const std::string& name, const std::string& value);

} // namespace sfv::mod
