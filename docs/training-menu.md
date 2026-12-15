# Training menu

Start in Training opens the Polarity training menu in place of the game's
pause menu. It has three pages over the game's own training options: Basic,
Dummy and Gauges. The game's screens behind its rows (Command List,
Controller Setting, Version Select, Shortcut Settings, the recordings,
Character / Stage Select) are Polarity sub-menus too: B goes back to the
page, Start closes the menu. Save Status and Replay Saved Status act at once
and close the menu. The line in the stripe at the bottom says what the
focused row does (`training.hint.*` in `data/strings.tsv`), after the game's
own descriptions.

Code: `src/mod/training_menu.{h,cpp}` (the menu),
`src/mod/training_pages.{h,cpp}` (the sub-menus' rows),
`src/mod/training_commands.{h,cpp}` and `src/mod/command_list.{h,cpp}` (the
Command List), `src/mod/training_preview.{h,cpp}` (the Button Preview), `src/mod/training_select.{h,cpp}` (Character / Stage Select),
`src/mod/training_extras.{h,cpp}` (shortcuts and Button Settings) and
`src/mod/training_game.{h,cpp}` (the game side).

The menu is still in testing: it is off unless `polarity.ini` has
`[debug] training_menu=1` (read at start; without it none of the menu's hooks
go in, and Start opens the game's menu). With it on, Polarity settings →
TRAINING → Training menu chooses between the two menus, kept as
`[training] menu=1`. With the menu on, the frame meter and hitbox toggles are
on its Basic page. With it off, they are in Polarity settings.

## Pages

| Page | Rows |
| --- | --- |
| Basic | Restart Battle, Version Select, Character / Stage Select, Start Position, Side, Attack Data, Frame Adv in Color, Key Display, Frame meter, Hitboxes, Command List, Controller Setting, Shortcut Settings, Save Status, Replay Saved Status |
| Dummy | Status, then by Status: Dummy has State, Guard, Switch Guard Direction, Recovery, Counter, Stun and the four wake-up and guard recovery recording rows; CPU has CPU Difficulty; Playback Recording has Action Recording Settings, Action Playback Settings, Display Recording Playback Info; Player Controlled has nothing more |
| Gauges | Health, Critical, V-Gauge, V-Timer for 1P and 2P |

Every page ends with Restore Defaults (that page's options only) and Go to
Main Menu, which reads Go to Custom Room in a room. The game's Network Match
rows are left out.

Online (docs/online-training.md) the dummy is the other player and the menu
has no Dummy page. The Basic page has Restart Battle, Swap Players,
Character Select, Start Position, Side, Attack Data, Frame Adv in Color, Key
Display, Frame meter, Hitboxes, Command List, Controller Setting and
Shortcut Settings. The Gauges
page is as offline. Each page ends with Restore Defaults and Leave the
Session.

## Sub-menus

| Sub-menu | What it changes | When |
| --- | --- | --- |
| Version Select | Each fighter's V-Skill and V-Trigger | Training starts over with them when the menu closes |
| Character / Stage Select | The stage, P1's character and loadout, then the dummy's | Training starts over with them |
| Record Wake-Up, Record Guard Recovery, Action Recording Settings | Interval, slowdown, Start Recording Settings; a slot starts a recording | On close; a slot closes the menu and starts the recording |
| Set Wake-Up, Set Guard Recovery, Action Playback Settings | Replay interval, each slot on or off (an empty slot is dimmed) | On close |
| Shortcut Settings | The nine shortcuts | On close |
| Controller Setting | Controller type, the button for each function, Restore Defaults, Restore Previous Settings; Button Preview | On close |
| Command List | Nothing: both fighters' moves, LB and RB switch the side | |

### Version Select

The game's own change (`0x474370(unit, player, skill, trigger)`) needs
Training's unit, which only its unit task (0x46E8F0) knows, and the retail
game never runs that task. So a change starts Training over with the same
setup and the new versions, as the character select does. It is offline
only: online, Character Select picks the loadouts.

### Character / Stage Select

The mod's select screen (`src/mod/select_screen.h`) in a Training mode: the
stage select first, then the player's grid and loadout, then the dummy's,
with no input delay row. B on a grid goes a step back; B on the stage
select goes back to the menu. Confirming the dummy starts Training over
(`FlowStartTraining`, the jump Quick Training uses) and the screen stays up,
loading, until the new battle is made. The battle stays paused under it.
Random picks a stage the way the session's random does.

### Recordings

The record options are 24 int32 at the settings component +0x108, set one
by one with `0x4BCD60(component + 0xF8, &index, value)`:

| Index | Option |
| --- | --- |
| 0-4 | Playback slots on |
| 5-9 | Guard recovery slots on |
| 10-14 | Wake-up slots on |
| 15 | Start Recording Settings: 0 Button Input, 1 Automatic |
| 16 | Playback interval (index into 0, 1, 3) |
| 17, 19 | Guard and wake-up interval (index into 1, 3, 5) |
| 18, 20 | Guard and wake-up slowdown |
| 21 | Playback replay interval, 0-9 |
| 22, 23 | Guard and wake-up replay interval, 0-20 |

A slot's length comes from the recorder (global rva 0x39DA0E0): kind 1
Playback, 2 guard recovery, 3 wake-up, slot `(kind - 1) * 5 + slot`, its
frame count at +0x20 of the slot's 0x30 bytes. Start Recording closes the
menu, resumes the battle and starts the game's recording with the kind and
slot. When the recording ends the menu opens on the same page.

### Recordings in the save

The dummy's recordings live in each player's save, per character: the 5
Playback Recording slots, the wake-up and guard recovery actions, and their
intervals.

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

### Shortcut Settings

The shortcuts are a `TArray<int32>` of 14 at +0x110 of the options save
(`0x68E0D0(game instance) + 0x60`):

| Index | Shortcut |
| --- | --- |
| 0 | Restart Battle |
| 3, 4, 5 | Status, State, Guard |
| 6, 7 | Recovery, Counter |
| 8 | Dummy CPU Controls |
| 12, 13 | Save Status, Replay Saved Status |

The menu stores them as the game's screen does: `0x7A1650(save, 1)` marks
the options save changed (its +0xE3) so the game writes the file, then
`0x7A1600(save, &array)` stores them and `0x4D8B90(0x4CF330())` has the pads
take them at once. Without the mark a change lasted until the game closed.
Restore Defaults turns them all off, as the game's does. Online the
sub-menu lists Restart Battle, the one shortcut a session lets through
(docs/online-training.md), and Restore Defaults, which turns it off.

### Controller Setting

The Button Settings are the main profile's KWKeyConfigs (profile +0xB0):
for each of 15 functions the pad key it is on, then the type (0-2 TYPE A to
C, 3 CUSTOM). A type's keys come from the game's tables (rva 0x2EAAB58,
0x2EAABE0, 0x2EAAC50).

It opens on Controller Type each time, as the game's screen does. The
rows follow the game's screen: Controller Type (left and right step
through TYPE A to C and CUSTOM), the six attacks, Throw, V-Skill, V-Trigger,
V-Shift and Button Combo 1 to 4, then Restore Defaults (TYPE A), Restore
Previous Settings (the buttons the menu opened with, dimmed until one
changes) and Button Preview. Function 14 (MP + LK) has no row, as in the
game. On a function's row a pad button (X, Y, A, B, LB, RB, LT or RT) is
set there and the cursor moves down a row. The function that had that
button takes the row's old one, the button the row already has clears it,
and the type becomes CUSTOM. B is a button to set on those rows, so Back
leaves the sub-menu from them. Button Preview lights the stick's direction
and the six attacks as the edited Button Settings press them; B held for
0.6 s, Start or Back closes it.

The menu applies them as the game's
screen does on close: `0x7A1660(profiles, 1)`, `0x7A0150(profile, &config)`,
`0x69CC30(instance)`, then `0x9AD990(0, &main)` for the pad. Online each
player's Button Settings stay their own: netplay sends the mapped input.

### Command List

Each character's moves are data assets:
`/Game/Chara/<CODE>/CommandList/CommandFileList` lists a provider per
balance version (`<CODE>_CommandList_<year>`), and the menu reads the newest
one at or below the fighter's version. Every file list has the same name, so
they load by their full path. Command markup is `{TOKEN}`: `{ID_...}` is
localized text (`0x2DBB50(out, source, L"KW", key)`), any other token an
icon at `/Game/CommonAsset/TaggedImages/<token>` in lower case.

## The game's screens

Save Status and Replay Saved Status still go through the game's pause menu,
as does the `training screen <item>` test command. Such a row opens the
game's pause menu over the paused battle and chooses the item on it: the
menu's cursor hook (0xA11AC0) returns the item while the menu's decide
(0xA105C0) runs. The menu's step at +0x4A0 is 1 while it opens, 2 while it
idles on its pages and above 2 while one of its screens is up. The row waits
for 2, decides once, and while the step stays above 2 it checks every few
frames. When the screen is gone the game's menu closes (0x9F5500) and the
Polarity menu opens again.

The game's close queues a pause-off for the players its pause was for (P1's
Start pauses for bit 2), a few frames later. The menu waits for the battle to
run again, then pauses it for the same players, so a second screen row finds
a paused battle and the game's menu decides its item. A pause for all
players would keep bits the close leaves set.

## The game's options

The live options are a native settings component (vtable rva 0x2C721F8,
constructor 0x4A3D60, destructor 0x4A4C60, 0x178 bytes). Its `TArray<int32>`
at +0xF8 holds 22 values:

| Slot | Option | Values |
| --- | --- | --- |
| 0 | Key Display | OFF, ON |
| 1 | Attack Data | OFF, ON |
| 2 | Side | Left Side, Right Side |
| 3 | Start Position | Left Corner, Center, Right Corner |
| 4 | Status | Dummy, CPU, Player Controlled, Playback Recording |
| 5 | State | Stand, Crouch, Jump |
| 6 | Guard | No Guard, First Attack Only, After First Attack, Guard All, Random |
| 7 | Recovery | No Recovery, Normal Recovery, Back Recovery, Random |
| 8 | Counter | Normal, ON, Random |
| 9 | Stun | Normal, No Stun, Stuns on Next Attack |
| 10 | CPU Difficulty | 0-7, shown as 1-8 |
| 11, 15 | Health 1P, 2P | Normal, Infinite, Auto Recover, Auto Recover (Start at 50%), Auto Recover (Start at 25%), Normal (Start at 50%), Normal (Start at 25%) |
| 12, 16 | Critical 1P, 2P | Normal, Maximum Start, Infinite, Auto Recover, Start with 2 Stocks, Start with 1 Stocks |
| 13, 17 | V-Gauge 1P, 2P | Normal, Maximum Start, Infinite, Auto Recover |
| 14, 18 | V-Timer 1P, 2P | Normal, Minimum Start, Infinite |
| 19 | Display Recording Playback Info | OFF, ON |
| 20 | Frame Adv in Color | OFF, ON |
| 21 | Switch Guard Direction | Apply, Cancel, Random |

The defaults (`Default__KWTrainingMenuSettingsSave`) are
0,0,0,1,0,0,0,0,0,0,3,2,3,3,0,2,3,3,0,1,0,0.

`0x4BCB20(TArray* live, const uint8* slot, int value)` sets one option and
copies the whole array to the save (`KWTrainingMenuSettingsSave` +0x30).
`0x4A8B50(component)` applies them to the battle. The game's menu does both
when it closes (0x9F51C0 → 0xA225F0 → 0x4BCB20, then 0x4A8B50), and the menu
does the same.

## Pausing and closing

Start does not open the menu directly. The battle's pause controller
(0x46E110, run in each battle frame) sees the press and broadcasts a pause
request through the battle object (`0x4C9840(battle, event)`; the battle
object is the one `BattleFrame::Update` runs on). The request event:

| Offset | Field |
| --- | --- |
| +0x0 | vtable rva 0x2C6DF18 |
| +0x8 | kind, 0 |
| +0xC | on (1) or off (0) |
| +0x10 | players: bit 1 for P1, bit 2 for P2, -1 for all |

Its handler (0x463E40) sets or clears the battle's pause flags at +0x190
(`0x4D5DE0(battle, players, on)`; off also clears +0x194) and broadcasts
"pause changed" (vtable rva 0x2C6DF28, same fields). The battle ticks stop
while a flag is set. The training state takes "pause changed" in 0x58F880:
on calls its vtable+0x5D0, `0x66C400(state, player)`, which opens the pause
menu; off calls vtable+0x5D8, 0x672680, which closes it. The next Start
press sends the opposite request, so the game counts a pause as open until
an off request comes.

The menu hooks 0x66C400 in Training (the state's vtable is rva 0x2DA8B70).
The battle is already paused when the hook runs, so the menu only takes the
pads from the game while it is open. Closing it sends the off request, as
the game's menu does when it closes. The game's own screens (Version Select
and the others) call the original 0x66C400 while the battle is still paused,
and the game's menu then closes as usual. The pads stay away from the game
until every button is up after the menu closes, so the closing press does
not reach it.

## Restart Battle

The game's Restart Battle (0xA10852) broadcasts a battle command through the
same battle object, then closes its menu:

| Offset | Field |
| --- | --- |
| +0x0 | vtable rva 0x2C694B0 |
| +0x8 | a string in the event's own buffer (8 wide characters), empty |
| +0x18, +0x20 | the string's size 0 and capacity 7 |
| +0x28 | command, 2 |
| +0x2C | argument, 1 |
| +0x30 | players, -1 for all |

The game's own code sends the same command with players -1 (0x461A2C). The
menu sends it, then the off request.

## Leaving

The training state's menu events go through vtable+0x610 (rva 0x594B50,
`(state, unused, event)`). The event's FString name is at +0x28. The names
are globals:

| rva | Event |
| --- | --- |
| 0x3968F20 | RESUME_BATTLE |
| 0x3968F30 | BACK_TO_CHARASELECT |
| 0x3968F40 | BACK_TO_PREVIOUS_MENU |
| 0x3968F50 | EXIT_BATTLE |

Go to Main Menu and Go to Custom Room send EXIT_BATTLE; in a room, the room
flow takes the player back to the room.

## Tests

`training menu|page <n>|screen <item>|opts|set <slot> <value>|live <slot> <value>|leave`
(docs/commands.md).
