// The PS5 side of the host: the TV, the DualSense, pop-ups and crash lines.
// After the PS5 layer of gta4-ps5 and Nazky's ps5-plume-triangle (display and
// pad layouts measured on hardware by them).
#if defined(__PROSPERO__)

#include "host/ps5.h"

#include "host/log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <typeinfo>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C"
{
    int sceKernelSendNotificationRequest(int, void *, size_t, int);
    int sceSystemServiceHideSplashScreen();
    int sceSystemServiceLoadExec(const char *path, char *const argv[]);
    int sceUserServiceInitialize(void *params);
    int sceUserServiceGetForegroundUser(int32_t *user);
    int sceUserServiceGetInitialUser(int32_t *user);
    struct SceUserServiceLoginUserIdList
    {
        int32_t user[4];
    };
    int sceUserServiceGetLoginUserIdList(SceUserServiceLoginUserIdList *list);
    int sceUserServiceGetUserName(int32_t user, char *name, size_t size);
    int scePadInit(void);
    int scePadOpen(int32_t user, int32_t type, int32_t index, const void *param);
    int scePadGetHandle(int32_t user, int32_t type, int32_t index);
    int scePadReadState(int32_t handle, void *data);

    VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name)
        __attribute__((weak));

    // Every function the program takes from the system and where this console
    // has it: made by scripts/empacotar.sh from the linked program.
    __attribute__((weak, visibility("hidden"))) int ps5_imports(const char *const **names, const void *const **at);
    // port/ps5_wraps.c's abort and exit: what is said of them, and then the
    // two ways the game ends.
    __attribute__((visibility("hidden"))) void ps5_report(const char *what, const void *frame);
    __attribute__((visibility("hidden"), noreturn)) void ps5_leave(void);
    __attribute__((visibility("hidden"), noreturn)) void ps5_die(void);
}

namespace gh2::ps5
{
    namespace
    {
        void (*s_crashLine)(const char *) = nullptr;

        // ---- Said past the log's stream, whose lock a stopped thread may hold

        int s_log = -1;       // where a line goes, once GHClassic.log is open
        char s_early[8192];   // what was said before
        size_t s_earlySize = 0;

        void say(const char *format, ...)
        {
            char text[512];
            va_list args;
            va_start(args, format);
            const int made = std::vsnprintf(text, sizeof text, format, args);
            va_end(args);
            const size_t size = std::min<size_t>(static_cast<size_t>(std::max(made, 0)), sizeof text - 1u);
            if (s_log >= 0)
                (void)!::write(s_log, text, size);
            else if (s_earlySize + size <= sizeof s_early)
            {
                std::memcpy(s_early + s_earlySize, text, size);
                s_earlySize += size;
            }
        }

        // ---- The log's file ------------------------------------------------

        // The console's disk takes some 20 ms for a line, a picture lost when
        // the thread that draws waits for it. So stderr is a pipe, and what
        // comes out of it is put in the file by a thread of its own.
        int s_file = -1, s_pipe = -1; // GHClassic.log; the pipe's end to read
        std::atomic<bool> s_writing{false};

        bool said(int wait)
        {
            pollfd ready{s_pipe, POLLIN, 0};
            return poll(&ready, 1, wait) > 0;
        }

        void writeLog()
        {
            static char text[65536];
            for (ssize_t size = 0;;)
            {
                const bool any = said(-1);
                // Lines that come together go in one write; a flood of them
                // waits for none.
                if (!any || size < static_cast<ssize_t>(sizeof text / 4))
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                if (!any)
                    continue;
                s_writing = true;
                size = ::read(s_pipe, text, sizeof text);
                if (size > 0)
                    (void)!::write(s_file, text, static_cast<size_t>(size));
                s_writing = false;
            }
        }

        // Until all that was said is in the file, two seconds at most.
        void settle()
        {
            for (int i = 0; s_pipe >= 0 && i < 200 && (said(0) || s_writing); ++i)
                usleep(10000);
        }

        // ---- Where a thread is -------------------------------------------

        // A signal's frame: FreeBSD's mcontext, 64 bytes in (measured on a
        // 13.60 console by the GTA IV port). Linux's is for testes/.
#ifdef __linux__
        constexpr size_t kContext = 40;
        constexpr int kRip = 16, kRsp = 15, kRbp = 10;
        constexpr int kArgs[] = {8, 9, 12, 2, 0, 1};
#else
        constexpr size_t kContext = 64;
        constexpr int kRip = 20, kRsp = 23, kRbp = 9;
        constexpr int kArgs[] = {1, 2, 3, 10, 5, 6};
#endif
        const uint64_t *registers(const void *context)
        {
            return reinterpret_cast<const uint64_t *>(static_cast<const uint8_t *>(context) + kContext);
        }

        // The program's code is within this of any function of it.
        constexpr int64_t kNear = 0x10000000;
        int64_t fromStart(uint64_t address)
        {
            return static_cast<int64_t>(address - reinterpret_cast<uint64_t>(&start));
        }
        bool ours(uint64_t address)
        {
            return fromStart(address) > -kNear && fromStart(address) < kNear && address > 0x10000u;
        }

        // Threads whose stack's end is known: they can be followed up to it.
        struct Watched
        {
            const char *name;
            uint64_t top;
            pthread_t thread;
        };
        Watched s_watched[8];
        std::atomic<int> s_watchedCount{0};
        constexpr uint64_t kStack = 2u << 20;

        const Watched *watched(uint64_t rsp)
        {
            for (int i = 0; i < s_watchedCount.load(std::memory_order_acquire); ++i)
                if (rsp < s_watched[i].top && s_watched[i].top - rsp < kStack)
                    return &s_watched[i];
            return nullptr;
        }
        // Another thread's is only read to its page's end.
        uint64_t stackEnd(uint64_t rsp)
        {
            const Watched *thread = watched(rsp);
            return thread ? thread->top : (rsp | 0x3fffu) + 1u;
        }

        // "start+123" in the program (scripts/endereco.sh names it), and in
        // the system's libraries the function before it that we use.
        const char *where(uint64_t address, char (&out)[160])
        {
            if (ours(address))
            {
                std::snprintf(out, sizeof out, "start%+lld", static_cast<long long>(fromStart(address)));
                return out;
            }
            const char *const *names = nullptr;
            const void *const *at = nullptr;
            const int count = ps5_imports ? ps5_imports(&names, &at) : 0;
            int best = -1;
            for (int i = 0; i < count; ++i)
            {
                const uint64_t a = reinterpret_cast<uint64_t>(at[i]);
                if (a && a <= address && (best < 0 || a > reinterpret_cast<uint64_t>(at[best])))
                    best = i;
            }
            const uint64_t past = best < 0 ? ~0ull : address - reinterpret_cast<uint64_t>(at[best]);
            if (past < 0x100000u)
                std::snprintf(out, sizeof out, "0x%llx (%s+0x%llx)", static_cast<unsigned long long>(address),
                              names[best], static_cast<unsigned long long>(past));
            else
                std::snprintf(out, sizeof out, "0x%llx", static_cast<unsigned long long>(address));
            return out;
        }

        // Its callers, by the saved frame pointers.
        void callers(uint64_t frame, uint64_t rsp)
        {
            char text[160];
            const uint64_t end = stackEnd(rsp);
            for (int i = 0; i < 32 && frame >= rsp && frame + 16u <= end && !(frame & 7u); ++i)
            {
                const auto *f = reinterpret_cast<const uint64_t *>(frame);
                say("  %s\n", where(f[1], text));
                if (f[0] <= frame)
                    break;
                frame = f[0];
            }
        }

        // The stack's words that point into the program: what the chain above
        // misses, among some that are not callers.
        void words(uint64_t rsp, int most)
        {
            const uint64_t end = std::min(stackEnd(rsp), rsp + 16384u);
            for (uint64_t at = (rsp + 7u) & ~7ull; at + 8u <= end && most > 0; at += 8u)
                if (const uint64_t word = *reinterpret_cast<const uint64_t *>(at); ours(word))
                {
                    say("  ? start%+lld\n", static_cast<long long>(fromStart(word)));
                    --most;
                }
        }

        const char *s_step = "start";
        std::atomic<uint64_t> s_beats{0}, s_shown{0};

        void onCrash(int signal, siginfo_t *info, void *context)
        {
            static std::atomic<bool> once{false};
            if (once.exchange(true))
            {
                // Another thread's is being told, and is what ends the game.
                sleep(5);
                ::signal(signal, SIG_DFL);
                return;
            }
            // From here on straight to the file, after what was on its way.
            settle();
            if (s_file >= 0)
                s_log = s_file;
            const uint64_t *regs = registers(context);
            char at[160], text[256];
            std::snprintf(text, sizeof text, "signal %d at %s, address 0x%llx, after \"%s\"", signal,
                          where(regs[kRip], at),
                          static_cast<unsigned long long>(info ? reinterpret_cast<uint64_t>(info->si_addr) : 0),
                          s_step);
            if (s_crashLine)
                s_crashLine(text);
            else
                say("[crash] %s\n", text);
            callers(regs[kRbp], regs[kRsp]);
            words(regs[kRsp], 40);
            notify("Guitar Hero: o jogo travou. Detalhes em GHClassic.log");
            // The same again and not taken: the console ends the game and
            // keeps a record of its own. (A title's _exit is refused.)
            ::signal(signal, SIG_DFL);
        }

        // A call the console refuses, or a function it does not have. The
        // kernel fails the call once this returns, so the game goes on as on
        // a system without it. Each place is noted once.
        void onRefused(int, siginfo_t *, void *context)
        {
            const int error = errno;
            static std::atomic<uint64_t> s_seen[48];
            const uint64_t *regs = registers(context);
            const uint64_t end = stackEnd(regs[kRsp]);
            uint64_t place = 0;
            for (uint64_t at = (regs[kRsp] + 7u) & ~7ull; at + 8u <= end && !place; at += 8u)
                if (ours(*reinterpret_cast<const uint64_t *>(at)))
                    place = *reinterpret_cast<const uint64_t *>(at);
            const uint64_t key = regs[kRip] * 31u + place + 1u;
            for (std::atomic<uint64_t> &seen : s_seen)
            {
                uint64_t was = 0;
                if (seen.compare_exchange_strong(was, key))
                {
                    char text[160];
                    say("[ps5] refused: %s, args 0x%llx 0x%llx 0x%llx 0x%llx 0x%llx 0x%llx, after \"%s\"\n",
                        where(regs[kRip], text), static_cast<unsigned long long>(regs[kArgs[0]]),
                        static_cast<unsigned long long>(regs[kArgs[1]]),
                        static_cast<unsigned long long>(regs[kArgs[2]]),
                        static_cast<unsigned long long>(regs[kArgs[3]]),
                        static_cast<unsigned long long>(regs[kArgs[4]]),
                        static_cast<unsigned long long>(regs[kArgs[5]]), s_step);
                    callers(regs[kRbp], regs[kRsp]);
                    words(regs[kRsp], 16);
                    break;
                }
                if (was == key)
                    break;
            }
            errno = error;
        }

        void onSample(int, siginfo_t *, void *context)
        {
            const int error = errno;
            const uint64_t *regs = registers(context);
            const Watched *thread = watched(regs[kRsp]);
            char text[160];
            say(" thread %s: %s\n", thread ? thread->name : "?", where(regs[kRip], text));
            callers(regs[kRbp], regs[kRsp]);
            words(regs[kRsp], 16);
            errno = error;
        }

        void handle(int signal, void (*handler)(int, siginfo_t *, void *), int flags = 0)
        {
            struct sigaction action;
            std::memset(&action, 0, sizeof action);
            action.sa_sigaction = handler;
            action.sa_flags = SA_SIGINFO | flags;
            sigemptyset(&action.sa_mask);
            if (sigaction(signal, &action, nullptr) != 0)
                say("[ps5] signal %d not taken: %d\n", signal, errno);
        }

        // The pictures shown, and where every thread is once the game has
        // made none for a while.
        void watchdog()
        {
            uint64_t last = 0, beats = 0, shown = 0;
            int still = 0, reports = 0, slow = 0;
            for (int second = 1;; ++second)
            {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                const uint64_t now = s_beats.load(std::memory_order_relaxed);
                still = now == last ? still + 1 : 0;
                last = now;
                if ((still == 8 || still == 25 || still == 60) && reports < 9)
                {
                    ++reports;
                    say("[ps5] nothing moved for %d s, after \"%s\"; the threads:\n", still, s_step);
                    for (int i = 0; i < s_watchedCount.load(std::memory_order_acquire); ++i)
                    {
                        pthread_kill(s_watched[i].thread, SIGPROF);
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    }
                }
                if (second % 10 == 0)
                {
                    const uint64_t n = s_shown.load(std::memory_order_relaxed);
                    const double tv = static_cast<double>(n - shown) / 10.0;
                    // Past the start, only when some are lost.
                    if (second <= 60 || (tv < 58.0 && slow++ < 100))
                        say("[ps5] %d s: %.1f pictures a second on the TV, %.1f from the game\n", second, tv,
                            static_cast<double>(now - beats) / 10.0);
                    shown = n;
                    beats = now;
                }
            }
        }

        // The system's functions as this console has them. One it lacks gets
        // no address of its own; calling it is what onRefused catches.
        void checkImports()
        {
            if (!ps5_imports)
                return;
            const char *const *names = nullptr;
            const void *const *at = nullptr;
            const int count = ps5_imports(&names, &at);
            if (std::FILE *out = std::fopen("/app0/enderecos.txt", "w"))
            {
                for (int i = 0; i < count; ++i)
                    std::fprintf(out, "%llx %s\n", static_cast<unsigned long long>(reinterpret_cast<uint64_t>(at[i])),
                                 names[i]);
                std::fclose(out);
            }
            std::string shared;
            for (int i = 0; i < count; ++i)
                if (!at[i] || std::count(at, at + count, at[i]) > 1)
                    shared += std::string(" ") + names[i];
            std::cerr << "[ps5] " << count << " system functions; without an address of their own:"
                      << (shared.empty() ? " none" : shared) << std::endl;
        }

        void onTerminate()
        {
            std::string text = "uncaught exception";
            if (const std::exception_ptr current = std::current_exception())
            {
                try
                {
                    std::rethrow_exception(current);
                }
                catch (const std::exception &e)
                {
                    text = std::string("uncaught ") + typeid(e).name() + ": " + e.what();
                }
                catch (...)
                {
                }
            }
            say("[crash] %s, after \"%s\"\n", text.c_str(), s_step);
            notify(text.c_str());
            std::abort();
        }
    }

    void notify(const char *text)
    {
        struct
        {
            char unused[45];
            char message[3075];
        } request;
        std::memset(&request, 0, sizeof request);
        std::snprintf(request.message, sizeof request.message, "%s", text);
        sceKernelSendNotificationRequest(0, &request, sizeof request, 0);
    }

    void start()
    {
        handle(SIGSYS, onRefused, SA_RESTART);
        // main's own frame ends where its stack does, but for the start code.
        const uint64_t frame = reinterpret_cast<uint64_t>(__builtin_frame_address(0));
        const uint64_t mains = *reinterpret_cast<const uint64_t *>(frame);
        watch("main", mains > frame && mains - frame < kStack / 2 ? mains + 16u : frame + 16u);
        if (chdir("/app0") != 0)
            say("[ps5] chdir: %d\n", errno);
        mkdir("/app0/tmp", 0777);
        setenv("TMPDIR", "/app0/tmp", 1);
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"); // sceAudioOut, as patched
        std::set_terminate(onTerminate);
        notify("Guitar Hero II iniciando");
    }

    void crashHandlers(void (*line)(const char *))
    {
        s_crashLine = line;
        s_file = fileno(stderr);
        int ends[2];
        if (pipe(ends) == 0)
        {
            // (A title may not dup2: the stream moves, not its number.)
            if (std::FILE *stream = fdopen(ends[1], "w"))
            {
                std::setvbuf(stream, nullptr, _IONBF, 0);
                s_pipe = ends[0];
                stderr = stream;
                std::thread(writeLog).detach();
            }
            else
            {
                close(ends[0]);
                close(ends[1]);
            }
        }
        s_log = fileno(stderr);
        if (s_earlySize)
            (void)!::write(s_log, s_early, s_earlySize);
        for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
            handle(signal, onCrash);
        handle(SIGPROF, onSample, SA_RESTART);
        checkImports();
        std::thread(watchdog).detach();
    }

    int logFile() { return s_log; }

    void leave()
    {
        log::closed();
        settle();
        // A title's own way out: the console takes it down, as Close on the
        // home screen does.
        const int result = sceSystemServiceLoadExec("exit", nullptr);
        if (result != 0)
            say("[ps5] leaving: 0x%x\n", static_cast<unsigned>(result));
        sleep(10);
        ps5_die();
    }

    void watch(const char *name, uint64_t top)
    {
        if (!top)
        {
            const uint64_t frame = reinterpret_cast<uint64_t>(__builtin_frame_address(0));
            const uint64_t caller = *reinterpret_cast<const uint64_t *>(frame);
            top = caller > frame && caller - frame < kStack / 2 ? caller + 16u : frame + 16u;
        }
        const int slot = s_watchedCount.load(std::memory_order_relaxed);
        if (slot >= static_cast<int>(std::size(s_watched)))
            return;
        s_watched[slot] = {name, top, pthread_self()};
        s_watchedCount.store(slot + 1, std::memory_order_release);
    }

    void mark(const char *step)
    {
        s_step = step;
        beat();
        std::cerr << "[boot] " << step << std::endl;
    }

    void beat() { s_beats.fetch_add(1, std::memory_order_relaxed); }
    void shown() { s_shown.fetch_add(1, std::memory_order_relaxed); }

    // ---- The network -----------------------------------------------------

    std::vector<Network> networks()
    {
        // This console's address, as a datagram out of it would have it (none
        // goes): a title has no getifaddrs.
        sockaddr_in out{}, own{};
        out.sin_family = AF_INET;
        out.sin_addr.s_addr = htonl(0xc0000201u); // 192.0.2.1, nobody's
        out.sin_port = htons(9);
        socklen_t size = sizeof own;
        if (const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); fd >= 0)
        {
            if (connect(fd, reinterpret_cast<const sockaddr *>(&out), sizeof out) != 0 ||
                getsockname(fd, reinterpret_cast<sockaddr *>(&own), &size) != 0)
                own.sin_addr.s_addr = 0u;
            close(fd);
        }
        const uint32_t ip = own.sin_addr.s_addr;
        static uint32_t told = 1u;
        if (std::exchange(told, ip) != ip)
        {
            char text[INET_ADDRSTRLEN] = "";
            inet_ntop(AF_INET, &own.sin_addr, text, sizeof text);
            std::cerr << "[ps5] network: " << text << std::endl;
        }
        // On a network as a home's is; and 255.255.255.255, for any other.
        std::vector<Network> all{{0xffffffffu, htonl(0xffffff00u)}};
        if (ip != 0u)
            all.push_back({ip, htonl(0xffffff00u)});
        return all;
    }

    // ---- The TV ----------------------------------------------------------

    namespace
    {
        // The core 1.1 names the driver only has under their KHR ones.
        VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL entry(VkInstance instance, const char *name)
        {
            if (!vk_icdGetInstanceProcAddr || !name)
                return nullptr;
            if (std::strcmp(name, "vkGetInstanceProcAddr") == 0)
                return reinterpret_cast<PFN_vkVoidFunction>(&entry);
            if (PFN_vkVoidFunction found = vk_icdGetInstanceProcAddr(instance, name))
                return found;
            if (std::strcmp(name, "vkGetPhysicalDeviceProperties2") == 0)
                return vk_icdGetInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties2KHR");
            if (std::strcmp(name, "vkGetPhysicalDeviceFeatures2") == 0)
                return vk_icdGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2KHR");
            return nullptr;
        }
    }

    PFN_vkGetInstanceProcAddr vulkanEntry() { return &entry; }

    VkResult createSurface(VkInstance instance, VkSurfaceKHR *surface, int *width, int *height)
    {
        sceSystemServiceHideSplashScreen();
        if (!vkGetPhysicalDeviceDisplayPropertiesKHR || !vkCreateDisplayPlaneSurfaceKHR)
            return VK_ERROR_EXTENSION_NOT_PRESENT;
        uint32_t count = 1;
        VkPhysicalDevice gpu = VK_NULL_HANDLE;
        VkResult result = vkEnumeratePhysicalDevices(instance, &count, &gpu);
        if ((result != VK_SUCCESS && result != VK_INCOMPLETE) || !count)
            return result != VK_SUCCESS ? result : VK_ERROR_INITIALIZATION_FAILED;

        count = 0;
        vkGetPhysicalDeviceDisplayPropertiesKHR(gpu, &count, nullptr);
        std::vector<VkDisplayPropertiesKHR> displays(count);
        if (count)
            vkGetPhysicalDeviceDisplayPropertiesKHR(gpu, &count, displays.data());
        displays.resize(count);
        count = 0;
        vkGetPhysicalDeviceDisplayPlanePropertiesKHR(gpu, &count, nullptr);
        std::vector<VkDisplayPlanePropertiesKHR> planes(count);
        if (count)
            vkGetPhysicalDeviceDisplayPlanePropertiesKHR(gpu, &count, planes.data());
        planes.resize(count);
        std::cerr << "[ps5] " << displays.size() << " displays, " << planes.size() << " planes" << std::endl;

        for (const VkDisplayPropertiesKHR &display : displays)
        {
            count = 0;
            vkGetDisplayModePropertiesKHR(gpu, display.display, &count, nullptr);
            if (!count)
                continue;
            std::vector<VkDisplayModePropertiesKHR> modes(count);
            if (vkGetDisplayModePropertiesKHR(gpu, display.display, &count, modes.data()) != VK_SUCCESS || !count)
                continue;
            const VkDisplayModePropertiesKHR *mode = &modes[0];
            for (const VkDisplayModePropertiesKHR &m : modes)
            {
                std::cerr << "[ps5] mode " << m.parameters.visibleRegion.width << "x"
                          << m.parameters.visibleRegion.height << " at " << m.parameters.refreshRate / 1000.0 << " Hz"
                          << std::endl;
                if (mode == &modes[0] && m.parameters.visibleRegion.width == 3840 &&
                    m.parameters.visibleRegion.height == 2160)
                    mode = &m;
            }
            for (uint32_t plane = 0; plane < planes.size(); ++plane)
            {
                if (planes[plane].currentDisplay != VK_NULL_HANDLE && planes[plane].currentDisplay != display.display)
                    continue;
                count = 0;
                vkGetDisplayPlaneSupportedDisplaysKHR(gpu, plane, &count, nullptr);
                std::vector<VkDisplayKHR> shows(count);
                if (count)
                    vkGetDisplayPlaneSupportedDisplaysKHR(gpu, plane, &count, shows.data());
                shows.resize(count);
                if (std::find(shows.begin(), shows.end(), display.display) == shows.end())
                    continue;
                VkDisplaySurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR};
                info.displayMode = mode->displayMode;
                info.planeIndex = plane;
                info.planeStackIndex = planes[plane].currentStackIndex;
                info.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
                info.globalAlpha = 1.0f;
                info.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
                info.imageExtent = mode->parameters.visibleRegion;
                result = vkCreateDisplayPlaneSurfaceKHR(instance, &info, nullptr, surface);
                if (result == VK_SUCCESS)
                {
                    *width = static_cast<int>(info.imageExtent.width);
                    *height = static_cast<int>(info.imageExtent.height);
                }
                return result;
            }
        }
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    // ---- The DualSense ---------------------------------------------------

    namespace
    {
        // The head of ScePadData, and room for the rest of it.
        struct PadData
        {
            uint32_t buttons;
            uint8_t lx, ly, rx, ry;
            uint8_t l2, r2;
            uint8_t rest[512];
        };

        struct Pad
        {
            int32_t user = -1;
            int32_t handle = -1;
            SDL_JoystickID id = 0;
            std::string name;
            std::string guid; // SDL's, which the name makes: how a seat knows it
        };
        std::array<Pad, 4> s_pads;
        std::mutex s_padsMutex; // its users and GUIDs, once the game runs

        // SDL's gamepad buttons, and scePad's bit for each. The touchpad's
        // click is Select: a game never sees the Create button.
        constexpr struct
        {
            SDL_GamepadButton sdl;
            uint32_t pad;
        } kButtons[] = {
            {SDL_GAMEPAD_BUTTON_SOUTH, 0x4000},     {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
            {SDL_GAMEPAD_BUTTON_WEST, 0x8000},      {SDL_GAMEPAD_BUTTON_NORTH, 0x1000},
            {SDL_GAMEPAD_BUTTON_BACK, 0x100000},    {SDL_GAMEPAD_BUTTON_START, 0x8},
            {SDL_GAMEPAD_BUTTON_LEFT_STICK, 0x2},   {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 0x4},
            {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0x400}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0x800},
            {SDL_GAMEPAD_BUTTON_DPAD_UP, 0x10},     {SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0x40},
            {SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0x80},   {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0x20},
        };

        // SDL asks for it every time it reads its controllers.
        void SDLCALL update(void *data)
        {
            const Pad &pad = *static_cast<const Pad *>(data);
            SDL_Joystick *joystick = SDL_GetJoystickFromID(pad.id);
            if (!joystick)
                return;
            PadData now;
            std::memset(&now, 0, sizeof now);
            // A read that fails (asleep, or another user's) leaves it at rest.
            if (scePadReadState(pad.handle, &now) != 0)
            {
                std::memset(&now, 0, sizeof now);
                now.lx = now.ly = now.rx = now.ry = 128;
            }
            // The home menu over the game takes the controller.
            if (now.buttons & 0x80000000u)
                now.buttons = 0;
            // SDL numbers a virtual gamepad's buttons in SDL_GamepadButton's
            // order, over the ones its mask has.
            int index = 0;
            for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b)
                for (const auto &button : kButtons)
                    if (button.sdl == b)
                        SDL_SetJoystickVirtualButton(joystick, index++, (now.buttons & button.pad) != 0);
            const auto stick = [](uint8_t v) {
                // Around the centre, where a DualSense rests a little off it.
                const int from = static_cast<int>(v) - 128;
                return static_cast<Sint16>(std::clamp(from > 0 ? from * 32767 / 127 : from * 256, -32768, 32767));
            };
            const auto trigger = [](uint8_t v) { return static_cast<Sint16>(static_cast<int>(v) * 257 - 32768); };
            const Sint16 axes[] = {stick(now.lx), stick(now.ly), stick(now.rx), stick(now.ry), trigger(now.l2),
                                   trigger(now.r2)};
            for (int a = 0; a < 6; ++a)
                SDL_SetJoystickVirtualAxis(joystick, a, axes[a]);
        }

        bool attach(Pad &pad, int number)
        {
            // The number keeps two of them apart: SDL makes a virtual
            // controller's GUID of its name.
            pad.name = number == 0 ? "DualSense" : "DualSense " + std::to_string(number + 1);
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.vendor_id = 0x054c;
            desc.product_id = 0x0ce6;
            desc.naxes = 6;
            desc.nbuttons = static_cast<Uint16>(std::size(kButtons));
            desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_LEFTX) | (1u << SDL_GAMEPAD_AXIS_LEFTY) |
                             (1u << SDL_GAMEPAD_AXIS_RIGHTX) | (1u << SDL_GAMEPAD_AXIS_RIGHTY) |
                             (1u << SDL_GAMEPAD_AXIS_LEFT_TRIGGER) | (1u << SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
            for (const auto &button : kButtons)
                desc.button_mask |= 1u << button.sdl;
            desc.name = pad.name.c_str();
            desc.userdata = &pad;
            desc.Update = update;
            pad.id = SDL_AttachVirtualJoystick(&desc);
            if (!pad.id)
                std::cerr << "[ps5] pad: " << SDL_GetError() << std::endl;
            return pad.id != 0;
        }
    }

    void pads()
    {
        static bool started = false;
        static uint64_t next = 0;
        if (!started)
        {
            started = true;
            sceUserServiceInitialize(nullptr);
            const int result = scePadInit();
            if (result < 0)
                std::cerr << "[ps5] scePadInit: 0x" << std::hex << static_cast<uint32_t>(result) << std::dec
                          << std::endl;
        }
        else if (SDL_GetTicks() < next)
            return;
        next = SDL_GetTicks() + 1000u;

        SceUserServiceLoginUserIdList users{{-1, -1, -1, -1}};
        if (sceUserServiceGetLoginUserIdList(&users) < 0)
        {
            int32_t user = -1;
            if (sceUserServiceGetForegroundUser(&user) != 0)
                sceUserServiceGetInitialUser(&user);
            users.user[0] = user;
        }
        for (const int32_t user : users.user)
        {
            if (user == -1 || user == 0xFF ||
                std::any_of(s_pads.begin(), s_pads.end(), [&](const Pad &p) { return p.user == user; }))
                continue;
            const auto free = std::find_if(s_pads.begin(), s_pads.end(), [](const Pad &p) { return p.user == -1; });
            if (free == s_pads.end())
                break;
            int32_t handle = scePadOpen(user, 0, 0, nullptr);
            if (handle < 0)
                handle = scePadGetHandle(user, 0, 0);
            if (handle < 0)
                continue;
            free->handle = handle;
            const int number = static_cast<int>(free - s_pads.begin());
            if (!attach(*free, number))
                continue;
            {
                char guid[33] = {};
                SDL_GUIDToString(SDL_GetJoystickGUIDForID(free->id), guid, sizeof guid);
                const std::lock_guard lock(s_padsMutex);
                free->guid = guid;
                free->user = user;
            }
            std::cerr << "[ps5] DualSense " << number + 1 << ", handle " << handle << std::endl;
        }
    }

    bool isPad(SDL_JoystickID id)
    {
        return std::any_of(s_pads.begin(), s_pads.end(), [&](const Pad &p) { return p.id == id && id != 0; });
    }

    std::string userName(const std::string &device)
    {
        int32_t user = -1;
        {
            const std::lock_guard lock(s_padsMutex);
            for (const Pad &p : s_pads)
                if (p.user != -1 && !p.guid.empty() && device.starts_with(p.guid))
                    user = p.user;
        }
        if (user == -1 && sceUserServiceGetForegroundUser(&user) != 0 && sceUserServiceGetInitialUser(&user) != 0)
            return {};
        char name[64] = {}; // sixteen letters at most, in UTF-8
        const int result = sceUserServiceGetUserName(user, name, sizeof name - 1);
        if (result != 0)
            std::cerr << "[ps5] sceUserServiceGetUserName: 0x" << std::hex << static_cast<uint32_t>(result) << std::dec << std::endl;
        return result == 0 ? name : "";
    }
}

void ps5_report(const char *what, const void *frame)
{
    using namespace gh2::ps5;
    say("[ps5] %s, after \"%s\", called by\n", what, s_step);
    const uint64_t at = reinterpret_cast<uint64_t>(frame);
    callers(at, at);
}

void ps5_leave() { gh2::ps5::leave(); }

void ps5_die()
{
    // Not by _exit, which a title is refused.
    gh2::ps5::settle();
    ::signal(SIGILL, SIG_DFL);
    __builtin_trap();
}

#endif
