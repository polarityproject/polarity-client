#pragma once
// Extra Battles' screens (docs/extra-battles.md): the fight list the hub
// opens, with the focused fight in a pane beside it, and the result over a
// finished fight (Retry or Back). Render thread, inside an ImGui frame.

#include "core/extra_battles.h"
#include "mod/hub_screen.h"

#include <string>

namespace sfv::mod {

struct ExtraBattlesLive {
    std::string chara;      // the player's fighter (My Character's pick)
    std::string charaName;  // its name in the game's language
    bool launching = false; // a fight loads: the screen stays until its battle starts
};

struct ExtraBattlesInput {
    bool back = false;
    bool fighter = false;             // X: the fighter pick (My Character)
    const eb::Fight* fight = nullptr; // A: this fight
};

void ExtraBattlesShow();
void ExtraBattlesHide();
bool ExtraBattlesOpen();
// The hub tile's line: "3 of 13 cleared".
std::string ExtraBattlesInfo();
// A fight's name in the game's language (strings.tsv eb.fight.<key>).
std::string ExtraBattleName(const eb::Fight& f);
void ExtraBattlesDraw(const HubFonts& f, const ExtraBattlesLive& live, bool takeInput, ExtraBattlesInput* in);

// Over a decided Extra Battle (ExtraBattleNow().finished): the result, A to
// fight again, B back to the list. Draws nothing otherwise. True while it
// is up (or its screen goes to black for the next scene).
bool ExtraBattleResultDraw(const HubFonts& f, bool takeInput);
// The result is up: the game reads no input (any thread).
bool ExtraBattleResultUp();

} // namespace sfv::mod
