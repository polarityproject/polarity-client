# Training menu

Start in Training opens the Polarity training menu in place of the game's
pause menu. It has three pages over the game's own training options: Basic,
Dummy and Gauges. A row for one of the game's own screens (Command List,
Controller Setting, Version Select, Shortcut Settings, the recordings) opens
it directly, and backing out of it comes back to the Polarity menu. Save
Status and Replay Saved Status act at once and close the menu.

Code: `src/mod/training_menu.{h,cpp}` (the menu) and
`src/mod/training_game.{h,cpp}` (the game side).

The menu is still in testing: it is off unless `polarity.ini` has
`[debug] training_menu=1` (read at start; without it none of the menu's hooks
go in, and Start opens the game's menu). With it on, Polarity settings →
TRAINING → Training menu chooses between the two menus, kept as
`[training] menu=1`. With the menu on, the frame meter and hitbox toggles are
on its Gauges page. With it off, they are in Polarity settings.

## Pages

| Page | Rows |
| --- | --- |
| Basic | Restart Battle, Version Select, Character / Stage Select, Start Position, Side, Attack Data, Frame Adv in Color, Key Display, Command List, Controller Setting, Shortcut Settings, Save Status, Replay Saved Status |
| Dummy | Status, then by Status: Dummy has State, Guard, Switch Guard Direction, Recovery, Counter, Stun and the four wake-up and guard recovery recording rows; CPU has CPU Difficulty; Playback Recording has Action Recording Settings, Action Playback Settings, Display Recording Playback Info; Player Controlled has nothing more |
| Gauges | Health, Critical, V-Gauge, V-Timer for 1P and 2P; Frame meter; Hitboxes |

Every page ends with Restore Defaults (that page's options only) and Go to
Main Menu, which reads Go to Custom Room in a room. The game's Network Match
rows are left out.

Online (docs/online-training.md) the Basic page has Restart Battle, Swap
Players and the five options, and no rows for the game's screens. The Dummy
page has all its rows, the recording screens too. The last row is Leave the
Session.

## The game's screens

A screen row opens the game's pause menu over the paused battle and chooses
the item on it: the menu's cursor hook (0xA11AC0) returns the item while the
menu's decide (0xA105C0) runs. The menu's step at +0x4A0 is 1 while it
opens, 2 while it idles on its pages and above 2 while one of its screens is
up. The row waits for 2, decides once, and while the step stays above 2 it
checks every few frames. When the screen is gone the game's menu closes
(0x9F5500) and the Polarity menu opens again. Version Select's B resumes the
battle, as it does from the game's menu.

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

Character / Stage Select sends BACK_TO_CHARASELECT. Go to Main Menu and Go
to Custom Room send EXIT_BATTLE; in a room, the room flow takes the player
back to the room.

## Tests

`training menu|page <n>|screen <item>|opts|set <slot> <value>|live <slot> <value>|leave`
(docs/commands.md).
