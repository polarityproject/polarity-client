#include "mod/training_select.h"

#include "core/text.h"
#include "mod/battle_setup.h"
#include "mod/flow.h"
#include "mod/log.h"
#include "mod/overlay_internal.h"
#include "mod/select_screen.h"

#include <imgui.h>

#include <algorithm>
#include <random>

namespace sfv::mod {

namespace {

using namespace overlay;

// How long the screen waits, loading, for the new battle.
constexpr double kLaunchSeconds = 60;

enum class Step { Stage,
                  Player,
                  Dummy,
                  Loading };

struct Select {
    Step step = Step::Stage;
    Choices sides[kNumPlayers];
    int stage = kStageRandom, setting = kDefaultSetting;
    int openedFrame = 0;
    float alpha = 0;
    int creations = 0;
    double startedAt = 0;
};

Select g_select;

Choices ChoicesOf(const PlayerSetup& p) {
    Choices c = g_choices;
    const auto it = std::find(g_tables.charas.begin(), g_tables.charas.end(), UnpackCode(p.character));
    if (it != g_tables.charas.end()) {
        c.chara = static_cast<int>(it - g_tables.charas.begin());
        c.costume = p.costume;
        c.color = p.color;
        c.vskill = p.vskill + 1;
        c.vtrigger = p.vtrigger + 1;
        c.variant = p.variation;
        c.comment = p.comment;
        c.elevenAs = -1;
    }
    c.pick = true;
    PickValid(c);
    return c;
}

PlayerSetup PickOf(Choices& c) {
    if (IsEleven(c.chara)) return ElevenPick(c);
    PlayerSetup p;
    p.character = PackCode(g_tables.charas[c.chara].c_str());
    p.costume = static_cast<uint16_t>(c.costume);
    p.color = static_cast<uint8_t>(c.color);
    p.vskill = static_cast<uint8_t>(c.vskill - 1);
    p.vtrigger = static_cast<uint8_t>(c.vtrigger - 1);
    p.variation = static_cast<uint8_t>(c.variant);
    p.comment = static_cast<uint8_t>(c.comment);
    return p;
}

// The stage's place on the stage select (kFirstStage + its index, and its
// setting) from its code; random when the select has no such stage.
void StageOf(const std::string& code, int* stage, int* setting) {
    *stage = kStageRandom;
    *setting = kDefaultSetting;
    for (int i = 0; i < static_cast<int>(g_tables.stages.size()); i++) {
        const auto& settings = g_tables.settings[i];
        const auto it = std::find(settings.begin(), settings.end(), code);
        if (g_tables.stages[i] != code && it == settings.end()) continue;
        *stage = kFirstStage + i;
        if (it != settings.end()) *setting = 1 + static_cast<int>(it - settings.begin());
        return;
    }
}

int StageIndexOf(int stage, int setting) {
    if (stage >= kFirstStage && stage - kFirstStage < static_cast<int>(g_tables.stages.size())) {
        const int i = stage - kFirstStage;
        const auto& settings = g_tables.settings[i];
        return FlowStageIndex(setting > 0 && setting <= static_cast<int>(settings.size()) ? settings[setting - 1] : g_tables.stages[i]);
    }
    static std::mt19937_64 rng{std::random_device{}()};
    return FlowRandomStage(rng(), true, g_randomOff);
}

void Launch() {
    Select& s = g_select;
    MatchSetup setup;
    for (int i = 0; i < kNumPlayers; i++) setup.players[i] = PickOf(s.sides[i]);
    const int stage = StageIndexOf(s.stage, s.setting);
    setup.stage = stage < 0 ? kKeepStage : static_cast<uint16_t>(stage);
    s.step = Step::Loading;
    s.creations = BattleSetupCreations();
    s.startedAt = ImGui::GetTime();
    FlowStartTraining(setup, "Training's character select");
}

void ApplyPick(Choices& c, const SelectInput& in) {
    if (in.chara >= 0 && in.chara < static_cast<int>(g_tables.charas.size())) SwitchCharacter(c, in.chara);
    if (in.randomPick) {
        static std::mt19937 rng{std::random_device{}()};
        std::vector<int> fighters;
        for (int i = 0; i < static_cast<int>(g_tables.charas.size()); i++) {
            if (!IsEleven(i) && CharaOwned(i)) fighters.push_back(i);
        }
        if (!fighters.empty()) SwitchCharacter(c, fighters[rng() % fighters.size()]);
    }
    if (in.row >= 0 && in.row < kRowDelay && in.delta) StepRow(c, in.row, in.delta);
    PickValid(c);
}

TrainingSelectState Apply(Choices& c, const SelectInput& in) {
    Select& s = g_select;
    switch (s.step) {
        case Step::Stage:
            if (in.cancel) return TrainingSelectState::Cancelled;
            if (in.stage >= 0) {
                c.stage = in.stage < static_cast<int>(g_tables.stages.size()) ? kFirstStage + in.stage : kStageRandom;
                c.setting = kDefaultSetting;
            }
            if (in.setting >= 0) c.setting = in.setting;
            if (in.lockStage) s.step = Step::Player;
            break;
        case Step::Player:
        case Step::Dummy:
            ApplyPick(c, in);
            if (in.unlockStage) {
                s.step = s.step == Step::Player ? Step::Stage : Step::Player;
                SelectReset();
            } else if (in.ready) {
                if (IsEleven(c.chara)) RollEleven(c);
                if (s.step == Step::Player) {
                    s.step = Step::Dummy;
                    SelectReset();
                } else return TrainingSelectState::Started;
            }
            break;
        case Step::Loading: break;
    }
    return TrainingSelectState::Open;
}

} // namespace

void TrainingSelectOpen(const MatchSetup& current) {
    LoadTables();
    InitChoices();
    Select& s = g_select;
    s = Select{};
    for (int i = 0; i < kNumPlayers; i++) s.sides[i] = ChoicesOf(current.players[i]);
    StageOf(FlowStageCode(current.stage), &s.stage, &s.setting);
    s.openedFrame = ImGui::GetFrameCount();
    SelectSetData(PreviewSelectData());
    SelectReset();
    Log("training select: open (%s against %s)", UnpackCode(current.players[0].character).c_str(),
        UnpackCode(current.players[1].character).c_str());
}

TrainingSelectState TrainingSelectDraw(const HubFonts& f, bool takeInput) {
    Select& s = g_select;
    const bool loading = s.step == Step::Loading;
    const int you = s.step == Step::Dummy || loading ? 1 : 0;
    const Choices keep = g_choices;
    g_choices = s.sides[you];
    g_choices.stage = s.stage;
    g_choices.setting = s.setting;
    NetView v;
    v.you = you;
    v.host = true;
    v.stageLocked = s.step != Step::Stage;
    for (int i = 0; i < kNumPlayers; i++) {
        lobby::Seat& seat = v.seats[i];
        seat.present = true;
        seat.name = i == 0 ? NetLocalPlayerName() : std::string(TR(Str::training_select_dummy));
        seat.ready = loading || (i == 0 && s.step == Step::Dummy);
        seat.hasPick = i != you;
        if (seat.hasPick) seat.pick = PickOf(s.sides[i]);
    }
    SelectLive live = SelectLiveFor(v);
    live.training = true;
    live.bothReady = loading;
    live.loading = loading;
    s.alpha = std::min(1.0f, s.alpha + ImGui::GetIO().DeltaTime / 0.15f);
    SelectInput in;
    SelectDrawLive(SelectFonts{f.strong, f.display, f.body, f.bold}, live, s.alpha, takeInput && !loading && ImGui::GetFrameCount() > s.openedFrame,
                   &in);
    const TrainingSelectState state = Apply(g_choices, in);
    s.sides[you] = g_choices;
    s.stage = g_choices.stage;
    s.setting = g_choices.setting;
    g_choices = keep;
    if (state == TrainingSelectState::Started) Launch();
    if (state == TrainingSelectState::Cancelled) Log("training select: cancelled");
    return loading ? TrainingSelectState::Started : state;
}

bool TrainingSelectLoaded() {
    const Select& s = g_select;
    if (s.step != Step::Loading) return false;
    if (BattleSetupCreations() != s.creations) return true;
    if (ImGui::GetTime() - s.startedAt < kLaunchSeconds) return false;
    Log("training select: no new battle after %.0f s", kLaunchSeconds);
    return true;
}

} // namespace sfv::mod
