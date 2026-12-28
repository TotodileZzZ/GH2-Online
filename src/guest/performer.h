#pragma once

// Who a song's score is kept for.

#include "guest/object.h"
#include "guest/star_power.h"

namespace gh2::guest
{
    // Performer (ctor, retail 0x10ee90): a Player, or co-op's band.
    struct Performer : Object
    {
        using Object::Object;

        // Its Stats, at +4.
        int32_t hits() const { return get<int32_t>(0x04u); }
        void setHits(int32_t notes) const { set<int32_t>(0x04u, notes); }
        int32_t streak() const { return get<int32_t>(0x08u); }
        void setStreak(int32_t notes) const { set<int32_t>(0x08u, notes); }

        // The seconds they led, as they end: no longer leading from any
        // moment (+0x18 of it).
        void setLed(float seconds) const
        {
            set<uint32_t>(0x1cu, 0u);
            set<float>(0x24u, seconds);
        }

        float meter() const { return get<float>(0x48u); } // the rock meter, 0 to 1
        void setMeter(float value) const { set<float>(0x48u, value); }
        float score() const { return get<float>(0x6cu); }
        void setScore(float points) const { set<float>(0x6cu, points); }
        bool over() const { return get<uint32_t>(0x70u) != 0u; } // the song won or lost by it
        uint32_t vtable() const { return get<uint32_t>(0x7cu); }
    };

    // Player (ctor, 0x1107d8), and in co-op BandPlayer (0x1205e0).
    struct Player : Performer
    {
        using Performer::Performer;

        StarPower star() const { return pointee<StarPower>(0xa4u); }
        float sync() const { return get<float>(0x104u); } // ms, as its BeatMatcher's
        void setSync(float ms) const { set<float>(0x104u, ms); }
        Performer band() const { return pointee<Performer>(0x120u); } // BandPlayer's
    };
}
