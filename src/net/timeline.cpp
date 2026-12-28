#include "net/timeline.h"

namespace gh2::net
{
    namespace
    {
        // How far ahead the host names the moment to go, past the time it
        // takes to say so and hear it was heard.
        constexpr double kNotice = 250.0;

        // Delay's: the least and most it is, and what it keeps past the
        // worst arrival, all ms.
        constexpr float kLeast = 20.0f, kMost = 500.0f, kMargin = 5.0f;
        // How long a bad arrival is remembered, a window or two.
        constexpr float kWindow = 2000.0f;
        // Its change in each ms of song: the replay at 85% speed while it
        // grows, and 102% while it shrinks.
        constexpr float kGrow = 0.15f, kShrink = 0.02f;
        // The highway runs on this far past what has been replayed, so a
        // packet a little late does not stop it.
        constexpr float kPast = 50.0f;
        // Further back than this the song itself went back.
        constexpr float kWentBack = 250.0f;
    }

    void PeerClock::answer(double now, double sent, double held, double peer)
    {
        const double trip = now - sent - held;
        if (trip < 0.0 || held < 0.0)
            return;
        m_answers[m_next] = {trip, peer + trip / 2.0 - now};
        m_next = (m_next + 1u) % m_answers.size();
        m_count = std::min(m_count + 1u, m_answers.size());
    }

    PeerClock::Answer PeerClock::best() const
    {
        if (m_count == 0u)
            return {};
        return *std::min_element(m_answers.begin(), m_answers.begin() + static_cast<std::ptrdiff_t>(m_count),
                                 [](const Answer &a, const Answer &b) { return a.trip < b.trip; });
    }

    void StartLine::next()
    {
        m_song = m_song == 0xffffu ? uint16_t(1) : static_cast<uint16_t>(m_song + 1u);
        m_agreed = m_together = false;
        m_where = kAway;
        m_pair = {};
    }

    // The client's side of a pair: the host's word for its song, taken while
    // it waits.
    void StartLine::agree()
    {
        if (m_host || m_agreed || !waiting() || m_peer.client != m_song || m_peer.host == 0u)
            return;
        m_pair.host = m_peer.host;
        m_pair.client = m_song;
        m_pair.at = m_peer.at;
        m_agreed = true;
    }

    std::optional<double> StartLine::go(double now, const PeerClock &clock)
    {
        // A client at its line that has already agreed to a pair is off to
        // that one, not to this.
        if (m_host && !m_agreed && waiting() && m_peer.where == kAtLine && m_peer.host == 0u && clock.known())
        {
            m_pair.host = m_song;
            m_pair.client = m_peer.song;
            m_pair.at = now + kNotice + 2.0 * clock.roundTrip();
            m_agreed = true;
        }
        agree();
        if (!m_agreed)
            return std::nullopt;
        return m_host ? m_pair.at : m_pair.at - clock.ahead();
    }

    void Delay::begin(float ms)
    {
        *this = Delay();
        m_ms = std::clamp(ms, kLeast, kMost);
    }

    void Delay::step(float now, float newest, float frame)
    {
        const float late = now - newest;
        if (!m_heard)
        {
            m_heard = true;
            m_worst[0] = m_worst[1] = late;
        }
        m_worst[0] = std::max(m_worst[0], late);
        m_window += frame;
        if (m_window >= kWindow)
        {
            m_worst[1] = m_worst[0];
            m_worst[0] = late;
            m_window = 0.0f;
        }
        const float wanted = std::clamp(std::max(m_worst[0], m_worst[1]) + kMargin, kLeast, kMost);
        m_ms = wanted > m_ms ? std::min(wanted, m_ms + kGrow * frame) : std::max(wanted, m_ms - kShrink * frame);
    }

    float Delay::shown(float now, std::optional<float> replayed)
    {
        const float at = replayed ? std::min(now - m_ms, *replayed + kPast) : now - m_ms;
        if (!m_shown || at > *m_shown || at < *m_shown - kWentBack)
            m_shown = at;
        return *m_shown;
    }

    void Lead::frame(int player, float ms, int32_t points)
    {
        m_frames[static_cast<size_t>(player)].push_back({ms, points});
        settle();
    }

    void Lead::alone()
    {
        m_alone = true;
        settle();
    }

    void Lead::settle()
    {
        auto &[one, two] = m_frames;
        while (m_alone ? !one.empty() || !two.empty() : !one.empty() && !two.empty())
        {
            // The earlier; player 1's where they tie.
            const size_t p = two.empty() || (!one.empty() && one.front().ms <= two.front().ms) ? 0u : 1u;
            const Frame next = m_frames[p].front();
            m_frames[p].pop_front();
            if (m_points[0] != m_points[1])
                m_ledMs[m_points[0] > m_points[1] ? 0u : 1u] += next.ms - m_ms;
            m_ms = next.ms;
            m_points[p] = next.points;
        }
    }
}
