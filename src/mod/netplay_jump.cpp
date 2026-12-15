#include "mod/netplay_internal.h"

#include "core/keeper_protocol.h"
#include "core/text.h"
#include "mod/battle_data.h"

#include <map>
#include <sstream>

namespace sfv::mod::netplay {

namespace {

constexpr auto kStatusSlot = static_cast<size_t>(TrainingOption::Status);

// Online Training: both games start from the host's saved options (they come
// with its recordings), or the game's defaults, with the dummy's status asked
// for (P2 under the other player's control by default), whatever each save
// holds.
TrainingOptions OnlineTrainingStart(const TrainingRecordSet& host) {
    TrainingOptions start = host.haveTraining ? host.training : TrainingDefaults();
    start[kStatusSlot] = static_cast<int>(g_onlineTrainingStatus.load());
    return start;
}

} // namespace

void NetplayDriver::ReleaseResults() {
    if (!holdOverResults_.exchange(false)) return;
    InputIsolatePads(false);
    InputBlockPause(false);
    BattleDetachFrameDriver();
}

int NetplayDriver::ViewerSide() const { return role_ == Role::Spectator || host_ ? 0 : 1; }

void NetplayDriver::BeginJump() {
    {
        const bool table = ticket_.after == AfterMatch::Set;
        int played = 0;
        {
            std::lock_guard lock(mutex_);
            played = shared_.played;
        }
        const bool fresh = setKey_ == 0 || (table ? played == 0 : GetState() == State::Lobby);
        if (fresh) {
            setKey_ = matchId_.load();
            setGame_ = 0;
            setWins_[0] = setWins_[1] = 0;
            setRule_ = table && ticket_.rules.firstTo > 0 ? "First to " + std::to_string(ticket_.rules.firstTo) : "";
        }
        setGame_++;
        matchWinner_ = -1;
        matchRounds_.clear();
        matchRoundWins_[0] = matchRoundWins_[1] = 0;
    }
    switchNow_ = false;
    saveReplay_ = false;
    switchesAtJump_ = FlowBattleSceneSwitches();
    ReleaseResults();
    if (nextDelay_ >= 0) options_.inputDelay = static_cast<uint8_t>(nextDelay_.exchange(kDelayUnchanged));
    const MatchSetup shown = ShownSetup(shared_.setup, ViewerSide(), BattleSetupLookRules());
    for (int p = 0; p < kNumPlayers; p++) {
        if (shown.players[p].color != shared_.setup.players[p].color) {
            Log("netplay: both players on one look: P%d shows here in color %u (picked %u)", p + 1, shown.players[p].color + 1u,
                shared_.setup.players[p].color + 1u);
        }
    }
    MatchSetup pending = shown;
    {
        std::lock_guard lock(mutex_);
        pending.played = static_cast<uint16_t>(shared_.played);
    }
    BattleSetupSetPending(pending, TrainingSession());
    TrainingHudSetOnline(TrainingSession());
    creationsAtJump_ = BattleSetupCreations();
    warmedUp_ = false;
    trainingPreset_ = false;
    frozenFrames_ = 0;
    selfLoaded_ = false;
    peerLoaded_ = false;
    startsDifferAt_ = {};
    startsDifferEnded_ = false;
    myChoice_ = Choice::None;
    specWanted_ = 0;
    specPlayed_ = 0;
    {
        std::lock_guard lock(mutex_);
        shared_.inbound.clear();
        for (auto& seat : shared_.seats) seat.choice = Choice::None;
        shared_.live = NetView{};
    }
    watchingMatch_ = 0;
    liveMatch_ = matchId_.load();
    recordsSentFrom_ = Clock::now();
    if (jump_.joinable()) jump_.join();
    matchLive_ = true;
    ReportsSetMatchRunning(true);
    SetState(State::Jumping);
    BattleSetFrameDriver(this);
    jump_ = std::thread([this] {
        ThreadGuard running;
        RunJump();
    });
}

void NetplayDriver::RunJump() {
    FlowSetPendingStage(shared_.setup.stage == kKeepStage ? "" : FlowStageCode(shared_.setup.stage));
    Log("netplay: jumping into the battle (stage %s)", shared_.setup.stage == kKeepStage ? "as prepared" : FlowStageCode(shared_.setup.stage).c_str());
    FlowJumpToBattle(TrainingSession() ? BattleKind::Training : BattleKind::Versus);
    const auto direct = Clock::now() + std::chrono::seconds(kDirectJumpSeconds);
    while (!stop_ && !Stopping() && GetState() == State::Jumping && BattleSetupCreations() == creationsAtJump_ &&
           Clock::now() < direct) {
        Sleep(kJumpPollMs);
    }
    if (stop_ || Stopping() || GetState() != State::Jumping || BattleSetupCreations() != creationsAtJump_) return;
    Log("netplay: no battle %d s after the jump", kDirectJumpSeconds);
    SetStatus(Say(Str::net_end_no_battle));
    EndSession(Say(Str::net_end_no_battle));
}

bool NetplayDriver::FrameWhileLoading(SfvGame& game) {
    if (BattleSetupCreations() == creationsAtJump_) return false;

    if (!warmedUp_) {
        game.ForgetBattleObjects();
        warmedUp_ = true;
        objectsReady_ = false;
        game.BeginWarmup();
        RecordsPrepare();
        SetState(State::Loading);
        InputBlockPause(true);
        Log("netplay: battle created");
    }
    if (!objectsReady_) {
        if (RecordsWait()) return true;
        // The fighters take their places from the live options, which each
        // game read from its own save: both get the same ones first.
        if (TrainingSession() && !trainingPreset_ && TrainingLiveOptions()) {
            trainingPreset_ = TrainingSetLive(OnlineTrainingStart(recordSets_[0]));
            Log("netplay: online training: start options set at warmup tick %d (%s)", game.WarmupTicks(),
                recordSets_[0].haveTraining ? "the host's" : "the game's defaults");
        }
        if (game.WarmupStep()) {
            if (game.WarmupTicks() % kWarmupLogEvery == 0) Log("netplay: still no battle objects after %d ticks", game.WarmupTicks());
            return true;
        }
        objectsReady_ = true;
        // The recording slowdown reads the update count, which still holds
        // this game's own number of warm-up ticks.
        if (TrainingSession()) game.ZeroUpdateCount();
        if (TrainingSession()) TrainingNetBegin(role_ == Role::Spectator ? -1 : host_ ? 0
                                                                                      : 1,
                                                OnlineTrainingStart(recordSets_[0]), &recordSets_);
        InputIsolatePads(true);
        game.exclusiveTicks = true;
        FlowSetRoundDirectorPerTick(true, options_.roundEndRollback);
        BattleSetMatchDrawSeed(shared_.setup.seed);
        game.Recanonicalize();
        std::vector<uint64_t> hashes(game.Regions().size());
        HashRegions(game.Regions(), hashes.data());
        if (g_gapStart == 1 && hashes.size() > kGapRegions) {
            g_gapStart = 2;
            hashes.resize(hashes.size() - kGapRegions);
            Log("netplay: test: this side's frozen start leaves out its last %zu regions (startgap)", kGapRegions);
        }
        if (g_skewStart.exchange(false) && !hashes.empty()) {
            hashes[0] ^= 1;
            Log("netplay: test: this side's frozen start hashes differently (startskew)");
        }
        frozenChecksum_ = FoldChecksum(hashes.data(), hashes.size());
        NoteFrozenDigest(game, hashes);
        KeepFrozenState();
        BattleSetupRead(&loadedSetup_);
        Log("netplay: battle objects ready after %d neutral ticks (%zu regions, checksum %08X); frozen",
            game.ObjectsAt(), hashes.size(), frozenChecksum_);
        game.WatchCameraIfAsked();
        Log("netplay: at the freeze, %s", FlowRoundEndState().c_str());
        Log("netplay: at the freeze, %s%s%s", game.CameraSetupText().c_str(),
            game.CameraWaitTicks() ? (" (" + std::to_string(game.CameraWaitTicks()) + " ticks after the objects)").c_str() : "",
            game.CameraNotStarted() ? "; the camera has not begun its setup" : "");
        game.ArmStartProbe();
        Log("netplay: loaded %s", BattleSetupDescribe(loadedSetup_).c_str());
        BattleDataCheckSoon("match");
        BenchmarkNoteActivity("match");
    }
    if (g_gapStart == 2 && selfLoaded_ && peerLoaded_) {
        g_gapStart = 0;
        game.ForgetLayout();
    }
    if (++frozenFrames_ % kFrozenRegatherFrames == 0 && !session_ && !spectate_ && game.RegatherFrozen()) {
        std::vector<uint64_t> hashes(game.Regions().size());
        HashRegions(game.Regions(), hashes.data());
        const uint32_t checksum = FoldChecksum(hashes.data(), hashes.size());
        if (checksum != frozenChecksum_) {
            Log("netplay: the frozen battle has %zu regions after %d frames (checksum %08X, was %08X)", hashes.size(),
                frozenFrames_, checksum, frozenChecksum_);
            frozenChecksum_ = checksum;
            NoteFrozenDigest(game, hashes);
            KeepFrozenState();
        }
    }
    if (frozenFrames_ == kSettleFrames) {
        selfLoaded_ = true;
        Log("netplay: loaded; waiting for the %s", role_ == Role::Spectator ? "host" : "other player");
    }
    SetStatus(Say(peerLoaded_ ? Str::net_status_starting : selfLoaded_ ? Str::net_status_waiting
                                                                       : Str::net_status_loading));
    if (selfLoaded_ && peerLoaded_ && !session_ && !spectate_) {
        MatchSetup peer;
        uint32_t peerChecksum;
        {
            std::lock_guard lock(mutex_);
            peer = shared_.peerLoadedSetup;
            peerChecksum = peerChecksum_;
        }
        const LookRules rules = BattleSetupLookRules();
        const std::string mismatch =
            SetupMismatch(RealPicks(loadedSetup_, shared_.setup, ViewerSide(), rules), RealPicks(peer, shared_.setup, host_ ? 1 : 0, rules));
        if (!mismatch.empty()) {
            Log("netplay: the battles differ (%s); here %s | there %s", mismatch.c_str(),
                BattleSetupDescribe(loadedSetup_).c_str(), BattleSetupDescribe(peer).c_str());
            EndSession(Say(Str::net_end_differ, mismatch.c_str()));
            return true;
        }
        if (frozenChecksum_ != peerChecksum) {
            if (startsDifferAt_ == Clock::time_point{}) {
                startsDifferAt_ = Clock::now();
                Log("netplay: frozen state checksums %08X here, %08X there; waiting for them to agree", frozenChecksum_,
                    peerChecksum);
            }
            if (Clock::now() - startsDifferAt_ >= kDifferentStartGrace && !std::exchange(startsDifferEnded_, true)) {
                EndSession(SaveDifferentStart(game, peerChecksum));
            }
            return true;
        }
        if (startsDifferAt_ != Clock::time_point{}) {
            Log("netplay: the frozen starts agree after %lld ms",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - startsDifferAt_).count()));
        }
        Log("netplay: frozen state checksums %08X here and there", frozenChecksum_);
        if (role_ == Role::Spectator) StartWatching(game);
        else StartSession(game);
    }
    return true;
}

void NetplayDriver::StartSession(SfvGame& game) {
    NetplayConfig nc;
    nc.localPlayer = host_ ? 0 : 1;
    nc.remotePeer = peer_;
    nc.matchId = matchId_;
    nc.setup = shared_.setup;
    nc.modVersion = modVersion_;
    nc.inputDelay = options_.inputDelay;
    nc.predictionWindow = options_.predictionWindow;
    nc.dumpEvery = options_.dumpEvery;
    nc.skipUnloadableSaves = options_.skipSaves;
    nc.verifyLoads = options_.verifyLoads;
    nc.verifyLoadsEvery = options_.verifyLoadsEvery;
    nc.hashOnConfirm = options_.hashOnConfirm;
    nc.maxDumps = static_cast<size_t>(std::max(0, options_.maxDumps));
    nc.log = [](const std::string& m) { Log("netplay: %s", m.c_str()); };
    game.localPadSlot = 0;
    game.bothPadsLocal = false;
    game.localInput = &InputMappedLocal;
    nc.hints = &mux_->Channel(kHintsChannel);
    session_ = std::make_unique<NetplaySession>(game, *gekko_, nc);
    game.CaptureStartProbe("at the session's start");
    session_->onDesync = [this, &game](const DesyncInfo& d, const ReplayFile& rf) {
        BenchmarkNoteActivity("desync");
        desyncFrame_ = d.frame;
        if (d.frame <= kStartProbeFrames) game.LogStartProbe(("a desync at frame " + std::to_string(d.frame)).c_str());
        const std::string path = SaveReport(rf, "desync", true);
        std::lock_guard lock(mutex_);
        shared_.desyncReport = path;
    };
    std::string error;
    if (!session_->Start(&error)) {
        Log("netplay: cannot start the session: %s", error.c_str());
        session_.reset();
        EndSession(Say(Str::net_end_could_not_start));
        return;
    }
    layoutAtStart_ = game.LayoutVersion();
    HintsSetLink(nc.hints, peer_, matchId_);
    hintRollback_ = HintsRollback();
    session_->SetHintRollback(hintRollback_);
    hintsAb_ = {};
    hintsAb_.sent = HintsSentTotal();
    sessionSyncing_ = true;
    framesRun_ = 0;
    waitFrames_ = 0;
    waitCooldown_ = 0;
    desyncFrame_ = -1;
    recentRollbacks_ = {};
    rollbacksSeen_ = 0;
    {
        std::lock_guard lock(mutex_);
        shared_.desyncReport.clear();
    }
    streamed_ = 0;
    predictionWindow_ = options_.predictionWindow;
    inputDelay_ = nc.inputDelay;
    reportConfirmed_ = false;
    resimConfirmed_ = false;
    trainingNeedFrame_ = -1;
    roundCallFrame_ = -1;
    loweredEarly_ = false;
    sawFight_ = false;
    pace_ = {};
    PaceTakeStats();
    UpdatePredictionWindow();
    winsKnown_ = game_.MatchWins(winsAtStart_[0], winsAtStart_[1]);
    SetState(State::Running);
    {
        core::LinkStats link;
        {
            std::lock_guard lock(mutex_);
            link = core::MeasureLink(shared_.linkRtts);
        }
        if (link.samples >= core::kSuggestSamples) {
            const int suggested = core::SuggestedDelay(link.pingMs, link.jitterMs);
            Log("netplay: link %u ms, jitter %u ms (%zu heartbeats): delay %d suggested, %u chosen%s", link.pingMs,
                link.jitterMs, link.samples, suggested, nc.inputDelay,
                nc.inputDelay < suggested ? ": rollbacks deeper than 2 frames are likely" : "");
        }
    }
    Log("netplay: session started as P%d, delay %u, prediction window %u", nc.localPlayer + 1, nc.inputDelay,
        nc.predictionWindow);
}

void NetplayDriver::StartWatching(SfvGame& game) {
    SpectateConfig sc;
    sc.matchId = matchId_;
    sc.setup = shared_.setup;
    sc.modVersion = modVersion_;
    if (ticket_.after == AfterMatch::Set) sc.delayFrames = kRelayWatchDelayFrames;
    sc.log = [](const std::string& m) { Log("netplay: %s", m.c_str()); };
    game.localInput = nullptr;
    spectate_ = std::make_unique<SpectatorPlayback>(game, sc);
    std::string error;
    if (!spectate_->Start(&error)) {
        Log("netplay: cannot watch: %s", error.c_str());
        spectate_.reset();
        EndSession(Say(Str::net_end_could_not_start));
        return;
    }
    layoutAtStart_ = game.LayoutVersion();
    framesRun_ = 0;
    waitFrames_ = 0;
    waitCooldown_ = 0;
    desyncFrame_ = -1;
    recentRollbacks_ = {};
    rollbacksSeen_ = 0;
    {
        std::lock_guard lock(mutex_);
        shared_.desyncReport.clear();
    }
    watchingMatch_ = matchId_.load();
    lastWatched_ = watchingMatch_.load();
    SetState(State::Running);
    Log("netplay: watching match %s", Hex64(matchId_).c_str());
    if (pickWaits_.exchange(false)) ChooseMatch(pickedMatch_);
}

void NetplayDriver::KeepFrozenState() {
    if (!host_) return;
    std::lock_guard lock(mutex_);
    KeepMatchLocked(matchId_);
    KeptMatch& k = shared_.kept[matchId_];
    k.setup = shared_.setup;
    k.checksum = frozenChecksum_;
}

void NetplayDriver::NoteFrozenDigest(SfvGame& game, const std::vector<uint64_t>& hashes) {
    const auto& live = game.Regions();
    const std::vector<StateRegion> regions(live.begin(), live.begin() + std::min(live.size(), hashes.size()));
    std::vector<uint32_t> buckets = RegionBuckets(regions, hashes.data());
    std::lock_guard lock(mutex_);
    frozenBuckets_ = std::move(buckets);
    frozenRegions_ = regions.size();
}

namespace {

constexpr size_t kDifferRegionsNamed = 8;

// "Kage and Ibuki" from "IBK Z32"; "?" (an unreadable pak) reads "a mod pak".
std::string StartCharacterNames(const std::string& codes) {
    std::vector<std::string> names;
    std::istringstream in(codes);
    std::string code;
    while (in >> code) {
        const char* name = code == "?" ? "" : keeper::CharacterName(code);
        names.push_back(*name ? name : code == "?" ? Say(Str::net_differ_unreadable_pak).shown
                                                   : code);
    }
    if (names.empty()) return {};
    std::string text = names[0];
    for (size_t i = 1; i + 1 < names.size(); i++) text += ", " + names[i];
    return names.size() == 1 ? text : Say(Str::net_differ_and, text.c_str(), names.back().c_str()).shown;
}

} // namespace

Said NetplayDriver::SaveDifferentStart(SfvGame& game, uint32_t peerChecksum) {
    Log("netplay: frozen state checksums %08X here, %08X there: the starts differ; not starting", frozenChecksum_,
        peerChecksum);
    const auto& regions = game.Regions();
    std::vector<uint32_t> here, there;
    size_t hereRegions = 0;
    uint16_t thereRegions = 0;
    std::string mine = BattleDataScanModPaks().BattleCharacters(), theirs;
    {
        std::lock_guard lock(mutex_);
        here = frozenBuckets_;
        there = peerBuckets_;
        hereRegions = frozenRegions_;
        thereRegions = peerRegionCount_;
        theirs = peerModCharacters_;
    }
    // Where: the region sizes in the buckets that differ, with the regions'
    // names when there are only a few.
    std::string where;
    if (hereRegions != thereRegions) {
        where = std::to_string(hereRegions) + " regions here, " + std::to_string(thereRegions) + " there";
    }
    if (here.size() == there.size()) {
        std::map<size_t, std::vector<std::string>> bySize;
        for (const StateRegion& r : regions) {
            const size_t b = RegionBucketOf(r.size);
            if (b < here.size() && here[b] != there[b]) bySize[r.size].push_back(r.name);
        }
        std::string sizes;
        for (const auto& [size, names] : bySize) {
            sizes += (sizes.empty() ? "" : ", ") + std::to_string(size) + " bytes (";
            if (names.size() <= kDifferRegionsNamed) {
                for (size_t i = 0; i < names.size(); i++) sizes += (i ? " " : "") + names[i];
            } else {
                sizes += std::to_string(names.size()) + " regions";
            }
            sizes += ")";
        }
        if (!sizes.empty()) where += (where.empty() ? "" : "; ") + std::string("region sizes that differ: ") + sizes;
    }
    if (where.empty()) where = "no digest from the other side";
    Log("netplay: the starts differ: %s; mod paks change battle data of: here %s, there %s", where.c_str(),
        mine.empty() ? "none" : mine.c_str(), theirs.empty() ? "none" : theirs.c_str());

    ReplayFile rf;
    rf.modVersion = modVersion_;
    rf.gameBuild = game.BuildId();
    rf.matchId = liveMatch_;
    rf.localPlayer = role_ == Role::Spectator ? -1 : host_ ? 0
                                                           : 1;
    rf.createdUnix = static_cast<uint64_t>(std::time(nullptr));
    rf.inputDelay = options_.inputDelay;
    rf.predictionWindow = options_.predictionWindow;
    rf.setup = shared_.setup;
    rf.regions = DescribeRegions(regions);
    rf.initialHashes.resize(regions.size());
    HashRegions(regions, rf.initialHashes.data());
    StateDump& initial = rf.dumps.emplace_back();
    initial.frame = -1;
    initial.label = "initial";
    initial.bytes.resize(StateSize(regions));
    SaveRegions(regions, initial.bytes.data());
    SaveReport(rf, "desync");
    const std::string path = SaveReport(rf, "match");
    char sums[96];
    std::snprintf(sums, sizeof(sums), "not started: frozen state checksum %08X here, %08X there (%zu regions); ",
                  frozenChecksum_, peerChecksum, regions.size());
    WriteMatchLog(path, rf,
                  sums + where + "; mod paks change: here " + (mine.empty() ? "none" : mine) + ", there " +
                      (theirs.empty() ? "none" : theirs));

    if (!mine.empty() && theirs.empty()) return Say(Str::net_end_differ_start_mine, StartCharacterNames(mine).c_str());
    if (mine.empty() && !theirs.empty()) {
        return Say(Str::net_end_differ_start_theirs, StartCharacterNames(theirs).c_str());
    }
    if (!mine.empty()) return Say(Str::net_end_differ_start_both);
    return Say(Str::net_end_differ_start);
}

} // namespace sfv::mod::netplay
