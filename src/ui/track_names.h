#pragma once

#include "addresses.h"

class PS2Runtime;

namespace gh2
{
    // Each online player's nick on their own highway, under its frets
    // (ui/dta/track_names.dta).
    void installTrackNames(PS2Runtime &runtime, const Addresses &addresses);
}
