#pragma once

// The online service's requests (online/http.h) where there is no curl to
// make them: HTTP over a socket of its own, for the PS5. Plain http:// to a
// numbered address only, which is what our own server on the home network is:
// no TLS and no names. Kept to what testes/ and tests/online_test.cpp run on
// Linux too.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

namespace gh2::online::plain_http
{
    struct Answer
    {
        int status = 0; // 0: none came in time
        std::string body;
    };

    class Talk
    {
    public:
        explicit Talk(int seconds) : m_end(Clock::now() + std::chrono::seconds(seconds)) {}
        ~Talk()
        {
            if (m_fd >= 0)
                ::close(m_fd);
        }
        Talk(const Talk &) = delete;
        Talk &operator=(const Talk &) = delete;

        const std::string &why() const { return m_why; }

        bool connect(const std::string &ip, uint16_t port)
        {
            sockaddr_in to{};
            to.sin_family = AF_INET;
            to.sin_port = htons(port);
            if (::inet_pton(AF_INET, ip.c_str(), &to.sin_addr) != 1)
                return fail("not an address by its numbers: " + ip);
            m_fd = ::socket(AF_INET, SOCK_STREAM, 0);
            if (m_fd < 0)
                return fail("no socket", errno);
            const int on = 1;
#ifdef __PROSPERO__
            // SO_NBIO: fcntl is refused a socket there (net/udp.cpp).
            if (::setsockopt(m_fd, SOL_SOCKET, 0x1200, &on, sizeof(on)) != 0)
                return fail("SO_NBIO", errno);
#else
            timeval brief{0, 1000}; // a test's stand-in for it
            ::setsockopt(m_fd, SOL_SOCKET, SO_SNDTIMEO, &brief, sizeof(brief));
#endif
#ifdef SO_NOSIGPIPE
            ::setsockopt(m_fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
            // Asked again until it says it is connected already.
            for (;;)
            {
                if (::connect(m_fd, reinterpret_cast<const sockaddr *>(&to), sizeof(to)) == 0 || errno == EISCONN)
                    return true;
                if (errno != EINPROGRESS && errno != EALREADY && errno != EAGAIN && errno != EINTR)
                    return fail("no connection", errno);
                int error = 0;
                socklen_t size = sizeof(error);
                if (::getsockopt(m_fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error != 0)
                    return fail("no connection", error);
                if (!rest())
                    return false;
            }
        }

        bool send(const std::string &bytes)
        {
            int flags = MSG_DONTWAIT;
#ifdef MSG_NOSIGNAL
            flags |= MSG_NOSIGNAL;
#endif
            for (size_t at = 0u; at < bytes.size();)
            {
                const ssize_t n = ::send(m_fd, bytes.data() + at, std::min<size_t>(bytes.size() - at, 65536u), flags);
                if (n > 0)
                {
                    at += static_cast<size_t>(n);
                    if (Clock::now() >= m_end)
                        return fail("too slow");
                    continue;
                }
                if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR && errno != ENOBUFS)
                    return fail("sending", errno);
                if (!rest())
                    return false;
            }
            return true;
        }

        // More of the reply into `in`; `closed` once the other end is done.
        bool more(std::string &in, bool &closed)
        {
            char part[16384];
            for (;;)
            {
                if (Clock::now() >= m_end)
                    return fail("too slow");
                const ssize_t n = ::recv(m_fd, part, sizeof(part), MSG_DONTWAIT);
                if (n > 0)
                {
                    in.append(part, static_cast<size_t>(n));
                    return true;
                }
                if (n == 0)
                    return closed = true;
                if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                    return fail("receiving", errno);
                if (!rest())
                    return false;
            }
        }

        bool fail(const std::string &why, int error = 0)
        {
            m_why = why + (error ? " (error " + std::to_string(error) + ")" : "");
            return false;
        }

    private:
        using Clock = std::chrono::steady_clock;

        bool rest()
        {
            if (Clock::now() >= m_end)
                return fail("no answer in time");
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            return true;
        }

        Clock::time_point m_end;
        int m_fd = -1;
        std::string m_why;
    };

    // A header's value, its name in any case; "" for none.
    inline std::string header(const std::string &head, const std::string &name)
    {
        for (size_t at = head.find("\r\n"); at != std::string::npos; at = head.find("\r\n", at))
        {
            at += 2u;
            const size_t colon = head.find(':', at), end = std::min(head.find("\r\n", at), head.size());
            if (colon == std::string::npos || colon > end || colon - at != name.size())
                continue;
            if (!std::equal(name.begin(), name.end(), head.begin() + static_cast<std::ptrdiff_t>(at),
                            [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }))
                continue;
            size_t from = colon + 1u;
            while (from < end && head[from] == ' ')
                ++from;
            return head.substr(from, end - from);
        }
        return {};
    }

    // A chunked body so far: 1 with all of it in `out`, 0 for more to come,
    // -1 for one that makes no sense.
    inline int joined(const std::string &in, size_t at, size_t most, std::string &out)
    {
        out.clear();
        for (;;)
        {
            const size_t line = in.find("\r\n", at);
            if (line == std::string::npos)
                return in.size() - at > 64u ? -1 : 0;
            char *end = nullptr;
            const unsigned long long size = std::strtoull(in.c_str() + at, &end, 16);
            if (end == in.c_str() + at || size > most - out.size())
                return -1;
            at = line + 2u;
            if (size == 0u)
                return 1;
            if (in.size() < at + size + 2u)
                return 0;
            out.append(in, at, size);
            at += size + 2u;
        }
    }

    // A GET, or a POST of `body` when it is given.
    inline Answer request(const std::string &url, const std::string &type, const std::string *body,
                          const std::string &bearer, int seconds, size_t most)
    {
        Talk talk(seconds);
        const auto nothing = [&]
        {
            std::cerr << "[http] no reply: " << talk.why() << std::endl;
            return Answer{};
        };
        constexpr const char kScheme[] = "http://";
        if (url.rfind(kScheme, 0) != 0)
        {
            talk.fail("only http:// here");
            return nothing();
        }
        const size_t host = sizeof(kScheme) - 1u, slash = std::min(url.find('/', host), url.size());
        const std::string place = url.substr(host, slash - host), path = slash < url.size() ? url.substr(slash) : "/";
        const size_t colon = place.find(':');
        const int port = colon == std::string::npos ? 80 : std::atoi(place.c_str() + colon + 1u);
        if (port <= 0 || port > 65535)
        {
            talk.fail("no such port");
            return nothing();
        }
        if (!talk.connect(place.substr(0, colon), static_cast<uint16_t>(port)))
            return nothing();

        std::string ask = (body ? "POST " : "GET ") + path + " HTTP/1.1\r\nHost: " + place +
                          "\r\nUser-Agent: GHClassic\r\nAccept: */*\r\nConnection: close\r\n";
        if (!bearer.empty())
            ask += "Authorization: Bearer " + bearer + "\r\n";
        if (body)
            ask += "Content-Type: " + type + "\r\nContent-Length: " + std::to_string(body->size()) + "\r\n";
        ask += "\r\n";
        if (!talk.send(ask) || (body && !talk.send(*body)))
            return nothing();

        std::string in;
        bool closed = false;
        size_t split;
        while ((split = in.find("\r\n\r\n")) == std::string::npos)
        {
            if (closed || in.size() > 65536u)
                talk.fail("no HTTP");
            if (closed || in.size() > 65536u || !talk.more(in, closed))
                return nothing();
        }
        const std::string head = in.substr(0, split + 2u);
        Answer answer;
        if (head.rfind("HTTP/1.", 0) != 0 || head.size() < 12u || (answer.status = std::atoi(head.c_str() + 9)) < 100)
        {
            talk.fail("no HTTP");
            return nothing();
        }
        const size_t from = split + 4u;
        const std::string length = header(head, "Content-Length");
        const bool chunked = header(head, "Transfer-Encoding").find("chunked") != std::string::npos;
        const unsigned long long whole = std::strtoull(length.c_str(), nullptr, 10);
        for (;;)
        {
            const size_t had = in.size() - from;
            const int done = chunked ? joined(in, from, most, answer.body)
                             : !length.empty() ? (whole > most ? -1 : had >= whole)
                                               : (had > most ? -1 : closed);
            if (done < 0 || in.size() > most + (most >> 1))
            {
                talk.fail("too long a reply");
                return nothing();
            }
            if (done > 0)
                break;
            if (closed)
            {
                talk.fail("cut short");
                return nothing();
            }
            if (!talk.more(in, closed))
                return nothing();
        }
        if (!chunked)
            answer.body = in.substr(from, length.empty() ? std::string::npos : static_cast<size_t>(whole));
        return answer;
    }
}
