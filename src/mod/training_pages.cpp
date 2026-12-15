// The training menu's sub-menus as rows (training_pages.h).

#include "mod/training_pages.h"

#include "core/game.h"
#include "core/text.h"
#include "mod/battle_setup.h"
#include "mod/log.h"
#include "mod/overlay_internal.h"
#include "mod/training_net.h"
#include "mod/training_records.h"
#include "mod/ui_kit.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace sfv::mod {

using overlay::SkillText;
using ui::Upper;

namespace {

// The record options (TrainingMenuSettingsSave.RecordOptions), as the game's
// screens set them.
namespace opt {
constexpr int kPlaybackSlots = 0, kGuardSlots = 5, kWakeupSlots = 10, kStartMode = 15, kRecordInterval = 16, kGuardInterval = 17,
              kGuardSlowdown = 18, kWakeupInterval = 19, kWakeupSlowdown = 20, kPlaybackReplay = 21, kGuardReplay = 22, kWakeupReplay = 23;
} // namespace opt

constexpr int kSlots = 5;
// Recording kinds as the game's recording start takes them.
constexpr int kKindPlayback = 1, kKindGuard = 2, kKindWakeup = 3;
// The interval steps each record screen offers (its option holds the step).
constexpr int kRecordIntervals[] = {0, 1, 3};
constexpr int kActionIntervals[] = {1, 3, 5};
constexpr int kMostPlaybackReplay = 9, kMostActionReplay = 20;

// Row ids.
constexpr int kIdStartMode = 1, kIdInterval = 2, kIdSlowdown = 3, kIdReplay = 4, kIdSlot = 10, kIdDefaults = 100, kIdType = 101, kIdPrevious = 102,
              kIdPreview = 103;

struct RecordPage {
    int kind;         // the recording kind its slots record (0: its slots play)
    int slots;        // its slots' first ON/OFF option and recorder slot
    int interval;     // its interval option (-1 none)
    int slowdown;     // its slowdown option (-1 none)
    int replay;       // its replay interval option (-1 none)
    int mostReplay;   // the replay interval's largest value
    Str slowdownName; // the slowdown row's label
    Str intervalHint, slowdownHint, replayHint;
};

const RecordPage* PageOf(TrainingSub sub) {
    using S = Str;
    static const RecordPage kRecording{kKindPlayback, opt::kPlaybackSlots, opt::kRecordInterval, -1, -1, 0, S::common_off, S::training_hint_record_interval,
                                       S::common_off, S::common_off};
    static const RecordPage kRecordGuard{kKindGuard, opt::kGuardSlots, opt::kGuardInterval,
                                         opt::kGuardSlowdown, -1, 0,
                                         S::training_row_guard_slowdown, S::training_hint_action_interval, S::training_hint_guard_slowdown,
                                         S::common_off};
    static const RecordPage kRecordWakeup{kKindWakeup, opt::kWakeupSlots, opt::kWakeupInterval,
                                          opt::kWakeupSlowdown, -1, 0,
                                          S::training_row_wakeup_slowdown, S::training_hint_action_interval, S::training_hint_wakeup_slowdown,
                                          S::common_off};
    static const RecordPage kPlayback{0, opt::kPlaybackSlots, -1, -1, opt::kPlaybackReplay, kMostPlaybackReplay, S::common_off, S::common_off,
                                      S::common_off, S::training_hint_playback_replay};
    static const RecordPage kSetGuard{0, opt::kGuardSlots, -1, -1, opt::kGuardReplay, kMostActionReplay, S::common_off, S::common_off,
                                      S::common_off, S::training_hint_guard_replay};
    static const RecordPage kSetWakeup{0, opt::kWakeupSlots, -1, -1, opt::kWakeupReplay, kMostActionReplay, S::common_off, S::common_off,
                                       S::common_off, S::training_hint_wakeup_replay};
    switch (sub) {
        case TrainingSub::Recording: return &kRecording;
        case TrainingSub::RecordGuard: return &kRecordGuard;
        case TrainingSub::RecordWakeup: return &kRecordWakeup;
        case TrainingSub::Playback: return &kPlayback;
        case TrainingSub::SetGuard: return &kSetGuard;
        case TrainingSub::SetWakeup: return &kSetWakeup;
        default: return nullptr;
    }
}

int Wrap(int v, int delta, int n) { return ((v + delta) % n + n) % n; }

TrainingSubRow ValueRow(Str label, std::string value, int id) {
    TrainingSubRow r;
    r.label = TR(label);
    r.value = std::move(value);
    r.steps = true;
    r.id = id;
    return r;
}

void RecordRows(const RecordPage& p, const TrainingEdits& e, std::vector<TrainingSubRow>* rows) {
    const auto& o = e.record;
    if (p.kind == kKindPlayback) {
        rows->push_back(ValueRow(Str::training_row_start_mode, TR(o[opt::kStartMode] ? Str::training_value_automatic : Str::training_value_button_input),
                                 kIdStartMode));
        rows->back().hint = TR(Str::training_hint_start_mode);
    }
    if (p.interval >= 0) {
        const int* steps = p.kind == kKindPlayback ? kRecordIntervals : kActionIntervals;
        rows->push_back(ValueRow(Str::training_row_interval, std::to_string(steps[std::clamp(o[p.interval], 0, 2)]), kIdInterval));
        rows->back().hint = TR(p.intervalHint);
    }
    if (p.slowdown >= 0) {
        rows->push_back(ValueRow(p.slowdownName, TR(o[p.slowdown] ? Str::common_on : Str::common_off), kIdSlowdown));
        rows->back().hint = TR(p.slowdownHint);
    }
    if (p.replay >= 0) {
        rows->push_back(ValueRow(Str::training_row_replay_interval, std::to_string(o[p.replay]), kIdReplay));
        rows->back().hint = TR(p.replayHint);
    }
    for (int s = 0; s < kSlots; s++) {
        const int frames = e.frames[static_cast<size_t>(p.slots + s)];
        TrainingSubRow r;
        r.label = TRF(Str::training_row_slot, s + 1);
        r.id = kIdSlot + s;
        r.gapBefore = s == 0;
        if (p.kind) {
            r.value = frames ? TRF(frames == 1 ? Str::common_frame : Str::common_frames, frames) : TR(Str::training_value_empty);
            r.hint = TR(Str::training_hint_record_slot);
        } else if (!frames) {
            r.value = TR(Str::training_value_empty);
            r.hint = TR(Str::training_hint_slot_empty);
            r.dim = true;
        } else {
            r.value = TR(o[p.slots + s] ? Str::common_on : Str::common_off);
            r.hint = TR(Str::training_hint_slot_play);
            r.steps = true;
        }
        rows->push_back(std::move(r));
    }
}

struct ShortcutRow {
    int index;
    Str label;
    Str hint; // the button it puts the setting on
};

constexpr ShortcutRow kShortcutRows[] = {
    {shortcut::kRestart, Str::training_row_restart, Str::training_hint_short_restart},
    {shortcut::kStatus, Str::training_row_status, Str::training_hint_short_status},
    {shortcut::kState, Str::training_row_state, Str::training_hint_short_state},
    {shortcut::kGuard, Str::training_row_guard, Str::training_hint_short_guard},
    {shortcut::kRecovery, Str::training_row_recovery, Str::training_hint_short_recovery},
    {shortcut::kCounter, Str::training_row_counter, Str::training_hint_short_counter},
    {shortcut::kDummyCpu, Str::training_row_dummy_cpu, Str::training_hint_short_dummy_cpu},
    {shortcut::kSaveStatus, Str::training_row_save_status, Str::training_hint_short_save_status},
    {shortcut::kReplayStatus, Str::training_row_replay_status, Str::training_hint_short_replay_status}};

// The Button Settings rows in the game's order: functions by index. The
// game shows no row for MP + LK (function 14).
struct KeyRow {
    int function;
    Str label;
};

constexpr KeyRow kKeyRows[] = {{0, Str::training_key_lp}, {1, Str::training_key_mp}, {5, Str::training_key_hp}, {2, Str::training_key_lk}, {3, Str::training_key_mk}, {7, Str::training_key_hk}, {8, Str::training_key_throw}, {9, Str::training_key_vskill}, {10, Str::training_key_vtrigger}, {13, Str::training_key_vshift}, {11, Str::training_key_combo1}, {12, Str::training_key_combo2}, {4, Str::training_key_combo3}, {6, Str::training_key_combo4}};
constexpr uint8_t kFirstPadKey = 4;
constexpr const char* kPadGlyphs[] = {"button_x", "button_y", "button_a", "button_b", "button_lb", "button_rb", "button_lt", "button_rt"};
constexpr Str kTypeNames[] = {Str::training_value_type_a, Str::training_value_type_b, Str::training_value_type_c, Str::training_value_custom};

// The game's rule: a key is on one function, so the function that had it
// takes this one's; pressing the key a function already has clears it.
void SetKey(KeyConfig* k, int function, uint8_t key) {
    const uint8_t now = (*k)[static_cast<size_t>(function)];
    const uint8_t next = now == key ? static_cast<uint8_t>(kKeyNone) : key;
    for (int f = 0; f < kKeyFunctions; f++) {
        if (f != function && next != kKeyNone && (*k)[static_cast<size_t>(f)] == next) (*k)[static_cast<size_t>(f)] = now;
    }
    (*k)[static_cast<size_t>(function)] = next;
    (*k)[kKeyTypeAt] = kKeyCustom;
}

TrainingSubRow ActionRow(Str label, Str hint, int id, bool gapBefore = false) {
    TrainingSubRow r;
    r.label = TR(label);
    r.hint = TR(hint);
    r.id = id;
    r.gapBefore = gapBefore;
    return r;
}

} // namespace

void TrainingEditsRead(TrainingEdits* e) {
    const int32_t* record = TrainingLiveRecordOptions();
    if (!record) {
        e->ready = false;
        return;
    }
    std::memcpy(e->record.data(), record, sizeof(e->record));
    e->recordBefore = e->record;
    for (int s = 0; s < kTrainingRecorderSlots; s++) e->frames[static_cast<size_t>(s)] = TrainingRecordsSlotFrames(s);
    e->haveShortcuts = TrainingReadShortcuts(&e->shortcuts);
    e->shortcutsBefore = e->shortcuts;
    e->haveVersions = BattleSetupRead(&e->setup);
    for (int i = 0; e->haveVersions && i < kNumPlayers; i++) {
        const PlayerSetup& p = e->setup.players[i];
        e->charas[static_cast<size_t>(i)] = UnpackCode(p.character);
        e->charaVersions[static_cast<size_t>(i)] = p.version;
        e->versions.vskill[static_cast<size_t>(i)] = p.vskill;
        e->versions.vtrigger[static_cast<size_t>(i)] = p.vtrigger;
    }
    e->versionsBefore = e->versions;
    e->haveKeys = KeyConfigRead(&e->keys);
    if (e->haveKeys && e->keys[kKeyTypeAt] < kKeyCustom) e->keys = KeyConfigOfType(e->keys[kKeyTypeAt], e->keys);
    e->keysBefore = e->keys;
    e->recordKind = 0;
    e->recordSlot = -1;
    e->ready = true;
}

bool TrainingEditsNewVersions(const TrainingEdits& e) { return e.ready && e.haveVersions && !(e.versions == e.versionsBefore); }

void TrainingEditsApply(const TrainingEdits& e, bool online) {
    if (!e.ready) return;
    if (e.haveKeys && e.keys != e.keysBefore) KeyConfigWrite(e.keys);
    if (e.haveShortcuts && e.shortcuts != e.shortcutsBefore) TrainingWriteShortcuts(e.shortcuts);
    if (online) {
        TrainingNetReadShortcuts();
        return;
    }
    if (e.record != e.recordBefore) TrainingWriteRecordOptions(e.record.data());
}

MatchSetup TrainingEditsSetup(const TrainingEdits& e) {
    MatchSetup setup = e.setup;
    for (int i = 0; i < kNumPlayers; i++) {
        setup.players[i].vskill = e.versions.vskill[static_cast<size_t>(i)];
        setup.players[i].vtrigger = e.versions.vtrigger[static_cast<size_t>(i)];
    }
    return setup;
}

std::string TrainingSubTitle(TrainingSub sub) {
    switch (sub) {
        case TrainingSub::Recording: return Upper(TR(Str::training_row_recording));
        case TrainingSub::Playback: return Upper(TR(Str::training_row_playback));
        case TrainingSub::RecordGuard: return Upper(TR(Str::training_row_record_guard));
        case TrainingSub::RecordWakeup: return Upper(TR(Str::training_row_record_wakeup));
        case TrainingSub::SetGuard: return Upper(TR(Str::training_row_set_guard));
        case TrainingSub::SetWakeup: return Upper(TR(Str::training_row_set_wakeup));
        case TrainingSub::Shortcuts: return Upper(TR(Str::training_row_shortcuts));
        case TrainingSub::Versions: return Upper(TR(Str::training_row_version));
        case TrainingSub::Controller: return Upper(TR(Str::training_row_controller));
        case TrainingSub::CommandList: return Upper(TR(Str::training_row_command_list));
        default: return {};
    }
}

std::vector<TrainingSubRow> TrainingSubRows(TrainingSub sub, const TrainingEdits& e) {
    std::vector<TrainingSubRow> rows;
    if (!e.ready) return rows;
    if (const RecordPage* p = PageOf(sub)) {
        RecordRows(*p, e, &rows);
        return rows;
    }
    switch (sub) {
        case TrainingSub::Shortcuts:
            if (!e.haveShortcuts) break;
            for (const ShortcutRow& s : kShortcutRows) {
                if (e.online && s.index != shortcut::kRestart) continue;
                rows.push_back(ValueRow(s.label, TR(e.shortcuts[static_cast<size_t>(s.index)] ? Str::common_on : Str::common_off), s.index));
                rows.back().hint = TR(s.hint);
            }
            rows.push_back(ActionRow(Str::training_row_defaults, Str::training_hint_shortcut_defaults, kIdDefaults, true));
            break;
        case TrainingSub::Versions: {
            if (!e.haveVersions) break;
            const Str labels[] = {Str::training_row_p1_vskill, Str::training_row_p1_vtrigger, Str::training_row_p2_vskill, Str::training_row_p2_vtrigger};
            for (int id = 0; id < 4; id++) {
                const size_t player = static_cast<size_t>(id / 2);
                const bool trigger = id % 2 != 0;
                const int v = trigger ? e.versions.vtrigger[player] : e.versions.vskill[player];
                TrainingSubRow& r = rows.emplace_back(ValueRow(labels[id], SkillText(e.charas[player], trigger, static_cast<unsigned>(v)), id));
                r.hint = TR(Str::training_hint_versions);
                r.gapBefore = id == 2;
            }
            break;
        }
        case TrainingSub::Controller: {
            if (!e.haveKeys) break;
            const int type = std::min<int>(e.keys[kKeyTypeAt], kKeyCustom);
            rows.push_back(ValueRow(Str::training_row_controller_type, TR(kTypeNames[type]), kIdType));
            rows.back().hint = TR(Str::training_hint_controller_type);
            for (const KeyRow& k : kKeyRows) {
                const uint8_t key = e.keys[static_cast<size_t>(k.function)];
                TrainingSubRow& r = rows.emplace_back();
                r.label = TR(k.label);
                r.id = k.function;
                r.takesKey = true;
                if (key >= kFirstPadKey && key < kFirstPadKey + std::size(kPadGlyphs)) r.glyph = kPadGlyphs[key - kFirstPadKey];
                else r.value = TR(Str::training_value_unassigned);
                r.hint = TR(Str::training_hint_controller);
                r.gapBefore = k.function == 0 || k.function == 8;
            }
            rows.push_back(ActionRow(Str::training_row_defaults, Str::training_hint_controller_defaults, kIdDefaults, true));
            rows.push_back(ActionRow(Str::training_row_previous, Str::training_hint_previous, kIdPrevious));
            rows.back().dim = e.keys == e.keysBefore;
            rows.push_back(ActionRow(Str::training_row_preview, Str::training_hint_preview, kIdPreview));
            break;
        }
        default: break;
    }
    return rows;
}

void TrainingSubStep(TrainingSub sub, TrainingEdits* e, int id, int delta) {
    auto& o = e->record;
    if (const RecordPage* p = PageOf(sub)) {
        if (id == kIdStartMode) o[opt::kStartMode] = Wrap(o[opt::kStartMode], delta, 2);
        else if (id == kIdInterval) o[p->interval] = Wrap(o[p->interval], delta, 3);
        else if (id == kIdSlowdown) o[p->slowdown] = Wrap(o[p->slowdown], delta, 2);
        else if (id == kIdReplay) o[p->replay] = Wrap(o[p->replay], delta, p->mostReplay + 1);
        else if (id >= kIdSlot && id < kIdSlot + kSlots && !p->kind) o[p->slots + id - kIdSlot] ^= 1;
        return;
    }
    switch (sub) {
        case TrainingSub::Shortcuts:
            if (id >= 0 && id < kShortcutCount) e->shortcuts[static_cast<size_t>(id)] ^= 1;
            break;
        case TrainingSub::Versions: {
            const size_t player = static_cast<size_t>(id / 2);
            uint8_t& v = id % 2 ? e->versions.vtrigger[player] : e->versions.vskill[player];
            v ^= 1;
            break;
        }
        case TrainingSub::Controller:
            if (id == kIdType) e->keys = KeyConfigOfType(Wrap(e->keys[kKeyTypeAt], delta, kKeyCustom + 1), e->keys);
            break;
        default: break;
    }
}

void TrainingSubKey(TrainingSub sub, TrainingEdits* e, int id, uint8_t key) {
    if (sub == TrainingSub::Controller && id >= 0 && id < kKeyFunctions) SetKey(&e->keys, id, key);
}

TrainingChoice TrainingSubChoose(TrainingSub sub, TrainingEdits* e, int id) {
    if (const RecordPage* p = PageOf(sub); p && p->kind && id >= kIdSlot && id < kIdSlot + kSlots) {
        e->recordKind = p->kind;
        e->recordSlot = id - kIdSlot;
        return TrainingChoice::Close;
    }
    // The game's Restore Default Settings turns each shortcut off (online,
    // the one shown).
    if (sub == TrainingSub::Shortcuts && id == kIdDefaults) {
        for (const ShortcutRow& r : kShortcutRows) {
            if (!e->online || r.index == shortcut::kRestart) e->shortcuts[static_cast<size_t>(r.index)] = 0;
        }
    }
    if (sub == TrainingSub::Controller) {
        if (id == kIdDefaults) e->keys = KeyConfigOfType(0, e->keys);
        if (id == kIdPrevious) e->keys = e->keysBefore;
        if (id == kIdPreview) return TrainingChoice::Preview;
    }
    return TrainingChoice::Stay;
}

} // namespace sfv::mod
