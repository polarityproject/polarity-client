# Online Training

Online Training is two players in the game's Training over a netplay
session. The dummy is the other player: Status is always Player Controlled,
so P2's fighter takes P2's input. A Training table in a custom room plays it:
its rules are `r2 tr` (`core/rules.h`), and the room screen marks the table
TRAINING. Older clients cannot read version 2 rules, so they refuse the table
instead of playing Versus. For tests, `nettraining on` on both games makes a
Direct Match session jump into Training too.

It is still in testing: off unless `polarity.ini` has
`[debug] online_training=1` (read at start). Off, the table rules have no
Mode row, a Training table refuses the join ("Training tables are off in this
version"), and `nettraining on` does nothing. Online Training also turns on
the Polarity training menu's hooks, which it uses online.

## The start

The session's jump goes into Training (`TrainingBattleState`). The pending
setup is picks only, as for Quick Training: Training's loader writes its own
rules (mode 2, no timer). P2's record gets the joining player's pick and
loadout from the session setup: character, costume, color, V-Skill and the
rest.

The menus copy P1's Fighter Profile into P1's record: the name, title and
league at +0x1E0, +0x204 and +0x208. For online Training the setup clears
them in both records, as a CPU's record has them. The HUD then shows each
fighter's name with no title plate or rank icon, as offline Versus does.

Each game's options component starts from its own save, and the fighters
take their places from it. So during the warmup, as soon as the component
exists, both games set the same start options: the game's Training defaults
with Status at Player Controlled. Both frozen starts then agree, whatever
each save holds.

Player Controlled hands the dummy to the second pad, and the game checks
that pad (rva 0x4D1A30, called from 0x3CAC9E) at the start and after each
resume. On a machine with one pad it posts "No controller found for P2"
(`Notice_INFO_0007`). Online the dummy's input comes from the session, so
from the session's jump into Training that check answers connected
(`training_game.cpp`).

## The menu

P1 holds the training menu first. Its Start pauses both games; the other
game shows "The other player is in the training menu." Online the menu has
no Dummy page. The Basic page has Restart Battle, Swap Players, Character
Select, Start Position, Side, Attack Data, Frame Adv in Color, Key Display,
Frame meter, Hitboxes, Command List, Controller Setting and Shortcut
Settings. The Gauges page is
as offline. Controller Setting changes the player's own Button
Settings; netplay sends the mapped input. Closing the menu sends the options
that changed, then Resume, Restart, Swap or Character Select.

The Dummy page's options (Status, State, Guard, Switch Guard Direction,
Recovery, Counter, Stun, CPU Difficulty, Display Recording Playback Info)
never change online. An option change for one of them that arrives anyway,
from a test command or another client, is logged and left out on both
games.

Spectators watch the battle and never hold the menu: their games begin
Training as neither player (`TrainingNetBegin` with -1) and show "P1 is in
the training menu." (or P2) while the owner has it open. Their Start does
nothing. Training counts no games: a table playing it shows VS in the room,
and the bar over the fight shows no score.

Swap Players swaps the fighters' inputs and hands the menu to the other
player. The player who now plays the left fighter sees "You are now in
control of P1.", and the name bars over the fight follow the fighters, on
the spectators' games too. Leave the Session ends the session. At a table the keeper then
stands the player who left; the other keeps the seat and nobody wins.

Character Select holds the battle and takes both players to the mod's
select screen over it, on the same connection. The action applies on a
confirmed tick, so each game ends the match once (`netplay: character
select from Training`) and goes to the session's lobby, as the post-match
character select does. The stage stays confirmed, so the screen opens on the
characters; the host's B goes back to the stage. When both are ready, the
session jumps into Training again with the new picks.

That jump keeps the loader of the battle before, and the game then builds
the battle data from defaults (mode 3), not Training's rules (mode 2). A
battle in mode 3 gets no TrainingMenuOptionUnit (made by name at rva
0x45C7E0), so it would have no live options. The picks-only setup writes
Training's rules when it finds the defaults: mode 2, the round count 1,
Versus off, pads 0 and -1.

## The Restart Battle shortcut

Offline, the game's Training shortcuts are on the stick clicks: LS restarts
the battle, and RS with or without a direction changes the dummy's Status,
State, Guard, Recovery or Counter, or saves and replays a status. The game
reads them from its input manager's pads. During a session the mod clears
those pads after each read (`InputIsolatePads`), so none of them reaches the
game's Training code, and netplay sends only the mapped input and Start.

Restart Battle is the one shortcut online. When the menu owner presses LS
with the menu closed, and that player's Restart Battle shortcut is on, the
owner sends a restart as the menu's Restart Battle does. The other player's
LS does nothing. The shortcut is off until the player turns it on. Online,
Shortcut Settings lists Restart Battle and Restore Defaults, and stores the
choice in the player's own save.
`TrainingNetReadShortcuts` reads the setting when the session's Training
begins and when the menu closes.

## Actions on the same tick

The menu owner's actions ride in its netplay input. The top byte is the
action: an option and its value, hold, resume, restart, swap or Character
Select. The byte below numbers it (1 to 255). The owner sends its oldest
action every frame until its own tick applies it, and both games apply each
number once. Netplay can drop a frame's local input (at the session's
start), so an action sent once can be lost.

The shared state (the hold, the swap, the last number, restarts) and the
live options are rollback regions, `training.net` and `training.options`. A
rollback across an action applies it again from the stored input.

A confirmed tick is one whose inputs from both players have arrived; a
predicted tick runs on a guess of the other player's input and may run
again after a rollback. Resume, restart, swap and Character Select hand the
live options to the game's training settings (rva 0x4A8B50). That call
writes outside the snapshot, and so does the game's restart, so a tick that
ran twice would apply them twice and the games would differ. The action
marks them pending, and the next confirmed tick runs them once.

GekkoNet normally keeps a frame run on a prediction that turned out right.
While the menu holds the battle or an action waits for a confirmed tick,
online Training turns on `gekko_set_resim_confirmed` (the mod's GekkoNet
patch): once the input arrives, such a frame is run again, now confirmed.
The need is part of the tick's state (`TrainingNetNeedsConfirmed`), so both
games agree on it. With the menu closed and nothing pending, frames confirm
as in versus, with as many rollbacks, and input hints run.

## A KO

With a health option on Normal, a fighter can be knocked out, and Training
runs its own phases after the KO. One of them asks for the next phase by the
round's result in the battle context (+0x78788, read at rva 0x40B612): with
a result it goes to phase id 2 and then 4, without one straight to 4. Phase
4's start clears the result (rva 0x482104). The round end's copies keep the
result only around the round over, so a rollback across that clear left it
at 0, and the replay skipped phase 2, whose start resets one of the round
director's timers. Online Training adds the result as a rollback region,
`training.result`. It is reached through the phase machine, which is there
at the freeze: a region that appears after the freeze changes the region
layout, and that ends the match.

## Results

- This PC hosting and the Steam Deck joining (delay 2), 40 ms simulated
  latency with 10 ms jitter: the owner's LS restarts both games; the other
  player's LS, LS with the shortcut off and the RS shortcuts change nothing;
  Status and Guard changes sent anyway are left out on both games. The menu
  has no Dummy page, and Shortcut Settings lists Restart Battle and Restore
  Defaults. 0 desyncs.
- The same pair, both mashing, a random menu action every 6 s (options,
  restarts by the menu and by LS, swaps, Character Select): 10 minutes, 58
  actions, 10 Character Selects, 17 restarts, 5 swaps, 0 desyncs. 1,415 of
  25,519 frames ran again once confirmed (menu holds and the ticks until an
  action applied), at most 113 in a row.
- The same pair at 90 ms with 25 ms jitter (delay 1), both healths on
  Normal 25%: 11,862 frames, 4,124 rollbacks, 25 KOs, 6 restarts, 2 swaps,
  0 desyncs.
- Two games on the Steam Deck playing and this PC watching, both healths on
  Normal 25%, both players mashing for 150 s: 7 KOs on the same ticks on the
  spectator as on both players, P2's restart applied on all three, 0
  desyncs.

Code: `training_net.cpp` (the actions, the shared state and the Restart
shortcut), `netplay_jump.cpp` (the start options), `netplay_match.cpp`
(`UpdateResimConfirmed`), `training_menu.cpp`, `training_pages.cpp`
(Shortcut Settings), `keeper_tables.cpp` (the table's forfeit),
`commands_session.cpp` (`nettraining`).
