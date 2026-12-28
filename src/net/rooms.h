#pragma once

// Who is hosting on this PC's networks, for its player to pick from
// (ui/dta/main_menu.dta): each PC that is says so when asked, by the name
// its player goes by there, and is here for as long as it goes on saying it.

#include "net/udp.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gh2::net
{
    struct Room
    {
        int number = 0; // its own while this PC looks, from 1
        std::string name;
        enum State : uint8_t
        {
            kOpen,
            kTaken,  // another player is in it, or it is on its way through a song
            kUnlike, // its game is another version, which this one cannot play with
        } state = kOpen;
        uint32_t session = 0u; // its run of the game (net/online.cpp)
        Address at;

        bool operator==(const Room &) const = default;
    };

    class Rooms
    {
    public:
        // One says it is hosting. Heard by way of two networks, it is one,
        // and reached by the first for as long as that goes on.
        void heard(double now, Room room);
        // Those not heard from for a while are gone.
        void pass(double now);
        void clear();
        // In the order they were first heard.
        const std::vector<Room> &all() const { return m_all; }
        const Room *find(int number) const;

    private:
        std::vector<Room> m_all;
        std::vector<double> m_heard; // when, by the way it is reached
        int m_last = 0;              // number given
    };
}
