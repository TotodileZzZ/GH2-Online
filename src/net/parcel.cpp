#include "net/parcel.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>

namespace gh2::net
{
    namespace
    {
        // How often the sender is told: at so many new blocks, or this long
        // after one came, ms; and this often with nothing new.
        constexpr uint32_t kTellBlocks = 8u;
        constexpr double kTellMs = 4.0, kTellAgainMs = 40.0;

        // How many may be on the way at once: at first, at the least and at
        // the most, which is all the map can tell of.
        constexpr double kFirst = 16.0, kLeast = 8.0, kMost = kMapBlocks;
        // They go this much faster than so many each time there and back.
        constexpr double kAhead = 1.25;
        // One is lost once this many sent after it have come, the last of
        // them sent this much later, ms, and so many times what each trip
        // sways by: some only take longer than others.
        constexpr uint32_t kPassed = 8u;
        constexpr double kPassedMs = 2.0, kSways = 4.0;
        // This many lost, and more than this of each round, and the link has
        // too many; a poor one loses fewer than that whatever it has.
        constexpr uint32_t kFewLost = 4u;
        constexpr double kManyLost = 0.1;
        // They may wait in line for this long, ms, past which no more are
        // sent at once than are, and fewer past the second.
        constexpr double kLine = 50.0, kLongLine = 100.0;
        // With none heard of for this many times there and back, and this
        // long, all on the way are lost.
        constexpr double kQuietTrips = 4.0, kQuietMs = 250.0, kLongestQuiet = 2000.0;

        size_t blocksIn(size_t bytes) { return (bytes + kBlockBytes - 1u) / kBlockBytes; }
        size_t sizeOf(size_t index, size_t bytes) { return std::min(kBlockBytes, bytes - index * kBlockBytes); }
        double share(uint32_t count, size_t of) { return of != 0u ? static_cast<double>(count) / static_cast<double>(of) : 0.0; }
    }

    void ParcelIn::take(double now, const Block &block, const char *data, size_t size)
    {
        if (!begun())
        {
            if (block.bytes == 0u || block.bytes > kMostParcel)
                return;
            m_size = block.bytes;
            m_bytes = std::make_unique_for_overwrite<char[]>(m_size);
            m_come.assign(blocksIn(m_size), false);
        }
        if (block.bytes != m_size || block.index >= m_come.size() || size != sizeOf(block.index, m_size))
            return;
        if (block.serial + 1u > m_serial)
        {
            m_serial = block.serial + 1u;
            m_sent = block.sent;
            m_at = now;
        }
        ++m_untold;
        if (m_come[block.index])
            return;
        m_come[block.index] = true;
        ++m_count;
        std::memcpy(m_bytes.get() + block.index * kBlockBytes, data, size);
        while (m_have < m_come.size() && m_come[m_have])
            ++m_have;
    }

    bool ParcelIn::due(double now) const
    {
        const double since = now - m_toldAt;
        return m_untold >= kTellBlocks || (m_untold != 0u && since >= kTellMs) || since >= kTellAgainMs;
    }

    Came ParcelIn::tell(double now)
    {
        Came came;
        came.have = m_have;
        came.serial = m_serial;
        came.sent = m_sent;
        came.held = m_serial != 0u ? now - m_at : 0.0;
        for (uint32_t n = 0u; n < kMapBlocks && m_have + n < m_come.size(); ++n)
            if (m_come[m_have + n])
                came.map[n / 8u] = static_cast<uint8_t>(came.map[n / 8u] | (1u << (n % 8u)));
        m_untold = 0u;
        m_toldAt = now;
        return came;
    }

    double ParcelIn::part() const { return share(m_count, m_come.size()); }

    ParcelOut::ParcelOut(std::string bytes)
        : m_bytes(std::move(bytes)), m_come(blocksIn(m_bytes.size()), false), m_window(kFirst), m_credit(kFirst)
    {
    }

    double ParcelOut::part() const { return share(m_count, m_come.size()); }

    std::string_view ParcelOut::of(const Block &block) const
    {
        return std::string_view(m_bytes).substr(block.index * kBlockBytes, sizeOf(block.index, m_bytes.size()));
    }

    void ParcelOut::hear(double now, const Came &came)
    {
        // Off the wire: no more than there is.
        if (came.have > m_come.size() || came.serial > m_serial)
            return;
        const auto has = [&](uint32_t index)
        {
            if (m_come[index])
                return;
            m_come[index] = true;
            ++m_count;
            ++m_got;
        };
        for (uint32_t i = m_have; i < came.have; ++i)
            has(i);
        for (uint32_t n = 0u; n < kMapBlocks && came.have + n < m_come.size(); ++n)
            if ((came.map[n / 8u] >> (n % 8u) & 1u) != 0u)
                has(came.have + n);
        while (m_have < m_come.size() && m_come[m_have])
            ++m_have;
        if (came.serial > m_newest)
        {
            m_newest = came.serial;
            m_movedAt = now;
            m_quiet = 0;
            const double trip = std::max(0.0, now - came.sent - came.held);
            m_base = m_base < 0.0 ? trip : std::min(m_base, trip);
            m_sway += (std::abs(m_trip == 0.0 ? 0.0 : trip - m_trip) - m_sway) / 8.0;
            m_trip = m_trip == 0.0 ? trip : m_trip + (trip - m_trip) / 4.0;
        }
        const double late = kPassedMs + kSways * m_sway;
        std::erase_if(m_flying,
                      [&](const Flying &f)
                      {
                          if (m_come[f.index])
                              return true;
                          if (f.serial + 1u + kPassed > m_newest || came.sent - f.sent < late)
                              return false;
                          m_again.push_back(f.index);
                          ++m_lost;
                          return true;
                      });
        if (m_newest > m_roundEnd)
            round();
    }

    // What one time there and back says of how many the link takes.
    void ParcelOut::round()
    {
        const bool many = m_lost >= kFewLost && m_lost > kManyLost * (m_lost + m_got);
        const double line = m_trip - m_base;
        if (many || line > kLine)
            m_opening = false;
        const double by = many               ? 0.7
                          : line > kLongLine ? 0.8
                          : line > kLine     ? 1.0
                          : !m_full          ? 1.0
                          : m_opening        ? 2.0
                                             : 1.1;
        m_window = std::clamp(m_window * by, kLeast, kMost);
        m_roundEnd = m_serial;
        m_got = m_lost = 0u;
        m_full = false;
    }

    std::optional<Block> ParcelOut::next(double now)
    {
        const double quiet = std::min(std::max(kQuietTrips * m_trip, kQuietMs) * (1 << m_quiet), kLongestQuiet);
        if (!m_flying.empty() && now - m_movedAt >= quiet)
        {
            for (const Flying &f : m_flying)
                m_again.push_back(f.index);
            m_flying.clear();
            m_window = std::max(kLeast, m_window / 2.0);
            m_opening = false;
            m_roundEnd = m_serial;
            m_got = m_lost = 0u;
            m_quiet = std::min(m_quiet + 1, 3);
        }
        if (m_creditAt >= 0.0)
            m_credit = std::min(m_credit + (now - m_creditAt) * kAhead * m_window / std::max(m_trip, 1.0), m_window);
        m_creditAt = now;
        if (static_cast<double>(m_flying.size()) >= m_window)
        {
            m_full = true;
            return std::nullopt;
        }
        if (m_credit < 1.0)
            return std::nullopt;
        while (!m_again.empty() && m_come[m_again.front()])
            m_again.pop_front();
        uint32_t index = 0u;
        if (!m_again.empty())
        {
            index = m_again.front();
            m_again.pop_front();
        }
        else
        {
            while (m_next < m_come.size() && m_come[m_next])
                ++m_next;
            if (m_next >= m_come.size() || m_next >= m_have + kMapBlocks)
                return std::nullopt;
            index = m_next++;
        }
        if (m_flying.empty())
            m_movedAt = now;
        m_flying.push_back({m_serial, index, now});
        m_credit -= 1.0;
        return Block{static_cast<uint32_t>(m_bytes.size()), index, m_serial++, 0u, now};
    }

    void ParcelOut::unsent()
    {
        if (m_flying.empty())
            return;
        m_again.push_front(m_flying.back().index);
        m_flying.pop_back();
        m_credit += 1.0;
    }
}
