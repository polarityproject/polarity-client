#include "testbed/match_runner.h"

#include "core/input_hints_model.h"
#include "core/state.h"

#include <memory>
#include <random>

namespace sfv {

PackedInput MasherInput(uint64_t seed, int poll, int player) {
    const uint64_t key[3] = {seed, static_cast<uint64_t>(player), static_cast<uint64_t>(poll / 4)};
    const uint64_t h = Hash64(key, sizeof(key));

    PackedInput in = 0;
    switch (h % 8) {
        case 0:
        case 1: in |= kRight; break;
        case 2:
        case 3: in |= kLeft; break;
        case 4: in |= kDown; break;
        case 5: in |= kUp; break;
        default: break;
    }
    if ((h >> 8) % 3 == 0) in |= static_cast<PackedInput>(kLP << ((h >> 16) % 6));
    return in;
}

MockMatchResult RunMockMatch(const MockMatchOptions& options) {
    MockMatchResult result;
    LoopbackNetwork net(options.seed, options.link);
    LoopbackNetwork hintNet(options.seed + 1, options.link);
    std::mt19937_64 hintRng(options.seed + 2);
    uint32_t hintSeq = 0;
    const uint64_t ids[kNumPlayers] = {0x1100001000000001ull, 0x1100001000000002ull};

    std::unique_ptr<MockGame> games[kNumPlayers];
    std::unique_ptr<NetplaySession> sessions[kNumPlayers];

    for (int p = 0; p < kNumPlayers; p++) {
        MockGameOptions go;
        go.bug = options.bug[p];
        go.machineValue = options.machineValue[p];
        go.input = [seed = options.seed](int poll, int player) { return MasherInput(seed, poll, player); };
        games[p] = std::make_unique<MockGame>(go);

        NetplayConfig nc;
        nc.localPlayer = p;
        nc.remotePeer = ids[1 - p];
        nc.matchId = options.seed * 7919u + 1;
        nc.setup = options.setup[p];
        nc.modVersion = "test";
        nc.inputDelay = options.inputDelay;
        nc.predictionWindow = options.predictionWindow;
        nc.verifyLoadsEvery = 1; // the tests check every load
        nc.hashOnConfirm = options.hashOnConfirm;
        if (options.hints != MockHints::None) nc.hints = &hintNet.Endpoint(ids[p]);
        if (options.log) nc.log = [p, log = options.log](const std::string& m) { log("P" + std::to_string(p + 1) + ": " + m); };
        sessions[p] = std::make_unique<NetplaySession>(*games[p], net.Endpoint(ids[p]), nc);
        sessions[p]->onDesync = [&result, p](const DesyncInfo&, const ReplayFile&) { result.reportsRaised[p]++; };
        if (!sessions[p]->Start(nullptr)) return result;
        sessions[p]->SetHintRollback(options.hintRollback);
    }
    result.started = true;

    for (int frame = 0; frame < options.renderedFrames; frame++) {
        for (auto& s : sessions) s->Update();
        for (int p = 0; p < kNumPlayers && options.hints != MockHints::None; p++) {
            HintsPacket hint;
            hint.matchId = options.seed * 7919u + 1;
            hint.seq = ++hintSeq;
            hint.frame = sessions[p]->NextLocalInputFrame();
            hint.input = options.hints == MockHints::Exact ? MasherInput(options.seed, games[p]->Polls(p), p)
                                                           : static_cast<PackedInput>(hintRng() & 0x3FFF);
            const auto bytes = HintsEncode(hint);
            hintNet.Endpoint(ids[p]).Send(ids[1 - p], bytes.data(), bytes.size());
        }
        net.Tick();
        hintNet.Tick();
    }

    for (int p = 0; p < kNumPlayers; p++) {
        result.recording[p] = sessions[p]->Recording();
        result.desyncs[p] = sessions[p]->Desyncs();
        result.desyncCount[p] = sessions[p]->DesyncCount();
        result.rollbacks[p] = sessions[p]->RollbackStats();
        result.hints[p] = sessions[p]->HintStats();
        result.saves[p] = sessions[p]->SaveCounts();
    }
    return result;
}

} // namespace sfv
