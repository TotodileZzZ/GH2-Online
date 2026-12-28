#pragma once

// What two online PCs work out between them, with no socket and no game in
// it, so tests can run it (tests/online_test.cpp): a stream that arrives
// whole and in order over a link that loses, repeats and reorders datagrams;
// how far the other PC's clock is from this one's; one moment for a song to
// start on both; how far behind the other player is replayed; and which of
// the two has led for how long.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace gh2::net
{
    // One way of a stream, as it leaves. Every packet repeats all the peer
    // has not said it has, as many as fit, so a lost one costs only the wait
    // for the next.
    template <typename T>
    class Sending
    {
    public:
        void clear()
        {
            m_waiting.clear();
            m_first = 0u;
        }
        void push(const T &item) { m_waiting.push_back(item); }
        // The peer has this many, from the stream's start.
        void acknowledged(uint32_t count)
        {
            for (; m_first < count && !m_waiting.empty(); ++m_first)
                m_waiting.pop_front();
        }
        // What the peer has not said it has is of no use to it any more: as
        // many still go, to keep the count, with nothing in them.
        void blank() { std::fill(m_waiting.begin(), m_waiting.end(), T{}); }
        // How many have been pushed, from the stream's start.
        uint32_t next() const { return m_first + static_cast<uint32_t>(m_waiting.size()); }
        // The next packet's: how many came before its first, and its items.
        uint32_t first() const { return m_first; }
        size_t copy(T *out, size_t most) const
        {
            const size_t count = std::min(most, m_waiting.size());
            std::copy_n(m_waiting.begin(), count, out);
            return count;
        }
        bool empty() const { return m_waiting.empty(); }

    private:
        std::deque<T> m_waiting; // not yet acknowledged
        uint32_t m_first = 0u;   // how many were
    };

    // And as it arrives: each item once, in the order it was pushed.
    template <typename T>
    class Receiving
    {
    public:
        void clear()
        {
            m_items.clear();
            m_count = 0u;
        }
        // A packet's items, `first` of them having come before.
        void take(uint32_t first, const T *items, size_t count)
        {
            for (size_t i = 0; i < count; ++i)
                if (first + static_cast<uint32_t>(i) == m_count)
                {
                    m_items.push_back(items[i]);
                    ++m_count;
                }
        }
        // How many have arrived from the start, which acknowledges them; and
        // how many came before the front one.
        uint32_t count() const { return m_count; }
        uint32_t popped() const { return m_count - static_cast<uint32_t>(m_items.size()); }
        bool empty() const { return m_items.empty(); }
        const T &front() const { return m_items.front(); }
        void pop() { m_items.pop_front(); }

    private:
        std::deque<T> m_items; // not yet popped
        uint32_t m_count = 0u;
    };

    // One thing that happened to a player in a song, in the order it did
    // (gameplay/online/online_song.cpp says what each type holds).
    struct Record
    {
        uint8_t type = 0u, a = 0u, b = 0u, c = 0u;
        float x = 0.0f, y = 0.0f;
    };
    static_assert(sizeof(Record) == 12u);

    // The peer's clock against this PC's, as NTP has it: of the last answers,
    // the one quickest there and back tells best.
    class PeerClock
    {
    public:
        void clear() { m_count = m_next = 0u; }
        // The peer's answer, here at `now`, to what this PC said at `sent`:
        // it had it for `held` ms and answered at `peer` on its own clock.
        void answer(double now, double sent, double held, double peer);
        // Enough answers for the best of them to be a good one.
        bool known() const { return m_count >= 8u; }
        double ahead() const { return best().ahead; }    // the peer's less this PC's, ms
        double roundTrip() const { return best().trip; } // ms

    private:
        struct Answer
        {
            double trip = 0.0, ahead = 0.0;
        };
        Answer best() const;

        std::array<Answer, 64> m_answers{};
        size_t m_next = 0u, m_count = 0u;
    };

    // A song's start line. Each PC waits at it until both do; then one of the
    // two, its host, names a moment a little ahead, on its own clock, for both
    // to go. A song started over is a new one: each PC counts its own, and
    // what is said of one pair never passes for another's.
    class StartLine
    {
    public:
        enum Where : uint16_t
        {
            kAway,   // not at its line yet, or off it with the other
            kLoaded, // the song is loaded, and the line next
            kAtLine, // waiting there
            kLeft,   // off it alone
        };
        // What each PC tells the other, over and over.
        struct Word
        {
            uint16_t song = 0u; // which of its songs it is on, 0 before the first
            uint16_t where = kAway;
            uint16_t host = 0u, client = 0u; // the pair told to go, 0 for none
            double at = 0.0;                 // when, on the host's clock
        };

        void begin(bool host) // a new peer
        {
            *this = StartLine();
            m_host = host;
        }
        void loaded() { m_where = kLoaded; } // another song is, of the peer's as well
        void next();                         // another song, or this one over again
        void wait() { m_where = kAtLine; }   // at the line
        void leave() { m_where = kLeft; }    // off it without the peer
        void over() { m_where = kAway; }     // the song is, or was left
        bool waiting() const { return m_where == kAtLine; }
        bool left() const { return m_where == kLeft; }
        void hear(const Word &peer)
        {
            m_peer = peer;
            agree();
        }
        Word word() const { return {m_song, m_where, m_pair.host, m_pair.client, m_pair.at}; }
        // The moment to go on this PC's clock, once it is agreed.
        std::optional<double> go(double now, const PeerClock &clock);
        // Off it then: this song is played with the peer's.
        void went()
        {
            m_where = kAway;
            m_together = true;
        }
        bool together() const { return m_together; }
        // The peer's song is loaded, whatever it has done with it since.
        bool peerLoaded() const { return m_peer.where != kAway; }
        // The peer went off its line alone, so waiting for it is no use.
        bool peerLeft() const { return m_peer.where == kLeft; }
        uint16_t song() const { return m_song; }
        uint16_t peerSong() const { return !m_agreed ? 0u : m_host ? m_pair.client : m_pair.host; }
        uint16_t peerIsOn() const { return m_peer.song; }

    private:
        void agree();

        bool m_host = false, m_agreed = false, m_together = false;
        Where m_where = kAway;
        uint16_t m_song = 0u;
        Word m_peer;
        Word m_pair; // `host`, `client` and `at` alone
    };

    // How far behind this PC's song the other player is replayed. What they
    // played gets here late, by the link and by however far their song runs
    // behind this one; the delay stays just past the worst of the last few
    // seconds, growing quickly as the link gets worse and shrinking too
    // slowly to see.
    class Delay
    {
    public:
        void begin(float ms);
        // A frame `frame` ms long: the song at `now` here, and the newest of
        // the peer's to have arrived played at `newest`.
        void step(float now, float newest, float frame);
        float ms() const { return m_ms; }
        // The time to draw the other player's highway at: evenly behind this
        // one, but never far past the last thing replayed, nor back.
        float shown(float now, std::optional<float> replayed);

    private:
        float m_ms = 0.0f;
        float m_worst[2] = {}; // this window's, and the last one's
        float m_window = 0.0f;
        bool m_heard = false;
        std::optional<float> m_shown;
    };

    // How long each of a song's two players has led it. One's score is known
    // here sooner than the other's, so each frame's waits until both have got
    // past it, and the two are held against each other by the song's time.
    class Lead
    {
    public:
        // A player's (0 or 1) at a frame of theirs, `ms` into the song.
        void frame(int player, float ms, int32_t points);
        // No more of the other's to wait for.
        void alone();
        float seconds(int player) const { return static_cast<float>(m_ledMs[static_cast<size_t>(player)] / 1000.0); }

    private:
        struct Frame
        {
            float ms;
            int32_t points;
        };
        void settle();

        std::array<std::deque<Frame>, 2> m_frames; // waiting
        std::array<int32_t, 2> m_points{};         // as of the last settled
        std::array<double, 2> m_ledMs{};
        float m_ms = 0.0f; // and its time
        bool m_alone = false;
    };
}
