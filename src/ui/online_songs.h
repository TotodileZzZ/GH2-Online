#pragma once

// A song P1 picks in the online lobby that P2's PC has not got. A custom one
// goes over there and then, out of P1's songs into P2's own (songs/Online),
// by the way the two PCs already have to each other (net/online.h), with how
// much of it has gone on both screens; and then the pick goes on, on both.
// Red, either player's, ends the wait, and the pick with it. One of a disc
// P2 has not got stays there: the pick is refused, and both screens say why.
//
// A custom song has an id of its own on each PC, its folder's
// (custom/catalog.h). Between the two it goes by its chart, md5_ and that
// one's md5, so a song both have is the same one wherever each keeps it.

#include <cstdint>
#include <string>

namespace gh2::online_songs
{
    // A song by the name both PCs know it by, from the game's here; and back,
    // as it is where there is none here.
    std::string shared(const std::string &song);
    std::string here(const std::string &name);

    // As the game reads the pads in the lobby: what this PC's player holds
    // (HostPad::menu), and what the other's has picked that this PC's cursor
    // is not on, "" for nothing (online::Reading).
    void poll(uint16_t held, const std::string &picked);

    // On the same notice, for a moment or for so many ms, whatever else the
    // lobby has to say; and that taken off it, if it is up still.
    void say(const std::string &line, double ms = 3500.0);
    void unsay(const std::string &line);

    // The scripts' commands, before theirs are run.
    void install();
}
