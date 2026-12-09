#pragma once
// The room chat over a table's set, for its spectators and its two players:
// a see-through box at the bottom center of the fight, between the two
// players' V-gauges, with the room's last lines; typing into it sends to the
// room as the room screen does. A player's own input is neutral while they
// type (and while Back is held); their opponent plays on.
//
// Keys: a tap of Back shows or hides it; Back + Y starts typing (Steam + X
// brings up a Deck's keyboard), Enter sends, Escape (or B) stops. A keyboard
// uses the keys the game assigns to Back and Y, so the chat takes no key a
// player may have given to the game. Hidden, it draws nothing at all.
//
// For a set's two players it starts hidden. Lines from anyone but
// their opponent leave it hidden; it shows for a line from the opponent, a
// tap of Back, or typing, and fades out 5 s after the last new line
// (or the end of their typing).
//
// Render thread, inside an ImGui frame.

#include "mod/hub_screen.h"
#include "mod/rooms_client.h"

#include <cstdint>
#include <string>

namespace sfv::mod {

struct WatchChatInput {
    std::string send; // a line to send to the room
};

// This player in a set's fight or vote (not watching, not Training).
struct WatchChatPlayer {
    bool inSet = false;
    uint32_t opponent = 0; // their opponent's room member id; 0 not known
};

// A Back tap and Back + Y as the overlay's pad reading saw them (any thread).
void WatchChatToggle();
void WatchChatStartTyping();
bool WatchChatShown();
// Typing a line now.
bool WatchChatTyping();
// The box is off screen this frame (between games, after the set): typing
// ends, so it never carries into the next game.
void WatchChatAway();
// Testing (`watchchat type|say <text>`): typing starts with `text` in the
// field; with `send`, it is sent as Enter would.
void WatchChatTestText(const std::string& text, bool send);

// `takeInput`: nothing else over the fight takes the input (the watch panel,
// the leave modal).
void WatchChatDraw(const HubFonts& fonts, const RoomsView& rooms, const WatchChatPlayer& player, bool takeInput, WatchChatInput* input);

} // namespace sfv::mod
