#pragma once
// Input hints (polarity-notes plan subframe-input-hints.md). A poller, every
// 2 ms by default, reads pad 0's XInput pad and the keyboard, works out the
// value the battle will read next, and sends it to the opponent as a hint
// (HintsPacket) on the match's hint channel, before the game's own read. The
// opponent's GekkoNet predicts with it (NetplayConfig::hints). Hints go out
// only once the model and the input sent have matched the game for 30 frames in
// a row.
//
// It also measures how early the poller sees each change, whether its model
// matches the game, and what the poller costs, and logs "hints:" lines every
// 600 input updates that polled. The poller runs during netplay fights
// (prediction window above 0) while frames confirm as in versus: not while
// online Training runs every predicted frame again, where hints cannot
// shorten anything. It is on unless [netplay] input_hints=0 or `hints off`;
// `hints always` runs it everywhere, for measuring offline.

#include <cstdint>

namespace sfv {
class ITransport;
}

namespace sfv::mod {

// What the game's input manager read for pad 0 in one update.
struct HintsFrameRead {
    uint32_t padKeys = 0;            // +0x04, the pad keys down
    uint32_t battle = 0;             // +0x14, the value the battle reads
    const uint32_t* table = nullptr; // +0x30, the live Button Settings (16 words)
    bool screenInput = false;        // a Polarity screen has the input: not counted
};

enum class HintsMode { Off,
                       Fights,
                       Always };

// Starts or stops the poller and the measuring.
void HintsSetMode(HintsMode mode);
bool HintsEnabled();
// How often the poller polls, 1 to 16 ms (2 to begin with).
void HintsSetPeriod(int ms);
// Receiving: whether a peer's hint that contradicts frames already run rolls
// back to them at once (NetplaySession::SetHintRollback). On to begin with:
// a hint that only changes predictions mostly arrives after its frame ran.
void HintsSetRollback(bool on);
// A log line per hint sent and received and per change of the input sent
// (`hints trace on`), for timing studies.
void HintsSetTrace(bool on);
bool HintsTrace();
bool HintsRollback();
// Game thread, every netplay frame of a player while the prediction window
// is above 0: the poller runs until these stop for 250 ms.
void HintsNoteFight();
// Game thread, when the game reads pad 0's XInput state (earlier in the frame
// than its input manager update): from here a change goes into the next
// read, so the hints' frame moves on.
void HintsNotePadRead();
// Game thread, right after each input manager update.
void HintsNoteFrame(const HintsFrameRead& read);
// Any thread: the next input update logs the "hints:" line early.
void HintsRequestReport();
HintsMode HintsCurrentMode();
int HintsPeriod();
// Hints sent since the start.
uint64_t HintsSentTotal();
// Game thread: where hints go for a match (the hint channel, the opponent,
// the match id), or nothing (null) once it ends.
void HintsSetLink(ITransport* channel, uint64_t peer, uint64_t matchId);
// Game thread, after each GekkoNet update of a match: the frame the next
// local input is stored at, and the input just given to GekkoNet.
void HintsNoteSent(int nextFrame, uint32_t input);

} // namespace sfv::mod
