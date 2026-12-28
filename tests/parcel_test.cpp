// A song's files from one online PC to the other (net/parcel.h) over
// made-up home links, with a line to wait in and packets lost: tools/ghc.py
// ci builds and runs it; it exits 1 on any failed check.

#include "net/parcel.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <string_view>

namespace
{
    using namespace gh2::net;

    int s_failed = 0;

#define CHECK(condition) \
    do \
    { \
        if (!(condition)) \
        { \
            std::cerr << "failed: " #condition << " (line " << __LINE__ << ")" << std::endl; \
            ++s_failed; \
        } \
    } while (0)

    // The same numbers every run.
    struct Random
    {
        uint32_t state = 2463534242u;
        uint32_t next()
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state;
        }
        double upTo(double most) { return most * (next() % 10001u) / 10000.0; }
        bool oneIn100(uint32_t times) { return next() % 100u < times; }
    };

    // One way of a link: so many bytes a ms, the rest in line while there is
    // room for them, then `delay` ms and up to `jitter` more, `lost` of every
    // 100 never.
    struct Way
    {
        double rate, room, delay, jitter;
        uint32_t lost;
    };
    template <typename Packet>
    struct Going
    {
        Way way;
        Random random;
        double freeAt = 0.0;
        std::multimap<double, Packet> onTheWay;

        // What one sent now waits in line, ms.
        double line(double now) const { return std::max(0.0, freeAt - now); }
        void send(double now, const Packet &packet, size_t size)
        {
            if (line(now) * way.rate + static_cast<double>(size) > way.room)
                return;
            freeAt = std::max(now, freeAt) + static_cast<double>(size) / way.rate;
            if (!random.oneIn100(way.lost))
                onTheWay.emplace(freeAt + way.delay + random.upTo(way.jitter), packet);
        }
        template <typename Take>
        bool arrive(double now, Take &&take)
        {
            bool any = false;
            for (; !onTheWay.empty() && onTheWay.begin()->first <= now; onTheWay.erase(onTheWay.begin()), any = true)
                take(onTheWay.begin()->second);
            return any;
        }
    };

    struct Packet
    {
        Block block;
        std::string_view bytes;
    };

    std::string content(size_t bytes)
    {
        Random random;
        std::string out(bytes, '\0');
        for (char &c : out)
            c = static_cast<char>(random.next() >> 11);
        return out;
    }

    struct Trip
    {
        double ms = 0.0;    // until all of it was there, and the sender knew
        double line = 0.0;  // in line on the way, on average, ms
        double longest = 0.0;
        double sent = 0.0;  // blocks sent for each there is
        bool same = false;
    };

    // A parcel over a link, each PC having its turn once a frame, and not the
    // two at one moment, as the game does (net/online.cpp's poll).
    Trip carry(const std::string &bytes, const Way &there, double frame)
    {
        constexpr int kBlocks = 512; // a turn, at the most
        Going<Packet> out{there, {}, 0.0, {}};
        // Back, what is said is small, and there is always room.
        Going<Came> back{{there.rate, 1e9, there.delay, there.jitter, there.lost}, {77u}, 0.0, {}};
        ParcelOut from(bytes);
        ParcelIn to;
        Trip trip;
        size_t sent = 0u, steps = 0u;
        double now = 1000.0;
        const double start = now;
        double fromAt = now, toAt = now + 0.4 * frame;
        for (; !from.whole() && now - start < 1200000.0; now += 0.25)
        {
            if (now >= fromAt)
            {
                fromAt += frame;
                back.arrive(now, [&](const Came &came) { from.hear(now, came); });
                for (int n = 0; n < kBlocks; ++n)
                {
                    const auto block = from.next(now);
                    if (!block)
                        break;
                    ++sent;
                    out.send(now, {*block, from.of(*block)}, from.of(*block).size() + 76u);
                }
            }
            if (now >= toAt)
            {
                toAt += frame;
                out.arrive(now, [&](const Packet &p) { to.take(now, p.block, p.bytes.data(), p.bytes.size()); });
                if (to.due(now))
                    back.send(now, to.tell(now), sizeof(Came) + 80u);
            }
            trip.line += out.line(now);
            trip.longest = std::max(trip.longest, out.line(now));
            ++steps;
        }
        trip.ms = now - start;
        trip.line /= static_cast<double>(std::max<size_t>(steps, 1u));
        trip.sent = static_cast<double>(sent) * kBlockBytes / static_cast<double>(bytes.size());
        trip.same = to.whole() && to.bytes() == bytes;
        return trip;
    }

    void over(const char *what, size_t size, const Way &way, double frame, double slowest, double longestLine)
    {
        const std::string bytes = content(size);
        const Trip trip = carry(bytes, way, frame);
        const double best = static_cast<double>(size) * (1.0 + 76.0 / kBlockBytes) / way.rate;
        std::cout << what << ": " << size / 1000u << " KB in " << static_cast<int>(trip.ms) << " ms, "
                  << static_cast<int>(100.0 * best / trip.ms) << "% of what it takes; " << static_cast<int>(trip.line)
                  << " ms in line, " << static_cast<int>(trip.longest) << " at the most; sent "
                  << static_cast<int>(100.0 * trip.sent) << "%" << std::endl;
        CHECK(trip.same);
        CHECK(trip.ms < best * slowest);
        CHECK(trip.line < longestLine);
    }

    void overLinks()
    {
        constexpr double kMbit = 125.0; // bytes a ms
        constexpr double kFrame = 1000.0 / 60.0;
        over("same PC", 20000000u, {4000.0 * kMbit, 4e6, 0.02, 0.05, 0u}, kFrame, 40.0, 30.0);
        over("network", 20000000u, {900.0 * kMbit, 500e3, 0.3, 0.3, 0u}, kFrame, 10.0, 30.0);
        over("Wi-Fi", 20000000u, {60.0 * kMbit, 400e3, 2.0, 15.0, 2u}, kFrame, 2.0, 80.0);
        over("fibre", 20000000u, {100.0 * kMbit, 1e6, 8.0, 2.0, 0u}, kFrame, 1.6, 80.0);
        over("a long line", 10000000u, {10.0 * kMbit, 1e6, 20.0, 5.0, 0u}, kFrame, 1.3, 110.0);
        over("a short line", 20000000u, {30.0 * kMbit, 40e3, 30.0, 5.0, 0u}, kFrame, 3.5, 40.0);
        over("far away", 20000000u, {50.0 * kMbit, 300e3, 110.0, 10.0, 0u}, kFrame, 3.0, 80.0);
        over("few frames", 10000000u, {40.0 * kMbit, 300e3, 15.0, 5.0, 0u}, 50.0, 2.5, 80.0);
        over("a slow one", 2000000u, {1.0 * kMbit, 100e3, 40.0, 10.0, 1u}, kFrame, 1.5, 150.0);
        over("a poor one", 3000000u, {8.0 * kMbit, 100e3, 60.0, 40.0, 8u}, kFrame, 4.0, 80.0);
    }

    // Any size there is, to the byte, and one that is nothing but its end.
    void sizes()
    {
        for (const size_t size : {size_t(1u), kBlockBytes - 1u, kBlockBytes, kBlockBytes + 1u, 40u * kBlockBytes, 2000u * kBlockBytes + 7u})
            CHECK(carry(content(size), {5000.0, 1e6, 3.0, 4.0, 10u}, 10.0).same);
    }

    // What comes off the wire is not all to be believed.
    void nonsense()
    {
        const uint32_t size = static_cast<uint32_t>(3u * kBlockBytes) + 900u; // four blocks
        const std::string bytes = content(size);
        ParcelIn to;
        to.take(0.0, {0u, 0u, 0u, 0u, 0.0}, bytes.data(), 0u);
        to.take(0.0, {kMostParcel + 1u, 0u, 0u, 0u, 0.0}, bytes.data(), kBlockBytes);
        CHECK(!to.begun());
        to.take(0.0, {size, 0u, 0u, 0u, 0.0}, bytes.data(), kBlockBytes);
        CHECK(to.begun());
        to.take(0.0, {size, 4u, 1u, 0u, 0.0}, bytes.data(), kBlockBytes);                    // past the end
        to.take(0.0, {size, 3u, 2u, 0u, 0.0}, bytes.data(), kBlockBytes);                    // the last, too long
        to.take(0.0, {size + 1u, 1u, 3u, 0u, 0.0}, bytes.data() + kBlockBytes, kBlockBytes); // of another
        CHECK(to.tell(0.0).have == 1u);
        for (uint32_t i = 1u; i < 4u; ++i)
            to.take(0.0, {size, i, i, 0u, 0.0}, bytes.data() + i * kBlockBytes, std::min(kBlockBytes, size - i * kBlockBytes));
        CHECK(to.whole() && to.bytes() == bytes);

        ParcelOut from(bytes);
        Came came;
        came.have = 5u; // of four
        from.hear(0.0, came);
        came.have = 0u;
        came.serial = 9u; // of none sent
        from.hear(0.0, came);
        came.serial = 0u;
        came.map.fill(0xffu); // past the end, all but the first four
        from.hear(0.0, came);
        CHECK(from.whole());
        CHECK(!from.next(0.0));
    }

    // One that could not go is the next to.
    void unsent()
    {
        ParcelOut from(content(3u * kBlockBytes));
        CHECK(from.next(0.0)->index == 0u);
        CHECK(from.next(0.0)->index == 1u);
        from.unsent();
        CHECK(from.next(0.0)->index == 1u);
        CHECK(from.next(0.0)->index == 2u);
        CHECK(!from.next(0.0));
    }
}

int main()
{
    overLinks();
    sizes();
    nonsense();
    unsent();
    std::cout << (s_failed == 0 ? "parcel: all passed" : "parcel: " + std::to_string(s_failed) + " failed") << std::endl;
    return s_failed == 0 ? 0 : 1;
}
