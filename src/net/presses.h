#pragma once

// A player in the other PC's menus. What the game takes from them here, a
// press at a time with the screen it was made on, is given to the game there
// on that same screen: one made as this PC's results came up waits for that
// PC's to, and one the game ignored here, made as a screen changed, never
// gets there. With each goes what was under their cursor, for it may be
// somewhere else there: a list opens where that PC last left it, and one
// held down runs at that PC's own pace.
//
// Both PCs take the two players' in the same order too. With one player
// backing out as the other goes on, the PC that had the second first would
// go on and the other would not. So a press that may leave the screen is
// asked of the other PC: that one's game takes it first, and this one's once
// it says so. Which player asks is the screen's (ui/online_menus.h): P1
// where P1 alone chooses, so the PCs go on together or not at all; P2
// elsewhere, so P1's game has both players' as they come to it, and P2's in
// the order that one had them. With the two PCs on different screens for a
// while, as when one takes far longer to load, neither waits for the other.
// And a press on what the other PC has not, a song, waits for as long as it
// takes that PC to get it (ui/online_songs.h), or is refused.
//
// No socket and no game in it, so tests can run it (tests/online_test.cpp).

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>

namespace gh2::net
{
    // All a player holds from here on, in libpad's bits as a guitar has them
    // (host/input.h), and the screen it was on.
    struct Press
    {
        uint16_t buttons = 0u, screen = 0u;
        // How many of the other player's their own game had taken by then.
        uint32_t after = 0u;
        // What was under their cursor as they pressed; or with nothing new
        // pressed, what is now. By a name both PCs know it by
        // (ui/online_menus.h), null-padded; "" for nothing said.
        char at[56] = {};
    };
    static_assert(sizeof(Press) == 64u);

    // What moves a cursor: up, right, down and left, of libpad's bits. The
    // rest may leave the screen, or change what is chosen on it.
    constexpr uint16_t kSteps = 0x00f0u;

    // No press, where one is told by how many went before it.
    constexpr uint32_t kNoPress = 0xffffffffu;

    // A screen by its name, never 0.
    uint16_t screenId(const std::string &name);

    // The menu up as the game reads a player's pad.
    struct Menu
    {
        double now = 0.0;      // ms
        uint16_t screen = 0u;  // screenId's
        bool changing = false; // to another, or to itself again
        bool taking = true;    // presses, or ignoring them, as while it changes
        std::string at;        // under the player's cursor,
        bool theirs = false;   // which no other player moves; "" with none
        bool getting = false;  // Pressed::picks, for this PC to have it too
    };

    // How long the two PCs have been on different screens, each telling the
    // other which it is on, 0 as one changes or loads.
    class Apart
    {
    public:
        double by(double now, uint16_t here, uint16_t there)
        {
            if (here == 0u || there == 0u || here == there)
                m_since = now;
            return now - m_since;
        }

    private:
        double m_since = 0.0;
    };
    // Past this, ms, neither waits for the other: longer than one takes to
    // hear where the other went.
    constexpr double kApart = 1000.0;

    // A player's cursor on this PC, to be where they pressed.
    class Cursor
    {
    public:
        // Whether it is on `wanted`; if not, it is to be put there.
        bool on(const Menu &menu, const std::string &wanted);
        // What to put under it now, before the game's next read; "" for
        // nothing. Told once.
        std::string takePut() { return std::exchange(m_put, {}); }

    private:
        std::string m_put;
        double m_since = -1e9;
    };

    // What the other PC says of this PC's player's (Pressed): how many it has
    // taken, and the last it refused, counted from 1. And whether its own
    // player's that it took before the one asked are taken here; whether it
    // is elsewhere, so there is nothing to wait for; how many of its
    // player's are taken here; and whether it is still getting what the one
    // asked picks, however long that is.
    struct Answer
    {
        uint32_t taken = 0u, refused = 0u;
        bool due = true;
        bool apart = false;
        uint32_t after = 0u;
        bool getting = false;
    };

    // This PC's player's, as the game reads them.
    class Pressing
    {
    public:
        // From here on, `sent` having gone before. What is already held is
        // no press until let go.
        void begin(uint32_t sent)
        {
            *this = Pressing();
            m_next = sent;
        }
        // The player holds `buttons`; one who `asks` has what may leave the
        // screen taken there first. What to send, if anything: each change
        // in what is held, and where their cursor is after a press or when it
        // moved.
        std::optional<Press> read(const Menu &menu, uint16_t buttons, bool asks = false, const Answer &answer = {});
        // What the game is to read them holding, as of that: not what waits
        // for its answer, nor anything pressed meanwhile.
        uint16_t shown() const { return m_shown; }
        // The one that waits, by how many went before it; and how many have
        // gone.
        uint32_t asked() const { return m_asked != 0u ? m_askedAt : kNoPress; }
        const std::string &askedWhat() const { return m_askedWhat; } // under the cursor then
        uint32_t sent() const { return m_next; }
        std::string takePut() { return m_cursor.takePut(); }

    private:
        // The one that waited, once the game here is to read it; 0 if not.
        uint16_t settle(const Menu &menu, const Answer &answer);

        uint32_t m_next = 0u; // how many have gone
        uint16_t m_was = 0xffffu;
        uint16_t m_ignored = 0xffffu; // held, and not taken when pressed
        uint16_t m_sent = 0u;
        uint16_t m_on = 0u; // the screen of the cursor last sent, 0 since a press
        std::string m_at;   // and what was under it
        uint16_t m_shown = 0u;
        uint16_t m_quiet = 0u; // held, and never to be shown
        // The one that waits: its buttons, 0 for none, and where it was
        // made.
        uint16_t m_asked = 0u, m_askedOn = 0u;
        uint32_t m_askedAt = 0u;
        std::string m_askedWhat;
        double m_askedSince = 0.0, m_answeredSince = 0.0;
        Cursor m_cursor;
    };

    // The peer's player's, as they arrive.
    class Pressed
    {
    public:
        // From here on, `came` having come before.
        void begin(uint32_t came)
        {
            *this = Pressed();
            m_taken = came;
        }
        // The one that came after `index` others.
        void arrived(const Press &press, uint32_t index) { m_waiting.push_back({press, index}); }
        // What they hold here, asked each time the game reads it. Each press
        // lasts long enough for the game to read, and waits for their cursor
        // to be where they pressed it, and for this PC's player's own that
        // came first: `mine`. One of a player who `asks` is refused if they
        // made it before they had this PC's that left its screen.
        uint16_t holds(const Menu &menu, const Pressing &mine, bool asks);
        std::string takePut() { return m_cursor.takePut(); }
        // How many have been taken, and the last that was refused, counted
        // from 1: one for a screen that never came here, or its player was
        // past, or on what this PC has not.
        uint32_t taken() const { return m_taken; }
        uint32_t refused() const { return m_refused; }
        // What the press that waits picks, once it has waited for the cursor
        // here to be on it, "" with no such; and that press refused, when it
        // is next asked what they hold.
        std::string picks() const { return !m_waiting.empty() && m_waiting.front().index == m_picksAt ? m_picks : ""; }
        void refuse()
        {
            if (!picks().empty())
                m_never = m_picksAt;
        }
        // Whether all have been that this PC's player's press `index` comes
        // after.
        bool caughtUp(uint32_t index) const { return m_waiting.empty() || m_waiting.front().press.after > index; }

    private:
        struct Waiting
        {
            Press press;
            uint32_t index = 0u;
        };
        void hold(double now, uint16_t buttons);
        // Whether the game has had time to act on what they hold.
        bool acted(double now) const;

        std::deque<Waiting> m_waiting;
        uint32_t m_taken = 0u, m_refused = 0u;
        uint32_t m_front = kNoPress;               // which waits first,
        double m_frontSince = 0.0;                 // and since when, screens' changes left out
        uint16_t m_up = 0u;                        // the screen up here, 0 as one changes,
        uint32_t m_sentBefore = 0u;                // and how many this PC's player had sent by then
        uint16_t m_holds = 0u;
        uint16_t m_missed = 0u; // held there, and never pressed here, or let go already
        double m_since = -1e9;  // when it came to hold them
        int m_reads = 0;        // and how many times asked since
        uint16_t m_on = 0u;     // where their cursor is there: the screen,
        std::string m_at;       // and what is under it, "" while not told
        std::string m_picks;           // picks(), and the press it is of
        uint32_t m_picksAt = kNoPress;
        uint32_t m_never = kNoPress; // refuse()'s
        Cursor m_cursor;
    };
}
