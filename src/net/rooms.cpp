#include "net/rooms.h"

#include <algorithm>
#include <cstddef>

namespace gh2::net
{
    namespace
    {
        // Asked twice a second (net/online.cpp), so this is a few answers
        // lost on the way.
        constexpr double kGoneMs = 3000.0, kOtherWayMs = 1500.0;
    }

    void Rooms::heard(double now, Room room)
    {
        const auto same = std::find_if(m_all.begin(), m_all.end(), [&](const Room &r) { return r.session == room.session; });
        if (same == m_all.end())
        {
            room.number = ++m_last;
            m_all.push_back(std::move(room));
            m_heard.push_back(now);
            return;
        }
        double &heard = m_heard[static_cast<size_t>(same - m_all.begin())];
        if (room.at != same->at && now - heard < kOtherWayMs)
            return;
        room.number = same->number;
        *same = std::move(room);
        heard = now;
    }

    void Rooms::pass(double now)
    {
        for (size_t i = m_all.size(); i-- > 0u;)
            if (now - m_heard[i] >= kGoneMs)
            {
                m_all.erase(m_all.begin() + static_cast<std::ptrdiff_t>(i));
                m_heard.erase(m_heard.begin() + static_cast<std::ptrdiff_t>(i));
            }
    }

    void Rooms::clear()
    {
        m_all.clear();
        m_heard.clear();
    }

    const Room *Rooms::find(int number) const
    {
        const auto at = std::find_if(m_all.begin(), m_all.end(), [&](const Room &r) { return r.number == number; });
        return at != m_all.end() ? &*at : nullptr;
    }
}
