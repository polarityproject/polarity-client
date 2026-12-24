#include "mod/overlay_internal.h"

#include "core/text.h"

#include <shellapi.h>

namespace sfv::mod::overlay {

bool InTrainingScene() { return FlowCurrentScene().find("Training") != std::string::npos; }

bool StartQuickTraining(const char* why) {
    InitChoices();
    if (!g_tables.loaded || !g_choices.initialised) {
        Log("overlay: Training (%s) waits for the game's tables", why);
        return false;
    }
    const NetplayOptions o = ChosenOptions();
    MatchSetup setup;
    if (o.hasPick && o.pick.character) setup.players[0] = o.pick;
    else setup.players[0].character = PackCode("RYU");
    setup.players[1].character = PackCode("RYU");
    // Always The Grid, not My Character's stage: a busy stage loads for long.
    const int stage = FlowStageIndex(kTrainingStage);
    setup.stage = stage < 0 ? kKeepStage : static_cast<uint16_t>(stage);
    FlowStartTraining(setup, why);
    return true;
}

void StartRoomTraining(const RoomsView& rooms) {
    const NetView nv = NetViewNow();
    if (g_roomTraining != RoomTraining::Off || (nv.phase != NetView::Phase::Idle && nv.phase != NetView::Phase::Ended)) return;
    if (rooms.watching >= 0) {
        RoomsWatch(-1);
        g_watchTable = -1;
    }
    g_roomTraining = RoomTraining::Asked;
    g_roomTrainingAt = ImGui::GetTime();
    Log("overlay: Training while waiting at a table");
    if (!StartQuickTraining("room")) {
        g_roomTraining = RoomTraining::Off;
        return;
    }
    // The hub's launch: the loading modal over the room screen until Training's scene.
    g_trainingLaunch = StartHubLaunch();
    HubSetLoading(TR(Str::hub_training_load_room_kicker), TR(Str::hub_training_load_title), "");
}

void StepRoomTraining() {
    if (g_roomTraining == RoomTraining::Off) return;
    const bool training = InTrainingScene();
    if (g_roomTraining == RoomTraining::Asked) {
        if (training) g_roomTraining = RoomTraining::In;
        else if (ImGui::GetTime() - g_roomTrainingAt > kRoomTrainingWait) {
            Log("overlay: Training did not start");
            g_roomTraining = RoomTraining::Off;
        }
        return;
    }
    if (!training) {
        Log("overlay: back from Training (%s)", FlowCurrentScene().c_str());
        g_roomTraining = RoomTraining::Off;
        return;
    }
    const RoomsView rooms = RoomsSnapshot();
    if (rooms.state != RoomsView::State::Room) return;
    for (size_t t = 0; t < rooms.tableViews.size(); t++) {
        const keeper::TableState& s = rooms.tableViews[t].s;
        if (s.phase != keeper::TablePhase::Call || (s.seat[0] != rooms.self && s.seat[1] != rooms.self)) continue;
        Log("overlay: Table %zu calls (call %u): Training ends", t + 1, s.call);
        g_roomTraining = RoomTraining::Off;
        FlowChangeScene("MainMenuState");
        return;
    }
}

void StartTableWatch(const WatchTicket& w) {
    g_backToRooms = true;
    g_watchTable = w.table;
    MatchTicket mt;
    mt.host = false;
    mt.spectate = true;
    mt.watchFromFirst = true;
    mt.roomCode = w.code;
    ParseRules(w.rules, &mt.rules);
    mt.after = AfterMatch::Set;
    LoadTables();
    InitChoices();
    const NetplayOptions o = ChosenOptions();
    Log("overlay: watching table %d's set: joining %s", w.table + 1, w.code.c_str());
    Act([mt, o] { NetPlayTicket(mt, o); });
}

void StartTableSession(const keeper::TableTicket& t) {
    g_backToRooms = true;
    MatchTicket mt;
    mt.host = t.host;
    mt.roomCode = t.code;
    mt.seatToken = t.token;
    ParseRules(t.rules, &mt.rules);
    mt.after = AfterMatch::Set;
    LoadTables();
    InitChoices();
    if (!NetOptions().hasPick) ApplyProfileFavorite(g_choices);
    PickValid(g_choices);
    NetplayOptions o = ChosenOptions();
    o.autoReady = true;
    if (g_tableDelay >= 0) o.inputDelay = static_cast<uint8_t>(g_tableDelay);
    g_choices.delay = o.inputDelay;
    Log("overlay: table %d's set: %s (delay %u)", t.table + 1, t.host ? "opening the match room" : ("joining " + t.code).c_str(),
        o.inputDelay);
    Act([mt, o] { NetPlayTicket(mt, o); });
    RoomsTableSession(t.table, t.host, t.rules);
}

void DrawHubFrame(bool takeInput) {
    constexpr double kFadeSeconds = 0.16;
    static HubScreen shown = HubScreen::None;
    static double changedAt = -1;
    ui::g_backdropEnd = -1;
    g_hubScreen = HubScreen::None;
    DrawHubScreens(takeInput);
    const double now = ImGui::GetTime();
    if (g_hubScreen != shown) {
        if (shown != HubScreen::None && g_hubScreen != HubScreen::None) changedAt = now;
        shown = g_hubScreen;
    }
    const float alpha = changedAt < 0 ? 1.0f : static_cast<float>(std::clamp((now - changedAt) / kFadeSeconds, 0.0, 1.0));
    if (alpha < 1 && ui::g_backdropEnd >= 0) {
        const float eased = 1 - (1 - alpha) * (1 - alpha);
        ui::FadeFrom(ImGui::GetBackgroundDrawList(), ui::g_backdropEnd, eased);
    }
}

namespace {

// The card's Costume and Color rows: the names of `code`'s costume and color.
void SetLookLabels(CardPick& p, const std::string& code, int costume, int color) {
    const auto it = std::find(g_tables.charas.begin(), g_tables.charas.end(), code);
    if (it == g_tables.charas.end()) return;
    const int chara = static_cast<int>(it - g_tables.charas.begin());
    const int slot = CostumeSlot(chara, costume);
    if (chara < static_cast<int>(g_tables.costumeNames.size()) && slot >= 0 && slot < static_cast<int>(g_tables.costumeNames[chara].size())) {
        p.costume = g_tables.costumeNames[chara][slot];
    }
    p.color = ColorLabel(color);
    const auto swatch = SwatchOf(chara, slot, color);
    p.swatch1 = swatch.first;
    p.swatch2 = swatch.second;
}

} // namespace

CardPick TablePick(const NetplayOptions& o, const std::string& favorite) {
    CardPick p;
    if (o.hasPick) {
        const bool eleven = IsElevenSetup(o.pick);
        p.chara = eleven ? "ELV" : UnpackCode(o.pick.character);
        p.vskill = o.pick.vskill + 1;
        p.vtrigger = o.pick.vtrigger + 1;
        p.editable = !eleven;
        if (!eleven) SetLookLabels(p, p.chara, o.pick.costume, o.pick.color);
        return p;
    }
    p.chara = favorite;
    p.editable = favorite != "ELV";
    std::lock_guard lock(g_favoritesMutex);
    for (const FavoriteChara& f : g_favorites.charas) {
        if (f.code != favorite) continue;
        p.vskill = std::clamp(f.vskill + 1, 1, 2);
        p.vtrigger = std::clamp(f.vtrigger + 1, 1, 2);
        SetLookLabels(p, favorite, f.costume, f.color);
    }
    return p;
}

// The choices as the table pick has them (else the profile's favorite).
// False for Eleven (a random fighter each time) or a pick not in the tables.
bool TableChoices(Choices& c) {
    const NetplayOptions now = NetOptions();
    if (!now.hasPick) {
        ApplyProfileFavorite(c);
        return true;
    }
    if (IsElevenSetup(now.pick)) return false;
    const std::string code = UnpackCode(now.pick.character);
    const auto it = std::find(g_tables.charas.begin(), g_tables.charas.end(), code);
    if (it == g_tables.charas.end()) return false;
    c.chara = static_cast<int>(it - g_tables.charas.begin());
    c.costume = now.pick.costume;
    c.color = now.pick.color;
    c.vskill = now.pick.vskill + 1;
    c.vtrigger = now.pick.vtrigger + 1;
    c.variant = now.pick.variation;
    c.comment = now.pick.comment;
    return true;
}

// The choices become the table pick: now outside a session, for the next one
// during it; saved either way.
void CommitTablePick() {
    Choices& c = g_choices;
    c.pick = true;
    PickValid(c);
    const NetplayOptions o = ChosenOptions();
    const NetView::Phase phase = NetViewNow().phase;
    const bool idle = phase == NetView::Phase::Idle || phase == NetView::Phase::Ended;
    Act([o, idle] {
        if (idle) NetSetPick(o.hasPick, o.pick);
        else {
            NetOptions().hasPick = o.hasPick;
            NetOptions().pick = o.pick;
        }
        if (!g_panelPath.empty()) ConfigSaveNetplayChoices(g_panelPath, NetOptions(), NetOptions().stageCode);
    });
}

// The card's Character list: that character with its saved loadout.
void SetTableCharacter(const std::string& code) {
    InitChoices();
    if (!g_choices.initialised) return;
    const auto it = std::find(g_tables.charas.begin(), g_tables.charas.end(), code);
    if (it == g_tables.charas.end()) return;
    Choices& c = g_choices;
    if (!TableChoices(c)) c.chara = ElevenIndex();
    SwitchCharacter(c, static_cast<int>(it - g_tables.charas.begin()));
    CommitTablePick();
    Log("overlay: the card's character: %s costume %d color %d V-Skill %d V-Trigger %d", g_tables.charas[c.chara].c_str(), c.costume, c.color,
        c.vskill, c.vtrigger);
}

void SetTableSkills(int vskill, int vtrigger) {
    InitChoices();
    if (!g_choices.initialised) return;
    Choices& c = g_choices;
    if (!TableChoices(c)) return;
    if (vskill > 0) c.vskill = vskill;
    if (vtrigger > 0) c.vtrigger = vtrigger;
    CommitTablePick();
    Log("overlay: the card's pick: %s V-Skill %d V-Trigger %d", g_tables.charas[c.chara].c_str(), c.vskill, c.vtrigger);
}

// The card's Costume (row 0 of StepRow) or Color (row 1) row stepped; saved
// as My Character's pick and the character's loadout.
void StepTableLook(int row, int delta) {
    InitChoices();
    if (!g_choices.initialised) return;
    Choices& c = g_choices;
    if (!TableChoices(c) || IsEleven(c.chara)) return;
    StepRow(c, row, delta);
    CommitTablePick();
    Log("overlay: the card's pick: %s costume %d color %d", g_tables.charas[c.chara].c_str(), c.costume, c.color);
}

void OpenHubRooms(const NetplayOptions& o) {
    g_nameSeen = NetLocalPlayerName();
    g_nameChanged = false;
    RoomsOpen(o.server, g_nameSeen, o.server == kDefaultServer ? kDefaultServerAlsoPort : o.serverAlsoPort, o.keeperKey);
}

std::string StageLabelOf(uint16_t stage) {
    const std::string code = FlowStageCode(stage);
    for (size_t i = 0; i < g_tables.stages.size(); i++) {
        if (g_tables.stages[i] == code) return i < g_tables.stageLabels.size() ? g_tables.stageLabels[i] : "";
        for (size_t k = 0; i < g_tables.settings.size() && k < g_tables.settings[i].size(); k++) {
            if (g_tables.settings[i][k] == code && i < g_tables.settingLabels.size() && k < g_tables.settingLabels[i].size()) {
                return g_tables.settingLabels[i][k];
            }
        }
    }
    return "";
}

std::atomic<bool> g_entering{false}, g_entered{false};
std::function<void()> g_enterOpen;

// Entering an online mode (Custom Rooms; later ones the same way): the
// player's pick loads first, behind the hub's loading modal (no input), then
// `open` shows the mode's screen. A load can stall the game for seconds; here
// that happens while the player waits on purpose, not at the hub or before a
// match. Nothing to load (no pick, Eleven, already loaded): `open` at once.
// `mode` names the mode in the log; `kicker` is the modal's, translated.
void EnterOnlineMode(const char* mode, const char* kicker, std::function<void()> open) {
    if (g_entering) return;
    const NetplayOptions o = NetOptions();
    if (!o.hasPick || !o.pick.character || IsElevenSetup(o.pick)) {
        open();
        return;
    }
    const std::string code = UnpackCode(o.pick.character);
    g_enterOpen = std::move(open);
    g_entered = false;
    g_entering = true;
    HubSetLoading(kicker, TR(Str::hub_loading_title), TRF(Str::hub_loading_text, CharaLabel(code).c_str()));
    Log("overlay: entering %s: loading %s costume %d first", mode, code.c_str(), o.pick.costume);
    FlowPreloadCharacters({{code, static_cast<int>(o.pick.costume)}}, [] { g_entered = true; }, "online mode");
}

void FinishEnteringOnlineMode() {
    if (!g_entering || !g_entered) return;
    g_entering = false;
    HubSetLoading("", "", "");
    std::function<void()> open = std::move(g_enterOpen);
    g_enterOpen = nullptr;
    if (open) open();
}

void OpenCustomRooms() {
    EnterOnlineMode("custom rooms", TR(Str::hub_tile_rooms), [] {
        RoomsClearNotice();
        RoomsScreenShow();
    });
}

void ConnectCfn() {
    // Once the new game is started, this one only waits to close.
    static bool started = false;
    if (started) return;
    std::string error;
    g_cfnError.clear();
    started = CfnModeStart(g_window, &error);
    if (!started) g_cfnError = error;
}

void DrawHubScreens(bool takeInput) {
    NetplayOptions& o = NetOptions();
    FinishEnteringOnlineMode();
    if (g_roomsWhenReady && g_tables.loaded) {
        g_roomsWhenReady = false;
        OpenCustomRooms();
    }
    if (!RoomsOpened()) {
        OpenHubRooms(o);
    }
    if (const std::string name = NetLocalPlayerName(); name != g_nameSeen) {
        g_nameSeen = name;
        g_nameChanged = RoomsOpened();
    }
    if (g_nameChanged && RoomsOpened()) {
        using S = RoomsView::State;
        const S now = RoomsSnapshot().state;
        if (now != S::Room && now != S::Creating && now != S::Joining) {
            Log("hub: the name is now %s: the rooms server again under it", NetLocalPlayerName().c_str());
            OpenHubRooms(o);
        }
    }
    const RoomsView rooms = RoomsSnapshot();
    g_hubScreen = SettingsScreenOpen()                    ? HubScreen::Settings
                  : g_myCharacterOpen                     ? HubScreen::MyCharacter
                  : rooms.state == RoomsView::State::Room ? HubScreen::Room
                  : RoomsScreenOpen()                     ? HubScreen::RoomBrowser
                  : ExtraBattlesOpen()                    ? HubScreen::ExtraBattles
                                                          : HubScreen::Hub;
    static uint64_t failedSince = 0;
    if (rooms.state == RoomsView::State::Failed) {
        const uint64_t now = GetTickCount64();
        if (!failedSince) failedSince = now;
        else if (now - failedSince >= 10000) {
            failedSince = 0;
            Log("hub: the rooms server again (%s)", o.server.c_str());
            OpenHubRooms(o);
        }
    } else failedSince = 0;
    if (RoomsScreenOpen() && !SettingsScreenOpen() && rooms.state == RoomsView::State::Failed) {
        Log("hub: the rooms server is gone: the rooms screen gives way to the hub's modal");
        RoomsScreenHide();
        HubShowRoomsProblem();
    }
    const UpdateView update = UpdateViewNow();
    if (RoomsScreenOpen() && !SettingsScreenOpen() && UpdatePending(update) && rooms.state != RoomsView::State::Room &&
        rooms.state != RoomsView::State::Creating && rooms.state != RoomsView::State::Joining) {
        Log("hub: Polarity %s is out: the rooms screen gives way to the hub's update modal", update.latest.c_str());
        RoomsScreenHide();
        HubOpenUpdateModal();
    }
    static std::string offered;
    if (HubUpdateModalOpen()) offered = update.latest;
    if (HubOpen() && !RoomsScreenOpen() && !SettingsScreenOpen() && update.state == UpdateView::State::Available &&
        update.latest != offered && !HubUpdateModalOpen()) {
        offered = update.latest;
        HubOpenUpdateModal();
    }
    HubLive live;
    live.player = NetLocalPlayerName();
    live.server = o.server == kDefaultServer ? std::string(TR(Str::common_public_server)) : o.server;
    using S = RoomsView::State;
    live.serverState = rooms.state == S::Off ? 0 : rooms.state == S::Connecting ? 1
                                               : rooms.state == S::Failed       ? 3
                                                                                : 2;
    live.version = g_build;
    if (rooms.state == S::Failed) live.roomsState = TR(Str::hub_rooms_cant_connect);
    else if (!rooms.otherBuild.empty() && !rooms.keeper) live.roomsState = TR(Str::hub_rooms_update_needed);
    else if (rooms.state == S::NoLobby || ((rooms.state == S::Lobby || rooms.state == S::Room) && !rooms.keeper)) live.roomsState = TR(Str::hub_rooms_unavailable);
    else if (rooms.keeper && (rooms.state == S::Browsing || rooms.state == S::Lobby || rooms.state == S::Room)) {
        const int n = rooms.summary.publicRooms, p = rooms.summary.players;
        live.roomsState = TRF(n == 1 ? (p == 1 ? Str::hub_rooms_count_room_player : Str::hub_rooms_count_room_players)
                                     : (p == 1 ? Str::hub_rooms_count_rooms_player : Str::hub_rooms_count_rooms_players),
                              n, p);
    }
    if (!g_tables.loaded) live.roomsState = TR(Str::hub_rooms_getting_ready);
    using RP = HubLive::RoomsProblem;
    live.roomsServer = o.server;
    live.update = update;
    live.restartError = g_restartError;
    live.cfnOffered = CfnModeOffered();
    live.cfnMods = CfnModeBattleMods();
    live.cfnError = g_cfnError;
    if (UpdatePending(update)) live.roomsProblem = RP::UpdatePending;
    else if (update.state == UpdateView::State::Checking) live.roomsProblem = RP::CheckingUpdate;
    else if (rooms.state == S::Failed) live.roomsProblem = RP::Unreachable;
    else if (!rooms.otherBuild.empty() && !rooms.keeper) live.roomsProblem = RP::UpdateNeeded, live.roomsBuild = rooms.otherBuild;
    else if (rooms.state == S::Off || rooms.state == S::Connecting || rooms.state == S::Finding) live.roomsProblem = RP::Connecting;
    else if (rooms.state == S::NoLobby || !rooms.keeper) live.roomsProblem = RP::Offline;
    live.roomsInfo = TR(Str::hub_rooms_info);
    live.logInfo = BattleLogInfo();
    live.extraInfo = ExtraBattlesInfo();
    {
        std::lock_guard lock(g_favoritesMutex);
        live.offlineChara = g_favorites.chara.empty() ? "RYU" : g_favorites.chara;
        live.offlineStage = g_favorites.stage;
    }
    RoomsSetCharacter(!o.hasPick ? live.offlineChara : IsElevenSetup(o.pick) ? std::string("ELV")
                                                                             : UnpackCode(o.pick.character));
    const CardPick tablePick = TablePick(o, live.offlineChara);
    if (tablePick.editable) RoomsSetSkills(tablePick.vskill, tablePick.vtrigger);
    else RoomsSetSkills(0, 0);
    RoomSetCardPick(tablePick);
    live.myChara = tablePick.chara.empty() ? live.offlineChara : tablePick.chara;
    live.myStage = live.offlineStage;
    for (size_t i = 0; i < g_tables.stages.size(); i++) {
        if (g_tables.stages[i] == o.stageCode) live.myStage = o.stageCode;
    }
    live.mySubtitle = live.myChara == "ELV" ? std::string(TR(Str::hub_my_eleven))
                                            : TRF(Str::hub_my_skills, CharaLabel(live.myChara).c_str(), tablePick.vskill, tablePick.vtrigger);
    live.roomsChara = "CNL";
    live.roomsStage = "CHN";
    if (live.offlineStage.empty() && !g_tables.stages.empty()) live.offlineStage = g_tables.stages.front();
    static bool warmed = false;
    if (!warmed) {
        warmed = true;
        HubWarmTextures(live);
    }
    const HubFonts fonts{g_fontHuge, g_fontBig, g_fontBody, g_fontBold};
    if (BattleLogOpen()) {
        BattleLogLive bl;
        bl.myName = NetLocalPlayerName();
        bl.buildId = NetGameBuildId();
        bl.charaName = [](uint32_t c) { return CharaLabel(UnpackCode(c)); };
        bl.stageName = [](uint16_t s) { return StageLabelOf(s); };
        bl.launching = g_logLaunch.active;
        BattleLogInput in;
        BattleLogDraw(fonts, bl, takeInput && !g_logLaunch.active, &in);
        if (in.back) BattleLogHide();
        if (!in.watch.empty() && !g_logLaunch.active) {
            Log("battle log: watching %s", in.watch.c_str());
            g_logLaunch = StartHubLaunch();
            ReplayRequestView(in.watch, in.watchTitle, [] { g_reopenLog = true; });
            if (!BattleCurrentFrameDriver()) {
                g_logLaunch = {};
                AddToast(TR(Str::hub_toast_bad_replay), kRed, 4);
            }
        }
        if (g_logLaunch.active && StepHubLaunch(g_logLaunch, "battle log")) {
            BattleLogHide();
            HubHide();
        }
        return;
    }
    if (SettingsScreenOpen()) {
        SettingsInput in;
        const bool modal = g_benchModal != BenchModal::None;
        SettingsScreenDraw(fonts, BuildVersion(), SettingsRows(), takeInput && !modal, &in);
        if (!in.row.empty()) ApplySetting(in);
        if (in.back && !modal) SettingsScreenHide();
        if (modal) DrawBenchmarkModal(fonts, takeInput);
        return;
    }
    static std::string roomShown;
    if (rooms.state == S::Room) {
        if (roomShown != rooms.room) {
            roomShown = rooms.room;
            RoomReset();
            RoomsScreenShow();
            if (!g_createRules.empty() && rooms.owner == rooms.self) RoomQueueTableRules(g_createRules);
            g_createRules.clear();
        }
        unsigned opponentPing = 0;
        for (const TableView& t : rooms.tableViews) {
            for (int i = 0; i < 2; i++) {
                if (t.s.seat[i] != rooms.self || !t.s.seat[1 - i]) continue;
                for (const RoomMember& m : rooms.members) {
                    if (m.id == t.s.seat[1 - i] && m.pingMs > 0) opponentPing = static_cast<unsigned>(m.pingMs);
                }
            }
        }
        RoomSetCardDelay(NetPreferredDelay(opponentPing));
        // Again whenever the owned count changes: the profile's list is read
        // after the tables, so at first nothing counts as owned.
        static int ownedSent = -1;
        if (g_tables.loaded) {
            const int count = static_cast<int>(std::min(g_tables.charas.size(), g_tables.labels.size()));
            int owned = 0;
            for (int i = 0; i < count; i++) owned += CharaOwned(i) ? 1 : 0;
            if (owned != ownedSent) {
                ownedSent = owned;
                std::vector<RoomChara> charas;
                for (int i = 0; i < count; i++) charas.push_back({g_tables.charas[i], g_tables.labels[i], CharaOwned(i)});
                RoomSetCharas(std::move(charas));
            }
        }
        static bool namesSet = false;
        if (!namesSet && g_tables.loaded) {
            namesSet = true;
            std::map<std::string, std::pair<std::vector<std::string>, std::vector<std::string>>> skills;
            for (size_t i = 0; i < g_tables.charas.size() && i < g_tables.vskills.size() && i < g_tables.vtriggers.size(); i++) {
                skills[g_tables.charas[i]] = {g_tables.vskills[i], g_tables.vtriggers[i]};
            }
            RoomSetSkillNames(std::move(skills));
        }
        RoomScreenInput in;
        {
            const NetView nv = NetViewNow();
            using P = NetView::Phase;
            TableHandoff h;
            h.session = nv.setPlay && nv.phase != P::Idle && nv.phase != P::Ended;
            h.roomOpen = h.session && nv.phase != P::Connecting;
            h.linked = h.session && nv.seats[0].present && nv.seats[1].present && nv.phase != P::Hosting && nv.phase != P::Joining &&
                       nv.phase != P::Connecting;
            h.pingMs = nv.link.samples ? nv.link.pingMs : nv.linkPingMs;
            h.path = nv.linkPath == NetView::Path::Direct ? 1 : nv.linkPath == NetView::Path::Relayed ? 2
                                                                                                      : 0;
            h.preloaded[0] = h.linked && nv.seats[0].preloaded;
            h.preloaded[1] = h.linked && nv.seats[1].preloaded;
            h.jumping = h.session && (nv.phase == P::Jumping || nv.phase == P::Loading || nv.phase == P::Running);
            h.played = h.session ? nv.played : 0;
            RoomSetTableHandoff(h);
        }
        const bool loading = g_trainingLaunch.active && HubDrawLoadingOver(fonts);
        if (!g_myCharacterOpen) RoomDrawScreen(fonts, rooms, takeInput && !loading, &in);
        if (in.cancelHandoff) {
            RoomsCancelHandoff();
            Log("overlay: the connecting modal's Cancel");
        }
        if (!in.request.empty()) RoomsTable(in.request, in.args);
        if (in.delay >= 0) g_tableDelay = in.delay;
        if (in.vskill > 0 || in.vtrigger > 0) SetTableSkills(in.vskill, in.vtrigger);
        if (!in.chara.empty()) SetTableCharacter(in.chara);
        if (in.costumeStep) StepTableLook(0, in.costumeStep);
        if (in.colorStep) StepTableLook(1, in.colorStep);
        if (in.myCharacter && !g_myCharacterOpen) OpenMyCharacter();
        if (in.training) StartRoomTraining(rooms);
        if (in.watch != -2) {
            const NetView nv = NetViewNow();
            using P = NetView::Phase;
            if (nv.spectator && (nv.phase == P::Jumping || nv.phase == P::Loading || nv.phase == P::Running)) {
                Log("overlay: the room screen's watch toggle ignored while the watched match is on");
            } else {
                RoomsWatch(in.watch);
                if (in.watch < 0) g_watchTable = -1;
            }
        }
        if (in.clearNotice) RoomsClearNotice();
        else if (g_myCharacterOpen) DrawMyCharacter(rooms, takeInput);
        if (!in.chat.empty() && !RoomsChat(in.chat)) {
            Log("rooms: a chat line held back (one a second)");
            AddToast(TR(Str::hub_toast_slow_down), ImVec4(1, 0.8f, 0.4f, 1), 2);
        }
        if (in.copiedCode) AddToast(TR(Str::hub_toast_code_copied), ImVec4(1, 1, 1, 1), 2);
        if (in.leave) RoomsLeave();
        return;
    }
    roomShown.clear();
    if (g_myCharacterOpen) {
        DrawMyCharacter(rooms, takeInput);
        return;
    }
    if (ExtraBattlesOpen()) {
        ExtraBattlesLive el;
        el.chara = ExtraBattleFighter().code;
        el.charaName = CharaLabel(el.chara);
        el.launching = g_extraLaunch.active;
        ExtraBattlesInput in;
        const bool loading = g_extraLaunch.active && HubDrawLoadingOver(fonts);
        ExtraBattlesDraw(fonts, el, takeInput && !loading, &in);
        if (in.back) ExtraBattlesHide();
        if (in.fighter && g_tables.loaded) OpenMyCharacter();
        if (in.fight) LaunchExtraBattle(*in.fight);
        return;
    }
    if (!RoomsScreenOpen()) RoomsPeek("");
    if (RoomsScreenOpen()) {
        RoomsScreenInput in;
        RoomsScreenDraw(fonts, rooms, takeInput, &in);
        RoomsPeek(in.focusedRoom);
        if (in.clearNotice) RoomsClearNotice();
        if (in.settings_) SettingsScreenShow(rooms.otherBuild.empty() ? "server" : "check");
        if (in.create) {
            g_createRules = in.tableRules;
            RoomsCreate(in.settings);
        }
        if (!in.join.empty()) {
            g_createRules.clear();
            RoomsJoin(in.join);
        }
        if (in.back) RoomsScreenHide();
        return;
    }
    switch (HubDraw(fonts, live, takeInput)) {
        case HubAction::PlayOffline:
            HubHide();
            RoomsClose();
            break;
        case HubAction::CustomRooms:
            if (UpdateCheckIfStale(5 * 60 * 1000)) {
                HubShowRoomsProblem();
                break;
            }
            if (!g_tables.loaded) {
                g_roomsWhenReady = true;
                break;
            }
            OpenCustomRooms();
            break;
        case HubAction::Settings:
            SettingsScreenShow();
            break;
        case HubAction::BattleLog:
            BattleLogShow();
            break;
        case HubAction::MyCharacter:
            if (g_tables.loaded) OpenMyCharacter();
            break;
        case HubAction::QuickTraining: LaunchQuickTraining("quick training"); break;
        case HubAction::Discord:
            // The site redirects it to the current invite (polarity-web _redirects).
            ShellExecuteW(nullptr, L"open", L"https://polaritymod.link/discord", nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case HubAction::UpdateInstall:
            g_restartError.clear();
            UpdateInstall();
            break;
        case HubAction::UpdateRestart: {
            std::string error;
            if (!GameRestart(g_window, RestartWith::Polarity, &error)) g_restartError = error;
            break;
        }
        case HubAction::ConnectCfn: ConnectCfn(); break;
        case HubAction::ExtraBattles: ExtraBattlesShow(); break;
        case HubAction::UpdateRetry:
            UpdateCheck();
            break;
        case HubAction::RetryRooms:
            Log("hub: the rooms server again, asked for (%s)", o.server.c_str());
            OpenHubRooms(o);
            break;
        case HubAction::None:
            break;
    }
}

} // namespace sfv::mod::overlay
