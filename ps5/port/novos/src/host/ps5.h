#pragma once

#include <string>

#if defined(__PROSPERO__)

#include <cstdint>
#include <vector>

#include <SDL3/SDL.h>
#include <volk.h>

namespace gh2::ps5
{
    // First thing in main: the app's folder as the working one, a temporary
    // folder in it, and SDL's stand-in video driver (the picture goes to the
    // TV through VK_KHR_display).
    void start();
    // The system's pop-up at the top of the screen.
    void notify(const char *text);

    // With GHClassic.log open: its lines from here on put in the file by a
    // thread of their own; a crash's address and what called it; the calls
    // the console refuses; and where the threads are when none moves.
    void crashHandlers(void (*line)(const char *));
    // What a crash's own line is written to.
    int logFile();
    // The end of the game, back to the home screen: neither exit nor _exit
    // ends a title.
    [[noreturn]] void leave();
    // The calling thread among those, with its stack's end (0: found here).
    void watch(const char *name, uint64_t top = 0);
    // A step of the start, for the log; one more picture of the game's; one
    // more on the TV, that or the last again.
    void mark(const char *step);
    void beat();
    void shown();

    // Where a datagram for everyone goes out: an address and a mask, as the
    // network orders their bytes, whose last bits are to be set.
    struct Network
    {
        uint32_t ip, mask;
    };
    std::vector<Network> networks();

    // The Vulkan driver linked into the program.
    PFN_vkGetInstanceProcAddr vulkanEntry();
    // The TV, at 3840x2160 when it has it, and its size into width and height.
    VkResult createSurface(VkInstance instance, VkSurfaceKHR *surface, int *width, int *height);

    // Every signed-in player's DualSense, as an SDL gamepad. Again to take in
    // the ones that sign in later.
    void pads();
    bool isPad(SDL_JoystickID id);
    // Whose controller `device` is (host/input.h's seatDevice), by the name
    // the console has them by, in UTF-8; for none of these, who has the
    // console now. "" where it does not say. Callable from any thread.
    std::string userName(const std::string &device);
}

#else

#include <cstdlib>

namespace gh2::ps5
{
    inline void mark(const char *) {}
    inline void beat() {}
    inline void shown() {}
    // No console here, so a test says whose it would be.
    inline std::string userName(const std::string &)
    {
        const char *name = std::getenv("GHC_CONSOLE_USER");
        return name ? name : "";
    }
}

#endif
