#pragma once
// The game's battle settings: who plays what, in which costume and colour,
// with which V-Skill, V-Trigger and V-Comment, on which stage.
//
// Path: engine global (rva 0x3D878C8) -> +0x1E0 game instance ->
// vtable[0x238/8]() = battle-setting object; its +0x30 points at the battle
// data block, which starts with match fields and holds four player records of
// 0x590 bytes (record i at block + i*0x590, fields below relative to that).
// Local Versus fills the block from the menus; a match setup written into it
// when character select ends (BattleSetting::CheckPlayers) and again when the
// battle actor reads it (before assets load) replaces the menu choices.

#include "core/game.h"
#include "core/look.h"
#include "core/pick_check.h"
#include "mod/image.h"

#include <cstdint>
#include <string>
#include <vector>

namespace sfv::mod {

namespace battledata {
constexpr uint32_t kMode = 0x00; // int, 1 = local Versus, 2 = Training (3 when a jump builds the data from defaults)
constexpr int32_t kTrainingMode = 2;
constexpr uint32_t kRounds = 0x04; // int
// int, the match's round count (KWBattleSetting's DefaultBattleSpec.Rounds,
// copied in at rva 0x7C43F5; 3 in local Versus). Each hit's damage gauge
// gain is divided by it (rva 0x36D423). The setting is save data, so a game
// left on another count (1 on two testers' machines) keeps it.
constexpr uint32_t kSpecRounds = 0x08;
constexpr uint32_t kTimer = 0x0C;      // int, frames (99 s = 5940)
constexpr uint32_t kVersusFlag = 0x40; // int, 1 in local Versus, 0 in the defaults
// int, the stage's index in the game's stage table (flow_specs.cpp FlowStageIndex).
// This block is also the battle situation's data (situation:: below), and
// this is its StageIndex. +0x60 is the matches played (situation::
// kBattleCount), not the stage.
constexpr uint32_t kStage = 0x54;
constexpr uint32_t kRecordStride = 0x590;
// char[16], the stage's code ("CHN"; the copy at rva 0x2F0024 moves 16
// bytes). The menus set it (a KWBattleSpec setter, rva 0x7CAB90); a battle
// built from another battle's results gets fresh data with it empty. Each
// battle pawn's setup (rva 0x4EB2B0, the name read by 0x7B6500) looks up
// its CharaStageData (pawn +0x580, DA_<chara>_Stage_<stage>) by it: none
// without it, so no stage transition at a KO, and the round's end waits
// differently (flow_rounds.cpp kKoWaitState).
constexpr uint32_t kStageName = 0x16D0;
constexpr size_t kStageNameSize = 16;
constexpr uint32_t kCharaCode = 0x90; // char[4] + wchar_t[4], e.g. "KEN"
constexpr uint32_t kCharaVersion = 0x9C;
constexpr uint32_t kCostume = 0xB0;
constexpr uint32_t kColor = 0xB4;   // 0-based
constexpr uint32_t kComment = 0xD4; // -1 = Auto
constexpr uint32_t kVariation = 0xD8;
constexpr uint32_t kVTrigger = 0xDC;
constexpr uint32_t kCriticalArt = 0xE0;
constexpr uint32_t kVSkill = 0xE4;
// int, 0-4 (SetHandicap, rva 0x7C7CF0): 0 in local Versus. Save data like the
// round count; it changes the damage a player takes.
constexpr uint32_t kHandicap = 0xEC;
// int, EKWVoiceLanguageId: 0 Japanese, 1 English (KWBattlePlayerSetting
// SetVoiceLanguage, rva 0x7CB170). The menus' character select sets it from
// the player's Sound options; a jump's defaults leave 0. The character's
// setup (rva 0x353E00) passes it to 0x352FB0, which picks its voice set.
constexpr uint32_t kVoiceLanguage = 0xF0;
// From KWBattlePlayerSetting's setters (rva 0x7C8880 and on): the wins and
// the win streak the battle starts the player with (the battle's "Wins"
// counter and the results screen's "Wins" / "Win Streak" count on from
// them), who controls the player (EKWCtrlType; 0 a pad, 3 the CPU: the
// defaults a jump builds make P2 a CPU) and with which pad (the input
// manager's pad 0 or 1, rva 0x443D20).
// The player's Fighter Profile, copied in by the menus for a player at a pad
// (a CPU's record has an empty name, -1, -1 and 0): the name (char[32]; the
// HUD shows the character's name when it is empty), the title the HUD's
// title plate shows, the league its rank icon shows, and a count the HUD
// does not show on its own (53 on a Bronze profile; likely league points).
constexpr uint32_t kProfileName = 0x1E0;
constexpr size_t kProfileNameSize = 32;
constexpr uint32_t kProfileTitle = 0x204;
constexpr uint32_t kProfileLeague = 0x208;
constexpr uint32_t kProfilePoints = 0x20C;
constexpr uint32_t kWins = 0x210;
constexpr uint32_t kWinStreak = 0x214;
constexpr uint32_t kCtrlType = 0x21C;
constexpr uint32_t kPadId = 0x220;
// The costume's dress state per round (8 ints; the menus' held-button
// variant), and whether the battle uses them (rva 0x7C71C0, 0x7CB080).
constexpr uint32_t kDressStates = 0x1A8;
constexpr uint32_t kUseDressState = 0x1DC;
// Per-character unique params (8 ints; SetUniqueParam, rva 0x7CB050): index 2
// = 2 is Urien's thong (the game sets it so for URN, rva 0x5C22F7), index 0
// = 1 Akira's helmet off on her Story costume.
constexpr uint32_t kUniqueParams = 0x128;
} // namespace battledata

// The battle situation (KWBattleSituation: the battle setting's +0x48, its
// data at +0x28), from its setters (rva 0x7C8840 and on): the matches played
// before this one (SetInitialBattleCount). Only Blueprints read it, as the
// battle starts: the results screen's Win Ratio is the wins after the match
// over this count + 1 (tested: 1 win with a count of 3 read 25%).
namespace situation {
constexpr uint32_t kObject = 0x48;
constexpr uint32_t kData = 0x28;
constexpr uint32_t kBattleCount = 0x60;
} // namespace situation

bool BattleSetupInstall(const GameImage& image);

// The battle data block, or nullptr outside the menus/battle that use it.
uint8_t* BattleData();
bool BattleSetupRead(MatchSetup* out);
// `picksOnly`: the players' picks and the stage, leaving the mode, rules,
// controllers and wins as Training's loader set them (or writing Training's
// when the data came from defaults).
bool BattleSetupApply(const MatchSetup& setup, bool picksOnly = false);

// Applied by the hooks the next time a battle is set up, until cleared.
void BattleSetupSetPending(const MatchSetup& setup, bool picksOnly = false);
void BattleSetupClearPending();
bool BattleSetupHasPending();
// Research: a SetUniqueParam value (player 0/1, index 0-7; -1 clears) for
// the next battles.
void BattleSetupSetUniqueParam(int player, int index, int value);
// Testing: the +0x08 round count BattleSetupApply writes, as a game that kept
// another count would (0: the match's own, from its rules).
void BattleSetupSetRoundsForTest(int rounds);
// Counts battle setups seen (CheckPlayers calls) and battles created
// (ReadSettings calls), to notice a jump into battle happened.
int BattleSetupCount();
int BattleSetupCreations();

std::string BattleSetupDescribe(const MatchSetup& setup);
void BattleSetupLog(const char* when);

// The same-look rule's view of the game's data (core/look.h): Eleven is a
// fighter in its 0C costume, the other Eleven wears its color 2 (bronze),
// and a costume's colors are listed as the select screen lists them.
LookRules BattleSetupLookRules();
// Eleven plays a fighter in its 0C costume (the silver model).
bool BattleSetupIsEleven(const PlayerSetup& p);

// Whether character table entry `index` is a fighter: random select,
// dummies, helpers and event characters are not. A name the game has not
// loaded yet does not count against it.
bool BattleSetupIsFighter(int index);
// The color ids of a costume as the select screen lists them (EX colors,
// 100.., after the rest); empty when not known.
std::vector<int> BattleSetupColorIds(int index, int costume);

// This game's tables for core/pick_check.h. Not from the game thread: a
// character's V-Comments may load there first (FlowVCommentNames).
PickTables BattleSetupPickTables();
// Testing (pickcheck): runs every pick the select screen offers, with every
// color, the last V-Skill, V-Trigger and V-Comment and all its variants, and
// every selectable stage through the check, and logs what it refused. Not
// from the game thread.
void BattleSetupLogPickCheck();

} // namespace sfv::mod
