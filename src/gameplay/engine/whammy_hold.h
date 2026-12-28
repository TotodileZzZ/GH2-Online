#pragma once

#include "addresses.h"

class PS2Runtime;

namespace gh2
{
    void installWhammyHold(PS2Runtime &runtime, const Addresses &addresses);

    // Whether the bar the players are being told of has been held since
    // before the sustain it bends: read where Player::SetWhammyBar is kept to
    // be called later, and put back as it is (gameplay/online/coop_order.h).
    bool heldWhammy();
    void setHeldWhammy(bool held);
}
