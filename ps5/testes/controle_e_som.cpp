// On the PC (Linux): ps5.cpp's DualSense and ps5audio.c's output against a
// pretend scePad and sceAudioOut, through the same SDL the game uses.
#include "host/ps5.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

static uint8_t s_pad[2][16];
static std::atomic<int> s_users{1}, s_out{0}, s_len{0}, s_peak{0};
extern "C" {
int sceKernelSendNotificationRequest(int, void *r, size_t, int) { std::printf("notify: %s\n", (char *)r + 45); return 0; }
int sceSystemServiceHideSplashScreen() { return 0; }
int sceSystemServiceLoadExec(const char *, char *const *) { return 0; }
int sceUserServiceInitialize(void *) { return 0; }
int sceUserServiceGetForegroundUser(int32_t *u) { *u = 7; return 0; }
int sceUserServiceGetInitialUser(int32_t *u) { *u = 7; return 0; }
int sceUserServiceGetLoginUserIdList(int32_t *l) { l[0] = 7; l[1] = s_users > 1 ? 8 : -1; l[2] = l[3] = -1; return 0; }
int scePadInit(void) { return 0; }
int scePadOpen(int32_t u, int32_t, int32_t, const void *) { return u - 7; }
int scePadGetHandle(int32_t, int32_t, int32_t) { return -1; }
int scePadReadState(int32_t h, void *d) { std::memcpy(d, s_pad[h], 16); return 0; }
int sceAudioOutInit(void) { return 0; }
int sceAudioOutOpen(int, int, int, unsigned len, unsigned, unsigned) { s_len = (int)len; return 1; }
int sceAudioOutClose(int) { return 0; }
int sceAudioOutOutput(int, const void *p)
{
    if (p) for (int i = 0; i < s_len * 2; ++i) s_peak = std::max(s_peak.load(), std::abs((int)((const int16_t *)p)[i]));
    ++s_out;
    std::this_thread::sleep_for(std::chrono::microseconds(s_len * 1000000 / 48000));
    return 0;
}
}
static int s_bad = 0;
static void expect(bool ok, const char *what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); s_bad += !ok; }
static void press(int pad, uint32_t buttons, uint8_t lx = 128, uint8_t ly = 128, uint8_t l2 = 0, uint8_t r2 = 0)
{ std::memcpy(s_pad[pad], &buttons, 4); uint8_t rest[] = {lx, ly, 128, 128, l2, r2}; std::memcpy(s_pad[pad] + 4, rest, 6); SDL_UpdateGamepads(); }

namespace gh2::log { void closed() {} }

int main()
{
    press(0, 0); press(1, 0);
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy"); SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    expect(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO), "init");
    SDL_Window *w = SDL_CreateWindow("x", 3840, 2160, 0); int ww = 0, wh = 0;
    SDL_GetWindowSizeInPixels(w, &ww, &wh); expect(ww == 3840 && wh == 2160, "window 3840x2160");
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(w));
    expect(mode && mode->w == 3840 && mode->refresh_rate > 59.93f && mode->refresh_rate < 59.95f, "the TV's 59.94 Hz");
    gh2::ps5::pads();
    int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n); expect(n == 1, "one gamepad");
    if (n < 1) return 1;
    expect(gh2::ps5::isPad(ids[0]), "isPad");
    press(0, 0, 128, 128, 0, 0);
    SDL_Gamepad *g = SDL_OpenGamepad(ids[0]);
    expect(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) == 0 && SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX) == 0, "at rest as it opens");
    std::printf("     type %s\n", SDL_GetGamepadStringForType(SDL_GetGamepadType(g)));
    struct { uint32_t bit; SDL_GamepadButton b; } const all[] = {{0x4000, SDL_GAMEPAD_BUTTON_SOUTH}, {0x2000, SDL_GAMEPAD_BUTTON_EAST},
        {0x8000, SDL_GAMEPAD_BUTTON_WEST}, {0x1000, SDL_GAMEPAD_BUTTON_NORTH}, {0x100000, SDL_GAMEPAD_BUTTON_BACK}, {8, SDL_GAMEPAD_BUTTON_START},
        {2, SDL_GAMEPAD_BUTTON_LEFT_STICK}, {4, SDL_GAMEPAD_BUTTON_RIGHT_STICK}, {0x400, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {0x800, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
        {0x10, SDL_GAMEPAD_BUTTON_DPAD_UP}, {0x40, SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {0x80, SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {0x20, SDL_GAMEPAD_BUTTON_DPAD_RIGHT}};
    for (auto &a : all)
    {
        press(0, a.bit); int held = 0;
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b) held += SDL_GetGamepadButton(g, (SDL_GamepadButton)b);
        expect(held == 1 && SDL_GetGamepadButton(g, a.b), SDL_GetGamepadStringForButton(a.b));
    }
    press(0, 0, 255, 0, 255, 0);
    expect(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX) == 32767 && SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY) == -32768, "stick right and up");
    expect(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 32000 && SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) == 0, "L2 alone");
    s_users = 2; SDL_Delay(1100); gh2::ps5::pads(); SDL_free(ids); ids = SDL_GetGamepads(&n); expect(n == 2, "second player signs in");
    if (n == 2) { char a[33], b[33]; SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[0]), a, 33); SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[1]), b, 33); expect(std::strcmp(a, b) != 0, "two of them told apart"); }

    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, 48000}; static std::atomic<int> pulled{0};
    SDL_AudioStream *s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, [](void *, SDL_AudioStream *st, int need, int) {
        static float x = 0; float b[2]; for (int i = 0; i < need / 8; ++i) { b[0] = b[1] = 0.5f * std::sin(x += 0.05f); SDL_PutAudioStreamData(st, b, 8); } pulled += need / 8; }, nullptr);
    expect(s != nullptr, "audio opens"); if (!s) { std::printf("%s\n", SDL_GetError()); return 1; }
    SDL_ResumeAudioStreamDevice(s); const int from = s_out; SDL_Delay(1000);
    std::printf("     %d frames a buffer, %d buffers and %d frames in 1 s, peak %d\n", s_len.load(), s_out - from, pulled.load(), s_peak.load());
    expect(s_len == 512, "512 frames"); expect(s_out - from > 70 && s_out - from < 100, "paced by the output"); expect(s_peak > 16000 && s_peak < 16800, "level");
    std::printf("base path %s\n", SDL_GetBasePath());
    SDL_DestroyAudioStream(s); SDL_Quit();
    std::printf(s_bad ? "%d FAILED\n" : "all ok\n", s_bad); return s_bad != 0;
}
