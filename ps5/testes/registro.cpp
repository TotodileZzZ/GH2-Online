// On the PC (Linux): what ps5.cpp writes of a crash, a refused call and a
// stopped game, and port/ps5_wraps.c against the system's own functions.
//
//   registro <folder> <case>      each case ends the program its own way
#include "host/ps5.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <thread>

#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C"
{
    int sceKernelSendNotificationRequest(int, void *r, size_t, int) { std::printf("notify: %s\n", (char *)r + 45); std::fflush(stdout); return 0; }
    int sceSystemServiceHideSplashScreen() { return 0; }
    // The console takes the game down a moment after it is asked to.
    int sceSystemServiceLoadExec(const char *path, char *const *)
    {
        std::printf("the console ends the game (%s)\n", path); std::fflush(stdout);
        std::thread([] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); syscall(SYS_exit_group, 0); }).detach();
        return 0;
    }
    int sceUserServiceInitialize(void *) { return 0; }
    int sceUserServiceGetForegroundUser(int32_t *) { return -1; }
    int sceUserServiceGetInitialUser(int32_t *) { return -1; }
    int sceUserServiceGetLoginUserIdList(int32_t *) { return -1; }
    int scePadInit(void) { return 0; }
    int scePadOpen(int32_t, int32_t, int32_t, const void *) { return -1; }
    int scePadGetHandle(int32_t, int32_t, int32_t) { return -1; }
    int scePadReadState(int32_t, void *) { return -1; }

    int sceAudioOutInit(void) { return -1; }
    int sceAudioOutOpen(int, int, int, unsigned, unsigned, unsigned) { return -1; }
    int sceAudioOutClose(int) { return 0; }
    int sceAudioOutOutput(int, const void *) { return -1; }

    char *__real_getcwd(char *, size_t);
    char *__real_realpath(const char *, char *);

    // What scripts/empacotar.sh makes of the linked program's imports.
    extern char f0[] __asm__("sysinfo");
    extern char f1[] __asm__("__real_getcwd");
    __attribute__((visibility("hidden"))) int ps5_imports(const char *const **n, const void *const **a)
    {
        static const char *const names[] = {"sysinfo", "getcwd", "gone", "gone too"};
        static const void *at[4];
        at[0] = f0; at[1] = f1; at[2] = at[3] = nullptr;
        *n = names; *a = at;
        return 4;
    }
}

// src/host/log.cpp's: the streams' lines through stderr's stream, whichever
// that is by then.
namespace gh2::log { void closed() { std::cerr << "[log] closed" << std::endl; } }
struct Lines : std::streambuf
{
    int overflow(int c) override { std::fputc(c, stderr); return c; }
    std::streamsize xsputn(const char *s, std::streamsize n) override { return static_cast<std::streamsize>(std::fwrite(s, 1, static_cast<size_t>(n), stderr)); }
} s_lines;

static int s_bad = 0;
static void expect(bool ok, const std::string &what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); s_bad += !ok; }

static void same(const char *path)
{
    char a[PATH_MAX] = "", b[PATH_MAX] = "";
    errno = 0; const bool mine = realpath(path, a) != nullptr; const int mineError = errno;
    errno = 0; const bool real = __real_realpath(path, b) != nullptr; const int realError = errno;
    expect(mine == real && (mine ? std::strcmp(a, b) == 0 : mineError == realError),
           std::string("realpath ") + path + " -> " + (mine ? a : std::strerror(mineError)));
}

static void folders()
{
    char a[PATH_MAX], b[PATH_MAX];
    expect(getcwd(a, sizeof a) && __real_getcwd(b, sizeof b) && std::strcmp(a, b) == 0, std::string("getcwd ") + a);
    for (const char *p : {"/app0", "/app0/", "/", "//app0//tmp/", ".", "..", "tmp", "./tmp/../tmp/.", "../app0/tmp", "none",
                          "tmp/none", "none/tmp", "a.txt", "a.txt/", "a.txt/b", "a.txt/..", "/../..", "tmp/../../app0/a.txt", ""})
        same(p);
    expect(chdir("tmp") == 0 && getcwd(a, sizeof a) && std::strcmp(a, "/app0/tmp") == 0, "chdir tmp");
    same("."); same(".."); same("../a.txt");
    expect(chdir("../none") != 0 && getcwd(a, sizeof a) && std::strcmp(a, "/app0/tmp") == 0, "chdir none stays");
    char *own = getcwd(nullptr, 0); expect(own && std::strcmp(own, "/app0/tmp") == 0, "getcwd(null)"); free(own);
    own = realpath("/app0", nullptr); expect(own && std::strcmp(own, "/app0") == 0, "realpath(null)"); free(own);
    errno = 0; expect(!getcwd(a, 4) && errno == ERANGE, "getcwd too small");
    expect(chdir("/app0") == 0, "back");
}

// Kept apart, so the log names each.
__attribute__((noinline)) int deepest(int *p, int n) { char pad[3000]; std::memset(pad, n, sizeof pad); asm volatile("" ::"r"(pad) : "memory"); return *p + pad[n]; }
__attribute__((noinline)) int middle(int *p, int n) { char pad[30000]; std::memset(pad, n, sizeof pad); asm volatile("" ::"r"(pad) : "memory"); return deepest(p, n) + pad[n]; }
__attribute__((noinline)) int outer(int *p, int n) { return middle(p, n) + 1; }

__attribute__((noinline)) int asksForSysinfo() { struct sysinfo info; errno = 0; return sysinfo(&info) + 1; }

static std::atomic<bool> s_free{false};
__attribute__((noinline)) void gameWaits() { while (!s_free) std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
__attribute__((noinline)) void mainWaits() { std::this_thread::sleep_for(std::chrono::seconds(11)); }

static void line(const char *what) { char t[512]; const int n = std::snprintf(t, sizeof t, "[crash] %s\n", what); (void)!write(gh2::ps5::logFile(), t, n); }

static void refuse(int number)
{
    // The kernel's answer to this one is SIGSYS, as the console's.
    sock_filter code[] = {BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
                          BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (unsigned)number, 0, 1),
                          BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)};
    sock_fprog program{4, code};
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) != 0) { std::perror("seccomp"); std::_Exit(3); }
}

int main(int argc, char **argv)
{
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "early") refuse(SYS_sysinfo);
    gh2::ps5::start();
    if (what == "folders") { folders(); std::printf(s_bad ? "%d FAILED\n" : "all ok\n", s_bad); std::fflush(stdout); std::_Exit(s_bad != 0); }
    if (what == "early") asksForSysinfo();                       // before the log is open
    if (!std::freopen("GHClassic.log", "w", stderr)) return 2;
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    std::cerr.rdbuf(&s_lines);
    gh2::ps5::crashHandlers(line);
    gh2::ps5::mark("the first step");
    if (what == "early") gh2::ps5::leave();
    if (what == "refused")
    {
        refuse(SYS_sysinfo);
        for (int i = 0; i < 5; ++i) asksForSysinfo();            // one place, said once
        std::cerr << "still running" << std::endl;
        gh2::ps5::leave();
    }
    if (what == "crash") return outer(nullptr, argc);
    if (what == "abort") std::abort();
    if (what == "exit") std::exit(7);
    if (what == "throw") throw std::runtime_error("no such thing");
    if (what == "lines")
    {
        // Every line of four threads is in the file, whole and in its order,
        // and a line takes the thread that says it next to nothing.
        double worst[4] = {};
        std::thread threads[4];
        for (int k = 0; k < 4; ++k)
            threads[k] = std::thread([k, &worst] {
                for (int i = 0; i < 3000; ++i)
                {
                    const auto from = std::chrono::steady_clock::now();
                    std::fprintf(stderr, "thread %d line %d %s\n", k, i, std::string(i % 90, 'x').c_str());
                    worst[k] = std::max(worst[k], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
                    if (i % 20 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(4));
                }
            });
        for (std::thread &t : threads) t.join();
        std::printf("the longest a line took: %.2f ms\n", *std::max_element(worst, worst + 4));
        for (const gh2::ps5::Network &on : gh2::ps5::networks())
            std::printf("everyone: %08x\n", ntohl(on.ip | ~on.mask));
        gh2::ps5::leave();
    }
    if (what == "two")
    {
        // Two threads crash together: one is told whole, and the game ends.
        std::thread a([&] { outer(nullptr, argc); }), b([&] { outer(nullptr, argc); });
        a.join(); b.join();
    }
    if (what == "stuck")
    {
        std::thread game([] { gh2::ps5::watch("game"); gameWaits(); });
        for (int i = 0; i < 30; ++i) gh2::ps5::shown();
        mainWaits();
        s_free = true; game.join();
        std::cerr << "went on" << std::endl;
        gh2::ps5::leave();
    }
    return 0;
}
