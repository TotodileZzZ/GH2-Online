#include "net/udp.h"

#include <algorithm>
#include <iostream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace gh2::net
{
    namespace
    {
#ifdef _WIN32
        bool ensureStarted()
        {
            static const bool ok = [] {
                WSADATA data;
                const int r = WSAStartup(MAKEWORD(2, 2), &data);
                if (r != 0)
                    std::cerr << "[online] WSAStartup failed: " << r << std::endl;
                return r == 0;
            }();
            return ok;
        }
        int lastError() { return WSAGetLastError(); }
        bool wouldBlock(int e) { return e == WSAEWOULDBLOCK; }
        // A datagram we sent earlier reached a port with nobody listening
        // (the peer not up yet): Windows surfaces the ICMP reset on the next
        // recv. Harmless for UDP, so skip past it instead of logging.
        bool connReset(int e) { return e == WSAECONNRESET; }
#else
        bool ensureStarted() { return true; }
        int lastError() { return errno; }
        bool wouldBlock(int e) { return e == EWOULDBLOCK || e == EAGAIN; }
        bool connReset(int) { return false; }
#endif
    }

    std::string Address::text() const
    {
        in_addr at{};
        at.s_addr = ip;
        char dotted[INET_ADDRSTRLEN] = "";
        ::inet_ntop(AF_INET, &at, dotted, sizeof(dotted));
        return std::string(dotted) + ":" + std::to_string(port);
    }

    std::optional<Address> Address::of(const std::string &ip, uint16_t port)
    {
        in_addr at{};
        if (::inet_pton(AF_INET, ip.c_str(), &at) != 1)
            return std::nullopt;
        return Address{at.s_addr, port};
    }

    UdpSocket::~UdpSocket() { close(); }

    void UdpSocket::close()
    {
        if (m_fd == kInvalid)
            return;
#ifdef _WIN32
        ::closesocket(m_fd);
#else
        ::close(m_fd);
#endif
        m_fd = kInvalid;
    }

    bool UdpSocket::open(uint16_t localPort)
    {
        if (!ensureStarted())
            return false;
        close();
        m_fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (m_fd == kInvalid)
        {
            std::cerr << "[online] socket: error " << lastError() << std::endl;
            return false;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(localPort);
        if (::bind(m_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
        {
            std::cerr << "[online] bind " << localPort << ": error " << lastError() << std::endl;
            close();
            return false;
        }

#ifdef _WIN32
        u_long nonblocking = 1;
        if (::ioctlsocket(m_fd, FIONBIO, &nonblocking) != 0)
#else
        const int flags = ::fcntl(m_fd, F_GETFL, 0);
        if (flags < 0 || ::fcntl(m_fd, F_SETFL, flags | O_NONBLOCK) != 0)
#endif
        {
            std::cerr << "[online] non-blocking: error " << lastError() << std::endl;
            close();
            return false;
        }
        // Room for as many as a song on its way has flying at once
        // (net/parcel.h). Without it they are only sent again.
        const int room = 2 << 20;
        ::setsockopt(m_fd, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char *>(&room), sizeof(room));
        ::setsockopt(m_fd, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char *>(&room), sizeof(room));
        // For everyone().
        const int broadcasts = 1;
        ::setsockopt(m_fd, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&broadcasts), sizeof(broadcasts));
        return true;
    }

    bool UdpSocket::sendTo(const Address &to, const void *data, size_t len)
    {
        if (!isOpen())
            return false;
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = to.ip;
        at.sin_port = htons(to.port);
        const auto n = ::sendto(m_fd, reinterpret_cast<const char *>(data), static_cast<int>(len), 0,
                                reinterpret_cast<sockaddr *>(&at), sizeof(at));
        return n == static_cast<decltype(n)>(len);
    }

    int UdpSocket::recv(void *buf, size_t cap, Address &from)
    {
        if (!isOpen())
            return -1;
        for (;;)
        {
            sockaddr_in at{};
            int atLen = sizeof(at);
            const auto n = ::recvfrom(m_fd, reinterpret_cast<char *>(buf), static_cast<int>(cap), 0,
                                      reinterpret_cast<sockaddr *>(&at),
#ifdef _WIN32
                                      &atLen);
#else
                                      reinterpret_cast<socklen_t *>(&atLen));
#endif
            if (n < 0)
            {
                const int e = lastError();
                if (connReset(e))
                    continue; // skip the stale reset; try the next datagram
                if (!wouldBlock(e))
                    std::cerr << "[online] recv: error " << e << std::endl;
                return -1;
            }
            from = {at.sin_addr.s_addr, ntohs(at.sin_port)};
            return static_cast<int>(n);
        }
    }

    std::vector<Address> UdpSocket::everyone(uint16_t port) const
    {
        std::vector<Address> all;
        // An interface's own address, with every bit past its network's set.
        const auto add = [&](uint32_t ip, uint32_t mask)
        {
            const Address at{ip | ~mask, port};
            if (ip != 0u && mask != 0u && ~mask != 0u && std::find(all.begin(), all.end(), at) == all.end())
                all.push_back(at);
        };
        if (!isOpen())
            return all;
#ifdef _WIN32
        INTERFACE_INFO found[64];
        DWORD size = 0;
        if (::WSAIoctl(m_fd, SIO_GET_INTERFACE_LIST, nullptr, 0, found, sizeof(found), &size, nullptr, nullptr) != 0)
            return all;
        for (size_t i = 0; i < size / sizeof(found[0]); ++i)
            if ((found[i].iiFlags & IFF_UP) != 0 && (found[i].iiFlags & IFF_LOOPBACK) == 0)
                add(found[i].iiAddress.AddressIn.sin_addr.s_addr, found[i].iiNetmask.AddressIn.sin_addr.s_addr);
#else
        ifaddrs *found = nullptr;
        if (::getifaddrs(&found) != 0)
            return all;
        for (const ifaddrs *i = found; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_netmask && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) != 0 &&
                (i->ifa_flags & IFF_LOOPBACK) == 0)
                add(reinterpret_cast<const sockaddr_in *>(i->ifa_addr)->sin_addr.s_addr,
                    reinterpret_cast<const sockaddr_in *>(i->ifa_netmask)->sin_addr.s_addr);
        ::freeifaddrs(found);
#endif
        return all;
    }
}
