#include "core/input_hints_model.h"

#include <algorithm>
#include <cmath>

namespace sfv {

namespace {

// XINPUT_GAMEPAD_* buttons and the pad key each gives.
struct ButtonKey {
    uint16_t button;
    uint32_t key;
};

constexpr ButtonKey kButtonKeys[] = {
    {0x0001, 0x0001}, // D-pad up: up
    {0x0002, 0x0002}, // down
    {0x0004, 0x0004}, // left
    {0x0008, 0x0008}, // right
    {0x4000, 0x0010}, // X
    {0x8000, 0x0020}, // Y
    {0x1000, 0x0040}, // A
    {0x2000, 0x0080}, // B
    {0x0100, 0x0100}, // LB
    {0x0200, 0x0200}, // RB
    {0x0040, 0x1000}, // L3
    {0x0080, 0x2000}, // R3
    {0x0010, 0x4000}, // Start
    {0x0020, 0x8000}, // Back
};

constexpr uint32_t kKeyUp = 0x1, kKeyDown = 0x2, kKeyLeft = 0x4, kKeyRight = 0x8;
constexpr uint32_t kKeyLT = 0x400, kKeyRT = 0x800;

} // namespace

uint32_t HintsPadKeysOfXInput(const HintsPadSample& pad, int16_t stickThreshold, uint8_t triggerThreshold) {
    uint32_t keys = 0;
    for (const ButtonKey& b : kButtonKeys) {
        if (pad.buttons & b.button) keys |= b.key;
    }
    if (pad.stickY > stickThreshold) keys |= kKeyUp;
    if (pad.stickY < -stickThreshold) keys |= kKeyDown;
    if (pad.stickX < -stickThreshold) keys |= kKeyLeft;
    if (pad.stickX > stickThreshold) keys |= kKeyRight;
    if (pad.leftTrigger > triggerThreshold) keys |= kKeyLT;
    if (pad.rightTrigger > triggerThreshold) keys |= kKeyRT;
    return keys;
}

uint32_t HintsBattleOf(uint32_t padKeys, const uint32_t table[kHintsTableKeys]) {
    uint32_t value = 0;
    for (int k = 0; k < kHintsTableKeys; k++) {
        if (padKeys & (1u << k)) value |= table[k];
    }
    return value;
}

void HintsLeads::Add(double ms) {
    const int bin = std::clamp(static_cast<int>(std::max(ms, 0.0) / kBinMs), 0, kBins - 1);
    bins_[bin]++;
    count_++;
    max_ = std::max(max_, ms);
}

double HintsLeads::Percentile(double p) const {
    if (count_ == 0) return 0;
    const int rank = std::max(1, static_cast<int>(std::ceil(p * count_)));
    int seen = 0;
    for (int bin = 0; bin < kBins; bin++) {
        seen += static_cast<int>(bins_[bin]);
        if (seen >= rank) return (bin + 0.5) * kBinMs;
    }
    return (kBins - 0.5) * kBinMs;
}

void HintsLeads::Clear() { *this = HintsLeads{}; }

namespace {

constexpr uint8_t kHintsVersion = 1;
constexpr size_t kHintsPacketSize = 1 + 8 + 4 + 4 + 4;

void PutLe(std::vector<uint8_t>& out, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; i++) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

uint64_t GetLe(const uint8_t* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; i++) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    return v;
}

} // namespace

std::vector<uint8_t> HintsEncode(const HintsPacket& hint) {
    std::vector<uint8_t> out;
    out.reserve(kHintsPacketSize);
    out.push_back(kHintsVersion);
    PutLe(out, hint.matchId, 8);
    PutLe(out, hint.seq, 4);
    PutLe(out, static_cast<uint32_t>(hint.frame), 4);
    PutLe(out, hint.input, 4);
    return out;
}

bool HintsDecode(const uint8_t* data, size_t len, HintsPacket* out) {
    if (len != kHintsPacketSize || data[0] != kHintsVersion) return false;
    out->matchId = GetLe(data + 1, 8);
    out->seq = static_cast<uint32_t>(GetLe(data + 9, 4));
    out->frame = static_cast<int32_t>(static_cast<uint32_t>(GetLe(data + 13, 4)));
    out->input = static_cast<uint32_t>(GetLe(data + 17, 4));
    return true;
}

} // namespace sfv
