#include "mod/extra_battle.h"

#include "mod/battle_setup.h"
#include "mod/flow.h"
#include "mod/log.h"

#include <windows.h>

#include <cstring>
#include <mutex>
#include <vector>

namespace sfv::mod {

namespace {

// ExtraBattleInitMessage (0x200 bytes; the game fills it at rva 0x5F14F6
// from CFN's battle list). polarity-notes plans/extra-battles/feasibility.md
// has the whole map.
namespace msg {
constexpr size_t kTitle = 0x40; // FString, on the READY banner
// RuleType: 0 lets a time out with more health clear the fight; 1 (every
// fight's "KO your opponent!") makes a time out a loss (match flags 0x203,
// rva 0x5F3C78; tested on the Deck).
constexpr size_t kRuleType = 0xF0;
constexpr uint32_t kRuleKoOnly = 1;
constexpr size_t kStage = 0x118, kRound = 0x11C, kTimeLimit = 0x120;
constexpr size_t kPlayerChara = 0x138, kPlayerCostume = 0x13C, kPlayerColor = 0x140, kPlayerVersion = 0x144;
constexpr size_t kPlayerGauges = 0x148; // GaugeRules' six ints
constexpr size_t kPlayerBoost = 0x160;  // float
constexpr size_t kPlayerVTrigger = 0x188, kPlayerVSkill = 0x190;
constexpr size_t kEnemyChara = 0x194, kEnemyCostume = 0x198, kEnemyColor = 0x19C, kEnemyVariation = 0x1A0;
constexpr size_t kEnemyScale = 0x1A4, kEnemyAi = 0x1A8, kEnemyVersion = 0x1AC;
constexpr size_t kEnemyGauges = 0x1B0;
constexpr size_t kEnemyBoost = 0x1C8; // int
constexpr size_t kSize = 0x200;

// The int and float fields research may write: bgm type, rule type, the
// stage block, both sides' fields (not the FStrings and TArrays between).
constexpr bool PlainField(size_t off) {
    return off % 4 == 0 && (off == 0xC8 || (off >= 0xF0 && off < 0xF8) || (off >= 0x118 && off < 0x168) ||
                            (off >= 0x188 && off < 0x1D0) || (off >= 0x1F0 && off < kSize));
}
} // namespace msg

constexpr const char* kSetupState = "ExtraBattleSetupState";
constexpr const char* kBattleState = "ExtraBattleState";

std::mutex g_mutex;
std::wstring g_panelPath;
std::vector<std::pair<uint32_t, uint32_t>> g_overrides;
// The last start, for Retry.
const eb::Fight* g_lastFight = nullptr;
ExtraBattlePick g_lastPick;
std::wstring g_lastTitle;
ExtraBattleState g_state;
bool g_active = false; // started; until its battle is decided or left
bool g_returnPending = false;
bool g_inBattle = false; // the started fight's battle scene was reached
int g_fightTicks = 0;
// polarity.panel.ini's records, read once and kept with each new one.
std::map<std::string, uint32_t> g_records;
bool g_recordsRead = false;

// A record's digits, read from the ini as wide text.
std::string ReadRecordText(const std::wstring& path, const std::string& key) {
    wchar_t text[32] = {};
    GetPrivateProfileStringW(L"extra_battles", std::wstring(key.begin(), key.end()).c_str(), L"", text, 32, path.c_str());
    std::string out;
    for (const wchar_t* c = text; *c; c++) out += *c < 0x80 ? static_cast<char>(*c) : '?';
    return out;
}

void Put32(uint8_t* m, size_t off, uint32_t v) { std::memcpy(m + off, &v, sizeof(v)); }

// The player's boost value is a float the setup truncates, the CPU's an int.
void PutGauges(uint8_t* m, size_t at, size_t boostAt, bool floatBoost, const eb::GaugeRules& g) {
    const int values[] = {g.vital, g.ca, g.v, g.vTimer, g.rule1D, g.boostType};
    for (size_t i = 0; i < std::size(values); i++) Put32(m, at + i * 4, static_cast<uint32_t>(values[i]));
    const float asFloat = static_cast<float>(g.boost);
    if (floatBoost) std::memcpy(m + boostAt, &asFloat, sizeof(asFloat));
    else Put32(m, boostAt, static_cast<uint32_t>(g.boost));
}

bool Fill(uint8_t* m, const eb::Fight& f, const ExtraBattlePick& p, const std::wstring& title) {
    const int playerId = FlowCharaUniqueId(p.code), enemyId = FlowCharaUniqueId(f.chara);
    const int stage = FlowStageIndex(f.stage);
    if (playerId < 0 || enemyId < 0 || stage < 0) {
        Log("extra battle: %s not started (player %s id %d, opponent %s id %d, stage %s index %d)", f.key, p.code.c_str(), playerId,
            f.chara, enemyId, f.stage, stage);
        return false;
    }
    if (!title.empty()) FlowSetFString(m + msg::kTitle, title);
    Put32(m, msg::kRuleType, msg::kRuleKoOnly);
    Put32(m, msg::kStage, static_cast<uint32_t>(stage));
    Put32(m, msg::kRound, static_cast<uint32_t>(f.rounds));
    Put32(m, msg::kTimeLimit, static_cast<uint32_t>(f.timeLimit));
    Put32(m, msg::kPlayerChara, static_cast<uint32_t>(playerId));
    Put32(m, msg::kPlayerCostume, static_cast<uint32_t>(p.costume));
    Put32(m, msg::kPlayerColor, static_cast<uint32_t>(p.color));
    Put32(m, msg::kPlayerVersion, static_cast<uint32_t>(FlowFinalCharaVersion(p.code)));
    PutGauges(m, msg::kPlayerGauges, msg::kPlayerBoost, true, {});
    Put32(m, msg::kPlayerVTrigger, static_cast<uint32_t>(p.vtrigger));
    Put32(m, msg::kPlayerVSkill, static_cast<uint32_t>(p.vskill));
    Put32(m, msg::kEnemyChara, static_cast<uint32_t>(enemyId));
    Put32(m, msg::kEnemyCostume, static_cast<uint32_t>(f.costume));
    Put32(m, msg::kEnemyColor, static_cast<uint32_t>(f.color));
    Put32(m, msg::kEnemyVariation, 0);
    Put32(m, msg::kEnemyScale, 1); // normal size (0 and 100 broke the fight)
    Put32(m, msg::kEnemyAi, static_cast<uint32_t>(eb::AiLevel(f.difficulty)));
    Put32(m, msg::kEnemyVersion, static_cast<uint32_t>(f.version));
    PutGauges(m, msg::kEnemyGauges, msg::kEnemyBoost, false, f.opponent);
    std::lock_guard lock(g_mutex);
    for (const auto& [off, bits] : g_overrides) {
        if (msg::PlainField(off)) Put32(m, off, bits);
    }
    return true;
}

void StartOnGameThread(const eb::Fight* fight, ExtraBattlePick pick, std::wstring title) {
    uint8_t* m = static_cast<uint8_t*>(FlowNewSceneMessage("ExtraBattleInitMessage"));
    if (!m || !Fill(m, *fight, pick, title)) {
        std::lock_guard lock(g_mutex);
        g_active = false;
        g_state.failed = true;
        return;
    }
    Log("extra battle: %s: %s costume %d color %d against %s costume %d color %d version %d, AI %d, stage %s%s", fight->key,
        pick.code.c_str(), pick.costume, pick.color, fight->chara, fight->costume, fight->color, fight->version,
        eb::AiLevel(fight->difficulty), fight->stage, ExtraBattleOverridesText().c_str());
    FlowChangeSceneWith(kSetupState, m);
}

} // namespace

bool ExtraBattleStart(const eb::Fight& fight, const ExtraBattlePick& player, const std::wstring& title, const char* why) {
    if (FlowCharaIndex(player.code) < 0 || FlowCharaIndex(fight.chara) < 0) {
        Log("extra battle: %s not started: unknown fighter (%s, %s)", fight.key, player.code.c_str(), fight.chara);
        return false;
    }
    {
        std::lock_guard lock(g_mutex);
        g_lastFight = &fight;
        g_lastPick = player;
        g_lastTitle = title;
        g_state = {};
        g_state.key = fight.key;
        g_active = true;
        g_inBattle = false;
        g_fightTicks = 0;
    }
    // The message carries both fighters; a pending Polarity setup would turn
    // the fight into a versus (its full apply writes controls, timer, rounds).
    BattleSetupClearPending();
    FlowSetPendingStage("");
    FlowSetHoldExtraBattleResults(true);
    Log("extra battle: %s (%s): preloading %s and %s", fight.key, why, player.code.c_str(), fight.chara);
    std::vector<PreloadPick> picks = {{player.code, player.costume, -1}, {fight.chara, fight.costume, fight.version}};
    const eb::Fight* f = &fight;
    FlowPreloadCharacters(std::move(picks), [f, player, title] { StartOnGameThread(f, player, title); }, why);
    return true;
}

bool ExtraBattleRetry() {
    const eb::Fight* fight;
    ExtraBattlePick pick;
    std::wstring title;
    {
        std::lock_guard lock(g_mutex);
        fight = g_lastFight;
        pick = g_lastPick;
        title = g_lastTitle;
    }
    return fight && ExtraBattleStart(*fight, pick, title, "retry");
}

void ExtraBattleBack() {
    {
        std::lock_guard lock(g_mutex);
        g_active = false;
        g_returnPending = true;
    }
    FlowSetHoldExtraBattleResults(false);
    FlowChangeScene("MainMenuState");
}

ExtraBattleState ExtraBattleNow() {
    std::lock_guard lock(g_mutex);
    ExtraBattleState s = g_state;
    s.running = g_active && !s.finished;
    return s;
}

bool ExtraBattleTakeReturn() {
    if (FlowCurrentScene() != "MainMenuState") return false;
    {
        std::lock_guard lock(g_mutex);
        // Back, or the game's own way out (its pause menu) after the battle.
        const bool pending = g_returnPending || (g_active && g_inBattle);
        g_returnPending = false;
        if (!pending) return false;
        g_active = false;
        g_inBattle = false;
    }
    FlowSetHoldExtraBattleResults(false);
    return true;
}

void ExtraBattleTick() {
    {
        std::lock_guard lock(g_mutex);
        if (!g_active || g_state.finished) return;
    }
    if (FlowCurrentScene() != kBattleState) return;
    int ticks;
    {
        std::lock_guard lock(g_mutex);
        g_inBattle = true;
        if (FlowRoundInFight()) g_fightTicks++;
        ticks = g_fightTicks;
    }
    // Decided once the round's end is followed (code 8, the KO's pose; the
    // round history is written by then). Its fight must have run in this
    // battle: the last battle's codes stay until the new one resets them.
    constexpr int32_t kRoundEndFollows = 8;
    if (!ticks || (FlowLastRoundCode() < kRoundEndFollows && !FlowMatchDecided())) return;
    std::vector<RoundResult> rounds;
    uint8_t wins[2] = {};
    const bool read = FlowReadRoundResults(&rounds, wins);
    std::string key;
    uint32_t ms = 0;
    bool cleared = false;
    {
        std::lock_guard lock(g_mutex);
        g_state.finished = true;
        g_state.cleared = cleared = read && wins[0] > wins[1];
        g_state.ms = ms = eb::FramesToMs(g_fightTicks);
        key = g_state.key;
        if (cleared && !g_panelPath.empty()) {
            const std::wstring wkey(key.begin(), key.end());
            uint32_t best = 0;
            if (!eb::ParseRecord(ReadRecordText(g_panelPath, key), &best) || ms < best) {
                g_state.newRecord = true;
                WritePrivateProfileStringW(L"extra_battles", wkey.c_str(), std::to_wstring(ms).c_str(), g_panelPath.c_str());
                g_records[key] = ms;
            }
        }
    }
    Log("extra battle: %s %s in %s (%d fight ticks, rounds %d-%d%s)", key.c_str(), cleared ? "cleared" : "lost",
        eb::FormatClearTime(ms).c_str(), ticks, wins[0], wins[1], read ? "" : ", rounds not read");
}

void ExtraBattleSetPanelPath(const std::wstring& path) {
    std::lock_guard lock(g_mutex);
    g_panelPath = path;
}

std::map<std::string, uint32_t> ExtraBattleRecords() {
    std::lock_guard lock(g_mutex);
    if (!g_recordsRead && !g_panelPath.empty()) {
        g_recordsRead = true;
        for (const eb::Fight& f : eb::Fights()) {
            uint32_t ms = 0;
            if (eb::ParseRecord(ReadRecordText(g_panelPath, f.key), &ms)) g_records[f.key] = ms;
        }
    }
    return g_records;
}

void ExtraBattleSetOverride(uint32_t offset, uint32_t bits) {
    std::lock_guard lock(g_mutex);
    for (auto& [off, value] : g_overrides) {
        if (off == offset) {
            value = bits;
            return;
        }
    }
    g_overrides.emplace_back(offset, bits);
}

void ExtraBattleClearOverrides() {
    std::lock_guard lock(g_mutex);
    g_overrides.clear();
}

std::string ExtraBattleOverridesText() {
    std::lock_guard lock(g_mutex);
    std::string text;
    for (const auto& [off, bits] : g_overrides) {
        char one[40];
        std::snprintf(one, sizeof(one), " +0x%X=%d", off, static_cast<int>(bits));
        text += one;
    }
    return text.empty() ? "" : ", overrides" + text;
}

} // namespace sfv::mod
