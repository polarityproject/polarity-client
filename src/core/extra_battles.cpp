#include "core/extra_battles.h"

#include <charconv>
#include <cstdio>

namespace sfv::eb {

namespace {

// Every fight: one round, 99 counting down (TimeLimit 2), as every video of
// them shows. Gauge rule values are the game's (Training's mapping, rva
// 0x4A8780): CA 2 and V 3 start full, V-Timer 3 never drains; CA 4 and V 6
// never fill (tested on the Deck: no gain while landing and taking hits).
// Sources per fight are in polarity-notes plans/extra-battles (catalog, In
// scope sheet).
constexpr GaugeRules kStartFull{0, 2, 3, 0, 0, 0, 0};
constexpr GaugeRules kStartFullNoDrain{0, 2, 3, 3, 0, 0, 0};
constexpr GaugeRules kNeverFill{0, 4, 6, 0, 0, 0, 0};

// A line of every spec row in the game's English.
constexpr std::string_view kEnglishRule = "Defeat the opponent to get the Clear Reward.";

const std::vector<Fight> kFights = {
    // Boss battles, all Extremely Hard. Shin Akuma, Shin-Bison and Shadow
    // keep V-Trigger from their movesets; Necalli's never drains; The
    // Master's CA fills fast from his moveset; Shadow Lady starts empty.
    {"shin_akuma", Set::Boss, "Z21", 3, 100, 500, Difficulty::ExtremelyHard, "S01", 1, 2, kStartFull, 0, 0},
    {"shin_bison", Set::Boss, "VEG", 0, 0, 500, Difficulty::ExtremelyHard, "S02", 1, 2, kStartFull, 0, 0},
    {"shadow", Set::Boss, "NSH", 8, 0, 500, Difficulty::ExtremelyHard, "BOS", 1, 2, kStartFull, 0, 0},
    {"shadow_lady", Set::Boss, "CNL", 23, 0, 500, Difficulty::ExtremelyHard, "BOS", 1, 2, {}, 0, 0},
    {"ultra_heavyweight", Set::Boss, "ZGF", 0, 0, 500, Difficulty::ExtremelyHard, "RUS", 1, 2, kNeverFill, 0, 0},
    {"triggered_necalli", Set::Boss, "NCL", 0, 0, 500, Difficulty::ExtremelyHard, "NZL", 1, 2, kStartFullNoDrain, 0, 0},
    {"the_master", Set::Boss, "RYU", 0, 0, 500, Difficulty::ExtremelyHard, "NZ1", 1, 2, {}, 0, 0},
    // Shadaloo soldiers: costume 1 is the metal body; color 0 gold (version
    // 500), color 1 silver (version 501, more health). High Roller Casino.
    {"grunt_gold", Set::Shadaloo, "AS1", 1, 0, 500, Difficulty::Normal, "LVS", 1, 2, {}, 14, 2},
    {"soldier_gold", Set::Shadaloo, "AS4", 1, 0, 500, Difficulty::Hard, "LVS", 1, 2, {}, 16, 2},
    {"elite_gold", Set::Shadaloo, "AS6", 1, 0, 500, Difficulty::VeryHard, "LVS", 1, 2, {}, 17, 2},
    {"grunt_silver", Set::Shadaloo, "AS1", 1, 1, 501, Difficulty::Normal, "LVS", 1, 2, {}, 19, 4},
    {"soldier_silver", Set::Shadaloo, "AS4", 1, 1, 501, Difficulty::Hard, "LVS", 1, 2, {}, 21, 4},
    {"officer_silver", Set::Shadaloo, "AS6", 1, 1, 501, Difficulty::VeryHard, "LVS", 1, 2, {}, 22, 4},
};

} // namespace

const std::vector<Fight>& Fights() { return kFights; }

const Fight* FindFight(std::string_view key) {
    for (const Fight& f : kFights) {
        if (key == f.key) return &f;
    }
    return nullptr;
}

std::vector<const Fight*> FightsOf(Set set) {
    std::vector<const Fight*> out;
    for (const Fight& f : kFights) {
        if (f.set == set) out.push_back(&f);
    }
    return out;
}

int AiLevel(Difficulty d) {
    // Polarity's numbers (the live ones came from the server): Normal 5, Hard 7,
    // Very Hard and Extremely Hard 8, the boss movesets doing the rest. The
    // game's setup takes 1 to 8 (rva 0x5F310D).
    switch (d) {
        case Difficulty::Normal: return 5;
        case Difficulty::Hard: return 7;
        case Difficulty::VeryHard:
        case Difficulty::ExtremelyHard: return 8;
    }
    return 5;
}

std::string FormatClearTime(uint32_t ms) {
    char text[24];
    std::snprintf(text, sizeof(text), "%u:%02u.%02u", ms / 60000, ms / 1000 % 60, ms / 10 % 100);
    return text;
}

bool ParseRecord(std::string_view text, uint32_t* ms) {
    uint32_t v = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc() || end != text.data() + text.size() || v == 0) return false;
    *ms = v;
    return true;
}

std::string FlavorLines(std::string_view text, int lines) {
    if (text.find(kEnglishRule) == std::string_view::npos) return "";
    // Paragraphs, split at blank lines.
    std::vector<std::vector<std::string_view>> paragraphs(1);
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (!line.empty()) paragraphs.back().push_back(line);
        else if (!paragraphs.back().empty()) paragraphs.emplace_back();
        at = end + 1;
    }
    if (paragraphs.back().empty()) paragraphs.pop_back();
    // A Difficulty block first: its label and value alone in a paragraph,
    // then the flavor. (A gold soldier's flavor is 2 lines too, then the
    // one-line "Defeat the opponent..." paragraph.)
    if (lines <= 0 || paragraphs.empty()) return "";
    const size_t flavor = paragraphs.size() > 1 && paragraphs[0].size() == 2 && static_cast<int>(paragraphs[1].size()) >= lines ? 1 : 0;
    // The rule and reward lines follow the flavor: in its paragraph (the
    // silver rows have no blank lines) or in the next ones.
    const int have = static_cast<int>(paragraphs[flavor].size());
    if (have < lines || (have == lines && paragraphs.size() <= flavor + 1)) return "";
    const std::vector<std::string_view>& all = paragraphs[flavor];
    // The game breaks its lines for its own panel: one paragraph here.
    std::string out(all[0]);
    for (int i = 1; i < lines; i++) {
        out += ' ';
        out += all[i];
    }
    return out;
}

uint32_t FramesToMs(int frames) { return frames <= 0 ? 0 : static_cast<uint32_t>((static_cast<uint64_t>(frames) * 1000 + 30) / 60); }

} // namespace sfv::eb
