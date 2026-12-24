#pragma once
// Extra Battles (docs/extra-battles.md): starts a fight of core/extra_battles.h
// in the game's own offline Extra Battle scene, watches its result and keeps
// the records.

#include "core/extra_battles.h"

#include <cstdint>
#include <map>
#include <string>

namespace sfv::mod {

// The player's fighter. Color is the color id (as PlayerSetup::color).
struct ExtraBattlePick {
    std::string code;
    int costume = 0;
    int color = 0;
    int vskill = 0;   // 0-based
    int vtrigger = 0; // 0-based
};

// Preloads both fighters, then starts the fight: a new init message of the
// game's Extra Battle scene, filled from `fight` and `player`. `title` shows
// on the READY banner. Clears any pending Polarity battle setup first. False
// when a fighter is not in this game. `why` names the caller in the log.
bool ExtraBattleStart(const eb::Fight& fight, const ExtraBattlePick& player, const std::wstring& title, const char* why);
// The last fight again, with the same fighter.
bool ExtraBattleRetry();
// Back to the main menu; the hub opens on Extra Battles.
void ExtraBattleBack();

// The fight started last. `running`: in its battle and not decided yet.
struct ExtraBattleState {
    std::string key;
    bool running = false;
    bool finished = false;
    bool cleared = false;
    bool newRecord = false;
    bool failed = false; // the start found no fighter or stage: no battle comes
    uint32_t ms = 0;     // the fight's length, "FIGHT!" to the KO
};

ExtraBattleState ExtraBattleNow();
// True once, on the main menu after a fight started from Polarity: the hub
// opens on Extra Battles again (Back, or the game's own way out).
bool ExtraBattleTakeReturn();

// Game thread, each battle tick (sfv_game.cpp): counts the fight's ticks and
// reads the result when the match is decided.
void ExtraBattleTick();

// Records: polarity.panel.ini [extra_battles] <key>=<best clear time ms>,
// read once, then kept as fights set new ones.
void ExtraBattleSetPanelPath(const std::wstring& path);
std::map<std::string, uint32_t> ExtraBattleRecords();

// Research (`eb set <offset hex> <value> [f]`): message field `offset` gets
// `value` (a float with f) after the fill, for every start until `eb reset`.
void ExtraBattleSetOverride(uint32_t offset, uint32_t bits);
void ExtraBattleClearOverrides();
std::string ExtraBattleOverridesText();

} // namespace sfv::mod
