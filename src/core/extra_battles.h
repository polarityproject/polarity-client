#pragma once
// Extra Battles (docs/extra-battles.md): the 13 special fights the game's
// offline Extra Battle scene runs, rebuilt from old sources, since CFN no
// longer sends them. Seven bosses and six Shadaloo soldiers. Values are what
// videos of the live fights show; the AI levels are Polarity's (the client has
// only their labels).

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sfv::eb {

enum class Set : uint8_t { Boss,
                           Shadaloo };
enum class Difficulty : uint8_t { Normal,
                                  Hard,
                                  VeryHard,
                                  ExtremelyHard };

// One side's rule fields of the game's ExtraBattleInitMessage. The battle's
// setup (rva 0x5F3881) writes the first five into that side's battle rules
// (vitality rule 0x16, CA gauge 0x18, V-Gauge 0x1A, V-Timer 0x1B, rule 0x1D),
// then a damage boost: type 1 or 2 (0 none) and a whole-number value.
struct GaugeRules {
    int vital = 0, ca = 0, v = 0, vTimer = 0, rule1D = 0, boostType = 0, boost = 0;
};

struct Fight {
    const char* key; // stable: the records' key ("shin_akuma")
    Set set;
    const char* chara;  // opponent code
    int costume, color; // costume menu index, color id (100: Shin Akuma's)
    int version;        // the opponent's BattleResource version (500, 501)
    Difficulty difficulty;
    const char* stage; // stage code
    int rounds;        // the message's Round
    int timeLimit;     // the message's TimeLimit code: 2 is 99 counting down
    GaugeRules opponent;
    int specRow;     // ChallengeExtraBattleSpec ExtraBattleId of its title and
                     // description; 0 for bosses (their titles came from the server)
    int flavorLines; // lines of the spec description kept (soldiers)
};

const std::vector<Fight>& Fights();
const Fight* FindFight(std::string_view key);
// The fights of one set, in the menu's order.
std::vector<const Fight*> FightsOf(Set set);
// The AI level a difficulty plays at (Polarity's numbers).
int AiLevel(Difficulty d);

// A clear time in ms as the menu shows it: "1:05.32" (m:ss.cc).
std::string FormatClearTime(uint32_t ms);
// A record from polarity.panel.ini [extra_battles] ("<ms>"): false if not one.
bool ParseRecord(std::string_view text, uint32_t* ms);
// A soldier's description from its spec row cut to its flavor text: the
// first `lines` lines after any Difficulty block (a paragraph of its label
// and value), joined into one paragraph (the rule and reward lines follow
// them). "" when the text does not have that shape (fewer lines than that
// plus one more), or is not the game's English: the menu is in English only.
std::string FlavorLines(std::string_view text, int lines);
// The round's frames (fight start to the KO) in ms, at 60 frames a second.
uint32_t FramesToMs(int frames);

} // namespace sfv::eb
