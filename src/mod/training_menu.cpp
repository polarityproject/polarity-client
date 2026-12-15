// The Polarity training menu: pages, rows, the leave modal (docs/training-menu.md).

#include "mod/training_menu.h"

#include "core/text.h"
#include "mod/battle_driver.h"
#include "mod/config.h"
#include "mod/flow.h"
#include "mod/frame_meter.h"
#include "mod/hitbox_display.h"
#include "mod/local_input.h"
#include "mod/log.h"
#include "mod/netplay_driver.h"
#include "mod/overlay_internal.h"
#include "mod/rooms_client.h"
#include "mod/training_commands.h"
#include "mod/training_game.h"
#include "mod/training_net.h"
#include "mod/training_pages.h"
#include "mod/training_preview.h"
#include "mod/training_select.h"
#include "mod/ui_kit.h"
#include "mod/ui_sound.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace sfv::mod {

using namespace ui;
using namespace overlay;

namespace {

enum class Page { Basic,
                  Dummy,
                  Gauges,
                  Count };

constexpr int kPageCount = static_cast<int>(Page::Count);

enum class Action { None,
                    Restart,
                    GameMenu,
                    CharaSelect,
                    Defaults,
                    Leave,
                    Swap,
                    FrameMeter,
                    Hitboxes,
                    Sub };

// What closing the menu leads to: the game's menu opens once the pads are let go.
enum class After { Nothing,
                   Restart,
                   GameMenu };

struct Row {
    std::string label, value, hint;
    TrainingOption option = TrainingOption::Count;
    Action action = Action::None;
    int item = -1; // GameMenu: the game's menu item to open
    bool gapBefore = false;
    TrainingSub sub = TrainingSub::None; // Sub: the sub-menu it opens; in a sub-menu, the one it is in
    int subId = 0;                       // in a sub-menu: the row's id there
    bool subSteps = false;
    bool takesKey = false; // a pad button pressed on it is set there
    bool dim = false;
    const char* glyph = nullptr;
};

struct OptionSpec {
    TrainingOption option;
    Str label;
    std::vector<Str> values;
    Str hint;
};

constexpr int kCpuLevels = 8;

const std::vector<OptionSpec>& Specs() {
    using O = TrainingOption;
    static const std::vector<Str> kHealth{Str::training_value_normal, Str::training_value_infinite, Str::training_value_auto, Str::training_value_auto_50,
                                          Str::training_value_auto_25, Str::training_value_normal_50, Str::training_value_normal_25};
    static const std::vector<Str> kCritical{Str::training_value_normal, Str::training_value_max_start, Str::training_value_infinite, Str::training_value_auto,
                                            Str::training_value_stocks_2, Str::training_value_stocks_1};
    static const std::vector<Str> kVGauge{Str::training_value_normal, Str::training_value_max_start, Str::training_value_infinite, Str::training_value_auto};
    static const std::vector<Str> kVTimer{Str::training_value_normal, Str::training_value_min_start, Str::training_value_infinite};
    static const std::vector<Str> kOnOff{Str::common_off, Str::common_on};
    static const std::vector<OptionSpec> specs{
        {O::KeyDisplay, Str::training_row_key_display, kOnOff, Str::training_hint_key_display},
        {O::AttackData, Str::training_row_attack_data, kOnOff, Str::training_hint_attack_data},
        {O::Side, Str::training_row_side, {Str::training_value_left_side, Str::training_value_right_side}, Str::training_hint_side},
        {O::StartPosition, Str::training_row_start_position, {Str::training_value_left_corner, Str::training_value_center, Str::training_value_right_corner}, Str::training_hint_start_position},
        {O::Status, Str::training_row_status, {Str::training_value_dummy, Str::training_value_cpu, Str::training_value_player, Str::training_value_playback}, Str::training_hint_status},
        {O::State, Str::training_row_state, {Str::training_value_stand, Str::training_value_crouch, Str::training_value_jump}, Str::training_hint_state},
        {O::Guard, Str::training_row_guard, {Str::training_value_no_guard, Str::training_value_first_attack, Str::training_value_after_first, Str::training_value_guard_all, Str::training_value_random}, Str::training_hint_guard},
        {O::Recovery, Str::training_row_recovery, {Str::training_value_no_recovery, Str::training_value_normal_recovery, Str::training_value_back_recovery, Str::training_value_random}, Str::training_hint_recovery},
        {O::Counter, Str::training_row_counter, {Str::training_value_normal, Str::common_on, Str::training_value_random}, Str::training_hint_counter},
        {O::Stun, Str::training_row_stun, {Str::training_value_normal, Str::training_value_no_stun, Str::training_value_stun_next}, Str::training_hint_stun},
        {O::CpuLevel, Str::training_row_cpu_level, {}, Str::training_hint_cpu_level},
        {O::Health1P, Str::training_row_health_1p, kHealth, Str::training_hint_health_1p},
        {O::Critical1P, Str::training_row_critical_1p, kCritical, Str::training_hint_critical_1p},
        {O::VGauge1P, Str::training_row_vgauge_1p, kVGauge, Str::training_hint_vgauge_1p},
        {O::VTimer1P, Str::training_row_vtimer_1p, kVTimer, Str::training_hint_vtimer_1p},
        {O::Health2P, Str::training_row_health_2p, kHealth, Str::training_hint_health_2p},
        {O::Critical2P, Str::training_row_critical_2p, kCritical, Str::training_hint_critical_2p},
        {O::VGauge2P, Str::training_row_vgauge_2p, kVGauge, Str::training_hint_vgauge_2p},
        {O::VTimer2P, Str::training_row_vtimer_2p, kVTimer, Str::training_hint_vtimer_2p},
        {O::PlaybackInfo, Str::training_row_playback_info, kOnOff, Str::training_hint_playback_info},
        {O::FrameColor, Str::training_row_frame_color, kOnOff, Str::training_hint_frame_color},
        {O::GuardSwitch, Str::training_row_guard_switch, {Str::training_value_apply, Str::training_value_cancel, Str::training_value_random}, Str::training_hint_guard_switch},
    };
    return specs;
}

const OptionSpec& SpecOf(TrainingOption o) { return Specs()[static_cast<size_t>(o)]; }

int ValueCount(TrainingOption o) {
    const OptionSpec& s = SpecOf(o);
    return s.values.empty() ? kCpuLevels : static_cast<int>(s.values.size());
}

std::string ValueText(TrainingOption o, int v) {
    const OptionSpec& s = SpecOf(o);
    if (s.values.empty()) return TRF(Str::training_value_level, v + 1);
    return TRF(s.values[static_cast<size_t>(std::clamp(v, 0, static_cast<int>(s.values.size()) - 1))]);
}

// The options each page's Restore Defaults puts back.
std::vector<TrainingOption> PageOptions(Page p) {
    using O = TrainingOption;
    switch (p) {
        case Page::Basic: return {O::StartPosition, O::Side, O::AttackData, O::FrameColor, O::KeyDisplay};
        case Page::Dummy: return {O::Status, O::State, O::Guard, O::GuardSwitch, O::Recovery, O::Counter, O::Stun, O::CpuLevel, O::PlaybackInfo};
        default: return {O::Health1P, O::Critical1P, O::VGauge1P, O::VTimer1P, O::Health2P, O::Critical2P, O::VGauge2P, O::VTimer2P};
    }
}

struct State {
    std::atomic<bool> ask{false};
    std::atomic<bool> open{false};
    std::atomic<int> askPage{-1};
    std::atomic<int> askScreen{-1};
    Page page = Page::Basic;
    int focus[kPageCount] = {};
    TrainingOptions options{};
    TrainingOptions before{}; // online: what the menu opened with
    std::atomic<bool> online{false};
    bool leaving = false;
    int leaveChoice = 1;
    std::atomic<bool> releasing{false};
    bool waitUp = false; // the press that opened it is still down
    After after = After::Nothing;
    int gameItem = -1;
    TrainingSub sub = TrainingSub::None; // the sub-menu shown
    int subFocus[static_cast<int>(TrainingSub::Count)] = {};
    float first = 0; // the first row shown when a list is longer than the pane
    TrainingEdits edits;
    std::mutex editsMutex;
    TrainingEdits editsRead; // from the game thread
    std::atomic<bool> editsArrived{false};
    bool launching = false; // the character select's picks are loading
    bool preview = false;   // the Controller Setting's Button Preview is up
    // A recording started from this sub-menu: the menu opens on it again.
    TrainingSub afterRecording = TrainingSub::None;
} g;

std::atomic<int> g_enabled{-1};

bool InRoom() { return RoomsSnapshot().state == RoomsView::State::Room; }

bool OnPause() {
    if (g.open) return true;
    if (TrainingNetGamePause()) return true;
    if (!TrainingMenuEnabled() || BattleCurrentFrameDriver()) return false;
    TrainingOptions o;
    if (!TrainingReadOptions(&o)) return false;
    InputIsolatePads(true);
    g.online = false;
    g.ask = true;
    return true;
}

Row ValueRow(TrainingOption o, const TrainingOptions& options) {
    Row r;
    r.option = o;
    r.label = TR(SpecOf(o).label);
    r.value = ValueText(o, options[static_cast<size_t>(o)]);
    r.hint = TR(SpecOf(o).hint);
    return r;
}

Row ActionRow(Str label, Action a, std::string hint = {}) {
    Row r;
    r.label = TR(label);
    r.action = a;
    r.hint = std::move(hint);
    return r;
}

Row GameRow(Str label, int item, Str hint) {
    Row r = ActionRow(label, Action::GameMenu, TR(hint));
    r.item = item;
    return r;
}

Row SubRow(Str label, TrainingSub sub, Str hint) {
    Row r = ActionRow(label, Action::Sub, TR(hint));
    r.sub = sub;
    return r;
}

std::vector<Row> SubRowsOf(TrainingSub sub) {
    std::vector<Row> rows;
    for (const TrainingSubRow& s : TrainingSubRows(sub, g.edits)) {
        Row& r = rows.emplace_back();
        r.label = s.label;
        r.value = s.value;
        r.hint = s.hint;
        r.glyph = s.glyph;
        r.subSteps = s.steps;
        r.takesKey = s.takesKey;
        r.dim = s.dim;
        r.gapBefore = s.gapBefore;
        r.sub = sub;
        r.subId = s.id;
    }
    return rows;
}

std::vector<Row> RowsOf(Page p, const TrainingOptions& o, bool inRoom, bool online) {
    using O = TrainingOption;
    namespace item = game_menu_item;
    std::vector<Row> rows;
    switch (p) {
        case Page::Basic:
            rows.push_back(ActionRow(Str::training_row_restart, Action::Restart, TR(Str::training_hint_restart)));
            if (online) {
                rows.push_back(ActionRow(Str::training_row_swap, Action::Swap, TR(Str::training_hint_swap)));
                rows.push_back(ActionRow(Str::training_row_characters, Action::CharaSelect, TR(Str::training_hint_characters)));
            }
            if (!online) {
                rows.push_back(SubRow(Str::training_row_version, TrainingSub::Versions, Str::training_hint_version));
                rows.push_back(ActionRow(Str::training_row_chara_select, Action::CharaSelect, TR(Str::training_hint_chara_select)));
            }
            for (O v : {O::StartPosition, O::Side, O::AttackData, O::FrameColor, O::KeyDisplay}) rows.push_back(ValueRow(v, o));
            rows.push_back(SubRow(Str::training_row_command_list, TrainingSub::CommandList, Str::training_hint_command_list));
            rows.push_back(SubRow(Str::training_row_controller, TrainingSub::Controller, Str::training_hint_controller_menu));
            if (online) break;
            rows.push_back(SubRow(Str::training_row_shortcuts, TrainingSub::Shortcuts, Str::training_hint_shortcuts));
            rows.push_back(GameRow(Str::training_row_save_status, item::kSaveState, Str::training_hint_save_status));
            rows.push_back(GameRow(Str::training_row_replay_status, item::kReplayState, Str::training_hint_replay_status));
            break;
        case Page::Dummy:
            rows.push_back(ValueRow(O::Status, o));
            switch (static_cast<TrainingStatus>(o[static_cast<size_t>(O::Status)])) {
                case TrainingStatus::Dummy:
                    for (O v : {O::State, O::Guard, O::GuardSwitch, O::Recovery, O::Counter, O::Stun}) rows.push_back(ValueRow(v, o));
                    rows.push_back(SubRow(Str::training_row_record_wakeup, TrainingSub::RecordWakeup, Str::training_hint_record_wakeup));
                    rows.push_back(SubRow(Str::training_row_record_guard, TrainingSub::RecordGuard, Str::training_hint_record_guard));
                    rows.push_back(SubRow(Str::training_row_set_wakeup, TrainingSub::SetWakeup, Str::training_hint_set_wakeup));
                    rows.push_back(SubRow(Str::training_row_set_guard, TrainingSub::SetGuard, Str::training_hint_set_guard));
                    break;
                case TrainingStatus::Cpu: rows.push_back(ValueRow(O::CpuLevel, o)); break;
                case TrainingStatus::Playback:
                    rows.push_back(SubRow(Str::training_row_recording, TrainingSub::Recording, Str::training_hint_recording));
                    rows.push_back(SubRow(Str::training_row_playback, TrainingSub::Playback, Str::training_hint_playback));
                    rows.push_back(ValueRow(O::PlaybackInfo, o));
                    break;
                default: break;
            }
            break;
        default:
            for (O v : {O::Health1P, O::Critical1P, O::VGauge1P, O::VTimer1P, O::Health2P, O::Critical2P, O::VGauge2P, O::VTimer2P}) rows.push_back(ValueRow(v, o));
            {
                Row& m = rows.emplace_back(ActionRow(Str::settings_meter_label, Action::FrameMeter, TR(Str::settings_meter_line)));
                m.value = TR(FrameMeterInTraining() ? Str::common_shown : Str::common_hidden);
                m.gapBefore = true;
                Row& h = rows.emplace_back(ActionRow(Str::settings_hitboxes_label, Action::Hitboxes, TR(Str::settings_hitboxes_line)));
                h.value = TR(HitboxesInTraining() ? Str::common_shown : Str::common_hidden);
            }
            break;
    }
    rows.push_back(ActionRow(Str::training_row_defaults, Action::Defaults, TR(Str::training_hint_defaults)));
    rows.back().gapBefore = true;
    rows.push_back(ActionRow(online ? Str::training_row_leave_session : inRoom ? Str::training_row_custom_room
                                                                               : Str::training_row_main_menu,
                             Action::Leave,
                             TR(online   ? Str::training_hint_leave_session
                                : inRoom ? Str::training_hint_custom_room
                                         : Str::training_hint_main_menu)));
    return rows;
}

bool Steps(const Row& r) { return r.option != TrainingOption::Count || r.action == Action::FrameMeter || r.action == Action::Hitboxes || r.subSteps; }

// What closing online sends of the sub-menus' edits.
TrainingNetEdits NetEdits() {
    TrainingNetEdits n;
    if (!g.edits.ready) return n;
    n.recordBefore = g.edits.recordBefore.data();
    n.recordAfter = g.edits.record.data();
    n.recordKind = g.edits.recordKind;
    n.recordSlot = g.edits.recordSlot;
    return n;
}

// Online: the changes and the action go to both games through netplay; leaving
// ends the session.
void CloseOnline(TrainingNetAction action, bool leave) {
    g.open = false;
    g.leaving = false;
    g.releasing = true;
    g.after = After::Nothing;
    g.afterRecording = g.edits.ready && g.edits.recordSlot >= 0 && !leave ? g.sub : TrainingSub::None;
    g.sub = TrainingSub::None;
    TrainingNetMenuClosed(g.before, g.options, action, leave ? TrainingNetEdits{} : NetEdits());
    if (g.edits.ready) FlowRunOnGameThread([e = g.edits] { TrainingEditsApply(e, true); });
    Log("training menu: closed online (%s)", leave ? "leaving the session" : action == TrainingNetAction::Restart  ? "restart"
                                                                         : action == TrainingNetAction::Swap       ? "swap"
                                                                         : action == TrainingNetAction::Characters ? "character select"
                                                                                                                   : "resume");
    if (leave) NetLeave();
}

// Applies the options and lets the battle run; `exit` leaves Training instead,
// and the game's menu opens over the battle as it stays paused.
void Close(After after, std::optional<TrainingEvent> exit = std::nullopt) {
    if (g.online && after == After::GameMenu) {
        Log("training menu: the game's screens are offline only");
        return;
    }
    if (g.online) {
        CloseOnline(after == After::Restart ? TrainingNetAction::Restart : TrainingNetAction::Resume, exit.has_value());
        return;
    }
    g.open = false;
    g.leaving = false;
    g.releasing = true;
    g.after = exit ? After::Nothing : after;
    g.afterRecording = g.edits.ready && g.edits.recordSlot >= 0 && !exit ? g.sub : TrainingSub::None;
    g.sub = TrainingSub::None;
    const TrainingOptions o = g.options;
    const TrainingEdits e = g.edits;
    const bool versions = !exit && TrainingEditsNewVersions(e);
    Log("training menu: closed%s", versions                       ? ", Training starts over with the new versions"
                                   : !exit                        ? ""
                                   : *exit == TrainingEvent::Exit ? ", leaving Training"
                                                                  : ", to character select");
    if (versions) FlowStartTraining(TrainingEditsSetup(e), "new versions");
    FlowRunOnGameThread([o, e, exit, after] {
        TrainingWriteOptions(o);
        TrainingEditsApply(e, false);
        if (exit) {
            TrainingSendEvent(*exit);
            return;
        }
        if (after == After::GameMenu) return;
        if (after == After::Restart) TrainingRestart();
        TrainingRequestPause(false);
        if (e.ready && e.recordSlot >= 0) TrainingStartRecording(e.recordKind, e.recordSlot);
    });
}

// The character select's picks are loading: the menu's edits are stored,
// the battle stays paused under the select screen.
void StartLaunch() {
    g.launching = true;
    const TrainingOptions o = g.options;
    TrainingEdits e = g.edits;
    e.recordSlot = -1;
    Log("training menu: Training starts over from the character select");
    FlowRunOnGameThread([o, e] {
        TrainingWriteOptions(o);
        TrainingEditsApply(e, false);
    });
}

// The new battle is made (or the launch gave up: the old one goes on).
void EndLaunch(bool loaded) {
    g.open = false;
    g.leaving = false;
    g.launching = false;
    g.sub = TrainingSub::None;
    g.after = After::Nothing;
    g.releasing = true;
    Log("training menu: closed (%s)", loaded ? "the new battle" : "no new battle");
    if (!loaded) FlowRunOnGameThread([] { TrainingRequestPause(false); });
}

void Step(const Row& r, int delta) {
    if (r.action == Action::FrameMeter) FrameMeterSetInTraining(!FrameMeterInTraining());
    else if (r.action == Action::Hitboxes) HitboxesSetInTraining(!HitboxesInTraining());
    else if (r.subSteps) TrainingSubStep(r.sub, &g.edits, r.subId, delta);
    else {
        const auto i = static_cast<size_t>(r.option);
        const int n = ValueCount(r.option);
        g.options[i] = ((g.options[i] + delta) % n + n) % n;
    }
    UiSoundPlay(UiSound::Step);
}

void Choose(const Row& r) {
    if (r.action == Action::None && r.sub != TrainingSub::None && !r.subSteps) {
        if (r.dim || r.takesKey) return;
        UiSoundPlay(UiSound::Decide);
        const TrainingChoice c = TrainingSubChoose(r.sub, &g.edits, r.subId);
        if (c == TrainingChoice::Close) Close(After::Nothing);
        if (c == TrainingChoice::Preview) {
            TrainingPreviewOpen();
            g.preview = true;
        }
        return;
    }
    switch (r.action) {
        case Action::Sub:
            if (!g.edits.ready) return;
            g.sub = r.sub;
            g.first = 0;
            // The game's Controller Setting opens on Controller Type each time.
            if (g.sub == TrainingSub::Controller) g.subFocus[static_cast<int>(g.sub)] = 0;
            if (g.sub == TrainingSub::CommandList) TrainingCommandsOpen(g.edits.charas, g.edits.charaVersions);
            Log("training menu: sub-menu %d", static_cast<int>(g.sub));
            break;
        case Action::Restart: Close(After::Restart); break;
        case Action::GameMenu:
            g.gameItem = r.item;
            Close(After::GameMenu);
            break;
        case Action::CharaSelect:
            if (g.online) CloseOnline(TrainingNetAction::Characters, false);
            else if (g.edits.ready && g.edits.haveVersions) {
                TrainingSelectOpen(TrainingEditsSetup(g.edits));
                g.sub = TrainingSub::Characters;
                UiSoundPlay(UiSound::Open);
            }
            break;
        case Action::Swap: CloseOnline(TrainingNetAction::Swap, false); break;
        case Action::Defaults: {
            const TrainingOptions d = TrainingDefaults();
            for (TrainingOption o : PageOptions(g.page)) g.options[static_cast<size_t>(o)] = d[static_cast<size_t>(o)];
            const std::vector<Row> rows = RowsOf(g.page, g.options, InRoom(), g.online);
            const auto at = std::find_if(rows.begin(), rows.end(), [](const Row& row) { return row.action == Action::Defaults; });
            g.focus[static_cast<int>(g.page)] = static_cast<int>(at - rows.begin());
            Log("training menu: page %d back to the defaults", static_cast<int>(g.page));
            break;
        }
        case Action::Leave:
            g.leaving = true;
            g.leaveChoice = 1;
            UiSoundPlay(UiSound::Open);
            return;
        default:
            if (Steps(r)) Step(r, 1);
            return;
    }
    UiSoundPlay(UiSound::Decide);
}

// Online the dummy is the other player, so the Dummy page is left out.
bool PageShown(Page p) { return !(g.online && p == Page::Dummy); }

Page TurnPage(Page from, int turn) {
    int i = static_cast<int>(from);
    do i = (i + turn + kPageCount) % kPageCount;
    while (!PageShown(static_cast<Page>(i)));
    return static_cast<Page>(i);
}

bool PadsUp() {
    for (const PadInput& p : g_pads) {
        if (p.buttons || p.lt > XINPUT_GAMEPAD_TRIGGER_THRESHOLD || p.rt > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) return false;
    }
    return true;
}

// The pads stay away from the game until every button is up, so the press
// that closed the menu does not reach it.
void StepRelease() {
    if (!g.releasing || !PadsUp()) return;
    g.releasing = false;
    if (g.online) return;
    InputIsolatePads(false);
    if (std::exchange(g.after, After::Nothing) == After::GameMenu) {
        const int item = std::exchange(g.gameItem, -1);
        FlowRunOnGameThread([item] { TrainingOpenGameMenu(item); });
        Log("training menu: the game's menu, item %d", item);
    }
}

void DrawLeave(const HubFonts& f, ImDrawList* d, bool inRoom) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    ModalSpec m;
    m.w = 560;
    m.h = 44 + 22 + 46 + 24 + 48 + 26 + 48;
    m.x0 = 520;
    m.y0 = (844 - m.h) / 2;
    m.kicker = TR(Str::training_leave_kicker);
    m.glass = Glass::Solid;
    m.prompts = {{"button_a", TR(Str::common_prompt_select)}, {"button_b", TR(Str::training_leave_stay)}};
    int prompt = -1;
    float y = Modal(d, bold, f.body, m, &prompt) + 22;
    const Str title = g.online ? Str::training_leave_title_session : inRoom ? Str::training_leave_title_room
                                                                            : Str::training_leave_title_menu;
    Text(d, f.display, g_v.L(28), g_v.P(548, y), look::kCream, TR(title));
    y += 46 + 24;
    int pressed = -1;
    if (Button(d, bold, 548, y, 802, y + 48, TR(Str::training_leave_leave), g.leaveChoice == 0, true)) pressed = 0;
    if (Button(d, bold, 818, y, 1052, y + 48, TR(Str::training_leave_stay), g.leaveChoice == 1)) pressed = 1;
    if (Left() || Right()) {
        g.leaveChoice = 1 - g.leaveChoice;
        UiSoundPlay(UiSound::Cursor);
    }
    if (pressed >= 0) g.leaveChoice = pressed;
    if (Back() || prompt == 1) {
        g.leaving = false;
        UiSoundPlay(UiSound::Close);
    } else if (Confirm() || pressed >= 0 || prompt == 0) {
        if (g.leaveChoice == 0) {
            UiSoundPlay(UiSound::Decide);
            Close(After::Nothing, TrainingEvent::Exit);
        } else {
            g.leaving = false;
            UiSoundPlay(UiSound::Close);
        }
    }
}

constexpr float kX0 = 470, kX1 = 1130, kY0 = 96, kRowH = 40, kHeadH = 56, kGap = 14, kValueX = 958, kValueHalf = 150;
constexpr int kMostRows = 15;

// The rows from `first` that fit the pane (gaps included); moves `first` so
// the focused row is among them. Returns the row after the last shown.
int FitRows(const std::vector<Row>& rows, int focus, float* first) {
    const float room = kMostRows * kRowH + 2 * kGap;
    const auto lastShown = [&rows, room](int from) {
        float h = 0;
        int i = from;
        for (; i < static_cast<int>(rows.size()); i++) {
            h += (rows[i].gapBefore && i > from ? kGap : 0) + kRowH;
            if (h > room) break;
        }
        return i;
    };
    int from = std::clamp(static_cast<int>(*first), 0, std::max(0, static_cast<int>(rows.size()) - 1));
    if (focus < from) from = focus;
    while (focus >= lastShown(from)) from++;
    *first = static_cast<float>(from);
    return lastShown(from);
}

void DrawHeader(const HubFonts& f, ImDrawList* d) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    Strip(d, kX0 + 2, kY0 + 2, kX1 - 2, kY0 + 44, false);
    if (g.sub != TrainingSub::None) {
        Text(d, bold, g_v.L(16), g_v.P(kX0 + 28, kY0 + 13), look::kGold, TrainingSubTitle(g.sub));
        return;
    }
    Text(d, bold, g_v.L(16), g_v.P(kX0 + 28, kY0 + 13), look::kGold, TR(Str::training_kicker));
    const Str pages[kPageCount] = {Str::training_page_basic, Str::training_page_dummy, Str::training_page_gauges};
    float tx = kX1 - 52;
    Glyph(d, "button_rb", g_v.P(tx, kY0 + 8), g_v.P(tx + 30, kY0 + 38));
    for (int i = kPageCount - 1; i >= 0; i--) {
        if (!PageShown(static_cast<Page>(i))) continue;
        const std::string t = TR(pages[i]);
        tx -= TextW(bold, 18, t) + 22;
        Text(d, bold, g_v.L(18), g_v.P(tx, kY0 + 12), i == static_cast<int>(g.page) ? look::kGold : look::kMuted, t);
    }
    Glyph(d, "button_lb", g_v.P(tx - 40, kY0 + 8), g_v.P(tx - 10, kY0 + 38));
}

// The pad button pressed this frame that a function can be on (4 X ... 11
// RT), or -1.
int PressedPadKey() {
    constexpr ImGuiKey kKeys[] = {ImGuiKey_GamepadFaceLeft, ImGuiKey_GamepadFaceUp, ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight,
                                  ImGuiKey_GamepadL1, ImGuiKey_GamepadR1, ImGuiKey_GamepadL2, ImGuiKey_GamepadR2};
    for (int i = 0; i < static_cast<int>(std::size(kKeys)); i++) {
        if (Pressed({kKeys[i]}, false)) return 4 + i;
    }
    return -1;
}

void LeaveSub() {
    g.preview = false;
    g.sub = TrainingSub::None;
    g.first = 0;
    UiSoundPlay(UiSound::Close);
}

void DrawPage(const HubFonts& f, ImDrawList* d, const std::vector<Row>& rows, bool inRoom) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    const bool inSub = g.sub != TrainingSub::None;
    int& focus = inSub ? g.subFocus[static_cast<int>(g.sub)] : g.focus[static_cast<int>(g.page)];
    const float y1 = kY0 + kHeadH + kMostRows * kRowH + 2 * kGap + 14;
    if (g.sub == TrainingSub::CommandList) {
        if (TrainingCommandsDraw(f, d, kX0, kY0, kX1, y1)) LeaveSub();
        int clicked = -1;
        StripeLine(d, f.body, bold, "", {{"button_b", TR(Str::common_prompt_back)}}, &clicked);
        if (clicked == 0) LeaveSub();
        return;
    }
    const int count = static_cast<int>(rows.size());
    Pane(d, kX0, kY0, kX1, y1, Glass::Solid);
    DrawHeader(f, d);
    if (g.preview) {
        if (TrainingPreviewDraw(f, d, g.edits.keys, kX0, kY0 + kHeadH, kX1, y1)) g.preview = false;
        return;
    }
    if (!count) {
        if (Back()) LeaveSub();
        return;
    }
    const bool leaving = g.leaving; // the press that opens the leave modal does not answer it
    focus = std::clamp(focus, 0, count - 1);
    if (!g.leaving && !g.waitUp) {
        if (Up()) focus = (focus + count - 1) % count, UiSoundPlay(UiSound::Cursor);
        if (Down()) focus = (focus + 1) % count, UiSoundPlay(UiSound::Cursor);
        const int turn = inSub                                  ? 0
                         : Pressed({ImGuiKey_GamepadR1}, false) ? 1
                         : Pressed({ImGuiKey_GamepadL1}, false) ? -1
                                                                : 0;
        // A pad button on a row that takes one is set there (B too), and
        // the cursor moves on, as in the game's screen.
        const int key = rows[focus].takesKey ? PressedPadKey() : -1;
        if (key >= 0) {
            TrainingSubKey(rows[focus].sub, &g.edits, rows[focus].subId, static_cast<uint8_t>(key));
            UiSoundPlay(UiSound::Decide);
            focus = std::min(focus + 1, count - 1);
        } else if (turn) {
            g.page = TurnPage(g.page, turn);
            g.first = 0;
            UiSoundPlay(UiSound::Step);
        } else if (Steps(rows[focus]) && (Left() || Right())) {
            Step(rows[focus], Left() ? -1 : 1);
        } else if (Confirm()) {
            Choose(rows[focus]);
        } else if (Pressed({ImGuiKey_GamepadStart}, false) || (Back() && !inSub)) {
            UiSoundPlay(UiSound::Cancel);
            Close(After::Nothing);
        } else if (Back() || Pressed({ImGuiKey_GamepadBack}, false)) {
            LeaveSub();
        }
    }
    if (!g.open || (g.sub != TrainingSub::None) != inSub) return;
    const int end = FitRows(rows, focus, &g.first);
    const int from = static_cast<int>(g.first);
    float y = kY0 + kHeadH;
    for (int i = from; i < end; i++) {
        const Row& r = rows[i];
        if (r.gapBefore && i > from) y += kGap;
        const bool focused = i == focus;
        const ImVec2 a = g_v.P(kX0 + 2, y), b = g_v.P(kX1 - 2, y + kRowH);
        if (focused) d->AddRectFilled(a, b, look::kGold);
        else d->AddLine(g_v.P(kX0 + 2, y + kRowH - 0.5f), g_v.P(kX1 - 2, y + kRowH - 0.5f), look::kHairline, std::max(1.0f, g_v.L(1)));
        ImFont* font = focused ? bold : f.strong;
        const ImU32 c = focused ? look::kInk : r.dim ? look::kMuted
                                                     : look::kCream;
        Text(d, font, g_v.L(20), g_v.P(kX0 + 30, y + 8), c, r.label);
        if (r.glyph) Glyph(d, r.glyph, g_v.P(kValueX - 15, y + 5), g_v.P(kValueX + 15, y + 35), IM_COL32_WHITE, !focused);
        else if (!r.value.empty()) Text(d, font, g_v.L(20), g_v.P(kValueX, y + 8), c, r.value, 0.5f);
        if (focused && Steps(r)) {
            const ImU32 ink = look::kInk;
            d->AddTriangleFilled(g_v.P(kValueX - kValueHalf, y + 14), g_v.P(kValueX - kValueHalf, y + 26), g_v.P(kValueX - kValueHalf - 10, y + 20), ink);
            d->AddTriangleFilled(g_v.P(kValueX + kValueHalf, y + 14), g_v.P(kValueX + kValueHalf + 10, y + 20), g_v.P(kValueX + kValueHalf, y + 26), ink);
        }
        if (!g.leaving && !g.waitUp && Clicked() && MouseIn(a, b)) {
            if (focus == i) {
                if (Steps(r)) Step(r, MouseIn(g_v.P(kX0, y), g_v.P(kValueX, y + kRowH)) ? -1 : 1);
                else Choose(r);
            }
            focus = i;
        }
        y += kRowH;
    }
    if (from > 0 || end < count) ScrollBar(d, kX1 - 8, kY0 + kHeadH, y1 - 14, static_cast<float>(from), static_cast<float>(end - from), static_cast<float>(count), false);
    if (!g.open || (g.sub != TrainingSub::None) != inSub) return;
    const Row& on = rows[std::clamp(focus, 0, count - 1)];
    const bool select = !Steps(on) && !on.dim && !on.takesKey;
    PromptList prompts;
    if (select) prompts.push_back({"button_a", TR(Str::common_prompt_select)});
    // B is a button to set on such a row: Back leaves instead.
    prompts.push_back({on.takesKey ? "button_back" : "button_b", TR(inSub ? Str::common_prompt_back : Str::common_prompt_close)});
    int clicked = -1;
    if (!g.leaving) StripeLine(d, f.body, bold, on.hint, prompts, &clicked);
    if (select && clicked == 0) Choose(on);
    else if (clicked >= 0 && inSub) LeaveSub();
    else if (clicked >= 0) Close(After::Nothing);
    if (leaving && g.leaving) DrawLeave(f, d, inRoom);
}

// Online, for the player without the menu: the battle waits on the other's.
void DrawHeldNotice(const HubFonts& f) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    ImDrawList* d = ImGui::GetForegroundDrawList();
    const std::string t = TrainingNetWatching() ? TRF(Str::training_net_held_watching, TrainingNetMenuOwner() + 1) : TR(Str::training_net_held);
    const float w = TextW(bold, 20, t) + 64, x0 = (1600 - w) / 2, y0 = 150;
    Pane(d, x0, y0, x0 + w, y0 + 48, Glass::Solid);
    Text(d, bold, g_v.L(20), g_v.P(x0 + 32, y0 + 12), look::kCream, t);
}

} // namespace

void TrainingMenuInstall() {
    TrainingSetPauseHandler(&OnPause);
}

bool TrainingMenuEnabled() {
    if (!ConfigTrainingMenu()) return false;
    int v = g_enabled;
    if (v < 0) g_enabled = v = ConfigReadMainIni(L"training", L"menu", 1) ? 1 : 0;
    return v != 0;
}

void TrainingMenuSetEnabled(bool on) {
    g_enabled = on ? 1 : 0;
    ConfigSaveMainIni(L"training", L"menu", on ? 1 : 0);
}

bool TrainingMenuOpen() { return g.open; }

bool TrainingMenuBusy() { return g.open || g.ask || g.releasing; }

void TrainingMenuAskOnline() {
    g.online = true;
    g.ask = true;
}

void TrainingMenuAsk() {
    FlowRunOnGameThread([] {
        if (!TrainingMenuEnabled() || !TrainingRequestPause(true)) Log("training menu: not in Training, or the menu is off");
    });
}

void TrainingMenuPage(int page) { g.askPage = page; }

void TrainingMenuScreenForTest(int item) { g.askScreen = item; }

void TrainingMenuFrame(const HubFonts& f) {
    StepRelease();
    if (g.ask.exchange(false)) {
        if (TrainingReadOptions(&g.options)) {
            g.before = g.options;
            g.sub = std::exchange(g.afterRecording, TrainingSub::None);
            if (!PageShown(g.page)) g.page = Page::Basic;
            g.preview = false;
            g.first = 0;
            g.edits = TrainingEdits{};
            FlowRunOnGameThread([] {
                TrainingEdits e;
                TrainingEditsRead(&e);
                std::lock_guard lock(g.editsMutex);
                g.editsRead = e;
                g.editsArrived = true;
            });
            g.open = true;
            g.leaving = false;
            g.waitUp = true;
            UiSoundPlay(UiSound::Open);
            Log("training menu: open%s", g.online ? " (online)" : "");
        } else if (g.online) {
            TrainingNetMenuClosed(g.options, g.options, TrainingNetAction::Resume);
        } else {
            FlowRunOnGameThread([] { TrainingRequestPause(false); });
            g.releasing = true;
        }
    }
    if (!g.open) {
        if (TrainingNetHeldByOther() && f.bold) {
            BeginScreen();
            DrawHeldNotice(f);
        }
        return;
    }
    if (g.online && !TrainingNetActive()) {
        g.open = false;
        g.leaving = false;
        Log("training menu: the session ended while open");
        return;
    }
    if (g.launching && (TrainingSelectLoaded() || !InTrainingScene())) {
        EndLaunch(true);
        return;
    }
    if (!InTrainingScene()) {
        Log("training menu: Training ended while open");
        Close(After::Nothing);
        return;
    }
    if (g.waitUp && PadsUp()) g.waitUp = false;
    if (const int p = g.askPage.exchange(-1); p >= 0 && p < kPageCount && PageShown(static_cast<Page>(p))) g.page = static_cast<Page>(p);
    if (const int item = g.askScreen.exchange(-1); item >= 0) {
        g.gameItem = item;
        Close(After::GameMenu);
        return;
    }
    if (!f.display || !f.body) return;
    BeginScreen();
    UiSoundUseSet(UiSoundSet::Menu);
    ImDrawList* d = ImGui::GetForegroundDrawList();
    g_inputOn = !g_visible;
    const bool inRoom = InRoom();
    if (g.editsArrived.exchange(false)) {
        std::lock_guard lock(g.editsMutex);
        g.edits = g.editsRead;
    }
    if (g.sub == TrainingSub::Characters) {
        g_inputOn = false;
        const TrainingSelectState state = TrainingSelectDraw(f, !g_visible);
        if (state == TrainingSelectState::Cancelled) LeaveSub();
        else if (state == TrainingSelectState::Started && !g.launching) StartLaunch();
        return;
    }
    DrawPage(f, d, g.sub != TrainingSub::None ? SubRowsOf(g.sub) : RowsOf(g.page, g.options, inRoom, g.online), inRoom);
    g_inputOn = false;
}

} // namespace sfv::mod
