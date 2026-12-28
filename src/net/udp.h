#pragma once

// A non-blocking UDP socket, the online play's transport. Winsock on Windows,
// BSD sockets elsewhere. IPv4 only, which is all a LAN or ZeroTier needs.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gh2::net
{
    // A socket's: an IPv4 address, as the network orders its bytes, and a
    // port.
    struct Address
    {
        uint32_t ip = 0u;
        uint16_t port = 0u;

        bool operator==(const Address &) const = default;
        // As "192.168.0.5:7777".
        std::string text() const;
        // "192.168.0.5" and a port; nothing for what is not one.
        static std::optional<Address> of(const std::string &ip, uint16_t port);
    };

    class UdpSocket
    {
    public:
        UdpSocket() = default;
        ~UdpSocket();
        UdpSocket(const UdpSocket &) = delete;
        UdpSocket &operator=(const UdpSocket &) = delete;

        // Bind localPort on every interface, non-blocking. False, with a
        // reason on stderr, when it cannot.
        bool open(uint16_t localPort);
        void close();
        bool isOpen() const { return m_fd != kInvalid; }

        // False on error, or with as many on their way out as the system
        // holds.
        bool sendTo(const Address &to, const void *data, size_t len);
        // The next datagram's length, or -1 when none waits (would block) or
        // on error; fills buf up to cap, and `from` with who sent it.
        int recv(void *buf, size_t cap, Address &from);
        // Where a datagram reaches everyone on each of this PC's networks as
        // they are now, on `port`: a LAN's, or ZeroTier's.
        std::vector<Address> everyone(uint16_t port) const;

    private:
#ifdef _WIN32
        using Fd = uintptr_t; // SOCKET
        static constexpr Fd kInvalid = ~static_cast<uintptr_t>(0);
#else
        using Fd = int;
        static constexpr Fd kInvalid = static_cast<Fd>(-1);
#endif
        Fd m_fd = kInvalid;
    };
}
