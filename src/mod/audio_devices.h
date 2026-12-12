#pragma once

// The sound output device: logged at start and on every change, and the
// game's sound updates held while it changes.
//
// The game's sound middleware (CRI) updates its voices on its own server
// thread, under its own lock (rva 0x914F8 takes it, 0x91514 lets it go; the
// handle at 0x3DE1CB8). Inside that pass it calls XAudio2 2.7, which crashes
// (XAudio2_7+34C29 in CommitChanges) or never returns (GetState waiting on
// XAudio's lock) for some Windows players. The
// usual suspect is the output device changing under XAudio: a default device
// switch, a headset unplugged.
//
// The log gets the default output's channels, sample rate and form factor
// (speakers, headphones, HDMI...) at start and whenever it changes, never
// the device's name. On a change to the default output or to an output's
// state, a helper thread takes the middleware's lock for kHoldMs, so no
// voice update calls XAudio while Windows moves the stream.

namespace sfv::mod {

struct GameImage;

// [control] hold_sound_on_device_change (on unless 0) chooses the hold; the
// log lines are always on.
bool AudioDevicesInstall(const GameImage& image, bool hold);
// Stops listening (hot reload, shutdown).
void AudioDevicesRemove();

} // namespace sfv::mod
