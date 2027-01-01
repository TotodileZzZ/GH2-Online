#pragma once

#include "addresses.h"

#include <cstdint>

class PS2Runtime;

namespace gh2::online_song
{
    // What a net::Record says a player did, by its type: all that judging
    // their notes took, in the order it took it.
    enum RecordType : uint8_t
    {
        kDown,     // BeatMatcher's: a fret pressed, a its slot
        kUp,       // let go
        kSwing,    // a swing on the slot a, b by a strum
        kNonStrum, // or by a fret alone, b pressed or let go
        kPoll,     // a frame: x the song's ms, y the whammy bar, a the guitar tilted
        kHeld,     // the frets held as the song starts: a, a bit each
        kSync,     // the ms its notes are judged late by from here on: x its BeatMatcher's, y its Player's
        kScore,    // score_check.h's
        kPress,    // after the input it is of: the ms that was judged at, x, NaN for its frame's
        kKnown,    // before a frame: how far, ms, presses were known in it, x; none if NaN
    };

    // A song both online PCs play, each player on their own PC and the same
    // on both. Off unless settings' online_mode is on.
    void install(PS2Runtime &runtime, const Addresses &addresses);
    // A player's presses, before press_time's: installed after it.
    void installInputs(PS2Runtime &runtime, const Addresses &addresses);
    // One is on, and neither won nor lost yet.
    bool playing();
}
