#pragma once

#include "net/timeline.h"

#include <cstdint>

namespace gh2::score_check
{
    // A song both PCs play starting, this one's player being `local`; in
    // co-op the band's score and meter are the ones that count.
    void begin(int local, bool coop);
    // Player `p`'s frame at `ms` has been scored here (`player`, their
    // Player). Once a second what they have is kept, and this PC's own
    // player's told to the other.
    void polled(uint8_t *rdram, int p, uint32_t player, float ms);
    // And what the other PC told of its player (online_song.h's kScore), one
    // `player` here. In Face-Off, where theirs is not what is here, theirs
    // is taken.
    void told(uint8_t *rdram, const net::Record &record, uint32_t player);
    // The song is over or left: how much of it came out the same.
    void end();
}
