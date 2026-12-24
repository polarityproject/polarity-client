# Extra Battles

Extra Battles are one-round fights against the CPU: seven boss fights and six
Shadaloo soldiers. They run in the game's own offline Extra Battle scenes,
which the game otherwise only opens with CFN's battle list. The hub's EXTRA
BATTLES tile opens the list.

Code:
- `src/core/extra_battles.{h,cpp}`: the fights (opponent, look, stage, AI
  level, gauge rules), clear times and records as text.
- `src/mod/extra_battle.{h,cpp}`: starting a fight, reading its result,
  the records.
- `src/mod/extra_battles_screen.{h,cpp}`: the list and the result panel.

## The fights

| Set | Fight | Opponent | Stage |
| --- | --- | --- | --- |
| Boss | Shin Akuma | Z21, costume 3, color 100 | S01 |
| Boss | Shin-Bison | VEG | S02 |
| Boss | Shadow | NSH, costume 8 | BOS |
| Boss | Shadow Lady | CNL, costume 23 | BOS |
| Boss | Ultra Heavyweight Champion | ZGF | RUS |
| Boss | Triggered Necalli | NCL | NZL |
| Boss | The Master | RYU | NZ1 |
| Shadaloo | Middle Class Shadaloo Grunt | AS1, gold | LVS |
| Shadaloo | Upper Class Shadaloo Soldier | AS4, gold | LVS |
| Shadaloo | High Roller Shadaloo Elite | AS6, gold | LVS |
| Shadaloo | Rapidly Advancing Shadaloo Grunt | AS1, silver | LVS |
| Shadaloo | Experienced Shadaloo Soldier | AS4, silver | LVS |
| Shadaloo | Cunning Veteran Shadaloo Officer | AS6, silver | LVS |

Every fight is one round with the game's time limit 2 (99 s). A time out
loses, as the original fights' "KO your opponent!" rule had it. Bosses take
version 500 of their character's data and soldiers 500 (gold) or 501
(silver): the versions that carry their moves and stats.

The soldiers' AI levels are 5 (Normal), 7 (Hard) and 8 (Very Hard). Bosses
are Extremely Hard (8). Polarity picks the numbers: the client has only the
labels. The message's level goes from 1 to 8 (the setup at rva 0x5F310D
takes 1 off it, and any other value plays as 4), as Training's CPU
Difficulty shows it.

## Starting a fight

`ExtraBattleStart` preloads both fighters on the main menu, then, on the
game thread:
1. makes a new `ExtraBattleInitMessage` the way the game's own maker does
   (`StaticConstructObject_Internal`, rva 0x1240C40, with the GameScene
   manager as the outer);
2. fills it (below);
3. changes the scene to `ExtraBattleSetupState` with the message as its
   parameter.

The setup state and the battle state keep the message and build the battle
from it. A pending Polarity battle setup is cleared first: its full apply
would turn the fight into a versus.

The message's fields (0x200 bytes):

| Offset | Field |
| --- | --- |
| +0x40 | title (FString), shown on the READY banner |
| +0xF0 | RuleType: 1, a time out loses (0 lets more health win it) |
| +0x118, +0x11C, +0x120 | stage index, rounds, time limit |
| +0x138 .. +0x144 | the player's character id, costume, color, version |
| +0x148 .. +0x160 | the player's gauge rules (+0x160 a float) |
| +0x188, +0x190 | the player's V-Trigger and V-Skill |
| +0x194 .. +0x1AC | the CPU's character id, costume, color, variation, scale (1), AI level, version |
| +0x1B0 .. +0x1C8 | the CPU's gauge rules (+0x1C8 an int) |

The gauge rules go to the battle's rule table (battle data, side × 0x590 +
0x230, 42 rules of value, default, min and max): vital to rule 0x16, CA to
0x18, V to 0x1A, V-Timer to 0x1B. The bosses that start with full gauges use
CA 2 and V 3. Ultra Heavyweight Champion uses CA 4 and V 6: neither gauge
ever fills. Triggered Necalli adds V-Timer 3, so his V-Trigger never drains.

`eb set <offset> <value> [f]` writes any plain int or float field after the
fill, for research; `eb rules` logs both sides' rule tables.

## The result

The Extra Battle scene sends round flow events 1 to 8 for the fight. After
a clear it sends 11; after a loss it sends 23 to 25. `ExtraBattleTick` (each
battle tick) counts the ticks the round is in its fight, from "FIGHT!" to the
KO. Once flow event 8 follows the round's end, it reads the round results: a
clear when the player won the round. The clear time is those ticks at 60 a
second.

After the fight the game opens its own result flow. Offline, a system dialog
asks to log in to CFN (`Dialog_QA_Y_0037`, from the scene's login prompt at
rva 0x6032F0), and after a loss events 23 to 25 lead to its result menu. The
dialog stays over the next scene, a retried fight included, and takes the
pad. While a fight started by Polarity is on, `FlowSetHoldExtraBattleResults`
holds both: the login prompt skips its first step (the one that shows the
dialog), and events 23 to 25 are dropped.

The result panel shows instead: CLEARED with the clear time and NEW RECORD or
the best time, or DEFEATED. It takes the pad while it is up. A retries the
fight with the same fighter; B goes back to the main menu, where the hub opens
on the list again. The hub also comes back to the list when the player leaves
the fight through the game's own pause menu.

Records are kept in `polarity.panel.ini`:

```ini
[extra_battles]
shin_akuma=102360
```

Each value is the best clear time in ms.

## The list

The left side lists the fights under BOSS BATTLES and SHADALOO SOLDIERS: a
strip per fight in its color with the opponent's art and the record (the
clear mark and best time, or "Not cleared"). Up and down move through both
sets; LB and RB jump between them. The list scrolls to keep a row of
context around the focused fight.

The right pane shows the focused fight over its stage. For soldiers it
also shows the difficulty and the game's description: the
`LOCDescriptionText` of the fight's `ChallengeExtraBattleSpec` row, cut to
its flavor lines (2 for gold, 4 for silver). Some rows start with a
"Difficulty" paragraph, which is skipped; the silver rows have no blank
line between the flavor and the rule lines. The field follows the game's
language, and the menu is in English only: with the game in another
language the pane shows a line from `data/strings.tsv`, as it does for text
of another shape. A longer description takes room from the stage picture,
and past six lines its type gets smaller. The pane's bottom shows the
fighter: My character's pick, or the favorite character when the pick is
Eleven. X opens My character to change it.

A starts the fight. The list stays up with the hub's loading modal until the
fight's scenes start, then goes to black.
