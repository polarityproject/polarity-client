#include "mod/commands.h"

#include "mod/local_input.h"
#include "mod/battle_data.h"
#include "mod/battle_driver.h"
#include "mod/command_list.h"
#include "mod/frame_meter.h"
#include "mod/hitbox_display.h"
#include "mod/files.h"
#include "mod/flow.h"
#include "mod/image.h"

#include "mod/battle_setup.h"
#include "mod/camera_rollback.h"
#include "mod/extra_battle.h"
#include "mod/hud_step.h"
#include "mod/training_extras.h"
#include "mod/training_records.h"
#include "mod/training_game.h"
#include "mod/training_menu.h"
#include "mod/training_net.h"
#include "mod/kab_actors.h"
#include "mod/watch.h"
#include "mod/log.h"
#include "mod/ue4.h"
#include "mod/netplay_driver.h"
#include "mod/outside_probe.h"
#include "mod/replay_driver.h"

#include <cstdlib>
#include <cstring>

namespace sfv::mod {

namespace {

void WatchnameCommand(const std::string&, std::stringstream& ss) {
    std::string name, off;
    int len = 4;
    ss >> name >> off >> len;
    const size_t offset = std::stoull(off.empty() ? "0" : off, nullptr, 16);
    BattleWatchRegionNamed(name, offset, len); // from this thread: a watch covers every thread but the one arming it
}

void WatchphaseCommand(const std::string&, std::stringstream&) {
    constexpr uint32_t kRequestedPhaseOff = 0x134;
    uint8_t* m = FlowPhaseMachineObject();
    if (!m) Log("watchphase: no phase machine");
    else Log("watchphase: %s", WatchArm(1, m + kRequestedPhaseOff, 4, ImageBase()) ? "armed on the requested phase" : "not armed");
}

void CamrollbackCommand(const std::string& cmd, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    if (cmd == "camlog") FlowRunOnGameThread([on] { CameraSetLog(on != 0); });
    else FlowRunOnGameThread([on] { CameraSetRollback(on != 0); });
}

void HudstepCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    const HudStepMode mode = on == 2 ? HudStepMode::AnnounceOnly : on ? HudStepMode::AnnounceAndCockpit
                                                                      : HudStepMode::Off;
    FlowRunOnGameThread([mode] { HudStepSet(mode); });
}

void RedisplayCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    FlowRunOnGameThread([on] { GameSetReapplyDisplay(on != 0); });
}

void KabreseekCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    KabActorsSetReseek(on != 0);
}

void CamtraceCommand(const std::string&, std::stringstream& ss) {
    uint32_t from = 0, to = 0;
    std::string text = "Camera";
    ss >> from >> to >> text;
    FlowRunOnGameThread([=] { BattleTraceCameraObjects(from, to, text); });
}

void CinelogCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    FlowRunOnGameThread([on] { BattleLogCinematics(on); });
}

void ActorlogCommand(const std::string&, std::stringstream& ss) {
    int ticks = 120;
    ss >> ticks;
    FlowRunOnGameThread([ticks] { BattleLogActors(ticks); });
}

void RcmpCommand(const std::string&, std::stringstream& ss) {
    std::string a, b, f, t;
    ss >> a >> b >> f >> t;
    auto hex = [](const std::string& s) { return s.rfind('-', 0) == 0 ? -std::stoll(s.substr(1), nullptr, 16) : std::stoll(s, nullptr, 16); };
    const long long from = hex(f), to = hex(t);
    FlowRunOnGameThread([=] { BattleCompareRegions(a, b, from, to); });
}

void RpeekCommand(const std::string&, std::stringstream& ss) {
    std::string name, off;
    int qwords = 4;
    ss >> name >> off >> qwords;
    const long long offset = off.rfind('-', 0) == 0 ? -std::stoll(off.substr(1), nullptr, 16) : std::stoll(off, nullptr, 16);
    FlowRunOnGameThread([=] { BattlePeekRegion(name, offset, qwords); });
}

void PtrscanCommand(const std::string&, std::stringstream& ss) {
    std::string from, to;
    size_t before = 0, after = 0;
    ss >> from >> std::hex >> before >> after >> std::dec >> to;
    FlowRunOnGameThread([=] { BattleScanForPointers(from, before, after, to); });
}

void RsnapCommand(const std::string&, std::stringstream&) {
    FlowRunOnGameThread([] { BattleSnapRegions(); });
}

void BoxlogCommand(const std::string&, std::stringstream& ss) {
    int ticks = 60;
    ss >> ticks;
    HitboxesLog(ticks);
}

void WinsizeCommand(const std::string&, std::stringstream& ss) {
    int w = 0, h = 0;
    ss >> w >> h;
    if (HWND win = InputGameWindow(); win && w > 0 && h > 0) {
        RECT r{0, 0, w, h};
        AdjustWindowRectEx(&r, static_cast<DWORD>(GetWindowLongPtrW(win, GWL_STYLE)), FALSE, static_cast<DWORD>(GetWindowLongPtrW(win, GWL_EXSTYLE)));
        SetWindowPos(win, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        RECT c{};
        GetClientRect(win, &c);
        Log("winsize: client %ldx%ld", c.right, c.bottom);
    }
}

void FtraceCommand(const std::string&, std::stringstream& ss) {
    int ticks = 600;
    ss >> ticks;
    FlowRunOnGameThread([ticks] { BattleTraceRegions(ticks); });
}

void FreezeCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    BattleSetFreeze(on != 0);
}

void CommandListCommand(const std::string&, std::stringstream& ss) {
    std::string code;
    int version = -1;
    ss >> code >> version;
    if (code.rfind("ID_", 0) == 0) {
        FlowRunOnGameThread([code] { Log("command list: %s is \"%s\"", code.c_str(), CommandListText(code).c_str()); });
        return;
    }
    FlowRunOnGameThread([code, version] { CommandListLog(code, version); });
}

void TrainingCommand(const std::string&, std::stringstream& ss) {
    std::string what;
    ss >> what;
    if (what == "menu") TrainingMenuAsk();
    else if (what == "page") {
        int page = 0;
        ss >> page;
        TrainingMenuPage(page);
    } else if (what == "records") {
        std::string sub;
        int a = -1, b = 0;
        ss >> sub;
        if (sub == "id") {
            std::vector<std::string> codes;
            for (std::string code; ss >> code;) codes.push_back(code);
            FlowRunOnGameThread([codes] {
                for (const std::string& code : codes) Log("training records: %s is character %d", code.c_str(), FlowCharaUniqueId(code));
            });
            return;
        }
        ss >> a >> b;
        FlowRunOnGameThread([sub, a, b] {
            if (sub == "load") TrainingRecordsLoadSaved(a);
            if (sub == "option") TrainingRecordsSetSavedOption(a, b);
            if (sub == "entry") TrainingRecordsLogEntry(a);
            TrainingRecordsLog();
        });
    } else if (what == "shortcuts") {
        int index = -1, value = 0;
        ss >> index >> value;
        FlowRunOnGameThread([index, value] {
            TrainingShortcuts s{};
            if (!TrainingReadShortcuts(&s)) {
                Log("training: no shortcuts");
                return;
            }
            if (index >= 0 && index < static_cast<int>(s.size())) {
                s[index] = value;
                TrainingWriteShortcuts(s);
                if (TrainingNetActive()) TrainingNetReadShortcuts();
            }
            std::string text;
            for (int32_t v : s) text += std::to_string(v) + " ";
            Log("training: shortcuts %s", text.c_str());
        });
    } else if (what == "screen") {
        int item = -1;
        ss >> item;
        TrainingMenuScreenForTest(item);
    } else if (what == "opts") {
        FlowRunOnGameThread([] {
            TrainingOptions o{};
            if (!TrainingReadOptions(&o)) {
                Log("training: no live options");
                return;
            }
            std::string text;
            for (int v : o) text += std::to_string(v) + " ";
            Log("training: options %s", text.c_str());
        });
    } else if (what == "leave") {
        FlowRunOnGameThread([] { Log("training: leave %s", TrainingSendEvent(TrainingEvent::Exit) ? "sent" : "not in Training"); });
    } else if (what == "set" || what == "live") {
        int slot = -1, value = 0;
        ss >> slot >> value;
        if (slot < 0 || slot >= kTrainingOptionCount) return;
        const bool keepSave = what == "live";
        FlowRunOnGameThread([slot, value, keepSave] {
            TrainingOptions o{};
            if (!TrainingReadOptions(&o)) return;
            o[slot] = value;
            if (keepSave) Log("training: live option %d set to %d%s", slot, value, TrainingSetLive(o) ? "" : " (no live options)");
            else TrainingWriteOptions(o);
        });
    }
}

void FramemeterCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    FrameMeterSetForced(on != 0);
}

void BattledataCommand(const std::string&, std::stringstream& ss) {
    std::string what;
    ss >> what;
    if (what == "dump") FlowRunOnGameThread([] { BattleDataDumpLoaded(); });
    else BattleDataCheckSoon("asked");
    Log("battledata: mod paks: %s", BattleDataScanModPaks().Text().c_str());
}

// The battle data (rules, both players' records and the stage name) to
// Polarity\research\<tag>.bin, for comparing one battle's setup with another's.
void BddumpCommand(const std::string&, std::stringstream& ss) {
    std::string tag = "battledata";
    ss >> tag;
    FlowRunOnGameThread([tag] {
        constexpr size_t kBytes = 0x1800;
        const uint8_t* data = BattleData();
        if (!data || !IsReadable(data, kBytes)) return Log("bddump: no battle data");
        const std::wstring path = FilesResearchDir() + L"\\" + std::wstring(tag.begin(), tag.end()) + L".bin";
        FILE* f = _wfopen(path.c_str(), L"wb");
        if (!f) return Log("bddump: cannot write %s.bin", tag.c_str());
        std::fwrite(data, 1, kBytes, f);
        std::fclose(f);
        Log("bddump: battle data at %p to Polarity\\research\\%s.bin", static_cast<const void*>(data), tag.c_str());
    });
}

void FmlogCommand(const std::string&, std::stringstream& ss) {
    int ticks = 120;
    ss >> ticks;
    FrameMeterLog(ticks);
}

void HitboxesCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    HitboxesSetForced(on != 0);
}

void RdumpCommand(const std::string&, std::stringstream& ss) {
    std::string name, tag;
    ss >> name >> tag;
    FlowRunOnGameThread([=] { BattleDumpRegion(name, tag); });
}

void RdiffCommand(const std::string&, std::stringstream& ss) {
    std::string mode = "side", prefix;
    ss >> mode >> prefix;
    FlowRunOnGameThread([mode, prefix] { BattleDiffRegions(mode, prefix); });
}

void DumpbacCommand(const std::string&, std::stringstream& ss) {
    std::string name;
    ss >> name;
    FlowRunOnGameThread([name] { BattleDumpMoveFile(name); });
}

void RfindCommand(const std::string&, std::stringstream& ss) {
    std::string kind, a, b;
    ss >> kind >> a >> b;
    FlowRunOnGameThread([kind, a, b] { BattleFindInRegions(kind, a, b); });
}

void WarmupsleepCommand(const std::string&, std::stringstream& ss) {
    int ms = 0;
    ss >> ms;
    GameSetWarmupSleep(ms);
    Log("control: warm-up ticks wait %d ms", ms);
}

void WatchcameraCommand(const std::string&, std::stringstream& ss) {
    std::string when;
    ss >> when;
    if (when == "new") {
        GameWatchNextCamera();
        Log("control: the next battle camera is watched from its construction");
    } else {
        GameWatchCameraAtFreeze();
        Log("control: the camera is watched from the next freeze");
    }
}

void EmptystageCommand(const std::string&, std::stringstream&) {
    FlowTestEmptyStageRequest();
    Log("control: the next jump's stage request is emptied (test)");
}

void WarmupextraCommand(const std::string&, std::stringstream& ss) {
    int n = 0;
    ss >> n;
    GameSetWarmupExtra(n);
    Log("control: %d warm-up ticks after the objects", n);
}

void MappedlogCommand(const std::string&, std::stringstream& ss) {
    int updates = 0;
    ss >> updates;
    InputLogMapped(updates);
    Log("mappedlog: the input manager's pad 0 for the next %d updates, on change", updates);
}

void InputlogCommand(const std::string&, std::stringstream& ss) {
    int ticks = 0;
    ss >> ticks;
    BattleLogGameInputs(ticks);
}

void ResimtasksCommand(const std::string&, std::stringstream& ss) {
    std::vector<uintptr_t> rvas;
    std::string word;
    bool standard = false;
    while (ss >> word) {
        if (word == "off") continue;
        if (word == "default") {
            standard = true;
            continue;
        }
        if (word[0] == 'v') rvas.push_back(kResimTaskByClass | static_cast<uintptr_t>(std::stoull(word.substr(1), nullptr, 16)));
        else rvas.push_back(static_cast<uintptr_t>(std::stoull(word, nullptr, 16)));
    }
    FlowSetResimTaskSkip(standard ? FlowDefaultLeanResimTasks() : std::move(rvas));
}

void ResimskipCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    BattleSetResimPresentationSkip(on != 0);
}

void PhasecostCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    BattleSetPhaseTiming(on != 0);
}

void SerialjobsCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    BattleSetSerialJobs(on != 0);
}

void JoborderCommand(const std::string&, std::stringstream& ss) {
    int calls = 1;
    ss >> calls;
    BattleLogJobOrderNext(calls);
}

void StartprobeCommand(const std::string&, std::stringstream&) {
    BattleLogStartProbe();
}

void SoundrollbackCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    FlowSetSoundRollback(on != 0);
}

void FrameidsCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    GameSetFrameIds(on != 0);
    Log("restore: callbacks get %s frame id", on ? "the game's" : "the mod's old");
}

void LeanresimCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    GameSetLeanResim(on != 0);
    FlowSetResimTaskSkip(on ? FlowDefaultLeanResimTasks() : std::vector<uintptr_t>{});
    Log("resim: replayed ticks %s", on ? "without presentation the newest tick makes up for" : "each a whole battle update");
}

void ForcerollbackCommand(const std::string&, std::stringstream& ss) {
    std::vector<int> frames;
    uint32_t guessXor = 0;
    std::string w;
    while (ss >> w) {
        if (w == "xor") ss >> std::hex >> guessXor >> std::dec;
        else frames.push_back(std::atoi(w.c_str()));
    }
    ReplaySetForcedRollbacks(std::move(frames), guessXor);
}

void PtrtestCommand(const std::string&, std::stringstream& ss) {
    std::string how;
    ss >> how;
    FlowSetLegacyPointerTest(how == "old");
}

void KowaitmodeCommand(const std::string&, std::stringstream& ss) {
    int on = 1;
    ss >> on;
    FlowSetKoWaitRollback(on != 0);
}

void SoundlogCommand(const std::string&, std::stringstream& ss) {
    int count = 400;
    ss >> count;
    BattleLogSoundPlays(count);
}

void BonelogCommand(const std::string&, std::stringstream& ss) {
    int count = 200;
    std::string from;
    ss >> count >> from;
    BattleLogBonePositions(count, from.empty() ? 0 : std::stoull(from, nullptr, 16));
}

void DrawlogCommand(const std::string&, std::stringstream& ss) {
    std::string first;
    ss >> first;
    if (first == "ticks") {
        uint32_t from = 0, to = 0;
        ss >> from >> to;
        BattleLogRandomDrawsInTicks(from, to);
    } else {
        BattleLogRandomDraws(std::atoi(first.c_str()));
    }
}

void UniqueparamCommand(const std::string&, std::stringstream& ss) {
    int player = 0, index = 0, value = -1;
    ss >> player >> index >> value;
    BattleSetupSetUniqueParam(player, index, value);
    Log("uniqueparam: P%d [%d] = %d", player + 1, index, value);
}

void WatchregionCommand(const std::string&, std::stringstream& ss) {
    std::string name;
    size_t offset = 0;
    int bytes = 8;
    ss >> name >> std::hex >> offset >> std::dec >> bytes;
    GameWatchRegionOfNextBattle(name, offset, bytes);
}

void RoundinfoCommand(const std::string&, std::stringstream&) {
    FlowRunOnGameThread([] { FlowLogRoundInfo(); });
}

void RegionsCommand(const std::string&, std::stringstream& ss) {
    std::string first;
    ss >> first;
    if (first == "at") {
        uintptr_t address = 0;
        ss >> std::hex >> address;
        FlowRunOnGameThread([address] { BattleLogRegionAt(address); });
        return;
    }
    BattleLogRegionsOfSize(static_cast<size_t>(std::strtoull(first.c_str(), nullptr, 10)));
}

void PhasesCommand(const std::string&, std::stringstream&) {
    FlowLogPhaseMachine();
}

void TasklistCommand(const std::string&, std::stringstream& ss) {
    int calls = 3000;
    ss >> calls;
    FlowTaskCensus(calls);
}

void OutsidetestCommand(const std::string&, std::stringstream& ss) {
    int ticks = 8;
    std::string mode;
    ss >> ticks >> mode;
    if (ue4::EnsureObjects(ImageBase())) OutsideProbeRequest(nullptr, ticks, mode == "all");
    else Log("outside: object array not found");
}

void RecdiffCommand(const std::string&, std::stringstream&) {
    uint8_t* data = BattleData();
    if (!data) {
        Log("recdiff: no battle data");
    } else {
        for (uint32_t off = 0; off < battledata::kRecordStride; off += 4) {
            const int32_t a = *reinterpret_cast<int32_t*>(data + off);
            const int32_t b = *reinterpret_cast<int32_t*>(data + battledata::kRecordStride + off);
            if (a != b) Log("recdiff +0x%03x: P1 %d (%08x) P2 %d (%08x)", off, a, a, b, b);
        }
    }
}

void TransitionsCommand(const std::string&, std::stringstream& ss) {
    NetplayOptions& o = NetOptions();
    int on = 1;
    ss >> on;
    o.lockstepTransitions = on != 0;
    Log("netplay: round transitions %s for the next sessions", on ? "in lockstep" : "rolled back");
}

void SkipcallbacksCommand(const std::string&, std::stringstream& ss) {
    std::vector<uint64_t> keys;
    std::string word;
    while (ss >> word) {
        const size_t slash = word.find('/');
        if (slash == std::string::npos) continue;
        keys.push_back(std::stoull(word.substr(0, slash), nullptr, 16) << 32 | std::stoull(word.substr(slash + 1), nullptr, 16));
    }
    GameSetSkippedLoadCallbacks(std::move(keys));
}

void EbCommand(const std::string&, std::stringstream& ss) {
    std::string word;
    ss >> word;
    if (word == "list") {
        for (const eb::Fight& f : eb::Fights()) {
            Log("eb: %s: %s costume %d color %d version %d, stage %s, AI %d", f.key, f.chara, f.costume, f.color, f.version, f.stage,
                eb::AiLevel(f.difficulty));
        }
    } else if (word == "start") {
        std::string key, code = "RYU";
        ExtraBattlePick pick;
        ss >> key >> code >> pick.costume >> pick.color;
        pick.code = code;
        const eb::Fight* f = eb::FindFight(key);
        if (!f) Log("eb: no fight %s", key.c_str());
        else ExtraBattleStart(*f, pick, std::wstring(key.begin(), key.end()), "command");
    } else if (word == "set") {
        std::string off, value, kind;
        ss >> off >> value >> kind;
        uint32_t bits = 0;
        if (kind == "f") {
            const float v = std::stof(value);
            std::memcpy(&bits, &v, sizeof(bits));
        } else {
            bits = static_cast<uint32_t>(std::stol(value));
        }
        ExtraBattleSetOverride(static_cast<uint32_t>(std::stoul(off, nullptr, 16)), bits);
        Log("eb: next starts%s", ExtraBattleOverridesText().c_str());
    } else if (word == "reset") {
        ExtraBattleClearOverrides();
        Log("eb: overrides cleared");
    } else if (word == "rules") {
        // Each side's battle rule table (record +0x230, 42 rules of value,
        // default, min, max; set at rva 0x309330).
        constexpr uint32_t kRuleTable = 0x230;
        constexpr int kRuleCount = 0x2A;
        uint8_t* data = BattleData();
        for (int side = 0; data && side < 2; side++) {
            const auto* r = reinterpret_cast<const int32_t*>(data + side * battledata::kRecordStride + kRuleTable);
            std::string line;
            for (int id = 0; id < kRuleCount; id++, r += 4) {
                char one[48];
                std::snprintf(one, sizeof(one), " %02X=%d(%d %d..%d)", id, r[0], r[1], r[2], r[3]);
                line += one;
            }
            Log("eb: P%d rules%s", side + 1, line.c_str());
        }
    } else if (word == "hold") {
        // The game's own result flow held (1, as a start sets it) or not.
        int on = 1;
        ss >> on;
        FlowSetHoldExtraBattleResults(on != 0);
        Log("eb: the game's result flow %s", on ? "held" : "not held");
    } else if (word == "spec") {
        // A spec row's whole description, its line breaks shown as |.
        int id = 0;
        ss >> id;
        std::string text = FlowExtraBattleSpecText(id);
        for (char& c : text) {
            if (c == '\n') c = '|';
        }
        Log("eb: spec %d (%zu bytes): %s", id, text.size(), text.c_str());
    } else if (word == "retry") {
        ExtraBattleRetry();
    } else if (word == "back") {
        ExtraBattleBack();
    } else {
        const ExtraBattleState s = ExtraBattleNow();
        Log("eb: %s running %d finished %d cleared %d new record %d time %s%s", s.key.c_str(), s.running, s.finished, s.cleared,
            s.newRecord, eb::FormatClearTime(s.ms).c_str(), ExtraBattleOverridesText().c_str());
        for (const auto& [key, ms] : ExtraBattleRecords()) Log("eb: record %s %s", key.c_str(), eb::FormatClearTime(ms).c_str());
    }
}

constexpr Command kCommands[] = {
    {"eb", EbCommand},
    {"watchname", WatchnameCommand},
    {"watchphase", WatchphaseCommand},
    {"camrollback", CamrollbackCommand},
    {"camlog", CamrollbackCommand},
    {"hudstep", HudstepCommand},
    {"kabreseek", KabreseekCommand},
    {"redisplay", RedisplayCommand},
    {"camtrace", CamtraceCommand},
    {"cinelog", CinelogCommand},
    {"actorlog", ActorlogCommand},
    {"rcmp", RcmpCommand},
    {"rpeek", RpeekCommand},
    {"ptrscan", PtrscanCommand},
    {"rsnap", RsnapCommand},
    {"boxlog", BoxlogCommand},
    {"winsize", WinsizeCommand},
    {"ftrace", FtraceCommand},
    {"freeze", FreezeCommand},
    {"training", TrainingCommand},
    {"commandlist", CommandListCommand},
    {"framemeter", FramemeterCommand},
    {"battledata", BattledataCommand},
    {"fmlog", FmlogCommand},
    {"hitboxes", HitboxesCommand},
    {"rdump", RdumpCommand},
    {"bddump", BddumpCommand},
    {"rdiff", RdiffCommand},
    {"dumpbac", DumpbacCommand},
    {"rfind", RfindCommand},
    {"warmupsleep", WarmupsleepCommand},
    {"watchcamera", WatchcameraCommand},
    {"emptystage", EmptystageCommand},
    {"warmupextra", WarmupextraCommand},
    {"mappedlog", MappedlogCommand},
    {"inputlog", InputlogCommand},
    {"resimtasks", ResimtasksCommand},
    {"resimskip", ResimskipCommand},
    {"phasecost", PhasecostCommand},
    {"serialjobs", SerialjobsCommand},
    {"joborder", JoborderCommand},
    {"startprobe", StartprobeCommand},
    {"soundrollback", SoundrollbackCommand},
    {"frameids", FrameidsCommand},
    {"leanresim", LeanresimCommand},
    {"forcerollback", ForcerollbackCommand},
    {"ptrtest", PtrtestCommand},
    {"kowaitmode", KowaitmodeCommand},
    {"soundlog", SoundlogCommand},
    {"bonelog", BonelogCommand},
    {"drawlog", DrawlogCommand},
    {"uniqueparam", UniqueparamCommand},
    {"watchregion", WatchregionCommand},
    {"roundinfo", RoundinfoCommand},
    {"regions", RegionsCommand},
    {"phases", PhasesCommand},
    {"tasklist", TasklistCommand},
    {"outsidetest", OutsidetestCommand},
    {"recdiff", RecdiffCommand},
    {"transitions", TransitionsCommand},
    {"skipcallbacks", SkipcallbacksCommand},
};

} // namespace

std::span<const Command> CommandsBattle() { return kCommands; }

} // namespace sfv::mod
