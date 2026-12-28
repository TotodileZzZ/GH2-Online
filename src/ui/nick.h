#pragma once

// Who this PC's player is online: a nick of their own, which the other PC
// shows for them too, or a guest. The splash's Start asks (dta/nick.dta), and
// so does their menu on the main menu, to change it. One typed in is kept, if
// they say so, as settings' player_name, and later runs go past the question;
// else it is theirs for this run alone.
//
// It is typed in on GH2's own naming sheet, by a controller a letter at a
// time, strum and green, or on the keyboard, whose keys then do nothing else
// (host/input.cpp): Enter ends it and Esc goes back.

#include <cstdint>

namespace gh2::nick
{
    // Whether one is being typed in, and each key that goes down then, by
    // SDL's keycode and modifiers, `again` as it repeats. Callable from any
    // thread.
    bool typing();
    void key(uint32_t keycode, uint16_t mod, bool again);

    // The scripts' commands and text, before theirs are run.
    void install();
}
