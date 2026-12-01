#pragma once
// The battle's KAB_CMN_C actors after a Battle Log seek (docs/replays.md).
//
// A KAB_CMN_C actor draws a character a move brings in for a while, such as
// Nadeshiko in R. Mika's Critical Art, on a posable mesh the game poses
// itself. The battle's presentation task (rva 0x3A06C0) sends it a play
// request each tick: an animation, a time (-1 carries on), flags. The actor
// keeps it at +0x3A0 (+0x4A0 set once it has one) and its animation's clock
// at +0x5B0. It is the animation object of a posable mesh component, its
// outer. None of this is in the snapshot. Once the actor's part ends the
// component frees its animation data (+0x720) and the actor goes dormant; a
// load back into the part makes the task ask for the right time, which a
// dormant actor never applies (its clock may even read that time). The task
// sends a new time each tick only while the part runs; after its end the
// last request stays, unapplied, and says nothing about the frame shown.
// Replaying the part's start brings the actor back, so a seek that leaves
// one stuck seeks again from before that start.

#include "mod/image.h"

#include <string>

namespace sfv::mod {

// Checks the request code the fields come from; false: nothing is ever stuck.
bool KabActorsInstall(const GameImage& image);
// A new battle: finds its KAB_CMN_C actors (walks the object array).
void KabActorsFind();
// After each of the viewer's ticks: notes which actors it sent a new time.
void KabActorsTicked();

struct KabStuck {
    // The frame its part started, as its asked time puts it; -1: none stuck.
    int partStart = -1;
    // "KAB_CMN_C_1 at 6.317 s, asked 3.800 s", for the log.
    std::string text;
};

// The earliest part start among actors stuck at `frame`, the frame shown:
// those sent a new time on its tick that they did not take.
KabStuck KabActorsStuck(int frame);
// On by default; `kabreseek 0|1` (research).
void KabActorsSetReseek(bool on);

} // namespace sfv::mod
