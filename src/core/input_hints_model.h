#pragma once
// Input hints: the model that turns a pad and keyboard sample into the value
// the battle reads, the lead statistics the poller's measurements use
// (src/mod/input_hints.h), and the hint packet. No Windows types, so the
// tests can run it.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sfv {

// One XInput pad's state as the poller samples it.
struct HintsPadSample {
    uint16_t buttons = 0; // XINPUT_GAMEPAD_* bits
    uint8_t leftTrigger = 0, rightTrigger = 0;
    int16_t stickX = 0, stickY = 0; // the left stick
};

constexpr int kHintsTableKeys = 16;
// Start and Back stay out of every comparison: netplay carries Start on its
// own path, and Back is never sent.
constexpr uint32_t kHintsStartBack = 0xC000;

// The input manager's pad keys (its +0x04, docs/local-input.md) that an
// XInput pad gives with the game's default pad assignment.
uint32_t HintsPadKeysOfXInput(const HintsPadSample& pad, int16_t stickThreshold, uint8_t triggerThreshold);
// The battle value (+0x14) for pad keys, through the live Button Settings
// table (+0x30): each key held gives its table word.
uint32_t HintsBattleOf(uint32_t padKeys, const uint32_t table[kHintsTableKeys]);

// Times in milliseconds, in 0.25 ms bins up to 64 ms (longer ones count in
// the last bin).
class HintsLeads {
public:
    void Add(double ms);

    int Count() const { return count_; }

    double Max() const { return max_; }

    // The p-th fraction (0..1) of the times added, as its bin's middle; 0
    // with none.
    double Percentile(double p) const;
    void Clear();

private:
    static constexpr int kBins = 256;
    static constexpr double kBinMs = 0.25;
    uint32_t bins_[kBins] = {};
    int count_ = 0;
    double max_ = 0;
};

// A hint on the wire: the local player's input from `frame` on, as the poller
// saw it before the game read it. One datagram on the hint channel, sent once.
struct HintsPacket {
    uint64_t matchId = 0; // NetplayConfig::matchId: hints of another match are dropped
    uint32_t seq = 0;     // goes up with each hint of a match: older ones are dropped
    int32_t frame = 0;    // the frame the input is stored at (the delay included)
    uint32_t input = 0;   // a PackedInput
};

std::vector<uint8_t> HintsEncode(const HintsPacket& hint);
bool HintsDecode(const uint8_t* data, size_t len, HintsPacket* out);

} // namespace sfv
