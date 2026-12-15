# Online Training

Online Training is two players in the game's Training over a netplay
session. A Training table in a custom room plays it: its rules are `r2 tr`
(`core/rules.h`), and the room screen marks the table TRAINING. Older
clients cannot read version 2 rules, so they refuse the table instead of
playing Versus. For tests, `nettraining on` on both games makes a Direct
Match session jump into Training too.

It is still in testing: off unless `polarity.ini` has
`[debug] online_training=1` (read at start). Off, the table rules have no
Mode row, a Training table refuses the join ("Training tables are off in this
version"), `nettraining on` does nothing, and none of its hooks go in: the
dummy and CPU modules, the recordings store, and the game's `rand()`
(`battle_random.cpp`), so versus runs as in 0.4.5. Online Training also turns
on the Polarity training menu's hooks, which it uses online.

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
exists, both games set the same start options: the game's defaults with
Status at Player Controlled. Both frozen starts then agree, whatever each
save holds.

At the freeze the host sends its own saved options as its menu would, with a
Restart, so the fighters stand where the host's options put them. Status
stays Player Controlled.

## The menu

P1 holds the training menu first. Its Start pauses both games; the other
game shows "The other player is in the training menu." Online, the Basic
page has Restart Battle, Swap Players, Character Select, Command List and
Controller Setting (each player's own Button Settings), and the Dummy page
has the recording pages. Closing it sends the options that changed, then
Resume, Restart, Swap, Character Select or a recording's start.

Spectators watch the battle and never hold the menu: their games begin
Training as neither player (`TrainingNetBegin` with -1) and show "P1 is in
the training menu." (or P2) while the owner has it open. Their Start does
nothing. A spectator plays the owner's recordings like the players, but its
save keeps its own: the recordings and record options it holds are never
stored as its own when the session ends. Training counts no games: a table
playing it shows VS in the room, and the bar over the fight shows no score.

Swap Players swaps the fighters' inputs and hands the menu to the other
player. Leave the Session ends the session. At a table the keeper then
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
0x45C7E0), so it had no live options. The picks-only setup now writes
Training's rules when it finds the defaults: mode 2, the round count 1,
Versus off, pads 0 and -1.

## Actions on the same tick

The menu owner's actions ride in its netplay input. The top byte is the
action: an option and its value, hold, resume, restart or swap. The byte
below numbers it (1 to 255). The owner sends its oldest action every frame
until its own tick applies it, and both games apply each number once.
Netplay can drop a frame's local input (at the session's start), so an
action sent once can be lost.

The shared state (the hold, the swap, the last number, restarts) and the
live options are rollback regions, `training.net` and `training.options`. A
rollback across an action applies it again from the stored input.

Resume, restart, swap, record and Character Select hand the live options
to the game's training settings (rva 0x4A8B50). That call writes outside the
snapshot. Run on a predicted tick and again on the replay, it desynced the
games when Start Position changed. So the action marks it pending, and the
next confirmed tick runs it once.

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

## The CPU dummy

The CPU's thinking (`CharaAIPart`, 0x770 bytes per fighter) keeps a
behaviour object on the heap that a snapshot cannot hold. A tick that the
AI thinks on and a rollback then replays would move that object twice. So
the AI thinks only on confirmed ticks: ticks whose inputs from both players
have arrived. The part's per-tick task (rva 0x32D9D0) is skipped on the
others.

GekkoNet normally keeps a frame run on a prediction that turned out right.
While a tick needs confirmed ticks, online Training turns on
`gekko_set_resim_confirmed` (the mod's GekkoNet patch): once the input
arrives, such a frame is run again, now confirmed. So each such tick is run
confirmed exactly once, and the AI sees it once, on the final inputs.
Prediction and rollback stay on. The input delay is the player's, and the
game keeps its pace.

A tick needs confirmed ticks when the dummy is Dummy, CPU or Playback
Recording, the menu is held, or a restart, a recording or a recordings load
waits for a confirmed tick (`TrainingNetNeedsConfirmed`). The need is part
of the tick's state, so both games agree on it, and the CPU and controller
tasks skip only the unconfirmed ticks that need it. The need lasts 60 ticks
past the last tick that had it: leaving CPU, the game resets the dummy's CPU
part on the ticks after the change, and run twice on a rollback it desynced
the think timer. The session runs frames again until every frame that needed
it is confirmed. With the dummy Player Controlled and the menu closed nothing
needs them: frames confirm as in versus, with as many rollbacks, and input
hints run.

Extra safety that stays on: the CPU parts are unchecked regions
(`training.ai.N`), their think timers are checked ones (`training.cpu.N`),
and the CRT `rand()` the AI calls is drawn from the match's seed on the
frame thread.

## Recordings

The dummy's recordings live in each player's save: the 5 Playback Recording
slots, the wake-up and guard recovery actions, and their intervals. Online,
the dummy plays the menu owner's.

- Each player reads its own set for the dummy's character (P2's) when the
  battle is created: the save's blob for that character, its 24 record
  options and its two intervals. A character without recordings sends the
  game's empty set.
- Each player sends its set to the other in lobby `Records` slices (800
  bytes each, protocol 19) until the other's seat says it holds it. The host
  sends both sets to its spectators, and the keeper's relay passes them on.
  The CRC a set goes by includes the match id, so a seat never vouches for an
  earlier match.
- The battle waits before its warmup until this game holds both sets (30 s
  at most, then the session ends).
- At the start both games load P1's set: the recorder's 15 slots (the
  recorder's Load, vtable[2]) and the live record options. A swap sets the
  new owner's record options at once and loads its slots on the first
  confirmed tick after the swap. The slots' buffers and pointers are outside
  the snapshot, and no rollback goes back past a confirmed tick, so each game
  loads them once, on the same tick. Loading them on a predicted tick and
  again after a rollback desynced on the Deck: one game cleared a side's
  input ring (rva 0x4121E0, from a check at rva 0x44A6E0) and the other did
  not.
- The live record options are a rollback region (`training.record`), and so
  is each recorder slot's +0x18..+0x30: its sizes and its play state (2 while
  it plays).
- While the session is on, the game's own lookup of a character's
  recordings (rva 0x78C570, used when Training starts or restarts) returns
  the set in force.
- While the session is on, the game's store of a character's recordings
  in the save (rva 0x786F90, called when Training ends) stores nothing: the
  recorder holds the session's set, not this player's.
- At the end each game puts back its own recordings, record options and
  intervals, in the save and in the battle, on the game thread.

### Recording online

The player who owns the menu changes the record options on its recording
pages, as offline. On close each changed option goes to both games as an
action, on one tick.

Start Recording sends the kind and slot as an action. Both games start the
recording on the same tick, from the game's own start (the settings'
kind and slot, then its start function). While it runs:

- From the player's first press the game hands the dummy to the player's
  pad, and the recording takes the dummy's input (controller state 4 for
  Playback, 12 for wake-up and guard recovery). Online each side's input
  comes from its own player, so the dummy's side held the other player's
  input and every recording came out empty. In those states the dummy's side
  takes the owner's input. The controller's state is a confirmed tick's, so
  a confirmed tick routes the input the same way on both games.
- The playback component's record tick (rva 0x4C0110) appends the tick's
  input to the recorder's in-progress entry. The entry's writer keeps its
  write position (+0x18) out of the snapshot, and the tick skips the first
  tick after the start by a flag (+0x104) also outside it. So the record
  tick runs on confirmed ticks only: with confirmed resimulation every tick
  runs confirmed once, in order, and its input goes in once. Prediction stays
  on.
- Replayed ticks run in full: the countdown and the recording's end run in a
  phase lean replays leave out.
- The controller's ready (rva 0x3DEDF0) and end (0x3DEE10) run on confirmed
  ticks only, like its actions.
- After a wake-up or guard recovery recording ends (controller state 13),
  the battle phase machine sends the controller an event (its handler at rva
  0x3D69A0) that stops it and sets it back to 0. The phase machine is in the
  snapshot and sends it again on a replayed tick, so the handler runs on
  confirmed ticks only. Run on a prediction, it reset the controller early,
  and a game further ahead replayed the confirmed ticks with the controller
  already at 0.
- The controller's event handler (rva 0x3D39E0) also takes the battle's
  events. When the dummy is knocked down with a wake-up action set, one sets
  the controller waiting for it to get up (state 14, then 18 while the action
  plays). Those events come from each tick, so the handler runs on confirmed
  ticks only, like the controller's tasks. Run on every tick, it set the wait
  after predicted ticks, and the confirmed replay of the same ticks then took
  it back.
- The recording slowdown (record options 18 and 20) slows the battle: the
  battle frame's update (`BattleFrame::Update`) then runs a tick only on the
  updates whose count (+0x198) divides by the slowdown's step (+0x1A0) plus
  one. The count includes the neutral warm-up ticks before the freeze, and
  those differ between games (5 on this PC and 6 on the Deck in one start).
  The checksum leaves the count out, so the games stayed in step until a
  slowed recording began, and then one game ran a tick the other skipped.
  Online Training sets the count to 0 at the freeze.

At a recording's start the dummy's mode hands it to the second pad (rva
0x3CAB90). The game then checks that pad (rva 0x4D1A30) and, on a machine
without one, posts "No controller found for P2" (`Notice_INFO_0007`). Online
the dummy's input comes from the session, so that check answers connected
and the notice stays away.

A wake-up or guard recovery recording ends on a press or its time limit, in
the battle's tick. A Playback Recording ends on a pause, which online never
reaches the battle: the game's pause request is left out. Start during the
recording asks for the hold; on the next confirmed tick both games give the
controller the game's pause event (its handler, rva 0x3D39E0), which stops
the recording and stores it as the offline pause does. Each game then reads
the owner's recordings back into its set, and logs their size and hash.

The wake-up and guard recovery actions run in the dummy controller (vtable
rva 0x2C60568). The game's rollback leaves it out, and so does the mod's, as
it does the recorder and the playback component the controller drives.
Rolling the controller back alone desynced Playback on the Deck: its timer
went back while the playback it times did not. So online the controller's
two tasks (rva 0x3DE3F0, 0x3DE1A0) run on confirmed ticks only, as the CPU's
think does. Before that, the Deck once started an action on a predicted tick
and kept it after the rollback, while this PC did not start it.

When the controller starts a recorded action, it hands the dummy to it: the
player's control type in the battle data (+0x21C) goes from 3 (the CPU) to
0, with pad -1, and back after. A fighter word reads it each tick (+0x6A8,
rva 0x3865B3). So each player's control type and pad are rollback regions
too (`training.ctrl.0` and `.1`). Without them, a predicted tick that
started an action left the type at 0 after the rollback, and the confirmed
run saw the action a tick early.

The action's inputs come from the playback component (vtable rva 0x2C72AF0,
built at rva 0x4A3DF0). Each tick its play step (vtable[3], rva 0x4C0020)
reads the slot's input at the frame in +0xF8, and a task it registers (rva
0x4BFBA0) moves +0xF8 on. The component is outside the snapshot, so a game
that ran more ticks on predictions played the action further ahead and
ended it a tick earlier (controller 18 to 20). Its play fields, +0xF8 to
+0x10C (frame, slot, side, the record tick's skip, the advance flag), are a
rollback region (`training.play.0`): each run of a tick plays from the frame
the snapshot holds.

A phase 8 task (rva 0x432080) clears a player's input ring when that
player's control type changes (rva 0x44A6E0). It keeps the type it last saw
(+0x50 in its object, vtable rva 0x2C643E0). That copy is a rollback region
(`training.ctrlcheck`), and replayed ticks, which leave phase 8 out, run this
task alone. Without both, a clear made on a predicted tick was undone by the
rollback and not made again, so only the other game cleared the ring.

The task runs on the tick after a training reset: the reset's callback (rva
0x448B40, on the battle's event bus) sets +0x58 of the same object, inside
the region. A reset from outside a driven tick is one game's own, so online
Training leaves that callback out. A hand test saw the copy go from 0 to 3
on one game only, about 100 seconds after the dummy's Status changed, and
the games desynced on P2's input ring. Each call is logged ("training
dummy: reset callback"), so a report shows where a reset came from.

The dummy (fighter 1) takes the session's input only while Status is
Player Controlled: control type 0 with a pad. The session writes each
player's input into its pad slot, and the battle reads that slot whatever
the control type, so with Dummy set the other player could still move the
dummy. Now fighter 1's input is empty unless a pad drives it or a recording
hands it the owner's input.

What the save holds:

- `GameSystemSave.TrainingRecordSaveData` holds `TrainingRecordDataList`,
  one entry per character: `{CharaID, Data[], Guard_delay_frame,
  Rise_delay_frame}` (0x20 bytes).
- `Data` is a byte blob: the magic `#BTR`, a 0x14-byte header, 15 slot
  offsets, then one 32-bit input per frame. An empty set is 320 bytes.
  Slots 0 to 4 are Playback Recording, then the wake-up and guard recovery
  actions.
- `TrainingMenuSettingsSave.RecordOptions` holds 24 ints: the slots' ON/OFF
  and intervals; [22] and [23] hold the character's guard recovery and
  wake-up intervals while Training runs (the entry's two delays).

## Results

- Two games on this PC, 40 ms simulated latency, both mashing: hold,
  options, resume, restart, swap, the old owner ignored, the new owner's
  hold, swap back: 0 desyncs. Each action logs once on each game.
- This PC hosting and the Steam Deck joining (delay 2): different saves,
  equal starts. Real Start through the virtual pads, B, a swap, the Deck's
  Start, then the CPU for 45 s at 60 frames/s: 5,641 frames, 0 desyncs.
- A Training table on a local keeper: the tickets carry `r2 tr`, both games
  jump into Training, a leave stands only the player who left.
- Two games on this PC, 40 ms simulated latency, the dummy Ken with this
  PC's recordings: Playback 40 s, a restart, a swap to the joiner's set and
  back, then the CPU for 20 s: 0 desyncs. Each game loads the recorder once
  per swap.
- This PC hosting and the Steam Deck joining (delay 2), different saves:
  Playback 30 s, a restart, a swap and back, then the CPU for 45 s: 7,729
  frames, 12 rollbacks, 0 desyncs. Before the confirmed-tick load, the swap
  back desynced here.
- The joiner going to the main menu while the session is on: the game's
  store was skipped and the joiner's save entry stayed as it was.
- Two games on this PC, every record option on, the dummy on Status Dummy,
  Guard All and Normal Recovery under mashing: 40 s and a swap, 0 desyncs;
  the same with options 5 to 10, and with the game's defaults. Before the
  control regions, every such run desynced near frame 813.
- This PC hosting and the Steam Deck joining (delay 2), the same setup:
  60 s, a swap and back, 6,240 frames, 310 rollbacks, 0 desyncs. Before the
  controller ran on confirmed ticks only, the swap back desynced here.
- The same pair, Playback 30 s, a restart, a swap and back, then the CPU
  for 45 s, after that change: 7,753 frames, 601 rollbacks, 0 desyncs.
- Character Select, this PC hosting and the Deck joining with manual ready:
  RYU vs KEN, the host's Character Select, GUL vs CMY, a swap, the Deck's
  Character Select, RYU vs KEN, each under mashing: three matches, 0
  desyncs, and every start in mode 2 with the start options set. Before
  Training's rules were written, the second start had mode 3 and no live
  options.
- Two games on the Steam Deck (delay 2), RYU vs KEN, 50 ms simulated
  latency with 15 ms jitter (about 138 ms ping), prediction on, the host
  recording under mashing: Record Wake-Up, Record Guard Recovery, and
  Playback Recording ended by Start and then played back, each followed by
  two swaps and a restart. Each recording changed its slot, both games
  hold the same recordings (equal hashes), 0 desyncs, 59 to 60 frames/s with
  rollbacks during the recording. Before the dummy's side took the owner's
  input, every recording held only zeros; before the record tick ran on
  confirmed ticks only, the games' recordings differed in length; before the
  phase event did, the games desynced on a fighter's control flag as a
  recording ended.
- This PC hosting and the Steam Deck joining (delay 2), 40 ms simulated
  latency with 10 ms jitter, both mashing, the host's wake-up and guard
  recovery recordings on with Status Dummy and Guard All: 4 minutes, 14 to
  16 actions played, 0 desyncs, with the recording slowdown on and off.
  Before the playback region, the first action or two desynced on
  `training.ctrl.1`; before the update count was set at the freeze, the
  slowed wake-up recording desynced a tick after it began, whenever the
  games' warm-up tick counts differed.
- The same pair, Start Position changed and the menu closed every 6 s
  under mashing: 150 s, 23 actions, 0 desyncs, and the fighters stand in
  the same places on both games for Left Corner, Right Corner and Center.
  Before the options were applied on a confirmed tick, the first change
  desynced.
- The same pair, both healths on Normal 25%, the dummy Player Controlled,
  both mashing: 5 minutes, 9 KOs, 0 desyncs. Before the result region, the
  second to fourth KO desynced on the director's timer.
- The same pair, every option in turn (all 22, a random value each), the
  menu closed after each, under mashing: 8 minutes, 76 changes, 2 KOs, 0
  desyncs.
- The same pair at 90 ms simulated latency with 25 ms jitter (delay 1), a
  random menu action every 6 s under mashing: 10 minutes, 85 actions, 6
  KOs, 0 desyncs.
- The same pair (delay 2, 40 ms with 10 ms jitter) with Character Select
  among the actions and a random pick on each side: 10 minutes, 60 actions,
  7 Character Selects, 0 desyncs, and every start with the start options.
- KOs with other dummies, the same pair: the CPU at level 8, 5 minutes, 19
  KOs; Status Dummy with the wake-up and guard recovery recordings on, 5
  minutes, 11 KOs and 9 recorded actions played. 0 desyncs in both.
- Two games on the Steam Deck playing and this PC watching, both healths on
  Normal 25%, both players mashing for 150 s: 6 KOs, on the same ticks on
  the spectator as on both players, 0 desyncs.
- This PC hosting and the Steam Deck joining, both healths on Normal 25%,
  this PC mashing, with a random menu action every 6 s (restarts, swaps,
  Playback recordings, holds, option changes other than health and
  status): 10 minutes, 84 actions, 22 KOs, 0 desyncs.
- The same pair, the Deck leaving right after a KO: this PC's session ends
  ("the other player left") and its game goes back to the main menu, as
  after any leave.

Code: `training_net.cpp` (the actions and the shared state),
`netplay_jump.cpp` (the start options), `training_ai.cpp` (the CPU parts),
`training_records.cpp` and `netplay_records.cpp` (the recordings),
`training_dummy.cpp` (the dummy controller),
`core/lobby_records.cpp` (the slices),
`netplay_match.cpp` (`UpdatePredictionWindow`), `training_menu.cpp`,
`keeper_tables.cpp` (the table's forfeit), `commands_session.cpp`
(`nettraining`).
