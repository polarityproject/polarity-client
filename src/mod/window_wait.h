#pragma once

// The game thread answers messages sent from other threads while it waits.
//
// In exclusive fullscreen, a focus loss can freeze the game for good. The
// game thread waits for the render thread (the Scaleform wait, rva
// 0x2432926, or a render sync, rva 0x17BF958) through the exe's
// WaitForSingleObject import, which leaves window messages alone. The render
// thread meanwhile sends the game window a message and waits for the answer:
// DXGI does so inside Present when the swap chain leaves fullscreen, and
// UE4 does so when it minimizes the window from the render thread (rva
// 0x150654E). The window belongs to the game thread, so neither ever
// returns. The game does this without Polarity too.
//
// The import's entry points to a wait that, on the window's thread, also
// wakes for sent messages and lets Windows deliver them, then goes back to
// waiting. Posted messages and input stay queued for the game's own loop.
// Other threads, and waits that don't block, go straight to the original.

namespace sfv::mod {

struct GameImage;

// [control] answer_during_waits (on unless 0).
bool WindowWaitInstall(const GameImage& image, bool on);
// Puts the import's entry back (hot reload, shutdown).
void WindowWaitRemove();
// How many sent messages were answered during the game's waits.
long long WindowWaitAnswered();

} // namespace sfv::mod
