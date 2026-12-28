/* The console's sound for WSL's build: nothing is heard, and it takes as long
 * as it would. */
#include <stdint.h>
#include <time.h>

static int64_t s_next;
static int s_frames = 256, s_rate = 48000;

int sceAudioOutInit(void) { return 0; }
int sceAudioOutOpen(int user, int type, int index, uint32_t frames, uint32_t rate, uint32_t format)
{
    (void)user, (void)type, (void)index, (void)format;
    s_frames = (int)frames;
    s_rate = (int)rate;
    return 1;
}
int sceAudioOutOutput(int handle, const void *data)
{
    (void)handle, (void)data;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    const int64_t now = t.tv_sec * 1000000000ll + t.tv_nsec, step = s_frames * 1000000000ll / s_rate;
    if (s_next < now - step * 4)
        s_next = now;
    if (s_next > now)
    {
        const int64_t wait = s_next - now;
        t.tv_sec = wait / 1000000000ll;
        t.tv_nsec = wait % 1000000000ll;
        nanosleep(&t, 0);
    }
    s_next += step;
    return 0;
}
int sceAudioOutClose(int handle) { return (void)handle, 0; }
