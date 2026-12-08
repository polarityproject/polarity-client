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
#include "mod/training_game.h"
#include "mod/training_net.h"
#include "mod/ui_kit.h"
#include "mod/ui_sound.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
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
                    Hitboxes };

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
};

struct OptionSpec {
    TrainingOption option;
    Str label;
    std::vector<Str> values;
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
        {O::KeyDisplay, Str::training_row_key_display, kOnOff},
        {O::AttackData, Str::training_row_attack_data, kOnOff},
        {O::Side, Str::training_row_side, {Str::training_value_left_side, Str::training_value_right_side}},
        {O::StartPosition, Str::training_row_start_position, {Str::training_value_left_corner, Str::training_value_center, Str::training_value_right_corner}},
        {O::Status, Str::training_row_status, {Str::training_value_dummy, Str::training_value_cpu, Str::training_value_player, Str::training_value_playback}},
        {O::State, Str::training_row_state, {Str::training_value_stand, Str::training_value_crouch, Str::training_value_jump}},
        {O::Guard, Str::training_row_guard, {Str::training_value_no_guard, Str::training_value_first_attack, Str::training_value_after_first, Str::training_value_guard_all, Str::training_value_random}},
        {O::Recovery, Str::training_row_recovery, {Str::training_value_no_recovery, Str::training_value_normal_recovery, Str::training_value_back_recovery, Str::training_value_random}},
        {O::Counter, Str::training_row_counter, {Str::training_value_normal, Str::common_on, Str::training_value_random}},
        {O::Stun, Str::training_row_stun, {Str::training_value_normal, Str::training_value_no_stun, Str::training_value_stun_next}},
        {O::CpuLevel, Str::training_row_cpu_level, {}},
        {O::Health1P, Str::training_row_health_1p, kHealth},
        {O::Critical1P, Str::training_row_critical_1p, kCritical},
        {O::VGauge1P, Str::training_row_vgauge_1p, kVGauge},
        {O::VTimer1P, Str::training_row_vtimer_1p, kVTimer},
        {O::Health2P, Str::training_row_health_2p, kHealth},
        {O::Critical2P, Str::training_row_critical_2p, kCritical},
        {O::VGauge2P, Str::training_row_vgauge_2p, kVGauge},
        {O::VTimer2P, Str::training_row_vtimer_2p, kVTimer},
        {O::PlaybackInfo, Str::training_row_playback_info, kOnOff},
        {O::FrameColor, Str::training_row_frame_color, kOnOff},
        {O::GuardSwitch, Str::training_row_guard_switch, {Str::training_value_apply, Str::training_value_cancel, Str::training_value_random}},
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
    std::atomic<bool> gameScreen{false}; // online: the game's record screen is up
    bool reopen = false;                 // online: back from it, with the edits so far
} g;

std::atomic<int> g_enabled{-1};

bool InRoom() { return RoomsSnapshot().state == RoomsView::State::Room; }

// Online, a game screen that closed the game's menu itself (Start Recording):
// the battle goes on without the menu.
void OnScreenGone() {
    if (!g.gameScreen.exchange(false)) return;
    if (TrainingNetActive()) InputIsolatePads(true);
    TrainingNetScreenGone();
    Log("training menu: the game's screen closed its menu");
}

bool OnPause() {
    if (g.gameScreen.exchange(false)) {
        if (TrainingNetActive()) InputIsolatePads(true);
        TrainingNetScreenClosed();
        g.reopen = true;
        g.ask = true;
        return true;
    }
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
    return r;
}

Row ActionRow(Str label, Action a, std::string hint = {}) {
    Row r;
    r.label = TR(label);
    r.action = a;
    r.hint = std::move(hint);
    return r;
}

Row GameRow(Str label, int item, Str hint = Str::training_hint_game_menu) {
    Row r = ActionRow(label, Action::GameMenu, TR(hint));
    r.item = item;
    return r;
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
                rows.push_back(GameRow(Str::training_row_version, item::kVersionSelect));
                rows.push_back(ActionRow(Str::training_row_chara_select, Action::CharaSelect));
            }
            for (O v : {O::StartPosition, O::Side, O::AttackData, O::FrameColor, O::KeyDisplay}) rows.push_back(ValueRow(v, o));
            if (online) break;
            rows.push_back(GameRow(Str::training_row_command_list, item::kCommandList));
            rows.push_back(GameRow(Str::training_row_controller, item::kKeyConfig));
            rows.push_back(GameRow(Str::training_row_shortcuts, item::kShortcuts));
            rows.push_back(GameRow(Str::training_row_save_status, item::kSaveState, Str::training_hint_save_status));
            rows.push_back(GameRow(Str::training_row_replay_status, item::kReplayState, Str::training_hint_replay_status));
            break;
        case Page::Dummy:
            rows.push_back(ValueRow(O::Status, o));
            switch (static_cast<TrainingStatus>(o[static_cast<size_t>(O::Status)])) {
                case TrainingStatus::Dummy:
                    for (O v : {O::State, O::Guard, O::GuardSwitch, O::Recovery, O::Counter, O::Stun}) rows.push_back(ValueRow(v, o));
                    rows.push_back(GameRow(Str::training_row_record_wakeup, item::kRecordWakeup));
                    rows.push_back(GameRow(Str::training_row_record_guard, item::kRecordGuard));
                    rows.push_back(GameRow(Str::training_row_set_wakeup, item::kSetWakeup));
                    rows.push_back(GameRow(Str::training_row_set_guard, item::kSetGuard));
                    break;
                case TrainingStatus::Cpu: rows.push_back(ValueRow(O::CpuLevel, o)); break;
                case TrainingStatus::Playback:
                    rows.push_back(GameRow(Str::training_row_recording, item::kRecordSettings));
                    rows.push_back(GameRow(Str::training_row_playback, item::kPlaySettings));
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
                             Action::Leave));
    return rows;
}

bool Steps(const Row& r) { return r.option != TrainingOption::Count || r.action == Action::FrameMeter || r.action == Action::Hitboxes; }

// Online: the changes and the action go to both games through netplay; leaving
// ends the session.
void CloseOnline(TrainingNetAction action, bool leave) {
    g.open = false;
    g.leaving = false;
    g.releasing = true;
    g.after = After::Nothing;
    TrainingNetMenuClosed(g.before, g.options, action);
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
        g.open = false;
        g.leaving = false;
        g.releasing = true;
        g.after = After::GameMenu;
        Log("training menu: to the game's screen %d (online, the battle stays held)", g.gameItem);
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
    const TrainingOptions o = g.options;
    Log("training menu: closed%s", !exit ? "" : *exit == TrainingEvent::Exit ? ", leaving Training"
                                                                             : ", to character select");
    FlowRunOnGameThread([o, exit, after] {
        TrainingWriteOptions(o);
        if (exit) {
            TrainingSendEvent(*exit);
            return;
        }
        if (after == After::GameMenu) return;
        if (after == After::Restart) TrainingRestart();
        TrainingRequestPause(false);
    });
}

void Step(const Row& r, int delta) {
    if (r.action == Action::FrameMeter) FrameMeterSetInTraining(!FrameMeterInTraining());
    else if (r.action == Action::Hitboxes) HitboxesSetInTraining(!HitboxesInTraining());
    else {
        const auto i = static_cast<size_t>(r.option);
        const int n = ValueCount(r.option);
        g.options[i] = ((g.options[i] + delta) % n + n) % n;
    }
    UiSoundPlay(UiSound::Step);
}

void Choose(const Row& r) {
    switch (r.action) {
        case Action::Restart: Close(After::Restart); break;
        case Action::GameMenu:
            g.gameItem = r.item;
            Close(After::GameMenu);
            break;
        case Action::CharaSelect:
            if (g.online) CloseOnline(TrainingNetAction::Characters, false);
            else Close(After::Nothing, TrainingEvent::CharacterSelect);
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
    if (g.online && g.after == After::GameMenu && !TrainingNetSent()) return;
    g.releasing = false;
    if (g.online) {
        if (std::exchange(g.after, After::Nothing) != After::GameMenu) return;
        const int item = std::exchange(g.gameItem, -1);
        g.gameScreen = true;
        // The game's screens read its input manager, which netplay clears.
        // The battle is held and this game's netplay input stays empty meanwhile.
        InputIsolatePads(false);
        FlowRunOnGameThread([item] {
            TrainingNetScreenOpened();
            TrainingOpenGameMenu(item, 0);
        });
        Log("training menu: the game's screen %d (online)", item);
        return;
    }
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
    m.glass = Glass::Fight;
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

void DrawPage(const HubFonts& f, ImDrawList* d, const std::vector<Row>& rows, bool inRoom) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    int& focus = g.focus[static_cast<int>(g.page)];
    const int count = static_cast<int>(rows.size());
    const bool leaving = g.leaving; // the press that opens the leave modal does not answer it
    focus = std::clamp(focus, 0, count - 1);
    if (!g.leaving && !g.waitUp) {
        if (Up()) focus = (focus + count - 1) % count, UiSoundPlay(UiSound::Cursor);
        if (Down()) focus = (focus + 1) % count, UiSoundPlay(UiSound::Cursor);
        const int turn = Pressed({ImGuiKey_GamepadR1}, false) ? 1 : Pressed({ImGuiKey_GamepadL1}, false) ? -1
                                                                                                         : 0;
        if (turn) {
            g.page = static_cast<Page>((static_cast<int>(g.page) + turn + kPageCount) % kPageCount);
            UiSoundPlay(UiSound::Step);
        } else if (Steps(rows[focus]) && (Left() || Right())) {
            Step(rows[focus], Left() ? -1 : 1);
        } else if (Confirm()) {
            Choose(rows[focus]);
        } else if (Back() || Pressed({ImGuiKey_GamepadStart}, false)) {
            UiSoundPlay(UiSound::Cancel);
            Close(After::Nothing);
        }
    }
    const float y1 = kY0 + kHeadH + kMostRows * kRowH + 2 * kGap + 14;
    Pane(d, kX0, kY0, kX1, y1, Glass::Fight);
    Strip(d, kX0 + 2, kY0 + 2, kX1 - 2, kY0 + 44, false);
    Text(d, bold, g_v.L(16), g_v.P(kX0 + 28, kY0 + 13), look::kGold, TR(Str::training_kicker));
    const Str pages[kPageCount] = {Str::training_page_basic, Str::training_page_dummy, Str::training_page_gauges};
    float tx = kX1 - 52;
    Glyph(d, "button_rb", g_v.P(tx, kY0 + 8), g_v.P(tx + 30, kY0 + 38));
    for (int i = kPageCount - 1; i >= 0; i--) {
        const std::string t = TR(pages[i]);
        tx -= TextW(bold, 18, t) + 22;
        Text(d, bold, g_v.L(18), g_v.P(tx, kY0 + 12), i == static_cast<int>(g.page) ? look::kGold : look::kMuted, t);
    }
    Glyph(d, "button_lb", g_v.P(tx - 40, kY0 + 8), g_v.P(tx - 10, kY0 + 38));
    float y = kY0 + kHeadH;
    for (int i = 0; i < count; i++) {
        const Row& r = rows[i];
        if (r.gapBefore) y += kGap;
        const bool focused = i == focus;
        const ImVec2 a = g_v.P(kX0 + 2, y), b = g_v.P(kX1 - 2, y + kRowH);
        if (focused) d->AddRectFilled(a, b, look::kGold);
        else d->AddLine(g_v.P(kX0 + 2, y + kRowH - 0.5f), g_v.P(kX1 - 2, y + kRowH - 0.5f), look::kHairline, std::max(1.0f, g_v.L(1)));
        ImFont* font = focused ? bold : f.strong;
        Text(d, font, g_v.L(20), g_v.P(kX0 + 30, y + 8), focused ? look::kInk : look::kCream, r.label);
        if (!r.value.empty()) {
            Text(d, font, g_v.L(20), g_v.P(kValueX, y + 8), focused ? look::kInk : look::kCream, r.value, 0.5f);
            if (focused && Steps(r)) {
                const ImU32 c = look::kInk;
                d->AddTriangleFilled(g_v.P(kValueX - kValueHalf, y + 14), g_v.P(kValueX - kValueHalf, y + 26), g_v.P(kValueX - kValueHalf - 10, y + 20), c);
                d->AddTriangleFilled(g_v.P(kValueX + kValueHalf, y + 14), g_v.P(kValueX + kValueHalf + 10, y + 20), g_v.P(kValueX + kValueHalf, y + 26), c);
            }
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
    const Row& on = rows[focus];
    const bool select = !Steps(on);
    PromptList prompts;
    if (select) prompts.push_back({"button_a", TR(Str::common_prompt_select)});
    prompts.push_back({"button_b", TR(Str::common_prompt_close)});
    int clicked = -1;
    if (!g.leaving) PromptLine(d, f.body, bold, "", look::kGold, on.hint, prompts, &clicked);
    if (select && clicked == 0) Choose(on);
    else if (clicked >= 0) Close(After::Nothing);
    if (leaving && g.leaving) DrawLeave(f, d, inRoom);
}

// Online, for the player without the menu: the battle waits on the other's.
void DrawHeldNotice(const HubFonts& f) {
    ImFont* bold = f.bold ? f.bold : f.strong;
    ImDrawList* d = ImGui::GetForegroundDrawList();
    const std::string t = TR(Str::training_net_held);
    const float w = TextW(bold, 20, t) + 64, x0 = (1600 - w) / 2, y0 = 150;
    Pane(d, x0, y0, x0 + w, y0 + 48, Glass::Fight);
    Text(d, bold, g_v.L(20), g_v.P(x0 + 32, y0 + 12), look::kCream, t);
}

} // namespace

void TrainingMenuInstall() {
    TrainingSetPauseHandler(&OnPause);
    TrainingSetScreenGoneHandler(&OnScreenGone);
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

bool TrainingMenuBusy() { return g.open || g.ask || g.releasing || g.gameScreen; }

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
    if (g.gameScreen && !TrainingNetActive()) {
        g.gameScreen = false;
        Log("training menu: the session ended during the game's screen");
    }
    if (g.ask.exchange(false)) {
        const bool reopen = std::exchange(g.reopen, false);
        if (reopen || TrainingReadOptions(&g.options)) {
            if (!reopen) g.before = g.options;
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
    if (!InTrainingScene()) {
        Log("training menu: Training ended while open");
        Close(After::Nothing);
        return;
    }
    if (g.waitUp && PadsUp()) g.waitUp = false;
    if (const int p = g.askPage.exchange(-1); p >= 0 && p < kPageCount) g.page = static_cast<Page>(p);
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
    DrawPage(f, d, RowsOf(g.page, g.options, inRoom, g.online), inRoom);
    g_inputOn = false;
}

} // namespace sfv::mod
