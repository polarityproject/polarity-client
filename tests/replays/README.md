# Replay regression corpus

A recording plays in the Battle Log only on the same game exe and the same
**sim version** (`src/mod/sim_version.h`, the `/sim-<n>` part of a build id;
`core/build_id.h`). The sim version is bumped by hand, and only when the mod
changes what a battle computes from the same start and inputs. These
recordings check that nothing else does.

`sim-<n>/` holds the reference recordings for sim version n: P1's file of a
live match each. sim-12 came from two-PC matches; sim-13 (2026-11-11) from
two game instances on one PC in a session through the local rooms server;
sim-14 (2026-11-29) from the Steam Deck hosting and the second PC joining,
one session, a character select before each match. Input delay 0, both
mashing (the time-over: both idle, so it has no rollbacks). Together they
cover the roster, plus:
- Zangief's throw cinematics, with rollbacks during them;
- battle to battle (Laura vs Necalli: the stage transition KO);
- a time-over.

In sim-14, Dan, Rose, Oro, Akira and Luke come from a second run with
a PC that owns them hosting, against the Deck (the Deck and the second PC do not own
them).

sim-15 (2026-12-09) changed only Rose's card pick. Its 27 other recordings
are sim-14's, carried over: on the sim-15 build each replayed with 0 frames
different. Its Rose matches are new, from a PC that owns her hosting
against the Deck.

Real players' matches from the report bundles may join a corpus too (named
Player-1 / Player-2 like the rest), when they show something the test
matches do not; a recording fits only the corpus of the sim version it was
made on.

The files are thinned with `polarity thin <in> <out> 3000`: the start state and a state dump every 3000 frames.

Two lists sit next to the recordings:
- `quick.txt`: the `-Quick` subset.
- `stress.txt`: the recordings `-Stress <n>` also runs under stress 8.

## Running it

```
.\scripts\replay-regression.ps1 -Token <agent token>           # all, about 45 minutes
.\scripts\replay-regression.ps1 -Token <agent token> -Quick    # about 16 minutes
```

The check runs on the second PC (TestPC's agent; `-Agent` for another).
- Each recording replays straight and must PASS against its own checksums.
- They are checked with the recording's masks, so a change to the masks is no FAIL.
- Results go to `build\regression\<time>\`.
- The script exits with 1 on any FAIL.

Every run also plays the benchmark's round, `data/benchmark.sfvr`, under
stress 8. The benchmark plays that round on any sim version, so a FAIL
there means every player's benchmark would say the round came out different.

Run it before every release, and after any change near the battle setup,
the driver's ticks, seeding or input handling.

## When it fails

A FAIL on an unchanged sim version is one of two things:
- a regression (fix it);
- an intended change to what battles compute. Then:
  1. Bump `kSimVersion` and say why in its history line.
  2. Make a new `sim-<n+1>/` from fresh live matches: the two-PC pairs runs, every character, plus the cases above.
     A change that touches a few characters only may carry the old recordings
     that still pass with 0 frames different, and record those characters
     afresh.
  3. Thin the files and write its `quick.txt` and `stress.txt`.
  4. Keep the old folder until no supported build has that sim version.
  5. If the benchmark round failed, cut a new one from a live match on the
     new sim version (`polarity cut <file> data/benchmark.sfvr <frames>`,
     [desync-replays.md](../../docs/desync-replays.md)), the same characters
     and stage as the old round.

Players' recordings from before the bump then show "can't be played on this version" in the Battle Log, as they should.
