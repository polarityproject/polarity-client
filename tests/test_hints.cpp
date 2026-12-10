// Input hints: GekkoNet's input buffer with hints (third_party/gekkonet.patch),
// the hint packet, and mock matches with exact and random hints.

#include "test_support.h"

#include <input.h> // GekkoNet's private InputBuffer

namespace {

constexpr uint32_t kA = 0x10, kB = 0x20, kC = 0x40;

// A remote player's buffer: no delay, a window of 8, 4-byte inputs.
Gekko::InputBuffer RemoteBuffer() {
    Gekko::InputBuffer b;
    b.Init(0, 8, sizeof(uint32_t));
    return b;
}

void Add(Gekko::InputBuffer& b, int frame, uint32_t input) { b.AddInput(frame, reinterpret_cast<u8*>(&input)); }

void Hint(Gekko::InputBuffer& b, int frame, uint32_t input) { b.SetHint(frame, reinterpret_cast<u8*>(&input)); }

// The input GekkoNet hands the game for `frame`, predicting if it has to.
uint32_t Get(Gekko::InputBuffer& b, int frame) {
    const auto in = b.GetInput(frame, true);
    return in->input ? *reinterpret_cast<const uint32_t*>(in->input.get()) : 0xFFFFFFFF;
}

struct Counts {
    u32 set = 0, changed = 0, right = 0, wrong = 0, rolled = 0;
};

Counts HintCounts(const Gekko::InputBuffer& b) {
    Counts c;
    b.HintCounts(&c.set, &c.changed, &c.right, &c.wrong, &c.rolled);
    return c;
}

double Replayed(const GekkoRollbackStats& r) { return r.total_count * static_cast<double>(r.avg_frames); }

} // namespace

void TestHintsInputBuffer() {
    // A hint is used for predictions of its frame and later; frames before it repeat the last input.
    {
        auto b = RemoteBuffer();
        Add(b, 0, kA);
        Hint(b, 3, kB);
        CHECK(Get(b, 1) == kA && Get(b, 2) == kA && Get(b, 3) == kB && Get(b, 4) == kB);
        CHECK(b.GetIncorrectPredictionFrame() < 0);
        Add(b, 1, kA);
        Add(b, 2, kA);
        Add(b, 3, kB); // the hint was right: nothing to roll back
        CHECK(b.GetIncorrectPredictionFrame() < 0);
        const Counts c = HintCounts(b);
        CHECK(c.set == 1 && c.changed == 1 && c.right == 1 && c.wrong == 0);
    }
    // Frames predicted before the hint arrived keep their input.
    {
        auto b = RemoteBuffer();
        Add(b, 0, kA);
        CHECK(Get(b, 1) == kA && Get(b, 2) == kA);
        Hint(b, 2, kB);
        CHECK(Get(b, 2) == kA && Get(b, 3) == kB);
        Add(b, 1, kA);
        Add(b, 2, kB); // frame 2 ran on A: a rollback from 2
        CHECK(b.GetIncorrectPredictionFrame() == 2);
    }
    // The overwrite after a misprediction keeps the hint for its frames.
    {
        auto b = RemoteBuffer();
        Add(b, 0, kA);
        for (int f = 1; f <= 4; f++) CHECK(Get(b, f) == kA);
        Hint(b, 3, kC);
        Add(b, 1, kB); // mispredicted: frames 1..4 run again
        CHECK(b.GetIncorrectPredictionFrame() == 1);
        CHECK(Get(b, 2) == kB && Get(b, 3) == kC && Get(b, 4) == kC);
        Add(b, 2, kB);
        Add(b, 3, kC);
        Add(b, 4, kC);
        const Counts c = HintCounts(b);
        CHECK(c.changed == 1 && c.right == 1 && c.wrong == 0);
    }
    // A wrong hint is a misprediction like any other, and counted.
    {
        auto b = RemoteBuffer();
        Add(b, 0, kA);
        Hint(b, 1, kB);
        CHECK(Get(b, 1) == kB);
        Add(b, 1, kA);
        CHECK(b.GetIncorrectPredictionFrame() == 1);
        const Counts c = HintCounts(b);
        CHECK(c.changed == 1 && c.right == 0 && c.wrong == 1);
    }
    // A hint for a frame already received is ignored; a newer hint replaces those at or after its frame.
    {
        auto b = RemoteBuffer();
        Add(b, 0, kA);
        Add(b, 1, kA);
        Hint(b, 1, kB);
        CHECK(HintCounts(b).set == 0 && Get(b, 2) == kA);
        Hint(b, 5, kB);
        Hint(b, 4, kC);
        CHECK(Get(b, 3) == kA && Get(b, 4) == kC && Get(b, 5) == kC);
    }
    // Once the real input passes a hint's frame, the hint is gone: later frames repeat the real input.
    {
        auto b = RemoteBuffer();
        Add(b, 0, kA);
        Hint(b, 1, kB);
        Add(b, 1, kC);
        CHECK(Get(b, 2) == kC);
    }
    // Rollback on hints: a hint for frames already predicted otherwise rolls back to its frame at once.
    {
        auto b = RemoteBuffer();
        b.SetHintRollback(true);
        Add(b, 0, kA);
        for (int f = 1; f <= 4; f++) CHECK(Get(b, f) == kA);
        Hint(b, 2, kA); // what was predicted already: nothing to do
        CHECK(b.GetIncorrectPredictionFrame() < 0);
        Hint(b, 3, kB);
        CHECK(b.GetIncorrectPredictionFrame() == 3);
        CHECK(Get(b, 2) == kA && Get(b, 3) == kB && Get(b, 4) == kB);
        Add(b, 1, kA);
        Add(b, 2, kA);
        Add(b, 3, kB); // the hint was right: no second rollback
        CHECK(b.GetIncorrectPredictionFrame() == 3);
        const Counts c = HintCounts(b);
        CHECK(c.rolled == 1 && c.changed == 1 && c.right == 1 && c.wrong == 0);
    }
}

void TestHintsPacket() {
    HintsPacket h;
    h.matchId = 0x0123456789ABCDEFull;
    h.seq = 0xFFFFFFF0u;
    h.frame = 4321;
    h.input = 0x8C0;
    const auto bytes = HintsEncode(h);
    HintsPacket back;
    CHECK(HintsDecode(bytes.data(), bytes.size(), &back));
    CHECK(back.matchId == h.matchId && back.seq == h.seq && back.frame == h.frame && back.input == h.input);
    CHECK(!HintsDecode(bytes.data(), bytes.size() - 1, &back));
    auto other = bytes;
    other[0] = 2; // another version
    CHECK(!HintsDecode(other.data(), other.size(), &back));
}

void TestHintsMatch() {
    // The same match three times: no hints, the exact next input, random inputs.
    MockMatchOptions mo;
    mo.seed = 11;
    mo.link = {4, 2, 0.05};
    const auto none = RunMockMatch(mo);
    mo.hints = MockHints::Exact;
    const auto exact = RunMockMatch(mo);
    mo.hints = MockHints::Random;
    const auto random = RunMockMatch(mo);
    // Rollback on hints: frames run before an exact hint arrived roll back at
    // once, so the late side gains too; random hints still cause no desync.
    mo.hintRollback = true;
    mo.hints = MockHints::Exact;
    const auto exactRollback = RunMockMatch(mo);
    mo.hints = MockHints::Random;
    const auto randomRollback = RunMockMatch(mo);
    for (int p = 0; p < kNumPlayers; p++) {
        std::printf("  P%d rollback on hints: replayed exact %.0f (%u rollbacks from hints), random %.0f\n", p + 1,
                    Replayed(exactRollback.rollbacks[p]), exactRollback.hints[p].rolled,
                    Replayed(randomRollback.rollbacks[p]));
        CHECK(Replayed(exactRollback.rollbacks[p]) < Replayed(none.rollbacks[p]) * 0.9);
        CHECK(exactRollback.hints[p].rolled > 0 && exactRollback.hints[p].wrong == 0);
    }
    for (const auto* r : {&none, &exact, &random, &exactRollback, &randomRollback}) {
        PrintMatch(*r);
        CHECK(r->started && FirstDesync(*r) < 0);
        CHECK(r->recording[0].finalThrough > 2500);
    }
    double replayedNone = 0, replayedExact = 0;
    for (int p = 0; p < kNumPlayers; p++) {
        std::printf("  P%d replayed frames: no hints %.0f, exact %.0f, random %.0f; exact hints %u set, %u changed, "
                    "%u right, %u wrong; random %u changed, %u right, %u wrong\n",
                    p + 1, Replayed(none.rollbacks[p]), Replayed(exact.rollbacks[p]), Replayed(random.rollbacks[p]),
                    exact.hints[p].set, exact.hints[p].changed, exact.hints[p].right, exact.hints[p].wrong,
                    random.hints[p].changed, random.hints[p].right, random.hints[p].wrong);
        // Exact hints a frame early: never more to replay, and no hint turns
        // out wrong. They only help a side whose peer's input is under a
        // frame late: frames predicted before a hint arrives keep their input.
        CHECK(Replayed(exact.rollbacks[p]) <= Replayed(none.rollbacks[p]));
        CHECK(exact.hints[p].right > 0 && exact.hints[p].wrong == 0);
        CHECK(random.hints[p].wrong > 0);
        CHECK(none.hints[p].set == 0);
        replayedNone += Replayed(none.rollbacks[p]);
        replayedExact += Replayed(exact.rollbacks[p]);
    }
    CHECK(replayedExact < replayedNone * 0.95);
    // Hints change predictions only: the confirmed inputs and states are the same.
    for (const auto* r : {&exact, &random, &exactRollback, &randomRollback}) {
        for (int p = 0; p < kNumPlayers; p++) {
            const DiffReport d = DiffReplays(none.recording[p], r->recording[p]);
            CHECK(d.comparable && d.firstInputMismatch < 0 && d.firstStateMismatch < 0);
        }
    }
}
