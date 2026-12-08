// Online Training's recordings (docs/online-training.md): each player sends its
// set for the dummy's character to the other, the host sends both to its
// spectators, and the battle starts once this game holds both.

#include "mod/netplay_internal.h"

namespace sfv::mod::netplay {

namespace {

constexpr uint16_t kRecordsPerBeat = 16;
constexpr auto kRecordsToWatchersFor = std::chrono::seconds(20);
constexpr auto kRecordsWaitMost = std::chrono::seconds(30);

} // namespace

void NetplayDriver::RecordsPrepare() {
    recordsWaitFrom_ = {};
    recordsReady_ = false;
    if (!TrainingSession() || role_ != Role::Player) return;
    const std::string dummy = UnpackCode(shared_.setup.players[1].character);
    TrainingRecordSet set;
    if (!TrainingRecordsReadOwn(dummy, &set)) {
        Log("netplay: online training: no recordings of %s to read; sending an empty set", dummy.c_str());
        set.charaId = FlowCharaUniqueId(dummy);
    }
    const std::vector<uint8_t> bytes = TrainingRecordsEncode(set);
    const uint64_t match = matchId_;
    const int me = host_ ? 0 : 1;
    std::lock_guard lock(mutex_);
    records_[me] = {bytes, lobby::RecordsCrc(bytes, match), match};
    recordsIn_[me] = {};
    recordsNext_[me] = 0;
    Log("netplay: online training: this player's recordings of %s (character %d): %zu bytes (%08X)", dummy.c_str(), set.charaId, bytes.size(),
        records_[me].crc);
}

void NetplayDriver::RecordsBeat(State s) {
    if (!TrainingSession() || s < State::Jumping || s > State::Running) return;
    std::vector<lobby::Message> toPeer, toWatchers;
    std::vector<uint64_t> watchers;
    {
        std::lock_guard lock(mutex_);
        const uint64_t match = matchId_;
        auto slices = [&](int p, std::vector<lobby::Message>& out) {
            const HeldRecords& held = records_[p];
            if (held.match != match || held.bytes.empty()) return;
            const uint16_t parts = lobby::RecordsParts(held.bytes.size());
            for (uint16_t i = 0; i < std::min(parts, kRecordsPerBeat); i++) {
                recordsNext_[p] = static_cast<uint16_t>(recordsNext_[p] % parts);
                out.push_back(lobby::RecordsSlice(held.bytes, held.crc, static_cast<uint8_t>(p), match, recordsNext_[p]++));
            }
        };
        const int me = host_ ? 0 : 1;
        if (role_ == Role::Player && shared_.seats[1 - me].recordsHave != records_[me].crc) slices(me, toPeer);
        if (host_) {
            const bool early = Clock::now() - recordsSentFrom_ < kRecordsToWatchersFor;
            for (const auto& [id, w] : shared_.watchers) {
                if (!w.streaming || early) watchers.push_back(id);
            }
            if (!watchers.empty()) {
                for (int p = 0; p < kNumPlayers; p++) slices(p, toWatchers);
            }
        }
    }
    if (peer_) {
        for (const lobby::Message& m : toPeer) Send(m);
    }
    for (uint64_t id : watchers) {
        for (const lobby::Message& m : toWatchers) SendTo(id, m);
    }
}

void NetplayDriver::RecordsReceived(const lobby::Message& m) {
    const int me = host_ ? 0 : 1;
    if (role_ == Role::Player && m.recordsOf == me) return;
    std::lock_guard lock(mutex_);
    lobby::RecordsAssembly& in = recordsIn_[m.recordsOf];
    if (!in.Add(m)) return;
    records_[m.recordsOf] = {in.Bytes(), in.Crc(), in.Match()};
    Log("netplay: online training: P%d's recordings arrived (%zu bytes, %08X)", m.recordsOf + 1, in.Bytes().size(), in.Crc());
}

bool NetplayDriver::RecordsWait() {
    if (!TrainingSession() || recordsReady_) return false;
    std::array<std::vector<uint8_t>, kNumPlayers> bytes;
    {
        std::lock_guard lock(mutex_);
        const uint64_t match = matchId_;
        if (records_[0].match == match && records_[1].match == match) {
            for (int p = 0; p < kNumPlayers; p++) bytes[p] = records_[p].bytes;
        }
    }
    if (!bytes[0].empty() && !bytes[1].empty()) {
        for (int p = 0; p < kNumPlayers; p++) {
            const auto set = TrainingRecordsDecode(bytes[p]);
            if (!set) {
                Log("netplay: online training: P%d's recordings do not read", p + 1);
                EndSession(Say(Str::net_end_records));
                return true;
            }
            recordSets_[p] = *set;
        }
        if (recordsWaitFrom_ != Clock::time_point{}) {
            Log("netplay: online training: both players' recordings here after %lld ms",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - recordsWaitFrom_).count()));
        }
        recordsReady_ = true;
        return false;
    }
    if (recordsWaitFrom_ == Clock::time_point{}) {
        recordsWaitFrom_ = Clock::now();
        Log("netplay: online training: waiting for the recordings");
    }
    if (Clock::now() - recordsWaitFrom_ > kRecordsWaitMost && GetState() != State::Ended) {
        Log("netplay: online training: the recordings did not arrive");
        EndSession(Say(Str::net_end_records));
    }
    return true;
}

} // namespace sfv::mod::netplay
