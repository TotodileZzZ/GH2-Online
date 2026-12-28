#pragma once

// The menus of the two PCs in the online lobby (net/online.h), kept as one.
// What a player presses on their own PC is pressed on the other too, so the
// same thing has to be under their cursor there. It may not be: each PC's
// lists open where that PC last left them, P1 may have moved about before the
// other came, and a list held down runs at each PC's own pace. So a press
// goes over with what was under the cursor, and the other PC puts its own
// there first. The names of things and the moves are script's
// (dta/online_menus.dta); which screen is whose, here.
//
// The mode, the venue, the song and Pro Face-Off's difficulty are one choice
// for both players, P1's, and so is all that comes after a song: P2's presses
// there do nothing on either PC, and P1's go through once the other PC has
// taken them too. The rest have a cursor for each player, and there it is
// P2's that wait for P1's PC (net/presses.h). Both PCs find everything
// unlocked (content/campaigns.cpp), so the lists are the same whatever each
// has earned.
//
// A song both play has no pause: Start does nothing in it, and a controller
// that goes away leaves its player with nothing pressed. One PC would stand
// still while the other's song went on for as long as it took to hear of it.
// Its player has the pause again once the other is gone.
//
// The PCs on different menus all the same go back to Multiplayer's first
// screen together. Left alone, a host goes back there to wait for whoever
// joins next, and P2 to the main menu, where red takes them of their own will
// from that first screen. Each is told as the other comes and goes.

#include "addresses.h"
#include "host/input.h"

#include <cstdint>

class PS2Runtime;
struct R5900Context;

namespace gh2::online_menus
{
    void install(PS2Runtime &runtime, const Addresses &addresses);

    // As the game reads a port's pad (host/pad.cpp): the local player's to
    // the other PC, the other's from it, and into `pad` what each is to be
    // read holding in the menus.
    void padRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, int port, HostPad &pad);
    // Whose hold a menu goes by (dta's pad_held): P1's as last read so with
    // both players in the lobby, this PC's player's alone there; and `now`,
    // the first port's, out of it.
    HostPad held(const HostPad &now);
}
