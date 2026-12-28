#pragma once

// A song's files, from the PC that has them to the one that has not, a block
// at a time beside everything else the two say (net/online.h). The one to
// have them tells, again and again, which blocks have come. The other sends
// what has not, and once more what was lost on the way, as many at once as
// the link takes: twice as many each time there and back until they wait in
// line or go missing, then a few more at a time while none do, and fewer
// when they wait long. The line stays short, so what the menus say beside
// them still gets through.
//
// No socket in it, so tests can run it (tests/parcel_test.cpp).

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gh2::net
{
    // What a block holds, but for the last: with its heads, a datagram that
    // crosses any link whole (net/online.cpp's kPacket).
    constexpr size_t kBlockBytes = 1152u;
    // The most in one parcel, all its blocks together.
    constexpr uint32_t kMostParcel = 400u << 20;

    // What goes before a block's bytes.
    struct Block
    {
        uint32_t bytes = 0u; // the whole parcel's
        uint32_t index = 0u;
        uint32_t serial = 0u; // how many went before it, one sent twice counted twice
        uint32_t spare = 0u;
        double sent = 0.0; // when, ms, by its sender's clock
    };
    static_assert(sizeof(Block) == 24u);

    // Which have come, said by the one they are for.
    struct Came
    {
        uint32_t have = 0u;   // every one before this,
        uint32_t serial = 0u; // the newest's serial, counted from 1: 0 for none yet,
        double sent = 0.0;    // its Block::sent, back to the sender,
        double held = 0.0;    // how long ago it came, ms,
        std::array<uint8_t, 128> map{}; // and a bit each for those from `have` on
    };
    constexpr uint32_t kMapBlocks = 128u * 8u;
    static_assert(sizeof(Came) == 152u);

    // The parcel where it is going.
    class ParcelIn
    {
    public:
        // A block, with its bytes. One that is no part of this is let go.
        void take(double now, const Block &block, const char *data, size_t size);
        // Whether the sender is to be told now what has come: often as they
        // come, now and then while none does.
        bool due(double now) const;
        Came tell(double now);
        // Whether anything has come, how much of it from 0 to 1, and all.
        bool begun() const { return m_size != 0u; }
        double part() const;
        bool whole() const { return begun() && m_have == m_come.size(); }
        std::string_view bytes() const { return {m_bytes.get(), m_size}; }

    private:
        std::unique_ptr<char[]> m_bytes;
        size_t m_size = 0u;
        std::vector<bool> m_come; // each block, whether it has
        uint32_t m_count = 0u;    // how many have,
        uint32_t m_have = 0u;     // and the first that has not
        uint32_t m_serial = 0u;   // Came's, of the newest,
        double m_sent = 0.0, m_at = 0.0;
        uint32_t m_untold = 0u; // how many came since the sender was told,
        double m_toldAt = -1e9; // and when that was
    };

    // The parcel where it is from.
    class ParcelOut
    {
    public:
        explicit ParcelOut(std::string bytes);
        void hear(double now, const Came &came);
        // The next block to go now, and its bytes; none while the link has
        // as many as it takes, or none is left.
        std::optional<Block> next(double now);
        std::string_view of(const Block &block) const;
        // The one next() gave last could not be sent.
        void unsent();
        // How much has come there, from 0 to 1, and whether it all has.
        double part() const;
        bool whole() const { return m_have == m_come.size(); }

    private:
        void round();

        std::string m_bytes;
        std::vector<bool> m_come; // each block, whether it has come there
        uint32_t m_count = 0u;    // how many have,
        uint32_t m_have = 0u;     // the first that has not,
        uint32_t m_next = 0u;     // and the first never sent
        std::deque<uint32_t> m_again; // lost on the way
        struct Flying
        {
            uint32_t serial, index;
            double sent;
        };
        std::deque<Flying> m_flying; // sent, and not known to have come or been lost
        uint32_t m_serial = 0u;      // how many have been sent,
        uint32_t m_newest = 0u;      // and the newest of them to come, counted from 1
        double m_base = -1.0;        // the quickest one has been there and back, ms,
        double m_trip = 0.0;         // and how long they take now,
        double m_sway = 0.0;         // give or take
        // How many may be flying at once, and how many may go now, so that
        // they go evenly and not all together.
        double m_window, m_credit;
        double m_creditAt = -1.0;
        bool m_opening = true; // twice as many each time
        // One time there and back: up to which serial, and what came of it.
        uint32_t m_roundEnd = 0u, m_got = 0u, m_lost = 0u;
        bool m_full = false; // as many flew as may
        double m_movedAt = 0.0; // when the newest came, or the first went,
        int m_quiet = 0;        // and how many times over it has been too long since
    };
}
