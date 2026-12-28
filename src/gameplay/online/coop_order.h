#pragma once

#include "addresses.h"

#include <array>
#include <cstdint>

class PS2Runtime;
struct R5900Context;

namespace gh2::coop_order
{
    void install(PS2Runtime &runtime, const Addresses &addresses);

    // A co-op song starting, its two PlayerMatchers: from here on what they
    // tell their Players waits its turn.
    void begin(uint8_t *rdram, const std::array<uint32_t, 2> &matchers);
    // Every call that both players have got past, by the song's time.
    void run(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    // The other player is gone: all that waits done now, in the same order,
    // and what comes after as it comes.
    void release(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);
    // The song is no more, nor what waited.
    void end();
}
