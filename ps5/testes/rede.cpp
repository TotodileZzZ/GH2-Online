// The PS5's own half of src/net/udp.cpp and ps5.cpp's networks(), on Linux:
// the search for hosts goes out, a recv with nothing there does not wait, and
// a socket the console took is had again.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#define private public
#include "net/udp.h"
#undef private
#include "host/ps5.h"

#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <thread>
#include <unistd.h>

static int s_bad = 0;
static void check(bool ok, const char *what) { std::printf("%s %s\n", ok ? "ok  " : "BAD ", what); s_bad += !ok; }
static double ms(std::chrono::steady_clock::time_point from) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count(); }

int main()
{
    gh2::net::UdpSocket a, b;
    gh2::net::Address from;
    char got[64];
    check(a.open(17901) && b.open(17902), "both open");
    const auto at = std::chrono::steady_clock::now();
    int n = 0;
    for (int i = 0; i < 100; ++i) n += a.recv(got, sizeof got, from) >= 0;
    check(n == 0 && ms(at) < 50.0, "nothing there: no wait");
    const auto all = b.everyone(17901);
    for (const auto &to : all) std::printf("     everyone: %s\n", to.text().c_str());
    check(all.size() == 2, "two addresses for everyone");
    for (const auto &to : all) b.sendTo(to, "look", 4);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    n = 0;
    while (a.recv(got, sizeof got, from) == 4 && !std::memcmp(got, "look", 4)) ++n;
    check(n >= 1 && from.port == 17902, "the search is heard");
    std::printf("     heard %d, from %s\n", n, from.text().c_str());
    // The console takes the socket away.
    b.m_fd = -1; // (its port is not the last opened)
    a.close(); a.open(17901);
    const int none = ::open("/dev/null", O_RDONLY);
    ::dup2(none, static_cast<int>(a.m_fd));
    check(a.recv(got, sizeof got, from) < 0 && !a.isOpen(), "a dead one is let go");
    check(a.recv(got, sizeof got, from) < 0 && a.isOpen(), "and had again");
    gh2::net::UdpSocket c;
    c.open(0);
    c.sendTo(*gh2::net::Address::of("127.0.0.1", 17901), "back", 4);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(a.recv(got, sizeof got, from) == 4 && !std::memcmp(got, "back", 4), "on the same port");
    std::puts(s_bad ? "BAD" : "all ok");
    std::fflush(stdout);
    _exit(s_bad);
}
