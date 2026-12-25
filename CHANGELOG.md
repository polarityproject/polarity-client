# Changelog

Releases of Polarity, unofficial online play for Street Fighter V. Newest
first, in the [Keep a Changelog](https://keepachangelog.com) format.

Each version's first paragraph is the summary players see in the game
(Polarity settings › Updates). A release tag doesn't build without its
version's entry here, and the entry becomes the GitHub release's description.

## [0.5.1] - 2026-12-25

Version 0.5.1 adds Extra Battles, 13 special fights against the CPU, and
brings the game's graphics and sound settings into Polarity settings, with
Borderless and a Motion Blur switch. Custom rooms can have a player limit,
and a table's winner can stay for up to 2 or 4 sets. 0.5.1 plays only 0.5.1.

### Added

- An Extra Battles tile on the hub. It has seven boss fights and six Shadaloo
  soldiers, each one round against the CPU, and running out of time loses.
  You fight with your My Character pick; X on the list changes it. A win
  marks the fight as cleared and keeps your best time. There are no other
  rewards.
- Graphics and Audio tabs in Polarity settings. They have the main rows of
  the game's Graphics and Sound pages, the Picture Quality rows included. A
  change in either menu shows in the other.
- Borderless, a third choice for Full Screen Mode next to On and Off. The
  game fills the screen as a window without a border, and switching to
  another program is faster than in full screen. In Borderless the game
  draws at your screen's resolution.
- A Motion Blur switch on the Graphics tab. The game only draws motion blur
  with Post-Processing at High or Max.
- A player limit for custom rooms, from 2 to 16, on the create form. The
  owner can change it later: RB for the player list, then Y. Lowering it
  removes nobody. Spectators count toward the limit.
- Stays up to 2 and 4 sets in a row in the table rules, next to 3, 5 and No
  limit.

### Changed

- Polarity settings is split into tabs: General, Online, Training, Graphics
  and Audio. LB and RB switch between them. Updates, Start with Polarity,
  the benchmark and reports are on General.

### Fixed

- Saving Shortcut Settings in Training turned on the game's Show Winner
  option.

## [0.5.0] - 2026-12-15

Polarity's own training menu, and Training with a friend online: a custom
room's table can play Training instead of a set. A Connect to CFN tile
restarts the game without Polarity to play on Capcom's servers. Online
matches need fewer corrections, because your game tells your opponent's what
you press as soon as you press it. 0.5.0 plays only 0.5.0.

### Added

- The Polarity training menu. Start in Training opens it in place of the
  game's pause menu. It has the game's options on three pages (Basic, Dummy
  and Gauges) and its own versions of the game's screens: Version Select,
  the recording pages, Shortcut Settings, Controller Setting and the Command
  List. Character / Stage Select opens Polarity's select screen and starts
  Training over with the new picks, without going back to the game's menus.
  The frame meter and hitbox switches are on the Basic page. To use the
  game's menu instead, set Polarity settings › TRAINING › Training menu to
  Game.
- Online Training. Set a table's Mode to Training in Customize Tables, and
  the two seated players play Training together, each with one fighter.
  The player with the menu (P1 first) pauses both games. Swap Players gives
  the left fighter and the menu to the other player, who sees "You are now
  in control of P1." Character Select lets both players pick again. With
  Restart Battle turned on in Shortcut Settings, the menu holder can restart
  the battle by clicking the left stick. Spectators can watch.
- A Connect to CFN tile on the hub restarts the game without Polarity, so
  it can play on Capcom's servers again. Start the game from Steam to play
  with Polarity. To start without Polarity every time, turn off Polarity
  settings › STARTUP › Start with Polarity, or add `-cfn` to the game's
  launch options in Steam.
- Input hints. During a fight, Polarity reads your pad or keyboard every
  2 ms and sends your opponent each change before your game reads it. Their
  game predicts with it, and fixes a wrong guess at once instead of a few
  frames later. In tests, corrections fell by about a third to two thirds
  on slow connections and by over two thirds on a home network. It uses
  under 1% of one CPU core. `input_hints=0` in `[netplay]` of polarity.ini
  stops sending them; your opponent's hints are still used.

### Fixed

- Matches against a player with costume mods, or with costumes removed to
  save space, no longer report a desync. The effects a costume shows
  differ between such installs and change nothing in the fight, so the
  effect list's count and state are left out of the match check. Both
  players need this version.
- The game no longer freezes when you switch away from it in fullscreen
  while it loads. The game could wait for its renderer while the renderer
  waited for a window message only the waiting thread could answer. Polarity
  now answers those messages during the wait.
- When a match can't start because the two games load the fight
  differently, the message says "Differing battle data detected." and whose
  mod paks change which characters, or suggests verifying the game files in
  Steam.
- The stage music in a Battle Log replay no longer stops a few seconds in.
  Skipping past the intro stopped it along with the intro's sounds, and it
  came back only at round 2.
- Matches that end 0-0, such as one a player leaves before it is decided,
  are no longer saved to the Battle Log, even with auto-save on or Save
  Replay pressed. Desync reports are still made.
- Sound devices switched while the game runs are logged, and the game's
  sound updates pause for a moment during the switch. Freeze reports list
  the sound threads too.
- Crash reports for a start that stopped before the first menu say so, and
  a start that hangs there logs where every thread is.

## [0.4.6] - 2026-12-09

Fixes the black screen that could stay after a Raging Demon. Players can
chat during a match and on the vote, change costume and color on the
your-turn card, and make rooms for wired connections only. Quick Training
on the hub starts Training with your My Character loadout, and replays
can be saved by hand. 0.4.6 plays only 0.4.6.

### Added

- A Quick Training tile on the hub starts Training on The Grid with My
  Character's character, costume, color and skills, against Ryu. Going to
  the main menu from Training brings you back to the hub.
- Room chat during a match and on the post-match vote: tap Back to show it,
  Back + Y to type. On a keyboard, use the keys you set for Back and Y.
  While you type or hold Back, your fighter gets no input. Your opponent
  keeps playing. In a match the chat stays hidden until your opponent
  writes, and fades 5 seconds after the last line. Training while waiting
  in a room has the same chat. The chat draws over hitboxes and the frame
  meter.
- The your-turn card has Costume and Color rows under Character. They load
  from My Character and save back to it.
- Wired-only rooms: the create form's Connection row offers Wired only when
  your own connection is wired. The room list marks these rooms, and
  players on Wi-Fi can't join them.
- Auto-save replays in Polarity settings (on by default). When it's off,
  Save Replay on the post-match screen keeps that match in the Battle Log.

### Changed

- The room chat stays usable while the your-turn card is up.
- After you send a chat line, the chat box stays open for the next one.
  B or Escape closes it.
- Training while waiting in a room starts straight away on The Grid with My
  Character's loadout, with no character select, behind a loading screen.
- Hitboxes and the frame meter hide while Training is paused.
- The hub's left column has four tiles of one height, Play Offline
  included.
- Battle Log recordings from 0.4.5 don't open in 0.4.6, because Rose's
  cards are now dealt differently.

### Fixed

- After a Raging Demon, the screen could stay black and the next battle
  started with the fighters hidden.
- Hitboxes were drawn a little to one side on some stages.
- A Start press that skipped a scene at the end of a battle could carry
  into the next battle.
- Rose's shuffle never drew one of her four cards, offline or online: her
  cards came round in a fixed order.
- A key let go while a Polarity screen was open stayed held in the game.
  Buttons could stop working in the next match, and the leave prompt could
  switch between Leave and Stay on its own.

## [0.4.5] - 2026-12-01

Fixes the most common desync in the reports, matches that ended before
they started, and a stall at the hub after the game starts. Online, one
player's Start now skips intros and KO scenes, and holding Start opens the
leave menu. Rooms show who is typing, and you can change character on the
your-turn card. 0.4.5 plays only 0.4.5.

### Added

- A Discord tile on the hub opens Polarity's Discord server in your web
  browser.
- Room chat shows who is typing over the chat box.
- The your-turn card has a Character row: pick another character and its
  My Character loadout without leaving the room. Players who stay seated
  can change at any time.

### Changed

- Online, one player's Start skips the intro and the scenes after a KO.
  Both players had to press it before.
- In a match, hold Start for 2 seconds to open the leave menu; a bar shows
  the hold. A tap still skips. Back + Start no longer opens it in a match.
- "Variant" is now "Costume Code", and a set code reads "Enabled". Akira's
  Story costume offers "Enabled" (helmet off) and "Visor Up".
- The hub no longer loads your character in the background. Entering
  Custom Rooms loads it first, behind a short loading screen.
- The update window stays up while an update downloads.
- Polarity's menu sounds play on the game's own thread, as the game's
  menu sounds do.
- Battle Log recordings from 0.4.4 don't open in 0.4.5, because a match
  now plays differently when one player presses Start.

### Fixed

- A desync after a rollback across a KO, where one side left out a hit
  effect. It was the most common desync in the reports.
- Matches that ended at the start ("the starts differ") when one game was
  still loading. Both games now wait up to 8 seconds to agree.
- The game could stall for a few seconds at the hub soon after starting,
  and pad input could stop until the window was clicked.
- Alex and Nash were swapped on the character grid.
- Leaving a room's match showed "Setting up the match" for a few seconds.
- Battle Log: after a rewind into R. Mika's Critical Art, Nadeshiko stayed
  curled up; a jump back a round kept the later round's win marks; a step
  back in a cinematic showed the camera cutting through earlier positions;
  a long seek could land with an empty camera or a stale FIGHT banner.
- Frame meter: a neutral block between a stun's end and a wake-up
  reversal.

## [0.4.4] - 2026-11-25

Fixes an Urien desync from his alternate costume, crashes when a session
went back to the lobby as a battle loaded and on an empty save file, and
Battle Log round jumps that drifted from the recording. Each game now
builds a match's start on its own and checks the other side's picks.
0.4.4 plays only 0.4.4.

### Added

- `load=none` under `[loader]` in polarity.ini starts plain Street Fighter
  V, with nothing of Polarity loaded.
- Polarity is under the MIT License. Each release carries the licenses of
  the libraries built into it in `polarity_third_party_notices.txt`.

### Changed

- Updates come from Polarity's releases on GitHub, and so do the
  installers on polaritymod.link.
- Each game builds a match's first frame on its own, and nothing from the
  other side is copied into it. If the two starts differ, the match ends
  after 2 seconds and both sides save a desync report.
- Picks and match setups from the other player, from the host a spectator
  watches and from recordings are checked against this game's own
  characters, costumes, colors and stages first. A bad one ends the session
  with the reason on both sides, and a recording with one doesn't play.
- When SFV Ember's launcher starts the game, Polarity steps aside and loads
  nothing.

### Fixed

- Urien could start a match in a different costume on each side when his
  player held LP+LK+HK for his alternate costume.
- A crash when the other player went back to character select, or a
  watched match ended, just as the next battle loaded.
- A crash at the start of some battles, where the game closed itself.
- A crash on a profile whose save file was empty.
- A Battle Log round jump could drift from the recording partway through a
  fight, mostly on the Steam Deck.
- Joining a room by code right after a failed join waited on "joining" for
  good.
- A damaged recording could end the game. It is now refused.

## [0.4.3] - 2026-11-13

Fixes desyncs from the first frame of some matches and three seconds after
a KO, a spectator crash as a match loaded and a freeze when closing the hub.
Round win markers and the FIGHT banner now show right online, and the frame
meter reads air fireballs and supers correctly. 0.4.3 plays only 0.4.3.

### Added

- Rollback netplay built on the game's local Versus mode and its own
  rollback manager, with GekkoNet sessions and Weyvelength rooms. Players
  connect peer to peer, or through a TURN relay when they can't reach each
  other directly.
- Custom rooms, public or private, with tables, table rules (rounds, timer,
  stage), spectators, chat and moderation. Rooms list only players on the
  same Polarity version. Public rooms filter names and chat, and show each
  player's country flag; both can be turned off. Players waiting at a table
  can play Training (LB) until their set starts. Direct Match by code too.
- The game's own select screen, intros, round calls, KOs and win poses
  online. Start skips them once both players press it.
- A fixed input delay for each match, chosen by each player. Polarity
  suggests one from the ping and jitter, or uses a delay set in Polarity
  settings.
- Checksums on every frame. A desync shows a banner and saves a recording
  on each side, and desync and crash reports upload to the project's server
  unless turned off. Polarity settings › Logs packs the logs to share.
- The Battle Log: every match is recorded and can be watched back, stepped
  through frame by frame, jumped round to round, or taken over at any point.
- A frame meter and a hitbox display in Training and Battle Log replays.
- An online benchmark: a recorded round played with an 8-frame rollback on
  every frame, which passes at an average of 59 fps or more. It also checks
  whether mods have changed the game's battle data.
- The Polarity hub, which replaces the game's main menu at launch: Play
  Offline, the Battle Log, Custom Rooms, and Polarity settings on Start.
- The game starts offline, skipping the Capcom login, and the profile gets
  the DLC content the Steam account owns.
- Stage settings, voice language and a custom Random stage list.
- Updates from polaritymod.link, signed and offered at start. Installing
  one restarts the game on the new version.
- Runs on Linux and the Steam Deck through Proton.

### Changed

- Round transitions run in lockstep online again: from a KO to the next
  round's FIGHT, and round 1's call (the match's opening intro still rolls
  back). A rollback across them re-ran the round's end under the HUD, which
  isn't rolled back, so the round win markers doubled or landed on the
  wrong side, and the FIGHT banner snapped back to "ROUND n" and often never
  showed. `lockstep_round_transitions=0` under `[netplay]` in polarity.ini
  lets them roll back.

### Fixed

- A desync from the first frame of some matches: a side could take the
  match's starting state before the battle had finished setting up, so the
  two players started from different states. Each side now waits for the
  battle's state to settle first, and the joiner's log notes when the
  host's state layout differs from its own.
- A desync about three seconds (182 frames) after a KO, when a rollback
  landed between the KO and the end of the round: a timer of the game's
  round phases could stay as the other timeline had it, so the next phase
  started a frame late on one side.
- A crash for a spectator who stopped watching as the match loaded.
- Closing the hub froze the game for about 21 seconds when a custom server
  set in Polarity settings didn't answer.
- Mod paks made with older tools weren't checked for battle data (the log
  said "index out of the file").
- Frame meter: air fireballs, Ryu's Critical Arts and Cammy's EX Cannon
  Strike and V-Trigger 2 kick read as neutral once their counter-hit
  frames ended, and now show their recovery. Akuma's air fireball landing
  no longer counts as stun.
