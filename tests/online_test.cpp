// What two online PCs work out between them (net/timeline.h, net/presses.h),
// over a made-up link that loses, delays and reorders, and the nicks their
// players type (ui/nick_text.h): tools/ghc.py ci builds and runs it; it exits
// 1 on any failed check.

#include "net/presses.h"
#include "net/rooms.h"
#include "net/timeline.h"
#include "ui/nick_text.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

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

    // A link: what is sent comes out `least` to `most` ms later, in whatever
    // order that makes, `lost` of every 100 never.
    template <typename Packet>
    struct Link
    {
        double least, most;
        uint32_t lost;
        Random random;
        std::multimap<double, Packet> onTheWay;

        void send(double now, const Packet &packet)
        {
            if (!random.oneIn100(lost))
                onTheWay.emplace(now + least + random.upTo(most - least), packet);
        }
        std::vector<Packet> arrived(double now)
        {
            std::vector<Packet> out;
            while (!onTheWay.empty() && onTheWay.begin()->first <= now)
            {
                out.push_back(onTheWay.begin()->second);
                onTheWay.erase(onTheWay.begin());
            }
            return out;
        }
    };

    // Every record arrives once and in order over a link that loses a third.
    void streams()
    {
        struct Packet
        {
            uint32_t first;
            std::vector<Record> records;
        };
        Link<Packet> there{20.0, 120.0, 33u, {}, {}};
        Link<uint32_t> back{20.0, 120.0, 33u, {7u}, {}};
        Sending<Record> out;
        Receiving<Record> in;
        uint32_t pushed = 0u, popped = 0u;
        bool inOrder = true;
        for (double now = 0.0; now < 20000.0; now += 16.0)
        {
            if (now < 15000.0)
                for (uint32_t n = 1u + there.random.next() % 3u; n > 0u; --n)
                    out.push({1u, 0u, 0u, 0u, static_cast<float>(pushed++), 0.0f});
            Record buffer[100];
            const size_t count = out.copy(buffer, 100u);
            there.send(now, {out.first(), {buffer, buffer + count}});
            for (const Packet &p : there.arrived(now))
                in.take(p.first, p.records.data(), p.records.size());
            back.send(now, in.count());
            for (uint32_t have : back.arrived(now))
                out.acknowledged(have);
            for (; !in.empty(); in.pop())
                inOrder = inOrder && in.front().x == static_cast<float>(popped++);
        }
        CHECK(inOrder);
        CHECK(pushed > 1000u);
        CHECK(popped == pushed);
        CHECK(out.empty());
        // One that skips ahead is not taken: what it skips is still to come.
        Receiving<Record> skipped;
        const Record one{};
        skipped.take(3u, &one, 1u);
        CHECK(skipped.count() == 0u);
    }

    // The peer's clock, told through a link slower one way at times.
    void clocks()
    {
        PeerClock clock;
        Random random;
        constexpr double kAhead = -73219.5;
        for (int i = 0; i < 40; ++i)
        {
            const double sent = 1000.0 + 50.0 * i, there = 12.0 + random.upTo(60.0), held = random.upTo(16.0),
                         back = 12.0 + random.upTo(60.0);
            CHECK(clock.known() == (i >= 8));
            clock.answer(sent + there + held + back, sent, held, sent + there + held + kAhead);
        }
        CHECK(std::fabs(clock.ahead() - kAhead) < 8.0);
        CHECK(clock.roundTrip() >= 24.0 && clock.roundTrip() < 60.0);
        // An answer from before the question is no answer.
        clock.clear();
        clock.answer(10.0, 20.0, 0.0, 5.0);
        CHECK(!clock.known() && clock.roundTrip() == 0.0);
    }

    // Two PCs at a start line, the client's clock its own, through a lossy
    // link: when each goes, on the host's clock.
    struct Pair
    {
        static constexpr double kClientAhead = 5000.25;
        struct Packet
        {
            double sent, echo, held;
            StartLine::Word word;
        };
        struct Side
        {
            StartLine line;
            PeerClock clock;
            double ahead, lastSent = 0.0, lastAt = 0.0, went = 0.0;
            Link<Packet> out;
        };
        Side host{{}, {}, 0.0, 0.0, 0.0, 0.0, {15.0, 60.0, 20u, {11u}, {}}};
        Side client{{}, {}, kClientAhead, 0.0, 0.0, 0.0, {15.0, 60.0, 20u, {13u}, {}}};

        Pair()
        {
            host.line.begin(true);
            client.line.begin(false);
        }
        void step(double now)
        {
            for (Side *s : {&host, &client})
            {
                Side &other = s == &host ? client : host;
                const double mine = now + s->ahead;
                for (const Packet &p : other.out.arrived(now))
                {
                    if (p.sent <= s->lastSent)
                        continue;
                    s->lastSent = p.sent;
                    s->lastAt = mine;
                    if (p.echo > 0.0)
                        s->clock.answer(mine, p.echo, p.held, p.sent);
                    s->line.hear(p.word);
                }
                if (const auto at = s->line.go(mine, s->clock); at && !s->line.together() && mine >= *at)
                {
                    s->line.went();
                    s->went = now;
                }
                s->out.send(now, {mine, s->lastSent, s->lastSent > 0.0 ? mine - s->lastAt : 0.0, s->line.word()});
            }
        }
    };

    void startLines()
    {
        Pair pair;
        double now = 1.0;
        const auto run = [&](double ms)
        {
            for (const double until = now + ms; now < until; now += 1.0)
                pair.step(now);
        };
        run(500.0);
        CHECK(!pair.host.line.together() && !pair.client.line.together());

        // The host is there first; it goes only once the client is.
        pair.host.line.next();
        pair.host.line.wait();
        run(3000.0);
        CHECK(!pair.host.line.together());
        pair.client.line.next();
        pair.client.line.next(); // set up twice as it loaded
        pair.client.line.wait();
        run(1500.0);
        CHECK(pair.host.line.together() && pair.client.line.together());
        CHECK(pair.host.line.song() == 1u && pair.host.line.peerSong() == 2u);
        CHECK(pair.client.line.song() == 2u && pair.client.line.peerSong() == 1u);
        CHECK(std::fabs(pair.host.went - pair.client.went) < 12.0);

        // Started over, the client a while before the host.
        pair.client.line.next();
        pair.client.line.wait();
        run(400.0);
        CHECK(!pair.client.line.together());
        CHECK(pair.host.line.together()); // still on the one before
        pair.host.line.next();
        CHECK(pair.host.line.peerSong() == 0u);
        pair.host.line.wait();
        run(1500.0);
        CHECK(pair.host.line.together() && pair.client.line.together());
        CHECK(pair.host.line.peerSong() == 3u && pair.client.line.peerSong() == 2u);
        CHECK(std::fabs(pair.host.went - pair.client.went) < 12.0);

        // One that left without the other: no use waiting for it.
        pair.client.line.next();
        pair.client.line.wait();
        CHECK(!pair.host.line.peerLeft());
        pair.client.line.leave();
        pair.host.line.next();
        pair.host.line.wait();
        run(1500.0);
        CHECK(!pair.host.line.together() && !pair.client.line.together());
        CHECK(pair.host.line.peerLeft() && !pair.client.line.peerLeft());

        // The song after that is waited for again. The host loads it first,
        // and by the time it hears of the client's the client may be on its
        // way to the line, or there.
        pair.host.line.over();
        pair.client.line.over();
        run(500.0);
        CHECK(!pair.host.line.peerLoaded() && !pair.client.line.peerLoaded());
        pair.host.line.loaded();
        run(500.0);
        CHECK(!pair.host.line.peerLoaded() && pair.client.line.peerLoaded());
        pair.client.line.loaded();
        pair.step(now);
        pair.client.line.next();
        pair.client.line.wait();
        run(500.0);
        CHECK(pair.host.line.peerLoaded() && !pair.host.line.peerLeft());
        pair.host.line.next();
        pair.host.line.wait();
        run(1500.0);
        CHECK(pair.host.line.together() && pair.client.line.together());
        CHECK(std::fabs(pair.host.went - pair.client.went) < 12.0);
    }

    // The delay settles past the worst arrival, and the highway drawn by it
    // never goes back nor runs away from what has been replayed.
    void delays()
    {
        Delay delay;
        delay.begin(150.0f);
        CHECK(delay.ms() == 150.0f);
        Random random;
        const auto play = [&](float from, float to, float least, float most)
        {
            for (float now = from; now < to; now += 16.0f)
                delay.step(now, now - least - static_cast<float>(random.upTo(most - least)), 16.0f);
        };
        play(0.0f, 10000.0f, 20.0f, 40.0f);
        CHECK(delay.ms() >= 40.0f && delay.ms() <= 46.0f);
        play(10000.0f, 12000.0f, 80.0f, 160.0f); // the link gets worse
        CHECK(delay.ms() >= 150.0f && delay.ms() <= 166.0f);
        play(12000.0f, 13000.0f, 20.0f, 40.0f); // and better: not forgotten at once
        CHECK(delay.ms() >= 140.0f);
        play(13000.0f, 30000.0f, 20.0f, 40.0f);
        CHECK(delay.ms() <= 46.0f);
        play(30000.0f, 40000.0f, 3000.0f, 3000.0f); // gone: no further than its most
        CHECK(delay.ms() == 500.0f);

        delay.begin(100.0f);
        CHECK(delay.shown(1000.0f, std::nullopt) == 900.0f);
        CHECK(delay.shown(1016.0f, 910.0f) == 916.0f);
        CHECK(delay.shown(1300.0f, 910.0f) == 960.0f); // nothing new to replay: it waits
        CHECK(delay.shown(1310.0f, 890.0f) == 960.0f); // and never goes back
        CHECK(delay.shown(200.0f, std::nullopt) == 100.0f); // but as the song does
        delay.begin(0.0f);
        CHECK(delay.ms() == 20.0f);
    }

    // Who led for how long comes out the same on both PCs, each with the
    // other player's frames later than its own.
    void leads()
    {
        // Each scores twice, player 2 last for a tie, on frames of their own.
        const auto frame = [](Lead &lead, int player, int i)
        {
            const float ms = static_cast<float>(16 * i + (player == 0 ? 0 : 5));
            const int32_t points = player == 0 ? (ms < 1000.0f   ? 0
                                                  : ms < 3000.0f ? 50
                                                                 : 100)
                                               : (ms < 2000.0f   ? 0
                                                  : ms < 4000.0f ? 75
                                                                 : 100);
            lead.frame(player, ms, points);
        };
        constexpr int kFrames = 313, kLate = 12; // 5 s
        for (const int ours : {0, 1})
        {
            Lead lead;
            for (int i = 0; i < kFrames + kLate; ++i)
            {
                if (i < kFrames)
                    frame(lead, ours, i);
                if (i >= kLate)
                    frame(lead, 1 - ours, i - kLate);
            }
            CHECK(lead.seconds(0) == 1.994f); // 1008 to 2005 and 3008 to 4005
            CHECK(lead.seconds(1) == 1.003f); // 2005 to 3008
        }

        // The other gone part way, it goes on by what they had.
        Lead lead;
        for (int i = 0; i < kFrames; ++i)
        {
            if (i == 150)
                lead.alone();
            frame(lead, 0, i);
            if (i >= kLate && i < 150)
                frame(lead, 1, i - kLate);
        }
        CHECK(lead.seconds(0) == 2.981f);
        CHECK(lead.seconds(1) == 1.003f);
    }

    // The menu up as the game reads a pad.
    Menu menuAt(double now, uint16_t screen, bool taking = true, const std::string &at = {}, bool theirs = false)
    {
        return {now, screen, !taking, taking, at, theirs, false};
    }

    // `there` hears of a press, whose place in the stream is the next.
    struct Hears
    {
        Pressed there;
        uint32_t sent = 0u;
        void arrived(uint16_t buttons, uint16_t screen, const std::string &on = {}, uint32_t after = 0u)
        {
            Press press{buttons, screen, after};
            on.copy(press.at, sizeof(press.at) - 1u);
            there.arrived(press, sent++);
        }
    };

    // A player's presses in this PC's menus, on the other's.
    void presses()
    {
        constexpr uint16_t kGreen = 1u, kDown = 2u, kStart = 4u;
        const uint16_t songs = screenId("song_screen"), parts = screenId("part_screen"), play = screenId("game_screen");
        CHECK(songs != parts && songs != 0u && screenId("") != 0u);

        Pressing here;
        here.begin(0u);
        const auto read = [&](uint16_t buttons, uint16_t screen, bool taking)
        { return here.read(menuAt(0.0, screen, taking), buttons); };
        CHECK(!read(kGreen, songs, true)); // held since before it began
        CHECK(!read(0u, songs, true));
        const auto down = read(kDown, songs, true);
        CHECK(down && down->buttons == kDown && down->screen == songs);
        CHECK(!read(kDown, songs, true)); // still held: nothing new
        const auto both = read(kDown | kGreen, songs, true);
        CHECK(both && both->buttons == (kDown | kGreen));
        const auto up = read(kGreen, parts, false); // let go as the screen changes
        CHECK(up && up->buttons == kGreen);
        CHECK(!read(kGreen | kStart, parts, false)); // the game took no notice of this one
        CHECK(!read(kGreen | kStart, parts, true));
        const auto none = read(0u, parts, true);
        CHECK(none && none->buttons == 0u);
        const auto start = read(kStart, parts, true);
        CHECK(start && start->buttons == kStart);

        // On the other PC each is held long enough to be read, in order.
        Hears hears;
        Pressed &there = hears.there;
        for (const uint16_t held : {kDown, uint16_t(0), kDown, uint16_t(0)})
            hears.arrived(held, songs);
        int reads = 0;
        uint16_t was = 0u;
        for (double now = 1000.0; now < 1300.0; now += 16.0)
        {
            const uint16_t holds = there.holds(menuAt(now, songs, true), {}, false);
            reads += holds == kDown && was != kDown;
            was = holds;
        }
        CHECK(reads == 2 && was == 0u);

        // One made on the next screen waits for it, and for it to take one.
        // Asked for a few frames each time, as the game does.
        const auto asked = [&](double at, uint16_t screen, bool taking)
        {
            there.holds(menuAt(at, screen, taking), {}, false);
            there.holds(menuAt(at + 16.0, screen, taking), {}, false);
            return there.holds(menuAt(at + 32.0, screen, taking), {}, false);
        };
        hears.arrived(kGreen, parts);
        hears.arrived(0u, parts);
        CHECK(asked(2100.0, songs, true) == 0u);
        CHECK(asked(2500.0, parts, false) == 0u);
        CHECK(asked(2600.0, parts, true) == kGreen);
        CHECK(asked(2700.0, parts, true) == 0u);
        // One for a screen its player is past, or that never came, is
        // dropped, and stays so while it is held.
        hears.arrived(kGreen, songs);
        hears.arrived(kGreen | kStart, parts);
        CHECK(asked(3100.0, parts, true) == kStart);
        hears.arrived(0u, parts);
        CHECK(asked(3300.0, parts, true) == 0u);
        hears.arrived(kStart, play);
        CHECK(asked(4000.0, parts, true) == 0u);
        CHECK(asked(8900.0, parts, true) == 0u);
        CHECK(asked(9100.0, parts, true) == 0u);
        CHECK(asked(9200.0, play, true) == 0u);

        // Two who find each other again count on from where they were: a
        // press since then is not one made before this PC left its screen,
        // which the other's game took no notice of.
        Pressing ours;
        ours.begin(40u);
        Pressed back, ahead; // theirs here, and ours there
        back.begin(12u);
        ahead.begin(40u);
        const auto asks = [&](double at, uint16_t screen)
        {
            back.holds(menuAt(at, screen), ours, true);
            back.holds(menuAt(at + 25.0, screen), ours, true);
            return back.holds(menuAt(at + 50.0, screen), ours, true);
        };
        CHECK(asks(0.0, songs) == 0u);
        CHECK(asks(100.0, parts) == 0u);
        back.arrived({kGreen, parts, ahead.taken()}, 12u);
        CHECK(asks(200.0, parts) == kGreen && back.refused() == 0u);
        back.arrived({kGreen | kStart, parts, 39u}, 13u);
        CHECK(asks(300.0, parts) == kGreen && back.refused() == 14u);
    }

    // A song picked that the other PC has not got: the press waits there for
    // as long as that PC takes to get it, and so it does here; or it is
    // refused there, and is nothing on either.
    void missing()
    {
        constexpr uint16_t kGreen = 0x200u, kRed = 0x2000u;
        const uint16_t songs = screenId("song_screen");
        Pressing here;
        here.begin(0u);
        Pressed there;
        uint32_t sent = 0u;
        std::string on = "one"; // the other PC's cursor
        bool has = false, getting = false;
        uint16_t shown = 0u, given = 0u;
        double now = 1000.0;
        const auto run = [&](double ms, uint16_t buttons)
        {
            shown = given = 0u;
            for (const double until = now + ms; now < until; now += 16.0)
            {
                const Answer answer{there.taken(), there.refused(), true, false, 0u, getting};
                if (const auto press = here.read(menuAt(now, songs, true, "six", true), buttons, true, answer))
                    there.arrived(*press, sent++);
                shown |= here.shown();
                Menu menu = menuAt(now, songs, true, on, true);
                menu.getting = getting;
                given |= there.holds(menu, {}, false);
                if (there.takePut() == "six" && has)
                    on = "six";
            }
        };
        // Moved over, it is nothing to get.
        run(300.0, 0u);
        CHECK(there.picks().empty() && on == "one");
        run(100.0, kGreen);
        run(100.0, 0u);
        CHECK(there.picks() == "six" && here.askedWhat() == "six" && here.asked() != kNoPress);
        getting = true;
        run(90000.0, 0u);
        CHECK(there.picks() == "six" && here.asked() != kNoPress && shown == 0u && given == 0u);
        getting = false;
        has = true;
        run(300.0, 0u);
        CHECK(on == "six" && shown == kGreen && given == kGreen && there.refused() == 0u && there.picks().empty());

        has = false;
        on = "one";
        run(100.0, kGreen);
        run(100.0, 0u);
        CHECK(there.picks() == "six" && shown == 0u);
        there.refuse();
        run(100.0, 0u);
        CHECK(shown == 0u && given == 0u && here.asked() == kNoPress && there.refused() != 0u && there.picks().empty());
        // The next one is itself, and refusing with none to is nothing.
        on = "six";
        there.refuse();
        run(200.0, kRed);
        CHECK(shown == kRed && given == kRed);
        run(100.0, 0u);
        run(200.0, kGreen);
        CHECK(shown == kGreen && given == kGreen);
    }

    // What is under their cursor goes with a press, and by itself where the
    // cursor is theirs alone.
    void cursors()
    {
        constexpr uint16_t kUp = 0x10u, kDown = 0x40u, kGreen = 0x200u, kRed = 0x2000u, kYellow = 0x1000u;
        const uint16_t songs = screenId("song_screen"), parts = screenId("part_screen");
        const auto at = [](const std::optional<Press> &press) { return std::string(press ? press->at : "nothing sent"); };

        Pressing here;
        here.begin(0u);
        const auto read = [&](uint16_t buttons, uint16_t screen, bool taking, const std::string &on, bool theirs)
        { return here.read(menuAt(0.0, screen, taking, on, theirs), buttons); };
        CHECK(at(read(0u, songs, false, "one", true)) == "nothing sent"); // still coming up
        CHECK(at(read(0u, songs, true, "one", true)) == "one");
        CHECK(at(read(0u, songs, true, "one", true)) == "nothing sent");
        const auto down = read(kDown, songs, true, "one", true);
        CHECK(at(down) == "one" && down->buttons == kDown);
        const auto moved = read(kDown, songs, true, "two", true);
        CHECK(at(moved) == "two" && moved->buttons == kDown); // held, and where that got to
        CHECK(at(read(kDown, songs, true, "three", true)) == "three");
        CHECK(at(read(0u, songs, true, "three", true)).empty()); // let go
        CHECK(at(read(kGreen, songs, true, "three", true)) == "three");
        CHECK(at(read(kGreen, songs, true, "three", true)) == "three"); // and nothing moved
        CHECK(at(read(kGreen, songs, true, "three", true)) == "nothing sent");
        CHECK(at(read(0u, parts, false, "", true)).empty());
        CHECK(at(read(0u, parts, true, "lead", false)) == "nothing sent"); // not theirs alone
        CHECK(at(read(kDown, parts, true, "lead", false)) == "lead");
        CHECK(at(read(kDown, parts, true, "bass", false)) == "nothing sent");
        CHECK(at(read(0u, parts, true, std::string(80, 'x'), true)).empty());

        // One the other PC is to take first has done nothing to the cursor
        // yet, so nothing is said of it; once it has, where that is.
        Pressing asks;
        asks.begin(0u);
        const auto ask = [&](uint16_t buttons, const std::string &on, uint32_t taken)
        { return asks.read(menuAt(0.0, songs, true, on, true), buttons, true, {taken, 0u, true, false, 0u, false}); };
        CHECK(at(ask(0u, "one", 0u)) == "one");
        CHECK(at(ask(kYellow, "one", 1u)) == "one" && asks.shown() == 0u && asks.asked() == 1u);
        CHECK(!ask(kYellow, "one", 1u));
        CHECK(at(ask(0u, "one", 1u)).empty() && asks.shown() == 0u);
        CHECK(!ask(0u, "one", 2u) && asks.shown() == kYellow); // let go since, or not
        CHECK(at(ask(0u, "list", 2u)) == "list" && asks.shown() == 0u && asks.asked() == kNoPress);

        // On the other PC the cursor is put where theirs was first, and the
        // press waits for that.
        // That PC's list, whose cursor a press of down moves once, as the
        // game reads it, and a put moves to its song if it has it.
        struct List
        {
            std::vector<std::string> songs{"one", "two", "three", "four", "five"};
            size_t on = 4;
            uint16_t was = 0u;
            std::vector<std::pair<uint16_t, std::string>> pressed; // each, and what was under the cursor
            int puts = 0;

            void frame(Pressed &there, double now, uint16_t screen, bool theirs = true)
            {
                const uint16_t holds = there.holds(menuAt(now, screen, true, songs[on], theirs), {}, false);
                if (const std::string to = there.takePut(); !to.empty())
                {
                    ++puts;
                    const auto it = std::find(songs.begin(), songs.end(), to);
                    if (it != songs.end())
                        on = static_cast<size_t>(it - songs.begin());
                }
                const uint16_t down = static_cast<uint16_t>(holds & ~was);
                was = holds;
                if (down != 0u)
                    pressed.push_back({down, songs[on]});
                if ((down & kDown) != 0u)
                    on = (on + 1u) % songs.size();
            }
        };
        List list;
        Hears hears;
        Pressed &there = hears.there;
        double now = 1000.0;
        const auto run = [&](double ms)
        {
            for (const double until = now + ms; now < until; now += 16.0)
                list.frame(there, now, songs);
        };
        hears.arrived(0u, songs, "one"); // as the list came up there
        run(100.0);
        CHECK(list.songs[list.on] == "one" && list.puts == 1 && list.pressed.empty());
        hears.arrived(kDown, songs, "one");
        hears.arrived(kDown, songs, "two");
        run(100.0);
        CHECK(list.songs[list.on] == "two" && list.puts == 1 && list.pressed.size() == 1u);
        // Held down there, it ran on: the one press here, then where it got.
        hears.arrived(kDown, songs, "three");
        hears.arrived(kDown, songs, "four");
        run(200.0);
        CHECK(list.songs[list.on] == "four" && list.pressed.size() == 1u);
        // A new one for each, once let go.
        hears.arrived(0u, songs, "");
        hears.arrived(kDown, songs, "four");
        hears.arrived(kDown, songs, "five");
        hears.arrived(0u, songs, "");
        hears.arrived(kGreen, songs, "five");
        run(400.0);
        CHECK(list.pressed.size() == 3u && list.pressed[1].second == "four" && list.pressed[2].first == kGreen &&
              list.pressed[2].second == "five");
        // Moved here since, by whatever: put back, and the press on it.
        hears.arrived(0u, songs, "");
        run(100.0);
        list.on = 0;
        hears.arrived(kGreen, songs, "five");
        run(200.0);
        CHECK(list.pressed.size() == 4u && list.pressed[3].second == "five");
        hears.arrived(0u, songs, "");
        hears.arrived(0u, songs, "two");
        run(100.0);
        list.on = 0;
        run(200.0);
        CHECK(list.songs[list.on] == "two" && list.pressed.size() == 4u);
        // A list held open picks what it is let go on.
        hears.arrived(kYellow, songs, "two");
        hears.arrived(kYellow | kUp, songs, "two");
        hears.arrived(kYellow | kUp, songs, "one");
        hears.arrived(0u, songs, "");
        for (int i = 0; i < 40 && (there.holds(menuAt(now, songs, true, list.songs[list.on], true), {}, false) & kYellow) != 0u; ++i)
            run(16.0);
        CHECK(list.songs[list.on] == "one");
        // A song this PC has not got is not pressed on another.
        run(300.0);
        const size_t before = list.pressed.size();
        hears.arrived(kGreen, songs, "six");
        run(6000.0);
        CHECK(list.pressed.size() == before);
        hears.arrived(0u, songs, "");
        hears.arrived(kGreen, songs, "three");
        run(300.0);
        CHECK(list.pressed.size() == before + 1u && list.pressed.back().second == "three");
        // One that takes nothing there is pressed wherever this PC's is.
        hears.arrived(0u, songs, "");
        hears.arrived(kRed, songs, "six");
        run(1000.0);
        CHECK(list.pressed.size() == before + 2u && list.pressed.back().first == kRed);
        // With nothing under a cursor, a strum held there is held here, for
        // as long: it scrolls a song's breakdown.
        Hears breakdown;
        const auto scrolls = [&](double from, double to)
        {
            int held = 0;
            for (double t = now + from; t < now + to; t += 10.0)
                held += breakdown.there.holds(menuAt(t, parts), {}, false) == kDown;
            return held;
        };
        CHECK(scrolls(0.0, 100.0) == 0);
        breakdown.arrived(kDown, parts);
        CHECK(scrolls(100.0, 2100.0) == 200);
        breakdown.arrived(0u, parts);
        CHECK(scrolls(2100.0, 2200.0) == 0);
    }

    // Two PCs' menus with both players pressing whatever they like, as fast
    // as they can, over a bad link: the two games go the same way.
    constexpr uint16_t kUp = 0x10u, kDown = 0x40u, kGreen = 0x200u, kRed = 0x2000u, kStart = 8u;

    struct Game
    {
        // P1 alone chooses on some, each player for themselves on others,
        // and nobody does anything in a song.
        enum Screen
        {
            kMode,
            kPart,
            kLevel,
            kSong,
            kPlaying,
            kResults,
            kScreens,
        };
        static bool p1s(int screen) { return screen == kMode || screen == kSong || screen == kResults; }
        static bool own(int screen) { return screen == kPart || screen == kLevel; }
        static int items(int screen)
        {
            constexpr int kItems[kScreens] = {3, 2, 4, 9, 1, 2};
            return kItems[screen];
        }

        Random loads;     // how long each screen takes to come up here
        double slowest;
        double song;      // how long one lasts
        int screen = kMode, next = -1;
        double upAt = 0.0, flashes = 0.0; // a picked button does, and nothing is taken
        double played = 0.0, frameAt = 0.0;
        int cursor[kScreens][2] = {};
        bool ready[2] = {};
        uint16_t was[2] = {};
        std::vector<std::string> done; // what each press that did anything did

        int &on(int player) { return cursor[screen][own(screen) ? player : 0]; }
        std::string at(int player) { return std::string(1, static_cast<char>('a' + on(player))); }
        void put(int player, const std::string &wanted)
        {
            if (wanted.size() == 1u && wanted[0] >= 'a' && wanted[0] < 'a' + items(screen))
                on(player) = wanted[0] - 'a';
        }
        void go(int to, double now)
        {
            next = to;
            upAt = now + 100.0 + loads.upTo(slowest);
        }
        void frame(double now)
        {
            if (screen == kPlaying && next < 0 && (played += now - frameAt) >= song)
                go(kResults, now);
            frameAt = now;
            if (next < 0 || now < upAt)
                return;
            played = 0.0;
            screen = next;
            next = -1;
            ready[0] = ready[1] = false;
            // A list opens where this PC last left it, or anywhere.
            if (loads.oneIn100(30u))
                on(static_cast<int>(loads.next() % 2u)) = static_cast<int>(loads.next() % static_cast<uint32_t>(items(screen)));
        }
        bool taking(double now) const { return next < 0 && now >= flashes; }
        void pad(int player, uint16_t held, double now)
        {
            const uint16_t down = static_cast<uint16_t>(held & ~was[player]);
            was[player] = held;
            for (const uint16_t button : {kUp, kDown, kGreen, kRed, kStart})
                if ((down & button) != 0u && taking(now))
                    press(player, button == kStart ? kGreen : button, now);
        }
        void press(int player, uint16_t button, double now)
        {
            const std::string who = "P" + std::to_string(player + 1);
            if (button == kUp || button == kDown)
            {
                if (screen != kPlaying && !(own(screen) && ready[player]))
                    on(player) = (on(player) + (button == kDown ? 1 : items(screen) - 1)) % items(screen);
                return;
            }
            const int item = on(player);
            const auto did = [&](const std::string &what)
            { done.push_back(std::to_string(screen) + " " + what); };
            switch (screen)
            {
            case kMode:
                if (button == kGreen)
                    did("mode " + std::to_string(item)), go(kPart, now);
                break;
            case kPart:
            case kLevel:
                if (button == kGreen && !ready[player])
                    did(who + " takes " + std::to_string(item)), ready[player] = true, flashes = now + 300.0;
                else if (button == kRed && ready[player])
                    did(who + " puts back"), ready[player] = false;
                else if (button == kRed)
                    did(who + " leaves"), go(screen - 1, now);
                if (ready[0] && ready[1])
                    go(screen + 1, now);
                break;
            case kSong:
                if (button == kGreen)
                    did("song " + std::to_string(item)), go(kPlaying, now);
                else if (button == kRed)
                    did("leaves"), go(kLevel, now);
                break;
            case kResults:
                if (button == kGreen)
                    did("done, then " + std::to_string(item)), go(item == 0 ? kPlaying : kMode, now);
                break;
            }
        }
    };

    // One of the PCs: its game, its player, and what net/online.cpp keeps.
    struct Pc
    {
        struct Packet
        {
            uint32_t first, have, taken, refused;
            uint16_t screen;
            bool inSong;
            double sent;
            std::vector<Press> presses;
        };
        int mine; // its player: 0 is P1
        Game game;
        Random hands;
        Link<Packet> out;
        Pressing pressing;
        Pressed pressed;
        Sending<Press> sending;
        Receiving<Press> receiving;
        Answer peer;
        Packet last{};
        Apart apart, menusApart;
        uint16_t holds = 0u, kept = 0u;
        double handsAt = 200.0, sentAt = -1e9, frameAt = 0.0;

        void send(double now)
        {
            Press presses[16];
            const size_t count = sending.copy(presses, 16u);
            const uint32_t taken = sending.next() - sending.first() > count ? presses[count - 1u].after : pressed.taken();
            out.send(now, {sending.first(), receiving.count(), taken, pressed.refused(), screen(),
                           game.screen == Game::kPlaying, now, {presses, presses + count}});
            sentAt = now;
        }
        // The one up, 0 as it changes.
        uint16_t screen() const { return game.next < 0 ? static_cast<uint16_t>(game.screen + 1) : uint16_t(0); }
        void hear(const Packet &packet)
        {
            if (packet.sent > last.sent)
                last = packet;
            sending.acknowledged(packet.have);
            receiving.take(packet.first, packet.presses.data(), packet.presses.size());
            for (; !receiving.empty(); receiving.pop())
                pressed.arrived(receiving.front(), receiving.popped());
            peer.taken = std::max(peer.taken, packet.taken);
            peer.refused = std::max(peer.refused, packet.refused);
        }
        void frame(double now, bool playing)
        {
            game.frame(now);
            peer.apart = apart.by(now, screen(), last.screen) >= kApart;
            const bool song = game.screen == Game::kPlaying;
            if (menusApart.by(now, song ? uint16_t(0) : screen(), last.inSong ? uint16_t(0) : last.screen) >= 4000.0 &&
                game.screen != Game::kMode && game.taking(now))
                game.go(Game::kMode, now);
            if (now >= handsAt)
            {
                constexpr uint16_t kButtons[] = {kUp, kDown, kDown, kGreen, kGreen, kGreen, kRed, kStart};
                holds = holds != 0u || !playing ? 0u : kButtons[hands.next() % std::size(kButtons)];
                handsAt = now + 20.0 + hands.upTo(holds != 0u ? 120.0 : 350.0);
            }
            for (int player = 0; player < 2; ++player)
            {
                const bool p1s = Game::p1s(game.screen);
                const uint16_t screen = static_cast<uint16_t>(game.screen + 1);
                const bool cursor = p1s ? player == 0 : Game::own(game.screen);
                const Menu menu{now, screen, game.next >= 0, game.taking(now), cursor ? game.at(player) : "", cursor};
                uint16_t held = 0u;
                std::string put;
                if (player == mine)
                {
                    held = song ? uint16_t(0) : holds;
                    if (player == 1)
                    {
                        kept = static_cast<uint16_t>((kept | (p1s ? 0xffffu : 0u)) & held);
                        held = static_cast<uint16_t>(held & ~kept);
                    }
                    peer.due = pressed.caughtUp(pressing.asked());
                    peer.after = pressed.taken();
                    if (const auto press = pressing.read(menu, held, p1s == (mine == 0), peer))
                    {
                        sending.push(*press);
                        send(now);
                    }
                    held = pressing.shown();
                    put = pressing.takePut();
                }
                else
                {
                    const uint32_t taken = pressed.taken();
                    held = pressed.holds(menu, pressing, p1s != (mine == 0));
                    put = pressed.takePut();
                    if (pressed.taken() != taken)
                        send(now);
                }
                game.pad(player, held, now);
                if (!put.empty())
                    game.put(player, put);
            }
        }
    };

    // `runs` of them, a song lasting `song` ms; how many came apart.
    int apart(uint32_t runs, double song, double slowestLink, uint32_t mostLost)
    {
        int did = 0, bad = 0;
        for (uint32_t run = 1u; run <= runs; ++run)
        {
            Random random{run * 2654435761u + static_cast<uint32_t>(song)};
            const double least = random.upTo(slowestLink * 0.4), jitter = random.upTo(slowestLink * 0.6);
            const double slowest = random.upTo(1500.0);
            const uint32_t lost = random.next() % (mostLost + 1u);
            std::vector<Pc> pcs;
            for (int i = 0; i < 2; ++i)
            {
                pcs.push_back(Pc{i, Game{{random.next() | 1u}, slowest, song}, {random.next() | 1u},
                                 {least, least + jitter, lost, {random.next() | 1u}, {}}});
                pcs.back().pressing.begin(0u);
                pcs.back().frameAt = random.upTo(16.0);
            }
            const Game &a = pcs[0].game, &b = pcs[1].game;
            // Both let go in the end, and what is still on its way comes.
            const double plays = 60000.0, ends = plays + 5000.0 + song;
            double since = 0.0, longest = 0.0;
            for (double now = 0.0; now < ends; now += 1.0)
            {
                for (int i = 0; i < 2; ++i)
                {
                    Pc &pc = pcs[static_cast<size_t>(i)];
                    for (const Pc::Packet &packet : pcs[static_cast<size_t>(1 - i)].out.arrived(now))
                        pc.hear(packet);
                    if (now >= pc.frameAt)
                    {
                        pc.frame(now, now < plays);
                        pc.frameAt += 14.0 + pc.hands.upTo(5.0);
                    }
                    if (now - pc.sentAt >= (pc.sending.empty() ? 50.0 : 15.0))
                        pc.send(now);
                }
                if (a.screen == b.screen)
                    since = now;
                longest = std::max(longest, now - since);
            }
            did += static_cast<int>(a.done.size());
            if (a.screen == b.screen && a.done == b.done && a.ready[0] == b.ready[0] && a.ready[1] == b.ready[1] &&
                a.cursor[a.screen][0] == b.cursor[b.screen][0] && a.cursor[a.screen][1] == b.cursor[b.screen][1])
                continue;
            ++bad;
            size_t at = 0;
            while (at < a.done.size() && at < b.done.size() && a.done[at] == b.done[at])
                ++at;
            std::cerr << "run " << run << " (" << least << " to " << least + jitter << " ms, " << lost
                      << "% lost, screens up to " << slowest << " ms): apart " << longest << " ms, from press " << at
                      << " of " << a.done.size() << ": " << (at < a.done.size() ? a.done[at] : "nothing")
                      << " on P1's and " << (at < b.done.size() ? b.done[at] : "nothing") << " on P2's, ending on "
                      << a.screen << " and " << b.screen << std::endl;
        }
        std::cout << "orders: " << did << " presses did something, " << bad << " of " << runs << " runs came apart" << std::endl;
        CHECK(did > static_cast<int>(runs) * 20);
        return bad;
    }

    // Who is hosting, as they come, change and go.
    void hosts()
    {
        const Address lan{0x0a00000au, 7777u}, other{0x0b00000au, 7777u}, zeroTier{0x0a0000c0u, 7777u};
        const auto room = [](const char *name, uint32_t session, Address at, Room::State state = Room::kOpen)
        { return Room{0, name, state, session, at}; };
        Rooms rooms;
        rooms.heard(0.0, room("Ana", 7u, lan));
        rooms.heard(100.0, room("Bruno", 8u, other));
        CHECK(rooms.all().size() == 2u);
        const int ana = rooms.all()[0].number, bruno = rooms.all()[1].number;
        CHECK(ana > 0 && bruno > 0 && ana != bruno);
        // One keeps its place and number as what it says changes.
        rooms.heard(500.0, room("Aninha", 7u, lan, Room::kTaken));
        CHECK(rooms.all().size() == 2u && rooms.all()[0].name == "Aninha" && rooms.all()[0].number == ana);
        CHECK(rooms.find(ana)->state == Room::kTaken && rooms.find(bruno)->name == "Bruno");
        // By a second network it is the same one, reached by the first until
        // that goes quiet.
        rooms.heard(600.0, room("Aninha", 7u, zeroTier));
        CHECK(rooms.all().size() == 2u && rooms.find(ana)->at == lan);
        rooms.heard(2600.0, room("Aninha", 7u, zeroTier));
        CHECK(rooms.all().size() == 2u && rooms.find(ana)->at == zeroTier);
        // Bruno, last heard of at 100, is gone; and back as a new one.
        rooms.pass(3000.0);
        CHECK(rooms.find(bruno));
        rooms.pass(3100.0);
        CHECK(!rooms.find(bruno) && rooms.all().size() == 1u && rooms.find(ana));
        rooms.heard(3200.0, room("Bruno", 8u, other));
        CHECK(rooms.all().size() == 2u && rooms.all()[1].number != bruno && rooms.all()[1].number != ana);
        rooms.clear();
        CHECK(rooms.all().empty() && !rooms.find(ana));
    }

    // A nick as the keyboard types it, and as it is kept.
    void nicks()
    {
        using namespace gh2::nick;
        CHECK(typedBy('a', false) == 'A' && typedBy('z', true) == 'Z');
        CHECK(typedBy('0', false) == '0' && typedBy('9', false) == '9');
        CHECK(typedBy('1', false) == '1' && typedBy('1', true) == '!');
        CHECK(typedBy(' ', false) == ' ' && typedBy('.', false) == '.' && typedBy('\'', false) == '\'');
        // The number pad's 1, 9, 0 and Enter.
        CHECK(typedBy(0x40000059u, false) == '1' && typedBy(0x40000061u, false) == '9');
        CHECK(typedBy(0x40000062u, false) == '0' && typedBy(0x40000058u, false) == kEnds);
        // ç, á, ã, é, õ, ü and ñ; and æ, ÷, a slash and F1, which are none.
        CHECK(typedBy(0xe7u, false) == 'C' && typedBy(0xe1u, false) == 'A' && typedBy(0xe3u, false) == 'A');
        CHECK(typedBy(0xe9u, false) == 'E' && typedBy(0xf5u, false) == 'O' && typedBy(0xfcu, false) == 'U');
        CHECK(typedBy(0xf1u, false) == 'N' && typedBy(0xffu, false) == 'Y');
        CHECK(typedBy(0xe6u, false) == kNothing && typedBy(0xf7u, false) == kNothing);
        CHECK(typedBy('/', false) == kNothing && typedBy(0x4000003au, false) == kNothing);
        // Held down: a letter and Backspace go on, Enter and Esc do not.
        CHECK(typedBy('a', false, true) == 'A' && typedBy('\b', false, true) == kRubsOut);
        CHECK(typedBy('\r', false) == kEnds && typedBy('\r', false, true) == kNothing);
        CHECK(typedBy(0x1bu, false) == kLeaves && typedBy(0x1bu, false, true) == kNothing);

        CHECK(typedOnto("", "ANA") == "ANA" && typedOnto("ANA", "\b\bB") == "AB");
        CHECK(typedOnto("", "\b") == "" && typedOnto("AB", "\b\b\bC") == "C");
        // A letter at a time, a space among them, which the sheet's text has
        // not till there is a letter after it.
        CHECK(typedOnto(onSheet("ANA", 3u), " ") == "ANA " && typedOnto(onSheet("ANA", 4u), "L") == "ANA L");
        CHECK(typedOnto(onSheet("ANA", 4u), "\b") == "ANA" && onSheet("", 1u) == " " && onSheet("", 0u).empty());
        // No more than there is room for, and room again once some is rubbed out.
        const std::string full(kLongest, 'A');
        CHECK(typedOnto(full, "B") == full && typedOnto(full, "\bB") == full.substr(1) + "B");

        CHECK(tidy("  ANA   LU ") == "ANA LU" && tidy("ANA") == "ANA");
        CHECK(tidy("   ").empty() && tidy("").empty());
    }

    void orders()
    {
        CHECK(apart(60u, 0.0, 200.0, 24u) == 0);
        CHECK(apart(20u, 0.0, 700.0, 40u) == 0);
        CHECK(apart(60u, 4000.0, 200.0, 24u) == 0);
    }
}

int main()
{
    streams();
    clocks();
    startLines();
    delays();
    leads();
    presses();
    missing();
    cursors();
    hosts();
    nicks();
    orders();
    if (s_failed == 0)
        std::cout << "online: all passed" << std::endl;
    return s_failed == 0 ? 0 : 1;
}
