// score_check: whether a song comes out the same on both PCs. Each second of
// it each PC tells the other what its own player has, and the other holds
// that against what it worked out for them from the same frame. They are the
// same to the bit unless the PCs judge differently (a setting of one's, which
// online.cpp's compareSetups names) or a record went astray, and the log says
// where it began.

#include "gameplay/online/score_check.h"

#include "gameplay/online/online_song.h"
#include "guest/performer.h"
#include "net/online.h"

#include <array>
#include <cmath>
#include <iostream>
#include <map>

namespace gh2::score_check
{
    namespace
    {
        // What a player has, two to a record.
        enum Item
        {
            kPoints,
            kHits,
            kStreak,
            kStar, // the star power bar
            kMeter,
            kBand, // the band's points, in co-op
            kItems,
        };
        using Account = std::array<float, kItems>;
        constexpr const char *kNames[kItems] = {"score",           "notes hit",  "streak",
                                                "star power", "rock meter", "band's score"};
        constexpr int kRecords = kItems / 2;
        constexpr int kSaid = 5; // the differences said, of all there are

        bool s_on = false, s_coop = false;
        int s_local = 0;
        std::array<int, 2> s_second{};    // each player's last to be kept
        std::map<int, Account> s_here;    // the other player's, as worked out here
        std::map<int, Account> s_there;   // and as their own PC has it
        Account s_telling{};
        int s_same = 0, s_differ = 0;

        Account account(uint8_t *rdram, uint32_t address)
        {
            const guest::Player player(rdram, address);
            return {player.score(),
                    static_cast<float>(player.hits()),
                    static_cast<float>(player.streak()),
                    player.star().value(),
                    s_coop ? player.band().meter() : player.meter(),
                    s_coop ? player.band().score() : 0.0f};
        }

        void compare(uint8_t *rdram, int second, uint32_t address)
        {
            const auto here = s_here.find(second), there = s_there.find(second);
            if (here == s_here.end() || there == s_there.end())
                return;
            const Account was = here->second, is = there->second;
            s_here.erase(here);
            s_there.erase(there);
            if (was == is)
            {
                ++s_same;
                return;
            }
            if (++s_differ <= kSaid)
                for (size_t i = 0; i < is.size(); ++i)
                    if (was[i] != is[i])
                        std::cerr << "[online] score check: at " << second << " s player " << (2 - s_local) << "'s "
                                  << kNames[i] << " is " << was[i] << " here and " << is[i] << " on their PC" << std::endl;
            if (s_coop)
                return;
            // This follows the frame it tells of (online_song.cpp), so what
            // they have here now is what is held against it.
            const guest::Player player(rdram, address);
            player.setScore(is[kPoints]);
            player.setHits(static_cast<int32_t>(is[kHits]));
            player.setStreak(static_cast<int32_t>(is[kStreak]));
            player.star().setValue(is[kStar]);
            player.setMeter(is[kMeter]);
        }
    }

    void begin(int local, bool coop)
    {
        s_on = true;
        s_coop = coop;
        s_local = local;
        s_second = {-1, -1};
        s_here.clear();
        s_there.clear();
        s_same = s_differ = 0;
    }

    void polled(uint8_t *rdram, int p, uint32_t player, float ms)
    {
        const int second = static_cast<int>(std::floor(ms / 1000.0f));
        int &last = s_second[static_cast<size_t>(p)];
        if (!s_on || second <= last)
            return;
        last = second;
        const Account now = account(rdram, player);
        if (p != s_local)
        {
            s_here[second] = now;
            compare(rdram, second, player);
            return;
        }
        for (uint8_t i = 0; i < kRecords; ++i)
            online::record({online_song::kScore, i, static_cast<uint8_t>(second & 0xff), static_cast<uint8_t>(second >> 8),
                            now[i * 2u], now[i * 2u + 1u]});
    }

    void told(uint8_t *rdram, const net::Record &record, uint32_t player)
    {
        if (!s_on || record.a >= kRecords)
            return;
        s_telling[record.a * 2u] = record.x;
        s_telling[record.a * 2u + 1u] = record.y;
        if (record.a + 1 < kRecords)
            return;
        const int second = record.b | record.c << 8;
        s_there[second] = s_telling;
        compare(rdram, second, player);
    }

    void end()
    {
        if (s_on && s_same + s_differ > 0)
            std::cerr << "[online] score check: " << s_same << " of " << s_same + s_differ
                      << " seconds the same on both PCs" << std::endl;
        s_on = false;
    }
}
