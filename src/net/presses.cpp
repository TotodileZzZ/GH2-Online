#include "net/presses.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace gh2::net
{
    namespace
    {
        // How long the peer's player holds each thing, at the least, for the
        // game to read it and act on it: it does each frame, however long
        // those are.
        constexpr double kReadMs = 40.0;
        constexpr int kReads = 3;
        // How long a press waits for its screen, and for the cursor on it,
        // not counting while a screen changes. The two PCs load at their own
        // pace, but past this they are not on the same way.
        constexpr double kScreenMs = 5000.0;
        // Green and Start take what the cursor is on. To the rest, and to
        // letting go, it matters less, and this PC may not have what theirs
        // is on: another disc's setlist.
        constexpr uint16_t kPicks = 0x0208u;
        constexpr double kNearMs = 700.0;
        // How long the peer's answer is waited for, at the most, as it loads
        // a screen; and with it in, the cursor here.
        constexpr double kAnswerMs = 30000.0, kAnsweredMs = 1000.0;
        // How often a cursor is put where it should be: it may take a turn of
        // the map or the paper to another game's first.
        constexpr double kPutMs = 100.0;
    }

    uint16_t screenId(const std::string &name)
    {
        uint32_t hash = 2166136261u; // FNV-1a, folded
        for (const char c : name)
            hash = (hash ^ static_cast<uint8_t>(c)) * 16777619u;
        const uint16_t id = static_cast<uint16_t>(hash ^ (hash >> 16));
        return id == 0u ? uint16_t(1) : id;
    }

    bool Cursor::on(const Menu &menu, const std::string &wanted)
    {
        if (wanted.empty() || wanted == menu.at)
            return true;
        if (menu.now - m_since >= kPutMs)
        {
            m_put = wanted;
            m_since = menu.now;
        }
        return false;
    }

    uint16_t Pressing::settle(const Menu &menu, const Answer &answer)
    {
        if (m_asked == 0u || !menu.taking)
            return 0u;
        if (answer.getting)
            m_askedSince = m_answeredSince = menu.now;
        // Something else left the screen first, or it was refused.
        const bool gone = menu.screen != m_askedOn || menu.now - m_askedSince >= kAnswerMs ||
                          (answer.refused == m_askedAt + 1u && !answer.apart);
        if (!gone)
        {
            if (!answer.apart && (answer.taken <= m_askedAt || !answer.due))
            {
                m_answeredSince = menu.now;
                return 0u;
            }
            // The cursor here may have been moved since.
            if (!m_cursor.on(menu, m_askedWhat) && menu.now - m_answeredSince < kAnsweredMs)
                return 0u;
            return std::exchange(m_asked, uint16_t(0));
        }
        m_quiet = static_cast<uint16_t>(m_quiet | std::exchange(m_asked, uint16_t(0)));
        return 0u;
    }

    std::optional<Press> Pressing::read(const Menu &menu, uint16_t buttons, bool asks, const Answer &answer)
    {
        // Now the game reads the one that waited, let go since or not; and
        // anything newer the next time.
        const uint16_t given = settle(menu, answer);
        if (given != 0u)
            buttons &= m_was;
        const bool waits = m_asked != 0u;
        const uint16_t fresh = static_cast<uint16_t>(buttons & ~m_was);
        if (!menu.taking || waits)
            m_ignored = static_cast<uint16_t>(m_ignored | fresh);
        if (waits)
            m_quiet = static_cast<uint16_t>(m_quiet | fresh);
        m_was = buttons;
        m_ignored &= buttons;
        m_quiet &= buttons;

        const uint16_t held = static_cast<uint16_t>(buttons & ~m_ignored);
        const uint16_t pressed = static_cast<uint16_t>(held & ~m_sent);
        if (asks && !answer.apart && (pressed & ~kSteps) != 0u)
        {
            m_asked = pressed;
            m_askedOn = menu.screen;
            m_askedAt = m_next;
            m_askedWhat = menu.at;
            m_askedSince = m_answeredSince = menu.now;
        }
        // While one waits, a cursor stays where it is; what was held
        // before, a list held open, still is.
        m_shown = m_asked != 0u ? static_cast<uint16_t>(m_shown & buttons & ~kSteps)
                                : static_cast<uint16_t>((buttons & ~m_quiet) | given);

        // Nor is it told where a cursor is until the one that waits has done
        // what it does to it.
        const bool changed = held != m_sent;
        const bool moved = m_asked == 0u && given == 0u && menu.theirs && menu.taking && !menu.at.empty() &&
                           (menu.screen != m_on || menu.at != m_at);
        if (!changed && !moved)
            return std::nullopt;
        Press press{held, menu.screen, answer.after};
        // One let go says nothing of the cursor, nor does one too long to
        // tell whole.
        if ((pressed != 0u || !changed) && menu.at.size() < sizeof(press.at))
            menu.at.copy(press.at, menu.at.size());
        if (pressed != 0u)
            m_on = 0u;
        else if (!changed)
        {
            m_on = menu.screen;
            m_at = menu.at;
        }
        m_sent = held;
        ++m_next;
        return press;
    }

    void Pressed::hold(double now, uint16_t buttons)
    {
        if (buttons == m_holds)
            return;
        m_holds = buttons;
        m_since = now;
        m_reads = 0;
    }

    bool Pressed::acted(double now) const
    {
        return now - m_since >= kReadMs && m_reads >= kReads;
    }

    uint16_t Pressed::holds(const Menu &menu, const Pressing &mine, bool asks)
    {
        const double now = menu.now;
        ++m_reads;
        if (m_up != 0u && (menu.changing || menu.screen != m_up))
        {
            m_up = 0u;
            m_sentBefore = mine.sent();
        }
        if (!menu.changing)
            m_up = menu.screen;
        // A strum held steps on by itself. Where a cursor of theirs got to
        // comes along with it, so here it is the one step.
        if (menu.theirs && acted(now) && (m_holds & kSteps) != 0u)
        {
            m_missed = static_cast<uint16_t>(m_missed | (m_holds & kSteps));
            hold(now, static_cast<uint16_t>(m_holds & ~kSteps));
        }
        while (!m_waiting.empty() && acted(now))
        {
            const Waiting next = m_waiting.front();
            // Their game took this PC's player's first, so this one does.
            if (mine.asked() != kNoPress && next.press.after > mine.asked())
                break;
            if (next.index != m_front || !menu.taking || menu.getting)
            {
                m_front = next.index;
                m_frontSince = now;
            }
            m_missed &= next.press.buttons;
            uint16_t held = static_cast<uint16_t>(next.press.buttons & ~m_missed);
            const uint16_t pressed = static_cast<uint16_t>(held & ~m_holds);
            // Off the wire, so not sure to end.
            const std::string was(next.press.at, std::find(std::begin(next.press.at), std::end(next.press.at), '\0'));
            const bool waited = now - m_frontSince >= kScreenMs, near = now - m_frontSince >= kNearMs;
            if (pressed != 0u)
            {
                const bool off = next.press.screen != menu.screen, picks = (pressed & kPicks) != 0u;
                const bool late = (asks && next.press.after < m_sentBefore) || next.index == m_never;
                if (late || off || !menu.taking || (!m_cursor.on(menu, was) && (picks || !near)))
                {
                    // For another screen, and its player has since pressed
                    // something on this one: they are past it.
                    const bool past = off && menu.taking &&
                                      std::any_of(m_waiting.begin(), m_waiting.end(),
                                                  [&](const Waiting &w) { return w.press.screen == menu.screen; });
                    if (!late && !past && !waited)
                    {
                        if (!off && menu.taking && picks)
                        {
                            m_picks = was;
                            m_picksAt = next.index;
                        }
                        break;
                    }
                    m_missed = static_cast<uint16_t>(m_missed | pressed);
                    held = static_cast<uint16_t>(held & ~pressed);
                    m_refused = next.index + 1u;
                }
                m_at.clear();
            }
            else if (!was.empty())
            {
                m_on = next.press.screen;
                m_at = was;
            }
            // A list held open picks as it is let go
            // (ui/dta/shared/picker.dta), once it is on what they left it on.
            else if (menu.theirs && menu.taking && menu.screen == m_on && !m_cursor.on(menu, m_at) && !near)
            {
                break;
            }
            m_waiting.pop_front();
            m_taken = next.index + 1u;
            hold(now, held);
        }
        if (m_waiting.empty() && menu.taking && menu.screen == m_on && menu.theirs)
            m_cursor.on(menu, m_at);
        return m_holds;
    }
}
